"""The play test's starter: one real game with the real mouse and keyboard, for a tester.

Usage, from the checkout root:
  python tools/tas_playtest.py start [--minutes N] [--mode WxH] [--run-sent] [--game-root <folder>]
  python tools/tas_playtest.py stop [--game-root <folder>]
  python tools/tas_playtest.py status [--game-root <folder>]
  python tools/tas_playtest.py prepare [--clean] [--game-root <folder>]
  python tools/tas_playtest.py send "<console line>" ["<console line>" ...] [--game-root <folder>]

"send" is the tester's console channel: it writes the lines into <data folder>\\tas_tests\\pt.txt,
which the game's own test driver runs on the console command "tas_autotest pt", and prints the
keys that trigger it in the game. "start --run-sent" puts "tas_autotest pt" as the last line of
the play test's configuration, so the lines sent before the start run once the game has read it.
"prepare --clean" first removes what a play test left in the data folder (clean_data_folder()).

The harness (tools/tas_harness.py) starts its games in the background, never activated, driven
by a test file. A play test needs the opposite: a game in the foreground that nothing drives but
the tester. This starter keeps the harness's rules all the same:

- One test game at a time on this machine: it takes the machine-wide game slot
  (tools/tas_game_slot.py) under the instance name "p" and gives it back when the game has ended.
- A private application data folder: the game runs with "-fsltx fsgame_tas.ltx", whose
  $app_data_root$ is <game root>\\_appdata_tas (the data folder). The user's own folder
  C:\\Documents\\Stalker-SHOC is only read.
- The game is tied to the starter (a job object that ends it when the starter ends), so no game
  outlives it.

"start" refuses with one line and exit code 2 when the data folder is the user's own, when a game
of this game root or of the instance "p" runs already, when another starter works with the data
folder, when --minutes is outside 1 to 60, or when the mode does not fit the desktop. Otherwise it
waits for the game slot, guards the user's files (below), deploys the checkout's built binaries,
writes the play test's configuration <data folder>\\tas_playtest.ltx (a copy of <data
folder>\\user.ltx with a window of the given mode and no sound) and starts the game. When the
game's window exists it prints

  play test game started: pid <n>, window <left>,<top> <width>x<height>, ends at <HH:MM>

(the window is the client area, the picture the game draws, in desktop pixels) and writes the
same facts into <data folder>\\logs\\tas_playtest_state.txt. Then it waits until the game ends
by itself, the stop request <data folder>\\logs\\tas_playtest_stop.txt exists ("stop") or the time
is up; in the last two cases it ends the game. A game without its window of the mode's size
START_HANG_S seconds after its start hangs at the start: it is ended and started again, at most
START_ATTEMPTS starts (the harness's numbers), and then the reason is "start hang" with exit code
1; a game that ends before its window is there gives the reason "ended before its window" and
exit code 1. The slot wait and the window wait also end at a stop request. On every way out the user's files are checked and
restored, the slot is given back and the state file is removed, and the last line is

  play test game ended: <reason>, <n> s, user files <unchanged | RESTORED: names>

The guard of the user's files. Before the game starts every user's file of <game
root>\\gamedata\\config (barliftroute.ltx, default_controls.ltx, timer.ltx, everything under misc\\) is
recorded with its size and SHA-256 and copied to <data folder>\\playtest_guard\\. After the game a
file that changed or is gone is put back byte for byte from that copy, a new file under those
names or in misc\\ is moved into <data folder>\\playtest_guard\\added\\, and each such event is a
line "USER FILE RESTORED: <name>" or "ADDED FILE MOVED: <name>" in the output and in <data
folder>\\logs\\tas_playtest_guard.log. The record is kept in <data folder>\\playtest_guard\\pending.txt
until the check is done, so a killed starter's check is run by the next start, stop or prepare
(never while a game of this copy or of the instance "p" runs). The record is written to
pending.txt.tmp and renamed into place, and it ends with the line "end <count> <sha256 of the
lines before it>"; a record that does not parse whole is never acted on: one line says so and
it is moved aside as pending_not_whole_<time>.txt. A file that could not be put back ("USER FILE
NOT RESTORED", "ADDED FILE NOT MOVED") gives exit code 1 and "NOT RESTORED: names" in the last
line, and the next start refuses with exit code 2 while pending.txt is still there.

"stop" writes the stop request whenever a starter runs (its lock is held) and waits up to 30 s;
with no starter it removes a state file left behind and runs a pending check.

"prepare" puts the play test's inputs into the data folder and nowhere else: the fixture saves
tasdev_bar_south, tas_barstrafed and tas_test_base (the harness's copy of cnpptower) into savedgames,
and a copy of the Bar fixture tools\\tas_tests\\scripts\\barlift.ltx (the user's barlift.ltx, bytes
unchanged; its save_name is tas_barstrafed) as tas_scripts\\bar_playtest.ltx (the editor's own
script root) for the tester to work on.

The game starts with the compatibility layer HighDpiAware in its own environment only: display
scaling above 100% would stretch its non-DPI-aware window and its client area never equal the mode.
"""
import argparse
import ctypes
import ctypes.wintypes
import filecmp
import hashlib
import os
import re
import shutil
import stat
import subprocess
import sys
import time

