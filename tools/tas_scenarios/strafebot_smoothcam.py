"""The smooth camera of tas_strafebot_smoothcam (design 2026-11-28-strafebot-smoothcam, "Tests": the harness scenario).

One game start on the save elevarea (Cordon, headless; elev_common: the copy tas_test_elev, its anchor script and the
cached start state). Five runs, each from a load of the save, with its own trace. First the same steered jump runs
three times (JUMP_EVENTS):

	off    tas_strafebot_smoothcam 0
	on     tas_strafebot_smoothcam 1, tas_strafebot_smoothcam_fadetime FADE_MS
	fade0  tas_strafebot_smoothcam 1, tas_strafebot_smoothcam_fadetime 0 (the view switches at the landing)

Then a bunny-hop chain of three steered jumps on open ground runs twice, as the play test of 2026-11-29 did: the actor
is placed with "@move_to CHAIN_MOVE_TO" (a field of about 35 m x 12 m) before the script (CHAIN_EVENTS: yaw 0, pitch 0,
a run-up with W+D, then three jumps, each pressed CHAIN_WAIT updates after the first ground update of the previous
landing (ground() returns there), the smallest wait the landing lockout accepts):

	chain      tas_strafebot_smoothcam 1, tas_strafebot_smoothcam_fadetime FADE_MS
	chain_off  tas_strafebot_smoothcam 0

All five runs have tas_strafebot 1 and tas_strafebot_debug 1 (in the script and in the console) and cam_inert 0. Within
each group only tas_strafebot_smoothcam and tas_strafebot_smoothcam_fadetime, set in the console before the script
starts, differ. Screenshots sc_<i> (on) and sc_off_<i> (off) are taken at the frames SHOT_FRAMES after the script
start, in the steered part of the flight; they are kept as PNG in <OUT_DIR>/screenshots.

The smooth camera (StrafeSmoothCam.h) looks where the actor flies: the bot's first write engages the view at the yaw
the bot found (yaw_before), then on every update the target is the heading atan2(vel.x, vel.z) of the horizontal
velocity (kept below MIN_SPEED) and the view h follows it with a critically damped filter, w = KSETTLE / FOLLOW_S, run
over dt in the same update as the target change. The filter is linear in the unwrapped target, so with the target
steps J_k (J_0 = target - yaw_before at the engage, then the per-update changes of the target) the view after update
n is h_n = yaw_before + sum_k J_k u(n - k), u(L) = 1 - (1 + w t) e^(-w t) at t = (L + 1) dt (u(L < 0) = 0). The drawn
yaw is the "view" of a smoothcam line; it also carries the camera effectors (the jump effector, about 0.02 rad over a
jump), which reach the view as they reach the real camera: their part of a line is eff = wrap(yaw - cam), cam the
actor camera yaw of the trace record of that frame, so view - eff is h. The targets are taken from the trace (vel, and
the speed for MIN_SPEED); the records are matched to the frames by the frame-record shift that best matches the line
yaws to cam (one record per frame in lockstep 1). The trace samples the velocity at another point of the frame than
the strafebot snapshot, so every bound below also holds when the true target sequence is the trace's shifted by one
frame either way.

Bounds, all from the model and the measured heading steps (none is fitted to a run), by the triangle inequality over
the steps:
- the follow error at frame n: |h_n - target_n| <= L(n) = sum_k |J_k| (1 - u(n - k - 1)), k up to n + 1 (the newest
  one or two steps count in full: the one-frame shift); for a steadily turning target this is the 2 R / w lag of a
  critically damped filter (R the heading rate) plus the decaying engage error, printed as REF next to it;
- the per-frame change of h: |h_n - h_(n-1)| <= B1(n) = sum_k |J_k| max(du(n-k-1), du(n-k), du(n-k+1)),
  du(L) = u(L) - u(L-1), plus the effector part's own change for the drawn yaw;
LOG_SLACK covers the 4-decimal rounding of the log (and the float tracker against the double model).

Checks:
- the traces of off, on and fade0 are identical, and so are chain and chain_off (display only);
- each jump run logs at least one "[strafebot] jump:" summary, each chain run CHAIN_JUMPS;
- off and chain_off log no "[strafebot] smoothcam" line;
- on, fade0 and chain: every line has |wrap(view - yaw - offset)| <= OFFSET_TOLERANCE (the sign and axis of the turn
  in device.cpp); the lines run without a gap from the first bot write to their end (in the chain through all hops);
  from FOLLOW_S after the start of a hop (its first airborne record less the one record the airborne flag lags) on,
  on every line frame with a horizontal speed of at least MIN_SPEED, |wrap(view - eff - heading)| <= L(n) + LOG_SLACK;
  on every line frame the drawn yaw's change is within B1 + the effector change + LOG_SLACK (the engage frame against
  yaw_before), while the real yaw jumps by more than YAW_JUMP rad on some frame;
- on and chain: the view stays for the fade time of ground time after the last landing: the landing frame is the frame
  of the first line after the last jump summary (the bot stops on the landing update, still reported airborne), its
  next update is the hold's time 0, so the last line is exactly FADE_MS / TICK_MS frames after the landing frame (the
  trace's first ground record after the last airborne one is printed next to it);
- fade0: lines during the hop and none from the landing on: no line after the last jump summary, and the last line
  comes right after a bot write ("[strafebot] tick" line).
"""
import math
import os
import re

