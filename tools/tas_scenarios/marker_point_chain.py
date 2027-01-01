"""Marker points joined in the order they were added, and the marker zone's fill (2026-11-26, tas_marker_point order
rule and batched marker drawing).

One game start on the user's save cordonbox (the trader's bunker box top of l01_escape, C:\\Documents\\Stalker-SHOC\\
savedgames, only read; copied as tas_test_mkchain): the anchor script's start, "tas_replayer_stop", a view script with
pitch(89) (the camera looks straight down at the box top), then:

	none     "tas_marker_remove_all", screenshot mk_none
	points   six points in three close pairs (A B, C D, E F) whose pairs lie far apart, added in the order A to F.
	         The old rule (each point to its nearest other point) drew three short pairs; the order rule draws the
	         polyline A-B-C-D-E-F, with the long diagonals B-C and D-E. Screenshot mk_points
	mid bc   "tas_marker_remove_all" and one point at the middle of B and C: its picture shows where the diagonal B-C
	         passes on the screen. Screenshot mk_mid_bc; the same for D and E (mk_mid_de)
	zone     "tas_marker_remove_all" and one zone beside the feet, screenshot mk_zone

Checks:
- six "added point" lines;
- mk_points differs from mk_none, and around the centre of each mid point's marker (the mean of the pixels its own
  picture turned green) mk_points has pixels turned green: the long segments B-C and D-E are drawn. The old rule drew
  nothing there (the nearest point of B is A, of C is D, and so on);
- mk_zone differs from mk_none by the zone's fill;
- no error line, no run problem.

The marker storage of the harness's private app data is used: "tas_marker_remove_all" there leaves the user's own zone
files alone.
"""
import os

NAME = "marker_point_chain"
ORDER = 330

SOURCE = "cordonbox"
SAVE = "tas_test_mkchain"
ANCHOR = "tas_test_mkchain_anchor.ltx"
VIEW_SCRIPT = "tas_test_mkchain_view"
LEVEL = "l01_escape"
SAVE_POS = (-247.600, -24.373, -135.520)
TOP = -24.3716              # the height of the box top
STEP = "[tas_test] mkchain "
# (label, dx, dz) from the save position, in the order they are added: three pairs 0.1 m apart, the pairs 0.78 m apart.
POINTS = (("A", -0.50, -0.35), ("B", -0.40, -0.35), ("C", -0.05, 0.35), ("D", 0.05, 0.35), ("E", 0.40, -0.35),
	("F", 0.50, -0.35))
MIDS = (("bc", "B", "C"), ("de", "D", "E"))
ZONE = (0.45, 0.10, 0.45, 0.25)    # dx, dy, dz of the centre and the half extent of a cube zone
SHOTS = ("mk_none", "mk_points", "mk_mid_bc", "mk_mid_de", "mk_zone")
CHANNEL = 12                # a pixel differs when one channel differs by more than this
WINDOW = 6                  # half size in pixels at 1280x720 of the square around a mid point that must hold the line
MIN_LINE = 3                # pixels of that square that must differ in mk_points (scaled with the picture's area)
MIN_POINTS = 400            # pixels at 1280x720 that six points and their lines change at least
MIN_ZONE = 1500             # pixels at 1280x720 that the zone's fill and edges change at least


def at(dx, dz, dy=0.0):
	return "%.4f,%.4f,%.4f" % (SAVE_POS[0] + dx, TOP + dy, SAVE_POS[2] + dz)


def point_of(label):
	return next(p for p in POINTS if p[0] == label)


def test_lines():
	lines = ["@timeout 300", "@wait_menu", "@log mkchain load", "start server(%s/single/alife/load) client(localhost)" % SAVE,
		"@wait_script_start", "tas_replayer_stop", "@wait_frames 5",
		"@log mkchain view", "tas_replayer_run %s" % VIEW_SCRIPT, "@wait_script_start", "@wait_frames 30", "tas_replayer_stop",
		"@wait_frames 10",
		"@log mkchain none", "tas_marker_remove_all", "@wait_frames 5", "tas_editor_ui screenshot mk_none", "@wait_frames 5",
		"@log mkchain points"]
	lines += ["tas_marker_point %s" % at(dx, dz) for _, dx, dz in POINTS]
	lines += ["tas_marker_list", "@wait_frames 5", "tas_editor_ui screenshot mk_points", "@wait_frames 5"]
	for name, first, second in MIDS:
		a, b = point_of(first), point_of(second)
		lines += ["@log mkchain mid %s" % name, "tas_marker_remove_all", "tas_marker_point %s" % at((a[1] + b[1]) * 0.5, (a[2] + b[2]) * 0.5),
			"@wait_frames 5", "tas_editor_ui screenshot mk_mid_%s" % name, "@wait_frames 5"]
	dx, dy, dz, half = ZONE
	lines += ["@log mkchain zone", "tas_marker_remove_all", "tas_marker_zone %s|%.2f,%.2f,%.2f,0,0" % (at(dx, dz, dy), half, half, half),
		"@wait_frames 5", "tas_editor_ui screenshot mk_zone", "@wait_frames 5", "tas_marker_remove_all"]
	return lines + ["@log mkchain end", "@flush", "quit", ""]


