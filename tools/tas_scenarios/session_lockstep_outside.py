"""A session says when the game outside the editor would replay its script without lockstep (Task 13
of plan 1, review finding B-I3; spec 7.7, 11.6, X3, X4).

A session simulates and verifies in lockstep. Outside the editor a script runs in lockstep only when
tas_lockstep is 1 to 4 or tas_lockstep_auto is on. The project tas_test_nls is
tools/tas_tests/scripts/tas_test_base.ltx in the private application-data script root. Two game
starts, the early autostart off:
- tas_lockstep 0 and tas_lockstep_auto 0: open, Edit, dump, "tas_lockstep_auto 1" (refused: the
  session owns the value it read at its open); "tas_editor_save" (the save's live run verifies and
  stores the verification), Edit, dump, close; open again, Edit, dump; "tas_editor_save" and its live
  run stopped by "tas_editor_pause" three frames after the save (the request waits through the live
  run's boot and stops it at its first frame; "@wait editor live" cannot see the run, the save's wait
  for its verification counts as a pending request), Edit, dump, close; the project browser with
  the project selected, dump, leave.
- tas_lockstep 0 and tas_lockstep_auto 1 (the game outside replays in lockstep): open, Edit, dump,
  close.

Checks: the first dump has the warning "outside the editor this script replays without lockstep";
the save's verification reads VERIFIED_LOCKSTEP_ONLY (the chip "VERIFIED (lockstep only)"), and its
stored environment ends with "nolockstep"; the stored verification is recognised at the second open
and reads VERIFIED_STORED_LOCKSTEP_ONLY (the chip "VERIFIED (lockstep only)"), not VERIFIED_STORED;
with the automatic mode on, the warning is gone and the verification stored under the other setting is
not taken (verify=NEVER). Fix round 1: "tas_lockstep_auto 1" typed in the session is refused and the
value stays off; the save whose live run was stopped under the stored lockstep-only verification
leaves it standing (no second "verification stored" line; the verification still reads
VERIFIED_STORED_LOCKSTEP_ONLY); the project browser says "Verified (lockstep only)".
"""
import os
import re

NAME = "session_lockstep_outside"
ORDER = 94

FIRST_TEST = """@log session_lockstep_outside first begin
@timeout 300
@wait_menu
tas_editor_open tas_test_nls
@wait editor edit
@log session_lockstep_outside open
tas_editor_dump
tas_lockstep_auto 1
tas_lockstep_auto
tas_editor_save
@wait editor edit
@log session_lockstep_outside saved
tas_editor_dump
tas_editor_close
@wait_menu
tas_editor_open tas_test_nls
@wait editor edit
@log session_lockstep_outside reopened
tas_editor_dump
tas_editor_save
@wait_frames 3
tas_editor_pause
@wait editor edit
@wait_frames 10
@log session_lockstep_outside stopped
tas_editor_dump
tas_editor_close
@wait_menu
tas_editor
@wait browser list
tas_editor_browser select tas_test_nls
@log session_lockstep_outside browser
tas_editor_browser dump
tas_editor_browser key esc
@wait browser closed
@wait_menu
@log session_lockstep_outside first end
@flush
quit
"""

SECOND_TEST = """@log session_lockstep_outside second begin
@timeout 200
@wait_menu
tas_editor_open tas_test_nls
@wait editor edit
@log session_lockstep_outside auto
tas_editor_dump
tas_editor_close
@wait_menu
@log session_lockstep_outside second end
@flush
quit
"""

WARNING = "[tas_editor] warning: outside the editor this script replays without lockstep"
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) ")
# The line ends with " pace=<real|fast>" since the verification's pace (plan 1 Task 12 fix round 3); the
# environment is what stands before it.
STORED_LINE = re.compile(r"^\[tas_editor\] verification stored hash=([0-9A-F]{8}) ticks=(\d+) finish=(-?\d+) env=(.*?)(?: pace=\S+)?$")


def config(auto):
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_lockstep_auto": auto,
		"tas_strafebot": "0",
		"tas_editor_verify_on_save": "1",
	}


def section(lines, marker):
	"""The lines after the marker line, up to the next marker of this scenario."""
	out = []
	inside = False
	for line in lines:
		if line.startswith("[tas_test] session_lockstep_outside "):
			inside = line.startswith(marker)
			continue
		if inside:
			out.append(line)
	return out


def verify_of(lines):
	for line in lines:
		m = VERIFY_LINE.match(line)
		if m:
			return m.group(1)
	return None


