"""Pripyat electra on the user's route primain2: what the anomaly does to the actor, and the editor's prediction of it.

Measurement scenario of the playtest of 2026-12-06 (user request: predict the enlarged electra on the Pripyat route; the
route takes its damage on purpose), and the tests Z1-Z5 of design 2026-12-06-tas-electra-prediction (the editor runs the
electras in its frozen world, tas_editor_predict_zones).

Inputs, only read (copied into the private folders):
	PRI_DIR   folder of pristart.sav and primain2.ltx (default ~/SRMOD-DEVELOPMENT/save_backups/2026-12-06_pri)

The script is installed as <APPDATA>/tas_scripts/tas_test_pri2.ltx: primain2 with script_type = level (the cells, the save
and the [editor] section unchanged), so a menu load of pristart and the editor both start on the raw autosave world (no
soft reload). The private <user>_quicksave / _autosave / all / pristart saves are moved aside and put back.

Steps (PRI2_STEPS, comma list, default t1,e,z2,z3,z5,zb,zp), one game each:
	t1, t2  true run: menu load of pristart, the script autostarts (tas_replayer 1, tas_lockstep 0 + tas_lockstep_auto 1,
	        tas_replayer_level_scripts_early 1, tas_stamina_mapswitch 1, the rest of primain2's start_env), trace pri2_<step>;
	        at the end "tas_editor_dev objects 400" lists the anomalies of the level near the actor.
	e       editor session on tas_test_pri2: prediction (trace pri2_pred, notices, path line), Verify (real pace, trace
	        pri2_live), close discard.
	b       true run of a variant with a bolt thrown at the electra (PRI2_BOLT_LINE: the script line to insert, default
	        BOLT_LINE; PRI2_BOLT_AT: the line number of primain2's [script_event] text it goes before, default the line of
	        BOLT_BEFORE, where the actor's feet are already inside the electra's sphere and the bolt is in hand).
	        Z1 (step e, tas_editor_predict_zones 1): the prediction equals the live run record for record (LIVE_RECORDS
	        records, footer LIVE_FOOTER), strike marks ("zone strike") at MARK_TICKS whose power bands hold the live
	        powers, the frozen event log's "hit by=<zone>" lines on the same ticks, no feet-entry anomaly notice; Verify
	        VERIFIED (health warnings allowed). Tick labels: the live hit record's st is the replayer's tick inside the frame
	        (STRIKE_TICKS 2023, 2223); the frozen world labels the same frame with the session's run cursor, one more (its
	        sample, the first one that shows the hit: MARK_TICKS 2024, 2224). Same frame, same physics (round 2 playtest:
	        frozen affect and hit lines in the same frame as live relative to the cond lines; design section 5). Notes the "zone affect" lines of both worlds (live:
	        CActor::Radius and its parts, the measurement of the body radius constants of core/TasEdZoneBand.h; frozen: the
	        stand-in and the band), the "zone strike" lines, and whether the cut-off notice of strike 1 came (expected only
	        when the Affect tick's feet are more than about 9.735 m from the centre, see the design's Z1).
	z2      Z2: the prediction, then seeks (SEEKS): before the cycle, into the awaking, to both strikes' Affect, landing
	        and the tick after (2022..2024, 2222..2224), into the accumulate, after the cycle and to tick 0 (checkpoint
	        0), each followed by a seek to the end and tas_editor_hash, then an edit before the cycle (EDIT_ITEM added at
	        node EDIT_NODE, it changes the hash) and its undo: every hash but the edit's equals the prediction's and no
	        "checkpoint mismatch" line; then tas_editor_reset (a new boot) and tas_editor_selftest quick (noted per test;
	        E1 fails on this fixture with the switch 0 as well: the reload boot keeps state of the abandoned run, see the
	        notes of the round 2 playtest).
	z3      Z3: tas_editor_predict_zones 0: today's prediction (OLD_RECORDS records, footer OLD_FOOTER, the anomaly notice
	        at OLD_ANOMALY_TICK), no zone strike line.
	z5      Z5: the prediction alone with the switch 1 (after z3, the same game with 0): the game seconds of both are the
	        frozen-world cost of running Pripyat's electras (noted; checked under 1.5 times).
	zb      a bolt the prediction throws into the electra: an editor session of the bolt variant (as step b). Since
	        design 2026-12-07-tas-electra-bolt the bolt is a member of the predicted electra: the prediction marks
	        "the thrown bolt wakes <zone>" (a point mark, log "zone bolt wake"), no longer "a thrown projectile is inside
	        <zone>" (unvouching) nor "zone projectile" (which stay for grenades).
	zp      the pending may-strike record: "tas_editor_dev zone_radius_offset ZP_OFFSET" moves every stand-in radius so that
	        strike 1 falls in the may-strike band (no hit sent at its Affect, decided where it would land); the prediction
	        logs "zone strike ... delivered=0 edge=maystrike" and a "<zone>|nostrike" mark. With checkpoints every
	        ZP_CHECKPOINT_TICKS ticks (one lies between that Affect and its landing for one of them) seeks around the
	        strike and to the end keep the prediction's hash, and no checkpoint mismatch.
	Z4 (the band rule) is the unit test xr_3da/tests/tas_zone_band_test.cpp (build_test.bat tas_zone_band_test).
Measurements: the anomalies near the route (from pristart.sav: name, id, section, position, shapes, max power; the
effective radius from the section's effective_radius), per run the feet-inside ticks of each, the hits on the actor (tick,
power, health/power before and after, velocity before and after, mstate), the end of the script; t1 vs t2 (trace, cond,
hit lines); the prediction vs t1 record by record (first difference, fields, its distance to the first contact/hit).

Environment: TAS_GAME_ROOT, PRI2_OUT (default intermediate/tas_tests/pri_electra), PRI2_STEPS, PRI_DIR, PRI2_RUN_TIMEOUT
(seconds a true run may take after its start, default 150), PRI2_VERIFY_PACE (real or fast, the pace of step e's
Verify, default real), PRI2_Z2_ZONES (tas_editor_predict_zones of step z2, default 1; 0 tells which self-test results
the electras cause).
"""
import math
import os
import re
import shutil
import struct
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import sav_probe  # noqa: E402  (tools/sav_probe.py)
import tas_event_compare as evc  # noqa: E402  (tools/tas_event_compare.py)

