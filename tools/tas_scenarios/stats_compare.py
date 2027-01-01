"""Statistics, splits and the comparison of two projects in the editing session (Task 8 of plan 3,
spec 13, X14, X15).

Projects in the private application-data script root, all for l05_bar:
- tas_test_sc_bar: the Bar fixture (bar_fixture: the user's barlift.ltx, bytes unchanged), save_name
  tas_barstrafed, the user's save copied under its own name (bar_fixture.install_save);
- tas_test_sc_var: derived, the fixture without its [editor] section and its last "waitPH(80)" made
  "waitPH(100)": the splits stay equal, the end differs by 20 ticks;
- tas_test_sc_moved: derived, the fixture without its [editor] section, its start_zone line a zone that
  covers the level and its save_name line tas_test_sc_moved: tas_barstrafed with the actor 1 m further along
  x (another start).
The other active level scripts of l05_bar in the config folder are switched off for the run by overrides in
the private script root (h.hide_level_scripts).

Game 1: open tas_test_sc_moved, close (the path cache is written at the close); open
tas_test_sc_var, save without an edit (the file keeps its bytes, the cache is written once the
path is settled), close; open tas_test_sc_bar, dump, "tas_editor_stats summary", "jumps", "nodes", close.
The scenario then reads the path cache of tas_test_sc_bar and puts two splits across its route (at
a third and two thirds of its ticks, turned along the route) and two reference points into game 2
(tools/tas_tests/stats_compare.txt): open tas_test_sc_bar, the two splits and points, save, dump,
"tas_editor_stats summary", "tas_editor_compare tas_test_sc_var", "tas_editor_compare
tas_test_sc_moved", "tas_editor_snapshot", "tas_editor_compare snapshot_1", "tas_editor_compare
off", close.

Checks: "statistics printed" (the summary's ticks equal the dump's, at least 10 jumps longer than 2 m and
none shorter but the last, the lift at the end of the route (0.083 m in play test P3), a node line per node
of the dump, and in game 2 both splits crossed); "path cache and
start hash stored" (the caches of the three projects exist with this build's header; the start hash
of bar and var, which start from the same save, is equal and that of moved differs; start_hash is in
[editor] of tas_test_sc_bar, whose save has edits, and equals its cache's; the unedited save of
tas_test_sc_var left its file byte-equal and without start_hash); "compare by splits" (one line per
split with both times and their difference, and the end; the snapshot against the path itself
differs by 0 everywhere); "different starts refused" (the compare with tas_test_sc_moved says
"These two paths start from different states").
"""
import importlib.util
import math
import os
import re
import struct

# The save rewriter of project_status.py, loaded from its file as the harness loads scenarios.
_spec = importlib.util.spec_from_file_location("tas_scenario_project_status_helpers", os.path.join(os.path.dirname(os.path.abspath(__file__)), "project_status.py"))
project_status = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(project_status)

NAME = "stats_compare"
ORDER = 131

FIRST_TEST = """@log stats_compare first begin
@timeout 540
@wait_menu
tas_editor_open tas_test_sc_moved
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
tas_editor_open tas_test_sc_var
@wait editor edit
tas_editor_save
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
tas_editor_open tas_test_sc_bar
@wait editor edit
tas_editor_dump
tas_editor_stats summary
tas_editor_stats jumps
tas_editor_stats nodes
tas_editor_close
@wait_menu
@log stats_compare first end
@flush
quit
"""

EVERYWHERE = "zone(0, 0, 0 | 5000, 5000, 5000, 0, 0)"
CACHE_MAGIC = b"TASPATH\x00"
CACHE_HEADER = struct.Struct("<IIIfIIIIi")        # version 4 (Task 22 of plan 2): finish_tick after sample_used
SAMPLE_SIZE = 112

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) ")
NODE_DUMP = re.compile(r"^\[tas_editor\] node (\d+) token=")
SUMMARY = re.compile(r"^\[tas_editor\] stats summary ticks=(\d+) seconds=(\S+) length=(\S+) average=(\S+) top=(\S+) jumps=(\d+) air=(\S+) ")
JUMP = re.compile(r"^\[tas_editor\] stats jump (\d+) takeoff=(\d+) landing=(\d+) length=(\S+) ")
NODE = re.compile(r"^\[tas_editor\] stats node (\d+) tick=(-?\d+) ")
SPLIT = re.compile(r"^\[tas_editor\] stats split (\d+) tick=(-?\d+) seconds=(\S+)$")
COMPARE_WITH = re.compile(r"^\[tas_editor\] compare with (\S+) ")
COMPARE_ROW = re.compile(r"^\[tas_editor\] compare (split \d+|end) this=(\S+) other=(\S+) delta=(\S+)$")
START_HASH = re.compile(r"^\s*start_hash\s*=\s*([0-9A-Fa-f]{8})\s*$", re.M)


def var_text(fixture):
	"""Derived from the fixture: without its [editor] section, the last waitPH(80) made waitPH(100)."""
	text = fixture.without_editor(fixture.text())
	at = text.rindex("waitPH(80)")
	return text[:at] + "waitPH(100)" + text[at + len("waitPH(80)"):]


