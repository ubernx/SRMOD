import contextlib
import io
import os
import string
import struct
import tempfile
import types
import unittest
from unittest import mock

if __package__ in (None, ""):	# run as a file (python tools/test_tas_harness.py): the repository root holds the tools package
	import sys
	sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

from tools import tas_harness


def quiet():
	"""Swallows the progress notes the harness prints to stderr."""
	return contextlib.redirect_stderr(io.StringIO())


def read(path):
	return tas_harness.read_text(path)


def write(path, text):
	os.makedirs(os.path.dirname(path), exist_ok=True)
	tas_harness.write_text(path, text)


def tree(root):
	"""{relative path: content} of every file below a folder."""
	found = {}
	for folder, _, names in os.walk(root):
		for name in names:
			path = os.path.join(folder, name)
			found[os.path.relpath(path, root)] = read(path)
	return found


def without_costs(lines):
	"""The printed lines without the game seconds line of each scenario and the table of "all".

	The table is its header line and every line after it up to its total row; no other line
	is dropped.
	"""
	kept, in_table = [], False
	for line in lines:
		if line.startswith("game seconds by scenario"):
			in_table = True
		elif in_table:
			in_table = not line.endswith("  total")
		elif not line.startswith("game seconds: "):
			kept.append(line)
	return kept


FSGAME = "$app_data_root$=true|false|C:\\|Documents\\Stalker-SHOC\\\r\n$game_data$ = false| true| $fs_root$| gamedata\\\r\n"


class HarnessTestCase(unittest.TestCase):
	"""A stand-in for the machine: a game copy, the user's application data, a checkout.

	Every root of the harness points into a temporary folder, no game and no other harness
	is running, and the module's bookkeeping is empty again afterwards.
	"""

	def setUp(self):
		self.dir = tempfile.TemporaryDirectory()
		root = self.dir.name
		self.game = os.path.join(root, "game")
		self.appdata = os.path.join(self.game, "_appdata_tas")
		self.user = os.path.join(root, "user")
		self.out = os.path.join(root, "out")
		self.built = os.path.join(root, "built")
		self.config = os.path.join(self.game, "gamedata", "config")
		for folder in (os.path.join(self.game, "bin"), self.config, os.path.join(self.user, "savedgames"), self.built):
			os.makedirs(folder)
		write(os.path.join(self.game, "fsgame.ltx"), FSGAME)
		write(os.path.join(self.user, "user.ltx"), "rs_fullscreen on\r\ntas_lockstep_realtime on\r\nbind forward kW\r\n")
		self.game_running = False
		self.patches = [mock.patch.object(tas_harness, name, value) for name, value in (
			("GAME_ROOT", self.game), ("APPDATA", self.appdata), ("USER_APPDATA", self.user), ("OUT_DIR", self.out),
			("BUILT_DIR", self.built), ("INSTANCE", "unit"),
			("game_running", lambda: self.game_running), ("instance_mutex_exists", lambda: False))]
		for patch in self.patches:
			patch.start()
		self.quiet = quiet()
		self.quiet.__enter__()

	def tearDown(self):
		self.quiet.__exit__(None, None, None)
		tas_harness.cleanup()
		tas_harness._binaries = None
		tas_harness._scenario, tas_harness._run_count = "manual", 0
		del tas_harness._starts[:]
		for patch in self.patches:
			patch.stop()
		self.dir.cleanup()


class ConfigTest(HarnessTestCase):
	def test_overrides_replace_and_append(self):
		text = "rs_fullscreen on\r\ntas_lockstep 0\r\nvid_mode 2560x1440\r\n"
		out = tas_harness.apply_overrides(text, {"tas_lockstep": "1", "tas_run_inactive": "1"}, autotest="baseline")
		self.assertIn("tas_lockstep 1\r\n", out)
		self.assertNotIn("tas_lockstep 0", out)
		self.assertIn("tas_run_inactive 1\r\n", out)
		self.assertTrue(out.rstrip("\r\n").endswith("tas_autotest baseline"))

	def test_bind_lines_untouched(self):
		text = "bind forward kW\r\nunbindall\r\n"
		self.assertEqual(tas_harness.apply_overrides(text, {}, autotest="x").count("bind forward kW"), 1)

	def test_pinned_values_then_the_scenarios_then_the_fixed_ones(self):
		values = tas_harness.config_values({"tas_strafebot": "1", "rs_fullscreen": "on", "tas_run_inactive": "0"})
		self.assertEqual(values["tas_lockstep_realtime"], "0")		# pinned: nothing is inherited from user.ltx
		self.assertEqual(values["tas_stamina_art_regen_true"], "0")	# pinned: the vanilla belt clock
		self.assertEqual(values["tas_strafebot"], "1")				# the scenario wins over the pinned value
		self.assertEqual(values["rs_fullscreen"], "off")			# the window values win over everything
		self.assertEqual(values["tas_run_inactive"], "1")
		for key in ("tas_replayer", "tas_replayer_level_scripts", "tas_replayer_saveloaded_default",
				"tas_replayer_level_scripts_early", "tas_lockstep", "tas_lockstep_auto", "tas_stamina_mapswitch", "tas_stamina_art_regen_true", "tas_strafebot_side",
				"tas_strafebot_kick_margin", "tas_strafebot_band_margin", "tas_strafebot_nofrontback", "tas_strafebot_smoothcam", "tas_strafebot_smoothcam_fadetime", "tas_editor_verify_on_save", "tas_editor_verify_pace",
				"tas_editor_checkpoint_ticks", "tas_editor_stall_seconds", "tas_editor_ui_scale", "tas_highlight_elevator_zone", "tas_radar_exo_loot", "tas_grenade_stable",
				"tas_ignore_item_collision", "tas_ghost_bullets", "tas_editor_predict_drops", "tas_editor_predict_reload",
				"tas_editor_predict_eat", "tas_editor_predict_grenades", "tas_editor_verify_blast_pos", "tas_editor_verify_blast_vel",
				"tas_editor_verify_blast_ticks"):
			self.assertIn(key, values)

	def test_tas_sound_leaves_the_two_volume_lines_out(self):
		with mock.patch.dict(os.environ):
			os.environ.pop("TAS_SOUND", None)
			values = tas_harness.config_values({"snd_volume_eff": "0.5"})
			self.assertEqual((values["snd_volume_eff"], values["snd_volume_music"]), ("0", "0"))
			os.environ["TAS_SOUND"] = "0"
			self.assertEqual(tas_harness.config_values({})["snd_volume_eff"], "0")
			os.environ["TAS_SOUND"] = "1"
			values = tas_harness.config_values({})
			self.assertNotIn("snd_volume_eff", values)
			self.assertNotIn("snd_volume_music", values)
			self.assertEqual(values["rs_fullscreen"], "off")	# the other fixed values stay
			self.assertEqual(tas_harness.config_values({"snd_volume_eff": "0.5"})["snd_volume_eff"], "0.5")

	def test_configuration_is_written_into_the_private_folder(self):
		tas_harness.write_config({"tas_replayer": "1"}, "some_test")
		text = read(os.path.join(self.appdata, "tas_test.ltx"))
		self.assertIn("tas_lockstep_realtime 0\r\n", text)
		self.assertNotIn("tas_lockstep_realtime on", text)
		self.assertIn("rs_fullscreen off\r\n", text)
		self.assertIn("tas_replayer 1\r\n", text)
		self.assertIn("bind forward kW\r\n", text)
		self.assertTrue(text.endswith("tas_autotest some_test\r\n"))
		self.assertEqual(sorted(os.listdir(self.user)), ["savedgames", "user.ltx"])
		tas_harness.cleanup()
		self.assertFalse(os.path.exists(os.path.join(self.appdata, "tas_test.ltx")))


class LogTest(unittest.TestCase):
	def test_lines_by_prefix(self):
		r = tas_harness.RunResult(killed=False, log_text="a\n[tas_test] done\n[tas_editor] x\n")
		self.assertEqual(r.lines("[tas_test]"), ["[tas_test] done"])

	def test_timeout_is_failure(self):
		r = tas_harness.RunResult(killed=False, log_text="[tas_test] TIMEOUT line 4: @wait_level\n")
		self.assertFalse(r.driver_finished())

	def test_clean_run_has_no_problem(self):
		r = tas_harness.RunResult(killed=False, log_text="[tas_test] start x (3 lines)\r\n[tas_test] done\r\n")
		self.assertEqual(tas_harness.run_problem(r), "")

	def test_typed_command_disturbs_a_run(self):
		r = tas_harness.RunResult(killed=False, log_text="[tas_test] done\n~ load some_save\n")
		self.assertTrue(r.driver_finished())
		self.assertEqual(r.typed_commands(), ["load some_save"])
		self.assertIn("load some_save", tas_harness.run_problem(r))

	def test_engine_warnings_are_not_typed_commands(self):
		log = "\r\n".join([
			"~ Invalid syntax in call to 'vid_mode'",
			"~ Valid arguments: 800x600/1024x768",
			"~ cannot remove restriction with id [1][a] to the entity with id [2][b], because it is not added",
			"~ Level Map 'l05_bar' not registered",
			"[tas_test] done",
			""])
		r = tas_harness.RunResult(killed=False, log_text=log)
		self.assertEqual(r.typed_commands(), [])
		self.assertEqual(tas_harness.run_problem(r), "")

	def test_killed_run_is_a_problem(self):
		r = tas_harness.RunResult(killed=True, log_text="")
		self.assertIn("killed", tas_harness.run_problem(r))

	def test_missing_test_file_is_named(self):
		log = "[tas_test] cannot open $app_data_root$\\tas_tests\\baseline.txt\r\n"
		r = tas_harness.RunResult(killed=True, log_text=log)
		problem = tas_harness.run_problem(r)
		self.assertIn("killed", problem)
		self.assertIn("[tas_test] cannot open $app_data_root$\\tas_tests\\baseline.txt", problem)

	def test_a_game_without_a_log_is_a_problem(self):
		r = tas_harness.RunResult(killed=False, log_text="", seconds=30.0, exit_code=0)
		self.assertIn("no log", tas_harness.run_problem(r))

	def test_a_game_that_ends_at_once_without_a_log_was_refused_by_the_engine(self):
		r = tas_harness.RunResult(killed=False, log_text="", seconds=0.4, exit_code=0)
		self.assertEqual(tas_harness.run_problem(r),
			"the engine refused to start: probably another instance is running (exit code 0)")


# The end of an engine log after the driver's last line: the level destroyed, the configuration
# written, the renderer gone (the shape of every ordinary end).
SHUTDOWN = "[tas_test] done\r\n- Destroying level\r\nConfig-file [_appdata_tas\\tas_test.ltx] saved successfully\r\nDestroying Direct3D...\r\nDeviceREF: 6\r\n"

# What xrDebug::backend logs for a fatal error (xrCore/xrDebugNew.cpp, gather_info), as the log has it.
FATAL = ("\r\nFATAL ERROR\r\n\r\n[error]Expression    : fatal error\r\n[error]Function      : mem_usage_impl\r\n"
	"[error]File          : xrCore\\memory_usage.cpp\r\n[error]Line          : 155\r\n[error]Description   : <no expression>\r\n"
	"[error]Arguments     : bad node in heap\r\n\r\nstack trace:\r\n\r\n")


