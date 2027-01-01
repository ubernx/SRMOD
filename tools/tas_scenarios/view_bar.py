"""The world view at the Bar's southern arrival point (Task 17 of plan 2, play test findings P9, P12
and P16; fix rounds 1 and 2 of Task 17).

The save tasdev_bar_south (as tas_test_bar) stands at the southern arrival point of the Bar, about
21 m west of the level changer exit_to_garbage_01 (centre about 350.9, 8.6, -162.9, half sizes 2.3
along x, 30.1 up and 40.5 along z). Three projects, level scripts with the Bar start zone:
- tas_test_view_bar turns to yaw 90 (towards the changer), walks for 300 ticks, stops, and then
  waits for a zone far away that it never reaches: the prediction stops at a stall horizon at tick
  499, with the actor standing still;
- tas_test_vb_bar is the Bar fixture (bar_fixture: the user's barlift.ltx, bytes unchanged, save
  tas_barstrafed, the user's save copied under its own name); it switches the strafebot on itself;
- tas_test_vb_turn is derived from it: the fixture without its [editor] section and with
  "yaw(177.5);pitch(12);" before its third line that starts with "+jump;": the actor turns off the
  route and the path stops at a stall horizon off it.
The other active level scripts of l05_bar in the config folder are switched off for the run by
overrides in the private script root (h.hide_level_scripts). Both games run with the strafebot margins
of the fixture's verification (bar_fixture.VALUES).

The cameras are the shell's own ("tas_editor_ui camera <mode> [pose]"): the console's camera of
tas_editor_cam draws nothing of the editor and takes the keys from it.

Game start 1 (1280 by 720), autostart mode 1: open tas_test_view_bar, Edit, dump; the panels
hidden; the shell's free camera at the changer's centre looking at the actor, view dump, screenshot
vb_inside; the same angles 6.3 m west of the centre (outside the box, the changer behind the
camera), screenshot vb_outside; the panels shown again, the follow camera, End (the key), Edit,
view dump (step end); first person, view dump, screenshot vb_first (step first); the panels hidden,
view dump, screenshot vb_first_hidden (step first_hidden); close. Then for tas_test_vb_bar and
tas_test_vb_turn: open, Edit, the follow camera, End, Edit, dump, view dump, screenshot vb_end and
vb_turn_end (steps bar_end and turn_end), close.
Game start 2 (1920 by 1080, the play test's configuration: tas_strafebot 1, side 0): open
tas_test_view_bar, Edit, first person, view dump, screenshot vb_first_1080 (step first), the panels
hidden, view dump, screenshot vb_first_hidden_1080 (step first_hidden), close; then
tas_test_vb_bar, the panels shown, the follow camera, End, Edit, dump, view dump, screenshot
vb_bot_end (step bot_end), close. The fixture's path ends with the script (FIXTURE_TICKS, measured
on bot_end).

Checks:
- "a volume the camera stands in does not cover the view" (P9): the view dump of step inside puts
  the camera inside the changer's box (its centre and half sizes from the dump), and the mean colour
  of vb_inside below the top bar differs from that of vb_outside by at most 12 in every channel
  (the same scene; a filled volume around the camera tints the whole picture violet: before the fix
  inside 91,79,82 against outside 82,73,60); and vb_inside is not more violet: its mean blue minus
  green is at most 8 above that of vb_outside. (vb_outside has the changer behind the camera: that
  a volume seen from outside looks as before rests on the unit test of tas_playtest_view_test.)
- "the follow camera frames the sample at the last tick" (P12), for each of the four paths (steps
  end, bar_end, turn_end, bot_end): after End the dump's playhead is the path's last tick, the
  follow camera's target ("view follow target=") is the playhead's sample (within 1 cm), and the
  camera looks at it: the target lies within 30 degrees of the camera's forward direction, 1 to 25 m
  away (the follow distance is 20 m); and the body on the target is seen: the line "view follow
  sight=" says that no solid face of the level (bushes do not count) cuts the line from the camera
  to the body's middle, or else that the world layer drew the ghost at the playhead (ghost=<last
  tick>). On bot_end the path also has the fixture's FIXTURE_TICKS ticks. (Before fix round 2 the bank
  between the camera and the actor cut the sight 2.7 m in front of the camera and no ghost was
  drawn: the play test's view.)
- "the game's HUD in first person only with the panels hidden" (P16), at both sizes:
  hud_map_hidden=1 in step first, 0 in steps end and first_hidden (the main in-game window: the
  minimap, the motion icon, the bars); the screenshots vb_first* are judged by eye.
Every run fails on a "[tas_editor] error" line.

The screenshots are written as PNG files to intermediate/tas_tests/screenshots/ (vb_*.png).
"""
import math
import os
import re

