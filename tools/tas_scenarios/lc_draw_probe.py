"""Regression of the level changer shapes the editor draws (fix-tas-levelchanger-draw): every shape the game
tests (CCF_Shape::ContactSphere: a box is the unit cube of +-0.5 under XFORM * T, a sphere its centre under
XFORM with its radius) must be drawn as it is, one drawn shape per game shape.

"tas_editor_dev changer_shapes" prints per changer object the game's world shapes ("lcdump game name=..
idx=.. type=box c=.. hx=.. hy=.. hz=.." / "type=sphere c=.. R=.."), the editor's cached list in its order
("lcdump cacheidx name=.. idx=<i> to=.. shapes=.." and its shapes), per changer its cached and fresh entry
("lcdump cache|fresh name=.."), and the world layer's copy by index in the cached list's order ("lcdump
layer idx=<i> to=.. shapes=.. largest=.. contact=.." and "lcdump layer changer=<i> idx=<k> type=..").

Pass 1, one game start, flows across sessions, levels and reloads, each followed by the dump:
  menu (no level), Bar, close, Bar again (same level restart), close stay, Cordon (from the loaded Bar),
  close, l12, close, l07, close, Bar, a live run (tas_editor_verify), close, then a start-state job that
  changes level in the process (arrival 0 of l05_bar from tasdev_bar_south) dumped at its acceptance
  and in the session of its project.
Pass 2, one game start: per level a session, the panels hidden, the dump again, and per changer of pass 1
a free camera straight above the changer, a screenshot (intermediate/tas_tests/screenshots/lcd_*.png);
for the multi-shape and the sphere changers also an oblique view (lcd_*_oblique.png).

Checks, per dump taken in an editor session (pass 1: bar1, bar2_restart, esc_from_bar, stancia, mil,
bar3, bar3_after_live, job_session; pass 2: one per level):
- the layer copy is built and holds one entry per game changer;
- per game shape a drawn (layer) shape of the same changer (by the cached list's index), index and type,
  centre and half axes (box) or radius (sphere) equal within TOL; the drawn shape count of each changer
  and of the level equals the game's; the cached and the fresh entries match the game the same way;
- every drawn changer has a label "to <level>" with a level name;
- l07_military exit_to_bar_01 is 3 boxes, l12_stancia exit_to_sarcofag_01 one sphere.

Saves (copied, user's folder only read): tasdev_bar_south (l05_bar), elevarea (l01_escape),
cnpptower (l12_stancia), milstart (l07_military).
"""
import json
import math
import os
import re

NAME = "lc_draw_probe"
ORDER = 990
TOL = 0.002

LEVELS = (
	# (key, user save, level name)
	("bar", "tasdev_bar_south", "l05_bar"),
	("esc", "elevarea", "l01_escape"),
	("stancia", "cnpptower", "l12_stancia"),
	("mil", "milstart", "l07_military"),
)
JOB = "lcd_arr"
# pass 1 dumps taken in an editor session, and the level each one is on
SESSION_STEPS = {"bar1": "bar", "bar2_restart": "bar", "esc_from_bar": "esc", "stancia": "stancia", "mil": "mil",
	"bar3": "bar", "bar3_after_live": "bar", "job_session": "bar"}
# changers whose shapes are known (vanilla data): level key -> name -> list of types
KNOWN = {"mil": {"exit_to_bar_01": ["box", "box", "box"]}, "stancia": {"exit_to_sarcofag_01": ["sphere"]}}
OBLIQUE = {("mil", "exit_to_bar_01"), ("stancia", "exit_to_sarcofag_01")}


def key_of(level):
	return "tas_test_lcd_%s" % level


def script_text(key, save):
	return ("; lc_draw_probe (tools/tas_scenarios/lc_draw_probe.py)\n"
		"[script_stats]\nscript_type = default\nsave_name = %s\n\n"
		"[script_event]\nwaitPH(60)\n" % save)


def dump(label):
	return ["@wait_frames 60", "@log lcd step %s" % label, "tas_editor_dev changer_shapes", "tas_editor_dump", "@flush"]


