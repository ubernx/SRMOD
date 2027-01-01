"""Console variables act in demos (design 3, 5 and 8.3): the timer,
the speedometer, the position, the crosshair, rs_vis_distance and rs_stats of an open demo follow the present values, whatever
the take was recorded with.

Game "record": three takes in one game, from the user's save barplate (read only; it has a weapon) with the harness save of
Cordon behind it: lc_on with timer, speedometer, position and crosshair on, a start and eight splits of the timer and a change
of the level; lc_off with all of them off; lc_r8 with other places, sizes, precision, every speed line (D11) and
cl_dynamiccrosshair off. No run of the timer ends (that takes the final sequence), so the Total time and
srm_timer_total_time_color are not covered. srm_overlay_take_test, when it
is built (xr_3da/tests/srm_overlay_take_test.cpp), rebuilds every 2D list of the three and compares it with the recorded one.
Game "player": lc_on and lc_off are played; variables are typed while the demo is open. Every state is judged by the lines of
srm_demos_test_overlay and the report of srm_demos_test_seek, and has a picture. With the variables of the recording the lines
must be recorded commands of the take (same group, text, place, size and colour). The fixed cross that is computed for
lc_on is compared with the one that lc_r8 recorded.
Game "editor": the same in the editor, a part of the states.
Game "film": render jobs of lc_on with the overlays off, moved, and moved with rs_stats on (which a film never has).
Pictures: intermediate/tas_tests/srm_demo_live_cvars/. Environment: TAS_RENDERERS (first entry, default r2), SRM_CASES
(player,editor,film).
"""
import os
import re
import shutil
import struct
import subprocess
import zlib

NAME = "srm_demo_live_cvars"
ORDER = 430
FLAGS = ("-srm_test", "-tas_test")
BAR_FROM, BAR = "barplate", "tas_test_srmlc_bar"

LINE_NAMES = ("horizontal", "accel", "jerk", "vertical", "average", "distance", "max", "jump_max", "jump_gap", "jump_speed")
LABELS = ("ups:", "accl:", "jerk:", "vups:", "avg:", "dist:", "max:", "jmax:", "gap:", "javg:")
DEFAULT_LINES = ("horizontal", "vertical", "average", "distance")
COLOURS = {"heading": "FFFFFF", "run_idle": "006400", "run_active": "39FF14", "map_idle": "4169E1", "map_active": "00BFFF",
	"real_idle": "FFFFFF", "real_active": "FFFFFF", "splits_maps": "FFFFFF", "splits_times": "FFFFFF", "total": "FFD700",
	"total_time": "FFD700"}
# Every variable of section 3 that the takes are recorded with and the states change.
BASE = {"srm_timer": "on", "srm_timer_x": "0", "srm_timer_y": "0", "srm_timer_size": "1", "srm_timer_precision": "3",
	"srm_timer_draw_real_time": "on", "srm_timer_draw_run_time": "on", "srm_timer_draw_map_time": "on",
	"srm_timer_draw_splits": "on", "srm_timer_splits_absolute": "off",
	"srm_speedometer": "1", "srm_speedometer_x": "50", "srm_speedometer_y": "300", "srm_speedometer_size": "2",
	"srm_speedometer_draw_labels": "1", "srm_show_position": "on", "srm_show_position_x": "500", "srm_show_position_y": "180",
	"srm_show_position_size": "2", "hud_crosshair": "on", "hud_crosshair_dist": "on", "cl_dynamiccrosshair": "on",
	"rs_vis_distance": "1", "rs_stats": "off"}
BASE.update({"srm_speedometer_draw_" + n: "1" if n in DEFAULT_LINES else "0" for n in LINE_NAMES})
BASE.update({"srm_timer_%s_color" % n: "0x" + v for n, v in COLOURS.items()})
OFF = {"srm_timer": "off", "srm_speedometer": "0", "srm_show_position": "off", "hud_crosshair": "off", "hud_crosshair_dist": "off"}
R8 = dict({"srm_timer_size": "1.5", "srm_timer_precision": "2", "srm_timer_x": "400", "srm_timer_y": "60",
	"srm_speedometer_size": "3", "srm_speedometer_x": "900", "srm_speedometer_y": "200", "srm_show_position_x": "40",
	"srm_show_position_y": "560", "srm_show_position_size": "1.5", "cl_dynamiccrosshair": "off"}, **{"srm_speedometer_draw_" + n: "1" for n in LINE_NAMES})
UNIQUE = {n: "%02X%02X%02X" % (16 + 16 * i, 255 - 16 * i, 128) for i, n in enumerate(sorted(COLOURS))}
ALL_LINES = {"srm_speedometer_draw_" + n: "1" for n in LINE_NAMES}

OVERLAY = re.compile(r"srm_demos_test_overlay: overlay group=(\d+) x=(\S+) y=(\S+) h=(\S+) s=(\S+) c=([0-9A-F]{8}) text=(.*)$")
SUMMARY = re.compile(r"srm_demos_test_overlay: overlays t=(\d+) commands=(\d+) timer=(\d) speed=(\d) position=(\d) crosshair=(\S+) font=(\S+)")
FAR = re.compile(r"srm_demos_test: phase=(\w+) t=(\d+) .* far=(\S+) ")


def sets(values):
	return ["%s %s" % item for item in values.items()]


def press(key, ms):
	return ["tas_test_input now key %s down" % key, "@wait_ms 100", "tas_test_input now key %s up" % key, "@wait_ms %d" % ms]


