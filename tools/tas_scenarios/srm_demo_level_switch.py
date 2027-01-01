"""A demo opens in the engine (design 2026-12-14-srm-demos, G.1 to G.4, G.7, L.2 "level_switch"; package P23a).

Needs the fixtures of srm_demo_fixture in the private demos folder (fx_cordon, fx_loads, fx_run). The harness commands
srm_demos_test_open, _seek and _view exist only with the start flag -srm_test. On R1 and R2 (TAS_RENDERERS chooses):

Game "open": a save is loaded, the timer armed (timer_reset), and fx_loads opened over the running game. One time in the
middle of every segment: the demo stands there, a level segment has its own level loaded and shows its world, every
other one the recorded 2D list on black. In the first level segment the recorded camera then plays for 2 s, and the free
camera is flown along a line. After the close: the main menu, the owner is free, the timer never ran and its panel stands;
a normal start of the same save works.
Game "switch": fx_loads, five times from its first level to the last one and back. The private memory at the last visit
of the first level is less than 50 MiB above that at the second one.
Game "cycles": fx_cordon is opened and closed ten times, then a game is started, saved and loaded.
Game "typed": the commands a player can type inside a demo. save and quicksave are refused, load with a name that does not
exist and an unknown demo name do nothing, the main menu opens and closes over the demo, vid_restart keeps it, another demo
replaces the open one, load of a save ends the demo and loads it, quit ends the process.
Game "menu": a take of the main menu, recorded in this game, has no level at all: it plays, the main menu opens over it, it closes.
Game "size": a paused game runs, the demo opened over it plays; vid_restart with a picture of the other shape and back: the
state and the picture are those of before.
Game "rough": the state at a time before the first camera of a level does not depend on the place visited before, Esc opens
and closes the main menu, the timer cannot be started by hand, the commands of a server do nothing, and a seek into another
level is dropped when the demo is closed, or a save loaded, in the same frame.
Game "seams": what the editor and the render job use: a host in front of the session stays there over a change of the level, the
groups of the 2D list are chosen, a demo opens by its path.
Game "missing" (first renderer only): copies of fx_cordon with changed names. With a level that is not installed the demo
is refused before the running game is touched, and the timer stays as it was. So is one whose frames are of a newer version.
Game "world": every take of TAS_SRM_WORLD_TAKES (a folder, for example the takes of P19b) is opened, played at three places
and closed: models that are not installed are told, nothing ends the process. One of them is opened again with changed
names of models.
Pictures: intermediate/tas_tests/srm_demo_level_switch/.
A short game first reads the segments of fx_loads (and of the world takes) in demo time (srm_demos_test_segments): fx_loads
is a take of a TAS run, played at game pace, so its demo time is not the file time of its INDEX.
"""
import glob
import os
import re
import shutil
import struct
import zlib

NAME = "srm_demo_level_switch"
ORDER = 428
FLAGS = ("-srm_test", "-tas_test")
SAVE = "tas_test_srmplay"
GROWTH_MIB = 50


# ---------------------------------------------------------------------------------------------
# The file: its blocks, and a copy with changed names. The segments come from the game (srm_demo_common.demo_times): a
# seek goes in demo time, which is not the file time of the INDEX for a take of a TAS run (fx_loads is one).

def blocks(data):
	at = 64
	while at + 40 <= len(data) and data[at:at + 4] == b"SRB1":
		stored = struct.unpack_from("<I", data, at + 24)[0]
		yield at, data[at + 4], data[at + 40:at + 40 + stored]
		at += 40 + stored


def inflate(data, at, payload):
	return zlib.decompress(payload, -15) if data[at + 6] == 1 else payload


