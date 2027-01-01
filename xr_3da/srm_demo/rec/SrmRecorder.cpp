// The recorder: settings, the take machine, the writer's life and its events (SrmRecorder.h). Main thread.

#include "stdafx.h"

#include "SrmRecorder.h"
#include "SrmEncEvidence.h"
#include "SrmEncWorld.h"
#include "SrmRelease.h"
#include "../format/SrmNotice.h"

namespace srmd {

// The defaults of J.
SRecorderSettings g_srm_rec = {
	0,			// autorecord
	1,			// termination
	10,			// autosave_min_s
	3,			// keep_unsaved
	8192,		// unsaved_max_mb
	1024,		// min_free_mb
	4096,		// max_take_mb
	30,			// world_hz
	60,			// ui_hz
	1, 1, 1, 1,	// rec_world, rec_ui, rec_sound, rec_input
	0,			// rec_console
	1,			// indicator
	0,			// chain_code
	0,			// selfcheck
	""			// challenge
};
u32 g_srm_privacy_shown = 0;
bool g_srm_take_open = false;
uint8_t g_srm_take_id[16];
u64 g_srm_take_qpc = 0;

namespace {

CTakeMachine s_machine;
bool s_writer = false;			// WriterStart succeeded; it lives until SRMDemoShutdown
bool s_writer_failed = false;	// tried once and failed: no second try in this process
const SSrmTimerFacts* s_timer_override = nullptr;
u32 s_ordinal = 0;
uint8_t s_process_id[16];
bool s_process_id_made = false;

// Runs of the takes that ended in this process and are held, newest last: the console names the run of a saved one.
enum { kHeldRuns = 64, kSaves = 16 };
STakeRun s_held[kHeldRuns];
int s_held_count = 0;

// Saves that wait for the writer's answer, oldest first.
enum ESaveKind { SK_RUN, SK_UNKNOWN, SK_OLD };
struct SSave { int kind; STakeRun run; };
SSave s_saves[kSaves];
int s_save_first = 0, s_save_count = 0;
// Answers "nothing to save" that belong to no queued save: TA_NOTHING_TO_SAVE, also the one of a discard without a
// held take. They must not take the entry of a save still in flight (a snapshot copy can take seconds).
int s_bare_nothing = 0;
bool s_last_was_discard = false;

void Copy(char* dst, size_t cap, const char* s)
{
	_snprintf_s(dst, cap, _TRUNCATE, "%s", s ? s : "");
}

ISrmRecorderPart** Parts(int*& count)
{
	static ISrmRecorderPart* list[16];
	static int n = 0;
	count = &n;
	return list;
}

void HeldPush(const STakeRun& run)
{
	if (s_held_count == kHeldRuns) {
		memmove(s_held, s_held + 1, sizeof(s_held[0]) * (kHeldRuns - 1));
		--s_held_count;
	}
	s_held[s_held_count++] = run;
}

bool HeldPop(STakeRun& run)
{
	if (!s_held_count)
		return false;
	run = s_held[--s_held_count];
	return true;
}

void SaveQueued(int kind, const STakeRun& run)
{
	if (s_save_count == kSaves) {
		s_save_first = (s_save_first + 1) % kSaves;
		--s_save_count;
	}
	SSave& s = s_saves[(s_save_first + s_save_count) % kSaves];
	s.kind = kind;
	s.run = run;
	++s_save_count;
}

bool SaveAnswered(SSave& out)
{
	if (!s_save_count)
		return false;
	out = s_saves[s_save_first];
	s_save_first = (s_save_first + 1) % kSaves;
	--s_save_count;
	return true;
}

void RunText(const STakeRun& run, char* out, size_t cap)
{
	if (!run.has_run) {
		Copy(out, cap, "no run");
		return;
	}
	const u64 ms = run.rta_us / 1000;
	const u32 h = (u32)(ms / 3600000), m = (u32)(ms / 60000 % 60), s = (u32)(ms / 1000 % 60), f = (u32)(ms % 1000);
	if (h)
		sprintf_s(out, cap, "run %u:%02u:%02u.%03u%s", h, m, s, f, run.finished ? ", finished" : "");
	else
		sprintf_s(out, cap, "run %u:%02u.%03u%s", m, s, f, run.finished ? ", finished" : "");
}

// The last part of a path, as ANSI text for the log.
void FileName(const wchar_t* path, char* out, size_t cap)
{
	const wchar_t* name = path;
	for (const wchar_t* p = path; *p; ++p)
		if (*p == L'\\' || *p == L'/')
			name = p + 1;
	if (!WideCharToMultiByte(CP_ACP, 0, name, -1, out, (int)cap, nullptr, nullptr))
		Copy(out, cap, "?");
}

SWriterLimits Limits()
{
	SWriterLimits l;
	l.keep_unsaved = g_srm_rec.keep_unsaved;
	l.unsaved_max_bytes = (u64)(u32)g_srm_rec.unsaved_max_mb << 20;
	l.min_free_bytes = (u64)(u32)g_srm_rec.min_free_mb << 20;
	l.max_take_bytes = (u64)(u32)g_srm_rec.max_take_mb << 20;
	l.autosave_min_s = (u32)g_srm_rec.autosave_min_s;
	return l;
}

void CopyPath(char* dst, size_t cap, LPCSTR alias)
{
	dst[0] = 0;
	if (FS.path_exist(alias))
		Copy(dst, cap, FS.get_path(alias)->m_Path);
}

// A release build signs the HEAD of its takes (F.5). Without its certificate it records like a developer build and says so.
void SetRelease()
{
	wchar_t folder[MAX_PATH * 2];
	const DWORD n = GetModuleFileNameW(NULL, folder, MAX_PATH * 2);
	wchar_t* const slash = n && n < MAX_PATH * 2 ? wcsrchr(folder, L'\\') : NULL;
	if (slash)
		*slash = 0;
	switch (ReleaseSetup(slash ? folder : L"")) {
	case RS_DEVELOPER:			Msg("srm_demos: developer build, takes are not signed"); break;
	case RS_RELEASE:			Msg("srm_demos: the takes of this release build are signed"); break;
	case RS_RELEASE_NO_ROOT:	Msg("! srm_demos: the takes of this release build are signed; it has no root key, so srm_release.cert was not checked"); break;
	case RS_NO_CERTIFICATE:		Msg("! srm_demos: srm_release.cert is missing beside the program: takes are not signed"); break;
	case RS_BAD_CERTIFICATE:	Msg("! srm_demos: srm_release.cert cannot be used, or the root key did not sign it: takes are not signed"); break;
	case RS_OTHER_CERTIFICATE:	Msg("! srm_demos: srm_release.cert belongs to another build: takes are not signed"); break;
	case RS_BAD_KEY:			Msg("! srm_demos: the release key of this build is damaged: takes are not signed"); break;
	}
}

bool StartWriter()
{
	if (s_writer)
		return true;
	if (s_writer_failed)
		return false;
	static CEvidenceEncoder encoder;
	SPrivacyNames names;
	memset(&names, 0, sizeof(names));
	Copy(names.user, sizeof(names.user), Core.UserName);
	Copy(names.computer, sizeof(names.computer), Core.CompName);
	CopyPath(names.app_data_root, sizeof(names.app_data_root), "$app_data_root$");
	CopyPath(names.fs_root, sizeof(names.fs_root), "$fs_root$");
	WriterSetNames(names);
	SetRelease();
	encoder.Puppets(&WorldPuppets());
	WriterRegister(RT_EVIDENCE, &encoder);
	WriterSetLimits(Limits());
	string_path folder;
	FS.update_path(folder, "$app_data_root$", "demos");
	wchar_t wide[MAX_PATH * 2];
	if (!MultiByteToWideChar(CP_ACP, 0, folder, -1, wide, MAX_PATH * 2) || !WriterStart(wide)) {
		s_writer_failed = true;
		Msg("! srm_demos: the demo writer could not start; nothing is recorded in this process");
		return false;
	}
	s_writer = true;
	g_srm_demo_on = TRUE;
	return true;
}

STakeMachineFacts Facts()
{
	STakeMachineFacts f;
	memset(&f, 0, sizeof(f));
	SSrmTimerFacts t;
	if (s_timer_override)
		t = *s_timer_override;
	else
		SpeedrunTimerGetFacts(t);
	f.timer_running = (t.state & 2) != 0;
	f.timer_finished = (t.state & 4) != 0;
	// The timer counts QPC ticks.
	LARGE_INTEGER frequency;
	QueryPerformanceFrequency(&frequency);
	const u64 fq = frequency.QuadPart ? (u64)frequency.QuadPart : 1;
	f.run_rta_us = t.rta_ticks / fq * 1000000 + t.rta_ticks % fq * 1000000 / fq;
	if (s_writer) {
		SWriterStatus w;
		WriterStatus(w);
		f.held_take_exists = w.held_take;
		f.old_file_exists = w.old_file;
	}
	return f;
}

void Carry(const STakeDecision& d, const char* name)
{
	const u32 a = d.actions;
	// The end sampling goes into the take before its END or its snapshot.
	if ((a & (TA_END | TA_SNAPSHOT)) && g_srm_take_open)
		HooksTakeEnd();
	if ((a & TA_END) && g_srm_take_open) {
		g_srm_take_open = false;
		RecorderEachPart([](ISrmRecorderPart& p, u32) { p.TakeEnd(); }, 0);
	}
	if (a & TA_END)
		HeldPush(d.run);

	STakeOpen open;
	static uint8_t head[kMaxHead];
	bool start = false;
	u64 qpc = 0;
	if (a & TA_START) {
		start = StartWriter();
		if (start) {
			memset(&open, 0, sizeof(open));
			if (!s_process_id_made)
				s_process_id_made = RandomBytes(s_process_id, sizeof(s_process_id));
			memcpy(open.prologue.process_id, s_process_id, sizeof(s_process_id));
			start = RandomBytes(open.prologue.take_id, sizeof(open.prologue.take_id));
			memcpy(g_srm_take_id, open.prologue.take_id, sizeof(g_srm_take_id));
			open.prologue.ordinal = s_ordinal;
			g_srm_take_qpc = qpc = RingStamp();
			SSrmTimerFacts t;
			SpeedrunTimerGetFacts(t);
			open.head = head;
			open.head_bytes = start ? (u32)BuildHead(head, sizeof(head), qpc, t, s_machine.TakeHasRun()) : 0;
			start = start && open.head_bytes;
			if (!start)
				Msg("! srm_demos: a take could not start (no random numbers or no HEAD)");
		}
	}
	if (s_writer) {
		WriterSetLimits(Limits());
		STakeDecision sent = d;
		if (!start)
			sent.actions &= ~(u32)TA_START;
		if (sent.actions)
			WriterDecision(sent, start ? &open : nullptr, name);
	}

	if (a & TA_SAVE_ENDED) {
		STakeRun run;
		HeldPop(run);
		SaveQueued(SK_RUN, d.run);
	}
	if (a & TA_SNAPSHOT)
		SaveQueued(SK_RUN, d.run);
	if (a & TA_MOVE_HELD) {
		STakeRun run;
		if (HeldPop(run))
			SaveQueued(SK_RUN, run);
		else
			SaveQueued(SK_UNKNOWN, run);
	}
	if (a & TA_DELETE_HELD) {
		STakeRun run;
		HeldPop(run);
	}
	if (a & TA_MOVE_OLD)
		SaveQueued(SK_OLD, STakeRun());
	if ((a & TA_NOTHING_TO_SAVE) && !s_writer)
		Msg(s_last_was_discard ? "srm_demos: no demo to discard" : "srm_demos: no demo to save");
	else if ((a & TA_NOTHING_TO_SAVE) && s_writer)
		++s_bare_nothing;
	if (a & TA_RECORDING_OFF)
		Msg("srm_demos: recording is off until srm_demos_record 1");
	if (a & TA_RESTART_FIRST)
		Msg("! srm_demos: a plug-in was loaded into the demo editor: restart the game to record");

	if (start) {
		++s_ordinal;
		// The hooks of the take start (STATE first) go in before SRMDemoPush of another thread sees the take open.
		HooksTakeStart(qpc);
		g_srm_take_open = true;
		RecorderEachPart([](ISrmRecorderPart& p, u32) { p.TakeStart(); }, 0);
	}
}

}	// namespace

void RecorderEvent(ETakeEvent e, const char* name_or_null)
{
	if (e == TE_SAVECURRENT || e == TE_DISCARD) {
		s_last_was_discard = e == TE_DISCARD;
		// Rule 3 of D.6 needs the writer's look into the folder, also in a process that never recorded.
		StartWriter();
	}
	STakeSettings s;
	s.termination = g_srm_rec.termination;
	s.autorecord = g_srm_rec.autorecord != 0 && ConsentGiven(g_srm_privacy_shown);
	s.autosave_min_s = g_srm_rec.autosave_min_s < 0 ? 0 : (uint32_t)g_srm_rec.autosave_min_s;
	const STakeMachineFacts f = Facts();
	const STakeDecision d = s_machine.On(e, s, f);
	Carry(d, name_or_null);
}

void RecorderTimerFacts(const SSrmTimerFacts* facts_or_null)
{
	s_timer_override = facts_or_null;
}

void RecorderStatus(SWriterStatus& writer, int& held_takes, wchar_t current_path[260])
{
	memset(&writer, 0, sizeof(writer));
	held_takes = s_held_count;
	current_path[0] = 0;
	if (s_writer)
		WriterStatus(writer);
}

void RecorderAddPart(ISrmRecorderPart* part)
{
	int* n;
	ISrmRecorderPart** list = Parts(n);
	if (part && *n < 16)
		list[(*n)++] = part;
}

void RecorderEachPart(void (*call)(ISrmRecorderPart& part, u32 arg), u32 arg)
{
	int* n;
	ISrmRecorderPart** list = Parts(n);
	for (int i = 0; i < *n; ++i)
		call(*list[i], arg);
}

void RecorderPoll()
{
	if (!s_writer)
		return;
	SWriterEvent ev;
	char file[260], run[64];
	SSave save;
	while (WriterPoll(ev)) {
		switch (ev.kind) {
		case WE_DISK_LOW:
			Msg("! srm_demos: less than %d MB free; the take ends and recording stops", g_srm_rec.min_free_mb);
			RecorderEvent(TE_DISK_LOW, nullptr);
			break;
		case WE_WRITE_ERROR:
		{
			SWriterStatus status;
			WriterStatus(status);
			Msg("! srm_demos: the demo cannot be written (error %u, writer lag %u ms); the take ends and recording stops", status.last_error,
				status.lag_ms);
			RecorderEvent(TE_WRITE_ERROR, nullptr);
		}
			break;
		case WE_SIZE_LIMIT:
			RecorderEvent(TE_SIZE_LIMIT, nullptr);
			break;
		case WE_SAVED:
			FileName(ev.path, file, sizeof(file));
			if (!SaveAnswered(save))
				save.kind = SK_UNKNOWN;
			if (save.kind == SK_RUN)
				RunText(save.run, run, sizeof(run));
			else
				Copy(run, sizeof(run), save.kind != SK_OLD ? "run unknown" : ev.closed ? "from an earlier session, closed"
					: "from an earlier session, not closed");
			Msg("srm_demos: saved demos\\%s (%s)", file, run);
			break;
		case WE_NOTHING_TO_SAVE:
			if (s_bare_nothing)
				--s_bare_nothing;
			else
				SaveAnswered(save);
			Msg(s_last_was_discard ? "srm_demos: no demo to discard" : "srm_demos: no demo to save");
			break;
		case WE_UNSAVED_RUNS:
			Msg("srm_demos: finished runs are still unsaved in demos\\_unsaved; srm_demos_savecurrent saves the newest");
			break;
		case WE_SAVE_FAILED:
			FileName(ev.path, file, sizeof(file));
			if (!s_last_was_discard)
				SaveAnswered(save);
			Msg("! srm_demos: %s could not be saved or deleted; it stays in demos\\_unsaved", file);
			break;
		default:
			break;
		}
	}
}

}	// namespace srmd
