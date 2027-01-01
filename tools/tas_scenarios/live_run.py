"""The live run of an editor session and its comparison with the prediction (Task 10 of plan 1,
spec 7.7, 11.6, amendments F4, F14, R10, X3).

Part 1, per autostart mode, on the project tools/tas_tests/scripts/tas_test_base.ltx (see
session_basic), two game starts:
- outside: no editor, the default script autostarts after a full load; trace lr_outside.
- editor: open, Edit; seek 722 (the session opens on tick 0 since Task 12, and the reset at the
  end must pass tick 30); "tas_editor_verify" (the fast live run: the configuration sets
  tas_editor_verify_pace fast, whose default is real since fix round 3 of Task 12), Edit, dump; "tas_editor_live
  realtime", Edit, dump, "tas_editor_export_trace lr_rt live"; "tas_editor_live pass", Edit, dump,
  "tas_editor_export_trace lr_pass live"; "tas_editor_dev perturb 60", "tas_editor_verify", Edit,
  dump; "tas_editor_verify", Edit, dump; "tas_editor_dev perturb 30", "tas_editor_reset", Edit, dump.
Checks: "live fast VERIFIED", "live real time VERIFIED", "live pass VERIFIED" (verify=VERIFIED in
the dumps in that order); "three live paces give one path" (both exports identical to the outside
trace; the fast run's path equals the prediction, which session_basic proves equal to the outside
replay); "perturbed run DIFFERS" (verify=DIFFERS, verify_tick 61 or 62); "back in Edit with the
prediction kept" (the first four dumps: state edit, the path hash and the playhead of the first
dump, and a "re-run identical" line after every live run); "real time keeps the wall clock" (the
"live ended" line of the real-time run: its wall time of the paced part is at least the paced ticks
times 10 ms minus one tick, and at most three times that); "a replaced path is judged again" (the
reset after "perturb 30" differs at tick 31 and replaces the path: the line "verify=NEVER until the
horizon" is logged there, the dump before reads VERIFIED and the dump after DIFFERS at tick 31 in
yaw); "no re-run differs after a live run" other than the one provoked by "perturb 30".

Part 2, autostart mode 1, on the Bar: the project tas_test_bar_a (a short level script for l05_bar
with the start zone of the user's bar.ltx and save_name tas_test_bar, the harness's copy of
tasdev_bar_south) and a second active level script with the same start, tas_test_bar_b, both in the
private application-data script root. open, Edit, verify, Edit, dump. Check "verified alone":
verify=VERIFIED_ALONE and the line "also autostarts:" names tas_test_bar_b; and "no re-run differs
after a live run" (fails on the Bar while the game time at lockstep entry
differs). The project's path has about 40 ticks: a seek to tick 35 comes before the
verification, because a session opens on tick 0 and the re-run after a live run would then run no
tick; a "re-run identical ticks=0" line fails the check.
"""
import os
import re

NAME = "live_run"
ORDER = 86

OUTSIDE_TEST = """@log live_run outside begin
@timeout 240
@wait_menu
tas_trace lr_outside
start server(tas_test_base/single/alife/load) client(localhost)
@wait_script
@wait_frames 5
@log live_run outside end
@flush
quit
"""

EDITOR_TEST = """@log live_run editor begin
@timeout 420
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_seek 722
@wait editor edit
tas_editor_verify
@wait editor edit
tas_editor_dump
tas_editor_live realtime
@wait editor edit
tas_editor_dump
tas_editor_export_trace lr_rt live
tas_editor_live pass
@wait editor edit
tas_editor_dump
tas_editor_export_trace lr_pass live
tas_editor_dev perturb 60
tas_editor_verify
@wait editor edit
tas_editor_dump
tas_editor_verify
@wait editor edit
tas_editor_dump
tas_editor_dev perturb 30
tas_editor_reset
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log live_run editor end
@flush
quit
"""

BAR_TEST = """@log live_run bar begin
@timeout 360
@wait_menu
tas_editor_open tas_test_bar_a
@wait editor edit
tas_editor_seek 35
@wait editor edit
tas_editor_verify
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log live_run bar end
@flush
quit
"""

BAR_HEADER = """[script_stats]
script_type = level
level_name = l05_bar
start_zone = zone(327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0)
"""

# The project: a few steps from the southern arrival point of the Bar, nothing touches the actor.
BAR_A = ("; live_run (tools/tas_scenarios/live_run.py): the Bar project of the verified-alone check.\n"
	+ BAR_HEADER + "save_name = tas_test_bar\n\n[script_event]\nyaw(-44);pitch(25);+forward;\nwaitPH(30);\n-forward\nwaitPH(10)\n")
