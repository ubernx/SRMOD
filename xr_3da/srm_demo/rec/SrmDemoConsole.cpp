// The console commands and settings of the srm demo recorder (design
// J, D.6, D.7). Registered in the exe by SRMDemoRegisterCommands(), which CCC_Register (xr_ioc_cmd.cpp) calls.
//
// The settings commands point straight at the fields of srmd::g_srm_rec: the hooks read those fields on their hot
// paths, nothing asks the console per frame. The action commands hand their event to the recorder (RecorderEvent);
// what the writer then did is printed a frame later by the recorder's poll. srm_demos_verify runs the verifier on a
// worker thread with the policy folder beside the exe and prints its report on the main thread; srm_demos_info
// prints srmd::InfoFile's text at once (prologue and HEAD), the same text as srm_demo_verify info.
//
// Main thread, except the verify worker, which touches nothing of the engine.

#include "stdafx.h"

#include "SrmRecorder.h"
#include "SrmTakeFiles.h"
#include "SrmRelease.h"
#include "SrmStartFile.h"
#include "../SRMDemo.h"
#include "../SRMDemoVerify.h"
#include "../crypto/SrmSeal.h"
#include "../format/SrmContainer.h"
#include "../format/SrmNotice.h"
#include "../format/SrmRecords.h"
#include "../../XR_IOConsole.h"
#include "../../xr_ioc_cmd.h"
#include "../../x_ray.h"

using namespace srmd;

static_assert(kRuleNoTool == 1u << SRMD_FEATURE_PLUGIN && kRuleWorldTools == (1u << SRMD_FEATURE_EDITOR_SESSION | 1u << SRMD_FEATURE_PREDICTION | 1u << SRMD_FEATURE_SAVESTATE),
	"the rules of the verifier name these feature bits themselves");

