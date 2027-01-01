"""Optional: the speedrun timer on the user's own Bar route (plan 2026-11-19-srm-timer-sync, 5.5).

The user's settings (tas_replayer 1, level scripts with the early autostart, no default script,
automatic lockstep paced to real time; the route sets tas_strafebot itself). The save is
SRM_TIMER_BAR_SAVE (default tas_bar_south), copied as tas_test_bar; the route is
SRM_TIMER_BAR_SCRIPT (default ~\\SRMOD-DEVELOPMENT\\barstrafed.ltx), only read: a
copy with a console cell "srm_timer_dump z<n>" after every zone wait and "srm_timer_dump bar_end"
at its end is installed as <APPDATA>\\tas_scripts\\srm_timer_bar.ltx
(srm_timer_common.instrument_route). A console cell costs no tick.

One game start runs tools/tas_tests/srm_timer_bar.txt: a main-menu load of the save, the route
autostarts, the test waits for its end. Checks in srm_timer_common.bar_checks(); NOTE lines give
the tick-true IGT at every gate and the old timer's wall-clock error there.
"""
import os

NAME = "srm_timer_bar"
ORDER = 24

DEFAULT_SAVE = "tas_bar_south"
DEFAULT_SCRIPT = os.path.expanduser(r"~\SRMOD-DEVELOPMENT\barstrafed.ltx")

OVERRIDES = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "1",
	"tas_replayer_level_scripts_early": "1",
	"tas_replayer_saveloaded_default": "0",
	"tas_lockstep": "0",
	"tas_lockstep_auto": "1",
	"tas_lockstep_realtime": "1",
	"srm_timer_log": "1",
	"srm_speedometer": "1",
}


def run(h, options):
	c = h.scenario_helper("srm_timer_common")
	save = os.environ.get("SRM_TIMER_BAR_SAVE", "") or DEFAULT_SAVE
	script = os.environ.get("SRM_TIMER_BAR_SCRIPT", "") or DEFAULT_SCRIPT
	try:
		h.find_save(save)
	except FileNotFoundError:
		return [(False, "%s: no save %s: put %s.sav (a save in the route's start zone on l05_bar) into the private saves "
			"folder %s, or set SRM_TIMER_BAR_SAVE to the name of a save there or in the user's savedgames"
			% (NAME, save, save, h.saves_dir()))]
	if not os.path.isfile(script):
		return [(False, "%s: no route %s: set SRM_TIMER_BAR_SCRIPT to the route's path" % (NAME, script))]
	try:
		text, zones = c.instrument_route(h.read_text(script))
	except ValueError as error:
		return [(False, "%s: route %s: %s" % (NAME, script, error))]
	h.install_saves({"tas_test_bar": save})
	h.hide_level_scripts("l05_bar")		# another script of the game copy for this start zone would run in the route's place
	h.install_appdata_script("srm_timer_bar.ltx", text)
	h.install_test(NAME, h.read_text(os.path.join(h.TESTS_DIR, NAME + ".txt")))
	h.write_config(OVERRIDES, NAME)
	print("NOTE %s route %s with %d zone waits, save %s" % (NAME, script, zones, save), flush=True)
	result = h.run_game(timeout_s=600)
	checks = [c.problem_check(NAME, h.run_problem(result))]
	more, notes = c.bar_checks(c.parse_log(result.log_lines), zones)
	for note in notes:
		print("NOTE %s %s" % (NAME, note), flush=True)
	return checks + [(ok, "%s %s" % (NAME, text)) for ok, text in more]