# A second active level script with the same start.
BAR_B = ("; live_run (tools/tas_scenarios/live_run.py): another active level script with the same start.\n"
	+ BAR_HEADER + "\n[script_event]\nwaitPH(10)\n")

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) ")
STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=(\d+) ")
ENDED_LINE = re.compile(r"^\[tas_editor\] live ended: .* ticks=(\d+) wall_ms=(\d+) paced_ticks=(\d+)$")


def rerun_differs_after_live(result, provoked=None):
	"""The "re-run differs" lines after the first "live ended" line, without those after a line that
	starts with `provoked` (the step that provokes one)."""
	seen = False
	allowed = False
	out = []
	for line in result.log_lines:
		if line.startswith("[tas_editor] live ended: "):
			seen = True
		elif provoked and line.startswith(provoked):
			allowed = True
		elif seen and not allowed and line.startswith("[tas_editor] warning: re-run differs"):
			out.append(line)
	return out


def dumps(result):
	"""Per dump: (state, path ticks, hash, verify, verify_tick, verify_reason, playhead)."""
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
			current["ticks"], current["hash"] = int(m.group(1)), m.group(2)
		m = VERIFY_LINE.match(line)
		if m:
			current["verify"], current["verify_tick"], current["verify_reason"] = m.group(1), int(m.group(2)), m.group(3)
		m = PLAYHEAD_LINE.match(line)
		if m:
			current["playhead"] = int(m.group(1))
	return out


def verify_check(text, problem, found, index, want):
	if problem:
		return (False, "%s: %s" % (text, problem))
	if index >= len(found):
		return (False, "%s: %d dumps" % (text, len(found)))
	d = found[index]
	ok = d.get("verify") == want
	detail = "verify=%s verify_tick=%s verify_reason=%s" % (d.get("verify"), d.get("verify_tick"), d.get("verify_reason"))
	return (ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail))


def config(early, level_scripts):
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "1" if level_scripts else "0",
		"tas_replayer_saveloaded_default": "0" if level_scripts else "1",
		"tas_replayer_level_scripts_early": early,
		"tas_lockstep": "0",
		"tas_strafebot": "0",
		"tas_editor_verify_pace": "fast",
	}


