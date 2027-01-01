"""The game draws the front end's draw lists (Task 11 of plan 2, spec 4.5, 12, amendments U1, U3, U4).

One game start at 1280 by 720. In the main menu and then in a loaded level (a copy of the user's
cnpptower save) the console command "tas_editor_ui demo <page>" shows a preview page of the front
end with the fake model's data, drawn by the game's renderers, and "tas_editor_ui screenshot
<name>" writes the back buffer to <APPDATA>/screenshots/tas_test_<name>.tga. The pages are
widgets and session_full, the same pages the preview tool draws (xr_3da/tests/preview_pages).

The engine logs where the page put its parts: "[tas_editor] demo layout top=x0,y0,x1,y1
play=x0,y0,x1,y1 name=x0,y0,x1,y1", the top bar, the play button's accent disc and the ink of the
script name. Checks on the pictures:
- widgets: the engine logs "[tas_editor] demo layout widgets fill=x0,y0,x1,y1 play=x0,y0,x1,y1",
  the "Live run" button in its normal state and the filled play icon button; the button's fill
  left of its text has the colour kVerified and the disc below its glyph kAccent (tolerance 12),
  and the picture is not uniform;
- session_full: the top bar's background is the panel fill blended over the demo's sky (tolerance
  12 per channel), the play button's disc has the accent colour (tolerance 12), a row of the
  script name holds a white text pixel, and the picture is not uniform.

The screenshots are also written as PNG files to intermediate/tas_tests/screenshots/ for looking at
them next to the preview tool's images.
"""
import os
import re

NAME = "ui_render"
ORDER = 200

LONG_PAGE = "p" * 200          # an unknown page name longer than any error buffer of the demo

TEST = """@log ui_render begin
@timeout 300
@wait_menu
@wait_frames 10
tas_editor_ui demo %s
@wait_frames 2
tas_editor_ui demo widgets
@wait_frames 5
tas_editor_ui screenshot ui_menu_widgets
@wait_frames 5
tas_editor_ui demo session_full
@wait_frames 5
tas_editor_ui screenshot ui_menu_session
@wait_frames 5
tas_editor_ui demo off
start server(tas_test_ui/single/alife/load) client(localhost)
@wait_level
@wait_frames 30
tas_editor_ui demo widgets
@wait_frames 5
tas_editor_ui screenshot ui_level_widgets
@wait_frames 5
tas_editor_ui demo session_full
@wait_frames 5
tas_editor_ui screenshot ui_level_session
@wait_frames 5
tas_editor_ui demo off
@log ui_render end
@flush
quit
""" % LONG_PAGE

LAYOUT = re.compile(r"^\[tas_editor\] demo layout top=(\S+) play=(\S+) name=(\S+)")
WIDGETS_LAYOUT = re.compile(r"^\[tas_editor\] demo layout widgets fill=(\S+) play=(\S+)")
SHOT = re.compile(r"^\[tas_editor\] screenshot (\S+) (\d+)x(\d+)")

PANEL_FILL = 0xE00E1116      # ui::kPanelFill
DEMO_SKY = 0xFF1C2229        # the stand-in level's sky of the session pages (preview_pages/session.cpp)
ACCENT = 0xFF35D6FF          # ui::kAccent
VERIFIED = 0xFF39FF14        # ui::kVerified
TOLERANCE = 12


def rgb(color):
	return (color >> 16) & 0xFF, (color >> 8) & 0xFF, color & 0xFF


def blended(over, under):
	"""A straight-alpha colour over an opaque one, as the renderer blends."""
	a = ((over >> 24) & 0xFF) / 255.0
	return tuple(int(round(o * a + u * (1 - a))) for o, u in zip(rgb(over), rgb(under)))


def near(p, q, tolerance=TOLERANCE):
	return all(abs(a - b) <= tolerance for a, b in zip(p, q))


def box(text):
	return [int(round(float(v))) for v in text.split(",")]


def screenshot_path(h, name):
	return os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % name)


def take(h, name):
	"""Loads a screenshot of this run and keeps a PNG copy of it; None when there is none."""
	image = h.load_image(screenshot_path(h, name))
	if image:
		h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % name))
	return image


def colours(image, step=3):
	seen = set()
	for y in range(0, image["height"], step):
		row = image["rows"][y]
		for x in range(0, image["width"], step):
			seen.add(row[x * 3:x * 3 + 3])
	return len(seen)


