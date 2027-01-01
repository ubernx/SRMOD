"""Names the new-project wizard refuses (Task 6 of plan 3, Review Focus 4, P9).

In the main menu: "tas_editor", New; the name is set (as a paste would) to "", "Bad Name" and an
existing key (tas_test_base), and Create is pressed each time: the status line gives the reason and
no file appears in the script roots or the saves folder. Then typing: the keys a, space, 1 and minus are typed into the name field, which keeps only "a1" (a-z, 0-9, _; filtered while typing).
Task 22: the start by coordinates with "1,2,3,4abc" is refused by Create, "tas_editor_new ... coords
1,2,3,4,5" by the console (F2-M14); "page new" on the wizard's page does nothing (F2-M5); a 250-character
action id for tas_editor_bind (F2-M2) and a 200-character "field save" (F2-M1) are cut, not fatal.
"""
import os

NAME = "wizard_names"
ORDER = 162

TEST = """@log wizard_names begin
@timeout 200
@wait_menu
tas_editor
@wait browser list
tas_editor_browser button new
@wait browser new
tas_editor_browser field start save
tas_editor_browser field save tas_test_base
tas_editor_browser field name
@wait_ms 600
tas_editor_browser button create
@log wizard_names empty
tas_editor_browser dump
tas_editor_browser field name Bad Name
tas_editor_browser button create
@log wizard_names bad
tas_editor_browser dump
tas_editor_browser field name tas_test_base
tas_editor_browser button create
@log wizard_names existing
tas_editor_browser dump
tas_editor_browser field name
tas_editor_browser key a
tas_editor_browser key space
tas_editor_browser key 1
tas_editor_browser key minus
@log wizard_names typed
tas_editor_browser dump
tas_editor_browser field name
tas_editor_browser key z
tas_editor_browser key y
@log wizard_names layout
tas_editor_browser dump
tas_editor_browser field name
tas_editor_browser numlock on
tas_editor_browser key numpad1
tas_editor_browser key numpad2
tas_editor_browser numlock off
tas_editor_browser key numpad3
tas_editor_browser numlock real
@log wizard_names numpad
tas_editor_browser dump
tas_editor_browser field name A-
tas_editor_browser key c
@log wizard_names fold
tas_editor_browser dump
tas_editor_browser field start coords
tas_editor_browser field coords 1,2,3,4abc
tas_editor_browser field name wiz_coords_bad
tas_editor_browser button create
@log wizard_names coords_bad
tas_editor_browser dump
@log wizard_names new_coords_bad
tas_editor_new wiz_coords_bad2 level l05_bar coords 1,2,3,4,5
@log wizard_names page_new
tas_editor_browser page new
@log wizard_names long_bind
tas_editor_bind {long_id} 0 kP
tas_editor_browser field start save
tas_editor_browser field save {long_save}
@log wizard_names long_save
tas_editor_browser dump
@log wizard_names garbage newgame
tas_editor_browser field level l02_garbage
tas_editor_browser field start newgame
@log wizard_names escape newgame
tas_editor_browser field level l01_escape
tas_editor_browser field start newgame
tas_editor_browser dump
tas_editor_browser key esc
tas_editor_browser key esc
@wait browser closed
@log wizard_names end
@flush
quit
"""


def listing(h):
	files = set()
	for folder in (os.path.join(h.APPDATA, "tas_scripts"), h.saves_dir(), h.game_config_dir()):
		for root, _, names in os.walk(folder):
			files.update(os.path.join(root, n).lower() for n in names)
	return files


