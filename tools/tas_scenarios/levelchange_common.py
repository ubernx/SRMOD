"""What the scenarios of the levelchange(n) gate share (Task 10 of the levelchange gate plan): levelchange_no,
levelchange_yes, levelchange_seek, levelchange_default, levelchange_bardefault. A helper: no NAME, no run
(loaded with h.scenario_helper("levelchange_common")).

The scripts are synthetic (their first comment line says so): level scripts of l05_bar that start like the
user's route (the start zone of the Bar's southern arrival, the save tas_test_bar = the harness's copy of
tasdev_bar_south, autostart on) and walk backwards into the Bar's changer to the Garbage, exit_to_garbage_01
(id 6132). They live in the private script root under tas_test keys. Every other active level script of l05_bar
and l02_garbage is switched off for the run by an override in the private script root (h.hide_level_scripts).

The configuration is the user's (barstrafed_common.user_values, read from the user's user.ltx at run time) with
the early autostart pinned and the strafebot off (the route has no strafe jumps; the test is about the changer).
"""
import os
import re

SAVE = "tas_test_bar"
SAVE_FROM = "tasdev_bar_south"
HEADER = ("; %s: a SYNTHETIC script of the levelchange(n) gate scenarios (tools/tas_scenarios/%s.py), not the user's route.\n"
	"; It starts like the user's route and walks backwards into the Bar's changer to the Garbage.\n")
GAME_TIMEOUT_S = 480

# The two approaches of the No script. The Bar's changer exit_to_garbage_01 has a reject point 16 m west of its
# trigger (Task 9: "[tas] level change rejected warp: changer 6132 to 332.876,5.769,-163.503 angles 0.980,-0.148"),
# within 30 m of it, so the script walks in a second time after the warp: the warp also turns the view, so the yaw
# is set again.
NO_EVENTS = ("yaw(-90);pitch(0);+back;levelchange(0);-back;waitPH(50);yaw(90);+forward;waitPH(100);+jump;airborne();-jump;ground();"
	"-forward;waitPH(20);\nyaw(-90);+back;levelchange(0);-back;waitPH(50);\n")
YES_EVENTS = "yaw(-90);pitch(0);+back;levelchange(1);-back;waitPH(50);\n"

ANSWER_LINE = re.compile(r"level change: changer (\d+) answer (-?\d+) \((\w+)\) at tick (\d+)")
REJECT_WARP_LINE = re.compile(r"\[tas\] level change rejected warp: changer (\d+) to (\S+) angles (\S+)")
HOM_LINE = re.compile(r"^\* Loading HOM: .*levels\\([^\\]+)\\level\.hom", re.IGNORECASE)
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=(-?\d+)$")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
NOTICE_LINE = re.compile(r"^\[tas_editor\] notice tick=(\d+) bits=([0-9a-f]+) unvouching=(\d) reason=(.*)$")
VERDICT_LINE = re.compile(r"^\[tas_editor\] notice verdict tick=(\d+) (.*)$")
LIVE_REJECT_LINE = re.compile(r"^\[tas_editor\] level change rejected: '([^']+)' at tick (\d+)")
LIVE_APPROVED_LINE = re.compile(r"^\[tas_editor\] level change approved at tick (\d+)")
LIVE_ENDED_LINE = re.compile(r"^\[tas_editor\] live ended: level changer '([^']+)' at tick (\d+)")

BIT_APPROVED, BIT_REJECTED, BIT_EXACT, BIT_STAYS, BIT_CHANGER = 0x1000, 0x2000, 0x4000, 0x8000, 0x10


def script_text(label, events, save=SAVE):
	return (HEADER % (label, label.split(" ")[0]) +
		"[script_stats]\nscript_type = level\nlevel_name = l05_bar\n"
		"start_zone = zone(327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0)\nsave_name = %s\nautostart = on\n\n"
		"[script_event]\n%s" % (save, events))


def install_project(h, key, text):
	"""The script <key>.ltx in the private script root, with the files an editor session may leave beside it."""
	target = os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")
	h.make_dirs(os.path.dirname(target))
	for path in (target, target + ".tmp", target + ".autosave", target + ".autosave.found", target + ".path", target + ".path.tmp",
			target + ".path.old"):
		if path not in h._added_files:
			h._added_files.append(path)
	h.write_text(target, text)
	return target


