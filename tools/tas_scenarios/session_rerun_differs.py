"""A re-run that differs from the recorded path replaces it, and ends in a bound (fix round 1 of
Task 9, ruling 2).

The project is tools/tas_tests/scripts/tas_test_base.ltx (see session_basic). The dev host's
disturbance ("tas_editor_dev perturb <tick> [every]") turns the actor's camera yaw after the sample
of that tick in the next run, frozen re-runs included; with "every" in every run, by a different
amount each time, so that no two runs agree. One game start:
- open, Edit; seek 722 (the session opens on tick 0 since Task 12); perturb 30; reset (to the last tick): the re-run differs at tick 31, the samples are
  replaced from there, the run goes to its horizon; dump (rerun_differs=31, Edit).
- seek 100 and reset (since Task 12 a seek restores a checkpoint after tick 31; the reset reloads): the reload's run differs from the replaced samples at 31 again, goes to the horizon and
  returns to 100 once; that return run agrees: dump (Edit, playhead 100, PREDICTED).
- perturb 30 every; reset (to 100): the first run differs at 31, goes to the horizon, returns to
  100 once and differs again at 31: the session stops in Edit at tick 30 with status STALE and the
  reason "the simulation was not reproducible at tick 31"; exactly two loads follow the reset (no
  reload loop), and none in the sixty frames after it; dump.
- the first-person view (key 3): the stop stays final, the view's lazy return finds the world at the
  playhead and seeks nowhere (no load, no "first person: the world goes" line); then, checkpoints off
  for the rest of the session, seek 100 in the first-person view, a reload like the reset's (a restore
  from a checkpoint before tick 31 would meet the disturbance there as a checkpoint mismatch): again
  exactly two loads, Edit at tick 30 with STALE, and nothing in the sixty frames after it (C-M12 of the whole-branch review: a cursor one tick too far made the view seek after
  the stop, a reload or a restore that could end in the next stop).
Since fix round 2 of Task 12 the last check reads the checkpoint line of every dump: no mismatch is
counted (the session's world descends from the opening's restore of checkpoint 0).
"""
import os
import re

NAME = "session_rerun_differs"
ORDER = 89

TEST = """@log session_rerun_differs begin
@timeout 420
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_seek 722
@wait editor edit
tas_editor_dev perturb 30
tas_editor_reset
@wait editor edit
tas_editor_dump
tas_editor_seek 100
@wait editor edit
tas_editor_reset
@wait editor edit
tas_editor_dump
tas_editor_dev perturb 30 every
@log session_rerun_differs every
tas_editor_reset
@wait editor edit
@wait_frames 60
@wait editor edit
@log session_rerun_differs every end
tas_editor_dump
tas_editor_ui key k3
tas_editor_ui keyup k3
@wait_frames 30
@wait editor edit
@wait_frames 30
@wait editor edit
tas_editor_checkpoints 0
@log session_rerun_differs first person
tas_editor_seek 100
@wait editor edit
@wait_frames 60
@wait editor edit
@log session_rerun_differs first person end
tas_editor_dump
tas_editor_checkpoints 1
tas_editor_close
@wait_menu
@log session_rerun_differs end
@flush
quit
"""

STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=")
PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=(\d+) simulated_to=\d+ notices=\S+ first_notice_tick=-?\d+ rerun_differs=(-?\d+)$")
LOADING = "Loading saved game"
COUNT_LINE = re.compile(r"^\[tas_editor\] checkpoints count=\d+ bytes=\d+ mismatches=(\d+) enabled=(\d)$")


def install_appdata_script(h, relative, source):
	target = os.path.join(h.APPDATA, "tas_scripts", relative)
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, h.read_text(source))


def dumps(result):
	out = []
	current = None
	for line in result.log_lines:
		m = STATE_LINE.match(line)
		if m:
			current = {"state": m.group(1)}
			out.append(current)
			continue
		if current is None:
			continue
		m = PATH_LINE.match(line)
		if m:
			current["status"], current["reason"] = m.group(3), m.group(6)
		m = PLAYHEAD_LINE.match(line)
		if m:
			current["playhead"], current["rerun_differs"] = int(m.group(1)), int(m.group(2))
	return out


