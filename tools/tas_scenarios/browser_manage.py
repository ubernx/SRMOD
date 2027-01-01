"""Delete, rename, duplicate and assign a save in the browser, and the config-folder refusals (Task 6
of plan 3, fix round 1; spec 10.4, P10).

Four default scripts in the private application-data script root: tas_test_mg_a and tas_test_mg_b
name one save together (tas_test_mg_shared), tas_test_mg_c has a save of its own (tas_test_mg_solo),
tas_test_mg_nosave has none. In the main menu, through the browser:
- Delete on tas_test_mg_a: the first press only arms ("Press Delete again to remove tas_test_mg_a"),
  the second removes the script and keeps the shared save (the status line says so);
- Delete twice on tas_test_mg_c: the script and its own save are gone ("with its project save");
- F2 on tas_test_mg_b, a new name, Enter: the script has the new key and the file is renamed;
- Duplicate on it, a name, Enter: both scripts exist;
- Assign save on tas_test_mg_nosave (the picker, tasdev_bar_south, Choose): the script names a save;
- tas_test_mg_mm (task 13), a level script on l05_bar whose start zone is far below the level, on a
  copy of tasdev_bar_south: its row says "start mismatch" and the primary button "Fix start"; Enter
  opens it as it is and the session's warnings (tas_editor_dump) say "start mismatch: the autostart
  would not pick this script from its save"; back in the browser the primary button fixes the start
  (the row is "ready", the file's start_zone is a box around the save's actor);
- a script in the config folder without a save (tas_test_mg_cfg, installed by the harness: level l05_bar, the
  Bar start zone, no save_name, events waitPH(10)): Rename and Delete are greyed (Assign save is offered through
  its override), Delete and F2 give the reason in the status line, and tas_test_mg_cfg.ltx has the bytes it had;
  the user's saves are untouched. The other active level scripts of l05_bar in the config folder are switched
  off for the run by overrides in the private script root (h.hide_level_scripts).
Task 22 (F2-I1): tas_test_mg_mm is opened by two quick clicks on its row through the real-input path
("input point row", "input click" twice); at the end, with tas_test_mg_cfg selected, two quick clicks on the list's
scroll bar leave the list page as it is (the browser logs "double click outside the selected row").
Two more scripts without a save (tas_test_mg_x1, tas_test_mg_x2) keep the scroll bar after the deletes.
Task 22 (F2-I2): the press that confirms Delete counts only half a second after the question appeared:
every confirmation waits 600 ms; two presses of the Delete button in one frame on tas_test_mg_c only
ask, a press after the wait removes it; Delete and then Esc on tas_test_mg_x1 take the question back
("Nothing was deleted.") and the browser stays on its list.
Task 22, fix round 1: a click on the primary button counts only half a second after its caption or its
page changed, and a double click on the list only half a second after its page changed. Two quick clicks
on "Fix start" (tas_test_mg_mm) fix the start and open nothing; two quick clicks on "Assign save" of
tas_test_mg_wl (a level script on l05_bar whose save stands on cnpptower) show the picker, and two quick
clicks on the picker's selected row right after assign nothing. Another key (S) and a click on another
button (Duplicate) take the question of Delete back as Esc does; the scroll-bar double click is made at
the selected row's height.
"""
import hashlib
import os
import re
import stat

NAME = "browser_manage"
ORDER = 164

SCRIPT = """; browser_manage (tools/tas_scenarios/browser_manage.py): a project of the test.

[script_stats]
script_type = default
%s
[script_event]
waitPH(10)
"""

MISMATCH = """; browser_manage (tools/tas_scenarios/browser_manage.py): a level script whose start zone misses its save.

[script_stats]
script_type = level
level_name = l05_bar
start_zone = zone(0, -3000, 0 | 1, 1, 1, 0, 0)
save_name = tas_test_mg_bar

[script_event]
waitPH(10)
"""

