#include "stdafx.h"
#include "TasTestDriver.h"
#include "TasEdWorldLog.h"
#include "../MainMenu.h"
#include "../../xr_ioconsole.h"
#include "../../x_ray.h"
#include "../../TASReplayer.h"
#include "../../TASLockstep.h"
#include "../Actor.h"
#include "../ActorCondition.h"
#include "../PHWorld.h"
#include "../Level.h"
#include "../../SrmPure.h"

void TasRandomWords(char solver[64], char seeds[128]);		// TasPureRows.cpp

// The test file holds one console command per line. Empty lines and lines starting with ';'
// are skipped. A line starting with '@' is a directive:
//
//	@wait_menu					continues when the main menu is active and nothing is loading
//	@wait_level					continues when a level is ready, nothing is loading and the precache is over
//	@wait_script				continues when the replayer has been running and has stopped since the directive began
//	@wait_script_start			continues when the replayer is running
//	@wait_script_actor			like @wait_script, and prints the @actor line in the frame in which it
//								sees the script's end: the first frame of CGamePersistent::OnFrame
//								after the replayer stopped the script, before the scheduler and the
//								physics of that frame, so the state is the one the script's last tick
//								left, also when lockstep ends with the script (tas_lockstep_auto)
//	@wait_frames <n>			continues after n calls of TasTestDriverOnFrame, the one that reads the directive included
//	@wait_ms <n>				continues after n ms of Device.dwTimeContinual (real time)
//	@wait <name> <argument>		continues when the wait function registered as <name> returns true
//	@until <ms> <name> [command]	executes the command now and then every <ms> ms, each time followed by a flush of the log, and
//								continues when the file $app_data_root$\tas_tests\<name>.go is there, which it deletes: the
//								harness reads the log and writes the file when it has seen what it waits for (go_when)
//	@delete_save <name>			deletes the save <name> (.sav and .dds) on the disk without telling the file
//								system's index, as a deletion outside the game; only names starting with tas_test_
//	@timeout <seconds>			sets the timeout of the following waits (default 120)
//	@log <text>					prints "[tas_test] <text>"
//	@actor						prints "[tas_test] actor tick=<g_tas_tick> pos=<x y z> health=<h> power=<p> gtime=<t> steps=<s> vel=<x y z>",
//								the floats as the hex words of their bits, t the environment's game
//								time in ms as a 16-digit hex word, s the scheduled physics steps
//								since the last ResetPhase, and flushes the log
//	@pure_active				prints "[tas_test] pure_active <name>, <name>, ...", what SrmPureActive names now,
//								"[tas_test] pure_until_load <n>", how many of them only a load ends, and
//								"[tas_test] random_words <order of the solver> | <seeds>", as a demo holds them
//	@move_up <metres>			moves the actor straight up by that distance (CActor::MoveActor); it then falls
//	@move_to <x> <y> <z>		moves the actor to that position (CActor::MoveActor), its orientation kept; it then falls
//	@conditions <name>			records the actor's conditions per tick into $logs$\tas_trace_<name>.txt: from the
//								first frame on which a script runs until the script stops, one line
//								"<tick> <health> <power> <gtime>" per advancing lockstep tick (tick counted
//								from the first line, the floats as the hex words of their bits, gtime
//								Level().GetGameTime() as a 16-digit hex word, the game time the condition
//								update reads), closed by "# end records=<n>"; sampled where the driver runs,
//								so the state is the one the previous tick left, as in the trace
//	@flush						writes the log file
//	@same_frame <n>				executes the next n lines, console commands only, in this frame, in order
//
// One line is processed per frame at most, so a command and the wait after it never share a
// frame. A wait that lasts longer than the timeout prints "[tas_test] TIMEOUT line <n>: <text>",
// flushes the log and executes "quit". A directive that cannot be read ends the test the same
// way, with ERROR in place of TIMEOUT. After the last line the driver prints "[tas_test] done"
// and flushes the log.

namespace
{
	const char* const	c_log_prefix			= "[tas_test]";
	const u32			c_default_timeout_sec	= 120;
	const u32			c_max_wait_functions	= 16;

	enum EWaitKind
	{
		eWaitNone = 0,
		eWaitMenu,
		eWaitLevel,
		eWaitScript,
		eWaitScriptStart,
		eWaitScriptActor,
		eWaitFrames,
		eWaitMs,
		eWaitUntil,
		eWaitFunction
	};

	struct STestLine
	{
		u32			number;		// line number in the test file, counted from 1
		xr_string	text;
	};

