#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "TasEdSession.h"
#include "TasEdCheckpoints.h"
#include "../TasFrozenWindows.h"

// The editor's self-test (spec 17.3, amendment W5): "tas_editor_selftest [quick|full]" on a session
// standing in Edit with a path.
//   E1   a same-level reload, recorded fast, against the session: its first 200 samples against the path
//        the session had when the self-test began, and the normalized view of its first capture against
//        the capture of the session's first boot at the same tick (the start point; in the early start
//        mode, where the start point cannot be captured, the first checkpoint) without the boot clocks
//        (c_boot_clocks: a reload and a boot from the menu are boots of two kinds); the line names the
//        boot clocks that differ and by how much. Without the first boot's captures (CkAfterHorizon keeps
//        them) the list the session stood in is compared. The test aid "tas_editor_dev perturb_state
//        <chunk.field>" flips that field in the compared copy and ends the self-test after E1;
//   E1b  (full) a boot by disconnect and start, recorded fast, against the same two as E1, bit for bit:
//        the normalized hash of the first capture and every field of the normalized view;
//   E2   render mode against fast: the path recorded with one rendered frame per tick equals the fast
//        path of E1's reload, whatever mode the session had;
//   E3   checkpoints spread over the path (five; full: every one), fast: restore, simulate to the horizon,
//        every sample compared with the recorded one and the state at every checkpoint passed; a failing
//        E3 that changed the path records it again by reload. "tas_editor_selftest quick|full <from> <to>": only
//        the checkpoints with ticks in [from, to], every one of them also in quick. The epoch rule (plan 2026-12-03-tas-loot-live-vs-true A3a) decides
//        each restore: a checkpoint of the world's epoch is restored; for one of a lower world epoch the last checkpoint
//        of the world's epoch before it is; for one of a higher world epoch the session reboots to its tick (the line
//        "epoch rule: reboot ... for=selftest") and runs on from the tick the reboot reached (or restores a checkpoint
//        the reboot captured there);
//   E4   the fast live run against the prediction (full: also the paces real time and pass).
// One line per test, "[tas_editor] selftest <E1|E1b|E2|E3|E4> PASS" or "... FAIL <detail>" (E1 and E1b
// name the two boots they compared; E3's PASS its count, "E3 PASS (<n> restores)"), in full
// mode the performance line "[tas_editor] selftest perf ticks_per_second=<n> preview_200_ticks_ms=<n>"
// (the tick time of the frozen runs of E3, without rendering; informative, the target of spec K12 is
// 50 ms), then "[tas_editor] selftest done pass=<n> fail=<n>". The session ends in Edit at the playhead it
// had, with the path the self-test recorded last. When that path equals the one the session had, the status,
// the verdict and the kept live run the session had are put back ("[tas_editor] selftest: the status and the
// verdict of the session are put back"); otherwise they are the self-test's own ("[tas_editor] selftest:
// the path differs from the session's: the status and the verdict are the self-test's"; minor 19 of the
// whole-branch review).
//
// "tas_editor_selftest interactive <file>" (scenario checkpoints): interactive mode on, twenty texts in
// consecutive frames, the file's text with "@YAW@" replaced by 11 to 30, interactive mode off.

namespace tased {

namespace {
	const char* const	c_log_prefix	= "[tas_editor]";
	const u32			c_e1_samples	= 200;
	const u32			c_e3_quick		= 5;
	const u32			c_ia_texts		= 20;
	const u32			c_first_kept	= 4;	// captures of the boot the session stood in that E1 and E1b may compare
	const char* const	c_ia_mark		= "@YAW@";

