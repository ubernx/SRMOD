"""Leaving the editing session with unsaved edits asks first (fix round 1 of Task 14 of plan 2).

The project is session_basic's tas_test_base. One game start, early start mode 0: the base project
opened, every node after the start selected (Ctrl+A) and deleted (an unsaved edit), then the menu
(Esc) and its "Exit without saving", all through "tas_editor_ui". The menu then asks in its panel
("Unsaved changes will be lost.", "Discard and exit", "Cancel"): the session is still open. Cancel
returns to the menu and keeps the edit; "Exit without saving" again and "Discard and exit" close
the session to the project browser (fix round 2: the exits go where their names say), and the
script's file on disk is the one installed before the run.

Since Task 18 of plan 2 (play test P19) the question is a panel in the middle of the screen with its
whole text ("Exit to the project browser without saving?", "Unsaved changes will be lost.", the
buttons "Discard and exit" and "Cancel").

Checks: "the confirm step is shown and the session stays open"; "the question is a panel in the
middle of the screen with its whole text" (the question's words are found, their centre in the middle
third of the screen); "Cancel keeps the edit"; "Discard
and exit closes, the file on disk is unchanged"; no "[tas_editor] error" line and no name without
a rectangle.
"""
import importlib.util
import os
import re

_spec = importlib.util.spec_from_file_location("tas_scenario_session_basic_helpers_lc", os.path.join(os.path.dirname(os.path.abspath(__file__)), "session_basic.py"))
session_basic = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(session_basic)

NAME = "leave_confirm"
ORDER = 225

TEST = """@log leave_confirm begin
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
tas_editor_ui key kDELETE
tas_editor_ui keyup kDELETE
@wait_frames 2
@wait editor edit
tas_editor_ui key kESCAPE
tas_editor_ui keyup kESCAPE
@wait_frames 5
tas_editor_ui click text:screen:Exit_without_saving
@wait_frames 8
@log leave_confirm asked
tas_editor_ui rect text:screen:Unsaved_changes_will_be_lost.
tas_editor_ui rect text:screen:Discard_and_exit
tas_editor_dump
tas_editor_ui rect panel:screen
tas_editor_ui rect text:screen:Exit_to_the_project_browser_without_saving?
tas_editor_ui click text:screen:Cancel
@wait_frames 8
@log leave_confirm cancelled
tas_editor_ui rect text:screen:Exit_without_saving
tas_editor_dump
tas_editor_ui click text:screen:Exit_without_saving
@wait_frames 8
tas_editor_ui click text:screen:Discard_and_exit
@wait_frames 8
@wait browser list
@log leave_confirm closed
tas_editor_browser key esc
@wait browser closed
@wait_menu
@flush
quit
"""

STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) .* dirty=(\d)$")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) ")


def by_step(result):
	"""The lines after each "@log leave_confirm <name>", by name."""
	found = {}
	step = None
	for line in result.log_text.splitlines():
		line = line.strip()
		if line.startswith("[tas_test] leave_confirm "):
			step = line.split("leave_confirm ", 1)[1].strip()
			found[step] = []
			continue
		if step:
			found[step].append(line)
	return found


def dump_of(lines):
	"""(state, dirty, node count) of the first dump in lines, or None."""
	for i, line in enumerate(lines):
		m = STATE_LINE.match(line)
		if m:
			nodes = 0
			for rest in lines[i + 1:]:
				if rest.startswith("[tas_editor] dump end"):
					break
				if NODE_LINE.match(rest):
					nodes += 1
			return m.group(1), m.group(2) == "1", nodes
	return None


def run(h, options):
	source = os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")
	session_basic.install_appdata_script(h, "tas_test_base.ltx", source)
	h.install_saves({"tas_test_base": "cnpptower"})
	script_path = os.path.join(h.APPDATA, "tas_scripts", "tas_test_base.ltx")
	before = h.read_text(script_path)
	h.install_test("leave_confirm", TEST)
	h.write_config(session_basic.overrides("0"), "leave_confirm")
	result = h.run_game()
	checks = []
	problem = h.run_problem(result)
	if problem:
		checks.append((False, "leave_confirm run: %s" % problem))
	for line in result.lines("[tas_editor] "):
		if any(word in line for word in (" rect ", " click ", "state=", "close", "error")):
			h.note(line)
	steps = by_step(result)

	asked = steps.get("asked", [])
	shown = [l for l in asked if l.startswith("[tas_editor] rect text:screen:") and " none (" not in l and "without_saving?" not in l]
	dump = dump_of(asked)
	ok = len(shown) == 2 and dump is not None and dump[0] == "edit" and dump[1]
	checks.append((ok, "the confirm step is shown and the session stays open" + ("" if ok else ": rects %d of 2, dump %s" % (len(shown), dump))))

	# Task 18 of plan 2 (play test P19): the question is a panel in the middle of the screen, its whole
	# text drawn (the rectangle of the question's words is found, its centre in the middle third).
	def rect_of(lines, name):
		for l in lines:
			m = re.match(r"^\[tas_editor\] rect %s (-?\d+),(-?\d+),(-?\d+),(-?\d+)$" % re.escape(name), l)
			if m:
				return [int(v) for v in m.groups()]
		return None
	screen, question = rect_of(asked, "panel:screen"), rect_of(asked, "text:screen:Exit_to_the_project_browser_without_saving?")
	ok = bool(screen and question)
	if ok:
		cx, cy = (question[0] + question[2]) * 0.5, (question[1] + question[3]) * 0.5
		w, hgt = screen[2] - screen[0], screen[3] - screen[1]
		ok = w / 3.0 < cx < w * 2.0 / 3.0 and hgt / 3.0 < cy < hgt * 2.0 / 3.0
	checks.append((ok, "the question is a panel in the middle of the screen with its whole text" + (" (question at %s on %s)" % (question, screen) if ok else ": question %s, screen %s" % (question, screen))))

	cancelled = steps.get("cancelled", [])
	menu = [l for l in cancelled if l.startswith("[tas_editor] rect text:screen:Exit_without_saving") and " none (" not in l]
	dump = dump_of(cancelled)
	ok = bool(menu) and dump is not None and dump[0] == "edit" and dump[1] and dump[2] == 1
	checks.append((ok, "Cancel keeps the edit" + ("" if ok else ": menu shown %s, dump %s" % (bool(menu), dump))))

	after = h.read_text(script_path) if os.path.isfile(script_path) else None
	# An explicit discard removes the session's recovery copy (fix round 2); none is left for the
	# scenarios after this one either way.
	h.remove_file(script_path + ".autosave")
	# The session goes to the project browser after the click on "Discard and exit" (the exit's name,
	# fix round 2 M3), and the browser's Esc reaches the main menu.
	text = result.log_text
	click = text.rfind("click text:screen:Discard_and_exit")
	closed = "closed" in steps and click >= 0 and text.find("[tas_editor] session closed to the browser", click) >= 0
	ok = closed and after == before
	checks.append((ok, "Discard and exit closes, the file on disk is unchanged" + ("" if ok else ": closed %s, file unchanged %s" % (closed, after == before))))

	errors = [l for l in result.lines("[tas_editor] error")] + [l for l in result.lines("[tas_editor] ") if " none (" in l]
	checks.append((not errors, "leave_confirm no error line" + ("" if not errors else ": " + "; ".join(errors))))
	return checks