	struct SWaitFunction
	{
		string64		name;
		TasTestWaitFn	fn;
	};

	xr_vector<STestLine>	s_lines;							// the commands and directives of the test file
	u32						s_current				= 0;		// index of the line that is processed next or waited on
	bool					s_active				= false;
	u32						s_timeout_sec			= c_default_timeout_sec;

	EWaitKind				s_wait					= eWaitNone;
	u32						s_wait_start_ms			= 0;		// Device.dwTimeContinual when the wait began
	u32						s_wait_frames			= 0;		// calls of TasTestDriverOnFrame during the wait
	u32						s_wait_count			= 0;		// frames or ms the directive asks for
	bool					s_wait_script_seen		= false;	// the replayer was running during the wait
	string64				s_wait_name				= "";		// name of the registered wait function
	xr_string				s_wait_argument;
	u32						s_until_next_ms			= 0;		// @until: when the command is executed again

	// Plain data, so a registration from a static initializer of another file is safe.
	SWaitFunction			s_wait_functions[c_max_wait_functions];
	u32						s_wait_function_count	= 0;

	// @conditions: the armed name, the open file and its line count.
	string64				s_conditions_armed		= "";
	IWriter*				s_conditions_writer		= 0;
	u32						s_conditions_records	= 0;
	u64						s_conditions_start_tick	= 0;

	bool is_blank(char c)
	{
		return c == ' ' || c == '\t' || c == '\r';
	}

	// Copies the first word of the text; rest points to the first character after the blanks
	// that follow the word.
	void split_word(LPCSTR text, LPSTR word, u32 word_size, LPCSTR& rest)
	{
		u32 length = 0;
		while (text[length] && !is_blank(text[length]))
			++length;
		const u32 copied = _min(length, word_size - 1);
		strncpy(word, text, copied);
		word[copied] = 0;
		rest = text + length;
		while (is_blank(*rest))
			++rest;
	}

	// Reads the test file into s_lines. Skipped lines are counted, so that a line number in
	// the log is the line number in the file.
	bool load_lines(LPCSTR name)
	{
		// The harness may have written the file after the engine listed the folder.
		FS.get_path("$app_data_root$")->m_Flags.set(FS_Path::flNeedRescan, TRUE);
		FS.rescan_pathes();

		string_path file_name;
		strconcat(file_name, "tas_tests\\", name, ".txt");
		IReader* reader = FS.r_open("$app_data_root$", file_name);
		if (!reader) {
			Msg("%s cannot open $app_data_root$\\%s", c_log_prefix, file_name);
			FlushLog();
			return false;
		}

		LPCSTR data = (LPCSTR)reader->pointer();
		const u32 size = (u32)reader->length();
		u32 number = 0;
		for (u32 begin = 0; begin < size; ) {
			u32 end = begin;
			while (end < size && data[end] != '\n')
				++end;
			++number;
			u32 first = begin;
			u32 last = end;
			while (first < last && is_blank(data[first]))
				++first;
			while (last > first && is_blank(data[last - 1]))
				--last;
			if (last > first && data[first] != ';') {
				s_lines.push_back(STestLine());
				s_lines.back().number = number;
				s_lines.back().text.assign(data + first, last - first);
			}
			begin = end + 1;
		}
		FS.r_close(reader);
		return true;
	}

	TasTestWaitFn find_wait_function(LPCSTR name)
	{
		for (u32 i = 0; i < s_wait_function_count; ++i) {
			if (!xr_strcmp(s_wait_functions[i].name, name))
				return s_wait_functions[i].fn;
		}
		return 0;
	}

	void finish()
	{
		Msg("%s done", c_log_prefix);
		FlushLog();
		s_active = false;
	}

	// Ends the test at a line it cannot get past. The game quits: an unattended run must not
	// stay open, and the harness reads the reason in the log.
	void abort_test(LPCSTR reason, const STestLine& line)
	{
		Msg("%s %s line %u: %s", c_log_prefix, reason, line.number, line.text.c_str());
		FlushLog();
		s_active = false;
		s_wait = eWaitNone;
		Console->Execute("quit");
	}

	u32 float_bits(float value)
	{
		u32 bits;
		memcpy(&bits, &value, sizeof(bits));
		return bits;
	}

