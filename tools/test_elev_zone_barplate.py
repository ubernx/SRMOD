"""The pure helpers of the scenario elev_zone_barplate (design 2026-11-26-tas-zone-barplate, plane twins): the test file's
lines, the plate's outline, the spot, grid and zonestats checks, the picture verdict and the row checks."""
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
zv = _scenario("elev_zone_view")
s = _scenario("elev_zone_barplate")

STATS = ("[tas_editor] zonestats flag=1 cache=%s candidates=22918 buckets=53/279 pieces=21003 dropped=3 path=world "
	"frame_tris=39958 frame_lines=25763 near=%s cut=1 copies=398")


def zone(x, z, inside, drawn, tri=397265, exact=1):
	return "[tas_editor] zone pos=%.3f,%.3f,%.3f in=%d tri=%d exact=%d drawn=%d" % (x, s.PLANE, z, inside, tri, exact, drawn)


def spot_lines(change=None, tri=None):
	lines = [s.STEP + "points"]
	spots = [(spot, 1) for spot in s.MARKED] + [(spot, 0) for spot in s.UNMARKED] + [(spot, 1) for spot in s.CONTROL]
	for (label, x, z, tile), want in spots:
		inside, drawn = (want, want) if label != change else (want, 1 - want)
		lines.append("[tas_editor] floor pos=%.3f,%.3f,%.3f none" % (x, s.PLANE, z))
		lines.append(zone(x, z, inside, drawn, tri if tri is not None and label == change else (tile or 397265)))
	return lines + [s.STEP + "grid"]


def grid_lines(drawn=712, inside=715, false_marks=0):
	"""The grid's zone lines: the first 1000 points lie on the plate, the first <inside> of them pass the rule, the first
	<drawn> are drawn; false_marks more (off the plate) are drawn without passing."""
	lines = [s.STEP + "grid"]
	for k in range(s.GRID_X[1] * s.GRID_Z[1]):
		if k < 1000:
			lines.append(zone(219.233, 125.310, 1 if k < inside else 0, 1 if k < drawn else 0, 399088))
		else:
			lines.append(zone(218.81, 124.89, 0, 1 if k < 1000 + false_marks else 0))
	return lines + [s.STEP + "probes"]


def texts(checks, ok):
	return [text for passed, text in checks if passed == ok]


class Lines(unittest.TestCase):
	def test_grid(self):
		points = s.grid_points()
		self.assertEqual(len(points), 1936)
		self.assertEqual((points[0], points[-1]), ((218.8, 124.88), (219.66, 125.74)))
		self.assertTrue(all(any(abs(x - px) <= 0.02 for x, _ in points) for px, _ in s.PLATE))

	def test_file(self):
		lines = s.test_lines(550)
		self.assertEqual(lines[0], "@timeout 600")
		self.assertEqual(lines[-4:], ["@log zone bplate end", "@flush", "quit", ""])
		self.assertIn("tas_highlight_elevator_zone on", lines)
		self.assertIn("@wait_frames 550", lines)
		self.assertEqual(len([line for line in lines if line.startswith("tas_editor_dev zone ")]), 1936 + 17)
		self.assertEqual(len([line for line in lines if line == "load tas_test_bplate"]), len(s.ROWS))
		self.assertIn("tas_editor_dev zone 219.3585 -5.4481797 125.1419", lines)
		self.assertIn("@move_to 219.3590 -5.4782 125.1460", lines)

	def test_heights(self):
		self.assertEqual(s.PLANE, -5.448179721832275)
		self.assertEqual((s.PLACED, s.ENGAGE), (-5.4782, -5.3282))

	def test_tap(self):
		self.assertEqual(s.tap(-172.422), "yaw(-172.422);+crouch;-autosprint;waitPH(45);liftprimer(forward, back, start=-5.3282);"
			"tas_editor_dev floor;tas_editor_dev zone;waitPH(2);-back;waitPH(40);")


class Plate(unittest.TestCase):
	def test_spots(self):
		for label, x, z, tile in s.MARKED + s.UNMARKED + s.CONTROL:
			self.assertEqual(s.on_plate(x, z), tile in s.PLATE_TRIS, label)

	def test_corners_and_outside(self):
		self.assertTrue(all(s.on_plate(x, z) for x, z in s.PLATE))
		self.assertTrue(s.on_plate(219.233, 125.310))
		self.assertFalse(s.on_plate(218.80, 124.88))
		self.assertFalse(s.on_plate(219.66, 125.74))


