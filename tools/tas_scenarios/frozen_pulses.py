"""The frozen prediction goes on past pulses and says what it left out (design
2026-11-25-tas-pulses-keep-prediction, 2, 3 and 7; Task 5 of its plan).

The project tas_test_pulses (written by this scenario) is a default script on the test base save:
"+forward; waitPH(10); pistol; waitPH(15); knife; waitPH(15); firemode; waitPH(5); use; waitPH(10);
quickload; waitPH(10); -forward; waitPH(5)". The slot pulses (pistol, knife) run in the frozen world
as they do live: no notice. firemode runs too since the fire and zoom prediction (design
2026-11-27-tas-fire-zoom-prediction, 2 and 7), with no notice and no item;
use and quickload are left out and unvouch the path (bit 16, 0x10000). The wait before each pulse
is a node of the dump (node 1 before pistol, ... node 5 before quickload), and the pulse runs on
the tick on which that wait resolved.

One game start: the checkpoint interval is 10 ticks, open, dump, every sample of the path; a seek
to tick 5 and one to the end (the playhead stands at tick 0 on open, so both go forward, from the
restore of tick 0 made at the open: no checkpoint taken after a pulse is restored) and the dump and
samples again; a seek to tick 5 and "tas_editor_verify" (the live run stops before the quickload).

Checks:
- the path ends at its end (horizon=end): no pulse ends it.
- the samples' notices and items: pistol, knife and firemode ticks carry neither bit 16 nor bit 17
  and no item; the use tick has bit 16 and item=use; the
  quickload tick has bit 16 and item=quickload; no other tick has either bit or an item; the path
  is unvouched from the use tick.
- the re-run to tick 5 and on to the end reproduces every sample line of the first run (items and
  notices included) and prints no "re-run differs" and no checkpoint suspect or mismatch line.
- the verification: the live run stops before the quickload ("live ended: stopped before
  'quickload'"); the verdict is DIFFERS (at or after the use tick) or stays NEVER with the break
  reason "live run stopped before 'quickload' at tick <n>: ...". Which of the two is in the verdict
  progress line (h.note) and in the check's text.
"""
import re

NAME = "frozen_pulses"
ORDER = 97

PROJECT = "tas_test_pulses"
SCRIPT = ("; frozen_pulses (tools/tas_scenarios/frozen_pulses.py): pulses in a frozen run.\n\n"
	"[script_stats]\nscript_type = default\nsave_name = tas_test_base\n\n"
	"[script_event]\n+forward\nwaitPH(10)\npistol\nwaitPH(15)\nknife\nwaitPH(15)\nfiremode\nwaitPH(5)\nuse\n"
	"waitPH(10)\nquickload\nwaitPH(10)\n-forward\nwaitPH(5)\n")
# The script's part of the path has about 71 ticks (the path adds a 200-tick tail); the first 65 exist for sure
# and hold every pulse (the last one at about tick 55).
SAMPLE_TICKS = 65

NOTICE_NOT_RUN = 1 << 16        # eNoticeItemNotRun (TasEdWorld.h)
NOTICE_NO_EFFECT = 1 << 17      # eNoticeItemNoEffect (TasEdWorld.h)
# firemode runs in the frozen world (design 2026-11-27-tas-fire-zoom-prediction, 2 and 7), so it names nothing;
# bit 17 is still checked absent on every tick because no pulse of this script is left out with no effect.
PULSES = (("pistol", 1, None), ("knife", 2, None), ("firemode", 3, None), ("use", 4, NOTICE_NOT_RUN),
	("quickload", 5, NOTICE_NOT_RUN))

TEST = """@log pulses begin
@timeout 400
@wait_menu
tas_editor_checkpoint_ticks 10
tas_editor_open %(project)s
@wait editor edit
@log pulses first begin
tas_editor_dump
%(samples)s@log pulses first end
tas_editor_seek 5
@wait editor edit
tas_editor_seek 100000
@wait editor edit
@log pulses second begin
tas_editor_dump
%(samples)s@log pulses second end
tas_editor_seek 5
@wait editor edit
tas_editor_verify
@wait editor edit
@log pulses verify begin
tas_editor_dump
@log pulses verify end
tas_editor_close
@wait_menu
@log pulses end
@flush
quit
"""

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=\S+ status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=(-?\d+)$")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=(-?\d+) tick=(-?\d+) text=(.*)$")
SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) .* item=(\S+) notices=([0-9a-f]+)$")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
LIVE_STOPPED = re.compile(r"^\[tas_editor\] live ended: stopped before 'quickload' ")
DIFFERS_LINE = re.compile(r"^\[tas_editor\] (warning: re-run differs|checkpoint (suspect(ed|ion)|mismatch))")


