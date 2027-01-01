"""The shell of the demo editor in the engine, over a stub model (design 2026-12-14-srm-demos, H.10.6, L.2 "shell"; P26b1).

srm_demos_test_shell exists only with the start flag -srm_test. It runs the editor's shell on the frame host: from the
main menu over an empty scene (the stub's floor, wall and actor), from a game over the loaded level.

Games "pictures", 1280 by 720 on R1 and 1920 by 1080 on R2: every stage of StubStage (srm_demo/ed/SrmEdStubModel.cpp) is
made and photographed. The preview tool makes the same stages with the software renderer (pages ed_stub_*, built here),
and the two pictures of a stage are compared pixel by pixel.
Game "control", 1280 by 720 on R1: synthetic device input (tas_test_input) goes the way of real input: the right button
looks and holds the pointer, W A S D Q E fly, the wheel sets the speed, Z and C roll, X levels, T sets a key, its arrow is
dragged, Esc takes a drag back, Esc frees the mouse, a number is typed, Space plays, the menu closes the demo. The console
opens and closes without a level, the main menu over the editor too, and a Tab of the frame in which the input is lost
does nothing, nor does a Tab with Alt held.
Games "level", on R1 and R2: the shell over a loaded save: lists in the level's picture, the player gets no input, the
console frees the mouse, the game goes on after it. Game "supersample", R1 with r__supersample 4: the path is in the level's
picture although the level is drawn into a larger target. Game "overlays", R1 and R2: with the timer, the speedometer, the
position and rs_stats on, the finished picture of the editor (srm_demos_test_shell shot) has none of them, over the empty
scene and over a level; after the close they are back. Game "plain": without the flag the command does not exist.
Pictures: intermediate/tas_tests/srm_demo_shell/: <game>_<stage>.png, and diff_*.png (the difference, eight times as strong).
"""
import math
import os
import re
import struct
import subprocess
import zlib

NAME = "srm_demo_shell"
ORDER = 425

STAGES = ("start", "keys", "path", "hidden", "render", "check", "menu", "help")
CONFIG = {"tas_replayer": "0", "tas_lockstep": "0", "tas_replayer_level_scripts": "0", "tas_strafebot": "0", "srm_demos_autorecord": "0",
	"srm_timer": "off", "srm_speedometer": "0", "srm_show_position": "off", "srm_demos_editor_ui_scale": "1"}
FLAGS = ["-srm_test", "-tas_test"]

PICTURES = """@timeout 120
@wait_menu
@wait_ms 1000
srm_demos_test_shell
@wait_frames 3
STAGES
vid_restart
@wait_ms 1500
srm_demos_test_shell stage keys
@wait_ms 1500
tas_editor_ui screenshot srm_shell_SIZE_reset
@wait_frames 3
srm_demos_editor_ui_scale 1.5
@wait_ms 500
tas_editor_ui screenshot srm_shell_SIZE_scale
@wait_frames 3
srm_demos_test_shell close
@wait_frames 20
srm_demos_test_shell dump
tas_editor_ui screenshot srm_shell_SIZE_after
@wait_frames 3
@flush
quit
"""

STAGE = """srm_demos_test_shell stage %s
@wait_ms 1500
srm_demos_test_shell dump
tas_editor_ui screenshot srm_shell_SIZE_%s
@wait_frames 3"""

