"""The lift tokens in the editor on the save elevarea (plan 2026-11-21-tas-elevator, Task 6; design 9).

The project tas_test_elev_ed is a level script in the private application-data script root: the header of
elev_common.anchor_text (the start zone around the save's position) with save_name = tas_test_elev, and the
fast pass of the solid (run p of elev_accel: 58 releases, 11.4617 m/s, liftexit() at g+8.01) written as a
two-stage chain (heights world Y, g from the start state):

	+crouch;+forward;waitPH(60);
	liftprimer(forward, back);
	liftaccel(back, <g+1.5>, floor=<g+0.63>);
	liftaccel(back, <g+8>, cap=11.5, final=<g+40>);
	liftexit();
	-back;waitPH(30);

The first stage has no final= and no cap, so its cells 227 and 222 come from the second stage by the chain
rule. The edit changes cap=11.5 of the second stage to cap=8: by the cap of the chain the first stage's cell 222
becomes 8, so the first stage plans 40 releases (7.93 m/s, every release below g+1.5) and the second holds;
the prediction changes from the first stage on. The tail waitPH(30) keeps at least MIN_COMMON common ticks in
both comparisons.

Three game starts (the anchor script of elev_common is not in the script root: two level scripts on one start
are joined into one program):
- game 1, outside: the project autostarts after a load of tas_test_elev from the menu, trace eed_out1, stopped
  after 330 frames;
- game 2, the editor: open, dump, export eed_pred1, "tas_editor_selftest quick", the edit of the second stage
  through "tas_editor_item_set <node> -1 <token>" (index -1: the node's wait), dump, hash, export eed_pred2, then
  "tas_editor_item_set <node> -1 +forward" (a token that is not a wait, refused: RF-M5), hash, dump, save (verify
  on save off), close; then the stop project (ruling S-62, S-63) tas_test_elev_stop, the chain project's header
  with autostart = off (else it joins the outside games' autostart) and the events
  "+forward;waitPH(5);liftaccel(back, <g+2>);velH(>=0);liftaccel(back, <g+3>, cap=1.5);waitPH(10);": open, dump,
  "tas_editor_verify", dump, export the live trace eed_stop_live, "tas_editor_close discard";
- game 3, outside as game 1 with trace eed_out2: the saved text autostarts (a pass of the solid at 7.93 m/s
  that breaks there is reported as it is).

Checks: the row titles of the first dump; eed_pred1 against eed_out1 and eed_pred2 against eed_out2 up to the
last tick both traces have (barstrafed_common.first_difference_through; fewer than MIN_COMMON common ticks is
a FAIL), with the plan lines of games 1 and 3 (the first stage plans for final g+40 in both, game 3 with
cap=8.0000) and node 4 of the second dump with the edited text; the edit moves the prediction from the first
stage on (eed_pred1 and eed_pred2 first differ before the tick node 4 begins at in the first dump, the tick of
node 3); the saved file differs from the written one in the edited token only; no lift line inside the editor
session and one hook line (stood=1) in each outside game; the self-test; a wait replaced by a token that is not a
wait is refused (one refusal line, hash and node count unchanged); the runs complete. The stop project: its
first liftaccel stands on the ground, so the prediction ends as a stall with the replayer's reason (path line
horizon=stall reason=liftaccel: lift lost: not jumping at its start, horizon_tick 5: the tick the liftaccel runs
in, after waitPH(5)); its two stages separated by velH(>=0) log the chain warning exactly once in the editor log
("[tas_editor] warning: ... is not chained to ..."; "also autostarts" shares the prefix) and the project opens; the stopped prediction verifies (verdict not DIFFERS) and in the
live trace the forward bit is set before the stop tick and clear on every record from the stop tick + 1 on
(liftaccel never touches forward: only the stop releases it).
"""
import os
import re

try:
	from tools import tas_lift_fit
except ImportError:
	import tas_lift_fit

NAME = "elev_editor"
ORDER = 305