def open_lines(level, label):
	return ["tas_editor_open %s" % key_of(level), "@wait editor edit"] + dump(label)


def close_lines(label, word=""):
	lines = ["tas_editor_close%s" % ((" " + word) if word else "")]
	if word == "stay":
		lines += ["@wait_frames 120"]
	else:
		lines += ["@wait_menu"]
	return lines + dump(label)


def pass1_text():
	lines = ["@log lcd begin", "@timeout 900", "@wait_menu"] + dump("menu")
	lines += open_lines("bar", "bar1") + close_lines("bar1_closed")
	lines += open_lines("bar", "bar2_restart") + close_lines("bar2_closed_stay", "stay")
	lines += open_lines("esc", "esc_from_bar") + close_lines("esc_closed")
	lines += open_lines("stancia", "stancia") + close_lines("stancia_closed")
	lines += open_lines("mil", "mil") + close_lines("mil_closed")
	lines += open_lines("bar", "bar3")
	lines += ["tas_editor_verify", "@wait editor edit"] + dump("bar3_after_live")
	lines += close_lines("bar3_closed")
	lines += ["tas_editor_new %s level l05_bar arrival 0 tasdev_bar_south" % JOB, "@wait editor job_accept"] + dump("job_accept")
	lines += ["tas_editor_job accept", "@wait editor job_done", "tas_editor_job"] + dump("job_done")
	lines += ["tas_editor_open %s" % JOB, "@wait editor edit"] + dump("job_session") + close_lines("job_closed")
	lines += ["@log lcd end", "@flush", "quit", ""]
	return "\n".join(lines)


def shot_name(level, changer, suffix=""):
	return "lcd_%s_%s%s" % (level, re.sub(r"[^A-Za-z0-9_]", "_", changer), suffix)


def look_pose(eye, target):
	d = [t - e for t, e in zip(target, eye)]
	yaw, pitch = math.atan2(d[0], d[2]), -math.atan2(d[1], math.hypot(d[0], d[2]))
	return "%.3f,%.3f,%.3f,%.2f,%.2f" % (eye[0], eye[1], eye[2], math.degrees(yaw), math.degrees(pitch))


def shots_of(level, name, c, extent):
	"""(screenshot name, camera pose) per view of a changer: straight above it, and an oblique one for OBLIQUE."""
	out = []
	height = c[1] + max(25.0, extent * 1.6)
	out.append((shot_name(level, name), "%.3f,%.3f,%.3f,0.00,89.90" % (c[0], height, c[2])))
	if (level, name) in OBLIQUE:
		r = max(12.0, extent * 0.75)
		eye = (c[0] + r * 0.6, c[1] + r * 0.55, c[2] - r * 0.6)
		out.append((shot_name(level, name, "_oblique"), look_pose(eye, c)))
		# a sphere seen from close is not filled (its outline over kWorldVolumeFillMaxScreen of the view):
		# two views from further away, where its fill is drawn
		if level == "stancia":
			for tag, sx in (("_far_a", 1.0), ("_far_b", -1.0)):
				eye = (c[0] + sx * 10.0, c[1] + 6.0, c[2] - sx * 10.0)
				out.append((shot_name(level, name, tag), look_pose(eye, c)))
	return out


def pass2_text(boxes_by_level):
	lines = ["@log lcd2 begin", "@timeout 900", "@wait_menu"]
	for level, _, _ in LEVELS:
		boxes = boxes_by_level.get(level) or []
		if not boxes:
			continue
		lines += ["tas_editor_open %s" % key_of(level), "@wait editor edit", "@wait_frames 60", "tas_editor_ui panels 0", "@wait_frames 5"]
		lines += ["@log lcd2 level p2_%s" % level, "tas_editor_dev changer_shapes"]
		for name, c, extent in boxes:
			for shot, pose in shots_of(level, name, c, extent):
				lines += ["tas_editor_ui camera free %s" % pose, "@wait_frames 10", "tas_editor_ui screenshot %s" % shot, "@wait_frames 3"]
		lines += ["@log lcd2 level p2_%s_end" % level]
		lines += ["tas_editor_ui camera follow", "tas_editor_ui panels 1", "tas_editor_close", "@wait_menu"]
	lines += ["@log lcd2 end", "@flush", "quit", ""]
	return "\n".join(lines)


