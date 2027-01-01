"""The replayer's record of the strafebot values (spec row A7) belongs to the run and travels with
its execution state (fix round 2 of Task 12 of plan 1, finding I1 of its deep review).

The script, tas_test_sbtail (written here): the base project's moves up to the airborne() after
the crouch phase, then waitPH(5) and "tas_strafebot 1" as its last cell, with both margins changed
at its start (0.009 and 0.007), so that the program finishes with the actor in the air and its
own values in effect. The configuration has the ambient values tas_strafebot 0, side 0, margins
0.004 and 0.001. When the program finishes, the replayer puts the ambient values back (A7); a run
restored into the running program must do so too, also when an earlier run of the session has
already used the record up.

One editor start:
open, Edit; seek 300 (a run forward from tick 0 past the program's end, which uses the record up);
seek 240 between markers (a restore before the end, checked up to 240: the first checkpoint of the
tail lies between the end and 240) [a seek across the end restores the values: no "checkpoint
mismatch" line between the markers]; the four values printed [after the seek the values are the
ambient ones]; load_text of the same script with the crouch wait 40 changed to 39 between markers
(a re-simulation by checkpoint from before the end), seek to the end, dump, export, the four values
printed, reset, dump, export [a text edit by checkpoint == reset: no "re-run differs" line, the two
dumps equal, the exports identical] [after the edit the values are the ambient ones].
"""
import os
import re

NAME = "checkpoint_strafebot"
ORDER = 98

MOVES = """+autosprint
+forward
waitPH(5)
-forward
waitPH(35)
+forward
waitPH(10)
jump
airborne()
ground()
+crouch
waitPH(%(crouch)s)
-crouch
airborne()
waitPH(5)
tas_strafebot 1
"""

SCRIPT = """; The script of checkpoint_strafebot (tools/tas_scenarios/checkpoint_strafebot.py): it ends with
; tas_strafebot 1 while the actor is in the air, with both margins changed at its start.

[script_stats]
script_type = default
save_name = tas_test_base

[script_event]
tas_strafebot_kick_margin 0.009
tas_strafebot_band_margin 0.007
""" + MOVES

VALUES = """tas_strafebot
tas_strafebot_side
tas_strafebot_kick_margin
tas_strafebot_band_margin
"""

EDITOR_TEST = """@log checkpoint_strafebot begin
@timeout 600
@wait_menu
tas_editor_open tas_test_sbtail
@wait editor edit
tas_editor_seek 300
@wait editor edit
@log seek begin
tas_editor_seek 240
@wait editor edit
@log seek end
@log values seek
""" + VALUES + """@log edit begin
tas_editor_load_text tas_test_sbtail_39.ltx
@wait editor edit
@log edit end
tas_editor_seek 100000
@wait editor edit
tas_editor_dump
tas_editor_export_trace %(trace_ck)s
@log values edit
""" + VALUES + """tas_editor_reset
@wait editor edit
tas_editor_dump
tas_editor_export_trace %(trace_rl)s
@log values end
tas_editor_close
@wait_menu
@log checkpoint_strafebot end
@flush
quit
"""

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=(\S+) status=(\S+) horizon=(\S+) horizon_tick=(\d+) ")
AMBIENT = {"tas_strafebot": ("0", "off"), "tas_strafebot_side": ("0",), "tas_strafebot_kick_margin": 0.004, "tas_strafebot_band_margin": 0.001}


def script(crouch):
	return SCRIPT % {"crouch": crouch}


def config(early):
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": early,
		"tas_lockstep": "0",
		"tas_strafebot": "0",
		"tas_strafebot_side": "0",
		"tas_strafebot_kick_margin": "0.004",
		"tas_strafebot_band_margin": "0.001",
	}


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


def wrong_values(lines):
	"""The values printed in lines ("- <name> <value>") that are not the ambient ones."""
	shown = {}
	for line in lines:
		parts = line.split()
		if len(parts) == 3 and parts[0] == "-" and parts[1] in AMBIENT:
			shown[parts[1]] = parts[2]
	wrong = []
	for name, want in AMBIENT.items():
		have = shown.get(name)
		if isinstance(want, float):
			ok = have is not None and abs(float(have) - want) < 1e-6
		else:
			ok = have in want
		if not ok:
			wrong.append("%s=%s" % (name, have))
	return wrong


def run(h, options):
	h.install_saves({"tas_test_base": "cnpptower"})
	checks = []
	for early in h.early_modes(options, "0"):
		checks += run_mode(h, early)
	return checks


def run_mode(h, early):
	prefix = "early=%s " % early
	target = os.path.join(h.APPDATA, "tas_scripts", "tas_test_sbtail.ltx")
	h.install_appdata_file(target, script("40"))
	h.install_appdata_file(os.path.join(h.appdata_tests_dir(), "tas_test_sbtail_39.ltx"), script("39"))
	traces = {"ck": "cse_ck_e%s" % early, "rl": "cse_rl_e%s" % early}
	for name in traces.values():
		h.keep_trace(name, "stale")
	test = "checkpoint_strafebot_editor_early%s" % early
	h.install_test(test, EDITOR_TEST % {"trace_ck": traces["ck"], "trace_rl": traces["rl"]})
	h.write_config(config(early), test)
	result = h.run_game(600)
	kept = dict((key, h.keep_trace(name, test)) for key, name in traces.items())
	for line in result.lines("[tas_editor]"):
		h.note("%s%s" % (prefix, line))
	problem = h.run_problem(result)
	log = result.log_lines
	checks = []

	text = prefix + "a seek across the end restores the values"
	inside = section(log, "seek begin", "seek end")
	if problem or inside is None:
		checks.append((False, "%s: %s" % (text, problem or "no markers")))
	else:
		restored = [l for l in inside if l.startswith("[tas_editor] checkpoint restored")]
		mismatch = [l for l in inside if l.startswith("[tas_editor] checkpoint mismatch")]
		ok = bool(restored) and not mismatch
		detail = "%s; mismatch %s" % (restored[0] if restored else "no restore line", mismatch[:1])
		checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail)))

	for name, begin, end in (("after the seek", "values seek", "edit begin"), ("after the edit", "values edit", "values end")):
		text = "%sthe values are the ambient ones %s" % (prefix, name)
		inside = section(log, begin, end)
		if problem or inside is None:
			checks.append((False, "%s: %s" % (text, problem or "no markers")))
		else:
			wrong = wrong_values(inside)
			checks.append((not wrong, text if not wrong else "%s: %s" % (text, ", ".join(wrong))))

	text = prefix + "a text edit by checkpoint == reset"
	inside = section(log, "edit begin", "edit end")
	after = section(log, "edit begin", "values end")
	if problem or inside is None or after is None:
		checks.append((False, "%s: %s" % (text, problem or "no markers")))
	else:
		restored = [l for l in inside if l.startswith("[tas_editor] checkpoint restored") and " for text " in l]
		differs = [l for l in after if l.startswith("[tas_editor] warning: re-run differs")]
		found = [m.groups() for m in (PATH_LINE.match(l) for l in after) if m]
		same, line = h.identical_traces(kept["ck"], kept["rl"])
		bad = []
		if early == "0" and not restored:
			bad.append("no restore for the text")
		if differs:
			bad.append(differs[0])
		if len(found) != 2 or found[0] != found[1]:
			bad.append("dumps %s" % found)
		if not same:
			bad.append("exports: " + line)
		detail = "%s; %s; %s" % (restored[0] if restored else "no restore line", found[0] if found else "-", line)
		checks.append((not bad, "%s (%s)" % (text, detail) if not bad else "%s: %s" % (text, "; ".join(bad))))
	return checks
