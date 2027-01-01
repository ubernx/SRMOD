"""The elevator zone on the red plates of the Duty basement on l05_bar (design 2026-11-26-tas-zone-barplate, plane twins):
the user's save barplate (C:\\Documents\\Stalker-SHOC\\savedgames, only read; copied as tas_test_bplate).

A plate is two exactly flat triangles of materials\\flooring_tile (about 0.72 m square) at the float height C0AE577D, the
same float as the concrete 397265 that runs under it. Inside a plate the wheel gets two vertical face contacts (the concrete
and the tile) and lifts; it stalls on the concrete just outside a plate's outer edge (the tile's tilted edge contact) and
along the plate's diagonal (the partner triangle). The plate of the save is 399088/399089. One game start:

	load      the save, the anchor script's start, "tas_replayer_stop"; "@actor", "tas_editor_dev floor" and "zone" at the
	          actor: the save stands on the plate (tri 397265 or 399089, exact=1)
	view      a script with yaw(0) and pitch(89): the camera looks straight down at the plate, +x to the right of the
	          picture and +z up
	off       "tas_editor_dev zonestats", screenshot bplate_off
	on        "tas_highlight_elevator_zone on", elev_zone_view.FILL_WAIT frames, zonestats, zonebuild, screenshot bplate_on
	off again "tas_highlight_elevator_zone off", 5 frames, zonestats, screenshot bplate_off2
	points    "tas_editor_dev floor" and "zone" at the named spots (MARKED, UNMARKED, CONTROL)
	grid      "tas_editor_dev zone" on a 2 cm grid over the plate (44 by 44 points)
	probes    the rows of ROWS: for each a load, "@move_to" with the feet 30 mm under the plane and 40 frames (the
	          arrival of the probes' start 3), then the tap script with a trace: liftprimer(forward, back, start=<the
	          plane + 0.12>), "floor" and "zone" in the script, back held for 2 ticks

Checks:
- the marked spots (lift places of the probes, 21 cm inside a plate or 1.2 cm inside its outer edge) print in=1 drawn=1;
  the unmarked spots (the stall places 1.4 cm outside an outer edge and 1.2 cm from a diagonal, and the save spot 8.2 cm
  from the diagonal, which lifts but lies inside the diagonal's band, so the band leaves it undrawn: not a stall place)
  print in=0 drawn=0; the control on open concrete prints in=1 drawn=1;
- the grid: no point has drawn=1 with in=0; the numbers of drawn points and of in points on the plate are in their
  ranges; drawn / in on the plate is COVER or more;
- zonestats while on: path=world, every near bucket built; cut= and dropped= are NOTE lines (the emit is nearest bucket
  first, so a cut at this spot is not checked);
- the screenshot with the highlight differs from the one without it over the plate's clean part (away from the diagonal
  band), and the two without it do not;
- the probe rows (elev_zone_cordonbox.judge): a marked row is ENGAGED or ASLEEP (listed, not judged), at least
  MIN_ENGAGED of them are ENGAGED, and each has in=1 drawn=1 on its own zone line; the control row is not ENGAGED and
  has in=0 drawn=0.
"""
import os
import struct

NAME = "elev_zone_barplate"
ORDER = 327