NAME = "pri_electra"
ORDER = 993

KEY = "tas_test_pri2"
SAVE = "pristart"
FIELDS = ["tick", "steps", "time", "pos.x", "pos.y", "pos.z", "vel.x", "vel.y", "vel.z", "yaw", "pitch", "mstate",
	"mstate_wishful", "airborne"]
PRI_GID = (2120, 2280)			# the game vertices of l11_pripyat (offline objects of other levels keep their own coordinates)
EFFECTIVE = {"zone_witches_galantine": 0.75}	# effective_radius of the electra sections (gamedata/config/misc)
ZONE = "pri_zone_witches_galantine"
LIVE_RECORDS, LIVE_FOOTER = 2441, "4C59363D"		# the live and true runs of primain2 (playtest 2026-12-06)
STRIKE_TICKS = (2023, 2223)		# the live hit records' st
MARK_TICKS = tuple(t + 1 for t in STRIKE_TICKS)	# the same frames in the frozen world's labels (its samples)
# smallest, largest of the live runs: the four of the playtest 2026-12-06 and three more of the electra build's playtest
# (true run 0.040187/0.210270, real-pace Verify 0.053670/0.196804, fast Verify 0.054709/0.210016) and three of its round 2
# playtest (true run 0.035991/0.210690, real-pace Verify 0.037871/0.194160, fast Verify 0.053350/0.191471) and three of its
# round 3 playtest (true run 0.054548/0.205093, real-pace Verify 0.045148/0.190781, fast Verify 0.046666/0.211113)
LIVE_POWERS = {2023: (0.027042, 0.054709), 2223: (0.183813, 0.211113)}
OLD_RECORDS, OLD_FOOTER, OLD_ANOMALY_TICK = 2428, "8461224A", 2006		# the prediction without the electra
SEEKS = (1990, 2015, 2022, 2023, 2024, 2100, 2222, 2223, 2224, 2300, 0)
# Z2 "an edit before the cycle": item_add then undo at node EDIT_NODE (primain2's airborne() at tick EDIT_TICK, before
# the actor's feet enter the electra at 2006): the edit re-predicts through both strikes from a checkpoint before it, the
# undo again; the edit must change the hash and the undo's hash must equal the prediction's.
EDIT_NODE, EDIT_TICK, EDIT_ITEM = 80, 1958, "+crouch"
BOLT_LINE = "+fire; waitPH(5); -fire;"			# the bolt is the active item on primain2 (zone affect item=bolt)
BOLT_BEFORE = "zone(54.681, -1.498, -96.665"	# a route line about 9 m from the electra's centre (sphere 11.6 m)
ZP_OFFSET = -0.18		# stand-in radii 0.90 / 1.01 / 1.12 m: strike 1 (cut-off radius 1.059 m) only at the largest
ZP_CHECKPOINT_TICKS = (8, 17)		# 2024 and 2224 are multiples of 8, 2023 of 17
ZONE_STRIKE_BIT = 1 << 29
STRIKE_LINE = re.compile(r"^\[tas_editor\] zone strike tick=(\d+) zone=(\S+) power=(\S+) band=(\S+)\.\.(\S+) feet=(\S+) delivered=(\d)(.*)$")
AFFECT_LINE = re.compile(r"^\[tas_event\] st=(-?\d+) zone affect zone=(\S+) d=(\S+) R=(\S+) vis=(\S+) weapon=(\S+) p=(\S+)(.*?) \| w=(\S+)")
HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=([0-9A-F]{8})")
SELFTEST_LINE = re.compile(r"^\[tas_editor\] selftest (E1b?|E2|E3|E4) (PASS|FAIL)(.*)$")
# TasEdSelftest.cpp: "selftest E1 normalized differences: <chunk.field> <chunk.field> ..." (or "none").
E1_DIFF_LINE = re.compile(r"^\[tas_editor\] selftest E1 normalized differences: (.*)$")
# E1's fields on this fixture with the switch 0 (state the in-place reload keeps from the abandoned run), plus
# character.m_disabled, which the switch 1 adds (the abandoned prediction ends in another pose).
E1_BASELINE_PREFIXES = ("physics_objects.joined.", "strafebot.controller", "conditions.g_tas_wound_", "character.m_disabled")
NEAR_ROUTE = 25.0
MC_SPRINT = 1 << 12

SEC_LINE = re.compile(r"^\[tas_test\] pri2 sec (\S+) (begin|end)")
OBJ_LINE = re.compile(r"^\[tas_editor\] object class=(\S+) name=(\S+) section=(\S+) pos=(\S+),(\S+),(\S+) dist=(\S+)")
ACTOR_LINE = re.compile(r"^\[tas_test\] actor tick=(\d+) pos=(\S+) (\S+) (\S+) health=(\S+) power=(\S+)")
INTERESTING = ("[tas_replayer]", "[tas] map switch", "[tas_editor] map switch credit", "[tas_test] TIMEOUT", "[tas_test] ERROR",
	"! start ", "! run ", "* Game ", "Loading saved game", "[tas_editor] verify=", "[tas_editor] path ticks=", "[tas_editor] notice",
	"[tas_editor] live judge", "[tas_test] actor", "[tas_editor] object ", "[tas_editor] objects end", "[tas_editor] open ")
NOISY = ("[tas_replayer] start check object", "[tas_replayer] start check hud")


def hexf(word):
	try:
		return struct.unpack("<f", struct.pack("<I", int(word, 16)))[0]
	except (ValueError, struct.error):
		return None