FIRST_COPY = os.path.expanduser(r"~\Documents\stalker-development\SHOC 10000 SRM")
INSTANCE = "p"
PLAYTEST_CONFIG = "tas_playtest.ltx"
DEFAULT_MINUTES = 30
DEFAULT_MODE = "1920x1080"
STOP_WAIT_S = 30
POLL_S = 1.0
# A game without its window of the mode's size h.START_HANG_S seconds after its start hangs at the
# start (the loader deadlock the harness knows); it is ended and started again, at most
# h.START_ATTEMPTS starts.

# The user's files in gamedata\config: these names, and everything under misc\ (barliftroute.ltx
# since the user's rename of 2026-11-21; the old bar.ltx is gone).
USER_FILES = ("barliftroute.ltx", "default_controls.ltx", "timer.ltx")
USER_FOLDERS = ("misc",)

# The fixture saves of the play test: {name in the data folder: name of the source save}. The
# sources are looked for as the harness looks for them (tas_harness.find_save): the data folder
# first, then the user's saves folder, which is only read.
FIXTURE_SAVES = (("tasdev_bar_south", "tasdev_bar_south"), ("tas_barstrafed", "tas_barstrafed"), ("tas_test_base", "cnpptower"))
# The play test's script: a byte copy of the Bar fixture (ruling S-48 of plan 2026-11-21-tas-elevator).
FIXTURE_SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "tas_tests", "scripts", "barlift.ltx")
PLAYTEST_SCRIPT = "bar_playtest.ltx"
# The console channel: "send" writes <data folder>\tas_tests\pt.txt, which the game's own test
# driver runs on "tas_autotest pt" (xr_3da/xrGame/tas_editor/TasTestDriver.cpp).
SEND_NAME = "pt"
# The editor's key table in the data folder (xr_3da/xrGame/tas_editor/TasEdInput.cpp); without it
# the editor uses its default keys.
EDITOR_KEYS = "tas_editor_keys.ltx"


def _setup_environment(argv):
	"""Sets TAS_GAME_ROOT, TAS_APPDATA and TAS_INSTANCE before tas_harness is imported."""
	root = FIRST_COPY
	for index, word in enumerate(argv):
		if word == "--game-root" and index + 1 < len(argv):
			root = argv[index + 1]
		elif word.startswith("--game-root="):
			root = word.split("=", 1)[1]
	root = os.path.normpath(os.path.abspath(root))
	os.environ["TAS_GAME_ROOT"] = root
	os.environ["TAS_APPDATA"] = os.path.join(root, "_appdata_tas")
	os.environ["TAS_INSTANCE"] = INSTANCE


if __name__ == "__main__":
	_setup_environment(sys.argv[1:])
else:
	os.environ.setdefault("TAS_INSTANCE", INSTANCE)
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tas_harness as h		# noqa: E402  (after the environment is set)
import tas_game_slot		# noqa: E402


# ---------------------------------------------------------------------------------------------
# Paths.

def data_dir():
	return h.APPDATA


def logs_dir():
	return os.path.join(data_dir(), "logs")


def state_path():
	return os.path.join(logs_dir(), "tas_playtest_state.txt")


def stop_path():
	return os.path.join(logs_dir(), "tas_playtest_stop.txt")


def guard_dir():
	return os.path.join(data_dir(), "playtest_guard")


def guard_log_path():
	return os.path.join(logs_dir(), "tas_playtest_guard.log")


def starter_lock_path():
	return os.path.join(logs_dir(), "tas_playtest.lock")


def config_dir():
	return os.path.join(h.GAME_ROOT, "gamedata", "config")


def say(text):
	print(text, flush=True)


# ---------------------------------------------------------------------------------------------
# The command line of the game and its configuration.

def game_environment():
	"""The environment of a started game: the parent's plus the HighDpiAware compatibility layer.

	Display scaling above 100% stretches a non-DPI-aware game window, so its client area would
	never equal the mode; the layer marks this one process DPI-aware (no system setting changes).
	"""
	env = dict(os.environ)
	layer = env.get("__COMPAT_LAYER", "")
	if "HighDpiAware" not in layer.split():
		env["__COMPAT_LAYER"] = (layer + " HighDpiAware").strip()
	return env


def game_command():
	"""The harness's command line without -tas_background and with the play test's configuration."""
	command = [word for word in h.game_command() if word != "-tas_background"]
	command[command.index("-ltx") + 1] = PLAYTEST_CONFIG
	command[command.index("-tas_instance") + 1] = INSTANCE
	return command


def playtest_values(mode):
	return {"rs_fullscreen": "off", "vid_mode": mode, "snd_volume_eff": "0", "snd_volume_music": "0"}


def playtest_config_text(text, mode):
	"""user.ltx with the play test's values replaced or added; every other line keeps every byte.

	A line that starts with a key is replaced and keeps its own line ending; a missing key is
	appended with CR LF (a last line without a line ending gets one first).
	"""
	lines = h.split_lines(text)
	for key, value in playtest_values(mode).items():
		found = False
		for index, line in enumerate(lines):
			if h.line_has_key(line, key):
				ending = line[len(line.rstrip("\r\n")):]
				lines[index] = "%s %s%s" % (key, value, ending)
				found = True
		if not found:
			if lines and not lines[-1].endswith("\n"):
				lines[-1] += "\r\n"
			lines.append("%s %s\r\n" % (key, value))
	return "".join(lines)


