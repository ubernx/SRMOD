"""Where an element lands (plan 2 Task 16 and its fix round 1, the play test's P1, P5 and P20): every
way of putting an element on a tick of the path goes through one insertion (PlaceAtTickEdits,
ui/TasEdWorldLayer.h).

Three game starts, autostart mode 0, driven by "tas_editor_ui" pointer and key events (the third,
steps, added by Task 20 of plan 2: STEPS_TEST and steps_checks below, a project opened at tas_lockstep
2, where a waitPH's count is in physics steps, two to a tick):
- tower: the project tas_test_base (tools/tas_tests/scripts/tas_test_base.ltx, the cnpptower save).
  1. The Gate tile dragged onto the trail at tick 80 (in the air of the script's jump pulse, which is
     no jump compound: the gate goes there).
  2. The Gate tile dragged onto the timeline at tick 300.
  3. Y (insert timer) with the pointer on the timeline at the tick of the gate of step 1.
  4. Y with the pointer on the timeline at tick 3, inside the start's stretch.
  5. p5: the start row clicked and J (a jump on the start, whose take-off run holds the start's
     +autosprint and +forward), then the Timer steps tile dropped on the start row.
- bar: the project tas_test_place_bar: a synthetic script (SYNTH_EVENTS, synthetic_script: the run-up of
  the Bar fixture barlift.ltx, four plain jumps and a timer that ends it; why synthetic: see SYNTH_EVENTS),
  as a default script on a copy of tasdev_bar_south. Its opening (measured 2026-11-22): J0 takes off at 47
  and lands at 123, J1 154 to 222 (its wait after landing to 226), J2 253 to 278, J3 309 to 363, the last
  waitPH(50) from 367 to 417. Its jumps J0 to J3 are compounds; a wait put inside one ends that compound, so
  "air:<k>" and "timeline_air:<k>" count the compounds that are left (see BAR_TEST).
  1. world: the Gate tile dragged onto the trail in the middle of J1's air time; then undo.
  1a. (fix round 2) a_gate / a_gone: the same drop again and the Delete key: the nodes, the script's
     text and the exported trace are those of the opening (the jump is a compound again).
  1b. (fix round 2) w_gate, w_timer, w_t: in J1's wait after landing (a chain: the next take-off is
     at its end) the Gate tile dropped on the timeline, the Timer steps tile dropped on the timeline,
     T on the timeline, each undone: the new node resolves inside the window, the wait after it is
     shorter, every other node keeps its tick and the exported trace equals the opening's.
  1c. (fix round 2) p_gate: the same in a plain timer wait (the script's last waitPH(50), the Gate
     tile dropped on the timeline at tick 389): the wait gives up the gate's ticks, the end keeps its tick.
  1d. (Task 18 of plan 2) e_drop / e_kept / e_gone: "tas_editor_sim render", the Gate tile dropped on
     the timeline at tick 223 and Delete two frames later, while the re-simulation its placing started
     has not passed the gate: refused with the placing's toast (the gate stays); "tas_editor_sim fast",
     then Delete again once the path is drawn: the opening's nodes and text.
  2. timeline: the Gate tile dragged onto the timeline in the middle of J3's air time (the middle of a
     compound counts from the take-off press: J2's lockout run of 27 ticks is longer than its 25 ticks in
     the air, so its middle, tick 252, is on the ground).
  3. timer: the Timer steps tile dragged onto the trail in the middle of J0's air time.
  4. t_air: T with the pointer on the trail in the middle of J1's air time; then undo.
  5. y_air: Y with the pointer on the timeline in the middle of J1's air time.
  6. immediate: the pointer on the trail at tick 330 (J3's arc): Y, and two frames later T.
  7. again: T at tick 345 once the path is simulated (the disc of the timer of Y at 330 covers the trail
     up to tick 335 at least: T there finds no trail).
  8. beyond: "tas_editor_sim render", Y at tick 100 on the timeline (a re-simulation by checkpoint
     begins, one tick per frame) and, a few frames later, the Gate tile dropped on the timeline at
     tick 400, beyond the front; a dump right after the drop ("beyond_drop"); then (fix round 2) T, Y and
     an armed Gate tile clicked on the middle of the timeline (about tick 400, beyond the front);
     "tas_editor_sim fast".
After each step "tas_editor_dump" lists the nodes with their ticks and the path's horizon; in the
bar "tas_editor_export_trace" exports the predicted path after the opening and after every step.

Checks: "a gate dropped on the trail resolves" (tower step 1: the new gate's tick within one of 80);
"a gate dropped on the timeline resolves" (tower step 2: within one of 300); "Y on a gate's tick goes
after the gate" (the timer follows the gate, the gate keeps its tick); "Y inside the start's stretch
keeps the start's items" (the start's +autosprint and +forward stay before the timer, and the node
after it keeps its tick); "a timer dropped on a start that holds a jump keeps the start's keys"
(step 5: +autosprint and +forward stay before the timer, +jump follows it, the timer resolves on
tick 10 and the jump's airborne() after it). Bar, for the drops, T and Y inside a jump (steps 1 to 5): the new node
stands between the jump's airborne() and ground(), resolves within one tick of the tick it was
placed on, every other node keeps its text and tick, the prediction goes on to the script's end
(horizon end) and the exported trace equals the one after the opening; each undo gives back the
nodes of before (one undo step). "T during a re-simulation places nothing that is missed" (step 6:
no node is missed afterwards, horizon end, the trace unchanged); "T on a jump's arc after the
simulation places a gate that resolves there" (step 7, as the steps inside a jump, without the
airborne()/ground() neighbours: J3 is no compound any more). "A drop beyond the front of a
re-simulation by checkpoint places nothing" (step 8, fix round 1: at the drop the path is SIMULATING
after a checkpoint restore for the text; afterwards the only new node is the timer of Y, no gate was
added, nothing is missed, horizon end, the trace unchanged). Fix round 2: T, Y and an armed click
beyond the front place nothing either (the same step). "A checkpoint run never answers beyond its
cursor" (Task 18 of plan 2, replacing the check that wanted a frame with old samples beyond the
cursor, which the cut of the old samples before a re-simulation makes impossible): every run that
reached its changed tick answered the cursor there and held no sample beyond it (samples == cursor:
the cut's own statement, fix round 1), and no tick of any checkpoint run logged "checkpoint run
answers beyond its cursor". "Delete of a gate the run has not reached yet is refused"
(step 1d: SIMULATING at the Delete, one toast of the placing, one node more than the opening, then
the opening's nodes and text).
"""
import os
import re

