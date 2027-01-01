"""tas_stamina_mapswitch: the deterministic stamina credit of a map switch, across a real level change, Bar to Garbage.

From the save tasdev_bar_south (as tas_test_bar), a first "tas_replayer_exec" drains the power: it sprints west from the
save's point over the open ground south of the Bar's changer, jumping STAMINA_JUMPS times, then turns and sprints back east
jumping STAMINA_JUMPS times (each jump costs jump_power while a move key is held; with no move key held,
CActorCondition::UpdateCondition runs ConditionStand, also in the air, so jumps in place regain more than they cost).
After that script ends, a second one waits on levelchange(1), and once it runs the test driver moves the actor into
exit_to_garbage_01 with "@move_to 349.80 7.00 -161.45" (the point of level_reload_replay.py), so the replayer's gate
answers the box with Yes and the change follows the drain without a walk back. The actor's power is printed with "@actor"
once after the drain and on every frame from the move on, across the load, and on the Garbage. One game start per case. The drain keeps the power
plus the l02garbage credit (+0.190) below the cap of 1 (about 0.69 at the change), so the checks below measure the
credit's amount (a capped B would pass any credit of 0.11 or more); every credited case checks that B is below 1 (a setup
check: else raise STAMINA_JUMPS).

Vanilla turns a load's wall time into game time, and the actor regains stamina for it. SRMOD removes the load time
(lockstep, the replayer's held load clock); with tas_stamina_mapswitch 1 and lockstep at the spawn, the actor's spawn on
a level loaded from the level-change entry autosave credits the standing regain of the destination level's fixed load time instead
(TASStaminaMapswitch.h, c_level_loads): game_sec = load_ms * time factor / 1000, and
power + game_sec * (satiety_power_v - stand_power) = power + game_sec * 0.005055 with stock actor.ltx, at most 1.
Each "[tas] load: N ms" line (the measured wall time of a load, diagnostic only) is noted, so a run reports it.

Regression cases (the default):
- ON: tas_lockstep 1, tas_stamina_mapswitch 1. Exactly one "[tas] map switch: stamina A -> B (level: ms ...)" line
  for l02garbage; game_sec = ms * factor / 1000 within 1e-3; A equals the last Bar power (the autosave's power) within
  1e-6 as printed; B is below 1 (not capped); B - A = 3751 ms * 10 / 1000 * 0.005055 = 0.189613 and
  B = min(1, A + game_sec*0.005055), both within 1e-5; the first Garbage "@actor" power is B up to the standing regain of
  the game time from the last Bar sample to it (-1e-6, +1e-5).
- OFF: tas_lockstep 1, tas_stamina_mapswitch 0. No map-switch line and no "[tas] load:" line; the first Garbage power
  equals the last Bar power (the legacy lockstep behaviour: zero regain).
- HARD: tas_lockstep 1, tas_stamina_mapswitch 1; after the arrival has settled, "quickhardload <user>_autosave"
  full-loads the entry autosave (then saves and loads <user>_quicksave, which must not credit again): exactly two
  map-switch lines; the second credits again from the autosave's power (its A, B, ms and game time equal the
  arrival's within 1e-6), and the first "@actor" power after the second line is the arrival's B up to the standing regain
  of the game time from the last Bar sample to it (both loads start from the autosave's game time; -1e-6, +1e-5).
- ON, OFF, HARD, no double credit: the first Garbage sample's game time is at most 300 ms (3 ticks) after the last Bar
  sample's (the load costs no game time), and between consecutive Garbage samples of one load the game time moves at
  most 100 ms per tick (lockstep 1, ph_frequency 100, time factor 10) and the power at most 0.1 s * 0.005055 per tick
  (+1e-5): vanilla's regain would arrive later, with the client clock's re-anchor by the post-load sv_force_sync config,
  and shows as a jump of game time.
- C: tas_lockstep 0, lockstep_auto 0, the replayer on: no map-switch line. The held load clock keeps the load itself out
  of game time, but without lockstep the client's game time re-anchors by about 5 s after the arrival, so part of the
  load still counts and a credit would stack on it; the spawn credits only in lockstep. The largest power and game-time
  steps on the Garbage after the arrival are noted, not checked (lockstep off: frame lengths vary).
No in-game case runs the vanilla path (tas_lockstep 0 and the replayer off at the load): the replayer's levelchange(1)
answers the box and stops the program in the same frame (TASReplayer BeforeFrame), before any later token could switch
the replayer off, so the load always starts on the held clock. The spawn gate reads lockstep only, so C covers the
lockstep-0 side of it in game; the unit test xr_3da/tests/tas_stamina_mapswitch_test.cpp covers tasstamina::ShouldCredit.
Measurement case (not checked, only with STAMINA_CASES): B2 (lockstep 0, lockstep_auto 1: the replayer forces
lockstep at the load title, so it credits). It writes its rows like the regression cases.

The private <user>_autosave and <user>_quicksave (the arrival and quickhardload write them) are moved aside for the
run and put back afterwards; the ones the runs write are removed.
A thread stamps the wall time at which each "[tas_test]" line first appears in the log (every "@actor" flushes).
Options: STAMINA_CASES=ON,OFF,HARD,B2,C picks cases (default ON,OFF,HARD,C); STAMINA_JUMPS (default 8) sets the jumps
of each leg of the drain; STAMINA_SPRINT (default 50) the ticks of sprint before the first jump.
"""
import glob
import os
import re
import shutil
import tempfile
import threading
import time

