"""A re-simulation by checkpoint drops the old text's samples and finish before it runs (fix round 2
of Task 12 of plan 1, findings C1 and I2 of its deep review).

The project is tools/tas_tests/scripts/tas_test_base.ltx (see session_basic). Three texts, each
replayed outside the editor first (the text is the only default script of the save tas_test_base
in the private script root; a full load replays it with a trace):
- "append": the base text with waitPH(300) and a jump appended after its last cell (the base text
  ends with -forward and -autosprint, not with a wait): the new cells act from the old finish on.
- "nolastwait": the base text without its last wait (waitPH(300)): the program finishes on the
  tick the old path armed that wait, two seconds before the end of the new path.
- "wait": tools/tas_tests/scripts/tas_test_base_wait.ltx (a wait of the crouch phase changed,
  the changed tick lies after 100).

One editor start: open, Edit; for append and nolastwait: load_text between markers [the line
"checkpoint restored ... for text" in the start modes that have a checkpoint before the changed
tick], seek to the end, dump, export, reset (a reload that compares every sample with the recorded
one), dump, export. Then "tas_editor_limit 100", load_text of the wait text, dump [the predicted
ticks do not exceed the changed tick of the restore line: no sample of the old text beyond it; and the
request ends where a reload ends it: horizon limit at tick 100, 101 samples (plan 1 Task 16)],
"tas_editor_limit off" between markers, dump, export, seek to the end, reset, dump, export.

Checks per text: [<text>: by checkpoint == outside replay] the export after the text equals the
outside replay; [<text>: by checkpoint == reset] ticks, hash, status, horizon and horizon tick of
the two dumps are equal, the two exports are identical, and no "re-run differs" line follows the
text. For the limit: [a work-range end below the changed tick keeps no sample of the old text]
and, after "limit off", [the work range grows again: re-run identical] (a "re-run identical" line
and no "re-run differs" line between the markers).
"""
import os
import re

NAME = "checkpoint_text"
ORDER = 97

TEXTS = ("append", "nolastwait", "wait")

OUTSIDE_TEST = """@log checkpoint_text outside %(text)s begin
@timeout 300
@wait_menu
tas_trace %(trace)s
start server(tas_test_base/single/alife/load) client(localhost)
@wait_script
@wait_frames 5
@log checkpoint_text outside %(text)s end
@flush
quit
"""

EDITOR_PART = """@log %(text)s begin
tas_editor_load_text tas_test_ckt_%(text)s.ltx
@wait editor edit
@log %(text)s end
tas_editor_seek 100000
@wait editor edit
tas_editor_dump
tas_editor_export_trace cte_%(text)s_ck_e%(early)s
tas_editor_reset
@wait editor edit
tas_editor_dump
tas_editor_export_trace cte_%(text)s_rl_e%(early)s
"""

EDITOR_TEST = """@log checkpoint_text begin
@timeout 900
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
%(append)s%(nolastwait)s@log wait begin
tas_editor_limit 100
@wait editor edit
tas_editor_load_text tas_test_ckt_wait.ltx
@wait editor edit
@log wait end
tas_editor_dump
@log limitoff begin
tas_editor_limit off
@wait editor edit
@log limitoff end
tas_editor_dump
tas_editor_export_trace cte_wait_ck_e%(early)s
tas_editor_seek 100000
@wait editor edit
tas_editor_reset
@wait editor edit
tas_editor_dump
tas_editor_export_trace cte_wait_rl_e%(early)s
tas_editor_close
@wait_menu
@log checkpoint_text end
@flush
quit
"""

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=(\S+) status=(\S+) horizon=(\S+) horizon_tick=(\d+) ")
RESTORED = re.compile(r"^\[tas_editor\] checkpoint restored tick=(\d+) for text changed_tick=(\d+)")
DIFFERS = "[tas_editor] warning: re-run differs"


def base_text(h):
	# The working copy may have CRLF line ends; the edits of text_of look for "\n".
	return h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")).replace("\r\n", "\n")


def text_of(h, name):
	base = base_text(h)
	if name == "append":
		return base.rstrip("\n") + "\nwaitPH(300)\njump\n"
	if name == "nolastwait":
		assert "waitPH(300)\n" in base
		return base.replace("waitPH(300)\n", "", 1)
	return h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base_wait.ltx"))


def config(early):
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": early,
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}


def section(log, begin, end):
	"""The lines between the marker lines begin and end (None: to the end of the log)."""
	out = None
	for line in log:
		if out is None and line == "[tas_test] " + begin:
			out = []
		elif out is not None and end is not None and line == "[tas_test] " + end:
			return out
		elif out is not None:
			out.append(line)
	return out if end is None else None


def dumps(lines):
	return [m.groups() for m in (PATH_LINE.match(l) for l in lines) if m]


def run(h, options):
	h.install_saves({"tas_test_base": "cnpptower"})
	# The replayer's default script outside the editor is main.ltx of the game's configuration when
	# there is one: it would autostart instead of the test script. cleanup() puts it back.
	h.move_config_file_aside("main.ltx")
	checks = []
	for early in h.early_modes(options, "0"):
		checks += run_mode(h, early)
	return checks


