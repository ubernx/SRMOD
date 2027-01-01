"""A restored world never overrules a recorded path: the reload decides (fix round 2 of Task 12 of
plan 1, finding C2 of its deep review, rulings R1 to R5).

The project is tools/tas_tests/scripts/tas_test_base.ltx (see session_basic). The test switch
"tas_editor_selftest fault body.pos+=0.001 80" moves the physics body one millimetre along x 80
frozen ticks after the next restore, so that the fault shows after the checked stretch of that
restore (a seek to 100 restores a checkpoint at or before 75 and is checked up to 100; the fault
shows at 155 or later). A millimetre reaches the actor's position, which the path hash and the
exported trace hold (fix round 4: the lowest bit of the body's position reached neither, so the
checks of the hash and the export passed whether or not the path was replaced).

Game start 1 (rulings R1, R3, R4): open, Edit, dump; seek 200; the fault; between markers seek 100
and play 0 to the end; dump, sample 722, @actor [a fault after a seek by checkpoint is the
checkpoint's: one "checkpoint mismatch ... after the checked stretch" line, the dump's
"checkpoints count=... mismatches=1 enabled=1", the path hash and length of the first dump, status
PREDICTED, playhead 722 and the actor at sample 722, no "re-run differs" line and no "verify=NEVER"
line (the path is not recorded anew)]. The same again (seek 200, the fault, seek 100, play 0) [the
second one switches checkpoints off: its line ends with ": checkpoints are off for this session",
"mismatches=2 enabled=0", the path hash still the first one].

Game start 2 (rulings R2, R5): outside the editor the text tools/tas_tests/scripts/tas_test_base_wait.ltx
is replayed first (see checkpoints). Then: open, Edit, seek 722, the fault, load_text of the wait
text (a re-simulation by checkpoint from 75: the samples from the changed tick 113 on are recorded
in a restored world, and the fault at 155 shows among them), Edit (the actor returns to the
playhead); between markers reset (a reload that compares every sample); dump, export [a fault
beyond the changed tick is found by the reload: one "checkpoint mismatch" line, "mismatches=1", no
"re-run differs" line, and the exported trace equals the outside replay; the reset's own line is the
one of ruling R5, "... in a path predicted from a checkpoint", between the reset markers].
"""
import os
import re

NAME = "checkpoint_late_fault"
ORDER = 99

FAULT = "tas_editor_selftest fault body.pos+=0.001 80"

SEEK_TEST = """@log checkpoint_late_fault begin
@timeout 600
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_dump
tas_editor_seek 200
@wait editor edit
%(fault)s
@log first begin
tas_editor_seek 100
@wait editor edit
tas_editor_play 0
@wait editor edit
@log first end
tas_editor_dump
tas_editor_sample 722
@actor
tas_editor_seek 200
@wait editor edit
%(fault)s
@log second begin
tas_editor_seek 100
@wait editor edit
tas_editor_play 0
@wait editor edit
@log second end
tas_editor_dump
tas_editor_close
@wait_menu
@log checkpoint_late_fault end
@flush
quit
""" % {"fault": FAULT}

OUTSIDE_TEST = """@log checkpoint_late_fault outside begin
@timeout 300
@wait_menu
tas_trace %(trace)s
start server(tas_test_base/single/alife/load) client(localhost)
@wait_script
@wait_frames 5
@log checkpoint_late_fault outside end
@flush
quit
"""

TEXT_TEST = """@log checkpoint_late_fault text begin
@timeout 600
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_seek 722
@wait editor edit
%(fault)s
tas_editor_load_text tas_test_base_wait.ltx
@wait editor edit
@log reset begin
tas_editor_reset
@wait editor edit
@log reset end
tas_editor_dump
tas_editor_export_trace %(trace)s
tas_editor_close
@wait_menu
@log checkpoint_late_fault text end
@flush
quit
"""

DOUBLE_TEST = """@log checkpoint_late_fault double begin
@timeout 600
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_seek 722
@wait editor edit
%(fault)s
tas_editor_load_text tas_test_base_wait.ltx
@wait editor edit
tas_editor_dump
@log seek begin
tas_editor_seek 170
@wait editor edit
@log seek end
tas_editor_dump
tas_editor_close
@wait_menu
@log checkpoint_late_fault double end
@flush
quit
""" % {"fault": FAULT}

SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) pos=(\S+ \S+ \S+) vel=(\S+ \S+ \S+) yaw=\S+ pitch=\S+ health=(\S+) power=(\S+) ")
ACTOR_LINE = re.compile(r"^\[tas_test\] actor tick=\d+ pos=(\S+ \S+ \S+) health=(\S+) power=(\S+) gtime=\S+ steps=\d+ vel=(\S+ \S+ \S+)$")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=(\S+) status=(\S+) ")
PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=(\d+) ")
COUNT_LINE = re.compile(r"^\[tas_editor\] checkpoints count=\d+ bytes=\d+ mismatches=(\d+) enabled=(\d)$")
MISMATCH = "[tas_editor] checkpoint mismatch at tick"
PREDICTED = " in a path predicted from a checkpoint"
OFF = ": checkpoints are off for this session"
DIFFERS = "[tas_editor] warning: re-run differs"
NEVER = "[tas_editor] verify=NEVER until the horizon"
FIELDS = ("pos", "vel", "health", "power")


