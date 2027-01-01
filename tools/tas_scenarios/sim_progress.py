"""A re-simulation reports its progress (fix round 3 of Task 12 of plan 1, play test finding P15: the
chip read "SIMULATING 0 %" to the end of every run).

The progress is the run's tick against the last known horizon: the horizon of the run before, or at
the open the last tick of the script's stored path. The project is tools/tas_tests/scripts/
tas_test_base.ltx (723 samples, horizon tick 722). One game start in early start mode 0: open,
Edit, dump; between two markers "tas_editor_load_text tas_test_base_wait.ltx" (a wait at tick 113
changed: a re-simulation by checkpoint from tick 75 to the end) and twenty times one frame and a
dump; Edit; dump.

Check "a re-simulation reports its progress": the dumps taken while the state is "simulating" show a
progress above 0 and below 100 at least once, never above 99 and never falling; the dump after the
run shows 100.
"""
import os
import re

NAME = "sim_progress"
ORDER = 97

FRAMES = 20

TEST = ("""@log sim_progress begin
@timeout 240
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_dump
@log edit begin
tas_editor_load_text tas_test_base_wait.ltx
""" + "@wait_frames 1\ntas_editor_dump\n" * FRAMES + """@wait editor edit
@log edit end
tas_editor_dump
tas_editor_close
@wait_menu
@log sim_progress end
@flush
quit
""")

STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
PROGRESS_LINE = re.compile(r"^\[tas_editor\] progress=(\d+)$")


def between(lines, begin, end):
	inside = None
	for line in lines:
		if inside is None and line.startswith(begin):
			inside = []
		elif inside is not None and line.startswith(end):
			return inside
		elif inside is not None:
			inside.append(line)
	return None


def dumps(lines):
	"""(state, progress) of every dump in lines, in order."""
	out = []
	state = None
	for line in lines:
		m = STATE_LINE.match(line)
		if m:
			state = m.group(1)
			continue
		m = PROGRESS_LINE.match(line)
		if m and state is not None:
			out.append((state, int(m.group(1))))
			state = None
	return out


def run(h, options):
	h.install_appdata_script("tas_test_base.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	h.install_appdata_file(os.path.join(h.appdata_tests_dir(), "tas_test_base_wait.ltx"),
		h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base_wait.ltx")))
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test(NAME, TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, NAME)
	result = h.run_game(240)
	for line in result.lines("[tas_editor]"):
		if not line.startswith("[tas_editor] node "):
			h.note(line)
	problem = h.run_problem(result)
	name = "a re-simulation reports its progress"
	during = between(result.log_lines, "[tas_test] edit begin", "[tas_test] edit end")
	after = between(result.log_lines, "[tas_test] edit end", "[tas_test] sim_progress end")
	if problem or during is None or after is None:
		return [(False, "%s: %s" % (name, problem or "markers missing"))]
	running = [p for s, p in dumps(during) if s == "simulating"]
	final = [p for s, p in dumps(after)]
	ok = (any(0 < p < 100 for p in running) and all(p <= 99 for p in running) and running == sorted(running)
		and final[:1] == [100])
	detail = "while simulating %s, after %s" % (running, final[:1])
	return [(ok, "%s (%s)" % (name, detail) if ok else "%s: %s" % (name, detail))]
