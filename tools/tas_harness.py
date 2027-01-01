"""Unattended in-game tests of the TAS code.

Usage: python tools/tas_harness.py <scenario>|all [--early 0|1|both] [--repeat <n>] [--record]

Prints one PASS or FAIL line per check, NOTE lines that are neither and WARN lines for exit
hangs and retried start hangs (see "Hangs" below). After the lines of each scenario comes one
line "game seconds: <total> starts <n> (<s1>, <s2> <mark>, ...)": the seconds of every game
start, a start that hung marked start-hang-retried, start-hang or exit-hang. The exit code is
0 when every check passed, 1 when one failed, 2 for a wrong command line and 3 when the
harness refused to start because this game copy is in use. "all" runs every scenario, prints
the table "game seconds by scenario" (total seconds, seconds of hung starts, starts, name;
largest total first, then a total row) and ends with "ALL PASS <number of scenarios>" or
"FAILED <names of the failed scenarios>".

How a test runs. The harness starts the real game from a development copy (GAME_ROOT) with
its own console configuration, tas_test.ltx, whose last line is "tas_autotest <name>". That
line arms the engine's test driver (xr_3da/xrGame/tas_editor/TasTestDriver.cpp), which
executes <APPDATA>/tas_tests/<name>.txt line by line: console commands and waits, ending in
"quit". The harness then reads the engine log and the trace files of the run.

Whose files. A test game has a private application data folder, APPDATA, by default
<GAME_ROOT>/_appdata_tas: the harness writes <GAME_ROOT>/fsgame_tas.ltx, the copy's own
fsgame.ltx with only the $app_data_root$ line changed, and starts the game with
"-fsltx fsgame_tas.ltx". Saves, logs, traces, the configuration and the test files of a
run are all in that folder. The user's real folder, USER_APPDATA, is only read: user.ltx is
copied from it once, and a save a test starts from is copied from it. In the game copy
the harness changes bin (the built binaries are copied in) and gamedata/config (a script
of the same name is moved aside and put back); the copy's fsgame.ltx is never changed, so
the copy can still be started by hand with the user's real data. cleanup() removes what a
run installed, and the editor's path caches (*.path) under <APPDATA>/tas_scripts, with that
folder when it is empty. What stays: fsgame_tas.ltx, the private folder with its user.ltx, the game's
own logs (except the engine log xray_<USERNAME>.log, which is removed before every start
after its copy was kept) and whatever save the game wrote there by itself, and the results
under intermediate/tas_tests of this checkout (the log and the traces of every run).

Next to other games. The game is started with "-tas_instance <INSTANCE>", which gives it a
presence mutex of its own, and with "-tas_background", which keeps its window below the
other windows and never activates it. So the user's own game and a test game of another
checkout (another game copy, another instance name) can run at the same time, and the
person at the machine keeps the keyboard. Only one harness invocation works with a game
copy at a time: a second one is refused before it touches anything.

A run must not be disturbed: a command typed into the game's console during a run shows
in the log and fails the "driver finished" check of that run.

Hangs. While the game runs the harness reads its log. Two hangs end a run early, after the
stacks of all the game's threads have been written to intermediate/tas_tests/hangs/
<scenario>_<time>.txt (with cdb, the console debugger of the Windows SDK): a start hang, no
log text ever read and less than START_CPU_MIN_S processor seconds used START_CPU_CHECK_S
seconds after the start (the engine's start deadlock uses none), or no log text ever read in
the START_HANG_S seconds after the start, and an exit hang, the
driver's "[tas_test] done" and the engine's shutdown in the log and the process still
alive EXIT_HANG_S seconds later. An exit hang is not a failed run: its log and traces are
complete and are collected as after a normal exit; the scenario's lines get a line
"WARN exit hang, stacks in <file>" and the summary lines count the hangs. A start hang is
retried: the game is started again, at most START_ATTEMPTS starts in all, and each retried
hang is a line "WARN start hang, retried (stacks in <file>)"; only when every start hangs
is the run failed. A game killed at the harness timeout (a hang in the middle of a run) gets
its stacks written the same way before it is ended. The engine log xray_<USERNAME>.log of the
private folder is removed before a start, and a log older than the start is never read.

How the game ended. A run that was neither killed nor ended by the harness after a hang must
end with exit code 0, and the engine's error text ("FATAL ERROR", "[error]" lines, "stack
trace:") must not be in its log; run_problem() names either, the error with its first line
and the log's copy. Every ordinary end returns 0 (x_ray.cpp); a crash during the level's
destruction, the configuration's writing or the modules' unload after the driver's last line
would otherwise pass every check. A game that ends by itself while the stacks of its exit hang
are written is judged by its exit code, and an exit hang whose stacks show a crash (an error
report or a message box, CRASH_FRAMES) is a failed run.

Leftovers. Before each repetition of a scenario the editor's recovery copies of the scripts
in <APPDATA>/tas_scripts (<script>.ltx.autosave and its found names; every script there is one
a scenario installed or one the editor made in a test run) are removed
(remove_recovery_copies()): a scenario that quit with unsaved edits must not hand its copy to
the next one.

Environment:
  TAS_GAME_ROOT     the game copy the tests run from
  TAS_APPDATA       the private application data folder (default <GAME_ROOT>/_appdata_tas)
  TAS_USER_APPDATA  the user's real application data folder, read only
  TAS_INSTANCE      the instance name: letters, digits, underscore (default a)
  TAS_SOUND         1: the game's sound is on, the two snd_volume lines of FIXED_VALUES are left out of
                    the test configuration (the volumes are then those of the private user.ltx or of the
                    scenario); anything else: both volumes are 0

Scenarios are the modules of tools/tas_scenarios. A module has NAME, an optional ORDER
(default 100; "all" runs in ORDER, then by name) and run(h, options): h is this module,
options the parsed command line; it returns a list of (ok, text), one per check, and may
print NOTE lines itself. Options: --early chooses the autostart modes of the baseline
scenarios, --repeat <n> runs a scenario n times and adds "PASS <name> repeat <n>" when
every line of every repetition passed, --record tells a scenario with golden files to
rewrite them.
"""
import argparse
import ctypes
import filecmp
import glob
import importlib.util
import msvcrt
import os
import pkgutil
import re
import shutil
import stat
import subprocess
import sys
import threading
import time
import traceback

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
try:
	import tas_game_slot		# one test game at a time on this machine (tools/tas_game_slot.py)
except ImportError:
	tas_game_slot = None

GAME_ROOT = os.environ.get("TAS_GAME_ROOT", os.path.expanduser(r"~\Documents\stalker-development\SHOC 10000 SRM"))
APPDATA = os.environ.get("TAS_APPDATA", os.path.join(GAME_ROOT, "_appdata_tas"))
USER_APPDATA = os.environ.get("TAS_USER_APPDATA", r"C:\Documents\Stalker-SHOC")
INSTANCE = os.environ.get("TAS_INSTANCE", "a")
CONFIG_NAME = "tas_test.ltx"
FSGAME_NAME = "fsgame_tas.ltx"

BUILT_DIR = os.path.join(REPO, "binaries", "Release")
TESTS_DIR = os.path.join(REPO, "tools", "tas_tests")
SCENARIOS_DIR = os.path.join(REPO, "tools", "tas_scenarios")
OUT_DIR = os.path.join(REPO, "intermediate", "tas_tests")
COMPARE_TOOL = os.path.join(REPO, "tools", "tas_trace_compare.py")

BACKUP_SUFFIX = ".tas_harness_backup"

# Hang detection of run_game(). The driver flushes the log right after its "start" line, so a
# game that has written no log line START_HANG_S seconds after its start hangs at the start.
# The engine's start deadlock uses no processor time at all, and an ordinary start has used
# seconds of it long before its first log line: a game that has written no log line and has
# used less than START_CPU_MIN_S processor seconds START_CPU_CHECK_S seconds after its start
# hangs at the start too (start_hang_seen()); START_HANG_S stays as the fallback.
# CPU_SAMPLE_S are the ages at which the NOTE line of a start reports its processor seconds.
# SHUTDOWN_LINE is the last line the engine logs on its way out (the device's reference count
# after the renderer is gone); the flush that writes it is the one of the engine's exit.
START_HANG_S = 60
START_CPU_CHECK_S = 12
START_CPU_MIN_S = 0.5
CPU_SAMPLE_S = (4, 8, 12, 16)
START_ATTEMPTS = 3			# starts of the game per run_game(): a start hang is retried
EXIT_HANG_S = 20
POLL_S = 0.5
DRIVER_DONE_LINE = "[tas_test] done"
SHUTDOWN_LINE = "DeviceREF:"
CDB_EXE = r"C:\Program Files (x86)\Windows Kits\10\Debuggers\x86\cdb.exe"
CDB_TIMEOUT_S = 60
POWERSHELL_TIMEOUT_S = 60	# game_process_paths(): a PowerShell that hangs must not hang the harness

# Console values of every test configuration, so that a run inherits nothing that matters
# from user.ltx. They are the engine's defaults, with three exceptions: the tests run unpaced
# (tas_lockstep_realtime 0), as fast as the game renders, and tas_strafebot_smoothcam_fadetime
# is pinned to 0 (its default is 500; tas_strafebot_smoothcam is off anyway), and
# srm_demos_privacy_shown (default 0). A scenario's overrides win over these.
PINNED_VALUES = {
	"srm_pure": "0",
	"srm_demos_privacy_shown": "2",	# kPrivacyVersion (SrmNotice.h): the notice was accepted, so autorecord records
	"tas_replayer": "0",
	"tas_replayer_level_scripts": "1",
	"tas_replayer_saveloaded_default": "1",
	"tas_replayer_level_scripts_early": "0",
	"tas_lockstep": "0",
	"tas_lockstep_auto": "1",
	"tas_lockstep_realtime": "0",
	"tas_stamina_mapswitch": "1",
	"tas_stamina_art_regen_true": "0",
	"tas_block_real_input": "1",
	"tas_strafebot": "0",
	"tas_strafebot_side": "0",
	"tas_strafebot_kick_margin": "0.003",
	"tas_strafebot_band_margin": "0.002",
	"tas_strafebot_nofrontback": "0",
	"tas_strafebot_smoothcam": "0",
	"tas_strafebot_smoothcam_fadetime": "0",
	"tas_highlight_elevator_zone": "0",
	"tas_radar_exo_loot": "0",
	"tas_grenade_stable": "0",
	"tas_ignore_item_collision": "0",
	"tas_ghost_bullets": "0",
	# The editor's preferences, which the game saves into the configuration (TasEdConsole.cpp,
	# TasEdSessionModel.cpp, TasEdCheckpoints.cpp, TasEdAtlasTexture.cpp).
	"tas_editor_verify_on_save": "1",
	"tas_editor_verify_pace": "real",
	"tas_editor_checkpoint_ticks": "25",
	"tas_editor_stall_seconds": "20",
	"tas_editor_ui_scale": "1",
	"tas_editor_predict_drops": "1",
	"tas_editor_predict_reload": "1",
	"tas_editor_predict_eat": "1",
	"tas_editor_predict_grenades": "1",
	# Verify within blast spread (design 2026-12-08-tas-grenade-prediction, N18): the defaults of TasEdConsole.cpp.
	"tas_editor_verify_blast_pos": "0.3",
	"tas_editor_verify_blast_vel": "7.5",
	"tas_editor_verify_blast_ticks": "1",
}

