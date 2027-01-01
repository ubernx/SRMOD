"""liftprimer and liftbounce on the save elevarea (plan 2026-11-21-tas-elevator, Task 3; design 6, 7.1).

One game start, one trace per run (elev_common.run_scripts). X is the exit: liftexit();waitPH(20);.
	walk1, walk2  +crouch;+forward;waitPH(60);liftprimer(forward, back);liftbounce(back, 10, 0.02, 0.01); X
	land          +crouch;waitPH(30);jump;airborne();waitPH(50);liftprimer(forward, back);liftbounce(back, 6, 0.02, 0.01); X
	lead8..lead24 land with lead=<n>; a run that stalls at the window gate ends by its frame count
	still         liftprimer(forward, back);liftbounce(back, 6, 0.02, 0.01); X
	side          yaw(<a>);+crouch;+moveleft;waitPH(60);liftprimer(moveleft, moveright);liftbounce(moveright, 6, 0.02, 0.01); X
	wrong         +crouch;+forward;waitPH(60);liftprimer(forward, forward);waitPH(20);
	ground        +crouch;+forward;waitPH(60);liftprimer(forward, back);liftbounce(back, 10, 0, 0.1);waitPH(20);
	              the 8th lower bound lies below the floor: the bounce lands and logs "liftbounce: lift lost" once
	lead40        land with lead=40 and liftbounce(back, 6, 0.02, 0.01); the residual is 0 before a jump is allowed:
	              the window never opens, the primer logs "no lift window: the residual reached 0" once and the script
	              stops ("script stopped by liftprimer", ruling S-62); lead24 stalls the same way (its stop line is a NOTE)
	start1        +crouch;+forward;waitPH(60);liftprimer(forward, back, start=<g+H1>);waitPH(3);-back;velV(<=-0.05);+back;waitPH(20);-back;waitPH(40);
	start2        +crouch;+forward;waitPH(60);liftprimer(forward, back, start=<g+H2>);liftaccel(back, <g+2.6>, floor=<g+0.63>);-back;waitPH(3);
	starthi       +crouch;+forward;waitPH(60);liftprimer(forward, back, start=<g+1.5>);liftbounce(back, 6, 0.02, 0.01);waitPH(20);
	              start= (ruling S-61): H1 and H2 are press heights of task 11a's measurement (the body at about 1/2 and
	              3/4 of the rise of the walk-in jump, which rises to about g+0.888); starthi's start lies above the apex

The floor: only the line of walk1's crouch walk (from the save position 0.92 m along forward, (+0.70, -0.71) in
(x, z)) is proven to let the residual decay to the lift window; a residual that does not decay (a wall, a slope
edge, a sleeping body) never opens it. So every primer walks that line: land jumps straight up from the save
position (a crouch jump without keys is airborne 61 ticks) and the primer presses forward about 10 ticks before
the landing; side turns the camera to <a> = the save's yaw + 90 degrees, so that moveleft walks the same line.
A NOTE per run gives the release point and its distance from that segment (it should be within 0.15 m).

Every exit comes right after the bounce, at about g + 0.8, where a stand-up is free: under the solid above the
spot a stand-up is blocked from about g + 1.3 (g + 1.66 seen), and liftexit() then does not reset the speed.

ground, lead40 and the start runs are in no engaged list and not in the exit check (ground stops at its landing:
"script stopped by liftbounce").

Start checks: the first record with the opposite key after the primer's jump is the first one whose body height is at
or above the start (start1; in start2 liftaccel releases the key in that same tick, so there the tick is the one its
plan line names, whose y is that record's body height); start1's three held ticks keep vy (frozen, task 11a: a key pressed while the
body rises freezes the upward speed and moves the body down by vy*0.01 per tick) and its later hold after the apex is
a lift; start2's liftaccel reaches g+2.6 in its planned ticks (within 2) without a lost or off-the-law line; starthi
lands before its start: one "liftprimer: landed before the body passed start=" line, one "script stopped by
liftprimer" line, no "script finished". The window line ends with the ticks from
the key release to the open window ("after <n> ticks"); for walk1 that is its release-to-jump delay in the trace.

A run is engaged with at least 20 lift ticks of its opposite key on airborne records (tools/tas_lift_fit.lift_ticks).
Trace facts: the record of tick T shows the state before step T with the keys of tick T; Position() lags the body
by `lag` records (2, measured by elev_baseline), so the body height at record T is pos.y of record T + 2.
"""
import math
import os
import struct

