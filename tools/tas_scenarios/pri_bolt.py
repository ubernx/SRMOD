"""Pripyat bolt on the user's route primain1: a bolt the editor's prediction throws wakes the predicted electras.

Kept scenario of the spec (section 4, K1-K3).

User report (2026-12-07): "the bolt discharge isnt being predicted btw, the current script doesnt get hit by the second
electra at all". primain1 throws a bolt at tick 2970 (line 20, `yaw(39.201); bolt`). Live the bolt wakes the electras
_0013, _0014 and _0016 and the actor passes while they gather their next strike (no live hit after 1987); the prediction's
ghost bolt was seen by no zone, so the electras struck the actor at 3043, 3093, 3111 and 3311 (Verify DIFFERS at 3043).
The fix (tas_editor_predict_zones 1, the default): a predicted electra takes the ghost bolt as a member on its scheduled
update with live's contact test (CCustomZone::TasGhostTouch), so it wakes, strikes the bolt and idles as live.

Inputs, only read (copied into the private folders):
	PRI_DIR   folder of pristart.sav and primain1.ltx (default ~/SRMOD-DEVELOPMENT/save_backups/2026-12-06_pri)

Private copies: the script as <APPDATA>/tas_scripts/tas_test_pribolt.ltx (byte copy of primain1.ltx: script_type
level_reload, save_name pristart, so the editor boots it through the soft reload boot, tas_sr_tas_test_pribolt),
pristart.sav as the private save pristart. The private <user>_quicksave / _autosave / all / pristart saves are moved aside
and put back; the foreign active level scripts of l10_radar and l11_pripyat are switched off for the run.

Steps (PRIBOLT_STEPS, comma list, default k1,k2,k3), one game each:
	k1   K1: editor session: prediction (trace pribolt_pred, notices, path line), Verify (pace PRIBOLT_VERIFY_PACE, default
	     real; trace pribolt_live), close discard.
	     K1a  the prediction equals the live run record for record over the whole route (2993-3311 included).
	     K1b  every predicted strike on the actor ("zone strike ... delivered=1") has a live hit by the same zone at its
	          tick or one lower (the live line counts the replayer's tick inside the frame); none at 3043/3093/3111/3311
	          without one.
	     K1c  no zone gate notice (the limping gate notice at 3111 is gone).
	     K1d  Verify VERIFIED (health warnings allowed).
	     K1e  the bolt's wake: at least one "the thrown bolt wakes <zone>" mark and "[tas_editor] zone bolt wake" line; no
	          "a thrown projectile is inside" notice and no "zone projectile" line.
	     K1f  the B8 timelines: the "zone member" and "zone state" event lines (tas_event_log) of ZONES in the prediction
	          equal the live run's line by line, with one constant st offset (0 or 1, noted); the live bolt's name and the
	          ghost's "ghost_<serial>" both read BOLT. The r= and lag= of the bolt's entry lines are noted side by side.
	          The primain1 bolt crosses the electras in flight; a bolt that comes to rest just inside an electra (where
	          only the bolt's scheduled 0.05 m refresh, TasEdPhysGhostSchedule, lets it join) is not in this fixture: such a
	          route would show as a K1f line difference (an entry at most one scheduled interval apart).
	k2   K2: editor session: the prediction, then seeks (SEEK_TICKS: before the throw, between the throw and the wake,
	     after the wake, and tick 0), each followed by a seek to the end and tas_editor_hash; an edit before the throw
	     (EDIT_FROM -> EDIT_TO, tas_editor_load_text) and its putback; tas_editor_checkpoints; tas_editor_reset;
	     tas_editor_selftest quick.
	     K2a  every hash but the edit's equals the prediction's; the edit's differs.
	     K2b  no "checkpoint mismatch" line.
	     K2c  self-test E2-E4 PASS (E1 noted: it fails on the Pripyat fixtures with the switches off as well).
	k3   K3: tas_editor_predict_zones 0: today's prediction: no "zone bolt wake" line, no ghost member line, no wake mark;
	     the path hash is noted.

Regressions (other scenarios, run separately): pri_electra (its zb step expects the new rule), pri_eat with
PRIEAT_STEPS=e, pri_reload_boot with PRI_STEPS=e.

Environment: TAS_GAME_ROOT, PRIBOLT_OUT (default intermediate/tas_tests/pri_bolt: logs, traces, summary.txt),
PRIBOLT_STEPS, PRI_DIR, PRIBOLT_VERIFY_PACE. Every game runs with -tas_test, the user's console values
(entry_credit.USER_VALUES with tas_stamina_art_regen_true 1, tas_replayer_level_scripts_early 1, tas_stamina_mapswitch 1,
tas_event_log 1), tas_lockstep 0 with tas_lockstep_auto 1.
"""
import os
import re
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import tas_event_compare as evc  # noqa: E402,F401  (tools/tas_event_compare.py, used through entry_credit)

