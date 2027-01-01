"""The project browser (Task 6 of plan 3, spec 10.4, G1, G2, P8, P11).

Two projects in the private application-data script root: tas_test_base (tools/tas_tests/scripts,
the default script with the save tas_test_base, the harness's copy of cnpptower) and
tas_test_browser_nosave (the same script without save_name). Two game starts:
- 1280 by 720: "tas_editor" in the main menu; "tas_editor_browser dump" lists both projects with
  their statuses; the row without a save offers "Assign save"; select tas_test_base, Enter opens the
  session (Edit); "tas_editor_close" returns to the browser with the session's level loaded; Esc
  leaves the browser and disconnects that level, so the main menu has no game. Then screenshots of
  the list, the wizard and the stock spawn dialog (key S in the main menu, sent with "menukey s").
- 1024 by 768: the same three screenshots.
Task 13: two scripts of the config folder with an override of the same key (tas_test_browser_ovr_old,
whose override is an hour older than the file it hides, and tas_test_browser_ovr, whose override is
newer; file times set by the harness): the status column says ", override" and, for the older one,
", override, older" (warning colour), the first info line names the hidden file, the status line says
"older than the file it hides: <path>", and a first Delete asks and says that the file of the config
folder stays. The two screenshots of the list show the older one selected. Fix round 1: Delete twice on
tas_test_browser_ovr, whose override and hidden file name the save tas_test_bl_ovr: the override is
gone, the config-folder file is listed again (ready), its bytes unchanged, and the save is kept.
Checks: "browser lists projects", "enter opens", "exit returns to the browser", "esc leaves and
disconnects", and one check per screenshot that it was written (they are kept as PNG files in
intermediate/tas_tests/screenshots/ for looking at them).
"""
import hashlib
import os
import time

NAME = "browser_list"
ORDER = 160
OVR_SAVE = "tas_test_bl_ovr"

NOSAVE = """; browser_list (tools/tas_scenarios/browser_list.py): a project without a save.

[script_stats]
script_type = default

[script_event]
waitPH(10)
"""

SHOTS = """tas_editor
@wait browser list
tas_editor_browser select tas_test_browser_ovr_old
@wait_frames 20
tas_editor_ui screenshot browser_list_{size}
@log browser_list stock {size}
tas_editor_browser dump
tas_editor_browser fits 2 read only syntax, active +1
tas_editor_browser fits 2 start mismatch, active +1
tas_editor_browser fits 1 extended
tas_editor_browser fits 3 30 Nov
tas_editor_browser infoline Not active, from its start now start: tas_test_bar_alpha, tas_test_bar_beta, tas_test_bar_gamma, which Make active switches off
tas_editor_browser dump
tas_editor_browser infoline Also starts with it: bar, bar_copy
tas_editor_browser dump
tas_editor_browser menukey s
@wait_frames 20
@log browser_list menukey {size}
tas_editor_browser dump
tas_editor_browser button new
@wait browser new
@wait_frames 20
tas_editor_ui screenshot browser_wizard_{size}
tas_editor_browser key esc
tas_editor_browser key esc
@wait browser closed
@wait_frames 10
tas_editor_browser menukey s
@wait_frames 30
tas_editor_ui screenshot spawn_{size}
@wait_frames 10
"""

MAIN = """@log browser_list begin
@timeout 300
@wait_menu
tas_editor
@wait browser list
@log browser_list first dump
tas_editor_browser dump
tas_editor_browser select tas_test_browser_ovr_old
@log browser_list override dump
tas_editor_browser dump
tas_editor_browser key delete
@log browser_list override delete
tas_editor_browser dump
tas_editor_browser select tas_test_browser_ovr
@log browser_list override fresh dump
tas_editor_browser dump
tas_editor_browser key delete
@wait_ms 600
tas_editor_browser key delete
@log browser_list override deleted
tas_editor_browser dump
tas_editor_browser select tas_test_browser_nosave
@log browser_list nosave dump
tas_editor_browser dump
tas_editor_browser select tas_test_base
tas_editor_browser key enter
@wait editor edit
tas_editor_dump
@log browser_list close
tas_editor_close
@wait browser list
@wait_frames 20
@log browser_list returned dump
tas_editor_browser dump
tas_editor_ui screenshot browser_level_720
tas_editor_browser key esc
@wait browser closed
@wait_menu
@wait_frames 60
@log browser_list after esc
tas_editor_browser dump
""" + SHOTS.format(size="720") + """@log browser_list end
@flush
quit
"""

THIRD = """@log browser_list third begin
@timeout 200
@wait_menu
""" + SHOTS.format(size="1080") + """@log browser_list third end
@flush
quit
"""

