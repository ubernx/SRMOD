"""What the elevator zone scenarios share (plan 2026-11-24-tas-elevator-zone, Task 4; design 8.2, 8.3).

LEVELS names the places of the experiment by the key of TAS_ZONE_LEVEL (bar and cordon, both on l01_escape; l05 and
l12, the second level of round 2, plan Task 4b): its source save (copied as a tas_test
save; "user" saves are read from the user's saves folder, the others from the private one first) and the save's
copy. place() gives the level name and the save position; the Bar's comes from elev_common.start_state, the others
from one "tas_editor_saves" start, cached in <OUT_DIR>/elev_zone_place_<level>.json by the source save's size and
modification time.

The probe (design 8.2) is one script per spot, the same for every spot except the yaw:
	yaw(<deg>);+crouch;-autosprint;+forward;waitPH(60);liftprimer(forward, back);tas_editor_dev floor;
	liftbounce(back, 6, 0.02, 0.01);liftexit();-back;waitPH(20);
run_probes() loads the save for each spot, moves the actor to the spot's start (5 cm above the floor) with @move_to
and lets it settle for SETTLE_FRAMES frames (a spot without a start, the Bar's control C0, is run from the save
position at once, as elev_lift's walk1), runs the script with a trace and then calls "tas_editor_dev floor" once more
for a run whose script stopped before its own floor line, and "tas_editor_dev objects 3" (design 8.8.2). At most
MAX_SPOTS spots per game start.

with_zone (plan Task 10): the script calls "tas_editor_dev zone;" right after its "tas_editor_dev floor;", the test
file calls "tas_editor_dev zone" right after its own floor call, and each row gets "in" and "drawn" (0 or 1 of the
zone line of the script, else of the test's own one; None without a zone line, drawn also None for a line without
"drawn=") and "zone_from" ("script", "after" or None).

The yaw: the calibration walk of elev_common.start_state went from its pos to its spot with its yaw. A direction
(dx, dz) is (s * sin(yaw), cos(yaw)) for one sign s; yaw_sign() finds s from the calibration (within YAW_FIT degrees)
and raises when neither sign fits. walk_len() is the plan distance of that walk.
"""
import json
import math
import os
import re

try:
	from tools import tas_lift_fit, tas_zone_spots
except ImportError:
	import tas_lift_fit
	import tas_zone_spots

LEVELS = {"bar": {"source": "elevarea", "save": "tas_test_elev", "user": True},
	"cordon": {"source": "tas_srm_escape", "save": "tas_test_zone_esc", "user": False},
	"l05": {"source": "tas_bar_south", "save": "tas_test_zone_l05", "user": False},
	"l12": {"source": "cnpptower", "save": "tas_test_zone_l12", "user": False}}
PLACE_VERSION = 1
SETTLE_FRAMES = 40
RUN_FRAMES = 300
MAX_SPOTS = 16
YAW_FIT = 5.0
BACK = 2
PROBE = ("yaw(%.3f);+crouch;-autosprint;+forward;waitPH(60);liftprimer(forward, back);tas_editor_dev floor;"
	"liftbounce(back, 6, 0.02, 0.01);liftexit();-back;waitPH(20);")
SCRIPT_PREFIX = "tas_test_zone_"
RUN_MARK = "[tas_test] elev run "
FLOOR_MARK = "[tas_test] elev floor "
WINDOW = re.compile(r"\[tas_replayer\] lift window open vh=(\S+) opposite=(against|along) after (\d+) ticks")
STALL = re.compile(r"\[tas_replayer\] liftprimer: no lift window (\d+) ticks after the key release \(vh=([^)]+)\)")
ZERO = "[tas_replayer] liftprimer: no lift window: the residual reached 0"
ZONE = re.compile(r"^\[tas_editor\] zone pos=(-?\d+\.\d+),(-?\d+\.\d+),(-?\d+\.\d+) in=([01]) tri=(\d+|none) exact=([01])"
	r"(?: drawn=([01]))?$")


def elev(h):
	return h.scenario_helper("elev_common")


def install(h, level):
	"""Copies the level's save (and the Bar's, which start_state needs on a cold cache)."""
	elev(h).install(h)
	info = LEVELS[level]
	if info["save"] != elev(h).SAVE:
		if info["user"]:
			h.install_user_save(info["source"], info["save"])
		else:
			h.install_saves({info["save"]: info["source"]})


