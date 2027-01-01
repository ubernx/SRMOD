"""Every way a run of the speedrun timer starts while a take records, reset later (TF-start-fact, design 2026-12-14-srm-demos,
D.5, F.6 rule X2 d), and the two ways a going run passes a load without a new start.

Three games with srm_demos_autorecord 1 and the default termination (a reset ends the take, the next one begins). In the first
the run starts by the load of the harness save, by leaving the menu, by a load on the same level, by quickhardload and by hand
with a split. In the second a run that a load started goes through the level changer of the Bar; the replayer answers the box,
so the timers are paused and go on inside one frame, which X2 must not take for lost time (playtest w2-p35-laned-r2, G1). In the
third a run goes through a hard reload by hand (srm_timer_handreload, run h0), which sets IGT back and leaves RTA alone.
In every take the RTA of the timer events must agree with QPC since the run's zero: a START fact that holds the QPC of the
start frame instead is off by the length of the load. Recording begins with the process here, so the same takes show that
the file ledger gives every archive its own index (rule X10: no finding).
Run it without builds beside it: on a busy machine the writer gets no processor for seconds (a take that the
quit leaves without an END), and the reload by hand comes later than the second in which the timer takes it for one.

Environment: TAS_RENDERERS, its first entry (default renderer_r1).
"""
import os
import re

NAME = "srm_demo_timer_start"
SAVE = "tas_test_srmts"
BAR = "tasdev_bar_south"
WAYS = ("load", "menu left", "load on the same level", "quickhardload", "by hand, with a split")
LOADED = ["@wait_frames 5", "@wait_level", "@wait_ms 2000"]


def starts(c):
	return ["@timeout 300", "@wait_menu", "@wait_frames 60", c.load_line(c.SAVE), "@wait_level", "@wait_ms 2000", "timer_reset",
		"main_menu on", "@wait_ms 500", "timer_reset", "@wait_ms 700", "main_menu off", "@wait_ms 2000", "timer_reset",
		"save " + SAVE, "@wait_ms 1000", "load " + SAVE] + LOADED + ["timer_reset", "quickhardload " + SAVE] + LOADED + ["timer_reset",
		"timer_start_split", "@wait_ms 1500", "timer_start_split", "@wait_ms 700", "timer_reset", "@wait_ms 1500", "@flush", "quit"]


def change(hand):
	# No @wait_script: at a few frames per second the level change ends the program before that line begins to wait. The level
	# changers come due by the clock, so the wait behind the move is one of time.
	return ["@timeout 300", "@wait_menu", "@wait_frames 60", hand.LOADBAR, "@wait_level", "@wait_ms 2000", "@same_frame 2", "tas_replayer 1",
		'tas_replayer_exec "waitPH(30000);"', "@wait_frames 3", "@move_to " + hand.CHANGER_POINT, "@wait_ms 4000", "@wait_frames 5",
		"@wait_level", "tas_replayer 0", "@wait_ms 3000", "timer_reset", "@wait_ms 1500", "@flush", "quit"]


def hand_reload(hand):
	lines = hand.text_hand(0, False)
	behind = len(lines) - lines[::-1].index("@wait_ms 2000")
	return lines[:behind] + ["timer_reset", "@wait_ms 1500", "@flush", "quit"]


def one_game(h, c, label, lines, ways, **config):
	"""Plays a game whose runs start in the given ways, one take each; returns the checks, the takes and the log lines."""
	values = c.base_config(renderer=os.environ.get("TAS_RENDERERS", "renderer_r1").split(",")[0], srm_timer="on",
		srm_demos_autorecord="1", srm_demos_keep_unsaved="20", **config)
	result = c.play(h, label, lines, values, flags=("-tas_test",))
	checks = [c.ran(h, result, label)]
	files = c.demo_files(h)
	runs = []
	for name, take, report in c.describe(h, label, files):
		found = c.findings(report)
		checks.append((c.sound(take, report) and not found, "%s: take %d, ended by %s, timer events %s: verifier %s, findings: %s"
			% (label, take.ordinal, take.reason(), take.timer_kinds, report.get("File"), "; ".join(found) or "none")))
		if c.TIMER_START in take.timer_kinds:
			runs.append((take, c.rule_lines(h, files[name], "X2")))
	checks.append((len(runs) == len(ways), "%s: %d takes with the start of a run, %d expected" % (label, len(runs), len(ways))))
	for way, (take, x2) in zip(ways, runs):
		match = next(filter(None, (re.search(r"and (\d+) timer events agree with QPC", text) for kind, text in x2 if kind == "pass")), None)
		checks.append((take.timer_kinds[-1] == c.TIMER_RESET and match and int(match.group(1)) >= len(take.timer_kinds) - 1 >= 1,
			"run started by: %s, events %s: X2 %s" % (way, take.timer_kinds, "; ".join("%s %s" % line for line in x2))))
	c.set_aside(h, label)
	return checks, [take for take, _ in runs], result.log_lines


def run(h, options):
	c, hand = h.scenario_helper("srm_demo_common"), h.scenario_helper("srm_timer_handreload")
	c.set_aside(h, "left_before_" + NAME)
	h.install_saves({c.SAVE: c.SAVE_FROM, hand.BAR_SAVE: BAR, hand.SAVE: BAR})
	for level in ("l01_escape", "l05_bar", "l02_garbage"):
		h.hide_level_scripts(level)
	checks = one_game(h, c, NAME, starts(c), WAYS)[0]
	for extension in (".sav", ".dds"):
		h.remove_file(os.path.join(h.saves_dir(), SAVE + extension))

	replayer = {"tas_lockstep_auto": "0", "tas_replayer_saveloaded_default": "0"}
	more, runs, _ = one_game(h, c, NAME + "_change", change(hand), ("load, then a level change",), **replayer)
	checks += more + [(len(runs) == 1 and c.TIMER_SPLIT in runs[0].timer_kinds, "the run went through the level change (a split)")]

	# The hard reload by hand needs the quick save of the private folder: one from earlier is put back.
	quick = [os.path.join(h.saves_dir(), hand.QUICK + extension) for extension in (".sav", ".dds")]
	kept = [path for path in quick if os.path.exists(path)]
	for path in kept:
		os.replace(path, path + ".srmts")
	try:
		more, _, log = one_game(h, c, NAME + "_hand", hand_reload(hand), ("load, then a hard reload by hand",), srm_timer_log="1", **replayer)
	finally:
		for path in quick:
			h.remove_file(path)
		for path in kept:
			os.replace(path + ".srmts", path)
	return checks + more + [(any(line.startswith("[srm_timer] hand_reload confirm") for line in log), "the timer took the reload for one by hand")]
