"""A session keeps its program (Task 13 of plan 1, review findings B-I2, B minors 12 and 14; spec R1,
R5, F3).

The project is tas_test_base (the baseline script as a default script on the harness's copy of the
user's cnpptower save), the early autostart off. One game start:
- In the main menu, before the session: "tas_replayer_exec" alone prints the console's status line
  "- tas_replayer_exec ..." as without the guard (fix round 1: the guard takes the inner command's
  flags for the form without an argument).
- "tas_editor_open tas_test_base" and, in the same frame, "tas_editor_dev stop_program 100": the
  first run's program is stopped after the sample of tick 100 by something the session did not ask
  for, as a console command or a key would stop it. The dump's path line must read
  status=PREDICTED_TO horizon=stall horizon_tick=100 reason=program stopped at tick 100, not a run to
  the time limit.
- In Edit: "tas_replayer_reload", "tas_replayer_exec", "tas_replayer_level_scripts_early 1" and
  "tas_trace <name>" are typed. The first three are refused with a reason ("[tas_editor] refused:
  <command> ... while a session is open ..."); the early start mode stays off; "tas_trace" says why
  nothing is armed. A second dump shows the same path as the first.
- Fix round 1, a foreign stop on the last tick of a seek: "tas_editor_dev stop_program 46" and
  "tas_editor_seek 47". The run that the seek makes runs ticks up to 46 (the world then stands at
  47), and the stop after the sample of 46 is settled on that tick, before the target ends it: the
  dump reads horizon=stall horizon_tick=46 reason=program stopped at tick 46. A seek to 20 after it
  leaves that path as it is.
- Fix round 1, a save whose live run is refused: "tas_editor_dev save_absent 1" (the session's save
  looks absent to the check before a reload) and "tas_editor_save" (tas_editor_verify_on_save 1): the
  live run of the save's verification is refused ("[tas_editor] refused: the save ... does not exist
  any more"), and the save's wait for its verification ends ("[tas_editor] verification not made: the
  live run was refused") instead of waiting for a live run that never comes.
"""
import os
import re

NAME = "session_program_guard"
ORDER = 82

TEST = """@log session_program_guard begin
@timeout 260
@wait_menu
@log session_program_guard menu
tas_replayer_exec
@wait_frames 2
@log session_program_guard open
tas_editor_open tas_test_base
tas_editor_dev stop_program 100
@wait editor edit
@log session_program_guard first
tas_editor_dump
tas_replayer_reload
tas_replayer_exec "waitMS(1)"
tas_replayer_level_scripts_early 1
tas_replayer_level_scripts_early
tas_trace tas_test_guard
@wait_frames 5
@log session_program_guard second
tas_editor_dump
tas_editor_dev stop_program 46
tas_editor_seek 47
@wait editor edit
@wait_frames 3
@log session_program_guard seek
tas_editor_dump
tas_editor_seek 20
@wait editor edit
@wait_frames 3
@log session_program_guard after
tas_editor_dump
tas_editor_dev save_absent 1
tas_editor_save
@wait_frames 10
@wait editor edit
@wait_frames 10
@log session_program_guard absent
tas_editor_dump
tas_editor_dev save_absent 0
tas_editor_close
@wait_menu
@log session_program_guard end
@flush
quit
"""

CONFIG = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "0",
	"tas_replayer_saveloaded_default": "1",
	"tas_replayer_level_scripts_early": "0",
	"tas_lockstep": "0",
	"tas_strafebot": "0",
	"tas_editor_verify_on_save": "1",
}

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=")


def path_after(lines, marker):
	"""The first dump's path line after the marker line."""
	inside = False
	for line in lines:
		if line.startswith("[tas_test] session_program_guard "):
			inside = line.startswith(marker)
			continue
		m = PATH_LINE.match(line)
		if inside and m:
			return m
	return None