N = r"(-?[0-9.]+(?:e[-+]?[0-9]+)?)"
V = r"%s,%s,%s" % (N, N, N)
P = r"^\[tas_editor\] lcdump "
STEP = re.compile(r"^\[tas_test\] lcd2? (?:step|level) (\S+)")
# a shape line of the game, of the editor's lists (cacheidx|cache|fresh, by name) or of the layer (by index)
SHAPE_BOX = re.compile(P + r"(game|cacheidx|cache|fresh) name=(\S+) idx=(\d+) type=box c=%s hx=%s hy=%s hz=%s$" % (V, V, V, V))
SHAPE_SPHERE = re.compile(P + r"(game|cacheidx|cache|fresh) name=(\S+) idx=(\d+) type=sphere c=%s R=%s$" % (V, N))
LAYER_BOX = re.compile(P + r"layer changer=(\d+) idx=(\d+) type=box c=%s hx=%s hy=%s hz=%s$" % (V, V, V, V))
LAYER_SPHERE = re.compile(P + r"layer changer=(\d+) idx=(\d+) type=sphere c=%s R=%s$" % (V, N))
# a changer header of an editor list: index in the list (-1: none), label, shape count
LIST_HEAD = re.compile(P + r"(cacheidx|cache|fresh) name=(\S+) idx=(-?\d+) to=(.*) shapes=(\d+)$")
LAYER_HEAD = re.compile(P + r"layer idx=(\d+) to=(.*) shapes=(\d+) largest=(-?\d+) contact=(-?\d+)$")
LAYER_BUILT = re.compile(P + r"layer built=(\d+) count=(\d+) revision=(\d+) size=(\d+)$")
CACHE_KEY = re.compile(P + r"cache key=\S+ level=\S+ current=(\d+) allocated=(\d+) size=(\d+)$")


def vecs(m, at, n):
	return [[float(m.group(at + 3 * j + k)) for k in range(3)] for j in range(n)]


def by_step(result):
	steps, step = {}, None
	for line in result.log_lines:
		line = line.strip()
		m = STEP.match(line)
		if m:
			step = m.group(1)
			steps[step] = []
			continue
		if step:
			steps[step].append(line)
	return steps


def shape_of(kind, m, at):
	"""{type, c, axes} or {type, c, R} from a match whose centre starts at group <at>."""
	if kind == "box":
		v = vecs(m, at, 4)
		return {"type": "box", "c": v[0], "axes": v[1:]}
	return {"type": "sphere", "c": vecs(m, at, 1)[0], "R": float(m.group(at + 3))}


def analyse(lines):
	"""One dump: game shapes and the editor lists by changer name, the layer by index, the cached list's order."""
	d = {"game": {}, "cacheidx": {}, "cache": {}, "fresh": {}, "heads": {"cacheidx": {}, "cache": {}, "fresh": {}},
		"order": [], "layer": {}, "layer_heads": {}, "built": None, "cache_key": None}
	for line in lines:
		m = SHAPE_BOX.match(line) or SHAPE_SPHERE.match(line)
		if m:
			kind = "box" if " type=box " in line else "sphere"
			d[m.group(1)].setdefault(m.group(2), {})[int(m.group(3))] = shape_of(kind, m, 4)
			continue
		m = LAYER_BOX.match(line) or LAYER_SPHERE.match(line)
		if m:
			kind = "box" if " type=box " in line else "sphere"
			d["layer"].setdefault(int(m.group(1)), {})[int(m.group(2))] = shape_of(kind, m, 3)
			continue
		m = LIST_HEAD.match(line)
		if m:
			d["heads"][m.group(1)][m.group(2)] = {"idx": int(m.group(3)), "to": m.group(4), "shapes": int(m.group(5))}
			if m.group(1) == "cacheidx":
				d["order"].append(m.group(2))
			continue
		m = LAYER_HEAD.match(line)
		if m:
			d["layer_heads"][int(m.group(1))] = {"to": m.group(2), "shapes": int(m.group(3)), "largest": int(m.group(4)), "contact": int(m.group(5))}
			continue
		m = LAYER_BUILT.match(line)
		if m:
			d["built"] = {"built": int(m.group(1)), "count": int(m.group(2)), "size": int(m.group(4))}
			continue
		m = CACHE_KEY.match(line)
		if m:
			d["cache_key"] = {"current": int(m.group(1)), "allocated": int(m.group(2)), "size": int(m.group(3))}
	return d


