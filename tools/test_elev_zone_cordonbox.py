"""The pure helpers of the scenario elev_zone_cordonbox (plan 2026-11-25-tas-elevator-zone-cordonbox, Task 3; design
8.10, 15.3): the test file's lines, the spot, grid and zonestats checks, the judgement of a probe row and the row checks."""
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
s = _scenario("elev_zone_cordonbox")

STATS = ("[tas_editor] zonestats flag=1 cache=l01_escape candidates=24151 buckets=25/246 pieces=%d dropped=0 path=world "
	"frame_tris=17901 frame_lines=11040 near=25/25 cut=0%s")


def zone(x, z, inside, drawn, tri=12017, exact=1):
	return "[tas_editor] zone pos=%.3f,%.3f,%.3f in=%d tri=%d exact=%d drawn=%d" % (x, s.TOP, z, inside, tri, exact, drawn)


def spot_lines(change=None):
	lines = [s.STEP + "points"]
	for index, (label, x, z) in enumerate(s.MARKED + s.UNMARKED):
		want = 1 if index < len(s.MARKED) else 0
		inside, drawn = (want, want) if label != change else (want, 1 - want)
		lines.append("[tas_editor] floor pos=%.3f,%.3f,%.3f none" % (x, s.TOP, z))
		lines.append(zone(x, z, inside, drawn, 12018 if label == "strip" else 12017))
	return lines + [s.STEP + "grid"]


def grid_lines(drawn=37, inside=42, false_marks=0, south=0, far=0):
	"""The grid's zone lines: the first 900 points lie on the top, the first <inside> of them pass the rule, the first
	<drawn> are drawn; false_marks more are drawn without passing; south of the drawn ones lie on 12018; far of them
	lie outside DRAWN_BOX."""
	lines = [s.STEP + "grid"]
	for k in range(s.GRID_X[1] * s.GRID_Z[1]):
		if k >= 900:
			lines.append(zone(-247.0, -135.3, 0, 0, 424886, 0))
			continue
		x, z = (-247.60, -135.52) if k >= far else (-247.30, -135.60)
		tri = 12018 if k < south else 12017
		lines.append(zone(x, z, 1 if k < inside else 0, 1 if k < drawn or inside <= k < inside + false_marks else 0, tri))
	return lines + [s.STEP + "probes"]


def texts(checks, ok):
	return [text for passed, text in checks if passed == ok]


def record(wish=16, vx=0.0, vy=0.0, vz=0.0, airborne=0):
	return {"mstate_wishful": wish, "vel.x": vx, "vel.y": vy, "vel.z": vz, "airborne": airborne}


def tap_records():
	"""Crouched (16), forward (1) on records 5 and 6, then the residual falls by 100 per record."""
	records = [record() for _ in range(5)] + [record(17, 0.2), record(17, 0.2)]
	speed = 0.2
	for _ in range(8):
		speed /= 100.0
		records.append(record(16, speed))
	return records


def info(window=None, stall=None, zero=False):
	return {"window": window, "stall": stall, "zero": zero, "lift_ticks": 0}


AGAINST = {"vh": 5e-20, "opposite": "against", "ticks": 8}


class Lines(unittest.TestCase):
	def test_grid(self):
		points = s.grid_points()
		self.assertEqual(len(points), 2091)
		self.assertEqual((points[0], points[-1]), ((-248.0, -136.08), (-247.0, -135.28)))

	def test_file(self):
		lines = s.test_lines(550)
		self.assertEqual(lines[0], "@timeout 600")
		self.assertEqual(lines[-4:], ["@log zone cbox end", "@flush", "quit", ""])
		self.assertIn("tas_highlight_elevator_zone on", lines)
		self.assertIn("@wait_frames 550", lines)
		self.assertEqual(len([line for line in lines if line.startswith("tas_editor_dev zone ")]), 2091 + 11)
		self.assertEqual(len([line for line in lines if line == "load tas_test_cbox"]), len(s.ROWS))
		self.assertIn("tas_editor_dev zone -247.5999 -24.3715935 -135.5204", lines)
		self.assertIn("@move_to -247.6900 -24.1716 -135.5260", lines)

	def test_tap(self):
		self.assertEqual(s.tap(116.642), "yaw(116.642);+crouch;-autosprint;waitPH(45);liftprimer(forward, back, start=-24.2516);"
			"tas_editor_dev floor;tas_editor_dev zone;waitPH(2);-back;waitPH(40);")


