"""A prediction resumed from a checkpoint equals the full prediction (Task 10, step 3; spec 5.5, section 6).

Game 1 (editor): the plain No script A (levelchange_common.script_text) gives the first touch's mark tick T.
Game 2 (script A is removed first): script B is A's first approach with "waitPH(K);yaw(-90);" before the gate,
K = T - 46, then "-back;waitPH(15);yaw(-90);waitPH(35);" after the warp, the walk, and the SECOND approach
(a second levelchange(0)) as in the No script. T is exact: script B's first rejected mark must equal game 1's.
With tas_editor_checkpoint_ticks 5 checkpoints are stored (a warm-up edit and its undo come first: the first
edit after a reset is served by a reload). Edit 1 (node 1, item 0: yaw(-90) -> yaw(-89.9), 46 ticks before T)
re-simulates by checkpoint from before T; edit 2 (node 3, item 0, the yaw after the warp at about T+16:
yaw(-90) -> yaw(-89.9)) from a checkpoint within T+1..T+10, so the first warp, its restored latch/sticky state
and the whole second approach come after the restore. After each, the hash and the notices of the resumed path
are taken, then "tas_editor_reset" (a full re-run of the same text) and the same again; the text is put back.
How the resumption was done is the "checkpoint restored ... for text" line; a "Loading saved game" line after it in
the resumed block means a reload happened too and fails the check.

The "before" window is 5..60 ticks before T and not 5..50: the geometric 1.5 m contact lies about 45 ticks before
the exact touch, so a plain wait would be answered Yes in the prediction and the gate must wait from before that;
an edit at K = T - 46 restores 8..9 ticks before K (about 54 before T).

Checks: "T" exact; "resume before T" and "resume after T": a restore line exists, its checkpoint tick lies in the
window, no reload line follows, and the resumed path's hash and verdict lines (BOTH rejected marks) equal the full
run's, with two rejected marks.
"""
import re

NAME = "levelchange_seek"
ORDER = 311
EVENTS_A = "yaw(-90);pitch(0);+back;levelchange(0);-back;waitPH(50);yaw(90);+forward;waitPH(100);-forward;waitPH(20);\n"
EVENTS_B = ("yaw(-90);pitch(0);+back;waitPH(%d);yaw(-90);levelchange(0);-back;waitPH(15);yaw(-90);waitPH(35);yaw(90);+forward;waitPH(100);-forward;waitPH(20);\n"
	"yaw(-90);+back;levelchange(0);-back;waitPH(50);\n")
# The geometric 1.5 m contact lies about 45 ticks before the exact touch on this approach (a plain wait would be
# answered Yes there, in the prediction), so the gate must wait from before that: K = T - 46. The checkpoint
# resumed for an edit at K lies 1..9 ticks before K, i.e. 47..55 ticks before T: the window of the check is 5..60.
GATE_BEFORE = 46
WINDOW_BEFORE = (5, 60)
WINDOW_AFTER = (1, 10)
RESTORED = re.compile(r"^\[tas_editor\] checkpoint restored tick=(\d+) for text changed_tick=(\d+)")
HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=([0-9A-F]{8})$")


def block(label, lines):
	return ["@log lcs %s" % label] + lines + ["@log lcs %s end" % label]