def zones_in_save(path):
	"""[dict] of every anomaly (section zone_*) of the save: name, id, gid, section, pos, ang, shapes, maxpower."""
	data = sav_probe.unpack(path)
	at, length = sav_probe.find_chunk(data, sav_probe.OBJECT_CHUNK)
	count = struct.unpack_from("<I", data, at)[0]
	at += 4
	out = []
	for _ in range(count):
		n = struct.unpack_from("<H", data, at)[0]
		sp = data[at + 2:at + 2 + n]
		at += 2 + n
		un = struct.unpack_from("<H", data, at)[0]
		at += 2 + un
		p = 2
		section, p = sav_probe.cstr(sp, p, len(sp))
		if not section.startswith("zone_"):
			continue
		name, p = sav_probe.cstr(sp, p, len(sp))
		p += 2
		pos = struct.unpack_from("<fff", sp, p)
		ang = struct.unpack_from("<fff", sp, p + 12)
		p += 26
		oid = struct.unpack_from("<H", sp, p)[0]
		p += 6 + 6
		cds = struct.unpack_from("<H", sp, p)[0]
		p += 2 + cds + 2 + 2		# client data, spawn id, state size
		gid = struct.unpack_from("<H", sp, p)[0]
		p += 18						# graph id, distance, direct control, node id, flags
		_, p = sav_probe.cstr(sp, p, len(sp))	# ini string
		p += 8						# story id, spawn story id
		shapes = []
		for _ in range(sp[p]):
			t = sp[p + 1]
			p += 2
			if t == 0:
				shapes.append(("sphere", struct.unpack_from("<4f", sp, p)))
				p += 16
			else:
				shapes.append(("box", struct.unpack_from("<12f", sp, p)))
				p += 48
		p += 1						# restrictor type
		maxp = struct.unpack_from("<f", sp, p)[0]
		out.append({"name": name, "id": oid, "gid": gid, "section": section, "pos": pos, "ang": ang, "shapes": shapes,
			"maxpower": maxp})
	return out