NAME = "view_bar"
ORDER = 221

CHANGER = "exit_to_garbage_01"
CENTRE = (350.916, 8.641, -162.870)
START = (327.039, 5.042, -161.451)

TEST = """@log view_bar begin
@timeout 420
@wait_menu
tas_editor_open tas_test_view_bar
@wait editor edit
tas_editor_dump
tas_editor_ui panels 0
tas_editor_ui camera free {inside}
@wait_frames 10
@log view_bar step inside
tas_editor_view_dump
tas_editor_ui screenshot vb_inside
@wait_frames 3
tas_editor_ui camera free {outside}
@wait_frames 10
@log view_bar step outside
tas_editor_ui screenshot vb_outside
@wait_frames 3
tas_editor_ui panels 1
tas_editor_ui camera follow
@wait_frames 3
tas_editor_ui key kEND
tas_editor_ui keyup kEND
@wait_frames 3
@wait editor edit
@wait_frames 20
@wait_ms 1500
@log view_bar step end
tas_editor_dump
tas_editor_view_dump
tas_editor_ui camera first
@wait_frames 5
@log view_bar step first
tas_editor_view_dump
tas_editor_ui screenshot vb_first
@wait_frames 3
tas_editor_ui panels 0
@wait_frames 5
@log view_bar step first_hidden
tas_editor_view_dump
tas_editor_ui screenshot vb_first_hidden
@wait_frames 3
tas_editor_close
@wait_menu
tas_editor_open tas_test_vb_bar
@wait editor edit
tas_editor_ui camera follow
@wait_frames 3
tas_editor_ui key kEND
tas_editor_ui keyup kEND
@wait_frames 3
@wait editor edit
@wait_frames 30
@wait_ms 1500
@log view_bar step bar_end
tas_editor_dump
tas_editor_view_dump
tas_editor_ui screenshot vb_end
@wait_frames 3
tas_editor_close
@wait_menu
tas_editor_open tas_test_vb_turn
@wait editor edit
tas_editor_ui camera follow
@wait_frames 3
tas_editor_ui key kEND
tas_editor_ui keyup kEND
@wait_frames 3
@wait editor edit
@wait_frames 30
@wait_ms 1500
@log view_bar step turn_end
tas_editor_dump
tas_editor_view_dump
tas_editor_ui screenshot vb_turn_end
@wait_frames 3
tas_editor_close
@wait_menu
@log view_bar end
@flush
quit
"""

TEST_1080 = """@log view_bar_1080 begin
@timeout 300
@wait_menu
tas_editor_open tas_test_view_bar
@wait editor edit
tas_editor_ui camera first
@wait_frames 10
@log view_bar step first
tas_editor_view_dump
tas_editor_ui screenshot vb_first_1080
@wait_frames 3
tas_editor_ui panels 0
@wait_frames 5
@log view_bar step first_hidden
tas_editor_view_dump
tas_editor_ui screenshot vb_first_hidden_1080
@wait_frames 3
tas_editor_close
@wait_menu
tas_editor_open tas_test_vb_bar
@wait editor edit
tas_editor_ui panels 1
tas_editor_ui camera follow
@wait_frames 3
tas_editor_ui key kEND
tas_editor_ui keyup kEND
@wait_frames 3
@wait editor edit
@wait_frames 30
@wait_ms 1500
@log view_bar step bot_end
tas_editor_dump
tas_editor_view_dump
tas_editor_ui screenshot vb_bot_end
@wait_frames 3
tas_editor_close
@wait_menu
@log view_bar_1080 end
@flush
quit
"""

SCRIPT = ("; view_bar (tools/tas_scenarios/view_bar.py): walks from the southern arrival point of the Bar\n"
	"; towards the level changer to the Garbage, stops short of it and waits for a zone it never reaches.\n"
	"[script_stats]\nscript_type = level\nlevel_name = l05_bar\n"
	"start_zone = zone(327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0)\nsave_name = tas_test_bar\n\n"
	"[script_event]\nyaw(90);pitch(0);+forward;\nwaitPH(300);\n-forward\nzone(200, 0, -300 | 0.5, 0.5, 0.5, 0, 0)\n")