# ---------------------------------------------------------------------------------------------
# The takes

def record_lines(c):
	def run(splits, between):
		out = ["timer_start_split"] + c.play_lines(5)
		for _ in range(splits):
			out += ["@wait_ms %d" % between, "timer_start_split"]
		return out

	def take(name, values, lines, first=False):
		# "start server" only from the menu: over a level the engine asserts.
		load = [c.load_line(BAR)] if first else ["load " + BAR, "@wait_frames 5"]
		return sets(dict(BASE, **values)) + load + ["@wait_level", "@wait_ms 2000"] + press("k2", 2500) + \
			["timer_reset", "@wait_frames 5", "srm_demos_record 1", "@wait_ms 3000"] + lines + \
			["@wait_ms 1500", "srm_demos_record 0", "@wait_ms 1500", "srm_demos_savecurrent " + name, "@wait_ms 1500"]

	# The category has 8 splits and all are made. The run does not end: only the final sequence ends one.
	on = run(8, 600) + ["@wait_ms 2000", "load " + c.SAVE, "@wait_frames 5", "@wait_level", "@wait_ms 1500"] + c.play_lines(5) + ["@wait_ms 1000"]
	return ["@timeout 400", "@wait_menu"] + take("lc_on", {}, on, True) + take("lc_off", OFF, run(1, 600)) + \
		take("lc_r8", R8, run(3, 700)) + ["@log end", "@flush", "quit"]


def recorded_texts(c, path):
	"""(timer event times in us, the set of (group, text, x, y, height, scale, colour) of every text command the take ever set)."""
	with open(path, "rb") as f:
		data = f.read()
	at, events, texts = 64, [], []
	while at + 40 <= len(data) and data[at:at + 4] == b"SRB1":
		stream, codec = data[at + 4], data[at + 6]
		t_us = struct.unpack_from("<Q", data, at + 16)[0]
		stored = struct.unpack_from("<I", data, at + 24)[0]
		payload = data[at + 40:at + 40 + stored]
		at += 40 + stored
		if stream not in (0x15, 0x21):		# UI2D, EVT
			continue
		raw, p = zlib.decompress(payload, -15) if codec == 1 else payload, 0
		while p < len(raw):
			delta, p = c.varint(raw, p)
			t_us += delta
			kind = raw[p]
			length, p = c.varint(raw, p + 1)
			body = raw[p:p + length]
			p += length
			if stream == 0x21 and kind == c.EVT_TIMER:
				events.append((t_us, body[0]))
			elif stream == 0x15 and kind == c.UI2D_SET:
				group, q = body[0], c.varint(body, 1)[1]
				if body[q] != c.PRIM_TEXT:
					continue
				q = c.varint(body, q + 3)[1]		# texture
				colour = struct.unpack_from("<I", body, q)[0]
				q = c.varint(body, q + 4)[1]		# font
				x, q = c.varint(body, q)
				y, q = c.varint(body, q)
				x, y = [((v >> 1) ^ -(v & 1)) / 16.0 for v in (x, y)]
				height, scale = struct.unpack_from("<ff", body, q)
				size, q = c.varint(body, q + 9)
				texts.append((group, body[q:q + size].decode("latin-1"), x, y, height, scale, "%08X" % colour))
	return events, texts


def recorded(line, texts):
	group, x, y, h, s, colour, text = line
	return any(g == group and t == text and abs(x - rx) <= 0.07 and abs(y - ry) <= 0.07 and abs(h - rh) <= 0.02 and
		abs(s - rs) <= 0.002 and colour == rc for g, t, rx, ry, rh, rs, rc in texts)


def early_split(c, output, events):
	"""Whether the only difference that srm_overlay_take_test printed is one delta text of a split, built one list early: the
	recorder stamps a SPLIT record in front of the stamp of a list whose picture was drawn before the split."""
	total = re.search(r"commands: recorded (\d+), built (\d+), equal (\d+)", output)
	causes = [x for x in output.split("  second pass")[0].splitlines() if re.match(r"    \S.*\s\d+$", x) and
		not x.startswith("    variables: ")]
	made = re.findall(r"^        t=(\d+) kind0 made g11 .* '(\([-+]?[\d:.]+\))'$", output, re.M)
	if not total or len(causes) != 1 or len(made) != 1:
		return False
	recorded_count, built, equal = map(int, total.groups())
	t, text = int(made[0][0]), made[0][1]
	return (recorded_count == equal == built - 1 and
		bool(re.match(r"    timer: built text with no recorded one at its place, level kind 0\s+1$", causes[0])) and
		bool(re.search(r"delta texts differ 1 of \d+ t=%d kind0 rec '' made '%s'; reference texts differ 0 of " % (t, re.escape(text)), output)) and
		any(k == c.TIMER_SPLIT and 0 <= t - at <= 50000 for at, k in events))


def take_test(h, c, checks, label, path):
	exe = os.path.join(h.REPO, "intermediate", "srm_tests_bin", "srm_overlay_take_test", "srm_overlay_take_test.exe")
	if not os.path.isfile(exe):
		h.note("%s: srm_overlay_take_test is not built: not run (%s)" % (label, exe))
		return
	done = subprocess.run([exe, path], capture_output=True, text=True, errors="replace", timeout=600)
	for line in done.stdout.splitlines():
		h.note("take test %s: %s" % (label, line))
	known = done.returncode != 0 and early_split(c, done.stdout, recorded_texts(c, path)[0])
	checks.append((done.returncode == 0 or known, "%s: srm_overlay_take_test rebuilds every recorded overlay command%s (exit %d)" %
		(label, " but for the known delta text of a split one list early" if known else "", done.returncode)))