class EndOfGameTest(unittest.TestCase):
	"""How the game ended is part of the run: an exit code other than 0 and the engine's error text are problems."""

	def test_a_crash_after_the_drivers_last_line_is_a_problem(self):
		r = tas_harness.RunResult(killed=False, log_text="[tas_test] start t (3 lines)\r\n[tas_test] done\r\n" + FATAL,
			seconds=20.0, exit_code=-1, log_copy="C:\\out\\logs\\some_1.log")
		problem = tas_harness.run_problem(r)
		self.assertIn("the game ended with exit code -1", problem)
		self.assertIn("FATAL ERROR", problem)
		self.assertIn("[error]Expression    : fatal error", problem)
		self.assertIn("C:\\out\\logs\\some_1.log", problem)

	def test_an_ordinary_end_is_no_problem(self):
		r = tas_harness.RunResult(killed=False, log_text="[tas_test] start t (3 lines)\r\n" + SHUTDOWN, seconds=20.0,
			exit_code=0, log_copy="C:\\out\\logs\\some_1.log")
		self.assertEqual(tas_harness.run_problem(r), "")

	def test_an_exit_code_alone_is_a_problem(self):
		# The log is complete through the shutdown; the process ended with -1 all the same (the
		# unsigned form Python reads on Windows).
		r = tas_harness.RunResult(killed=False, log_text="[tas_test] start t (3 lines)\r\n" + SHUTDOWN, seconds=20.0,
			exit_code=4294967295)
		self.assertEqual(tas_harness.run_problem(r), "the game ended with exit code 4294967295")

	def test_the_engines_error_text_alone_is_a_problem(self):
		r = tas_harness.RunResult(killed=False, log_text="[tas_test] start t (3 lines)\r\n[tas_test] done\r\n" + FATAL,
			seconds=20.0, exit_code=0)
		self.assertTrue(tas_harness.run_problem(r).startswith("the engine logged an error: FATAL ERROR"))

	def test_an_unhandled_exception_is_named_by_its_stack_trace_line(self):
		r = tas_harness.RunResult(killed=False, log_text="[tas_test] done\r\nstack trace:\r\n\r\n0023:0040A2B1 XR_3DA.exe\r\n",
			seconds=20.0, exit_code=3221225477)
		problem = tas_harness.run_problem(r)
		self.assertIn("the game ended with exit code 3221225477", problem)
		self.assertIn("the engine logged an error: stack trace:", problem)

	def test_a_crash_before_the_drivers_last_line_names_the_exit_code_and_the_error(self):
		r = tas_harness.RunResult(killed=False, log_text="[tas_test] start t (3 lines)\r\n" + FATAL, seconds=20.0, exit_code=-1)
		problem = tas_harness.run_problem(r)
		self.assertIn("no '[tas_test] done' line in the log", problem)
		self.assertIn("the game ended with exit code -1", problem)
		self.assertIn("FATAL ERROR", problem)

	def test_an_exit_hang_stays_exempt(self):
		# Ruling P1:79: the game logged its shutdown and then hung; the harness ended it (exit code 1).
		r = tas_harness.RunResult(killed=False, log_text="[tas_test] start t (3 lines)\r\n" + SHUTDOWN, seconds=40.0,
			exit_code=1, hang="exit", hang_file="C:\\out\\hangs\\some.txt")
		self.assertEqual(tas_harness.run_problem(r), "")

	def test_a_killed_game_is_not_judged_by_its_exit_code(self):
		r = tas_harness.RunResult(killed=True, log_text="[tas_test] start t (3 lines)\r\n", seconds=240.0, exit_code=1)
		self.assertEqual(tas_harness.run_problem(r), "the game was killed at the harness timeout, no '[tas_test] done' line in the log")

	def test_an_unknown_exit_code_is_no_problem(self):
		r = tas_harness.RunResult(killed=False, log_text="[tas_test] start t (3 lines)\r\n" + SHUTDOWN)
		self.assertEqual(tas_harness.run_problem(r), "")

	def test_a_refused_start_names_its_exit_code_once(self):
		r = tas_harness.RunResult(killed=False, log_text="", seconds=0.4, exit_code=1)
		self.assertEqual(tas_harness.run_problem(r),
			"the engine refused to start: probably another instance is running (exit code 1)")

	def test_a_start_hang_is_not_judged_by_its_exit_code(self):
		# The harness ended the game (exit code 1): the start hang is the one problem.
		r = tas_harness.RunResult(killed=False, log_text="", seconds=12.5, exit_code=1, hang="start",
			hang_file="C:\\out\\hangs\\some.txt")
		self.assertEqual(tas_harness.run_problem(r),
			"start hang: no log line 12.5 s after the start, stacks in C:\\out\\hangs\\some.txt")

	def test_an_exit_hang_that_ended_by_itself_is_judged_by_its_exit_code(self):
		# The game ended by itself while its stacks were written: the harness did not end it.
		r = tas_harness.RunResult(killed=False, log_text="[tas_test] start t (3 lines)\r\n" + SHUTDOWN, seconds=40.0,
			exit_code=4294967295, hang="exit", hang_file="C:\\out\\hangs\\some.txt", ended_itself=True)
		self.assertEqual(tas_harness.run_problem(r), "the game ended with exit code 4294967295")


class ForegroundTest(unittest.TestCase):
	def test_sampler_counts_the_games_own_process(self):
		owners = iter([7, 42, 42, 0, 42])
		sampler = tas_harness.ForegroundSampler(42, foreground_pid=lambda: next(owners))
		for _ in range(5):
			sampler.sample()
		self.assertEqual((sampler.samples, sampler.hits), (5, 3))

	def test_note_only_when_the_game_was_in_the_foreground(self):
		behind = tas_harness.RunResult(killed=False, log_text="", foreground_samples=60, foreground_hits=0)
		self.assertEqual(tas_harness.foreground_note("baseline", 2, behind), "")
		in_front = tas_harness.RunResult(killed=False, log_text="", foreground_samples=60, foreground_hits=4)
		self.assertEqual(tas_harness.foreground_note("baseline", 2, in_front),
			"NOTE baseline run 2: the test game was in the foreground in 4 of 60 samples")


class AppDataTest(HarnessTestCase):
	"""The private application data folder; the user's folder is only read."""

	def test_fsgame_points_into_the_game_root(self):
		text = tas_harness.fsgame_text(FSGAME, r"C:\Games\SHOC Copy", r"C:\Games\SHOC Copy\_appdata_tas")
		self.assertEqual(text, "$app_data_root$=true|false|$fs_root$|_appdata_tas\\\r\n$game_data$ = false| true| $fs_root$| gamedata\\\r\n")

	def test_fsgame_points_at_a_folder_elsewhere(self):
		text = tas_harness.fsgame_text(FSGAME, r"C:\Games\SHOC Copy", r"D:\tas data\lane b")
		self.assertEqual(text.splitlines()[0], "$app_data_root$=true|false|D:\\|tas data\\lane b\\")
		self.assertEqual(text.splitlines()[1], FSGAME.splitlines()[1])

	def test_fsgame_without_the_line_is_an_error(self):
		with self.assertRaises(ValueError):
			tas_harness.fsgame_text("$game_data$ = false| true| $fs_root$| gamedata\\\r\n", r"C:\g", r"C:\g\a")

	def test_user_ltx_is_copied_once_and_the_games_own_fsgame_stays(self):
		before = tree(self.user)
		tas_harness.prepare_appdata()
		self.assertEqual(read(os.path.join(self.appdata, "user.ltx")), read(os.path.join(self.user, "user.ltx")))
		self.assertEqual(read(os.path.join(self.game, "fsgame_tas.ltx")).splitlines()[0],
			"$app_data_root$=true|false|$fs_root$|_appdata_tas\\")
		self.assertEqual(read(os.path.join(self.game, "fsgame.ltx")), FSGAME)
		# From now on the private copy is the base: it is not replaced by the user's again.
		write(os.path.join(self.appdata, "user.ltx"), "the private configuration\r\n")
		tas_harness.prepare_appdata()
		self.assertEqual(read(os.path.join(self.appdata, "user.ltx")), "the private configuration\r\n")
		self.assertEqual(tree(self.user), before)

	def test_saves_come_from_the_private_folder_first_then_from_the_users(self):
		write(os.path.join(self.user, "savedgames", "start.sav"), "the user's save")
		write(os.path.join(self.user, "savedgames", "start.dds"), "the user's picture")
		before = tree(self.user)
		tas_harness.install_saves({"tas_test_one": "start"})
		saves = os.path.join(self.appdata, "savedgames")
		self.assertEqual(read(os.path.join(saves, "tas_test_one.sav")), "the user's save")
		self.assertEqual(read(os.path.join(saves, "tas_test_one.dds")), "the user's picture")
		write(os.path.join(saves, "start.sav"), "a private save of that name")
		tas_harness.install_saves({"tas_test_two": "start"})
		self.assertEqual(read(os.path.join(saves, "tas_test_two.sav")), "a private save of that name")
		self.assertFalse(os.path.exists(os.path.join(saves, "tas_test_two.dds")))
		tas_harness.cleanup()
		self.assertEqual(os.listdir(saves), ["start.sav"])
		self.assertEqual(tree(self.user), before)

	def test_a_test_save_needs_a_tas_test_name(self):
		write(os.path.join(self.user, "savedgames", "start.sav"), "the user's save")
		with self.assertRaises(ValueError):
			tas_harness.install_saves({"start_copy": "start"})
		with self.assertRaises(FileNotFoundError):
			tas_harness.install_saves({"tas_test_x": "no_such_save"})

	def test_test_file_goes_and_its_folder_with_it(self):
		tas_harness.install_test("some_test", "@log x\n")
		self.assertEqual(read(os.path.join(self.appdata, "tas_tests", "some_test.txt")), "@log x\n")
		tas_harness.cleanup()
		self.assertFalse(os.path.exists(os.path.join(self.appdata, "tas_tests")))

	def test_the_editors_path_caches_go_with_the_scripts_folder(self):
		tas_harness.install_appdata_script("mine.ltx", "x\n")
		scripts = os.path.join(self.appdata, "tas_scripts")
		write(os.path.join(scripts, "mine.ltx.path"), "cache")			# of an installed script
		write(os.path.join(scripts, "tas_test_base.ltx.path"), "cache")	# of a config-folder script
		write(os.path.join(scripts, "sub", "b.ltx.path"), "cache")
		tas_harness.cleanup()
		self.assertFalse(os.path.exists(scripts))

	def test_a_file_the_game_wrote_into_the_scripts_folder_stays(self):
		scripts = os.path.join(self.appdata, "tas_scripts")
		write(os.path.join(scripts, "own.ltx"), "x\n")
		write(os.path.join(scripts, "own.ltx.path"), "cache")
		tas_harness.cleanup()
		self.assertEqual(tree(scripts), {"own.ltx": "x\n"})


class InstallScriptsTest(HarnessTestCase):
	"""install_scripts() and cleanup() in the game copy's gamedata/config folder."""

	def setUp(self):
		super().setUp()
		self.source = os.path.join(self.dir.name, "test_script.ltx")
		self.other = os.path.join(self.dir.name, "other_script.ltx")
		write(self.source, "test script")
		write(self.other, "another test script")
		self.target = os.path.join(self.config, "main.ltx")

	def test_original_is_moved_aside_and_put_back(self):
		write(self.target, "the user's script")
		tas_harness.install_scripts({"main.ltx": self.source, os.path.join("sub", "other.ltx"): self.source})
		self.assertEqual(read(self.target), "test script")
		self.assertEqual(read(self.target + tas_harness.BACKUP_SUFFIX), "the user's script")
		self.assertTrue(os.path.isfile(os.path.join(self.config, "sub", "other.ltx")))
		tas_harness.cleanup()
		self.assertEqual(read(self.target), "the user's script")
		self.assertEqual(sorted(os.listdir(self.config)), ["main.ltx"])

	def test_second_install_of_a_name_keeps_the_original(self):
		write(self.target, "the user's script")
		tas_harness.install_scripts({"main.ltx": self.source})
		tas_harness.install_scripts({"main.ltx": self.other})
		self.assertEqual(read(self.target), "another test script")
		self.assertEqual(read(self.target + tas_harness.BACKUP_SUFFIX), "the user's script")
		tas_harness.cleanup()
		self.assertEqual(read(self.target), "the user's script")
		self.assertEqual(sorted(os.listdir(self.config)), ["main.ltx"])

	def test_second_install_without_an_original_leaves_nothing(self):
		tas_harness.install_scripts({"main.ltx": self.source})
		tas_harness.install_scripts({"main.ltx": self.other})
		tas_harness.cleanup()
		self.assertEqual(os.listdir(self.config), [])

	def test_failed_move_aside_leaves_the_original_alone(self):
		write(self.target, "the user's script")
		with mock.patch.object(tas_harness.os, "replace", side_effect=PermissionError("held open")):
			with self.assertRaises(PermissionError):
				tas_harness.install_scripts({"main.ltx": self.source})
		tas_harness.cleanup()
		self.assertEqual(read(self.target), "the user's script")
		self.assertEqual(sorted(os.listdir(self.config)), ["main.ltx"])

	def test_backup_of_an_interrupted_run_stays_the_original(self):
		write(self.target, "stale test script")
		write(self.target + tas_harness.BACKUP_SUFFIX, "the user's script")
		tas_harness.install_scripts({"main.ltx": self.source})
		self.assertEqual(read(self.target), "test script")
		tas_harness.cleanup()
		self.assertEqual(read(self.target), "the user's script")
		self.assertEqual(sorted(os.listdir(self.config)), ["main.ltx"])

	def test_cleanup_goes_on_after_an_error(self):
		second = os.path.join(self.config, "second.ltx")
		write(self.target, "the user's script")
		write(second, "the user's second script")
		tas_harness.install_test("some_test", "@log x\n")
		tas_harness.install_scripts({"main.ltx": self.source})
		tas_harness.install_scripts({"second.ltx": self.source})
		remove = os.remove

		def remove_but_not_the_second_script(path):
			# cleanup() starts with the script that was installed last.
			if path == second:
				raise PermissionError("held open")
			remove(path)

		with mock.patch.object(tas_harness.os, "remove", remove_but_not_the_second_script):
			with self.assertRaises(PermissionError):
				tas_harness.cleanup()
		self.assertEqual(read(self.target), "the user's script")
		self.assertEqual(read(second), "the user's second script")
		self.assertEqual(sorted(os.listdir(self.config)), ["main.ltx", "second.ltx"])
		self.assertFalse(os.path.exists(os.path.join(self.appdata, "tas_tests")))


class RecoveryCopiesTest(HarnessTestCase):
	"""A scenario does not inherit the recovery copies an earlier one left of the test scripts."""

	def test_recovery_copies_of_every_private_script_are_removed(self):
		scripts = os.path.join(self.appdata, "tas_scripts")
		# Every script in the private folder is one the harness installed (bar.ltx of browser_activate,
		# wizard_bar.ltx, tasjobpv.ltx, the job projects' scripts) or one the editor made in a test run.
		leftovers = ["tas_test_base.ltx.autosave", "tas_test_base.ltx.autosave.found", "tas_test_base.ltx.autosave.found2",
			"tas_test_base.ltx.autosave.found64", os.path.join("sub", "tas_test_place_bar.ltx.autosave"),
			"bar.ltx.autosave", "bar.ltx.autosave.found", "wizard_bar.ltx.autosave", "tasjobpv.ltx.autosave.found3",
			os.path.join("jobs", "job_one.ltx.autosave")]
		kept = ["tas_test_base.ltx", "tas_test_base.ltx.path", "bar.ltx", "tas_test_notes.txt.autosave",
			"bar.ltx.autosave.txt", os.path.join("sub", "tas_test_place_bar.ltx")]
		for name in leftovers + kept:
			write(os.path.join(scripts, name), "x\r\n")
		write(os.path.join(self.config, "tas_test_base.ltx.autosave"), "x\r\n")		# the game's config folder is not looked at
		removed = tas_harness.remove_recovery_copies()
		self.assertEqual(sorted(removed), sorted(os.path.join(scripts, name) for name in leftovers))
		self.assertEqual(sorted(tree(scripts)), sorted(kept))
		self.assertTrue(os.path.isfile(os.path.join(self.config, "tas_test_base.ltx.autosave")))

	def test_without_a_scripts_folder_nothing_happens(self):
		self.assertEqual(tas_harness.remove_recovery_copies(), [])
		self.assertFalse(os.path.exists(os.path.join(self.appdata, "tas_scripts")))


