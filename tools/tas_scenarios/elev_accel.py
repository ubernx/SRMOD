"""liftaccel on the save elevarea (plan 2026-11-21-tas-elevator, Task 4; design 7.2, 7.3).

One game start, one trace per run (elev_common.run_scripts). W is the primer from the proven walk line,
W = +crouch;+forward;waitPH(60);liftprimer(forward, back);  E = -back;waitPH(3); (the lift ends, the actor
drops; no liftexit() below the solid). Heights are world Y written with %.4f; <g+2.6> means g + 2.6.
	a, d    W liftaccel(back, <g+2.6>, floor=<g+0.63>); E                      single stage, floor
	b       W liftaccel(back, <g+2.6>); E                                      single stage, floor = start height
	e       explicit_lift(start, 16, pairs=14, top=2.6, tail=-back;waitPH(3);)  the explicit bounce to g+2.6
	c       W liftaccel(back, <g+1.3>, floor=<g+0.63>, cap=3);liftaccel(back, <g+2.8>, floor=<g+1.3>); E
	c2      c with final=<g+1.3> on the first token (no look-ahead)
	f1..f4  W liftaccel(back, <g+2.6>, floor=<g+F>, final=<g+5>); E   F = 0.4, 0.2, 0.1, 0.05 (floor sweep)
	h       +crouch;waitPH(20);liftaccel(back, <g+2.6>);waitPH(20);           no lift: lift lost, a stalled wait
	m       W liftbounce(back, 6, 0.02, 0.01);liftaccel(back, <g+1.8>, cap=2); E   a stage above its cap (about 5.38 m/s)
	t       W liftaccel(back, <g+2.3>, floor=<g+0.63>, final=<g+2.3>);liftaccel(back, <g+8>, floor=<g+2.3>);liftexit();waitPH(5);
	        the second stage's first release lies under the overhang: one "is off the law" line, the rest is a NOTE
	p       W liftaccel(back, <g+8>, floor=<g+0.63>, cap=11.5, final=<g+40>);liftexit();waitPH(5);   fast pass of the solid
	q       W liftaccel(back, <g+8>, floor=<g+0.63>);liftexit();waitPH(5);    slow pass, reported only
	k       +crouch;waitPH(30);jump;airborne();waitPH(50);liftprimer(forward, back);liftaccel(back, <g+8>, floor=<g+0.63>);
	        liftexit();-back;waitPH(30);   the landing form's column (play test P2, a1q): the solid catches the lift,
	        the wait logs "liftaccel: lift lost: not jumping" once and reaches nothing (RF-I1); the script stops there
	        ("script stopped by liftaccel", ruling S-62), as h does after its "lift lost: not jumping"
	n       W liftaccel(back, <g+1.8>, floor=<g+0.63>);velH(>=0);liftaccel(back, <g+2.4>, cap=1.5); E
	        a capped stage that velH(>=0) separates from the stage before (ruling S-63): the compile warns
	        ("[tas_replayer] warning: ... is not chained to ..."), nothing else changes: stage 1 arrives above the cap
	        (about 2.1 m/s), stage 2 says "is above the cap 1.5000" once, both reach, nothing stops

The save has a solid over the spot (design 12: contact from body g+3.26 to g+5.78): every run stays under g+3.2
except p, which passes it at the proven 11.46 m/s and exits above g+6 (and logs no lift lost while it waits),
q and t, which are only reported (t asserts its off-the-law line only), and k, which the solid catches. "No lost line" means no "lift lost" and no "is off the law" line.

Trace facts: the token starts on tick T, the first sample after the primer's jump with vel.y <= -0.05; the
record of tick T shows the state before step T; the body height of sample i is pos.y of sample i + 2.
"""
import os
import re
import struct

try:
	from tools import tas_lift_fit
except ImportError:
	import tas_lift_fit

NAME = "elev_accel"
ORDER = 303

