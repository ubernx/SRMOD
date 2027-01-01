"""The lift token optimizations on the save elevarea (plan 2026-12-04-tas-elevator-optimizations;
the design).

One game start, one trace per run, each from a load of the save (the run method of elev_common). Every run waits
for its script to end (@wait_script). Heights are world Y written with %.4f; <g+h> means g + h.
W = +crouch;+forward;waitPH(60);liftprimer(forward, back);  (the walk-in primer of elev_accel)
Ws(h) = +crouch;+forward;waitPH(60);liftprimer(forward, back, start=<g+h>);  E = -back;waitPH(3);

Stages (TAS_ELEV_OPT_STAGES, a comma-separated list; default: every stage):
	lazy          (Task 5, design 8) two runs:
	              opt_lazy       W liftaccel(back, lazyheight=<g+2.6>, floor=<g+0.63>);waitPH(5);
	                             liftaccel(back, <g+2.6>, floor=<g+0.63>);liftexit();-back;
	              opt_lazy_twin  W liftaccel(back, <g+2.6>, floor=<g+0.63>);liftexit();-back;
	              Checks: the lazy plan line ends " lazy build=<b>"; one "liftaccel built ... after <n> ticks" line
	              with n = max(1, min(b, ticks)) (the wait resolves at the first tick start from T+1 that is no longer
	              building or at or above the height; here n = b); the two traces are identical (positions, speeds,
	              keys, view) up to and including the record of the resolve tick T+n.
	lazy_noplan   opt_lazy_noplan  W liftaccel(back, lazyheight=<g+2.6>, cap=0);waitPH(5);E
	              No plan (releases=0): it resolves at T+1 or at the first tick start with s >= 0, below the height.
	lazy_ceiling  opt_lazy_ceiling  Ws(0.3) liftaccel(back, lazyheight=<g+2.6>, floor=<g+0.3>, ceiling=<g+0.5>);E
	              It resolves when the ceiling's build ends (n as in lazy, from the ceiling plan line), below the height,
	              and the body never passes the ceiling (+0.001) from T to the resolve tick.
	Every stage: no lost, off-the-law or stop line in its lazy runs; the game run finished and every trace closed.

	liftprimerfast (Task 6, design 10). L = +crouch;waitPH(30);jump;airborne();waitPH(50); (elev_lift's landing form)
	X = liftexit();waitPH(20);. F(line) is one "liftprimerfast release vh=<v> lockout=<n> predicted window=<w>" line.
	walk          fast_walk       +crouch;+forward;waitPH(60);liftprimerfast(forward, back);liftbounce(back, 10, 0.02, 0.01);X
	              fast_walk_twin  the same with liftprimer(forward, back)
	              Checks: F; the release, the jump and the engage (the first record after the jump with back) on the
	              twin's records; both engaged.
	land          fast_land        L liftprimerfast(forward, back);liftbounce(back, 6, 0.02, 0.01);X
	              fast_land_lead16 L liftprimer(forward, back, lead=16);liftbounce(back, 6, 0.02, 0.01);X
	              Checks: F; both jump on the same record, FIRST_JUMP ticks after the landing (manual 7.11); engaged.
	brake         fast_brake  yaw(<save yaw + 180>);L +forward;ground();-forward;liftprimerfast(back, forward);
	                          liftbounce(forward, 6, 0.02, 0.01);X  (back walks the proven line of elev_lift)
	              Checks: F; the window line says opposite=against; the jump FIRST_JUMP ticks after the landing; engaged
	              (forward).
	brakeheld     fast_brakeheld  as fast_brake without -forward: forward is still held when liftprimerfast(back, forward)
	              starts, and the token releases its <opposite> in its own tick (polish P1, the user's "arrive holding
	              forward, brake with back"). Checks: F; forward leaves mstate_wishful on the record back enters it; the
	              jump FIRST_JUMP ticks after the landing; engaged (forward); the trace equals fast_brake's (the -forward
	              there runs in the same tick).
	air           fast_air    waitPH(30);jump;airborne();waitPH(40);liftprimerfast(forward, back);liftbounce(back, 6, 0.02, 0.01);X
	              Checks: F; the primer's crouch is pressed on an airborne record before the landing; the jump
	              FIRST_JUMP ticks after the landing; engaged.
	The fast stages: no lost, off-the-law or stop line.

Trace conventions of elev_accel and elev_ceiling: the record of tick i shows the state before step i with the keys
of tick i; the body height at record i is pos.y of record i + 2. T of a walk-in primer is the first record after the
jump with vel.y <= -0.05; T of a start= primer the first record after the jump whose body is at or above start.
"""
import math
import os
import re

