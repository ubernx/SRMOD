"""The bone of the actor's collision damage does not depend on the rendered pose in lockstep
(determinism rule A11, fix round 1 of Task 11 of plan 1).

The engine chooses the bone of a fall or collision hit on the actor with a ray against the actor's
skeleton collision form, which follows the animated pose, and the pose advances with rendered
frames. While lockstep is active the bone is chosen from the model's bind pose instead
(PHSimpleCharacter.cpp, tas_bind_pose_contact_bone), so that the wound, and with it health, is the
same however frames were drawn.

The project is tools/tas_tests/scripts/tas_test_moves.ltx on the test base save (see
state_roundtrip). One game start per early mode: open the project, Edit; the session's lift aid
lifts the actor by 6 m after the sample of tick 100 in every run ("tas_editor_selftest lift 100
6"), so that it falls and takes damage on landing; a seek to tick 300 comes first (a session opens
on tick 0 and a reset runs to the playhead: a reset at tick 0 runs no tick and the samples would
lack the lift); a reset records the path in fast mode (ticks
batched, a frame rendered only between batches); every sample's health and power are printed; a
seek to tick 200 (a reload and a run to it) and the actor's wounds there ("tas_editor_selftest
wounds": bone and size of each; the landing hurts at tick 185 and the wound heals before the path
ends); then a seek back to tick 300, "tas_editor_sim render" (one rendered frame per tick), a second
reset runs the path again to tick 300 in render mode (past the landing and the wound tick), and the
samples, the seek and the wounds follow again.

Checks per early mode:
  contact bone early=<m> fast == render: health and power of every tick are the same in both runs
  (the first differing tick is named otherwise);
  contact bone early=<m> wounds fast == render: the wounds at tick 200 of both runs have the same
  bones and sizes. With the engine's choice this landing hurts the right toe, the right calf or
  the left toe, varying between runs and between the modes; every leg bone of the actor has the
  same hit and wound scale, so health alone does not show it, the wound does (and a later hit on
  the same bone would grow that wound instead of adding one);
  contact bone early=<m> the fall hurts: health at the end is below health before the lift, so the
  comparison covers a damaging hit.
"""
import os
import re
import struct

NAME = "contact_bone"
ORDER = 95

LIFT_TICK = 100
LIFT_METRES = 6
WOUND_TICK = 200		# the landing hurts at tick 185; the wound heals before the path ends
LATE_TICK = 300		# the playhead of the first reset: a session opens on tick 0 and a reset runs to the playhead
SAMPLE_TICKS = 800		# more than the path has (a missing tick prints an error line, not a sample)

SAMPLES = "\n".join("tas_editor_sample %d" % tick for tick in range(SAMPLE_TICKS))

TEST = """@log contact_bone begin
@timeout 900
@wait_menu
tas_editor_open tas_test_moves
@wait editor edit
tas_editor_seek %d
@wait editor edit
tas_editor_selftest lift %d %d
tas_editor_reset
@wait editor edit
@log contact_bone fast
%s
tas_editor_seek %d
@wait editor edit
tas_editor_selftest wounds
tas_editor_seek %d
@wait editor edit
tas_editor_sim render
tas_editor_reset
@wait editor edit
@log contact_bone render
%s
tas_editor_seek %d
@wait editor edit
tas_editor_selftest wounds
@log contact_bone samples end
tas_editor_close
@wait_menu
@log contact_bone end
@flush
quit
""" % (LATE_TICK, LIFT_TICK, LIFT_METRES, SAMPLES, WOUND_TICK, LATE_TICK, SAMPLES, WOUND_TICK)

WOUNDS_LINE = re.compile(r"^\[tas_editor\] (wounds count=\d+.*)$")
SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) pos=.* health=([0-9A-F]{8}) power=([0-9A-F]{8}) ")


def word_float(word):
	return struct.unpack("<f", struct.pack("<I", int(word, 16)))[0]


def overrides(early):
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": early,
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}