def section(lines, label):
	"""The log lines between "[tas_test] pulses <label> begin" and its end."""
	out, inside = [], False
	for line in lines:
		if line.startswith("[tas_test] pulses %s begin" % label):
			inside = True
		elif line.startswith("[tas_test] pulses %s end" % label):
			return out
		elif inside:
			out.append(line)
	return out


def read(lines):
	"""(path match, {node: (tick, text)}, {tick: (item, notices)}, [sample lines]) of one dump section."""
	path, nodes, samples, raw = None, {}, {}, []
	for line in lines:
		m = PATH_LINE.match(line)
		if m:
			path = m
		m = NODE_LINE.match(line)
		if m:
			nodes[int(m.group(1))] = (int(m.group(3)), m.group(4))
		m = SAMPLE_LINE.match(line)
		if m:
			samples[int(m.group(1))] = (m.group(2), int(m.group(3), 16))
			raw.append(line)
	return path, nodes, samples, raw


def run(h, options):
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_appdata_script(PROJECT + ".ltx", SCRIPT)
	samples_text = "".join("tas_editor_sample %d\n" % tick for tick in range(SAMPLE_TICKS))
	h.install_test("frozen_pulses", TEST % {"project": PROJECT, "samples": samples_text})
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
		"tas_editor_verify_pace": "fast",
	}, "frozen_pulses")
	result = h.run_game(420)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	path, nodes, samples, raw = read(section(result.log_lines, "first"))
	path2, _, samples2, raw2 = read(section(result.log_lines, "second"))
	checks = []

	text = "the path goes on past every pulse to its end"
	ok = not problem and path is not None and path.group(3) == "end"
	checks.append((ok, "%s (%s)" % (text, path.group(0)) if ok else "%s: %s" % (text, problem or (path.group(0) if path else "no path line"))))

	# The pulse of each wait runs on the tick on which that wait resolved.
	text = "the samples name what the frozen world left out"
	ticks = {}
	for name, node, bit in PULSES:
		if node in nodes:
			ticks[name] = nodes[node][0]
	if problem or len(ticks) != len(PULSES) or len(samples) < SAMPLE_TICKS:
		checks.append((False, "%s: %s" % (text, problem or "pulse ticks %s, %d samples" % (ticks, len(samples)))))
	else:
		bad = []
		for tick in range(SAMPLE_TICKS):
			item, notices = samples[tick]
			want = None
			for name, node, bit in PULSES:
				if ticks[name] == tick:
					want = (name, bit)
			got_bits = notices & (NOTICE_NOT_RUN | NOTICE_NO_EFFECT)
			if want is None or want[1] is None:
				if got_bits or item != "-":
					bad.append("tick %d: item=%s notices=%x" % (tick, item, notices))
			elif item != want[0] or got_bits != want[1]:
				bad.append("tick %d: item=%s notices=%x, wanted item=%s bit %x" % (tick, item, notices, want[0], want[1]))
		unvouched = int(path.group(6)) if path else -2
		if unvouched != ticks["use"]:
			bad.append("unvouched_from %d, the use tick is %d" % (unvouched, ticks["use"]))
		detail = "pulse ticks %s" % ticks
		checks.append((not bad, "%s (%s)" % (text, detail) if not bad else "%s: %s; %s" % (text, "; ".join(bad), detail)))

	text = "the seeks to tick 5 and to the end reproduce every sample, and nothing differs or mismatches"
	differs = [line for line in result.log_lines if DIFFERS_LINE.match(line)]
	ok = (not problem and path is not None and path2 is not None and path.group(0) == path2.group(0) and raw == raw2
		and len(raw) == SAMPLE_TICKS and not differs)
	checks.append((ok, text if ok else "%s: %s" % (text, problem or differs or "%d and %d sample lines; paths %s / %s" % (
		len(raw), len(raw2), path.group(0) if path else None, path2.group(0) if path2 else None))))

	text = "the live run stops before the quickload and the verdict follows it"
	ended = [line for line in result.log_lines if LIVE_STOPPED.match(line)]
	verify = None
	for line in section(result.log_lines, "verify"):
		m = VERIFY_LINE.match(line)
		if m:
			verify = (m.group(1), int(m.group(2)), m.group(3))
	if problem or not ended or verify is None or "use" not in ticks:
		checks.append((False, "%s: %s" % (text, problem or "ended %s, verify %s" % (ended, verify))))
	else:
		if verify[0] == "DIFFERS":
			ok = verify[1] >= ticks["use"]
		else:
			ok = verify[0] == "NEVER" and verify[2].startswith("live run stopped before 'quickload' at tick ")
		h.note("frozen_pulses verdict: verify=%s verify_tick=%d verify_reason=%s (use tick %d, quickload tick %d)" % (
			verify + (ticks["use"], ticks["quickload"])))
		checks.append((ok, "%s (verify=%s verify_tick=%d verify_reason=%s)" % ((text,) + verify) if ok
			else "%s: verify=%s verify_tick=%d verify_reason=%s" % ((text,) + verify)))
	return checks
