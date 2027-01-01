"""The editor's world layer is depth-tested with the camera that drew the scene (fix round 2 of
Task 14 of plan 2, D1).

The scene's depth is written with the engine's projection (near 0.2 m, the weather's far plane);
the world layer's depth-tested pass must project with the same matrices, else a mark on or near
level geometry fails the test and only its faint see-through copy (25 %) is drawn.

The project is session_basic's tas_test_base (the actor on the roof of the Stancia tower), 1280 by
720, early start mode 0. One game start per renderer (the test configuration's, renderer_r1; others
by TAS_RENDERERS). The project is opened, Home puts the playhead and the follow camera at the start, the
pointer rests on the outline, and four seconds later (the opening glide has ended) a screenshot is
taken ("tas_editor_ui screenshot depth_<renderer>"), in the frame whose camera the rectangles below
are read from. "tas_editor_ui rect trail:<metres>" gives, for the
trail that far from the playhead's sample, its screen point, the colour of the trail's core there
and whether level geometry stands between the camera and it (a ray of the static level from the
frame's eye: "[tas_editor] trail <metres> tick=<t> core=<RRGGBB> occluded=<0|1> distance=<m>").
"tas_editor_ui rect below:3" puts the glue's test mark (a magenta square of half a metre, drawn in
both passes of the world layer as the trail is) three metres below the actor's feet, under the roof
it stands on, and prints the same facts for it ("[tas_editor] mark below:3 core=FF00FF
occluded=<0|1> ..."); it is asked once a few frames before the screenshot (so that it is drawn) and
again with it (for its point in that frame).

Checks per renderer: "a trail point on the ground has the full strength of the depth-tested pass"
(every visible, not occluded point of the trail on the roof, 2 to 6 m ahead, has the core's colour
within 56 per channel at a pixel within 6 pixels of its point); "a mark behind level geometry is drawn by the
see-through pass only" (the mark is occluded, and its pixel is not the mark's colour); "no error
line". Trail points farther on are logged too. The screenshots are written as PNG files to
intermediate/tas_tests/screenshots/depth_<renderer>.png.
"""
import importlib.util
import os
import re

_spec = importlib.util.spec_from_file_location("tas_scenario_session_basic_helpers_wd", os.path.join(os.path.dirname(os.path.abspath(__file__)), "session_basic.py"))
session_basic = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(session_basic)

NAME = "world_depth"
ORDER = 227

NEAR = ["2", "3", "4", "5", "6"]
FAR = ["8", "10", "12", "14", "16"]
# The test configuration's renderer. TAS_RENDERERS (names separated by commas) asks for others:
# renderer_r2 does not start in lane D's game copy (a fatal "bad node in heap" in its level load,
# before the editor runs), see the report of fix round 2 of Task 14.
RENDERERS = [r for r in os.environ.get("TAS_RENDERERS", "renderer_r1").split(",") if r]
TOLERANCE = 56

TEST = """@log world_depth begin
@timeout 200
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_ui at panel:outline
tas_editor_ui key kHOME
tas_editor_ui keyup kHOME
@wait_frames 2
@wait editor edit
@wait_ms 4000
tas_editor_ui rect below:3
@wait_frames 3
@log world_depth shot
tas_editor_ui screenshot depth_{renderer}
tas_editor_ui rect below:3
{rects}
@wait_frames 3
tas_editor_close
@wait_menu
@log world_depth end
@flush
quit
"""

RECT_LINE = re.compile(r"^\[tas_editor\] rect trail:(\S+) (\d+),(\d+),(\d+),(\d+)$")
MARK_LINE = re.compile(r"^\[tas_editor\] mark below:(\S+) core=([0-9A-F]{6}) occluded=(\d) distance=([\d.]+)$")
MARK_RECT = re.compile(r"^\[tas_editor\] rect below:\S+ (\d+),(\d+),(\d+),(\d+)$")
TRAIL_LINE = re.compile(r"^\[tas_editor\] trail (\S+) tick=(\d+) core=([0-9A-F]{6}) occluded=(\d) distance=([\d.]+)$")


def colour(text):
	return int(text[0:2], 16), int(text[2:4], 16), int(text[4:6], 16)


RADIUS = 6


