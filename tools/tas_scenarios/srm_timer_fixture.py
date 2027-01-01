"""The fixture save of the srm_timer scenarios: tas_srm_escape, a new game on Cordon.

When the save exists in the private saves folder, no game is started. Otherwise one game
start makes it: menu, new game, wait for the level, "save tas_srm_escape", "@actor", quit
(tools/tas_tests/srm_timer_fixture.txt). The other scenarios copy it with h.install_saves.
It uses no new engine command, so it also serves as the smoke test of the game copy.
"""
import os

NAME = "srm_timer_fixture"
ORDER = 21

SAVE = "tas_srm_escape"


def run(h, options):
	path = os.path.join(h.saves_dir(), SAVE + ".sav")
	if os.path.isfile(path):
		return [(True, "fixture present: %s (no game started)" % SAVE)]
	h.install_test(NAME, h.read_text(os.path.join(h.TESTS_DIR, NAME + ".txt")))
	h.write_config({"tas_replayer": "0"}, NAME)
	result = h.run_game(timeout_s=600)
	problem = h.run_problem(result)
	checks = [(not problem, "srm_timer_fixture: the run has no problem" if not problem
		else "srm_timer_fixture: the run has a problem: %s" % problem)]
	made = os.path.isfile(path)
	checks.append((made, "srm_timer_fixture: %s.sav exists (%s)" % (SAVE, path) if made
		else "srm_timer_fixture: %s.sav was not made (%s)" % (SAVE, path)))
	actor = [line for line in result.lines("[tas_test]") if line.startswith("[tas_test] actor")]
	checks.append((bool(actor), "srm_timer_fixture: %s" % (actor[-1] if actor else "no '[tas_test] actor' line in the log")))
	return checks
