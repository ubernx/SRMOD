"""The replayer's editor interface on a running script (Task 3 of plan 1).

First game start: the baseline script (tools/tas_tests/scripts/main_base.ltx as main.ltx)
autostarts after a full load of tas_test_cnpp with the late autostart. 100 frames after the
level is ready the test file runs "tas_replayer_selftest state" (save, load and save the
execution state again: both saves equal), 50 frames later "tas_replayer_selftest swap"
(compile main.ltx again with TASEdCompileText, no different cell, swap it in), and lets the
script finish. Its trace must have the same records as base_full of the baseline scenario in
the same mode: a state round trip and a swap to the same program must not disturb the run.
Run the baseline scenario first (--early 0); its trace is read from
intermediate/tas_tests/traces/.

Second game start (spec A7): the configuration switches the strafebot on with side 2; the
default script tools/tas_tests/scripts/main_a7.ltx switches it off with side 1 and ends. Then
"tas_replayer_selftest programs" checks the program storage of the editor interface, and an
inline program switches the bot off again and is still waiting when the game quits. The
replayer logs "[tas_replayer] restored <command>" for each value it puts back: two per value,
one at the finish and one at the quit. The configuration file the game writes at exit must
still hold the bot on and side 2.

Only the late autostart is run (--early is ignored): replays are reproducible today only
with it.
"""
import os

NAME = "replayer_api"
ORDER = 40

BASE_OVERRIDES = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "0",
	"tas_replayer_saveloaded_default": "1",
	"tas_replayer_level_scripts_early": "0",
}


def config_value(text, key):
	"""The value of "key value" in a console configuration text, or None."""
	for line in text.replace("\r\n", "\n").split("\n"):
		parts = line.strip().split(None, 1)
		if parts and parts[0] == key:
			return parts[1].strip() if len(parts) > 1 else ""
	return None


def selftest_checks(result, names):
	"""(ok, text) for every selftest name from the "[tas_replayer] selftest <name> ..." lines of a run."""
	checks = []
	lines = result.lines("[tas_replayer] selftest ")
	for name in names:
		found = [line for line in lines if line.startswith("[tas_replayer] selftest %s " % name)]
		if not found:
			checks.append((False, "replayer_api %s: no selftest line in the log" % name))
		elif found[-1] == "[tas_replayer] selftest %s PASS" % name:
			checks.append((True, "replayer_api %s" % name))
		else:
			checks.append((False, "replayer_api %s: %s" % (name, found[-1][len("[tas_replayer] selftest "):])))
	return checks


def run(h, options):
	h.install_saves({"tas_test_cnpp": "cnpptower"})
	checks = []

	# First game start: selftests and the trace.
	h.install_scripts({"main.ltx": os.path.join(h.TESTS_DIR, "scripts", "main_base.ltx")})
	h.install_test("replayer_api", h.read_text(os.path.join(h.TESTS_DIR, "replayer_api.txt")))
	overrides = dict(BASE_OVERRIDES)
	overrides["tas_strafebot"] = "0"
	h.write_config(overrides, "replayer_api")
	h.keep_trace("api_full", "stale")
	result = h.run_game()
	kept = h.keep_trace("api_full", "replayer_api_early0")
	problem = h.run_problem(result)
	checks.append((not problem, "replayer_api driver finished without timeout" + (": " + problem if problem else "")))
	checks += selftest_checks(result, ("state", "swap"))
	baseline = os.path.join(h.OUT_DIR, "traces", "baseline_early0_run1_base_full.txt")
	if not os.path.isfile(baseline):
		checks.append((False, "replayer_api trace == baseline: no baseline trace %s (run baseline --early 0 first)" % baseline))
	else:
		ok, line = h.identical_traces(kept, baseline)
		checks.append((ok, "replayer_api trace == baseline" if ok else "replayer_api trace == baseline: " + line))

	# Second game start: spec A7.
	h.install_scripts({"main.ltx": os.path.join(h.TESTS_DIR, "scripts", "main_a7.ltx")})
	h.install_test("replayer_api_a7", h.read_text(os.path.join(h.TESTS_DIR, "replayer_api_a7.txt")))
	overrides = dict(BASE_OVERRIDES)
	overrides["tas_strafebot"] = "1"
	overrides["tas_strafebot_side"] = "2"
	h.write_config(overrides, "replayer_api_a7")
	result = h.run_game()
	problem = h.run_problem(result)
	if not problem and not result.lines("[tas_replayer] script finished"):
		problem = "the script did not finish"
	checks += selftest_checks(result, ("programs",))
	# Two restores: when main_a7.ltx finishes, and when the game quits while the inline program still waits.
	for name, value in (("tas_strafebot", None), ("tas_strafebot_side", "2")):
		prefix = "[tas_replayer] restored %s " % name
		restored = [line for line in result.lines(prefix) if value is None or line.startswith(prefix + value + " ")]
		checks.append((len(restored) == 2, "replayer_api %s restored at the finish and at the quit" % name if len(restored) == 2
			else "replayer_api %s restored at the finish and at the quit: %d restore lines" % (name, len(restored))))
	checks.append((not problem, "replayer_api a7 driver finished without timeout" + (": " + problem if problem else "")))
	config = os.path.join(h.APPDATA, h.CONFIG_NAME)
	text = h.read_text(config) if os.path.isfile(config) else ""
	bot = config_value(text, "tas_strafebot")
	side = config_value(text, "tas_strafebot_side")
	# The file must be the one the game wrote at exit, not the harness's own (cfg_save logs this line).
	saved = [line for line in result.log_lines if line.startswith("Config-file [") and h.CONFIG_NAME in line and "saved successfully" in line]
	ok = bool(saved) and bot in ("on", "1") and side == "2"
	checks.append((ok, "replayer_api strafebot values restored" if ok
		else "replayer_api strafebot values restored: %s has tas_strafebot %s, tas_strafebot_side %s%s" % (config, bot, side,
			"" if saved else "; the game did not save the configuration at exit")))
	return checks
