"""The level_hardreload and level_reload script types, replay side (plan 2026-11-27-tas-level-reload-types, T8a;
timing by plan 2026-11-30-level-reload-timing).

Synthetic scripts of the types level_hardreload / level_reload start at the arrival of a level change or a new game:
the replayer reloads the level first and the cells run after the reload.
- Hard: at the tick-2 decision (lockstep), before the first live scheduler pass, the replayer writes a dead quicksave and
  quickloads it in place (L1i). No quickhardload, no second load of the autosave. The timer's hand-reload window sees the
  dead save and the quickload confirms it (one "hand_reload confirm", removed_tick_ms=0 removed_wall_us=0): the reload costs
  0 IGT (I1 == I0) and IGT never counts up from the arrival to the reload's load (R6).
- Soft: the decision at tick 2 arms the reload; the quicksave is written right after the first live scheduler pass (L2,
  tick 2) and quickloaded. It costs 0 IGT (I1 == I0): the arrival's tick is not credited (R6). The scripts live in the
  private script root; the saves the runs write are removed.
The private <user>_quicksave, <user>_autosave and all saves are moved away for the scenario and put back; so are
the leftover default scripts of the private script root and its main.ltx (md5-checked).

Runs:
	R0  discovery: the arrival of the Bar's changer in l02_garbage (G) and the new-game position of l01_escape (C)
	R1  Bar -> Garbage by the changer, level_hardreload script: L1i at tick 2, no quickhardload line, the autosave loaded
	    once and the quicksave saved and loaded once, order, dead signature, 0 IGT across the reload (one confirm that
	    removes nothing, I1 == I0, no count-up between them; lr_first - I0 equals R2's plain arrival, R1-h), then "load <user>_autosave": the guard (not a level entry)
	R2  the same with a plain level script: no reload; then a level_hardreload script started by hand: no reload
	R5  a plain level script, a level_hardreload one and the default script together: one reload before all
	R3  new game, level_reload script: L2 at tick 2, SAVED/LOADED quicksave, live signature, I1 == I0 (no count-up) and
	    lr_first - I1 equal to the plain arrival's offset after its I0 (R3-g)
	RE  editor sessions of both types predict the traces of R1 and R3
	R4  menu load of the soft script's save: not a level entry (fail-open), trace equals the prediction

LR_EARLY=1 runs every run with tas_replayer_level_scripts_early 1 (the replay and the editor sessions): the autostart
lines on the reloaded worlds and of the plain script then read "(early)".
"""
import hashlib
import os
import re
import shutil
import struct
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import sav_probe  # noqa: E402

NAME = "level_reload_replay"
ORDER = 214

USER = os.environ.get("USERNAME", "").lower()
QUICK = USER + "_quicksave"
EARLY = os.environ.get("LR_EARLY", "") == "1"
EARLY_VALUE = "1" if EARLY else "0"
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
	"tas_replayer_level_scripts_early": EARLY_VALUE, "tas_lockstep": "0", "tas_lockstep_auto": "1", "tas_strafebot": "0",
	"srm_timer_log": "1", "srm_speedometer_log": "0"}
EDITOR = {"tas_replayer": "1", "tas_replayer_level_scripts": "0", "tas_replayer_saveloaded_default": "0",
	"tas_replayer_level_scripts_early": EARLY_VALUE, "tas_lockstep": "0", "tas_strafebot": "0", "tas_editor_verify_pace": "fast",
	"srm_timer_log": "1"}

LOADED = re.compile(r"^\* Game (\S+) is successfully loaded from file")
SAVED = re.compile(r"^\* Game (\S+?)(?:\.sav)? is successfully saved to file")
FIELD = re.compile(r"(\w+)=(\S+)")


def script(key, kind, level, zone_text, cells, save=None, autostart="on"):
	lines = ["; %s: a SYNTHETIC script of tools/tas_scenarios/level_reload_replay.py (plan 2026-11-27-tas-level-reload-types)." % key,
		"[script_stats]", "script_type = " + kind, "level_name = " + level, "start_zone = " + zone_text]
	if save:
		lines.append("save_name = " + save)
	lines += ["autostart = " + autostart, "", "[script_event]", cells, ""]
	return "\r\n".join(lines)


def is_autostart(line):
	return P + " autostart at tick" in line or P + " autostart (early) at tick" in line


def early_ok(line):
	return ("(early)" in line) == EARLY


def zone(p):
	return "zone(%.3f, %.3f, %.3f | 2, 2, 2, 0, 0)" % tuple(p)


def md5(path):
	with open(path, "rb") as f:
		return hashlib.md5(f.read()).hexdigest()


def at(lines, pred, start=0):
	for i in range(max(start, 0), len(lines)):
		if pred(lines[i]):
			return i
	return -1


