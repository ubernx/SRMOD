"""The spot planner, the result classes and the decision gate of the elevator zone experiment
(plan 2026-11-24-tas-elevator-zone, Task 4; design 8.3 to 8.5) on a made-up scan."""
import collections
import importlib.util
import math
import os
import unittest

from tools import tas_zone_spots


def _common():
	path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "tas_scenarios", "elev_zone_common.py")
	spec = importlib.util.spec_from_file_location("elev_zone_common", path)
	module = importlib.util.module_from_spec(spec)
	spec.loader.exec_module(module)
	return module


SCAN = """[tas_editor] floorscan r=40 tris=6 exact=2 near=1 slope=1
[tas_editor] floorscan exact tri=10 inr=2.343 tilt=0.000e+00 mtl=materials\\concrete v=0.0000,1.0000,0.0000;0.0000,1.0000,8.0000;8.0000,1.0000,0.0000
[tas_editor] floorscan exact tri=11 inr=2.343 tilt=0.000e+00 mtl=materials\\concrete v=8.0000,1.0000,0.0000;0.0000,1.0000,8.0000;8.0000,1.0000,8.0000
[tas_editor] floorscan near tri=20 inr=1.000 tilt=3.000e-04 mtl=materials\\asphalt v=20.0000,1.0000,0.0000;20.0000,1.0003,4.0000;23.0000,1.0000,0.0000
[tas_editor] floorscan slope tri=30 inr=1.000 tilt=1.000e-01 mtl=materials\\earth v=40.0000,1.0000,0.0000;40.0000,1.4000,4.0000;43.0000,1.0000,0.0000
[tas_editor] floorscan seam tri=10 tri2=11 p=8.0000,1.0000,0.0000 q=0.0000,1.0000,8.0000
[tas_editor] floorscan end""".splitlines()


class Plan(unittest.TestCase):
	def test_classes(self):
		spots = tas_zone_spots.plan_spots(tas_zone_spots.parse_scan(SCAN), 0.92)
		by = collections.Counter(s["cls"] for s in spots)
		self.assertEqual((by["P1"], by["P2"], by["P3"], by["P4"]), (2, 9, 1, 1))

	def test_seam_spots(self):
		spots = [s for s in tas_zone_spots.plan_spots(tas_zone_spots.parse_scan(SCAN), 0.92) if s["cls"] == "P2"]
		for s, d in zip(spots, (0, 0.01, 0.02, 0.03, 0.05, 0.08, 0.12, 0.20, 0.35)):
			x, _, z = s["target"]
			self.assertAlmostEqual(abs(x + z - 8) / math.sqrt(2), d, places=4)          # distance from the seam x + z = 8
			sx, sy, sz = s["start"]
			self.assertAlmostEqual(math.hypot(x - sx, z - sz), 0.92, places=4)
			self.assertAlmostEqual(abs(sx + sz - 8) / math.sqrt(2), d, places=4)        # the walk runs beside the seam
			self.assertAlmostEqual(sy, 1.05, places=4)


