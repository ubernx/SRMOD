"""What the srm_demo_* scenarios share (design 2026-12-14-srm-demos, L.2 to L.4; package P17). A helper: no NAME, no
run (loaded with h.scenario_helper("srm_demo_common")).

Demo files. A scenario starts with set_aside(): every file that an earlier run left in the demos folder of the
private application data folder goes to intermediate/tas_tests/srm_demo/<label>; only the fixtures (demos/fx_*.srdm,
written by srm_demo_fixture) stay where they are. Nothing is deleted. A scenario that is done moves its own takes away
the same way, so the next one begins with an empty folder.

read_take() is a second, independent reader of the container (E.2 to E.6): it walks the blocks, inflates the streams
and counts the records. It checks no hash: that is the verifier's job (verify()).

A test build of the exe with SRM_DEMO_HOOK_TIMES (srm_demo/rec/SrmHooks.cpp says how to make one) logs two tables of
the main thread's time per hook at its end: hook_times() reads them, hook_time_checks() holds them against L.3.

The self-check of the hooks (D.3, L.4 point 2) exists in a Release exe built with SRM_DEMO_SELFCHECK, the same way, and in
Mixed and Debug builds. With the environment variable SRM_DEMO_SELFCHECK=1 the scenarios srm_demo_null_effect and
srm_demo_record_smoke switch it on: selfcheck_lines() and selfcheck_checks().
"""
import json
import os
import re
import shutil
import struct
import subprocess
import time
import zlib

SAVE = "tas_test_srmdemo"		# the harness save of the demo scenarios, a copy of SAVE_FROM (Cordon)
SAVE_FROM = "tas_srm_escape"
FIXTURE_PREFIX = "fx_"

STREAMS = {0x01: "HEAD", 0x02: "DICT", 0x10: "FRAME", 0x11: "CAM", 0x12: "WORLD", 0x13: "FX", 0x14: "ENV", 0x15: "UI2D",
	0x16: "SND", 0x17: "ACTOR", 0x20: "INPUT", 0x21: "EVT", 0x22: "LEDGER", 0x30: "SEAL", 0x31: "END", 0x32: "INDEX", 0x33: "SEALED"}
PLAIN = ("HEAD", "SEAL", "END", "INDEX")	# blocks without records
REASONS = {1: "STOP", 2: "QUIT", 3: "TIMER", 4: "EDITOR", 5: "DISK", 6: "WRITE_ERROR", 7: "SNAPSHOT", 8: "SIZE",
	9: "TAS_SESSION"}

# EVT and SND record numbers (E.6a).
CAM_HUDX, EVT_DEATH = 4, 18
EVT_CMD, EVT_KERNEL, EVT_QUICKLOAD, EVT_TIMER, EVT_LEVEL, EVT_SHOT, EVT_NOTE = 1, 4, 6, 12, 28, 20, 25
ORIGIN_BIND, ORIGIN_SCRIPT = 1, 3		# the origin of a CMD
UI2D_SET, PRIM_TEXT, TEXT_MASKED = 2, 3, 4
SND_START = 1
SEALED_OPEN, SEALED_TWIN, SEALED_PART = 1, 2, 3
BEAT_US = 5000000
TIMER_RESET, TIMER_START, TIMER_SPLIT = 0, 1, 2
KERNEL_START = 1