class MakeDirsTest(HarnessTestCase):
	def test_a_missing_root_is_an_error_and_not_an_endless_search(self):
		missing = [letter for letter in string.ascii_uppercase if not os.path.exists(letter + ":\\")]
		self.assertTrue(missing, "this test needs one unused drive letter")
		with self.assertRaises(FileNotFoundError):
			tas_harness.make_dirs(missing[-1] + ":\\tas\\tests")

	def test_created_levels_go_again(self):
		deep = os.path.join(self.dir.name, "a", "b", "c")
		tas_harness.make_dirs(deep)
		self.assertTrue(os.path.isdir(deep))
		tas_harness.cleanup()
		self.assertFalse(os.path.exists(os.path.join(self.dir.name, "a")))


class BinariesTest(HarnessTestCase):
	def test_only_binaries_the_game_copy_has_are_deployed(self):
		write(os.path.join(self.built, "xrGame.dll"), "new build")
		write(os.path.join(self.built, "xrTool.exe"), "not part of the game copy")
		write(os.path.join(self.built, "xrGame.pdb"), "symbols")
		write(os.path.join(self.game, "bin", "xrGame.dll"), "old")
		write(os.path.join(self.game, "bin", "d3d9.dll"), "DXVK")
		self.assertEqual(tas_harness.deploy_binaries(), ["xrGame.dll"])
		self.assertEqual(read(os.path.join(self.game, "bin", "xrGame.dll")), "new build")
		self.assertEqual(sorted(os.listdir(os.path.join(self.game, "bin"))), ["d3d9.dll", "xrGame.dll"])
		self.assertEqual(tas_harness.deploy_binaries(), [])

	def test_a_build_during_a_scenario_is_noticed(self):
		write(os.path.join(self.built, "XR_3DA.exe"), "build one")
		write(os.path.join(self.built, "xrGame.dll"), "build one")
		write(os.path.join(self.built, "notes.txt"), "not a binary")
		self.assertEqual(tas_harness.binaries_changed(), [])		# nothing deployed yet: nothing to compare with
		tas_harness.prepare_binaries()
		self.assertEqual(tas_harness.binaries_changed(), [])
		write(os.path.join(self.built, "xrGame.dll"), "build two, longer")
		write(os.path.join(self.built, "xrCore.dll"), "new file")
		write(os.path.join(self.built, "notes.txt"), "still not a binary")
		self.assertEqual(tas_harness.binaries_changed(), ["xrCore.dll", "xrGame.dll"])

	def test_a_run_refuses_to_start_on_changed_binaries(self):
		write(os.path.join(self.built, "xrGame.dll"), "build one")
		tas_harness.prepare_binaries()
		write(os.path.join(self.built, "xrGame.dll"), "build two, longer")
		with mock.patch.object(tas_harness.subprocess, "Popen", side_effect=AssertionError("the game must not start")):
			with self.assertRaises(RuntimeError) as raised:
				tas_harness.run_game()
		self.assertIn("binaries/Release changed", str(raised.exception))


class SingleInstanceTest(HarnessTestCase):
	def test_only_games_of_this_game_copy_count(self):
		root = r"C:\Users\x\dev\SHOC 10000 SRM"
		paths = [
			r"C:\Program Files (x86)\SPEEDRUN SHOC\bin\XR_3DA.exe",		# the user's own game
			r"C:\Users\x\dev\SHOC 10000 SRM B\bin\XR_3DA.exe",			# the other checkout's game copy
			r"c:\users\x\dev\shoc 10000 srm\BIN\xr_3da.exe",			# this copy, written another way
			"C:/Users/x/dev/SHOC 10000 SRM/bin/XR_3DA.exe",
			"",
			None,
		]
		self.assertEqual(tas_harness.own_games(paths, root), paths[2:4])
		self.assertEqual(tas_harness.own_games(paths[:2], root), [])
		self.assertEqual(tas_harness.own_games([], root), [])

	def test_lock_is_exclusive_and_goes_with_its_holder(self):
		path = os.path.join(self.appdata, "tas_test.lock")
		first, second = tas_harness.InvocationLock(path), tas_harness.InvocationLock(path)
		self.assertTrue(first.acquire())
		self.assertFalse(second.acquire())
		self.assertIn("pid %d" % os.getpid(), read(path))
		first.release()
		self.assertFalse(os.path.exists(path))
		self.assertTrue(second.acquire())
		second.release()

	def first_invocation_on_disk(self):
		"""What a harness invocation has on disk while its game runs."""
		write(os.path.join(self.appdata, "tas_tests", "baseline.txt"), "the first invocation's test")
		write(os.path.join(self.appdata, "tas_test.ltx"), "the first invocation's configuration")
		write(os.path.join(self.appdata, "savedgames", "tas_test_cnpp.sav"), "the first invocation's save")
		write(os.path.join(self.appdata, "logs", "tas_trace_base_full.txt"), "the first invocation's trace")
		write(os.path.join(self.config, "main.ltx"), "the first invocation's script")
		write(os.path.join(self.user, "savedgames", "cnpptower.sav"), "the user's save")
		return tree(self.dir.name)

	def test_refused_because_a_game_runs_touches_nothing(self):
		before = self.first_invocation_on_disk()
		self.game_running = True
		self.assertEqual(tas_harness.main(["baseline"]), 3)
		self.assertEqual(tree(self.dir.name), before)

	def test_refused_because_another_invocation_runs_touches_nothing(self):
		before = self.first_invocation_on_disk()
		other = tas_harness.InvocationLock(tas_harness.lock_path())
		self.assertTrue(other.acquire())
		try:
			self.assertEqual(tas_harness.main(["baseline"]), 3)
			held = dict(before)
			held[os.path.relpath(tas_harness.lock_path(), self.dir.name)] = "pid %d\r\n" % os.getpid()
			self.assertEqual(tree(self.dir.name), held)
		finally:
			other.release()

	def test_a_game_of_this_instance_name_is_a_refusal(self):
		with mock.patch.object(tas_harness, "instance_mutex_exists", lambda: True):
			reason = tas_harness.game_refusal()
			self.assertIn("STALKER-SoC-unit", reason)
			before = self.first_invocation_on_disk()
			self.assertEqual(tas_harness.main(["baseline"]), 3)
			self.assertEqual(tree(self.dir.name), before)

	def test_the_lock_is_in_the_game_copy(self):
		self.assertEqual(tas_harness.lock_path(), os.path.join(self.game, "tas_test.lock"))

	def test_a_data_folder_inside_the_users_is_refused(self):
		before = self.first_invocation_on_disk()
		for folder in (self.user, self.user.upper(), os.path.join(self.user, "sub")):
			with mock.patch.object(tas_harness, "APPDATA", folder):
				self.assertEqual(tas_harness.main(["baseline"]), 2)
		self.assertEqual(tree(self.dir.name), before)
		self.assertFalse(tas_harness.inside_folder(self.user + "_other", self.user))

	def test_a_game_started_by_a_person_stops_the_next_run(self):
		self.game_running = True
		with mock.patch.object(tas_harness.subprocess, "Popen", side_effect=AssertionError("the game must not start")):
			with self.assertRaises(RuntimeError) as raised:
				tas_harness.run_game()
		self.assertIn(os.path.join(self.game, "bin", "XR_3DA.exe"), str(raised.exception))


COMPLETE_LOG = "[tas_test] start t (3 lines)\r\n[tas_test] done\r\nDestroying Direct3D...\r\nDeviceREF: 1\r\n"


class FakeGame:
	"""Stands in for the game's process: writes log texts at given seconds after its start,
	exits by itself after exit_after seconds (never when None), and stops when killed."""

	def __init__(self, log_path, logs=(), exit_after=None, exit_code=0):
		self.pid = 4242
		self.returncode = None
		self.log_path = log_path
		self.logs = list(logs)
		self.exit_after = exit_after
		self.exit_code = exit_code
		self.started = None		# set at the first poll(): its seconds count from the harness's start of it, not from its making
		self.killed = False

	def poll(self):
		if self.started is None:	# a retry's second game is made before the first one hangs
			self.started = tas_harness.time.time()
		elapsed = tas_harness.time.time() - self.started
		while self.logs and self.logs[0][0] <= elapsed:
			write(self.log_path, self.logs.pop(0)[1])
		if self.returncode is None and self.exit_after is not None and elapsed >= self.exit_after:
			self.returncode = self.exit_code
		return self.returncode

	def kill(self):
		self.killed = True
		self.returncode = 1

	def wait(self, timeout=None):
		return self.returncode


