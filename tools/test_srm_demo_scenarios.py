"""Tests of the srm_demo_* scenarios that need no game: the states of ::Random in srm_demo_null_effect,
srm_demo_fixture without the user's save, NOTE records of a take, the log line of the self-check and the memory of the recorder. Run: python tools/test_srm_demo_scenarios.py"""
import contextlib
import importlib
import io
import os
import sys
import types
import unittest
from unittest import mock

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "tas_scenarios"))
null_effect = importlib.import_module("srm_demo_null_effect")
fixture = importlib.import_module("srm_demo_fixture")
common = importlib.import_module("srm_demo_common")
record_smoke = importlib.import_module("srm_demo_record_smoke")


class NullEffect(unittest.TestCase):
	"""The states of ::Random in the standing part. A game: its draws in three ticks, its last word."""
	COMMON, SECOND, OTHER = ([10, 20, 30], 1), ([10, 19, 81], 2), ([10, 25, 31], 3)

	def judge(self, off, on, renderer="renderer_r2", save=lambda state: b"save"):
		games = []
		for record, states in ((False, off), (True, on)):
			for number, (draws, word) in enumerate(states):
				games.append(types.SimpleNamespace(record=record, label="%s %d" % ("on" if record else "off", number), draws=draws, sum=sum(n or 0 for n in draws),
					word=word, world=[(tick,) for tick in range(4)], save=save(word)))
		checks = []
		out = io.StringIO()
		with mock.patch.object(null_effect, "SECOND_STATE", {"renderer_r2": (110, 2)}), contextlib.redirect_stdout(out), \
				mock.patch.object(null_effect, "compare_saves", lambda a, b: (a == b, "")):
			null_effect.judge(checks, "stand", renderer, games)
		return [text for ok, text in checks if not ok], out.getvalue()

	def test_equal_games(self):
		failed, note = self.judge([self.COMMON] * 2, [self.COMMON, ([10, 22, 28], 1)])
		self.assertEqual(failed, [])
		self.assertIn("0 of 2 recorded games, 0 of 2 others", note)

	def test_the_second_state_is_known_on_r2_only(self):
		failed, note = self.judge([self.COMMON] * 2, [self.COMMON, self.SECOND])
		self.assertEqual(failed, [])
		self.assertIn("1 of 2 recorded games, 0 of 2 others", note)
		failed, _ = self.judge([self.COMMON] * 2, [self.COMMON, self.SECOND], "renderer_r1")
		self.assertEqual(len(failed), 1)

	def test_the_second_state_is_exact(self):
		for state in (([10, 19, 82], 2), ([10, 19, 81], 7), ([10, 19, None], 2)):
			failed, _ = self.judge([self.COMMON] * 2, [state])
			self.assertEqual(len(failed), 1, state)

	def test_every_other_state_fails(self):
		self.assertEqual(len(self.judge([self.COMMON] * 2, [self.OTHER])[0]), 1)
		self.assertEqual(len(self.judge([self.COMMON, self.OTHER, self.COMMON], [self.COMMON])[0]), 1)

	def test_the_first_game_is_not_the_reference(self):
		for off in ([self.SECOND, self.COMMON], [self.SECOND, self.COMMON, self.COMMON]):
			failed, note = self.judge(off, [self.COMMON] * 2)
			self.assertEqual(failed, [])
			self.assertIn("0 of 2 recorded games, 1 of %d others" % len(off), note)
		failed, _ = self.judge([self.OTHER, self.COMMON, self.COMMON], [self.COMMON] * 2)
		self.assertEqual(len(failed), 1)
		self.assertTrue(failed[0].startswith("off 0"), failed)

	def test_another_save(self):
		failed, _ = self.judge([self.COMMON] * 2, [([10, 20, 31], 4), self.COMMON], save=lambda word: b"another" if word == 4 else b"save")
		self.assertEqual(len(failed), 1)
		self.assertEqual(self.judge([self.COMMON] * 2, [self.SECOND], save=lambda word: b"%d" % word)[0], [])

	def test_the_saves_of_the_second_state(self):
		saves = iter([b"1", b"1", b"2", b"2", b"3"])
		failed, _ = self.judge([self.COMMON] * 2, [self.SECOND] * 3, save=lambda word: next(saves))
		self.assertEqual(len(failed), 1)
		self.assertTrue(failed[0].startswith("on 2") and "save: as in on 0" in failed[0], failed)
		self.assertIn("save: not compared", self.judge([self.COMMON] * 2, [self.SECOND], "renderer_r1")[0][0])


class FixtureWithoutTheUsersSave(unittest.TestCase):
	def test_only_the_takes_of_those_saves_fail(self):
		played = []
		common = importlib.import_module("srm_demo_common")
		c = mock.MagicMock(wraps=common)
		c.set_aside = mock.Mock()
		c.play = lambda h, test, *a, **k: played.append(test) or types.SimpleNamespace(log_lines=[])
		c.ran = lambda h, result, label: (True, label)
		c.demo_files = lambda h, fixtures: {}
		c.describe = lambda *a: []
		c.SAVE, c.SAVE_FROM = common.SAVE, common.SAVE_FROM
		h = mock.MagicMock()
		h.saves_dir.return_value = "no such folder"
		h.scenario_helper = lambda name: c if name == "srm_demo_common" else mock.MagicMock()
		h.install_user_save.side_effect = lambda name, to: (_ for _ in ()).throw(FileNotFoundError("no save '%s'" % name))
		checks = fixture.run(h, None)
		self.assertEqual(played, ["srm_demo_fixture_cordon", "srm_demo_fixture_loads", "srm_demo_fixture_run"])
		self.assertEqual([text for ok, text in checks if not ok and text.startswith(("fx_shot", "fx_bar"))],
			["fx_shot: not recorded: no save 'cnppclimbstart'", "fx_bar: not recorded: no save 'barplate'"])


