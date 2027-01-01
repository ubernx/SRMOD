"""ceiling= of liftaccel and liftbounce on the save elevarea (task 12; rulings S-69 to S-75; design 7.1 to 7.3).

One game start, one trace per run, each from a load of the save (the run method of elev_common). Every run waits
for its script to end (@wait_script): a script that finishes or stops ends its run at once. Heights are world Y
written with %.4f; <g+h> means g + h. W = +crouch;+forward;waitPH(60);  P(h) = liftprimer(forward, back, start=<g+h>);
E = -back;waitPH(3);  X = liftexit();waitPH(30);
	c0  W P(0.3) liftaccel(back, <g+2.6>); E                                      the control: no ceiling
	c5  W P(0.3) liftaccel(back, <g+2.6>, ceiling=<g+0.5>); E
	c7  W P(0.3) liftaccel(back, <g+2.6>, ceiling=<g+0.7>); E
	ch  W P(0.3) liftaccel(back, <g+1.5>, ceiling=<g+0.5>);liftaccel(back, <g+2.6>, floor=<g+1.5>); E   a chain (S-74)
	b0  W liftprimer(forward, back);liftbounce(back, 10, 0.02, 0.01); X           the control: no ceiling
	bc  W liftprimer(forward, back);liftbounce(back, 10, 0.02, 0.01, ceiling=<g+0.95>); X
	sh  W P(0.6) liftaccel(back, <g+2.6>, ceiling=<g+0.5>);waitPH(20);           start= above the ceiling
	sv  W P(0.42) liftaccel(back, <g+2.6>, ceiling=<g+0.43>);waitPH(20);         engages at g+0.4517: one rising tick past it
	bs  W liftprimer(forward, back);liftbounce(back, 6, 0.02, 0.01, ceiling=<g+0.8>);waitPH(20);   the apex g+0.887 is above it

Trace conventions of elev_lift and elev_accel: the record of tick i shows the state before step i with the keys of
tick i; the body height at record i is pos.y of record i + 2. A liftaccel stage runs from T (the first record after
the jump whose body is at or above the start height; a chained stage starts at the R of the stage before) to R (the
first record whose body is at or above its target); its releases are the records in [T, R) without the back bit, L
the last one. A bounce runs from its engage record (the first record after the jump with the back key) to its exit
(the first record after that without the crouch key).

Checks:
	1. liftaccel keeps the body at or below the ceiling while it builds speed (c5, c7, ch stage 1): the highest body
	   over [T, L+1] is at most the ceiling + 0.001.
	2. the ceiling binds: c0's highest body over [T, L+1] is above g+0.71.
	3. liftaccel under a ceiling reaches in its planned ticks (c5, c7, ch): one plan line ending " ceiling=<c>" per
	   ceilinged stage (ch: two plan and two reached lines), every reached line within 2 ticks of its plan line, no
	   lost, off-the-law or stop line.
	4. liftbounce keeps the body at or below the ceiling: bc's highest body from engage to exit is at most g+0.951,
	   b0's is above g+0.96.
	5. a ceiling that cannot be held stops the script: sh and sv one "at its start" line, one "script stopped by
	   liftaccel" and no plan line; bs one "liftbounce: the body is above ceiling=" line and one "script stopped by
	   liftbounce"; none of them has "script finished".
	6. the run finished and every trace closed.
NOTE lines report the measured numbers against the model's (reference model of the strategist; never tuned).
"""
import os
import re

try:
	from tools import tas_lift_fit
except ImportError:
	import tas_lift_fit

NAME = "elev_ceiling"
ORDER = 306

BACK, CROUCH, JUMP = 2, 16, 128
LAG = 2
SLACK = 0.001
TIMEOUT = 40
W = "+crouch;+forward;waitPH(60);"
E = "-back;waitPH(3);"
X = "liftexit();waitPH(30);"
PLAN = re.compile(r"\[tas_replayer\] liftaccel plan y=(\S+) s=(\S+) target=(\S+) final=(\S+) floor=(\S+) cap=(\S+) releases=(-?\d+)"
	r" ticks=(-?\d+)(?: ceiling=(\S+))?\s*$")