namespace {

// ---------------------------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------------------------

// The privacy summary (SrmNotice.h has its version), at most once per process and only before the player has accepted it. The
// folder is named by its alias only, so the log carries no private path.
void PrivacySummary()
{
	static bool printed = false;
	if (printed || ConsentGiven(g_srm_privacy_shown))
		return;
	printed = true;
	if (Console && Console->bVisible)
		g_srm_overlays_covered |= SRM_COVER_NOTICE;
	Msg("srm_demos: what a demo holds (summary version %u):", (u32)kPrivacyVersion);
	Msg("  the picture and the sound events of the game, the camera, the timer, your input timing (key codes only while");
	Msg("  the level has the input, not while you type in the console or a menu), the commands you execute and the settings;");
	Msg("  the build, OS build, CPU and GPU description, RAM size and core count, the system code page and the game");
	Msg("  language, the command line (private paths cut), the class of the sound device, the module names of the game");
	Msg("  process, the time zone bias, the clocks, and the hashes of the game files the game opens.");
	Msg("  Not held, but for what stands in files of the game (see below): your Windows user or computer name, private folders,");
	Msg("  the CD key, console text (unless srm_demos_record_console 1), IP, MAC, hardware ids. A name of one or two letters is");
	Msg("  not searched for in texts.");
	Msg("  Demos lie in demos\\ below $app_data_root$ (unsaved takes in demos\\_unsaved\\). Nothing leaves the");
	Msg("  PC by itself. srm_demos_info <file> prints what the open part of a demo holds about the machine.");
	for (u32 i = 0; i < kNoticeLines - 1; ++i)	// the last one asks for an answer (ConsentAsk)
		Msg("  %s", NoticeLine(i, SealKeyIsDevelopment()));
}

// Autorecord and the accepted version may have changed.
void ConsentChanged()
{
	g_srm_consent_notice = g_srm_rec.autorecord && !ConsentGiven(g_srm_privacy_shown);
}

// The player types that he wants to record. False: he had accepted this version before.
bool Accept()
{
	if (ConsentGiven(g_srm_privacy_shown))
		return false;
	PrivacySummary();
	g_srm_privacy_shown = kPrivacyVersion;
	ConsentChanged();
	return true;
}

// The writer reads its limits under its own lock; a changed limit applies to the running take at once. Without a
// writer the recorder hands them over when it starts one.
void ApplyLimits()
{
	if (!g_srm_demo_on)
		return;
	SWriterLimits l;
	l.keep_unsaved = g_srm_rec.keep_unsaved;
	l.unsaved_max_bytes = (u64)(u32)g_srm_rec.unsaved_max_mb << 20;
	l.min_free_bytes = (u64)(u32)g_srm_rec.min_free_mb << 20;
	l.max_take_bytes = (u64)(u32)g_srm_rec.max_take_mb << 20;
	l.autosave_min_s = (u32)g_srm_rec.autosave_min_s;
	WriterSetLimits(l);
}

// "demos" below $app_data_root$ as a wide path; false if it does not fit.
bool DemosFolder(wchar_t* out, size_t cap)
{
	string_path folder;
	FS.update_path(folder, "$app_data_root$", "demos");
	return MultiByteToWideChar(CP_ACP, 0, folder, -1, out, (int)cap) != 0;
}

bool IsFile(const wchar_t* path)
{
	const DWORD a = GetFileAttributesW(path);
	return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// A demo named in a command: an absolute path as it is; else a name in demos\, then in demos\_unsaved\, each as
// given and with ".srdm" appended. False: no such file.
bool ResolveDemo(LPCSTR arg, wchar_t out[MAX_PATH * 2])
{
	wchar_t name[MAX_PATH * 2];
	if (!arg || !arg[0] || !MultiByteToWideChar(CP_ACP, 0, arg, -1, name, MAX_PATH * 2))
		return false;
	const bool absolute = (name[0] && name[1] == L':') || (name[0] == L'\\' && name[1] == L'\\');
	if (absolute) {
		wcscpy_s(out, MAX_PATH * 2, name);
		return IsFile(out);
	}
	wchar_t demos[MAX_PATH * 2];
	if (!DemosFolder(demos, MAX_PATH * 2))
		return false;
	static const wchar_t* const kFolders[] = { L"", L"_unsaved\\" };
	static const wchar_t* const kEnds[] = { L"", L".srdm" };
	for (const wchar_t* folder : kFolders)
		for (const wchar_t* end : kEnds)
			if (swprintf_s(out, MAX_PATH * 2, L"%s\\%s%s%s", demos, folder, name, end) > 0 && IsFile(out))
				return true;
	return false;
}

// The newest take of an earlier session for a process whose writer has not started: the writer looks into the folder
// only from the first take on, but a player asks after a crash, before that.
void OldTake(SWriterStatus& w)
{
	wchar_t demos[MAX_PATH * 2];
	CTakeFiles files;
	CHeldList list;
	if (!DemosFolder(demos, MAX_PATH * 2) || files.Init(demos) || files.ListHeld(nullptr, nullptr, list))
		return;
	const SHeldTake* const t = list.NewestIdle();
	if (!t)
		return;
	w.old_file = true;
	w.old_closed = t->closed;
	_snwprintf_s(w.old_name, _TRUNCATE, L"%ls", t->name.s);
}

// The last part of a wide path as ANSI text for the log.
void BareName(const wchar_t* path, char* out, int cap)
{
	const wchar_t* name = path;
	for (const wchar_t* p = path; *p; ++p)
		if (*p == L'\\' || *p == L'/')
			name = p + 1;
	if (!WideCharToMultiByte(CP_ACP, 0, name, -1, out, cap, nullptr, nullptr))
		strcpy_s(out, cap, "?");
}

// Text of the file as the console shows it: printable ASCII, everything else '?'.
void Printable(const uint8_t* p, size_t n, char* out, size_t cap)
{
	size_t i = 0;
	for (; i < n && i + 1 < cap; ++i)
		out[i] = (p[i] >= 32 && p[i] < 127) ? (char)p[i] : '?';
	out[i] = 0;
}

void DemoTime(u64 t_us, char* out, size_t cap)
{
	const u64 s = t_us / 1000000;
	sprintf_s(out, cap, "%u:%02u:%02u", (u32)(s / 3600), (u32)(s / 60 % 60), (u32)(s % 60));
}

// ---------------------------------------------------------------------------------------------
// srm_demos_info: the text of srmd::InfoFile, the same lines as srm_demo_verify info
// ---------------------------------------------------------------------------------------------

class CInfoOut : public IVerifyOut
{
public:
	void Line(const SVerifyLine& l) override { Msg("%s", l.text); }
	void Report(const char*) override {}
};

void PrintInfo(const wchar_t* path)
{
	char name[MAX_PATH];
	BareName(path, name, sizeof(name));
	Msg("srm_demos_info: %s", name);
	CInfoOut out;
	InfoFile(path, out);
}

// The policy folder of the game (F.8): srm_demo_policy beside XR_3DA.exe, found from the module path only, never from
// fsgame.ltx, a demo, a project or a console argument. Empty when it is missing: X10 then says "no file list for this
// game" and the thresholds are the built-in ones.
void PolicyFolder(wchar_t* out, size_t cap)
{
	out[0] = 0;
	wchar_t exe[MAX_PATH * 2];
	const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH * 2);
	if (!n || n >= MAX_PATH * 2)
		return;
	wchar_t* slash = wcsrchr(exe, L'\\');
	if (!slash)
		return;
	*slash = 0;
	if (swprintf_s(out, cap, L"%s\\srm_demo_policy", exe) <= 0) {
		out[0] = 0;
		return;
	}
	const DWORD a = GetFileAttributesW(out);
	if (a == INVALID_FILE_ATTRIBUTES || !(a & FILE_ATTRIBUTE_DIRECTORY))
		out[0] = 0;
}

// ---------------------------------------------------------------------------------------------
// srm_demos_verify: VerifyFile on a worker thread, the report printed on the main thread
// ---------------------------------------------------------------------------------------------

// The worker keeps the report text; it calls nothing of the engine (the log is not safe to fill from a second thread
// while the console draws it).
class CVerifyOut : public IVerifyOut
{
public:
	CVerifyOut() : m_report(nullptr) {}
	// No destructor: a job that outlives the quit (OnAppEnd) may still write m_report while the statics go.
	void Line(const SVerifyLine&) override {}
	void Report(const char* text) override
	{
		free(m_report);
		const size_t n = strlen(text) + 1;
		m_report = (char*)malloc(n);
		if (m_report)
			memcpy(m_report, text, n);
	}
	const char* Text() const { return m_report; }
	void Clear()
	{
		free(m_report);
		m_report = nullptr;
	}

private:
	CVerifyOut(const CVerifyOut&);
	CVerifyOut& operator=(const CVerifyOut&);
	char* m_report;
};

// One verify at a time. It hooks into the frame loop only while a job runs: OnFrame prints the finished report,
// OnAppEnd stops a job that still runs when the game quits (before the log closes).
class CVerifyJob : public pureFrame, public pureAppEnd
{
public:
	CVerifyJob() : m_thread(nullptr), m_cancel(0), m_percent(0), m_done(0), m_result(0), m_written(false)
	{
		m_path[0] = 0;
		m_policy[0] = 0;
	}