def write_playtest_config(mode, run_sent=False):
	"""Writes <data folder>\\tas_playtest.ltx new from <data folder>\\user.ltx; with run_sent its last
	line is "tas_autotest pt", so the lines sent before the start run once the game has read it."""
	source = os.path.join(data_dir(), "user.ltx")
	if not os.path.isfile(source):
		user = os.path.join(h.USER_APPDATA, "user.ltx")
		if not os.path.isfile(user):
			raise RuntimeError("no user.ltx in %s nor in %s: the play test would run with the engine's "
				"default key binds" % (data_dir(), h.USER_APPDATA))
		shutil.copyfile(user, source)		# as the harness does (prepare_appdata); the user's file is only read
		say("[tas_playtest] copied %s to %s" % (user, source))
	text = h.read_text(source)
	target = os.path.join(data_dir(), PLAYTEST_CONFIG)
	text = playtest_config_text(text, mode)
	if run_sent:
		text = h.apply_overrides(text, {}, SEND_NAME)
	h.write_text(target, text)
	return target


def prepare_fsgame():
	"""Makes the data folder and <game root>\\fsgame_tas.ltx ready, as the harness does.

	fsgame_tas.ltx is the harness's own file (the copy's fsgame.ltx with the $app_data_root$ line
	pointing at the data folder); it is written only when it is missing or differs. Returns True
	when it was written.
	"""
	os.makedirs(data_dir(), exist_ok=True)
	text = h.fsgame_text(h.read_text(os.path.join(h.GAME_ROOT, "fsgame.ltx")), h.GAME_ROOT, data_dir())
	target = os.path.join(h.GAME_ROOT, h.FSGAME_NAME)
	if os.path.isfile(target) and h.read_text(target) == text:
		return False
	h.write_text(target, text)
	return True


# ---------------------------------------------------------------------------------------------
# Refusals.

def parse_mode(mode):
	"""(width, height) of "WxH", or None."""
	match = re.fullmatch(r"(\d{3,5})x(\d{3,5})", mode or "")
	return (int(match.group(1)), int(match.group(2))) if match else None


def desktop_size():
	"""The size of the primary desktop in physical pixels."""
	user32 = ctypes.windll.user32
	try:
		user32.SetProcessDPIAware()
	except Exception:
		pass
	return user32.GetSystemMetrics(0), user32.GetSystemMetrics(1)


def start_refusal(minutes, mode, desktop, game_refusal, appdata, user_appdata):
	"""Why the play test cannot start, or an empty string. desktop is (width, height)."""
	if h.inside_folder(appdata, user_appdata):
		return "refused: the data folder %s is the user's application data folder %s or lies inside it" % (
			appdata, user_appdata)
	if game_refusal:
		return "refused: " + game_refusal
	if not 1 <= minutes <= 60:
		return "refused: --minutes must be 1 to 60, not %d" % minutes
	size = parse_mode(mode)
	if not size:
		return "refused: --mode must be <width>x<height>, not %r" % mode
	if size[0] > desktop[0] or size[1] > desktop[1]:
		return "refused: the mode %s does not fit the desktop of %dx%d" % (mode, desktop[0], desktop[1])
	return ""


# ---------------------------------------------------------------------------------------------
# The guard of the user's files.

def sha256(path):
	digest = hashlib.sha256()
	with open(path, "rb") as f:
		for block in iter(lambda: f.read(1 << 16), b""):
			digest.update(block)
	return digest.hexdigest()


def user_file_names(folder):
	"""The user's files that exist in a config folder, relative paths with backslashes, sorted."""
	names = [name for name in USER_FILES if os.path.isfile(os.path.join(folder, name))]
	for sub in USER_FOLDERS:
		base = os.path.join(folder, sub)
		for parent, _dirs, files in os.walk(base):
			for name in files:
				names.append(os.path.relpath(os.path.join(parent, name), folder))
	return sorted(names, key=str.lower)


def stamp():
	return time.strftime("%Y%m%d_%H%M%S")


def free_name(path):
	"""path, or path with a time stamp (and a counter) when something is there already."""
	if not os.path.exists(path):
		return path
	base = "%s.%s" % (path, stamp())
	candidate, count = base, 1
	while os.path.exists(candidate):
		count += 1
		candidate = "%s.%d" % (base, count)
	return candidate


def pending_text(record):
	"""The text of pending.txt: one line "<size> <sha256> <name>" per file, sorted, then the end line
	"end <count> <sha256 of the lines before it>", which says that the record is whole."""
	body = "".join("%d %s %s\n" % (size, digest, name) for name, (size, digest) in sorted(record.items()))
	return "%send %d %s\n" % (body, len(record), hashlib.sha256(body.encode("utf-8")).hexdigest())


def write_pending(path, record):
	"""Writes the record to <path>.tmp and renames it into place, so pending.txt is whole or absent."""
	temporary = path + ".tmp"
	with open(temporary, "wb") as f:
		f.write(pending_text(record).encode("utf-8"))
		f.flush()
		os.fsync(f.fileno())
	os.replace(temporary, path)