CFG = "tas_test_mg_cfg"		# the config-folder script without a save
CFG_SCRIPT = """; browser_manage (tools/tas_scenarios/browser_manage.py): a config-folder level script without a save.

[script_stats]
script_type = level
level_name = l05_bar
start_zone = %s

[script_event]
waitPH(10)
"""

SECOND = """@log browser_manage_second begin
@timeout 120
@wait_menu
tas_editor
@wait browser list
tas_editor_browser select tas_test_mg_cfg
@log browser_manage_second config
tas_editor_browser dump
@wait_frames 10
tas_editor_ui screenshot mg_config_768
quit
"""

WRONG_LEVEL = """; browser_manage (tools/tas_scenarios/browser_manage.py): a level script whose save is on another level.

[script_stats]
script_type = level
level_name = l05_bar
start_zone = zone(0, 0, 0 | 1, 1, 1, 0, 0)
save_name = tas_test_mg_wl

[script_event]
waitPH(10)
"""

TEST ="""@log browser_manage begin
@timeout 240
@wait_menu
tas_editor
@wait browser list
tas_editor_browser select tas_test_mg_a
tas_editor_browser key delete
@log browser_manage armed
tas_editor_browser dump
@wait_ms 600
tas_editor_browser key delete
@log browser_manage deleted_a
tas_editor_browser dump
tas_editor_browser select tas_test_mg_c
@same_frame 2
tas_editor_browser button delete
tas_editor_browser button delete
@log browser_manage quick_c
tas_editor_browser dump
@wait_ms 600
tas_editor_browser button delete
@log browser_manage deleted_c
tas_editor_browser dump
tas_editor_browser select tas_test_mg_ro
tas_editor_browser key delete
@wait_ms 600
tas_editor_browser key delete
@log browser_manage deleted_ro
tas_editor_browser dump
tas_editor_browser select tas_test_mg_b
tas_editor_browser key f2
@log browser_manage rename_start
tas_editor_browser dump
tas_editor_browser field newname tas_test_mg_renamed
tas_editor_browser key enter
@log browser_manage renamed
tas_editor_browser dump
tas_editor_browser select tas_test_mg_renamed
tas_editor_browser button duplicate
@log browser_manage copy_field
tas_editor_browser dump
@wait_frames 10
tas_editor_ui screenshot mg_copy_field
tas_editor_browser field newname tas_test_mg_copy
tas_editor_browser key enter
@log browser_manage duplicated
tas_editor_browser dump
tas_editor_browser select tas_test_mg_nosave
@log browser_manage nosave
tas_editor_browser dump
@wait_ms 600
tas_editor_browser button primary
@wait browser saves
tas_editor_browser select tasdev_bar_south
@wait_ms 600
tas_editor_browser button choose
@wait browser list
@log browser_manage assigned
tas_editor_browser dump
tas_editor_browser select tas_test_mg_mm
@log browser_manage mismatch
tas_editor_browser dump
@wait_ms 600
tas_editor_browser input point row
tas_editor_browser input click
tas_editor_browser input click
@wait editor edit
@log browser_manage mm_open
tas_editor_dump
tas_editor_close
@wait browser list
tas_editor_browser select tas_test_mg_mm
@wait_ms 600
@log browser_manage mm_fix
tas_editor_browser input point primary
tas_editor_browser input click
tas_editor_browser input click
@wait_frames 5
@log browser_manage mm_fixed
tas_editor_browser dump
tas_editor_browser select tas_test_mg_wl
@wait_ms 600
@log browser_manage wl
tas_editor_browser input point primary
tas_editor_browser input click
tas_editor_browser input click
@wait browser saves
@log browser_manage wl_picker_open
tas_editor_browser dump
tas_editor_browser input point row
tas_editor_browser input click
tas_editor_browser input click
@wait_frames 5
@log browser_manage wl_picker
tas_editor_browser dump
tas_editor_browser key esc
@wait browser list
tas_editor_browser select tas_test_mg_cfg
@log browser_manage config
tas_editor_browser dump
@wait_frames 10
tas_editor_ui screenshot mg_config
tas_editor_browser key delete
@log browser_manage config_delete
tas_editor_browser dump
tas_editor_browser key f2
@log browser_manage config_rename
tas_editor_browser dump
tas_editor_browser select tas_test_mg_x1
tas_editor_browser key delete
tas_editor_browser key s
@wait_ms 600
tas_editor_browser key delete
@log browser_manage other_key
tas_editor_browser dump
tas_editor_browser key esc
tas_editor_browser key delete
tas_editor_browser button duplicate
@wait_ms 600
tas_editor_browser button delete
@log browser_manage other_click
tas_editor_browser dump
tas_editor_browser key esc
tas_editor_browser key esc
tas_editor_browser select tas_test_mg_x1
tas_editor_browser key delete
tas_editor_browser key esc
@log browser_manage esc
tas_editor_browser dump
tas_editor_browser select tas_test_mg_cfg
tas_editor_browser input point scrollrow
tas_editor_browser input click
tas_editor_browser input click
@wait_frames 5
@log browser_manage scroll
tas_editor_browser dump
tas_editor_browser select tas_test_mg_x1
@wait_ms 600
tas_editor_browser input point delete
tas_editor_browser input click
tas_editor_browser input click
@log browser_manage mouse_quick
tas_editor_browser dump
tas_editor_browser key esc
tas_editor_browser select tas_test_mg_x2
@wait_ms 600
tas_editor_browser input point delete
tas_editor_browser input click
@log browser_manage mouse_ask
tas_editor_browser dump
@wait_ms 600
tas_editor_browser input click
@log browser_manage mouse_deleted
tas_editor_browser dump
tas_editor_browser key esc
@wait browser closed
@log browser_manage end
@flush
quit
"""