SECOND = """@log browser_list second begin
@timeout 200
@wait_menu
""" + SHOTS.format(size="768") + """@log browser_list second end
@flush
quit
"""


def shot_checks(h, result, size, checks):
	for name in ("browser_list", "browser_wizard", "spawn"):
		shot = "%s_%s" % (name, size)
		path = os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot)
		image = h.load_image(path)
		if image:
			h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % shot))
			h.remove_file(path)
		checks.append((image is not None, "screenshot %s%s" % (shot, " (%dx%d)" % (image["width"], image["height"]) if image else ": none")))


def stock_checks(c, result, size, checks, problem):
	"""The stock main-menu dialog is stopped while the browser is shown, and a key of the stock menu
	(S opens the spawn dialog) reaches the browser, not the stock menu: the browser stays the receiver."""
	first = c.section(result.log_lines, "browser_list stock %s" % size)
	after = c.section(result.log_lines, "browser_list menukey %s" % size)
	text = "stock main-menu dialog stopped (%s)" % size
	ok = not problem and c.stock_shown(first) == "0" and bool(result.lines("[tas_editor] browser stock dialog ")) \
		and any(l.endswith(" is stopped") for l in result.lines("[tas_editor] browser stock dialog "))
	checks.append((ok, text if ok else "%s: %s" % (text, problem or (c.stock_shown(first), result.lines("[tas_editor] browser stock dialog ")))))
	page = c.page(after)
	text = "menukey s with the browser open opens no spawn dialog (%s)" % size
	ok = not problem and page is not None and page[0] == "list" and c.stock_shown(after) == "0"
	checks.append((ok, text if ok else "%s: %s" % (text, problem or after)))


def fits_checks(c, result, size, checks, problem):
	"""Task 15: the longest status words with the mark fit the status column uncut; the narrower type and
	date columns still fit their longest texts."""
	lines = [l for l in c.section(result.log_lines, "browser_list stock %s" % size) if l.startswith("[tas_editor] browser fits ")]
	text = "the mark beside start mismatch and read only syntax fits, and the type and date columns still fit theirs (%s)" % size
	ok = not problem and len(lines) == 4 and all(l.startswith("[tas_editor] browser fits %d 1 " % column) for l, column in zip(lines, (2, 2, 1, 3)))
	checks.append((ok, text if ok else "%s: %s" % (text, problem or lines)))


LONG_INFO = "Not active, from its start now start: tas_test_bar_alpha, tas_test_bar_beta, tas_test_bar_gamma, which Make active switches off"
SHORT_INFO = "Also starts with it: bar, bar_copy"


def info_line_checks(c, result, size, checks, problem):
	"""R3 of play test 3: the fourth info line is cut with the ellipsis where it would run over the frame's
	right edge (the list's cells end the same way), and a line that fits is kept as it is, its names
	separated by a comma and a space."""
	lines = [l[len("[tas_editor] browser info 3 "):] for l in c.section(result.log_lines, "browser_list stock %s" % size) if l.startswith("[tas_editor] browser info 3 ")]
	text = "the fourth info line is cut with an ellipsis where it would run over the frame and kept where it fits (%s)" % size
	long_line, short_line = (lines[-2], lines[-1]) if len(lines) >= 2 else ("", "")
	ok = not problem and len(lines) >= 2 and long_line.startswith("Not active, from its start now start: tas_test_bar_alpha,") and long_line.endswith("..") \
		and len(long_line) < len(LONG_INFO) and short_line == SHORT_INFO
	checks.append((ok, text if ok else "%s: %s" % (text, problem or lines[-2:])))


