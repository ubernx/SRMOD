"""Airborne segments of a TAS tick trace written by the engine (tas_trace v1).

Usage: python tools/tas_trace_jump.py [-v] <trace>
Prints one line per airborne segment:
	segment <n>: ground <g> takeoff <t> peak <p> end <e> ticks <k> tick_start <s>
With -v a second, indented line per segment adds the camera yaw of the first airborne
record, the ticks of the peak and of the last airborne record, and the position of the
last airborne record.
Exit codes: 0 done, 2 wrong usage or unreadable file, 3 the trace has no "# end" line
(the game did not close it); the segments found are printed before the exit code 3.

Only the velocity fields are used: Position() in the trace lags the body by N+1 physics
steps in lockstep and the airborne flag lags the physics by one update, so a jump's
velocity appears one record before the flag. Speeds are horizontal (vel.x, vel.z).
"ground" is the speed of the record GROUND_LAG ticks before the first airborne record,
the last record whose velocity does not contain the jump; "takeoff" is the speed of the
first airborne record, which already includes the kicks of the uncontrolled steps;
"peak" the maximum over the segment; "end" the last airborne record. A segment that runs
to the end of the records (no landing record) is reported with what it has.
"""
import math
import struct
import sys

FIELDS = ["tick", "steps", "time", "pos.x", "pos.y", "pos.z", "vel.x", "vel.y", "vel.z",
	"yaw", "pitch", "mstate", "mstate_wishful", "airborne"]

HEX_FIELDS = ("pos.x", "pos.y", "pos.z", "vel.x", "vel.y", "vel.z", "yaw", "pitch")

# Ticks between the last record without the jump velocity and the first airborne record.
GROUND_LAG = 2


def hex_float(text):
	"""Decode an IEEE-754 single written as 8 hex digits, as the engine writes its floats."""
	return struct.unpack("<f", struct.pack("<I", int(text, 16)))[0]


def parse_record(line_no, parts):
	"""Return the record dict for one data line; raise ValueError when it is not a record."""
	if len(parts) != len(FIELDS):
		raise ValueError("line %d: expected %d fields, got %d" % (line_no, len(FIELDS), len(parts)))
	record = {"line": line_no}
	for name, text in zip(FIELDS, parts):
		try:
			if name in HEX_FIELDS:
				if len(text) != 8:
					raise ValueError(text)
				record[name] = hex_float(text)
			else:
				record[name] = int(text)
		except ValueError:
			raise ValueError("line %d: field %s is not valid: %r" % (line_no, name, text))
	return record


def parse_trace(path):
	"""Return (headers dict key -> value text, records list of dicts keyed by FIELDS plus "line").

	A malformed record is an error, except a malformed last line of a trace without its
	"# end" line: a process killed mid-write leaves one, and it is dropped.
	"""
	headers = {}
	records = []
	pending_error = None
	with open(path, "r", encoding="ascii", errors="replace") as f:
		for line_no, raw in enumerate(f, 1):
			line = raw.rstrip("\r\n")
			if not line.strip():
				continue
			if pending_error is not None:
				raise pending_error
			if line.startswith("#"):
				parts = line[1:].strip().split(None, 1)
				if parts:
					headers[parts[0]] = parts[1] if len(parts) > 1 else ""
				continue
			try:
				records.append(parse_record(line_no, line.split()))
			except ValueError as error:
				pending_error = error
	if pending_error is not None and "end" in headers:
		raise pending_error
	return headers, records


def horizontal_speed(record):
	return math.hypot(record["vel.x"], record["vel.z"])


def _segment(records, start, stop):
	airborne = records[start:stop]
	speeds = [horizontal_speed(r) for r in airborne]
	peak_index = max(range(len(speeds)), key=speeds.__getitem__)
	if start >= GROUND_LAG:
		ground = horizontal_speed(records[start - GROUND_LAG])
	else:
		ground = float("nan")
	last = airborne[-1]
	return {
		"ground": ground,
		"takeoff": speeds[0],
		"peak": speeds[peak_index],
		"end": speeds[-1],
		"ticks": len(airborne),
		"tick_start": airborne[0]["tick"],
		"tick_peak": airborne[peak_index]["tick"],
		"tick_end": last["tick"],
		"line_start": airborne[0]["line"],
		"yaw_start": airborne[0]["yaw"],
		"pos_end": (last["pos.x"], last["pos.y"], last["pos.z"]),
		"open": stop == len(records),
	}


def segments(records):
	"""Return one dict per run of consecutive airborne records, in trace order."""
	result = []
	start = None
	for index, record in enumerate(records):
		if record["airborne"]:
			if start is None:
				start = index
		elif start is not None:
			result.append(_segment(records, start, index))
			start = None
	if start is not None:
		result.append(_segment(records, start, len(records)))
	return result


def format_segment(number, segment):
	return "segment %d: ground %.3f takeoff %.3f peak %.3f end %.3f ticks %d tick_start %d" % (
		number, segment["ground"], segment["takeoff"], segment["peak"], segment["end"],
		segment["ticks"], segment["tick_start"])


def format_details(segment):
	x, y, z = segment["pos_end"]
	text = "  yaw_start %.4f tick_peak %d tick_end %d pos_end %.3f %.3f %.3f line_start %d" % (
		segment["yaw_start"], segment["tick_peak"], segment["tick_end"], x, y, z, segment["line_start"])
	if segment["open"]:
		text += " (still airborne at the end of the trace)"
	return text


def main(argv=None):
	if argv is None:
		argv = sys.argv[1:]
	verbose = False
	paths = []
	for arg in argv:
		if arg in ("-v", "--verbose"):
			verbose = True
		else:
			paths.append(arg)
	if len(paths) != 1:
		print("usage: tas_trace_jump.py [-v] <trace>", file=sys.stderr)
		return 2
	path = paths[0]
	try:
		headers, records = parse_trace(path)
	except (OSError, ValueError) as error:
		print("error: %s: %s" % (path, error), file=sys.stderr)
		return 2
	found = segments(records)
	for number, segment in enumerate(found, 1):
		print(format_segment(number, segment))
		if verbose:
			print(format_details(segment))
	if not found:
		print("no airborne segment in %d records" % len(records))
	if "end" not in headers:
		print("unterminated trace: %s (no '# end' line)" % path)
		return 3
	return 0


if __name__ == "__main__":
	sys.exit(main())
