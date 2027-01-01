"""Pripyat level_reload boots: the editor's soft reload boot against the certified true run of a real arrival.

Kept scenario of the spec (section 4, P1-P5).

User report (2026-12-06): the Pripyat route primain (script_type level_reload, save_name pristart, the user's fresh
Radar->Pripyat level-change autosave renamed) busts when the true run arrives through the changer (certified: soft
reload, the cells start on the quickloaded live world) and the editor predicted the world of a load without that reload.
The fix: an editor session on a level_reload project whose save is a raw level-change autosave boots through the same
soft reload (tas_sr_<key>, armed at the early point, written at the first live save point, then loaded).

Inputs, only read (copied into the private folders):
	PRI_DIR   folder of pristart.sav, primain.ltx and prepripos.sav (+ .dds)
	          (default ~/SRMOD-DEVELOPMENT/save_backups/2026-12-06_pri)
	PRI_OLD   folder of the pre-fix evidence (pri_c.txt, pri_e_pred.txt, pri_e3_pred.txt of playtest 1), optional:
	          the true run C is proven unchanged against its pri_c.txt, E3 against its pri_e3_pred.txt, and the new E's
	          first difference against the old prediction is named.

Private copies: the script as <APPDATA>/tas_scripts/tas_test_pri.ltx (byte copy of primain.ltx, save_name pristart),
pristart.sav as the private save pristart, prepripos as tas_test_pribase. The private <user>_quicksave / _autosave / all
saves are moved aside for the invocation and put back; the foreign active level scripts of l10_radar and l11_pripyat are
switched off for the run (hide_level_scripts). The private soft save is tas_sr_tas_test_pri.

Steps (PRI_STEPS, comma list, default c,e,e3,c5), one game each:
	c    certified true run through a real arrival: menu load of prepripos (Radar), PRI_REGEN_MS (default 30000) standing,
	     tas_replayer_exec "levelchange(1);waitPH(30000);" and @move_to the exit_to_pripyat_01 changer; change_level
	     writes <user>_autosave, Pripyat loads from it, tas_test_pri autostarts certified, soft reload (trace pri_c). The
	     route busts in that world (stall at a zone wait): a TIMEOUT at @wait_script_actor is expected (NOTE), not a FAIL.
	     Its arrival autosave and soft quicksave are kept (PRI_OUT/saves/c_autosave.sav, c_quicksave.sav).
	     C0  the true run's soft reload lines are there; its trace equals PRI_OLD/pri_c.txt over the common records.
	e    editor session on tas_test_pri (pristart): open, prediction, Verify (real pace), reboots (seek end, seek 50, seek
	     1300, an edit at tick 0 and its putback, Reset), Save (the keys c5 uses), close discard.
	     P1a  the open line "soft reload boot: project save pristart is a level-change autosave -> reload", once.
	     P1b  order: open, load pristart.sav, "armed at the early point", "live save tas_sr_tas_test_pri written",
	          load tas_sr_tas_test_pri.sav, "tas_sr_tas_test_pri reloaded, the takeover follows", "start world captured";
	          armed / written / reloaded once each in the whole game; no failure line ("go on without the reload").
	     P1c  the map-switch credit: exactly one "[tas] map switch:" line, at the load of pristart (before the written line).
	     P1d  the prediction equals the certified true run C record for record over the prediction's records (C runs on
	          until the timeout at the stall); the reject warp at tick 71 is in both.
	     P1e  the prediction equals E3's record for record.
	     P1f  Verify's line and its live trace equal to the prediction.
	     P2a  every load after the first takeover (verify, seeks, edit, Reset) is of tas_sr_tas_test_pri.sav, at least one.
	     P2b  path hash after each reboot step (not the edit) equals the first prediction's.
	     P4a  "soft reload boot: the live save tas_sr_tas_test_pri was deleted" and "soft reload boot: the engine's
	          last-save record is ... again" at the session's end.
	     P4b  no tas_sr_ file in the private saves folder after the close and after the game; the private save existed
	          while the session was open (copied at the grab mark to PRI_OUT/saves).
	e3   editor prediction (no Verify) on c's quicksave as project save (tas_test_pri3: primain with save_name
	     tas_test_priquick, no [editor] section).
	     P3a  the open line says "is not a level-change autosave -> no reload"; no armed / written line; no load of tas_sr_.
	     P3b  the prediction equals PRI_OLD/pri_e3_pred.txt (the pre-fix E3) record for record.
	c5   c again with the script text of e's Save (start keys written by the fixed editor).
	     P5   its start check prints no "! start world differs" line; the actor/env lines are NOTEs (residue).
	Measurement steps of playtest 1, still available: u, u2 (menu load of pristart), c2 (menu load of c's autosave),
	c3 (menu load of c's quicksave).

Environment: TAS_GAME_ROOT, PRI_OUT (default intermediate/tas_tests/pri_reload_boot: logs, traces, saves, summary.txt),
PRI_STEPS, PRI_DIR, PRI_OLD, PRI_REGEN_MS, PRI_RUN_TIMEOUT (seconds a true run may take after its start, default 150).
Every game runs with -tas_test and the user's console values (entry_credit.USER_VALUES with tas_stamina_art_regen_true 1:
the project's start_env), tas_lockstep 0 with tas_lockstep_auto 1.
"""
import os
import re
import shutil
import struct
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import sav_probe  # noqa: E402,F401  (tools/sav_probe.py)
import tas_event_compare as evc  # noqa: E402  (tools/tas_event_compare.py)

