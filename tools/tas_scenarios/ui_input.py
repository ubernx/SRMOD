"""The editor's input (Task 12 of plan 2, spec 11.8, 15, amendments U2, U5).

While a session is open the editor's own input receiver sits on top of the game's input stack. Its
key table is the editor's own ($app_data_root$\\tas_editor_keys.ltx), never the game's binds. The
console command "tas_editor_ui <event>" posts a synthetic event ("move x y", "down b", "up b",
"wheel d", "key <name>", "keyup <name>", "text <chars>") that the receiver merges with the real
ones. The dump has a line "[tas_editor] input mouse=<x>,<y> keys_taken=<0|1> last_action=<id or ->
cursor=<0|1> text=<typed or ->", where last_action is the action of the key pressed last ("-" when
that key has none), cursor whether the shared cursor is shown and text what the receiver typed since
the session opened. Until the shell is wired in, the receiver carries out play_pause itself through
the session's requests. "tas_editor_ui numlock on|off|real" forces the NumLock state and lets
synthetic keys type like real ones.

Game starts (the project is session_basic's tas_test_base, 1280 by 720, one autostart mode):
- keys: session open; "move 100 200" and then "move 1200 650" put the cursor exactly there; the
  numpad with NumLock forced on types "7./" for kNUMPAD7, kDECIMAL and kDIVIDE, and nothing for
  kNUMPAD7 with NumLock off or with Shift held; kSPACE plays (the state leaves Edit) and pauses
  before the end of the path; "tas_editor_bind play_pause 0 kP": kP plays, kSPACE does nothing; the
  key file holds "play_pause kP" after the run; then the start row clicked, one click on the
  inspector's pitch field ("look:0"), its release one pixel to the right of its press
  ("click_moved", as a real mouse can move during a click), and kP: the field has the keys, the
  session stays in Edit.
- persist: the next game start reads the file: kP plays at once; "tas_editor_keys_default"
  restores kSPACE; the key file then holds "play_pause kSPACE". The session's predicted path is
  exported first (tas_editor_export_trace ui_editor).
- outside: session_basic's replay outside the editor (trace ui_outside): the exported path must be
  identical to it, the receiver changes nothing in the simulation.
- dialog: first "tas_editor_ui numlock on" in a session that is then closed; in the next session
  kNUMPAD7 types nothing (the forced state ended with the session) and the dump prints "text=".
  Then, in a session in Edit, "tas_editor_ui dialog inventory" (a switch of the test driver that
  presses the game's inventory key in the game's UI, as the inventory key does) opens the inventory
  and, ten frames later, closes it; closing hides the shared cursor (CDialogHolder::StopMenu); the
  dump ten frames later shows it again (cursor=1). With tas_editor_predict_loot 0 the frozen world leaves a script's
  "inventory" out; with 1 (the default from step S3 of plan 2026-12-03-tas-loot-live-vs-true) a frozen tick opens the
  game's own inventory window with the frozen world's own cursor (TasFrozenWindows.cpp); this check opens it between
  ticks (Edit), where the editor's pointer is the cursor, and reads the same with both values. The key file is made read-only by the
  harness first: "tas_editor_keys_default" logs "[tas_editor] error: cannot write the key file" and
  not "keys default"; the attribute is put back after the run.
Every run fails on a "[tas_editor] error" line it did not ask for.
"""
import importlib.util
import os
import re
import stat

# The helpers and test texts of session_basic.py, loaded from its file as the harness loads scenarios.
_spec = importlib.util.spec_from_file_location("tas_scenario_session_basic_helpers", os.path.join(os.path.dirname(os.path.abspath(__file__)), "session_basic.py"))
session_basic = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(session_basic)

NAME = "ui_input"
ORDER = 210

KEY_FILE = "tas_editor_keys.ltx"

