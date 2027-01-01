"""A live run that ends early: by request, at a level changer (fix round 1 of Task 9, addendum
points 8 and 9), and at its break cell (fix round 1 of Task 10, A-I1).

The cut of level changes during a session is exercised with the dev host's "tas_editor_dev changer
<name>", which reports the request as a level changer of that name would (TasEdSessionLevelChange);
the real changer of the Bar is exercised by the scenario live_changer.

The project is tools/tas_tests/scripts/tas_test_base.ltx (see session_basic). One game start: open,
Edit; "tas_editor_live realtime", one second of wall time in the live run, "tas_editor_pause", Edit,
dump: the verification stays as it was (NEVER) and the reason reads "live run stopped at tick <n>";
"tas_editor_live realtime", one second, "tas_editor_dev changer tas_test_changer", Edit, dump:
verify=VERIFIED with the reason "level changer 'tas_test_changer' at tick <n>". Checks also that
the request was not sent ("level change not sent" line) and that no file appeared in the saved
games folder during the run.

A second game start opens the project tas_test_qsave ("+forward; waitPH(20); quicksave;
waitPH(20)" on the same save) and verifies it. The frozen prediction goes past the quicksave (design
2026-11-25-tas-pulses-keep-prediction: it leaves the pulse out and notices it, bit 17, 0x20000,
item=quicksave on the sample of tick 20, the path still PREDICTED to its end and vouched), while the
live run stops before the quicksave, after the sample of tick 20. Checks: the prediction's horizon is
the end with no unvouched tick and the notice on tick 20; the line "live ended: stopped before
'quicksave' ticks=21"; the verdict stays NEVER with the reason "live run stopped before 'quicksave'
at tick 20: agrees to tick 19" (a live run cannot vouch for the path after the quicksave); and no
file of the private saved games folder new or changed (size and time of every file).

Every game start opens on tick 0 and first seeks to a late tick (a session opens with the playhead on
tick 0, a live run and a reset return to the playhead, so from tick 0 each would run no tick): 400 in
the first, 20 in the second, 300 in the third (past the tick 251 of the provoked difference). A
"re-run identical ticks=0" line fails the checks: such a re-run compares nothing.

Both game starts fail on any "re-run differs" line after a live run: none of them provokes one.

A fourth game start (task 14 of plan 3, finding S7-03, spec row F3) opens the project tas_test_pause
on the same save: "+forward; waitPH(20); pause; waitMS(1000); pause; waitPH(20); -forward; waitPH(10)".
The frozen prediction runs through the pause to the script's end (design
2026-11-25-tas-pulses-keep-prediction, 4: the paused frames are the engine's own passing frames),
with no notice. "tas_editor_verify" (the fast live run) has to go through the pause too: the script
pauses the device, the device turns a plan that asks for ticks into a held frame while it is paused,
a held frame does not call the replayer, so the run would stand still for good unless the session
asks for the engine's own passing frames while the game is paused. Then a seek to tick 0 and
"tas_editor_live realtime" to the run's end, and a seek to tick 0, "perturb 10" and
"tas_editor_verify". Checks: the prediction's horizon is the end, with no notice and no unvouched
tick; the first run ends with the prediction (as many ticks as it has, or more) and the session is in
Edit; the verdict is VERIFIED over the whole path (verify_tick -1: no tick is the last one compared);
the real-time run goes on right after the unpause (its paced part starts after the pause, and its wall
time is that of its ticks plus a few frames);
the perturbed run still DIFFERS at tick 11 in yaw. The test file's timeout is 90 s: a run that never
ends fails by it.

A third game start (fix round 2 of Task 10) opens the project tas_test_past on the same save:
"+autosprint; +forward; waitPH(100); -forward; -autosprint", then a wait for a zone far from the
level, which no run reaches, then "waitPH(10)", which no run reaches either. The prediction stops at
its stall horizon (the actor at rest while the zone wait cannot resolve, PREDICTED_TO). A live run
has no stall rule for a pending wait: it ends 200 ticks past the prediction's last tick. Steps and checks:
- "perturb 250", reset: the path is replaced from tick 251 with no live run kept, the verification
  stays NEVER with no reason (a quiet outcome of the re-judgement); the path is then STALE: the aid
  perturbs one run only, so the re-run that returns to the playhead does not reproduce the replaced
  path (spec: a second difference in one request ends it in Edit as STALE). A seek back to tick 300
  and a reset put the unperturbed path back (a reset runs to the playhead, which STALE left at tick 250).
- "tas_editor_verify": the line "live ended: ran past the prediction ticks=<predicted + 200>", and
  VERIFIED to the prediction's horizon (verify_tick the last predicted tick, "prediction ends at tick
  <n>"). "tas_editor_live realtime", one second, "tas_editor_pause": the
  verdict stays VERIFIED with the reason "live run stopped at tick <n>". "perturb 250", reset: the
  replacement judges the kept live run (stopped by request) again; it agrees over the ticks it
  covered, so it proves nothing: NEVER with the reason "live run stopped at tick <n>" (the other
  quiet outcome). A seek to tick 300 and a reset put the unperturbed path back.
- "perturb 1", "tas_editor_verify": the perturbed live run never reaches the script's last wait
  either; it ends 200 ticks past the prediction's last tick ("live ended: ran past the prediction
  ticks=<predicted + 200>"), and the verdict is DIFFERS at tick 2 in yaw. (A turn of 0.001 rad does
  not move the actor measurably here: the positions of a perturbed run are bit-identical to the
  prediction's for over a hundred ticks, so no zone can tell the two runs apart.)
- Every "re-run differs" line of this game start is the provoked one at tick 251.
"""
import os
import re

