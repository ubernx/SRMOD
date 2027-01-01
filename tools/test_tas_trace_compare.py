import os
import tempfile
import unittest

from tools import tas_trace_compare


HEADER = [
	"# tas_trace v1",
	"# build Nov  8 2026 12:00:00",
	"# fixed_step 3C888889",
	"# ph_iterations 18",
	"# lockstep 1",
	"# flags mtPhysics=0 mtNetwork=0 crows_disabled=1",
	"# fpu 0009001F sse 00001F80",
	"# bindings DEADBEEF",
	"# start_tick 0 start_steps 0",
	"# start_time 0",
]

# Records are relative to the trace start: record 1 has tick 0, steps 0, time 0.
RECORDS = [
	"0 0 0 3F800000 40000000 40400000 00000000 00000000 00000000 3F000000 00000000 1 1 0",
	"1 1 10 3F800001 40000000 40400000 00000000 00000000 00000000 3F000000 00000000 1 1 0",
	"2 2 20 3F800002 40000000 40400000 00000000 00000000 00000000 3F000000 00000000 1 1 1",
]


class CompareTest(unittest.TestCase):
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

	def test_identical(self):
		a = self.write("a.txt", HEADER, RECORDS)
		b = self.write("b.txt", HEADER, RECORDS)
		self.assertEqual(tas_trace_compare.compare(a, b), ("identical", "identical: 3 records"))

	def test_build_and_start_anchors_ignored(self):
		hb = list(HEADER)
		hb[1] = "# build Jan  1 2027 00:00:00"
		hb[8] = "# start_tick 5 start_steps 9"
		hb[9] = "# start_time 123456"
		a = self.write("a.txt", HEADER, RECORDS)
		b = self.write("b.txt", hb, RECORDS)
		self.assertEqual(tas_trace_compare.compare(a, b)[0], "identical")

	def test_relative_first_record(self):
		a = self.write("a.txt", HEADER, RECORDS)
		records = tas_trace_compare.parse(a)[1]
		self.assertEqual(records[0][1][:3], ["0", "0", "0"])

	def test_unterminated_same_prefix(self):
		a = self.write("a.txt", HEADER, RECORDS)
		b = self.write("b.txt", HEADER, RECORDS, end=False)
		status, message = tas_trace_compare.compare(a, b)
		self.assertEqual(status, "length")
		self.assertEqual(message, "unterminated trace: %s" % b)

	def test_unterminated_count_differs(self):
		a = self.write("a.txt", HEADER, RECORDS)
		b = self.write("b.txt", HEADER, RECORDS[:2], end=False)
		status, message = tas_trace_compare.compare(a, b)
		self.assertEqual(status, "length")
		self.assertTrue(message.startswith("unterminated: record count differs: 3 vs 2"), message)
		self.assertIn(b, message)

	def test_terminated_count_differs_not_flagged(self):
		a = self.write("a.txt", HEADER, RECORDS)
		b = self.write("b.txt", HEADER, RECORDS[:2])
		status, message = tas_trace_compare.compare(a, b)
		self.assertEqual(status, "length")
		self.assertTrue(message.startswith("record count differs"), message)

	def test_duplicate_header_key(self):
		hb = list(HEADER) + ["# lockstep 1"]
		a = self.write("a.txt", HEADER, RECORDS)
		b = self.write("b.txt", hb, RECORDS)
		status, message = tas_trace_compare.compare(a, b)
		self.assertEqual(status, "header")
		self.assertIn("duplicate header key", message)

	def test_header_differs(self):
		hb = list(HEADER)
		hb[4] = "# lockstep 2"
		a = self.write("a.txt", HEADER, RECORDS)
		b = self.write("b.txt", hb, RECORDS)
		status, message = tas_trace_compare.compare(a, b)
		self.assertEqual(status, "header")
		self.assertIn("lockstep", message)

	def test_record_diverged(self):
		rb = list(RECORDS)
		rb[1] = rb[1].replace("3F800001", "3F800009", 1)
		a = self.write("a.txt", HEADER, RECORDS)
		b = self.write("b.txt", HEADER, rb)
		status, message = tas_trace_compare.compare(a, b)
		self.assertEqual(status, "diverged")
		self.assertTrue(message.startswith("first divergence at record 2 (line 12), field pos.x: "), message)

	def test_length(self):
		a = self.write("a.txt", HEADER, RECORDS)
		b = self.write("b.txt", HEADER, RECORDS[:2])
		self.assertEqual(tas_trace_compare.compare(a, b)[0], "length")

	def test_main_exit_codes(self):
		a = self.write("a.txt", HEADER, RECORDS)
		same = self.write("same.txt", HEADER, RECORDS)
		rb = list(RECORDS)
		rb[1] = rb[1].replace("3F800001", "3F800009", 1)
		div = self.write("div.txt", HEADER, rb)
		hb = list(HEADER)
		hb[4] = "# lockstep 2"
		hdr = self.write("hdr.txt", hb, RECORDS)
		short = self.write("short.txt", HEADER, RECORDS[:2])
		self.assertEqual(tas_trace_compare.main([a, same]), 0)
		self.assertEqual(tas_trace_compare.main([a, div]), 1)
		self.assertEqual(tas_trace_compare.main([a, hdr]), 2)
		self.assertEqual(tas_trace_compare.main([a, short]), 3)
		open_end = self.write("open.txt", HEADER, RECORDS, end=False)
		self.assertEqual(tas_trace_compare.main([a, open_end]), 3)


if __name__ == "__main__":
	unittest.main()
