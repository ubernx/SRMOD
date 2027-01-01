// Standalone unit test of srm_demo/rec/SrmTakeMachine and SrmTakeFiles (not part of any vcxproj). From Git Bash
// at the root of the repository, plain and with the arithmetic of the game:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_take_machine_test ../srm_demo/rec/SrmTakeMachine.cpp ../srm_demo/rec/SrmTakeFiles.cpp"
//   ... and the same line with /arch:SSE /fp:fast /DSRM_TEST_X87_24
//
//   intermediate/srm_tests_bin/srm_take_machine_test/srm_take_machine_test.exe          all checks
//   intermediate/srm_tests_bin/srm_take_machine_test/srm_take_machine_test.exe table    prints the state table
//
// The file part works in a folder of its own below the temporary folder and deletes it again.
#include "srm_demo/rec/SrmTakeMachine.h"
#include "srm_demo/rec/SrmTakeFiles.h"

#if defined(_WINDOWS_) || defined(_WINDEF_)
#error a header of srm_demo/rec includes a Windows header
#endif

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <float.h>
#include <stdio.h>
#include <string.h>
#include <set>
#include <string>
#include <thread>
#include <vector>

using namespace srmd;

static int g_fail = 0, g_checks = 0;

static void check(bool ok, const std::string& what)
{
	++g_checks;
	if (ok) return;
	printf("FAIL: %s\n", what.c_str());
	++g_fail;
}

static void is(const std::string& got, const std::string& want, const std::string& what)
{
	check(got == want, what + ": " + got + ", expected " + want);
}

static const uint64_t S = 1000000;	// one second in microseconds

// ---------------------------------------------------------------------------------------------
// The state table
// ---------------------------------------------------------------------------------------------

static const char* const EVENT_NAMES[] = { "PROCESS_START", "RECORD_ON", "RECORD_OFF", "TIMER_START", "TIMER_RESET",
	"QUIT", "EDITOR_OPEN", "EDITOR_CLOSED", "TAS_SESSION", "TAS_SESSION_CLOSED", "DISK_LOW", "WRITE_ERROR",
	"SIZE_LIMIT", "SAVECURRENT", "DISCARD", "PLUGIN" };
static const int EVENT_COUNT = 16;

enum { IDLE = 1, OFF = 2, GONE = 4, EDITOR = 8, TAS = 16, REC = 32, SHORTRUN = 64, LONGRUN = 128, DONE = 256 };
static const int STATES[] = { IDLE, OFF, GONE, EDITOR, TAS, REC, SHORTRUN, LONGRUN, DONE };
static const char* const STATE_NAMES[] = { "idle", "off", "quit", "editor", "tas", "rec", "rec+short", "rec+long",
	"rec+done" };
static const int STATE_COUNT = 9;
static const int STOPPED = IDLE | OFF | GONE | EDITOR | TAS;
static const int RUNS = SHORTRUN | LONGRUN | DONE;
static const int GOOD = LONGRUN | DONE;
static const int RECORDING = REC | RUNS;

static std::string text(const STakeDecision& d)
{
	std::string s;
	auto add = [&](const std::string& word) { if (!s.empty()) s += ' '; s += word; };
	if (d.actions & TA_END) add("end" + std::to_string((int)d.end_reason));
	if (d.actions & TA_SAVE_ENDED) add("save");
	if (d.actions & TA_START) add("start");
	if (d.actions & TA_SNAPSHOT) add(d.end_reason == 7 ? "snapshot" : "snapshot?");
	if (d.actions & TA_MOVE_HELD) add("move-held");
	if (d.actions & TA_MOVE_OLD) add("move-old");
	if (d.actions & TA_DELETE_HELD) add("delete-held");
	if (d.actions & TA_DELETE_OLD) add("delete-old");
	if (d.actions & TA_RECORDING_OFF) add("off");
	if (d.actions & TA_NOTHING_TO_SAVE) add("nothing");
	if (d.actions & TA_RESTART_FIRST) add("restart");
	if (d.actions >= 2048) add("?");
	if (!(d.actions & (TA_END | TA_SNAPSHOT)) && d.end_reason) add("reason?");
	return s.empty() ? "-" : s;
}

static STakeMachineFacts facts_of(int state)
{
	STakeMachineFacts f = {};
	f.timer_running = state == SHORTRUN || state == LONGRUN;
	f.timer_finished = state == DONE;
	f.run_rta_us = state == SHORTRUN ? 5 * S : state == LONGRUN ? 500 * S : state == DONE ? 1800 * S : 0;
	return f;
}

static CTakeMachine machine_in(int state)
{
	CTakeMachine m;
	const STakeSettings s = { 1, false, 10 };
	const STakeMachineFacts none = {};
	if (state & (RECORDING | OFF | GONE)) m.On(TE_RECORD_ON, s, none);
	if (state == OFF) m.On(TE_RECORD_OFF, s, none);
	if (state == GONE) m.On(TE_QUIT, s, none);
	if (state == EDITOR) m.On(TE_EDITOR_OPEN, s, none);
	if (state == TAS) m.On(TE_TAS_SESSION, s, none);
	if (state & RUNS) m.On(TE_TIMER_START, s, none);
	return m;
}

// "start?" stands for "start" with srm_demos_autorecord 1 and for nothing with 0.
struct SRow { ETakeEvent e; int states; const char* mode0; const char* mode1; const char* mode2; };

