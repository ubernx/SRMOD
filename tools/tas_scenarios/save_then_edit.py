"""An edit right after a save ends the save's verification, and undo, redo, item_set and item_del by
console change the document as expected (Task 10 of plan 2, fix round 1; spec 9.5 to 9.7, 16, X4).

The project tas_test_ste is tools/tas_tests/scripts/tas_test_base.ltx in the private application-data
script root. One game start (tas_editor_verify_on_save at its default, 1): open, Edit; "tas_editor_save"
and at once "tas_editor_item_add 0 +crouch"; Edit; "tas_editor_text"; "tas_editor_undo", Edit, text;
"tas_editor_redo", Edit, text; "tas_editor_item_set 0 2 jump", Edit, text; "tas_editor_item_del 0 2",
Edit, text; "tas_editor_undo", Edit, text; "tas_editor_group begin", two "tas_editor_item_add 0 use",
"tas_editor_group cancel", Edit, text; "tas_editor_redo", Edit, text; "tas_editor_group begin", two
"tas_editor_item_add 0 use", "tas_editor_group end", Edit, text; "tas_editor_undo", Edit, text;
"tas_editor_save" and "tas_editor_item_add 0 +crouch" in one frame (@same_frame 2), Edit; close.

Checks: "an edit after a save leaves the saved file" (two "saved" lines, both verifications abandoned,
the file's [script_event] is the original and holds no verified_hash, every Edit wait resolved);
"an edit in the frame of the save withdraws its live run" (fix round 2, question 5: one "live run of
the save withdrawn" line, and only the first save's live run started); "undo, redo, item_set,
item_del" (the first five texts show the items of node 0 as expected); "a cancelled group leaves no
step, an ended group is one" (fix round 2, I4: the five texts after it).
"""
import os
import re

NAME = "save_then_edit"
ORDER = 98

TEST = """@log save_then_edit begin
@timeout 420
@wait_menu
tas_editor_open tas_test_ste
@wait editor edit
tas_editor_save
tas_editor_item_add 0 +crouch
@wait editor edit
tas_editor_text
tas_editor_undo
@wait editor edit
tas_editor_text
tas_editor_redo
@wait editor edit
tas_editor_text
tas_editor_item_set 0 2 jump
@wait editor edit
tas_editor_text
tas_editor_item_del 0 2
@wait editor edit
tas_editor_text
tas_editor_undo
@wait editor edit
tas_editor_text
tas_editor_group begin
tas_editor_item_add 0 use
tas_editor_item_add 0 use
tas_editor_group cancel
@wait editor edit
tas_editor_text
tas_editor_redo
@wait editor edit
tas_editor_text
tas_editor_group begin
tas_editor_item_add 0 use
tas_editor_item_add 0 use
tas_editor_group end
@wait editor edit
tas_editor_text
tas_editor_undo
@wait editor edit
tas_editor_text
@same_frame 2
tas_editor_save
tas_editor_item_add 0 +crouch
@wait editor edit
tas_editor_close
@wait_menu
@log save_then_edit end
@flush
quit
"""

TEXT_LINE = re.compile(r"^\[tas_editor\] text\| ?(.*)$")
TEXT_END = re.compile(r"^\[tas_editor\] text end lines=")


def script_event(lines):
	"""The tokens of [script_event] in order (';' separates tokens on one line there; the lines
	before the first section are comments)."""
	out = []
	section = ""
	for raw in lines:
		line = raw.strip()
		if line.startswith("[") and line.endswith("]"):
			section = line[1:-1].strip().lower()
		elif section == "script_event":
			out += [token.strip() for token in line.split(";") if token.strip()]
	return out


def texts(result):
	blocks = []
	current = None
	for line in result.log_lines:
		m = TEXT_LINE.match(line)
		if m:
			if current is None:
				current = []
			current.append(m.group(1))
			continue
		if TEXT_END.match(line) and current is not None:
			blocks.append(script_event(current))
			current = None
	return blocks


def run(h, options):
	target = os.path.join(h.APPDATA, "tas_scripts", "tas_test_ste.ltx")
	h.make_dirs(os.path.dirname(target))
	for path in (target, target + ".autosave", target + ".tmp"):
		if path not in h._added_files:
			h._added_files.append(path)
	original = h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.write_text(target, original)
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test("save_then_edit", TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
		"tas_editor_verify_pace": "fast",
	}, "save_then_edit")
	result = h.run_game(480)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	saved = result.lines("[tas_editor] saved ")
	abandoned = result.lines("[tas_editor] verification of the save abandoned")
	text = h.read_text(target)
	base = script_event(original.splitlines())

	withdrawn = result.lines("[tas_editor] live run of the save withdrawn")
	live = result.lines("[tas_editor] live fast")

	checks = []
	name = "an edit after a save leaves the saved file"
	file_events = script_event(text.splitlines())
	ok = not problem and len(saved) == 2 and len(abandoned) == 2 and file_events == base and "verified_hash" not in text
	detail = "problem %r, saved %d, abandoned %d, file events %s, verified_hash in file %s" % (
		problem, len(saved), len(abandoned), "original" if file_events == base else file_events[:4], "verified_hash" in text)
	checks.append((ok, "%s (%s)" % (name, detail) if ok else "%s: %s" % (name, detail)))

	name = "an edit in the frame of the save withdraws its live run"
	ok = not problem and len(withdrawn) == 1 and len(live) == 1
	detail = "problem %r, withdrawn %d, live runs started %d" % (problem, len(withdrawn), len(live))
	checks.append((ok, "%s (%s)" % (name, detail) if ok else "%s: %s" % (name, detail)))

	name = "undo, redo, item_set, item_del"
	added = base[:2] + ["+crouch"] + base[2:]
	jumped = base[:2] + ["jump"] + base[2:]
	expected = [added, base, added, jumped, base]
	got = texts(result)
	ok = not problem and got[:5] == expected
	detail = "node 0 items %s" % [b[:4] for b in got[:5]]
	checks.append((ok, "%s (%s)" % (name, detail) if ok else "%s: problem %r, %s, expected %s" % (name, problem, detail, [b[:4] for b in expected])))

	# Fix round 2, I4: the game's history through the console. After the undo of item_del the redo
	# history holds one step; a cancelled group of two edits leaves the text and that redo step; a
	# group of two edits that ends is one undo step.
	name = "a cancelled group leaves no step, an ended group is one"
	used = base[:2] + ["use", "use"] + base[2:]
	expected = [jumped, jumped, base, used, base]
	ok = not problem and got[5:] == expected
	detail = "node 0 items %s" % [b[:5] for b in got[5:]]
	checks.append((ok, "%s (%s)" % (name, detail) if ok else "%s: problem %r, %s, expected %s" % (name, problem, detail, [b[:5] for b in expected])))
	return checks
