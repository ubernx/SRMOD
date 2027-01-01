"""The speedrun timer in plain play: unchanged, and the speedometer (plan 2026-11-19-srm-timer-sync, 5.3).

The replayer and lockstep are off. On the fixture save tas_srm_escape of srm_timer_fixture,
copied as tas_test_srm, one game start runs tools/tas_tests/srm_timer_human.txt: a main-menu
load, dumps h0 and h1 300 frames apart, a same-level load, dump h2 300 frames after it, and,
only with SRM_TIMER_PAUSE_CHECK=1, a pause in the main menu with two dumps 1 s apart (H6).

Checks H1 to H6 and S2 of the plan, in srm_timer_common.human_checks(); NOTE lines carry the
measured numbers and the predicted values, which never fail the run.
"""
import os

NAME = "srm_timer_human"
ORDER = 23

FIXTURE = "tas_srm_escape"

OVERRIDES = {
	"tas_replayer": "0",
	"tas_lockstep": "0",
	"srm_timer_log": "1",
	"srm_speedometer": "1",
}


def blocks(h6_included):
	return ["main", "h6", "end"] if h6_included else ["main", "end"]


def run(h, options):
	c = h.scenario_helper("srm_timer_common")
	try:
		h.install_saves({"tas_test_srm": FIXTURE})
	except FileNotFoundError as error:
		return [(False, "%s: no save %s (%s): run srm_timer_fixture first" % (NAME, FIXTURE, error))]
	h6_included = os.environ.get("SRM_TIMER_PAUSE_CHECK", "") == "1"
	template = h.read_text(os.path.join(h.TESTS_DIR, NAME + ".txt"))
	h.install_test(NAME, c.select_blocks(template, blocks(h6_included)))
	h.write_config(OVERRIDES, NAME)
	result = h.run_game(timeout_s=600)
	checks = [c.problem_check(NAME, h.run_problem(result))]
	ref1 = c.reference_from_files(c.timer_paths(h.GAME_ROOT, h.REPO), h.read_text)
	more, notes = c.human_checks(c.parse_log(result.log_lines), h6_included, ref1)
	for text in notes:
		print("NOTE %s %s" % (NAME, text), flush=True)
	return checks + [(ok, "%s %s" % (NAME, text)) for ok, text in more]