NAME = "pri_bolt"
ORDER = 995

KEY = "tas_test_pribolt"
SAVE = "pristart"
PRIVATE = "tas_sr_" + KEY
DEFAULT_STEPS = "k1,k2,k3"
BOLT_LINE = "yaw(39.201); bolt"
EDIT_FROM, EDIT_TO = "yaw(2.714)", "yaw(2.724)"		# on the line before the bolt's: the edit re-predicts through the throw
THROW_TICK = 2970
OLD_STRIKES = (3043, 3093, 3111, 3311)
SEEK_TICKS = (2950, 2969, 2980, 2994, 3000, 3050, 3120)
ZONES = ("pri_zone_witches_galantine_0013", "pri_zone_witches_galantine_0014", "pri_zone_witches_galantine_0016")
FIELDS = ["tick", "steps", "time", "pos.x", "pos.y", "pos.z", "vel.x", "vel.y", "vel.z", "yaw", "pitch", "mstate",
	"mstate_wishful", "airborne"]

SEC_LINE = re.compile(r"^\[tas_test\] pribolt sec (\S+) (begin|end)")
STEP_LINE = re.compile(r"^\[tas_test\] pribolt step (\S+)")
HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=([0-9A-F]{8})")
STRIKE_LINE = re.compile(r"^\[tas_editor\] zone strike tick=(\d+) zone=(\S+) power=(\S+) band=(\S+)\.\.(\S+) feet=(\S+) delivered=(\d)(.*)$")
SELFTEST_LINE = re.compile(r"^\[tas_editor\] selftest (E1b?|E2|E3|E4) (PASS|FAIL)(.*)$")
BOLT_NAME = re.compile(r"^(bolt\d*|ghost_\d+)$")
INTERESTING = ("[tas_replayer]", "[tas] map switch", "[tas_test] TIMEOUT", "[tas_test] ERROR", "! start ", "! run ",
	"* Game ", "Loading saved game", "[tas_editor] verify=", "[tas_editor] path ticks=", "[tas_editor] notice",
	"[tas_editor] live judge", "[tas_editor] zone ", "[tas_editor] soft reload boot", "[tas_editor] phys ghost",
	"[tas_editor] epoch rule")


