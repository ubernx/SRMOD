"""After a seek the actor really stands in the state of that tick; play runs to the end of the path
(Task 9 of plan 1, spec 11.5, amendments F4, F12; fix round 1, ruling 1).

The world "stands at tick T" when ticks 0 to T-1 have run and tick T is the next to run: position,
velocity, health and power of the actor then equal sample T of the path. Tick 0 is the takeover
point with no tick run.

The project is tools/tas_tests/scripts/tas_test_base.ltx (see session_basic, 723 samples). One game
start per autostart mode (fix round 1 of Task 10: both modes): open, Edit; seek 0 (by reload), dump, sample 0, @actor; seek 0 again (nothing happens: no
loading line between the two markers around it), dump; step 1, sample 1, @actor; seek 50, sample
50, @actor; seek 100, sample 100, @actor; step 10, sample 110, @actor; step -60, sample 50, @actor;
step -1000 (clamped to 0), dump; play 0, @wait editor edit, dump, sample 722 (the last), @actor;
then with checkpoints off (every seek back is a reload and a run towards the tick): seek 600 and, two
frames later (during the boot), reset, Edit, dump; seek 300 and, two frames later, step 1, Edit, dump.

Checks: the pos, vel, health and power words of each @actor line equal those of the sample of its
tick; the playhead is 0 after seek 0, after the second seek 0 and after step -1000; the second seek
0 starts no reload; after the play the playhead is the last tick of the path; the reset during the
seek run to 600 leaves the playhead on 600 (C-M6 of the whole-branch review: it reloaded to the tick
the run had reached); the step during the seek run to 300 ends on 301 (C-M7: it counted from the
playhead before the seek); no "re-run differs" line and rerun_differs=-1 in every dump.
"""
import os
import re

NAME = "session_seek"
ORDER = 84

LAST = 722

TEST = """@log session_seek begin
@timeout 300
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_seek 0
@wait editor edit
tas_editor_dump
tas_editor_sample 0
@actor
@log seek0 again begin
tas_editor_seek 0
@wait_frames 30
@wait editor edit
@log seek0 again end
tas_editor_dump
tas_editor_step 1
@wait editor edit
tas_editor_sample 1
@actor
tas_editor_seek 50
@wait editor edit
tas_editor_sample 50
@actor
tas_editor_seek 100
@wait editor edit
tas_editor_sample 100
@actor
tas_editor_step 10
@wait editor edit
tas_editor_sample 110
@actor
tas_editor_step -60
@wait editor edit
tas_editor_sample 50
@actor
tas_editor_step -1000
@wait editor edit
tas_editor_dump
tas_editor_play 0
@wait editor edit
tas_editor_dump
tas_editor_sample %d
@actor
tas_editor_checkpoints 0
tas_editor_seek 600
@wait_frames 2
tas_editor_reset
@wait editor edit
tas_editor_dump
tas_editor_seek 300
@wait_frames 2
tas_editor_step 1
@wait editor edit
tas_editor_dump
tas_editor_checkpoints 1
tas_editor_close
@wait_menu
@log session_seek end
@flush
quit
""" % LAST

SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) pos=(\S+ \S+ \S+) vel=(\S+ \S+ \S+) yaw=\S+ pitch=\S+ health=(\S+) power=(\S+) ")
ACTOR_LINE = re.compile(r"^\[tas_test\] actor tick=\d+ pos=(\S+ \S+ \S+) health=(\S+) power=(\S+) gtime=\S+ steps=\d+ vel=(\S+ \S+ \S+)$")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) ")
PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=(\d+) ")
LOADING = "Loading saved game"
FIELDS = ("pos", "vel", "health", "power")


def install_appdata_script(h, relative, source):
	target = os.path.join(h.APPDATA, "tas_scripts", relative)
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, h.read_text(source))


def reloads_between(result, begin, end):
	"""(markers seen, loading lines between the two markers)."""
	inside = False
	loads = 0
	marks = 0
	for line in result.log_lines:
		if line.startswith(begin):
			inside = True
			marks += 1
		elif line.startswith(end):
			inside = False
			marks += 1
		elif inside and line.startswith(LOADING):
			loads += 1
	return marks, loads


def run(h, options):
	install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.install_saves({"tas_test_base": "cnpptower"})
	checks = []
	for early in h.early_modes(options, "both"):
		checks += run_mode(h, early)
	return checks