NAME = "stamina_mapswitch"
ORDER = 9001

SPRINT = int(os.environ.get("STAMINA_SPRINT", "50"))
JUMPS = int(os.environ.get("STAMINA_JUMPS", "8"))
FRAMES = int(os.environ.get("STAMINA_FRAMES", "600"))
HARD_FRAMES = int(os.environ.get("STAMINA_HARD_FRAMES", "600"))
GAME_TIMEOUT_S = 420
# The drain: sprint west from the save's point (away from the changer, over the open ground south of the Bar's changer)
# jumping JUMPS times, then turn and sprint back east jumping JUMPS times. Every jump costs jump_power while a move key is
# held (with none held the actor regains standing power, also in the air).
DRAIN = "yaw(-90);pitch(0);+autosprint;+forward;waitPH(%d);%syaw(90);%s-forward;waitPH(5);"
JUMP = "+jump;airborne();-jump;ground();"
# The change: the gate waits first, then the test driver moves the actor into exit_to_garbage_01 (level_reload_replay.py).
CHANGE = "levelchange(1);waitPH(5);"
CHANGER_POINT = "349.80 7.00 -161.45"
BASE = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "0",
	"tas_replayer_saveloaded_default": "0",
	"tas_replayer_level_scripts_early": "0",
	"tas_strafebot": "0",
	"srm_speedometer_log": "0",
}
# (case, config values, hard reload, checked)
CASES = (
	("ON", {"tas_lockstep": "1", "tas_lockstep_auto": "1", "tas_stamina_mapswitch": "1"}, False, True),
	("OFF", {"tas_lockstep": "1", "tas_lockstep_auto": "1", "tas_stamina_mapswitch": "0"}, False, True),
	("HARD", {"tas_lockstep": "1", "tas_lockstep_auto": "1", "tas_stamina_mapswitch": "1"}, True, True),
	("B2", {"tas_lockstep": "0", "tas_lockstep_auto": "1"}, False, False),
	("C", {"tas_lockstep": "0", "tas_lockstep_auto": "0", "tas_stamina_mapswitch": "1"}, False, True),
)
DEFAULT_CASES = "ON,OFF,HARD,C"

REGEN_PER_GAME_SEC = 0.000055 + 0.005		# stock actor.ltx: satiety_power_v - stand_power
TICK_GAME_MS = 100		# lockstep 1, ph_frequency 100, time factor 10: one tick is 10 ms, 100 ms of game time
ACTOR = re.compile(r"^\[tas_test\] actor tick=(\d+) pos=(\S+) (\S+) (\S+) health=(\S+) power=(\S+) gtime=(\S+) steps=(\d+)")
CREDIT = re.compile(r"\[tas\] map switch: stamina ([-0-9.]+) -> ([-0-9.]+) \((\w+): (\d+) ms of load at time factor ([-0-9.]+) = "
	r"([-0-9.]+) s of game time; this load (-?\d+) ms; save ")
