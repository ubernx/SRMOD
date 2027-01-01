"""The pure parts of the elevator zone experiment (plan 2026-11-24-tas-elevator-zone, Task 4; design 8.3 to 8.5).

parse_scan   the "[tas_editor] floorscan" lines of tas_editor_dev floorscan (design 14.2)
parse_floor  one "[tas_editor] floor" line of tas_editor_dev floor (design 14.1)
plan_spots   the probe spots of the classes P1 to P5 from a scan (design 8.3); C0 is added by the scenario
classify     the result of one probe run: LIFT, WINDOW, STALL, ZERO or VOID (design 8.4)
gate         the decision gate over the rows of all probed spots (design 8.5)

Round 2 (design 8.8; plan Task 4b): parse_objects, seam_distance, merge_scans, arrival (V1 to V6 of design 8.8.3),
judge, plan_round2, gate2 (design 8.8.4), rejudge_round1 (the rows of round 1 judged again) and the command line
	python tools/tas_zone_spots.py rejudge <out_dir>
	python tools/tas_zone_spots.py gate2 <out_dir> [--one-level]

A spot's start is its target moved back by walk_len along dir, START_ABOVE above the floor; the probe walks from the
start to the target (crouched, forward, then liftprimer). Plan means the (x, z) plane.
"""
import glob
import json
import math
import os
import re
import statistics
import struct
import sys

try:
	from tools import tas_lift_fit
except ImportError:
	import tas_lift_fit

START_ABOVE = 0.05
SEAM_DISTANCES = (0.0, 0.01, 0.02, 0.03, 0.05, 0.08, 0.12, 0.20, 0.35)
SEAM_SPARE = 1.0                # a seam must be this much longer than the walk
LIMITS = {
	"p1": 4, "p1_inr": 0.6,     # the largest exact triangles
	"p3": 3, "p3_inr": 0.4,     # the flattest near triangles
	"p4": 1,                    # the slope triangles with the largest inradius
	"p5_inr": 0.4,              # the largest exact triangle of each other material
	"seam": SEAM_DISTANCES,     # P2 distances from the seam (m)
	"seam_extra": (),           # more P2 distances (m), TAS_ZONE_SEAM_CM of the scenario
}

MIN_LIFT_TICKS = 20
LATE = 3                        # a window later than W0 + LATE ticks is not a good LIFT
CLEAN_EDGE = 0.30
CLEAN_OTHER = 0.46
MIN_CLEAN_EXACT = 4
MIN_CLEAN_TRIS = 3
MIN_INEXACT = 3
BAND_LIMIT = 0.25
BAND_LIMIT_WIDE = 0.9
WIDE_EDGE = 0.375               # a planned P2 distance (m) this far from the seam marks the widened round (40, 60, 90 cm)

F = r"(-?\d+(?:\.\d+)?)"
V = r"%s,%s,%s" % (F, F, F)
SUMMARY = re.compile(r"^floorscan r=(\S+) tris=(\d+) exact=(\d+) near=(\d+) slope=(\d+)$")
TRI = re.compile(r"^floorscan (exact|near|slope) tri=(\d+) inr=(\S+) tilt=(\S+) mtl=(\S+) v=%s;%s;%s$" % (V, V, V))
SEAM = re.compile(r"^floorscan seam tri=(\d+) tri2=(\d+) p=%s q=%s$" % (V, V))
FLOOR = re.compile(r"^floor pos=%s tri=(\d+) y=([0-9A-Fa-f]{8}) ([0-9A-Fa-f]{8}) ([0-9A-Fa-f]{8}) exact=(\d+) tilt=(\S+) mtl=(\S+) flags=\S+ edge=(\S+) other=(\S+)$" % V)
FLOOR_NONE = re.compile(r"^floor pos=\S+ none$")
PREFIX = "[tas_editor] "


def _from_bits(word):
	return struct.unpack("<f", struct.pack("<I", int(word, 16)))[0]


def _body(line):
	line = line.rstrip("\r\n")
	return line[len(PREFIX):] if line.startswith(PREFIX) else line


def parse_scan(lines):
	"""{"summary": {r, tris, exact, near, slope}, "exact": [tri], "near": [tri], "slope": [tri], "seams": [seam]} in the
	order of the lines; tri = {id, inr, tilt, mtl, v: [(x, y, z)] * 3}, seam = {tri, tri2, p, q}. Other lines are skipped;
	a scan without its summary line raises ValueError."""
	scan = {"summary": None, "exact": [], "near": [], "slope": [], "seams": []}
	for line in lines:
		body = _body(line)
		match = SUMMARY.match(body)
		if match:
			scan["summary"] = {"r": float(match.group(1)), "tris": int(match.group(2)), "exact": int(match.group(3)),
				"near": int(match.group(4)), "slope": int(match.group(5))}
			continue
		match = TRI.match(body)
		if match:
			g = match.groups()
			v = [tuple(float(x) for x in g[5 + 3 * k:8 + 3 * k]) for k in range(3)]
			scan[g[0]].append({"id": int(g[1]), "inr": float(g[2]), "tilt": float(g[3]), "mtl": g[4], "v": v})
			continue
		match = SEAM.match(body)
		if match:
			g = match.groups()
			scan["seams"].append({"tri": int(g[0]), "tri2": int(g[1]), "p": tuple(float(x) for x in g[2:5]),
				"q": tuple(float(x) for x in g[5:8])})
	if scan["summary"] is None:
		raise ValueError("no floorscan summary line")
	return scan