def parse_pending(data):
	"""(record, "") of the bytes of a whole pending.txt, or (None, why) when it is not whole."""
	try:
		text = data.decode("utf-8")
	except UnicodeDecodeError:
		return None, "not UTF-8"
	if not text:
		return None, "empty"
	if not text.endswith("\n"):
		return None, "the last line is cut"
	lines = text[:-1].split("\n")
	end = lines.pop().split(" ")
	if len(end) != 3 or end[0] != "end":
		return None, "no end line"
	body = "".join(line + "\n" for line in lines)
	if end[1] != str(len(lines)) or end[2] != hashlib.sha256(body.encode("utf-8")).hexdigest():
		return None, "the end line does not match the lines before it"
	record = {}
	for line in lines:
		parts = line.split(" ", 2)
		if (len(parts) != 3 or not parts[0].isdigit() or not re.fullmatch(r"[0-9a-f]{64}", parts[1])
				or not parts[2]):
			return None, "a line cannot be read: %r" % line
		record[parts[2]] = (int(parts[0]), parts[1])
	return record, ""


class Guard:
	"""Records the user's files of a config folder before a game and puts them back after it.

	before() first hashes every file and writes the record to <guard>\\pending.txt, and only then
	makes the guard copies; a completed after() removes pending.txt. A starter that was killed
	leaves pending.txt behind, and the next start, stop or prepare runs the check from it first
	(recover_pending()). The added pass of after() runs only from a complete record: a fault inside
	before() never makes the user's files look added. A guard copy is never overwritten by another
	version (the old one is kept as <name>.<sha256>), and the changed version of a restored file is
	kept under <guard>\\changed\\.
	"""

	def __init__(self, config, guard, log):
		self.config = config
		self.guard = guard
		self.log = log
		self.record = {}		# relative name: (size, sha256)
		self.complete = False	# True when the record holds every user's file

	def pending_path(self):
		return os.path.join(self.guard, "pending.txt")

	def before(self):
		"""Records every user's file and copies it to the guard folder unless an equal copy is there."""
		self.record = {}
		self.complete = False
		record = {}
		for name in user_file_names(self.config):
			source = os.path.join(self.config, name)
			record[name] = (os.path.getsize(source), sha256(source))
		os.makedirs(self.guard, exist_ok=True)
		write_pending(self.pending_path(), record)
		self.record = record
		self.complete = True
		for name, (_size, digest) in sorted(record.items()):
			copy = os.path.join(self.guard, name)
			if os.path.isfile(copy):
				old = sha256(copy)
				if old == digest:
					continue
				aside = copy + "." + old
				if os.path.exists(aside):
					os.remove(copy)
				else:
					os.replace(copy, aside)
			os.makedirs(os.path.dirname(copy), exist_ok=True)
			shutil.copyfile(os.path.join(self.config, name), copy)
		return self.record

	def load_pending(self, out=say):
		"""Takes the record of pending.txt; returns False when there is none or it is not whole.

		A record that does not parse whole (empty, a cut line, no end line, a count or a hash
		that does not match) is never acted on: one line says so, the file is moved aside under
		a name with the time, and the caller goes on as if there were none.
		"""
		path = self.pending_path()
		try:
			with open(path, "rb") as f:
				data = f.read()
		except OSError:
			return False
		record, why = parse_pending(data)
		if record is None:
			aside = free_name(os.path.join(self.guard, "pending_not_whole_%s.txt" % stamp()))
			try:
				os.replace(path, aside)
				where = "the file is now %s" % aside
			except OSError as error:
				where = "the file could not be moved aside (%s)" % error
			out("[tas_playtest] the record %s is not whole (%s): nothing is checked or moved from it; %s"
				% (path, why, where))
			return False
		self.record = record
		self.complete = True
		return True

	def restore(self, name, size, digest):
		"""Puts one file back from its guard copy; returns the event kind."""
		path = os.path.join(self.config, name)
		copy = os.path.join(self.guard, name)
		if not os.path.isfile(copy) or sha256(copy) != digest:
			return "USER FILE NOT RESTORED (no good guard copy)"
		if os.path.isfile(path):
			kept = free_name(os.path.join(self.guard, "changed", name))
			os.makedirs(os.path.dirname(kept), exist_ok=True)
			shutil.copyfile(path, kept)
		os.makedirs(os.path.dirname(path), exist_ok=True)
		shutil.copyfile(copy, path)
		if os.path.getsize(path) != size or sha256(path) != digest:
			return "USER FILE NOT RESTORED (the copy does not match)"
		return "USER FILE RESTORED"

	def after(self, out=say):
		"""Checks every user's file again; returns the list of events, (kind, name).

		Every file is tried even when one fails; each event is logged and printed as it happens.
		"""
		events = []

		def event(kind, name):
			events.append((kind, name))
			try:
				os.makedirs(os.path.dirname(self.log), exist_ok=True)
				with open(self.log, "a", encoding="utf-8") as f:
					f.write("%s %s: %s\n" % (time.strftime("%Y-%m-%d %H:%M:%S"), kind, name))
			finally:
				out("%s: %s" % (kind, name))

		for name, (size, digest) in sorted(self.record.items()):
			path = os.path.join(self.config, name)
			try:
				if os.path.isfile(path) and os.path.getsize(path) == size and sha256(path) == digest:
					continue
				kind = self.restore(name, size, digest)
			except OSError as error:
				kind = "USER FILE NOT RESTORED (%s)" % error
			event(kind, name)
		if self.complete:
			known = set(name.lower() for name in self.record)
			for name in user_file_names(self.config):
				if name.lower() in known:
					continue
				try:
					target = free_name(os.path.join(self.guard, "added", name))
					os.makedirs(os.path.dirname(target), exist_ok=True)
					shutil.move(os.path.join(self.config, name), target)
					kind = "ADDED FILE MOVED"
				except OSError as error:
					kind = "ADDED FILE NOT MOVED (%s)" % error
				event(kind, name)
		if not failed_events(events):
			remove(self.pending_path())
		return events


