import io
import math
import unittest
from contextlib import redirect_stdout

from tools import strafe_sim


class StrafeSimTest(unittest.TestCase):
	def test_reference_no_lost_kicks(self):
		peak, ph, lost = strafe_sim.run(strafe_sim.pol_greedy_hyst, {"W"}, 6.0)
		self.assertEqual(ph.steps, 600)
		self.assertEqual(ph.pushes, 600)
		self.assertEqual(lost, 0)
		self.assertEqual(ph.brakes, 0)
		self.assertTrue(50.0 <= peak <= 50.5, "peak %.4f outside [50.0, 50.5]" % peak)
		out = io.StringIO()
		with redirect_stdout(out):
			rc = strafe_sim.main(["--reference"])
		self.assertEqual(rc, 0)
		line = out.getvalue().strip()
		self.assertEqual(line, "reference sprint W N=1: peak=%.4f kicks=600/600" % peak)

	def test_heading_spread(self):
		peaks = []
		for heading in (0.0, 45.0, 137.0):
			peak, ph, lost = strafe_sim.run(strafe_sim.pol_greedy_hyst, {"W"}, 6.0,
				yaw0=math.radians(heading))
			self.assertEqual(lost, 0, "heading %.0f lost %d kicks" % (heading, lost))
			peaks.append(peak)
		self.assertLessEqual(max(peaks) - min(peaks), 0.15, "peaks %r" % peaks)

	def test_straight_three_kicks(self):
		peak, ph, lost = strafe_sim.run(strafe_sim.pol_straight, {"W"}, 6.0)
		self.assertEqual(ph.pushes, 3)
		self.assertEqual(lost, 597)

	def test_naive_loses_kicks(self):
		peak, ph, lost = strafe_sim.run(strafe_sim.pol_greedy_naive, {"W"}, 6.0)
		self.assertLess(ph.pushes, 100)

	def test_lockstep2_loses_kicks(self):
		peak, ph, lost = strafe_sim.run(strafe_sim.pol_greedy_hyst, {"W"}, 6.0, lockstep=2)
		self.assertEqual(ph.steps, 600)
		self.assertLess(ph.pushes, 600)
		self.assertEqual(ph.pushes + lost, 600)
		out = io.StringIO()
		with redirect_stdout(out):
			rc = strafe_sim.main(["--reference", "--lockstep", "2"])
		self.assertEqual(rc, 0)
		self.assertEqual(out.getvalue().strip(),
			"reference sprint W N=2: peak=%.4f kicks=%d/600" % (peak, ph.pushes))

	def test_long_fall_speed_cap(self):
		"""The 150 m/s cap of SafeAndLimitVelocity engages about 7.5 s into a free fall and ends the gain."""
		peak, ph, lost = strafe_sim.run(strafe_sim.pol_greedy_hyst, {'W'}, 12.0)
		self.assertGreater(peak, 55.0)
		self.assertLess(peak, 70.0)
		self.assertLess(ph.hspeed(), peak - 10.0)

	def test_parse_keys(self):
		self.assertEqual(strafe_sim.parse_keys("wa"), frozenset("WA"))
		self.assertEqual(strafe_sim.parse_keys("W+D"), frozenset("WD"))
		with self.assertRaises(ValueError):
			strafe_sim.parse_keys("x")


if __name__ == "__main__":
	unittest.main()