	// The boot clocks (fix round 3 of Task 11, the controller's ruling on I-A): the fields in which a
	// same-level reload stands at the start point apart from a boot from the main menu, while the samples
	// of both runs are equal (measured by the checkpoints' fix round 1 of Task 12, in both start modes).
	// The same-level load runs on inside lockstep and its loading frames advance the logical clock; the
	// boot from the menu passes through lockstep entry, whose clock jump (CLevel::tas_on_clock_jump)
	// makes the load cost no game time. E1 compares the two start states without these fields and prints
	// by how much each differs; every other field that differs fails E1. They stay in the savestate's
	// description and in its hash (E1b compares two boots of one kind bit for bit).
	// The game path reads the game-time fields only as differences of each other (the condition's delta
	// of every tick is GetGameTime() less m_iLastTimeCalled; the update's game time becomes the client's
	// anchor at the next tick), and the weather reads the environment pair so: the fields of one group
	// (c_boot_clock_groups, fix round 4 of Task 11, I-1) must differ by one amount, else E1 fails and
	// names the pair; the line prints each group's common offset.
	const char* const	c_boot_clocks[]	= {
		"net.m_qwStartGameTime",				// the client's game-time anchor (game_GameState), taken from the server's game time at the load: +100 ms, one 10 ms tick at the time factor 10
		"conditions.m_iLastTimeCalled",			// the condition's last update in game time (CEntityCondition::UpdateConditionTime), which follows that anchor
		"net.packet.update_game_time",			// the server's game time in its update to the client in the client's queue (game_sv_GameState::net_Export_GameTime)
		"net.m_qwEStartGameTime",				// the environment's game-time anchor (game_GameState): +3100 ms in the start mode 0, +72700 ms in the early start mode
		"net.packet.update_environment_time",	// the environment's game time in that update
		"net.net_Time_LastUpdate",				// the client's last send (IPureClient), the send phase: 1 tick earlier in the start mode 0, 3 in the early start mode
		// material.m_time_to_step was here: since Task 18 of plan 2 it is in the cosmetic chunk actor_view
		// (nothing reads it; uninitialised heap), neither compared nor hashed.
	};
	const u32			c_boot_clock_groups[]	= {
		1,	// game time
		1,
		1,
		2,	// environment time
		2,
		0,
	};
	const u32			c_boot_clock_count	= sizeof(c_boot_clocks) / sizeof(c_boot_clocks[0]);

	// The test aid "tas_editor_dev perturb_state <chunk.field>" (TasEdSelftestPerturbState): the next E1
	// flips the lowest bit of that field in the reload's capture before it compares, and that self-test
	// ends after E1. "" when none.
	string128			s_e1_perturb	= "";