KEY = "tas_test_elev_ed"
EDITOR_TIMEOUT_S = 300
OUTSIDE_TIMEOUT_S = 150
OUTSIDE_FRAMES = 330
MIN_COMMON = 280
# The node of the second liftaccel: node 0 is the start, node k begins at the k-th wait (waitPH(60), the
# primer, the two stages, liftexit, waitPH(30)).
EDIT_NODE = 4

ROW_LINE = re.compile(r"^\[tas_editor\] row (-?\d+) jump=\d strafed=\d side=-?\d+ ambient=\d tick=(-?\d+) title=(.*) detail=(.*)$")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=(-?\d+) tick=(-?\d+) text=(.*)$")
PLAN_LINE = re.compile(r"^\[tas_replayer\] liftaccel plan .* final=(-?[0-9.]+) ")
PLAN_CAP = " cap=8.0000 "
STANDING_LINE = re.compile(r"^\[tas_replayer\] liftexit: standing, vy=(-?[0-9.]+)$")
HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=([0-9A-F]{8})$")
REFUSAL = "[tas_editor] error: node %d keeps a wait: '+forward' is not a wait (tas_editor_node_del removes a node)"
SELFTEST_LINE = re.compile(r"^\[tas_editor\] selftest done pass=(\d+) fail=(\d+)$")
MATCHED_LINE = re.compile(r"^\[tas_replayer\] matched level script '([^']*)'")
ACCEL_TITLE = re.compile(r"^Lift accel to (-?[0-9.]+)( cap 11\.5)?$")
REISSUE = "[tas_lift] uncrouch reissue"
LIFT_LINES = ("[tas_lift]", "[tas_replayer] lift", "[tas_replayer] liftaccel", "[tas_replayer] liftexit", "[tas_replayer] liftprimer",
	"[strafebot] rearmed")
BEGIN, END = "[tas_test] elev editor begin", "[tas_test] elev editor end"
STOP_KEY = "tas_test_elev_stop"
STOP_BEGIN, STOP_END = "[tas_test] elev editor stop begin", "[tas_test] elev editor stop end"
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=\S+ status=\S+ horizon=(\S+) horizon_tick=(-?\d+) reason=(.*) unvouched_from=")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
STOP_REASON = "liftaccel: lift lost: not jumping at its start"
EDITOR_WARNING = "[tas_editor] warning:"
FORWARD = 1
STOP_NODE = 2		# the first liftaccel of the stop project (node 1 begins at waitPH(5))
# The tick the first liftaccel of the stop project runs in: waitPH(5) resolves at tick 5. The dump gives its node no
# tick (-1): a tick that ends in a stop reports no cells to the session (ReportTick), so the stop tick is checked
# against this tick of the script.
STOP_START_TICK = 5
CHAIN_WARNING = " is not chained to "


def heights(start):
	g = start["g"]
	return dict((key, "%.4f" % (g + offset)) for key, offset in (("y1", 1.5), ("floor", 0.63), ("y2", 8), ("final", 40)))


def tokens(start):
	"""(the second stage as written, the second stage after the edit)."""
	y = heights(start)
	return ("liftaccel(back, %s, cap=11.5, final=%s)" % (y["y2"], y["final"]), "liftaccel(back, %s, cap=8, final=%s)" % (y["y2"], y["final"]))


def project_text(c, start):
	"""The anchor's header with save_name, and the chain; LF line ends."""
	header = c.anchor_text(start).split("\n\n[script_event]")[0]
	y = heights(start)
	events = ["+crouch;+forward;waitPH(60);", "liftprimer(forward, back);", "liftaccel(back, %s, floor=%s);" % (y["y1"], y["floor"]),
		tokens(start)[0] + ";", "liftexit();", "-back;waitPH(30);"]
	return "%s\nsave_name = %s\n\n[script_event]\n%s\n" % (header, c.SAVE, "\n".join(events))