class Gate(unittest.TestCase):
	def rows(self, extra=()):
		base = [dict(label="c0", cls="C0", result="LIFT", W=13, exact=1, tilt=0.0, mtl="a", edge=0.9, other=0.9, tri=1)]
		base += [dict(label="p1_%d" % i, cls="P1", result="LIFT", W=13, exact=1, tilt=0.0, mtl="a", edge=0.8, other=0.8, tri=10 + i) for i in range(4)]
		base += [dict(label="p3_%d" % i, cls="P3", result="STALL", W=None, exact=0, tilt=3e-4, mtl="b", edge=0.8, other=0.8, tri=20 + i) for i in range(3)]
		base += [dict(label="p2_%d" % i, cls="P2", result=("STALL" if d <= 0.03 else "LIFT"), W=(None if d <= 0.03 else 13), exact=1, tilt=0.0, mtl="a", edge=d, other=0.36, tri=10)
			for i, d in enumerate((0.0, 0.01, 0.02, 0.03, 0.05, 0.08, 0.12, 0.20, 0.35))]
		return base + list(extra)

	def test_go(self):
		g = tas_zone_spots.gate(self.rows())
		self.assertEqual((g["verdict"], g["W0"]), ("GO", 13))
		self.assertAlmostEqual(g["d_bad"], 0.03); self.assertAlmostEqual(g["b"], 0.05)

	def test_no_bad_seam_spot_gives_two_centimetres(self):
		rows = [dict(r, result="LIFT", W=13) if r["cls"] == "P2" else r for r in self.rows()]
		self.assertAlmostEqual(tas_zone_spots.gate(rows)["b"], 0.02)

	def test_late_window_is_bad(self):
		rows = [dict(r, W=20) if r["label"] == "p2_4" else r for r in self.rows()]      # W0 + 3 = 16
		self.assertAlmostEqual(tas_zone_spots.gate(rows)["b"], 0.07)

	def test_inexact_lift_stops(self):
		g = tas_zone_spots.gate(self.rows([dict(label="x", cls="P3", result="LIFT", W=13, exact=0, tilt=1e-4, mtl="b", edge=0.8, other=0.8, tri=99)]))
		self.assertEqual(g["verdict"], "STOP")

	def test_far_seam_failure_recalibrates(self):
		rows = [dict(r, result="STALL", W=None) if r["label"] == "p2_8" else r for r in self.rows()]   # bad at 0.35
		self.assertEqual(tas_zone_spots.gate(rows)["verdict"], "RECALIBRATE")

	def test_control_failure_stops(self):
		rows = [dict(r, result="STALL", W=None) if r["cls"] == "C0" else r for r in self.rows()]
		self.assertEqual(tas_zone_spots.gate(rows)["verdict"], "STOP")

	def test_too_few_spots_recalibrates(self):
		rows = [r for r in self.rows() if r["cls"] != "P3"]
		self.assertEqual(tas_zone_spots.gate(rows)["verdict"], "RECALIBRATE")

	def test_final_gate_waives_the_missing_nearly_flat_class(self):
		# Design 8.5, last paragraph: no P3 spot in either level after the widening; G3 holds on the spots that exist.
		rows = [r for r in self.rows() if r["cls"] != "P3"]
		rows.append(dict(label="p4_0", cls="P4", result="STALL", W=None, exact=0, tilt=0.1, mtl="c", edge=0.8, other=0.8, tri=30))
		g = tas_zone_spots.gate(rows, final=True)
		self.assertEqual((g["verdict"], g["G3"]), ("GO", True))
		self.assertIn("no P3 spot", g["why"])

	def test_measured_edge_does_not_widen_the_band_limit(self):
		# A P2 spot that ends on another triangle can measure edge >= WIDE_EDGE in the first round; the limit stays 0.25.
		rows = [dict(r, result="STALL", W=None) if r["label"] == "p2_8" else r for r in self.rows()]   # bad at 0.35
		rows.append(dict(label="p2_stray", cls="P2", result="LIFT", W=13, exact=1, tilt=0.0, mtl="a", edge=0.5, other=0.5, tri=12, d=0.2))
		g = tas_zone_spots.gate(rows)
		self.assertEqual((g["verdict"], g["G4"]), ("RECALIBRATE", False))

	def test_planned_widened_round_uses_the_wide_limit(self):
		rows = [dict(r, result="STALL", W=None) if r["label"] == "p2_8" else r for r in self.rows()]   # bad at 0.35
		rows.append(dict(label="p2_60", cls="P2", result="LIFT", W=13, exact=1, tilt=0.0, mtl="a", edge=0.6, other=0.36, tri=10, d=0.6))
		self.assertTrue(tas_zone_spots.widened(rows))
		self.assertEqual(tas_zone_spots.gate(rows)["verdict"], "GO")
		self.assertEqual(tas_zone_spots.gate(rows, wide=False)["verdict"], "RECALIBRATE")
		bad = [dict(r, result="STALL", W=None) if r["label"] == "p2_60" else r for r in rows]          # still bad at 0.6
		self.assertEqual(tas_zone_spots.gate(bad)["verdict"], "STOP")