SHOTS = ("vb_inside", "vb_outside", "vb_end", "vb_turn_end", "vb_first", "vb_first_hidden")
SHOTS_1080 = ("vb_first_1080", "vb_first_hidden_1080", "vb_bot_end")
FIXTURE_TICKS = 2400       # the fixture's path ticks on bot_end (game start 2; measured 2026-11-22, hash 70FA6355)
VIEW_LINE = re.compile(r"^\[tas_editor\] view shell cam=(\d+) pose=(\S+)")
FOLLOW_MODE = "1"          # ECameraMode: free 0, follow 1, first person 2, top 3
CHANGER_LINE = re.compile(r"^\[tas_editor\] changer name=(\S+) to=\S+ pos=(\S+),(\S+),(\S+) half=(\S+),(\S+),(\S+)")
FOLLOW_LINE = re.compile(r"^\[tas_editor\] view follow target=(\S+),(\S+),(\S+) playhead=(\d+) sample=(\S+),(\S+),(\S+)")
SIGHT_LINE = re.compile(r"^\[tas_editor\] view follow sight=(\S+) length=(\S+) sight_bushes=(\S+) roof=(\S+) ghost=(-?\d+)")
MAP_LINE = re.compile(r"^\[tas_editor\] view hud_map_hidden=([01])")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) ")
PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=(\d+) ")
DIFFER = 12
VIOLET = 8


def install_appdata_script(h, relative, text):
	target = os.path.join(h.APPDATA, "tas_scripts", relative)
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, text)


def screenshot_path(h, name):
	return os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % name)


def pose_text(position, yaw, pitch):
	return "%.3f,%.3f,%.3f,%.2f,%.2f" % (position[0], position[1], position[2], math.degrees(yaw), math.degrees(pitch))


def look_at(eye, target):
	"""yaw and pitch (radians, the editor's convention: yaw 0 along +z, positive pitch down) from eye to target."""
	d = [t - e for t, e in zip(target, eye)]
	return math.atan2(d[0], d[2]), -math.atan2(d[1], math.hypot(d[0], d[2]))


def forward_of(yaw, pitch):
	return (math.sin(yaw) * math.cos(pitch), -math.sin(pitch), math.cos(yaw) * math.cos(pitch))


def by_step(result):
	steps = {}
	step = None
	for line in result.log_text.splitlines():
		line = line.strip()
		if line.startswith("[tas_test] view_bar step "):
			step = line.split("view_bar step ", 1)[1].strip()
			steps[step] = []
			continue
		if step:
			steps[step].append(line)
	return steps


def first_match(lines, pattern):
	for line in lines:
		m = pattern.match(line)
		if m:
			return m
	return None


def mean_colour(image, top):
	"""The mean of each channel over the rows from top down."""
	sums = [0, 0, 0]
	count = 0
	for y in range(top, image["height"]):
		row = image["rows"][y]
		for x in range(image["width"]):
			i = x * 3
			sums[0] += row[i]; sums[1] += row[i + 1]; sums[2] += row[i + 2]
			count += 1
	return [s / float(count) for s in sums] if count else [0.0, 0.0, 0.0]


def turned_bar(fixture):
	"""Derived from the fixture: without its [editor] section, "yaw(177.5);pitch(12);" as a line of its own
	before its third line that starts with "+jump;". The actor turns off the route and the path stops at a
	stall horizon off it."""
	lines = fixture.without_editor(fixture.text()).splitlines(True)
	jumps = [i for i, line in enumerate(lines) if line.startswith("+jump;")]
	lines.insert(jumps[2], "yaw(177.5);pitch(12);\r\n")
	return "".join(lines)


