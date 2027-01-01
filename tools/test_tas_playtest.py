"""Unit tests of tools/tas_playtest.py; no game is started.

Run from the checkout root: python -m unittest tools.test_tas_playtest
"""
import contextlib
import io
import os
import shutil
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tas_playtest as pt		# noqa: E402

FIXTURE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "tas_tests", "scripts", "barlift.ltx")


def fixture_bytes():
	with open(FIXTURE, "rb") as f:
		return f.read()


class GameEnvironment(unittest.TestCase):
	def run_with(self, value):
		saved = os.environ.get("__COMPAT_LAYER")
		try:
			if value is None:
				os.environ.pop("__COMPAT_LAYER", None)
			else:
				os.environ["__COMPAT_LAYER"] = value
			return pt.game_environment()["__COMPAT_LAYER"]
		finally:
			if saved is None:
				os.environ.pop("__COMPAT_LAYER", None)
			else:
				os.environ["__COMPAT_LAYER"] = saved

	def test_fresh(self):
		self.assertEqual(self.run_with(None), "HighDpiAware")

	def test_appended(self):
		self.assertEqual(self.run_with("WINXPSP3"), "WINXPSP3 HighDpiAware")

	def test_idempotent(self):
		self.assertEqual(self.run_with("WINXPSP3 HighDpiAware"), "WINXPSP3 HighDpiAware")

	def test_launch_passes_env(self):
		seen = {}
		original = pt.subprocess.Popen
		pt.subprocess.Popen = lambda *a, **k: seen.update(k) or object()
		try:
			test = pt.PlayTest.__new__(pt.PlayTest)
			test.out = lambda text: None
			original_tie = pt.tas_game_slot.tie_to_harness
			pt.tas_game_slot.tie_to_harness = lambda process: True
			try:
				test.launch()
			finally:
				pt.tas_game_slot.tie_to_harness = original_tie
		finally:
			pt.subprocess.Popen = original
		self.assertIn("HighDpiAware", seen["env"]["__COMPAT_LAYER"])


class CommandLine(unittest.TestCase):
	def test_command_line(self):
		command = pt.game_command()
		self.assertNotIn("-tas_background", command)
		self.assertEqual(command[command.index("-ltx") + 1], "tas_playtest.ltx")
		self.assertEqual(command[command.index("-tas_instance") + 1], "p")
		self.assertEqual(command[command.index("-fsltx") + 1], "fsgame_tas.ltx")
		self.assertTrue(command[0].lower().endswith(os.path.join("bin", "xr_3da.exe")))


class Configuration(unittest.TestCase):
	def test_values_replaced_and_added(self):
		sample = ("_preset Minimum\r\nrs_fullscreen on\r\nbind left kLEFT\r\n"
			"vid_mode 1024x768\n; a comment\r\nsnd_volume_eff 0.75")
		text = pt.playtest_config_text(sample, "1280x720")
		self.assertEqual(text, "_preset Minimum\r\nrs_fullscreen off\r\nbind left kLEFT\r\n"
			"vid_mode 1280x720\n; a comment\r\nsnd_volume_eff 0\r\nsnd_volume_music 0\r\n")

	def test_similar_keys_are_kept(self):
		sample = "snd_volume_effects 1\r\nvid_mode_x 3\r\n"
		text = pt.playtest_config_text(sample, "1920x1080")
		self.assertTrue(text.startswith(sample))
		self.assertIn("vid_mode 1920x1080\r\n", text)
		self.assertIn("rs_fullscreen off\r\n", text)

	def test_empty_user_ltx(self):
		self.assertEqual(pt.playtest_config_text("", "800x600"),
			"rs_fullscreen off\r\nvid_mode 800x600\r\nsnd_volume_eff 0\r\nsnd_volume_music 0\r\n")


class Refusals(unittest.TestCase):
	user = r"C:\Documents\Stalker-SHOC"
	mine = r"C:\Games\copy\_appdata_tas"
	desk = (1920, 1080)

	def refusal(self, minutes=30, mode="1920x1080", desktop=desk, game="", appdata=mine):
		return pt.start_refusal(minutes, mode, desktop, game, appdata, self.user)

	def test_accepted(self):
		self.assertEqual(self.refusal(), "")
		self.assertEqual(self.refusal(minutes=1, mode="1280x720"), "")
		self.assertEqual(self.refusal(minutes=60), "")

	def test_user_folder(self):
		self.assertIn("user's application data folder", self.refusal(appdata=self.user))
		self.assertIn("user's application data folder", self.refusal(appdata=self.user + r"\sub"))

	def test_game_running(self):
		self.assertEqual(self.refusal(game="a game is running from X"), "refused: a game is running from X")

	def test_minutes(self):
		self.assertIn("1 to 60", self.refusal(minutes=0))
		self.assertIn("1 to 60", self.refusal(minutes=61))

	def test_mode(self):
		self.assertIn("1920x1080", self.refusal(mode="2560x1440"))
		self.assertIn("desktop of 1600x900", self.refusal(desktop=(1600, 900)))
		self.assertIn("<width>x<height>", self.refusal(mode="big"))