LOAD = re.compile(r"\[tas\] load: (\d+) ms from the last frame before the load to the client's game time")
# The first line of a level load in a Release log (xrServer::Connect); the arrival is the first one after the script start.
CONNECT = "SERVER: Connecting..."
GARBAGE_LOAD_MS = 3751		# TASStaminaMapswitch.h, c_level_loads: l02garbage
GARBAGE_CREDIT = GARBAGE_LOAD_MS * 10 / 1000.0 * REGEN_PER_GAME_SEC		# at the time factor 10: 0.189613


def user_name():
	return os.environ.get("USERNAME", "").lower()


def autosave_name():
	return "%s_autosave" % user_name()


def test_text(case, events, hard):
	lines = ["@log stamina %s begin" % case, "@timeout %d" % (GAME_TIMEOUT_S - 60), "@wait_menu",
		"start server(tas_test_bar/single/alife/load) client(localhost)", "@wait_level", "@wait_frames 100",
		"@log stamina %s loaded" % case, "@actor", "@conditions stamina_%s" % case, "tas_replayer_exec " + events, "@wait_script_start",
		"@log stamina %s script started" % case, "@wait_script_actor", "@log stamina %s drained" % case,
		"tas_replayer_exec " + CHANGE, "@wait_script_start", "@actor", "@move_to " + CHANGER_POINT]
	lines += ["@actor"] * FRAMES
	lines += ["@wait_level", "@log stamina %s level ready" % case]
	for _ in range(20):
		lines += ["@wait_ms 100", "@actor"]
	if hard:
		lines += ["@log stamina %s hard reload" % case, "quickhardload " + autosave_name()]
		lines += ["@actor"] * HARD_FRAMES
		lines += ["@wait_level", "@log stamina %s hard level ready" % case]
		for _ in range(20):
			lines += ["@wait_ms 100", "@actor"]
	lines += ["@log stamina %s end" % case, "@flush", "quit", ""]
	return "\n".join(lines)


class Stamper:
	"""Wall time of the first sight of every "[tas_test]" line of the log (by its ordinal among those lines)."""
	def __init__(self, h):
		self.h, self.stamps, self.stop_flag = h, [], False
		self.started = time.time()
		self.thread = threading.Thread(target=self.loop, daemon=True)

	def loop(self):
		while not self.stop_flag:
			path = self.h.game_log_path()
			if path and os.path.isfile(path) and os.path.getmtime(path) >= self.started:
				try:
					with open(path, "r", encoding="cp1251", errors="replace") as f:
						lines = [l.rstrip("\r\n") for l in f if l.startswith("[tas_test]")]
				except OSError:
					lines = []
				now = time.time()
				for i in range(len(self.stamps), len(lines)):
					self.stamps.append((now, lines[i]))
			time.sleep(0.02)


def fbits(word):
	import struct
	return struct.unpack("<f", struct.pack("<I", int(word, 16)))[0]


def index_of(lines, text, start=0):
	for i in range(start, len(lines)):
		if text in lines[i]:
			return i
	return -1


def samples(lines, start, end):
	"""[(log index, power, tick, game time ms)] of the "@actor" lines in lines[start:end]."""
	out = []
	for i in range(max(start, 0), min(end, len(lines))):
		m = ACTOR.match(lines[i].strip())
		if m:
			out.append((i, fbits(m.group(6)), int(m.group(1)), int(m.group(7), 16)))
	return out


def step_problems(segment):
	"""The steps between consecutive lockstep samples of one load that exceed one tick's standing regain per tick, in
	power (+1e-5) or game time (TICK_GAME_MS per tick, +1 ms): [text]."""
	out = []
	for (i0, p0, t0, g0), (i1, p1, t1, g1) in zip(segment, segment[1:]):
		ticks = t1 - t0
		if ticks < 0:
			out.append("tick %d -> %d goes back (lines %d, %d)" % (t0, t1, i0, i1))
			continue
		if g1 - g0 > ticks * TICK_GAME_MS + 1:
			out.append("game time +%d ms in %d tick(s) at tick %d" % (g1 - g0, ticks, t1))
		if p1 - p0 > ticks * TICK_GAME_MS / 1000.0 * REGEN_PER_GAME_SEC + 1e-5:
			out.append("power %.6f -> %.6f in %d tick(s) at tick %d" % (p0, p1, ticks, t1))
	return out