def near_core(image, h, x, y, core):
	"""The pixel nearest to the core's colour within RADIUS pixels of (x, y): its largest channel
	difference. The world layer thins the trail to a polyline on the screen, so a sample's own point
	can lie a few pixels beside the drawn line; a pass that fails the depth test leaves no pixel of
	the core's colour anywhere near it (its see-through copy is a quarter of it over the scene)."""
	best = 999
	for dy in range(-RADIUS, RADIUS + 1):
		for dx in range(-RADIUS, RADIUS + 1):
			px, py = x + dx, y + dy
			if 0 <= px < image["width"] and 0 <= py < image["height"]:
				p = h.pixel(image, px, py)
				best = min(best, max(abs(p[k] - core[k]) for k in range(3)))
	return best


def run(h, options):
	session_basic.install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.install_saves({"tas_test_base": "cnpptower"})
	h.move_config_file_aside("main.ltx")
	checks = []
	rects = "\n".join("tas_editor_ui rect trail:%s" % m for m in NEAR + FAR)
	for renderer in RENDERERS:
		prefix = "world depth %s: " % renderer
		shot = "depth_%s" % renderer
		h.remove_file(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot))
		test = "world_depth_%s" % renderer
		h.install_test(test, TEST.replace("{rects}", rects).replace("{renderer}", renderer))
		values = session_basic.overrides("0")
		values["renderer"] = renderer
		h.write_config(values, test)
		result = h.run_game()
		problem = h.run_problem(result)
		if problem:
			checks.append((False, prefix + "run: %s" % problem))
		points = {}
		for line in result.lines("[tas_editor] "):
			m = RECT_LINE.match(line)
			if m:
				points.setdefault(m.group(1), {})["xy"] = ((int(m.group(2)) + int(m.group(4))) // 2, (int(m.group(3)) + int(m.group(5))) // 2)
			m = TRAIL_LINE.match(line)
			if m:
				points.setdefault(m.group(1), {}).update({"tick": int(m.group(2)), "core": colour(m.group(3)), "occluded": m.group(4) == "1", "distance": float(m.group(5))})
			m = MARK_LINE.match(line)
			if m:
				points.setdefault("below", {}).update({"core": colour(m.group(2)), "occluded": m.group(3) == "1", "distance": float(m.group(4))})
			m = MARK_RECT.match(line)
			if m:
				points.setdefault("below", {})["xy"] = ((int(m.group(1)) + int(m.group(3))) // 2, (int(m.group(2)) + int(m.group(4))) // 2)
			if " trail " in line or " rect trail:" in line or " below:" in line:
				h.note("%s: %s" % (renderer, line))
		image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot))
		if image:
			h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % shot))
		if not image:
			checks.append((False, prefix + "the screenshot %s was not written" % shot))
			continue
		measured = {}
		for name, p in points.items():
			if "xy" in p and "core" in p:
				measured[name] = near_core(image, h, p["xy"][0], p["xy"][1], p["core"])
				h.note("%s: trail %s at %s core %s occluded %s: difference %d" % (renderer, name, p["xy"], p["core"], p["occluded"], measured[name]))
		visible = [n for n in NEAR if n in measured and not points[n]["occluded"]]
		weak = ["%s m (%d)" % (n, measured[n]) for n in visible if measured[n] > TOLERANCE]
		ok = bool(visible) and not weak
		text = prefix + "a trail point on the ground has the full strength of the depth-tested pass"
		checks.append((ok, text + (" (%d points)" % len(visible) if ok else ": %s" % ("no visible point" if not visible else "faint at " + ", ".join(weak)))))
		mark = points.get("below", {})
		text = prefix + "a mark behind level geometry is drawn by the see-through pass only"
		if "below" not in measured:
			checks.append((False, text + ": no mark (%s)" % mark))
		else:
			ok = mark["occluded"] and measured["below"] > TOLERANCE
			checks.append((ok, text + (" (difference %d)" % measured["below"] if ok else ": occluded %s, difference %d" % (mark["occluded"], measured["below"]))))
		errors = [l for l in result.lines("[tas_editor] error")]
		checks.append((not errors, prefix + "no error line" + ("" if not errors else ": " + "; ".join(errors))))
	return checks