# These win over everything: a window instead of the full screen, no sound (unless TAS_SOUND=1), and a
# game that keeps running and rendering while another window has the focus.
FIXED_VALUES = {
	"rs_fullscreen": "off",
	"vid_mode": "1280x720",
	"snd_volume_eff": "0",
	"snd_volume_music": "0",
	"tas_run_inactive": "1",
}

# Left out of FIXED_VALUES with TAS_SOUND=1.
SOUND_VALUES = ("snd_volume_eff", "snd_volume_music")

# The engine logs a command typed into its console as "~ <command>" (XR_IOConsole.cpp). These
# are the warnings a Release build of the engine and the game logs with the same prefix: a
# wrong console value, an ALife restriction complaint and a few rare ones.
# RunResult.typed_commands() must not take them for typing.
ENGINE_TILDE_PREFIXES = (
	"~ Invalid syntax in call to ", "~ Valid arguments: ", "~ cannot remove restriction ",
	"~ Level Map ", "~ ERROR", "~ Can't capture screen", "~ Run with ", "~ crash thread activated",
	"~ Total key-frames",
)

# The engine's error text (xrCore/xrDebugNew.cpp): a fatal error or a failed assertion logs
# "FATAL ERROR" and lines that start with "[error]" (gather_info), then "stack trace:"; an
# unhandled exception logs "stack trace:" and the system's "[error][<code>]" line
# (UnhandledFilter). An ordinary run logs none of them.
ENGINE_ERROR_LINES = ("FATAL ERROR", "stack trace:")
ENGINE_ERROR_PREFIX = "[error]"
# Frames in the stacks of an exit hang that mean a crash, not a slow shutdown: an exception being
# dispatched, the unhandled-exception filter or Windows error reporting, the system's message box.
# The message box is matched with its module, so that the engine's own UI classes (CUIMessageBox,
# CUIMessageBoxEx) do not count; cdb writes the system's module names in either case, so the match
# ignores case.
CRASH_FRAMES = ("KiUserExceptionDispatcher", "UnhandledExceptionFilter", "WerpReportFault", "user32!MessageBox")

# What cleanup() has to undo.
_installed_scripts = []		# script paths in the game's gamedata/config; an original waits at <path> + BACKUP_SUFFIX
_added_files = []			# files added to the private application data folder
_created_dirs = []			# directories make_dirs() created, deepest last
_private_saves_before = {}	# normcase path: (size, mtime_ns) of each file of the private saves folder when the scenario began
_copied_saves = set()		# normcase paths _copy_save() wrote: always the harness's own copies

_scenario = "manual"		# names the log copies of run_game() and its NOTE lines
_run_count = 0
_binaries = None			# binary_stamps() at the time the binaries of the scenario were deployed
_hangs = []					# (kind, stacks file) of every hang of the current repetition, kind "start", "start-retried" or "exit"
_starts = []				# (seconds, hang) of every game start of the current scenario; hang is None or a kind of _hangs

# Start flags a scenario adds to the command line of its next games (for example "-tas_test", which registers the
# harness-only console commands tas_test_nohit and tas_test_input). A scenario sets them with EXTRA_FLAGS[:] = [...];
# run_scenario() empties the list after every repetition, so no later scenario inherits them.
EXTRA_FLAGS = []


# ---------------------------------------------------------------------------------------------
# Paths. They are worked out when they are needed, so that the four roots above are all a
# test or another checkout has to set.

def game_exe():
	return os.path.join(GAME_ROOT, "bin", "XR_3DA.exe")


def game_config_dir():
	return os.path.join(GAME_ROOT, "gamedata", "config")


def saves_dir():
	return os.path.join(APPDATA, "savedgames")


def logs_dir():
	return os.path.join(APPDATA, "logs")


def appdata_tests_dir():
	return os.path.join(APPDATA, "tas_tests")


def lock_path():
	"""The invocation lock lives in the game copy: two invocations with one game copy share its
	gamedata/config and fsgame_tas.ltx, whatever their application data folders are."""
	return os.path.join(GAME_ROOT, "tas_test.lock")


# ---------------------------------------------------------------------------------------------
# Small helpers.

def note(text):
	"""Progress goes to stderr; stdout carries the PASS, FAIL and NOTE lines only."""
	print("[tas_harness] " + text, file=sys.stderr, flush=True)


def read_text(path):
	"""Files are read and written as Latin-1 without newline translation, so every byte survives."""
	with open(path, "r", encoding="latin-1", newline="") as f:
		return f.read()


def write_text(path, text):
	with open(path, "w", encoding="latin-1", newline="") as f:
		f.write(text)


def make_dirs(path):
	"""Creates a directory that cleanup() removes again when it is empty.

	Every level that had to be created is remembered. A path whose root does not exist (a
	drive that is not there) is an error, not a reason to look for ever.
	"""
	missing = []
	current = path
	while not os.path.isdir(current):
		parent = os.path.dirname(current)
		if not parent or parent == current:
			raise FileNotFoundError("cannot create %s: %s does not exist" % (path, current))
		missing.append(current)
		current = parent
	for directory in reversed(missing):
		os.mkdir(directory)
		_created_dirs.append(directory)


def remove_file(path):
	if os.path.exists(path):
		os.remove(path)


def split_lines(text):
	"""The lines of a text, each with its own line ending; joined again they give the text."""
	return [piece for piece in re.split(r"(?<=\n)", text) if piece]


def line_has_key(line, key):
	"""True when the line starts with the key followed by whitespace or the end of the line."""
	content = line.rstrip("\r\n")
	return content == key or (content.startswith(key) and content[len(key)].isspace())


# ---------------------------------------------------------------------------------------------
# The console configuration of a run.

def apply_overrides(text, overrides, autotest):
	"""Returns a console configuration text with every "key value" of overrides set.

	A line that starts with a key is replaced and keeps its own line ending, a missing key is
	appended with CR LF, and "tas_autotest <autotest>" becomes the last line: the test must
	not start before every value above it is set. Every other line keeps every byte.
	"""
	lines = [line for line in split_lines(text) if not line_has_key(line, "tas_autotest")]
	if lines and not lines[-1].endswith("\n"):
		lines[-1] += "\r\n"
	for key, value in overrides.items():
		found = False
		for index, line in enumerate(lines):
			if line_has_key(line, key):
				ending = line[len(line.rstrip("\r\n")):]
				lines[index] = "%s %s%s" % (key, value, ending)
				found = True
		if not found:
			lines.append("%s %s\r\n" % (key, value))
	lines.append("tas_autotest %s\r\n" % autotest)
	return "".join(lines)


def sound_on():
	"""True when the test games run with sound (TAS_SOUND=1)."""
	return os.environ.get("TAS_SOUND", "") == "1"


def config_values(overrides):
	"""The values of a test configuration: the pinned ones, then the scenario's, then the fixed ones
	(with TAS_SOUND=1 without the two volumes)."""
	values = dict(PINNED_VALUES)
	values.update(overrides)
	values.update((key, value) for key, value in FIXED_VALUES.items() if not (sound_on() and key in SOUND_VALUES))
	return values


def write_config(overrides, autotest, video_mode=None):
	"""Writes <APPDATA>/tas_test.ltx: the private user.ltx, the values of config_values(), the test.

	video_mode, for example "1024x768", replaces the fixed vid_mode for this run (screens of the
	engine UI are judged at 1280 by 720 and at 1024 by 768).
	"""
	prepare_appdata()
	source = os.path.join(APPDATA, "user.ltx")
	text = read_text(source) if os.path.isfile(source) else ""
	target = os.path.join(APPDATA, CONFIG_NAME)
	if target not in _added_files:
		_added_files.append(target)
	values = config_values(overrides)
	if video_mode:
		values["vid_mode"] = video_mode
	write_text(target, apply_overrides(text, values, autotest))


# ---------------------------------------------------------------------------------------------
# The private application data folder.

def fsgame_text(text, game_root, appdata):
	"""The text of fsgame.ltx with its $app_data_root$ line pointing at appdata.

	A folder inside the game root is written relative to it,
	"$app_data_root$=true|false|$fs_root$|<folder>\\", any other folder in the two-part form
	the game's own file uses for an absolute path, "<drive>:\\|<rest>\\". No other line changes.
	"""
	root = os.path.normpath(os.path.abspath(game_root))
	target = os.path.normpath(os.path.abspath(appdata))
	if os.path.normcase(target).startswith(os.path.normcase(root) + os.sep):
		value = "$fs_root$|%s\\" % os.path.relpath(target, root)
	else:
		drive, rest = os.path.splitdrive(target)
		value = "%s\\|%s\\" % (drive, rest.strip("\\"))
	lines = split_lines(text)
	found = False
	for index, line in enumerate(lines):
		if line.lstrip().lower().startswith("$app_data_root$"):
			ending = line[len(line.rstrip("\r\n")):]
			lines[index] = "$app_data_root$=true|false|" + value + ending
			found = True
	if not found:
		raise ValueError("no $app_data_root$ line in the fsgame.ltx of the game copy")
	return "".join(lines)