def shape_delta(a, b):
	"""None when the kinds differ, else max |component delta| over centre and half axes (or radius)."""
	if a["type"] != b["type"]:
		return None
	dc = max(abs(x - y) for x, y in zip(a["c"], b["c"]))
	if a["type"] == "sphere":
		return max(dc, abs(a["R"] - b["R"]))
	return max([dc] + [abs(x - y) for p, q in zip(a["axes"], b["axes"]) for x, y in zip(p, q)])


def compare(game, drawn):
	"""(ok, text) of one changer: the drawn shapes against the game's, by index."""
	if drawn is None:
		return False, "missing"
	if len(drawn) != len(game):
		return False, "%d drawn shapes for %d game shapes" % (len(drawn), len(game))
	worst, bad = 0.0, []
	for k, g in sorted(game.items()):
		v = drawn.get(k)
		dd = shape_delta(g, v) if v else None
		if dd is None:
			bad.append("shape %d %s drawn as %s" % (k, g["type"], v["type"] if v else "nothing"))
			continue
		worst = max(worst, dd)
		if dd > TOL:
			bad.append("shape %d %s off by %.4f" % (k, g["type"], dd))
	if bad:
		return False, "; ".join(bad)
	return True, "%d shapes, max delta %.4f" % (len(game), worst)


def step_checks(step, level, d):
	"""The checks of one dump taken in an editor session."""
	checks = []
	game = d["game"]
	game_shapes = sum(len(s) for s in game.values())
	checks.append((bool(game), "%s: the dump lists the game's changers (%d changers, %d shapes)" % (step, len(game), game_shapes)))
	built = d["built"] or {}
	checks.append((built.get("built") == 1 and built.get("size") == len(game) and len(d["layer_heads"]) == len(game),
		"%s: the layer copy is built with one entry per game changer (built %s, size %s, entries %d, game %d)"
		% (step, built.get("built"), built.get("size"), len(d["layer_heads"]), len(game))))
	drawn_total = 0
	for name in sorted(game):
		g = game[name]
		types = "/".join(g[k]["type"] for k in sorted(g))
		i = d["order"].index(name) if name in d["order"] else -1
		drawn = d["layer"].get(i, {}) if i >= 0 and i in d["layer_heads"] else None
		head = d["layer_heads"].get(i) if i >= 0 else None
		if drawn is not None:
			drawn_total += len(drawn)
		ok, text = compare(g, drawn)
		if head is not None and head["shapes"] != len(drawn or {}):
			ok, text = False, text + "; layer header says %d shapes" % head["shapes"]
		checks.append((ok, "%s: %s (%s) is drawn as the game tests it (layer #%d): %s" % (step, name, types, i, text)))
		for kind in ("cache", "fresh"):
			ok, text = compare(g, d[kind].get(name))
			checks.append((ok, "%s: %s %s entry matches the game: %s" % (step, name, kind, text)))
		to = head["to"] if head else ""
		cached_to = d["heads"]["cacheidx"].get(name, {}).get("to", "")
		checks.append((to.startswith("to ") and len(to) > 3 and to == "to " + cached_to,
			"%s: %s has the label '%s' (destination '%s')" % (step, name, to, cached_to)))
		want = KNOWN.get(level, {}).get(name)
		if want is not None:
			have = [drawn[k]["type"] for k in sorted(drawn)] if drawn else []
			checks.append((have == want, "%s: %s is drawn as %d %s (want %s)" % (step, name, len(have), "/".join(have) or "nothing", "/".join(want))))
	for name in KNOWN.get(level, {}):
		if name not in game:
			checks.append((False, "%s: the known changer %s is not in the dump" % (step, name)))
	checks.append((drawn_total == game_shapes and sum(len(s) for s in d["layer"].values()) == game_shapes,
		"%s: drawn shapes %d (layer total %d) = game shapes %d" % (step, drawn_total, sum(len(s) for s in d["layer"].values()), game_shapes)))
	return checks