try:
	from tools import tas_lift_fit
except ImportError:
	import tas_lift_fit

NAME = "elev_opt"
ORDER = 307

JUMP = 128
LAG = 2
SLACK = 0.001
TIMEOUT = 40
W = "+crouch;+forward;waitPH(60);liftprimer(forward, back);"
E = "-back;waitPH(3);"
PLAN = re.compile(r"\[tas_replayer\] liftaccel plan y=(\S+) s=(\S+) target=(\S+) final=(\S+) floor=(\S+) cap=(\S+) releases=(-?\d+)"
	r" ticks=(-?\d+)(?: ceiling=(\S+))?(?: lazy build=(-?\d+))?\s*$")
BUILT = re.compile(r"\[tas_replayer\] liftaccel built y=(\S+) s=(\S+) after (\d+) ticks")
REACHED = re.compile(r"\[tas_replayer\] liftaccel reached y=(\S+) s=(\S+) after (\d+) ticks")
PROBLEMS = ("lift lost", "is off the law", "[tas_replayer] script stopped by ")
COMPARED = ("pos.x", "pos.y", "pos.z", "vel.x", "vel.y", "vel.z", "yaw", "pitch", "mstate", "mstate_wishful", "airborne")

FORWARD, BACK, CROUCH = 1, 2, 16
MIN_LIFT_TICKS = 20
FIRST_JUMP = 29		# manual 7.11: from a landing on elevarea the first jump is allowed 29 ticks after it
L = "+crouch;waitPH(30);jump;airborne();waitPH(50);"
X = "liftexit();waitPH(20);"
FAST = re.compile(r"\[tas_replayer\] liftprimerfast release vh=(\S+) lockout=(-?\d+) predicted window=(-?\d+)\s*$")
WINDOW = "[tas_replayer] lift window open"

STAGE_ORDER = ("lazy", "lazy_noplan", "lazy_ceiling", "walk", "land", "brake", "brakeheld", "air")


def note(text):
	print("NOTE elev_opt: %s" % text, flush=True)


def selected_stages():
	text = os.environ.get("TAS_ELEV_OPT_STAGES", "").strip()
	if not text:
		return list(STAGE_ORDER)
	names = [name.strip() for name in text.split(",") if name.strip()]
	unknown = [name for name in names if name not in STAGE_ORDER]
	if unknown:
		raise ValueError("TAS_ELEV_OPT_STAGES: no stage %s (stages: %s)" % (", ".join(unknown), ", ".join(STAGE_ORDER)))
	return names


def scripts(start, stages):
	"""[(label, events)] of the selected stages."""
	g = start["g"]

	def y(offset):
		return "%.4f" % (g + offset)

	runs = []
	if "lazy" in stages:
		runs.append(("opt_lazy", W + "liftaccel(back, lazyheight=%s, floor=%s);waitPH(5);liftaccel(back, %s, floor=%s);liftexit();-back;"
			% (y(2.6), y(0.63), y(2.6), y(0.63))))
		runs.append(("opt_lazy_twin", W + "liftaccel(back, %s, floor=%s);liftexit();-back;" % (y(2.6), y(0.63))))
	if "lazy_noplan" in stages:
		runs.append(("opt_lazy_noplan", W + "liftaccel(back, lazyheight=%s, cap=0);waitPH(5);" % y(2.6) + E))
	if "lazy_ceiling" in stages:
		runs.append(("opt_lazy_ceiling", "+crouch;+forward;waitPH(60);liftprimer(forward, back, start=%s);" % y(0.3)
			+ "liftaccel(back, lazyheight=%s, floor=%s, ceiling=%s);" % (y(2.6), y(0.3), y(0.5)) + E))
	walk = "+crouch;+forward;waitPH(60);%s;liftbounce(back, 10, 0.02, 0.01);" + X
	bounce = "liftbounce(back, 6, 0.02, 0.01);" + X
	if "walk" in stages:
		runs.append(("fast_walk", walk % "liftprimerfast(forward, back)"))
		runs.append(("fast_walk_twin", walk % "liftprimer(forward, back)"))
	if "land" in stages:
		runs.append(("fast_land", L + "liftprimerfast(forward, back);" + bounce))
		runs.append(("fast_land_lead16", L + "liftprimer(forward, back, lead=16);" + bounce))
	if "brake" in stages:
		runs.append(("fast_brake", "yaw(%.3f);" % back_yaw(start) + L + "+forward;ground();-forward;liftprimerfast(back, forward);"
			+ "liftbounce(forward, 6, 0.02, 0.01);" + X))
	if "brakeheld" in stages:
		runs.append(("fast_brakeheld", "yaw(%.3f);" % back_yaw(start) + L + "+forward;ground();liftprimerfast(back, forward);"
			+ "liftbounce(forward, 6, 0.02, 0.01);" + X))
		if "brake" not in stages:
			runs.append(("fast_brake", "yaw(%.3f);" % back_yaw(start) + L + "+forward;ground();-forward;liftprimerfast(back, forward);"
				+ "liftbounce(forward, 6, 0.02, 0.01);" + X))
	if "air" in stages:
		runs.append(("fast_air", "waitPH(30);jump;airborne();waitPH(40);liftprimerfast(forward, back);" + bounce))
	return runs