def prepare(h, levels=("l05_bar", "l02_garbage")):
	"""The save, the other level scripts off, the configuration values (the user's, early autostart, strafebot off)."""
	common = h.scenario_helper("barstrafed_common")
	h.install_saves({SAVE: SAVE_FROM})
	for level in levels:
		h.hide_level_scripts(level)
	values, notes = common.user_values(os.path.join(h.USER_APPDATA, "user.ltx"))
	for note in notes:
		print("NOTE levelchange configuration: " + note, flush=True)
	values["tas_replayer_level_scripts_early"] = "1"
	values["tas_strafebot"] = "0"
	values["srm_speedometer_log"] = "0"
	return values


def user_saves_dir(h):
	return os.path.join(h.USER_APPDATA, "savedgames")


def snapshot(folder):
	"""{file name: (size, mtime_ns)} of a folder's files."""
	out = {}
	if os.path.isdir(folder):
		for name in os.listdir(folder):
			path = os.path.join(folder, name)
			if os.path.isfile(path):
				status = os.stat(path)
				out[name.lower()] = (status.st_size, status.st_mtime_ns)
	return out


def difference(before, after):
	changes = []
	for name in sorted(set(before) | set(after)):
		if before.get(name) != after.get(name):
			changes.append("%s %s -> %s" % (name, before.get(name), after.get(name)))
	return "; ".join(changes)


def between(lines, begin, end):
	inside, found = False, []
	for line in lines:
		if line == begin:
			inside = True
		elif inside and line == end:
			return found
		elif inside:
			found.append(line)
	return found


def matches(regex, lines):
	return [m for m in (regex.match(line) for line in lines) if m]


def editor_test(key, name, verify, timeout=GAME_TIMEOUT_S, extra_open=()):
	"""One editor start: open the project, dump, list the notices, the changers, export the predicted trace; verify
	(live run), dump, notices, export the live trace; close."""
	lines = ["@log %s begin" % name, "@timeout %d" % (timeout - 30), "@wait_menu", "tas_editor_open " + key, "@wait editor edit",
		"@log %s opened" % name, "tas_editor_dump", "tas_editor_notices", "tas_editor_dev changer", "tas_editor_export_trace %s_editor" % name]
	lines += list(extra_open)
	lines += ["@log %s opened end" % name]
	if verify:
		lines += ["@log %s verify" % name, "tas_editor_verify", "@wait_frames 3", "@wait editor edit", "@log %s verified" % name,
			"tas_editor_dump", "tas_editor_notices", "tas_editor_export_trace %s_live live" % name, "@log %s verified end" % name]
	lines += ["tas_editor_close discard", "@wait_menu", "@log %s end" % name, "@flush", "quit", ""]
	return "\n".join(lines)


def run_lines(name, run, load, trace, wait_after=("@wait_script_start", "@wait_script", "@wait_frames 5")):
	return ["@log %s run %s" % (name, run), "tas_trace %s_%s" % (name, trace), load] + list(wait_after) + ["@log %s run %s end" % (name, run)]


def outside_test(name, runs, timeout=GAME_TIMEOUT_S, wait_after=("@wait_script_start", "@wait_script", "@wait_frames 5"), tail=()):
	"""One outside start: menu load, then (for a run named reload) a quickload from inside the level; each with a trace."""
	lines = ["@log %s outside begin" % name, "@timeout %d" % (timeout - 30), "@wait_menu"]
	for run in runs:
		load = "start server(%s/single/alife/load) client(localhost)" % SAVE if run == "full" else "load " + SAVE
		lines += run_lines(name, run, load, run, wait_after)
	lines += list(tail)
	lines += ["@log %s outside end" % name, "@flush", "quit", ""]
	return "\n".join(lines)


def answers(lines):
	"""[(changer, answer, why, tick)] of the replayer's "level change: changer ... answer ..." lines."""
	return [(int(m.group(1)), int(m.group(2)), m.group(3), int(m.group(4))) for m in matches_search(ANSWER_LINE, lines)]


def matches_search(regex, lines):
	return [m for m in (regex.search(line) for line in lines) if m]


def levels_loaded(lines):
	"""The levels whose geometry (HOM) the lines show loaded, in order."""
	return [m.group(1).lower() for m in (HOM_LINE.match(line) for line in lines) if m]


def start_tick(common, trace):
	start, _ = common.read_trace_rows(trace)
	return start


def last_trace_tick(common, trace):
	_, rows = common.read_trace_rows(trace)
	return max(rows) if rows else 0

