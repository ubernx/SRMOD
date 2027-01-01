"""One minute of recording on the harness save (design 2026-12-14-srm-demos, L.2 record_smoke, L.3; plan 2026-12-15,
playtests W1 points 1, 2 and 6).

Game 1: srm_demos_record 1 in the menu, the harness save, 60 s of synthetic input (-tas_test), quit. Passes when there is
exactly one take, in demos/_unsaved/, ended by the quit, with the streams of a level (and without any input record
missing), the sealed stream with the number and the sizes of its bundles, no NOTE record, nothing dropped, "consistent, closed" and "developer build" in the verifier's report and no finding. The harness
input needs no excuse: the take carries the feature bit "synthetic input", with which X17 is no finding.
A busy machine can hold the writer back (a watcher raises it when it gets no processor, D.3). X16 lists a gap between two
seals above 3 s, with the files that were hashed late across it. The scenario prints these lines and does not judge them.
Only a gap above 30 s is a finding of X16 and fails the check "no finding". The hook times and the memory below want a quiet
machine.
When the exe is a test build with SRM_DEMO_HOOK_TIMES: the table per hook number and the two limits of L.3.
Memory (srm_demo_common, MEMORY_MIB): the growth of the process's private memory over srm_demos_record 1 in the menu. What comes only at
the first world tick of a level is told beside it: the tables of the game capture (its line at the end of the take) and the mirrors of the
world encoder at their limit. The growth holds whatever
else the process allocates in these seconds, so the menu rests first (MENU_REST_MS): a young menu still loads for some
15 s. Even then a menu without a take can grow by some 30 MiB in one step. So the samples are taken 20 times a second, only
the 2 s count in which the writer starts (recorder_growth), and a result above the limit is measured again in a game of its
own, at most MEMORY_AGAIN times: the smallest counts, because the recorder takes its memory in every game. Before the first
take only this is tested: the writer has not started.
Game 2, the feature off: no writer, no new demo file; srm_demos_info prints the same HEAD as the tool; srm_demos_verify
prints the same state of the file.

Environment: TAS_RENDERERS, its first entry (default renderer_r1; the gates of L.3 are for renderer_r2);
SRM_DEMO_SELFCHECK=1 (srm_demo_common): the self-check of the hooks in game 1, here without lockstep.
"""
import ctypes
import os
import re
import subprocess
import threading
import time

NAME = "srm_demo_record_smoke"
SECONDS = 60
MENU_REST_MS = 20000
MEMORY_AGAIN = 2


RING_MIB = 24				# the writer takes its ring and blob path, 32 MiB, within a few samples
SETTLE_S = 2.0				# and everything else it needs within this time after that


class MemoryWatch:
	"""Samples the private bytes of the test game, from outside: the game must not notice."""
	class Counters(ctypes.Structure):		# PROCESS_MEMORY_COUNTERS_EX
		_fields_ = [("cb", ctypes.c_uint32), ("faults", ctypes.c_uint32)] + [("f%d" % i, ctypes.c_size_t) for i in range(8)] + [
			("private", ctypes.c_size_t)]

	def __init__(self):
		self.rows, self.thread, self.stop = [], None, threading.Event()

	def begin(self, h):
		command = ("Get-CimInstance Win32_Process -Filter \"Name='XR_3DA.exe'\" | ForEach-Object "
			"{ \"$($_.ProcessId)|$($_.ExecutablePath)\" }")
		done = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", command], capture_output=True, text=True,
			errors="replace", timeout=60)
		for line in done.stdout.splitlines():
			pid, _, path = line.strip().partition("|")
			if path and h.own_games([path], h.GAME_ROOT):
				self.thread = threading.Thread(target=self.work, args=(int(pid),), daemon=True)
				self.thread.start()
				return

	def work(self, pid):
		kernel32, psapi = ctypes.WinDLL("kernel32"), ctypes.WinDLL("psapi")
		kernel32.OpenProcess.restype = ctypes.c_void_p
		game = ctypes.c_void_p(kernel32.OpenProcess(0x0400 | 0x0010, False, pid))		# query information, read
		c = self.Counters()
		while game and not self.stop.is_set() and psapi.GetProcessMemoryInfo(game, ctypes.byref(c), ctypes.sizeof(c)):
			self.rows.append((time.monotonic(), c.private / 1048576.0))
			time.sleep(0.05)
		kernel32.CloseHandle(game)

	def end(self):
		self.stop.set()
		if self.thread:
			self.thread.join(5)


