"""The probes of the elevator zone experiment (plan 2026-11-24-tas-elevator-zone, Task 4; design 8.2 to 8.5).

The level is chosen by TAS_ZONE_LEVEL (bar, the default, or cordon; elev_zone_common.LEVELS). The spots come from the
level's scan file <OUT_DIR>/elev_zone_scan_<level>.txt (run elev_zone_scan first) through tools/tas_zone_spots.plan_spots
with the walk length of elev_common.start_state; TAS_ZONE_SEAM_CM adds P2 distances (comma-separated, cm). On the Bar
every class is probed and the control C0 comes first (no move, the save's yaw: the walk of elev_lift's walk1); on Cordon
only P1, P3 and P4 (design 8.3, Part B). elev_zone_common.run_probes runs them, at most 16 per game start.

It writes the rows to <OUT_DIR>/elev_zone_probe_<level>.json and prints per spot
	NOTE elev_zone_probe: <label> <cls> <result> W=<n> exact=<0|1> tilt=<..> mtl=<..> edge=<..> other=<..> vh=<..>
and the gate (tas_zone_spots.gate) over the rows of every level probed so far (it reads the other level's file when it
exists; with both levels the gate is final):
	NOTE elev_zone_probe: gate <verdict> G1=.. G2=.. G3=.. G4=.. W0=.. d_bad=.. b=.. (<why>)

Checks: the control spot lifts (Bar only); at most a third of the spots are void; every run has a floor line. The
gate's verdict is a NOTE, not a check.

Round 2 (design 8.8; plan Task 4b), with TAS_ZONE_ROUND=2: the level keys are bar (the default), l05 and l12. On the
Bar the scan is both scan files of round 1 merged, without the triangles round 1 probed and those at the heights of its
P1 triangles (tas_zone_spots.round1_skips), planned by tas_zone_spots.plan_round2 with its default limits, the control
C0 first; on l05 and l12 the level's own scan file (run elev_zone_scan with that key first), no skips, LIMITS_OTHER, no
C0. Labels are r2_<level>_<label>. Each row is judged by the rules of design 8.8.3 (elev_zone_common.round2_fields).
It writes the rows to <OUT_DIR>/elev_zone_probe2_<level>.json and prints per row
	NOTE elev_zone_probe: <label> <cls> <result> W=.. exact=.. tilt=.. mtl=.. edge=.. other=.. vh=.. depth=<mm> s=<m> why=..
then the gate of round 2 (tas_zone_spots.gate2) over the rows of tas_zone_spots.gate2_rows(OUT_DIR) (one_level with
TAS_ZONE_ONE_LEVEL=1), and the count of each result. Checks: the control spot lifts (Bar only); every run has a floor
line; a FAIL per run problem; a FAIL (no gate NOTE) when the files of round 1 are missing.
"""
import json
import os

try:
	from tools import tas_zone_spots
except ImportError:
	import tas_zone_spots

NAME = "elev_zone_probe"
ORDER = 322

CORDON_CLASSES = ("P1", "P3", "P4")
ROUND1_LEVELS = tas_zone_spots.ROUND1_LEVELS
ROUND2_LEVELS = ("bar", "l05", "l12")
LIMITS_OTHER = {"p1": 8, "p1_inr": 0.5, "p5": 3, "p3": 3, "p4": 1, "seams": 0}


def note(text):
	print("NOTE %s: %s" % (NAME, text), flush=True)


def seam_extra(text):
	"""The extra P2 distances in m of TAS_ZONE_SEAM_CM ("40,60,90"); ValueError on a bad entry."""
	return tuple(float(part) / 100.0 for part in text.split(",") if part.strip())


def rows_path(h, level):
	return os.path.join(h.OUT_DIR, "%s_%s.json" % (NAME, level))


def fmt(value, spec="%s"):
	return "-" if value is None else spec % value


def row_note(row):
	return "%s %s %s W=%s exact=%s tilt=%s mtl=%s edge=%s other=%s vh=%s" % (row["label"], row["cls"], row["result"],
		fmt(row["W"]), fmt(row["exact"]), fmt(row["tilt"], "%.3e"), fmt(row["mtl"]), fmt(row["edge"], "%.4f"),
		fmt(row["other"], "%.4f"), fmt(row["vh"], "%.3e"))


def gate_note(g):
	return "gate %s G1=%d G2=%d G3=%d G4=%d W0=%s d_bad=%.2f b=%.2f (%s)" % (g["verdict"], g["G1"], g["G2"], g["G3"], g["G4"],
		fmt(g["W0"]), g["d_bad"], g["b"], g["why"])


def row_note2(row):
	return "%s depth=%s s=%s why=%s" % (row_note(row), fmt(None if row["depth"] is None else row["depth"] * 1000.0, "%.1f"),
		fmt(row["s"], "%.4f"), "; ".join(row["why"]) or "-")


def control_check(rows):
	control = [r for r in rows if r["cls"] == "C0"]
	ok = bool(control) and control[0]["result"] == "LIFT"
	return (ok, "%s: the control spot lifts" % NAME if ok else "%s: the control spot lifts: %s" % (NAME,
		row_note(control[0]) if control else "no C0 row"))


def floor_check(rows):
	no_floor = [r["label"] for r in rows if r["floor_from"] is None]
	return (not no_floor, "%s: every run has a floor line" % NAME if not no_floor
		else "%s: every run has a floor line: none in %s" % (NAME, ", ".join(no_floor)))


