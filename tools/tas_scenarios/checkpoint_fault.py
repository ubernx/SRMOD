"""A checkpoint that does not reproduce its run is found, and the request is carried out by reload
(Task 12 of plan 1, spec 7.5, amendments K6, K13); the second mismatch of a session switches the
checkpoints off for that session only (fix round 1 of Task 12).

The project is tools/tas_tests/scripts/tas_test_moves.ltx on the test base save. One game start per
early mode: open, Edit, dump (the path hash); seek 200 (a run forward from tick 0 that records
checkpoints); "tas_editor_selftest fault body.lvel" (the next restore flips the lowest bit of the
physics body's linear velocity after writing it); seek 40 (a restore, the fault, the check); Edit,
dump, sample 40, @actor; "tas_editor_selftest model" (the toasts raised since the last look, and
ActorAtPlayhead through the model). Then the second mismatch: seek 200, the fault again, seek 40, "tas_editor_selftest model".
Close, open again: dump, sample 0, @actor; seek 200, seek 40; close. In early start mode 1 every seek
40 is a seek 60 (fix round 2, M9: a stored state must lie between the restored tick and the target).

Checks:
- [fault detected]: the log has a "checkpoint mismatch at tick" line, the session ends in Edit
  with playhead=40, the @actor words equal sample 40, the path hash, the status and the verification
  are those of the first dump, and the dump's checkpoint line says mismatches=1 enabled=1.
- [a toast is raised and the model gives the actor's place]: after the first mismatch the line
  "toast raised kind=2 checkpoint mismatch at tick" and "model actor_at_playhead=1". The toast is looked
  at, not taken (fix round 4): the shell takes every toast in the frame it arrives, for the user.
- [a second mismatch switches checkpoints off for this session]: the second mismatch line ends with
  ": checkpoints are off for this session", its toast is raised, the dump after it says
  mismatches=2 enabled=0 and the status of the first dump.
- [a new session has its checkpoints]: after the second open the actor equals sample 0 (in early
  start mode 1 the dump says actor_at_playhead=0 instead: since fix round 3 a return to a tick only a
  reload reaches waits) and the dump's playhead is 0, the first run's line says enabled=1, and the seek
  to 40 restores a checkpoint.
"""
import os
import re

NAME = "checkpoint_fault"
ORDER = 96

FIELD = "body.lvel"

TEST = """@log checkpoint_fault begin
@timeout 600
@wait_menu
tas_editor_open tas_test_moves
@wait editor edit
tas_editor_dump
tas_editor_seek 200
@wait editor edit
tas_editor_selftest fault %(field)s
tas_editor_seek %(seek)s
@wait editor edit
tas_editor_dump
tas_editor_sample %(seek)s
@actor
tas_editor_selftest model
@log second begin
tas_editor_seek 200
@wait editor edit
tas_editor_selftest fault %(field)s
tas_editor_seek %(seek)s
@wait editor edit
tas_editor_dump
tas_editor_selftest model
@log second end
tas_editor_close
@wait_menu
@log reopen begin
tas_editor_open tas_test_moves
@wait editor edit
tas_editor_dump
tas_editor_sample 0
@actor
tas_editor_seek 200
@wait editor edit
tas_editor_seek %(seek)s
@wait editor edit
@log reopen end
tas_editor_close
@wait_menu
@log checkpoint_fault end
@flush
quit
"""

SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) pos=(\S+ \S+ \S+) vel=(\S+ \S+ \S+) yaw=\S+ pitch=\S+ health=(\S+) power=(\S+) ")
ACTOR_LINE = re.compile(r"^\[tas_test\] actor tick=\d+ pos=(\S+ \S+ \S+) health=(\S+) power=(\S+) gtime=\S+ steps=\d+ vel=(\S+ \S+ \S+)$")
STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=(\S+) ")
PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=(\d+) ")
STATUS_LINE = re.compile(r"^\[tas_editor\] path ticks=\d+ hash=\S+ status=(\S+) ")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) ")
COUNT_LINE = re.compile(r"^\[tas_editor\] checkpoints count=\d+ bytes=\d+ mismatches=(\d+) enabled=(\d)$")
FIELDS = ("pos", "vel", "health", "power")
MISMATCH = "[tas_editor] checkpoint mismatch at tick"
OFF = ": checkpoints are off for this session"
TOAST = "[tas_editor] toast raised kind=2 checkpoint mismatch at tick"


def seek_tick(early):
	"""The seek by checkpoint: a stored state must lie between the restored tick and the target (fix round 2,
	M9). In the early start mode the first checkpoint lies at 28 and the next at 41, so 40 goes by reload there."""
	return "40" if early == "0" else "60"


def section(log, begin, end):
	"""The lines from the marker begin (None: the start) to the marker end (None: the end)."""
	out = []
	inside = begin is None
	for line in log:
		if begin is not None and line == "[tas_test] " + begin:
			inside = True
			continue
		if end is not None and line == "[tas_test] " + end:
			break
		if inside:
			out.append(line)
	return out


def actor_equals_sample(lines):
	"""[] when the first sample line and the first @actor line of lines agree, else what differs."""
	samples = [m for m in (SAMPLE_LINE.match(l) for l in lines) if m]
	actors = [m for m in (ACTOR_LINE.match(l) for l in lines) if m]
	if not samples or not actors:
		return ["samples %d actor lines %d" % (len(samples), len(actors))]
	s = {"pos": samples[0].group(2), "vel": samples[0].group(3), "health": samples[0].group(4), "power": samples[0].group(5)}
	a = {"pos": actors[0].group(1), "health": actors[0].group(2), "power": actors[0].group(3), "vel": actors[0].group(4)}
	return ["%s sample %s actor %s" % (f, s[f], a[f]) for f in FIELDS if s[f] != a[f]]