def moved_text(fixture):
	"""Derived from the fixture: without its [editor] section, the start zone EVERYWHERE and the save
	tas_test_sc_moved (the two lines replaced, each keeping its line end)."""
	lines = fixture.without_editor(fixture.text()).splitlines(True)
	for index, line in enumerate(lines):
		ending = line[len(line.rstrip("\r\n")):]
		key = line.split("=", 1)[0].strip().lower()
		if key == "start_zone":
			lines[index] = "start_zone = %s%s" % (EVERYWHERE, ending)
		elif key == "save_name":
			lines[index] = "save_name = tas_test_sc_moved%s" % ending
	return "".join(lines)


def script_path(h, key):
	return os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")


def install_script(h, key, text):
	target = script_path(h, key)
	h.make_dirs(os.path.dirname(target))
	for path in (target, target + ".tmp", target + ".autosave", target + ".path", target + ".path.tmp", target + ".path.old"):
		if path not in h._added_files:
			h._added_files.append(path)
	h.write_text(target, text)


def read_cache(path):
	"""(header tuple, list of (x, y, z, vx, vz)) or (None, reason)."""
	if not os.path.isfile(path):
		return None, "no file"
	with open(path, "rb") as f:
		data = f.read()
	if data[:8] != CACHE_MAGIC or len(data) < 8 + CACHE_HEADER.size:
		return None, "bad magic"
	header = CACHE_HEADER.unpack_from(data, 8)
	count, size = header[4], header[5]
	if size != SAMPLE_SIZE or len(data) != 8 + CACHE_HEADER.size + count * size:
		return None, "length %d for %d samples of %d bytes" % (len(data), count, size)
	samples = []
	for i in range(count):
		at = 8 + CACHE_HEADER.size + i * size
		x, y, z, vx, vy, vz = struct.unpack_from("<6f", data, at + 20)
		samples.append((x, y, z, vx, vz))
	return header, samples


def gate_at(samples, index):
	"""x,y,z,yaw of a split across the route at that sample: yaw as the script measures it (0 along +z,
	positive towards +x), from the movement over a few samples around it."""
	a = samples[max(0, index - 5)]
	b = samples[min(len(samples) - 1, index + 5)]
	yaw = math.degrees(math.atan2(b[0] - a[0], b[2] - a[2]))
	x, y, z = samples[index][:3]
	return "%.3f,%.3f,%.3f,%.1f" % (x, y + 1.0, z, yaw)


def point_at(samples, index):
	x, y, z = samples[index][:3]
	return "%.3f,%.3f,%.3f" % (x, y, z)


def config():
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "1",
		"tas_replayer_saveloaded_default": "0",
		"tas_replayer_level_scripts_early": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
		"tas_editor_verify_on_save": "0",
	}


def stored_start_hash(text):
	m = START_HASH.search(text)
	return int(m.group(1), 16) if m else None


