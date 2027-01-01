"""The older replayer's marker zones come in as gates (plan 3 Task 24, spec 6.6, 12, X17).

Two game starts, the project tools/tas_tests/scripts/tas_test_base.ltx (the session scenarios'
default script on the harness's copy of the cnpptower save, level l12_stancia), the normal start.
- Start 1 opens the project and prints the sample of every tick to 600 ("tas_editor_sample").
- The scenario writes the level's zone file of the older replayer into the private application data,
  $app_data_root$\\tas_markers\\l12stancia.zones.txt, in its old form (a comment line, then one
  "cx, cy, cz | l, h, w, yaw, pitch" per line): three zones of 0.6 by 2 by 0.6 m standing where the
  actor is on ticks 160, 300 and 420 (in the stretch of the trigger airborne() of tick 222, and two in
  the stretch of the timer waitPH(300) of tick 522), and one zone 500 m away from the path. No such file may
  exist before (the scenario does not touch one it did not write); cleanup removes it.
- Start 2 opens the project: dump and hash; "tas_editor_import_markers", Edit; dump, hash, text;
  "tas_editor_undo", Edit; text; the session closes with discard.

Checks:
- "the marker zones come in as gates on their ticks": the import line says zones=4 imported=3 and the
  far zone is skipped as not entered; the dump after it has the script's own nodes with the ticks and
  the kinds of wait they had (a timer that follows a gate gives up the gate's ticks, so its count may be
  smaller) and three more nodes whose waits are the three zones, in the order of the ticks, each resolving
  on the tick on which the sampled path first enters its box (the replayer's test: the sample inside it
  or the movement of the tick through it, 0.001 m of tolerance); the path hash is the one before.
- "the import is one undo step": after one undo the text is the text before the import.
- "the zone file is only read": the file's bytes and time after the run are those the scenario wrote.
"""
import os
import re
import struct

NAME = "import_markers"
ORDER = 98

LEVEL_KEY = "l12stancia"
TICKS = (160, 300, 420)
SAMPLED = 601

SAMPLE_TEST = ("@log import_markers sample begin\n@timeout 240\n@wait_menu\ntas_editor_open tas_test_base\n@wait editor edit\n"
	+ "".join("tas_editor_sample %d\n" % t for t in range(SAMPLED))
	+ "tas_editor_close discard\n@wait_menu\n@log import_markers sample end\n@flush\nquit\n")

IMPORT_TEST = """@log import_markers begin
@timeout 240
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
@log import_markers step before
tas_editor_dump
tas_editor_hash
tas_editor_text
tas_editor_import_markers
@wait editor edit
@log import_markers step imported
tas_editor_dump
tas_editor_hash
tas_editor_text
tas_editor_undo
@wait editor edit
@log import_markers step undone
tas_editor_text
@log import_markers step end
tas_editor_close discard
@wait_menu
@log import_markers end
@flush
quit
"""

SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) pos=([0-9A-F]{8}) ([0-9A-F]{8}) ([0-9A-F]{8}) ")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=(-?\d+) tick=(-?\d+) text=(.*)$")
HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=([0-9A-F]{8})$")
IMPORT_LINE = re.compile(r"^\[tas_editor\] import markers zones=(\d+) imported=(\d+) skipped=(\d+): (.*)$")
SKIPPED_LINE = re.compile(r"^\[tas_editor\] import skipped (.*)$")


def float_of(bits):
	return struct.unpack("<f", struct.pack("<I", int(bits, 16)))[0]


def number(value):
	"""A number as the zone file writes it: three decimals, no trailing zeros."""
	text = "%.3f" % value
	text = text.rstrip("0").rstrip(".")
	return "0" if text in ("-0", "") else text


def enters(positions, center, half):
	"""The first tick whose sample lies in the axis-aligned box or whose movement from the tick before
	crosses it (the slab test of tasg::ZoneSegmentIntersects for a zone without yaw and pitch)."""
	eps = 0.001
	for t in range(1, SAMPLED):
		if t not in positions or t - 1 not in positions:
			continue
		a, b = positions[t - 1], positions[t]
		lo, hi = 0.0, 1.0
		hit = True
		for k in range(3):
			start, delta, extent = a[k] - center[k], b[k] - a[k], half[k] + eps
			if abs(delta) <= 1e-9:
				if abs(start) > extent:
					hit = False
					break
				continue
			t1, t2 = (-extent - start) / delta, (extent - start) / delta
			if t1 > t2:
				t1, t2 = t2, t1
			lo, hi = max(lo, t1), min(hi, t2)
			if lo > hi:
				hit = False
				break
		if hit:
			return t
	return None


def steps(result):
	out, current = {}, None
	for line in result.log_lines:
		if line.startswith("[tas_test] import_markers step "):
			current = line[len("[tas_test] import_markers step "):].strip()
			out[current] = []
		elif current is not None:
			out[current].append(line)
	return out


def nodes(lines):
	return [(int(m.group(1)), int(m.group(3)), m.group(4)) for m in (NODE_LINE.match(l) for l in lines) if m]


