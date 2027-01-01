"""The policy folder that ships with the mod (design 2026-12-14-srm-demos, F.8, F.6 X10 and X11, L.2 policy_files; P36a).

Without a game: the lists of binaries/Release/srm_demo_policy hold every file of the repository's gamedata that the demo
check looks up, modules.txt names the OpenAL32.dll of this build, and no file of the folder holds a path or the user's name.

The folder is copied beside the exe of the game copy (bin/srm_demo_policy, removed at the end) with one list more,
files_copy.txt, which "policy make" writes for this very copy: the copy has scripts of its own below gamedata/config.

Game 1: a take of the unchanged copy. X10 passes against files_copy.txt and X11 names no module. With the shipped lists
alone X10 names exactly the loose files that are the copy's own. The timer's split tables are listed, not looked up.
Game 2: the same with two NEW loose files: one over an archive entry (EXTRA, taken from the repository's gamedata; it is in
files_srmod_full.txt, so the check must not join the lists), and one whose bytes the list holds under another name
(RENAMED, a copy of the game copy's default_controls.ltx). The tool names both, srm_demos_verify and the browser's right
side too (the browser the first one), and the report of the game is the report of the tool.
Game 4: the crash fix for Pripyat (FIX) as a new loose file. It is a second valid state of the archives' script: X10 with the
shipped lists names it no more than in game 1. With its line taken out of files_srmod_own.txt X10 names it, so it was seen.
No existing file of the copy is touched: its archives are hard links. The scenario refuses to start when the folder or a
new file is there already.

Environment: TAS_RENDERERS, its first entry (default renderer_r1).
"""
import filecmp
import getpass
import hashlib
import os
import re
import shutil

NAME = "srm_demo_policy_files"
ORDER = 425
EXTRA = os.path.join("config", "ui", "mp_buy_menu.xml")		# of the multiplayer menu: nothing in these games opens it
EXTRA_NAME = "gamedata\\config\\ui\\mp_buy_menu.xml"
RENAMED = os.path.join("config", "ui", "srm_policy_other_name.ltx")		# nothing opens it: the start scan hashes it
RENAMED_FROM = os.path.join("config", "default_controls.ltx")
RENAMED_NAME = "gamedata\\config\\ui\\srm_policy_other_name.ltx"
FIX = os.path.join("scripts", "gulag_pripyat.script")
FIX_NAME = "gamedata\\scripts\\gulag_pripyat.script"
TIMER = ("speedrun\\timer.ltx", "config\\speedrun\\timer.ltx", "config\\timer.ltx")	# where the timer looks for its splits
HASHED = (".ltx", ".xml", ".script")		# what the mod's gamedata holds of the hashed classes


def take_lines(c, save):
	return ["@timeout 200", "@wait_menu", "srm_demos_record 1", "@wait_ms 2000", c.load_line(save), "@wait_level", "@wait_ms 4000",
		"srm_demos_record 0", "@wait_ms 2500"]


def browser_lines():
	point = ["srm_demos_test_browser point %s", "@wait_frames 3", "srm_demos_test_browser click"]
	out = ["srm_demos_editor", "@wait_ms 2000"]
	for button, pause in (("unsaved", 1500), ("check", 8000)):
		out += [line.replace("%s", button) for line in point] + ["@wait_ms %d" % pause]
	return out + ["@log policy browser", "srm_demos_test_browser dump", "tas_editor_ui screenshot srm_policy_browser", "@wait_frames 10",
		"srm_demos_test_browser key esc", "@wait_frames 30"]


def list_rows(path):
	"""{(hash, name below gamedata)} of a file list."""
	with open(path, encoding="latin-1") as f:
		rows = [line.rstrip("\r\n").split(" ", 3) for line in f]
	return {(row[1].lower(), row[3].split("\\gamedata\\", 1)[-1].lower()) for row in rows[1:] if len(row) == 4}


def file_row(folder, path):
	with open(path, "rb") as f:
		return hashlib.sha256(f.read()).hexdigest(), os.path.relpath(path, folder).lower()


def texts(lines, result):
	return [text for kind, text in lines if kind == result]


