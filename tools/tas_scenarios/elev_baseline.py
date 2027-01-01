"""The user's explicit elevator on the save elevarea (plan 2026-11-21-tas-elevator, Task 1; design section 10).

The save is the user's elevarea.sav, copied as tas_test_elev (elev_common). explicit_lift() builds the user's
pattern (barliftroute.ltx lines 50 to 120: a crouch walk, a release-to-jump wait, the jump, +back and -back
toggled by thin zones just above the apex, a hold up to an exit zone at g + 11.6) around the save's position.
One game start runs it with the waits 10, 13, 16, 19, 22 and 26 (labels w10 to w26) and the wait 16 a second
time (w16b), 420 frames each, one trace per run (ruling S-1). A run is engaged with at least 20 lift ticks and a
largest pos.y above g + 2.

Checks: the lift engages for at least two neighbouring waits; the two-mode law (design section 2 fact 3) holds
on the engaged run of the middle wait (tools/tas_lift_fit.py); two runs of one script are identical (w16, w16b:
proves the run method); the run finished and closed its 7 traces. A NOTE gives the envelope of that run: top
speed, deepest point and height reached (or the height of the first step that breaks the law, "contact").
"""
import os

try:
	from tools import tas_lift_fit
except ImportError:
	import tas_lift_fit

NAME = "elev_baseline"
ORDER = 300

WAITS = (10, 13, 16, 19, 22, 26)
REPEAT = ("w16", "w16b")
FRAMES = 420
MIN_LIFT_TICKS = 20
MIN_RISE = 2.0
TOLERANCE = 1e-3
LAG = 2


def engaged(records, g):
	return len(tas_lift_fit.lift_ticks(records)) >= MIN_LIFT_TICKS and max(r["pos.y"] for r in records) > g + MIN_RISE


def envelope(records, g):
	"""(top speed, deepest, reached, contact) of a lift: over its steps up to the first one that breaks the
	law (contact True), else up to the record before the crouch drop; heights are body heights (pos.y LAG
	records later) minus g, reached is the largest pos.y of the trace minus g without a break."""
	steps = tas_lift_fit.step_residuals(records, lag=LAG)
	broken = next((i for i, dv, dy in steps if dv > TOLERANCE or (dy is not None and dy > TOLERANCE)), None)
	end = broken if broken is not None else (steps[-1][0] + 1 if steps else len(records) - 1)
	first = steps[0][0] if steps else 0
	span = range(first, end + 1)
	top = max(-records[i]["vel.y"] for i in span)
	heights = [records[i + LAG]["pos.y"] - g for i in span if i + LAG < len(records)]
	if broken is not None:
		reached = heights[-1]
	else:
		reached = max(r["pos.y"] for r in records) - g
	return top, min(heights), reached, broken is not None


def run(h, options):
	common = h.scenario_helper("elev_common")
	common.install(h)
	start = common.start_state(h)
	g = start["g"]
	print("NOTE elev_baseline: start level=%s pos=%s yaw=%.6f spot=%.4f,%.4f g=%.6f apex=%.6f apex_ticks=%d rest_speed=%.3g" % (
		start["level"], ",".join("%.3f" % v for v in start["pos"]), start["yaw"], start["spot"][0], start["spot"][1], g,
		start["apex"], start["apex_ticks"], start["rest_speed"]), flush=True)
	scripts = [("w%d" % wait, common.explicit_lift(start, wait)) for wait in WAITS]
	scripts.append(("w16b", common.explicit_lift(start, 16)))
	result, traces, logs = common.run_scripts(h, NAME, scripts, FRAMES, start=start)

	records = {}
	for label, _ in scripts:
		if os.path.isfile(traces[label]):
			records[label] = tas_lift_fit.load(traces[label])
			print("NOTE elev_baseline: %s %s key_delay=%s position_lag=%s" % (label, tas_lift_fit.summary(records[label]),
				tas_lift_fit.key_delay(records[label]), tas_lift_fit.position_lag(records[label])), flush=True)
		else:
			print("NOTE elev_baseline: %s no trace" % label, flush=True)

	checks = []
	hits = [wait for wait in WAITS if "w%d" % wait in records and engaged(records["w%d" % wait], g)]
	neighbours = any(WAITS[i] in hits and WAITS[i + 1] in hits for i in range(len(WAITS) - 1))
	checks.append((neighbours, "elev_baseline: lift engaged for waits [%s]" % ", ".join(str(w) for w in hits)))

	text = "elev_baseline: two-mode law holds (max dv < 1e-3, max dy < 1e-3)"
	middle = "w%d" % hits[len(hits) // 2] if hits else None
	if middle is None:
		checks.append((False, text + " [no engaged run]"))
	else:
		dv, dy = tas_lift_fit.law_residuals(records[middle], lag=LAG)
		ok = dv < TOLERANCE and dy < TOLERANCE
		checks.append((ok, text if ok else "%s [%s: max dv %.6g, max dy %.6g]" % (text, middle, dv, dy)))

	ok, line = h.identical_traces(traces[REPEAT[0]], traces[REPEAT[1]])
	text = "elev_baseline: two runs of one script are identical"
	checks.append((ok, text if ok else "%s: %s (%s, %s)" % (text, line, traces[REPEAT[0]], traces[REPEAT[1]])))

	problems = []
	problem = h.run_problem(result)
	if problem:
		problems.append(problem)
	missing = [label for label, _ in scripts if h.trace_records(traces[label]) is None]
	if missing:
		problems.append("no closed trace for %s" % ", ".join(missing))
	text = "elev_baseline: run finished, 7 traces closed"
	checks.append((not problems, text if not problems else "%s: %s" % (text, "; ".join(problems))))

	if middle is not None:
		top, deepest, reached, contact = envelope(records[middle], g)
		print("NOTE elev_baseline: top speed %.4f m/s, deepest point g+%.4f, %s g+%.4f" % (top, deepest,
			"contact at" if contact else "height reached", reached), flush=True)
	return checks
