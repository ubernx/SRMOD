"""A console cell whose command and argument are separated by a tab runs in a session as it runs
outside the editor (Task 13 of plan 1, review finding B-I1; spec R5, R8).

The console cuts a command line at a space, a tab or a line end (CConsole::ExecuteCommand); the
session's console filter cut it at a space only, so "tas_strafebot<TAB>1" was an unknown command
in the frozen run and in the live run, while the game outside switched the bot on. Both now read
the name through one rule, tasg::ConsoleCommandName (xr_3da/TASScriptGrammar.h).

The project tas_test_tab is a default script on tas_test_base (the harness's copy of the user's
cnpptower save): a run, a strafed jump between "tas_strafebot<TAB>1" and "tas_strafebot<TAB>0",
a short walk. Two game starts, the early autostart off:
- outside: no editor; the trace tab_outside is armed in the menu, a full load, the script
  autostarts and the trace ends with it.
- editor: "tas_editor_open tas_test_tab", "tas_editor_stats jumps", "tas_editor_export_trace
  tab_editor", close.

Checks: the frozen run's jump is steered by the bot ("stats jump ... bot=1"); the exported
predicted path is identical to the outside replay, record for record.
"""
import os
import re

NAME = "session_console_tab"
ORDER = 80

SCRIPT = ("[script_stats]\r\nscript_type = default\r\nsave_name = tas_test_base\r\n\r\n"
	"[script_event]\r\n"
	"tas_strafebot\t0\r\n+autosprint\r\n+forward\r\nwaitPH(5)\r\n-forward\r\nwaitPH(35)\r\n+forward\r\nwaitPH(10)\r\n"
	"tas_strafebot\t1\r\njump\r\nairborne()\r\nground()\r\ntas_strafebot\t0\r\nwaitPH(20)\r\n-forward\r\n-autosprint\r\n")

OUTSIDE_TEST = """@log session_console_tab outside begin
@timeout 180
@wait_menu
tas_trace tab_outside
start server(tas_test_base/single/alife/load) client(localhost)
@wait_script
@wait_frames 5
@log session_console_tab outside end
@flush
quit
"""

EDITOR_TEST = """@log session_console_tab editor begin
@timeout 180
@wait_menu
tas_editor_open tas_test_tab
@wait editor edit
tas_editor_stats jumps
tas_editor_export_trace tab_editor
tas_editor_close
@wait_menu
@log session_console_tab editor end
@flush
quit
"""

CONFIG = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "0",
	"tas_replayer_saveloaded_default": "1",
	"tas_replayer_level_scripts_early": "0",
	"tas_lockstep": "0",
	"tas_strafebot": "0",
}

JUMP_LINE = re.compile(r"^\[tas_editor\] stats jump (\d+) .* bot=(\d)$")


def play(h, test, text, trace):
	h.install_test(test, text)
	h.write_config(CONFIG, test)
	h.keep_trace(trace, "stale")
	result = h.run_game(timeout_s=240)
	return result, h.keep_trace(trace, test)


def run(h, options):
	target = os.path.join(h.APPDATA, "tas_scripts", "tas_test_tab.ltx")
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, SCRIPT)
	h.install_saves({"tas_test_base": "cnpptower"})
	# The replayer's default script outside the editor is main.ltx of the game's configuration when
	# there is one: it would autostart instead of the test script. cleanup() puts it back.
	h.move_config_file_aside("main.ltx")
	checks = []
	outside, outside_trace = play(h, "session_console_tab_outside", OUTSIDE_TEST, "tab_outside")
	editor, editor_trace = play(h, "session_console_tab_editor", EDITOR_TEST, "tab_editor")
	for line in editor.lines("[tas_editor]"):
		if " stats " in line or " open " in line or line.startswith("[tas_editor] error"):
			h.note(line)

	text = "session_console_tab the frozen run's jump is steered by the bot"
	problem = h.run_problem(editor)
	jumps = [JUMP_LINE.match(line) for line in editor.lines("[tas_editor] stats jump ")]
	jumps = [m for m in jumps if m]
	if problem:
		checks.append((False, "%s: editor: %s" % (text, problem)))
	elif not jumps:
		checks.append((False, "%s: no stats jump line" % text))
	else:
		ok = any(m.group(2) == "1" for m in jumps)
		checks.append((ok, text if ok else "%s: %s" % (text, "; ".join(m.group(0) for m in jumps))))

	text = "session_console_tab predicted == outside replay"
	problems = ["%s: %s" % (name, p) for name, p in (("outside", h.run_problem(outside)), ("editor", problem)) if p]
	if not problems and not outside.lines("[tas_replayer] script finished"):
		problems.append("outside: the script did not finish")
	if problems:
		checks.append((False, "%s: %s" % (text, "; ".join(problems))))
	else:
		ok, line = h.identical_traces(editor_trace, outside_trace)
		checks.append((ok, "%s (%s)" % (text, line) if ok else "%s: %s" % (text, line)))
	return checks