class GuardTest(unittest.TestCase):
	def setUp(self):
		self.root = tempfile.mkdtemp()
		self.config = os.path.join(self.root, "config")
		os.makedirs(os.path.join(self.config, "misc"))
		self.files = {"barliftroute.ltx": b"bar\r\n", "timer.ltx": b"timer", "default_controls.ltx": b"keys",
			os.path.join("misc", "effectors.ltx"): b"eff", "other.ltx": b"not the user's"}
		for name, data in self.files.items():
			self.write(name, data)
		self.guard_dir = os.path.join(self.root, "guard")
		self.log = os.path.join(self.root, "logs", "guard.log")
		self.lines = []
		self.guard = pt.Guard(self.config, self.guard_dir, self.log)

	def tearDown(self):
		shutil.rmtree(self.root)

	def write(self, name, data):
		with open(os.path.join(self.config, name), "wb") as f:
			f.write(data)

	def read(self, name):
		with open(os.path.join(self.config, name), "rb") as f:
			return f.read()

	def test_records_and_copies(self):
		record = self.guard.before()
		self.assertEqual(sorted(record), sorted(n for n in self.files if n != "other.ltx"))
		self.assertEqual(record["barliftroute.ltx"][0], 5)
		self.assertTrue(os.path.isfile(os.path.join(self.guard_dir, "misc", "effectors.ltx")))
		self.assertFalse(os.path.exists(os.path.join(self.guard_dir, "other.ltx")))

	def test_equal_copy_not_copied_again(self):
		self.guard.before()
		copy = os.path.join(self.guard_dir, "barliftroute.ltx")
		os.utime(copy, (1000000000, 1000000000))
		self.guard.before()
		self.assertEqual(int(os.path.getmtime(copy)), 1000000000)

	def test_unchanged(self):
		self.guard.before()
		before = os.path.getmtime(os.path.join(self.config, "barliftroute.ltx"))
		self.assertEqual(self.guard.after(self.lines.append), [])
		self.assertEqual(self.lines, [])
		self.assertEqual(os.path.getmtime(os.path.join(self.config, "barliftroute.ltx")), before)
		self.assertFalse(os.path.exists(self.log))
		self.assertEqual(pt.guard_summary([]), "unchanged")

	def test_changed_removed_added(self):
		self.guard.before()
		self.write("barliftroute.ltx", b"edited by the play test")
		os.remove(os.path.join(self.config, "timer.ltx"))
		self.write(os.path.join("misc", "new.ltx"), b"new")
		events = self.guard.after(self.lines.append)
		self.assertEqual(self.read("barliftroute.ltx"), b"bar\r\n")
		self.assertEqual(self.read("timer.ltx"), b"timer")
		self.assertEqual(self.read("default_controls.ltx"), b"keys")
		self.assertEqual(self.read("other.ltx"), b"not the user's")
		self.assertFalse(os.path.exists(os.path.join(self.config, "misc", "new.ltx")))
		with open(os.path.join(self.guard_dir, "added", "misc", "new.ltx"), "rb") as f:
			self.assertEqual(f.read(), b"new")
		new = os.path.join("misc", "new.ltx")
		self.assertEqual(self.lines, ["USER FILE RESTORED: barliftroute.ltx", "USER FILE RESTORED: timer.ltx",
			"ADDED FILE MOVED: " + new])
		with open(self.log, encoding="utf-8") as f:
			log = f.read()
		self.assertIn("USER FILE RESTORED: barliftroute.ltx", log)
		self.assertIn("USER FILE RESTORED: timer.ltx", log)
		self.assertIn("ADDED FILE MOVED: " + new, log)
		self.assertEqual(pt.guard_summary(events),
			"RESTORED: barliftroute.ltx, timer.ltx, %s (added, moved aside)" % new)

	def test_fault_inside_before_moves_nothing(self):
		# A guard copy that cannot be written (the second one): no user's file may look added.
		real_copy = pt.shutil.copyfile
		calls = []

		def failing_copy(source, target):
			calls.append(target)
			if len(calls) == 2:
				raise OSError("cannot write the guard copy")
			return real_copy(source, target)
		pt.shutil.copyfile = failing_copy
		try:
			with self.assertRaises(OSError):
				self.guard.before()
		finally:
			pt.shutil.copyfile = real_copy
		self.assertEqual(self.guard.after(self.lines.append), [])
		self.assertEqual(self.lines, [])
		for name, data in self.files.items():
			self.assertEqual(self.read(name), data)

	def test_fault_while_hashing_moves_nothing(self):
		real_sha = pt.sha256
		calls = []

		def failing_sha(path):
			calls.append(path)
			if len(calls) == 2:
				raise OSError("cannot read the file now")
			return real_sha(path)
		pt.sha256 = failing_sha
		try:
			with self.assertRaises(OSError):
				self.guard.before()
		finally:
			pt.sha256 = real_sha
		self.assertEqual(self.guard.after(self.lines.append), [])
		for name, data in self.files.items():
			self.assertEqual(self.read(name), data)

	def test_killed_starter_is_checked_at_the_next_start(self):
		self.guard.before()
		self.write("barliftroute.ltx", b"written by the game")
		# The starter is killed here: nothing runs after(). The next starter has a new Guard.
		guard = pt.Guard(self.config, self.guard_dir, self.log)
		events = pt.recover_pending(guard, self.lines.append)
		self.assertEqual(events, [("USER FILE RESTORED", "barliftroute.ltx")])
		self.assertEqual(self.read("barliftroute.ltx"), b"bar\r\n")
		changed = os.listdir(os.path.join(self.guard_dir, "changed"))
		with open(os.path.join(self.guard_dir, "changed", changed[0]), "rb") as f:
			self.assertEqual(f.read(), b"written by the game")
		self.assertFalse(os.path.exists(guard.pending_path()))
		self.assertIsNone(pt.recover_pending(pt.Guard(self.config, self.guard_dir, self.log), self.lines.append))

	def test_good_guard_copy_is_never_overwritten(self):
		self.guard.before()
		self.write("barliftroute.ltx", b"written by the game")
		pt.Guard(self.config, self.guard_dir, self.log).before()
		aside = [n for n in os.listdir(self.guard_dir) if n.startswith("barliftroute.ltx.")]
		self.assertEqual(len(aside), 1)
		with open(os.path.join(self.guard_dir, aside[0]), "rb") as f:
			self.assertEqual(f.read(), b"bar\r\n")

	def test_name_case_change_is_not_added(self):
		self.guard.before()
		os.rename(os.path.join(self.config, "misc", "effectors.ltx"), os.path.join(self.config, "misc", "Effectors.ltx"))
		self.assertEqual(self.guard.after(self.lines.append), [])
		self.assertTrue(os.path.isfile(os.path.join(self.config, "misc", "Effectors.ltx")))

	def test_one_failed_restore_does_not_stop_the_others(self):
		self.guard.before()
		self.write("barliftroute.ltx", b"edited")
		os.remove(os.path.join(self.config, "timer.ltx"))
		with open(os.path.join(self.guard_dir, "barliftroute.ltx"), "wb") as f:
			f.write(b"a damaged guard copy")
		events = self.guard.after(self.lines.append)
		self.assertEqual(events[0], ("USER FILE NOT RESTORED (no good guard copy)", "barliftroute.ltx"))
		self.assertEqual(events[1], ("USER FILE RESTORED", "timer.ltx"))
		self.assertEqual(self.read("timer.ltx"), b"timer")
		self.assertTrue(os.path.exists(self.guard.pending_path()))		# checked again next time

	def test_pending_is_written_whole_and_renamed(self):
		self.guard.before()
		with open(self.guard.pending_path(), "rb") as f:
			data = f.read()
		self.assertTrue(data.endswith(b"\n"))
		self.assertTrue(data.splitlines()[-1].startswith(b"end 4 "))
		self.assertFalse(os.path.exists(self.guard.pending_path() + ".tmp"))
		record, why = pt.parse_pending(data)
		self.assertEqual((record, why), (self.guard.record, ""))

	def not_whole(self, data, why):
		"""A pending.txt with these bytes: nothing is restored or moved, one line, the file moved aside."""
		self.guard.before()
		self.write("barliftroute.ltx", b"written by the game")
		self.write(os.path.join("misc", "new.ltx"), b"new")
		with open(self.guard.pending_path(), "wb") as f:
			f.write(data)
		guard = pt.Guard(self.config, self.guard_dir, self.log)
		self.assertIsNone(pt.recover_pending(guard, self.lines.append))
		self.assertEqual(len(self.lines), 1)
		self.assertIn("is not whole (%s): nothing is checked or moved from it" % why, self.lines[0])
		self.assertFalse(os.path.exists(guard.pending_path()))
		aside = [n for n in os.listdir(self.guard_dir) if n.startswith("pending_not_whole_")]
		self.assertEqual(len(aside), 1)
		self.assertIn(aside[0], self.lines[0])
		with open(os.path.join(self.guard_dir, aside[0]), "rb") as f:
			self.assertEqual(f.read(), data)
		self.assertEqual(self.read("barliftroute.ltx"), b"written by the game")
		self.assertEqual(self.read(os.path.join("misc", "new.ltx")), b"new")
		for name, data in self.files.items():
			if name != "barliftroute.ltx":
				self.assertEqual(self.read(name), data)
		self.assertFalse(os.path.exists(os.path.join(self.guard_dir, "added")))
		# The command goes on as if there were none: a second look finds nothing.
		self.assertIsNone(pt.recover_pending(pt.Guard(self.config, self.guard_dir, self.log), self.lines.append))
		self.assertEqual(len(self.lines), 1)

	def test_empty_pending_is_not_acted_on(self):
		self.not_whole(b"", "empty")

	def test_cut_line_is_not_acted_on(self):
		self.not_whole(b"5 abc", "the last line is cut")

	def test_cut_line_inside_is_not_acted_on(self):
		self.not_whole(b"3 abc\n", "no end line")

	def test_missing_end_line_is_not_acted_on(self):
		text = pt.pending_text(self.guard.before())
		self.not_whole(text[:text.rindex("end ")].encode("utf-8"), "no end line")

	def test_end_line_that_does_not_match(self):
		text = pt.pending_text(self.guard.before()).splitlines(True)
		self.not_whole("".join(text[1:]).encode("utf-8"), "the end line does not match the lines before it")

	def test_whole_record_is_acted_on(self):
		self.guard.before()
		self.write("barliftroute.ltx", b"written by the game")
		self.write(os.path.join("misc", "new.ltx"), b"new")
		events = pt.recover_pending(pt.Guard(self.config, self.guard_dir, self.log), self.lines.append)
		self.assertEqual(events, [("USER FILE RESTORED", "barliftroute.ltx"), ("ADDED FILE MOVED", os.path.join("misc", "new.ltx"))])
		self.assertEqual(self.read("barliftroute.ltx"), b"bar\r\n")

	def test_whole_empty_record(self):
		for name in list(self.files):
			os.remove(os.path.join(self.config, name))
		self.guard.before()
		self.write("timer.ltx", b"created during the game")
		events = pt.recover_pending(pt.Guard(self.config, self.guard_dir, self.log), self.lines.append)
		self.assertEqual(events, [("ADDED FILE MOVED", "timer.ltx")])

	def test_not_restored_summary(self):
		events = [("USER FILE RESTORED", "timer.ltx"), ("USER FILE NOT RESTORED (no good guard copy)", "barliftroute.ltx")]
		self.assertEqual(pt.guard_summary(events),
			"RESTORED: timer.ltx; NOT RESTORED: barliftroute.ltx (USER FILE NOT RESTORED (no good guard copy))")
		self.assertEqual(pt.failed_events(events), events[1:])

	def test_added_user_name(self):
		os.remove(os.path.join(self.config, "timer.ltx"))
		self.guard.before()
		self.write("timer.ltx", b"created during the game")
		self.guard.after(self.lines.append)
		self.assertFalse(os.path.exists(os.path.join(self.config, "timer.ltx")))
		self.assertEqual(self.lines, ["ADDED FILE MOVED: timer.ltx"])


