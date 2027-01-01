"""Review follow-ups of the editing session in the game (fix round 2 of Task 14 of plan 2: S7-02, M2,
M5, M6, M7).

The project is session_basic's tas_test_base, early start mode 0, one game start:
1. In the main menu, before any session: "tas_editor_ui panels 0" is refused ("panels none (no
   session frame)"); the session opened after it shows its outline (M6).
2. Esc held for 0.7 s, then let go: the menu is open ("Resume" drawn): Esc does not repeat (M5).
   Esc again closes it.
3. First person (key 3): with the panels shown the mod's overlays are hidden (the view dump's
   overlays_hidden=1); with the panels hidden ("tas_editor_ui panels 0") they are drawn
   (overlays_hidden=0) (M2, spec F9). Panels back, the follow camera (key 2).
4. "tas_editor_reset": while the boot loads the level ("@wait editor booting") a screenshot
   (reset_mid), "tas_editor_ui rect text:toasts:Resetting" and a dump: the panels and the toast are
   drawn (the dump's drawn=1) (S7-02, spec 7.8).
5. "tas_editor_close stay": the session ends in the level (it was opened under the main menu); a dump
   afterwards: the cursor is hidden (cursor=0) (M7).

Checks: one per point; no "[tas_editor] error" line. The screenshot is written as a PNG file to
intermediate/tas_tests/screenshots/reset_mid.png.
"""
import importlib.util
import os
import re

_spec = importlib.util.spec_from_file_location("tas_scenario_session_basic_helpers_ef", os.path.join(os.path.dirname(os.path.abspath(__file__)), "session_basic.py"))
session_basic = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(session_basic)

NAME = "editor_followups"
ORDER = 233

TEST = """@log editor_followups begin
@timeout 150
@wait_menu
@log editor_followups panels
tas_editor_ui panels 0
tas_editor_open tas_test_base
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 3
tas_editor_ui rect panel:outline
@log editor_followups esc
tas_editor_ui key kESCAPE
@wait_ms 700
tas_editor_ui keyup kESCAPE
@wait_frames 3
tas_editor_ui rect text:screen:Resume
tas_editor_ui key kESCAPE
tas_editor_ui keyup kESCAPE
@wait_frames 3
@log editor_followups first
tas_editor_ui key k3
tas_editor_ui keyup k3
@wait_frames 5
tas_editor_view_dump
@log editor_followups hidden
tas_editor_ui panels 0
@wait_frames 5
tas_editor_view_dump
tas_editor_ui panels 1
tas_editor_ui key k2
tas_editor_ui keyup k2
@wait_frames 5
@log editor_followups reset
tas_editor_reset
@wait editor booting
@wait_frames 3
tas_editor_ui screenshot reset_mid
tas_editor_ui rect text:toasts:Resetting
tas_editor_dump
@wait editor edit
@log editor_followups stay
tas_editor_close stay
@wait editor idle
@wait_frames 5
tas_editor_dump
@log editor_followups end
@flush
quit
"""

STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
DRAWN_LINE = re.compile(r"^\[tas_editor\] model can_undo=\d busy=\d+ drawn=(\d)$")
VIEW_LINE = re.compile(r"^\[tas_editor\] view cam=(\S+) .* overlays_hidden=(\d) ")
CURSOR_LINE = re.compile(r"^\[tas_editor\] input .* cursor=(\d) ")


def by_step(result):
	found = {}
	step = None
	for line in result.log_text.splitlines():
		line = line.strip()
		if line.startswith("[tas_test] editor_followups "):
			step = line.split("editor_followups ", 1)[1].strip()
			found[step] = []
			continue
		if step:
			found[step].append(line)
	return found


def first(pattern, lines):
	for line in lines:
		m = pattern.match(line)
		if m:
			return m
	return None


def shown(lines, name):
	return any(l.startswith("[tas_editor] rect %s " % name) and " none (" not in l for l in lines)


def run(h, options):
	session_basic.install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.install_saves({"tas_test_base": "cnpptower"})
	shot = "reset_mid"
	h.remove_file(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot))
	h.install_test("editor_followups", TEST)
	h.write_config(session_basic.overrides("0"), "editor_followups")
	result = h.run_game()
	checks = []
	problem = h.run_problem(result)
	if problem:
		checks.append((False, "editor_followups run: %s" % problem))
	for line in result.lines("[tas_editor] "):
		if any(w in line for w in ("panels", "rect ", "view cam", "state=", "drawn=", "cursor=", "toast", "screenshot", "error")):
			h.note(line)
	steps = by_step(result)

	panels = steps.get("panels", [])
	ok = "[tas_editor] panels none (no session frame)" in panels and shown(panels, "panel:outline")
	checks.append((ok, "tas_editor_ui panels without a session frame is refused, the next session shows its panels" + ("" if ok else ": %s" % [l for l in panels if "panels" in l or "outline" in l])))

	ok = shown(steps.get("esc", []), "text:screen:Resume")
	checks.append((ok, "Esc held does not repeat: the menu stays open" + ("" if ok else ": %s" % [l for l in steps.get("esc", []) if "Resume" in l])))

	a, b = first(VIEW_LINE, steps.get("first", [])), first(VIEW_LINE, steps.get("hidden", []))
	ok = bool(a and b and a.group(2) == "1" and b.group(2) == "0")
	checks.append((ok, "in first person the mod's overlays are drawn only with the panels hidden" + ("" if ok else ": %s / %s" % (a and a.group(0), b and b.group(0)))))

	reset = steps.get("reset", [])
	state, drawn = first(STATE_LINE, reset), first(DRAWN_LINE, reset)
	image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot))
	if image:
		h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % shot))
	ok = bool(state and state.group(1) == "booting" and drawn and drawn.group(1) == "1" and shown(reset, "text:toasts:Resetting") and image)
	checks.append((ok, "during a reset the panels stay with a toast Resetting" + ("" if ok else ": state %s, drawn %s, toast %s, screenshot %s" % (state and state.group(1), drawn and drawn.group(1), shown(reset, "text:toasts:Resetting"), bool(image)))))

	stay = steps.get("stay", [])
	cursor = first(CURSOR_LINE, stay)
	state = first(STATE_LINE, stay)
	ok = bool(cursor and state and state.group(1) == "idle" and cursor.group(1) == "0")
	checks.append((ok, "a session that ends in the level leaves no cursor" + ("" if ok else ": state %s, %s" % (state and state.group(1), cursor and cursor.group(0)))))

	errors = result.lines("[tas_editor] error")
	checks.append((not errors, "editor_followups no error line" + ("" if not errors else ": " + "; ".join(errors))))
	return checks
