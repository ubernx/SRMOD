"""What the elevator scenarios share (plan 2026-11-21-tas-elevator, Task 1): elev_baseline and the scenarios
of Tasks 2 to 6.

The save is the user's elevarea.sav (C:\\Documents\\Stalker-SHOC\\savedgames, only read), copied as
tas_test_elev. The user's explicit elevator is lines 50 to 120 of the user's
C:\\Documents\\Stalker-SHOC\\tas_scripts\\barliftroute.ltx (only read): a crouch jump, then +back and -back
toggled by thin zones just above the apex, then a hold up to an exit zone. explicit_lift() builds the same
pattern around the position of the save.

The run method (ruling S-1): one game start runs several scripts, one trace per script. An anchor level script
tas_test_elev_anchor.ltx (start zone around the save's position, body waitPH(100000)) only marks the end of a
load; the test stops it, arms the trace and runs the script by its name. Every script after the first starts
from a load of the same save inside the level ("load tas_test_elev").
"""
import json
import math
import os

try:
	from tools import tas_lift_fit
except ImportError:
	import tas_lift_fit

USER_SAVE = "elevarea"
SAVE = "tas_test_elev"
ANCHOR = "tas_test_elev_anchor.ltx"
# Raise when start_state() measures something else, so that an old cache is not used.
START_VERSION = 1
START_CACHE = "elev_start.json"
CALIBRATION = "+crouch;-autosprint;+forward;waitPH(60);-forward;waitPH(40);jump;waitPH(90);"
CALIBRATION_FRAMES = 200
JUMP = 128

# Task 2 may set it to False: the exit by the crouch release and a sideways key instead of liftexit().
F1_EXIT = True

BASE_VALUES = (
	("tas_replayer", "1"),
	("tas_replayer_level_scripts", "1"),
	("tas_replayer_level_scripts_early", "1"),
	("tas_replayer_saveloaded_default", "0"),
	("tas_lockstep", "1"),
	("tas_lockstep_auto", "1"),
	("tas_strafebot", "0"),
)


def install(h):
	h.install_user_save(USER_SAVE, SAVE)


def exit_tail(key):
	"""The events that end a lift held with <key>: liftexit() when F1_EXIT, else the release of the key and
	a sideways key (+forward when <key> is itself a sideways key)."""
	if F1_EXIT:
		return "liftexit();"
	other = "+forward" if key in ("moveleft", "moveright") else "+moveright"
	return "-%s;%s;" % (key, other)


def script(events):
	"""The text of a script file (not autostarted, run by its name) with the events; LF line ends."""
	if not isinstance(events, str):
		events = "\n".join(events)
	return "[script_stats]\nscript_type = default\nautostart = off\n\n[script_event]\n%s\n" % events.rstrip("\n")


def anchor_text(start):
	x, y, z = start["pos"]
	return ("[script_stats]\nscript_type = level\nlevel_name = %s\nstart_zone = zone(%.3f, %.3f, %.3f | 1, 2, 1, 0, 0)\n\n"
		"[script_event]\nwaitPH(100000)\n" % (start["level"], x, y, z))


def config(overrides=None):
	values = dict(BASE_VALUES)
	values.update(overrides or {})
	return values


def run_lines(label, first, frames, wait_ms):
	"""The test lines of one run. frames None (and no wait_ms): the run waits for its script to end
	(@wait_script)."""
	load = "start server(%s/single/alife/load) client(localhost)" % SAVE if first else "load %s" % SAVE
	if wait_ms is not None:
		wait = "@wait_ms %d" % wait_ms
	elif frames is None:
		wait = "@wait_script"
	else:
		wait = "@wait_frames %d" % frames
	return ["@log elev run %s" % label, load, "@wait_script_start", "tas_replayer_stop", "tas_trace elev_%s" % label,
		"tas_replayer_run tas_test_elev_%s" % label, "@wait_script_start", wait, "tas_replayer_stop", "@wait_frames 5"]


def logs_by_run(log_lines, labels):
	"""{label: the log lines between "[tas_test] elev run <label>" and the next such line}."""
	logs, current = dict((label, []) for label in labels), None
	for line in log_lines:
		if line.startswith("[tas_test] elev run "):
			current = line[len("[tas_test] elev run "):].strip()
			logs.setdefault(current, [])
		elif current is not None:
			logs[current].append(line)
	return logs


def run_scripts(h, name, scripts, frames, overrides=None, wait_ms=None, start=None, timeout=None):
	"""One game start that runs every (label, events) of scripts, each from a load of the save, with its own
	trace elev_<label>. frames: an int or a dict by label; wait_ms (legacy runs) replaces the frame wait;
	frames None (or None for a label in the dict): that run waits for its script to end (@wait_script).
	timeout: seconds of the test's own @timeout line plus 15 per script; the game run then gets 20 seconds more
	(default: no @timeout line and 120 + 15 per script for the game run).
	start: the start state (default start_state(h)). Returns (result, traces, logs): traces[label] the
	kept trace path, logs[label] the run's log lines."""
	if start is None:
		start = start_state(h)
	h.install_appdata_script(ANCHOR, anchor_text(start))
	lines = [] if timeout is None else ["@timeout %d" % (timeout + 15 * len(scripts))]
	lines += ["%s %s" % item for item in (overrides or {}).items()]
	lines.append("@wait_menu")
	for index, (label, events) in enumerate(scripts):
		h.install_appdata_script("tas_test_elev_%s.ltx" % label, script(events))
		count = frames[label] if isinstance(frames, dict) else frames
		lines += run_lines(label, index == 0, count, wait_ms)
	lines += ["@flush", "quit", ""]
	h.install_test(name, "\n".join(lines))
	h.write_config(config(overrides), name)
	labels = [label for label, _ in scripts]
	for label in labels:
		h.keep_trace("elev_%s" % label, "stale")
	result = h.run_game((120 if timeout is None else timeout + 20) + 15 * len(scripts))
	traces = dict((label, h.keep_trace("elev_%s" % label, name)) for label in labels)
	return result, traces, logs_by_run(result.log_lines, labels)


