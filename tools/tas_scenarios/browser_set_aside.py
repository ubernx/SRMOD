"""The browser tells from the disk that a job set saves aside (fix round 1 of Task 21 of plan 3, the
controller's ruling on the review's second important finding).

A job's way back that finds a file under the user's name (after the job's end, or at a game start after
a killed job) moves it to "<name>.sav.tas_replaced[N]" instead of destroying it. Whether such a file lies
in the saves folder is read from the disk whenever the list is shown: the browser shows it on a line of
its own under the buttons (how many, the folder, rename to .sav to load it again or delete it), which a
row's status does not replace, and the line stays until no such file is left. The editor never renames
or deletes those files itself.

The scenario's own files (test names, made here and removed afterwards): the private saves folder gets
tas_test_bsa.sav.tas_replaced (a few bytes); the private script root gets two scripts without a save,
tas_test_bsa_a and tas_test_bsa_b, so that a key moves the selection and the status.

Two game starts, main menu only:
- 1024 by 768: "tas_editor", dump, Esc, "tas_editor" again, dump, the key Down, dump, a screenshot, Esc;
  then the harness removes the file (at the line "browser_set_aside remove") and "tas_editor", dump.
- 1280 by 720, the file made again: "tas_editor", a screenshot, quit.

Checks:
- "browser_set_aside the line is shown at two opens in a row and after a key": the three dumps of the
  first start each have "browser notice 1 save set aside by a job lies in <saves folder> ..." with
  "rename" and ".sav" in it, and the status line after the key is not that text.
- "browser_set_aside no line without such a file": the dump after the removal has no notice line.
- "browser_set_aside every game start logs the line": both starts log "[tas_editor] set aside: " with
  the same words as the browser.
- one check per screenshot that it was written (kept as PNG in intermediate/tas_tests/screenshots/).
"""
import os

NAME = "browser_set_aside"
ORDER = 146

SCRIPT = """; browser_set_aside (tools/tas_scenarios/browser_set_aside.py): a project without a save.

[script_stats]
script_type = default

[script_event]
waitPH(10)
"""

FIRST = """@log browser_set_aside begin
@timeout 120
@wait_menu
tas_editor
@wait browser list
@wait_frames 10
@log browser_set_aside open1
tas_editor_browser dump
tas_editor_browser key esc
@wait browser closed
@wait_frames 5
tas_editor
@wait browser list
@wait_frames 10
@log browser_set_aside open2
tas_editor_browser dump
tas_editor_browser key down
@wait_frames 5
@log browser_set_aside key
tas_editor_browser dump
@wait_frames 10
tas_editor_ui screenshot browser_set_aside_768
@wait_frames 10
tas_editor_browser key esc
@wait browser closed
@log browser_set_aside remove
@flush
@wait_ms 3000
tas_editor
@wait browser list
@wait_frames 10
@log browser_set_aside none
tas_editor_browser dump
@log browser_set_aside end
@flush
quit
"""

SECOND = """@log browser_set_aside second
@timeout 120
@wait_menu
tas_editor
@wait browser list
@wait_frames 20
tas_editor_ui screenshot browser_set_aside_720
@wait_frames 10
@log browser_set_aside second end
@flush
quit
"""

NOTICE = "[tas_editor] browser notice "
START_LINE = "[tas_editor] set aside: "


def keep_shot(h, shot, checks):
	path = os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot)
	image = h.load_image(path)
	if image:
		h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % shot))
		h.remove_file(path)
	checks.append((image is not None, "browser_set_aside screenshot %s%s" % (shot, " (%dx%d)" % (image["width"], image["height"]) if image else ": none")))


def run(h, options):
	c = h.scenario_helper("browser_common")
	folder = h.saves_dir()
	h.make_dirs(folder)
	kept = os.path.join(folder, "tas_test_bsa.sav.tas_replaced")
	if kept not in h._added_files:
		h._added_files.append(kept)
	for key in ("tas_test_bsa_a", "tas_test_bsa_b"):
		c.install_appdata_script(h, key + ".ltx", SCRIPT)
	others = [n for n in os.listdir(folder) if ".tas_replaced" in n.lower() and n.lower() != os.path.basename(kept)]
	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	if others:
		check(False, "browser_set_aside the private saves folder holds no other set-aside file", ", ".join(others))
		return checks
	with open(kept, "wb") as f:
		f.write(b"a save a job set aside")

	def remove_kept():
		if os.path.exists(kept):
			os.remove(kept)

	h.install_test(NAME, FIRST)
	h.write_config({}, NAME, video_mode="1024x768")
	first = h.run_game(timeout_s=150, on_line={"[tas_test] browser_set_aside remove": remove_kept})
	for line in first.lines("[tas_editor] browser notice") + first.lines(START_LINE):
		h.note(line)
	problem = h.run_problem(first)
	check(not problem, "browser_set_aside first start finished", problem)
	log = first.log_lines
	dumps = [c.section(log, "browser_set_aside " + marker) for marker in ("open1", "open2", "key")]
	notices = [[l[len(NOTICE):] for l in d if l.startswith(NOTICE)] for d in dumps]
	status_after_key = c.status(dumps[2])
	folder_text = folder.rstrip("\\") + "\\"
	good = all(len(n) == 1 and n[0].startswith("1 save set aside by a job lies in ") and folder_text.lower() in n[0].lower()
		and "rename" in n[0].lower() and ".sav" in n[0] for n in notices)
	check(good and status_after_key is not None and status_after_key != notices[2][0],
		"browser_set_aside the line is shown at two opens in a row and after a key",
		"notices %s; status after the key %r" % (notices, status_after_key))
	none = c.section(log, "browser_set_aside none")
	check(bool(none) and c.page(none) is not None and not [l for l in none if l.startswith(NOTICE)] and not os.path.exists(kept),
		"browser_set_aside no line without such a file", "dump %s" % (none if none else "missing"))
	keep_shot(h, "browser_set_aside_768", checks)
	start_first = [l[len(START_LINE):] for l in first.lines(START_LINE)]

	with open(kept, "wb") as f:
		f.write(b"a save a job set aside")
	h.install_test(NAME, SECOND)
	h.write_config({}, NAME)
	second = h.run_game(timeout_s=150)
	problem = h.run_problem(second)
	check(not problem, "browser_set_aside second start finished", problem)
	keep_shot(h, "browser_set_aside_720", checks)
	start_second = [l[len(START_LINE):] for l in second.lines(START_LINE)]
	remove_kept()
	check(len(start_first) == 1 and len(start_second) == 1 and notices[0][:1] == start_first,
		"browser_set_aside every game start logs the line", "first %s; second %s; browser %s" % (start_first, start_second, notices[0][:1]))
	return checks
