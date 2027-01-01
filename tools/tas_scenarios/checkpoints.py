"""Checkpoints in the session: seek and re-simulation by checkpoint, a session that opens on tick 0,
replay from tick 0, and interactive edits that end in the checked path (Task 12 of plan 1, spec 7.5,
amendments K6, K7, K12, K14).

The project is tools/tas_tests/scripts/tas_test_base.ltx (see session_basic; the moves project of state_roundtrip does not finish outside the editor).
Per early mode, outside replays (no editor; the variant is the only default script of the save
tas_test_base in the private script root; a full load replays it with a trace) of three variants:
tas_test_base_wait.ltx (one wait late in the script changed), tas_test_base_first.ltx (the first
node changed) and tas_test_base_yaw.ltx with its mark replaced by 30 (the last of the interactive
texts). Then one editor start: open, Edit, dump, sample 0, @actor [opens on tick 0: the actor equals
sample 0 in early start mode 0; in mode 1 the dump says playhead=0 and actor_at_playhead=0, because a
return there only a reload reaches is lazy since fix round 3]; seek 200 (a run
forward from tick 0 that records checkpoints), seek 40 between two markers, sample 40, @actor [seek by
checkpoint: the actor equals sample 40, a "checkpoint restored ... for seek 40" line and no loading
title between the markers]; load_text of the wait variant between two markers, export [re-simulated
from a checkpoint: a "checkpoint restored ... for text" line, no loading title between the markers,
and the exported trace equals the outside replay of the variant]; load_text of the first-node
variant, export [edit of the first node == outside replay]; hash, seek 0, play 0, Edit, hash [replay
from tick 0: the two hashes are equal]; seek 0, reset (a reload to tick 0), seek 100, then between two
markers seek 0 and seek 20 [a reset to tick 0 keeps checkpoint 0: no mismatch and no re-run
difference; in early mode 0 the seek to 0 restores checkpoint 0 without a loading title]; play 0 to
the end (the interactive part starts where it started before, at the end of the path: in early mode 1
the reload to tick 20 leaves no checkpoint, the first capture there lies after the precache); load_text of the yaw text with 10 (so that the interactive
edits change only the yaw), "tas_editor_selftest interactive tas_test_base_yaw.ltx",
Edit, export [interactive edits end in the checked path: the trace equals the outside replay of
the last text and the log has at least one "preview window" line].

In early start mode 1 the seek by checkpoint goes to 60 instead of 40 (fix round 2 of Task 12, M9: a
checkpoint other than the start capture is used only when a stored state lies between it and the
target; in that mode the checkpoints are at 28 and 41).

The seek 200 before the seek 40 is a deviation from the brief: after the opening the actor stands at
tick 0, and a seek forward from where the actor stands is a run forward, not a restore.
"""
import os
import re

NAME = "checkpoints"
ORDER = 95

VARIANTS = ("wait", "first", "yaw")
YAW_LAST = "30"

OUTSIDE_TEST = """@log checkpoints outside %(variant)s begin
@timeout 300
@wait_menu
tas_trace %(trace)s
start server(tas_test_base/single/alife/load) client(localhost)
@wait_script
@wait_frames 5
@log checkpoints outside %(variant)s end
@flush
quit
"""

EDITOR_TEST = """@log checkpoints begin
@timeout 900
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_dump
tas_editor_sample 0
@actor
tas_editor_seek 200
@wait editor edit
@log seek40 begin
tas_editor_seek %(seek)s
@wait editor edit
@log seek40 end
tas_editor_sample %(seek)s
@actor
@log text wait begin
tas_editor_load_text tas_test_base_wait.ltx
@wait editor edit
@log text wait end
tas_editor_dump
tas_editor_export_trace %(trace_wait)s
tas_editor_load_text tas_test_base_first.ltx
@wait editor edit
tas_editor_dump
tas_editor_export_trace %(trace_first)s
tas_editor_hash
tas_editor_seek 0
@wait editor edit
tas_editor_play 0
@wait editor edit
tas_editor_hash
tas_editor_seek 0
@wait editor edit
tas_editor_reset
@wait editor edit
tas_editor_seek 100
@wait editor edit
@log reset0 begin
tas_editor_seek 0
@wait editor edit
tas_editor_seek 20
@wait editor edit
@log reset0 end
tas_editor_play 0
@wait editor edit
tas_editor_load_text tas_test_base_yaw10.ltx
@wait editor edit
tas_editor_selftest interactive tas_test_base_yaw.ltx
@wait editor edit
tas_editor_dump
tas_editor_export_trace %(trace_yaw)s
tas_editor_close
@wait_menu
@log checkpoints end
@flush
quit
"""

SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) pos=(\S+ \S+ \S+) vel=(\S+ \S+ \S+) yaw=\S+ pitch=\S+ health=(\S+) power=(\S+) ")
ACTOR_LINE = re.compile(r"^\[tas_test\] actor tick=\d+ pos=(\S+ \S+ \S+) health=(\S+) power=(\S+) gtime=\S+ steps=\d+ vel=(\S+ \S+ \S+)$")
PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=(\d+) ")
ACTOR_AT_PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] actor_at_playhead=(\d)$")
HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=(\S+)$")
LOADING = "Loading saved game"
FIELDS = ("pos", "vel", "health", "power")


