"""The puppets of an open demo (design 2026-12-14-srm-demos, G.4, G.5, L.2; package P23c).

Game "look": the fixtures fx_bar and fx_cordon (folder TAS_SRM_FIXTURES) at several times, from the recorded camera and from a
free one among the characters: puppets are shown, the first person model is there, pictures to look at. Prints the time per frame that the puppets
take with the whole Bar. Then fx_shot at 12.7 s, where the mask of the rifle shows a grenade under a hidden launcher: the first
person model is the same whether or not the demo stood before the reload in between.
Game "take" (the user's save barplate, read only): a take is recorded in the Bar with a weapon in the hands while srm_demos_test_bones
keeps the bones of 10 drawn frames and their pictures; the same process then plays it.
	blend_30hz		every bone of the puppets within 1 cm of the live one in model space, for what was drawn within 30 m. At a world tick with
				what the file holds; between two ticks, and at one that took no record of a character, with the turns of the look that were drawn, which
				must lie on the way from one record to the next (1 degree; the game turns a look aside for one frame now and then: 3 in 100 pass), and
				as shown no further away than the step of the look between its two records and 1 cm: the game makes it in one frame, and no
				record tells in which. One character of a run may be off whose animations have no record of that time: a cycle that came and
				went between two records. The same for the first person model
	seek_purity		the hash of all bones at 5 times after two different histories is the same
	playback_shot	3 of the kept pictures (one on R1) against the same demo times: the mean difference of the pixels is below 4 of 255 (L.2), and the
				detail lies in the same place
Game "wrong": fx_bar with names of models exchanged, so that bones, motions and parts of the records do not fit: nothing ends the process.
Pictures: intermediate/tas_tests/srm_demo_playback/. The take and the log of a failed game "take" stay in its folder failed/<renderer>_<time>/.
Environment: TAS_RENDERERS (r1,r2), TAS_SRM_GAMES (look,take,wrong), TAS_SRM_FIXTURES.
"""
import glob
import os
import re
import shutil
import time

NAME = "srm_demo_playback"
# In the names of the pictures of a run: the screenshots folder of the game copy keeps those of others.
STAMP = "pb%x" % int(time.time())
ORDER = 430
FLAGS = ("-srm_test", "-tas_test")
FIXTURES = os.path.expanduser(r"~\SRMOD-DEVELOPMENT\srm_demo_takes\p19b-fix1\fixtures")
# Places of the free camera: in the bunker of the Bar, over the camp of the rookies.
VIEWS = {"fx_bar": ("219.1 -3.7 125.3 0 0 75", "219.1 -3.7 125.3 120 0 75", "222.3 -3.7 122.9 -120 0 75"),
	"fx_cordon": ("-206 -14 -152 0 -20 75", "-206 -14 -152 90 -20 75", "-206 -14 -152 200 -20 75")}
SHOWN = re.compile(r".*srm_demos_test: shown=(\d+) hud=(\d)(?: hud_model=\d)? pose_us=(\d+) light_us=(\d+) dropped=(\d+) fps=(\d+)")
FRAME = re.compile(r".*srm_demos_test_bones: frame (\d+) t=(\d+) global=(\d+) matched=(\d+) between=(\d+) missing=(\d+) ragdoll=(\d+) gap=(\d+) last=(\d+) look=(\d+) "
	r"bones=(\d+) over=(\d+) worst=([\d.]+) root_over=(\d+) root_worst=([\d.]+) drawn_worst=([\d.]+) roots=(\d+) held=(\d+) held_worst=([\d.]+) \((.*)\)")
HUD = re.compile(r".*srm_demos_test_bones: hud (\d+) live=(\d) shown=(\d) same_mask=(\d) worst=([\d.]+) place=([\d.]+) look_off=(\d+) detour=([\d.]+)")
HASH = re.compile(r".*srm_demos_test_bones: hash=(\w+) t=(\d+) puppets=(\d+) bones=(\d+)")


