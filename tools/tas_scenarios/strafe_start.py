"""The strafebot's state as the editor shows it, the tokens of a strafed jump, and a jump on the start
(plan 2 Task 16, the play test's P6 and P7).

Two game starts, driven by "tas_editor_ui" pointer and key events, each followed by
"tas_editor_dump" (its "row" lines are the outline's rows as BuildNodeViews makes them) and
"tas_editor_text":
- bar (autostart mode 0, "tas_strafebot 1" in the console before the project opens): the project
  tas_test_place_bar of edit_place (edit_place.synthetic_script: synthetic, the run-up of the Bar fixture
  barlift.ltx and four plain jumps, no strafebot token; barlift.ltx itself starts with tas_strafebot 1).
  The dump after opening; then the first "Strafe jump" row clicked in the outline and K (add a strafe
  jump after it).
- start (autostart mode 1, the early start): the project tas_test_base on the tower; Ctrl+A and
  Delete (every node after the start goes), the start row clicked, W on the key pad, K.

Checks: "jumps without a token run with the ambient state and say so" (bar, every jump row after
opening: strafed=1 ambient=1, the detail "ambient: on"); "K writes the bot's tokens around its jump
only" (no strafebot token in the script before its first +jump, the new jump's run holds
tas_strafebot 1, every jump row of before keeps strafed=1); "a strafed jump added on the start
fires" (start: the jump's airborne() resolves, a waitPH(1) stands before its run, the prediction goes
on to the script's end). The outside replay runs the same script the same way: the editor's
prediction is the replay (session_basic, ideal_session), so no second start is made.
"""
import os
import re

NAME = "strafe_start"
ORDER = 226

BAR_TEST = """@log strafe_start bar begin
@timeout 240
@wait_menu
tas_strafebot 1
tas_editor_open tas_test_place_bar
@wait editor edit
@wait_frames 30
@log strafe_start step open
tas_editor_dump
tas_editor_ui click text:outline:Strafe_jump
@wait_frames 5
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 2
tas_editor_ui key kK
tas_editor_ui keyup kK
@wait_frames 2
@wait editor edit
@wait_frames 5
@wait editor edit
@log strafe_start step k
tas_editor_dump
tas_editor_text
tas_editor_close
@wait_menu
@log strafe_start bar end
@flush
quit
"""

START_TEST = """@log strafe_start start begin
@timeout 240
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_ui at panel:outline
tas_editor_ui key kLCONTROL
tas_editor_ui key kA
tas_editor_ui keyup kA
tas_editor_ui keyup kLCONTROL
@wait_frames 2
tas_editor_ui key kDELETE
tas_editor_ui keyup kDELETE
@wait_frames 2
@wait editor edit
@wait_frames 10
tas_editor_ui click text:outline:Start
@wait_frames 5
@wait editor edit
tas_editor_ui click key_unheld:0
@wait_frames 5
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 2
tas_editor_ui key kK
tas_editor_ui keyup kK
@wait_frames 2
@wait editor edit
@wait_frames 5
@wait editor edit
@log strafe_start step k
tas_editor_dump
tas_editor_text
tas_editor_close
@wait_menu
@log strafe_start start end
@flush
quit
"""

ROW_LINE = re.compile(r"^\[tas_editor\] row (-?\d+) jump=(\d) strafed=(\d) side=(-?\d+) ambient=(\d) tick=(-?\d+) title=(.*) detail=(.*)$")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=(-?\d+) tick=(-?\d+) text=(.*)$")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=\S+ status=(\S+) horizon=(\S+) ")


def by_step(result):
	found = {}
	name = None
	for line in result.log_text.splitlines():
		line = line.strip()
		if line.startswith("[tas_test] strafe_start step "):
			name = line.split(" step ", 1)[1].strip()
			found[name] = []
			continue
		if name:
			found[name].append(line)
	return found


def rows_of(lines):
	return [m for m in (ROW_LINE.match(l) for l in lines) if m]