class Spots(unittest.TestCase):
	def test_all(self):
		checks = s.spot_checks(zc, spot_lines())
		self.assertEqual(len(checks), 1 + 11)
		self.assertEqual(texts(checks, False), [])

	def test_marked_not_drawn(self):
		bad = texts(s.spot_checks(zc, spot_lines("save")), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("marked spot save", bad[0])
		self.assertIn("in=1 drawn=0", bad[0])

	def test_unmarked_drawn(self):
		bad = texts(s.spot_checks(zc, spot_lines("n10")), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("unmarked spot n10", bad[0])

	def test_missing_line(self):
		checks = s.spot_checks(zc, spot_lines()[:-3] + [s.STEP + "grid"])
		self.assertEqual([passed for passed, _ in checks], [False])


class Grid(unittest.TestCase):
	def test_predicted(self):
		checks = s.grid_checks(zc, grid_lines())
		self.assertEqual(len(checks), 7)
		self.assertEqual(texts(checks, False), [])

	def test_false_mark(self):
		bad = texts(s.grid_checks(zc, grid_lines(false_marks=1)), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("where the point rule fails", bad[0])

	def test_nothing_drawn(self):
		bad = texts(s.grid_checks(zc, grid_lines(drawn=0, inside=0)), False)
		self.assertEqual(len(bad), 3)

	def test_whole_top_drawn(self):
		bad = texts(s.grid_checks(zc, grid_lines(drawn=900, inside=900)), False)
		self.assertEqual(len(bad), 2)

	def test_south_and_far(self):
		bad = texts(s.grid_checks(zc, grid_lines(south=2)), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("south triangle", bad[0])
		bad = texts(s.grid_checks(zc, grid_lines(far=2)), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("lies in x", bad[0])

	def test_short(self):
		checks = s.grid_checks(zc, [s.STEP + "grid", zone(-247.6, -135.52, 1, 1), s.STEP + "probes"])
		self.assertEqual([passed for passed, _ in checks], [False])


class Stats(unittest.TestCase):
	def lines(self, pieces, tail):
		return [s.STEP + "on", STATS % (pieces, tail), s.STEP + "off again"]

	def test_predicted(self):
		checks = s.stats_checks(zv, self.lines(7625, " copies=150"))
		self.assertEqual([passed for passed, _ in checks], [True, True, True])

	def test_both_copies_drawn(self):
		bad = texts(s.stats_checks(zv, self.lines(7635, " copies=150")), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("pieces=7635", bad[0])

	def test_no_copy_skipped(self):
		bad = texts(s.stats_checks(zv, self.lines(7625, " copies=0")), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("copies=0", bad[0])

	def test_old_line(self):
		checks = s.stats_checks(zv, self.lines(7615, ""))
		self.assertEqual([passed for passed, _ in checks], [False])
		self.assertIn("no zonestats line with copies=", checks[0][1])


class Judge(unittest.TestCase):
	def test_engaged(self):
		records = tap_records() + [record(144, 1e-20, 5.8, 0.0, 1), record(144, 1e-20, 5.6, 0.0, 1)]
		records += [record(146, 1e-20, 5.4, 0.0, 1), record(146, 1e-20, 5.4, 0.0, 1), record(144, 1e-20, 5.4, 0.0, 1), record(144, 1e-20, 5.2, 0.0, 1)]
		self.assertEqual(s.judge(info(AGAINST), records), "ENGAGED")

	def test_one_frozen_tick(self):
		records = tap_records() + [record(144, 1e-20, 5.8, 0.0, 1), record(146, 1e-20, 5.6, 0.0, 1), record(146, 1e-20, 5.6, 0.0, 1), record(144, 1e-20, 5.4, 0.0, 1)]
		self.assertEqual(s.judge(info(AGAINST), records), "WINDOW")

	def test_along(self):
		records = tap_records() + [record(144, 1e-20, 5.8, 0.0, 1)]
		self.assertEqual(s.judge(info({"vh": 5e-21, "opposite": "along", "ticks": 15}), records), "WINDOW")

	def test_asleep(self):
		records = tap_records() + [record(16, 1.4e-18, -9.5e-5) for _ in range(12)]
		self.assertEqual(s.judge(info(stall={"ticks": 60, "vh": 1.4e-18}), records), "ASLEEP")

	def test_stall(self):
		records = tap_records() + [record(16, 1e-8 * (k + 1), 0.008) for k in range(30)]
		self.assertEqual(s.judge(info(stall={"ticks": 60, "vh": 4.2e-8}), records), "STALL")

	def test_zero_and_void(self):
		records = tap_records() + [record() for _ in range(30)]
		self.assertEqual(s.judge(info(zero=True), records), "ZERO")
		self.assertEqual(s.judge(info(), records), "VOID")
		self.assertEqual(s.judge(info(), []), "VOID")


class Rows(unittest.TestCase):
	def rows(self, **changes):
		rows = [{"label": label, "marked": marked, "result": "ENGAGED" if marked else "STALL", "tri": 12017,
			"in": 1 if marked else 0, "drawn": 1 if marked else 0} for label, marked, _, _, _, _ in s.ROWS]
		for label, fields in changes.items():
			next(row for row in rows if row["label"] == label).update(fields)
		return rows

	def test_all(self):
		checks = s.row_checks(self.rows())
		self.assertEqual(len(checks), len(s.ROWS) + 1)
		self.assertEqual(texts(checks, False), [])

	def test_asleep_is_not_judged(self):
		checks = s.row_checks(self.rows(lift_save={"result": "ASLEEP"}))
		self.assertEqual(texts(checks, False), [])
		self.assertTrue(any("not judged" in text for _, text in checks))

	def test_marked_stall(self):
		bad = texts(s.row_checks(self.rows(lift_best={"result": "STALL"})), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("marked row lift_best: STALL", bad[0])

	def test_too_few_engaged(self):
		bad = texts(s.row_checks(self.rows(lift_save={"result": "ASLEEP"}, lift_best={"result": "ASLEEP"})), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("2 marked rows engaged", bad[0])

	def test_marked_not_drawn(self):
		bad = texts(s.row_checks(self.rows(lift_a20d12={"in": 0, "drawn": 0})), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("lift_a20d12", bad[0])

	def test_control(self):
		bad = texts(s.row_checks(self.rows(edge_n15={"result": "ENGAGED"})), False)
		self.assertEqual(len(bad), 1)
		self.assertIn("control row edge_n15", bad[0])
		bad = texts(s.row_checks(self.rows(deep_n85={"drawn": 1})), False)
		self.assertEqual(len(bad), 1)
		self.assertEqual(texts(s.row_checks(self.rows(edge_d15={"result": "ASLEEP"})), False), [])


if __name__ == "__main__":
	unittest.main()
