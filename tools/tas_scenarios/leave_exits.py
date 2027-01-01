"""Leaving the editing session saves, verifies and discards as its entries say (fix round 2 of Task 14
of plan 2: the controller's rulings on questions 1 and 2, M3, M4 and S4-07).

The project is session_basic's tas_test_base, early start mode 0, four game starts. The save's live
run is a fast one: its frames are tick batches, in which the test driver gets no frame, so the glue
logs the wait ("[tas_editor] leave waits for the verification", "leave wait shown" when its panel
was drawn, "leave wait ended: leaving") and "tas_editor_ui click_wait <name>" clicks "Leave now" as
soon as a frame of the shell has drawn it.

1. The menu's discard and the exits. Open (console), an edit, the recovery copy written (two seconds
   after the change), Esc, "Exit without saving", "Discard and exit": the session goes to the browser
   (whatever opened it) and its recovery copy is removed. From the browser the project is opened
   again: no recovery copy is offered. Esc, "Main menu" (no unsaved edits: at once): a session the
   browser opened ends in the main menu. Opened from the console once more, Esc, "Exit without
   saving": the browser.
2. "tas_editor_close [save|discard|stay]". A found recovery copy from before is installed
   ("<file>.autosave.found"). Open; "tas_editor_close bogus" is refused with the usage line and the
   session stays open; an edit, its recovery copy written, "tas_editor_close discard"; open again,
   an edit, "tas_editor_close save": saved, then closed.
3. "Save and exit to browser" with verify on save: while the save's live run goes (the shell gets
   no frame while its boot loads the level) the menu's panel shows "Verifying the saved script..."
   and "Leave now"; the session leaves by itself to the browser when the verdict is stored.
4. The same, and "Leave now", clicked as soon as the waiting panel is drawn: that is during the boot
   of the save's live run (the glue serves "click_wait" in a boot's frames too and logs
   "click_wait <name> <x>,<y> (live boot)" there, fix round 3); the session ends at once.

Checks: "Discard and exit removes the session's own recovery copy, the next open offers nothing";
"the exits go where their names say"; "tas_editor_close refuses another word and stays open";
"tas_editor_close discard removes the session's copy, a found copy from before is untouched";
"tas_editor_close save saves, then closes"; "Save and exit waits for the verification and the file
holds it"; "Leave now leaves at once and the file holds no verification" (it was clicked during the live
run's boot); no "[tas_editor] error"
line but the refused word's.
"""
import importlib.util
import os
import re

_spec = importlib.util.spec_from_file_location("tas_scenario_session_basic_helpers_lx", os.path.join(os.path.dirname(os.path.abspath(__file__)), "session_basic.py"))
session_basic = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(session_basic)

NAME = "leave_exits"
ORDER = 231

OPEN = """@wait_menu
tas_editor_verify_on_save 1
tas_editor_open tas_test_base
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 2
"""

EDIT = """tas_editor_item_set 1 0 -crouch
@wait_frames 2
@wait editor edit
@wait_ms 2600
"""

MENU = """tas_editor_ui key kESCAPE
tas_editor_ui keyup kESCAPE
@wait_frames 5
"""

TEST_DISCARD = """@log leave_exits begin
@timeout 150
""" + OPEN + EDIT + MENU + """tas_editor_ui click text:screen:Exit_without_saving
@wait_frames 8
tas_editor_ui click text:screen:Discard_and_exit
@wait_frames 8
@wait browser list
@log leave_exits discarded
tas_editor_browser select tas_test_base
tas_editor_browser key enter
@wait editor edit
@log leave_exits reopened
tas_editor_ui at panel:outline
@wait_frames 2
""" + MENU + """tas_editor_ui click text:screen:Main_menu
@wait_frames 8
@wait_menu
@log leave_exits main
tas_editor_open tas_test_base
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 2
""" + MENU + """tas_editor_ui click text:screen:Exit_without_saving
@wait_frames 8
@wait browser list
@log leave_exits browser
tas_editor_browser key esc
@wait browser closed
@wait_menu
@log leave_exits end
@flush
quit
"""

