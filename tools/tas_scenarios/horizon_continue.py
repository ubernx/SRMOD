"""A prediction does not depend on how it was computed: a path that was stopped and continued has the
stall horizon of a run straight through (fix round 4 of Task 12 of plan 1, M2 of fix round 2).

The project tas_test_stall (written by this scenario) on the test base save: "waitPH(5)", then
"airborne()", which the actor standing on the ground never resolves: after the actor has been at rest
for 50 samples the wait is a stall (spec 7.6), well before the stall time. The stall begins before
both stop boundaries of the continued run below.

One game start, early start mode 0: open, Edit, dump (the opening's run straight to the stall);
"tas_editor_limit 30" and a seek to the end (the run stops at the work-range end, tick 30, inside the
rest); dump; "tas_editor_limit off" between markers (the work range grows: the kept samples are
compared up to the path's end, a stop at a target there, and the run goes on to its horizon); dump.

Check [a stopped and continued path has the horizon of a straight run]: the work-range end stood at
tick 30, and after "limit off" the path's ticks, hash, status, horizon, horizon tick and reason are
those of the opening's dump, with no "re-run differs" line.
"""
import re

NAME = "horizon_continue"
ORDER = 88

SCRIPT = """; Written by tools/tas_scenarios/horizon_continue.py: a wait the actor at rest never resolves.

[script_stats]
script_type = default
save_name = tas_test_base

[script_event]
waitPH(5)
airborne()
-forward
"""

TEST = """@log horizon_continue begin
@timeout 300
@wait_menu
tas_editor_open tas_test_stall
@wait editor edit
tas_editor_dump
tas_editor_limit 30
tas_editor_seek 100000
@wait editor edit
tas_editor_dump
@log grow begin
tas_editor_limit off
@wait editor edit
@log grow end
tas_editor_dump
tas_editor_close
@wait_menu
@log horizon_continue end
@flush
quit
"""

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=(\S+) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=")
DIFFERS = "[tas_editor] warning: re-run differs"


def section(log, begin, end):
	out = None
	for line in log:
		if out is None and line == "[tas_test] " + begin:
			out = []
		elif out is not None and line == "[tas_test] " + end:
			return out
		elif out is not None:
			out.append(line)
	return None


def run(h, options):
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_appdata_script("tas_test_stall.ltx", SCRIPT)
	h.install_test("horizon_continue", TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, "horizon_continue")
	result = h.run_game(300)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	log = result.log_lines
	text = "a stopped and continued path has the horizon of a straight run"
	grow = section(log, "grow begin", "grow end")
	paths = [m.groups() for m in (PATH_LINE.match(l) for l in log) if m]
	if problem or grow is None or len(paths) < 3:
		return [(False, "%s: %s" % (text, problem or "markers %s, dumps %d" % (grow is not None, len(paths))))]
	straight, stopped, grown = paths[0], paths[1], paths[2]
	bad = []
	if straight[3] != "stall":
		bad.append("the opening's horizon is %s, not a stall: %s" % (straight[3], straight))
	if stopped[3] != "limit" or stopped[4] != "30":
		bad.append("the work-range end: %s" % (stopped,))
	if grown != straight:
		bad.append("continued %s, straight %s" % (grown, straight))
	bad += [l for l in grow if l.startswith(DIFFERS)][:1]
	return [(not bad, "%s (%s; work range %s %s)" % (text, grown[:6], stopped[3], stopped[4]) if not bad else "%s: %s" % (text, "; ".join(bad)))]
