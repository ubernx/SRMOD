"""Ground truth for the level changer shapes the editor draws on l07_military (fix-tas-levelchanger-draw).

The changer exit_to_bar_01 of l07_military has three box shapes, two of them turned in the changer's own
space; the editor draws each of them as the game tests it. From the user's save milstart (the start of
milmain.ltx, -334.58,-25.51,45.01) two projects walk into a real shape:
- tas_test_lcd_milb1: yaw -29.9, forward (towards shape 1, about 17 m away along its thin axis).
- tas_test_lcd_milb0: yaw -100, forward (towards shape 0, the slab at x -372.6, about 36 m away).
Per project: open, "tas_editor_dev changer_shapes", the samples of ticks 0..1499 (the prediction), stats,
a screenshot, the dump again (the layer's contact shape), the live run (tas_editor_verify), stats, a
screenshot, the dump again, the samples again (the live path), close.

Checks per approach:
- the dumps' drawn shapes match the game's (lc_draw_probe.step_checks);
- the first predicted changer notice and the live trigger lie on or next to a DRAWN shape of exit_to_bar_01
  (distance from the actor's physics box centre, about 0.9 m above its position, to the nearest drawn shape
  at most REACH; the nearest drawn shape of all changers is one of exit_to_bar_01);
- the live run ends at exit_to_bar_01;
- the "reached" label stands on exit_to_bar_01 above the contacted shape: the layer's contact is
  exit_to_bar_01 and its shape is the drawn shape nearest the contact sample (the layer's own rule), in
  the predicted and in the live state.
Screenshots: intermediate/tas_tests/screenshots/lcdm_<b1|b0>_<predicted|live>.png (a view from above the
start towards the changer) and lcdm_<b1|b0>_<predicted|live>_top.png (straight above the contact).
"""
import math
import os
import re
import struct

NAME = "lc_draw_mil"
ORDER = 991
SAMPLES = 1500
REACH = 2.5
CHANGER = "exit_to_bar_01"
START = (-334.5785, -25.51036, 45.010235)
APPROACHES = (
	("b1", "tas_test_lcd_milb1", "yaw(-29.9);pitch(0);+forward;\nwaitPH(1500);\n-forward\nwaitPH(10)\n"),
	("b0", "tas_test_lcd_milb0", "yaw(-100);pitch(0);+forward;\nwaitPH(1500);\n-forward\nwaitPH(10)\n"),
)
SAVE = "tas_test_lcd_milsave"
EYE = (-300.0, 30.0, 95.0)
TARGET = (-350.0, -20.0, 20.0)
# straight above the contacts (from the round 1 evidence: shape 1 near -343,-25,60 / shape 0 near -370,-25,40)
TOP = {"b1": (-345.0, 25.0, 55.0), "b0": (-368.0, 25.0, 42.0)}


def script_text(key):
	return ("; lc_draw_mil (tools/tas_scenarios/lc_draw_mil.py): %s\n"
		"[script_stats]\nscript_type = level\nlevel_name = l07_military\n"
		"start_zone = zone(%.4f, %.4f, %.4f | 0.2, 0.2, 0.2, 0, 0)\nsave_name = %s\n\n"
		"[script_event]\n" % ((key,) + START + (SAVE,)))


def shot(name, step):
	d = [t - e for t, e in zip(TARGET, EYE)]
	yaw, pitch = math.atan2(d[0], d[2]), -math.atan2(d[1], math.hypot(d[0], d[2]))
	pose = "%.3f,%.3f,%.3f,%.2f,%.2f" % (EYE[0], EYE[1], EYE[2], math.degrees(yaw), math.degrees(pitch))
	top = "%.3f,%.3f,%.3f,0.00,89.90" % TOP[step]
	return ["tas_editor_ui camera free %s" % pose, "@wait_frames 10", "tas_editor_ui screenshot %s" % name, "@wait_frames 3",
		"tas_editor_ui camera free %s" % top, "@wait_frames 10", "tas_editor_ui screenshot %s_top" % name, "@wait_frames 3"]


