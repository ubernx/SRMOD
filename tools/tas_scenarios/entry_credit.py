"""The editor's map-switch stamina credit for boots of a raw level-change autosave.

Kept scenario of the spec (section 4, T1-T5; "Spec" S1-S8),
plus R5, the acceptance run on the user's official Radar route radmain5.

Inputs, only read (nothing is written to the user's folders; saves are copied into the private saves folder, scripts are
installed as private copies, exactly one script per game so one script matches the level):
	EC_R4       radmain4 (default <USERPROFILE>/Downloads/radmain4.ltx): level_hardreload on l10_radar, save_name radarstart
	EC_R5       radmain5 (default ~/SRMOD-DEVELOPMENT/save_backups/2026-12-06_radmain5/radmain5.ltx): the
	            official route, level_hardreload on radarstart, ends with levelchange(1) at exit_to_pripyat_01
	EC_SARC     folder of sarcstart.sav and sarcmain5.ltx (default ~/SRMOD-DEVELOPMENT/save_backups/2026-12-05_sarc)
	EC_DEAD     the job-built dead Radar save of T3 (default TAS_USER_APPDATA/savedgames/tas_radmain.sav)
	TAS_USER_APPDATA/savedgames: radarstart.sav, llt_preradarpos.sav (the C2 base on Military)

Private copies:
	tas_test_ec1   radmain4 byte copy (radarstart)                              T1, T5, and the keys of its Save for t1c2
	tas_test_ec2   sarcmain5 byte copy (save_name tas_sarcmain = sarcstart copy)  T2
	tas_test_ec3   radmain4, save_name tas_test_ecdead (EC_DEAD copy), no [editor] T3
	tas_test_ec4   radmain4 byte copy (radarstart), tas_stamina_mapswitch 0     T4 (the discriminating control of T1)
	tas_test_ec5   radmain5 byte copy (radarstart)                              R5

Steps (EC_STEPS, comma list, in this order; default t1,t1c2,t2,t3,t4,r5,r5c2), one game each:
	t1    editor on tas_test_ec1: open (prediction), Verify (real pace), seeks (reboots from the dead save), Save, then
	      tas_editor_close stay (T5).
	      T1a  the open line "[tas_editor] map switch credit: project save radarstart is a level-change autosave
	           (exit_to_radar_01, binder level l07_military)" (S2).
	      T1b  exactly one "[tas] map switch: stamina" line in the session, the editor one ("; editor boot of a level-change
	           autosave"), old = the save's power (%.6f, 0.978673), new 1.000000; it comes after the load of radarstart.sav
	           and before "dead save tas_hr_tas_test_ec1 written"; every later load (tas_hr_) has none (S3-S5).
	      T1c  the dead save tas_hr_tas_test_ec1 (copied while the session is open) holds actor power 1.0 (save parser).
	      T1d  tick-0 power 1.0000000 in the prediction (w=fz) and in the live run (w=lv).
	      T1e  the Save writes start_actor ... 1.0000.
	      T5   after "tas_editor_close stay": the first load is radarstart.sav and no "[tas] map switch: stamina" line follows.
	t1c2  true run C2: menu load of a copy of llt_preradarpos, @move_to the Radar changer, level change, autostart of
	      tas_test_ec1 with t1's saved keys -> certified in-place hard reload.
	      T1f  its start check has no power line ("! start actor differs ...: power ..."); the start/run check lines and
	           the arrival's credit line are NOTEs.
	t2    editor on tas_test_ec2 (type level, sarcstart as tas_sarcmain): open, two tas_editor_reset (reboots), Save (no
	      Verify: the route's live run reaches the game's ending and never returns to edit).
	      T2a  the open line names tas_sarcmain, exit_to_sarcofag_01, binder level l12_stancia.
	      T2b  every load of tas_sarcmain.sav in the session (at least 2) is followed, before the next load, by exactly one
	           editor credit line, all with the same numbers, old = the save's power (0.998195), new 1.000000; no credit
	           line elsewhere.
	      T2c  tick-0 power 1.0000000 (fz).
	      T2d  the Save writes start_actor ... 1.0000.
	t3    editor on tas_test_ec3 (the job-built dead save, written after a spawn): prediction only.
	      T3a  no "[tas] map switch: stamina" line, no "is a level-change autosave" open line.
	      T3b  tick-0 power = the save's power (as stored).
	t4    editor on tas_test_ec4 with tas_stamina_mapswitch 0: prediction only.
	      T4a  no "[tas] map switch: stamina" line.  T4b  tick-0 power = radarstart's power 0.9786727.
	r5    editor on tas_test_ec5 (radmain5): prediction, Verify (real pace), Save. Rerun once when an NPC hit is seen.
	r5c2  true run C2 of radmain5 with r5's saved keys through the Military->Radar changer, to its levelchange(1)
	      (the game then loads Pripyat). Rerun once when an NPC hit is seen.
	      After both: R5a-R5e compare prediction, live and C2 on trace records and cond lines up to the level change
	      (the shortest of the three traces; cut before the first NPC hit, a hit whose source is no *zone* object):
	      R5a trace pred == live, R5b trace pred == C2; R5c cond pred == live and R5d cond pred == C2 (all fields) before
	      the first hit of a real world (the frozen world does not model anomaly hits: rad_zone_radioactive_0005 at 2737),
	      R5d' cond live == C2 over the whole range; R5e no psi (cond without power: pred vs live and pred vs C2 before
	      the first hit, live vs C2 over the whole range). NOTEs: every notice of the prediction and the live run, the
	      verify line, the start/run check lines, the credit lines, the whole-range cond differences.

Environment: TAS_GAME_ROOT, EC_OUT (default intermediate/tas_tests/entry_credit: logs, traces, saves, summary.txt),
EC_STEPS, EC_TAG (run name prefix), EC_R4, EC_R5, EC_SARC, EC_DEAD. Every game runs with -tas_test and the user's console
values (USER_VALUES, from hardreload_boot; R5 takes tas_lockstep from radmain5's start_env). The private
<user>_quicksave / _autosave / all saves are moved aside for the invocation and put back.
"""
import os
import re
import shutil
import struct
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import sav_probe  # noqa: E402  (tools/sav_probe.py)
import tas_event_compare as evc  # noqa: E402  (tools/tas_event_compare.py)

