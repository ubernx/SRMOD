"""The editor start-state jobs of the level_hardreload and level_reload types, and their agreement with the replayer
(plan 2026-11-27-tas-level-reload-types, T8b, ruling L8 item 3).

The private <user>_quicksave, <user>_autosave and all saves (and their pictures) are moved away for the scenario and put
back; stand-ins are written before each job run. The level scripts of l05_bar, l02_garbage and l01_escape are hidden.

Runs:
	E0  discovery: the arrival of the Bar's changer in l02_garbage (G, IDX)
	E1r hard replay: a level_hardreload script from G, Bar -> Garbage by the changer; the quicksave's dead signature and position
	E1  hard job: refused from an arrival point, "current" job: at the arrival's autostart point (the replay's tick-2 decision)
	    the job writes the dead quicksave itself (as the replay, plan 2026-11-30-level-reload-timing R3) and takes it as the
	    project save; no quickhardload. The project save equals E1r and carries the map-switch stamina credit
	    (tas_stamina_mapswitch) of the arrival load, like E1r's: a map-switch line from <user>_autosave after its load, with
	    E1r's level key and load time. The amounts are not compared: the actor arrives at full power in both, so both lines
	    read 1.000000 -> 1.000000.
	E2  soft new-game job: refused from a new game, then the job through a quicksave right after the first live scheduler
	    pass (the replay's soft point, tick 2); live project save (p2)
	E3  soft new-game replay of a script at p2 (the project script of E2 is switched off for it), quicksave position p3
	E4  editor agreement: the project of E2 with E3's cells predicts E3's trace
	E5  a hard job that fails at its dead quicksave's copy aside, before any project save is written (an earlier copy of
	    the quicksave lies aside: the copy aside is never overwritten), leaves no project save and no script; the copy
	    aside stays as it was. Since plan 2026-11-30-level-reload-timing no hard job writes its project save before that
	    copy aside, so End's deletion of an early project save is not reached here

Keeper lines (plan 2026-12-05 level_hardreload entry poses, 3.2 and 5.3; tools/tas_keeper_lines.py): the E1r hard replay
game and the E1 hard job game each hold exactly one "[tas] level_hardreload save: entry poses kept" line (keeper lines ==
in-place reloads + hard job saves); the soft games E2, E3 and E4 hold none; no game (E0..E5) prints "! [tas]
level_hardreload save: no entry snapshot".
"""
import hashlib
import os
import re
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import sav_probe  # noqa: E402
import tas_keeper_lines  # noqa: E402

NAME = "level_reload_jobs"
ORDER = 216

USER = os.environ.get("USERNAME", "").lower()
QUICK = USER + "_quicksave"
AUTO = USER + "_autosave"
P = "[tas_replayer]"
CHANGER = "exit_to_garbage_01"
CHANGER_POINT = "349.80 7.00 -161.45"
LEFTOVERS = ("tas_test_escape.ltx", "tas_test_fpause.ltx", "tas_test_pulses.ltx", "pt_decimals.ltx")

BAR = ["@timeout 540", "@wait_menu", "start server(tas_test_lcbar/single/alife/load) client(localhost)", "@wait_level",
	"@wait_ms 2000", 'tas_replayer_exec "waitPH(30000);"', "@move_to " + CHANGER_POINT, "@wait_script"]
CELLS_HARD = "srm_timer_dump lr_first;+forward;waitPH(50);-forward;waitPH(50);srm_timer_dump lr_end;"
CELLS_SOFT = "srm_timer_dump lr_first;waitPH(100);srm_timer_dump lr_end;"
BASE = {"tas_replayer": "1", "tas_replayer_level_scripts": "1", "tas_replayer_saveloaded_default": "0",
	"tas_replayer_level_scripts_early": "0", "tas_lockstep": "0", "tas_lockstep_auto": "1", "tas_strafebot": "0",
	"srm_timer_log": "1", "srm_speedometer_log": "0"}
