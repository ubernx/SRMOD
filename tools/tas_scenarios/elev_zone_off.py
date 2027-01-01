"""The zone highlight changes nothing (plan 2026-11-24-tas-elevator-zone, Task 2; design 10.3).

One game start on the save elevarea (elev_common: copied as tas_test_elev, the anchor level script marks the end
of a load). Every run is walk1 of elev_lift, 300 frames, from a load of tas_test_elev, with
"tas_editor_dev contactdump 1" before the first load:
	+crouch;+forward;waitPH(60);liftprimer(forward, back);liftbounce(back, 10, 0.02, 0.01);liftexit();waitPH(20);

The mode is the environment variable TAS_ZONE_MODE:
	capture   run "off"; store its trace, its contact dump and the save key as the baseline in
	          <OUT_DIR>/elev_zone_off (baseline_trace.txt, baseline_dump.txt, baseline.json). It was run once on the
	          build before the feature (81d07242, the sources of the merge base); that baseline is tracked in
	          tools/tas_tests/elev_zone.
	baseline  run "off"; it must equal the baseline (trace and contact dump). The baseline is read from
	          <OUT_DIR>/elev_zone_off when all three files are there, else from the tracked copy.
	unset     (full) run "off", then "tas_highlight_elevator_zone on" and run "on", then "cfg_save tas_test_zone_on",
	          "tas_highlight_elevator_zone off", "cfg_save tas_test_zone_off". Checks of baseline, plus: on equals off
	          (trace and contact dump), the command prints its state, the configuration written while on has the
	          line "tas_highlight_elevator_zone 1" and the one written while off has no such line. After the on run
	          (plan Task 9, design 10.3 comparison 2): "tas_editor_dev zonestats" shows path=world with frame_tris > 0,
	          and "tas_editor_dev zone" at the walk's spot (elev_common.start_state: spot, g) shows in=1, so the on run
	          really built and drew the zones with the actor on one.

After the game start it prints "NOTE elev_zone_off: xrGame.dll md5=<hex> mtime=<time>" for <TAS_GAME_ROOT>/bin/xrGame.dll:
the trace header's "# build" line stamps the engine only.

A run engages the lift with at least 20 lift ticks of back (tools/tas_lift_fit.lift_ticks). The contact dump of a
run is the last "[tas_editor] cd " block (between "cd begin" and "cd end") of its log lines (the anchor program
writes one before it); the compared lines are those tools/tas_contact_dump_compare.py compares (keep, norm): joint
contacts, scheduled step lines, eff lines, with the tick t= counted from the dump's first line (the engine's tick
runs on across the loads of one start). A dump comparison with no compared line fails, and so does a run whose log
lines hold fewer than 2 dump blocks (the anchor's and the run's own). A missing baseline, or one whose save key differs
from the current save, fails baseline and full mode before any game start.
"""
import hashlib
import json
import os
import re
import shutil
import subprocess
import time

try:
	from tools import tas_contact_dump_compare, tas_lift_fit
except ImportError:
	import tas_contact_dump_compare
	import tas_lift_fit

NAME = "elev_zone_off"
ORDER = 320

WALK = "+crouch;+forward;waitPH(60);liftprimer(forward, back);liftbounce(back, 10, 0.02, 0.01);liftexit();waitPH(20);"
FRAMES = 300
BACK = 2
MIN_LIFT_TICKS = 20
COMMAND = "tas_highlight_elevator_zone"
CONFIG_ON = "tas_test_zone_on"
CONFIG_OFF = "tas_test_zone_off"
STATS = re.compile(r"^\[tas_editor\] zonestats .* path=(\S+) frame_tris=(\d+) ")
ZONE = re.compile(r"^\[tas_editor\] zone pos=\S+ in=(\d) ")
TRACKED_DIR = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tas_tests", "elev_zone")
BASELINE_FILES = ("baseline.json", "baseline_dump.txt", "baseline_trace.txt")
MIN_DUMPS = 2               # dump blocks in a run's log lines: the anchor program's and the run's own
NO_BASELINE = ("elev_zone_off: no baseline for this save in <OUT_DIR>/elev_zone_off or %s (the tracked baseline was "
	"captured on the build before the feature, 81d07242; that build cannot be made from this branch, so restore the "
	"tracked files from git; a new capture with TAS_ZONE_MODE=capture is only a baseline of the build it runs on)" % TRACKED_DIR)


