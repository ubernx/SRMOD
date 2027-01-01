"""levelchange(0) in game (Task 10 of the levelchange gate plan, step 1; spec section 6).

The synthetic script (levelchange_common.NO_EVENTS) walks backwards into the Bar's changer twice, each time with
levelchange(0): the No warps the actor to the changer's reject point (about 16 m west), the script turns again
and walks in a second time.

Game 1, the editor: open, dump and "tas_editor_notices" (the prediction), the predicted trace; Verify, dump,
notices, the live trace. Game 2, outside the editor: a menu load with a trace (lcn_full), then a quickload from
inside the level (the same level) with a trace (lcn_reload; the brief's games 2 and 3 in one start).

ONE touch in every world (Ruling U, spec 5.7): the touch tick L is what the live log line "level change rejected:
'<name>' at tick L" and the true run's "answer 0 (gate) at tick g" name, with L = g - (the trace's start tick);
the editor's mark (path index M) sits on the first sample that shows the answer's effect, the first one at the
reject point: M = L + 1. The traces of all worlds are identical, so the trace sample at M (trace tick start + M)
stands at the reject point. Nothing is compensated by a tolerance: the checks compare M == L + 1 exactly.

Checks:
- runs complete.
- "prediction": two "level change rejected" marks (bit 0x2000), none unvouching, and NO mark of the run carries the
  changer bit 0x10 (the gate waits from tick 0 and while walking in again), the path continues after the last mark.
- "verify": VERIFIED, one live "level change rejected" line per approach with L = M - 1.
- "true runs": per run two "answer 0 (gate)" lines with L = M - 1 (both boots: the same L, S2), one reject-warp
  line per answer, and the trace sample at M within 0.01 m of the warp position.
- "traces": predicted == live == full == reload through the script's end (the compared range reaches at least 45
  ticks past the second mark, the script's last cell); the game stays on l05_bar (every HOM line); no file of the
  private or the user's saved games folder is new or changed.
"""
import math

NAME = "levelchange_no"
ORDER = 308
WARP = (332.876, 5.769, -163.503)
WARP_TOLERANCE = 0.01		# the log line prints three decimals


def trace_position(common, trace, tick):
	start, rows = common.read_trace_rows(trace)
	row = rows.get(tick + (start or 0))
	return [common.hex_float(row[i]) for i in (3, 4, 5)] if row else None