def parse_floor(line):
	"""{pos, tri, ys, exact, tilt, mtl, edge, other} of a floor line (ys: the three vertex heights, from the bits of
	the floats), {"none": True} of a floor line without a triangle, None for any other line."""
	body = _body(line)
	match = FLOOR.match(body)
	if match:
		g = match.groups()
		return {"pos": tuple(float(x) for x in g[0:3]), "tri": int(g[3]), "ys": tuple(_from_bits(w) for w in g[4:7]),
			"exact": int(g[7]), "tilt": float(g[8]), "mtl": g[9], "edge": float(g[10]), "other": float(g[11])}
	if FLOOR_NONE.match(body):
		return {"none": True}
	return None


# --- plan geometry -------------------------------------------------------------------------------------------------

def _plan(p):
	return p[0], p[2]


def _edge_distance_signed(t, x, z):
	"""The smallest signed plan distance from (x, z) to the triangle's edge lines, positive inside."""
	a, b, c = (_plan(p) for p in t["v"])
	area2 = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])
	sign = 1.0 if area2 > 0 else -1.0
	best = None
	for p, q in ((a, b), (b, c), (c, a)):
		ex, ez = q[0] - p[0], q[1] - p[1]
		length = math.hypot(ex, ez)
		if length == 0:
			continue
		d = sign * (ex * (z - p[1]) - ez * (x - p[0])) / length
		best = d if best is None else min(best, d)
	return best if best is not None else -1.0


def _height(t, x, z):
	"""The height of the triangle's plane at (x, z) (the first vertex's height for a triangle without plan area)."""
	(ax, ay, az), (bx, by, bz), (cx, cy, cz) = t["v"]
	det = (bx - ax) * (cz - az) - (cx - ax) * (bz - az)
	if det == 0:
		return ay
	u = ((x - ax) * (cz - az) - (cx - ax) * (z - az)) / det
	w = ((bx - ax) * (z - az) - (x - ax) * (bz - az)) / det
	return ay + u * (by - ay) + w * (cy - ay)


def _incentre(t):
	a, b, c = t["v"]
	la, lb, lc = math.dist(b, c), math.dist(c, a), math.dist(a, b)
	total = la + lb + lc
	if total == 0:
		return a
	return tuple((la * a[k] + lb * b[k] + lc * c[k]) / total for k in range(3))


def _unit(dx, dz):
	length = math.hypot(dx, dz)
	return (dx / length, dz / length) if length > 0 else (0.0, 0.0)


def _spot(label, cls, t, x, z, direction, walk_len, **extra):
	"""A spot whose target is (x, z) on the triangle t, with the start walk_len back along direction."""
	dx, dz = direction
	sx, sz = x - dx * walk_len, z - dz * walk_len
	spot = {"label": label, "cls": cls, "target": (x, _height(t, x, z), z), "start": (sx, _height(t, sx, sz) + START_ABOVE, sz),
		"dir": (dx, dz), "tri": t["id"]}
	spot.update(extra)
	return spot


def _centre_spot(label, cls, t, walk_len):
	"""The triangle's incentre, walked to along its longest plan edge; of the two senses the one whose start lies
	farther inside the triangle."""
	v = [_plan(p) for p in t["v"]]
	p, q = max(((v[0], v[1]), (v[1], v[2]), (v[2], v[0])), key=lambda e: math.hypot(e[1][0] - e[0][0], e[1][1] - e[0][1]))
	ux, uz = _unit(q[0] - p[0], q[1] - p[1])
	x, _, z = _incentre(t)
	best = max(((ux, uz), (-ux, -uz)), key=lambda d: _edge_distance_signed(t, x - d[0] * walk_len, z - d[1] * walk_len))
	return _spot(label, cls, t, x, z, best, walk_len)


def shared_edges(exact):
	"""The seams between the listed exact triangles: edges whose two ends are equal as floats in (x, z) in two
	triangles of one height (design 14.2's seam rule). The scan's seam lines are only the 20 longest of all exact
	triangles, mostly thin strips that are not listed, so the seams of the listed triangles are found here too."""
	edges, seams = {}, []
	for t in exact:
		v = t["v"]
		for a, b in ((0, 1), (1, 2), (2, 0)):
			key = (frozenset((_plan(v[a]), _plan(v[b]))), v[0][1])
			if len(key[0]) == 2:
				edges.setdefault(key, []).append((t, v[a], v[b]))
	for found in edges.values():
		if len(found) == 2:
			(t1, p, q), (t2, _, _) = found
			seams.append({"tri": t1["id"], "tri2": t2["id"], "p": p, "q": q})
	return seams


def _seam_spots(scan, walk_len, distances):
	"""The P2 spots of the longest usable seam (the scan's seam lines and shared_edges() of its exact lines), []
	when none is usable: both triangles are exact triangles of the scan, the seam is at least walk_len + SEAM_SPARE
	long, and every walk (start and target at each distance) lies inside the triangle with the larger inradius (on
	a tie the seam's first triangle)."""
	for _, spots in _usable_seams(scan["exact"], scan["seams"], walk_len, distances):
		return spots
	return []