static const SRow TABLE[] =
{
	{ TE_PROCESS_START, IDLE, "start?", "start?", "start?" },
	{ TE_PROCESS_START, OFF | GONE | EDITOR | TAS | RECORDING, "-", "-", "-" },

	{ TE_RECORD_ON, IDLE | OFF, "start", "start", "start" },
	{ TE_RECORD_ON, GONE | EDITOR | TAS | RECORDING, "-", "-", "-" },

	{ TE_RECORD_OFF, STOPPED, "-", "-", "-" },
	{ TE_RECORD_OFF, REC | SHORTRUN, "end1", "end1", "end1" },
	{ TE_RECORD_OFF, GOOD, "end1", "end1", "end1 save" },

	{ TE_TIMER_START, STOPPED | RECORDING, "-", "-", "-" },

	{ TE_TIMER_RESET, STOPPED | REC, "-", "-", "-" },
	{ TE_TIMER_RESET, SHORTRUN, "-", "end3 start?", "end3 start?" },
	{ TE_TIMER_RESET, GOOD, "-", "end3 start?", "end3 save start?" },

	{ TE_QUIT, STOPPED, "-", "-", "-" },
	{ TE_QUIT, REC | SHORTRUN, "end2", "end2", "end2" },
	{ TE_QUIT, GOOD, "end2", "end2", "end2 save" },

	{ TE_EDITOR_OPEN, STOPPED, "-", "-", "-" },
	{ TE_EDITOR_OPEN, REC | SHORTRUN, "end4", "end4", "end4" },
	{ TE_EDITOR_OPEN, GOOD, "end4", "end4", "end4 save" },

	{ TE_EDITOR_CLOSED, EDITOR, "start?", "start?", "start?" },
	{ TE_EDITOR_CLOSED, IDLE | OFF | GONE | TAS | RECORDING, "-", "-", "-" },

	{ TE_TAS_SESSION, STOPPED, "-", "-", "-" },
	{ TE_TAS_SESSION, REC | SHORTRUN, "end9", "end9", "end9" },
	{ TE_TAS_SESSION, GOOD, "end9", "end9", "end9 save" },

	{ TE_TAS_SESSION_CLOSED, TAS, "start?", "start?", "start?" },
	{ TE_TAS_SESSION_CLOSED, IDLE | OFF | GONE | EDITOR | RECORDING, "-", "-", "-" },

	{ TE_DISK_LOW, IDLE | EDITOR | TAS, "off", "off", "off" },
	{ TE_DISK_LOW, OFF | GONE, "-", "-", "-" },
	{ TE_DISK_LOW, RECORDING, "end5 off", "end5 off", "end5 off" },

	{ TE_WRITE_ERROR, IDLE | EDITOR | TAS, "off", "off", "off" },
	{ TE_WRITE_ERROR, OFF | GONE, "-", "-", "-" },
	{ TE_WRITE_ERROR, RECORDING, "end6 off", "end6 off", "end6 off" },

	{ TE_SIZE_LIMIT, STOPPED, "-", "-", "-" },
	{ TE_SIZE_LIMIT, REC | SHORTRUN, "end8 start", "end8 start", "end8 start" },
	{ TE_SIZE_LIMIT, GOOD, "end8 start", "end8 start", "end8 save start" },

	// No held take and no old file here; test_current has the other cases.
	{ TE_SAVECURRENT, STOPPED, "nothing", "nothing", "nothing" },
	{ TE_SAVECURRENT, RECORDING, "snapshot", "snapshot", "snapshot" },
	{ TE_DISCARD, STOPPED | RECORDING, "nothing", "nothing", "nothing" },

	{ TE_PLUGIN, STOPPED, "-", "-", "-" },
	{ TE_PLUGIN, REC | SHORTRUN, "end4", "end4", "end4" },
	{ TE_PLUGIN, GOOD, "end4", "end4", "end4 save" },
};

static void test_table(bool print)
{
	for (int e = 0; e < EVENT_COUNT; ++e)
		for (int st = 0; st < STATE_COUNT; ++st)
		{
			int rows = 0;
			for (const SRow& row : TABLE)
			{
				if (row.e != e || !(row.states & STATES[st])) continue;
				++rows;
				const char* const expect[] = { row.mode0, row.mode1, row.mode2 };
				for (int mode = 0; mode < 3; ++mode)
					for (int autorecord = 0; autorecord < 2; ++autorecord)
					{
						CTakeMachine m = machine_in(STATES[st]);
						const bool was = m.Recording();
						const STakeSettings s = { mode, autorecord != 0, 10 };
						const std::string got = text(m.On((ETakeEvent)e, s, facts_of(STATES[st])));
						std::string want = expect[mode];
						const size_t q = want.find("start?");
						if (q != std::string::npos)
						{
							if (autorecord) want.erase(q + 5);
							else want.erase(q ? q - 1 : 0);
							if (want.empty()) want = "-";
						}
						const std::string where = std::string(EVENT_NAMES[e]) + " in " + STATE_NAMES[st] + ", mode "
							+ std::to_string(mode) + ", autorecord " + std::to_string(autorecord);
						is(got, want, where);
						const bool starts = want.find("start") != std::string::npos;
						const bool ends = want.find("end") != std::string::npos;
						check(m.Recording() == (starts || (was && !ends)), where + ": recording afterwards");
						if (print && autorecord) printf("%-19s %-10s %d  %s\n", EVENT_NAMES[e], STATE_NAMES[st], mode, got.c_str());
					}
			}
			check(rows == 1, std::string("one row for ") + EVENT_NAMES[e] + " in " + STATE_NAMES[st]);
		}
}

// ---------------------------------------------------------------------------------------------
// Scripts: a small world around the machine that carries out its actions
// ---------------------------------------------------------------------------------------------

struct STake { int id; bool finished; uint64_t rta_us; int reason; bool mine; };

struct CWorld
{
	CTakeMachine m;
	STakeSettings s = { 1, true, 10 };
	bool running = false, finished = false;
	uint64_t rta = 0;
	int ids = 0, open = 0;
	std::vector<STake> held, saved;	// the newest last
	std::vector<int> snapshots, deleted;

	std::string On(ETakeEvent e)
	{
		STakeMachineFacts f = {};
		f.timer_running = running;
		f.timer_finished = finished;
		f.run_rta_us = rta;
		for (const STake& t : held) (t.mine ? f.held_take_exists : f.old_file_exists) = true;
		const STakeDecision d = m.On(e, s, f);
		if (d.actions & TA_END)
		{
			check(open != 0, "a take ends only if one is open");
			const STake t = { open, d.run.finished, d.run.rta_us, d.end_reason, true };
			open = 0;
			(d.actions & TA_SAVE_ENDED ? saved : held).push_back(t);
		}
		else check(!(d.actions & TA_SAVE_ENDED), "save only with an end");
		if (d.actions & TA_START)
		{
			check(open == 0, "a take starts only if none is open");
			Prune();
			open = ++ids;
		}
		if (d.actions & TA_SNAPSHOT) { check(open != 0, "a snapshot needs an open take"); snapshots.push_back(open); }
		if (d.actions & TA_MOVE_HELD) Take(true, saved);
		if (d.actions & TA_MOVE_OLD) Take(false, saved);
		std::vector<STake> bin;
		if (d.actions & TA_DELETE_HELD) Take(true, bin);
		if (d.actions & TA_DELETE_OLD) Take(false, bin);
		check(m.Recording() == (open != 0), "the machine knows whether a take is open");
		return text(d);
	}
	void Take(bool mine, std::vector<STake>& to)
	{
		for (size_t i = held.size(); i-- > 0;)
			if (held[i].mine == mine)
			{
				to.push_back(held[i]);
				held.erase(held.begin() + i);
				return;
			}
		check(false, "the take to move exists");
	}
	void Prune()
	{
		std::vector<SHeldFile> files;
		int current = -1;
		for (size_t i = 0; i < held.size(); ++i) if (held[i].mine) current = (int)i;
		for (size_t i = 0; i < held.size(); ++i)
			files.push_back({ L"x", 100, i, held[i].finished, (uint32_t)(held[i].rta_us / S), (int)i == current });
		bool remove[64] = {};
		Retention(files.data(), (int)files.size(), 3, 1000, s.autosave_min_s, remove);
		for (size_t i = held.size(); i-- > 0;)
			if (remove[i]) { deleted.push_back(held[i].id); held.erase(held.begin() + i); }
	}
	std::string Run() { running = true; finished = false; rta = 0; return On(TE_TIMER_START); }
	void Finish(uint64_t us) { running = false; finished = true; rta = us; }
	std::string Reset()
	{
		const std::string r = On(TE_TIMER_RESET);
		running = finished = false;
		rta = 0;
		return r;
	}
};