NAME = "edit_place"
ORDER = 225

DRAG = """@wait_ms 1600
tas_editor_ui at tile:{tile}
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui at {where}
@wait_frames 3
tas_editor_ui at {where}
@wait_frames 2
tas_editor_ui up 0
@wait_frames 2
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 5
@wait editor edit
"""

KEY_AT = """@wait_ms 1600
tas_editor_ui at {where}
@wait_frames 3
tas_editor_ui key {key}
tas_editor_ui keyup {key}
@wait_frames 2
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 5
@wait editor edit
"""

# The pointer on the trail in the air of the fourth jump (J3, tick 330): Y (a timer there: a re-simulation begins),
# and two frames later, while it runs, T.
IMMEDIATE = """@wait_ms 1600
tas_editor_ui at tick:330
@wait_frames 3
tas_editor_ui key kY
tas_editor_ui keyup kY
@wait_frames 2
tas_editor_ui key kT
tas_editor_ui keyup kT
@wait_frames 2
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 5
@wait editor edit
"""

HEAD = """@log edit_place {name} begin
@timeout 300
@wait_menu
{console}tas_editor_open {project}
@wait editor edit
tas_editor_ui at panel:outline
tas_editor_ui key kHOME
tas_editor_ui keyup kHOME
@wait_frames 2
@wait editor edit
@wait_frames 60
tas_editor_ui click text:palette:Triggers
@wait_frames 5
@log edit_place step open
tas_editor_dump
"""

TAIL = """tas_editor_text
tas_editor_close
@wait_menu
@log edit_place {name} end
@flush
quit
"""


# One rendered frame per simulated tick ("tas_editor_sim render"), so that the re-simulation by
# checkpoint that Y at tick 100 starts is still on its first ticks when the Gate tile is dropped on the
# timeline at tick 400, beyond its front; a dump right after the drop, then the fast simulation again.
BEYOND = """@wait_ms 1600
tas_editor_sim render
tas_editor_ui at timeline:100
@wait_frames 3
tas_editor_ui key kY
tas_editor_ui keyup kY
@wait_frames 3
tas_editor_ui at tile:Gate
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui at timeline:400
@wait_frames 3
tas_editor_ui at timeline:400
@wait_frames 2
tas_editor_ui up 0
@wait_frames 2
@log edit_place step beyond_drop
tas_editor_dump
tas_editor_ui at panel:timeline
@wait_frames 2
tas_editor_ui key kT
tas_editor_ui keyup kT
@wait_frames 2
tas_editor_ui key kY
tas_editor_ui keyup kY
@wait_frames 2
tas_editor_ui click tile:Timer_steps
@wait_frames 2
tas_editor_ui click tile:Gate
@wait_frames 2
tas_editor_ui click panel:timeline
@wait_frames 2
tas_editor_sim fast
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 5
@wait editor edit
"""

# The start row selected and J: a jump on the start (autostart mode 0: no lead), whose take-off run
# begins with the start's own +autosprint and +forward.
START_JUMP = """@wait_ms 1600
tas_editor_ui click text:outline:Start
@wait_frames 5
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 2
tas_editor_ui key kJ
tas_editor_ui keyup kJ
@wait_frames 2
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 5
@wait editor edit
"""

DELETE = """@wait_ms 1600
tas_editor_ui at panel:outline
@wait_frames 3
tas_editor_ui key kDELETE
tas_editor_ui keyup kDELETE
@wait_frames 2
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 5
@wait editor edit
"""

# Task 18 of plan 2: "tas_editor_sim render" (one rendered frame per simulated tick), the Gate tile
# dropped on the timeline at tick 223 (J1's wait after landing: its placing re-simulates by checkpoint
# from before it) and Delete two frames later, while that run has not passed the gate: the removal is
# refused with the placing's toast; then "tas_editor_sim fast" and Delete again once the path is drawn.
EARLY_DELETE = """@wait_ms 1600
tas_editor_sim render
tas_editor_ui at tile:Gate
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui at timeline:223
@wait_frames 3
tas_editor_ui at timeline:223
@wait_frames 2
tas_editor_ui up 0
@wait_frames 2
@log edit_place step e_drop
tas_editor_dump
tas_editor_ui at panel:outline
@wait_frames 1
tas_editor_ui key kDELETE
tas_editor_ui keyup kDELETE
@wait_frames 2
tas_editor_sim fast
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 5
@wait editor edit
"""

# Q2 of play test 2: the Gate row selected (its strafebot switch shows Auto: the console's value is on and
# the script has no token) and a click on Auto, the state it shows: the text and the path stay.
AUTO = """@wait_ms 1600
tas_editor_ui click text:outline:Gate
@wait_frames 5
@wait editor edit
tas_editor_ui at panel:inspector
@wait_frames 2
tas_editor_ui wheel -20
@wait_frames 3
tas_editor_ui click strafebot:auto
@wait_frames 5
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 5
@wait editor edit
"""

# Fix round 1 of Task 27 (minor 15, ruling 1): a click on Off at the same gate. Its toast is logged
# between the marker "off_click" and the next step.
OFF = """@log edit_place step off_click
tas_editor_ui click text:outline:Gate
@wait_frames 5
@wait editor edit
tas_editor_ui at panel:inspector
@wait_frames 2
tas_editor_ui wheel -20
@wait_frames 3
tas_editor_ui click strafebot:off
@wait_frames 5
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 5
@wait editor edit
"""

UNDO = """tas_editor_undo
@wait_frames 2
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 5
@wait editor edit
"""


def step(name):
	return "@log edit_place step %s\ntas_editor_dump\n" % name


def bar_step(name):
	"""The dump and the exported trace of the predicted path (trace ep_bar_<name>)."""
	return step(name) + "tas_editor_export_trace ep_bar_%s\n" % name


# The bar steps whose dump is followed by an exported trace, in order.
BAR_TRACES = ("open", "world", "undo", "a_gate", "a_gone", "w_gate", "w_undo1", "w_timer", "w_undo2", "w_t", "w_undo3", "p_gate", "p_undo", "w_gate2", "w_gone", "p_gate2", "p_gone", "timeline", "timer", "t_air", "undo_t", "y_air", "immediate", "again", "beyond", "auto", "off")