def stop_project_text(c, start):
	"""The stop project: the chain project's header with autostart = off; its first liftaccel stands on the ground."""
	header = c.anchor_text(start).split("\n\n[script_event]")[0]
	g = start["g"]
	events = "+forward;waitPH(5);liftaccel(back, %.4f);velH(>=0);liftaccel(back, %.4f, cap=1.5);waitPH(10);" % (g + 2, g + 3)
	return "%s\nautostart = off\nsave_name = %s\n\n[script_event]\n%s\n" % (header, c.SAVE, events)


def outside_test(label, trace):
	return "\n".join(["@log elev editor %s" % label, "@timeout %d" % (OUTSIDE_TIMEOUT_S - 30), "@wait_menu", "tas_trace %s" % trace,
		"start server(tas_test_elev/single/alife/load) client(localhost)", "@wait_script_start", "@wait_frames %d" % OUTSIDE_FRAMES,
		"tas_replayer_stop", "@log elev editor %s end" % label, "@flush", "quit", ""])


def editor_test(edited):
	return "\n".join(["@log elev editor begin", "@timeout %d" % (EDITOR_TIMEOUT_S - 30), "@wait_menu", "tas_editor_open " + KEY,
		"@wait editor edit", "tas_editor_dump", "tas_editor_export_trace eed_pred1", "tas_editor_selftest quick", "@wait editor edit",
		"tas_editor_item_set %d -1 %s" % (EDIT_NODE, edited), "@wait_frames 3", "@wait editor edit", "tas_editor_dump", "tas_editor_hash",
		"tas_editor_export_trace eed_pred2", "tas_editor_item_set %d -1 +forward" % EDIT_NODE, "@wait_frames 3", "@wait editor edit",
		"tas_editor_hash", "tas_editor_dump", "tas_editor_verify_on_save 0", "tas_editor_save", "tas_editor_close", "@wait_menu",
		"@log elev editor end", "@log elev editor stop begin", "tas_editor_open " + STOP_KEY,
		"@wait editor edit", "tas_editor_dump", "tas_editor_verify", "@wait_frames 3", "@wait editor edit", "tas_editor_dump",
		"tas_editor_export_trace eed_stop_live live", "tas_editor_close discard", "@wait_menu", "@log elev editor stop end", "@flush",
		"quit", ""])


def between(lines, begin, end):
	inside, found = False, []
	for line in lines:
		if line == begin:
			inside = True
		elif inside and line == end:
			return found
		elif inside:
			found.append(line)
	return found


def first_dump(lines):
	"""The lines of the first dump: up to the first "[tas_editor] dump end"."""
	out = []
	for line in lines:
		if line == "[tas_editor] dump end":
			return out
		out.append(line)
	return []


def second_dump(lines):
	"""The lines between the first and the second "[tas_editor] dump end"."""
	ends = [i for i, line in enumerate(lines) if line == "[tas_editor] dump end"]
	return lines[ends[0] + 1:ends[1]] if len(ends) >= 2 else []


def third_dump(lines):
	"""The lines between the second and the third "[tas_editor] dump end"."""
	ends = [i for i, line in enumerate(lines) if line == "[tas_editor] dump end"]
	return lines[ends[1] + 1:ends[2]] if len(ends) >= 3 else []


def first_differing_tick(common, path_a, path_b):
	"""The first record (script tick, counted from each trace's start) in which two traces differ, None when they
	agree on every record both have."""
	start_a, rows_a = common.read_trace_rows(path_a)
	start_b, rows_b = common.read_trace_rows(path_b)
	if not rows_a or not rows_b:
		return None
	for rel in range(min(max(rows_a) - start_a, max(rows_b) - start_b) + 1):
		if rows_a.get(start_a + rel) != rows_b.get(start_b + rel):
			return rel
	return None