static void test_scripts()
{
	{
		CWorld w;
		is(w.On(TE_PROCESS_START), "start", "autorecord starts with the process");
		is(w.Reset(), "-", "reset without a run");
		is(w.Reset(), "-", "again");
		w.Run();
		w.rta = 3 * S;
		is(w.Reset(), "end3 start", "reset with a run");
		is(w.Reset(), "-", "double reset in one frame");
		check(w.ids == 2 && w.held.size() == 1, "double reset makes no empty take");
		check(!w.m.TakeHasRun(), "the next take starts without the run although the facts still showed it");
	}
	{
		CWorld w;	// F18
		w.On(TE_PROCESS_START);
		w.Run();
		w.Finish(1800 * S);
		w.Reset();
		for (int i = 0; i < 4; ++i) { w.Run(); w.rta = 2 * S; is(w.Reset(), "end3 start", "quick reset"); }
		check(w.held[0].id == 1 && w.held[0].finished && w.held[0].rta_us == 1800 * S, "a finished run survives four quick resets");
		for (int i = 0; i < 20; ++i) { w.Run(); w.rta = 2 * S; w.Reset(); }
		check(w.held.size() == 4 && w.held[0].id == 1 && w.deleted.size() == 21, "three short takes and the finished one stay");
	}
	{
		CWorld w;	// quit during a run
		w.s.termination = 2;
		w.On(TE_PROCESS_START);
		w.Run();
		w.rta = 60 * S;
		is(w.On(TE_QUIT), "end2 save", "quit during a long run, mode 2");
		check(w.saved.size() == 1 && !w.saved[0].finished && w.saved[0].rta_us == 60 * S, "the facts of the saved take");
		is(w.On(TE_RECORD_ON), "-", "nothing starts after quit");
		is(w.On(TE_QUIT), "-", "quit twice");
	}
	{
		CWorld w;	// the limit of mode 2, to the microsecond
		w.s.termination = 2;
		w.On(TE_PROCESS_START);
		w.Run();
		w.rta = 10 * S - 1;
		is(w.Reset(), "end3 start", "just below the limit");
		w.Run();
		w.rta = 10 * S;
		is(w.Reset(), "end3 save start", "at the limit");
		w.s.autosave_min_s = 0;
		is(w.On(TE_RECORD_OFF), "end1", "limit 0 does not save a take without a run");
		w.s.autosave_min_s = 0xffffffffu;
		w.On(TE_RECORD_ON);
		w.Run();
		w.rta = 0xffffffffull * S - 1;
		is(w.On(TE_RECORD_OFF), "end1", "the largest limit does not overflow");
	}
	{
		CWorld w;	// both editors
		w.On(TE_PROCESS_START);
		w.Run();
		w.rta = 20 * S;
		is(w.On(TE_EDITOR_OPEN), "end4", "editor opens");
		is(w.On(TE_RECORD_ON), "-", "no recording in the editor");
		is(w.Reset(), "-", "reset in the editor");
		is(w.On(TE_EDITOR_CLOSED), "start", "editor closes");
		check(!w.m.TakeHasRun(), "the run was reset meanwhile");
		is(w.On(TE_EDITOR_CLOSED), "-", "closed twice");
		is(w.On(TE_TAS_SESSION), "end9", "TAS session");
		is(w.On(TE_EDITOR_OPEN), "-", "both");
		is(w.On(TE_TAS_SESSION_CLOSED), "-", "the other one is still open");
		is(w.On(TE_EDITOR_CLOSED), "start", "now nobody is");
		w.On(TE_RECORD_OFF);
		w.On(TE_EDITOR_OPEN);
		is(w.On(TE_EDITOR_CLOSED), "-", "a stop by hand outlives the editor");
		is(w.On(TE_RECORD_ON), "start", "until a start by hand");
		w.s.autorecord = false;
		w.On(TE_TAS_SESSION);
		is(w.On(TE_TAS_SESSION_CLOSED), "-", "without autorecord nothing starts after a session");
	}
	{
		CWorld w;	// a take that starts in the middle of a run, autorecord on and off
		w.s.autorecord = false;
		is(w.On(TE_PROCESS_START), "-", "autorecord off");
		w.Run();
		w.rta = 300 * S;
		is(w.On(TE_RECORD_ON), "start", "start by hand");
		check(w.m.TakeHasRun(), "the run was under way");
		is(w.Reset(), "end3", "autorecord off: no next take");
		is(w.Run(), "-", "a run without a take");
		w.Finish(400 * S);
		w.On(TE_RECORD_ON);
		check(w.m.TakeHasRun(), "a finished run counts at the start");
		w.s.autorecord = true;
		is(w.Reset(), "end3 start", "autorecord switched on in the middle of a take");
		w.Run();
		w.s.autorecord = false;
		is(w.Reset(), "end3", "and off");
		w.s.autorecord = true;
		is(w.Reset(), "-", "switching it on starts nothing by itself");
	}
	{
		CWorld w;	// roll-over in the middle of a run
		w.s.autorecord = false;
		w.On(TE_RECORD_ON);
		w.Run();
		w.rta = 100 * S;
		is(w.On(TE_SIZE_LIMIT), "end8 start", "roll-over also without autorecord");
		check(w.m.TakeHasRun(), "the run goes on in the next take");
		w.rta = 200 * S;
		is(w.Reset(), "end3", "reset in the second part");
		check(w.held.size() == 2 && w.held[0].reason == 8 && w.held[1].rta_us == 200 * S, "two parts");
	}
	{
		CWorld w;	// disk and errors
		w.s.termination = 2;
		w.On(TE_PROCESS_START);
		w.Run();
		w.rta = 100 * S;
		is(w.On(TE_DISK_LOW), "end5 off", "disk low is never an automatic save");
		is(w.On(TE_DISK_LOW), "-", "told once");
		is(w.On(TE_WRITE_ERROR), "-", "also when an error follows");
		is(w.Reset(), "-", "stays off at a reset");
		w.On(TE_EDITOR_OPEN);
		is(w.On(TE_EDITOR_CLOSED), "-", "and after the editor");
		is(w.On(TE_RECORD_ON), "start", "until a start by hand");
		is(w.On(TE_WRITE_ERROR), "end6 off", "write error");
	}
	{
		CWorld w;	// the mode changes in the middle of a take
		w.s.termination = 0;
		w.On(TE_PROCESS_START);
		w.Run();
		w.rta = 50 * S;
		is(w.Reset(), "-", "mode 0 goes on");
		w.Run();
		w.rta = 5 * S;
		w.s.termination = 2;
		is(w.Reset(), "end3 save start", "mode 2: the longest run of the take counts");
		check(w.saved.size() == 1 && w.saved[0].rta_us == 50 * S, "longest run");
		w.Run();
		w.rta = 50 * S;
		w.s.termination = 1;
		is(w.Reset(), "end3 start", "mode 1 holds");
		w.Run();
		w.s.termination = 0;
		w.Finish(70 * S);
		w.Reset();
		check(w.m.TakeHasRun(), "mode 0: the reset run stays a fact of the take");
		w.s.termination = 1;
		is(w.Reset(), "end3 start", "so a reset in mode 1 ends it");
		check(w.held.back().finished, "the final split is remembered across the reset in mode 0");
		w.Run();
		w.s.termination = 7;
		is(w.Reset(), "end3 start", "an unknown mode is mode 1");
	}
	{
		CWorld w;	// a finished run is remembered when a later run of the same take is not finished
		w.s.termination = 0;
		w.On(TE_PROCESS_START);
		w.Run();
		w.Finish(1800 * S);
		w.Reset();
		w.Run();
		w.rta = 2 * S;
		w.Reset();
		is(w.On(TE_RECORD_OFF), "end1", "stop after a finished and a short run, mode 0");
		check(w.held[0].finished && w.held[0].rta_us == 1800 * S, "the held take counts as finished");
	}
	{
		CWorld w;	// mode 0 keeps one take through everything
		w.s.termination = 0;
		w.On(TE_PROCESS_START);
		for (int i = 0; i < 100; ++i) { w.Run(); w.rta = i * S; is(w.Reset(), "-", "mode 0"); }
		check(w.ids == 1, "one take");
	}
}

