"""First person brings the world to the playhead.

The follow, top and orbit cameras are handed the pose of the playhead's sample while the world stands
elsewhere (CSessionModel::ActorAtPlayhead FALSE in Edit, TasEdFrame.cpp shell_pose). First person draws
the world's own camera, so in the early start mode's lazy state (the world where the opening run ended,
the playhead on tick 0) it showed the run's end. Now the glue seeks the world to the playhead when first
person is chosen and after an edit made in it (one reload in the early start mode), never during a drag.

The project is tools/tas_tests/scripts/tas_test_base.ltx (see session_basic). One game start in the early
start mode: open, Edit, dump; the first person key (k3), Edit, dump; "tas_editor_item_add 7 +crouch" (node 7
is the airborne() at tick 222), Edit, dump; close with discard (the edit is not kept).

Checks:
- "the opening leaves the world elsewhere": the dump after the open says playhead=0 and
  actor_at_playhead=0 (the precondition: the lazy return of the early start mode).
- "first person seeks the world to the playhead": after the key, the line "first person: the world goes
  to the playhead tick 0", one loading line, and the dump says playhead=0 and actor_at_playhead=1.
- "an edit in first person brings the world back": after the edit, the same line again, and the dump says
  playhead=0 and actor_at_playhead=1.
"""
import os
import re

NAME = "first_person_world"
ORDER = 97

TEST = """@log first_person_world begin
@timeout 300
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
@log open end
tas_editor_dump
tas_editor_ui key k3
tas_editor_ui keyup k3
@wait_frames 5
@wait editor edit
@wait_frames 5
@wait editor edit
@log first end
tas_editor_dump
tas_editor_item_add 7 +crouch
@wait editor edit
@wait_frames 5
@wait editor edit
@wait_frames 5
@wait editor edit
@log edit end
tas_editor_dump
tas_editor_close discard
@wait_menu
@log first_person_world end
@flush
quit
"""

PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=(\d+) ")
ACTOR_LINE = re.compile(r"^\[tas_editor\] actor_at_playhead=(\d)$")
SEEK_LINE = "[tas_editor] first person: the world goes to the playhead tick 0"
LOADING = "Loading saved game"


def between(lines, begin, end):
	"""The lines after the first line starting with begin up to the next starting with end, or None."""
	inside = None
	for line in lines:
		if inside is None and line.startswith(begin):
			inside = []
		elif inside is not None and line.startswith(end):
			return inside
		elif inside is not None:
			inside.append(line)
	return None


def run(h, options):
	h.install_appdata_script("tas_test_base.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	# The edit is not saved: the close discards it, and the session's recovery copy and the path cache
	# are the scenario's to remove (else the tas_scripts folder outlives it, see script_roots).
	target = os.path.join(h.APPDATA, "tas_scripts", "tas_test_base.ltx")
	for path in (target + ".autosave", target + ".autosave.found", target + ".path"):
		if path not in h._added_files:
			h._added_files.append(path)
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test(NAME, TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, NAME)
	result = h.run_game(300)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	log = result.log_lines
	names = ("the opening leaves the world elsewhere", "first person seeks the world to the playhead",
		"an edit in first person brings the world back")
	opened = between(log, "[tas_test] open end", "[tas_test] first end")
	first = opened
	edited = between(log, "[tas_test] first end", "[tas_test] edit end")
	after = between(log, "[tas_test] edit end", "[tas_test] first_person_world end")
	if problem or None in (opened, edited, after):
		return [(False, "%s: %s" % (name, problem or "markers missing")) for name in names]
	checks = []

	def check(ok, name, detail):
		checks.append((ok, "%s (%s)" % (name, detail) if ok else "%s: %s" % (name, detail)))

	def dumps(lines):
		return ([int(m.group(1)) for m in (PLAYHEAD_LINE.match(l) for l in lines) if m],
			[int(m.group(1)) for m in (ACTOR_LINE.match(l) for l in lines) if m])

	# The open's dump is the first dump after "open end"; the key's lines follow it.
	playheads, actors = dumps(opened)
	check(playheads[:1] == [0] and actors[:1] == [0], names[0], "playhead %s, actor_at_playhead %s" % (playheads[:1], actors[:1]))

	seeks = [l for l in first if l == SEEK_LINE]
	loads = [l for l in first if l.startswith(LOADING)]
	playheads, actors = dumps(edited)
	check(len(seeks) == 1 and len(loads) == 1 and playheads[:1] == [0] and actors[:1] == [1], names[1],
		"seek lines %d, loading lines %d, playhead %s, actor_at_playhead %s" % (len(seeks), len(loads), playheads[:1], actors[:1]))

	seeks = [l for l in edited if l == SEEK_LINE]
	playheads, actors = dumps(after)
	check(len(seeks) == 1 and playheads[:1] == [0] and actors[:1] == [1], names[2],
		"seek lines %d, playhead %s, actor_at_playhead %s" % (len(seeks), playheads[:1], actors[:1]))
	return checks
