"""A dead body's ragdoll settles and sleeps in the frozen world as live (design
2026-12-01-tas-corpse-ragdoll-prediction, 10.2; branch feat-tas-corpse-ragdoll-prediction).

Inputs, only read: the user's save radarstart.sav (<TAS_USER_APPDATA>/savedgames) and the header of the user's script
radmain.ltx (<TAS_USER_APPDATA>/tas_scripts). The save loads five dead stalkers fresh (no saved bones): their ragdolls
are awake at the editor's freeze and settle by themselves. The main one is rad_stalker_dead (id 10822), about 138 m from
the start zone.

Synthetic projects (named as such; cleanup() removes them), each radmain's [script_stats] with save_name =
tas_test_radmain and a synthetic [script_event]; the actor stands at the start:
	tas_test_settle700   "waitPH(700)"
	tas_test_settle1400  "waitPH(1400)" (the checkpoint bytes once every corpse sleeps; the live runs)
	tas_test_settle_pz   "waitPH(100); pause; waitMS(500); pause; waitPH(600)": paused frames run no ramp (4.2)
The console values are frozen_corpse_use's CONFIG (the user's), checkpoints every 25 ticks, level scripts off.

One game start:
1. settle700 opened: tas_editor_physics_dump at the takeover (seek 0), at tick 1 and at 700, notices, checkpoints line.
   The sleep tick per ragdoll from its ramp line: the ramp runs one update of 0.01 s per tick from tick 1 (the first
   update has delta 0) and one more after the sleep (4.2), so the step that put it to sleep is
   S = round((skel_remain(tick 1) - skel_remain(700)) / 0.01); valid when it is asleep at 700 (active=0, proc=0).
   Dumps after seeks to BRACKET (250..262) confirm it: the first dump with active=0 is at S, every earlier one awake.
   Measured 2026-12-02: rad_stalker_dead S=256 (the other four 192, 256, 221, 192); live the same.
2. Seek re-run equality: with checkpoints on, seeks to 60 (before every sleep), 160 (inside the window), 410 (after);
   each followed by a seek to 700 and a dump there (the re-run from the restore crosses the checkpoints, which compare);
   then checkpoints off (a seek re-runs from a reload) to 160 and to 700 with dumps. Every dump at 700 equals the first
   run's (every "phys" line, binder/lua lines left out), dumps at 160 equal each other, and the log has no "re-run
   differs", checkpoint suspect or mismatch line.
3. Notices: settle700 has no notice that names a corpse, no bit 0, no bit 24, and no "phys influenced" line.
4. settle1400: checkpoints line (bytes per checkpoint once every corpse sleeps = (bytes1400 - bytes700) /
   (count1400 - count700)), the last "phys checkpoint ... ragdolls_awake=" lines.
5. settle_pz: the corpse's skel_remain and sleep tick equal settle700's (the paused frames run no ramp).
6. Live (tas_editor_verify, real pace) of settle1400 twice, one physics dump each LIVE_DUMP_MS (7 s) of wall time after
   the live run's ticks begin ("@wait editor live": the reload is over; "@wait_level": the precache, whose frames run no
   tick, is over), so at about tick 700 of 100 per second: after every sleep and after tick 400, before the end at 1400
   (the dump's Lua part perturbs a live run, so only one): per ragdoll the live sleep
   tick (same formula), cbits, root position, joint angles; printed against the frozen dump at 700 and against each
   other. Checked: both worlds sleep before tick 1300 with the NC bit 0x20 set; equal sleep ticks and poses are printed
   (design 10.2 step 2: anything but "both sleep before 1300" is reported, not failed). Measured 2026-12-02: equal
   sleep step, and root position, joint angles and ramp equal at the printed decimals (4) in both live runs and the
   prediction.
The re-run comparisons of step 2 compare every "phys" line (bones as hexadecimal bits, the ragdoll_state line's hashes of
the whole shell state and of every bone), with pred_ms, processing=, shell_hold= and extra_hold= masked: pred_ms is a raw
clock stamp, and the processing counters may legitimately differ for a tick around a sleep and after a restore (design 8;
proc= carries the gate). The reload re-run (rl_*) is another load of the save: a fresh corpse's state at the freeze can
differ between loads of one session (measured on barplate, design 11), which radarstart's corpses have not shown.
Not covered here: the R4 point notice (bit 24) for a touch of a still-settling corpse (the nearest corpse is about 138 m
from the start and sleeps at tick 256: no route reaches it in time; the unit tests carry the rule), the asleep join at
the freeze (pending= is 0 on this save; it is printed), and a level-start save with several corpses.
"""
import os
import re

