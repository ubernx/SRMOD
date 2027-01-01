"""The checked run after interactive edits covers every unchecked stretch and rests on no state the
interaction's own runs captured (plan 1 Task 16, minor findings 1 and 2 of the whole-branch review of
the checkpoints; spec K12, K16).

The project is tools/tas_tests/scripts/tas_test_base.ltx (see session_basic); the edited text is
tools/tas_tests/scripts/tas_test_base_wait.ltx (one wait of the crouch phase changed, changed tick
113). The test switch "tas_editor_selftest fault body.pos+=0.001" moves the physics body one
millimetre along x after the next restore: the restore that begins the interaction (its preview window
restores a checkpoint before the anchor and runs without the overlap check), so every sample of the
preview from the changed tick on, and every checkpoint the preview's run captures, is a millimetre off.

Early start mode 0. First an outside replay of the wait text (no editor; the text is the only default
script of the save tas_test_base in the private script root; a full load replays it with a trace).
Then one editor start: open, Edit;
- between the markers "drags": the fault; "model on" (interactive mode, as a drag begins); load_text
  of the wait text (a preview window from the anchor); in one frame "model off" and "model on" (the
  first drag ends and a second begins while the first one's re-check is still due); 30 frames; "model
  off" (the second drag ends without a text of its own); Edit; dump; export.
  [two drags in close succession: the re-check covers the first one's stretch]: the line
  "interactive edits end: checked re-simulation from tick <n>" names a tick at or before the changed
  tick of the first drag's preview, and the exported trace equals the outside replay.
- load_text of the base text again (a re-simulation by checkpoint), Edit;
- between the markers "drag": the fault; "model on"; load_text of the wait text; 30 frames; "model
  off"; Edit; dump; export.
  [a fault in the restore that begins an interaction does not survive its re-check]: the re-check's
  line says that the checkpoints the interaction captured were dropped (at least one: the anchor),
  the re-check's restore lies before the anchor (the changed tick less one), and the exported trace
  equals the outside replay.
"""
import os
import re

NAME = "checkpoint_interaction"
ORDER = 98

FAULT = "tas_editor_selftest fault body.pos+=0.001"

OUTSIDE_TEST = """@log checkpoint_interaction outside begin
@timeout 300
@wait_menu
tas_trace %(trace)s
start server(tas_test_base/single/alife/load) client(localhost)
@wait_script
@wait_frames 5
@log checkpoint_interaction outside end
@flush
quit
"""

EDITOR_TEST = """@log checkpoint_interaction begin
@timeout 600
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
@log drags begin
%(fault)s
tas_editor_selftest model on
tas_editor_load_text tas_test_ci_wait.ltx
@same_frame 2
tas_editor_selftest model off
tas_editor_selftest model on
@wait_frames 30
tas_editor_selftest model off
@wait editor edit
@log drags end
tas_editor_dump
tas_editor_export_trace %(trace_a)s
tas_editor_load_text tas_test_ci_base.ltx
@wait editor edit
@log drag begin
%(fault)s
tas_editor_selftest model on
tas_editor_load_text tas_test_ci_wait.ltx
@wait_frames 30
tas_editor_selftest model off
@wait editor edit
@log drag end
tas_editor_dump
tas_editor_export_trace %(trace_b)s
tas_editor_close
@wait_menu
@log checkpoint_interaction end
@flush
quit
"""

PREVIEW = re.compile(r"^\[tas_editor\] checkpoint restored tick=(\d+) for text changed_tick=(\d+) preview$")
RESTORED = re.compile(r"^\[tas_editor\] checkpoint restored tick=(\d+) for text changed_tick=(\d+)$")
RECHECK = re.compile(r"^\[tas_editor\] interactive edits end: checked re-simulation from tick (\d+)(.*)$")
DROPPED = re.compile(r"^, (\d+) checkpoints? of the interaction dropped$")


def config():
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": "0",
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


