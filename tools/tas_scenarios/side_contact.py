"""What stands next to the actor does not change its path.

A dynamic object or an NPC inside the actor's cap sphere or a restrictor sets a side contact on the
actor's character without a joint, and an NPC's collision probe between two ticks does the same; the
engine then counts every mesh contact of the actor's next step with friction 1, and the actor's friction
factor, the control force and the side friction grow (tas_editor/TasEdSideContact.h). The proof switch
"tas_editor_dev sidecontact_poison <from_tick> <to_tick>" is the worst neighbour: on every tick of the
range, one contact of the actor's stalker restrictor is handed to the actor's character once between two
ticks and once inside the tick's step, through the code a neighbour's contact takes.

One game, the Bar save and the user's Bar script as baseline_bar uses them (read only; the fixture
save tasdev_bar_south as tas_test_bar, tas_replayer_level_scripts 1, the strafebot on), early
autostart 1 (tools/tas_tests/side_contact.txt). The rule is an option of the dev host, off by
default; the test text switches it on with "tas_editor_dev sidecontact 1" before its runs:
- T0: full load, replay without the poison (trace side_t0);
- T1: same-level load, replay with the poison on ticks 300 to 400 (trace side_t1).
Every replay is stopped 2000 ticks after its start, as in baseline_bar.

Checks: "a neighbour's presence does not change the actor's path (T1 == T0)", and that the run
finished undisturbed with two traces of RECORDS records, the poison switched on once and off twice and
its contacts seen in T1. They prove the option: with the test text's line set to
"tas_editor_dev sidecontact 0" (the engine as it is) the first check fails; with 1 both pass.
"""
import os

NAME = "side_contact"
ORDER = 26

TRACES = ("side_t0", "side_t1")
LABEL = "side_contact"

# As in baseline_bar: the script's first tick, the 2000 ticks of "@wait_frames 2000" and the tick of
# "tas_replayer_stop".
RECORDS = 2002


def run(h, options):
	h.install_saves({"tas_test_bar": "tasdev_bar_south"})
	h.install_test("side_contact", h.read_text(os.path.join(h.TESTS_DIR, "side_contact.txt")))
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "1",
		"tas_replayer_saveloaded_default": "0",
		"tas_replayer_level_scripts_early": "1",
		"tas_strafebot": "1",
	}, "side_contact")
	for name in TRACES:
		h.keep_trace(name, "stale")
	result = h.run_game()
	kept = dict((name, h.keep_trace(name, LABEL)) for name in TRACES)

	checks = []
	ok, line = h.identical_traces(kept["side_t0"], kept["side_t1"])
	text = "a neighbour's presence does not change the actor's path (T1 == T0)"
	checks.append((ok, text if ok else "%s: %s" % (text, line)))

	problems = []
	problem = h.run_problem(result)
	if problem:
		problems.append(problem)
	for name in TRACES:
		count = h.trace_records(kept[name])
		if count != RECORDS:
			problems.append("%s %s" % (name, "no trace" if count is None else "%d records" % count))
	on = len(result.lines("[tas_editor] dev sidecontact_poison 300 400"))
	off = len(result.lines("[tas_editor] dev sidecontact_poison off"))
	if (on, off) != (1, 2):
		problems.append("poison switched on %d and off %d times, wanted 1 and 2" % (on, off))
	seen = len([l for l in result.lines("[tas_editor] side contact") if "by=poison" in l])
	if not seen:
		problems.append("no side contact line of the poison")
	text = "side_contact run finished, two traces of %d records, poison on once and off twice, its contacts seen" % RECORDS
	checks.append((not problems, text if not problems else "%s: %s" % (text, "; ".join(problems))))
	return checks