class RunGameTest(HarnessTestCase):
	"""run_game() with the game's process and the debugger replaced: the two hangs."""

	def setUp(self):
		super().setUp()
		self.log_path = os.path.join(self.appdata, "logs", "xray_%s.log" % os.environ.get("USERNAME", ""))
		self.cdb = os.path.join(self.dir.name, "cdb.exe")
		write(self.cdb, "")
		self.cdb_calls = []
		self.timing = [mock.patch.object(tas_harness, name, value) for name, value in (
			("START_HANG_S", 0.4), ("EXIT_HANG_S", 0.4), ("POLL_S", 0.02), ("CDB_EXE", self.cdb))]
		for patch in self.timing:
			patch.start()

	def tearDown(self):
		for patch in self.timing:
			patch.stop()
		del tas_harness._hangs[:]
		super().tearDown()

	def cdb_run(self, command, **arguments):
		self.cdb_calls.append((command, arguments))
		return types.SimpleNamespace(returncode=0, stdout="   0  Id: 1.2 Suspend: 1\nntdll!NtWaitForSingleObject+0xc\n",
			stderr="")

	def run_game(self, *games, timeout_s=30):
		games = iter(games)
		with mock.patch.object(tas_harness.subprocess, "Popen", lambda command, cwd: next(games)), \
				mock.patch.object(tas_harness.subprocess, "run", self.cdb_run):
			return tas_harness.run_game(timeout_s)

	def test_a_normal_run_is_no_hang(self):
		game = FakeGame(self.log_path, [(0.05, COMPLETE_LOG)], exit_after=0.2)
		result = self.run_game(game)
		self.assertEqual((result.hang, result.killed, game.killed, self.cdb_calls), (None, False, False, []))
		self.assertEqual(result.lines("DeviceREF"), ["DeviceREF: 1"])

	def test_on_line_acts_once_while_the_game_runs(self):
		# The harness acts from outside at a line of the log: once, while the game still runs.
		marked = "[tas_test] start t (3 lines)\r\n[tas_test] mark\r\n"
		game = FakeGame(self.log_path, [(0.05, marked), (0.3, marked + "[tas_test] done\r\nDestroying Direct3D...\r\nDeviceREF: 1\r\n")],
			exit_after=0.5)
		calls = []
		with mock.patch.object(tas_harness.subprocess, "Popen", lambda command, cwd: game), \
				mock.patch.object(tas_harness.subprocess, "run", self.cdb_run):
			result = tas_harness.run_game(30, on_line={"[tas_test] mark": lambda: calls.append(game.returncode),
				"[tas_test] never": lambda: calls.append("never")})
		self.assertEqual(calls, [None])
		self.assertEqual((result.hang, result.killed, game.killed), (None, False, False))

	def test_exit_hang_dumps_the_stacks_ends_the_game_and_keeps_the_log(self):
		game = FakeGame(self.log_path, [(0.05, "[tas_test] start t (3 lines)\r\n"), (0.1, COMPLETE_LOG)])
		result = self.run_game(game)
		self.assertTrue(game.killed)
		self.assertEqual((result.hang, result.killed), ("exit", False))
		self.assertEqual(tas_harness.run_problem(result), "")
		self.assertEqual(result.log_text, COMPLETE_LOG)
		command, arguments = self.cdb_calls[0]
		self.assertEqual(command[:4], [self.cdb, "-pv", "-p", "4242"])
		self.assertEqual(command[-2:], ["-c", "~*kv 40; q"])
		self.assertEqual(arguments["timeout"], 60)
		self.assertTrue(result.hang_file.startswith(os.path.join(self.out, "hangs", "manual_")))
		self.assertIn("ntdll!NtWaitForSingleObject", read(result.hang_file))
		self.assertEqual(tas_harness._hangs, [("exit", result.hang_file)])

	def test_an_exit_hang_that_ends_by_itself_during_the_dump_is_judged_by_its_exit_code(self):
		game = FakeGame(self.log_path, [(0.05, "[tas_test] start t (3 lines)\r\n"), (0.1, COMPLETE_LOG)], exit_code=4294967295)

		def cdb_run(command, **arguments):
			game.returncode = game.exit_code		# a crash while cdb looks
			return self.cdb_run(command, **arguments)

		with mock.patch.object(tas_harness.subprocess, "Popen", lambda command, cwd: game), \
				mock.patch.object(tas_harness.subprocess, "run", cdb_run):
			result = tas_harness.run_game(30)
		self.assertFalse(game.killed)
		self.assertEqual((result.hang, result.exit_code), ("exit", 4294967295))
		self.assertEqual(tas_harness.run_problem(result), "the game ended with exit code 4294967295")

	def test_an_exit_hang_that_ends_by_itself_with_0_is_no_problem(self):
		game = FakeGame(self.log_path, [(0.05, "[tas_test] start t (3 lines)\r\n"), (0.1, COMPLETE_LOG)], exit_code=0)

		def cdb_run(command, **arguments):
			game.returncode = game.exit_code
			return self.cdb_run(command, **arguments)

		with mock.patch.object(tas_harness.subprocess, "Popen", lambda command, cwd: game), \
				mock.patch.object(tas_harness.subprocess, "run", cdb_run):
			result = tas_harness.run_game(30)
		self.assertEqual((result.hang, game.killed, tas_harness.run_problem(result)), ("exit", False, ""))

	def exit_hang_with_frame(self, frame):
		"""An exit hang whose stacks file holds the one frame line frame."""
		del tas_harness._hangs[:]
		game = FakeGame(self.log_path, [(0.05, "[tas_test] start t (3 lines)\r\n"), (0.1, COMPLETE_LOG)])

		def cdb_run(command, **arguments):
			return types.SimpleNamespace(returncode=0, stdout="   0  Id: 1.2 Suspend: 1\n%s\n" % frame, stderr="")

		with mock.patch.object(tas_harness.subprocess, "Popen", lambda command, cwd: game), \
				mock.patch.object(tas_harness.subprocess, "run", cdb_run):
			result = tas_harness.run_game(30)
		self.assertEqual(result.hang, "exit")
		return result

	def test_an_exit_hang_in_an_error_report_is_a_problem(self):
		# A crash that keeps the process alive after the log is closed (a Windows error report, a
		# message box) looks like an exit hang; its stacks tell it apart. cdb writes the system's
		# module names in either case.
		for frame, name in (("ntdll!KiUserExceptionDispatcher+0xf", "KiUserExceptionDispatcher"),
				("KERNELBASE!UnhandledExceptionFilter+0x1e2", "UnhandledExceptionFilter"),
				("kernel32!WerpReportFault+0x7a", "WerpReportFault"), ("user32!MessageBoxTimeoutW+0x1a2", "user32!MessageBox"),
				("USER32!MessageBoxW+0x45", "user32!MessageBox")):
			result = self.exit_hang_with_frame(frame)
			self.assertEqual(tas_harness.run_problem(result), "the game hung at its exit in an error report or a crash"
				" (%s in the stacks %s)" % (name, result.hang_file))

	def test_an_exit_hang_in_the_games_own_message_box_class_is_exempt(self):
		# The engine's UI classes CUIMessageBox and CUIMessageBoxEx (held by the main menu) appear in
		# the stacks of a slow teardown under the build's symbols: only the system's dialog counts.
		for frame in ("xrGame!CUIMessageBoxEx::~CUIMessageBoxEx+0x12", "xrGame!CUIMessageBox::Init+0x3c"):
			result = self.exit_hang_with_frame(frame)
			self.assertEqual(tas_harness.run_problem(result), "")

	def test_a_crash_at_the_end_is_named_with_the_logs_copy(self):
		game = FakeGame(self.log_path, [(0.05, "[tas_test] start t (3 lines)\r\n[tas_test] done\r\n" + FATAL)], exit_after=0.2,
			exit_code=4294967295)
		result = self.run_game(game)
		copy = os.path.join(self.out, "logs", "manual_1.log")
		self.assertEqual((result.hang, result.killed, result.exit_code, result.log_copy), (None, False, 4294967295, copy))
		problem = tas_harness.run_problem(result)
		self.assertIn("the game ended with exit code 4294967295", problem)
		self.assertIn("the engine logged an error: FATAL ERROR; [error]Expression    : fatal error (log %s)" % copy, problem)

	def test_a_game_killed_at_the_timeout_leaves_its_stacks(self):
		# A hang in the middle of a run (H1-M1): the stacks are written before the game is ended.
		game = FakeGame(self.log_path, [(0.05, "[tas_test] start t (3 lines)\r\n")])
		result = self.run_game(game, timeout_s=0.5)
		self.assertTrue(game.killed)
		self.assertEqual((result.killed, result.hang, len(self.cdb_calls)), (True, None, 1))
		self.assertTrue(result.hang_file.startswith(os.path.join(self.out, "hangs", "manual_")))
		self.assertIn("timeout hang: manual run 1", read(result.hang_file))
		self.assertTrue(tas_harness.run_problem(result).startswith(
			"the game was killed at the harness timeout, stacks in %s" % result.hang_file))

	def test_a_game_copy_taken_during_the_slot_wait_refuses_the_start(self):
		# H1-M4: the copy is asked again once the slot is taken; the slot is given back.
		released = []

		def acquire(instance, note):
			self.game_running = True		# a game was started by hand while the harness waited
			return "slot"

		game = FakeGame(self.log_path, [(0.05, COMPLETE_LOG)], exit_after=0.2)
		slot = types.SimpleNamespace(acquire=acquire, release=released.append, tie_to_harness=lambda process: True)
		with mock.patch.object(tas_harness, "tas_game_slot", slot):
			with self.assertRaisesRegex(RuntimeError, "a game is running from"):
				self.run_game(game)
		self.assertEqual(released, ["slot"])
		self.assertFalse(game.killed)

	def test_exit_hang_waits_for_the_engines_shutdown(self):
		# The driver's last line alone is not the end: the engine may still shut down.
		game = FakeGame(self.log_path, [(0.05, "[tas_test] start t (3 lines)\r\n[tas_test] done\r\n")], exit_after=1.2)
		result = self.run_game(game)
		self.assertEqual((result.hang, game.killed, self.cdb_calls), (None, False, []))

	def test_start_hang_is_retried_and_fails_only_when_every_start_hangs(self):
		games = [FakeGame(self.log_path) for _ in range(3)]
		result = self.run_game(*games)
		self.assertTrue(all(game.killed for game in games))
		self.assertEqual(result.hang, "start")
		self.assertRegex(tas_harness.run_problem(result),
			r"^start hang: no log line 0\.[4-9] s after the start, stacks in ")
		self.assertTrue(tas_harness.run_problem(result).endswith(result.hang_file))
		self.assertEqual(len(self.cdb_calls), 3)
		self.assertEqual([kind for kind, _ in tas_harness._hangs], ["start-retried", "start-retried", "start"])
		self.assertEqual([hang for _, hang in tas_harness._starts], ["start-retried", "start-retried", "start"])
		self.assertRegex(tas_harness.game_seconds_line(tas_harness._starts),
			r"^game seconds: [0-9.]+ starts 3 \([0-9.]+ start-hang-retried, [0-9.]+ start-hang-retried, [0-9.]+ start-hang\)$")

	def test_a_silent_start_without_processor_time_hangs_long_before_the_fallback(self):
		games = [FakeGame(self.log_path), FakeGame(self.log_path, [(0.05, COMPLETE_LOG)], exit_after=0.2)]
		with mock.patch.object(tas_harness, "START_HANG_S", 30), mock.patch.object(tas_harness, "START_CPU_CHECK_S", 0.2), \
				mock.patch.object(tas_harness, "process_cpu_seconds", lambda process: 0.1):
			result = self.run_game(*games)
		self.assertTrue(games[0].killed)
		self.assertEqual((result.hang, tas_harness.run_problem(result)), (None, ""))
		self.assertEqual([kind for kind, _ in tas_harness._hangs], ["start-retried"])
		self.assertLess(tas_harness._starts[0][0], 5)

	def test_a_silent_start_that_uses_the_processor_is_no_hang(self):
		game = FakeGame(self.log_path, [(0.5, COMPLETE_LOG)], exit_after=0.7)
		with mock.patch.object(tas_harness, "START_HANG_S", 30), mock.patch.object(tas_harness, "START_CPU_CHECK_S", 0.1), \
				mock.patch.object(tas_harness, "process_cpu_seconds", lambda process: 3.0):
			result = self.run_game(game)
		self.assertEqual((result.hang, game.killed, self.cdb_calls), (None, False, []))

	def test_unreadable_processor_time_leaves_only_the_fallback(self):
		game = FakeGame(self.log_path, [(0.5, COMPLETE_LOG)], exit_after=0.7)
		with mock.patch.object(tas_harness, "START_HANG_S", 30), mock.patch.object(tas_harness, "START_CPU_CHECK_S", 0.1), \
				mock.patch.object(tas_harness, "process_cpu_seconds", lambda process: None):
			result = self.run_game(game)
		self.assertEqual((result.hang, game.killed, self.cdb_calls), (None, False, []))

	def test_start_hang_seen(self):
		with mock.patch.object(tas_harness, "START_HANG_S", 60), mock.patch.object(tas_harness, "START_CPU_CHECK_S", 12), \
				mock.patch.object(tas_harness, "START_CPU_MIN_S", 0.5):
			seen = tas_harness.start_hang_seen
			self.assertFalse(seen(11.9, 0.0, False))		# too young for the processor rule
			self.assertTrue(seen(12.0, 0.0, False))
			self.assertTrue(seen(12.0, 0.49, False))
			self.assertFalse(seen(12.0, 0.5, False))
			self.assertFalse(seen(30.0, 4.0, False))
			self.assertFalse(seen(59.9, None, False))		# None never decides
			self.assertTrue(seen(60.0, None, False))		# the fallback
			self.assertTrue(seen(60.0, 9.0, False))
			self.assertFalse(seen(12.0, 0.0, True))		# log text: no start hang
			self.assertFalse(seen(600.0, None, True))

	def test_process_cpu_seconds_of_this_process_and_of_a_stand_in(self):
		self.assertIsNone(tas_harness.process_cpu_seconds(types.SimpleNamespace()))
		import subprocess
		import sys
		child = subprocess.Popen([sys.executable, "-c", "sum(range(3000000))"])
		try:
			child.wait()
			cpu = tas_harness.process_cpu_seconds(child)
		finally:
			child.wait()
		self.assertIsNotNone(cpu)
		self.assertGreater(cpu, 0.0)

	def test_cpu_profile_text(self):
		self.assertEqual(tas_harness.cpu_profile_text([(4, 2.5), (8, None)], 1.53),
			"cpu 4 s 2.50 8 s n/a, first log text 1.5 s")
		self.assertEqual(tas_harness.cpu_profile_text([], None), "cpu -, first log text none")

	def test_a_retry_after_a_start_hang_can_succeed(self):
		first, second = FakeGame(self.log_path), FakeGame(self.log_path, [(0.05, COMPLETE_LOG)], exit_after=0.2)
		result = self.run_game(first, second)
		self.assertTrue(first.killed)
		self.assertEqual((result.hang, result.killed, tas_harness.run_problem(result)), (None, False, ""))
		self.assertEqual([kind for kind, _ in tas_harness._hangs], ["start-retried"])

	def test_retried_start_hangs_get_warn_lines_and_the_summary_counts_them(self):
		games = iter([FakeGame(self.log_path), FakeGame(self.log_path, [(0.05, COMPLETE_LOG)], exit_after=0.2),
			FakeGame(self.log_path, [(0.05, COMPLETE_LOG)], exit_after=0.2)])
		module = types.SimpleNamespace(run=lambda h, options: [(h.run_game(30).hang is None, "run ok")])
		out = io.StringIO()
		with mock.patch.object(tas_harness.subprocess, "Popen", lambda command, cwd: next(games)), \
				mock.patch.object(tas_harness.subprocess, "run", self.cdb_run), contextlib.redirect_stdout(out):
			hangs = []
			passed = tas_harness.run_scenario("hung", module, types.SimpleNamespace(repeat=2), hangs)
		lines = out.getvalue().splitlines()
		self.assertRegex(lines[-1], r"^game seconds: [0-9.]+ starts 3 \([0-9.]+ start-hang-retried, [0-9.]+, [0-9.]+\)$")
		self.assertEqual(sum(1 for line in lines if line.startswith("game seconds")), 1)
		lines = without_costs(lines)
		self.assertTrue(passed)
		self.assertEqual(lines[0], "PASS run ok")
		self.assertTrue(lines[1].startswith("WARN start hang, retried (stacks in " + os.path.join(self.out, "hangs", "hung_")),
			lines[1])
		self.assertEqual(lines[2:], ["PASS run ok", "PASS hung repeat 2 (1 start hang)"])
		self.assertEqual([kind for kind, _ in hangs], ["start-retried"])

	def test_an_empty_read_in_the_middle_of_a_run_is_no_start_hang(self):
		# The engine rewrites its whole log at every flush, so a look can find the file empty.
		game = FakeGame(self.log_path, [(0.05, "[tas_test] start t (3 lines)\r\n"), (0.1, ""), (0.7, COMPLETE_LOG)],
			exit_after=0.9)
		result = self.run_game(game)
		self.assertEqual((result.hang, result.killed, game.killed, self.cdb_calls), (None, False, False, []))
		self.assertEqual(result.log_text, COMPLETE_LOG)

	def test_only_the_engine_log_is_removed_before_a_start(self):
		other = os.path.join(self.appdata, "logs", "xray_someone_else.log")
		write(self.log_path, COMPLETE_LOG)
		write(other, "not the harness's\r\n")
		self.run_game(FakeGame(self.log_path, [(0.05, COMPLETE_LOG)], exit_after=0.2))
		self.assertEqual(read(other), "not the harness's\r\n")
		os.remove(self.log_path)
		self.run_game(FakeGame(self.log_path, [(0.05, COMPLETE_LOG)], exit_after=0.2))
		self.assertEqual(read(other), "not the harness's\r\n")

	def test_the_log_of_the_previous_run_is_not_taken_for_this_ones(self):
		write(self.log_path, COMPLETE_LOG)
		result = self.run_game(*[FakeGame(self.log_path) for _ in range(3)])
		self.assertEqual((result.hang, result.log_text), ("start", ""))

	def test_a_missing_debugger_is_written_into_the_file(self):
		with mock.patch.object(tas_harness, "CDB_EXE", os.path.join(self.dir.name, "no_cdb.exe")):
			result = self.run_game(*[FakeGame(self.log_path) for _ in range(3)])
		self.assertEqual(self.cdb_calls, [])
		self.assertIn("cdb is missing", read(result.hang_file))

	def test_the_timeout_still_kills_a_game_that_logs_but_never_ends(self):
		game = FakeGame(self.log_path, [(0.05, "[tas_test] start t (3 lines)\r\n")])
		result = self.run_game(game, timeout_s=0.6)
		self.assertEqual((result.killed, result.hang, game.killed), (True, None, True))

	def test_exit_hangs_get_a_warn_line_and_the_summary_counts_them(self):
		game_logs = [(0.05, COMPLETE_LOG)]
		games = iter([FakeGame(self.log_path, game_logs), FakeGame(self.log_path, list(game_logs), exit_after=0.2)])
		module = types.SimpleNamespace(run=lambda h, options: [(h.run_game(30).hang is None, "run ok")])
		out = io.StringIO()
		with mock.patch.object(tas_harness.subprocess, "Popen", lambda command, cwd: next(games)), \
				mock.patch.object(tas_harness.subprocess, "run", self.cdb_run), contextlib.redirect_stdout(out):
			hangs = []
			passed = tas_harness.run_scenario("hung", module, types.SimpleNamespace(repeat=2), hangs)
		lines = out.getvalue().splitlines()
		self.assertRegex(lines[-1], r"^game seconds: [0-9.]+ starts 2 \([0-9.]+ exit-hang, [0-9.]+\)$")
		lines = without_costs(lines)
		self.assertFalse(passed)
		self.assertEqual(lines[0], "FAIL run ok")
		self.assertTrue(lines[1].startswith("WARN exit hang, stacks in " + os.path.join(self.out, "hangs", "hung_")), lines[1])
		self.assertEqual(lines[2:], ["PASS run ok", "FAIL hung repeat 2 (1 exit hang)"])
		self.assertEqual([kind for kind, _ in hangs], ["exit"])

	def test_game_seconds_line(self):
		self.assertEqual(tas_harness.game_seconds_line([(12.34, None)]), "game seconds: 12.3 starts 1 (12.3)")
		self.assertEqual(tas_harness.game_seconds_line([(30.0, "start-retried"), (20.04, None), (5.0, "exit")]),
			"game seconds: 55.0 starts 3 (30.0 start-hang-retried, 20.0, 5.0 exit-hang)")
		self.assertEqual(tas_harness.game_seconds_line([(12.0, "start")]), "game seconds: 12.0 starts 1 (12.0 start-hang)")
		self.assertEqual(tas_harness.game_seconds_line([]), "game seconds: 0.0 starts 0 ()")
		for mark in tas_harness.START_MARKS.values():
			self.assertNotIn(",", mark)

	def test_game_seconds_table_is_sorted_by_total(self):
		self.assertEqual(tas_harness.game_seconds_table([("short", [(5.0, None)]), ("long", [(30.0, "start-retried"),
			(20.0, None)])]), ["game seconds by scenario (total, hung, starts, scenario):",
			"      50.0      30.0    2  long", "       5.0       0.0    1  short", "      55.0      30.0    3  total"])

	def test_hang_summary(self):
		self.assertEqual(tas_harness.hang_summary([]), "")
		self.assertEqual(tas_harness.hang_summary([("exit", "a"), ("start", "b"), ("exit", "c")]),
			" (2 exit hangs, 1 start hang)")
		self.assertEqual(tas_harness.hang_summary([("start-retried", "a"), ("start", "b")]), " (2 start hangs)")

	def test_trace_records_come_from_the_closing_line(self):
		path = os.path.join(self.dir.name, "trace.txt")
		write(path, "# tas_trace v1\r\n1 2 3\r\n# end records=2002 hash=749918FF\r\n")
		self.assertEqual(tas_harness.trace_records(path), 2002)
		write(path, "# tas_trace v1\r\n1 2 3\r\n")
		self.assertIsNone(tas_harness.trace_records(path))
		self.assertIsNone(tas_harness.trace_records(os.path.join(self.dir.name, "none.txt")))