CONTROL = """@timeout 120
@wait_menu
@wait_ms 1000
srm_demos_test_shell
@wait_frames 3
srm_demos_test_shell stage keys
@wait_ms 300
srm_demos_test_shell point 560 200
@wait_frames 3
DUMP begin
tas_test_input now btn 1 down
@wait_frames 3
tas_test_input now move 200 40
@wait_frames 3
DUMP look
tas_test_input now btn 1 up
@wait_frames 3
tas_test_input now move 40 0
@wait_frames 3
DUMP look end
HOLD kW 500
DUMP W
HOLD kS 500
DUMP S
HOLD kA 500
DUMP A
HOLD kD 500
DUMP D
HOLD kE 500
DUMP E
HOLD kQ 500
DUMP Q
tas_test_input now wheel 240
@wait_frames 3
DUMP wheel
tas_test_input now wheel -240
@wait_frames 3
HOLD kZ 500
DUMP Z
tas_editor_ui screenshot srm_shell_control_roll
@wait_frames 3
HOLD kC 1000
DUMP C
HOLD kX 50
DUMP X
HOLD kT 50
DUMP T
HOLD kS 600
@wait_ms 200
srm_demos_test_shell point axis 0
@wait_frames 3
DUMP over the arrow
tas_test_input now btn 0 down
@wait_frames 3
tas_test_input now move 100 0
@wait_frames 3
DUMP drag
tas_editor_ui screenshot srm_shell_control_drag
@wait_frames 3
tas_test_input now btn 0 up
@wait_frames 3
DUMP dragged
srm_demos_test_shell point axis 1
@wait_frames 3
tas_test_input now btn 0 down
@wait_frames 3
tas_test_input now move 0 -60
@wait_frames 3
DUMP second drag
HOLD kESCAPE 50
DUMP taken back
tas_test_input now btn 0 up
@wait_frames 3
tas_test_input now key kLCONTROL down
@wait_frames 3
HOLD kZ 50
tas_test_input now key kLCONTROL up
@wait_frames 3
DUMP undone
srm_demos_test_shell point 560 200
@wait_frames 3
tas_test_input now btn 1 down
@wait_frames 3
DUMP captured
tas_editor_ui screenshot srm_shell_control_captured
HOLD kESCAPE 50
DUMP freed
tas_test_input now move 80 0
@wait_frames 3
DUMP free pointer
tas_test_input now btn 1 up
@wait_frames 3
srm_demos_test_shell stage keys
@wait_frames 5
srm_demos_test_shell point 1109 124
@wait_frames 3
CLICK
CLICK
@wait_frames 3
tas_test_input now key kLCONTROL down
@wait_frames 2
HOLD kA 50
tas_test_input now key kLCONTROL up
@wait_frames 2
HOLD k5 50
HOLD kPERIOD 50
tas_test_input now key kLMENU down
HOLD kTAB 50
tas_test_input now key kLMENU up
@wait_frames 3
HOLD k5 50
tas_editor_ui screenshot srm_shell_control_typing
@wait_frames 3
HOLD kRETURN 50
DUMP typed
srm_demos_test_shell point 560 200
@wait_frames 3
HOLD kSPACE 50
@wait_ms 1000
HOLD kSPACE 50
DUMP played
HOLD kRIGHT 700
DUMP stepped
HOLD kGRAVE 50
DUMP open console
@wait_frames 3
srm_demos_test_shell shot tas_test_srm_shell_control_console
HOLD kGRAVE 50
DUMP console key again
HOLD kGRAVE 50
HOLD kESCAPE 50
DUMP console Esc
main_menu on
@wait_frames 20
DUMP under the menu
main_menu off
@wait_frames 20
DUMP menu gone
tas_test_input f20 key kTAB down
tas_test_input f19 key kGRAVE down
@wait_frames 25
tas_test_input now key kTAB up
tas_test_input now key kGRAVE up
@wait_frames 3
HOLD kESCAPE 50
DUMP lost Tab
tas_test_input now key kLMENU down
@wait_frames 3
HOLD kTAB 50
HOLD kT 50
DUMP Alt
tas_test_input now key kTAB down
tas_test_input now key kTAB up
tas_test_input now key kLMENU up
@wait_frames 3
DUMP Alt let go
srm_demos_test_shell shot ..BACKSLASHtas_test_srm_shell_outside
HOLD kTAB 50
DUMP Tab
HOLD kTAB 50
HOLD kESCAPE 50
DUMP menu
srm_demos_test_shell point 45 162
@wait_frames 3
CLICK
@wait_frames 5
DUMP close asked
tas_editor_ui screenshot srm_shell_control_close
@wait_frames 3
srm_demos_test_shell point CLOSE_X CLOSE_Y
@wait_frames 3
CLICK
@wait_frames 20
srm_demos_test_shell dump
@log after close
tas_test_input dump
srm_demos_test_shell
@wait_frames 5
DUMP again
quit
"""

LEVEL = """@timeout 300
@wait_menu
start server(tas_test_srm/single/alife/load) client(localhost)
@wait_level
@wait_ms 2000
@actor
srm_demos_test_shell
@wait_frames 3
srm_demos_test_shell stage keys
@wait_ms 1500
DUMP level
tas_editor_ui screenshot srm_shell_level_RR_keys
@wait_frames 3
HOLD kW 400
srm_demos_test_shell point 560 200
@wait_frames 3
tas_test_input now btn 1 down
@wait_frames 3
tas_test_input now move 120 -30
@wait_frames 3
tas_test_input now btn 1 up
@wait_frames 3
DUMP level flown
tas_editor_ui screenshot srm_shell_level_RR_flown
@wait_frames 3
tas_test_input now btn 1 down
@wait_frames 3
HOLD kGRAVE 50
@wait_frames 3
DUMP console
tas_test_input now btn 1 up
HOLD kGRAVE 50
@wait_frames 5
DUMP console gone
srm_demos_test_shell point axis 0
@wait_frames 3
tas_test_input now btn 0 down
@wait_frames 3
tas_test_input now move 60 0
@wait_frames 3
DUMP held drag
HOLD kGRAVE 50
DUMP lost drag
tas_test_input now btn 0 up
HOLD kGRAVE 50
@wait_frames 5
@actor
srm_demos_test_shell close
@wait_ms 500
tas_editor_ui screenshot srm_shell_level_RR_after
@wait_frames 3
@actor
@wait_ms 1000
tas_test_input now key kW down
@wait_ms 700
tas_test_input now key kW up
@wait_ms 300
@actor
@log level end
@flush
quit
"""

