"""The scan of the game's files beside a recording (srm_demo/rec/SrmFileScan.h).

Game 1 (menu): srm_demos_record 1 in the menu, until the scan is done; then a second take of the same process. The scan must end
with every archive, extent and loose file, both takes must be closed and hold the sealed stream with its beat.
Game 2 (level): the recording begins inside a level, the actor stands still. The scan must keep to its limit of 40 MiB per
second, end, and leave the frames alone: the mean time of a frame while it runs against the time behind its end, both from the
FRAME records of one take. The game ends 45 s after the scan; a busy PC may need twice the usual time. The limit for the frames is
wide (FRAMES), because the same game differs by milliseconds with the load of the PC; the line that is printed is for the reader.
Game 3 (quit): the game quits about a second after the start of the first take, with the scan running. The take must be closed,
and the quit must not take longer than one without a scan would.
Game 4 (writer): a program outside of the game holds a copy of the smallest archive open for writing. The game must start and
scan it all the same.
Game 5 (fault): a thread of the game faults while the scan runs. The engine's handler must end the process, and the take must be
there as far as the last seal.
Game 6 (load): the recording begins in the menu and the level is loaded at once, beside the scan at its full speed; when the scan is
done the same save is loaded again. The first load must not take much longer (LOADS).
Game 7 (later): archives and loose files that the engine registers while a take runs. tas_replayer_reload
looks into the folder of the configuration again. The scan must take both.
Game 8 (rest): the scan rests while a level loads, and SCAN says so ("waits for level"); it goes on behind the load, behind a load
that is refused because there is no such save, behind a load in which a second take begins, and behind a disconnect.
The games wait for the state that they ask for, for at most LONG_S seconds: on a full PC the scan only trickles.
SRM_CASES=menu,level,quit,writer,fault,load,later,rest (default: all). SRM_SCAN_SECONDS: how long game 2 waits for the scan (default 450).
TAS_RENDERERS, its first entry (default renderer_r1).
"""
import ctypes
import os
import re
import shutil
import struct
import subprocess
import time

NAME = "srm_demo_file_scan"
ORDER = 445
SCAN = re.compile(r"^srm_demos_test: scan ([a-z ]+), archives (\d+)/(\d+), extents (\d+)/(\d+), MB (\d+)/(\d+), loose files (\d+)/(\d+), (not slowed|slowed), waits for([a-z ]+)$")
PHASE = re.compile(r"^\* phase time: (\d+) ms")
LIMIT = 40 << 20
FRAMES = (1.5, 3.0)		# the scan may make a frame so many times longer, and so many ms more
LOADS = (2.0, 5.0)		# and a load: times, seconds
REST_LEFT_MB = 20		# what a load may let through: the step that was begun, and the time between the end of the rest and the line about it. Without
						# the rest a load of 5 s would let 200 MB through. Not counted in extents: a small one is done in no time
REST_MB = 60
LONG_S = 1200
QUIT_LINE = "[tas_test] scan quit"
QUIT_LIMIT_S = 6.0
FAULT_LINE = "[tas_test] scan fault"


def polls(count, ms):
	lines = []
	for i in range(count):
		lines += ["@wait_ms %d" % ms, "srm_demos_test_scan"]
	return lines


def until(h, waits, name, marker, condition):
	"""The lines that ask for the state of the scan every second until condition(rows behind the line of @log marker) is true."""
	seen, go = h.go_when(name, marker, lambda lines: condition(rows(lines)))
	waits[seen] = go
	return ["@until 1000 %s srm_demos_test_scan" % name]


def is_done(found):
	return bool(found) and found[-1][0] == "done"


def rows(log_lines):
	"""[(state, archives done, archives, extents done, extents, MB done, MB, loose done, loose, slowed,
	what it waits for)]"""
	return [(m.group(1),) + tuple(int(v) for v in m.groups()[1:9]) + (m.group(10) == "slowed", m.group(11).split()) for m in map(SCAN.match, log_lines) if m]


def complete(row):
	return row[0] == "done" and row[1] == row[2] > 0 and row[3] == row[4] > 0 and row[5] == row[6] and row[7] == row[8]


