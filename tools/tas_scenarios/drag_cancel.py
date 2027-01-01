"""A drag ended from outside is cancelled whole (fix round 2 of Task 14 of plan 2, D4).

A reload the session starts itself, a focus loss and the console opening end a drag through the
input receiver; the receiver reports that as a flag of the shell's input of its own
(SShellInput::cancel_drag), kept pending across the frames a boot drops, and the shell cancels the
drag before any widget sees the release: a value group goes back to its begin, a dragged tile is
dropped nowhere, and after a reload a toast says so ("drag cancelled: the session reloaded",
logged by the glue as "[tas_editor] toast <text>"). A drag survives a re-simulation by checkpoint.
Since fix round 3 a drag never causes a reload of its own: while the session would re-run the
drag's text by reload (no checkpoint serves the change: checkpoints off, none at or before the
changed tick, a reload re-run under way) the session's model holds the text back until the release
(CSessionModel::Flush, CSession::TextGoesByReload), in both start modes; so a reload during a drag
is always one the drag did not cause, and it cancels the drag.

The project is session_basic's tas_test_base, early start mode 0, one game start. The row "Timer 35
steps" is selected (its inspector has the yaw dial). In order:
1. "tas_editor_checkpoints 0", the dial pressed and moved twice, "tas_editor_reset" (a reload the
   drag did not cause), moved once more and let go; Edit, the text, a dump;
2. still without checkpoints, the dial dragged in five moves of 4 degrees (as ideal_session): the
   drag's text waits for the release and re-simulates by one reload then; Edit, the text, a dump;
3. "tas_editor_checkpoints 1"; the Triggers tab, the Gate tile pressed and moved to the middle of
   the world's rectangle (the roof, where a release would place it),
   "tas_editor_ui deactivate" (the receiver's focus loss, as at Alt+Tab), the button let go; a dump;
4. the dial pressed and moved twice, the console key (kGRAVE) pressed, moved on and let go; the text;
5. the dial dragged in five moves again: the text;
6. (Task 18 of plan 2, play test P4) the dial pressed and moved twice, Esc pressed and let go, a
   middle click (the play test's desktop tool sent one after every key), moved on and let go: the
   text, a dump and the menu's "Resume" asked for; Esc again: "Resume" asked for, Esc closes the
   menu; a dump, the timeline pressed at tick 20 and scrubbed to 60 and 120, Esc and a middle click
   in one frame, let go: a dump and "Resume" asked for. Both Esc drags on the dial (esc_dial, and
   esc_world with the middle button pressed over the world) wait 300 ms at the drag's last point
   before the Esc, so that the preview's checkpoint run has ended and both count the same simulate
   requests (ruling S-58 of plan 2026-11-21-tas-elevator); esc_world waits after its move to the
   world, since a wait between the dial and the world turns that move into a request of its own.
Steps 2 and 5 dump the model before the release too: the line "[tas_editor] model chips" gives the
texts of the top bar's status chips.

Checks: "a reload during a drag cancels it whole" (no yaw item in the text after 1, no undo step,
not dirty, one toast "drag cancelled: the session reloaded" up to there); "a drag holds its text
while the session would reload for it" (after 2 the yaw item is the dial's yaw at the press plus 20
degrees, within 2; one "simulate request" in that step, the release's; no further toast in the
whole run); "a focus loss during a tile drag places nothing" (the node count is the same); "the
console key during a dial drag leaves the value unchanged" (the yaw item after 4 is the one of
2); "a drag survives a re-simulation by checkpoint" (after 5 the yaw item is the dial's yaw at the
press plus 20 degrees, within 2: the test's points on the dial are whole pixels, about 1.4 degrees
at its radius); "the chips say that a held drag's path waits for its end" (Task 18: during the
held drag of 2 the chips line is "prediction=WAITS FOR THE DRAG'S END verification=-", after its run
it is another, and during the drag of 5, which a checkpoint serves, it is another too); "Esc during
a dial drag puts the value back and opens no menu" (the yaw item after 6 is the one of 5, nothing in
progress, no "Resume"); "a further Esc opens the menu"; "Esc during a timeline scrub leaves the
playhead and opens no menu" (the two playheads of 6's scrub are equal, no "Resume"); "after a
text that joins a reset's boot and one during its run the playhead returns to the user's tick"
(step 7, Task 18: the model's playhead is 300 before, during the run and after it, in Edit); no
"[tas_editor] error" line (among them
"the playhead's return was noted twice", which the session logs when both ways of returning hold a
tick at the horizon).
7. (Task 18 of plan 2, one owner of the tick the playhead returns to; reordered in its fix round 1)
   "tas_editor_seek 300", a dump, "tas_editor_sim render" (one rendered frame per simulated tick, so
   that the run lasts), "tas_editor_reset"; while it boots an edit ("tas_editor_item_set 1 0
   -crouch") joins the boot: the reload path notes the user's tick (300), and the run after the boot
   records the new text to its horizon; twenty frames into that run a dump and a second edit
   ("-forward"), which the checkpoint layer takes during the run (before Task 18 it noted the run's
   moving tick as its own return); "tas_editor_sim fast", Edit, thirty frames, Edit, a dump.
"""
import importlib.util
import os
import re