def _usable_seams(exact_tris, seam_lines, walk_len, distances):
	"""(seam, P2 spots) of every usable seam, longest first, by the rule of _seam_spots; exact_tris are the exact
	triangles that may hold a seam, seam_lines the scan's seam lines."""
	exact = dict((t["id"], t) for t in exact_tris)
	seams = sorted(list(seam_lines) + shared_edges(exact_tris), key=lambda s: -math.hypot(s["q"][0] - s["p"][0], s["q"][2] - s["p"][2]))
	for seam in seams:
		t1, t2 = exact.get(seam["tri"]), exact.get(seam["tri2"])
		if t1 is None or t2 is None:
			continue
		(px, pz), (qx, qz) = _plan(seam["p"]), _plan(seam["q"])
		if math.hypot(qx - px, qz - pz) < walk_len + SEAM_SPARE:
			continue
		side = t2 if t2["inr"] > t1["inr"] else t1
		ux, uz = _unit(qx - px, qz - pz)
		nx, nz = -uz, ux
		mx, mz = (px + qx) / 2, (pz + qz) / 2
		ix, _, iz = _incentre(side)
		if (ix - mx) * nx + (iz - mz) * nz < 0:
			nx, nz = -nx, -nz
		spots = []
		for d in distances:
			x, z = mx + ux * walk_len / 2 + nx * d, mz + uz * walk_len / 2 + nz * d
			spots.append(_spot("p2_%d" % int(round(d * 100)), "P2", side, x, z, (ux, uz), walk_len, d=d))
		inside = all(_edge_distance_signed(side, x, z) >= -1e-6 for s in spots
			for x, z in ((s["target"][0], s["target"][2]), (s["start"][0], s["start"][2])))
		if inside:
			yield seam, spots


def plan_spots(scan, walk_len, limits=None):
	"""[{label, cls, target, start, dir, tri}] of the classes P1 to P5 (design 8.3; P2 spots also carry d, their
	planned distance from the seam). limits overrides entries of LIMITS."""
	lim = dict(LIMITS)
	lim.update(limits or {})
	spots = []
	p1 = [t for t in sorted(scan["exact"], key=lambda t: (-t["inr"], t["id"])) if t["inr"] >= lim["p1_inr"]][:lim["p1"]]
	spots += [_centre_spot("p1_%d" % i, "P1", t, walk_len) for i, t in enumerate(p1)]
	distances = sorted(set(round(d, 4) for d in tuple(lim["seam"]) + tuple(lim["seam_extra"])))
	spots += _seam_spots(scan, walk_len, distances)
	p3 = [t for t in sorted(scan["near"], key=lambda t: (t["tilt"], t["id"])) if t["inr"] >= lim["p3_inr"]][:lim["p3"]]
	spots += [_centre_spot("p3_%d" % i, "P3", t, walk_len) for i, t in enumerate(p3)]
	p4 = sorted(scan["slope"], key=lambda t: (-t["inr"], t["id"]))[:lim["p4"]]
	spots += [_centre_spot("p4_%d" % i, "P4", t, walk_len) for i, t in enumerate(p4)]
	first = p1[0]["mtl"] if p1 else None
	used = set(t["id"] for t in p1)
	largest = {}
	for t in sorted(scan["exact"], key=lambda t: (-t["inr"], t["id"])):
		if t["mtl"] != first and t["inr"] >= lim["p5_inr"] and t["mtl"] not in largest:
			largest[t["mtl"]] = t
	p5 = [t for _, t in sorted(largest.items()) if t["id"] not in used]
	spots += [_centre_spot("p5_%d" % i, "P5", t, walk_len) for i, t in enumerate(p5)]
	return spots


# --- results and the gate -------------------------------------------------------------------------------------------

def classify(run):
	"""LIFT: a window with opposite=against and at least MIN_LIFT_TICKS lift ticks; WINDOW: any other window;
	STALL: no window after 60 ticks; ZERO: the residual reached 0; VOID: none of these."""
	window = run.get("window")
	if window:
		return "LIFT" if window["opposite"] == "against" and run.get("lift_ticks", 0) >= MIN_LIFT_TICKS else "WINDOW"
	if run.get("stall"):
		return "STALL"
	if run.get("zero"):
		return "ZERO"
	return "VOID"


def _round_up_cm(x):
	return math.ceil(round(x * 100, 6)) / 100


def widened(rows):
	"""True when a P2 row was planned (its "d", not its measured edge) at least WIDE_EDGE from the seam: the rows
	include the widened round (TAS_ZONE_SEAM_CM=40,60,90)."""
	return any(r["cls"] == "P2" and r.get("d") is not None and r["d"] >= WIDE_EDGE for r in rows)