def follow_check(steps, step, result, text):
	"""At the path's last tick the follow camera frames the sample at the playhead."""
	problems = []
	lines = steps.get(step, [])
	ticks = [int(m.group(1)) for m in (PATH_LINE.match(l) for l in lines) if m]
	playhead = first_match(lines, PLAYHEAD_LINE)
	follow = first_match(lines, FOLLOW_LINE)
	view = first_match(lines, VIEW_LINE)
	detail = ""
	if not ticks or not playhead or not follow or not view:
		problems.append("missing lines: path %s, playhead %s, follow %s, view %s" % (bool(ticks), bool(playhead), bool(follow), bool(view)))
	else:
		last = ticks[-1] - 1
		if int(playhead.group(1)) != last or int(follow.group(4)) != last:
			problems.append("playhead %s (follow line %s), wanted the last tick %d" % (playhead.group(1), follow.group(4), last))
		tgt = [float(follow.group(i)) for i in (1, 2, 3)]
		smp = [float(follow.group(i)) for i in (5, 6, 7)]
		if any(abs(t - s) > 0.01 for t, s in zip(tgt, smp)):
			problems.append("target %s, sample %s" % (tgt, smp))
		pose = [float(v) for v in view.group(2).split(",")]
		if view.group(1) != FOLLOW_MODE:
			problems.append("camera %s, wanted follow" % view.group(1))
		d = [t - p for t, p in zip(tgt, pose[:3])]
		distance = math.sqrt(sum(v * v for v in d))
		fwd = forward_of(math.radians(pose[3]), math.radians(pose[4]))
		angle = math.degrees(math.acos(max(-1.0, min(1.0, sum(f * v for f, v in zip(fwd, d)) / distance)))) if distance > 0 else 180.0
		detail = "last tick %d, target %s, sample %s, camera %s, %.1f m away, %.1f degrees off its forward" % (
			last, ["%.2f" % v for v in tgt], ["%.2f" % v for v in smp], view.group(2), distance, angle)
		if not 1.0 <= distance <= 25.0 or angle > 30.0:
			problems.append("the camera does not look at the target")
		# The body on the target (its middle, 0.9 m above it) is seen: nothing solid of the level
		# (bushes do not count) stands between it and the camera, or the ghost is drawn at the
		# playhead over the scene.
		sight = first_match(lines, SIGHT_LINE)
		if not sight:
			problems.append("no 'view follow sight' line")
		else:
			detail += ", sight cut at %s of %s m (through bushes %s), solid %s m above the body, ghost at %s" % sight.groups()
			if float(sight.group(1)) >= 0 and int(sight.group(5)) != last:
				problems.append("the level's geometry hides the body from the camera and no ghost stands there")
	return (not problems, "%s (%s)" % (text, detail) + (": " + "; ".join(problems) if problems else ""))