def first(lines, pattern):
	for line in lines:
		m = pattern.match(line)
		if m:
			return m
	return None


def text_of(lines):
	return [l for l in lines if l.startswith("[tas_editor] text| ")]


def run(h, options):
	h.install_appdata_script("tas_test_base.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	h.install_saves({"tas_test_base": "cnpptower"})
	config = {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}
	zone_file = os.path.join(h.APPDATA, "tas_markers", LEVEL_KEY + ".zones.txt")
	if os.path.exists(zone_file):
		return [(False, "the marker zones come in as gates on their ticks: %s exists already; the scenario does not touch a zone file it did not write" % zone_file)]

	h.install_test("import_markers_sample", SAMPLE_TEST)
	h.write_config(config, "import_markers_sample")
	sampled = h.run_game(240)
	problem = h.run_problem(sampled)
	positions = dict((int(m.group(1)), (float_of(m.group(2)), float_of(m.group(3)), float_of(m.group(4))))
		for m in (SAMPLE_LINE.match(l) for l in sampled.log_lines) if m)
	missing = [t for t in TICKS if t not in positions]
	if problem or missing:
		text = "the marker zones come in as gates on their ticks"
		return [(False, "%s: the sampling run: %s" % (text, problem or "no sample of ticks %s" % missing))]

	zones, entries = [], []
	for t in TICKS:
		x, y, z = positions[t]
		zones.append("%s, %s, %s | 0.3, 1, 0.3, 0, 0" % (number(x), number(y + 0.9), number(z)))
		entries.append(enters(positions, (float(number(x)), float(number(y + 0.9)), float(number(z))), (0.3, 1.0, 0.3)))
	x, y, z = positions[TICKS[0]]
	zones.append("%s, %s, %s | 0.3, 1, 0.3, 0, 0" % (number(x + 500), number(y + 0.9), number(z)))
	content = "; tas marker zones for level %s\n" % LEVEL_KEY + "".join(line + "\n" for line in zones)
	# The harness removes the file and the tas_markers folder made for it after the scenario (cleanup()).
	h.install_appdata_file(zone_file, content)
	written_time = os.stat(zone_file).st_mtime
	h.note("zone file %s: %s; the sampled path enters them on ticks %s" % (zone_file, zones, entries))

	h.install_test("import_markers", IMPORT_TEST)
	h.write_config(config, "import_markers")
	result = h.run_game(240)
	problem = h.run_problem(result)
	by_step = steps(result)
	before, imported = by_step.get("before", []), by_step.get("imported", [])
	nodes_before, nodes_after = nodes(before), nodes(imported)
	hash_before, hash_after = first(before, HASH_LINE), first(imported, HASH_LINE)
	line = first(result.log_lines, IMPORT_LINE)
	skipped = [m.group(1) for m in (SKIPPED_LINE.match(l) for l in result.log_lines) if m]
	errors = [l for l in result.log_lines if l.startswith("[tas_editor] error")]
	checks = []

	text = "the marker zones come in as gates on their ticks"
	problems = [problem] if problem else []
	problems += errors
	if not line or line.group(1) != "4" or line.group(2) != "3":
		problems.append("import line %s" % (line.group(0) if line else None))
	if not [s for s in skipped if "does not enter it" in s]:
		problems.append("the far zone is not skipped as not entered: %s" % skipped)
	own = [(tick, wait.split("(")[0]) for _, tick, wait in nodes_before]
	kept = [(tick, wait.split("(")[0]) for _, tick, wait in nodes_after if not wait.startswith("zone(")]
	if not own or kept != own:
		problems.append("the script's own nodes %s, after the import %s" % (own, kept))
	gates = [(tick, wait) for _, tick, wait in nodes_after if wait.startswith("zone(")]
	if len(gates) != 3:
		problems.append("gates after the import: %s" % gates)
	else:
		for (tick, wait), made, entry in zip(gates, TICKS, entries):
			if entry is None or tick != entry:
				problems.append("the gate made at tick %d resolves on tick %d, the path enters it on tick %s: %s" % (made, tick, entry, wait))
	if not hash_before or not hash_after or hash_before.groups() != hash_after.groups():
		problems.append("path %s, after the import %s" % (hash_before.groups() if hash_before else None, hash_after.groups() if hash_after else None))
	detail = "%s; gates %s; skipped %s" % (line.group(0)[len("[tas_editor] "):] if line else None, gates, skipped)
	checks.append((not problems, "%s (%s)" % (text, detail) if not problems else "%s: %s" % (text, "; ".join(problems))))

	text = "the import is one undo step"
	undone = text_of(by_step.get("undone", []))
	original = text_of(before)
	ok = not problem and bool(original) and undone == original and text_of(imported) != original
	checks.append((ok, text if ok else "%s: %d text lines before, %d after the undo, equal %s" % (text, len(original), len(undone), undone == original)))

	text = "the zone file is only read"
	now = h.read_text(zone_file) if os.path.exists(zone_file) else None
	ok = now == content and os.stat(zone_file).st_mtime == written_time
	checks.append((ok, text if ok else "%s: the file is %r" % (text, now)))
	return checks