try:
	from tools import tas_trace_jump
except ImportError:
	import tas_trace_jump

NAME = "strafebot_smoothcam"
ORDER = 313

FADE_MS = 500
LABELS = ("off", "on", "fade0", "chain", "chain_off")
SMOOTHCAM = {"off": "0", "on": "1", "fade0": "1", "chain": "1", "chain_off": "0"}
FADETIME = {"off": "0", "on": str(FADE_MS), "fade0": "0", "chain": str(FADE_MS), "chain_off": "0"}
SHOT_LABELS = ("off", "on")
# The run-up (60 ticks: a jump right after the load is refused by the landing lockout), the jump, then W+D held
# through the flight and the landing. The bot values are also set in the script, as elev_strafe does.
JUMP_EVENTS = ("tas_strafebot 1;tas_strafebot_debug 1;-autosprint;+forward;+moveright;waitPH(60);jump;waitPH(150);-forward;"
	"-moveright;waitPH(5);")
FRAMES = 260
# The bunny-hop chain of the play test (2026-11-29): the open field near the save, yaw 0 and pitch 0, a run-up, then
# three jumps, each pressed CHAIN_WAIT updates after the first ground update of the landing (the smallest wait the
# landing lockout accepts).
CHAIN_LABELS = ("chain", "chain_off")
CHAIN_MOVE_TO = "-140 -3.85 -85"
CHAIN_WAIT = 29
CHAIN_EVENTS = ("tas_strafebot 1;tas_strafebot_debug 1;yaw(0);pitch(0);-autosprint;+forward;+moveright;waitPH(60);"
	+ ("jump;airborne();ground();waitPH(%d);" % CHAIN_WAIT) * 2 + "jump;airborne();ground();waitPH(100);-forward;-moveright;"
	"waitPH(5);")
CHAIN_FRAMES = 560
CHAIN_JUMPS = 3
SHOT_FRAMES = (75, 90, 105)
SUMMARY = "[strafebot] jump:"
TICK_LINE = "[strafebot] tick "
SMOOTH_LINE = re.compile(r"\[strafebot\] smoothcam frame (\d+) yaw (-?[\d.]+) view (-?[\d.]+) offset (-?[\d.]+)")
TICK_MS = 10
# The filter of StrafeSmoothCam.h.
KSETTLE = 6.6384
FOLLOW_S = 0.10
MIN_SPEED = 0.5
# The log rounds yaw, view and offset to 4 decimals (0.5e-4 each): view - eff = view - yaw + cam is off by at most 1e-4,
# a first difference of it by 2e-4. Plus a hair for the float tracker against the double model.
LOG_SLACK = 3e-4
OFFSET_TOLERANCE = 1e-3
YAW_JUMP = 0.05


def note(text):
	print("NOTE %s: %s" % (NAME, text), flush=True)


def shot_names(label):
	return ["sc_%d" % i if label == "on" else "sc_off_%d" % i for i in range(len(SHOT_FRAMES))]


