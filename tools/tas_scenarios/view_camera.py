"""The editor's cameras, the HUD outside first person and the view's world queries (Task 13 of plan 2,
spec 7.4, 11.7, amendments F6, F8, F9, F10).

The project is tools/tas_tests/scripts/tas_test_base.ltx (see session_basic), 1280 by 720, one
autostart mode. Console commands of the view: "tas_editor_cam <free|follow|first|top>",
"tas_editor_cam_set <x,y,z,yaw_deg,pitch_deg>", "tas_editor_cam_bookmark <save|load> <1..4>",
"tas_editor_view_dump" (lines "[tas_editor] view cam=... pose=x,y,z,yaw,pitch", "[tas_editor] view
actor pos=x,y,z yaw=<rad> pitch=<rad> visible=<0|1>", "[tas_editor] view ray down=<m> normal=...",
one "[tas_editor] changer name=... to=... pos=... half=..." per level changer and "[tas_editor] view
changers=<n>"); "tas_editor_view_hud <auto|show|hide>" is a switch of the tests that draws or
hides the HUD whatever the view.

Game starts:
- probe: open, Edit, seek to tick 50 (the actor stands on the tower; at the end of the path it falls
  through fog), view dump: where the actor stands.
- views: "tas_editor_sim render" (every simulated tick is a rendered frame), open, Edit, hash
  (first person), seek 50. Free camera 6 m behind and 3 m above the actor looking at it (from the
  probe), screenshot, "tas_editor_view_hud show", screenshot; first person, screenshot,
  "tas_editor_view_hud hide", screenshot; top view, screenshot, "show", screenshot; follow view,
  dump, screenshot. Then seek to the
  last tick, the free camera 200 m away and 120 m up, "tas_editor_reset" (the path is run again,
  rendered through that camera), Edit, hash. Then a bookmark: saved at one pose, the camera moved,
  loaded: the dump shows the saved pose. Then "tas_editor_verify", Edit, dump, hash; a split across
  the route where the actor stands at tick 50 ("tas_editor_split_add"), a label on node 1
  ("tas_editor_label"), undo and redo, each followed by Edit; dump, hash; a second bookmark saved,
  Edit, dump. "tas_editor_verify_on_save 0", save, bookmark 3, save, close; open again, bookmark 1
  loaded, "tas_editor_group begin", bookmark 4, "tas_editor_item_add 0 use", "tas_editor_group
  cancel", Edit, "tas_editor_text", close.

Checks:
- three views differ: the free, first-person and top screenshots differ pairwise in more than 5 %
  of their pixels (a channel more than 24 apart).
- hud hidden outside first person: the HUD's pixels are those of the bottom corners (the lowest
  20 % of the rows, the left and right 30 % of the columns, where the user's HUD draws its bars) in
  which the first-person shot differs from the same shot with the HUD hidden by the switch: more
  than 2 % of the corners (the HUD is there in first person). On those pixels the free and the top
  shot differ from the same shot with the HUD shown by the switch in more than a quarter of them:
  the HUD would be drawn there and is not (its translucent dark parts over another background stay
  within the tolerance, so not all of them differ; with the HUD drawn the share is about 0). The brief's reference, a shot with "hud_draw off", cannot be
  taken: hud_draw exists only in builds without MASTER_GOLD ("Unknown command" in this game).
- camera does not change the path: the hash after the reset with the far free camera equals the
  first-person hash, the reset logged "re-run identical" and no "re-run differs", and the run had
  at least 200 ticks.
- sound muted off real time: "view sound muted" and "view sound restored" lines around the reset.
- the view lines: hud_hidden, overlays_hidden and camera_set are 1 in the free, top and follow
  views and 0 in first person; the body is visible outside first person.
- follow camera near the actor: 1 to 20 m from it, and its shot differs from first person's in more
  than 5 % of the pixels.
- bookmark keeps the verification: the dump after the second bookmark shows the same verify line
  as before it (VERIFIED), a "cam_bookmark save 2" line and no "text bytes=" or "re-run" line.
- bookmark is an edit of the document: with verify on save off, a save (it stores the verification:
  one "verification stored" line), bookmark 3, a second save (no second such line); the file then
  holds camera_1, camera_2, camera_3 and the five verified_ keys of the first save. A second session
  loads bookmark 1. In it a group opened, bookmark 4 saved, "tas_editor_item_add 0 use" and the group
  cancelled: the document has camera_4 and not the item (E-M11).
- an edit that leaves the program keeps the verdict: after the split, the label, its undo and its redo
  the dump shows the verify line of the "verified" step, the hash is the same, and none of those
  steps logged "text bytes=", "simulate request", "re-run" or "Resetting" (spec X3, X4).
- bookmark keys save and recall the editor's camera (plan 3 Task 24): at the end of the second session
  the editor gets the view back ("tas_editor_cam editor"), the shell's free camera is put at a pose,
  Ctrl+F2 stores it, the follow camera moves it away, F2 brings it back: the view dump's shell line
  shows that free pose, the document's camera_2 holds it, the path hash is the one before the keys (no
  gameplay bind ran; F2 is use_medkit in the default controls), and "tas_editor_cam_bookmark load 2"
  after the camera was moved again puts the shell's camera there (the editor keeps the view).
- bookmark restores the pose; level ray and changers: the ray straight down from 2 m above the
  actor hits at 1.5 to 2.5 m with a normal pointing up, and the level has at least one level
  changer with a destination.
Every run fails on a "[tas_editor] error" line.

The screenshots are written as PNG files to intermediate/tas_tests/screenshots/ (vc_*.png).
"""
import importlib.util
import math
import os
import re

