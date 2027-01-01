"""Marker points saved per level and read back after a restart, and the distance pills above them (2026-11-28,
<levelkey>.points.txt and TasEdMarkerPills).

Two game starts on the user's save cordonbox (the trader's bunker box top of l01_escape, C:\\Documents\\Stalker-SHOC\\
savedgames, only read; copied as tas_test_mkpersist), each with the anchor script's start, "tas_replayer_stop" and a
view script with pitch(89) (the camera looks straight down at the box top):

	start 1  "tas_marker_remove_all", screenshot mkp_none; four points P1 to P4 whose segments are 0.6 m, 0.8 m and
	         1.0 m long, one zone, "tas_marker_list", screenshot mkp_start1; quit
	         (between the starts: the points file holds the header and the four points in order)
	start 2  "tas_marker_list", screenshots mkp_start2 and (3 frames later) mkp_start2b; P4 (id #5 after the restart)
	         moved by tas_marker_point_change near the screen centre (0.5 m from P3, so its pill reads prev 0.500 m,
	         total 1.900 m), screenshot mkp_moved; "tas_marker_remove_all", screenshot mkp_cleared; quit

Checks:
- start 1: four "added point" lines and one "added zone" line;
- after start 1 <APPDATA>/tas_markers/l01escape.points.txt holds the header line and the four points in chain
  order, each within 1 mm of what was added;
- after start 1 <APPDATA>/tas_markers/l01escape.zones.txt holds the header line and one row
  "x, y, z | a, b, c, d, e" whose numbers are in the shortest round-trip form (no padding zeros, e.g. -24.2716,
  0.15, 0) and read back to the added zone;
- start 2 (before any marker command but the list) lists the same four points in the same order at the same
  coordinates (the log's 3 decimals) and the zone, with the zones file's numbers;
- mkp_start2 differs from mkp_none (the points, lines, pills and zone are drawn after the restart);
- after start 2's "tas_marker_remove_all" the points file holds only the header;
- no error line, no run problem in either start.

The marker storage of the harness's private app data is used; the zones and points files found there before the run
are put back afterwards.
"""
import math
import os
import re

NAME = "marker_point_persist"
ORDER = 332

SOURCE = "cordonbox"
SAVE = "tas_test_mkpersist"
ANCHOR = "tas_test_mkpersist_anchor.ltx"
VIEW_SCRIPT = "tas_test_mkpersist_view"
LEVEL = "l01_escape"
LEVEL_KEY = "l01escape"
SAVE_POS = (-247.600, -24.373, -135.520)
TOP = -24.3716              # the height of the box top
# (label, dx, dz) from the save position in the order they are added: P1-P2 0.6 m, P2-P3 0.8 m, P3-P4 1.0 m.
POINTS = (("P1", -0.50, -0.30), ("P2", 0.10, -0.30), ("P3", 0.10, 0.50), ("P4", -0.70, -0.10))
ZONE = (0.55, 0.10, -0.55, 0.15)    # dx, dy, dz of the centre and the half extent of a cube zone
MOVED_ID = 5                # after the restart the zone is #1 and the points #2 to #5: P4 is #5
MOVED = (-0.20, 0.10)       # P4 moved near the screen centre so its pill is in the picture: 0.5 m from P3
SHOTS = ("mkp_none", "mkp_start1", "mkp_start2", "mkp_start2b", "mkp_moved", "mkp_cleared")
CHANNEL = 12
MIN_DRAWN = 400             # pixels at 1280x720 that the markers change at least
HEADER = "; tas marker points for level %s" % LEVEL_KEY
ZONES_HEADER = "; tas marker zones for level %s" % LEVEL_KEY
ZONE_ROW = re.compile(r"^\s*(\S+), (\S+), (\S+) \| (\S+), (\S+), (\S+), (\S+), (\S+)\s*$")
LIST_ZONE = re.compile(r"zone  #\d+ : (-?[\d.]+), (-?[\d.]+), (-?[\d.]+) \| (-?[\d.]+), (-?[\d.]+), (-?[\d.]+), (-?[\d.]+), (-?[\d.]+)")