NAME = "live_end"
ORDER = 93

TEST = """@log live_end begin
@timeout 360
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_seek 400
@wait editor edit
tas_editor_live realtime
@wait editor live
@wait_ms 1000
tas_editor_pause
@wait editor edit
tas_editor_dump
tas_editor_live realtime
@wait editor live
@wait_ms 1000
tas_editor_dev changer tas_test_changer
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log live_end end
@flush
quit
"""

QSAVE_TEST = """@log live_end qsave begin
@timeout 360
@wait_menu
tas_editor_open tas_test_qsave
@wait editor edit
tas_editor_seek 20
@wait editor edit
tas_editor_dump
tas_editor_sample 19
tas_editor_sample 20
tas_editor_verify
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log live_end qsave end
@flush
quit
"""

# A script whose first live-stop item is a quicksave: the live run stops before it, the frozen world
# leaves it out with a notice.
QSAVE_SCRIPT = ("; live_end (tools/tas_scenarios/live_end.py): a live run that ends at its break cell.\n\n"
	"[script_stats]\nscript_type = default\nsave_name = tas_test_base\n\n"
	"[script_event]\n+forward\nwaitPH(20)\nquicksave\nwaitPH(20)\n")

PAST_TEST = """@log live_end past begin
@timeout 420
@wait_menu
tas_editor_open tas_test_past
@wait editor edit
tas_editor_seek 300
@wait editor edit
tas_editor_dump
tas_editor_dev perturb 250
tas_editor_reset
@wait editor edit
tas_editor_dump
tas_editor_seek 300
@wait editor edit
tas_editor_reset
@wait editor edit
tas_editor_verify
@wait editor edit
tas_editor_dump
tas_editor_live realtime
@wait editor live
@wait_ms 1000
tas_editor_pause
@wait editor edit
tas_editor_dump
tas_editor_dev perturb 250
tas_editor_reset
@wait editor edit
tas_editor_dump
tas_editor_seek 300
@wait editor edit
tas_editor_reset
@wait editor edit
tas_editor_dev perturb 1
tas_editor_verify
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log live_end past end
@flush
quit
"""

# The zone is far from the level: no run reaches it.
PAST_SCRIPT = ("; live_end (tools/tas_scenarios/live_end.py): a live run that runs past the prediction.\n\n"
	"[script_stats]\nscript_type = default\nsave_name = tas_test_base\n\n"
	"[script_event]\n+autosprint\n+forward\nwaitPH(100)\n-forward\n-autosprint\n"
	"zone(0, 0, 0 | 0.001, 0.001, 0.001)\nwaitPH(10)\n")