NAME = "entry_credit"
ORDER = 991

CHANGER = "102.562 -13.809 404.135"		# the Military->Radar changer (exit_to_radar_01), the C2 walk of hardreload_boot b6
K1, K2, K3, K4, K5 = "tas_test_ec1", "tas_test_ec2", "tas_test_ec3", "tas_test_ec4", "tas_test_ec5"
RADAR_SAVE = "radarstart"
SARC_SAVE = "tas_sarcmain"
DEAD_SAVE = "tas_test_ecdead"
DEFAULT_STEPS = "t1,t1c2,t2,t3,t4,r5,r5c2"

USER_VALUES = {
	"tas_replayer": "1", "tas_replayer_level_scripts": "1", "tas_replayer_level_scripts_early": "1",
	"tas_replayer_saveloaded_default": "1", "tas_block_real_input": "1", "tas_lockstep": "0", "tas_lockstep_auto": "1",
	"tas_lockstep_realtime": "1", "tas_stamina_mapswitch": "1", "tas_zone_crows": "1", "tas_strafebot": "1",
	"tas_strafebot_side": "0", "tas_strafebot_kick_margin": "0.0001", "tas_strafebot_band_margin": "0.0001",
	"tas_strafebot_nofrontback": "1", "tas_strafebot_smoothcam": "1", "tas_strafebot_smoothcam_fadetime": "350",
	"tas_strafebot_log": "0", "tas_editor_verify_pace": "real", "tas_editor_verify_on_save": "0",
	"tas_editor_checkpoint_ticks": "25", "cam_inert": "0.1", "g_always_run": "on", "g_autopickup": "off",
	"hud_crosshair": "on", "ph_frequency": "100.00000", "ph_iterations": "18", "g_corpsenum": "10",
	"rs_vis_distance": "1.5", "r__geometry_lod": "0.1", "texture_lod": "4", "srm_speedometer": "1",
	"srm_speedometer_draw_jump_max": "1", "srm_speedometer_draw_jump_gap": "1", "srm_speedometer_log": "1",
	"srm_timer_log": "1", "tas_radar_exo_loot": "1", "tas_replayer_ui_isolation": "0", "g_game_difficulty": "gd_novice",
	"tas_event_log": "1", "tas_hardreload_entry_poses": "1", "tas_test_nohit": "1",
}

SEC_LINE = re.compile(r"^\[tas_test\] ec sec (\S+) (begin|end)")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) status=(\S+)")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
NOTICE_LINE = re.compile(r"^\[tas_editor\] notice tick=(\d+) bits=(\S+) unvouching=(\d) reason=(.*)$")
LOAD_LINE = re.compile(r'^Loading saved game "([^"]+)"')
CREDIT_LINE = re.compile(r"^\[tas\] map switch: stamina (\d+\.\d+) -> (\d+\.\d+) \((\S+): (.*)\)\s*$")
CREDIT_ANY = "[tas] map switch: stamina"
EDITOR_TAIL = "editor boot of a level-change autosave"
OPEN_CREDIT = "[tas_editor] map switch credit:"
OPEN_POSITIVE = "is a level-change autosave"
WRITTEN_LINE = re.compile(r"^\[tas_editor\] hard reload boot: dead save (\S+) written")
HRB_ANY = "[tas_editor] hard reload boot:"
START_DIFF = re.compile(r"^! start (world|actor|env) differs from '([^']*)': (.*)$")
KEY_LINE = re.compile(r"^\s*(start_world|start_actor|start_env|start_hash|run_hash)\s*=\s*(.*?)\s*$")
TRUE_RELOADED = "[tas_replayer] level_hardreload: reloaded, the cells start"


def sections(lines):
	out, cur = {}, None
	for l in lines:
		m = SEC_LINE.match(l)
		if m:
			cur = m.group(1) if m.group(2) == "begin" else None
			if cur:
				out[cur] = []
			continue
		if cur:
			out[cur].append(l)
	return out


def segment(lines, begin_text, end_text=None):
	"""The lines from the first line starting with begin_text to the first later line starting with end_text (or the end)."""
	b = next((i for i, l in enumerate(lines) if l.startswith(begin_text)), -1)
	if b < 0:
		return []
	e = next((i for i in range(b + 1, len(lines)) if end_text and lines[i].startswith(end_text)), len(lines))
	return lines[b:e]


def loads(lines):
	return [(i, m.group(1)) for i, m in ((i, LOAD_LINE.match(l)) for i, l in enumerate(lines)) if m]