def run(h, options):
	install_appdata_script(h, "tas_test_view_bar.ltx", SCRIPT)
	fixture = h.scenario_helper("bar_fixture")
	install_appdata_script(h, "tas_test_vb_bar.ltx", fixture.text())
	install_appdata_script(h, "tas_test_vb_turn.ltx", turned_bar(fixture))
	h.hide_level_scripts("l05_bar")
	h.install_saves({"tas_test_bar": "tasdev_bar_south"})
	fixture.install_save(h)
	target = (START[0], START[1] + 1.2, START[2])
	inside = CENTRE
	outside = (CENTRE[0] - 6.3, CENTRE[1], CENTRE[2])
	text = TEST.replace("{inside}", pose_text(inside, *look_at(inside, target))).replace("{outside}", pose_text(outside, *look_at(outside, target)))
	h.install_test("view_bar", text)
	h.write_config(dict({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "1",
		"tas_replayer_saveloaded_default": "0",
		"tas_replayer_level_scripts_early": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, **fixture.VALUES), "view_bar")
	for name in SHOTS:
		h.remove_file(screenshot_path(h, name))
	result = h.run_game(420)
	for line in result.lines("[tas_editor] "):
		if " view " in line or "changer" in line or "path ticks" in line or "playhead=" in line or "error" in line:
			h.note(line)
	problem = h.run_problem(result)
	if problem:
		return [(False, "view_bar run: %s" % problem)]
	steps = by_step(result)
	images = {}
	for name in SHOTS:
		image = h.load_image(screenshot_path(h, name))
		if image:
			images[name] = image
			h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % name))
	checks = []

	# P9: the camera inside the changer's box sees the scene, not the box's faces.
	problems = []
	view = first_match(steps.get("inside", []), VIEW_LINE)
	box = [m for m in (CHANGER_LINE.match(l) for l in steps.get("inside", [])) if m and m.group(1) == CHANGER]
	detail = ""
	if not view or not box:
		problems.append("no view line or no changer %s in the dump" % CHANGER)
	else:
		cam = [float(v) for v in view.group(2).split(",")[:3]]
		centre = [float(box[0].group(i)) for i in (2, 3, 4)]
		half = [float(box[0].group(i)) for i in (5, 6, 7)]
		if any(abs(c - k) > min(half) for c, k in zip(cam, centre)):
			problems.append("camera %s is not inside the box at %s half %s" % (cam, centre, half))
	if any(n not in images for n in SHOTS[:2]):
		problems.append("screenshots missing: %s" % [n for n in SHOTS[:2] if n not in images])
	else:
		top = int(images["vb_inside"]["height"] * 0.08)
		a, b = mean_colour(images["vb_inside"], top), mean_colour(images["vb_outside"], top)
		detail = "mean inside %s, outside %s" % (["%.0f" % v for v in a], ["%.0f" % v for v in b])
		if any(abs(x - y) > DIFFER for x, y in zip(a, b)):
			problems.append("the mean colours differ by more than %d" % DIFFER)
		if (a[2] - a[1]) - (b[2] - b[1]) > VIOLET:
			problems.append("the inside shot is violet (blue %.0f, green %.0f)" % (a[2], a[1]))
	checks.append((not problems, "a volume the camera stands in does not cover the view (%s)" % detail + (": " + "; ".join(problems) if problems else "")))

	# P12: at the path's last tick the follow camera frames the sample at the playhead, on this
	# scenario's short walk, on the Bar fixture and on the turned fixture.
	checks.append(follow_check(steps, "end", result, "the follow camera frames the sample at the last tick"))
	checks.append(follow_check(steps, "bar_end", result, "the follow camera frames the sample at the last tick of the Bar fixture"))
	checks.append(follow_check(steps, "turn_end", result, "the follow camera frames the sample at the last tick of the turned Bar fixture"))

	# P16: the game's main in-game window only in first person with the panels hidden.
	got = {}
	for step in ("end", "first", "first_hidden"):
		m = first_match(steps.get(step, []), MAP_LINE)
		got[step] = m.group(1) if m else "?"
	ok = got == {"end": "0", "first": "1", "first_hidden": "0"}
	checks.append((ok, "the game's HUD is drawn in first person only with the panels hidden, 1280 by 720 (hud_map_hidden %s)" % got))

	errors = result.lines("[tas_editor] error")
	checks.append((not errors, "no error line" + (": " + "; ".join(errors) if errors else "")))

	# The same in first person at 1920 by 1080.
	h.install_test("view_bar_1080", TEST_1080)
	h.write_config(dict({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "1",
		"tas_replayer_saveloaded_default": "0",
		"tas_replayer_level_scripts_early": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "1",
		"tas_strafebot_side": "0",
	}, **fixture.VALUES), "view_bar_1080", video_mode="1920x1080")
	for name in SHOTS_1080:
		h.remove_file(screenshot_path(h, name))
	result = h.run_game(300)
	for line in result.lines("[tas_editor] "):
		if " view " in line or "path ticks" in line or "playhead=" in line or "error" in line:
			h.note(line)
	problem = h.run_problem(result)
	steps = by_step(result)
	for name in SHOTS_1080:
		image = h.load_image(screenshot_path(h, name))
		if image:
			h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % name))
	# P12 on the fixture's path with the play test's configuration (the strafebot on, side 0): the path
	# ends with the script, FIXTURE_TICKS ticks.
	ok, text = follow_check(steps, "bot_end", result, "the follow camera frames the sample at the last tick of the Bar fixture (strafebot on)")
	ticks = [int(m.group(1)) for m in (PATH_LINE.match(l) for l in steps.get("bot_end", [])) if m]
	if ticks and ticks[-1] != FIXTURE_TICKS:
		ok, text = False, "%s: %d ticks, the fixture's path has %d" % (text, ticks[-1], FIXTURE_TICKS)
	checks.append((ok and not problem, text + (": %s" % problem if problem else "")))
	got = {}
	for step in ("first", "first_hidden"):
		m = first_match(steps.get(step, []), MAP_LINE)
		got[step] = m.group(1) if m else "?"
	ok = not problem and got == {"first": "1", "first_hidden": "0"}
	checks.append((ok, "the game's HUD is drawn in first person only with the panels hidden, 1920 by 1080 (hud_map_hidden %s)" % got
		+ (": %s" % problem if problem else "")))
	errors = result.lines("[tas_editor] error")
	checks.append((not errors, "no error line at 1920 by 1080" + (": " + "; ".join(errors) if errors else "")))
	return checks