PAUSE_TEST = """@log live_end pause begin
@timeout 90
@wait_menu
tas_editor_open tas_test_pause
@wait editor edit
tas_editor_dump
tas_editor_verify
@wait editor edit
tas_editor_dump
tas_editor_seek 0
@wait editor edit
tas_editor_live realtime
@wait editor live
@wait editor edit
tas_editor_dump
tas_editor_seek 0
@wait editor edit
tas_editor_dev perturb 10
tas_editor_verify
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log live_end pause end
@flush
quit
"""

# The script pauses the game at tick 20 and unpauses it again 1000 ms of paused frames later. Both the
# frozen world and a live run go through it.
PAUSE_SCRIPT = ("; live_end (tools/tas_scenarios/live_end.py): a script that pauses the game and unpauses it.\n\n"
	"[script_stats]\nscript_type = default\nsave_name = tas_test_base\n\n"
	"[script_event]\n+forward\nwaitPH(20)\npause\nwaitMS(1000)\npause\nwaitPH(20)\n-forward\nwaitPH(10)\n")

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=(-?\d+)$")
PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=\d+ simulated_to=\d+ notices=([0-9a-f]+) ")
PAST_ENDED = re.compile(r"^\[tas_editor\] live ended: ran past the prediction ticks=(\d+) ")
STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
STOPPED = re.compile(r"^live run stopped at tick (\d+)$")
CHANGER = re.compile(r"^level changer 'tas_test_changer' at tick (\d+)$")
LIVE_ENDED = re.compile(r"^\[tas_editor\] live ended: .* ticks=(\d+) wall_ms=(\d+) paced_ticks=(\d+)$")
SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) .* item=(\S+) notices=([0-9a-f]+)$")
NOTICE_ITEM_NO_EFFECT = 1 << 17   # eNoticeItemNoEffect (TasEdWorld.h): a pulse the frozen world leaves out and the actor ignores
QSAVE_ENDED = re.compile(r"^\[tas_editor\] live ended: stopped before 'quicksave' ticks=21 ")


def dumps(result):
	out = []
	current = None
	for line in result.log_lines:
		m = STATE_LINE.match(line)
		if m:
			current = {"state": m.group(1)}
			out.append(current)
			continue
		m = VERIFY_LINE.match(line)
		if m and current is not None:
			current.update(verify=m.group(1), verify_tick=int(m.group(2)), verify_reason=m.group(3))
		m = PATH_LINE.match(line)
		if m and current is not None:
			current.update(ticks=int(m.group(1)), status=m.group(3), horizon=m.group(4), unvouched_from=int(m.group(7)))
		m = PLAYHEAD_LINE.match(line)
		if m and current is not None:
			current.update(notices=int(m.group(1), 16))
	return out


def saved_files(h):
	"""Per file of the private saved games folder: (size, modification time)."""
	folder = os.path.join(h.APPDATA, "savedgames")
	result = {}
	for name in (os.listdir(folder) if os.path.isdir(folder) else []):
		path = os.path.join(folder, name)
		result[name] = (os.path.getsize(path), os.path.getmtime(path))
	return result


def rerun_differs_after_live(result):
	"""The "re-run differs" lines that follow the first "live ended" line."""
	seen = False
	out = []
	for line in result.log_lines:
		if line.startswith("[tas_editor] live ended: "):
			seen = True
		elif seen and line.startswith("[tas_editor] warning: re-run differs"):
			out.append(line)
	return out


