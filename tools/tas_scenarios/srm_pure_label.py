"""The label that names what is on in a take that is not pure, and the notice of the main menu about the encrypted part of a demo.

Both are drawn with the font of srm_demo/rec/SrmLabel.h, so the scenario reads the texts back from the pictures ("shot" of
srm_demos_test_shell: the picture as it was presented).

Part label, at 1280x720 and 1920x1080 (LABEL_SIZES), Cordon, srm_demos_privacy_shown 0 and srm_demos_autorecord 0:
	no take		no label, with tas_strafebot and tas_cgaz on.
	take		srm_demos_record 1 accepts and records. The label names what is on, also with srm_demos_indicator 0; at srm_pure 1 it
				names only the switches of the harness, as @pure_active does; at 0 again all. It ends with the take.
	demo		the take in the player: no label in the picture, none in its 2D list. srm_demos_info prints size and key of the
				encrypted part.
Part load, at the first size: what only a load ends is on the label of a take, after a load it is not, and a take that begins behind the
	load has nothing of it: the luck of the AI on a level that was loaded with the replayer on, and the weather of sv_setweather. Without
	-tas_test, so that the label has room for the names.
Part notice, at the same sizes, srm_demos_privacy_shown 0 and srm_demos_autorecord 1: the menu shows the notice, no take starts,
	neither there nor after a load and a reset of the timer; the notice stays readable with the console open; it is away in the level and back in
	the menu. srm_demos_accept starts the take and takes the notice away, and the game saves the version.
"""
import os
import re

NAME = "srm_pure_label"
ORDER = 442
SIZES = os.environ.get("LABEL_SIZES", "1280x720,1920x1080").split(",")
FLAGS = ("-srm_test", "-tas_test")
SWITCHES = ["-srm_test", "test file", "-tas_test", "-tas_background"]	# of the harness
BOX, INK = (16, 16, 16), (255, 200, 60)
LABEL_HEAD = {0: "NOT PURE: SET SRM_PURE 1 OR SWITCH OFF: ", 1: "NOT PURE: "}


def source(h, path):
	return h.read_text(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(h.__file__))), "xr_3da", "srm_demo", path))


def font(h):
	"""{the seven rows of a sign: the sign} out of SrmLabel.h."""
	return {tuple(int(row, 16) if "x" in row else int(row) for row in rows.split(",")): sign
		for sign, rows in re.findall(r"\{ '(.)', \{ ([^}]*) \} \}", source(h, "rec/SrmLabel.h"))}


def notice_text(h):
	text = source(h, "format/SrmNotice.h")
	lines = re.findall(r'^\t\t"([^"]*)"', text, re.M)
	if re.search(r"^#define SRM_SEAL_KEY_DEVELOPMENT", source(h, "crypto/SrmSealKey.inc"), re.M):
		lines[0] = re.search(r'\btest = "([^"]*)"', text).group(1)
	return " ".join(lines)


def read_sign(h, signs, image, x, y, u):
	"""The sign whose cell begins at x, y; None when the cell holds another colour than those of a box. The boxes are found by
	their place and not by the end of their colour: a dark scene has the same colour."""
	rows = []
	for r in range(7):
		row = 0
		for c in range(5):
			pixel = h.pixel(image, x + c * u, y + r * u)
			if pixel != BOX and pixel != INK:
				return None
			row = row * 2 + (pixel == INK)
		rows.append(row)
	return signs.get(tuple(rows), "#")


def read_label(h, signs, image):
	"""The text of the label, "" when there is none. LabelShape: the right and the upper edge do not depend on the text."""
	w, height = image["width"], image["height"]
	u = (height + 180) // 360
	line = 28 if w <= 800 else 32 if w <= 1280 else 45
	lines, y = [], height * 120 // 768 + 2 * line + 4 * u
	while y + 7 * u < height:
		text, x = "", w * 950 // 1024 - 7 * u
		while x >= 0:
			sign = read_sign(h, signs, image, x, y, u)
			if sign is None:
				break
			text, x = sign + text, x - 6 * u
		if not text.strip():
			break
		lines.append(text.strip())
		y += 9 * u
	return " ".join(lines)