def scan_check(label, found, ms):
	done = next((i for i, row in enumerate(found) if row[0] == "done"), None)
	good = done is not None and complete(found[-1])
	return done, (good, "%s: the scan ends: %s; last: %s" % (label, "after at most %.0f s" % ((done + 1) * ms / 1000.0) if done is not None else "no",
		found[-1] if found else "no line"))


def frame_ms(take, begin_us, end_us):
	"""The mean time of a frame between two moments of a take, from the number of records in the FRAME blocks."""
	blocks = [(t, n) for stream, t, _, _, n in take.blocks if stream == "FRAME" and begin_us <= t < end_us]
	frames = sum(n for _, n in blocks[:-1])
	return (blocks[-1][0] - blocks[0][0]) / 1000.0 / frames if frames else 0.0


def takes_check(c, h, label, want):
	files = c.describe(h, label, c.demo_files(h))
	checks = [(len(files) == want and all(c.sound(take, report) for _, take, report in files), "%s: %d closed takes, nothing dropped: %s"
		% (label, want, "; ".join("%s %s" % (name, report.get("File")) for name, _, report in files) or "none"))]
	checks += [c.sealed_check("%s, take %d" % (label, i + 1), take) for i, (_, take, _) in enumerate(files)]
	return files, checks


def menu(h, c):
	waits = {}
	lines = ["@timeout %d" % LONG_S, "@wait_menu", "@wait_ms 1000", "srm_demos_record 1", "@log scan menu"] + until(h, waits, "scan_menu", "scan menu", is_done) + ["srm_demos_record 0", "@wait_ms 1500",
		"srm_demos_record 1", "@wait_ms 12000", "srm_demos_test_scan", "srm_demos_record 0", "@wait_ms 1500", "@flush", "quit"]
	result = c.play(h, NAME + "_menu", lines, config(c), timeout_s=LONG_S + 100, flags=("-srm_test",), on_line=waits)
	found = rows(result.log_lines)
	checks = [c.ran(h, result, "menu"), scan_check("menu", found, 1000)[1]]
	checks += takes_check(c, h, "menu", 2)[1]
	c.set_aside(h, NAME + "_menu")
	return checks


def config(c):
	return c.base_config(renderer=os.environ.get("TAS_RENDERERS", "renderer_r1").split(",")[0])


def ended(h, result, label):
	"""As c.ran, for a game that ends itself behind the scan, in the middle of the test file (srm_demos_test_scan quit)."""
	problem = h.run_problem(result)
	return (not result.killed and result.exit_code == 0 and not result.engine_errors() and (not problem or "'[tas_test] done'" in problem),
		"%s: the game ran to its end%s" % (label, " (%s)" % problem if problem else ""))


def level(h, c):
	seconds = int(os.environ.get("SRM_SCAN_SECONDS", "450"))
	lines = ["@timeout 700", "@wait_menu", c.load_line(c.SAVE), "@wait_level", "@wait_ms 5000", "srm_demos_record 1", "srm_demos_test_scan quit"] + polls(seconds // 5, 5000) + [
		"@flush", "quit"]
	result = c.play(h, NAME + "_level", lines, config(c), timeout_s=800, flags=("-srm_test", "-tas_test"))
	found = rows(result.log_lines)
	done, check = scan_check("level", found, 5000)
	checks = [ended(h, result, "level"), check]
	files, more = takes_check(c, h, "level", 1)
	checks += more
	if done and files:
		least = found[-1][6] * 1e6 / LIMIT
		checks.append((all(row[9] or row[0] == "not begun" for row in found[:done + 1]) and (done + 1) * 5.0 >= least, "level: at most 40 MiB per second: %d MB need at least %.0f s, done after %d to %d s"
			% (found[-1][6], least, done * 5, done * 5 + 5)))
		take, end = files[0][1], files[0][1].end["t_us"]
		behind = (done + 2) * 5000000
		if end - behind > 20000000:
			running, idle = frame_ms(take, 20000000, done * 5000000), frame_ms(take, behind, end)
			h.note("level: mean time of a frame %.3f ms while the scan runs, %.3f ms behind it (%+.3f ms)" % (running, idle, running - idle))
			checks.append((0 < running < FRAMES[0] * idle + FRAMES[1], "level: a frame takes %.3f ms beside the scan, %.3f ms without" % (running, idle)))
	c.set_aside(h, NAME + "_level")
	return checks


