"""When every numbered name for a file set aside is taken, nothing is moved and the user is told (fix
round 2 of Task 21 of plan 3, the controller's ruling on the 99 names and the minor finding on a start
that cannot put back).

A job's way back that destroys nothing moves the file under the user's name to "<name>.sav.tas_replaced",
then ".tas_replaced2" up to ".tas_replaced99", never over a file. When all 99 names exist, nothing is
moved and nothing is replaced: the copy aside stays where it is and the way back waits. The browser's
line and the line of every game start say that the saves folder holds too many files set aside, name
the save, and say which copies wait to be put back.

The scenario's own files (test names, made here and removed afterwards) in the private saves folder:
tas_test_jsf.sav (bytes "under the name"), its copy aside tas_test_jsf.sav.tas_backup (other bytes), and
the 99 files tas_test_jsf.sav.tas_replaced, .tas_replaced2 ... .tas_replaced99 (a few bytes each). One
game start at 1024 by 768, main menu only: "tas_editor", dump, a screenshot, Esc, quit.

Checks:
- "job_set_aside_full driver finished".
- "job_set_aside_full nothing is moved or replaced when all 99 names are taken": afterwards
  tas_test_jsf.sav and its copy hold their bytes, no 100th name exists, and the start logged
  "cannot put back tas_test_jsf.sav".
- "job_set_aside_full the start line and the browser say the folder is full and the copy waits": the
  start's "[tas_editor] set aside: " line and the browser's notice are the same text; it says "too many
  files set aside" and names tas_test_jsf.sav, and it says that the copy tas_test_jsf.sav.tas_backup
  waits to be put back.
- "job_set_aside_full screenshot": the browser with the longest notice (kept as PNG in
  intermediate/tas_tests/screenshots/job_set_aside_full_768.png).
"""
import os

NAME = "job_set_aside_full"
ORDER = 146

TEST = """@log job_set_aside_full begin
@timeout 90
@wait_menu
tas_editor
@wait browser list
@wait_frames 5
@log job_set_aside_full open
tas_editor_browser dump
@wait_frames 10
tas_editor_ui screenshot job_set_aside_full_768
@wait_frames 10
tas_editor_browser key esc
@wait browser closed
@log job_set_aside_full end
@flush
quit
"""

UNDER = b"the file under the user's name"
COPY = b"the job's copy aside of the user's save"
NOTICE = "[tas_editor] browser notice "
START_LINE = "[tas_editor] set aside: "


def read_bytes(path):
	if not os.path.isfile(path):
		return None
	with open(path, "rb") as f:
		return f.read()


def run(h, options):
	b = h.scenario_helper("browser_common")
	folder = h.saves_dir()
	h.make_dirs(folder)
	save = os.path.join(folder, "tas_test_jsf.sav")
	copy = save + ".tas_backup"
	kept = [save + ".tas_replaced"] + [save + ".tas_replaced%d" % n for n in range(2, 100)]
	extra = save + ".tas_replaced100"
	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	others = [n for n in os.listdir(folder) if (".tas_replaced" in n.lower() or ".tas_backup" in n.lower() or ".tas_absent" in n.lower())
		and not n.lower().startswith("tas_test_jsf.sav")]
	if others:
		check(False, "job_set_aside_full the private saves folder holds no other copy or set-aside file", ", ".join(others))
		return checks
	for path in [save, copy, extra] + kept:
		if path not in h._added_files:
			h._added_files.append(path)
	with open(save, "wb") as f:
		f.write(UNDER)
	with open(copy, "wb") as f:
		f.write(COPY)
	for path in kept:
		with open(path, "wb") as f:
			f.write(b"set aside")
	h.install_test(NAME, TEST)
	h.write_config({"tas_replayer": "0", "tas_replayer_level_scripts": "0"}, NAME, video_mode="1024x768")
	result = h.run_game(timeout_s=120)
	for line in result.lines("[tas_editor] set aside") + result.lines("[tas_editor] browser notice") + result.lines("[tas_editor] error") \
			+ result.lines("[tas_editor] moved") + result.lines("[tas_editor] restored"):
		h.note(line)
	problem = h.run_problem(result)
	check(not problem, "job_set_aside_full driver finished", problem)
	failed = [l for l in result.lines("[tas_editor] error: cannot put back tas_test_jsf.sav")]
	check(read_bytes(save) == UNDER and read_bytes(copy) == COPY and not os.path.exists(extra) and all(os.path.isfile(p) for p in kept) and len(failed) == 1,
		"job_set_aside_full nothing is moved or replaced when all 99 names are taken",
		"under the name %s, copy %s, 100th %s, kept %d, lines %s" % (read_bytes(save) == UNDER, read_bytes(copy) == COPY, os.path.exists(extra),
		len([p for p in kept if os.path.isfile(p)]), failed))
	starts = [l[len(START_LINE):] for l in result.lines(START_LINE)]
	dump = b.section(result.log_lines, "job_set_aside_full open")
	notices = [l[len(NOTICE):] for l in dump if l.startswith(NOTICE)]
	text = starts[0] if starts else ""
	low = text.lower()
	check(len(starts) == 1 and notices == starts and "too many files set aside" in low and "tas_test_jsf.sav" in low
		and "tas_test_jsf.sav.tas_backup" in low and "wait" in low,
		"job_set_aside_full the start line and the browser say the folder is full and the copy waits",
		"start %s; browser %s" % (starts, notices))
	shot = "job_set_aside_full_768"
	path = os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot)
	image = h.load_image(path)
	if image:
		h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % shot))
		h.remove_file(path)
	check(image is not None, "job_set_aside_full screenshot", "none")
	return checks
