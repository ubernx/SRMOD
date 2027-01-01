"""At the game's start the way back of a job destroys nothing under the user's name (Task 21 of plan 3,
finding F1-I3 of the whole-branch review).

TasEdJobRestoreBackups puts back what a start-state job that was killed left aside. What lies under the
user's name by then cannot be shown to be the job's (a way back that failed in the process while the
user played on, another game that shares the folder), so it is moved to "<name>.sav.tas_replaced"
(numbered, never written over) before the copy is moved back, and a marker moves the file aside instead
of deleting it.

The scenario's own files in the private saves folder (test names, made here and removed afterwards):
- tas_test_jr.sav.tas_backup (the copy aside, an old file time) and tas_test_jr.sav (written since the
  copy was made, a newer file time), and tas_test_jr.sav.tas_replaced (a file an earlier start kept);
- tas_test_jr2.sav.tas_absent (a marker) and tas_test_jr2.sav.
One start: the main menu, "tas_editor" and a dump of the browser (it shows that saves were set aside), quit.

Checks:
- "job_replaced a copy aside and a newer file under its name both stay": tas_test_jr.sav holds the copy's
  bytes, the newer file is tas_test_jr.sav.tas_replaced2, the earlier tas_test_jr.sav.tas_replaced keeps
  its bytes, no copy aside is left, and the log says "moved tas_test_jr.sav aside as
  tas_test_jr.sav.tas_replaced2" and "restored tas_test_jr.sav".
- "job_replaced a marker moves the file aside and deletes nothing": tas_test_jr2.sav is gone, its bytes
  are in tas_test_jr2.sav.tas_replaced, the marker is gone, and the log says so.
- "job_replaced the browser says that saves were set aside": since fix round 1 the notice is read from the
  disk (the controller's ruling): the dump's "browser notice" counts the three ".tas_replaced" files of
  the folder, and the start logs the same words once ("[tas_editor] set aside: ...").
"""
import os

NAME = "job_replaced"
ORDER = 145

OLD_TIME = 1104537600		# 2005-01-01: the copy aside
NEW_TIME = 1600000000		# 2020-09-13: the file written under the name since

TEST = """@log job_replaced begin
@timeout 120
@wait_menu
tas_editor
@wait browser list
@wait_frames 5
tas_editor_browser dump
@log job_replaced end
@flush
quit
"""


def read_bytes(path):
	if not os.path.isfile(path):
		return None
	with open(path, "rb") as f:
		return f.read()


def run(h, options):
	folder = h.saves_dir()
	h.make_dirs(folder)
	save = os.path.join(folder, "tas_test_jr.sav")
	copy = save + ".tas_backup"
	earlier = save + ".tas_replaced"
	second = save + ".tas_replaced2"
	save2 = os.path.join(folder, "tas_test_jr2.sav")
	marker = save2 + ".tas_absent"
	kept2 = save2 + ".tas_replaced"
	paths = (save, copy, earlier, second, save + ".tas_replaced3", save2, marker, kept2, kept2 + "2")
	for path in paths:
		if path not in h._added_files:
			h._added_files.append(path)
		if os.path.exists(path):
			os.remove(path)
	contents = {copy: b"the user's save, copied aside by a job", save: b"a newer save written under the name since",
		earlier: b"a file an earlier start kept", save2: b"a file under a name a job had found free", marker: b""}
	for path, data in contents.items():
		with open(path, "wb") as f:
			f.write(data)
	os.utime(copy, (OLD_TIME, OLD_TIME))
	os.utime(save, (NEW_TIME, NEW_TIME))
	h.install_test(NAME, TEST)
	h.write_config({}, NAME)
	result = h.run_game(timeout_s=150)
	for line in result.log_lines:
		if "tas_test_jr" in line:
			h.note(line)
	problem = h.run_problem(result)
	if problem:
		return [(False, "job_replaced: %s" % problem)]
	log = result.log_lines
	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	lines = [l for l in log if l.startswith("[tas_editor] moved tas_test_jr") or l.startswith("[tas_editor] restored tas_test_jr")
		or l.startswith("[tas_editor] error: cannot put back tas_test_jr")]
	moved = "[tas_editor] moved tas_test_jr.sav aside as tas_test_jr.sav.tas_replaced2"
	restored = "[tas_editor] restored tas_test_jr.sav"
	check(read_bytes(save) == contents[copy] and read_bytes(second) == contents[save] and read_bytes(earlier) == contents[earlier]
		and not os.path.exists(copy) and moved in lines and restored in lines,
		"job_replaced a copy aside and a newer file under its name both stay",
		"under the name %r, .tas_replaced2 %r, .tas_replaced %r, copy left %s, lines %s" % (read_bytes(save), read_bytes(second),
		read_bytes(earlier), os.path.exists(copy), lines))
	moved2 = "[tas_editor] moved tas_test_jr2.sav aside as tas_test_jr2.sav.tas_replaced"
	restored2 = "[tas_editor] restored tas_test_jr2.sav"
	check(not os.path.exists(save2) and read_bytes(kept2) == contents[save2] and not os.path.exists(marker) and moved2 in lines and restored2 in lines,
		"job_replaced a marker moves the file aside and deletes nothing",
		"file exists %s, kept %r, marker exists %s, lines %s" % (os.path.exists(save2), read_bytes(kept2), os.path.exists(marker), lines))
	notices = [l[len("[tas_editor] browser notice "):] for l in log if l.startswith("[tas_editor] browser notice ")]
	started = [l[len("[tas_editor] set aside: "):] for l in log if l.startswith("[tas_editor] set aside: ")]
	check(len(notices) == 1 and notices[0].startswith("3 saves set aside by a job lie in ") and started == notices,
		"job_replaced the browser says that saves were set aside", "notices %s; start lines %s" % (notices, started))
	return checks