_spec = importlib.util.spec_from_file_location("tas_scenario_session_basic_helpers_vc", os.path.join(os.path.dirname(os.path.abspath(__file__)), "session_basic.py"))
session_basic = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(session_basic)

NAME = "view_camera"
ORDER = 220

PROBE_TEST = """@log view_camera probe begin
@timeout 300
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_seek 50
@wait editor edit
tas_editor_dump
tas_editor_view_dump
tas_editor_close
@wait_menu
@log view_camera probe end
@flush
quit
"""

VIEWS_TEST = """@log view_camera views begin
@timeout 600
@wait_menu
tas_editor_sim render
tas_editor_open tas_test_base
@wait editor edit
@log view_camera step first_hash
tas_editor_hash
tas_editor_seek 50
@wait editor edit
@wait_frames 5
tas_editor_cam free
tas_editor_cam_set {behind}
@wait_frames 10
@log view_camera step free
tas_editor_view_dump
tas_editor_ui screenshot vc_free
@wait_frames 3
tas_editor_view_hud show
@wait_frames 5
tas_editor_ui screenshot vc_free_show
@wait_frames 3
tas_editor_view_hud auto
tas_editor_cam first
@wait_frames 10
@log view_camera step first
tas_editor_view_dump
tas_editor_ui screenshot vc_first
@wait_frames 3
tas_editor_view_hud hide
@wait_frames 5
tas_editor_ui screenshot vc_first_hide
@wait_frames 3
tas_editor_view_hud auto
tas_editor_cam top
@wait_frames 10
@log view_camera step top
tas_editor_view_dump
tas_editor_ui screenshot vc_top
@wait_frames 3
tas_editor_view_hud show
@wait_frames 5
tas_editor_ui screenshot vc_top_show
@wait_frames 3
tas_editor_view_hud auto
tas_editor_cam follow
@wait_frames 10
@log view_camera step follow
tas_editor_view_dump
tas_editor_ui screenshot vc_follow
@wait_frames 3
tas_editor_seek {last}
@wait editor edit
tas_editor_cam free
tas_editor_cam_set {far}
@wait_frames 5
@log view_camera step reset
tas_editor_reset
@wait editor edit
@log view_camera step free_hash
tas_editor_hash
tas_editor_view_dump
tas_editor_ui screenshot vc_far
@wait_frames 3
tas_editor_cam_set {behind}
tas_editor_cam_bookmark save 1
@wait editor edit
tas_editor_cam_set {far}
tas_editor_cam_bookmark load 1
@wait_frames 3
@log view_camera step bookmark
tas_editor_view_dump
tas_editor_verify
@wait editor edit
@log view_camera step verified
tas_editor_dump
tas_editor_hash
@log view_camera step same_program
tas_editor_split_add {split}
@wait_frames 5
@wait editor edit
tas_editor_label 1 vc label
@wait_frames 5
@wait editor edit
tas_editor_undo
@wait_frames 5
@wait editor edit
tas_editor_redo
@wait_frames 5
@wait editor edit
@log view_camera step same_program_done
tas_editor_dump
tas_editor_hash
tas_editor_cam_bookmark save 2
@wait_frames 10
@wait editor edit
@log view_camera step bookmark_verified
tas_editor_dump
tas_editor_verify_on_save 0
@log view_camera step bookmark_file
tas_editor_save
@wait editor edit
tas_editor_cam_bookmark save 3
@wait_frames 5
@wait editor edit
tas_editor_save
@wait editor edit
tas_editor_cam first
tas_editor_close
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
@log view_camera step second_session
tas_editor_cam_bookmark load 1
tas_editor_group begin
tas_editor_cam_bookmark save 4
tas_editor_item_add 0 use
@wait_frames 5
tas_editor_group cancel
@wait_frames 5
@wait editor edit
tas_editor_text
@log view_camera step bookmark_keys_before
tas_editor_hash
tas_editor_cam editor
tas_editor_ui camera free 12.5,24,36,40,12
@wait_frames 3
tas_editor_ui key kLCONTROL
tas_editor_ui key kF2
@wait_frames 3
tas_editor_ui keyup kF2
tas_editor_ui keyup kLCONTROL
@wait_frames 3
tas_editor_ui camera follow
@wait_frames 5
tas_editor_ui key kF2
@wait_frames 3
tas_editor_ui keyup kF2
@wait_frames 3
@log view_camera step bookmark_keys
tas_editor_view_dump
tas_editor_hash
tas_editor_text
tas_editor_ui camera free 1,2,3,0,0
@wait_frames 3
tas_editor_cam_bookmark load 2
@wait_frames 3
@log view_camera step bookmark_console
tas_editor_view_dump
tas_editor_cam first
tas_editor_close
@wait_menu
@log view_camera views end
@flush
quit
"""