BACK, JUMP = 2, 128
LAG = 2
DT, A = tas_lift_fit.DT, tas_lift_fit.A
W = "+crouch;+forward;waitPH(60);liftprimer(forward, back);"
E = "-back;waitPH(3);"
SWEEP = (("f1", 0.4), ("f2", 0.2), ("f3", 0.1), ("f4", 0.05))
PLAN = re.compile(r"\[tas_replayer\] liftaccel plan y=(\S+) s=(\S+) target=(\S+) final=(\S+) floor=(\S+) cap=(\S+) releases=(-?\d+) ticks=(-?\d+)")
REACHED = re.compile(r"\[tas_replayer\] liftaccel reached y=(\S+) s=(\S+) after (\d+) ticks")
LOST = "[tas_replayer] lift lost"
OFF_LAW = "is off the law"
CAP = "is above the cap"
OFF_LAW_SPEED = re.compile(r"liftaccel: speed (\S+) is off the law, expected (\S+)")
CAP_SPEED = re.compile(r"liftaccel: speed (\S+) is above the cap (\S+)")
NOT_JUMPING = "[tas_replayer] lift lost: not jumping"
LIFT_ENDED = "[tas_replayer] liftaccel: lift lost: not jumping"		# RF-I1: a lift that ends while the token waits
STOPPED = "[tas_replayer] script stopped by "		# ruling S-62
WARNING = "[tas_replayer] warning:"					# ruling S-63
N_STAGE1 = 1.8		# run n: stage 1's target above g; raised by 0.1 once if stage 1 does not arrive above the cap 1.5
REISSUE = "[tas_lift] uncrouch reissue"
STANDING = "[tas_replayer] liftexit: standing, vy="
# Reference numbers (task 4 brief, from the model with the engage state of the save).
REFERENCE = {
	"a": "75 ticks, 19 releases, 3.81 m/s, lowest g+0.631", "d": "75 ticks, 19 releases, 3.81 m/s, lowest g+0.631",
	"b": "90 ticks, lowest = the start height", "e": "about 140 ticks from its first lift tick to body g+2.6",
	"c": "87 ticks; stage 1: 37 ticks, 2.83 m/s; end 3.42 m/s", "c2": "95 ticks; stage 1: 36 ticks, 2.04 m/s",
	"p": "58 releases, 11.4618 m/s, 167 ticks", "q": "7.93 m/s, 159 ticks if it passes",
}
for _label, _ in SWEEP:
	REFERENCE[_label] = "about 77 ticks, 6.2 to 6.8 m/s, lowest g+F+0.01"


def note(text):
	print("NOTE elev_accel: %s" % text, flush=True)


def f32(value):
	return struct.unpack("<f", struct.pack("<f", value))[0]


def height(g, offset):
	"""The world Y text of g + offset, as written into the scripts."""
	return "%.4f" % (g + offset)


def scripts(c, start):
	g = start["g"]

	def y(offset):
		return height(g, offset)

	single = W + "liftaccel(back, %s, floor=%s);" % (y(2.6), y(0.63)) + E
	chain = W + "liftaccel(back, %s, floor=%s, cap=3);liftaccel(back, %s, floor=%s);" % (y(1.3), y(0.63), y(2.8), y(1.3)) + E
	chain2 = W + "liftaccel(back, %s, floor=%s, cap=3, final=%s);liftaccel(back, %s, floor=%s);" % (y(1.3), y(0.63), y(1.3), y(2.8),
		y(1.3)) + E
	runs = [("a", single, 240), ("d", single, 240), ("b", W + "liftaccel(back, %s);" % y(2.6) + E, 240),
		("e", c.explicit_lift(start, 16, pairs=14, top=2.6, tail=E), 300), ("c", chain, 240), ("c2", chain2, 240)]
	for label, floor in SWEEP:
		runs.append((label, W + "liftaccel(back, %s, floor=%s, final=%s);" % (y(2.6), y(floor), y(5)) + E, 240))
	runs.append(("h", "+crouch;waitPH(20);liftaccel(back, %s);waitPH(20);" % y(2.6), 100))
	runs.append(("m", W + "liftbounce(back, 6, 0.02, 0.01);liftaccel(back, %s, cap=2);" % y(1.8) + E, 220))
	runs.append(("t", W + "liftaccel(back, %s, floor=%s, final=%s);liftaccel(back, %s, floor=%s);liftexit();waitPH(5);" % (y(2.3), y(0.63),
		y(2.3), y(8), y(2.3)), 300))
	runs.append(("p", W + "liftaccel(back, %s, floor=%s, cap=11.5, final=%s);liftexit();waitPH(5);" % (y(8), y(0.63), y(40)), 330))
	runs.append(("q", W + "liftaccel(back, %s, floor=%s);liftexit();waitPH(5);" % (y(8), y(0.63)), 330))
	runs.append(("k", "+crouch;waitPH(30);jump;airborne();waitPH(50);liftprimer(forward, back);liftaccel(back, %s, floor=%s);"
		"liftexit();-back;waitPH(30);" % (y(8), y(0.63)), 330))
	runs.append(("n", W + "liftaccel(back, %s, floor=%s);velH(>=0);liftaccel(back, %s, cap=1.5);" % (y(N_STAGE1), y(0.63), y(2.4)) + E, 240))
	return runs