class NoteRecords(unittest.TestCase):
	def take(self, *records):
		take = common.Take()
		common.read_records(take, "EVT", b"".join(bytes([0, kind, len(body)]) + body for kind, body in records), len(records))
		return take

	def test_an_honest_take_holds_none(self):
		ok, text = common.no_note_check("smoke", self.take((8, b"\1\0\1\0")))
		self.assertTrue(ok, text)

	def test_every_note_is_named(self):
		ok, text = common.no_note_check("smoke", self.take((25, b"\1\x02"), (25, b"\1\xac\x02"), (25, b"\6\1")))
		self.assertFalse(ok)
		self.assertIn("kind 1: 302 in 2 records, kind 6: 1 in 1 records", text)


class Texts(unittest.TestCase):
	def test_masked_texts_and_commands(self):
		take = common.Take()
		text = lambda flags, s: bytes([8, 1, 3, 2, flags, 0]) + b"\xff" * 4 + bytes([5, 0x80, 1, 2]) + bytes(9) + bytes([len(s)]) + s
		for stream, records in (("DICT", [(1, b"\1\x09\4quit")]), ("UI2D", [(2, text(4, b"****")), (2, text(0, b"name"))]), ("EVT", [(1, b"\1\0\1\1\3")])):
			common.read_records(take, stream, b"".join(bytes([0, kind, len(body)]) + body for kind, body in records), len(records))
		self.assertEqual(take.texts, {(True, 8, "****"), (False, 8, "name")})
		self.assertEqual(take.commands(), {("quit", 3)})

	def test_only_the_driver_ends_a_section(self):
		"""The answers to synthetic input and the lines of tas_test_nohit come at any time."""
		between = ["[tas_test] input key dik=17 up st=-1 f=1 g=0 delivered=1", "[tas_test] nohit st=-1 by=somebody id=7"]
		lines = ["[tas_test] a", "one", between[0], "two", between[1], "three", "[tas_test] b", "four"]
		self.assertEqual(common.section(lines, "a"), ["one", between[0], "two", "three"])

	def test_capture_line(self):
		self.assertEqual(common.capture_tables(["x", "srm capture tables 412 KiB"]), 412)
		self.assertIsNone(common.capture_tables(["x"]))


class SelfCheck(unittest.TestCase):
	def result(self, *lines):
		with mock.patch.dict(os.environ, {"SRM_DEMO_SELFCHECK": "1"}):
			self.assertEqual(common.selfcheck_lines(), ["srm_demos_selfcheck 1"])
			return [ok for ok, _ in common.selfcheck_checks("run", lines)]

	def test_the_run_has_to_have_checked(self):
		flag = "[srm_selfcheck] strapped flag of 23 weapons unchanged over 900 world ticks"
		self.assertEqual(self.result(flag, "[srm_selfcheck] 900 checks, 600 of them with ::Random"), [True, True])
		self.assertEqual(self.result("[srm_selfcheck] 900 checks, 0 of them with ::Random"), [False, False])
		self.assertEqual(self.result("Unknown command: srm_demos_selfcheck"), [False, False])

	def test_nothing_without_the_variable(self):
		with mock.patch.dict(os.environ, {"SRM_DEMO_SELFCHECK": ""}):
			self.assertEqual((common.selfcheck_lines(), common.selfcheck_checks("run", [])), ([], []))


class RecorderMemory(unittest.TestCase):
	def growth(self, recorder_at, foreign_at=None, foreign=11, tail=8.0):
		"""Twenty samples a second; the recorder takes 32 MiB at once and 10.8 in the next half second."""
		rows = []
		for i in range(int((recorder_at + tail) * 20)):
			t = i / 20.0
			mib = 180 + (32 if t >= recorder_at else 0) + 10.8 * min(1, max(0, t - recorder_at) * 2)
			rows.append((t, mib + (foreign if foreign_at is not None and t >= foreign_at else 0)))
		return record_smoke.recorder_growth(rows)

	def test_what_the_menu_takes_before_and_after_does_not_count(self):
		for foreign_at in (None, 1.0, 5.0, 9.5):
			before, after = self.growth(6.0, foreign_at)
			self.assertAlmostEqual(after - before, 42.8, places=3)

	def test_more_memory_of_the_recorder_counts(self):
		before, after = self.growth(6.0, 6.2, 6)
		self.assertAlmostEqual(after - before, 48.8, places=3)

	def test_no_start_of_the_writer(self):
		self.assertEqual(self.growth(99.0, tail=-90), (0, 0))
		self.assertEqual(self.growth(6.0, tail=1.0), (0, 0), "the samples end too early")


if __name__ == "__main__":
	unittest.main()