# L.3, per frame: the main thread inside the recorder's hooks.
HOOK_MEAN_NS, HOOK_P99_US, HOOK_NAMED_NS = 100000, 500, 50000
WORLD_LINE, WORLD_MEAN_NS = 42, 250000		# the walk of the world tick: a line of its own, per tick and in no other line
# The recorder's memory while it records: the process's growth over srm_demos_record 1 in the menu. 52 MiB of the recorder and up to
# 8 MiB of items that wait for the sealed stream are 60; the other 4 are for what the process itself allocates in these two seconds, which
# made the same build measure between 57.9 and 60.0 MiB.
MEMORY_MIB = 64
# Not in it, and only told: what comes at the first world tick of a level, the line of the game capture and the mirrors of the world
# encoder (srm_enc_world_test prints them).
MIRRORS_MIB = 0.92
CAPTURE_LINE = re.compile(r"^srm capture tables (\d+) KiB$")
STRAPPED_LINE = re.compile(r"^\[srm_selfcheck\] strapped flag of (\d+) weapons unchanged over (\d+) world ticks$")
HOOK_NAMES = {0: "all hooks", 2: "load step", 3: "FrameMove", 4: "sample point", 5: "render camera", 6: "present", 7: "pause",
	8: "focus", 9: "kernel events", 10: "console", 11: "device data", 12: "delivered input", 13: "level input", 14: "timer",
	15: "load title, quick load", 16: "menu", 17: "save load", 18: "teleport", 19: "time factor", 20: "file open",
	21: "2D text", 22: "2D quads", 23: "2D triangles and lines", 24: "2D groups", 25: "particles", 26: "wallmarks", 27: "bullets",
	28: "actor events", 33: "2D scissor",
	34: "mouse look", 35: "TAS pushes", 36: "2D text mask", 37: "video mode", 39: "pushes of other modules", 42: "world tick (per tick)"}


# ---------------------------------------------------------------------------------------------
# Games

def base_config(**more):
	"""The console values of a demo scenario: no TAS function, no auto recording, the shipped defaults of J."""
	values = {
		"tas_replayer": "0",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
		"srm_demos_autorecord": "0",
		"srm_demos_timer_termination": "1",
		"srm_demos_autosave_min_s": "10",
		"srm_demos_keep_unsaved": "3",
		"srm_demos_unsaved_max_mb": "8192",
		"srm_demos_record_world": "1",
		"srm_demos_record_ui": "1",
		"srm_demos_record_sound": "1",
		"srm_demos_record_input": "1",
	}
	values.update(more)
	return values


def load_line(save):
	return "start server(%s/single/alife/load) client(localhost)" % save


def play_lines(seconds):
	"""About <seconds> of play by synthetic device input (start flag -tas_test): walking, turning, jumping."""
	lines = []
	for turn in range(max(1, int(round(seconds / 5.0)))):
		dx, dy = (240, 12) if turn % 2 else (-300, -12)
		lines += ["tas_test_input now key kW down", "@wait_ms 1500", "tas_test_input now move %d %d" % (dx, dy), "@wait_ms 500",
			"tas_test_input now key kSPACE down", "@wait_ms 200", "tas_test_input now key kSPACE up", "@wait_ms 1300",
			"tas_test_input now key kW up", "tas_test_input now key kA down", "@wait_ms 700", "tas_test_input now key kA up",
			"@wait_ms 700"]
	return lines


def play(h, test, lines, config, timeout_s=400, flags=(), **run_options):
	"""Installs the test file, runs one game and prints its srm demo lines as notes."""
	h.install_test(test, "\n".join(list(lines) + [""]))
	h.write_config(config, test)
	h.EXTRA_FLAGS[:] = list(flags)
	result = h.run_game(timeout_s=timeout_s, **run_options)
	for line in result.log_lines:
		if "srm_demos" in line and not line.startswith("[tas_test]"):
			h.note("%s log: %s" % (test, line))
	return result


def ran(h, result, label):
	problem = h.run_problem(result)
	return (not problem, "%s: the game ran to its end%s" % (label, " (%s)" % problem if problem else ""))


def selfcheck_lines():
	"""The lines of the test file that switch the hooks' self-check on, when SRM_DEMO_SELFCHECK=1 asks for it."""
	return ["srm_demos_selfcheck 1"] if os.environ.get("SRM_DEMO_SELFCHECK") == "1" else []


def capture_tables(lines):
	"""The memory of the game capture's tables in KiB, as the recorder logs it at the end of a take; the largest one, None without a line."""
	return max((int(match.group(1)) for match in map(CAPTURE_LINE.match, lines) if match), default=None)


def selfcheck_checks(label, lines):
	"""The self-check really ran. A failed assertion ends the game, so ran() reports that one."""
	if not selfcheck_lines():
		return []
	match = next(filter(None, (re.match(r"\[srm_selfcheck\] (\d+) checks, (\d+) of them with ::Random$", line) for line in lines)), None)
	counts = (int(match.group(1)), int(match.group(2))) if match else (0, 0)
	flag = next(filter(None, map(STRAPPED_LINE.match, lines)), None)
	return [(bool(flag) and int(flag.group(1)) > 0, "%s: the strapped flag of %s weapons after every world tick as before it (%s ticks)"
		% ((label,) + (flag.groups() if flag else ("no", "0")))),
		(min(counts) > 0, "%s: self-check of the hooks, no assertion: %d checks of the x87 control word, %d of ::Random%s"
		% (label, counts[0], counts[1], "" if match else " (no line in the log: the build has no self-check)"))]