KEYS_TEST = """@log ui_input keys begin
@timeout 300
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_ui move 100 200
@wait_frames 3
@log ui_input step move
tas_editor_dump
tas_editor_ui move 1200 650
@wait_frames 3
@log ui_input step move2
tas_editor_dump
tas_editor_ui numlock on
tas_editor_ui key kNUMPAD7
tas_editor_ui keyup kNUMPAD7
tas_editor_ui key kDECIMAL
tas_editor_ui keyup kDECIMAL
tas_editor_ui key kDIVIDE
tas_editor_ui keyup kDIVIDE
@wait_frames 2
tas_editor_ui numlock off
tas_editor_ui key kNUMPAD7
tas_editor_ui keyup kNUMPAD7
@wait_frames 2
tas_editor_ui numlock on
tas_editor_ui key kLSHIFT
tas_editor_ui key kNUMPAD7
tas_editor_ui keyup kNUMPAD7
tas_editor_ui keyup kLSHIFT
@wait_frames 2
tas_editor_ui numlock real
@wait_frames 2
@log ui_input step numpad
tas_editor_dump
tas_editor_seek 0
@wait editor edit
tas_editor_ui key kSPACE
tas_editor_ui keyup kSPACE
@wait_frames 3
@log ui_input step space_plays
tas_editor_dump
tas_editor_ui key kSPACE
tas_editor_ui keyup kSPACE
@wait editor edit
@log ui_input step space_pauses
tas_editor_dump
tas_editor_bind play_pause 0 kP
tas_editor_seek 0
@wait editor edit
tas_editor_ui key kP
tas_editor_ui keyup kP
@wait_frames 3
@log ui_input step p_plays
tas_editor_dump
tas_editor_pause
@wait editor edit
tas_editor_ui key kSPACE
tas_editor_ui keyup kSPACE
@wait_frames 3
@log ui_input step space_nothing
tas_editor_dump
tas_editor_ui click text:outline:Start
@wait_frames 5
@wait editor edit
tas_editor_ui click_moved look:0
@wait_frames 4
tas_editor_ui key kP
tas_editor_ui keyup kP
@wait_frames 3
@log ui_input step field_focus
tas_editor_dump
tas_editor_ui key kESCAPE
tas_editor_ui keyup kESCAPE
@wait_frames 2
tas_editor_close
@wait_menu
@log ui_input keys end
@flush
quit
"""

PERSIST_TEST = """@log ui_input persist begin
@timeout 300
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_export_trace ui_editor
tas_editor_seek 0
@wait editor edit
tas_editor_ui key kP
tas_editor_ui keyup kP
@wait_frames 3
@log ui_input step p_loaded
tas_editor_dump
tas_editor_pause
@wait editor edit
tas_editor_keys_default
tas_editor_seek 0
@wait editor edit
tas_editor_ui key kSPACE
tas_editor_ui keyup kSPACE
@wait_frames 3
@log ui_input step space_default
tas_editor_dump
tas_editor_pause
@wait editor edit
tas_editor_close
@wait_menu
@log ui_input persist end
@flush
quit
"""

DIALOG_TEST = """@log ui_input dialog begin
@timeout 300
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_ui numlock on
tas_editor_close
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_ui key kNUMPAD7
tas_editor_ui keyup kNUMPAD7
@wait_frames 2
@log ui_input step numlock_reset
tas_editor_dump
tas_editor_ui dialog inventory
@wait_frames 10
tas_editor_ui dialog inventory
@wait_frames 10
@log ui_input step dialog
tas_editor_dump
tas_editor_keys_default
tas_editor_close
@wait_menu
@log ui_input dialog end
@flush
quit
"""

INPUT_LINE = re.compile(r"^\[tas_editor\] input mouse=(-?\d+),(-?\d+) keys_taken=([01]) last_action=(\S+) cursor=([01]) text=(.*)$")
STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
TICKS_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) ")
PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=(\d+) ")
KEY_FILE_ERROR = "[tas_editor] error: cannot write the key file"


