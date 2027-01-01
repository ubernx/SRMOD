"""Who owns the view of the editing session (fix round 1 of Task 14 of plan 2): the console camera
leaves no unseen editor acting, a live run is watched in first person, and with the panels hidden
in first person the game's frame is the game's own apart from what the shell draws on purpose.

The project is session_basic's tas_test_base, early start mode 0, one game start, everything through
"tas_editor_ui" and the console:
1. every node selected (Ctrl+A), "tas_editor_cam free", a Delete key event: the dump still has every
   node; "tas_editor_cam editor", a Delete key event: only the start is left;
2. "tas_editor_view_dump" before, during ("@wait editor live") and after "tas_editor_live realtime";
3. Home and "tas_editor_project" of the actor's start in the follow view; first person (key 3),
   "tas_editor_ui panels 0", a screenshot (editor_view_fp_panels0), the rects of the panels and
   "tas_editor_view_dump".

Checks: "console camera: a Delete key changes nothing"; "tas_editor_cam editor: Delete deletes the
selection"; "a live run is watched in first person" (during it the view's dump has camera_set=0 and
hud_hidden=0, before and after camera_set=1 and hud_hidden=1); "panels hidden in first person: the
game's own frame" (no panel rectangle but the top bar's, the game's camera, HUD and overlays; the
actor's start projected on the screen in the follow view before); no error line. The screenshot is written to
intermediate/tas_tests/screenshots/editor_view_fp_panels0.png.
"""
import importlib.util
import os
import re

_spec = importlib.util.spec_from_file_location("tas_scenario_session_basic_helpers_ev", os.path.join(os.path.dirname(os.path.abspath(__file__)), "session_basic.py"))
session_basic = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(session_basic)

NAME = "editor_view"
ORDER = 226
SHOT = "editor_view_fp_panels0"

TEST = """@log editor_view begin
@timeout 200
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 2
tas_editor_ui key kLCONTROL
tas_editor_ui key kA
tas_editor_ui keyup kA
tas_editor_ui keyup kLCONTROL
@wait_frames 2
tas_editor_cam free
@wait_frames 2
tas_editor_ui key kDELETE
tas_editor_ui keyup kDELETE
@wait_frames 5
@wait editor edit
@log editor_view console
tas_editor_dump
tas_editor_cam editor
@wait_frames 3
tas_editor_ui key kDELETE
tas_editor_ui keyup kDELETE
@wait_frames 5
@wait editor edit
@log editor_view editor
tas_editor_dump
@log editor_view live before
tas_editor_view_dump
tas_editor_live realtime
@wait editor live
@wait_frames 10
@log editor_view live during
tas_editor_view_dump
@wait editor edit
@wait_frames 3
@log editor_view live after
tas_editor_view_dump
tas_editor_ui key kHOME
tas_editor_ui keyup kHOME
@wait_frames 2
@wait editor edit
@wait_frames 20
@log editor_view project
tas_editor_project 555.06 151.6 205.1
tas_editor_ui key k3
tas_editor_ui keyup k3
@wait_frames 3
tas_editor_ui panels 0
@wait_frames 10
@log editor_view panels
tas_editor_ui screenshot """ + SHOT + """
@wait_frames 3
tas_editor_ui rect panel:top_bar
tas_editor_ui rect panel:outline
tas_editor_ui rect panel:inspector
tas_editor_ui rect panel:palette
tas_editor_ui rect panel:timeline
tas_editor_view_dump
@log editor_view end
@flush
quit
"""

STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) ")
VIEW_LINE = re.compile(r"^\[tas_editor\] view cam=\S+ camera_set=(\d) hud_hidden=(\d) body_forced=\d overlays_hidden=(\d) ")
RECT_LINE = re.compile(r"^\[tas_editor\] rect panel:(\S+) (.*)$")
PROJECT_LINE = re.compile(r"^\[tas_editor\] project (-?[\d.]+),(-?[\d.]+) depth=")


def by_step(result):
	"""The lines after each "@log editor_view <name>", by name."""
	found = {}
	step = None
	for line in result.log_text.splitlines():
		line = line.strip()
		if line.startswith("[tas_test] editor_view "):
			step = line.split("editor_view ", 1)[1].strip()
			found[step] = []
			continue
		if step:
			found[step].append(line)
	return found


def nodes_of(lines):
	"""The node lines of the first dump in lines; -1 without a dump."""
	if not any(STATE_LINE.match(l) for l in lines):
		return -1
	count = 0
	for line in lines:
		if line.startswith("[tas_editor] dump end"):
			break
		if NODE_LINE.match(line):
			count += 1
	return count


def view_of(lines):
	"""(camera_set, hud_hidden, overlays_hidden) of the first view dump in lines, or None."""
	for line in lines:
		m = VIEW_LINE.match(line)
		if m:
			return tuple(int(g) for g in m.groups())
	return None


def run(h, options):
	session_basic.install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.install_saves({"tas_test_base": "cnpptower"})
	script_path = os.path.join(h.APPDATA, "tas_scripts", "tas_test_base.ltx")
	h.remove_file(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % SHOT))
	h.install_test("editor_view", TEST)
	h.write_config(session_basic.overrides("0"), "editor_view")
	result = h.run_game()
	h.remove_file(script_path + ".autosave")
	checks = []
	problem = h.run_problem(result)
	if problem:
		checks.append((False, "editor_view run: %s" % problem))
	for line in result.lines("[tas_editor] "):
		if any(word in line for word in (" rect ", " view cam=", " cam ", "live camera", " project ", "error", "state=")):
			h.note(line)
	steps = by_step(result)

	before = nodes_of(steps.get("console", []))
	checks.append((before > 1, "console camera: a Delete key changes nothing (%d nodes)" % before))
	after = nodes_of(steps.get("editor", []))
	checks.append((after == 1 and before > 1, "tas_editor_cam editor: Delete deletes the selection (%d nodes after)" % after))

	views = [view_of(steps.get(name, [])) for name in ("live before", "live during", "live after")]
	ok = views[0] is not None and views[0][:2] == (1, 1) and views[1] is not None and views[1][:2] == (0, 0) and views[2] is not None and views[2][:2] == (1, 1)
	checks.append((ok, "a live run is watched in first person (camera_set, hud_hidden before %s, during %s, after %s)" % tuple(v[:2] if v else None for v in views)))

	panels = steps.get("panels", [])
	rects = {}
	for line in panels:
		m = RECT_LINE.match(line)
		if m:
			rects[m.group(1)] = not m.group(2).startswith("none")
	view = view_of(panels)
	projected = [PROJECT_LINE.match(l) for l in steps.get("project", [])]
	projected = [m for m in projected if m]
	on_screen = bool(projected) and 0 <= float(projected[0].group(1)) <= 1280 and 0 <= float(projected[0].group(2)) <= 720
	shown = sorted(name for name, present in rects.items() if present)
	ok = shown == ["top_bar"] and view is not None and view == (0, 0, 0) and on_screen
	checks.append((ok, "panels hidden in first person: the game's own frame (panels %s, camera_set, hud_hidden, overlays_hidden %s, projected %s)" % (shown, view, projected[0].group(0) if projected else None)))

	image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % SHOT))
	if image:
		h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % SHOT))
	checks.append((bool(image), "editor_view screenshot written"))

	errors = [l for l in result.lines("[tas_editor] error")] + [l for l in result.lines("[tas_editor] ") if " none (" in l and "rect panel:" not in l]
	checks.append((not errors, "editor_view no error line" + ("" if not errors else ": " + "; ".join(errors))))
	return checks