def section(lines, name):
	"""The log lines between "[tas_test] <name>" and the next line of the test driver's @log. A line of tas_test_nohit
	comes whenever somebody shoots at the actor: it neither ends the section nor belongs to it."""
	out, inside = [], False
	for line in lines:
		if line.startswith("[tas_test] nohit "):
			continue
		if line.startswith("[tas_test] ") and not line.startswith("[tas_test] input "):
			inside = line == "[tas_test] " + name
		elif inside:
			out.append(line)
	return out


def status(lines, name):
	"""The status line of srm_demos_status in a section, without its prefix ("" without one)."""
	for line in section(lines, name):
		if line.startswith("srm_demos: ") and ("recording, take" in line or "not recording" in line or "no take recorded" in line):
			return line[len("srm_demos: "):]
	return ""


def recording(lines, name):
	return status(lines, name).startswith("recording")


# ---------------------------------------------------------------------------------------------
# Demo time

SEGMENT_KINDS = ("menu", "loading", "level", "sequence", "gap")
SEGMENT_LINE = re.compile(r"srm_demos_test: segment=\d+ kind=(\d+) t0=(\d+) t1=(\d+) file_t0=(\d+) file_t1=(\d+) level=")
MAPPED_LINE = re.compile(r"srm_demos_test: file=(\d+) demo_us=(\d+)")


def demo_times(h, names, file_ms=()):
	"""{name: (segments, mapped)} of demos in the demos folder as the game reads them, from one short game: segments
	[(kind, t0, t1, file_t0, file_t1)] in ms, demo time first; mapped {file ms: demo us} of the file times asked for.
	The INDEX, the blocks and a project on disk hold file time; a seek and the editor go in demo time. The two differ
	for a take of a TAS run (lockstep, played at game pace), for any other take they are equal. A name without lines
	gives ([], {})."""
	lines = ["@timeout %d" % (120 + 60 * len(names)), "@wait_menu"]
	for name in names:
		lines += ["srm_demos_test_open " + name, "@wait_ms 1500", "@wait_level", "@wait_frames 5", "@log times " + name,
			"srm_demos_test_segments " + " ".join(str(int(ms)) for ms in file_ms), "@log -", "srm_demos_test_open", "@wait_frames 5", "@wait_menu"]
	result = play(h, "srm_demo_times", lines + ["@log end", "@flush", "quit"], base_config(srm_demos_indicator="0"), timeout_s=240 + 60 * len(names),
		flags=("-srm_test", "-tas_test"))
	found = {}
	for name in names:
		part = section(result.log_lines, "times " + name)
		segments = [(SEGMENT_KINDS[int(m.group(1))] if int(m.group(1)) < len(SEGMENT_KINDS) else "?",) + tuple(int(v) for v in m.groups()[1:])
			for m in map(SEGMENT_LINE.match, part) if m]
		mapped = {int(m.group(1)): int(m.group(2)) for m in map(MAPPED_LINE.match, part) if m}
		found[name] = (segments, mapped)
		h.note("%s in demo time (file time): %s" % (name, " ".join("%s %d-%d (%d-%d)" % s for s in segments)))
	return found


# ---------------------------------------------------------------------------------------------
# Files

def demos_dir(h):
	return os.path.join(h.APPDATA, "demos")


def demo_files(h, fixtures=False):
	"""{path below demos/ with "/": full path} of the demo files (.srdm, .srdm.part), without the fixtures."""
	root, found = demos_dir(h), {}
	for folder, _, names in os.walk(root):
		for name in names:
			path = os.path.join(folder, name)
			relative = os.path.relpath(path, root).replace(os.sep, "/")
			if name.lower().endswith((".srdm", ".srdm.part")) and (fixtures or not relative.startswith(FIXTURE_PREFIX)):
				found[relative] = path
	return found