def finished_run(scripts=3, extra=""):
	log = "[tas_test] start x (22 lines)\r\n" + "[tas_replayer] script finished\r\n" * scripts + extra + "[tas_test] done\r\n"
	return tas_harness.RunResult(killed=False, log_text=log)


class ReloadChecksTest(HarnessTestCase):
	"""reload_checks() with the game and the compare tool replaced."""

	TRACES = ("t_full", "t_quick1", "t_quick2")

	def checks(self, compare, runs=None, finished_line="[tas_replayer] script finished"):
		runs = iter(runs or [finished_run(), finished_run()])
		self.compared = []

		def compare_traces(a, b):
			self.compared.append((a, b))
			return compare(a, b)

		with mock.patch.object(tas_harness, "run_game", lambda: next(runs)), \
				mock.patch.object(tas_harness, "write_config", lambda overrides, autotest: None), \
				mock.patch.object(tas_harness, "keep_trace", lambda name, label: "%s:%s" % (label, name)), \
				mock.patch.object(tas_harness, "compare_traces", compare_traces):
			return tas_harness.reload_checks("p ", "lab", "some_test", {}, self.TRACES, finished_line=finished_line)

	def test_four_checks_and_which_trace_against_which(self):
		checks = self.checks(lambda a, b: (0, "identical: 522 records"))
		self.assertEqual(checks, [
			(True, "p full(run1) == quick1(run1)"),
			(True, "p quick1(run1) == quick2(run1)"),
			(True, "p full(run1) == full(run2)"),
			(True, "p driver finished without timeout")])
		self.assertEqual(self.compared, [
			("lab_run1:t_full", "lab_run1:t_quick1"),
			("lab_run1:t_quick1", "lab_run1:t_quick2"),
			("lab_run1:t_full", "lab_run2:t_full")])

	def test_a_difference_carries_the_line_of_the_compare_tool(self):
		line = "first divergence at record 2 (line 12), field vel.z: BB21D1C0 vs BD986FCE"
		checks = self.checks(lambda a, b: (1, line) if b.endswith("run1:t_quick2") else (0, "identical: 522 records"))
		self.assertEqual([ok for ok, _ in checks], [True, False, True, True])
		self.assertEqual(checks[1][1], "p quick1(run1) == quick2(run1): " + line)

	def test_traces_without_a_record_do_not_pass(self):
		checks = self.checks(lambda a, b: (0, "identical: 0 records"))
		self.assertEqual([ok for ok, _ in checks], [False, False, False, True])
		self.assertIn("identical: 0 records", checks[0][1])

	def test_every_script_has_to_finish(self):
		checks = self.checks(lambda a, b: (0, "identical: 522 records"), [finished_run(), finished_run(scripts=2)])
		self.assertEqual([ok for ok, _ in checks], [True, True, True, False])
		self.assertEqual(checks[3][1], "p driver finished without timeout: run2: 2 of 3 scripts finished")

	def test_without_a_finished_line_the_scripts_are_not_counted(self):
		checks = self.checks(lambda a, b: (0, "identical: 522 records"), [finished_run(scripts=0), finished_run(scripts=0)],
			finished_line=None)
		self.assertEqual(checks[3], (True, "p driver finished without timeout"))

	def test_a_disturbed_run_fails_the_fourth_check(self):
		checks = self.checks(lambda a, b: (0, "identical: 522 records"), [finished_run(extra="~ load x\r\n"), finished_run()])
		self.assertFalse(checks[3][0])
		self.assertIn("run1: typed into the game's console during the run: load x", checks[3][1])


SCENARIO = """NAME = %(name)r
%(order)s
def run(h, options):
	h.calls.append((NAME, options.early, options.record))
	%(body)s
"""


