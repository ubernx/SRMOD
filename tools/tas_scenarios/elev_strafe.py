"""The strafebot after a lift exit on the save elevarea (plan 2026-11-21-tas-elevator, Task 5; design 8.2).

One game start, one trace per run (elev_common.run_scripts). Heights are world Y (g from the start state).
	H     tas_strafebot 1;tas_strafebot_side 2;
	W     +crouch;+forward;waitPH(60);liftprimer(forward, back);
	HIGH  W liftaccel(back, <g+8>, floor=<g+0.63>, cap=11.5, final=<g+40>);   the fast pass of the solid (elev_accel p)
	LOW   W liftbounce(back, 6, 0.02, 0.01);                                     27 released ticks, exit at about g+0.80
	X     liftexit();-back;+forward;+moveright;

	ha  H HIGH X waitPH(42);tas_strafebot 0;waitPH(2);                    latched regime, the bot on
	hb  H HIGH tas_strafebot 0; X waitPH(44);                              latched regime, straight hold
	la  H LOW X waitPH(27);tas_strafebot 0;waitPH(2);                     free regime, the bot on
	lb  H LOW tas_strafebot 0; X waitPH(29);                               free regime, straight hold
	lc  H LOW tas_strafebot 0; X waitPH(10);tas_strafebot 1;waitPH(19);tas_strafebot 0;   the bot switched on after the exit

The exit sample d of a run is its first record without the crouch bit in mstate after the primer's jump; "n ticks
after the exit" is record d + n; speed is the horizontal speed of the record. The exit on the high runs carries
the latched mcBack of the solid (mstate & 15 is 2, the latched regime: the model yaw follows the camera at once);
the low runs exit with no bit (the free regime: the model yaw follows the camera only by the 45 degree rule).
Distances are taken on the body: Position() lags the body by LAG records, so the body point of record i is the
pos of record i + LAG.
"""
import math
import os

try:
	from tools import tas_lift_fit
except ImportError:
	import tas_lift_fit

NAME = "elev_strafe"
ORDER = 304

MOVE_MASK, JUMP = 15, 128
LAG = 2
REARMED = "[strafebot] rearmed"
MISMATCH = "[strafebot] model yaw mismatch"
SUMMARY = "[strafebot] jump:"
REISSUE = "[tas_lift] uncrouch reissue"
STANDING = "[tas_replayer] liftexit: standing, vy="
LABELS = ("ha", "hb", "la", "lb", "lc")
# The ticks from the exit sample to the tick the script switches the bot off (the waitPH after the exit plus 1):
# the one summary of a run with the bot on counts at most these ticks, so the bot steered nothing in the lift.
SUMMARY_TICKS_MAX = {"ha": 43, "la": 28}
FRAMES = {"ha": 340, "hb": 340, "la": 210, "lb": 210, "lc": 210}
LATCHED_TICKS, LATCHED_GAIN = 40, 1.0
FREE_TICKS, FREE_GAIN = 26, 0.2
# Free-regime numbers re-baselined after the side rule (D7: design 2026-12-04-tas-elevator-optimizations, section 7).
# The runs here use tas_strafebot_side 2, so DecideFree now keeps only policies that turn right. Only la (the free
# regime with the bot on) changed: 3.1506 m/s and 0.4360 m after 26 ticks before, 3.1052 m/s and 0.4320 m after
# (summary peak 3.151 -> 3.105, kicks 26 -> 27). ha, hb, lb and lc are unchanged. FREE_GAIN still holds with margin
# (3.1052 against the straight hold's 2.7868). The re-baselined values are checked within FREE_SPEED_TOL and
# FREE_DIST_TOL (the speed and distance of two neighbouring policies differ by about 0.045 m/s and 0.004 m).
FREE_SPEED_SIDE2 = {"la": (3.1052, 0.4320)}
FREE_SPEED_TOL, FREE_DIST_TOL = 0.005, 0.002
REFERENCE = ("reference model from rest: straight hold 2.78 m/s after 26 ticks and 2.79 after 40; the free regime 3.13 after 26 "
	"and 4.20 after 40 (distance 0.434 against 0.430 m after 26 ticks)")


def note(text):
	print("NOTE elev_strafe: %s" % text, flush=True)