def prepare_appdata():
	"""Makes the private application data folder ready for a game start.

	Creates it, copies the user's user.ltx into it when it has none (from then on the
	private copy is the base of every test configuration; delete it to take the user's
	current one again), and writes <GAME_ROOT>/fsgame_tas.ltx. The user's folder is read only.
	"""
	os.makedirs(APPDATA, exist_ok=True)
	private = os.path.join(APPDATA, "user.ltx")
	user = os.path.join(USER_APPDATA, "user.ltx")
	if not os.path.isfile(private) and os.path.isfile(user):
		shutil.copyfile(user, private)
	text = fsgame_text(read_text(os.path.join(GAME_ROOT, "fsgame.ltx")), GAME_ROOT, APPDATA)
	target = os.path.join(GAME_ROOT, FSGAME_NAME)
	if not os.path.isfile(target) or read_text(target) != text:
		write_text(target, text)


# ---------------------------------------------------------------------------------------------
# One harness invocation and one test game per game copy.

class InvocationLock:
	"""Lets one harness invocation at a time work with a game copy.

	The lock is a byte-range lock on <GAME_ROOT>/tas_test.lock. Windows drops it when the
	process ends, however it ends, so it is never stale. The locked byte lies far behind
	the text of the file, which names the holder.
	"""

	OFFSET = 1 << 20

	def __init__(self, path):
		self.path = path
		self.descriptor = None

	def acquire(self):
		"""Takes the lock; returns False when another invocation holds it."""
		os.makedirs(os.path.dirname(self.path), exist_ok=True)
		descriptor = os.open(self.path, os.O_RDWR | os.O_CREAT | os.O_BINARY)
		try:
			os.lseek(descriptor, self.OFFSET, os.SEEK_SET)
			msvcrt.locking(descriptor, msvcrt.LK_NBLCK, 1)
		except OSError:
			os.close(descriptor)
			return False
		os.lseek(descriptor, 0, os.SEEK_SET)
		os.ftruncate(descriptor, 0)
		os.write(descriptor, ("pid %d\r\n" % os.getpid()).encode("ascii"))
		self.descriptor = descriptor
		return True

	def release(self):
		if self.descriptor is None:
			return
		os.lseek(self.descriptor, self.OFFSET, os.SEEK_SET)
		msvcrt.locking(self.descriptor, msvcrt.LK_UNLCK, 1)
		os.close(self.descriptor)
		self.descriptor = None
		try:
			os.remove(self.path)
		except OSError:
			pass	# another invocation took the lock in this moment; the file is its own now


def game_process_paths():
	"""The executable paths of all XR_3DA.exe processes on this machine."""
	command = ("[Console]::OutputEncoding = [Text.Encoding]::UTF8; "
		"Get-CimInstance Win32_Process -Filter \"Name='XR_3DA.exe'\" | ForEach-Object { $_.ExecutablePath }")
	try:
		done = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", command],
			capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=POWERSHELL_TIMEOUT_S)
	except subprocess.TimeoutExpired:
		raise RuntimeError("cannot list the XR_3DA.exe processes: PowerShell did not answer within %d s" % POWERSHELL_TIMEOUT_S)
	if done.returncode != 0:
		raise RuntimeError("cannot list the XR_3DA.exe processes: " + done.stderr.strip())
	return [line.strip() for line in done.stdout.splitlines() if line.strip()]


def own_games(executable_paths, game_root):
	"""Of the executable paths of running games, those of the game copy under game_root.

	The user's own game and the test game of another checkout run from other folders and
	are no concern of this harness.
	"""
	own = os.path.normcase(os.path.normpath(os.path.join(game_root, "bin", "XR_3DA.exe")))
	return [path for path in executable_paths if path and os.path.normcase(os.path.normpath(path)) == own]


def game_running():
	"""True when a game runs from this harness's game copy."""
	return bool(own_games(game_process_paths(), GAME_ROOT))


def instance_mutex_name():
	"""The presence mutex of a game started with -tas_instance <INSTANCE> (xr_3da/x_ray.cpp)."""
	return "STALKER-SoC-" + INSTANCE


def instance_mutex_exists():
	"""True when a game of this instance name is running: the engine would refuse a second one."""
	kernel32 = ctypes.windll.kernel32
	kernel32.OpenMutexW.restype = ctypes.c_void_p
	kernel32.OpenMutexW.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_wchar_p]
	kernel32.CloseHandle.argtypes = [ctypes.c_void_p]
	handle = kernel32.OpenMutexW(0x00100000, 0, instance_mutex_name())	# SYNCHRONIZE
	if handle:
		kernel32.CloseHandle(handle)
	return bool(handle)


def game_refusal():
	"""Why no test game can be started now, or an empty string.

	Only this harness's own game copy and instance name count: the user's own game and the
	test game of another checkout do not block it.
	"""
	if game_running():
		return "a game is running from %s" % game_exe()
	if instance_mutex_exists():
		return "a game with the instance name %r is running (the engine's mutex %s exists)" % (
			INSTANCE, instance_mutex_name())
	return ""


# ---------------------------------------------------------------------------------------------
# The built binaries.

def deploy_binaries():
	"""Copies the freshly built binaries over the ones of the game copy.

	Only an .exe or .dll of binaries/Release that already exists in <GAME_ROOT>/bin is
	copied, and only when its size or time differs; files the build does not produce (the
	DXVK d3d9.dll among them) are never touched. Returns the names copied.
	"""
	copied = []
	for name in sorted(os.listdir(BUILT_DIR)):
		if not name.lower().endswith((".exe", ".dll")):
			continue
		source = os.path.join(BUILT_DIR, name)
		target = os.path.join(GAME_ROOT, "bin", name)
		if not os.path.isfile(target):
			continue
		built, deployed = os.stat(source), os.stat(target)
		if built.st_size == deployed.st_size and abs(built.st_mtime - deployed.st_mtime) < 2.0:
			continue
		try:
			shutil.copy2(source, target)
		except OSError as error:
			raise RuntimeError("cannot copy %s into %s (is a build or the game still running?): %s"
				% (name, os.path.dirname(target), error))
		copied.append(name)
	return copied


def binary_stamps():
	"""{name: (size, modification time in ns)} of the .exe and .dll files of binaries/Release."""
	stamps = {}
	for name in sorted(os.listdir(BUILT_DIR)):
		if name.lower().endswith((".exe", ".dll")):
			status = os.stat(os.path.join(BUILT_DIR, name))
			stamps[name] = (status.st_size, status.st_mtime_ns)
	return stamps


def prepare_binaries():
	"""Deploys the built binaries for a scenario and remembers what was built at that time.

	The binaries are deployed once per scenario, before its first game start, so that every
	run of the scenario uses one build. Returns the names copied.
	"""
	global _binaries
	_binaries = binary_stamps()
	return deploy_binaries()


def binaries_changed():
	"""The names in binaries/Release that changed since prepare_binaries(), sorted.

	A build that finishes while a scenario runs does not reach the game copy any more, so
	the runs stay comparable; but they no longer describe what is built, and the scenario
	fails with a line that says so.
	"""
	if _binaries is None:
		return []
	now = binary_stamps()
	return sorted(name for name in set(_binaries) | set(now) if _binaries.get(name) != now.get(name))


# ---------------------------------------------------------------------------------------------
# What a scenario installs, and its removal.

def install_scripts(files):
	"""Installs replayer scripts: {path relative to <GAME_ROOT>/gamedata/config: source path}.

	At the first install of a name an existing file of that name is moved to
	<name>.tas_harness_backup; cleanup() removes the installed file and puts the original
	back. A second install of a name only replaces the installed file and leaves the
	original's backup alone. A backup left behind by an interrupted run is the original, so
	it is kept and the stale installed file is replaced.
	"""
	for relative, source in files.items():
		target = os.path.join(game_config_dir(), relative)
		backup = target + BACKUP_SUFFIX
		if target not in _installed_scripts:
			# The move comes before the note: a move that fails must leave nothing for cleanup()
			# to remove, because the file under that name is then still the user's.
			if os.path.exists(target) and not os.path.exists(backup):
				os.replace(target, backup)
			make_dirs(os.path.dirname(target))
			_installed_scripts.append(target)
		shutil.copyfile(source, target)


def find_save(name):
	"""The folder that holds <name>.sav: the private saves folder first, then the user's."""
	for folder in (saves_dir(), os.path.join(USER_APPDATA, "savedgames")):
		if os.path.isfile(os.path.join(folder, name + ".sav")):
			return folder
	raise FileNotFoundError("no save %r in %s or in %s" % (name, saves_dir(), os.path.join(USER_APPDATA, "savedgames")))


def install_saves(files):
	"""Copies saves: {new save name starting with "tas_test": name of an existing save}.

	The existing save is looked for in the private saves folder and then in the user's,
	which is only read. Its .sav and, if present, its .dds are copied into the private
	folder under the new name; cleanup() removes the copies.
	"""
	for name, existing in files.items():
		_copy_save(find_save(existing), existing, name)


def install_user_save(existing, name):
	"""Copies the save <existing> of the user's saves folder (only read) into the private folder as
	<name>, which starts with "tas_test", also when the private folder has a save called <existing>
	(install_saves() would take that one); cleanup() removes the copies. Raises FileNotFoundError
	when the user's folder has no <existing>.sav.

	<name> may also be <existing> itself, for a byte-exact fixture script whose save_name is the
	user's (ruling S-51): the private folder must then hold no <name>.sav or .dds that differs
	from the user's file (FileExistsError, nothing copied); an equal copy (a killed run's) is
	replaced, and cleanup() removes the copies."""
	folder = os.path.join(USER_APPDATA, "savedgames")
	if not os.path.isfile(os.path.join(folder, existing + ".sav")):
		raise FileNotFoundError("no save %r in %s" % (existing, folder))
	_copy_save(folder, existing, name)


