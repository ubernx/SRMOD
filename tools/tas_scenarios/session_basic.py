"""The editor session predicts what a replay outside the editor does (Task 8 of plan 1, spec 6.2,
7.2, 7.6, 7.9, 16, amendments F12, F13, R3, R9, E5).

The project is tools/tas_tests/scripts/tas_test_base.ltx, the baseline script as a default script
with save_name = tas_test_base (the harness's copy of the user's cnpptower save). It is installed
in the private application-data script root, so outside the editor it is the default script that
autostarts after a load of that save.

Per autostart mode, two game starts:
- outside: no editor. tas_replayer_saveloaded_default 1, tas_replayer_level_scripts 0, trace
  sb_outside armed in the menu, a full load of tas_test_base; the script autostarts and the trace
  ends with it.
- editor: "tas_editor_ui demo widgets" (left on: the open ends it), "tas_editor_open tas_test_base" from the menu, "@wait editor edit", "tas_editor_dump",
  "tas_editor_export_trace sb_editor", "tas_editor_close", "@wait_menu".

Checks per mode: the exported predicted path is identical to the outside replay, record for record
(tools/tas_trace_compare.py); the dump's path line reads status=PREDICTED horizon=end; every node
line of the dump has a tick of at least 0.
"""
import os
import re

NAME = "session_basic"
ORDER = 80

OUTSIDE_TEST = """@log session_basic outside begin
@timeout 240
@wait_menu
tas_trace sb_outside
start server(tas_test_base/single/alife/load) client(localhost)
@wait_script
@wait_frames 5
@log session_basic outside end
@flush
quit
"""

EDITOR_TEST = """@log session_basic editor begin
@timeout 240
@wait_menu
tas_editor_ui demo widgets
@wait_frames 3
tas_editor_open tas_test_base
@wait editor edit
tas_editor_dump
tas_editor_hash
tas_editor_sample 0
tas_editor_export_trace sb_editor
tas_editor_close
@wait_menu
@log session_basic editor end
@flush
quit
"""

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) status=(\S+) horizon=(\S+) horizon_tick=(\d+) ")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=(-?\d+) tick=(-?\d+) text=(.*)$")


def install_appdata_script(h, relative, source):
	"""Copies a script into <APPDATA>/tas_scripts; cleanup() removes it and the folders made for it."""
	target = os.path.join(h.APPDATA, "tas_scripts", relative)
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, h.read_text(source))


def overrides(early):
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": early,
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}


def play(h, test, text, early, trace):
	h.install_test(test, text)
	h.write_config(overrides(early), test)
	h.keep_trace(trace, "stale")
	result = h.run_game()
	return result, h.keep_trace(trace, test)


def run(h, options):
	install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.install_saves({"tas_test_base": "cnpptower"})
	# The replayer's default script outside the editor is main.ltx of the game's configuration when
	# there is one: it would autostart instead of the test script. cleanup() puts it back.
	h.move_config_file_aside("main.ltx")
	checks = []
	for early in h.early_modes(options, "both"):
		prefix = "session_basic early=%s " % early
		outside, outside_trace = play(h, "session_basic_outside_early%s" % early, OUTSIDE_TEST, early, "sb_outside")
		editor, editor_trace = play(h, "session_basic_editor_early%s" % early, EDITOR_TEST, early, "sb_editor")
		for line in editor.lines("[tas_editor]"):
			h.note("early=%s: %s" % (early, line))

		text = prefix + "predicted == outside replay"
		problems = ["%s: %s" % (name, p) for name, p in (("outside", h.run_problem(outside)), ("editor", h.run_problem(editor))) if p]
		if not problems and not outside.lines("[tas_replayer] script finished"):
			problems.append("outside: the script did not finish")
		if problems:
			checks.append((False, "%s: %s" % (text, "; ".join(problems))))
		else:
			ok, line = h.identical_traces(editor_trace, outside_trace)
			checks.append((ok, "%s (%s)" % (text, line) if ok else "%s: %s" % (text, line)))

		text = prefix + "status"
		paths = [PATH_LINE.match(line) for line in editor.lines("[tas_editor] path ")]
		paths = [m for m in paths if m]
		if len(paths) != 1:
			checks.append((False, "%s: %d path lines, wanted 1" % (text, len(paths))))
		else:
			ok = paths[0].group(3) == "PREDICTED" and paths[0].group(4) == "end"
			checks.append((ok, text if ok else "%s: status=%s horizon=%s" % (text, paths[0].group(3), paths[0].group(4))))

		text = prefix + "nodes"
		nodes = [NODE_LINE.match(line) for line in editor.lines("[tas_editor] node ")]
		nodes = [m for m in nodes if m]
		bad = [m.group(0) for m in nodes if int(m.group(3)) < 0]
		if len(nodes) < 2:
			checks.append((False, "%s: %d node lines" % (text, len(nodes))))
		else:
			checks.append((not bad, text if not bad else "%s: %s" % (text, "; ".join(bad))))

		# G2-M21 (fix round 1 of Task 20 of plan 2): a demo of "tas_editor_ui demo" left on in the menu would
		# hide the session's lists; the open ends it.
		text = prefix + "a demo left on ends when a session opens"
		on, off = editor.lines("[tas_editor] demo widgets on"), editor.lines("[tas_editor] demo off: a session opened")
		ok = not h.run_problem(editor) and len(on) == 1 and len(off) == 1
		checks.append((ok, text if ok else "%s: %d demo on lines, %d demo off lines at the open" % (text, len(on), len(off))))
	return checks
