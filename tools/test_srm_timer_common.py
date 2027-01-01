"""The parser and the checks of the srm_timer scenarios on made-up logs (plan 2026-11-19-srm-timer-sync, 5.4).

Sim writes the log lines a run would leave, by the accounting of plan 3.1 and 3.2: a lockstep
frame credits the tick of the frame before it to IGT and Map, RTA is the raw wall time in every
mode (a load credits RTA only), play frames credit their wall time. A defect replaces one rule by
the old behaviour: "wall" (a lockstep stretch of IGT timed by the wall clock), "rta_tick" (RTA
counts the ticks in lockstep), "load" (a load with the gate open goes into IGT), "speedometer" (three updates
per tick).
"""
import importlib.util
import os
import unittest

from tools.tas_scenarios import srm_timer_common as c

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LEVEL, OTHER_LEVEL = "l01_escape", "l05_bar"
TIMER_LTX = "[timer]\nx = 1\n\n[splits_table]\n; the reference times\nCordon = 1:36.200\nGarbage = 1:02.600\n\n[other]\nA = 2\n"


class Sim:
	def __init__(self, old=False, defect=None, hud=True, ref1="1:36.200"):
		self.lines, self.old, self.defect, self.hud, self.ref1 = [], old, defect, hud, ref1
		self.frame, self.tick, self.level = 100, 0, "-"
		self.running, self.armed, self.lockstep, self.adv = 0, 1, 0, 0
		self.reset_clocks()
		self.reset_speedometer()

	def reset_clocks(self):
		self.igt_tick = self.rta_tick = self.igt_wall = self.rta_wall = 0
		self.old_igt = self.old_rta = self.sim = self.splits = self.last_split = 0

	def reset_speedometer(self):
		self.spd_us = self.spd_calls = self.spd_old_us = self.spd_old_calls = self.since_load = 0

	def igt(self):
		return self.igt_wall + 1000 * self.igt_tick

	def rta(self):
		return self.rta_wall + 1000 * self.rta_tick

	def speedometer(self, us):
		self.since_load += 1
		calls = 3 if self.defect == "speedometer" else 1
		extra = 2 if self.since_load <= 28 else 0
		self.spd_calls += calls
		self.spd_us += us * calls
		self.spd_old_calls += calls + extra
		self.spd_old_us += us * (calls + extra)

	def dump(self, tag):
		fields = [("tag", tag), ("frame", self.frame), ("tick", self.tick), ("lockstep", self.lockstep), ("adv", self.adv),
			("level", self.level), ("running", self.running), ("armed", self.armed), ("gate", 1), ("igt_open", 1),
			("rta_us", self.rta()), ("igt_us", self.igt()), ("map_us", self.igt() - self.last_split),
			("rta_tick_ms", self.rta_tick), ("igt_tick_ms", self.igt_tick), ("rta_wall_us", self.rta_wall),
			("igt_wall_us", self.igt_wall), ("sim_us", self.sim), ("splits", self.splits), ("spd_us", self.spd_us),
			("spd_dist_um", 5 * self.spd_us), ("spd_calls", self.spd_calls)]
		if self.hud:
			igt_hud = c.hud_text(self.igt() // 1000)
			if self.defect == "hud" and tag == "s802" and self.igt() == 8030000:
				igt_hud = "0:08.029"			# the float rounding of the unfixed panel
			fields += [("igt_hud", igt_hud), ("map_hud", c.hud_text((self.igt() - self.last_split) // 1000)),
				("rta_hud", c.hud_text(self.rta() // 1000))]
			if self.ref1:
				fields.append(("ref1_hud", "1:36.199" if self.defect == "ref" else self.ref1))
		if self.old:
			fields += [("old_rta_us", self.old_rta), ("old_igt_us", self.old_igt), ("spd_old_us", self.spd_old_us),
				("spd_old_dist_um", 5 * self.spd_old_us), ("spd_old_calls", self.spd_old_calls)]
		self.lines.append("[srm_timer] dump " + " ".join("%s=%s" % pair for pair in fields))

	def tick_frame(self, wall=10100, gate=True):
		"""A lockstep frame that advances a tick and credits the tick of the frame before it."""
		self.frame += 1
		self.tick += 1
		self.lockstep, self.adv = 1, 1
		if self.defect == "rta_tick":
			self.rta_tick += 10
		else:
			self.rta_wall += wall
		if self.defect == "wall":
			self.igt_wall += wall if gate else 0
		else:
			self.igt_tick += 10 if gate else 0
		self.old_rta += wall
		self.old_igt += wall if gate else 0
		self.sim += 10000
		self.speedometer(10000)

	def end_tick_frame(self, wall=16000):
		"""The first play frame after lockstep: it credits the last tick."""
		self.frame += 1
		self.tick += 1
		self.lockstep, self.adv = 0, 0
		if self.defect == "rta_tick":
			self.rta_tick += 10
		else:
			self.rta_wall += wall
		self.igt_tick += 10
		self.old_rta += wall
		self.old_igt += wall
		self.sim += 10000
		self.speedometer(10000)

	def play_frame(self, wall=16667, gate=True):
		self.frame += 1
		self.tick += 1
		self.lockstep, self.adv = 0, 0
		self.rta_wall += wall
		self.old_rta += wall
		if gate:
			self.igt_wall += wall
			self.old_igt += wall
		self.sim += wall
		self.speedometer(wall)

	def pause_frame(self, wall=16667):
		"""A lockstep frame without a tick: RTA gets the wall time, IGT nothing."""
		self.frame += 1
		self.lockstep, self.adv = 1, 0
		self.rta_wall += wall
		self.old_rta += wall
		self.old_igt += wall

	def load(self, wall, gate, why=None, lockstep=1):
		self.frame += 1
		if why:
			self.lines.append("[srm_timer] begin frame=%d tick=1 igt_paused=0 why=%s" % (self.frame, why))
			self.reset_clocks()
			self.running, self.armed = 1, 0
		self.tick, self.lockstep, self.adv = 1, lockstep, lockstep
		self.rta_wall += wall
		self.old_rta += wall
		if gate and self.running:
			self.old_igt += wall
			if self.defect == "load":
				self.igt_wall += wall
		self.reset_speedometer()
		self.lines.append("[srm_timer] load_gap frame=%d tick=1 lockstep=%d running=%d gate=%d wall_us=%d"
			% (self.frame, lockstep, self.running, 1 if gate else 0, wall))

	def split(self):
		self.splits += 1
		self.last_split = self.igt()
		self.lines.append("[srm_timer] split frame=%d tick=%d n=%d igt_us=%d" % (self.frame, self.tick, self.splits, self.igt()))

	def script(self, wall=10100):
		"""The default script after a load (on tick 1): s0 on tick 2, then 100, 400, 100 and 202 ticks."""
		self.tick_frame(wall)
		self.lines.append("[tas_replayer] autostart (early) at tick %d step 1" % self.tick)
		self.dump("s0")
		for count, tag in ((100, "s100"), (400, "s500"), (100, "s600"), (202, "s802")):
			for _ in range(count):
				self.tick_frame(wall)
			if tag == "s500":
				self.split()
			self.dump(tag)
		self.lines.append("[tas_replayer] script finished")
		self.end_tick_frame()
		self.play_frame()


def lockstep_log(old=False, defect=None, other=False, other_level=OTHER_LEVEL, pause=True, hud=True, ref1="1:36.200"):
	s = Sim(old, defect, hud, ref1)
	s.dump("menu")
	s.load(5000000, True, "level_ready")
	s.level = LEVEL
	s.script()
	s.dump("after1")
	for _ in range(30):
		s.play_frame()
	s.dump("legacy1")
	s.play_frame()
	s.load(1500000, False)
	s.script()
	s.dump("after2")
	s.play_frame()
	s.load(1400000, False)
	s.script(wall=3000)
	s.dump("after3")
	if other:
		s.play_frame()
		s.load(6000000, True)
		s.level = other_level
		s.script()
		s.dump("after4")
		s.play_frame()
		s.load(5500000, True)
		s.level = LEVEL
		s.script()
		s.dump("after5")
	if pause:
		for _ in range(5):
			s.tick_frame()
		s.dump("p0")
		for _ in range(30):
			s.pause_frame()
		s.dump("p1")
		for _ in range(30):
			s.pause_frame()
		s.dump("p2")
		s.play_frame()
	s.lines.append("[tas_test] disconnect")
	s.reset_clocks()
	s.running, s.armed, s.level, s.lockstep, s.adv = 0, 1, "-", 0, 0
	s.dump("menu2")
	s.load(4000000, True, "level_ready")
	s.level = LEVEL
	s.tick_frame()
	s.end_tick_frame()
	for _ in range(10):
		s.play_frame()
	s.dump("unlock")
	s.lines.append("[tas_test] done")
	return "\r\n".join(s.lines) + "\r\n"


def human_log(old=False, defect=None, h6=False, ref1="1:36.200"):
	s = Sim(old, defect, True, ref1)
	s.load(5000000, False, "load_screen", lockstep=0)
	s.level = LEVEL
	for _ in range(50):
		s.play_frame()
	s.dump("h0")
	for _ in range(300):
		s.play_frame()
	s.dump("h1")
	s.play_frame()
	s.load(1200000, defect == "load", lockstep=0)
	for _ in range(300):
		s.play_frame()
	s.dump("h2")
	if h6:
		for _ in range(60):
			s.play_frame()
		s.dump("h6a")
		for _ in range(60):
			s.play_frame()
		s.dump("h6b")
	return "\n".join(s.lines) + "\n"


def failed(checks):
	return [text for ok, text in checks if not ok]


class ParseTest(unittest.TestCase):
	def test_dump_fields_are_integers_except_tag_and_level(self):
		event = c.parse_line("[srm_timer] dump tag=s0 frame=12 tick=2 lockstep=1 adv=1 level=l01_escape igt_us=10000")
		self.assertEqual(event["kind"], "dump")
		self.assertEqual(event["tag"], "s0")
		self.assertEqual(event["level"], "l01_escape")
		self.assertEqual(event["frame"], 12)
		self.assertEqual(event["igt_us"], 10000)

	def test_begin_why_is_text_and_unreadable_values_are_none(self):
		event = c.parse_line("[srm_timer] begin frame=7 tick=x igt_paused=0 why=level_ready")
		self.assertEqual(event["why"], "level_ready")
		self.assertIsNone(event["tick"])
		with self.assertRaises(c.Missing):
			c.field(event, "tick")

	def test_autostart_and_foreign_lines(self):
		event = c.parse_line("[tas_replayer] autostart (early) at tick 2 step 1")
		self.assertEqual((event["kind"], event["early"], event["tick"], event["step"]), ("autostart", True, 2, 1))
		event = c.parse_line("[tas_replayer] autostart at tick 40 step 39")
		self.assertFalse(event["early"])
		self.assertIsNone(c.parse_line("[tas_test] done"))
		self.assertIsNone(c.parse_line("[srm_timer] something else"))

	def test_order_is_kept(self):
		events = c.parse_log(lockstep_log())
		self.assertEqual([e["index"] for e in events], list(range(len(events))))
		self.assertEqual(events[0]["tag"], "menu")
		self.assertEqual(events[1]["kind"], "begin")
		self.assertEqual(events[2]["kind"], "load_gap")


REF1 = ("1:36.200", None)


class LockstepChecksTest(unittest.TestCase):
	def run_checks(self, text, other=False, pause=True, ref1=REF1):
		return c.lockstep_checks(c.parse_log(text), other, pause, ref1)

	def test_good_log_passes_with_every_prediction_ok(self):
		checks, notes = self.run_checks(lockstep_log())
		self.assertEqual(failed(checks), [])
		self.assertEqual([n for n in notes if "DIFFERS" in n or "not measured" in n], [])
		names = [text.split(":")[0] for ok, text in checks]
		for rule in ("L1 load1", "L1 last load", "L2 load2", "L2 load3", "L3 dump menu", "L3 load1", "L4 load1", "L4 load2",
				"L4 load3", "L5 load3", "L6 after1->legacy1", "L7 load2", "L8 last load", "L8 dump unlock", "L9 pause in lockstep",
				"L10 load1", "S1 load2"):
			self.assertTrue(any(name.startswith(rule) for name in names), rule)
		self.assertTrue(any(n.startswith("W load1: ") and "wall_us=5000000" in n for n in notes))
		self.assertTrue(any(n.startswith("W last: ") for n in notes))
		self.assertIn("other-level checks not run: no save on another level", notes)
		self.assertEqual(notes.count(c.ABSENT_NOTE), 1)
		self.assertFalse(any("old" in text for ok, text in checks))
		self.assertFalse(any(n.startswith("L7") for n in notes))

	def test_good_log_with_the_old_fields(self):
		checks, notes = self.run_checks(lockstep_log(old=True))
		self.assertEqual(failed(checks), [])
		self.assertNotIn(c.ABSENT_NOTE, notes)
		self.assertTrue(any(n.startswith("L7 load2 (paced) s0->s600 (600 ticks): old_igt_us +6060000, igt_us +6000000") for n in notes))
		self.assertTrue(any(n.startswith("L7 load3 (unpaced)") for n in notes))
		self.assertTrue(any(n.startswith("S1 load1 s100:") and "excess 56, predicted 56: prediction ok" in n for n in notes))

	def test_good_log_with_the_other_level(self):
		checks, notes = self.run_checks(lockstep_log(other=True), other=True)
		self.assertEqual(failed(checks), [])
		self.assertTrue(any(text.startswith("L4 load4 (full load)") for ok, text in checks))
		self.assertTrue(any(text.startswith("L4 load5 (full load)") for ok, text in checks))

	def test_other_save_on_the_same_level_is_not_run(self):
		checks, notes = self.run_checks(lockstep_log(other=True, other_level=LEVEL), other=True)
		self.assertTrue(any(n.startswith("other-level checks not run: tas_test_other is on the same level") for n in notes))
		self.assertFalse(any(text.startswith("L4 load4") for ok, text in checks))

	def test_without_the_pause_block(self):
		checks, notes = self.run_checks(lockstep_log(pause=False), pause=False)
		self.assertEqual(failed(checks), [])
		self.assertIn("L9 not run (SRM_TIMER_NO_PAUSE_CHECK=1)", notes)

	def test_wall_timed_lockstep_stretch_fails(self):
		bad = failed(self.run_checks(lockstep_log(defect="wall"))[0])
		self.assertTrue(any(text.startswith("L2 load2") for text in bad), bad)
		self.assertTrue(any(text.startswith("L2 load3") for text in bad), bad)

	def test_rta_counting_ticks_fails(self):
		bad = failed(self.run_checks(lockstep_log(defect="rta_tick"))[0])
		self.assertTrue(any(text.startswith("L2 load2") for text in bad), bad)
		self.assertTrue(any(text.startswith("L2 load3") for text in bad), bad)
		self.assertTrue(any(text.startswith("L3 load1 s0") for text in bad), bad)

	def test_load_inside_igt_fails(self):
		bad = failed(self.run_checks(lockstep_log(defect="load"))[0])
		self.assertTrue(any(text.startswith("L3 load1 s0") for text in bad), bad)
		self.assertTrue(any(text.startswith("L4 load1") for text in bad), bad)

	def test_load_inside_igt_fails_l8_with_the_old_fields(self):
		bad = failed(self.run_checks(lockstep_log(old=True, defect="load"))[0])
		self.assertTrue(any(text.startswith("L8 dump unlock") for text in bad), bad)

	def test_speedometer_three_times_per_tick_fails(self):
		bad = failed(self.run_checks(lockstep_log(defect="speedometer"))[0])
		self.assertTrue(bad)
		self.assertTrue(all(text.startswith("S1 ") for text in bad), bad)

	def test_speedometer_time_rule(self):
		checks = self.run_checks(lockstep_log())[0]
		self.assertTrue(any(ok and text.startswith("S1 load1: spd_us == 10000*(tick-1) at every script dump") for ok, text in checks))
		log = lockstep_log()
		at = log.index("tag=s500 ")
		line_end = log.index("\n", at)
		line = log[at:line_end]
		value = int(line.split(" spd_us=")[1].split()[0])
		log = log[:at] + line.replace(" spd_us=%d " % value, " spd_us=%d " % (value + 20)) + log[line_end:]
		bad = failed(self.run_checks(log)[0])
		self.assertEqual(len(bad), 1, bad)
		self.assertTrue(bad[0].startswith("S1 load1: spd_us == 10000*(tick-1) at every script dump: s500 spd_us=5010020"), bad)

	def test_hud_and_the_extra_dump(self):
		checks, notes = self.run_checks(lockstep_log())
		l10 = [text for ok, text in checks if text.startswith("L10 load1: what the HUD shows")]
		self.assertEqual(len(l10), 1)
		self.assertIn("s802 0:08.030/0:03.020", l10[0])
		self.assertIn("s500 0:05.010/0:00.000", l10[0])
		self.assertTrue(any(n.startswith("L10 load2 s600: igt_hud=") for n in notes), notes)
		self.assertTrue(any(text.startswith("L7 load2 (paced): igt_us grows exactly 6000000") for ok, text in checks))
		self.assertTrue(any(n.startswith("L2 load1 tick differences") and "measured 100, 400, 100, 202" in n
			and "prediction ok" in n for n in notes))
		self.assertTrue(any(n.startswith("S1 load1 s802: tick=804 spd_calls=803") for n in notes))

	def test_hud_off_by_a_millisecond_fails(self):
		bad = failed(self.run_checks(lockstep_log(defect="hud"))[0])
		self.assertEqual(len(bad), 1, bad)
		self.assertIn("s802 igt_hud=0:08.029, igt_tick_ms gives 0:08.030", bad[0])

	def test_igt_off_by_a_microsecond_fails_l7(self):
		log = lockstep_log()
		at = log.index("tag=s600 ", log.index("tag=s600 ") + 1)		# the s600 of load2
		line_end = log.index("\n", at)
		line = log[at:line_end]
		value = int(line.split(" igt_us=")[1].split()[0])
		log = log[:at] + line.replace(" igt_us=%d " % value, " igt_us=%d " % (value - 1)) + log[line_end:]
		bad = failed(self.run_checks(log)[0])
		self.assertTrue(any(t.startswith("L7 load2 (paced): igt_us grows exactly 6000000") and "+5999999" in t for t in bad), bad)

	def test_a_log_without_the_hud_fields_fails_l10(self):
		bad = failed(self.run_checks(lockstep_log(hud=False))[0])
		self.assertEqual(len(bad), 2, bad)
		self.assertTrue(any(t.startswith("L10 load1: what the HUD shows") and "has no igt_hud" in t for t in bad), bad)
		self.assertTrue(any(t.startswith("L10 load1: the first reference row") and "has no ref1_hud" in t for t in bad), bad)

	def test_hud_fields_are_text(self):
		event = c.parse_line("[srm_timer] dump tag=s0 spd_calls=1 igt_hud=0:08.030 map_hud=0:03.020 rta_hud=1:02.500 ref1_hud=- old_igt_us=5")
		self.assertEqual((event["igt_hud"], event["map_hud"], event["rta_hud"], event["ref1_hud"], event["old_igt_us"]),
			("0:08.030", "0:03.020", "1:02.500", "-", 5))
		self.assertEqual(c.hud_text(8030), "0:08.030")
		self.assertEqual(c.hud_text(62500), "1:02.500")
		self.assertEqual(c.hud_text(0), "0:00.000")

	def test_reference_row(self):
		ref1 = c.first_reference(TIMER_LTX)
		self.assertEqual(ref1, REF1)
		checks, notes = self.run_checks(lockstep_log(), ref1=ref1)
		self.assertEqual(failed(checks), [])
		self.assertTrue(any(t.startswith("L10 load1: the first reference row reads as timer.ltx says: timer.ltx gives 1:36.200")
			for ok, t in checks), checks)
		bad = failed(self.run_checks(lockstep_log(defect="ref"), ref1=ref1)[0])
		self.assertEqual(len(bad), 1, bad)
		self.assertIn("s0 ref1_hud=1:36.199", bad[0])
		for log, ref, text in ((lockstep_log(ref1=None), ref1, "has no ref1_hud"), (lockstep_log(ref1="-"), ref1, "s0 ref1_hud=-"),
				(lockstep_log(), (None, "no timer.ltx"), "no reference time: no timer.ltx")):
			bad = failed(self.run_checks(log, ref1=ref)[0])
			self.assertEqual(len(bad), 1, bad)
			self.assertTrue(bad[0].startswith("L10 load1: the first reference row reads as timer.ltx says") and text in bad[0], bad)

	def test_reference_text(self):
		for value, text in (("1:36.200", "1:36.200"), ("1:36.2", "1:36.200"), ("96.2", "1:36.200"), ("96,2", "1:36.200"),
				("1:36.1999", "1:36.199"), ("0:53.8 ; Bar", "0:53.800"), ("1:02:03.5", "62:03.500"), ("45", "0:45.000")):
			self.assertEqual(c.reference_text(value), text, value)
		for value in ("", "abc", "1:x6.2", "1.2.3", "-1:00.0"):
			self.assertIsNone(c.reference_text(value), value)
		self.assertEqual(c.first_reference("[other]\nA = 1\n")[0], None)
		self.assertIn("no [splits_table] section", c.first_reference("[other]\nA = 1\n")[1])
		self.assertIn("no time", c.first_reference("[splits_table]\nA = soon\n")[1])
		self.assertEqual(c.first_reference("[splits_table]\r\n; comment\r\n\r\nA = 59,9\r\nB = 1:00.000\r\n"), ("0:59.900", None))
		self.assertEqual(c.reference_from_files([os.path.join(REPO, "no_such_file.ltx")], None)[0], None)

	def test_a_missing_dump_fails_without_an_exception(self):
		text = "\n".join(line for line in lockstep_log().splitlines() if "tag=s100 " not in line or "tick=102 " not in line)
		bad = failed(self.run_checks(text)[0])
		self.assertTrue(any("no script dump s100" in t for t in bad), bad)

	def test_an_empty_log_fails_every_rule(self):
		checks, notes = self.run_checks("")
		self.assertTrue(checks)
		self.assertTrue(all(not ok for ok, text in checks), [t for ok, t in checks if ok])
		self.assertIn("W: no load_gap line in the log", notes)

	def test_a_missing_field_fails_without_an_exception(self):
		log = lockstep_log()
		at = log.index("tag=s0 ")
		text = log[:at] + log[at:].replace(" igt_tick_ms=", " igt_tick_xx=", 1)
		bad = failed(self.run_checks(text)[0])
		self.assertTrue(any("dump s0 has no readable igt_tick_ms" in t for t in bad), bad)


def human(text, h6=False, ref1=REF1):
	return c.human_checks(c.parse_log(text), h6, ref1)


class HumanChecksTest(unittest.TestCase):
	def test_good_log_passes(self):
		checks, notes = human(human_log())
		self.assertEqual(failed(checks), [])
		names = [text.split(":")[0] for ok, text in checks]
		self.assertEqual(names, ["H1 every dump", "H3 both load_gap lines gate=0", "H4 h1->h2", "S2 h0, h1",
			"H5 the first reference row reads as timer.ltx says at h1"])
		self.assertIn(c.ABSENT_NOTE, notes)
		self.assertTrue(any(n.startswith("W same-level load: ") for n in notes))

	def test_good_log_with_the_old_fields(self):
		checks, notes = human(human_log(old=True))
		self.assertEqual(failed(checks), [])
		self.assertTrue(any(text.startswith("H2 every dump") for ok, text in checks))
		self.assertTrue(any(n.startswith("S2 h0: sim_us-igt_us=0") and "spd_old_calls-spd_calls=56" in n for n in notes), notes)

	def test_reference_row_h5(self):
		checks = human(human_log())[0]
		self.assertIn((True, "H5 the first reference row reads as timer.ltx says at h1: ref1_hud=1:36.200, timer.ltx gives 1:36.200"), checks)
		for log, ref, text in ((human_log(defect="ref"), REF1, "ref1_hud=1:36.199"), (human_log(ref1="-"), REF1, "ref1_hud=-"),
				(human_log(ref1=None), REF1, "has no ref1_hud"), (human_log(), (None, "no timer.ltx"), "no reference time: no timer.ltx")):
			bad = failed(human(log, ref1=ref)[0])
			self.assertEqual(len(bad), 1, bad)
			self.assertTrue(bad[0].startswith("H5 ") and text in bad[0], bad)

	def test_good_log_with_h6(self):
		checks, notes = human(human_log(h6=True), True)
		self.assertEqual(failed(checks), [])
		self.assertTrue(any(text.startswith("H6 ") for ok, text in checks))

	def test_load_inside_igt_fails(self):
		bad = failed(human(human_log(old=True, defect="load"))[0])
		self.assertTrue(any("bug B is reachable in plain play" in t for t in bad), bad)
		self.assertTrue(any(t.startswith("H4") for t in bad), bad)
		self.assertTrue(any(t.startswith("H2") for t in bad), bad)

	def test_empty_log(self):
		checks, notes = human([], True)
		self.assertTrue(all(not ok for ok, text in checks))


def load_scenario(name):
	spec = importlib.util.spec_from_file_location("srm_test_" + name, os.path.join(REPO, "tools", "tas_scenarios", name + ".py"))
	module = importlib.util.module_from_spec(spec)
	spec.loader.exec_module(module)
	return module


class TestFilesTest(unittest.TestCase):
	def template(self, name):
		with open(os.path.join(REPO, "tools", "tas_tests", name + ".txt"), "r", encoding="latin-1") as f:
			return f.read()

	def test_lockstep_text_keeps_the_blocks_asked_for(self):
		module = load_scenario("srm_timer_lockstep")
		self.assertEqual(module.NAME, "srm_timer_lockstep")
		self.assertEqual(module.OVERRIDES["tas_lockstep_realtime"], "1")
		full = c.select_blocks(self.template("srm_timer_lockstep"), module.blocks(True, True)).split("\r\n")
		self.assertEqual(full[:3], ["@timeout 300", "@wait_menu", "srm_timer_dump menu"])
		self.assertEqual(full[-3:], ["@flush", "quit", ""])
		self.assertFalse(any(line.startswith(";") for line in full))
		for line in ("load tas_test_other", "srm_timer_dump after5", "srm_timer_dump p2", "srm_timer_dump unlock"):
			self.assertIn(line, full)
		self.assertLess(full.index("srm_timer_dump after3"), full.index("load tas_test_other"))
		self.assertLess(full.index("srm_timer_dump after5"), full.index("tas_lockstep 1"))
		self.assertLess(full.index("tas_lockstep 0"), full.index("tas_replayer_saveloaded_default 0"))
		short = c.select_blocks(self.template("srm_timer_lockstep"), module.blocks(False, False)).split("\r\n")
		self.assertNotIn("load tas_test_other", short)
		self.assertNotIn("srm_timer_dump p0", short)
		self.assertEqual(short[short.index("tas_lockstep_realtime 1") + 1], "tas_replayer_saveloaded_default 0")

	def test_human_text_leaves_h6_out_by_default(self):
		module = load_scenario("srm_timer_human")
		self.assertEqual(module.NAME, "srm_timer_human")
		text = c.select_blocks(self.template("srm_timer_human"), module.blocks(False)).split("\r\n")
		self.assertEqual(text[:3], ["@timeout 300", "@wait_menu", "start server(tas_test_srm/single/alife/load) client(localhost)"])
		self.assertNotIn("main_menu on", text)
		self.assertEqual(text[-4:], ["srm_timer_dump h2", "@flush", "quit", ""])
		with_h6 = c.select_blocks(self.template("srm_timer_human"), module.blocks(True)).split("\r\n")
		self.assertIn("srm_timer_dump h6b", with_h6)

	def test_the_script_dumps_four_times(self):
		with open(os.path.join(REPO, "tools", "tas_tests", "scripts", "srm_timer_main.ltx"), "r", encoding="latin-1") as f:
			lines = [line.strip() for line in f.read().splitlines() if line.strip() and not line.startswith(";")]
		self.assertEqual(lines, ["[script_stats]", "script_type = default", "[script_event]", "srm_timer_dump s0", "waitPH(100)",
			"srm_timer_dump s100", "waitPH(400)", "timer_start_split", "srm_timer_dump s500", "waitPH(100)", "srm_timer_dump s600",
			"waitPH(202)", "srm_timer_dump s802"])


ROUTE = (
	"[script_stats]\n"
	"script_type = level\n"
	"level_name = l05_bar\n"
	"start_zone = zone(327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0)\n"
	"\n"
	"[script_event]\n"
	"tas_strafebot 1;yaw(-58);+forward;\n"
	"zone(324, 6,-162.5 | 2, 3, 0, 58, 90);\n"
	"+jump;airborne();ground();waitPH(2);\n"
	"zone(1,2,3|1,1,0,0,90); yaw(-22) ;zone(4,5,6|1,1,0,0,90);\n"
	"zone(189.3, 1, 50|2,3,0,90,90)\n"
	"-right;\n"
	"\n"
	"waitPH(100);-forward;-autosprint;tas_strafebot 0\n"
	"\n"
)


def bar_log(zones=4, old=False, defect=None, nomatch=False, autostarts=1):
	s = Sim(old, defect)
	s.dump("menu")
	s.load(9000000, True, "level_ready")
	s.level = "l05_bar"
	s.tick_frame()
	for _ in range(autostarts):
		s.lines.append("[tas_replayer] autostart (early) at tick %d step 1" % s.tick)
	if nomatch:
		s.lines.append("[tas_replayer] no level scripts matched level 'l05_bar' at 1.000 2.000 3.000")
	for tag in ["z%d" % n for n in range(1, zones + 1)] + ["bar_end"]:
		for _ in range(37):
			s.tick_frame()
		s.dump(tag)
	s.end_tick_frame()
	s.play_frame()
	s.dump("after")
	return "\n".join(s.lines)


class BarTest(unittest.TestCase):
	def test_instrument_route(self):
		text, zones = c.instrument_route(ROUTE)
		self.assertEqual(zones, 4)
		lines = text.split("\n")
		self.assertEqual(lines[:7], ROUTE.split("\n")[:7])
		self.assertEqual(lines[7], "zone(324, 6,-162.5 | 2, 3, 0, 58, 90);srm_timer_dump z1;")
		self.assertEqual(lines[8], "+jump;airborne();ground();waitPH(2);")
		self.assertEqual(lines[9], "zone(1,2,3|1,1,0,0,90);srm_timer_dump z2; yaw(-22) ;zone(4,5,6|1,1,0,0,90);srm_timer_dump z3;")
		self.assertEqual(lines[10], "zone(189.3, 1, 50|2,3,0,90,90);srm_timer_dump z4")
		self.assertEqual(lines[13], "waitPH(100);-forward;-autosprint;tas_strafebot 0;srm_timer_dump bar_end")
		self.assertEqual(lines[14:], ["", ""])
		self.assertEqual(text.count("srm_timer_dump"), 5)

	def test_instrument_route_keeps_crlf_and_a_trailing_separator(self):
		text, zones = c.instrument_route("[script_stats]\r\nstart_zone = zone(1,1,1|1,1,1,0,0)\r\n[script_event]\r\nzone(1,1,1|1,1,0,0,90)\r\n+jump;\r\n")
		self.assertEqual(zones, 1)
		self.assertEqual(text, "[script_stats]\r\nstart_zone = zone(1,1,1|1,1,1,0,0)\r\n[script_event]\r\n"
			"zone(1,1,1|1,1,0,0,90);srm_timer_dump z1\r\n+jump;srm_timer_dump bar_end\r\n")
		with self.assertRaises(ValueError):
			c.instrument_route("[script_stats]\nscript_type = level\n")

	def test_good_log(self):
		checks, notes = c.bar_checks(c.parse_log(bar_log(old=True)), 4)
		self.assertEqual(failed(checks), [])
		self.assertEqual([t.split(":")[0] for ok, t in checks], ["bar", "bar", "bar", "bar", "bar"])
		self.assertIn("bar W: 9000000", notes)
		z1 = [n for n in notes if n.startswith("bar z1:")][0]
		self.assertTrue(z1.startswith("bar z1: tick=39 igt=0.380 s igt_hud=0:00.380, old_igt_us-W-igt_us=3800, spd_calls=38 against tick-1=38: prediction ok"), z1)
		self.assertIn("avg new 5.000 m/s, old 5.000 m/s", z1)
		self.assertTrue(any(n.startswith("bar bar_end:") for n in notes))

	def test_good_log_without_the_old_fields(self):
		checks, notes = c.bar_checks(c.parse_log(bar_log(old=False)), 4)
		self.assertEqual(failed(checks), [])
		self.assertIn(c.ABSENT_NOTE, notes)
		self.assertFalse(any("old" in n for n in notes if n.startswith("bar z")))

	def test_failures(self):
		self.assertTrue(any("not in the route's start zone" in t for t in failed(c.bar_checks(c.parse_log(bar_log(nomatch=True)), 4)[0])))
		self.assertTrue(any("autostart" in t for t in failed(c.bar_checks(c.parse_log(bar_log(autostarts=0)), 4)[0])))
		self.assertTrue(any("every route dump present" in t for t in failed(c.bar_checks(c.parse_log(bar_log(zones=3)), 4)[0])))
		bad = failed(c.bar_checks(c.parse_log(bar_log(defect="wall")), 4)[0])
		self.assertTrue(any("igt_tick_ms == 10*(tick-1)" in t for t in bad), bad)
		bad = failed(c.bar_checks(c.parse_log(bar_log(defect="load")), 4)[0])
		self.assertTrue(any("igt_wall_us == 0" in t for t in bad), bad)
		empty = c.bar_checks([], 4)[0]
		self.assertTrue(all(not ok for ok, t in empty[1:]))		# only "the route matched" holds in an empty log

	def test_scenario_module(self):
		module = load_scenario("srm_timer_bar")
		self.assertEqual((module.NAME, module.ORDER), ("srm_timer_bar", 24))
		self.assertNotIn("tas_strafebot", module.OVERRIDES)
		self.assertEqual(module.OVERRIDES["tas_replayer_saveloaded_default"], "0")


if __name__ == "__main__":
	unittest.main()