REACHED = re.compile(r"\[tas_replayer\] liftaccel reached y=(\S+) s=(\S+) after (\d+) ticks")
LOST = "lift lost"
OFF_LAW = "is off the law"
STOPPED = "[tas_replayer] script stopped by "
FINISHED = "[tas_replayer] script finished"
AT_START = "[tas_replayer] liftaccel: the body is above ceiling="
BOUNCE_ABOVE = "[tas_replayer] liftbounce: the body is above ceiling="
# The model's numbers (rulings S-70, S-71), heights over g.
MODEL = {
	"c5": "121 ticks, 21 releases, highest g+0.4867", "c7": "108 ticks, 22 releases, highest g+0.6760", "c0": "98 ticks",
	"ch": "95 + 26 ticks", "bc": "32 releases, 6.3606 m/s, highest g+0.9478", "b0": "45 releases, 8.9112 m/s, highest g+1.1151",
}


def note(text):
	print("NOTE elev_ceiling: %s" % text, flush=True)


def scripts(start):
	"""[(label, events, start height over g or None)]."""
	g = start["g"]

	def y(offset):
		return "%.4f" % (g + offset)

	def primer(h):
		return "liftprimer(forward, back, start=%s);" % y(h)

	bounce = W + "liftprimer(forward, back);liftbounce(back, 10, 0.02, 0.01%s);" + X
	return [
		("c0", W + primer(0.3) + "liftaccel(back, %s);" % y(2.6) + E, 0.3),
		("c5", W + primer(0.3) + "liftaccel(back, %s, ceiling=%s);" % (y(2.6), y(0.5)) + E, 0.3),
		("c7", W + primer(0.3) + "liftaccel(back, %s, ceiling=%s);" % (y(2.6), y(0.7)) + E, 0.3),
		("ch", W + primer(0.3) + "liftaccel(back, %s, ceiling=%s);liftaccel(back, %s, floor=%s);" % (y(1.5), y(0.5), y(2.6), y(1.5)) + E, 0.3),
		("b0", bounce % "", None),
		("bc", bounce % (", ceiling=%s" % y(0.95)), None),
		("sh", W + primer(0.6) + "liftaccel(back, %s, ceiling=%s);waitPH(20);" % (y(2.6), y(0.5)), 0.6),
		("sv", W + primer(0.42) + "liftaccel(back, %s, ceiling=%s);waitPH(20);" % (y(2.6), y(0.43)), 0.42),
		("bs", W + "liftprimer(forward, back);liftbounce(back, 6, 0.02, 0.01, ceiling=%s);waitPH(20);" % y(0.8), None),
	]


def run_lines(label, first):
	load = "start server(%s/single/alife/load) client(localhost)" % "tas_test_elev" if first else "load tas_test_elev"
	return ["@log elev run %s" % label, load, "@wait_script_start", "tas_replayer_stop", "tas_trace elev_%s" % label,
		"tas_replayer_run tas_test_elev_%s" % label, "@wait_script_start", "@wait_script", "tas_replayer_stop", "@wait_frames 5"]


def run_game(h, c, runs, start):
	"""One game start for every run; (result, traces, logs) as elev_common.run_scripts gives them."""
	h.install_appdata_script(c.ANCHOR, c.anchor_text(start))
	lines = ["@timeout %d" % TIMEOUT, "@wait_menu"]
	for index, (label, events, _) in enumerate(runs):
		h.install_appdata_script("tas_test_elev_%s.ltx" % label, c.script(events))
		lines += run_lines(label, index == 0)
	lines += ["@flush", "quit", ""]
	h.install_test(NAME, "\n".join(lines))
	h.write_config(c.config(), NAME)
	labels = [label for label, _, _ in runs]
	for label in labels:
		h.keep_trace("elev_%s" % label, "stale")
	result = h.run_game(60 + 15 * len(runs))
	traces = dict((label, h.keep_trace("elev_%s" % label, NAME)) for label in labels)
	return result, traces, c.logs_by_run(result.log_lines, labels)


def body(records, i):
	return records[i + LAG]["pos.y"] if records and 0 <= i and i + LAG < len(records) else None


def jump_record(records):
	if not records:
		return None
	return next((i for i in range(1, len(records)) if records[i]["mstate_wishful"] & JUMP and not records[i - 1]["mstate_wishful"] & JUMP), None)


