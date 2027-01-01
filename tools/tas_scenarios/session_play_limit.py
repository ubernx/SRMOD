"""Real-time play, pause, the work-range end and a text that does not compile (Task 9 of plan 1,
spec 7.6, 11.5; fix round 1, ruling 5).

The project is tools/tas_tests/scripts/tas_test_base.ltx (see session_basic, 723 samples). One game
start: open, Edit; seek 0; "tas_editor_play 1", two seconds of wall time, "tas_editor_pause", Edit,
dump: the line "play paused ticks=<n> wall_ms=<ms>" shows play never faster than real time (wall
time at least n times 10 ms minus one tick) and not slower than three times real time (fix round 1
of Task 10, A-I3), and the dump's playhead is n. Seek 600, "tas_editor_limit 150", seek 475 (by
checkpoint: the checkpoints of the opening run lie beyond the limit), dump: horizon=limit, horizon_tick
150 and playhead 150, as a reload ends that seek (plan 1 Task 16, minor 8 of the whole-branch review);
"tas_editor_limit off". Seek 300,
"tas_editor_limit 150", reset (to 300), Edit, dump: horizon=limit, reason "work range ends here",
horizon_tick 150 and playhead 150, and the path keeps all its 723 samples (fix round 2 of Task 10,
I-1: a horizon at the work-range end never drops samples). "tas_editor_limit off", Edit, dump: the
simulation went on to the script's end (723 samples, PREDICTED), and the samples beyond the old
limit were compared with the kept ones ("re-run identical" after the limit's line).

The verification over a work range (fix round 2 of Task 10, I-1): "tas_editor_verify", Edit, dump
VERIFIED; "tas_editor_seek 722", Edit, "tas_editor_limit 150", reset, Edit, dump: 723 samples,
horizon limit, the verdict unchanged (VERIFIED, verify_tick -1); "tas_editor_limit off", Edit, dump:
VERIFIED, 723 samples, a "re-run identical" line after the limit's line and no "re-run differs" in
the whole run; "tas_editor_seek 722", Edit, "tas_editor_stall_seconds 1", reset, Edit, dump: the
stall horizon cuts the path inside the last waitPH(300), and the kept live run is judged again at
that horizon: VERIFIED with verify_tick equal to the horizon tick and the reason "prediction ends at
tick <horizon tick>".
The two seeks to the path's end (Task 18 of plan 2, fix round 2): a growing work range returns the
playhead to the user's tick at its horizon (here 150, the tick it had at the work range's end), and
a reset starts at the playhead, so without them the resets would stop at 150, before the horizon
they are meant to reach.

A work range changed during a run is acted on when the run has ended (Task 15 of plan 1, C-I1 of the
whole-branch review): "tas_editor_stall_seconds 20", "tas_editor_limit 150", reset, Edit (horizon at
150, 323 samples kept); seek 20, "tas_editor_play 2", "tas_editor_limit off" while it plays, Edit,
dump: the horizon is no longer the work range (the simulation went on to the script's end, 723
samples, PREDICTED). Then "tas_editor_limit 150", reset, Edit; "tas_editor_checkpoints 0", seek 10
(a reload and a run towards tick 10) with "tas_editor_limit 200" asked while it loads, Edit, dump:
the horizon is the work range at its new end, tick 200, not the old one at 150.

"tas_editor_load_text" of a file that does not compile, dump: status STALE with the reason, the old
path kept (ticks and hash of the dump before).
"""
import os
import re

NAME = "session_play_limit"
ORDER = 91

