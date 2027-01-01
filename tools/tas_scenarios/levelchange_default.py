"""A script without the levelchange token walks into the changer (Task 10, step 4; spec 6): "approved (default)".

Three synthetic scripts (levelchange_common), each installed ALONE (the one before is removed first, and the
outside run must show exactly one "matched level script" line naming the variant's key):
- "jumps": walks backwards with twelve jumps after a waitPH(30) (the touch comes while the script waits at
  airborne()/ground()); the outside trace must show at least three take-offs (airborne field 0 -> 1) before the touch.
- "wait": walks backwards at waitPH(2000).
- "coast": walks backwards, jumps at tick COAST_K and ends at once, at the take-off (the last cell is airborne());
  the actor flies on with its momentum into the changer AFTER the script's last line, so the replayer owns the
  level without a script (spec 5.6): "script finished" must come BEFORE the answer line.
Editor ("jumps", "wait"): the prediction marks "level change approved" (bit 0x1000). Outside (all three): the
replayer answers 1 (default) once and l02_garbage loads; the autosave can only land in the private folder
(snapshots, as levelchange_yes).
"""
import re

NAME = "levelchange_default"
ORDER = 310
COAST_K = 680		# the plain walk touches at about tick 708 (levelchange_yes): take off about 0.9 m before it
SCRIPTS = (
	("jumps", "tas_test_lcd_jumps", "yaw(-90);pitch(0);+back;\nwaitPH(30);\n" + "+jump;\nairborne();\n-jump;\nground();\n" * 12 + "-back\nwaitPH(10)\n", True),
	("wait", "tas_test_lcd_wait", "yaw(-90);pitch(0);+back;\nwaitPH(2000);\n-back;\nwaitPH(10)\n", True),
	("coast", "tas_test_lcd_coast", "yaw(-90);pitch(0);+back;\nwaitPH(%d);\n+jump;\nairborne();\n" % COAST_K, False),
)
MATCHED = re.compile(r"\[tas_replayer\] matched level script '([^']+)'")


def run(h, options):
	import os
	lc = h.scenario_helper("levelchange_common")
	common = h.scenario_helper("barstrafed_common")
	job = h.scenario_helper("job_common")
	values = lc.prepare(h)
	job.ensure_user_save(h, job.autosave_name())
	real = lc.snapshot(lc.user_saves_dir(h))
	checks = []
	for label, key, events, with_editor in SCRIPTS:
		target = lc.install_project(h, key, lc.script_text("levelchange_default %s" % label, events))
		name = "lcd" + label[0]
		private = job.user_files(h)
		problems = []
		marks = []
		if with_editor:
			h.install_test(name + "_editor", lc.editor_test(key, name, False))
			h.write_config(values, name + "_editor")
			editor = h.run_game(lc.GAME_TIMEOUT_S)
			h.keep_trace(name + "_editor", "levelchange_default")
			problems += [p for p in (h.run_problem(editor),) if p]
			for line in editor.lines("[tas_editor]"):
				if line.startswith(("[tas_editor] notice", "[tas_editor] path")):
					h.note("%s editor: %s" % (label, line))
			opened = lc.between(editor.log_lines, "[tas_test] %s opened" % name, "[tas_test] %s opened end" % name)
			marks = [m for m in lc.matches(lc.NOTICE_LINE, opened) if int(m.group(2), 16) & lc.BIT_APPROVED]
		tail = ["@wait_frames 200", "@wait_level", "@wait_frames 300"] if label == "coast" else ["@wait_frames 30", "@wait_level", "@wait_frames 200"]
		h.install_test(name + "_outside", lc.outside_test(name, ("full",), wait_after=("@wait_script_start", "@wait_script"), tail=tail))
		h.write_config(values, name + "_outside")
		h.keep_trace(name + "_full", "stale")
		outside = h.run_game(lc.GAME_TIMEOUT_S)
		trace = h.keep_trace(name + "_full", "levelchange_default")
		problems += [p for p in (h.run_problem(outside),) if p]
		lines = outside.log_lines
		for line in lines:
			if "level change" in line or "matched level script" in line or "script finished" in line:
				h.note("%s outside: %s" % (label, line))
		found = lc.answers(lines)
		levels = lc.levels_loaded(lines)
		matched = [m.group(1) for m in map(MATCHED.search, lines) if m]
		at = next((i for i, l in enumerate(lines) if lc.ANSWER_LINE.search(l)), len(lines))
		finished = [i for i, l in enumerate(lines) if "[tas_replayer] script finished" in l]
		start, rows = common.read_trace_rows(trace)
		touch = (found[0][3] - (start or 0)) if found else 0
		takeoffs = sum(1 for t in range(1, touch) if rows.get(t + (start or 0)) and rows.get(t + (start or 0) - 1)
			and rows[t + start][13] == "1" and rows[t + start - 1][13] == "0") if found else 0
		ok = not problems and found[:1] and len(found) == 1 and found[0][1:3] == (1, "default") and "l02_garbage" in levels
		ok = bool(ok) and matched == [key + ".ltx"]
		extra = ""
		if with_editor:
			ok = ok and bool(marks)
			extra = "; approved marks %s" % [(m.group(1), m.group(2)) for m in marks]
		if label == "jumps":
			ok = ok and takeoffs >= 3
			extra += "; %d take-offs in the trace before the touch" % takeoffs
		if label == "coast":
			ok = ok and bool(finished) and finished[0] < at
			extra += "; script finished at log line %s, answer at %s" % (finished[0] if finished else None, at)
		checks.append((ok, "levelchange_default %s: matched level scripts %s; answers %s; geometry %s%s%s" % (
			label, matched, found, levels, extra, "; " + "; ".join(problems) if problems else "")))
		changes = job.untouched(private, job.user_files(h))
		checks.append((bool(changes), "levelchange_default %s: the autosave landed in the private folder (%s)" % (label, changes or "no change")))
		os.remove(target)		# the next variant runs alone
	changes_real = lc.difference(real, lc.snapshot(lc.user_saves_dir(h)))
	checks.append((not changes_real, "levelchange_default the user's saved games folder is untouched" + (": " + changes_real if changes_real else "")))
	return checks