def drawn(path, t0, t1):
	"""Did the recorded game draw a picture between the two file times (ms)? Its 2D list begins anew with every epoch."""
	with open(path, "rb") as f:
		data = f.read()
	return any(kind in (0x10, 0x15) and t0 <= struct.unpack_from("<Q", data, at + 16)[0] // 1000 < t1 for at, kind, _ in blocks(data))


def renamed(path, target, changes):
	"""A copy with other names in the dictionary (same length) and right checksums: the reader calls it altered and plays it."""
	with open(path, "rb") as f:
		data = f.read()
	out, changed = bytearray(data[:64]), 0
	end = 64
	for at, kind, payload in blocks(data):
		head = bytearray(data[at:at + 40])
		if kind == 0x02:
			raw = inflate(data, at, payload)
			for old, new in changes:
				changed += raw.count(old)
				raw = raw.replace(old, new)
			head[6], payload = 0, raw
			struct.pack_into("<II", head, 24, len(raw), len(raw))
			struct.pack_into("<I", head, 36, zlib.crc32(bytes(payload), zlib.crc32(bytes(head[:36]))) & 0xFFFFFFFF)
		out += head + payload
		end = at + 40 + len(payload)
	with open(target, "wb") as f:
		f.write(out)
	return changed


def newer_frames(path, target):
	"""A copy whose FRAME blocks say version 2, with right checksums (E.11)."""
	with open(path, "rb") as f:
		data = bytearray(f.read())
	changed = 0
	for at, kind, payload in list(blocks(bytes(data))):
		if kind == 0x10:
			data[at + 5] = 2
			struct.pack_into("<I", data, at + 36, zlib.crc32(payload, zlib.crc32(bytes(data[at:at + 36]))) & 0xFFFFFFFF)
			changed += 1
	with open(target, "wb") as f:
		f.write(data)
	return changed


# ---------------------------------------------------------------------------------------------
# What a game logs

REPORT = re.compile(r"srm_demos_test: phase=(\w+) t=(\d+) length=(\d+) segment=(\S+) level=(\S+) loaded=(\S+) world=(\d) view=(\d) speed=(\S+) "
	r"list=(\d+) left_out=(\d+) pos=(\S+) dir=(\S+) fov=(\S+) fov_y=(\S+) far=(\S+) global=(\d+)")
FIELDS = ("phase", "t", "length", "segment", "level", "loaded", "world", "view", "speed", "list", "left_out", "pos", "dir", "fov", "fov_y",
	"far", "global")
MISSING = re.compile(r"srm_demos_test: puppets=(\d+) effects=(\d+) lights=(\d+) missing models=(\d+) effects=(\d+) inside models=(\d+),(\d+),(\d+) state=(.*)$")


def report(c, lines, name):
	"""The state line of srm_demos_test_seek in a section, as a dict; {} without one."""
	for line in c.section(lines, name):
		match = REPORT.match(line)
		if match:
			return dict(zip(FIELDS, match.groups()))
	return {}


def vector(text):
	return [float(v) for v in text.split(",")]


def distance(a, b):
	return sum((x - y) ** 2 for x, y in zip(a, b)) ** 0.5


def timer(c, lines, name):
	"""(running, armed, RTA in us, RTA as the panel shows it) of srm_timer_dump in a section."""
	for line in c.section(lines, name):
		if "[srm_timer] dump" in line:
			return tuple((re.search(r"\b%s=(\S+)" % key, line) or [0, "?"])[1] for key in ("running", "armed", "rta_us", "rta_hud"))
	return ("?",) * 4


def picture(h, out, label):
	"""The screenshot as an image, copied as .png; None without one."""
	path = os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % label)
	image = h.load_image(path)
	if image:
		h.write_png(image, os.path.join(out, label + ".png"))
	return image