class FakeProcess:
	def __init__(self, clock, ends_after=None, pid=4242):
		self.clock = clock
		self.ends_after = ends_after
		self.pid = pid
		self.killed = False
		self.returncode = None

	def poll(self):
		if self.killed or (self.ends_after is not None and self.clock.now >= self.ends_after):
			self.returncode = 0
		return self.returncode


class FakeClock:
	def __init__(self):
		self.now = 1000000.0

	def __call__(self):
		return self.now

	def sleep(self, seconds):
		self.now += seconds


class FakePlayTest(pt.PlayTest):
	"""A play test without the system: a fake process, a fake clock, a guard on a temporary folder."""

	def __init__(self, test, ends_after=None, stop_at=None, fail_at=None, window=(10, 20, 1280, 720),
			refusal_after_slot="", stop_in_slot_wait=False):
		pt.PlayTest.__init__(self, 1, "1280x720", out=test.lines.append)
		self.test = test
		self.window = window
		self.refusal_after_slot = refusal_after_slot
		self.stop_in_slot_wait = stop_in_slot_wait
		self.launches = 0
		self.fake_clock = FakeClock()
		self.clock = self.fake_clock
		self.ends_after = ends_after
		self.stop_at = stop_at
		self.fail_at = fail_at
		self.guard = pt.Guard(test.config, test.guard_dir, test.log)
		self.calls = []

	def sleep(self, seconds):
		self.fake_clock.sleep(seconds)
		if self.stop_at is not None and self.fake_clock.now - self.start_time >= self.stop_at:
			with open(pt.stop_path(), "w") as f:
				f.write("stop")
		if self.fail_at is not None and self.fake_clock.now - self.start_time >= self.fail_at:
			raise RuntimeError("a fault")

	def acquire_slot(self):
		self.calls.append("acquire")
		if self.stop_in_slot_wait:
			with open(pt.stop_path(), "w") as f:
				f.write("stop")
		return "slot"

	def game_refusal(self):
		return self.refusal_after_slot

	def release_slot(self, slot):
		self.calls.append("release %s" % slot)

	def deploy(self):
		return []

	def write_config(self):
		self.calls.append("config")

	def launch(self):
		self.launches += 1
		self.start_time = self.fake_clock.now
		ends = None if self.ends_after is None else self.fake_clock.now + self.ends_after
		return FakeProcess(self.fake_clock, ends)

	def find_window(self, pid):
		return self.window

	def end_game(self, process):
		self.calls.append("end")
		process.killed = True