def _source_key(h, level):
	info = LEVELS[level]
	folder = os.path.join(h.USER_APPDATA, "savedgames") if info["user"] else h.find_save(info["source"])
	stat = os.stat(os.path.join(folder, info["source"] + ".sav"))
	return {"version": PLACE_VERSION, "size": stat.st_size, "mtime": stat.st_mtime}


def place(h, level):
	"""{level, pos} of the level's save: the game level name and the save position (install() first)."""
	if level == "bar":
		start = elev(h).start_state(h)
		return {"level": start["level"], "pos": list(start["pos"])}
	path = os.path.join(h.OUT_DIR, "elev_zone_place_%s.json" % level)
	key = _source_key(h, level)
	try:
		with open(path, "r", encoding="ascii") as f:
			cached = json.load(f)
		if cached.get("key") == key:
			return cached["place"]
	except (OSError, ValueError):
		pass
	save = LEVELS[level]["save"]
	test = "elev_zone_place"
	h.install_test(test, "\n".join(["@timeout 100", "@wait_menu", "tas_editor_saves", "@flush", "quit", ""]))
	h.write_config(elev(h).config(), test)
	result = h.run_game(120)
	prefix = "[tas_editor] save name=%s " % save
	found = None
	for line in result.log_lines:
		if line.startswith(prefix):
			fields = dict(part.split("=", 1) for part in line.split()[1:] if "=" in part)
			if fields.get("valid") != "1":
				raise RuntimeError("elev zone place: the save is not valid: %s" % line)
			found = {"level": fields["level"], "pos": [float(value) for value in fields["pos"].split(",")]}
			break
	if found is None:
		raise RuntimeError("elev zone place: no line %r (%s)" % (prefix, h.run_problem(result) or "no problem reported"))
	os.makedirs(h.OUT_DIR, exist_ok=True)
	with open(path, "w", encoding="ascii", newline="\n") as f:
		json.dump({"key": key, "place": found}, f, indent=1)
	return found


def _angle(a, b):
	dot = max(-1.0, min(1.0, a[0] * b[0] + a[1] * b[1]))
	return math.degrees(math.acos(dot))


def yaw_sign(start):
	"""The sign s with direction = (s * sin(yaw), cos(yaw)) for the calibration walk from start's pos to its spot;
	ValueError when not exactly one sign fits within YAW_FIT degrees."""
	(px, _, pz), (sx, sz), yaw = start["pos"], start["spot"], start["yaw"]
	length = math.hypot(sx - px, sz - pz)
	if length == 0:
		raise ValueError("elev zone: the calibration walk has no length")
	walk = ((sx - px) / length, (sz - pz) / length)
	fits = [s for s in (1.0, -1.0) if _angle((s * math.sin(yaw), math.cos(yaw)), walk) <= YAW_FIT]
	if len(fits) != 1:
		raise ValueError("elev zone: %s sign convention of the yaw fits the calibration walk (yaw %.4f, walk %.4f,%.4f)"
			% ("no" if not fits else "more than one", yaw, walk[0], walk[1]))
	return fits[0]


def yaw_of(start, direction):
	"""The script yaw in degrees (-180..180] that walks forward along the plan direction (dx, dz)."""
	s = yaw_sign(start)
	deg = math.degrees(math.atan2(s * direction[0], direction[1]))
	return deg + 360.0 if deg <= -180.0 else deg


def save_yaw(start):
	"""The save's own yaw in degrees (-180..180]."""
	deg = (math.degrees(start["yaw"]) + 180.0) % 360.0 - 180.0
	return deg + 360.0 if deg <= -180.0 else deg


def walk_len(start):
	(px, _, pz), (sx, sz) = start["pos"], start["spot"]
	return math.hypot(sx - px, sz - pz)


def probe_script(yaw_deg, with_zone=False):
	"""The events of the probe script for a walk with the yaw in degrees; with_zone adds "tas_editor_dev zone;" after
	"tas_editor_dev floor;"."""
	script = PROBE % yaw_deg
	if with_zone:
		script = script.replace("tas_editor_dev floor;", "tas_editor_dev floor;tas_editor_dev zone;", 1)
	return script


def parse_zone(line):
	"""{pos, in, tri, exact, drawn} of a "[tas_editor] zone" line (tri None for "tri=none", drawn None for a line without
	"drawn="), None for any other line."""
	match = ZONE.match(line.rstrip("\r\n"))
	if not match:
		return None
	g = match.groups()
	return {"pos": tuple(float(x) for x in g[0:3]), "in": int(g[3]), "tri": None if g[4] == "none" else int(g[4]),
		"exact": int(g[5]), "drawn": None if g[6] is None else int(g[6])}


