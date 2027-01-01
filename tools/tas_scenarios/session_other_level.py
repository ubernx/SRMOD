"""A session opened while another level is loaded boots its save from there (Task 8 of plan 1, the
boot from another level; fix round 1 of Task 9, ruling 4).

One game start: the Bar test save (tasdev_bar_south as tas_test_bar) is loaded from the menu;
then "tas_editor_open tas_test_base" (tools/tas_tests/scripts/tas_test_base.ltx, whose save is on
l12_stancia): the session unloads the Bar (disconnect and start) and boots its save. Checks: the
session reaches Edit with status=PREDICTED; after tas_editor_close the menu is reached.
"""
import os
import re

NAME = "session_other_level"
ORDER = 90

TEST = """@log session_other_level begin
@timeout 360
@wait_menu
start server(tas_test_bar/single/alife/load) client(localhost)
@wait_level
@wait_frames 30
@log session_other_level bar loaded
tas_editor_open tas_test_base
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log session_other_level menu
@flush
quit
"""

STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) script=(\S+) save=(\S+) level=(\S+) ")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) status=(\S+) ")


def install_appdata_script(h, relative, source):
	target = os.path.join(h.APPDATA, "tas_scripts", relative)
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, h.read_text(source))


def run(h, options):
	install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.install_saves({"tas_test_base": "cnpptower", "tas_test_bar": "tasdev_bar_south"})
	h.install_test("session_other_level", TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, "session_other_level")
	result = h.run_game(360)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	checks = []
	text = "open from another level reaches Edit"
	states = [m for m in (STATE_LINE.match(l) for l in result.log_lines) if m]
	paths = [m for m in (PATH_LINE.match(l) for l in result.log_lines) if m]
	loaded = bool(result.lines("[tas_test] session_other_level bar loaded"))
	if problem or not states or not paths:
		checks.append((False, "%s: %s" % (text, problem or "no dump")))
	else:
		ok = loaded and states[0].group(1) == "edit" and states[0].group(4) == "l12_stancia" and paths[0].group(3) == "PREDICTED"
		checks.append((ok, "%s (%s; %s)" % (text, states[0].group(0), paths[0].group(0)) if ok else "%s: bar loaded %s; %s; %s" % (text, loaded, states[0].group(0), paths[0].group(0))))
	text = "close reaches the menu"
	ok = not problem and bool(result.lines("[tas_test] session_other_level menu")) and result.driver_finished()
	checks.append((ok, text if ok else "%s: %s" % (text, problem or "the menu was not reached")))
	return checks