	void print_actor()
	{
		CActor* actor = Actor();
		if (!actor) {
			Msg("%s actor none", c_log_prefix);
			FlushLog();
			return;
		}
		const Fvector& position = actor->Position();
		// The velocity as the trace recorder reads it (TASTrace.cpp).
		Fvector velocity;
		actor->PHGetLinearVell(velocity);
		Msg("%s actor tick=%I64u pos=%08X %08X %08X health=%08X power=%08X gtime=%016I64X steps=%I64u vel=%08X %08X %08X", c_log_prefix,
			g_tas_tick, float_bits(position.x), float_bits(position.y), float_bits(position.z),
			float_bits(actor->conditions().GetHealth()), float_bits(actor->conditions().GetPower()),
			u64(Level().GetEnvironmentGameTime()), ph_world ? ph_world->TASScheduledSteps() : u64(0),
			float_bits(velocity.x), float_bits(velocity.y), float_bits(velocity.z));
		FlushLog();
	}

	void print_pure_active()
	{
		LPCSTR names[64];
		u32 until_load = 0;
		const u32 count = _min(SrmPureActive(names, 64, &until_load), u32(64));
		xr_string text;
		for (u32 i = 0; i < count; ++i) {
			if (i)
				text += ", ";
			text += names[i];
		}
		Msg("%s pure_active %s", c_log_prefix, text.c_str());
		Msg("%s pure_until_load %u", c_log_prefix, until_load);
		char solver[64], seeds[128];
		TasRandomWords(solver, seeds);
		Msg("%s random_words %s | %s", c_log_prefix, solver, seeds);
	}

	bool move_actor_up(float metres)
	{
		CActor* actor = Actor();
		if (!actor)
			return false;
		Fvector position = actor->Position();
		position.y += metres;
		const SRotation& orientation = actor->Orientation();
		Fvector direction;
		direction.set(-orientation.pitch, orientation.yaw, 0.f);
		actor->MoveActor(position, direction);
		return true;
	}

	bool move_actor_to(float x, float y, float z)
	{
		CActor* actor = Actor();
		if (!actor)
			return false;
		Fvector position;
		position.set(x, y, z);
		const SRotation& orientation = actor->Orientation();
		Fvector direction;
		direction.set(-orientation.pitch, orientation.yaw, 0.f);
		actor->MoveActor(position, direction);
		return true;
	}

	void conditions_end()
	{
		if (!s_conditions_writer)
			return;
		string64 line;
		sprintf_s(line, sizeof(line), "# end records=%u", s_conditions_records);
		s_conditions_writer->w_string(line);
		FS.w_close(s_conditions_writer);
		s_conditions_writer = 0;
	}

	// Called on every frame, also when no test runs: opens the armed file when a script runs,
	// writes one line per advancing tick and closes the file when the script stops.
	void conditions_on_frame()
	{
		if (s_conditions_writer && !TASReplayerIsRunning())
			conditions_end();
		if (!s_conditions_writer && s_conditions_armed[0] && TASReplayerIsRunning()) {
			string_path file_name;
			sprintf_s(file_name, sizeof(file_name), "tas_trace_%s.txt", s_conditions_armed);
			s_conditions_armed[0] = 0;
			s_conditions_writer = FS.w_open("$logs$", file_name);
			if (!s_conditions_writer) {
				Msg("%s cannot open %s", c_log_prefix, file_name);
				return;
			}
			s_conditions_records = 0;
			s_conditions_start_tick = g_tas_tick;
		}
		if (!s_conditions_writer || !TASLockstepActive() || !TASLockstepAdvancedThisFrame())
			return;
		CActor* actor = Actor();
		if (!actor)
			return;
		string128 line;
		sprintf_s(line, sizeof(line), "%I64u %08X %08X %016I64X", g_tas_tick - s_conditions_start_tick,
			float_bits(actor->conditions().GetHealth()), float_bits(actor->conditions().GetPower()),
			u64(Level().GetGameTime()));
		s_conditions_writer->w_string(line);
		++s_conditions_records;
	}

	// Deletes <saves>\<name>.sav and .dds on the disk only, as a person or another program would: the
	// file system's index of the saves folder is not told. Only names starting with tas_test_.
	bool delete_save(LPCSTR name)
	{
		if (!name || strncmp(name, "tas_test_", 9) || strpbrk(name, "/\\:.*?\"<>| "))
			return false;
		string_path relative, path;
		sprintf_s(relative, sizeof(relative), "%s.sav", name);
		FS.update_path(path, "$game_saves$", relative);
		const BOOL deleted = DeleteFileA(path);
		sprintf_s(relative, sizeof(relative), "%s.dds", name);
		FS.update_path(path, "$game_saves$", relative);
		DeleteFileA(path);
		Msg("%s deleted save %s %s", c_log_prefix, name, deleted ? "ok" : "missing");
		FlushLog();
		return true;
	}

