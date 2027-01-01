"""The new lift tokens inside an editor session on the user's Sarcophagus save (plan 2026-12-04-tas-elevator-optimizations,
Task 10 step 4; the design, sections 11 and 12;
Review Focus 5).

The project tas_test_eoe is the fixed sarcmain of sarc_opt (save tas_sarcmain, verified_env "1 1 0.0001 0.0001
nofrontback", the other level scripts of l12u_sarcofag hidden) up to its primer, then:

	liftprimerfast(back, forward);                  the fast primer (wait kind 20 while it times the release)
	liftaccel(forward, lazyheight=<LAZY_Y>, cap=<LAZY_CAP>);   a lazy stage (lift_lazy in TransferState)
	liftturn(<TURN_YAW>, key=forward);              a 60 degree turn in the lift (wait kind 21), directly after the
	                                                lazy stage (design 6, Use)
	waitPH(<TAIL_WAIT>);liftexit();-forward;waitPH(30);

One game start: "tas_editor_checkpoint_ticks 5" (a checkpoint every 5 ticks, so that one lies inside each of the three
waits), open, seek to the end, dump (path hash H, the node ticks), then for each wait (fast, lazy, turn) between
markers: a seek to a tick inside the wait (a restore of a checkpoint before it) and a seek to the end again, dump. Then
"tas_editor_verify" and a dump.

Checks: the prediction reaches the end of the script (status PREDICTED, horizon end); each seek restores a checkpoint whose tick lies strictly inside
its wait (after the tick of the node before, before the tick of the wait's own node, both from the first dump), logs
no checkpoint mismatch, suspicion and no re-run difference, and the dump after it has the path hash H; Verify reads VERIFIED (the
live run equals the prediction); no replayer lift line inside the session.
"""
import os
import re

NAME = "elev_opt_editor"
ORDER = 311

GAME_TIMEOUT_S = 600
KEY = "tas_test_eoe"
LAZY_Y = "4"
LAZY_CAP = "6"
TURN_YAW = "126.396"
TAIL_WAIT = 5
CHECKPOINT_TICKS = 5
END_SEEK = 100000
# The nodes of the three waits in the document (node 0 is the start; the numbers follow the fixed sarcmain's events up
# to its primer) and a tick inside each wait to seek to. The ticks come from a run of this scenario: for the lazy and
# the turn wait the checks confirm from the run's own dump (the node ticks) that each restored checkpoint lies inside
# its wait, so a moved path fails there, never passes by accident.
# The fast primer's node spans its whole token (release wait, window gate, jump, engage), and the dump has no tick for
# the end of its release wait (wait kind 20): that end is the constant FAST_RELEASE_TICK, the tick back leaves
# mstate_wishful (a live replay of the project: trace record 104; the zone before resolves at tick 98, record 98 presses
# crouch). Only the start of the fast range comes from the dump: a release that moved to or before the restored tick
# would still pass this check. Path of 2026-12-04 (fix round 1, the turn directly after
# the lazy stage): lazy stage 151..204, turn 205..223.
WAITS = (("fast", "liftprimerfast(back, forward)"), ("lazy", "liftaccel(forward, lazyheight="), ("turn", "liftturn("))
FAST_RELEASE_TICK = 104
SEEKS = {"fast": 102, "lazy": 182, "turn": 217}

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=(\S+) status=(\S+) horizon=(\S+) horizon_tick=(-?\d+) reason=(.*) unvouched_from=")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=(-?\d+) tick=(-?\d+) text=(.*)$")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
RESTORED = re.compile(r"^\[tas_editor\] checkpoint restored tick=(\d+) for seek (\d+)\s*$")
FINISH_LINE = re.compile(r"^\[tas_editor\] finish_tick=(-?\d+)\s*$")
BAD_LINE = re.compile(r"^\[tas_editor\] (warning: re-run differs|checkpoint (suspect(ed|ion)|mismatch))")		# timeaccel_editor.py


def tail():
	return "\r\n".join([
		"liftprimerfast(back, forward);",
		"liftaccel(forward, lazyheight=%s, cap=%s);" % (LAZY_Y, LAZY_CAP),
		"liftturn(%s, key=forward);" % TURN_YAW,
		"waitPH(%d);liftexit();-forward;waitPH(30);" % TAIL_WAIT,
	])


def project_text(sarc):
	text = sarc.sarcmain_fixed()
	assert text.count(sarc.PRIMER_LINE) == 1
	return text[:text.index(sarc.PRIMER_LINE)] + tail() + "\r\n"


def editor_test(seeks):
	lines = ["@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu", "@log eoe begin", "tas_editor_checkpoint_ticks %d" % CHECKPOINT_TICKS,
		"tas_editor_open " + KEY, "@wait editor edit", "tas_editor_seek %d" % END_SEEK, "@wait editor edit", "@log eoe first",
		"tas_editor_dump", "tas_editor_token_ticks", "@log eoe first end"]
	for name, _ in WAITS:
		tick = seeks.get(name)
		if tick is None:
			continue
		lines += ["@log eoe %s begin" % name, "tas_editor_seek %d" % tick, "@wait editor edit", "tas_editor_seek %d" % END_SEEK,
			"@wait editor edit", "tas_editor_dump", "@log eoe %s end" % name]
	lines += ["@log eoe verify begin", "tas_editor_verify", "@wait_frames 3", "@wait editor edit", "tas_editor_dump",
		"@log eoe verify end", "tas_editor_close discard", "@wait_menu", "@log eoe end", "@flush", "quit", ""]
	return "\n".join(lines)