def differs(a, b, i):
	return abs(a[i] - b[i]) > CHANNEL or abs(a[i + 1] - b[i + 1]) > CHANNEL or abs(a[i + 2] - b[i + 2]) > CHANNEL


def greener(a, b, i):
	"""The pixel of a is the one of b with the green marker colour blended over it: green rose clearly, and more than
	red and blue (light flicker in the bunker changes all three alike)."""
	dr, dg, db = a[i] - b[i], a[i + 1] - b[i + 1], a[i + 2] - b[i + 2]
	return dg > 2 * CHANNEL and dg > dr + CHANNEL and dg > db + CHANNEL


def changed(a, b, region, test=differs):
	"""The pixels of the region (x0, x1, y0, y1) for which test(a, b) holds (by default: a channel differs by more
	than CHANNEL)."""
	x0, x1, y0, y1 = region
	count = 0
	for y in range(max(y0, 0), min(y1, a["height"])):
		ra, rb = a["rows"][y], b["rows"][y]
		for i in range(max(x0, 0) * 3, min(x1, a["width"]) * 3, 3):
			if test(ra, rb, i):
				count += 1
	return count


def centre_of_change(a, b):
	"""(x, y) the mean of the pixels that turned green from b to a, or None when none did."""
	sx = sy = n = 0
	for y in range(a["height"]):
		ra, rb = a["rows"][y], b["rows"][y]
		for i in range(0, a["width"] * 3, 3):
			if greener(ra, rb, i):
				sx += i // 3
				sy += y
				n += 1
	return (sx / n, sy / n) if n else None


def picture_checks(h):
	images = {}
	for shot in SHOTS:
		image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot))
		if image:
			h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % shot))
		images[shot] = image
	missing = [shot for shot in SHOTS if not images[shot]]
	if missing:
		return [(False, "%s: no screenshot %s" % (NAME, ", ".join(missing)))]
	none = images["mk_none"]
	w, hgt = none["width"], none["height"]
	if any((images[s]["width"], images[s]["height"]) != (w, hgt) for s in SHOTS):
		return [(False, "%s: the screenshots differ in size" % NAME)]
	scale = (w * hgt) / (1280.0 * 720.0)
	everything = (0, w, 0, hgt)
	checks = []
	points = changed(images["mk_points"], none, everything)
	zone = changed(images["mk_zone"], none, everything)
	print("NOTE %s: %dx%d: changed(points)=%d changed(zone)=%d" % (NAME, w, hgt, points, zone), flush=True)
	ok = points >= MIN_POINTS * scale
	checks.append((ok, "%s: the points are drawn (%d changed pixels, at least %d)" % (NAME, points, MIN_POINTS * scale)))
	ok = zone >= MIN_ZONE * scale
	checks.append((ok, "%s: the zone's fill is drawn (%d changed pixels, at least %d)" % (NAME, zone, MIN_ZONE * scale)))
	half = max(2, int(round(WINDOW * w / 1280.0)))
	need = max(1, int(round(MIN_LINE * scale)))
	for name, first, second in MIDS:
		centre = centre_of_change(images["mk_mid_%s" % name], none)
		if not centre:
			checks.append((False, "%s: the mid point %s is not in its picture" % (NAME, name)))
			continue
		cx, cy = int(round(centre[0])), int(round(centre[1]))
		line = changed(images["mk_points"], none, (cx - half, cx + half + 1, cy - half, cy + half + 1), greener)
		print("NOTE %s: mid %s at %d,%d: %d changed pixels of mk_points around it" % (NAME, name, cx, cy, line), flush=True)
		ok = line >= need
		checks.append((ok, "%s: the line %s-%s is drawn (%d pixels around its middle, at least %d)" % (NAME, first, second, line, need)))
	return checks


def run(h, options):
	c = h.scenario_helper("elev_common")
	h.install_user_save(SOURCE, SAVE)
	for shot in SHOTS:
		h.remove_file(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot))
	h.install_appdata_script(ANCHOR, c.anchor_text({"level": LEVEL, "pos": list(SAVE_POS)}))
	h.install_appdata_script(VIEW_SCRIPT + ".ltx", c.script("pitch(89.0);waitPH(2);"))
	h.install_test(NAME, "\n".join(test_lines()))
	h.write_config(c.config(), NAME)
	result = h.run_game(300)
	lines = result.log_lines

	added = [line for line in lines if "added point #" in line]
	checks = [(len(added) == len(POINTS) + len(MIDS), "%s: %d added point lines (expected %d)" % (NAME, len(added), len(POINTS) + len(MIDS)))]
	checks += picture_checks(h)
	bad = [line for line in lines if line.startswith("[tas_") and ("error" in line.lower() or "FATAL" in line)]
	checks.append((not bad, "%s: no error line" % NAME if not bad else "%s: error lines: %s" % (NAME, bad[:3])))
	problem = h.run_problem(result)
	checks.append((not problem, "%s: no run problem" % NAME if not problem else "%s: run problem: %s" % (NAME, problem)))
	return checks