SUPERSAMPLE = """@timeout 120
@wait_menu
start server(tas_test_srm/single/alife/load) client(localhost)
@wait_level
@wait_ms 2000
srm_demos_test_shell
@wait_frames 3
srm_demos_test_shell stage keys
@wait_ms 1500
DUMP first
tas_editor_ui screenshot srm_shell_supersample
@wait_frames 3
DUMP second
@flush
quit
"""

OVERLAYS_ON = {"srm_timer": "on", "srm_speedometer": "1", "srm_show_position": "on"}
OVERLAYS = """@timeout 300
@wait_menu
@wait_ms 1000
rs_stats on
@wait_frames 30
srm_demos_test_shell shot tas_test_srm_shell_over_RR_menu
srm_demos_test_shell
@wait_frames 3
srm_demos_test_shell stage keys
srm_demos_test_shell point 560 200
@wait_frames 3
srm_demos_test_shell point away
@wait_ms 1500
srm_demos_test_shell shot tas_test_srm_shell_over_RR_empty
srm_demos_test_shell close
@wait_frames 20
start server(tas_test_srm/single/alife/load) client(localhost)
@wait_level
@wait_ms 2000
srm_demos_test_shell
@wait_frames 3
srm_demos_test_shell stage keys
srm_demos_test_shell point 560 200
@wait_ms 1500
srm_demos_test_shell shot tas_test_srm_shell_over_RR_level
srm_demos_test_shell close
@wait_ms 500
srm_demos_test_shell shot tas_test_srm_shell_over_RR_game
rs_stats off
@flush
quit
"""

PLAIN = """@timeout 120
@wait_menu
srm_demos_test_shell
@wait_frames 5
@flush
quit
"""


def expand(text, **words):
	"""DUMP <name>, HOLD <key> <ms> and CLICK into lines of the test driver."""
	out = []
	for line in text.splitlines():
		if line.startswith("DUMP "):
			out += ["@log " + line, "srm_demos_test_shell dump"]
		elif line.startswith("HOLD "):
			_, key, ms = line.split()
			out += ["tas_test_input now key %s down" % key, "@wait_ms " + ms, "tas_test_input now key %s up" % key, "@wait_frames 3"]
		elif line == "CLICK":
			out += ["tas_test_input now btn 0 down", "@wait_frames 3", "tas_test_input now btn 0 up", "@wait_frames 3"]
		else:
			out.append(line)
	text = "\n".join(out) + "\n"
	for word, value in words.items():
		text = text.replace(word, str(value))
	return text


def game(h, checks, label, text, renderer, mode, flags=FLAGS, extra={}):
	h.install_test(NAME, text)
	h.write_config(dict(CONFIG, renderer="renderer_" + renderer, **extra), NAME, mode)
	h.EXTRA_FLAGS[:] = list(flags)
	result = h.run_game(timeout_s=400)
	problem = h.run_problem(result)
	checks.append((not problem, "%s: run without problem%s" % (label, ": " + problem if problem else "")))
	for line in result.log_lines:
		if "srm_demos_test_shell" in line or "[srm_editor]" in line or line.startswith("[tas_test] DUMP"):
			h.note("%s: %s" % (label, line[:400]))
	return result.log_lines


def dumps(lines):
	"""name -> the values of the dump that follows "DUMP <name>"; numbers as floats, lists as tuples."""
	out, name = {}, None
	for line in lines:
		line = line.replace("ir=class ", "ir=class_")
		if line.startswith("[tas_test] DUMP "):
			name = line[len("[tas_test] DUMP "):]
		elif name and line.startswith("srm_demos_test_shell: dump "):
			for key, value in re.findall(r"(\w+)=(\S+)", line):
				try:
					parts = tuple(float(v) for v in value.split(","))
				except ValueError:
					parts = (value,)
				out.setdefault(name, {})[key] = parts if len(parts) > 1 else parts[0]
	return out


