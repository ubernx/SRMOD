"""The front end's playhead is the user's tick while the world simulates elsewhere (fix round 2 of
Task 14 of plan 2, D2).

The session's Playhead() is the tick the world stands at, and every sample of a frozen run moves it;
the model (IEditorModel::Playhead) answers the user's playhead instead (CSession::UserPlayhead), and
the glue hands the shell the pose of that tick's sample while the real actor is elsewhere. The dump's
line "[tas_editor] model playhead=<the model's> world=<the world's> ... pose=<the sample tick the
shell's actor pose came from, -1 the real actor> pose_bits=<x> <y> <z> yaw_bits=<yaw> ..." shows it.

The project is session_basic's tas_test_base, early start mode 0, one game start:
1. the open: a dump while the first run is under way ("@wait editor firstrun");
2. Edit, "tas_editor_seek 300", Edit, "tas_editor_sample 300"; an edit near the start
   ("tas_editor_item_set 1 0 -crouch": the path changes from tick 5 on, the re-simulation makes its
   samples anew from there and runs to the horizon), three frames later (between "simulate request"
   and "predicted") a dump: the model's playhead is 300, the world stands elsewhere, and the shell's
   actor pose is sample 300 as it was before the edit (the run has not reached it yet);
3. Edit; the edit undone the same way ("tas_editor_item_set 1 0 -forward"), three frames later a
   Space key event (tas_editor_ui): play starts from tick 300 once the re-simulation has ended
   ("[tas_editor] playing from tick <n> speed <s>"); "tas_editor_pause", Edit;
4. "tas_editor_seek 300", Edit; the edit again, three frames later a step key event (kRIGHT); Edit,
   a dump: the playhead is 301.
4a. (Task 18 of plan 2, fix round 1, D-I1) "tas_editor_seek 300", Edit; the edit undone
   ("tas_editor_item_set 1 0 -forward", a re-simulation by checkpoint that notes the return to 300),
   three frames later a dump and "tas_editor_selftest model on" (interactive mode on before the
   horizon: the horizon keeps the return for the interaction); Edit, "tas_editor_selftest model off"
   (an interaction without a text: no re-check follows); five frames, Edit, a dump.
4b. (the same fix round, C-I2) "tas_editor_limit 150", "tas_editor_seek 80", Edit; the edit again
   ("-crouch": the run stops at the work range's end, tick 150, and returns to 80), Edit, a dump;
   "tas_editor_limit 400" (the work range grows: the simulation goes on from the end of the path), two
   frames later a dump during the growth's run (fix round 2), Edit, a dump; "tas_editor_limit off", Edit.
4c. (Task 18 of plan 2, fix round 2) "tas_editor_seek 300", Edit; the edit undone ("-forward", a
   re-simulation by checkpoint that notes the return to 300), three frames later a dump and
   "tas_editor_selftest model on"; Edit (the horizon keeps the return for the interaction),
   "tas_editor_seek 200", Edit, "tas_editor_selftest model off"; five frames, Edit, a dump.

5. (fix round 3) "tas_editor_checkpoints 0": every re-simulation goes by reload. "tas_editor_seek
   300", Edit, "tas_editor_sample 300"; the edit again ("tas_editor_item_set 1 0 -crouch"), three
   frames later (the reload under way) a dump; Edit (the reload's run has reached its horizon), a
   dump.

Checks: "the opening run shows the playhead at tick 0"; "during a re-simulation the playhead stays
and the ghost is that tick's sample"; "Space during a re-simulation plays from the user's tick"; "a
step during a re-simulation lands one tick beside the user's tick"; "a re-simulation by reload
keeps the playhead" (the dump during the reload: the model's playhead is 300 and the pose is sample
300 from before the edit; the dump after it: Edit, the model's playhead is still 300 and the pose
comes from sample 300, with the actor elsewhere); "an interaction that ends without a text lets the
playhead return" (4a: the dump during the run is in Simulating; after "model off" the dump is in Edit
with the model's playhead and the world at 300 and actor_at_playhead=1); "a growing work range keeps
the playhead" (4b: the model's playhead is 80 after the run to the work range's end and after the
run the growth starts, whose horizon lies beyond tick 150, and during that run, in Simulating, with
the world elsewhere); "a seek clears the return an interaction kept" (4c: the dump after "model off"
is in Edit with the model's playhead and the world at 200); no "[tas_editor] error" line.
"""
import importlib.util
import os
import re

