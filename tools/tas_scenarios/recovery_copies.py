"""Every found recovery copy is kept until the user takes or discards it (Task 10 of plan 2, spec 11.4,
fix round 3).

The project tas_test_recs (tools/tas_tests/scripts/tas_test_base.ltx) in the private application-data
script root. Before the game starts the harness leaves what a crash, a missed toast and a second
session closed without a save leave behind:
- <file>.autosave.found: copy A, the work of the crash (node 0 gets "use"), never taken or discarded;
- <file>.autosave: copy B, the session's own copy of the second session (node 0 gets "+crouch"),
  newer than the file and newer than A.
One game start, one session: open (B is found; A must survive), Edit, "tas_editor_recover discard"
(acts on the newest copy, B), Edit, "tas_editor_recover" (takes A), Edit, "tas_editor_text",
"tas_editor_save", Edit, close.

Check "a newer recovery copy keeps an older found one": the open logs "recovery copy found for
tas_test_recs" with copies=2; the discard logs a second "recovery copy found" line with copies=1 (the
model offers the next copy before the console prints "recovery copy discarded"); then "recovered"; the text after the recovery has A's node 0; the saved file has A's node 0;
no found copy and no <file>.autosave is left.
"""
import os
import re
import time

NAME = "recovery_copies"
ORDER = 96

TEST = """@log recovery_copies begin
@timeout 300
@wait_menu
tas_editor_open tas_test_recs
@wait editor edit
tas_editor_recover discard
@wait editor edit
tas_editor_recover
@wait editor edit
tas_editor_text
tas_editor_save
@wait editor edit
tas_editor_close
@wait_menu
@log recovery_copies end
@flush
quit
"""

FOUND_LINE = re.compile(r"^\[tas_editor\] recovery copy found for tas_test_recs(?: copies=(\d+))?")


def with_token(text, token):
	"""The base script with one token after "+forward" in node 0."""
	nl = "\r\n" if "\r\n" in text else "\n"
	anchor = "+forward" + nl + "waitPH(5)"
	assert anchor in text
	return text.replace(anchor, "+forward" + nl + token + nl + "waitPH(5)", 1)


def run(h, options):
	common = h.scenario_helper("recovery_copy")
	node0, texts = common.node0, common.texts
	target =os.path.join(h.APPDATA, "tas_scripts", "tas_test_recs.ltx")
	h.make_dirs(os.path.dirname(target))
	found_names = [target + ".autosave.found"] + [target + ".autosave.found%d" % i for i in range(2, 9)]
	for path in [target, target + ".autosave", target + ".tmp"] + found_names:
		if path not in h._added_files:
			h._added_files.append(path)
	original = h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	text_a = with_token(original, "use")
	text_b = with_token(original, "+crouch")
	h.write_text(target, original)
	h.write_text(target + ".autosave.found", text_a)
	h.write_text(target + ".autosave", text_b)
	now = time.time()
	os.utime(target, (now - 60, now - 60))
	os.utime(target + ".autosave.found", (now - 40, now - 40))
	os.utime(target + ".autosave", (now - 20, now - 20))
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test("recovery_copies", TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
		"tas_editor_verify_on_save": "0",
	}, "recovery_copies")
	result = h.run_game(360)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	lines = result.lines("[tas_editor]")

	def indices(prefix):
		return [i for i, line in enumerate(lines) if line.startswith(prefix)]

	found = [(i, FOUND_LINE.match(line).group(1)) for i, line in enumerate(lines) if FOUND_LINE.match(line)]
	discarded = indices("[tas_editor] recovery copy discarded")
	recovered = indices("[tas_editor] recovered")
	saved = result.lines("[tas_editor] saved ")
	blocks = texts(result)
	node_a = node0(text_a.splitlines())
	after = node0(h.read_text(target).splitlines()) if os.path.exists(target) else None
	left = [os.path.basename(p) for p in [target + ".autosave"] + found_names if os.path.exists(p)]

	ok = (not problem and len(found) == 2 and found[0][1] == "2" and found[1][1] == "1" and len(discarded) == 1
		and found[0][0] < found[1][0] and found[0][0] < discarded[0] and len(recovered) == 1 and max(found[1][0], discarded[0]) < recovered[0]
		and len(blocks) == 1 and blocks[0] == node_a and len(saved) == 1 and after == node_a and not left)
	detail = "problem %r, found %s, discarded %s, recovered %s, text after recover %s (A %s), saved %d, file node 0 %s, left %s" % (
		problem, found, discarded, recovered, blocks[0] if blocks else None, node_a, len(saved), after, left)
	name = "a newer recovery copy keeps an older found one"
	return [(ok, "%s (%s)" % (name, detail) if ok else "%s: %s" % (name, detail))]