def recover_pending(guard, out=say):
	"""Runs the check of a starter that did not finish (its pending.txt); returns the events or None."""
	if not guard.load_pending(out):
		return None
	out("[tas_playtest] a starter did not finish its check of the user's files: checking them now")
	events = guard.after(out)
	out("[tas_playtest] user files %s" % guard_summary(events))
	return events


GOOD_EVENTS = ("USER FILE RESTORED", "ADDED FILE MOVED")


def failed_events(events):
	"""The events of a check that did not complete (USER FILE NOT RESTORED, ADDED FILE NOT MOVED)."""
	return [(kind, name) for kind, name in (events or []) if kind not in GOOD_EVENTS]


def guard_summary(events):
	"""unchanged, not checked, or "RESTORED: names" and/or "NOT RESTORED: names (why)", joined by "; "."""
	if events is None:
		return "not checked"
	if not events:
		return "unchanged"
	done, failed = [], []
	for kind, name in events:
		if kind == "USER FILE RESTORED":
			done.append(name)
		elif kind == "ADDED FILE MOVED":
			done.append(name + " (added, moved aside)")
		else:
			failed.append("%s (%s)" % (name, kind))
	parts = []
	if done:
		parts.append("RESTORED: " + ", ".join(done))
	if failed:
		parts.append("NOT RESTORED: " + ", ".join(failed))
	return "; ".join(parts)


# ---------------------------------------------------------------------------------------------
# The game's window.

def window_of(pid):
	"""(left, top, width, height) of the client area of the largest visible window of a process, or None."""
	user32 = ctypes.windll.user32
	found = []
	callback_type = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.wintypes.HWND, ctypes.wintypes.LPARAM)

	def visit(hwnd, _lparam):
		owner = ctypes.wintypes.DWORD()
		user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
		if owner.value == pid and user32.IsWindowVisible(hwnd):
			rect = ctypes.wintypes.RECT()
			user32.GetClientRect(hwnd, ctypes.byref(rect))
			corner = ctypes.wintypes.POINT(0, 0)
			user32.ClientToScreen(hwnd, ctypes.byref(corner))
			found.append((corner.x, corner.y, rect.right - rect.left, rect.bottom - rect.top))
		return True

	user32.EnumWindows(callback_type(visit), 0)
	found = [w for w in found if w[2] > 0 and w[3] > 0]
	return max(found, key=lambda w: w[2] * w[3]) if found else None


def window_text(window):
	return "%d,%d %dx%d" % window if window else "unknown"


def process_alive(pid):
	kernel32 = ctypes.windll.kernel32
	kernel32.OpenProcess.restype = ctypes.c_void_p
	handle = kernel32.OpenProcess(0x1000, 0, pid)		# PROCESS_QUERY_LIMITED_INFORMATION
	if not handle:
		return False
	code = ctypes.wintypes.DWORD()
	kernel32.GetExitCodeProcess(ctypes.c_void_p(handle), ctypes.byref(code))
	kernel32.CloseHandle(ctypes.c_void_p(handle))
	return code.value == 259		# STILL_ACTIVE


# ---------------------------------------------------------------------------------------------
# The state file.

def state_text(pid, window, ends_at):
	line = "play test game started: pid %d, window %s, ends at %s" % (
		pid, window_text(window), time.strftime("%H:%M", time.localtime(ends_at)))
	return "%s\npid %d\nwindow %s\nends_at %d\n" % (line, pid, window_text(window), int(ends_at))


def read_state(path):
	"""{"pid": int, "window": str, "ends_at": int} of a state file, or None."""
	try:
		with open(path, encoding="utf-8") as f:
			lines = f.read().splitlines()
	except OSError:
		return None
	state = {}
	for line in lines[1:]:
		key, _, value = line.partition(" ")
		state[key] = value
	try:
		return {"pid": int(state["pid"]), "window": state.get("window", "unknown"), "ends_at": int(state["ends_at"])}
	except (KeyError, ValueError):
		return None


def remove(path):
	try:
		os.remove(path)
	except OSError:
		pass


# ---------------------------------------------------------------------------------------------
# start

def current_game_refusal():
	try:
		return h.game_refusal()
	except RuntimeError as error:
		return str(error)