def script_target(h, relative):
	return os.path.join(h.APPDATA, "tas_scripts", relative)


def install_text(h, target, text):
	h.install_appdata_file(target, text)


def variant_text(h, variant):
	text = h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base_%s.ltx" % variant))
	return text.replace("@YAW@", YAW_LAST)


def wrong_fields(sample, actor):
	"""The fields in which an @actor line differs from a sample line."""
	s = {"pos": sample.group(2), "vel": sample.group(3), "health": sample.group(4), "power": sample.group(5)}
	a = {"pos": actor.group(1), "health": actor.group(2), "power": actor.group(3), "vel": actor.group(4)}
	return ["%s sample %s actor %s" % (f, s[f], a[f]) for f in FIELDS if s[f] != a[f]]


def between(lines, begin, end):
	"""The lines between the first line starting with begin and the next starting with end, or None."""
	inside = None
	for line in lines:
		if inside is None and line.startswith(begin):
			inside = []
		elif inside is not None and line.startswith(end):
			return inside
		elif inside is not None:
			inside.append(line)
	return None


def seek_tick(early):
	"""The seek by checkpoint: a stored state must lie between the restored tick and the target (fix round 2,
	M9). In the early start mode the first checkpoint lies at 28 and the next at 41, so 40 goes by reload there."""
	return "40" if early == "0" else "60"


def config(early):
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": early,
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}


def run(h, options):
	h.install_saves({"tas_test_base": "cnpptower"})
	# The replayer's default script outside the editor is main.ltx of the game's configuration when
	# there is one: it would autostart instead of the test script. cleanup() puts it back.
	h.move_config_file_aside("main.ltx")
	checks = []
	for early in h.early_modes(options, "both"):
		checks += run_mode(h, early)
	return checks