def read_png(path):
	"""An 8-bit RGB PNG as load_image() gives a TGA."""
	with open(path, "rb") as f:
		data = f.read()
	at, body, width, height = 8, b"", 0, 0
	while at < len(data):
		size, kind = struct.unpack(">I4s", data[at:at + 8])
		if kind == b"IHDR":
			width, height = struct.unpack(">II", data[at + 8:at + 16])
		elif kind == b"IDAT":
			body += data[at + 8:at + 8 + size]
		at += size + 12
	raw = zlib.decompress(body)
	stride = width * 3
	rows, above = [], bytearray(stride)
	for y in range(height):
		kind = raw[y * (stride + 1)]
		row = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
		if kind == 1:
			for i in range(3, stride):
				row[i] = (row[i] + row[i - 3]) & 255
		elif kind == 2:
			row = bytearray((a + b) & 255 for a, b in zip(row, above))
		elif kind == 3:
			for i in range(stride):
				row[i] = (row[i] + (((row[i - 3] if i > 2 else 0) + above[i]) >> 1)) & 255
		elif kind == 4:
			for i in range(stride):
				a, b, c = row[i - 3] if i > 2 else 0, above[i], above[i - 3] if i > 2 else 0
				p = a + b - c
				pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
				row[i] = (row[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
		rows.append(bytes(row))
		above = row
	return {"width": width, "height": height, "rows": rows}


def panels(stage, width, height):
	"""The rectangles of the interface in a picture of a stage: there the shell draws nearly opaque glass and text."""
	s = height / 1080.0
	if stage in ("render", "check", "help"):
		return [(0, 0, width, height)]
	out = [(0, 0, width, int(36 * s))]
	if stage != "hidden":
		out += [(0, int(845 * s), width, height), (int(12 * s), int(48 * s), int(272 * s), int(830 * s))]
		if stage in ("keys", "menu"):
			out.append((int(1608 * s), int(48 * s), int(1908 * s), int(830 * s)))
	return out


def compare(h, game_image, page, stage, diff_path):
	"""(share of the interface's pixels that differ by more than 24 in a channel, by more than 64, mean difference of
	the interface, share over 24 of the whole picture)."""
	width, height = page["width"], page["height"]
	boxes = panels(stage, width, height)
	n = over24 = over64 = total = all24 = 0
	rows = []
	for y in range(height):
		a, b = game_image["rows"][y], page["rows"][y]
		if a == b:
			d = bytes(width * 3)
		else:
			d = bytes(abs(p - q) for p, q in zip(a, b))
		worst = [max(d[i], d[i + 1], d[i + 2]) for i in range(0, len(d), 3)]
		all24 += sum(1 for v in worst if v > 24)
		inside = [False] * width
		for x0, y0, x1, y1 in boxes:
			if y0 <= y < y1:
				inside[x0:x1] = [True] * (x1 - x0)
		part = [v for v, used in zip(worst, inside) if used]
		n += len(part)
		total += sum(part)
		over24 += sum(1 for v in part if v > 24)
		over64 += sum(1 for v in part if v > 64)
		rows.append(bytes(min(255, v * 8) for v in d))
	h.write_png({"width": width, "height": height, "rows": rows}, diff_path)
	return over24 / float(n), over64 / float(n), total / float(n), all24 / float(width * height)


def through_glass(image, page, stage):
	"""Pixels inside the panels, without their edges, that are off by more than 12: a mark of the world that the game draws
	under the glass and the page does not, or the other way round. The glass leaves about 15 of 255 of a bright line; the
	level's own edges lie up to a pixel apart in the two pictures and stay below 12."""
	count = 0
	for x0, y0, x1, y1 in panels(stage, page["width"], page["height"])[1:]:
		for a, b in zip(image["rows"][y0 + 2:y1 - 2], page["rows"][y0 + 2:y1 - 2]):
			a, b = a[(x0 + 2) * 3:(x1 - 2) * 3], b[(x0 + 2) * 3:(x1 - 2) * 3]
			if a != b:
				worst = [abs(p - q) > 12 for p, q in zip(a, b)]
				count += sum(1 for i in range(0, len(worst), 3) if any(worst[i:i + 3]))
	return count


def build_pages(h, checks):
	root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
	tool = os.path.join(root, "intermediate", "srm_tests_bin", "srm_ui_preview", "srm_ui_preview.exe")
	built = subprocess.run(["cmd", "/c", r"xr_3da\tests\build_srm_test.bat srm_ui_preview srm_ui_pages\*.cpp"], cwd=root, stdout=subprocess.PIPE,
		stderr=subprocess.STDOUT)
	checks.append((built.returncode == 0, "the preview tool builds"))
	for size in ((1280, 720), (1920, 1080)):
		for stage in STAGES:
			subprocess.run([tool, "ed_stub_" + stage, str(size[0]), str(size[1])], cwd=root, stdout=subprocess.DEVNULL)
	return os.path.join(root, "intermediate", "srm_ui_preview")


def picture(h, name, out, shown):
	image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_srm_shell_%s.tga" % name))
	if image:
		h.write_png(image, os.path.join(out, shown + ".png"))
	return image


def run_pictures(h, checks, pages, out, renderer, width, height):
	label = "pictures %dx%d %s" % (width, height, renderer)
	text = PICTURES.replace("STAGES", "\n".join(STAGE % (s, s) for s in STAGES)).replace("SIZE", str(height))
	lines = game(h, checks, label, text, renderer, "%dx%d" % (width, height))
	checks.append((any("open over an empty scene" in l for l in lines) and any("closed, owner=free" in l for l in lines),
		"%s: the shell opens from the menu and gives the game back" % label))
	for shot in STAGES + ("reset",):
		stage = "keys" if shot == "reset" else shot				# the same stage after a vid_restart
		image = picture(h, "%d_%s" % (height, shot), out, "%d_%s" % (height, shot))
		page = read_png(os.path.join(pages, "ed_stub_%s_%d.png" % (stage, height)))
		if not image or (image["width"], image["height"]) != (width, height):
			checks.append((False, "%s: picture of %s" % (label, stage)))
			continue
		over24, over64, mean, all24 = compare(h, image, page, stage, os.path.join(out, "diff_%d_%s.png" % (height, shot)))
		checks.append((over24 < 0.005 and over64 < 0.001 and mean < 1 and all24 < 0.02,
			"%s: %s equals its preview page: interface %.3f %% of the pixels over 24, %.3f %% over 64, mean %.2f of 255; whole picture %.3f %% over 24" %
			(label, shot, over24 * 100, over64 * 100, mean, all24 * 100)))
		if shot == "keys":											# a frustum and the path reach under the outline
			marks = through_glass(image, page, stage)
			checks.append((marks < 20, "%s: %s: no mark of the world under the panels' glass (%d pixels)" % (label, shot, marks)))
	checks.append((picture(h, "%d_scale" % height, out, "%d_scale" % height) is not None, "%s: picture with srm_demos_editor_ui_scale 1.5" % label))
	picture(h, "%d_after" % height, out, "%d_after" % height)


def near(a, b, tolerance):
	return all(abs(x - y) <= tolerance for x, y in zip(a, b)) if isinstance(a, tuple) else abs(a - b) <= tolerance


def way(a, b):
	return tuple(q - p for p, q in zip(a["pos"], b["pos"]))


def run_control(h, checks, out):
	lines = game(h, checks, "control", expand(CONTROL, CLOSE_X=CLOSE[0], CLOSE_Y=CLOSE[1], BACKSLASH="\\"), "r1", "1280x720")
	d = dumps(lines)

	def check(text, test):
		try:
			good, seen = test()
		except (KeyError, IndexError, TypeError) as problem:
			good, seen = False, "no such value: %r" % problem
		checks.append((bool(good), "control: %s (%s)" % (text, seen)))

	def flown(name, before, forward, right, up):
		a, b = d[before], d[name]
		yaw, pitch = math.radians(a["yaw"]), math.radians(a["pitch"])
		ahead = (math.sin(yaw) * math.cos(pitch), -math.sin(pitch), math.cos(yaw) * math.cos(pitch))
		side = (math.cos(yaw), 0.0, -math.sin(yaw))
		want = [forward * ahead[i] + right * side[i] + (up if i == 1 else 0) for i in range(3)]
		move = way(a, b)
		length = math.sqrt(sum(v * v for v in move))
		along = sum(p * q for p, q in zip(move, want)) / length if length else 0
		return 4 < length < 7 and along > 0.98, "%.2f m in 0.5 s, along the wanted direction %.3f" % (length, along)

	turn = 0.0025 * 180 / math.pi
	check("the right button looks: 200 by 40 counts turn 28.65 and 5.73 degrees, no roll", lambda: (
		near(d["look"]["yaw"] - d["begin"]["yaw"], 200 * turn, 0.02) and near(abs(d["look"]["pitch"] - d["begin"]["pitch"]), 40 * turn, 0.02) and
		d["look"]["roll"] == d["begin"]["roll"] == 0 and d["look"]["capture"] == 1,
		"yaw %+.2f pitch %+.2f roll %.2f" % (d["look"]["yaw"] - d["begin"]["yaw"], d["look"]["pitch"] - d["begin"]["pitch"], d["look"]["roll"])))
	check("the pointer stands still meanwhile", lambda: (near(d["look"]["cursor"], d["begin"]["cursor"], 0.01), d["look"]["cursor"]))
	check("after the release the mouse moves the pointer, not the view", lambda: (d["look end"]["capture"] == 0 and
		d["look end"]["yaw"] == d["look"]["yaw"] and d["look end"]["cursor"][0] > d["look"]["cursor"][0] + 10, d["look end"]["cursor"]))
	check("W flies forward", lambda: flown("W", "look end", 1, 0, 0))
	check("S flies back", lambda: flown("S", "W", -1, 0, 0))
	check("A flies left", lambda: flown("A", "S", 0, -1, 0))
	check("D flies right", lambda: flown("D", "A", 0, 1, 0))
	check("E flies up", lambda: flown("E", "D", 0, 0, 1))
	check("Q flies down", lambda: flown("Q", "E", 0, 0, -1))
	check("two notches of the wheel: 10 to 15.6 m/s", lambda: (near(d["wheel"]["speed"], 15.63, 0.02), d["wheel"]["speed"]))
	check("Z rolls left, about 45 degrees a second", lambda: (-30 < d["Z"]["roll"] < -15, d["Z"]["roll"]))
	check("C rolls right", lambda: (35 < d["C"]["roll"] - d["Z"]["roll"] < 55, d["C"]["roll"]))
	check("X levels the horizon", lambda: (d["X"]["roll"] == 0, d["X"]["roll"]))
	check("T sets a key at the camera", lambda: (d["T"]["keys"] == d["X"]["keys"] + 1 and near(d["T"]["key"], d["T"]["pos"], 0.002) and
		d["T"]["undo"] == d["X"]["undo"] + 1, "%d keys, key %s" % (d["T"]["keys"], d["T"]["key"])))
	check("the pointer is over its X arrow", lambda: (d["over the arrow"]["hover"] == 2 and d["over the arrow"]["axis"] == 0, d["over the arrow"]["hover"]))
	check("the arrow drags the key along x only", lambda: (d["drag"]["drag"] == 6 and d["drag"]["key"][0] - d["T"]["key"][0] > 0.2 and
		d["drag"]["key"][1:] == d["T"]["key"][1:], "key %s to %s" % (d["T"]["key"], d["drag"]["key"])))
	check("the release makes one undo step", lambda: (d["dragged"]["drag"] == 0 and d["dragged"]["key"] == d["drag"]["key"] and
		d["dragged"]["undo"] == d["T"]["undo"] + 1, d["dragged"]["undo"]))
	check("Esc takes the second drag back and opens no menu", lambda: (d["second drag"]["key"][1] - d["dragged"]["key"][1] > 0.1 and
		d["taken back"]["key"] == d["dragged"]["key"] and d["taken back"]["drag"] == 0 and d["taken back"]["dialog"] == 0 and
		d["taken back"]["undo"] == d["dragged"]["undo"], "%s, %s" % (d["second drag"]["key"], d["taken back"]["key"])))
	check("Ctrl+Z undoes the first drag and does not roll", lambda: (d["undone"]["key"] == d["T"]["key"] and d["undone"]["roll"] == 0, d["undone"]["key"]))
	check("Esc frees the captured mouse and opens no menu", lambda: (d["captured"]["capture"] == 1 and d["freed"]["capture"] == 0 and
		d["freed"]["dialog"] == 0, "capture %d, %d" % (d["captured"]["capture"], d["freed"]["capture"])))
	check("the freed mouse moves the pointer although the button is still down", lambda: (d["free pointer"]["yaw"] == d["captured"]["yaw"] and
		d["free pointer"]["cursor"][0] > d["captured"]["cursor"][0] + 20, d["free pointer"]["cursor"]))
	check("a number is typed into the field x of the key, an Alt+Tab in between does not end it", lambda: (near(d["typed"]["key"][0], 5.5, 0.0005), d["typed"]["key"]))
	check("Space plays a second and stops", lambda: (d["played"]["playing"] == 0 and 800 < d["played"]["t"] - d["typed"]["t"] < 1500,
		d["played"]["t"] - d["typed"]["t"]))
	check("a held Right arrow steps frame by frame", lambda: (60 < d["stepped"]["t"] - d["played"]["t"] < 400, d["stepped"]["t"] - d["played"]["t"]))
	def stack(*names):
		return [(d[n]["ir"], d[n]["dialog"], d[n]["capture"]) for n in names]
	check("without a level the console opens and its key closes it", lambda: (d["open console"]["ir"] == "class_CConsole" and
		"CReceiver" in d["console key again"]["ir"], stack("open console", "console key again")))
	check("without a level Esc closes the console and does nothing to the editor", lambda: ("CReceiver" in d["console Esc"]["ir"] and
		d["console Esc"]["dialog"] == 0, stack("console Esc")))
	check("the main menu over the editor takes the input and gives it back, with the pointer", lambda: (d["under the menu"]["ir"] == "class_CMainMenu" and
		d["under the menu"]["capture"] == 0 and "CReceiver" in d["menu gone"]["ir"] and d["menu gone"]["vis"] == 1 and d["menu gone"]["dialog"] == 0,
		stack("under the menu", "menu gone")))
	check("a Tab in the frame that loses the input does not hide the panels, a Tab alone does", lambda: (d["lost Tab"]["hidden"] == 0 and
		"CReceiver" in d["lost Tab"]["ir"] and d["Tab"]["hidden"] == 1, "hidden %d, %d" % (d["lost Tab"]["hidden"], d["Tab"]["hidden"])))
	check("with Alt held Tab does not hide the panels and T sets no key, also when Alt goes up in the same frame", lambda: (
		d["Alt"]["hidden"] == d["Alt let go"]["hidden"] == 0 and d["Alt"]["keys"] == d["lost Tab"]["keys"] and d["Alt"]["undo"] == d["lost Tab"]["undo"],
		"hidden %d, %d, keys %d, %d" % (d["Alt"]["hidden"], d["Alt let go"]["hidden"], d["lost Tab"]["keys"], d["Alt"]["keys"])))
	outside = os.path.join(h.screenshots_dir(), "..", "tas_test_srm_shell_outside.tga")
	checks.append((any(l.startswith("! srm_demos_test_shell: shot") for l in lines) and not os.path.isfile(outside),
		"control: shot refuses a name that leaves the folder of the screenshots"))
	if os.path.isfile(outside):
		os.remove(outside)
	check("without a level the hook in the level's picture draws nothing", lambda: (d["menu"]["hook"] == 0, d["menu"]["hook"]))
	check("Esc opens the menu", lambda: (d["menu"]["dialog"] == 3, d["menu"]["dialog"]))
	check("Close demo asks, because the project has changes", lambda: (d["close asked"]["dialog"] > 4, d["close asked"]["dialog"]))
	text = "\n".join(lines)
	after = text.partition("[tas_test] after close")[2]
	checks.append(("closed, by the user" in text and "closed, owner=free" in text and "ir=CMainMenu" in after, "control: the demo is closed by the user, the main menu is back"))
	checks.append(("open over an empty scene" in after and "again" in d, "control: it opens again, and the game quits with it open"))
	pictures = {name: picture(h, "control_" + name, out, "control_" + name) for name in ("roll", "drag", "captured", "typing", "close", "console")}
	for name in sorted(pictures):
		checks.append((pictures[name] is not None, "control: picture " + name))
	# The console clears its part of the picture to one grey; without the half the editor could not be seen.
	grey = [row[-3:] == b"\x20\x20\x20" for row in pictures["console"]["rows"]] if pictures["console"] else []
	checks.append((bool(grey) and all(grey[2:350]) and not any(grey[370:]), "control: the console covers the upper half only, the editor stays below (%d of %d rows)" %
		(sum(grey), len(grey))))


PINK = (255, 105, 180)
CLOSE = (780, 401)		# "Save and close" at 1280x720


def actor(line):
	return [struct.unpack("<f", struct.pack("<I", int(v, 16)))[0] for v in re.search(r"pos=(\w+) (\w+) (\w+)", line).groups()]


def path_pixels(image):
	"""The see-through list has the path at 35 %: full pink comes from the list that GamePersistent's hook tests against the level."""
	return sum(1 for row in image["rows"][30:550] for x in range(200, 1060) if max(abs(row[x * 3 + i] - v) for i, v in enumerate(PINK)) < 40)


def run_supersample(h, checks, out):
	"""R1 with r__supersample above 1: the hook draws into a target that is larger than the window."""
	label = "supersample r1"
	lines = game(h, checks, label, expand(SUPERSAMPLE), "r1", "1280x720", extra={"r__supersample": "4"})
	d = dumps(lines)
	checks.append((any("SSample: 2048x1440" in l for l in lines), "%s: the renderer's target is 2048x1440" % label))
	image = picture(h, "supersample", out, "supersample_r1")
	pink = path_pixels(image) if image else 0
	checks.append((pink > 200, "%s: the depth-tested path is in the level's picture (%d pixels)" % (label, pink)))
	hook = [int(d.get(name, {}).get("hook", 0)) for name in ("first", "second")]
	checks.append((hook[1] > hook[0] > 0, "%s: the hook in the level's picture drew it (%d frames, then %d)" % (label, hook[0], hook[1])))


def run_level(h, checks, out, renderer):
	label = "level " + renderer
	lines = game(h, checks, label, expand(LEVEL.replace("RR", renderer)), renderer, "1280x720")
	d = dumps(lines)
	seen = [l for l in lines if l.startswith("[tas_test] actor ")]
	places = [actor(l) for l in seen]
	times = [int(re.search(r"gtime=(\w+)", l).group(1), 16) for l in seen]
	checks.append((any("open over the level" in l for l in lines) and "level flown" in d and
		math.dist(d["level"]["pos"], d["level flown"]["pos"]) > 2, "%s: the camera flies over the level" % label))
	consoles = [d.get(name, {}) for name in ("console", "console gone")]
	checks.append((consoles[0].get("capture") == 0 and consoles[0].get("ir") == "class_CConsole" and "CReceiver" in str(consoles[1].get("ir")) and
		consoles[1].get("dialog") == 0, "%s: the console frees the captured mouse, takes the input and gives it back (%s)" %
		(label, [(c.get("capture"), c.get("ir")) for c in consoles])))
	held, lost = d.get("held drag", {}), d.get("lost drag", {})
	before = consoles[1]
	checks.append((held.get("drag") == 6 and held.get("key") != before.get("key") and lost.get("drag") == 0 and lost.get("key") == before.get("key") and
		lost.get("dialog") == 0 and lost.get("undo") == before.get("undo"), "%s: a drag that loses the input is taken back (key %s, %s, %s)" %
		(label, before.get("key"), held.get("key"), lost.get("key"))))
	good = len(places) == 4
	checks.append((good and math.dist(places[0], places[1]) < 0.05, "%s: the player stands while W flies the camera" % label))
	checks.append((good and times[2] > times[1] > times[0] and math.dist(places[2], places[3]) > 0.3,
		"%s: after the close the game goes on and W moves the player (%s)" % (label, ["%.2f m" % math.dist(a, b) for a, b in zip(places, places[1:])])))
	pictures = {}
	for name in ("keys", "flown", "after"):
		pictures[name] = picture(h, "level_%s_%s" % (renderer, name), out, "level_%s_%s" % (renderer, name))
		checks.append((pictures[name] is not None, "%s: picture %s" % (label, name)))
	pink = {name: path_pixels(image) for name, image in pictures.items() if image}
	checks.append((pink.get("keys", 0) > 200 and pink.get("after", 1) < 20, "%s: the depth-tested path is in the level's picture (%s pixels)" % (label, pink)))
	# The same list would be drawn without the hook too, by the renderer after the level: only its counter tells.
	hook = [int(d.get(name, {}).get("hook", 0)) for name in ("level", "level flown")]
	checks.append((hook[1] > hook[0] > 0, "%s: the hook in the level's picture drew the depth-tested list (%d frames, then %d)" % (label, hook[0], hook[1])))


def run_overlays(h, checks, pages, out, renderer):
	label = "overlays " + renderer
	text = OVERLAYS.replace("RR", renderer)
	lines = game(h, checks, label, text, renderer, "1280x720", extra=OVERLAYS_ON)
	checks.append((sum("shot tas_test_srm_shell_over" in l and l.startswith("- ") for l in lines) == 4, "%s: four pictures of finished frames" % label))
	images = {name: picture(h, "over_%s_%s" % (renderer, name), out, "over_%s_%s" % (renderer, name)) for name in ("menu", "empty", "level", "game")}
	page = read_png(os.path.join(pages, "ed_stub_keys_720.png"))
	if not all(images.values()):
		checks.append((False, "%s: a picture is missing: %s" % (label, [n for n, i in images.items() if not i])))
		return
	over24, over64, mean, all24 = compare(h, images["empty"], page, "keys", os.path.join(out, "diff_over_%s.png" % renderer))
	checks.append((over24 < 0.005 and over64 < 0.001, "%s: with all overlays on the interface equals its preview page (%.3f %% of the pixels over 24, %.3f %% over 64)" %
		(label, over24 * 100, over64 * 100)))

	def text_pixels(image):
		# The overlays are bright text at the left edge. Beside the outline and between it and the top bar the editor has none.
		return sum(1 for row in image["rows"][28:560] for x in range(0, 7) if min(row[x * 3:x * 3 + 3]) > 200)
	count = {name: text_pixels(image) for name, image in images.items()}
	checks.append((count["menu"] > 50 and count["game"] > 50 and count["level"] == 0 and count["empty"] == 0,
		"%s: the overlays are there before and after the editor, not over it (bright pixels at the left edge: %s)" % (label, count)))


def run(h, options):
	checks = []
	out = os.path.join(h.OUT_DIR, NAME)
	os.makedirs(out, exist_ok=True)
	only = os.environ.get("SRM_SHELL_ONLY", "pictures,control,level,supersample,overlays,plain").split(",")
	if "pictures" in only or "overlays" in only:
		pages = build_pages(h, checks)
	if "pictures" in only:
		run_pictures(h, checks, pages, out, "r1", 1280, 720)
		run_pictures(h, checks, pages, out, "r2", 1920, 1080)
	if "control" in only:
		run_control(h, checks, out)
	if "level" in only or "supersample" in only or "overlays" in only:
		h.install_saves({"tas_test_srm": "tas_srm_escape"})
	for renderer in ("r1", "r2"):
		if "level" in only:
			run_level(h, checks, out, renderer)
		if "overlays" in only:
			run_overlays(h, checks, pages, out, renderer)
	if "supersample" in only:
		run_supersample(h, checks, out)
	if "plain" in only:
		lines = game(h, checks, "plain", PLAIN, "r1", "1280x720", [])
		checks.append((any(re.search(r"Unknown command:\s+srm_demos_test_shell", l) for l in lines), "without -srm_test the command does not exist"))
	return checks
