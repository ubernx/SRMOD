"""radmain3 on l10_radar: the level_hardreload changer run keeps the entry save's poses (C2 == autosave load == editor).

Kept scenario of plan 2026-12-05 "level_hardreload keeps the entry save's poses" (section 5.2).

Inputs, only read (TAS_USER_APPDATA): savedgames/radarstart.sav, savedgames/llt_preradarpos.sav and the script at
HEW_SCRIPT (default <TAS_USER_APPDATA>/tas_scripts/radmain3.ltx; a missing file is one failing check). Nothing is
written there. Private copies in the game copy's private folders: tas_test_hew.sav (radarstart), tas_test_hewpr.sav
(preradarpos), tas_test_hewsrc.sav (the source of rows c1f / c1q) and the script tas_test_hew.ltx: the user's text with
its [editor] keys and line ends, only "save_name = radarstart" replaced by "save_name = tas_test_hew". Exactly one script
copy is installed per game. The private <user>_quicksave, <user>_autosave and all saves (and pictures) are moved aside
and put back (md5-checked); every private file is removed at the end, also after a failure.

Games use -tas_test, tas_test_nohit 1, tas_event_log 1 and the user's console values (loot_live_vs_true USER_VALUES);
tas_hardreload_entry_poses is pinned to 1, row old pins it to 0.
Expected: T = trace FF1BEF24 with 1658 records, J = last jump 14.540|10.889 (jmax|gap of the trace).

Rows (HEW_ROWS, comma list, default c1,c2,c1f,c1q,du,ds,old,soft,e):
	c1    menu load of the radarstart copy. PASS: T, J; no "! start world differs" line; run check equal. A power-only
	      "! start actor differs" line is INFO (this machine's radarstart reads 0.98).
	c2    HEW_PROCS processes (default 3). Each: load the preradarpos copy, @move_to the Radar changer, arrival, in-place
	      reload, cells (the fresh autosave is copied out at the arrival marker as fa_<run>.sav, the in-place
	      <user>_quicksave after the cells as qs_<run>.sav); then the hand save "save tas_test_hewhand" (copied out as
	      hs_<run>.sav, then removed); then disconnect and the in-game load of <user>_autosave by name (side c2x).
	      In the last process a second entry follows (entry 2): disconnect, load the preradarpos copy again, changer,
	      reload, cells, hand save; its saves are copied out under its own run name.
	      PASS per changer run: the lines "level_hardreload: dead quicksave and quickload before" and "reloaded, the cells
	      start"; exactly one keeper line "[tas] level_hardreload save: entry poses kept, n objects (c creatures,
	      s skeletons, i ground items)" with s >= 5, i >= 2, c >= 6, (n, c, s, i) equal in every c2 changer run; T, J;
	      the start-check pass line (start pass, or the pass line with its "(k not comparable)" count) and no line
	      starting "! start"; run check equal; whole-save check (tools/sav_pose_diff.py) of qs against fa: H1-H4 = 0 and
	      the same IDs (class table in HEW_OUT/<run>.classes.txt); the restrictor ID sets of qs (empty, populated, no
	      header) equal in every c2 run and to row old's; timer: igt_us equal on "hand_reload open why=level_new" (the
	      Radar one), "dead_save", "close why=dead_save", "confirm why=dead_save" and "open why=quick_load", the confirm
	      with "removed_wall_us=0 removed_tick_ms=0", and the why= sequence of the run's hand_reload lines equal to row
	      old's.
	      PASS hand save: sav_pose_diff.named(fa, hs, "rad_stalker_dead") == (True, True) (saved bones added, update bytes
	      11..38 differ); no keeper and no no-snapshot line from the hand save to the next in-place reload (or the log's
	      end); <user>_quicksave.sav unchanged by the command (md5).
	      PASS c2x: the line "not a level entry"; T, J; no line starting "! start"; run check equal.
	      Whole game log: tools/tas_keeper_lines.py rule (keeper lines == in-place reloads + hard job saves, no
	      no-snapshot line).
	c1f   fresh process, menu load of a copy of HEW_OUT/fa_hewc2_p1.sav. PASS: T, J; pass line, no "! start" line; run
	      check equal.
	c1q   the same with HEW_OUT/qs_hewc2_p1.sav (the in-place save).
	du    as c1q, with the test switch tas_test_shell_flag 191 (the start world reader writes BF into every auto-disable
	      flag byte of its own copy of an asleep shell before it hashes S; plan section 10). PASS: T, J; the pass line and
	      no line starting "! start"; run check equal; the "never set" lines are exactly rad_code_door with 2 elements.
	ds    as c1q, with tas_test_shell_flag 1 (a set flag). PASS: T, J; run check equal; exactly one line starting
	      "! start", "! start world differs from '<script>': rad_code_door shell state <run>, editor <stored>" with two
	      different values (printed verbatim); no "never set" line.
	old   c2 with tas_hardreload_entry_poses 0 (changer run only). PASS: no keeper line; trace 504F96AF with 1657
	      records, last jump 14.155|10.599; "! start world differs" lines and the adopt remedy line
	      (tas_editor_assign_save); "! run check ... DIFFERS"; whole-save check FAILS with H1, H2, H3, H4 each > 0. Its
	      restrictor ID sets and timer why= sequence are the reference of c2. Whole log: keeper lines 0.
	soft  c2 with a "script_type = level_reload" copy (changer run only). PASS: no keeper line; trace 504F96AF; 0 empty
	      restrictor headers in the quicksave. Whole log: keeper lines 0.
	e     as c2, with the stamina program of loot_live_vs_true t10h (about 40 s of sprint and jumps; only its legs away
	      from the changer, see SPRINT) on Military before the move to the changer; then the in-game load of
	      <user>_autosave. Recorded: the arrival's "[tas] map switch:
	      stamina a -> b" line (missing = FAIL). Changer part: one keeper line; no "! start world differs" line; when b
	      reads 1.00 the pass line and no "! start" line, else exactly one "! start" line, the actor line "power <b>,
	      editor 1.00". Autosave-load part: exactly one "! start" line, "! start actor differs ...: power <p>, editor
	      1.00" with p < 1.00 and p equal (within 0.0051) to the cond line's power at st 0 of that part; no "! start
	      world differs" line. Trace and last jump of both parts are INFO (first differing tick against c1's trace,
	      else c2 process 1's). The credit line, every "! start" line and the cond power at st 0 are printed verbatim.
	No game prints "! [tas] level_hardreload save: no entry snapshot".

Switches: HEW_ROWS, HEW_PROCS (c2 processes, default 3), HEW_OUT (default intermediate/tas_tests/hew: traces, game
logs, copied saves, class tables, summary.tsv appended), HEW_SCRIPT.

Output: one line per run "[hew] row= side= proc= entry= run= trace= recs= jump= start= runchk= keeper=n/c/s/i
pose=H1/H2/H3/H4 hand= unset= md5=<xrGame.dll>/<XR_3DA.exe>" on stdout and in summary.tsv, then the start-check lines.
unset= counts the start-check lines "start check '<script>': <object> has an auto-disable flag the game never set in this
load (<n> of its physics elements): compared as clear". Such a line is not a difference (plan section 10: a flag byte
above 1 was never written by the game and is compared as clear); outside rows du and ds it is INFO, never a failing check
and never counted as a "! start" line.
"""
import hashlib
import os
import re
import shutil
import sys
import tempfile

