"""The editor's interface follows its scale and the resolution (Task 11 of plan 2, amendment U4).

One game start at 1280 by 720, in the main menu: "tas_editor_ui_scale 1.5", the demo page
session_full, a screenshot; then "vid_mode 1024x768" and "vid_restart", a screenshot. The top bar
is 44 pixels at the reference height of 1080 times height / 1080 times the interface scale: 44 at
720 and 46.9 at 768 (within 1 pixel). It is measured on the pictures by scanning the bar's third
column down from its top for the panel colour and the bar's bottom line (ui_render.top_bar_height);
the second picture also shows that the atlas and the page were rebuilt after the device reset.
"""
import importlib.util
import os

# The pixel helpers of ui_render.py, loaded from its file as the harness loads scenarios.
_spec = importlib.util.spec_from_file_location("tas_scenario_ui_render_helpers", os.path.join(os.path.dirname(os.path.abspath(__file__)), "ui_render.py"))
ui_render = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(ui_render)

NAME = "ui_rescale"
ORDER = 201

TEST = """@log ui_rescale begin
@timeout 240
@wait_menu
@wait_frames 10
tas_editor_ui_scale 1.5
tas_editor_ui demo session_full
@wait_frames 5
tas_editor_ui screenshot ui_rescale_720
@wait_frames 5
vid_mode 1024x768
vid_restart
@wait_frames 20
tas_editor_ui screenshot ui_rescale_768
@wait_frames 5
tas_editor_ui demo off
tas_editor_ui_scale 1
@log ui_rescale end
@flush
quit
"""

SCALE = 1.5


def run(h, options):
	for name in ("ui_rescale_720", "ui_rescale_768"):
		h.remove_file(ui_render.screenshot_path(h, name))
	h.install_test("ui_rescale", TEST)
	h.write_config({}, "ui_rescale")
	result = h.run_game()
	problem = h.run_problem(result)
	if problem:
		return [(False, "ui_rescale run: %s" % problem)]
	layout = {}
	last = None
	for line in result.lines("[tas_editor] "):
		m = ui_render.LAYOUT.match(line)
		if m:
			last = m.groups()
		m = ui_render.SHOT.match(line)
		if m:
			layout[m.group(1)] = last
		if line.startswith("[tas_editor] demo ") or line.startswith("[tas_editor] screenshot") or "error" in line:
			h.note(line)
	checks = []
	panel = ui_render.blended(ui_render.PANEL_FILL, ui_render.DEMO_SKY)
	for name, height, text in (("ui_rescale_720", 720, "scale applied"), ("ui_rescale_768", 768, "rebuilt after resolution change")):
		image = ui_render.take(h, name)
		wanted = 44.0 * height / 1080 * SCALE
		if not image:
			checks.append((False, "%s: no screenshot" % text))
			continue
		if image["height"] != height:
			checks.append((False, "%s: the picture is %d high, wanted %d" % (text, image["height"], height)))
			continue
		if not layout.get(name):
			checks.append((False, "%s: no layout line" % text))
			continue
		top = ui_render.box(layout[name][0])
		got = ui_render.top_bar_height(h, image, top, panel)
		ok = abs(got - wanted) <= 1
		checks.append((ok, "%s (top bar %d px, wanted %.1f)" % (text, got, wanted)))
	return checks