def run_mode(h, early):
	prefix = "early=%s " % early
	scripts = os.path.join(h.APPDATA, "tas_scripts")
	outside, problems = {}, {}
	h.remove_file(os.path.join(scripts, "tas_test_base.ltx"))
	for name in TEXTS:
		target = os.path.join(scripts, "tas_test_ckt_%s.ltx" % name)
		h.install_appdata_file(target, text_of(h, name))
		trace = "cto_%s_e%s" % (name, early)
		test = "checkpoint_text_outside_%s_early%s" % (name, early)
		h.install_test(test, OUTSIDE_TEST % {"text": name, "trace": trace})
		h.write_config(config(early), test)
		h.keep_trace(trace, "stale")
		result = h.run_game(300)
		outside[name] = h.keep_trace(trace, test)
		problem = h.run_problem(result)
		if not problem and not result.lines("[tas_replayer] script finished"):
			problem = "the script did not finish"
		problems[name] = problem
		h.remove_file(target)

	h.install_appdata_file(os.path.join(scripts, "tas_test_base.ltx"), base_text(h))
	for name in TEXTS:
		h.install_appdata_file(os.path.join(h.appdata_tests_dir(), "tas_test_ckt_%s.ltx" % name), text_of(h, name))
	traces = {}
	for name in TEXTS:
		for kind in ("ck", "rl"):
			traces[(name, kind)] = "cte_%s_%s_e%s" % (name, kind, early)
			h.keep_trace(traces[(name, kind)], "stale")
	test = "checkpoint_text_editor_early%s" % early
	parts = dict((name, EDITOR_PART % {"text": name, "early": early}) for name in ("append", "nolastwait"))
	h.install_test(test, EDITOR_TEST % {"append": parts["append"], "nolastwait": parts["nolastwait"], "early": early})
	h.write_config(config(early), test)
	result = h.run_game(900)
	kept = dict((key, h.keep_trace(value, test)) for key, value in traces.items())
	for line in result.lines("[tas_editor]"):
		h.note("%s%s" % (prefix, line))
	problem = h.run_problem(result)
	log = result.log_lines
	checks = []

	for name in TEXTS:
		text = "%s%s: by checkpoint == outside replay" % (prefix, name)
		if problem or problems[name]:
			checks.append((False, "%s: %s" % (text, problem or "outside: " + problems[name])))
		else:
			same, line = h.identical_traces(kept[(name, "ck")], outside[name])
			checks.append((same, "%s (%s)" % (text, line) if same else "%s: %s" % (text, line)))

		text = "%s%s: by checkpoint == reset" % (prefix, name)
		inside = section(log, name + " begin", name + " end")
		following = {"append": "nolastwait begin", "nolastwait": "wait begin", "wait": "checkpoint_text end"}[name]
		after = section(log, name + " begin", following) or []
		found = dumps(after)
		restored = [l for l in (inside or []) if RESTORED.match(l)]
		differs = [l for l in after if l.startswith(DIFFERS)]
		# For the wait text the dump after the limit comes first: the last two count.
		pair = found[-2:] if len(found) >= 2 else None
		if problem:
			checks.append((False, "%s: %s" % (text, problem)))
			continue
		bad = []
		if pair is None or pair[0] != pair[1]:
			bad.append("dumps %s" % found)
		if differs:
			bad.append(differs[0])
		if early == "0" and not restored:
			bad.append("no restore for the text")
		same, line = h.identical_traces(kept[(name, "ck")], kept[(name, "rl")])
		if not same:
			bad.append("exports: " + line)
		detail = "%s; %s; %s" % (restored[0] if restored else "no restore line", pair[0] if pair else "-", line)
		checks.append((not bad, "%s (%s)" % (text, detail) if not bad else "%s: %s" % (text, "; ".join(bad))))

	text = prefix + "a work-range end below the changed tick keeps no sample of the old text"
	inside = section(log, "wait begin", "wait end") or []
	after = section(log, "wait end", "limitoff begin") or []
	restored = [RESTORED.match(l) for l in inside if RESTORED.match(l)]
	found = dumps(after)
	if problem:
		checks.append((False, "%s: %s" % (text, problem)))
	elif not found:
		checks.append((False, "%s: no dump" % text))
	else:
		ticks = int(found[0][0])
		changed = int(restored[0].group(2)) if restored else None
		# By checkpoint the text ends where a reload ends it (minor 8 of the whole-branch review): at the
		# work-range end 100, with the samples 0 to 100 only.
		at_end = found[0][3] == "limit" and found[0][4] == "100" and ticks == 101
		ok = at_end and (changed is None and early != "0" or changed is not None and ticks <= changed)
		detail = "ticks=%d changed_tick=%s horizon=%s horizon_tick=%s" % (ticks, changed, found[0][3], found[0][4])
		checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail)))

	text = prefix + "the work range grows again: re-run identical"
	inside = section(log, "limitoff begin", "limitoff end")
	if problem or inside is None:
		checks.append((False, "%s: %s" % (text, problem or "no markers")))
	else:
		identical = [l for l in inside if l.startswith("[tas_editor] re-run identical")]
		differs = [l for l in inside if l.startswith(DIFFERS)]
		ok = bool(identical) and not differs
		checks.append((ok, "%s (%s)" % (text, identical[0]) if ok else "%s: identical %s, differs %s" % (text, identical, differs)))
	return checks