def expected_zone():
	dx, dy, dz, half = ZONE
	return position(dx, dz, dy) + (half, half, half, 0.0, 0.0)


def shortest(token):
	"""True when the number text has no padding zeros (the shortest round-trip form, e.g. -24.2716, 0.15, 0)."""
	return not re.search(r"\.\d*0$", token) and not token.endswith(".") and re.fullmatch(r"-?\d+(\.\d+)?(e-?\d+)?", token) is not None


def zones_file_check(text):
	"""(ok, numbers or None, message) for the zones file after start 1: the header and one zone row in shortest form."""
	rows = [r for r in text.splitlines() if r.strip()]
	if not rows or rows[0] != ZONES_HEADER or len(rows) != 2:
		return False, None, "rows %r" % rows
	m = ZONE_ROW.match(rows[1])
	if not m:
		return False, None, "row %r is not 'x, y, z | a, b, c, d, e'" % rows[1]
	tokens = m.groups()
	long_ones = [t for t in tokens if not shortest(t)]
	numbers = tuple(float(t) for t in tokens)
	# float32 storage: the shortest form of the stored float reads back within 1e-4 of the typed number
	if long_ones or not close(numbers, expected_zone(), 1e-4):
		return False, numbers, "row %r: padded %r, numbers %r against %r" % (rows[1], long_ones, numbers, expected_zone())
	return True, numbers, "row %r" % rows[1]


def position(dx, dz, dy=0.0):
	return (SAVE_POS[0] + dx, TOP + dy, SAVE_POS[2] + dz)


def at(dx, dz, dy=0.0):
	return "%.4f,%.4f,%.4f" % position(dx, dz, dy)


def expected_points():
	return [position(dx, dz) for _, dx, dz in POINTS]


def pill_numbers():
	"""[(prev, total)] per point, prev None for the first."""
	out, total, last = [], 0.0, None
	for p in expected_points():
		if last is None:
			out.append((None, 0.0))
		else:
			d = math.dist(p, last)
			total += d
			out.append((d, total))
		last = p
	return out


def view_lines(test_label):
	return ["@timeout 300", "@wait_menu", "@log mkpersist %s load" % test_label,
		"start server(%s/single/alife/load) client(localhost)" % SAVE,
		"@wait_script_start", "tas_replayer_stop", "@wait_frames 5",
		"@log mkpersist view", "tas_replayer_run %s" % VIEW_SCRIPT, "@wait_script_start", "@wait_frames 30",
		"tas_replayer_stop", "@wait_frames 10"]


def first_lines():
	lines = view_lines("first")
	lines += ["@log mkpersist none", "tas_marker_remove_all", "@wait_frames 5", "tas_editor_ui screenshot mkp_none",
		"@wait_frames 5", "@log mkpersist points"]
	lines += ["tas_marker_point %s" % at(dx, dz) for _, dx, dz in POINTS]
	dx, dy, dz, half = ZONE
	lines += ["tas_marker_zone %s|%.2f,%.2f,%.2f,0,0" % (at(dx, dz, dy), half, half, half), "tas_marker_list",
		"@wait_frames 5", "tas_editor_ui screenshot mkp_start1", "@wait_frames 5"]
	return lines + ["@log mkpersist first end", "@flush", "quit", ""]


def second_lines():
	lines = view_lines("second")
	lines += ["@log mkpersist list", "tas_marker_list", "@wait_frames 5", "tas_editor_ui screenshot mkp_start2",
		"@wait_frames 3", "tas_editor_ui screenshot mkp_start2b", "@wait_frames 5",
		"@log mkpersist change", "tas_marker_point_change %d|%s" % (MOVED_ID, at(*MOVED)), "tas_marker_list", "@wait_frames 5",
		"tas_editor_ui screenshot mkp_moved", "@wait_frames 5", "@log mkpersist clear", "tas_marker_remove_all", "@wait_frames 5",
		"tas_editor_ui screenshot mkp_cleared", "@wait_frames 5"]
	return lines + ["@log mkpersist second end", "@flush", "quit", ""]


