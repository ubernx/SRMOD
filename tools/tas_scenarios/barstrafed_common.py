"""What the scenarios of the user's Bar route share (plan 3 Task 17): barstrafed_outside, barstrafed_editor,
barstrafed_start.

The route is the Bar fixture, the user's barlift.ltx (h.scenario_helper("bar_fixture"), ruling S-48 of plan
2026-11-21-tas-elevator): 17 strafed jumps from the Bar's southern arrival, then the lift onto the roof; the
script finishes at tick 2199 in the early start (play test P3). Beside it the table
tools/tas_tests/barlift-jumps.txt (TABLE) holds the two speedometer values of every strafed jump,
"jmax | gap", measured once from the fixture (ruling S-65); the lift's own airborne phase (gap 0.083) is no
row. The scenarios install copies of the fixture under tas_test keys of the private script root.

The speedometer values come from the log line of srm_speedometer_log (xr_3da/Speedometer.cpp), one per
landing: "[tas_test] speedometer jump <n> takeoff_tick <t0> landing_tick <t1> jmax <v> gap <v>", the values
formatted exactly as the speedometer draws them (3 decimals).

The route and the monster (fix round 1, ruling 2): after a load from inside the level the Bar's pseudodogs
reached the actor at another tick in every run of the old route, mostly where it stalled, once during jump 10
(plan 3 Task 19). The route is the
part of a run before its first "[tas_editor] side contact" line (a neighbour object touched the actor):
route_landings, route_end_tick. A monster can only end a run's route earlier, never move its end later.
"""
import math
import os
import re
import struct

TABLE = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tas_tests", "barlift-jumps.txt")

# The console values of the user's own configuration (C:\Documents\Stalker-SHOC\user.ltx, read on
# 2026-11-17) that the harness would otherwise pin to other values: the early autostart, the default
# script after a load, lockstep off with its automatic switch on and at the real pace, and the
# strafebot with the user's margins. The speedometer values are the user's too; the log is the test's.
# user_values reads the user's file again at run time; this snapshot is the fallback and the reference
# its NOTE lines compare with.
USER_VALUES = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "1",
	"tas_replayer_level_scripts_early": "1",
	"tas_replayer_saveloaded_default": "1",
	"tas_lockstep": "0",
	"tas_lockstep_auto": "1",
	"tas_lockstep_realtime": "1",
	"tas_block_real_input": "1",
	"tas_strafebot": "1",
	"tas_strafebot_side": "0",
	"tas_strafebot_kick_margin": "0.0001",
	"tas_strafebot_band_margin": "0.0001",
	"srm_speedometer": "1",
	"srm_speedometer_draw_jump_max": "1",
	"srm_speedometer_draw_jump_gap": "1",
	"srm_speedometer_log": "1",
}
# The test's own value, never taken from the user's file.
TEST_ONLY_KEYS = ("srm_speedometer_log",)

SPEEDOMETER_LINE = re.compile(r"^\[tas_test\] speedometer jump (\d+) takeoff_tick (\d+) landing_tick (\d+) "
	r"jmax (-?\d+\.\d{3}) gap (-?\d+\.\d{3})$")
RUN_LINE = re.compile(r"^\[tas_test\] barstrafed run (\S+)$")
CONTACT_LINE = re.compile(r"^\[tas_editor\] side contact tick=(\d+) ")

TRACE_FIELDS = ("tick", "steps", "time", "pos.x", "pos.y", "pos.z", "vel.x", "vel.y", "vel.z", "yaw", "pitch", "mstate",
	"mstate_wishful", "airborne")


def normal_value(text):
	"""A console value in one spelling: on/off as 1/0, a number without trailing zeros ("2." and "2.0" as "2")."""
	value = text.strip()
	if value.lower() in ("on", "true"):
		return "1"
	if value.lower() in ("off", "false"):
		return "0"
	try:
		number = float(value)
	except ValueError:
		return value
	return ("%.9f" % number).rstrip("0").rstrip(".") if "." in value or "e" in value.lower() else value


def user_values(user_ltx):
	"""(values, notes): USER_VALUES with every key the user's user.ltx has taken from that file, and a NOTE
	text per key whose value there differs from the snapshot or that the file lacks (or the file itself)."""
	values, notes = dict(USER_VALUES), []
	if not os.path.isfile(user_ltx):
		return values, ["the user's %s is missing; the values of 2026-11-17 are used" % user_ltx]
	found = {}
	with open(user_ltx, "r", encoding="latin-1") as f:
		for line in f:
			fields = line.split(None, 1)
			if len(fields) == 2 and fields[0] in USER_VALUES:
				found[fields[0]] = normal_value(fields[1])
	for key in USER_VALUES:
		if key in TEST_ONLY_KEYS:
			continue
		if key not in found:
			notes.append("the user's user.ltx has no %s; %s is used" % (key, USER_VALUES[key]))
		else:
			if found[key] != normal_value(USER_VALUES[key]):
				notes.append("the user's user.ltx has %s %s, not %s as on 2026-11-17; the user's value is used" % (key, found[key],
					USER_VALUES[key]))
			values[key] = found[key]
	return values, notes


def read_table():
	"""[(jmax, gap)] of the table (TABLE), as the texts it has, one per jump in order."""
	pairs = []
	with open(TABLE, "r", encoding="latin-1") as f:
		for line in f:
			match = re.match(r"^\s*(\d+\.\d+)\s*\|\s*(\d+\.\d+)", line)
			if match:
				pairs.append((match.group(1), match.group(2)))
	return pairs