SOURCE = "barplate"
SAVE = "tas_test_bplate"
ANCHOR = "tas_test_bplate_anchor.ltx"
VIEW_SCRIPT = "tas_test_bplate_view"
SCRIPT_PREFIX = "tas_test_bplate_"
COMMAND = "tas_highlight_elevator_zone"
LEVEL = "l05_bar"
SAVE_POS = (219.140, -5.449, 125.347)
PLANE = struct.unpack("<f", struct.pack("<I", 0xC0AE577D))[0]     # -5.448179721832275: the plates and the concrete
PLACED = round(PLANE - 0.030, 4)    # -5.4782: @move_to's height, the feet 30 mm under the plane (the probes' start 3)
ENGAGE = round(PLANE + 0.12, 4)     # -5.3282: liftprimer's start= height
CONCRETE = 397265                   # the concrete under the plates
PLATE_TRIS = (399088, 399089)
# The corners of the plate 399088/399089 in plan (x, z), in order around it; its diagonal runs from the third to the first.
PLATE = ((219.637, 125.620), (219.542, 124.906), (218.829, 125.001), (218.923, 125.714))
SHOTS = ("bplate_off", "bplate_on", "bplate_off2")
# x from, x to, y from, y to (fractions of the picture): a square of about 8 cm around (219.135, 125.485) on 399089, 0.20 m
# from its diagonal and from its outer edge D-A, so 0.14 m or more from both. The picture maps the plane at about 515
# pixels per metre with the save spot near the middle (the plate's outline fitted on bplate_off of the red run); the
# square stays clear of the shadows that the swinging lamp moves between the pictures.
REGION = (0.495, 0.527, 0.386, 0.442)
STEADY = 500                # pixels of the region that may differ between the two pictures without the highlight (cordonbox)
MIN_ENGAGED = 2
COVER = 0.7
# The ranges come from the point rule of the design (an exactly flat upward triangle at the plane's float height that is
# not a copy is skipped where the foot lies strictly inside its plan), computed offline on the l05_bar level.cform for
# the 1297 grid points inside 399088 or 399089: in=1 at the sink e (reach b = 0.10 m) on 715 of them; drawn (the reach
# b + 1 mm, the footprint's grow) on 712. The ranges are about 25 % around them. The old rule gives in=0 on every one.
IN_RANGE = (535, 895)       # grid points with in=1 on the plate (predicted 715)
DRAWN_RANGE = (535, 890)    # grid points with drawn=1 on the plate (predicted 712)
GRID_X = (218.80, 44)
GRID_Z = (124.88, 44)
GRID_STEP = 0.02
STEP = "[tas_test] zone bplate "

# (label, x, z, tile): the rest places of the probes; tile is the plate triangle the spot lies in
# (None: on the concrete only). A spot's zone line may name the tile or the concrete under it (the ray takes either).
MARKED = (("p1_088", 219.3585, 125.1419, 399088), ("p1_113", 219.5085, 125.8619, 399113), ("p1_105", 218.7719, 126.1978, 399105),
	("p1_073", 221.0181, 125.3490, 399073), ("p1_089", 219.1058, 125.4785, 399089), ("p1_087", 218.2598, 125.2071, 399087),
	("in_088", 219.5734, 125.2367, 399088), ("in_112", 219.4165, 126.3762, 399112))
UNMARKED = (("p2_088", 219.6015, 125.2492, None), ("p2_112", 219.4279, 126.4012, None), ("p2_105", 218.6399, 125.9681, None),
	("p2_073", 221.2640, 125.4280, None), ("p3_089", 219.2219, 125.3183, 399089), ("p3_113", 219.3938, 126.0225, 399113),
	("p3_105", 218.6338, 126.3362, 399105), ("save", 219.1426, 125.3439, 399089))
CONTROL = (("ctl", 220.3441, 126.4270, None),)
# (label, marked, planned x, planned z, yaw, tile): the arrivals of the probe rows p1_088_t30, p1_105_t30, in_088_t30 (all
# ENGAGED at W11) and p2_088_t30 (STALL).
ROWS = (("bp_p1_088", True, 219.3590, 125.1460, -172.422, 399088), ("bp_p1_105", True, 218.7760, 126.1980, -92.231, 399105),
	("bp_in_088", True, 219.5739, 125.2408, -172.422, 399088), ("bp_p2_088", False, 219.6008, 125.2534, -172.422, None))


def tap(yaw):
	"""The tap probe of the barplate probes: crouched, the primer's own short step, the engage, back held for 2 ticks."""
	return ("yaw(%.3f);+crouch;-autosprint;waitPH(45);liftprimer(forward, back, start=%.4f);tas_editor_dev floor;"
		"tas_editor_dev zone;waitPH(2);-back;waitPH(40);" % (yaw, ENGAGE))


def grid_points():
	return [(round(GRID_X[0] + GRID_STEP * i, 4), round(GRID_Z[0] + GRID_STEP * j, 4)) for i in range(GRID_X[1]) for j in range(GRID_Z[1])]


def at(x, z):
	return "%.4f %.7f %.4f" % (x, PLANE, z)


def on_plate(x, z):
	"""True when (x, z) lies inside the plate's outline PLATE (a convex quadrangle), its edges included."""
	signs = set()
	for i in range(len(PLATE)):
		(ax, az), (bx, bz) = PLATE[i], PLATE[(i + 1) % len(PLATE)]
		side = (bx - ax) * (z - az) - (bz - az) * (x - ax)
		if side:
			signs.add(side > 0)
	return len(signs) <= 1


