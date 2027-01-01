"""The edits of one frame go to the simulation as one text (Task 10 of plan 2, spec 9.7).

The project tas_test_base in the private application-data script root. One game start: open, Edit;
"@same_frame 3" (a directive of the test driver: the next three lines in one frame) with three
"tas_editor_item_add" commands; Edit; dump; close.

Check "edits are coalesced per frame": three "edit" lines and exactly one "[tas_editor] simulate
request" line, then a new prediction (one "text bytes=" line).
"""
import os

NAME = "edits_are_coalesced_per_frame"
ORDER = 94

TEST = """@log coalesce begin
@timeout 300
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
@same_frame 3
tas_editor_item_add 0 +crouch
tas_editor_item_add 0 yaw(-170)
tas_editor_item_add 0 pitch(10)
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log coalesce end
@flush
quit
"""


def run(h, options):
	target = os.path.join(h.APPDATA, "tas_scripts", "tas_test_base.ltx")
	h.make_dirs(os.path.dirname(target))
	for path in (target, target + ".autosave", target + ".tmp"):
		if path not in h._added_files:
			h._added_files.append(path)
	h.write_text(target, h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test("edits_are_coalesced_per_frame", TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, "edits_are_coalesced_per_frame")
	result = h.run_game(300)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	edits = result.lines("[tas_editor] edit ")
	requests = result.lines("[tas_editor] simulate request")
	texts = result.lines("[tas_editor] text bytes=")
	name = "edits are coalesced per frame"
	ok = not problem and len(edits) == 3 and len(requests) == 1 and len(texts) == 1
	detail = "problem %r, %d edits, %d simulate requests, %d texts" % (problem, len(edits), len(requests), len(texts))
	return [(ok, "%s (%s)" % (name, detail) if ok else "%s: %s" % (name, detail))]