def scripts(start):
	g = start["g"]

	def y(offset):
		return "%.4f" % (g + offset)

	h = "tas_strafebot 1;tas_strafebot_side 2;"
	w = "+crouch;+forward;waitPH(60);liftprimer(forward, back);"
	high = w + "liftaccel(back, %s, floor=%s, cap=11.5, final=%s);" % (y(8), y(0.63), y(40))
	low = w + "liftbounce(back, 6, 0.02, 0.01);"
	x = "liftexit();-back;+forward;+moveright;"
	return [
		("ha", h + high + x + "waitPH(42);tas_strafebot 0;waitPH(2);"),
		("hb", h + high + "tas_strafebot 0;" + x + "waitPH(44);"),
		("la", h + low + x + "waitPH(27);tas_strafebot 0;waitPH(2);"),
		("lb", h + low + "tas_strafebot 0;" + x + "waitPH(29);"),
		("lc", h + low + "tas_strafebot 0;" + x + "waitPH(10);tas_strafebot 1;waitPH(19);tas_strafebot 0;"),
	]


def jump_sample(records):
	"""The first record that gains the jump bit in mstate_wishful (the primer's jump), or None."""
	for i in range(1, len(records)):
		if records[i]["mstate_wishful"] & JUMP and not records[i - 1]["mstate_wishful"] & JUMP:
			return i
	return None


def exit_sample(records):
	"""(jump, d): the primer's jump sample and the first record after it without the crouch bit; None when missing."""
	if not records:
		return None, None
	j = jump_sample(records)
	if j is None:
		return None, None
	return j, tas_lift_fit.crouch_drop_index(records, j)


def speed(records, i):
	if records is None or i is None or i >= len(records):
		return None
	r = records[i]
	return math.hypot(r["vel.x"], r["vel.z"])


def airborne(records, i):
	return records is not None and i is not None and i < len(records) and bool(records[i]["airborne"])


def body_distance(records, d, n):
	"""The horizontal distance of the body from the exit sample d to d + n, or None past the trace."""
	if records is None or d is None or d + n + LAG >= len(records):
		return None
	a, b = records[d + LAG], records[d + n + LAG]
	return math.hypot(b["pos.x"] - a["pos.x"], b["pos.z"] - a["pos.z"])


def fmt(value, spec="%.4f"):
	return spec % value if value is not None else "None"


def standing_vy(line):
	try:
		return float(line.split(STANDING, 1)[1].split()[0].rstrip(","))
	except (IndexError, ValueError):
		return None


def summary_tick_count(line):
	"""The ticks of a "[strafebot] jump:" line, or None."""
	parts = line.split()
	for i in range(len(parts) - 1):
		if parts[i] == "ticks":
			try:
				return int(parts[i + 1])
			except ValueError:
				return None
	return None


def lines_with(log, text):
	return [x for x in log if text in x]