def private_bytes(h):
	"""The private bytes of the test game, or None. Asked from outside: the game must not notice. For srm_demo_level_switch."""
	command = ("Get-CimInstance Win32_Process -Filter \"Name='XR_3DA.exe'\" | ForEach-Object "
		"{ \"$($_.PrivatePageCount)|$($_.ExecutablePath)\" }")
	done = subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", command], capture_output=True, text=True,
		errors="replace", timeout=60)
	for line in done.stdout.splitlines():
		size, _, path = line.strip().partition("|")
		if path and h.own_games([path], h.GAME_ROOT):
			return int(size)
	return None


def recorder_growth(rows):
	"""MiB before the writer started and SETTLE_S after it, from samples (seconds, MiB); (0, 0) when they do not show both.
	Only this short time counts, because the menu allocates too."""
	for i in range(4, len(rows)):
		if rows[i][1] - rows[i - 4][1] >= RING_MIB:
			after = [mib for t, mib in rows if t >= rows[i][0] + SETTLE_S]
			return (rows[i - 4][1], after[0]) if after else (0, 0)
	return 0, 0


def memory_lines(c):
	return ["@timeout 240", "@wait_menu", "@wait_ms %d" % MENU_REST_MS, "@log smoke rest", "srm_demos_status",
		"@log smoke memory before", "@flush", "@wait_ms 10000"] + c.selfcheck_lines() + ["srm_demos_record 1",
		"@wait_ms 3000", "@log smoke memory after", "@flush", "@wait_ms 5000"]


def growth_check(label, limit, first, again):
	"""'first': the MiB before and after; 'again': a function that measures them in one more game."""
	tries = [first]
	while len(tries) <= MEMORY_AGAIN and not (all(tries[-1]) and tries[-1][1] - tries[-1][0] <= limit):
		tries.append(again())
	grown = [after - before for before, after in tries if before and after]
	return (bool(grown) and min(grown) <= limit, "%s: private memory over srm_demos_record 1, %.0f s after it: %s MiB (limit %.1f, without what a level adds)"
		% (label, SETTLE_S, ", again ".join("%+.1f" % (g) for g in grown) or "not measured", limit))


def game_one(c):
	return memory_lines(c) + ["@log smoke menu", "srm_demos_status",
		c.load_line(c.SAVE), "@wait_level", "@log smoke level"] + c.play_lines(SECONDS) + [
		"@log smoke played", "srm_demos_status", "@log smoke end", "@flush", "quit"]


def game_two(path):
	return ["@timeout 120", "@wait_menu", "@wait_frames 60", "@log smoke off", "srm_demos_status", "@wait_ms 1000",
		"@log smoke info", "srm_demos_info " + path, "@log smoke verify", "srm_demos_verify " + path, "@wait_ms 6000",
		"@log smoke off end", "@flush", "quit"]


