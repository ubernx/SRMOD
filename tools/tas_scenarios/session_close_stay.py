"""Closing a session in the level, the values the session owns, and a load from outside (Task 9 of
plan 1, spec 7.9, amendments F3, F12; additions item 3).

The configuration has tas_replayer 0 and tas_lockstep 0 (the user's values). Two game starts:
- stay: open tas_test_base from the menu, Edit; every form that would change an owned value is
  refused with a [tas_editor] line ("tas_replayer 0", "tas_lockstep 0", "tas_replayer false",
  "tas_lockstep 00", "tas_lockstep 2"), "tas_replayer_stop" and "tas_replayer_run tas_test_base" are
  refused because the session owns the program (fix round 1 of Task 10), and "save tas_test_nosave" is refused with "saving is not
  available while the editor session is open" (fix round 1 of Task 9, ruling 3);
  tas_editor_close stay, which loads the save again (a loading line after it); @wait editor idle; the values are printed by the
  console ("tas_replayer", "tas_lockstep" without argument), two @actor lines 2 s apart show the live
  world (the game time moves); a second tas_editor_open works and reaches Edit.
- load: open, Edit; "load tas_test_nosuchsave" (a save that does not exist) leaves the session in
  Edit (the engine prints its own error); then "load tas_test_base" typed in the console: the session
  ends with its message, the level loads again (a loading line after the command), and the values
  are the user's.
"""
import os
import re

NAME = "session_close_stay"
ORDER = 88

STAY_TEST = """@log session_close_stay begin
@timeout 300
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_replayer 0
tas_lockstep 0
tas_replayer false
tas_lockstep 00
tas_lockstep 2
tas_replayer_stop
tas_replayer_run tas_test_base
save tas_test_nosave
@log session_close_stay close sent
tas_editor_close stay
@wait editor idle
@wait_frames 10
@log session_close_stay values
tas_replayer
tas_lockstep
@actor
@wait_ms 2000
@actor
tas_editor_open tas_test_base
@wait editor edit
@log session_close_stay second open
tas_editor_close
@wait_menu
@log session_close_stay end
@flush
quit
"""

LOAD_TEST = """@log session_load_outside begin
@timeout 300
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
load tas_test_nosuchsave
@wait_frames 30
@wait editor edit
tas_editor_dump
@log session_load_outside load sent
load tas_test_base
@wait editor idle
@wait_level
@wait_frames 30
@log session_load_outside values
tas_replayer
tas_lockstep
@flush
quit
"""

LOADING = "Loading saved game"
ACTOR_LINE = re.compile(r"^\[tas_test\] actor tick=\d+ pos=\S+ \S+ \S+ health=\S+ power=\S+ gtime=(\S+) ")


def install_appdata_script(h, relative, source):
	target = os.path.join(h.APPDATA, "tas_scripts", relative)
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, h.read_text(source))


def after(lines, marker):
	index = [i for i, line in enumerate(lines) if line.startswith(marker)]
	return lines[index[0]:] if index else []


def values_ok(lines):
	replayer = [l for l in lines if l.startswith("- tas_replayer ")]
	lockstep = [l for l in lines if l.startswith("- tas_lockstep ")]
	ok = replayer and replayer[0].split()[2] in ("0", "off") and lockstep and lockstep[0].split()[2] == "0"
	return ok, "%s %s" % (replayer[:1], lockstep[:1])


def run(h, options):
	install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.install_saves({"tas_test_base": "cnpptower"})
	config = {
		"tas_replayer": "0",
		"tas_lockstep": "0",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_strafebot": "0",
	}
	checks = []

	h.install_test("session_close_stay", STAY_TEST)
	h.write_config(config, "session_close_stay")
	result = h.run_game(300)
	for line in result.lines("[tas_editor]"):
		h.note("stay: " + line)
	problem = h.run_problem(result)
	refused = [l for l in result.lines("[tas_editor] refused: ") if l.endswith("(the session owns this value)")]
	text = "owned values refused during a session"
	ok = not problem and len(refused) == 5
	checks.append((ok, "%s (%s)" % (text, refused[0]) if ok else "%s: %s" % (text, problem or refused)))
	program = [l for l in result.lines("[tas_editor] refused: ") if l.endswith("(the session owns the program)")]
	text = "program commands refused during a session"
	ok = (not problem and len(program) == 2 and program[0].startswith("[tas_editor] refused: tas_replayer_stop ")
		and program[1].startswith("[tas_editor] refused: tas_replayer_run "))
	checks.append((ok, "%s (%s)" % (text, program[1]) if ok else "%s: %s" % (text, problem or program)))
	text = "saving refused during a session"
	saving = result.lines("[tas_editor] saving is not available while the editor session is open")
	ok = not problem and len(saving) == 1
	checks.append((ok, text if ok else "%s: %s" % (text, problem or saving)))
	text = "close stay loads the save"
	ok = not problem and any(l.startswith(LOADING) for l in after(result.log_lines, "[tas_test] session_close_stay close sent"))
	checks.append((ok, text if ok else "%s: %s" % (text, problem or "no loading line after the close")))
	text = "close stay gives the values back"
	ok, shown = values_ok(after(result.log_lines, "[tas_test] session_close_stay values"))
	ok = ok and not problem and bool(result.lines("[tas_editor] session closed in the level"))
	checks.append((ok, "%s (%s)" % (text, shown) if ok else "%s: %s" % (text, problem or shown)))
	text = "close stay leaves the world live"
	times = [m.group(1) for m in (ACTOR_LINE.match(l) for l in result.log_lines) if m]
	ok = not problem and len(times) == 2 and times[0] != times[1]
	checks.append((ok, text if ok else "%s: %s" % (text, problem or times)))
	text = "second open after close stay"
	ok = not problem and bool(result.lines("[tas_test] session_close_stay second open")) and result.driver_finished()
	checks.append((ok, text if ok else "%s: %s" % (text, problem or "no second Edit")))

	h.install_test("session_load_outside", LOAD_TEST)
	h.write_config(config, "session_load_outside")
	result = h.run_game(300)
	for line in result.lines("[tas_editor]"):
		h.note("load: " + line)
	problem = h.run_problem(result)
	text = "a load that does not happen leaves the session"
	before = result.log_lines[:len(result.log_lines) - len(after(result.log_lines, "[tas_test] session_load_outside load sent"))]
	states = [l for l in before if l.startswith("[tas_editor] state=")]
	ok = not problem and not [l for l in before if l.startswith("[tas_editor] session ended: ")] and states and states[-1].startswith("[tas_editor] state=edit ")
	checks.append((ok, "%s (%s)" % (text, states[-1]) if ok else "%s: %s" % (text, problem or states)))
	text = "load from outside ends the session"
	ended = result.lines("[tas_editor] session ended: ")
	loaded = any(l.startswith(LOADING) for l in after(result.log_lines, "[tas_test] session_load_outside load sent"))
	ok, shown = values_ok(after(result.log_lines, "[tas_test] session_load_outside values"))
	ok = ok and not problem and len(ended) == 1 and loaded and result.driver_finished()
	checks.append((ok, "%s (%s; %s)" % (text, ended[0], shown) if ok else "%s: %s" % (text, problem or "%s %s" % (ended, shown))))
	return checks