def run_qsave(h):
	c = h.scenario_helper("rerun_common")
	h.install_appdata_script("tas_test_qsave.ltx", QSAVE_SCRIPT)
	h.install_test("live_end_qsave", QSAVE_TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "0",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
		"tas_editor_verify_pace": "fast",
	}, "live_end_qsave")
	before = saved_files(h)
	result = h.run_game(360)
	after = saved_files(h)
	for line in result.lines("[tas_editor]"):
		h.note("qsave: %s" % line)
	problem = h.run_problem(result)
	found = dumps(result)
	checks = []

	text = "a live run that ends at its break cell records the tick of the break"
	ended = [line for line in result.log_lines if line.startswith("[tas_editor] live ended: ")]
	ok = not problem and len(ended) == 1 and bool(QSAVE_ENDED.match(ended[0]))
	checks.append((ok, "%s (%s)" % (text, ended[0]) if ok else "%s: %s" % (text, problem or ended)))

	# The prediction goes past the quicksave: it leaves the pulse out with a point notice (bit 17) and stays vouched.
	text = "the prediction goes past the quicksave, which is a notice only"
	samples = {}
	for line in result.log_lines:
		m = SAMPLE_LINE.match(line)
		if m:
			samples[int(m.group(1))] = (m.group(2), int(m.group(3), 16))
	if problem or len(found) < 2:
		checks.append((False, "%s: %s" % (text, problem or "%d dumps" % len(found))))
	else:
		d = found[0]
		ok = (d.get("state") == "edit" and d.get("status") == "PREDICTED" and d.get("horizon") == "end" and d.get("ticks", 0) > 21
			and d.get("unvouched_from") == -1 and samples.get(20) == ("quicksave", NOTICE_ITEM_NO_EFFECT) and samples.get(19, (0, 1))[1] == 0)
		checks.append((ok, "%s (%s; samples %s)" % (text, d, samples) if ok else "%s: %s; samples %s" % (text, d, samples)))

	# A live run that stops at the break cell cannot vouch for the path past it: the verdict stays NEVER.
	text = "a live run that ends at its break cell does not vouch for the path past it"
	if problem or len(found) < 2:
		checks.append((False, "%s: %s" % (text, problem or "%d dumps" % len(found))))
	else:
		d = found[1]
		ok = d.get("state") == "edit" and d.get("verify") == "NEVER" \
			and d.get("verify_reason") == "live run stopped before 'quicksave' at tick 20: agrees to tick 19"
		checks.append((ok, "%s (%s)" % (text, d) if ok else "%s: %s" % (text, d)))

	text = "nothing written at the break cell"
	changed = sorted(name for name in set(before) | set(after) if before.get(name) != after.get(name))
	ok = not problem and not changed
	checks.append((ok, text if ok else "%s: %s" % (text, problem or changed)))

	text = "no re-run differs after the live run (break cell)"
	differs = rerun_differs_after_live(result)
	identical = result.lines("[tas_editor] re-run identical")
	empty = c.empty_reruns(identical)
	ok = not problem and not differs and not empty and len(identical) >= 1
	checks.append((ok, "%s (compared ticks %s)" % (text, c.compared_ticks(identical)) if ok else "%s: %s" % (text, problem or differs or empty or "%d re-runs" % len(identical))))
	return checks


