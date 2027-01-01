"""A reset by reload reproduces the recorded path sample for sample (Task 9 of plan 1, spec 7.8,
amendments F12, K10).

The project is tools/tas_tests/scripts/tas_test_base.ltx (see session_basic). Per autostart mode
one game start: open the project from the menu, Edit, seek to tick 722 (a session opens on tick 0 and
a reset runs to the playhead, so without the seek no tick would be compared), tas_editor_hash; tas_editor_reset, Edit,
hash; tas_editor_sim render, tas_editor_reset, Edit, hash. A reset reloads the attached save on its
own level (the same-level Game:QuickLoad boot), takes the start over again and re-runs to the
playhead, comparing every re-run sample with the recorded one.

After the render-mode reset the device is reset in Edit ("vid_restart", task 14 of plan 3, finding
S1-08: the session cancels the precache that a device reset starts, a precache would turn the frames
of a frozen run into Pass frames with the camera sweep), then another reset and the hash.

Checks per mode: the four hashes are equal and three "re-run identical" lines exist after the first
hash (the opening's return to tick 0 by reload in the early start mode has its own), no "re-run
differs" line; the render-mode reset is identical as well; the reset after the device reset is
identical, with the same hash.
"""
import os
import re

NAME = "session_reset"
ORDER = 83

TEST = """@log session_reset begin
@timeout 300
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_seek 722
@wait editor edit
tas_editor_hash
tas_editor_reset
@wait editor edit
tas_editor_hash
@log session_reset render
tas_editor_sim render
tas_editor_reset
@wait editor edit
tas_editor_hash
@log session_reset vid_restart
vid_restart
@wait_frames 120
tas_editor_dev precache
tas_editor_reset
@wait editor edit
tas_editor_hash
tas_editor_dump
tas_editor_close
@wait_menu
@log session_reset end
@flush
quit
"""

HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=([0-9A-F]{8})$")


def install_appdata_script(h, relative, source):
	target = os.path.join(h.APPDATA, "tas_scripts", relative)
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, h.read_text(source))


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
	install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.install_saves({"tas_test_base": "cnpptower"})
	c = h.scenario_helper("rerun_common")
	checks = []
	for early in h.early_modes(options, "both"):
		prefix = "session_reset early=%s " % early
		test = "session_reset_early%s" % early
		h.install_test(test, TEST)
		h.write_config(overrides(early), test)
		result = h.run_game(300)
		for line in result.lines("[tas_editor]"):
			h.note("early=%s: %s" % (early, line))
		problem = h.run_problem(result)
		hashes = [HASH_LINE.match(line) for line in result.lines("[tas_editor] hash ")]
		hashes = [m.group(1) + " " + m.group(2) for m in hashes if m]
		# The re-runs of the two resets: after the first hash. Since fix round 1 of Task 12 the opening in the
		# early start mode returns the actor to tick 0 by reload, which logs its own "re-run identical ticks=0".
		log = result.log_lines
		first_hash = [i for i, line in enumerate(log) if line.startswith("[tas_editor] hash ")]
		after_open = log[first_hash[0]:] if first_hash else log
		identical = [line for line in after_open if line.startswith("[tas_editor] re-run identical")]
		differs = result.lines("[tas_editor] warning: re-run differs")

		text = prefix + "reset reproduces the path"
		if problem:
			checks.append((False, "%s: %s" % (text, problem)))
		elif len(hashes) != 4 or len(set(hashes)) != 1:
			checks.append((False, "%s: hashes %s" % (text, hashes)))
		elif c.empty_reruns(identical):
			checks.append((False, "%s: a re-run compared no tick (%s)" % (text, c.empty_reruns(identical))))
		elif len(identical) != 3 or differs:
			checks.append((False, "%s: %d identical lines, differs %s" % (text, len(identical), differs)))
		else:
			checks.append((True, "%s (%s; %s)" % (text, hashes[0], "; ".join(l.split("] ", 1)[1] for l in identical))))

		text = prefix + "render mode reproduces the path"
		log = result.log_lines
		marker = [i for i, line in enumerate(log) if line.startswith("[tas_test] session_reset render")]
		later = [line for line in log[marker[0]:]] if marker else []
		ok = not problem and any(line.startswith("[tas_editor] re-run identical") for line in later) and not c.empty_reruns(later) \
			and not any(line.startswith("[tas_editor] warning: re-run differs") for line in later) \
			and len(hashes) == 4 and hashes[2] == hashes[0]
		checks.append((ok, text if ok else "%s: %s" % (text, problem or "no identical re-run after the switch to render")))

		text = prefix + "a device reset in a session starts no precache"
		marker = [i for i, line in enumerate(log) if line.startswith("[tas_test] session_reset vid_restart")]
		later = log[marker[0]:] if marker else []
		# The countdown itself, 120 frames after the device reset: a precache it started would still be
		# pending (a hold frame of Edit leaves the countdown alone, and the next reset's reload starts a
		# precache of its own, so the hash and the re-run alone cannot tell).
		precache = [line for line in later if line.startswith("[tas_editor] dev precache=")]
		resets = [line for line in later if line.startswith("[tas_editor] re-run identical") or line.startswith("[tas_editor] warning: re-run differs")]
		ok = (not problem and bool(marker) and len(hashes) == 4 and hashes[3] == hashes[0]
			and len(resets) == 1 and not c.empty_reruns(resets) and not any(line.startswith("[tas_editor] warning: re-run differs") for line in later)
			and any(line.startswith("*** RESET [") for line in later) and len(precache) == 1 and (precache[0] + " ").startswith("[tas_editor] dev precache=0 "))
		checks.append((ok, "%s (%s, hash %s after the device reset, %s)" % (text, precache[0].split("] ", 1)[1], hashes[3] if len(hashes) > 3 else None, resets[0] if resets else None) if ok
			else "%s: %s" % (text, problem or "hashes %s, re-run lines after vid_restart %s, %s" % (hashes, resets, precache))))
	return checks
