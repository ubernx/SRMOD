"""A long status line never ends the game (fix round 2 of Task 21 of plan 3, the important finding of
the re-review).

The browser's status after Duplicate joins the note of ProjectDuplicate to both keys: "<key> was copied
to <name>; the copy names the same save '<save>', which does not exist." With a key of 60 characters, a
new name of 40 and a save name of 95 the text has more than 255 characters. The browser copied it into
its status buffer of 256 characters with strcpy_s, which ends the process on a longer text; the copy is
now cut to the buffer.

The scenario's own files (test names, made here and removed afterwards): one default script in the
private script root with a key of 60 characters ("tas_test_bls_" and filler) that names a save of 95
characters that does not exist; the copy, whose name has 40 characters. One game start, main menu only:
"tas_editor", select the script, Duplicate, the new name, Enter, dump, Esc, quit.

Checks:
- "browser_long_status driver finished": the game ran to its last line (before the repair it ended at
  the Enter).
- "browser_long_status a status longer than its buffer is cut, the copy is made": the dump's status
  starts with "<key> was copied to <name>; the copy names the same save" and the copy's file exists.
"""
import os

NAME = "browser_long_status"
ORDER = 146

KEY = "tas_test_bls_" + "k" * 47
COPY = "tas_test_bls_copy_" + "c" * 22
SAVE = "tas_test_bls_" + "s" * 82

SCRIPT = """; browser_long_status (tools/tas_scenarios/browser_long_status.py): a script whose save does not exist.

[script_stats]
script_type = default
save_name = %s

[script_event]
waitPH(10)
""" % SAVE

TEST = """@log browser_long_status begin
@timeout 90
@wait_menu
tas_editor
@wait browser list
tas_editor_browser select %s
tas_editor_browser button duplicate
tas_editor_browser field newname %s
tas_editor_browser key enter
@wait_frames 5
@log browser_long_status duplicated
tas_editor_browser dump
tas_editor_browser key esc
@wait browser closed
@log browser_long_status end
@flush
quit
""" % (KEY, COPY)


def run(h, options):
	b = h.scenario_helper("browser_common")
	c = h.scenario_helper("job_common")
	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	if len(KEY) != 60 or len(COPY) != 40 or len(SAVE) != 95:
		check(False, "browser_long_status the names have the planned lengths", (len(KEY), len(COPY), len(SAVE)))
		return checks
	b.install_appdata_script(h, KEY + ".ltx", SCRIPT)
	copy_path = c.project_files(h, COPY)[0]
	h.install_test(NAME, TEST)
	h.write_config({"tas_replayer": "0", "tas_replayer_level_scripts": "0"}, NAME)
	result = h.run_game(timeout_s=120)
	for line in result.lines("[tas_editor] browser status") + result.lines("[tas_editor] duplicate"):
		h.note(line)
	problem = h.run_problem(result)
	check(not problem, "browser_long_status driver finished", problem)
	status = b.status(b.section(result.log_lines, "browser_long_status duplicated"))
	wanted = "%s was copied to %s; the copy names the same save" % (KEY, COPY)
	check(status is not None and status.startswith(wanted) and len(status) <= 255 and os.path.isfile(copy_path),
		"browser_long_status a status longer than its buffer is cut, the copy is made",
		"status %r (%s characters), copy %s" % (status, len(status) if status else 0, os.path.isfile(copy_path)))
	return checks
