"""A session that takes over inside the engine's precache shows no loading picture and ends the
precache's visuals (Task 13 of plan 1, review finding A-I1, spec sweep S1-02 and S7-02; spec F1, F9,
7.8, U2).

With tas_replayer_level_scripts_early 1 the autostart point lies inside the precache: the session
stands in Edit at tick 0 with about 27 precache frames still to count. The precache's light (white,
range 5 m, at the device camera's position when the reload starts the precache) and its loading
shaders end at the takeover now (TASEditorEndPrecacheVisuals), the counter stays; a frozen session
owns the frame (g_tas_editor_owns_frame), so nothing of the loading picture is drawn over the scene
and the panels; the held takeover frame puts the actor's camera back into the device after the
precache's sweep.

The project is tas_test_base (see session_basic). The session opens on tick 0 after its first run.
A reset asked there ("tas_editor_reset") reloads with the camera at the actor's eye on the top of
the tower, so the precache light of that reload stands there. Two game starts:
- early: tas_replayer_level_scripts_early 1. Open from the project browser, Edit (tick 0, inside the
  precache). First person:
  view dump, screenshot ps_first0. "tas_editor_reset", Edit; a free camera 6 m behind the place of
  the light, looking at it: screenshot ps_light0. "tas_editor_play 0" (every frame a tick inside the precache), a few frames,
  view dump, screenshot ps_play, pause. Seek to tick 300 (by checkpoint), Edit, screenshot
  ps_light300 through the same free camera. Seek to tick 0 (a return to tick 0 reloads: the precache
  counts again), first person, view dump; close (back to the browser, the level stays loaded), two
  frames, "tas_editor_dev precache".
- normal: tas_replayer_level_scripts_early 0 (the precache has ended before the takeover): first
  person ps_ref_first0, the reset, the same free camera at tick 0 and at tick 300: ps_ref_light0,
  ps_ref_light300.

Checks (the view dump's line "view device dir=... actor_camera dir=... precache=<n> light=<0|1>
owns_frame=<0|1> render dir=..."; render dir is the direction a first-person view draws):
- first person at tick 0 looks where the actor looks: the render direction equals the actor
  camera's direction (within 0.01 per component), with the precache still counting; the same in the
  first ticks of play (fix round 1: the render draws the actor's camera while the precache counts, the
  device keeps the game's values).
- no precache light at tick 0 after the reset, in the first ticks of play (the precache still
  counting at both) and after the seek by checkpoint (the precache at 0): light=0 and owns_frame=1.
  (The editor's screenshot is taken in the render, before CRenderDevice::End, where the loading
  picture was drawn: that it is not drawn rests on owns_frame, which load_draw_internal reads. The
  screenshots are for looking: the light, colour 255, range 5 m, is not visible in them with this
  renderer, and the mean brightness of their middles is only noted.)
- a session closed to the browser while the precache it took over still counts ends the countdown
  (fix round 1): before the close the dump has precache > 0; in the browser "tas_editor_dev precache"
  reads precache=0 light=0 owns_frame=0 session=0. Without that the rest of the countdown drew the
  loading picture without its shaders: black, silent frames.
The screenshots are written as PNG files to intermediate/tas_tests/screenshots/ (ps_*.png).
"""
import math
import os
import re

NAME = "session_precache"
ORDER = 83

# The actor's eye at tick 0 of tas_test_base (on the top of the tower; view_camera's probe): the place
# of the light of a reset asked at tick 0. The free camera stands 6 m behind it and 1.5 m above.
LIGHT_AT = (555.056, 152.2, 205.097)
EYE = (555.056, 153.7, 211.097)

EARLY_TEST = """@log session_precache early begin
@timeout 300
@wait_menu
tas_editor
@wait browser list
tas_editor_browser select tas_test_base
tas_editor_browser key enter
@wait editor edit
tas_editor_seek 0
@wait editor edit
tas_editor_cam first
@wait_frames 10
@log session_precache step first0
tas_editor_dump
tas_editor_view_dump
tas_editor_ui screenshot ps_first0
@wait_frames 3
tas_editor_reset
@wait editor edit
tas_editor_cam free
tas_editor_cam_set {pose}
@wait_frames 10
@log session_precache step light0
tas_editor_view_dump
tas_editor_ui screenshot ps_light0
@wait_frames 3
tas_editor_play 0
@wait_frames 4
@log session_precache step play
tas_editor_view_dump
tas_editor_ui screenshot ps_play
@wait_frames 2
tas_editor_pause
@wait editor edit
tas_editor_seek 300
@wait editor edit
@wait_frames 10
@log session_precache step light300
tas_editor_view_dump
tas_editor_ui screenshot ps_light300
@wait_frames 3
tas_editor_cam first
tas_editor_seek 0
@wait editor edit
@wait_frames 2
@log session_precache step close0
tas_editor_view_dump
tas_editor_close
@wait_frames 2
@log session_precache step browser
tas_editor_dev precache
@wait browser list
tas_editor_browser key esc
@wait browser closed
@wait_menu
@log session_precache early end
@flush
quit
"""

NORMAL_TEST = """@log session_precache normal begin
@timeout 300
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_cam first
@wait_frames 10
@log session_precache step ref_first0
tas_editor_view_dump
tas_editor_ui screenshot ps_ref_first0
@wait_frames 3
tas_editor_reset
@wait editor edit
tas_editor_cam free
tas_editor_cam_set {pose}
@wait_frames 10
tas_editor_ui screenshot ps_ref_light0
@wait_frames 3
tas_editor_seek 300
@wait editor edit
@wait_frames 10
tas_editor_ui screenshot ps_ref_light300
@wait_frames 3
tas_editor_cam first
tas_editor_close
@wait_menu
@log session_precache normal end
@flush
quit
"""

