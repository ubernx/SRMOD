"""The editor's keys in the options menu (Task 7 of plan 3, spec 15, G5, U6).

The Controls page of the game's options dialog has a group "TAS Editor" directly beneath "Speedrun
Mod": one row per editor action, two key boxes each. The boxes read and write only the editor's key
table ($app_data_root$\\tas_editor_keys.ltx); they never run a bind command, so the gameplay binds in
the written configuration stay as they were. Accept writes the table, Cancel leaves it, Esc and the
console key end a capture without a change, and a key bound twice inside the group moves to the row
it was bound to last (within the actions with Ctrl or those without).

The test (tools/tas_tests/options_keys.txt) runs from the main menu with an empty key file, so the
table holds the defaults (play_pause kSPACE, toggle_palette kP, fly_forward kW). It drives the dialog
with "tas_editor_options ..." (a button's click message sent to the dialog; the cursor put on a
key box and mouse and key events delivered through the main menu, as real input is) and reads "tas_editor_options_dump":
"[tas_editor] options shown=<0|1> tab=<n> cursor=<0|1>", "[tas_editor] options group <row index> <title>" in the
order of the page's rows, "[tas_editor] options items=<rows>", and per key box "[tas_editor] options
key <action> <slot> <key or -> editing=<0|1> changed=<0|1>".
- opened: the Controls page (tab 3) is shown; Speedrun Mod's ten rows are followed at once by the
  TAS Editor group, the last group, which holds one row per editor action; a screenshot at 1280 by
  720 shows the two groups (the TAS Editor title in the middle of the view).
- editing, escape: a click on play_pause's first box starts a capture; Esc ends it, the box keeps
  kSPACE and the dialog stays open.
- captured, accepted: the next click and kP: the box shows kP, toggle_palette's box (kP before)
  shows nothing; Accept writes the key file ("play_pause kP", "toggle_palette none"). "cfg_save"
  before the dialog opened and after Accept: every bind and bind_sec line of the game's
  configuration is unchanged.
- pending, reopened: fly_forward's second box gets kP (play_pause shows nothing then); Cancel; the
  dialog opened again shows play_pause kP and fly_forward's second box empty; the key file still says
  so at the end of the run; a screenshot of the rows from play_pause on.
- defaulted, default_cancelled: the page's Default button leaves the TAS Editor group on the stored
  keys (play_pause kP, toggle_palette empty, nothing changed: spec U6 and the manual, Task 22 F2-I4);
  Cancel and a new open show the stored keys again.
- default_page, default_accepted: "bind llookout kJ" (a game bind of the user's own), Default, Accept:
  the editor's boxes keep the stored keys, nothing of the editor's is saved, and the configuration
  written by "cfg_save tas_test_binds_default" binds llookout as default_controls.ltx does.
- vid_mode 1024x768 and vid_restart with the dialog open, a second screenshot.
- the camera bookmark keys are listed (plan 3 Task 24): the opened page has the rows camera_bookmark_1
  to _4 (kF1 to kF4) and save_camera_bookmark_1 to _4 (kF1 to kF4, with Ctrl).
Every run fails on a "[tas_editor] error" line.
"""
import os
import re

NAME = "options_keys"
ORDER = 215

KEY_FILE = "tas_editor_keys.ltx"
SHOTS = ("options_keys_720", "options_keys_rows_720", "options_keys_768")
CONFIGS = ("tas_test_binds_before.ltx", "tas_test_binds_after.ltx", "tas_test_binds_default.ltx")

SHOWN_LINE = re.compile(r"^\[tas_editor\] options shown=([01]) tab=(-?\d+) cursor=([01])$")
GROUP_LINE = re.compile(r"^\[tas_editor\] options group (\d+) (.*)$")
ITEMS_LINE = re.compile(r"^\[tas_editor\] options items=(\d+)$")
KEY_LINE = re.compile(r"^\[tas_editor\] options key (\S+) ([01]) (\S+) editing=([01]) changed=([01])$")


