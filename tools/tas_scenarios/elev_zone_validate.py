"""The classifier agrees with the probe (plan 2026-11-24-tas-elevator-zone, Task 10; design 8.8.3, 8.9, 15.3).

The level is chosen by TAS_ZONE_LEVEL: bar (l01_escape, the default) or l12 (l12_stancia, the second level of design
8.9). The spots are those of round 2 (tools/tas_zone_spots.plan_round2) with the skips and limits of elev_zone_probe's
round 2, except that the P2 spots lie on the second seam only (p2b, 335998/335999 on the Bar: its probes of round 2
reached their planned distances, those of the first seam did not), at b - 0.02, b + 0.03 and b + 0.10 m (b = kSeamBand
of core/TasEdLiftZone.h). elev_zone_common.run_probes(with_zone=True, round2=True) runs them: the probe script and the
test file call "tas_editor_dev zone" after their floor calls, so every row has "in" and "drawn", and every row is
judged with design 8.8.3, with NEAR_DIST (1 m, the reach of the cap; the gate keeps 2 m) for an object near. (V7 for a
late LIFT needs W0 of a control; this scenario has no control, so a late LIFT stays a LIFT.) A P2 row whose rest place
ends more than OFF_PLAN from its planned distance is off-plan: listed, not judged.

The Bar also gets the wall spots. One game start first asks "tas_editor_dev zone <x> <y> <z>" and
"tas_editor_dev floor <x> <y> <z>" on a grid of 0.5 m within 3 m of the save position at the save's height (169
points, @same_frame in blocks of 20 lines, then "@log zone grid end"). Up to 3 points with in=1, other from 0.36 to
0.45 and edge >= 0.2, nearest the save position first, are probed (class WALL) with the other spots; a point is taken
only when one of 8 walk directions keeps every grid point along the walk on an exact floor of its height with
other >= 0.36 (the largest such clearance wins). The grid gets its own game start because the probe files need its
answer before their game starts (rulings, Task 10).

It writes the rows to <OUT_DIR>/elev_zone_validate_<level>.json and prints a NOTE per row (elev_zone_probe's round-2
NOTE plus in=.. drawn=..), a NOTE per conservative miss (in=0 and LIFT), per off-plan row and per VOID or ROOF row.
Judged rows are those that are not VOID, not ROOF and not off-plan. Checks: every judged row with in=1 is LIFT and
there are at least 3; every judged row with exact=1, edge >= b + 0.02 and other >= 0.46 has in=1; no zone line (grid
and rows) has drawn=1 with in=0, and every one has drawn=; of the grid points with in=1 and other >= COVER_OTHER (on
l12, which has no grid, of such rows) at least MIN_DRAWN have drawn=1 (closer to an intruder the polygons may leave
out up to rho * 0.1 beside a footprint corner, design 7.2; the ratio over all points with in=1 is printed, not
checked); every run has a floor line and a zone line; a FAIL per run
problem; on the Bar the grid answered every point.
"""
import json
import math
import os
import re

try:
	from tools import tas_zone_spots
except ImportError:
	import tas_zone_spots

NAME = "elev_zone_validate"
ORDER = 324

VALIDATE_LEVELS = ("bar", "l12")
BAND_HEADER = os.path.join("xr_3da", "xrGame", "tas_editor", "core", "TasEdLiftZone.h")
BAND = re.compile(r"const\s+float\s+kSeamBand\s*=\s*([0-9]*\.?[0-9]+)f?\s*;")
GRID_STEP = 0.5
GRID_HALF = 6                   # grid points from the save position in each direction (6 * 0.5 m = 3 m)
GRID_BLOCK = 20                 # console lines per @same_frame block
GRID_END = "[tas_test] zone grid end"
WALL_MAX = 3
WALL_OTHER = (0.36, 0.45)
WALL_EDGE = 0.2
WALL_DIRS = 8
SAME_HEIGHT = 0.001
CLEAN_OTHER = 0.46
CLEAN_EDGE_OVER_B = 0.02
MIN_MARKED = 3
NEAR_DIST = 1.0                 # m: an object of NEAR_CLASSES this near voids a row that is not a LIFT (judge)
OFF_PLAN = 0.05                 # m: a P2 row whose rest place is this far from its planned distance is not judged
MIN_DRAWN = 0.85                # of the points with in=1 and other >= COVER_OTHER, the part that must be drawn
COVER_OTHER = 0.386             # m: r * 1.1 + 1 mm (r = 0.35), outside the conservative band beside a corner (design 7.2)


