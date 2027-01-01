import io
import math
import os
import struct
import tempfile
import unittest
from contextlib import redirect_stdout

from tools import tas_lift_fit


DT = 0.01
A = 0.1962
FORWARD = 1
BACK = 2
CROUCH = 16
JUMP = 128

GROUND = -0.0052
V0 = 4.2
# Released air steps before the first hold: the speed is negative from the 22nd on.
FALL = 25
PAIRS = 6
HOLD = 5
RELEASE = 5
LAST_HOLD = 3
# Records after the crouch drop, whose values break the law on purpose.
AFTER = 8

HEADER = [
	"# tas_trace v1",
	"# lockstep 1",
	"# start_tick 0 start_steps 0",
	"# start_time 0",
]


def hex_bits(value):
	"""Encode a float as the 8 hex digits of its IEEE-754 single, as the engine writes them."""
	return "%08X" % struct.unpack("<I", struct.pack("<f", value))[0]


def air_keys():
	"""The wishful keys of the airborne records, crouch held throughout.

	A back hold while the actor still rises (records 5 to 7) is no lift; after the apex come PAIRS hold and
	release runs and a last hold of LAST_HOLD records.
	"""
	keys = [CROUCH] * FALL
	for i in (5, 6, 7):
		keys[i] |= BACK
	for _ in range(PAIRS):
		keys += [CROUCH | BACK] * HOLD + [CROUCH] * RELEASE
	keys += [CROUCH | BACK] * LAST_HOLD
	return keys


def simulate(delay=0, lag=2, ground=4):
	"""Records of a crouch jump with an explicit lift, built by the two-mode law.

	Record 0 does not crouch, records 1 to ground-1 rest on the ground, record ground carries the jump key,
	then the airborne records follow the law: the step of record i uses the keys of record i - delay. The
	record after the last hold is the crouch drop (built by the law too); the AFTER records behind it stand
	still. pos.y is the body's height lag records earlier. Returns (records, index of the first air record,
	index of the crouch drop).
	"""
	body = []
	vys = []
	wishful = []
	mstate = []
	for i in range(ground):
		body.append(GROUND)
		vys.append(0.0)
		wishful.append(CROUCH | FORWARD if i else FORWARD)
		mstate.append(CROUCH if i else 0)
	body.append(GROUND)
	vys.append(0.0)
	wishful.append(CROUCH | JUMP)
	mstate.append(CROUCH)
	first_air = len(body)
	y = GROUND + V0 * DT
	vy = V0
	keys = air_keys()
	for k, mask in enumerate(keys):
		body.append(y)
		vys.append(vy)
		wishful.append(mask)
		mstate.append(CROUCH)
		used = keys[k - delay] if k - delay >= 0 else CROUCH
		if used & BACK and vy < 0:
			y = y - vy * DT
		else:
			vy = vy - A
			y = y + vy * DT
	drop = len(body)
	for _ in range(AFTER):
		body.append(y)
		vys.append(vy if len(body) == drop + 1 else 0.0)
		wishful.append(0)
		mstate.append(0)
	records = []
	for i in range(len(body)):
		airborne = 1 if first_air <= i < drop + 1 else 0
		records.append({
			"tick": i, "steps": i, "time": i * 10,
			"pos.x": 1.0, "pos.y": body[max(0, i - lag)], "pos.z": 2.0,
			"vel.x": 0.0, "vel.y": vys[i], "vel.z": 0.5 if i > drop else 0.0,
			"yaw": 0.25, "pitch": 0.0,
			"mstate": mstate[i], "mstate_wishful": wishful[i], "airborne": airborne,
		})
	return records, first_air, drop


def legacy(records, frames):
	"""The records as a trace without lockstep writes them: every tick 0, frames records per step."""
	result = []
	for r in records:
		for _ in range(frames):
			copy = dict(r)
			copy["tick"] = 0
			result.append(copy)
	return result


def trace_line(r):
	fields = [str(r["tick"]), str(r["steps"]), str(r["time"])]
	fields += [hex_bits(r[name]) for name in ("pos.x", "pos.y", "pos.z", "vel.x", "vel.y", "vel.z", "yaw", "pitch")]
	fields += [str(r["mstate"]), str(r["mstate_wishful"]), str(r["airborne"])]
	return " ".join(fields)