def steps(result):
	"""Per "@log ui_input step <name>": (state, (x, y, keys_taken, last_action), extra) of the dump
	after it; extra has "cursor", "text", "ticks" and "playhead"."""
	found = {}
	step = None
	state = None
	extra = {}
	for line in result.log_text.splitlines():
		line = line.strip()
		if line.startswith("[tas_test] ui_input step "):
			step = line.split("ui_input step ", 1)[1].strip()
			state = None
			extra = {}
			continue
		m = STATE_LINE.match(line)
		if m and step:
			state = m.group(1)
		m = TICKS_LINE.match(line)
		if m and step:
			extra["ticks"] = int(m.group(1))
		m = PLAYHEAD_LINE.match(line)
		if m and step:
			extra["playhead"] = int(m.group(1))
		m = INPUT_LINE.match(line)
		if m and step and step not in found:
			extra["cursor"] = int(m.group(5))
			extra["text"] = m.group(6)
			found[step] = (state, (int(m.group(1)), int(m.group(2)), int(m.group(3)), m.group(4)), dict(extra))
	return found


def unasked_errors(result, allowed=()):
	"""The "[tas_editor] error" lines of a run that its test did not ask for."""
	return [l for l in result.lines("[tas_editor] error") if l not in allowed]


def key_line(h):
	"""The play_pause line of the key file, or None."""
	path = os.path.join(h.APPDATA, KEY_FILE)
	if not os.path.exists(path):
		return None
	for line in h.read_text(path).splitlines():
		if line.split()[:1] == ["play_pause"]:
			return line.strip()
	return None


def expect(found, step, state=None, not_state=None, last=None, mouse=None):
	"""Problems of one step's dump; empty when it is as wanted."""
	if step not in found:
		return ["%s: no dump" % step]
	got_state, (x, y, taken, action), _ = found[step]
	problems = []
	if taken != 1:
		problems.append("%s: keys_taken=%d" % (step, taken))
	if state and got_state != state:
		problems.append("%s: state=%s, wanted %s" % (step, got_state, state))
	if not_state and got_state == not_state:
		problems.append("%s: state=%s" % (step, got_state))
	if last and action != last:
		problems.append("%s: last_action=%s, wanted %s" % (step, action, last))
	if mouse and (x, y) != mouse:
		problems.append("%s: mouse=%d,%d, wanted %d,%d" % (step, x, y, mouse[0], mouse[1]))
	return problems