def run(h, options):
	target = os.path.join(h.APPDATA, "tas_scripts", "tas_test_base.ltx")
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test(NAME, TEST)
	h.write_config(CONFIG, NAME)
	result = h.run_game(timeout_s=320)
	for line in result.log_lines:
		if line.startswith("[tas_editor] path ") or "refused" in line or line.startswith("[tas_trace]") \
				or "stop_program" in line or line.startswith("- tas_replayer_level_scripts_early") 				or line.startswith("- tas_replayer_exec") or "verification" in line or "save_absent" in line:
			h.note(line)
	checks = []
	problem = h.run_problem(result)
	if problem:
		return [(False, "session_program_guard: %s" % problem)]

	first = path_after(result.log_lines, "[tas_test] session_program_guard first")
	text = "session_program_guard a foreign stop ends the prediction at its tick"
	if not first:
		checks.append((False, "%s: no path line" % text))
	else:
		ok = first.group(3) == "PREDICTED_TO" and first.group(4) == "stall" and first.group(5) == "100" \
			and first.group(6) == "program stopped at tick 100"
		checks.append((ok, text if ok else "%s: %s" % (text, first.group(0))))

	for command in ("tas_replayer_reload", "tas_replayer_exec", "tas_replayer_level_scripts_early"):
		text = "session_program_guard %s is refused in a session" % command
		ok = any(line.startswith("[tas_editor] refused: %s " % command) and "while a session is open" in line for line in result.log_lines)
		checks.append((ok, text if ok else "%s: no refusal line" % text))

	text = "session_program_guard the early start mode stays off"
	shown = [line for line in result.log_lines if line.startswith("- tas_replayer_level_scripts_early ")]
	ok = shown == ["- tas_replayer_level_scripts_early off"]
	checks.append((ok, text if ok else "%s: %s" % (text, shown)))

	text = "session_program_guard tas_trace says why nothing is armed"
	ok = any(line.startswith("[tas_trace] not armed: an editor session is open") for line in result.log_lines)
	checks.append((ok, text if ok else "%s: no line" % text))

	second = path_after(result.log_lines, "[tas_test] session_program_guard second")
	text = "session_program_guard the path is unchanged after the refused commands"
	ok = bool(first and second and first.group(1) == second.group(1) and first.group(2) == second.group(2))
	checks.append((ok, text if ok else "%s: %s / %s" % (text, first and first.group(0), second and second.group(0))))

	menu = section(result.log_lines, "[tas_test] session_program_guard menu")
	text = "session_program_guard tas_replayer_exec alone prints the console's status line"
	ok = any(line.startswith("- tas_replayer_exec") for line in menu)
	checks.append((ok, text if ok else "%s: %s" % (text, menu)))

	seek = path_after(result.log_lines, "[tas_test] session_program_guard seek")
	after = path_after(result.log_lines, "[tas_test] session_program_guard after")
	text = "session_program_guard a foreign stop on the last tick of a seek ends the prediction there"
	ok = bool(seek and seek.group(4) == "stall" and seek.group(5) == "46" and seek.group(6) == "program stopped at tick 46"
		and after and after.group(1) == seek.group(1) and after.group(2) == seek.group(2) and after.group(6) == seek.group(6))
	checks.append((ok, text if ok else "%s: %s / %s" % (text, seek and seek.group(0), after and after.group(0))))

	absent = section(result.log_lines, "[tas_test] session_program_guard absent")
	text = "session_program_guard a save whose live run is refused ends its wait for the verification"
	refused = any(line.startswith("[tas_editor] refused: the save ") and "does not exist any more" in line for line in result.log_lines)
	ended = any(line == "[tas_editor] verification not made: the live run was refused" for line in result.log_lines)
	ok = refused and ended
	checks.append((ok, text if ok else "%s: refused=%s ended=%s" % (text, refused, ended)))
	return checks


def section(lines, marker):
	"""The lines after the marker line, up to the next marker of this scenario."""
	out = []
	inside = False
	for line in lines:
		if line.startswith("[tas_test] session_program_guard "):
			inside = line.startswith(marker)
			continue
		if inside:
			out.append(line)
	return out