def head_words(text):
	"""Every number, hex word and name of an info text that a HEAD field can hold, in one form for both fronts."""
	fields = {}
	for key, pattern in (
			("take id", r"take id\s+([0-9a-f]{32})"), ("process id", r"process id\s+([0-9a-f]{32})"), ("ordinal", r"ordinal\s+(\d+)"),
			("public key", r"public key 0 \(tag 3\)\s+([0-9a-f]{128})"), ("qpc", r"qpc[= ](\d+)"), ("utc", r"utc[_ ]filetime[= ](\d+)"),
			("fsgame", r"fsgame_sha256=([0-9a-f]{64})"), ("flavour", r"flavour=([0-9a-f]+)"), ("width", r"width=(\d+)"),
			("renderer", r"renderer=(\w+)"), ("cpu", r"cpu=(\S.*\S)"), ("streams", r"streams=(\S+)"), ("command line", r"params=(.*\S)")):
		match = re.search(pattern, text)
		fields[key] = match.group(1) if match else None
	return fields


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	c.set_aside(h, "left_before_" + NAME)
	h.install_saves({c.SAVE: c.SAVE_FROM})
	renderer = os.environ.get("TAS_RENDERERS", "renderer_r1").split(",")[0]
	config = c.base_config(renderer=renderer)
	checks = []
	label = "record_smoke %s" % renderer

	def measured_play(name, lines):
		"""One game whose private bytes are sampled; its result and (MiB before, MiB after) srm_demos_record 1."""
		memory = MemoryWatch()
		played = c.play(h, name, lines, config, flags=("-tas_test",), on_line={
			"[tas_test] smoke memory before": lambda: memory.begin(h), "[tas_test] smoke memory after": memory.end})
		memory.end()
		return played, recorder_growth(memory.rows)

	def again():
		grown = measured_play(NAME + "_memory", memory_lines(c) + ["quit"])[1]
		c.set_aside(h, NAME + "_memory")
		return grown

	first, measured = measured_play(NAME, game_one(c))
	checks.append(c.ran(h, first, label + " game 1"))
	checks += c.selfcheck_checks(label, first.log_lines)
	tables = c.capture_tables(first.log_lines)
	level = (tables or 0) / 1024.0 + c.MIRRORS_MIB
	checks.append((bool(tables), "%s: at the first world tick %s KiB of the game capture and at most %.2f MiB of the world encoder's mirrors"
		% (label, tables, c.MIRRORS_MIB)))
	checks.append((c.status(first.log_lines, "smoke rest").startswith("no take recorded in this process"),
		"%s: the writer has not started before the first take: %s" % (label, c.status(first.log_lines, "smoke rest"))))
	checks.append((c.recording(first.log_lines, "smoke menu") and c.recording(first.log_lines, "smoke played"),
		"%s: recording in the menu (%s) and after the play (%s)" % (label, c.status(first.log_lines, "smoke menu"),
		c.status(first.log_lines, "smoke played"))))
	files = c.demo_files(h)
	rows = c.describe(h, label, files)
	checks.append((len(rows) == 1 and rows[0][0].startswith("_unsaved/") and rows[0][0].endswith(".srdm"),
		"%s: one take, in _unsaved: %s" % (label, ", ".join(sorted(files)) or "none")))
	checks += c.hook_time_checks(h, label, first.log_lines)
	if not rows:
		return checks
	name, take, report = rows[0]
	checks.append((c.sound(take, report) and take.reason() == "QUIT", "%s: the take is ended by the quit, nothing dropped, verifier: %s%s"
		% (label, report.get("File"), "; damaged: " + ", ".join(take.damaged) if take.damaged else "")))
	checks.append(c.no_note_check(label, take))
	checks.append(c.sealed_check(label, take))
	checks.append((take.blocks[-1][1] / 1e6 > SECONDS, "%s: the take is %.1f s long" % (label, take.blocks[-1][1] / 1e6)))
	missing = [s for s in ("DICT", "FRAME", "CAM", "UI2D", "INPUT", "EVT", "LEDGER") if not take.count(s)]
	checks.append((not missing, "%s: the streams of wave 1 are in the take (%s)%s" % (label, take.streams(),
		", missing: " + " ".join(missing) if missing else "")))
	checks.append((report.get("Signatures", "").startswith("developer build"), "%s: verifier: %s" % (label, report.get("Signatures"))))
	checks.append(("synthetic input" in report.get("TAS", ""), "%s: verifier: TAS %s" % (label, report.get("TAS"))))
	found = c.findings(report)
	checks.append((not found, "%s: no finding%s" % (label, ": " + "; ".join(found) if found else "")))
	h.note("%s seal gaps: %s" % (label, "; ".join("%s %s" % line for line in c.rule_lines(h, files[name], "X16"))))
	for key in ("Listed", "Unknown"):
		if report.get(key):
			h.note("%s verifier: %s %s" % (label, key, report[key]))

	second = c.play(h, NAME + "_off", game_two(files[name]), config)
	log = second.log_lines
	checks.append(c.ran(h, second, label + " game 2"))
	checks.append((c.status(log, "smoke off").startswith("no take recorded in this process"), "%s: feature off: %s"
		% (label, c.status(log, "smoke off"))))
	checks.append((sorted(c.demo_files(h)) == sorted(files), "%s: feature off: no new demo file" % label))
	game, tool = head_words("\n".join(c.section(log, "smoke info"))), head_words(c.tool(h, "info", files[name]))
	differ = ["%s: game %s, tool %s" % (k, game[k], tool[k]) for k in tool if tool[k] is None or game[k] != tool[k]]
	checks.append((not differ, "%s: srm_demos_info and the tool print the same HEAD (%d fields)%s" % (label, len(tool),
		": " + "; ".join(differ) if differ else "")))
	verified = [line for line in c.section(log, "smoke verify") if "consistent, closed" in line]
	checks.append((bool(verified), "%s: srm_demos_verify in the game: %s" % (label, verified[0].strip() if verified else "no report")))
	c.set_aside(h, NAME)
	# Last: one more game must not mix its take with those above.
	checks.append(growth_check(label, c.MEMORY_MIB, measured, again))
	return checks