try:
	from tools import tas_lift_fit
except ImportError:
	import tas_lift_fit

NAME = "elev_lift"
ORDER = 302

FORWARD, BACK, MOVELEFT, MOVERIGHT, JUMP = 1, 2, 4, 8, 128
MIN_LIFT_TICKS = 20
LEADS = (8, 12, 16, 20, 24)
BOUNCE_WALK = (10, 0.02, 0.01)
LAG = 2
A = tas_lift_fit.A
WINDOW = "[tas_replayer] lift window open"
ALONG = "[tas_replayer] liftprimer: the opposite key does not point against the residual"
REISSUE = "[tas_lift] uncrouch reissue"
STANDING = "[tas_replayer] liftexit: standing, vy="
BOUNCE_LOST = "[tas_replayer] liftbounce: lift lost"
RESIDUAL_ZERO = "[tas_replayer] liftprimer: no lift window: the residual reached 0"
NO_WINDOW = "[tas_replayer] liftprimer: no lift window"
FINISHED = "[tas_replayer] script finished"
STOPPED = "[tas_replayer] script stopped by "
LANDED = "[tas_replayer] liftprimer: landed before the body passed start="
REACHED = "[tas_replayer] liftaccel reached "
PLAN = "[tas_replayer] liftaccel plan "
LOST = "lift lost"
OFF_LAW = "is off the law"
# Task 11a step 1 (intermediate/tas_tests/zz_11a_rise_step1.log): press heights above g during the walk-in jump.
START_H1 = 0.4517
START_H2 = 0.6646
START_HI = 1.5
FROZEN = 1e-3
SCRIPT_GROUND = "+crouch;+forward;waitPH(60);liftprimer(forward, back);liftbounce(back, 10, 0, 0.1);waitPH(20);"
SCRIPT_LEAD40 = ("+crouch;waitPH(30);jump;airborne();waitPH(50);liftprimer(forward, back, lead=40);liftbounce(back, 6, 0.02, 0.01);"
	"liftexit();waitPH(20);")
LAND_AIR_WAIT = 50
PLACE_LIMIT = 0.15


def note(text):
	print("NOTE elev_lift: %s" % text, flush=True)


def f32(value):
	return struct.unpack("<f", struct.pack("<f", value))[0]


def side_yaw(start):
	"""The camera yaw in degrees (-180..180) that makes moveleft walk the save's forward line: the save's yaw + 90."""
	a = math.degrees(start["yaw"]) + 90.0
	return (a + 180.0) % 360.0 - 180.0


