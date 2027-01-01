"""The editor host decides what a frame is (Task 6 of plan 1, spec 7.1, 7.4).

The baseline script (tools/tas_tests/scripts/main_base.ltx as main.ltx) autostarts after a
full load of tas_test_cnpp, one game start per run. The test file tools/tas_tests/time_control.txt
is a template: the scenario puts the dev host commands (console "tas_editor_dev") into it.

Runs, each in its own game start:
- plain: no dev host; trace base_full. One per autostart mode.
- ticks: "tas_editor_dev ticks 8" in the menu: every frame of the script is a batch of 8 ticks.
- hold: "tas_editor_dev hold 120" 100 frames after the script started and again 200 frames later.
- cam: "tas_editor_dev cam 0 3 -4" in the menu: every render looks from an offset camera.
- all: ticks 8 and cam 0 3 -4 together, with one hold of 120 frames.
- ticks_early: as ticks, with the early autostart.
- hold_early: early autostart, "tas_editor_dev hold 60" in the frame after the script started,
  which is inside the precache: the engine runs every frame of a precache as a pass frame, and
  the dev host starts its hold frames on the first frame after the precache has ended.

Each trace must be identical to base_full of the plain run of the same build and mode. The
hold check reads the "[tas_editor] dev hold done" lines: two in the hold run and one in the
all run, each with tick_before == tick_after. A comparison also needs the dev host's
"[tas_editor] dev run done" line to show that it acted: tick batches of more than one tick in
the batching runs, renders from the offset camera in the camera runs.
"""
import os
import re

NAME = "time_control"
ORDER = 60

HOLD_LINE = re.compile(r"^\[tas_editor\] dev hold done frames=(\d+) tick_before=(\d+) tick_after=(\d+)$")

HOLD_ACK_LINE = re.compile(r"^\[tas_editor\] dev hold (\d+) precache=(\d+)$")

RUN_DONE_LINE = re.compile(r"^\[tas_editor\] dev run done batches=(\d+) batch_ticks=(\d+) cam_renders=(\d+)$")

START_HOLDS ="@wait_script_start\n@wait_frames 100\ntas_editor_dev hold 120"

RUNS = (
	# (name, early, trace, setup lines, lines while the script plays)
	("plain", "0", "base_full", "", ""),
	("ticks", "0", "tc_ticks", "tas_editor_dev ticks 8", ""),
	("hold", "0", "tc_hold", "", START_HOLDS + "\n@wait_frames 200\ntas_editor_dev hold 120"),
	("cam", "0", "tc_cam", "tas_editor_dev cam 0 3 -4", ""),
	("all", "0", "tc_all", "tas_editor_dev ticks 8\ntas_editor_dev cam 0 3 -4", START_HOLDS),
	("plain_early", "1", "base_full", "", ""),
	("ticks_early", "1", "tc_ticks_early", "tas_editor_dev ticks 8", ""),
	("hold_early", "1", "tc_hold_early", "", "@wait_script_start\ntas_editor_dev hold 60"),
)

# (check name, run, plain run it is compared with)
COMPARISONS = (
	("ticks", "ticks", "plain"),
	("hold", "hold", "plain"),
	("cam", "cam", "plain"),
	("all", "all", "plain"),
	("ticks_early", "ticks_early", "plain_early"),
)


def test_text(template, trace, setup, during):
	text = template.replace("tas_trace TRACE", "tas_trace " + trace)
	text = text.replace(";SETUP", setup or ";")
	return text.replace(";DURING", during or ";")


def hold_lines(result):
	"""(frames, tick_before, tick_after) of every dev hold done line of a run."""
	found = []
	for line in result.lines("[tas_editor] dev hold done"):
		match = HOLD_LINE.match(line)
		found.append(tuple(int(value) for value in match.groups()) if match else None)
	return found