def run_base(h, early):
	prefix = "live_run early=%s " % early
	checks = []
	h.install_test("live_run_outside_early%s" % early, OUTSIDE_TEST)
	h.write_config(config(early, False), "live_run_outside_early%s" % early)
	h.keep_trace("lr_outside", "stale")
	outside = h.run_game()
	outside_trace = h.keep_trace("lr_outside", "live_run_outside_early%s" % early)

	test = "live_run_editor_early%s" % early
	h.install_test(test, EDITOR_TEST)
	h.write_config(config(early, False), test)
	for name in ("lr_rt", "lr_pass"):
		h.keep_trace(name, "stale")
	editor = h.run_game(480)
	rt_trace = h.keep_trace("lr_rt", test)
	pass_trace = h.keep_trace("lr_pass", test)
	for line in editor.lines("[tas_editor]"):
		h.note("early=%s: %s" % (early, line))

	problem = h.run_problem(editor)
	found = dumps(editor)
	checks.append(verify_check(prefix + "live fast VERIFIED", problem, found, 0, "VERIFIED"))
	checks.append(verify_check(prefix + "live real time VERIFIED", problem, found, 1, "VERIFIED"))
	checks.append(verify_check(prefix + "live pass VERIFIED", problem, found, 2, "VERIFIED"))

	text = prefix + "three live paces give one path"
	problems = ["%s: %s" % (name, p) for name, p in (("outside", h.run_problem(outside)), ("editor", problem)) if p]
	if not problems and not outside.lines("[tas_replayer] script finished"):
		problems.append("outside: the script did not finish")
	if problems:
		checks.append((False, "%s: %s" % (text, "; ".join(problems))))
	else:
		ok_rt, line_rt = h.identical_traces(rt_trace, outside_trace)
		ok_pass, line_pass = h.identical_traces(pass_trace, outside_trace)
		ok = ok_rt and ok_pass
		detail = "realtime: %s; pass: %s" % (line_rt, line_pass)
		checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail)))

	text = prefix + "perturbed run DIFFERS"
	if problem or len(found) < 4:
		checks.append((False, "%s: %s" % (text, problem or "%d dumps" % len(found))))
	else:
		d = found[3]
		ok = d.get("verify") == "DIFFERS" and d.get("verify_tick") in (61, 62)
		detail = "verify=%s verify_tick=%s verify_reason=%s" % (d.get("verify"), d.get("verify_tick"), d.get("verify_reason"))
		checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail)))

	text = prefix + "back in Edit with the prediction kept"
	ended = editor.lines("[tas_editor] live ended: ")
	identical = editor.lines("[tas_editor] re-run identical ")
	if problem or len(found) < 4:
		checks.append((False, "%s: %s" % (text, problem or "%d dumps" % len(found))))
	else:
		first = found[0]
		bad = [str(d) for d in found[:4] if d.get("state") != "edit" or d.get("hash") != first.get("hash") or d.get("playhead") != first.get("playhead")]
		if len(ended) != 5 or len(identical) < 5:
			bad.append("%d 'live ended' lines, %d 're-run identical' lines" % (len(ended), len(identical)))
		checks.append((not bad, "%s (ticks=%s hash=%s playhead=%s)" % (text, first.get("ticks"), first.get("hash"), first.get("playhead")) if not bad else "%s: %s" % (text, "; ".join(bad))))

	text = prefix + "real time keeps the wall clock"
	m = ENDED_LINE.match(ended[1]) if len(ended) > 1 else None
	if problem or not m:
		checks.append((False, "%s: %s" % (text, problem or ended)))
	else:
		wall, paced = int(m.group(2)), int(m.group(3))
		ok = paced > 0 and paced * 10 - 10 <= wall <= 3 * paced * 10
		detail = "wall_ms=%d paced_ticks=%d, real time %d ms" % (wall, paced, paced * 10)
		checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail)))

	text = prefix + "a replaced path is judged again"
	replaced = editor.lines("[tas_editor] verify=NEVER until the horizon: the path is replaced from tick ")
	if problem or len(found) < 6:
		checks.append((False, "%s: %s" % (text, problem or "%d dumps" % len(found))))
	else:
		before, after = found[4], found[5]
		ok = (before.get("verify") == "VERIFIED" and after.get("verify") == "DIFFERS" and after.get("verify_tick") == 31
			and after.get("verify_reason", "").startswith("field yaw") and after.get("state") == "edit"
			and len(replaced) == 1 and replaced[0].endswith(" 31"))
		detail = "before %s, after %s, %s" % (before.get("verify"), {k: after.get(k) for k in ("verify", "verify_tick", "verify_reason")}, replaced)
		checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail)))

	text = prefix + "no re-run differs after a live run"
	differs = rerun_differs_after_live(editor, "[tas_editor] dev perturb 30")
	provoked = editor.lines("[tas_editor] warning: re-run differs")
	c = h.scenario_helper("rerun_common")
	empty = c.empty_reruns(editor.lines("[tas_editor] re-run identical"))
	ok = not problem and not differs and not empty and len(provoked) == 1 and "at tick 31 " in provoked[0]
	checks.append((ok, text if ok else "%s: %s" % (text, problem or differs or empty or provoked)))
	return checks


def run_bar(h):
	h.install_appdata_script("tas_test_bar_a.ltx", BAR_A)
	h.install_appdata_script("tas_test_bar_b.ltx", BAR_B)
	h.install_saves({"tas_test_bar": "tasdev_bar_south"})
	test = "live_run_bar"
	h.install_test(test, BAR_TEST)
	h.write_config(config("1", True), test)
	result = h.run_game(420)
	for line in result.lines("[tas_editor]"):
		h.note("bar: %s" % line)
	problem = h.run_problem(result)
	found = dumps(result)
	text = "verified alone"
	check = verify_check(text, problem, found, 0, "VERIFIED_ALONE")
	also = result.lines("[tas_editor] also autostarts: ")
	if check[0] and (not also or "tas_test_bar_b" not in also[-1].split(": ", 1)[1].split()):
		check = (False, "%s: also autostarts lines %s" % (text, also))
	elif check[0]:
		check = (True, "%s (%s)" % (check[1], also[-1]))
	text = "bar: no re-run differs after a live run"
	differs = rerun_differs_after_live(result)
	c = h.scenario_helper("rerun_common")
	identical = result.lines("[tas_editor] re-run identical")
	empty = c.empty_reruns(identical)
	ok = not problem and not differs and not empty and bool(identical)
	return [check, (ok, "%s (compared ticks %s)" % (text, c.compared_ticks(identical)) if ok
		else "%s: %s" % (text, problem or differs or empty or "no re-run line"))]


def run(h, options):
	h.install_appdata_script("tas_test_base.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	h.install_saves({"tas_test_base": "cnpptower"})
	# The replayer's default script outside the editor is main.ltx of the game's configuration when
	# there is one: it would autostart instead of the test script. cleanup() puts it back.
	h.move_config_file_aside("main.ltx")
	checks = []
	for early in h.early_modes(options, "both"):
		checks += run_base(h, early)
	checks += run_bar(h)
	return checks