def steps(result):
	"""Per "@log options_keys step <name>": {"shown", "tab", "groups": [(index, title)], "items",
	"keys": {(action, slot): (key, editing, changed)}} of the dump after it."""
	found = {}
	step = None
	for line in result.log_text.splitlines():
		line = line.strip()
		if line.startswith("[tas_test] options_keys step "):
			step = line.split("options_keys step ", 1)[1].strip()
			found[step] = {"shown": None, "tab": None, "groups": [], "items": None, "keys": {}}
			continue
		if not step:
			continue
		dump = found[step]
		m = SHOWN_LINE.match(line)
		if m:
			dump["shown"], dump["tab"] = int(m.group(1)), int(m.group(2))
		m = GROUP_LINE.match(line)
		if m:
			dump["groups"].append((int(m.group(1)), m.group(2).strip()))
		m = ITEMS_LINE.match(line)
		if m:
			dump["items"] = int(m.group(1))
		m = KEY_LINE.match(line)
		if m:
			dump["keys"][(m.group(1), int(m.group(2)))] = (m.group(3), int(m.group(4)), int(m.group(5)))
		if line == "[tas_editor] options dump end":
			step = None
	return found


def expect_keys(found, step, wanted, page=True):
	"""Problems of one step's key boxes; wanted maps (action, slot) to (key, editing, changed),
	None in a place meaning any value."""
	if step not in found:
		return ["%s: no dump" % step]
	problems = []
	dump = found[step]
	if page and (dump["shown"] != 1 or dump["tab"] != 3):
		problems.append("%s: shown=%s tab=%s, wanted the Controls page" % (step, dump["shown"], dump["tab"]))
	for place, want in wanted.items():
		got = dump["keys"].get(place)
		if got is None:
			problems.append("%s: no box %s %d" % (step, place[0], place[1]))
			continue
		if any(w is not None and w != g for w, g in zip(want, got)):
			problems.append("%s: %s %d is %s editing=%d changed=%d, wanted %s" % ((step,) + place + got + (want,)))
	return problems


def key_lines(h):
	"""The lines of the key file by action, or None without a file."""
	path = os.path.join(h.APPDATA, KEY_FILE)
	if not os.path.exists(path):
		return None
	lines = {}
	for line in h.read_text(path).splitlines():
		words = line.split()
		if words and not words[0].startswith(";"):
			lines[words[0]] = " ".join(words)
	return lines


def bind_lines(h, name):
	"""The bind, bind_sec and unbindall lines of a configuration written by cfg_save, or None."""
	path = os.path.join(h.APPDATA, name)
	if not os.path.exists(path):
		return None
	return [l.strip() for l in h.read_text(path).splitlines() if l.split()[:1] in (["bind"], ["bind_sec"], ["unbindall"])]


