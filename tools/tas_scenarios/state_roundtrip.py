"""The round trip of the actor savestate (Task 11 of plan 1, spec 7.5, amendments K1 to K6, K8, K9).

The project is tools/tas_tests/scripts/tas_test_moves.ltx on the test base save: a run, a jump, a
crouch phase, a strafed jump wrapped in tas_strafebot 1 and tas_strafebot 0, a walk phase, and the
fall at the end. One game start per early mode and variant: open the project, Edit, then
"tas_editor_selftest state": a reset by reload that records the path anew with a capture at the
start point and at every tick boundary, then, for tick 0 and every 25th tick from the last to the
first, a restore of that capture, a run to the next restore tick (from the last one to the end of
the path), every sample compared with the recorded one and the state with the capture recorded at
every boundary; then "tas_editor_selftest state_corrupt": restores of three damaged copies of a
capture (truncated, a presence flag flipped, a count raised), each of which must be refused.

Variants: "plain", and "move_up", in which every run of the session (the recording and every
segment) lifts the actor by 6 m after the sample of tick 60 (the test aid "tas_editor_selftest
lift", the engine's MoveActor as the test driver's @move_up of Task 5 uses it) and the session
simulates in render mode (one rendered frame per tick), so that a damaging fall, its hit on the way
through the server and the client's packet queue, and the frames rendered between ticks are part
of the round trip. In early mode 0 a third variant, "fault", proves the comparator: the test switch
"tas_editor_selftest fault actor.m_fJumpSpeed" flips the lowest bit of that field in the first
restore, and exactly that segment must fail and name the field. A fourth variant, "aim" (fix round 2),
zooms the active weapon in after the sample of tick 35 and out after that of tick 60 in every run (the
test aid "tas_editor_selftest zoom", the weapon's own OnZoomIn and OnZoomOut; it was made when the zoom
key ended a frozen run, and stays: it zooms on exact ticks without a script of its own, and the zoom key
in a frozen run is covered by frozen_fire_zoom). The weapon's zoom sets the actor's aiming mode on every tick and the
aiming mode stops the sprint, so the restore at tick 50, inside the zoom in both early modes (the first
capture of early mode 1 is tick 28), and the later ones must carry the weapon's zoom; the self-test's
recorded line says on how many ticks the weapon was zoomed.

Checks per early mode and variant:
  state round trip early=<m>[ move_up]: the done line says fail=0 and pass >= 10;
  tick 0 restore early=<m>[ move_up]: the segment of tick 0 passed (in early mode 1, where tick 0 is
  a reload-only target, its line says "tick=0 SKIPPED reload-only");
  state corrupt early=<m>[ move_up| fault]: each damaged copy refused with the field named
  ("restore refused: <chunk.field>"), the state unchanged, and the game goes on (dump, close);
  fault early=0: the done line says fail=1 and that one FAIL line names actor.m_fJumpSpeed;
  aim zoomed early=<m>: the recording had zoomed ticks (the weapon took the zoom);
  load token early=<m> (fix round 3 of Task 11): a capture taken before the recording's reset (another
  load) is refused by its restore with "the state belongs to another load" (in early mode 1 the session
  stands at tick 0 inside the precache, where nothing can be captured: the line says SKIPPED);
  start hash across starts early=<m>[ move_up| fault| move_up_again] (fix round 2 of Task 11, amendment
  K2): the first game start of an early mode stores its first capture (the start point in early mode 0,
  the first tick after the precache in early mode 1), every later start compares its capture of the same
  tick with it: equal normalized hash and no field of the normalized view differs (the line names the
  fields);
  state after the hit across starts early=<m> (fix round 3 of Task 11): the variant "move_up_again" is
  move_up once more; move_up stores its captures from the lift's tick on, move_up_again compares each of
  its captures of those ticks with them: no field of the normalized view differs (the wound's blood-drop
  timer and the stamp of an event in the client's queue are stamps of the logical clock).
"""
import os
import re

NAME = "state_roundtrip"
ORDER = 94

LIFT_TICK = 60
LIFT_METRES = 6
ZOOM_FROM, ZOOM_TO = 35, 60	# the zoom aid of the aim variant: in after the sample of tick 35, out after that of tick 60
FAULT_FIELD = "actor.m_fJumpSpeed"	# a configuration value no tick changes: the first compare after the restore sees it

TEST = """@log state_roundtrip begin
@timeout 900
@wait_menu
tas_editor_open tas_test_moves
@wait editor edit
%s
tas_editor_selftest state
@wait editor edit
tas_editor_selftest state_corrupt
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log state_roundtrip end
@flush
quit
"""

