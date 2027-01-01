"""A frozen run goes through the script's pause as the live world does (design
2026-11-25-tas-pulses-keep-prediction, 4; Task 5 of its plan).

Part (a): the project tas_test_fpause (written by this scenario) is the pause script of live_end:
"+forward; waitPH(20); pause; waitMS(1000); pause; waitPH(20); -forward; waitPH(10)" on the test
base save. One game start (checkpoint interval 10 ticks): open, dump, every sample; a seek to
tick 10 (before the pause) and one to the end (both forward from the restore of tick 0 made at the
open, a re-run across the pause), dump and samples again; "tas_editor_load_text" of the same script
with waitMS(500) in place of waitMS(1000), dump and samples; then a second project, tas_test_fpause_500,
the same script written with waitMS(500), opened fresh, dump and samples.
Checks:
- the prediction runs through the pause to the script's end (horizon=end) with no notice (the
  playhead line's notices word is 0) and no unvouched tick.
- no node of the dump has the tick -1: the tokens inside the pause have ticks.
- the seeks to tick 10 and across the pause to the end reproduce every sample line, and prints no
  "re-run differs" and no checkpoint suspect or mismatch line.
- the edit of the wait re-simulates from the checkpoint before its first changed tick: the line
  "checkpoint restored tick=<t> for text changed_tick=<c>" has t not after c and c at the pause's
  tick (the tick of the first wait, node 1) or the one after it, no "re-run differs" line follows,
  and the path is not STALE and ends at its end.
- the edited path is the fresh path of the edited script: the same hash and every sample line equal.
  waitMS runs on paused frames, so waitMS(500) and waitMS(1000) give the same path: this check only
  covers the restore tick above and a path that is not STALE, not a sample left behind by the old path.

Part (b): in a second game start, "tas_editor_stall_seconds 2" and the project tas_test_fpause_stall
"+forward; waitPH(10); pause; waitPH(5)": the game is paused for good (waitPH never resolves on a
paused game), so the prediction ends at a stall horizon with the reason "the game stays paused".
"""
import os
import re

NAME = "frozen_pause"
ORDER = 99

PROJECT = "tas_test_fpause"
PROJECT_500 = "tas_test_fpause_500"
STALL_PROJECT = "tas_test_fpause_stall"
EDIT_TEXT = "tas_test_fpause_edit.ltx"
HEAD = ("; frozen_pause (tools/tas_scenarios/frozen_pause.py): a script that pauses the game.\n\n"
	"[script_stats]\nscript_type = default\nsave_name = tas_test_base\n\n[script_event]\n")
BODY = "+forward\nwaitPH(20)\npause\nwaitMS(%d)\npause\nwaitPH(20)\n-forward\nwaitPH(10)\n"
STALL_BODY = "+forward\nwaitPH(10)\npause\nwaitPH(5)\n"
# The script's part of the path has about 50 ticks (the path adds a 200-tick tail); the first 50 exist for sure.
SAMPLE_TICKS = 50

TEST = """@log fpause begin
@timeout 400
@wait_menu
tas_editor_checkpoint_ticks 10
tas_editor_open %(project)s
@wait editor edit
@log fpause first begin
tas_editor_dump
%(samples)s@log fpause first end
tas_editor_seek 10
@wait editor edit
tas_editor_seek 100000
@wait editor edit
@log fpause second begin
tas_editor_dump
%(samples)s@log fpause second end
@log fpause edit begin
tas_editor_load_text %(edit)s
@wait editor edit
tas_editor_dump
%(samples)s@log fpause edit end
tas_editor_close
@wait_menu
tas_editor_open %(project_500)s
@wait editor edit
@log fpause fresh begin
tas_editor_dump
%(samples)s@log fpause fresh end
tas_editor_close
@wait_menu
@log fpause end
@flush
quit
"""

STALL_TEST = """@log fpause stall begin
@timeout 200
@wait_menu
tas_editor_stall_seconds 2
tas_editor_open %(project)s
@wait editor edit
@log fpause stall dump begin
tas_editor_dump
@log fpause stall dump end
tas_editor_close
@wait_menu
@log fpause stall end
@flush
quit
"""

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=(\S+) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=(-?\d+)$")
PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=\d+ simulated_to=\d+ notices=([0-9a-f]+) ")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=(-?\d+) tick=(-?\d+) text=(.*)$")
SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) ")
EDIT_LINE = re.compile(r"^\[tas_editor\] checkpoint restored tick=(\d+) for text changed_tick=(\d+)")
DIFFERS_LINE = re.compile(r"^\[tas_editor\] (warning: re-run differs|checkpoint (suspect(ed|ion)|mismatch))")


def section(lines, label):
	"""The log lines between "[tas_test] fpause <label> begin" and its end."""
	out, inside = [], False
	for line in lines:
		if line.startswith("[tas_test] fpause %s begin" % label):
			inside = True
		elif line.startswith("[tas_test] fpause %s end" % label):
			return out
		elif inside:
			out.append(line)
	return out