def run(h, options):
	ec = h.scenario_helper("entry_credit")
	checks = []
	out = os.environ.get("PRIBOLT_OUT") or os.path.join(h.OUT_DIR, NAME)
	steps = [s.strip() for s in os.environ.get("PRIBOLT_STEPS", DEFAULT_STEPS).split(",") if s.strip()]
	src = os.environ.get("PRI_DIR", os.path.expanduser("~/SRMOD-DEVELOPMENT/save_backups/2026-12-06_pri"))
	pace = os.environ.get("PRIBOLT_VERIFY_PACE", "real")
	os.makedirs(out, exist_ok=True)
	summary = []

	def note(t):
		summary.append("NOTE " + t)
		print("NOTE " + t, flush=True)

	def check(ok, text):
		checks.append((bool(ok), text))
		summary.append(("PASS " if ok else "FAIL ") + text)
		print(("PASS " if ok else "FAIL ") + text, flush=True)

	script_src = os.path.join(src, "primain1.ltx")
	save_src = os.path.join(src, SAVE + ".sav")
	missing = [p for p in (script_src, save_src) if not os.path.isfile(p)]
	if missing:
		return [(False, "pri_bolt: input missing: %s" % ", ".join(missing))]
	script_text = h.read_text(script_src)
	if not re.search(r"^script_type = level_reload\s*$", script_text, re.M) or BOLT_LINE not in script_text \
			or script_text.count(EDIT_FROM) != 1:
		return [(False, "pri_bolt: primain1.ltx is not a level_reload script with '%s' and one '%s'" % (BOLT_LINE, EDIT_FROM))]
	edit_text = script_text.replace(EDIT_FROM, EDIT_TO, 1)

	values = dict(ec.USER_VALUES)
	values.update({"tas_stamina_art_regen_true": "1", "tas_lockstep": "0", "tas_lockstep_auto": "1",
		"tas_replayer_level_scripts_early": "1", "tas_stamina_mapswitch": "1", "tas_event_log": "1"})

	saves = h.saves_dir()
	scripts_dir = os.path.join(h.APPDATA, "tas_scripts")
	h.make_dirs(scripts_dir)
	user = os.environ.get("USERNAME", "").lower()
	quick, auto = user + "_quicksave", user + "_autosave"
	aside = tempfile.mkdtemp(prefix="tas_pribolt_aside_")
	moved = []
	for name in (quick, auto, "all", SAVE):
		for ext in (".sav", ".dds"):
			p = os.path.join(saves, name + ext)
			if os.path.isfile(p):
				moved.append((os.path.join(aside, name + ext), p))
				shutil.move(p, os.path.join(aside, name + ext))
	h.hide_level_scripts("l10_radar")
	h.hide_level_scripts("l11_pripyat")
	installed = []

	def add_file(s, target):
		shutil.copyfile(s, target)
		if target not in h._added_files:
			h._added_files.append(target)
		installed.append(target)

	def remove_private(*names):
		for name in names:
			for ext in (".sav", ".dds"):
				p = os.path.join(saves, name + ext)
				if os.path.exists(p):
					os.remove(p)

	def clear_installed():
		for p in installed:
			if os.path.exists(p):
				os.remove(p)
		del installed[:]

	def install(text):
		clear_installed()
		h.install_appdata_script(KEY + ".ltx", text)
		installed.append(os.path.join(scripts_dir, KEY + ".ltx"))
		for ext in (".sav", ".dds"):
			s = os.path.splitext(save_src)[0] + ext
			if os.path.isfile(s):
				add_file(s, os.path.join(saves, SAVE + ext))
		remove_private(quick, auto, "all", PRIVATE)

	def go(test, text, timeout, zones="1"):
		h.install_test(test, text)
		v = dict(values)
		v["tas_editor_predict_zones"] = zones
		h.write_config(v, test)
		h.EXTRA_FLAGS[:] = ["-tas_test"]
		r = h.run_game(timeout_s=timeout)
		if r.log_copy and os.path.isfile(r.log_copy):
			shutil.copyfile(r.log_copy, os.path.join(out, test + ".log"))
		problem = h.run_problem(r)
		note("%s: %.1f s, problem: %s" % (test, r.seconds, problem or "none"))
		check(not problem, "pribolt game %s: %s" % (test, problem or "ended normally"))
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
			p = os.path.join(out, n + ".txt")
			if os.path.isfile(p):
				os.remove(p)

	def sec(n, body):
		return "@log pribolt sec %s begin\n%s@log pribolt sec %s end\n@flush\n" % (n, body, n)

	def sections(lines):
		o, cur = {}, None
		for l in lines:
			mm = SEC_LINE.match(l)
			if mm:
				cur = mm.group(1) if mm.group(2) == "begin" else None
				if cur:
					o[cur] = []
				continue
			if cur:
				o[cur].append(l)
		return o

	def key_lines(label, lines):
		got = [l for l in lines if any(l.startswith(p) for p in INTERESTING)]
		with open(os.path.join(out, "%s_keylines.txt" % label), "w", encoding="utf-8") as f:
			f.write("\n".join(got) + "\n")
		return got

	def diff_fields(a, b, limit):
		for t in range(limit):
			fa, fb = a.rows.get(t), b.rows.get(t)
			if fa == fb:
				continue
			if fa is None or fb is None:
				return t, [("record", "-" if fa is None else "present", "-" if fb is None else "present")]
			return t, [(FIELDS[i] if i < len(FIELDS) else "f%d" % i, fa[i] if i < len(fa) else "-", fb[i] if i < len(fb) else "-")
				for i in range(max(len(fa), len(fb))) if (fa[i] if i < len(fa) else None) != (fb[i] if i < len(fb) else None)]
		return None

	def zone_timeline(lines, tag):
		"""The member and state lines of ZONES in world tag: [(st, comparable text without st, bolt radius or None)]."""
		o = []
		for x in ec.world_run(lines, tag, kinds=("zone",)):
			what = x.field("arg1")
			if what not in ("member", "state") or x.field("zone") not in ZONES:
				continue
			obj = x.field("obj") or ""
			bolt = bool(BOLT_NAME.match(obj))
			words = ["zone", what, "zone=" + x.field("zone")]
			if what == "member":
				words += ["obj=" + ("BOLT" if bolt else obj), x.field("arg2") or "-", "small=" + (x.field("small") or "-"),
					"ignore=" + (x.field("ignore") or "-")]
			else:
				words.append("state=" + (x.field("state") or "-"))
			o.append((x.st, " ".join(words), x.field("r") if bolt else None))
		return o

	def editor_game(label, text, body, zones="1"):
		"""One editor game on KEY with tas_editor_predict_zones zones; returns (game, lines of section label)."""
		install(text)
		t = "@log pribolt test begin\n@timeout 3300\n@wait_menu\n" + sec(label, "tas_editor_open %s\n@wait editor edit\n@flush\n"
			"@wait_ms 2500\n%s" % (KEY, body))
		t += "tas_editor_close discard\n@wait_menu\n@log pribolt test end\n@flush\nquit\n"
		r = go("pribolt_" + label, t, 3600, zones)
		key_lines(label, r.log_lines)
		clear_installed()
		remove_private(PRIVATE)
		return r, sections(r.log_lines).get(label, [])

	# ---- k1: K1 the prediction against the live run -----------------------------------------------------------------------
	def k1():
		install(script_text)
		pred, live = "pribolt_pred", "pribolt_live"
		stale(pred, live)
		t = "@log pribolt test begin\n@timeout 3300\n@wait_menu\n"
		t += sec("pred", "tas_editor_open %s\n@wait editor edit\n@flush\n@wait_ms 2500\ntas_editor_dump\ntas_editor_hash\n"
			"tas_editor_notices\ntas_editor_export_trace %s\n@flush\n" % (KEY, pred))
		t += sec("live", "tas_editor_verify_pace %s\ntas_editor_verify\n@wait editor live\n@wait editor edit\ntas_editor_dump\n"
			"tas_editor_notices\ntas_editor_export_trace %s live\n@flush\n" % (pace, live))
		t += "tas_editor_close discard\n@wait_menu\n@log pribolt test end\n@flush\nquit\n"
		r = go("pribolt_k1", t, 3600)
		lines = r.log_lines
		secs = sections(lines)
		pl, ll = secs.get("pred", []), secs.get("live", [])
		key_lines("k1", lines)
		tp, tl = ec.Trace(keep(pred)), ec.Trace(keep(live))
		pth, ver = ec.last_path(pl), ec.last_verify(ll)
		ns = ec.notices(pl)
		note("k1 path %s; %s; traces pred %s/%s live %s/%s" % (pth, ver, tp.records, tp.footer, tl.records, tl.footer))
		for n in ns:
			note("k1 prediction notice tick=%d bits=%s unvouching=%s reason=%s" % n)
		for l in pl:
			if l.startswith("[tas_editor] zone ") or l.startswith("[tas_editor] phys ghost"):
				note("k1 log: " + l)
		# K1a
		lim = max(tp.records or 0, tl.records or 0)
		d = diff_fields(tp, tl, lim) if (tp.exists and tl.exists) else ("missing", [])
		check(d is None and (tp.records or 0) > THROW_TICK and tp.records == tl.records,
			"K1a prediction vs live record for record over %s records: %s" % (lim,
				"identical" if d is None else "first difference at %s: %s" % (d[0], "; ".join("%s %s vs %s" % x for x in d[1]))))
		# K1b
		strikes = [mm.groups() for mm in (STRIKE_LINE.match(l) for l in pl) if mm]
		hits = sorted(set((x.st, x.field("by")) for x in ec.world_run(ll, "lv", kinds=("hit",))))
		note("k1 live hits: %s" % (hits or "none"))
		note("k1 prediction strikes: %s" % ([(g[0], g[1], g[2], g[6]) for g in strikes] or "none"))
		lone = [g for g in strikes if g[6] == "1" and not any(by == g[1] and int(g[0]) - 1 <= st <= int(g[0]) for st, by in hits)]
		old = [g[0] for g in lone if int(g[0]) in OLD_STRIKES]
		check(not lone, "K1b every predicted strike has its live hit (%s; of the old strikes %s)" % (
			["%s %s" % (g[0], g[1]) for g in lone] or "all matched", old or "none"))
		# K1c
		gates = [n for n in ns if "gate" in n[3]]
		check(not gates, "K1c no zone gate notice (%s)" % (gates or "none"))
		# K1d
		check(ver is not None and "VERIFIED" in ver, "K1d Verify: %s" % ver)
		# K1e
		wake_lines = [l for l in pl if l.startswith("[tas_editor] zone bolt wake")]
		wake_marks = [n for n in ns if "the thrown bolt wakes" in n[3]]
		inside = [n for n in ns if "thrown projectile is inside" in n[3]]
		proj = [l for l in pl if l.startswith("[tas_editor] zone projectile")]
		check(wake_lines and wake_marks and not inside and not proj, "K1e wake lines %d, marks %s; projectile notices %s, lines %d" % (
			len(wake_lines), [n[0] for n in wake_marks] or "none", [n[0] for n in inside] or "none", len(proj)))
		# K1f
		zf, zl = zone_timeline(pl, "fz"), zone_timeline(ll, "lv")
		# The prediction runs on past the route's last record (its tail, path ticks > trace records); live's lines after the
		# replay's end carry st=-1 and are not in zl: the prediction's lines are compared up to the live trace's records.
		tail = [x for x in zf if tl.records and x[0] > tl.records]
		if tail:
			note("k1 prediction zone lines after live's last record %s (not compared): %s" % (tl.records, ["st=%d %s" % x[:2] for x in tail]))
			zf = [x for x in zf if x not in tail]
		with open(os.path.join(out, "k1_zone_timelines.txt"), "w", encoding="utf-8") as f:
			f.write("# prediction\n" + "\n".join("st=%d %s r=%s" % x for x in zf) + "\n# live\n" + "\n".join("st=%d %s r=%s" % x for x in zl) + "\n")
		offsets = sorted(set(a[0] - b[0] for a, b in zip(zf, zl)))
		texts_equal = [a[1] for a in zf] == [b[1] for b in zl]
		first = next((i for i, (a, b) in enumerate(zip(zf, zl)) if a[1] != b[1] or a[0] - b[0] != (offsets[0] if offsets else 0)), None)
		check(zf and texts_equal and len(offsets) == 1 and offsets[0] in (0, 1), "K1f zone timelines: %d / %d lines, st offsets %s, %s" % (
			len(zf), len(zl), offsets or "-", "equal" if texts_equal and len(offsets) == 1 else "first difference at line %s: %s | %s" % (
				first, zf[first] if first is not None and first < len(zf) else "-", zl[first] if first is not None and first < len(zl) else "-")))
		note("k1 bolt entry radii: prediction %s live %s" % ([x[2] for x in zf if x[2]] or "-", [x[2] for x in zl if x[2]] or "-"))
		# The lag of the bolt's sphere in the spatial tree behind its centre at each entry (lag=, B2: the frozen world models it).
		def lags(lines, tag):
			return ["%s:%s" % (x.field("zone"), x.field("lag")) for x in ec.world_run(lines, tag, kinds=("zone",))
				if x.field("arg1") == "member" and x.field("zone") in ZONES and x.field("lag")] or "-"
		note("k1 bolt entry tree lags: prediction %s live %s" % (lags(pl, "fz"), lags(ll, "lv")))
		clear_installed()
		remove_private(PRIVATE)

	# ---- k2: K2 seeks, edit, self-test ------------------------------------------------------------------------------------
	def k2():
		tests = os.path.join(h.APPDATA, "tas_tests")
		h.install_appdata_file(os.path.join(tests, "pribolt_edit.ltx"), edit_text)
		h.install_appdata_file(os.path.join(tests, "pribolt_orig.ltx"), script_text)

		def pstep(label, commands):
			return "@log pribolt step %s\n%s@wait_frames 3\n@wait editor edit\ntas_editor_seek 100000\n@wait_frames 3\n@wait editor edit\n" \
				"tas_editor_hash\n@flush\n" % (label, commands)
		body = "tas_editor_dump\ntas_editor_hash\n"
		for tick in SEEK_TICKS:
			body += pstep("seek%d" % tick, "tas_editor_seek %d\n" % tick)
		body += pstep("seek0", "tas_editor_seek 0\n")
		body += pstep("edit", "tas_editor_load_text pribolt_edit.ltx\n")
		body += pstep("putback", "tas_editor_load_text pribolt_orig.ltx\n")
		body += "tas_editor_checkpoints\n" + pstep("reset", "tas_editor_reset\n")
		body += pstep("selftest", "tas_editor_selftest quick\n") + "tas_editor_notices\n@flush\n"
		r, lines = editor_game("k2", script_text, body)
		hs, label = [], "pred"
		for l in lines:
			mm = STEP_LINE.match(l)
			if mm:
				label = mm.group(1)
				continue
			mm = HASH_LINE.match(l)
			if mm:
				hs.append((label, mm.group(2)))
		note("K2 hashes: %s" % " ".join("%s=%s" % x for x in hs))
		first = hs[0][1] if hs else None
		wrong = [x for x in hs if x[0] != "edit" and x[1] != first]
		edit = [x[1] for x in hs if x[0] == "edit"]
		check(first and not wrong and edit and edit[0] != first and len(hs) >= len(SEEK_TICKS) + 5,
			"K2a hashes keep the prediction's %s outside the edit (%s); edit %s" % (first, wrong or "all equal", edit or "-"))
		mism = [l for l in lines if "checkpoint mismatch" in l]
		check(not mism, "K2b checkpoint mismatches: %s" % (mism[:3] or "none"))
		ck = [l for l in lines if l.startswith("[tas_editor] checkpoints count=")]
		note("K2 %s" % (ck[-1] if ck else "no checkpoints line"))
		st = [mm.groups() for mm in (SELFTEST_LINE.match(l) for l in lines) if mm]
		for g in st:
			note("K2 selftest %s %s%s" % g)
		check(bool(st) and all(g[1] == "PASS" for g in st if not g[0].startswith("E1")), "K2c self-test E2-E4 %s" % (
			[g[0] + " " + g[1] for g in st] or "no lines"))

	# ---- k3: the switch 0 -------------------------------------------------------------------------------------------------
	def k3():
		r, lines = editor_game("k3", script_text, "tas_editor_dump\ntas_editor_hash\ntas_editor_notices\n@flush\n", zones="0")
		ns = ec.notices(lines)
		wake = [l for l in lines if l.startswith("[tas_editor] zone bolt")]
		ghosts = [l for l in lines if "zone member" in l and "obj=ghost_" in l]
		marks = [n for n in ns if "thrown bolt" in n[3]]
		note("K3 path %s; anomaly notices %s" % (ec.last_path(lines), [n[0] for n in ns if "anomaly" in n[3]][:5] or "none"))
		check(not wake and not ghosts and not marks, "K3 switch 0: zone bolt lines %d, ghost member lines %d, bolt marks %s" % (
			len(wake), len(ghosts), marks or "none"))

	try:
		for s in steps:
			note("step " + s)
			fn = {"k1": k1, "k2": k2, "k3": k3}.get(s)
			if fn is None:
				check(False, "pri_bolt: unknown step " + s)
				continue
			fn()
	finally:
		clear_installed()
		remove_private(PRIVATE, "tas_startworld_" + KEY)
		for target, path in moved:
			while path in h._added_files:
				h._added_files.remove(path)
			if os.path.exists(path):
				os.remove(path)
			shutil.move(target, path)
		shutil.rmtree(aside, ignore_errors=True)
		try:
			with open(os.path.join(out, "summary.txt"), "w", encoding="utf-8") as f:
				f.write("\n".join(summary) + "\n")
		except OSError:
			pass
	return checks