def note(text):
	print("NOTE %s: %s" % (NAME, text), flush=True)


def seam_band(root):
	"""kSeamBand (m) of core/TasEdLiftZone.h under the repository root."""
	with open(os.path.join(root, BAND_HEADER), "r", encoding="latin-1") as f:
		match = BAND.search(f.read())
	if not match:
		raise ValueError("no kSeamBand in %s" % BAND_HEADER)
	return float(match.group(1))


def limits(level, b, probe):
	"""The limits of plan_round2 for the level: elev_zone_probe's round 2 (defaults on the Bar, LIMITS_OTHER
	elsewhere) with the P2 distances of this test on two seams (second_seam() keeps the second one's spots)."""
	lim = {} if level == "bar" else dict(probe.LIMITS_OTHER)
	if lim.get("seams", 1) > 0:
		lim.update({"seams": 2, "seam": (b - 0.02, b + 0.03, b + 0.10), "seam_extra": ()})
	return lim


def second_seam(spots):
	"""The spots without the P2 spots of the first seam (labels p2a_<cm>)."""
	return [s for s in spots if not (s["cls"] == "P2" and s["label"].startswith("p2a_"))]


def off_plan(row):
	"""True for a P2 row whose rest place (s) ends more than OFF_PLAN from its planned distance (d)."""
	return row["cls"] == "P2" and row.get("d") is not None and row.get("s") is not None and abs(row["s"] - row["d"]) > OFF_PLAN


def grid_points(pos):
	"""The (x, y, z) of the grid around pos, row by row."""
	px, py, pz = pos
	return [(px + i * GRID_STEP, py, pz + j * GRID_STEP) for i in range(-GRID_HALF, GRID_HALF + 1)
		for j in range(-GRID_HALF, GRID_HALF + 1)]


def _key(x, z):
	return (round(x, 2), round(z, 2))


def grid_lines(points):
	"""The test file lines of the grid: zone and floor of each point, @same_frame in blocks of GRID_BLOCK lines."""
	commands = []
	for x, y, z in points:
		commands += ["tas_editor_dev zone %.3f %.3f %.3f" % (x, y, z), "tas_editor_dev floor %.3f %.3f %.3f" % (x, y, z)]
	lines = []
	for first in range(0, len(commands), GRID_BLOCK):
		block = commands[first:first + GRID_BLOCK]
		lines += ["@same_frame %d" % len(block)] + block
	return lines


def parse_grid(log_lines, zc):
	"""{(x, z) rounded: {"zone": zone line fields, "floor": floor line fields}} of the grid's lines up to GRID_END."""
	grid = {}
	for line in log_lines:
		if line.startswith(GRID_END):
			break
		zone = zc.parse_zone(line)
		if zone is not None:
			grid.setdefault(_key(zone["pos"][0], zone["pos"][2]), {})["zone"] = zone
			continue
		if line.startswith("[tas_editor] floor pos="):
			floor = tas_zone_spots.parse_floor(line)
			pos = line[len("[tas_editor] floor pos="):].split()[0].split(",")
			if floor is not None and len(pos) == 3:
				grid.setdefault(_key(float(pos[0]), float(pos[2])), {})["floor"] = floor
	return grid


def _floor_ok(cell, height):
	floor = (cell or {}).get("floor")
	if not floor or floor.get("none") or floor.get("exact") != 1:
		return None
	if abs(floor["ys"][0] - height) > SAME_HEIGHT:
		return None
	return floor


def _snap(origin, x, z):
	ox, _, oz = origin
	return _key(ox + round((x - ox) / GRID_STEP) * GRID_STEP, oz + round((z - oz) / GRID_STEP) * GRID_STEP)


