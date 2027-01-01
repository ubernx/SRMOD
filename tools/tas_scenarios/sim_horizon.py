"""An item the frozen world cannot execute truthfully ends the simulation before it (Task 9 of
plan 1, spec 7.6). A pulse is no such item any more (design 2026-11-25-tas-pulses-keep-prediction):
the frozen run goes on past it and the path says what it left out.

Two projects: tools/tas_tests/scripts/tas_test_item.ltx, "+forward; waitPH(20); use; waitPH(20);
-forward", and the same with "g_god on" in place of "use" (written by this scenario as
tas_test_item_console). One game start opens and dumps both.

Checks: the use project runs to its end (horizon=end): the frozen world leaves "use" out and
notices it. The sample of the tick on which the wait before the pulse resolves (that wait node's
tick: a node's tick is the tick on which its wait resolved, fix round 1 of Task 9, ruling 1)
carries the notice bit 16 (0x10000, "pulse not run") with item=use, and the path is unvouched from
that tick. The console project still ends at an item horizon: reason=console: g_god on, at the
tick of the wait node; the console command never ran: the log holds no console answer about g_god
before the query after the dump, and that query shows the console answers one (in this build "!
Unknown command: g_god", which the item would have printed).

A third project (written by this scenario as tas_test_item_long) has a console token of 300
characters in place of "use" (Task 15 of plan 1, C-C1 of the whole-branch review): its item horizon
has a reason longer than the status field, which once ended the game process when the editor opened
it. Check: the session stands at the item horizon on the same tick, with a reason that begins with
"console: " followed by the start of the token, cut to the field.
"""
import os
import re

NAME = "sim_horizon"
ORDER = 87

TEST = """@log sim_horizon begin
@timeout 300
@wait_menu
tas_editor_open tas_test_item
@wait editor edit
tas_editor_dump
@log item samples begin
%(samples)s@log item samples end
tas_editor_close
@wait_menu
tas_editor_open tas_test_item_console
@wait editor edit
tas_editor_dump
@log god query
g_god
@log god query end
tas_editor_close
@wait_menu
tas_editor_open tas_test_item_long
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log sim_horizon end
@flush
quit
"""
# The use project's samples: the script's part of its path has about 42 ticks (the path adds a 200-tick tail), the first 40
# exist for sure.
SAMPLE_TICKS = 40

NOTICE_ITEM_NOT_RUN = 1 << 16   # eNoticeItemNotRun (TasEdWorld.h): a pulse the frozen world leaves out and the live game acts on
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=\S+ status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=(-?\d+)$")
SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) .* item=(\S+) notices=([0-9a-f]+)$")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=(-?\d+) tick=(-?\d+) text=(.*)$")
# A console token of 300 characters that is no keyword and no harmless console name.
LONG_TOKEN = "tas_test_long_console_token_" + "x" * (300 - len("tas_test_long_console_token_"))


def install(h, name, text):
	target = os.path.join(h.APPDATA, "tas_scripts", name + ".ltx")
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, text)


def run(h, options):
	# The checkout may store the file with CRLF line ends; the replacements below look for "\nuse\n".
	item = h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_item.ltx")).replace("\r\n", "\n")
	install(h, "tas_test_item", item)
	install(h, "tas_test_item_console", item.replace("\nuse\n", "\ng_god on\n"))
	install(h, "tas_test_item_long", item.replace("\nuse\n", "\n" + LONG_TOKEN + "\n"))
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test("sim_horizon", TEST % {"samples": "".join("tas_editor_sample %d\n" % tick for tick in range(SAMPLE_TICKS))})
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, "sim_horizon")
	result = h.run_game(300)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	paths = [m for m in (PATH_LINE.match(line) for line in result.lines("[tas_editor] path ")) if m]
	# The first waitPH(20) of each dump: node 1.
	waits = [m for m in (NODE_LINE.match(line) for line in result.lines("[tas_editor] node ")) if m and m.group(1) == "1"]
	checks = []
	# The pulse project: no horizon at the pulse; its sample says what the frozen world left out.
	samples = {}
	inside = False
	for line in result.log_lines:
		if line.startswith("[tas_test] item samples begin"):
			inside = True
		elif line.startswith("[tas_test] item samples end"):
			inside = False
		elif inside:
			m = SAMPLE_LINE.match(line)
			if m:
				samples[int(m.group(1))] = (m.group(2), int(m.group(3), 16))
	text = "pulse runs to the end, the sample of its tick carries the notice"
	if problem or not paths or not waits:
		checks.append((False, "%s: %s" % (text, problem or "paths %d waits %d" % (len(paths), len(waits)))))
	else:
		p = paths[0]
		wanted_tick = int(waits[0].group(3))
		marked = sorted(tick for tick, (item, notices) in samples.items() if notices & NOTICE_ITEM_NOT_RUN)
		ok = (p.group(3) == "end" and marked == [wanted_tick] and samples[wanted_tick][0] == "use"
			and int(p.group(6)) == wanted_tick)
		detail = "%s; wait node tick %d; marked ticks %s; samples %s" % (p.group(0), wanted_tick, marked,
			dict((t, samples[t]) for t in marked))
		checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail)))
	# The console project: still an item horizon.
	text = "item horizon console"
	if problem or len(paths) <= 1 or len(waits) <= 1:
		checks.append((False, "%s: %s" % (text, problem or "paths %d waits %d" % (len(paths), len(waits)))))
	else:
		p = paths[1]
		wanted_tick = int(waits[1].group(3))
		ok = p.group(3) == "item" and p.group(5) == "console: g_god on" and int(p.group(4)) == wanted_tick
		checks.append((ok, "%s (horizon_tick=%s)" % (text, p.group(4)) if ok else "%s: %s; wait node %s" % (text, p.group(0), waits[1].group(0))))
	# The long console token: the reason is cut to the status field (255 characters), not the end of the game.
	text = "item horizon long console token"
	if problem or len(paths) <= 2 or len(waits) <= 2:
		checks.append((False, "%s: %s" % (text, problem or "paths %d waits %d" % (len(paths), len(waits)))))
	else:
		p = paths[2]
		reason = p.group(5)
		full = "console: " + LONG_TOKEN
		ok = (p.group(3) == "item" and int(p.group(4)) == int(waits[2].group(3)) and reason.startswith("console: tas_test_long")
			and 0 < len(reason) < len(full) and full.startswith(reason))
		checks.append((ok, "%s (horizon_tick=%s, reason of %d characters)" % (text, p.group(4), len(reason)) if ok
			else "%s: %s; wait node %s" % (text, p.group(0), waits[2].group(0))))
	# No console answer about g_god before the query; the query itself is answered.
	answers = []
	early = []
	stage = 0
	for line in result.log_lines:
		if line.startswith("[tas_test] god query end"):
			stage = 2
		elif line.startswith("[tas_test] god query"):
			stage = 1
		elif "g_god" in line and not line.startswith("[tas_") and not line.startswith("~"):
			if stage == 1:
				answers.append(line)
			elif stage == 0:
				early.append(line)
	text = "item horizon console not executed"
	ok = not problem and len(answers) >= 1 and not early
	checks.append((ok, "%s (%s)" % (text, answers[0]) if ok else "%s: %s" % (text, problem or answers)))
	return checks