def run(h, options):
	session_basic.install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.install_saves({"tas_test_base": "cnpptower"})
	key_path = os.path.join(h.APPDATA, KEY_FILE)
	h.remove_file(key_path)
	if key_path not in h._added_files:
		h._added_files.append(key_path)
	early = h.early_modes(options, "0")[0]
	checks = []

	keys, _ = session_basic.play(h, "ui_input_keys", KEYS_TEST, early, "ui_unused")
	saved_line = key_line(h)
	problem = h.run_problem(keys)
	if problem:
		checks.append((False, "ui_input keys run: %s" % problem))
	found = steps(keys)
	for line in keys.lines("[tas_editor] input "):
		h.note(line)
	problems = expect(found, "move", mouse=(100, 200))
	problems += expect(found, "move2", mouse=(1200, 650))
	checks.append((not problems, "synthetic move puts the cursor there" + (": " + "; ".join(problems) if problems else "")))

	problems = expect(found, "numpad")
	if "numpad" in found and found["numpad"][2].get("text") != "7./":
		problems.append("numpad: text=%r, wanted '7./'" % found["numpad"][2].get("text"))
	checks.append((not problems, "numpad types digits, point and slash with NumLock on only" + (": " + "; ".join(problems) if problems else "")))

	problems = expect(found, "space_plays", not_state="edit", last="play_pause")
	problems += expect(found, "space_pauses", state="edit", last="play_pause")
	if "space_pauses" in found:
		extra = found["space_pauses"][2]
		if not extra.get("playhead", 0) < extra.get("ticks", 0):
			problems.append("space_pauses: playhead=%s at the end of the path (ticks=%s): playback ended, no pause" % (extra.get("playhead"), extra.get("ticks")))
	checks.append((not problems, "synthetic key runs action" + (": " + "; ".join(problems) if problems else "")))

	# Task 16 (the play test's P8): one click on the inspector's pitch field gives it the keys, so kP
	# (play_pause by now) types into it and the session stays in Edit. The click moves one pixel
	# between its press and its release (plan 2 Task 21, G1a-I2): that is still a click, not a drag.
	problems = expect(found, "field_focus", state="edit")
	checks.append((not problems, "a click on a number field gives it the keys" + (": " + "; ".join(problems) if problems else "")))

	problems = expect(found, "p_plays", not_state="edit", last="play_pause")
	problems += expect(found, "space_nothing", state="edit", last="-")
	if saved_line != "play_pause kP":
		problems.append("key file line %r, wanted 'play_pause kP'" % saved_line)

	persist, editor_trace = session_basic.play(h, "ui_input_persist", PERSIST_TEST, early, "ui_editor")
	problem = h.run_problem(persist)
	if problem:
		checks.append((False, "ui_input persist run: %s" % problem))
	found = steps(persist)
	for line in persist.lines("[tas_editor] input "):
		h.note(line)
	problems += expect(found, "p_loaded", not_state="edit", last="play_pause")
	checks.append((not problems, "rebinding works and is saved" + (": " + "; ".join(problems) if problems else "")))

	problems = expect(found, "space_default", not_state="edit", last="play_pause")
	restored = key_line(h)
	if restored != "play_pause kSPACE":
		problems.append("key file line %r, wanted 'play_pause kSPACE'" % restored)
	checks.append((not problems, "defaults restored" + (": " + "; ".join(problems) if problems else "")))

	# A game dialog during the session, then a key file that cannot be written.
	os.chmod(key_path, stat.S_IREAD)
	try:
		dialog, _ = session_basic.play(h, "ui_input_dialog", DIALOG_TEST, early, "ui_unused")
	finally:
		os.chmod(key_path, stat.S_IREAD | stat.S_IWRITE)
	problem = h.run_problem(dialog)
	if problem:
		checks.append((False, "ui_input dialog run: %s" % problem))
	found = steps(dialog)
	for line in dialog.lines("[tas_editor] input "):
		h.note(line)
	problems = expect(found, "numlock_reset", state="edit")
	if "numlock_reset" in found and found["numlock_reset"][2].get("text") != "":
		problems.append("numlock_reset: text=%r, wanted '' (an empty text prints 'text=')" % found["numlock_reset"][2].get("text"))
	checks.append((not problems, "a forced NumLock ends with the session" + (": " + "; ".join(problems) if problems else "")))
	problems = expect(found, "dialog", state="edit")
	toggles = dialog.lines("[tas_editor] dialog inventory ")
	if toggles != ["[tas_editor] dialog inventory toggled"] * 2:
		problems.append("the inventory was not opened and closed: %s" % (toggles,))
	if "dialog" in found and found["dialog"][2].get("cursor") != 1:
		problems.append("dialog: cursor=%s after the inventory opened and closed" % found["dialog"][2].get("cursor"))
	checks.append((not problems, "cursor shown after a game dialog" + (": " + "; ".join(problems) if problems else "")))
	problems = []
	if KEY_FILE_ERROR not in dialog.lines("[tas_editor] error"):
		problems.append("no line %r" % KEY_FILE_ERROR)
	if "[tas_editor] keys default" in dialog.lines("[tas_editor] keys default"):
		problems.append("'keys default' logged although the save failed")
	checks.append((not problems, "failed key file save is reported" + (": " + "; ".join(problems) if problems else "")))

	problems = ["%s: %s" % (name, line) for name, run_result, allowed in (("keys", keys, ()), ("persist", persist, ()), ("dialog", dialog, (KEY_FILE_ERROR,)))
		for line in unasked_errors(run_result, allowed)]
	checks.append((not problems, "no error line not asked for" + (": " + "; ".join(problems) if problems else "")))

	outside, outside_trace = session_basic.play(h, "ui_input_outside", session_basic.OUTSIDE_TEST.replace("sb_outside", "ui_outside"), early, "ui_outside")
	text = "receiver does not disturb the simulation"
	problems = ["%s: %s" % (name, p) for name, p in (("outside", h.run_problem(outside)), ("persist", h.run_problem(persist))) if p]
	if not problems and not outside.lines("[tas_replayer] script finished"):
		problems.append("outside: the script did not finish")
	if problems:
		checks.append((False, "%s: %s" % (text, "; ".join(problems))))
	else:
		ok, line = h.identical_traces(editor_trace, outside_trace)
		checks.append((ok, "%s (%s)" % (text, line) if ok else "%s: %s" % (text, line)))
	return checks