def wall_walk(grid, origin, target, height, walk_len):
	"""The plan direction of the walk to target (x, z) whose grid points (snapped, every GRID_STEP / 2 along the walk,
	the target's own excluded) are on an exact floor at height with other >= WALL_OTHER[0]; of several the one with the
	largest smallest other; None when no direction fits."""
	tx, tz = target
	best = None
	steps = max(1, int(math.ceil(walk_len / (GRID_STEP / 2))))
	for k in range(WALL_DIRS):
		a = 2 * math.pi * k / WALL_DIRS
		dx, dz = math.sin(a), math.cos(a)
		sx, sz = tx - dx * walk_len, tz - dz * walk_len
		own = _snap(origin, tx, tz)
		cells = set(_snap(origin, sx + (tx - sx) * m / steps, sz + (tz - sz) * m / steps) for m in range(steps + 1)) - {own}
		clear = None
		for key in cells:
			floor = _floor_ok(grid.get(key), height)
			if floor is None or floor["other"] < WALL_OTHER[0]:
				clear = None
				break
			clear = floor["other"] if clear is None else min(clear, floor["other"])
		if clear is not None and (best is None or clear > best[0]):
			best = (clear, (dx, dz))
	return best[1] if best else None


def wall_spots(grid, origin, walk_len):
	"""Up to WALL_MAX spots (class WALL) on grid points with in=1, WALL_OTHER[0] <= other <= WALL_OTHER[1] and
	edge >= WALL_EDGE, nearest origin first, each with a walk of wall_walk()."""
	ox, _, oz = origin
	spots = []
	for key in sorted(grid, key=lambda k: (math.hypot(k[0] - ox, k[1] - oz), k)):
		cell = grid[key]
		zone, floor = cell.get("zone"), cell.get("floor")
		if not zone or zone["in"] != 1 or not floor or floor.get("none"):
			continue
		if not (WALL_OTHER[0] <= floor["other"] <= WALL_OTHER[1] and floor["edge"] >= WALL_EDGE):
			continue
		height = floor["ys"][0]
		x, z = zone["pos"][0], zone["pos"][2]
		direction = wall_walk(grid, origin, (x, z), height, walk_len)
		if direction is None:
			continue
		dx, dz = direction
		spots.append({"label": "wall_%d" % len(spots), "cls": "WALL", "target": (x, height, z),
			"start": (x - dx * walk_len, height + tas_zone_spots.START_ABOVE, z - dz * walk_len), "dir": direction,
			"tri": floor["tri"]})
		if len(spots) >= WALL_MAX:
			break
	return spots


def run_grid(h, zc, where):
	"""One game start on the Bar's save that asks the grid; (grid, problem)."""
	c = zc.elev(h)
	h.install_appdata_script(c.ANCHOR, c.anchor_text(where))
	lines = ["@wait_menu", "start server(%s/single/alife/load) client(localhost)" % zc.LEVELS["bar"]["save"],
		"@wait_script_start", "tas_replayer_stop", "@log zone grid begin"]
	lines += grid_lines(grid_points(where["pos"]))
	lines += ["@wait_frames 5", "@log zone grid end", "@flush", "quit", ""]
	test = "%s_grid" % NAME
	h.install_test(test, "\n".join(lines))
	h.write_config(c.config(), test)
	result = h.run_game(180)
	begin = next((i for i, line in enumerate(result.log_lines) if line.startswith("[tas_test] zone grid begin")), None)
	grid = parse_grid(result.log_lines[begin + 1:], zc) if begin is not None else {}
	return grid, h.run_problem(result)


def judged(rows):
	return [r for r in rows if r["result"] not in ("VOID", "ROOF") and not off_plan(r)]


def marked_check(rows):
	marked = [r for r in judged(rows) if r.get("in") == 1]
	failing = [r for r in marked if r["result"] != "LIFT"]
	if not failing and len(marked) >= MIN_MARKED:
		return True, "%s: no judged marked spot fails (%d judged marked spots, all LIFT)" % (NAME, len(marked))
	why = ["%s %s W=%s" % (r["label"], r["result"], r.get("W")) for r in failing]
	if len(marked) < MIN_MARKED:
		why.append("%d judged marked spots (need %d)" % (len(marked), MIN_MARKED))
	return False, "%s: no judged marked spot fails: %s" % (NAME, "; ".join(why))