def run(h, options):
	lc = h.scenario_helper("levelchange_common")
	values = lc.prepare(h)
	target_a = lc.install_project(h, "tas_test_lcs_a", lc.script_text("levelchange_seek A", EVENTS_A))
	h.install_test("levelchange_seek_a", lc.editor_test("tas_test_lcs_a", "lcsa", False))
	h.write_config(values, "levelchange_seek_a")
	h.keep_trace("lcsa_editor", "stale")
	first = h.run_game(lc.GAME_TIMEOUT_S)
	h.keep_trace("lcsa_editor", "levelchange_seek")
	h.remove_file(target_a)
	opened = lc.between(first.log_lines, "[tas_test] lcsa opened", "[tas_test] lcsa opened end")
	rejected = [int(m.group(1)) for m in lc.matches(lc.NOTICE_LINE, opened) if int(m.group(2), 16) & lc.BIT_REJECTED]
	if not rejected or h.run_problem(first):
		return [(False, "levelchange_seek: game 1 gave no rejected mark: %s" % (h.run_problem(first) or "none"))]
	t0 = rejected[0]
	lc.install_project(h, "tas_test_lcs_b", lc.script_text("levelchange_seek B", EVENTS_B % (t0 - GATE_BEFORE)))
	steps = [("before", 1, "yaw(-89.9)", "yaw(-90)"), ("after", 3, "yaw(-89.9)", "yaw(-90)")]
	lines = ["@log lcs begin", "@timeout %d" % (lc.GAME_TIMEOUT_S - 30), "@wait_menu", "tas_editor_open tas_test_lcs_b", "@wait editor edit",
		"tas_editor_checkpoint_ticks 5", "tas_editor_reset", "@wait_frames 3", "@wait editor edit"]
	# The first edit after a reset is served by a reload (checkpoint 0 is the only one, and a restore wants a stored state
	# between it and the changed tick); a warm-up edit and its undo come first, so that the measured edits find them.
	lines += ["tas_editor_item_set 3 0 yaw(-89.95)", "@wait_frames 3", "@wait editor edit", "tas_editor_item_set 3 0 yaw(-90)", "@wait_frames 3", "@wait editor edit"]
	lines += block("base", ["tas_editor_hash", "tas_editor_notices", "tas_editor_dump"])
	for label, node, new, old in steps:
		lines += block(label + "_resumed", ["tas_editor_item_set %d 0 %s" % (node, new), "@wait_frames 3", "@wait editor edit",
			"tas_editor_hash", "tas_editor_notices"])
		lines += block(label + "_full", ["tas_editor_reset", "@wait_frames 3", "@wait editor edit", "tas_editor_hash", "tas_editor_notices"])
		lines += ["tas_editor_item_set %d 0 %s" % (node, old), "@wait_frames 3", "@wait editor edit"]
	lines += ["tas_editor_close discard", "@wait_menu", "@log lcs end", "@flush", "quit", ""]
	h.install_test("levelchange_seek_b", "\n".join(lines))
	h.write_config(values, "levelchange_seek_b")
	second = h.run_game(lc.GAME_TIMEOUT_S)
	problem = h.run_problem(second)
	log = second.log_lines
	for line in log:
		if line.startswith(("[tas_editor] checkpoint", "[tas_editor] notice verdict", "[tas_editor] hash")):
			h.note(line)
	base = lc.between(log, "[tas_test] lcs base", "[tas_test] lcs base end")
	base_rej = [int(m.group(1)) for m in lc.matches(lc.NOTICE_LINE, base) if int(m.group(2), 16) & lc.BIT_REJECTED]
	checks = [(not problem and len(base_rej) == 2 and base_rej[0] == t0, "levelchange_seek T: game 1 %s, script B %s%s" % (
		t0, base_rej, "; " + problem if problem else ""))]
	for label, node, new, old in steps:
		res = lc.between(log, "[tas_test] lcs %s_resumed" % label, "[tas_test] lcs %s_resumed end" % label)
		full = lc.between(log, "[tas_test] lcs %s_full" % label, "[tas_test] lcs %s_full end" % label)
		restored = [m for m in map(RESTORED.match, res) if m]
		hashes = [[m.group(2) for m in lc.matches(HASH_LINE, part)] for part in (res, full)]
		verdicts = [[m.group(2) for m in lc.matches(lc.VERDICT_LINE, part)] for part in (res, full)]
		tick = int(restored[0].group(1)) if restored else -1
		T = base_rej[0] if base_rej else -1
		window = (T - WINDOW_BEFORE[1] <= tick <= T - WINDOW_BEFORE[0]) if label == "before" else (T + WINDOW_AFTER[0] <= tick <= T + WINDOW_AFTER[1])
		reloaded = [l for l in res[res.index(restored[0].string) + 1:] if l.startswith("Loading saved game")] if restored and restored[0].string in res else []
		both = all(len([v for v in vs if "rejected" in v]) == 2 for vs in verdicts)
		ok = not problem and bool(restored) and window and bool(hashes[0]) and hashes[0] == hashes[1] and bool(verdicts[0]) and verdicts[0] == verdicts[1] and not reloaded and both
		checks.append((ok, "levelchange_seek resume %s T: %s (T %s), hash resumed %s full %s, verdicts equal %s (%s)" % (
			label, restored[0].group(0) if restored else "no checkpoint line", T, hashes[0], hashes[1], verdicts[0] == verdicts[1], verdicts[0][:2])))
	return checks
