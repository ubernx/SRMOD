"""The world around a standing actor repeats between replays (plan 3 Task 19).

Under the lockstep the actor's path repeats; this scenario asks whether the monsters and stalkers of the
Bar do too, after a load from the main menu and after a load from inside the level. The world's state per
tick comes from tas_test_world_log 1 (xr_3da/xrGame/tas_editor/TasEdWorldLog.h): one line per tick with a
hash over every online creature, and with tas_test_world_object the position of one named object, here
the pseudodog bar_m_pseudodog_e_0001 that met the user's route in Task 17.

The script is tools/tas_tests/scripts/bar_stand.ltx: the start zone of the user's barstrafed.ltx and a
wait, so the actor stands. It is installed as gamedata/config/bar_stand.ltx; every other active level script of
l05_bar in the config folder is switched off for the run by an override in the private script root
(h.hide_level_scripts). The configuration is the user's (barstrafed_common.user_values: early autostart, the lockstep's
automatic switch at the real pace). The save is tas_test_bar (the harness's copy of tasdev_bar_south).

Game starts (STARTS): start 1 loads the save from the main menu and then three times from inside the level;
start 2 loads it from the main menu once. Every run lasts TICKS frames after the script's start (the run
before s1_reload3 EXTRA_FRAMES more, so that a load after a run of another length is measured too), then the
script is stopped (the lockstep goes off with it, so the next load starts its ticks at 1 again, as a load
of the user's does). After its last run start 1 lets the live world run KEY_LIVE_FRAMES frames and starts the
script by name, as its key does (run s1_key, not in the table): the clock's step at that lockstep entry. With the environment variable TAS_WORLD_LONG=1 the scenario runs instead two game
starts with one load from the main menu each, LONG_TICKS frames each: are two such loads the same for
longer? Two more environment variables serve a diagnosis: TAS_WORLD_TICKS=<n> shortens every run to n
frames, and TAS_WORLD_LOG=2 adds a line per creature on the first 300 ticks of every run (TasEdWorldLog.h).

Lines: a NOTE table, for every pair of runs the first tick in which the world hash parts, the first tick in
which the hash over the living creatures parts, the first tick in which the named object's position parts and
the first tick in which ::Random's word parts ("-" when they agree over all common ticks); a NOTE line per run
with its start lines (TasEdWorldLog.h, "world start"), the fourth of which gives the state of every generator
of xrGame the AI draws from whose state can be read without a draw.

The rnd column is ::Random's word at the start of the tick's FrameMove, before the tick's seed (plan 3 Task 20:
with the replayer on, a load's start and every tick seed ::Random from the tick counted from the load,
xr_3da/TASLoadClock.h). It holds every draw of the previous tick's update and of the previous frame's render, so
it parts when the number of draws parts; read after the seed it could not part.

Checks:
- "runs complete": every game start finished undisturbed and every run logged its ticks;
- "table built from every run's log": every run logged its script's start tick, its four start lines, and a
  world line and an object line on every tick from its script's start tick over the run's length;
- "one phase on the load grid" (plan 3 Task 20): the clock at every load's first tick stands at one distance
  from a multiple of LOAD_GRID_MS, a load from the main menu, loads inside the level and a load after a longer
  run alike (a load under the replayer starts on a held clock, xr_3da/TASLoadClock.h);
- "a script started in a live world": the clock's step at its lockstep entry is one tick and the real time of
  that frame (step, frame_ms and tick_ms of its first start line), no leap.

Not a check: whether the world hash is equal between all runs. It is not (plan 3 Task 19 measured it: the
Bar's world parts between any two runs from tick 4 to 6, two loads from the main menu in two game starts
included, because ::Random, the logical clock, the scheduler and the generators of the fourth start line
differ after every load). Plan 3 Task 20 repaired what it could; its fix round 1 was the last round of that
hunt. On its final head, in three calls of 3000 ticks, every pair of runs kept an equal world for 57 to 117
ticks: two loads from inside the level 57 to 67, two loads from the main menu in two game starts 85 to 117, a
load from the main menu against a load from inside the level 57 to 112 (with TAS_WORLD_TICKS=300 the latter
parts at tick 6 or 7). See docs/tas-lockstep.md, "What repeats under the replayer". The
equality therefore stays a measurement: a NOTE line that names the first parting of every run against the
first and says that this is known and open, so that "tas_harness all" is not red because of a known open
matter. It becomes a check (EQUALITY_IS_CHECKED = True) only when the world is equal over 3000 ticks in three
calls in a row.
"""
import os
import re