def run(h, options):
	h.install_appdata_script("tas_test_moves.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_moves.ltx")))
	h.install_saves({"tas_test_base": "cnpptower"})
	checks = []
	for early in h.early_modes(options, "both"):
		prefix = "early=%s " % early
		test = "checkpoint_fault_early%s" % early
		h.install_test(test, TEST % {"field": FIELD, "seek": seek_tick(early)})
		h.write_config({
			"tas_replayer": "1",
			"tas_replayer_level_scripts": "0",
			"tas_replayer_saveloaded_default": "1",
			"tas_replayer_level_scripts_early": early,
			"tas_lockstep": "0",
			"tas_strafebot": "0",
		}, test)
		result = h.run_game(600)
		for line in result.lines("[tas_editor]"):
			h.note("%s%s" % (prefix, line))
		problem = h.run_problem(result)
		log = result.log_lines
		first = section(log, None, "second begin")
		second = section(log, "second begin", "second end")
		reopen = section(log, "reopen begin", "reopen end")
		names = ("fault detected", "a toast is raised and the model gives the actor's place",
			"a second mismatch switches checkpoints off for this session", "a new session has its checkpoints")
		if problem:
			checks += [(False, "%s%s: %s" % (prefix, name, problem)) for name in names]
			continue

		text = prefix + names[0]
		mismatch = [l for l in first if l.startswith(MISMATCH)]
		states = [m.group(1) for m in (STATE_LINE.match(l) for l in first) if m]
		paths = [m.group(2) for m in (PATH_LINE.match(l) for l in first) if m]
		heads = [int(m.group(1)) for m in (PLAYHEAD_LINE.match(l) for l in first) if m]
		bad = []
		if not mismatch:
			bad.append("no mismatch line")
		if len(states) < 2 or states[-1] != "edit" or len(heads) < 2 or heads[-1] != int(seek_tick(early)):
			bad.append("states %s playheads %s" % (states, heads))
		if len(paths) < 2 or paths[0] != paths[-1]:
			bad.append("path hashes %s" % paths)
		bad += actor_equals_sample(first)
		# After the fallback the status and the verification are those before the fault, and the
		# session counts one mismatch (fix round 2, M10).
		statuses = [m.group(1) for m in (STATUS_LINE.match(l) for l in first) if m]
		verifies = [m.groups() for m in (VERIFY_LINE.match(l) for l in first) if m]
		counts = [m.groups() for m in (COUNT_LINE.match(l) for l in first) if m]
		if len(statuses) < 2 or statuses[-1] != statuses[0] or len(verifies) < 2 or verifies[-1] != verifies[0]:
			bad.append("statuses %s verifications %s" % (statuses, verifies))
		if not counts or counts[-1] != ("1", "1"):
			bad.append("counts %s" % counts)
		checks.append((not bad, "%s (%s; status %s, verify %s, mismatches=1 enabled=1)" % (text, mismatch[0], statuses[-1], verifies[-1][0]) if not bad else "%s: %s" % (text, "; ".join(bad))))

		text = prefix + names[1]
		toasts = [l for l in first if l.startswith(TOAST)]
		places = [l for l in first if l.startswith("[tas_editor] model actor_at_playhead=")]
		ok = bool(toasts) and places == ["[tas_editor] model actor_at_playhead=1"]
		checks.append((ok, "%s (%s)" % (text, toasts[0]) if ok else "%s: toasts %s, places %s" % (text, toasts, places)))

		text = prefix + names[2]
		mismatch = [l for l in second if l.startswith(MISMATCH)]
		toasts = [l for l in second if l.startswith(TOAST)]
		counts = [m.groups() for m in (COUNT_LINE.match(l) for l in second) if m]
		statuses = [m.group(1) for m in (STATUS_LINE.match(l) for l in log) if m]
		ok = len(mismatch) == 1 and mismatch[0].endswith(OFF) and len(toasts) == 1 and toasts[0].endswith("checkpoints are off for this session") 			and counts[-1:] == [("2", "0")] and len(statuses) >= 3 and statuses[2] == statuses[0]
		checks.append((ok, "%s (%s; mismatches=2 enabled=0)" % (text, mismatch[0]) if ok else "%s: mismatch lines %s, toasts %s, counts %s, statuses %s" % (text, mismatch, toasts, counts, statuses)))

		text = prefix + names[3]
		# In the early start mode tick 0 is reload-only, and the opening's return there waits until the
		# world is needed (fix round 3, P3): the dump says the actor is not at the playhead.
		if early == "1":
			at = [l for l in reopen if l.startswith("[tas_editor] actor_at_playhead=")]
			bad = [] if at[:1] == ["[tas_editor] actor_at_playhead=0"] else ["actor_at_playhead lines %s" % at[:1]]
		else:
			bad = actor_equals_sample(reopen)
		heads = [int(m.group(1)) for m in (PLAYHEAD_LINE.match(l) for l in reopen) if m]
		counts = [l for l in reopen if l.startswith("[tas_editor] checkpoints count=")]
		restored = [l for l in reopen if l.startswith("[tas_editor] checkpoint restored") and l.endswith("for seek %s" % seek_tick(early))]
		if heads[:1] != [0]:
			bad.append("playheads %s" % heads)
		if not counts or not counts[0].endswith("enabled=1"):
			bad.append("checkpoint lines %s" % counts[:2])
		if not restored:
			bad.append("no restore for seek %s" % seek_tick(early))
		checks.append((not bad, "%s (%s; %s)" % (text, counts[0], restored[0]) if not bad else "%s: %s" % (text, "; ".join(bad))))
	return checks