def gate(rows, final=False, wide=None):
	"""The gate of design 8.5 over rows [{label, cls, result, W, exact, tilt, mtl, edge, other, tri, d}] (VOID rows are
	ignored). final: the rows of both levels after the one allowed widening; then a missing P3 class waives the
	minimum number of exact=0 spots (design 8.5, last paragraph). wide: the widened round has run, so G4's limit is
	BAND_LIMIT_WIDE; None takes it from the planned P2 distances (widened(rows)). The measured edge never sets it: it is
	the distance to the edge of whatever triangle the actor stands on. Returns {G1, G2, G3, G4, W0, d_bad, b, verdict,
	why}."""
	if wide is None:
		wide = widened(rows)
	rows = [r for r in rows if r.get("result") != "VOID"]
	control = [r for r in rows if r["cls"] == "C0"]
	g1 = bool(control) and all(r["result"] == "LIFT" and r.get("exact") == 1 for r in control)
	w0 = control[0].get("W") if g1 else None

	def good(r):
		return r["result"] == "LIFT" and w0 is not None and r.get("W") is not None and r["W"] <= w0 + LATE

	def clean(r):
		return r.get("edge") is not None and r.get("other") is not None and r["edge"] >= CLEAN_EDGE and r["other"] >= CLEAN_OTHER

	notes = []
	clean_exact = [r for r in rows if r.get("exact") == 1 and clean(r)]
	failing = [r for r in clean_exact if not good(r)]
	g2_count = len(clean_exact) >= MIN_CLEAN_EXACT and len(set(r["tri"] for r in clean_exact)) >= MIN_CLEAN_TRIS
	g2 = g2_count and not failing

	inexact = [r for r in rows if r.get("exact") == 0]
	inexact_lift = [r for r in inexact if r["result"] == "LIFT"]
	waived = final and not any(r["cls"] == "P3" for r in rows)
	g3_count = len(inexact) >= MIN_INEXACT or waived
	if waived:
		notes.append("no P3 spot in either level: G3 is judged on the %d exact=0 spots that exist, the boundary to nearly flat "
			"was tested only down to tilt %s" % (len(inexact), min(("%.3e" % r["tilt"] for r in inexact if r.get("tilt") is not None),
			key=float, default="none")))
	g3 = g3_count and not inexact_lift

	seam = [r for r in rows if r["cls"] == "P2"]
	bad = [r for r in seam if not good(r)]
	d_bad = max([r["edge"] for r in bad if r.get("edge") is not None] or [0.0])
	limit = BAND_LIMIT_WIDE if wide else BAND_LIMIT
	beyond = [r for r in seam if good(r) and r.get("edge") is not None and r["edge"] > d_bad]
	g4 = bool(beyond) and d_bad < limit
	b = _round_up_cm(max(0.02, d_bad + 0.02))

	def result(verdict, why):
		return {"G1": g1, "G2": g2, "G3": g3, "G4": g4, "W0": w0, "d_bad": d_bad, "b": b, "verdict": verdict,
			"why": "; ".join([why] + notes)}

	if not g1:
		return result("STOP", "G1: the control spot C0 is not a LIFT on an exact floor (%s): an environment problem, repeat "
			"once; the theory is not judged" % (", ".join("%s exact=%s" % (r["result"], r.get("exact")) for r in control) or "no C0 row"))
	if inexact_lift:
		return result("STOP", "G3: exact=0 spots lift: %s; the theory is refuted" % ", ".join(r["label"] for r in inexact_lift))
	if seam and d_bad >= BAND_LIMIT_WIDE:
		return result("STOP", "G4: P2 fails at %.2f m, the band exceeds %.1f m" % (d_bad, BAND_LIMIT_WIDE))
	short = []
	if not g2_count:
		short.append("clean exact spots %d on %d triangles (need %d on %d)" % (len(clean_exact), len(set(r["tri"] for r in clean_exact)),
			MIN_CLEAN_EXACT, MIN_CLEAN_TRIS))
	if not g3_count:
		short.append("exact=0 spots %d (need %d)" % (len(inexact), MIN_INEXACT))
	if not seam:
		short.append("no P2 spot")
	if short:
		return result("RECALIBRATE", "too few usable spots: %s; run the other level, or widen the scan radius once (80)" % "; ".join(short))
	if failing:
		materials = set(r.get("mtl") for r in failing)
		if len(materials) == 1:
			mtl = next(iter(materials))
			if len(failing) >= 2 and not any(r["result"] == "LIFT" and r.get("mtl") == mtl for r in rows) and g4:
				return result("RECALIBRATE", "G2: every failing clean exact spot is on %s (%d spots, no LIFT on it): put it into the "
					"exclusion list and GO; tell the user" % (mtl, len(failing)))
		return result("STOP", "G2: clean exact spots fail with no single-material explanation: %s; the theory is refuted"
			% ", ".join("%s %s W=%s" % (r["label"], r["result"], r.get("W")) for r in failing))
	if not g4:
		if limit == BAND_LIMIT:
			return result("RECALIBRATE", "G4: P2 still fails at %.2f m (limit %.2f): one more start with TAS_ZONE_SEAM_CM=40,60,90"
				% (d_bad, BAND_LIMIT))
		return result("STOP", "G4: P2 still fails at %.2f m after the widening (limit %.1f); the theory is refuted" % (d_bad, BAND_LIMIT_WIDE))
	return result("GO", "G1 to G4 hold: W0=%s, d_bad=%.2f m, b=%.2f m" % (w0, d_bad, b))


# --- round 2 (design 8.8; plan Task 4b) ------------------------------------------------------------------------------

FORWARD = 1
BACK_KEY = 2
V1_FIRST = 20                   # the key release is record 20 or later ...
V1_AFTER = 13                   # ... and at least 13 records follow it
V2_SPAN = 15                    # the steady walk: records release - 15 to release - 1
V2_DV = 0.05
V2_VY = 0.02
FLAT_TILT = 1e-3                # V2's vertical speed and V4's depth apply on a floor with a smaller tilt
V3_BRAKE = 0.80
V4_DEPTH = (-0.002, 0.020)
V4_SPAN = (5, 12)               # the median height of records release + 5 to release + 12
REST = 12                       # the rest place is record release + 12
V5_OFF = 0.02
JUMP_VY = 1.0
FREE_VH = 1e-6
NEAR_CLASSES = ("character", "shell", "breakable")
NEAR_DIST = 2.0
WHEEL_R = 0.35
MIN_CLEAN_TRIS2 = 8
MIN_MATERIALS2 = 3
MIN_INEXACT_TRIS2 = 3
MIN_SEAM_ROWS = 6
MIN_SEAM_BEYOND = 2
SEAM_EDGE_TOL = 0.01
SEAM_OTHER_TOL = 0.01
BAND_LIMIT2 = 0.60
FIRST_LEVEL = "l01_escape"
MIN_SECOND_LEVEL_TRIS = 2
RESULTS = ("LIFT", "ROOF", "WINDOW", "STALL", "ZERO", "VOID")
LIMITS2 = {"p1": 10, "p1_inr": 0.6, "p5": 4, "p5_inr": 0.4, "p3": 0, "p3_inr": 0.4, "p4": 0, "seams": 2,
	"seam": (0.0, 0.02, 0.04, 0.06, 0.08, 0.10, 0.14, 0.20), "seam_extra": ()}