DEVICE_LINE = re.compile(r"^\[tas_editor\] view device dir=(\S+),(\S+),(\S+) actor_camera dir=(\S+),(\S+),(\S+) precache=(\d+) light=([01]) owns_frame=([01])(?: render dir=(\S+),(\S+),(\S+))?")
DEV_PRECACHE_LINE = re.compile(r"^\[tas_editor\] dev precache=(\d+) light=([01]) owns_frame=([01]) session=([01])")
SHOTS = ("ps_first0", "ps_light0", "ps_play", "ps_light300", "ps_ref_first0", "ps_ref_light0", "ps_ref_light300")


def config(early):
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": early,
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}


def pose():
	d = [t - e for t, e in zip(LIGHT_AT, EYE)]
	yaw = math.atan2(d[0], d[2])
	pitch = -math.atan2(d[1], math.hypot(d[0], d[2]))
	return "%.3f,%.3f,%.3f,%.2f,%.2f" % (EYE[0], EYE[1], EYE[2], math.degrees(yaw), math.degrees(pitch))


def by_step(lines):
	steps = {}
	step = None
	for line in lines:
		if line.startswith("[tas_test] session_precache step "):
			step = line.split("session_precache step ", 1)[1].strip()
			steps[step] = []
			continue
		if line.startswith("[tas_test] session_precache "):
			step = None
			continue
		if step:
			steps[step].append(line)
	return steps


def device_line(lines):
	for line in lines:
		m = DEVICE_LINE.match(line)
		if m:
			return m
	return None


def mean_brightness(image):
	"""The mean of the channels of the middle of the picture (the middle half of the rows and columns)."""
	w, hgt = image["width"], image["height"]
	total = count = 0
	for y in range(hgt // 4, hgt * 3 // 4, 2):
		row = image["rows"][y]
		part = row[(w // 4) * 3:(w * 3 // 4) * 3]
		values = part[0::6] + part[1::6] + part[2::6]
		total += sum(values)
		count += len(values)
	return total / float(count) if count else None


def run(h, options):
	target = os.path.join(h.APPDATA, "tas_scripts", "tas_test_base.ltx")
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	h.install_saves({"tas_test_base": "cnpptower"})
	for name in SHOTS:
		path = os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % name)
		if os.path.isfile(path):
			os.remove(path)
		if path not in h._added_files:
			h._added_files.append(path)
	checks = []
	results = {}
	for label, early, text in (("early", "1", EARLY_TEST), ("normal", "0", NORMAL_TEST)):
		h.install_test("session_precache_" + label, text.replace("{pose}", pose()))
		h.write_config(config(early), "session_precache_" + label)
		results[label] = h.run_game(timeout_s=360)
		for line in results[label].log_lines:
			if line.startswith("[tas_editor] view ") or line.startswith("[tas_editor] error") or line.startswith("[tas_editor] path ") 					or line.startswith("[tas_editor] dev ") or line.startswith("[tas_editor] session closed"):
				h.note("%s: %s" % (label, line))
		problem = h.run_problem(results[label])
		if problem:
			checks.append((False, "session_precache %s start: %s" % (label, problem)))
	if checks:
		return checks

	shots_dir = os.path.join(h.REPO, "intermediate", "tas_tests", "screenshots")
	brightness = {}
	for name in SHOTS:
		image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % name))
		if image:
			h.write_png(image, os.path.join(shots_dir, name + ".png"))
		brightness[name] = mean_brightness(image) if image else None
	h.note("free camera %s; mean brightness of the middle: %s" % (pose(), ", ".join(
		"%s=%s" % (n, "%.1f" % brightness[n] if brightness[n] is not None else "-") for n in SHOTS)))

	steps = by_step(results["early"].log_lines)
	for step, text in (("first0", "session_precache first person at tick 0 looks where the actor looks"),
			("play", "session_precache first person in the first ticks of play looks where the actor looks")):
		m = device_line(steps.get(step, []))
		if not m:
			checks.append((False, "%s: no view device line" % text))
			continue
		if m.group(10) is None:
			checks.append((False, "%s: no render direction: %s" % (text, m.group(0))))
			continue
		render = [float(m.group(i)) for i in (10, 11, 12)]
		actor = [float(m.group(i)) for i in (4, 5, 6)]
		ok = all(abs(a - b) <= 0.01 for a, b in zip(render, actor)) and int(m.group(7)) > 0
		checks.append((ok, text if ok else "%s: %s" % (text, m.group(0))))

	for step, counting in (("light0", True), ("play", True), ("light300", False)):
		m = device_line(steps.get(step, []))
		text = "session_precache no precache light at %s" % step
		if not m:
			checks.append((False, "%s: no view device line" % text))
			continue
		ok = m.group(8) == "0" and m.group(9) == "1" and (int(m.group(7)) > 0) == counting
		checks.append((ok, "%s (%s)" % (text, m.group(0)) if ok else "%s: %s" % (text, m.group(0))))

	text = "session_precache a close to the browser ends the countdown of the precache it took over"
	before = device_line(steps.get("close0", []))
	after = None
	for line in steps.get("browser", []):
		after = after or DEV_PRECACHE_LINE.match(line)
	if not before or int(before.group(7)) == 0:
		checks.append((False, "%s: the precache does not count before the close: %s" % (text, before and before.group(0))))
	elif not after:
		checks.append((False, "%s: no dev precache line" % text))
	else:
		ok = after.groups() == ("0", "0", "0", "0")
		checks.append((ok, "%s (%s; %s)" % (text, before.group(0), after.group(0)) if ok else "%s: %s" % (text, after.group(0))))
	return checks
