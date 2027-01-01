"""The demo editor over real demos (design 2026-12-14-srm-demos, H, L.2 "editor_flow"; P26b2), 1280 by 720 on R2.

One game, by the mouse and the keys of the player (tas_test_input): the browser opens, a click on "Open" loads a demo; Ctrl+Right
goes to five marks; the views 1 to 5; T sets two keys of a camera path, one is dragged by its arrow; Esc during Alt + drag ends
the roll and opens no menu; the path and the project are saved; "Close demo" leads back to the browser. Enter opens a second
demo, on another level: the path is loaded relative to the actor, a range is set, the render dialog asks the encoder and
renders 60 pictures into an mp4, which the dialog names. Then "srm_demos_render" typed over the open editor renders the same
range in another size (the same picture: no pointer and no panel in either film) and a first person range from the third person view, with the
changed project in a recovery copy first. A demo that cannot be played is told in the browser.
Second game: a demo opened by "srm_demos_editor <file>" over a running game; play through a level change, a seek back;
console and main menu; TGA pictures of the third person view; a typed disconnect, whose recovery copy is taken back by the menu;
after the close a save is loaded: the game has no pointer.

The third game records the take it opens, a short run through the Garbage from the user's save garstart (read only): in the
fixtures the actor hardly moves. Without that save the third game fails.
Fixtures: fx_cordon, fx_bar, fx_loads (srm_demo_fixture, or the folder SRM_FIXTURES names). Needs binaries/Release/srm_encode.exe.
Pictures: intermediate/tas_tests/srm_demo_editor_flow/. Third game: the trail of the actor (P).
Fourth game: fx_cordon with a smooth first person shot and a bigger timer (hudxf) in the project: the shot turns evenly, and a
picture of the film is the one of the path view.
Fifth game ("replayer"): fx_cordon with the replayer's early level scripts on: the editor takes its keys, tas_lockstep stays 0,
and a save loaded after the close takes the keys.
SRM_CASES: flow,over,extras,film,replayer (default all).
"""
import os
import re
import shutil

NAME = "srm_demo_editor_flow"
ORDER = 430
FLAGS = ("-srm_test", "-tas_test")
FIXTURES = ("fx_cordon", "fx_bar", "fx_loads")
BROKEN = "fx_broken"
ROUTE = "tas_test_srm_route"

# Places of the 1280 by 720 screen.
SCENE = "560 230"

OPEN = """@wait_ms 1500
@wait_level
@wait_ms 2500
"""

