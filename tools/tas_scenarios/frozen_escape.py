"""A frozen run mirrors the main menu on an escape pulse (design
2026-11-25-tas-pulses-keep-prediction, 5; Task 5 of its plan).

The project tas_test_escape (written by this scenario) is a default script on the test base save:
"+forward; waitPH(20); escape; waitMS(300); escape; waitPH(20); -forward; waitPH(5)". The first
escape opens the mirror of the main menu (an unvouching notice, bit 16 = 0x10000, item=escape),
the wait runs on the paused frames, the second escape closes it. A second project, tas_test_escape_ref,
is the same script without the two escapes and the waitMS: "+forward; waitPH(20); waitPH(20);
-forward; waitPH(5)".

One game start (checkpoint interval 10 ticks): the reference project's dump, then the escape
project's dump, every sample of its path, its trace (tas_editor_export_trace), a seek to tick
10 and one to the end (both forward, from the restore of tick 0 made at the open), the dump and the samples again.

Checks:
- the path ends at its end (horizon=end): the escape does not end it.
- the sample of the escape tick (the tick on which the first wait resolved: node 1) has bit 16 with
  item=escape; no other tick has bit 16 or an item.
- that sample has no movement bit (Fwd, Back, strafes: 0xF) in mstate and mstate_wishful, the sample
  before it has the forward bit in both, the next tick's sample has it again in mstate_wishful and the
  one after in both (the actor takes the wish into its own state one tick later, as after any press).
- no tick passes in the menu: the waitMS resolves on the tick after the escape tick (it ran on the
  paused frames), and the path is one tick longer than the reference project's (the tick of the
  first escape is the tick on which the paused frames began, so the next waitPH(20) counts from the
  tick after it, where the reference's second wait counts from the escape tick itself).
- the re-run reproduces every sample line, and prints no "re-run differs" and no checkpoint suspect
  or mismatch line.
"""
import os
import re

NAME = "frozen_escape"
ORDER = 98

PROJECT = "tas_test_escape"
REFERENCE = "tas_test_escape_ref"
TRACE = "esc_pred"
SCRIPT = ("; frozen_escape (tools/tas_scenarios/frozen_escape.py): the main menu mirrored in a frozen run.\n\n"
	"[script_stats]\nscript_type = default\nsave_name = tas_test_base\n\n"
	"[script_event]\n+forward\nwaitPH(20)\nescape\nwaitMS(300)\nescape\nwaitPH(20)\n-forward\nwaitPH(5)\n")
REFERENCE_SCRIPT = ("; frozen_escape (tools/tas_scenarios/frozen_escape.py): the same script without the escapes.\n\n"
	"[script_stats]\nscript_type = default\nsave_name = tas_test_base\n\n"
	"[script_event]\n+forward\nwaitPH(20)\nwaitPH(20)\n-forward\nwaitPH(5)\n")
# The script's part of the path has about 46 ticks (the path adds a 200-tick tail); the first 40 exist for sure and
# hold the escape (at about tick 20).
SAMPLE_TICKS = 40

NOTICE_NOT_RUN = 1 << 16        # eNoticeItemNotRun (TasEdWorld.h)
MOVE_BITS = 0xF                 # mcAnyMove (actor_defs.h): forward, back, left strafe, right strafe
FORWARD = 1                     # mcFwd

TEST = """@log escape begin
@timeout 400
@wait_menu
tas_editor_checkpoint_ticks 10
tas_editor_open %(reference)s
@wait editor edit
@log escape ref begin
tas_editor_dump
@log escape ref end
tas_editor_close
@wait_menu
tas_editor_open %(project)s
@wait editor edit
@log escape first begin
tas_editor_dump
%(samples)s@log escape first end
tas_editor_export_trace %(trace)s
tas_editor_seek 10
@wait editor edit
tas_editor_seek 100000
@wait editor edit
@log escape second begin
tas_editor_dump
%(samples)s@log escape second end
tas_editor_close
@wait_menu
@log escape end
@flush
quit
"""

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=\S+ status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=(-?\d+)$")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=(-?\d+) tick=(-?\d+) text=(.*)$")
SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) .* item=(\S+) notices=([0-9a-f]+)$")
DIFFERS_LINE = re.compile(r"^\[tas_editor\] (warning: re-run differs|checkpoint (suspect(ed|ion)|mismatch))")


def section(lines, label):
	"""The log lines between "[tas_test] escape <label> begin" and its end."""
	out, inside = [], False
	for line in lines:
		if line.startswith("[tas_test] escape %s begin" % label):
			inside = True
		elif line.startswith("[tas_test] escape %s end" % label):
			return out
		elif inside:
			out.append(line)
	return out


