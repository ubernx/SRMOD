"""The baseline with the user's own level script and settings, on a second save.

The Bar fixture (bar_fixture: the user's barlift.ltx, bytes unchanged) is installed in the
private script root as tas_test_bl_bar.ltx, and its save tas_barstrafed (the user's, at the
Bar's southern arrival point, level l05_bar) is copied into the private saves folder under
its own name. With tas_replayer_level_scripts 1 the fixture autostarts after each load of
tas_barstrafed (tools/tas_tests/baseline_bar.txt); the other active level scripts of
l05_bar in the config folder are switched off for the run by overrides in the private
script root (h.hide_level_scripts). The strafebot is on, as in the user's own configuration,
with the margins of the fixture's verification (bar_fixture.VALUES): the scenario has to
reproduce what the user's replay does.

The test file does not wait for the script's end: with the strafebot on the script runs
longer than a wait may last. It stops every script 2000 frames (lockstep ticks) after it
started, so all traces have the same length, and logs "bar script stopped" each time.

Seven checks per autostart mode, two game starts each, prefixed "bar early=<mode>": the four
of the baseline, without the count of finished scripts (the test stops them itself),
"every trace <RECORDS> records": all six traces of the mode end with that record count, so
every script really ran for its 2000 ticks before it was stopped, and "full == quick1 with
health and power" for each run: the test driver's "@conditions" files (one line per tick with
the actor's health, power and the game time the condition update reads) of the full load and
of the first same-level load are equal line for line. The trace does not carry the actor's
conditions; on this save health is below full, so a load that loses or gains game time
against another shows in its health (fix round 2 of plan 1 Task 9).
--early chooses the modes; the default is 1, the early autostart the user plays with.
"""
import os

NAME = "baseline_bar"
ORDER = 20

TRACES = ("bar_full", "bar_quick1", "bar_quick2")
CONDITIONS = tuple(name + "_cond" for name in TRACES)

# What 2000 ticks give. The trace begins with the script and records every tick from the
# script's first one: the tick on which "@wait_script_start" sees the script running (the
# script starts in the replayer's part of the frame, before the driver's), the 2000 ticks of
# "@wait_frames 2000" (the frame that reads the directive counts), and the tick on which the
# driver executes "tas_replayer_stop" (the trace has recorded that tick before the driver
# runs in the frame). 1 + 2000 + 1. Measured with the Bar fixture on 2026-11-22 (the route
# ends at tick 2199, after the stop).
RECORDS = 2002


def records_check(h, prefix, label):
	"""(ok, text): every trace of both runs of a mode has RECORDS records."""
	counts = []
	for run in (1, 2):
		for name in TRACES:
			counts.append(("run%d %s" % (run, name), h.trace_records(h.kept_trace_path(name, "%s_run%d" % (label, run)))))
	text = "%severy trace %d records" % (prefix, RECORDS)
	wrong = ["%s %s" % (name, "no trace" if count is None else count) for name, count in counts if count != RECORDS]
	return (not wrong, text if not wrong else "%s: %s" % (text, ", ".join(wrong)))


def read_conditions(path):
	"""The record lines of an "@conditions" file and its closing record count, or (None, None)."""
	if not os.path.isfile(path):
		return None, None
	lines, end = [], None
	with open(path, "r", encoding="ascii", errors="replace") as f:
		for line in f.read().splitlines():
			if line.startswith("# end records="):
				end = int(line.split("=", 1)[1].split()[0])
			elif line and not line.startswith("#"):
				lines.append(line)
	return lines, end


def conditions_check(h, prefix, label, run):
	"""(ok, text): the conditions of the full load and of the first same-level load of a run agree on every tick."""
	text = "%sfull(run%d) == quick1(run%d) with health and power" % (prefix, run, run)
	paths = [h.kept_trace_path(name, "%s_run%d" % (label, run)) for name in CONDITIONS[:2]]
	(full, full_end), (quick, quick_end) = [read_conditions(path) for path in paths]
	if full is None or quick is None:
		return False, "%s: no conditions file (%s)" % (text, ", ".join(paths))
	if full_end != len(full) or quick_end != len(quick) or not full:
		return False, "%s: incomplete files (%s of %s, %s of %s records)" % (text, len(full), full_end, len(quick), quick_end)
	for index, (a, b) in enumerate(zip(full, quick)):
		if a != b:
			return False, "%s: first difference at line %d: full '%s' quick1 '%s' (tick health power gtime)" % (text, index + 1, a, b)
	if len(full) != len(quick):
		return False, "%s: %d against %d records" % (text, len(full), len(quick))
	return True, "%s (identical: %d records)" % (text, len(full))


def run(h, options):
	fixture = h.scenario_helper("bar_fixture")
	h.install_appdata_script("tas_test_bl_bar.ltx", fixture.text())
	fixture.install_save(h)
	h.hide_level_scripts("l05_bar")
	h.install_test("baseline_bar", h.read_text(os.path.join(h.TESTS_DIR, "baseline_bar.txt")))
	checks = []
	for early in h.early_modes(options, "1"):
		overrides = {
			"tas_replayer": "1",
			"tas_replayer_level_scripts": "1",
			"tas_replayer_saveloaded_default": "0",
			"tas_replayer_level_scripts_early": early,
			"tas_strafebot": "1",
		}
		overrides.update(fixture.VALUES)
		prefix, label = "bar early=%s " % early, "baseline_bar_early%s" % early
		checks += h.reload_checks(prefix, label, "baseline_bar", overrides, TRACES, finished_line=None, kept=CONDITIONS)
		checks.append(records_check(h, prefix, label))
		for run_index in (1, 2):
			checks.append(conditions_check(h, prefix, label, run_index))
	return checks