_spec = importlib.util.spec_from_file_location("tas_scenario_session_basic_helpers_ep", os.path.join(os.path.dirname(os.path.abspath(__file__)), "session_basic.py"))
session_basic = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(session_basic)

NAME = "editor_playhead"
ORDER = 228

TEST = """@log editor_playhead begin
@timeout 240
@wait_menu
tas_editor_open tas_test_base
@wait editor firstrun
@wait_frames 3
@log editor_playhead opening
tas_editor_dump
@wait editor edit
tas_editor_ui at panel:outline
tas_editor_seek 300
@wait_frames 2
@wait editor edit
@log editor_playhead seeked
tas_editor_sample 300
tas_editor_item_set 1 0 -crouch
@wait_frames 3
@log editor_playhead window
tas_editor_dump
@wait editor edit
@log editor_playhead space
tas_editor_item_set 1 0 -forward
@wait_frames 3
tas_editor_dump
tas_editor_ui key kSPACE
tas_editor_ui keyup kSPACE
@wait editor playing
@wait_frames 5
tas_editor_pause
@wait_frames 2
@wait editor edit
@log editor_playhead step
tas_editor_seek 300
@wait_frames 2
@wait editor edit
tas_editor_item_set 1 0 -crouch
@wait_frames 3
tas_editor_dump
tas_editor_ui key kRIGHT
tas_editor_ui keyup kRIGHT
@wait_frames 2
@wait editor edit
@log editor_playhead stepped
tas_editor_dump
@log editor_playhead hold_seek
tas_editor_seek 300
@wait_frames 2
@wait editor edit
tas_editor_item_set 1 0 -forward
@wait_frames 3
@log editor_playhead hold_window
tas_editor_dump
tas_editor_selftest model on
@wait editor edit
@log editor_playhead hold_off
tas_editor_selftest model off
@wait_frames 5
@wait editor edit
@log editor_playhead hold_after
tas_editor_dump
@log editor_playhead extend_seek
tas_editor_limit 150
tas_editor_seek 80
@wait_frames 2
@wait editor edit
tas_editor_item_set 1 0 -crouch
@wait_frames 3
@wait editor edit
@log editor_playhead extend_limited
tas_editor_dump
tas_editor_limit 400
@wait_frames 2
@log editor_playhead extend_during
tas_editor_dump
@wait editor edit
@log editor_playhead extend_after
tas_editor_dump
tas_editor_limit off
@wait_frames 3
@wait editor edit
@log editor_playhead extend_end
tas_editor_seek 300
@wait_frames 2
@wait editor edit
tas_editor_item_set 1 0 -forward
@wait_frames 3
@log editor_playhead seek_hold_window
tas_editor_dump
tas_editor_selftest model on
@wait editor edit
tas_editor_seek 200
@wait_frames 2
@wait editor edit
tas_editor_selftest model off
@wait_frames 5
@wait editor edit
@log editor_playhead seek_hold_after
tas_editor_dump
tas_editor_checkpoints 0
tas_editor_seek 300
@wait_frames 2
@wait editor edit
@log editor_playhead reload_seeked
tas_editor_sample 300
tas_editor_item_set 1 0 -crouch
@wait_frames 3
@log editor_playhead reload_window
tas_editor_dump
@wait editor edit
@log editor_playhead reload_after
tas_editor_dump
tas_editor_close
@wait_menu
@log editor_playhead end
@flush
quit
"""

STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
MODEL_LINE = re.compile(r"^\[tas_editor\] model playhead=(\d+) world=(\d+) playing=(\d) speed=([\d.]+) actor_at_playhead=(\d) pose=(-?\d+) pose_bits=([0-9A-F]{8}) ([0-9A-F]{8}) ([0-9A-F]{8}) yaw_bits=([0-9A-F]{8}) body_hidden=(\d)$")
SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) pos=([0-9A-F]{8}) ([0-9A-F]{8}) ([0-9A-F]{8}) vel=\S+ \S+ \S+ yaw=([0-9A-F]{8}) ")
PLAYING_LINE = re.compile(r"^\[tas_editor\] playing from tick (\d+) speed ")