def run_mode(h, early):
	prefix = "early=%s " % early
	outside = {}
	problems = {}
	# Outside replays: each variant alone in the private script root.
	h.remove_file(script_target(h, "tas_test_base.ltx"))
	for variant in VARIANTS:
		name = "tas_test_base_%s.ltx" % variant
		for other in VARIANTS:
			h.remove_file(script_target(h, "tas_test_base_%s.ltx" % other))
		install_text(h, script_target(h, name), variant_text(h, variant))
		trace = "cpo_%s_e%s" % (variant, early)
		test = "checkpoints_outside_%s_early%s" % (variant, early)
		h.install_test(test, OUTSIDE_TEST % {"variant": variant, "trace": trace})
		h.write_config(config(early), test)
		h.keep_trace(trace, "stale")
		result = h.run_game(300)
		outside[variant] = h.keep_trace(trace, test)
		problem = h.run_problem(result)
		if not problem and not result.lines("[tas_replayer] script finished"):
			problem = "the script did not finish"
		problems[variant] = problem
		h.remove_file(script_target(h, name))

	# The editor.
	install_text(h, script_target(h, "tas_test_base.ltx"), h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	for variant in VARIANTS:
		source = os.path.join(h.TESTS_DIR, "scripts", "tas_test_base_%s.ltx" % variant)
		install_text(h, os.path.join(h.appdata_tests_dir(), "tas_test_base_%s.ltx" % variant), h.read_text(source))
	# The text the interactive edits start from: the yaw text with 10, so that they change only the yaw.
	install_text(h, os.path.join(h.appdata_tests_dir(), "tas_test_base_yaw10.ltx"),
		h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base_yaw.ltx")).replace("@YAW@", "10"))
	traces = dict((variant, "cpe_%s_e%s" % (variant, early)) for variant in VARIANTS)
	test = "checkpoints_editor_early%s" % early
	h.install_test(test, EDITOR_TEST % {"trace_wait": traces["wait"], "trace_first": traces["first"], "trace_yaw": traces["yaw"], "seek": seek_tick(early)})
	h.write_config(config(early), test)
	for variant in VARIANTS:
		h.keep_trace(traces[variant], "stale")
	result = h.run_game(900)
	editor = dict((variant, h.keep_trace(traces[variant], test)) for variant in VARIANTS)
	for line in result.lines("[tas_editor]"):
		h.note("%s%s" % (prefix, line))
	problem = h.run_problem(result)
	log = result.log_lines
	checks = []

	samples = [m for m in (SAMPLE_LINE.match(line) for line in log) if m]
	actors = [m for m in (ACTOR_LINE.match(line) for line in log) if m]

	# Where the actor stands after the opening, not the dump's playhead: the first @actor against sample 0.
	# In the early start mode tick 0 is reload-only, and since fix round 3 (P3) that return is lazy: the
	# playhead is 0 and the session says that the actor is not at the playhead.
	text = prefix + "opens on tick 0"
	playheads = [m.group(1) for m in (PLAYHEAD_LINE.match(line) for line in log) if m]
	at_playhead = [m.group(1) for m in (ACTOR_AT_PLAYHEAD_LINE.match(line) for line in log) if m]
	if problem:
		checks.append((False, "%s: %s" % (text, problem)))
	elif early == "1":
		ok = playheads[:1] == ["0"] and at_playhead[:1] == ["0"]
		detail = "playhead %s, actor_at_playhead %s" % (playheads[:1], at_playhead[:1])
		checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail)))
	elif len(samples) < 1 or len(actors) < 1 or samples[0].group(1) != "0":
		checks.append((False, "%s: samples %d, actor lines %d" % (text, len(samples), len(actors))))
	else:
		wrong = wrong_fields(samples[0], actors[0])
		checks.append((not wrong, "%s (actor == sample 0)" % text if not wrong else "%s: %s" % (text, "; ".join(wrong))))

	text = prefix + "seek by checkpoint"
	inside = between(log, "[tas_test] seek40 begin", "[tas_test] seek40 end")
	if problem:
		checks.append((False, "%s: %s" % (text, problem)))
	elif inside is None or len(samples) < 2 or len(actors) < 2:
		checks.append((False, "%s: markers %s, samples %d, actor lines %d" % (text, inside is not None, len(samples), len(actors))))
	else:
		wrong = wrong_fields(samples[1], actors[1])
		restored = [l for l in inside if l.startswith("[tas_editor] checkpoint restored") and l.endswith("for seek %s" % seek_tick(early))]
		loads = [l for l in inside if l.startswith(LOADING)]
		ok = not wrong and restored and not loads
		detail = "%s; %s" % (restored[0] if restored else "no restore line", "; ".join(wrong) if wrong else "actor == sample %s" % seek_tick(early))
		checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s, loading lines %d" % (text, detail, len(loads))))

	text = prefix + "re-simulated from a checkpoint"
	inside = between(log, "[tas_test] text wait begin", "[tas_test] text wait end")
	if problem or problems["wait"]:
		checks.append((False, "%s: %s" % (text, problem or "outside: " + problems["wait"])))
	elif inside is None:
		checks.append((False, "%s: no markers" % text))
	else:
		restored = [l for l in inside if l.startswith("[tas_editor] checkpoint restored") and " for text " in l]
		loads = [l for l in inside if l.startswith(LOADING)]
		same, line = h.identical_traces(editor["wait"], outside["wait"])
		ok = bool(restored) and not loads and same
		detail = "%s; %s" % (restored[0] if restored else "no restore line", line)
		checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s, loading lines %d" % (text, detail, len(loads))))

	text = prefix + "edit of the first node == outside replay"
	if problem or problems["first"]:
		checks.append((False, "%s: %s" % (text, problem or "outside: " + problems["first"])))
	else:
		same, line = h.identical_traces(editor["first"], outside["first"])
		checks.append((same, "%s (%s)" % (text, line) if same else "%s: %s" % (text, line)))

	text = prefix + "replay from tick 0"
	hashes = [m.group(2) for m in (HASH_LINE.match(line) for line in log) if m]
	ok = not problem and len(hashes) == 2 and hashes[0] == hashes[1]
	checks.append((ok, "%s (hash=%s)" % (text, hashes[0]) if ok else "%s: %s" % (text, problem or "hashes %s" % hashes)))

	# A reset by reload to tick 0 stores checkpoint 0 where the start point can be captured (early start
	# mode 0); the seek to 0 restores it, and the run from it to 20 reproduces the recorded samples.
	text = prefix + "a reset to tick 0 keeps checkpoint 0"
	inside = between(log, "[tas_test] reset0 begin", "[tas_test] reset0 end")
	if problem:
		checks.append((False, "%s: %s" % (text, problem)))
	elif inside is None:
		checks.append((False, "%s: no markers" % text))
	else:
		restored = [l for l in inside if l.startswith("[tas_editor] checkpoint restored") and l.endswith("for seek 0")]
		mismatches = [l for l in inside if l.startswith("[tas_editor] checkpoint mismatch") or l.startswith("[tas_editor] warning: re-run differs")]
		loads = [l for l in inside if l.startswith(LOADING)]
		# In early mode 1 tick 0 is reload-only: that seek reloads.
		wanted = "[tas_editor] checkpoint restored tick=0 for seek 0"
		ok = not mismatches and (early != "0" or (restored[:1] == [wanted] and not loads))
		detail = "%s; differences %s, loading lines %d" % (restored[0] if restored else "no restore line", mismatches[:2], len(loads))
		checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail)))

	text = prefix + "interactive edits end in the checked path"
	windows = [l for l in log if l.startswith("[tas_editor] preview window ")]
	for line in windows[:3]:
		h.note("%s%s" % (prefix, line))
	if problem or problems["yaw"]:
		checks.append((False, "%s: %s" % (text, problem or "outside: " + problems["yaw"])))
	else:
		same, line = h.identical_traces(editor["yaw"], outside["yaw"])
		ok = same and bool(windows)
		detail = "%s; %d preview windows%s" % (line, len(windows), (", first: " + windows[0]) if windows else "")
		checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail)))
	return checks