def set_aside(h, label, fixtures=False):
	"""Moves everything (the fixtures only on request) out of the demos folder into
	intermediate/tas_tests/srm_demo/<label>, a fresh folder; returns that folder or None."""
	root = demos_dir(h)
	target = os.path.join(h.OUT_DIR, "srm_demo", label)
	if os.path.exists(target):
		target += "_" + time.strftime("%Y%m%d_%H%M%S")
	moved = 0
	for folder, _, names in os.walk(root):
		for name in names:
			path = os.path.join(folder, name)
			relative = os.path.relpath(path, root)
			if relative.startswith(FIXTURE_PREFIX) and not fixtures:
				continue
			os.makedirs(os.path.dirname(os.path.join(target, relative)), exist_ok=True)
			shutil.move(path, os.path.join(target, relative))
			moved += 1
	if moved:
		h.note("%d demo files moved to %s" % (moved, target))
	return target if moved else None


# ---------------------------------------------------------------------------------------------
# The verifier

def tool(h, *arguments):
	exe = os.path.join(h.BUILT_DIR, "srm_demo_verify.exe")
	done = subprocess.run([exe] + list(arguments), capture_output=True, text=True, errors="replace")
	return done.stdout or done.stderr


def copy_policy(h):
	"""The policy folder for takes of the game copy, made once per harness run: the shipped one and one list more,
	files_copy.txt, which "policy make" writes for this very copy. The copy has TAS scripts of its own below gamedata/config,
	which rule X10 rightly names when only the shipped lists are there (playtest w3-p36a-laned-r1, F1). None: the build has
	no policy folder, and the tool runs without one."""
	if "path" not in _copy_policy:
		shipped = os.path.join(h.BUILT_DIR, "srm_demo_policy")
		folder = os.path.join(h.OUT_DIR, "srm_demo_policy_copy")
		shutil.rmtree(folder, ignore_errors=True)
		_copy_policy["path"] = folder if os.path.isdir(shipped) else None
		if _copy_policy["path"]:
			shutil.copytree(shipped, folder)
			text = tool(h, "policy", "make", "--game", h.GAME_ROOT, "--gamedata", os.path.join(h.GAME_ROOT, "gamedata"),
				"--out", os.path.join(folder, "files_copy.txt"))
			h.note("the verifier's list for this game copy: %s" % text.strip())
	return _copy_policy["path"]


_copy_policy = {}


def verify(h, path):
	"""The report of srm_demo_verify as {label: text}, and the whole text under "". The tool gets copy_policy()."""
	policy = copy_policy(h)
	text = tool(h, path, *(("--policy", policy) if policy else ()))
	report = {"": text}
	for line in text.splitlines():
		match = re.match(r"(File|Signatures|TAS|Findings|Listed|Unknown)\s+(.*)$", line)
		if match:
			report[match.group(1)] = match.group(2)
	return report


def rule_lines(h, path, rule, policy=None):
	"""[(result, text)] of one rule, pass lines included: the text report does not print those. policy: a folder, else
	copy_policy()."""
	policy = policy or copy_policy(h)
	out = os.path.join(h.OUT_DIR, "srm_demo_rule_lines.json")
	tool(h, path, "--json", out, *(("--policy", policy) if policy else ()))
	with open(out, encoding="utf-8") as f:
		found = [(line["result"], line["text"]) for line in json.load(f)["lines"] if line["rule"] == rule]
	os.remove(out)
	return found


def findings(report):
	"""The findings of a verifier report as texts ("X10 ..."); [] only when the verifier counts 0 of them. The harness input needs no exception list: its feature
	bits stand in the line "TAS", and with them X17 is no finding (F.6)."""
	match = re.match(r"(\d+)\s*(.*)$", report.get("Findings", ""))
	if not match:
		return ["the report has no line of findings"]
	return re.split(r"; (?=X\d+ )", match.group(2)) if int(match.group(1)) else []


# ---------------------------------------------------------------------------------------------
# The container