def run(h, options):
	ec = h.scenario_helper("entry_credit")
	checks = []
	out = os.environ.get("PRI2_OUT") or os.path.join(h.OUT_DIR, NAME)
	steps = [s.strip() for s in os.environ.get("PRI2_STEPS", "t1,e,z2,z3,z5,zb,zp").split(",") if s.strip()]
	src = os.environ.get("PRI_DIR", os.path.expanduser("~/SRMOD-DEVELOPMENT/save_backups/2026-12-06_pri"))
	run_timeout = int(os.environ.get("PRI2_RUN_TIMEOUT", "150"))
	os.makedirs(out, exist_ok=True)
	summary = []

	def note(t):
		summary.append("NOTE " + t)
		print("NOTE " + t, flush=True)

	def check(ok, text):
		checks.append((bool(ok), text))
		summary.append(("PASS " if ok else "FAIL ") + text)
		print(("PASS " if ok else "FAIL ") + text, flush=True)

	script_src = os.path.join(src, "primain2.ltx")
	save_src = os.path.join(src, SAVE + ".sav")
	missing = [p for p in (script_src, save_src) if not os.path.isfile(p)]
	if missing:
		return [(False, "pri_electra: input missing: %s" % ", ".join(missing))]
	raw = h.read_text(script_src)
	if not re.search(r"^script_type = level_reload\s*$", raw, re.M):
		return [(False, "pri_electra: primain2.ltx is not a level_reload script")]
	script_text = re.sub(r"^script_type = level_reload", "script_type = level", raw, count=1, flags=re.M)

	# ---- the anomalies of the save ------------------------------------------------------------------------------------
	zones = [z for z in zones_in_save(save_src) if PRI_GID[0] <= z["gid"] <= PRI_GID[1]]
	note("save zones on l11_pripyat (by game vertex): %d" % len(zones))

	values = dict(ec.USER_VALUES)
	values.update({"tas_stamina_art_regen_true": "1", "tas_lockstep": "0", "tas_lockstep_auto": "1",
		"tas_replayer_level_scripts_early": "1", "tas_stamina_mapswitch": "1", "tas_event_log": "1"})

	saves = h.saves_dir()
	scripts_dir = os.path.join(h.APPDATA, "tas_scripts")
	h.make_dirs(scripts_dir)
	user = os.environ.get("USERNAME", "").lower()
	quick, auto = user + "_quicksave", user + "_autosave"
	aside = tempfile.mkdtemp(prefix="tas_pri2_aside_")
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
		remove_private(quick, auto, "all")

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
		check(not problem, "pri2 game %s: %s" % (test, problem or "ended normally"))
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
		return "@log pri2 sec %s begin\n%s@log pri2 sec %s end\n@flush\n" % (n, body, n)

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
		ev = [l for l in lines if "[tas_event] " in l and (" cond " in l or " hit " in l)]
		with open(os.path.join(out, "%s_events.txt" % label), "w", encoding="utf-8") as f:
			f.write("\n".join(ev) + "\n")
		return got

	def end_of(lines):
		fin = [l for l in lines if l.startswith("[tas_replayer] script finished")]
		stop = [l for l in lines if l.startswith("[tas_replayer] script stopped")]
		to = [l for l in lines if l.startswith("[tas_test] TIMEOUT")]
		return "finished: %s" % fin[0] if fin and not to else ("TIMEOUT: %s" % to[0] if to else ("stopped: %s" % stop[0] if stop else "no end line"))

	# ---- per-run analysis ---------------------------------------------------------------------------------------------
	def rec(tr, t):
		r = tr.rows.get(t)
		if not r or len(r) < 14:
			return None
		f = [hexf(x) for x in r[3:11]]
		return {"pos": f[0:3], "vel": f[3:6], "yaw": f[6], "pitch": f[7], "mstate": int(r[11]), "wish": int(r[12]),
			"air": int(r[13])}

	def hspeed(v):
		return math.hypot(v[0], v[2])

	def fmt_rec(r):
		if not r:
			return "-"
		return "pos=(%.3f %.3f %.3f) vel=(%.3f %.3f %.3f) h=%.3f yaw=%.4f ms=%d wish=%d%s air=%d" % (tuple(r["pos"]) + tuple(r["vel"])
			+ (hspeed(r["vel"]), r["yaw"], r["mstate"], r["wish"], "(sprint)" if r["wish"] & MC_SPRINT else "", r["air"]))

	def events(lines, tag, kinds):
		return ec.world_run(lines, tag, kinds=kinds)

	def route_zones(tr):
		"""The save's zones that come within NEAR_ROUTE of the trace's feet points, with the feet-inside spans."""
		ticks = sorted(tr.rows)
		pts = [(t, rec(tr, t)["pos"]) for t in ticks if rec(tr, t)]
		found = []
		for z in zones:
			sph = [s[1] for s in z["shapes"] if s[0] == "sphere"]
			c = z["pos"]
			best = min(((math.dist(p, c), t) for t, p in pts), default=(1e9, -1))
			if best[0] > NEAR_ROUTE + max([s[3] for s in sph] or [0]):
				continue
			spans, inside_from = [], None
			for t, p in pts:
				ins = any(math.dist(p, (c[0] + s[0], c[1] + s[1], c[2] + s[2])) < s[3] + 0.01 for s in sph)
				if ins and inside_from is None:
					inside_from = t
				if not ins and inside_from is not None:
					spans.append((inside_from, t - 1))
					inside_from = None
			if inside_from is not None:
				spans.append((inside_from, ticks[-1]))
			found.append((z, best, spans))
		return found

	def analyse(label, tr, lines, tag):
		"""Notes of the anomalies on the route and the anomaly hits of one run; returns the hit list."""
		conds = {e.st: e for e in events(lines, tag, ("cond",))}
		hits = events(lines, tag, ("hit",))
		with open(os.path.join(out, "%s_route_zones.txt" % label), "w", encoding="utf-8") as f:
			for z, best, spans in route_zones(tr):
				reff = None
				if z["shapes"] and z["shapes"][0][0] == "sphere" and z["section"] in EFFECTIVE:
					reff = z["shapes"][0][1][3] * EFFECTIVE[z["section"]]
				t = ("%s zone %s id=%d section=%s pos=(%.3f %.3f %.3f) shapes=%s maxpower=%.4f eff_radius=%s nearest=%.2f m at tick %d "
					"feet-inside spans=%s" % (label, z["name"], z["id"], z["section"], z["pos"][0], z["pos"][1], z["pos"][2],
						["%s(%s)" % (s[0], ",".join("%.3f" % v for v in s[1])) for s in z["shapes"]], z["maxpower"],
						("%.3f" % reff) if reff else "-", best[0], best[1], spans or "none"))
				note(t)
				f.write(t + "\n")
		zc = {z["name"]: z for z in zones}
		hit_rows = []
		for e in hits:
			st, by, power = e.st, e.field("by"), float(e.field("power") or 0)
			z = zc.get(by)
			r0, r1, r2, r5 = rec(tr, st - 1), rec(tr, st), rec(tr, st + 1), rec(tr, st + 5)
			c0, c1, c2 = conds.get(st - 1), conds.get(st), conds.get(st + 1)
			dist = math.dist(r1["pos"], z["pos"]) if (z and r1) else None
			extra = ""
			if z and dist is not None and z["section"] in EFFECTIVE and z["maxpower"] > 0:
				reff = z["shapes"][0][1][3] * EFFECTIVE[z["section"]]
				frac = max(0.0, 1.0 - power / z["maxpower"])
				d_eff = reff * math.sqrt(frac)
				extra = " eff_radius=%.3f implied_d=%.3f implied_actor_radius=%.3f" % (reff, d_eff, dist - d_eff)
			hp = lambda c, k: float(c.field(k)) if c and c.field(k) else float("nan")
			t = ("%s hit st=%d by=%s type=%s power=%.6f impulse=%s dist_feet_centre=%s%s | health %.7f -> %.7f -> %.7f (d %.7f) power %.7f -> %.7f -> %.7f (d %.7f)"
				% (label, st, by, e.field("type"), power, e.field("impulse"), ("%.3f" % dist) if dist is not None else "-", extra,
					hp(c0, "health"), hp(c1, "health"), hp(c2, "health"), hp(c1, "health") - hp(c0, "health"),
					hp(c0, "power"), hp(c1, "power"), hp(c2, "power"), hp(c1, "power") - hp(c0, "power")))
			note(t)
			for k, r in (("st-1", r0), ("st", r1), ("st+1", r2), ("st+5", r5)):
				note("%s hit st=%d   %s %s" % (label, st, k, fmt_rec(r)))
			hit_rows.append((st, by, power))
		zh = [x for x in hit_rows if "zone" in (x[1] or "")]
		note("%s anomaly hits: %d at ticks %s; other hits: %d" % (label, len(zh), [x[0] for x in zh], len(hit_rows) - len(zh)))
		# health / power over the run's end
		last = max(conds) if conds else None
		if last is not None:
			note("%s cond first st=%d health=%s power=%s; last st=%d health=%s power=%s" % (label, min(conds), conds[min(conds)].field("health"),
				conds[min(conds)].field("power"), last, conds[last].field("health"), conds[last].field("power")))
		return hit_rows

	def objects(label, lines):
		obj = [mm.groups() for mm in (OBJ_LINE.match(l) for l in lines) if mm]
		an = [o for o in obj if o[0] == "anomaly"]
		with open(os.path.join(out, "%s_objects.txt" % label), "w", encoding="utf-8") as f:
			f.write("\n".join(" ".join(o) for o in obj) + "\n")
		for o in an[:25]:
			note("%s online anomaly %s section=%s pos=(%s %s %s) dist_from_end=%s" % (label, o[1], o[2], o[3], o[4], o[5], o[6]))
		return an

	def diff_fields(a, b, limit=None):
		ticks = sorted(set(a.rows) | set(b.rows)) if limit is None else range(limit)
		for t in ticks:
			fa, fb = a.rows.get(t), b.rows.get(t)
			if fa == fb:
				continue
			if fa is None or fb is None:
				return t, [("record", "-" if fa is None else "present", "-" if fb is None else "present")]
			return t, [(FIELDS[i] if i < len(FIELDS) else "f%d" % i, fa[i], fb[i]) for i in range(min(len(fa), len(fb))) if fa[i] != fb[i]]
		return None

	def compare(la, ta, lb, tb, lines_a=None, tag_a=None, lines_b=None, tag_b=None):
		if not (ta and ta.exists and tb and tb.exists):
			note("compare %s vs %s: a trace is missing" % (la, lb))
			return None
		d = diff_fields(ta, tb)
		if d is None:
			note("compare %s vs %s: traces identical (%s / %s records, footer %s / %s)" % (la, lb, ta.records, tb.records, ta.footer, tb.footer))
		else:
			ra, rb = rec(ta, d[0]), rec(tb, d[0])
			note("compare %s vs %s: records %s / %s; first difference at tick %d: %s" % (la, lb, ta.records, tb.records, d[0],
				"; ".join("%s %s vs %s" % ((x[0],) + tuple(("%.6f" % hexf(v)) if (len(v) == 8 and x[0] not in ("tick", "steps", "time", "mstate", "mstate_wishful", "airborne") and hexf(v) is not None) else v for v in x[1:])) for x in d[1])))
			note("  %s @%d %s" % (la, d[0], fmt_rec(ra)))
			note("  %s @%d %s" % (lb, d[0], fmt_rec(rb)))
			with open(os.path.join(out, "diff_%s_%s.txt" % (la, lb)), "w", encoding="utf-8") as f:
				for t in range(max(0, d[0] - 5), max(ta.records or 0, tb.records or 0)):
					f.write("%5d %s\n      %s\n" % (t, fmt_rec(rec(ta, t)), fmt_rec(rec(tb, t))))
			# the size of the divergence over the run
			for t in sorted(set([d[0] + k for k in (1, 5, 10, 25, 50, 100, 200, 400)] + [min(ta.records or 0, tb.records or 0) - 1])):
				ra, rb = rec(ta, t), rec(tb, t)
				if ra and rb:
					note("  delta @%d: pos %.4f m, hspeed %s %.3f vs %s %.3f, yaw %.5f vs %.5f" % (t, math.dist(ra["pos"], rb["pos"]),
						la, hspeed(ra["vel"]), lb, hspeed(rb["vel"]), ra["yaw"], rb["yaw"]))
		if lines_a is not None and lines_b is not None:
			for kinds in (("cond",), ("hit",)):
				ca, cb = events(lines_a, tag_a, kinds), events(lines_b, tag_b, kinds)
				dc = evc.compare_events(ca, cb)
				note("%s %s vs %s (%d / %d lines): %s" % (kinds[0], la, lb, len(ca), len(cb), dc[1].replace("\n", " |") if dc else "equal"))
		return d

	# ---- steps ----------------------------------------------------------------------------------------------------------
	def true_run(label, text):
		install(text)
		n = "pri2_" + label
		stale(n)
		body = ("tas_trace %s\nstart server(%s/single/alife/load) client(localhost)\n@wait_script_start\n@actor\n@timeout %d\n"
			"@wait_script_actor\n@wait_frames 10\n@actor\ntas_editor_dev objects 400\n@flush\n" % (n, SAVE, run_timeout))
		t = "@log pri2 test begin\n@timeout 600\n@wait_menu\n" + sec(label, body) + "@log pri2 test end\n@flush\nquit\n"
		r = go("pri2_" + label, t, 1200)
		lines = r.log_lines
		key_lines(label, lines)
		tr = ec.Trace(keep(n))
		end = end_of(lines)
		credit = [l for l in lines if l.startswith("[tas] map switch")]
		note("%s: end %s; trace %s records footer %s; credit lines %s" % (label, end, tr.records, tr.footer, credit or "none"))
		for l in lines:
			mm = ACTOR_LINE.match(l)
			if mm:
				note("%s actor tick=%s pos=(%.3f %.3f %.3f) health=%.7f power=%.7f" % ((label, mm.group(1)) + tuple(hexf(mm.group(i)) for i in range(2, 7))))
		objects(label, lines)
		hits = analyse(label, tr, lines, "tr")
		res[label] = {"tr": tr, "lines": lines, "end": end, "hits": hits}
		clear_installed()
		remove_private(quick, auto, "all", "tas_startworld_" + KEY)

	def editor():
		install(script_text)
		pred, live = "pri2_pred", "pri2_live"
		stale(pred, live)
		t = "@log pri2 test begin\n@timeout 3300\n@wait_menu\n"
		t += sec("pred", "tas_editor_open %s\n@wait editor edit\n@flush\n@wait_ms 2500\ntas_editor_dump\ntas_editor_hash\n"
			"tas_editor_notices\ntas_editor_export_trace %s\n@flush\n" % (KEY, pred))
		t += sec("live", "tas_editor_verify_pace " + os.environ.get("PRI2_VERIFY_PACE", "real") + "\ntas_editor_verify\n@wait editor live\n@wait editor edit\ntas_editor_dump\n"
			"tas_editor_notices\ntas_editor_export_trace %s live\n@flush\n" % live)
		t += "tas_editor_close discard\n@wait_menu\n@log pri2 test end\n@flush\nquit\n"
		r = go("pri2_e", t, 3600)
		lines = r.log_lines
		secs = sections(lines)
		pl, ll = secs.get("pred", []), secs.get("live", [])
		key_lines("e", lines)
		tp, tl = ec.Trace(keep(pred)), ec.Trace(keep(live))
		pth, ver = ec.last_path(pl), ec.last_verify(ll)
		path_lines = [l for l in lines if l.startswith("[tas_editor] path ticks=")]
		note("e prediction path line: %s" % (path_lines[0] if path_lines else "none"))
		note("e after verify path line: %s" % (path_lines[-1] if path_lines else "none"))
		note("e verify: %s" % (ver or "none"))
		for l in lines:
			if l.startswith("[tas_editor] live judge") or l.startswith("[tas_editor] notices ") or l.startswith("[tas] map switch") \
					or l.startswith("[tas_editor] map switch credit"):
				note("e log: " + l[:400])
		ns = ec.notices(pl)
		for n in ns:
			note("e prediction notice tick=%d bits=%s unvouching=%s reason=%s" % n)
		note("e traces pred %s/%s live %s/%s" % (tp.records, tp.footer, tl.records, tl.footer))
		pred_hits = analyse("pred", tp, pl, "fz")
		live_hits = analyse("live", tl, ll, "lv")
		res["e"] = {"tp": tp, "tl": tl, "pred": pl, "live": ll, "notices": ns, "seconds": r.seconds}
		clear_installed()
		# ---- Z1 ----
		check(tp.records == LIVE_RECORDS and tp.footer == LIVE_FOOTER, "Z1 prediction trace %s records footer %s (live %d %s)" % (
			tp.records, tp.footer, LIVE_RECORDS, LIVE_FOOTER))
		d = diff_fields(tp, tl) if (tp.exists and tl.exists) else ("missing",)
		check(d is None, "Z1 prediction equals the live run record for record%s" % ("" if d is None else ": first difference %s" % (d[0],)))
		strikes = [n for n in ns if int(n[1], 16) & ZONE_STRIKE_BIT]
		for st in MARK_TICKS:
			got = [x for x in strikes if x[0] == st]
			check(bool(got), "Z1 strike mark at tick %d (%s)" % (st, got[0][3] if got else "none; marks at %s" % [x[0] for x in strikes]))
			check(any(x[0] == st and ZONE in (x[1] or "") for x in pred_hits), "Z1 frozen event log: hit by %s at st %d (%s)" % (
				ZONE, st, [(x[0], x[1]) for x in pred_hits]))
		check([x[0] for x in live_hits if ZONE in (x[1] or "")] == list(STRIKE_TICKS), "Z1 live hits by %s at st %s (%s)" % (
			ZONE, list(STRIKE_TICKS), [(x[0], x[1]) for x in live_hits]))
		lines_s = [mm.groups() for mm in (STRIKE_LINE.match(l) for l in pl) if mm]
		for g in lines_s:
			note("Z1 zone strike line: tick=%s zone=%s power=%s band=%s..%s feet=%s delivered=%s%s" % g)
		for live_st, st in zip(STRIKE_TICKS, MARK_TICKS):
			g = [x for x in lines_s if int(x[0]) == st and x[6] == "1"]
			if not g:
				check(False, "Z1 zone strike line at tick %d" % st)
				continue
			lo, hi = float(g[0][3]), float(g[0][4])
			live_lo, live_hi = LIVE_POWERS[live_st]
			check(lo <= live_lo and live_hi <= hi, "Z1 strike %d: band %.6f..%.6f holds the live powers %.6f..%.6f" % (st, lo, hi, live_lo, live_hi))
		anomaly = [n for n in ns if "enters an anomaly" in n[3]]
		check(not anomaly, "Z1 no feet-entry anomaly notice (%s)" % (anomaly or "none"))
		cut = [n for n in ns if "near its cut-off" in n[3]]
		note("Z1 cut-off notices: %s" % (cut or "none"))
		check(ver is not None and "verify=VERIFIED" in ver, "Z1 Verify: %s" % ver)
		for l in pl + ll:
			mm = AFFECT_LINE.match(l)
			if mm:
				note("Z1 affect w=%s st=%s zone=%s d=%s R=%s vis=%s weapon=%s p=%s%s" % (mm.group(9), mm.group(1), mm.group(2), mm.group(3),
					mm.group(4), mm.group(5), mm.group(6), mm.group(7), mm.group(8)))
		note("Z1 live hits %s" % [(x[0], x[1], x[2]) for x in live_hits])

	def editor_game(label, zones, body, text=None):
		"""One editor game on tas_test_pri2 with tas_editor_predict_zones zones; returns (game, lines of section label)."""
		install(text or script_text)
		t = "@log pri2 test begin\n@timeout 3300\n@wait_menu\n" + sec(label, "tas_editor_open %s\n@wait editor edit\n@flush\n@wait_ms 2500\n%s" % (KEY, body))
		t += "tas_editor_close discard\n@wait_menu\n@log pri2 test end\n@flush\nquit\n"
		r = go("pri2_" + label, t, 3600, zones)
		secs = sections(r.log_lines)
		key_lines(label, r.log_lines)
		clear_installed()
		return r, secs.get(label, [])

	def seek_part():
		body = "tas_editor_dump\ntas_editor_hash\n"
		for t in SEEKS:
			body += "tas_editor_seek %d\n@wait_frames 3\n@wait editor edit\ntas_editor_seek 100000\n@wait_frames 3\n@wait editor edit\ntas_editor_hash\n" % t
		end_wait = "@wait_frames 3\n@wait editor edit\ntas_editor_seek 100000\n@wait_frames 3\n@wait editor edit\n"
		body += "@log pri2 z2 edit begin\ntas_editor_item_add %d %s\n%stas_editor_hash\n@log pri2 z2 edit end\ntas_editor_undo\n%stas_editor_hash\n" % (
			EDIT_NODE, EDIT_ITEM, end_wait, end_wait)
		body += "tas_editor_checkpoints\ntas_editor_reset\n@wait_frames 3\n@wait editor edit\ntas_editor_hash\n"
		body += "tas_editor_selftest quick\n@wait_frames 3\n@wait editor edit\ntas_editor_hash\ntas_editor_notices\n@flush\n"
		r, lines = editor_game("z2", os.environ.get("PRI2_Z2_ZONES", "1"), body)
		eb = lines.index("[tas_test] pri2 z2 edit begin") if "[tas_test] pri2 z2 edit begin" in lines else -1
		ee = lines.index("[tas_test] pri2 z2 edit end") if "[tas_test] pri2 z2 edit end" in lines else -1
		node = [l for l in lines if l.startswith("[tas_editor] node %d " % EDIT_NODE)]
		check(bool(node) and (" tick=%d " % EDIT_TICK) in node[0], "Z2 edit node %d is at tick %d (%s)" % (EDIT_NODE, EDIT_TICK,
			node[0] if node else "no node line"))
		edit_part = lines[eb:ee] if 0 <= eb < ee else []
		edited = [mm.groups() for mm in (HASH_LINE.match(l) for l in edit_part) if mm]
		restored = [l for l in edit_part if l.startswith("[tas_editor] checkpoint restored")]
		note("Z2 edit %s at node %d: hash %s, %s" % (EDIT_ITEM, EDIT_NODE, edited, restored or "no checkpoint restored line"))
		hashes = [mm.groups() for i, mm in enumerate(HASH_LINE.match(l) for l in lines) if mm and not eb <= i < ee]
		note("Z2 hashes: %s" % hashes)
		check(len(edited) == 1 and bool(hashes) and edited[0] != hashes[0], "Z2 the edit before the cycle changes the path (%s against %s)" % (
			edited, hashes[:1]))
		check(len(hashes) >= len(SEEKS) + 4 and len(set(hashes)) == 1, "Z2 every seek, the undone edit, the reset and the self-test keep the path (%d hash lines, %d values)" % (
			len(hashes), len(set(hashes))))
		mism = [l for l in lines if "checkpoint mismatch" in l]
		check(not mism, "Z2 no checkpoint mismatch (%s)" % (mism[:3] or "none"))
		cks = [l for l in lines if l.startswith("[tas_editor] checkpoints count=")]
		note("Z2 %s" % (cks[-1] if cks else "no checkpoints line"))
		st = [mm.groups() for mm in (SELFTEST_LINE.match(l) for l in lines) if mm]
		for g in st:
			note("Z2 selftest %s %s%s" % g)
		# E1 compares a reload boot's start with the first boot's; on this fixture it fails with the switch 0 as well
		# (physics_objects.joined, strafebot.controller: state the in-place reload keeps from the abandoned run), so it
		# is noted, and the other tests are checked.
		check(bool(st) and all(g[1] == "PASS" for g in st if not g[0].startswith("E1")), "Z2 self-test E2-E4 %s" % (
			[g[0] + " " + g[1] for g in st] or "no lines"))
		note("Z2 self-test E1: %s" % ([g[0] + " " + g[1] for g in st if g[0].startswith("E1")] or "no line"))
		# E1 against its baseline (review round 3): the fields that differ with the switch 0 on this fixture, plus
		# character.m_disabled (seen with the switch 1 only). Any other field, a zones.* one above all, fails: an
		# electra-caused leak into the reload boot's start state.
		e1_fields = set()
		for l in lines:
			mm = E1_DIFF_LINE.match(l)
			if mm and mm.group(1) != "none":
				e1_fields.update(mm.group(1).split())
		e1_new = sorted(f for f in e1_fields if not f.startswith(E1_BASELINE_PREFIXES))
		note("Z2 self-test E1 differing fields: %s" % (sorted(e1_fields) or "none"))
		check(not e1_new, "Z2 self-test E1 differs only in its baseline fields (new: %s)" % (e1_new or "none"))

	def zones_off():
		stale("pri2_off")
		r, lines = editor_game("z3", "0", "tas_editor_dump\ntas_editor_hash\ntas_editor_notices\ntas_editor_export_trace pri2_off\n@flush\n")
		to = ec.Trace(keep("pri2_off"))
		ns = ec.notices(lines)
		note("Z3 trace %s/%s, game %.1f s" % (to.records, to.footer, r.seconds))
		check(to.records == OLD_RECORDS and to.footer == OLD_FOOTER, "Z3 switch 0: trace %s records footer %s (expected %d %s)" % (
			to.records, to.footer, OLD_RECORDS, OLD_FOOTER))
		check(any(n[0] == OLD_ANOMALY_TICK and "enters an anomaly" in n[3] for n in ns), "Z3 switch 0: anomaly notice at %d (%s)" % (
			OLD_ANOMALY_TICK, [n[0] for n in ns if "anomaly" in n[3]]))
		check(not [l for l in lines if STRIKE_LINE.match(l)], "Z3 switch 0: no zone strike line")
		res["z3"] = {"seconds": r.seconds}

	def zones_cost():
		r, lines = editor_game("z5", "1", "tas_editor_dump\ntas_editor_hash\n@flush\n")
		res["z5"] = {"seconds": r.seconds}
		off = res.get("z3", {}).get("seconds")
		note("Z5 prediction game with the electras %.1f s, without %s s" % (r.seconds, ("%.1f" % off) if off else "-"))
		if off:
			check(r.seconds < 1.5 * off, "Z5 the electras' cost: %.1f s against %.1f s without" % (r.seconds, off))

	def bolt_text():
		"""primain2 with the bolt line inserted (PRI2_BOLT_LINE before [script_event] line PRI2_BOLT_AT, default BOLT_LINE
		before the line of BOLT_BEFORE), or None when the default line is not found."""
		line = os.environ.get("PRI2_BOLT_LINE") or BOLT_LINE
		ls = script_text.split("\n")
		ev = next(i for i, l in enumerate(ls) if l.strip() == "[script_event]")
		at = int(os.environ.get("PRI2_BOLT_AT", "0"))
		if at <= 0:
			found = [i for i, l in enumerate(ls) if l.startswith(BOLT_BEFORE)]
			if not found:
				return None
			at = found[0] - ev
		ls.insert(ev + at, line)
		note("bolt variant: %r before [script_event] line %d" % (line, at))
		return "\n".join(ls)

	def bolt_editor():
		text = bolt_text()
		if text is None:
			check(False, "zb the route line %r is not in primain2" % BOLT_BEFORE)
			return
		r, lines = editor_game("zb", "1", "tas_editor_dump\ntas_editor_notices\n@flush\n", text)
		ns = ec.notices(lines)
		for n in ns:
			note("zb notice tick=%d bits=%s unvouching=%s reason=%s" % n)
		proj = [l for l in lines if l.startswith("[tas_editor] zone projectile")]
		note("zb %d zone projectile lines, first %s" % (len(proj), proj[0] if proj else "-"))
		wake = [l for l in lines if l.startswith("[tas_editor] zone bolt wake")]
		note("zb %d zone bolt wake lines, first %s" % (len(wake), wake[0] if wake else "-"))
		throws = [l for l in lines if "phys ghost" in l]
		note("zb ghost lines: %s" % (throws[:3] or "none"))
		check(not any("thrown projectile is inside" in n[3] for n in ns) and not proj,
			"zb a bolt the prediction throws into the electra no longer unvouches the path (design 2026-12-07-tas-electra-bolt, B4)")
		check(wake and any("the thrown bolt wakes" in n[3] for n in ns), "zb the bolt wakes the electra: a wake mark and a zone bolt wake line")

	def may_strike():
		body = "tas_editor_dump\ntas_editor_hash\ntas_editor_notices\n"
		for k, ticks in enumerate(ZP_CHECKPOINT_TICKS):
			if k:
				body += "tas_editor_checkpoint_ticks %d\ntas_editor_reset\n@wait_frames 3\n@wait editor edit\ntas_editor_hash\n" % ticks
			for t in (2015, 2022, 2023, 2024, 2025):
				body += "tas_editor_seek %d\n@wait_frames 3\n@wait editor edit\ntas_editor_seek 100000\n@wait_frames 3\n@wait editor edit\ntas_editor_hash\n" % t
			body += "tas_editor_checkpoints\n"
		body += "@flush\n"
		# The offset and the first checkpoint interval are set before the open (both act from the boot's freeze).
		install(script_text)
		t = "@log pri2 test begin\n@timeout 3300\n@wait_menu\ntas_editor_dev zone_radius_offset %.3f\ntas_editor_checkpoint_ticks %d\n" % (
			ZP_OFFSET, ZP_CHECKPOINT_TICKS[0])
		t += sec("zp", "tas_editor_open %s\n@wait editor edit\n@flush\n@wait_ms 2500\n%s" % (KEY, body))
		t += "tas_editor_close discard\n@wait_menu\ntas_editor_dev zone_radius_offset 0\ntas_editor_checkpoint_ticks 25\n@log pri2 test end\n@flush\nquit\n"
		r = go("pri2_zp", t, 3600)
		lines = sections(r.log_lines).get("zp", [])
		key_lines("zp", r.log_lines)
		clear_installed()
		ms = [mm.groups() for mm in (STRIKE_LINE.match(l) for l in lines) if mm]
		for g in ms:
			note("zp zone strike line: tick=%s zone=%s power=%s band=%s..%s feet=%s delivered=%s%s" % g)
		check(any(g[6] == "0" and "edge=maystrike" in g[7] for g in ms), "zp a strike in the may-strike band (delivered=0 edge=maystrike)")
		ns = ec.notices(lines)
		check(any("may strike the actor" in n[3] or "near its cut-off" in n[3] for n in ns), "zp the nostrike mark or the cut-off notice (%s)" % (
			[(n[0], n[3]) for n in ns if "strike" in n[3]] or "none"))
		hashes = [mm.groups() for mm in (HASH_LINE.match(l) for l in lines) if mm]
		note("zp hashes: %s" % hashes)
		check(len(hashes) >= 2 * 5 + 2 and len(set(hashes)) == 1, "zp seeks around the may-strike keep the path (%d hash lines, %d values)" % (
			len(hashes), len(set(hashes))))
		mism = [l for l in lines if "checkpoint mismatch" in l]
		check(not mism, "zp no checkpoint mismatch (%s)" % (mism[:3] or "none"))

	def bolt():
		text = bolt_text()
		if text is None:
			check(False, "b the route line %r is not in primain2" % BOLT_BEFORE)
			return
		with open(os.path.join(out, "script_bolt.ltx"), "w", encoding="utf-8") as f:
			f.write(text)
		true_run("b", text)

	try:
		for s in steps:
			note("step " + s)
			fn = {"t1": lambda: true_run("t1", script_text), "t2": lambda: true_run("t2", script_text),
				"t3": lambda: true_run("t3", script_text), "e": editor, "b": bolt, "z2": seek_part, "z3": zones_off,
				"z5": zones_cost, "zb": bolt_editor, "zp": may_strike}.get(s)
			if fn is None:
				check(False, "pri_electra: unknown step " + s)
				continue
			fn()
		T1, T2, E = res.get("t1"), res.get("t2"), res.get("e")
		if T1 and T2:
			d = compare("t1", T1["tr"], "t2", T2["tr"], T1["lines"], "tr", T2["lines"], "tr")
			note("determinism t1 vs t2: %s" % ("identical traces" if d is None else "differs at tick %d" % d[0]))
		if E and T1:
			compare("pred", E["tp"], "t1", T1["tr"], E["pred"], "fz", T1["lines"], "tr")
			compare("live", E["tl"], "t1", T1["tr"], E["live"], "lv", T1["lines"], "tr")
			compare("pred", E["tp"], "live", E["tl"], E["pred"], "fz", E["live"], "lv")
		if res.get("b") and T1:
			compare("t1", T1["tr"], "b", res["b"]["tr"], T1["lines"], "tr", res["b"]["lines"], "tr")
	finally:
		clear_installed()
		remove_private("tas_startworld_" + KEY)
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