def credits(lines):
	"""[(index, old, new, level key, tail, line)] of every map-switch credit line."""
	out = []
	for i, l in enumerate(lines):
		if l.startswith(CREDIT_ANY):
			m = CREDIT_LINE.match(l)
			out.append((i, m.group(1) if m else None, m.group(2) if m else None, m.group(3) if m else None,
				m.group(4) if m else l, l))
	return out


def notices(lines):
	return [(int(m.group(1)), m.group(2), m.group(3), m.group(4)) for m in (NOTICE_LINE.match(l) for l in lines) if m]


def last_path(lines):
	ps = [m for m in (PATH_LINE.match(l) for l in lines) if m]
	return (ps[-1].group(1), ps[-1].group(2), ps[-1].group(3)) if ps else None


def last_verify(lines):
	vs = [m for m in (VERIFY_LINE.match(l) for l in lines) if m]
	return vs[-1].group(0) if vs else None


def world_run(lines, tag, kinds=("cond",)):
	"""The events of one program of world tag (fz: the first, lv/tr: the last), st >= 0, of the given kinds."""
	runs, prev = [], None
	for e in evc.event_lines(lines):
		if e.st < 0 or (" w=%s " % tag) not in (e.line + " "):
			continue
		if e.kind == "cond":
			if prev is None or e.st < prev:
				runs.append([])
			prev = e.st
		if not runs:
			runs.append([])
		if kinds is None or e.kind in kinds:
			runs[-1].append(e)
	if not runs:
		return []
	return runs[0] if tag == "fz" else runs[-1]


def cond_at(lines, tag, st, field):
	for e in world_run(lines, tag):
		if e.st == st:
			return e.field(field)
	return None


def npc_hits(lines, tag):
	"""Hits of world tag (st >= 0) whose source is no anomaly object (*zone* in its name): NPC hits, out of scope."""
	return [e for e in world_run(lines, tag, kinds=("hit",)) if "zone" not in (e.field("by") or "")]


def actor_power(path):
	"""(power, None) of the actor in the save at path (CEntityCondition::save after the u8 alive flag), else (None, why)."""
	try:
		objects = sav_probe.read_objects(sav_probe.unpack(path))
		actor = next((o for o in objects if o["section"] == "actor"), None)
		if actor is None:
			return None, "no actor"
		cd = actor["_cd"]
		if len(cd) < 6 or cd[1] != 1:
			return None, "actor client data %s does not start with the alive flag" % cd[:6].hex()
		return struct.unpack_from("<f", cd, 2)[0], None
	except Exception as error:
		return None, "%s: %s" % (type(error).__name__, error)


class Trace(object):
	def __init__(self, path):
		self.rows, self.footer, self.records = {}, None, None
		self.exists = bool(path) and os.path.isfile(path)
		if not self.exists:
			return
		with open(path, "r", encoding="ascii", errors="replace") as f:
			for line in f:
				line = line.rstrip("\r\n")
				if line.startswith("#"):
					m = re.match(r"# end records=(\d+)(?: hash=([0-9A-F]{8}))?", line)
					if m:
						self.records, self.footer = int(m.group(1)), m.group(2)
				elif line.strip():
					fs = line.split()
					self.rows[int(fs[0])] = fs
		if self.records is None:
			self.records = len(self.rows)


def first_diff(a, b, limit):
	for t in range(limit):
		fa, fb = a.rows.get(t), b.rows.get(t)
		if fa != fb:
			if fa is None or fb is None:
				return "%d missing in %s" % (t, "the first" if fa is None else "the second")
			i = next(i for i in range(max(len(fa), len(fb))) if (fa[i] if i < len(fa) else None) != (fb[i] if i < len(fb) else None))
			return "%d field %d %s vs %s" % (t, i, fa[i] if i < len(fa) else "-", fb[i] if i < len(fb) else "-")
	return None


def strip_editor(text):
	i = text.find("[editor]")
	return (text[:i].rstrip() + "\r\n") if i > 0 else text