def run(h, options):
	target = os.path.join(h.APPDATA, "tas_scripts", "tas_test_nls.ltx")
	h.make_dirs(os.path.dirname(target))
	for path in (target, target + ".autosave", target + ".autosave.found", target + ".tmp"):
		if path not in h._added_files:
			h._added_files.append(path)
	h.write_text(target, h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	h.install_saves({"tas_test_base": "cnpptower"})
	checks = []

	h.install_test("session_lockstep_outside_first", FIRST_TEST)
	h.write_config(config("0"), "session_lockstep_outside_first")
	first = h.run_game(360)
	for line in first.lines("[tas_editor]"):
		if "warning" in line or "verif" in line or line.startswith("[tas_editor] error") or "refused" in line 				or line.startswith("[tas_editor] browser info") or line.startswith("[tas_editor] live"):
			h.note("first: " + line)
	problem = h.run_problem(first)
	if problem:
		checks.append((False, "session_lockstep_outside first start: %s" % problem))
	else:
		opened = section(first.log_lines, "[tas_test] session_lockstep_outside open")
		text = "session_lockstep_outside the warning says the game outside replays without lockstep"
		ok = WARNING in opened
		checks.append((ok, text if ok else "%s: no warning line" % text))

		saved = section(first.log_lines, "[tas_test] session_lockstep_outside saved")
		text = "session_lockstep_outside the save's verification reads VERIFIED (lockstep only)"
		verify = verify_of(saved)
		ok = verify == "VERIFIED_LOCKSTEP_ONLY"
		checks.append((ok, text if ok else "%s: verify=%s" % (text, verify)))

		stored = [STORED_LINE.match(line) for line in first.log_lines]
		stored = [m for m in stored if m]
		text = "session_lockstep_outside the stored environment carries the fact"
		ok = len(stored) >= 1 and stored[-1].group(4).endswith(" nolockstep")
		checks.append((ok, text if ok else "%s: %s" % (text, [m.group(0) for m in stored])))

		reopened = section(first.log_lines, "[tas_test] session_lockstep_outside reopened")
		text = "session_lockstep_outside a stored verification reads VERIFIED (lockstep only) too"
		verify = verify_of(reopened)
		ok = verify == "VERIFIED_STORED_LOCKSTEP_ONLY"
		checks.append((ok, text if ok else "%s: verify=%s" % (text, verify)))

		text = "session_lockstep_outside tas_lockstep_auto is refused in a session and stays off"
		refused = any(line.startswith("[tas_editor] refused: tas_lockstep_auto 1 ") and "while a session is open" in line for line in first.log_lines)
		shown = [line for line in first.log_lines if line.startswith("- tas_lockstep_auto ")]
		ok = refused and shown == ["- tas_lockstep_auto off"]
		checks.append((ok, text if ok else "%s: refused=%s %s" % (text, refused, shown)))

		stopped = section(first.log_lines, "[tas_test] session_lockstep_outside stopped")
		text = "session_lockstep_outside a stopped live run leaves the stored lockstep-only verification standing"
		verify = verify_of(stopped)
		ok = len(stored) == 1 and verify == "VERIFIED_STORED_LOCKSTEP_ONLY"
		checks.append((ok, text if ok else "%s: verify=%s stored=%s" % (text, verify, [m.group(0) for m in stored])))

		browser = section(first.log_lines, "[tas_test] session_lockstep_outside browser")
		info = [line for line in browser if line.startswith("[tas_editor] browser info 2 ")]
		text = "session_lockstep_outside the project browser says the verification holds for lockstep only"
		ok = len(info) == 1 and info[0].startswith("[tas_editor] browser info 2 Verified (lockstep only)")
		checks.append((ok, text if ok else "%s: %s" % (text, info)))

	h.install_test("session_lockstep_outside_second", SECOND_TEST)
	h.write_config(config("1"), "session_lockstep_outside_second")
	second = h.run_game(260)
	for line in second.lines("[tas_editor]"):
		if "warning" in line or "verif" in line or line.startswith("[tas_editor] error"):
			h.note("second: " + line)
	problem = h.run_problem(second)
	if problem:
		checks.append((False, "session_lockstep_outside second start: %s" % problem))
	else:
		auto = section(second.log_lines, "[tas_test] session_lockstep_outside auto")
		text = "session_lockstep_outside with tas_lockstep_auto on: no warning, the other setting's verification is not taken"
		verify = verify_of(auto)
		ok = WARNING not in auto and verify == "NEVER"
		checks.append((ok, text if ok else "%s: warning=%s verify=%s" % (text, WARNING in auto, verify)))
	return checks
