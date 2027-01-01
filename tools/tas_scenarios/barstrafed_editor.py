"""The user's Bar route in the editor (plan 3 Task 17, step 3).

The project tas_test_bs: the Bar fixture, the user's barlift.ltx, without its [editor] section
(bar_fixture.without_editor(bar_fixture.text()), rulings S-48, S-65), in the private application-data script
root; its save_name stays tas_barstrafed, the user's save copied under its own name (bar_fixture.install_save).
Every other active level script of l05_bar in the copy's config folder is switched off for the run
by an override in the private script root (h.hide_level_scripts), so the project is the only level script of l05_bar.
The configuration is the user's (barstrafed_common.user_values, read from the user's user.ltx at run time),
with the early autostart pinned: the pass conditions below are written for that start mode.

Game 1, the editor: open tas_test_bs and wait for the first run ("@wait editor edit"), dump, statistics
(summary and jumps), export the predicted trace (bse_editor); ten edits of the yaw that follows the first
jump's landing (the first item of the node of the first "ground()" wait, "yaw(-27)"), each by 0.1 degree:
up to -26.5 and back down to -27 (the tenth edit restores the text), each followed by "tas_editor_hash"
once the re-simulation has ended; the work range ends at ROUTE_LIMIT (a seek beyond it, "tas_editor_limit",
reset: the reset simulates again to the playhead and stops at the work-range end; wait; the playhead back
to 0, where the first run left it; dump); "tas_editor_verify" (the default pace, real) and wait, dump,
export the live run's trace (bse_live); the same ten edits again; dump; close without saving. The brief asks for the edits after the verification;
the block before it shows whether a reload comes from the edits or from the verification before them.

The route and the monster (fix round 1, ruling 2): the route's last landing is at tick 2119 and the script
finishes at tick 2199 with the lift onto the roof (play test P3); a Bar pseudodog can reach the actor at
another tick in every live run (plan 3 Task 19). So the verification covers a work range that ends at
ROUTE_LIMIT, shortly after the route's last landing, and the trace comparisons pass on the route up to its
last landing (the last jump of the first run's statistics, traced at its landing tick plus the trace's start
tick); the tail up to the horizon is a NOTE line.

Game 2, outside the editor: the same project file autostarts after a load of tas_barstrafed from the main
menu, trace bse_outside, stopped so that its trace has as many records as the predicted one (or ended by the
script's own finish).

Checks:
- "first run": the session reached Edit after the open, with a path; the dump's status, horizon, reason,
  notices and finish tick are a NOTE line.
- "predicted == outside through the route's last landing": the exported trace and the outside trace agree
  on every tick up to the route's last landing (barstrafed_common.first_difference_through). The whole
  traces (tools/tas_trace_compare.py) and the first difference up to the horizon are a NOTE line.
- "verification of the route": the dump before it shows the horizon "limit" at ROUTE_LIMIT, the route's
  last landing lies inside the work range, the verdict after "tas_editor_verify" is VERIFIED, and the
  live run's trace equals the predicted one through the route's last landing. ROUTE_LIMIT is fitted to
  the fixture: a change that moves the route's last landing past it fails this check with a text that
  names the cause.
- "statistics against the speedometer": per jump of the statistics, takeoff_speed, peak_speed and length
  next to the outside run's jmax and gap (NOTE lines); the check passes when peak_speed equals jmax and
  length equals gap (both to 3 decimals) for every jump both have. The pairing is by order: the statistics'
  jumps and the speedometer's jumps (gap at least barstrafed_common.JUMP_MIN_GAP).
- "ten yaw edits and back after the first run" and "... after the verification": every edit was applied,
  the path hash after the tenth equals the hash before the first, and the "Loading saved game" lines
  counted per edit (edit_block) are what the start mode gives (fix round 1, ruling 3): none at the edits
  after the first run; exactly one, at the first edit, after the verification (the early start mode
  brings the world back lazily to the playhead at 0, and the stored states do not survive the
  verification's loads; with the playhead at the work-range end the return re-simulates to it and no
  edit reloads, seen in fix round 1). The line names the edits that reloaded.
"""
import os
import re