VARIANT_SETUP = {
	"plain": "@log plain",
	"move_up": "tas_editor_selftest lift %d %d\ntas_editor_sim render" % (LIFT_TICK, LIFT_METRES),
	"fault": "tas_editor_selftest fault %s" % FAULT_FIELD,
	"aim": "tas_editor_selftest zoom %d %d" % (ZOOM_FROM, ZOOM_TO),
}
VARIANT_SETUP["move_up_again"] = VARIANT_SETUP["move_up"]
ACROSS_VARIANTS = ("move_up", "fault", "move_up_again")	# the variants whose first capture equals the plain one's
LIFT_LINE = re.compile(r"^\[tas_editor\] selftest state across starts after the lift from=(\d+) (.*)$")
TOKEN_LINE = re.compile(r"^\[tas_editor\] selftest state load token (PASS|FAIL|SKIPPED) ?(.*)$")
ZOOMED_LINE = re.compile(r"^\[tas_editor\] selftest state recorded .* zoomed=(\d+)")

CORRUPT_COPIES = ("truncated", "presence", "count")
CORRUPT_LINE = re.compile(r"^\[tas_editor\] selftest state_corrupt (\S+) (PASS|FAIL) ?(.*)$")
CORRUPT_DONE = re.compile(r"^\[tas_editor\] selftest state_corrupt done pass=(\d+) fail=(\d+)")
DONE_LINE = re.compile(r"^\[tas_editor\] selftest state done pass=(\d+) fail=(\d+)$")
SEGMENT_LINE = re.compile(r"^\[tas_editor\] selftest state tick=(\d+) (PASS|FAIL|SKIPPED)(.*)$")
ACROSS_LINE = re.compile(r"^\[tas_editor\] selftest state across starts tick=(\d+) (.*)$")
FIRST_FILE = "tas_test_state_first.bin"	# written by the first start of an early mode (TasEdSessionState.cpp)
LIFT_FILE = "tas_test_state_lift.bin"	# written by the first start with the lift aid (move_up)


def overrides(early):
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": early,
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}