def quit_early(h, c):
	at = []
	lines = ["@timeout 60", "@wait_menu", "@wait_ms 1000", "srm_demos_record 1", "@wait_ms 700", "srm_demos_test_scan", "@log scan quit", "@flush", "@wait_ms 600",
		"srm_demos_test_scan", "quit"]
	result = c.play(h, NAME + "_quit", lines, config(c), flags=("-srm_test",), on_line={QUIT_LINE: lambda: at.append(time.time())})
	took = time.time() - at[0] if at else 0
	found = rows(result.log_lines)
	checks = [c.ran(h, result, "quit"), (bool(found) and found[-1][0] == "runs", "quit: the scan was running: %s" % (found[-1:] or "no line")),
		(0 < took < QUIT_LIMIT_S, "quit: the game has ended %.1f s after the line before it (limit %.0f)" % (took, QUIT_LIMIT_S))]
	checks += takes_check(c, h, "quit", 1)[1]
	c.set_aside(h, NAME + "_quit")
	return checks


def writer(h, c):
	"""The archives of all game copies are links to the same files: the copy that is written to must be a file of its own."""
	names = [n for n in os.listdir(h.GAME_ROOT) if n.lower().startswith("gamedata.db")]
	name = min(names, key=lambda n: os.path.getsize(os.path.join(h.GAME_ROOT, n)))
	path, link = os.path.join(h.GAME_ROOT, name), os.path.join(h.GAME_ROOT, name.replace("gamedata", "link_of_gamedata") + ".kept")
	if os.path.exists(link):
		return [(False, "writer: %s is left from a run before: put it back as %s" % (link, name))]
	os.rename(path, link)
	try:
		shutil.copyfile(link, path)
		with open(path, "r+b"):
			waits = {}
			lines = ["@timeout %d" % LONG_S, "@wait_menu", "@wait_ms 500", "srm_demos_record 1", "@log scan writer"] + until(h, waits, "scan_writer", "scan writer", is_done) + ["@flush", "quit"]
			result = c.play(h, NAME + "_writer", lines, config(c), timeout_s=LONG_S + 100, flags=("-srm_test",), on_line=waits)
	finally:
		if os.path.exists(path):
			os.remove(path)
		os.rename(link, path)
	checks = [c.ran(h, result, "writer"), scan_check("writer", rows(result.log_lines), 1000)[1]]
	checks += takes_check(c, h, "writer", 1)[1]
	c.set_aside(h, NAME + "_writer")
	return checks


def load(h, c):
	"""Two games: the save is loaded right behind the start of the take, and behind the end of the scan."""
	took, checks = [], []
	for name, wait in (("beside", 0), ("behind", 150)):
		lines = ["@timeout 220", "@wait_menu", "@wait_ms 2000", "srm_demos_record 1"] + polls(wait, 1000) + ["srm_demos_test_scan", "@log scan load",
			c.load_line(c.SAVE), "@wait_level", "srm_demos_test_scan", "@flush", "@wait_ms 1000", "quit"]
		result = c.play(h, NAME + "_load_" + name, lines, config(c), flags=("-srm_test", "-tas_test"))
		found = rows(result.log_lines)
		at = result.log_lines.index("[tas_test] scan load") if "[tas_test] scan load" in result.log_lines else 0
		took.append(sum(int(m.group(1)) for m in map(PHASE.match, result.log_lines[at:]) if m) / 1000.0)
		checks += [c.ran(h, result, "load " + name), (len(found) > 1 and (wait or found[-1][0] == "runs"), "load %s the scan: %s" % (name, found[-1:]))]
		if wait and found and found[-1][0] != "done":
			h.note("load: a busy PC, the scan had not ended after %d s: both loads were beside it" % wait)
		checks += takes_check(c, h, "load " + name, 1)[1]
		c.set_aside(h, NAME + "_load_" + name)
	checks.append((0 < took[0] < LOADS[0] * took[1] + LOADS[1], "load: %.1f s beside the scan, %.1f s behind it" % tuple(took)))
	return checks