class Take:
	"""What read_take() found: take_id, process_id, ordinal, size; blocks [(stream, t_us, epoch, flags, records)]; counts
	{(stream, record type): n}; moments {stream: the times at which it has records}; timer_kinds and kernel_kinds, the kinds of the EVT TIMER and EVT KERNEL records in order;
	notes [(kind, count)] of the EVT NOTE records; commands {(name, origin)} of the EVT CMD records; texts {(masked, group, text)} of
	the 2D list; deaths and hudx, the times of the EVT DEATH and of the CAM HUDX records that a key group did not carry; snd_volumes, the effects and
	the music volume of every SND GLOBALS record; sealed_status, the status in the OPEN records of the sealed stream; bundles, the times
	of its bundles; bundle_bytes, how much each holds; end, None or a dict with reason, t_us, seals, dropped, features,
	next_take; damaged, the problems."""

	def __init__(self):
		self.take_id = self.process_id = ""
		self.ordinal = self.size = 0
		self.blocks, self.counts, self.timer_kinds, self.kernel_kinds, self.snd_volumes, self.damaged = [], {}, [], [], [], []
		self.notes, self.moments = [], {}
		self.dict, self.cmds, self.texts = {}, set(), set()
		self.deaths, self.hudx = [], []
		self.sealed_status, self.bundles, self.bundle_bytes = [], [], []
		self.end = None

	def commands(self):
		return {(self.dict.get(name, "?"), origin) for name, origin in self.cmds}

	def count(self, stream, kind=None):
		return sum(n for (s, k), n in self.counts.items() if s == stream and (kind is None or k == kind))

	def streams(self):
		return " ".join("%s:%d" % (name, self.count(name)) for name in STREAMS.values() if name not in PLAIN)

	def reason(self):
		return self.end["reason"] if self.end else None


def varint(data, at):
	value = shift = 0
	while True:
		byte = data[at]
		at += 1
		value |= (byte & 0x7F) << shift
		if not byte & 0x80:
			return value, at
		shift += 7


def read_text(take, body):
	"""A UI2D SET record of a text (E.6a, Geometry)."""
	group, at = body[0], varint(body, 1)[1]
	prim, flags = body[at], body[at + 2]
	if prim != PRIM_TEXT:
		return
	at = varint(body, at + 3)[1] + 4		# texture, colour
	for _ in range(3):						# font, x, y
		at = varint(body, at)[1]
	length, at = varint(body, at + 9)		# height, scale, alignment
	take.texts.add((bool(flags & TEXT_MASKED), group, body[at:at + length].decode("latin-1")))


def read_records(take, stream, data, records, t_us=0):
	at, seen = 0, 0
	while at < len(data):
		delta, at = varint(data, at)
		t_us += delta
		kind = data[at]
		length, at = varint(data, at + 1)
		body = data[at:at + length]
		if len(body) != length:
			raise ValueError("a record reaches behind its block")
		at += length
		seen += 1
		take.counts[(stream, kind)] = take.counts.get((stream, kind), 0) + 1
		take.moments.setdefault(stream, set()).add(t_us)
		if stream == "EVT" and kind == EVT_DEATH:
			take.deaths.append(t_us)
		elif stream == "CAM" and kind == CAM_HUDX and not body[-1] & 1:
			take.hudx.append(t_us)
		elif stream == "EVT" and kind == EVT_TIMER:
			take.timer_kinds.append(body[0])
		elif stream == "EVT" and kind == EVT_KERNEL:
			take.kernel_kinds.append(body[0])
		elif stream == "EVT" and kind == EVT_CMD:
			name, after = varint(body, 0)
			take.cmds.add((name, body[varint(body, after)[1] + 2]))
		elif stream == "DICT" and kind == 1:
			number, after = varint(body, 0)
			size, after = varint(body, after + 1)
			take.dict[number] = body[after:after + size].decode("latin-1")
		elif stream == "UI2D" and kind == UI2D_SET:
			read_text(take, body)
		elif stream == "EVT" and kind == EVT_NOTE:
			take.notes.append((body[0], varint(body, 1)[0]))
		elif stream == "SEALED" and kind == SEALED_OPEN:
			take.sealed_status.append(body[1])
		elif stream == "SEALED" and kind == SEALED_TWIN:
			take.bundles.append(t_us)
			take.bundle_bytes.append(0)
		elif stream == "SEALED" and kind == SEALED_PART:
			at_piece = varint(body, varint(body, 0)[1])[1]
			take.bundle_bytes[-1] += length - (at_piece + 17)		# flags and tag
		elif stream == "SND" and kind == 6 and length >= 12:
			take.snd_volumes.append((struct.unpack_from("<f", body, 0)[0], struct.unpack_from("<f", body, 8)[0]))
	if seen != records:
		raise ValueError("%d records, the header says %d" % (seen, records))


