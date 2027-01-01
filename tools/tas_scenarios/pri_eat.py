"""Pripyat medkit on the user's route primain1: the editor's prediction of a medkit (and a bandage) against the live run.

Kept scenario of the spec (section 4, T1-T4 and M-bolt).

User report (2026-12-07): primain1 uses a medkit (line 26 of the file, `zone(22.409, ...); yaw(13.982); medkit`), and the
editor's prediction kept the health of before it, so the electra band's limping gate raised a notice the live run never
reaches. The fix (tas_editor_predict_eat 1, the default): the frozen world runs the medkit and bandage keys as live
(CInventory::Eat; the emptied item is a used-up predicted drop; one epoch operation per eat; the electra band moves with
the eat's deltas).

Inputs, only read (copied into the private folders):
	PRI_DIR   folder of pristart.sav and primain1.ltx (default ~/SRMOD-DEVELOPMENT/save_backups/2026-12-06_pri)

Private copies: the script as <APPDATA>/tas_scripts/tas_test_prieat.ltx (byte copy of primain1.ltx: script_type
level_reload, save_name pristart, so the editor boots it through the soft reload boot, tas_sr_tas_test_prieat), the
variants of T4 as further scripts of the same folder, pristart.sav as the private save pristart. The private
<user>_quicksave / _autosave / all / pristart saves are moved aside and put back; the foreign active level scripts of
l10_radar and l11_pripyat are switched off for the run.

Steps (PRIEAT_STEPS, comma list, default e,t2,t3,t4b,t4i), one game each:
	e    T1 and M-bolt: editor session: prediction (trace prieat_pred, notices, path line, the "eat" log line), Verify
	     (pace PRIEAT_VERIFY_PACE, default real; trace prieat_live), close discard.
	     T1a  one "[tas_editor] eat tick=N item=medkit..." line in the prediction, the health after above the health before.
	     T1b  no notice names the medkit (no "medkit at tick N is not run", no "key 'medkit'"); no "eat '...' ... is not
	          predicted" notice.
	     T1c  the prediction equals the live run record for record at least up to the first unvouching notice of the
	          prediction (the whole run when there is none).
	     T1d  the cond lines (tas_event_log: health, power, weight, items, belt, invhash, bag) of the prediction and the live
	          run on every tick from the eat to the first unvouching notice: items, belt, weight, invhash and bag equal;
	          health and power equal within the electra band (the sum of the strike bands logged before that tick, health
	          1.0 and stamina 0.1 per unit of power; 1e-5 without a strike).
	     T1e  no "zone gate" notice after the eat whose band the eat lifted (noted: every zone gate notice and the "zone
	          band eat" lines).
	     M-bolt (measurement): the notices and "zone strike" / "zone projectile" lines of the prediction from the bolt key
	          (line 20) on, and the live run's hits by a zone, noted side by side.
	t2   T2: editor session: the prediction, then seeks (to SEEK_OFFSETS around the eat tick of e, or PRIEAT_EAT_TICK, and
	     to tick 0), each followed by a seek to the end and tas_editor_hash; an edit before the eat (EDIT_FROM -> EDIT_TO,
	     tas_editor_load_text) and its putback; tas_editor_checkpoints; tas_editor_reset; tas_editor_selftest quick.
	     T2a  every hash but the edit's equals the prediction's; the edit's differs.
	     T2b  no "checkpoint mismatch" line; at least one "epoch rule: reboot" line (a restore before the eat reboots).
	     T2c  self-test E2-E4 PASS (E1 noted: it fails on the Pripyat fixtures with the switches off as well, see
	          pri_electra's Z2).
	t3   T3: tas_editor_predict_eat 0: no eat line; the medkit pulse raises its notice ("medkit at tick N is not run")
	     at the eat tick of e (when known); the path hash is noted.
	t4b  T4 bandage: the medkit of line 26 replaced by bandage: an eat line with item=bandage, or, with none and no
	     notice, NOTE that pristart holds no bandage (live does nothing as well).
	t4i  T4 inventory window: line 26 becomes `...; yaw(13.982); inventory` + `medkit` + `inventory`: an eat line, no
	     "key 'medkit' in the inventory window" notice (the window forwards the key to the actor).

Regressions (other scenarios, run separately): pri_electra with PRI2_STEPS=t1,e,z3; pri_reload_boot with PRI_STEPS=e;
reload_prediction (L1) or ignore_item_collision.

Environment: TAS_GAME_ROOT, PRIEAT_OUT (default intermediate/tas_tests/pri_eat: logs, traces, summary.txt), PRIEAT_STEPS,
PRI_DIR, PRIEAT_VERIFY_PACE, PRIEAT_EAT_TICK (the eat tick for t2/t3 without e). Every game runs with -tas_test, the
user's console values (entry_credit.USER_VALUES with tas_stamina_art_regen_true 1, tas_replayer_level_scripts_early 1,
tas_stamina_mapswitch 1, tas_event_log 1), tas_lockstep 0 with tas_lockstep_auto 1.
"""
import os
import re
import shutil
import struct
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import tas_event_compare as evc  # noqa: E402  (tools/tas_event_compare.py)