SHOTS = ("vc_free", "vc_free_show", "vc_first", "vc_first_hide", "vc_top", "vc_top_show", "vc_follow", "vc_far")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
ACTOR_LINE = re.compile(r"^\[tas_editor\] view actor pos=(\S+),(\S+),(\S+) yaw=(\S+) pitch=(\S+) visible=([01])")
VIEW_LINE = re.compile(r"^\[tas_editor\] view cam=(\S+) camera_set=([01]) hud_hidden=([01]) body_forced=([01]) overlays_hidden=([01]) muted=([01]) pose=(\S+)")
RAY_LINE = re.compile(r"^\[tas_editor\] view ray down=(\S+)(?: normal=(\S+),(\S+),(\S+))?")
CHANGER_LINE = re.compile(r"^\[tas_editor\] changer name=(\S+) to=(\S+) pos=")
HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=([0-9A-F]{8})")
SHELL_LINE = re.compile(r"^\[tas_editor\] view shell cam=(\d+) pose=(\S+)$")
# The bookmark's pose as the document stores camera_2 and as the "cam_bookmark load 2" line logs it: three
# decimals since 89265a16 ("camera bookmarks keep three decimals"). The shell's echo of its camera
# ("view shell cam=... pose=...") keeps two decimals for yaw and pitch: SHELL_POSE (ruling S-66).
BOOKMARK_POSE = "12.500,24.000,36.000,40.000,12.000"
SHELL_POSE = "12.500,24.000,36.000,40.00,12.00"
DIFFER = 24


def screenshot_path(h, name):
	return os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % name)


def by_step(result):
	"""The log lines after each "@log view_camera step <name>", by name."""
	steps = {}
	step = None
	for line in result.log_text.splitlines():
		line = line.strip()
		if line.startswith("[tas_test] view_camera step "):
			step = line.split("view_camera step ", 1)[1].strip()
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