static void test_current()
{
	for (int st = 0; st < STATE_COUNT; ++st)
		for (int mode = 0; mode < 3; ++mode)
			for (int held = 0; held < 2; ++held)
				for (int old = 0; old < 2; ++old)
				{
					CTakeMachine m = machine_in(STATES[st]);
					const bool rec = m.Recording(), run = m.TakeHasRun();
					const STakeSettings s = { mode, true, 10 };
					STakeMachineFacts f = facts_of(STATES[st]);
					f.held_take_exists = held != 0;
					f.old_file_exists = old != 0;
					const bool done = STATES[st] == DONE;	// the run finished in the running take
					CTakeMachine m2 = m;
					is(text(m2.On(TE_DISCARD, s, f)), done ? "nothing" : held ? "delete-held" : rec ? "nothing" : old ? "delete-old" : "nothing", "discard first");
					const STakeDecision d = m.On(TE_SAVECURRENT, s, f);
					is(text(d), done ? "snapshot" : held ? "move-held" : rec ? "snapshot" : old ? "move-old" : "nothing", "savecurrent");
					if (done || (!held && rec)) check(d.run.rta_us == f.run_rta_us && d.run.has_run == run, "run of the snapshot");
					is(text(m.On(TE_DISCARD, s, f)), held ? "delete-held" : rec ? "nothing" : old ? "delete-old" : "nothing", "discard");
					check(m.Recording() == rec && m.TakeHasRun() == run, "the running take is untouched");
				}
	CWorld w;
	w.held.push_back({ -1, false, 0, 0, false });
	w.On(TE_PROCESS_START);
	is(w.On(TE_SAVECURRENT), "snapshot", "the running take comes before an old file");
	is(w.On(TE_SAVECURRENT), "snapshot", "again: a later snapshot");
	is(w.On(TE_DISCARD), "nothing", "a running take cannot be discarded, and no old file goes in its place");
	w.Run();
	w.Reset();
	check(w.open == 2, "the next take runs");
	is(w.On(TE_SAVECURRENT), "move-held", "the next take does not replace the ended one");
	check(w.saved.size() == 1 && w.saved[0].id == 1, "take 1 is saved");
	is(w.On(TE_SAVECURRENT), "snapshot", "then the running take is the current demo");
	w.Run();
	w.Reset();
	is(w.On(TE_DISCARD), "delete-held", "discard");
	w.On(TE_RECORD_OFF);
	w.On(TE_SAVECURRENT);
	is(w.On(TE_SAVECURRENT), "move-old", "the file of an earlier process comes last");
	is(w.On(TE_SAVECURRENT), "nothing", "nothing left");
	{
		CWorld r;	// shipped defaults: a short attempt is held, then a run is finished
		r.s.autorecord = false;
		r.On(TE_RECORD_ON);
		r.Run();
		r.rta = 2 * S;
		r.Reset();
		r.On(TE_RECORD_ON);
		r.Run();
		r.Finish(1800 * S);
		is(r.On(TE_DISCARD), "nothing", "discard does not delete the older take instead of the finished run");
		is(r.On(TE_SAVECURRENT), "snapshot", "the run just finished comes before an older held take");
		is(r.On(TE_SAVECURRENT), "move-held", "then the usual order");
		is(r.On(TE_SAVECURRENT), "snapshot", "and the running take again");
	}
	{
		CWorld r;	// a run that finished before the running take started is in the held one
		r.On(TE_PROCESS_START);
		r.Run();
		r.Finish(1800 * S);
		r.On(TE_RECORD_OFF);
		r.On(TE_RECORD_ON);
		is(r.On(TE_SAVECURRENT), "move-held", "stop and start after the final split");
		r.Reset();
		r.Run();
		r.Finish(1700 * S);
		r.On(TE_SIZE_LIMIT);
		is(r.On(TE_SAVECURRENT), "move-held", "size limit after the final split");
	}
	{
		CWorld r;	// the final split fell between two takes: neither holds it
		r.s.autorecord = false;
		r.On(TE_RECORD_ON);
		r.Run();
		r.On(TE_RECORD_OFF);
		r.Finish(1800 * S);
		r.On(TE_RECORD_ON);
		is(r.On(TE_SAVECURRENT), "move-held", "a run finished while nothing was recorded");
	}
	{
		CWorld r;	// mode 0: every finish counts once
		r.s.termination = 0;
		r.On(TE_PROCESS_START);
		r.Run();
		r.rta = 2 * S;
		r.On(TE_RECORD_OFF);
		r.held.push_back(r.held[0]);
		r.held.push_back(r.held[0]);
		r.Reset();
		r.On(TE_RECORD_ON);
		r.Run();
		r.Finish(1800 * S);
		r.Reset();
		r.Run();
		is(r.On(TE_SAVECURRENT), "snapshot", "also after the reset and the next start");
		is(r.On(TE_SAVECURRENT), "move-held", "saved since that finish");
		r.Finish(1700 * S);
		is(r.On(TE_SAVECURRENT), "snapshot", "a new finish");
		r.Reset();
		is(r.On(TE_SAVECURRENT), "move-held", "the reset does not count the same finish again");
		r.Run();
		r.Finish(1600 * S);
		r.On(TE_RECORD_OFF);
		r.On(TE_RECORD_ON);
		is(r.On(TE_DISCARD), "delete-held", "the mark ends with its take");
	}
}