def section(log, name):
	begin, end = "[tas_test] eoe %s begin" % name, "[tas_test] eoe %s end" % name
	if name == "first":
		begin, end = "[tas_test] eoe first", "[tas_test] eoe first end"
	out = None
	for line in log:
		if out is None and line == begin:
			out = []
		elif out is not None and line == end:
			return out
		elif out is not None:
			out.append(line)
	return None


def path_of(lines):
	found = [m for m in (PATH_LINE.match(line) for line in lines or []) if m]
	return found[-1] if found else None


def node_ticks(lines):
	"""[(node, tick, text)] of a dump."""
	return [(int(m.group(1)), int(m.group(3)), m.group(4)) for m in (NODE_LINE.match(line) for line in lines or []) if m]


def wait_range(nodes, prefix):
	"""(tick of the node before, tick of the node) for the first node whose text starts with prefix, else None."""
	for k, (node, tick, text) in enumerate(nodes):
		if text.startswith(prefix) and k > 0:
			return nodes[k - 1][1], tick
	return None


def run(h, options):
	sarc = h.scenario_helper("sarc_opt")
	h.install_user_save(sarc.SARC_SAVE, sarc.SARC_SAVE)
	h.install_appdata_script(KEY + ".ltx", project_text(sarc))
	h.hide_level_scripts(sarc.SARC_LEVEL)
	target = os.path.join(h.APPDATA, "tas_scripts", KEY + ".ltx")
	for path in (target + ".tmp", target + ".autosave", target + ".autosave.found", target + ".path", target + ".path.tmp",
			target + ".path.old"):
		if path not in h._added_files:
			h._added_files.append(path)
	seeks = dict(SEEKS)
	for name in seeks:
		value = os.environ.get("TAS_EOE_SEEK_" + name.upper(), "").strip()
		if value:
			seeks[name] = int(value)
	test = "elev_opt_editor"
	h.install_test(test, editor_test(seeks))
	h.write_config(dict(sarc.ENV), test)
	result = h.run_game(GAME_TIMEOUT_S)
	problem = h.run_problem(result)
	log = result.log_lines
	checks = [(not problem and result.driver_finished(), "elev_opt_editor: run complete (%s)" % (problem or "ok"))]

	first = section(log, "first")
	path = path_of(first)
	nodes = node_ticks(first)
	for node, tick, text in nodes:
		h.note("elev_opt_editor: node %d tick %d %s" % (node, tick, text))
	for line in first or []:
		if line.startswith("[tas_editor] checkpoint") or line.startswith("[tas_editor] finish_tick"):
			h.note("elev_opt_editor: " + line)
	finish = next((int(m.group(1)) for m in (FINISH_LINE.match(line) for line in first or []) if m), None)
	text = "elev_opt_editor: the prediction reaches the end of the script, status PREDICTED, horizon end (%s, finish_tick %s)" % (
		"path ticks=%s hash=%s status=%s horizon=%s" % path.group(1, 2, 3, 4) if path else "no path line", finish)
	checks.append((path is not None and finish is not None and finish >= 0 and path.group(3) == "PREDICTED" and path.group(4) == "end",
		text))
	hash0 = path.group(2) if path else None

	for name, prefix in WAITS:
		span = wait_range(nodes, prefix)
		if name == "fast" and span is not None:
			span = (span[0], FAST_RELEASE_TICK)
		tick = seeks.get(name)
		label = "elev_opt_editor %s:" % name
		if tick is None:
			checks.append((False, "%s no seek tick set (wait ticks %s)" % (label, span)))
			continue
		inside = section(log, name)
		if inside is None or span is None:
			checks.append((False, "%s markers or wait missing (span %s)" % (label, span)))
			continue
		restored = [m for m in (RESTORED.match(line) for line in inside) if m and int(m.group(2)) == tick]
		ck = int(restored[0].group(1)) if restored else None
		bad = [line for line in inside if BAD_LINE.match(line)]
		after = path_of(inside)
		ok_ck = ck is not None and span[0] < ck < span[1]
		checks.append((ok_ck, "%s a checkpoint inside the wait is restored (restored tick %s, wait after tick %d up to tick %d, seek %d)"
			% (label, ck, span[0], span[1], tick)))
		checks.append((not bad and after is not None and after.group(2) == hash0,
			"%s predicted again from it: identical path hash (%s against %s; %s)" % (label, after.group(2) if after else None, hash0,
			bad[0] if bad else "no mismatch, no suspicion, no re-run difference")))

	inside = section(log, "verify")
	verdicts = [m for m in (VERIFY_LINE.match(line) for line in inside or []) if m]
	verdict = verdicts[-1].group(1) if verdicts else None
	checks.append((verdict == "VERIFIED", "elev_opt_editor: Verify reads VERIFIED (%s)" % (verdicts[-1].group(0) if verdicts else "no verify line")))
	session = section(log, "first") is not None
	lifts = [line for line in log if line.startswith("[tas_replayer] lift")]
	checks.append((session and not lifts, "elev_opt_editor: no replayer lift line inside the session (%s)" % (lifts[0] if lifts else "none")))
	return checks