class WaitLoop(unittest.TestCase):
	def setUp(self):
		self.root = tempfile.mkdtemp()
		self.config = os.path.join(self.root, "config")
		os.makedirs(self.config)
		with open(os.path.join(self.config, "barliftroute.ltx"), "wb") as f:
			f.write(b"bar")
		self.guard_dir = os.path.join(self.root, "guard")
		self.log = os.path.join(self.root, "logs", "guard.log")
		self.lines = []
		self.saved_appdata = pt.h.APPDATA
		pt.h.APPDATA = os.path.join(self.root, "appdata")

	def tearDown(self):
		pt.h.APPDATA = self.saved_appdata
		shutil.rmtree(self.root)

	def run_playtest(self, test, edit_bar=True):
		if edit_bar:
			original = test.launch

			def launch():
				with open(os.path.join(self.config, "barliftroute.ltx"), "wb") as f:
					f.write(b"saved by the editor")
				return original()
			test.launch = launch
		code = test.run()
		self.assertIn("acquire", test.calls)
		self.assertEqual(test.calls[-1], "release slot")
		self.assertFalse(os.path.exists(pt.state_path()))
		self.assertFalse(os.path.exists(pt.stop_path()))
		with open(os.path.join(self.config, "barliftroute.ltx"), "rb") as f:
			self.assertEqual(f.read(), b"bar")
		return code

	def test_ended_by_itself(self):
		test = FakePlayTest(self, ends_after=5)
		self.assertEqual(self.run_playtest(test), 0)
		self.assertEqual(self.lines[0], "play test game started: pid 4242, window 10,20 1280x720, ends at %s"
			% pt.time.strftime("%H:%M", pt.time.localtime(test.start_time + 60)))
		self.assertEqual(self.lines[-1], "play test game ended: ended by itself, 5 s, user files RESTORED: barliftroute.ltx")

	def test_unchanged(self):
		test = FakePlayTest(self, ends_after=5)
		self.assertEqual(self.run_playtest(test, edit_bar=False), 0)
		self.assertEqual(self.lines[-1], "play test game ended: ended by itself, 5 s, user files unchanged")

	def test_stop_request(self):
		test = FakePlayTest(self, stop_at=3)
		self.assertEqual(self.run_playtest(test), 0)
		self.assertIn("end", test.calls)
		self.assertIn("USER FILE RESTORED: barliftroute.ltx", self.lines)
		self.assertEqual(self.lines[-1], "play test game ended: stop request, 3 s, user files RESTORED: barliftroute.ltx")

	def test_time_up(self):
		test = FakePlayTest(self)
		self.assertEqual(self.run_playtest(test), 0)
		self.assertIn("end", test.calls)
		self.assertEqual(self.lines[-1], "play test game ended: time up, 60 s, user files RESTORED: barliftroute.ltx")

	def test_start_hang(self):
		# No window of the mode's size: each start is ended after START_HANG_S, at most START_ATTEMPTS.
		test = FakePlayTest(self, window=None)
		self.assertEqual(self.run_playtest(test), 1)
		self.assertEqual(test.launches, pt.h.START_ATTEMPTS)
		self.assertEqual(test.calls.count("end"), pt.h.START_ATTEMPTS)
		self.assertFalse(any(line.startswith("play test game started") for line in self.lines))
		self.assertEqual(self.lines[-1], "play test game ended: start hang, %d s, user files RESTORED: barliftroute.ltx"
			% pt.h.START_HANG_S)

	def test_small_window_is_not_the_game(self):
		test = FakePlayTest(self, window=(0, 0, 640, 480), ends_after=pt.h.START_HANG_S * 10)
		self.assertEqual(self.run_playtest(test), 1)
		self.assertTrue(self.lines[-1].startswith("play test game ended: start hang"))

	def test_stop_while_waiting_for_the_window(self):
		test = FakePlayTest(self, window=None, stop_at=3)
		self.assertEqual(self.run_playtest(test), 0)
		self.assertEqual(test.launches, 1)
		self.assertEqual(self.lines[-1], "play test game ended: stop request, 3 s, user files RESTORED: barliftroute.ltx")

	def test_stop_while_waiting_for_the_slot(self):
		test = FakePlayTest(self, stop_in_slot_wait=True)
		self.assertEqual(self.run_playtest(test, edit_bar=False), 0)
		self.assertEqual(test.launches, 0)
		self.assertEqual(self.lines[-1], "play test game ended: stop request, 0 s, user files unchanged")

	def test_game_started_during_the_slot_wait(self):
		test = FakePlayTest(self, refusal_after_slot="a game is running from X")
		self.assertEqual(self.run_playtest(test, edit_bar=False), 1)
		self.assertEqual(test.launches, 0)
		self.assertIn("after the slot wait: a game is running from X", self.lines[-1])

	def test_exception(self):
		test = FakePlayTest(self, fail_at=2)
		self.assertEqual(self.run_playtest(test), 1)
		self.assertIn("end", test.calls)
		self.assertEqual(self.lines[-1],
			"play test game ended: error: RuntimeError: a fault, 2 s, user files RESTORED: barliftroute.ltx")

	def test_ended_before_its_window(self):
		test = FakePlayTest(self, window=None, ends_after=5)
		self.assertEqual(self.run_playtest(test), 1)
		self.assertEqual(test.launches, 1)
		self.assertEqual(self.lines[-1], "play test game ended: ended before its window, 5 s, user files RESTORED: barliftroute.ltx")

	def test_check_that_did_not_complete_gives_exit_code_1(self):
		test = FakePlayTest(self, ends_after=5)
		original = test.launch

		def launch():
			with open(os.path.join(self.guard_dir, "barliftroute.ltx"), "wb") as f:
				f.write(b"a damaged guard copy")
			with open(os.path.join(self.config, "barliftroute.ltx"), "wb") as f:
				f.write(b"saved by the editor")
			return original()
		test.launch = launch
		self.assertEqual(test.run(), 1)
		self.assertEqual(self.lines[-1], "play test game ended: ended by itself, 5 s, user files "
			"NOT RESTORED: barliftroute.ltx (USER FILE NOT RESTORED (no good guard copy))")
		self.assertTrue(os.path.exists(test.guard.pending_path()))

	def test_run_keeps_a_stop_request_written_before_it(self):
		# command_start removes a stale request; run() must not remove one written after that.
		os.makedirs(pt.logs_dir(), exist_ok=True)
		with open(pt.stop_path(), "w") as f:
			f.write("stop")
		test = FakePlayTest(self, ends_after=5)
		self.assertEqual(self.run_playtest(test, edit_bar=False), 0)
		self.assertEqual(test.launches, 0)
		self.assertEqual(self.lines[-1], "play test game ended: stop request, 0 s, user files unchanged")

	def test_state_file_while_running(self):
		test = FakePlayTest(self, ends_after=3)
		seen = []
		original = test.wait_for_end

		def wait_for_end(process, ends_at, stop_file):
			seen.append(pt.read_state(pt.state_path()))
			return original(process, ends_at, stop_file)
		test.wait_for_end = wait_for_end
		self.run_playtest(test)
		self.assertEqual(seen[0]["pid"], 4242)
		self.assertEqual(seen[0]["window"], "10,20 1280x720")
		self.assertEqual(seen[0]["ends_at"], int(test.start_time + 60))