def scripts(c, start):
	x = c.exit_tail("back") + "waitPH(20);"
	walk = "+crouch;+forward;waitPH(60);liftprimer(forward, back);liftbounce(back, %d, %s, %s);" % BOUNCE_WALK + x

	def land(lead):
		primer = "liftprimer(forward, back%s)" % (", lead=%d" % lead if lead else "")
		return "+crouch;waitPH(30);jump;airborne();waitPH(%d);%s;liftbounce(back, 6, 0.02, 0.01);" % (LAND_AIR_WAIT, primer) + x

	runs = [("walk1", walk, 300), ("walk2", walk, 300), ("land", land(0), 300)]
	runs += [("lead%d" % n, land(n), 300) for n in LEADS]
	runs.append(("still", "liftprimer(forward, back);liftbounce(back, 6, 0.02, 0.01);" + x, 220))
	runs.append(("side", "yaw(%.3f);+crouch;+moveleft;waitPH(60);liftprimer(moveleft, moveright);liftbounce(moveright, 6, 0.02, 0.01);"
		% side_yaw(start) + c.exit_tail("moveright") + "waitPH(20);", 300))
	runs.append(("wrong", "+crouch;+forward;waitPH(60);liftprimer(forward, forward);waitPH(20);", 200))
	runs.append(("ground", SCRIPT_GROUND, 260))
	runs.append(("lead40", SCRIPT_LEAD40, 180))
	g = start["g"]
	walk_in = "+crouch;+forward;waitPH(60);"
	runs.append(("start1", walk_in + "liftprimer(forward, back, start=%.4f);waitPH(3);-back;velV(<=-0.05);+back;waitPH(20);-back;waitPH(40);"
		% (g + START_H1), 240))
	runs.append(("start2", walk_in + "liftprimer(forward, back, start=%.4f);liftaccel(back, %.4f, floor=%.4f);-back;waitPH(3);"
		% (g + START_H2, g + 2.6, g + 0.63), 240))
	runs.append(("starthi", walk_in + "liftprimer(forward, back, start=%.4f);liftbounce(back, 6, 0.02, 0.01);waitPH(20);" % (g + START_HI), 200))
	return runs


def bit_edges(records, bit, on, start=1):
	"""Indices i >= start where mstate_wishful gains (on) or loses the bit against record i-1."""
	out = []
	for i in range(max(start, 1), len(records)):
		have, had = records[i]["mstate_wishful"] & bit, records[i - 1]["mstate_wishful"] & bit
		if (on and have and not had) or (not on and had and not have):
			out.append(i)
	return out


def air_lift_ticks(records, key):
	"""The lift ticks of the key on airborne records (a stray lift tick on the ground after a landing is left out)."""
	return [i for i in tas_lift_fit.lift_ticks(records, key) if records[i]["airborne"]] if records else []


def engaged(records, key):
	return bool(records) and len(air_lift_ticks(records, key)) >= MIN_LIFT_TICKS


def segment_distance(p, a, b):
	"""The distance in (x, z) from p to the segment a-b."""
	ax, az = a
	dx, dz = b[0] - ax, b[1] - az
	length2 = dx * dx + dz * dz
	t = ((p[0] - ax) * dx + (p[1] - az) * dz) / length2 if length2 > 0 else 0.0
	t = min(1.0, max(0.0, t))
	return math.hypot(p[0] - (ax + t * dx), p[1] - (az + t * dz))


def release_point(records, bit, start=1):
	"""(index, (x, z)) of the first sample from start that loses the bit (pos of that record), or (None, None)."""
	edges = bit_edges(records, bit, False, start) if records else []
	if not edges:
		return None, None
	r = records[edges[0]]
	return edges[0], (r["pos.x"], r["pos.z"])


def standing_vy(line):
	try:
		return float(line.split(STANDING, 1)[1].split()[0].rstrip(","))
	except (IndexError, ValueError):
		return None


def jumps(records):
	return bit_edges(records, JUMP, True) if records else []


def walk_delay(records):
	"""(release, jump): the sample that loses the forward bit, the first jump sample after it; None when missing."""
	releases = bit_edges(records, FORWARD, False) if records else []
	if not releases:
		return None, None
	after = [j for j in jumps(records) if j > releases[0]]
	return releases[0], after[0] if after else None


def landing_delay(records):
	"""(landing, release, jump) of a land run: the first ground sample after the script's jump, the forward
	release after it, the primer's jump after that; None when missing."""
	js = jumps(records)
	if not js:
		return None, None, None
	landing = next((i for i in range(js[0] + 1, len(records)) if records[i - 1]["airborne"] and not records[i]["airborne"]), None)
	if landing is None:
		return None, None, None
	release = next((i for i in bit_edges(records, FORWARD, False) if i >= landing), None)
	jump = next((j for j in js if j > landing), None)
	return landing, release, jump