def run_past(h):
	c = h.scenario_helper("rerun_common")
	h.install_appdata_script("tas_test_past.ltx", PAST_SCRIPT)
	h.install_test("live_end_past", PAST_TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "0",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
		"tas_editor_verify_pace": "fast",
	}, "live_end_past")
	result = h.run_game(420)
	for line in result.lines("[tas_editor]"):
		h.note("past: %s" % line)
	problem = h.run_problem(result)
	found = dumps(result)
	checks = []

	def dump_check(text, index, test):
		if problem or len(found) <= index:
			checks.append((False, "%s: %s" % (text, problem or "%d dumps" % len(found))))
			return
		d = found[index]
		ok = d.get("state") == "edit" and test(d)
		checks.append((ok, "%s (%s)" % (text, d) if ok else "%s: %s" % (text, d)))

	dump_check("past: the prediction stops at the stall of the zone wait", 0,
		lambda d: d.get("status") == "PREDICTED_TO" and d.get("horizon") == "stall")
	replaced = result.lines("[tas_editor] verify=NEVER until the horizon: the path is replaced from tick 251")
	dump_check("a replacement with no live run kept stays NEVER", 1,
		lambda d: d.get("verify") == "NEVER" and d.get("verify_reason") == "-" and len(replaced) >= 1 and d.get("status") == "STALE")
	predicted = found[0].get("ticks", -1) if found else -1
	ended = [m for m in (PAST_ENDED.match(line) for line in result.log_lines) if m]
	ended_ticks = [int(m.group(1)) for m in ended]
	dump_check("a live run with no end of its own ends past the prediction, verified to its horizon", 2,
		lambda d: d.get("status") == "PREDICTED_TO" and d.get("verify") == "VERIFIED" and d.get("verify_tick") == predicted - 1
			and d.get("verify_reason") == "prediction ends at tick %d" % (predicted - 1)
			and len(ended_ticks) >= 1 and ended_ticks[0] == predicted + 200)
	dump_check("a live run stopped by request keeps VERIFIED", 3,
		lambda d: d.get("verify") == "VERIFIED" and bool(STOPPED.match(d.get("verify_reason", ""))))
	dump_check("a replacement after a live run stopped by request: NEVER, live run stopped", 4,
		lambda d: d.get("verify") == "NEVER" and bool(STOPPED.match(d.get("verify_reason", ""))))

	text = "a perturbed live run that never reaches the last wait ends past the prediction"
	ok = not problem and len(ended_ticks) == 2 and ended_ticks[1] == predicted + 200
	checks.append((ok, "%s (%s, predicted %d)" % (text, ended[1].group(0), predicted) if ok
		else "%s: %s" % (text, problem or "ended %s, predicted %d" % ([m.group(0) for m in ended], predicted))))
	dump_check("a live run past the prediction is judged: DIFFERS at tick 2 in yaw", 5,
		lambda d: d.get("verify") == "DIFFERS" and d.get("verify_tick") == 2 and d.get("verify_reason", "").startswith("field yaw;"))

	text = "past: only the provoked re-run differs"
	differs = result.lines("[tas_editor] warning: re-run differs")
	empty = c.empty_reruns(result.lines("[tas_editor] re-run identical"))
	ok = not problem and bool(differs) and not empty and all(line == "[tas_editor] warning: re-run differs at tick 251 field yaw" for line in differs)
	checks.append((ok, text if ok else "%s: %s" % (text, problem or empty or differs)))
	return checks



