"""A text that reaches the session during a live run ends that run at once through its regular end,
and the text joins the reload of that end (fix round 1 of plan 1 Task 15, the controller's ruling on
C-M8 of the whole-branch review: the run verified a text that is no longer the document's).

The project is session_basic's tas_test_base (723 samples, a real-time live run of about 7 s), early
start mode 0, one game start: open, Edit, dump.
- "tas_editor_live realtime", wait for the live state, 400 ms, "tas_editor_load_text" of the script
  with its last wait shortened by 50 ticks; Edit, dump.
- "tas_editor_live realtime", wait for the live boot, "tas_editor_load_text" of the script with its last
  wait shortened by 100 ticks (the text arrives while the live run's boot loads); Edit, dump.

Checks:
- "a text during a live run ends it at once": between the first live request and its Edit one "live
  ended" line, whose reason names the text change and whose tick count is below the route's length;
  exactly two loads (the live boot and the one reload); the dump has the new text's path (50 ticks
  shorter than the opening's), PREDICTED, verify NEVER.
- "a text during the live boot joins that boot": between the second live request and its Edit one
  "live ended" line with the text change and ticks=0, one load in all; the dump has the new text's path
  (100 ticks shorter), PREDICTED, verify NEVER.
- no "[tas_editor] error" line.
"""
import importlib.util
import os
import re

_spec = importlib.util.spec_from_file_location("tas_scenario_session_basic_helpers_lt", os.path.join(os.path.dirname(os.path.abspath(__file__)), "session_basic.py"))
session_basic = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(session_basic)

NAME = "live_text"
ORDER = 235

TEST = """@log live_text begin
@timeout 240
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_dump
@log live_text live
tas_editor_live realtime
@wait editor live
@wait_ms 400
tas_editor_load_text tas_test_live_text_a.ltx
@wait_frames 3
@wait editor edit
@log live_text live end
tas_editor_dump
@log live_text boot
tas_editor_live realtime
@wait editor liveboot
tas_editor_load_text tas_test_live_text_b.ltx
@wait_frames 3
@wait editor edit
@log live_text boot end
tas_editor_dump
tas_editor_close discard
@wait_menu
@log live_text end
@flush
quit
"""

STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=\S+ status=(\S+) ")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) ")
ENDED_LINE = re.compile(r"^\[tas_editor\] live ended: (.*) ticks=(\d+) wall_ms=\d+ paced_ticks=\d+$")
LOADING = "Loading saved game"
TEXT_REASON = "the text changed"


def dumps(lines):
	out = []
	current = None
	for line in lines:
		m = STATE_LINE.match(line)
		if m:
			current = {"state": m.group(1)}
			out.append(current)
			continue
		if current is None:
			continue
		m = PATH_LINE.match(line)
		if m:
			current["ticks"], current["status"] = int(m.group(1)), m.group(2)
		m = VERIFY_LINE.match(line)
		if m:
			current["verify"] = m.group(1)
	return out


def between(lines, begin, end):
	b = [i for i, l in enumerate(lines) if l == begin]
	e = [i for i, l in enumerate(lines) if l == end]
	return lines[b[0]:e[0]] if b and e and b[0] < e[0] else None


def script_text(base, shorter):
	"""The base script with its last wait (waitPH(300)) shortened by `shorter` ticks."""
	assert base.count("waitPH(300)") == 1
	return base.replace("waitPH(300)", "waitPH(%d)" % (300 - shorter))


def run(h, options):
	source = os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")
	session_basic.install_appdata_script(h, "tas_test_base.ltx", source)
	base = h.read_text(source)
	h.install_appdata_file(os.path.join(h.appdata_tests_dir(), "tas_test_live_text_a.ltx"), script_text(base, 50))
	h.install_appdata_file(os.path.join(h.appdata_tests_dir(), "tas_test_live_text_b.ltx"), script_text(base, 100))
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test("live_text", TEST)
	h.write_config(session_basic.overrides("0"), "live_text")
	result = h.run_game(240)
	checks = []
	problem = h.run_problem(result)
	if problem:
		checks.append((False, "live_text run: %s" % problem))
	lines = [l.strip() for l in result.log_text.splitlines()]
	for line in result.lines("[tas_editor] "):
		if any(w in line for w in ("live", "text bytes", "state=", "path ticks", "verify=", "error")):
			h.note(line)
	opened = dumps(lines)
	route = opened[0]["ticks"] if opened and "ticks" in opened[0] else None

	for label, begin, end, shorter, two_loads in (
			("a text during a live run ends it at once", "[tas_test] live_text live", "[tas_test] live_text live end", 50, True),
			("a text during the live boot joins that boot", "[tas_test] live_text boot", "[tas_test] live_text boot end", 100, False)):
		part = between(lines, begin, end)
		after = between(lines, end, "[tas_test] live_text end")
		if part is None or after is None or route is None:
			checks.append((False, "%s: markers or the opening's dump missing (%s)" % (label, problem or "-")))
			continue
		ended = [ENDED_LINE.match(l) for l in part if l.startswith("[tas_editor] live ended:")]
		loads = len([l for l in part if l.startswith(LOADING)])
		d = dumps(after)
		d = d[0] if d else {}
		ticks_ok = bool(ended) and ended[0] is not None and (int(ended[0].group(2)) < route - 1 if two_loads else int(ended[0].group(2)) == 0)
		ok = len(ended) == 1 and ended[0] is not None and TEXT_REASON in ended[0].group(1) and ticks_ok \
			and loads == (2 if two_loads else 1) and d.get("state") == "edit" and d.get("ticks") == route - shorter \
			and d.get("status") == "PREDICTED" and d.get("verify") == "NEVER"
		detail = "live ended %s; loads %d; dump %s; route %d" % ([m.group(0) if m else "?" for m in ended], loads, d, route)
		checks.append((ok, "%s (%s)" % (label, detail) if ok else "%s: %s" % (label, detail)))

	errors = result.lines("[tas_editor] error")
	checks.append((not errors, "live_text no error line" + ("" if not errors else ": " + "; ".join(errors))))
	return checks