NAME = "world_repeat"
ORDER = 212

SCRIPT_KEY = "bar_stand.ltx"
SCRIPT_NAME = "bar_stand"
OBJECT = "bar_m_pseudodog_e_0001"
STARTS = (3, 0)		# loads from inside the level after the full load, per game start
TICKS = 3000
# Frames a run lasts beyond TICKS, by its index in its game start: the run before s1_reload3 is longer, so that
# a load after a run of another length is measured too (the clock before that load stands elsewhere).
EXTRA_FRAMES = (0, 0, 317, 0)
KEY_RUN = "s1_key"		# the script started by name (as by its key) in the live world after start 1's last run
KEY_LIVE_FRAMES = 60	# legacy frames of the live world before that start
KEY_FRAMES = 10			# its ticks before it is stopped
LOAD_GRID_MS = 131072	# c_tas_load_clock_period_ms (xr_3da/TASLockstepMath.h): a load starts its clock on this grid
LONG_STARTS = (0, 0)
LONG_TICKS = 8000
GAME_TIMEOUT_S = 300
LONG_TIMEOUT_S = 330
START_LINES = 4			# the start lines a run logs (TasEdWorldLog.h)
EQUALITY_IS_CHECKED = False	# a measurement: the world's equality between runs is known and open (plan 3 Task 20, last round)

WORLD_LINE = re.compile(r"^\[tas_test\] world tick=(\d+) n=(\d+) hash=([0-9A-F]{8}) live=([0-9A-F]{8}) rnd=([0-9A-F]{8})$")
OBJECT_LINE = re.compile(r"^\[tas_test\] world object tick=(\d+) name=(\S+) (.*)$")
START_LINE = re.compile(r"^\[tas_test\] world start (.*)$")
RUN_LINE = re.compile(r"^\[tas_test\] world_repeat run (\S+)$")
SCRIPT_START = re.compile(r"autostart \(early\) at tick (\d+)|autostart at tick (\d+)")


def run_names(start, reloads):
	return ["s%d_full" % start] + ["s%d_reload%d" % (start, index) for index in range(1, reloads + 1)]


def test_text(start, reloads, ticks, timeout_s):
	lines = ["@timeout %d" % (timeout_s - 20), "@wait_menu", "tas_test_world_log %s" % os.environ.get("TAS_WORLD_LOG", "1"),
		"tas_test_world_object " + OBJECT]
	for index, name in enumerate(run_names(start, reloads)):
		load = "start server(tas_test_bar/single/alife/load) client(localhost)" if index == 0 else "load tas_test_bar"
		extra = EXTRA_FRAMES[index] if index < len(EXTRA_FRAMES) else 0
		lines += ["@log world_repeat run " + name, "tas_trace ws_" + name, load, "@wait_script_start", "@wait_frames %d" % (ticks + extra),
			"tas_replayer_stop", "@wait_frames 5"]
	if start == 1:
		lines += ["@wait_frames %d" % KEY_LIVE_FRAMES, "@log world_repeat run " + KEY_RUN, "tas_replayer_run " + SCRIPT_NAME,
			"@wait_script_start", "@wait_frames %d" % KEY_FRAMES, "tas_replayer_stop", "@wait_frames 5"]
	lines += ["@log world_repeat end", "@flush", "quit", ""]
	return "\n".join(lines)


def lines_by_run(log_lines):
	"""{run name: [log lines]}: the lines after each "world_repeat run <name>" line, up to the next."""
	runs, current = {}, None
	for line in log_lines:
		match = RUN_LINE.match(line)
		if match:
			current = match.group(1)
			runs[current] = []
		elif current is not None:
			runs[current].append(line)
	return runs