def _save_key(h):
	path = os.path.join(h.USER_APPDATA, "savedgames", USER_SAVE + ".sav")
	stat = os.stat(path)
	return {"version": START_VERSION, "size": stat.st_size, "mtime": stat.st_mtime}


def _save_place(h):
	"""Step (a): (level, (x, y, z)) of the copied save from "tas_editor_saves"."""
	test = "elev_start_saves"
	h.install_test(test, "\n".join(["@timeout 100", "@wait_menu", "tas_editor_saves", "@flush", "quit", ""]))
	h.write_config(config(), test)
	result = h.run_game(120)
	prefix = "[tas_editor] save name=%s " % SAVE
	for line in result.log_lines:
		if line.startswith(prefix):
			fields = dict(part.split("=", 1) for part in line.split()[1:] if "=" in part)
			if fields.get("valid") != "1":
				raise RuntimeError("elev start: the save is not valid: %s" % line)
			return fields["level"], tuple(float(value) for value in fields["pos"].split(","))
	raise RuntimeError("elev start: no line %r (%s)" % (prefix, h.run_problem(result) or "no problem reported"))


def measure_start(records):
	"""(yaw, spot, g, apex, apex_ticks, rest_speed) of the calibration trace: the actor rests on the record
	before the jump bit shows; the apex is the largest pos.y, apex_ticks the records from the jump sample
	to it."""
	jump = next((i for i, r in enumerate(records) if r["mstate_wishful"] & JUMP), None)
	if not jump:
		raise RuntimeError("elev start: no jump sample after the first record in the calibration trace")
	rest = records[jump - 1]
	apex_index = max(range(jump, len(records)), key=lambda i: records[i]["pos.y"])
	speed = math.sqrt(rest["vel.x"] ** 2 + rest["vel.y"] ** 2 + rest["vel.z"] ** 2)
	return (records[0]["yaw"], (rest["pos.x"], rest["pos.z"]), rest["pos.y"], records[apex_index]["pos.y"],
		apex_index - jump, speed)


def start_state(h):
	"""{level, pos, yaw, spot, g, apex, apex_ticks, rest_speed} of the save, cached in
	<OUT_DIR>/elev_start.json by the size and modification time of the user's elevarea.sav and START_VERSION.
	A cold cache costs two game starts: (a) the save's level and position, (b) the calibration jump."""
	path = os.path.join(h.OUT_DIR, START_CACHE)
	key = _save_key(h)
	try:
		with open(path, "r", encoding="ascii") as f:
			cached = json.load(f)
		if cached.get("key") == key:
			return cached["state"]
	except (OSError, ValueError):
		pass
	level, pos = _save_place(h)
	start = {"level": level, "pos": list(pos)}
	result, traces, _ = run_scripts(h, "elev_start", [("calib", CALIBRATION)], CALIBRATION_FRAMES, start=start)
	problem = h.run_problem(result)
	if not os.path.isfile(traces["calib"]):
		raise RuntimeError("elev start: no calibration trace (%s)" % (problem or "no problem reported"))
	yaw, spot, g, apex, apex_ticks, speed = measure_start(tas_lift_fit.load(traces["calib"]))
	start.update({"yaw": yaw, "spot": list(spot), "g": g, "apex": apex, "apex_ticks": apex_ticks, "rest_speed": speed})
	os.makedirs(h.OUT_DIR, exist_ok=True)
	with open(path, "w", encoding="ascii", newline="\n") as f:
		json.dump({"key": key, "state": start}, f, indent=1)
	return start


def slab(start, centre):
	"""A zone 10 m wide and 2 cm high around the spot, centred at the height centre."""
	sx, sz = start["spot"]
	return "zone(%.4f, %.4f, %.4f | %.4f, %.4f, %.4f);" % (sx - 5, centre - 0.01, sz - 5, sx + 5, centre + 0.01, sz + 5)


def explicit_lift(start, wait, pairs=14, top=11.6, tail=None):
	"""The events of the user's explicit elevator around the start: a crouch walk, the release-to-jump wait,
	the jump, then pairs of +back up to slab U_k and -back down to slab L, then +back up to slab E at g + top
	and the tail. Slabs are placed from the measured apex (ruling S-3)."""
	apex, g = start["apex"], start["g"]
	lower = slab(start, apex + 0.0075)
	lines = ["+crouch;-autosprint;+forward;waitPH(60);-forward;waitPH(%d);jump;" % wait, lower]
	for k in range(1, pairs + 1):
		lines += ["+back;", slab(start, apex + 0.0125 + 0.005 * (k - 1)), "-back;", lower]
	lines += ["+back;", slab(start, g + top)]
	lines.append(tail if tail is not None else "-crouch;-back;+moveright;waitPH(40);")
	return "\n".join(lines)