def folder_checks(h, shipped):
	checks = []
	gamedata = os.path.join(h.REPO, "gamedata")
	rows = list_rows(os.path.join(shipped, "files_srmod_full.txt"))
	files = missing = 0
	first = ""
	for folder, _, names in os.walk(gamedata):
		for name in names:
			if not name.lower().endswith(HASHED):
				continue
			files += 1
			if file_row(gamedata, os.path.join(folder, name)) not in rows:
				missing += 1
				first = first or os.path.relpath(os.path.join(folder, name), gamedata)
	checks.append((files > 0 and not missing, "files_srmod_full.txt holds %d of the %d files of gamedata that are looked up%s"
		% (files - missing, files, " (first missing: %s; other line ends, or make_policy.bat was not run)" % first if missing else "")))
	with open(os.path.join(h.BUILT_DIR, "OpenAL32.dll"), "rb") as f:
		line = "OpenAL32.dll " + hashlib.sha256(f.read()).hexdigest()
	with open(os.path.join(shipped, "modules.txt"), encoding="latin-1") as f:
		checks.append((line.lower() in f.read().lower(), "modules.txt beside the exe names the OpenAL32.dll of this build"))
	private = []
	for name in sorted(os.listdir(shipped)):
		with open(os.path.join(shipped, name), encoding="latin-1") as f:
			text = f.read()
		if re.search(r"[A-Za-z]:[\\/]", text) or re.search(r"\b%s\b" % re.escape(getpass.getuser()), text, re.I):
			private.append(name)
	checks.append((not private, "no path and no user name in the policy folder%s" % (": " + ", ".join(private) if private else "")))
	return checks


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	shipped = os.path.join(h.BUILT_DIR, "srm_demo_policy")
	deployed = os.path.join(h.GAME_ROOT, "bin", "srm_demo_policy")
	gamedata = os.path.join(h.GAME_ROOT, "gamedata")
	extra = os.path.join(gamedata, EXTRA)
	new = {extra: os.path.join(h.REPO, "gamedata", EXTRA), os.path.join(gamedata, RENAMED): os.path.join(gamedata, RENAMED_FROM)}
	if not os.path.isdir(shipped):
		return [(False, "no %s: build xr_3da/XR_3DA.vcxproj" % shipped)]
	checks = folder_checks(h, shipped)
	fix, fix_source = os.path.join(gamedata, FIX), os.path.join(h.REPO, "gamedata", FIX)
	for path in [deployed, fix] + list(new):
		if os.path.lexists(path):
			return checks + [(False, "%s is there already: left alone, nothing was run" % path)]
	c.set_aside(h, "left_before_" + NAME)
	h.install_saves({c.SAVE: c.SAVE_FROM})
	config = c.base_config(renderer=os.environ.get("TAS_RENDERERS", "renderer_r1").split(",")[0])
	ui = os.path.dirname(extra)
	made_ui = not os.path.isdir(ui)
	scripts = os.path.dirname(fix)
	made_scripts = not os.path.isdir(scripts)
	try:
		shutil.copytree(shipped, deployed)
		text = c.tool(h, "policy", "make", "--game", h.GAME_ROOT, "--gamedata", gamedata, "--out", os.path.join(deployed, "files_copy.txt"))
		checks.append((os.path.isfile(os.path.join(deployed, "files_copy.txt")), "policy make for the copy: " + text.strip()))

		# Game 1: the unchanged copy.
		result = c.play(h, NAME, take_lines(c, c.SAVE) + ["@log policy end", "@flush", "quit"], config)
		checks.append(c.ran(h, result, "unchanged copy"))
		files = c.demo_files(h)
		checks.append((len(files) == 1, "unchanged copy: one take: %s" % ", ".join(files)))
		if len(files) != 1:
			return checks
		honest = list(files.values())[0]
		x10 = c.rule_lines(h, honest, "X10", deployed)
		checks.append((len(texts(x10, "pass")) == 1 and not texts(x10, "finding") and not texts(x10, "unknown"), "unchanged copy: X10 %s" % x10))
		timers = sorted(text for text in texts(x10, "listed") if text.lower().endswith("timer.ltx"))
		checks.append((bool(timers), "unchanged copy: the timer's file is listed by name: %s" % timers))
		checks.append((any("file list files_copy " in text for text in texts(x10, "pass")), "unchanged copy: X10 names its list"))
		x11 = c.rule_lines(h, honest, "X11", deployed)
		checks.append((texts(x11, "pass") and not texts(x11, "finding") and not texts(x11, "listed"), "unchanged copy: X11 %s" % x11))
		own = set()
		known = list_rows(os.path.join(shipped, "files_srmod_own.txt"))
		for folder, _, names in os.walk(gamedata):
			for name in names:
				row = file_row(gamedata, os.path.join(folder, name))
				if name.lower().endswith(HASHED) and row not in known and row[1] not in TIMER:
					own.add("unknown file gamedata\\" + row[1])
		seen = set(texts(c.rule_lines(h, honest, "X10", shipped), "finding"))
		checks.append((seen == own, "unchanged copy, the shipped lists alone: X10 names the copy's own files %s%s"
			% (sorted(own), "" if seen == own else ", but the report has %s" % sorted(seen))))
		report = c.tool(h, honest)
		checks.append((re.search(r"^Findings +%d\b" % len(own), report, re.M) is not None, "unchanged copy: the tool finds the shipped folder beside itself: %s"
			% " ".join(re.findall(r"^Findings.*", report, re.M))))
		found = c.findings(c.verify(h, honest))
		checks.append((not found, "unchanged copy: no finding with the list of the copy, which the other scenarios use: %s" % (found or "none")))
		c.set_aside(h, NAME + "_unchanged")

		# Game 2: two new loose files.
		os.makedirs(ui, exist_ok=True)
		for path, source in new.items():
			shutil.copyfile(source, path)
		h.EXTRA_FLAGS[:] = ["-tas_test"]
		result = c.play(h, NAME, take_lines(c, c.SAVE) + browser_lines() + ["main_menu off", "@wait_ms 500", "@log policy end", "@flush", "quit"],
			config, flags=("-tas_test",))
		checks.append(c.ran(h, result, "new loose files"))
		files = c.demo_files(h)
		checks.append((len(files) == 1, "new loose files: one take: %s" % ", ".join(files)))
		if len(files) != 1:
			return checks
		name, changed = list(files.items())[0]
		wanted = ["unknown loose file over an archive entry: " + EXTRA_NAME,
			"file %s has the content of another file of the list" % RENAMED_NAME]
		x10 = c.rule_lines(h, changed, "X10", deployed)
		checks.append((sorted(texts(x10, "finding")) == sorted(wanted), "new loose files, the tool: X10 %s" % x10))
		info = [line.split(" info ", 1)[1] for line in c.section(result.log_lines, "policy browser") if line.startswith("[srm_editor] info ")]
		joined = " ".join(info)
		checks.append(("Findings 2 " in joined and any("X10 " + text in joined for text in wanted), "new loose files, the browser's right side: %s" % info))
		shot = os.path.join(h.screenshots_dir(), "tas_test_srm_policy_browser.tga")
		image = h.load_image(shot)
		if image:
			os.makedirs(os.path.join(h.OUT_DIR, "screenshots"), exist_ok=True)
			h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "srm_policy_browser.png"))
			h.remove_file(shot)

		# Game 3: srm_demos_verify in the menu, with the folder beside the exe.
		result = c.play(h, NAME, ["@timeout 100", "@wait_menu", "@log policy verify", "srm_demos_verify " + name, "@wait_ms 6000",
			"@log policy end", "@flush", "quit"], config)
		checks.append(c.ran(h, result, "srm_demos_verify"))
		log = " ".join(c.section(result.log_lines, "policy verify"))
		checks.append((all(text in log for text in wanted), "new loose files, srm_demos_verify in the game names: %s"
			% ([text for text in wanted if text in log] or "none")))
		written = changed + ".verify.txt"
		text = c.tool(h, changed, "--policy", deployed)
		game = ""
		if os.path.isfile(written):
			with open(written, encoding="latin-1") as f:
				game = f.read()
		checks.append((game.split() == text.split() and bool(game), "the game and the tool give the same report"))
		c.set_aside(h, NAME + "_new_file")
		for path, source in new.items():
			if filecmp.cmp(path, source, shallow=False):
				os.remove(path)

		# Game 4: the crash fix alone.
		os.makedirs(scripts, exist_ok=True)
		shutil.copyfile(fix_source, fix)
		result = c.play(h, NAME, take_lines(c, c.SAVE) + ["@log policy end", "@flush", "quit"], config)
		checks.append(c.ran(h, result, "the crash fix"))
		files = c.demo_files(h)
		checks.append((len(files) == 1, "the crash fix: one take: %s" % ", ".join(files)))
		if len(files) != 1:
			return checks
		fixed = list(files.values())[0]
		seen = set(texts(c.rule_lines(h, fixed, "X10", shipped), "finding"))
		checks.append((seen == own, "the crash fix, the shipped lists: X10 names the copy's own files alone%s"
			% ("" if seen == own else ", but the report has %s" % sorted(seen))))
		# "policy make" for the copy knows nothing of the fix; the shipped list without its line neither.
		own_list = os.path.join(deployed, "files_srmod_own.txt")
		with open(own_list, "rb") as f:
			rows = f.read().splitlines(True)
		left = [row for row in rows if file_row(gamedata, fix)[0].encode() not in row]
		with open(own_list, "wb") as f:
			f.writelines(left)
		os.remove(os.path.join(deployed, "files_copy.txt"))
		seen = set(texts(c.rule_lines(h, fixed, "X10", deployed), "finding"))
		wanted = own | {"unknown loose file over an archive entry: " + FIX_NAME}
		checks.append((len(left) == len(rows) - 1 and seen == wanted, "the crash fix, its line taken out of the list: X10 names it too%s"
			% ("" if seen == wanted else ", but the report has %s" % sorted(seen))))
		c.set_aside(h, NAME + "_crash_fix")
	finally:
		h.EXTRA_FLAGS[:] = []
		for path, source in new.items():
			if os.path.isfile(path) and filecmp.cmp(path, source, shallow=False):
				os.remove(path)
		if os.path.isfile(fix) and filecmp.cmp(fix, fix_source, shallow=False):
			os.remove(fix)
		for folder, made in ((ui, made_ui), (scripts, made_scripts)):
			if made and os.path.isdir(folder) and not os.listdir(folder):
				os.rmdir(folder)
		shutil.rmtree(deployed, ignore_errors=True)
	checks.append((not any(os.path.lexists(path) for path in [deployed, fix] + list(new)), "the policy folder and the new files are out of the game copy again"))
	return checks
