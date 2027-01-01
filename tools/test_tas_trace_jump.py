import io
import math
import os
import struct
import tempfile
import unittest
from contextlib import redirect_stdout

from tools import tas_trace_jump


HEADER = [
	"# tas_trace v1",
	"# build Nov  9 2026 12:00:00",
	"# fixed_step 3C23D70A",
	"# ph_iterations 18",
	"# lockstep 1",
	"# flags mtPhysics=0 mtNetwork=0 crows_disabled=1",
	"# fpu 0009001F sse 00001F80",
	"# bindings DEADBEEF",
	"# start_tick 0 start_steps 0",
	"# start_time 0",
]


def hex_bits(value):
	"""Encode a float as the 8 hex digits of its IEEE-754 single, as the engine writes them."""
	return "%08X" % struct.unpack("<I", struct.pack("<f", value))[0]


def record(tick, vx, vz, airborne, vy=0.0, pos_y=1.0, yaw=0.5):
	"""One trace record at the given tick: the position, velocity and camera angles are hex floats."""
	fields = [str(tick), str(tick), str(tick * 10),
		hex_bits(0.0), hex_bits(pos_y), hex_bits(0.0),
		hex_bits(vx), hex_bits(vy), hex_bits(vz),
		hex_bits(yaw), hex_bits(0.0),
		"1", "1", str(airborne)]
	return " ".join(fields)


def single_precision(value):
	"""The float32 value the engine stores for a decimal literal, so expectations round the same way."""
	return struct.unpack("<f", struct.pack("<f", value))[0]


# A sprint jump as the trace records it: three ground records at the sprint cap, the jump velocity
# appears while the airborne flag still lags for one record, six airborne records, then a landing.
AIRBORNE_SPEEDS = [11.45, 11.56, 11.67, 11.78, 12.0, 11.9]
RECORDS = (
	[record(t, 0.0, 9.282, 0) for t in range(3)]
	+ [record(3, 0.0, 11.338, 0, vy=6.0)]
	+ [record(4 + i, 0.0, speed, 1, vy=5.0 - i) for i, speed in enumerate(AIRBORNE_SPEEDS)]
	+ [record(10, 0.0, 0.0, 0)]
)


class TraceJumpTest(unittest.TestCase):
	def setUp(self):
		self.dir = tempfile.TemporaryDirectory()

	def tearDown(self):
		self.dir.cleanup()

	def write(self, name, header, records, end=True):
		path = os.path.join(self.dir.name, name)
		lines = list(header) + list(records)
		if end:
			lines.append("# end records=%d hash=00000000" % len(records))
		with open(path, "w", newline="") as f:
			f.write("\r\n".join(lines) + "\r\n")
		return path

	def run_main(self, argv):
		out = io.StringIO()
		with redirect_stdout(out):
			code = tas_trace_jump.main(argv)
		return code, out.getvalue()

	def test_hex_float_decoding(self):
		self.assertEqual(tas_trace_jump.hex_float("3F800000"), 1.0)
		self.assertEqual(tas_trace_jump.hex_float("C0000000"), -2.0)
		self.assertEqual(tas_trace_jump.hex_float("00000000"), 0.0)

	def test_segments_from_synthetic_trace(self):
		path = self.write("jump.txt", HEADER, RECORDS)
		headers, records = tas_trace_jump.parse_trace(path)
		self.assertEqual(headers["lockstep"], "1")
		self.assertEqual(len(records), 11)
		found = tas_trace_jump.segments(records)
		self.assertEqual(len(found), 1)
		segment = found[0]
		self.assertAlmostEqual(segment["ground"], single_precision(9.282), places=6)
		self.assertAlmostEqual(segment["takeoff"], single_precision(AIRBORNE_SPEEDS[0]), places=6)
		self.assertAlmostEqual(segment["peak"], single_precision(max(AIRBORNE_SPEEDS)), places=6)
		self.assertAlmostEqual(segment["end"], single_precision(AIRBORNE_SPEEDS[-1]), places=6)
		self.assertEqual(segment["ticks"], 6)
		self.assertEqual(segment["tick_start"], 4)
		self.assertEqual(segment["tick_end"], 9)
		self.assertEqual(segment["tick_peak"], 8)
		self.assertFalse(segment["open"])

	def test_output_line_and_exit_code(self):
		path = self.write("jump.txt", HEADER, RECORDS)
		code, output = self.run_main([path])
		self.assertEqual(code, 0)
		self.assertEqual(output.splitlines(), [
			"segment 1: ground 9.282 takeoff 11.450 peak 12.000 end 11.900 ticks 6 tick_start 4"])

	def test_unterminated_exit_code(self):
		path = self.write("open.txt", HEADER, RECORDS, end=False)
		code, output = self.run_main([path])
		self.assertEqual(code, 3)
		lines = output.splitlines()
		self.assertTrue(lines[0].startswith("segment 1: ground 9.282 takeoff 11.450 peak 12.000"), lines)
		self.assertTrue(lines[-1].startswith("unterminated trace: "), lines)

	def test_partial_last_line_of_killed_run(self):
		# A process killed mid-write leaves a truncated record and no "# end": the record is dropped.
		path = self.write("killed.txt", HEADER, RECORDS + ["12 12 120 3F800000 3F8"], end=False)
		headers, records = tas_trace_jump.parse_trace(path)
		self.assertEqual(len(records), 11)
		self.assertNotIn("end", headers)

	def test_malformed_record_in_closed_trace_is_an_error(self):
		path = self.write("bad.txt", HEADER, RECORDS[:5] + ["5 5 50 3F800000"] + RECORDS[6:])
		with self.assertRaises(ValueError):
			tas_trace_jump.parse_trace(path)

	def test_second_segment_open_at_end_of_trace(self):
		# Two ground records, the jump velocity one record before the flag, two airborne records, no landing.
		extra = [record(12, 0.0, 9.0, 0), record(13, 0.0, 9.1, 0), record(14, 0.0, 11.0, 0, vy=6.0),
			record(15, 0.0, 10.0, 1), record(16, 0.0, 10.5, 1)]
		path = self.write("two.txt", HEADER, RECORDS + extra)
		found = tas_trace_jump.segments(tas_trace_jump.parse_trace(path)[1])
		self.assertEqual(len(found), 2)
		second = found[1]
		self.assertAlmostEqual(second["ground"], single_precision(9.1), places=6)
		self.assertEqual(second["ticks"], 2)
		self.assertEqual(second["tick_start"], 15)
		self.assertTrue(second["open"])

	def test_ground_unknown_without_history(self):
		records = [record(0, 0.0, 10.0, 1), record(1, 0.0, 10.2, 1), record(2, 0.0, 0.0, 0)]
		path = self.write("early.txt", HEADER, records)
		found = tas_trace_jump.segments(tas_trace_jump.parse_trace(path)[1])
		self.assertEqual(len(found), 1)
		self.assertTrue(math.isnan(found[0]["ground"]))
		code, output = self.run_main([path])
		self.assertEqual(code, 0)
		self.assertTrue(output.startswith("segment 1: ground nan takeoff 10.000"), output)

	def test_no_segment(self):
		path = self.write("flat.txt", HEADER, RECORDS[:3])
		code, output = self.run_main([path])
		self.assertEqual(code, 0)
		self.assertEqual(output.splitlines(), ["no airborne segment in 3 records"])

	def test_usage(self):
		self.assertEqual(tas_trace_jump.main([]), 2)
		self.assertEqual(tas_trace_jump.main([os.path.join(self.dir.name, "missing.txt")]), 2)


if __name__ == "__main__":
	unittest.main()