NAME = "pri_eat"
ORDER = 994

KEY = "tas_test_prieat"
SAVE = "pristart"
PRIVATE = "tas_sr_" + KEY
DEFAULT_STEPS = "e,t2,t3,t4b,t4i"
MEDKIT_LINE = "yaw(13.982); medkit"
BOLT_LINE = "yaw(39.201); bolt"
EDIT_FROM, EDIT_TO = "yaw(-6.461)", "yaw(-6.471)"		# the line before the medkit's: the edit re-predicts through the eat
SEEK_OFFSETS = (-60, -1, 0, 1, 2, 60)
FIELDS = ["tick", "steps", "time", "pos.x", "pos.y", "pos.z", "vel.x", "vel.y", "vel.z", "yaw", "pitch", "mstate",
	"mstate_wishful", "airborne"]

SEC_LINE = re.compile(r"^\[tas_test\] prieat sec (\S+) (begin|end)")
STEP_LINE = re.compile(r"^\[tas_test\] prieat step (\S+)")
EAT_LINE = re.compile(r"^\[tas_editor\] eat tick=(-?\d+) item=(\S+) id=(\d+) health (\S+) -> (\S+) power (\S+) -> (\S+) \(portions left (-?\d+)\)")
HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=([0-9A-F]{8})")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) status=(\S+)")
STRIKE_LINE = re.compile(r"^\[tas_editor\] zone strike tick=(\d+) zone=(\S+) power=(\S+) band=(\S+)\.\.(\S+) feet=(\S+) delivered=(\d)(.*)$")
SELFTEST_LINE = re.compile(r"^\[tas_editor\] selftest (E1b?|E2|E3|E4) (PASS|FAIL)(.*)$")
INTERESTING = ("[tas_replayer]", "[tas] map switch", "[tas_editor] map switch credit", "[tas_test] TIMEOUT", "[tas_test] ERROR",
	"! start ", "! run ", "* Game ", "Loading saved game", "[tas_editor] verify=", "[tas_editor] path ticks=", "[tas_editor] notice",
	"[tas_editor] live judge", "[tas_editor] eat ", "[tas_editor] zone ", "[tas_editor] drop ", "[tas_editor] soft reload boot",
	"[tas_editor] epoch rule")


def hexf(word):
	try:
		return struct.unpack("<f", struct.pack("<I", int(word, 16)))[0]
	except (ValueError, struct.error):
		return None