class PlayTest:
	"""One play test game. The methods that touch the system are replaced in the unit tests."""

	clock = staticmethod(time.time)
	sleep = staticmethod(time.sleep)

	def __init__(self, minutes, mode, out=say, run_sent=False):
		self.minutes = minutes
		self.mode = mode
		self.run_sent = run_sent
		self.out = out
		self.guard = Guard(config_dir(), guard_dir(), guard_log_path())
		self.process = None

	# What touches the system.
	def acquire_slot(self):
		return tas_game_slot.acquire(INSTANCE, lambda text: self.out("[tas_playtest] " + text))

	def release_slot(self, slot):
		tas_game_slot.release(slot)

	def deploy(self):
		return h.deploy_binaries()

	def write_config(self):
		if prepare_fsgame():
			self.out("[tas_playtest] wrote %s" % os.path.join(h.GAME_ROOT, h.FSGAME_NAME))
		write_playtest_config(self.mode, self.run_sent)

	def launch(self):
		process = subprocess.Popen(game_command(), cwd=h.GAME_ROOT, env=game_environment())
		if not tas_game_slot.tie_to_harness(process):
			self.out("[tas_playtest] warning: the game %d could not be tied to the starter: "
				"a kill of the starter would leave it running" % process.pid)
		return process

	def find_window(self, pid):
		return window_of(pid)

	def end_game(self, process):
		if process.poll() is None:
			process.kill()
			process.wait()

	def game_refusal(self):
		return current_game_refusal()

	# The parts of a run.
	def wait_for_window(self, process, stop_file):
		"""Waits for the game's window of the mode's size.

		Returns (window, None) when it is there, or (None, reason): "ended before its window", "stop request",
		or "start hang" when h.START_HANG_S seconds passed without that window.
		"""
		size = parse_mode(self.mode)
		started = self.clock()
		while process.poll() is None:
			window = self.find_window(process.pid)
			if window and size and (window[2], window[3]) == size:
				return window, None
			if os.path.exists(stop_file):
				return None, "stop request"
			if self.clock() - started >= h.START_HANG_S:
				return None, "start hang"
			self.sleep(POLL_S)
		return None, "ended before its window"

	def wait_for_end(self, process, ends_at, stop_file):
		"""Looks once a second; returns "ended by itself", "stop request" or "time up"."""
		while True:
			if process.poll() is not None:
				return "ended by itself"
			if os.path.exists(stop_file):
				return "stop request"
			if self.clock() >= ends_at:
				return "time up"
			self.sleep(POLL_S)

	def run(self):
		"""Runs the play test game; returns the exit code (0, or 1 after an error, a start hang, a game
		that ended before its window or a check of the user's files that did not complete).

		A stale stop request is removed by command_start right after it took the starter's lock, never
		here: a "stop" written after that is this run's.
		"""
		os.makedirs(logs_dir(), exist_ok=True)
		slot = None
		events = None
		reason = "error"
		started = None
		code = 0
		try:
			slot = self.acquire_slot()
			refusal = self.game_refusal()		# asked again: the slot wait may have taken minutes
			if refusal:
				raise RuntimeError("after the slot wait: " + refusal)
			if os.path.exists(stop_path()):		# "stop" while the starter waited for the slot
				reason = "stop request"
			else:
				self.guard.before()
				deployed = self.deploy()
				if deployed:
					self.out("[tas_playtest] deployed " + ", ".join(deployed))
				self.write_config()
				window = None
				for attempt in range(1, h.START_ATTEMPTS + 1):
					started = self.clock()
					self.process = self.launch()
					window, reason = self.wait_for_window(self.process, stop_path())
					if reason != "start hang":
						break
					self.end_game(self.process)
					self.process = None
					if attempt < h.START_ATTEMPTS:
						self.out("[tas_playtest] start hang: no window of %s %d s after start %d of %d, starting again"
							% (self.mode, h.START_HANG_S, attempt, h.START_ATTEMPTS))
				if reason in ("start hang", "ended before its window"):
					code = 1
				elif window is not None:
					ends_at = started + self.minutes * 60
					text = state_text(self.process.pid, window, ends_at)
					with open(state_path(), "w", encoding="utf-8") as f:
						f.write(text)
					self.out(text.splitlines()[0])
					reason = self.wait_for_end(self.process, ends_at, stop_path())
		except BaseException as error:
			reason = "error: %s: %s" % (type(error).__name__, error)
			code = 1
		finally:
			try:
				if self.process is not None:
					self.end_game(self.process)
			finally:
				try:
					events = self.guard.after(self.out) if (self.guard.record or self.guard.complete) else []
					if failed_events(events):
						code = 1
				except BaseException as error:
					self.out("[tas_playtest] the guard failed: %s: %s" % (type(error).__name__, error))
					events = None
					code = 1
				finally:
					self.release_slot(slot)
					remove(state_path())
					remove(stop_path())
		seconds = int(round(self.clock() - started)) if started is not None else 0
		self.out("play test game ended: %s, %d s, user files %s" % (reason, seconds, guard_summary(events)))
		return code


def not_restored_refusal(guard, events):
	"""The refusal of a start while a check of the user's files has not completed."""
	names = ["%s (guard copy %s)" % (name, os.path.join(guard.guard, name)) for _kind, name in failed_events(events)]
	return ("refused: the user's files are not all back: %s; put them back by hand, then delete %s"
		% (", ".join(names) or "the check did not complete", guard.pending_path()))


def command_start(options):
	game = current_game_refusal()
	refusal = start_refusal(options.minutes, options.mode, desktop_size(), game, data_dir(), h.USER_APPDATA)
	if refusal:
		say(refusal)
		return 2
	os.makedirs(logs_dir(), exist_ok=True)
	lock = h.InvocationLock(starter_lock_path())
	copy_lock = h.InvocationLock(h.lock_path())		# the harness's lock of the game copy
	if not lock.acquire():
		say("refused: another play test starter works with %s (lock %s)" % (data_dir(), starter_lock_path()))
		return 2
	try:
		remove(stop_path())		# a stale request; one written from here on is this run's
		if not copy_lock.acquire():
			say("refused: a harness invocation works with the game copy %s (lock %s)" % (h.GAME_ROOT, h.lock_path()))
			return 2
		try:
			guard = Guard(config_dir(), guard_dir(), guard_log_path())
			events = recover_pending(guard)
			if os.path.exists(guard.pending_path()):
				say(not_restored_refusal(guard, events))
				return 2
			return PlayTest(options.minutes, options.mode, run_sent=bool(getattr(options, "run_sent", False))).run()
		finally:
			copy_lock.release()
	finally:
		lock.release()