def run(h, options):
	h.install_saves({"tas_test_base": "cnpptower"})
	scripts = os.path.join(h.APPDATA, "tas_scripts")
	base_path = os.path.join(scripts, "tas_test_base.ltx")
	base_text = h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	wait_text = h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base_wait.ltx"))

	# The outside replay of the wait text, the only default script of the save.
	h.remove_file(base_path)
	variant = os.path.join(scripts, "tas_test_base_wait.ltx")
	h.install_appdata_file(variant, wait_text)
	trace = "cio_e0"
	test = "checkpoint_interaction_outside"
	h.install_test(test, OUTSIDE_TEST % {"trace": trace})
	h.write_config(config(), test)
	h.keep_trace(trace, "stale")
	result = h.run_game(300)
	outside = h.keep_trace(trace, test)
	outside_problem = h.run_problem(result)
	if not outside_problem and not result.lines("[tas_replayer] script finished"):
		outside_problem = "the script did not finish"
	h.remove_file(variant)

	# The editor.
	h.install_appdata_file(base_path, base_text)
	h.install_appdata_file(os.path.join(h.appdata_tests_dir(), "tas_test_ci_wait.ltx"), wait_text)
	h.install_appdata_file(os.path.join(h.appdata_tests_dir(), "tas_test_ci_base.ltx"), base_text)
	traces = {"a": "cie_a_e0", "b": "cie_b_e0"}
	test = "checkpoint_interaction_editor"
	h.install_test(test, EDITOR_TEST % {"fault": FAULT, "trace_a": traces["a"], "trace_b": traces["b"]})
	h.write_config(config(), test)
	for name in traces.values():
		h.keep_trace(name, "stale")
	result = h.run_game(600)
	editor = dict((key, h.keep_trace(name, test)) for key, name in traces.items())
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result) or (outside_problem and "outside: " + outside_problem)
	log = result.log_lines
	checks = []

	text = "early=0 two drags in close succession: the re-check covers the first one's stretch"
	inside = section(log, "drags begin", "drags end")
	if problem or inside is None:
		checks.append((False, "%s: %s" % (text, problem or "no markers")))
	else:
		previews = [m for m in (PREVIEW.match(l) for l in inside) if m]
		rechecks = [m for m in (RECHECK.match(l) for l in inside) if m]
		same, line = h.identical_traces(editor["a"], outside)
		bad = []
		if not previews:
			bad.append("no preview restore")
		if len(rechecks) != 1 or not previews or int(rechecks[0].group(1)) > int(previews[0].group(2)):
			bad.append("re-checks %s, first preview %s" % ([m.group(0) for m in rechecks], previews[0].group(0) if previews else "-"))
		if not same:
			bad.append("export: " + line)
		detail = "%s; %s; %s" % (previews[0].group(0) if previews else "-", rechecks[0].group(0) if rechecks else "-", line)
		checks.append((not bad, "%s (%s)" % (text, detail) if not bad else "%s: %s" % (text, "; ".join(bad))))

	text = "early=0 a fault in the restore that begins an interaction does not survive its re-check"
	inside = section(log, "drag begin", "drag end")
	if problem or inside is None:
		checks.append((False, "%s: %s" % (text, problem or "no markers")))
	else:
		previews = [m for m in (PREVIEW.match(l) for l in inside) if m]
		rechecks = [i for i, l in enumerate(inside) if RECHECK.match(l)]
		same, line = h.identical_traces(editor["b"], outside)
		bad = []
		recheck = RECHECK.match(inside[rechecks[0]]) if len(rechecks) == 1 else None
		dropped = DROPPED.match(recheck.group(2)) if recheck else None
		restore = None
		if recheck:
			restore = next((m for m in (RESTORED.match(l) for l in inside[rechecks[0] + 1:]) if m), None)
		if not previews or recheck is None:
			bad.append("previews %d, re-check lines %d" % (len(previews), len(rechecks)))
		elif dropped is None or int(dropped.group(1)) < 1:
			bad.append("re-check line %s" % recheck.group(0))
		elif restore is None or int(restore.group(1)) >= int(previews[0].group(2)) - 1:
			bad.append("re-check restore %s, anchor %d" % (restore.group(0) if restore else "-", int(previews[0].group(2)) - 1))
		if not same:
			bad.append("export: " + line)
		detail = "%s; %s; %s" % (recheck.group(0) if recheck else "-", restore.group(0) if restore else "-", line)
		checks.append((not bad, "%s (%s)" % (text, detail) if not bad else "%s: %s" % (text, "; ".join(bad))))
	return checks