FLOW = """@timeout 400
@wait_menu
@wait_ms 1000
srm_demos_editor
@wait_ms 1500
BROWSER broken
srm_demos_test_browser select fx_broken
@wait_frames 10
PRESS open
@wait_ms 1500
BROWSER refused
srm_demos_test_browser select fx_cordon
@wait_ms 800
BROWSER list
SHOT browser
PRESS open
OPEN
DUMP opened
SHOT opened
CTRL kRIGHT
DUMP mark 1
CTRL kRIGHT
DUMP mark 2
CTRL kRIGHT
DUMP mark 3
srm_demos_test_shell seek 12000
@wait_ms 500
DUMP seek
HOLD k3 50
@wait_ms 300
DUMP view 3
SHOT view3
HOLD k2 50
@wait_ms 300
DUMP view 2
SHOT view2
HOLD k4 50
@wait_ms 300
DUMP view 4
SHOT view4
HOLD k1 50
@wait_ms 300
DUMP view 1
srm_demos_test_shell point SCENE
@wait_frames 3
HOLD kS 300
HOLD kE 200
tas_test_input now btn 1 down
@wait_frames 3
tas_test_input now move 60 60
@wait_frames 3
tas_test_input now btn 1 up
@wait_frames 5
DUMP flown
HOLD kT 50
DUMP key 1
srm_demos_test_shell seek 15000
@wait_ms 300
HOLD kD 500
HOLD kW 200
HOLD kT 50
@wait_ms 300
DUMP key 2
HOLD kF 50
@wait_ms 300
DUMP framed
srm_demos_test_shell point axis 0
@wait_frames 3
DUMP over the arrow
tas_test_input now btn 0 down
@wait_frames 3
tas_test_input now move 40 0
@wait_frames 3
DUMP drag
tas_test_input now btn 0 up
@wait_frames 5
DUMP dragged
SHOT keys
HOLD k5 50
@wait_ms 300
DUMP view 5
HOLD k1 50
srm_demos_test_shell point SCENE
@wait_frames 3
tas_test_input now key kLMENU down
@wait_frames 3
tas_test_input now btn 0 down
@wait_frames 3
tas_test_input now move 80 0
@wait_frames 3
DUMP rolled
HOLD kESCAPE 50
tas_test_input now move 40 0
@wait_frames 3
DUMP roll ended
tas_test_input now btn 0 up
@wait_frames 3
tas_test_input now key kLMENU up
@wait_frames 5
HOLD kSPACE 50
@wait_ms 2000
DUMP playing
SHOT playing
HOLD kSPACE 50
CTRL kS
DUMP saved
AT 125 71 right
SHOT shotmenu
AT 182 225
@wait_frames 5
CTRL kA
TYPE flowA
SHOT pathsave
HOLD kRETURN 50
@wait_ms 300
DUMP path saved
HOLD kESCAPE 50
@wait_ms 300
SHOT menu
AT 45 162
@wait_ms 2500
DUMP closed
BROWSER back
SHOT back
srm_demos_test_browser select fx_bar
@wait_ms 800
srm_demos_test_browser key enter
OPEN
DUMP second
srm_demos_test_shell seek 10000
@wait_ms 500
CTRL kRIGHT
DUMP mark 4
srm_demos_test_shell seek 10000
@wait_ms 300
AT 168 47
AT 168 155
@wait_frames 5
TYPE flowa
@wait_ms 300
AT 728 465
SHOT pathload
AT 697 494
@wait_ms 300
DUMP path loaded
HOLD k5 50
@wait_ms 300
DUMP path view
SHOT pathview
HOLD kLBRACKET 50
srm_demos_test_shell seek 10990
@wait_ms 200
HOLD kRBRACKET 50
DUMP range
HOLD kF5 50
@wait_ms 500
AT 660 249
@wait_ms 2500
SHOT render
@log job begins
AT 777 604
@wait render -
@wait_ms 500
SHOT rendered
DUMP rendered
HOLD kESCAPE 50
HOLD k1 50
@wait_ms 200
DUMP after the job
CTRL kS
HOLD kB 50
srm_demos_test_shell point 400 300
@wait_frames 5
@log typed job begins
srm_demos_render BAR r1
@wait_frames 10
DUMP in the typed job
@wait render -
@wait_ms 500
srm_demos_test_shell seek 15000
@wait_ms 300
HOLD kLBRACKET 50
srm_demos_test_shell seek 15490
@wait_ms 300
HOLD kRBRACKET 50
CTRL kS
HOLD k4 50
@wait_ms 300
srm_demos_render BAR r2
@wait_frames 10
DUMP in the first person job
@wait render -
@wait_ms 500
DUMP after the typed jobs
HOLD kESCAPE 50
@wait_ms 200
AT 45 162
@wait_ms 500
SHOT ask
AT 780 401
@wait_ms 2500
BROWSER saved and back
@flush
quit
"""

OVER = """@timeout 300
@wait_menu
LOAD
@wait_level
@wait_ms 1500
srm_demos_editor fx_loads
@wait_ms 1500
BROWSER asked
srm_demos_test_browser key enter
OPEN
DUMP over
srm_demos_test_shell seek 21000
@wait_ms 500
DUMP first level
HOLD kSPACE 50
@wait_ms 8000
@wait_level
@wait_ms 2500
HOLD kSPACE 50
DUMP played across
SHOT across
HOLD kGRAVE 50
@wait_frames 5
DUMP console
HOLD kGRAVE 50
main_menu on
@wait_frames 20
DUMP menu
main_menu off
@wait_frames 20
HOLD k4 50
@wait_ms 300
DUMP menu gone
srm_demos_test_shell seek 21000
@wait_ms 1500
@wait_level
@wait_ms 1000
DUMP back
srm_demos_test_shell seek 28000
@wait_ms 1500
@wait_level
@wait_ms 1000
SHOT thirdview
HOLD kLBRACKET 50
srm_demos_test_shell seek 28150
HOLD kRBRACKET 50
@wait_ms 200
AT 1240 166
HOLD kF5 50
@wait_ms 300
AT 660 249
AT 640 292
@wait_ms 500
SHOT third
AT 777 604
@wait render -
@wait_ms 500
HOLD kESCAPE 50
DUMP third rendered
srm_demos_keys_reset
srm_demos_keys_reset
@log before disconnect
disconnect
@wait_ms 2500
BROWSER disconnected
srm_demos_test_browser key esc
@wait_ms 500
srm_demos_editor fx_loads
OPEN
DUMP offered
HOLD kESCAPE 50
@wait_ms 200
AT 45 122
@wait_ms 300
SHOT recovery
DUMP copy opened
HOLD kESCAPE 50
@wait_ms 200
AT 45 162
@wait_ms 500
AT 610 401
@wait_ms 2500
BROWSER closed again
LOAD
@wait_level
@wait_ms 2500
@log play after the close
tas_test_input dump
main_menu on
@wait_frames 20
main_menu off
@wait_frames 20
tas_test_input dump
@flush
quit
"""