def row_lines(label, x, z):
	return ["@log elev run %s" % label, "load %s" % SAVE, "@wait_script_start", "tas_replayer_stop",
		"@move_to %.4f %.4f %.4f" % (x, PLACED, z), "@wait_frames 40", "tas_trace elev_%s" % label,
		"tas_replayer_run %s%s" % (SCRIPT_PREFIX, label), "@wait_script_start", "@wait_frames 220", "tas_replayer_stop",
		"@log elev floor %s" % label, "tas_editor_dev floor", "tas_editor_dev zone", "tas_editor_dev objects 3", "@actor",
		"@wait_frames 5"]


def test_lines(fill_wait):
	lines = ["@timeout 600", "@wait_menu", "@log zone bplate load", "start server(%s/single/alife/load) client(localhost)" % SAVE,
		"@wait_script_start", "tas_replayer_stop", "@actor", "tas_editor_dev floor", "tas_editor_dev zone",
		"@log zone bplate view", "tas_replayer_run %s" % VIEW_SCRIPT, "@wait_script_start", "@wait_frames 30", "tas_replayer_stop",
		"@wait_frames 10",
		"@log zone bplate off", "tas_editor_dev zonestats", "tas_editor_ui screenshot bplate_off", "@wait_frames 5",
		"@log zone bplate on", "%s on" % COMMAND, "@wait_frames %d" % fill_wait, "tas_editor_dev zonestats", "tas_editor_dev zonebuild",
		"tas_editor_ui screenshot bplate_on", "@wait_frames 5",
		"@log zone bplate off again", "%s off" % COMMAND, "@wait_frames 5", "tas_editor_dev zonestats",
		"tas_editor_ui screenshot bplate_off2", "@wait_frames 5", "@log zone bplate points"]
	for _, x, z, _ in MARKED + UNMARKED + CONTROL:
		lines += ["tas_editor_dev floor %s" % at(x, z), "tas_editor_dev zone %s" % at(x, z)]
	lines.append("@log zone bplate grid")
	lines += ["tas_editor_dev zone %s" % at(x, z) for x, z in grid_points()]
	lines.append("@log zone bplate probes")
	for label, _, x, z, _, _ in ROWS:
		lines += row_lines(label, x, z)
	return lines + ["@log zone bplate end", "@flush", "quit", ""]


def block(lines, step, until):
	"""The log lines between "[tas_test] zone bplate <step>" and "[tas_test] zone bplate <until>"."""
	out, inside = [], False
	for line in lines:
		if line == STEP + step:
			inside = True
		elif line == STEP + until:
			break
		elif inside:
			out.append(line)
	return out


def zones(zc, lines):
	"""The parsed zone lines of lines, in order."""
	return [z for z in (zc.parse_zone(line) for line in lines) if z is not None]


def tris_of(tile):
	"""The triangles a zone line at a spot of tile may name: the concrete, and the tile when there is one."""
	return (CONCRETE,) if tile is None else (CONCRETE, tile)


def spot_checks(zc, lines):
	"""The named spots: in=1 drawn=1 on the marked ones and the control, in=0 drawn=0 on the unmarked ones."""
	found = zones(zc, block(lines, "points", "grid"))
	spots = [(spot, "marked", 1) for spot in MARKED] + [(spot, "unmarked", 0) for spot in UNMARKED] + [(spot, "control", 1) for spot in CONTROL]
	text = "%s: the named spots have a zone line each" % NAME
	if len(found) != len(spots):
		return [(False, "%s: %d zone lines for %d spots" % (text, len(found), len(spots)))]
	checks = [(True, text)]
	for ((label, x, z, tile), kind, want), zone in zip(spots, found):
		ok = zone["tri"] in tris_of(tile) and zone["exact"] == 1 and zone["in"] == want and zone["drawn"] == want
		text = "%s: %s spot %s (%.4f, %.4f) has in=%d drawn=%d" % (NAME, kind, label, x, z, want, want)
		checks.append((ok, text if ok else "%s: tri=%s exact=%s in=%s drawn=%s" % (text, zone["tri"], zone["exact"], zone["in"], zone["drawn"])))
	return checks