class ScenarioTest(HarnessTestCase):
	"""Discovery of the scenario modules and the command line, with made-up scenarios."""

	def setUp(self):
		super().setUp()
		self.scenarios = os.path.join(self.dir.name, "scenarios")
		os.makedirs(self.scenarios)
		write(os.path.join(self.scenarios, "__init__.py"), "")
		self.patch_scenarios = mock.patch.object(tas_harness, "SCENARIOS_DIR", self.scenarios)
		self.patch_scenarios.start()
		tas_harness.calls = []

	def tearDown(self):
		self.patch_scenarios.stop()
		del tas_harness.calls
		super().tearDown()

	def scenario(self, file_name, name, order=None, body="return [(True, NAME + ' ok')]"):
		write(os.path.join(self.scenarios, file_name + ".py"), SCENARIO % {
			"name": name, "order": "" if order is None else "ORDER = %d" % order, "body": body})

	def run_main(self, *argv):
		out = io.StringIO()
		with contextlib.redirect_stdout(out):
			code = tas_harness.main(list(argv))
		return code, without_costs(out.getvalue().splitlines())

	def test_modules_with_a_name_and_run_are_scenarios_in_order(self):
		self.scenario("a_file", "a_runs_second", order=20)
		self.scenario("b_file", "z_runs_first", order=10)
		self.scenario("c_file", "m_without_order")
		self.scenario("d_file", "b_without_order")
		write(os.path.join(self.scenarios, "helper.py"), "VALUE = 1\n")
		scenarios = tas_harness.discover_scenarios(self.scenarios)
		self.assertEqual(sorted(scenarios), ["a_runs_second", "b_without_order", "m_without_order", "z_runs_first"])
		self.assertEqual(tas_harness.scenario_order(scenarios),
			["z_runs_first", "a_runs_second", "b_without_order", "m_without_order"])

	def test_all_runs_every_scenario_and_ends_with_a_summary(self):
		self.scenario("a_file", "a_runs_second", order=20)
		self.scenario("b_file", "z_runs_first", order=10)
		code, lines = self.run_main("all")
		self.assertEqual((code, lines), (0, ["PASS z_runs_first ok", "PASS a_runs_second ok", "ALL PASS 2"]))
		self.assertEqual([call[0] for call in tas_harness.calls], ["z_runs_first", "a_runs_second"])
		self.assertFalse(os.path.exists(tas_harness.lock_path()))

	def test_a_scenario_starts_without_the_recovery_copies_an_earlier_one_left(self):
		copy = os.path.join(self.appdata, "tas_scripts", "tas_test_base.ltx.autosave.found3")
		write(copy, "left by an earlier scenario\r\n")
		self.scenario("a_file", "looks", body="return [(not __import__('os').path.exists(%r), 'no leftover')]" % copy)
		code, lines = self.run_main("looks")
		self.assertEqual((code, lines), (0, ["PASS no leftover"]))

	def test_all_names_the_failed_scenarios(self):
		self.scenario("a_file", "bad", order=10, body="return [(True, 'one thing'), (False, 'another thing: differs')]")
		self.scenario("b_file", "good", order=20)
		code, lines = self.run_main("all")
		self.assertEqual((code, lines), (1, ["PASS one thing", "FAIL another thing: differs", "PASS good ok", "FAILED bad"]))

	def test_all_prints_the_table_before_the_verdict(self):
		self.scenario("a_file", "a_runs_second", order=20)
		self.scenario("b_file", "z_runs_first", order=10)
		out = io.StringIO()
		with contextlib.redirect_stdout(out):
			self.assertEqual(tas_harness.main(["all"]), 0)
		self.assertEqual(out.getvalue().splitlines(), ["PASS z_runs_first ok", "game seconds: 0.0 starts 0 ()",
			"PASS a_runs_second ok", "game seconds: 0.0 starts 0 ()", "game seconds by scenario (total, hung, starts, scenario):",
			"       0.0       0.0    0  a_runs_second", "       0.0       0.0    0  z_runs_first",
			"       0.0       0.0    0  total", "ALL PASS 2"])

	def test_one_scenario_prints_one_game_seconds_line_and_no_table(self):
		self.scenario("a_file", "only")
		out = io.StringIO()
		with contextlib.redirect_stdout(out):
			self.assertEqual(tas_harness.main(["only"]), 0)
		self.assertEqual(out.getvalue().splitlines(), ["PASS only ok", "game seconds: 0.0 starts 0 ()"])

	def test_one_scenario_has_no_summary_line(self):
		self.scenario("a_file", "only")
		self.assertEqual(self.run_main("only"), (0, ["PASS only ok"]))

	def test_an_exception_is_one_failed_line_and_the_summary_still_comes(self):
		self.scenario("a_file", "broken", order=10, body="raise RuntimeError('no such save')")
		self.scenario("b_file", "good", order=20)
		code, lines = self.run_main("all")
		self.assertEqual((code, lines), (1, ["FAIL broken: RuntimeError: no such save", "PASS good ok", "FAILED broken"]))

	def test_a_scenario_without_a_check_fails(self):
		self.scenario("a_file", "empty", body="return []")
		self.assertEqual(self.run_main("empty"), (1, ["FAIL empty: the scenario returned no check"]))

	def test_repeat_runs_a_scenario_again_and_adds_a_line(self):
		self.scenario("a_file", "steady")
		self.assertEqual(self.run_main("steady", "--repeat", "3"),
			(0, ["PASS steady ok", "PASS steady ok", "PASS steady ok", "PASS steady repeat 3"]))
		self.assertEqual(len(tas_harness.calls), 3)

	def test_repeat_fails_when_one_repetition_fails(self):
		self.scenario("a_file", "flaky", body="return [(len(h.calls) != 2, 'flaky check')]")
		self.assertEqual(self.run_main("flaky", "--repeat", "3"),
			(1, ["PASS flaky check", "FAIL flaky check", "PASS flaky check", "FAIL flaky repeat 3"]))

	def test_options_reach_the_scenario(self):
		self.scenario("a_file", "one")
		self.run_main("one")
		self.run_main("one", "--early", "0", "--record")
		self.assertEqual(tas_harness.calls, [("one", None, False), ("one", "0", True)])

	def test_early_modes(self):
		self.assertEqual(tas_harness.early_modes(types.SimpleNamespace(early=None), "both"), ["0", "1"])
		self.assertEqual(tas_harness.early_modes(types.SimpleNamespace(early=None), "1"), ["1"])
		self.assertEqual(tas_harness.early_modes(types.SimpleNamespace(early="0"), "1"), ["0"])
		self.assertEqual(tas_harness.early_modes(types.SimpleNamespace(early="both"), "1"), ["0", "1"])

	def test_wrong_command_lines(self):
		self.scenario("a_file", "one")
		self.assertEqual(self.run_main("no_such_scenario"), (2, []))
		self.assertEqual(self.run_main("one", "--repeat", "0"), (2, []))
		self.assertEqual(self.run_main("one", "--early", "2"), (2, []))
		self.assertEqual(self.run_main(), (2, []))
		self.assertEqual(tas_harness.calls, [])

	def test_a_wrong_instance_name_is_refused(self):
		self.scenario("a_file", "one")
		with mock.patch.object(tas_harness, "INSTANCE", "lane b"):
			self.assertEqual(self.run_main("one"), (2, []))

	def test_a_build_during_the_scenario_fails_it(self):
		write(os.path.join(self.built, "xrGame.dll"), "build one")
		self.scenario("a_file", "slow", body="open(%r, 'w').write('build two, longer'); return [(True, 'slow ok')]"
			% os.path.join(self.built, "xrGame.dll"))
		code, lines = self.run_main("slow")
		self.assertEqual(code, 1)
		self.assertEqual(lines[0], "PASS slow ok")
		self.assertTrue(lines[1].startswith("FAIL slow: binaries/Release changed while the scenario ran (xrGame.dll)"), lines[1])

	def test_what_a_scenario_installed_is_gone_afterwards(self):
		self.scenario("a_file", "installs", body="h.install_test('t', 'x'); h.write_config({}, 't'); return [(True, 'installs ok')]")
		self.assertEqual(self.run_main("installs"), (0, ["PASS installs ok"]))
		self.assertEqual(sorted(os.listdir(self.appdata)), ["user.ltx"])

	def test_a_private_save_set_aside_and_put_back_survives_the_stand_ins_cleanup(self):
		# Incident R2 (F28): the stand-in's path stays in the added files; the original put back there must stay.
		saves = tas_harness.saves_dir()
		write(os.path.join(saves, "me_quicksave.sav"), "the private quicksave")
		os.utime(os.path.join(saves, "me_quicksave.sav"), (1500000000, 1500000000))
		aside = os.path.join(self.dir.name, "aside.sav")
		self.scenario("a_file", "stand_in", body=(
			"import os, shutil\n"
			"\tp = os.path.join(h.saves_dir(), 'me_quicksave.sav')\n"
			"\tshutil.move(p, %r)\n"
			"\th.write_text(p, 'stand-in')\n"
			"\th._added_files.append(p)\n"
			"\tos.remove(p)\n"
			"\tshutil.move(%r, p)\n"
			"\treturn [(True, 'stand_in ok')]") % (aside, aside))
		self.assertEqual(self.run_main("stand_in"), (0, ["PASS stand_in ok"]))
		self.assertEqual(read(os.path.join(saves, "me_quicksave.sav")), "the private quicksave")

	def test_a_stand_in_over_a_private_save_is_still_removed(self):
		saves = tas_harness.saves_dir()
		write(os.path.join(saves, "me_quicksave.sav"), "the private quicksave")
		os.utime(os.path.join(saves, "me_quicksave.sav"), (1500000000, 1500000000))
		self.scenario("a_file", "overwrites", body=(
			"import os\n"
			"\tp = os.path.join(h.saves_dir(), 'me_quicksave.sav')\n"
			"\th.write_text(p, 'a stand-in of other bytes')\n"
			"\th._added_files.append(p)\n"
			"\th._added_files.append(os.path.join(h.saves_dir(), 'tas_test_new.sav'))\n"
			"\th.write_text(os.path.join(h.saves_dir(), 'tas_test_new.sav'), 'new')\n"
			"\treturn [(True, 'overwrites ok')]"))
		self.assertEqual(self.run_main("overwrites"), (0, ["PASS overwrites ok"]))
		self.assertEqual(os.listdir(saves), [])

	def test_extra_flags_of_a_scenario_end_the_command_line_and_are_dropped_after_it(self):
		self.scenario("a_file", "flags", body=("h.EXTRA_FLAGS[:] = ['-tas_test']\n"
			"\treturn [(h.game_command()[-1] == '-tas_test', 'flags last')]"))
		self.assertEqual(self.run_main("flags"), (0, ["PASS flags last"]))
		self.assertEqual(tas_harness.EXTRA_FLAGS, [])
		self.assertEqual(tas_harness.game_command()[-1], "-tas_background")

	def test_an_interrupt_inside_a_scenario_leaves_nothing_installed(self):
		write(os.path.join(self.config, "main.ltx"), "the user's script")
		source = os.path.join(self.dir.name, "test_main.ltx")
		write(source, "the test script")
		self.scenario("a_file", "interrupted", body="h.install_scripts({'main.ltx': %r}); h.install_test('t', 'x'); "
			"raise KeyboardInterrupt" % source)
		with self.assertRaises(KeyboardInterrupt):
			self.run_main("interrupted")
		self.assertEqual(sorted(os.listdir(self.config)), ["main.ltx"])
		self.assertEqual(read(os.path.join(self.config, "main.ltx")), "the user's script")
		self.assertFalse(os.path.exists(os.path.join(self.appdata, "tas_tests")))
		self.assertFalse(os.path.exists(tas_harness.lock_path()))

	def test_the_real_scenarios_are_found(self):
		scenarios = tas_harness.discover_scenarios(os.path.join(tas_harness.REPO, "tools", "tas_scenarios"))
		order = tas_harness.scenario_order(scenarios)
		self.assertEqual(order[:2], ["baseline", "baseline_bar"])
		for name in ("determinism", "grammar_golden", "replayer_api", "script_roots"):
			self.assertIn(name, order)


class InstallUserSaveTest(HarnessTestCase):
	def test_copies_the_users_file_even_when_a_private_save_has_that_name(self):
		write(os.path.join(self.user, "savedgames", "mine.sav"), "user's")
		write(os.path.join(self.user, "savedgames", "mine.dds"), "picture")
		write(os.path.join(tas_harness.saves_dir(), "mine.sav"), "older private copy")
		tas_harness.install_user_save("mine", "tas_test_mine")
		self.assertEqual(read(os.path.join(tas_harness.saves_dir(), "tas_test_mine.sav")), "user's")
		self.assertEqual(read(os.path.join(tas_harness.saves_dir(), "tas_test_mine.dds")), "picture")
		tas_harness.cleanup()
		self.assertFalse(os.path.exists(os.path.join(tas_harness.saves_dir(), "tas_test_mine.sav")))
		self.assertEqual(read(os.path.join(self.user, "savedgames", "mine.sav")), "user's")

	def test_a_missing_save_raises_and_copies_nothing(self):
		with self.assertRaises(FileNotFoundError):
			tas_harness.install_user_save("mistyped", "tas_test_mine")
		self.assertFalse(os.path.exists(os.path.join(tas_harness.saves_dir(), "tas_test_mine.sav")))

	def test_the_target_name_must_start_with_tas_test(self):
		write(os.path.join(self.user, "savedgames", "mine.sav"), "user's")
		with self.assertRaises(ValueError):
			tas_harness.install_user_save("mine", "mine_copy")

	def test_the_users_own_name_is_copied_into_an_empty_private_folder(self):
		write(os.path.join(self.user, "savedgames", "mine.sav"), "user's")
		write(os.path.join(self.user, "savedgames", "mine.dds"), "picture")
		tas_harness.install_user_save("mine", "mine")
		self.assertEqual(read(os.path.join(tas_harness.saves_dir(), "mine.sav")), "user's")
		self.assertEqual(read(os.path.join(tas_harness.saves_dir(), "mine.dds")), "picture")
		tas_harness.cleanup()
		self.assertFalse(os.path.exists(os.path.join(tas_harness.saves_dir(), "mine.sav")))
		self.assertFalse(os.path.exists(os.path.join(tas_harness.saves_dir(), "mine.dds")))
		self.assertEqual(read(os.path.join(self.user, "savedgames", "mine.sav")), "user's")
		self.assertEqual(read(os.path.join(self.user, "savedgames", "mine.dds")), "picture")

	def test_the_users_own_name_refuses_a_private_save_with_other_bytes(self):
		write(os.path.join(self.user, "savedgames", "mine.sav"), "user's")
		write(os.path.join(tas_harness.saves_dir(), "mine.sav"), "another save of that name")
		with self.assertRaises(FileExistsError):
			tas_harness.install_user_save("mine", "mine")
		tas_harness.cleanup()
		self.assertEqual(read(os.path.join(tas_harness.saves_dir(), "mine.sav")), "another save of that name")

	def test_the_users_own_name_accepts_an_equal_private_copy_and_removes_it(self):
		write(os.path.join(self.user, "savedgames", "mine.sav"), "user's")
		write(os.path.join(tas_harness.saves_dir(), "mine.sav"), "user's")
		tas_harness.install_user_save("mine", "mine")
		self.assertEqual(read(os.path.join(tas_harness.saves_dir(), "mine.sav")), "user's")
		tas_harness.cleanup()
		self.assertFalse(os.path.exists(os.path.join(tas_harness.saves_dir(), "mine.sav")))
		self.assertEqual(read(os.path.join(self.user, "savedgames", "mine.sav")), "user's")


class HideLevelScriptsTest(HarnessTestCase):
	"""hide_level_scripts(): foreign level scripts of a level are switched off by a private-root override (S-49)."""

	ACTIVE = "[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(1, 2, 3 | 1, 1, 1, 0, 0)\r\n\r\n[script_event]\r\nwaitPH(10)\r\n"

	def setUp(self):
		super().setUp()
		self.root = os.path.join(self.appdata, "tas_scripts")

	def test_an_active_config_script_gets_an_override_with_autostart_off(self):
		path = os.path.join(self.config, "route.ltx")
		write(path, self.ACTIVE)
		self.assertEqual(tas_harness.hide_level_scripts("l05_bar"), [])
		self.assertEqual(read(os.path.join(self.root, "route.ltx")), self.ACTIVE.replace("[script_stats]\r\n", "[script_stats]\r\nautostart = off\r\n", 1))
		self.assertEqual(read(path), self.ACTIVE)
		tas_harness.cleanup()
		self.assertFalse(os.path.exists(os.path.join(self.root, "route.ltx")))
		self.assertEqual(read(path), self.ACTIVE)

	def test_an_existing_autostart_line_is_replaced_and_the_line_ending_kept(self):
		text = "[script_stats]\nscript_type = level\nautostart = on\nlevel_name = l05_bar\n\n[script_event]\nwaitPH(10)\n"
		write(os.path.join(self.config, "route.ltx"), text)
		tas_harness.hide_level_scripts("l05_bar")
		self.assertEqual(read(os.path.join(self.root, "route.ltx")), text.replace("autostart = on\n", "autostart = off\n"))

	def test_the_reload_types_are_level_scripts_and_a_default_script_is_not(self):
		hard = self.ACTIVE.replace("script_type = level\r\n", "script_type = level_hardreload\r\n")
		soft = self.ACTIVE.replace("script_type = level\r\n", "script_type = level_reload\r\n")
		other = self.ACTIVE.replace("script_type = level\r\n", "script_type = default\r\n")
		write(os.path.join(self.config, "hard.ltx"), hard)
		write(os.path.join(self.config, "soft.ltx"), soft)
		write(os.path.join(self.config, "other.ltx"), other)
		self.assertEqual(tas_harness.hide_level_scripts("l05_bar"), [])
		self.assertEqual(read(os.path.join(self.root, "hard.ltx")), hard.replace("[script_stats]\r\n", "[script_stats]\r\nautostart = off\r\n", 1))
		self.assertEqual(read(os.path.join(self.root, "soft.ltx")), soft.replace("[script_stats]\r\n", "[script_stats]\r\nautostart = off\r\n", 1))
		self.assertFalse(os.path.exists(os.path.join(self.root, "other.ltx")))

	def test_scripts_that_need_no_override_are_left_alone(self):
		write(os.path.join(self.config, "tas_test_route.ltx"), self.ACTIVE)
		write(os.path.join(self.config, "escape.ltx"), self.ACTIVE.replace("l05_bar", "l01_escape"))
		write(os.path.join(self.config, "off.ltx"), self.ACTIVE.replace("[script_stats]\r\n", "[script_stats]\r\nautostart = off\r\n"))
		write(os.path.join(self.config, "taken.ltx"), self.ACTIVE)
		taken = self.ACTIVE.replace("[script_stats]\r\n", "[script_stats]\r\nautostart = off\r\n; the user's own override\r\n")
		write(os.path.join(self.root, "taken.ltx"), taken)
		source = os.path.join(self.dir.name, "installed.ltx")
		write(source, self.ACTIVE)
		tas_harness.install_scripts({"installed.ltx": source})
		before = tree(self.config)
		self.assertEqual(tas_harness.hide_level_scripts("l05_bar"), [])
		self.assertEqual(tree(self.config), before)
		self.assertEqual(tree(self.root), {"taken.ltx": taken})

	def test_a_script_of_a_sub_folder_gets_its_override_at_the_same_relative_path(self):
		write(os.path.join(self.config, "routes", "bar.ltx"), self.ACTIVE)
		tas_harness.hide_level_scripts("l05_bar")
		self.assertTrue(read(os.path.join(self.root, "routes", "bar.ltx")).startswith("[script_stats]\r\nautostart = off\r\n"))
		tas_harness.cleanup()
		self.assertFalse(os.path.exists(os.path.join(self.root, "routes")))

	def test_a_script_installed_under_a_key_with_a_slash_gets_no_override(self):
		# The key "sub/name.ltx" gives a path with "/" in _installed_scripts; os.walk gives it with "\" (S-66).
		source = os.path.join(self.dir.name, "installed.ltx")
		write(source, self.ACTIVE)
		tas_harness.install_scripts({"sub/name.ltx": source})
		self.assertEqual(tas_harness.hide_level_scripts("l05_bar"), [])
		self.assertFalse(os.path.exists(os.path.join(self.root, "sub", "name.ltx")))

	def test_an_active_private_root_script_is_returned_and_unchanged(self):
		path = os.path.join(self.root, "mine.ltx")
		write(path, self.ACTIVE)
		write(os.path.join(self.root, "tas_test_mine.ltx"), self.ACTIVE)
		self.assertEqual(tas_harness.hide_level_scripts("l05_bar"), [path])
		self.assertEqual(read(path), self.ACTIVE)