def out_dir(h):
	return os.path.join(h.OUT_DIR, NAME)


def head_commit(h):
	done = subprocess.run(["git", "rev-parse", "HEAD"], cwd=h.REPO, capture_output=True, text=True)
	return done.stdout.strip() if done.returncode == 0 else None


def baseline_folder(h, tracked_dir=TRACKED_DIR):
	"""<OUT_DIR>/elev_zone_off when it holds all three baseline files, else the tracked copy."""
	folder = out_dir(h)
	if all(os.path.isfile(os.path.join(folder, name)) for name in BASELINE_FILES):
		return folder
	return tracked_dir


def load_baseline(h, key, tracked_dir=TRACKED_DIR):
	"""The baseline's (trace path, dump lines), or None when it is missing or its key is not the save's key. Read from
	<OUT_DIR>/elev_zone_off first, the tracked copy second (baseline_folder)."""
	folder = baseline_folder(h, tracked_dir)
	try:
		with open(os.path.join(folder, "baseline.json"), "r", encoding="ascii") as f:
			meta = json.load(f)
		with open(os.path.join(folder, "baseline_dump.txt"), "r", encoding="latin-1") as f:
			dump = f.read().splitlines()
	except (OSError, ValueError):
		return None
	trace = os.path.join(folder, "baseline_trace.txt")
	if meta.get("key") != key or not os.path.isfile(trace):
		return None
	return trace, dump


def baseline_note(h, tracked_dir=TRACKED_DIR):
	"""The NOTE line of the baseline a comparison reads: its folder and the commit in its baseline.json (after
	a capture the <OUT_DIR> copy wins, and then the comparison is of a build with itself)."""
	folder = baseline_folder(h, tracked_dir)
	try:
		with open(os.path.join(folder, "baseline.json"), "r", encoding="ascii") as f:
			commit = json.load(f).get("commit") or "-"
	except (OSError, ValueError):
		commit = "- (no readable baseline.json)"
	return "NOTE elev_zone_off: baseline folder=%s commit=%s" % (folder, commit)


def run_dump(h, label, log_lines):
	"""The lines of the last contact dump in a run's log lines (also kept in <OUT_DIR>/elev_zone_off/<label>_log.txt);
	None when the lines hold fewer than MIN_DUMPS dump blocks (the anchor's block alone is not the run's dump)."""
	path = os.path.join(out_dir(h), "%s_log.txt" % label)
	with open(path, "w", encoding="latin-1", newline="\n") as f:
		f.write("".join(line + "\n" for line in log_lines))
	dumps = tas_contact_dump_compare.dumps_of(path)
	return dumps[-1] if len(dumps) >= MIN_DUMPS else None


def compared(dump):
	"""The lines of a dump that tas_contact_dump_compare compares (keep, norm), with the tick t= counted from the
	dump's first line: the engine's tick runs on across the loads of one game start, so a later run starts later."""
	base = next((tas_contact_dump_compare.tick(line) for line in dump if tas_contact_dump_compare.tick(line) >= 0), 0)
	return [re.sub(r" t=(\d+) ", lambda m: " t=%d " % (int(m.group(1)) - base), tas_contact_dump_compare.norm(line))
		for line in dump if tas_contact_dump_compare.keep(line)]


def same_dump(a, b):
	"""(ok, why): the compared lines of two dumps are equal; why names the first difference."""
	if not a or not b:
		return False, "no dump (%s, %s)" % ("present" if a else "missing", "present" if b else "missing")
	la, lb = compared(a), compared(b)
	for index, (x, y) in enumerate(zip(la, lb)):
		if x != y:
			return False, "first difference at compared line %d: %r != %r" % (index, x, y)
	if len(la) != len(lb):
		return False, "compared lines %d != %d" % (len(la), len(lb))
	if not la:
		return False, "no compared line in either dump"
	return True, "%d compared lines" % len(la)