NAME = "pri_reload_boot"
ORDER = 992

KEY = "tas_test_pri"
SAVE = "pristart"
BASE = "tas_test_pribase"
PRIVATE = "tas_sr_" + KEY
CHANGER = "382.296 -32.787 162.178"		# exit_to_pripyat_01 on l10_radar (prepripos.sav), half a metre above its point
DEFAULT_STEPS = "c,e,e3,c5"
EDIT_FROM, EDIT_TO = "yaw(180);pitch(21);", "yaw(180);pitch(22);"
WARP_TICK = 71
FIELDS = ["tick", "steps", "time", "pos.x", "pos.y", "pos.z", "vel.x", "vel.y", "vel.z", "yaw", "pitch", "mstate",
	"mstate_wishful", "airborne"]

SEC_LINE = re.compile(r"^\[tas_test\] pri sec (\S+) (begin|end)")
STEP_LINE = re.compile(r"^\[tas_test\] pri step (\S+)")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) status=(\S+)")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
ACTOR_LINE = re.compile(r"^\[tas_test\] actor tick=(\d+) pos=(\S+) (\S+) (\S+) health=(\S+) power=(\S+)")
LOAD_LINE = re.compile(r'^Loading saved game "([^"]+)"')
OPEN_LINE = re.compile(r"^\[tas_editor\] open (\S+) save=(\S+)")
SR_ANY = "[tas_editor] soft reload boot:"
SR_PROBE = re.compile(r"^\[tas_editor\] soft reload boot: project save (\S+) (is|is not) a level-change autosave -> (reload|no reload)\s*$")
SR_ARMED = re.compile(r"^\[tas_editor\] soft reload boot: armed at the early point, precache (\d+); the save follows the first live scheduler pass")
SR_WRITTEN = re.compile(r"^\[tas_editor\] soft reload boot: live save (\S+) written \((\d+) objects\) at tick (\d+) precache (\d+)")
SR_RELOADED = re.compile(r"^\[tas_editor\] soft reload boot: (\S+) reloaded, the takeover follows")
SR_FAILED = "go on without the reload"
SR_DELETED = "[tas_editor] soft reload boot: the live save %s was deleted" % PRIVATE
SR_RECORD = "[tas_editor] soft reload boot: the engine's last-save record is "
HR_ANY = "[tas_editor] hard reload boot:"
CAPTURE_LINE = "[tas_editor] start world captured:"
CREDIT_ANY = "[tas] map switch:"
TRUE_RELOAD = "[tas_replayer] level_reload: quicksave and quickload before"
TRUE_RELOADED = "[tas_replayer] level_reload: reloaded, the cells start"
START_WORLD_DIFF = "! start world differs"
START_ANY = re.compile(r"^(! start (world|actor|env) differs|\[tas_replayer\] start check(?! object)(?! hud)|\[tas_replayer\] start check hud)")
SAVE_ROW = re.compile(r"^\[tas_editor\] save name=(\S+) valid=")
KEY_LINE = re.compile(r"^\s*(start_world|start_actor|start_env|start_hash|run_hash)\s*=\s*(.*?)\s*$")
INTERESTING = ("[tas_replayer]", "[tas] map switch", "[tas_editor] map switch credit", "[tas_editor] hard reload boot",
	SR_ANY, "[tas_test] TIMEOUT", "[tas_test] ERROR", "! start ", "! run ", "* Game ", "Loading saved game",
	"[tas_editor] verify=", "[tas_editor] path ticks=", "[tas_editor] notice", "[tas_test] actor", CAPTURE_LINE)
NOISY = ("[tas_replayer] start check object", "[tas_replayer] start check hud")


def hexf(word):
	try:
		return struct.unpack("<f", struct.pack("<I", int(word, 16)))[0]
	except (ValueError, struct.error):
		return None


def index_of(lines, pred, start=0):
	for i in range(start, len(lines)):
		if pred(lines[i]):
			return i
	return -1


def loads(lines):
	return [(i, m.group(1)) for i, m in ((i, LOAD_LINE.match(l)) for i, l in enumerate(lines)) if m]


def hash_steps(lines):
	out, label = [], None
	for l in lines:
		m = STEP_LINE.match(l)
		if m:
			label = m.group(1)
			continue
		p = PATH_LINE.match(l)
		if p and label is not None:
			out.append((label, p.group(2)))
			label = None
	return out