def runs_of(result):
	"""{"fast": ({tick: (health, power)}, wounds), "render": (...)} from the lines between the markers."""
	runs = {"fast": ({}, None), "render": ({}, None)}
	current = None
	for line in result.log_lines:
		if line == "[tas_test] contact_bone fast":
			current = "fast"
		elif line == "[tas_test] contact_bone render":
			current = "render"
		elif line == "[tas_test] contact_bone samples end":
			current = None
		elif current:
			samples, wounds = runs[current]
			match = WOUNDS_LINE.match(line)
			if match:
				runs[current] = (samples, match.group(1))
				continue
			match = SAMPLE_LINE.match(line)
			if match:
				samples[int(match.group(1))] = (match.group(2), match.group(3))
	return runs


def run(h, options):
	h.install_appdata_script("tas_test_moves.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_moves.ltx")))
	h.install_saves({"tas_test_base": "cnpptower"})
	c = h.scenario_helper("rerun_common")
	checks = []
	for early in h.early_modes(options, "both"):
		test = "contact_bone_early%s" % early
		h.install_test(test, TEST)
		h.write_config(overrides(early), test)
		result = h.run_game(900)
		for line in result.lines("[tas_editor] warning") + result.lines("[tas_editor] lifted") + result.lines("[tas_editor] wounds"):
			h.note("early=%s: %s" % (early, line))
		problem = h.run_problem(result)
		runs = runs_of(result)
		(fast, fast_wounds), (render, render_wounds) = runs["fast"], runs["render"]

		text = "contact bone early=%s fast == render" % early
		if problem:
			checks.append((False, "%s: %s" % (text, problem)))
		elif len(fast) < LIFT_TICK + 100 or len(fast) != len(render):
			checks.append((False, "%s: %d fast and %d render samples" % (text, len(fast), len(render))))
		else:
			differs = [tick for tick in sorted(fast) if fast[tick] != render.get(tick)]
			if differs:
				tick = differs[0]
				checks.append((False, "%s: %d of %d ticks differ, first at tick %d: fast health %s power %s, render health %s power %s"
					% (text, len(differs), len(fast), tick, fast[tick][0], fast[tick][1], render[tick][0], render[tick][1])))
			else:
				# The render-mode reset re-ran the ticks to LATE_TICK; the samples after it are the stored path's.
				checks.append((True, "%s (%d ticks, the first %d re-run in render mode)" % (text, len(fast), LATE_TICK)))

		# The first reset replaces the path from the lift on (the one provoked difference, at tick 101); the
		# render-mode reset runs to LATE_TICK again and is identical, as is the seek back to WOUND_TICK.
		text = "contact bone early=%s the resets run ticks" % early
		identical = result.lines("[tas_editor] re-run identical")
		empty = c.empty_reruns(identical)
		differs = result.lines("[tas_editor] warning: re-run differs")
		resets = identical + differs
		ok = (not problem and not empty and len(identical) >= 2 and len(differs) == 1
			and differs[0].startswith("[tas_editor] warning: re-run differs at tick %d " % (LIFT_TICK + 1))
			and "[tas_editor] re-run identical ticks=%d" % LATE_TICK in identical)
		checks.append((ok, "%s (%s)" % (text, "; ".join(line.split("] ", 1)[1][:60] for line in resets)) if ok
			else "%s: %s" % (text, problem or empty or resets)))

		text = "contact bone early=%s wounds fast == render" % early
		if problem or not fast_wounds or not render_wounds:
			checks.append((False, "%s: %s" % (text, problem or "a wounds line is missing")))
		else:
			ok = fast_wounds == render_wounds and fast_wounds != "wounds count=0"
			checks.append((ok, "%s (%s)" % (text, fast_wounds) if ok else "%s: fast '%s', render '%s'" % (text, fast_wounds, render_wounds)))

		text = "contact bone early=%s the fall hurts" % early
		if problem or LIFT_TICK not in fast:
			checks.append((False, "%s: no samples" % text))
		else:
			before = word_float(fast[LIFT_TICK][0])
			after = word_float(fast[max(fast)][0])
			ok = after < before
			checks.append((ok, "%s (health %.4f at tick %d, %.4f at tick %d)" % (text, before, LIFT_TICK, after, max(fast))))
	return checks