# ---------------------------------------------------------------------------------------------
# States

class State:
	def __init__(self, name, t, values=None, speed=0, shot=True):
		self.name, self.t, self.values, self.speed, self.shot = name, t, values or {}, speed, shot


def state_lines(s, restore, shot, editor=False):
	seek = ["srm_demos_test_shell seek %d" % s.t, "@wait_ms 500"] if editor else ["srm_demos_test_seek %d 0" % s.t, "@wait_frames 5"]
	lines = sets(s.values) + seek + ["@wait_level"]
	if s.speed:
		lines += ["srm_demos_test_seek %d %d" % (s.t, s.speed), "@wait_ms 700", "srm_demos_test_seek %d 0" % (s.t + 500)]
	lines += ["@wait_frames 20", "@log state " + s.name, "srm_demos_test_overlay", "srm_demos_test_seek", "@log -"]
	if s.shot:
		lines += shot(s.name)
	return lines + sets({k: restore[k] for k in s.values})


class Seen:
	"""What a state showed: lines [(group, x, y, h, s, colour, text)], the summary and the far plane."""

	def __init__(self, c, log, name):
		part = c.section(log, "state " + name)
		self.lines = [(int(m.group(1)),) + tuple(float(m.group(k)) for k in (2, 3, 4, 5)) + (m.group(6), m.group(7))
			for m in map(OVERLAY.match, part) if m]
		found = [m for m in map(SUMMARY.match, part) if m]
		self.summary = dict(zip(("t", "commands", "timer", "speed", "position", "crosshair", "font"), found[-1].groups())) if found else {}
		found = [m for m in map(FAR.match, part) if m]
		self.far = float(found[-1].group(3)) if found else 0.0

	def group(self, g):
		return [l for l in self.lines if l[0] == g]

	def texts(self, g):
		return [l[6] for l in self.group(g)]


def shifted(a, b, g, dx, dy):
	"""The lines of group g of b are those of a, moved by (dx, dy)."""
	one, two = a.group(g), b.group(g)
	return bool(one) and len(one) == len(two) and all(q[6] == p[6] and abs(q[1] - p[1] - dx) <= 0.07 and abs(q[2] - p[2] - dy) <= 0.07 and
		q[3:6] == p[3:6] for p, q in zip(one, two))


def scaled(a, b, g, factor):
	"""The first line of group g has factor times the line height and the scale: both follow the size, as in the live game."""
	one, two = a.group(g), b.group(g)
	return bool(one) and bool(two) and all(abs(two[0][k] / one[0][k] - factor) <= 0.04 * factor for k in (3, 4))


def changed(a, b, box=(0.0, 0.0, 1.0, 1.0)):
	"""The number of pixels of the box that differ clearly between two pictures."""
	if not a or not b or a["width"] != b["width"] or a["height"] != b["height"]:
		return -1
	x0, x1 = int(box[0] * a["width"]) * 3, int(box[2] * a["width"]) * 3
	n = 0
	for p, q in zip(a["rows"][int(box[1] * a["height"]):int(box[3] * a["height"])], b["rows"][int(box[1] * b["height"]):int(box[3] * b["height"])]):
		if p[x0:x1] != q[x0:x1]:
			n += sum(1 for i in range(x0, x1, 3) if abs(p[i] - q[i]) + abs(p[i + 1] - q[i + 1]) + abs(p[i + 2] - q[i + 2]) > 90)
	return n


def pictures(h, out, names):
	found = {}
	for name in names:
		path = os.path.join(h.screenshots_dir(), "tas_test_lc_%s.tga" % name)
		image = h.load_image(path) if os.path.isfile(path) else None
		if image:
			h.write_png(image, os.path.join(out, name + ".png"))
			found[name] = image
			os.remove(path)
	return found


def status(lines, name, variables):
	"""The values the console prints for the variables in a section."""
	part = "\n".join(lines)
	return {v: m.group(1) for v in variables for m in [re.search(r"^(?:- %s |%s = )(.*)$" % (re.escape(v), re.escape(v)), part, re.M)] if m}


def ask(c, log, name, variables):
	return status(c.section(log, name), name, variables)


def asking(name, variables):
	return ["@log " + name] + list(variables) + ["@log -"]


# ---------------------------------------------------------------------------------------------
# The player