def run_round2(h, zc):
	level = os.environ.get("TAS_ZONE_LEVEL", "").strip() or "bar"
	if level not in ROUND2_LEVELS:
		return [(False, "%s: TAS_ZONE_LEVEL=%s is not one of %s in round 2" % (NAME, level, ", ".join(ROUND2_LEVELS)))]
	zc.install(h, level)
	start = zc.elev(h).start_state(h)
	if level == "bar":
		try:
			scan, skip_tris, skip_y = tas_zone_spots.round1_skips(h.OUT_DIR)
		except OSError as e:
			return [(False, "%s: the files of round 1 are missing: %s" % (NAME, e))]
		spots = tas_zone_spots.plan_round2(scan, zc.walk_len(start), skip_tris, skip_y)
		spots.insert(0, {"label": "c0", "cls": "C0", "start": None, "yaw": zc.save_yaw(start), "target": None, "tri": None})
	else:
		scan_path = os.path.join(h.OUT_DIR, "elev_zone_scan_%s.txt" % level)
		if not os.path.isfile(scan_path):
			return [(False, "%s: no scan file %s (run elev_zone_scan with TAS_ZONE_LEVEL=%s first)" % (NAME, scan_path, level))]
		with open(scan_path, "r", encoding="latin-1") as f:
			scan = tas_zone_spots.parse_scan(f.read().splitlines())
		spots = tas_zone_spots.plan_round2(scan, zc.walk_len(start), limits=LIMITS_OTHER)
	spots = [dict(s, label="r2_%s_%s" % (level, s["label"])) for s in spots]
	rows = zc.run_probes(h, NAME, level, spots, round2=True)

	os.makedirs(h.OUT_DIR, exist_ok=True)
	with open(os.path.join(h.OUT_DIR, "%s2_%s.json" % (NAME, level)), "w", encoding="ascii", newline="\n") as f:
		json.dump(rows, f, indent=1)
	for row in rows:
		note(row_note2(row))
	one_level = os.environ.get("TAS_ZONE_ONE_LEVEL", "").strip() == "1"
	try:
		gate_rows, missing = tas_zone_spots.gate2_rows(h.OUT_DIR), None
	except OSError as e:
		gate_rows, missing = None, e
	if gate_rows is not None:
		note(tas_zone_spots.gate2_line(tas_zone_spots.gate2(gate_rows, one_level=one_level)))
	note(", ".join("%d %s" % (sum(1 for r in rows if r["result"] == result), result)
		for result in ("LIFT", "ROOF", "STALL", "WINDOW", "ZERO", "VOID")))

	checks = [control_check(rows)] if level == "bar" else []
	checks.append(floor_check(rows))
	if missing is not None:
		checks.append((False, "%s: the files of round 1 are missing: %s" % (NAME, missing)))
	for problem in sorted(set(r["problem"] for r in rows if r["problem"])):
		checks.append((False, "%s: run problem: %s" % (NAME, problem)))
	return checks


def run(h, options):
	zc = h.scenario_helper("elev_zone_common")
	if os.environ.get("TAS_ZONE_ROUND", "").strip() == "2":
		return run_round2(h, zc)
	level = os.environ.get("TAS_ZONE_LEVEL", "").strip() or "bar"
	if level not in ROUND1_LEVELS:
		return [(False, "%s: TAS_ZONE_LEVEL=%s is not one of %s" % (NAME, level, ", ".join(sorted(ROUND1_LEVELS))))]
	try:
		extra = seam_extra(os.environ.get("TAS_ZONE_SEAM_CM", ""))
	except ValueError:
		return [(False, "%s: TAS_ZONE_SEAM_CM=%s is not a comma-separated list of numbers" % (NAME, os.environ["TAS_ZONE_SEAM_CM"]))]
	scan_path = os.path.join(h.OUT_DIR, "elev_zone_scan_%s.txt" % level)
	if not os.path.isfile(scan_path):
		return [(False, "%s: no scan file %s (run elev_zone_scan with TAS_ZONE_LEVEL=%s first)" % (NAME, scan_path, level))]
	with open(scan_path, "r", encoding="latin-1") as f:
		scan = tas_zone_spots.parse_scan(f.read().splitlines())

	zc.install(h, level)
	c = zc.elev(h)
	start = c.start_state(h)
	spots = tas_zone_spots.plan_spots(scan, zc.walk_len(start), {"seam_extra": extra})
	if level == "bar":
		spots.insert(0, {"label": "c0", "cls": "C0", "start": None, "yaw": zc.save_yaw(start), "target": None, "tri": None})
	else:
		spots = [s for s in spots if s["cls"] in CORDON_CLASSES]
	spots = [dict(s, label="%s_%s" % (level, s["label"])) for s in spots]
	rows = zc.run_probes(h, NAME, level, spots)

	os.makedirs(h.OUT_DIR, exist_ok=True)
	with open(rows_path(h, level), "w", encoding="ascii", newline="\n") as f:
		json.dump(rows, f, indent=1)
	for row in rows:
		note(row_note(row))

	every = []
	for name in sorted(ROUND1_LEVELS):
		if name == level:
			every += rows
		elif os.path.isfile(rows_path(h, name)):
			with open(rows_path(h, name), "r", encoding="ascii") as f:
				every += json.load(f)
	final = all(name == level or os.path.isfile(rows_path(h, name)) for name in ROUND1_LEVELS)
	note(gate_note(tas_zone_spots.gate(every, final=final)))

	checks = []
	if level == "bar":
		checks.append(control_check(rows))
	void = [r["label"] for r in rows if r["result"] == "VOID"]
	ok = 3 * len(void) <= len(rows)
	checks.append((ok, "%s: at most a third of the spots are void" % NAME if ok
		else "%s: at most a third of the spots are void: %d of %d (%s)" % (NAME, len(void), len(rows), ", ".join(void))))
	checks.append(floor_check(rows))
	for problem in sorted(set(r["problem"] for r in rows if r["problem"])):
		checks.append((False, "%s: run problem: %s" % (NAME, problem)))
	return checks
