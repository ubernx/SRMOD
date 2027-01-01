"""srm_demos_timer_termination 0, 1 and 2, with auto recording off and on, and srm_demos_savecurrent as a move and as a
snapshot (design 2026-12-14-srm-demos, D.6, L.2 termination).

Both games load the harness save and drive the timer with timer_start_split and timer_reset. srm_demos_autosave_min_s is 3.

Game 1, srm_demos_autorecord 0 (takes in the order they begin):
	0  record 1, timer start; mode 0, reset: it goes on. Start again; mode 1, reset: it ends (TIMER), held, recording is
	   off. savecurrent moves it to demos/t1_mode1.srdm.
	1  mode 2, record 1, a run of 4 s, reset: it ends and is saved under its automatic name.
	2  record 1, a run below 3 s, reset: it ends and stays held.
	3  record 1 (no run); savecurrent t1_short moves take 2, the newest held one; savecurrent t1_snapshot is a snapshot of
	   the running take (SNAPSHOT, the same take id); quit in mode 2: it ends (QUIT) and stays held, for it has no run.
Game 2, srm_demos_autorecord 1:
	0  begins at the process start. Mode 0, reset: it goes on. Mode 1, reset: it ends (TIMER), held, and the next one
	   begins in the same frame.
	1  mode 2, a run of 4 s, reset: ended and saved, the next one begins.
	2  a run below 3 s, reset: ended, held, the next one begins.
	3  savecurrent t2_newest moves take 2, savecurrent t2_older take 0, savecurrent t2_snapshot is a snapshot; quit: held.
Every file verifies. The END of a take names the take that began in the same frame (its id), zero without one.
TAS_RENDERERS, its first entry (default renderer_r1).
"""
import os
import re

NAME = "srm_demo_termination"
NO_TAKE = "0" * 32
AUTOMATIC = re.compile(r"^srm_\d{4}-\d\d-\d\d_\d\d-\d\d-\d\d_[a-z0-9_]+_\d+-\d\d\.srdm$")

WAIT = "@wait_ms 1500"


def look(name):
	return [WAIT, "@log term " + name, "srm_demos_status"]


def timer_run(ms):
	return ["timer_start_split", "@wait_ms %d" % ms, "timer_reset"]


def game_one(c):
	return ["@timeout 120", "@wait_menu", c.load_line(c.SAVE), "@wait_level", "@wait_ms 1000", "timer_reset",
		"srm_demos_timer_termination 0", "srm_demos_record 1", "@wait_ms 500"] + timer_run(1000) + look("mode 0") + [
		"srm_demos_timer_termination 1"] + timer_run(1000) + look("mode 1") + ["srm_demos_savecurrent t1_mode1"] + look("moved") + [
		"srm_demos_timer_termination 2", "srm_demos_record 1", "@wait_ms 500"] + timer_run(4000) + look("mode 2") + [
		"srm_demos_record 1", "@wait_ms 500"] + timer_run(500) + look("mode 2 short") + [
		"srm_demos_record 1", WAIT, "srm_demos_savecurrent t1_short", WAIT, "srm_demos_savecurrent t1_snapshot"] + look("snapshot") + [
		"@log term end", "@flush", "quit"]


def game_two(c):
	return ["@timeout 120", "@wait_menu", "@wait_ms 1000"] + look("start") + ["srm_demos_timer_termination 1", c.load_line(c.SAVE), "@wait_level",
		"@wait_ms 1000", "srm_demos_timer_termination 0", "timer_reset"] + look("mode 0") + ["srm_demos_timer_termination 1"] + timer_run(1000) + \
		look("mode 1") + ["srm_demos_timer_termination 2"] + timer_run(4000) + look("mode 2") + timer_run(500) + look("mode 2 short") + [
		"srm_demos_savecurrent t2_newest", WAIT, "srm_demos_savecurrent t2_older", WAIT, "srm_demos_savecurrent t2_snapshot"] + \
		look("snapshot") + ["@log term end", "@flush", "quit"]


