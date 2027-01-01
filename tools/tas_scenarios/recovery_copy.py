"""The recovery copy of an editing session (Task 10 of plan 2, spec 11.4; fix round 2, I2).

The project tas_test_rec (tools/tas_tests/scripts/tas_test_base.ltx) in the private application-data
script root. One game start, four sessions:
1. open, Edit, "tas_editor_item_add 0 +crouch", Edit, three seconds; close (with the change unsaved:
   the session's copy <file>.autosave stays).
2. open (the copy is found and moved to <file>.autosave.found), Edit, "tas_editor_item_add 0 use" (an
   edit that differs from the lost one), Edit, three seconds (the session writes its own copy),
   "tas_editor_recover", Edit, "tas_editor_text", "tas_editor_save" (no verification), Edit, close.
3. open, Edit, "tas_editor_item_add 0 use", Edit, three seconds; close (unsaved again).
4. open (found again), Edit, "tas_editor_recover discard", Edit, "tas_editor_text", close.
5. The project tas_test_rec2 (the same script with "autostart = off"): open, Edit, "tas_editor_item_add 0
   +crouch", Edit, three seconds (its copy is written), undo, Edit, three seconds, redo, Edit, three
   seconds, close (unsaved: the copy stays). "tas_editor_activate tas_test_rec2" rewrites the script
   (autostart = on), so that the script is newer than the copy.
6. open tas_test_rec2, Edit, "tas_editor_recover discard", close.
7. (fix round 1 of Task 19) The project tas_test_rec3 with a copy <file>.autosave that differs from
   the script and every found name taken (<file>.autosave.found to <file>.autosave.found64, the
   last one the newest): the open cannot move the copy aside. "tas_editor_recover" takes the newest
   found copy; close (unsaved).

Checks:
- "recovery copy kept until the user takes it": a "recovery copy written" line before the first
  close; "recovery copy found for tas_test_rec" after the second open; the session's own "recovery
  copy written" line after that and before "recovered"; the text after the recovery has +crouch and
  not use in node 0 (the lost text, not the session's own copy); one "saved" line in session 2.
- "recovery copy discarded": "recovery copy found" after the fourth open, "recovery copy discarded",
  the text after it is the saved one (node 0 has +crouch, no use); afterwards the file holds the
  +crouch of the lost session in node 0 and neither <file>.autosave nor <file>.autosave.found is left.
- "a copy older than its script is offered" (E-I4): after "active tas_test_rec2", the open logs
  "recovery copy found for tas_test_rec2" and the copy is discarded (the copy's bytes differ from the
  script's: its time does not matter).
- "the copy goes when the edits are undone" (E-M12): between the undo and the redo of session 5 the
  session logs "recovery copy removed", and after the redo "recovery copy written" again.
- "a recovered copy stays while no copy of the session holds it": after the open of tas_test_rec3
  the error "cannot be moved to a found name", then "recovered", and afterwards the found copy that
  was taken (<file>.autosave.found64) still exists. Before the fix Recover removed it although the
  session had written no copy of its own: the recovered text was in memory only.
"""
import os
import re
import time

NAME = "recovery_copy"
ORDER = 95
FOUND_MAX = 64		# c_found_max of TasEdSessionModel.cpp

TEST = """@log recovery_copy begin
@timeout 420
@wait_menu
tas_editor_open tas_test_rec
@wait editor edit
tas_editor_item_add 0 +crouch
@wait editor edit
@wait_ms 3000
tas_editor_close
@wait_menu
tas_editor_open tas_test_rec
@wait editor edit
tas_editor_item_add 0 use
@wait editor edit
@wait_ms 3000
tas_editor_recover
@wait editor edit
tas_editor_text
tas_editor_save
@wait editor edit
tas_editor_close
@wait_menu
tas_editor_open tas_test_rec
@wait editor edit
tas_editor_item_add 0 use
@wait editor edit
@wait_ms 3000
tas_editor_close
@wait_menu
tas_editor_open tas_test_rec
@wait editor edit
tas_editor_recover discard
@wait editor edit
tas_editor_text
tas_editor_close
@wait_menu
tas_editor_open tas_test_rec2
@wait editor edit
tas_editor_item_add 0 +crouch
@wait editor edit
@wait_ms 3000
@log recovery_copy undo
tas_editor_undo
@wait editor edit
@wait_ms 3000
@log recovery_copy redo
tas_editor_redo
@wait editor edit
@wait_ms 3000
tas_editor_close
@wait_menu
@log recovery_copy activate
tas_editor_activate tas_test_rec2
tas_editor_open tas_test_rec2
@wait editor edit
tas_editor_recover discard
tas_editor_close
@wait_menu
@log recovery_copy full
tas_editor_open tas_test_rec3
@wait editor edit
tas_editor_recover
@wait editor edit
tas_editor_close
@wait_menu
@log recovery_copy end
@flush
quit
"""