TOOLS = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, TOOLS)
import sav_pose_diff  # noqa: E402
import tas_keeper_lines as tkl  # noqa: E402

NAME = "hardreload_entry_world"
ORDER = 99

KEY = "tas_test_hew"			# radarstart copy and the script copy
BASE = "tas_test_hewpr"			# preradarpos copy
SRC = "tas_test_hewsrc"			# source of c1f / c1q
HAND = "tas_test_hewhand"		# the hand save of a c2 run
CHANGER = "102.562 -13.809 404.135"
WAIT_MS = 55000
SAVE_OLD = "save_name = radarstart"
HARD_TYPE = "script_type = level_hardreload"
SOFT_TYPE = "script_type = level_reload"
CORPSE = "rad_stalker_dead"

HASH_T, RECS_T, JUMP_T = "FF1BEF24", 1658, "14.540|10.889"
HASH_OLD, RECS_OLD, JUMP_OLD = "504F96AF", 1657, "14.155|10.599"
ROWS = ("c1", "c2", "c1f", "c1q", "du", "ds", "old", "soft", "e")

RELOAD_LINE = "[tas_replayer] level_hardreload: dead quicksave and quickload before "
CELLS_LINE = "[tas_replayer] level_hardreload: reloaded, the cells start"
NOT_ENTRY = "not a level entry"
# The start check's line for an auto-disable flag the game never set (plan section 10): INFO, not a difference.
UNSET_LINE = re.compile(r"^\[tas_replayer\] start check '[^']*': (\S+) has an auto-disable flag the game never set in this load "
	r"\((\d+) of its physics elements\): compared as clear$")
SHELL_DIFF = re.compile(r"^! start world differs from '[^']*': rad_code_door shell state ([0-9A-F]{8}), editor ([0-9A-F]{8})$")
TIMER = re.compile(r"^\[srm_timer\] hand_reload (\w+) why=(\S+) .*?igt_us=(\d+)(.*)$")
KEEPER_MIN = {"c": 6, "s": 5, "i": 2}

# The stamina program of loot_live_vs_true t10h (its leg copied from loot_live_vs_true.py SPRINT: 100 ticks of sprinting
# with two jumps). t10h starts from milstart; this row starts from the preradarpos copy, which stands about 27 m from the
# Radar changer (G1: t10h's square, yaw 0/90/180/270, walked into it at tick 156, its yaw(90) leg runs +x, straight at the
# changer: cam yaw 90 = +x, ActorCameras.cpp set_camera_yaw, CameraFirstEye.h GetWorldYaw = -yaw, Actor_Movement.cpp
# rotateY(-r_model_yaw)). So each program here runs only the legs away from the changer, yaw 0 (+z), 270 (-x), 180 (-z),
# and the actor is put back on the preradarpos stand point (@move_to, orientation kept) after each program: 13 programs
# of 3 legs, about as many legs as t10h's 5 x 8.
PRERADAR_STAND = "77.676 -12.350 415.225"
SPRINT = "".join('tas_replayer_exec "+autosprint;+forward;' + "".join("yaw(%d);+jump;waitPH(2);-jump;waitPH(48);+jump;waitPH(2);"
	"-jump;waitPH(48);" % yaw for yaw in (0, 270, 180)) + '-forward;-autosprint;"\n@wait_script\n@move_to %s\n' % PRERADAR_STAND
	for _ in range(13))


def md5(path):
	with open(path, "rb") as f:
		return hashlib.md5(f.read()).hexdigest()


def finish_of(text):
	m = re.search(r"^\s*run_hash\s*=\s*\S+\s+(\d+)", text or "", re.M)
	return int(m.group(1)) if m else RECS_T