def clean_check(rows, b):
	clean = [r for r in judged(rows) if r.get("exact") == 1 and r.get("edge") is not None and r.get("other") is not None
		and r["edge"] >= b + CLEAN_EDGE_OVER_B and r["other"] >= CLEAN_OTHER]
	unmarked = [r for r in clean if r.get("in") != 1]
	if not unmarked:
		return True, "%s: every judged clean exact spot is marked" % NAME
	return False, "%s: every judged clean exact spot is marked: %s" % (NAME, ", ".join("%s in=%s edge=%.4f other=%.4f"
		% (r["label"], r.get("in"), r["edge"], r["other"]) for r in unmarked))


def drawn_rule_check(points):
	"""No point ({label, in, drawn}) has drawn=1 with in=0, and every one has drawn."""
	text = "%s: no drawn point fails the point rule" % NAME
	bad = ["%s in=0 drawn=1" % p["label"] for p in points if p["drawn"] == 1 and p["in"] == 0]
	bad += ["%s no drawn=" % p["label"] for p in points if p["drawn"] is None]
	if not bad:
		return True, text
	return False, "%s: %s" % (text, ", ".join(bad[:10]) + (" (%d in all)" % len(bad) if len(bad) > 10 else ""))


def drawn_ratio(points):
	"""(drawn, n) of the points with in=1: n of them, drawn of those with drawn=1."""
	marked = [p for p in points if p["in"] == 1]
	return sum(1 for p in marked if p["drawn"] == 1), len(marked)


def drawn_cover_check(points, what):
	"""Of the points ({label, in, drawn, other}) with in=1 and other >= COVER_OTHER, at least MIN_DRAWN have drawn=1;
	what names the points in the text. A point without other is not counted."""
	clear = [p for p in points if p.get("other") is not None and p["other"] >= COVER_OTHER]
	drawn, n = drawn_ratio(clear)
	ratio = float(drawn) / n if n else 0.0
	ok = n > 0 and ratio >= MIN_DRAWN
	text = "%s: the drawn zone covers the point rule (%d of %d %s with in=1 and other >= %.3f drawn, %.1f %%)" % (NAME,
		drawn, n, what, COVER_OTHER, 100.0 * ratio)
	return ok, text if ok else "%s, need %.0f %%" % (text, 100.0 * MIN_DRAWN)


def grid_zone_points(grid):
	"""The {label, in, drawn, other} of the grid's zone lines (other from the floor line, None without one)."""
	return [{"label": "grid %.2f,%.2f" % key, "in": cell["zone"]["in"], "drawn": cell["zone"]["drawn"],
		"other": cell["floor"].get("other") if cell.get("floor") else None}
		for key, cell in sorted(grid.items()) if "zone" in cell]