static uint32_t g_rng = 0x12345678u;
static uint32_t next_u32()
{
	g_rng ^= g_rng << 13;
	g_rng ^= g_rng >> 17;
	g_rng ^= g_rng << 5;
	return g_rng;
}

// Any order of events: CWorld checks that the actions always fit the state.
// After a plug-in of the demo editor was loaded no take starts in this process.
static void test_plugin()
{
	CWorld w;
	is(w.On(TE_PROCESS_START), "start", "plug-in: autorecord starts");
	is(w.On(TE_EDITOR_OPEN), "end4", "plug-in: the editor ends the take");
	is(w.On(TE_PLUGIN), "-", "plug-in: loaded in the editor");
	is(w.On(TE_RECORD_ON), "restart", "plug-in: record 1 in the editor");
	is(w.On(TE_EDITOR_CLOSED), "restart", "plug-in: autorecord behind the editor");
	is(w.On(TE_RECORD_ON), "restart", "plug-in: record 1 afterwards");
	is(w.On(TE_TAS_SESSION), "-", "plug-in: another session");
	is(w.On(TE_TAS_SESSION_CLOSED), "restart", "plug-in: autorecord behind it");
	is(w.On(TE_SAVECURRENT), "move-held", "plug-in: the take from before can be saved");
	is(w.On(TE_RECORD_OFF), "-", "plug-in: record 0");
	is(w.On(TE_EDITOR_OPEN), "-", "plug-in: the editor again");
	is(w.On(TE_EDITOR_CLOSED), "-", "plug-in: switched off by hand, nothing to say");
	is(w.On(TE_QUIT), "-", "plug-in: quit");
	is(w.On(TE_RECORD_ON), "-", "plug-in: after the quit");
	check(w.ids == 1 && !w.m.Recording(), "plug-in: one take in all");
	CWorld a;
	a.s.autorecord = false;
	a.On(TE_EDITOR_OPEN);
	a.On(TE_PLUGIN);
	is(a.On(TE_EDITOR_CLOSED), "-", "plug-in: without autorecord nothing is said");
}

static void test_random_events()
{
	for (int round = 0; round < 300; ++round)
	{
		CWorld w;
		for (int i = 0; i < 300; ++i)
		{
			w.s.termination = (int)(next_u32() % 3);
			w.s.autorecord = next_u32() % 4 != 0;
			const uint32_t r = next_u32() % 64;
			if (r < 15) { if (r != TE_QUIT || next_u32() % 16 == 0) w.On((ETakeEvent)r); }
			else if (r < 30) w.Run();
			else if (r < 45) w.Reset();
			else if (r < 50) w.Finish(w.rta + S);
			else if (w.running) w.rta += next_u32() % (20 * S);
			if (w.held.size() > 60) break;	// the array of CWorld::Prune
		}
	}
}

// ---------------------------------------------------------------------------------------------
// Retention
// ---------------------------------------------------------------------------------------------

static std::string retained(const std::vector<SHeldFile>& files, int keep, uint64_t max_bytes, uint32_t min_s = 10)
{
	bool remove[64];
	memset(remove, 1, sizeof(remove));	// every element must be written
	Retention(files.data(), (int)files.size(), keep, max_bytes, min_s, remove);
	std::string s;
	for (size_t i = 0; i < files.size(); ++i) s += remove[i] ? 'x' : '.';
	return s;
}

static void test_retention()
{
	const uint64_t BIG = ~0ull;
	std::vector<SHeldFile> f;
	for (int i = 0; i < 6; ++i) f.push_back({ L"a", 100, (uint64_t)i, false, 3, i == 5 });
	is(retained(f, 3, BIG), "xxx...", "the newest three");
	is(retained(f, 1, BIG), "xxxxx.", "one, the current one");
	is(retained(f, 0, BIG), "xxxxx.", "never the current one");
	is(retained(f, 50, 250), "xxxx..", "size limit, oldest first");
	is(retained(f, 50, 0), "xxxxx.", "size limit 0");
	is(retained(f, 50, 600), "......", "exactly the size limit");
	for (int i = 0; i < 6; ++i) f[i].run_s = i == 1;
	is(retained(f, 3, BIG, 0), "x.x...", "limit 0: any run is valuable, a take without a run is not");
	for (int i = 0; i < 6; ++i) f[i].run_s = 3;
	f[5].is_current = false;
	f[0].is_current = true;
	is(retained(f, 3, BIG), ".xx...", "an old current take stays");
	f[0].is_current = false;
	f[0].run_finished = true;
	f[1].run_s = 10;
	f[2].run_s = 9;
	is(retained(f, 1, BIG), "..xxx.", "finished and long runs are not counted");
	is(retained(f, 50, 300), "..xxx.", "short ones go first");
	is(retained(f, 50, 200), "..xxxx", "all short ones");
	is(retained(f, 50, 199), "x.xxxx", "then the oldest valuable one");
	const std::vector<SHeldFile> same = { { L"b", 1, 7, false, 0, false }, { L"a", 1, 7, false, 0, false }, { L"c", 1, 7, false, 0, false } };
	is(retained(same, 1, BIG), "xx.", "equal times: by name");
	Retention(nullptr, 0, 3, 1, 10, nullptr);
	const std::vector<SHeldFile> huge(3, { L"a", BIG, 0, true, 99, false });
	is(retained(huge, 3, BIG - 1), "xxx", "sizes whose sum does not fit into 64 bits");
}

// ---------------------------------------------------------------------------------------------
// Names
// ---------------------------------------------------------------------------------------------

static std::string reduced(const char* name)
{
	SDemoBaseName b;
	return ReduceDemoName(name, b) ? b.s : "(none)";
}

static void test_names()
{
	is(reduced("My Run 12"), "my_run_12", "reduce");
	is(reduced("../..\\evil:stream"), "evil_stream", "no path");
	is(reduced("a.srdm"), "a", "extension");
	is(reduced("A.SRDM"), "a", "extension in capitals");
	is(reduced(".srdm"), "(none)", "only an extension");
	is(reduced("  --__x__--  "), "--__x__--", "its own marks stay");
	is(reduced("\xcf\xf0\xe8"), "(none)", "nothing left");
	is(reduced(""), "(none)", "empty");
	is(reduced(nullptr), "(none)", "null");
	is(reduced("CON"), "con_", "device");
	is(reduced("lpt9.srdm"), "lpt9_", "device with extension");
	is(reduced("com0"), "com0_", "com0");
	is(reduced("prn"), "prn_", "prn");
	is(reduced("aux"), "aux_", "aux");
	is(reduced("nul"), "nul_", "nul");
	is(reduced("com10"), "com10", "no device");
	is(reduced("console"), "console", "no device either");
	is(reduced(std::string(5000, 'q').c_str()), std::string(48, 'q'), "48 characters");
	is(reduced((std::string(47, 'q') + " zz").c_str()), std::string(47, 'q'), "no mark at the cut");

	STakeFileFacts f = {};
	f.started = { 2026, 12, 14, 9, 5, 7 };
	SDemoBaseName b;
	SavedDemoName(nullptr, f, b);
	is(b.s, "srm_2026-12-14_09-05-07_menu_norun", "menu, no run");
	strcpy_s(f.level, "L01_Escape");
	f.has_run = true;
	f.run_s = 65 * 60 + 3;
	SavedDemoName("???", f, b);
	is(b.s, "srm_2026-12-14_09-05-07_l01_escape_65-03", "level and time");
	SavedDemoName("Best", f, b);
	is(b.s, "best", "given name");
	memset(f.level, 'x', sizeof(f.level) - 1);	// everything at its largest
	f.run_s = 0xffffffffu;
	f.started = { 65535, 65535, 65535, 65535, 65535, 65535 };
	SavedDemoName(nullptr, f, b);
	check(strstr(b.s, "x_71582788-15") != nullptr, "the largest name fits");
}

