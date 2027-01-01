"""No autosave while an editor session is open (fix round 1 of Task 10, ruling 3 of Task 9; spec F14).

The level's autosave manager is a scheduled object that sends M_SAVE_GAME itself, past the guarded
console commands. While a session exists it does nothing and keeps its due state, logging
"[tas_editor] autosave postponed" once per session.

The project is tools/tas_tests/scripts/tas_test_base.ltx (see session_basic, 723 ticks). One game
start: open, Edit; "tas_editor_live realtime"; in the live run "tas_editor_dev autosave_due" makes
the manager's autosave due at once; the live run goes on to its end (723 ticks, about 7 s, so the
manager's update runs during it), Edit; "tas_editor_close stay", idle; 12 s in the live world (a
manager period is 5 s) so that the owed autosave is written; quit.

Checks:
- "autosave postponed during the session": exactly one "autosave postponed" line, between the
  dev command and the close.
- "no save during the session": no "* Game ... is successfully saved" line before the line
  "session closed in the level".
- "saved games folder unchanged during the session": every file of the private saved games folder
  that is new or changed after the run (size and time) belongs to an autosave the log shows after
  the close (<user>_autosave.sav and its .dds); without such a line, no file may change.
- "the owed autosave is written after the close": an autosave line between "session closed in
  the level" and the end marker (ruling 6 of Task 10 fix 1: the manager keeps its due state).
The scenario notes what the manager did after the close.
"""
import os
import re

NAME = "session_autosave"
ORDER = 95

TEST = """@log session_autosave begin
@timeout 90
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_live realtime
@wait editor live
tas_editor_dev autosave_due
@log session_autosave due
@wait editor edit
tas_editor_dump
@log session_autosave close
tas_editor_close stay
@wait editor idle
@log session_autosave closed
@wait_ms 12000
@log session_autosave end
@flush
quit
"""

SAVED = re.compile(r"^\* Game (\S+) is successfully saved to file '([^']+)'")


def install_appdata_script(h, relative, source):
	target = os.path.join(h.APPDATA, "tas_scripts", relative)
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, h.read_text(source))


def saved_files(h):
	"""Per file of the private saved games folder: (size, modification time)."""
	folder = os.path.join(h.APPDATA, "savedgames")
	result = {}
	for name in (os.listdir(folder) if os.path.isdir(folder) else []):
		path = os.path.join(folder, name)
		result[name] = (os.path.getsize(path), os.path.getmtime(path))
	return result


def index_of(lines, prefix):
	for i, line in enumerate(lines):
		if line.startswith(prefix):
			return i
	return -1


def run(h, options):
	install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test("session_autosave", TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, "session_autosave")
	before = saved_files(h)
	# START_HANG_S + EXIT_HANG_S + about twice the measured run (scenario-times review, fix round 1).
	result = h.run_game(170)
	after = saved_files(h)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	lines = result.log_lines
	due = index_of(lines, "[tas_test] session_autosave due")
	close = index_of(lines, "[tas_test] session_autosave close")
	closed = index_of(lines, "[tas_editor] session closed in the level")
	postponed = [i for i, line in enumerate(lines) if line.startswith("[tas_editor] autosave postponed")]
	saves = [(i, m.group(1)) for i, m in ((i, SAVED.match(line)) for i, line in enumerate(lines)) if m]
	checks = []

	text = "autosave postponed during the session"
	ok = not problem and due >= 0 and close > due and len(postponed) == 1 and due < postponed[0] < close
	checks.append((ok, text if ok else "%s: %s" % (text, problem or "due at %d, close at %d, postponed at %s" % (due, close, postponed))))

	text = "no save during the session"
	early = [name for i, name in saves if closed < 0 or i < closed]
	ok = not problem and closed >= 0 and not early and result.driver_finished()
	checks.append((ok, text if ok else "%s: %s" % (text, problem or "closed at %d, saves before it %s" % (closed, early))))

	text = "saved games folder unchanged during the session"
	changed = sorted(n for n in set(before) | set(after) if before.get(n) != after.get(n))
	later = set()
	for i, name in saves:
		if i > closed >= 0:
			base = name[:-4] if name.lower().endswith(".sav") else name
			later.update((base + ".sav", base + ".dds"))
	ok = not problem and all(n in later for n in changed)
	checks.append((ok, "%s (changed after the close: %s)" % (text, changed) if ok else "%s: %s" % (text, problem or "changed %s, saved after the close %s" % (changed, sorted(later)))))

	text = "the owed autosave is written after the close"
	end = index_of(lines, "[tas_test] session_autosave end")
	after_close = [name for i, name in saves if i > closed >= 0 and (end < 0 or i < end)]
	ok = not problem and closed >= 0 and any(n.lower().endswith("_autosave") or n.lower().endswith("_autosave.sav") for n in after_close)
	checks.append((ok, text if ok else "%s: %s" % (text, problem or "saves after the close %s" % after_close)))
	h.note("session_autosave: saves after the close: %s; files changed: %s" % (after_close or "none", changed))
	return checks