def _copy_save(folder, existing, name):
	"""Copies <folder>/<existing>.sav and, if present, its .dds to the private saves folder as <name>.

	<name> starts with tas_test, or is <existing> copied from another folder: then every private
	<name>.sav and .dds must equal its source (FileExistsError before anything is copied).
	"""
	if name == existing:
		if inside_folder(folder, saves_dir()):
			raise ValueError("a save cannot be copied onto itself: %r in %s" % (name, folder))
		for extension in (".sav", ".dds"):
			source = os.path.join(folder, existing + extension)
			target = os.path.join(saves_dir(), name + extension)
			if os.path.exists(target) and not (os.path.isfile(source) and filecmp.cmp(source, target, shallow=False)):
				raise FileExistsError("the private saves folder holds a different %s%s than %s" % (name, extension, folder))
	elif not name.startswith("tas_test"):
		raise ValueError("a test save must have a name starting with tas_test: %r" % name)
	os.makedirs(saves_dir(), exist_ok=True)
	for extension in (".sav", ".dds"):
		source = os.path.join(folder, existing + extension)
		if os.path.isfile(source):
			target = os.path.join(saves_dir(), name + extension)
			if target not in _added_files:
				_added_files.append(target)
			_copied_saves.add(os.path.normcase(os.path.abspath(target)))
			shutil.copyfile(source, target)


def move_config_file_aside(relative):
	"""Moves <GAME_ROOT>/gamedata/config/<relative> to its backup name; cleanup() puts it back.

	For a user's file that must not be there during a run (an active level script at the test
	start, for example). A backup left by an interrupted run is the original and is kept.
	"""
	target = os.path.join(game_config_dir(), relative)
	backup = target + BACKUP_SUFFIX
	if target in _installed_scripts:
		return
	if os.path.exists(target):
		if os.path.exists(backup):
			os.remove(target)
		else:
			os.replace(target, backup)
	_installed_scripts.append(target)


SCRIPT_STATS = re.compile(r"^\s*\[\s*script_stats\s*\]\s*$", re.IGNORECASE)
SECTION = re.compile(r"^\s*\[[^\]]*\]")
STATS_VALUE = re.compile(r"^\s*([A-Za-z_]+)\s*=\s*([^;\r\n]*)")


def _script_stats(text):
	"""(index of the [script_stats] line or -1, {key in lower case: (line index, value in lower case)})."""
	lines = split_lines(text)
	header, values = -1, {}
	for index, line in enumerate(lines):
		if header < 0:
			if SCRIPT_STATS.match(line):
				header = index
			continue
		if SECTION.match(line):
			break
		match = STATS_VALUE.match(line)
		if match and match.group(1).lower() not in values:
			values[match.group(1).lower()] = (index, match.group(2).strip().lower())
	return header, values


def _active_level_script(text, level):
	"""True for a level script of <level> that is not switched off (script_type level, level_hardreload or level_reload,
	level_name = <level>, no autostart = off)."""
	header, values = _script_stats(text)
	return (header >= 0 and values.get("script_type", (0, ""))[1] in ("level", "level_hardreload", "level_reload") and values.get("level_name", (0, ""))[1] == level.lower()
		and values.get("autostart", (0, ""))[1] != "off")


def _autostart_off(text):
	"""The script text with "autostart = off" in [script_stats]: an existing autostart line is replaced, else the
	line goes right after the section line; each keeps the line ending of the line it replaces or follows."""
	lines = split_lines(text)
	header, values = _script_stats(text)
	if "autostart" in values:
		index = values["autostart"][0]
		lines[index] = "autostart = off" + lines[index][len(lines[index].rstrip("\r\n")):]
	else:
		ending = lines[header][len(lines[header].rstrip("\r\n")):] or "\r\n"
		if not lines[header].endswith("\n"):
			lines[header] += ending
		lines.insert(header + 1, "autostart = off" + ending)
	return "".join(lines)


def hide_level_scripts(level):
	"""Switches off the foreign level scripts of <level> for this run without writing them (ruling S-49).

	For every .ltx below <GAME_ROOT>/gamedata/config (sub-folders too) that is an active level script
	of <level>, whose name does not start with tas_test, that this run did not install and whose key
	(its path relative to the config folder) has no file in the private script root
	<APPDATA>/tas_scripts yet, the private-root file of that key is written: the config text with
	autostart = off. The engine runs a valid private-root file in place of the config file of the
	same key, so the script stays off; the file is written through install_appdata_file(), so
	cleanup() removes it, and sweep_overrides() removes it after a killed run. No file of the config
	folder is written, moved or restored.

	Returns the paths of the active level scripts of <level> already in the private root whose names
	do not start with tas_test and that this run did not install; they are not changed. A note is
	printed for every override written and every path returned.
	"""
	root = os.path.join(APPDATA, "tas_scripts")
	config = game_config_dir()
	installed = set(os.path.normcase(os.path.normpath(p)) for p in _installed_scripts)
	for folder, _, names in os.walk(config):
		for name in sorted(names):
			path = os.path.join(folder, name)
			if not name.lower().endswith(".ltx") or name.lower().startswith("tas_test") or os.path.normcase(os.path.normpath(path)) in installed:
				continue
			text = read_text(path)
			if not _active_level_script(text, level):
				continue
			override = os.path.join(root, os.path.relpath(path, config))
			if os.path.exists(override):
				continue
			install_appdata_file(override, _autostart_off(text))
			note("level script %s switched off for this run by the override %s" % (path, override))
	found = []
	for folder, _, names in os.walk(root):
		for name in sorted(names):
			path = os.path.join(folder, name)
			if not name.lower().endswith(".ltx") or name.lower().startswith("tas_test") or path in _added_files:
				continue
			if _active_level_script(read_text(path), level):
				note("an active level script of %s in the private script root: %s" % (level, path))
				found.append(path)
	return found


def install_test(name, text):
	"""Writes the test file <APPDATA>/tas_tests/<name>.txt for the engine's test driver."""
	path = os.path.join(appdata_tests_dir(), name + ".txt")
	make_dirs(appdata_tests_dir())
	if path not in _added_files:
		_added_files.append(path)
	write_text(path, text)


def install_appdata_file(path, text):
	"""Writes a file under the private application data folder (path: absolute, inside APPDATA);
	cleanup() removes it and the folders made for it."""
	make_dirs(os.path.dirname(path))
	if path not in _added_files:
		_added_files.append(path)
	write_text(path, text)


def install_appdata_script(relative, text):
	"""Writes a script into <APPDATA>/tas_scripts/<relative> (the replayer's second script root);
	cleanup() removes it and the folders made for it."""
	target = os.path.join(APPDATA, "tas_scripts", relative)
	make_dirs(os.path.dirname(target))
	if target not in _added_files:
		_added_files.append(target)
	write_text(target, text)


RECOVERY_COPY = re.compile(r"\.ltx\.autosave(\.found\d*)?$", re.IGNORECASE)


def remove_recovery_copies():
	"""Removes the editor's recovery copies of the scripts in <APPDATA>/tas_scripts; returns their paths.

	A scenario that quits with unsaved edits leaves "<script>.autosave", and the next session of
	that script moves it to a found name ("<script>.autosave.found", ".found2", ...;
	TasEdSessionModel.cpp) and offers it: a later scenario would inherit it. Every script in the
	private scripts folder is the harness's: the test scripts (tas_test*), the others a scenario
	installs under fixed names (wizard_bar.ltx, wizard_job.ltx,
	tasjobpv.ltx, the job projects' scripts of job_common) and those the editor made in a test
	run. So the copies of every .ltx script there are removed, and nothing outside that folder;
	run_scenario() calls this before each repetition, so a scenario that wants a copy installs
	it itself.
	"""
	removed = []
	for folder, _, names in os.walk(os.path.join(APPDATA, "tas_scripts")):
		for name in names:
			if RECOVERY_COPY.search(name):
				path = os.path.join(folder, name)
				os.chmod(path, stat.S_IREAD | stat.S_IWRITE)
				os.remove(path)
				removed.append(path)
	return removed


def cleanup():
	"""Removes what the install functions and write_config() added and puts the originals back.

	Every step is tried, also after an earlier one failed, so that one locked file cannot
	leave a test script under the name of a user's script; the first error is raised at the end.
	"""
	errors = []

	def attempt(action, *arguments):
		try:
			action(*arguments)
		except Exception as error:
			errors.append(error)

	def put_back(target):
		if os.path.exists(target + BACKUP_SUFFIX):
			os.replace(target + BACKUP_SUFFIX, target)

	def remove_if_empty(directory):
		if os.path.isdir(directory) and not os.listdir(directory):
			os.rmdir(directory)

	for target in reversed(_installed_scripts):
		attempt(remove_file, target)
		attempt(put_back, target)
	for path in _added_files:
		if original_private_save(path):
			note("kept %s: it was in the private saves folder before the scenario, unchanged" % path)
			continue
		attempt(remove_file, path)
	# The editor's path caches (<script>.path, TasEdSessionSave.cpp CacheFile) under the private
	# scripts folder are the run's own results: a later scenario must not find them.
	scripts = os.path.join(APPDATA, "tas_scripts")
	for folder, _, names in os.walk(scripts, topdown=False):
		for name in names:
			if name.endswith(".path"):
				attempt(remove_file, os.path.join(folder, name))
		if folder != scripts:
			attempt(remove_if_empty, folder)
	for directory in reversed(_created_dirs):
		attempt(remove_if_empty, directory)
	attempt(remove_if_empty, scripts)
	del _installed_scripts[:]
	del _added_files[:]
	del _created_dirs[:]
	_private_saves_before.clear()
	_copied_saves.clear()
	if errors:
		raise errors[0]


def snapshot_private_saves():
	"""Notes size and file time of every file of the private saves folder; run_scenario() calls it
	before each repetition, and cleanup() forgets it.

	A scenario that sets a private save aside (the user's quicksave of the game copy, say), puts a
	stand-in in its place for the run and moves the original back at its end leaves the stand-in's
	path in the list of added files: cleanup() must not delete the original that is back at that
	path (incident R2, F28). A move keeps size and file time, a copy or a game's write does not.
	"""
	_private_saves_before.clear()
	folder = saves_dir()
	if os.path.isdir(folder):
		for name in os.listdir(folder):
			path = os.path.join(folder, name)
			if os.path.isfile(path):
				status = os.stat(path)
				_private_saves_before[os.path.normcase(os.path.abspath(path))] = (status.st_size, status.st_mtime_ns)