TEXT_LINE = re.compile(r"^\[tas_editor\] text\| ?(.*)$")
TEXT_END = re.compile(r"^\[tas_editor\] text end lines=")


def node0(lines):
	"""The tokens of [script_event] before its first wait (';' separates tokens on one line)."""
	out = []
	section = ""
	for raw in lines:
		line = raw.strip()
		if line.startswith("[") and line.endswith("]"):
			section = line[1:-1].strip().lower()
		elif section == "script_event":
			for token in [t.strip() for t in line.split(";") if t.strip()]:
				if token.lower().startswith("wait") or token.endswith("()"):
					return out
				out.append(token)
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
			blocks.append(node0(current))
			current = None
	return blocks


def run(h, options):
	target = os.path.join(h.APPDATA, "tas_scripts", "tas_test_rec.ltx")
	h.make_dirs(os.path.dirname(target))
	for path in (target, target + ".autosave", target + ".autosave.found", target + ".tmp"):
		if path not in h._added_files:
			h._added_files.append(path)
	original = h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.write_text(target, original)
	second = os.path.join(h.APPDATA, "tas_scripts", "tas_test_rec2.ltx")
	for path in (second, second + ".autosave", second + ".autosave.found", second + ".tmp", second + ".path"):
		if path not in h._added_files:
			h._added_files.append(path)
		if path != second and os.path.exists(path):
			os.remove(path)
	h.write_text(second, original.replace("save_name = tas_test_base", "save_name = tas_test_base\nautostart = off", 1))
	# Session 7: a copy that differs from the script, and every found name taken (the newest last).
	third = os.path.join(h.APPDATA, "tas_scripts", "tas_test_rec3.ltx")
	third_found = [third + ".autosave.found" + ("" if i == 1 else str(i)) for i in range(1, FOUND_MAX + 1)]
	for path in [third, third + ".autosave", third + ".tmp", third + ".path"] + third_found:
		if path not in h._added_files:
			h._added_files.append(path)
	h.write_text(third, original)
	h.write_text(third + ".autosave", original.replace("+forward", "+forward\n+crouch", 1))
	now = time.time()
	for i, path in enumerate(third_found):
		h.write_text(path, original.replace("+forward", "+forward\nuse", 1))
		os.utime(path, (now - 1000 + i, now - 1000 + i))
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test("recovery_copy", TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
		"tas_editor_verify_on_save": "0",
	}, "recovery_copy")
	result = h.run_game(480)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	lines = result.lines("[tas_editor]")
	# The first two checks read the sessions of tas_test_rec (1 to 4); sessions 5 and 6 are tas_test_rec2's.
	second_open = [i for i, line in enumerate(lines) if line.startswith("[tas_editor] open tas_test_rec2 ")]
	if second_open:
		lines = lines[:second_open[0]]

	def indices(prefix):
		return [i for i, line in enumerate(lines) if line.startswith(prefix)]

	written = indices("[tas_editor] recovery copy written ")
	closes = indices("[tas_editor] close")
	found = indices("[tas_editor] recovery copy found for tas_test_rec")
	recovered = indices("[tas_editor] recovered")
	discarded = indices("[tas_editor] recovery copy discarded")
	saved = result.lines("[tas_editor] saved ")
	blocks = texts(result)
	base = node0(original.splitlines())
	lost = base + ["+crouch"]
	after = h.read_text(target)
	copy_left = os.path.exists(target + ".autosave")
	found_left = os.path.exists(target + ".autosave.found")

	checks = []
	first_close = closes[0] if closes else -1
	own_written = [i for i in written if found and recovered and found[0] < i < recovered[0]]
	ok = (not problem and written and written[0] < first_close and len(found) >= 1 and first_close < found[0]
		and len(own_written) >= 1 and len(recovered) == 1 and len(blocks) >= 1 and blocks[0] == lost and len(saved) == 1)
	detail = "problem %r, written %s, closes %s, found %s, recovered %s, text after recover %s (lost %s), saved %d" % (problem, written,
		closes, found, recovered, blocks[0] if blocks else None, lost, len(saved))
	name = "recovery copy kept until the user takes it"
	checks.append((ok, "%s (%s)" % (name, detail) if ok else "%s: %s" % (name, detail)))

	ok = (not problem and len(found) == 2 and len(discarded) == 1 and found[1] < discarded[0] and len(recovered) == 1
		and len(blocks) == 2 and blocks[1] == lost and node0(after.splitlines()) == lost and not copy_left and not found_left)
	detail = "problem %r, found %s, discarded %s, text after discard %s, file node 0 %s, copy left %r, found copy left %r" % (problem,
		found, discarded, blocks[1] if len(blocks) > 1 else None, node0(after.splitlines()), copy_left, found_left)
	name = "recovery copy discarded"
	checks.append((ok, "%s (%s)" % (name, detail) if ok else "%s: %s" % (name, detail)))

	marks = [l.strip() for l in result.log_lines]

	def mark(text):
		return marks.index(text) if text in marks else -1

	at_undo, at_redo, at_activate = mark("[tas_test] recovery_copy undo"), mark("[tas_test] recovery_copy redo"), mark("[tas_test] recovery_copy activate")
	after_activate = marks[at_activate:] if at_activate >= 0 else []
	active = [i for i, l in enumerate(after_activate) if l.startswith("[tas_editor] active tas_test_rec2")]
	offered = [i for i, l in enumerate(after_activate) if l.startswith("[tas_editor] recovery copy found for tas_test_rec2")]
	ok = not problem and bool(active) and bool(offered) and active[0] < offered[0] and "[tas_editor] recovery copy discarded" in after_activate
	detail = "problem %r, active %s, found %s, discarded %s" % (problem, active, offered, "[tas_editor] recovery copy discarded" in after_activate)
	name = "a copy older than its script is offered"
	checks.append((ok, "%s (%s)" % (name, detail) if ok else "%s: %s" % (name, detail)))

	undone = marks[at_undo:at_redo] if 0 <= at_undo < at_redo else []
	redone = marks[at_redo:at_activate] if 0 <= at_redo < at_activate else []
	removed = [l for l in undone if l.startswith("[tas_editor] recovery copy removed")]
	rewritten = [l for l in redone if l.startswith("[tas_editor] recovery copy written ")]
	ok = not problem and len(removed) == 1 and len(rewritten) >= 1
	detail = "problem %r, removed after the undo %d, written after the redo %d" % (problem, len(removed), len(rewritten))
	name = "the copy goes when the edits are undone"
	checks.append((ok, "%s (%s)" % (name, detail) if ok else "%s: %s" % (name, detail)))

	at_full = mark("[tas_test] recovery_copy full")
	full = marks[at_full:] if at_full >= 0 else []
	stuck = [i for i, l in enumerate(full) if l.startswith("[tas_editor] error: the recovery copy ") and "cannot be moved to a found name" in l]
	taken = [i for i, l in enumerate(full) if l == "[tas_editor] recovered"]
	kept = os.path.exists(third_found[-1])
	ok = not problem and bool(stuck) and bool(taken) and stuck[0] < taken[0] and kept
	detail = "problem %r, cannot be moved %s, recovered %s, the taken found copy still exists %r" % (problem, stuck, taken, kept)
	name = "a recovered copy stays while no copy of the session holds it"
	checks.append((ok, "%s (%s)" % (name, detail) if ok else "%s: %s" % (name, detail)))
	return checks