def top_bar_height(h, image, top, panel):
	"""The top bar's height in the picture, from its third column: the rows from the bar's first row
	down that have the panel colour (within 4), and the bar's lighter inner line under them.

	The panel's drop shadow over the sky right below the bar has nearly the panel's colour, so the
	scan does not take the usual tolerance but stops at the bar's bottom line."""
	x = top[0] + 2
	y = top[1]
	while y < image["height"] and near(h.pixel(image, x, y), panel, 4):
		y += 1
	if y < image["height"] and all(c >= p + 6 for c, p in zip(h.pixel(image, x, y), panel)):
		y += 1
	return y - top[1]


def widgets_problems(h, image, layout):
	"""What is wrong with a picture of the page widgets; empty when nothing is."""
	if not image:
		return ["no screenshot"]
	if not layout:
		return ["no layout line"]
	fill, play = [box(t) for t in layout]
	problems = []
	if colours(image) < 50:
		problems.append("the picture is (nearly) uniform: %d colours" % colours(image))
	# The button's fill between its rounded left edge and its centred text.
	at = (fill[0] + max(3, (fill[2] - fill[0]) // 12), (fill[1] + fill[3]) // 2)
	got = h.pixel(image, *at)
	if not near(got, rgb(VERIFIED)):
		problems.append("button fill at %s is %s, wanted %s" % (at, got, rgb(VERIFIED)))
	# The disc's lower part, below the play glyph.
	at = ((play[0] + play[2]) // 2, (play[1] + 3 * play[3]) // 4 + 1)
	got = h.pixel(image, *at)
	if not near(got, rgb(ACCENT)):
		problems.append("play disc at %s is %s, wanted %s" % (at, got, rgb(ACCENT)))
	return problems


def session_problems(h, image, layout):
	"""What is wrong with a picture of the page session_full; empty when nothing is."""
	if not image:
		return ["no screenshot"]
	if not layout:
		return ["no layout line"]
	top, play, name = [box(t) for t in layout]
	problems = []
	if colours(image) < 50:
		problems.append("the picture is (nearly) uniform: %d colours" % colours(image))
	panel = blended(PANEL_FILL, DEMO_SKY)
	at = (top[0] + 2, (top[1] + top[3]) // 2)
	got = h.pixel(image, *at)
	if not near(got, panel):
		problems.append("top bar at %s is %s, wanted %s" % (at, got, panel))
	# The disc's lower part, below the play glyph.
	at = ((play[0] + play[2]) // 2, (play[1] + 3 * play[3]) // 4 + 1)
	got = h.pixel(image, *at)
	if not near(got, rgb(ACCENT)):
		problems.append("play disc at %s is %s, wanted %s" % (at, got, rgb(ACCENT)))
	white = None
	for y in range(name[1], name[3]):
		for x in range(name[0], name[2]):
			if min(h.pixel(image, x, y)) >= 200:
				white = (x, y)
				break
		if white:
			break
	if not white:
		problems.append("no white text pixel in the script name %s" % (name,))
	return problems


def run(h, options):
	h.install_saves({"tas_test_ui": "cnpptower"})
	for name in ("ui_menu_widgets", "ui_menu_session", "ui_level_widgets", "ui_level_session"):
		h.remove_file(screenshot_path(h, name))
	h.install_test("ui_render", TEST)
	h.write_config({}, "ui_render")
	result = h.run_game(300)
	checks = []
	problem = h.run_problem(result)
	if problem:
		return [(False, "ui_render run: %s" % problem)]

	layout = {}
	last = None
	widgets_layout = {}
	last_widgets = None
	for line in result.lines("[tas_editor] "):
		m = LAYOUT.match(line)
		if m:
			last = m.groups()
		m = WIDGETS_LAYOUT.match(line)
		if m:
			last_widgets = m.groups()
		m = SHOT.match(line)
		if m:
			layout[m.group(1)] = last
			widgets_layout[m.group(1)] = last_widgets
		if line.startswith("[tas_editor] demo ") or line.startswith("[tas_editor] screenshot") or "error" in line:
			h.note(line)

	unknown = [l for l in result.lines("[tas_editor] error: no page ")]
	checks.append((len(unknown) == 1 and len(unknown[0]) < 200,
		"unknown demo page reported, the game goes on" + ("" if len(unknown) == 1 else ": %d error lines" % len(unknown))))

	widget_problems = []
	for name in ("ui_menu_widgets", "ui_level_widgets"):
		widget_problems += ["%s: %s" % (name, p) for p in widgets_problems(h, take(h, name), widgets_layout.get(name))]
	checks.append((not widget_problems, "demo widgets drawn" + (": " + "; ".join(widget_problems) if widget_problems else "")))

	for name, where in (("ui_menu_session", "menu"), ("ui_level_session", "level")):
		problems = session_problems(h, take(h, name), layout.get(name))
		text = "demo session drawn in %s" % where
		checks.append((not problems, text + (": " + "; ".join(problems) if problems else "")))
	return checks