TEST = """@log session_play_limit begin
@timeout 360
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_seek 0
@wait editor edit
tas_editor_play 1
@wait_ms 2000
tas_editor_pause
@wait editor edit
tas_editor_dump
tas_editor_seek 600
@wait editor edit
tas_editor_limit 150
tas_editor_seek 475
@wait editor edit
tas_editor_dump
tas_editor_limit off
@wait editor edit
tas_editor_seek 300
@wait editor edit
tas_editor_limit 150
tas_editor_reset
@wait editor edit
tas_editor_dump
@log limit off 1
tas_editor_limit off
@wait editor edit
tas_editor_dump
tas_editor_verify
@wait editor edit
tas_editor_dump
tas_editor_seek 722
@wait_frames 2
@wait editor edit
tas_editor_limit 150
tas_editor_reset
@wait editor edit
tas_editor_dump
@log limit off 2
tas_editor_limit off
@wait editor edit
tas_editor_dump
@log stall 1
tas_editor_seek 722
@wait_frames 2
@wait editor edit
tas_editor_stall_seconds 1
tas_editor_reset
@wait editor edit
tas_editor_dump
@log play limit off
tas_editor_stall_seconds 20
tas_editor_limit 150
tas_editor_reset
@wait editor edit
tas_editor_seek 20
@wait editor edit
tas_editor_play 2
@wait_ms 300
tas_editor_limit off
@wait editor edit
tas_editor_dump
@log seek limit up
tas_editor_limit 150
tas_editor_reset
@wait editor edit
tas_editor_checkpoints 0
tas_editor_seek 10
tas_editor_limit 200
@wait editor edit
tas_editor_dump
tas_editor_checkpoints 1
tas_editor_load_text tas_test_badtext.ltx
@wait_frames 10
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log session_play_limit end
@flush
quit
"""

BAD_TEXT = "; session_play_limit: a file that is not a script\nthis is not a script\n"

STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=")
PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=(\d+) ")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
PAUSED_LINE = re.compile(r"^\[tas_editor\] play paused ticks=(\d+) wall_ms=(\d+)$")


def install_file(h, folder, relative, text):
	target = os.path.join(h.APPDATA, folder, relative)
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, text)


def dumps(result):
	out = []
	current = None
	for line in result.log_lines:
		m = STATE_LINE.match(line)
		if m:
			current = {"state": m.group(1)}
			out.append(current)
			continue
		if current is None:
			continue
		m = PATH_LINE.match(line)
		if m:
			current.update(ticks=int(m.group(1)), hash=m.group(2), status=m.group(3), horizon=m.group(4),
				horizon_tick=int(m.group(5)), reason=m.group(6))
		m = VERIFY_LINE.match(line)
		if m:
			current.update(verify=m.group(1), verify_tick=int(m.group(2)), verify_reason=m.group(3))
		m = PLAYHEAD_LINE.match(line)
		if m:
			current["playhead"] = int(m.group(1))
	return out


def identical_after(result, marker):
	"""The first "re-run identical" line after the line `marker`, before the next dump, or None."""
	seen = False
	for line in result.log_lines:
		if line.startswith(marker):
			seen = True
		elif seen and line.startswith("[tas_editor] re-run identical"):
			return line
		elif seen and STATE_LINE.match(line):
			return None
	return None