TOWER_TEST = (HEAD.format(name="tower", project="tas_test_base", console="")
	+ DRAG.format(tile="Gate", where="tick:80") + step("world")
	+ DRAG.format(tile="Gate", where="timeline:300") + step("timeline")
	+ KEY_AT.format(where="timeline_node:5", key="kY") + step("y_gate")
	+ KEY_AT.format(where="timeline:3", key="kY") + step("y_start") + "tas_editor_text\n"
	+ DRAG.format(tile="Gate", where="tick:200:30") + step("beside")
	+ START_JUMP + DRAG.format(tile="Timer_steps", where="text:outline:Start") + step("p5") + "tas_editor_text\n"
	+ TAIL.format(name="tower"))

# The compound jumps of the Bar project: J0 to J3. A drop inside a jump ends that compound (its items
# are shown as single rows), so air:<k> and timeline_air:<k> count the compounds that are left: after
# the world drop on J1 and its undo all four are there; after the timeline drop (J3) and the timer
# (J0) J1 is air:0; after T there and its undo J1 is timeline_air:0 again.
BAR_TEST = (HEAD.format(name="bar", project="tas_test_place_bar", console="tas_strafebot 1" + chr(10))
	+ "tas_editor_export_trace ep_bar_open\ntas_editor_text\n"
	+ DRAG.format(tile="Gate", where="air:1") + bar_step("world")
	+ UNDO + bar_step("undo")
	+ DRAG.format(tile="Gate", where="air:1") + bar_step("a_gate")
	+ DELETE + bar_step("a_gone") + "tas_editor_text\n"
	+ DRAG.format(tile="Gate", where="timeline:223") + bar_step("w_gate")		# J1's wait after landing: ground (222) + 1
	+ UNDO + bar_step("w_undo1")
	+ DRAG.format(tile="Timer_steps", where="timeline:224") + bar_step("w_timer")	# ground + 2
	+ UNDO + bar_step("w_undo2")
	+ KEY_AT.format(where="timeline:225", key="kT") + bar_step("w_t")		# ground + 3
	+ UNDO + bar_step("w_undo3")
	+ DRAG.format(tile="Gate", where="timeline:389") + bar_step("p_gate")		# the last waitPH(50) (367 to 417): its start + 22
	+ UNDO + bar_step("p_undo")
	+ DRAG.format(tile="Gate", where="timeline:223") + bar_step("w_gate2")
	+ DELETE + bar_step("w_gone") + "tas_editor_text\n"
	+ DRAG.format(tile="Gate", where="timeline:389") + bar_step("p_gate2")
	+ DELETE + bar_step("p_gone") + "tas_editor_text\n"
	+ EARLY_DELETE + step("e_kept") + "tas_editor_text\n"
	+ DELETE + step("e_gone") + "tas_editor_text\n"
	+ DRAG.format(tile="Gate", where="timeline_air:3") + bar_step("timeline")		# J3 (see step 2 above)
	+ DRAG.format(tile="Timer_steps", where="air:0") + bar_step("timer")
	+ KEY_AT.format(where="air:0", key="kT") + bar_step("t_air")
	+ UNDO + bar_step("undo_t")
	+ KEY_AT.format(where="timeline_air:0", key="kY") + bar_step("y_air")
	+ IMMEDIATE + bar_step("immediate")
	+ KEY_AT.format(where="tick:345", key="kT") + bar_step("again")		# J3's arc, off the disc of the timer of Y at 330
	+ BEYOND + bar_step("beyond") + "tas_editor_text\n"
	+ AUTO + bar_step("auto") + "tas_editor_text\n"
	+ OFF + bar_step("off") + "tas_editor_text\n"
	+ TAIL.format(name="bar"))

# Task 20 of plan 2 (E-I5): a waitPH counts physics steps, ceil(n / L) ticks at tas_lockstep L. The
# project tas_test_place_steps walks from the Bar's southern arrival point for waitPH(201) (101 ticks at
# tas_lockstep 2: an odd count, which a placing splits as well since fix round 1 of Task 20), opened at
# tas_lockstep 2: the Timer steps tile dropped on the timeline at tick 60, undo, the Gate tile at tick 40,
# Delete.
STEPS_SCRIPT = ("; The edit_place scenario's project at tas_lockstep 2 (tools/tas_scenarios/edit_place.py).\r\n\r\n"
	"[script_stats]\r\nscript_type = default\r\nsave_name = tas_test_place_steps\r\n\r\n[script_event]\r\n"
	"yaw(90); pitch(0); +forward\r\nwaitPH(201)\r\n-forward\r\nwaitPH(20)\r\n")

STEPS_TEST = (HEAD.format(name="steps", project="tas_test_place_steps", console="tas_lockstep 2" + chr(10)) + "tas_editor_text\n"
	+ DRAG.format(tile="Timer_steps", where="timeline:60") + step("s_timer") + "tas_editor_text\n"
	+ UNDO + step("s_undo")
	+ DRAG.format(tile="Gate", where="timeline:40") + step("s_gate") + "tas_editor_text\n"
	+ DELETE + step("s_gone") + "tas_editor_text\n"
	+ TAIL.format(name="steps"))

NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=(-?\d+) tick=(-?\d+) text=(.*)$")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=\S+ status=(\S+) horizon=(\S+) ")
PLACE_LINE = re.compile(r"^\[tas_editor\] place tick (\S+)=(-?\d+)$")


def by_step(result):
	found = {}
	name = None
	for line in result.log_text.splitlines():
		line = line.strip()
		if line.startswith("[tas_test] edit_place step "):
			name = line.split(" step ", 1)[1].strip()
			found[name] = []
			continue
		if name:
			found[name].append(line)
	return found


def nodes_of(lines):
	"""The last dump's nodes in the lines: [(tick, text)] by node number."""
	nodes = []
	for line in lines:
		m = NODE_LINE.match(line)
		if not m:
			continue
		if int(m.group(1)) == 0:
			nodes = []
		nodes.append((int(m.group(3)), m.group(4).strip()))
	return nodes


def horizon_of(lines):
	found = None
	for line in lines:
		m = PATH_LINE.match(line)
		if m:
			found = m.group(3)
	return found


