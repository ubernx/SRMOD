"""A timer's pip on the timeline and a gate handle in the world dragged in several moves (fix round 3
of Task 14 of plan 2: fix-1-review Important 2).

Both drags edit through an interactive edit group (BeginEditGroup, an Apply per frame, EndEditGroup)
as the yaw dial does; the drag of several moves must keep every change, in both start modes: where a
checkpoint serves the change every move re-simulates at once, where the session would reload for it
(the early start mode before its first checkpoint) the session's model holds the text back until
the release (CSessionModel::Flush). The glue's test names (TasEdFrame.cpp): "pip:0" is the selected
row's pip on the timeline (noted), "pip:<ticks>" that many ticks beside it; "handle:lift" is the
selected gate's lift handle in the world (noted), "handle:lift:<dx>,<dy>" that many pixels from it.

The project is session_basic's tas_test_base, both start modes, one game start each:
1. the row "Timer 35 steps" (waitPH(35)) selected; its pip pressed and moved 5, 10 and 15 ticks to
   the right, the document's text after the first and after the third move (still held), let go;
   Edit, the text;
2. every node after the start deleted (Ctrl+A, Delete), the Gate tile dropped on the ground two
   metres ahead of the actor, its row clicked (the gate selected, its handles shown); the lift handle
   pressed and moved up by 12, 24 and 36 pixels, the text after the first and the third move, let
   go; Edit, the text and a dump;
3. (Task 18 of plan 2) the lift handle pressed again, moved up by 12 pixels, Esc, let go: the text,
   a dump and the menu's "Resume" asked for;
4. (Task 20 of plan 2) the text; the move handle pressed, moved onto the trail at tick 15 (the path
   snap is on), held there with the pointer at rest for 30 frames, a screenshot (written as
   intermediate/tas_tests/screenshots/ed_move_snap_e<mode>.png for looking at), let go; the text.
After every move the test waits 600 ms of real time besides its frames: while a re-simulation runs
the test driver counts more frames than the shell gets, and the text after a move must show it. (It
cannot wait for Edit: a text the model holds back during a drag is a request that waits.) The follow
camera keeps its look-ahead while a re-simulation catches up (fix round 3): before, it shifted by it
at every re-simulation of a move, the lift handle's pointer ray with it, and a held pointer kept
changing the gate's height, each change starting the next re-simulation. That held look-ahead did not
reach the actor's own pose, which every re-simulation of a gate that changes the route makes anew; since
Task 18 of plan 2 a handle drag projects the pointer with the camera of its press (SWorldState::
press_frame), so the value follows the pointer alone.

Checks per mode: "a timer's pip drag of three moves keeps every change" (the timer's value after the
release is the one of the third move, not the first's, and 35 plus 15 within one tick per pixel of
rounding); "a gate handle drag of three moves keeps every change" (the zone's numbers after the
release are those of the third move, the first move's differ, and the zone's height of its centre
rose from the first move to the third); "no drag is cancelled by a re-run of its own" (no toast
"drag cancelled: the session reloaded": in the early start mode the Gate tile's drop at tick 0 goes
by reload, and the boot's first frame used to find the tile's drag still open, fix round 3); "the
lift handle follows the pointer, one change per move" (the lift after 36 pixels is 2.4 to 3.6 times
the lift after 12, at most one simulate request for the first move and two for the next two);
"Esc during a handle drag puts the gate back and opens no menu" (the zone after 3 is the one after
2, no "Resume"); "the move handle held at rest on the trail changes nothing" (the zone after 4
differs from the one before it, and at most one simulate request in the 30 frames at rest); no "[tas_editor] error" line and no name without a rectangle (but "Resume", asked
for to be absent). After both modes: "the lift handle gives the same height in both start modes"
(the lift after 12 pixels, within a quarter).
"""
import importlib.util
import os
import re

_spec = importlib.util.spec_from_file_location("tas_scenario_session_basic_helpers_ed", os.path.join(os.path.dirname(os.path.abspath(__file__)), "session_basic.py"))
session_basic = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(session_basic)

NAME = "editor_drags"
ORDER = 234

