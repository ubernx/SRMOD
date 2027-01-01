"""A wait that cannot resolve ends the simulation at a stall horizon (Task 9 of plan 1, spec 7.6).

tas_editor_stall_seconds 3; the project tools/tas_tests/scripts/tas_test_stall.ltx is
"+forward; waitPH(20); zone(0, 1000, 0 | 1, 1, 1, 0, 0); -forward", a zone far away from the
start. Checks: the dump shows horizon=stall with a reason that names the zone wait, and the zone node
reads tick=-1 (a node's tick is the tick on which its wait resolved: fix round 1 of Task 9, ruling 1);
the test driver finished within its timeout.
"""
import os
import re

NAME = "sim_stall"
ORDER = 86

TEST = """@log sim_stall begin
@timeout 240
@wait_menu
tas_editor_stall_seconds 3
tas_editor_open tas_test_stall
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log sim_stall end
@flush
quit
"""

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=\S+ status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=(-?\d+) tick=(-?\d+) text=(.*)$")


def run(h, options):
	target = os.path.join(h.APPDATA, "tas_scripts", "tas_test_stall.ltx")
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_stall.ltx")))
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test("sim_stall", TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, "sim_stall")
	result = h.run_game()
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	checks = []
	text = "stall horizon"
	paths = [m for m in (PATH_LINE.match(line) for line in result.lines("[tas_editor] path ")) if m]
	zones = [m for m in (NODE_LINE.match(line) for line in result.lines("[tas_editor] node ")) if m and m.group(4).startswith("zone(")]
	if problem or not paths or not zones:
		checks.append((False, "%s: %s" % (text, problem or "paths %d zone nodes %d" % (len(paths), len(zones)))))
	else:
		# A node's tick is the tick on which its wait resolved; the zone wait never resolves.
		ok = paths[0].group(3) == "stall" and "zone(" in paths[0].group(5) and int(zones[0].group(3)) == -1
		checks.append((ok, "%s (reason=%s)" % (text, paths[0].group(5)) if ok else "%s: %s / %s" % (text, paths[0].group(0), zones[0].group(0))))
	text = "driver finished"
	ok = result.driver_finished() and not problem
	checks.append((ok, text if ok else "%s: %s" % (text, problem or "no done line")))
	return checks