def grid_checks(zc, lines):
	found = zones(zc, block(lines, "grid", "probes"))
	count = GRID_X[1] * GRID_Z[1]
	text = "%s: the grid has %d zone lines" % (NAME, count)
	if len(found) != count:
		return [(False, "%s: %d" % (text, len(found)))]
	plate = [z for z in found if on_plate(z["pos"][0], z["pos"][2])]
	false_marks = [z for z in found if z["drawn"] == 1 and z["in"] != 1]
	drawn = [z for z in plate if z["drawn"] == 1]
	inside = [z for z in plate if z["in"] == 1]
	print("NOTE %s: grid: %d points on the plate, in=1 on %d, drawn=1 on %d; drawn with in=0 on %d of the grid" % (NAME,
		len(plate), len(inside), len(drawn), len(false_marks)), flush=True)
	checks = [(True, text)]
	text = "%s: no grid point is drawn where the point rule fails" % NAME
	checks.append((not false_marks, text if not false_marks else "%s: %s" % (text, [z["pos"] for z in false_marks[:5]])))
	ok = DRAWN_RANGE[0] <= len(drawn) <= DRAWN_RANGE[1]
	checks.append((ok, "%s: %d grid points of the plate are drawn (%d to %d)" % (NAME, len(drawn), DRAWN_RANGE[0], DRAWN_RANGE[1])))
	ok = IN_RANGE[0] <= len(inside) <= IN_RANGE[1]
	checks.append((ok, "%s: %d grid points of the plate pass the point rule (%d to %d)" % (NAME, len(inside), IN_RANGE[0], IN_RANGE[1])))
	ok = bool(inside) and len(drawn) >= COVER * len(inside)
	checks.append((ok, "%s: drawn / in on the plate is %.2f (%.2f or more)" % (NAME, len(drawn) / float(len(inside)) if inside else 0.0, COVER)))
	return checks


def stats_checks(zv, lines):
	"""zonestats while on: the world list is drawn around the plate and every near bucket is built. cut= and dropped=
	are printed as NOTE lines, not checked."""
	found = None
	for line in block(lines, "on", "off again"):
		m = zv.STATS.match(line)
		if m:
			found = {"cache": m.group(2), "dropped": m.group(7), "path": m.group(8), "frame_tris": int(m.group(9)),
				"near_built": int(m.group(11)), "near": int(m.group(12)), "cut": int(m.group(13)), "line": line}
			break
	for line in block(lines, "on", "off again"):
		if line.startswith("[tas_editor] zonestats ") or zv.BUILD.match(line):
			print("NOTE %s: %s" % (NAME, line), flush=True)
	text = "%s: on builds and draws around the plate" % NAME
	if not found:
		return [(False, "%s: no zonestats line" % text)]
	print("NOTE %s: while on cut=%d dropped=%s" % (NAME, found["cut"], found["dropped"]), flush=True)
	ok = (found["cache"] == LEVEL and found["path"] == "world" and found["frame_tris"] > 0 and found["near"] > 0
		and found["near_built"] == found["near"])
	return [(ok, text if ok else "%s: %s" % (text, found["line"]))]


def region_of(width, height):
	"""REGION in pixels (x0, x1, y0, y1) of a picture of width by height."""
	return (int(width * REGION[0]), int(width * REGION[1]), int(height * REGION[2]), int(height * REGION[3]))


def picture_verdict(on, again, size, scale, visible):
	"""(ok, text): the highlight changes visible (a fraction) or more of the region's size pixels, and the second picture
	without it differs from the first by STEADY * scale pixels or less."""
	text = "%s: the zone shows on the plate's clean part" % NAME
	ok = on >= visible * size and again <= STEADY * scale
	return ok, text if ok else "%s: changed(on, off)=%d (at least %d of %d), changed(off2, off)=%d (at most %d)" % (text, on,
		visible * size, size, again, STEADY * scale)


def picture_check(h, zv):
	images = {}
	for shot in SHOTS:
		image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot))
		if image:
			h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % shot))
		images[shot] = image
	text = "%s: the zone shows on the plate's clean part" % NAME
	missing = [shot for shot in SHOTS if not images[shot]]
	if missing:
		return False, "%s: no screenshot %s" % (text, ", ".join(missing))
	off = images["bplate_off"]
	if any((images[shot]["width"], images[shot]["height"]) != (off["width"], off["height"]) for shot in SHOTS):
		return False, "%s: the screenshots differ in size" % text
	w, hgt = off["width"], off["height"]
	region = region_of(w, hgt)
	size = (region[1] - region[0]) * (region[3] - region[2])
	scale = (w * hgt) / (1280.0 * 720.0)
	on, again = zv.changed(images["bplate_on"], off, region), zv.changed(images["bplate_off2"], off, region)
	print("NOTE %s: %dx%d, region %d pixels: changed(on, off)=%d, changed(off2, off)=%d" % (NAME, w, hgt, size, on, again), flush=True)
	return picture_verdict(on, again, size, scale, zv.VISIBLE)