def run(h, options):
	checks = []
	out = os.environ.get("EC_OUT") or os.path.join(h.OUT_DIR, "entry_credit")
	tag = os.environ.get("EC_TAG", "")
	steps = [s.strip() for s in os.environ.get("EC_STEPS", DEFAULT_STEPS).split(",") if s.strip()]
	r4_src = os.environ.get("EC_R4", os.path.join(os.path.expanduser("~"), "Downloads", "radmain4.ltx"))
	r5_src = os.environ.get("EC_R5", os.path.expanduser("~/SRMOD-DEVELOPMENT/save_backups/2026-12-06_radmain5/radmain5.ltx"))
	sarc_dir = os.environ.get("EC_SARC", os.path.expanduser("~/SRMOD-DEVELOPMENT/save_backups/2026-12-05_sarc"))
	user_saves = os.path.join(h.USER_APPDATA, "savedgames")
	dead_src = os.environ.get("EC_DEAD", os.path.join(user_saves, "tas_radmain.sav"))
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

	inputs = [r4_src, r5_src, os.path.join(sarc_dir, "sarcstart.sav"), os.path.join(sarc_dir, "sarcmain5.ltx"), dead_src,
		os.path.join(user_saves, RADAR_SAVE + ".sav"), os.path.join(user_saves, "llt_preradarpos.sav")]
	missing = [p for p in inputs if not os.path.isfile(p)]
	if missing:
		return [(False, "entry_credit: input missing: %s" % ", ".join(missing))]
	r4_text = h.read_text(r4_src)
	r5_text = h.read_text(r5_src)
	sarc_text = h.read_text(os.path.join(sarc_dir, "sarcmain5.ltx"))
	for label, text, kind, save in (("radmain4", r4_text, "level_hardreload", RADAR_SAVE), ("radmain5", r5_text, "level_hardreload", RADAR_SAVE),
			("sarcmain5", sarc_text, "level", SARC_SAVE)):
		if ("script_type = %s\r" % kind) not in text and ("script_type = %s\n" % kind) not in text or ("save_name = %s" % save) not in text:
			return [(False, "entry_credit: %s is not the expected script (script_type %s, save_name %s)" % (label, kind, save))]
	dead_text = strip_editor(r4_text.replace("save_name = %s" % RADAR_SAVE, "save_name = %s" % DEAD_SAVE))
	m_env = re.search(r"^start_env = (.*)$", r5_text, re.M)
	m_lock = re.search(r"\btas_lockstep=(\d)\b", m_env.group(1)) if m_env else None
	r5_values = {"tas_lockstep": m_lock.group(1)} if m_lock else {}

	radar_power, err = actor_power(os.path.join(user_saves, RADAR_SAVE + ".sav"))
	sarc_power, err2 = actor_power(os.path.join(sarc_dir, "sarcstart.sav"))
	dead_power, err3 = actor_power(dead_src)
	note("save powers: radarstart %s, sarcstart %s, %s %s" % (radar_power if radar_power is not None else err,
		sarc_power if sarc_power is not None else err2, os.path.basename(dead_src), dead_power if dead_power is not None else err3))
	if radar_power is None or sarc_power is None or dead_power is None:
		return [(False, "entry_credit: cannot read a save's actor power")]

	saves = h.saves_dir()
	scripts_dir = os.path.join(h.APPDATA, "tas_scripts")
	h.make_dirs(scripts_dir)
	user = os.environ.get("USERNAME", "").lower()
	quick, auto = user + "_quicksave", user + "_autosave"
	aside = tempfile.mkdtemp(prefix="tas_ec_aside_")
	moved = []
	for name in (quick, auto, "all"):
		for ext in (".sav", ".dds"):
			p = os.path.join(saves, name + ext)
			if os.path.isfile(p):
				moved.append((os.path.join(aside, name + ext), p))
				shutil.move(p, os.path.join(aside, name + ext))
	h.hide_level_scripts("l10_radar")
	h.hide_level_scripts("l12u_sarcofag")
	h.hide_level_scripts("l11_pripyat")
	installed = []
	state = {"t1_keys": None, "r5_keys": None, "r5": None, "r5c2": None}

	def add_file(src, target):
		shutil.copyfile(src, target)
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

	def install_script(key, text):
		h.install_appdata_script(key + ".ltx", text)
		installed.append(os.path.join(scripts_dir, key + ".ltx"))

	def install_save(src_path, name):
		base = os.path.splitext(src_path)[0]
		for ext in (".sav", ".dds"):
			s = base + ext
			if os.path.isfile(s):
				add_file(s, os.path.join(saves, name + ext))

	def go(test, text, timeout, on_line=None, values=None):
		h.install_test(test, text)
		cfg = dict(USER_VALUES)
		cfg.update(values or {})
		h.write_config(cfg, test)
		h.EXTRA_FLAGS[:] = ["-tas_test"]
		r = h.run_game(timeout_s=timeout, on_line=on_line)
		if r.log_copy and os.path.isfile(r.log_copy):
			shutil.copyfile(r.log_copy, os.path.join(out, test + ".log"))
		problem = h.run_problem(r)
		note("%s: %.1f s, problem: %s" % (test, r.seconds, problem or "none"))
		check(not problem, "ec game %s: %s" % (test, problem or "ended normally"))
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
		return "@log ec sec %s begin\n%s@log ec sec %s end\n@flush\n" % (n, body, n)

	def saved_keys(key, label):
		p = os.path.join(scripts_dir, key + ".ltx")
		text = h.read_text(p) if os.path.isfile(p) else ""
		if text:
			shutil.copyfile(p, os.path.join(out, "script_%s_saved.ltx" % label))
		keys = dict(m.groups() for m in (KEY_LINE.match(x) for x in text.splitlines()) if m)
		note("%s Save keys: %s" % (label, " ".join("%s=%s" % (k, v.replace(" ", "_")) for k, v in sorted(keys.items())) or "none"))
		return text, keys

	def actor_key_power(keys):
		v = (keys.get("start_actor") or "").split()
		return v[-1] if v else None

	def report_lines(label, lines):
		for l in lines:
			if l.startswith(OPEN_CREDIT) or l.startswith(CREDIT_ANY) or l.startswith(HRB_ANY):
				note("%s log: %s" % (label, l))

	def open_lines(lines):
		return [l for l in lines if l.startswith(OPEN_CREDIT)]

	def session_lines(lines, close_text):
		return segment(lines, "[tas_test] ec sec ", close_text)

	def editor_body(key, pred, live=None, extra="", save=True, close="discard"):
		t = "@log ec test begin\n@timeout 3300\n@wait_menu\n"
		t += sec("pred", "tas_editor_open %s\n@wait editor edit\n@log ec grab\n@flush\n@wait_ms 2500\ntas_editor_dump\n"
			"tas_editor_hash\ntas_editor_notices\ntas_editor_export_trace %s\n@flush\n" % (key, pred))
		if live:
			t += sec("live", "tas_editor_verify_pace real\ntas_editor_verify\n@wait editor live\n@wait editor edit\n"
				"tas_editor_dump\ntas_editor_notices\ntas_editor_export_trace %s live\n@flush\n" % live)
		t += extra
		if save:
			t += sec("save", "tas_editor_save\n@wait_ms 1500\n@wait editor edit\ntas_editor_dump\n")
		if close == "stay":
			t += sec("close", "@log ec close sent\ntas_editor_close stay\n@wait editor idle\n@wait_frames 10\n"
				"@log ec after close\n@flush\n@wait_ms 2500\n@actor\n")
		else:
			t += "@log ec close sent\ntas_editor_close discard\n@wait_menu\n"
		t += "@log ec test end\n@flush\nquit\n"
		return t

	seeks = sec("seeks", "tas_editor_seek 1300\n@wait editor edit\ntas_editor_dump\ntas_editor_seek 100000\n@wait editor edit\n"
		"tas_editor_dump\n@flush\n")

	# ---- t1 (T1a-e, T5) ----------------------------------------------------------------------------------------------
	def t1():
		clear_installed()
		private = "tas_hr_" + K1
		remove_private(private)
		install_script(K1, r4_text)
		install_save(os.path.join(user_saves, RADAR_SAVE + ".sav"), RADAR_SAVE)
		pred, live = "%sec_t1_pred" % tag, "%sec_t1_live" % tag
		stale(pred, live)
		copy = os.path.join(kept_saves, private + ".sav")
		if os.path.isfile(copy):
			os.remove(copy)

		def grab():
			p = os.path.join(saves, private + ".sav")
			if os.path.isfile(p):
				shutil.copyfile(p, copy)
		r = go("%sec_t1" % tag, editor_body(K1, pred, live, extra=seeks, close="stay"), 3600, on_line={"[tas_test] ec grab": grab})
		lines = r.log_lines
		secs = sections(lines)
		report_lines("t1", lines)
		keep(pred)
		keep(live)
		text, keys = saved_keys(K1, "t1")
		if keys.get("start_world") and text != r4_text:
			state["t1_keys"] = text
		sess = session_lines(lines, "[tas_test] ec close sent")
		# T1a
		ol = open_lines(sess)
		ok = any(RADAR_SAVE in l and OPEN_POSITIVE in l and "exit_to_radar_01" in l and "l07_military" in l for l in ol)
		check(ok, "T1a open line: %s" % ("; ".join(ol) or "none (expected '%s project save radarstart is a level-change autosave "
			"(exit_to_radar_01, binder level l07_military)')" % OPEN_CREDIT))
		# T1b
		cr = credits(sess)
		ld = loads(sess)
		first = ld[0] if ld else (-1, None)
		i_written = next((i for i, l in enumerate(sess) if WRITTEN_LINE.match(l)), -1)
		want_old = "%.6f" % radar_power
		ok = len(cr) == 1 and first[1] == RADAR_SAVE + ".sav" and cr[0][1] == want_old and cr[0][2] == "1.000000" \
			and EDITOR_TAIL in cr[0][4] and first[0] < cr[0][0] and (i_written < 0 or cr[0][0] < i_written) and i_written >= 0
		later = [n for i, n in ld if cr and i > cr[0][0]]
		check(ok, "T1b credit lines in the session %d (expected 1: %s -> 1.000000, editor tail, after the load of %s.sav, before "
			"'dead save written'): %s; first load %s @%d, credit @%s, written @%d; later loads %d %s"
			% (len(cr), want_old, RADAR_SAVE, "; ".join(c[5] for c in cr) or "none", first[1], first[0],
			cr[0][0] if cr else "-", i_written, len(later), sorted(set(later))))
		# T1c
		if os.path.isfile(copy):
			p, e = actor_power(copy)
			check(p is not None and abs(p - 1.0) < 1e-6, "T1c %s actor power %s (expected 1.0; radarstart %.6f)" % (private,
				("%.7f" % p) if p is not None else e, radar_power))
		else:
			check(False, "T1c no %s.sav while the session was open" % private)
		# T1d
		p0 = cond_at(secs.get("pred", []), "fz", 0, "power")
		l0 = cond_at(secs.get("live", []), "lv", 0, "power")
		check(p0 == "1.0000000" and l0 == "1.0000000", "T1d tick-0 power prediction %s, live %s (expected 1.0000000; uncredited %.7f)"
			% (p0, l0, radar_power))
		note("t1 path %s; verify %s" % (last_path(secs.get("pred", [])), last_verify(secs.get("live", []))))
		# T1e
		kp = actor_key_power(keys)
		check(kp == "1.0000", "T1e Save start_actor %s (power %s, expected 1.0000)" % (keys.get("start_actor"), kp))
		# T5
		after = segment(lines, "[tas_test] ec close sent")
		ald = loads(after)
		acr = credits(after)
		check(bool(ald) and ald[0][1] == RADAR_SAVE + ".sav" and not acr, "T5 close stay: first load %s (expected %s.sav); credit "
			"lines after the close %s" % (ald[0][1] if ald else "none", RADAR_SAVE, "; ".join(c[5] for c in acr) or "none"))
		remove_private(private)
		clear_installed()

	# ---- C2 true run (t1c2, r5c2) --------------------------------------------------------------------------------------
	def c2(key, text, label, values=None, after_script=""):
		clear_installed()
		remove_private(quick, auto, "all")
		install_script(key, text)
		install_save(os.path.join(user_saves, "llt_preradarpos.sav"), "tas_test_c2base")
		n = "%sec_%s" % (tag, label)
		startworld = "tas_startworld_" + key
		remove_private(startworld)
		body = ("start server(tas_test_c2base/single/alife/load) client(localhost)\n"
			+ "@wait_level\n@wait_ms 2000\n@actor\n"
			+ "tas_replayer_exec \"waitPH(30000);\"\n@move_to %s\n@wait_script\n" % CHANGER
			+ "tas_trace %s\n@wait_script_start\n@actor\n" % n
			+ "@timeout 900\n@wait_script_actor\n@wait_frames 10\n@actor\n" + after_script)
		t = "@log ec test begin\n@timeout 600\n@wait_menu\n" + sec(label, body) + "@log ec test end\n@flush\nquit\n"
		stale(n)
		r = go("%sec_%s" % (tag, label), t, 1800, values=values)
		lines = sections(r.log_lines).get(label, [])
		trace = keep(n)
		for l in r.log_lines:
			if l.startswith(CREDIT_ANY) or l.startswith(TRUE_RELOADED):
				note("%s log: %s" % (label, l))
		starts = [l for l in lines if (l.startswith("[tas_replayer] start check") and "start check object" not in l
			and "start check hud" not in l) or START_DIFF.match(l)]
		runc = [l for l in lines if re.match(r"^(?:\[tas_replayer\] |! )run check", l) and "run check hud" not in l]
		for l in starts:
			note("%s start check: %s" % (label, l))
		for l in runc:
			note("%s run check: %s" % (label, l))
		remove_private(quick, auto, "all", startworld)
		clear_installed()
		return lines, starts, Trace(trace), r.log_lines

	def power_lines(starts):
		return [l for l in starts if START_DIFF.match(l) and START_DIFF.match(l).group(1) == "actor" and "power" in START_DIFF.match(l).group(3)]

	def t1c2():
		text = state["t1_keys"]
		if not text:
			note("t1c2: no Save keys from t1 in this invocation: radmain4's own keys are used")
			text = r4_text
		lines, starts, tr, _ = c2(K1, text, "t1c2")
		reloaded = any(l.startswith(TRUE_RELOADED) for l in lines)
		pl = power_lines(starts)
		check(reloaded and starts and not pl, "T1f true run C2 (%s): in-place reload %s; start check power lines: %s; trace records %s"
			% ("t1 keys" if state["t1_keys"] else "radmain4 keys", "yes" if reloaded else "NO", "; ".join(pl) or
			("none" if starts else "no start-check line"), tr.records))

	# ---- t2 ----------------------------------------------------------------------------------------------------------
	def t2():
		clear_installed()
		install_script(K2, sarc_text)
		install_save(os.path.join(sarc_dir, "sarcstart.sav"), SARC_SAVE)
		pred, live = "%sec_t2_pred" % tag, "%sec_t2_live" % tag
		stale(pred, live)
		# No Verify: sarcmain5's live run reaches the game's ending (the credits) and never returns to edit. Two resets
		# (tas_editor_reset: StartReset -> StartBoot) are the further boots of the session; seeks restore checkpoints
		# without a load.
		resets = sec("resets", "tas_editor_reset\n@wait_frames 3\n@wait editor edit\ntas_editor_dump\n"
			"tas_editor_reset\n@wait_frames 3\n@wait editor edit\ntas_editor_dump\n@flush\n")
		r = go("%sec_t2" % tag, editor_body(K2, pred, None, extra=resets), 2400)
		lines = r.log_lines
		secs = sections(lines)
		report_lines("t2", lines)
		keep(pred)
		keep(live)
		_, keys = saved_keys(K2, "t2")
		sess = session_lines(lines, "[tas_test] ec close sent")
		ol = open_lines(sess)
		check(any(SARC_SAVE in l and OPEN_POSITIVE in l and "exit_to_sarcofag_01" in l and "l12_stancia" in l for l in ol),
			"T2a open line: %s" % ("; ".join(ol) or "none"))
		ld = loads(sess)
		cr = credits(sess)
		want_old = "%.6f" % sarc_power
		own = [i for i, n in ld if n == SARC_SAVE + ".sav"]
		bounds = [i for i, _ in ld] + [len(sess)]
		per = []
		for i in own:
			nxt = next(b for b in bounds if b > i)
			per.append([c for c in cr if i < c[0] < nxt])
		used = set(c[0] for p in per for c in p)
		stray = [c for c in cr if c[0] not in used]
		good = [len(p) == 1 and p[0][1] == want_old and p[0][2] == "1.000000" and EDITOR_TAIL in p[0][4] for p in per]
		check(len(own) >= 2 and all(good) and not stray, "T2b loads of %s.sav %d (other loads %s); credit lines per load %s (expected "
			"1 each, %s -> 1.000000, editor tail); stray credit lines %d; lines: %s" % (SARC_SAVE, len(own),
			sorted(set(n for _, n in ld if n != SARC_SAVE + ".sav")) or "none", [len(p) for p in per], want_old, len(stray),
			"; ".join(sorted(set(c[5] for c in cr))) or "none"))
		p0 = cond_at(secs.get("pred", []), "fz", 0, "power")
		check(p0 == "1.0000000", "T2c tick-0 power prediction %s (expected 1.0000000; uncredited %.7f)" % (p0, sarc_power))
		note("t2 path %s; after the resets %s" % (last_path(secs.get("pred", [])), last_path(secs.get("resets", []))))
		kp = actor_key_power(keys)
		check(kp == "1.0000", "T2d Save start_actor %s (power %s, expected 1.0000; sarcmain5 stored %s)" % (keys.get("start_actor"), kp,
			re.search(r"^start_actor = (.*?)\s*$", sarc_text, re.M).group(1) if re.search(r"^start_actor = ", sarc_text, re.M) else "-"))
		clear_installed()

	# ---- t3, t4: no credit ---------------------------------------------------------------------------------------------
	def no_credit(label, key, text, save_src, save_name, power, values=None):
		clear_installed()
		remove_private("tas_hr_" + key)
		install_script(key, text)
		install_save(save_src, save_name)
		pred = "%sec_%s_pred" % (tag, label)
		stale(pred)
		r = go("%sec_%s" % (tag, label), editor_body(key, pred, save=False), 1800, values=values)
		lines = r.log_lines
		report_lines(label, lines)
		keep(pred)
		sess = session_lines(lines, "[tas_test] ec close sent")
		cr = credits(sess)
		pos = [l for l in open_lines(sess) if OPEN_POSITIVE in l]
		p0 = cond_at(sections(lines).get("pred", []), "fz", 0, "power")
		note("%s path %s; loads %s" % (label, last_path(sections(lines).get("pred", [])), [n for _, n in loads(sess)]))
		remove_private("tas_hr_" + key)
		clear_installed()
		return cr, pos, p0

	def t3():
		cr, pos, p0 = no_credit("t3", K3, dead_text, dead_src, DEAD_SAVE, dead_power)
		check(not cr and not pos, "T3a job-built dead save %s: credit lines %s; positive open lines %s" % (os.path.basename(dead_src),
			"; ".join(c[5] for c in cr) or "none", pos or "none"))
		check(p0 == "%.7f" % dead_power, "T3b tick-0 power %s (expected as stored %.7f)" % (p0, dead_power))

	def t4():
		cr, pos, p0 = no_credit("t4", K4, r4_text, os.path.join(user_saves, RADAR_SAVE + ".sav"), RADAR_SAVE, radar_power,
			values={"tas_stamina_mapswitch": "0"})
		note("t4 open lines (offline detection, the cvar gates the credit only): %s" % (pos or "none"))
		check(not cr, "T4a tas_stamina_mapswitch 0: credit lines %s" % ("; ".join(c[5] for c in cr) or "none"))
		check(p0 == "%.7f" % radar_power, "T4b tick-0 power %s (expected radarstart's %.7f)" % (p0, radar_power))

	# ---- r5, r5c2: the official route --------------------------------------------------------------------------------
	def r5_game(attempt):
		clear_installed()
		private = "tas_hr_" + K5
		remove_private(private)
		install_script(K5, r5_text)
		install_save(os.path.join(user_saves, RADAR_SAVE + ".sav"), RADAR_SAVE)
		pred, live = "%sec_r5_pred%s" % (tag, attempt), "%sec_r5_live%s" % (tag, attempt)
		stale(pred, live)
		r = go("%sec_r5%s" % (tag, attempt), editor_body(K5, pred, live), 3600, values=r5_values)
		lines = r.log_lines
		secs = sections(lines)
		report_lines("r5", lines)
		text, keys = saved_keys(K5, "r5")
		res = {"pred": secs.get("pred", []), "live": secs.get("live", []), "tp": Trace(keep(pred)), "tl": Trace(keep(live)),
			"text": text if keys.get("start_world") and text != r5_text else None, "lines": lines}
		res["hits"] = npc_hits(res["live"], "lv")
		for n in notices(res["pred"]):
			note("r5 prediction notice tick=%d bits=%s unvouching=%s reason=%s" % n)
		for n in notices(res["live"]):
			note("r5 live notice tick=%d bits=%s unvouching=%s reason=%s" % n)
		note("r5 path %s; %s; traces pred %s live %s; tick-0 power pred %s live %s; npc hits live %s" % (last_path(res["pred"]),
			last_verify(res["live"]), res["tp"].records, res["tl"].records, cond_at(res["pred"], "fz", 0, "power"),
			cond_at(res["live"], "lv", 0, "power"), [e.comparable for e in res["hits"]] or "none"))
		remove_private(private)
		clear_installed()
		return res

	def r5():
		res = r5_game("")
		if res["hits"]:
			note("r5: an NPC hit in the live run, rerun once")
			res = r5_game("b")
		state["r5"] = res
		state["r5_keys"] = res["text"]

	def r5c2():
		text = state["r5_keys"]
		if not text:
			note("r5c2: no Save keys from r5 in this invocation: radmain5's own keys are used")
			text = r5_text
		after = "@wait_ms 4000\n@timeout 600\n@wait_level\n@wait_ms 2000\n"		# its levelchange(1) loads Pripyat
		res = None
		for attempt in ("", "b"):
			lines, starts, tr, all_lines = c2(K5, text, "r5c2" + attempt, values=r5_values, after_script=after)
			res = {"lines": lines, "starts": starts, "tr": tr, "hits": npc_hits(lines, "tr"),
				"reloaded": any(l.startswith(TRUE_RELOADED) for l in lines)}
			note("r5c2%s: in-place reload %s; trace records %s footer %s; tick-0 power %s; npc hits %s" % (attempt,
				"yes" if res["reloaded"] else "NO", tr.records, tr.footer, cond_at(lines, "tr", 0, "power"),
				[e.comparable for e in res["hits"]] or "none"))
			if not res["hits"]:
				break
			if not attempt:
				note("r5c2: an NPC hit in the true run, rerun once")
		state["r5c2"] = res
		pl = power_lines(res["starts"])
		check(res["reloaded"] and res["starts"] and not pl, "R5f true run C2 (%s): in-place reload %s; start check power lines: %s"
			% ("r5 keys" if state["r5_keys"] else "radmain5 keys", "yes" if res["reloaded"] else "NO", "; ".join(pl) or
			("none" if res["starts"] else "no start-check line")))

	def r5_compare():
		a, c = state["r5"], state["r5c2"]
		if not a or not c:
			note("R5 comparison skipped: r5 %s, r5c2 %s" % ("ran" if a else "missing", "ran" if c else "missing"))
			return
		tp, tl, tc = a["tp"], a["tl"], c["tr"]
		if not (tp.exists and tl.exists and tc.exists):
			check(False, "R5 traces missing: pred %s live %s true %s" % (tp.exists, tl.exists, tc.exists))
			return
		limit = min(tp.records, tl.records, tc.records)
		hit_sts = [e.st for e in a["hits"] + c["hits"]]
		cut = min(hit_sts) if hit_sts else None
		if cut is not None:
			limit = min(limit, cut)
		note("R5 compare range: records pred %d live %d true %d; up to %d%s" % (tp.records, tl.records, tc.records, limit,
			" (before the NPC hit at st %d)" % cut if cut is not None else ""))
		d = first_diff(tp, tl, limit)
		check(d is None, "R5a trace prediction vs live over %d records: %s" % (limit, d or "identical"))
		d = first_diff(tp, tc, limit)
		check(d is None, "R5b trace prediction vs C2 over %d records: %s" % (limit, d or "identical"))
		fz = [e for e in world_run(a["pred"], "fz") if e.st < limit]
		lv = [e for e in world_run(a["live"], "lv") if e.st < limit]
		tr = [e for e in world_run(c["lines"], "tr") if e.st < limit]
		# Hits of the real worlds (the rad_zone_radioactive_0005 hit at 2737 on this route): the frozen world does not model
		# them (the prediction's "enters an anomaly" notice), so prediction vs a real world is compared before the first hit
		# of either side; live vs C2 (both real) over the whole range.
		hits = sorted(set((e.st, e.field("by"), e.field("type")) for e in world_run(a["live"], "lv", kinds=("hit",))
			+ world_run(c["lines"], "tr", kinds=("hit",)) if e.st < limit))
		first_hit = hits[0][0] if hits else limit
		note("R5 hits before the level change (live and C2): %s; prediction vs real worlds compared before st %d"
			% (hits or "none", first_hit))
		fz_h = [e for e in fz if e.st < first_hit]
		lv_h = [e for e in lv if e.st < first_hit]
		tr_h = [e for e in tr if e.st < first_hit]
		d = evc.compare_events(fz_h, lv_h)
		check(d is None, "R5c cond prediction vs live before st %d (%d / %d lines): %s" % (first_hit, len(fz_h), len(lv_h),
			d[1] if d else "equal"))
		d = evc.compare_events(fz_h, tr_h)
		check(d is None, "R5d cond prediction vs C2 before st %d (%d / %d lines): %s" % (first_hit, len(fz_h), len(tr_h),
			d[1] if d else "equal"))
		d = evc.compare_events(lv, tr)
		check(d is None, "R5d' cond live vs C2 over %d ticks (%d / %d lines): %s" % (limit, len(lv), len(tr), d[1] if d else "equal"))
		for label, x, y in (("prediction vs live", fz, lv), ("prediction vs C2", fz, tr)):
			d = evc.compare_events(x, y)
			note("R5 cond %s over the whole range (after the hit too): %s" % (label, d[1].replace("\n", " |") if d else "equal"))
		# Psi (sr_psy_antenna) takes health without a hit line: it would show as a health difference against the prediction
		# before the first hit, or between the two real worlds. Power is left out (the credit's own subject).
		d1 = evc.compare_events(fz_h, lv_h, ignore=("power",))
		d2 = evc.compare_events(fz_h, tr_h, ignore=("power",))
		d3 = evc.compare_events(lv, tr, ignore=("power",))
		check(d1 is None and d2 is None and d3 is None, "R5e no psi (cond without power): prediction vs live before st %d: %s; "
			"prediction vs C2 before st %d: %s; live vs C2 over %d ticks: %s" % (first_hit, d1[1] if d1 else "equal", first_hit,
			d2[1] if d2 else "equal", limit, d3[1] if d3 else "equal"))

	try:
		for s in steps:
			note("step " + s)
			fn = {"t1": t1, "t1c2": t1c2, "t2": t2, "t3": t3, "t4": t4, "r5": r5, "r5c2": r5c2}.get(s)
			if fn is None:
				check(False, "entry_credit: unknown step " + s)
				continue
			fn()
		if "r5" in steps or "r5c2" in steps:
			r5_compare()
	finally:
		clear_installed()
		remove_private("tas_hr_" + K1, "tas_hr_" + K4, "tas_hr_" + K5, "tas_hr_" + K2, "tas_hr_" + K3)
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