TEST = """@log editor_drags begin
@timeout 300
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 2
tas_editor_ui click text:outline:Timer_35_steps
@wait_frames 5
@wait editor edit
@wait_frames 10
@log editor_drags pip
tas_editor_ui rect pip:0
tas_editor_ui at pip:0
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui at pip:5
@wait_frames 3
@wait_ms 600
@log editor_drags pip_first
tas_editor_text
tas_editor_ui at pip:10
@wait_frames 3
@wait_ms 600
tas_editor_ui at pip:15
@wait_frames 3
@wait_ms 600
@log editor_drags pip_third
tas_editor_text
tas_editor_ui up 0
@wait_frames 5
@wait editor edit
@log editor_drags pip_after
tas_editor_text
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
tas_editor_ui key kHOME
tas_editor_ui keyup kHOME
@wait_frames 2
@wait editor edit
@wait_frames 10
tas_editor_ui click text:palette:Triggers
@wait_frames 5
tas_editor_ui at tile:Gate
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui at ahead:2
@wait_frames 3
tas_editor_ui at ahead:2
@wait_frames 2
tas_editor_ui up 0
@wait_frames 5
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 30
@wait editor edit
tas_editor_ui click text:outline:Gate
@wait_frames 5
@wait editor edit
@wait_frames 20
@log editor_drags gate
tas_editor_text
tas_editor_ui rect handle:lift
tas_editor_ui at handle:lift
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui at handle:lift:0,-12
@wait_frames 3
@wait_ms 600
@log editor_drags gate_first
tas_editor_text
tas_editor_ui at handle:lift:0,-24
@wait_frames 3
@wait_ms 600
tas_editor_ui at handle:lift:0,-36
@wait_frames 3
@wait_ms 600
@log editor_drags gate_third
tas_editor_text
tas_editor_ui up 0
@wait_frames 5
@wait editor edit
@log editor_drags gate_after
tas_editor_text
tas_editor_dump
@log editor_drags gate_esc
tas_editor_ui at handle:lift
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui at handle:lift:0,-12
@wait_frames 3
@wait_ms 600
tas_editor_ui key kESCAPE
tas_editor_ui keyup kESCAPE
@wait_frames 3
tas_editor_ui up 0
@wait_frames 5
@wait editor edit
tas_editor_text
tas_editor_dump
tas_editor_ui rect text:screen:Resume
@log editor_drags move
tas_editor_text
tas_editor_ui at handle:move
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui at tick:15
@wait_frames 3
@wait_ms 600
@log editor_drags move_rest
@wait_frames 30
@log editor_drags move_rest_end
tas_editor_ui screenshot ed_move_snap
@wait_frames 2
tas_editor_ui up 0
@wait_frames 5
@wait editor edit
tas_editor_text
tas_editor_close
@wait_menu
@log editor_drags end
@flush
quit
"""

TIMER = re.compile(r"waitPH\((\d+)\)")
ZONE = re.compile(r"zone\(([^)]*)\)")
PIP_LINE = re.compile(r"^\[tas_editor\] pip 0 tick_px=([\d.]+) ")


def by_step(result):
	found = {}
	step = None
	for line in result.log_text.splitlines():
		line = line.strip()
		if line.startswith("[tas_test] editor_drags "):
			step = line.split("editor_drags ", 1)[1].strip()
			found[step] = []
			continue
		if step:
			found[step].append(line)
	return found


def texts(lines):
	return [l.split("text| ", 1)[1] for l in lines if l.startswith("[tas_editor] text| ")]


def timers(lines):
	"""The waitPH values of the document text in lines, in order."""
	return [int(v) for t in texts(lines) for v in TIMER.findall(t)]


def zone(lines):
	"""The numbers of the first zone(...) of the document text in lines."""
	for t in texts(lines):
		m = ZONE.search(t)
		if m:
			return [float(v) for v in re.findall(r"-?\d+(?:\.\d+)?", m.group(1))]
	return None