ROUND1_LEVELS = ("bar", "cordon")
# The tracked copies of the experiment's input files (rf-review I2): read when <OUT_DIR> has no copy.
TRACKED_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "tas_tests", "elev_zone")


def fixture_path(out_dir, name, tracked_dir=None):
	"""<out_dir>/<name> when that file exists, else the tracked copy <tracked_dir>/<name> (TRACKED_DIR by default)."""
	path = os.path.join(out_dir, name)
	if os.path.isfile(path):
		return path
	return os.path.join(TRACKED_DIR if tracked_dir is None else tracked_dir, name)
OBJECT = re.compile(r"^object class=(\S+) name=(\S+) section=\S* pos=\S+ dist=(\S+)$")


def parse_objects(lines):
	"""[{cls, name, dist}] of the "[tas_editor] object" lines of tas_editor_dev objects, in their order."""
	found = []
	for line in lines:
		match = OBJECT.match(_body(line))
		if match:
			found.append({"cls": match.group(1), "name": match.group(2), "dist": float(match.group(3))})
	return found


def seam_distance(p, q, x, z):
	"""The plan distance from (x, z) to the segment p-q (p and q are (x, y, z))."""
	(px, pz), (qx, qz) = _plan(p), _plan(q)
	ex, ez = qx - px, qz - pz
	length2 = ex * ex + ez * ez
	t = 0.0 if length2 == 0 else max(0.0, min(1.0, ((x - px) * ex + (z - pz) * ez) / length2))
	return math.hypot(x - (px + t * ex), z - (pz + t * ez))


def merge_scans(scans):
	"""One scan of several: the exact, near and slope triangles without repeated ids and the seams without repeated
	triangle pairs, in the order of the scans; the summary is the first scan's."""
	merged = {"summary": scans[0]["summary"] if scans else None, "exact": [], "near": [], "slope": [], "seams": []}
	seen = set()
	for scan in scans:
		for kind in ("exact", "near", "slope"):
			for t in scan[kind]:
				if (kind, t["id"]) not in seen:
					seen.add((kind, t["id"]))
					merged[kind].append(t)
		for seam in scan["seams"]:
			key = ("seam", frozenset((seam["tri"], seam["tri2"])))
			if key not in seen:
				seen.add(key)
				merged["seams"].append(seam)
	return merged


def _vh(r):
	return math.hypot(r["vel.x"], r["vel.z"])


def _holds(r, key):
	return bool(r["mstate_wishful"] & key)


def arrival(records, floor, has_window):
	"""How the actor arrived (design 8.8.3, V1 to V6) from the trace records of one probe run.
	floor = {"tilt": float | None, "ys": three heights | None, "pos": (x, y, z) | None} of the run's floor line.
	Returns {release, rest, depth, steady, walk_vy, brake, air_vh, floor_off, why, roof}: why lists the failed rules
	(empty for a valid arrival), roof is a contact in the flight (V6) or, with a window, a floor line away from the
	rest place (V5)."""
	release = next((i for i in range(1, len(records)) if not _holds(records[i], FORWARD) and _holds(records[i - 1], FORWARD)), None)
	if release is None or release < V1_FIRST or release + V1_AFTER >= len(records):
		return {"release": None, "rest": None, "depth": None, "steady": None, "walk_vy": None, "brake": None, "air_vh": None,
			"floor_off": None, "why": ["no key release"], "roof": False}
	why = []
	tilt = floor.get("tilt")
	flat = tilt is not None and tilt < FLAT_TILT
	steady = max(math.hypot(records[i + 1]["vel.x"] - records[i]["vel.x"], records[i + 1]["vel.z"] - records[i]["vel.z"])
		for i in range(release - V2_SPAN, release - 1))
	if steady > V2_DV:
		why.append("walk dv %.3f" % steady)
	walk_vy = max(abs(records[i]["vel.y"]) for i in range(release - V2_SPAN, release))
	if flat and walk_vy > V2_VY:
		why.append("walk vy %.3f" % walk_vy)
	brake = max(_vh(records[i]) - _vh(records[i + 1]) for i in range(release - 1, release + 4))
	if brake > V3_BRAKE:
		why.append("brake %.3f" % brake)
	depth = None
	if floor.get("ys") and flat:
		depth = sum(floor["ys"]) / 3.0 - statistics.median(records[i]["pos.y"] for i in range(release + V4_SPAN[0], release + V4_SPAN[1] + 1))
		if not V4_DEPTH[0] <= depth <= V4_DEPTH[1]:
			why.append("depth %.4f" % depth)
	rest_record = records[release + REST]
	rest = (rest_record["pos.x"], rest_record["pos.z"])
	floor_off = None
	if floor.get("pos"):
		floor_off = math.hypot(floor["pos"][0] - rest[0], floor["pos"][2] - rest[1])
		if floor_off > V5_OFF and not has_window:
			why.append("floor line %.3f m from the rest place" % floor_off)
	air_vh = None
	jump = next((i for i in range(release, len(records)) if records[i]["vel.y"] > JUMP_VY), None)
	if jump is not None:
		engage = next((i for i in range(jump, len(records)) if _holds(records[i], BACK_KEY)), len(records) - 1)
		air_vh = max(_vh(records[i]) for i in range(jump, engage + 1))
	roof = (air_vh is not None and air_vh > FREE_VH) or (has_window and floor_off is not None and floor_off > V5_OFF)
	return {"release": release, "rest": rest, "depth": depth, "steady": steady, "walk_vy": walk_vy, "brake": brake,
		"air_vh": air_vh, "floor_off": floor_off, "why": why, "roof": roof}