_spec = importlib.util.spec_from_file_location("tas_scenario_session_basic_helpers_dc", os.path.join(os.path.dirname(os.path.abspath(__file__)), "session_basic.py"))
session_basic = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(session_basic)

NAME = "drag_cancel"
ORDER = 230

DRAG = """tas_editor_ui rect dial
tas_editor_ui at dial:0
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui at dial:4
@wait_frames 3
tas_editor_ui at dial:8
@wait_frames 3
tas_editor_ui at dial:12
@wait_frames 3
tas_editor_ui at dial:16
@wait_frames 3
tas_editor_ui at dial:20
@wait_frames 3
tas_editor_dump
tas_editor_ui up 0
@wait_frames 2
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 5
@wait editor edit
"""

TEST = """@log drag_cancel begin
@timeout 300
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 2
tas_editor_ui click text:outline:Timer_35_steps
@wait_frames 5
@wait editor edit
tas_editor_checkpoints 0
@log drag_cancel reload
tas_editor_ui rect dial
tas_editor_ui at dial:0
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui at dial:4
@wait_frames 3
tas_editor_ui at dial:8
@wait_frames 3
tas_editor_reset
@wait_frames 3
tas_editor_ui at dial:12
@wait_frames 3
tas_editor_ui up 0
@wait_frames 5
@wait editor edit
@wait_frames 30
@wait editor edit
tas_editor_text
tas_editor_dump
@log drag_cancel held
""" + DRAG + """@wait_frames 30
@wait editor edit
tas_editor_text
tas_editor_dump
tas_editor_checkpoints 1
@log drag_cancel focus
tas_editor_ui click text:palette:Triggers
@wait_frames 5
tas_editor_ui at tile:Gate
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui at panel:world
@wait_frames 3
tas_editor_ui at panel:world
@wait_frames 2
tas_editor_ui deactivate
@wait_frames 2
tas_editor_ui up 0
@wait_frames 5
@wait editor edit
tas_editor_dump
tas_editor_ui at panel:outline
@wait_frames 2
tas_editor_ui click text:outline:Timer_35_steps
@wait_frames 5
@wait editor edit
@log drag_cancel console
tas_editor_ui rect dial
tas_editor_ui at dial:0
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui at dial:4
@wait_frames 3
tas_editor_ui at dial:8
@wait_frames 3
tas_editor_ui key kGRAVE
tas_editor_ui keyup kGRAVE
@wait_frames 3
tas_editor_ui at dial:12
@wait_frames 3
tas_editor_ui up 0
@wait_frames 5
@wait editor edit
tas_editor_text
tas_editor_dump
@log drag_cancel kept
""" + DRAG + """tas_editor_text
tas_editor_dump
@log drag_cancel esc_dial
tas_editor_ui rect dial
tas_editor_ui at dial:0
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui at dial:4
@wait_frames 3
tas_editor_ui at dial:8
@wait_frames 3
@wait_ms 300
tas_editor_ui key kESCAPE
tas_editor_ui keyup kESCAPE
@wait_frames 1
tas_editor_ui down 2
tas_editor_ui up 2
@wait_frames 3
tas_editor_ui at dial:12
@wait_frames 3
tas_editor_ui up 0
@wait_frames 5
@wait editor edit
tas_editor_text
tas_editor_dump
tas_editor_ui rect text:screen:Resume
@log drag_cancel esc_again
tas_editor_ui key kESCAPE
tas_editor_ui keyup kESCAPE
@wait_frames 5
tas_editor_ui rect text:screen:Resume
tas_editor_ui key kESCAPE
tas_editor_ui keyup kESCAPE
@wait_frames 5
@log drag_cancel esc_scrub
tas_editor_dump
tas_editor_ui at timeline:20
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui at timeline:60
@wait_frames 3
tas_editor_ui at timeline:120
@wait_frames 3
tas_editor_ui key kESCAPE
tas_editor_ui down 2
tas_editor_ui up 2
tas_editor_ui keyup kESCAPE
@wait_frames 3
tas_editor_ui up 0
@wait_frames 5
@wait editor edit
tas_editor_dump
tas_editor_ui rect text:screen:Resume
@log drag_cancel esc_world
tas_editor_ui rect dial
tas_editor_ui at dial:0
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui at dial:4
@wait_frames 3
tas_editor_ui at dial:8
@wait_frames 3
tas_editor_ui at panel:world
@wait_frames 3
@wait_ms 300
tas_editor_ui down 2
@wait_frames 2
tas_editor_ui key kESCAPE
tas_editor_ui keyup kESCAPE
@wait_frames 3
tas_editor_ui up 2
tas_editor_ui up 0
@wait_frames 5
@wait editor edit
@wait_frames 10
tas_editor_text
tas_editor_dump
tas_editor_ui rect text:screen:Resume
@log drag_cancel esc_end
tas_editor_seek 300
@wait_frames 2
@wait editor edit
@log drag_cancel return
tas_editor_dump
tas_editor_sim render
tas_editor_reset
@wait editor booting
tas_editor_item_set 1 0 -crouch
@wait editor simulating
@wait_frames 20
@log drag_cancel return_run
tas_editor_dump
tas_editor_item_set 1 0 -forward
@wait_frames 5
tas_editor_sim fast
@wait editor edit
@wait_frames 30
@wait editor edit
@log drag_cancel return_end
tas_editor_dump
tas_editor_close
@wait_menu
@log drag_cancel end
@flush
quit
"""

STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) .* dirty=(\d)$")
UNDO_LINE = re.compile(r"^\[tas_editor\] model can_undo=(\d) busy=(\d+)( drawn=\d)?$")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) ")
DIAL_LINE = re.compile(r"^\[tas_editor\] dial \S+ yaw=(-?[\d.]+) ")
YAW_ITEM = re.compile(r"yaw\((-?[\d.]+)\)")
TOAST = "[tas_editor] toast drag cancelled: the session reloaded"


def by_step(result):
	found = {}
	step = None
	for line in result.log_text.splitlines():
		line = line.strip()
		if line.startswith("[tas_test] drag_cancel "):
			step = line.split("drag_cancel ", 1)[1].strip()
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


def texts(lines):
	return [l.split("text| ", 1)[1] for l in lines if l.startswith("[tas_editor] text| ")]


def nodes(lines):
	"""The node count of the first dump in lines."""
	count = 0
	inside = False
	for line in lines:
		if STATE_LINE.match(line):
			inside = True
		elif inside and line.startswith("[tas_editor] dump end"):
			return count
		elif inside and NODE_LINE.match(line):
			count += 1
	return None


def run(h, options):
	session_basic.install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test("drag_cancel", TEST)
	h.write_config(session_basic.overrides("0"), "drag_cancel")
	result = h.run_game()
	checks = []
	problem = h.run_problem(result)
	if problem:
		checks.append((False, "drag_cancel run: %s" % problem))
	for line in result.lines("[tas_editor] "):
		if any(w in line for w in ("toast", "state=", "can_undo", "checkpoint", "simulate request", "dial", "deactivate", "error", "rect ", " node ", "yaw(", "playhead", "interactive", "return")):
			h.note(line)
	steps = by_step(result)
	all_lines = [l.strip() for l in result.log_text.splitlines()]

	reload = steps.get("reload", [])
	text = "a reload during a drag cancels it whole"
	problems = []
	yaws = [m.group(1) for m in (YAW_ITEM.search(t) for t in texts(reload)) if m]
	if yaws:
		problems.append("yaw items %s" % yaws)
	state, undo = first(STATE_LINE, reload), first(UNDO_LINE, reload)
	if not state or state.group(2) != "0":
		problems.append("dirty %s" % (state and state.group(2)))
	if not undo or undo.group(1) != "0":
		problems.append("can_undo %s" % (undo and undo.group(1)))
	before_held = [l for l in steps.get("begin", []) + reload if l == TOAST]
	if len(before_held) != 1:
		problems.append("%d toasts '%s'" % (len(before_held), TOAST[len("[tas_editor] toast "):]))
	if not any(l == "[tas_editor] reset" for l in reload):
		problems.append("no reset")
	if not any(l.startswith("[tas_editor] checkpoints off") for l in all_lines):
		problems.append("checkpoints were not switched off")
	checks.append((not problems, text + ("" if not problems else ": " + "; ".join(problems))))

	def dragged(lines, text):
		"""The check of a five-move drag: the last yaw item is the dial's yaw at the press plus 20 degrees."""
		base = first(DIAL_LINE, lines)
		yaws = [float(m.group(1)) for m in (YAW_ITEM.search(t) for t in texts(lines)) if m]
		if not base or not yaws:
			return False, "%s: base %s, yaw items %s" % (text, base and base.group(1), yaws), None
		want = (float(base.group(1)) + 20.0 + 180.0) % 360.0 - 180.0
		diff = abs((yaws[-1] - want + 180.0) % 360.0 - 180.0)
		line = "yaw %.1f, wanted %.1f" % (yaws[-1], want)
		return diff <= 2.0, ("%s (%s)" % (text, line) if diff <= 2.0 else "%s: %s" % (text, line)), yaws[-1]

	held = steps.get("held", [])
	ok, line, held_yaw = dragged(held, "a drag holds its text while the session would reload for it")
	requests = [l for l in held if l == "[tas_editor] simulate request"]
	# The run's toasts up to step 7, whose reset cancels a drag on purpose (Task 18).
	return_at = all_lines.index("[tas_test] drag_cancel return") if "[tas_test] drag_cancel return" in all_lines else len(all_lines)
	toasts = [l for l in all_lines[:return_at] if l == TOAST]
	extra = []
	if len(requests) != 1:
		extra.append("%d simulate requests" % len(requests))
	if len(toasts) != 1:
		extra.append("%d toasts in the run" % len(toasts))
	checks.append((ok and not extra, line + ("" if not extra else "; " + "; ".join(extra))))

	# While the text is held the chips claim nothing of the path: one chip says that it waits for the
	# drag's end (the dump before the release); after the run they say what the run found. A drag a
	# checkpoint serves (step 5) is never held.
	def chips(lines):
		return [l[len("[tas_editor] model chips "):] for l in lines if l.startswith("[tas_editor] model chips ")]
	held_chips, kept_chips = chips(held), chips(steps.get("kept", []))
	wait = "prediction=WAITS FOR THE DRAG'S END verification=-"
	ok = len(held_chips) == 2 and held_chips[0] == wait and held_chips[1] != wait and len(kept_chips) >= 1 and kept_chips[0] != wait
	checks.append((ok, "the chips say that a held drag's path waits for its end" + (" (%s; after the run: %s)" % (held_chips[0], held_chips[1]) if ok else ": held %s; by checkpoint %s" % (held_chips, kept_chips))))

	focus = steps.get("focus", [])
	before, after = nodes(held), nodes(focus)
	ok = before is not None and after == before and any(l == "[tas_editor] deactivate" for l in focus)
	checks.append((ok, "a focus loss during a tile drag places nothing" + ("" if ok else ": nodes %s, then %s" % (before, after))))

	console = steps.get("console", [])
	yaws = [float(m.group(1)) for m in (YAW_ITEM.search(t) for t in texts(console)) if m]
	ok = bool(texts(console)) and held_yaw is not None and yaws == [held_yaw]
	checks.append((ok, "the console key during a dial drag leaves the value unchanged" + ("" if ok else ": yaw items %s, before %s" % (yaws, held_yaw))))

	ok, line, _ = dragged(steps.get("kept", []), "a drag survives a re-simulation by checkpoint")
	checks.append((ok, line))

	# Esc during a drag ends that drag and puts the value back; only a further Esc opens the menu (play
	# test P4). The middle click after the Esc is the one the desktop tool of the play test sent.
	kept = steps.get("kept", [])
	kept_yaws = [float(m.group(1)) for m in (YAW_ITEM.search(t) for t in texts(kept)) if m]
	esc_dial = steps.get("esc_dial", [])
	yaws = [float(m.group(1)) for m in (YAW_ITEM.search(t) for t in texts(esc_dial)) if m]
	menu = [l for l in esc_dial if l.startswith("[tas_editor] rect text:screen:Resume ")]
	undo = first(UNDO_LINE, esc_dial)
	ok = bool(kept_yaws) and yaws == kept_yaws[-1:] and bool(menu) and " none (" in menu[0] and undo is not None and undo.group(2) == "0"
	checks.append((ok, "Esc during a dial drag puts the value back and opens no menu" + ("" if ok else ": yaw items %s, before %s; %s; %s" % (yaws, kept_yaws[-1:], menu, undo and undo.group(0)))))

	again = [l for l in steps.get("esc_again", []) if l.startswith("[tas_editor] rect text:screen:Resume ")]
	ok = len(again) == 1 and " none (" not in again[0]
	checks.append((ok, "a further Esc opens the menu" + ("" if ok else ": %s" % again)))

	scrub = steps.get("esc_scrub", [])
	heads = [m.group(1) for m in (re.match(r"^\[tas_editor\] model playhead=(\d+) ", l) for l in scrub) if m]
	menu = [l for l in scrub if l.startswith("[tas_editor] rect text:screen:Resume ")]
	ok = len(heads) == 2 and heads[0] == heads[1] and bool(menu) and " none (" in menu[0]
	checks.append((ok, "Esc during a timeline scrub leaves the playhead and opens no menu" + (" (playhead %s)" % heads[0] if ok else ": playheads %s; %s" % (heads, menu))))

	# Task 18 of plan 2, one owner of the tick the playhead returns to (fix round 1: the order that
	# fails without it). A text joins the boot of a reset at playhead 300 (the reload path notes 300);
	# a second text arrives while that boot's run records the first: the checkpoint layer must not note
	# a return of its own then (before Task 18 it noted the world's moving tick, and the horizon went
	# there while the front end had shown 300). After the horizon the playhead is the user's 300.
	ret, run_lines, ret_end = steps.get("return", []), steps.get("return_run", []), steps.get("return_end", [])
	head = lambda lines: [int(m.group(1)) for m in (re.match(r"^\[tas_editor\] model playhead=(\d+) ", l) for l in lines) if m]
	world = lambda lines: [int(m.group(1)) for m in (re.match(r"^\[tas_editor\] model playhead=\d+ world=(\d+) ", l) for l in lines) if m]
	before, during, after = head(ret), head(run_lines), head(ret_end)
	run_state, end_state = first(STATE_LINE, run_lines), first(STATE_LINE, ret_end)
	ok = (before == [300] and during == [300] and after == [300] and run_state is not None and run_state.group(1) == "simulating"
		and world(run_lines) != [300] and end_state is not None and end_state.group(1) == "edit")
	checks.append((ok, "after a text that joins a reset's boot and one during its run the playhead returns to the user's tick" + (" (300)" if ok else ": playhead %s before, %s during (state %s, world %s), %s after (state %s)" % (
		before, during, run_state and run_state.group(1), world(run_lines), after, end_state and end_state.group(1)))))

	# Fix round 1 of Task 29 (R7): a press of the middle button over the world while the left button holds
	# the dial starts nothing, and Esc gives the value back whatever else is busy: the text after it is
	# the one of the press, no simulate request comes of it, the menu stays shut.
	world = steps.get("esc_world", [])
	world_yaws = [float(m.group(1)) for m in (YAW_ITEM.search(t) for t in texts(world)) if m]
	menu = [l for l in world if l.startswith("[tas_editor] rect text:screen:Resume ")]
	requests = [l for l in world if l == "[tas_editor] simulate request"]
	plain = [l for l in esc_dial if l == "[tas_editor] simulate request"]
	# The drag's own moves and the revert's single re-simulation make the requests (a checkpoint serves the
	# drag live); a committed dragged value would add a request of its own: the count is that of the plain Esc.
	ok = bool(kept_yaws) and world_yaws == kept_yaws[-1:] and len(requests) == len(plain) and bool(menu) and " none (" in menu[0]
	checks.append((ok, "Esc during a dial drag with the middle button pressed gives the value back and adds no simulate request" + (" (%d, as with Esc alone)" % len(requests) if ok else ": yaw items %s, before %s; %d simulate requests, %d with Esc alone; %s" % (world_yaws, kept_yaws[-1:], len(requests), len(plain), menu))))

	errors = result.lines("[tas_editor] error")
	checks.append((not errors, "drag_cancel no error line" + ("" if not errors else ": " + "; ".join(errors))))
	# The scenario ends dirty: the session's recovery copy would make the next scenarios see "recovery
	# copy found" (Task 18 of plan 2, fix round 1).
	h.remove_file(os.path.join(h.APPDATA, "tas_scripts", "tas_test_base.ltx.autosave"))
	return checks