def read_run(lines):
	"""{"world": {tick: (n, hash, live, rnd)}, "object": {tick: position text}, "start": [start texts], "script_tick": tick or None}."""
	world, obj, start, script_tick = {}, {}, [], None
	for line in lines:
		match = WORLD_LINE.match(line)
		if match:
			world[int(match.group(1))] = (int(match.group(2)), match.group(3), match.group(4), match.group(5))
			continue
		match = OBJECT_LINE.match(line)
		if match:
			obj[int(match.group(1))] = match.group(3)
			continue
		match = START_LINE.match(line)
		if match:
			start.append(match.group(1))
			continue
		match = SCRIPT_START.search(line)
		if match and script_tick is None:
			script_tick = int(match.group(1) or match.group(2))
	return {"world": world, "object": obj, "start": start, "script_tick": script_tick}


def first_parting(a, b, first, last, index=None):
	"""The first tick from first to last in which the two {tick: value} maps differ (on the value's element index
	when given), "missing <tick>" when one lacks it, or None when they agree."""
	for tick in range(first, last + 1):
		if tick not in a or tick not in b:
			return "missing %d" % tick
		va, vb = a[tick], b[tick]
		if index is not None:
			va, vb = va[index], vb[index]
		if va != vb:
			return tick
	return None


def table(runs, ticks):
	"""[(a, b, world parting, living parting, object parting, random parting)] for every pair of runs, from the first
	run's script tick over ticks ticks; each parting is a tick, "missing <tick>" or "-"."""
	rows = []
	names = list(runs)
	for i in range(len(names)):
		for j in range(i + 1, len(names)):
			a, b = runs[names[i]], runs[names[j]]
			first = a["script_tick"] or 1
			last = first + ticks - 1
			parts = [first_parting(a["world"], b["world"], first, last, 1), first_parting(a["world"], b["world"], first, last, 2),
				first_parting(a["object"], b["object"], first, last), first_parting(a["world"], b["world"], first, last, 3)]
			rows.append((names[i], names[j]) + tuple("-" if p is None else p for p in parts))
	return rows


def table_problems(runs, ticks):
	"""Why the table cannot be built from a run's log: [text], empty when every run logged its script's start tick,
	its START_LINES start lines and a world line and an object line on each of its ticks ticks."""
	problems = []
	for name, r in runs.items():
		if r["script_tick"] is None:
			problems.append("%s: no script start tick" % name)
			continue
		if len(r["start"]) < START_LINES:
			problems.append("%s: %d of %d start lines" % (name, len(r["start"]), START_LINES))
		ticks_range = range(r["script_tick"], r["script_tick"] + ticks)
		missing = [tick for tick in ticks_range if tick not in r["world"]]
		if missing:
			problems.append("%s: %d ticks without a world line, the first %d" % (name, len(missing), missing[0]))
		missing = [tick for tick in ticks_range if tick not in r["object"]]
		if missing:
			problems.append("%s: %d ticks without an object line, the first %d" % (name, len(missing), missing[0]))
	return problems


def start_field(run_info, key):
	"""An integer field of a run's first start line ("tglobal", "step", ...), or None."""
	if not run_info["start"]:
		return None
	match = re.search(r"(?:^| )%s=(-?\d+)(?: |$)" % re.escape(key), run_info["start"][0])
	return int(match.group(1)) if match else None


def phase_problems(runs):
	"""The clock at every load's first tick stands on the load grid with one phase: [text] when not, else []."""
	phases = {}
	for name, r in runs.items():
		tglobal = start_field(r, "tglobal")
		if tglobal is None:
			return ["%s: no clock in its first start line" % name]
		phases[name] = tglobal % LOAD_GRID_MS
	if len(set(phases.values())) <= 1:
		return []
	return ["phases " + ", ".join("%s %d" % (name, phase) for name, phase in phases.items())]


def key_step_problem(key_run):
	"""The clock's step at the entry of a script started in a live world is one tick plus at most the real time of
	that frame (no leap): a text when not, else ""; the second value describes what was measured."""
	if key_run is None or not key_run["start"]:
		return "no start lines of the key-started run", "-"
	step, frame_ms, tick_ms = start_field(key_run, "step"), start_field(key_run, "frame_ms"), start_field(key_run, "tick_ms")
	if step is None or frame_ms is None or tick_ms is None:
		return "no step, frame_ms or tick_ms in its first start line", "-"
	measured = "step %d ms, tick %d ms, real frame %d ms" % (step, tick_ms, frame_ms)
	if step < tick_ms or step > tick_ms + frame_ms + 2:
		return measured, measured
	return "", measured