def run(h, options):
	c = h.scenario_helper("elev_common")
	c.install(h)
	start = c.start_state(h)
	g = start["g"]
	runs = scripts(start)
	result, traces, logs = c.run_scripts(h, NAME, runs, FRAMES, start=start)
	records, exits = {}, {}
	for label in LABELS:
		if os.path.isfile(traces[label]):
			records[label] = tas_lift_fit.load(traces[label]) or None
		r = records.get(label)
		exits[label] = exit_sample(r)
		j, d = exits[label]
		if not r:
			note("%s no trace" % label)
			continue
		note("%s records=%d jump=%s exit d=%s exit height g%s bits at d %s rearmed %d summaries %d" % (label, len(r), j, d,
			fmt(r[d + LAG]["pos.y"] - g if d is not None and d + LAG < len(r) else None, "%+.4f"),
			r[d]["mstate"] & MOVE_MASK if d is not None else None, len(lines_with(logs.get(label, []), REARMED)),
			len(lines_with(logs.get(label, []), SUMMARY))))
	checks = []

	def rec(label):
		return records.get(label)

	def d_of(label):
		return exits[label][1]

	# The bot never writes the yaw during the lift.
	bad = []
	for label in ("ha", "la"):
		r, (j, d) = rec(label), exits[label]
		if not r or j is None or d is None:
			bad.append("%s no jump or exit sample" % label)
			continue
		yaws = set(r[i]["yaw"] for i in range(j, d + 1))
		if len(yaws) != 1:
			bad.append("%s %d yaws between %d and %d" % (label, len(yaws), j, d))
	summary_ticks = {}
	for label in ("ha", "la"):
		lines = lines_with(logs.get(label, []), SUMMARY)
		ticks = summary_tick_count(lines[0]) if len(lines) == 1 else None
		summary_ticks[label] = ticks
		if ticks is None or ticks > SUMMARY_TICKS_MAX[label]:
			bad.append("%s %d summary lines, ticks %s (at most %d)" % (label, len(lines), ticks, SUMMARY_TICKS_MAX[label]))
	text = "elev_strafe: bot idle during the lift (yaw constant from the jump to the exit: ha, la) (summary ticks ha %s, la %s)" % (
		summary_ticks["ha"], summary_ticks["la"])
	checks.append((not bad, text if not bad else "%s [%s]" % (text, "; ".join(bad))))

	# One re-arm at liftexit() with the bot on, none with it off; the bits show the regime.
	counts = dict((label, len(lines_with(logs.get(label, []), REARMED))) for label in LABELS)
	bits = dict((label, rec(label)[d_of(label)]["mstate"] & MOVE_MASK if rec(label) and d_of(label) is not None else None)
		for label in LABELS)
	ok = (counts["ha"] == 1 and counts["la"] == 1 and counts["hb"] == 0 and counts["lb"] == 0 and counts["lc"] == 0
		and bits["ha"] not in (None, 0) and bits["la"] == 0)
	text = "elev_strafe: re-armed once at liftexit (ha with bits %s, la with bits %s; none with the bot off)" % (bits["ha"], bits["la"])
	checks.append((ok, text if ok else "%s [rearmed lines %s; bits at d %s]" % (text,
		", ".join("%s %d" % (label, counts[label]) for label in LABELS), ", ".join("%s %s" % (label, bits[label]) for label in LABELS))))

	def compare(bot, hold, n, gain, regime):
		rb, rh, db, dh = rec(bot), rec(hold), d_of(bot), d_of(hold)
		ib = db + n if db is not None else None
		ih = dh + n if dh is not None else None
		a, b = speed(rb, ib), speed(rh, ih)
		air = airborne(rb, ib) and airborne(rh, ih)
		ok = a is not None and b is not None and air and a >= b + gain
		text = "elev_strafe: bot steers after liftexit %s (speed %s m/s, straight hold %s m/s, %d ticks)" % (regime, fmt(a), fmt(b), n)
		return ok, text if ok else "%s [airborne %s/%s, wanted a gain of %.1f]" % (text, airborne(rb, ib), airborne(rh, ih), gain)

	checks.append(compare("ha", "hb", LATCHED_TICKS, LATCHED_GAIN, "with a latched bit"))
	ok, text = compare("la", "lb", FREE_TICKS, FREE_GAIN, "without bits")
	r, d = rec("la"), d_of("la")
	turned = bool(r) and d is not None and any(r[i]["yaw"] != r[d]["yaw"] for i in range(d + 1, len(r)))
	if not turned:
		ok, text = False, text + " [the yaw of la does not change after the exit]"
	checks.append((ok, text))

	# No model yaw mismatch; one summary line after the exit in ha and la.
	mismatch = dict((label, len(lines_with(logs.get(label, []), MISMATCH))) for label in LABELS)

	def summaries_after_exit(label):
		log = logs.get(label, [])
		at = next((i for i, x in enumerate(log) if STANDING in x), None)
		return lines_with(log[at + 1:], SUMMARY) if at is not None else []

	after = dict((label, summaries_after_exit(label)) for label in ("ha", "la"))
	ok = not any(mismatch.values()) and len(after["ha"]) == 1 and len(after["la"]) == 1
	text = "elev_strafe: no model yaw mismatch"
	checks.append((ok, text if ok else "%s [mismatch lines %s; summaries after the exit ha %d, la %d]" % (text,
		", ".join("%s %d" % (label, mismatch[label]) for label in LABELS), len(after["ha"]), len(after["la"]))))

	# The bot switched on after the exit of a run without the bot is not re-armed.
	r, d = rec("lc"), d_of("lc")
	constant = bool(r) and d is not None and len(set(x["yaw"] for x in r[d:])) == 1
	ok = counts["lc"] == 0 and constant
	text = "elev_strafe: no re-arm is left over while the bot is off (lc: no rearmed line, yaw constant)"
	checks.append((ok, text if ok else "%s [rearmed lines %d, yaw constant %s]" % (text, counts["lc"], constant)))
	if rec("lb") and rec("lc"):
		same, line = h.identical_traces(traces["lb"], traces["lc"])
		note("traces of lb and lc are %s: %s" % ("identical" if same else "not identical", line))
	else:
		note("traces of lb and lc: a trace is missing")

	# Every liftexit() stands (the check of elev_lift).
	bad = []
	for label in LABELS:
		log = logs.get(label, [])
		reissue = lines_with(log, REISSUE)
		standing = lines_with(log, STANDING)
		vy = standing_vy(standing[0]) if len(standing) == 1 else None
		if len(reissue) != 1 or not reissue[0].rstrip().endswith("stood=1") or vy is None or abs(vy) > 0.01:
			bad.append("%s reissue %d (%s) standing %d vy %s" % (label, len(reissue), ", ".join(x.rstrip()[-7:] for x in reissue),
				len(standing), vy))
	text = "elev_strafe: every liftexit() stands (one reissue with stood=1, |vy| <= 0.01: %s)" % ", ".join(LABELS)
	checks.append((not bad, text if not bad else "%s [%s]" % (text, "; ".join(bad))))

	# Numbers for the report and the manual.
	for label, ticks in (("ha", (20, 26, 30, 40)), ("hb", (20, 26, 30, 40)), ("la", (20, 26, 30, 40)), ("lb", (20, 26, 30, 40))):
		r, d = rec(label), d_of(label)
		parts = []
		for n in ticks:
			i = d + n if d is not None else None
			parts.append("%d: %s m/s %s m%s" % (n, fmt(speed(r, i)), fmt(body_distance(r, d, n)), "" if airborne(r, i) else " (ground)"))
		note("%s after the exit: %s" % (label, "; ".join(parts)))
	for bot, hold, ticks in (("ha", "hb", (30, 40)), ("la", "lb", (20, 26))):
		for n in ticks:
			note("distance from the exit point after %d ticks: %s %s m, %s %s m" % (n, bot, fmt(body_distance(rec(bot), d_of(bot), n)),
				hold, fmt(body_distance(rec(hold), d_of(hold), n))))
	for label in ("la", "lb"):
		r, d = rec(label), d_of(label)
		if r and d is not None:
			note("%s speeds per tick from the exit: %s" % (label, " ".join("%.3f%s" % (speed(r, i), "" if r[i]["airborne"] else "g")
				for i in range(d, min(len(r), d + 31)))))
	for label in ("ha", "la"):
		r, d = rec(label), d_of(label)
		if r and d is not None:
			note("%s camera yaw at the exit %.5f, written on its first five ticks: %s; at the last record %.5f" % (label, r[d]["yaw"],
				" ".join("%.5f" % r[i]["yaw"] for i in range(d + 1, min(len(r), d + 6))), r[-1]["yaw"]))
	for label in ("ha", "la"):
		for line in lines_with(logs.get(label, []), SUMMARY):
			note("%s summary: %s" % (label, line.strip()))
	note(REFERENCE)
	for label, (v, dist) in sorted(FREE_SPEED_SIDE2.items()):
		r, d = rec(label), d_of(label)
		i = d + FREE_TICKS if d is not None else None
		got_v, got_dist = speed(r, i), body_distance(r, d, FREE_TICKS)
		ok = got_v is not None and got_dist is not None and abs(got_v - v) <= FREE_SPEED_TOL and abs(got_dist - dist) <= FREE_DIST_TOL
		checks.append((ok, "elev_strafe: %s after %d ticks on the D7 baseline %.4f m/s (+-%g) %.4f m (+-%g): %s m/s %s m" % (label,
			FREE_TICKS, v, FREE_SPEED_TOL, dist, FREE_DIST_TOL, fmt(got_v), fmt(got_dist))))

	problems = []
	problem = h.run_problem(result)
	if problem:
		problems.append(problem)
	missing = [label for label in LABELS if h.trace_records(traces[label]) is None]
	if missing:
		problems.append("no closed trace for %s" % ", ".join(missing))
	empty = [label for label in LABELS if not rec(label)]
	if empty:
		problems.append("no records in %s" % ", ".join(empty))
	text = "elev_strafe: run finished, %d traces closed" % len(LABELS)
	checks.append((not problems, text if not problems else "%s: %s" % (text, "; ".join(problems))))
	return checks