EDITOR = {"tas_replayer": "1", "tas_replayer_level_scripts": "0", "tas_replayer_saveloaded_default": "0",
	"tas_replayer_level_scripts_early": "0", "tas_lockstep": "0", "tas_strafebot": "0", "tas_editor_verify_pace": "fast",
	"srm_timer_log": "1"}

REFUSE_HARD = "refused: a level_hardreload script starts from an arrival point"
CREDIT = re.compile(r"\[tas\] map switch: stamina ([-0-9.]+) -> ([-0-9.]+) \((\w+): (\d+) ms of load .*; save (\S+)\)")
REFUSE_SOFT = "refused: a level_reload script starts from an arrival point or a new game"


def script(key, kind, level, zone_text, cells, save=None, autostart="on"):
	lines = ["; %s: a SYNTHETIC script of tools/tas_scenarios/level_reload_jobs.py (plan 2026-11-27-tas-level-reload-types)." % key,
		"[script_stats]", "script_type = " + kind, "level_name = " + level, "start_zone = " + zone_text]
	if save:
		lines.append("save_name = " + save)
	lines += ["autostart = " + autostart, "", "[script_event]", cells, ""]
	return "\r\n".join(lines)


def zone(p):
	return "zone(%.3f, %.3f, %.3f | 2, 2, 2, 0, 0)" % tuple(p)


def md5(path):
	with open(path, "rb") as f:
		return hashlib.md5(f.read()).hexdigest()


def md5b(data):
	return hashlib.md5(data).hexdigest()


def at(lines, pred, start=0):
	for i in range(max(start, 0), len(lines)):
		if pred(lines[i]):
			return i
	return -1


def has(text):
	return lambda line: text in line


def probe_save(path):
	"""(empty ids, actor position) of a save, or (None, None)."""
	if not os.path.isfile(path):
		return None, None
	try:
		r = sav_probe.probe(path)
		pos = tuple(r["actor"]["pos"]) if r.get("actor") else None
		return sav_probe.empty_ids(r), pos
	except Exception as error:
		print("NOTE cannot probe %s: %s" % (path, error), flush=True)
		return None, None


def hard_credit(lines):
	"""(old power, new power, level key, load ms, save) of the first map-switch line after the first load of <user>_autosave
	(the arrival; the hard reload no longer loads the autosave again), or None."""
	i = at(lines, lambda l: l.strip().lower().startswith("* game %s is successfully loaded from file" % AUTO))
	if i < 0:
		return None
	for line in lines[i:]:
		m = CREDIT.search(line)
		if m:
			return m.group(1), m.group(2), m.group(3), int(m.group(4)), m.group(5)
	return None


def dedupe(items):
	return [s for i, s in enumerate(items) if i == 0 or items[i - 1] != s]