def timer_info(lines):
	"""(ok, text, why sequence) of the [srm_timer] hand_reload lines around the in-place reload of a changer run."""
	tl = [(i, m) for i, m in ((i, TIMER.match(l)) for i, l in enumerate(lines)) if m]
	seq = ["%s:%s" % (m.group(1), m.group(2)) for _, m in tl]
	i_rl = next((i for i, l in enumerate(lines) if l.startswith(RELOAD_LINE)), -1)
	if i_rl < 0:
		return False, "no reload line", seq
	opens = [m for i, m in tl if i < i_rl and m.group(1) == "open" and m.group(2) == "level_new"]
	after = [m for i, m in tl if i > i_rl]
	got = {"level_new": opens[-1] if opens else None}
	for kind, why, label in (("dead_save", "-", "dead_save"), ("close", "dead_save", "close"), ("confirm", "dead_save", "confirm"),
			("open", "quick_load", "quick_load")):
		got[label] = next((m for m in after if m.group(1) == kind and m.group(2) == why), None)
	missing = [k for k, v in got.items() if v is None]
	if missing:
		return False, "missing hand_reload lines %s" % ",".join(missing), seq
	igts = dict((k, int(v.group(3))) for k, v in got.items())
	conf = got["confirm"].group(4)
	ok = len(set(igts.values())) == 1 and "removed_wall_us=0" in conf and "removed_tick_ms=0" in conf
	text = "igt_us %s; confirm%s" % (" ".join("%s=%d" % (k, igts[k]) for k in ("level_new", "dead_save", "close", "confirm",
		"quick_load")), conf)
	return ok, text, seq