def trace_text(start_tick, rows):
	"""A trace file: a header and one record per row (pos, vel: floats; airborne: 0 or 1)."""
	lines = ["# tas_trace v1", "# start_tick %d start_steps 1" % start_tick]
	for index, (pos, vel, airborne) in enumerate(rows):
		hexes = [struct.pack(">f", value).hex().upper() for value in pos + vel]
		lines.append(" ".join([str(index), str(index), str(index * 10)] + hexes + ["0", "0", "0", "4097", str(airborne)]))
	return "\n".join(lines) + "\n"


class BarstrafedStartTest(unittest.TestCase):
	"""The helpers of the barstrafed_start scenario (plan 3 Task 18)."""

	def setUp(self):
		scenarios = tas_harness.discover_scenarios(os.path.join(tas_harness.REPO, "tools", "tas_scenarios"))
		self.module = scenarios["barstrafed_start"]
		self.dir = tempfile.TemporaryDirectory()

	def tearDown(self):
		self.dir.cleanup()

	def test_without_a_choice_only_the_two_unchanged_starts_run(self):
		with mock.patch.dict(os.environ, {"TAS_BS_START": ""}):
			self.assertEqual(self.module.selected_variants(), ["e1_none", "e0_none"])
		with mock.patch.dict(os.environ, {"TAS_BS_START": "all"}):
			self.assertEqual(self.module.selected_variants(), self.module.VARIANTS)
			self.assertEqual(len(self.module.VARIANTS), 24)
		with mock.patch.dict(os.environ, {"TAS_BS_START": "e1_w3, e0_w10"}):
			self.assertEqual(self.module.selected_variants(), ["e1_w3", "e0_w10"])
		with mock.patch.dict(os.environ, {"TAS_BS_START": "e1_w11"}):
			with self.assertRaises(ValueError):
				self.module.selected_variants()

	def test_variant_text_puts_the_wait_after_the_script_event_line(self):
		source = "[script_event]\r\nyaw(1);\r\n"
		self.assertEqual(self.module.variant_text(source, "e1_w4"), "[script_event]\r\nwaitPH(4);\r\nyaw(1);\r\n")
		self.assertEqual(self.module.variant_text("a\n[script_event]\nb\n", "e0_w0"), "a\n[script_event]\nwaitPH(0);\nb\n")
		self.assertEqual(self.module.variant_text(source, "e0_none"), source)
		self.assertEqual(self.module.variant_text("x\r\n[script_event]", "e1_w2"), "x\r\n[script_event]\r\nwaitPH(2);\r\n")
		with self.assertRaises(ValueError):
			self.module.variant_text("yaw(1);\n", "e1_w1")

	def test_row_counts_leading_and_equal_jumps(self):
		user = [("14.228", "9.775"), ("14.051", "9.016"), ("13.839", "8.226")]
		jumps = [(1, 10, 20, "14.235", "9.777"), (2, 30, 40, "14.051", "9.016"), (3, 50, 60, "13.839", "8.226")]
		self.assertEqual(self.module.row(user, jumps), ("14.235|9.777 14.051|9.016 13.839|8.226", 0, 2, 60))
		self.assertEqual(self.module.row(user[1:], jumps[1:]), ("14.051|9.016 13.839|8.226", 2, 2, 60))
		self.assertEqual(self.module.row(user, []), ("", 0, 0, -1))

	def test_trace_pairs_measures_every_airborne_phase(self):
		records = [
			(0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0),
			(0.0, 0.0, 0.0, 3.0, 9.0, 4.0, 1),
			(1.0, 0.0, 1.0, 6.0, 0.0, 8.0, 1),
			(3.0, 0.0, 4.0, 0.0, 0.0, 0.0, 0),
			(3.0, 0.0, 4.0, 0.0, 0.0, 0.0, 1),
			(3.0, 0.0, 5.0, 0.0, 0.0, 2.0, 0),
		]
		self.assertEqual(self.module.trace_pairs(records), [(1, 3, "10.000", "5.000"), (4, 5, "0.000", "1.000")])

	def test_first_parting_counts_records_from_1_and_can_skip_the_first(self):
		a = os.path.join(self.dir.name, "a.txt")
		b = os.path.join(self.dir.name, "b.txt")
		rows = [((1.0, 2.0, 3.0), (0.5, 0.0, 0.0), 1), ((1.0, 2.0, 3.0), (0.0, 0.0, 0.0), 0), ((1.0, 2.0, 3.5), (0.0, 0.0, 0.0), 0)]
		write(a, trace_text(2, rows))
		changed = [((1.0, 2.0, 3.0), (0.25, 0.0, 0.0), 1)] + rows[1:2] + [((1.0, 2.0, 3.75), (0.0, 0.0, 0.0), 0)]
		write(b, trace_text(9, changed))
		first = self.module.first_parting
		self.assertEqual(first(a, b, 3), "record 1 field vel.x")
		self.assertEqual(first(a, b, 3, first=2), "record 3 field pos.z")
		self.assertEqual(first(a, b, 2, first=2), "")
		self.assertEqual(first(a, b, 4, first=4), "record 4 missing")


class GrammarGoldenTest(unittest.TestCase):
	"""The helpers of the grammar_golden scenario and the corpus it reads."""

	def setUp(self):
		scenarios = tas_harness.discover_scenarios(os.path.join(tas_harness.REPO, "tools", "tas_scenarios"))
		self.module = scenarios["grammar_golden"]
		self.corpus = os.path.join(tas_harness.REPO, "tools", "tas_tests", "corpus")

	def test_first_different_line(self):
		first = self.module.first_different_line
		self.assertEqual(first(b"a\r\nb\r\n", b"a\r\nb\r\n"), 0)
		self.assertEqual(first(b"a\r\nb\r\n", b"a\r\nc\r\n"), 2)
		self.assertEqual(first(b"a\r\nb\r\n", b"a\nb\n"), 1)
		self.assertEqual(first(b"a\r\n", b"a\r\nb\r\n"), 2)

	def test_the_test_file_dumps_every_corpus_file_and_bar_is_added(self):
		names = sorted(name[:-4] for name in os.listdir(self.corpus) if name.endswith(".ltx"))
		template = tas_harness.read_text(os.path.join(tas_harness.TESTS_DIR, "grammar_golden.txt"))
		text, missing = self.module.test_text(template, names + ["bar"])
		self.assertEqual(missing, [])
		lines = text.split("\r\n")
		self.assertEqual(lines[lines.index("@log grammar_golden end") - 1], "tas_replayer_dump bar")
		self.assertEqual(self.module.test_text(template, names + ["tasc_new"])[1], ["tasc_new"])

	def test_reload_diagnostics_keeps_the_block_without_dumps_and_bar(self):
		lines = [
			"[tas_replayer] before",
			"[tas_test] grammar_golden begin",
			"[tas_replayer] unknown toggle token '+bogus' in 'tasc_console.ltx'",
			"[tas_test] something else",
			"[tas_replayer] unknown toggle token '+x' in 'bar.ltx'",
			"[tas_replayer] scripts reloaded",
			"[tas_replayer] dump tasc_bom accepted=0 cells=0",
			"[tas_test] grammar_golden end",
			"[tas_replayer] after",
		]
		self.assertEqual(self.module.reload_diagnostics(lines), [
			"[tas_replayer] unknown toggle token '+bogus' in 'tasc_console.ltx'",
			"[tas_replayer] scripts reloaded",
		])

	def test_every_corpus_file_has_a_golden_dump(self):
		names = sorted(name[:-4] for name in os.listdir(self.corpus) if name.endswith(".ltx"))
		self.assertTrue(names)
		for name in names:
			self.assertTrue(os.path.isfile(os.path.join(self.corpus, "golden", name + ".txt")), name)
			self.assertTrue(os.path.isfile(os.path.join(self.corpus, "golden", name + ".tokens.txt")), name)
		self.assertTrue(os.path.isfile(os.path.join(self.corpus, "golden", "reload_diagnostics.txt")))