def run(h, options):
	install_file(h, "tas_scripts", "tas_test_base.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	install_file(h, "tas_tests", "tas_test_badtext.ltx", BAD_TEXT)
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test("session_play_limit", TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, "session_play_limit")
	result = h.run_game(360)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	found = dumps(result)
	checks = []

	def dump_check(text, index, test, detail):
		if problem or len(found) <= index:
			checks.append((False, "%s: %s" % (text, problem or "%d dumps" % len(found))))
			return
		d = found[index]
		ok = d.get("state") == "edit" and test(d)
		checks.append((ok, "%s (%s)" % (text, detail(d)) if ok else "%s: %s" % (text, d)))

	paused = [m for m in (PAUSED_LINE.match(line) for line in result.log_lines) if m]
	ticks, wall = (int(paused[0].group(1)), int(paused[0].group(2))) if paused else (-1, -1)
	dump_check("real-time play keeps the wall clock", 0,
		lambda d: len(paused) == 1 and ticks > 0 and ticks * 10 - 10 <= wall <= 3 * ticks * 10 and d.get("playhead") == ticks,
		lambda d: "playhead=%d ticks=%d wall_ms=%d, real time %d ms" % (d["playhead"], ticks, wall, ticks * 10))
	# A seek beyond the work-range end by checkpoint ends where a reload ends it (minor 8 of the whole-branch
	# review): the world stood at 600 before the limit, so checkpoints lie beyond it.
	dump_check("a seek beyond the work-range end by checkpoint ends at the end", 1,
		lambda d: d.get("horizon") == "limit" and d.get("horizon_tick") == 150 and d.get("playhead") == 150 and d.get("ticks") == 723,
		lambda d: "ticks=%d horizon=%s horizon_tick=%d playhead=%d" % (d["ticks"], d["horizon"], d["horizon_tick"], d["playhead"]))
	dump_check("work-range end keeps the samples beyond it", 2,
		lambda d: d.get("horizon") == "limit" and d.get("reason") == "work range ends here" and d.get("ticks") == 723
			and d.get("horizon_tick") == 150 and d.get("playhead") == 150,
		lambda d: "ticks=%d horizon=%s horizon_tick=%d playhead=%d" % (d["ticks"], d["horizon"], d["horizon_tick"], d["playhead"]))
	identical1 = identical_after(result, "[tas_test] limit off 1")
	dump_check("work-range end removed: the kept samples are compared", 3,
		lambda d: d.get("ticks") == 723 and d.get("status") == "PREDICTED" and identical1 is not None,
		lambda d: "ticks=%d, %s" % (d["ticks"], identical1))
	dump_check("verified before the work range", 4,
		lambda d: d.get("verify") == "VERIFIED" and d.get("verify_tick") == -1, lambda d: "verify=%s" % d["verify"])
	dump_check("a work range keeps the verdict and the samples", 5,
		lambda d: d.get("ticks") == 723 and d.get("horizon") == "limit" and d.get("horizon_tick") == 150
			and d.get("verify") == "VERIFIED" and d.get("verify_tick") == -1,
		lambda d: "ticks=%d horizon_tick=%d verify=%s verify_tick=%d" % (d["ticks"], d["horizon_tick"], d["verify"], d["verify_tick"]))
	identical2 = identical_after(result, "[tas_test] limit off 2")
	differs = result.lines("[tas_editor] warning: re-run differs")
	dump_check("the work range grows again: re-run identical, still verified", 6,
		lambda d: d.get("ticks") == 723 and d.get("status") == "PREDICTED" and d.get("verify") == "VERIFIED"
			and d.get("verify_tick") == -1 and identical2 is not None and not differs,
		lambda d: "ticks=%d verify=%s, %s, differs %s" % (d["ticks"], d["verify"], identical2, differs))
	dump_check("a stall that cuts the path judges the live run again", 7,
		lambda d: d.get("horizon") == "stall" and d.get("ticks", 723) < 723 and d.get("ticks") == d.get("horizon_tick", -1) + 1
			and d.get("verify") == "VERIFIED" and d.get("verify_tick") == d.get("horizon_tick")
			and d.get("verify_reason") == "prediction ends at tick %d" % d.get("horizon_tick", -1),
		lambda d: "ticks=%d horizon_tick=%d verify=%s verify_tick=%d reason=%s" % (d["ticks"], d["horizon_tick"], d["verify"], d["verify_tick"], d["verify_reason"]))
	dump_check("a work range removed during play is acted on after it", 8,
		lambda d: d.get("horizon") != "limit" and d.get("ticks") == 723 and d.get("status") == "PREDICTED",
		lambda d: "horizon=%s horizon_tick=%d ticks=%d status=%s" % (d["horizon"], d["horizon_tick"], d["ticks"], d["status"]))
	dump_check("a work range moved up during a seek is acted on after it", 9,
		lambda d: d.get("horizon") == "limit" and d.get("horizon_tick") == 200 and d.get("reason") == "work range ends here",
		lambda d: "horizon=%s horizon_tick=%d ticks=%d playhead=%d" % (d["horizon"], d["horizon_tick"], d["ticks"], d["playhead"]))
	dump_check("a text that does not compile", 10,
		lambda d: d.get("status") == "STALE" and d.get("reason") == "the replayer does not accept it as a script"
			and len(found) > 10 and d.get("ticks") == found[9].get("ticks") and d.get("hash") == found[9].get("hash"),
		lambda d: "status=%s reason=%s hash=%s" % (d["status"], d["reason"], d["hash"]))
	return checks