def digest(path):
	with open(path, "rb") as handle:
		return hashlib.sha256(handle.read()).hexdigest()


def run(h, options):
	c = h.scenario_helper("job_common")
	b = h.scenario_helper("browser_common")
	b.install_appdata_script(h, "tas_test_mg_a.ltx", SCRIPT % "save_name = tas_test_mg_shared\n")
	b.install_appdata_script(h, "tas_test_mg_b.ltx", SCRIPT % "save_name = tas_test_mg_shared\n")
	b.install_appdata_script(h, "tas_test_mg_c.ltx", SCRIPT % "save_name = tas_test_mg_solo\n")
	b.install_appdata_script(h, "tas_test_mg_nosave.ltx", SCRIPT % "")
	b.install_appdata_script(h, "tas_test_mg_mm.ltx", MISMATCH)
	# Fix round 1: a level script whose project save stands on another level ("Assign save").
	b.install_appdata_script(h, "tas_test_mg_wl.ltx", WRONG_LEVEL)
	# Task 22: two more rows, so that the list still has its scroll bar after the deletes.
	b.install_appdata_script(h, "tas_test_mg_x1.ltx", SCRIPT % "")
	b.install_appdata_script(h, "tas_test_mg_x2.ltx", SCRIPT % "")
	# Task 15: a script whose recovery copy is read-only: Delete removes the script, fails on the copy.
	ro_script = b.install_appdata_script(h, "tas_test_mg_ro.ltx", SCRIPT % "")
	ro_copy = ro_script + ".autosave"
	if os.path.exists(ro_copy):
		os.chmod(ro_copy, stat.S_IREAD | stat.S_IWRITE)
	if ro_copy not in h._added_files:
		h._added_files.append(ro_copy)
	h.write_text(ro_copy, SCRIPT % "")
	os.chmod(ro_copy, stat.S_IREAD)
	# A config-folder level script without a save (task 9: the harness's own, in place of a user's bar.ltx).
	cfg_source = os.path.join(h.OUT_DIR, "browser_manage", CFG + ".ltx")
	os.makedirs(os.path.dirname(cfg_source), exist_ok=True)
	h.write_text(cfg_source, CFG_SCRIPT % h.scenario_helper("bar_fixture").START_ZONE)
	h.install_scripts({CFG + ".ltx": cfg_source})
	h.hide_level_scripts("l05_bar")
	h.install_saves({"tas_test_mg_shared": "cnpptower", "tas_test_mg_solo": "cnpptower", "tas_test_mg_bar": "tasdev_bar_south", "tas_test_mg_wl": "cnpptower"})
	wl_save = os.path.join(h.saves_dir(), "tas_test_mg_wl.sav")
	wl_before = digest(wl_save) if os.path.isfile(wl_save) else None
	# What the test makes is removed by cleanup(): the renamed and the copied script, the project saves
	# of the copy and of the script that gets a save assigned.
	for name in ("tas_test_mg_renamed", "tas_test_mg_copy"):
		c.project_files(h, name)
	for extension in (".sav", ".dds"):
		path = os.path.join(h.saves_dir(), "tas_tas_test_mg_nosave" + extension)
		if os.path.exists(path):
			os.remove(path)
		h._added_files.append(path)
	h.install_test(NAME, TEST)
	h.write_config({"tas_replayer": "0", "tas_replayer_level_scripts": "0"}, NAME)
	cfg = os.path.join(h.game_config_dir(), CFG + ".ltx")
	cfg_before = digest(cfg) if os.path.isfile(cfg) else None
	before = c.user_files(h)
	try:
		result = h.run_game(240)
	finally:
		# The read-only test copy is made writable again also after a timeout or an exception, so that
		# the clean-up can remove it.
		if os.path.exists(ro_copy):
			os.chmod(ro_copy, stat.S_IREAD | stat.S_IWRITE)
	after = c.user_files(h)
	for line in result.lines("[tas_editor] browser") + result.lines("[tas_editor] error"):
		h.note(line)
	problem = h.run_problem(result)
	scripts = os.path.join(h.APPDATA, "tas_scripts")
	saves = h.saves_dir()
	checks = []

	def sec(name):
		return b.section(result.log_lines, "browser_manage " + name)

	def names(name):
		return [r[0] for r in b.rows(sec(name))]

	def add(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, problem or why)))

	status = b.status(sec("armed"))
	add(not problem and status == "Press Delete again to remove tas_test_mg_a" and "tas_test_mg_a" in names("armed")
		and len(result.lines("[tas_editor] deleted tas_test_mg_a ")) == 1,
		"the first Delete only asks", (status, names("armed")))
	status = b.status(sec("deleted_a"))
	add(not problem and "tas_test_mg_a" not in names("deleted_a") and not os.path.isfile(os.path.join(scripts, "tas_test_mg_a.ltx"))
		and status is not None and "was kept" in status and "tas_test_mg_shared" in status
		and os.path.isfile(os.path.join(saves, "tas_test_mg_shared.sav")),
		"the second Delete removes the script and keeps a save another script names", status)
	log = result.log_lines
	# Task 22 (F2-I2): the confirming press counts only half a second after the question appeared.
	status = b.status(sec("quick_c"))
	quick_at = log.index("[tas_test] browser_manage quick_c") if "[tas_test] browser_manage quick_c" in log else -1
	deleted_at = [i for i, l in enumerate(log) if l == "[tas_editor] browser deleted tas_test_mg_c"]
	add(not problem and "tas_test_mg_c" in names("quick_c") and status == "Press Delete again to remove tas_test_mg_c"
		and quick_at >= 0 and len(deleted_at) == 1 and deleted_at[0] > quick_at,
		"two presses of Delete in one frame only ask, a press after the wait removes", (status, names("quick_c"), quick_at, deleted_at))
	status = b.status(sec("esc"))
	esc_page = b.page(sec("esc"))
	add(not problem and esc_page is not None and esc_page[0] == "list" and "tas_test_mg_x1" in names("esc")
		and status == "Nothing was deleted." and os.path.isfile(os.path.join(scripts, "tas_test_mg_x1.ltx")),
		"Esc takes the question of Delete back and the browser stays", (esc_page, status))
	status = b.status(sec("deleted_ro"))
	kept_copy = [l for l in result.lines("[tas_editor]") if l.startswith("[tas_editor] recovery copy kept ") and "tas_test_mg_ro" in l]
	add(not problem and "tas_test_mg_ro" not in names("deleted_ro") and not os.path.isfile(ro_script)
		and status is not None and "its recovery copy was not" in status and len(kept_copy) == 1,
		"a Delete that fails on a recovery copy lists no row of the deleted script and logs the copy", (names("deleted_ro"), status, kept_copy))
	status = b.status(sec("deleted_c"))
	add(not problem and "tas_test_mg_c" not in names("deleted_c") and status is not None and "with its project save" in status
		and not os.path.isfile(os.path.join(saves, "tas_test_mg_solo.sav")) and not os.path.isfile(os.path.join(scripts, "tas_test_mg_c.ltx")),
		"Delete removes a script with its own project save", status)
	add(not problem and "[tas_editor] browser field newname value=tas_test_mg_b" in sec("rename_start"),
		"F2 asks for the new name, starting with the old one", sec("rename_start")[-8:])
	listed = names("renamed")
	add(not problem and "tas_test_mg_renamed" in listed and "tas_test_mg_b" not in listed
		and os.path.isfile(os.path.join(scripts, "tas_test_mg_renamed.ltx")) and not os.path.isfile(os.path.join(scripts, "tas_test_mg_b.ltx")),
		"Enter on the name renames the script and its file", listed)
	listed = names("duplicated")
	add(not problem and "tas_test_mg_copy" in listed and "tas_test_mg_renamed" in listed
		and os.path.isfile(os.path.join(scripts, "tas_test_mg_copy.ltx")),
		"Duplicate makes a copy and keeps the original", listed)
	rows = {r[0]: r for r in b.rows(sec("nosave"))}
	before_status = rows.get("tas_test_mg_nosave", ("", "", ""))[2]
	rows = {r[0]: r for r in b.rows(sec("assigned"))}
	after_status = rows.get("tas_test_mg_nosave", ("", "", ""))[2]
	script = os.path.join(scripts, "tas_test_mg_nosave.ltx")
	text = open(script).read() if os.path.isfile(script) else ""
	add(not problem and before_status == "no save" and after_status != "no save" and "save_name" in text,
		"Assign save gives a script without a save one", (before_status, after_status, text[-120:]))
	# Task 13: one click fixes a start mismatch, and the session warns about it.
	mm_rows = {r[0]: r for r in b.rows(sec("mismatch"))}
	mm_buttons = b.buttons(sec("mismatch"))
	warned = [l for l in sec("mm_open") if l == "[tas_editor] warning: start mismatch: the autostart would not pick this script from its save"]
	fixed_rows = {r[0]: r for r in b.rows(sec("mm_fixed"))}
	fixed_buttons = b.buttons(sec("mm_fixed"))
	mm_text = open(os.path.join(scripts, "tas_test_mg_mm.ltx")).read() if os.path.isfile(os.path.join(scripts, "tas_test_mg_mm.ltx")) else ""
	add(not problem and mm_rows.get("tas_test_mg_mm", ("", "", ""))[2].startswith("start mismatch")
		and mm_buttons.get("primary", ("", "0"))[0] == "Fix start" and mm_buttons.get("primary", ("", "0"))[1] == "1",
		"a start mismatch offers Fix start", (mm_rows.get("tas_test_mg_mm"), mm_buttons.get("primary")))
	add(not problem and len(warned) == 1, "the session warns of a start mismatch", sec("mm_open")[-12:])
	# Task 22 (F2-I1): a double click acts only on the selected row under the pointer.
	def between(first, last):
		marks = [i for i, l in enumerate(log) if l in ("[tas_test] browser_manage " + first, "[tas_test] browser_manage " + last)]
		return log[marks[0]:marks[-1]] if len(marks) == 2 else []
	row_part = between("mismatch", "mm_open")
	clicks = [i for i, l in enumerate(row_part) if l == "[tas_editor] browser input click"]
	opens = [i for i, l in enumerate(row_part) if l == "[tas_editor] browser opens tas_test_mg_mm"]
	add(not problem and any(l.startswith("[tas_editor] browser input point row ") for l in row_part) and len(clicks) == 2
		and len(opens) == 1 and opens[0] > clicks[1],
		"two quick clicks on the selected row open it", row_part[-12:])
	# Fix round 1: the second press of a double click on the primary button acts on nothing new.
	fix_part = between("mm_fix", "mm_fixed")
	fix_clicks = [l for l in fix_part if l == "[tas_editor] browser input click"]
	add(not problem and any(l.startswith("[tas_editor] browser input point primary ") for l in fix_part) and len(fix_clicks) == 2
		and "[tas_editor] browser fixed start tas_test_mg_mm" in fix_part
		and not [l for l in fix_part if l.startswith("[tas_editor] browser opens ") or l.startswith("[tas_editor] browser activated ")]
		and (b.page(sec("mm_fixed")) or ("",))[0] == "list",
		"two quick clicks on Fix start fix the start and open nothing", fix_part[-10:])
	wl_part = between("wl", "wl_picker")
	wl_page = b.page(sec("wl_picker"))
	wl_after = digest(wl_save) if os.path.isfile(wl_save) else None
	add(not problem and len([l for l in wl_part if l == "[tas_editor] browser input click"]) == 4
		and any(l.startswith("[tas_editor] browser input point row ") for l in wl_part)
		and wl_page is not None and wl_page[0] == "saves"
		and not [l for l in wl_part if l.startswith("[tas_editor] browser assigned ")],
		"two quick clicks on Assign save show the picker, two quick clicks on its row assign nothing", (wl_page, wl_part[-10:]))
	add(not problem and wl_before is not None and wl_after == wl_before
		and not [l for l in result.lines("[tas_editor] browser assigned ") if l.endswith(" to tas_test_mg_wl")],
		"the project save of a script on the wrong level is untouched", (wl_before, wl_after, result.lines("[tas_editor] browser assigned ")))
	# Any other action takes the question of Delete back: another key, a click on another button.
	for marker, what in (("other_key", "another key"), ("other_click", "a click on another button")):
		status = b.status(sec(marker))
		add(not problem and status == "Press Delete again to remove tas_test_mg_x1" and "tas_test_mg_x1" in names(marker)
			and os.path.isfile(os.path.join(scripts, "tas_test_mg_x1.ltx")),
			"%s takes the question of Delete back: the next Delete only asks" % what, status)
	scroll_part = between("esc", "scroll")
	scroll_page = b.page(sec("scroll"))
	add(not problem and any(l.startswith("[tas_editor] browser input point scrollrow ") for l in scroll_part)
		and "[tas_editor] browser double click outside the selected row" in scroll_part
		and not [l for l in scroll_part if l.startswith("[tas_editor] browser opens ")]
		and scroll_page is not None and scroll_page[0] == "list" and CFG in [r[0] for r in b.rows(sec("scroll")) if r[5] == "1"],
		"two quick clicks on the list's scroll bar leave the page as it is", (scroll_page, scroll_part[-8:]))
	# Task 28 (Q15, Q18): the name field leaves the last info line alone; the picker names the level as the
	# rows do; the first sentence of a config-folder row without a save comes with what it lacks.
	layout = [l for l in sec("copy_field") if l.startswith("[tas_editor] browser field layout ")]
	numbers = dict(re.findall(r"(\w+)=(-?\d+)", layout[0])) if layout else {}
	add(not problem and len(layout) == 1 and int(numbers.get("info_bottom", 0)) < int(numbers.get("frame_top", 0)) <= int(numbers.get("frame_bottom", 0)) - 20,
		"the name field lies below the last info line", (layout,))
	picker = b.status(sec("wl_picker_open"))
	add(not problem and picker is not None and picker.startswith("Your saves on l05_bar"),
		"the save picker names the level as the rows do", picker)
	config_status = b.status(sec("config"))
	add(not problem and config_status is not None and config_status.startswith("script '%s' has no save_name; its changes" % CFG + " of this config-folder file go to a copy of the same name in the editor's own folder"),
		"the row of a config-folder script without a save says what it lacks and that the editor keeps a copy", config_status)
	for shot_name in ("mg_copy_field", "mg_config"):
		shot = os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot_name)
		image = h.load_image(shot)
		if image:
			h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % shot_name))
			h.remove_file(shot)
		add(image is not None, "screenshot %s" % shot_name, "none")
	# Task 28 (Q5): a real mouse press on the Delete button keeps the question; the second click after the
	# half second removes the project, two quick clicks only ask.
	status = b.status(sec("mouse_quick"))
	add(not problem and status == "Press Delete again to remove tas_test_mg_x1" and "tas_test_mg_x1" in names("mouse_quick")
		and os.path.isfile(os.path.join(scripts, "tas_test_mg_x1.ltx")),
		"two quick mouse clicks on the Delete button only ask", (status, names("mouse_quick")))
	status = b.status(sec("mouse_ask"))
	add(not problem and status == "Press Delete again to remove tas_test_mg_x2" and "tas_test_mg_x2" in names("mouse_ask"),
		"a mouse click on the Delete button asks", (status, names("mouse_ask")))
	status = b.status(sec("mouse_deleted"))
	add(not problem and "tas_test_mg_x2" not in names("mouse_deleted") and not os.path.isfile(os.path.join(scripts, "tas_test_mg_x2.ltx"))
		and status is not None and "was removed" in status,
		"the second mouse click on the Delete button, after the half second, removes the project", (status, names("mouse_deleted")))
	add(not problem and fixed_rows.get("tas_test_mg_mm", ("", "", ""))[2].startswith("ready")
		and fixed_buttons.get("primary", ("", ""))[0] != "Fix start" and "-3000" not in mm_text
		and len(result.lines("[tas_editor] browser fixed start tas_test_mg_mm")) == 1,
		"Fix start moves the start zone and the row is ready", (fixed_rows.get("tas_test_mg_mm"), fixed_buttons.get("primary"), mm_text[-200:]))
	# Task 28 fix 1: the config row's longer status line at 1024 by 768 (the picture is looked at).
	h.install_test(NAME + "_second", SECOND)
	h.write_config({"tas_replayer": "0", "tas_replayer_level_scripts": "0"}, NAME + "_second", video_mode="1024x768")
	second = h.run_game(120)
	problem2 = h.run_problem(second)
	add(not problem2, "1024x768 run finished", problem2)
	status2 = b.status(b.section(second.log_lines, "browser_manage_second config"))
	add(not problem2 and status2 == config_status, "the config row says the same at 1024x768", (status2,))
	shot = os.path.join(h.screenshots_dir(), "tas_test_mg_config_768.tga")
	image = h.load_image(shot)
	if image:
		h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "mg_config_768.png"))
		h.remove_file(shot)
	add(image is not None, "screenshot mg_config_768", "none")
	buttons = b.buttons(sec("config"))
	add(not problem and buttons.get("rename", ("", "1"))[1] == "0" and buttons.get("delete", ("", "1"))[1] == "0"
		and buttons.get("primary", ("", "0")) == ("Assign save", "1") and buttons.get("duplicate", ("", "0"))[1] == "1",
		"a config-folder script: Assign save is offered, Rename and Delete are greyed, Duplicate stays", buttons)
	# Task 15 (P23): the refusal also says what the user can do.
	for marker, text, can in (("config_delete", "Delete", "remove the file there yourself"), ("config_rename", "F2", "Duplicate makes a copy")):
		status = b.status(sec(marker))
		add(not problem and status is not None and "config folder" in status and "never writes" in status and can in status,
			"%s on a config-folder script gives the reason and what can be done" % text, status)
	add(cfg_before is not None and os.path.isfile(cfg) and digest(cfg) == cfg_before and CFG in names("config_rename"),
		"%s.ltx of the config folder is untouched" % CFG, (cfg_before, digest(cfg) if os.path.isfile(cfg) else None))
	changes = c.untouched(before, after)
	add(not changes, "user's saves untouched", changes)
	return checks