class LiftFitTest(unittest.TestCase):
	def setUp(self):
		self.dir = tempfile.TemporaryDirectory()
		self.records, self.first_air, self.drop = simulate()
		self.first_lift = self.first_air + FALL

	def tearDown(self):
		self.dir.cleanup()

	def write_trace(self, records, name="trace.txt"):
		path = os.path.join(self.dir.name, name)
		lines = HEADER + [trace_line(r) for r in records] + ["# end records=%d" % len(records)]
		with open(path, "w", encoding="ascii", newline="\n") as f:
			f.write("\n".join(lines) + "\n")
		return path

	def test_lift_ticks_are_the_holds_after_the_apex(self):
		ticks = tas_lift_fit.lift_ticks(self.records)
		self.assertEqual(len(ticks), PAIRS * HOLD + LAST_HOLD)
		self.assertEqual(ticks[0], self.first_lift)
		self.assertEqual(ticks[HOLD], self.first_lift + HOLD + RELEASE)
		self.assertEqual(ticks[-1], self.drop - 1)
		# The hold while the actor rises is no lift.
		self.assertNotIn(self.first_air + 5, ticks)

	def test_lift_ticks_of_another_key(self):
		self.assertEqual(tas_lift_fit.lift_ticks(self.records, key=4), [])

	def test_law_residuals_vanish_on_a_law_trace(self):
		dv, dy = tas_lift_fit.law_residuals(self.records)
		self.assertLess(dv, 1e-9)
		self.assertLess(dy, 1e-9)

	def test_law_residuals_see_the_wrong_lag(self):
		dv, dy = tas_lift_fit.law_residuals(self.records, lag=0)
		self.assertLess(dv, 1e-9)
		self.assertGreater(dy, 1e-3)

	def test_law_residuals_see_a_contact(self):
		records = [dict(r) for r in self.records]
		at = self.first_lift + HOLD + 2
		records[at]["vel.y"] = records[at]["vel.y"] + 0.05
		dv, dy = tas_lift_fit.law_residuals(records)
		self.assertGreater(dv, 0.04)
		steps = tas_lift_fit.step_residuals(records)
		self.assertEqual(steps[0][0], self.first_lift)
		self.assertEqual(steps[-1][0], self.drop - 2)
		self.assertEqual(next(i for i, dv, dy in steps if dv > 1e-3), at - 1)

	def test_law_residuals_without_a_lift(self):
		self.assertEqual(tas_lift_fit.law_residuals(self.records, key=4), (None, None))

	def test_key_delay(self):
		self.assertEqual(tas_lift_fit.key_delay(self.records), 1)
		delayed, _, _ = simulate(delay=1)
		self.assertEqual(tas_lift_fit.key_delay(delayed), 2)

	def test_position_lag(self):
		self.assertEqual(tas_lift_fit.position_lag(self.records), 2)
		for lag in (0, 1, 3):
			records, _, _ = simulate(lag=lag)
			self.assertEqual(tas_lift_fit.position_lag(records), lag)

	def test_crouch_drop_index(self):
		self.assertEqual(tas_lift_fit.crouch_drop_index(self.records), self.drop)
		self.assertEqual(tas_lift_fit.crouch_drop_index(self.records, start=self.drop), self.drop)
		self.assertIsNone(tas_lift_fit.crouch_drop_index(self.records, start=self.drop + 1))
		self.assertIsNone(tas_lift_fit.crouch_drop_index(self.records[:self.drop]))

	def test_exit_signature_lockstep(self):
		signature = tas_lift_fit.exit_signature(self.records)
		self.assertEqual(signature["frames_per_step"], 1.0)
		samples = signature["samples"]
		self.assertEqual(len(samples), 6)
		vy = self.records[self.drop]["vel.y"]
		self.assertEqual(samples[0], (vy, 0.0, 0, 1))
		self.assertEqual(samples[1], (0.0, 0.5, 0, 0))
		before = tas_lift_fit.exit_signature(self.records, index=self.drop - 1)
		self.assertEqual(before["samples"][0], (self.records[self.drop - 1]["vel.y"], 0.0, 1, 1))

	def test_exit_signature_legacy(self):
		signature = tas_lift_fit.exit_signature(legacy(self.records, 2))
		self.assertEqual(signature["frames_per_step"], 2.0)
		self.assertEqual(signature["samples"], tas_lift_fit.exit_signature(self.records)["samples"])

	def test_exit_signature_without_a_drop(self):
		self.assertIsNone(tas_lift_fit.exit_signature(self.records[:self.drop]))

	def test_summary(self):
		top = -(V0 - (FALL + PAIRS * RELEASE) * A)
		text = tas_lift_fit.summary(self.records)
		self.assertTrue(text.startswith("lift ticks=%d releases=%d max_dv=" % (PAIRS * HOLD + LAST_HOLD, PAIRS * RELEASE)), text)
		value = float(text.split("top_speed=")[1])
		self.assertAlmostEqual(value, top, places=4)

	def test_load_and_command_line(self):
		path = self.write_trace(self.records)
		loaded = tas_lift_fit.load(path)
		self.assertEqual(len(loaded), len(self.records))
		self.assertEqual(tas_lift_fit.lift_ticks(loaded), tas_lift_fit.lift_ticks(self.records))
		self.assertEqual(tas_lift_fit.position_lag(loaded), 2)
		out = io.StringIO()
		with redirect_stdout(out):
			code = tas_lift_fit.main([path])
		self.assertEqual(code, 0)
		self.assertTrue(out.getvalue().startswith("lift ticks=%d " % (PAIRS * HOLD + LAST_HOLD)), out.getvalue())

	def test_command_line_missing_file(self):
		self.assertEqual(tas_lift_fit.main([os.path.join(self.dir.name, "missing.txt")]), 2)
		self.assertEqual(tas_lift_fit.main([]), 2)


if __name__ == "__main__":
	unittest.main()