def run(h, options):
	checks = []
	saves = h.saves_dir()
	os.makedirs(saves, exist_ok=True)
	aside = tempfile.mkdtemp(prefix="tas_lrj_aside_")
	moved = []
	names = (QUICK, AUTO, "all")
	scripts_dir = os.path.join(h.APPDATA, "tas_scripts")
	h.make_dirs(scripts_dir)
	for name in names:
		for ext in (".sav", ".dds"):
			path = os.path.join(saves, name + ext)
			if os.path.isfile(path):
				target = os.path.join(aside, name + ext)
				shutil.move(path, target)
				moved.append((target, path))
	main_path = os.path.join(scripts_dir, "main.ltx")
	main_moved = None
	if os.path.isfile(main_path):
		main_moved = os.path.join(aside, "main.ltx")
		shutil.move(main_path, main_moved)
	left = []
	for name in LEFTOVERS:
		path = os.path.join(scripts_dir, name)
		if os.path.isfile(path):
			target = os.path.join(aside, name)
			left.append((target, path, md5(path)))
			shutil.move(path, target)
	own = []
	blockers = []

	def install(key, text):
		h.install_appdata_script(key + ".ltx", text)
		own.append(os.path.join(scripts_dir, key + ".ltx"))

	def go(name, text, config, timeout):
		h.install_test(name, "\n".join(text))
		h.write_config(config, name)
		r = h.run_game(timeout_s=timeout)
		for line in r.log_lines:
			if P in line or "quickhardload" in line or "hand_reload" in line or line.startswith("[tas_editor] job"):
				h.note(line)
		return r

	def finished(r):
		return not h.run_problem(r)

	def keeper_check(label, r, want):
		"""want keeper lines in the game log, the tas_keeper_lines rule, and no no-snapshot line (want None: only that)."""
		c = tas_keeper_lines.counts(r.log_lines)
		ok, text = tas_keeper_lines.judge(r.log_lines)
		if want is None:
			checks.append((c["nosnap"] == 0, "%s no no-snapshot line (%s)" % (label, text)))
		else:
			checks.append((ok and c["keeper"] == want, "%s keeper lines: %s; expected %d" % (label, text, want)))

	def remove_private(*keys):
		for key in keys:
			for ext in (".sav", ".dds"):
				p = os.path.join(saves, key + ext)
				if os.path.exists(p):
					os.remove(p)

	def drop_own(key):
		p = os.path.join(scripts_dir, key + ".ltx")
		if os.path.exists(p):
			os.remove(p)
		if p in own:
			own.remove(p)

	try:
		job_common = h.scenario_helper("job_common")
		JOB = dict(job_common.OVERRIDES)
		JOB["tas_replayer_level_scripts"] = "1"
		JOB["tas_replayer_saveloaded_default"] = "1"

		def stand_ins():
			remove_private(QUICK, AUTO, "all")
			job_common.ensure_user_save(h, AUTO)
			job_common.ensure_user_save(h, "all")
			job_common.ensure_user_save(h, QUICK)
			pic = os.path.join(saves, QUICK + ".dds")
			with open(pic, "wb") as f:
				f.write(b"tas stand-in picture")
			os.utime(pic, (job_common.OLD_TIME, job_common.OLD_TIME))
			if pic not in h._added_files:
				h._added_files.append(pic)

		def check(ok, text, why=""):
			checks.append((ok, text if ok or not why else "%s: %s" % (text, why)))

		h.install_saves({"tas_test_lcbar": "tasdev_bar_south"})
		for level in ("l05_bar", "l02_garbage", "l01_escape"):
			h.hide_level_scripts(level)

		# E0 discovery
		r0 = go("level_reload_jobs_0", ["@timeout 120", "@wait_menu", "tas_editor_arrivals l02_garbage", "@flush", "quit", ""],
			{"tas_replayer": "0"}, 200)
		arrivals = [m for m in (job_common.ARRIVAL_LINE.match(l) for l in r0.log_lines) if m and m.group(1) == "l02_garbage"]
		for m in arrivals:
			h.note("arrival " + m.group(0))
		pick = [m for m in arrivals if m.group(2) == "l05_bar" and m.group(3) == CHANGER]
		if len(pick) > 1:
			h.note("E0 several arrivals match, the first is used: %d" % len(pick))
		G = tuple(float(pick[0].group(i)) for i in (4, 5, 6)) if pick else None
		IDX = int(pick[0].group(7)) if pick else None
		check(finished(r0) and G is not None, "E0 discovery: G=%s IDX=%s" % (G, IDX),
			"arrivals %s; problem %s" % ([m.group(0) for m in arrivals], h.run_problem(r0)))
		keeper_check("E0-k", r0, None)
		if G is None:
			return checks
		h.note("G=%s IDX=%s" % (G, IDX))

		# E1r hard replay
		install("tas_test_lrj_garbage", script("tas_test_lrj_garbage", "level_hardreload", "l02_garbage", zone(G), CELLS_HARD))
		r1r = go("level_reload_jobs_1r", BAR + ["tas_trace lrj_e1r", "@wait_script_start", "@wait_script", "@wait_frames 30",
			"@flush", "quit", ""], BASE, 600)
		r_empty, r_pos = probe_save(os.path.join(saves, QUICK + ".sav"))
		L = r1r.log_lines
		h.note("E1r quicksave: empty %s, pos %s" % (None if r_empty is None else len(r_empty), r_pos))
		l1 = [l for l in L if l.startswith(P + " level_hardreload: dead quicksave and quickload before ")]
		i_l1 = at(L, has(P + " level_hardreload: dead quicksave and quickload before "))
		i_done = at(L, lambda l: l.strip().lower().startswith("* game %s is successfully loaded from file" % QUICK), i_l1) if i_l1 >= 0 else -1
		i_l3 = at(L, has(P + " level_hardreload: reloaded, the cells start"), i_done)
		qh = [l for l in L if "* quickhardload" in l]
		check(finished(r1r) and len(l1) == 1 and i_done >= 0 and i_l3 > i_done and not qh and bool(r_empty),
			"E1r hard replay (L1i %d, quicksave loaded %d, L3 %d, quickhardload lines %d, r_empty %s)" % (
				len(l1), i_done, i_l3, len(qh), None if r_empty is None else len(r_empty)),
			h.run_problem(r1r) or "see counts")
		keeper_check("E1r-k", r1r, 1)
		r_credit = hard_credit(L)
		h.note("E1r hard reload credit: %s" % (r_credit,))
		remove_private(QUICK)

		# E1 hard job
		stand_ins()
		job_common.project_files(h, "lr_job_hard")
		job_common.project_files(h, "lr_job_hard_x")
		lines = ["@log lrj hard begin", "@timeout 540", "@wait_menu",
			"tas_editor_new lr_job_hard_x level_hardreload l02_garbage current",
			"tas_editor_new lr_job_hard level_hardreload l02_garbage arrival %d tas_test_lcbar" % IDX,
			"@wait editor job_done", "tas_editor_job"] + job_common.open_lines("lr_job_hard") + ["@log lrj hard end", "@flush", "quit", ""]
		before = job_common.user_files(h)
		r1 = go("level_reload_jobs_1", lines, JOB, 600)
		after = job_common.user_files(h)
		L = r1.log_lines
		sts = job_common.statuses(r1)
		check(bool(sts) and sts[0] == REFUSE_HARD, "E1-a the first status is the refusal", " -> ".join(sts))
		job_common.common_checks(h, r1, "lr_job_hard", "E1-b", before, after, check)
		steps = dedupe([s for s in sts if not s.startswith("refused: ")])
		want = ["loading base game", "changing level", "saving", "done"]
		check([s.split(":")[0] for s in steps[:4]] == want, "E1-c job statuses after the refusal", " -> ".join(sts))
		# E1-d: the arrival load of the autosave, then the job's dead quicksave at the autostart point, saved once; no
		# quickhardload line at all.
		hre = re.compile(r"^\[tas_editor\] job: level_hardreload dead quicksave at the autostart point, precache (\d+)")
		hj = [i for i, l in enumerate(L) if hre.match(l)]
		i_auto = at(L, lambda l: l.strip().lower().startswith("* game %s is successfully loaded from file" % AUTO))
		i_hj = hj[0] if hj else -1
		i_sv = at(L, lambda l: l.strip().lower().startswith("* game %s" % QUICK) and "is successfully saved to file" in l, i_hj) if i_hj >= 0 else -1
		bad = [l for l in L if "* quickhardload" in l or "! quickhardload" in l]
		ok = (len(hj) == 1 and int(hre.match(L[i_hj]).group(1)) > 0 and 0 <= i_auto < i_hj < i_sv)
		check(ok and not bad, "E1-d job lines in order (autosave loaded %d, job line %d (count %d), quicksave saved %d; quickhardload lines %s)" % (
			i_auto, i_hj, len(hj), i_sv, bad[:3]), "see indexes")
		script_path = os.path.join(scripts_dir, "lr_job_hard.ltx")
		text = open(script_path, "rb").read().decode("latin-1") if os.path.isfile(script_path) else ""
		check("script_type = level_hardreload" in text, "E1-e script file has script_type = level_hardreload", "file present %s" % bool(text))
		for l in L:
			if l.startswith("[tas_editor] created lr_job_hard "):
				h.note("E1 " + l)
		j_empty, j_pos = probe_save(os.path.join(saves, "tas_lr_job_hard.sav"))
		check(bool(j_empty), "E1-f dead project save (empty ids %s)" % (None if j_empty is None else len(j_empty)), "empty")
		dist = job_common.distance(j_pos, r_pos) if j_pos and r_pos else None
		h.note("E1-g project save empty=%s pos=%s; E1r empty=%s pos=%s; distance=%s" % (
			None if j_empty is None else len(j_empty), j_pos, None if r_empty is None else len(r_empty), r_pos, dist))
		check(j_empty is not None and j_empty == r_empty and dist is not None and dist <= 0.01,
			"E1-g project save equals the replay's quicksave (distance %s)" % dist, "differs")
		j_credit = hard_credit(L)
		# Both powers are 1.0 at the arrival, so the old and new power cannot tell a credit's amount; the check is that the
		# job's arrival is certified (a credit line from <user>_autosave after its load) like the replay's; the dead quicksave
		# written after it holds that credit.
		check(r_credit is not None and j_credit is not None and r_credit[4] == AUTO and j_credit[4] == AUTO
			and j_credit[2:4] == r_credit[2:4],
			"E1-i the job's arrival is certified and credits the map-switch stamina from %s, as the replay's "
			"(amounts not compared, full power in both; job %s, replay %s)" % (AUTO, j_credit, r_credit), "no credit line or differs")
		forbidden = ("[tas_replayer] matched level script", "[tas_replayer] autostart", "[tas_replayer] running 'autoload'",
			"level_hardreload:", "level_reload:", "level_hardreload '", "level_reload '")
		hit = [l for l in L if any(t in l for t in forbidden)]
		check(not hit, "E1-h the replayer stayed out of the job", "; ".join(hit[:4]))
		keeper_check("E1-k", r1, 1)
		drop_own("tas_test_lrj_garbage")

		# E5 a hard job that fails at the copy aside of its dead quicksave, before any project save is written
		stand_ins()
		job_common.project_files(h, "lr_job_hard_f")
		blocker = os.path.join(saves, QUICK + ".sav.tas_backup")
		blocker_data = b"tas stand-in: an earlier copy aside that was not put back"
		blocker_found = os.path.exists(blocker)
		if not blocker_found:
			blockers.append(blocker)

		def arm():
			if not os.path.exists(blocker):
				with open(blocker, "wb") as f:
					f.write(blocker_data)

		lines = ["@log lrj fail begin", "@timeout 540", "@wait_menu", "@log lrj fail arm",
			"tas_editor_new lr_job_hard_f level_hardreload l02_garbage arrival %d tas_test_lcbar" % IDX,
			"@wait editor job_done", "tas_editor_job", "@log lrj fail end", "@flush", "quit", ""]
		h.install_test("level_reload_jobs_5", "\n".join(lines))
		h.write_config(JOB, "level_reload_jobs_5")
		r5 = h.run_game(timeout_s=600, on_line={"[tas_test] lrj fail arm": arm})
		for line in r5.log_lines:
			if "quickhardload" in line or line.startswith("[tas_editor] job"):
				h.note(line)
		blocker_kept = os.path.isfile(blocker) and open(blocker, "rb").read() == blocker_data
		if not blocker_found and os.path.exists(blocker):
			os.remove(blocker)
		check(not blocker_found, "E5-0 no earlier copy aside of the quicksave before E5", "a real copy aside lies there: it is left alone")
		named = [l for l in r5.log_lines if l.startswith("[tas_editor] job lr_job_hard_f level_hardreload ") and l.rstrip().endswith(" save=tas_lr_job_hard_f")]
		check(len(named) == 1, "E5-0 the job's project save is tas_lr_job_hard_f (job lines %d)" % len(named), "another name")
		sts = job_common.statuses(r5)
		last = sts[-1] if sts else ""
		check(finished(r5) and last.startswith("failed: an earlier copy of '%s.sav' was not put back" % QUICK),
			"E5-a the job failed at the copy aside (last status %r)" % last, h.run_problem(r5) or " -> ".join(sts))
		steps = dedupe([s.split(":")[0] for s in sts])
		check("changing level" in steps, "E5-b the job reached the arrival before it failed", " -> ".join(sts))
		orphan = [n for n in ("tas_lr_job_hard_f.sav", "tas_lr_job_hard_f.dds") if os.path.exists(os.path.join(saves, n))]
		script_f = os.path.isfile(os.path.join(scripts_dir, "lr_job_hard_f.ltx"))
		check(not orphan and not script_f, "E5-c no project save and no script left (left %s, script %s)" % (orphan, script_f), "orphan")
		check(blocker_kept, "E5-d the copy aside was not overwritten", "changed or gone")
		keeper_check("E5-k", r5, None)

		# E2 soft new-game job
		stand_ins()
		job_common.project_files(h, "lr_job_soft")
		job_common.project_files(h, "lr_job_soft_x")
		lines = ["@log lrj soft begin", "@timeout 540", "@wait_menu",
			"tas_editor_new lr_job_soft_x level_reload l01_escape current",
			"tas_editor_new lr_job_soft level_reload l01_escape newgame",
			"@wait editor job_done", "tas_editor_job"] + job_common.open_lines("lr_job_soft") + ["@log lrj soft end", "@flush", "quit", ""]
		before = job_common.user_files(h)
		r2 = go("level_reload_jobs_2", lines, JOB, 600)
		after = job_common.user_files(h)
		L = r2.log_lines
		sts = job_common.statuses(r2)
		check(bool(sts) and sts[0] == REFUSE_SOFT, "E2-a the first status is the refusal", " -> ".join(sts))
		job_common.common_checks(h, r2, "lr_job_soft", "E2-b", before, after, check)
		steps = dedupe([s for s in sts if not s.startswith("refused: ")])
		check([s.split(":")[0] for s in steps[:3]] == ["loading base game", "saving", "done"], "E2-c job statuses after the refusal", " -> ".join(sts))
		qre = re.compile(r"^\[tas_editor\] job: level_reload quicksave at the autostart point, precache (\d+)")
		qs = [m for m in (qre.match(l) for l in L) if m]
		check(len(qs) == 1 and int(qs[0].group(1)) > 0, "E2-d one quicksave job line with precache > 0 (found %d)" % len(qs), "see count")
		for l in L:
			if "the picture of the quicksave did not come within 10 s" in l:
				h.note("E2 " + l)
		soft_path = os.path.join(scripts_dir, "lr_job_soft.ltx")
		text = open(soft_path, "rb").read().decode("latin-1") if os.path.isfile(soft_path) else ""
		check("script_type = level_reload" in text, "E2-e script file has script_type = level_reload", "file present %s" % bool(text))
		s_empty, p2 = probe_save(os.path.join(saves, "tas_lr_job_soft.sav"))
		check(s_empty is not None and len(s_empty) == 0, "E2-f live project save (empty ids %s)" % (None if s_empty is None else len(s_empty)), "not live")
		h.note("E2 p2=%s" % (p2,))
		keeper_check("E2-k", r2, 0)

		# E3 soft new-game replay
		if p2 is None or not os.path.isfile(soft_path):
			check(False, "E3/E4 skipped: no p2 or no project script")
			return checks
		orig = open(soft_path, "rb").read()
		orig_md5 = md5b(orig)
		parts = orig.splitlines(keepends=True)
		auto_i = [i for i, l in enumerate(parts) if l.lower().startswith(b"autostart")]
		if auto_i:
			h.note("E3 the project script has an autostart line: %r" % parts[auto_i[0]])
			parts[auto_i[0]] = b"autostart = off\r\n"
			new = b"".join(parts)
		else:
			new = orig.replace(b"[script_stats]\r\n", b"[script_stats]\r\nautostart = off\r\n", 1)
		if new == orig:
			check(False, "E3 could not switch the project script off")
			return checks
		restored = False
		try:
			with open(soft_path, "wb") as f:
				f.write(new)
			remove_private(QUICK, "all")
			install("tas_test_lrj_e3", script("tas_test_lrj_e3", "level_reload", "l01_escape", zone(p2), CELLS_SOFT))
			r3 = go("level_reload_jobs_3", ["@timeout 360", "@wait_menu", "tas_trace lrj_e3",
				"start server(all/single/alife/new) client(localhost)", "@wait_script_start", "@wait_script", "@wait_frames 30",
				"@flush", "quit", ""], BASE, 420)
			tr3 = h.keep_trace("lrj_e3", NAME)
			e3_empty, p3 = probe_save(os.path.join(saves, QUICK + ".sav"))
		finally:
			with open(soft_path, "wb") as f:
				f.write(orig)
			restored = md5(soft_path) == orig_md5
			check(restored, "E3 the project script is back byte-exact", "md5 differs")
		L = r3.log_lines
		l2re = re.compile(r"^\[tas_replayer\] level_reload: quicksave and quickload before '([^']*)' at tick (\d+) precache (\d+)")
		l2 = [m for m in (l2re.match(l) for l in L) if m]
		i2 = at(L, lambda l: bool(l2re.match(l)))
		l3 = at(L, has(P + " level_reload: reloaded, the cells start"), i2)
		named = [l for l in L if "lr_job_soft.ltx" in l and ("level_reload:" in l or "matched level script" in l)]
		check(finished(r3) and len(l2) == 1 and l2[0].group(1) == "tas_test_lrj_e3.ltx" and l2[0].group(2) == "2" and l3 > i2 >= 0
			and not named and e3_empty is not None and len(e3_empty) == 0,
			"E3 replay (L2 %d %s, L3 %d, lr_job_soft lines %s, empty %s, p3 %s)" % (
				len(l2), [m.group(0) for m in l2], l3, named[:2], None if e3_empty is None else len(e3_empty), p3),
			h.run_problem(r3) or "see counts")
		keeper_check("E3-k", r3, 0)
		drop_own("tas_test_lrj_e3")

		# E4 editor agreement
		if not restored:
			check(False, "E4 skipped: the project script was not restored")
		else:
			parts = orig.splitlines(keepends=True)
			i = next((k for k, l in enumerate(parts) if l.strip() == b"[script_event]"), -1)
			if i < 0:
				check(False, "E4 no [script_event] line in the project script")
				return checks
			j = next((k for k in range(i + 1, len(parts)) if parts[k].startswith(b"[")), len(parts))
			parts[i + 1:j] = [CELLS_SOFT.encode() + b"\r\n", b"\r\n"]
			with open(soft_path, "wb") as f:
				f.write(b"".join(parts))
			r4 = go("level_reload_jobs_4", ["@timeout 360", "@wait_menu", "tas_editor_open lr_job_soft", "@wait editor edit",
				"tas_editor_dump", "tas_editor_export_trace lrj_e4_editor", "tas_editor_close discard", "@wait_menu", "@flush", "quit", ""],
				EDITOR, 420)
			tr4 = h.keep_trace("lrj_e4_editor", NAME)
			check(finished(r4) and job_common.opened(r4, "lr_job_soft"), "E4-a run completed and the project reached Edit", h.run_problem(r4) or "not opened")
			ok, txt = h.identical_traces(tr3, tr4)
			check(ok, "E4-b E3 trace equals the editor prediction: " + txt)
			keeper_check("E4-k", r4, 0)
			d = job_common.distance(p2, p3) if p3 else None
			h.note("E4-c distance p2-p3 = %s (p2 %s, p3 %s)" % (d, p2, p3))
			check(d is not None and d <= 0.01, "E4-c job's start position equals the replay's quicksave (distance %s)" % d, "too far")
	finally:
		for path in blockers:
			if os.path.exists(path):
				os.remove(path)
		for path in own:
			if os.path.exists(path):
				os.remove(path)
		remove_private(*names)
		for target, path in moved:
			shutil.move(target, path)
		if main_moved:
			if os.path.exists(main_path):
				os.remove(main_path)
			shutil.move(main_moved, main_path)
		for target, path, digest in left:
			shutil.move(target, path)
			if md5(path) != digest:
				checks.append((False, "leftover %s changed its md5" % path))
		shutil.rmtree(aside, ignore_errors=True)
	return checks