	bool Running() const { return m_thread != nullptr; }
	long Percent() const { return m_percent; }

	void Start(const wchar_t* path)
	{
		wcscpy_s(m_path, path);
		// On the main thread, before the worker exists: the folder may have come or gone since the last job.
		PolicyFolder(m_policy, sizeof(m_policy) / sizeof(m_policy[0]));
		m_cancel = 0;
		m_percent = 0;
		m_done = 0;
		m_result = 0;
		m_written = false;
		m_out.Clear();
		m_thread = CreateThread(nullptr, 0, Work, this, 0, nullptr);
		if (!m_thread) {
			Msg("! srm_demos_verify: the verify thread could not start");
			return;
		}
		Device.seqFrame.Add(this, REG_PRIORITY_LOW);
		Device.seqAppEnd.Add(this);
	}

	void OnFrame() override
	{
		if (!m_thread || !InterlockedCompareExchange(&m_done, 0, 0))
			return;
		WaitForSingleObject(m_thread, INFINITE);
		Finish();
		char name[MAX_PATH];
		BareName(m_path, name, sizeof(name));
		if (m_result == 2)
			Msg("srm_demos_verify: %s cancelled", name);
		else {
			Print(m_out.Text());
			if (m_written)
				Msg("srm_demos_verify: report written to %s.verify.txt", name);
			else if (m_result == 0)
				Msg("! srm_demos_verify: %s.verify.txt could not be written", name);
		}
		m_out.Clear();
	}