def run(h, options):
	h.install_appdata_script("tas_test_moves.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_moves.ltx")))
	h.install_saves({"tas_test_base": "cnpptower"})
	checks = []
	for early in h.early_modes(options, "both"):
		h.remove_file(os.path.join(h.appdata_tests_dir(), FIRST_FILE))
		h.remove_file(os.path.join(h.appdata_tests_dir(), LIFT_FILE))
		for variant in ("plain", "move_up", "move_up_again") + (("fault",) if early == "0" else ()) + ("aim",):
			suffix = "early=%s%s" % (early, "" if variant == "plain" else " " + variant)
			test = "state_roundtrip_early%s_%s" % (early, variant)
			h.install_test(test, TEST % VARIANT_SETUP[variant])
			h.write_config(overrides(early), test)
			result = h.run_game(1000)
			for line in result.lines("[tas_editor] selftest") + result.lines("[tas_editor] lifted") + result.lines("[tas_editor] path "):
				h.note("%s: %s" % (suffix, line))
			problem = h.run_problem(result)
			done = [m for m in (DONE_LINE.match(line) for line in result.log_lines) if m]
			segments = [m for m in (SEGMENT_LINE.match(line) for line in result.log_lines) if m]
			fails = [m.group(0) for m in segments if m.group(2) == "FAIL"]
			if variant == "fault":
				text = "fault early=%s" % early
				named = [line for line in fails if line.endswith(" field " + FAULT_FIELD)]
				if problem:
					checks.append((False, "%s: %s" % (text, problem)))
				elif len(done) != 1:
					checks.append((False, "%s: %d done lines" % (text, len(done))))
				else:
					ok = int(done[0].group(2)) == 1 and len(named) == 1
					checks.append((ok, "%s (%s)" % (text, named[0]) if ok else "%s: %s; %s" % (text, done[0].group(0), "; ".join(fails[:6]))))
			text = "state round trip %s" % suffix
			if variant == "fault":
				pass
			elif problem:
				checks.append((False, "%s: %s" % (text, problem)))
			elif len(done) != 1:
				checks.append((False, "%s: %d done lines" % (text, len(done))))
			else:
				passed, failed = int(done[0].group(1)), int(done[0].group(2))
				ok = failed == 0 and passed >= 10
				detail = "pass=%d fail=%d" % (passed, failed)
				checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s; %s" % (text, detail, "; ".join(fails[:6]))))
			text = "tick 0 restore %s" % suffix
			zero = [m for m in segments if m.group(1) == "0"]
			if variant == "fault":
				pass
			elif problem:
				checks.append((False, "%s: %s" % (text, problem)))
			elif len(zero) != 1:
				checks.append((False, "%s: %d lines for tick 0" % (text, len(zero))))
			else:
				ok = zero[0].group(2) == "PASS" or (early == "1" and zero[0].group(2) == "SKIPPED" and "reload-only" in zero[0].group(3))
				checks.append((ok, "%s (%s)" % (text, zero[0].group(0)) if ok else "%s: %s" % (text, zero[0].group(0))))
			# The first capture's normalized view against the first start of this early mode.
			across = [m for m in (ACROSS_LINE.match(line) for line in result.log_lines) if m]
			if variant == "aim":
				text = "aim zoomed early=%s" % early
				zoomed = [int(m.group(1)) for m in (ZOOMED_LINE.match(line) for line in result.log_lines) if m]
				if problem:
					checks.append((False, "%s: %s" % (text, problem)))
				else:
					ok = len(zoomed) == 1 and zoomed[0] > 0
					checks.append((ok, "%s (zoomed=%s)" % (text, zoomed[0] if zoomed else "no line")))
			if variant in ACROSS_VARIANTS:
				text = "start hash across starts %s" % suffix
				if problem:
					checks.append((False, "%s: %s" % (text, problem)))
				elif len(across) != 1:
					checks.append((False, "%s: %d lines" % (text, len(across))))
				else:
					m = across[0]
					fields = dict(part.split("=", 1) for part in m.group(2).split(" ") if "=" in part)
					ok = "previous" in fields and fields["previous"] == fields.get("hash") and fields.get("diff") == "none"
					checks.append((ok, "%s (%s)" % (text, m.group(0)) if ok else "%s: %s" % (text, m.group(0))))
			if variant == "plain":
				text = "load token early=%s" % early
				token = [m for m in (TOKEN_LINE.match(line) for line in result.log_lines) if m]
				if problem:
					checks.append((False, "%s: %s" % (text, problem)))
				elif len(token) != 1:
					checks.append((False, "%s: %d lines" % (text, len(token))))
				else:
					ok = (token[0].group(1) == "PASS" and token[0].group(2) == "restore refused: the state belongs to another load") or (early == "1" and token[0].group(1) == "SKIPPED")
					checks.append((ok, "%s (%s)" % (text, token[0].group(0)) if ok else "%s: %s" % (text, token[0].group(0))))
			if variant == "move_up_again":
				text = "state after the hit across starts early=%s" % early
				lift = [m for m in (LIFT_LINE.match(line) for line in result.log_lines) if m]
				if problem:
					checks.append((False, "%s: %s" % (text, problem)))
				elif len(lift) != 1:
					checks.append((False, "%s: %d lines" % (text, len(lift))))
				else:
					fields = dict(part.split("=", 1) for part in lift[0].group(2).split(" ") if "=" in part)
					ok = int(fields.get("compared", "0")) > 0 and lift[0].group(2).split(" diff=")[-1].startswith("none ")
					checks.append((ok, "%s (%s)" % (text, lift[0].group(0)) if ok else "%s: %s" % (text, lift[0].group(0))))
			# Restores of damaged copies of a capture: each refused with the field named, the state unchanged,
			# and the game goes on (the dump and the close after it).
			text = "state corrupt %s" % suffix
			corrupt = dict((m.group(1), m) for m in (CORRUPT_LINE.match(line) for line in result.log_lines) if m and m.group(1) != "done")
			corrupt_done = [m for m in (CORRUPT_DONE.match(line) for line in result.log_lines) if m]
			alive = any(line.startswith("[tas_editor] path ") for line in result.log_lines) and "[tas_test] state_roundtrip end" in result.log_lines
			if problem:
				checks.append((False, "%s: %s" % (text, problem)))
			elif len(corrupt_done) != 1 or not alive:
				checks.append((False, "%s: %d done lines, game %s" % (text, len(corrupt_done), "alive" if alive else "not alive after it")))
			else:
				bad = [name for name in CORRUPT_COPIES if name not in corrupt or corrupt[name].group(2) != "PASS"]
				lines = "; ".join("%s %s %s" % (name, corrupt[name].group(2), corrupt[name].group(3)) if name in corrupt else "%s missing" % name for name in CORRUPT_COPIES)
				checks.append((not bad, "%s (%s)" % (text, lines) if not bad else "%s: %s" % (text, lines)))
		# The stored captures belong to this run of the scenario: a later run by hand must not compare with them.
		h.remove_file(os.path.join(h.appdata_tests_dir(), FIRST_FILE))
		h.remove_file(os.path.join(h.appdata_tests_dir(), LIFT_FILE))
	return checks