# The model of lift_reference.py (design 7.2), for a NOTE that compares the engine's plan line with it.
def model_step(y, s, held):
	if held:
		return y + s * DT, s
	s2 = s + A
	return y - s2 * DT, s2


def model_decide(y, s, v_plan, floor):
	if s < 0:
		return False
	if s + A <= v_plan + A / 2:
		if model_step(y, s, False)[0] >= floor:
			return False
	return True


def model_sim(y, s, v_plan, floor, target, limit=60000):
	for t in range(limit):
		if y >= target:
			return t
		y, s = model_step(y, s, model_decide(y, s, v_plan, floor))
	return None


def model_plan(y, s, floor, cap, plan_height):
	"""(ticks to plan_height, releases, v_plan) or None."""
	base = max(s, 0.0)
	best = None
	for n in range(int(max(0.0, cap - base) / A) + 1):
		v = base + n * A
		t = model_sim(y, s, v, floor, plan_height, limit=best[0] if best else 60000)
		if t is not None and (best is None or t < best[0]):
			best = (t, n, v)
	return best


def parse_plans(log):
	return [dict(zip(("y", "s", "target", "final", "floor", "cap"), map(float, m.groups()[:6])), releases=int(m.group(7)),
		ticks=int(m.group(8))) for m in (PLAN.search(x) for x in log) if m]


def parse_reached(log):
	return [dict(y=float(m.group(1)), s=float(m.group(2)), after=int(m.group(3))) for m in (REACHED.search(x) for x in log) if m]


def lines_with(log, text):
	return [x for x in log if text in x]


def token_tick(records):
	"""T: the first sample after the first jump sample with vel.y <= -0.05, or None."""
	if not records:
		return None
	jump = next((i for i in range(1, len(records)) if records[i]["mstate_wishful"] & JUMP and not records[i - 1]["mstate_wishful"] & JUMP), None)
	if jump is None:
		return None
	return next((i for i in range(jump + 1, len(records)) if records[i]["vel.y"] <= -0.05), None)


def body(records, i):
	return records[i + LAG]["pos.y"] if 0 <= i and i + LAG < len(records) else None


def first_at(records, start, target):
	"""The first sample from start whose body height is at or above target, or None."""
	for i in range(start, len(records) - LAG):
		if body(records, i) >= target:
			return i
	return None


def span_stats(records, first, last):
	"""(lowest body height, largest speed -vy) over the samples first..last, or (None, None)."""
	ys = [body(records, i) for i in range(first, last + 1) if body(records, i) is not None]
	ss = [-records[i]["vel.y"] for i in range(first, min(last, len(records) - 1) + 1)]
	return (min(ys) if ys else None), (max(ss) if ss else None)


def lift_lost_height(records, t0):
	"""The body height of the first step from t0 that leaves the law by more than 0.02 m/s, or None."""
	for i, dv, _ in tas_lift_fit.step_residuals(records, BACK, LAG):
		if i >= t0 and dv > 0.02:
			return body(records, i)
	return None


def standing_vy(line):
	try:
		return float(line.split(STANDING, 1)[1].split()[0].rstrip(","))
	except (IndexError, ValueError):
		return None


def fmt(value, form="%.4f"):
	return form % value if value is not None else "none"