	void OnAppEnd() override
	{
		if (!m_thread)
			return;
		InterlockedExchange(&m_cancel, 1);
		// The verifier looks at the flag before every read; a job that does not stop in time is left to the end of the
		// process and keeps its memory.
		if (WaitForSingleObject(m_thread, 5000) == WAIT_OBJECT_0)
			m_out.Clear();
		Finish();
	}

private:
	void Finish()
	{
		CloseHandle(m_thread);
		m_thread = nullptr;
		Device.seqFrame.Remove(this);
		Device.seqAppEnd.Remove(this);
	}

	static void Print(const char* text)
	{
		if (!text)
			return;
		char line[512];
		while (*text) {
			size_t n = 0;
			while (text[n] && text[n] != '\n')
				++n;
			// The log has a limit per line and a list of findings none: a longer one goes on in the next line, behind a "; ".
			for (const char* indent = "  "; ; indent = "    ") {
				size_t part = n;
				if (part >= sizeof(line)) {
					part = sizeof(line) - 1;
					while (part > 1 && !(text[part - 2] == ';' && text[part - 1] == ' '))
						--part;
					if (part <= 1)
						part = sizeof(line) - 1;
				}
				Printable((const uint8_t*)text, part, line, sizeof(line));
				Msg("%s%s", indent, line);
				text += part;
				n -= part;
				if (!n)
					break;
			}
			if (*text == '\n')
				++text;
		}
	}

	static DWORD WINAPI Work(void* p)
	{
		CVerifyJob& job = *(CVerifyJob*)p;
		// The shipped policy folder, or none. Links: the folder of the file.
		SVerifyOptions options = { job.m_policy[0] ? job.m_policy : nullptr, nullptr, &job.m_cancel, &job.m_percent };
		job.m_result = VerifyFile(job.m_path, options, job.m_out);
		if (job.m_result != 2 && job.m_out.Text())
			job.m_written = job.Write(job.m_out.Text());
		InterlockedExchange(&job.m_done, 1);
		return 0;
	}

	// <file>.verify.txt beside the demo, with Windows line ends.
	bool Write(const char* text) const
	{
		wchar_t path[MAX_PATH * 2 + 16];
		if (swprintf_s(path, L"%s.verify.txt", m_path) <= 0)
			return false;
		HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (f == INVALID_HANDLE_VALUE)
			return false;
		bool ok = true;
		DWORD put = 0;
		for (const char* at = text; *at && ok;) {
			size_t n = 0;
			while (at[n] && at[n] != '\n')
				++n;
			ok = (!n || (WriteFile(f, at, (DWORD)n, &put, nullptr) && put == n)) &&
				WriteFile(f, "\r\n", 2, &put, nullptr) && put == 2;
			at += n;
			if (*at == '\n')
				++at;
		}
		ok = CloseHandle(f) && ok;
		return ok;
	}

