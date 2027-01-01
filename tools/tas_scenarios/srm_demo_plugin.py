"""A plug-in of the demo editor and -srm_demo (srm_demo/SRMEditorPlugin.h, rec/SrmStartFile.h), 1280 by 720 on R2.

Game "without": no DLL beside the game. F8 changes nothing, nothing of a plug-in is in the log, and a take starts after the
demo was closed.
Game "with": the sample plug-in (xr_3da/tests/plugin_sample, built here) as <game>/verificator/srm_verificator.dll. Its panel
is there; a click on a row seeks; its text is copied (the text of the copy goes to the log, the clipboard stays); F8 hides
the panel; a render job of 12 pictures pauses it and lets it go on; closing the demo frees the DLL; auto recording and srm_demos_record 1 then refuse. A second demo loads it again.
Game "start": -srm_demo with a file of up to 200 characters whose name holds blanks, "-ltx" and "-start"; the sample is loaded and
finds the variable gone. Games "relative" and
"gone": a path that is none and a file that is not there are told in the browser.

Fixtures: fx_cordon, fx_bar (srm_demo_fixture). Pictures: intermediate/tas_tests/srm_demo_plugin/.
SRM_CASES: without,with,start,relative,gone (default all).
"""
import os
import re
import shutil
import subprocess

NAME = "srm_demo_plugin"
ORDER = 431
FLAGS = ("-srm_test", "-tas_test")
def long_name(folder):
	"""200 characters, or as many as Windows takes for a file in this folder (259 for the whole path)."""
	n = min(200, 259 - len(os.path.abspath(folder)) - len("\\.srdm"))
	return ("My run -ltx other.ltx -start x (best) " + "long name " * 20)[:n - 1] + "z"
BUILD = os.path.join("xr_3da", "tests", "plugin_sample", "build.bat")
BUILT = os.path.join("intermediate", "srm_tests_bin", "plugin_sample", "srm_verificator.dll")

BEGIN = """@timeout 240
@wait_menu
@wait_ms 1000
"""
CLOSE = """HOLD kESCAPE 50
@wait_ms 300
AT 45 162
@wait_ms 2500
"""
RECORD = """@log record afterwards
srm_demos_record 1
@wait_ms 1500
@log status afterwards
srm_demos_status
@log -
srm_demos_record 0
@wait_ms 1500
@flush
quit
"""
WITHOUT = BEGIN + """srm_demos_editor fx_cordon
OPEN
srm_demos_test_shell seek 12000
@wait_ms 800
srm_demos_test_shell point away
DUMP opened
SHOT without
HOLD kF8 50
@wait_ms 500
DUMP after F8
SHOT without_f8
""" + CLOSE + RECORD
WITH = BEGIN + """srm_demos_autorecord 1
srm_demos_editor fx_cordon
OPEN
srm_demos_test_shell seek 12000
@wait_ms 500
DUMP opened
SHOT panel
AT 1130 216
@wait_ms 800
DUMP row 7
SHOT row
AT 1069 82
@wait_ms 300
AT 1069 105
@wait_ms 300
SHOT text
AT 1100 300
CTRL kA
@log copy
CTRL kC
@log -
HOLD kESCAPE 50
@wait_ms 200
DUMP behind the text
AT 1122 82
@wait_ms 300
AT 1037 136
AT 1116 136
@wait_ms 400
SHOT widgets
AT 1206 54
@wait_ms 300
AT 796 136
@wait_ms 400
SHOT wide
AT 1206 54
@wait_ms 300
HOLD kF8 50
@wait_ms 300
SHOT hidden
HOLD kF8 50
@wait_ms 300
SHOT shown
srm_demos_render b6deae13_fx_cordon film
@wait_frames 10
@wait render -
@wait_ms 500
""" + CLOSE + """@log second demo
srm_demos_editor fx_bar
OPEN
DUMP second
""" + CLOSE + RECORD
START = BEGIN + """OPEN
DUMP opened
SHOT start
""" + CLOSE + """BROWSER closed
@flush
quit
"""
REFUSED = BEGIN + """@wait_ms 2000
BROWSER refused
SHOT refused
@flush
quit
"""


TOP_BAR, RIGHT, WORLD = (0, 0, 1280, 24), (992, 33, 1272, 552), (400, 100, 900, 500)		# of the 1280 by 720 screen


def apart(a, b, box):
	"""The mean difference of two pictures in a box."""
	x0, y0, x1, y1 = box
	rows = zip(a["rows"][y0:y1], b["rows"][y0:y1])
	return sum(sum(abs(p - q) for p, q in zip(u[x0 * 3:x1 * 3], v[x0 * 3:x1 * 3])) for u, v in rows) / (3 * (x1 - x0) * (y1 - y0))