def run(h, options):
	c = h.scenario_helper("browser_common")
	c.install_appdata_script(h, "tas_test_base.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test(NAME, TEST.replace("{long_id}", "a" * 250).replace("{long_save}", "s" * 200))
	h.write_config({"tas_replayer": "0", "tas_replayer_level_scripts": "0"}, NAME)
	before = listing(h)
	result = h.run_game(200)
	after = listing(h)
	for line in result.lines("[tas_editor] browser"):
		h.note(line)
	problem = h.run_problem(result)
	checks = []
	for marker, want in (("empty", "Name: "), ("bad", "Name: "), ("existing", "Name: ")):
		status = c.status(c.section(result.log_lines, "wizard_names " + marker))
		text = "%s name refused with a reason" % marker
		ok = not problem and status is not None and status.startswith(want) and len(status) > len(want) + 5
		checks.append((ok, "%s (%s)" % (text, status) if ok else "%s: %s" % (text, problem or status)))
	new_files = sorted(f for f in after - before if "tas_test_" not in os.path.basename(f) or "bad" in f)
	text = "no file appears"
	ok = not problem and not new_files and len(result.lines("[tas_editor] browser create")) == 0
	checks.append((ok, text if ok else "%s: %s" % (text, problem or new_files)))
	typed = [l for l in c.section(result.log_lines, "wizard_names typed") if l.startswith("[tas_editor] browser field name value=")]
	text = "typing keeps only a-z, 0-9 and _"
	ok = not problem and typed == ["[tas_editor] browser field name value=a1"]
	checks.append((ok, text if ok else "%s: %s" % (text, problem or typed)))
	# Task 15 (P22): the keys labelled by their scan codes Z and Y type what the keyboard layout gives
	# them (on a German keyboard y and z), as the session's fields do (spec U5).
	want = "".join(c for c in layout_char(0x2C) + layout_char(0x15) if c in "abcdefghijklmnopqrstuvwxyz0123456789_")
	typed = [l for l in c.section(result.log_lines, "wizard_names layout") if l.startswith("[tas_editor] browser field name value=")]
	text = "the name field follows the keyboard layout (%s)" % want
	ok = not problem and typed == ["[tas_editor] browser field name value=" + want]
	checks.append((ok, text if ok else "%s: %s" % (text, problem or typed)))
	# Task 15 fix 1 (P22): the numpad types its digits with NumLock on and nothing with it off, as the
	# session's fields do (TasEdInput.cpp, numpad_character).
	typed = [l for l in c.section(result.log_lines, "wizard_names numpad") if l.startswith("[tas_editor] browser field name value=")]
	text = "the numpad types digits by NumLock"
	ok = not problem and typed == ["[tas_editor] browser field name value=12"]
	checks.append((ok, text if ok else "%s: %s" % (text, problem or typed)))
	# Task 15 fix 1: capitals (CapsLock) are typed as small letters, and a character left out is named
	# in the status line.
	fold = c.section(result.log_lines, "wizard_names fold")
	typed = [l for l in fold if l.startswith("[tas_editor] browser field name value=")]
	status = c.status(fold)
	text = "capitals fold to small letters, a dropped character is named"
	ok = not problem and typed == ["[tas_editor] browser field name value=ac"] and status is not None and "left out" in status
	checks.append((ok, text if ok else "%s: %s" % (text, problem or (typed, status))))
	# Task 22 (F2-M14): coordinates are four numbers and nothing after them, in the wizard and in
	# tas_editor_new; (F2-M5) "page new" off the list does nothing; (F2-M2, F2-M1) a long action id for
	# tas_editor_bind and a long "field save" are cut, not fatal.
	coords = c.section(result.log_lines, "wizard_names coords_bad")
	refused_new = [l for l in c.section(result.log_lines, "wizard_names new_coords_bad") if l.startswith("[tas_editor] error: ")]
	text = "coordinates with anything after the four numbers are refused"
	ok = (not problem and c.status(coords) == "Type the position as x,y,z,yaw without spaces (yaw in degrees)."
		and refused_new == ["[tas_editor] error: the coordinates are x,y,z,yaw without spaces, not '1,2,3,4,5'"]
		and not [l for l in result.lines("[tas_editor] job ") if not l.startswith("[tas_editor] job status: refused: ")])
	checks.append((ok, text if ok else "%s: %s" % (text, problem or (c.status(coords), refused_new, result.lines("[tas_editor] job ")))))
	page_new = c.section(result.log_lines, "wizard_names page_new")
	bind = c.section(result.log_lines, "wizard_names long_bind")
	saved = [l for l in c.section(result.log_lines, "wizard_names long_save") if l.startswith("[tas_editor] browser field save value=")]
	text = "page new off the list, a long bind id and a long save name are refused or cut"
	ok = (not problem and page_new[:1] == ["[tas_editor] error: the wizard is reached from the list"]
		and bind[:1] and bind[0].startswith("[tas_editor] error: unknown action 'aaaa") and len(bind[0]) - len("[tas_editor] error: ") <= 255
		and saved == ["[tas_editor] browser field save value=" + "s" * 127])
	checks.append((ok, text if ok else "%s: %s" % (text, problem or (page_new[:1], bind[:1], [len(s) for s in saved]))))
	# Task 15 (P21): "new game" is offered for the level a new game starts on only.
	refused = [l for l in c.section(result.log_lines, "wizard_names garbage newgame") if l.startswith("[tas_editor] error: ")]
	escape = c.section(result.log_lines, "wizard_names escape newgame")
	started = [l for l in escape if l == "[tas_editor] browser field start value=newgame"]
	text = "new game is offered for l01_escape and not for l02_garbage"
	ok = not problem and refused == ["[tas_editor] error: start 'newgame' is not offered here"] and len(started) == 1
	checks.append((ok, text if ok else "%s: %s" % (text, problem or (refused, escape))))
	return checks


def layout_char(scan):
	"""The character the key with this scan code types on the keyboard layout of this machine."""
	import ctypes
	user32 = ctypes.windll.user32
	layout = user32.GetKeyboardLayout(0)
	vk = user32.MapVirtualKeyExW(scan, 3, layout)
	state = (ctypes.c_ubyte * 256)()
	out = ctypes.create_unicode_buffer(8)
	n = user32.ToUnicodeEx(vk, scan, state, out, 8, 4, layout)
	return out.value[:n] if n > 0 else ""