def by_step(result):
	found = {}
	step = None
	for line in result.log_text.splitlines():
		line = line.strip()
		if line.startswith("[tas_test] editor_playhead "):
			step = line.split("editor_playhead ", 1)[1].strip()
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
	h.install_test("editor_playhead", TEST)
	h.write_config(session_basic.overrides("0"), "editor_playhead")
	result = h.run_game()
	checks = []
	problem = h.run_problem(result)
	if problem:
		checks.append((False, "editor_playhead run: %s" % problem))
	for line in result.lines("[tas_editor] "):
		if any(w in line for w in ("state=", "model playhead", "sample 300", "checkpoints", "playing from", "seeking", "simulate request", "predicted ticks", "error", "limit", "return", "interactive", "actor_at_playhead")):
			h.note(line)
	steps = by_step(result)

	opening = steps.get("opening", [])
	state, model = first(STATE_LINE, opening), first(MODEL_LINE, opening)
	ok = bool(state and model and state.group(1) == "firstrun" and model.group(1) == "0")
	checks.append((ok, "the opening run shows the playhead at tick 0" + ("" if ok else ": state %s, model %s" % (state and state.group(1), model and model.group(0)))))

	window = steps.get("window", [])
	state, model, sample = first(STATE_LINE, window), first(MODEL_LINE, window), first(SAMPLE_LINE, steps.get("seeked", []))
	text = "during a re-simulation the playhead stays and the ghost is that tick's sample"
	problems = []
	if not (state and model and sample):
		problems.append("no dump or sample in the window")
	else:
		if state.group(1) != "simulating":
			problems.append("state %s, not simulating: the window was missed" % state.group(1))
		if model.group(1) != "300":
			problems.append("model playhead %s" % model.group(1))
		if model.group(2) == "300":
			problems.append("the world stands at 300 too")
		if model.group(6) != "300":
			problems.append("pose from %s" % model.group(6))
		if (model.group(7), model.group(8), model.group(9), model.group(10)) != (sample.group(2), sample.group(3), sample.group(4), sample.group(5)):
			problems.append("pose %s is not sample 300 %s" % (model.group(0), sample.group(0)))
	checks.append((not problems, text + ("" if not problems else ": " + "; ".join(problems))))

	space = steps.get("space", [])
	state = first(STATE_LINE, space)
	played = first(PLAYING_LINE, space)
	ok = bool(state and state.group(1) == "simulating" and played and played.group(1) == "300")
	checks.append((ok, "Space during a re-simulation plays from the user's tick" + ("" if ok else ": state %s, %s" % (state and state.group(1), played.group(0) if played else "no playing line"))))

	step = steps.get("step", [])
	state = first(STATE_LINE, step)
	stepped = first(MODEL_LINE, steps.get("stepped", []))
	ok = bool(state and state.group(1) == "simulating" and stepped and stepped.group(1) == "301" and stepped.group(2) == "301")
	checks.append((ok, "a step during a re-simulation lands one tick beside the user's tick" + ("" if ok else ": state %s, after %s" % (state and state.group(1), stepped.group(0) if stepped else None))))

	window = steps.get("reload_window", [])
	after = steps.get("reload_after", [])
	sample = first(SAMPLE_LINE, steps.get("reload_seeked", []))
	text = "a re-simulation by reload keeps the playhead"
	problems = []
	model, state = first(MODEL_LINE, window), first(STATE_LINE, window)
	if not (model and state and sample):
		problems.append("no dump or sample during the reload")
	else:
		if state.group(1) not in ("booting", "simulating"):
			problems.append("state %s during the reload: the window was missed" % state.group(1))
		if model.group(1) != "300" or model.group(6) != "300":
			problems.append("during: model playhead %s, pose from %s" % (model.group(1), model.group(6)))
		elif (model.group(7), model.group(8), model.group(9), model.group(10)) != (sample.group(2), sample.group(3), sample.group(4), sample.group(5)):
			problems.append("during: pose %s is not sample 300 %s" % (model.group(0), sample.group(0)))
	model, state = first(MODEL_LINE, after), first(STATE_LINE, after)
	if not (model and state):
		problems.append("no dump after the reload")
	elif state.group(1) != "edit" or model.group(1) != "300" or model.group(6) != "300" or model.group(5) != "0":
		problems.append("after: state %s, %s" % (state.group(1), model.group(0)))
	if not any(l.startswith("[tas_editor] checkpoints off") for l in window + after + steps.get("stepped", []) + steps.get("seek_hold_after", [])):
		problems.append("checkpoints were not switched off")
	checks.append((not problems, text + ("" if not problems else ": " + "; ".join(problems))))

	# Task 18 of plan 2, fix round 1 (D-I1): a horizon reached while an interaction is open keeps the
	# checkpoint layer's return for the interaction's re-check; an interaction that ends without a text
	# has none, and the session returns then.
	window, after = steps.get("hold_window", []), steps.get("hold_after", [])
	state, model = first(STATE_LINE, window), first(MODEL_LINE, after)
	state_after = first(STATE_LINE, after)
	text = "an interaction that ends without a text lets the playhead return"
	problems = []
	if not state or state.group(1) != "simulating":
		problems.append("state %s before the horizon: the window was missed" % (state and state.group(1)))
	if not (model and state_after):
		problems.append("no dump after the interaction")
	elif state_after.group(1) != "edit" or model.group(1) != "300" or model.group(2) != "300" or model.group(5) != "1":
		problems.append("after: state %s, %s" % (state_after.group(1), model.group(0)))
	checks.append((not problems, text + (" (playhead 300, world 300, actor at the playhead)" if not problems else ": " + "; ".join(problems))))

	# The same fix round (C-I2): the growth of a work range runs on from the end of the path and returns
	# to the user's tick at its horizon, as any re-simulation does.
	predicted = lambda lines: [(int(m.group(1)), int(m.group(2))) for m in (re.match(r"^\[tas_editor\] predicted ticks=(\d+) horizon_tick=(\d+)", l) for l in lines) if m]
	limited, grown, during = steps.get("extend_limited", []), steps.get("extend_after", []), steps.get("extend_during", [])
	first_run, growth = predicted(steps.get("extend_seek", [])), predicted(limited + during)
	m1, m2 = first(MODEL_LINE, limited), first(MODEL_LINE, grown)
	text = "a growing work range keeps the playhead"
	problems = []
	if not first_run or abs(first_run[-1][1] - 150) > 1:
		problems.append("the run to the work range's end: %s" % first_run)
	if not growth or growth[-1][1] <= 150:
		problems.append("the growth's run: %s" % growth)
	if not m1 or m1.group(1) != "80":
		problems.append("at the work range's end: %s" % (m1 and m1.group(0)))
	if not m2 or m2.group(1) != "80":
		problems.append("after the growth: %s" % (m2 and m2.group(0)))
	# Fix round 2: during the growth's run the model's playhead is the user's tick while the world moves.
	state, m3 = first(STATE_LINE, during), first(MODEL_LINE, during)
	if not state or state.group(1) != "simulating":
		problems.append("state %s during the growth: the window was missed" % (state and state.group(1)))
	elif not m3 or m3.group(1) != "80" or m3.group(2) == "80":
		problems.append("during the growth: %s" % (m3 and m3.group(0)))
	checks.append((not problems, text + (" (playhead 80; during the growth 80 with the world at %s; horizons %d, then %d)" % (m3.group(2), first_run[-1][1], growth[-1][1]) if not problems else ": " + "; ".join(problems))))

	# Fix round 2: a seek applied while the checkpoint layer holds a return for an interaction clears it:
	# after the interaction ends the playhead stays at the seek's tick.
	window, after = steps.get("seek_hold_window", []), steps.get("seek_hold_after", [])
	state, model, state_after = first(STATE_LINE, window), first(MODEL_LINE, after), first(STATE_LINE, after)
	text = "a seek clears the return an interaction kept"
	problems = []
	if not state or state.group(1) != "simulating":
		problems.append("state %s before the horizon: the window was missed" % (state and state.group(1)))
	if not (model and state_after):
		problems.append("no dump after the interaction")
	elif state_after.group(1) != "edit" or model.group(1) != "200" or model.group(2) != "200":
		problems.append("after: state %s, %s" % (state_after.group(1), model.group(0)))
	checks.append((not problems, text + (" (playhead 200, world 200)" if not problems else ": " + "; ".join(problems))))

	errors = result.lines("[tas_editor] error")
	checks.append((not errors, "editor_playhead no error line" + ("" if not errors else ": " + "; ".join(errors))))
	return checks
