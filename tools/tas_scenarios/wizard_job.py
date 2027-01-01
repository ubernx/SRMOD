"""A start that loads a game, through the wizard: the job page in the level (Task 6 of plan 3, fix
round 1; spec 10.3, 10.4, P5, P8).

In the main menu: "tas_editor", New; type level, level l05_bar, start arrival 0 (the southern
arrival), the base game tasdev_bar_south, the name wizard_job; Create. The browser is stopped, the
job loads the base game and changes the level, the browser shows its job page over the level (the
HUD's holder) with Accept enabled once the job waits for acceptance. Accept is pressed through the
browser; the page shows "done". Esc on the finished page goes the way Back goes: the list is shown in
the main menu over the level (holder menu), not over the running level, and lists wizard_job as ready.
The user's saves keep their files (the job puts the autosave stand-in back).

Task 15 fix 1: on the acceptance page a relative mouse move through the real-input path moves the
cursor; the done page draws the cursor. A second start at 1024x768 (project wizard_job2) accepts by a
real Enter after the console was opened and closed, takes the screenshot job_accept_768, and leaves
the done page by a real click on Back.

Task 22 (F2-I3): before Create, the base game's value is clicked ("value base": the running game, a
new game, the picker): the picker of an arrival's base game lists the user's save cnpptower, which is
not on the Bar, and its status line does not promise a copy; with the start by coordinates the base
picker lists only saves on l05_bar.
"""
import os
import re

NAME = "wizard_job"
ORDER = 165

TEST = """@log wizard_job begin
@timeout 400
@wait_menu
tas_editor
@wait browser list
tas_editor_browser key right
tas_editor_browser key right
@log wizard_job other_level
tas_editor_browser dump
tas_editor_browser button new
@wait browser new
tas_editor_browser field type level
tas_editor_browser field level l05_bar
tas_editor_browser field start arrival
tas_editor_browser field arrival 0
tas_editor_browser value base
tas_editor_browser value base
@wait browser saves
@log wizard_job arrival_base
tas_editor_browser dump
tas_editor_browser key esc
@wait browser new
tas_editor_browser field start coords
tas_editor_browser value base
@wait browser saves
@log wizard_job coords_base
tas_editor_browser dump
tas_editor_browser key esc
@wait browser new
tas_editor_browser field start arrival
tas_editor_browser field arrival 0
tas_editor_browser field base tasdev_bar_south
tas_editor_browser field name wizard_job
@wait_ms 600
tas_editor_browser button create
@wait editor job_accept
@wait browser job
@wait_frames 10
@log wizard_job waiting
tas_editor_browser dump
tas_editor_ui screenshot job_accept_720
@wait_frames 5
tas_editor_browser console
@wait_frames 5
tas_editor_browser input point accept
tas_editor_browser input move 12 9
@log wizard_job moved
tas_editor_browser input point accept
tas_editor_browser input click
@wait_frames 20
@log wizard_job real click
tas_editor_browser dump
tas_editor_browser button accept
@wait editor job_done
@wait_frames 20
@log wizard_job done
tas_editor_browser dump
tas_editor_browser key esc
@wait browser list
@wait_frames 10
@log wizard_job back
tas_editor_browser dump
tas_editor_browser key esc
@wait browser closed
disconnect
@wait_menu
@log wizard_job end
@flush
quit
"""

TEST2 = """@log wizard_job begin
@timeout 400
@wait_menu
tas_editor
@wait browser list
tas_editor_browser button new
@wait browser new
tas_editor_browser field type level
tas_editor_browser field level l05_bar
tas_editor_browser field start arrival
tas_editor_browser field arrival 0
tas_editor_browser field base tasdev_bar_south
tas_editor_browser field name wizard_job2
@wait_ms 600
tas_editor_browser button create
@wait editor job_accept
@wait browser job
@wait_frames 10
tas_editor_ui screenshot job_accept_768
@wait_frames 5
tas_editor_browser console
@wait_frames 5
tas_editor_browser input key enter
@wait editor job_done
@wait_frames 20
@log wizard_job2 done
tas_editor_browser dump
tas_editor_browser input point back
tas_editor_browser input click
@wait browser list
@log wizard_job2 back
tas_editor_browser dump
@log wizard_job end
@flush
quit
"""

OTHER = """; wizard_job (tools/tas_scenarios/wizard_job.py): a level script on another level, so that the list can be filtered to it.

[script_stats]
script_type = level
level_name = l01_escape
start_zone = zone(0, 0, 0 | 1, 1, 1, 0, 0)

[script_event]
waitPH(10)
"""