def host_problems(name, result):
	"""What the dev host should have done in a run and did not, from its "dev run done" line.

	A batching run needs batches of more than one tick, a camera run renders from the offset camera.
	"""
	batching = name in ("ticks", "all", "ticks_early")
	camera = name in ("cam", "all")
	if not batching and not camera:
		return []
	lines = [RUN_DONE_LINE.match(line) for line in result.lines("[tas_editor] dev run done")]
	if len(lines) != 1 or not lines[0]:
		return ["%d readable dev run done lines, wanted 1" % len([m for m in lines if m])]
	batches, batch_ticks, cam_renders = (int(value) for value in lines[0].groups())
	problems = []
	if batching and not (batches > 0 and batch_ticks > batches):
		problems.append("no tick batches: batches=%d batch_ticks=%d" % (batches, batch_ticks))
	if camera and cam_renders == 0:
		problems.append("no render from the offset camera")
	return problems


def run(h, options):
	h.install_scripts({"main.ltx": os.path.join(h.TESTS_DIR, "scripts", "main_base.ltx")})
	h.install_saves({"tas_test_cnpp": "cnpptower"})
	template = h.read_text(os.path.join(h.TESTS_DIR, "time_control.txt"))
	results = {}
	traces = {}
	for name, early, trace, setup, during in RUNS:
		test = "time_control_" + name
		h.install_test(test, test_text(template, trace, setup, during))
		h.write_config({
			"tas_replayer": "1",
			"tas_replayer_level_scripts": "0",
			"tas_replayer_saveloaded_default": "1",
			"tas_replayer_level_scripts_early": early,
			"tas_strafebot": "0",
		}, test)
		h.keep_trace(trace, "stale")
		results[name] = h.run_game()
		traces[name] = h.keep_trace(trace, "time_control_" + name)

	checks = []
	for check, name, plain in COMPARISONS:
		text = "time_control " + check
		problems = [p for p in (h.run_problem(results[name]), h.run_problem(results[plain])) if p]
		if not problems and not results[name].lines("[tas_replayer] script finished"):
			problems.append("the script did not finish")
		if not problems and not results[name].lines("[tas_editor] dev "):
			problems.append("the dev host did not take a command")
		if not problems:
			problems += host_problems(name, results[name])
		if problems:
			checks.append((False, "%s: %s" % (text, "; ".join(problems))))
			continue
		ok, line = h.identical_traces(traces[name], traces[plain])
		checks.append((ok, "%s (%s)" % (text, line) if ok else "%s: %s" % (text, line)))

	text = "time_control hold was a hold"
	problems = []
	for name, wanted in (("hold", 2), ("all", 1)):
		lines = hold_lines(results[name])
		if len(lines) != wanted:
			problems.append("%s run: %d of %d dev hold done lines" % (name, len(lines), wanted))
		for index, values in enumerate(lines):
			if values is None:
				problems.append("%s run: line %d unreadable" % (name, index + 1))
			elif values[0] != 120 or values[1] != values[2]:
				problems.append("%s run: line %d frames=%d tick_before=%d tick_after=%d" % ((name, index + 1) + values))
	checks.append((not problems, text if not problems else "%s: %s" % (text, "; ".join(problems))))

	# A hold issued while the precache counts: the trace is the plain one, the command came inside
	# the precache, and the hold froze the tick (it began after the precache).
	text = "time_control hold during precache"
	problems = [p for p in (h.run_problem(results["hold_early"]), h.run_problem(results["plain_early"])) if p]
	if not problems and not results["hold_early"].lines("[tas_replayer] script finished"):
		problems.append("the script did not finish")
	if not problems:
		acks = [HOLD_ACK_LINE.match(line) for line in results["hold_early"].lines("[tas_editor] dev hold ")
			if "dev hold done" not in line]
		if len(acks) != 1 or not acks[0]:
			problems.append("%d readable dev hold acknowledgements, wanted 1" % len([m for m in acks if m]))
		elif int(acks[0].group(2)) == 0:
			problems.append("the hold was issued after the precache (precache=0)")
		lines = hold_lines(results["hold_early"])
		if len(lines) != 1 or lines[0] is None:
			problems.append("%d readable dev hold done lines, wanted 1" % len([v for v in lines if v]))
		elif lines[0][0] != 60 or lines[0][1] != lines[0][2]:
			problems.append("frames=%d tick_before=%d tick_after=%d" % lines[0])
	if not problems:
		ok, line = h.identical_traces(traces["hold_early"], traces["plain_early"])
		if not ok:
			problems.append(line)
		else:
			text = "%s (%s)" % (text, line)
	checks.append((not problems, text if not problems else "%s: %s" % (text, "; ".join(problems))))
	return checks