	// "tas_editor_selftest quick|full <from> <to>" (TasEdSelftestE3Range): the next self-test's E3 restores only checkpoints
	// with ticks in [from, to].
	u32					s_e3_from		= 0;
	u32					s_e3_to			= u32(-1);
}

struct SEdSelftest {
	enum EStep { eBegin = 0, eE1, eE1b, eE2, eE3, eE4Start, eE4, eEnd };
	bool				full;
	EStep				step;
	u32					pass, fail;
	CPath				orig;
	CPath				begin_path;		// the path the session had: the status and the verdict belong to it
	SStatus				begin_status;	// the status and the verdict the session had
	CPath				begin_live;		// the kept live run the verdict judged
	bool				begin_live_valid;
	CPath				fast;			// the path of E1's reload, recorded fast: E2 compares the rendered one with it
	u32					orig_playhead;
	bool				orig_render;
	u32					hash_tick;
	std::vector<u32>	first_ticks;	// their session ticks
	std::vector<SStateBlob>	first;		// the captures of the first boot: E1 compares the first one the second boot has at the same tick
	bool				first_boot;		// they are the session's first boot's (else those of the boot the session stood in)
	bool				hash_valid;
	std::string			e1_perturb;		// the field the perturb aid flips in E1's comparison; the self-test then ends after E1
	std::vector<u32>	e3;				// indices of the checkpoints E3 restores, in the order of their ticks
	std::vector<u32>	e3_ticks;
	u32					e3_next;
	bool				e3_running, e3_failed, e3_horizon;
	std::string			e3_detail;
	u32					e3_from, e3_to;		// E3's tick range
	u32					e3_reboot;			// the tick the epoch rule's reboot of E3 goes to, u32(-1) when none is under way
	u32					e4_next;
	SEdSelftest() : full(false), step(eBegin), pass(0), fail(0), begin_live_valid(false), orig_playhead(0), orig_render(false), hash_tick(0), first_boot(false), hash_valid(false),
		e3_next(0), e3_running(false), e3_failed(false), e3_horizon(false), e3_from(0), e3_to(u32(-1)), e3_reboot(u32(-1)), e4_next(0) {}
};

struct SIaSelftest {
	std::string			text;
	u32					fed;
	SIaSelftest() : fed(0) {}
};

void CSession::RequestEditorSelftest(int kind, LPCSTR file)
{
	SCheckpoints& ck			= Ck();
	if (kind == 2)
	{
		if (m_state != eStateEdit)
		{
			Msg					("%s error: selftest interactive needs a session standing in Edit", c_log_prefix);
			FlushLog			();
			return;
		}
		string_path				relative, path;
		_snprintf_s				(relative, sizeof(relative), _TRUNCATE, "tas_tests\\%s", file ? file : "");
		FS.update_path			(path, "$app_data_root$", relative);
		FILE* f					= file && file[0] ? fopen(path, "rb") : 0;
		if (!f)
		{
			Msg					("%s error: cannot read %s", c_log_prefix, path);
			FlushLog			();
			return;
		}
		SIaSelftest* t			= xr_new<SIaSelftest>();
		char					buffer[4096];
		size_t					got;
		while ((got = fread(buffer, 1, sizeof(buffer), f)) > 0)
			t->text.append		(buffer, got);
		fclose					(f);
		if (t->text.find(c_ia_mark) == std::string::npos || ck.interactive_test)
		{
			Msg					("%s error: selftest interactive needs a text with %s and no other interactive test", c_log_prefix, c_ia_mark);
			FlushLog			();
			xr_delete			(t);
			return;
		}
		ck.interactive_test		= t;
		return;
	}
	if (ck.selftest || m_state != eStateEdit || !m_path.Size() || m_selftest)
	{
		Msg						("%s error: selftest needs a session standing in Edit with a path", c_log_prefix);
		FlushLog				();
		return;
	}
	ck.selftest					= xr_new<SEdSelftest>();
	ck.selftest->full			= kind == 1;
	ck.selftest->e3_from		= s_e3_from;
	ck.selftest->e3_to			= s_e3_to;
	s_e3_from					= 0;
	s_e3_to						= u32(-1);
	if (ck.selftest->e3_from != 0 || ck.selftest->e3_to != u32(-1))
		Msg						("%s selftest %s begin e3_range=%u..%u", c_log_prefix, kind == 1 ? "full" : "quick", ck.selftest->e3_from, ck.selftest->e3_to);
	else
		Msg						("%s selftest %s begin", c_log_prefix, kind == 1 ? "full" : "quick");
	FlushLog					();
}

namespace {
	// pair: the two boots E1 and E1b compared, appended to their line.
	void result(SEdSelftest& st, LPCSTR name, bool ok, LPCSTR detail, LPCSTR pair = 0)
	{
		if (ok)	++st.pass;
		else	++st.fail;
		std::string	compared;
		if (pair)
			compared = std::string(" (") + pair + ")";
		if (ok)	Msg("%s selftest %s PASS%s", c_log_prefix, name, compared.c_str());
		else	Msg("%s selftest %s FAIL %s%s", c_log_prefix, name, detail, compared.c_str());
		FlushLog();
	}

	// The two boots E1 or E1b compared: the session's path and first boot (or the boot it stood in) against
	// the boot of the test.
	std::string boot_pair(const SEdSelftest& st, LPCSTR test_boot)
	{
		std::string	text = st.first_boot ? "the session's first boot" : "the boot the session stood in";
		return		text + " against " + test_boot;
	}

	// The first difference of the first count samples, as "tick <n> field <f>", or "" when equal.
	std::string first_difference(const CPath& a, const CPath& b, u32 count)
	{
		if (count > a.Size())	count = (u32)a.Size();
		std::string				field;
		const u32 shorter		= (u32)(b.Size() < count ? b.Size() : count);
		const int at			= CPath::FirstDifference(a, b, shorter, field);
		char					text[160];
		if (at >= 0)
			sprintf_s			(text, sizeof(text), "tick %d field %s", at, field.c_str());
		else if (shorter < count)
			sprintf_s			(text, sizeof(text), "tick %u field path.length (%u samples, wanted %u)", shorter, (u32)b.Size(), count);
		else
			return				std::string();
		return text;
	}