def run(h, options):
	fixture = h.scenario_helper("bar_fixture")
	var = var_text(fixture)
	install_script(h, "tas_test_sc_bar", fixture.text())
	install_script(h, "tas_test_sc_var", var)
	install_script(h, "tas_test_sc_moved", moved_text(fixture))
	h.hide_level_scripts("l05_bar")
	fixture.install_save(h)
	with open(os.path.join(h.saves_dir(), fixture.SAVE + ".sav"), "rb") as f:
		packed = f.read()
	moved = os.path.join(h.saves_dir(), "tas_test_sc_moved.sav")
	if moved not in h._added_files:
		h._added_files.append(moved)
	with open(moved, "wb") as f:
		f.write(project_status.moved_save(packed, 1.0))

	checks = []
	h.install_test("stats_compare_first", FIRST_TEST)
	values = dict(config(), **fixture.VALUES)		# the strafebot margins of the fixture's verification
	h.write_config(values, "stats_compare_first")
	first = h.run_game(600)
	for line in first.lines("[tas_editor]"):
		h.note("first: %s" % line)
	problem = h.run_problem(first)

	# Statistics of game 1: the last dump is tas_test_sc_bar's.
	ticks = [int(PATH_LINE.match(l).group(1)) for l in first.log_lines if PATH_LINE.match(l)]
	summaries = [SUMMARY.match(l) for l in first.log_lines if SUMMARY.match(l)]
	jumps = [JUMP.match(l) for l in first.log_lines if JUMP.match(l)]
	nodes = [NODE.match(l) for l in first.log_lines if NODE.match(l)]
	dump_nodes = []
	for line in first.log_lines:
		if PATH_LINE.match(line):
			dump_nodes = []
		m = NODE_DUMP.match(line)
		if m:
			dump_nodes.append(int(m.group(1)))
	# Every jump but the last is longer than 2 m; the last is the lift at the end of the route.
	short = [m.group(0) for m in jumps[:-1] if float(m.group(4)) <= 2.0]
	long_jumps = [m for m in jumps if float(m.group(4)) > 2.0]
	summary = summaries[0] if summaries else None
	ok = (not problem and summary is not None and len(ticks) == 3 and int(summary.group(1)) == ticks[-1]
		and int(summary.group(6)) == len(jumps) and len(long_jumps) >= 10 and not short
		and len(nodes) == len(dump_nodes) and float(summary.group(2)) > 0 and float(summary.group(3)) > 0)
	detail = "problem %r, dump ticks %s, summary %s, jumps %d, %d longer than 2 m (not longer before the last: %s; last %s), nodes %d of %d" % (
		problem, ticks, summary.group(0) if summary else None, len(jumps), len(long_jumps), short, jumps[-1].group(4) if jumps else None,
		len(nodes), len(dump_nodes))

	header, samples = read_cache(script_path(h, "tas_test_sc_bar") + ".path")
	if header is None or len(samples) < 40:
		checks.append((False, "statistics printed: %s; no usable path cache of tas_test_sc_bar (%s)" % (detail, samples)))
		return checks

	count = len(samples)
	text = h.read_text(os.path.join(h.TESTS_DIR, "stats_compare.txt"))
	text = text.replace("{SPLIT_A}", gate_at(samples, count // 3)).replace("{SPLIT_B}", gate_at(samples, 2 * count // 3))
	text = text.replace("{REF_A}", point_at(samples, count // 4)).replace("{REF_B}", point_at(samples, 3 * count // 4))
	h.install_test("stats_compare", text)
	h.write_config(values, "stats_compare")
	second = h.run_game(600)
	for line in second.lines("[tas_editor]"):
		h.note("second: %s" % line)
	problem2 = h.run_problem(second)

	splits = [SPLIT.match(l) for l in second.log_lines if SPLIT.match(l)]
	crossed = [m for m in splits if int(m.group(2)) >= 0]
	ok = ok and not problem2 and len(crossed) == 2
	checks.append((ok, "statistics printed (%s; game 2 splits %s)" % (detail, [m.group(0) for m in splits]) if ok
		else "statistics printed: %s; game 2 problem %r, splits %s" % (detail, problem2, [m.group(0) for m in splits])))

	# The caches and start_hash.
	caches = {}
	for key in ("tas_test_sc_bar", "tas_test_sc_var", "tas_test_sc_moved"):
		hd, _ = read_cache(script_path(h, key) + ".path")
		caches[key] = hd
	stored = dict((key, stored_start_hash(h.read_text(script_path(h, key)))) for key in ("tas_test_sc_bar", "tas_test_sc_var"))
	var_unchanged = h.read_text(script_path(h, "tas_test_sc_var")) == var
	ok = (all(caches[k] is not None and caches[k][2] != 0 for k in caches)
		and caches["tas_test_sc_bar"][2] == caches["tas_test_sc_var"][2] != caches["tas_test_sc_moved"][2]
		and stored["tas_test_sc_bar"] == caches["tas_test_sc_bar"][2] and stored["tas_test_sc_var"] is None and var_unchanged)
	detail = "cache start hashes %s, stored %s" % (dict((k, "%08X" % v[2] if v else None) for k, v in caches.items()),
		dict((k, "%08X" % v if v is not None else None) for k, v in stored.items()))
	detail += ", unedited save kept var's bytes %s" % var_unchanged
	checks.append((ok, "path cache and start hash stored (%s)" % detail if ok else "path cache and start hash stored: %s" % detail))

	# The comparisons, in the order of the test: var, moved, snapshot_1.
	blocks = []
	for line in second.log_lines:
		m = COMPARE_WITH.match(line)
		if m:
			blocks.append([m.group(1), []])
		elif blocks and (line.startswith("[tas_editor] compare") or line.startswith("[tas_editor] error: ")):
			blocks[-1][1].append(line)
	by_name = dict((name, lines) for name, lines in blocks)
	rows = [COMPARE_ROW.match(l) for l in by_name.get("tas_test_sc_var", []) if COMPARE_ROW.match(l)]
	good = len(rows) == 3 and [r.group(1) for r in rows] == ["split 1", "split 2", "end"]
	for r in rows:
		good = good and abs(float(r.group(2)) - float(r.group(3)) - float(r.group(4))) < 0.002
	good = good and abs(float(rows[-1].group(4))) > 0.001
	snap = [COMPARE_ROW.match(l) for l in by_name.get("snapshot_1", []) if COMPARE_ROW.match(l)]
	good = good and len(snap) == 3 and all(abs(float(r.group(4))) < 0.0005 for r in snap)
	checks.append((good, "compare by splits (%s; snapshot %s)" % ([r.group(0) for r in rows], [r.group(0) for r in snap]) if good
		else "compare by splits: var %s; snapshot %s" % (by_name.get("tas_test_sc_var"), by_name.get("snapshot_1"))))

	moved_lines = by_name.get("tas_test_sc_moved", [])
	good = any(l == "[tas_editor] compare: These two paths start from different states" for l in moved_lines) and not any(COMPARE_ROW.match(l) for l in moved_lines)
	checks.append((good, "different starts refused (%s)" % moved_lines if good else "different starts refused: %s" % moved_lines))
	return checks