def run(h, options):
	key_path = os.path.join(h.APPDATA, KEY_FILE)
	for path in [key_path] + [os.path.join(h.APPDATA, c) for c in CONFIGS] + [os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % s) for s in SHOTS]:
		h.remove_file(path)
		if path not in h._added_files:
			h._added_files.append(path)
	# The install's Default runs "cfg_load default_controls", which looks in $app_data_root$ only (then in
	# the working folder): the private application-data folder gets a copy of the game copy's
	# default_controls.ltx for the run (read there, never written), removed by cleanup().
	controls = os.path.join(h.APPDATA, "default_controls.ltx")
	if not os.path.exists(controls):
		if controls not in h._added_files:
			h._added_files.append(controls)
		h.write_text(controls, h.read_text(os.path.join(h.game_config_dir(), "default_controls.ltx")))
	h.install_test("options_keys", h.read_text(os.path.join(h.TESTS_DIR, "options_keys.txt")))
	h.write_config({}, "options_keys")
	result = h.run_game(300)
	problem = h.run_problem(result)
	if problem:
		return [(False, "options_keys run: %s" % problem)]
	for line in result.lines("[tas_editor] options "):
		if not KEY_LINE.match(line):
			h.note(line)
	found = steps(result)
	checks = []

	# The group's place, from the order of the page's rows.
	problems = []
	opened = found.get("opened")
	if not opened:
		problems.append("opened: no dump")
	else:
		titles = [t for _, t in opened["groups"]]
		index = dict((t, i) for i, t in opened["groups"])
		boxes = len(opened["keys"])
		if opened["shown"] != 1 or opened["tab"] != 3:
			problems.append("opened: shown=%s tab=%s, wanted the Controls page" % (opened["shown"], opened["tab"]))
		if titles[-2:] != ["Speedrun Mod", "TAS Editor"]:
			problems.append("the last groups are %s" % titles[-2:])
		elif index["TAS Editor"] != index["Speedrun Mod"] + 11:
			problems.append("TAS Editor at row %d, Speedrun Mod at row %d: not directly beneath its ten rows" % (index["TAS Editor"], index["Speedrun Mod"]))
		elif opened["items"] is None or opened["items"] - index["TAS Editor"] - 1 != boxes // 2 or boxes == 0 or boxes % 2:
			problems.append("TAS Editor has %s rows for %d key boxes" % (None if opened["items"] is None else opened["items"] - index["TAS Editor"] - 1, boxes))
		h.note("groups %s, %s rows, %d editor key boxes" % (opened["groups"], opened["items"], boxes))
	checks.append((not problems, "group is below Speedrun Mod" + (": " + "; ".join(problems) if problems else "")))

	# The camera bookmark keys (plan 3 Task 24): rows of their own with their defaults, F1 to F4 to recall
	# a bookmark and Ctrl+F1 to Ctrl+F4 to save one.
	wanted = {}
	for n in range(1, 5):
		wanted[("camera_bookmark_%d" % n, 0)] = ("kF%d" % n, 0, 0)
		wanted[("save_camera_bookmark_%d" % n, 0)] = ("kF%d" % n, 0, 0)
	problems = expect_keys(found, "opened", wanted)
	checks.append((not problems, "the camera bookmark keys are listed" + (": " + "; ".join(problems) if problems else "")))

	# Capture, Esc, the move inside the group, Accept and the key file.
	problems = expect_keys(found, "editing", {("play_pause", 0): ("kSPACE", 1, 0)})
	problems += expect_keys(found, "escape", {("play_pause", 0): ("kSPACE", 0, 0)})
	problems += expect_keys(found, "captured", {("play_pause", 0): ("kP", 0, 1), ("toggle_palette", 0): ("-", 0, None)})
	problems += expect_keys(found, "accepted", {("play_pause", 0): ("kP", 0, 0), ("toggle_palette", 0): ("-", 0, 0)}, page=False)
	if "accepted" in found and found["accepted"]["tab"] != -1:
		problems.append("accepted: the options dialog is still shown")
	if not result.lines("[tas_editor] options keys saved"):
		problems.append("no line '[tas_editor] options keys saved'")
	checks.append((not problems, "row binds and saves" + (": " + "; ".join(problems) if problems else "")))

	# The gameplay binds of the configuration written before the dialog and after Accept.
	before, after = bind_lines(h, CONFIGS[0]), bind_lines(h, CONFIGS[1])
	problems = []
	if before is None or after is None:
		problems.append("cfg_save wrote %s" % [c for c, l in zip(CONFIGS, (before, after)) if l is not None])
	elif before != after:
		problems.append("changed: %s" % sorted(set(before) ^ set(after)))
	elif not before:
		problems.append("no bind line in the configuration")
	else:
		p_binds = [l for l in before if l.split()[-1:] == ["kp"] or l.split()[-1:] == ["kP"]]
		h.note("gameplay binds of P before and after: %s; %d bind lines" % (p_binds or "none", len(before)))
	checks.append((not problems, "gameplay binds untouched" + (": " + "; ".join(problems) if problems else "")))

	# Cancel after another change.
	problems = expect_keys(found, "pending", {("fly_forward", 1): ("kP", 0, 1), ("play_pause", 0): ("-", 0, None), ("fly_forward", 0): ("kW", 0, 0)})
	problems += expect_keys(found, "reopened", {("fly_forward", 1): ("-", 0, 0), ("play_pause", 0): ("kP", 0, 0), ("toggle_palette", 0): ("-", 0, 0)})
	lines = key_lines(h)
	if lines is None:
		problems.append("no key file")
	else:
		for action, want in (("play_pause", "play_pause kP"), ("toggle_palette", "toggle_palette none"), ("fly_forward", "fly_forward kW")):
			if lines.get(action) != want:
				problems.append("key file line %r, wanted %r" % (lines.get(action), want))
	checks.append((not problems, "cancel reverts" + (": " + "; ".join(problems) if problems else "")))

	# The page's Default button (Task 22, F2-I4: spec U6 and the manual): the TAS Editor group keeps the
	# stored keys in the page, nothing counts as changed; Cancel and a new open show the stored keys.
	stored = {("play_pause", 0): ("kP", 0, 0), ("toggle_palette", 0): ("-", 0, 0), ("fly_forward", 0): ("kW", 0, 0), ("fly_forward", 1): ("-", 0, 0)}
	problems = expect_keys(found, "defaulted", stored)
	checks.append((not problems, "default leaves the editor group in the page" + (": " + "; ".join(problems) if problems else "")))
	problems = expect_keys(found, "default_cancelled", stored)
	checks.append((not problems, "cancel after default keeps the stored editor keys" + (": " + "; ".join(problems) if problems else "")))
	# Own editor keys, a game bind of the user's own (llookout on kJ), Default, Accept: the stored editor
	# keys are unchanged (the key file check above runs at the end of the run), the game's binds are the
	# defaults of default_controls.ltx.
	problems = expect_keys(found, "default_page", stored)
	problems += expect_keys(found, "default_accepted", stored, page=False)
	marks = [i for i, l in enumerate(result.log_lines) if l in ("[tas_test] options_keys step default_page", "[tas_test] options_keys step default_accepted")]
	if len(marks) != 2:
		problems.append("the marks default_page and default_accepted are not both in the log once: %s" % marks)
	elif "[tas_editor] options keys saved" in result.log_lines[marks[0]:marks[1]]:
		problems.append("the editor's keys were saved after Default")
	defaults = [l.strip() for l in h.read_text(os.path.join(h.game_config_dir(), "default_controls.ltx")).splitlines() if l.split()[:2] == ["bind", "llookout"]]
	written = [l for l in (bind_lines(h, CONFIGS[2]) or []) if l.split()[:2] == ["bind", "llookout"]]
	if bind_lines(h, CONFIGS[2]) is None:
		problems.append("cfg_save wrote no %s" % CONFIGS[2])
	elif len(defaults) != 1 or [w.lower() for w in written] != [defaults[0].lower()]:
		problems.append("llookout after Default and Accept: %s, default %s" % (written, defaults))
	checks.append((not problems, "default and accept keep the stored editor keys, the game's binds are the defaults" + (": " + "; ".join(problems) if problems else "")))

	# The screenshots, kept as PNG files for looking at them.
	problems = []
	for name in SHOTS:
		image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % name))
		if image is None:
			problems.append("no screenshot %s" % name)
			continue
		png = os.path.join(h.OUT_DIR, "screenshots", "%s.png" % name)
		h.write_png(image, png)
		h.note("screenshot %s" % png)
	checks.append((not problems, "screenshots at 1280x720 and 1024x768" + (": " + "; ".join(problems) if problems else "")))

	errors = result.lines("[tas_editor] error")
	checks.append((not errors, "no error line" + (": " + "; ".join(errors) if errors else "")))
	return checks
