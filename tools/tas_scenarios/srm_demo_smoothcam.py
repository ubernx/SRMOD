"""The strafebot's smooth view in a demo (design 2026-12-14-srm-demos, E.6a CAM TURN, G.4; manual 15.4).

One game start on the save elevarea (elev_common: the copy tas_test_elev, its anchor script and the cached start state),
on R2 (TAS_RENDERERS chooses). The steered jump of strafebot_smoothcam runs twice, each from a load of the save, with
tas_strafebot 1, cam_inert 0 and the fade time FADE_MS, and each run is recorded as a take:

	off   tas_strafebot_smoothcam 0 while it is recorded: the demo holds the real camera and the smooth view beside it
	on    tas_strafebot_smoothcam 1 and tas_strafebot_debug 1: the demo holds the smooth view as drawn, and the log the
	      "[strafebot] smoothcam" line of every frame drawn from it (yaw: the real camera, view: the drawn one)

Both takes are then opened in the recorded view and shown at the times 0 to SPAN_MS in steps of STEP_MS, each time once with
tas_strafebot_smoothcam 1 and once with 0; srm_demos_test_seek tells where the shown camera looks. The run with the smooth
view drawn gives the expected view: in lockstep both runs are the same game (strafebot_smoothcam proves the traces equal),
so the smooth view that the take "off" holds beside the real camera is the one that the run "on" drew. The demo times of
the frames are not known, so every comparison is one of values that the frames around a time may give.

Checks, for each take:
- the game ran, and both takes were shown at MIN_SAMPLES times or more with a world, MIN_TURNED or more of them with the
  view turned;
- the place of the camera is the same with the variable on and off (only the view turns);
- the first time shown, before the jump, looks the same way both ways;
- the view turns: at some time the two views differ by at least TURNED rad, as far as the largest offset of the live lines
  (within LIVE_SLACK), and the takes off and on hold the same largest turn (within TAKE_SLACK);
- with srm_pure 1 the demo looks the same as with 0 (every PURE_STEP_MS): tas_strafebot_smoothcam keeps its effect on a demo;
- every turn shown lies within the offsets of the few live frames that follow each other around a time (as many as one step
  of the times shown holds, from the count of the live lines over the span of the turned times, plus one; within
  FRAME_SLACK), where the turn is not 0: at least 95 % of those times;
- the smooth view moves on smoothly: between two times shown that both show a turn it turns at most as much as the live
  view does over those frames (plus FRAME_SLACK), while the real camera there jumps by the bot's steps (more than
  STEP_JUMP rad). Before the jump both views are the recorded camera, and at the end of the fade time the live view, too,
  goes back to the real camera in one frame: those steps are not compared.
"""
import math
import os
import re

NAME = "srm_demo_smoothcam"
ORDER = 432
FLAGS = ("-srm_test", "-tas_test")
FADE_MS = 500
LABELS = ("off", "on")
SMOOTHCAM = {"off": "0", "on": "1"}
# The jump of strafebot_smoothcam: a run-up of 60 ticks, the jump, W+D held through the flight and the landing.
JUMP_EVENTS = ("tas_strafebot 1;tas_strafebot_debug 1;-autosprint;+forward;+moveright;waitPH(60);jump;waitPH(150);-forward;"
	"-moveright;waitPH(5);")
FRAMES = 260
SPAN_MS = 6000
STEP_MS = 20
PURE_STEP_MS = 100
# The demo's time is real time: a run at a high frame rate makes a short take.
MIN_SAMPLES = 30
MIN_TURNED = 10
TURNED = 0.05
LIVE_SLACK = 0.05
TAKE_SLACK = 0.03
FRAME_SLACK = 0.01
STEP_JUMP = 0.05
# The report prints the direction to 3 decimals: a yaw of it is good to about 0.002 rad.
SAME = 0.004

REPORT = re.compile(r"srm_demos_test: phase=(\w+) t=(\d+) length=(\d+) segment=(\S+) level=(\S+) loaded=(\S+) world=(\d) view=(\d) speed=(\S+) "
	r"list=(\d+) left_out=(\d+) pos=(\S+) dir=(\S+) fov=(\S+)")
SMOOTH_LINE = re.compile(r"\[strafebot\] smoothcam frame (\d+) yaw (-?[\d.]+) view (-?[\d.]+) offset (-?[\d.]+)")


def wrap(a):
	return math.atan2(math.sin(a), math.cos(a))


def yaw_of(text):
	x, _, z = (float(v) for v in text.split(","))
	return math.atan2(x, z)