def original_private_save(path):
	"""True when path is a file of the private saves folder that was there with this size and file time
	when the scenario began (snapshot_private_saves()) and that _copy_save() did not write."""
	key = os.path.normcase(os.path.abspath(path))
	before = _private_saves_before.get(key)
	if before is None or key in _copied_saves or not os.path.isfile(path):
		return False
	status = os.stat(path)
	return (status.st_size, status.st_mtime_ns) == before


# ---------------------------------------------------------------------------------------------
# One game run.

class RunResult:
	"""One game run: whether the harness had to kill the game, and the engine log it left.

	foreground_samples counts the looks at the foreground window during the run, one every
	0.5 s, and foreground_hits those in which it belonged to the game's process. exit_code is
	the process's exit code (None when unknown). hang is None, "start" or "exit" (see
	run_game()), and hang_file the file with the stacks (also of a game killed at the harness
	timeout). log_copy is the copy of the log under intermediate/tas_tests/logs. ended_itself is
	True when the game ended by itself after a hang was seen (while its stacks were written): the
	harness did not end it, so its exit code counts.
	"""

	def __init__(self, killed, log_text, seconds=0.0, foreground_samples=0, foreground_hits=0, exit_code=None,
			hang=None, hang_file="", log_copy="", ended_itself=False):
		self.killed = killed
		self.log_text = log_text
		self.seconds = seconds
		self.foreground_samples = foreground_samples
		self.foreground_hits = foreground_hits
		self.exit_code = exit_code
		self.hang = hang
		self.hang_file = hang_file
		self.log_copy = log_copy
		self.ended_itself = ended_itself
		self.log_lines = log_text.replace("\r\n", "\n").split("\n")
		if self.log_lines and self.log_lines[-1] == "":
			self.log_lines.pop()

	def lines(self, prefix):
		"""The log lines that start with the prefix, for example "[tas_test]"."""
		return [line for line in self.log_lines if line.startswith(prefix)]

	def driver_finished(self):
		"""True when the test driver reached the end of its file and no wait timed out."""
		lines = self.lines("[tas_test]")
		timed_out = any(line.startswith("[tas_test] TIMEOUT") for line in lines)
		return "[tas_test] done" in lines and not timed_out

	def typed_commands(self):
		"""The commands a person typed into the game's console during the run.

		The engine logs a typed command as "~ <command>"; the test driver does not type. Such
		a run is disturbed: its traces say nothing about the code under test. The engine's
		own warnings with that prefix are left out.
		"""
		return [line[2:] for line in self.lines("~ ") if not line.startswith(ENGINE_TILDE_PREFIXES)]

	def engine_errors(self):
		"""The lines of the engine's error text: "FATAL ERROR" and the "[error]" lines of a fatal error
		or a failed assertion, and "stack trace:" of an unhandled exception (xrCore/xrDebugNew.cpp)."""
		return [line for line in self.log_lines if line.strip() in ENGINE_ERROR_LINES or line.startswith(ENGINE_ERROR_PREFIX)]


def crash_frame(stacks_file):
	"""The first of CRASH_FRAMES in a stacks file of dump_stacks(), matched without regard to case,
	or an empty string (also when the file cannot be read)."""
	try:
		text = read_text(stacks_file).lower()
	except OSError:
		return ""
	found = [(text.find(name.lower()), name) for name in CRASH_FRAMES if name.lower() in text]
	return min(found)[1] if found else ""


def run_problem(result):
	"""Why a run does not count as a finished, undisturbed test, or an empty string.

	How the game ended counts: a run that was neither killed nor ended by the harness after a
	hang must end with exit code 0 (an exit code is unknown only for a stand-in process), and the
	engine's error text (RunResult.engine_errors()) is a problem in any run, named with its first
	line and the log's copy. An exit hang is no reason: the game had finished its test and its
	shutdown (ruling P1:79). That holds only for a hang the harness ended: a game that ended by
	itself after the hang was seen is judged by its exit code, and an exit hang whose stacks show
	a crash (CRASH_FRAMES: an error report or a message box keeps the process alive after the log
	is closed) is a problem.
	"""
	problems = []
	if result.killed:
		problems.append("the game was killed at the harness timeout" + (", stacks in %s" % result.hang_file if result.hang_file else ""))
	driver = result.lines("[tas_test]")
	stopped = [line for line in driver if line.startswith(("[tas_test] TIMEOUT", "[tas_test] ERROR"))]
	not_opened = [line for line in driver if line.startswith("[tas_test] cannot open")]
	if result.hang == "start":
		problems.append("start hang: no log line %.1f s after the start, stacks in %s" % (result.seconds, result.hang_file))
	elif stopped:
		problems.append(stopped[0])
	elif not_opened:
		problems.append(not_opened[0])
	elif not result.log_lines and not result.killed and result.seconds < 2.0:
		problems.append("the engine refused to start: probably another instance is running (exit code %s)"
			% result.exit_code)
	elif not result.log_lines:
		problems.append("the game left no log (it did not start, or it ended before it wrote one)")
	elif not result.driver_finished():
		problems.append("no '[tas_test] done' line in the log")
	refused = bool(problems) and problems[-1].startswith("the engine refused to start")
	ended_by_game = result.hang is None or (result.hang == "exit" and result.ended_itself)
	if not result.killed and ended_by_game and result.exit_code not in (None, 0) and not refused:
		problems.append("the game ended with exit code %s" % result.exit_code)
	if result.hang == "exit" and result.hang_file:
		frame = crash_frame(result.hang_file)
		if frame:
			problems.append("the game hung at its exit in an error report or a crash (%s in the stacks %s)"
				% (frame, result.hang_file))
	errors = [line.strip() for line in result.engine_errors()]
	if errors:
		# The first line, and the first "[error]" line after it when there is one: "FATAL ERROR"
		# alone does not say which.
		named = errors[:1] + [line for line in errors[1:] if line.startswith(ENGINE_ERROR_PREFIX)][:1]
		problems.append("the engine logged an error: %s%s" % ("; ".join(named),
			" (log %s)" % result.log_copy if result.log_copy else ""))
	if result.typed_commands():
		problems.append("typed into the game's console during the run: " + ", ".join(result.typed_commands()))
	return ", ".join(problems)


def foreground_window_pid():
	"""The process that owns the foreground window (0 when there is none). It only looks."""
	user32 = ctypes.windll.user32
	owner = ctypes.c_ulong(0)
	user32.GetWindowThreadProcessId(user32.GetForegroundWindow(), ctypes.byref(owner))
	return owner.value


class ForegroundSampler:
	"""Counts how often the foreground window belongs to one process, the test game.

	The test game is started in the background and must not take the keyboard from the
	person at the machine. The sampler looks every 0.5 s while the game runs; a hit is
	not an error by itself, because a person may click into the window on purpose.
	"""

	def __init__(self, pid, foreground_pid=foreground_window_pid, interval=0.5):
		self.pid = pid
		self.foreground_pid = foreground_pid
		self.interval = interval
		self.samples = 0
		self.hits = 0
		self._stop = threading.Event()
		self._thread = threading.Thread(target=self._loop, daemon=True)

	def sample(self):
		self.samples += 1
		if self.foreground_pid() == self.pid:
			self.hits += 1

	def _loop(self):
		while not self._stop.wait(self.interval):
			self.sample()

	def start(self):
		self._thread.start()

	def stop(self):
		self._stop.set()
		self._thread.join()


def foreground_note(scenario, run, result):
	"""The NOTE line of a run in which the test game was in the foreground, else an empty string."""
	if not result.foreground_hits:
		return ""
	return "NOTE %s run %d: the test game was in the foreground in %d of %d samples" % (
		scenario, run, result.foreground_hits, result.foreground_samples)


def game_command():
	"""The command line of a test game.

	-ltx: the test configuration instead of user.ltx. -fsltx: the fsgame file with the
	private application data folder. -tas_instance: a presence mutex of its own, so that the
	user's game and a test game of another name may run next to it. -tas_background: no logo
	window, and the game's window is shown below the others and is never activated. The scenario's
	EXTRA_FLAGS come last.
	"""
	return [game_exe(), "-nointro", "-noprefetch", "-silent_error_mode", "-ltx", CONFIG_NAME,
		"-fsltx", FSGAME_NAME, "-tas_instance", INSTANCE, "-tas_background"] + list(EXTRA_FLAGS)


def game_log_path():
	"""The engine log: xray_<user>.log, else the newest xray_*.log that is not the Lua log."""
	path = os.path.join(logs_dir(), "xray_%s.log" % os.environ.get("USERNAME", ""))
	if os.path.isfile(path):
		return path
	logs = [p for p in glob.glob(os.path.join(glob.escape(logs_dir()), "xray_*.log")) if not p.endswith("_lua.log")]
	return max(logs, key=os.path.getmtime) if logs else None


def symbol_folders():
	"""The folders with the program databases of the deployed build, for the debugger."""
	folders = []
	for folder in (BUILT_DIR, os.path.join(GAME_ROOT, "bin")):
		if any(os.path.isfile(os.path.join(folder, name)) for name in ("XR_3DA.pdb", "xrGame.pdb")):
			folders.append(folder)
	return folders


def hang_file_path():
	"""A new file intermediate/tas_tests/hangs/<scenario>_<time>.txt."""
	folder = os.path.join(OUT_DIR, "hangs")
	os.makedirs(folder, exist_ok=True)
	base = os.path.join(folder, "%s_%s" % (_scenario, time.strftime("%Y%m%d_%H%M%S")))
	path, number = base + ".txt", 1
	while os.path.exists(path):
		number += 1
		path = "%s_%d.txt" % (base, number)
	return path