def no_double_credit(case, label, last_bar, segment):
	"""The no-double-credit checks of a lockstep case on one load's samples: [(ok, text)]."""
	checks = []
	if last_bar is not None and segment:
		gap = segment[0][3] - last_bar[3]
		checks.append((0 <= gap <= 3 * TICK_GAME_MS, "stamina %s: %s: the load costs no game time (first sample %d ms after the last Bar sample, at most %d)"
			% (case, label, gap, 3 * TICK_GAME_MS)))
	bad = step_problems(segment)
	checks.append((bool(segment) and not bad, "stamina %s: %s: no step above one tick's standing regain in %d samples%s"
		% (case, label, len(segment), (": " + "; ".join(bad[:3])) if bad else "")))
	return checks


def credits(lines):
	"""[(log index, A, B, level key, load ms, time factor, game sec, this load ms)] of the map-switch lines."""
	out = []
	for i, line in enumerate(lines):
		m = CREDIT.search(line)
		if m:
			out.append((i, float(m.group(1)), float(m.group(2)), m.group(3), int(m.group(4)), float(m.group(5)),
				float(m.group(6)), int(m.group(7))))
	return out


def loads(lines):
	"""[(log index, ms)] of the "[tas] load:" lines."""
	out = []
	for i, line in enumerate(lines):
		m = LOAD.search(line)
		if m:
			out.append((i, int(m.group(1))))
	return out


def expected_b(a, game_sec):
	return min(1.0, a + game_sec * REGEN_PER_GAME_SEC)


def power_after_credit(case, label, power, b, game_ms):
	"""A power sampled after the credit is B up to the standing regain of game_ms of game time (a bound of the game time
	from the spawn to the sample): (ok, text)."""
	top = b + max(game_ms, 0) / 1000.0 * REGEN_PER_GAME_SEC + 1e-5
	return (b - 1e-6 <= power <= top, "stamina %s: %s %.6f is B %.6f up to the regain of %d ms of game time (at most %.6f)"
		% (case, label, power, b, game_ms, top))