def first_at(records, begin, height):
	if begin is None:
		return None
	return next((i for i in range(begin, len(records) - LAG) if body(records, i) >= height), None)


def stage(records, t, target):
	"""{T, R, releases, L, highest} of a liftaccel stage from T to its target."""
	r = first_at(records, t, target) if t is not None else None
	info = {"T": t, "R": r, "releases": 0, "L": None, "highest": None}
	if t is None or r is None:
		return info
	released = [i for i in range(t, r) if not records[i]["mstate_wishful"] & BACK]
	info["releases"] = len(released)
	info["L"] = released[-1] if released else None
	last = (released[-1] if released else t - 1) + 1
	heights = [body(records, i) for i in range(t, last + 1) if body(records, i) is not None]
	info["highest"] = max(heights) if heights else None
	return info


def bounce(records):
	"""{engage, exit, highest, releases, speed} of a bounce run."""
	jump = jump_record(records)
	info = {"engage": None, "exit": None, "highest": None, "releases": None, "speed": None}
	if jump is None:
		return info
	engage = next((i for i in range(jump + 1, len(records)) if records[i]["mstate_wishful"] & BACK), None)
	if engage is None:
		return info
	leave = next((i for i in range(engage, len(records)) if not records[i]["mstate_wishful"] & CROUCH), None)
	info["engage"], info["exit"] = engage, leave
	if leave is None:
		return info
	heights = [body(records, i) for i in range(engage, leave + 1) if body(records, i) is not None]
	info["highest"] = max(heights) if heights else None
	info["releases"] = sum(1 for i in range(engage, leave) if not records[i]["mstate_wishful"] & BACK)
	info["speed"] = -records[leave]["vel.y"]
	return info


def parse_plans(log):
	out = []
	for m in (PLAN.search(x) for x in log):
		if m:
			out.append({"y": float(m.group(1)), "s": float(m.group(2)), "target": float(m.group(3)), "releases": int(m.group(7)),
				"ticks": int(m.group(8)), "ceiling": float(m.group(9)) if m.group(9) is not None else None})
	return out


def parse_reached(log):
	return [{"y": float(m.group(1)), "s": float(m.group(2)), "after": int(m.group(3))} for m in (REACHED.search(x) for x in log) if m]


def lines_with(log, text):
	return [x for x in log if text in x]


def fmt(value, form="%.4f"):
	return form % value if value is not None else "none"


def over(value, g):
	return fmt(value - g if value is not None else None, "g%+.4f")