def analyse(label, records, log, g):
	"""{T, plans, reached, n, m, count, lowest, fastest, lost} of a liftaccel run; NOTE line."""
	info = {"T": token_tick(records), "plans": parse_plans(log), "reached": parse_reached(log),
		"lost": lines_with(log, LOST) + lines_with(log, OFF_LAW)}
	t0, reached, plans = info["T"], info["reached"], info["plans"]
	info["n"] = reached[0]["after"] if reached else None
	info["m"] = plans[0]["ticks"] if plans else None
	info["count"] = info["lowest"] = info["fastest"] = None
	end = None
	if records and t0 is not None and plans:
		first =first_at(records, t0, f32(plans[0]["target"]))
		info["count"] = first - t0 if first is not None else None
		total = sum(r["after"] for r in reached)
		end = t0 + total if reached else len(records) - 1 - LAG
		info["lowest"], info["fastest"] = span_stats(records, t0, end)
	model = None
	if plans:
		p = plans[0]
		best = model_plan(p["y"], p["s"], p["floor"], p["cap"], max(p["final"], p["target"]))
		if best:
			# The plan line's ticks count to the target; the model's plan counts to the planning height.
			model = (model_sim(p["y"], p["s"], best[2], p["floor"], p["target"]), best[1])
	note("%s: T=%s plan %s releases %s; model from the plan line's state %s; real %s; trace count %s; lowest g%s; largest speed %s; "
		"reached s %s; lost %d; reference: %s" % (label, t0, info["m"], plans[0]["releases"] if plans else None,
		"%s ticks %d releases" % model if model else None, [r["after"] for r in reached], info["count"],
		fmt(info["lowest"] - g if info["lowest"] is not None else None, "%+.4f"), fmt(info["fastest"]), [r["s"] for r in reached],
		len(info["lost"]), REFERENCE.get(label, "")))
	if plans:
		note("%s plan lines: %s" % (label, ["y=%.4f s=%.4f target=%.4f final=%.4f floor=%.4f cap=%.4f releases=%d ticks=%d" % (
			p["y"], p["s"], p["target"], p["final"], p["floor"], p["cap"], p["releases"], p["ticks"]) for p in plans]))
	return info


