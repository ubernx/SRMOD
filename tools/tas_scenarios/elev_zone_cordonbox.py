"""The elevator zone on a model that the level's collision mesh holds twice (plan 2026-11-25-tas-elevator-zone-cordonbox;
design 8.10, 15.3): the blue box in the trader's bunker of l01_escape, the user's save cordonbox
(C:\\Documents\\Stalker-SHOC\\savedgames, only read; copied as tas_test_cbox).

The box top is the two exactly flat triangles 12017 and 12018; 483580 and 483581 are their copies (the same corners in
the same order). One game start:

	load      the save, the anchor script's start, "tas_replayer_stop"; "@actor", "tas_editor_dev floor" and "zone" at the
	          actor: the save stands on the top (tri 12017 or 483580, exact=1)
	view      a script with pitch(89): the camera looks straight down at the top
	off       "tas_editor_dev zonestats", screenshot cbox_off
	on        "tas_highlight_elevator_zone on", elev_zone_view.FILL_WAIT frames, zonestats, zonebuild, screenshot cbox_on
	off again "tas_highlight_elevator_zone off", 5 frames, zonestats, screenshot cbox_off2
	points    "tas_editor_dev floor" and "zone" at the named spots (MARKED and UNMARKED)
	grid      "tas_editor_dev zone" on a 2 cm grid over the top (51 by 41 points)
	probes    the rows of ROWS: for each a load, "@move_to" and 40 frames (the std arrival of the probes of design 8.10),
	          then the tap script with a trace: liftprimer(forward, back, start=<the top + 0.12>), "floor" and "zone" in the
	          script, back held for 2 ticks

Checks:
- the marked spots (lift places of design 8.10 inside the drawn zone) print in=1 drawn=1;
- the unmarked spots (the stall places of 8.10 and the strip on 12018) print in=0 drawn=0;
- the grid: no point has drawn=1 with in=0; the number of drawn points and of in points on the top are in their ranges;
  every drawn point lies in the box DRAWN_BOX; no point on 12018 is drawn; drawn / in is COVER or more;
- zonestats while on: path=world, every near bucket built, cut=0, copies above 0, pieces 1 to PIECES_GAIN above
  PIECES_BEFORE (both copies of a triangle drawing would add twice the predicted 10);
- the screenshot with the highlight differs from the one without it on the box top, and the two without it do not;
- the probe rows: a marked row is ENGAGED (a window "against" and 2 held ticks with a frozen vertical speed) or ASLEEP
  (the body fell asleep before the window: listed, not judged), at least MIN_ENGAGED of them are ENGAGED, and each has
  in=1 drawn=1 on its own zone line; no control row is ENGAGED, and each has drawn=0.
"""
import math
import os

NAME = "elev_zone_cordonbox"
ORDER = 326

SOURCE = "cordonbox"
SAVE = "tas_test_cbox"
ANCHOR = "tas_test_cbox_anchor.ltx"
VIEW_SCRIPT = "tas_test_cbox_view"
SCRIPT_PREFIX = "tas_test_zone_"
COMMAND = "tas_highlight_elevator_zone"
LEVEL = "l01_escape"
SAVE_POS = (-247.600, -24.373, -135.520)
TOP = -24.3715935           # the height of the box top (the float C1C2F906)
REST = -24.3726             # the feet of an actor at rest on the top (1.0 mm deep)
ENGAGE = -24.2516           # liftprimer's start= height: the top + 0.12 m, below the roof
YAW_N = 116.642             # along the north edge
YAW_D = 90.752              # along the diagonal
TOP_TRIS = (12017, 483580)  # the north triangle of the top and its copy
SOUTH_TRIS = (12018, 483581)
SHOTS = ("cbox_off", "cbox_on", "cbox_off2")
REGION = (0.44, 0.56, 0.38, 0.62)       # x from, x to, y from, y to (fractions of the picture): the top around the feet
CHANGED = 1500              # pixels of the region that the highlight must change (the fill alone is about 3500)
STEADY = 500                # pixels of the region that may differ between the two pictures without the highlight
# PIECES_BEFORE belongs to the band 0.10 m and the 25 cm2 piece minimum at this camera spot: a later change of either
# moves it, and a failing pieces check is then no defect of the copies rule (design 15.3).
PIECES_BEFORE = 7615        # zonestats pieces= at this spot before the copies rule (design 8.10.7)
PIECES_GAIN = 15            # at most this many new pieces: 10 predicted, 20 when both copies of a triangle draw
MIN_ENGAGED = 3
COVER = 0.7
DRAWN_RANGE = (25, 50)      # grid points with drawn=1 on the top (predicted 37)
IN_RANGE = (30, 55)         # grid points with in=1 on the top (predicted 42)
DRAWN_BOX = (-247.72, -247.45, -135.59, -135.45)        # x from, x to, z from, z to
GRID_X = (-248.00, 51)
GRID_Z = (-136.08, 41)
GRID_STEP = 0.02
STEP = "[tas_test] zone cbox "
BACK, FORWARD, JUMP = 2, 1, 128
ASLEEP_RECORDS = 10