REST = re.compile(r".*srm_demos_test_bones: rest (\d+) between=(\d+) guessed=(\d+) guessed_worst=([\d.]+) look_far=(\d+) step_worst=([\d.]+) guessed_far=(\d+) edge=(\d)")


def play(h, c, test, lines, renderer, **more):
	config = c.base_config(renderer="renderer_" + renderer, srm_timer="off", srm_demos_indicator="0")
	return c.play(h, NAME + "_" + test, lines, config, flags=FLAGS, **more)


# Models of the same length of name with other bones and motions, or none: what the records say does not fit them.
WRONG = [(b"actors\\dolg\\stalker_do_mask_1", b"physics\\dead_body\\trupik_rope"), (b"actors\\dolg\\stalker_do_balon_5", b"weapons\\ammo\\ammo_556x45_ss190"),
	(b"actors\\hero\\stalker_novice", b"monsters\\dog\\dog_bulterier"), (b"weapons\\pb\\wpn_pb_hud", b"weapons\\ak74\\wpn_ak74"),
	(b"actors\\dolg\\stalker_do_komandir", b"physics\\door\\door_bar_rostok_01"), (b"weapons\\groza\\wpn_groza", b"physics\\box\\box_wood_01"),
	(b"explosions\\campfire_05", b"explosions\\campfire_99"), (b"weapons\\generic_weapon03", b"anomaly2\\gravity_entrancx"), (b"\x07default", b"\x07defaulx"),
	(b"wm\\wm_bullet_concrete_3", b"wm\\wm_bullet_concretx_3")]


def press(key, ms, hold=100):
	return ["tas_test_input now key %s down" % key, "@wait_ms %d" % hold, "tas_test_input now key %s up" % key, "@wait_ms %d" % ms]


def matches(c, lines, name, pattern):
	return [m for m in (pattern.match(x) for x in c.section(lines, name)) if m]


def state(name):
	return ["@log " + name, "srm_demos_test_seek", "@log -"]


def shot(label):
	return ["tas_editor_ui screenshot " + label, "@wait_frames 3"]


def opened(name):
	return ["srm_demos_test_open " + name, "@wait_ms 1500", "@wait_level", "@wait_frames 5"]


def picture(h, out, label):
	path = os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % label)
	image = h.load_image(path) if os.path.isfile(path) else None
	if image:
		h.write_png(image, os.path.join(out, label.replace(STAMP, "pb") + ".png"))
	return image


def difference(a, b):
	"""The mean absolute difference of the channels, of 255."""
	total = n = 0
	for x, y in zip(a["rows"], b["rows"]):
		total += sum(abs(p - q) for p, q in zip(x, y))
		n += len(x)
	return total / float(max(1, n))