NAME = "frozen_corpse_settle"
ORDER = 99

SAVE = "tas_test_radmain"
USER_SAVE = "radarstart"
USER_SCRIPT = "radmain.ltx"
K700 = "tas_test_settle700"
K1400 = "tas_test_settle1400"
KPZ = "tas_test_settle_pz"
CORPSE_ID = 10822					# rad_stalker_dead in radarstart.sav
RADIUS = 400
END = 700
NC_BIT = 0x20
RAGDOLL_BIT = 0x100
SEEKS = (60, 160, 410)
LIVE_DUMP_MS = 7000				# wall time from the live run's first tick (after its reload and precache) to its dump: about tick 700
SLEEP_LIMIT = 1300
BRACKET = range(250, 263)			# dumps around the expected sleep step of rad_stalker_dead (256 measured on 2026-12-02)

OBJECT_LINE = re.compile(r"^\[tas_editor\] phys id=(\d+) name=(\S+) class=(.*?) active=(\d) sim=(\d) joinable=(\d) pos=(\S+) (\S+) (\S+) cbits=0x([0-9a-f]+)$")
JOINT_LINE = re.compile(r"^\[tas_editor\] phys joint id=(\d+) bone=(\S+) type=(\S+) axes=\d+ angle=(\S+) ")
RAGDOLL_LINE = re.compile(r"^\[tas_editor\] phys ragdoll id=(\d+) resist=(\S+) skin_mu=(\S+) skel_remain=(\S+) skin_remain=(\S+) skin_remain_wound=(\S+) "
	r"wounded=(\d) pred_set=(\d) pred_ms=(\d+) processing=(\d) shell_hold=(-?\d+) extra_hold=(\d) proc=(\S) influenced=(\S) legacy=(\S) touched=(\S)$")
BONES_LINE = re.compile(r"^\[tas_editor\] phys bones id=(\d+) bone=(\S+) xform=(.*)$")
FREEZE_LINE = re.compile(r"^\[tas_editor\] phys freeze .* ragdolls=(\d+) pending=(\d+)$")
CKPT_LINE = re.compile(r"^\[tas_editor\] phys checkpoint tick=(\d+) ragdolls=(\d+) ragdolls_awake=(\d+)$")
COUNT_LINE = re.compile(r"^\[tas_editor\] checkpoints count=(\d+) bytes=(\d+) ")
PRED_MS = re.compile(r"pred_ms=\d+")
# The processing counters of a ragdoll line (design 8: they may differ for a tick around a sleep and after a restore).
HOLDS = re.compile(r"\b(processing|shell_hold|extra_hold)=-?\d+")
INFLUENCED_LINE = re.compile(r"^\[tas_editor\] phys influenced ")
FOREIGN_LINE = re.compile(r"^\[tas_editor\] phys foreign contact ")
NOTICE_LINE = re.compile(r"^\[tas_editor\] notice tick=(\d+) bits=([0-9a-f]+) unvouching=(\d) reason=(.*)$")
DIFFERS_LINE = re.compile(r"^\[tas_editor\] (warning: re-run differs|checkpoint (suspect(ed|ion)|mismatch))")
FEEL_TOUCH = "m_feel_touch"
NOTICE_SHELL = 1 << 0
NOTICE_SETTLING = 1 << 24

TEST = """@log settle run begin
@timeout 1500
@wait_menu
%(body)s@log settle run end
@flush
quit
"""


def dump_block(label, tick):
	return "tas_editor_seek %d\n@wait_frames 3\n@wait editor edit\n@log settle %s begin\ntas_editor_physics_dump %d\n@log settle %s end\n@flush\n" % (
		tick, label, RADIUS, label)


def project(user_text, event):
	"""radmain's [script_stats] with save_name = SAVE and the synthetic event; the [editor] section dropped."""
	out = []
	for line in user_text.splitlines():
		low = line.strip().lower()
		if low.startswith("[script_event]"):
			break
		out.append("save_name = %s" % SAVE if low.startswith("save_name") else line)
	return "\n".join(out) + "\n[script_event]\n" + event + "\n"