class BarstrafedTest(unittest.TestCase):
	"""The pass rules of barstrafed_outside and barstrafed_editor on synthetic runs (plan 3 Task 17, fix round 1):
	a difference in the route fails, one in the tail after a side contact does not, a monster cannot move the
	route's end, and the reloads of the edit blocks are what ruling 3 says."""

	ROUTE = [(1, 1, 2, "0.001", "0.000"), (2, 48, 125, "14.235", "9.777"), (3, 155, 226, "14.051", "9.016")]

	def setUp(self):
		self.common = tas_harness.scenario_helper("barstrafed_common")
		self.outside = tas_harness.scenario_helper("barstrafed_outside")
		self.editor = tas_harness.scenario_helper("barstrafed_editor")
		self.temp = tempfile.TemporaryDirectory()
		self.addCleanup(self.temp.cleanup)

	def trace(self, name, ticks, start=2, changed=None):
		"""A trace of records 0 .. ticks - 1 from start_tick start; changed {absolute tick: vel.x word} alters one field."""
		changed = changed or {}
		lines = ["# tas_trace v1", "# start_tick %d start_steps 1" % start, "# columns"]
		for index in range(ticks):
			vx = changed.get(index + start, "00000000")
			lines.append("%d %d %d 3F800000 00000000 3F800000 %s 00000000 00000000 00000000 00000000 0 4097 0" % (index, index, index * 10, vx))
		lines.append("# end records=%d hash=00000000" % ticks)
		path = os.path.join(self.temp.name, name + ".txt")
		with open(path, "w", encoding="ascii") as f:
			f.write("\n".join(lines) + "\n")
		return path

	@staticmethod
	def log(landings, contact=None, finished=False):
		lines = ["[tas_test] speedometer jump %d takeoff_tick %d landing_tick %d jmax %s gap %s" % landing for landing in landings]
		if contact is not None:
			lines.append("[tas_editor] side contact tick=%d in_step=0 geom=cap by=bar_m_pseudodog_e_0001" % contact)
		if finished:
			lines.append("[tas_replayer] script finished")
		return lines

	def runs(self, specs):
		"""specs [(name, landings, contact, trace path, finished)] as the scenario's run records."""
		return [self.outside.make_run(self.common, name, self.log(found, contact, finished), path)
			for name, found, contact, path, finished in specs]

	def checks(self, runs):
		"""The pair and trace checks; a whole trace counts as identical to the reference when it is ref or same."""
		whole = {r["name"]: (os.path.basename(r["trace"]) in ("ref.txt", "same.txt"), "first divergence") for r in runs[1:]}
		with contextlib.redirect_stdout(io.StringIO()):
			return self.outside.pair_checks("p ", runs, [("14.235", "9.777"), ("14.051", "9.016")]) \
				+ self.outside.trace_checks(self.common, "p ", runs, whole)

	@staticmethod
	def failed(checks):
		return [text for ok, text in checks if not ok]

	def test_a_difference_after_the_side_contact_passes(self):
		tail = self.trace("tail", 400, changed={300: "38ADC000"})
		hit = self.ROUTE + [(4, 290, 310, "0.300", "0.040")]		# the monster's hit after its contact is not the route's
		runs = self.runs([("full", self.ROUTE, None, self.trace("ref", 400), False), ("reload", hit, 290, tail, False)])
		self.assertEqual(self.common.route_end_tick([r["route"] for r in runs]), 227)
		self.assertEqual(self.failed(self.checks(runs)), [])

	def test_a_difference_in_the_route_fails(self):
		early = self.trace("early", 400, changed={200: "38ADC000"})
		runs = self.runs([("full", self.ROUTE, None, self.trace("ref", 400), False), ("reload", self.ROUTE, 290, early, False)])
		failed = self.failed(self.checks(runs))
		self.assertEqual(len(failed), 1)
		self.assertIn("through the route's last landing (trace tick 227): reload: tick 200 field vel.x", failed[0])

	def test_a_short_trace_fails(self):
		runs = self.runs([("full", self.ROUTE, None, self.trace("ref", 400), False), ("reload", self.ROUTE, None, self.trace("short", 150), False)])
		failed = self.failed(self.checks(runs))
		self.assertEqual(len(failed), 1)
		self.assertIn("tick 152 missing", failed[0])

	def test_another_start_tick_fails(self):
		runs = self.runs([("full", self.ROUTE, None, self.trace("ref", 400), False),
			("reload", self.ROUTE, None, self.trace("later", 400, start=3), False)])
		self.assertIn("start ticks 2 and 3", " ".join(self.failed(self.checks(runs))))

	def test_another_jump_count_or_pair_fails(self):
		ref = self.trace("ref", 400)
		fewer = self.runs([("full", self.ROUTE, None, ref, False), ("reload", self.ROUTE[:2], None, self.trace("same", 400), False)])
		failed = self.failed(self.checks(fewer))
		self.assertEqual(len(failed), 1)
		self.assertIn("jump 2 one pair (table 14.051|9.016; 14.051|9.016 x1, none|none x1)", failed[0])
		other = self.ROUTE[:2] + [(3, 155, 226, "14.052", "9.016")]
		pair = self.runs([("full", self.ROUTE, None, ref, False), ("reload", other, None, self.trace("same", 400), False)])
		failed = self.failed(self.checks(pair))
		self.assertEqual(len(failed), 1)
		self.assertIn("jump 2 one pair", failed[0])

	def test_a_contact_cannot_move_the_route_end(self):
		route = self.ROUTE + [(4, 300, 380, "5.000", "2.000")]		# an airborne phase the monster causes
		self.assertEqual(self.common.route_end_tick([self.common.route_landings(route, 290)]), 227)
		self.assertEqual(self.common.route_end_tick([self.common.route_landings(route, None)]), 381)

	def test_a_contact_inside_the_route_fails_the_pairs_and_the_trace(self):
		# Task 17 fix round 1: a pseudodog touched a run after a load inside the level during a jump; that jump
		# landed early with other values, the later jumps are not the route's, and the trace parts before the
		# route's last landing of the other run.
		ref = self.trace("ref", 400)
		touched = self.ROUTE[:2] + [(3, 155, 200, "13.257", "6.002"), (4, 205, 230, "0.802", "1.100")]
		parted = self.trace("parted", 400, changed={195: "38ADC000"})
		runs = self.runs([("s1_full", self.ROUTE, None, ref, False), ("s1_reload1", touched, 190, parted, False)])
		failed = self.failed(self.checks(runs))
		self.assertEqual(len(failed), 2)
		self.assertIn("jump 2 one pair (table 14.051|9.016; 14.051|9.016 x1, none|none x1)", failed[0])
		self.assertIn("route ended by a side contact: s1_reload1 at tick 190", failed[0])
		self.assertIn("through the route's last landing (trace tick 227): s1_reload1: tick 195 field vel.x", failed[1])
		self.assertEqual(self.failed(self.outside.floor_checks(self.common, "p ", runs)), [])

	def test_a_contact_on_the_route_after_a_full_load_fails_the_floor(self):
		# A neighbour that touches every run at the same tick cuts every route there; the pair and trace checks
		# then pass over the shorter part, and the floor fails on the run after the full load.
		ref, same = self.trace("ref", 400), self.trace("same", 400)
		runs = self.runs([("s1_full", self.ROUTE, 150, ref, False), ("s1_reload1", self.ROUTE, 150, same, False)])
		self.assertEqual(self.failed(self.checks(runs)), [])
		failed = self.failed(self.outside.floor_checks(self.common, "p ", runs))
		self.assertEqual(len(failed), 1)
		self.assertIn("s1_full: contact at tick 150, a jump landed at tick 226", failed[0])
		tail = self.runs([("s1_full", self.ROUTE + [(4, 300, 310, "0.300", "0.040")], 290, ref, False)])
		self.assertEqual(self.failed(self.outside.floor_checks(self.common, "p ", tail)), [])

	def test_when_every_run_finishes_the_whole_trace_is_the_condition(self):
		tail = self.trace("tail", 400, changed={300: "38ADC000"})
		runs = self.runs([("full", self.ROUTE, None, self.trace("ref", 400), True), ("reload", self.ROUTE, None, tail, True)])
		failed = self.failed(self.checks(runs))
		self.assertEqual(len(failed), 1)
		self.assertIn("all traces identical (1 against full): reload: first divergence", failed[0])

	def test_speedometer_problems_passes_over_a_landing_on_one_tick(self):
		path = self.trace("ref", 400)
		self.assertEqual(self.common.speedometer_problems([(1, 50, 50, "0.000", "0.000"), (2, 500, 520, "1.000", "1.000")], path), (0, 2, []))
		self.assertEqual(self.common.speedometer_problems([(1, 50, 60, "0.000", "0.000")], path), (1, 0, []))
		self.assertEqual(len(self.common.speedometer_problems([(1, 50, 60, "1.000", "0.000")], path)[2]), 1)

	def test_user_values_take_the_users_file(self):
		path = os.path.join(self.temp.name, "user.ltx")
		with open(path, "w", encoding="latin-1") as f:
			f.write("tas_lockstep_auto on\ntas_strafebot_kick_margin 0.0002\nsrm_speedometer_log 0\nunrelated 5\n")
		values, notes = self.common.user_values(path)
		self.assertEqual(values["tas_lockstep_auto"], "1")
		self.assertEqual(values["tas_strafebot_kick_margin"], "0.0002")
		self.assertEqual(values["srm_speedometer_log"], "1")
		self.assertTrue(any("tas_strafebot_kick_margin 0.0002, not 0.0001" in note for note in notes))
		self.assertTrue(any("has no tas_replayer;" in note for note in notes))
		self.assertFalse(any("tas_lockstep_auto" in note for note in notes))

	def test_edit_blocks_count_reloads_per_edit(self):
		def block(reload_after):
			lines = []
			for index in range(1, 11):
				lines.append("[tas_editor] edit tas_editor_item_set 3 0 yaw(-26.9)")
				if index in reload_after:
					lines.append("Loading saved game 'tas_test_bs'")
				lines.append("[tas_editor] hash ticks=1601 hash=%s" % ("AAAAAAAA" if index == 10 else "%08X" % index))
			return self.editor.edit_block(lines, ["[tas_editor] hash ticks=1601 hash=AAAAAAAA"])
		applied, hashes, reloaded = block({1})
		self.assertEqual((len(applied), len(hashes), reloaded), (10, 11, [1]))
		self.assertTrue(self.editor.edit_block_ok(applied, hashes, reloaded, (1,)))
		self.assertFalse(self.editor.edit_block_ok(applied, hashes, reloaded, ()))
		for reload_after in (set(), {2}, {1, 2}):
			self.assertFalse(self.editor.edit_block_ok(*block(reload_after), (1,)), reload_after)
		self.assertTrue(self.editor.edit_block_ok(*block(set()), ()))
		lines = ["Loading saved game 'tas_test_bs'"] + ["[tas_editor] edit tas_editor_item_set 3 0 yaw(-26.9)"] * 10
		self.assertEqual(self.editor.edit_block(lines, [])[2], [0])


class WorldRepeatTest(unittest.TestCase):
	"""The table of world_repeat (plan 3 Task 19) on synthetic log lines: the first tick in which the world hash, the
	living creatures' hash, the named object's position and ::Random's word part between two runs."""

	def setUp(self):
		self.world = tas_harness.scenario_helper("world_repeat")

	@staticmethod
	def log(name, hashes, positions, randoms, script_tick=2, living=None, start_lines=4):
		lines = ["[tas_test] world_repeat run " + name, "[tas_replayer] autostart (early) at tick %d step 1" % script_tick]
		lines += ["[tas_test] world start tick=%d rnd=00000001 frame=38" % script_tick]
		lines += ["[tas_test] world start line %d" % index for index in range(2, start_lines + 1)]
		living = living or hashes
		for index, (h, l, p, r) in enumerate(zip(hashes, living, positions, randoms)):
			tick = script_tick + index
			lines.append("[tas_test] world tick=%d n=24 hash=%s live=%s rnd=%s" % (tick, h, l, r))
			lines.append("[tas_test] world object tick=%d name=bar_m_pseudodog_e_0001 pos=%s" % (tick, p))
		return lines

	def test_partings_per_pair(self):
		a = self.log("s1_full", ["AAAAAAAA"] * 5, ["1 2 3"] * 5, ["00000001"] * 5)
		b = self.log("s1_reload1", ["AAAAAAAA", "AAAAAAAA", "BBBBBBBB", "BBBBBBBB", "BBBBBBBB"], ["1 2 3"] * 4 + ["1 2 4"], ["00000001"] * 5,
			living=["AAAAAAAA"] * 4 + ["CCCCCCCC"])
		c = self.log("s2_full", ["AAAAAAAA"] * 5, ["1 2 3"] * 5, ["00000001", "00000002", "00000001", "00000001", "00000001"])
		runs = {name: self.world.read_run(lines) for name, lines in self.world.lines_by_run(a + b + c).items()}
		self.assertEqual(list(runs), ["s1_full", "s1_reload1", "s2_full"])
		self.assertEqual(runs["s1_full"]["script_tick"], 2)
		self.assertEqual(runs["s1_full"]["start"][0], "tick=2 rnd=00000001 frame=38")
		rows = self.world.table(runs, 5)
		self.assertEqual(rows[0], ("s1_full", "s1_reload1", 4, 6, 6, "-"))
		self.assertEqual(rows[1], ("s1_full", "s2_full", "-", "-", "-", 3))
		self.assertEqual(rows[2], ("s1_reload1", "s2_full", 4, 6, 6, 3))

	def test_a_missing_tick_is_a_parting(self):
		a = self.world.read_run(self.log("a", ["AAAAAAAA"] * 5, ["1 2 3"] * 5, ["00000001"] * 5))
		b = self.world.read_run(self.log("b", ["AAAAAAAA"] * 3, ["1 2 3"] * 3, ["00000001"] * 3))
		self.assertEqual(self.world.first_parting(a["world"], b["world"], 2, 6, 1), "missing 5")
		self.assertIsNone(self.world.first_parting(a["world"], b["world"], 2, 4, 1))

	def test_the_table_needs_every_tick_and_the_start_lines_of_every_run(self):
		whole = self.world.read_run(self.log("s1_full", ["AAAAAAAA"] * 5, ["1 2 3"] * 5, ["00000001"] * 5))
		self.assertEqual(self.world.table_problems({"s1_full": whole}, 5), [])
		short = self.world.read_run(self.log("s1_reload1", ["AAAAAAAA"] * 3, ["1 2 3"] * 3, ["00000001"] * 3, start_lines=3))
		self.assertEqual(self.world.table_problems({"s1_full": whole, "s1_reload1": short}, 5),
			["s1_reload1: 3 of 4 start lines", "s1_reload1: 2 ticks without a world line, the first 5",
			"s1_reload1: 2 ticks without an object line, the first 5"])
		started = self.world.read_run(["[tas_test] world tick=2 n=24 hash=AAAAAAAA live=AAAAAAAA rnd=00000001"])
		self.assertEqual(self.world.table_problems({"s2_full": started}, 5), ["s2_full: no script start tick"])

	def test_the_equality_of_the_world_is_no_check_yet(self):
		self.assertFalse(self.world.EQUALITY_IS_CHECKED)

	@staticmethod
	def started(text):
		return {"start": [text] if text is not None else [], "world": {}, "object": {}, "script_tick": 2}

	def test_every_load_starts_on_one_phase_of_the_load_grid(self):
		grid = self.world.LOAD_GRID_MS
		self.assertEqual(grid, 131072)
		held = {"s1_full": self.started("tick=2 rnd=1 frame=38 tglobal=%d tserver=1" % (grid + 20)),
			"s1_reload1": self.started("tick=2 rnd=1 frame=38 tglobal=%d tserver=1" % (3 * grid + 20))}
		self.assertEqual(self.world.phase_problems(held), [])
		real = {"s1_full": self.started("tick=2 tglobal=6167 tserver=1"), "s1_reload1": self.started("tick=2 tglobal=38089 tserver=1")}
		self.assertEqual(self.world.phase_problems(real), ["phases s1_full 6167, s1_reload1 38089"])
		self.assertEqual(self.world.phase_problems({"s2_full": self.started("tick=2 rnd=1")}), ["s2_full: no clock in its first start line"])

	def test_the_clock_steps_by_a_tick_and_the_real_frame_at_a_live_entry(self):
		ok = self.started("tick=1 tglobal=554483 step=14 frame_ms=4 tick_ms=10")
		self.assertEqual(self.world.key_step_problem(ok), ("", "step 14 ms, tick 10 ms, real frame 4 ms"))
		leap = self.started("tick=1 tglobal=655360 step=100877 frame_ms=4 tick_ms=10")
		self.assertEqual(self.world.key_step_problem(leap)[0], "step 100877 ms, tick 10 ms, real frame 4 ms")
		self.assertEqual(self.world.key_step_problem(self.started("tick=1 tglobal=5"))[0], "no step, frame_ms or tick_ms in its first start line")
		self.assertEqual(self.world.key_step_problem(None)[0], "no start lines of the key-started run")
		self.assertEqual(self.world.key_step_problem(self.started(None))[0], "no start lines of the key-started run")

	def test_the_runs_and_the_live_start_of_the_first_game_start(self):
		text = self.world.test_text(1, 3, 3000, 300)
		self.assertIn("@wait_frames 3317", text)
		self.assertEqual(text.count("@wait_frames 3000"), 3)
		self.assertIn("@log world_repeat run s1_key\ntas_replayer_run bar_stand\n@wait_script_start", text)
		self.assertNotIn("s2_key", self.world.test_text(2, 0, 3000, 300))


if __name__ == "__main__":
	unittest.main()