def test_text():
	lines = ["@log lcdm begin", "@timeout 900", "@wait_menu"]
	for step, key, _ in APPROACHES:
		lines += ["tas_editor_open %s" % key, "@wait editor edit", "@wait_frames 30", "@log lcdm step %s" % step,
			"tas_editor_dev changer_shapes", "tas_editor_dump"]
		lines += ["tas_editor_sample %d" % t for t in range(SAMPLES)]
		lines += ["tas_editor_stats summary"] + shot("lcdm_%s_predicted" % step, step)
		lines += ["@log lcdm step %s_predicted" % step, "tas_editor_dev changer_shapes"]
		lines += ["tas_editor_verify", "@wait editor edit", "@wait_frames 30", "tas_editor_stats summary"] + shot("lcdm_%s_live" % step, step)
		lines += ["@log lcdm step %s_live" % step, "tas_editor_dev changer_shapes", "tas_editor_dump"]
		lines += ["tas_editor_sample %d" % t for t in range(SAMPLES)]
		lines += ["tas_editor_ui camera follow", "tas_editor_close", "@wait_menu"]
	lines += ["@log lcdm end", "@flush", "quit", ""]
	return "\n".join(lines)


SAMPLE = re.compile(r"^\[tas_editor\] sample (\d+) pos=([0-9A-F]{8}) ([0-9A-F]{8}) ([0-9A-F]{8}) .* notices=([0-9a-f]+)$")
ENDED = re.compile(r"^\[tas_editor\] live ended: level changer '([^']+)' at tick (\d+)")
CONTACT = re.compile(r"^\[tas_editor\] changer contact: .*")
STATS = re.compile(r"^\[tas_editor\] stats changer .*")


def f32(h):
	return struct.unpack(">f", bytes.fromhex(h))[0]


def distance(p, sh):
	"""Distance from p to a shape ({type, c, axes} / {type, c, R}), 0 inside."""
	d = [p[k] - sh["c"][k] for k in range(3)]
	if sh["type"] == "sphere":
		return max(0.0, math.sqrt(sum(x * x for x in d)) - sh["R"])
	s = 0.0
	for a in sh["axes"]:
		L = math.sqrt(sum(x * x for x in a))
		o = abs(sum(d[k] * a[k] for k in range(3))) / L - L
		s += max(o, 0.0) ** 2
	return math.sqrt(s)


def by_step(result):
	steps, step = {}, None
	for line in result.log_lines:
		line = line.strip()
		if line.startswith("[tas_test] lcdm step "):
			step = line.split("lcdm step ", 1)[1].strip()
			steps[step] = []
			continue
		if step:
			steps[step].append(line)
	return steps


def samples_of(lines):
	out = {}
	for line in lines:
		m = SAMPLE.match(line)
		if m:
			out[int(m.group(1))] = ([f32(m.group(k)) for k in (2, 3, 4)], int(m.group(5), 16))
	return out


def drawn_shapes(d):
	"""[(changer name, shape index, shape)] of the layer, named by the cached list's order."""
	out = []
	for i, shapes in sorted(d["layer"].items()):
		name = d["order"][i] if i < len(d["order"]) else "#%d" % i
		for k, sh in sorted(shapes.items()):
			out.append((name, k, sh))
	return out


def nearest(p, shapes):
	return min(((distance(p, sh), name, k) for name, k, sh in shapes), default=None)


