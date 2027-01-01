"""A live run leaves nothing behind for the next frozen run (fix round 1 of Task 9, addendum point 7).

The frozen re-runs that follow a live run must start from the state the first frozen run started
from. On the Bar project of live_run (tas_test_bar_a, save tasdev_bar_south as tas_test_bar) and on
the cnpptower project (tools/tas_tests/scripts/tas_test_base.ltx), one game start each: open, Edit,
seek to a late tick (722 on cnpptower, 35 on the Bar, whose path has about 40 ticks: a session opens
on tick 0, and the re-runs after a live run go back to the playhead, so from tick 0 they would run no
tick), "tas_editor_verify" (the fast live run; its end returns to Edit by a reset and a re-run), Edit,
"tas_editor_reset", Edit, dump. Checks: every re-run printed "re-run identical" with a tick count above
zero and none printed "re-run differs".

On the Bar the actor's health is below full, so the condition update, which reads the client's game
time, shows a load whose game time differs from another's. The first frozen run after the boot from
the main menu once had the client's game time standing still from sample 0 to sample 1 (no server
update in flight at its lockstep entry, unlike every later same-level reload); since fix round 2 of
Task 9 the lockstep entry sets the client's game time to the server's of the previous tick
(CLevel::tas_on_clock_jump), and the scenario passes on both projects.
"""
import os
import re

NAME = "session_live_then_reset"
ORDER = 92

TEST = """@log session_live_then_reset begin
@timeout 420
@wait_menu
tas_editor_open PROJECT
@wait editor edit
tas_editor_seek SEEK
@wait editor edit
tas_editor_verify
@wait editor edit
tas_editor_reset
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log session_live_then_reset end
@flush
quit
"""

BAR_HEADER = """[script_stats]
script_type = level
level_name = l05_bar
start_zone = zone(327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0)
"""
BAR_A = ("; session_live_then_reset (tools/tas_scenarios/session_live_then_reset.py): the Bar project of live_run.\n"
	+ BAR_HEADER + "save_name = tas_test_bar\n\n[script_event]\nyaw(-44);pitch(25);+forward;\nwaitPH(30);\n-forward\nwaitPH(10)\n")


def install_appdata_script(h, relative, text):
	target = os.path.join(h.APPDATA, "tas_scripts", relative)
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, text)


def run(h, options):
	install_appdata_script(h, "tas_test_base.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	install_appdata_script(h, "tas_test_bar_a.ltx", BAR_A)
	h.install_saves({"tas_test_base": "cnpptower", "tas_test_bar": "tasdev_bar_south"})
	c = h.scenario_helper("rerun_common")
	checks = []
	for label, project, early in (("cnpptower", "tas_test_base", "0"), ("bar", "tas_test_bar_a", "1")):
		test = "session_live_then_reset_" + label
		h.install_test(test, TEST.replace("PROJECT", project).replace("SEEK", "35" if label == "bar" else "722"))
		h.write_config({
			"tas_replayer": "1",
			"tas_replayer_level_scripts": "1" if label == "bar" else "0",
			"tas_replayer_saveloaded_default": "0" if label == "bar" else "1",
			"tas_replayer_level_scripts_early": early,
			"tas_lockstep": "0",
			"tas_strafebot": "0",
		}, test)
		result = h.run_game(420)
		for line in result.lines("[tas_editor]"):
			h.note("%s: %s" % (label, line))
		problem = h.run_problem(result)
		identical = result.lines("[tas_editor] re-run identical")
		differs = result.lines("[tas_editor] warning: re-run differs")
		text = "%s: the re-runs after a live run are identical" % label
		empty = c.empty_reruns(identical)
		ok = not problem and len(identical) >= 2 and not differs and not empty and result.driver_finished()
		checks.append((ok, "%s (compared ticks %s)" % (text, c.compared_ticks(identical)) if ok else "%s: %s" % (text, problem or "%d identical, empty %s, differs %s" % (len(identical), empty, differs))))
	return checks
