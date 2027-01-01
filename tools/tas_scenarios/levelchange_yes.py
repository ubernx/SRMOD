"""levelchange(1) in game (Task 10 of the levelchange gate plan, step 2; spec section 6).

Game 1, the editor: the prediction marks "level change approved" (bit 0x1000, approximate: no exact bit) and
runs on untrusted; Verify ends at the true touch ("live ended: level changer", "level change approved at tick
N") and is VERIFIED (Ruling T: the frozen gate stays waiting at the geometric contact, so the path up to the true touch is the live one; verify_tick is not pinned). Game 2, outside: a menu load; the replayer answers 1 (gate), l02_garbage loads, the script stops (no
replayer cell line after the answer). Only the harness's private saved games folder can receive the autosave
(the user's own is snapshotted before and after, and a stand-in <user>_autosave in the private folder shows that
the autosave lands there).
"""
NAME = "levelchange_yes"
ORDER = 309


def run(h, options):
	lc = h.scenario_helper("levelchange_common")
	common = h.scenario_helper("barstrafed_common")
	job = h.scenario_helper("job_common")
	values = lc.prepare(h)
	key = "tas_test_lcy"
	lc.install_project(h, key, lc.script_text("levelchange_yes", lc.YES_EVENTS))
	job.ensure_user_save(h, job.autosave_name())
	for name in ("lcy_editor", "lcy_live", "lcy_full"):
		h.keep_trace(name, "stale")
	private, real = job.user_files(h), lc.snapshot(lc.user_saves_dir(h))

	h.install_test("levelchange_yes_editor", lc.editor_test(key, "lcy", True))
	h.write_config(values, "levelchange_yes_editor")
	editor = h.run_game(lc.GAME_TIMEOUT_S)
	h.keep_trace("lcy_editor", "levelchange_yes")
	h.keep_trace("lcy_live", "levelchange_yes")
	for line in editor.lines("[tas_editor]"):
		if line.startswith(("[tas_editor] notice", "[tas_editor] level change", "[tas_editor] live", "[tas_editor] verify", "[tas_editor] path")):
			h.note("editor: " + line)
	tail = ["@wait_frames 30", "@wait_level", "@wait_frames 200"]
	h.install_test("levelchange_yes_outside", lc.outside_test("lcy", ("full",), wait_after=("@wait_script_start", "@wait_script"), tail=tail))
	h.write_config(values, "levelchange_yes_outside")
	outside = h.run_game(lc.GAME_TIMEOUT_S)
	full = h.keep_trace("lcy_full", "levelchange_yes")
	for line in outside.log_lines:
		if "level change" in line or "[tas_replayer]" in line:
			h.note("outside: " + line)

	checks = []
	problems = ["%s: %s" % (n, p) for n, p in (("editor", h.run_problem(editor)), ("outside", h.run_problem(outside))) if p]
	checks.append((not problems, "levelchange_yes runs complete" + (": " + "; ".join(problems) if problems else "")))
	log = editor.log_lines
	opened = lc.between(log, "[tas_test] lcy opened", "[tas_test] lcy opened end")
	verified = lc.between(log, "[tas_test] lcy verified", "[tas_test] lcy verified end")
	marks = [m for m in lc.matches(lc.NOTICE_LINE, opened) if int(m.group(2), 16) & lc.BIT_APPROVED]
	verdicts = [m.group(2) for m in lc.matches(lc.VERDICT_LINE, opened)]
	paths = lc.matches(lc.PATH_LINE, opened)
	ok = len(marks) >= 1 and not int(marks[0].group(2), 16) & lc.BIT_EXACT and any("approved" in v and "approximate" in v for v in verdicts) 		and marks[0].group(3) == "1" and bool(paths) and int(paths[0].group(1)) > int(marks[0].group(1))
	checks.append((ok, "levelchange_yes prediction: approximate approved mark %s (unvouching 1 wanted), path %s ticks (past the mark); verdicts %s" % (
		[(m.group(1), m.group(2), m.group(3)) for m in marks], paths[0].group(1) if paths else "-", verdicts)))
	ended = lc.matches(lc.LIVE_ENDED_LINE, log)
	approved = lc.matches(lc.LIVE_APPROVED_LINE, log)
	verdict = lc.matches(lc.VERIFY_LINE, verified)
	ok = len(ended) == 1 and len(approved) == 1 and ended[0].group(2) == approved[0].group(1) and bool(verdict) and verdict[0].group(1) == "VERIFIED"
	checks.append((ok, "levelchange_yes live run ends at the true touch: %s; %s; verdict %s" % (
		ended[0].group(0) if ended else "no 'live ended'", approved[0].group(0) if approved else "no 'approved at tick'",
		verdict[0].group(0) if verdict else "-")))

	lines = outside.log_lines
	found = lc.answers(lines)
	at = next((i for i, l in enumerate(lines) if lc.ANSWER_LINE.search(l)), -1)
	later = [l for l in lines[at + 1:] if l.startswith("[tas_replayer]") and any(w in l for w in ("matched level script", "running '", "autostart", "script finished"))] if at >= 0 else ["no answer line"]
	levels = lc.levels_loaded(lines)
	start = lc.start_tick(common, full) or 0
	same = bool(found) and bool(ended) and found[0][3] - start == int(ended[0].group(2))
	ok = len(found) == 1 and found[0][1:3] == (1, "gate") and "l02_garbage" in levels and not later
	checks.append((ok, "levelchange_yes true run (NOTE: the live run's touch tick was %s; the Yes tick of the game's own body sphere is not pinned, it moved 708..713 between runs): answers %s, geometry %s, replayer lines after the answer %s" % (ended[0].group(2) if ended else "-", found, levels, later[:3])))
	changes_real = lc.difference(real, lc.snapshot(lc.user_saves_dir(h)))
	changes_private = job.untouched(private, job.user_files(h))
	checks.append((not changes_real and bool(changes_private), "levelchange_yes autosave only in the private folder (private: %s; user's folder changes: %s)" % (
		changes_private or "no change", changes_real or "none")))
	return checks