def run(h, options):
	lc = h.scenario_helper("levelchange_common")
	common = h.scenario_helper("barstrafed_common")
	values = lc.prepare(h)
	key = "tas_test_lcn"
	lc.install_project(h, key, lc.script_text("levelchange_no", lc.NO_EVENTS))
	for name in ("lcn_editor", "lcn_live", "lcn_full", "lcn_reload"):
		h.keep_trace(name, "stale")
	private, real = lc.snapshot(h.saves_dir()), lc.snapshot(lc.user_saves_dir(h))

	h.install_test("levelchange_no_editor", lc.editor_test(key, "lcn", True))
	h.write_config(values, "levelchange_no_editor")
	editor = h.run_game(lc.GAME_TIMEOUT_S)
	predicted = h.keep_trace("lcn_editor", "levelchange_no")
	live = h.keep_trace("lcn_live", "levelchange_no")
	for line in editor.lines("[tas_editor]"):
		if line.startswith(("[tas_editor] notice", "[tas_editor] level change", "[tas_editor] live", "[tas_editor] verify", "[tas_editor] path")):
			h.note("editor: " + line)

	h.install_test("levelchange_no_outside", lc.outside_test("lcn", ("full", "reload")))
	h.write_config(values, "levelchange_no_outside")
	outside = h.run_game(lc.GAME_TIMEOUT_S)
	full = h.keep_trace("lcn_full", "levelchange_no")
	reload_trace = h.keep_trace("lcn_reload", "levelchange_no")
	for line in outside.log_lines:
		if "level change" in line:
			h.note("outside: " + line)

	checks = []
	problems = ["%s: %s" % (n, p) for n, p in (("editor", h.run_problem(editor)), ("outside", h.run_problem(outside))) if p]
	checks.append((not problems, "levelchange_no runs complete" + (": " + "; ".join(problems) if problems else "")))

	log = editor.log_lines
	opened = lc.between(log, "[tas_test] lcn opened", "[tas_test] lcn opened end")
	verified = lc.between(log, "[tas_test] lcn verified", "[tas_test] lcn verified end")
	marks = lc.matches(lc.NOTICE_LINE, opened)
	verdicts = lc.matches(lc.VERDICT_LINE, opened)
	rejected = [m for m in marks if int(m.group(2), 16) & lc.BIT_REJECTED]
	paths = lc.matches(lc.PATH_LINE, opened)
	bad = [m.group(0) for m in rejected if m.group(3) != "0"]
	changer_bit = [m.group(0) for m in marks if int(m.group(2), 16) & lc.BIT_CHANGER]
	ticks = [int(m.group(1)) for m in rejected]
	ok = len(rejected) == 2 and not bad and not changer_bit and bool(paths) and int(paths[0].group(1)) > ticks[-1]
	checks.append((ok, "levelchange_no prediction: %d rejected marks at path ticks %s, unvouching rejected marks %s, marks with the changer bit %s, path %s ticks; verdicts %s" % (
		len(rejected), ticks, bad, changer_bit, paths[0].group(1) if paths else "-", "; ".join(m.group(2) for m in verdicts))))

	verdict = lc.matches(lc.VERIFY_LINE, verified)
	live_rejects = [(m.group(1), int(m.group(2))) for m in lc.matches(lc.LIVE_REJECT_LINE, lc.between(log, "[tas_test] lcn verify", "[tas_test] lcn verified"))]
	ok = bool(verdict) and verdict[0].group(1) == "VERIFIED" and [t + 1 for _, t in live_rejects] == ticks
	checks.append((ok, "levelchange_no verify: %s; live touch ticks L %s, marks M %s (M = L + 1)" % (
		verdict[0].group(0) if verdict else "no verdict", [t for _, t in live_rejects], ticks)))

	sets, warps, positions = {}, {}, {}
	for run_name, trace in (("full", full), ("reload", reload_trace)):
		lines = lc.between(outside.log_lines, "[tas_test] lcn run %s" % run_name, "[tas_test] lcn run %s end" % run_name)
		start = lc.start_tick(common, trace) or 0
		sets[run_name] = [(c, a, w, t - start) for c, a, w, t in lc.answers(lines)]
		warps[run_name] = len(lc.matches_search(lc.REJECT_WARP_LINE, lines))
		positions[run_name] = [trace_position(common, trace, m) for m in ticks]
	ok = all(len(sets[r]) == 2 and warps[r] == 2 and all(a == 0 and w == "gate" for _, a, w, _ in sets[r])
		and [t + 1 for *_, t in sets[r]] == ticks for r in sets)
	near = all(p is not None and math.dist(p, WARP) <= WARP_TOLERANCE for r in positions for p in positions[r])
	checks.append((ok and near, "levelchange_no true runs: answers (changer, answer, why, L from the trace's start) full %s, reload %s; warp lines %s; "
		"trace position at the marks %s (reject point %s)" % (sets["full"], sets["reload"], warps, positions, WARP)))

	traces = (("predicted", predicted), ("live", live), ("full", full), ("reload", reload_trace))
	last = min(lc.last_trace_tick(common, t) for _, t in traces)
	start = lc.start_tick(common, predicted) or 0
	needed = (ticks[-1] + start + 45) if ticks else 1 << 30
	differ = {n: common.first_difference_through(predicted, t, last) for n, t in traces[1:]}
	checks.append((last >= needed and not any(differ.values()), "levelchange_no traces equal through trace tick %d (at least %d: the second mark plus its waitPH(50)): %s" % (
		last, needed, differ)))

	levels = set(lc.levels_loaded(outside.log_lines)) | set(lc.levels_loaded(editor.log_lines))
	changes = lc.difference(private, lc.snapshot(h.saves_dir())) or lc.difference(real, lc.snapshot(lc.user_saves_dir(h)))
	checks.append((levels == {"l05_bar"} and not changes, "levelchange_no stays on l05_bar (geometry %s), nothing written%s" % (
		sorted(levels), ": " + changes if changes else "")))
	return checks