def dump_stacks(pid, kind, seconds):
	"""Writes the stacks of all threads of a hanging game into a new file; returns its path.

	cdb attaches without stopping the process for good (-pv, noninvasive), prints every
	thread's stack ("~*kv 40") and detaches ("q"). When cdb is missing, fails or does not
	finish within CDB_TIMEOUT_S, the file says so.
	"""
	path = hang_file_path()
	header = "%s hang: %s run %d, pid %d, %.1f s after the start\n" % (kind, _scenario, _run_count + 1, pid, seconds)
	command = [CDB_EXE, "-pv", "-p", str(pid), "-y", ";".join(symbol_folders()), "-c", "~*kv 40; q"]
	if not os.path.isfile(CDB_EXE):
		body = "cdb is missing (%s): no stacks\n" % CDB_EXE
	else:
		try:
			done = subprocess.run(command, capture_output=True, text=True, errors="replace", timeout=CDB_TIMEOUT_S)
			body = "%s\nexit code %s\n%s%s" % (subprocess.list2cmdline(command), done.returncode, done.stdout, done.stderr)
		except subprocess.TimeoutExpired as error:
			output = error.stdout or b""
			if isinstance(output, bytes):
				output = output.decode("latin-1")
			body = "%s\ncdb did not finish within %d s; its output so far:\n%s" % (
				subprocess.list2cmdline(command), CDB_TIMEOUT_S, output)
		except OSError as error:
			body = "cdb could not be started (%s): %s\n" % (CDB_EXE, error)
	write_text(path, header + body)
	return path


class LogWatch:
	"""Reads the engine log of the running game whenever the file changes.

	The engine rewrites the whole file at every flush, so a read can catch it half written or
	empty; a half-written read is not kept as the file's state, and the next look reads it
	again. An empty read never replaces text already read, so the text is empty only while
	no text has ever been read.
	"""

	def __init__(self, started):
		self.started = started
		self.key = None
		self.text = ""

	def look(self):
		path = game_log_path()
		try:
			status = os.stat(path) if path else None
		except OSError:
			status = None
		if status is None or status.st_mtime < self.started:
			return self.text
		key = (path, status.st_mtime_ns, status.st_size)
		if key != self.key:
			try:
				text = read_text(path)
			except OSError:
				return self.text
			if not text and self.text:
				self.key = None		# the file is being rewritten; keep what was read
				return self.text
			self.text = text
			self.key = key if len(text) == status.st_size else None
		return self.text


def start_hang_seen(age_s, cpu_s, text_seen):
	"""True when a game of this age hangs at its start.

	age_s is the seconds since the start, cpu_s the processor seconds (kernel plus user) the
	process has used, or None when they cannot be read, text_seen whether any log text was
	read. Log text means no start hang. Otherwise the game hangs when it is START_HANG_S old,
	or when it is START_CPU_CHECK_S old and has used less than START_CPU_MIN_S processor
	seconds. None never decides a hang: then only the START_HANG_S rule holds.
	"""
	if text_seen:
		return False
	if age_s >= START_HANG_S:
		return True
	return cpu_s is not None and age_s >= START_CPU_CHECK_S and cpu_s < START_CPU_MIN_S


class _FILETIME(ctypes.Structure):
	_fields_ = [("low", ctypes.c_uint32), ("high", ctypes.c_uint32)]


def process_cpu_seconds(process):
	"""The processor seconds (kernel plus user) the process has used, or None when they cannot be read.

	Reads GetProcessTimes on the handle subprocess.Popen holds; a process without one (a
	stand-in of the unit tests) or a failed call gives None.
	"""
	handle = getattr(process, "_handle", None)
	if handle is None or not hasattr(ctypes, "windll"):
		return None
	times = [_FILETIME() for _ in range(4)]
	try:
		ok = ctypes.windll.kernel32.GetProcessTimes(ctypes.c_void_p(int(handle)), *[ctypes.byref(t) for t in times])
	except Exception:
		return None
	if not ok:
		return None
	kernel, user = times[2], times[3]
	return ((kernel.high << 32 | kernel.low) + (user.high << 32 | user.low)) / 1e7


def cpu_profile_text(samples, first_text_s):
	"""The part of a start's NOTE line with its processor seconds at CPU_SAMPLE_S and its first log text."""
	values = ["%d s %s" % (age, "n/a" if cpu is None else "%.2f" % cpu) for age, cpu in samples]
	first = "none" if first_text_s is None else "%.1f s" % first_text_s
	return "cpu %s, first log text %s" % (" ".join(values) if values else "-", first)


def shutdown_logged(text):
	"""True when the log holds the driver's last line and, after it, the engine's shutdown."""
	done = text.find(DRIVER_DONE_LINE)
	return done >= 0 and text.find(SHUTDOWN_LINE, done) >= 0


def run_game_once(timeout_s=240, kill_when=None, on_line=None):
	"""Runs the game once with tas_test.ltx and returns a RunResult.

	Refuses to start when a game runs from this game copy or with this instance name. The
	built binaries are deployed before the first run of a scenario; a later run refuses to
	start when binaries/Release has changed since. Waits for the game to end by itself (the
	test file ends in "quit") and kills it after timeout_s seconds. The engine writes its
	log only at a flush and at exit. Before the start the engine log xray_<USERNAME>.log of
	the private logs folder is removed (the previous run's copy was kept); no other file is
	removed. A log older than this run counts as no log, so a game that never writes one
	cannot pass off the previous game's log as its own. The log is also copied to
	intermediate/tas_tests/logs/<scenario>_<n>.log.

	While the game runs the log is read every POLL_S seconds. A start hang is what
	start_hang_seen() says: no log text ever read and either START_HANG_S seconds gone or, from
	START_CPU_CHECK_S seconds on, less than START_CPU_MIN_S processor seconds used. The NOTE
	line of the start gives its processor seconds at CPU_SAMPLE_S and when its first log text
	was read. The driver's last line and the engine's
	shutdown in the log with the process alive EXIT_HANG_S seconds later is an exit hang.
	For both the stacks are written (dump_stacks()) and then the process is ended. With
	kill_when the process is ended as soon as the log holds that text (an interrupted game).
	on_line maps a text to a function without arguments: the function is called once, while the
	game runs, as soon as the log holds that text (a change the harness makes from outside, for
	example to a file the game has open; the test file flushes its log at that line and then waits
	a few seconds). A key may also be a function of the log's text that returns True (go_when).
	"""
	global _run_count
	reason = game_refusal()
	if reason:
		raise RuntimeError(reason + "; a test game is started only when its game copy and instance name are free")
	prepare_appdata()
	if _binaries is None:
		deployed = prepare_binaries()
		if deployed:
			note("deployed " + ", ".join(deployed))
	elif binaries_changed():
		raise RuntimeError("binaries/Release changed while the scenario ran (%s): its runs would not belong to one build"
			% ", ".join(binaries_changed()))
	remove_file(os.path.join(logs_dir(), "xray_%s.log" % os.environ.get("USERNAME", "")))
	slot = tas_game_slot.acquire(INSTANCE, note) if tas_game_slot else None	# one test game at a time on this machine
	started = time.time()
	process = None
	foreground = None
	try:
		# The slot wait can take minutes: a game started by hand from this copy in that time is
		# seen here, before the test game would run beside it.
		reason = game_refusal()
		if reason:
			raise RuntimeError(reason + " (after the wait for the game slot); a test game is started only when its game"
				" copy and instance name are free")
		process = subprocess.Popen(game_command(), cwd=GAME_ROOT)
		if tas_game_slot and not tas_game_slot.tie_to_harness(process):	# the game ends with this harness, however it ends
			note("%s run %d: the game could not be tied to the harness: it outlives a harness ended from outside"
				% (_scenario, _run_count + 1))
		foreground = ForegroundSampler(process.pid)
		foreground.start()
	except BaseException:
		if foreground:
			foreground.stop()
		if process is not None and process.poll() is None:
			process.kill()
			process.wait()
		if tas_game_slot:
			tas_game_slot.release(slot)
		raise
	killed = False
	hang, hang_file = None, ""
	ended_itself = False
	watch = LogWatch(started)
	shutdown_at = None
	samples = []
	first_text_s = None
	pending = dict(on_line or {})
	try:
		while process.poll() is None:
			now = time.time()
			if now - started >= timeout_s:
				# A hang in the middle of the run, or at the exit before the engine's last flush:
				# its stacks are kept as those of the two hangs above are.
				killed = True
				hang_file = dump_stacks(process.pid, "timeout", now - started)
				note("%s run %d: killed at the harness timeout of %d s, stacks in %s" % (_scenario, _run_count + 1,
					timeout_s, hang_file))
				break
			text = watch.look()
			if text and first_text_s is None:
				first_text_s = now - started
			cpu = None
			if not text or len(samples) < len(CPU_SAMPLE_S):
				cpu = process_cpu_seconds(process)
			while len(samples) < len(CPU_SAMPLE_S) and now - started >= CPU_SAMPLE_S[len(samples)]:
				samples.append((CPU_SAMPLE_S[len(samples)], cpu))
			for line_text in [t for t in pending if (t(text) if callable(t) else t in text)]:
				if not callable(line_text):
					note("%s run %d: the line %r, acting from outside" % (_scenario, _run_count + 1, line_text))
				pending.pop(line_text)()
			if kill_when and kill_when in text:
				# A test of an interrupted game: it is ended the moment this line is in its log.
				killed = True
				note("%s run %d: ended at the line %r" % (_scenario, _run_count + 1, kill_when))
				break
			if start_hang_seen(now - started, cpu, bool(text)):
				hang = "start"
			elif shutdown_at is None and shutdown_logged(text):
				shutdown_at = now
			elif shutdown_at is not None and now - shutdown_at >= EXIT_HANG_S:
				hang = "exit"
			if hang:
				if process.poll() is None:
					hang_file = dump_stacks(process.pid, hang, now - started)
					_hangs.append((hang, hang_file))
					note("%s run %d: %s hang, stacks in %s" % (_scenario, _run_count + 1, hang, hang_file))
				else:
					hang = None		# it ended by itself after all
				break
			time.sleep(POLL_S)
	finally:
		# Also when the harness itself is interrupted: the game must not outlive it.
		foreground.stop()
		if process.poll() is None:
			process.kill()
			process.wait()
		elif hang == "exit":
			ended_itself = True		# it ended by itself while its stacks were written: its exit code counts
		if tas_game_slot:
			tas_game_slot.release(slot)
	seconds = time.time() - started
	_starts.append((seconds, hang))

	log_path = game_log_path()
	log_text = ""
	if log_path and os.path.getmtime(log_path) >= started:
		log_text = read_text(log_path)
	_run_count += 1
	copy = os.path.join(OUT_DIR, "logs", "%s_%d.log" % (_scenario, _run_count))
	os.makedirs(os.path.dirname(copy), exist_ok=True)
	write_text(copy, log_text)
	note("%s run %d: %.1f s, exit code %s, killed %s, hang %s, %s, foreground %d of %d samples, log %s" % (_scenario,
		_run_count, seconds, process.returncode, killed, hang, cpu_profile_text(samples, first_text_s), foreground.hits,
		foreground.samples, copy))
	result = RunResult(killed, log_text, seconds, foreground.samples, foreground.hits, process.returncode, hang, hang_file,
		copy, ended_itself)
	if foreground_note(_scenario, _run_count, result):
		print(foreground_note(_scenario, _run_count, result), flush=True)
	return result