def zone_info(lines):
	"""(in, zone_from, drawn) of one run's log lines: the zone line of the script (before the test's floor mark), else
	the test's own one; (None, None, None) without a zone line."""
	mark = next((i for i, line in enumerate(lines) if line.startswith(FLOOR_MARK)), len(lines))
	for part, source in ((lines[:mark], "script"), (lines[mark:], "after")):
		for line in part:
			zone = parse_zone(line)
			if zone is not None:
				return zone["in"], source, zone["drawn"]
	return None, None, None


def _run_lines(save, label, first, start, with_zone=False):
	load = "start server(%s/single/alife/load) client(localhost)" % save if first else "load %s" % save
	lines = ["@log elev run %s" % label, load, "@wait_script_start", "tas_replayer_stop"]
	if start is not None:
		lines += ["@move_to %.4f %.4f %.4f" % tuple(start), "@wait_frames %d" % SETTLE_FRAMES]
	return (lines + ["tas_trace elev_%s" % label, "tas_replayer_run %s%s" % (SCRIPT_PREFIX, label), "@wait_script_start",
		"@wait_frames %d" % RUN_FRAMES, "tas_replayer_stop", "@log elev floor %s" % label, "tas_editor_dev floor"]
		+ (["tas_editor_dev zone"] if with_zone else []) + ["tas_editor_dev objects 3", "@wait_frames 5"])


def _floor(lines):
	"""The first parsed floor line of lines (a dict without "none"), or None."""
	for line in lines:
		floor = tas_zone_spots.parse_floor(line)
		if floor is not None and not floor.get("none"):
			return floor
	return None


def run_info(lines, records):
	"""(classify input, floor, floor_from) of one run's log lines and trace records: the floor line of the script
	(before the test's own floor call), else the test's own one."""
	window = stall = None
	zero = False
	for line in lines:
		m = WINDOW.search(line)
		if m and window is None:
			window = {"vh": float(m.group(1)), "opposite": m.group(2), "ticks": int(m.group(3))}
		m = STALL.search(line)
		if m and stall is None:
			stall = {"ticks": int(m.group(1)), "vh": float(m.group(2))}
		if ZERO in line:
			zero = True
	mark = next((i for i, line in enumerate(lines) if line.startswith(FLOOR_MARK)), len(lines))
	floor, source = _floor(lines[:mark]), "script"
	if floor is None:
		floor, source = _floor(lines[mark:]), "after"
	if floor is None:
		source = None
	ticks = [i for i in tas_lift_fit.lift_ticks(records, BACK) if records[i]["airborne"]] if records else []
	return {"window": window, "stall": stall, "zero": zero, "lift_ticks": len(ticks)}, floor, source


def _logs_by_run(log_lines, labels):
	logs, current = dict((label, []) for label in labels), None
	for line in log_lines:
		if line.startswith(RUN_MARK):
			current = line[len(RUN_MARK):].strip()
			logs.setdefault(current, [])
		elif current is not None:
			logs[current].append(line)
	return logs


def row_of(level, spot, info, floor, source):
	"""The row of one spot (the fields of the gate and of the NOTE line)."""
	floor = floor or {}
	window, stall = info["window"], info["stall"]
	return {"level": level, "label": spot["label"], "cls": spot["cls"], "result": tas_zone_spots.classify(info),
		"W": window["ticks"] if window else None, "exact": floor.get("exact"), "tilt": floor.get("tilt"), "mtl": floor.get("mtl"),
		"edge": floor.get("edge"), "other": floor.get("other"), "tri": floor.get("tri"),
		"vh": window["vh"] if window else (stall["vh"] if stall else None), "lift_ticks": info["lift_ticks"],
		"floor_from": source, "planned_tri": spot.get("tri"), "target": list(spot["target"]) if spot.get("target") else None,
		"d": spot.get("d")}


def load_trace(trace):
	"""(records, error) of one run's trace file; error is None when it was read, else why there are no records."""
	if not trace or not os.path.isfile(trace):
		return [], "no trace file%s" % (" %s" % trace if trace else "")
	try:
		return tas_lift_fit.load(trace), None
	except (OSError, ValueError) as e:
		return [], "unreadable trace %s (%s)" % (trace, e)