def likeness(a, b, dx=0, dy=0):
	"""The median over blocks of 32 x 32 pixels of the correlation of their brightness: how well the detail lies in the same place, whatever the light. The second
	picture is taken dx, dy pixels further."""
	result = []
	for top in range(32, a["height"] - 63, 32):
		for left in range(32, a["width"] - 63, 32):
			x, y = ([img["rows"][top + oy + j][3 * (left + ox + i) + 1] for j in range(0, 32, 2) for i in range(0, 32, 2)]
				for img, ox, oy in ((a, 0, 0), (b, dx, dy)))
			mx, my = sum(x) / len(x), sum(y) / len(y)
			vx, vy = sum((p - mx) ** 2 for p in x), sum((q - my) ** 2 for q in y)
			if vx > 1000 and vy > 1000:		# flat blocks say nothing
				result.append(sum((p - mx) * (q - my) for p, q in zip(x, y)) / (vx * vy) ** 0.5)
	return sorted(result)[len(result) // 2] if len(result) > 50 else 0


def cross_arms(a):
	"""The longest upright run of white pixels within 60 pixels above and below the middle of the picture: the two upright arms of the crosshair."""
	result = []
	for step in (-1, 1):
		best = 0
		for x in range(a["width"] // 2 - 1, a["width"] // 2 + 3):
			run = 0
			for k in range(2, 60):
				run = run + 1 if sum(a["rows"][a["height"] // 2 + step * k][3 * x:3 * x + 3]) >= 700 else 0
				best = max(best, run)
		result.append(best)
	return result


def run_look(h, c, checks, r, out):
	folder = os.environ.get("TAS_SRM_FIXTURES", FIXTURES)
	lines, made = ["@timeout 300", "@wait_menu"], []
	times = {"fx_bar": (12000, 20000, 30000), "fx_cordon": (6000, 12000, 20000)}
	for take in sorted(times):
		name = "fx_p23c_" + take[3:]
		target = os.path.join(c.demos_dir(h), name + ".srdm")
		shutil.copyfile(os.path.join(folder, take + ".srdm"), target)
		made.append(target)
		lines += opened(name)
		for ms in times[take]:
			label = "%s_%s_%s_%d" % (STAMP, r, take[3:], ms)
			lines += ["srm_demos_test_view 3", "srm_demos_test_seek %d 0" % ms, "@wait_frames 20"] + state(label) + shot(label)
			lines += ["srm_demos_test_seek %d 1" % ms, "@wait_ms 1000"] + state(label + " plays") + ["srm_demos_test_seek %d 0" % ms, "@wait_frames 5",
				"srm_demos_test_view 1 " + VIEWS[take][times[take].index(ms)], "@wait_frames 5"] + shot(label + "_free")
		if take == "fx_bar":
			lines += ["srm_demos_test_view 3", "srm_demos_test_seek 15237 0", "@wait_frames 20"] + shot("%s_%s_cross" % (STAMP, r))
		lines += ["srm_demos_test_open", "@wait_frames 5", "@wait_menu", "@wait_frames 10"]
	target = os.path.join(c.demos_dir(h), "fx_p23c_shot.srdm")
	shutil.copyfile(os.path.join(folder, "fx_shot.srdm"), target)
	made.append(target)
	lines += opened("fx_p23c_shot") + ["srm_demos_test_view 3"]
	for k, ms in enumerate((12700, 7300, 12700)):
		lines += ["srm_demos_test_seek %d 0" % ms, "@wait_frames 20", "@log grenade %d" % k, "srm_demos_test_bones", "@log -"] + state("rifle %d" % k) + shot("%s_%s_rifle%d" % (STAMP, r, k))
	lines += ["srm_demos_test_open", "@wait_frames 5", "@wait_menu", "@wait_frames 10"]
	log = play(h, c, "look", lines + ["@log end", "@flush", "quit"], r)
	for target in made:
		os.remove(target)
	checks.append(c.ran(h, log, "look " + r))
	for take in sorted(times):
		for ms in times[take]:
			label = "%s_%s_%s_%d" % (STAMP, r, take[3:], ms)
			m, p = matches(c, log.log_lines, label, SHOWN), matches(c, log.log_lines, label + " plays", SHOWN)
			picture(h, out, label), picture(h, out, label + "_free")
			hands = take != "fx_bar" or ms == 30000 or bool(m) and m[0].group(2) == "1"		# a weapon is drawn at 12 and 20 s
			checks.append((bool(m and p) and hands and int(m[0].group(1)) > 5 and m[0].group(5) == "0", "look %s: %s at %d ms: %s; it plays: %s" % (r, take, ms,
				m[0].group(0).split("test: ")[1] if m else "no state", p[0].group(0).split("test: ")[1] if p else "no state")))
	cross = picture(h, out, "%s_%s_cross" % (STAMP, r))
	arms = cross_arms(cross) if cross else (0, 0)
	checks.append((min(arms) >= 8, "look %s: the crosshair of fx_bar at 15237 ms: upright arms of %d and %d white pixels (at least 8)" % (r, arms[0], arms[1])))
	a, b = (matches(c, log.log_lines, "grenade %d" % k, HASH) for k in (0, 2))
	hud = [bool(m) and m[0].group(2) == "1" for m in (matches(c, log.log_lines, "rifle %d" % k, SHOWN) for k in (0, 2))]
	for k in range(3):
		picture(h, out, "%s_%s_rifle%d" % (STAMP, r, k))
	checks.append((bool(a and b) and all(hud) and a[0].groups() == b[0].groups(), "look %s: the rifle of fx_shot at 12700 ms, at once and after 7300 ms: %s and %s" % (r,
		a[0].group(1) if a else "-", b[0].group(1) if b else "-")))


def run_take(h, c, checks, r, out):
	save, name = "tas_test_srmplayback", "fx_playback"
	try:
		h.install_saves({save: "barplate"})
	except Exception as error:
		checks.append((False, "take %s: no save: %s" % (r, error)))
		return
	target = os.path.join(c.demos_dir(h), name + ".srdm")
	if os.path.isfile(target):
		os.remove(target)
	label = "%s_%s_shot" % (STAMP, r)
	seeks = (2000, 3500, 5000, 6500, 8000)
	# The weapon comes back into the hands in the first second of the pictures; then the actor walks and turns.
	lines = ["@timeout 400", "@wait_menu", c.load_line(save), "@wait_level", "@wait_ms 1000", "srm_demos_record 1", "@wait_ms 1500"] + press("k2", 2500) + \
		press("k2", 1200) + ["tas_test_input now key k2 down", "@wait_ms 100", "tas_test_input now key k2 up", "srm_demos_test_bones live 10 9 tas_test_" + label,
		"@wait_ms 700", "tas_test_input now key kW down", "tas_test_input now move 60 10", "@wait_ms 400", "tas_test_input now move -90 0", "@wait_ms 1500",
		"tas_test_input now key kW up", "@wait_ms 2500", "srm_demos_record 0", "@wait_ms 1500", "srm_demos_savecurrent " + name, "@wait_ms 1500"] + \
		opened(name) + ["srm_demos_test_view 3", "srm_demos_test_bones compare tas_test_%s_demo" % label, "@wait_frames 1500", "@wait_ms 2000"]	# 10 pictures of 120 frames: counted in frames, a slow PC needs more than 25 s
	for k, order in enumerate((seeks, (seeks[3], seeks[0], seeks[4], seeks[2], seeks[1]))):
		for ms in order:
			if k:
				# Another way there: play from elsewhere, backwards, and only then the jump.
				lines += ["srm_demos_test_seek %d -1" % (ms + 900), "@wait_ms 300"]
			lines += ["srm_demos_test_seek %d 0" % ms, "@wait_frames 5", "@log pure %d %d" % (k, ms), "srm_demos_test_bones", "@log -"]
	log = play(h, c, "take", lines + ["srm_demos_test_open", "@wait_frames 5", "@wait_menu", "@log end", "@flush", "quit"], r, timeout_s=600)
	if os.path.isfile(target):
		os.makedirs(os.path.join(out, "takes"), exist_ok=True)
		shutil.move(target, os.path.join(out, "takes", "%s_%s.srdm" % (name, r)))
	first = len(checks)
	checks.append(c.ran(h, log, "take " + r))
	frames = [m for m in (FRAME.match(x) for x in log.log_lines) if m]
	hands = [m for m in (HUD.match(x) for x in log.log_lines) if m]
	for line in log.log_lines:
		if "srm_demos_test_bones:  " in line:
			h.note("%s %s" % (r, line.split("test_bones:")[1].strip()))
	roots = astray = 0
	rest = [m for m in (REST.match(x) for x in log.log_lines) if m]
	edges = set(int(m.group(1)) for m in rest if m.group(8) == "1")		# pictures in the gap between two ticks where a key group begins
	for m in frames:
		k, t, _, matched, between, missing, ragdoll, gap, _, look, bones, over = [int(x) for x in m.groups()[:12]]
		far, root_worst, drawn = int(m.group(14)), float(m.group(15)), float(m.group(16))
		roots, astray, held, held_worst = roots + int(m.group(17)), astray + far, int(m.group(18)), float(m.group(19))
		checks.append((matched > 0 and missing == 0 and over == 0 and root_worst < 50 and held_worst < root_worst + 15, "blend_30hz %s: picture %d at %d ms, %s: %d objects, %d without a puppet; "
			"%sleft out: %d fresh ragdolls, %d gaps; %d bones, %d too far, worst %s mm (%s); %d characters above 1 cm by a step of their look, worst %.1f mm "
			"as shown; places: %d too far, worst %.1f mm; %d things in hands and on backs, worst %.1f mm" % (r, k, t, "between two ticks" if between else "at a tick", matched, missing,
			"where a key group begins; " if k in edges else "", ragdoll, gap, bones, over,
			m.group(13), m.group(20), look, drawn, far, root_worst, held, held_worst)))
	between = sum(int(m.group(4)) for m in frames if m.group(5) == "1")
	aside = sum(int(m.group(7)) for m in hands)
	checks.append((len(hands) == len(frames) and between > 0 and aside <= 0.03 * between, "blend_30hz %s: between two ticks the drawn turns of the look lie on the way from one record "
		"to the next: %d of %d characters off by more than 1 degree, worst %s" % (r, aside, between, max([float(m.group(8)) for m in hands] or [0]))))
	apart, guessed, far = (sum(int(m.group(k)) for m in rest) for k in (2, 3, 5))
	worst, step = (max([float(m.group(k)) for m in rest] or [0]) for k in (4, 6))
	checks.append((len(rest) == len(frames) and far == 0, "blend_30hz %s: the look of %d characters is further away than the step of the game between its two records "
		"(as far as %.1f mm in this take) and 1 cm" % (r, far, step)))
	checks.append((len(rest) == len(frames) and guessed <= 1 and sum(int(m.group(7)) for m in rest) == 0, "blend_30hz %s: %d of %d characters between two records of their animations above 1 cm, "
		"worst %.1f mm (a cycle that came and went unseen; 1 of a run passes, no further away than both records)" % (r, guessed, apart, worst)))
	seen = [m for m in hands if m.group(2) == "1" and m.group(3) == "1"]
	checks.append((len(seen) >= 8 and all(m.group(2) == m.group(3) and (m.group(2) == "0" or m.group(4) == "1") for m in hands) and
		all(float(m.group(5)) <= 10 and float(m.group(6)) <= 10 for m in seen), "blend_30hz %s: the first person model in %d of %d pictures, live and shown alike: bones %s mm, place %s mm"
		% (r, len(seen), len(hands), " ".join(m.group(5) for m in seen), " ".join(m.group(6) for m in seen))))
	checks.append((roots > 0 and astray <= 0.03 * roots, "blend_30hz %s: %d of %d places off by more than 1 cm + speed x 10 ms (the game moves characters by "
		"single steps between two ticks; up to 3 in 100 pass)" % (r, astray, roots)))
	checks.append((len(frames) == 10 and sum(int(m.group(5)) > 0 for m in frames) >= 4, "blend_30hz %s: %d pictures compared, %d of them between two ticks"
		% (r, len(frames), sum(int(m.group(5)) > 0 for m in frames))))
	for ms in seeks:
		a, b = (matches(c, log.log_lines, "pure %d %d" % (k, ms), HASH) for k in (0, 1))
		checks.append((bool(a and b) and a[0].groups() == b[0].groups() and int(a[0].group(3)) > 5, "seek_purity %s: %d ms: %s and %s" % (r, ms,
			" ".join(a[0].groups()) if a else "-", " ".join(b[0].groups()) if b else "-")))
	for k in ((0, 5, 9) if r == "r2" else (5,)):
		a, b = picture(h, out, "%s%d" % (label, k)), picture(h, out, "%s_demo%d" % (label, k))
		if not a or not b:
			checks.append((False, "playback_shot %s: picture %d is missing" % (r, k)))
			continue
		same = likeness(a, b)
		moved = max(likeness(a, b, dx, dy) for dx, dy in ((2, 0), (-2, 0), (0, 2), (0, -2)))
		mean = difference(a, b)
		checks.append((mean < 4 and same > 0.7 and same > moved + 0.02, "playback_shot %s: picture %d: likeness of the detail %.3f, at most %.3f with one of them moved by 2 "
			"pixels; mean difference %.2f of 255 (limit 4)" % (r, k, same, moved, mean)))
	if not all(ok for ok, _ in checks[first:]):
		# A fault that comes once in several runs: the next run must not take its take and its log away.
		kept = os.path.join(out, "failed", "%s_%s" % (r, time.strftime("%Y%m%d_%H%M%S")))
		os.makedirs(kept)
		if os.path.isfile(os.path.join(out, "takes", "%s_%s.srdm" % (name, r))):
			shutil.copyfile(os.path.join(out, "takes", "%s_%s.srdm" % (name, r)), os.path.join(kept, name + ".srdm"))
		with open(os.path.join(kept, "game.log"), "w", encoding="utf-8", errors="replace") as f:
			f.write("\n".join(log.log_lines))
		with open(os.path.join(kept, "checks.txt"), "w", encoding="utf-8") as f:
			f.write("\n".join("%s %s" % ("PASS" if ok else "FAIL", text) for ok, text in checks[first:]))
		h.note("take %s: kept in %s" % (r, kept))


def run_wrong(h, c, checks, r):
	target = os.path.join(c.demos_dir(h), "fx_p23c_wrong.srdm")
	changed = h.scenario_helper("srm_demo_level_switch").renamed(os.path.join(os.environ.get("TAS_SRM_FIXTURES", FIXTURES), "fx_bar.srdm"), target, WRONG)
	lines = ["@timeout 200", "@wait_menu"] + opened("fx_p23c_wrong")
	for ms in (5000, 12000, 30000, 60000):
		lines += ["srm_demos_test_seek %d 1" % ms, "@wait_ms 1500"] + state("wrong %d" % ms) + ["srm_demos_test_view 1 219.1 -3.7 125.3 120 0 75", "@wait_ms 500",
			"srm_demos_test_view 3"]
	log = play(h, c, "wrong", lines + ["srm_demos_test_open", "@wait_frames 5", "@wait_menu", "@log end", "@flush", "quit"], r)
	os.remove(target)
	checks.append(c.ran(h, log, "wrong " + r))
	m = matches(c, log.log_lines, "wrong 60000", SHOWN)
	checks.append((changed >= len(WRONG) and bool(m) and int(m[0].group(5)) > 0, "wrong %s: %d names changed to models that do not fit: the rest plays (%s)" %
		(r, changed, m[0].group(0).split("test: ")[1] if m else "no state")))


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	out = os.path.join(h.OUT_DIR, NAME)
	os.makedirs(out, exist_ok=True)
	checks = []
	games = os.environ.get("TAS_SRM_GAMES", "look,take,wrong").split(",")
	for r in [x.replace("renderer_", "") for x in os.environ.get("TAS_RENDERERS", "r1,r2").split(",")]:
		if "look" in games:
			run_look(h, c, checks, r, out)
		if "take" in games:
			run_take(h, c, checks, r, out)
		if "wrong" in games:
			run_wrong(h, c, checks, r)
	c.set_aside(h, NAME)
	for path in glob.glob(os.path.join(h.screenshots_dir(), "tas_test_%s_*.tga" % STAMP)):
		os.remove(path)
	return checks