def back_yaw(start):
	"""The camera yaw in degrees (-180..180) that makes back walk the save's forward line: the save's yaw + 180."""
	a = math.degrees(start["yaw"]) + 180.0
	return (a + 180.0) % 360.0 - 180.0


def edges(records, bit, on, start=1):
	"""Indices i >= start where mstate_wishful gains (on) or loses the bit against record i-1."""
	out = []
	for i in range(max(start, 1), len(records or [])):
		have, had = records[i]["mstate_wishful"] & bit, records[i - 1]["mstate_wishful"] & bit
		if (on and have and not had) or (not on and had and not have):
			out.append(i)
	return out


def engaged(records, key):
	"""At least MIN_LIFT_TICKS lift ticks of the key on airborne records (elev_lift)."""
	return bool(records) and len([i for i in tas_lift_fit.lift_ticks(records, key) if records[i]["airborne"]]) >= MIN_LIFT_TICKS


def walk_ticks(records, key, opposite):
	"""(release, jump, engage) of a walk-in primer: the first loss of the key, the first jump after it, the first
	record after the jump that gains the opposite key; None when missing."""
	release = next(iter(edges(records, key, False)), None)
	if release is None:
		return None, None, None
	jump = next((j for j in edges(records, JUMP, True) if j > release), None)
	engage = next((i for i in edges(records, opposite, True) if i > jump), None) if jump is not None else None
	return release, jump, engage


def landing_ticks(records):
	"""(landing, jump) of a landing primer: the first ground record after the script's jump, the first jump after it."""
	js = edges(records, JUMP, True)
	if not js:
		return None, None
	landing = next((i for i in range(js[0] + 1, len(records)) if records[i - 1]["airborne"] and not records[i]["airborne"]), None)
	jump = next((j for j in js if landing is not None and j > landing), None)
	return landing, jump


def parse_fast(log):
	return [{"vh": float(m.group(1)), "lockout": int(m.group(2)), "window": int(m.group(3))} for m in (FAST.search(x) for x in log) if m]


def fast_line(label, log, bad):
	"""The one fast release line of a run (a failure text into bad when it is not exactly one)."""
	lines = parse_fast(log)
	if len(lines) != 1:
		bad.append("%s: %d liftprimerfast release lines" % (label, len(lines)))
	return lines[0] if len(lines) == 1 else None


def body(records, i):
	return records[i + LAG]["pos.y"] if records and 0 <= i and i + LAG < len(records) else None


def jump_record(records):
	if not records:
		return None
	return next((i for i in range(1, len(records)) if records[i]["mstate_wishful"] & JUMP and not records[i - 1]["mstate_wishful"] & JUMP), None)


def token_tick(records):
	"""T of a walk-in primer: the first record after the jump with vel.y <= -0.05, or None."""
	jump = jump_record(records)
	if jump is None:
		return None
	return next((i for i in range(jump + 1, len(records)) if records[i]["vel.y"] <= -0.05), None)


def start_tick(records, height):
	"""T of a start= primer: the first record after the jump whose body is at or above height, or None."""
	jump = jump_record(records)
	if jump is None:
		return None
	return next((i for i in range(jump + 1, len(records) - LAG) if body(records, i) >= height), None)


def first_difference(a, b):
	"""The first record index at which the compared fields of a and b differ; None when they agree over the shorter."""
	for i in range(min(len(a), len(b))):
		if any(a[i][field] != b[i][field] for field in COMPARED):
			return i
	return None