def bounce_check(records, lag, count, up, down):
	"""(ok, released, speed, reason) of liftbounce(back, count, up, down) in a walk trace."""
	if not records:
		return False, None, None, "no trace"
	presses = bit_edges(records, BACK, True)
	if not presses:
		return False, None, None, "no back press"
	t0 = presses[0]
	if t0 + lag >= len(records):
		return False, None, None, "trace too short"

	def body(i):
		return records[i + lag]["pos.y"] if i + lag < len(records) else None

	base = body(t0)
	switches, wrong, cursor = [], [], t0
	for k in range(1, count + 1):
		for rise, bound in ((True, f32(f32(float(k)) * f32(up))), (False, f32(f32(float(k)) * f32(down)))):
			want = None
			for i in range(cursor + 1, len(records) - lag):
				y = body(i)
				if (rise and y >= base + bound) or (not rise and y <= base - bound):
					want = i
					break
			edges = bit_edges(records, BACK, not rise, cursor + 1)
			got = edges[0] if edges else None
			switches.append((k, rise, want, got))
			if want is None or got != want:
				wrong.append("k=%d %s want %s got %s" % (k, "release" if rise else "press", want, got))
			if got is None:
				return False, None, None, "; ".join(wrong)
			cursor = got
	last = cursor
	released = sum(1 for i in range(t0, last) if not records[i]["mstate_wishful"] & BACK)
	gain = records[t0]["vel.y"] - records[last]["vel.y"]
	speed = -records[last]["vel.y"]
	per_tick = gain / released if released else 0.0
	ok = not wrong and len(switches) == 2 * count and released > 0 and abs(per_tick - A) <= 1e-3
	note("walk1 bounce base=%.6f lag=%d first press=%d last press=%d released=%d gain=%.6f per tick=%.6f (total off by %.2e)" % (
		base, lag, t0, last, released, gain, per_tick, gain - A * released))
	return ok, released, speed, "; ".join(wrong) if wrong else "per tick %.6f" % per_tick


def body(records, i):
	return records[i + LAG]["pos.y"] if i + LAG < len(records) else None


def start_press(records, height):
	"""(press, first, same) of a start run: the first record with the back key after the primer's jump, the first
	record after the jump whose body height is at or above height, and whether they are the same record."""
	js = jumps(records) if records else []
	if not js:
		return None, None, False
	press = next((i for i in bit_edges(records, BACK, True) if i > js[0]), None)
	first = next((i for i in range(js[0] + 1, len(records) - LAG) if body(records, i) >= height), None)
	return press, first, press is not None and press == first