def new_node(before, after):
	"""The index of the node that is in after and not in before (the first that differs), else -1."""
	for i in range(len(after)):
		if i >= len(before) or after[i][1] != before[i][1]:
			return i
	return -1


# A synthetic Bar script (ruling S-50), not the user's route: the editor's jump compounds this scenario
# places into are airborne() nodes whose only item is -jump (TasEdDocument.inl:528-534), and every jump of
# the Bar fixture (barlift.ltx) holds a strafe key in the air, so none of its jumps is such a compound;
# strafe_start also needs a script without a strafebot token, and barlift.ltx starts with tas_strafebot 1.
# The run-up is barlift's (its yaw, pitch and first gate), then four plain jumps and a timer.
SYNTH_EVENTS = (
	"yaw(-58);pitch(25);+autosprint;+forward;",
	"zone(324, 6,-162.5 | 2, 3, 0, 58, 90);",
	"+jump;airborne();-jump;ground();waitPH(4);",
	"+jump;airborne();-jump;ground();waitPH(4);",
	"+jump;airborne();-jump;ground();waitPH(4);",
	"+jump;airborne();-jump;ground();waitPH(4);",
	"waitPH(50);-forward;-autosprint",
)


def synthetic_script(h):
	"""SYNTH_EVENTS as a default script with the save tas_test_place_bar (a copy of tasdev_bar_south). No file
	is read; h is not used."""
	return ("; The edit_place scenario's Bar project: synthetic, barlift's run-up and four plain jumps (edit_place.py).\r\n\r\n"
		"[script_stats]\r\nscript_type = default\r\nsave_name = tas_test_place_bar\r\n\r\n[script_event]\r\n"
		+ "\r\n".join(SYNTH_EVENTS) + "\r\n")


def steps_checks(checks, steps):
	"""The project at tas_lockstep 2 (E-I5): the dropped timer resolves on its tick and its count is in
	steps (twice the ticks), the gate resolves within one tick of its drop, every other node keeps its
	tick, and Delete gives the opening's text back."""
	opened = nodes_of(steps.get("open", []))
	for name, kind, tick, what in (("s_timer", "waitPH(", 60, "a timer"), ("s_gate", "zone(", 40, "a gate")):
		after = nodes_of(steps.get(name, []))
		k = new_node(opened, after)
		rest = [n for i, n in enumerate(after) if i != k]
		node = after[k] if 0 <= k < len(after) else None
		count_ok = kind != "waitPH(" or (node is not None and node[1] == "waitPH(%d)" % (2 * tick))
		ok = (node is not None and node[1].startswith(kind) and abs(node[0] - tick) <= (0 if kind == "waitPH(" else 1) and count_ok
			and [n[0] for n in rest] == [n[0] for n in opened] and len(opened) > 1 and horizon_of(steps.get(name, [])) == "end")
		line = "new node %s at tick %s, dropped on tick %d; the other nodes %s (%s at the opening)" % (
			node[1][:24] if node else "-", node[0] if node else "-", tick, [n[0] for n in rest], [n[0] for n in opened])
		text = "edit_place steps: %s dropped at tas_lockstep 2 counts its wait in physics steps" % what
		checks.append((ok, "%s (%s)" % (text, line) if ok else "%s: %s" % (text, line)))
	before, after = events_of(steps.get("open", [])), events_of(steps.get("s_gone", []))
	ok = bool(before) and before == after and nodes_of(steps.get("s_gone", [])) == opened
	text = "edit_place steps: the gate taken out with Delete at tas_lockstep 2 gives the text back"
	checks.append((ok, text if ok else "%s: %s, at the opening %s" % (text, after, before)))


def events_of(lines):
	"""The [script_event] lines of the last "tas_editor_text" in the lines, without comments."""
	events = []
	inside = False
	for l in lines:
		if "text| " not in l:
			continue
		t = l.split("text| ", 1)[1].strip()
		if t.startswith("[script_stats]"):
			events = []
		if t.startswith("["):
			inside = t.lower() == "[script_event]"
			continue
		if inside and t and not t.startswith(";"):
			events.append(t)
	return events


def places_by_step(result):
	"""{step: {test name: tick}}: the "place tick" lines logged before a step's marker belong to that step."""
	found = {}
	pending = {}
	for line in result.log_text.splitlines():
		line = line.strip()
		m = PLACE_LINE.match(line)
		if m:
			pending[m.group(1)] = int(m.group(2))
			continue
		if line.startswith("[tas_test] edit_place step "):
			found[line.split(" step ", 1)[1].strip()] = pending
			pending = {}
	return found


def inplace_check(h, checks, text, steps, before_name, after_name, placed, kind, inside, traces, split=False, tol=1):
	"""One new node of the kind (its text starts with kind) that resolves within tol ticks of placed;
	inside: it stands between a jump's airborne() and ground(); every other node keeps its text and
	tick, the prediction goes on to the end and the exported trace equals the one before. split: the new
	node stands in a wait after landing, and the wait after it is shorter (its text differs, its tick is
	the one it had)."""
	before = nodes_of(steps.get(before_name, []))
	after = nodes_of(steps.get(after_name, []))
	k = new_node(before, after)
	horizon = horizon_of(steps.get(after_name, []))
	if k < 1 or len(after) != len(before) + 1 or not after[k][1].startswith(kind):
		checks.append((False, "%s: no single new node %s... (before %d nodes, after %d, first difference %d %s)" % (text, kind, len(before), len(after), k, after[k][1] if 0 <= k < len(after) else "-")))
		return
	tick = after[k][0]
	rest = after[:k] + after[k + 1:]
	moved = ["node %d %s at %d (was %d)" % (i, b[1][:24], a[0], b[0]) for i, (a, b) in enumerate(zip(rest, before)) if (a[0] != b[0] or (a[1] != b[1] and not (split and i == k)))]
	if split and not (k < len(rest) and rest[k][1].startswith("waitPH(") and rest[k][1] != before[k][1]):
		moved.append("the wait after the new node is not shorter")
	neighbours = "%s / %s" % (after[k - 1][1][:24], after[k + 1][1][:24] if k + 1 < len(after) else "-")
	in_jump = not inside or (after[k - 1][1] == "airborne()" and k + 1 < len(after) and after[k + 1][1] == "ground()")
	same, trace_line = h.identical_traces(traces[0], traces[1])
	ok = tick >= 0 and placed is not None and abs(tick - placed) <= tol and not moved and in_jump and horizon == "end" and same
	line = "new node %d %s at tick %d, placed on tick %s, between %s; %s; horizon %s; trace %s" % (
		k, after[k][1][:40], tick, placed, neighbours, "every other node keeps its tick" if not moved else "moved: " + ", ".join(moved[:4]), horizon, trace_line)
	checks.append((ok, "%s (%s)" % (text, line) if ok else "%s: %s" % (text, line)))