def run(h, options):
	c, flow = h.scenario_helper("srm_demo_common"), h.scenario_helper("srm_demo_editor_flow")
	cases = os.environ.get("SRM_CASES", "without,with,start,relative,gone").split(",")
	out, folder = os.path.join(h.OUT_DIR, NAME), os.path.join(h.GAME_ROOT, "verificator")
	demos, checks = c.demos_dir(h), []
	dll, told = os.path.join(folder, "srm_verificator.dll"), os.path.join(folder, "plugin_sample.log")
	renders, project = os.path.join(demos, "renders"), os.path.join(demos, "projects", "b6deae13_fx_cordon.srproj")
	name_long = long_name(h.GAME_ROOT)
	named = os.path.abspath(os.path.join(h.GAME_ROOT, name_long + ".srdm"))

	def check(text, good, seen=""):
		checks.append((bool(good), text + ("" if good or seen == "" else ": " + str(seen))))

	def install():
		shutil.rmtree(folder, ignore_errors=True)
		os.makedirs(folder)
		shutil.copyfile(os.path.join(h.REPO, BUILT), dll)

	def game(label, text, start=None):
		"""The log and the pictures of one game. start: the text of SRM_DEMO_PATH, which also gives the switch."""
		pictures = {}
		if start is not None:
			os.environ["SRM_DEMO_PATH"] = start
		try:
			config = c.base_config(renderer="renderer_r2", srm_timer="on", srm_demos_indicator="0", rs_stats="off", srm_demos_editor_ui_scale="1",
				srm_demos_privacy_shown="99")
			result = c.play(h, NAME + "_" + label, flow.expand(text), config, flags=FLAGS + (("-srm_demo",) if start is not None else ()), timeout_s=400)
		finally:
			os.environ.pop("SRM_DEMO_PATH", None)
		checks.append(c.ran(h, result, label))
		for name in os.listdir(h.screenshots_dir()):
			if name.startswith("tas_test_flow_") and name.endswith(".tga"):
				path = os.path.join(h.screenshots_dir(), name)
				image = h.load_image(path)
				if image:
					pictures[name[len("tas_test_flow_"):-4]] = image
					h.write_png(image, os.path.join(out, name[len("tas_test_flow_"):-4] + ".png"))
				os.remove(path)
		for line in result.log_lines:
			if line.startswith(("srm plug-in:", "! srm", "srm editor:", "! -srm_demo")) or "srm_verificator" in line:
				h.note("%s: %s" % (label, line[:300]))
		return result.log_lines, pictures, flow.dumps(result.log_lines)

	for name in ("fx_cordon", "fx_bar"):
		if not os.path.isfile(os.path.join(demos, name + ".srdm")):
			return [(False, "no fixture %s: run srm_demo_fixture" % name)]
	if os.path.exists(project) or os.path.exists(renders):
		return [(False, "%s or %s is there already" % (project, renders))]
	if os.path.exists(folder):
		return [(False, "%s is there already: a test would replace it" % folder)]
	built = subprocess.run(["cmd", "/c", BUILD], cwd=h.REPO, capture_output=True, text=True, errors="replace")
	if built.returncode:
		return [(False, "the sample plug-in is not built: " + built.stdout[-400:])]
	shutil.rmtree(out, ignore_errors=True)
	os.makedirs(out)
	c.set_aside(h, "plugin_before")
	try:
		if "without" in cases:
			lines, pictures, dump = game("without", WITHOUT)
			check("without: the demo is open", "opened" in dump, sorted(dump))
			check("without: no line of a plug-in", not [l for l in lines if "plug-in" in l or "srm_verificator" in l])
			keys = ("t", "dialog", "hidden", "view", "sel")
			seen = [tuple(dump.get(name, {}).get(k) for k in keys) for name in ("opened", "after F8")]
			check("without: F8 changes nothing", seen[0] == seen[1] and seen[0][0] is not None, seen)
			if "without" in pictures and "without_f8" in pictures:
				# The light of the world goes on adapting behind the glass; a panel changes the column by more than 10.
				seen = [round(apart(pictures["without"], pictures["without_f8"], box), 2) for box in (TOP_BAR, RIGHT)]
				check("without: the same picture before and behind F8", seen[0] < 0.5 and seen[1] < 4, seen)
			check("without: a take records afterwards", c.recording(lines, "status afterwards"), c.status(lines, "status afterwards"))
		if "with" in cases:
			install()
			c.set_aside(h, NAME)
			os.makedirs(os.path.dirname(project), exist_ok=True)
			with open(project, "w", newline="\n") as f:
				f.write(h.scenario_helper("srm_demo_render").project(os.path.join(demos, "fx_cordon.srdm"), "fx_cordon", [("film", 21250, 21450, "image_sequence")]))
			lines, pictures, dump = game("with", WITH)
			sample = open(told, encoding="cp1251").read().splitlines() if os.path.isfile(told) else []
			for line in sample:
				h.note("sample: " + line[:200])
			check("with: loaded for both demos", len([l for l in lines if l == "srm plug-in: 'Sample' loaded"]) == 2)
			check("with: what open() got", len([l for l in sample if re.match(r"open length_ms=\d{4,} take=[0-9a-f]{8} path=[A-Za-z]:\\.*fx_(cordon|bar)\.srdm$", l)]) == 2)
			check("with: both folders are named", sample.count("folders game=1 policy=1") + sample.count("folders game=1 policy=0") == 2)
			check("with: a click on row 7 seeks to second 6", "row 6, seek_ms=6000" in sample and dump.get("row 7", {}).get("t") == 6000, dump.get("row 7", {}).get("t"))
			copied = [l for l in c.section(lines, "copy") if l.startswith("srm plug-in: copied ")]
			check("with: the text is copied", len(copied) == 1 and copied[0].endswith(": setting_001 0") and int(copied[0].split()[3]) > 2000, copied)
			check("with: Esc gives the keys back and opens no menu", dump.get("behind the text", {}).get("dialog") == 0, dump.get("behind the text"))
			check("with: the buttons answer", "button copy" in sample and "button toast" in sample and "srm plug-in: copied 33 characters: copied by the sample" in lines)
			seen = [round(apart(pictures["shown"], pictures["hidden"], box), 2) for box in (RIGHT, WORLD)] if "shown" in pictures and "hidden" in pictures else []
			check("with: F8 takes the panel away and brings it back", seen and seen[0] > 10 and seen[1] < 4, seen)
			h.note("with: hidden against shown, the right column and the world: %s" % seen)
			done = [l for l in lines if re.search(r"srm render: 'film' done: 12 pictures", l)]
			pauses = [l for l in sample if l in ("pause", "goes on")]
			check("with: a render job pauses it, and it goes on", len(done) == 1 and pauses == ["pause", "goes on"], (done, pauses))
			check("with: closed twice, its thread ended", len([l for l in sample if re.match(r"close frames=\d+ worked=1$", l)]) == 2)
			check("with: the DLL is gone with each demo", lines.count("srm plug-in: freed") == 2 and not [l for l in lines if "still in the process" in l])
			refusals = "! srm_demos: a plug-in was loaded into the demo editor: restart the game to record"
			check("with: auto recording refuses behind each demo, and srm_demos_record 1", lines.count(refusals) == 3, lines.count(refusals))
			check("with: srm_demos_record 1 says it", refusals in c.section(lines, "record afterwards"))
			check("with: nothing records", not c.recording(lines, "status afterwards") and not c.demo_files(h), c.status(lines, "status afterwards"))
			os.remove(project)
		if "start" in cases:
			install()
			shutil.copyfile(os.path.join(demos, "fx_cordon.srdm"), named)
			lines, pictures, dump = game("start", START, named)
			check("start: the demo is open in the editor", dump.get("opened", {}).get("dialog") == 0 and "srm editor: open on '%s'" % name_long in lines, sorted(dump))
			sample = open(told, encoding="cp1251").read().splitlines() if os.path.isfile(told) else []
			check("start: no part of the game inherits the variable", sample.count("SRM_DEMO_PATH set=0") == 1 and "SRM_DEMO_PATH set=1" not in sample, sample)
			check("start: the name has %d characters, the path %d" % (len(name_long), len(named)), len(name_long) == 200 or len(named) == 259)
			check("start: the browser afterwards", [l for l in c.section(lines, "BROWSER closed") if l.startswith("[srm_editor] status ")])
		if "relative" in cases:
			lines, pictures, dump = game("relative", REFUSED, "demos\\fx_cordon.srdm")
			check("relative: told in the browser", "needs the full path" in flow.status_after(lines, "refused"), flow.status_after(lines, "refused"))
			check("relative: told in the log", [l for l in lines if l.startswith("! ") and "no full path" in l])
		if "gone" in cases:
			lines, pictures, dump = game("gone", REFUSED, os.path.abspath(os.path.join(h.GAME_ROOT, "not there.srdm")))
			status = flow.status_after(lines, "refused")
			check("gone: told in the browser", status.find("not there cannot be opened") >= 0, status)
			check("gone: told in the log", [l for l in lines if "'not there'" in l and "cannot be read" in l])
	finally:
		shutil.rmtree(folder, ignore_errors=True)
		shutil.rmtree(renders, ignore_errors=True)
		if os.path.isfile(project):
			os.remove(project)
		if os.path.isdir(os.path.dirname(project)) and not os.listdir(os.path.dirname(project)):
			os.rmdir(os.path.dirname(project))
		if os.path.isfile(named):
			os.remove(named)
		c.set_aside(h, NAME)
	return checks