// ---------------------------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------------------------

static std::wstring g_root;

// The test looks at files of any path length without help from the tested code.
static std::wstring raw(const std::wstring& path)
{
	return path.compare(0, 4, L"\\\\?\\") ? L"\\\\?\\" + path : path;
}

static void remove_tree(const std::wstring& dir)
{
	WIN32_FIND_DATAW d;
	const HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &d);
	if (h != INVALID_HANDLE_VALUE)
	{
		do
		{
			const std::wstring n = d.cFileName;
			if (n == L"." || n == L"..") continue;
			if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_tree(dir + L"\\" + n);
			else DeleteFileW((dir + L"\\" + n).c_str());
		}
		while (FindNextFileW(h, &d));
		FindClose(h);
	}
	RemoveDirectoryW(dir.c_str());
}

static bool exists(const std::wstring& path) { return GetFileAttributesW(raw(path).c_str()) != INVALID_FILE_ATTRIBUTES; }
static bool ends_with(const wchar_t* s, const std::wstring& end)
{
	const std::wstring t = s;
	return t.size() >= end.size() && !t.compare(t.size() - end.size(), end.size(), end);
}

// The content of a test file is its facts, "<finished> <seconds>"; anything else cannot be read. age: seconds.
static void make_file(const CTakeFiles& t, const wchar_t* name, const char* content, int age)
{
	const HANDLE h = CreateFileW(raw(std::wstring(t.Unsaved()) + L"\\" + name).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
	check(h != INVALID_HANDLE_VALUE, "test file");
	DWORD n;
	WriteFile(h, content, (DWORD)strlen(content), &n, nullptr);
	ULARGE_INTEGER u;
	u.QuadPart = 133500000000000000ull - age * 10000000ull;
	const FILETIME ft = { u.LowPart, u.HighPart };
	SetFileTime(h, nullptr, nullptr, &ft);
	CloseHandle(h);
}

static bool read_facts(void* context, const wchar_t* path, STakeFileFacts& out)
{
	++*(int*)context;
	const HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
	if (h == INVALID_HANDLE_VALUE) return false;
	char content[64] = {};
	DWORD n = 0;
	ReadFile(h, content, sizeof(content) - 1, &n, nullptr);
	CloseHandle(h);
	int finished = 0;
	unsigned seconds = 0;
	out.run_s = 77;	// must not survive a failure
	if (sscanf_s(content, "%d %u", &finished, &seconds) != 2) return false;
	out.has_run = true;
	out.run_finished = finished != 0;
	out.run_s = seconds;
	return true;
}

static std::string listed(const CTakeFiles& t)
{
	CHeldList list;
	int calls = 0;
	if (t.ListHeld(read_facts, &calls, list)) return "error";
	std::string s;
	for (int i = 0; i < list.Count(); ++i)
	{
		if (i) s += ' ';
		for (const wchar_t* c = list[i].name.s; *c && *c != L'.'; ++c) s += (char)*c;
		if (!list[i].closed) s += '*';
		if (list[i].in_use) s += '!';
	}
	return s;
}

static void test_files(const std::wstring& demos, const std::string& what)
{
	const std::string w = what + ": ";
	CTakeFiles t;
	check(t.Init((demos + L"\\").c_str()) == 0, w + "Init");
	uint64_t free_bytes = 1;
	check(t.FreeSpace(free_bytes) != 0 && free_bytes == 0, w + "free space of a missing folder is an error");
	CHeldList list;
	int calls = 0;
	check(t.ListHeld(read_facts, &calls, list) == 0 && list.Count() == 0 && !list.NewestIdle(), w + "a missing folder is empty");
	check(t.DeleteHeld(L"a.srdm") != 0, w + "delete in a missing folder");
	check(!exists(t.Demos()), w + "reading creates nothing");

	// The running file.
	const STakeDate date = { 2026, 12, 14, 1, 2, 3 };
	SDemoFileName name, name2;
	void* h = nullptr;
	void* h2 = nullptr;
	check(t.CreateRunning(date, name, h) == 0 && !wcscmp(name.s, L"srm_2026-12-14_01-02-03.srdm.part"), w + "running file");
	check(exists(t.Unsaved()), w + "folders are created");
	check(t.EnsureFolders() == 0, w + "folders exist already");
	check(t.FreeSpace(free_bytes) == 0 && free_bytes > 0, w + "free space");
	check(t.CreateRunning(date, name2, h2) == 0 && !wcscmp(name2.s, L"srm_2026-12-14_01-02-03_2.srdm.part"), w + "two in one second");
	DWORD n = 0;
	check(WriteFile(h, "0 5", 3, &n, nullptr) && n == 3, w + "the handle writes");
	SDemoPath p;
	check(t.UnsavedPath(name.s, p) == 0, w + "UnsavedPath");
	const HANDLE reader = CreateFileW(p.s, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
	check(reader != INVALID_HANDLE_VALUE, w + "a second reader");
	CloseHandle(reader);
	check(CreateFileW(p.s, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr) == INVALID_HANDLE_VALUE, w + "no second writer");
	SDemoPath saved;
	SDemoBaseName base;
	ReduceDemoName("x", base);
	check(t.DeleteHeld(name.s) == ERROR_SHARING_VIOLATION, w + "a running file is not deleted");
	check(t.MoveToDemos(name.s, base, saved) == ERROR_SHARING_VIOLATION && !saved.s[0], w + "nor moved");
	calls = 0;
	check(t.ListHeld(read_facts, &calls, list) == 0 && list.Count() == 2 && list[0].in_use && list[1].in_use && calls == 0
		&& !list.NewestIdle(), w + "running files are in use and not read");
	SPruneResult pr;
	t.Prune(list, nullptr, 0, 0, 10, pr);
	check(!pr.removed && !pr.failed && exists(p.s), w + "nor pruned");
	CloseHandle(h);
	CloseHandle(h2);
	check(t.ListHeld(read_facts, &calls, list) == 0 && list.Count() == 2 && !list[0].in_use && !list[0].closed, w + "a dead process");
	check(t.MarkClosed(name) == 0 && !wcscmp(name.s, L"srm_2026-12-14_01-02-03.srdm"), w + "closed");
	check(t.MarkClosed(name) != 0 && !wcscmp(name.s, L"srm_2026-12-14_01-02-03.srdm"), w + "closed twice is an error");
	check(t.CreateRunning(date, name2, h2) == 0, w + "the same name again");
	CloseHandle(h2);
	check(t.MarkClosed(name2) == 0 && !wcscmp(name2.s, L"srm_2026-12-14_01-02-03_2.srdm"), w + "a closed take is never replaced");
	calls = 0;
	check(t.ListHeld(read_facts, &calls, list) == 0 && list.Count() == 3 && calls == 3, w + "three files");
	for (int i = 0; i < list.Count(); ++i) check(t.DeleteHeld(list[i].name.s) == 0, w + "delete");
	check(t.ListHeld(nullptr, nullptr, list) == 0 && list.Count() == 0, w + "a list is used again");

	// The copy of a running take.
	make_file(t, L"take.srdm.part", "0 5", 50);
	make_file(t, L"left.copy", "0 5", 1);
	make_file(t, L"left.copyist", "0 5", 1);
	CreateDirectoryW(raw(std::wstring(t.Unsaved()) + L"\\folder.copy").c_str(), nullptr);
	check(t.CreateCopy(date, name, h) == 0 && !wcscmp(name.s, L"srm_2026-12-14_01-02-03.copy") && t.CreateCopy(date, name2, h2) == 0
		&& !wcscmp(name2.s, L"srm_2026-12-14_01-02-03_2.copy"), w + "copies");
	is(listed(t), "take*", w + "a copy is no take, also when nobody writes to it");
	t.DeleteCopies();
	check(!exists(std::wstring(t.Unsaved()) + L"\\left.copy") && t.UnsavedPath(name.s, p) == 0 && exists(p.s), w + "a left copy goes, one that is being written stays");
	check(exists(std::wstring(t.Unsaved()) + L"\\left.copyist") && exists(std::wstring(t.Unsaved()) + L"\\folder.copy"), w + "and so does everything else");
	CloseHandle(h);
	CloseHandle(h2);
	check(t.MarkClosed(name) == ERROR_INVALID_NAME, w + "a copy does not become a held take");
	ReduceDemoName("copied", base);
	check(t.MoveToDemos(name.s, base, saved) == 0 && ends_with(saved.s, L"\\demos\\copied.srdm"), w + "a whole copy is a demo");
	check(t.DeleteHeld(name2.s) == 0 && t.DeleteHeld(L"take.srdm.part") == 0, w + "a copy that failed is deleted");
	ReduceDemoName("x", base);

	// Order, foreign files, facts.
	make_file(t, L"old.srdm.part", "0 3", 50);
	make_file(t, L"mid.srdm", "1 600", 40);
	make_file(t, L"new.SRDM", "bad", 30);
	make_file(t, L"foreign.srdmx", "0 0", 1);
	make_file(t, L"foreign.txt", "0 0", 1);
	make_file(t, L".srdm", "0 0", 1);
	CreateDirectoryW(raw(std::wstring(t.Unsaved()) + L"\\folder.srdm").c_str(), nullptr);
	is(listed(t), "new mid old*", w + "list");
	check(t.ListHeld(read_facts, &calls, list) == 0 && list.Count() == 3 && !list[0].facts_known && list[0].facts.run_s == 0
		&& list[1].facts.run_finished && list[1].facts.run_s == 600 && list[1].bytes == 5 && list[2].facts_known, w + "facts");
	check(t.ListHeld(nullptr, nullptr, list) == 0 && list.Count() == 3 && !list[1].facts_known && list.NewestIdle() == &list[0], w + "list without a reader");

	// Saving.
	check(t.MoveToDemos(L"mid.srdm", base, saved) == 0 && exists(saved.s) && ends_with(saved.s, L"\\demos\\x.srdm"), w + "save");
	check(t.MoveToDemos(L"old.srdm.part", base, saved) == 0 && ends_with(saved.s, L"\\x_2.srdm"), w + "save an unclosed file, numeric suffix");
	CreateDirectoryW(raw(std::wstring(t.Demos()) + L"\\x_3.srdm").c_str(), nullptr);
	check(t.MoveToDemos(L"new.SRDM", base, saved) == 0 && ends_with(saved.s, L"\\x_4.srdm"), w + "a folder in the way");
	check(t.MoveToDemos(L"new.SRDM", base, saved) == ERROR_FILE_NOT_FOUND && !saved.s[0], w + "a missing take");
	make_file(t, L"k.srdm", "1 1", 1);
	const wchar_t* const bad[] = { L"..\\x.srdm", L"../x.srdm", L"", L"x.txt", L"foreign.txt", L"a:b.srdm", L"*.srdm", L".srdm", nullptr };
	for (const wchar_t* b : bad)
		check(t.DeleteHeld(b) == ERROR_INVALID_NAME && t.MoveToDemos(b, base, saved) == ERROR_INVALID_NAME, w + "only takes in the folder");
	SDemoBaseName evil;
	strcpy_s(evil.s, "..\\..\\x");
	check(t.MoveToDemos(L"k.srdm", evil, saved) == ERROR_INVALID_NAME, w + "only reduced names");
	evil.s[0] = 0;
	check(t.MoveToDemos(L"k.srdm", evil, saved) == ERROR_INVALID_NAME, w + "no empty name");
	check(t.DeleteHeld(L"k.srdm") == 0, w + "delete k");

	// Retention on files.
	make_file(t, L"fin.srdm", "1 1800", 90);
	make_file(t, L"unreadable.srdm", "bad", 80);
	make_file(t, L"empty.srdm.part", "", 70);
	make_file(t, L"s1.srdm", "0 2", 60);
	make_file(t, L"s2.srdm", "0 2", 50);
	make_file(t, L"s3.srdm", "0 2", 40);
	make_file(t, L"s4.srdm", "0 2", 30);
	t.ListHeld(read_facts, &calls, list);
	check(t.Prune(list, L"S4.srdm", 3, 1000, 10, pr) == 0 && pr.removed == 2 && pr.failed == 0 && pr.finished_left == 1, w + "prune");
	is(listed(t), "s4 s3 s2 unreadable fin", w + "by count");
	t.ListHeld(read_facts, &calls, list);
	const HANDLE lock = CreateFileW(raw(std::wstring(t.Unsaved()) + L"\\s2.srdm").c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
	check(t.Prune(list, L"s4.srdm", 3, 5, 10, pr) != 0 && pr.failed == 1 && pr.removed == 3 && pr.finished_left == 0, w + "a locked file is counted");
	CloseHandle(lock);
	is(listed(t), "s4 s2", w + "by size: never the current one");
	check(t.Prune(list, nullptr, 0, 0, 10, pr) == 0 && pr.removed == 2 && pr.failed == 0, w + "files that are gone are no failure");

	// Many threads save under one name.
	for (int i = 0; i < 16; ++i) make_file(t, (L"race" + std::to_wstring(i) + L".srdm").c_str(), std::to_string(i).c_str(), i);
	ReduceDemoName("race", base);
	std::vector<std::thread> threads;
	int errors[8] = {};
	for (int k = 0; k < 8; ++k)
		threads.emplace_back([&, k]() {
			for (int i = k; i < 16; i += 8)
			{
				SDemoPath out;
				if (t.MoveToDemos((L"race" + std::to_wstring(i) + L".srdm").c_str(), base, out)) ++errors[k];
			}
		});
	for (std::thread& th : threads) th.join();
	std::set<std::string> contents;
	for (int i = 1; i <= 16; ++i)
	{
		const std::wstring path = std::wstring(t.Demos()) + L"\\race" + (i > 1 ? L"_" + std::to_wstring(i) : L"") + L".srdm";
		const HANDLE f = CreateFileW(raw(path).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
		if (f == INVALID_HANDLE_VALUE) continue;
		char c[8] = {};
		ReadFile(f, c, 7, &n, nullptr);
		CloseHandle(f);
		contents.insert(c);
	}
	int failed = 0;
	for (int e : errors) failed += e;
	check(failed == 0 && contents.size() == 16, w + "16 saves from 8 threads, nothing lost");
}

static void test_odd_folders()
{
	CTakeFiles t;
	SDemoPath p;
	SDemoFileName name;
	CHeldList list;
	uint64_t n;
	void* h = &n;
	const STakeDate date = {};
	check(t.EnsureFolders() && t.UnsavedPath(L"a.srdm", p) && t.CreateRunning(date, name, h) && !h && t.FreeSpace(n)
		&& t.ListHeld(nullptr, nullptr, list) && t.DeleteHeld(L"a.srdm"), "before Init");
	check(t.Init(nullptr) && t.Init(L""), "no folder");
	check(t.Init((L"C:\\" + std::wstring(1100, L'a')).c_str()) == ERROR_FILENAME_EXCED_RANGE, "path too long");
	check(t.EnsureFolders() != 0, "and then nothing works");

	const std::wstring file = g_root + L"\\file";
	CloseHandle(CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr));
	check(t.Init(file.c_str()) == 0 && t.EnsureFolders() != 0 && t.CreateRunning(date, name, h) && !h, "a file in place of the folder");
	check(t.Init((file + L"\\demos").c_str()) == 0 && t.EnsureFolders() != 0, "a file in place of the parent");

	wchar_t old[MAX_PATH];
	GetCurrentDirectoryW(MAX_PATH, old);
	SetCurrentDirectoryW(g_root.substr(4).c_str());
	check(t.Init(L"relative/demos") == 0, "relative folder");
	SetCurrentDirectoryW(old);
	check(t.EnsureFolders() == 0 && exists(g_root + L"\\relative\\demos\\_unsaved"), "stays where it was");
}

// ---------------------------------------------------------------------------------------------
// The exclusive owner (C.3 point 4): the browser's name is neutral, the editor's and any other end the take
// ---------------------------------------------------------------------------------------------

static void test_owner()
{
	const char* const B = "srm_demos_browser";
	const char* const E = "srm_demos_editor";
	const char* const T = "tas_editor";
	struct { const char* from; const char* to; EOwnerChange want; ETakeEvent e; const char* what; } const rows[] = {
		{ nullptr, B, OC_QUIET, TE_PROCESS_START, "the browser opens: the take goes on" },
		{ B, nullptr, OC_QUIET, TE_PROCESS_START, "the browser closes: no take starts or ends" },
		{ B, E, OC_EVENT, TE_EDITOR_OPEN, "a demo is opened from the browser" },
		{ nullptr, E, OC_EVENT, TE_EDITOR_OPEN, "a demo is opened without the browser" },
		{ E, nullptr, OC_EVENT, TE_EDITOR_CLOSED, "the editor closes" },
		{ nullptr, T, OC_EVENT, TE_TAS_SESSION, "another owner" },
		{ T, nullptr, OC_EVENT, TE_TAS_SESSION_CLOSED, "another owner goes" },
		{ nullptr, nullptr, OC_QUIET, TE_PROCESS_START, "free stays free" },
		{ B, B, OC_QUIET, TE_PROCESS_START, "the same owner again" },
		{ E, E, OC_QUIET, TE_PROCESS_START, "the same editor again" },
		{ E, B, OC_REFUSED, TE_PROCESS_START, "the browser over the editor" },
		{ T, B, OC_REFUSED, TE_PROCESS_START, "the browser over another owner" },
		{ T, E, OC_REFUSED, TE_PROCESS_START, "the editor over another owner" },
		{ B, T, OC_REFUSED, TE_PROCESS_START, "another owner over the browser" },
		{ E, T, OC_REFUSED, TE_PROCESS_START, "another owner over the editor" },
	};
	for (const auto& r : rows) {
		ETakeEvent e = TE_PROCESS_START;
		check(OwnerChange(r.from, r.to, e) == r.want && e == r.e, std::string("owner: ") + r.what);
	}
}

int main(int argc, char** argv)
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	const bool print = argc > 1 && !strcmp(argv[1], "table");
	test_table(print);
	if (print) return g_fail != 0;
	test_scripts();
	test_current();
	test_plugin();
	test_random_events();
	test_retention();
	test_names();
	test_owner();

	wchar_t temp[MAX_PATH], full[MAX_PATH];
	GetTempPathW(MAX_PATH, temp);
	GetLongPathNameW(temp, full, MAX_PATH);
	const std::wstring plain = std::wstring(full) + L"srm_take_test_" + std::to_wstring(GetCurrentProcessId());
	g_root = raw(plain);
	CreateDirectoryW(g_root.c_str(), nullptr);
	test_files(plain + L"\\demos", "plain");
	test_files(plain + L"\\\x0416\x4e2d a\\missing\\demos", "unicode");
	test_files(plain + L"\\" + std::wstring(120, L'p') + L"\\" + std::wstring(120, L'q') + L"\\" + std::wstring(120, L'r') + L"\\demos", "long");
	// Lengths around the limits of Windows: 247 for a folder, 259 for a file.
	for (const size_t length : { 220, 231, 239, 247, 260 })
		test_files(plain + L"\\" + std::wstring(length - plain.size() - 7, L'm') + L"\\demos", "length " + std::to_string(length));
	test_odd_folders();
	remove_tree(g_root);
	check(!exists(g_root), "the test leaves nothing behind");

	if (g_fail) printf("FAILED: %d of %d checks\n", g_fail, g_checks);
	else printf("all ok, %d checks\n", g_checks);
	return g_fail ? 1 : 0;
}