def config(early):
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": early,
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}


def section(log, begin, end):
	out = None
	for line in log:
		if out is None and line == "[tas_test] " + begin:
			out = []
		elif out is not None and line == "[tas_test] " + end:
			return out
		elif out is not None:
			out.append(line)
	return None


def after(log, marker):
	for i, line in enumerate(log):
		if line == "[tas_test] " + marker:
			return log[i + 1:]
	return []


def first_dump(lines):
	"""(ticks, hash, status), playhead and (mismatches, enabled) of the first dump in lines."""
	path = next((m.groups() for m in (PATH_LINE.match(l) for l in lines) if m), None)
	head = next((int(m.group(1)) for m in (PLAYHEAD_LINE.match(l) for l in lines) if m), None)
	count = next((m.groups() for m in (COUNT_LINE.match(l) for l in lines) if m), None)
	return path, head, count


def actor_equals_sample(lines):
	samples = [m for m in (SAMPLE_LINE.match(l) for l in lines) if m]
	actors = [m for m in (ACTOR_LINE.match(l) for l in lines) if m]
	if not samples or not actors:
		return ["samples %d actor lines %d" % (len(samples), len(actors))]
	s = {"pos": samples[0].group(2), "vel": samples[0].group(3), "health": samples[0].group(4), "power": samples[0].group(5)}
	a = {"pos": actors[0].group(1), "health": actors[0].group(2), "power": actors[0].group(3), "vel": actors[0].group(4)}
	return ["%s sample %s actor %s" % (f, s[f], a[f]) for f in FIELDS if s[f] != a[f]]