def start_checks(records, logs, g):
	"""The checks of start1, start2 and starthi (rulings S-61, S-62)."""
	checks = []

	def with_text(label, text):
		return [x for x in logs.get(label, []) if text in x]

	# start1: the back bit shows on the first record past the height. start2: liftaccel decides in the tick the primer
	# presses (design 7.2: it releases while the body rises), so its record shows no back bit; there the tick is the
	# one liftaccel plans in, whose plan line gives the body height y of that record.
	parts, ok = [], True
	r = records.get("start1")
	press, first, same = start_press(r, g + START_H1)
	js = jumps(r) if r else []
	ok = ok and same
	parts.append("start1 %s" % (press - js[0] if same else "press %s first %s" % (press, first)))
	if r and press is not None:
		note("start1 jump=%s press=%s first=%s body before g%+.4f at g%+.4f vy=%.5f" % (js, press, first, body(r, press - 1) - g,
			body(r, press) - g, r[press]["vel.y"]))
	r = records.get("start2")
	_, first, _ = start_press(r, g + START_H2)
	js = jumps(r) if r else []
	plans = with_text("start2", PLAN)
	try:
		plan_y = float(plans[0].split(" y=", 1)[1].split()[0]) if len(plans) == 1 else None
	except (IndexError, ValueError):
		plan_y = None
	same = (first is not None and plan_y is not None and abs(body(r, first) - plan_y) <= 5e-5 and body(r, first - 1) < g + START_H2)
	ok = ok and same
	parts.append("start2 %s" % (first - js[0] if same else "first %s plan y %s" % (first, plan_y)))
	if r and first is not None:
		note("start2 jump=%s first=%s body before g%+.4f at g%+.4f, plan y g%s, back bit on that record %d" % (js, first,
			body(r, first - 1) - g, body(r, first) - g, "%+.4f" % (plan_y - g) if plan_y is not None else " none",
			r[first]["mstate_wishful"] & BACK))
	checks.append((ok, "elev_lift: start= holds the opposite key on the first tick past the height (%s)" % ", ".join(parts)))

	r = records.get("start1")
	press, _, _ = start_press(r, g + START_H1)
	why, ok = "no press", False
	if r and press is not None and press + 3 + LAG < len(r):
		dvs = [r[i + 1]["vel.y"] - r[i]["vel.y"] for i in range(press, press + 3)]
		dys = [body(r, i + 1) - body(r, i) for i in range(press, press + 3)]
		for k in range(3):
			note("start1 held %d vy=%.5f dvy=%.6f dy=%.5f -vy*0.01=%.5f" % (k, r[press + k]["vel.y"], dvs[k], dys[k], -r[press + k]["vel.y"] * 0.01))
		frozen = all(abs(d) <= FROZEN for d in dvs)
		later = [i for i in bit_edges(r, BACK, True) if i > press + 3]
		lifted = len([i for i in tas_lift_fit.lift_ticks(r, BACK) if later[0] <= i < later[0] + 20]) if later else 0
		ok = frozen and lifted >= 15
		why = "frozen %s, later hold %d lift ticks of 20" % (frozen, lifted)
	text = "elev_lift: start1 on its held ticks: frozen"
	checks.append((ok, text if ok else "%s [%s]" % (text, why)))

	reached = with_text("start2", REACHED)
	plans = with_text("start2", PLAN)
	bad = with_text("start2", LOST) + with_text("start2", OFF_LAW)
	n = m = None
	try:
		n = int(reached[0].split(" after ", 1)[1].split()[0]) if len(reached) == 1 else None
		m = int(plans[0].rsplit(" ticks=", 1)[1].split()[0]) if len(plans) == 1 else None
	except (IndexError, ValueError):
		pass
	note("start2 lines %s" % [x.strip() for x in plans + reached + bad])
	ok = n is not None and m is not None and not bad and abs(n - m) <= 2
	text = "elev_lift: liftaccel after start= reaches g+2.6 (%s ticks, plan %s)" % (n, m)
	checks.append((ok, text if ok else "%s [reached %d, plan %d, lost or off the law %d]" % (text, len(reached), len(plans), len(bad))))

	landed = with_text("starthi", LANDED)
	stopped = with_text("starthi", STOPPED + "liftprimer")
	finished = with_text("starthi", FINISHED)
	note("starthi lines %s" % [x.strip() for x in landed + stopped + finished])
	ok = len(landed) == 1 and len(stopped) == 1 and not finished
	text = "elev_lift: a start above the apex stops the script"
	checks.append((ok, text if ok else "%s [landed %d, stopped %d, finished %d]" % (text, len(landed), len(stopped), len(finished))))
	return checks