def gate_check(checks, text, steps, before_name, after_name, placed):
	before = nodes_of(steps.get(before_name, []))
	after = nodes_of(steps.get(after_name, []))
	k = new_node(before, after)
	horizon = horizon_of(steps.get(after_name, []))
	if k < 0 or not after[k][1].startswith("zone("):
		checks.append((False, "%s: no new gate node (before %d nodes, after %d)" % (text, len(before), len(after))))
		return
	tick = after[k][0]
	# A gate of the default thickness (0.2 m) is entered up to a few ticks before the actor is at its middle.
	ok = tick >= 0 and placed is not None and placed - 3 <= tick <= placed + 1 and horizon == "end"
	line = "gate node %d at tick %d, dropped on tick %s, horizon %s" % (k, tick, placed, horizon)
	checks.append((ok, "%s (%s)" % (text, line) if ok else "%s: %s" % (text, line)))


def run(h, options):
	session_basic = h.scenario_helper("session_basic")
	session_basic.install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	bar_target = os.path.join(h.APPDATA, "tas_scripts", "tas_test_place_bar.ltx")
	h.install_appdata_script("tas_test_place_bar.ltx", synthetic_script(h))
	h.install_appdata_script("tas_test_place_steps.ltx", STEPS_SCRIPT)
	h.install_saves({"tas_test_base": "cnpptower", "tas_test_place_bar": "tasdev_bar_south", "tas_test_place_steps": "tasdev_bar_south"})
	h.move_config_file_aside("main.ltx")
	checks = []
	for name, test in (("tower", TOWER_TEST), ("bar", BAR_TEST), ("steps", STEPS_TEST)):
		if name == "bar":
			for t in BAR_TRACES:
				h.keep_trace("ep_bar_%s" % t, "stale")
		result, _ = session_basic.play(h, "edit_place_%s" % name, test, "0", "ep_%s" % name)
		traces = dict((t, h.keep_trace("ep_bar_%s" % t, "edit_place_bar")) for t in BAR_TRACES) if name == "bar" else {}
		problem = h.run_problem(result)
		if problem:
			checks.append((False, "edit_place %s: run: %s" % (name, problem)))
		steps = by_step(result)
		for line in result.lines("[tas_editor] "):
			if any(w in line for w in (" node ", " path ", "place tick", " none (", "error", "text| ")):
				h.note("%s: %s" % (name, line))
		errors = [l for l in result.lines("[tas_editor] error")] + [l for l in result.lines("[tas_editor] ") if " none (" in l and "(held)" not in l]
		checks.append((not errors, "edit_place %s: no error line" % name + ("" if not errors else ": " + "; ".join(errors))))
		if name == "tower":
			gate_check(checks, "edit_place tower: a gate dropped on the trail resolves", steps, "open", "world", 80)
			gate_check(checks, "edit_place tower: a gate dropped on the timeline resolves", steps, "world", "timeline", 300)
			# Y on the gate's tick: the timer follows the gate, which keeps its tick.
			before = nodes_of(steps.get("timeline", []))
			after = nodes_of(steps.get("y_gate", []))
			k = new_node(before, after)
			gate_tick = before[5][0] if len(before) > 5 else None
			ok = k == 6 and len(after) > 6 and after[5][1] == before[5][1] and after[5][0] == gate_tick and gate_tick is not None and gate_tick >= 0 and after[6][1].startswith("waitPH(") and horizon_of(steps.get("y_gate", [])) == "end"
			line = "new node %d %s, gate %s at %s (was %s)" % (k, after[k][1] if 0 <= k < len(after) else "-", after[5][1] if len(after) > 5 else "-", after[5][0] if len(after) > 5 else "-", gate_tick)
			checks.append((ok, "edit_place tower: Y on a gate's tick goes after the gate (%s)" % line if ok else "edit_place tower: Y on a gate's tick goes after the gate: %s" % line))
			# Y inside the start's stretch: the start keeps its items, the node after the timer its tick.
			before = nodes_of(steps.get("y_gate", []))
			after = nodes_of(steps.get("y_start", []))
			events = events_of(steps.get("y_start", []))
			joined = " ".join(events)
			start_kept = joined.find("+autosprint") >= 0 and joined.find("+forward") >= 0 and joined.find("+forward") < joined.find("waitPH(3)")
			ok = start_kept and len(after) == len(before) + 1 and after[1][0] == 3 and len(before) > 1 and after[2][0] == before[1][0] and horizon_of(steps.get("y_start", [])) == "end"
			line = "events %s; node 1 %s, node 2 at %s (was %s)" % (" | ".join(events[:4]), after[1] if len(after) > 1 else "-", after[2][0] if len(after) > 2 else "-", before[1][0] if len(before) > 1 else "-")
			checks.append((ok, "edit_place tower: Y inside the start's stretch keeps the start's items (%s)" % line if ok else "edit_place tower: Y inside the start's stretch keeps the start's items: %s" % line))
			# Q1 of play test 2: a gate dropped 30 px beside the trail (snap path, the default) lands on the
			# nearest sample's tick, not where the pointer's ray meets the level; no node after it is missed.
			before = nodes_of(steps.get("y_start", []))
			after = nodes_of(steps.get("beside", []))
			k = new_node(before, after)
			if k < 0 or not after[k][1].startswith("zone("):
				checks.append((False, "edit_place tower: a gate dropped beside the trail snaps to it: no new gate node (before %d nodes, after %d)" % (len(before), len(after))))
			else:
				kept = len(after) == len(before) + 1 and all(after[j][0] == before[j - 1][0] for j in range(k + 1, len(after)))
				ok = after[k][0] == 200 and kept and horizon_of(steps.get("beside", [])) == "end"
				line = "gate node %d at tick %d (want 200), dropped 30 px beside tick 200, later nodes keep their ticks %s, horizon %s" % (k, after[k][0], kept, horizon_of(steps.get("beside", [])))
				checks.append((ok, "edit_place tower: a gate dropped beside the trail snaps to it (%s)" % line if ok else "edit_place tower: a gate dropped beside the trail snaps to it: %s" % line))
			# P5 with a take-off run on the start (keep_own_presses): the Timer tile dropped on the start
			# row of a start that holds a jump leaves the start's +autosprint and +forward on the start;
			# only the jump moves behind the timer, and it takes off after it. (The jump on the start
			# changes the route: the gate of step 1 is missed afterwards, so the horizon is not checked.)
			events = events_of(steps.get("p5", []))
			joined = " ".join(events)
			at = dict((w, joined.find(w)) for w in ("+autosprint", "+forward", "waitPH(10)", "+jump"))
			after = nodes_of(steps.get("p5", []))
			ok = (min(at.values()) >= 0 and at["+autosprint"] < at["waitPH(10)"] and at["+forward"] < at["waitPH(10)"] < at["+jump"]
				and len(after) > 2 and after[1][1] == "waitPH(10)" and after[1][0] == 10 and after[2][1] == "airborne()" and after[2][0] > 10)
			line = "events %s; node 1 %s, node 2 %s" % (" | ".join(events[:5]), after[1] if len(after) > 1 else "-", after[2] if len(after) > 2 else "-")
			checks.append((ok, "edit_place tower: a timer dropped on a start that holds a jump keeps the start's keys (%s)" % line if ok else "edit_place tower: a timer dropped on a start that holds a jump keeps the start's keys: %s" % line))
		elif name == "steps":
			steps_checks(checks, steps)
		else:
			placed = places_by_step(result)
			open_trace = traces.get("open")
			# An element placed on a tick inside a jump stands there, between the jump's airborne() and
			# ground(): it resolves on that tick and nothing after it moves (the trace is the same).
			inplace_check(h, checks, "edit_place bar: a gate dropped on a jump's arc stands where it was dropped", steps, "open", "world",
				placed.get("world", {}).get("air:1"), "zone(", True, (open_trace, traces.get("world")))
			# The undo of that drop is one step: the jump is a compound again.
			before = nodes_of(steps.get("open", []))
			after = nodes_of(steps.get("undo", []))
			same, trace_line = h.identical_traces(open_trace, traces.get("undo"))
			ok = after == before and bool(before) and same
			line = "%d nodes (%d before the drop), trace %s" % (len(after), len(before), trace_line)
			checks.append((ok, "edit_place bar: the drop on the arc is undone in one step (%s)" % line if ok else "edit_place bar: the drop on the arc is undone in one step: %s" % line))
			# Fix round 2: what stands in a jump's air is taken out again with Delete: the nodes, the
			# script's text and the exported trace are those of the opening.
			inplace_check(h, checks, "edit_place bar: a gate dropped on the arc again", steps, "undo", "a_gate",
				placed.get("a_gate", {}).get("air:1"), "zone(", True, (open_trace, traces.get("a_gate")))
			before = nodes_of(steps.get("open", []))
			after = nodes_of(steps.get("a_gone", []))
			same, trace_line = h.identical_traces(open_trace, traces.get("a_gone"))
			text_before, text_after = events_of(steps.get("open", [])), events_of(steps.get("a_gone", []))
			ok = after == before and bool(before) and text_after == text_before and bool(text_before) and same
			line = "%d nodes (%d before), script text %s, trace %s" % (len(after), len(before), "the same" if text_after == text_before else "DIFFERENT", trace_line)
			checks.append((ok, "edit_place bar: a gate in a jump's air is taken out again with Delete (%s)" % line if ok else "edit_place bar: a gate in a jump's air is taken out again with Delete: %s" % line))
			# Fix round 2: an element put in a jump's wait after landing (J1, ticks 222 to 226, a chain: the
			# next take-off is at its end) splits the wait: the sum of the ticks stays.
			inplace_check(h, checks, "edit_place bar: a gate dropped in a jump's wait after landing keeps the route's timing", steps, "a_gone", "w_gate",
				223, "zone(", False, (open_trace, traces.get("w_gate")), True, 3)
			inplace_check(h, checks, "edit_place bar: a timer dropped in a jump's wait after landing keeps the route's timing", steps, "w_undo1", "w_timer",
				224, "waitPH(", False, (open_trace, traces.get("w_timer")), True)
			inplace_check(h, checks, "edit_place bar: T in a jump's wait after landing keeps the route's timing", steps, "w_undo2", "w_t",
				225, "zone(", False, (open_trace, traces.get("w_t")), True, 3)
			inplace_check(h, checks, "edit_place bar: a gate dropped in a plain timer wait keeps the route's timing", steps, "w_undo3", "p_gate",
				389, "zone(", False, (open_trace, traces.get("p_gate")), True, 3)
			before = nodes_of(steps.get("open", []))
			after = nodes_of(steps.get("w_undo3", []))
			ok = after == before and bool(before)
			checks.append((ok, "edit_place bar: the placings in the wait after landing are undone in one step each (%d nodes, %d at the opening)" % (len(after), len(before)) if ok else "edit_place bar: the placings in the wait after landing are undone: %d nodes, %d at the opening" % (len(after), len(before))))
			# Fix round 3: Delete of a gate that split a wait gives the ticks back: the script's text, the
			# nodes and the exported trace are those of the opening.
			for name, where, kind in (("w_gone", "in a jump's wait after landing", "w_gate2"), ("p_gone", "in a plain timer wait", "p_gate2")):
				before, after = nodes_of(steps.get("open", [])), nodes_of(steps.get(name, []))
				same, trace_line = h.identical_traces(open_trace, traces.get(name))
				text_before, text_after = events_of(steps.get("open", [])), events_of(steps.get(name, []))
				ok = after == before and bool(before) and text_after == text_before and bool(text_before) and same and len(nodes_of(steps.get(kind, []))) == len(before) + 1
				line = "%d nodes (%d before), script text %s, trace %s" % (len(after), len(before), "the same" if text_after == text_before else "DIFFERENT", trace_line)
				checks.append((ok, "edit_place bar: a gate placed %s and taken out with Delete gives the ticks back (%s)" % (where, line) if ok else "edit_place bar: a gate placed %s and taken out with Delete gives the ticks back: %s" % (where, line)))
			# Task 18 of plan 2: Delete while the placing's re-simulation has not passed the gate is refused
			# with the placing's toast (nothing changes: one node more than the opening); Delete once the
			# path is drawn gives the ticks back (the opening's nodes and text).
			drop = steps.get("e_drop", [])
			status = None
			for l in drop:
				m = PATH_LINE.match(l)
				if m:
					status = m.group(2)
			toast = [l for l in drop if l == "[tas_editor] toast The path there is still being simulated: place it again when it is drawn in full"]
			opening, kept, gone = nodes_of(steps.get("open", [])), nodes_of(steps.get("e_kept", [])), nodes_of(steps.get("e_gone", []))
			text_open, text_gone = events_of(steps.get("open", [])), events_of(steps.get("e_gone", []))
			ok = status == "SIMULATING" and len(toast) == 1 and len(kept) == len(opening) + 1 and gone == opening and bool(opening) and text_gone == text_open and bool(text_open)
			line = "at the Delete: status %s, %d toasts; %d nodes after it (%d at the opening), %d after the Delete once drawn, script text %s" % (
				status, len(toast), len(kept), len(opening), len(gone), "the same" if text_gone == text_open else "DIFFERENT")
			checks.append((ok, "edit_place bar: Delete of a gate the run has not reached yet is refused (%s)" % line if ok else "edit_place bar: Delete of a gate the run has not reached yet is refused: %s" % line))
			after = nodes_of(steps.get("p_undo", []))
			ok = after == before and bool(before)
			checks.append((ok, "edit_place bar: the placing in the plain timer wait is undone in one step (%d nodes, %d at the opening)" % (len(after), len(before)) if ok else "edit_place bar: the placing in the plain timer wait is undone: %d nodes, %d at the opening" % (len(after), len(before))))
			inplace_check(h, checks, "edit_place bar: a gate dropped on a jump's arc on the timeline stands where it was dropped", steps, "w_undo3", "timeline",
				placed.get("timeline", {}).get("timeline_air:3"), "zone(", True, (open_trace, traces.get("timeline")))
			inplace_check(h, checks, "edit_place bar: a timer dropped on a jump's arc resolves where it was dropped", steps, "timeline", "timer",
				placed.get("timer", {}).get("air:0"), "waitPH(", True, (open_trace, traces.get("timer")))
			inplace_check(h, checks, "edit_place bar: T at a tick inside a jump puts the gate there", steps, "timer", "t_air",
				placed.get("t_air", {}).get("air:0"), "zone(", True, (open_trace, traces.get("t_air")))
			before = nodes_of(steps.get("timer", []))
			after = nodes_of(steps.get("undo_t", []))
			ok = after == before and bool(before)
			line = "%d nodes, %d before T" % (len(after), len(before))
			checks.append((ok, "edit_place bar: T inside a jump is undone in one step (%s)" % line if ok else "edit_place bar: T inside a jump is undone in one step: %s" % line))
			inplace_check(h, checks, "edit_place bar: Y at a tick inside a jump puts the timer there", steps, "undo_t", "y_air",
				placed.get("y_air", {}).get("timeline_air:0"), "waitPH(", True, (open_trace, traces.get("y_air")))
			# T while the path is being simulated: nothing is placed against the old ticks (or what is
			# placed resolves); T again afterwards places a gate that resolves where it was placed.
			before = nodes_of(steps.get("y_air", []))
			after = nodes_of(steps.get("immediate", []))
			gates_before = len([n for n in before if n[1].startswith("zone(")])
			missed = [n for n in after if n[0] < 0]
			horizon = horizon_of(steps.get("immediate", []))
			same, trace_line = h.identical_traces(open_trace, traces.get("immediate"))
			ok = not missed and horizon == "end" and same
			line = "%d nodes (%d before, with the timer of Y), %d gates (%d before), %d missed, horizon %s, trace %s" % (len(after), len(before), len([n for n in after if n[1].startswith("zone(")]), gates_before, len(missed), horizon, trace_line)
			checks.append((ok, "edit_place bar: T during a re-simulation places nothing that is missed (%s)" % line if ok else "edit_place bar: T during a re-simulation places nothing that is missed: %s" % line))
			inplace_check(h, checks, "edit_place bar: T on a jump's arc after the simulation places a gate that resolves there", steps, "immediate", "again",
				345, "zone(", False, (open_trace, traces.get("again")))
			# A drop beyond the front of a re-simulation by checkpoint places nothing: right after it the
			# dump says SIMULATING with the front (simulated_to) before tick 400; afterwards the only new
			# node is the timer of Y, nothing is missed and the trace is the same.
			drop_lines = steps.get("beyond_drop", [])
			status = None
			front = None
			for l in drop_lines:
				m = re.match(r"^\[tas_editor\] path ticks=\d+ hash=\S+ status=(\S+) ", l)
				if m:
					status = m.group(1)
				m = re.match(r"^\[tas_editor\] playhead=\d+ simulated_to=(\d+) ", l)
				if m:
					front = int(m.group(1))
			restored = [l for l in steps.get("again", []) if "checkpoint restored" in l and "for text" in l]
			before = nodes_of(steps.get("again", []))
			after = nodes_of(steps.get("beyond", []))
			k = new_node(before, after)
			gates = (len([n for n in before if n[1].startswith("zone(")]), len([n for n in after if n[1].startswith("zone(")]))
			missed = [n for n in after if n[0] < 0]
			horizon = horizon_of(steps.get("beyond", []))
			same, trace_line = h.identical_traces(open_trace, traces.get("beyond"))
			ok = (status == "SIMULATING" and bool(restored) and len(after) == len(before) + 1 and 0 < k < len(after) and after[k][1].startswith("waitPH(")
				and gates[1] == gates[0] and not missed and horizon == "end" and same)
			line = "at the drop: status %s, simulated_to %s, %s; %d nodes (%d before), new node %s, %d gates (%d before), %d missed, horizon %s, trace %s" % (
				status, front, restored[-1].split("] ", 1)[1] if restored else "no checkpoint restore", len(after), len(before),
				after[k][1][:24] if 0 <= k < len(after) else "-", gates[1], gates[0], len(missed), horizon, trace_line)
			checks.append((ok, "edit_place bar: a drop beyond the front of a re-simulation by checkpoint places nothing (%s)" % line if ok else "edit_place bar: a drop beyond the front of a re-simulation by checkpoint places nothing: %s" % line))
			# Q2 of play test 2: a click on the strafebot switch's shown state (Auto, the console's value on and
			# no token in the script) is no edit: the script's text, its nodes and the path are those of the
			# step before the click (no pin at the head of the script, no token at the gate).
			same, trace_line = h.identical_traces(traces.get("beyond"), traces.get("auto"))
			before_events, auto_events = events_of(steps.get("beyond", [])), events_of(steps.get("auto", []))
			ok = bool(before_events) and auto_events == before_events and same and nodes_of(steps.get("auto", [])) == nodes_of(steps.get("beyond", [])) \
				and not any(e.startswith("tas_strafebot") for e in auto_events[:1])
			line = "%d event lines before the click, %d after it; first line %s; trace %s" % (
				len(before_events), len(auto_events), auto_events[0][:40] if auto_events else "-", trace_line)
			checks.append((ok, "edit_place bar: a click on the strafebot switch's shown state changes nothing (%s)" % line if ok else "edit_place bar: a click on the strafebot switch's shown state changes nothing: %s" % line))
			# Fix round 1 of Task 27 (minor 15, ruling 1): a click on Off at the gate changes the gate's line
			# only (its token is written there), no token stands at the head of the script, the path is
			# simulated again, and the toast says how many later jumps run without the bot (the jumps
			# after the gate in the text, counted here from the text itself).
			off_events = events_of(steps.get("off", []))
			gate_lines = [i for i, e in enumerate(auto_events) if e.startswith("zone(")]
			changed = [i for i in range(min(len(auto_events), len(off_events))) if auto_events[i] != off_events[i]]
			later = sum(e.count("+jump") for e in auto_events[(gate_lines[0] + 1 if gate_lines else 0):]) + (auto_events[gate_lines[0]].count("+jump") if gate_lines else 0)
			toasts = [l.split("toast ", 1)[1] for l in steps.get("off_click", []) if "[tas_editor] toast Strafebot" in l]
			# The gate's node holds the zone and the run of the jump taken off in it, which the text puts on the
			# next line: the token stands on one of those two lines. The toast counts the jump rows of the outline
			# (clean compounds: a jump whose airborne wait the script splits is no jump row), so N is at least 1
			# and at most the jumps in the text.
			counted = [int(m.group(1)) for m in (re.match(r"^Strafebot off from here: (\d+) later jumps run without it$", t) for t in toasts) if m]
			ok = (bool(auto_events) and len(off_events) == len(auto_events) and len(changed) == 1 and bool(gate_lines) and changed[0] in (gate_lines[0], gate_lines[0] + 1)
				and "tas_strafebot 0" in off_events[changed[0]] and not any(e.startswith("tas_strafebot") for e in off_events[:1])
				and later > 0 and len(toasts) == 1 and len(counted) == 1 and counted[0] == later)
			line = "%d lines changed (first %s), head %s, later jumps %d, toasts %s" % (
				len(changed), changed[0] if changed else "-", off_events[0][:40] if off_events else "-", later, toasts)
			checks.append((ok, "edit_place bar: a click on Off at the gate changes only the gate's line and the toast says how many jumps (%s)" % line if ok else "edit_place bar: a click on Off at the gate changes only the gate's line and the toast says how many jumps: %s" % line))
			# R1 of play test 3: the switch shows the state the gate runs with. The dump's line
			# "model strafebot_switch=<n>" is the segment the inspector drew as chosen in the last frame
			# (0 Off, 1 Auto): Auto before the click (the console's value is on, the script has no token), Off after it.
			def switch_of(lines):
				found = [int(m.group(1)) for m in (re.search(r"model strafebot_switch=(-?\d+)", l) for l in lines) if m]
				return found[-1] if found else None
			shown_auto, shown_off = switch_of(steps.get("auto", [])), switch_of(steps.get("off", []))
			ok = shown_auto == 1 and shown_off == 0
			line = "the switch showed %s before the click and %s after it" % (shown_auto, shown_off)
			checks.append((ok, "edit_place bar: after a click on Off at the gate the strafebot switch shows Off (%s)" % line if ok else "edit_place bar: after a click on Off at the gate the strafebot switch shows Off: %s" % line))
			# Task 18 of plan 2: what must hold on the merged tree. A re-simulation by checkpoint cuts the
			# old text's samples from the changed tick on before it runs, so no frame has old samples
			# beyond the cursor (the check before wanted one). In every tick of a checkpoint run the
			# answer "up to which tick does the present run hold" (simulated_to) never exceeds the cursor:
			# the session logs "checkpoint run answers beyond its cursor" when it does; the runs that
			# reached their changed tick show that checkpoint runs were made, each answering the cursor.
			# Fix round 1: each of them also holds no sample beyond the cursor there (samples == cursor),
			# which is what the cut states; without the cut the old samples stand there (559).
			frames = []
			for l in result.lines("[tas_editor] checkpoint run at its changed tick"):
				m = re.search(r"cursor=(\d+) simulated_to=(\d+) path=(\d+)", l)
				if m:
					frames.append(tuple(int(g) for g in m.groups()))
			beyond = result.lines("[tas_editor] checkpoint run answers beyond its cursor")
			ok = bool(frames) and all(c == t == s for c, t, s in frames) and not beyond
			line = "%d runs reached their changed tick, (cursor, simulated_to, samples) %s; %d ticks answered beyond the cursor%s" % (
				len(frames), ", ".join(str(f) for f in frames[:4]), len(beyond), (": " + beyond[0].split("] ", 1)[1]) if beyond else "")
			checks.append((ok, "edit_place bar: a checkpoint run never answers beyond its cursor (%s)" % line if ok else "edit_place bar: a checkpoint run never answers beyond its cursor: %s" % line))
	# The scenario ends dirty: the session's recovery copies would make the next scenarios see "recovery
	# copy found" (Task 18 of plan 2, fix round 1).
	for script in ("tas_test_base.ltx", "tas_test_place_bar.ltx", "tas_test_place_steps.ltx"):
		h.remove_file(os.path.join(h.APPDATA, "tas_scripts", script + ".autosave"))
	return checks
