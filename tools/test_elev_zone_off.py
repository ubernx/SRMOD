"""The guards and the tracked baseline of the off proof (plan 2026-11-24-tas-elevator-zone, task rf; rf-review I2, M7):
same_dump fails on 0 compared lines, run_dump needs 2 dump blocks, and the baseline and the round-1 files are read from
the tracked copy when <OUT_DIR> has none."""
import importlib.util
import json
import os
import shutil
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
	sys.path.insert(0, HERE)

import tas_zone_spots


def _scenario(name):
	path = os.path.join(HERE, "tas_scenarios", "%s.py" % name)
	spec = importlib.util.spec_from_file_location(name, path)
	module = importlib.util.module_from_spec(spec)
	spec.loader.exec_module(module)
	return module


off = _scenario("elev_zone_off")

STEP = "step t=%d s=1 sched=1 seed=0 csr=00009FFD p=0"
SIDE = "step t=%d s=1 sched=0 seed=0 csr=00009FFD p=0"   # a side step: not compared


class FakeHarness(object):
	def __init__(self, out_dir):
		self.OUT_DIR = out_dir


class Guards(unittest.TestCase):
	def test_same_dump_fails_without_compared_lines(self):
		a, b = [SIDE % 6, "tri t=6 x"], [SIDE % 9, "sup t=9"]
		ok, why = off.same_dump(a, b)
		self.assertFalse(ok)
		self.assertIn("no compared line", why)
		self.assertTrue(off.same_dump([STEP % 6, SIDE % 6], [STEP % 9, SIDE % 9])[0])   # t= counted from the first line

	def test_run_dump_needs_two_blocks(self):
		folder = tempfile.mkdtemp()
		try:
			os.makedirs(os.path.join(folder, off.NAME))
			h = FakeHarness(folder)
			anchor = ["[tas_editor] cd begin", "[tas_editor] cd " + STEP % 1, "[tas_editor] cd end"]
			run = ["[tas_editor] cd begin", "[tas_editor] cd " + STEP % 7, "[tas_editor] cd end"]
			self.assertIsNone(off.run_dump(h, "off", anchor))
			self.assertEqual(off.run_dump(h, "off", anchor + ["x"] + run), [STEP % 7])
		finally:
			shutil.rmtree(folder)


class TrackedCopies(unittest.TestCase):
	def test_baseline_from_the_tracked_copy(self):
		empty = tempfile.mkdtemp()
		try:
			h = FakeHarness(empty)
			self.assertEqual(off.baseline_folder(h), off.TRACKED_DIR)
			with open(os.path.join(off.TRACKED_DIR, "baseline.json"), encoding="ascii") as f:
				key = json.load(f)["key"]
			baseline = off.load_baseline(h, key)
			self.assertIsNotNone(baseline)
			trace, dump = baseline
			self.assertEqual(os.path.dirname(trace), off.TRACKED_DIR)
			self.assertGreater(len(off.compared(dump)), 0)
			self.assertIsNone(off.load_baseline(h, dict(key, size=1)))   # another save: no baseline
		finally:
			shutil.rmtree(empty)

	def test_out_dir_copy_comes_first(self):
		folder = tempfile.mkdtemp()
		try:
			own = os.path.join(folder, off.NAME)
			os.makedirs(own)
			for name in off.BASELINE_FILES:
				shutil.copyfile(os.path.join(off.TRACKED_DIR, name), os.path.join(own, name))
			self.assertEqual(off.baseline_folder(FakeHarness(folder)), own)
			os.remove(os.path.join(own, "baseline_trace.txt"))                  # incomplete: the tracked copy
			self.assertEqual(off.baseline_folder(FakeHarness(folder)), off.TRACKED_DIR)
		finally:
			shutil.rmtree(folder)

	def test_baseline_note_names_folder_and_commit(self):
		empty = tempfile.mkdtemp()
		try:
			with open(os.path.join(off.TRACKED_DIR, "baseline.json"), encoding="ascii") as f:
				commit = json.load(f)["commit"]
			note = off.baseline_note(FakeHarness(empty))
			self.assertEqual(note, "NOTE elev_zone_off: baseline folder=%s commit=%s" % (off.TRACKED_DIR, commit))
		finally:
			shutil.rmtree(empty)

	def test_round1_files_from_the_tracked_copy(self):
		empty = tempfile.mkdtemp()
		try:
			scan, skip_tris, skip_y = tas_zone_spots.round1_skips(empty)
			self.assertTrue(scan["exact"])
			self.assertTrue(skip_tris)
			self.assertEqual(tas_zone_spots.fixture_path(empty, "elev_zone_scan_l12.txt"),
				os.path.join(tas_zone_spots.TRACKED_DIR, "elev_zone_scan_l12.txt"))
			self.assertTrue(os.path.isfile(tas_zone_spots.fixture_path(empty, "elev_zone_scan_l12.txt")))
		finally:
			shutil.rmtree(empty)


if __name__ == "__main__":
	unittest.main()