def judge(base, has_window, arr, objects, near_dist=NEAR_DIST):
	"""(result, why) of a run (design 8.8.3): VOID for a failed arrival, LIFT, ROOF for a window with a contact in the
	flight, VOID for an object of NEAR_CLASSES within near_dist (default NEAR_DIST, the gate's), else base (classify()
	of the run); why is a list of texts."""
	if arr["why"]:
		return "VOID", list(arr["why"])
	if base == "LIFT":
		return "LIFT", []
	if has_window and arr["roof"]:
		texts = []
		if arr.get("air_vh") is not None and arr["air_vh"] > FREE_VH:
			texts.append("flight vh %.3e" % arr["air_vh"])
		if arr.get("floor_off") is not None and arr["floor_off"] > V5_OFF:
			texts.append("floor line %.3f m from the rest place" % arr["floor_off"])
		return "ROOF", texts
	near = [o for o in objects if o["cls"] in NEAR_CLASSES and o["dist"] <= near_dist]
	if near:
		return "VOID", ["object near: %s %.2f" % (o["name"], o["dist"]) for o in near]
	return base, []


def late_lift(r, w0):
	"""(result, why) of a gate row under V7 for late LIFTs (design 8.8.3): a LIFT whose window came later than w0 + LATE
	(the lateness of G2) with an object of NEAR_CLASSES within NEAR_DIST in its objects is VOID; every other row, an
	on-time LIFT and a row without objects data (round 1) keep their result and why."""
	keep = (r["result"], r.get("why") or [])
	if r["result"] != "LIFT" or w0 is None or r.get("W") is None or r["W"] <= w0 + LATE or r.get("objects") is None:
		return keep
	near = [o for o in r["objects"] if o["cls"] in NEAR_CLASSES and o["dist"] <= NEAR_DIST]
	if not near:
		return keep
	return "VOID", ["late LIFT, object near: %s %.2f" % (o["name"], o["dist"]) for o in near]


def _left_out(t, skip_tris, skip_y):
	return t["id"] in skip_tris or any(abs(t["v"][0][1] - y) <= 0.001 for y in skip_y)


def plan_round2(scan, walk_len, skip_tris=(), skip_y=(), limits=None):
	"""The spots of round 2 (design 8.8.2) as plan_spots, in the order P1, P5, P3, P4, P2. An exact triangle whose id is
	in skip_tris or whose first vertex height is within 0.001 of a value of skip_y is left out (for P1, P5 and both
	triangles of a seam). P5: per material other than the first P1 spot's, its largest left triangle that is not a P1
	spot, at most "p5", largest inradius first. P2: the first "seams" usable seams, longest first, each triangle pair
	once; labels p2a_<cm>, p2b_<cm>; a P2 spot also has "seam": {tri, tri2, p, q}. limits overrides entries of LIMITS2."""
	lim = dict(LIMITS2)
	lim.update(limits or {})
	skip_tris = set(skip_tris)
	exact = [t for t in sorted(scan["exact"], key=lambda t: (-t["inr"], t["id"])) if not _left_out(t, skip_tris, skip_y)]
	p1 = [t for t in exact if t["inr"] >= lim["p1_inr"]][:lim["p1"]]
	spots = [_centre_spot("p1_%d" % i, "P1", t, walk_len) for i, t in enumerate(p1)]
	first = p1[0]["mtl"] if p1 else None
	used = set(t["id"] for t in p1)
	largest = {}
	for t in exact:
		if t["mtl"] != first and t["id"] not in used and t["inr"] >= lim["p5_inr"] and t["mtl"] not in largest:
			largest[t["mtl"]] = t
	p5 = sorted(largest.values(), key=lambda t: (-t["inr"], t["id"]))[:lim["p5"]]
	spots += [_centre_spot("p5_%d" % i, "P5", t, walk_len) for i, t in enumerate(p5)]
	p3 = [t for t in sorted(scan["near"], key=lambda t: (t["tilt"], t["id"])) if t["inr"] >= lim["p3_inr"]][:lim["p3"]]
	spots += [_centre_spot("p3_%d" % i, "P3", t, walk_len) for i, t in enumerate(p3)]
	p4 = sorted(scan["slope"], key=lambda t: (-t["inr"], t["id"]))[:lim["p4"]]
	spots += [_centre_spot("p4_%d" % i, "P4", t, walk_len) for i, t in enumerate(p4)]
	distances = sorted(set(round(d, 4) for d in tuple(lim["seam"]) + tuple(lim["seam_extra"])))
	pairs = set()
	for seam, seam_spots in _usable_seams(exact, scan["seams"], walk_len, distances):
		if len(pairs) >= lim["seams"]:
			break
		pair = frozenset((seam["tri"], seam["tri2"]))
		if pair in pairs:
			continue
		letter = "abcdefghijklmnopqrstuvwxyz"[len(pairs)]
		pairs.add(pair)
		info = {"tri": seam["tri"], "tri2": seam["tri2"], "p": tuple(seam["p"]), "q": tuple(seam["q"])}
		spots += [dict(s, label="p2%s_%d" % (letter, int(round(s["d"] * 100))), seam=info) for s in seam_spots]
	return spots