def go_when(name, marker, condition):
	"""A pair for on_line that ends "@until <ms> <name> <command>" of the test file: as soon as condition(lines) is true for the
	lines of the log behind the last line "[tas_test] <marker>". A test waits this way for what it asks for and not for a time that
	a busy PC does not keep."""
	path = os.path.join(appdata_tests_dir(), name + ".go")
	remove_file(path)
	line = "[tas_test] " + marker

	def seen(text):
		if line not in text:
			return False
		lines = text.splitlines()
		at = [i for i, l in enumerate(lines) if l == line]
		return bool(at) and bool(condition(lines[at[-1] + 1:]))

	return seen, lambda: write_text(path, "")


def run_game(timeout_s=240, kill_when=None, on_line=None):
	"""run_game_once(), started again after a start hang, at most START_ATTEMPTS starts in all.

	The engine's start can deadlock (a loader lock against COM's initialisation in xrCore,
	see the report of the determinism round); that is no verdict on the test. A start hang
	that is followed by another start is kept in _hangs as "start-retried" (run_scenario
	prints a WARN line for it); the last attempt's start hang stays a failed run.
	"""
	for attempt in range(1, START_ATTEMPTS + 1):
		result = run_game_once(timeout_s, kill_when, on_line)
		if result.hang != "start" or attempt == START_ATTEMPTS:
			return result
		_hangs[-1] = ("start-retried", _hangs[-1][1])
		if _starts:
			_starts[-1] = (_starts[-1][0], "start-retried")


# ---------------------------------------------------------------------------------------------
# Traces.

def trace_path(name):
	"""Where the game writes the trace of "tas_trace <name>"."""
	return os.path.join(logs_dir(), "tas_trace_%s.txt" % name)


def compare_traces(a, b):
	"""Compares two trace files; returns the exit code and the first line of tools/tas_trace_compare.py."""
	for path in (a, b):
		if not os.path.isfile(path):
			return 4, "trace not found: %s" % path
	done = subprocess.run([sys.executable, COMPARE_TOOL, a, b], capture_output=True, text=True)
	lines = (done.stdout or done.stderr).splitlines()
	return done.returncode, lines[0] if lines else ""


def identical_traces(a, b):
	"""(ok, first line of the compare tool); two traces without a record are not a pass.

	Two empty traces are identical for the compare tool, for example when a script parses
	to nothing in every load. They prove nothing.
	"""
	code, line = compare_traces(a, b)
	if code == 0 and line.startswith("identical: 0 records"):
		return False, line + " (traces without a record prove nothing)"
	return code == 0, line


def trace_records(path):
	"""The record count of a trace file from its closing line "# end records=<n> ...", else None."""
	if not os.path.isfile(path):
		return None
	match = None
	for line in read_text(path).splitlines():
		match = re.match(r"# end records=(\d+)\b", line) or match
	return int(match.group(1)) if match else None


def kept_trace_path(name, label):
	"""Where keep_trace(name, label) puts a trace."""
	return os.path.join(OUT_DIR, "traces", "%s_%s.txt" % (label, name))


def keep_trace(name, label):
	"""Moves the trace of a run out of the game's logs folder; returns its new path.

	The path is intermediate/tas_tests/traces/<label>_<name>.txt. A file left there by an
	earlier harness run is removed first, so a run that wrote no trace cannot pass for one.
	"""
	kept = kept_trace_path(name, label)
	remove_file(kept)
	if os.path.isfile(trace_path(name)):
		os.makedirs(os.path.dirname(kept), exist_ok=True)
		shutil.move(trace_path(name), kept)
	return kept


# ---------------------------------------------------------------------------------------------
# Screenshots. "tas_editor_ui screenshot <name>" writes <APPDATA>/screenshots/tas_test_<name>.tga,
# an uncompressed TGA of 24 or 32 bits per pixel; the engine's own "screenshot" refuses a windowed
# game. Read with the standard library only.

def screenshots_dir():
	return os.path.join(APPDATA, "screenshots")


def newest_screenshot(prefix="tas_test_"):
	"""The newest .tga file in the screenshots folder whose name starts with prefix, else None."""
	paths = glob.glob(os.path.join(screenshots_dir(), prefix + "*.tga"))
	return max(paths, key=os.path.getmtime) if paths else None


def load_image(path):
	"""An uncompressed true-colour TGA as a dict: width, height and rows, a list of rows from the
	top, each a bytes object of R, G, B triples. None when the file is missing or not such a TGA."""
	if not path or not os.path.isfile(path):
		return None
	with open(path, "rb") as f:
		data = f.read()
	if len(data) < 18:
		return None
	id_length, colour_map, kind = data[0], data[1], data[2]
	width = data[12] | (data[13] << 8)
	height = data[14] | (data[15] << 8)
	bits, descriptor = data[16], data[17]
	if colour_map != 0 or kind != 2 or bits not in (24, 32) or width == 0 or height == 0:
		return None
	step = bits // 8
	start = 18 + id_length
	if len(data) < start + width * height * step:
		return None
	rows = []
	for y in range(height):
		row = data[start + y * width * step:start + (y + 1) * width * step]
		rgb = bytearray(width * 3)
		rgb[0::3] = row[2::step]
		rgb[1::3] = row[1::step]
		rgb[2::3] = row[0::step]
		rows.append(bytes(rgb))
	if not descriptor & 0x20:
		rows.reverse()		# stored from the bottom row up
	return {"width": width, "height": height, "rows": rows}


def pixel(image, x, y):
	"""(r, g, b) of the pixel in column x, row y (from the top) of a load_image() picture."""
	row = image["rows"][y]
	return row[x * 3], row[x * 3 + 1], row[x * 3 + 2]


def write_png(image, path):
	"""Writes a load_image() picture as an 8-bit RGB PNG file (for looking at it)."""
	import struct
	import zlib

	def chunk(kind, body):
		return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

	raw = b"".join(b"\x00" + row for row in image["rows"])
	header = struct.pack(">IIBBBBB", image["width"], image["height"], 8, 2, 0, 0, 0)
	os.makedirs(os.path.dirname(path), exist_ok=True)
	with open(path, "wb") as f:
		f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


# ---------------------------------------------------------------------------------------------
# What scenarios share.

def early_modes(options, default):
	"""The autostart modes a baseline scenario runs: the --early option, else its default.

	"0" is the autostart after the precache and the settle check, "1" the early autostart
	(tas_replayer_level_scripts_early); "both" gives both, in that order.
	"""
	choice = getattr(options, "early", None) or default
	return ["0", "1"] if choice == "both" else [choice]


def reload_checks(prefix, label, test, overrides, traces, finished_line="[tas_replayer] script finished", results=None, kept=()):
	"""Runs a reload test in two game starts; returns its four (ok, text) checks.

	The test file loads one save three times per game start, from the main menu (a full
	load) and twice on the loaded level (same-level loads), and arms one trace for the
	script that autostarts after each load; traces names the three in that order. The
	first run's traces are compared with each other, and its full load with the second
	run's. The fourth check is that both runs ended by themselves, undisturbed, with every
	script finished: finished_line is the log line each of the three scripts leaves at its
	end; None leaves the count out (a test that stops its scripts itself checks their
	length another way). When results is a list, the RunResult of both runs is appended to it.
	kept names further files of the logs folder written like traces ("tas_trace_<name>.txt", for
	example the "@conditions" files of the test driver): they are kept per run like the traces,
	at kept_trace_path(name, "<label>_run<n>"), and not compared here.
	"""
	full, quick1, quick2 = traces
	runs = []
	for run in (1, 2):
		write_config(overrides, test)
		for name in tuple(traces) + tuple(kept):
			keep_trace(name, "stale")
		result = run_game()
		for name in kept:
			keep_trace(name, "%s_run%d" % (label, run))
		kept_traces = dict((name, keep_trace(name, "%s_run%d" % (label, run))) for name in traces)
		runs.append((result, kept_traces))
		if results is not None:
			results.append(result)
	(first, traces1), (second, traces2) = runs

	checks = []
	for text, a, b in (
			("full(run1) == quick1(run1)", traces1[full], traces1[quick1]),
			("quick1(run1) == quick2(run1)", traces1[quick1], traces1[quick2]),
			("full(run1) == full(run2)", traces1[full], traces2[full])):
		ok, line = identical_traces(a, b)
		checks.append((ok, prefix + text if ok else "%s%s: %s" % (prefix, text, line)))

	problems = []
	for index, result in ((1, first), (2, second)):
		problem = run_problem(result)
		finished = len(result.lines(finished_line)) if finished_line is not None else len(traces)
		if not problem and finished != len(traces):
			problem = "%d of %d scripts finished" % (finished, len(traces))
		if problem:
			problems.append("run%d: %s" % (index, problem))
	text = prefix + "driver finished without timeout"
	checks.append((not problems, text if not problems else "%s: %s" % (text, "; ".join(problems))))
	return checks


# ---------------------------------------------------------------------------------------------
# Scenarios and the command line.

_scenario_helpers = {}


def scenario_helper(name):
	"""The helper module <name> of the scenario folder (a module without NAME and run, such as
	job_common), loaded once and shared by every scenario that asks for it."""
	if name not in _scenario_helpers:
		spec = importlib.util.spec_from_file_location("tas_scenario_helper_" + name, os.path.join(SCENARIOS_DIR, name + ".py"))
		module = importlib.util.module_from_spec(spec)
		spec.loader.exec_module(module)
		_scenario_helpers[name] = module
	return _scenario_helpers[name]