def differs(a, b, i):
	return abs(a[i] - b[i]) > CHANNEL or abs(a[i + 1] - b[i + 1]) > CHANNEL or abs(a[i + 2] - b[i + 2]) > CHANNEL


def changed(a, b):
	count = 0
	for y in range(a["height"]):
		ra, rb = a["rows"][y], b["rows"][y]
		for i in range(0, a["width"] * 3, 3):
			if differs(ra, rb, i):
				count += 1
	return count


LIST_POINT = re.compile(r"point #(\d+) : (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)")


def listed_points(lines, after):
	"""[(id, (x, y, z))] of the list printed after the log line holding `after`."""
	start = next((i for i, line in enumerate(lines) if after in line), None)
	if start is None:
		return []
	out = []
	for line in lines[start:]:
		if "markers for level" in line and out:
			break
		m = LIST_POINT.search(line)
		if m:
			out.append((int(m.group(1)), tuple(float(m.group(k)) for k in (2, 3, 4))))
		if "trail:" in line:
			break
	return out


def listed_zones(lines, after):
	start = next((i for i, line in enumerate(lines) if after in line), None)
	if start is None:
		return []
	out = []
	for line in lines[start:]:
		if "zone  #" in line:
			out.append(line.strip())
		if "trail:" in line:
			break
	return out


def close(a, b, tol):
	return all(abs(x - y) <= tol for x, y in zip(a, b))


def problems(h, result, label):
	bad = [line for line in result.log_lines if line.startswith("[tas_") and ("error" in line.lower() or "FATAL" in line)]
	checks = [(not bad, "%s %s: no error line" % (NAME, label) if not bad else "%s %s: error lines: %s" % (NAME, label, bad[:3]))]
	problem = h.run_problem(result)
	checks.append((not problem, "%s %s: no run problem" % (NAME, label) if not problem else "%s %s: run problem: %s" % (NAME, label, problem)))
	return checks