def gate2(rows, one_level=False):
	"""The gate of design 8.8.4 over the rows of both rounds ({label, cls, result, W, exact, mtl, edge, other, tri,
	level_name, s, round, objects}; a missing level_name is FIRST_LEVEL, a missing round 1). Once W0 is known each row
	goes through late_lift (V7 for a late LIFT). Returns {G1 .. G5, W0, clean, materials, seam_rows, d_bad, b, verdict,
	why}; verdict is GO, GO_MATERIAL, MORE, STOP_ENV or STOP_REFUTED."""
	def level(r):
		return r.get("level_name") or FIRST_LEVEL

	def tri(r):
		return (level(r), r.get("tri"))

	top = max([r.get("round") or 1 for r in rows] or [1])
	control = [r for r in rows if r["cls"] == "C0" and (r.get("round") or 1) == top]
	g1 = bool(control) and all(r["result"] == "LIFT" and r.get("exact") == 1 for r in control)
	w0 = control[0].get("W") if g1 else None
	rows = [dict(r, result=result, why=why) for r in rows for result, why in [late_lift(r, w0)]]

	def good(r):
		return r["result"] == "LIFT" and w0 is not None and r.get("W") is not None and r["W"] <= w0 + LATE

	def clean(r):
		return r.get("edge") is not None and r.get("other") is not None and r["edge"] >= CLEAN_EDGE and r["other"] >= CLEAN_OTHER

	judged = [r for r in rows if r["result"] not in ("VOID", "ROOF")]
	clean_exact = [r for r in judged if r.get("exact") == 1 and clean(r)]
	failing = [r for r in clean_exact if not good(r)]
	good_clean = [r for r in clean_exact if good(r)]
	clean_tris = set(tri(r) for r in good_clean)
	materials = set(r.get("mtl") for r in good_clean)
	g2 = not failing and len(clean_tris) >= MIN_CLEAN_TRIS2 and len(materials) >= MIN_MATERIALS2

	inexact = [r for r in judged if r.get("exact") == 0]
	inexact_window = [r for r in inexact if r.get("W") is not None]
	inexact_tris = set(tri(r) for r in inexact)
	g3 = not inexact_window and len(inexact_tris) >= MIN_INEXACT_TRIS2

	seam = [r for r in judged if r["cls"] == "P2" and r.get("exact") == 1 and r.get("s") is not None and r.get("edge") is not None
		and r.get("other") is not None and abs(r["edge"] - r["s"]) <= SEAM_EDGE_TOL and r["other"] >= math.hypot(WHEEL_R, r["s"]) - SEAM_OTHER_TOL]
	d_bad = max([r["s"] for r in seam if not good(r)] or [0.0])
	beyond = [r for r in seam if good(r) and r["s"] > d_bad]
	g4 = len(seam) >= MIN_SEAM_ROWS and len(beyond) >= MIN_SEAM_BEYOND and d_bad < BAND_LIMIT2
	b = _round_up_cm(max(0.02, d_bad + 0.02))

	second = [t for t in clean_tris if t[0] != FIRST_LEVEL]
	g5 = one_level or len(second) >= MIN_SECOND_LEVEL_TRIS

	def result(verdict, why):
		texts = [why] + (["one level"] if one_level else [])
		return {"G1": g1, "G2": g2, "G3": g3, "G4": g4, "G5": g5, "W0": w0, "clean": len(clean_tris), "materials": len(materials),
			"seam_rows": len(seam), "d_bad": d_bad, "b": b, "verdict": verdict, "why": "; ".join(texts)}

	if not g1:
		return result("STOP_ENV", "G1: the control C0 of round %d is not a LIFT on an exact floor (%s): repeat once; the theory is "
			"not judged" % (top, ", ".join("%s %s exact=%s" % (r["label"], r["result"], r.get("exact")) for r in control) or "no C0 row"))
	if inexact_window:
		return result("STOP_REFUTED", "G3: exact=0 rows have a window: %s" % ", ".join("%s %s W=%s" % (r["label"], r["result"], r["W"])
			for r in inexact_window))
	material = None
	if failing:
		names = set(r.get("mtl") for r in failing)
		name = next(iter(names))
		if len(names) == 1 and len(failing) >= 2 and not any(good(r) and r.get("mtl") == name for r in judged):
			material = name
		else:
			return result("STOP_REFUTED", "G2: judged clean exact rows are not good: %s" % ", ".join("%s %s W=%s" % (r["label"], r["result"],
				r.get("W")) for r in failing))
	if d_bad >= BAND_LIMIT2:
		return result("STOP_REFUTED", "G4: a seam row is not good at s=%.2f m (limit %.2f)" % (d_bad, BAND_LIMIT2))
	short = []
	if len(clean_tris) < MIN_CLEAN_TRIS2:
		short.append("clean exact triangles %d (need %d)" % (len(clean_tris), MIN_CLEAN_TRIS2))
	if len(materials) < MIN_MATERIALS2:
		short.append("materials %d (need %d)" % (len(materials), MIN_MATERIALS2))
	if len(inexact_tris) < MIN_INEXACT_TRIS2:
		short.append("exact=0 triangles %d (need %d)" % (len(inexact_tris), MIN_INEXACT_TRIS2))
	if len(seam) < MIN_SEAM_ROWS:
		short.append("seam rows %d (need %d)" % (len(seam), MIN_SEAM_ROWS))
	if len(beyond) < MIN_SEAM_BEYOND:
		short.append("good seam rows beyond d_bad %d (need %d)" % (len(beyond), MIN_SEAM_BEYOND))
	if not g5:
		short.append("clean triangles on a level other than %s %d (need %d)" % (FIRST_LEVEL, len(second), MIN_SECOND_LEVEL_TRIS))
	if short:
		return result("MORE", "short: %s" % "; ".join(short))
	if material is not None:
		return result("GO_MATERIAL", "every failing clean exact row is on %s (%d rows, no good row on it): exclude it; tell the user"
			% (material, len(failing)))
	return result("GO", "G1 to G5 hold: W0=%s, d_bad=%.2f m, b=%.2f m" % (w0, d_bad, b))