def run(h, options):
	c = h.scenario_helper("elev_common")
	c.install(h)
	start = c.start_state(h)
	g = start["g"]
	runs = scripts(c, start)
	frames = dict((label, count) for label, _, count in runs)
	result, traces, logs = c.run_scripts(h, NAME, [(label, events) for label, events, _ in runs], frames, start=start)
	records = {}
	for label, _, _ in runs:
		if os.path.isfile(traces[label]):
			records[label] = tas_lift_fit.load(traces[label])
	for label, _, _ in runs:
		r = records.get(label)
		if not r:
			note("%s no trace" % label)
			continue
		key = MOVERIGHT if label == "side" else FORWARD if label == "wrong" else BACK
		note("%s records=%d lift ticks=%d jumps=%s max height g%+.4f window lines=%d along lines=%d" % (label, len(r),
			len(tas_lift_fit.lift_ticks(r, key)), jumps(r), max(x["pos.y"] for x in r) - g,
			len([x for x in logs.get(label, []) if WINDOW in x]), len([x for x in logs.get(label, []) if ALONG in x])))
	checks = []

	walk = records.get("walk1")
	release, jump = walk_delay(walk)
	ok = engaged(walk, BACK) and release is not None and jump is not None
	n = jump - release if ok else None
	checks.append((ok, "elev_lift: liftprimer engages the lift from a walk (jump %s ticks after the release)" % n))

	landing, release, jump = landing_delay(records.get("land"))
	ok = engaged(records.get("land"), BACK) and jump is not None
	note("land: landing=%s release=%s jump=%s lockout (landing to release)=%s window delay W (release to jump)=%s" % (landing, release,
		jump, release - landing if release is not None and landing is not None else None,
		jump - release if jump is not None and release is not None else None))
	checks.append((ok, "elev_lift: liftprimer engages the lift from a landing (jump %s ticks after the landing)" % (
		jump - landing if ok and landing is not None else None)))

	parts = []
	for lead in LEADS:
		r = records.get("lead%d" % lead)
		landing, release, jump = landing_delay(r)
		if engaged(r, BACK) and jump is not None and landing is not None:
			parts.append(str(jump - landing))
		elif jump is not None and landing is not None:
			parts.append("%d (no lift)" % (jump - landing))
		else:
			parts.append("stalled")
		note("lead%d: landing=%s release=%s jump=%s engaged=%s" % (lead, landing, release, jump, engaged(r, BACK)))
	print("NOTE elev_lift: lead 8/12/16/20/24: jump %s ticks after the landing or stalled, each" % "/".join(parts), flush=True)

	still = records.get("still")
	print("NOTE elev_lift: primer from a standstill: %s" % ("engaged" if engaged(still, BACK) else "not engaged"), flush=True)
	if still:
		release, jump = walk_delay(still)
		note("still: release=%s jump=%s" % (release, jump))

	checks.append((engaged(records.get("side"), MOVERIGHT), "elev_lift: liftprimer(moveleft, moveright) engages the lift"))

	# The place: the primer's release of land, every lead<n> and side on the proven line from the save position
	# to walk1's rest point (its position on its primer's jump sample; the calibrated spot without walk1).
	save = (start["pos"][0], start["pos"][2])
	rest = tuple(start["spot"])
	if walk:
		_, walk_jump = walk_delay(walk)
		if walk_jump is not None:
			rest = (walk[walk_jump]["pos.x"], walk[walk_jump]["pos.z"])
	note("place: segment from the save (%.3f, %.3f) to walk1's rest (%.3f, %.3f), limit %.2f m" % (save + rest + (PLACE_LIMIT,)))
	for label in ["land"] + ["lead%d" % n for n in LEADS] + ["side"]:
		r = records.get(label)
		if label == "side":
			i, p = release_point(r, MOVELEFT)
		else:
			landing, _, _ = landing_delay(r)
			i, p = release_point(r, FORWARD, landing) if landing is not None else (None, None)
		if p is None:
			note("place %s: no release sample" % label)
			continue
		d = segment_distance(p, save, rest)
		note("place %s: release sample %d at (%.3f, %.3f), %.3f m from the segment (%s), %.3f m from the save" % (label, i, p[0], p[1], d,
			"on it" if d <= PLACE_LIMIT else "off it", math.hypot(p[0] - save[0], p[1] - save[1])))

	wrong = records.get("wrong")
	wrong_log = logs.get("wrong", [])
	window_along = [x for x in wrong_log if WINDOW in x and "opposite=along" in x]
	along = [x for x in wrong_log if ALONG in x]
	airborne_lift = air_lift_ticks(wrong, FORWARD) if wrong else None
	ok = bool(wrong) and len(window_along) == 1 and len(along) == 1 and airborne_lift == [] and bool(jumps(wrong))
	text = "elev_lift: a wrong pair is reported (opposite=along, no lift)"
	checks.append((ok, text if ok else "%s [window along %d, along %d, lift ticks in the air %s]" % (text, len(window_along),
		len(along), airborne_lift)))

	bad = []
	for label in ("walk1", "still"):
		log = logs.get(label, [])
		windows = [x for x in log if WINDOW in x]
		against = [x for x in windows if "opposite=against" in x]
		along = [x for x in log if ALONG in x]
		if len(windows) != 1 or len(against) != 1 or along:
			bad.append("%s window %d against %d along %d" % (label, len(windows), len(against), len(along)))
	text = "elev_lift: a right pair is reported (opposite=against, no warning: walk1, still)"
	checks.append((not bad, text if not bad else "%s [%s]" % (text, "; ".join(bad))))

	exits = ["walk1", "walk2", "still"]
	exits += [label for label in ["land"] + ["lead%d" % n for n in LEADS] if engaged(records.get(label), BACK)]
	if engaged(records.get("side"), MOVERIGHT):
		exits.append("side")
	bad = []
	for label in exits:
		log = logs.get(label, [])
		reissue = [x for x in log if REISSUE in x]
		standing = [x for x in log if STANDING in x]
		vy = standing_vy(standing[0]) if len(standing) == 1 else None
		note("%s exit lines: reissue %s standing %s" % (label, [x.strip() for x in reissue], [x.strip() for x in standing]))
		if len(reissue) != 1 or not reissue[0].rstrip().endswith("stood=1") or vy is None or abs(vy) > 0.01:
			bad.append("%s reissue %d (%s) standing %d vy %s" % (label, len(reissue), ", ".join(x.rstrip()[-7:] for x in reissue),
				len(standing), vy))
	text = "elev_lift: every liftexit() stands at once (one reissue with stood=1, |vy| <= 0.01: %s)" % ", ".join(exits)
	checks.append((not bad, text if not bad else "%s [%s]" % (text, "; ".join(bad))))

	# The lag measured by elev_baseline (Task 1): tas_lift_fit.position_lag fits the explicit lift's long holds and
	# gives no usable value on the bounce's short ones; it is printed for information only.
	note("walk1 tas_lift_fit position_lag=%s key_delay=%s; bounce check uses lag %d" % (
		tas_lift_fit.position_lag(walk, BACK) if walk else None, tas_lift_fit.key_delay(walk, BACK) if walk else None, LAG))
	ok, released, speed, why = bounce_check(walk, LAG, *BOUNCE_WALK)
	text = "elev_lift: liftbounce switches on the first sample past each bound (%s released ticks, speed %s)" % (
		released, "%.4f" % speed if speed is not None else None)
	checks.append((ok, text if ok else "%s [%s]" % (text, why)))

	ok, line = h.identical_traces(traces["walk1"], traces["walk2"])
	text = "elev_lift: two runs are identical"
	checks.append((ok, text if ok else "%s: %s (%s, %s)" % (text, line, traces["walk1"], traces["walk2"])))

	bad = []
	for label, _, _ in runs:
		r = records.get(label)
		if not r:
			bad.append("%s no trace" % label)
			continue
		own = 1 if label == "land" or label.startswith("lead") else 0
		reached = len(jumps(r)) - own
		lines = len([x for x in logs.get(label, []) if WINDOW in x])
		ran = any("running 'tas_test_elev_%s.ltx'" % label in x for x in logs.get(label, []))
		if reached not in (0, 1) or lines != reached or not ran:
			bad.append("%s reached %d lines %d logged %s" % (label, reached, lines, ran))
	text = 'elev_lift: one "lift window open" line per run that reaches the window'
	checks.append((not bad, text if not bad else "%s [%s]" % (text, "; ".join(bad))))

	def with_text(label, text):
		return [x for x in logs.get(label, []) if text in x]

	def ticks_in(line, marker):
		try:
			return int(line.split(marker, 1)[1].split()[0])
		except (IndexError, ValueError):
			return None

	ground_lost = with_text("ground", BOUNCE_LOST)
	ground_stop = with_text("ground", STOPPED + "liftbounce")
	quiet = ["walk1", "walk2", "still", "land"] + ["lead%d" % n for n in LEADS if engaged(records.get("lead%d" % n), BACK)]
	if engaged(records.get("side"), MOVERIGHT):
		quiet.append("side")
	noisy = ["%s %d" % (label, len(with_text(label, BOUNCE_LOST))) for label in quiet if with_text(label, BOUNCE_LOST)]
	note("ground bounce lines %s, script finished %d" % ([x.strip() for x in ground_lost], len(with_text("ground", FINISHED))))
	ok = len(ground_lost) == 1 and len(ground_stop) == 1 and not with_text("ground", FINISHED) and not noisy
	text = 'elev_lift: a bounce that lands is reported (one "liftbounce: lift lost" line in ground, none in the engaged runs)'
	checks.append((ok, text if ok else "%s [ground %d, stopped %d, finished %d, others %s]" % (text, len(ground_lost), len(ground_stop),
		len(with_text("ground", FINISHED)), ", ".join(noisy) or "none")))

	zero = with_text("lead40", RESIDUAL_ZERO)
	n_zero = ticks_in(zero[0], "the residual reached 0") if len(zero) == 1 else None
	note("lead40 stall lines %s" % [x.strip() for x in with_text("lead40", NO_WINDOW)])
	note("lead24 stall lines %s, stop lines %s" % ([x.strip() for x in with_text("lead24", NO_WINDOW)],
		[x.strip() for x in with_text("lead24", STOPPED)]))
	lead40_stop = with_text("lead40", STOPPED + "liftprimer")
	ok = (len(zero) == 1 and n_zero is not None and not with_text("lead40", WINDOW) and not with_text("lead40", BOUNCE_LOST)
		and len(lead40_stop) == 1)
	text = "elev_lift: a dead residual is reported (lead40: residual 0 after %s ticks, no window line)" % n_zero
	checks.append((ok, text if ok else "%s [residual lines %d, window lines %d, bounce lines %d, stop lines %d]" % (text, len(zero),
		len(with_text("lead40", WINDOW)), len(with_text("lead40", BOUNCE_LOST)), len(lead40_stop))))

	checks += start_checks(records, logs, g)

	for label, _, _ in runs:
		for line in with_text(label, WINDOW):
			note("%s window delay %s ticks" % (label, ticks_in(line, " after ")))
	walk_windows = with_text("walk1", WINDOW)
	n_window = ticks_in(walk_windows[0], " after ") if len(walk_windows) == 1 else None
	release, jump = walk_delay(walk)
	m_trace = jump - release if release is not None and jump is not None else None
	ok = n_window is not None and n_window == m_trace
	checks.append((ok, "elev_lift: the window line gives the delay (walk1 after %s ticks, the trace %s)" % (n_window, m_trace)))

	problems = []
	problem = h.run_problem(result)
	if problem:
		problems.append(problem)
	missing = [label for label, _, _ in runs if h.trace_records(traces[label]) is None]
	if missing:
		problems.append("no closed trace for %s" % ", ".join(missing))
	text = "elev_lift: run finished, %d traces closed" % len(runs)
	checks.append((not problems, text if not problems else "%s: %s" % (text, "; ".join(problems))))
	return checks