def pose_text(position, yaw, pitch):
	return "%.3f,%.3f,%.3f,%.2f,%.2f" % (position[0], position[1], position[2], math.degrees(yaw), math.degrees(pitch))


def look_at(eye, target):
	"""yaw and pitch (radians, the editor's convention: yaw 0 along +z, positive pitch down) from eye to target."""
	d = [t - e for t, e in zip(target, eye)]
	return math.atan2(d[0], d[2]), -math.atan2(d[1], math.hypot(d[0], d[2]))


def changed_fraction(a, b, x0, y0, x1, y1):
	"""The part of the pixels of the box that differ by more than DIFFER in a channel."""
	changed = total = 0
	for y in range(y0, y1):
		ra, rb = a["rows"][y], b["rows"][y]
		for x in range(x0, x1):
			i = x * 3
			total += 1
			if abs(ra[i] - rb[i]) > DIFFER or abs(ra[i + 1] - rb[i + 1]) > DIFFER or abs(ra[i + 2] - rb[i + 2]) > DIFFER:
				changed += 1
	return changed / float(total) if total else 0.0


def whole_fraction(a, b):
	return changed_fraction(a, b, 0, 0, a["width"], a["height"])


def differs(ra, rb, i):
	return abs(ra[i] - rb[i]) > DIFFER or abs(ra[i + 1] - rb[i + 1]) > DIFFER or abs(ra[i + 2] - rb[i + 2]) > DIFFER


def corner_pixels(image):
	"""The bottom corners, where the user's HUD draws its bars: (x, y) pairs."""
	w, h = image["width"], image["height"]
	y0 = int(h * 0.8)
	return [(x, y) for y in range(y0, h) for x in list(range(0, int(w * 0.3))) + list(range(int(w * 0.7), w))]


def hud_mask(with_hud, without_hud):
	"""The corner pixels in which the two shots differ, and the part of the corners they are."""
	corners = corner_pixels(with_hud)
	mask = [(x, y) for x, y in corners if differs(with_hud["rows"][y], without_hud["rows"][y], x * 3)]
	return mask, len(mask) / float(len(corners))


def mask_fraction(a, b, mask):
	"""The part of the mask's pixels in which a and b differ."""
	if not mask:
		return 0.0
	return sum(1 for x, y in mask if differs(a["rows"][y], b["rows"][y], x * 3)) / float(len(mask))


def file_editor_values(text):
	"""The keys of a script text's [editor] section, lower case, with their values."""
	values = {}
	section = ""
	for raw in text.splitlines():
		line = raw.split(";", 1)[0].strip()
		if line.startswith("[") and line.endswith("]"):
			section = line[1:-1].strip().lower()
		elif section == "editor" and "=" in line:
			key, value = line.split("=", 1)
			values[key.strip().lower()] = value.strip()
	return values


def errors(result):
	return result.lines("[tas_editor] error")