def run(h, options):
	probe = h.scenario_helper("lc_draw_probe")
	h.install_user_save("milstart", SAVE)
	for step, key, events in APPROACHES:
		h.install_appdata_script(key + ".ltx", script_text(key) + events)
	config = {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "1",
		"tas_replayer_saveloaded_default": "0",
		"tas_replayer_level_scripts_early": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}
	h.install_test("lc_draw_mil", test_text())
	h.write_config(config, "lc_draw_mil")
	result = h.run_game(900)
	problem = h.run_problem(result)
	checks = [(not problem, "ran%s" % ((": " + problem) if problem else ""))]
	for step, _, _ in APPROACHES:
		for when in ("predicted", "live"):
			for suffix in ("", "_top"):
				name = "lcdm_%s_%s%s" % (step, when, suffix)
				src = os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % name)
				image = h.load_image(src)
				checks.append((bool(image), "screenshot %s.png" % name))
				if image:
					h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % name))
				h.remove_file(src)
	steps = by_step(result)
	for step, _, _ in APPROACHES:
		base, pred, live = steps.get(step, []), steps.get(step + "_predicted", []), steps.get(step + "_live", [])
		if not (base and pred and live):
			checks.append((False, "%s: the dumps of the steps %s, %s_predicted, %s_live are there" % (step, step, step, step)))
			continue
		for label, lines in ((step, base), (step + "_predicted", pred), (step + "_live", live)):
			checks += probe.step_checks(label, "mil", probe.analyse(lines))
			for line in lines:
				if ENDED.match(line) or CONTACT.match(line) or STATS.match(line) or line.startswith("[tas_editor] verify="):
					h.note("%s: %s" % (label, line))
		d = probe.analyse(base)
		shapes = drawn_shapes(d)
		ps = samples_of(base)
		ls = samples_of(live)
		h.note("%s: %d predicted samples, %d live samples (live path size)" % (step, len(ps), len(ls)))
		hits = [t for t in sorted(ps) if ps[t][1] & 0x10]
		ended = [m for m in (ENDED.match(l) for l in pred + live) if m]
		checks.append((bool(ended) and ended[0].group(1) == CHANGER, "%s: the live run ends at %s (%s)" % (step, CHANGER, ended[0].group(0) if ended else "no live end")))
		contacts = []
		if hits:
			contacts.append(("predicted", hits[0], ps, pred))
		else:
			checks.append((False, "%s: the prediction notices a level changer" % step))
		if ended:
			t = int(ended[0].group(2))
			contacts.append(("live", t, ls if t in ls else ps, live))
			if t not in ls:
				h.note("%s: live tick %d is not in the live samples, the predicted sample stands in" % (step, t))
		for what, t, source, lines in contacts:
			if t not in source:
				checks.append((False, "%s: %s contact tick %d has a sample" % (step, what, t)))
				continue
			p = source[t][0]
			pc = [p[0], p[1] + 0.9, p[2]]
			near = nearest(pc, shapes)
			own = nearest(pc, [s for s in shapes if s[0] == CHANGER])
			per = ", ".join("%s#%d %.2f" % (name, k, distance(pc, sh)) for name, k, sh in shapes if name == CHANGER)
			checks.append((own is not None and own[0] <= REACH and near is not None and near[1] == CHANGER,
				"%s: the %s contact (tick %d, actor %.2f,%.2f,%.2f) lies on a drawn shape of %s: nearest %s#%s at %.2f m (%s)"
				% (step, what, t, p[0], p[1], p[2], CHANGER, own[1] if own else "-", own[2] if own else "-", own[0] if own else -1, per)))
			# the layer's rule (ChangerContactOfFrame): the shape nearest the contact sample's position
			raw = nearest(p, shapes)
			dl = probe.analyse(lines)
			at = [(i, hd["contact"]) for i, hd in dl["layer_heads"].items() if hd["contact"] >= 0]
			names = [(dl["order"][i] if i < len(dl["order"]) else "#%d" % i, k) for i, k in at]
			checks.append((len(names) == 1 and raw is not None and names[0] == (raw[1], raw[2]) and names[0][0] == CHANGER,
				"%s: the %s 'reached' label stands on %s above shape %s (layer contact %s)"
				% (step, what, raw[1] if raw else "-", raw[2] if raw else "-", names)))
	return checks