def run(h, options):
	session_basic.install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.install_saves({"tas_test_base": "cnpptower"})
	checks = []
	rises = {}         # the lift of the first 12 pixels, per start mode
	for early in h.early_modes(options, "both"):
		name = "editor_drags_early%s" % early
		prefix = "editor drags early=%s: " % early
		h.install_test(name, TEST)
		h.write_config(session_basic.overrides(early), name)
		result = h.run_game()
		# Each game start closes the editor with unsaved edits: its recovery copy goes at once, so that the
		# next start (the other mode) and the next scenarios see no "recovery copy found" (Task 20 of plan 2;
		# before, it was removed once after both starts).
		h.remove_file(os.path.join(h.APPDATA, "tas_scripts", "tas_test_base.ltx.autosave"))
		# The move handle held on the trail (step 4), for looking at.
		shot = os.path.join(h.screenshots_dir(), "tas_test_ed_move_snap.tga")
		image = h.load_image(shot)
		if image:
			h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "ed_move_snap_e%s.png" % early))
		h.remove_file(shot)
		problem = h.run_problem(result)
		if problem:
			checks.append((False, prefix + "run: %s" % problem))
		for line in result.lines("[tas_editor] "):
			if any(w in line for w in ("rect ", "pip ", "handle ", "checkpoint restored", "simulate request", "toast", "error", "zone(", "waitPH(3")):
				h.note("early=%s: %s" % (early, line))
		steps = by_step(result)

		# The base text has waitPH(5), waitPH(35), waitPH(10), waitPH(40), waitPH(300): the timer is the second.
		first, third, after = timers(steps.get("pip_first", [])), timers(steps.get("pip_third", [])), timers(steps.get("pip_after", []))
		pip = None
		for line in steps.get("pip", []):
			m = PIP_LINE.match(line)
			if m:
				pip = float(m.group(1))
		text = "a timer's pip drag of three moves keeps every change"
		if len(first) < 2 or len(third) < 2 or len(after) < 2 or not pip:
			checks.append((False, prefix + "%s: timers %s, %s, %s; pip %s" % (text, first, third, after, pip)))
		else:
			slack = max(1, int(1.0 / pip + 0.999))
			ok = after[1] == third[1] and third[1] != first[1] and abs(after[1] - 50) <= slack
			line = "waitPH %d after the first move, %d after the third, %d after the release (35 + 15, within %d)" % (first[1], third[1], after[1], slack)
			checks.append((ok, prefix + "%s (%s)" % (text, line) if ok else prefix + "%s: %s" % (text, line)))

		base, first, third, after = zone(steps.get("gate", [])), zone(steps.get("gate_first", [])), zone(steps.get("gate_third", [])), zone(steps.get("gate_after", []))
		text = "a gate handle drag of three moves keeps every change"
		if not (base and first and third and after):
			checks.append((False, prefix + "%s: zones %s, %s, %s, %s" % (text, base, first, third, after)))
		else:
			ok = after == third and first != third and third[1] > first[1] > base[1]
			line = "centre y %.3f, %.3f after the first move, %.3f after the third, %.3f after the release" % (base[1], first[1], third[1], after[1])
			checks.append((ok, prefix + "%s (%s)" % (text, line) if ok else prefix + "%s: %s; zones %s, %s" % (text, line, third, after)))

			# One pointer move is one change (Task 18 of plan 2): the handle is projected with the camera
			# of the press, so the height follows the pointer alone, about linearly (12 and 36 pixels), and
			# the moves after the first send at most one request each (none while the text is held).
			rise1, rise3 = first[1] - base[1], third[1] - base[1]
			requests = [len([l for l in steps.get(s, []) if l == "[tas_editor] simulate request"]) for s in ("gate", "gate_first")]
			ratio = rise3 / rise1 if rise1 > 0 else 0.0
			ok = 2.4 <= ratio <= 3.6 and requests[0] <= 1 and requests[1] <= 2
			rises[early] = rise1
			line = "%.3f m after 12 px, %.3f m after 36 px (ratio %.2f); simulate requests %d for the first move, %d for the next two" % (rise1, rise3, ratio, requests[0], requests[1])
			checks.append((ok, prefix + "the lift handle follows the pointer, one change per move (%s)" % line if ok else prefix + "the lift handle follows the pointer, one change per move: %s" % line))

		# Esc during the handle's drag puts the gate back and opens no menu (play test P4).
		esc = steps.get("gate_esc", [])
		esc_zone = zone(esc)
		menu = [l for l in esc if l.startswith("[tas_editor] rect text:screen:Resume ")]
		ok = esc_zone is not None and esc_zone == after and bool(menu) and " none (" in menu[0]
		checks.append((ok, prefix + "Esc during a handle drag puts the gate back and opens no menu" + ("" if ok else ": zone %s, before %s; %s" % (esc_zone, after, menu))))

		# The move handle with the path snap (Task 20 of plan 2, G2-I1): moved onto the trail and held there
		# for 30 frames with the pointer at rest, it changes the gate once; the session's cut of the path in
		# the frame after each change made it flip between the snapped and the unsnapped place before.
		before_move, after_move = zone(steps.get("move", [])), zone(steps.get("move_rest_end", []))
		rest_requests = len([l for l in steps.get("move_rest", []) if l == "[tas_editor] simulate request"])
		ok = before_move is not None and after_move is not None and after_move != before_move and rest_requests <= 1
		line = "simulate requests %d in 30 frames at rest; zone %s, before %s" % (rest_requests, after_move, before_move)
		checks.append((ok, prefix + "the move handle held at rest on the trail changes nothing (%s)" % line if ok else prefix + "the move handle held at rest on the trail changes nothing: %s" % line))

		toasts = result.lines("[tas_editor] toast drag cancelled")
		checks.append((not toasts, prefix + "no drag is cancelled by a re-run of its own" + ("" if not toasts else ": %d toasts 'drag cancelled'" % len(toasts))))

		# The menu's "Resume" is asked for to be absent (the Esc step): not a name without a rectangle.
		errors = result.lines("[tas_editor] error") + [l for l in result.lines("[tas_editor] ") if l.split(" ")[1:2] in (["rect"], ["at"], ["click"]) and " none (" in l and "text:screen:Resume" not in l]
		checks.append((not errors, prefix + "no error line" + ("" if not errors else ": " + "; ".join(errors))))
	# The same press point and moves give the same lift in both start modes (within a quarter: the
	# camera of the press stands a little apart between the modes' openings).
	if len(rises) == 2:
		a, b = rises.get("0"), rises.get("1")
		ok = a is not None and b is not None and a > 0 and b > 0 and abs(a - b) <= 0.25 * max(a, b)
		checks.append((ok, "editor drags: the lift handle gives the same height in both start modes (%s m and %s m after 12 px)" % (a and "%.3f" % a, b and "%.3f" % b)))
	return checks