def compare(common, predicted, outside):
	"""(ok, text): the two traces up to the last tick both have, at least MIN_COMMON common ticks."""
	if not (os.path.isfile(predicted) and os.path.isfile(outside)):
		return False, "trace missing (%s %s)" % (os.path.isfile(predicted), os.path.isfile(outside))
	start_a, rows_a = common.read_trace_rows(predicted)
	start_b, rows_b = common.read_trace_rows(outside)
	if not rows_a or not rows_b:
		return False, "empty trace (%d and %d records)" % (len(rows_a), len(rows_b))
	if start_a == start_b:
		last = min(max(rows_a), max(rows_b))
		count = last - start_a + 1
		where = common.first_difference_through(predicted, outside, last)
		starts = ""
	else:
		# The header's start tick of a trace exported after the self-test counts the self-test's reloads (seen:
		# 2428 against 2); the records are numbered from the trace's start, so they are compared from there.
		count = min(max(rows_a) - start_a, max(rows_b) - start_b) + 1
		where = ""
		for rel in range(count):
			a, b = rows_a.get(start_a + rel), rows_b.get(start_b + rel)
			if a is None or b is None:
				where = "record %d missing" % rel
				break
			if a != b:
				index = next(i for i in range(len(a)) if a[i] != b[i])
				where = "record %d field %s" % (rel, common.TRACE_FIELDS[index] if index < len(common.TRACE_FIELDS) else index)
				break
		starts = ", header start ticks %d and %d, records compared from each start" % (start_a, start_b)
	if where:
		return False, "%d common ticks, first difference %s%s" % (count, where, starts)
	if count < MIN_COMMON:
		return False, "only %d common ticks (at least %d)%s" % (count, MIN_COMMON, starts)
	return True, "identical on %d common ticks, %d and %d records%s" % (count, len(rows_a), len(rows_b), starts)


def without_editor_section(text):
	"""(the text without its [editor] section, the section's lines): a save writes start_hash= there (spec 13,
	X15), the script's own lines stay as they are."""
	kept, section, inside = [], [], False
	for line in text.splitlines(True):
		header = line.strip().lower()
		if header.startswith("[") and header.endswith("]"):
			inside = header == "[editor]"
		(section if inside else kept).append(line)
	return "".join(kept).rstrip("\r\n") + "\n", [line.strip() for line in section if line.strip()]


def first_plan_final(lines):
	plans = [m for m in (PLAN_LINE.match(line) for line in lines) if m]
	return (float(plans[0].group(1)), plans[0].string) if plans else (None, "no liftaccel plan line")