# ---------------------------------------------------------------------------------------------
# stop, status

def starter_running():
	"""True while a starter holds the lock of the data folder (from its refusals to its last line)."""
	lock = h.InvocationLock(starter_lock_path())
	if lock.acquire():
		lock.release()
		return False
	return True


def clean_after_dead_starter(out=say):
	"""With no starter running: removes a stale state file and runs a pending check of the user's files."""
	lock = h.InvocationLock(starter_lock_path())
	if not lock.acquire():
		return False
	try:
		state = read_state(state_path())
		if os.path.exists(state_path()) and not (state and process_alive(state["pid"])):
			remove(state_path())
			out("[tas_playtest] removed the state file of a starter that is gone")
		remove(stop_path())
		game = current_game_refusal()
		if game:
			# The game could still write after a restore: the check waits until it has ended.
			if os.path.exists(os.path.join(guard_dir(), "pending.txt")):
				out("[tas_playtest] the pending check of the user's files waits: %s" % game)
		else:
			recover_pending(Guard(config_dir(), guard_dir(), guard_log_path()), out)
	finally:
		lock.release()
	return True


def no_game_left():
	return not starter_running() and not h.instance_mutex_exists()


def command_stop(_options, clock=time.time, sleep=time.sleep):
	if not starter_running():
		clean_after_dead_starter()
		if h.instance_mutex_exists():
			say("no play test starter, but a game with the instance name p runs")
			return 1
		say("no play test game")
		return 0
	os.makedirs(logs_dir(), exist_ok=True)
	with open(stop_path(), "w", encoding="utf-8") as f:
		f.write("stop requested at %s\n" % time.strftime("%H:%M:%S"))
	until = clock() + STOP_WAIT_S
	while clock() < until:
		if no_game_left():
			say("play test game stopped")
			return 0
		sleep(0.5)
	if not h.instance_mutex_exists() and not os.path.exists(state_path()):
		say("stop requested: the starter still waits for the game slot and ends without a game when it gets it")
		return 0
	say("the play test game did not end within %d s" % STOP_WAIT_S)
	return 1