def run_mode(h, early):
	"""One game start in the autostart mode `early`."""
	prefix = "early=%s " % early
	test = "session_seek_early%s" % early
	h.install_test(test, TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": early,
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, test)
	result = h.run_game(300)
	for line in result.lines("[tas_editor]"):
		h.note("early=%s: %s" % (early, line))
	problem = h.run_problem(result)
	samples = []
	actors = []
	for line in result.log_lines:
		m = SAMPLE_LINE.match(line)
		if m:
			samples.append((int(m.group(1)), {"pos": m.group(2), "vel": m.group(3), "health": m.group(4), "power": m.group(5)}))
		m = ACTOR_LINE.match(line)
		if m:
			actors.append({"pos": m.group(1), "health": m.group(2), "power": m.group(3), "vel": m.group(4)})
	paths = [int(m.group(1)) for m in (PATH_LINE.match(line) for line in result.lines("[tas_editor] path ")) if m]
	heads = [int(m.group(1)) for m in (PLAYHEAD_LINE.match(line) for line in result.lines("[tas_editor] playhead=")) if m]
	checks = []
	for i, tick in enumerate((0, 1, 50, 100, 110, 50, LAST)):
		text = prefix + "actor stands at tick %d" % tick
		if problem:
			checks.append((False, "%s: %s" % (text, problem)))
		elif i >= len(samples) or i >= len(actors) or samples[i][0] != tick:
			checks.append((False, "%s: samples %s, actor lines %s" % (text, samples, actors)))
		else:
			wrong = ["%s sample %s actor %s" % (f, samples[i][1][f], actors[i][f]) for f in FIELDS if samples[i][1][f] != actors[i][f]]
			checks.append((not wrong, "%s (pos=%s)" % (text, actors[i]["pos"]) if not wrong else "%s: %s" % (text, "; ".join(wrong))))
	# Dumps: after seek 0, after the second seek 0, after step -1000, after the play.
	text = prefix + "playhead 0 after seek 0, after a second seek 0 and after step -1000"
	ok = not problem and len(heads) >= 4 and heads[0] == 0 and heads[1] == 0 and heads[2] == 0
	checks.append((ok, text if ok else "%s: %s" % (text, problem or "playheads %s" % heads)))
	text = prefix + "a second seek 0 starts no reload"
	marks, loads = reloads_between(result, "[tas_test] seek0 again begin", "[tas_test] seek0 again end")
	ok = not problem and marks == 2 and loads == 0
	checks.append((ok, text if ok else "%s: %s" % (text, problem or "markers %d, loading lines %d" % (marks, loads))))
	text = prefix + "play reaches the end"
	if problem or len(paths) < 4 or len(heads) < 4:
		checks.append((False, "%s: %s" % (text, problem or "no dump")))
	else:
		ok = heads[3] == paths[3] - 1 == LAST
		checks.append((ok, "%s (playhead=%d)" % (text, heads[3]) if ok else "%s: playhead=%d ticks=%d" % (text, heads[3], paths[3])))
	# A seek run by reload (checkpoints off): a reset that arrives during it reloads to the seek's tick,
	# not to the tick the run had reached (C-M6), and a step during it counts from the seek's tick (C-M7).
	text = prefix + "a reset during a seek run by reload keeps the seek's tick"
	ok = not problem and len(heads) >= 5 and heads[4] == 600
	checks.append((ok, "%s (playhead=%d)" % (text, heads[4]) if ok else "%s: %s" % (text, problem or "playheads %s" % heads)))
	text = prefix + "a step during a seek run by reload counts from the seek's tick"
	ok = not problem and len(heads) >= 6 and heads[5] == 301
	checks.append((ok, "%s (playhead=%d)" % (text, heads[5]) if ok else "%s: %s" % (text, problem or "playheads %s" % heads)))
	# The actor is compared with the session's own samples: a re-run that differed from the recorded
	# path would replace it and still agree, so no re-run may differ.
	text = prefix + "every re-run reproduces the path"
	differs = result.lines("[tas_editor] warning: re-run differs")
	flags = [line.rsplit(" ", 1)[-1] for line in result.lines("[tas_editor] playhead=")]
	ok = not problem and not differs and len(flags) >= 4 and all(flag == "rerun_differs=-1" for flag in flags)
	checks.append((ok, text if ok else "%s: %s" % (text, problem or "differs %s, dump flags %s" % (differs, flags))))
	return checks
