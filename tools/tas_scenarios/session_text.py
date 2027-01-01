"""A changed script text gives the path a replay of that text outside the editor gives (Task 9 of
plan 1, spec 7.8, amendments F12).

tools/tas_tests/scripts/tas_test_base2.ltx differs from tas_test_base.ltx in two wait values and
one extra yaw(30). Two game starts:
- outside: no editor; tas_test_base2 is the only default script of the save tas_test_base in the
  private script root; a full load of the save replays it with the trace st_outside.
- editor: tas_test_base is the only script there; the project is opened, Edit,
  tas_editor_load_text tas_test_base2.ltx (read from <APPDATA>/tas_tests), Edit,
  tas_editor_export_trace st_editor.

Check: the exported trace is identical to the outside replay, record for record.
"""
import os

NAME = "session_text"
ORDER = 85

OUTSIDE_TEST = """@log session_text outside begin
@timeout 240
@wait_menu
tas_trace st_outside
start server(tas_test_base/single/alife/load) client(localhost)
@wait_script
@wait_frames 5
@log session_text outside end
@flush
quit
"""

EDITOR_TEST = """@log session_text editor begin
@timeout 300
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_load_text tas_test_base2.ltx
@wait editor edit
tas_editor_dump
tas_editor_export_trace st_editor
tas_editor_close
@wait_menu
@log session_text editor end
@flush
quit
"""


def script_target(h, relative):
	return os.path.join(h.APPDATA, "tas_scripts", relative)


def install_file(h, target, source):
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, h.read_text(source))


def run(h, options):
	scripts = os.path.join(h.TESTS_DIR, "scripts")
	h.install_saves({"tas_test_base": "cnpptower"})
	# The replayer's default script outside the editor is main.ltx of the game's configuration when
	# there is one: it would autostart instead of the test script. cleanup() puts it back.
	h.move_config_file_aside("main.ltx")
	early = h.early_modes(options, "0")[0]
	config = {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": early,
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}

	h.remove_file(script_target(h, "tas_test_base.ltx"))
	install_file(h, script_target(h, "tas_test_base2.ltx"), os.path.join(scripts, "tas_test_base2.ltx"))
	h.install_test("session_text_outside", OUTSIDE_TEST)
	h.write_config(config, "session_text_outside")
	h.keep_trace("st_outside", "stale")
	outside = h.run_game()
	outside_trace = h.keep_trace("st_outside", "session_text_outside")

	h.remove_file(script_target(h, "tas_test_base2.ltx"))
	install_file(h, script_target(h, "tas_test_base.ltx"), os.path.join(scripts, "tas_test_base.ltx"))
	install_file(h, os.path.join(h.appdata_tests_dir(), "tas_test_base2.ltx"), os.path.join(scripts, "tas_test_base2.ltx"))
	h.install_test("session_text_editor", EDITOR_TEST)
	h.write_config(config, "session_text_editor")
	h.keep_trace("st_editor", "stale")
	editor = h.run_game(300)
	editor_trace = h.keep_trace("st_editor", "session_text_editor")
	for line in editor.lines("[tas_editor]"):
		h.note(line)

	text = "edited text == outside replay of that text"
	problems = ["%s: %s" % (name, p) for name, p in (("outside", h.run_problem(outside)), ("editor", h.run_problem(editor))) if p]
	if not problems and not outside.lines("[tas_replayer] script finished"):
		problems.append("outside: the script did not finish")
	if problems:
		return [(False, "%s: %s" % (text, "; ".join(problems)))]
	ok, line = h.identical_traces(editor_trace, outside_trace)
	return [(ok, "%s (%s)" % (text, line) if ok else "%s: %s" % (text, line))]