# (label, x, z): lift places of design 8.10 that lie 6 mm or more inside the drawn zone.
MARKED = (("save", -247.5999, -135.5204), ("c10", -247.6300, -135.5400), ("best", -247.6900, -135.5260),
	("a20d12", -247.6725, -135.4974))
# Stall places of design 8.10 (1.0 and 1.5 cm from the north edge and from the diagonal at rest; 8.5 cm from an edge with
# the wheel 15 to 16 mm deep) and the strip on the south triangle.
UNMARKED = (("n10", -247.5351, -135.4439), ("n15", -247.5374, -135.4484), ("d10", -247.6500, -135.6730),
	("d15", -247.6475, -135.6680), ("n85", -247.5688, -135.5110), ("e50", -247.3902, -135.6010), ("strip", -247.4360, -135.7320))
# (label, marked, x, y of @move_to, z, yaw): the arrivals of the probe rows best_land20, map_a20_d12, save_land20 and
# best_t23 (all ENGAGED in design 8.10), and of n1p5_rest, d1p5_rest and n85_t30 (all STALL).
ROWS = (("lift_best", True, -247.6900, -24.1716, -135.5260, YAW_N), ("lift_a20d12", True, -247.6738, REST, -135.4974, YAW_N),
	("lift_save", True, -247.5999, -24.1716, -135.5204, YAW_N), ("lift_best_deep", True, -247.6900, -24.4106, -135.5260, YAW_N),
	("edge_n15", False, -247.5374, REST, -135.4484, YAW_N), ("edge_d15", False, -247.6475, REST, -135.6680, YAW_D),
	("deep_n85", False, -247.5688, -24.4226, -135.5110, YAW_N))


def tap(yaw):
	"""The tap probe of design 8.10: a wait without a jump lockout, the primer's own short step, the engage below the
	roof, the opposite key held for 2 ticks."""
	return ("yaw(%.3f);+crouch;-autosprint;waitPH(45);liftprimer(forward, back, start=%.4f);tas_editor_dev floor;"
		"tas_editor_dev zone;waitPH(2);-back;waitPH(40);" % (yaw, ENGAGE))


def grid_points():
	return [(round(GRID_X[0] + GRID_STEP * i, 4), round(GRID_Z[0] + GRID_STEP * j, 4)) for i in range(GRID_X[1]) for j in range(GRID_Z[1])]


def at(x, z):
	return "%.4f %.7f %.4f" % (x, TOP, z)


def row_lines(label, x, y, z):
	return ["@log elev run %s" % label, "load %s" % SAVE, "@wait_script_start", "tas_replayer_stop",
		"@move_to %.4f %.4f %.4f" % (x, y, z), "@wait_frames 40", "tas_trace elev_%s" % label,
		"tas_replayer_run %s%s" % (SCRIPT_PREFIX, label), "@wait_script_start", "@wait_frames 220", "tas_replayer_stop",
		"@log elev floor %s" % label, "tas_editor_dev floor", "tas_editor_dev zone", "tas_editor_dev objects 3", "@actor",
		"@wait_frames 5"]


def test_lines(fill_wait):
	lines = ["@timeout 600", "@wait_menu", "@log zone cbox load", "start server(%s/single/alife/load) client(localhost)" % SAVE,
		"@wait_script_start", "tas_replayer_stop", "@actor", "tas_editor_dev floor", "tas_editor_dev zone",
		"@log zone cbox view", "tas_replayer_run %s" % VIEW_SCRIPT, "@wait_script_start", "@wait_frames 30", "tas_replayer_stop",
		"@wait_frames 10",
		"@log zone cbox off", "tas_editor_dev zonestats", "tas_editor_ui screenshot cbox_off", "@wait_frames 5",
		"@log zone cbox on", "%s on" % COMMAND, "@wait_frames %d" % fill_wait, "tas_editor_dev zonestats", "tas_editor_dev zonebuild",
		"tas_editor_ui screenshot cbox_on", "@wait_frames 5",
		"@log zone cbox off again", "%s off" % COMMAND, "@wait_frames 5", "tas_editor_dev zonestats",
		"tas_editor_ui screenshot cbox_off2", "@wait_frames 5", "@log zone cbox points"]
	for _, x, z in MARKED + UNMARKED:
		lines += ["tas_editor_dev floor %s" % at(x, z), "tas_editor_dev zone %s" % at(x, z)]
	lines.append("@log zone cbox grid")
	lines += ["tas_editor_dev zone %s" % at(x, z) for x, z in grid_points()]
	lines.append("@log zone cbox probes")
	for label, _, x, y, z, _ in ROWS:
		lines += row_lines(label, x, y, z)
	return lines + ["@log zone cbox end", "@flush", "quit", ""]