def parse_plans(log):
	out = []
	for m in (PLAN.search(x) for x in log):
		if m:
			out.append({"y": float(m.group(1)), "s": float(m.group(2)), "target": float(m.group(3)), "releases": int(m.group(7)),
				"ticks": int(m.group(8)), "ceiling": float(m.group(9)) if m.group(9) is not None else None,
				"build": int(m.group(10)) if m.group(10) is not None else None})
	return out


def parse_built(log):
	return [{"y": float(m.group(1)), "s": float(m.group(2)), "after": int(m.group(3))} for m in (BUILT.search(x) for x in log) if m]


def parse_reached(log):
	return [{"y": float(m.group(1)), "s": float(m.group(2)), "after": int(m.group(3))} for m in (REACHED.search(x) for x in log) if m]


def problems(log):
	return [x.strip() for x in log if any(text in x for text in PROBLEMS)]


def expected_resolve(plan):
	"""The predicted resolve tick of a lazy plan: the first tick start from T+1 that is not building or at the height."""
	known = [n for n in (plan["build"], plan["ticks"]) if n is not None and n >= 0]
	return max(1, min(known)) if known else None


def lazy_resolve(label, log, target, ceiling=None, single=True):
	"""(problem texts, plan, built) of a lazy run: one lazy plan line (with the ceiling when given), one built line whose
	tick is the plan's predicted resolve tick, below the height, no problem line, and no reached line when single."""
	plans, built, reached = parse_plans(log), parse_built(log), parse_reached(log)
	lazy = [p for p in plans if p["build"] is not None]
	bad = []
	if not lazy:
		bad.append("%s: no plan line with \" lazy build=\" (plans %d)" % (label, len(plans)))
	if len(built) != 1:
		bad.append("%s: %d built lines" % (label, len(built)))
	plan = lazy[0] if lazy else None
	one = built[0] if len(built) == 1 else None
	if plan and one:
		want = expected_resolve(plan)
		if one["after"] != want:
			bad.append("%s: built after %d ticks, the plan predicts %s (build=%d ticks=%d)" % (label, one["after"], want, plan["build"], plan["ticks"]))
		if not one["y"] < target:
			bad.append("%s: built at y=%.4f, not below the height %.4f" % (label, one["y"], target))
	if plan and ceiling is not None and (plan["ceiling"] is None or abs(plan["ceiling"] - ceiling) > 1e-4):
		bad.append("%s: the lazy plan line has ceiling %s, wanted %.4f" % (label, plan["ceiling"], ceiling))
	if single and reached:
		bad.append("%s: %d reached lines of a single lazy stage" % (label, len(reached)))
	issues = problems(log)
	if issues:
		bad.append("%s: %s" % (label, issues))
	return bad, plan, one