def gate2_line(g):
	"""The gate line of gate2()'s result."""
	return "gate2 %s G1=%d G2=%d G3=%d G4=%d G5=%d W0=%s clean=%d materials=%d seam_rows=%d d_bad=%.2f b=%.2f (%s)" % (g["verdict"],
		g["G1"], g["G2"], g["G3"], g["G4"], g["G5"], "-" if g["W0"] is None else g["W0"], g["clean"], g["materials"], g["seam_rows"],
		g["d_bad"], g["b"], g["why"])


def _read_scan(path):
	with open(path, "r", encoding="latin-1") as f:
		return parse_scan(f.read().splitlines())


def round1_skips(out_dir, tracked_dir=None):
	"""(scan, skip_tris, skip_y) of the Bar in round 2 (design 8.8.2): both scan files of round 1 merged, every tri and
	planned_tri of the rows of round 1, and the first vertex height of each P1 row's planned triangle. Each file is read
	from out_dir, or from the tracked copy when out_dir has none (fixture_path)."""
	scan = merge_scans([_read_scan(fixture_path(out_dir, "elev_zone_scan_%s.txt" % level, tracked_dir)) for level in ROUND1_LEVELS])
	by_id = dict((t["id"], t) for kind in ("exact", "near", "slope") for t in scan[kind])
	skip_tris, skip_y = set(), []
	for level in ROUND1_LEVELS:
		with open(fixture_path(out_dir, "elev_zone_probe_%s.json" % level, tracked_dir), "r", encoding="ascii") as f:
			for r in json.load(f):
				skip_tris.update(t for t in (r.get("tri"), r.get("planned_tri")) if t is not None)
				t = by_id.get(r.get("planned_tri"))
				if r["cls"] == "P1" and t is not None and t["v"][0][1] not in skip_y:
					skip_y.append(t["v"][0][1])
	return scan, skip_tris, skip_y


def rejudge_round1(out_dir):
	"""The rows of round 1 (<out_dir>/elev_zone_probe_bar.json and _cordon.json) judged again with the rules of design
	8.8.3: the plane's height from the scan triangle of the row's tri, no V5 and V7 (that data was not stored). Each row
	gets round 1, level_name FIRST_LEVEL, result1 (the old result), result, why, depth and s None. Also written to
	<out_dir>/elev_zone_probe_round1.json."""
	scan = merge_scans([_read_scan(os.path.join(out_dir, "elev_zone_scan_%s.txt" % level)) for level in ROUND1_LEVELS])
	by_id = dict((t["id"], t) for kind in ("exact", "near", "slope") for t in scan[kind])
	out = []
	for level in ROUND1_LEVELS:
		with open(os.path.join(out_dir, "elev_zone_probe_%s.json" % level), "r", encoding="ascii") as f:
			old = json.load(f)
		for r in old:
			trace = os.path.join(out_dir, "traces", "elev_zone_probe_elev_%s.txt" % r["label"])
			row = dict(r, round=1, level_name=FIRST_LEVEL, result1=r["result"], depth=None, s=None)
			if not os.path.isfile(trace) or r.get("tilt") is None:
				row.update(result="VOID", why=["no trace file" if not os.path.isfile(trace) else "no tilt"])
			else:
				t = by_id.get(r.get("tri"))
				floor = {"tilt": r["tilt"], "ys": tuple(v[1] for v in t["v"]) if t else None, "pos": None}
				arr = arrival(tas_lift_fit.load(trace), floor, r.get("W") is not None)
				result, why = judge(r["result"], r.get("W") is not None, arr, [])
				row.update(result=result, why=why, depth=arr["depth"])
			out.append(row)
	with open(os.path.join(out_dir, "elev_zone_probe_round1.json"), "w", encoding="ascii", newline="\n") as f:
		json.dump(out, f, indent=1)
	return out


def gate2_rows(out_dir):
	"""The rows of rejudge_round1(out_dir) and of every <out_dir>/elev_zone_probe2_*.json."""
	rows = rejudge_round1(out_dir)
	for path in sorted(glob.glob(os.path.join(out_dir, "elev_zone_probe2_*.json"))):
		with open(path, "r", encoding="ascii") as f:
			rows += json.load(f)
	return rows


def main(argv=None):
	argv = sys.argv[1:] if argv is None else argv
	if len(argv) == 2 and argv[0] == "rejudge":
		rows = rejudge_round1(argv[1])
		for result in RESULTS:
			labels = sorted(r["label"] for r in rows if r["result"] == result)
			if labels:
				print("%s: %s" % (result, ", ".join(labels)))
		print(gate2_line(gate2(rows)))
		return 0
	if len(argv) >= 2 and argv[0] == "gate2" and argv[2:] in ([], ["--one-level"]):
		print(gate2_line(gate2(gate2_rows(argv[1]), one_level=argv[2:] == ["--one-level"])))
		return 0
	print("usage: tas_zone_spots.py rejudge <out_dir> | gate2 <out_dir> [--one-level]", file=sys.stderr)
	return 2


if __name__ == "__main__":
	sys.exit(main())