def row_checks(rows):
	"""rows: [{label, marked, tile, result, tri, in, drawn}]."""
	checks = []
	engaged = [r["label"] for r in rows if r["marked"] and r["result"] == "ENGAGED"]
	for r in rows:
		state = "tri=%s in=%s drawn=%s" % (r["tri"], r["in"], r["drawn"])
		if r["marked"]:
			ok = r["result"] in ("ENGAGED", "ASLEEP") and r["tri"] in tris_of(r["tile"]) and r["in"] == 1 and r["drawn"] == 1
			text = "%s: marked row %s: %s%s, %s" % (NAME, r["label"], r["result"], " (not judged)" if r["result"] == "ASLEEP" else "", state)
		else:
			ok = r["result"] != "ENGAGED" and r["tri"] in tris_of(r["tile"]) and r["in"] == 0 and r["drawn"] == 0
			text = "%s: control row %s: %s, %s" % (NAME, r["label"], r["result"], state)
		checks.append((ok, text))
	ok = len(engaged) >= MIN_ENGAGED
	checks.append((ok, "%s: %d marked rows engaged the lift (%d or more): %s" % (NAME, len(engaged), MIN_ENGAGED, ", ".join(engaged) or "none")))
	return checks


def run(h, options):
	c = h.scenario_helper("elev_common")
	zc = h.scenario_helper("elev_zone_common")
	zv = h.scenario_helper("elev_zone_view")
	cb = h.scenario_helper("elev_zone_cordonbox")
	h.install_user_save(SOURCE, SAVE)
	for shot in SHOTS:
		h.remove_file(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot))
	h.install_appdata_script(ANCHOR, c.anchor_text({"level": LEVEL, "pos": list(SAVE_POS)}))
	h.install_appdata_script(VIEW_SCRIPT + ".ltx", c.script("yaw(0.000);pitch(89.0);waitPH(2);"))
	labels = [row[0] for row in ROWS]
	for label, _, _, _, yaw, _ in ROWS:
		h.install_appdata_script("%s%s.ltx" % (SCRIPT_PREFIX, label), c.script(tap(yaw)))
		h.keep_trace("elev_%s" % label, "stale")
	h.install_test(NAME, "\n".join(test_lines(zv.FILL_WAIT)))
	h.write_config(c.config(), NAME)
	result = h.run_game(400)
	lines = result.log_lines

	at_load = zones(zc, block(lines, "load", "view"))
	ok = len(at_load) == 1 and at_load[0]["tri"] in (CONCRETE,) + PLATE_TRIS and at_load[0]["exact"] == 1
	checks = [(ok, "%s: the save stands on the plate%s" % (NAME, "" if ok else ": %s" % (at_load or "no zone line")))]
	checks += spot_checks(zc, lines)
	checks += grid_checks(zc, lines)
	checks += stats_checks(zv, lines)
	checks.append(picture_check(h, zv))
	logs = zc._logs_by_run(block(lines, "probes", "end"), labels)
	rows = []
	for label, marked, _, _, _, tile in ROWS:
		records, error = zc.load_trace(h.keep_trace("elev_%s" % label, NAME))
		info, floor, _ = zc.run_info(logs.get(label, []), records)
		inside, _, drawn = zc.zone_info(logs.get(label, []))
		row = {"label": label, "marked": marked, "tile": tile, "result": cb.judge(info, records), "tri": (floor or {}).get("tri"),
			"in": inside, "drawn": drawn}
		print("NOTE %s: %s %s window=%s stall=%s records=%d%s floor=%s" % (NAME, label, row["result"], info["window"], info["stall"],
			len(records), " (%s)" % error if error else "", floor), flush=True)
		rows.append(row)
	checks += row_checks(rows)
	bad = [line for line in lines if line.startswith("[tas_") and ("error" in line.lower() or "FATAL" in line)]
	checks.append((not bad, "%s: no error line" % NAME if not bad else "%s: error lines: %s" % (NAME, bad[:3])))
	problem = h.run_problem(result)
	checks.append((not problem, "%s: no run problem" % NAME if not problem else "%s: run problem: %s" % (NAME, problem)))
	return checks