def run_game(h, c, full):
	"""One game start: the off run, and in full mode the on run, zonestats and zone at the walk's spot, and the two
	cfg_save lines. Returns (result, traces, logs) as elev_common.run_scripts does."""
	start = c.start_state(h)
	labels = ["off", "on"] if full else ["off"]
	h.install_appdata_script(c.ANCHOR, c.anchor_text(start))
	lines = ["@wait_menu", "tas_editor_dev contactdump 1"]
	for index, label in enumerate(labels):
		h.install_appdata_script("tas_test_elev_%s.ltx" % label, c.script(WALK))
		if label == "on":
			lines.append("%s on" % COMMAND)
		lines += c.run_lines(label, index == 0, FRAMES, None)
	if full:
		(sx, sz), g = start["spot"], start["g"]
		lines += ["@log elev zone after on", "tas_editor_dev zonestats", "tas_editor_dev zone %.4f %.4f %.4f" % (sx, g, sz),
			"cfg_save %s" % CONFIG_ON, "%s off" % COMMAND, "cfg_save %s" % CONFIG_OFF]
	lines += ["@flush", "quit", ""]
	h.install_test(NAME, "\n".join(lines))
	h.write_config(c.config(), NAME)
	for label in labels:
		h.keep_trace("elev_%s" % label, "stale")
	result = h.run_game(120 + 15 * len(labels))
	traces = dict((label, h.keep_trace("elev_%s" % label, NAME)) for label in labels)
	return result, traces, c.logs_by_run(result.log_lines, labels)


def dll_note(h):
	"""The NOTE line of the game DLL the run used."""
	path = os.path.join(h.GAME_ROOT, "bin", "xrGame.dll")
	try:
		with open(path, "rb") as f:
			digest = hashlib.md5(f.read()).hexdigest()
		stamp = time.strftime("%Y-%m-%d %H:%M:%S", time.localtime(os.path.getmtime(path)))
	except OSError as error:
		digest, stamp = "-", "- (%s)" % error
	print("NOTE elev_zone_off: xrGame.dll md5=%s mtime=%s" % (digest, stamp), flush=True)


def drawn_checks(log_lines):
	"""After the on run: zonestats shows the world list with triangles; zone at the walk's spot is in=1."""
	stats = next((STATS.match(line) for line in log_lines if STATS.match(line)), None)
	ok = bool(stats) and stats.group(1) == "world" and int(stats.group(2)) > 0
	text = "elev_zone_off: the on run drew the zones in the world"
	line = next((line for line in log_lines if STATS.match(line)), "no zonestats line")
	checks = [(ok, text if ok else "%s: %s" % (text, line))]
	zone = next((line for line in log_lines if ZONE.match(line)), None)
	ok = bool(zone) and ZONE.match(zone).group(1) == "1"
	text = "elev_zone_off: the walk's spot is in a zone"
	checks.append((ok, text if ok else "%s: %s" % (text, zone or "no zone line")))
	return checks


def lift_check(traces):
	records = tas_lift_fit.load(traces["off"]) if os.path.isfile(traces["off"]) else []
	n = len(tas_lift_fit.lift_ticks(records, key=BACK)) if records else 0
	return n >= MIN_LIFT_TICKS, "elev_zone_off: the lift engaged (off: %d lift ticks)" % n


def config_text(h, name):
	path = os.path.join(h.APPDATA, name + ".ltx")
	return h.read_text(path) if os.path.isfile(path) else None