def has(text):
	return lambda line: text in line


def dump_at(lines, tag, start=0):
	"""(index, {field: value}) of the first dump line of the tag at or after start, else (-1, {})."""
	i = at(lines, lambda l: "[srm_timer] dump tag=%s " % tag in l, start)
	if i < 0:
		return -1, {}
	return i, dict(FIELD.findall(lines[i].split("[srm_timer] dump", 1)[1]))


def count_up(lines, i0, i1, ref):
	"""(checked, offenders): the [srm_timer] lines carrying igt_us from index i0 through i1 whose igt_us is not ref
	(plan 2026-11-30-level-reload-timing, R6: IGT never moves from the arrival to the reload's load)."""
	if ref is None or i0 < 0 or i1 < i0:
		return 0, ["no I0/I1 range"]
	checked, bad = 0, []
	for l in lines[i0:i1 + 1]:
		if "[srm_timer]" not in l:
			continue
		v = num(dict(FIELD.findall(l.split("[srm_timer]", 1)[1])), "igt_us")
		if v is None:
			continue
		checked += 1
		if v != ref:
			bad.append(l.strip()[:120])
	return checked, bad


def num(fields, key):
	try:
		return int(fields.get(key, ""))
	except ValueError:
		return None


def loaded_name(line):
	m = LOADED.match(line.strip())
	return m.group(1).lower() if m else None


def saved_name(line):
	m = SAVED.match(line.strip())
	return m.group(1).lower() if m else None


def probe_empty(path):
	if not os.path.isfile(path):
		return None
	try:
		return sav_probe.empty_ids(sav_probe.probe(path))
	except Exception as error:
		print("NOTE cannot probe %s: %s" % (path, error), flush=True)
		return None


def note_lines(h, lines):
	for line in lines:
		if P in line or "quickhardload" in line or "hand_reload" in line:
			h.note(line)


def finished(h, r):
	return not h.run_problem(r)