def run(h, options):
	h.install_saves({"tas_test_base": "cnpptower"})
	# The replayer's default script outside the editor is main.ltx of the game's configuration when
	# there is one: it would autostart instead of the test script. cleanup() puts it back.
	h.move_config_file_aside("main.ltx")
	h.install_appdata_script("tas_test_base.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	checks = []
	for early in h.early_modes(options, "0"):
		checks += run_seek(h, early)
		checks += run_text(h, early)
		checks += run_double(h, early)
	return checks


def run_seek(h, early):
	prefix = "early=%s " % early
	test = "checkpoint_late_fault_seek_early%s" % early
	h.install_test(test, SEEK_TEST)
	h.write_config(config(early), test)
	result = h.run_game(600)
	for line in result.lines("[tas_editor]"):
		h.note("%s%s" % (prefix, line))
	problem = h.run_problem(result)
	log = result.log_lines
	checks = []
	start_path, _, _ = first_dump(log)

	text = prefix + "a fault after a seek by checkpoint is the checkpoint's"
	inside = section(log, "first begin", "first end")
	path, head, count = first_dump(after(log, "first end"))
	if problem or inside is None:
		checks.append((False, "%s: %s" % (text, problem or "no markers")))
	else:
		mismatch = [l for l in inside if l.startswith(MISMATCH)]
		bad = []
		if len(mismatch) != 1 or "after the checked stretch" not in mismatch[0] or mismatch[0].endswith(OFF):
			bad.append("mismatch lines %s" % mismatch)
		if count != ("1", "1"):
			bad.append("count %s" % (count,))
		if path is None or start_path is None or path[:2] != start_path[:2] or path[2] != "PREDICTED":
			bad.append("path %s, first %s" % (path, start_path))
		if head != 722:
			bad.append("playhead %s" % head)
		bad += [l for l in inside if l.startswith(DIFFERS) or l.startswith(NEVER)][:2]
		bad += actor_equals_sample(after(log, "first end"))
		checks.append((not bad, "%s (%s; %s)" % (text, mismatch[0], path) if not bad else "%s: %s" % (text, "; ".join(bad))))

	text = prefix + "the second one switches checkpoints off"
	inside = section(log, "second begin", "second end")
	path, head, count = first_dump(after(log, "second end"))
	if problem or inside is None:
		checks.append((False, "%s: %s" % (text, problem or "no markers")))
	else:
		mismatch = [l for l in inside if l.startswith(MISMATCH)]
		bad = []
		if len(mismatch) != 1 or not mismatch[0].endswith(OFF):
			bad.append("mismatch lines %s" % mismatch)
		if count != ("2", "0"):
			bad.append("count %s" % (count,))
		if path is None or start_path is None or path[:2] != start_path[:2]:
			bad.append("path %s, first %s" % (path, start_path))
		bad += [l for l in inside if l.startswith(DIFFERS)][:1]
		checks.append((not bad, "%s (%s; %s)" % (text, mismatch[0], path) if not bad else "%s: %s" % (text, "; ".join(bad))))
	return checks


def run_text(h, early):
	prefix = "early=%s " % early
	scripts = os.path.join(h.APPDATA, "tas_scripts")
	source = h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base_wait.ltx"))
	base = os.path.join(scripts, "tas_test_base.ltx")
	base_text = h.read_text(base)
	h.remove_file(base)
	variant = os.path.join(scripts, "tas_test_base_wait.ltx")
	h.install_appdata_file(variant, source)
	trace = "clo_e%s" % early
	test = "checkpoint_late_fault_outside_early%s" % early
	h.install_test(test, OUTSIDE_TEST % {"trace": trace})
	h.write_config(config(early), test)
	h.keep_trace(trace, "stale")
	result = h.run_game(300)
	outside = h.keep_trace(trace, test)
	outside_problem = h.run_problem(result)
	if not outside_problem and not result.lines("[tas_replayer] script finished"):
		outside_problem = "the script did not finish"
	h.remove_file(variant)
	h.install_appdata_file(base, base_text)

	h.install_appdata_file(os.path.join(h.appdata_tests_dir(), "tas_test_base_wait.ltx"), source)
	trace = "cle_e%s" % early
	test = "checkpoint_late_fault_text_early%s" % early
	h.install_test(test, TEXT_TEST % {"fault": FAULT, "trace": trace})
	h.write_config(config(early), test)
	h.keep_trace(trace, "stale")
	result = h.run_game(600)
	editor = h.keep_trace(trace, test)
	for line in result.lines("[tas_editor]"):
		h.note("%s%s" % (prefix, line))
	problem = h.run_problem(result) or outside_problem
	log = result.log_lines

	text = prefix + "a fault beyond the changed tick is found by the reload"
	tail = after(log, "checkpoint_late_fault text begin")
	inside = section(log, "reset begin", "reset end")
	_, _, count = first_dump(after(log, "reset end"))
	if problem or inside is None:
		return [(False, "%s: %s" % (text, problem or "no markers"))]
	restored = [l for l in tail if l.startswith("[tas_editor] checkpoint restored") and " for text " in l]
	mismatch = [l for l in tail if l.startswith(MISMATCH)]
	predicted = [l for l in inside if l.startswith(MISMATCH) and l.endswith(PREDICTED)]
	differs = [l for l in tail if l.startswith(DIFFERS)]
	same, line = h.identical_traces(editor, outside)
	bad = []
	if not restored:
		bad.append("no restore for the text")
	if len(mismatch) != 1 or len(predicted) != 1:
		bad.append("mismatch lines %s, of R5 in the reset %s" % (mismatch, predicted))
	if count is None or count[0] != "1":
		bad.append("count %s" % (count,))
	if differs:
		bad.append(differs[0])
	if not same:
		bad.append("export: " + line)
	detail = "%s; %s; %s" % (restored[0] if restored else "-", mismatch[0] if mismatch else "-", line)
	return [(not bad, "%s (%s)" % (text, detail) if not bad else "%s: %s" % (text, "; ".join(bad)))]


def run_double(h, early):
	"""Game start 3 (plan 1 Task 16, minor 11 of the whole-branch review): one faulty prediction is counted
	once. The fault after the restore of the text's re-simulation (at 75, the fault 80 ticks later, at
	155) makes the samples from 155 on a wrong prediction (bit 2). A seek to 170 restores a checkpoint
	before 155 (150 or earlier: the next one lies at 175) and meets the wrong samples inside its checked
	stretch (K13, counted); its fallback, a reload to 170 with every sample compared, meets the same
	samples (R5). [one faulty prediction is counted once]: between the markers one "checkpoint mismatch"
	line, and the dump after them says mismatches=1 enabled=1."""
	prefix = "early=%s " % early
	h.install_appdata_file(os.path.join(h.appdata_tests_dir(), "tas_test_base_wait.ltx"),
		h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base_wait.ltx")))
	test = "checkpoint_late_fault_double_early%s" % early
	h.install_test(test, DOUBLE_TEST)
	h.write_config(config(early), test)
	result = h.run_game(600)
	for line in result.lines("[tas_editor]"):
		h.note("%s%s" % (prefix, line))
	problem = h.run_problem(result)
	log = result.log_lines
	text = prefix + "one faulty prediction is counted once"
	inside = section(log, "seek begin", "seek end")
	if problem or inside is None:
		return [(False, "%s: %s" % (text, problem or "no markers"))]
	_, _, count = first_dump(after(log, "seek end"))
	mismatch = [l for l in inside if l.startswith(MISMATCH)]
	restored = [l for l in inside if l.startswith("[tas_editor] checkpoint restored") and l.endswith("for seek 170")]
	bad = []
	if len(mismatch) != 1:
		bad.append("mismatch lines %s" % mismatch)
	if count != ("1", "1"):
		bad.append("count %s" % (count,))
	if not restored:
		bad.append("no restore for the seek")
	detail = "%s; %s; mismatches=%s enabled=%s" % (restored[0] if restored else "-", mismatch[0] if mismatch else "-", count[0] if count else "-", count[1] if count else "-")
	return [(not bad, "%s (%s)" % (text, detail) if not bad else "%s: %s" % (text, "; ".join(bad)))]