class TraceProblem(unittest.TestCase):
	def test_window_without_trace_is_a_problem(self):
		zc = _common()
		window = {"vh": 1.0, "opposite": "against", "ticks": 13}
		records, error = zc.load_trace(os.path.join(os.path.dirname(os.path.abspath(__file__)), "no_such_trace.txt"))
		self.assertEqual(records, [])
		problem = zc.trace_problem("bar_p1_0", {"window": window}, records, error)
		self.assertIn("bar_p1_0", problem); self.assertIn("no trace file", problem)
		self.assertIsNotNone(zc.trace_problem("bar_p1_0", {"window": window}, [], None))
		self.assertIsNone(zc.trace_problem("bar_p1_0", {"window": None}, [], error))
		self.assertIsNone(zc.trace_problem("bar_p1_0", {"window": window}, [{"airborne": True}], None))


class Classify(unittest.TestCase):
	def test_results(self):
		c = tas_zone_spots.classify
		self.assertEqual(c(dict(window=dict(vh=1e-20, opposite="against", ticks=13), stall=None, zero=False, lift_ticks=40)), "LIFT")
		self.assertEqual(c(dict(window=dict(vh=1e-20, opposite="along", ticks=32), stall=None, zero=False, lift_ticks=0)), "WINDOW")
		self.assertEqual(c(dict(window=dict(vh=1e-20, opposite="against", ticks=13), stall=None, zero=False, lift_ticks=5)), "WINDOW")
		self.assertEqual(c(dict(window=None, stall=dict(ticks=60, vh=2e-10), zero=False, lift_ticks=0)), "STALL")
		self.assertEqual(c(dict(window=None, stall=None, zero=True, lift_ticks=0)), "ZERO")
		self.assertEqual(c(dict(window=None, stall=None, zero=False, lift_ticks=0)), "VOID")



def rec(vx=0.0, vy=0.0, x=0.0, y=1.0, mw=17):
	return {"vel.x": vx, "vel.y": vy, "vel.z": 0.0, "pos.x": x, "pos.y": y, "pos.z": 0.0, "mstate_wishful": mw, "mstate": 16, "airborne": 0}

def probe_run(depth=0.005, block=None, dead_stop=False, kick=0.0):
	"""A probe along +x on a floor at y = 1: 60 records of walk at 1.6 m/s (standing still from record `block` on), the key
	release at record 60, a brake of 0.5 m/s per record, rest, the jump at record 73 and +back 30 records later.
	Returns (records, the x of the rest place)."""
	out, x, v = [], 0.0, 1.6
	for i in range(60):
		v = 0.0 if block is not None and i >= block else 1.6
		out.append(rec(vx=v, x=x, y=1.0 - depth))
		x += v * 0.01
	for i in range(13):
		out.append(rec(vx=v, x=x, y=1.0 - depth, mw=16))
		x += v * 0.01
		v = 0.0 if dead_stop else max(0.0, v - 0.5)
	for i in range(30):
		out.append(rec(vx=kick if i >= 5 else 0.0, vy=5.8 - 0.19 * i, x=x, y=1.0 + 0.05 * i, mw=16))
	out.append(rec(vy=-0.1, x=x, y=1.9, mw=18))
	return out + [rec(x=x, y=1.0 - depth, mw=16)] * 10, x

