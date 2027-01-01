"""tas_editor_open refuses what it cannot open, with one exact line per reason (Task 8 of plan 1).

Scripts installed in the private application-data script root for this run only:
- tas_test_nosave: an extended script without save_name;
- tas_test_badsave: save_name names a save that does not exist;
- tas_test_quicksave: save_name is the quicksave of the user the game runs as;
- tas_test_otherlevel: a level script for l05_bar whose save, tas_test_base (a copy of the
  user's cnpptower save), is on another level.
The test file opens each of them and a key that names no script, from the main menu, each
followed by "@wait_frames 5"; then it quits. One PASS per exact error line, and one for the driver.
"""
import os
import re

NAME = "open_errors"
ORDER = 81

EXTENDED = "[script_stats]\r\nscript_type = extended\r\n%s\r\n[script_event]\r\n+forward\r\nwaitPH(10)\r\n-forward\r\n"
LEVEL = ("[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, 0, 0 | 1, 1, 1, 0, 0)\r\n"
	"save_name = tas_test_base\r\n\r\n[script_event]\r\n+forward\r\nwaitPH(10)\r\n-forward\r\n")


def user_name():
	"""The name the engine's Core.UserName has: the Windows user of the process."""
	return os.environ.get("USERNAME", "")


def scripts():
	return {
		"tas_test_nosave.ltx": EXTENDED % "",
		"tas_test_badsave.ltx": EXTENDED % "save_name = tas_test_nofile",
		"tas_test_quicksave.ltx": EXTENDED % ("save_name = %s_quicksave" % user_name()),
		"tas_test_otherlevel.ltx": LEVEL,
	}


def expected():
	"""(script key, the exact error line or a pattern for it)."""
	quick = "%s_quicksave" % user_name()
	return [
		("tas_test_missing", re.escape("[tas_editor] error: script 'tas_test_missing' not found")),
		("tas_test_nosave", re.escape("[tas_editor] error: script 'tas_test_nosave' has no save_name")),
		("tas_test_badsave", re.escape("[tas_editor] error: save 'tas_test_nofile' not found")),
		("tas_test_quicksave", re.escape("[tas_editor] error: save '%s' cannot be used (quicksave and autosave are refused)" % quick)),
		("tas_test_otherlevel", re.escape("[tas_editor] error: save 'tas_test_base' is on level '") + r"[a-z0-9_]+"
			# The library's level_name is the normalised key today (l05bar) and will be the text as written.
			+ re.escape("', the script is for '") + r"(l05_bar|l05bar)'"),
	]


def run(h, options):
	h.install_saves({"tas_test_base": "cnpptower"})
	for relative, text in scripts().items():
		target = os.path.join(h.APPDATA, "tas_scripts", relative)
		h.make_dirs(os.path.dirname(target))
		if target not in h._added_files:
			h._added_files.append(target)
		h.write_text(target, text)
	lines = ["@log open_errors begin", "@wait_menu"]
	for key, _ in expected():
		lines += ["tas_editor_open %s" % key, "@wait_frames 5"]
	lines += ["@log open_errors end", "@flush", "quit", ""]
	h.install_test("open_errors", "\n".join(lines))
	h.write_config({"tas_replayer": "1", "tas_replayer_level_scripts": "0"}, "open_errors")
	result = h.run_game()
	errors = result.lines("[tas_editor] error:")
	for line in errors:
		h.note(line)
	checks = []
	for key, pattern in expected():
		found = [line for line in errors if re.match("^" + pattern + "$", line)]
		text = "open_errors %s" % key
		checks.append((len(found) == 1, text if len(found) == 1 else "%s: %d matching lines" % (text, len(found))))
	problem = h.run_problem(result)
	if not problem and len(errors) != len(expected()):
		problem = "%d error lines, wanted %d" % (len(errors), len(expected()))
	text = "open_errors driver finished"
	checks.append((not problem, text if not problem else "%s: %s" % (text, problem)))
	return checks