def spread(image):
	"""(mean, share of pixels that are not black) of the picture."""
	total = bright = 0
	for row in image["rows"]:
		for i in range(0, len(row), 12):
			value = max(row[i], row[i + 1], row[i + 2])
			total += value
			bright += value > 12
	count = max(1, sum(len(row) // 12 for row in image["rows"]))
	return total / float(count), bright / float(count)


def differing(a, b):
	"""The share of the pixels of which a channel differs by more than 8: the levels are dark at their noon."""
	n = 0
	for x, y in zip(a["rows"], b["rows"]):
		for i in range(0, len(x), 12):
			n += max(abs(x[i] - y[i]), abs(x[i + 1] - y[i + 1]), abs(x[i + 2] - y[i + 2])) > 8
	return 4 * n / float(a["width"] * a["height"])


def play(h, c, test, lines, renderer, **more):
	config = c.base_config(renderer="renderer_" + renderer, srm_timer="on", srm_demos_indicator="0")
	result = c.play(h, NAME + "_" + test, lines, config, flags=FLAGS, **more)
	for line in result.log_lines:
		if "srm demo:" in line or "[srm_timer] dump" in line:
			h.note("%s %s log: %s" % (renderer, test, line[:300]))
	return result


def state(name):
	return ["@log " + name, "srm_demos_test_seek", "srm_timer_dump " + name.replace(" ", "_"), "@log -"]


def shot(label):
	return ["tas_editor_ui screenshot " + label, "@wait_frames 3"]


def opened(name):
	return ["srm_demos_test_open " + name, "@wait_ms 1500", "@wait_level", "@wait_frames 5"]


def at(ms, speed="0"):
	"""There, with the level of that time: the switch starts in the next frame."""
	return ["srm_demos_test_seek %d %s" % (ms, speed), "@wait_frames 5", "@wait_level", "@wait_frames 10"]


# ---------------------------------------------------------------------------------------------
# Games

def run_open(h, c, checks, r, out, demos, loads):
	parts = [p for p in loads if p[2] - p[1] >= 50]		# the menu before a start lasts one frame
	label = "open " + r
	checks.append((sum(p[0] == "level" for p in parts) >= 3, "%s: segments of fx_loads in demo time: %s" % (label, " ".join("%s %d-%d" % p[:3] for p in parts))))
	lines = ["@timeout 400", "@wait_menu", c.load_line(SAVE), "@wait_level", "@wait_ms 1000", "timer_reset", "@wait_frames 5"] + state("before") + \
		opened("fx_loads") + state("ready")
	first = None
	for i, (kind, t0, t1, _, _) in enumerate(parts):
		lines += at((t0 + t1) // 2) + state("part %d" % i) + shot("sw_%s_part%d_%s" % (r, i, kind))
		if kind == "level" and first is None and t1 - t0 > 4000:
			first = i
			lines += at(t0 + 1000, "1") + state("play 0") + ["@wait_ms 2000"] + state("play 1") + at(t0 + 2000) + state("recorded") + \
				shot("sw_%s_recorded" % r) + ["srm_demos_test_view 1", "@wait_frames 3"] + state("free")
			lines += ["FLY", "srm_demos_test_view 3", "@wait_frames 3"]
	# The camera of a first run is not known here: the line starts at the origin of the level of fx_loads' first segment (Cordon).
	fly = []
	for k in range(30):
		fly += ["srm_demos_test_view 1 %.2f 12 %.2f %.1f -20 75" % (-206.0 + 0.5 * k, -152.0 + 0.5 * k, 3.0 * k), "@wait_frames 2"]
		if k in (0, 29):
			fly += state("fly %d" % k) + shot("sw_%s_fly%d" % (r, k))
	lines = [x for line in lines for x in (fly if line == "FLY" else [line])]
	lines += ["srm_demos_test_open", "@wait_frames 5", "@wait_menu", "@wait_ms 1000"] + state("closed") + ["@wait_ms 2000"] + state("closed later") + \
		[c.load_line(SAVE), "@wait_level", "@wait_ms 2000"] + state("game") + shot("sw_%s_game" % r) + ["@log end", "@flush", "quit"]
	log = play(h, c, "open", lines, r)
	checks.append(c.ran(h, log, label))
	log = log.log_lines
	for i, (kind, t0, t1, f0, f1) in enumerate(parts):
		s, image = report(c, log, "part %d" % i), picture(h, out, "sw_%s_part%d_%s" % (r, i, kind))
		mean, share = spread(image) if image else (0, 0)
		good = s.get("phase") == "showing" and s["segment"] == kind and int(s["t"]) == (t0 + t1) // 2
		if kind == "level":
			good = good and s["world"] == "1" and s["level"] == s["loaded"] and share > 0.2
		else:
			# The screen of the game keeps its last picture until it draws the next one, and so does the demo: the menu between two
			# levels draws nothing (the old level goes, the new one starts), so it holds the last picture of the level before it.
			# Where the game drew, its 2D list is shown on black, or the picture before it while the middle comes first.
			held = s["world"] == "1" and s["loaded"] != "-" and share > 0.2
			shown = s["world"] == "0" and int(s["list"]) > 0 and share > 0.02
			before = [p for p in loads if p[2] == t0]
			good = good and (held if before and before[0][0] == "level" and not drawn(demos["fx_loads"], f0, f1) else shown or held)
		checks.append((good, "%s: segment %d (%s) at %s ms: level %s, loaded %s, world %s, %s commands of the 2D list, %.0f %% of the picture not black"
			% (label, i, kind, s.get("t"), s.get("level"), s.get("loaded"), s.get("world"), s.get("list"), share * 100)))
	a, b = report(c, log, "play 0"), report(c, log, "play 1")
	if a and b:
		passed, moved = int(b["t"]) - int(a["t"]), int(b["global"]) - int(a["global"])
		checks.append((1700 < passed < 2600 and abs(moved - passed) < 300, "%s: 2 s of play: demo time %d ms, recorded engine time %d ms" % (label, passed, moved)))
	else:
		checks.append((False, "%s: no state while it plays" % label))
	recorded, free = report(c, log, "recorded"), report(c, log, "free")
	checks.append((bool(recorded and free) and recorded["view"] == "3" and free["view"] == "1" and recorded["pos"] == free["pos"] and
		float(recorded["far"]) > 10 and recorded["far"] == free["far"], "%s: the free camera starts where the recorded one stands: %s, %s, far plane %s"
		% (label, recorded.get("pos"), free.get("pos"), free.get("far"))))
	f0, f1 = report(c, log, "fly 0"), report(c, log, "fly 29")
	images = [picture(h, out, "sw_%s_%s" % (r, n)) for n in ("recorded", "fly0", "fly29", "game")]
	checks.append((bool(f0 and f1) and distance(vector(f0["pos"]), vector(f1["pos"])) > 15 and all(images) and
		differing(images[1], images[2]) > 0.1 and spread(images[2])[1] > 0.2, "%s: the free camera flies from %s to %s" % (label, f0.get("pos"), f1.get("pos"))))
	before, inside, closed, later = [timer(c, log, n) for n in ("before", "recorded", "closed", "closed later")]
	checks.append((before[:2] == inside[:2] == closed[:2] == later[:2] == ("0", "1") and closed[2:] == later[2:] == before[2:],
		"%s: the armed timer stands: running and armed before %s, inside %s, after %s and %s, RTA %s, %s, %s" % (label, before[:2], inside[:2], closed[:2],
		later[:2], before[2], closed[2], later[2])))
	checks.append(("srm_demos_test: phase=closed owner=free" in c.section(log, "closed"), "%s: the owner is free after the close" % label))
	checks.append((timer(c, log, "game")[0] == "1", "%s: a normal game starts after it, and its timer" % label))


def run_switch(h, c, checks, r, demos, loads):
	parts = [p for p in loads if p[0] == "level"]
	label, memory = "switch " + r, {}
	smoke = h.scenario_helper("srm_demo_record_smoke")
	first, last = [(p[1] + p[2]) // 2 for p in (parts[0], parts[-1])]
	lines = ["@timeout 500", "@wait_menu"] + opened("fx_loads")
	for i in range(5):
		lines += at(first) + state("first %d" % i) + ["@log memory %d" % i, "@flush", "@wait_ms 4000"] + at(last) + state("last %d" % i)
	lines += at(first) + state("first 5") + ["@log memory 5", "@flush", "@wait_ms 4000", "quit"]
	hooks = {"[tas_test] memory %d" % i: (lambda i=i: memory.__setitem__(i, (smoke.private_bytes(h) or 0) / 1048576.0)) for i in range(6)}
	log = play(h, c, "switch", lines, r, on_line=hooks)
	checks.append(c.ran(h, log, label))
	states = [(report(c, log.log_lines, "first %d" % i), "first") for i in range(6)] + [(report(c, log.log_lines, "last %d" % i), "last") for i in range(5)]
	names = {side: set(s.get("loaded") for s, where in states if where == side) for side in ("first", "last")}
	checks.append((all(s.get("world") == "1" and s["loaded"] == s["level"] for s, _ in states) and len(names["first"]) == len(names["last"]) == 1 and
		names["first"] != names["last"], "%s: five times %s to %s and back" % (label, *[",".join(str(n) for n in names[s]) for s in ("first", "last")])))
	growth = memory.get(5, 0) - memory.get(1, 0)
	checks.append((memory.get(1, 0) > 0 and memory.get(5, 0) > 0 and growth < GROWTH_MIB, "%s: private memory on the first level, visits 1 to 6: %s MiB, "
		"from the second to the last %+.1f (limit %d)" % (label, " ".join("%.0f" % memory.get(i, 0) for i in range(6)), growth, GROWTH_MIB)))


def run_cycles(h, c, checks, r):
	label = "cycles " + r
	lines = ["@timeout 500", "@wait_menu"]
	for i in range(10):
		lines += opened("fx_cordon") + state("open %d" % i) + ["srm_demos_test_open", "@wait_frames 5", "@wait_menu", "@wait_frames 20"] + state("closed %d" % i)
	lines += [c.load_line(SAVE), "@wait_level", "@wait_ms 1000", "save " + SAVE + "_2", "@wait_ms 1000", "load " + SAVE + "_2", "@wait_frames 5", "@wait_level",
		"@wait_ms 1000", "@log end", "@flush", "quit"]
	log = play(h, c, "cycles", lines, r)
	h.remove_file(os.path.join(h.saves_dir(), SAVE + "_2.sav"))
	h.remove_file(os.path.join(h.saves_dir(), SAVE + "_2.dds"))
	checks.append(c.ran(h, log, label))
	good = sum(report(c, log.log_lines, "open %d" % i).get("phase") == "showing" and
		"srm_demos_test: phase=closed owner=free" in c.section(log.log_lines, "closed %d" % i) for i in range(10))
	checks.append((good == 10, "%s: ten times opened and closed (%d right), then a game, a save and its load" % (label, good)))


def run_typed(h, c, checks, r, out):
	label = "typed " + r
	lines = ["@timeout 400", "@wait_menu"] + opened("fx_cordon") + at(30000) + state("start") + \
		["@log refused", "save tas_test_srmplay_no", "quicksave", "load tas_test_no_such_save", "g_kill", "srm_demos_test_open no_such_demo",
		"srm_demos_test_open ..\\user", "srm_demos_record 1", "@wait_frames 10", "@log -"] + state("after refused") + \
		["main_menu on", "@wait_frames 30"] + shot("sw_%s_menu" % r) + state("menu") + ["main_menu off", "@wait_frames 10"] + state("menu off") + \
		["vid_restart", "@wait_ms 3000"] + at(30000) + state("restarted") + shot("sw_%s_restarted" % r) + \
		opened("fx_run") + state("other") + at(5000) + ["load " + SAVE, "@wait_frames 10", "@wait_level", "@wait_ms 1500"] + state("loaded") + \
		["@log actor", "@actor", "@log -"] + opened("fx_cordon") + state("again") + ["@flush", "quit"]
	log = play(h, c, "typed", lines, r)
	checks.append(c.ran(h, log, label))
	log = log.log_lines
	start, after = report(c, log, "start"), report(c, log, "after refused")
	refused = c.section(log, "refused")
	checks.append((bool(start) and start == after and sum("there is no game to save" in x for x in refused) == 2 and any("no such save" in x for x in refused) and
		not any(x.startswith("tas_test_srmplay_no") for x in os.listdir(h.saves_dir())), "%s: save, quicksave and a wrong load do nothing: %d lines, the demo "
		"stands at %s" % (label, len(refused), after.get("t"))))
	same = [report(c, log, n) for n in ("menu", "menu off", "restarted")]
	menu = picture(h, out, "sw_%s_menu" % r)
	restarted = picture(h, out, "sw_%s_restarted" % r)
	checks.append((all(s.get("phase") == "showing" and s["t"] == start.get("t") for s in same) and bool(menu and restarted) and spread(restarted)[1] > 0.2,
		"%s: the main menu opens and closes over the demo, vid_restart keeps it" % label))
	other = report(c, log, "other")
	checks.append((other.get("phase") == "showing" and other["length"] != start.get("length"), "%s: another demo replaces the open one (length %s, %s)" %
		(label, start.get("length"), other.get("length"))))
	checks.append(("srm_demos_test: phase=closed owner=free" in c.section(log, "loaded") and any("[tas_test] actor tick=" in x for x in log),
		"%s: load of a save ends the demo and starts that game" % label))
	checks.append((report(c, log, "again").get("phase") == "showing", "%s: a demo opens over that game; quit inside it ends the process" % label))


def press(key):
	return ["tas_test_input now key %s down" % key, "@wait_frames 4", "tas_test_input now key %s up" % key, "@wait_ms 1000"]


def receiver(c, lines, name):
	"""Who takes the keys: tas_test_input dump in a section."""
	for line in c.section(lines, name):
		match = re.search(r" ir=(\S+)", line)
		if match:
			return match.group(1)
	return "?"


def run_size(h, c, checks, r, out, demos, loads):
	label = "size " + r
	parts = [p for p in loads if p[0] == "level"]
	last = (parts[-1][1] + parts[-1][2]) // 2
	# The exposure of R2 stands while the demo stands: every picture comes after the same 2 s of play.
	there = at(last) + at(last - 2500, "1") + ["@wait_ms 2500"] + at(last)
	size = ["@wait_ms 3000", "@wait_frames 10"] + there
	lines = ["@timeout 300", "@wait_menu", c.load_line(SAVE), "@wait_level", "@wait_ms 1000"] + press("kPAUSE") + opened("fx_loads") + \
		at(parts[0][1] + 2000, "1") + state("play 0") + ["@wait_ms 1500"] + state("play 1") + there + state("before") + shot("sw_%s_size0" % r) + \
		["vid_mode 1024x768", "vid_restart"] + size + state("narrow") + shot("sw_%s_size1" % r) + ["vid_mode 1280x720", "vid_restart"] + size + state("back") + \
		shot("sw_%s_size2" % r) + ["srm_demos_test_open", "@wait_frames 5", "@wait_menu", c.load_line(SAVE), "@wait_level", "@wait_ms 1500",
		"vid_mode 1024x768", "vid_restart", "@wait_ms 3000", "@log actor", "@actor", "@log end", "@flush", "quit"]
	log = play(h, c, "size", lines, r)
	checks.append(c.ran(h, log, label))
	log = log.log_lines
	a, b = report(c, log, "play 0"), report(c, log, "play 1")
	checks.append((bool(a and b) and int(b["t"]) - int(a["t"]) > 1000, "%s: opened over a paused game it plays: %s to %s ms" % (label, a.get("t"), b.get("t"))))
	before, narrow, back = [report(c, log, n) for n in ("before", "narrow", "back")]
	images = [picture(h, out, "sw_%s_size%d" % (r, i)) for i in range(3)]
	# The sky is in the upper third. Pixel by pixel the leaves differ: the engine filters textures otherwise after any vid_restart.
	sky = [spread({"rows": image["rows"][:image["height"] // 3]})[0] if image else -1 for image in images]
	checks.append((before.get("world") == "1" and before == narrow == back and all(images) and images[1]["width"] == 1024 and abs(sky[0] - sky[2]) < 3,
		"%s: 4:3 and back after a game ran: states equal %s, %s; mean of the upper third %.1f, %.1f, %.1f" % (label, before == narrow, before == back, *sky)))
	checks.append((any("[tas_test] actor tick=" in x for x in log), "%s: a game after it stands a change of the shape too" % label))


def run_rough(h, c, checks, r, demos, loads):
	label = "rough " + r
	parts = [p for p in loads if p[0] == "level"]
	first, last = [(p[1] + p[2]) // 2 for p in (parts[0], parts[-1])]
	early = [p[1] + 100 for p in parts] + [parts[0][1] + 900]
	lines = ["@timeout 400", "@wait_menu", "timer_reset"] + opened("fx_loads")
	for k, come in enumerate((first, last)):
		for i, t in enumerate(early):
			lines += at(come) + at(t) + state("early %d %d" % (i, k))
	lines += at(first)
	for k, key in enumerate(("", "kESCAPE", "kESCAPE", "kESCAPE", "kESCAPE")):
		lines += (press(key) if key else []) + ["@log esc %d" % k, "tas_test_input dump", "@wait_frames 2", "@log -"]
	lines += ["main_menu on", "@wait_frames 10", "timer_start_split", "@wait_frames 10"] + state("timer") + ["main_menu off", "@wait_frames 10"] + \
		["srm_demos_test_seek %d 0" % last, "srm_demos_test_open", "@wait_frames 10"] + state("closed") + ["@wait_menu"] + opened("fx_loads") + at(first) + \
		["srm_demos_test_seek %d 0" % last, "load " + SAVE, "@wait_frames 10", "@wait_level", "@wait_ms 1500", "@log actor", "@actor", "@log -"] + \
		opened("fx_loads") + at(first) + state("sv 0") + ["sv_addmap none", "sv_statistic_save", "net_sv_clearstats", "sv_timelimit 5", "@wait_frames 5"] + \
		state("sv 1") + ["@log end", "@flush", "quit"]
	log = play(h, c, "rough", lines, r)
	checks.append(c.ran(h, log, label))
	log = log.log_lines
	pairs = [[report(c, log, "early %d %d" % (i, k)) for k in range(2)] for i in range(len(early))]
	checks.append((all(a and a == b for a, b in pairs), "%s: behind the start of a level the state is the same from both sides: %s" % (label,
		" / ".join("%s ms world %s,%s pos %s,%s" % (a.get("t"), a.get("world"), b.get("world"), a.get("pos"), b.get("pos")) for a, b in pairs))))
	seen = [receiver(c, log, "esc %d" % k) for k in range(5)]
	checks.append((len(set(seen[0::2])) == 1 and seen[1] == seen[3] == "CMainMenu" != seen[0], "%s: Esc opens and closes the main menu: %s" % (label, " ".join(seen))))
	checks.append((timer(c, log, "timer")[0] == "0", "%s: the timer does not start by hand over a demo: %s" % (label, timer(c, log, "timer"))))
	checks.append(("srm_demos_test: phase=closed owner=free" in c.section(log, "closed"), "%s: a seek and a close in one frame: closed" % label))
	checks.append((any("[tas_test] actor tick=" in x for x in log), "%s: a seek and load in one frame: the game runs" % label))
	a, b = report(c, log, "sv 0"), report(c, log, "sv 1")
	checks.append((bool(a) and a == b, "%s: the commands of a server do nothing" % label))


def run_seams(h, c, checks, r, out, demos, loads):
	label = "seams " + r
	parts = [p for p in loads if p[0] == "level"]
	first, last = [(p[1] + p[2]) // 2 for p in (parts[0], parts[-1])]
	count = lambda name: ["@log " + name, "srm_demos_test_front", "@log -"]
	lines = ["@timeout 300", "@wait_menu"] + opened("fx_loads") + at(first) + ["srm_demos_test_front 1", "@wait_frames 30"] + count("front 0") + at(last) + \
		state("behind") + count("front 1") + shot("sw_%s_hud0" % r) + ["srm_demos_test_hud 0", "@wait_frames 5"] + shot("sw_%s_hud1" % r) + \
		["srm_demos_test_front 0", "@wait_frames 10"] + count("front 2") + ["@wait_frames 10"] + state("alone") + count("front 3") + \
		["srm_demos_test_front 1", "srm_demos_test_open", "@wait_frames 10", "@wait_menu"] + state("closed") + count("front 4") + \
		opened(os.path.abspath(demos["fx_cordon"])) + state("path") + ["@log end", "@flush", "quit"]
	log = play(h, c, "seams", lines, r)
	checks.append(c.ran(h, log, label))
	log = log.log_lines
	front = []
	for k in range(5):
		found = [re.search(r"front=(\d) planned=(\d+) shown=(\d+) rendered=(\d+)", x) for x in c.section(log, "front %d" % k)]
		front.append(tuple(int(v) for v in found[0].groups()) if found and found[0] else (-1, 0, 0, 0))
	behind, alone = report(c, log, "behind"), report(c, log, "alone")
	checks.append(([f[0] for f in front] == [1, 1, 0, 0, 0] and front[0][1] >= 25 and front[1][1] > front[0][1] + 10 and front[1][2] == front[1][3] and
		front[2] == front[3] and behind.get("world") == "1" and behind == alone, "%s: a host in front of the session, over a change of the level and away again: %s" % (label, front)))
	images = [picture(h, out, "sw_%s_hud%d" % (r, i)) for i in range(2)]
	text = [sum(row[i] > 240 and row[i + 1] > 240 and row[i + 2] > 240 for row in image["rows"][:440] for i in range(0, 3 * 420, 3)) if image else -1 for image in images]
	checks.append((text[0] > 1000 and 0 <= text[1] < text[0] // 10, "%s: without a group the panel of the timer is gone: %d and %d white pixels" % (label, *text)))
	checks.append(("srm_demos_test: phase=closed owner=free" in c.section(log, "closed") and report(c, log, "path").get("phase") == "showing",
		"%s: a close takes the front away, and a demo opens by its path (%s ms long)" % (label, report(c, log, "path").get("length"))))


def run_missing(h, c, checks, r, demos):
	label = "missing " + r
	target = os.path.join(c.demos_dir(h), "fx_nolevel.srdm")
	count = renamed(demos["fx_cordon"], target, [(b"l01_escape", b"l01_escaqe")])
	newer = os.path.join(c.demos_dir(h), "fx_newer.srdm")
	frames = newer_frames(demos["fx_cordon"], newer)
	lines = ["@timeout 200", "@wait_menu", c.load_line(SAVE), "@wait_level", "@wait_ms 1000", "timer_reset", "@wait_frames 5"] + state("before") + \
		["@log open", "srm_demos_test_open fx_nolevel", "@wait_ms 2500", "@log newer", "srm_demos_test_open fx_newer", "@wait_ms 2500", "@log -"] + state("after") + ["@log actor", "@actor", "@log end", "@flush", "quit"]
	log = play(h, c, "missing", lines, r)
	os.remove(target)
	os.remove(newer)
	checks.append(c.ran(h, log, label))
	log = log.log_lines
	checks.append((frames > 0 and any("a newer version of the game recorded it" in x for x in c.section(log, "newer")),
		"%s: a demo with frames of a newer version is refused: %s" % (label, " / ".join(x for x in c.section(log, "newer") if "srm demo:" in x))))
	told = [x for x in c.section(log, "open") if "srm demo:" in x]
	checks.append((count > 0 and any("the level 'l01_escaqe' is not installed" in x for x in told) and any("none of its levels is installed" in x for x in told) and
		"srm_demos_test: phase=closed owner=free" in c.section(log, "after"), "%s: a demo without its level is refused: %s" % (label, " / ".join(told))))
	before, after = timer(c, log, "before"), timer(c, log, "after")
	checks.append((before[:3] == after[:3] and before[:2] == ("0", "1"), "%s: the game goes on and the armed timer stands: %s, %s" % (label, before[:3], after[:3])))


def run_menu(h, c, checks, r, out):
	label = "menu " + r
	target = os.path.join(c.demos_dir(h), "fx_menuonly.srdm")
	if os.path.isfile(target):
		os.remove(target)
	lines = ["@timeout 120", "@wait_menu", "@wait_ms 1000", "srm_demos_record 1", "@wait_ms 3000", "srm_demos_record 0", "@wait_ms 1000",
		"srm_demos_savecurrent fx_menuonly", "@wait_ms 1000", "srm_demos_test_open fx_menuonly", "@wait_ms 1500", "srm_demos_test_seek 1500 0", "@wait_frames 5"] + \
		state("shown") + shot("sw_%s_menuonly" % r) + ["main_menu on", "@wait_frames 20", "main_menu off", "@wait_frames 5"] + state("again") + \
		["srm_demos_test_open", "@wait_frames 10"] + state("closed") + ["@wait_menu", c.load_line(SAVE), "@wait_level", "@wait_ms 500", "@log end", "@flush", "quit"]
	log = play(h, c, "menu", lines, r)
	if os.path.isfile(target):
		os.remove(target)
	checks.append(c.ran(h, log, label))
	log = log.log_lines
	shown, again = report(c, log, "shown"), report(c, log, "again")
	checks.append((shown.get("phase") == "showing" and shown["segment"] == "menu" and shown["loaded"] == "-" and int(shown["list"]) > 0 and
		again.get("t") == shown["t"] and bool(picture(h, out, "sw_%s_menuonly" % r)) and "srm_demos_test: phase=closed owner=free" in c.section(log, "closed"),
		"%s: a take of the menu plays without a level (%s commands), the main menu opens over it, it closes, a game starts" % (label, shown.get("list"))))


def run_world(h, c, checks, r, out):
	folder = os.environ.get("TAS_SRM_WORLD_TAKES", "")
	takes = sorted(glob.glob(os.path.join(folder, "**", "*.srdm"), recursive=True)) if folder else []
	if not takes:
		h.note("world %s: not run: no take in TAS_SRM_WORLD_TAKES" % r)
		return
	names, lines = [], ["@timeout 900", "@wait_menu"]
	for i, path in enumerate(takes):
		names.append(("fx_world%d" % i, path))
		shutil.copyfile(path, os.path.join(c.demos_dir(h), names[-1][0] + ".srdm"))
	changed = renamed(takes[0], os.path.join(c.demos_dir(h), "fx_world_renamed.srdm"), [(b"actors\\", b"actorz\\"), (b"weapons\\", b"weaponz\\")])
	names.append(("fx_world_renamed", takes[0]))
	times = c.demo_times(h, [name for name, _ in names])
	names = [(name, path, times[name][0]) for name, path in names]
	for name, _, parts in names:
		lines += opened(name)
		for k, (kind, t0, t1, _, _) in enumerate([p for p in parts if p[0] == "level"][:3]):
			lines += at(t0 + (t1 - t0) // 2, "1") + ["@wait_ms 1500"] + state("%s %d" % (name, k)) + shot("sw_%s_%s_%d" % (r, name, k))
		lines += ["srm_demos_test_open", "@wait_frames 5", "@wait_menu", "@wait_frames 10"]
	log = play(h, c, "world", lines + ["@log end", "@flush", "quit"], r)
	for name, _, _ in names:
		os.remove(os.path.join(c.demos_dir(h), name + ".srdm"))
	checks.append(c.ran(h, log, "world " + r))
	for name, path, parts in names:
		for k in range(len([p for p in parts if p[0] == "level"][:3])):
			s = report(c, log.log_lines, "%s %d" % (name, k))
			m = next(filter(None, (MISSING.match(x) for x in c.section(log.log_lines, "%s %d" % (name, k)))), None)
			picture(h, out, "sw_%s_%s_%d" % (r, name, k))
			puppets, _, _, models = [int(v) for v in m.groups()[:4]] if m else (0, 0, 0, 0)
			want = not name.endswith("renamed") or (changed > 0 and models > 0)
			checks.append((s.get("world") == "1" and puppets > 0 and want, "world %s: %s (%s), level part %d: %s at %s ms, %s" %
				(r, name, os.path.basename(path), k, s.get("loaded"), s.get("t"), m.group(0)[len("srm_demos_test: "):] if m else "no state")))


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	demos = {name: os.path.join(c.demos_dir(h), name + ".srdm") for name in ("fx_cordon", "fx_loads", "fx_run")}
	lost = [name for name, path in demos.items() if not os.path.isfile(path)]
	if lost:
		return [(False, "no fixture %s: run srm_demo_fixture first" % ", ".join(lost))]
	h.install_saves({SAVE: c.SAVE_FROM})
	out = os.path.join(h.OUT_DIR, NAME)
	os.makedirs(out, exist_ok=True)
	renderers = [r.replace("renderer_", "") for r in os.environ.get("TAS_RENDERERS", "r1,r2").split(",")]
	games = os.environ.get("TAS_SRM_GAMES", "open,switch,cycles,typed,menu,size,rough,seams,missing,world").split(",")
	checks = []
	loads = []
	if any(game in games for game in ("open", "switch", "size", "rough", "seams")):
		loads = c.demo_times(h, ["fx_loads"])["fx_loads"][0]
		if not loads:
			return [(False, "the game told no segments of fx_loads (srm_demos_test_segments)")]
	for i, r in enumerate(renderers):
		if "open" in games:
			run_open(h, c, checks, r, out, demos, loads)
		if "switch" in games:
			run_switch(h, c, checks, r, demos, loads)
		if "cycles" in games:
			run_cycles(h, c, checks, r)
		if "typed" in games:
			run_typed(h, c, checks, r, out)
		if "menu" in games:
			run_menu(h, c, checks, r, out)
		if "size" in games:
			run_size(h, c, checks, r, out, demos, loads)
		if "rough" in games:
			run_rough(h, c, checks, r, demos, loads)
		if "seams" in games:
			run_seams(h, c, checks, r, out, demos, loads)
		if "missing" in games and i == 0:
			run_missing(h, c, checks, r, demos)
		if "world" in games:
			run_world(h, c, checks, r, out)
	c.set_aside(h, NAME)
	return checks