def read_take(path):
	with open(path, "rb") as f:
		data = f.read()
	take = Take()
	take.size = len(data)
	if len(data) < 64 or data[:8] != b"SRDM\r\n\x1a\n":
		take.damaged.append("no prologue")
		return take
	take.take_id, take.process_id = data[16:32].hex(), data[32:48].hex()
	take.ordinal = struct.unpack_from("<I", data, 48)[0]
	at = 64
	while at + 40 <= len(data) and data[at:at + 4] == b"SRB1":
		stream = STREAMS.get(data[at + 4], "?%02x" % data[at + 4])
		codec, flags = data[at + 6], data[at + 7]
		_, epoch, t_us, stored, _, records = struct.unpack_from("<IIQIII", data, at + 8)
		payload = data[at + 40:at + 40 + stored]
		if len(payload) != stored:
			take.damaged.append("torn block %s at offset %d" % (stream, at))
			break
		take.blocks.append((stream, t_us, epoch, flags, records))
		if stream == "END" and stored == 192:
			take.end = {"reason": REASONS.get(payload[0], "other (%d)" % payload[0]),
				"t_us": struct.unpack_from("<Q", payload, 8)[0], "seals": struct.unpack_from("<I", payload, 16)[0],
				"dropped": struct.unpack_from("<I", payload, 20)[0], "features": struct.unpack_from("<Q", payload, 32)[0],
				"next_take": payload[40:56].hex()}
		elif stream not in PLAIN and not stream.startswith("?"):
			try:
				read_records(take, stream, zlib.decompress(payload, -15) if codec == 1 else payload, records, t_us)
			except (ValueError, IndexError, zlib.error) as error:
				take.damaged.append("block %s at offset %d: %s" % (stream, at, error))
		at += 40 + stored
	return take


def take_start_utc(h, path):
	"""The wall clock of the take's start (HEAD tag 6) as a Unix time, or None."""
	match = re.search(r"utc_filetime=(\d+)", tool(h, "info", path))
	return int(match.group(1)) / 1e7 - 11644473600.0 if match else None


def describe(h, label, files):
	"""[(relative name, Take, verifier report)] of demo_files(), each with a note, in the order the takes began."""
	rows = []
	for name, path in files.items():
		take, report = read_take(path), verify(h, path)
		rows.append((name, take, report))
	rows.sort(key=lambda row: (row[1].ordinal, row[0]))
	for name, take, report in rows:
		last = take.end["t_us"] if take.end else take.blocks[-1][1] if take.blocks else 0
		h.note("%s %s: take %d %s, %d bytes, END %s at %.1f s, dropped %s, %s%s; verifier: %s" % (label, name, take.ordinal,
			take.take_id[:8], take.size, take.reason(), last / 1e6, take.end["dropped"] if take.end else "?", take.streams(),
			"; DAMAGED " + ", ".join(take.damaged) if take.damaged else "", report.get("File", report[""][:200])))
	return rows


def sound(take, report):
	"""True when the take reads without a problem, ended, dropped nothing and the verifier calls it closed."""
	return not take.damaged and bool(take.end) and take.end["dropped"] == 0 and report.get("File") == "consistent, closed"


def no_note_check(label, take):
	"""A NOTE says that the recorder replaced or left out something; an honest take gives it no reason to (E.6a)."""
	kinds = {}
	for kind, count in take.notes:
		kinds.setdefault(kind, []).append(count)
	found = ", ".join("kind %d: %d in %d records" % (kind, sum(counts), len(counts)) for kind, counts in sorted(kinds.items()))
	return not found, "%s: no NOTE record in the take%s" % (label, ": " + found if found else "")


def beat_bytes(k):
	"""The size of the bundle that is due at k x 5 s of the take: it follows from k alone (srm_demo/format/SrmSealed.h)."""
	return 262144 if k <= 6 else 32768 if k <= 54 else 4096 if k % 12 else 65536