def run_pause(h):
	h.install_appdata_script("tas_test_pause.ltx", PAUSE_SCRIPT)
	h.install_test("live_end_pause", PAUSE_TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "0",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
		"tas_editor_verify_pace": "fast",
	}, "live_end_pause")
	result = h.run_game(120)
	for line in result.lines("[tas_editor]"):
		h.note("pause: %s" % line)
	problem = h.run_problem(result)
	found = dumps(result)
	checks = []

	text = "pause: the prediction runs through the pause to the script's end with no notice"
	ok = (not problem and len(found) >= 1 and found[0].get("status") == "PREDICTED" and found[0].get("horizon") == "end"
		and found[0].get("notices") == 0 and found[0].get("unvouched_from") == -1)
	checks.append((ok, "%s (%s)" % (text, found[0]) if ok else "%s: %s" % (text, problem or found)))

	text = "pause: a live run goes on while the script has paused the game, and ends with the prediction"
	ended = [line for line in result.log_lines if line.startswith("[tas_editor] live ended: ")]
	first = LIVE_ENDED.match(ended[0]) if ended else None
	ok = (not problem and len(ended) == 3 and len(found) >= 2 and found[1].get("state") == "edit"
		and bool(first) and int(first.group(1)) >= found[0].get("ticks", 0))
	detail = "%s; state %s; predicted %s ticks" % (ended, found[1].get("state") if len(found) > 1 else "%d dumps" % len(found),
		found[0].get("ticks") if found else None)
	checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, problem or detail)))

	# The prediction runs through the pause as the live run does: the whole path is verified.
	text = "pause: a script that pauses the game is verified over its whole path"
	d = found[1] if len(found) > 1 else {}
	last = found[0].get("ticks", 0) - 1 if found else -1
	ok = not problem and last > 1 and d.get("verify") == "VERIFIED" and d.get("verify_tick") == -1
	detail = "last tick %d, verify=%s verify_tick=%s verify_reason=%s" % (last, d.get("verify"), d.get("verify_tick"), d.get("verify_reason"))
	checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, problem or detail)))

	# The comparison before the pause still finds a difference: "perturb 10" turns the yaw of the live run
	# after the sample of tick 10.
	text = "pause: a difference before the pause still differs"
	d = found[3] if len(found) > 3 else {}
	ok = not problem and d.get("verify") == "DIFFERS" and d.get("verify_tick") == 11 and d.get("verify_reason", "").startswith("field yaw;")
	detail = "verify=%s verify_tick=%s verify_reason=%s" % (d.get("verify"), d.get("verify_tick"), d.get("verify_reason"))
	checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, problem or detail)))

	# At the real-time pace a frame of the paused game is not paced: the run takes its next tick right
	# after the unpause instead of standing still until the wall clock has made up one tick length for
	# every paused frame. The "live ended" line measures the paced part from the last paused frame: its
	# wall time is the length of its ticks (10 ms each here) and a few frames, and it starts after the pause.
	text = "pause: at the real-time pace the run goes on right after the unpause"
	m = LIVE_ENDED.match(ended[1]) if len(ended) > 1 else None
	if problem or not m:
		checks.append((False, "%s: %s" % (text, problem or ended)))
	else:
		ticks, wall, paced = int(m.group(1)), int(m.group(2)), int(m.group(3))
		ok = paced >= 150 and paced <= ticks - 21 and wall <= paced * 10 + 300
		detail = "ticks=%d wall_ms=%d paced_ticks=%d, wall beyond the paced ticks %d ms" % (ticks, wall, paced, wall - paced * 10)
		checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail)))
	return checks


def run(h, options):
	c = h.scenario_helper("rerun_common")
	h.install_appdata_script("tas_test_base.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test("live_end", TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, "live_end")
	before = saved_files(h)
	result = h.run_game(360)
	after = saved_files(h)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	found = dumps(result)
	checks = []

	text = "a live run stopped by request keeps the verification"
	if problem or len(found) < 1:
		checks.append((False, "%s: %s" % (text, problem or "no dump")))
	else:
		d = found[0]
		ok = d.get("state") == "edit" and d.get("verify") == "NEVER" and bool(STOPPED.match(d.get("verify_reason", "")))
		checks.append((ok, "%s (%s)" % (text, d) if ok else "%s: %s" % (text, d)))

	text = "a live run ended at a level changer is verified"
	not_sent = result.lines("[tas_editor] level change not sent: level changer 'tas_test_changer'")
	if problem or len(found) < 2:
		checks.append((False, "%s: %s" % (text, problem or "%d dumps" % len(found))))
	else:
		d = found[1]
		ok = d.get("state") == "edit" and d.get("verify") == "VERIFIED" and bool(CHANGER.match(d.get("verify_reason", ""))) and bool(not_sent)
		checks.append((ok, "%s (%s)" % (text, d) if ok else "%s: %s; not sent lines %s" % (text, d, not_sent)))

	text = "nothing written at the level changer"
	written = sorted(name for name in after if before.get(name) != after[name] and name not in ("tas_test_base.sav",))
	ok = not problem and not written
	checks.append((ok, text if ok else "%s: %s" % (text, problem or written)))

	text = "no re-run differs after the live runs"
	differs = rerun_differs_after_live(result)
	identical = result.lines("[tas_editor] re-run identical")
	empty = c.empty_reruns(identical)
	ok = not problem and not differs and not empty and len(identical) >= 2
	checks.append((ok, "%s (compared ticks %s)" % (text, c.compared_ticks(identical)) if ok else "%s: %s" % (text, problem or differs or empty or "%d re-runs" % len(identical))))

	checks += run_qsave(h)
	checks += run_past(h)
	checks += run_pause(h)
	return checks