def status_line(state, now, alive, running=False):
	if state and alive:
		left = max(0, int((state["ends_at"] - now + 59) // 60))
		return "play test game: pid %d, %d min left, window %s" % (state["pid"], left, state["window"])
	if running:
		return "play test game: starting (the starter waits for the game slot or the game's window)"
	return "no play test game"


def command_status(_options):
	state = read_state(state_path())
	say(status_line(state, time.time(), bool(state) and process_alive(state["pid"]), starter_running()))
	return 0


# ---------------------------------------------------------------------------------------------
# prepare

def copy_if_needed(source, target):
	"""Copies source to target when target is missing or differs; returns what was done."""
	if os.path.normcase(os.path.abspath(source)) == os.path.normcase(os.path.abspath(target)):
		return "in place"
	if os.path.isfile(target) and filecmp.cmp(source, target, shallow=False):
		return "unchanged"
	existed = os.path.isfile(target)
	os.makedirs(os.path.dirname(target), exist_ok=True)
	shutil.copyfile(source, target)
	return "replaced" if existed else "copied"


def remove_listed(path, out):
	os.chmod(path, stat.S_IREAD | stat.S_IWRITE)
	os.remove(path)
	out("removed %s" % path)


def clean_data_folder(out=say):
	"""Removes what a play test left in the data folder, and nothing else; returns the paths removed.

	- <data folder>\\tas_scripts: every file (overrides such as barliftroute.ltx with their .path,
	  recovery and temporary copies, test projects) but bar_playtest.ltx while it equals the fixture
	  FIXTURE_SCRIPT (prepare then installs it fresh); folders left empty below tas_scripts go too;
	- <data folder>\\savedgames: every save file whose name starts with tas_, except the fixtures
	  that prepare installs;
	- <data folder>\\tas_editor_keys.ltx, the editor's key table: without it the editor uses its
	  default keys.
	Never gamedata, the user's folder or anything outside the data folder.
	"""
	removed = []

	def drop(path):
		remove_listed(path, out)
		removed.append(path)

	scripts = os.path.join(data_dir(), "tas_scripts")
	bar = FIXTURE_SCRIPT
	for parent, _dirs, files in os.walk(scripts, topdown=False):
		for name in sorted(files, key=str.lower):
			path = os.path.join(parent, name)
			fresh = (parent == scripts and name.lower() == PLAYTEST_SCRIPT and os.path.isfile(bar)
				and filecmp.cmp(bar, path, shallow=False))
			if not fresh:
				drop(path)
		if parent != scripts and not os.listdir(parent):
			os.rmdir(parent)
	saves = os.path.join(data_dir(), "savedgames")
	fixtures = set(name.lower() for name, _source in FIXTURE_SAVES)
	if os.path.isdir(saves):
		for name in sorted(os.listdir(saves), key=str.lower):
			path = os.path.join(saves, name)
			stem = os.path.splitext(name)[0].lower()
			if os.path.isfile(path) and name.lower().startswith("tas_") and stem not in fixtures:
				drop(path)
	keys = os.path.join(data_dir(), EDITOR_KEYS)
	if os.path.isfile(keys):
		drop(keys)
	return removed


def prepare(out=say, clean=False):
	"""Puts the play test's inputs into the data folder (after clean_data_folder() with clean);
	returns the exit code."""
	if h.inside_folder(data_dir(), h.USER_APPDATA):
		out("refused: the data folder %s is the user's application data folder or lies inside it" % data_dir())
		return 2
	if clean:
		removed = clean_data_folder(out)
		out("clean: removed %d files" % len(removed))
	saves = os.path.join(data_dir(), "savedgames")
	for name, source_name in FIXTURE_SAVES:
		try:
			folder = h.find_save(source_name)
		except FileNotFoundError as error:
			out("save %s: missing (%s)" % (name, error))
			return 1
		for extension in (".sav", ".dds"):
			source = os.path.join(folder, source_name + extension)
			if not os.path.isfile(source):
				continue
			target = os.path.join(saves, name + extension)
			out("save %s%s: %s (from %s)" % (name, extension, copy_if_needed(source, target), source))
	bar = FIXTURE_SCRIPT
	if not os.path.isfile(bar):
		out("script %s: missing, %s does not exist" % (PLAYTEST_SCRIPT, bar))
		return 1
	target = os.path.join(data_dir(), "tas_scripts", PLAYTEST_SCRIPT)
	if os.path.isfile(target) and not filecmp.cmp(bar, target, shallow=False):
		# The tester's work (and its save_name) is never replaced; delete the file to start over.
		out("script %s: kept (differs from %s)" % (target, bar))
	else:
		out("script %s: %s (from %s)" % (target, copy_if_needed(bar, target), bar))
	return 0


def command_prepare(options):
	clean = bool(getattr(options, "clean", False))
	if h.inside_folder(data_dir(), h.USER_APPDATA):
		return prepare(clean=clean)
	if not clean_after_dead_starter():
		say("refused: a play test starter works with %s; prepare when it has ended" % data_dir())
		return 2
	if clean:
		game = current_game_refusal()
		if game:
			say("refused: %s; prepare --clean when it has ended" % game)
			return 2
	return prepare(clean=clean)


# ---------------------------------------------------------------------------------------------
# send

def send_path():
	return os.path.join(data_dir(), "tas_tests", SEND_NAME + ".txt")


SEND_HOWTO = (
	"In the game: open the console with its key (the one left of 1, ^ on the German keyboard). "
	"The first time type t a s, Tab (it completes to \"tas_autotest \"), p t, Enter: 8 keys. "
	"After that: the console key, Up (check that the recalled line reads tas_autotest pt; Up also "
	"recalls lines starting with ~), Enter: 3 keys. The console key closes the console again.")


def send(lines, out=say):
	"""Writes console lines into <data folder>\\tas_tests\\pt.txt for "tas_autotest pt"; returns the exit code."""
	if h.inside_folder(data_dir(), h.USER_APPDATA):
		out("refused: the data folder %s is the user's application data folder or lies inside it" % data_dir())
		return 2
	lines = [line.strip() for line in lines]
	if not lines or any(not line or "\n" in line or "\r" in line for line in lines):
		out("refused: send needs one or more console lines, none empty and none with a line break")
		return 2
	path = send_path()
	os.makedirs(os.path.dirname(path), exist_ok=True)
	temporary = path + ".tmp"
	h.write_text(temporary, "".join(line + "\r\n" for line in lines))
	os.replace(temporary, path)
	out("wrote %d console line%s to %s:" % (len(lines), "" if len(lines) == 1 else "s", path))
	for line in lines:
		out("  " + line)
	if not h.instance_mutex_exists():
		out("no play test game runs now: the lines run when you trigger them in the next one")
	out(SEND_HOWTO)
	out("They run one per frame; the game logs \"[tas_test] start %s (%d lines)\" and \"[tas_test] done\". "
		"While lines still wait, a second trigger is refused (\"a test is already running\"); a @wait that "
		"lasts longer than its timeout (120 s) quits the game." % (SEND_NAME, len(lines)))
	return 0


def command_send(options):
	return send(options.lines)


# ---------------------------------------------------------------------------------------------

def parse_arguments(argv):
	parser = argparse.ArgumentParser(prog="tas_playtest.py", description="The play test's starter.",
		allow_abbrev=False)		# _setup_environment() sees only the full --game-root
	parser.add_argument("command", choices=("start", "stop", "status", "prepare", "send"))
	parser.add_argument("lines", nargs="*", help="send: the console lines (after -- when one starts with -)")
	parser.add_argument("--minutes", type=int, default=DEFAULT_MINUTES)
	parser.add_argument("--mode", default=DEFAULT_MODE)
	parser.add_argument("--game-root", default=FIRST_COPY)
	parser.add_argument("--clean", action="store_true", help="prepare: first remove what a play test left")
	parser.add_argument("--run-sent", action="store_true",
		help="start: the game runs the lines sent before the start once it has read its configuration")
	try:
		return parser.parse_args(argv)
	except SystemExit:
		return None


def main(argv):
	options = parse_arguments(argv)
	if options is None:
		return 2
	if options.lines and options.command != "send":
		say("refused: only send takes console lines, not %s" % options.command)
		return 2
	return {"start": command_start, "stop": command_stop, "status": command_status,
		"prepare": command_prepare, "send": command_send}[options.command](options)


if __name__ == "__main__":
	sys.exit(main(sys.argv[1:]))