	// Executes an immediate directive or begins a wait. Returns false when the directive or
	// its argument cannot be read.
	bool begin_directive(const STestLine& line)
	{
		string64 word;
		LPCSTR argument;
		split_word(line.text.c_str(), word, sizeof(word), argument);

		if (!xr_strcmp(word, "@log")) {
			Msg("%s %s", c_log_prefix, argument);
			return true;
		}
		if (!xr_strcmp(word, "@flush")) {
			FlushLog();
			return true;
		}
		if (!xr_strcmp(word, "@actor")) {
			print_actor();
			return true;
		}
		if (!xr_strcmp(word, "@pure_active")) {
			print_pure_active();
			return true;
		}
		if (!xr_strcmp(word, "@conditions")) {
			if (!argument[0] || xr_strlen(argument) >= sizeof(s_conditions_armed) || strchr(argument, '\\') || strchr(argument, '/') || strchr(argument, ':'))
				return false;
			conditions_end();
			strcpy_s(s_conditions_armed, sizeof(s_conditions_armed), argument);
			return true;
		}
		if (!xr_strcmp(word, "@move_up")) {
			char* end = 0;
			const double metres = strtod(argument, &end);
			if (end == argument || *end || !(metres > 0.0))
				return false;
			return move_actor_up(float(metres));
		}
		if (!xr_strcmp(word, "@move_to")) {
			double coordinates[3];
			LPCSTR cursor = argument;
			for (int i = 0; i < 3; ++i) {
				char* end = 0;
				coordinates[i] = strtod(cursor, &end);
				if (end == cursor || !_finite(coordinates[i]))
					return false;
				cursor = end;
			}
			while (is_blank(*cursor))
				++cursor;
			if (*cursor)
				return false;
			return move_actor_to(float(coordinates[0]), float(coordinates[1]), float(coordinates[2]));
		}
		if (!xr_strcmp(word, "@delete_save")) {
			return delete_save(argument);
		}
		if (!xr_strcmp(word, "@timeout")) {
			const int seconds = atoi(argument);
			if (seconds <= 0)
				return false;
			s_timeout_sec = u32(seconds);
			return true;
		}

		EWaitKind kind;
		if (!xr_strcmp(word, "@wait_menu"))			kind = eWaitMenu;
		else if (!xr_strcmp(word, "@wait_level"))	kind = eWaitLevel;
		else if (!xr_strcmp(word, "@wait_script"))	kind = eWaitScript;
		else if (!xr_strcmp(word, "@wait_script_start"))	kind = eWaitScriptStart;
		else if (!xr_strcmp(word, "@wait_script_actor"))	kind = eWaitScriptActor;
		else if (!xr_strcmp(word, "@wait_frames"))	kind = eWaitFrames;
		else if (!xr_strcmp(word, "@wait_ms"))		kind = eWaitMs;
		else if (!xr_strcmp(word, "@until"))		kind = eWaitUntil;
		else if (!xr_strcmp(word, "@wait"))			kind = eWaitFunction;
		else										return false;

		if (kind == eWaitFrames || kind == eWaitMs || kind == eWaitUntil) {
			if (!isdigit((unsigned char)argument[0]))
				return false;
			s_wait_count = u32(atoi(argument));
		}
		if (kind == eWaitUntil) {
			while (*argument && !is_blank(*argument))
				++argument;
			while (is_blank(*argument))
				++argument;
			s_until_next_ms = Device.dwTimeContinual;
		}
		if (kind == eWaitFunction || kind == eWaitUntil) {
			LPCSTR function_argument;
			split_word(argument, s_wait_name, sizeof(s_wait_name), function_argument);
			if (!s_wait_name[0] || (kind == eWaitUntil && strpbrk(s_wait_name, "\\/:.")))
				return false;
			s_wait_argument = function_argument;
		}

		s_wait = kind;
		s_wait_start_ms = Device.dwTimeContinual;
		s_wait_frames = 0;
		s_wait_script_seen = false;
		return true;
	}