def events_of(result):
	texts = [l.split("text| ", 1)[1].rstrip() for l in result.lines("[tas_editor] text|") if "text| " in l]
	out = []
	inside = False
	for t in texts:
		s = t.strip()
		if s.startswith("["):
			inside = s.lower() == "[script_event]"
			continue
		if inside and s and not s.startswith(";"):
			out.append(s)
	return out


def run(h, options):
	session_basic = h.scenario_helper("session_basic")
	edit_place = h.scenario_helper("edit_place")
	session_basic.install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.install_appdata_script("tas_test_place_bar.ltx", edit_place.synthetic_script(h))
	h.install_saves({"tas_test_base": "cnpptower", "tas_test_place_bar": "tasdev_bar_south"})
	h.move_config_file_aside("main.ltx")
	checks = []
	for name, test, early in (("bar", BAR_TEST, "0"), ("start", START_TEST, "1")):
		result, _ = session_basic.play(h, "strafe_start_%s" % name, test, early, "ss_%s" % name)
		problem = h.run_problem(result)
		if problem:
			checks.append((False, "strafe_start %s: run: %s" % (name, problem)))
		for line in result.lines("[tas_editor] "):
			if any(w in line for w in (" row ", " node ", " path ", " none (", "error", "text| ")):
				h.note("%s: %s" % (name, line))
		errors = [l for l in result.lines("[tas_editor] error")] + [l for l in result.lines("[tas_editor] ") if " none (" in l and "(held)" not in l]
		checks.append((not errors, "strafe_start %s: no error line" % name + ("" if not errors else ": " + "; ".join(errors))))
		steps = by_step(result)
		events = events_of(result)
		if name == "bar":
			jumps = [r for r in rows_of(steps.get("open", [])) if r.group(2) == "1"]
			bad = ["row %s strafed=%s ambient=%s detail=%s" % (r.group(1), r.group(3), r.group(5), r.group(8)) for r in jumps if r.group(3) != "1" or r.group(5) != "1" or "ambient: on" not in r.group(8)]
			ok = len(jumps) == 4 and not bad
			text = "strafe_start bar: jumps without a token run with the ambient state and say so"
			line = "%d jump rows%s" % (len(jumps), ("; " + "; ".join(bad)) if bad else (", e.g. '%s' / '%s'" % (jumps[0].group(7), jumps[0].group(8)) if jumps else ""))
			checks.append((ok, "%s (%s)" % (text, line) if ok else "%s: %s" % (text, line)))
			after = [r for r in rows_of(steps.get("k", [])) if r.group(2) == "1"]
			head = []
			for e in events:
				if "+jump" in e:
					break
				head.append(e)
			head_tokens = [e for e in head if "tas_strafebot" in e]
			new_runs = [e for e in events if "tas_strafebot 1" in e and "+jump" in e]
			kept = len(after) == 5 and all(r.group(3) == "1" for r in after)
			ok = not head_tokens and new_runs and kept
			text = "strafe_start bar: K writes the bot's tokens around its jump only"
			line = "head %s; runs with tokens %s; jump rows after K %s" % (" | ".join(head), " | ".join(new_runs), ", ".join("%s:%s/%s" % (r.group(1), r.group(3), r.group(5)) for r in after))
			checks.append((ok, "%s (%s)" % (text, line) if ok else "%s: %s" % (text, line)))
		else:
			lines = steps.get("k", [])
			nodes = [m for m in (NODE_LINE.match(l) for l in lines) if m]
			air = [m for m in nodes if m.group(4).strip() == "airborne()"]
			horizon = None
			for l in lines:
				m = PATH_LINE.match(l)
				if m:
					horizon = m.group(3)
			lead = any(e.startswith("waitPH(1)") for e in events)
			ok = len(air) == 1 and int(air[0].group(3)) >= 0 and lead and horizon == "end"
			text = "strafe_start start: a strafed jump added on the start fires"
			line = "airborne() at %s, events %s, horizon %s" % (air[0].group(3) if air else "-", " | ".join(events), horizon)
			checks.append((ok, "%s (%s)" % (text, line) if ok else "%s: %s" % (text, line)))
	return checks