def run(h, options):
	llt = h.scenario_helper("loot_live_vs_true")
	evc = llt.evc
	checks = []
	out = os.environ.get("HEW_OUT") or os.path.join(h.OUT_DIR, "hew")
	os.makedirs(out, exist_ok=True)
	rows = [r.strip() for r in os.environ.get("HEW_ROWS", ",".join(ROWS)).split(",") if r.strip()]
	procs = max(1, int(os.environ.get("HEW_PROCS", "3")))
	script_path = os.environ.get("HEW_SCRIPT") or os.path.join(h.USER_APPDATA, "tas_scripts", "radmain3.ltx")
	user_saves = os.path.join(h.USER_APPDATA, "savedgames")
	saves = h.saves_dir()
	os.makedirs(saves, exist_ok=True)
	scripts_dir = os.path.join(h.APPDATA, "tas_scripts")
	h.make_dirs(scripts_dir)
	user = os.environ.get("USERNAME", "").lower()
	quick, auto = user + "_quicksave", user + "_autosave"
	bin_dir = os.path.join(h.GAME_ROOT, "bin")
	stamp = "%s/%s" % tuple(md5(os.path.join(bin_dir, n)) if os.path.isfile(os.path.join(bin_dir, n)) else "-"
		for n in ("xrGame.dll", "XR_3DA.exe"))
	print("NOTE %s: md5 xrGame.dll/XR_3DA.exe = %s; rows %s; c2 processes %d; script %s; out %s" % (NAME, stamp,
		",".join(rows), procs, script_path, out), flush=True)

	if not os.path.isfile(script_path):
		checks.append((False, "%s: the script %s is missing (HEW_SCRIPT names the user's radmain3.ltx)" % (NAME, script_path)))
		return checks
	user_text = h.read_text(script_path)
	if user_text.count(SAVE_OLD) != 1 or user_text.count(HARD_TYPE) != 1:
		checks.append((False, "%s: the script %s does not hold '%s' and '%s' once each" % (NAME, script_path, SAVE_OLD, HARD_TYPE)))
		return checks
	base_text = user_text.replace(SAVE_OLD, "save_name = " + KEY)
	finish = finish_of(user_text)
	for need in ("radarstart.sav", "llt_preradarpos.sav"):
		if not os.path.isfile(os.path.join(user_saves, need)):
			checks.append((False, "%s: the input save %s is missing" % (NAME, os.path.join(user_saves, need))))
			return checks

	aside = tempfile.mkdtemp(prefix="tas_hew_aside_")
	moved = []
	installed = []
	results = []				# every recorded run (dict)
	ref = {}					# "T": reference trace path for row e's INFO diff

	def check(ok, text, why=""):
		checks.append((bool(ok), text if ok or not why else "%s: %s" % (text, why)))

	def add_file(src, target):
		shutil.copyfile(src, target)
		if target not in h._added_files:
			h._added_files.append(target)
		installed.append(target)

	def remove_private(*names):
		for n in names:
			for ext in (".sav", ".dds"):
				p = os.path.join(saves, n + ext)
				if os.path.exists(p):
					os.remove(p)

	def clear_installed():
		for p in installed:
			if os.path.exists(p):
				os.remove(p)
		del installed[:]

	def install_save(src_sav, name):
		for ext in (".sav", ".dds"):
			s = src_sav[:-4] + ext
			if os.path.isfile(s):
				add_file(s, os.path.join(saves, name + ext))

	def install_script(text):
		h.install_appdata_script(KEY + ".ltx", text)
		installed.append(os.path.join(scripts_dir, KEY + ".ltx"))

	def all_private():
		remove_private(quick, auto, "all", HAND, SRC, BASE, KEY, "tas_startworld_" + KEY)

	def config(extra=None):
		v = dict(llt.USER_VALUES)
		v["tas_test_nohit"] = "1"
		v["tas_event_log"] = "1"
		v["tas_hardreload_entry_poses"] = "1"
		v.update(extra or {})
		return v

	def go(test, text, timeout, extra=None, on_line=None):
		h.install_test(test, text)
		h.write_config(config(extra), test)
		h.EXTRA_FLAGS[:] = ["-tas_test"]
		r = h.run_game(timeout_s=timeout, on_line=on_line)
		if r.log_copy and os.path.isfile(r.log_copy):
			shutil.copyfile(r.log_copy, os.path.join(out, test + ".log"))
		problem = h.run_problem(r)
		print("NOTE %s: %s %.1f s, problem: %s" % (NAME, test, r.seconds, problem or "none"), flush=True)
		check(not problem, "%s game %s: %s" % (NAME, test, problem or "ended normally"))
		return r

	def keep(name):
		kept = h.keep_trace(name, NAME)
		if os.path.isfile(kept):
			target = os.path.join(out, name + ".txt")
			shutil.move(kept, target)
			return target
		return None

	def stale(*names):
		for n in names:
			h.keep_trace(n, "stale")

	def sec(name, body):
		return "@log llt sec %s begin\n%s@log llt sec %s end\n@flush\n" % (name, body, name)

	def copy_out(src_name, target_name):
		"""Copies <saves>/<src_name>.sav/.dds to HEW_OUT/<target_name>.sav/.dds; the .sav's md5 or '-'."""
		for ext in (".sav", ".dds"):
			p = os.path.join(saves, src_name + ext)
			if os.path.isfile(p):
				shutil.copyfile(p, os.path.join(out, target_name + ext))
		t = os.path.join(out, target_name + ".sav")
		return md5(t) if os.path.isfile(t) else "-"

	def log_judge(test, r, off):
		ok, text = tkl.judge(r.log_lines, off)
		check(ok, "%s %s whole log keeper rule%s: %s" % (NAME, test, " (cvar off)" if off else "", text))

	# ---- one record per run --------------------------------------------------------------------------------------

	def record(row, side, proc, entry, name, lines, trace_path, extra=None):
		tr = llt.Trace(trace_path)
		js = tr.jumps() if tr.exists else []
		keepers = tkl.keeper_counts(lines)
		start_lines = [l for l in lines if llt.START_DIFF.match(l) or (llt.START_LINE.match(l) and "start check object" not in l)]
		runchk, runline = llt.run_check(lines)
		d = {"row": row, "side": side, "proc": proc, "entry": entry, "run": name, "lines": lines, "trace_path": trace_path,
			"trace": (tr.hash_shown(finish) or "-") if tr.exists else "-", "recs": tr.records if tr.exists else "-",
			"jump": ("%s|%s" % (js[-1][2], js[-1][3])) if js else "-", "jump_speedo": llt.speedo_last(lines) or "-",
			"start": llt.start_verdict(lines), "runchk": runchk, "runline": runline, "start_lines": start_lines,
			"bang": [l for l in lines if l.startswith("! start")], "keepers": keepers,
			"unset": [(m.group(1), int(m.group(2))) for m in (UNSET_LINE.match(l) for l in lines) if m],
			"keeper": ("%d/%d/%d/%d" % keepers[0]) if len(keepers) == 1 else ("x%d" % len(keepers)),
			"pose": "-", "hand": "-", "tr": tr}
		d.update(extra or {})
		results.append(d)
		return d

	def emit(d):
		line = "[hew] row=%s side=%s proc=%s entry=%s run=%s trace=%s recs=%s jump=%s start=%s runchk=%s keeper=%s pose=%s " \
			"hand=%s unset=%d md5=%s" % (d["row"], d["side"], d["proc"], d["entry"], d["run"], d["trace"], d["recs"], d["jump"],
			d["start"], d["runchk"], d["keeper"], d["pose"], d["hand"], len(d["unset"]), stamp)
		print(line, flush=True)
		for l in d["start_lines"]:
			print("[hew]   start: %s" % l, flush=True)
		print("[hew]   runchk: %s" % d["runline"], flush=True)
		with open(os.path.join(out, "summary.tsv"), "a") as f:
			f.write(line + "\n")
		with open(os.path.join(out, d["run"] + ".lines.txt"), "w", encoding="utf-8") as f:
			f.write(line + "\n## start check lines\n" + "\n".join(d["start_lines"]) + "\n## run check\n%s\n" % d["runline"])
			f.write("## section lines\n" + "\n".join(d["lines"]) + "\n")

	def is_t(d):
		return d["trace"] == HASH_T and d["recs"] == RECS_T and d["jump"] == JUMP_T

	def t_text(d):
		return "trace %s recs %s jump %s (expected %s %d %s)" % (d["trace"], d["recs"], d["jump"], HASH_T, RECS_T, JUMP_T)

	def pass_line(d):
		return d["start"] in ("pass", "notcomparable")

	def first_diff_text(d):
		t = ref.get("T") or ref.get("T2")
		if not t or not d["tr"].exists:
			return "no reference trace" if d["tr"].exists else "no trace"
		fd = llt.first_diff(d["tr"], llt.Trace(t), finish)
		return "equal to T over [0,%d)" % finish if fd is None else "first difference against T: %s" % fd[1]

	# ---- c1 family -----------------------------------------------------------------------------------------------

	def c1(row, src, save_name, extra=None):
		clear_installed()
		all_private()
		install_save(src, save_name)
		install_script(base_text)
		name = "hew%s_p1" % row
		body = ("tas_trace %s\n@conditions %sc\nstart server(%s/single/alife/load) client(localhost)\n@wait_script_start\n"
			"@wait_ms 5000\n@actor\n@wait_ms %d\ntas_replayer_stop\n@wait_frames 10\n@actor\n" % (name, name, save_name, WAIT_MS))
		text = "@log llt test begin\n@timeout 900\n@wait_menu\n" + sec(name, body) + "@log llt test end\n@flush\nquit\n"
		stale(name, name + "c")
		test = "hew_%s_p1" % row
		r = go(test, text, 600, extra)
		keep(name + "c")
		log_judge(test, r, False)
		d = record(row, row, 1, "-", name, llt.sections(r.log_lines).get(name, []), keep(name), {"save": "%s md5=%s" % (src, md5(src))})
		clear_installed()
		emit(d)
		return d

	def judge_c1(d):
		world = [l for l in d["bang"] if l.startswith("! start world differs")]
		other = [l for l in d["bang"] if not l.startswith("! start world differs")]
		if other:
			print("NOTE %s %s: INFO start lines (power-only actor line is INFO): %s" % (NAME, d["run"], " | ".join(other)), flush=True)
		bad_other = [l for l in other if not re.match(r"^! start actor differs from '[^']*': power \S+, editor \S+$", l)]
		ok = is_t(d) and not world and not bad_other and d["runchk"] == "equal"
		check(ok, "%s c1 %s: %s, start %s, world lines %d, other non-power start lines %d, run check %s" % (NAME, d["run"],
			t_text(d), d["start"], len(world), len(bad_other), d["runchk"]))
		if d["tr"].exists:
			ref.setdefault("T", d["trace_path"])

	def judge_du(d):
		ok = is_t(d) and pass_line(d) and not d["bang"] and d["runchk"] == "equal" and d["unset"] == [("rad_code_door", 2)]
		check(ok, "%s du %s: %s, start %s, '! start' lines %d, run check %s, never-set lines %s" % (NAME, d["run"], t_text(d),
			d["start"], len(d["bang"]), d["runchk"], d["unset"]))

	def judge_ds(d):
		for l in d["bang"]:
			print("[hew] ds start line: %s" % l, flush=True)
		m = SHELL_DIFF.match(d["bang"][0]) if len(d["bang"]) == 1 else None
		ok = is_t(d) and d["runchk"] == "equal" and m is not None and m.group(1) != m.group(2) and not d["unset"]
		check(ok, "%s ds %s: %s, '! start' lines %d (%s), run check %s, never-set lines %s" % (NAME, d["run"], t_text(d),
			len(d["bang"]), " | ".join(d["bang"]) or "-", d["runchk"], d["unset"]))

	def judge_c1x(d, label):
		ok = is_t(d) and pass_line(d) and not d["bang"] and d["runchk"] == "equal"
		check(ok, "%s %s %s: %s, start %s, '! start' lines %d, run check %s" % (NAME, label, d["run"], t_text(d), d["start"],
			len(d["bang"]), d["runchk"]))

	# ---- c2 family -----------------------------------------------------------------------------------------------

	def changer_body(name, pre=""):
		return ("start server(%s/single/alife/load) client(localhost)\n@wait_level\n@wait_ms 2000\n@actor\n%s"
			"tas_replayer_exec \"waitPH(30000);\"\n@move_to %s\n@wait_script\ntas_trace %s\n@conditions %sc\n@wait_script_start\n"
			"@log llt arrived %s\n@flush\n@wait_ms 2500\n@actor\n@wait_ms %d\ntas_replayer_stop\n@wait_frames 10\n@actor\n"
			"@log llt qs %s\n@flush\n@wait_ms 2500\n" % (BASE, pre, CHANGER, name, name, name, WAIT_MS, name))

	def hand_body(name):
		return "save %s\n@wait_ms 3000\n@log llt hand %s\n@flush\n@wait_ms 2500\n" % (HAND, name)

	def load_body(name):
		return ("disconnect\n@wait_menu\ntas_trace %s\n@conditions %sc\nstart server(%s/single/alife/load) client(localhost)\n"
			"@wait_script_start\n@wait_ms 5000\n@actor\n@wait_ms %d\ntas_replayer_stop\n@wait_frames 10\n@actor\n" % (name, name, auto, WAIT_MS))

	def c2_game(row, proc, script_text, extra_cfg=None, pre="", hand=True, load=True, second=False):
		"""One game: changer run(s), hand saves, the in-game autosave load. Returns (r, [changer runs], [load runs])."""
		clear_installed()
		all_private()
		install_save(os.path.join(user_saves, "llt_preradarpos.sav"), BASE)
		install_script(script_text)
		tag = {"c2": "c2", "old": "old", "soft": "soft", "e": "e"}[row]
		names = ["hew%s_p%d" % (tag, proc)] + (["hew%sb_p%d" % (tag, proc)] if second else [])
		loadname = "hew%sx_p%d" % (tag, proc)
		grabbed = dict((n, {}) for n in names)
		on_line = {}

		def at_arrival(n):
			def f():
				grabbed[n]["fa"] = copy_out(auto, "fa_" + n)
			return f

		def at_qs(n):
			def f():
				g = grabbed[n]
				g["qs"] = copy_out(quick, "qs_" + n)
				g["sw"] = copy_out("tas_startworld_" + KEY, "sw_" + n)
				p = os.path.join(saves, quick + ".sav")
				g["qs_before"] = md5(p) if os.path.isfile(p) else "-"
			return f

		def at_hand(n):
			def f():
				g = grabbed[n]
				g["hs"] = copy_out(HAND, "hs_" + n)
				p = os.path.join(saves, quick + ".sav")
				g["qs_after"] = md5(p) if os.path.isfile(p) else "-"
				remove_private(HAND)
			return f

		text = "@log llt test begin\n@timeout %d\n@wait_menu\n" % (1200 if second else 900)
		for k, n in enumerate(names):
			body = ("disconnect\n@wait_menu\n" if k else "") + changer_body(n, pre if k == 0 else "") + (hand_body(n) if hand else "")
			text += sec(n, body)
			on_line["[tas_test] llt arrived %s" % n] = at_arrival(n)
			on_line["[tas_test] llt qs %s" % n] = at_qs(n)
			if hand:
				on_line["[tas_test] llt hand %s" % n] = at_hand(n)
			if k == 0 and load:
				text += sec(loadname, load_body(loadname))
		text += "@log llt test end\n@flush\nquit\n"
		all_names = names + ([loadname] if load else [])
		for n in all_names:
			stale(n, n + "c")
		test = "hew_%s_p%d" % (tag, proc)
		r = go(test, text, 1500 if second else 1200, extra_cfg, on_line)
		secs = llt.sections(r.log_lines)
		runs = []
		for k, n in enumerate(names):
			keep(n + "c")
			d = record(row, "c2" if row == "c2" else row, proc, k + 1, n, secs.get(n, []), keep(n), {"grab": grabbed[n],
				"log_lines": r.log_lines})
			runs.append(d)
		loads = []
		if load:
			keep(loadname + "c")
			loads.append(record(row, "c2x" if row == "c2" else row + "-load", proc, "-", loadname, secs.get(loadname, []), keep(loadname),
				{"log_lines": r.log_lines}))
		all_private()
		clear_installed()
		return r, test, runs, loads

	def pose_of(d):
		g = d["grab"]
		fa, qs = os.path.join(out, "fa_%s.sav" % d["run"]), os.path.join(out, "qs_%s.sav" % d["run"])
		if not (os.path.isfile(fa) and os.path.isfile(qs)):
			d["pose"] = "nosave"
			return None
		try:
			res = sav_pose_diff.compare(fa, qs)
			d["sets"] = sav_pose_diff.restrictor_sets(qs)
		except Exception as error:
			d["pose"] = "error"
			print("NOTE %s %s: whole-save check failed to read: %s" % (NAME, d["run"], error), flush=True)
			return None
		d["pose"] = sav_pose_diff.counts(res)
		with open(os.path.join(out, d["run"] + ".classes.txt"), "w", encoding="utf-8") as f:
			f.write("fa %s md5 %s\nqs %s md5 %s\n" % (fa, g.get("fa", "-"), qs, g.get("qs", "-")))
			f.write("\n".join(sav_pose_diff.report_lines(res) + sav_pose_diff.class_lines(res)) + "\n")
		return res

	def hand_of(d):
		"""(ok, text) of the hand save checks of a changer run."""
		g = d["grab"]
		fa, hs = os.path.join(out, "fa_%s.sav" % d["run"]), os.path.join(out, "hs_%s.sav" % d["run"])
		fails = []
		nm = None
		if os.path.isfile(fa) and os.path.isfile(hs):
			try:
				nm = sav_pose_diff.named(fa, hs, CORPSE)
			except Exception as error:
				fails.append("named check: %s" % error)
		else:
			fails.append("no fa or hs save")
		if nm != (True, True):
			fails.append("named %s %s, expected (True, True)" % (CORPSE, nm))
		if g.get("qs_before", "-") == "-" or g.get("qs_before") != g.get("qs_after"):
			fails.append("quicksave md5 %s before, %s after the hand save" % (g.get("qs_before", "-"), g.get("qs_after", "-")))
		L = d["log_lines"]
		i_qs = next((i for i, l in enumerate(L) if "[tas_test] llt qs %s" % d["run"] in l), -1)
		if i_qs < 0:
			fails.append("no qs marker")
		else:
			i_end = next((i for i in range(i_qs + 1, len(L)) if L[i].startswith(RELOAD_LINE)), len(L))
			c = tkl.counts(L[i_qs + 1:i_end])
			if c["keeper"] or c["nosnap"]:
				fails.append("after the hand save: keeper lines %d, no-snapshot lines %d" % (c["keeper"], c["nosnap"]))
		d["hand"] = "ok" if not fails else "fail"
		return not fails, "named %s, quicksave md5 unchanged %s" % (nm, g.get("qs_before") == g.get("qs_after")) if not fails else "; ".join(fails)

	def judge_c2(d):
		L = d["lines"]
		fails = []
		n_rl = sum(1 for l in L if l.startswith(RELOAD_LINE))
		n_cl = sum(1 for l in L if l.startswith(CELLS_LINE))
		if n_rl != 1 or n_cl != 1:
			fails.append("reload lines %d, cells lines %d" % (n_rl, n_cl))
		if len(d["keepers"]) != 1:
			fails.append("keeper lines %d" % len(d["keepers"]))
		else:
			n, c, s, i = d["keepers"][0]
			low = [k for k, v in (("c", c), ("s", s), ("i", i)) if v < KEEPER_MIN[k]]
			if low:
				fails.append("keeper counts %s below %s" % (d["keeper"], KEEPER_MIN))
		if not is_t(d):
			fails.append(t_text(d))
		if not pass_line(d) or d["bang"]:
			fails.append("start %s, '! start' lines %d" % (d["start"], len(d["bang"])))
		if d["runchk"] != "equal":
			fails.append("run check %s" % d["runchk"])
		res = pose_of(d)
		if res is None or not sav_pose_diff.passed(res):
			fails.append("whole-save check %s%s" % (d["pose"], "" if res is None else " (ids in one save %d)" % len(res["one_only"])))
		tok, ttext, d["why"] = timer_info(L)
		if not tok:
			fails.append("timer: " + ttext)
		check(not fails, "%s c2 %s (entry %s): reload, keeper %s, %s, start %s, run check %s, pose %s, timer %s" % (NAME, d["run"],
			d["entry"], d["keeper"], t_text(d), d["start"], d["runchk"], d["pose"], ttext), "; ".join(fails))
		hok, htext = hand_of(d)
		check(hok, "%s c2 hand save %s (entry %s): %s" % (NAME, d["run"], d["entry"], htext))

	# ---- rows ----------------------------------------------------------------------------------------------------

	def row_c2():
		for p in range(1, procs + 1):
			r, test, runs, loads = c2_game("c2", p, base_text, second=(p == procs))
			log_judge(test, r, False)
			for d in runs:
				judge_c2(d)
				if d["tr"].exists and "T2" not in ref:
					ref["T2"] = d["trace_path"]
				emit(d)
			for d in loads:
				nl = [l for l in d["lines"] if NOT_ENTRY in l]
				judge_c1x(d, "c2x")
				check(bool(nl), "%s c2x %s: the line '%s'" % (NAME, d["run"], NOT_ENTRY), "missing")
				emit(d)

	def row_old():
		r, test, runs, _ = c2_game("old", 1, base_text, {"tas_hardreload_entry_poses": "0"}, hand=False, load=False)
		log_judge(test, r, True)
		d = runs[0]
		fails = []
		if d["keepers"]:
			fails.append("keeper lines %d" % len(d["keepers"]))
		if not (d["trace"] == HASH_OLD and d["recs"] == RECS_OLD and d["jump"] == JUMP_OLD):
			fails.append("trace %s recs %s jump %s, expected %s %d %s" % (d["trace"], d["recs"], d["jump"], HASH_OLD, RECS_OLD, JUMP_OLD))
		world = [l for l in d["bang"] if l.startswith("! start world differs")]
		remedy = [l for l in d["start_lines"] if "tas_editor_assign_save" in l]
		if not world or not remedy:
			fails.append("world lines %d, remedy lines %d" % (len(world), len(remedy)))
		if d["runchk"] != "differs" or not d["runline"].startswith("! run check"):
			fails.append("run check %s (%s)" % (d["runchk"], d["runline"]))
		res = pose_of(d)
		if res is None or not all(res["hard"][k] for k in sav_pose_diff.HARD):
			fails.append("whole-save check %s: expected H1-H4 each > 0" % d["pose"])
		_, ttext, d["why"] = timer_info(d["lines"])
		check(not fails, "%s old %s: no keeper line, %s %d %s, world lines %d + remedy, run check DIFFERS, pose %s (old state seen); "
			"timer %s" % (NAME, d["run"], HASH_OLD, RECS_OLD, JUMP_OLD, len(world), d["pose"], ttext), "; ".join(fails))
		emit(d)

	def row_soft():
		text = base_text.replace(HARD_TYPE, SOFT_TYPE, 1)
		r, test, runs, _ = c2_game("soft", 1, text, hand=False, load=False)
		log_judge(test, r, True)
		d = runs[0]
		qs = os.path.join(out, "qs_%s.sav" % d["run"])
		empty = None
		if os.path.isfile(qs):
			try:
				empty = len(sav_pose_diff.restrictor_sets(qs)["empty"])
			except Exception as error:
				print("NOTE %s soft: cannot probe %s: %s" % (NAME, qs, error), flush=True)
		ok = not d["keepers"] and d["trace"] == HASH_OLD and empty == 0
		check(ok, "%s soft %s: keeper lines %d, trace %s (expected %s), empty restrictor headers in the quicksave %s (expected 0)" % (
			NAME, d["run"], len(d["keepers"]), d["trace"], HASH_OLD, empty))
		emit(d)

	def cond0_power(lines):
		at = max([i for i, l in enumerate(lines) if llt.START_LINE.match(l) or llt.START_DIFF.match(l)] or [-1])
		cond0 = [e for e in evc.event_lines(lines[at + 1:]) if e.kind == "cond" and e.st == 0]
		return (cond0[0].field("power"), cond0[0].line) if cond0 else (None, None)

	def row_e():
		r, test, runs, loads = c2_game("e", 1, base_text, pre=SPRINT, hand=False, load=True)
		log_judge(test, r, False)
		dc, dl = runs[0], loads[0]
		credit = [l for l in dc["lines"] if llt.CREDIT_LINE.match(l)]
		print("[hew] e credit: %s" % (credit[-1] if credit else "none"), flush=True)
		b = llt.CREDIT_LINE.match(credit[-1]).group(2) if credit else None
		b2 = ("%.2f" % float(b)) if b is not None else None
		for part, d in (("changer", dc), ("autosave load", dl)):
			p0, cline = cond0_power(d["lines"])
			d["p0"] = p0
			print("[hew] e %s cond power at st 0: %s | %s" % (part, p0, cline), flush=True)
			for l in d["bang"]:
				print("[hew] e %s start line: %s" % (part, l), flush=True)
			print("[hew] e %s INFO: %s, %s" % (part, t_text(d), first_diff_text(d)), flush=True)
		fails = []
		if not credit:
			fails.append("no '[tas] map switch: stamina' credit line")
		if len(dc["keepers"]) != 1:
			fails.append("changer keeper lines %d" % len(dc["keepers"]))
		if any(l.startswith("! start world differs") for l in dc["bang"]):
			fails.append("changer: '! start world differs' line")
		if b2 == "1.00":
			if not pass_line(dc) or dc["bang"]:
				fails.append("changer: b 1.00 but start %s, '! start' lines %d" % (dc["start"], len(dc["bang"])))
		elif b2 is not None:
			want = re.compile(r"^! start actor differs from '[^']*': power %s, editor 1\.00$" % re.escape(b2))
			if len(dc["bang"]) != 1 or not want.match(dc["bang"][0]):
				fails.append("changer: expected exactly the power line with %s, got %s" % (b2, dc["bang"]))
		check(not fails, "%s e changer %s: credit b %s, keeper %s, start %s, start lines %d" % (NAME, dc["run"], b, dc["keeper"],
			dc["start"], len(dc["bang"])), "; ".join(fails))
		fails = []
		mp = re.match(r"^! start actor differs from '[^']*': power (\S+), editor (\S+)$", dl["bang"][0]) if len(dl["bang"]) == 1 else None
		if not mp:
			fails.append("expected exactly one '! start actor differs' line, got %s" % dl["bang"])
		else:
			p = float(mp.group(1))
			if not p < 1.0:
				fails.append("power %s not below 1" % mp.group(1))
			if mp.group(2) != "1.00":
				fails.append("editor %s, expected 1.00" % mp.group(2))
			try:
				p0 = float(dl["p0"]) if dl["p0"] is not None else None
			except ValueError:
				p0 = None
			if p0 is None or abs(p - p0) > 0.0051:
				fails.append("power %s vs cond st 0 power %s" % (mp.group(1), dl["p0"]))
		check(not fails, "%s e autosave load %s: %s, cond st 0 power %s" % (NAME, dl["run"], dl["bang"][0] if dl["bang"] else "-",
			dl["p0"]), "; ".join(fails))
		emit(dc)
		emit(dl)

	def final():
		c2runs = [d for d in results if d["row"] == "c2" and d["side"] == "c2"]
		olds = [d for d in results if d["row"] == "old"]
		kc = [d["keepers"][0] for d in c2runs if len(d["keepers"]) == 1]
		if c2runs:
			check(len(kc) == len(c2runs) and len(set(kc)) == 1, "%s c2 keeper counts equal in every changer run: %s" % (NAME,
				" ".join("%s=%s" % (d["run"], d["keeper"]) for d in c2runs)))
			sets = [(d["run"], d.get("sets")) for d in c2runs]
			ref_sets = olds[0].get("sets") if olds else None
			allsets = sets + ([("old", ref_sets)] if olds else [])
			okset = all(s is not None for _, s in allsets) and all(s == allsets[0][1] for _, s in allsets)
			txt = " ".join("%s=%s" % (n, "-" if s is None else "%d/%d/%d" % (len(s["empty"]), len(s["populated"]), len(s["nohdr"])))
				for n, s in allsets)
			check(okset, "%s restrictor ID sets empty/populated/no header equal in every c2 run%s: %s" % (NAME,
				" and row old" if olds else " (row old not run: no reference)", txt))
			if olds and olds[0].get("why"):
				w = olds[0]["why"]
				bad = [d["run"] for d in c2runs if d.get("why") != w]
				check(not bad, "%s timer why= sequence of every c2 run equal to row old's (%s)" % (NAME, " ".join(w)),
					"differs in %s" % bad)
			else:
				print("NOTE %s: row old not run (or without timer lines): the c2 why= sequence is not compared" % NAME, flush=True)
		nosnap = [d["run"] for d in results if any(tkl.NO_SNAPSHOT in l for l in (d.get("log_lines") or d["lines"]))]
		check(not nosnap, "%s no run prints the no-snapshot line" % NAME, "in %s" % nosnap)

	# ---- main ----------------------------------------------------------------------------------------------------

	for name in (quick, auto, "all"):
		for ext in (".sav", ".dds"):
			p = os.path.join(saves, name + ext)
			if os.path.isfile(p):
				t = os.path.join(aside, name + ext)
				moved.append((t, p, md5(p)))
				shutil.move(p, t)
	try:
		for row in rows:
			if row == "c1":
				judge_c1(c1("c1", os.path.join(user_saves, "radarstart.sav"), KEY))
			elif row == "c2":
				row_c2()
			elif row in ("c1f", "c1q"):
				src = os.path.join(out, "fa_hewc2_p1.sav" if row == "c1f" else "qs_hewc2_p1.sav")
				if not os.path.isfile(src):
					check(False, "%s %s: source save %s missing (run row c2 first)" % (NAME, row, src))
					continue
				judge_c1x(c1(row, src, SRC), row)
			elif row in ("du", "ds"):
				# c1q's source with the test switch tas_test_shell_flag (plan section 10): 191 = a never-set flag, 1 = a set one.
				src = os.path.join(out, "qs_hewc2_p1.sav")
				if not os.path.isfile(src):
					check(False, "%s %s: source save %s missing (run row c2 first)" % (NAME, row, src))
					continue
				d = c1(row, src, SRC, {"tas_test_shell_flag": "191" if row == "du" else "1"})
				if row == "du":
					judge_du(d)
				else:
					judge_ds(d)
			elif row == "old":
				row_old()
			elif row == "soft":
				row_soft()
			elif row == "e":
				row_e()
			else:
				check(False, "%s: unknown row %s" % (NAME, row))
		final()
	finally:
		clear_installed()
		all_private()
		for target, path, digest in moved:
			if os.path.exists(path):
				os.remove(path)
			shutil.move(target, path)
			check(md5(path) == digest, "%s: put back %s" % (NAME, path))
		shutil.rmtree(aside, ignore_errors=True)
	if not checks:
		checks.append((True, "%s: nothing ran" % NAME))
	return checks