EXTRAS = """@timeout 300
@wait_menu
LOAD
@wait_level
@wait_ms 1000
srm_demos_record 1
@wait_ms 1000
tas_test_input now key kW down
@wait_ms 3000
HOLD kX 50
@wait_ms 3000
tas_test_input now move 300 0
@wait_ms 3000
@wait_ms 1500
tas_test_input now key kW up
@wait_ms 1500
tas_test_input now key kA down
@wait_ms 2000
tas_test_input now key kA up
@wait_ms 1000
srm_demos_record 0
@wait_ms 1500
srm_demos_savecurrent fx_route
@wait_ms 1500
srm_demos_editor fx_route
@wait_ms 1500
srm_demos_test_browser key enter
OPEN
srm_demos_test_shell seek 5000
@wait_ms 500
HOLD k2 50
tas_test_input now btn 1 down
@wait_frames 3
tas_test_input now move 500 250
@wait_frames 3
tas_test_input now btn 1 up
srm_demos_test_shell point SCENE
@wait_frames 5
DUMP trail off
SHOT trail0
HOLD kP 50
@wait_frames 5
DUMP trail on
SHOT trail1
@flush
quit
"""


SMOOTH = (21000, 21700)				# fx_cordon: at 21.35 s the mouse turns the view by 17 degrees at once
FILM = """@timeout 300
@wait_menu
@wait_ms 1000
srm_demos_editor fx_cordon
OPEN
HOLD k5 50
""" + "".join("HOLD %s 50\n" % key + "".join("srm_demos_test_shell seek %d\n@wait_frames 2\nDUMP %s %d\n" % (t, key, t)
	for t in range(SMOOTH[0], SMOOTH[1], 25)) for key in ("k3", "k5")) + """srm_demos_test_shell seek 21317
HOLD kTAB 50
@wait_frames 5
SHOT placed
srm_demos_render b6deae13_fx_cordon film
@wait render -
@wait_ms 500
@flush
quit
"""

# The user's TAS settings: the replayer with early level scripts (auto lockstep at its default). The demo's level load
# is no load of the replayer: the editor takes its keys, lockstep stays off, and a save loaded after the close plays.
REPLAYER_CONFIG = {"tas_replayer": "1", "tas_replayer_level_scripts": "1", "tas_replayer_level_scripts_early": "1",
	"tas_replayer_saveloaded_default": "0"}
# The only level script at the start of the save: its early autostart after the close shows that the replayer saw that load.
REPLAYER_SCRIPT = "tas_test_srm_replayer.ltx"
REPLAYER_SCRIPT_TEXT = """[script_stats]
script_type = level
level_name = l01_escape
start_zone = zone(-246.7263, -24.793266, -134.43387 | 0.5, 0.5, 0.5, 0, 0)
save_name = %s

[script_event]
waitPH(1)
"""
REPLAYER = """@timeout 300
@wait_menu
@wait_ms 1000
srm_demos_editor
@wait_ms 1500
srm_demos_test_browser select fx_cordon
@wait_ms 800
PRESS open
OPEN
DUMP opened
@log lockstep open
tas_lockstep
CTRL kRIGHT
DUMP mark
HOLD kSPACE 50
@wait_ms 3000
DUMP played
HOLD kSPACE 50
HOLD kESCAPE 50
@wait_ms 300
AT 45 162
@wait_ms 2500
BROWSER closed
@log lockstep closed
tas_lockstep
srm_demos_test_browser key esc
@wait_ms 500
LOAD
@wait_level
@wait_ms 2500
@log walk after the close
HOLD kW 500
@wait_ms 300
tas_replayer_exec waitPH(100000)
@wait_ms 500
@log program runs
tas_lockstep
srm_demos_editor fx_cordon
@wait_ms 1500
srm_demos_test_browser key enter
OPEN
DUMP over a program
HOLD kSPACE 50
@wait_ms 2000
DUMP program played
@log lockstep over a program
tas_lockstep
HOLD kSPACE 50
HOLD kESCAPE 50
@wait_ms 300
AT 45 162
@wait_ms 2500
BROWSER closed over a program
@log browser keys
HOLD kDOWN 50
@wait_ms 300
@flush
quit
"""