NAME = "barstrafed_editor"
ORDER = 211

KEY = "tas_test_bs"
SAVE = "tas_barstrafed"		# the fixture's save_name (bar_fixture.SAVE)
GAME_TIMEOUT_S = 480
# The end of the verification's work range. The fixture's last landing is at tick 2119 and its finish at tick
# 2199 (play test P3, 2026-11-22); the check fails when a landing lies beyond the range. The fixture's bytes
# are fixed (bar_fixture checks its sha1), so the value changes only with the fixture. A Bar pseudodog met the
# old route itself at tick 946 once, after a load from inside the level (bar_m_pseudodog_e_0000, Task 17 fix
# round 1).
ROUTE_LIMIT = 2150
# The first "ground()" node of the fixture starts with yaw(-27), as the old route's did.
YAW_STEPS = ("-26.9", "-26.8", "-26.7", "-26.6", "-26.5", "-26.6", "-26.7", "-26.8", "-26.9", "-27")
LOADING = "Loading saved game"

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=(-?\d+)$")
STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=\d+ simulated_to=(\d+) notices=([0-9a-f]+) first_notice_tick=(-?\d+) rerun_differs=(-?\d+)$")
FINISH_LINE = re.compile(r"^\[tas_editor\] finish_tick=(-?\d+)$")
HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=([0-9A-F]{8})$")
SUMMARY_LINE = re.compile(r"^\[tas_editor\] stats summary .*$")
JUMP_LINE = re.compile(r"^\[tas_editor\] stats jump (\d+) takeoff=(\d+) landing=(\d+) length=(\S+) air=(\S+) height=(\S+) "
	r"takeoff_speed=(\S+) peak_speed=(\S+) landing_speed=(\S+) bot=(\d)$")
EXPORT_LINE = re.compile(r"^\[tas_editor\] exported trace (\S+) records=(\d+)$")


def event_items(text):
	"""The items of [script_event] in order, as stripped texts (separated by ';' and line ends)."""
	items, inside = [], False
	for raw in text.splitlines():
		line = raw.strip()
		if line.startswith("[") and line.endswith("]"):
			inside = line.lower() == "[script_event]"
			continue
		if inside:
			items += [piece.strip() for piece in line.split(";") if piece.strip()]
	return items


def is_wait(item):
	name = item.split("(", 1)[0].strip().lower()
	return name in ("waitph", "waitms", "loadingstage", "airborne", "ground", "zone")


def first_ground_node(text):
	"""(node, first item) of the node of the first "ground()" wait: nodes are numbered as in the dump, node 0
	is the start and node k begins at the k-th wait (core/TasEdDocument.inl BuildNodes)."""
	items = event_items(text)
	waits = 0
	for index, item in enumerate(items):
		if is_wait(item):
			waits += 1
			if item.replace(" ", "").lower() == "ground()":
				return waits, items[index + 1] if index + 1 < len(items) else ""
	return -1, ""


def edit_lines(node, block):
	"""The ten yaw edits, each followed by the path's hash once its re-simulation has ended, between two markers."""
	lines = ["tas_editor_hash", "@log barstrafed editor %s" % block]
	for value in YAW_STEPS:
		lines += ["tas_editor_item_set %d 0 yaw(%s)" % (node, value), "@wait_frames 3", "@wait editor edit", "tas_editor_hash"]
	return lines + ["@log barstrafed editor %s end" % block]