def run(h, options):
	c = h.scenario_helper("elev_common")
	markers = os.path.join(h.APPDATA, "tas_markers")
	points_file = os.path.join(markers, LEVEL_KEY + ".points.txt")
	zones_file = os.path.join(markers, LEVEL_KEY + ".zones.txt")
	zones_before = h.read_text(zones_file) if os.path.exists(zones_file) else None
	points_before = h.read_text(points_file) if os.path.exists(points_file) else None
	print("NOTE %s: zones file before: %r; points file before: %r" % (NAME, zones_before, points_before), flush=True)
	for n, (prev, total) in enumerate(pill_numbers()):
		print("NOTE %s: expected pill P%d: %s / total %.3f m" % (NAME, n + 1, "start" if prev is None else "prev %.3f m" % prev, total), flush=True)

	h.install_user_save(SOURCE, SAVE)
	for shot in SHOTS:
		h.remove_file(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot))
	h.install_appdata_script(ANCHOR, c.anchor_text({"level": LEVEL, "pos": list(SAVE_POS)}))
	h.install_appdata_script(VIEW_SCRIPT + ".ltx", c.script("pitch(89.0);waitPH(2);"))
	checks = []
	try:
		h.install_test(NAME, "\n".join(first_lines()))
		h.write_config(c.config(), NAME)
		first = h.run_game(300)
		lines = first.log_lines
		added = [line for line in lines if "added point #" in line]
		zones = [line for line in lines if "added zone #" in line]
		checks.append((len(added) == len(POINTS) and len(zones) == 1,
			"%s start 1: %d added point lines, %d added zone lines (expected %d, 1)" % (NAME, len(added), len(zones), len(POINTS))))
		first_list = listed_points(lines, "mkpersist points")
		for line in lines:
			if "markers for level" in line or "point #" in line or "zone  #" in line or "zone #" in line:
				print("LOG1 " + line, flush=True)
		checks += problems(h, first, "start 1")

		text = h.read_text(points_file) if os.path.exists(points_file) else ""
		print("NOTE %s: points file after start 1:\n%s" % (NAME, text), flush=True)
		rows = [r for r in text.splitlines() if r.strip()]
		ok = bool(rows) and rows[0] == HEADER and len(rows) == len(POINTS) + 1
		if ok:
			for row, want in zip(rows[1:], expected_points()):
				vals = tuple(float(v) for v in row.split(","))
				ok = ok and close(vals, want, 0.001)
		checks.append((ok, "%s: the points file after start 1 holds the header and the %d points in order" % (NAME, len(POINTS))))

		text = h.read_text(zones_file) if os.path.exists(zones_file) else ""
		print("NOTE %s: zones file after start 1:\n%s" % (NAME, text), flush=True)
		ok, zone_numbers, message = zones_file_check(text)
		checks.append((ok, "%s: the zones file after start 1 holds the header and the zone in shortest form (%s)" % (NAME, message)))

		h.install_test(NAME + "_second", "\n".join(second_lines()))
		h.write_config(c.config(), NAME + "_second")
		second = h.run_game(300)
		lines = second.log_lines
		for line in lines:
			if "markers for level" in line or "point #" in line or "zone  #" in line or "removed" in line:
				print("LOG2 " + line, flush=True)
		second_list = listed_points(lines, "mkpersist list")
		second_zones = listed_zones(lines, "mkpersist list")
		ok = len(second_list) == len(POINTS) and [p for _, p in second_list] == [p for _, p in first_list]
		checks.append((ok, "%s start 2: the list holds the same %d points in the same order (%d listed)" % (NAME, len(POINTS), len(second_list))))
		ok = len(second_list) == len(POINTS) and all(close(p, w, 0.0011) for (_, p), w in zip(second_list, expected_points()))
		checks.append((ok, "%s start 2: the listed coordinates are the added ones" % NAME))
		checks.append((len(second_zones) == 1, "%s start 2: the zone is listed (%s)" % (NAME, second_zones)))
		m = LIST_ZONE.search(second_zones[0]) if len(second_zones) == 1 else None
		listed = tuple(float(v) for v in m.groups()) if m else None
		ok = listed is not None and zone_numbers is not None and close(listed, zone_numbers, 0.0006)
		checks.append((ok, "%s start 2: the listed zone has the zones file's numbers (%r, file %r)" % (NAME, listed, zone_numbers)))
		moved = [line for line in lines if "changed point #%d" % MOVED_ID in line]
		checks.append((len(moved) == 1, "%s start 2: tas_marker_point_change moved point #%d (%s)" % (NAME, MOVED_ID, moved)))
		checks += problems(h, second, "start 2")

		text = h.read_text(points_file) if os.path.exists(points_file) else ""
		rows = [r for r in text.splitlines() if r.strip()]
		checks.append((rows == [HEADER], "%s: after tas_marker_remove_all the points file holds only the header (%r)" % (NAME, text)))

		images = {}
		for shot in SHOTS:
			image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot))
			if image:
				h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % shot))
			images[shot] = image
		missing = [s for s in SHOTS if not images[s]]
		if missing:
			checks.append((False, "%s: no screenshot %s" % (NAME, ", ".join(missing))))
		else:
			none = images["mkp_none"]
			scale = (none["width"] * none["height"]) / (1280.0 * 720.0)
			counts = {s: changed(images[s], none) for s in SHOTS[1:]}
			print("NOTE %s: changed pixels against mkp_none: %s; mkp_start2 against mkp_start2b (3 frames later): %d"
				% (NAME, counts, changed(images["mkp_start2"], images["mkp_start2b"])), flush=True)
			checks.append((counts["mkp_start2"] >= MIN_DRAWN * scale,
				"%s: mkp_start2 differs from mkp_none (%d changed pixels, at least %d)" % (NAME, counts["mkp_start2"], MIN_DRAWN * scale)))
	finally:
		if zones_before is None:
			h.remove_file(zones_file)
		else:
			h.write_text(zones_file, zones_before)
		if points_before is None:
			h.remove_file(points_file)
		else:
			h.write_text(points_file, points_before)
	return checks