def run(h, options):
	ec = h.scenario_helper("entry_credit")
	checks = []
	out = os.environ.get("PRI_OUT") or os.path.join(h.OUT_DIR, NAME)
	steps = [s.strip() for s in os.environ.get("PRI_STEPS", DEFAULT_STEPS).split(",") if s.strip()]
	src = os.environ.get("PRI_DIR", os.path.expanduser("~/SRMOD-DEVELOPMENT/save_backups/2026-12-06_pri"))
	old = os.environ.get("PRI_OLD", "")
	regen_ms = int(os.environ.get("PRI_REGEN_MS", "30000"))
	run_timeout = int(os.environ.get("PRI_RUN_TIMEOUT", "150"))
	os.makedirs(out, exist_ok=True)
	kept_saves = os.path.join(out, "saves")
	os.makedirs(kept_saves, exist_ok=True)
	summary = []

	def note(t):
		summary.append("NOTE " + t)
		print("NOTE " + t, flush=True)

	def check(ok, text):
		checks.append((bool(ok), text))
		summary.append(("PASS " if ok else "FAIL ") + text)
		print(("PASS " if ok else "FAIL ") + text, flush=True)

	script_src = os.path.join(src, "primain.ltx")
	inputs = [script_src, os.path.join(src, SAVE + ".sav"), os.path.join(src, "prepripos.sav")]
	missing = [p for p in inputs if not os.path.isfile(p)]
	if missing:
		return [(False, "pri_reload_boot: input missing: %s" % ", ".join(missing))]
	script_text = h.read_text(script_src)
	if not re.search(r"^script_type = level_reload\s*$", script_text, re.M) or not re.search(r"^save_name = %s\s*$" % SAVE, script_text, re.M) \
			or EDIT_FROM not in script_text:
		return [(False, "pri_reload_boot: primain.ltx is not a level_reload script on save %s with %s" % (SAVE, EDIT_FROM))]
	edit_text = script_text.replace(EDIT_FROM, EDIT_TO, 1)
	m = re.search(r"^run_hash = (\S+) (\d+)", script_text, re.M)
	verified = (m.group(1), int(m.group(2))) if m else (None, None)
	for name in ("pristart", "prepripos"):
		p, e = ec.actor_power(os.path.join(src, name + ".sav"))
		note("save power %s: %s" % (name, ("%.7f" % p) if p is not None else e))
	note("script run_hash %s finish %s" % verified)

	values = dict(ec.USER_VALUES)
	values.update({"tas_stamina_art_regen_true": "1", "tas_lockstep": "0", "tas_lockstep_auto": "1"})

	saves = h.saves_dir()
	scripts_dir = os.path.join(h.APPDATA, "tas_scripts")
	h.make_dirs(scripts_dir)
	user = os.environ.get("USERNAME", "").lower()
	quick, auto = user + "_quicksave", user + "_autosave"
	aside = tempfile.mkdtemp(prefix="tas_pri_aside_")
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
	state = {"saved_text": None}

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

	def private_files():
		if not os.path.isdir(saves):
			return []
		return sorted(n for n in os.listdir(saves) if n.lower().startswith("tas_sr_"))

	def clear_installed():
		for p in installed:
			if os.path.exists(p):
				os.remove(p)
		del installed[:]

	def install_common(text=None):
		clear_installed()
		h.install_appdata_script(KEY + ".ltx", text or script_text)
		installed.append(os.path.join(scripts_dir, KEY + ".ltx"))

	def install_save(src_path, name):
		base = os.path.splitext(src_path)[0]
		for ext in (".sav", ".dds"):
			s = base + ext
			if os.path.isfile(s):
				add_file(s, os.path.join(saves, name + ext))

	def go(test, text, timeout, on_line=None, stuck_ok=False):
		h.install_test(test, text)
		h.write_config(values, test)
		h.EXTRA_FLAGS[:] = ["-tas_test"]
		r = h.run_game(timeout_s=timeout, on_line=on_line)
		if r.log_copy and os.path.isfile(r.log_copy):
			shutil.copyfile(r.log_copy, os.path.join(out, test + ".log"))
		problem = h.run_problem(r)
		note("%s: %.1f s, problem: %s" % (test, r.seconds, problem or "none"))
		# The route busts in the reloaded world (it stalls at a zone wait): the true run's wait for the script's end runs out.
		expected = stuck_ok and problem.startswith("[tas_test] TIMEOUT") and "@wait_script_actor" in problem
		if expected:
			note("%s: the stall at the route's zone wait is expected (the reloaded world busts the route)" % test)
		check(not problem or expected, "pri game %s: %s" % (test, problem or "ended normally"))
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
		return "@log pri sec %s begin\n%s@log pri sec %s end\n@flush\n" % (n, body, n)

	def pstep(label, commands):
		return "@log pri step %s\n%s@wait editor edit\ntas_editor_dump\n@flush\n" % (label, commands)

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
		got = [l for l in lines if any(l.startswith(p) for p in INTERESTING) and not any(l.startswith(p) for p in NOISY)]
		with open(os.path.join(out, "%s_keylines.txt" % label), "w", encoding="utf-8") as f:
			f.write("\n".join(got) + "\n")
		for l in got:
			if not l.startswith("[tas_test] actor") and not l.startswith("[tas_editor] notice") and not l.startswith("! start world"):
				note("%s log: %s" % (label, l[:400]))
		return got

	def actor_lines(label, lines):
		for l in lines:
			mm = ACTOR_LINE.match(l)
			if mm:
				note("%s actor tick=%s pos=(%.3f %.3f %.3f) health=%.7f power=%.7f" % ((label, mm.group(1)) + tuple(hexf(mm.group(i)) for i in range(2, 7))))

	def end_of(lines):
		fin = [l for l in lines if l.startswith("[tas_replayer] script finished")]
		stop = [l for l in lines if l.startswith("[tas_replayer] script stopped")]
		to = [l for l in lines if l.startswith("[tas_test] TIMEOUT")]
		return "finished" if fin and not to else ("TIMEOUT (stuck): %s" % to[0] if to else ("stopped: %s" % stop[0] if stop else "no end line"))

	def diff_fields(a, b, limit=None):
		"""(tick, [(field, a, b)]) of the first record that differs, else None; up to limit (default: every tick of both)."""
		ticks = sorted(set(a.rows) | set(b.rows)) if limit is None else range(limit)
		for t in ticks:
			fa, fb = a.rows.get(t), b.rows.get(t)
			if fa == fb:
				continue
			if fa is None or fb is None:
				return t, [("record", "-" if fa is None else "present", "-" if fb is None else "present")]
			dif = [(FIELDS[i] if i < len(FIELDS) else "f%d" % i, fa[i] if i < len(fa) else "-", fb[i] if i < len(fb) else "-")
				for i in range(max(len(fa), len(fb))) if (fa[i] if i < len(fa) else None) != (fb[i] if i < len(fb) else None)]
			return t, dif
		return None

	def compare(label_a, ta, label_b, tb, limit=None, lines_a=None, tag_a=None, lines_b=None, tag_b=None):
		"""None when equal (over limit records, default all), else a text; writes a diff table."""
		if not (ta and ta.exists and tb and tb.exists):
			t = "a trace is missing (%s %s, %s %s)" % (label_a, bool(ta and ta.exists), label_b, bool(tb and tb.exists))
			note("compare %s vs %s: %s" % (label_a, label_b, t))
			return t
		d = diff_fields(ta, tb, limit)
		span = ("over %d records" % limit) if limit is not None else "over all records"
		if d is None:
			note("compare %s vs %s: traces identical %s (%s / %s records)" % (label_a, label_b, span, ta.records, tb.records))
			text = None
		else:
			text = "records %s / %s; first difference at tick %d: %s" % (ta.records, tb.records, d[0],
				"; ".join("%s %s vs %s" % x for x in d[1]))
			note("compare %s vs %s (%s): %s" % (label_a, label_b, span, text))
			with open(os.path.join(out, "diff_%s_%s.txt" % (label_a, label_b)), "w", encoding="utf-8") as f:
				for t in range(max(0, d[0] - 3), min(max(ta.records, tb.records), d[0] + 40)):
					f.write("%s %s\n%s %s\n" % (label_a, " ".join(ta.rows.get(t, ["-"])), label_b, " ".join(tb.rows.get(t, ["-"]))))
		if lines_a is not None and lines_b is not None:
			ca, cb = ec.world_run(lines_a, tag_a), ec.world_run(lines_b, tag_b)
			dc = evc.compare_events(ca, cb)
			note("cond %s vs %s (%d / %d lines): %s" % (label_a, label_b, len(ca), len(cb), dc[1].replace("\n", " |") if dc else "equal"))
		return text

	def old_trace(name):
		p = os.path.join(old, name) if old else ""
		return ec.Trace(p) if p and os.path.isfile(p) else None

	# ---- e: the editor session (P1, P2, P4, the Save for P5) ----------------------------------------------------------
	def e():
		install_common()
		install_save(os.path.join(src, SAVE + ".sav"), SAVE)
		remove_private(PRIVATE)
		tests = os.path.join(h.APPDATA, "tas_tests")
		h.install_appdata_file(os.path.join(tests, "pri_edit.ltx"), edit_text)
		h.install_appdata_file(os.path.join(tests, "pri_orig.ltx"), script_text)
		for ext in (".sav", ".dds"):
			p = os.path.join(kept_saves, PRIVATE + ext)
			if os.path.isfile(p):
				os.remove(p)
		pred, live = "pri_e_pred", "pri_e_live"
		stale(pred, live)
		t = "@log pri test begin\n@timeout 3300\n@wait_menu\n"
		t += sec("pred", "tas_editor_open %s\n@wait editor edit\n@log pri grab\n@flush\n@wait_ms 2500\ntas_editor_saves\n"
			"tas_editor_dump\ntas_editor_hash\ntas_editor_notices\ntas_editor_export_trace %s\n@flush\n" % (KEY, pred))
		t += sec("live", "tas_editor_verify_pace real\ntas_editor_verify\n@wait editor live\n@wait editor edit\ntas_editor_dump\n"
			"tas_editor_notices\ntas_editor_export_trace %s live\n@flush\n" % live)
		p2 = pstep("end1", "tas_editor_seek 100000\n") + pstep("seek50", "tas_editor_seek 50\n") \
			+ pstep("seek1300", "tas_editor_seek 1300\n") + pstep("end2", "tas_editor_seek 100000\n") \
			+ pstep("edit", "tas_editor_load_text pri_edit.ltx\n@wait_frames 3\n@wait editor edit\ntas_editor_seek 100000\n") \
			+ pstep("putback", "tas_editor_load_text pri_orig.ltx\n@wait_frames 3\n@wait editor edit\ntas_editor_seek 100000\n") \
			+ pstep("reset", "tas_editor_reset\n@wait_frames 3\n@wait editor edit\ntas_editor_seek 100000\n")
		t += sec("p2", p2)
		t += sec("save", "tas_editor_save\n@wait_ms 1500\n@wait editor edit\ntas_editor_dump\n")
		t += sec("close", "@log pri close sent\ntas_editor_close discard\n@wait_menu\n@wait_frames 10\n@log pri after close\n"
			"@flush\n@wait_ms 2500\ntas_editor_saves\n@flush\n")     # the wait: the harness polls the log and acts on the mark
		t += "@log pri test end\n@flush\nquit\n"
		seen = {"grab": None, "after_close": None}

		def grab():
			seen["grab"] = private_files()
			for ext in (".sav", ".dds"):
				p = os.path.join(saves, PRIVATE + ext)
				if os.path.isfile(p):
					shutil.copyfile(p, os.path.join(kept_saves, PRIVATE + ext))

		def after_close():
			seen["after_close"] = private_files()
		r = go("pri_e", t, 3600, on_line={"[tas_test] pri grab": grab, "[tas_test] pri after close": after_close})
		after_game = private_files()
		lines = r.log_lines
		secs = sections(lines)
		pl, ll, l2, lc = secs.get("pred", []), secs.get("live", []), secs.get("p2", []), secs.get("close", [])
		key_lines("e", lines)
		for l in lines:
			if l.startswith(SR_ANY) or l.startswith(HR_ANY):
				note("e boot: " + l)
		saved_path = os.path.join(scripts_dir, KEY + ".ltx")
		saved = h.read_text(saved_path) if os.path.isfile(saved_path) else ""
		if saved:
			shutil.copyfile(saved_path, os.path.join(out, "script_e_saved.ltx"))
		keys = dict(mm.groups() for mm in (KEY_LINE.match(x) for x in saved.splitlines()) if mm)
		if keys.get("start_world") and saved != script_text:
			state["saved_text"] = saved
		note("e Save keys: " + (" ".join("%s=%s" % (k, v.replace(" ", "_")) for k, v in sorted(keys.items())) or "none"))
		tp, tl = ec.Trace(keep(pred)), ec.Trace(keep(live))
		pth = ec.last_path(pl)
		ver = ec.last_verify(ll)
		note("e path %s; %s; traces pred %s/%s live %s/%s" % (pth, ver, tp.records, tp.footer, tl.records, tl.footer))
		res["e"] = {"tp": tp, "tl": tl, "pred": pl, "live": ll, "path": pth, "verify": ver}
		check(tp.exists and tp.records, "E prediction trace written (%s records)" % tp.records)

		# P1a
		probes = [mm for mm in (SR_PROBE.match(l) for l in lines) if mm]
		check(len(probes) == 1 and probes[0].groups() == (SAVE, "is", "reload"),
			"P1a open line: %s" % ("; ".join(mm.group(0) for mm in probes) or "none"))
		# P1b
		ld = loads(pl)
		i_open = index_of(pl, lambda l: OPEN_LINE.match(l) is not None)
		i_probe = index_of(pl, lambda l: SR_PROBE.match(l) is not None)
		i_first = ld[0][0] if ld and ld[0][1] == SAVE + ".sav" else -1
		i_armed = index_of(pl, lambda l: SR_ARMED.match(l) is not None)
		i_written = index_of(pl, lambda l: SR_WRITTEN.match(l) is not None)
		i_sr = next((i for i, n in ld if n == PRIVATE + ".sav"), -1)
		i_rel = index_of(pl, lambda l: SR_RELOADED.match(l) is not None)
		i_cap = index_of(pl, lambda l: l.startswith(CAPTURE_LINE))
		armed = [l for l in lines if SR_ARMED.match(l)]
		written = [mm for mm in (SR_WRITTEN.match(l) for l in lines) if mm]
		reloaded = [mm for mm in (SR_RELOADED.match(l) for l in lines) if mm]
		failed = [l for l in lines if l.startswith(SR_ANY) and SR_FAILED in l]
		order = [("open", i_open), ("load %s.sav" % SAVE, i_first), ("armed", i_armed), ("written", i_written),
			("load %s.sav" % PRIVATE, i_sr), ("reloaded", i_rel), ("start world captured", i_cap)]
		ok = all(i >= 0 for _, i in order) and i_probe >= 0 and i_probe < i_first \
			and all(order[k][1] < order[k + 1][1] for k in range(len(order) - 1)) \
			and len(armed) == 1 and len(written) == 1 and written[0].group(1) == PRIVATE and len(reloaded) == 1 \
			and reloaded[0].group(1) == PRIVATE and not failed
		check(ok, "P1b boot order %s (probe@%d); armed %d, written %d (%s), reloaded %d in the game; loads in pred %s; failure lines: %s"
			% (" < ".join("%s@%d" % x for x in order), i_probe, len(armed), len(written),
				written[0].group(0)[len(SR_ANY):].strip() if written else "-", len(reloaded), [n for _, n in ld], failed or "none"))
		# P1c
		cr = [(i, l) for i, l in enumerate(lines) if l.startswith(CREDIT_ANY)]
		i_wr_all = index_of(lines, lambda l: SR_WRITTEN.match(l) is not None)
		check(len(cr) == 1 and (i_wr_all < 0 or cr[0][0] < i_wr_all) and "editor boot of a level-change autosave" in cr[0][1],
			"P1c map-switch credit lines: %d (%s)" % (len(cr), "; ".join(l for _, l in cr) or "none"))
		# P1f
		# The prediction stalls at the route's zone wait (PREDICTED_TO): the live run goes on past its end, so the two are
		# compared over the prediction's records and the live run must hold at least as many.
		vok = bool(ver) and "verify=VERIFIED" in ver
		lim = tp.records or 0
		dl = compare("pred", tp, "live", tl, lim, pl, "fz", ll, "lv")
		check(vok and dl is None and lim > 0 and (tl.records or 0) >= lim, "P1f %s; live (%s records) vs prediction over its %d records: %s"
			% (ver or "no verify line", tl.records, lim, dl or "identical"))
		# P2a
		cap_all = index_of(lines, lambda l: l.startswith(CAPTURE_LINE))
		close_at = index_of(lines, lambda l: l.startswith("[tas_test] pri close sent"))
		later = [n for i, n in loads(lines) if cap_all >= 0 and i > cap_all and (close_at < 0 or i < close_at)]
		bad = [n for n in later if n != PRIVATE + ".sav"]
		check(later and not bad and len(written) == 1 and len(armed) == 1,
			"P2a loads after the takeover: %d, not %s.sav: %s; armed lines %d, written lines %d"
			% (len(later), PRIVATE, sorted(set(bad)) or "none", len(armed), len(written)))
		# P2b
		hs = hash_steps(l2)
		first_hash = pth[1] if pth else None
		labels = [lb for lb, _ in hs]
		wrong = [(lb, hv) for lb, hv in hs if lb != "edit" and hv != first_hash]
		edit_hash = [hv for lb, hv in hs if lb == "edit"]
		ok = first_hash and not wrong and all(x in labels for x in ("end1", "seek50", "seek1300", "end2", "putback", "reset"))
		reboots = [l for l in l2 if "epoch rule: reboot" in l]
		check(ok, "P2b path hashes %s (first prediction %s, outside the edit); edit hash %s; epoch reboots %d"
			% (" ".join("%s=%s" % x for x in hs) or "none", first_hash, edit_hash or "-", len(reboots)))
		# P4
		dels = [l for l in lines if l.startswith(SR_DELETED)]
		recs = [l for l in lines if l.startswith(SR_RECORD)]
		hrec = [l for l in lines if l.startswith(HR_ANY)]
		check(len(dels) == 1 and len(recs) == 1 and not hrec,
			"P4a end lines: %s; %s; hard reload lines: %s" % (dels or "no deleted line", recs or "no record line", hrec or "none"))
		rows = [mm.group(1) for mm in (SAVE_ROW.match(l) for l in pl) if mm]
		rows_after = [mm.group(1) for mm in (SAVE_ROW.match(l) for l in lc) if mm]
		note("e tas_editor_saves while open: %d rows, tas_sr_ rows %s; after close: tas_sr_ rows %s" % (len(rows),
			[x for x in rows if x.lower().startswith("tas_sr_")] or "none", [x for x in rows_after if x.lower().startswith("tas_sr_")] or "none"))
		kept_ok = os.path.isfile(os.path.join(kept_saves, PRIVATE + ".sav"))
		check(kept_ok and seen["after_close"] == [] and after_game == []
			and not [x for x in rows_after if x.lower().startswith("tas_sr_")],
			"P4b private save while open: %s (files %s); tas_sr_ files after close %s, after the game %s; saves rows after close %s"
			% (kept_ok, seen["grab"], seen["after_close"], after_game, [x for x in rows_after if x.lower().startswith("tas_sr_")] or "none"))
		clear_installed()
		remove_private(PRIVATE)

	def e3():
		"""Editor prediction (no Verify: the path stalls) on the quicksave c's soft reload wrote, as project save."""
		ap = os.path.join(kept_saves, "c_quicksave.sav")
		if not os.path.isfile(ap) and old and os.path.isfile(os.path.join(old, "saves", "c_quicksave.sav")):
			ap = os.path.join(old, "saves", "c_quicksave.sav")
			note("e3: c's quicksave of PRI_OLD (no c in this invocation)")
		if not os.path.isfile(ap):
			check(False, "e3: no c_quicksave.sav (run c first)")
			return
		install_common()
		key3 = KEY + "3"
		text = ec.strip_editor(script_text.replace("save_name = %s" % SAVE, "save_name = tas_test_priquick"))
		h.install_appdata_script(key3 + ".ltx", text)
		installed.append(os.path.join(scripts_dir, key3 + ".ltx"))
		install_save(ap, "tas_test_priquick")
		pred = "pri_e3_pred"
		stale(pred)
		t = "@log pri test begin\n@timeout 3300\n@wait_menu\n"
		t += sec("pred", "tas_editor_open %s\n@wait editor edit\n@flush\n@wait_ms 2500\ntas_editor_dump\ntas_editor_hash\n"
			"tas_editor_notices\ntas_editor_export_trace %s\n@flush\n" % (key3, pred))
		t += "tas_editor_close discard\n@wait_menu\n@log pri test end\n@flush\nquit\n"
		r = go("pri_e3", t, 3600)
		lines = r.log_lines
		pl = sections(lines).get("pred", [])
		key_lines("e3", lines)
		tp = ec.Trace(keep(pred))
		pth = ec.last_path(pl)
		note("e3 path %s; trace %s/%s" % (pth, tp.records, tp.footer))
		res["e3"] = {"tp": tp, "pred": pl, "path": pth}
		probes = [mm for mm in (SR_PROBE.match(l) for l in lines) if mm]
		armed = [l for l in lines if SR_ARMED.match(l)]
		written = [l for l in lines if SR_WRITTEN.match(l)]
		srl = [n for _, n in loads(lines) if n.lower().startswith("tas_sr_")]
		check(len(probes) == 1 and probes[0].groups() == ("tas_test_priquick", "is not", "no reload") and not armed and not written and not srl,
			"P3a open line %s; armed %d, written %d, tas_sr_ loads %s" % ("; ".join(mm.group(0) for mm in probes) or "none",
				len(armed), len(written), srl or "none"))
		ot = old_trace("pri_e3_pred.txt")
		if ot is None:
			note("P3b: no PRI_OLD pri_e3_pred.txt, the prediction is compared with nothing older")
		else:
			d = compare("pred3", tp, "old_pred3", ot)
			check(d is None and tp.footer == ot.footer, "P3b E3 prediction vs the pre-fix E3 (%s/%s): %s"
				% (ot.records, ot.footer, d or "identical (%s records, footer %s)" % (tp.records, tp.footer)))
		clear_installed()

	# ---- u: menu load of pristart ---------------------------------------------------------------------------------------
	def true_tail(n):
		return ("tas_trace %s\n" % n) if n else ""

	def wait_run():
		return "@wait_script_start\n@actor\n@timeout %d\n@wait_script_actor\n@wait_frames 10\n@actor\n" % run_timeout

	def true_result(label, r, n):
		lines = sections(r.log_lines).get(label, r.log_lines)
		key_lines(label, r.log_lines)
		actor_lines(label, r.log_lines)
		tr = ec.Trace(keep(n))
		p0 = ec.cond_at(lines, "tr", 0, "power")
		end = end_of(r.log_lines)
		note("%s: end %s; trace %s records footer %s; tick-0 power %s" % (label, end, tr.records, tr.footer, p0))
		res[label] = {"tr": tr, "lines": lines, "end": end, "p0": p0, "all": r.log_lines}
		return res[label]

	def u(label="u"):
		install_common()
		install_save(os.path.join(src, SAVE + ".sav"), SAVE)
		remove_private(quick, auto, "all")
		n = "pri_" + label
		stale(n)
		body = (true_tail(n) + "start server(%s/single/alife/load) client(localhost)\n" % SAVE + wait_run())
		t = "@log pri test begin\n@timeout 600\n@wait_menu\n" + sec(label, body) + "@log pri test end\n@flush\nquit\n"
		r = go("pri_" + label, t, 1200)
		true_result(label, r, n)
		remove_private(quick, auto, "all", "tas_startworld_" + KEY)
		clear_installed()

	# ---- c: real arrival through the Radar->Pripyat changer ---------------------------------------------------------------
	def arrival(label, text):
		install_common(text)
		install_save(os.path.join(src, "prepripos.sav"), BASE)
		remove_private(quick, auto, "all")
		n = "pri_" + label
		stale(n)
		body = ("start server(%s/single/alife/load) client(localhost)\n@wait_level\n@wait_ms 2000\n@actor\n" % BASE
			+ "@timeout %d\n@wait_ms %d\n@actor\n" % (regen_ms // 1000 + 120, regen_ms)
			+ "@timeout 600\ntas_replayer_exec \"levelchange(1);waitPH(30000);\"\n@move_to %s\n@wait_script\n" % CHANGER
			+ true_tail(n) + wait_run())
		t = "@log pri test begin\n@timeout 600\n@wait_menu\n" + sec(label, body) + "@log pri test end\n@flush\nquit\n"
		r = go("pri_" + label, t, 1800, stuck_ok=True)
		R = true_result(label, r, n)
		rl = [l for l in r.log_lines if l.startswith(TRUE_RELOAD) or l.startswith(TRUE_RELOADED)]
		check(len(rl) == 2, "%s0 the true run's soft reload lines: %s" % (label.upper(), "; ".join(rl) or "none"))
		sc = [l for l in r.log_lines if START_ANY.match(l)]
		with open(os.path.join(out, "%s_startcheck.txt" % label), "w", encoding="utf-8") as f:
			f.write("\n".join(sc) + "\n")
		R["start"] = sc
		return r

	def c():
		arrival("c", script_text)
		for name, kept in ((auto, "c_autosave"), (quick, "c_quicksave")):
			for ext in (".sav", ".dds"):
				p = os.path.join(saves, name + ext)
				if os.path.isfile(p):
					shutil.copyfile(p, os.path.join(kept_saves, kept + ext))
		ap = os.path.join(kept_saves, "c_autosave.sav")
		if os.path.isfile(ap):
			pw, err = ec.actor_power(ap)
			note("c: the arrival autosave's actor power %s" % (("%.7f" % pw) if pw is not None else err))
		ot = old_trace("pri_c.txt")
		C = res.get("c")
		if ot is None:
			note("C0: no PRI_OLD pri_c.txt: the true run is not compared with the pre-fix build")
		elif C:
			lim = min(ot.records or 0, C["tr"].records or 0)
			d = compare("c", C["tr"], "old_c", ot, lim)
			check(d is None and lim > 0, "C0 true run C vs the pre-fix C (pt1, %s records) over %d records: %s"
				% (ot.records, lim, d or "identical"))
		remove_private(quick, auto, "all", "tas_startworld_" + KEY)
		clear_installed()

	def c5():
		text = state["saved_text"]
		if not text:
			check(False, "P5: no script text with start keys from e's Save (run e first)")
			return
		arrival("c5", text)
		C5 = res.get("c5")
		sw = [l for l in C5["start"] if l.startswith(START_WORLD_DIFF)]
		other = [l for l in C5["start"] if not l.startswith(START_WORLD_DIFF)]
		for l in other:
			note("P5 residue/start line: " + l)
		check(not sw, "P5 start world differences after the fixed editor's Save: %d%s" % (len(sw), (": " + "; ".join(sw[:5])) if sw else ""))
		remove_private(quick, auto, "all", "tas_startworld_" + KEY)
		clear_installed()

	def menu_load(label, kept, private):
		ap = os.path.join(kept_saves, kept + ".sav")
		if not os.path.isfile(ap):
			note("%s skipped: no %s.sav (run c first)" % (label, kept))
			return
		install_common()
		install_save(ap, private)
		remove_private(quick, auto, "all")
		n = "pri_" + label
		stale(n)
		body = (true_tail(n) + "start server(%s/single/alife/load) client(localhost)\n" % private + wait_run())
		t = "@log pri test begin\n@timeout 600\n@wait_menu\n" + sec(label, body) + "@log pri test end\n@flush\nquit\n"
		r = go("pri_" + label, t, 1200, stuck_ok=True)
		true_result(label, r, n)
		remove_private(quick, auto, "all", "tas_startworld_" + KEY)
		clear_installed()

	def c2():
		menu_load("c2", "c_autosave", "tas_test_priauto")

	def c3():
		menu_load("c3", "c_quicksave", "tas_test_priquick")

	try:
		for s in steps:
			note("step " + s)
			fn = {"e": e, "u": u, "u2": lambda: u("u2"), "c": c, "c2": c2, "c3": c3, "e3": e3, "c5": c5}.get(s)
			if fn is None:
				check(False, "pri_reload_boot: unknown step " + s)
				continue
			fn()
		E, E3 = res.get("e"), res.get("e3")
		if E:
			ot = old_trace("pri_e_pred.txt")
			if ot is not None:
				compare("pred", E["tp"], "old_pred", ot)
			C = res.get("c")
			if C:
				lim = E["tp"].records or 0
				d = compare("pred", E["tp"], "c", C["tr"], lim, E["pred"], "fz", C["lines"], "tr")
				warp = E["tp"].rows.get(WARP_TICK)
				# The reject warp of exit_to_radar_01 (No answer): the velocity is zeroed at that tick (hex floats).
				warp_ok = bool(warp) and len(warp) > 8 and warp[6:9] == ["00000000", "00000000", "00000000"]
				check(d is None and lim > 0 and (C["tr"].records or 0) >= lim and warp_ok,
					"P1d prediction vs certified true run C over the prediction's %d records (C %s): %s; tick %d record %s"
					% (lim, C["tr"].records, d or "identical", WARP_TICK, " ".join(warp) if warp else "-"))
			if E3:
				d = compare("pred", E["tp"], "pred3", E3["tp"])
				check(d is None, "P1e prediction vs E3: %s" % (d or "identical (%s records, footer %s / %s)" % (E["tp"].records,
					E["tp"].footer, E3["tp"].footer)))
		C, C5 = res.get("c"), res.get("c5")
		if C and C5:
			lim = min(C["tr"].records or 0, C5["tr"].records or 0)
			compare("c", C["tr"], "c5", C5["tr"], lim)
		for label in ("u", "u2", "c2", "c3"):
			if label in res and E:
				compare("pred", E["tp"], label, res[label]["tr"], None, E["pred"], "fz", res[label]["lines"], "tr")
	finally:
		clear_installed()
		remove_private("tas_hr_" + KEY, PRIVATE, "tas_test_priauto", "tas_test_priquick", "tas_startworld_" + KEY)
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