	HANDLE m_thread;
	wchar_t m_path[MAX_PATH * 2];
	wchar_t m_policy[MAX_PATH * 2 + 32];
	volatile long m_cancel, m_percent, m_done;
	int m_result;
	bool m_written;
	CVerifyOut m_out;
};

CVerifyJob s_verify;

// ---------------------------------------------------------------------------------------------
// Commands
// ---------------------------------------------------------------------------------------------

// An integer setting; 'limit' hands a changed value to the writer at once.
class CCC_SrmInt : public CCC_Integer
{
public:
	CCC_SrmInt(LPCSTR name, int* value, int min, int max, bool limit = false) :
		CCC_Integer(name, value, min, max), m_limit(limit) {}
	void Execute(LPCSTR args) override
	{
		CCC_Integer::Execute(args);
		if (m_limit)
			ApplyLimits();
	}
private:
	bool m_limit;
};

// A setting that lives for the process only: it is not written to the configuration file.
class CCC_SrmIntUnsaved : public CCC_Integer
{
public:
	CCC_SrmIntUnsaved(LPCSTR name, int* value, int min, int max) : CCC_Integer(name, value, min, max) {}
	void Save(IWriter*) override {}
};

// srm_demos_autorecord. It also writes the accepted privacy version, in the line before its own.
class CCC_SrmAutorecord : public CCC_Integer
{
public:
	CCC_SrmAutorecord(LPCSTR name) : CCC_Integer(name, &g_srm_rec.autorecord, 0, 1) {}
	void Execute(LPCSTR args) override
	{
		CCC_Integer::Execute(args);
		ConsentChanged();
		if (pApp)		// not while the configuration is read: the version may stand in a later line
			ConsentAsk();
	}
	void Save(IWriter* F) override
	{
		F->w_printf("srm_demos_privacy_shown %u\r\n", g_srm_privacy_shown);
		CCC_Integer::Save(F);
	}
};

// srm_demos_privacy_shown: the version of the privacy summary that the player has accepted. Saved by
// srm_demos_autorecord (see there), not by itself.
class CCC_SrmPrivacyShown : public IConsole_Command
{
public:
	CCC_SrmPrivacyShown(LPCSTR name) : IConsole_Command(name) {}
	void Execute(LPCSTR args) override
	{
		char* end = nullptr;
		const unsigned long v = strtoul(args, &end, 10);
		if (!args[0] || !end || *end)
			InvalidSyntax();
		else
			g_srm_privacy_shown = (u32)v;
		ConsentChanged();
	}
	void Status(TStatus& S) override { sprintf_s(S, "%u", g_srm_privacy_shown); }
	void Info(TInfo& I) override { strcpy_s(I, "version of the privacy summary that was accepted"); }
	void Save(IWriter*) override {}
};

// srm_demos_accept: the player has read what a demo holds. The take that srm_demos_autorecord 1 owes him starts now.
class CCC_SrmAccept : public IConsole_Command
{
public:
	CCC_SrmAccept(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
	void Execute(LPCSTR args) override
	{
		if (args[0]) {
			InvalidSyntax();
			return;
		}
		const bool now = Accept();
		Msg("srm_demos: what a demo holds is accepted (version %u)%s", g_srm_privacy_shown,
			g_srm_rec.autorecord ? "" : "; srm_demos_record 1 starts a take");
		// In a configuration file it comes before the recorder has started, and the start of the process asks by itself.
		if (now && pApp)
			RecorderEvent(TE_PROCESS_START, nullptr);
	}
	void Info(TInfo& I) override { strcpy_s(I, "accepts what a demo holds, so that srm_demos_autorecord 1 records"); }
};

class CCC_SrmRecord : public IConsole_Command
{
public:
	CCC_SrmRecord(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
	void Execute(LPCSTR args) override
	{
		if (!args[0])
			Msg("- %s %d (%s)", cName, g_srm_take_open ? 1 : 0, g_srm_take_open ? "a take records" : "no take records");
		else if (EQ(args, "1")) {
			Accept();
			RecorderEvent(TE_RECORD_ON, nullptr);
		} else if (EQ(args, "0"))
			RecorderEvent(TE_RECORD_OFF, nullptr);
		else
			InvalidSyntax();
	}
	void Info(TInfo& I) override { strcpy_s(I, "1 accepts what a demo holds and starts a take, 0 ends it; without argument: the state"); }
};

class CCC_SrmSaveCurrent : public IConsole_Command
{
public:
	CCC_SrmSaveCurrent(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
	void Execute(LPCSTR args) override { RecorderEvent(TE_SAVECURRENT, args[0] ? args : nullptr); }
	void Info(TInfo& I) override { strcpy_s(I, "[name]: saves the current demo into demos\\"); }
};

class CCC_SrmDiscardCurrent : public IConsole_Command
{
public:
	CCC_SrmDiscardCurrent(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
	void Execute(LPCSTR args) override
	{
		if (args[0])
			InvalidSyntax();
		else
			RecorderEvent(TE_DISCARD, nullptr);
	}
};

// srm_demos_challenge: the moderator's word for the following takes (HEAD tag 7). Printable ASCII, case kept, at
// most 64 characters; "-" clears it; without argument it is printed. Not saved: a word belongs to one session.
class CCC_SrmChallenge : public IConsole_Command
{
public:
	CCC_SrmChallenge(LPCSTR name) : IConsole_Command(name)
	{
		bLowerCaseArgs = FALSE;
		bEmptyArgsHandled = TRUE;
	}
	void Execute(LPCSTR args) override
	{
		char* const word = g_srm_rec.challenge;
		const size_t cap = sizeof(g_srm_rec.challenge);
		if (!args[0]) {
			char text[sizeof(g_srm_rec.challenge) + 1];
			Printable((const uint8_t*)word, strnlen(word, cap), text, sizeof(text));
			Msg("- %s %s", cName, text[0] ? text : "(none)");
			return;
		}
		if (EQ(args, "-")) {
			memset(word, 0, cap);
			return;
		}
		const size_t n = strlen(args);
		bool ok = n <= cap;
		for (size_t i = 0; ok && i < n; ++i)
			ok = args[i] >= 32 && args[i] < 127;
		if (!ok) {
			InvalidSyntax();
			return;
		}
		// Zero-padded; a word of exactly 64 characters has no terminator, as in the tag.
		memset(word, 0, cap);
		memcpy(word, args, n);
	}
	void Info(TInfo& I) override { strcpy_s(I, "text of at most 64 printable ASCII characters; '-' clears it"); }
};

class CCC_SrmStatus : public IConsole_Command
{
public:
	CCC_SrmStatus(LPCSTR name) : IConsole_Command(name) { bEmptyArgsHandled = TRUE; }
	void Execute(LPCSTR) override
	{
		SWriterStatus w;
		int held = 0;
		wchar_t current[260];
		RecorderStatus(w, held, current);
		if (!g_srm_demo_on) {
			OldTake(w);
			Msg("srm_demos: no take recorded in this process (the writer has not started)");
		} else if (w.take_open) {
			char t[32];
			DemoTime(w.t_us, t, sizeof(t));
			Msg("srm_demos: recording, take %s long, %I64u KB, %u seals", t, w.file_bytes >> 10, w.seals);
		} else
			Msg("srm_demos: not recording");
		if (g_srm_demo_on)
			Msg("  dropped records %u, writer lag %u ms%s", w.dropped, w.lag_ms, w.last_error ? ", a write error" : "");
		Msg("  held takes of this process %d%s", held, w.held_take ? ", a held take waits for srm_demos_savecurrent" : "");
		if (w.old_file) {
			char name[MAX_PATH];
			BareName(w.old_name, name, sizeof(name));
			Msg("  a take of an earlier session is in demos\\_unsaved: %s, %s", name, w.old_closed ? "closed" : "not closed");
		}
		Msg("  srm_demos_timer_termination %d, srm_demos_autorecord %d", g_srm_rec.termination, g_srm_rec.autorecord);
		if (g_srm_consent_notice)
			Msg("  no take starts by itself before srm_demos_accept (or srm_demos_record 1)");
		if (s_verify.Running())
			Msg("  a verify runs, %ld %%", s_verify.Percent());
	}
};

class CCC_SrmInfo : public IConsole_Command
{
public:
	CCC_SrmInfo(LPCSTR name) : IConsole_Command(name)
	{
		bLowerCaseArgs = FALSE;
		bEmptyArgsHandled = TRUE;
	}
	void Execute(LPCSTR args) override
	{
		wchar_t path[MAX_PATH * 2];
		if (!args[0])
			InvalidSyntax();
		else if (!ResolveDemo(args, path))
			Msg("! %s: no demo %s in demos\\ or demos\\_unsaved\\", cName, args);
		else
			PrintInfo(path);
	}
	void Info(TInfo& I) override { strcpy_s(I, "<file>: a name in demos\\ or demos\\_unsaved\\, or a full path"); }
};

class CCC_SrmVerify : public IConsole_Command
{
public:
	CCC_SrmVerify(LPCSTR name) : IConsole_Command(name)
	{
		bLowerCaseArgs = FALSE;
		bEmptyArgsHandled = TRUE;
	}
	void Execute(LPCSTR args) override
	{
		wchar_t path[MAX_PATH * 2];
		char name[MAX_PATH];
		if (!args[0])
			InvalidSyntax();
		else if (s_verify.Running())
			Msg("! %s: a verify runs already (%ld %%)", cName, s_verify.Percent());
		else if (!ResolveDemo(args, path))
			Msg("! %s: no demo %s in demos\\ or demos\\_unsaved\\", cName, args);
		else {
			BareName(path, name, sizeof(name));
			Msg("%s: %s, the report follows when it is done", cName, name);
			s_verify.Start(path);
		}
	}
	void Info(TInfo& I) override { strcpy_s(I, "<file>: a name in demos\\ or demos\\_unsaved\\, or a full path"); }
};

// -srm_demo: the switch without an argument; the path comes in the environment, because a command line of the game is short
// (Core.Params) and other switches are searched for in it. Taken away in any case, so that no process of the game inherits it.
wchar_t s_start_path[kStartPathCap];
bool s_start_asked = false;

void TakeStartPath()
{
	static const char kSwitch[] = " -srm_demo";
	const size_t length = sizeof(kSwitch) - 1;
	LPCSTR at = strstr(Core.Params, kSwitch);
	while (at && at[length] && at[length] != ' ')		// a longer switch
		at = strstr(at + length, kSwitch);
	const DWORD n = GetEnvironmentVariableW(kStartVariable, s_start_path, kStartPathCap);
	SetEnvironmentVariableW(kStartVariable, nullptr);
	if (!at)
		return;
	s_start_asked = true;
	if (!n || n >= kStartPathCap || !StartPathGood(s_start_path, n))
		s_start_path[0] = 0;
}

}	// namespace

void srmd::ConsentAsk()
{
	if (!g_srm_consent_notice)
		return;
	PrivacySummary();
	Msg("! srm_demos: no take starts by itself yet. %s", NoticeLine(kNoticeLines - 1, SealKeyIsDevelopment()));
}

ENGINE_API const wchar_t* SRMDemoStartPath()
{
	return s_start_asked ? s_start_path : nullptr;
}

ENGINE_API LPCSTR SRMDemoPluginRefused(HANDLE file, wchar_t* path, u32 cap)
{
	switch (PluginCheck(file, path, cap)) {
	case PS_GOOD:				return nullptr;
	case PS_NO_ROOT:			return "this build has no key to check it with";
	case PS_NO_SIGNATURE:		return "its signature is missing";
	case PS_WRONG_SIGNATURE:	return "its signature is wrong";
	case PS_OLD:				return "it is an old version that this build does not load any more";
	default:					return "it cannot be read";
	}
}

// For xrGame (SRMDemoVerify.h): the browser and the check panel of the demo editor run their own worker thread.
ENGINE_API int SRMDemoVerify(const wchar_t* path, volatile long* cancel, volatile long* percent, IVerifyOut& out)
{
	wchar_t policy[MAX_PATH * 2 + 32];
	PolicyFolder(policy, sizeof(policy) / sizeof(policy[0]));
	const SVerifyOptions options = { policy[0] ? policy : nullptr, nullptr, cancel, percent };
	return VerifyFile(path, options, out);
}

ENGINE_API BOOL SRMDemoReduceName(LPCSTR text, char* out, u32 cap)
{
	SDemoBaseName name;
	const bool ok = ReduceDemoName(text, name);
	strncpy_s(out, cap, name.s, _TRUNCATE);
	return ok ? TRUE : FALSE;
}

void SRMFrameHostRegisterCommands();		// dev/SrmFrameHost.cpp
void SRMVbbRegisterCommands();				// dev/SrmVbbTest.cpp

// Called by CCC_Register (xr_ioc_cmd.cpp). Defaults: SrmRecorder.cpp (J). The limits have lower bounds, so that no
// value empties demos\_unsaved\ or stops every take at once.
void SRMDemoRegisterCommands()
{
	SRecorderSettings& s = g_srm_rec;
	TakeStartPath();
	CMD1(CCC_SrmAutorecord,		"srm_demos_autorecord");
	CMD1(CCC_SrmPrivacyShown,	"srm_demos_privacy_shown");
	CMD1(CCC_SrmAccept,			"srm_demos_accept");
	CMD1(CCC_SrmRecord,			"srm_demos_record");
	CMD4(CCC_SrmInt,			"srm_demos_timer_termination", &s.termination, 0, 2);
	CMD1(CCC_SrmSaveCurrent,	"srm_demos_savecurrent");
	CMD1(CCC_SrmDiscardCurrent,	"srm_demos_discardcurrent");
	{ static CCC_SrmInt x("srm_demos_autosave_min_s", &s.autosave_min_s, 0, 86400, true);	Console->AddCommand(&x); }
	{ static CCC_SrmInt x("srm_demos_keep_unsaved", &s.keep_unsaved, 1, 50, true);			Console->AddCommand(&x); }
	{ static CCC_SrmInt x("srm_demos_unsaved_max_mb", &s.unsaved_max_mb, 256, 1048576, true);	Console->AddCommand(&x); }
	{ static CCC_SrmInt x("srm_demos_min_free_mb", &s.min_free_mb, 64, 1048576, true);		Console->AddCommand(&x); }
	{ static CCC_SrmInt x("srm_demos_max_take_mb", &s.max_take_mb, 64, 1048576, true);		Console->AddCommand(&x); }
	{ static CCC_SrmInt x("srm_demos_world_hz", &s.world_hz, 10, 60);						Console->AddCommand(&x); }
	{ static CCC_SrmInt x("srm_demos_ui_hz", &s.ui_hz, 10, 240);							Console->AddCommand(&x); }
	{ static CCC_SrmInt x("srm_demos_record_world", &s.rec_world, 0, 1);					Console->AddCommand(&x); }
	{ static CCC_SrmInt x("srm_demos_record_ui", &s.rec_ui, 0, 1);							Console->AddCommand(&x); }
	{ static CCC_SrmInt x("srm_demos_record_sound", &s.rec_sound, 0, 1);					Console->AddCommand(&x); }
	{ static CCC_SrmInt x("srm_demos_record_input", &s.rec_input, 0, 1);					Console->AddCommand(&x); }
	{ static CCC_SrmInt x("srm_demos_record_console", &s.rec_console, 0, 1);				Console->AddCommand(&x); }
	{ static CCC_SrmInt x("srm_demos_indicator", &s.indicator, 0, 1);						Console->AddCommand(&x); }
	{ static CCC_SrmInt x("srm_demos_chain_code", &s.chain_code, 0, 1);					Console->AddCommand(&x); }
	CMD1(CCC_SrmChallenge,		"srm_demos_challenge");
	CMD1(CCC_SrmStatus,			"srm_demos_status");
	CMD1(CCC_SrmInfo,			"srm_demos_info");
	CMD1(CCC_SrmVerify,			"srm_demos_verify");
	SRMFrameHostRegisterCommands	();
	SRMVbbRegisterCommands			();
#ifdef SRMD_HAS_SELFCHECK
	// Hook side-effect assertions (D.3).
	{ static CCC_SrmIntUnsaved x("srm_demos_selfcheck", &s.selfcheck, 0, 1);				Console->AddCommand(&x); }
#endif
}