def run(h, options):
	c = h.scenario_helper("browser_common")
	# A picture left by an interrupted earlier run must not pass for one of this run.
	for size in ("720", "768", "1080"):
		for name in ("browser_list", "browser_wizard", "spawn", "browser_level"):
			h.remove_file(os.path.join(h.screenshots_dir(), "tas_test_%s_%s.tga" % (name, size)))
	c.install_appdata_script(h, "tas_test_base.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	c.install_appdata_script(h, "tas_test_browser_nosave.ltx", NOSAVE)
	h.install_saves({"tas_test_base": "cnpptower"})
	base_text = h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	source = os.path.join(h.APPDATA, "tas_test_browser_ovr.source")
	if source not in h._added_files:
		h._added_files.append(source)
	h.write_text(source, base_text)
	# Fix round 1: tas_test_browser_ovr and its override name a save of their own, which only the
	# override and the file it hides name: the second Delete of the override keeps it.
	h.install_saves({OVR_SAVE: "cnpptower"})
	ovr_text = base_text.replace("save_name = tas_test_base", "save_name = " + OVR_SAVE)
	ovr_source = os.path.join(h.APPDATA, "tas_test_browser_ovr_new.source")
	if ovr_source not in h._added_files:
		h._added_files.append(ovr_source)
	h.write_text(ovr_source, ovr_text)
	h.install_scripts({"tas_test_browser_ovr_old.ltx": source, "tas_test_browser_ovr.ltx": ovr_source})
	ovr_hidden = os.path.join(h.game_config_dir(), "tas_test_browser_ovr.ltx")
	with open(ovr_hidden, "rb") as f:
		ovr_hidden_hash = hashlib.sha1(f.read()).hexdigest()
	now = time.time()
	for key, config_age, override_age in (("tas_test_browser_ovr_old", 0, 3600), ("tas_test_browser_ovr", 3600, 0)):
		override = c.install_appdata_script(h, key + ".ltx", ovr_text if key == "tas_test_browser_ovr" else base_text)
		os.utime(os.path.join(h.game_config_dir(), key + ".ltx"), (now - config_age, now - config_age))
		os.utime(override, (now - override_age, now - override_age))
	config = {
		"tas_replayer": "0",
		"tas_lockstep": "0",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_strafebot": "0",
	}
	checks = []
	h.install_test("browser_list", MAIN)
	h.write_config(config, "browser_list")
	result = h.run_game(300)
	for line in result.lines("[tas_editor] browser") + result.lines("[tas_editor] error") + result.lines("[tas_editor] session"):
		h.note(line)
	problem = h.run_problem(result)

	first = c.rows(c.section(result.log_lines, "browser_list first dump"))
	byname = {r[0]: r for r in first}
	text = "browser lists projects"
	nosave_buttons = [m.groups() for m in (c.BUTTON.match(l) for l in c.section(result.log_lines, "browser_list nosave dump")) if m]
	primary = [b for b in nosave_buttons if b[0] == "primary"]
	ok = (not problem and "tas_test_base" in byname and byname["tas_test_base"][2] == "ready"
		and "tas_test_browser_nosave" in byname and byname["tas_test_browser_nosave"][2] == "no save"
		and primary and primary[0][1] == "Assign save")
	checks.append((ok, "%s (%s)" % (text, "; ".join(" ".join(r[:3]) for r in first)) if ok else "%s: %s" % (text, problem or (first, primary))))

	# Task 13: an override is shown, and flagged when it is older than the file it hides.
	hidden = os.path.join(h.game_config_dir(), "tas_test_browser_ovr_old.ltx")
	old_section = c.section(result.log_lines, "browser_list override dump")
	fresh_section = c.section(result.log_lines, "browser_list override fresh dump")
	old_rows = {r[0]: r for r in c.rows(old_section)}
	info0 = [l for l in old_section if l.startswith("[tas_editor] browser info 0 ")]
	status = c.status(old_section)
	asked = c.status(c.section(result.log_lines, "browser_list override delete"))
	fresh_status = c.status(fresh_section)
	text = "an override is shown and flagged when it is older than the file it hides"
	ok = (not problem and old_rows.get("tas_test_browser_ovr_old", ("", "", "", ""))[2].endswith(", override, older")
		and old_rows.get("tas_test_browser_ovr", ("", "", "", ""))[2].endswith(", override")
		and len(info0) == 1 and info0[0].startswith("[tas_editor] browser info 0 Override of ") and info0[0].endswith("tas_test_browser_ovr_old.ltx")
		and status == "older than the file it hides: " + hidden
		and asked is not None and "override tas_test_browser_ovr_old" in asked and "stays and will be listed again" in asked
		and fresh_status is not None and not fresh_status.startswith("older than"))
	checks.append((ok, text if ok else "%s: %s" % (text, problem or (old_rows, info0, status, asked, fresh_status))))

	# Fix round 1: the second Delete on an override removes it; the file of the config folder is listed
	# again under that key, unchanged, and the save that it names too is kept.
	deleted_rows = {r[0]: r for r in c.rows(c.section(result.log_lines, "browser_list override deleted"))}
	with open(ovr_hidden, "rb") as f:
		hidden_kept = hashlib.sha1(f.read()).hexdigest() == ovr_hidden_hash
	row = deleted_rows.get("tas_test_browser_ovr", ("", "", "", ""))
	gone = not os.path.exists(os.path.join(h.APPDATA, "tas_scripts", "tas_test_browser_ovr.ltx"))
	save_kept = os.path.isfile(os.path.join(h.saves_dir(), OVR_SAVE + ".sav"))
	deleted = result.lines("[tas_editor] deleted tas_test_browser_ovr ")
	text = "the second Delete on an override lists the original again, unchanged, with its save"
	ok = (not problem and row[2] == "ready" and gone and hidden_kept and save_kept
		and deleted == ["[tas_editor] deleted tas_test_browser_ovr save=%s (kept)" % OVR_SAVE])
	checks.append((ok, text if ok else "%s: %s" % (text, problem or (row, gone, hidden_kept, save_kept, deleted))))

	# Task 15 (P13): the mod's overlays are not drawn while the browser is shown (the switch a session uses).
	screens = [l for l in c.section(result.log_lines, "browser_list first dump") if l.startswith("[tas_editor] browser screen ")]
	text = "the overlays are hidden and the cursor is drawn while the browser is shown"
	ok = not problem and screens == ["[tas_editor] browser screen cursor=1 overlays_hidden=1"]
	checks.append((ok, text if ok else "%s: %s" % (text, problem or screens)))
	closed = [l for l in c.section(result.log_lines, "browser_list after esc") if l.startswith("[tas_editor] browser screen ")]
	text = "the overlays come back when the browser closes"
	ok = not problem and len(closed) == 1 and closed[0].endswith(" overlays_hidden=0")
	checks.append((ok, text if ok else "%s: %s" % (text, problem or closed)))

	text = "enter opens"
	ok = not problem and any(l.startswith("[tas_editor] state=edit script=tas_test_base ") for l in result.log_lines)
	checks.append((ok, text if ok else "%s: %s" % (text, problem or result.lines("[tas_editor] state="))))

	returned = c.section(result.log_lines, "browser_list returned dump")
	page = c.page(returned)
	text = "exit returns to the browser"
	ok = (not problem and bool(result.lines("[tas_editor] session closed to the browser")) and page is not None
		and page[:3] == ("list", "menu", "1") and c.rows(returned))
	checks.append((ok, "%s (%s)" % (text, page) if ok else "%s: %s" % (text, problem or returned)))
	# The session's level is the running game's level (l12_stancia, key l12stancia): the selector starts there.
	text = "the level selector starts on the current level"
	ok = not problem and page is not None and page[3] == "l12stancia" and (c.page(c.section(result.log_lines, "browser_list first dump")) or ("", "", "", ""))[3] == "all"
	checks.append((ok, "%s (%s)" % (text, page[3]) if ok else "%s: %s" % (text, problem or (page, "no dump"))))
	# Task 15 (P23): the selector shows the level's name with its underscore, as the info lines write it.
	selector = [l for l in returned if l.startswith("[tas_editor] browser selector ")]
	text = "the level selector names the level as the rows do"
	ok = not problem and selector == ["[tas_editor] browser selector < level: l12_stancia >"]
	checks.append((ok, text if ok else "%s: %s" % (text, problem or selector)))

	after = [m.groups() for m in (c.CLOSED.match(l) for l in c.section(result.log_lines, "browser_list after esc")) if m]
	text = "esc leaves and disconnects"
	ok = not problem and after == [("0", "1")] and bool(result.lines("[tas_editor] browser closed: the session's level is left"))
	checks.append((ok, text if ok else "%s: %s" % (text, problem or after)))
	path = os.path.join(h.screenshots_dir(), "tas_test_browser_level_720.tga")
	image = h.load_image(path)
	if image:
		h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "browser_level_720.png"))
		h.remove_file(path)
	checks.append((image is not None, "screenshot browser_level_720" if image else "screenshot browser_level_720: none"))
	shot_checks(h, result, "720", checks)
	stock_checks(c, result, "720", checks, problem)
	fits_checks(c, result, "720", checks, problem)
	info_line_checks(c, result, "720", checks, problem)

	h.install_test("browser_list_second", SECOND)
	h.write_config(config, "browser_list_second", video_mode="1024x768")
	result = h.run_game(200)
	problem = h.run_problem(result)
	checks.append((not problem, "1024x768 run finished" if not problem else "1024x768 run: %s" % problem))
	shot_checks(h, result, "768", checks)
	stock_checks(c, result, "768", checks, problem)
	fits_checks(c, result, "768", checks, problem)
	info_line_checks(c, result, "768", checks, problem)

	# Task 15 (P24): the browser covers the whole screen at 1920 by 1080 as well (the screenshots are looked at).
	h.install_test("browser_list_third", THIRD)
	h.write_config(config, "browser_list_third", video_mode="1920x1080")
	result = h.run_game(200)
	problem = h.run_problem(result)
	checks.append((not problem, "1920x1080 run finished" if not problem else "1920x1080 run: %s" % problem))
	shot_checks(h, result, "1080", checks)
	stock_checks(c, result, "1080", checks, problem)
	fits_checks(c, result, "1080", checks, problem)
	info_line_checks(c, result, "1080", checks, problem)
	return checks