def read(lines):
	"""(path match, {node: tick}, {tick: (item, notices)}, [sample lines]) of one dump section."""
	path, nodes, samples, raw = None, {}, {}, []
	for line in lines:
		m = PATH_LINE.match(line)
		if m:
			path = m
		m = NODE_LINE.match(line)
		if m:
			nodes[int(m.group(1))] = int(m.group(3))
		m = SAMPLE_LINE.match(line)
		if m:
			samples[int(m.group(1))] = (m.group(2), int(m.group(3), 16))
			raw.append(line)
	return path, nodes, samples, raw


def read_trace(path):
	"""[(mstate, mstate_wishful)] of a trace, one per record, in order."""
	rows = []
	if os.path.isfile(path):
		with open(path, "r", encoding="ascii", errors="replace") as f:
			for line in f:
				if line.strip() and not line.startswith("#"):
					fields = line.split()
					rows.append((int(fields[11]), int(fields[12])))
	return rows


def run(h, options):
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_appdata_script(PROJECT + ".ltx", SCRIPT)
	h.install_appdata_script(REFERENCE + ".ltx", REFERENCE_SCRIPT)
	samples_text = "".join("tas_editor_sample %d\n" % tick for tick in range(SAMPLE_TICKS))
	h.install_test("frozen_escape", TEST % {"project": PROJECT, "reference": REFERENCE, "samples": samples_text, "trace": TRACE})
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, "frozen_escape")
	h.keep_trace(TRACE, "stale")
	result = h.run_game(420)
	trace = h.keep_trace(TRACE, "frozen_escape")
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	ref_path = read(section(result.log_lines, "ref"))[0]
	path, nodes, samples, raw = read(section(result.log_lines, "first"))
	path2, _, _, raw2 = read(section(result.log_lines, "second"))
	rows = read_trace(trace)
	checks = []

	text = "the path goes on past the escape to its end"
	ok = not problem and path is not None and path.group(3) == "end"
	checks.append((ok, "%s (%s)" % (text, path.group(0)) if ok else "%s: %s" % (text, problem or (path.group(0) if path else "no path line"))))

	text = "the escape tick's sample names the escape, and no other tick has an item"
	tick = nodes.get(1, -1)
	if problem or tick < 1 or len(samples) < SAMPLE_TICKS or tick + 1 >= SAMPLE_TICKS:
		checks.append((False, "%s: %s" % (text, problem or "escape tick %d, %d samples" % (tick, len(samples)))))
	else:
		bad = []
		for t in range(SAMPLE_TICKS):
			item, notices = samples[t]
			if t == tick:
				if item != "escape" or not notices & NOTICE_NOT_RUN:
					bad.append("tick %d: item=%s notices=%x" % (t, item, notices))
			elif item != "-" or notices & NOTICE_NOT_RUN:
				bad.append("tick %d: item=%s notices=%x" % (t, item, notices))
		checks.append((not bad, "%s (escape tick %d)" % (text, tick) if not bad else "%s: %s" % (text, "; ".join(bad))))

	text = "the menu takes the held movement away on the escape tick; the next tick moves again"
	if problem or tick < 1 or len(rows) <= tick + 2:
		checks.append((False, "%s: %s" % (text, problem or "escape tick %d, %d trace rows" % (tick, len(rows)))))
	else:
		before, at, after, later = rows[tick - 1], rows[tick], rows[tick + 1], rows[tick + 2]
		ok = (before[0] & FORWARD and before[1] & FORWARD and not at[0] & MOVE_BITS and not at[1] & MOVE_BITS
			and after[1] & FORWARD and later[0] & FORWARD and later[1] & FORWARD)
		detail = "(mstate, mstate_wishful) before %s, at %s, after %s, then %s" % (before, at, after, later)
		checks.append((bool(ok), "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail)))

	text = "no tick passes in the menu: the wait resolves one tick on, the path is one tick longer than without the escapes"
	ok = (not problem and path is not None and ref_path is not None and tick > 0 and nodes.get(2) == tick + 1
		and int(path.group(1)) == int(ref_path.group(1)) + 1)
	checks.append((ok, "%s (%s ticks against %s; waitMS node tick %s)" % (text, path.group(1), ref_path.group(1), nodes.get(2)) if ok
		else "%s: %s" % (text, problem or "%s ticks against %s; waitMS node tick %s, escape tick %d" % (
			path.group(1) if path else None, ref_path.group(1) if ref_path else None, nodes.get(2), tick))))

	text = "the seeks to tick 10 and to the end reproduce every sample, and nothing differs or mismatches"
	differs = [line for line in result.log_lines if DIFFERS_LINE.match(line)]
	ok = (not problem and path is not None and path2 is not None and path.group(0) == path2.group(0) and raw == raw2
		and len(raw) == SAMPLE_TICKS and not differs)
	checks.append((ok, text if ok else "%s: %s" % (text, problem or differs or "%d and %d sample lines; paths %s / %s" % (
		len(raw), len(raw2), path.group(0) if path else None, path2.group(0) if path2 else None))))
	return checks