def read(lines):
	"""(path match, notices word, [node ticks], [sample lines]) of one dump section."""
	path, notices, nodes, raw = None, None, [], []
	for line in lines:
		m = PATH_LINE.match(line)
		if m:
			path = m
		m = PLAYHEAD_LINE.match(line)
		if m:
			notices = int(m.group(1), 16)
		m = NODE_LINE.match(line)
		if m:
			nodes.append(int(m.group(3)))
		if SAMPLE_LINE.match(line):
			raw.append(line)
	return path, notices, nodes, raw


def part_a(h):
	tests = h.appdata_tests_dir()
	h.install_appdata_script(PROJECT + ".ltx", HEAD + BODY % 1000)
	h.install_appdata_script(PROJECT_500 + ".ltx", HEAD + BODY % 500)
	h.install_appdata_file(os.path.join(tests, EDIT_TEXT), HEAD + BODY % 500)
	samples_text = "".join("tas_editor_sample %d\n" % tick for tick in range(SAMPLE_TICKS))
	h.install_test("frozen_pause", TEST % {"project": PROJECT, "project_500": PROJECT_500, "edit": EDIT_TEXT, "samples": samples_text})
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, "frozen_pause")
	result = h.run_game(420)
	for line in result.lines("[tas_editor]"):
		h.note("pause: %s" % line)
	problem = h.run_problem(result)
	path, notices, nodes, raw = read(section(result.log_lines, "first"))
	path2, _, _, raw2 = read(section(result.log_lines, "second"))
	path3, _, _, raw3 = read(section(result.log_lines, "edit"))
	path4, _, _, raw4 = read(section(result.log_lines, "fresh"))
	checks = []

	text = "pause: the prediction runs through the pause to the script's end with no notice"
	ok = (not problem and path is not None and path.group(3) == "PREDICTED" and path.group(4) == "end" and notices == 0
		and int(path.group(7)) == -1)
	checks.append((ok, "%s (%s)" % (text, path.group(0)) if ok else "%s: %s notices %s" % (text, problem or (path.group(0) if path else "no path line"), notices)))

	text = "pause: the tokens inside the pause have ticks"
	ok = not problem and bool(nodes) and all(tick != -1 for tick in nodes)
	checks.append((ok, "%s (node ticks %s)" % (text, nodes) if ok else "%s: %s" % (text, problem or nodes)))

	text = "pause: the seeks to tick 10 and across the pause to the end reproduce every sample"
	# The lines before the edit: the edit's own re-run may legitimately differ from the old path.
	before_edit = []
	for line in result.log_lines:
		if line.startswith("[tas_test] fpause edit begin"):
			break
		before_edit.append(line)
	differs = [line for line in before_edit if DIFFERS_LINE.match(line)]
	ok = (not problem and path is not None and path2 is not None and path.group(2) == path2.group(2) and raw == raw2
		and len(raw) == SAMPLE_TICKS and not differs)
	checks.append((ok, text if ok else "%s: %s" % (text, problem or differs or "%d and %d sample lines; paths %s / %s" % (
		len(raw), len(raw2), path.group(0) if path else None, path2.group(0) if path2 else None))))

	text = "pause: an edit of the wait re-simulates and leaves no stale sample"
	edit_section = section(result.log_lines, "edit")
	restored = [(int(m.group(1)), int(m.group(2))) for m in (EDIT_LINE.match(line) for line in edit_section) if m]
	pause_tick = nodes[1] if len(nodes) > 1 else -1
	edit_differs = [line for line in edit_section if DIFFERS_LINE.match(line)]
	ok = (not problem and path3 is not None and path4 is not None and path3.group(3) != "STALE" and path3.group(4) == "end"
		and path3.group(2) == path4.group(2) and raw3 == raw4 and len(raw3) == SAMPLE_TICKS
		and len(restored) == 1 and restored[0][0] <= restored[0][1] and restored[0][1] in (pause_tick, pause_tick + 1) and not edit_differs)
	detail = "checkpoint restored (tick, changed tick) %s, pause tick %d; edited %s; fresh %s" % (
		restored, pause_tick, path3.group(0) if path3 else None, path4.group(0) if path4 else None)
	checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s; differs %s; %d and %d sample lines" % (
		text, problem or detail, edit_differs, len(raw3), len(raw4))))
	return checks


def part_b(h):
	h.install_appdata_script(STALL_PROJECT + ".ltx", HEAD + STALL_BODY)
	h.install_test("frozen_pause_stall", STALL_TEST % {"project": STALL_PROJECT})
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, "frozen_pause_stall")
	result = h.run_game(240)
	for line in result.lines("[tas_editor]"):
		h.note("stall: %s" % line)
	problem = h.run_problem(result)
	path = read(section(result.log_lines, "stall dump"))[0]
	text = "pause: a script that pauses the game for good ends at a stall horizon"
	ok = not problem and path is not None and path.group(4) == "stall" and path.group(6) == "the game stays paused"
	return [(ok, "%s (%s)" % (text, path.group(0)) if ok else "%s: %s" % (text, problem or (path.group(0) if path else "no path line")))]


def run(h, options):
	h.install_saves({"tas_test_base": "cnpptower"})
	return part_a(h) + part_b(h)