def run(h, options):
	checks = []
	saves = h.saves_dir()
	os.makedirs(saves, exist_ok=True)
	aside = tempfile.mkdtemp(prefix="tas_lr_aside_")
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

	def install(key, text):
		h.install_appdata_script(key + ".ltx", text)
		own.append(os.path.join(scripts_dir, key + ".ltx"))

	def project(key, text):
		levelchange_common.install_project(h, key, text)
		own.append(os.path.join(scripts_dir, key + ".ltx"))

	def clear(keep=()):
		for path in list(own):
			if os.path.basename(path)[:-4] in keep:
				continue
			if os.path.exists(path):
				os.remove(path)
			own.remove(path)

	def remove_main():
		if os.path.exists(main_path):
			os.remove(main_path)
		if main_path in h._added_files:
			h._added_files.remove(main_path)

	def go(name, text, config, timeout):
		h.install_test(name, "\n".join(text))
		h.write_config(config, name)
		r = h.run_game(timeout_s=timeout)
		note_lines(h, r.log_lines)
		return r

	def trace_dump_lines(r):
		return r.log_lines

	try:
		levelchange_common = h.scenario_helper("levelchange_common")
		job_common = h.scenario_helper("job_common")
		h.install_saves({"tas_test_lcbar": "tasdev_bar_south"})
		for level in ("l05_bar", "l02_garbage", "l01_escape"):
			h.hide_level_scripts(level)

		# R0 discovery
		r0 = go("level_reload_replay_0", ["@timeout 240", "@wait_menu", "tas_editor_arrivals l02_garbage",
			"start server(all/single/alife/new) client(localhost)", "@wait_level", "@wait_ms 1000", "@actor", "@flush", "quit", ""],
			{"tas_replayer": "0"}, 300)
		arrivals = [job_common.ARRIVAL_LINE.match(l) for l in r0.log_lines]
		arrivals = [m for m in arrivals if m and m.group(1) == "l02_garbage"]
		for m in arrivals:
			h.note("arrival " + m.group(0))
		pick = [m for m in arrivals if m.group(2) == "l05_bar" and m.group(3) == CHANGER]
		G = tuple(float(pick[0].group(i)) for i in (4, 5, 6)) if pick else None
		C = None
		for l in r0.log_lines:
			if l.startswith("[tas_test] actor"):
				m = re.search(r"pos=([0-9A-Fa-f]{8}) ([0-9A-Fa-f]{8}) ([0-9A-Fa-f]{8})", l)
				if m:
					C = tuple(struct.unpack(">f", bytes.fromhex(w))[0] for w in m.groups())
		checks.append((finished(h, r0) and G is not None and C is not None,
			"R0 discovery: G=%s C=%s (arrivals: %s; problem: %s)" % (G, C, [m.group(0) for m in arrivals], h.run_problem(r0))))
		if G is None or C is None:
			return checks
		h.note("G=%s C=%s" % (G, C))

		# R1
		install("tas_test_lr_r1", script("tas_test_lr_r1", "level_hardreload", "l02_garbage", zone(G), CELLS_HARD))
		r1 = go("level_reload_replay_1", BAR + ["tas_trace lr_r1", "@wait_script_start", "@wait_script", "@wait_frames 5",
			"save tas_test_lr_r1_after", "@wait_frames 30", "load " + AUTO, "@wait_script_start", "@wait_script",
			"@wait_frames 5", "save tas_test_lr_r1_guard", "@wait_frames 60", "@flush", "quit", ""], BASE, 600)
		tr1 = h.keep_trace("lr_r1", NAME)
		qpath = os.path.join(saves, QUICK + ".sav")
		qs = probe_empty(qpath)
		if os.path.isfile(qpath):
			hard_copy = os.path.join(saves, "tas_test_lr_hard.sav")
			shutil.copyfile(qpath, hard_copy)
			h._added_files.append(hard_copy)
		after = probe_empty(os.path.join(saves, "tas_test_lr_r1_after.sav"))
		guard_path = os.path.join(saves, "tas_test_lr_r1_guard.sav")
		guard = probe_empty(guard_path)
		L = r1.log_lines
		h.note("R1 empty counts: quicksave %s, after %s, guard %s" % (
			None if qs is None else len(qs), None if after is None else len(after), None if guard is None else len(guard)))
		checks.append((finished(h, r1), "R1-a the run completed (%s)" % h.run_problem(r1)))
		# R1-b: the hard reload in place (plan 2026-11-30-level-reload-timing R1): L1i at the tick-2 decision; no L1 (the
		# quickhardload form) and no L1f (its fallback after a live pass) in lockstep.
		l1re = re.compile(r"^\[tas_replayer\] level_hardreload: dead quicksave and quickload before 'tas_test_lr_r1\.ltx' at tick (\d+) precache (\d+)")
		l1s = [(i, l1re.match(l)) for i, l in enumerate(L) if l1re.match(l)]
		i_l1 = l1s[0][0] if l1s else -1
		old_l1 = [l for l in L if l.startswith(P + " level_hardreload: hard reload of ")
			or l.startswith(P + " level_hardreload: a live scheduler pass already ran")]
		okb = len(l1s) == 1 and int(l1s[0][1].group(1)) == 2 and int(l1s[0][1].group(2)) > 0 and not old_l1
		checks.append((okb, "R1-b exactly one L1i at tick 2 (found %d; tick=%s precache=%s; L1/L1f lines %s)" % (
			len(l1s), l1s[0][1].group(1) if l1s else None, l1s[0][1].group(2) if l1s else None, old_l1[:2])))
		# R1-c: no quickhardload at all; between L1i and the cells the quicksave is saved once and loaded once; the autosave
		# is loaded exactly once (the arrival, before L1i) before the cells start.
		i_l3 = at(L, has(P + " level_hardreload: reloaded, the cells start"), i_l1) if i_l1 >= 0 else -1
		qh = [l for l in L if "* quickhardload" in l or "! quickhardload" in l]
		span = range(i_l1 + 1, i_l3) if 0 <= i_l1 < i_l3 else range(0)
		q_saved = [i for i in span if saved_name(L[i]) == QUICK]
		q_loaded = [i for i in span if loaded_name(L[i]) == QUICK]
		a_loaded = [i for i in range(0, i_l3 if i_l3 >= 0 else len(L)) if loaded_name(L[i]) == AUTO]
		i_sv = q_saved[0] if q_saved else -1
		i_ld = q_loaded[0] if q_loaded else -1
		okc = (not qh and len(q_saved) == 1 and len(q_loaded) == 1 and i_sv < i_ld and len(a_loaded) == 1 and a_loaded[0] < i_l1)
		checks.append((okc, "R1-c no quickhardload line (%s); quicksave saved %s and loaded %s between L1i %d and L3 %d; autosave loaded %s before the cells" % (
			qh[:2], q_saved, q_loaded, i_l1, i_l3, a_loaded)))
		i_m = at(L, has("matched level script 'tas_test_lr_r1.ltx'"), i_ld)
		i_auto = at(L, has(P + " running 'autoload'"), i_l3)
		i_start = at(L, is_autostart, i_l3)
		between = [l for l in L[i_l1 + 1:i_ld] if (P + " running '") in l or (P + " autostart") in l] if 0 <= i_l1 < i_ld else ["?"]
		okd = (0 <= i_l1 < i_sv < i_ld < i_m < i_l3 < i_auto < i_start and early_ok(L[i_start]) and not between)
		checks.append((okd, "R1-d order (L1i %d, saved %d, loaded %d, matched %d, L3 %d, autoload %d, autostart %d; between L1i and loaded: %s)" % (
			i_l1, i_sv, i_ld, i_m, i_l3, i_auto, i_start, between)))
		checks.append((qs is not None and len(qs) > 0 and after is not None and after == qs,
			"R1-e dead signature (quicksave %s, after %s)" % (None if qs is None else len(qs), None if after is None else len(after))))
		igt = lambda l: num(dict(FIELD.findall(l)), "igt_us")
		i0idx = [i for i in range(0, max(i_l1, 0)) if "[srm_timer] hand_reload open why=level_new" in L[i]]
		# I1: the reload's quick_load open line. After a confirm the timer writes it without a name (SpeedrunTimer.cpp,
		# HandReloadQuickLoad), so the name is checked on the confirm line instead.
		i1idx = [i for i in range(i_l1, len(L)) if "[srm_timer] hand_reload open why=quick_load" in L[i]] if i_l1 >= 0 else []
		I0 = igt(L[i0idx[-1]]) if i0idx else None
		I1 = igt(L[i1idx[0]]) if i1idx else None
		_, dfirst = dump_at(L, "lr_first", max(i_l3, 0))
		d1 = dict(dfirst)
		confirms = [l for l in L if "[srm_timer] hand_reload confirm" in l]
		confirms_here = [l for l in L[i_l1:] if "[srm_timer] hand_reload confirm" in l and ("name=" + QUICK + " ") in (l.lower() + " ")] if i_l1 >= 0 else []
		dead_saves = [l for l in L if "[srm_timer] hand_reload dead_save" in l]
		rel1 = None if I0 is None or num(d1, "igt_us") is None else num(d1, "igt_us") - I0
		h.note("R1 I0=%s I1=%s first lr_first dump rta_us=%s igt_us=%s running=%s; lr_first - I0 = %s; dead_save lines %d" % (
			I0, I1, d1.get("rta_us"), d1.get("igt_us"), d1.get("running"), rel1, len(dead_saves)))
		# R1-f: strict. The dead quicksave is a hand hard reload for the timer: one confirm, which finds nothing to set back
		# (R6: removed_tick_ms=0 removed_wall_us=0), and IGT never counts up from I0's open line through I1's.
		cf = dict(FIELD.findall(confirms_here[0].split("[srm_timer]", 1)[1])) if confirms_here else {}
		cf_tick, cf_wall = num(cf, "removed_tick_ms"), num(cf, "removed_wall_us")
		r1_checked, r1_up = count_up(L, i0idx[-1] if i0idx else -1, i1idx[0] if i1idx else -1, I0)
		okf = (I0 is not None and I1 is not None and I1 == I0 and len(confirms) == 1 and len(confirms_here) == 1
			and cf_tick == 0 and cf_wall == 0 and r1_checked > 0 and not r1_up
			and d1.get("running") == "1" and (num(d1, "igt_us") or 0) > 0)
		checks.append((okf, "R1-f 0 IGT across the reload, never counted (I0=%s I1=%s delta=%s; confirms %d, of the quicksave after L1i %d, removed_tick_ms=%s removed_wall_us=%s; igt_us lines I0..I1 %d, off I0 %d %s; lr_first running=%s igt_us=%s)" % (
			I0, I1, None if I0 is None or I1 is None else I1 - I0, len(confirms), len(confirms_here), cf_tick, cf_wall,
			r1_checked, len(r1_up), r1_up[:2], d1.get("running"), d1.get("igt_us"))))
		# RTA of the reload: the load gaps from L1i to the cells (a quickload only; the second autosave load is gone).
		gaps = [num(dict(FIELD.findall(l)), "wall_us") for l in L[i_l1 + 1:i_l3] if "[srm_timer] load_gap" in l] if 0 <= i_l1 < i_l3 else []
		reload_rta = sum(g for g in gaps if g is not None) if gaps else None
		h.note("R1 reload load gaps %s, sum %s us" % (gaps, reload_rta))
		i_auto_loaded = -1
		for i in range(max(i_l3, 0), len(L)):
			if loaded_name(L[i]) == AUTO:
				i_auto_loaded = i
				break
		guard_text = ("%s level_hardreload 'tas_test_lr_r1.ltx': not a level entry (the last save written is not the entry save of a level change "
			"or a new game; loaded from '%s', last save 'tas_test_lr_r1_after'), the cells run without a reload" % (P, AUTO)).lower()
		gl = [l for l in L[i_auto_loaded + 1:] if l.strip().lower() == guard_text] if i_auto_loaded >= 0 else []
		l1_after = [l for l in L[i_auto_loaded + 1:] if l1re.match(l)] if i_auto_loaded >= 0 else ["?"]
		dg, _ = dump_at(L, "lr_first", i_auto_loaded + 1) if i_auto_loaded >= 0 else (-1, {})
		checks.append((i_auto_loaded >= 0 and len(gl) == 1 and not l1_after and dg >= 0 and guard is not None and len(guard) == 0,
			"R1-g guard (AUTO loaded at %d; guard lines %d; L1 after %s; lr_first dump after %d; guard empty ids %s)" % (
			i_auto_loaded, len(gl), l1_after, dg, None if guard is None else len(guard))))
		for ext in (".sav", ".dds"):
			p = os.path.join(saves, QUICK + ext)
			if os.path.exists(p):
				os.remove(p)

		# R2
		clear()
		install("tas_test_lr_r2", script("tas_test_lr_r2", "level", "l02_garbage", zone(G), CELLS_HARD))
		install("tas_test_lr_byhand", script("tas_test_lr_byhand", "level_hardreload", "l02_garbage", zone(G),
			"srm_timer_dump lr_byhand;waitPH(10);", autostart="off"))
		r2 = go("level_reload_replay_2", BAR + ["@wait_script_start", "@wait_script", "@wait_frames 5", "save tas_test_lr_r2_after",
			"@wait_frames 30", "tas_replayer_run tas_test_lr_byhand", "@wait_script_start", "@wait_script", "@wait_frames 30",
			"@flush", "quit", ""], BASE, 540)
		L = r2.log_lines
		r2a = probe_empty(os.path.join(saves, "tas_test_lr_r2_after.sav"))
		checks.append((finished(h, r2), "R2-a the run completed (%s)" % h.run_problem(r2)))
		bad = [l for l in L if any(t in l for t in ("level_hardreload:", "level_reload:", "level_hardreload '", "level_reload '", "* quickhardload"))]
		checks.append((not bad, "R2-b no reload lines (%s)" % bad[:3]))
		m = at(L, has("matched level script 'tas_test_lr_r2.ltx'"))
		a = at(L, has(P + " running 'autoload'"), m)
		s = at(L, is_autostart, a)
		checks.append((0 <= m < a < s and early_ok(L[s]), "R2-c matched %d, autoload %d, autostart %d" % (m, a, s)))
		checks.append((r2a is not None and len(r2a) == 0, "R2-d live world after the plain script (empty ids %s)" % (None if r2a is None else len(r2a))))
		rb = at(L, has(P + " running 'tas_test_lr_byhand.ltx'"))
		db, _ = dump_at(L, "lr_byhand", rb) if rb >= 0 else (-1, {})
		checks.append((rb >= 0 and db > rb, "R2-e by hand: running %d, dump lr_byhand %d" % (rb, db)))
		i_d2, d2 = dump_at(L, "lr_first")
		r1rta, r2rta = num(d1, "rta_us"), num(d2, "rta_us")
		d_rta = None if r1rta is None or r2rta is None else r1rta - r2rta
		d_igt = None if num(d1, "igt_us") is None or num(d2, "igt_us") is None else num(d1, "igt_us") - num(d2, "igt_us")
		h.note("R2 d_rta=%s d_igt=%s (R1 rta %s igt %s; R2 rta %s igt %s)" % (d_rta, d_igt, r1rta, d1.get("igt_us"), r2rta, d2.get("igt_us")))
		# R2-f: the reload is a quickload only now (baseline ~1.8-1.9 s); the second full load of the autosave (~5.3 s) is gone.
		# d_rta compares two runs (Bar variance included) and is reported only.
		checks.append((reload_rta is not None and 100000 <= reload_rta < 4000000,
			"R2-f the reload costs real time, a quickload only (R1 load gaps L1i..L3 %s us, bound [100000, 4000000); d_rta=%s, d_igt=%s)" % (
			reload_rta, d_rta, d_igt)))
		# R1-h: R1's lr_first relative to its I0 equals this plain arrival's (the hard reload adds 0 IGT).
		r2i0 = [l for l in L[:max(i_d2, 0)] if "[srm_timer] hand_reload open why=level_new" in l] if i_d2 >= 0 else []
		R2I0 = igt(r2i0[-1]) if r2i0 else None
		rel2 = None if R2I0 is None or num(d2, "igt_us") is None else num(d2, "igt_us") - R2I0
		h.note("R2 I0=%s lr_first igt_us=%s; lr_first - I0 = %s (R1: %s)" % (R2I0, d2.get("igt_us"), rel2, rel1))
		checks.append((rel1 is not None and rel2 is not None and rel1 == rel2,
			"R1-h R1 lr_first - I0 equals R2's plain arrival (R1 %s, R2 %s)" % (rel1, rel2)))

		# R5
		clear()
		install("tas_test_lr_r5a", script("tas_test_lr_r5a", "level", "l02_garbage", zone(G), "srm_timer_dump lr_r5_plain;waitPH(10);"))
		install("tas_test_lr_r5b", script("tas_test_lr_r5b", "level_hardreload", "l02_garbage", zone(G), "srm_timer_dump lr_r5_reload;waitPH(10);"))
		h.install_appdata_script("main.ltx", "[script_stats]\r\nscript_type = default\r\n\r\n[script_event]\r\nsrm_timer_dump lr_r5_default;waitPH(10);\r\n")
		cfg = dict(BASE)
		cfg["tas_replayer_saveloaded_default"] = "1"
		try:
			r5 = go("level_reload_replay_5", BAR + ["@wait_script_start", "@wait_script", "@wait_frames 30", "@flush", "quit", ""], cfg, 600)
		finally:
			remove_main()
		L = r5.log_lines
		checks.append((finished(h, r5), "R5-a the run completed (%s)" % h.run_problem(r5)))
		l5re = re.compile(r"^\[tas_replayer\] level_hardreload: dead quicksave and quickload before 'tas_test_lr_r5b\.ltx' at tick (\d+) precache (\d+)")
		l5 = [i for i, l in enumerate(L) if l5re.match(l)]
		i5 = l5[0] if l5 else -1
		# "done" is now the load of the dead quicksave (no quickhardload lines).
		i5done = next((i for i in range(i5 + 1, len(L)) if loaded_name(L[i]) == QUICK), -1) if i5 >= 0 else -1
		qh5 = [l for l in L if "* quickhardload" in l or "! quickhardload" in l]
		rep = [i for i in range(0, max(i5, 0)) if L[i].lstrip().startswith(P)]
		okb = False
		if len(l5) == 1 and len(rep) >= 2:
			okb = ("matched level script 'tas_test_lr_r5a.ltx'" in L[rep[-2]] and "matched level script 'tas_test_lr_r5b.ltx'" in L[rep[-1]])
		i9 = at(L, has(P + " plain and reload level scripts start here together: the hard reload runs once before all of them"), i5) if i5 >= 0 else -1
		checks.append((okb and i5 < i9 < i5done and not qh5, "R5-b one L1i (%d), matched r5a/r5b right before (%s), L9 %d between L1i %d and the quicksave load %d; quickhardload lines %s" % (
			len(l5), [L[i] for i in rep[-2:]], i9, i5, i5done, qh5[:2])))
		mid = [l for l in L[i5 + 1:i5done] if (P + " running '") in l or (P + " autostart") in l or "dump tag=lr_r5_" in l] if i5 >= 0 and i5done > 0 else ["?"]
		checks.append((not mid, "R5-c nothing starts between L1i and the quicksave load (%s)" % mid))
		ma = at(L, has("matched level script 'tas_test_lr_r5a.ltx'"), i5done)
		mb = at(L, has("matched level script 'tas_test_lr_r5b.ltx'"), ma)
		l3 = at(L, has(P + " level_hardreload: reloaded, the cells start"), mb)
		au = at(L, has(P + " running 'autoload'"), l3)
		st = at(L, is_autostart, au)
		dp = dump_at(L, "lr_r5_plain", st)[0]
		dr = dump_at(L, "lr_r5_reload", st)[0]
		dd = dump_at(L, "lr_r5_default", st)[0]
		checks.append((0 <= ma < mb < l3 < au < st < dp < dr < dd,
			"R5-d order after done (r5a %d, r5b %d, L3 %d, autoload %d, autostart %d, dumps plain %d reload %d default %d)" % (ma, mb, l3, au, st, dp, dr, dd)))
		for ext in (".sav", ".dds"):
			p = os.path.join(saves, QUICK + ext)
			if os.path.exists(p):
				os.remove(p)

		# R3
		clear()
		install("tas_test_lr_r3", script("tas_test_lr_r3", "level_reload", "l01_escape", zone(C), CELLS_SOFT))
		r3 = go("level_reload_replay_3", ["@timeout 360", "@wait_menu", "tas_trace lr_r3", "start server(all/single/alife/new) client(localhost)",
			"@wait_script_start", "@wait_script", "@wait_frames 30", "save tas_test_lr_r3_after", "@wait_frames 60", "@flush", "quit", ""], BASE, 420)
		tr3 = h.keep_trace("lr_r3", NAME)
		qpath = os.path.join(saves, QUICK + ".sav")
		sq = probe_empty(qpath)
		if os.path.isfile(qpath):
			soft_copy = os.path.join(saves, "tas_test_lr_soft.sav")
			shutil.copyfile(qpath, soft_copy)
			h._added_files.append(soft_copy)
		r3a = probe_empty(os.path.join(saves, "tas_test_lr_r3_after.sav"))
		L = r3.log_lines
		h.note("R3 empty counts: quicksave %s, after %s" % (None if sq is None else len(sq), None if r3a is None else len(r3a)))
		checks.append((finished(h, r3), "R3-a the run completed (%s)" % h.run_problem(r3)))
		l2re = re.compile(r"^\[tas_replayer\] level_reload: quicksave and quickload before 'tas_test_lr_r3\.ltx' at tick (\d+) precache (\d+)")
		l2 = [(i, l2re.match(l)) for i, l in enumerate(L) if l2re.match(l)]
		i2 = l2[0][0] if l2 else -1
		checks.append((len(l2) == 1 and int(l2[0][1].group(1)) == 2 and int(l2[0][1].group(2)) > 0,
			"R3-b one L2 (found %d; tick=%s precache=%s)" % (len(l2), l2[0][1].group(1) if l2 else None, l2[0][1].group(2) if l2 else None)))
		sv = next((i for i in range(max(i2, 0), len(L)) if saved_name(L[i]) == QUICK), -1) if i2 >= 0 else -1
		ld = next((i for i in range(max(sv, 0), len(L)) if loaded_name(L[i]) == QUICK), -1) if sv >= 0 else -1
		l3 = at(L, has(P + " level_reload: reloaded, the cells start"), ld)
		au = at(L, has(P + " running 'autoload'"), l3)
		st = at(L, is_autostart, au)
		checks.append((0 <= i2 < sv < ld < l3 < au < st and early_ok(L[st]),
			"R3-c order (L2 %d, saved %d, loaded %d, L3 %d, autoload %d, autostart %d)" % (i2, sv, ld, l3, au, st)))
		_, dq = dump_at(L, "lr_first")
		bad = [l for l in L if "[srm_timer] hand_reload dead_save" in l or "[srm_timer] hand_reload confirm" in l]
		checks.append((not bad and dq.get("igt_us") is not None and dq.get("igt_us") == dq.get("igt_raw_us"),
			"R3-d no dead_save/confirm (%s); lr_first igt_us=%s igt_raw_us=%s" % (bad[:2], dq.get("igt_us"), dq.get("igt_raw_us"))))
		checks.append((sq is not None and len(sq) == 0 and r3a is not None and len(r3a) == 0,
			"R3-e live signature (quicksave %s, after %s)" % (None if sq is None else len(sq), None if r3a is None else len(r3a))))
		checks.append((not any("* quickhardload" in l for l in L), "R3-f no quickhardload line"))
		# R3-g: the soft reload costs 0 IGT (plan 2026-11-30-level-reload-timing, R6: the arrival's tick is not credited) and IGT
		# never counts up from I0's open line through I1's. The scenario has no plain new-game run, so lr_first is compared as
		# I1 + the post-load offset of a plain arrival (R2: lr_first - I0; R1's lr_first - I1 when R2 has no value). With I0 = 0
		# at a new game that is "plain new game".
		r3i0 = [i for i in range(0, max(i2, 0)) if "[srm_timer] hand_reload open why=level_new" in L[i]] if i2 >= 0 else []
		r3i1 = [i for i in range(max(i2, 0), len(L)) if "[srm_timer] hand_reload open why=quick_load" in L[i] and ("name=" + QUICK) in L[i].lower()] if i2 >= 0 else []
		S0 = igt(L[r3i0[-1]]) if r3i0 else None
		S1 = igt(L[r3i1[0]]) if r3i1 else None
		r3_checked, r3_up = count_up(L, r3i0[-1] if r3i0 else -1, r3i1[0] if r3i1 else -1, S0)
		offset = rel2 if rel2 is not None else (None if I1 is None or num(d1, "igt_us") is None else num(d1, "igt_us") - I1)
		q_first = num(dq, "igt_us")
		h.note("R3 I0=%s I1=%s lr_first igt_us=%s; post-load offset %s (from %s)" % (S0, S1, q_first, offset, "R2" if rel2 is not None else "R1"))
		checks.append((S0 is not None and S1 is not None and S1 - S0 == 0 and r3_checked > 0 and not r3_up
			and offset is not None and q_first is not None and q_first == S1 + offset,
			"R3-g 0 IGT across the soft reload, never counted (I0=%s I1=%s delta=%s, want 0; igt_us lines I0..I1 %d, off I0 %d %s; lr_first %s, want I1 + %s = %s)" % (
			S0, S1, None if S0 is None or S1 is None else S1 - S0, r3_checked, len(r3_up), r3_up[:2], q_first, offset,
			None if S1 is None or offset is None else S1 + offset)))
		for ext in (".sav", ".dds"):
			p = os.path.join(saves, QUICK + ext)
			if os.path.exists(p):
				os.remove(p)

		# RE
		clear()
		project("tas_test_lr_hard", script("tas_test_lr_hard", "level_hardreload", "l02_garbage", zone(G), CELLS_HARD, save="tas_test_lr_hard"))
		project("tas_test_lr_soft", script("tas_test_lr_soft", "level_reload", "l01_escape", zone(C), CELLS_SOFT, save="tas_test_lr_soft"))
		lines = ["@timeout 570", "@wait_menu"]
		for key, n in (("tas_test_lr_hard", "lrh"), ("tas_test_lr_soft", "lrs")):
			lines += ["tas_editor_open " + key, "@wait editor edit", "@log %s opened" % n, "tas_editor_dump",
				"tas_editor_export_trace %s_editor" % n, "tas_editor_verify", "@wait_frames 3", "@wait editor edit", "tas_editor_dump",
				"tas_editor_export_trace %s_live live" % n, "tas_editor_close discard", "@wait_menu"]
		lines += ["@flush", "quit", ""]
		re_r = go("level_reload_replay_e", lines, EDITOR, 600)
		trs = dict((n, h.keep_trace(n, NAME)) for n in ("lrh_editor", "lrh_live", "lrs_editor", "lrs_live"))
		L = re_r.log_lines
		opened = all(any(l.startswith("[tas_editor] state=edit script=%s " % k) for l in L) for k in ("tas_test_lr_hard", "tas_test_lr_soft"))
		checks.append((finished(h, re_r) and opened, "RE-a run completed and both projects reached Edit (%s; opened %s)" % (h.run_problem(re_r), opened)))
		ok, txt = h.identical_traces(tr1, trs["lrh_editor"])
		checks.append((ok, "RE-b R1 trace equals the hard session's prediction: " + txt))
		ok, txt = h.identical_traces(tr3, trs["lrs_editor"])
		checks.append((ok, "RE-c R3 trace equals the soft session's prediction: " + txt))
		bad = [l for l in L if "* quickhardload" in l or l.startswith(P + " level_")]
		checks.append((not bad, "RE-d no reload in the editor sessions (%s)" % bad[:3]))
		h.note("RE live hard vs R1: %s" % (h.identical_traces(tr1, trs["lrh_live"]),))
		h.note("RE live soft vs R3: %s" % (h.identical_traces(tr3, trs["lrs_live"]),))
		p = os.path.join(scripts_dir, "tas_test_lr_hard.ltx")
		if os.path.exists(p):
			os.remove(p)
		own.remove(p)

		# R4
		r4 = go("level_reload_replay_4", ["@timeout 360", "@wait_menu", "tas_trace lr_r4", "start server(tas_test_lr_soft/single/alife/load) client(localhost)",
			"@wait_script_start", "@wait_script", "@wait_frames 30", "@flush", "quit", ""], BASE, 420)
		tr4 = h.keep_trace("lr_r4", NAME)
		L = r4.log_lines
		checks.append((finished(h, r4), "R4-a the run completed (%s)" % h.run_problem(r4)))
		want = ("%s level_reload 'tas_test_lr_soft.ltx': not a level entry (no save was written in this game; loaded from 'tas_test_lr_soft', "
			"last save '-'), the cells run without a reload" % P)
		got = [l for l in L if l.strip() == want]
		checks.append((len(got) == 1, "R4-b one not-a-level-entry line (found %d; similar: %s)" % (
			len(got), [l for l in L if "level_reload 'tas_test_lr_soft.ltx'" in l][:2])))
		checks.append((not any(l2re.match(l) or "* quickhardload" in l for l in L), "R4-c no L2 and no quickhardload"))
		ok, txt = h.identical_traces(tr3, tr4)
		checks.append((ok, "R4-d R3 trace equals R4 trace: " + txt))
	finally:
		for path in own:
			if os.path.exists(path):
				os.remove(path)
		for name in ("tas_test_lr_hard", "tas_test_lr_soft", "tas_test_lr_r1_after", "tas_test_lr_r1_guard", "tas_test_lr_r2_after",
				"tas_test_lr_r3_after"):
			for ext in (".sav", ".dds"):
				p = os.path.join(saves, name + ext)
				if os.path.exists(p):
					os.remove(p)
		for name in names:
			for ext in (".sav", ".dds"):
				p = os.path.join(saves, name + ext)
				if os.path.exists(p):
					os.remove(p)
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