def run(h, options):
	c = h.scenario_helper("elev_common")
	c.install(h)
	start = c.start_state(h)
	g = start["g"]
	runs = scripts(start)
	labels = [label for label, _, _ in runs]
	result, traces, logs = run_game(h, c, runs, start)
	records = dict((label, tas_lift_fit.load(traces[label])) for label in labels if os.path.isfile(traces[label]))

	def level(offset):
		return float("%.4f" % (g + offset))

	# The liftaccel stages.
	stages = {}
	for label, _, start_h in runs:
		if label not in ("c0", "c5", "c7", "ch"):
			continue
		rec = records.get(label)
		jump = jump_record(rec)
		t = first_at(rec, jump + 1, level(start_h)) if jump is not None else None
		if label == "ch":
			first = stage(rec, t, level(1.5))
			stages["ch"] = [first, stage(rec, first["R"], level(2.6))]
		else:
			stages[label] = [stage(rec, t, level(2.6))]
	plans = dict((label, parse_plans(logs.get(label, []))) for label in labels)
	reached = dict((label, parse_reached(logs.get(label, []))) for label in labels)
	for label in ("c0", "c5", "c7", "ch"):
		note("%s: stages %s; plan lines %s; reached %s; model %s" % (label, ["T %s R %s releases %d L %s highest %s" % (s["T"], s["R"],
			s["releases"], s["L"], over(s["highest"], g)) for s in stages[label]], ["releases=%d ticks=%d ceiling=%s" % (p["releases"],
			p["ticks"], fmt(p["ceiling"])) for p in plans[label]], [(r["after"], r["s"]) for r in reached[label]], MODEL.get(label)))
	checks = []

	# 1. The ceiling holds while liftaccel builds speed.
	parts, ok = [], True
	for label, ceiling in (("c5", 0.5), ("c7", 0.7), ("ch", 0.5)):
		high = stages[label][0]["highest"]
		parts.append("%s %s" % (label, over(high, g)))
		ok = ok and high is not None and stages[label][0]["L"] is not None and high <= level(ceiling) + SLACK
	checks.append((ok, "elev_ceiling: liftaccel keeps the body at or below the ceiling while it builds speed (%s)" % ", ".join(parts)))

	# 2. The ceiling binds.
	high = stages["c0"][0]["highest"]
	checks.append((high is not None and high > g + 0.71, "elev_ceiling: the ceiling binds (c0 highest %s)" % over(high, g)))

	# 3. Planned ticks under a ceiling.
	parts, bad = [], []
	for label, ceiling, count in (("c5", 0.5, 1), ("c7", 0.7, 1), ("ch", 0.5, 2)):
		log = logs.get(label, [])
		p, r = plans[label], reached[label]
		ceiled = [q for q in p if q["ceiling"] is not None]
		parts.append("%s %s/%s" % (label, "+".join(str(x["after"]) for x in r) or "none", "+".join(str(q["ticks"]) for q in p) or "none"))
		problems = lines_with(log, LOST) + lines_with(log, OFF_LAW) + lines_with(log, STOPPED)
		if (len(p) != count or len(r) != count or len(ceiled) != 1 or abs(ceiled[0]["ceiling"] - level(ceiling)) > 1e-4
				or any(abs(r[k]["after"] - p[k]["ticks"]) > 2 for k in range(min(len(p), len(r)))) or problems):
			bad.append("%s plans %d reached %d ceilinged %d other lines %s" % (label, len(p), len(r), len(ceiled), [x.strip() for x in problems]))
	text = "elev_ceiling: liftaccel under a ceiling reaches in its planned ticks (%s)" % ", ".join(parts)
	checks.append((not bad, text if not bad else "%s [%s]" % (text, "; ".join(bad))))

	# 4. liftbounce under a ceiling.
	bounces = dict((label, bounce(records.get(label))) for label in ("b0", "bc"))
	for label in ("b0", "bc"):
		b = bounces[label]
		note("%s: engage %s exit %s highest %s releases %s speed at the exit %s; model %s" % (label, b["engage"], b["exit"], over(b["highest"], g),
			b["releases"], fmt(b["speed"]), MODEL[label]))
	hb, h0 = bounces["bc"]["highest"], bounces["b0"]["highest"]
	ok = hb is not None and h0 is not None and hb <= g + 0.951 and h0 > g + 0.96
	checks.append((ok, "elev_ceiling: liftbounce keeps the body at or below the ceiling (bc %s; b0 %s)" % (over(hb, g), over(h0, g))))

	# 5. The stops.
	bad = []
	for label, line, token in (("sh", AT_START, "liftaccel"), ("sv", AT_START, "liftaccel"), ("bs", BOUNCE_ABOVE, "liftbounce")):
		log = logs.get(label, [])
		reasons, stops = lines_with(log, line), lines_with(log, STOPPED)
		note("%s: %s" % (label, [x.strip() for x in reasons + stops + lines_with(log, FINISHED)]))
		if (len(reasons) != 1 or len(stops) != 1 or STOPPED + token not in stops[0] or lines_with(log, FINISHED)
				or (token == "liftaccel" and plans[label])):
			bad.append("%s reasons %d stops %s finished %d plans %d" % (label, len(reasons), [x.strip() for x in stops],
				len(lines_with(log, FINISHED)), len(plans[label])))
	text = "elev_ceiling: a ceiling that cannot be held stops the script (sh, sv, bs)"
	checks.append((not bad, text if not bad else "%s [%s]" % (text, "; ".join(bad))))

	# 6. The run.
	problems = []
	problem = h.run_problem(result)
	if problem:
		problems.append(problem)
	missing = [label for label in labels if h.trace_records(traces[label]) is None]
	if missing:
		problems.append("no closed trace for %s" % ", ".join(missing))
	text = "elev_ceiling: run finished, %d traces closed" % len(runs)
	checks.append((not problems, text if not problems else "%s: %s" % (text, "; ".join(problems))))
	return checks