class Spots(unittest.TestCase):
	def test_all(self):
		checks = s.spot_checks(zc, spot_lines())
		self.assertEqual(len(checks), 1 + 17)
		self.assertEqual(texts(checks, False), [])

	def test_marked_not_drawn(self):
		bad = texts(s.spot_checks(zc, spot_lines("in_088")), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("marked spot in_088", bad[0])
		self.assertIn("in=1 drawn=0", bad[0])

	def test_unmarked_drawn(self):
		bad = texts(s.spot_checks(zc, spot_lines("save")), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("unmarked spot save", bad[0])

	def test_control(self):
		bad = texts(s.spot_checks(zc, spot_lines("ctl")), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("control spot ctl", bad[0])

	def test_other_tile(self):
		bad = texts(s.spot_checks(zc, spot_lines("p1_105", 399104)), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("tri=399104", bad[0])

	def test_missing_line(self):
		checks = s.spot_checks(zc, spot_lines()[:-3] + [s.STEP + "grid"])
		self.assertEqual([passed for passed, _ in checks], [False])


class Grid(unittest.TestCase):
	def test_predicted(self):
		checks = s.grid_checks(zc, grid_lines())
		self.assertEqual(len(checks), 5)
		self.assertEqual(texts(checks, False), [])

	def test_false_mark(self):
		bad = texts(s.grid_checks(zc, grid_lines(false_marks=1)), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("where the point rule fails", bad[0])

	def test_old_rule(self):
		bad = texts(s.grid_checks(zc, grid_lines(drawn=0, inside=0)), False)
		self.assertEqual(len(bad), 3)

	def test_drawn_short(self):
		bad = texts(s.grid_checks(zc, grid_lines(drawn=400)), False)
		self.assertEqual(len(bad), 2)

	def test_whole_plate(self):
		bad = texts(s.grid_checks(zc, grid_lines(drawn=1000, inside=1000)), False)
		self.assertEqual(len(bad), 2)

	def test_short(self):
		checks = s.grid_checks(zc, [s.STEP + "grid", zone(219.2, 125.3, 1, 1), s.STEP + "probes"])
		self.assertEqual([passed for passed, _ in checks], [False])


class Stats(unittest.TestCase):
	def lines(self, cache="l05_bar", near="53/53"):
		return [s.STEP + "on", STATS % (cache, near), s.STEP + "off again"]

	def test_built(self):
		self.assertEqual([passed for passed, _ in s.stats_checks(zv, self.lines())], [True])

	def test_near_not_built(self):
		self.assertEqual([passed for passed, _ in s.stats_checks(zv, self.lines(near="52/53"))], [False])

	def test_other_level(self):
		self.assertEqual([passed for passed, _ in s.stats_checks(zv, self.lines(cache="l01_escape"))], [False])

	def test_no_line(self):
		checks = s.stats_checks(zv, [s.STEP + "on", s.STEP + "off again"])
		self.assertEqual([passed for passed, _ in checks], [False])


class Picture(unittest.TestCase):
	def test_region(self):
		x0, x1, y0, y1 = s.region_of(1280, 720)
		self.assertTrue(0 <= x0 < x1 <= 1280 and 0 <= y0 < y1 <= 720)

	def test_verdict(self):
		self.assertTrue(s.picture_verdict(500, 0, 9000, 1.0, zv.VISIBLE)[0])
		self.assertFalse(s.picture_verdict(400, 0, 9000, 1.0, zv.VISIBLE)[0])
		self.assertFalse(s.picture_verdict(9000, 600, 9000, 1.0, zv.VISIBLE)[0])
		self.assertTrue(s.picture_verdict(9000, 600, 9000, 2.0, zv.VISIBLE)[0])


class Rows(unittest.TestCase):
	def rows(self, **changes):
		rows = [{"label": label, "marked": marked, "tile": tile, "result": "ENGAGED" if marked else "STALL", "tri": tile or 397265,
			"in": 1 if marked else 0, "drawn": 1 if marked else 0} for label, marked, _, _, _, tile in s.ROWS]
		for label, fields in changes.items():
			next(row for row in rows if row["label"] == label).update(fields)
		return rows

	def test_all(self):
		checks = s.row_checks(self.rows())
		self.assertEqual(len(checks), len(s.ROWS) + 1)
		self.assertEqual(texts(checks, False), [])

	def test_concrete_tri(self):
		self.assertEqual(texts(s.row_checks(self.rows(bp_p1_088={"tri": 397265})), False), [])

	def test_asleep_is_not_judged(self):
		checks = s.row_checks(self.rows(bp_p1_105={"result": "ASLEEP"}))
		self.assertEqual(texts(checks, False), [])
		self.assertTrue(any("not judged" in text for _, text in checks))

	def test_too_few_engaged(self):
		bad = texts(s.row_checks(self.rows(bp_p1_105={"result": "ASLEEP"}, bp_in_088={"result": "ASLEEP"})), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("1 marked rows engaged", bad[0])

	def test_marked_not_drawn(self):
		bad = texts(s.row_checks(self.rows(bp_in_088={"in": 0, "drawn": 0})), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("marked row bp_in_088", bad[0])

	def test_marked_stall(self):
		bad = texts(s.row_checks(self.rows(bp_p1_088={"result": "STALL"})), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("marked row bp_p1_088: STALL", bad[0])

	def test_control(self):
		bad = texts(s.row_checks(self.rows(bp_p2_088={"result": "ENGAGED"})), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("control row bp_p2_088", bad[0])
		bad = texts(s.row_checks(self.rows(bp_p2_088={"drawn": 1})), False)
		self.assertEqual(len(bad), 1)
		bad = texts(s.row_checks(self.rows(bp_p2_088={"in": 1})), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("control row bp_p2_088", bad[0])
		self.assertEqual(texts(s.row_checks(self.rows(bp_p2_088={"result": "ASLEEP"})), False), [])


if __name__ == "__main__":
	unittest.main()