def run_lines(c, label, first):
	"""Load, record one steered jump, save the take as sc_<label>."""
	load = "start server(%s/single/alife/load) client(localhost)" % c.SAVE if first else "load %s" % c.SAVE
	return ["@log sc run %s" % label, load, "@wait_script_start", "tas_replayer_stop", "tas_strafebot 1",
		"tas_strafebot_debug %s" % SMOOTHCAM[label], "tas_strafebot_smoothcam %s" % SMOOTHCAM[label],
		"tas_strafebot_smoothcam_fadetime %d" % FADE_MS, "cam_inert 0", "srm_demos_record 1", "@wait_ms 300",
		"tas_replayer_run tas_test_elev_sc", "@wait_script_start", "@wait_frames %d" % FRAMES, "tas_replayer_stop",
		"tas_strafebot_debug 0", "tas_strafebot 0", "@wait_frames 5", "@log sc recorded %s" % label, "srm_demos_record 0",
		"@wait_ms 1500", "srm_demos_savecurrent sc_%s" % label, "@wait_ms 1500"]


def show_lines(label):
	"""Open sc_<label> in the recorded view and report every time with the variable on and off."""
	lines = ["@log sc open %s" % label, "srm_demos_test_open sc_%s" % label, "@wait_ms 1500", "@wait_level", "@wait_frames 5",
		"srm_demos_test_view 3"]
	for t in range(0, SPAN_MS, STEP_MS):
		for way in ("on", "off"):
			lines += ["tas_strafebot_smoothcam %s" % ("1" if way == "on" else "0"), "srm_demos_test_seek %d 0" % t, "@wait_frames 3",
				"@log sc %s %d %s" % (label, t, way), "srm_demos_test_seek", "@log -"]
	lines += ["tas_strafebot_smoothcam 1", "srm_pure 1"]
	for t in range(0, SPAN_MS, PURE_STEP_MS):
		lines += ["srm_demos_test_seek %d 0" % t, "@wait_frames 3", "@log sc %s %d pure" % (label, t), "srm_demos_test_seek", "srm_pure", "@log -"]
	return lines + ["srm_pure 0", "tas_strafebot_smoothcam 0", "srm_demos_test_open", "@wait_frames 5", "@wait_menu", "@wait_frames 10"]


def reports(lines):
	"""{(label, t, way): the fields of the report in its section}."""
	found, key = {}, None
	for line in lines:
		if line.startswith("[tas_test] "):
			parts = line[len("[tas_test] "):].split()
			key = (parts[1], int(parts[2]), parts[3]) if len(parts) == 4 and parts[0] == "sc" and parts[2].isdigit() else None
			continue
		m = REPORT.search(line)
		if key and m and key not in found:
			found[key] = {"world": m.group(7), "pos": m.group(12), "dir": m.group(13)}
	return found


def live_lines(lines):
	"""[(frame, yaw, view, offset)] of the run "on", in log order."""
	out, inside = [], False
	for line in lines:
		if line.startswith("[tas_test] sc run "):
			inside = line.endswith(" on")
		elif line.startswith("[tas_test] sc recorded "):
			inside = False
		elif inside:
			m = SMOOTH_LINE.search(line)
			if m:
				out.append(tuple(float(v) for v in m.groups()))
	return out