def run(h, options):
	ec = h.scenario_helper("entry_credit")
	checks = []
	out = os.environ.get("PRIEAT_OUT") or os.path.join(h.OUT_DIR, NAME)
	steps = [s.strip() for s in os.environ.get("PRIEAT_STEPS", DEFAULT_STEPS).split(",") if s.strip()]
	src = os.environ.get("PRI_DIR", os.path.expanduser("~/SRMOD-DEVELOPMENT/save_backups/2026-12-06_pri"))
	pace = os.environ.get("PRIEAT_VERIFY_PACE", "real")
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
		return [(False, "pri_eat: input missing: %s" % ", ".join(missing))]
	script_text = h.read_text(script_src)
	if not re.search(r"^script_type = level_reload\s*$", script_text, re.M) or MEDKIT_LINE not in script_text \
			or EDIT_FROM not in script_text:
		return [(False, "pri_eat: primain1.ltx is not a level_reload script with '%s' and '%s'" % (MEDKIT_LINE, EDIT_FROM))]
	edit_text = script_text.replace(EDIT_FROM, EDIT_TO, 1)
	bandage_text = script_text.replace(MEDKIT_LINE, "yaw(13.982); bandage", 1)
	window_text = script_text.replace(MEDKIT_LINE, "yaw(13.982); inventory\nmedkit\ninventory", 1)

	values = dict(ec.USER_VALUES)
	values.update({"tas_stamina_art_regen_true": "1", "tas_lockstep": "0", "tas_lockstep_auto": "1",
		"tas_replayer_level_scripts_early": "1", "tas_stamina_mapswitch": "1", "tas_event_log": "1"})

	saves = h.saves_dir()
	scripts_dir = os.path.join(h.APPDATA, "tas_scripts")
	h.make_dirs(scripts_dir)
	user = os.environ.get("USERNAME", "").lower()
	quick, auto = user + "_quicksave", user + "_autosave"
	aside = tempfile.mkdtemp(prefix="tas_prieat_aside_")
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
	res = {}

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

	def go(test, text, timeout, eat="1"):
		h.install_test(test, text)
		v = dict(values)
		v["tas_editor_predict_eat"] = eat
		h.write_config(v, test)
		h.EXTRA_FLAGS[:] = ["-tas_test"]
		r = h.run_game(timeout_s=timeout)
		if r.log_copy and os.path.isfile(r.log_copy):
			shutil.copyfile(r.log_copy, os.path.join(out, test + ".log"))
		problem = h.run_problem(r)
		note("%s: %.1f s, problem: %s" % (test, r.seconds, problem or "none"))
		check(not problem, "prieat game %s: %s" % (test, problem or "ended normally"))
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
		return "@log prieat sec %s begin\n%s@log prieat sec %s end\n@flush\n" % (n, body, n)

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

	def eats(lines):
		return [mm.groups() for mm in (EAT_LINE.match(l) for l in lines) if mm]

	def diff_fields(a, b, limit=None):
		ticks = sorted(set(a.rows) | set(b.rows)) if limit is None else range(limit)
		for t in ticks:
			fa, fb = a.rows.get(t), b.rows.get(t)
			if fa == fb:
				continue
			if fa is None or fb is None:
				return t, [("record", "-" if fa is None else "present", "-" if fb is None else "present")]
			return t, [(FIELDS[i] if i < len(FIELDS) else "f%d" % i, fa[i] if i < len(fa) else "-", fb[i] if i < len(fb) else "-")
				for i in range(max(len(fa), len(fb))) if (fa[i] if i < len(fa) else None) != (fb[i] if i < len(fb) else None)]
		return None

	def editor_game(label, text, body, eat="1"):
		"""One editor game on KEY with tas_editor_predict_eat eat; returns (game, lines of section label)."""
		install(text)
		t = "@log prieat test begin\n@timeout 3300\n@wait_menu\n" + sec(label, "tas_editor_open %s\n@wait editor edit\n@flush\n"
			"@wait_ms 2500\n%s" % (KEY, body))
		t += "tas_editor_close discard\n@wait_menu\n@log prieat test end\n@flush\nquit\n"
		r = go("prieat_" + label, t, 3600, eat)
		key_lines(label, r.log_lines)
		clear_installed()
		remove_private(PRIVATE)
		return r, sections(r.log_lines).get(label, [])

	def eat_tick():
		E = res.get("e")
		if E and E.get("eat_tick") is not None:
			return E["eat_tick"]
		v = os.environ.get("PRIEAT_EAT_TICK")
		return int(v) if v else None

	# ---- e: T1 and M-bolt -----------------------------------------------------------------------------------------------
	def e():
		install(script_text)
		pred, live = "prieat_pred", "prieat_live"
		stale(pred, live)
		t = "@log prieat test begin\n@timeout 3300\n@wait_menu\n"
		t += sec("pred", "tas_editor_open %s\n@wait editor edit\n@flush\n@wait_ms 2500\ntas_editor_dump\ntas_editor_hash\n"
			"tas_editor_notices\ntas_editor_export_trace %s\n@flush\n" % (KEY, pred))
		t += sec("live", "tas_editor_verify_pace %s\ntas_editor_verify\n@wait editor live\n@wait editor edit\ntas_editor_dump\n"
			"tas_editor_notices\ntas_editor_export_trace %s live\n@flush\n" % (pace, live))
		t += "tas_editor_close discard\n@wait_menu\n@log prieat test end\n@flush\nquit\n"
		r = go("prieat_e", t, 3600)
		lines = r.log_lines
		secs = sections(lines)
		pl, ll = secs.get("pred", []), secs.get("live", [])
		key_lines("e", lines)
		tp, tl = ec.Trace(keep(pred)), ec.Trace(keep(live))
		pth, ver = ec.last_path(pl), ec.last_verify(ll)
		ns = ec.notices(pl)
		note("e path %s; %s; traces pred %s/%s live %s/%s" % (pth, ver, tp.records, tp.footer, tl.records, tl.footer))
		for n in ns:
			note("e prediction notice tick=%d bits=%s unvouching=%s reason=%s" % n)
		for l in pl:
			if l.startswith("[tas_editor] eat ") or l.startswith("[tas_editor] zone band eat") or l.startswith("[tas_editor] zone gate") \
					or l.startswith("[tas_editor] drop "):
				note("e log: " + l)
		# T1a
		ev = eats(pl)
		tick = int(ev[0][0]) if ev else None
		res["e"] = {"eat_tick": tick, "path": pth}
		check(len(ev) == 1 and ev[0][1].startswith("medkit") and float(ev[0][4]) > float(ev[0][3]),
			"T1a eat line: %s" % ("; ".join(" ".join(g) for g in ev) or "none"))
		# T1b
		bad = [n for n in ns if "medkit" in n[3] or n[3].startswith("eat ") or "eat '" in n[3]]
		check(not bad, "T1b no medkit / eat notice (%s)" % (bad or "none"))
		# T1c
		# The spec's limit is the first not-predicted notice (bit 25, 0x2000000) that is no zone gate notice: on the
		# Pripyat fixtures the scripted-zone notices (bit 5) are unvouching from tick 1 on and say nothing of the eat.
		unv = [n[0] for n in ns if n[2] == "1" and int(n[1], 16) & 0x2000000 and "gate" not in n[3]]
		first_unv = min(unv) if unv else None
		full = ec.first_diff(tp, tl, max(tp.records or 0, tl.records or 0)) if (tp.exists and tl.exists) else "missing"
		note("e first trace difference prediction vs live (whole run): %s" % (full or "none"))
		lim = first_unv if first_unv is not None else max(tp.records or 0, tl.records or 0)
		d = diff_fields(tp, tl, lim) if (tp.exists and tl.exists) else ("missing", [])
		check(d is None and (tp.records or 0) > 0 and (first_unv is None or (tl.records or 0) >= lim),
			"T1c prediction vs live record for record up to %s (first unvouching notice %s): %s" % (lim, first_unv,
				"identical" if d is None else "first difference at %s: %s" % (d[0], "; ".join("%s %s vs %s" % x for x in d[1]))))
		# T1d
		strikes = [mm.groups() for mm in (STRIKE_LINE.match(l) for l in pl) if mm]
		for g in strikes:
			note("e zone strike line: tick=%s zone=%s power=%s band=%s..%s feet=%s delivered=%s%s" % g)
		cf, cl = ec.world_run(pl, "fz"), ec.world_run(ll, "lv")
		lv = dict((x.st, x) for x in cl)
		worst, wrong, seen = (0.0, 0.0), [], 0
		end = first_unv if first_unv is not None else 1 << 30
		for x in cf:
			if tick is None or x.st < tick or x.st >= end:
				continue
			y = lv.get(x.st)
			if y is None:
				continue
			seen += 1
			spread = sum(float(g[4]) - float(g[3]) for g in strikes if int(g[0]) <= x.st)
			tol_h, tol_p = (spread * 1.0 + 1e-5, spread * 0.1 + 1e-5) if spread > 0 else (1e-5, 1e-5)
			for f in ("items", "belt", "weight", "invhash", "bag"):
				if x.field(f) != y.field(f):
					wrong.append("st=%d %s %s vs %s" % (x.st, f, x.field(f), y.field(f)))
			dh = abs(float(x.field("health")) - float(y.field("health")))
			dp = abs(float(x.field("power")) - float(y.field("power")))
			worst = (max(worst[0], dh), max(worst[1], dp))
			if dh > tol_h or dp > tol_p:
				wrong.append("st=%d health %s vs %s power %s vs %s (tolerance %.6f / %.6f)" % (x.st, x.field("health"), y.field("health"),
					x.field("power"), y.field("power"), tol_h, tol_p))
		check(tick is not None and seen > 0 and not wrong, "T1d cond from the eat (tick %s) to %s: %d ticks compared, largest |dhealth| %.7f |dpower| %.7f; %s"
			% (tick, first_unv, seen, worst[0], worst[1], "; ".join(wrong[:5]) or "equal within the band"))
		for t in ((tick - 1, tick, tick + 1, tick + 2) if tick is not None else ()):
			a = [x for x in cf if x.st == t]
			b = lv.get(t)
			note("e cond st=%d pred %s | live %s" % (t, a[0].line if a else "-", b.line if b else "-"))
		# T1e
		# A gate notice is the eat's concern only when no predicted strike lies between the eat and it (then the eat's band
		# shift should have decided it) and it comes before the first not-predicted notice; a later one is noted (M-bolt).
		gates = [n for n in ns if "gate" in n[3]]
		struck = lambda n: any(tick < int(g[0]) <= n[0] for g in strikes)
		after = [n for n in gates if tick is not None and n[0] > tick and (first_unv is None or n[0] < first_unv) and not struck(n)]
		note("T1e zone gate notices: %s" % (gates or "none"))
		for n in gates:
			note("T1e gate notice tick %d: strikes after the eat before it: %s; after the first not-predicted notice %s: %s" % (n[0],
				[g[0] for g in strikes if tick is not None and tick < int(g[0]) <= n[0]], first_unv, first_unv is not None and n[0] >= first_unv))
		check(not after, "T1e no zone gate notice the eat should have decided (%s)" % (after or "none"))
		# M-bolt
		bolt = [n for n in ns if "zonebolt" in n[3] or "projectile" in n[3] or "anomaly" in n[3]]
		note("M-bolt prediction notices: %s" % (bolt or "none"))
		for l in pl:
			if l.startswith("[tas_editor] zone projectile"):
				note("M-bolt " + l)
		hits = sorted(set((x.st, x.field("by")) for x in ec.world_run(ll, "lv", kinds=("hit",))))
		note("M-bolt live hits: %s" % (hits or "none"))
		note("M-bolt prediction strikes: %s" % ([(g[0], g[1], g[2], g[6]) for g in strikes] or "none"))
		check(ver is not None, "T1 Verify line: %s" % ver)
		mv = re.search(r"verify_tick=(\d+)", ver or "")
		res["e"].update({"verify_tick": int(mv.group(1)) if mv else None, "first_unv": first_unv})
		clear_installed()
		remove_private(PRIVATE)

	# ---- t2: T2 seeks, edit, self-test ----------------------------------------------------------------------------------
	def t2():
		tick = eat_tick()
		if tick is None:
			check(False, "T2: no eat tick (run e first or set PRIEAT_EAT_TICK)")
			return
		tests = os.path.join(h.APPDATA, "tas_tests")
		h.install_appdata_file(os.path.join(tests, "prieat_edit.ltx"), edit_text)
		h.install_appdata_file(os.path.join(tests, "prieat_orig.ltx"), script_text)

		def pstep(label, commands):
			return "@log prieat step %s\n%s@wait_frames 3\n@wait editor edit\ntas_editor_seek 100000\n@wait_frames 3\n@wait editor edit\n" \
				"tas_editor_hash\n@flush\n" % (label, commands)
		body = "tas_editor_dump\ntas_editor_hash\n"
		for off in SEEK_OFFSETS:
			body += pstep("seek%+d" % off, "tas_editor_seek %d\n" % max(0, tick + off))
		body += pstep("seek0", "tas_editor_seek 0\n")
		body += pstep("edit", "tas_editor_load_text prieat_edit.ltx\n")
		body += pstep("putback", "tas_editor_load_text prieat_orig.ltx\n")
		body += "tas_editor_checkpoints\n" + pstep("reset", "tas_editor_reset\n")
		body += pstep("selftest", "tas_editor_selftest quick\n") + "tas_editor_notices\n@flush\n"
		r, lines = editor_game("t2", script_text, body)
		hs, label = [], "pred"
		for l in lines:
			mm = STEP_LINE.match(l)
			if mm:
				label = mm.group(1)
				continue
			mm = HASH_LINE.match(l)
			if mm:
				hs.append((label, mm.group(2)))
		note("T2 hashes: %s" % " ".join("%s=%s" % x for x in hs))
		first = hs[0][1] if hs else None
		wrong = [x for x in hs if x[0] != "edit" and x[1] != first]
		edit = [x[1] for x in hs if x[0] == "edit"]
		check(first and not wrong and edit and edit[0] != first and len(hs) >= len(SEEK_OFFSETS) + 5,
			"T2a hashes keep the prediction's %s outside the edit (%s); edit %s" % (first, wrong or "all equal", edit or "-"))
		mism = [l for l in lines if "checkpoint mismatch" in l]
		reboots = [l for l in lines if "epoch rule: reboot" in l]
		check(not mism and reboots, "T2b checkpoint mismatches: %s; epoch reboots: %d" % (mism[:3] or "none", len(reboots)))
		ck = [l for l in lines if l.startswith("[tas_editor] checkpoints count=")]
		note("T2 %s" % (ck[-1] if ck else "no checkpoints line"))
		st = [mm.groups() for mm in (SELFTEST_LINE.match(l) for l in lines) if mm]
		for g in st:
			note("T2 selftest %s %s%s" % g)
		# E4 (the fast live run against the prediction) differs where e's Verify differs; on primain1 that is after the
		# first not-predicted notice (the bolt's ghost cannot wake the electras, design 2026-12-06 A9): accepted then.
		E = res.get("e") or {}
		vt, fu = E.get("verify_tick"), E.get("first_unv")
		e4_known = lambda g: g[0] == "E4" and vt is not None and fu is not None and vt > fu and ("tick %d " % vt) in (g[2] + " ")
		for g in st:
			if g[1] == "FAIL" and e4_known(g):
				note("T2c E4 differs at e's Verify tick %d, after the first not-predicted notice %d: accepted" % (vt, fu))
		check(bool(st) and all(g[1] == "PASS" or e4_known(g) for g in st if not g[0].startswith("E1")), "T2c self-test E2-E4 %s" % (
			[g[0] + " " + g[1] for g in st] or "no lines"))

	# ---- t3: the switch 0 -----------------------------------------------------------------------------------------------
	def t3():
		r, lines = editor_game("t3", script_text, "tas_editor_dump\ntas_editor_hash\ntas_editor_notices\n@flush\n", eat="0")
		ns = ec.notices(lines)
		tick = eat_tick()
		med = [n for n in ns if "medkit" in n[3]]
		note("T3 path %s; medkit notices %s" % (ec.last_path(lines), med or "none"))
		check(not eats(lines) and med and (tick is None or any(abs(n[0] - tick) <= 1 for n in med)),
			"T3 switch 0: no eat line (%d), medkit notice %s at the eat tick %s" % (len(eats(lines)), med[:1] or "none", tick))

	# ---- t4: bandage, inventory window ----------------------------------------------------------------------------------
	def t4b():
		r, lines = editor_game("t4b", bandage_text, "tas_editor_dump\ntas_editor_notices\n@flush\n")
		ev, ns = eats(lines), ec.notices(lines)
		bad = [n for n in ns if "bandage" in n[3]]
		note("T4b eat lines %s; bandage notices %s" % (ev or "none", bad or "none"))
		if not ev and not bad:
			note("T4b: no eat line and no notice: pristart holds no bandage (live does nothing as well)")
		check(not bad and (not ev or ev[0][1] == "bandage"), "T4b bandage: eat %s, notices %s" % (
			" ".join(ev[0]) if ev else "none (no bandage)", bad or "none"))

	def t4i():
		r, lines = editor_game("t4i", window_text, "tas_editor_dump\ntas_editor_notices\n@flush\n")
		ev, ns = eats(lines), ec.notices(lines)
		bad = [n for n in ns if "medkit" in n[3]]
		for n in ns:
			note("T4i notice tick=%d bits=%s unvouching=%s reason=%s" % n)
		check(len(ev) == 1 and ev[0][1].startswith("medkit") and not bad, "T4i medkit in the inventory window: eat %s, medkit notices %s" % (
			" ".join(ev[0]) if ev else "none", bad or "none"))

	try:
		for s in steps:
			note("step " + s)
			fn = {"e": e, "t2": t2, "t3": t3, "t4b": t4b, "t4i": t4i}.get(s)
			if fn is None:
				check(False, "pri_eat: unknown step " + s)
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