def discover_scenarios(folder):
	"""{NAME: module} of the scenario modules in a package folder.

	A module counts when it has NAME and run; anything else in the folder is a helper.
	"""
	scenarios = {}
	for info in pkgutil.iter_modules([folder]):
		if info.ispkg:
			continue
		spec = importlib.util.spec_from_file_location("tas_scenario_" + info.name, os.path.join(folder, info.name + ".py"))
		module = importlib.util.module_from_spec(spec)
		spec.loader.exec_module(module)
		name = getattr(module, "NAME", None)
		if not name or not hasattr(module, "run"):
			continue
		if name in scenarios:
			raise ValueError("two scenario modules are named %r" % name)
		scenarios[name] = module
	return scenarios


def scenario_order(scenarios):
	"""The scenario names in the order "all" runs them: by ORDER (default 100), then by name."""
	return sorted(scenarios, key=lambda name: (getattr(scenarios[name], "ORDER", 100), name))


def hang_summary(hangs):
	"""The text " (<n> exit hang(s), <m> start hang(s))" for a list of (kind, file); empty without a hang."""
	parts = []
	for kind in ("exit", "start"):
		count = sum(1 for hang_kind, _ in hangs if hang_kind.split("-")[0] == kind)
		if count:
			parts.append("%d %s hang%s" % (count, kind, "" if count == 1 else "s"))
	return " (%s)" % ", ".join(parts) if parts else ""


# How game_seconds_line() marks a start that hung; a mark holds no comma, the line's separator.
START_MARKS = {"start-retried": "start-hang-retried", "start": "start-hang", "exit": "exit-hang"}


def game_seconds_line(starts):
	"""The line "game seconds: <total> starts <n> (<s1>, <s2> <mark>, ...)" for a list of (seconds, hang).

	A start that hung is listed with its own seconds and the mark of START_MARKS for its kind
	(a start hang that was started again, the last attempt's start hang, an exit hang); its
	seconds count in the total.
	"""
	total = sum(seconds for seconds, _ in starts)
	parts = ["%.1f%s" % (seconds, " " + START_MARKS[hang] if hang else "") for seconds, hang in starts]
	return "game seconds: %.1f starts %d (%s)" % (total, len(starts), ", ".join(parts))


def game_seconds_table(costs):
	"""The lines of the table printed at the end of "all": one per (name, starts), sorted by total, largest first.

	Columns: total seconds, the seconds of the starts that hung (any kind), starts, name.
	"""
	rows = sorted(((sum(seconds for seconds, _ in starts), sum(seconds for seconds, hang in starts if hang), name,
		len(starts)) for name, starts in costs), key=lambda row: (-row[0], row[2]))
	lines = ["game seconds by scenario (total, hung, starts, scenario):"]
	for total, hung, name, count in rows:
		lines.append("  %8.1f  %8.1f  %3d  %s" % (total, hung, count, name))
	lines.append("  %8.1f  %8.1f  %3d  total" % (sum(row[0] for row in rows), sum(row[1] for row in rows),
		sum(row[3] for row in rows)))
	return lines


def run_scenario(name, module, options, hangs=None, costs=None):
	"""Runs one scenario, options.repeat times, and prints its lines; returns whether all passed.

	Per repetition: the binaries are deployed, the scenario runs, what it installed is
	removed. An exception inside a scenario is one failed line, not the end of the harness.
	After the lines of a repetition comes a "WARN exit hang, stacks in <file>" line per exit
	hang and a "WARN start hang, retried (stacks in <file>)" line per retried start hang; the
	repeat line counts both kinds of start hang and the exit hangs. When hangs is a list, the (kind, file) of every
	hang is appended to it. At the end comes the line of game_seconds_line() for every game
	start of the scenario; when costs is a list, (name, starts) is appended to it.
	"""
	global _scenario, _run_count, _binaries
	_scenario, _run_count = name, 0
	passed = True
	scenario_hangs = []
	del _starts[:]
	for _ in range(options.repeat):
		del _hangs[:]
		checks = []
		try:
			deployed = prepare_binaries()
			if deployed:
				note("deployed " + ", ".join(deployed))
			for path in remove_recovery_copies():
				note("removed the recovery copy %s that an earlier run left" % path)
			snapshot_private_saves()
			checks = list(module.run(sys.modules[__name__], options))
			if not checks:
				checks = [(False, "%s: the scenario returned no check" % name)]
		except Exception as error:
			traceback.print_exc()
			checks.append((False, "%s: %s: %s" % (name, type(error).__name__, error)))
		except BaseException:
			# Ctrl+C or an exit inside the scenario: what it installed must not stay in the game
			# copy (a test main.ltx would autostart in a game the person starts by hand).
			_binaries = None
			del EXTRA_FLAGS[:]
			try:
				cleanup()
			except Exception:
				traceback.print_exc()
			raise
		changed = binaries_changed()
		if changed:
			checks.append((False, "%s: binaries/Release changed while the scenario ran (%s): its runs do not describe one build"
				% (name, ", ".join(changed))))
		_binaries = None
		del EXTRA_FLAGS[:]
		try:
			cleanup()
		except Exception as error:
			traceback.print_exc()
			checks.append((False, "%s: cleanup: %s: %s" % (name, type(error).__name__, error)))
		for ok, text in checks:
			print(("PASS " if ok else "FAIL ") + text, flush=True)
			passed = passed and ok
		for kind, path in _hangs:
			if kind == "exit":
				print("WARN exit hang, stacks in %s" % path, flush=True)
			elif kind == "start-retried":
				print("WARN start hang, retried (stacks in %s)" % path, flush=True)
		scenario_hangs += _hangs
		del _hangs[:]
	if options.repeat > 1:
		print("%s %s repeat %d%s" % ("PASS" if passed else "FAIL", name, options.repeat, hang_summary(scenario_hangs)),
			flush=True)
	print(game_seconds_line(_starts), flush=True)
	if costs is not None:
		costs.append((name, list(_starts)))
	if hangs is not None:
		hangs += scenario_hangs
	return passed


def parse_arguments(argv):
	"""The parsed command line, or None when it is wrong (argparse has then said why)."""
	parser = argparse.ArgumentParser(prog="tas_harness.py",
		description="Unattended in-game tests of the TAS code. A scenario is a module of tools/tas_scenarios.")
	parser.add_argument("scenario", help="the name of a scenario, or all")
	parser.add_argument("--early", choices=("0", "1", "both"), default=None,
		help="autostart modes of the baseline scenarios (default: both for baseline, 1 for baseline_bar)")
	parser.add_argument("--repeat", type=int, default=1, metavar="<n>", help="run each scenario n times")
	parser.add_argument("--record", action="store_true", help="a scenario with golden files rewrites them")
	try:
		options = parser.parse_args(argv)
	except SystemExit:
		return None
	if options.repeat < 1:
		print("tas_harness.py: --repeat needs a number from 1 on", file=sys.stderr)
		return None
	return options


def inside_folder(path, folder):
	"""True when path is folder or lies inside it (normalised, case-insensitive)."""
	path = os.path.normcase(os.path.normpath(os.path.abspath(path)))
	folder = os.path.normcase(os.path.normpath(os.path.abspath(folder)))
	return path == folder or path.startswith(folder.rstrip(os.sep) + os.sep)


def sweep_overrides():
	"""Removes, from the private application-data script root, the files a killed run left for a key of
	the game's config folder that is not a test key (an override of a config script, such as the user's
	barliftroute.ltx, that the editor wrote in a killed run, with its recovery and temporary files): every
	later scenario would run with the user's script overridden. Test keys (tas_test...) are the scenarios'
	own and are left alone."""
	root = os.path.join(APPDATA, "tas_scripts")
	if not os.path.isdir(root):
		return
	for folder, _, files in os.walk(root):
		for name in files:
			at = name.lower().find(".ltx")
			if at <= 0 or name.lower().startswith("tas_test"):
				continue
			relative = os.path.relpath(os.path.join(folder, name[:at + 4]), root)
			config = os.path.join(game_config_dir(), relative)
			if os.path.isfile(config) or os.path.isfile(config + BACKUP_SUFFIX):
				path = os.path.join(folder, name)
				note("removed the override %s that an earlier run left" % path)
				os.chmod(path, stat.S_IREAD | stat.S_IWRITE)
				os.remove(path)


def main(argv):
	"""Runs one scenario, or every scenario for "all"; returns the exit code."""
	options = parse_arguments(argv)
	if options is None:
		return 2
	scenarios = discover_scenarios(SCENARIOS_DIR)
	if options.scenario != "all" and options.scenario not in scenarios:
		print("tas_harness.py: no scenario %r (scenarios: %s)" % (options.scenario, ", ".join(scenario_order(scenarios))),
			file=sys.stderr)
		return 2
	if not re.fullmatch(r"[A-Za-z0-9_]{1,32}", INSTANCE):
		print("tas_harness.py: TAS_INSTANCE must be 1 to 32 letters, digits or underscores: %r" % INSTANCE, file=sys.stderr)
		return 2
	names = scenario_order(scenarios) if options.scenario == "all" else [options.scenario]
	if inside_folder(APPDATA, USER_APPDATA):
		print("tas_harness.py: refused, TAS_APPDATA %s is the user's application data folder %s or lies inside it"
			% (APPDATA, USER_APPDATA), file=sys.stderr)
		return 2

	# Before anything is installed, moved or deployed: is this game copy free? A refused
	# invocation must leave the files of the one that runs alone, so it ends here, without cleanup.
	lock = InvocationLock(lock_path())
	if not lock.acquire():
		print("tas_harness.py: refused, another harness invocation works with %s (lock %s)" % (GAME_ROOT, lock_path()),
			file=sys.stderr)
		return 3
	reason = game_refusal()
	if reason:
		lock.release()
		print("tas_harness.py: refused, %s" % reason, file=sys.stderr)
		return 3
	sweep_overrides()

	failed = []
	hangs = []
	costs = []
	try:
		for name in names:
			if not run_scenario(name, scenarios[name], options, hangs, costs):
				failed.append(name)
	finally:
		lock.release()
	if options.scenario == "all":
		for line in game_seconds_table(costs):
			print(line, flush=True)
		print(("FAILED " + " ".join(failed) if failed else "ALL PASS %d" % len(names)) + hang_summary(hangs), flush=True)
	return 1 if failed else 0


if __name__ == "__main__":
	sys.exit(main(sys.argv[1:]))