def run(h, options):
	c = h.scenario_helper("elev_common")
	common = h.scenario_helper("barstrafed_common")
	c.install(h)
	start = c.start_state(h)
	g = start["g"]
	anchor = os.path.join(h.APPDATA, "tas_scripts", c.ANCHOR)
	if os.path.isfile(anchor):
		os.remove(anchor)
	project = project_text(c, start)
	written, edited = tokens(start)
	target = os.path.join(h.APPDATA, "tas_scripts", KEY + ".ltx")
	h.make_dirs(os.path.dirname(target))
	for path in (target, target + ".tmp", target + ".autosave", target + ".autosave.found", target + ".path", target + ".path.tmp",
			target + ".path.old"):
		if path not in h._added_files:
			h._added_files.append(path)
	h.write_text(target, project)
	stop_target = os.path.join(h.APPDATA, "tas_scripts", STOP_KEY + ".ltx")
	for path in (stop_target, stop_target + ".tmp", stop_target + ".autosave", stop_target + ".autosave.found", stop_target + ".path",
			stop_target + ".path.tmp", stop_target + ".path.old"):
		if path not in h._added_files:
			h._added_files.append(path)
	h.write_text(stop_target, stop_project_text(c, start))
	values = c.config()
	for name in ("eed_out1", "eed_out2", "eed_pred1", "eed_pred2", "eed_stop_live"):
		h.keep_trace(name, "stale")

	h.install_test("elev_editor_out1", outside_test("out1", "eed_out1"))
	h.write_config(values, "elev_editor_out1")
	out1 = h.run_game(OUTSIDE_TIMEOUT_S)
	out1_trace = h.keep_trace("eed_out1", NAME)

	h.install_test("elev_editor_session", editor_test(edited))
	h.write_config(values, "elev_editor_session")
	editor = h.run_game(EDITOR_TIMEOUT_S)
	pred1 = h.keep_trace("eed_pred1", NAME)
	pred2 = h.keep_trace("eed_pred2", NAME)
	stop_live = h.keep_trace("eed_stop_live", NAME)
	saved = h.read_text(target) if os.path.isfile(target) else ""
	for line in editor.lines("[tas_editor]"):
		if line.startswith(("[tas_editor] row ", "[tas_editor] node ", "[tas_editor] edit ", "[tas_editor] selftest", "[tas_editor] path ",
				"[tas_editor] exported")):
			h.note("editor: " + line)

	h.install_test("elev_editor_out2", outside_test("out2", "eed_out2"))
	h.write_config(values, "elev_editor_out2")
	out2 = h.run_game(OUTSIDE_TIMEOUT_S)
	out2_trace = h.keep_trace("eed_out2", NAME)
	checks = []

	# The rows of the first dump: the two timers around the four lift rows, nothing else but the start.
	session = between(editor.log_lines, BEGIN, END)
	dump = first_dump(session)
	rows = [m for m in (ROW_LINE.match(line) for line in dump) if m]
	titles = [m.group(3) for m in rows if int(m.group(1)) > 0]
	starts = [m for m in rows if int(m.group(1)) <= 0]
	lifts = titles[1:-1] if len(titles) == 6 else []
	ok = len(titles) == 6 and len(starts) <= 1 and titles[0] == "Timer 60 steps" and titles[-1] == "Timer 30 steps" and len(lifts) == 4 \
		and lifts[0] == "Lift primer forward > back" and lifts[3] == "Lift exit"
	for index, offset, capped in ((1, 1.5, False), (2, 8.0, True)):
		m = ACCEL_TITLE.match(lifts[index]) if ok else None
		ok = ok and bool(m) and abs(float(m.group(1)) - (g + offset)) <= 0.001 and bool(m.group(2)) == capped
	text = "elev_editor: one row per lift token (%s)" % (", ".join(lifts) if ok else ("rows: " + " | ".join(titles)) if titles else "no dump")
	checks.append((ok, text))

	# Game 1 against the first prediction.
	matched = sorted(set(m.group(1) for m in (MATCHED_LINE.match(line) for line in out1.log_lines) if m))
	standing = [m for m in (STANDING_LINE.match(line) for line in out1.log_lines) if m]
	final1, plan1 = first_plan_final(out1.log_lines)
	same, how = compare(common, pred1, out1_trace)
	problems = []
	if not matched or any(not name.lower().startswith(KEY) for name in matched):
		problems.append("level scripts matched: %s" % (", ".join(matched) or "none"))
	if not [line for line in out1.log_lines if line.startswith("[tas_replayer] script finished")]:
		problems.append("no script finished line")
	if len(standing) != 1 or abs(float(standing[0].group(1))) > 0.01:
		problems.append("%d liftexit standing lines%s" % (len(standing), " (vy %s)" % standing[0].group(1) if standing else ""))
	if final1 is None or abs(final1 - (g + 40)) > 0.001:
		problems.append("first plan line: %s" % plan1)
	if not same:
		problems.append(how)
	text = "elev_editor: prediction equals the replay"
	checks.append((not problems, "%s (%s; %s)" % (text, how, plan1) if not problems else "%s: %s" % (text, "; ".join(problems))))

	# The edit of the second stage, game 3 against the second prediction.
	node_lines = [m for m in (NODE_LINE.match(line) for line in dump) if m and int(m.group(1)) == EDIT_NODE]
	node_lines2 = [m for m in (NODE_LINE.match(line) for line in second_dump(session)) if m and int(m.group(1)) == EDIT_NODE]
	edit_lines = [line for line in session if line.startswith("[tas_editor] edit tas_editor_item_set %d -1 " % EDIT_NODE)]
	final2, plan2 = first_plan_final(out2.log_lines)
	same2, how2 = compare(common, pred2, out2_trace)
	problems = []
	if not node_lines or node_lines[0].group(4) != written:
		problems.append("node %d of the dump is %s, not the second stage" % (EDIT_NODE, node_lines[0].group(4) if node_lines else "missing"))
	if len(edit_lines) != 1:
		problems.append("%d edit lines" % len(edit_lines))
	if not node_lines2 or node_lines2[0].group(4) != edited:
		problems.append("node %d of the second dump is %s, not the edited text" % (EDIT_NODE, node_lines2[0].group(4) if node_lines2 else "missing"))
	saved_script, editor_lines = without_editor_section(saved)
	if project.count(written) != 1 or saved_script != project.replace(written, edited):
		problems.append("the saved file is not the written one with the edited token (%d bytes saved): %r" % (len(saved), saved))
	if final2 is None or abs(final2 - (g + 40)) > 0.001 or PLAN_CAP not in plan2 + " ":
		problems.append("first plan line of game 3: %s" % plan2)
	if not same2:
		problems.append(how2)
	text2 = "elev_editor: after the edit of the second stage the prediction equals the replay"
	checks.append((not problems, "%s (%s; %s; saved [editor] %s)" % (text2, how2, plan2, " ".join(editor_lines) or "none") if not problems
		else "%s: %s" % (text2, "; ".join(problems))))

	# The edit moves the prediction from the first stage on: the first difference lies before the second stage
	# begins (the tick of the node before EDIT_NODE in the first dump: node k begins at the k-th wait).
	begin_lines = [m for m in (NODE_LINE.match(line) for line in dump) if m and int(m.group(1)) == EDIT_NODE - 1]
	begin = int(begin_lines[0].group(3)) if begin_lines else None
	diff = first_differing_tick(common, pred1, pred2) if os.path.isfile(pred1) and os.path.isfile(pred2) else None
	ok = diff is not None and begin is not None and diff < begin
	checks.append((ok, "elev_editor: the edit moves the prediction from the first stage on (first difference at tick %s, before tick %s of the "
		"second stage)" % (diff if diff is not None else "none", begin if begin is not None else "none")))

	# No lift line inside the session; one hook line, standing, in each outside game.
	inside = [line for line in session if any(part in line for part in LIFT_LINES)]
	counts = []
	for result in (out1, out2):
		lines = [line for line in result.log_lines if line.startswith(REISSUE)]
		counts.append("%d (%s)" % (len(lines), ", ".join("stood=1" if l.endswith("stood=1") else l[-8:] for l in lines)))
	ok = bool(session) and not inside and all(len([l for l in r.log_lines if l.startswith(REISSUE)]) == 1
		and [l for l in r.log_lines if l.startswith(REISSUE)][0].endswith("stood=1") for r in (out1, out2))
	text = "elev_editor: no lift line inside the session"
	detail = "games 1 and 3 hook lines %s" % " and ".join(counts)
	checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s%s" % (text, "session lines: " + " | ".join(inside[:3]) + "; " if inside
		else "" if session else "no session markers; ", detail)))

	# RF-M5: a wait replaced by a token that is not a wait is refused; the document stays as it was.
	refusals = [line for line in session if line == REFUSAL % EDIT_NODE]
	hashes = [m.group(0) for m in (HASH_LINE.match(line) for line in session) if m]
	nodes2 = [m for m in (NODE_LINE.match(line) for line in second_dump(session)) if m]
	nodes3 = [m for m in (NODE_LINE.match(line) for line in third_dump(session)) if m]
	extra = [line for line in session if line.startswith("[tas_editor] edit tas_editor_item_set %d -1 +forward" % EDIT_NODE)]
	ok = len(refusals) == 1 and len(hashes) == 2 and hashes[0] == hashes[1] and bool(nodes2) and len(nodes3) == len(nodes2) and not extra
	text = "elev_editor: a wait replaced by a token that is not a wait is refused"
	checks.append((ok, "%s (%s; %d nodes)" % (text, hashes[0], len(nodes3)) if ok else "%s: %d refusal lines, hashes %s, nodes %d and %d, "
		"edit lines %d" % (text, len(refusals), hashes, len(nodes2), len(nodes3), len(extra))))

	# The self-test.
	selftest = [m for m in (SELFTEST_LINE.match(line) for line in session) if m]
	ok = len(selftest) == 1 and int(selftest[0].group(2)) == 0 and int(selftest[0].group(1)) > 0
	checks.append((ok, "elev_editor: selftest quick passes (%s)" % (selftest[0].group(0) if selftest else "no selftest done line")))

	# The stop project (rulings S-62, S-63).
	stop = between(editor.log_lines, STOP_BEGIN, STOP_END)
	stop_paths = [m for m in (PATH_LINE.match(line) for line in stop) if m]
	stop_nodes = [m for m in (NODE_LINE.match(line) for line in first_dump(stop)) if m and int(m.group(1)) == STOP_NODE]
	verdicts = [m for m in (VERIFY_LINE.match(line) for line in stop) if m]
	for line in stop_paths + stop_nodes + verdicts:
		h.note("editor stop: " + line.group(0))
	horizon = stop_paths[0] if stop_paths else None
	node_tick = int(stop_nodes[0].group(3)) if stop_nodes else None
	stop_tick = int(horizon.group(3)) if horizon else None
	ok = horizon is not None and horizon.group(2) == "stall" and horizon.group(4) == STOP_REASON and stop_tick == STOP_START_TICK
	text = "elev_editor: a lift token that cannot go on ends the prediction with its reason"
	checks.append((ok, "%s (horizon_tick %s: the liftaccel's own tick; its node's tick in the dump %s)" % (text, stop_tick, node_tick)
		if ok else "%s: %s" % (text, horizon.group(0) if horizon else "no path line")))

	warnings = [line for line in editor.log_lines if line.startswith(EDITOR_WARNING) and CHAIN_WARNING in line]
	opened = bool(stop_paths) and not [line for line in stop if line.startswith("[tas_editor] error")]
	ok = len(warnings) == 1 and STOP_KEY in warnings[0] and opened
	text = "elev_editor: the chain warning is logged once in the session and the project opens"
	checks.append((ok, text if ok else "%s: %d warning lines (%s), opened %s" % (text, len(warnings), " | ".join(warnings[:2]), opened)))

	verdict = verdicts[-1].group(1) if verdicts else None
	problems = []
	if verdict is None or verdict == "DIFFERS":
		problems.append("verdict %s" % verdict)
	if not os.path.isfile(stop_live):
		problems.append("no live trace")
	elif stop_tick is not None:
		records = tas_lift_fit.load(stop_live)
		before = [r for r in records if r["tick"] < stop_tick]
		after = [r for r in records if r["tick"] > stop_tick]
		if not before or not before[-1]["mstate_wishful"] & FORWARD:
			problems.append("forward not set on the record before the stop tick")
		held = [r["tick"] for r in after if r["mstate_wishful"] & FORWARD]
		if not after or held:
			problems.append("%d records after the stop tick, forward on %s" % (len(after), held[:5]))
		h.note("editor stop: live trace %d records, %d after the stop tick %d" % (len(records), len(after), stop_tick))
	else:
		problems.append("no stop tick")
	text = "elev_editor: the stopped prediction verifies and the keys are released"
	checks.append((not problems, "%s (verdict %s)" % (text, verdict) if not problems else "%s: %s" % (text, "; ".join(problems))))

	# The runs.
	problems = ["%s: %s" % (name, p) for name, p in (("game 1", h.run_problem(out1)), ("editor", h.run_problem(editor)),
		("game 3", h.run_problem(out2))) if p]
	errors = [line for line in editor.log_lines if line.startswith("[tas_editor] error") and line != REFUSAL % EDIT_NODE]
	if errors:
		problems.append("editor: " + "; ".join(errors[:3]))
	checks.append((not problems, "elev_editor: runs complete" + (": " + "; ".join(problems) if problems else "")))
	return checks