def run(h, options):
	c = h.scenario_helper("elev_common")
	c.install(h)
	start = c.start_state(h)
	g = start["g"]
	runs = scripts(c, start)
	labels = [label for label, _, _ in runs]
	frames = dict((label, count) for label, _, count in runs)
	result, traces, logs = c.run_scripts(h, NAME, [(label, events) for label, events, _ in runs], frames, start=start)
	records = {}
	for label in labels:
		if os.path.isfile(traces[label]):
			records[label] = tas_lift_fit.load(traces[label])
	info = {}
	for label in labels:
		if label in ("e", "h", "k"):
			continue
		info[label] = analyse(label, records.get(label), logs.get(label, []), g)
	checks = []

	# Ticks to the target against the plan, and against the trace (runs a, b, p).
	bad = []
	for label in ("a", "b", "p"):
		i = info[label]
		if i["n"] is None or i["m"] is None or i["count"] is None or abs(i["n"] - i["m"]) > 2 or abs(i["count"] - i["n"]) > 1:
			bad.append("%s n %s plan %s trace %s" % (label, i["n"], i["m"], i["count"]))
	text = "elev_accel: target reached in %s ticks, plan %s" % (info["a"]["n"], info["a"]["m"])
	checks.append((not bad, text if not bad else "%s [%s]" % (text, "; ".join(bad))))

	# Lowest height against the floor (a: g+0.63; b: its start height).
	r_b, t_b = records.get("b"), info["b"]["T"]
	floors = {"a": f32(float(height(g, 0.63))), "b": body(r_b, t_b) if r_b and t_b is not None else None}
	for label in ("a", "b"):
		low, floor = info[label]["lowest"], floors[label]
		ok = low is not None and floor is not None and info[label]["n"] is not None and low >= floor - 1e-4
		checks.append((ok, "elev_accel: lowest height %s is not below the floor %s (run %s)" % (fmt(low), fmt(floor), label)))

	# Largest speed against the cap (p).
	fast = info["p"]["fastest"]
	ok = fast is not None and info["p"]["n"] is not None and fast <= 11.5
	checks.append((ok, "elev_accel: largest speed %s is not above the cap 11.5" % fmt(fast)))

	# Against the explicit bounce (e): first lift tick to body g+2.6.
	r_e = records.get("e")
	k = None
	if r_e:
		ticks = tas_lift_fit.lift_ticks(r_e, BACK)
		if ticks:
			first = first_at(r_e, ticks[0], f32(float(height(g, 2.6))))
			k = first - ticks[0] if first is not None else None
	note("e: explicit bounce %s ticks from its first lift tick to body g+2.6; lift ticks %d" % (k,
		len(tas_lift_fit.lift_ticks(r_e, BACK)) if r_e else 0))
	n_a = info["a"]["n"]
	checks.append((n_a is not None and k is not None and n_a < k, "elev_accel: %s ticks against %s of the explicit bounce" % (n_a, k)))

	# The chain (c, c2).
	rc, rc2 = info["c"]["reached"], info["c2"]["reached"]
	s1 = rc[0]["s"] if len(rc) == 2 else None
	s2 = rc[1]["s"] if len(rc) == 2 else None
	ok = s1 is not None and 3 - A <= s1 <= 3.001 and s2 >= s1 + 0.1
	text = "elev_accel: chain stage 1 ends at %s m/s under cap 3, stage 2 accelerates again" % fmt(s1)
	checks.append((ok, text if ok else "%s [stage 2 ends at %s]" % (text, fmt(s2))))
	n_c = sum(r["after"] for r in rc) if len(rc) == 2 else None
	n_c2 = sum(r["after"] for r in rc2) if len(rc2) == 2 else None
	note("chain: c stages %s, c2 stages %s (ticks and speed)" % ([(r["after"], r["s"]) for r in rc], [(r["after"], r["s"]) for r in rc2]))
	checks.append((n_c is not None and n_c2 is not None and n_c < n_c2, "elev_accel: chain with look-ahead %s ticks, without %s" % (n_c, n_c2)))

	# The floor sweep (a NOTE): kept with one reached line and no lift lost.
	kept, lost = [], []
	for label, floor in SWEEP:
		i = info[label]
		entry = "%s (lowest g%s, %s ticks, %s m/s)" % (floor, fmt(i["lowest"] - g if i["lowest"] is not None else None, "%+.4f"), i["n"],
			fmt(i["reached"][0]["s"] if i["reached"] else None))
		(kept if len(i["reached"]) == 1 and not i["lost"] else lost).append(entry)
	print("NOTE elev_accel: floor sweep: lift kept at g+%s, lost at g+%s" % (", ".join(kept) or "none", ", ".join(lost) or "none"), flush=True)

	# No lift (h).
	log_h = logs.get("h", [])
	ran_h = any("running 'tas_test_elev_h.ltx'" in x for x in log_h)
	lost_at = next((i for i, x in enumerate(log_h) if NOT_JUMPING in x), None)
	stopped_h = [i for i, x in enumerate(log_h) if STOPPED + "liftaccel" in x]
	ok = ran_h and len(lines_with(log_h, NOT_JUMPING)) == 1 and not parse_plans(log_h) and not parse_reached(log_h) \
		and len(lines_with(log_h, LOST)) == 1 and len(stopped_h) == 1 and lost_at is not None and stopped_h[0] > lost_at
	text = "elev_accel: liftaccel without a lift logs lift lost"
	checks.append((ok, text if ok else "%s [ran %s, not jumping %d, plans %d, reached %d, stop lines %d]" % (text, ran_h,
		len(lines_with(log_h, NOT_JUMPING)), len(parse_plans(log_h)), len(parse_reached(log_h)), len(stopped_h))))

	# The fast pass of the solid (p).
	log_p, r_p = logs.get("p", []), records.get("p")
	dv, dy = tas_lift_fit.law_residuals(r_p, BACK, LAG) if r_p else (None, None)
	reissue = lines_with(log_p, REISSUE)
	standing = lines_with(log_p, STANDING)
	vy = standing_vy(standing[0]) if len(standing) == 1 else None
	exit_y = info["p"]["reached"][0]["y"] if info["p"]["reached"] else None
	p_speed = info["p"]["reached"][0]["s"] if info["p"]["reached"] else None
	ended_p = lines_with(log_p, LIFT_ENDED)
	note("p: law residuals dv %s dy %s; reissue %s; standing %s" % (fmt(dv, "%.3g"), fmt(dy, "%.3g"), [x.strip() for x in reissue],
		[x.strip() for x in standing]))
	ok = (len(info["p"]["reached"]) == 1 and not info["p"]["lost"] and dv is not None and dv < 1e-3 and dy is not None and dy < 1e-3
		and len(reissue) == 1 and reissue[0].rstrip().endswith("stood=1") and vy is not None and abs(vy) <= 0.01 and not ended_p)
	text = "elev_accel: fast pass of the solid at %s m/s (liftexit() stands at g+%s)" % (fmt(p_speed),
		fmt(exit_y - g if exit_y is not None else None))
	checks.append((ok, text if ok else "%s [reached %d, lost %d, dv %s, dy %s, reissue %d, standing %d, vy %s, lift lost lines %d]" % (text,
		len(info["p"]["reached"]), len(info["p"]["lost"]), fmt(dv, "%.3g"), fmt(dy, "%.3g"), len(reissue), len(standing), vy, len(ended_p))))

	# A lift the solid catches (k, RF-I1): the wait logs once that the lift is lost and reaches nothing.
	log_k = logs.get("k", [])
	ran_k = any("running 'tas_test_elev_k.ltx'" in x for x in log_k)
	ended_k = lines_with(log_k, LIFT_ENDED)
	reached_k = parse_reached(log_k)
	note("k: plans %s; lift lost lines %s; off-the-law lines %s; reached %s" % ([(q["releases"], q["ticks"]) for q in parse_plans(log_k)],
		[x.strip() for x in ended_k], [x.strip() for x in lines_with(log_k, OFF_LAW)], [(r["after"], r["s"]) for r in reached_k]))
	stopped_k = lines_with(log_k, STOPPED + "liftaccel")
	ok = ran_k and len(ended_k) == 1 and not reached_k and len(stopped_k) == 1
	text = "elev_accel: a lift the solid catches logs lift lost (%d line, no reached line)" % len(ended_k)
	checks.append((ok, text if ok else "elev_accel: a lift the solid catches logs lift lost [ran %s, lift lost lines %d, reached %d, stop lines %d]" % (
		ran_k, len(ended_k), len(reached_k), len(stopped_k))))

	# A capped stage not chained to the stage before (n, ruling S-63): the compile warns, nothing else changes.
	log_n = logs.get("n", [])
	warnings = [x for x in result.log_lines if WARNING in x]
	foreign = [x for x in warnings if "tas_test_elev_n" not in x]
	cap_n = [x for x in log_n if "is above the cap 1.5000" in x]
	reached_n = parse_reached(log_n)
	stops_n = lines_with(log_n, STOPPED)
	note("n: warnings %s; cap lines %s; plans %s; reached %s; stops %s" % ([x.strip() for x in warnings], [x.strip() for x in cap_n],
		[(q["releases"], q["ticks"], q["cap"]) for q in parse_plans(log_n)], [(r["after"], r["s"]) for r in reached_n], [x.strip() for x in stops_n]))
	if reached_n and reached_n[0]["s"] <= 1.5:
		note("n: stage 1 arrives at %.4f m/s, not above the cap 1.5" % reached_n[0]["s"])
	ok = len(warnings) >= 1 and not foreign and len(cap_n) == 1 and len(reached_n) == 2 and not stops_n
	text = "elev_accel: a capped stage not chained to the stage before warns and runs (%d warning lines, cap line, 2 reached)" % len(warnings)
	checks.append((ok, text if ok else "%s [foreign warnings %d, cap lines %d, reached %d, stop lines %d]" % (text, len(foreign), len(cap_n),
		len(reached_n), len(stops_n))))

	# The slow pass (q): reported only.
	iq, r_q = info["q"], records.get("q")
	plan_s = None
	if iq["plans"]:
		pq = iq["plans"][0]
		model = model_plan(pq["y"], pq["s"], pq["floor"], pq["cap"], max(pq["final"], pq["target"]))
		plan_s = model[2] if model else None
	if iq["reached"] and not iq["lost"]:
		print("NOTE elev_accel: slow pass of the solid at %s m/s: reached in %d ticks" % (fmt(iq["reached"][0]["s"]), iq["n"]), flush=True)
	else:
		y_lost = lift_lost_height(r_q, iq["T"]) if r_q and iq["T"] is not None else None
		print("NOTE elev_accel: slow pass of the solid at %s m/s: lift lost at g+%s (lost lines %s, reached %s)" % (fmt(plan_s),
			fmt(y_lost - g if y_lost is not None else None), [x.strip() for x in iq["lost"]], [r["after"] for r in iq["reached"]]), flush=True)

	# A stage above its cap (m).
	caps = dict((label, lines_with(logs.get(label, []), CAP)) for label in labels)
	im = info["m"]
	m_cap = CAP_SPEED.search(caps["m"][0]) if len(caps["m"]) == 1 else None
	# n's second stage is above its cap by design (its own check).
	others = ["%s %d" % (label, len(caps[label])) for label in labels if label not in ("m", "n") and caps[label]]
	note("m: cap lines %s, plans %s, reached %s, lost %s" % ([x.strip() for x in caps["m"]], [(q["releases"], q["ticks"]) for q in im["plans"]],
		[(r["after"], r["s"]) for r in im["reached"]], [x.strip() for x in im["lost"]]))
	ok = (m_cap is not None and len(im["plans"]) == 1 and im["plans"][0]["releases"] == 0 and len(im["reached"]) == 1 and not im["lost"]
		and not others)
	text = "elev_accel: a stage above its cap says so once (speed %s, cap 2)" % (m_cap.group(1) if m_cap else "none")
	checks.append((ok, text if ok else "%s [cap lines %d, plans %s, reached %d, lost %d, others %s]" % (text, len(caps["m"]),
		[q["releases"] for q in im["plans"]], len(im["reached"]), len(im["lost"]), ", ".join(others) or "none")))

	# A release under the overhang (t).
	off = dict((label, lines_with(logs.get(label, []), OFF_LAW)) for label in labels)
	t_off = OFF_LAW_SPEED.search(off["t"][0]) if len(off["t"]) == 1 else None
	t_speed, t_law = (float(t_off.group(1)), float(t_off.group(2))) if t_off else (None, None)
	# k leaves the law where the solid catches it (its own check); every other run stays on it.
	others = ["%s %d" % (label, len(off[label])) for label in labels if label not in ("t", "k") and off[label]]
	it = info["t"]
	reached_t = ["y=%.4f s=%.4f after %d" % (r["y"], r["s"], r["after"]) for r in it["reached"]]
	if len(reached_t) < 2:
		reached_t.append("the second is missing")
	note("t: plans %s; reached %s; liftexit %s; off-the-law lines %s" % (["releases=%d ticks=%d" % (q["releases"], q["ticks"])
		for q in it["plans"]], reached_t, [x.strip() for x in lines_with(logs.get("t", []), STANDING)], [x.strip() for x in off["t"]]))
	ok = t_speed is not None and t_speed >= t_law + 1.0 and not others
	text = "elev_accel: a release under the overhang is reported (speed %s against %s of the law)" % (fmt(t_speed), fmt(t_law))
	checks.append((ok, text if ok else "%s [lines in t %d, others %s]" % (text, len(off["t"]), ", ".join(others) or "none")))

	# Identical runs (a, d).
	ok, line = h.identical_traces(traces["a"], traces["d"])
	text = "elev_accel: two runs are identical"
	checks.append((ok, text if ok else "%s: %s (%s, %s)" % (text, line, traces["a"], traces["d"])))

	# Engine lines: one plan and one reached per token, none lost.
	tokens = {"a": 1, "b": 1, "c": 2, "c2": 2, "d": 1, "p": 1}
	bad = []
	for label, count in sorted(tokens.items()):
		i = info[label]
		if len(i["plans"]) != count or len(i["reached"]) != count or i["lost"]:
			bad.append("%s plans %d reached %d lost %d" % (label, len(i["plans"]), len(i["reached"]), len(i["lost"])))
	text = "elev_accel: engine lines (one plan and one reached per token of a, b, c, c2, d, p, none lost)"
	checks.append((not bad, text if not bad else "%s [%s]" % (text, "; ".join(bad))))

	problems = []
	problem = h.run_problem(result)
	if problem:
		problems.append(problem)
	missing = [label for label in labels if h.trace_records(traces[label]) is None]
	if missing:
		problems.append("no closed trace for %s" % ", ".join(missing))
	text = "elev_accel: run finished, %d traces closed" % len(runs)
	checks.append((not problems, text if not problems else "%s: %s" % (text, "; ".join(problems))))
	return checks
