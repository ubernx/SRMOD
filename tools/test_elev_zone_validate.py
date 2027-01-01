"""The pure helpers of the elevator zone validation (plan 2026-11-24-tas-elevator-zone, Task r2b; design 15.3):
the zone line parser, the drawn checks, the off-plan rule of the P2 rows and the marked check."""
import importlib.util
import os
import unittest


def _scenario(name):
	path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "tas_scenarios", "%s.py" % name)
	spec = importlib.util.spec_from_file_location(name, path)
	module = importlib.util.module_from_spec(spec)
	spec.loader.exec_module(module)
	return module


zc = _scenario("elev_zone_common")
v = _scenario("elev_zone_validate")


def row(label, result="LIFT", inside=1, drawn=1, cls="P1", d=None, s=None, W=13, other=0.5):
	return {"label": label, "cls": cls, "result": result, "in": inside, "drawn": drawn, "d": d, "s": s, "W": W, "other": other}


class ParseZone(unittest.TestCase):
	def test_with_drawn(self):
		z = zc.parse_zone("[tas_editor] zone pos=1.000,-2.500,3.250 in=1 tri=314210 exact=1 drawn=0\r\n")
		self.assertEqual(z, {"pos": (1.0, -2.5, 3.25), "in": 1, "tri": 314210, "exact": 1, "drawn": 0})

	def test_without_drawn(self):
		z = zc.parse_zone("[tas_editor] zone pos=1.000,2.000,3.000 in=0 tri=7 exact=0")
		self.assertEqual((z["in"], z["tri"], z["drawn"]), (0, 7, None))

	def test_no_triangle(self):
		z = zc.parse_zone("[tas_editor] zone pos=1.000,2.000,3.000 in=0 tri=none exact=0 drawn=0")
		self.assertEqual((z["in"], z["tri"], z["exact"], z["drawn"]), (0, None, 0, 0))

	def test_other_lines(self):
		self.assertIsNone(zc.parse_zone("[tas_editor] zonestats flag=1 cache=none"))
		self.assertIsNone(zc.parse_zone("[tas_editor] zone pos=1.000,2.000,3.000 in=1 tri=7 exact=1 drawn=1 extra=1"))

	def test_zone_info_drawn(self):
		lines = ["[tas_editor] zone pos=1.000,2.000,3.000 in=1 tri=7 exact=1 drawn=1", zc.FLOOR_MARK + "x"]
		self.assertEqual(zc.zone_info(lines), (1, "script", 1))
		self.assertEqual(zc.zone_info([zc.FLOOR_MARK + "x"]), (None, None, None))


class DrawnChecks(unittest.TestCase):
	def test_rule(self):
		ok, text = v.drawn_rule_check([row("a"), row("b", inside=0, drawn=0), row("c", inside=1, drawn=0)])
		self.assertTrue(ok)
		self.assertEqual(text, "elev_zone_validate: no drawn point fails the point rule")
		ok, text = v.drawn_rule_check([row("a"), row("b", inside=0, drawn=1)])
		self.assertFalse(ok)
		self.assertIn("b", text)
		ok, text = v.drawn_rule_check([row("a", drawn=None)])
		self.assertFalse(ok)
		self.assertIn("no drawn=", text)

	def test_cover(self):
		points = [row("p%d" % i) for i in range(17)] + [row("q%d" % i, drawn=0) for i in range(3)] + [row("o", inside=0, drawn=0)]
		ok, text = v.drawn_cover_check(points, "grid points")
		self.assertTrue(ok)
		self.assertEqual(text, "elev_zone_validate: the drawn zone covers the point rule (17 of 20 grid points with in=1 "
			"and other >= 0.386 drawn, 85.0 %)")
		ok, text = v.drawn_cover_check(points + [row("r", drawn=0)], "grid points")
		self.assertFalse(ok)
		self.assertIn("17 of 21", text)
		self.assertFalse(v.drawn_cover_check([row("o", inside=0, drawn=0)], "grid points")[0])

	def test_cover_leaves_out_the_corner_band(self):
		# Points closer than r * 1.1 + 1 mm to an intruder (other < 0.386) or without other are not counted:
		# the polygons may leave them out (design 7.2). 0.386 itself counts.
		band = [row("b%d" % i, drawn=0, other=0.385) for i in range(9)] + [row("n", drawn=0, other=None)]
		points = [row("p%d" % i, other=0.386) for i in range(43)] + band
		ok, text = v.drawn_cover_check(points, "grid points")
		self.assertTrue(ok)
		self.assertIn("43 of 43", text)
		self.assertEqual(v.drawn_ratio(points), (43, 53))
		self.assertFalse(v.drawn_cover_check(band, "grid points")[0])
		self.assertFalse(v.drawn_cover_check(points + [row("q%d" % i, drawn=0, other=0.4) for i in range(8)], "grid points")[0])


class OffPlan(unittest.TestCase):
	def test_off_plan(self):
		self.assertFalse(v.off_plan(row("p2b_8", cls="P2", d=0.08, s=0.12)))
		self.assertTrue(v.off_plan(row("p2a_8", cls="P2", d=0.08, s=0.2801)))
		self.assertFalse(v.off_plan(row("p1_0", d=None, s=None)))
		self.assertFalse(v.off_plan(row("p2b_8", cls="P2", d=0.08, s=None)))

	def test_limits_use_the_second_seam(self):
		class Probe:
			LIMITS_OTHER = {"p1": 8, "seams": 0}
		lim = v.limits("bar", 0.10, Probe)
		self.assertEqual(lim["seams"], 2)
		self.assertEqual([round(d, 4) for d in lim["seam"]], [0.08, 0.13, 0.2])
		self.assertEqual(v.limits("l12", 0.10, Probe)["seams"], 0)
		spots = [{"label": "p1_0", "cls": "P1"}, {"label": "p2a_8", "cls": "P2"}, {"label": "p2b_8", "cls": "P2"}]
		self.assertEqual([s["label"] for s in v.second_seam(spots)], ["p1_0", "p2b_8"])


class Marked(unittest.TestCase):
	def test_marked_check(self):
		rows = [row("a"), row("b"), row("c"), row("v", result="VOID", inside=1), row("x", result="STALL", inside=0)]
		self.assertTrue(v.marked_check(rows)[0])
		ok, text = v.marked_check(rows + [row("s", result="STALL", W=None)])
		self.assertFalse(ok)
		self.assertIn("s STALL W=None", text)
		off = row("o", result="STALL", cls="P2", d=0.08, s=0.30)          # off-plan: listed, not judged
		self.assertTrue(v.marked_check(rows + [off])[0])


if __name__ == "__main__":
	unittest.main()