def times(events, path, c):
	"""Demo times in ms of the states of lc_on: armed, running, finished, in Cordon. The take is not of a lockstep run: file
	time is demo time."""
	take = c.read_take(path)
	starts = [t for t, k in events if k == c.TIMER_START]
	splits = [t for t, k in events if k == c.TIMER_SPLIT]
	start = starts[0] if starts else 3000000
	first = splits[0] if splits else start + 6000000
	last = splits[-1] if splits else first
	end = take.end["t_us"] if take.end else take.blocks[-1][1]
	return {"idle": (start - 1500000) // 1000, "run": (start + first) // 2000, "done": (last + 1500000) // 1000, "cordon": (end - 2500000) // 1000}


def player_states(t):
	s = [State("base", t["run"]), State("control", t["run"]), State("base_idle", t["idle"]), State("base_done", t["done"]),
		State("base_cordon", t["cordon"])]
	s += [State("timer_off", t["run"], {"srm_timer": "off"}), State("timer_back", t["run"], {"srm_timer": "1"}),
		State("timer_x", t["run"], {"srm_timer_x": "300"}), State("timer_y", t["run"], {"srm_timer_y": "200"}),
		State("timer_size", t["run"], {"srm_timer_size": "2"}), State("precision", t["run"], {"srm_timer_precision": "1"}),
		State("no_rta", t["run"], {"srm_timer_draw_real_time": "off"}), State("no_igt", t["run"], {"srm_timer_draw_run_time": "off"}),
		State("no_map", t["run"], {"srm_timer_draw_map_time": "off"}), State("no_splits", t["run"], {"srm_timer_draw_splits": "off"}),
		State("absolute", t["done"], {"srm_timer_splits_absolute": "on"})]
	unique = {"srm_timer_%s_color" % n: "0x" + v for n, v in UNIQUE.items()}
	s += [State("colours_" + at, t[at], unique) for at in ("idle", "run")]
	s += [State("speed_off", t["run"], {"srm_speedometer": "0"}), State("speed_x", t["run"], {"srm_speedometer_x": "600"}),
		State("speed_y", t["run"], {"srm_speedometer_y": "400"}), State("speed_size", t["run"], {"srm_speedometer_size": "3"}),
		State("no_labels", t["run"], {"srm_speedometer_draw_labels": "0"}), State("lines_all", t["run"], ALL_LINES)]
	s += [State("line_no_" + n, t["run"], dict(ALL_LINES, **{"srm_speedometer_draw_" + n: "0"}), shot=False) for n in LINE_NAMES]
	s += [State("pos_off", t["run"], {"srm_show_position": "off"}), State("pos_x", t["run"], {"srm_show_position_x": "800"}),
		State("pos_y", t["run"], {"srm_show_position_y": "500"}), State("pos_size", t["run"], {"srm_show_position_size": "3"}),
		State("pos_alone", t["run"], {"srm_timer": "off", "srm_speedometer": "0"}),
		State("cross_off", t["run"], {"hud_crosshair": "off"}), State("cross_nodist", t["run"], {"hud_crosshair_dist": "off"}),
		State("cross_static", t["run"], {"cl_dynamiccrosshair": "off"}),
		State("vis_half", t["run"], {"rs_vis_distance": "0.5"}), State("vis_more", t["run"], {"rs_vis_distance": "1.4"}),
		State("stats", t["run"], {"rs_stats": "on"})]
	return s


# Values that are not the recorded ones, set once: they must hold over seeks, play, pause and the change of the level, and
# nothing of the demo may write its own back.
HELD = {"srm_timer": "off", "srm_speedometer_x": "600", "hud_crosshair": "off", "rs_vis_distance": "0.6"}
HOLD_STEPS = (("held_first", "run", 0), ("held_done", "done", 0), ("held_level", "cordon", 0), ("held_return", "run", 0),
	("held_play", "run", 1))
# Printed with the demo open and after its close.
LEFT = {"srm_timer": "off", "srm_timer_x": "77", "srm_speedometer": "0", "srm_speedometer_size": "4", "srm_show_position": "off",
	"hud_crosshair": "off", "hud_crosshair_dist": "off", "cl_dynamiccrosshair": "off", "rs_vis_distance": "0.8"}


def hold_lines(t, shot):
	lines = sets(HELD)
	for name, at, speed in HOLD_STEPS:
		lines += state_lines(State(name, t[at], speed=speed), BASE, shot) + asking("asked " + name, HELD)
	lines += ["main_menu on", "@wait_frames 20", "main_menu off", "@wait_frames 20"]
	lines += state_lines(State("held_menu", t["run"]), BASE, shot) + asking("asked held_menu", HELD)
	return lines + sets({k: BASE[k] for k in HELD})


def off_states(t_off):
	on = {k: BASE[k] for k in OFF}
	return [State("off_base", t_off), State("off_on", t_off, on), State("off_moved", t_off, dict(on, **{"srm_timer_x": "300",
		"srm_speedometer_x": "600", "srm_show_position_x": "800"})), State("off_again", t_off)]


def judge(checks, label, c, log, shots, texts):
	seen = {}

	def get(name):
		if name not in seen:
			seen[name] = Seen(c, log, name)
		return seen[name]

	def check(name, good, what, detail=""):
		checks.append((bool(good), "%s %s: %s%s" % (label, name, what, "" if good else " " + str(detail))))

	def differs(a, b, what, box=(0.0, 0.0, 1.0, 1.0)):
		n = changed(shots.get(a), shots.get(b), box)
		check(b, n > 150, "the picture shows it, %s" % what, "%d pixels differ" % n)

	base = get("base")
	for name in ("base", "base_idle", "base_done", "base_cordon"):
		s = get(name)
		text = [l for l in s.lines if l[0] in (11, 12, 13)]
		missing = [l for l in text if not recorded(l, texts)]
		check(name, s.group(11) and s.group(12) and s.group(13) and not missing, "with the recorded values every overlay line "
			"(%d) is a recorded command of the take" % len(text), "not recorded: %s of %d; %s" % (missing[:3], len(text), s.summary))
	check("base", base.summary.get("crosshair") == "rec" and len(base.group(3)) >= 2 and base.summary.get("font") == "take",
		"the recorded crosshair with its distance, the take's font", (base.summary, base.group(3)))

	s = get("timer_off")
	check("timer_off", not s.group(11) and not s.group(17) and s.summary.get("timer") == "0" and s.group(12) and s.group(13),
		"srm_timer 0 takes the panel away, nothing else", s.summary)
	differs("base", "timer_off", "no panel")
	check("timer_back", get("timer_back").lines == base.lines, "srm_timer 1: the same lines as before")
	check("timer_x", shifted(base, get("timer_x"), 11, 300, 0), "srm_timer_x 300 moves the panel by 300", get("timer_x").group(11)[:2])
	check("timer_y", shifted(base, get("timer_y"), 11, 0, 200), "srm_timer_y 200 moves the panel by 200", get("timer_y").group(11)[:2])
	check("timer_size", scaled(base, get("timer_size"), 11, 2.0), "srm_timer_size 2 doubles the panel", get("timer_size").group(11)[:2])
	coarse = [x for x in get("precision").texts(11) if re.match(r"^\d+:\d\d\.\d+$", x)]
	check("precision", coarse and all(len(x.split(".")[1]) == 1 for x in coarse), "srm_timer_precision 1: every time has one decimal", coarse)
	for name, word in (("no_rta", "RTA"), ("no_igt", "IGT"), ("no_map", "Map")):
		check(name, word in base.texts(11) and word not in get(name).texts(11) and len(get(name).group(11)) < len(base.group(11)),
			"the row %s is gone" % word, get(name).texts(11))
	check("no_splits", len(get("no_splits").group(11)) <= len(base.group(11)) - 16 and "Total" in get("no_splits").texts(11),
		"srm_timer_draw_splits 0: the split rows are gone (%d lines of %d left)" % (len(get("no_splits").group(11)), len(base.group(11))))
	a, b = get("base_done").texts(11), get("absolute").texts(11)
	check("absolute", a and b and a != b, "srm_timer_splits_absolute 1 shows other row texts after the last split", b)

	def colours(name):
		return {l[5][2:] for l in get(name).group(11)}

	wanted = {"colours_idle": ("heading", "real_idle", "run_idle", "map_idle", "splits_maps", "splits_times", "total"),
		"colours_run": ("heading", "real_active", "run_active", "map_active", "splits_maps", "splits_times", "total")}
	for name, keys in wanted.items():
		missing = [k for k in keys if UNIQUE[k] not in colours(name)]
		check(name, not missing, "the colours %s act" % " ".join(keys), "missing: %s in %s" % (missing, sorted(colours(name))))

	check("speed_off", not get("speed_off").group(12) and get("speed_off").summary.get("speed") == "0" and get("speed_off").group(11),
		"srm_speedometer 0 takes it away", get("speed_off").summary)
	differs("base", "speed_off", "no speedometer")
	check("speed_x", shifted(base, get("speed_x"), 12, 550, 0), "srm_speedometer_x 600 (recorded 50) moves it", get("speed_x").group(12)[:2])
	check("speed_y", shifted(base, get("speed_y"), 12, 0, 100), "srm_speedometer_y 400 (recorded 300) moves it", get("speed_y").group(12)[:2])
	check("speed_size", len(get("speed_size").group(12)) and scaled(base, get("speed_size"), 12, 1.5), "srm_speedometer_size 3 (recorded 2)",
		get("speed_size").group(12)[:2])
	check("no_labels", len(get("no_labels").group(12)) == len(base.group(12)) and all(re.match(r"^-?\d+\.\d{3}$", x)
		for x in get("no_labels").texts(12)), "srm_speedometer_draw_labels 0: numbers only", get("no_labels").texts(12))

	def labels(name):
		return [x.split()[0] for x in get(name).texts(12) if x.split()]

	check("base", labels("base") == ["ups:", "vups:", "avg:", "dist:"], "the four recorded speed lines", labels("base"))
	check("lines_all", labels("lines_all") == list(LABELS), "all ten speed lines, in draw order", labels("lines_all"))
	for n, word in zip(LINE_NAMES, LABELS):
		check("line_no_" + n, labels("line_no_" + n) == [x for x in LABELS if x != word], "only %s is gone" % word, labels("line_no_" + n))

	check("pos_off", not get("pos_off").group(13) and get("pos_off").summary.get("position") == "0", "srm_show_position 0 takes it away",
		get("pos_off").summary)
	differs("base", "pos_off", "no position")
	check("pos_x", shifted(base, get("pos_x"), 13, 300, 0), "srm_show_position_x 800 (recorded 500) moves it", get("pos_x").group(13)[:2])
	check("pos_y", shifted(base, get("pos_y"), 13, 0, 320), "srm_show_position_y 500 (recorded 180) moves it", get("pos_y").group(13)[:2])
	check("pos_size", scaled(base, get("pos_size"), 13, 1.5), "srm_show_position_size 3 (recorded 2)", get("pos_size").group(13)[:2])
	s = get("pos_alone")
	check("pos_alone", s.group(13) and not s.group(11) and not s.group(12), "the position without timer and speedometer (D24)", s.summary)

	s = get("cross_off")
	check("cross_off", not s.group(3) and s.summary.get("crosshair") == "-", "hud_crosshair 0: no crosshair", (s.summary, s.group(3)))
	differs("base", "cross_off", "no crosshair", (0.4, 0.35, 0.6, 0.7))

	def distance(name):
		return [x for x in get(name).texts(3) if re.match(r"^\s*\d+\.\d$", x)]

	check("cross_nodist", distance("base") and not distance("cross_nodist") and get("cross_nodist").group(3),
		"hud_crosshair_dist 0 takes the distance %s away" % distance("base"), get("cross_nodist").group(3))
	a, b = [[l for l in get(n).group(3) if not l[6]] for n in ("base", "cross_static")]
	check("cross_static", a and b and a != b, "cl_dynamiccrosshair 0: the cross has another spread than the recorded one", (a, b))

	for name, value in (("vis_half", 0.5), ("vis_more", 1.4)):
		s = get(name)
		check(name, base.far > 0 and abs(s.far / base.far - value) <= 0.01, "rs_vis_distance %g: far plane %.1f of %.1f recorded" %
			(value, s.far, base.far))
	control = changed(shots.get("base"), shots.get("control"), (0.0, 0.0, 0.5, 0.7))
	n = changed(shots.get("base"), shots.get("stats"), (0.0, 0.0, 0.5, 0.7))
	check("stats", control >= 0 and n > 1000 and n > 5 * control, "rs_stats on draws the statistics over the demo",
		"%d pixels differ, %d between two pictures without" % (n, control))

	for name in [n for n, _, _ in HOLD_STEPS] + ["held_menu"]:
		s = get(name)
		asked = ask(c, log, "asked " + name, HELD)
		moved = s.group(12) and all(abs(l[1] - 600) < 200 and l[1] >= 599 for l in s.group(12))
		there = get({"held_level": "base_cordon", "held_done": "base_done"}.get(name, "base"))
		check(name, not s.group(11) and not s.group(3) and moved and there.far > 0 and abs(s.far / there.far - 0.6) <= 0.01,
			"the typed values hold: no timer, no crosshair, speedometer at 600, far plane %.1f" % s.far, (s.summary, s.group(12)[:2]))
		check(name, asked.get("srm_timer") == "off" and asked.get("hud_crosshair") == "off" and asked.get("srm_speedometer_x") == "600"
			and asked.get("rs_vis_distance", "").startswith("0.6"), "the console still has the typed values", asked)
	check("held_level", get("held_level").summary.get("t") != get("held_first").summary.get("t"), "seen at another time",
		get("held_level").summary)


def judge_off(checks, label, c, log, shots, reference):
	seen = {n: Seen(c, log, n) for n in ("off_base", "off_on", "off_moved", "off_again")}

	def check(name, good, what, detail=""):
		checks.append((bool(good), "%s %s: %s%s" % (label, name, what, "" if good else " " + str(detail))))

	base, on, moved = seen["off_base"], seen["off_on"], seen["off_moved"]
	check("off_base", base.summary and not base.lines and base.summary.get("crosshair") == "-",
		"a take recorded with everything off shows nothing with the same values", (base.summary, base.lines[:3]))
	check("off_on", on.group(11) and on.group(12) and on.group(13) and on.summary.get("crosshair") == "live" and
		[x for x in on.texts(3) if re.match(r"^\s*\d+\.\d$", x)], "switched on: timer, speedometer, position, crosshair and distance",
		(on.summary, on.texts(3)))
	n = changed(shots.get("off_base"), shots.get("off_on"))
	check("off_on", n > 1500, "the picture shows them", "%d pixels differ" % n)
	for g, what in ((11, "the panel"), (12, "the speedometer"), (13, "the position")):
		a, b = on.group(g), reference.group(g)
		check("off_on", a and b and abs(a[0][1] - b[0][1]) <= 0.07 and abs(a[0][2] - b[0][2]) <= 0.07 and abs(a[0][3] - b[0][3]) <= 0.02 and
			a[0][4] == b[0][4], "%s stands where the take recorded with it has it" % what, (a[:1], b[:1]))
	for g, dx in ((11, 300), (12, 550), (13, 300)):
		a, b = on.group(g), moved.group(g)
		check("off_moved", a and b and abs(b[0][1] - a[0][1] - dx) <= 0.07, "group %d moved by %d" % (g, dx), (a[:1], b[:1]))
	check("off_again", not seen["off_again"].lines, "with the recorded values again: nothing", seen["off_again"].lines[:3])


def shot(name):
	# The finished picture of the frame, the statistics included.
	return ["@wait_frames 3", "srm_demos_test_shell shot tas_test_lc_" + name, "@wait_frames 3"]


def opened(command):
	return [command, "@wait_ms 1500", "@wait_level", "@wait_ms 1500", "srm_demos_test_view 3", "@wait_frames 5"]


def closed():
	return ["srm_demos_test_open", "@wait_frames 10", "@wait_menu", "@wait_frames 10"]


def game(h, c, checks, renderer, name, lines, **more):
	config = c.base_config(renderer="renderer_" + renderer, srm_demos_indicator="0", srm_demos_editor_ui_scale="1", **BASE)
	result = c.play(h, NAME + "_" + name, lines, config, flags=FLAGS, timeout_s=700, **more)
	checks.append(c.ran(h, result, name))
	return result.log_lines


def run_player(h, c, checks, r, out, t, t_off, t_r8, texts):
	states, off = player_states(t), off_states(t_off)
	lines = ["@timeout 600", "@wait_menu"] + opened("srm_demos_test_open lc_on")
	for s in states:
		lines += state_lines(s, BASE, shot)
	lines += hold_lines(t, shot)
	# The demo is closed with other values than it was opened with: they stay.
	lines += sets(LEFT) + ["@wait_frames 5"] + asking("asked open", LEFT) + closed() + asking("asked closed", LEFT) + sets(dict(BASE, **OFF))
	lines += opened("srm_demos_test_open lc_off")
	for s in off:
		lines += state_lines(s, dict(BASE, **OFF), shot)
	lines += closed()
	# lc_r8 was recorded with cl_dynamiccrosshair off: with the present value on, its recorded cross is shown as it is.
	lines += sets(BASE) + opened("srm_demos_test_open lc_r8") + state_lines(State("r8", t_r8, shot=False), BASE, shot) + closed()
	log = game(h, c, checks, r, "player", lines + ["@log end", "@flush", "quit"])
	shots = pictures(h, out, [s.name for s in states + off] + [n for n, _, _ in HOLD_STEPS] + ["held_menu"])
	judge(checks, "player", c, log, shots, texts)
	judge_off(checks, "player", c, log, shots, Seen(c, log, "base"))
	# The first vertex of the cross (below the middle) holds the spread.
	computed, recorded_cross = [[l for l in Seen(c, log, n).group(3) if not l[6]] for n in ("cross_static", "r8")]
	checks.append((bool(computed) and bool(recorded_cross) and abs(computed[0][1] - recorded_cross[0][1]) <= 0.07 and
		abs(computed[0][2] - recorded_cross[0][2]) <= 0.07, "player: the computed fixed cross starts where the one recorded with "
		"cl_dynamiccrosshair 0 does: %s / %s" % (computed[:1], recorded_cross[:1])))
	a, b = ask(c, log, "asked open", LEFT), ask(c, log, "asked closed", LEFT)
	checks.append((len(a) == len(LEFT) and a == b, "player: the present values are the same after the demo is closed: %s / %s" % (a, b)))


def run_editor(h, c, checks, r, out, t, t_off, texts):
	wanted = ("base", "timer_off", "timer_x", "timer_size", "precision", "speed_off", "speed_x", "lines_all", "pos_off", "pos_x",
		"cross_off", "cross_nodist", "vis_half", "stats", "control", "base_done", "base_cordon")
	states = [s for s in player_states(t) if s.name in wanted]
	states.sort(key=lambda s: wanted.index(s.name))
	off = off_states(t_off)
	lines = ["@timeout 600", "@wait_menu", "@wait_ms 1000"] + opened("srm_demos_editor lc_on")
	for s in states:
		s.name = "ed_" + s.name
		lines += state_lines(s, BASE, shot, True)
	lines += closed() + sets(dict(BASE, **OFF)) + opened("srm_demos_editor lc_off")
	for s in off:
		s.name = "ed_" + s.name
		lines += state_lines(s, dict(BASE, **OFF), shot, True)
	lines += closed()
	log = game(h, c, checks, r, "editor", lines + ["@log end", "@flush", "quit"])
	shots = pictures(h, out, [s.name for s in states + off])
	seen = {n: Seen(c, log, "ed_" + n) for n in wanted + ("off_base", "off_on", "off_moved", "off_again")}

	def check(name, good, what, detail=""):
		checks.append((bool(good), "editor %s: %s%s" % (name, what, "" if good else " " + str(detail))))

	base = seen["base"]
	for name in ("base", "base_done", "base_cordon"):
		text = [l for l in seen[name].lines if l[0] in (11, 12, 13)]
		missing = [l for l in text if not recorded(l, texts)]
		check(name, seen[name].group(11) and seen[name].group(12) and seen[name].group(13) and not missing,
			"with the recorded values every overlay line (%d) is a recorded command" % len(text), (missing[:3], seen[name].summary))
	check("timer_off", not seen["timer_off"].group(11) and seen["timer_off"].group(12), "srm_timer 0", seen["timer_off"].summary)
	check("timer_x", shifted(base, seen["timer_x"], 11, 300, 0), "srm_timer_x 300", seen["timer_x"].group(11)[:2])
	check("timer_size", scaled(base, seen["timer_size"], 11, 2.0), "srm_timer_size 2", seen["timer_size"].group(11)[:2])
	coarse = [x for x in seen["precision"].texts(11) if re.match(r"^\d+:\d\d\.\d+$", x)]
	check("precision", coarse and all(len(x.split(".")[1]) == 1 for x in coarse), "srm_timer_precision 1", coarse)
	check("speed_off", not seen["speed_off"].group(12) and seen["speed_off"].group(11), "srm_speedometer 0", seen["speed_off"].summary)
	check("speed_x", shifted(base, seen["speed_x"], 12, 550, 0), "srm_speedometer_x 600", seen["speed_x"].group(12)[:2])
	check("lines_all", [x.split()[0] for x in seen["lines_all"].texts(12)] == list(LABELS), "all ten speed lines", seen["lines_all"].texts(12))
	check("pos_off", not seen["pos_off"].group(13) and seen["pos_off"].group(11), "srm_show_position 0", seen["pos_off"].summary)
	check("pos_x", shifted(base, seen["pos_x"], 13, 300, 0), "srm_show_position_x 800", seen["pos_x"].group(13)[:2])
	check("cross_off", not seen["cross_off"].group(3) and base.group(3), "hud_crosshair 0", seen["cross_off"].group(3))
	check("cross_nodist", len(seen["cross_nodist"].group(3)) == len(base.group(3)) - 1, "hud_crosshair_dist 0", seen["cross_nodist"].group(3))
	check("vis_half", base.far > 0 and abs(seen["vis_half"].far / base.far - 0.5) <= 0.01, "rs_vis_distance 0.5: far plane %.1f of %.1f" %
		(seen["vis_half"].far, base.far))
	control = changed(shots.get("ed_base"), shots.get("ed_control"), (0.0, 0.0, 0.6, 0.7))
	n = changed(shots.get("ed_base"), shots.get("ed_stats"), (0.0, 0.0, 0.6, 0.7))
	check("stats", control >= 0 and n > 1000 and n > 5 * control, "rs_stats on shows in the editor", "%d pixels differ, %d without" % (n, control))
	n = changed(shots.get("ed_base"), shots.get("ed_timer_off"))
	check("timer_off", n > 150, "the picture shows it", "%d pixels differ" % n)
	check("off_base", seen["off_base"].summary and not seen["off_base"].lines, "recorded with everything off: nothing",
		seen["off_base"].lines[:3])
	on = seen["off_on"]
	check("off_on", on.group(11) and on.group(12) and on.group(13) and on.group(3) and on.summary.get("crosshair") == "live",
		"switched on", on.summary)


def run_film(h, c, checks, r, out, t):
	render = h.scenario_helper("srm_demo_render")
	first = t["run"]
	moved = {"srm_timer_x": "600", "srm_speedometer_x": "900", "srm_show_position_x": "700"}
	jobs = (("off", OFF), ("moved", dict(moved, rs_stats="off")), ("stats", dict(moved, rs_stats="on")))
	lines = []
	for name, values in jobs:
		lines += sets(dict(BASE, **values)) + render.job(name)
	lines += sets(BASE)
	# The encoder beside the game; one that the game copy holds already is used and stays.
	helper = h.scenario_helper("srm_test_enc").Helper(h)
	helper.install()
	demos = c.demos_dir(h)
	try:
		result = render.play(h, c, "live_cvars", r, "lc_on", [(name, first, first + 100, "t_seq_small") for name, _ in jobs], lines)
		checks.append(c.ran(h, result, "film"))
		paths = render.take_films(h, out, "film", render.films(result))
		frames = {}
		for name, _ in jobs:
			tga = paths.get(name, [""])[0] + "_000003.tga"
			frames[name] = h.load_image(tga)
			if frames[name]:
				h.write_png(frames[name], os.path.join(out, "film_%s.png" % name))
		for name in os.listdir(out):
			if name.startswith("film_") and name.endswith((".tga", ".wav")):
				os.remove(os.path.join(out, name))
	finally:
		helper.remove()
		shutil.rmtree(os.path.join(demos, "renders"), ignore_errors=True)
		for file in (os.path.join(demos, "projects", "p31.srproj"), os.path.join(demos, "render_presets.ltx")):
			if os.path.isfile(file):
				os.remove(file)
	panel = changed(frames["off"], frames["moved"], (0.45, 0.0, 0.8, 0.6))
	speed = changed(frames["off"], frames["moved"], (0.7, 0.4, 1.0, 0.7))
	left = changed(frames["off"], frames["moved"], (0.0, 0.0, 0.3, 0.35))
	checks.append((panel > 1000 and speed > 100 and 0 <= left < 100, "film: the panel and the speedometer stand at the typed places, not "
		"at the recorded ones: %d, %d and %d pixels differ from the film without overlays" % (panel, speed, left)))
	n = changed(frames["moved"], frames["stats"])
	checks.append((0 <= n < 300, "film: rs_stats on adds nothing to a film: %d pixels differ" % n))


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	r = os.environ.get("TAS_RENDERERS", "r2").split(",")[0].replace("renderer_", "")
	cases = os.environ.get("SRM_CASES", "player,editor,film").split(",")
	out = os.path.join(h.OUT_DIR, NAME)
	shutil.rmtree(out, ignore_errors=True)
	os.makedirs(out)
	c.set_aside(h, "left_before_" + NAME)
	h.install_saves({c.SAVE: c.SAVE_FROM})
	h.install_user_save(BAR_FROM, BAR)
	for level in ("l05_bar", "l01_escape"):
		h.hide_level_scripts(level)
	checks = []
	game(h, c, checks, r, "record", record_lines(c))
	demos, paths = c.demos_dir(h), {}
	for name in ("lc_on", "lc_off", "lc_r8"):
		path = os.path.join(demos, name + ".srdm")
		if not os.path.isfile(path):
			checks.append((False, "record: %s was not written" % name))
			return checks
		shutil.copyfile(path, os.path.join(out, name + ".srdm"))
		paths[name] = path
		take = c.read_take(path)
		checks.append((not take.damaged and bool(take.end) and take.end["dropped"] == 0, "record: %s is whole (%s)" % (name, take.damaged)))
		take_test(h, c, checks, name, os.path.join(out, name + ".srdm"))
	events, texts = recorded_texts(c, paths["lc_on"])
	t = times(events, paths["lc_on"], c)
	t_off = times(recorded_texts(c, paths["lc_off"])[0], paths["lc_off"], c)["run"]
	t_r8 = times(recorded_texts(c, paths["lc_r8"])[0], paths["lc_r8"], c)["run"]
	h.note("states of lc_on at %s ms, of lc_off at %d ms; %d recorded texts, %d timer events" % (t, t_off, len(texts), len(events)))
	checks.append((t["idle"] > 0 and t["idle"] < t["run"] < t["done"] < t["cordon"] and {11, 12, 13} <= {x[0] for x in texts},
		"record: lc_on has a run of the timer, a second level and texts of the three overlays"))
	if "player" in cases:
		run_player(h, c, checks, r, out, t, t_off, t_r8, texts)
	if "editor" in cases:
		run_editor(h, c, checks, r, out, t, t_off, texts)
	if "film" in cases:
		run_film(h, c, checks, r, out, t)
	c.set_aside(h, NAME)
	return checks
