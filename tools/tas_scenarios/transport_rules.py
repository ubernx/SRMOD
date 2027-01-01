"""The speed chip starts nothing, a loop survives an edit, Stop returns to where play began (fix round 2
of Task 14 of plan 2: S5-01, S5-25, M9).

The project is session_basic's tas_test_base, early start mode 0, one game start:
1. Edit; a click on the speed chip ("tas_editor_ui click text:top_bar:1x"); a dump (the state stays
   edit, the model's speed is 2); Space: play starts at that speed ("[tas_editor] playing from tick
   <n> speed 2.000"); "tas_editor_pause", Edit.
2. The row "Timer 35 steps" selected (its tick is the dump's node 2), the loop key (kL): the loop
   plays; an item change from the console ("tas_editor_item_set 1 0 -crouch"); the re-simulation;
   the loop plays again from the row's tick; the loop key again, "tas_editor_pause", Edit.
3. "tas_editor_seek 5", Edit, Enter (play from selection), play, Backspace (Stop), Edit, a dump: the
   playhead is the row's tick.

Checks: "the speed chip sets the pace and starts nothing"; "loop playback goes on after an edit";
"Stop after play from selection returns to the selection's tick"; no "[tas_editor] error" line.
"""
import importlib.util
import os
import re

_spec = importlib.util.spec_from_file_location("tas_scenario_session_basic_helpers_tr", os.path.join(os.path.dirname(os.path.abspath(__file__)), "session_basic.py"))
session_basic = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(session_basic)

NAME = "transport_rules"
ORDER = 232

TEST = """@log transport_rules begin
@timeout 150
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 2
tas_editor_ui click text:top_bar:1x
@wait_frames 6
@log transport_rules speed
tas_editor_dump
tas_editor_ui key kSPACE
tas_editor_ui keyup kSPACE
@wait editor playing
@wait_frames 5
tas_editor_pause
@wait_frames 2
@wait editor edit
tas_editor_ui click text:outline:Timer_35_steps
@wait_frames 5
@wait editor edit
@log transport_rules loop
tas_editor_dump
tas_editor_ui key kL
tas_editor_ui keyup kL
@wait editor playing
@wait_frames 5
@log transport_rules edit
tas_editor_item_set 1 0 -crouch
@wait_frames 3
@wait editor playing
@wait_frames 3
@log transport_rules looped
tas_editor_ui key kL
tas_editor_ui keyup kL
tas_editor_pause
@wait_frames 2
@wait editor edit
tas_editor_seek 5
@wait_frames 2
@wait editor edit
@log transport_rules selection
tas_editor_ui key kRETURN
tas_editor_ui keyup kRETURN
@wait editor playing
@wait_frames 10
tas_editor_ui key kBACK
tas_editor_ui keyup kBACK
@wait_frames 3
@wait editor edit
@log transport_rules stopped
tas_editor_dump
tas_editor_close discard
@wait_menu
@log transport_rules end
@flush
quit
"""

STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
MODEL_LINE = re.compile(r"^\[tas_editor\] model playhead=(\d+) world=(\d+) playing=(\d) speed=([\d.]+) ")
NODE2 = re.compile(r"^\[tas_editor\] node 2 token=-?\d+ tick=(-?\d+) ")
PLAYING = re.compile(r"^\[tas_editor\] playing from tick (\d+) speed ([\d.]+)$")


def by_step(result):
	found = {}
	step = None
	for line in result.log_text.splitlines():
		line = line.strip()
		if line.startswith("[tas_test] transport_rules "):
			step = line.split("transport_rules ", 1)[1].strip()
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


def run(h, options):
	session_basic.install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test("transport_rules", TEST)
	h.write_config(session_basic.overrides("0"), "transport_rules")
	result = h.run_game()
	checks = []
	problem = h.run_problem(result)
	if problem:
		checks.append((False, "transport_rules run: %s" % problem))
	for line in result.lines("[tas_editor] "):
		if any(w in line for w in ("state=", "model playhead", "playing from", "play speed", "paused", "seeking", "simulate request", "node 2 ", "error")):
			h.note(line)
	steps = by_step(result)

	speed = steps.get("speed", [])
	state, model, played = first(STATE_LINE, speed), first(MODEL_LINE, speed), first(PLAYING, speed)
	ok = bool(state and model and played and state.group(1) == "edit" and model.group(3) == "0" and abs(float(model.group(4)) - 2.0) < 1e-3 and abs(float(played.group(2)) - 2.0) < 1e-3)
	checks.append((ok, "the speed chip sets the pace and starts nothing" + ("" if ok else ": state %s, %s, %s" % (state and state.group(1), model and model.group(0), played and played.group(0)))))

	node2 = first(NODE2, steps.get("loop", []))
	row = int(node2.group(1)) if node2 else None
	again = [m for m in (PLAYING.match(l) for l in steps.get("edit", [])) if m]
	ok = row is not None and any(int(m.group(1)) == row for m in again) and bool(first(PLAYING, steps.get("loop", [])))
	checks.append((ok, "loop playback goes on after an edit" + ("" if ok else ": row %s, play after the edit %s" % (row, [m.group(0) for m in again]))))

	state, model = first(STATE_LINE, steps.get("stopped", [])), first(MODEL_LINE, steps.get("stopped", []))
	ok = row is not None and bool(state and model and state.group(1) == "edit" and int(model.group(1)) == row and int(model.group(2)) == row)
	checks.append((ok, "Stop after play from selection returns to the selection's tick" + ("" if ok else ": row %s, %s" % (row, model and model.group(0)))))

	errors = result.lines("[tas_editor] error")
	checks.append((not errors, "transport_rules no error line" + ("" if not errors else ": " + "; ".join(errors))))
	return checks