class Arrival(unittest.TestCase):
	def arr(self, has_window=True, off=0.0, **kw):
		records, x = probe_run(**kw)
		return tas_zone_spots.arrival(records, {"tilt": 0.0, "ys": (1.0, 1.0, 1.0), "pos": (x + off, 1.0, 0.0)}, has_window)

	def test_valid(self):
		a = self.arr()
		self.assertEqual((a["release"], a["why"], a["roof"]), (60, [], False))
		self.assertAlmostEqual(a["depth"], 0.005)
		self.assertAlmostEqual(a["brake"], 0.5)

	def test_void_causes(self):
		self.assertIn("walk dv", self.arr(block=50)["why"][0])
		self.assertIn("brake", self.arr(dead_stop=True)["why"][0])
		self.assertIn("depth", self.arr(depth=-0.21)["why"][0])
		self.assertIn("floor line", self.arr(has_window=False, off=0.2)["why"][0])
		records, _ = probe_run()
		self.assertEqual(tas_zone_spots.arrival(records[:60], {"tilt": 0.0, "ys": None, "pos": None}, False)["why"], ["no key release"])

	def test_roof(self):
		kicked = self.arr(kick=2.0)
		self.assertEqual((kicked["roof"], kicked["why"]), (True, []))
		away = self.arr(off=0.2)                                  # a window, and the floor line 0.2 m from the rest place
		self.assertEqual((away["roof"], away["why"]), (True, []))

	def test_slope_and_unknown_floor(self):
		records, _ = probe_run(depth=-0.3)
		self.assertEqual(tas_zone_spots.arrival(records, {"tilt": 0.1, "ys": (1.0, 1.2, 1.4), "pos": None}, False)["why"], [])
		self.assertEqual(tas_zone_spots.arrival(records, {"tilt": 0.0, "ys": None, "pos": None}, False)["why"], [])

class Judge(unittest.TestCase):
	def test_results(self):
		j = tas_zone_spots.judge
		ok, roof, bad = dict(why=[], roof=False), dict(why=[], roof=True), dict(why=["walk dv 1.449"], roof=False)
		dog = [dict(cls="character", name="dog", dist=1.2)]
		far = [dict(cls="character", name="dog", dist=2.5), dict(cls="anomaly", name="a", dist=0.5)]
		self.assertEqual(j("LIFT", True, ok, dog)[0], "LIFT")
		self.assertEqual(j("LIFT", True, bad, [])[0], "VOID")
		self.assertEqual(j("WINDOW", True, roof, dog)[0], "ROOF")
		self.assertEqual(j("STALL", False, ok, dog)[0], "VOID")
		self.assertEqual(j("STALL", False, ok, far)[0], "STALL")
		self.assertEqual(j("WINDOW", True, ok, [])[0], "WINDOW")

	def test_near_dist(self):
		j, ok = tas_zone_spots.judge, dict(why=[], roof=False)
		shell = [dict(cls="shell", name="crate", dist=1.5)]
		self.assertEqual(j("STALL", False, ok, shell), ("VOID", ["object near: crate 1.50"]))
		self.assertEqual(j("STALL", False, ok, shell, near_dist=1.0), ("STALL", []))

	def test_late_lift_with_an_object_near(self):
		late = tas_zone_spots.late_lift
		shell = [dict(cls="shell", name="trader_physic_object0007", dist=0.85)]
		self.assertEqual(late(row("x", "P5", "LIFT", 18, 1, 93, objects=shell), 13),
			("VOID", ["late LIFT, object near: trader_physic_object0007 0.85"]))
		self.assertEqual(late(row("x", "P5", "LIFT", 13, 1, 93, objects=shell), 13), ("LIFT", []))      # on time: never V7
		self.assertEqual(late(row("x", "P5", "LIFT", 18, 1, 93), 13), ("LIFT", []))                    # round 1: no objects data
		far = [dict(cls="shell", name="s", dist=2.5), dict(cls="script_zone", name="z", dist=0.5)]
		self.assertEqual(late(row("x", "P5", "LIFT", 18, 1, 93, objects=far), 13), ("LIFT", []))