def run_lines(c, label, first):
	"""The test lines of one run: the load, the console values, the script with its trace, the screenshots. The chain
	runs place the actor on the open field first and run their own script."""
	load = "start server(%s/single/alife/load) client(localhost)" % c.SAVE if first else "load %s" % c.SAVE
	chain = label in CHAIN_LABELS
	lines = ["@log elev run %s" % label, load, "@wait_script_start", "tas_replayer_stop"]
	if chain:
		lines += ["@move_to %s" % CHAIN_MOVE_TO, "@wait_frames 40"]
	lines += ["tas_strafebot 1", "tas_strafebot_debug 1", "tas_strafebot_smoothcam %s" % SMOOTHCAM[label],
		"tas_strafebot_smoothcam_fadetime %s" % FADETIME[label], "cam_inert 0",
		"tas_trace elev_%s" % label, "tas_replayer_run %s" % ("tas_test_elev_chain" if chain else "tas_test_elev_sc"),
		"@wait_script_start"]
	waited = 0
	for frame, shot in zip(SHOT_FRAMES, shot_names(label) if label in SHOT_LABELS else []):
		lines += ["@wait_frames %d" % (frame - waited), "tas_editor_ui screenshot %s" % shot]
		waited = frame
	lines += ["@wait_frames %d" % ((CHAIN_FRAMES if chain else FRAMES) - waited), "tas_replayer_stop", "tas_strafebot_smoothcam 0",
		"tas_strafebot_smoothcam_fadetime 0", "tas_strafebot 0", "tas_strafebot_debug 0", "@wait_frames 5"]
	return lines


def wrap(a):
	"""The angle wrapped into (-pi, pi]."""
	return math.atan2(math.sin(a), math.cos(a))


def unit_step(lag, w, dt):
	"""The part of a unit target step that the view shows lag frames after the frame of the step (u above)."""
	if lag < 0:
		return 0.0
	t = (lag + 1) * dt
	return 1.0 - (1.0 + w * t) * math.exp(-w * t)


def parse_events(log):
	"""The run's log as events in log order: ("line", frame, yaw, view, offset), ("tick",), ("summary",)."""
	out = []
	for x in log:
		m = SMOOTH_LINE.search(x)
		if m:
			out.append(("line", int(m.group(1)), float(m.group(2)), float(m.group(3)), float(m.group(4))))
		elif TICK_LINE in x:
			out.append(("tick",))
		elif SUMMARY in x:
			out.append(("summary",))
	return out


def smooth_lines(log):
	return [e[1:] for e in parse_events(log) if e[0] == "line"]