class Dump(object):
	"""One physics dump: {id: object}, each with name, active, cbits, pos, angles {bone: angle}, ramp fields, bones."""

	def __init__(self, lines):
		self.objects, self.phys, self.cost = {}, [], None
		current = None
		for line in lines:
			# The cost line is wall time accumulated since the reset (logging only): printed, never compared.
			if line.startswith("[tas_editor] phys cost "):
				self.cost = line
				continue
			if line.startswith("[tas_editor] phys ") and not line.startswith(("[tas_editor] phys lua", "[tas_editor] phys binder")):
				# pred_ms is a raw clock stamp: it differs per load (a reload re-run), so it is left out of the comparison
				# (design 5: joined.base_ramp.hash leaves it out too); the ramp's remaining times carry the same count.
				self.phys.append(HOLDS.sub(r"\1=*", PRED_MS.sub("pred_ms=*", line)))
			m = OBJECT_LINE.match(line)
			if m:
				current = {"name": m.group(2), "active": int(m.group(4)), "sim": int(m.group(5)), "joinable": int(m.group(6)),
					"pos": tuple(float(m.group(i)) for i in (7, 8, 9)), "cbits": int(m.group(10), 16), "angles": {}, "ramp": None, "bones": {}}
				self.objects[int(m.group(1))] = current
				continue
			m = JOINT_LINE.match(line)
			if m and current is not None and m.group(4) != "-":
				current["angles"][m.group(2)] = float(m.group(4))
			m = RAGDOLL_LINE.match(line)
			if m and current is not None:
				current["ramp"] = {"resist": float(m.group(2)), "skin_mu": m.group(3), "skel": float(m.group(4)), "skin": float(m.group(5)),
					"pred_set": int(m.group(8)), "pred_ms": int(m.group(9)), "processing": int(m.group(10)), "hold": int(m.group(11)),
					"proc": m.group(13), "influenced": m.group(14), "legacy": m.group(15), "touched": m.group(16), "line": line}
			m = BONES_LINE.match(line)
			if m and current is not None:
				current["bones"][m.group(2)] = m.group(3)

	def ragdolls(self):
		return dict((i, o) for i, o in self.objects.items() if o["ramp"] is not None)


def section(lines, label):
	out, inside = [], False
	for line in lines:
		if line == "[tas_test] settle %s begin" % label:
			inside = True
		elif line == "[tas_test] settle %s end" % label:
			return out
		elif inside:
			out.append(line)
	return out


def sleep_tick(first, last):
	"""The tick whose step put the ragdoll to sleep: ramp updates of 0.01 s each between the two dumps (4.2)."""
	if not first or not last or first["ramp"] is None or last["ramp"] is None:
		return -1
	return int(round((first["ramp"]["skel"] - last["ramp"]["skel"]) / 0.01))


def pose_delta(a, b):
	"""(root distance, largest joint angle difference, bone) of two dumped objects."""
	dist = sum((x - y) ** 2 for x, y in zip(a["pos"], b["pos"])) ** 0.5
	worst, bone = 0.0, "-"
	for name, angle in a["angles"].items():
		if name in b["angles"] and abs(angle - b["angles"][name]) >= worst:
			worst, bone = abs(angle - b["angles"][name]), name
	return dist, worst, bone