def block(lines, step, until):
	"""The log lines between "[tas_test] zone cbox <step>" and "[tas_test] zone cbox <until>"."""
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


def spot_checks(zc, lines):
	"""The named spots: in=1 drawn=1 on the marked ones, in=0 drawn=0 on the unmarked ones, each on its triangle."""
	found = zones(zc, block(lines, "points", "grid"))
	spots = MARKED + UNMARKED
	text = "%s: the named spots have a zone line each" % NAME
	if len(found) != len(spots):
		return [(False, "%s: %d zone lines for %d spots" % (text, len(found), len(spots)))]
	checks = [(True, text)]
	for index, ((label, x, z), zone) in enumerate(zip(spots, found)):
		marked = index < len(MARKED)
		want_tris = SOUTH_TRIS if label == "strip" else TOP_TRIS
		want = 1 if marked else 0
		ok = zone["tri"] in want_tris and zone["exact"] == 1 and zone["in"] == want and zone["drawn"] == want
		text = "%s: %s spot %s (%.4f, %.4f) has in=%d drawn=%d" % (NAME, "marked" if marked else "unmarked", label, x, z, want, want)
		checks.append((ok, text if ok else "%s: tri=%s exact=%s in=%s drawn=%s" % (text, zone["tri"], zone["exact"], zone["in"], zone["drawn"])))
	return checks


def grid_checks(zc, lines):
	found = zones(zc, block(lines, "grid", "probes"))
	count = GRID_X[1] * GRID_Z[1]
	text = "%s: the grid has %d zone lines" % (NAME, count)
	if len(found) != count:
		return [(False, "%s: %d" % (text, len(found)))]
	top = [z for z in found if z["tri"] in TOP_TRIS + SOUTH_TRIS]
	false_marks = [z for z in found if z["drawn"] == 1 and z["in"] != 1]
	drawn = [z for z in top if z["drawn"] == 1]
	inside = [z for z in top if z["in"] == 1]
	outside = [z for z in drawn if not (DRAWN_BOX[0] <= z["pos"][0] <= DRAWN_BOX[1] and DRAWN_BOX[2] <= z["pos"][2] <= DRAWN_BOX[3])]
	south = [z for z in drawn if z["tri"] in SOUTH_TRIS]
	print("NOTE %s: grid: %d points on the top, in=1 on %d, drawn=1 on %d, drawn with in=0 on %d" % (NAME, len(top), len(inside),
		len(drawn), len(false_marks)), flush=True)
	checks = [(True, text)]
	text = "%s: no grid point is drawn where the point rule fails" % NAME
	checks.append((not false_marks, text if not false_marks else "%s: %s" % (text, [z["pos"] for z in false_marks[:5]])))
	ok = DRAWN_RANGE[0] <= len(drawn) <= DRAWN_RANGE[1]
	checks.append((ok, "%s: %d grid points of the top are drawn (%d to %d)" % (NAME, len(drawn), DRAWN_RANGE[0], DRAWN_RANGE[1])))
	ok = IN_RANGE[0] <= len(inside) <= IN_RANGE[1]
	checks.append((ok, "%s: %d grid points of the top pass the point rule (%d to %d)" % (NAME, len(inside), IN_RANGE[0], IN_RANGE[1])))
	text = "%s: every drawn grid point lies in x %.2f..%.2f, z %.2f..%.2f" % ((NAME,) + DRAWN_BOX)
	checks.append((not outside, text if not outside else "%s: %s" % (text, [z["pos"] for z in outside[:5]])))
	text = "%s: no grid point of the south triangle is drawn" % NAME
	checks.append((not south, text if not south else "%s: %s" % (text, [z["pos"] for z in south[:5]])))
	ok = bool(inside) and len(drawn) >= COVER * len(inside)
	checks.append((ok, "%s: drawn / in on the top is %.2f (%.2f or more)" % (NAME, len(drawn) / float(len(inside)) if inside else 0.0, COVER)))
	return checks