def analyze(label, log, trace):
	"""The checks of one smoothcam run: a list of (ok, text)."""
	checks = []
	events = parse_events(log)
	lines = [e[1:] for e in events if e[0] == "line"]
	by_frame = dict((x[0], x) for x in lines)
	try:
		records = tas_trace_jump.parse_trace(trace)[1]
	except (OSError, ValueError):
		records = []
	if not lines or len(records) < 3:
		checks.append((False, "%s: %s smooth view (smoothcam lines %d, trace records %d)" % (NAME, label, len(lines),
			len(records))))
		return checks
	cams = [wrap(r["yaw"]) for r in records]

	# The sign and axis of the turn.
	sign_error = max(abs(wrap(x[2] - x[1] - x[3])) for x in lines)
	checks.append((sign_error <= OFFSET_TOLERANCE, "%s: %s view - yaw - offset at most %.5f rad on every line, at most %g"
		% (NAME, label, sign_error, OFFSET_TOLERANCE)))

	# No gap: one line per frame from the first to the last.
	gaps = [lines[i][0] for i in range(1, len(lines)) if lines[i][0] != lines[i - 1][0] + 1]
	checks.append((not gaps, "%s: %s %d lines, frames %d to %d, without a gap (gaps before frames %s)"
		% (NAME, label, len(lines), lines[0][0], lines[-1][0], gaps[:5] or "none")))

	# The frame-record shift: record index = frame - shift, chosen so that the line yaws match cam best over the lines
	# the trace covers (the first line must be covered, and the frame before it for yaw_before).
	best = None
	for shift in range(lines[0][0] - len(cams) + 1, lines[0][0]):
		pairs = [(x[1], cams[x[0] - shift]) for x in lines if 0 <= x[0] - shift < len(cams)]
		if len(pairs) * 2 < len(lines):
			continue
		err = max(abs(wrap(a - b)) for a, b in pairs)
		if best is None or err < best[0]:
			best = (err, shift)
	if best is None:
		checks.append((False, "%s: %s smooth view (no frame-record shift covers the lines)" % (NAME, label)))
		return checks
	match_err, shift = best
	dt = TICK_MS / 1000.0
	w = KSETTLE / FOLLOW_S
	engage = lines[0][0]
	# The targets per frame from the engage on, as the tracker takes them: the heading where the speed is at least
	# MIN_SPEED, else the previous target (at the engage: yaw_before).
	yaw_before = cams[engage - 1 - shift]
	frames = list(range(engage, shift + len(records)))
	target, speed, J = [], [], []
	prev = yaw_before
	for f in frames:
		r = records[f - shift]
		s = math.hypot(r["vel.x"], r["vel.z"])
		t = wrap(math.atan2(r["vel.x"], r["vel.z"])) if s >= MIN_SPEED else prev
		J.append(wrap(t - prev))
		target.append(t)
		speed.append(s)
		prev = t
	n_frames = len(frames)
	J.append(0.0)	# the step after the last record is unknown and taken as none

	def lag_bound(i):
		return sum(abs(J[k]) * (1.0 - unit_step(i - k - 1, w, dt)) for k in range(min(i + 2, len(J))))

	def du(lag):
		return unit_step(lag, w, dt) - unit_step(lag - 1, w, dt)

	def change_bound(i):
		return sum(abs(J[k]) * max(du(i - k - 1), du(i - k), du(i - k + 1)) for k in range(min(i + 2, len(J))))

	# The hop starts: the first airborne record of each airborne run less the one record the flag lags.
	hop_starts = [i - 1 for i in range(1, len(records)) if records[i]["airborne"] and not records[i - 1]["airborne"]]
	hop_starts = [i + shift for i in hop_starts]
	settle = int(round(FOLLOW_S * 1000 / TICK_MS))

	def in_settle(f):
		return any(0 <= f - s < settle for s in hop_starts) or f - engage < settle

	# The follow error.
	worst = None	# (margin, frame, error, bound)
	checked = 0
	ok_follow = True
	max_rate = 0.0
	for i, f in enumerate(frames):
		if f not in by_frame:
			continue
		if i > 0:
			max_rate = max(max_rate, abs(J[i]) / dt)
		if speed[i] < MIN_SPEED or in_settle(f):
			continue
		x = by_frame[f]
		h = x[2] - wrap(x[1] - cams[f - shift])
		err = abs(wrap(h - target[i]))
		bound = lag_bound(i) + LOG_SLACK
		checked += 1
		if err > bound:
			ok_follow = False
		if worst is None or bound - err < worst[0]:
			worst = (bound - err, f, err, bound)
	ref = 2.0 * max_rate / w
	largest_err = max((abs(wrap(by_frame[f][2] - wrap(by_frame[f][1] - cams[f - shift]) - target[i]))
		for i, f in enumerate(frames) if f in by_frame and speed[i] >= MIN_SPEED and not in_settle(f)), default=0.0)
	checks.append((ok_follow and checked > 0, "%s: %s view follows the flight heading: %d line frames checked (speed >= %g, "
		"from %d ms after a hop start), largest |view - eff - heading| %.5f rad; within L(n) + %g on every frame (worst "
		"margin %.5f at frame %s: %.5f vs %.5f); REF 2 R / w = %.5f at the largest measured heading rate R %.3f rad/s"
		% (NAME, label, checked, MIN_SPEED, settle * TICK_MS, largest_err, LOG_SLACK, worst[0] if worst else 0.0,
		worst[1] if worst else None, worst[2] if worst else 0.0, worst[3] if worst else 0.0, ref, max_rate)))

	# The per-frame change of the drawn yaw: the engage frame against yaw_before, then frame to frame.
	ok_change = True
	worst = None
	max_change = 0.0
	for i, f in enumerate(frames):
		if f not in by_frame:
			continue
		x = by_frame[f]
		if i == 0:
			change = abs(wrap(x[2] - wrap(x[1] - cams[f - shift]) - yaw_before))
			extra = 0.0
		elif f - 1 in by_frame:
			p = by_frame[f - 1]
			change = abs(wrap(x[2] - p[2]))
			extra = abs(wrap(wrap(x[1] - cams[f - shift]) - wrap(p[1] - cams[f - 1 - shift])))
		else:
			continue
		bound = change_bound(i) + extra + LOG_SLACK
		max_change = max(max_change, change)
		if change > bound:
			ok_change = False
		if worst is None or bound - change < worst[0]:
			worst = (bound - change, f, change, bound)
	real_jump = max(abs(wrap(cams[f - shift] - cams[f - 1 - shift])) for f in frames if f - 1 - shift >= 0)
	checks.append((ok_change and real_jump > YAW_JUMP, "%s: %s drawn yaw's per-frame change within B1 + effector change + "
		"%g on every frame, within the filter bound (largest %.5f rad; worst margin %.5f at frame %s: %.5f vs %.5f); the real yaw jumps by "
		"up to %.4f rad, more than %g" % (NAME, label, LOG_SLACK, max_change, worst[0] if worst else 0.0,
		worst[1] if worst else None, worst[2] if worst else 0.0, worst[3] if worst else 0.0, real_jump, YAW_JUMP)))

	# The swing of the drawn yaw over each ground phase and over the engage (a NOTE: the filter bound above only bounds
	# the view against the measured headings, so it passes a fast pan at every landing). A ground phase runs from the
	# first record on the ground after an airborne run to the next airborne record (the airborne flag lags by one
	# record); its swing is the largest |drawn yaw - drawn yaw at the phase start|, and the hop heading is the target of
	# the last airborne record before it.
	phases = []
	i = 1
	while i < len(records):
		if records[i - 1]["airborne"] and not records[i]["airborne"]:
			j = i
			while j < len(records) and not records[j]["airborne"]:
				j += 1
			phases.append((i, j))
			i = j
		else:
			i += 1
	swings = []
	for a, e in phases:
		fs = [k + shift for k in range(a, e) if k + shift in by_frame]
		if not fs or a - 1 + shift not in frames:
			continue
		v0 = by_frame[fs[0]][2]
		hop_heading = target[frames.index(a - 1 + shift)]
		swing = max(abs(wrap(by_frame[f][2] - v0)) for f in fs)
		off = max(abs(wrap(by_frame[f][2] - hop_heading)) for f in fs)
		swings.append("frames %d-%d swing %.3f rad, off hop heading up to %.3f" % (fs[0], fs[-1], swing, off))
	eng = [f for f in range(engage, engage + settle + 1) if f in by_frame]
	eng_swing = max((abs(wrap(by_frame[f][2] - yaw_before)) for f in eng), default=0.0)
	note("%s: drawn yaw swing over the engage (%d frames) %.3f rad; over the ground phases: %s"
		% (label, len(eng), eng_swing, "; ".join(swings) or "none in the lines"))

	note("%s: record shift %d (line yaw vs cam at most %.4f rad, the effectors); engage at frame %d from yaw %.4f to "
		"heading %.4f; hop starts at frames %s; trace covers frames up to %d" % (label, shift, match_err, engage, yaw_before,
		target[0] if target else float("nan"), hop_starts, shift + len(records) - 1))

	# The end of the smooth view.
	summary_at = [i for i, e in enumerate(events) if e[0] == "summary"]
	if FADETIME[label] == "0":
		after = [e for e in events[summary_at[-1]:] if e[0] == "line"] if summary_at else lines
		before_last = None
		last_line = max(i for i, e in enumerate(events) if e[0] == "line")
		for e in reversed(events[:last_line]):
			if e[0] != "line":
				before_last = e[0]
				break
		checks.append((bool(summary_at) and not after and before_last == "tick", "%s: %s lines during the hop, none from "
			"the landing on (%d lines after the last jump summary; the last line follows a %s line)"
			% (NAME, label, len(after), before_last)))
	else:
		landing = next((e[1] for e in events[summary_at[-1]:] if e[0] == "line"), None) if summary_at else None
		expect = landing + FADE_MS // TICK_MS if landing is not None else None
		last_air = max((i for i, r in enumerate(records) if r["airborne"]), default=None)
		ground0 = last_air + 1 + shift if last_air is not None and last_air + 1 < len(records) else None
		checks.append((expect is not None and lines[-1][0] == expect, "%s: %s the view stays %d ms of ground time after "
			"the last landing: landing frame %s (first line after the last jump summary), time 0 the next frame, last line "
			"%d, expected %s (trace: first ground record after the last airborne one at frame %s)"
			% (NAME, label, FADE_MS, landing, lines[-1][0], expect, ground0)))
	return checks


