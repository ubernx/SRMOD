"""The speedrun timer in lockstep: ticks and loads (plan 2026-11-19-srm-timer-sync, 5.3).

The user's configuration (tas_replayer 1, level scripts with the early autostart, the default
script after every load, automatic lockstep paced to real time) on the fixture save
tas_srm_escape of srm_timer_fixture, copied as tas_test_srm. The default script
tools/tas_tests/scripts/srm_timer_main.ltx dumps the timer on its first tick and 100, 500,
600 and 802 ticks later. One game start runs tools/tas_tests/srm_timer_lockstep.txt: a main-menu load,
a same-level load paced, a same-level load unpaced, optionally a load of the user's
save on another level (only when SRM_TIMER_OTHER_SAVE names one; copied as tas_test_other) and back, optionally a pause in lockstep
(left out with SRM_TIMER_NO_PAUSE_CHECK=1), and last the user's situation: a main-menu load
with the replayer on and no script.

Checks L1 to L10 and S1 of the plan, in srm_timer_common.lockstep_checks(); NOTE lines carry the
measured numbers and the predicted values, which never fail the run.
"""
import os

NAME = "srm_timer_lockstep"
ORDER = 22

FIXTURE = "tas_srm_escape"
# The save on another level. The default "none" leaves the block out: the user's Bar save
# (tas_bar_south) crashes the headless game on a machine without a sound device. A save name
# in SRM_TIMER_OTHER_SAVE opts in.
OTHER = os.environ.get("SRM_TIMER_OTHER_SAVE", "none")

OVERRIDES = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "1",
	"tas_replayer_level_scripts_early": "1",
	"tas_replayer_saveloaded_default": "1",
	"tas_lockstep": "0",
	"tas_lockstep_auto": "1",
	"tas_lockstep_realtime": "1",
	"srm_timer_log": "1",
	"srm_speedometer": "1",
}


def blocks(other_installed, pause_included):
	"""The blocks of the template this run keeps."""
	keep = ["main"]
	if other_installed:
		keep.append("other")
	if pause_included:
		keep.append("pause")
	keep.append("last")
	return keep


def run(h, options):
	c = h.scenario_helper("srm_timer_common")
	try:
		h.install_saves({"tas_test_srm": FIXTURE})
	except FileNotFoundError as error:
		return [(False, "%s: no save %s (%s): run srm_timer_fixture first" % (NAME, FIXTURE, error))]
	try:
		if OTHER.lower() == "none":
			raise FileNotFoundError(OTHER)
		h.find_save(OTHER)
		h.install_saves({"tas_test_other": OTHER})
		other_installed = True
	except FileNotFoundError:
		other_installed = False
	pause_included = os.environ.get("SRM_TIMER_NO_PAUSE_CHECK", "") != "1"
	template = h.read_text(os.path.join(h.TESTS_DIR, NAME + ".txt"))
	h.install_test(NAME, c.select_blocks(template, blocks(other_installed, pause_included)))
	h.install_appdata_script("main.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "srm_timer_main.ltx")))
	h.write_config(OVERRIDES, NAME)
	result = h.run_game(timeout_s=600)
	checks = [c.problem_check(NAME, h.run_problem(result))]
	ref1 = c.reference_from_files(c.timer_paths(h.GAME_ROOT, h.REPO), h.read_text)
	more, notes = c.lockstep_checks(c.parse_log(result.log_lines), other_installed, pause_included, ref1)
	for text in notes:
		print("NOTE %s %s" % (NAME, text), flush=True)
	return checks + [(ok, "%s %s" % (NAME, text)) for ok, text in more]