# A landing counts as a jump of the route when its gap is at least this. The smaller airborne phases are
# the settling of the actor at the spawn (gap 0.000) and short hops off a curb after a landing; the
# speedometer shows them too, but the table has one row per strafed jump (the lift's gap 0.083 is none).
JUMP_MIN_GAP = 1.0


def lines_by_run(log_lines):
	"""{run label: [log lines]}: the log lines after each "barstrafed run <label>" line, up to the next."""
	runs, current = {}, None
	for line in log_lines:
		match = RUN_LINE.match(line)
		if match:
			current = match.group(1)
			runs[current] = []
		elif current is not None:
			runs[current].append(line)
	return runs


def landings(lines):
	"""[(n, t0, t1, jmax, gap)] of the speedometer lines among lines; values as texts, ticks as numbers."""
	found = []
	for line in lines:
		match = SPEEDOMETER_LINE.match(line)
		if match:
			found.append((int(match.group(1)), int(match.group(2)), int(match.group(3)), match.group(4), match.group(5)))
	return found


def jumps(all_landings):
	"""The landings that are jumps of the route (gap at least JUMP_MIN_GAP)."""
	return [landing for landing in all_landings if float(landing[4]) >= JUMP_MIN_GAP]


def first_contact_tick(lines):
	"""The tick (g_tas_tick) of the first "[tas_editor] side contact" line among lines, or None."""
	for line in lines:
		match = CONTACT_LINE.match(line)
		if match:
			return int(match.group(1))
	return None


def route_landings(all_landings, contact):
	"""The landings of a run's route: those that landed before the run's first side contact (all without one)."""
	if contact is None:
		return list(all_landings)
	return [landing for landing in all_landings if landing[2] < contact]


def route_end_tick(route_landing_lists):
	"""The trace tick of the route's last landing over all runs (the speedometer's landing tick t1 is traced
	as t1 + 1), or 0 without a landing."""
	return max([landing[2] + 1 for found in route_landing_lists for landing in found] or [0])


def hex_float(text):
	return struct.unpack(">f", bytes.fromhex(text))[0]


def read_trace_rows(path):
	"""(start_tick, {absolute tick: [the record's raw fields]}) of a trace, or (None, {}) without the file."""
	if not os.path.isfile(path):
		return None, {}
	start, rows = 0, {}
	with open(path, "r", encoding="ascii", errors="replace") as f:
		for line in f:
			if line.startswith("# start_tick "):
				start = int(line.split()[2])
			elif line.strip() and not line.startswith("#"):
				fields = line.split()
				rows[int(fields[0]) + start] = fields
	return start, rows


def read_trace(path):
	"""(start_tick, {absolute tick: (x, y, z, vx, vy, vz, airborne)}) of a trace, or (None, {})."""
	start, rows = read_trace_rows(path)
	return start, {tick: tuple(hex_float(value) for value in fields[3:9]) + (int(fields[13]),) for tick, fields in rows.items()}


def first_difference_through(path_a, path_b, last_tick):
	"""The first trace tick up to last_tick (absolute) in which two traces differ, as "tick <t> field <name>",
	"" when they agree up to there, or a text naming what is missing."""
	starts, rows = [], []
	for path in (path_a, path_b):
		if not os.path.isfile(path):
			return "no trace %s" % path
		start, found = read_trace_rows(path)
		starts.append(start)
		rows.append(found)
	if starts[0] != starts[1]:
		return "start ticks %d and %d" % tuple(starts)
	for tick in range(starts[0], last_tick + 1):
		a, b = rows[0].get(tick), rows[1].get(tick)
		if a is None or b is None:
			return "tick %d missing" % tick
		if a != b:
			index = next(i for i in range(len(a)) if a[i] != b[i])
			return "tick %d field %s" % (tick, TRACE_FIELDS[index] if index < len(TRACE_FIELDS) else index)
	return ""


def speedometer_problems(all_landings, trace_path):
	"""The landings whose logged jmax or gap is not what the trace gives, as texts.

	The speedometer runs in the frame's render pass; in the frame of lockstep tick T it sees the state the
	trace records as tick T + 1 (measured on the first run of this task: with that offset gap and jmax agree
	to the last decimal). So gap is the horizontal distance between the traced positions at t0 + 1 and
	t1 + 1, and jmax the largest traced horizontal speed of the ticks t0 + 1 to t1 (the take-off frame and
	every airborne frame; the landing frame is not counted).
	Not compared, and counted as skipped: landings outside the trace (after the script ended) and landings
	whose take-off and landing carry the same tick (logged while lockstep was off and the tick stood still).
	Returns (compared, skipped, problems).
	"""
	start, records = read_trace(trace_path)
	problems = []
	compared = skipped = 0
	for n, t0, t1, jmax, gap in all_landings:
		ticks = range(t0 + 1, t1 + 2)
		if t1 <= t0 or any(tick not in records for tick in ticks):
			skipped += 1
			continue
		compared += 1
		a, b = records[t0 + 1], records[t1 + 1]
		traced_gap = "%.3f" % math.sqrt((b[0] - a[0]) ** 2 + (b[2] - a[2]) ** 2)
		traced_jmax = "%.3f" % max(math.sqrt(records[t][3] ** 2 + records[t][5] ** 2) for t in range(t0 + 1, t1 + 1))
		if (traced_jmax, traced_gap) != (jmax, gap):
			problems.append("landing %d: logged %s|%s, traced %s|%s" % (n, jmax, gap, traced_jmax, traced_gap))
	return compared, skipped, problems