def check_case(case, lines):
	"""The checks of a regression case on its log lines: [(ok, text)]."""
	checks = []
	started = index_of(lines, "[tas_test] stamina %s script started" % case)
	arrival = index_of(lines, CONNECT, started) if started >= 0 else -1
	if started < 0 or arrival < 0:
		return [(False, "stamina %s: no script start (%s) or no level-change load after it (%s)" % (case, started, arrival))]
	bar = samples(lines, started, arrival)
	hard_at = index_of(lines, "[tas_test] stamina %s hard reload" % case, arrival)
	garbage = samples(lines, arrival, hard_at if hard_at >= 0 else len(lines))
	if not bar or not garbage:
		return [(False, "stamina %s: %d Bar and %d Garbage power samples" % (case, len(bar), len(garbage)))]
	last_bar, first_garbage = bar[-1][1], garbage[0][1]
	last_bar_gtime = bar[-1][3]
	found = credits(lines)
	arrival_credits = [c for c in found if c[0] > arrival and (hard_at < 0 or c[0] < hard_at)]
	if case in ("ON", "OFF", "HARD"):
		checks += no_double_credit(case, "arrival", bar[-1], garbage)
	if case == "OFF":
		checks.append((not found, "stamina OFF: no map-switch line (%d found)" % len(found)))
		measured = loads(lines)
		checks.append((not measured, "stamina OFF: no \"[tas] load:\" line (%d found)" % len(measured)))
		checks.append((first_garbage == last_bar, "stamina OFF: first Garbage power %.6f equals the last Bar power %.6f" % (first_garbage, last_bar)))
		return checks
	if case == "C":
		checks.append((not found, "stamina C: no map-switch line without lockstep at the spawn (%d found)" % len(found)))
		steps = [(p1 - p0, g1 - g0) for (_, p0, _, g0), (_, p1, _, g1) in zip(garbage, garbage[1:])]
		if steps:
			worst_p = max(steps, key=lambda s: s[0])
			worst_g = max(steps, key=lambda s: s[1])
			print("NOTE stamina C: last Bar power %.6f, first Garbage power %.6f; largest Garbage power step %+.6f (game time %+d ms), "
				"largest game-time step %+d ms (power %+.6f), %d samples" % (last_bar, first_garbage, worst_p[0], worst_p[1], worst_g[1],
				worst_g[0], len(garbage)), flush=True)
		return checks
	wanted = 2 if case == "HARD" else 1
	checks.append((len(found) == wanted and len(arrival_credits) == 1,
		"stamina %s: %d map-switch line(s) in all (%d wanted), %d at the arrival (1 wanted)" % (case, len(found), wanted, len(arrival_credits))))
	if not arrival_credits:
		return checks
	_, a, b, key, ms, factor, game_sec, this_ms = arrival_credits[0]
	checks.append((key == "l02garbage", "stamina %s: credit level key %s is l02garbage (this load %d ms)" % (case, key, this_ms)))
	checks.append((ms == GARBAGE_LOAD_MS, "stamina %s: credit load time %d ms is the table value of l02garbage (%d ms)" % (case, ms, GARBAGE_LOAD_MS)))
	checks.append((abs(game_sec - ms * factor / 1000.0) <= 1e-3,
		"stamina %s: credit game time %.3f s equals %d ms * factor %.2f / 1000" % (case, game_sec, ms, factor)))
	checks.append((abs(a - last_bar) <= 1e-6, "stamina %s: credit A %.6f equals the last Bar power %.6f" % (case, a, last_bar)))
	checks.append((b < 1.0 - 1e-6, "stamina %s: credit B %.6f is below the cap of 1, so the amount is measured (A %.6f; else raise STAMINA_JUMPS)"
		% (case, b, a)))
	checks.append((abs((b - a) - GARBAGE_CREDIT) <= 1e-5, "stamina %s: credit B - A = %.6f equals %d ms * 10 / 1000 * 0.005055 = %.6f"
		% (case, b - a, GARBAGE_LOAD_MS, GARBAGE_CREDIT)))
	checks.append((abs(b - expected_b(a, game_sec)) <= 1e-5, "stamina %s: credit B %.6f equals min(1, A + %.3f*0.005055) = %.6f"
		% (case, b, game_sec, expected_b(a, game_sec))))
	checks.append(power_after_credit(case, "first Garbage power", first_garbage, b, garbage[0][3] - last_bar_gtime))
	if case == "HARD":
		later = [c for c in found if hard_at >= 0 and c[0] > hard_at]
		if hard_at < 0 or not later:
			checks.append((False, "stamina HARD: no map-switch line after the hard reload (marker at %d)" % hard_at))
			return checks
		at2, a2, b2, key2, ms2, factor2, game_sec2, this_ms2 = later[0]
		checks.append((abs(a2 - a) <= 1e-6 and abs(b2 - b) <= 1e-6 and key2 == key and ms2 == ms and abs(game_sec2 - game_sec) <= 1e-6,
			"stamina HARD: the hard reload credits again from the autosave's power: %.6f -> %.6f, %s %d ms = %.3f s (arrival %.6f -> %.6f, %s %d ms = %.3f s)"
			% (a2, b2, key2, ms2, game_sec2, a, b, key, ms, game_sec)))
		after = samples(lines, at2, len(lines))
		if after:
			checks.append(power_after_credit(case, "first power after the hard reload", after[0][1], b, after[0][3] - last_bar_gtime))
		else:
			checks.append((False, "stamina HARD: no power sample after the hard reload's map-switch line"))
		done = index_of(lines, "* quickhardload: done", hard_at)
		checks.append((done >= 0 and index_of(lines, "! quickhardload", hard_at) < 0,
			"stamina HARD: quickhardload done (line %d), no refusal or abort" % done))
		# The quickload of the quicksave inside quickhardload is the last load: its samples run in one load.
		last_connect = max([i for i in range(hard_at, len(lines)) if CONNECT in lines[i]] or [-1])
		if last_connect >= 0:
			checks += no_double_credit(case, "after the hard reload", None, samples(lines, last_connect, len(lines)))
	return checks