def run(h, options):
	session_basic.install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	# The second session ends with an unsaved bookmark: its recovery copy goes with the script.
	script = os.path.join(h.APPDATA, "tas_scripts", "tas_test_base.ltx")
	for path in (script + ".autosave", script + ".tmp"):
		if path not in h._added_files:
			h._added_files.append(path)
	h.install_saves({"tas_test_base": "cnpptower"})
	early = h.early_modes(options, "0")[0]
	checks = []

	probe, _ = session_basic.play(h, "view_camera_probe", PROBE_TEST, early, "vc_unused")
	problem = h.run_problem(probe)
	actor = None
	for line in probe.lines("[tas_editor] view actor "):
		m = ACTOR_LINE.match(line)
		if m:
			actor = [float(m.group(i)) for i in range(1, 6)]
	if problem or not actor:
		return [(False, "view_camera probe run: %s" % (problem or "no actor line"))]
	position, yaw = actor[0:3], actor[3]
	behind = [position[0] - 6 * math.sin(yaw), position[1] + 3, position[2] - 6 * math.cos(yaw)]
	target = [position[0], position[1] + 1.2, position[2]]
	far = [position[0] + 200, position[1] + 120, position[2] + 200]
	last = None
	for line in probe.lines("[tas_editor] path ticks="):
		last = int(line.split("ticks=", 1)[1].split()[0]) - 1
	# A split across the route where the actor stands at tick 50, facing its way (yaw in degrees).
	split = "%.3f,%.3f,%.3f,%.1f" % (position[0], position[1] + 1.0, position[2], math.degrees(yaw))
	text = VIEWS_TEST.replace("{last}", str(last if last else 722)).replace("{behind}", pose_text(behind, *look_at(behind, target))).replace("{far}", pose_text(far, *look_at(far, target))).replace("{split}", split)
	h.note("actor at %s yaw %.3f; behind %s; far %s" % (position, yaw, pose_text(behind, *look_at(behind, target)), pose_text(far, *look_at(far, target))))

	for name in SHOTS:
		h.remove_file(screenshot_path(h, name))
	views, _ = session_basic.play(h, "view_camera_views", text, early, "vc_unused")
	problem = h.run_problem(views)
	if problem:
		checks.append((False, "view_camera views run: %s" % problem))
	for line in views.lines("[tas_editor] "):
		if " view " in line or " cam" in line or "changer" in line or "hash" in line or "re-run" in line or "error" in line:
			h.note(line)
	steps = by_step(views)
	images = {}
	for name in SHOTS:
		image = h.load_image(screenshot_path(h, name))
		if image:
			images[name] = image
			h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % name))

	# Three views differ.
	problems = []
	fractions = []
	for a, b in (("vc_free", "vc_first"), ("vc_free", "vc_top"), ("vc_first", "vc_top")):
		if a not in images or b not in images:
			problems.append("no screenshot %s or %s" % (a, b))
			continue
		f = whole_fraction(images[a], images[b])
		fractions.append("%s/%s %.1f%%" % (a[3:], b[3:], f * 100))
		if f <= 0.05:
			problems.append("%s and %s differ in %.1f%% of the pixels" % (a, b, f * 100))
	checks.append((not problems, "three views differ (%s)" % ", ".join(fractions) + (": " + "; ".join(problems) if problems else "")))

	# HUD hidden outside first person.
	problems = []
	fractions = []
	if any(n not in images for n in ("vc_first", "vc_first_hide", "vc_free", "vc_free_show", "vc_top", "vc_top_show")):
		problems.append("screenshots missing: %s" % [n for n in SHOTS if n not in images])
	else:
		mask, part = hud_mask(images["vc_first"], images["vc_first_hide"])
		fractions.append("HUD %.1f%% of the corners" % (part * 100))
		if part <= 0.02:
			problems.append("first person: the HUD covers only %.2f%% of the corners" % (part * 100))
		for name in ("vc_free", "vc_top"):
			f = mask_fraction(images[name], images[name + "_show"], mask)
			fractions.append("%s %.0f%% of it not drawn" % (name[3:], f * 100))
			if f <= 0.25:
				problems.append("%s: the HUD's pixels differ from the shot with the HUD shown in only %.0f%%" % (name, f * 100))
	for step, wanted in (("free", "1"), ("top", "1"), ("follow", "1"), ("first", "0")):
		m = first_match(steps.get(step, []), VIEW_LINE)
		if not m or m.group(3) != wanted:
			problems.append("%s: hud_hidden=%s, wanted %s" % (step, m.group(3) if m else "?", wanted))
		# The mod's overlays are hidden while the editor's panels show, outside first person (F9).
		if not m or m.group(5) != wanted:
			problems.append("%s: overlays_hidden=%s, wanted %s" % (step, m.group(5) if m else "?", wanted))
		if not m or m.group(2) != wanted:
			problems.append("%s: camera_set=%s, wanted %s" % (step, m.group(2) if m else "?", wanted))
		m = first_match(steps.get(step, []), ACTOR_LINE)
		if not m or m.group(6) != wanted:
			problems.append("%s: actor visible=%s, wanted %s" % (step, m.group(6) if m else "?", wanted))
	checks.append((not problems, "hud hidden outside first person (%s)" % ", ".join(fractions) + (": " + "; ".join(problems) if problems else "")))

	# The camera does not change the path.
	problems = []
	first = first_match(steps.get("first_hash", []), HASH_LINE)
	free = first_match(steps.get("free_hash", []), HASH_LINE)
	if not first or not free:
		problems.append("missing hash line")
	else:
		if first.groups() != free.groups():
			problems.append("first person %s/%s, free camera %s/%s" % (first.group(1), first.group(2), free.group(1), free.group(2)))
		if int(free.group(1)) < 200:
			problems.append("only %s ticks" % free.group(1))
	reset_lines = steps.get("reset", [])
	identical = [int(l.rsplit("=", 1)[1]) for l in reset_lines if l.startswith("[tas_editor] re-run identical ticks=")]
	if not identical or identical[0] < 200:
		problems.append("re-run identical lines after the reset: %s (wanted one of at least 200 ticks)" % identical)
	differs = [l for l in views.lines("[tas_editor] ") if "re-run differs" in l]
	if differs:
		problems.append(differs[0])
	m = first_match(steps.get("free_hash", []), VIEW_LINE)
	if not m or m.group(1) != "free" or m.group(2) != "1":
		problems.append("the free camera was not in use after the reset")
	checks.append((not problems, "camera does not change the path" + (" (%s ticks, hash %s)" % (free.group(1), free.group(2)) if free else "") + (": " + "; ".join(problems) if problems else "")))

	# Sound muted while ticks run off real time.
	muted = [l for l in reset_lines if l.endswith("view sound muted")]
	restored = [l for l in reset_lines if l.endswith("view sound restored")]
	checks.append((bool(muted) and bool(restored), "sound muted off real time" + ("" if muted and restored else ": muted %d, restored %d lines after the reset" % (len(muted), len(restored)))))

	# Bookmark.
	problems = []
	m = first_match(steps.get("bookmark", []), VIEW_LINE)
	wanted = [float(v) for v in pose_text(behind, *look_at(behind, target)).split(",")]
	if not m:
		problems.append("no view line")
	else:
		got = [float(v) for v in m.group(7).split(",")]
		if any(abs(g - w) > 0.02 for g, w in zip(got, wanted)):
			problems.append("pose %s, wanted %s" % (m.group(7), wanted))
	checks.append((not problems, "bookmark restores the pose" + (": " + "; ".join(problems) if problems else "")))

	# The follow camera: behind the actor and near it, the body shown, the shot not first person's.
	problems = []
	m = first_match(steps.get("follow", []), VIEW_LINE)
	a = first_match(steps.get("follow", []), ACTOR_LINE)
	if not m or not a or m.group(1) != "follow":
		problems.append("no follow view line")
	else:
		cam = [float(v) for v in m.group(7).split(",")[:3]]
		body = [float(a.group(i)) for i in range(1, 4)]
		distance = math.sqrt(sum((c - b) ** 2 for c, b in zip(cam, body)))
		if not 1.0 <= distance <= 20.0:
			problems.append("camera %.1f m from the actor" % distance)
	if "vc_follow" in images and "vc_first" in images:
		f = whole_fraction(images["vc_follow"], images["vc_first"])
		if f <= 0.05:
			problems.append("follow and first person differ in %.1f%% of the pixels" % (f * 100))
	else:
		problems.append("no screenshot vc_follow or vc_first")
	checks.append((not problems, "follow camera near the actor" + (": " + "; ".join(problems) if problems else "")))

	# A bookmark saved after a verification: only [editor] changes, so the verification and the live
	# run stay and nothing is simulated again (spec 9, X3, X4).
	problems = []
	before = first_match(steps.get("verified", []), VERIFY_LINE)
	after = first_match(steps.get("bookmark_verified", []), VERIFY_LINE)
	if not before or before.group(1) != "VERIFIED":
		problems.append("verify=%s after tas_editor_verify" % (before.group(1) if before else "?"))
	if not after or (before and after.groups() != before.groups()):
		problems.append("after the bookmark: %s" % (after.group(0) if after else "no verify line"))
	# The lines after the dump of the "verified" step: the save is logged before the next step's mark.
	lines = steps.get("verified", [])
	saved_at = [i for i, l in enumerate(lines) if VERIFY_LINE.match(l)]
	lines = (lines[saved_at[0]:] if saved_at else []) + steps.get("same_program", []) + steps.get("same_program_done", []) + steps.get("bookmark_verified", [])
	rerun = [l for l in lines if l.startswith("[tas_editor] text bytes=") or l.startswith("[tas_editor] re-run")]
	if rerun:
		problems.append("the save ran the text again: %s" % rerun[0])
	if not [l for l in lines if l.startswith("[tas_editor] cam_bookmark save 2 ")]:
		problems.append("no 'cam_bookmark save 2' line")
	checks.append((not problems, "bookmark keeps the verification" + (": " + "; ".join(problems) if problems else "")))

	# A bookmark is an edit of the document (spec 9: bookmarks are kept in [editor]): the save writes it,
	# a save after a bookmark keeps the verified_ keys the save before it wrote, a second session loads
	# it, and a group cancelled after it keeps it.
	problems = []
	stored = [l for l in steps.get("bookmark_file", []) if l.startswith("[tas_editor] verification stored hash=")]
	keys = {}
	m = re.match(r"^\[tas_editor\] verification stored hash=(\S+) ticks=(\S+) finish=(\S+) env=(.*) pace=(\S+)$", stored[0]) if stored else None
	if not m:
		problems.append("no 'verification stored' line at the first save: %s" % stored)
	else:
		keys = {"verified_hash": m.group(1), "verified_ticks": m.group(2), "verified_finish": m.group(3), "verified_env": m.group(4), "verified_pace": m.group(5)}
	if len(stored) > 1:
		problems.append("the save after the bookmark wrote the keys again: %s" % stored[1])
	saved = [l for l in steps.get("bookmark_file", []) if l.startswith("[tas_editor] saved ")]
	if len(saved) != 2:
		problems.append("%d 'saved' lines, wanted 2" % len(saved))
	editor = file_editor_values(h.read_text(os.path.join(h.APPDATA, "tas_scripts", "tas_test_base.ltx")))
	for key in ("camera_1", "camera_2", "camera_3"):
		if not editor.get(key):
			problems.append("the file has no %s" % key)
	for key, value in keys.items():
		if editor.get(key) != value:
			problems.append("the file's %s is %r, the save before the bookmark wrote %r" % (key, editor.get(key), value))
	second = steps.get("second_session", [])
	if not [l for l in second if l.startswith("[tas_editor] cam_bookmark load 1 ")]:
		problems.append("the second session did not load bookmark 1: %s" % [l for l in second if "bookmark" in l])
	texts = [l for l in second if l.startswith("[tas_editor] text| ")]
	if not [l for l in texts if l.split("| ", 1)[1].strip().lower().startswith("camera_4")]:
		problems.append("the bookmark made in the cancelled group is not in the document")
	if [l for l in texts if l.split("| ", 1)[1].strip() == "use"]:
		problems.append("the cancelled group's item is still in the document")
	checks.append((not problems, "bookmark is an edit of the document" + (" (%s)" % ", ".join("%s=%s" % kv for kv in sorted(keys.items())) if not problems else ": " + "; ".join(problems))))

	# Edits that leave the program as it is (a split, a label, the undo and redo of the label) replace the
	# session's text without a run: the verdict and the path stay, nothing is simulated or reloaded.
	problems = []
	after = first_match(steps.get("same_program_done", []), VERIFY_LINE)
	if not before or not after or after.groups() != before.groups():
		problems.append("verdict after the edits: %s (before %s)" % (after.group(0) if after else "no verify line", before.group(0) if before else "none"))
	hash_before = first_match(steps.get("verified", []), HASH_LINE)
	hash_after = first_match(steps.get("same_program_done", []), HASH_LINE)
	if not hash_before or not hash_after or hash_before.groups() != hash_after.groups():
		problems.append("path %s, after the edits %s" % (hash_before.groups() if hash_before else None, hash_after.groups() if hash_after else None))
	lines = steps.get("same_program", [])
	for wanted in ("[tas_editor] split added ", "[tas_editor] edit tas_editor_label ", "[tas_editor] undo", "[tas_editor] redo"):
		if not [l for l in lines if l.startswith(wanted)]:
			problems.append("no line %r" % wanted)
	rerun = [l for l in lines + steps.get("same_program_done", []) if l.startswith("[tas_editor] text bytes=") or l.startswith("[tas_editor] simulate request")
		or l.startswith("[tas_editor] re-run") or "Resetting" in l]
	if rerun:
		problems.append("the text was run again: %s" % rerun[0])
	checks.append((not problems, "an edit that leaves the program keeps the verdict" + (": " + "; ".join(problems) if problems else "")))

	# The ray and the level changers.
	problems = []
	m = first_match(steps.get("free", []), RAY_LINE)
	if not m or m.group(1) == "none":
		problems.append("no ray hit")
	else:
		down = float(m.group(1))
		if not 1.5 <= down <= 2.5 or not m.group(3) or float(m.group(3)) < 0.7:
			problems.append("ray down %s normal %s" % (m.group(1), m.groups()[1:]))
	changers = [CHANGER_LINE.match(l) for l in steps.get("free", []) if CHANGER_LINE.match(l)]
	if not changers or not any(c.group(2) != "-" for c in changers):
		problems.append("changers %s" % [c.groups() for c in changers])
	checks.append((not problems, "level ray and changers (%d changers)" % len(changers) + (": " + "; ".join(problems) if problems else "")))

	# The bookmark keys (plan 3 Task 24): with the editor's view, Ctrl+F2 stores the shell's camera as
	# camera_2 and F2 puts it back in free mode; the path is the same (a bookmark is a quiet edit: it starts
	# no run). That no gameplay bind runs (F2 is use_medkit in the default controls) is not tested here: the
	# synthetic key reaches the editor's receiver only, and a recorded prediction could not show it anyway;
	# it holds because the editor's receiver captures the keyboard (TasEdInput.cpp).
	# "tas_editor_cam_bookmark load 2" while the editor owns the view acts on the shell's camera as well.
	problems = []
	keys_lines = steps.get("bookmark_keys", [])
	shell = first_match(keys_lines, SHELL_LINE)
	if not shell or shell.group(1) != "0" or shell.group(2) != SHELL_POSE:
		problems.append("after F2 the shell's camera is %s, wanted free at SHELL_POSE %s" % (shell.groups() if shell else None, SHELL_POSE))
	stored = [l.split("| ", 1)[1].strip() for l in keys_lines if l.startswith("[tas_editor] text| ")]
	stored = [t for t in stored if t.lower().replace(" ", "").startswith("camera_2=")]
	if not stored or stored[-1].replace(" ", "").split("=", 1)[1] != BOOKMARK_POSE:
		problems.append("the document's camera_2 is %s, wanted BOOKMARK_POSE %s" % (stored, BOOKMARK_POSE))
	hash_before = first_match(steps.get("bookmark_keys_before", []), HASH_LINE)
	hash_after = first_match(keys_lines, HASH_LINE)
	if not hash_before or not hash_after or hash_before.groups() != hash_after.groups():
		problems.append("path %s, after the keys %s" % (hash_before.groups() if hash_before else None, hash_after.groups() if hash_after else None))
	console = steps.get("bookmark_console", [])
	shell = first_match(console, SHELL_LINE)
	loaded = [l for l in console + keys_lines if l.startswith("[tas_editor] cam_bookmark load 2 ")]
	if not shell or shell.group(2) != SHELL_POSE or not [l for l in loaded if l.startswith("[tas_editor] cam_bookmark load 2 " + BOOKMARK_POSE)]:
		problems.append("the console's load 2 left the shell's camera at %s, wanted SHELL_POSE %s; its cam_bookmark load 2 lines %s, "
			"wanted BOOKMARK_POSE %s" % (shell.groups() if shell else None, SHELL_POSE, loaded, BOOKMARK_POSE))
	checks.append((not problems, "bookmark keys save and recall the editor's camera" + (" (camera_2=%s)" % BOOKMARK_POSE if not problems else ": " + "; ".join(problems))))

	problems = ["%s: %s" % (name, line) for name, result in (("probe", probe), ("views", views)) for line in errors(result)]
	checks.append((not problems, "no error line" + (": " + "; ".join(problems) if problems else "")))
	return checks