def run(h, options):
	install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test("session_rerun_differs", TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, "session_rerun_differs")
	result = h.run_game(420)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	found = dumps(result)
	checks = []

	text = "a reset that differs reports it"
	differs = result.lines("[tas_editor] warning: re-run differs at tick 31 ")
	if problem or len(found) < 1:
		checks.append((False, "%s: %s" % (text, problem or "no dump")))
	else:
		d = found[0]
		ok = bool(differs) and d.get("rerun_differs") == 31 and d.get("state") == "edit"
		checks.append((ok, "%s (%s; %s)" % (text, differs[0] if differs else "-", d) if ok else "%s: %s; %s" % (text, differs, d)))

	text = "a difference returns to the target once"
	if problem or len(found) < 2:
		checks.append((False, "%s: %s" % (text, problem or "%d dumps" % len(found))))
	else:
		d = found[1]
		ok = d.get("state") == "edit" and d.get("playhead") == 100 and d.get("status") == "PREDICTED"
		checks.append((ok, "%s (%s)" % (text, d) if ok else "%s: %s" % (text, d)))

	text = "a second difference ends in STALE without a reload loop"
	log = result.log_lines
	begin = [i for i, l in enumerate(log) if l.startswith("[tas_test] session_rerun_differs every")]
	end = [i for i, l in enumerate(log) if l.startswith("[tas_test] session_rerun_differs every end")]
	loads = len([l for l in log[begin[0]:end[0]] if l.startswith(LOADING)]) if begin and end else -1
	if problem or len(found) < 3:
		checks.append((False, "%s: %s" % (text, problem or "%d dumps" % len(found))))
	else:
		d = found[2]
		ok = d.get("state") == "edit" and d.get("status") == "STALE" and d.get("playhead") == 30 \
			and d.get("reason") == "the simulation was not reproducible at tick 31" and loads == 2 and result.driver_finished()
		checks.append((ok, "%s (%s; loads %d)" % (text, d, loads) if ok else "%s: %s; loads %d" % (text, d, loads)))

	text = "the first-person view seeks nowhere after a second difference"
	view = [i for i, l in enumerate(log) if l.strip() == "[tas_test] session_rerun_differs first person"]
	view_end = [i for i, l in enumerate(log) if l.startswith("[tas_test] session_rerun_differs first person end")]
	seek_line = "[tas_editor] first person: the world goes"
	quiet = log[end[0]:view[0]] if end and view else None
	again = log[view[0]:view_end[0]] if view and view_end else None
	if problem or quiet is None or again is None or len(found) < 4:
		checks.append((False, "%s: %s" % (text, problem or "markers %s %s, %d dumps" % (bool(quiet), bool(again), len(found)))))
	else:
		d = found[3]
		quiet_loads = len([l for l in quiet if l.startswith(LOADING)])
		quiet_seeks = [l for l in quiet if l.startswith(seek_line)]
		again_loads = len([l for l in again if l.startswith(LOADING)])
		again_seeks = [l for l in again if l.startswith(seek_line)]
		ok = quiet_loads == 0 and not quiet_seeks and again_loads == 2 and not again_seeks and d.get("state") == "edit" 			and d.get("status") == "STALE" and d.get("playhead") == 30 and d.get("reason") == "the simulation was not reproducible at tick 31"
		detail = "after the key: loads %d, seeks %s; seek 100 by reload in first person: loads %d, seeks %s; %s" % (quiet_loads, quiet_seeks[:1], again_loads, again_seeks[:1], d)
		checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail)))

	# The session opens in a world restored from checkpoint 0 (early start mode 0): a re-run difference
	# of a reload is the path's own, and none of them is counted against the checkpoints (fix round 2
	# of Task 12, ruling R4).
	text = "no re-run difference is counted as a checkpoint mismatch"
	counts = [m.groups() for m in (COUNT_LINE.match(l) for l in log) if m]
	mismatch = [l for l in log if l.startswith("[tas_editor] checkpoint mismatch")]
	ok = not problem and len(counts) >= 4 and all(c[0] == "0" for c in counts) and not mismatch
	checks.append((ok, "%s (%d checkpoint lines, mismatches=0)" % (text, len(counts)) if ok else "%s: %s; counts %s; %s" % (text, problem, counts, mismatch[:1])))
	return checks