def trace_problem(label, info, records, error):
	"""The problem of a run whose lift window cannot be judged: it has a window but no trace records, so its lift
	ticks are unknown and classify() would call a LIFT a WINDOW. None otherwise."""
	if info["window"] is None or records:
		return None
	return "%s: a lift window but no trace records to count its lift ticks (%s)" % (label, error or "empty trace")


def round2_fields(level_name, spot, lines, records, info, floor, near_dist=tas_zone_spots.NEAR_DIST):
	"""The fields a row of round 2 adds (design 8.8.3): round, level_name, ys and pos of the floor line, the arrival
	values, the objects after the run's floor mark, result1 (classify), result and why (judge with near_dist), and for a
	P2 spot s (the plan distance of the rest place from the seam) and seam ("<tri>/<tri2>")."""
	floor = floor or {}
	window = info["window"] is not None
	arr = tas_zone_spots.arrival(records, {"tilt": floor.get("tilt"), "ys": floor.get("ys"), "pos": floor.get("pos")}, window)
	mark = next((i for i, line in enumerate(lines) if line.startswith(FLOOR_MARK)), len(lines))
	objects = tas_zone_spots.parse_objects(lines[mark:])
	result1 = tas_zone_spots.classify(info)
	result, why = tas_zone_spots.judge(result1, window, arr, objects, near_dist)
	seam = spot.get("seam")
	s = None
	if seam and arr["rest"] is not None:
		s = tas_zone_spots.seam_distance(seam["p"], seam["q"], arr["rest"][0], arr["rest"][1])
	fields = dict((key, arr[key]) for key in ("depth", "steady", "walk_vy", "brake", "air_vh", "floor_off"))
	fields.update({"round": 2, "level_name": level_name, "ys": list(floor["ys"]) if floor.get("ys") else None,
		"pos": list(floor["pos"]) if floor.get("pos") else None, "rest": list(arr["rest"]) if arr["rest"] else None,
		"objects": objects, "result1": result1, "result": result, "why": why, "s": s,
		"seam": "%d/%d" % (seam["tri"], seam["tri2"]) if seam else None})
	return fields


def run_probes(h, name, level, spots, with_zone=False, round2=False, near_dist=tas_zone_spots.NEAR_DIST):
	"""Probes every spot ({label, cls, start or None, yaw (deg) or dir, target, tri}) on the level, at most MAX_SPOTS
	per game start; returns one row per spot in order. A row's "problem" is the run problem of its game start, or None.
	round2: each row also gets round2_fields() (a P2 spot of plan_round2 carries its "seam"; near_dist goes to judge).
	with_zone: the zone lines of the module doc, and each row gets "in", "drawn" and "zone_from"."""
	c = elev(h)
	start = c.start_state(h)
	where = place(h, level)
	save = LEVELS[level]["save"]
	rows = []
	for first in range(0, len(spots), MAX_SPOTS):
		chunk = spots[first:first + MAX_SPOTS]
		h.install_appdata_script(c.ANCHOR, c.anchor_text(where))
		lines = ["@wait_menu"]
		for index, spot in enumerate(chunk):
			yaw = spot["yaw"] if spot.get("yaw") is not None else yaw_of(start, spot["dir"])
			h.install_appdata_script("%s%s.ltx" % (SCRIPT_PREFIX, spot["label"]), c.script(probe_script(yaw, with_zone)))
			lines += _run_lines(save, spot["label"], index == 0, spot.get("start"), with_zone)
		lines += ["@flush", "quit", ""]
		h.install_test(name, "\n".join(lines))
		h.write_config(c.config(), name)
		labels = [spot["label"] for spot in chunk]
		for label in labels:
			h.keep_trace("elev_%s" % label, "stale")
		result = h.run_game(120 + 20 * len(chunk))
		problem = h.run_problem(result)
		logs = _logs_by_run(result.log_lines, labels)
		for spot in chunk:
			trace = h.keep_trace("elev_%s" % spot["label"], name)
			records, error = load_trace(trace)
			info, floor, source = run_info(logs.get(spot["label"], []), records)
			missing = trace_problem(spot["label"], info, records, error)
			row = dict(row_of(level, spot, info, floor, source), problem="; ".join(p for p in (problem, missing) if p) or None)
			if round2:
				row.update(round2_fields(where["level"], spot, logs.get(spot["label"], []), records, info, floor, near_dist))
			if with_zone:
				inside, zone_from, drawn = zone_info(logs.get(spot["label"], []))
				row.update({"in": inside, "drawn": drawn, "zone_from": zone_from})
			rows.append(row)
	return rows
