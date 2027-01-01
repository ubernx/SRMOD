"""The actor's contacts with the level mesh depend neither on other objects nor on earlier loads.

The level mesh collider keeps edge and vertex flags in one vector that every object shares
(tas_editor/TasEdMeshFlags.h). The proof switch "tas_editor_dev triflags_poison 1" makes every other
object the worst neighbour: after each of its collisions with the level mesh, every slot of the shared
vector carries every flag, so an actor collision that reads stale flags loses its edge and vertex
contacts.

One game, the Bar save and the user's Bar script as baseline_bar uses them (read only; the fixture
save tasdev_bar_south as tas_test_bar, tas_replayer_level_scripts 1, the strafebot on), early
autostart 1 (tools/tas_tests/mesh_flags.txt):
- T0: full load, replay with the poison off (trace flags_t0);
- T1: same-level load, replay with the poison on (trace flags_t1);
- T2: same-level load, replay with the poison off again (trace flags_t2).
Every replay is stopped 2000 ticks after its start, as in baseline_bar.

Checks: "neighbours' flags do not reach the actor" (T1 == T0), "a same-level load after a poisoned
run replays T0" (T2 == T0), and that the run finished undisturbed with three traces of RECORDS records
and the poison switched on once and off twice. With "tas_editor_dev triflags 0" (the engine's flags)
the first check fails; with the default mode both pass.
The second check is not a proof of the earlier-load case: it passed with "triflags 0" too (bar hunt
2), because the engine's own resizes cut the poisoned slots before T2's actor collides. That case
rests on the code (mode 1 clears the flags before every collision) and on bar hunt 1's dump.
"""
import os

NAME = "mesh_flags"
ORDER = 25

TRACES = ("flags_t0", "flags_t1", "flags_t2")
LABEL = "mesh_flags"

# As in baseline_bar: the script's first tick, the 2000 ticks of "@wait_frames 2000" and the tick of
# "tas_replayer_stop".
RECORDS = 2002


def run(h, options):
	h.install_saves({"tas_test_bar": "tasdev_bar_south"})
	h.install_test("mesh_flags", h.read_text(os.path.join(h.TESTS_DIR, "mesh_flags.txt")))
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "1",
		"tas_replayer_saveloaded_default": "0",
		"tas_replayer_level_scripts_early": "1",
		"tas_strafebot": "1",
	}, "mesh_flags")
	for name in TRACES:
		h.keep_trace(name, "stale")
	result = h.run_game()
	kept = dict((name, h.keep_trace(name, LABEL)) for name in TRACES)

	checks = []
	for text, a, b in (
			("neighbours' flags do not reach the actor (T1 == T0)", "flags_t0", "flags_t1"),
			("a same-level load after a poisoned run replays T0", "flags_t0", "flags_t2")):
		ok, line = h.identical_traces(kept[a], kept[b])
		checks.append((ok, text if ok else "%s: %s" % (text, line)))

	problems = []
	problem = h.run_problem(result)
	if problem:
		problems.append(problem)
	for name in TRACES:
		count = h.trace_records(kept[name])
		if count != RECORDS:
			problems.append("%s %s" % (name, "no trace" if count is None else "%d records" % count))
	on = len(result.lines("[tas_editor] dev triflags_poison 1"))
	off = len(result.lines("[tas_editor] dev triflags_poison 0"))
	if (on, off) != (1, 2):
		problems.append("poison switched on %d and off %d times, wanted 1 and 2" % (on, off))
	text = "mesh_flags run finished, three traces of %d records, poison on once and off twice" % RECORDS
	checks.append((not problems, text if not problems else "%s: %s" % (text, "; ".join(problems))))
	return checks
