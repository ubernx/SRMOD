"""A level script with autostart = off is not picked by the autostart and still runs by name (task 13,
spec 21.5 R10, built at TASReplayer.cpp, the loop over the sources of the late autostart).

Two level scripts on l05_bar, both with the same start zone around the Bar start of tasdev_bar_south
(a copy, tas_test_lao): tas_test_lao_on (autostart on, by default) and tas_test_lao_off (autostart =
off), in the private application-data script root. Every other active level script of l05_bar in the
config folder (a user's route at that start) is switched off for the run by an override in the private
script root (h.hide_level_scripts). One game start with the level scripts on: after the load exactly one
"matched level script" line, for tas_test_lao_on, and its script runs; then "tas_replayer_run
tas_test_lao_off" runs the other one by its name.

Checks: "autostart picks only the script that is on" (one matched line naming tas_test_lao_on, none
naming tas_test_lao_off) and "a script with autostart off runs by name" (a "running" line after the
call, naming it).
"""
import os

NAME = "level_autostart_off"
ORDER = 165

HEADER = """[script_stats]
script_type = level
level_name = l05_bar
start_zone = zone(327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0)
save_name = tas_test_lao
%s
[script_event]
waitPH(10)
"""

TEST = """@log level_autostart_off begin
@timeout 300
@wait_menu
tas_replayer 1
start server(tas_test_lao/single/alife/load) client(localhost)
@wait_level
@wait_frames 150
@log level_autostart_off loaded
tas_replayer_run tas_test_lao_off
@wait_frames 30
@log level_autostart_off end
@flush
quit
"""


def run(h, options):
	c = h.scenario_helper("browser_common")
	c.install_appdata_script(h, "tas_test_lao_on.ltx", HEADER % "")
	c.install_appdata_script(h, "tas_test_lao_off.ltx", HEADER % "autostart = off\n")
	h.hide_level_scripts("l05_bar")
	h.install_saves({"tas_test_lao": "tasdev_bar_south"})
	h.install_test(NAME, TEST)
	h.write_config({"tas_replayer": "1", "tas_replayer_level_scripts": "1", "tas_replayer_saveloaded_default": "0",
		"tas_replayer_level_scripts_early": "0", "tas_lockstep": "0", "tas_strafebot": "0"}, NAME)
	result = h.run_game(300)
	problem = h.run_problem(result)
	log = result.log_lines
	for line in result.lines("[tas_replayer] matched") + result.lines("[tas_replayer] running"):
		h.note(line)
	cut = log.index("[tas_test] level_autostart_off loaded") if "[tas_test] level_autostart_off loaded" in log else len(log)
	matched = [l for l in log if l.startswith("[tas_replayer] matched level script")]
	running = [l for l in log[:cut] if l.startswith("[tas_replayer] running")]
	by_name = [l for l in log[cut:] if l.startswith("[tas_replayer] running")]
	checks = []
	text = "autostart picks only the script that is on"
	ok = (not problem and len(matched) == 1 and "tas_test_lao_on" in matched[0] and not any("tas_test_lao_off" in l for l in matched)
		and len(running) >= 1 and not any("tas_test_lao_off" in l for l in running))
	checks.append((ok, "%s (%s)" % (text, matched[0]) if ok else "%s: %s" % (text, problem or (matched, running))))
	text = "a script with autostart off runs by name"
	ok = not problem and len(by_name) == 1 and "tas_test_lao_off" in by_name[0]
	checks.append((ok, "%s (%s)" % (text, by_name[0]) if ok else "%s: %s" % (text, problem or by_name)))
	return checks