	bool wait_finished()
	{
		const bool loading = pApp && pApp->IsLoading();
		switch (s_wait) {
		case eWaitMenu: {
			CMainMenu* main_menu = MainMenu();
			return main_menu && main_menu->IsActive() && !loading;
		}
		case eWaitLevel:
			return g_pGameLevel && g_pGameLevel->bReady && !loading && Device.dwPrecacheFrame == 0;
		case eWaitScript:
			if (TASReplayerIsRunning()) {
				s_wait_script_seen = true;
				return false;
			}
			return s_wait_script_seen;
		case eWaitScriptStart:
			return !!TASReplayerIsRunning();
		case eWaitScriptActor:
			if (TASReplayerIsRunning()) {
				s_wait_script_seen = true;
				return false;
			}
			if (!s_wait_script_seen)
				return false;
			print_actor();
			return true;
		case eWaitFrames:
			return s_wait_frames >= s_wait_count;
		case eWaitMs:
			return Device.dwTimeContinual - s_wait_start_ms >= s_wait_count;
		case eWaitUntil: {
			string_path file_name, path;
			strconcat(file_name, "tas_tests\\", s_wait_name, ".go");
			FS.update_path(path, "$app_data_root$", file_name);
			if (DeleteFile(path))
				return true;
			if (s32(Device.dwTimeContinual - s_until_next_ms) >= 0) {
				s_until_next_ms = Device.dwTimeContinual + s_wait_count;
				if (!s_wait_argument.empty())
					Console->Execute(s_wait_argument.c_str());
				FlushLog();
			}
			return false;
		}
		case eWaitFunction: {
			// Looked up on every frame: the function may be registered while the test waits.
			TasTestWaitFn fn = find_wait_function(s_wait_name);
			return fn && fn(s_wait_argument.c_str());
		}
		}
		return true;
	}
}

void TasTestDriverStart(LPCSTR name)
{
	if (s_active) {
		Msg("%s a test is already running", c_log_prefix);
		return;
	}
	if (!name || !name[0] || xr_strlen(name) >= sizeof(string64)) {
		Msg("%s usage: tas_autotest <name>, for the test file $app_data_root$\\tas_tests\\<name>.txt", c_log_prefix);
		return;
	}

	s_lines.clear();
	if (!load_lines(name))
		return;

	s_current = 0;
	s_wait = eWaitNone;
	s_timeout_sec = c_default_timeout_sec;
	Msg("%s start %s (%u lines)", c_log_prefix, name, u32(s_lines.size()));
	// The first flush of a test run: the harness takes a game that has written no log line a
	// minute after its start for one that hangs at the start.
	FlushLog();
	if (s_lines.empty()) {
		finish();
		return;
	}
	s_active = true;
}

void TasTestDriverOnFrame()
{
	conditions_on_frame();
	TasEdWorldLogOnFrame();
	if (!s_active)
		return;

	// s_lines cannot change below: TasTestDriverStart refuses a second test while one runs.
	const STestLine& line = s_lines[s_current];
	if (s_wait == eWaitNone && !strncmp(line.text.c_str(), "@same_frame", 11) && is_blank(line.text.c_str()[11])) {
		// The next n lines in this frame: commands only, so that no wait can split them.
		const int count = atoi(line.text.c_str() + 12);
		bool readable = count > 0 && s_current + u32(count) < s_lines.size();
		for (int i = 1; readable && i <= count; ++i)
			readable = s_lines[s_current + i].text[0] != '@';
		if (!readable) {
			abort_test("ERROR", line);
			return;
		}
		for (int i = 1; i <= count; ++i)
			Console->Execute(s_lines[s_current + i].text.c_str());
		s_current += u32(count);
	}
	else if (s_wait == eWaitNone) {
		if (line.text[0] != '@')
			Console->Execute(line.text.c_str());
		else if (!begin_directive(line)) {
			abort_test("ERROR", line);
			return;
		}
	}

	if (s_wait != eWaitNone) {
		++s_wait_frames;
		if (!wait_finished()) {
			if (u64(Device.dwTimeContinual - s_wait_start_ms) >= u64(s_timeout_sec) * 1000)
				abort_test("TIMEOUT", line);
			return;
		}
		s_wait = eWaitNone;
	}

	++s_current;
	if (s_current >= s_lines.size())
		finish();
}

bool TasTestDriverActive()
{
	return s_active;
}

void TasTestDriverRegisterWait(LPCSTR directive_name, TasTestWaitFn fn)
{
	for (u32 i = 0; i < s_wait_function_count; ++i) {
		if (!xr_strcmp(s_wait_functions[i].name, directive_name)) {
			s_wait_functions[i].fn = fn;
			return;
		}
	}
	R_ASSERT2(s_wait_function_count < c_max_wait_functions, "too many test wait functions");
	SWaitFunction& entry = s_wait_functions[s_wait_function_count++];
	strncpy(entry.name, directive_name, sizeof(entry.name) - 1);
	entry.name[sizeof(entry.name) - 1] = 0;
	entry.fn = fn;
}