def stats_checks(zv, lines):
	"""zonestats while on: the world list is drawn, every near bucket is built, nothing is cut, copies are skipped and
	the pieces grew."""
	found = None
	for line in block(lines, "on", "off again"):
		m = zv.STATS.match(line)
		if m:
			found = {"cache": m.group(2), "pieces": int(m.group(6)), "path": m.group(8), "frame_tris": int(m.group(9)),
				"near_built": int(m.group(11)), "near": int(m.group(12)), "cut": int(m.group(13)),
				"copies": int(m.group(14)) if m.re.groups >= 14 else None, "line": line}
			break
	for line in block(lines, "on", "off again"):
		if line.startswith("[tas_editor] zonestats ") or zv.BUILD.match(line):
			print("NOTE %s: %s" % (NAME, line), flush=True)
	text = "%s: on builds and draws around the box" % NAME
	if not found:
		return [(False, "%s: no zonestats line with copies=" % text)]
	ok = (found["cache"] == LEVEL and found["path"] == "world" and found["frame_tris"] > 0 and found["near"] > 0
		and found["near_built"] == found["near"] and found["cut"] == 0)
	checks = [(ok, text if ok else "%s: %s" % (text, found["line"]))]
	ok = found["copies"] is not None and found["copies"] > 0
	checks.append((ok, "%s: copies of a lower candidate are skipped (copies=%s)" % (NAME, found["copies"])))
	ok = PIECES_BEFORE < found["pieces"] <= PIECES_BEFORE + PIECES_GAIN
	checks.append((ok, "%s: pieces=%d, 1 to %d above the %d before the copies rule" % (NAME, found["pieces"], PIECES_GAIN, PIECES_BEFORE)))
	return checks


def picture_check(h, zv):
	images = {}
	for shot in SHOTS:
		image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot))
		if image:
			h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % shot))
		images[shot] = image
	text = "%s: the zone shows on the box top" % NAME
	missing = [shot for shot in SHOTS if not images[shot]]
	if missing:
		return False, "%s: no screenshot %s" % (text, ", ".join(missing))
	off = images["cbox_off"]
	if any((images[shot]["width"], images[shot]["height"]) != (off["width"], off["height"]) for shot in SHOTS):
		return False, "%s: the screenshots differ in size" % text
	w, hgt = off["width"], off["height"]
	region = (int(w * REGION[0]), int(w * REGION[1]), int(hgt * REGION[2]), int(hgt * REGION[3]))
	scale = (w * hgt) / (1280.0 * 720.0)
	on, again = zv.changed(images["cbox_on"], off, region), zv.changed(images["cbox_off2"], off, region)
	print("NOTE %s: %dx%d: changed(on, off)=%d, changed(off2, off)=%d pixels of the region" % (NAME, w, hgt, on, again), flush=True)
	ok = on >= CHANGED * scale and again <= STEADY * scale
	return ok, text if ok else "%s: changed(on, off)=%d (at least %d), changed(off2, off)=%d (at most %d)" % (text, on,
		CHANGED * scale, again, STEADY * scale)


def judge(info, records):
	"""ENGAGED: a window "against", and 2 or more airborne records after the jump that hold back with the vertical
	speed of the next record equal to their own (gravity changes it by 0.1962 m/s on every other tick). WINDOW: any other
	window. ASLEEP: no window, and ASLEEP_RECORDS records in a row after the key release have the same velocity with a
	horizontal part that is not 0 (the body was disabled before the window). STALL, ZERO, VOID as tas_zone_spots.classify."""
	press = next((i for i, r in enumerate(records) if r["mstate_wishful"] & FORWARD), None)
	release = None
	if press is not None:
		release = next((i for i in range(press + 1, len(records)) if not records[i]["mstate_wishful"] & FORWARD), None)
	if info["window"]:
		jump = next((i for i in range(release or 0, len(records)) if records[i]["mstate_wishful"] & JUMP), None)
		frozen = 0
		if jump is not None:
			frozen = len([i for i in range(jump, len(records) - 1) if records[i]["mstate_wishful"] & BACK and records[i]["airborne"]
				and records[i + 1]["vel.y"] == records[i]["vel.y"]])
		return "ENGAGED" if info["window"]["opposite"] == "against" and frozen >= 2 else "WINDOW"
	if release is not None:
		run = 1
		for i in range(release + 1, len(records)):
			a, b = records[i - 1], records[i]
			same = (a["vel.x"], a["vel.y"], a["vel.z"]) == (b["vel.x"], b["vel.y"], b["vel.z"])
			run = run + 1 if same and math.hypot(b["vel.x"], b["vel.z"]) > 0 else 1
			if run >= ASLEEP_RECORDS:
				return "ASLEEP"
	if info["stall"]:
		return "STALL"
	return "ZERO" if info["zero"] else "VOID"