	// The normalized hashes of two captures of the same tick in two boots: "" in text when equal, else the
	// hashes and the first field of the normalized view that differs (StateNormalizedDiff); every
	// differing field is logged for the report.
	void hash_difference(const SStateBlob& first, const SStateBlob& now, int checkpoint, LPCSTR test, char (&text)[192])
	{
		text[0]					= 0;
		const u32 a				= StateNormalizedHash(first);
		const u32 b				= StateNormalizedHash(now);
		string128				field;
		string1024				all;
		const bool same			= StateNormalizedDiff(first, now, field, &all);
		if (a == b && same)
			return;
		_snprintf_s				(text, sizeof(text), _TRUNCATE, "start hash %08X against %08X at checkpoint %d, first field %s",
								 b, a, checkpoint, same ? "none (the hash differs alone)" : field);
		Msg						("%s selftest %s normalized differences: %s", c_log_prefix, test, all[0] ? all : "none");
		FlushLog				();
	}
}

// The first capture of this boot that the first boot has at the same tick (in the early start mode the
// first possible capture can fall on another tick in each boot): its index in the list and in st.first,
// false when there is none.
static bool start_capture_pair(SCheckpoints& ck, SEdSelftest& st, int& at, int& old)
{
	at = -1; old = -1;
	for (size_t i = 0; i < ck.list.size() && at < 0; ++i)
		for (size_t k = 0; k < st.first.size() && at < 0; ++k)
			if (st.first_ticks[k] == ck.list[i]->tick)
			{
				at				= (int)i;
				old				= (int)k;
			}
	if (st.hash_valid && at >= 0)
		st.hash_tick			= ck.list[at]->tick;
	return						st.hash_valid && at >= 0;
}

// E1, a boot of the other kind: the start state of this boot against the first boot's without the boot
// clocks (c_boot_clocks); "" when nothing else differs. clocks: the boot clocks that differ, each with
// both values and by how much the reload's differs, "none" when none does.
static std::string start_state_difference(SCheckpoints& ck, SEdSelftest& st, std::string& clocks)
{
	clocks						= "none";
	int at, old;
	if (!start_capture_pair(ck, st, at, old))
		return					"no capture of both boots at the same tick to compare";
	SStateBlob					now = ck.list[at]->blob;
	char						text[256];
	if (!st.e1_perturb.empty())
	{
		// The perturb aid: the lowest bit of one field flipped in the copy that is compared.
		u32 offset = 0, size = 0;
		if (!StateFieldOffset(now, st.e1_perturb.c_str(), offset, size) || !size)
		{
			sprintf_s			(text, sizeof(text), "the perturbed field %s is not in the capture", st.e1_perturb.c_str());
			return				text;
		}
		now.bytes[offset]		^= 1;
		Msg						("%s selftest E1 perturbed %s", c_log_prefix, st.e1_perturb.c_str());
		FlushLog				();
	}
	STATIC_CHECK				(sizeof(c_boot_clock_groups) / sizeof(c_boot_clock_groups[0]) == c_boot_clock_count, every_boot_clock_has_a_group);
	string128					field;
	string1024					all, listed;
	const bool same				= StateNormalizedDiff(st.first[old], now, field, &all, c_boot_clocks, c_boot_clock_count, &listed, c_boot_clock_groups);
	if (listed[0])
		clocks					= listed;
	if (same)
		return					std::string();
	sprintf_s					(text, sizeof(text), "start state at checkpoint %d differs outside the boot clocks, first field %s", at, field);
	Msg							("%s selftest E1 normalized differences: %s", c_log_prefix, all[0] ? all : "none");
	FlushLog					();
	return						text;
}

// E1b, a boot of the same kind: the normalized hash of the start capture against the first boot's, and
// every field of the normalized view; "" when equal.
static std::string start_hash_difference(SCheckpoints& ck, SEdSelftest& st, LPCSTR test)
{
	int at, old;
	char						text[192];
	if (!start_capture_pair(ck, st, at, old))
		sprintf_s				(text, sizeof(text), "no capture of both boots at the same tick to compare");
	else
		hash_difference			(st.first[old], ck.list[at]->blob, at, test, text);
	return						text;
}

// PlanFrame (CkPlan): the steps of the self-test, each started when the session stands in Edit with
// nothing pending, and the frames of the interactive test.
void CSession::EdSelftestPlan()
{
	SCheckpoints& ck			= Ck();
	if (ck.interactive_test && m_state != eStateIdle && m_state != eStateClosing)
	{
		SIaSelftest& t			= *ck.interactive_test;
		if (!t.fed)
			SetInteractive		(true);
		if (t.fed < c_ia_texts)
		{
			++t.fed;
			std::string			text = t.text;
			char				value[16];
			sprintf_s			(value, sizeof(value), "%u", 10 + t.fed);
			for (size_t at = text.find(c_ia_mark); at != std::string::npos; at = text.find(c_ia_mark, at))
				text.replace	(at, strlen(c_ia_mark), value);
			RequestSetText		(text);
		}
		else
		{
			SetInteractive		(false);
			Msg					("%s selftest interactive fed=%u last=%u", c_log_prefix, t.fed, 10 + t.fed);
			FlushLog			();
			xr_delete			(ck.interactive_test);
		}
	}
	else if (ck.interactive_test && (m_state == eStateIdle || m_state == eStateClosing))
		xr_delete				(ck.interactive_test);

	if (!ck.selftest)
		return;
	SEdSelftest& st				= *ck.selftest;
	if (m_state == eStateIdle || m_state == eStateClosing)
	{
		EdSelftestDrop			();
		return;
	}
	// E4: a live run always ends: PushLiveSample ends one that runs far past the prediction, LivePausedFrame one that the
	// script keeps paused (design 2026-11-25-tas-pulses-keep-prediction, 10)
	// (M7: the pause the self-test asked for before acted later than that, so it never acted).
	if (m_state != eStateEdit || m_req_seek || m_req_text || m_req_reset || m_req_live || ck.mismatch_due || ck.return_to != u32(-1) || ck.recheck_due)
		return;

	switch (st.step)
	{
	case SEdSelftest::eBegin:
		st.orig					= m_path;
		st.begin_path			= m_path;
		st.begin_status			= m_status;
		st.begin_live			= m_live;
		KeepLiveThrowsCopy		();     // and its throws
		st.begin_live_valid		= m_live_valid;
		st.orig_playhead		= m_playhead;
		st.orig_render			= m_sim_render;
		// The captures of the session's first boot (CkAfterHorizon keeps the first ones: in the early start
		// mode the return to tick 0 reloads and drops the list); without them, the first ones of the list as
		// it stands (not every blob: E1 compares one).
		st.first_boot			= !ck.first_boot.empty();
		if (st.first_boot)
		{
			st.first			= ck.first_boot;
			st.first_ticks		= ck.first_boot_ticks;
		}
		else
			for (size_t i = 0; i < ck.list.size() && i < c_first_kept; ++i)
			{
				st.first.push_back	(ck.list[i]->blob);
				st.first_ticks.push_back(ck.list[i]->tick);
			}
		st.hash_valid			= !st.first.empty();
		st.e1_perturb			= s_e1_perturb;
		s_e1_perturb[0]			= 0;
		st.step					= SEdSelftest::eE1;
		SetSimRender			(false);	// E1 is recorded fast, whatever mode the session has (M6)
		StartReset				(u32(-1), true);
		return;

	case SEdSelftest::eE1:
	{
		// A boot of the other kind: the samples, and the start state without the boot clocks (I-A).
		std::string				detail = first_difference(st.orig, m_path, c_e1_samples);
		std::string				clocks = "not compared";
		if (detail.empty())
			detail				= start_state_difference(ck, st, clocks);
		result					(st, "E1", detail.empty(), detail.c_str(), (boot_pair(st, "a same-level reload") + "; boot clocks: " + clocks).c_str());
		st.fast					= m_path;	// E2 compares the rendered path with this fast one
		if (!st.e1_perturb.empty())
		{
			// The perturb aid tests E1 alone: the self-test ends here, in the mode and at the playhead it found.
			st.step				= SEdSelftest::eEnd;
			SetSimRender		(st.orig_render);
			if (m_playhead != st.orig_playhead || m_cursor != m_playhead)
			{
				m_req_seek		= true;
				m_req_seek_tick	= st.orig_playhead;
			}
			return;
		}
		if (st.full)
		{
			st.step				= SEdSelftest::eE1b;
			ck.force_level_boot	= true;
			StartReset			(u32(-1), true);
			return;
		}
	}
		// E2
		st.step					= SEdSelftest::eE2;
		SetSimRender			(true);
		StartReset				(u32(-1), true);
		return;

	case SEdSelftest::eE1b:
	{
		// The samples, and the normalized hash of the first capture as in E1 (fix round 2 of Task 11).
		std::string				detail = first_difference(st.orig, m_path, c_e1_samples);
		if (detail.empty())
			detail				= start_hash_difference(ck, st, "E1b");
		result					(st, "E1b", detail.empty(), detail.c_str(), boot_pair(st, "a boot by disconnect and start").c_str());
		st.step					= SEdSelftest::eE2;
		SetSimRender			(true);
		StartReset				(u32(-1), true);
		return;
	}

	case SEdSelftest::eE2:
	{
		// Rendered against the fast path of E1's reload, whatever mode the session had (M6).
		SetSimRender			(false);	// E3 runs fast: its ticks give the performance line
		const std::string		detail = first_difference(st.fast, m_path, (u32)st.fast.Size());
		result					(st, "E2", detail.empty() && m_path.Size() == st.fast.Size(), detail.empty() ? "path.length" : detail.c_str());
		// E3: the checkpoints to restore.
		// Only checkpoints with a sample after them (the boundary after the horizon's tick is captured too).
		// Within the range of "tas_editor_selftest quick|full <from> <to>": every checkpoint of the range, also in quick.
		std::vector<u32>		usable;
		for (u32 i = 0; i < ck.list.size() && ck.list[i]->tick + 1 < m_path.Size(); ++i)
			if (ck.list[i]->tick >= st.e3_from && ck.list[i]->tick <= st.e3_to)
				usable.push_back	(i);
		const u32 count			= (u32)usable.size();
		const bool ranged		= st.e3_from != 0 || st.e3_to != u32(-1);
		if (st.full || ranged || count <= c_e3_quick)
			for (u32 i = 0; i < count; ++i)
				st.e3.push_back	(usable[i]);
		else
			for (u32 k = 0; k < c_e3_quick; ++k)
			{
				const u32 i		= usable[k * (count - 1) / (c_e3_quick - 1)];
				if (st.e3.empty() || st.e3.back() != i)
					st.e3.push_back	(i);
			}
		for (size_t i = 0; i < st.e3.size(); ++i)
			st.e3_ticks.push_back	(ck.list[st.e3[i]]->tick);
		st.orig					= m_path;     // E3 compares with the path the checkpoints belong to
		st.step					= SEdSelftest::eE3;
		ck.perf_on				= true;
		ck.perf_ticks			= 0;
		ck.perf_ms				= 0.f;
		ck.perf_clock.Start		();
		if (st.e3.empty())
		{
			st.e3_failed		= true;
			st.e3_detail		= "no checkpoint";
		}
	}
		// fall through: the first restore
	case SEdSelftest::eE3:
		if (st.e3_running)
		{
			st.e3_running		= false;
			if (!st.e3_failed && !st.e3_horizon)
			{
				st.e3_failed	= true;
				char			text[96];
				sprintf_s		(text, sizeof(text), "checkpoint %u: the run ended at tick %u before its horizon", st.e3_ticks[st.e3_next - 1], m_cursor);
				st.e3_detail	= text;
			}
			else if (!st.e3_failed)
			{
				const std::string	detail = first_difference(st.orig, m_path, (u32)st.orig.Size());
				if (!detail.empty() || m_path.Size() != st.orig.Size())
				{
					st.e3_failed	= true;
					char		text[192];
					sprintf_s	(text, sizeof(text), "checkpoint %u: %s", st.e3_ticks[st.e3_next - 1], detail.empty() ? "path.length" : detail.c_str());
					st.e3_detail	= text;
				}
			}
		}
		if (!st.e3_failed && (st.e3_next < st.e3.size() || st.e3_reboot != u32(-1)))
		{
			// The list is the one E2 recorded: the restored runs pass the checkpoints and add none. After a reboot of the
			// epoch rule it is the one the reboot captured.
			const bool rebooted	= st.e3_reboot != u32(-1);
			const u32 tick		= rebooted ? st.e3_reboot : st.e3_ticks[st.e3_next];
			st.e3_reboot		= u32(-1);
			int index			= -1;
			for (size_t i = 0; i < ck.list.size() && index < 0; ++i)
				if (ck.list[i]->tick == tick)
					index		= (int)i;
			if (!rebooted)
				++st.e3_next;
			// The epoch rule (A3a).
			const SEpochDecision	rule = CkEpochDecision(ck, index);
			if (rule.kind == eEpochReboot && !rebooted)
			{
				CkEpochReboot	(TasFrozenEpoch(), rule.target_epoch, tick, "selftest");
				st.e3_reboot	= tick;
				StartReset		(tick, false);
				return;
			}
			if (rule.kind == eEpochForward)
				index			= rule.index;
			else if (rule.kind == eEpochReboot)
				index			= -1;			// a second reboot for one checkpoint: its epoch is not the reboot's world's
			if (rebooted && index < 0 && m_cursor == tick && m_state == eStateEdit)
			{
				// The reboot stopped at the tick (a run that stops at its target captures there only on the next boundary): the
				// world reached by reload goes on from there, every sample compared, as from a restore.
				ck.run			= eCkRunSelftest;
				ck.run_from		= m_cursor;
				ck.checked		= true;
				ck.check_until	= (u32)m_path.Size();
				st.e3_running	= true;
				st.e3_horizon	= false;
				RunTo			(u32(-1), eStateSimulating);
				return;
			}
			string128			error;
			if (index < 0 || !CkRestore((u32)index, error))
			{
				st.e3_failed	= true;
				char			text[192];
				sprintf_s		(text, sizeof(text), "checkpoint %u: restore %s", tick, index < 0 ? "lost" : error);
				st.e3_detail	= text;
			}
			else
			{
				if (m_cursor == 0)
					m_armed		= true;
				else
					TASEdSwapProgram	(m_program);
				ck.run			= eCkRunSelftest;
				ck.checked		= true;
				ck.check_until	= (u32)m_path.Size();
				st.e3_running	= true;
				st.e3_horizon	= false;
				RunTo			(u32(-1), eStateSimulating);
				return;
			}
		}
		ck.perf_on				= false;
		{
			char				text[64];
			sprintf_s			(text, sizeof(text), "%u restores", (u32)st.e3_next);
			// A pass names its restores: "E3 PASS (<n> restores)" (a scenario can tell a range with no checkpoint apart).
			result				(st, "E3", !st.e3_failed, st.e3_failed ? st.e3_detail.c_str() : text, st.e3_failed ? 0 : text);
		}
		if (st.full)
		{
			const float ms		= ck.perf_ms > 0.f ? ck.perf_ms : 1.f;
			Msg					("%s selftest perf ticks_per_second=%u preview_200_ticks_ms=%u", c_log_prefix,
								 (u32)(float(ck.perf_ticks) * 1000.f / ms), ck.perf_ticks ? (u32)(200.f * ms / float(ck.perf_ticks)) : 0);
			FlushLog			();
		}
		st.step					= SEdSelftest::eE4Start;
		// A failing E3 can leave the path changed (a late horizon appends samples, an early one shortens the
		// path): it is recorded again by reload before E4 (M7).
		if (st.e3_failed && (m_path.Size() != st.orig.Size() || !first_difference(st.orig, m_path, (u32)st.orig.Size()).empty()))
		{
			Msg					("%s selftest E3 left the path changed: it is recorded again", c_log_prefix);
			FlushLog			();
			StartReset			(u32(-1), true);
			return;
		}
		// fall through: E4
	case SEdSelftest::eE4Start:
		st.step					= SEdSelftest::eE4;
		st.e4_next				= 0;
		// Every pace is judged on its own live run's verdict: a run refused, stopped or "unchanged" leaves
		// NEVER, never the verdict of the run before (C-M24 of the whole-branch review).
		m_status.verify			= eVerifyNever;
		m_status.verify_tick	= u32(-1);
		m_status.verify_reason[0]	= 0;
		StartLive				(2);
		return;

	case SEdSelftest::eE4:
	{
		static const int		paces[3] = { 2, 0, 1 };
		static const char* const	names[3] = { "fast", "realtime", "pass" };
		const bool ok			= m_status.verify == eVerifyVerified || m_status.verify == eVerifyVerifiedAlone || m_status.verify == eVerifyVerifiedLockstepOnly;
		char					text[320];
		sprintf_s				(text, sizeof(text), "%s: verify %d tick %d %s", names[st.e4_next], (int)m_status.verify,
								 m_status.verify_tick == u32(-1) ? -1 : (int)m_status.verify_tick, m_status.verify_reason);
		result					(st, "E4", ok, text);
		++st.e4_next;
		if (st.full && st.e4_next < 3)
		{
			m_status.verify		= eVerifyNever;
			m_status.verify_tick	= u32(-1);
			m_status.verify_reason[0]	= 0;
			StartLive			(paces[st.e4_next]);
			return;
		}
		st.step					= SEdSelftest::eEnd;
		SetSimRender			(st.orig_render);
		if (m_playhead != st.orig_playhead || m_cursor != m_playhead)
		{
			m_req_seek			= true;
			m_req_seek_tick		= st.orig_playhead;
		}
		return;
	}

	case SEdSelftest::eEnd:
		// The status and the verdict belong to the path: put back when the path is the session's (minor 19).
		if (m_path.Size() == st.begin_path.Size() && first_difference(st.begin_path, m_path, (u32)m_path.Size()).empty())
		{
			m_status			= st.begin_status;
			m_live				= st.begin_live;
			PutBackLiveThrowsCopy	();
			m_live_valid		= st.begin_live_valid;
			Msg					("%s selftest: the status and the verdict of the session are put back", c_log_prefix);
		}
		else
			Msg					("%s selftest: the path differs from the session's: the status and the verdict are the self-test's", c_log_prefix);
		Msg						("%s selftest done pass=%u fail=%u", c_log_prefix, st.pass, st.fail);
		FlushLog				();
		xr_delete				(ck.selftest);
		Changed					();
		return;
	}
}

// A self-test that does not reach its end (the session closes or ends): both objects deleted, the
// render mode the self-test found put back (E1b and E2 switch it), the performance count off.
void CSession::EdSelftestDrop()
{
	SCheckpoints& ck			= Ck();
	s_e1_perturb[0]				= 0;	// the perturb aid belongs to one session (CkSessionReset)
	if (ck.selftest)
	{
		if (ck.selftest->step != SEdSelftest::eBegin)
			SetSimRender		(ck.selftest->orig_render);
		xr_delete				(ck.selftest);
	}
	xr_delete					(ck.interactive_test);
	ck.perf_on					= false;
}

// E3: a restored run left the recorded path. It ends there, in Edit; the recorded path is kept.
bool CSession::EdSelftestSampleDiffers(LPCSTR field)
{
	SCheckpoints& ck			= Ck();
	if (ck.selftest)
	{
		SEdSelftest& st			= *ck.selftest;
		st.e3_failed			= true;
		char					text[192];
		sprintf_s				(text, sizeof(text), "checkpoint %u: tick %u field %s", ck.run_from, m_cursor, field);
		st.e3_detail			= text;
	}
	ck.run						= eCkRunNone;
	m_compare					= false;
	m_target					= u32(-1);
	m_state						= eStateEdit;
	m_playhead					= m_cursor;
	Changed						();
	return true;
}

void CSession::EdSelftestStateDiffers(LPCSTR field)
{
	string128					name;
	strcpy_s					(name, sizeof(name), field);
	EdSelftestSampleDiffers		(name);
}

void CSession::EdSelftestAfterHorizon()
{
	SCheckpoints& ck			= Ck();
	if (ck.selftest)
		ck.selftest->e3_horizon	= true;
}

}

// TasEdConsole.cpp: "tas_editor_selftest quick|full <from> <to>": the next self-test's E3 range.
void TasEdSelftestE3Range(u32 from, u32 to)
{
	tased::s_e3_from				= from;
	tased::s_e3_to					= to;
}

// TasEdDevHost.cpp: "tas_editor_dev perturb_state <chunk.field>" ("-" clears).
void TasEdSelftestPerturbState(LPCSTR field)
{
	strncpy_s						(tased::s_e1_perturb, sizeof(tased::s_e1_perturb), field && xr_strcmp(field, "-") ? field : "", _TRUNCATE);
}