def analyze(label, found, live):
	checks = []
	samples = []
	for t in range(0, SPAN_MS, STEP_MS):
		on, off = found.get((label, t, "on")), found.get((label, t, "off"))
		if on and off and on["world"] == "1" and off["world"] == "1":
			samples.append((t, on, off))
	yaw_on = [yaw_of(on["dir"]) for _, on, _ in samples]
	yaw_off = [yaw_of(off["dir"]) for _, _, off in samples]
	turn = [wrap(a - b) for a, b in zip(yaw_on, yaw_off)]
	turned = [(t, x) for (t, _, _), x in zip(samples, turn) if abs(x) > SAME]
	checks.append((len(samples) >= MIN_SAMPLES and len(turned) >= MIN_TURNED, "%s: take %s shown at %d times with a world (at least %d), the view "
		"turned at %d of them (at least %d)" % (NAME, label, len(samples), MIN_SAMPLES, len(turned), MIN_TURNED)))
	if len(samples) < 3 or not turned:
		return checks, 0.0
	moved = [t for t, on, off in samples if on["pos"] != off["pos"]]
	checks.append((not moved, "%s: take %s: the camera stands at the same place with the smooth view on and off (%d times differ%s)"
		% (NAME, label, len(moved), ", first at %d ms" % moved[0] if moved else "")))
	checks.append((abs(turn[0]) <= SAME, "%s: take %s: before the jump both views look the same way (%d ms: %.4f rad apart)"
		% (NAME, label, samples[0][0], turn[0])))
	largest = max(abs(x) for x in turn)
	live_largest = max([abs(x[3]) for x in live] or [0.0])
	checks.append((largest >= TURNED and abs(largest - live_largest) <= LIVE_SLACK, "%s: take %s: the smooth view turns the view by up to %.3f rad; the "
		"live smooth view by up to %.3f rad (%d frames)" % (NAME, label, largest, live_largest, len(live))))
	# The demo's time is real time: how many frames lie in one step of the times shown follows from the frames of the live smooth
	# view and the span of the times at which a turn is shown. A camera of the demo lies between two of its samples, which may
	# be some frames apart (at most 144 a second are kept).
	span = turned[-1][0] - turned[0][0] + STEP_MS
	per_step = max(1.0, len(live) * STEP_MS / float(span))
	reach = int(math.ceil(per_step)) + 1
	windows = [(min(x[3] for x in live[i:i + reach + 1]) - FRAME_SLACK, max(x[3] for x in live[i:i + reach + 1]) + FRAME_SLACK)
		for i in range(max(0, len(live) - reach))]
	inside = [x for _, x in turned if any(lo <= x <= hi for lo, hi in windows)]
	outside = [(t, x) for t, x in turned if not any(lo <= x <= hi for lo, hi in windows)]
	checks.append((turned and len(inside) >= 0.95 * len(turned), "%s: take %s: %d of %d turns shown lie within the offsets of %d live frames that follow each "
		"other%s" % (NAME, label, len(inside), len(turned), reach + 1, "; first outside: %d ms %.4f rad" % outside[0] if outside else "")))
	# Only between two times that both show a turn: before the jump both views are the recorded camera, and at the end of the
	# fade time the live view, too, goes back to the real camera in one frame.
	live_step = max([abs(wrap(b[2] - a[2])) for a, b in zip(live, live[1:])] or [0.0])
	allowed = live_step * (per_step + 1) + FRAME_SLACK
	both = [i for i in range(len(samples) - 1) if abs(turn[i]) > SAME and abs(turn[i + 1]) > SAME]
	step_on = max([abs(wrap(yaw_on[i + 1] - yaw_on[i])) for i in both] or [0.0])
	step_off = max([abs(wrap(yaw_off[i + 1] - yaw_off[i])) for i in both] or [0.0])
	checks.append((both and step_on <= allowed and step_off > STEP_JUMP, "%s: take %s: while the view is turned, the smooth view turns by at most "
		"%.3f rad between two times shown (allowed %.3f: %.3f a live frame, %.1f frames a step; %d pairs), the real camera by up to %.3f rad"
		% (NAME, label, step_on, allowed, live_step, per_step, len(both), step_off)))
	return checks, largest


def run(h, options):
	c = h.scenario_helper("elev_common")
	demo = h.scenario_helper("srm_demo_common")
	c.install(h)
	start = c.start_state(h)
	h.install_appdata_script(c.ANCHOR, c.anchor_text(start))
	h.install_appdata_script("tas_test_elev_sc.ltx", c.script(JUMP_EVENTS))
	for label in LABELS:
		path = os.path.join(demo.demos_dir(h), "sc_%s.srdm" % label)
		if os.path.isfile(path):
			os.remove(path)
	renderer = os.environ.get("TAS_RENDERERS", "r2").split(",")[0].replace("renderer_", "")
	lines = ["@timeout 600", "@wait_menu"]
	for index, label in enumerate(LABELS):
		lines += run_lines(c, label, index == 0)
	lines += ["tas_lockstep_auto 0", "tas_lockstep 0", "tas_replayer_level_scripts 0", "tas_replayer 0"]
	for label in LABELS:
		lines += show_lines(label)
	lines += ["@log end", "@flush", "quit"]
	config = demo.base_config(renderer="renderer_" + renderer, srm_timer="off", srm_demos_indicator="0")
	config.update(c.config())
	result = demo.play(h, NAME, lines, config, timeout_s=700, flags=FLAGS)
	checks = [demo.ran(h, result, "%s %s" % (NAME, renderer))]
	found = reports(result.log_lines)
	live = live_lines(result.log_lines)
	checks.append((len(live) > 20, "%s: the run with the smooth view drawn logged %d smoothcam lines" % (NAME, len(live))))
	largest = {}
	for label in LABELS:
		more, largest[label] = analyze(label, found, live)
		checks += more
		pure = [(t, found[(label, t, "pure")], found.get((label, t, "on")), found.get((label, t, "off"))) for t in range(0, SPAN_MS, PURE_STEP_MS) if (label, t, "pure") in found]
		pure = [row for row in pure if row[2] and row[3] and row[2]["world"] == "1"]
		other = [t for t, at_1, on, _ in pure if at_1 != on]
		seen = sum(1 for _, _, on, off in pure if on["dir"] != off["dir"])
		checks.append((seen > 0 and not other and "- srm_pure 1" in result.log_lines, "%s: take %s: srm_pure 1 shows the view of 0 at %d times, %d of them with the view turned%s"
			% (NAME, label, len(pure), seen, "; not at " + str(other[:5]) if other else "")))
	checks.append((abs(largest["off"] - largest["on"]) <= TAKE_SLACK, "%s: the takes recorded with the smooth view off and on hold the same largest "
		"turn: %.3f and %.3f rad" % (NAME, largest["off"], largest["on"])))
	demo.set_aside(h, NAME)
	return checks