def editor_test(node):
	lines = ["@log barstrafed editor begin", "@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu", "tas_editor_open " + KEY,
		"@wait editor edit", "@log barstrafed editor opened", "tas_editor_dump", "tas_editor_stats summary", "tas_editor_stats jumps",
		"tas_editor_export_trace bse_editor", "@log barstrafed editor opened end"]
	lines += edit_lines(node, "edits_first")
	lines += ["@log barstrafed editor limit", "tas_editor_seek %d" % (ROUTE_LIMIT + 100), "@wait_frames 3", "@wait editor edit",
		"tas_editor_limit %d" % ROUTE_LIMIT, "tas_editor_reset", "@wait_frames 3", "@wait editor edit", "tas_editor_seek 0", "@wait_frames 3",
		"@wait editor edit",
		"tas_editor_dump", "@log barstrafed editor limit end"]
	lines += ["@log barstrafed editor verify", "tas_editor_verify", "@wait_frames 3", "@wait editor edit", "@log barstrafed editor verified",
		"tas_editor_dump", "tas_editor_export_trace bse_live live", "@log barstrafed editor verified end"]
	lines += edit_lines(node, "edits")
	lines += ["tas_editor_dump", "tas_editor_close discard", "@wait_menu", "@log barstrafed editor end", "@flush", "quit", ""]
	return "\n".join(lines)


def outside_test(frames):
	return "\n".join(["@log barstrafed run editor_outside", "@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu",
		"tas_trace bse_outside", "start server(%s/single/alife/load) client(localhost)" % SAVE, "@wait_script_start",
		"@wait_frames %d" % frames, "tas_replayer_stop", "@wait_frames 5", "@log barstrafed editor outside end", "@flush", "quit", ""])


def between(lines, begin, end):
	"""The lines after the line that is begin, up to the line that is end (markers match whole lines)."""
	inside, found = False, []
	for line in lines:
		if line == begin:
			inside = True
		elif inside and line == end:
			return found
		elif inside:
			found.append(line)
	return found


def matches(regex, lines):
	return [m for m in (regex.match(line) for line in lines) if m]


def edit_block(lines, before_lines):
	"""(applied, hashes, reloaded) of one block of ten edits: the edit lines, the path hashes (the one before
	the first edit from before_lines, then one per edit), and the 1-based edits that reloaded (a "Loading
	saved game" line counted to the edit it follows; 0 for one before the first edit)."""
	applied = [l for l in lines if l.startswith("[tas_editor] edit tas_editor_item_set ")]
	hashes = [m.group(2) for m in matches(HASH_LINE, before_lines)] + [m.group(2) for m in matches(HASH_LINE, lines)]
	reloaded, edit_index = [], 0
	for l in lines:
		if l.startswith("[tas_editor] edit tas_editor_item_set "):
			edit_index += 1
		elif l.startswith(LOADING):
			reloaded.append(edit_index)
	return applied, hashes, reloaded


def edit_block_ok(applied, hashes, reloaded, expected_reloads):
	"""Every edit applied, the hash after the tenth equals the hash before the first, the reloads as expected."""
	return len(applied) == len(YAW_STEPS) and len(hashes) == len(YAW_STEPS) + 1 and hashes[0] == hashes[-1] \
		and reloaded == list(expected_reloads)