def run(h, options):
	for level, save, _ in LEVELS:
		h.install_user_save(save, key_of(level))
		h.install_appdata_script(key_of(level) + ".ltx", script_text(key_of(level), key_of(level)))
	c = h.scenario_helper("job_common")
	c.ensure_user_save(h, c.autosave_name())
	c.project_files(h, JOB)
	config = dict(c.OVERRIDES)
	h.install_test("lc_draw_probe", pass1_text())
	h.write_config(config, "lc_draw_probe")
	result = h.run_game(900)
	problem = h.run_problem(result)
	for line in result.log_lines:
		line = line.strip()
		if line.startswith("[tas_test] lcd") or line.startswith(("[tas_editor] error", "[tas_editor] job status")):
			h.note(line)
	steps = by_step(result)
	checks = [(not problem, "pass 1 ran%s (steps %s)" % ((": " + problem) if problem else "", " ".join(steps)))]
	summary = {}
	for step, level in sorted(SESSION_STEPS.items()):
		if step not in steps:
			checks.append((False, "pass 1: the step %s has no dump" % step))
			continue
		d = analyse(steps[step])
		summary[step] = {"game": d["game"], "layer": {str(k): v for k, v in d["layer"].items()}, "order": d["order"], "layer_heads": d["layer_heads"]}
		checks += step_checks(step, level, d)
	boxes_by_level = {}
	for step, level in (("bar1", "bar"), ("esc_from_bar", "esc"), ("stancia", "stancia"), ("mil", "mil")):
		game = analyse(steps.get(step, []))["game"]
		boxes = []
		for name, g in sorted(game.items()):
			cs = [x["c"] for x in g.values()]
			centre = [sum(p[k] for p in cs) / len(cs) for k in range(3)]
			extent = 0.0
			for x in g.values():
				if x["type"] == "sphere":
					extent = max(extent, 2 * x["R"] + 2 * max(abs(x["c"][k] - centre[k]) for k in (0, 2)))
				else:
					extent = max(extent, max(sum(abs(a[k]) for a in x["axes"]) * 2 + 2 * abs(x["c"][k] - centre[k]) for k in (0, 2)))
			boxes.append((name, centre, extent))
		boxes_by_level[level] = boxes
	h.write_text(os.path.join(h.OUT_DIR, "lc_draw_probe_summary.json"), json.dumps({"summary": summary, "boxes": boxes_by_level}, indent=1))
	if options is not None and getattr(options, "record", False):
		return checks
	h.install_test("lc_draw_probe2", pass2_text(boxes_by_level))
	h.write_config(config, "lc_draw_probe2")
	result2 = h.run_game(900)
	problem2 = h.run_problem(result2)
	checks.append((not problem2, "pass 2 ran%s" % ((": " + problem2) if problem2 else "")))
	steps2 = by_step(result2)
	for level, _, _ in LEVELS:
		step = "p2_%s" % level
		if not boxes_by_level.get(level):
			checks.append((False, "pass 2: no changers of %s from pass 1" % level))
			continue
		if step not in steps2:
			checks.append((False, "pass 2: the session of %s has no dump" % level))
			continue
		checks += step_checks(step, level, analyse(steps2[step]))
	for level, boxes in boxes_by_level.items():
		for name, c, extent in boxes:
			for shot, _ in shots_of(level, name, c, extent):
				src = os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot)
				image = h.load_image(src)
				checks.append((bool(image), "pass 2: screenshot %s.png" % shot))
				if image:
					h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % shot))
				h.remove_file(src)
	return checks
