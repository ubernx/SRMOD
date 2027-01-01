"""The actor's simulation depends on the save and the script only (spec 21.1, A1 to A6, A8).

Like the baseline: one script, autostarted from the save tas_test_cnpp after a full load and
after two same-level loads, in two game starts. The script (tools/tas_tests/scripts/main_fall.ltx)
walks a few steps, waits for the landing and jumps once; the test file moves the actor 6 m up
as soon as the script has started, so that it falls back onto the pipe and takes fall damage (a
wound, bleeding, lower health). The script ends a few steps after the jump, while the jump's
cost of power is not yet restored, so power is below 1.0 at the script's end.

Two variants per autostart mode:
- lockstep=1 (tools/tas_tests/determinism.txt): lockstep is switched on by the test file for
  the whole run; the actor's state is printed at the script's end ("@wait_script_actor") and
  300 frames (ticks) later ("@actor").
- lockstep=auto (tools/tas_tests/determinism_auto.txt): tas_lockstep 0 with tas_lockstep_auto
  1, the way a user's replay runs: lockstep starts and ends with the script, and after every
  load lockstep is entered anew (the clock jump of rule A5). "@wait_script_actor" prints the
  actor's state in the frame in which the driver sees the script's end, before any frame runs
  outside lockstep.

Per variant and autostart mode: the three trace comparisons of the baseline, the driver
check, "actor state equal" when the actor lines of the same read (three per game start and
read) have the same position, health and power words, "game time equal" when they have the
same game time word (rule A5: a load costs no game time), and "actor state in range" when the
first line at the script's end has health between 0.3 and 0.95 (the fall hurt and did not
kill) and power below 1.0 (the jump's cost is visible, so the power word is not a constant).
A NOTE line gives health, power and game time.
"""
import os
import re
import struct

NAME = "determinism"
ORDER = 30

ACTOR_LINE = re.compile(r"^\[tas_test\] actor tick=(\d+) pos=([0-9A-F]{8}) ([0-9A-F]{8}) ([0-9A-F]{8}) "
	r"health=([0-9A-F]{8}) power=([0-9A-F]{8}) gtime=([0-9A-F]{16}) steps=(\d+)(?: vel=\S+ \S+ \S+)?$")  # vel: added by Task 9 fix round 1, not compared here

HEALTH_RANGE = (0.3, 0.95)
POWER_BELOW = 1.0

VARIANTS = (
	# (name, test file, tas_lockstep, the actor reads per load in the order the test file makes them)
	("1", "determinism", "1", ("at the script's end", "300 ticks later")),
	("auto", "determinism_auto", "0", ("at the script's end",)),
)


def actor_states(result):
	"""The (pos, health, power, game time) words of the actor lines of a run, in order."""
	states = []
	for line in result.lines("[tas_test] actor "):
		match = ACTOR_LINE.match(line)
		if match:
			states.append((match.group(2, 3, 4), match.group(5), match.group(6), match.group(7)))
	return states


def word_float(word):
	return struct.unpack("<f", struct.pack("<I", int(word, 16)))[0]


def reads_of(results, reads):
	"""{read: [state, ...]}: the actor lines of both runs, sorted by the read that printed them."""
	states = []
	for result in results:
		states += actor_states(result)
	grouped = dict((read, []) for read in reads)
	for index, state in enumerate(states):
		grouped[reads[index % len(reads)]].append(state)
	return len(states), grouped


def equal_check(prefix, results, reads, name, fields, describe):
	"""(ok, text): 6 lines per read whose words selected by fields are equal within the read."""
	count, grouped = reads_of(results, reads)
	text = prefix + name
	if count != 6 * len(reads):
		return False, "%s: %d of %d actor lines" % (text, count, 6 * len(reads))
	problems = []
	for read in reads:
		states = [fields(state) for state in grouped[read]]
		different = [index + 1 for index, state in enumerate(states) if state != states[0]]
		if different:
			problems.append("%s: line(s) %s differ from line 1: %s" % (read, ", ".join(str(i) for i in different),
				"; ".join(describe(state) for state in grouped[read])))
	if problems:
		return False, "%s: %s" % (text, " | ".join(problems))
	return True, text


def actor_check(prefix, results, reads):
	"""(ok, text): position, health and power equal within every read."""
	return equal_check(prefix, results, reads, "actor state equal", lambda state: state[:3],
		lambda state: "pos %s health %s power %s" % (" ".join(state[0]), state[1], state[2]))


def game_time_check(prefix, results, reads):
	"""(ok, text): the game time equal within every read (rule A5)."""
	return equal_check(prefix, results, reads, "game time equal", lambda state: state[3],
		lambda state: "gtime %s (%d ms)" % (state[3], int(state[3], 16)))


def range_check(prefix, results):
	"""(ok, text): the first actor line has health inside HEALTH_RANGE and power below POWER_BELOW."""
	states = actor_states(results[0]) if results else []
	text = prefix + "actor state in range"
	if not states:
		return False, "%s: no @actor line" % text
	health = word_float(states[0][1])
	power = word_float(states[0][2])
	problems = []
	if not HEALTH_RANGE[0] < health < HEALTH_RANGE[1]:
		problems.append("health %.4f (wanted %g to %g)" % (health, HEALTH_RANGE[0], HEALTH_RANGE[1]))
	if not power < POWER_BELOW:
		problems.append("power %.4f (wanted below %g)" % (power, POWER_BELOW))
	if problems:
		return False, "%s: %s" % (text, ", ".join(problems))
	return True, text


def run(h, options):
	h.install_scripts({"main.ltx": os.path.join(h.TESTS_DIR, "scripts", "main_fall.ltx")})
	h.install_saves({"tas_test_cnpp": "cnpptower"})
	for _, test, _, _ in VARIANTS:
		h.install_test(test, h.read_text(os.path.join(h.TESTS_DIR, test + ".txt")))
	checks = []
	for early in h.early_modes(options, "both"):
		for variant, test, lockstep, reads in VARIANTS:
			overrides = {
				"tas_replayer": "1",
				"tas_replayer_level_scripts": "0",
				"tas_replayer_saveloaded_default": "1",
				"tas_replayer_level_scripts_early": early,
				"tas_lockstep": lockstep,
				"tas_lockstep_auto": "1",
				"tas_strafebot": "0",
			}
			prefix = "early=%s lockstep=%s " % (early, variant)
			results = []
			checks += h.reload_checks(prefix, "determinism_lock%s_early%s" % (variant, early), test, overrides,
				("det_full", "det_quick1", "det_quick2"), results=results)
			states = actor_states(results[0]) if results else []
			if states:
				h.note("determinism early=%s lockstep=%s: health %.4f, power %.4f, game time %d ms (first actor line)"
					% (early, variant, word_float(states[0][1]), word_float(states[0][2]), int(states[0][3], 16)))
			checks.append(actor_check(prefix, results, reads))
			checks.append(game_time_check(prefix, results, reads))
			checks.append(range_check(prefix, results))
	return checks