TEST_CLOSE = """@log leave_exits begin
@timeout 150
""" + OPEN + """@log leave_exits bogus
tas_editor_close bogus
@wait_frames 5
tas_editor_dump
""" + EDIT + """tas_editor_close discard
@wait_menu
@log leave_exits discard
""" + OPEN + EDIT + """@log leave_exits save
tas_editor_close save
@wait_menu
@log leave_exits end
@flush
quit
"""

TEST_VERIFY = """@log leave_exits begin
@timeout 150
""" + OPEN + EDIT + MENU + """tas_editor_ui click text:screen:Save_and_exit_to_browser
@log leave_exits verifying
{leave}@wait browser list
@log leave_exits left
tas_editor_browser key esc
@wait browser closed
@wait_menu
@log leave_exits end
@flush
quit
"""

FOUND = "; a recovery copy of an earlier session (leave_exits.py): it must survive this session's discard\n"


def by_step(result):
	found = {}
	step = None
	for line in result.log_text.splitlines():
		line = line.strip()
		if line.startswith("[tas_test] leave_exits "):
			step = line.split("leave_exits ", 1)[1].strip()
			found[step] = []
			continue
		if step:
			found[step].append(line)
	return found


def editor_value(text, key):
	m = re.search(r"^\s*%s\s*=\s*(\S*)\s*$" % key, text, re.M)
	return m.group(1) if m else None