def run(h, options):
	common = h.scenario_helper("barstrafed_common")
	long_run = os.environ.get("TAS_WORLD_LONG") == "1"
	starts, ticks, timeout_s = (LONG_STARTS, LONG_TICKS, LONG_TIMEOUT_S) if long_run else (STARTS, TICKS, GAME_TIMEOUT_S)
	ticks = int(os.environ.get("TAS_WORLD_TICKS", ticks))
	h.install_scripts({SCRIPT_KEY: os.path.join(h.TESTS_DIR, "scripts", SCRIPT_KEY)})
	h.hide_level_scripts("l05_bar")
	h.install_saves({"tas_test_bar": "tasdev_bar_south"})
	values, notes = common.user_values(os.path.join(h.USER_APPDATA, "user.ltx"))
	for text in notes:
		print("NOTE world_repeat configuration: " + text, flush=True)
	runs, problems, key_run = {}, [], None
	for start, reloads in enumerate(starts, 1):
		test = "world_repeat_s%d" % start
		names = run_names(start, reloads)
		h.install_test(test, test_text(start, reloads, ticks, timeout_s))
		for name in names:
			h.keep_trace("ws_" + name, "stale")
		h.write_config(values, test)
		result = h.run_game(timeout_s)
		problem = h.run_problem(result)
		if problem:
			problems.append("start %d: %s" % (start, problem))
		per_run = lines_by_run(result.log_lines)
		for name in names:
			h.keep_trace("ws_" + name, "world_repeat")
			runs[name] = read_run(per_run.get(name, []))
			if not runs[name]["world"]:
				problems.append("%s: no world lines" % name)
		if start == 1 and not long_run:
			key_run = read_run(per_run.get(KEY_RUN, []))
			print("NOTE world_repeat %s: %s" % (KEY_RUN, " | ".join(key_run["start"]) or "no start lines"), flush=True)

	for name, r in runs.items():
		print("NOTE world_repeat %s: script tick %s, %d world lines; %s" % (name, r["script_tick"], len(r["world"]), " | ".join(r["start"])),
			flush=True)
	rows = table(runs, ticks)
	print("NOTE world_repeat table over %d ticks (run a, run b: first tick the world hash parts; first tick the living creatures' "
		"hash parts; first tick %s's position parts; first tick ::Random's word parts)" % (ticks, OBJECT), flush=True)
	for row in rows:
		print("NOTE world_repeat   %s / %s: world %s; living %s; %s %s; random %s" % (row[0], row[1], row[2], row[3], OBJECT, row[4], row[5]),
			flush=True)

	checks = []
	text = "world_repeat runs complete (%d runs in %d game starts)" % (len(runs), len(starts))
	checks.append((not problems, text if not problems else "%s: %s" % (text, "; ".join(problems))))
	missing = table_problems(runs, ticks)
	text = "world_repeat table built from every run's log (%d runs, %d ticks each)" % (len(runs), ticks)
	checks.append((bool(runs) and not missing, text if not missing else "%s: %s" % (text, "; ".join(missing))))
	phases = phase_problems(runs)
	text = "world_repeat the clock at every load's first tick has one phase on the %d ms load grid (%d runs)" % (LOAD_GRID_MS, len(runs))
	checks.append((bool(runs) and not phases, text if not phases else "%s: %s" % (text, "; ".join(phases))))
	if not long_run:
		problem, measured = key_step_problem(key_run)
		text = "world_repeat a script started in a live world: the clock steps by one tick and the frame's real time at the entry, no leap"
		checks.append((not problem, "%s (%s)" % (text, measured) if not problem else "%s: %s" % (text, problem)))
	first_run = next(iter(runs)) if runs else "-"
	parted = ["%s: %s" % (row[1], row[2]) for row in rows if row[0] == first_run and row[2] != "-"]
	text = "world_repeat world hash equal between all runs over %d ticks (against %s)" % (ticks, first_run)
	if EQUALITY_IS_CHECKED:
		checks.append((bool(runs) and not parted and not problems, text if not parted else "%s: %s" % (text, "; ".join(parted))))
	elif parted:
		print("NOTE %s: no, the first partings %s; known and open (plan 3 Task 20)" % (text, "; ".join(parted)), flush=True)
	else:
		print("NOTE %s: yes; a measurement until the world is equal over 3000 ticks in three calls, so it is not a check yet" % text,
			flush=True)
	return checks
