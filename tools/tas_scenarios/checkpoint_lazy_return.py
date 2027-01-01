"""A return that needs a reload waits until the world is needed there (fix round 3 of Task 12 of plan 1,
play test finding P3).

In the early start mode tick 0 has no checkpoint, so a return of the actor to tick 0 is a reload. Before
this round the session returned the actor to the playhead after every run, so with the playhead on tick
0 every edit cost two loads of the save. Now the world stays where the run ended, the playhead stays on
0, the session answers "the actor is not at the playhead", and the reload happens only when something
needs the world there (here: play).

The project is tools/tas_tests/scripts/tas_test_base.ltx (see session_basic, 723 samples). One game
start per early mode (default: the early start mode 1): open, Edit, dump; ten edits at a late tick
("tas_editor_item_add 7 +crouch" and "tas_editor_undo", five times; node 7 is the airborne() at tick
222), each followed by Edit and a dump; hash; play 0 between markers, Edit, dump, hash; reset (to the
end of the path, every sample compared), Edit, dump, hash.

Checks:
- "edits by checkpoint, the playhead on tick 0": no loading line from the end of the opening to the
  start of play; ten "checkpoint restored ... for text" lines; every dump before play says playhead=0;
  in the early start mode every one says actor_at_playhead=0 (in mode 0 the return is by checkpoint:
  actor_at_playhead=1).
- "play goes to tick 0 first and replays the path": one loading line between the play markers in the
  early start mode (none in mode 0), a "re-run identical ticks=0" line there in the early start mode,
  no "re-run differs", "checkpoint mismatch" or "checkpoint suspected" line, the dump after play stands
  at the path's last tick, and the hash after play is the hash before it.
- "the path after the edits is the path by reload": the reset logs "re-run identical ticks=<n>" and no
  "re-run differs", and its hash is the hash after the edits.
"""
import os
import re

NAME = "checkpoint_lazy_return"
ORDER = 96

EDITS = 5

TEST_HEAD = """@log checkpoint_lazy_return begin
@timeout 600
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
@log open end
tas_editor_dump
"""

EDIT_PAIR = """tas_editor_item_add 7 +crouch
@wait editor edit
tas_editor_dump
tas_editor_undo
@wait editor edit
tas_editor_dump
"""

TEST_TAIL = """tas_editor_hash
@log play begin
tas_editor_play 0
@wait editor edit
@log play end
tas_editor_dump
tas_editor_hash
tas_editor_reset
@wait editor edit
@log reset end
tas_editor_dump
tas_editor_hash
tas_editor_close
@wait_menu
@log checkpoint_lazy_return end
@flush
quit
"""

PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=(\d+) ")
ACTOR_LINE = re.compile(r"^\[tas_editor\] actor_at_playhead=(\d)$")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) ")
HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=(\S+)$")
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


def config(early):
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": early,
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}


def run(h, options):
	h.install_appdata_script("tas_test_base.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	h.install_saves({"tas_test_base": "cnpptower"})
	checks = []
	for early in h.early_modes(options, "1"):
		checks += run_mode(h, early)
	return checks


def run_mode(h, early):
	prefix = "early=%s " % early
	test = "checkpoint_lazy_return_early%s" % early
	h.install_test(test, TEST_HEAD + EDIT_PAIR * EDITS + TEST_TAIL)
	h.write_config(config(early), test)
	result = h.run_game(600)
	for line in result.lines("[tas_editor]"):
		h.note("%s%s" % (prefix, line))
	problem = h.run_problem(result)
	log = result.log_lines
	checks = []

	before_play = between(log, "[tas_test] open end", "[tas_test] play begin")
	play = between(log, "[tas_test] play begin", "[tas_test] play end")
	after_play = between(log, "[tas_test] play end", "[tas_test] reset end")
	after_reset = between(log, "[tas_test] reset end", "[tas_test] checkpoint_lazy_return end")
	if problem or None in (before_play, play, after_play, after_reset):
		text = problem or "markers missing"
		return [(False, "%s%s: %s" % (prefix, name, text)) for name in (
			"edits by checkpoint, the playhead on tick 0", "play goes to tick 0 first and replays the path",
			"the path after the edits is the path by reload")]

	# The edits.
	loads = [l for l in before_play if l.startswith(LOADING)]
	restored = [l for l in before_play if l.startswith("[tas_editor] checkpoint restored") and " for text " in l]
	playheads = [int(m.group(1)) for m in (PLAYHEAD_LINE.match(l) for l in before_play) if m]
	actors = [int(m.group(1)) for m in (ACTOR_LINE.match(l) for l in before_play) if m]
	wanted_actor = 0 if early == "1" else 1
	dumps = 1 + 2 * EDITS
	ok = (not loads and len(restored) == 2 * EDITS and len(playheads) == dumps and all(p == 0 for p in playheads)
		and len(actors) == dumps and all(a == wanted_actor for a in actors))
	detail = "loading lines %d, restores %d, playheads %s, actor_at_playhead %s" % (len(loads), len(restored), playheads, actors)
	checks.append((ok, "%sedits by checkpoint, the playhead on tick 0 (%s)" % (prefix, detail) if ok
		else "%sedits by checkpoint, the playhead on tick 0: %s" % (prefix, detail)))

	# Play.
	hashes_before = [m.group(2) for m in (HASH_LINE.match(l) for l in before_play) if m]
	hashes_after = [m.group(2) for m in (HASH_LINE.match(l) for l in after_play) if m]
	paths_after = [m for m in (PATH_LINE.match(l) for l in after_play) if m]
	playheads_after = [int(m.group(1)) for m in (PLAYHEAD_LINE.match(l) for l in after_play) if m]
	play_loads = [l for l in play if l.startswith(LOADING)]
	from_zero = [l for l in play if l == "[tas_editor] re-run identical ticks=0"]
	bad = [l for l in play + after_play if l.startswith("[tas_editor] warning: re-run differs") or l.startswith("[tas_editor] checkpoint mismatch")
		or l.startswith("[tas_editor] checkpoint suspected")]
	wanted_loads = 1 if early == "1" else 0
	ok = (len(play_loads) == wanted_loads and (early != "1" or len(from_zero) == 1) and not bad and len(hashes_before) == 1
		and hashes_after[:1] == hashes_before and len(paths_after) >= 1 and playheads_after[:1] == [int(paths_after[0].group(1)) - 1])
	detail = "loading lines %d, from tick 0 %d, differences %s, hashes %s %s, playhead %s of %s ticks" % (len(play_loads), len(from_zero), bad[:2],
		hashes_before, hashes_after[:1], playheads_after[:1], paths_after[0].group(1) if paths_after else "-")
	checks.append((ok, "%splay goes to tick 0 first and replays the path (%s)" % (prefix, detail) if ok
		else "%splay goes to tick 0 first and replays the path: %s" % (prefix, detail)))

	# The reset by reload.
	identical = [l for l in after_play if l.startswith("[tas_editor] re-run identical ticks=")]
	differs = [l for l in after_play + after_reset if l.startswith("[tas_editor] warning: re-run differs")]
	hashes_reset = [m.group(2) for m in (HASH_LINE.match(l) for l in after_reset) if m]
	ok = bool(identical) and not differs and hashes_reset[:1] == hashes_before
	detail = "%s; differs %s; hashes %s %s" % (identical[-1] if identical else "no re-run identical line", differs[:1], hashes_before, hashes_reset[:1])
	checks.append((ok, "%sthe path after the edits is the path by reload (%s)" % (prefix, detail) if ok
		else "%sthe path after the edits is the path by reload: %s" % (prefix, detail)))
	return checks
