"""A live run is stopped by play or pause, shows itself, and keeps no transport input for later (fix
round 2 of Task 14 of plan 2, D3).

The project is session_basic's tas_test_base, early start mode 0, one game start: Edit,
"tas_editor_seek 100", Edit, "tas_editor_live realtime"; in the live run (0.4 s of it) a dump (the
model's line says whether the shell hides the actor's body) and "tas_editor_ui rect
text:top_bar:LIVE_RUN" (the prediction's chip); then, typed during the run, "tas_editor_seek 300"
and a second "tas_editor_live realtime", and a Space key event (tas_editor_ui). Edit, sixty frames,
a dump and the chip's rectangle again.

Checks: "Space ends a live run" (one "live ended" line, and it reads "stopped by request"); "back
in Edit at the tick before the run, not playing" (state edit, the model's and the world's playhead
100); "nothing asked during the run is carried out after it" (the seek and the second live run
typed during it were dropped, and after "live ended" there is no "playing from", "seeking to" or
second "live realtime" line); "during the run the body is shown and the chip says LIVE RUN, after
it the chip is gone"; (Task 18 of plan 2, play test P29) a second live run, Esc, the menu's "Stop the
live run" clicked: "Esc during a live run shows its stop in the menu, and it stops the run" (the item
was there, one more "live ended: stopped by request", the playhead 100, not playing, the menu
closed); no "[tas_editor] error" line.
"""
import importlib.util
import os
import re

_spec = importlib.util.spec_from_file_location("tas_scenario_session_basic_helpers_ls", os.path.join(os.path.dirname(os.path.abspath(__file__)), "session_basic.py"))
session_basic = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(session_basic)

NAME = "live_stop"
ORDER = 229

TEST = """@log live_stop begin
@timeout 200
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_ui at panel:outline
tas_editor_seek 100
@wait_frames 2
@wait editor edit
tas_editor_live realtime
@wait editor live
@wait_ms 400
@log live_stop during
tas_editor_dump
tas_editor_ui rect text:top_bar:LIVE_RUN
tas_editor_seek 300
tas_editor_live realtime
tas_editor_ui key kSPACE
tas_editor_ui keyup kSPACE
@wait_frames 3
@wait editor edit
@log live_stop back
@wait_frames 60
tas_editor_dump
tas_editor_ui rect text:top_bar:LIVE_RUN
@log live_stop after
tas_editor_live realtime
@wait editor live
@wait_ms 400
@log live_stop menu
tas_editor_ui key kESCAPE
tas_editor_ui keyup kESCAPE
@wait_frames 3
tas_editor_ui rect text:screen:Stop_the_live_run
tas_editor_ui click text:screen:Stop_the_live_run
@wait_frames 5
@wait editor edit
@log live_stop menu_back
@wait_frames 10
tas_editor_dump
tas_editor_ui rect text:screen:Resume
@log live_stop menu_end
tas_editor_close
@wait_menu
@log live_stop end
@flush
quit
"""

STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
MODEL_LINE = re.compile(r"^\[tas_editor\] model playhead=(\d+) world=(\d+) playing=(\d) .* body_hidden=(\d)$")


def by_step(result):
	found = {}
	step = None
	for line in result.log_text.splitlines():
		line = line.strip()
		if line.startswith("[tas_test] live_stop "):
			step = line.split("live_stop ", 1)[1].strip()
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
	h.install_test("live_stop", TEST)
	h.write_config(session_basic.overrides("0"), "live_stop")
	result = h.run_game()
	checks = []
	problem = h.run_problem(result)
	if problem:
		checks.append((False, "live_stop run: %s" % problem))
	lines = [l.strip() for l in result.log_text.splitlines()]
	for line in result.lines("[tas_editor] "):
		if any(w in line for w in ("live", "model playhead", "state=", "playing from", "seeking", "dropped", "rect text:top_bar", "error")):
			h.note(line)
	steps = by_step(result)

	# The first live run's lines: up to the second run (the menu's stop, Task 18 of plan 2), which is
	# asked for after the step "after".
	menu_at = next((i for i, l in enumerate(lines) if l == "[tas_test] live_stop after"), len(lines))
	first_run = lines[:menu_at]
	ended = [l for l in first_run if l.startswith("[tas_editor] live ended:")]
	ok = len(ended) == 1 and ended[0].startswith("[tas_editor] live ended: stopped by request")
	checks.append((ok, "Space ends a live run" + ("" if ok else ": %s" % (ended or "no live ended line"))))

	back = steps.get("back", [])
	state, model = first(STATE_LINE, back), first(MODEL_LINE, back)
	ok = bool(state and model and state.group(1) == "edit" and model.group(1) == "100" and model.group(2) == "100" and model.group(3) == "0")
	checks.append((ok, "back in Edit at the tick before the run, not playing" + ("" if ok else ": state %s, %s" % (state and state.group(1), model and model.group(0)))))

	at = next((i for i, l in enumerate(first_run) if l.startswith("[tas_editor] live ended:")), len(first_run))
	later = [l for l in first_run[at:] if l.startswith("[tas_editor] playing from") or l.startswith("[tas_editor] seeking to") or l.startswith("[tas_editor] live realtime")]
	during = steps.get("during", [])
	dropped = [l for l in during if l in ("[tas_editor] seek dropped: a live run is under way", "[tas_editor] live dropped: a live run is under way")]
	ok = not later and len(dropped) == 2
	checks.append((ok, "nothing asked during the run is carried out after it" + ("" if ok else ": dropped %s, after the run %s" % (dropped, later))))

	model = first(MODEL_LINE, during)
	chip = [l for l in during if l.startswith("[tas_editor] rect text:top_bar:LIVE_RUN ") and " none (" not in l]
	after = [l for l in steps.get("back", []) if l.startswith("[tas_editor] rect text:top_bar:LIVE_RUN ")]
	ok = bool(model and model.group(4) == "0" and chip and after and " none (" in after[0])
	checks.append((ok, "during the run the body is shown and the chip says LIVE RUN, after it the chip is gone" + ("" if ok else ": %s, chip %s, after %s" % (model and model.group(0), chip, after))))

	# Task 18 of plan 2 (play test P29): Esc during a live run shows the menu with "Stop the live run",
	# which stops it: back in Edit at the tick before the run, the menu closed.
	menu = steps.get("menu", [])
	shown = [l for l in menu if l.startswith("[tas_editor] rect text:screen:Stop_the_live_run ") and " none (" not in l]
	ended2 = [l for l in menu if l.startswith("[tas_editor] live ended:")]
	menu_back = steps.get("menu_back", [])
	model = first(MODEL_LINE, menu_back)
	resume = [l for l in menu_back if l.startswith("[tas_editor] rect text:screen:Resume ")]
	ok = bool(shown) and len(ended2) == 1 and ended2[0].startswith("[tas_editor] live ended: stopped by request") and bool(model) and model.group(1) == "100" and model.group(3) == "0" and bool(resume) and " none (" in resume[0]
	checks.append((ok, "Esc during a live run shows its stop in the menu, and it stops the run" + ("" if ok else ": item %s, ended %s, %s, %s" % (shown, ended2, model and model.group(0), resume))))

	errors = result.lines("[tas_editor] error")
	checks.append((not errors, "live_stop no error line" + ("" if not errors else ": " + "; ".join(errors))))
	return checks