def expand(text):
	out = []
	for line in text.replace("SCENE", SCENE).replace("OPEN\n", OPEN).splitlines():
		word, _, rest = line.partition(" ")
		if word == "DUMP":
			out += ["@log " + line, "srm_demos_test_shell dump", "srm_demos_test_seek"]
		elif word == "BROWSER":
			out += ["@log " + line, "srm_demos_test_browser dump"]
		elif word == "HOLD":
			key, ms = rest.split()
			out += ["tas_test_input now key %s down" % key, "@wait_ms " + ms, "tas_test_input now key %s up" % key, "@wait_frames 3"]
		elif word == "CTRL":
			out += ["tas_test_input now key kLCONTROL down", "@wait_frames 3", "tas_test_input now key %s down" % rest, "@wait_ms 50",
				"tas_test_input now key %s up" % rest, "@wait_frames 3", "tas_test_input now key kLCONTROL up", "@wait_ms 700"]
		elif word == "PRESS":
			out += ["srm_demos_test_browser point " + rest, "@wait_frames 4", "tas_test_input now btn 0 down", "@wait_frames 2",
				"tas_test_input now btn 0 up"]
		elif word == "AT":
			button = 1 if rest.endswith(" right") else 0
			out += ["srm_demos_test_shell point " + rest.replace(" right", ""), "@wait_frames 4", "tas_test_input now btn %d down" % button,
				"@wait_frames 3", "tas_test_input now btn %d up" % button, "@wait_frames 6"]
		elif word == "TYPE":
			for c in rest:
				key = "k" + c.upper()
				out += ["tas_test_input now key %s down" % key, "@wait_frames 2", "tas_test_input now key %s up" % key, "@wait_frames 2"]
		elif word == "SHOT":
			out += ["@wait_frames 3", "srm_demos_test_shell shot tas_test_flow_" + rest, "@wait_frames 3"]
		else:
			out.append(line)
	return out


def dumps(lines):
	"""name -> the values of the dump and of the session's state that follow "DUMP <name>"."""
	out, name = {}, None
	for line in lines:
		if line.startswith("[tas_test] "):
			name = line[len("[tas_test] DUMP "):] if line.startswith("[tas_test] DUMP ") else None
		elif name and (line.startswith("srm_demos_test_shell: dump ") or line.startswith("srm_demos_test: ")):
			here = out.setdefault(name, {})
			for key, value in re.findall(r"(\w+)=(\S+)", line.replace("ir=class ", "ir=class_")):
				try:
					parts = tuple(float(v) for v in value.split(","))
				except ValueError:
					parts = (value,)
				here["s_" + key if line.startswith("srm_demos_test: ") else key] = parts if len(parts) > 1 else parts[0]
	return out


def game(h, c, checks, label, text, out, keep=None, values=None, **more):
	"""keep: gets the pictures by their names. values: more console values."""
	config = c.base_config(renderer="renderer_r2", srm_timer="on", srm_demos_indicator="0", rs_stats="off", srm_demos_editor_ui_scale="1", **(values or {}))
	result = c.play(h, NAME + "_" + label, expand(text), config, flags=FLAGS, timeout_s=500, **more)
	checks.append(c.ran(h, result, label))
	for line in result.log_lines:
		if line.startswith(("srm editor:", "srm demo:", "srm render:", "! srm", "* [srm", "[srm")) or line.startswith("[tas_test] DUMP"):
			h.note("%s: %s" % (label, line[:300]))
	folder = h.screenshots_dir()
	for name in os.listdir(folder):
		if name.startswith("tas_test_flow_") and name.endswith(".tga"):
			image = h.load_image(os.path.join(folder, name))
			if image:
				h.write_png(image, os.path.join(out, name[len("tas_test_flow_"):-4] + ".png"))
				if keep is not None:
					keep[name[len("tas_test_flow_"):-4]] = image
			os.remove(os.path.join(folder, name))
	return result.log_lines


def near(a, b, tolerance=0.02):
	return len(a) == len(b) and all(abs(x - y) <= tolerance for x, y in zip(a, b))