def run(h, options):
	source = os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")
	h.install_saves({"tas_test_base": "cnpptower"})
	script = os.path.join(h.APPDATA, "tas_scripts", "tas_test_base.ltx")
	copy, found = script + ".autosave", script + ".autosave.found"
	checks = []

	def start(name, text, early="0"):
		h.install_test(name, text)
		h.write_config(session_basic.overrides(early), name)
		result = h.run_game()
		problem = h.run_problem(result)
		if problem:
			checks.append((False, "%s run: %s" % (name, problem)))
		for line in result.lines("[tas_editor] "):
			if any(w in line for w in ("recovery", "close", "browser open", "saved", "verif", "error", "rect text:screen", "click")):
				h.note("%s: %s" % (name, line))
		return result

	# 1
	session_basic.install_appdata_script(h, "tas_test_base.ltx", source)
	h.remove_file(copy)
	h.remove_file(found)
	result = start("leave_exits_discard", TEST_DISCARD)
	steps = by_step(result)
	begin = steps.get("begin", [])
	written = any(l.startswith("[tas_editor] recovery copy written") for l in begin)
	offered = [l for l in steps.get("discarded", []) + steps.get("reopened", []) if l.startswith("[tas_editor] recovery copy found")]
	ok = written and not os.path.isfile(copy) and not os.path.isfile(found) and not offered
	checks.append((ok, "Discard and exit removes the session's own recovery copy, the next open offers nothing" + ("" if ok else ": written %s, copy left %s, found %s, offered %s" % (written, os.path.isfile(copy), os.path.isfile(found), offered))))
	to_browser = lambda lines: any(l == "[tas_editor] session closed to the browser" for l in lines)
	problems = []
	if not to_browser(begin):
		problems.append("Exit without saving (opened from the console) did not end in the browser")
	main = steps.get("reopened", [])
	if to_browser(main) or not any(l.startswith("- Disconnect") for l in main):
		problems.append("Main menu (opened from the browser) did not end in the main menu")
	if not to_browser(steps.get("main", [])):
		problems.append("Exit without saving did not end in the browser the second time")
	checks.append((not problems, "the exits go where their names say" + ("" if not problems else ": " + "; ".join(problems))))
	errors1 = result.lines("[tas_editor] error")

	# 2
	session_basic.install_appdata_script(h, "tas_test_base.ltx", source)
	h.remove_file(copy)
	if found not in h._added_files:
		h._added_files.append(found)
	h.write_text(found, FOUND)
	result = start("leave_exits_close", TEST_CLOSE)
	steps = by_step(result)
	bogus = steps.get("bogus", [])
	ok = "[tas_editor] error: usage tas_editor_close [save|discard|stay]" in bogus and any(l.startswith("[tas_editor] state=edit ") for l in bogus)
	checks.append((ok, "tas_editor_close refuses another word and stays open" + ("" if ok else ": %s" % [l for l in bogus if "close" in l or "state=" in l])))
	written = any(l.startswith("[tas_editor] recovery copy written") for l in bogus)
	kept = os.path.isfile(found) and h.read_text(found) == FOUND
	ok = written and "[tas_editor] close discard" in bogus and not os.path.isfile(copy) and kept
	checks.append((ok, "tas_editor_close discard removes the session's copy, a found copy from before is untouched" + ("" if ok else ": written %s, copy left %s, found kept %s" % (written, os.path.isfile(copy), kept))))
	save = steps.get("save", [])
	saved_text = h.read_text(script) if os.path.isfile(script) else ""
	ok = "[tas_editor] close save" in save and any(l.startswith("[tas_editor] saved ") for l in save) and "-crouch" in saved_text and bool(steps.get("end") is not None)
	checks.append((ok, "tas_editor_close save saves, then closes" + ("" if ok else ": %s" % [l for l in save if "close" in l or "saved" in l])))
	h.remove_file(copy)
	errors2 = [l for l in result.lines("[tas_editor] error") if l != "[tas_editor] error: usage tas_editor_close [save|discard|stay]"]

	# 3 and 4
	results = []
	for leave in (False, True):
		session_basic.install_appdata_script(h, "tas_test_base.ltx", source)
		h.remove_file(copy)
		name = "leave_exits_%s" % ("leave_now" if leave else "verify")
		result = start(name, TEST_VERIFY.replace("{leave}", "tas_editor_ui click_wait text:screen:Leave_now\n" if leave else ""))
		text = h.read_text(script) if os.path.isfile(script) else ""
		results.append((result, by_step(result), editor_value(text, "verified_hash"), "-crouch" in text))
	(r3, s3, hash3, saved3), (r4, s4, hash4, saved4) = results
	def has(lines, start):
		return any(l.startswith(start) for l in lines)
	v3 = s3.get("verifying", [])
	ok = (has(v3, "[tas_editor] leave waits for the verification") and has(v3, "[tas_editor] leave wait shown") and has(v3, "[tas_editor] verification stored")
		and has(v3, "[tas_editor] leave wait ended: leaving") and saved3 and bool(hash3) and "end" in s3)
	checks.append((ok, "Save and exit waits for the verification and the file holds it" + ("" if ok else ": %s, saved %s, verified_hash %r" % ([l for l in v3 if "leave" in l or "verification" in l], saved3, hash3))))
	v4 = s4.get("verifying", [])
	clicked = [l for l in v4 if l.startswith("[tas_editor] click_wait text:screen:Leave_now ") and not l.endswith(" posted")]
	ok = (has(v4, "[tas_editor] leave wait shown") and len(clicked) == 1 and clicked[0].endswith(" (live boot)") and not has(v4, "[tas_editor] verification stored")
		and has(v4, "[tas_editor] leave wait ended: leaving") and saved4 and not hash4 and "end" in s4)
	checks.append((ok, "Leave now leaves at once and the file holds no verification" + ("" if ok else ": %s, saved %s, verified_hash %r" % ([l for l in v4 if "leave" in l or "verification" in l or "click_wait" in l], saved4, hash4))))
	h.remove_file(copy)

	errors = errors1 + errors2 + r3.lines("[tas_editor] error") + r4.lines("[tas_editor] error")
	checks.append((not errors, "leave_exits no error line" + ("" if not errors else ": " + "; ".join(errors))))
	return checks