class Parse2(unittest.TestCase):
	def test_floor_heights_and_objects(self):
		floor = tas_zone_spots.parse_floor("[tas_editor] floor pos=1.000,2.000,3.000 tri=7 y=3F800000 3F800000 3FC00000 exact=0 "
			"tilt=1.000e-01 mtl=materials\\earth flags=0 edge=0.5000 other=0.9000")
		self.assertEqual((floor["ys"], floor["tri"], floor["edge"]), ((1.0, 1.0, 1.5), 7, 0.5))
		objects = tas_zone_spots.parse_objects(["[tas_editor] object class=character name=dog_1 section=dog_weak pos=1.000,2.000,3.000 dist=1.25",
			"[tas_editor] objects end count=1 radius=3.0 actor=0.000,0.000,0.000"])
		self.assertEqual(objects, [dict(cls="character", name="dog_1", dist=1.25)])

class Plan2(unittest.TestCase):
	def test_skips_and_seams(self):
		scan = tas_zone_spots.parse_scan(SCAN)
		spots = tas_zone_spots.plan_round2(scan, 0.92)
		self.assertEqual([s["label"] for s in spots if s["cls"] == "P2"], ["p2a_%d" % cm for cm in (0, 2, 4, 6, 8, 10, 14, 20)])
		self.assertTrue(all(set((s["seam"]["tri"], s["seam"]["tri2"])) == set((10, 11)) for s in spots if s["cls"] == "P2"))
		self.assertEqual(sorted(s["tri"] for s in spots if s["cls"] == "P1"), [10, 11])
		self.assertFalse([s for s in spots if s["cls"] in ("P3", "P4")])
		only = tas_zone_spots.plan_round2(scan, 0.92, skip_tris=(10,))
		self.assertEqual([s["tri"] for s in only], [11])            # no seam: one of its triangles is left out
		self.assertFalse(tas_zone_spots.plan_round2(scan, 0.92, skip_y=(1.0,)))
		more = tas_zone_spots.plan_round2(scan, 0.92, limits={"p3": 1, "p4": 1, "seams": 0})
		self.assertEqual(sorted(s["cls"] for s in more), ["P1", "P1", "P3", "P4"])

	def test_merge_scans(self):
		scan = tas_zone_spots.parse_scan(SCAN)
		merged = tas_zone_spots.merge_scans([scan, scan])
		self.assertEqual((len(merged["exact"]), len(merged["near"]), len(merged["slope"]), len(merged["seams"])), (2, 1, 1, 1))

	def test_seam_distance(self):
		self.assertAlmostEqual(tas_zone_spots.seam_distance((0, 0, 0), (4, 0, 0), 2.0, 0.3), 0.3)
		self.assertAlmostEqual(tas_zone_spots.seam_distance((0, 0, 0), (4, 0, 0), 5.0, 0.0), 1.0)

def row(label, cls, result, W, exact, tri, mtl="a", level="l01_escape", edge=0.8, other=0.8, s=None, objects=None):
	r = dict(label=label, cls=cls, result=result, W=W, exact=exact, tilt=0.0 if exact else 3e-4, mtl=mtl, edge=edge, other=other,
		tri=tri, level_name=level, s=s, round=2)
	if objects is not None:
		r["objects"] = objects
	return r

def rows(extra=(), drop=()):
	out = [row("c0", "C0", "LIFT", 13, 1, 1)]
	out += [row("p1_%d" % i, "P1", "LIFT", 13, 1, 10 + i, mtl="abc"[i % 3], level="l05_bar" if i >= 7 else "l01_escape") for i in range(9)]
	out += [row("p3_%d" % i, "P3", "STALL", None, 0, 20 + i) for i in range(3)]
	for i, s in enumerate((0.0, 0.02, 0.04, 0.06, 0.08, 0.10, 0.14, 0.20)):
		out.append(row("p2a_%d" % i, "P2", "LIFT" if s > 0.05 else "STALL", 13 if s > 0.05 else None, 1, 30, edge=s, other=math.hypot(0.35, s), s=s))
	return [r for r in out if r["label"] not in drop] + list(extra)