class Commands(unittest.TestCase):
	"""prepare, stop, the lock refusal and the command line, on temporary folders."""

	def setUp(self):
		self.root = tempfile.mkdtemp()
		self.saved = (pt.h.APPDATA, pt.h.GAME_ROOT, pt.h.find_save, pt.h.instance_mutex_exists,
			pt.current_game_refusal, pt.desktop_size)
		pt.h.GAME_ROOT = os.path.join(self.root, "game")
		pt.h.APPDATA = os.path.join(pt.h.GAME_ROOT, "_appdata_tas")
		os.makedirs(os.path.join(pt.h.GAME_ROOT, "gamedata", "config"))
		os.makedirs(pt.logs_dir())
		with open(os.path.join(pt.config_dir(), "barliftroute.ltx"), "wb") as f:
			f.write(b"[bar]\r\n")
		self.saves = os.path.join(self.root, "saves")
		os.makedirs(self.saves)
		for name in ("tasdev_bar_south", "tas_barstrafed", "cnpptower"):
			with open(os.path.join(self.saves, name + ".sav"), "wb") as f:
				f.write(name.encode())
		pt.h.find_save = lambda name: self.saves
		self.mutex = False
		pt.h.instance_mutex_exists = lambda: self.mutex
		self.game = ""
		pt.current_game_refusal = lambda: self.game
		pt.desktop_size = lambda: (2560, 1440)
		self.lines = []

	def tearDown(self):
		(pt.h.APPDATA, pt.h.GAME_ROOT, pt.h.find_save, pt.h.instance_mutex_exists,
			pt.current_game_refusal, pt.desktop_size) = self.saved
		shutil.rmtree(self.root)

	def quiet(self, function, *arguments, **keywords):
		"""Calls function with stdout and stderr caught; returns (result, stdout lines, stderr text)."""
		out, err = io.StringIO(), io.StringIO()
		with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
			result = function(*arguments, **keywords)
		return result, out.getvalue().splitlines(), err.getvalue()

	def script(self):
		return os.path.join(pt.data_dir(), "tas_scripts", pt.PLAYTEST_SCRIPT)

	def config_file(self, name):
		return os.path.join(pt.config_dir(), name)

	def leave_pending(self):
		"""A killed starter: the guard's record is there, and the game changed barliftroute.ltx."""
		pt.Guard(pt.config_dir(), pt.guard_dir(), pt.guard_log_path()).before()
		with open(self.config_file("barliftroute.ltx"), "wb") as f:
			f.write(b"written by the game")

	def bar(self):
		with open(self.config_file("barliftroute.ltx"), "rb") as f:
			return f.read()

	def fake_run(self):
		calls = []
		saved = pt.PlayTest.run
		pt.PlayTest.run = lambda test: calls.append("run") or 0
		self.addCleanup(setattr, pt.PlayTest, "run", saved)
		return calls

	def test_start_runs_the_pending_check_first(self):
		self.leave_pending()
		calls = self.fake_run()
		code, out, _err = self.quiet(pt.main, ["start", "--minutes", "1", "--mode", "1280x720"])
		self.assertEqual((code, calls), (0, ["run"]))
		self.assertEqual(self.bar(), b"[bar]\r\n")
		self.assertIn("USER FILE RESTORED: barliftroute.ltx", out)
		self.assertIn("[tas_playtest] user files RESTORED: barliftroute.ltx", out)

	def test_start_removes_a_stale_stop_request(self):
		with open(pt.stop_path(), "w") as f:
			f.write("stop")
		seen = []
		saved = pt.PlayTest.run
		pt.PlayTest.run = lambda test: seen.append(os.path.exists(pt.stop_path())) or 0
		self.addCleanup(setattr, pt.PlayTest, "run", saved)
		self.assertEqual(self.quiet(pt.main, ["start", "--minutes", "1", "--mode", "1280x720"])[0], 0)
		self.assertEqual(seen, [False])

	def test_start_refused_while_a_check_did_not_complete(self):
		self.leave_pending()
		with open(os.path.join(pt.guard_dir(), "barliftroute.ltx"), "wb") as f:
			f.write(b"a damaged guard copy")
		calls = self.fake_run()
		code, out, _err = self.quiet(pt.main, ["start", "--minutes", "1", "--mode", "1280x720"])
		self.assertEqual((code, calls), (2, []))
		self.assertEqual(out[-1], "refused: the user's files are not all back: barliftroute.ltx (guard copy %s); "
			"put them back by hand, then delete %s" % (os.path.join(pt.guard_dir(), "barliftroute.ltx"),
			os.path.join(pt.guard_dir(), "pending.txt")))

	def test_stop_runs_the_pending_check(self):
		self.leave_pending()
		code, out, _err = self.quiet(pt.main, ["stop"])
		self.assertEqual(code, 0)
		self.assertEqual(self.bar(), b"[bar]\r\n")
		self.assertEqual(out[-2:], ["[tas_playtest] user files RESTORED: barliftroute.ltx", "no play test game"])

	def test_prepare_runs_the_pending_check(self):
		self.leave_pending()
		code, out, _err = self.quiet(pt.main, ["prepare"])
		self.assertEqual(code, 0)
		self.assertEqual(self.bar(), b"[bar]\r\n")
		self.assertIn("[tas_playtest] user files RESTORED: barliftroute.ltx", out)

	def test_no_pending_check_while_a_game_runs(self):
		self.leave_pending()
		self.game = "a game with the instance name 'p' is running"
		self.mutex = True
		code, out, _err = self.quiet(pt.main, ["stop"])
		self.assertEqual(code, 1)
		self.assertEqual(self.bar(), b"written by the game")
		self.assertTrue(os.path.exists(os.path.join(pt.guard_dir(), "pending.txt")))
		self.assertEqual(out, ["[tas_playtest] the pending check of the user's files waits: " + self.game,
			"no play test starter, but a game with the instance name p runs"])

	def put(self, path, data=b"x"):
		os.makedirs(os.path.dirname(path), exist_ok=True)
		with open(path, "wb") as f:
			f.write(data)
		return path

	def test_prepare_clean(self):
		data = pt.data_dir()
		scripts = os.path.join(data, "tas_scripts")
		saves = os.path.join(data, "savedgames")
		left = [self.put(os.path.join(scripts, name)) for name in
			("barliftroute.ltx", "barliftroute.ltx.path", "barliftroute.ltx.autosave", "barliftroute.ltx.autosave.found", "ptgarb.ltx", "ptgarb.ltx.path")]
		left.append(self.put(os.path.join(scripts, "sub", "deep.ltx")))
		fresh = self.put(os.path.join(scripts, pt.PLAYTEST_SCRIPT), fixture_bytes())
		left += [self.put(os.path.join(saves, name)) for name in ("tas_bar.sav", "tas_bar.dds", "tas_ptgarb.sav")]
		fixtures = [self.put(os.path.join(saves, name)) for name in ("tas_test_base.sav", "tas_test_base.dds", "tas_barstrafed.sav")]
		kept = [self.put(os.path.join(saves, name)) for name in ("all.sav", "player_autosave.sav")]
		kept.append(self.put(os.path.join(data, "user.ltx")))
		kept.append(self.put(os.path.join(pt.h.GAME_ROOT, "_appdata_", "savedgames", "tas_x.sav")))
		kept.append(self.put(os.path.join(pt.h.GAME_ROOT, "gamedata", "config", "tas_x.ltx")))
		left.append(self.put(os.path.join(data, pt.EDITOR_KEYS), b"toggle_stats kN\r\n"))
		code, out, _err = self.quiet(pt.main, ["prepare", "--clean"])
		self.assertEqual(code, 0)
		removed = [line[len("removed "):] for line in out if line.startswith("removed ")]
		self.assertEqual(sorted(removed), sorted(left))
		self.assertIn("clean: removed %d files" % len(left), out)
		for path in left:
			self.assertFalse(os.path.exists(path), path)
		for path in kept + fixtures + [fresh]:
			self.assertTrue(os.path.exists(path), path)
		self.assertFalse(os.path.exists(os.path.join(scripts, "sub")))
		self.assertEqual(self.bar(), b"[bar]\r\n")

	def test_prepare_clean_replaces_a_changed_playtest_script(self):
		script = self.put(self.script(), b"[bar]\r\nedited by the tester\r\n")
		code, out, _err = self.quiet(pt.main, ["prepare", "--clean"])
		self.assertEqual(code, 0)
		self.assertIn("removed " + script, out)
		with open(script, "rb") as f:
			self.assertEqual(f.read(), fixture_bytes())

	def test_clean_keeps_the_playtest_script_only_while_it_equals_the_fixture(self):
		script = self.put(self.script(), fixture_bytes())
		self.assertEqual(pt.clean_data_folder(self.lines.append), [])
		self.assertTrue(os.path.exists(script))
		# A copy of the user's config script is not the play test's script: it goes.
		self.put(script, self.bar())
		self.assertEqual(pt.clean_data_folder(self.lines.append), [script])
		self.assertFalse(os.path.exists(script))

	def test_prepare_clean_refused_while_a_game_runs(self):
		path = self.put(os.path.join(pt.data_dir(), "tas_scripts", "barliftroute.ltx"))
		self.game = "a game is running from X"
		code, out, _err = self.quiet(pt.main, ["prepare", "--clean"])
		self.assertEqual((code, out[-1]), (2, "refused: a game is running from X; prepare --clean when it has ended"))
		self.assertTrue(os.path.exists(path))

	def test_send(self):
		code, out, _err = self.quiet(pt.main, ["send", "tas_editor_ui move 400 300", "@log sent"])
		self.assertEqual(code, 0)
		with open(pt.send_path(), "rb") as f:
			self.assertEqual(f.read(), b"tas_editor_ui move 400 300\r\n@log sent\r\n")
		self.assertEqual(pt.send_path(), os.path.join(pt.data_dir(), "tas_tests", "pt.txt"))
		self.assertEqual(out[:3], ["wrote 2 console lines to %s:" % pt.send_path(), "  tas_editor_ui move 400 300",
			"  @log sent"])
		self.assertIn("no play test game runs now: the lines run when you trigger them in the next one", out)
		self.assertIn(pt.SEND_HOWTO, out)
		self.mutex = True
		code, out, _err = self.quiet(pt.main, ["send", "--", "-jump"])
		self.assertEqual(code, 0)
		with open(pt.send_path(), "rb") as f:
			self.assertEqual(f.read(), b"-jump\r\n")
		self.assertNotIn("no play test game runs now: the lines run when you trigger them in the next one", out)

	def test_send_refusals(self):
		self.assertEqual(self.quiet(pt.main, ["send"])[:2], (2, [
			"refused: send needs one or more console lines, none empty and none with a line break"]))
		self.assertEqual(self.quiet(pt.main, ["send", "a", " "])[0], 2)
		self.assertEqual(self.quiet(pt.main, ["stop", "a"])[:2], (2, ["refused: only send takes console lines, not stop"]))
		self.assertFalse(os.path.exists(pt.send_path()))

	def test_run_sent_puts_the_trigger_last(self):
		self.put(os.path.join(pt.data_dir(), "user.ltx"), b"bind left kLEFT\r\ntas_autotest old\r\nvid_mode 800x600")
		with open(pt.write_playtest_config("1280x720", run_sent=True), "rb") as f:
			text = f.read()
		self.assertTrue(text.endswith(b"\r\ntas_autotest pt\r\n"))
		self.assertNotIn(b"tas_autotest old", text)
		with open(pt.write_playtest_config("1280x720"), "rb") as f:
			self.assertNotIn(b"tas_autotest pt", f.read())

	def test_stop_keeps_the_state_file_of_a_live_game(self):
		with open(pt.state_path(), "w") as f:
			f.write("play test game started\npid %d\nwindow unknown\nends_at 1\n" % os.getpid())
		code, out, _err = self.quiet(pt.command_stop, None)
		self.assertEqual((code, out), (0, ["no play test game"]))
		self.assertTrue(os.path.exists(pt.state_path()))

	def test_prepare_copies_then_keeps_the_testers_work(self):
		self.assertEqual(pt.prepare(self.lines.append), 0)
		self.assertTrue(any(line.endswith(": copied (from %s)" % pt.FIXTURE_SCRIPT) for line in self.lines))
		self.assertEqual(os.path.normcase(pt.FIXTURE_SCRIPT), os.path.normcase(FIXTURE))
		with open(self.script(), "rb") as f:
			self.assertEqual(f.read(), fixture_bytes())
		self.assertTrue(os.path.isfile(os.path.join(pt.data_dir(), "savedgames", "tas_test_base.sav")))
		with open(os.path.join(pt.data_dir(), "savedgames", "tas_barstrafed.sav"), "rb") as f:
			self.assertEqual(f.read(), b"tas_barstrafed")
		with open(self.script(), "wb") as f:
			f.write(b"[bar]\r\nsave_name = tas_bar_playtest\r\n")
		self.lines = []
		self.assertEqual(pt.prepare(self.lines.append), 0)
		self.assertIn("script %s: kept (differs from %s)" % (self.script(), pt.FIXTURE_SCRIPT),
			self.lines)
		with open(self.script(), "rb") as f:
			self.assertIn(b"save_name", f.read())

	def test_stop_without_starter_removes_a_stale_state_file(self):
		with open(pt.state_path(), "w") as f:
			f.write("play test game started\npid 999999\nwindow unknown\nends_at 1\n")
		code, out, _err = self.quiet(pt.command_stop, None)
		self.assertEqual((code, out), (0, ["[tas_playtest] removed the state file of a starter that is gone",
			"no play test game"]))
		self.assertFalse(os.path.exists(pt.state_path()))

	def test_stop_while_the_starter_waits_for_the_slot(self):
		lock = pt.h.InvocationLock(pt.starter_lock_path())
		self.assertTrue(lock.acquire())
		try:
			clock = FakeClock()
			code, out, _err = self.quiet(pt.command_stop, None, clock=clock, sleep=clock.sleep)
			self.assertEqual((code, out), (0, ["stop requested: the starter still waits for the game slot "
				"and ends without a game when it gets it"]))
			self.assertTrue(os.path.exists(pt.stop_path()))		# the starter sees it after the slot wait
			self.assertEqual(pt.status_line(None, 0, False, pt.starter_running()),
				"play test game: starting (the starter waits for the game slot or the game's window)")
		finally:
			lock.release()

	def test_stop_with_a_game_that_does_not_end(self):
		lock = pt.h.InvocationLock(pt.starter_lock_path())
		self.assertTrue(lock.acquire())
		self.mutex = True
		try:
			clock = FakeClock()
			code, out, _err = self.quiet(pt.command_stop, None, clock=clock, sleep=clock.sleep)
			self.assertEqual((code, out), (1, ["the play test game did not end within 30 s"]))
		finally:
			lock.release()

	def test_start_refused_while_another_starter_runs(self):
		lock = pt.h.InvocationLock(pt.starter_lock_path())
		self.assertTrue(lock.acquire())
		try:
			options = pt.parse_arguments(["start", "--minutes", "1", "--mode", "1280x720"])
			code, out, _err = self.quiet(pt.command_start, options)
			self.assertEqual(code, 2)
			self.assertEqual(out, ["refused: another play test starter works with %s (lock %s)"
				% (pt.data_dir(), pt.starter_lock_path())])
		finally:
			lock.release()

	def test_no_abbreviated_game_root(self):
		options, _out, err = self.quiet(pt.parse_arguments, ["start", "--game", "X"])
		self.assertIsNone(options)
		self.assertIn("unrecognized arguments: --game\n", err)
		self.assertEqual(pt.parse_arguments(["start", "--game-root", "X"]).game_root, "X")


class Status(unittest.TestCase):
	def test_lines(self):
		state = {"pid": 7, "window": "0,0 1920x1080", "ends_at": 1000 + 90}
		self.assertEqual(pt.status_line(state, 1000, True), "play test game: pid 7, 2 min left, window 0,0 1920x1080")
		self.assertEqual(pt.status_line(state, 1000, False), "no play test game")
		self.assertEqual(pt.status_line(None, 1000, True), "no play test game")


if __name__ == "__main__":
	unittest.main()