def read_notice(h, signs, image):
	"""The text of the notice, "" when there is none. NoticeShape: in the middle, on a small picture in the middle of what is left of the
	menu; the lower edge does not depend on the text."""
	w, height = image["width"], image["height"]
	u = 2 if height < 1080 else height // 360
	small = w < 1024
	w = w * 588 // 1024 if small else w
	for columns in range((w - (5 if small else 12) * u) // (6 * u), 0, -1):
		left, y, lines = (w - (6 * columns + 3) * u) // 2 + 2 * u, height - 13 * u, []
		while y >= 0:
			text = ""
			for i in range(columns):
				sign = read_sign(h, signs, image, left + 6 * u * i, y, u)
				if sign is None:
					break
				text += sign
			if len(text) < columns or not text.strip():
				break
			lines.insert(0, text.strip())
			y -= 9 * u
		if lines and "#" not in "".join(lines):
			return " ".join(lines)
	return ""


def pictures(h, size, names):
	"""{name: (label, notice)} of the shots; the pictures as PNG for the eye."""
	signs, found = font(h), {}
	for name in names:
		image = h.load_image(os.path.join(h.screenshots_dir(), "%s_%s.tga" % (name, size)))
		if not image or "%dx%d" % (image["width"], image["height"]) != size:
			found[name] = ("no picture", "no picture")
			continue
		h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s_%s.png" % (name, size)))
		found[name] = (read_label(h, signs, image), read_notice(h, signs, image))
	return found


def play(h, test, lines, config, size):
	h.install_test(test, "\n".join(lines + ["@flush", "quit", ""]))
	h.write_config(config, test, video_mode=size)
	h.EXTRA_FLAGS[:] = list(FLAGS)
	return h.run_game()


def active(lines, name):
	at = lines.index("[tas_test] " + name) if "[tas_test] " + name in lines else len(lines)
	line = next((line for line in lines[at:] if line.startswith("[tas_test] pure_active ")), "")
	return line[len("[tas_test] pure_active "):].split(", ")


def label_part(h, c, size, checks):
	def shot(name):
		return ["@wait_ms 300", "srm_demos_test_shell shot pl_%s_%s" % (name, size), "@wait_frames 2"]

	take = "pl_" + size
	config = c.base_config(srm_pure="0", srm_demos_privacy_shown="0", srm_demos_indicator="1", renderer=os.environ.get("TAS_RENDERERS", "renderer_r2").split(",")[0])
	lines = ["@timeout 200", "@wait_menu", c.load_line(c.SAVE), "@wait_level", "@wait_ms 1500", "tas_strafebot 1", "tas_cgaz 1"] + shot("no_take") \
		+ ["srm_demos_record 1", "@log at 0", "@pure_active"] + shot("take") + ["srm_demos_indicator 0"] + shot("no_dot") + ["srm_demos_indicator 1", "srm_pure 1", "@log at 1", "@pure_active"] + shot("pure") \
		+ ["srm_pure 0"] + shot("again") + ["srm_demos_record 0", "@wait_ms 1500", "srm_demos_savecurrent " + take, "@wait_ms 1500"] + shot("ended") \
		+ ["@log info", "srm_demos_info " + take, "@log -", "srm_demos_test_open " + take, "@wait_ms 1500", "@wait_level", "@wait_frames 5", "srm_demos_test_view 3"]
	for ms in (500, 900):
		lines += ["srm_demos_test_seek %d 0" % ms, "@wait_ms 500"] + shot("demo_%d" % ms)
	lines += ["srm_demos_test_open", "@wait_menu"]
	result = play(h, NAME + "_label", lines, config, size)
	log, at = result.log_lines, " (%s)" % size
	checks.append(c.ran(h, result, "label" + at))
	names = ["pl_" + name for name in ("no_take", "take", "no_dot", "pure", "again", "ended", "demo_500", "demo_900")]
	found = {name[3:]: texts for name, texts in pictures(h, size, names).items()}
	on, pure = active(log, "at 0"), active(log, "at 1")
	checks.append((on == ["tas_strafebot", "tas_cgaz"] + pure and sorted(pure) == sorted(SWITCHES), "what is in effect at 0 and 1: %s; %s%s" % (on, pure, at)))
	want = {0: (LABEL_HEAD[0] + ", ".join(on[:4]) + " +%d" % (len(on) - 4)).upper(), 1: (LABEL_HEAD[1] + ", ".join(pure)).upper()}
	for name, text in (("no_take", ""), ("take", want[0]), ("no_dot", want[0]), ("pure", want[1]), ("again", want[0]), ("ended", ""), ("demo_500", ""), ("demo_900", "")):
		checks.append((found[name][0] == text, "%s: the label reads %r%s%s" % (name, found[name][0], "" if found[name][0] == text else ", wanted %r" % text, at)))
	path = c.demo_files(h).get(take + ".srdm")
	texts = c.read_take(path).texts if path else set()
	bad = [text for _, _, text in texts if "PURE" in text.upper()]
	checks.append((len(texts) > 0 and not bad, "the 2D list of the take has %d texts and no label%s%s" % (len(texts), ": " + str(bad) if bad else "", at)))
	info = c.section(log, "info")
	checks.append((any(re.match(r"\s*encrypted part: [1-9]\d* bytes", line) for line in info) and any("key id " in line for line in info) and any(line.strip() == "version 2" for line in info)
		and any(line.strip() == "readable by the holder of the key only" for line in info) and all(any(re.match(r"\s*%s [0-9a-f]{64}$" % name, line) for line in info) for name in "AB"),
		"srm_demos_info: size, key and last hashes of the encrypted part, version 2 accepted by srm_demos_record 1: %s%s" % ([line.strip() for line in info if "encrypted" in line or "key id" in line or "last bundle" in line], at)))


def load_part(h, c, size, checks):
	luck, weather = "AI LUCK OF A REPLAY (LOAD A SAVE)", "WEATHER SET BY HAND (LOAD A SAVE)"

	def shot(name):
		return ["@wait_ms 400", "srm_demos_test_shell shot pd_%s_%s" % (name, size), "@wait_frames 2"]

	again = ["load " + c.SAVE, "@wait_frames 5", "@wait_level", "@wait_ms 500"]
	config = c.base_config(srm_pure="0", srm_demos_privacy_shown="0", srm_demos_indicator="1", tas_replayer="1", tas_replayer_saveloaded_default="0",
		renderer=os.environ.get("TAS_RENDERERS", "renderer_r2").split(",")[0])
	lines = ["@timeout 200", "@wait_menu", c.load_line(c.SAVE), "@wait_level", "@wait_ms 1000", "tas_replayer 0", "srm_demos_record 1"] + shot("luck") + again + shot("luck_loaded") \
		+ ["srm_demos_record 0", "@wait_ms 1500", "srm_demos_record 1"] + shot("luck_next") + ["sv_setweather default"] + shot("weather") + again + shot("weather_loaded") \
		+ ["srm_demos_record 0", "@wait_ms 1500", "srm_demos_record 1"] + shot("weather_next") + ["srm_demos_record 0", "@wait_ms 1500", "@flush", "quit"]
	h.install_test(NAME + "_load", "\n".join(lines + [""]))
	h.write_config(config, NAME + "_load", video_mode=size)
	h.EXTRA_FLAGS[:] = ["-srm_test"]
	result = h.run_game()
	at = " (%s)" % size
	checks.append(c.ran(h, result, "load" + at))
	names = ("luck", "luck_loaded", "luck_next", "weather", "weather_loaded", "weather_next")
	found = {name[3:]: texts[0] for name, texts in pictures(h, size, ["pd_" + name for name in names]).items()}
	for name in names:
		text = found[name]
		has = (luck in text, weather in text)
		checks.append((text.startswith("NOT PURE: ") and has == (name == "luck", name == "weather"), "%s: the label reads %r%s" % (name, text, at)))


def notice_part(h, c, size, checks):
	def shot(name):
		return ["@wait_ms 300", "srm_demos_test_shell shot pn_%s_%s" % (name, size), "@wait_frames 2"]

	config = c.base_config(srm_pure="0", srm_demos_privacy_shown="0", srm_demos_autorecord="1", renderer=os.environ.get("TAS_RENDERERS", "renderer_r2").split(",")[0])
	lines = ["@timeout 200", "@wait_menu", "@wait_ms 1500", "@log menu", "srm_demos_status", "@log -"] + shot("menu") \
		+ ["tas_test_input now key kGRAVE down", "@wait_ms 100", "tas_test_input now key kGRAVE up"] + shot("console") + ["tas_test_input now key kGRAVE down", "@wait_ms 100", "tas_test_input now key kGRAVE up"] \
		+ [c.load_line(c.SAVE), "@wait_level", "@wait_ms 1500", "timer_start_split", "@wait_ms 500", "timer_reset", "@wait_ms 500", "@log level", "srm_demos_status", "@log -"] + shot("level") \
		+ ["disconnect", "@wait_menu", "@wait_ms 500"] + shot("back") + ["srm_demos_accept", "@wait_ms 3000", "@log accepted", "srm_demos_status", "@log -"] + shot("accepted")
	result = play(h, NAME + "_notice", lines, config, size)
	log, at = result.log_lines, " (%s)" % size
	checks.append(c.ran(h, result, "notice" + at))
	found = {name[3:]: texts for name, texts in pictures(h, size, ["pn_" + name for name in ("menu", "console", "level", "back", "accepted")]).items()}
	text = notice_text(h)
	for name, want in (("menu", text), ("console", text), ("level", ""), ("back", text), ("accepted", "")):
		checks.append((found[name][1] == want, "%s: the notice is %s%s%s" % (name, "there" if want else "not there", "" if found[name][1] == want else ": read %r" % found[name][1], at)))
	checks.append((not c.recording(log, "menu") and not c.recording(log, "level") and c.recording(log, "accepted"),
		"no take in the menu, none after a load and a reset of the timer, one after srm_demos_accept%s" % at))
	saved = h.read_text(os.path.join(h.APPDATA, h.CONFIG_NAME))
	checks.append(("srm_demos_privacy_shown 2" in saved, "the accepted version is saved%s" % at))


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	checks = []
	for size in SIZES:
		c.set_aside(h, "left_before_" + NAME)
		h.install_saves({c.SAVE: c.SAVE_FROM})
		label_part(h, c, size, checks)
		notice_part(h, c, size, checks)
		if size == SIZES[0]:
			load_part(h, c, size, checks)
	c.set_aside(h, NAME)
	return checks