POINT = re.compile(r"^\[tas_editor\] browser input point accept ([-0-9]+) ([-0-9]+)$")
MOVE = re.compile(r"^\[tas_editor\] browser input move 12 9 cursor ([-0-9]+) ([-0-9]+)$")


def run(h, options):
	c = h.scenario_helper("job_common")
	b = h.scenario_helper("browser_common")
	# A picture left by an interrupted earlier run must not pass for one of this run.
	for size in ("720", "768"):
		h.remove_file(os.path.join(h.screenshots_dir(), "tas_test_job_accept_%s.tga" % size))
	c.ensure_user_save(h, c.autosave_name())
	c.project_files(h, "wizard_job")
	b.install_appdata_script(h, "tas_test_wj_other.ltx", OTHER)
	c.project_files(h, "wizard_job2")
	h.install_test(NAME, TEST)
	config = dict(c.OVERRIDES)
	config["srm_speedometer"] = "1"     # Task 15: the mod's overlay is on, and not drawn over the browser
	h.write_config(config, NAME)
	before = c.user_files(h)
	result = h.run_game(timeout_s=420)
	after = c.user_files(h)
	for line in result.lines("[tas_editor]"):
		if "browser" in line or "job" in line or "created" in line or line.startswith("[tas_editor] error"):
			h.note(line)
	problem = h.run_problem(result)
	checks = []

	def add(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, problem or why)))

	def sec(name):
		return b.section(result.log_lines, "wizard_job " + name)

	# Task 22 (F2-I3): the base game of an arrival is any of the user's saves (cnpptower is not on the
	# Bar); the base of a start by coordinates stands on the wizard's level.
	arrival_rows = b.rows(sec("arrival_base"))
	coords_rows = b.rows(sec("coords_base"))
	arrival_status = b.status(sec("arrival_base"))
	add(not problem and any(r[0] == "cnpptower" and r[1] != "l05_bar" and r[4] == "0" for r in arrival_rows)
		and bool(coords_rows) and not any(r[0] == "cnpptower" for r in coords_rows)
		and all(r[1] in ("l05_bar", "-") for r in coords_rows)
		and arrival_status is not None and "own copy" not in arrival_status,
		"the base picker of an arrival lists a save on another level, the one of a start by coordinates does not",
		([r[:2] for r in arrival_rows], [r[:2] for r in coords_rows], arrival_status))
	waiting = sec("waiting")
	page = b.page(waiting)
	buttons = b.buttons(waiting)
	steps = [r[0] for r in b.rows(waiting)]
	add(not problem and page is not None and page[:3] == ("job", "hud", "1") and buttons.get("primary", ("", "0")) == ("Accept", "1")
		and any(s.startswith("waiting for acceptance") for s in steps),
		"the job page over the level waits for acceptance with Accept enabled", (page, buttons, steps))
	# Task 15 (P10, P13): the numbers to judge, one fact per line; the cursor is drawn, the overlays are not.
	info = [l[len("[tas_editor] browser info "):] for l in waiting if l.startswith("[tas_editor] browser info ")]
	facts = [i.split(" ", 1)[1] if " " in i else "" for i in info]
	wanted = ("Requested point: ", "Settled at: ", "Yaw: ", "Moved: ")
	screen = [l for l in waiting if l.startswith("[tas_editor] browser screen ")]
	add(not problem and len(facts) == 4 and all(f.startswith(w) for f, w in zip(facts, wanted))
		and screen == ["[tas_editor] browser screen cursor=1 overlays_hidden=1"],
		"the acceptance page shows the requested point, the settled point, the yaw and the distance on lines of their own, with the cursor and without the overlays",
		(facts, screen))
	# Task 15 fix 1: a relative move through the real-input path moves the cursor on the acceptance page.
	log = result.lines("[tas_editor]")
	points = [m for m in (POINT.match(l) for l in log) if m]
	moves = [m for m in (MOVE.match(l) for l in log) if m]
	moved = bool(points) and bool(moves) and int(moves[0].group(1)) > int(points[0].group(1)) and int(moves[0].group(2)) > int(points[0].group(2))
	add(not problem and moved, "a real mouse move moves the cursor on the acceptance page",
		([p.group(0) for p in points], [m.group(0) for m in moves]))
	# The console opened and closed on that page, then Accept clicked through the real-input path.
	clicked = [i for i, l in enumerate(log) if l == "[tas_editor] browser input click"]
	accepted = [i for i, l in enumerate(log) if l == "[tas_editor] job accepted"]
	dropped = [l for l in log if l.startswith("[tas_editor] browser input dropped")]
	add(not problem and "[tas_editor] browser console shown and hidden" in log and len(clicked) == 1 and len(accepted) == 1
		and accepted[0] > clicked[0] and not dropped and "[tas_editor] browser button accept is disabled" in log,
		"after the console was opened and closed on the acceptance page, a real click on Accept accepts", (clicked, accepted, dropped))
	shot = os.path.join(h.screenshots_dir(), "tas_test_job_accept_720.tga")
	image = h.load_image(shot)
	if image:
		h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "job_accept_720.png"))
		h.remove_file(shot)
	add(image is not None, "screenshot job_accept_720", "none")
	done = sec("done")
	steps = [r[0] for r in b.rows(done)]
	buttons = b.buttons(done)
	screen = [l for l in done if l.startswith("[tas_editor] browser screen ")]
	add(not problem and steps[-1:] == ["done"] and buttons.get("primary", ("", "1")) == ("Accept", "0") and buttons.get("back", ("", "0"))[1] == "1"
		and screen[:1] and screen[0].startswith("[tas_editor] browser screen cursor=1 "),
		"Accept finishes the job: the page shows done with the cursor, Back is enabled", (steps, buttons, screen))
	back = sec("back")
	page = b.page(back)
	listed = {r[0]: r for r in b.rows(back)}
	add(not problem and page is not None and page[:3] == ("list", "menu", "1") and "wizard_job" in listed
		and listed["wizard_job"][2].startswith("ready"),
		"Esc on the finished job page returns to the list in the main menu, wizard_job is ready", (page, listed.get("wizard_job")))
	# Task 15 (P23): one node is "1 node"; the selector names the level as the rows do (l05_bar, not its key).
	info1 = [l for l in back if l.startswith("[tas_editor] browser info 1 ")]
	selector = [l for l in back if l.startswith("[tas_editor] browser selector ")]
	add(not problem and info1 == ["[tas_editor] browser info 1 1 node, level script"] and selector == ["[tas_editor] browser selector < level: l05_bar >"],
		"the info says 1 node and the selector names the level l05_bar", (info1, selector))
	# Task 28 (Q11): the list was filtered to another level before the wizard; after the job the selector
	# goes to the new project's level and the project is listed and selected.
	other = sec("other_level")
	other_selector = [l for l in other if l.startswith("[tas_editor] browser selector ")]
	add(not problem and other_selector and other_selector[0] != "[tas_editor] browser selector < level: all levels >" and "l05_bar" not in other_selector[0]
		and listed.get("wizard_job", ("",) * 6)[5] == "1",
		"after the job the list shows the new project, selected, with the selector on its level", (other_selector, listed.get("wizard_job")))
	script = os.path.join(h.APPDATA, "tas_scripts", "wizard_job.ltx")
	add(os.path.isfile(script) and c.project_status(result, "wizard_job") in (None, "ready"),
		"the script was written", script)
	changes = c.untouched(before, after)
	add(not changes, "user's saves untouched", changes)

	# Task 15 fix 1: the second start, at 1024x768: a real Enter accepts, a real click on Back leaves.
	h.install_test(NAME, TEST2)
	h.write_config(config, NAME, video_mode="1024x768")
	before = c.user_files(h)
	result = h.run_game(timeout_s=420)
	after = c.user_files(h)
	for line in result.lines("[tas_editor]"):
		if "browser" in line or "job" in line or line.startswith("[tas_editor] error"):
			h.note("768: " + line)
	problem = h.run_problem(result)
	log = result.lines("[tas_editor]")
	entered = [i for i, l in enumerate(log) if l == "[tas_editor] browser input key enter"]
	accepted = [i for i, l in enumerate(log) if l == "[tas_editor] job accepted"]
	dropped = [l for l in log if l.startswith("[tas_editor] browser input dropped")]
	add(not problem and "[tas_editor] browser console shown and hidden" in log and len(entered) == 1 and len(accepted) == 1
		and accepted[0] > entered[0] and not dropped,
		"after the console was opened and closed on the acceptance page, a real Enter accepts", (entered, accepted, dropped))
	shot = os.path.join(h.screenshots_dir(), "tas_test_job_accept_768.tga")
	image = h.load_image(shot)
	if image:
		h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "job_accept_768.png"))
		h.remove_file(shot)
	add(image is not None, "screenshot job_accept_768", "none")
	done = b.section(result.log_lines, "wizard_job2 done")
	screen = [l for l in done if l.startswith("[tas_editor] browser screen ")]
	page = b.page(b.section(result.log_lines, "wizard_job2 back"))
	add(not problem and screen[:1] and screen[0].startswith("[tas_editor] browser screen cursor=1 ") and page is not None and page[:3] == ("list", "menu", "1"),
		"the done page draws the cursor and a real click on Back returns to the list", (screen, page))
	changes = c.untouched(before, after)
	add(not changes, "768: user's saves untouched", changes)
	return checks