def run(h, options):
	F = h.scenario_helper("frozen_corpse_use")
	user_text = h.read_text(os.path.join(h.USER_APPDATA, "tas_scripts", USER_SCRIPT))
	h.install_user_save(USER_SAVE, SAVE)
	h.install_appdata_script(K700 + ".ltx", project(user_text, "waitPH(%d)" % END))
	h.install_appdata_script(K1400 + ".ltx", project(user_text, "waitPH(1400)"))
	h.install_appdata_script(KPZ + ".ltx", project(user_text, "waitPH(100); pause; waitMS(500); pause; waitPH(600)"))
	h.hide_level_scripts("l10_radar")

	body = "@log settle open700 begin\ntas_editor_open %s\n@wait editor edit\ntas_editor_dump\ntas_editor_notices\n@log settle open700 end\n@flush\n" % K700
	body += dump_block("t0", 0) + dump_block("t1", 1) + dump_block("t700", END)
	for tick in BRACKET:
		body += dump_block("br_%d" % tick, tick)
	body += "@log settle probe begin\ntas_editor_stats\n@log settle probe end\n@flush\n"
	# Seek re-runs with checkpoints on: restore, run to the next tick, then on to the end.
	for tick in SEEKS:
		body += dump_block("ck_%d" % tick, tick) + dump_block("ck_%d_end" % tick, END)
	body += "tas_editor_checkpoints 0\n" + dump_block("rl_160", 160) + dump_block("rl_end", END) + "tas_editor_checkpoints 1\n"
	body += "@log settle sleeppass\n@flush\n"
	body += "tas_editor_close discard\n@wait_menu\n"
	body += "@log settle open1400 begin\ntas_editor_open %s\n@wait editor edit\ntas_editor_dump\ntas_editor_notices\n@log settle open1400 end\n@flush\n" % K1400
	body += dump_block("t1_1400", 1) + dump_block("t1400", 1400)
	for run_i in (1, 2):
		body += ("tas_editor_verify_pace real\ntas_editor_verify\n@wait editor live\n@wait_level\n@wait_ms %d\n@log settle live%d begin\ntas_editor_physics_dump %d\n@log settle live%d end\n@flush\n"
			"@wait editor edit\n@log settle live%d_verdict begin\ntas_editor_dump\n@log settle live%d_verdict end\n@flush\ntas_editor_verify_pace fast\n") % (
			LIVE_DUMP_MS, run_i, RADIUS, run_i, run_i, run_i)
	body += "tas_editor_close discard\n@wait_menu\n"
	body += "@log settle openpz begin\ntas_editor_open %s\n@wait editor edit\ntas_editor_dump\ntas_editor_notices\n@log settle openpz end\n@flush\n" % KPZ
	body += dump_block("pz_t1", 1) + dump_block("pz_end", 701)
	body += "tas_editor_close discard\n@wait_menu\n"
	h.install_test(NAME, TEST % {"body": body})
	h.write_config(F.CONFIG, NAME)
	result = h.run_game(1600)
	log = result.log_lines
	for line in result.lines("[tas_editor]"):
		if not line.startswith(("[tas_editor] sample ", "[tas_editor] phys ", "[tas_editor] side contact", "[tas_editor] row ", "[tas_editor] node ")):
			h.note(line)
	for line in log:
		if FREEZE_LINE.match(line) or CKPT_LINE.match(line) and int(CKPT_LINE.match(line).group(1)) % 100 == 0:
			h.note(line)
	problem = h.run_problem(result)
	checks = [(not problem, "the game run ends normally: %s" % (problem or "log %s" % result.log_copy))]

	d = dict((label, Dump(section(log, label))) for label in ["t0", "t1", "t700", "rl_160", "rl_end", "t1_1400", "t1400", "live1", "live2", "pz_t1", "pz_end"]
		+ ["ck_%d" % t for t in SEEKS] + ["ck_%d_end" % t for t in SEEKS])
	for label in ("t0", "t1", "t700"):
		for i, o in sorted(d[label].ragdolls().items()):
			h.note("%s ragdoll %d %s active=%d sim=%d cbits=0x%x pos=%s | %s" % (label, i, o["name"], o["active"], o["sim"], o["cbits"],
				"%.4f %.4f %.4f" % o["pos"], o["ramp"]["line"].split("phys ragdoll ")[1]))

	# 0. The freeze: ragdolls and pending.
	freezes = [FREEZE_LINE.match(l) for l in section(log, "open700") if FREEZE_LINE.match(l)]
	h.note("freeze lines in open700: %s" % [(m.group(1), m.group(2)) for m in freezes])
	t1 = d["t1"].objects.get(CORPSE_ID)
	ok = t1 is not None and t1["ramp"] is not None and t1["ramp"]["pred_set"] == 1 and t1["cbits"] & RAGDOLL_BIT and t1["sim"] == 1
	checks.append((bool(ok), "tick 1: rad_stalker_dead is simulated, its ramp ran (pred_set=1) and cbits has 0x100 (%s)" % (
		t1 and "sim=%d cbits=0x%x %s" % (t1["sim"], t1["cbits"], t1["ramp"] and t1["ramp"]["line"]))))

	# 1. Sleep at 700.
	t700 = d["t700"].objects.get(CORPSE_ID)
	s_frozen = sleep_tick(t1, t700)
	ok = (t700 is not None and t700["active"] == 0 and t700["cbits"] & NC_BIT and t700["ramp"] is not None and t700["ramp"]["proc"] == "0"
		and 0 < s_frozen < END)
	checks.append((bool(ok), "frozen: rad_stalker_dead sleeps by tick %d with the NC bit 0x20 (sleep step %d; %s)" % (END, s_frozen,
		t700 and "active=%d cbits=0x%x pos=%.4f %.4f %.4f %s" % ((t700["active"], t700["cbits"]) + t700["pos"] + (t700["ramp"] and t700["ramp"]["line"],)))))
	frozen_sleeps = {}
	for i, o in sorted(d["t700"].ragdolls().items()):
		frozen_sleeps[i] = sleep_tick(d["t1"].objects.get(i), o)
	h.note("frozen sleep steps per ragdoll: %s" % frozen_sleeps)

	# 2. Seek re-runs.
	ref = d["t700"].phys
	bad = []
	for label in ["ck_%d_end" % t for t in SEEKS] + ["rl_end"]:
		if sorted(d[label].phys) != sorted(ref):
			diff = next((i for i, (a, b) in enumerate(zip(d[label].phys, ref)) if a != b), min(len(ref), len(d[label].phys)))
			bad.append("%s (%d/%d lines, first difference: %s / %s)" % (label, len(d[label].phys), len(ref),
				d[label].phys[diff] if diff < len(d[label].phys) else "-", ref[diff] if diff < len(ref) else "-"))
	# A reload re-run lists the objects in another order (an artefact outside the simulated set moved in the dump's
	# order, measured 2026-12-02): every line carries its object's id, so the lines are compared as sorted sets.
	if sorted(d["ck_160"].phys) != sorted(d["rl_160"].phys):
		only = sorted(set(d["ck_160"].phys) ^ set(d["rl_160"].phys))
		bad.append("ck_160 against rl_160 (restore+run against reload re-run): %s" % only[:4])
	differs = [l for l in log if DIFFERS_LINE.match(l) and FEEL_TOUCH not in l]
	for l in log:
		if DIFFERS_LINE.match(l) and FEEL_TOUCH in l:
			h.note("known latent near-character compare, not failed: %s" % l)
	ok = ref and not bad and not differs
	checks.append((bool(ok), "seek re-runs before (60), inside (160) and after (410) the settling window and a reload re-run reproduce the dumps "
		"at 160 and 700, nothing differs or mismatches (%d phys lines%s)" % (len(ref), "; " + "; ".join(bad + differs[:5]) if not ok else "")))

	# Bracket the sleep step with seeks done after the run: dumps at S-1 and S+1 are not in this run's script (S is
	# only known now), so the bracket is checked on the dumps that exist: active at 160 when S > 160, asleep at 410.
	c160, c410 = d["ck_160"].objects.get(CORPSE_ID), d["ck_410"].objects.get(CORPSE_ID)
	ok = c410 is not None and c410["active"] == 0 and (c160 is not None and c160["active"] == (1 if s_frozen > 160 else 0))
	checks.append((bool(ok), "the dumps at 160 and 410 agree with the sleep step %d (active at 160 %s, at 410 %s)" % (
		s_frozen, c160 and c160["active"], c410 and c410["active"])))

	# The exact sleep tick by dumps: the first dumped tick with active=0 (the dump after a seek to t shows the state the
	# tick's step left); the ramp formula's step must be that tick.
	states = [(t, Dump(section(log, "br_%d" % t)).objects.get(CORPSE_ID)) for t in BRACKET]
	first_asleep = next((t for t, o in states if o is not None and o["active"] == 0), -1)
	h.note("bracket dumps of rad_stalker_dead (tick, active, proc): %s" % [(t, o and o["active"], o and o["ramp"] and o["ramp"]["proc"]) for t, o in states])
	ok = first_asleep >= 0 and first_asleep == s_frozen and all(o is not None and o["active"] == 1 for t, o in states if t < first_asleep)
	checks.append((bool(ok), "the seek dumps put the sleep on the ramp formula's tick (first dump with active=0 at %d, formula %d)" % (first_asleep, s_frozen)))

	# 3. Notices of the untouched settle.
	notices = [NOTICE_LINE.match(l) for l in section(log, "open700") if NOTICE_LINE.match(l)]
	corpse_names = set(o["name"] for o in d["t700"].ragdolls().values())
	bad = [m.group(0) for m in notices if int(m.group(2), 16) & (NOTICE_SHELL | NOTICE_SETTLING) or any(n in m.group(4) for n in corpse_names)]
	infl = [l for l in section(log, "open700") if INFLUENCED_LINE.match(l)]
	foreign = [l for l in section(log, "open700") if FOREIGN_LINE.match(l)]
	for l in foreign:
		h.note("open700 foreign: %s" % l)
	checks.append((not bad and not infl, "the untouched settle puts no notice on the prediction (no bit 0, no bit 24, none names a corpse, no "
		"phys influenced line; %d notices: %s%s)" % (len(notices), [m.group(0).split("reason=")[1] for m in notices], "; " + "; ".join(bad + infl) if bad or infl else "")))

	# The per-tick cost (R3): the frozen steps' wall time with joined ragdolls awake and without, since the reset.
	for label in ("t700", "t1400"):
		h.note("%s %s" % (label, d[label].cost))

	# 4. Checkpoint bytes.
	c700 = [COUNT_LINE.match(l) for l in section(log, "open700") if COUNT_LINE.match(l)]
	c1400 = [COUNT_LINE.match(l) for l in section(log, "open1400") if COUNT_LINE.match(l)]
	if c700 and c1400:
		n7, b7, n14, b14 = int(c700[0].group(1)), int(c700[0].group(2)), int(c1400[0].group(1)), int(c1400[0].group(2))
		per = float(b14 - b7) / max(1, n14 - n7)
		h.note("checkpoints: settle700 count=%d bytes=%d; settle1400 count=%d bytes=%d; per checkpoint after every sleep %.0f B "
			"(actor and everything else included)" % (n7, b7, n14, b14, per))
		checks.append((True, "checkpoint bytes measured (settle700 %d B in %d, settle1400 %d B in %d, %.0f B per checkpoint once asleep)" % (b7, n7, b14, n14, per)))
	else:
		checks.append((False, "checkpoint bytes: no checkpoints count line (%s / %s)" % (c700, c1400)))

	# 5. The paused frames run no ramp.
	pz1, pzend = d["pz_t1"].objects.get(CORPSE_ID), d["pz_end"].objects.get(CORPSE_ID)
	s_pz = sleep_tick(pz1, pzend)
	ok = pzend is not None and t700 is not None and s_pz == s_frozen and pzend["ramp"]["skel"] == t700["ramp"]["skel"]
	checks.append((bool(ok), "settle_pz: the pause runs no ramp: sleep step %d and skel_remain %s equal settle700's (%d, %s)" % (
		s_pz, pzend and pzend["ramp"] and pzend["ramp"]["skel"], s_frozen, t700 and t700["ramp"] and t700["ramp"]["skel"])))

	# 6. Live.
	t1_live_ref = d["t1_1400"].objects.get(CORPSE_ID) or t1
	lives = []
	for label in ("live1", "live2"):
		o = d[label].objects.get(CORPSE_ID)
		s = sleep_tick(t1_live_ref, o)
		lives.append((label, o, s))
		if o is None:
			h.note("%s: no dump of rad_stalker_dead" % label)
			continue
		dist, worst, bone = pose_delta(o, t700) if t700 else (-1, -1, "-")
		h.note("%s: rad_stalker_dead active=%d cbits=0x%x pos=%.4f %.4f %.4f sleep step %d (frozen %d, frozen-live %d); root distance to frozen %.4f m, "
			"largest joint difference %.4f (%s); resist live %.4f frozen %.4f; %s" % ((label, o["active"], o["cbits"]) + o["pos"] + (s, s_frozen, s_frozen - s,
			dist, worst, bone, o["ramp"]["resist"], t700["ramp"]["resist"] if t700 else -1, o["ramp"]["line"])))
		for i, lo in sorted(d[label].ragdolls().items()):
			fo = d["t700"].objects.get(i)
			if fo:
				dd, ww, bb = pose_delta(lo, fo)
				h.note("%s ragdoll %d %s: live sleep %d frozen %d, root %.4f m, joint %.4f (%s), active live %d, cbits live 0x%x frozen 0x%x" % (
					label, i, lo["name"], sleep_tick(d["t1_1400"].objects.get(i), lo), frozen_sleeps.get(i, -1), dd, ww, bb, lo["active"], lo["cbits"], fo["cbits"]))
	if lives[0][1] and lives[1][1]:
		dist, worst, bone = pose_delta(lives[0][1], lives[1][1])
		h.note("live1 against live2: sleep %d / %d, root %.4f m, joint %.4f (%s)" % (lives[0][2], lives[1][2], dist, worst, bone))
	ok = all(o is not None and o["active"] == 0 and o["cbits"] & NC_BIT and 0 < s < SLEEP_LIMIT for _, o, s in lives) and 0 < s_frozen < SLEEP_LIMIT
	checks.append((bool(ok), "live and frozen: rad_stalker_dead sleeps before tick %d with the NC bit in both worlds (frozen %d, live %s)" % (
		SLEEP_LIMIT, s_frozen, [s for _, _, s in lives])))
	return checks