def rest(h, c):
	"""The scan at its full speed would be done before the last load, so a take is recorded in the level only, where it is slowed."""
	waits, polled = {}, {}

	def mark(name, count=0):
		return ["@log scan " + name, "srm_demos_test_scan"] + polls(count, 1000)

	def moved(name, last):
		"""Waits until the scan has moved again since the part 'last', whose first line on_line reads from the log."""
		def condition(found):
			return bool(found) and polled.get(last) is not None and moves(found[-1], polled[last])
		return ["@log scan waits " + name] + until(h, waits, "scan_" + name.replace(" ", "_"), "scan waits " + name, condition) + mark(name)

	def moves(now, old):
		return "level" not in now[10] and (now[0] == "done" or now[5] > old[5] + REST_MB)

	def keep(name):
		"""The first line of a part, for the condition of the next one."""
		def seen(text):
			polled[name] = (rows(c.section(text.splitlines(), "scan " + name)) or [None])[0]
			return polled[name] is not None
		waits[seen] = lambda: None

	for name in ("loaded", "goes on", "second take", "second goes on"):
		keep(name)
	lines = ["@timeout %d" % LONG_S, "@wait_menu", "@wait_ms 1000", "srm_demos_record 1", "@wait_ms 1500"] + mark("before") + [c.load_line(c.SAVE), "@wait_level"] + mark("loaded", 7) \
		+ moved("goes on", "loaded") + ["load srm_no_such_save", "@wait_ms 7000"] + moved("refused", "goes on") + ["load " + c.SAVE, "@wait_ms 300", "srm_demos_record 0", "srm_demos_record 1",
		"@wait_level"] + mark("second take", 7) + moved("second goes on", "second take") + ["disconnect", "@wait_ms 9000"] + moved("disconnected", "second goes on") + ["@flush", "quit"]
	result = c.play(h, NAME + "_rest", lines, config(c), timeout_s=4 * LONG_S, flags=("-srm_test", "-tas_test"), on_line=waits)
	part = {name: rows(c.section(result.log_lines, "scan " + name)) for name in ("before", "loaded", "goes on", "refused", "second take", "second goes on", "disconnected")}
	checks = [c.ran(h, result, "rest"), (all(part.values()) and part["refused"][-1][0] == "runs", "rest: every part has its lines, and the scan still ran behind the refused load: %s" % (
		part["refused"][-1:] or "no line"))]
	if all(part.values()):
		more = part["loaded"][0][5] - part["before"][0][5]
		checks += [(0 <= more <= REST_LEFT_MB, "rest: %d MB during the load (at most %d)" % (more, REST_LEFT_MB)),
			(any("level" in row[10] for row in part["loaded"]), "rest: SCAN says that it waits for the level: %s" % [row[10] for row in part["loaded"]]),
			(any("level" in row[10] for row in part["second take"]) or part["second take"][0][0] == "done", "rest: also in the take that began in a load: %s" % [row[10] for row in part["second take"]])]
		for name, last in (("goes on", "loaded"), ("refused", "goes on"), ("second goes on", "second take"), ("disconnected", "second goes on")):
			now, old = part[name][-1], part[last][0]
			checks.append((moves(now, old), "rest, %s: the scan moves again: %d MB, then %d, %s, waits for %s" % (
				name, old[5], now[5], now[0], " ".join(now[10]))))
	checks += takes_check(c, h, "rest", 2)[1]
	c.set_aside(h, NAME + "_rest")
	return checks


def archive_of(name, content):
	"""An archive with one entry that is stored as it is."""
	entry = struct.pack("<HIII", 16 + len(name), len(content), len(content), 0) + name + struct.pack("<I", 8)
	return struct.pack("<II", 0, len(content)) + content + struct.pack("<II", 1, len(entry)) + entry