def run(h, options):
	c = h.scenario_helper("elev_common")
	c.install(h)
	start = c.start_state(h)
	h.install_appdata_script(c.ANCHOR, c.anchor_text(start))
	h.install_appdata_script("tas_test_elev_sc.ltx", c.script(JUMP_EVENTS))
	h.install_appdata_script("tas_test_elev_chain.ltx", c.script(CHAIN_EVENTS))
	for label in SHOT_LABELS:
		for shot in shot_names(label):
			h.remove_file(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot))
	lines = ["@timeout 500", "@wait_menu"]
	for index, label in enumerate(LABELS):
		lines += run_lines(c, label, index == 0)
	lines += ["@flush", "quit", ""]
	h.install_test(NAME, "\n".join(lines))
	h.write_config(c.config(), NAME)
	for label in LABELS:
		h.keep_trace("elev_%s" % label, "stale")
	result = h.run_game(400)
	traces = dict((label, h.keep_trace("elev_%s" % label, NAME)) for label in LABELS)
	logs = c.logs_by_run(result.log_lines, LABELS)
	checks = []

	# The traces are identical: the smooth camera and its fade time are display only.
	for a, b in (("off", "on"), ("off", "fade0"), ("chain_off", "chain")):
		same, line = h.identical_traces(traces[a], traces[b])
		checks.append((same, "%s: traces of %s (smoothcam %s, fadetime %s) and %s (smoothcam %s, fadetime %s) identical (%s)"
			% (NAME, a, SMOOTHCAM[a], FADETIME[a], b, SMOOTHCAM[b], FADETIME[b], line)))

	# The jump summaries.
	summaries = dict((label, [x for x in logs.get(label, []) if SUMMARY in x]) for label in LABELS)
	for label in LABELS:
		for x in summaries[label]:
			note("%s summary: %s" % (label, x.strip()))
	ok = all(summaries[label] for label in ("off", "on", "fade0"))
	checks.append((ok, "%s: a jump summary per jump run (off %d, on %d, fade0 %d)" % (NAME, len(summaries["off"]),
		len(summaries["on"]), len(summaries["fade0"]))))
	ok = all(len(summaries[label]) == CHAIN_JUMPS for label in CHAIN_LABELS)
	checks.append((ok, "%s: %d jump summaries in each chain run (chain %d, chain_off %d)" % (NAME, CHAIN_JUMPS,
		len(summaries["chain"]), len(summaries["chain_off"]))))

	# No smoothcam line without the variable.
	for label in ("off", "chain_off"):
		n = len(smooth_lines(logs.get(label, [])))
		checks.append((n == 0, "%s: no smoothcam line in %s (smoothcam %s; %d lines)" % (NAME, label, SMOOTHCAM[label], n)))

	# The smooth view on the jump, with the fade time 0 and on the chain.
	for label in ("on", "fade0", "chain"):
		checks += analyze(label, logs.get(label, []), traces[label])

	# The screenshots, kept as PNG.
	kept, missing = [], []
	for label in SHOT_LABELS:
		for shot in shot_names(label):
			source = os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot)
			image = h.load_image(source) if os.path.isfile(source) else None
			if image is None:
				missing.append(shot)
				continue
			target = os.path.join(h.OUT_DIR, "screenshots", "%s.png" % shot)
			h.write_png(image, target)
			kept.append(target)
			h.remove_file(source)
	for path in kept:
		note("screenshot %s" % path)
	if missing:
		note("no screenshot %s" % ", ".join(missing))

	problems = []
	problem = h.run_problem(result)
	if problem:
		problems.append(problem)
	missing_traces = [label for label in LABELS if h.trace_records(traces[label]) is None]
	if missing_traces:
		problems.append("no closed trace for %s" % ", ".join(missing_traces))
	text = "%s: run finished, %d traces closed" % (NAME, len(LABELS))
	checks.append((not problems, text if not problems else "%s: %s" % (text, "; ".join(problems))))
	return checks
