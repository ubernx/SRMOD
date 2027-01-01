"""A ".tas_absent" marker that cannot be removed deletes nothing (Task 13 of plan 1, area A minor 13;
spec P1, K11).

At every game start TasEdJobRestoreBackups puts back what a start-state job killed in the middle
left aside: a "<save>.tas_absent" marker says that the user had no file of that name, so the job's
file is deleted. The marker is removed first now, and the file only when that worked: a marker that
cannot be removed would otherwise delete a file of the user at every start.

The scenario puts tas_test_absent.sav (standing for a file of the user) and a read-only marker
tas_test_absent.sav.tas_absent into the private save folder and starts the game to the main menu.
Checks: tas_test_absent.sav still exists afterwards, and the log has the line "[tas_editor] error:
cannot put back tas_test_absent.sav".
"""
import os
import stat

NAME = "job_absent_marker"
ORDER = 140

TEST = """@log job_absent_marker begin
@timeout 120
@wait_menu
@log job_absent_marker end
@flush
quit
"""

SAVE = "tas_test_absent.sav"
MARKER = SAVE + ".tas_absent"


def run(h, options):
	folder = h.saves_dir()
	h.make_dirs(folder)
	save = os.path.join(folder, SAVE)
	marker = os.path.join(folder, MARKER)
	for path in (save, marker):
		if path not in h._added_files:
			h._added_files.append(path)
	h.write_text(save, "a file of the user")
	h.write_text(marker, "")
	os.chmod(marker, stat.S_IREAD)
	try:
		h.install_test(NAME, TEST)
		h.write_config({}, NAME)
		result = h.run_game(timeout_s=150)
	finally:
		if os.path.exists(marker):
			os.chmod(marker, stat.S_IREAD | stat.S_IWRITE)
	for line in result.log_lines:
		if SAVE in line:
			h.note(line)
	problem = h.run_problem(result)
	if problem:
		return [(False, "job_absent_marker: %s" % problem)]
	checks = []
	text = "job_absent_marker the file stays when its marker cannot be removed"
	ok = os.path.isfile(save)
	checks.append((ok, text if ok else "%s: %s was deleted" % (text, SAVE)))
	text = "job_absent_marker the failure is logged"
	ok = any(line.startswith("[tas_editor] error: cannot put back %s" % SAVE) for line in result.log_lines)
	checks.append((ok, text if ok else "%s: no error line" % text))
	return checks