def flush_bytes(k):
	"""The bundles of a snapshot or of the end behind beat k: what is left of 3 MiB in large ones, at least one, and a small one."""
	owed = 3145728 - sum(beat_bytes(i) for i in range(1, min(k, 54) + 1))
	return [262144] * max(1, -(-owed // 262144)) + [4096]


def sealed_check(label, take):
	"""The sealed stream of a take without a snapshot: begun, a bundle for every 5 s of the take, and those of its end, each of
	the size that its number asks for. A beat is written behind the first seal after its time, so it is up to a second late, and
	later on a busy machine: that is printed and not judged."""
	last = take.end["t_us"] if take.end else 0
	due = last // BEAT_US
	wanted = [beat_bytes(k) for k in range(1, due + 1)] + flush_bytes(due)
	late = max([t - BEAT_US * (i + 1) for i, t in enumerate(take.bundles[:due])] or [0])
	good = take.sealed_status == [0] and take.bundle_bytes == wanted and last - take.bundles[-1] < 1000000
	return good, "%s: the sealed stream: status %s, %d bundles with %d KiB in %.1f s%s, a beat at most %.0f ms late" % (label, take.sealed_status,
		len(take.bundles), sum(take.bundle_bytes) // 1024, last / 1e6, "" if take.bundle_bytes == wanted else " (expected %d with %d KiB)" % (
		len(wanted), sum(wanted) // 1024), late / 1e3)


# ---------------------------------------------------------------------------------------------
# Hook times (L.3)

HOOK_FRAMES = re.compile(r"^\[srm_hook_times\] table=(\w+) frames=(\d+)$")
HOOK_LINE = re.compile(r"^\[srm_hook_times\] table=(\w+) hook=(\d+) calls=(\d+) mean_ns=(\d+) p99_us=(\d+) max_us=(\d+)$")


def hook_times(lines):
	"""{table: (frames, {hook: (calls, mean ns per frame, p99 us, max us)})}; empty without a test build."""
	tables = {}
	for line in lines:
		match = HOOK_FRAMES.match(line)
		if match:
			tables[match.group(1)] = (int(match.group(2)), {})
		match = HOOK_LINE.match(line)
		if match and match.group(1) in tables:
			tables[match.group(1)][1][int(match.group(2))] = tuple(int(v) for v in match.groups()[2:])
	return tables


def hook_time_checks(h, label, lines):
	"""The gate line of L.3 for the frames with a level; no check and a note when the exe is no test build."""
	tables = hook_times(lines)
	if not tables:
		h.note("%s: no hook time table (the exe was not built with SRM_DEMO_HOOK_TIMES)" % label)
		return []
	for table, (frames, hooks) in sorted(tables.items()):
		print("NOTE %s hook times, table %s, %d frames, per frame: hook, calls in all, mean ms, 99th percentile ms, maximum ms"
			% (label, table, frames), flush=True)
		for hook, (calls, mean, p99, top) in sorted(hooks.items()):
			print("NOTE %s   %2d %-24s %8d %8.4f %8.3f %8.3f%s" % (label, hook, HOOK_NAMES.get(hook, "?"), calls, mean / 1e6,
				p99 / 1e3, top / 1e3, "  above 0.05 ms" if hook and mean > HOOK_NAMED_NS else ""), flush=True)
	frames, hooks = tables.get("level", (0, {}))
	calls, mean, p99, top = hooks.get(0, (0, 0, 0, 0))
	world = []
	if WORLD_LINE in hooks:
		ticks, tick_mean, tick_p99, tick_top = hooks[WORLD_LINE]
		world = [(tick_mean <= WORLD_MEAN_NS, "%s: walk of the world tick over %d ticks: mean %.4f ms (limit 0.25), 99th percentile %.3f ms, "
			"maximum %.3f ms" % (label, ticks, tick_mean / 1e6, tick_p99 / 1e3, tick_top / 1e3))]
	return world + [(frames > 0 and calls > 0 and mean <= HOOK_MEAN_NS and p99 <= HOOK_P99_US,
		"%s: hook time per frame over %d level frames: mean %.4f ms (limit 0.10), 99th percentile %.3f ms (limit 0.50), maximum %.3f ms"
		% (label, frames, mean / 1e6, p99 / 1e3, top / 1e3))]