def run(h, options):
	mode = os.environ.get("TAS_ZONE_MODE", "").strip()
	if mode not in ("", "capture", "baseline"):
		return [(False, "elev_zone_off: TAS_ZONE_MODE=%s is not capture, baseline or unset" % mode)]
	c = h.scenario_helper("elev_common")
	c.install(h)
	key = c._save_key(h)
	baseline = None
	if mode != "capture":
		baseline = load_baseline(h, key)
		if baseline is None:
			return [(False, NO_BASELINE)]
		print(baseline_note(h), flush=True)
	full = mode == ""
	os.makedirs(out_dir(h), exist_ok=True)
	configs = [os.path.join(h.APPDATA, name + ".ltx") for name in (CONFIG_ON, CONFIG_OFF)]
	for path in configs:
		h.remove_file(path)
		if path not in h._added_files:
			h._added_files.append(path)
	result, traces, logs = run_game(h, c, full)
	dll_note(h)
	dumps = dict((label, run_dump(h, label, logs.get(label, []))) for label in traces)
	checks = [lift_check(traces)]

	if mode == "capture":
		problems = []
		if not checks[0][0]:
			problems.append("the lift did not engage")
		if not h.trace_records(traces["off"]):
			problems.append("no closed trace with records")
		if not dumps["off"]:
			problems.append("no contact dump")
		if not problems:
			folder = out_dir(h)
			shutil.copyfile(traces["off"], os.path.join(folder, "baseline_trace.txt"))
			with open(os.path.join(folder, "baseline_dump.txt"), "w", encoding="latin-1", newline="\n") as f:
				f.write("".join(line + "\n" for line in dumps["off"]))
			with open(os.path.join(folder, "baseline.json"), "w", encoding="ascii", newline="\n") as f:
				json.dump({"key": key, "commit": head_commit(h)}, f, indent=1)
		text = "elev_zone_off: baseline stored"
		checks.append((not problems, text if not problems else "%s: not stored, %s" % (text, "; ".join(problems))))
	else:
		trace, dump = baseline
		ok, line = h.identical_traces(trace, traces["off"])
		text = "elev_zone_off: off equals the baseline (trace)"
		checks.append((ok, text if ok else "%s: %s (%s, %s)" % (text, line, trace, traces["off"])))
		ok, why = same_dump(dump, dumps["off"])
		text = "elev_zone_off: off equals the baseline (contact dump)"
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	if full:
		ok, line = h.identical_traces(traces["off"], traces["on"])
		text = "elev_zone_off: on equals off (trace)"
		checks.append((ok, text if ok else "%s: %s (%s, %s)" % (text, line, traces["off"], traces["on"])))
		ok, why = same_dump(dumps["off"], dumps["on"])
		text = "elev_zone_off: on equals off (contact dump)"
		checks.append((ok, text if ok else "%s: %s" % (text, why)))
		states = [state for state in ("on", "off") if any("%s = %s" % (COMMAND, state) in line for line in result.log_lines)]
		text = "elev_zone_off: the command prints its state"
		checks.append((len(states) == 2, text if len(states) == 2 else "%s: printed %s" % (text, states or "nothing")))
		on_text, off_text = config_text(h, CONFIG_ON), config_text(h, CONFIG_OFF)
		ok = on_text is not None and "%s 1" % COMMAND in [line.strip() for line in on_text.splitlines()]
		text = "elev_zone_off: cfg_save while on has the line"
		checks.append((ok, text if ok else "%s: %s" % (text, "no file %s.ltx" % CONFIG_ON if on_text is None else "no line %s 1" % COMMAND)))
		ok = off_text is not None and COMMAND not in off_text
		text = "elev_zone_off: cfg_save while off has no line"
		checks.append((ok, text if ok else "%s: %s" % (text, "no file %s.ltx" % CONFIG_OFF if off_text is None else "the file names %s" % COMMAND)))
		checks += drawn_checks(logs.get("on", []))

	problem = h.run_problem(result)
	missing = [label for label in traces if h.trace_records(traces[label]) is None]
	if missing:
		problem = "; ".join(filter(None, [problem, "no closed trace for %s" % ", ".join(missing)]))
	if problem:
		checks.append((False, "elev_zone_off: run problem: %s" % problem))
	return checks