class Gate2(unittest.TestCase):
	def test_go(self):
		g = tas_zone_spots.gate2(rows())
		self.assertEqual((g["verdict"], g["W0"], g["clean"], g["materials"], g["seam_rows"]), ("GO", 13, 10, 3, 8))
		self.assertAlmostEqual(g["d_bad"], 0.04)
		self.assertAlmostEqual(g["b"], 0.06)

	def test_roof_and_void_rows_do_not_stop(self):
		extra = [row("r", "P1", "ROOF", 14, 1, 90), row("v", "P1", "VOID", None, 1, 91), row("v0", "P3", "VOID", 13, 0, 92)]
		self.assertEqual(tas_zone_spots.gate2(rows(extra))["verdict"], "GO")

	def test_refuted(self):
		self.assertEqual(tas_zone_spots.gate2(rows([row("x", "P1", "STALL", None, 1, 93)]))["verdict"], "STOP_REFUTED")
		self.assertEqual(tas_zone_spots.gate2(rows([row("x", "P1", "LIFT", 20, 1, 93)]))["verdict"], "STOP_REFUTED")      # a late window
		self.assertEqual(tas_zone_spots.gate2(rows([row("x", "P3", "WINDOW", 13, 0, 94)]))["verdict"], "STOP_REFUTED")
		far = [row("p2a_w", "P2", "STALL", None, 1, 30, edge=0.6, other=math.hypot(0.35, 0.6), s=0.6)]
		self.assertEqual(tas_zone_spots.gate2(rows(far))["verdict"], "STOP_REFUTED")

	def test_late_lift_with_an_object_near_is_void(self):
		shell = [dict(cls="shell", name="trader_physic_object0007", dist=0.85)]
		g = tas_zone_spots.gate2(rows([row("x", "P5", "LIFT", 18, 1, 93, objects=shell)]))           # W = W0+5, shell 0.85 m
		self.assertEqual((g["verdict"], g["G2"], g["clean"]), ("GO", True, 10))
		g = tas_zone_spots.gate2(rows([row("x", "P5", "LIFT", 18, 1, 93, objects=[])]))              # no object near: still fails G2
		self.assertEqual((g["verdict"], g["G2"]), ("STOP_REFUTED", False))
		g = tas_zone_spots.gate2(rows([row("x", "P5", "LIFT", 13, 1, 93, objects=shell)]))           # on time: stays a LIFT
		self.assertEqual((g["verdict"], g["clean"]), ("GO", 11))

	def test_short_counts_ask_for_more(self):
		g = tas_zone_spots.gate2(rows(drop=("p1_0", "p1_1", "p1_2")))
		self.assertEqual((g["verdict"], g["clean"]), ("MORE", 7))
		one = rows(drop=("p1_7", "p1_8"))
		self.assertEqual(tas_zone_spots.gate2(one)["verdict"], "MORE")                    # 8 triangles, all on one level
		self.assertEqual(tas_zone_spots.gate2(one, one_level=True)["verdict"], "GO")
		blocked = [dict(r, other=0.2) if r["cls"] == "P2" else r for r in rows()]          # something nearer than the seam
		g = tas_zone_spots.gate2(blocked)
		self.assertEqual((g["verdict"], g["seam_rows"]), ("MORE", 0))
		no_far = rows(drop=("p2a_4", "p2a_5", "p2a_6", "p2a_7"))                          # one good seam row beyond d_bad
		self.assertEqual(tas_zone_spots.gate2(no_far)["verdict"], "MORE")

	def test_control_failure(self):
		bad = [dict(r, result="STALL", W=None) if r["cls"] == "C0" else r for r in rows()]
		self.assertEqual(tas_zone_spots.gate2(bad)["verdict"], "STOP_ENV")

	def test_material_case(self):
		extra = [row("z%d" % i, "P5", "STALL", None, 1, 95 + i, mtl="z") for i in range(2)]
		self.assertEqual(tas_zone_spots.gate2(rows(extra))["verdict"], "GO_MATERIAL")
		self.assertEqual(tas_zone_spots.gate2(rows(extra[:1]))["verdict"], "STOP_REFUTED")


if __name__ == "__main__":
	unittest.main()