def run(h, options):
	stages = selected_stages()
	c = h.scenario_helper("elev_common")
	c.install(h)
	start = c.start_state(h)
	g = start["g"]

	def level(offset):
		return float("%.4f" % (g + offset))

	runs = scripts(start, stages)
	labels = [label for label, _ in runs]
	result, traces, logs = c.run_scripts(h, NAME, runs, None, start=start, timeout=TIMEOUT)
	records = dict((label, tas_lift_fit.load(traces[label])) for label in labels if os.path.isfile(traces[label]))
	checks = []

	if "lazy" in stages:
		bad, plan, one = lazy_resolve("opt_lazy", logs.get("opt_lazy", []), level(2.6), single=False)
		twin_plans = parse_plans(logs.get("opt_lazy_twin", []))
		if len(twin_plans) != 1 or twin_plans[0]["build"] is not None:
			bad.append("opt_lazy_twin: plan lines %s" % [(p["releases"], p["ticks"], p["build"]) for p in twin_plans])
		if plan and twin_plans and (plan["releases"], plan["ticks"]) != (twin_plans[0]["releases"], twin_plans[0]["ticks"]):
			bad.append("the lazy plan (releases %d ticks %d) is not the twin's (releases %d ticks %d)" % (plan["releases"], plan["ticks"],
				twin_plans[0]["releases"], twin_plans[0]["ticks"]))
		lazy_rec, twin_rec = records.get("opt_lazy"), records.get("opt_lazy_twin")
		t = token_tick(lazy_rec)
		diff = first_difference(lazy_rec, twin_rec) if lazy_rec and twin_rec else None
		resolve = t + one["after"] if t is not None and one else None
		note("lazy: plan %s; built %s; T %s; resolve record %s; first difference from the twin at record %s; twin reached %s" % (
			plan and "releases=%d ticks=%d build=%d" % (plan["releases"], plan["ticks"], plan["build"]), one, t, resolve, diff,
			[(r["after"], r["s"]) for r in parse_reached(logs.get("opt_lazy_twin", []))]))
		if not lazy_rec or not twin_rec:
			bad.append("no trace of %s" % ", ".join(label for label in ("opt_lazy", "opt_lazy_twin") if not records.get(label)))
		elif resolve is None:
			bad.append("no resolve record (T %s)" % t)
		elif resolve + 1 > min(len(lazy_rec), len(twin_rec)) or (diff is not None and diff <= resolve):
			bad.append("the traces differ at record %s, at or before the resolve record %d" % (diff, resolve))
		text = "elev_opt lazy: liftaccel lazyheight= resolves when its build is done, as planned, on the blocking token's path"
		checks.append((not bad, text if not bad else "%s [%s]" % (text, "; ".join(bad))))

	if "lazy_noplan" in stages:
		bad, plan, one = lazy_resolve("opt_lazy_noplan", logs.get("opt_lazy_noplan", []), level(2.6))
		if plan and plan["releases"] != 0:
			bad.append("opt_lazy_noplan: releases=%d, wanted 0" % plan["releases"])
		if one and one["after"] != 1 and not one["s"] >= 0.0:
			bad.append("opt_lazy_noplan: built after %d ticks with s=%.4f" % (one["after"], one["s"]))
		note("lazy_noplan: plan %s; built %s" % (plan and "releases=%d ticks=%d build=%d" % (plan["releases"], plan["ticks"], plan["build"]), one))
		text = "elev_opt lazy_noplan: a lazy stage without a plan resolves at T+1 or once the actor no longer rises"
		checks.append((not bad, text if not bad else "%s [%s]" % (text, "; ".join(bad))))

	if "lazy_ceiling" in stages:
		ceiling = level(0.5)
		bad, plan, one = lazy_resolve("opt_lazy_ceiling", logs.get("opt_lazy_ceiling", []), level(2.6), ceiling)
		rec = records.get("opt_lazy_ceiling")
		t = start_tick(rec, level(0.3))
		highest = None
		if t is not None and one:
			heights = [body(rec, i) for i in range(t, t + one["after"] + 1) if body(rec, i) is not None]
			highest = max(heights) if heights else None
		if highest is None or highest > ceiling + SLACK:
			bad.append("opt_lazy_ceiling: highest body from T %s to the resolve %s" % (t, "g%+.4f" % (highest - g) if highest is not None else "none"))
		if one and one["y"] > ceiling + SLACK:
			bad.append("opt_lazy_ceiling: built at y=%.4f above the ceiling" % one["y"])
		note("lazy_ceiling: plan %s; built %s; T %s; highest %s" % (plan and "releases=%d ticks=%d build=%d" % (plan["releases"], plan["ticks"],
			plan["build"]), one, t, "g%+.4f" % (highest - g) if highest is not None else "none"))
		text = "elev_opt lazy_ceiling: a lazy stage under a ceiling resolves when the ceiling's build ends, never above it"
		checks.append((not bad, text if not bad else "%s [%s]" % (text, "; ".join(bad))))

	if "walk" in stages:
		bad = []
		fast = fast_line("fast_walk", logs.get("fast_walk", []), bad)
		a, b = records.get("fast_walk"), records.get("fast_walk_twin")
		ta, tb = walk_ticks(a, FORWARD, BACK), walk_ticks(b, FORWARD, BACK)
		if None in ta or ta != tb:
			bad.append("release, jump, engage %s, liftprimer's %s" % (ta, tb))
		for label, r in (("fast_walk", a), ("fast_walk_twin", b)):
			if not engaged(r, BACK):
				bad.append("%s not engaged" % label)
			issues = problems(logs.get(label, []))
			if issues:
				bad.append("%s: %s" % (label, issues))
		note("walk: fast %s; release, jump, engage %s; liftprimer's %s" % (fast, ta, tb))
		text = "elev_opt walk: liftprimerfast from a walk-in releases, jumps and engages on liftprimer's ticks"
		checks.append((not bad, text if not bad else "%s [%s]" % (text, "; ".join(bad))))

	def landing_check(label, key, bad):
		r = records.get(label)
		landing, jump = landing_ticks(r)
		if landing is None or jump is None or jump - landing != FIRST_JUMP:
			bad.append("%s: landing %s jump %s (wanted %d ticks after the landing)" % (label, landing, jump, FIRST_JUMP))
		if not engaged(r, key):
			bad.append("%s not engaged" % label)
		issues = problems(logs.get(label, []))
		if issues:
			bad.append("%s: %s" % (label, issues))
		return landing, jump

	if "land" in stages:
		bad = []
		fast = fast_line("fast_land", logs.get("fast_land", []), bad)
		la, ja = landing_check("fast_land", BACK, bad)
		lb, jb = landing_check("fast_land_lead16", BACK, bad)
		if ja is None or ja != jb:
			bad.append("jump %s, lead=16 jumps at %s" % (ja, jb))
		note("land: fast %s; landing %s jump %s; lead=16 landing %s jump %s" % (fast, la, ja, lb, jb))
		text = "elev_opt land: liftprimerfast from a landing jumps on the first allowed tick, as lead=16 does"
		checks.append((not bad, text if not bad else "%s [%s]" % (text, "; ".join(bad))))

	if "brake" in stages:
		bad = []
		log = logs.get("fast_brake", [])
		fast = fast_line("fast_brake", log, bad)
		landing, jump = landing_check("fast_brake", FORWARD, bad)
		windows = [x.strip() for x in log if WINDOW in x]
		if len(windows) != 1 or "opposite=against" not in windows[0]:
			bad.append("window lines %s" % windows)
		note("brake: fast %s; landing %s jump %s; window %s" % (fast, landing, jump, windows))
		text = "elev_opt brake: arriving with forward, liftprimerfast(back, forward) brakes and jumps on the first allowed tick"
		checks.append((not bad, text if not bad else "%s [%s]" % (text, "; ".join(bad))))

	if "brakeheld" in stages:
		bad = []
		log = logs.get("fast_brakeheld", [])
		fast = fast_line("fast_brakeheld", log, bad)
		landing, jump = landing_check("fast_brakeheld", FORWARD, bad)
		r = records.get("fast_brakeheld")
		back_on = next(iter(edges(r, BACK, True)), None)
		fwd_off = next(iter(edges(r, FORWARD, False)), None)
		if back_on is None or fwd_off != back_on:
			bad.append("back pressed at record %s, forward released at %s" % (back_on, fwd_off))
		twin = records.get("fast_brake")
		diff = first_difference(r, twin) if r and twin else "a missing trace"
		if diff is None and len(r) != len(twin):
			diff = "the length (%d against %d records)" % (len(r), len(twin))
		if diff is not None:
			bad.append("the trace differs from fast_brake's at %s" % (diff,))
		note("brakeheld: fast %s; back %s forward off %s; landing %s jump %s; first difference to fast_brake %s" % (fast, back_on,
			fwd_off, landing, jump, diff))
		text = ("elev_opt brakeheld: with forward still held, liftprimerfast(back, forward) releases it in its tick, brakes and "
			"jumps on the first allowed tick, as fast_brake")
		checks.append((not bad, text if not bad else "%s [%s]" % (text, "; ".join(bad))))

	if "air" in stages:
		bad = []
		fast = fast_line("fast_air", logs.get("fast_air", []), bad)
		landing, jump = landing_check("fast_air", BACK, bad)
		r = records.get("fast_air")
		crouch = next(iter(edges(r, CROUCH, True)), None)
		if crouch is None or landing is None or not crouch < landing or not r[crouch]["airborne"]:
			bad.append("crouch pressed at record %s, landing %s" % (crouch, landing))
		note("air: fast %s; crouch %s landing %s jump %s" % (fast, crouch, landing, jump))
		text = "elev_opt air: liftprimerfast placed before the landing jumps on the first allowed tick"
		checks.append((not bad, text if not bad else "%s [%s]" % (text, "; ".join(bad))))

	failures = []
	problem = h.run_problem(result)
	if problem:
		failures.append(problem)
	missing = [label for label in labels if h.trace_records(traces[label]) is None]
	if missing:
		failures.append("no closed trace for %s" % ", ".join(missing))
	text = "elev_opt: run finished, %d traces closed" % len(runs)
	checks.append((not failures, text if not failures else "%s: %s" % (text, "; ".join(failures))))
	return checks