def private_saves(h, names):
	paths = []
	for name in names:
		paths += glob.glob(os.path.join(h.saves_dir(), name + ".*"))
	return paths


def run(h, options):
	wanted = [c.strip().upper() for c in os.environ.get("STAMINA_CASES", DEFAULT_CASES).split(",") if c.strip()]
	h.install_saves({"tas_test_bar": "tasdev_bar_south"})
	for level in ("l05_bar", "l02_garbage"):
		h.hide_level_scripts(level)
	run_saves = (autosave_name(), "%s_quicksave" % user_name())
	os.makedirs(h.saves_dir(), exist_ok=True)
	aside = tempfile.mkdtemp(prefix="tas_stamina_aside_")
	moved = []
	for path in private_saves(h, run_saves):
		target = os.path.join(aside, os.path.basename(path))
		shutil.move(path, target)
		moved.append((target, path))
	checks = []
	try:
		for case, values, hard, checked in CASES:
			if case not in wanted:
				continue
			config = dict(BASE)
			config.update(values)
			events = DRAIN % (SPRINT, JUMP * JUMPS, JUMP * JUMPS)
			h.install_test("stamina_" + case, test_text(case, events, hard))
			h.write_config(config, "stamina_" + case)
			old_log = h.game_log_path()
			if old_log:
				h.remove_file(old_log)
			stamper = Stamper(h)
			stamper.thread.start()
			result = h.run_game(GAME_TIMEOUT_S)
			stamper.stop_flag = True
			stamper.thread.join(2)
			out = os.path.join(h.OUT_DIR, "stamina_%s.txt" % case)
			rows = []
			ordinal = 0
			stamp_by = dict((i, s[0]) for i, s in enumerate(stamper.stamps))
			for line in result.log_lines:
				line = line.strip()
				if line.startswith("[tas_test]"):
					t = stamp_by.get(ordinal)
					ordinal += 1
					m = ACTOR.match(line)
					if m:
						rows.append("%s t=%.3f tick=%s pos=%.2f,%.2f,%.2f power=%.6f gtime_ms=%d steps=%s" % (case,
							(t - stamper.started) if t else -1, m.group(1), fbits(m.group(2)), fbits(m.group(3)), fbits(m.group(4)),
							fbits(m.group(6)), int(m.group(7), 16), m.group(8)))
					else:
						rows.append("%s t=%.3f %s" % (case, (t - stamper.started) if t else -1, line))
				elif any(k in line for k in ("level change", "held clock", "Loading HOM", "lockstep", "[tas_replayer] running",
						"script finished", "restored", "stopped", "TIMEOUT", "ERROR", "map switch", "[tas] load:", "quickhardload", CONNECT)):
					rows.append("%s log %s" % (case, line))
			h.write_text(out, "\n".join(rows) + "\n")
			cond = os.path.join(h.logs_dir(), "tas_trace_stamina_%s.txt" % case.lower())
			if os.path.isfile(cond) and os.path.getmtime(cond) >= stamper.started:
				h.write_text(os.path.join(h.OUT_DIR, "stamina_%s_conditions.txt" % case), h.read_text(cond))
			problem = h.run_problem(result)
			checks.append((not problem, "stamina case %s runs complete: %s rows in %s%s" % (case, len(rows), out, ("; " + problem) if problem else "")))
			for _, ms in loads(result.log_lines):
				h.note("stamina %s: measured load %d ms (last frame before the load to the client's game time)" % (case, ms))
			if checked:
				checks += check_case(case, result.log_lines)
			for path in private_saves(h, run_saves):
				os.remove(path)
	finally:
		for path in private_saves(h, run_saves):
			os.remove(path)
		for target, path in moved:
			shutil.move(target, path)
		shutil.rmtree(aside, ignore_errors=True)
	return checks