def worst_block(a, b, across=32, down=18, first=0):
	"""Both pictures in so many cells: the largest difference of the mean of a cell, and which cell it is. first: the first line that counts."""
	def mean(image, column, line):
		x0, x1 = (image["width"] * c // across for c in (column, column + 1))
		y0, y1 = (image["height"] * c // down for c in (line, line + 1))
		return sum(sum(row[x0 * 3:x1 * 3]) for row in image["rows"][y0:y1]) / (3 * (x1 - x0) * (y1 - y0))
	return max((abs(mean(a, x, y) - mean(b, x, y)), x, y) for x in range(across) for y in range(first, down))


def status_after(lines, marker):
	"""The browser's status line of the dump behind BROWSER <marker>, "" when it was not open."""
	seen = False
	for line in lines:
		if line.startswith("[tas_test] "):
			seen = line == "[tas_test] BROWSER " + marker
		elif seen and line.startswith("[srm_editor] status "):
			return line[len("[srm_editor] status "):]
	return ""


def flow_checks(h, checks, lines, out, demos):
	d, log = dumps(lines), "\n".join(lines)

	def check(text, good, seen=""):
		checks.append((bool(good), text + ("" if good else ": " + str(seen))))

	def got(name, key):
		return d.get(name, {}).get(key)

	check("a demo that cannot be played is told in the browser, which stays", "cannot be opened" in status_after(lines, "refused"), status_after(lines, "refused"))
	check("a click on Open opens the editor on the demo, at its start, standing", got("opened", "t") == 0 and got("opened", "s_phase") == "showing", d.get("opened"))
	marks = [got("mark %d" % n, "t") for n in (1, 2, 3)]
	check("Ctrl+Right goes from mark to mark", marks[0] is not None and marks[0] < marks[1] < marks[2], marks)
	check("a fourth mark in the second demo", (got("mark 4", "t") or 0) >= 0 and got("mark 4", "s_phase") == "showing", d.get("mark 4"))
	check("a seek shows that time", got("seek", "t") == 12000 and got("seek", "s_t") == 12000, d.get("seek"))
	for n in (3, 2, 4, 1, 5):
		check("key %d is view %d" % (n, n), got("view %d" % n, "view") == n and got("view %d" % n, "s_world") == 1, d.get("view %d" % n))
	eye, first = got("view 3", "pos"), got("view 3", "s_pos")
	check("the first person view stands where the recorded camera stood", eye and first and near(eye, first) and got("view 3", "s_view") == 3, (eye, first))
	back = got("view 4", "pos")
	far = sum((a - b) ** 2 for a, b in zip(eye or (0,), back or (0,))) ** 0.5
	check("the third person view stands behind it", 1 < far < 3.5 and got("view 4", "s_view") == 1, far)
	check("T sets the first and the second key", got("key 1", "keys") == 1 and got("key 2", "keys") == 2, (got("key 1", "keys"), got("key 2", "keys")))
	a, b = got("framed", "key"), got("dragged", "key")
	check("the arrow drags the key along x only", a and b and abs(a[0] - b[0]) > 0.1 and near(a[1:], b[1:]), (a, b))
	check("Alt + drag rolls, Esc ends it and opens no menu", abs(got("rolled", "roll") or 0) > 3 and got("roll ended", "roll") == got("rolled", "roll") and
		got("roll ended", "dialog") == 0, (got("rolled", "roll"), got("roll ended", "roll"), got("roll ended", "dialog")))
	check("Space plays", got("playing", "playing") == 1 and got("playing", "t") > got("roll ended", "t") + 1000, d.get("playing"))
	check("the project is on the disk", os.path.isfile(os.path.join(demos, "projects", "b6deae13_fx_cordon.srproj")))
	check("the path file has the typed name, capitals made small", os.path.isfile(os.path.join(demos, "campaths", "flowa.srcam")))
	check("Close demo leads back to the browser", "srm demo: 'fx_cordon' closed: by the user" in log and status_after(lines, "back"))
	check("Enter opens the second demo", got("second", "s_level") is not None and "srm editor: open on 'fx_bar'" in log, d.get("second"))
	check("the path of the first demo is loaded there", got("path loaded", "keys") == 2 and got("path loaded", "shots") == 1, d.get("path loaded"))
	eye, actor = got("path view", "pos"), got("mark 4", "pos")
	far = sum((x - y) ** 2 for x, y in zip(eye or (0,), actor or (0,))) ** 0.5
	check("the path stands near the actor of the second demo", 1 < far < 15, far)
	done = re.search(r"srm render: 'r1' done: (\d+) pictures: .*\\(\S+\.mp4)", log)
	check("the dialog renders 60 pictures", done and done.group(1) == "60", done and done.group(0))
	film = os.path.join(demos, "renders", done.group(2)) if done else ""
	check("the mp4 is there", done and os.path.getsize(film) > 20000, film)
	check("the editor goes on after the job, at its time", got("rendered", "dialog") == 1 and got("after the job", "dialog") == 0 and got("rendered", "t") == got("range", "t") ==
		got("rendered", "s_t") and got("after the job", "view") == 1, (d.get("rendered"), d.get("after the job")))
	folder, probe = os.path.join(demos, "renders"), h.scenario_helper("srm_demo_render").probe
	typed = re.findall(r"srm render: 'r([12])' done: (\d+) pictures: .*\\(\S+\.mp4)", log[log.index("typed job begins"):])
	check("srm_demos_render over the open editor renders both ranges", [t[:2] for t in typed] == [("1", "60"), ("2", "30")], typed)
	job = d.get("in the typed job", {})
	check("the editor has let go of the pointer and the keys in that job", job.get("vis") == 0 and "CReceiver" not in str(job.get("ir")), job)
	copy = log.find("wrote demos\\projects\\_recovery\\", log.index("typed job begins"))
	check("the recovery copy is written before the render ends", 0 < copy < log.find("srm render: 'r1' done", log.index("typed job begins")), copy)
	told = log.find("they are not in the film", log.index("typed job begins"))
	check("the log says that the unsaved changes are not in the film", 0 < told < log.find("srm render: 'r1' done", log.index("typed job begins")), told)
	check("the first person film has the weapon model, though the editor stands behind the actor", got("after the job", "s_hud_model") is not None and
		got("in the first person job", "s_hud_model") == 1 and got("after the typed jobs", "s_hud_model") == 0, (d.get("in the first person job"), d.get("after the typed jobs")))
	if len(typed) == 2 and done:
		tga = [os.path.join(out, "film%d.tga" % n) for n in (0, 1, 2)]
		probe(h, film, [(30, tga[0])])
		probe(h, os.path.join(folder, typed[0][2]), [(30, tga[1])])
		probe(h, os.path.join(folder, typed[1][2]), [(15, tga[2])])
		a, b = h.load_image(tga[0]), h.load_image(tga[1])
		worst = worst_block(a, b)
		check("no pointer and no panel in the films: both of r1 show the same", worst[0] < 12, worst)
		for path in tga:
			h.write_png(h.load_image(path), path[:-4] + ".png")
			os.remove(path)
	check("Save and close saves the second project", re.search(r"wrote demos.projects.\w+_fx_bar\.srproj", log) and status_after(lines, "saved and back"))


def over_checks(checks, lines):
	d, log = dumps(lines), "\n".join(lines)

	def check(text, good, seen=""):
		checks.append((bool(good), text + ("" if good else ": " + str(seen))))

	def got(name, key):
		return d.get(name, {}).get(key)

	check("over a game the browser asks first", "ends the current game" in status_after(lines, "asked"), status_after(lines, "asked"))
	check("the second Enter opens the demo", got("over", "s_phase") == "showing", d.get("over"))
	first, second = got("first level", "s_loaded"), got("played across", "s_loaded")
	check("play goes through the level change", first and second and first != second and got("played across", "s_phase") == "showing" and
		got("played across", "t") > 27000, (first, second, got("played across", "t")))
	check("the editor has its keys after console and main menu", got("menu gone", "view") == 4, d.get("menu gone"))
	check("a seek back loads the first level", got("back", "s_loaded") == first and got("back", "t") == 21000, d.get("back"))
	done = re.search(r"srm render: 'r1' done: (\d+) pictures: .*_\*\.tga", log)
	check("pictures (TGA) of the third person view, the body of the actor in them (looked at)", done and done.group(1) in ("9", "10"), done and done.group(0))
	check("srm_demos_keys_reset writes the key file and keeps the one that stood there", "wrote demos\\srm_demos_keys.ltx" in log and
		"kept: srm_demos_keys_old1.ltx" in log)
	check("the typed disconnect leaves a recovery copy, the menu takes it back", re.search(r"wrote demos.projects._recovery", log[log.index("before disconnect"):]) and
		got("offered", "undo") == 0 and got("copy opened", "undo") == 1, (d.get("offered"), d.get("copy opened")))
	play = [line for line in log[log.index("play after the close"):].splitlines() if "input dump" in line]
	check("no pointer in the game after the demo was closed, nor after its menu", len(play) == 2 and all("vis=0" in line for line in play), play)
	check("a typed disconnect closes the demo and brings the browser", "closed: the game was disconnected" in log and status_after(lines, "disconnected"),
		status_after(lines, "disconnected"))


def replayer_checks(checks, lines):
	d, log = dumps(lines), "\n".join(lines)

	def check(text, good, seen=""):
		checks.append((bool(good), text + ("" if good else ": " + str(seen))))

	def got(name, key):
		return d.get(name, {}).get(key)

	def after(marker, prefix):
		"""The first line that starts with prefix behind "[tas_test] <marker>"."""
		at = lines.index("[tas_test] " + marker) if "[tas_test] " + marker in lines else len(lines)
		return next((line for line in lines[at:] if line.startswith(prefix)), "")

	mark = got("mark", "t") or 0
	check("with the replayer's early scripts the editor opens on the demo", got("opened", "t") == 0 and got("opened", "s_phase") == "showing", d.get("opened"))
	check("Ctrl+Right moves the time", mark > 0, d.get("mark"))
	check("Space plays", got("played", "playing") == 1 and (got("played", "t") or 0) > max(2000, mark), d.get("played"))
	for marker in ("lockstep open", "lockstep closed"):
		seen = after(marker, "- tas_lockstep ")
		check("tas_lockstep is 0 (%s)" % marker, seen == "- tas_lockstep 0", seen)
	check("Close demo leads back to the browser", "srm demo: 'fx_cordon' closed: by the user" in log and status_after(lines, "closed"))
	closed = lines.index("[tas_test] BROWSER closed") if "[tas_test] BROWSER closed" in lines else len(lines)
	walk = lines.index("[tas_test] walk after the close") if "[tas_test] walk after the close" in lines else len(lines)
	load = [line for line in lines[closed:walk] if line.startswith("[tas_replayer] ")]
	check("the replayer sees the load after the close: the test script starts early",
		any(line.startswith("[tas_replayer] matched level script '%s'" % REPLAYER_SCRIPT) for line in load) and
		any(line.startswith("[tas_replayer] autostart (early)") for line in load), load)
	seen = after("walk after the close", "[tas_test] input key dik=17 down")
	check("after the close a loaded save takes the keys", seen.endswith("delivered=1"), seen)
	# Over a game whose replayer program runs (with its block and its lockstep): the demo stops the program.
	check("a program runs in the game", after("program runs", "- tas_lockstep ") == "- tas_lockstep 1", after("program runs", "- tas_lockstep "))
	check("over a running program the editor opens and Space plays", got("over a program", "s_phase") == "showing" and
		got("program played", "playing") == 1 and (got("program played", "t") or 0) > 1000, (d.get("over a program"), d.get("program played")))
	seen = after("program runs", "[tas_replayer] the program stops")
	check("the demo stops the program and says so", seen == "[tas_replayer] the program stops: an srm demo has the frames", seen)
	seen = after("lockstep over a program", "- tas_lockstep ")
	check("tas_lockstep is 0 (over a program)", seen == "- tas_lockstep 0", seen)
	check("then Close demo leads back to the browser", status_after(lines, "closed over a program"), status_after(lines, "closed over a program"))
	seen = after("browser keys", "[tas_test] input key dik=208 down")
	check("the browser takes the keys after that close", seen.endswith("delivered=1"), seen)


def extras_checks(checks, lines, pictures):
	d = dumps(lines)

	def check(text, good, seen=""):
		checks.append((bool(good), text + ("" if good else ": " + str(seen))))

	worst = worst_block(pictures["trail0"], pictures["trail1"])
	check("P draws the trail of the actor (looked at)", worst[0] > 3 and "trail on" in d, worst)


def film_project(h, demos, hud=""):
	"""A project for fx_cordon: a first person shot over SMOOTH with the widest kernel, and a range in it."""
	text = h.scenario_helper("srm_demo_render").project(os.path.join(demos, "fx_cordon.srdm"), "fx_cordon", [("film", 21250, 21450, "image_sequence", "path")],
		"shot kind=first name=eyes in=%d out=%d first=%d dir=0,0 distance=0 height=0 lag=0.3 chase=0\nsrcam 1\nanchor 0,0,0 0\ncurve smooth\nease_ends 0\nend\n" %
		(SMOOTH[0] * 1000, SMOOTH[1] * 1000, SMOOTH[0] * 1000))
	os.makedirs(os.path.join(demos, "projects"), exist_ok=True)
	with open(os.path.join(demos, "projects", "b6deae13_fx_cordon.srproj"), "w", newline="\n") as f:
		f.write(text.replace("preset 1080p60\n", "preset 1080p60\n" + hud, 1))


def film_checks(checks, lines, pictures):
	d = dumps(lines)
	raw, smooth = ([d["%s %d" % (key, t)]["yaw"] for t in range(SMOOTH[0], SMOOTH[1], 25)] for key in ("k3", "k5"))
	steps = [max(abs(a - b) for a, b in zip(yaw, yaw[1:])) for yaw in (raw, smooth)]
	checks.append((steps[0] > 10 and steps[1] < 4 and max(abs(raw[i] - smooth[i]) for i in (0, -1)) < 0.5,
		"a smooth first person shot turns evenly where the recorded view jumps: %.1f and %.1f degrees in 25 ms" % tuple(steps)))
	film = pictures.get("film")
	worst = worst_block(film, pictures["placed"], first=1) if film else None
	checks.append((worst and worst[0] < 25, "the film has the camera and the bigger timer of the path view (looked at), worst cell below the top bar %s" % (worst,)))


def hide_private_script(h, path):
	"""Moves a foreign level script of the private script root to its harness backup name for this run; the harness's
	cleanup() puts it back after the scenario, also when it failed (as for move_config_file_aside). The file stays the
	user's: it is neither changed nor removed."""
	backup = path + h.BACKUP_SUFFIX
	if path in h._installed_scripts:
		return
	if os.path.exists(backup):
		raise RuntimeError("%s and %s both exist (a killed run?): put the original back by hand" % (path, backup))
	os.replace(path, backup)
	h._installed_scripts.append(path)
	h.note("level script %s set aside for the case replayer, cleanup puts it back" % path)


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	demos, given = c.demos_dir(h), os.environ.get("SRM_FIXTURES", "")
	out = os.path.join(h.OUT_DIR, NAME)
	shutil.rmtree(out, ignore_errors=True)
	os.makedirs(out)
	c.set_aside(h, "editor_flow", fixtures=True)
	os.makedirs(demos, exist_ok=True)
	for name in FIXTURES:
		if given:
			shutil.copyfile(os.path.join(given, name + ".srdm"), os.path.join(demos, name + ".srdm"))
		if not os.path.isfile(os.path.join(demos, name + ".srdm")):
			return [(False, "no fixture %s: set SRM_FIXTURES" % name)]
	cases = os.environ.get("SRM_CASES", "flow,over,extras,film,replayer").split(",")
	checks = []
	with open(os.path.join(demos, FIXTURES[0] + ".srdm"), "rb") as f:
		head = f.read(4096)
	with open(os.path.join(demos, BROKEN + ".srdm"), "wb") as f:
		f.write(head)
	h.install_saves({c.SAVE: c.SAVE_FROM})
	with open(os.path.join(demos, "fx_bar.srdm"), "rb") as f:
		take = f.read(20)[16:].hex()
	helper = h.scenario_helper("srm_test_enc").Helper(h)
	helper.install()
	try:
		if "flow" in cases:
			flow_checks(h, checks, game(h, c, checks, "flow", FLOW.replace("BAR", take + "_fx_bar"), out), out, demos)
		if "over" in cases:
			over_checks(checks, game(h, c, checks, "over", OVER.replace("LOAD\n", c.load_line(c.SAVE) + "\n"), out))
		if "extras" in cases:
			pictures = {}
			h.install_user_save("garstart", ROUTE)
			extras_checks(checks, game(h, c, checks, "extras", EXTRAS.replace("LOAD\n", c.load_line(ROUTE) + "\n"), out, pictures), pictures)
		if "film" in cases:
			pictures = {}
			film_project(h, demos, "hudxf group=timer scale=1.5 x=150 y=30\n")
			lines = game(h, c, checks, "film", FILM, out, pictures)
			for name in os.listdir(os.path.join(demos, "renders")):
				if name.startswith("fx_cordon_film") and name.endswith("_000005.tga"):
					pictures["film"] = h.load_image(os.path.join(demos, "renders", name))
			film_checks(checks, lines, pictures)
		if "replayer" in cases:
			for path in h.hide_level_scripts("l01_escape"):
				hide_private_script(h, path)
			foreign = h.hide_level_scripts("l01_escape")
			if foreign:
				checks.append((False, "replayer: foreign level scripts of l01_escape stay active, the case cannot tell its own autostart: %s" % foreign))
			else:
				h.install_appdata_script(REPLAYER_SCRIPT, REPLAYER_SCRIPT_TEXT % c.SAVE)
				replayer_checks(checks, game(h, c, checks, "replayer", REPLAYER.replace("LOAD\n", c.load_line(c.SAVE) + "\n"), out, values=REPLAYER_CONFIG))
	finally:
		helper.remove()
		renders = os.path.join(demos, "renders")
		if os.path.isdir(renders):
			for name in os.listdir(renders):
				if name.endswith(".tga"):
					image = h.load_image(os.path.join(renders, name)) if name.endswith("_000005.tga") else None
					if image:
						h.write_png(image, os.path.join(out, name[:-4] + ".png"))
					os.remove(os.path.join(renders, name))
					continue
				shutil.move(os.path.join(renders, name), os.path.join(out, name))
		for name in ("projects", "campaths", "renders"):
			shutil.rmtree(os.path.join(demos, name), ignore_errors=True)
		for name in os.listdir(demos):
			if name in (BROKEN + ".srdm", "fx_route.srdm") or name.startswith("srm_demos_keys"):
				os.remove(os.path.join(demos, name))
	return checks