def later(h, c):
	folder = os.path.join(h.GAME_ROOT, "gamedata", "config")
	made = [d for d in (os.path.dirname(folder), folder) if not os.path.isdir(d)]
	files = {os.path.join(folder, "srm_test_later.ltx"): b"; nothing\r\n",
		os.path.join(folder, "srm_test_later.dbz"): archive_of(b"nothing.txt", b"nothing of the game")}
	os.makedirs(folder, exist_ok=True)

	def put():
		for path, content in files.items():
			with open(path, "wb") as f:
				f.write(content)
	try:
		lines = ["@timeout 400", "@wait_menu", "@wait_ms 500", "srm_demos_record 1"] + ["@wait_ms 2000", "srm_demos_test_scan quit", "@log scan later",
			"@flush", "@wait_ms 4000", "tas_replayer_reload"] + polls(300, 1000) + ["@flush", "quit"]
		result = c.play(h, NAME + "_later", lines, config(c), flags=("-srm_test",), on_line={"[tas_test] scan later": put})
	finally:
		for path in files:
			if os.path.exists(path):
				os.remove(path)
		for d in made[::-1]:
			os.rmdir(d)
	found = rows(result.log_lines)
	first, last = found[0] if found else None, found[-1] if found else None
	checks = [ended(h, result, "later"), (bool(first) and complete(last) and last[2] == first[2] + 1 and
		last[8] == first[8] + 1, "later: one more archive, one more loose file: %s, %s" % (first, last))]
	checks += takes_check(c, h, "later", 1)[1]
	c.set_aside(h, NAME + "_later")
	return checks


def fault_now(h):
	"""Starts a thread at address 1 in the test game: an access violation that nobody handles."""
	command = "Get-CimInstance Win32_Process -Filter \"Name='XR_3DA.exe'\" | ForEach-Object { \"$($_.ProcessId)|$($_.ExecutablePath)\" }"
	done = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", command], capture_output=True, text=True, errors="replace", timeout=60)
	kernel32 = ctypes.WinDLL("kernel32")
	kernel32.OpenProcess.restype = kernel32.CreateRemoteThread.restype = ctypes.c_void_p
	for line in done.stdout.splitlines():
		pid, _, path = line.strip().partition("|")
		if path and h.own_games([path], h.GAME_ROOT):
			game = ctypes.c_void_p(kernel32.OpenProcess(0x043A, False, int(pid)))		# create thread, query, memory
			return bool(kernel32.CreateRemoteThread(game, None, 0, ctypes.c_void_p(1), None, 0, None))
	return False


def fault(h, c):
	at = []
	lines = ["@timeout 60", "@wait_menu", "@wait_ms 1000", "srm_demos_record 1", "@wait_ms 1500", "srm_demos_test_scan", "@log scan fault", "@flush", "@wait_ms 30000", "quit"]
	result = c.play(h, NAME + "_fault", lines, config(c), flags=("-srm_test",), on_line={FAULT_LINE: lambda: at.append((fault_now(h), time.time()))})
	took = time.time() - at[0][1] if at else 0
	found = rows(result.log_lines)
	checks = [(bool(found) and found[-1][0] == "runs", "fault: the scan was running: %s" % (found[-1:] or "no line")),
		(bool(at) and at[0][0] and 0 < took < 20, "fault: the game has ended %.1f s after the fault" % took)]
	files = c.describe(h, "fault", c.demo_files(h))
	state = files[0][2].get("File", "") if files else ""
	checks.append((len(files) == 1 and state.startswith("not closed") and not [d for d in files[0][1].damaged if not d.startswith("torn block")],
		"fault: one take, readable up to its last seal: %s" % (state or "none")))
	c.set_aside(h, NAME + "_fault")
	return checks


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	c.set_aside(h, "left_before_" + NAME)
	h.install_saves({c.SAVE: c.SAVE_FROM})
	cases = {"menu": menu, "level": level, "quit": quit_early, "writer": writer, "fault": fault, "load": load, "later": later, "rest": rest}
	checks = []
	for case in os.environ.get("SRM_CASES", ",".join(cases)).split(","):
		checks += cases[case](h, c)
	return checks