def run(h, options):
	common = h.scenario_helper("barstrafed_common")
	outside_module = h.scenario_helper("barstrafed_outside")
	fixture = h.scenario_helper("bar_fixture")
	text = fixture.without_editor(fixture.text())
	node, item = first_ground_node(text)
	target = os.path.join(h.APPDATA, "tas_scripts", KEY + ".ltx")
	h.make_dirs(os.path.dirname(target))
	for path in (target, target + ".tmp", target + ".autosave", target + ".autosave.found", target + ".path", target + ".path.tmp",
			target + ".path.old"):
		if path not in h._added_files:
			h._added_files.append(path)
	h.write_text(target, text)
	h.hide_level_scripts("l05_bar")
	fixture.install_save(h)
	values, notes = common.user_values(os.path.join(h.USER_APPDATA, "user.ltx"))
	for note in notes:
		print("NOTE barstrafed configuration: " + note, flush=True)
	# The pass conditions are those of the early start mode (ROUTE_LIMIT comes from its ticks, the one reload
	# after the verification from its lazy return), so the mode is pinned whatever the user's file says.
	values["tas_replayer_level_scripts_early"] = "1"
	checks = []
	if node < 0 or item.replace(" ", "") != "yaw(-27)":
		return [(False, "barstrafed editor: the first ground() node is %d with first item %r, not yaw(-27)" % (node, item))]

	for name in ("bse_editor", "bse_live", "bse_outside"):
		h.keep_trace(name, "stale")
	h.install_test("barstrafed_editor", editor_test(node))
	h.write_config(values, "barstrafed_editor")
	editor = h.run_game(GAME_TIMEOUT_S)
	predicted = h.keep_trace("bse_editor", "barstrafed_editor")
	live = h.keep_trace("bse_live", "barstrafed_editor")
	for line in editor.lines("[tas_editor]"):
		if not line.startswith(("[tas_editor] side contact", "[tas_editor] friction")):
			h.note("editor: " + line)

	# The outside run is stopped so that its trace has as many records as the predicted one (a trace holds the
	# tick on which the script starts, the waited frames and the tick of the stop: frames + 2 records).
	records = h.trace_records(predicted)
	h.install_test("barstrafed_editor_outside", outside_test(records - 2 if records and records > 2 else outside_module.ROUTE_FRAMES["1"]))
	h.write_config(values, "barstrafed_editor_outside")
	outside = h.run_game(outside_module.GAME_TIMEOUT_S)
	outside_trace = h.keep_trace("bse_outside", "barstrafed_editor")

	problems = ["%s: %s" % (name, p) for name, p in (("editor", h.run_problem(editor)), ("outside", h.run_problem(outside))) if p]
	errors = [line for line in editor.log_lines if line.startswith("[tas_editor] error")]
	if errors:
		problems.append("editor: " + "; ".join(errors[:3]))
	if problems:
		checks.append((False, "barstrafed editor runs complete: " + "; ".join(problems)))
	else:
		checks.append((True, "barstrafed editor runs complete"))

	log = editor.log_lines
	opened = between(log, "[tas_test] barstrafed editor opened", "[tas_test] barstrafed editor opened end")
	verified = between(log, "[tas_test] barstrafed editor verified", "[tas_test] barstrafed editor verified end")

	# First run.
	states, paths = matches(STATE_LINE, opened), matches(PATH_LINE, opened)
	heads, finish = matches(PLAYHEAD_LINE, opened), matches(FINISH_LINE, opened)
	if states and paths:
		p = paths[0]
		print("NOTE barstrafed editor first run: state %s, path ticks %s hash %s, status %s, horizon %s at tick %s, reason %s, "
			"unvouched_from %s, notices %s first at %s, rerun_differs %s, finish_tick %s" % (states[0].group(1), p.group(1), p.group(2),
			p.group(3), p.group(4), p.group(5), p.group(6), p.group(7), heads[0].group(2) if heads else "-",
			heads[0].group(3) if heads else "-", heads[0].group(4) if heads else "-", finish[0].group(1) if finish else "-"), flush=True)
	ok = bool(states) and states[0].group(1) == "edit" and bool(paths) and int(paths[0].group(1)) > 0
	checks.append((ok, "barstrafed editor first run (%s)" % ("path ticks %s, horizon %s, reason %s" % (paths[0].group(1), paths[0].group(4),
		paths[0].group(6)) if paths else "no dump")))

	# The route's last landing, from the first run's statistics, as a trace tick of the exported path.
	stats = matches(JUMP_LINE, opened)
	last_landing = max(int(m.group(3)) for m in stats) if stats else -1
	start, _ = common.read_trace_rows(predicted)
	route_end = last_landing + (start or 0) if last_landing >= 0 else 0

	# Predicted against outside: the route is the pass condition, the tail to the horizon a NOTE.
	where = common.first_difference_through(predicted, outside_trace, route_end) if route_end else "no statistics jump"
	checks.append((not where, "barstrafed editor predicted == outside through the route's last landing (trace tick %d)%s"
		% (route_end, ": " + where if where else "")))
	same, line = h.identical_traces(predicted, outside_trace)
	_, predicted_records = common.read_trace(predicted)
	_, outside_records = common.read_trace(outside_trace)
	last = min(max(predicted_records) if predicted_records else 0, max(outside_records) if outside_records else 0)
	tail = common.first_difference_through(predicted, outside_trace, last)
	print("NOTE barstrafed editor predicted == outside, whole traces: %s; through the shorter trace (trace tick %d): %s" % (
		line, last, tail or "identical"), flush=True)

	# Verification over the work range that ends shortly after the route.
	verdicts = matches(VERIFY_LINE, verified)
	limited = matches(PATH_LINE, between(log, "[tas_test] barstrafed editor limit", "[tas_test] barstrafed editor limit end"))
	_, live_records = common.read_trace(live)
	where = common.first_difference_through(predicted, live, route_end) if route_end else "no statistics jump"
	verdict = verdicts[0].group(1) if verdicts else "none"
	inside = 0 <= last_landing < ROUTE_LIMIT
	text = "barstrafed editor verification of the route (work range to tick %d%s, route's last landing at tick %d; verdict %s, tick %s, " \
		"reason %s; live trace %s records, against the predicted %s)" % (ROUTE_LIMIT,
		", horizon %s at %s" % (limited[0].group(4), limited[0].group(5)) if limited else ", no dump", last_landing, verdict,
		verdicts[0].group(2) if verdicts else "-", verdicts[0].group(3) if verdicts else "-", len(live_records),
		"identical through trace tick %d" % route_end if not where else where)
	ranged = bool(limited) and limited[0].group(4) == "limit" and int(limited[0].group(5)) == ROUTE_LIMIT
	if not inside:
		text += ": the route's last landing lies beyond the work range"
	if not ranged:
		text += ": the path before the verification does not end at the work range"
	checks.append((verdict == "VERIFIED" and inside and ranged and not where, text))

	# Statistics against the speedometer of the outside run.
	speedometer = common.jumps(common.landings(common.lines_by_run(outside.log_lines).get("editor_outside", [])))
	rows, agree = [], 0
	for index in range(max(len(stats), len(speedometer))):
		s = stats[index] if index < len(stats) else None
		m = speedometer[index] if index < len(speedometer) else None
		row = "jump %d: stats %s, speedometer %s" % (index + 1,
			"takeoff=%s landing=%s takeoff_speed=%s peak_speed=%s length=%s" % (s.group(2), s.group(3), s.group(7), s.group(8), s.group(4)) if s else "-",
			"jmax=%s gap=%s takeoff_tick=%d landing_tick=%d" % (m[3], m[4], m[1], m[2]) if m else "-")
		print("NOTE barstrafed editor statistics " + row, flush=True)
		if s and m and s.group(8) == m[3] and s.group(4) == m[4]:
			agree += 1
		rows.append(row)
	both = min(len(stats), len(speedometer))
	checks.append((both > 0 and agree == both, "barstrafed editor statistics against the speedometer (%d stats jumps, %d speedometer jumps, "
		"peak_speed == jmax and length == gap in %d of %d)" % (len(stats), len(speedometer), agree, both)))

	# Ten yaw edits and back: no reload after the first run, exactly one at the first edit after the verification.
	for block, label, expected in (("edits_first", "after the first run", ()), ("edits", "after the verification", (1,))):
		lines = between(log, "[tas_test] barstrafed editor %s" % block, "[tas_test] barstrafed editor %s end" % block)
		before_lines = between(log, "[tas_test] barstrafed editor %s" % ("opened end" if block == "edits_first" else "verified end"),
			"[tas_test] barstrafed editor %s" % block)
		applied, hashes, reloaded = edit_block(lines, before_lines)
		ok = edit_block_ok(applied, hashes, reloaded, expected)
		checks.append((ok, "barstrafed editor ten yaw edits and back %s, %s (node %d item 0, %d applied, hashes %s, reloads at edits %s)" % (
			label, "no reload" if not expected else "one reload at the first edit", node, len(applied), " ".join(hashes),
			" ".join(str(i) for i in reloaded) or "none")))
	return checks