def run(h, options):
	zc = h.scenario_helper("elev_zone_common")
	probe = h.scenario_helper("elev_zone_probe")
	level = os.environ.get("TAS_ZONE_LEVEL", "").strip() or "bar"
	if level not in VALIDATE_LEVELS:
		return [(False, "%s: TAS_ZONE_LEVEL=%s is not one of %s" % (NAME, level, ", ".join(VALIDATE_LEVELS)))]
	root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
	try:
		b = seam_band(root)
	except (OSError, ValueError) as e:
		return [(False, "%s: the band: %s" % (NAME, e))]
	if level == "bar":
		try:
			scan, skip_tris, skip_y = tas_zone_spots.round1_skips(h.OUT_DIR)
		except OSError as e:
			return [(False, "%s: the files of round 1 are missing: %s" % (NAME, e))]
	else:
		scan_path = tas_zone_spots.fixture_path(h.OUT_DIR, "elev_zone_scan_%s.txt" % level)
		if not os.path.isfile(scan_path):
			return [(False, "%s: no scan file elev_zone_scan_%s.txt in %s or %s (run elev_zone_scan with TAS_ZONE_LEVEL=%s)"
				% (NAME, level, h.OUT_DIR, tas_zone_spots.TRACKED_DIR, level))]
		with open(scan_path, "r", encoding="latin-1") as f:
			scan = tas_zone_spots.parse_scan(f.read().splitlines())
		skip_tris, skip_y = (), ()

	zc.install(h, level)
	start = zc.elev(h).start_state(h)
	walk = zc.walk_len(start)
	spots = second_seam(tas_zone_spots.plan_round2(scan, walk, skip_tris, skip_y, limits=limits(level, b, probe)))
	note("b=%.2f level=%s spots=%d (%s)" % (b, level, len(spots), ", ".join(s["label"] for s in spots)))

	checks = []
	grid_zone = []
	if level == "bar":
		where = zc.place(h, level)
		points = grid_points(where["pos"])
		grid, problem = run_grid(h, zc, where)
		answered = sum(1 for cell in grid.values() if "zone" in cell and "floor" in cell)
		ok = answered == len(points) and not problem
		checks.append((ok, "%s: the grid answered every point (%d)" % (NAME, len(points)) if ok
			else "%s: the grid answered every point: %d of %d%s" % (NAME, answered, len(points), " (%s)" % problem if problem else "")))
		walls = wall_spots(grid, where["pos"], walk)
		note("wall points: %d (%s)" % (len(walls), ", ".join("%s %.3f,%.3f,%.3f tri=%s" % ((s["label"],) + tuple(s["target"]) + (s["tri"],))
			for s in walls) or "none"))
		spots += walls
		grid_zone = grid_zone_points(grid)
	spots = [dict(s, label="v_%s_%s" % (level, s["label"])) for s in spots]
	rows = zc.run_probes(h, NAME, level, spots, with_zone=True, round2=True, near_dist=NEAR_DIST)

	os.makedirs(h.OUT_DIR, exist_ok=True)
	with open(os.path.join(h.OUT_DIR, "%s_%s.json" % (NAME, level)), "w", encoding="ascii", newline="\n") as f:
		json.dump(rows, f, indent=1)
	for row in rows:
		note("%s in=%s drawn=%s" % (probe.row_note2(row), probe.fmt(row.get("in")), probe.fmt(row.get("drawn"))))
	for row in rows:
		if row.get("in") == 0 and row["result"] == "LIFT":
			note("conservative miss: %s edge=%s other=%s" % (row["label"], probe.fmt(row["edge"], "%.4f"), probe.fmt(row["other"], "%.4f")))
	for row in rows:
		if off_plan(row):
			note("off-plan: %s %s d=%.2f s=%.4f" % (row["label"], row["result"], row["d"], row["s"]))
	for row in rows:
		if row["result"] in ("VOID", "ROOF"):
			note("%s %s in=%s cause=%s" % (row["label"], row["result"], "-" if row.get("in") is None else row["in"],
				"; ".join(row["why"]) or "-"))

	checks.append(marked_check(rows))
	checks.append(clean_check(rows, b))
	row_zone = [{"label": r["label"], "in": r["in"], "drawn": r.get("drawn"), "other": r.get("other")}
		for r in rows if r.get("in") is not None]
	checks.append(drawn_rule_check(grid_zone + row_zone))
	cover, what = (grid_zone, "grid points") if grid_zone else (row_zone, "rows")
	drawn, n = drawn_ratio(cover)
	note("drawn over all %s with in=1 (information, not checked): %d of %d, %.1f %%" % (what, drawn, n,
		100.0 * drawn / n if n else 0.0))
	checks.append(drawn_cover_check(cover, what))
	for word, missing in (("floor", [r["label"] for r in rows if r["floor_from"] is None]),
			("zone", [r["label"] for r in rows if r.get("in") is None])):
		checks.append((not missing, "%s: every run has a %s line" % (NAME, word) if not missing
			else "%s: every run has a %s line: none in %s" % (NAME, word, ", ".join(missing))))
	for problem in sorted(set(r["problem"] for r in rows if r["problem"])):
		checks.append((False, "%s: run problem: %s" % (NAME, problem)))
	return checks