def judge(h, c, checks, label, result, states, expected, links):
	"""states: {section: recording?}; expected: [(file or AUTOMATIC or "_unsaved", END reason)] by ordinal, the snapshot
	last; links: for every ordinal whether its END names the next take. Returns the takes without the snapshot."""
	checks.append(c.ran(h, result, label))
	for name, want in states.items():
		text = c.status(result.log_lines, "term " + name)
		checks.append((bool(text) and text.startswith("recording") == want, "%s, %s: %s (wanted: %s)" % (label, name, text or "no status",
			"recording" if want else "not recording")))
	rows = c.describe(h, label, c.demo_files(h))
	snapshots = [row for row in rows if row[1].reason() == "SNAPSHOT"]
	takes = [row for row in rows if row[1].reason() != "SNAPSHOT"]
	checks.append((len(takes) == len(expected) - 1 and len(snapshots) == 1, "%s: %d takes and %d snapshot: %s" % (label, len(takes),
		len(snapshots), ", ".join("%s (%s)" % (row[0], row[1].reason()) for row in rows))))
	if len(takes) != len(expected) - 1 or len(snapshots) != 1:
		return takes
	for index, (row, (place, reason)) in enumerate(zip(takes + snapshots, expected)):
		name, take, report = row
		fits = name.startswith("_unsaved/") and name.endswith(".srdm") if place == "_unsaved" else bool(AUTOMATIC.match(name)) \
			if place is AUTOMATIC else name == place
		checks.append((fits and take.reason() == reason and c.sound(take, report), "%s: take %d is %s, ended by %s, verifier: %s (wanted: %s, %s)"
			% (label, take.ordinal, name, take.reason(), report.get("File"), "an automatic name" if place is AUTOMATIC else place, reason)))
		if index < len(takes):
			wanted = takes[index + 1][1].take_id if links[index] else NO_TAKE
			checks.append((bool(take.end) and take.end["next_take"] == wanted, "%s: the END of take %d names %s" % (label, take.ordinal,
				"the take that began in the same frame" if links[index] else "no next take")))
	checks.append((snapshots[0][1].take_id == takes[-1][1].take_id, "%s: the snapshot has the id of the running take" % label))
	return takes


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	c.set_aside(h, "left_before_" + NAME)
	h.install_saves({c.SAVE: c.SAVE_FROM})
	checks = []

	renderer = os.environ.get("TAS_RENDERERS", "renderer_r1").split(",")[0]
	one = c.play(h, NAME + "_1", game_one(c), c.base_config(renderer=renderer, srm_demos_autosave_min_s="3"))
	takes = judge(h, c, checks, "autorecord 0", one, {"mode 0": True, "mode 1": False, "moved": False, "mode 2": False, "mode 2 short": False,
		"snapshot": True}, [("t1_mode1.srdm", "TIMER"), (AUTOMATIC, "TIMER"), ("t1_short.srdm", "TIMER"), ("_unsaved", "QUIT"),
		("t1_snapshot.srdm", "SNAPSHOT")], [False] * 4)
	kinds = takes[0][1].timer_kinds if takes else []
	checks.append((kinds == [c.TIMER_START, c.TIMER_RESET] * 2, "autorecord 0: take 0 holds start, reset, start, reset (mode 0 goes on): %s" % kinds))
	c.set_aside(h, NAME + "_1")

	two = c.play(h, NAME + "_2", game_two(c), c.base_config(renderer=renderer, srm_demos_autosave_min_s="3", srm_demos_autorecord="1"))
	judge(h, c, checks, "autorecord 1", two, {"start": True, "mode 0": True, "mode 1": True, "mode 2": True, "mode 2 short": True,
		"snapshot": True}, [("t2_older.srdm", "TIMER"), (AUTOMATIC, "TIMER"), ("t2_newest.srdm", "TIMER"), ("_unsaved", "QUIT"),
		("t2_snapshot.srdm", "SNAPSHOT")], [True, True, True, False])
	c.set_aside(h, NAME + "_2")
	return checks