def row_checks(rows):
	"""rows: [{label, marked, result, tri, in, drawn}]."""
	checks = []
	engaged = [r["label"] for r in rows if r["marked"] and r["result"] == "ENGAGED"]
	for r in rows:
		state = "tri=%s in=%s drawn=%s" % (r["tri"], r["in"], r["drawn"])
		if r["marked"]:
			ok = r["result"] in ("ENGAGED", "ASLEEP") and r["tri"] in TOP_TRIS and r["in"] == 1 and r["drawn"] == 1
			text = "%s: marked row %s: %s%s, %s" % (NAME, r["label"], r["result"], " (not judged)" if r["result"] == "ASLEEP" else "", state)
		else:
			ok = r["result"] in ("STALL", "ASLEEP") and r["tri"] in TOP_TRIS and r["in"] == 0 and r["drawn"] == 0
			text = "%s: control row %s: %s, %s" % (NAME, r["label"], r["result"], state)
		checks.append((ok, text))
	ok = len(engaged) >= MIN_ENGAGED
	checks.append((ok, "%s: %d marked rows engaged the lift (%d or more): %s" % (NAME, len(engaged), MIN_ENGAGED, ", ".join(engaged) or "none")))
	return checks


def run(h, options):
	c = h.scenario_helper("elev_common")
	zc = h.scenario_helper("elev_zone_common")
	zv = h.scenario_helper("elev_zone_view")
	h.install_user_save(SOURCE, SAVE)
	for shot in SHOTS:
		h.remove_file(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot))
	h.install_appdata_script(ANCHOR, c.anchor_text({"level": LEVEL, "pos": list(SAVE_POS)}))
	h.install_appdata_script(VIEW_SCRIPT + ".ltx", c.script("pitch(89.0);waitPH(2);"))
	labels = [row[0] for row in ROWS]
	for label, _, _, _, _, yaw in ROWS:
		h.install_appdata_script("%s%s.ltx" % (SCRIPT_PREFIX, label), c.script(tap(yaw)))
		h.keep_trace("elev_%s" % label, "stale")
	h.install_test(NAME, "\n".join(test_lines(zv.FILL_WAIT)))
	h.write_config(c.config(), NAME)
	result = h.run_game(400)
	lines = result.log_lines

	at_load = zones(zc, block(lines, "load", "view"))
	ok = len(at_load) == 1 and at_load[0]["tri"] in TOP_TRIS and at_load[0]["exact"] == 1
	checks = [(ok, "%s: the save stands on the box top%s" % (NAME, "" if ok else ": %s" % (at_load or "no zone line")))]
	checks += spot_checks(zc, lines)
	checks += grid_checks(zc, lines)
	checks += stats_checks(zv, lines)
	checks.append(picture_check(h, zv))
	logs = zc._logs_by_run(block(lines, "probes", "end"), labels)
	rows = []
	for label, marked, _, _, _, _ in ROWS:
		records, error = zc.load_trace(h.keep_trace("elev_%s" % label, NAME))
		info, floor, _ = zc.run_info(logs.get(label, []), records)
		inside, _, drawn = zc.zone_info(logs.get(label, []))
		row = {"label": label, "marked": marked, "result": judge(info, records), "tri": (floor or {}).get("tri"), "in": inside, "drawn": drawn}
		print("NOTE %s: %s %s window=%s stall=%s records=%d%s floor=%s" % (NAME, label, row["result"], info["window"], info["stall"],
			len(records), " (%s)" % error if error else "", floor), flush=True)
		rows.append(row)
	checks += row_checks(rows)
	bad = [line for line in lines if line.startswith("[tas_") and ("error" in line.lower() or "FATAL" in line)]
	checks.append((not bad, "%s: no error line" % NAME if not bad else "%s: error lines: %s" % (NAME, bad[:3])))
	problem = h.run_problem(result)
	checks.append((not problem, "%s: no run problem" % NAME if not problem else "%s: run problem: %s" % (NAME, problem)))
	return checks
