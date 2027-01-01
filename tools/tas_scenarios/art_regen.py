"""tas_stamina_art_regen_true: the belt artefacts' full regen per game second, independent of the frame rate.

CActor::UpdateArtefactsOnBelt adds conditions().fdelta_time() to the belt clock while the sum is below
ARTEFACTS_UPDATE_TIME (0.1 game s) and returns; the call that finds the sum at 0.1 or more applies the sum and resets it
without adding its own delta, so that call's game time is lost. With k updates per apply the artefact gives k/(k+1) of
its rate: lockstep 1 (one tick = 0.1 game s) k=1, half rate; free frame rate 2/3 at 125-200 fps, 4/5 at 300 fps.
tas_stamina_art_regen_true 1 counts the delta of every call (the limit of vanilla at a very high frame rate);
0 is vanilla byte for byte.

Fixture (private; nothing of the user's is written): ART_SARC (default
~/SRMOD-DEVELOPMENT/save_backups/2026-12-05_sarc/sarcstart.sav, only read) is copied to a temporary folder
and patched with tools/sav_probe.py: the actor's power (the float after the alive byte of the actor's client data,
CEntityCondition::save) is set to ART_POWER (default 0.2; in this room the Flash out-regenerates any drain), and
  tas_test_artbelt  af_electra_flash (id 9542, parent 0) on the belt (client data place byte 2), as stored;
  tas_test_artruck  the same with the place byte set to 3 (backpack): the baseline without the artefact.
Both are re-packed as one LZO1X literal run and checked by a round trip through sav_probe.unpack. The game reads
[af_electra_flash] power_restore_speed = 0.004 from gamedata.db0 (FLASH_RATE; the unpacked artefacts.ltx copies say 0.002).

Lockstep cases (tas_lockstep 1, ph_frequency 100, time factor 10: one tick = 0.1 game s; the replayer on, level scripts
off, tas_stamina_mapswitch 0, tas_event_log 1), one game start each: load the save, then one "tas_replayer_exec"
STAND ("waitPH(300);timeaccel;waitPH(4);timedeccel;waitPH(20);") with "@conditions" (per-tick health, power, game
time) and "tas_trace" armed, then JUMP_CHUNKS jump chunks (a tight circle of 4 jumps each), each with its own
"@conditions" and "tas_trace".
  R0   ruck, switch 0: the baseline (stand regen only).
  A0   belt, switch 0: today's behaviour.
  R1   ruck, switch 1: the switch without an artefact.
  A1   belt, switch 1.
  A1B  belt, switch 1: a second game start of A1.
Editor case (tas_lockstep 1, verify pace fast, tas_stamina_mapswitch 0 so the editor's boot of the level-change
autosave sarcstart does not credit power, tas_event_log 1):
  E1   project tas_test_artregen (default script on tas_test_artbelt, STAND), switch 1: open (prediction),
       tas_editor_verify (live run).

Checks:
  K     (A1, R1, E1) the game knows the switch: no "! Unknown command: tas_stamina_art_regen_true".
  B     R0's standing rate is the stock stand regen (satiety_power_v - stand_power = 0.005055 per game s) within 2e-5.
  A0r   A0's standing rate = R0's + FLASH_RATE/2 within 2e-5 per game s (today's measured value: k=1 in lockstep).
  A0g   A0 equals the golden recorded from the build before the switch (GOLDEN_A0: the data rows of every @conditions
        file, the end hash of every movement trace, the [tas_event] cond lines): switch 0 changes nothing.
  R1    R1 equals R0 (every @conditions row, trace and cond line): the switch alone changes nothing.
  A1r   A1's standing rate = R0's + FLASH_RATE within 1e-5 per game s.
  A1t   every tick of A1's STAND (after the first 2, through the time acceleration) regains R0's power step of the same
        tick plus FLASH_RATE * the game time step of the row before or of the row two before (in an @conditions file
        a row's power step follows the previous row's game time step, measured at the timeaccel edge; the restore may
        reach the power through m_fDeltaPower one update later) within 2e-6 (+2e-5 near a timeaccel tick of 10 game s):
        no lumps.
  A1d   A1B equals A1 (every @conditions row, trace and cond line): deterministic over two game starts.
  E1p   the prediction's (w=fz) and the live run's (w=lv) [tas_event] cond lines are equal, all fields, over the
        program (st >= 0), and the verification reads VERIFIED or MATCH.
  E1r   the prediction's standing rate (cond power over st 10..290 = 28 game s) = R0's + FLASH_RATE within 1e-5.

Environment: ART_CASES (comma list, default R0,A0,R1,A1,A1B,E1), ART_SARC, ART_POWER, ART_GOLDEN=print prints the
digests of A0 in the form of GOLDEN_A0 (to record a new golden on a build without the switch). Every game runs with
-tas_test. Raw @conditions files and traces are kept at intermediate/tas_tests/traces/art_<case>_*.txt.
"""
import hashlib
import os
import shutil
import struct
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import sav_probe  # noqa: E402  (tools/sav_probe.py)
import tas_event_compare as evc  # noqa: E402  (tools/tas_event_compare.py)

NAME = "art_regen"
ORDER = 9004

SWITCH = "tas_stamina_art_regen_true"
FLASH_RATE = 0.004		# gamedata.db0 [af_electra_flash] power_restore_speed
STAND_REGEN = 0.000055 + 0.005		# stock actor.ltx: satiety_power_v - stand_power
FLASH_ID = 9542
BELT_SAVE, RUCK_SAVE = "tas_test_artbelt", "tas_test_artruck"
PROJECT = "tas_test_artregen"
GAME_TIMEOUT_S = 600

STAND_TICKS = 300
STAND = "waitPH(%d);timeaccel;waitPH(4);timedeccel;waitPH(20);" % STAND_TICKS
JUMP = "+jump;airborne();-jump;ground();waitPH(2);"
CHUNK = "yawspeed(300);+right;+forward;" + JUMP * 4 + "-forward;-right;"
JUMP_CHUNKS = 4

BASE = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "0",
	"tas_replayer_saveloaded_default": "0",
	"tas_replayer_level_scripts_early": "0",
	"tas_lockstep": "1",
	"tas_lockstep_auto": "1",
	"tas_stamina_mapswitch": "0",
	"tas_strafebot": "0",
	"srm_speedometer_log": "0",
	"tas_event_log": "1",
}
# case: (save, switch value)
CASES = {
	"R0": (RUCK_SAVE, "0"),
	"A0": (BELT_SAVE, "0"),
	"R1": (RUCK_SAVE, "1"),
	"A1": (BELT_SAVE, "1"),
	"A1B": (BELT_SAVE, "1"),
}
DEFAULT_CASES = "R0,A0,R1,A1,A1B,E1"

# Recorded on the build before the switch (branch fix-tas-art-regen at 22891a4f, binaries/Release), ART_POWER 0.2:
# {file label: (records, sha256 of the data rows)} of the @conditions files, {label: "# end" line} of the traces, and
# (count, sha256) of the comparable part of the cond lines. None: not recorded (A0g then fails).
GOLDEN_A0 = {
	"conditions": {
		"s": (324, "5e5641a78df7bed66bea72defb4c64fdce2098930eb342fb40145a895dcaf043"),
		"j0": (330, "5df7bd320b6ce82729416e17df3d496b8e89e74d844394296a9babed1b9e2abe"),
		"j1": (250, "6de1218d8d1712e7b0f9d53840337558b1d169ff31f5f6ca7646f9c77de27548"),
		"j2": (361, "895cccfe5e87173a9356863b1dcd8b50bebca9a891dfb426eda8cd5f5d63accf"),
		"j3": (355, "c6bdc48f1593478f09b0a71aaf4a84e0e722e21ec92d7f33549c3257db4ec7c8"),
	},
	"traces": {
		"s": "# end records=324 hash=CF5FDBE2",
		"j0": "# end records=330 hash=7EE725C8",
		"j1": "# end records=250 hash=D6CE4E31",
		"j2": "# end records=361 hash=E0677D58",
		"j3": "# end records=355 hash=C57BF1FF",
	},
	"cond": (1620, "1f24fbf8103317ae7ecc35b699f526266033aa266427a13fd50c553ccd20daee"),
}

UNKNOWN = "! Unknown command: " + SWITCH		# the engine logs it with two spaces (Log("! Unknown command: ", word))


def unknown_switch(lines):
	return any(line.startswith("! Unknown command:") and line.split()[-1:] == [SWITCH] for line in lines)


# ---------------------------------------------------------------------------------------------
# Fixture

def cd_offsets(data):
	"""{object id: (section, parent, offset of the client data, client data size)} of an unpacked save."""
	at, _ = sav_probe.find_chunk(bytes(data), sav_probe.OBJECT_CHUNK)
	count = struct.unpack_from("<I", data, at)[0]
	at += 4
	out = {}
	for _ in range(count):
		n = struct.unpack_from("<H", data, at)[0]
		base = at + 2
		sp = bytes(data[base:base + n])
		p = 2
		section, p = sav_probe.cstr(sp, p, len(sp))
		_, p = sav_probe.cstr(sp, p, len(sp))
		p += 2 + 24 + 2
		oid, parent = struct.unpack_from("<HH", sp, p)
		p += 6 + 6
		cd_size = struct.unpack_from("<H", sp, p)[0]
		p += 2
		out[oid] = (section, parent, base + p, cd_size)
		at = base + n
		un = struct.unpack_from("<H", data, at)[0]
		at += 2 + un
	return out


def pack(data, path):
	"""Writes data as one LZO1X literal run (the save container of sav_probe.unpack) and checks the round trip."""
	size = len(data)
	zeros = (size - 18 - 1) // 255
	last = size - 18 - 255 * zeros
	assert 1 <= last <= 255
	with open(path, "wb") as f:
		f.write(struct.pack("<I", size) + bytes([0]) + bytes(zeros) + bytes([last]) + bytes(data) + b"\x11\x00\x00")
	assert sav_probe.unpack(path) == bytes(data)


def make_fixtures(source, folder, power):
	"""Writes <folder>/artbelt.sav and artruck.sav; returns a text for the notes."""
	data = bytearray(sav_probe.unpack(source))
	offs = cd_offsets(data)
	section, _, actor_cd, _ = offs[0]
	if section != "actor" or data[actor_cd] != 2 or data[actor_cd + 1] != 1:
		raise ValueError("%s: object 0 is no alive actor (%s %s)" % (source, section, bytes(data[actor_cd:actor_cd + 6]).hex()))
	before = struct.unpack_from("<f", data, actor_cd + 2)[0]
	struct.pack_into("<f", data, actor_cd + 2, power)
	pack(data, os.path.join(folder, "artbelt.sav"))
	section, parent, af_cd, _ = offs.get(FLASH_ID, (None, None, 0, 0))
	if section != "af_electra_flash" or parent != 0 or data[af_cd + 1] != 2:
		raise ValueError("%s: object %d is no af_electra_flash on the actor's belt" % (source, FLASH_ID))
	data[af_cd + 1] = 3
	pack(data, os.path.join(folder, "artruck.sav"))
	return "power %.6f -> %.6f, af_electra_flash %d belt (artbelt) / ruck (artruck)" % (before, power, FLASH_ID)


# ---------------------------------------------------------------------------------------------
# Tests

def cond_name(case, part):
	return "art_%s_%s" % (case.lower(), part)


def parts():
	return ["s"] + ["j%d" % k for k in range(JUMP_CHUNKS)]


def lockstep_test(case, save):
	lines = ["@log art %s begin" % case, "@timeout %d" % (GAME_TIMEOUT_S - 60), "@wait_menu",
		"start server(%s/single/alife/load) client(localhost)" % save, "@wait_level", "@actor"]
	for part, events in zip(parts(), [STAND] + [CHUNK] * JUMP_CHUNKS):
		assert len(events) < 240, len(events)
		lines += ["tas_trace %s" % cond_name(case, part + "t"), "@conditions %s" % cond_name(case, part + "c"),
			"tas_replayer_exec " + events, "@wait_script_start", "@wait_script_actor", "@actor"]
	lines += ["@log art %s end" % case, "@flush", "quit", ""]
	return "\n".join(lines)


EDITOR_TEST = """@log art E1 begin
@timeout %(timeout)d
@wait_menu
tas_editor_open %(project)s
@wait editor edit
@log art sec pred begin
tas_editor_dump
@log art sec pred end
tas_editor_verify
@wait_frames 3
@wait editor edit
@log art sec live begin
tas_editor_dump
@log art sec live end
tas_editor_close discard
@wait_menu
@log art E1 end
@flush
quit
"""

EDITOR_SCRIPT = ("; art_regen (tools/tas_scenarios/art_regen.py): standing with the Flash on the belt.\n\n"
	"[script_stats]\nscript_type = default\nsave_name = %s\n\n[script_event]\n%s\n" % (BELT_SAVE, STAND.replace(";", "\n")))


# ---------------------------------------------------------------------------------------------
# Reading

def fbits(word):
	return struct.unpack("<f", struct.pack("<I", int(word, 16)))[0]


def cond_rows(path):
	"""[(tick, health, power, game ms)] of an @conditions file and its data lines (None when missing)."""
	if not path or not os.path.isfile(path):
		return None, None
	rows, raw = [], []
	with open(path, "r", encoding="ascii", errors="replace") as f:
		for line in f:
			r = line.split()
			if line.startswith("#") or len(r) != 4:
				continue
			raw.append(line.rstrip("\r\n"))
			rows.append((int(r[0]), fbits(r[1]), fbits(r[2]), int(r[3], 16)))
	return rows, raw


def trace_end(path):
	if not path or not os.path.isfile(path):
		return None
	end = None
	with open(path, "r", encoding="ascii", errors="replace") as f:
		for line in f:
			if line.startswith("# end"):
				end = line.strip()
	return end


def cond_events(lines, world=None):
	return [e for e in evc.event_lines(lines) if e.kind == "cond" and (world is None or (" w=%s " % world) in (e.line + " "))]


def digest(case_data):
	"""{conditions: {part: (records, sha)}, traces: {part: end line}, cond: (count, sha)} of one lockstep case."""
	conds = {}
	for part, (rows, raw) in case_data["cond"].items():
		conds[part] = None if raw is None else (len(raw), hashlib.sha256("\n".join(raw).encode()).hexdigest())
	ev = [e.comparable for e in case_data["events"]]
	return {"conditions": conds, "traces": dict(case_data["traces"]),
		"cond": (len(ev), hashlib.sha256("\n".join(ev).encode()).hexdigest())}


def stand_window(rows):
	"""The rows of the standing part before the time acceleration: game time steps of 100 ms, from the third row."""
	out = []
	for a, b in zip(rows, rows[1:]):
		if b[3] - a[3] != 100:
			break
		out.append(b)
	return out[2:]


def rate(rows):
	"""(power per game s, game s) over an even number of 0.1 s ticks (a lump of k=1 every 2 ticks averages out)."""
	if not rows or len(rows) < 4:
		return None, 0
	if len(rows) % 2 == 0:
		rows = rows[:-1]
	gs = (rows[-1][3] - rows[0][3]) / 1000.0
	return (rows[-1][2] - rows[0][2]) / gs, gs


def same(a, b):
	"""(ok, text): two lockstep cases have equal @conditions rows, trace end lines and cond lines."""
	for part in parts():
		ra, rb = a["cond"][part][1], b["cond"][part][1]
		if ra is None or rb is None:
			return False, "@conditions %s missing" % part
		if ra != rb:
			for i, (x, y) in enumerate(zip(ra, rb)):
				if x != y:
					return False, "@conditions %s row %d: %s / %s" % (part, i, x, y)
			return False, "@conditions %s: %d / %d rows" % (part, len(ra), len(rb))
		if a["traces"][part] is None or a["traces"][part] != b["traces"][part]:
			return False, "trace %s: %s / %s" % (part, a["traces"][part], b["traces"][part])
	d = evc.compare_events(a["events"], b["events"])
	if d is not None:
		return False, "cond lines: %s" % d[1].replace("\n", " |")
	return True, "%d @conditions rows, %d traces, %d cond lines equal" % (
		sum(len(a["cond"][p][1]) for p in parts()), len(parts()), len(a["events"]))


# ---------------------------------------------------------------------------------------------
# Running

def run_lockstep(h, case):
	save, value = CASES[case]
	name = "art_regen_" + case.lower()
	h.install_test(name, lockstep_test(case, save))
	cfg = dict(BASE)
	cfg[SWITCH] = value
	h.write_config(cfg, name)
	for part in parts():
		for suffix in ("t", "c"):
			h.keep_trace(cond_name(case, part + suffix), "stale")
	result = h.run_game(GAME_TIMEOUT_S)
	data = {"result": result, "cond": {}, "traces": {}}
	for part in parts():
		data["cond"][part] = cond_rows(h.keep_trace(cond_name(case, part + "c"), "art_regen"))
		data["traces"][part] = trace_end(h.keep_trace(cond_name(case, part + "t"), "art_regen"))
	data["events"] = cond_events(result.log_lines)
	problem = h.run_problem(result)
	data["problem"] = problem or (None if result.driver_finished() else "the driver did not finish")
	data["unknown"] = unknown_switch(result.log_lines)
	return data


def run_editor(h):
	h.install_appdata_script(PROJECT + ".ltx", EDITOR_SCRIPT)
	h.install_test("art_regen_e1", EDITOR_TEST % {"timeout": GAME_TIMEOUT_S - 60, "project": PROJECT})
	cfg = dict(BASE)
	cfg.update({"tas_replayer_saveloaded_default": "1", "tas_editor_verify_pace": "fast", SWITCH: "1"})
	h.write_config(cfg, "art_regen_e1")
	result = h.run_game(GAME_TIMEOUT_S)
	problem = h.run_problem(result)
	return {"result": result, "problem": problem or (None if result.driver_finished() else "the driver did not finish"),
		"unknown": unknown_switch(result.log_lines)}


def world_run(lines, tag):
	"""The cond events of one program of world tag (fz: the first run, lv: the last), st >= 0."""
	runs, prev = [], None
	for e in cond_events(lines, tag):
		if e.st < 0:
			continue
		if prev is None or e.st < prev:
			runs.append([])
		prev = e.st
		runs[-1].append(e)
	if not runs:
		return []
	return runs[0] if tag == "fz" else runs[-1]


def check_stand_steps(a1, r0):
	"""A1t: [problems] of the per-tick steps of A1's STAND against R0's."""
	ra, rr = a1["cond"]["s"][0], r0["cond"]["s"][0]
	bad = []
	if not ra or not rr or len(ra) != len(rr):
		return ["rows %s / %s" % (len(ra) if ra else None, len(rr) if rr else None)], 0
	n = 0
	for i in range(4, len(ra)):
		dt_now = (ra[i - 1][3] - ra[i - 2][3]) / 1000.0
		dt_prev = (ra[i - 2][3] - ra[i - 3][3]) / 1000.0
		if (rr[i][3] - rr[i - 1][3]) != (ra[i][3] - ra[i - 1][3]):
			bad.append("tick %d: game time steps %d / %d ms" % (ra[i][0], ra[i][3] - ra[i - 1][3], rr[i][3] - rr[i - 1][3]))
			continue
		if ra[i][2] >= 0.999999:
			break
		extra = (ra[i][2] - ra[i - 1][2]) - (rr[i][2] - rr[i - 1][2])
		tol = 2e-6 + (2e-5 if max(dt_now, dt_prev) > 1.0 else 0.0)
		n += 1
		if min(abs(extra - FLASH_RATE * dt_now), abs(extra - FLASH_RATE * dt_prev)) > tol:
			bad.append("tick %d (dt %.1f s): artefact step %+.7f, wanted %.7f or %.7f" % (ra[i][0], dt_now, extra,
				FLASH_RATE * dt_now, FLASH_RATE * dt_prev))
	return bad, n


def run(h, options):
	checks = []
	cases = [c.strip().upper() for c in os.environ.get("ART_CASES", DEFAULT_CASES).split(",") if c.strip()]
	source = os.environ.get("ART_SARC", os.path.expanduser("~/SRMOD-DEVELOPMENT/save_backups/2026-12-05_sarc/sarcstart.sav"))
	power = float(os.environ.get("ART_POWER", "0.2"))
	folder = tempfile.mkdtemp(prefix="art_regen_")
	try:
		h.note("art_regen fixture: %s" % make_fixtures(source, folder, power))
		h._copy_save(folder, "artbelt", BELT_SAVE)
		h._copy_save(folder, "artruck", RUCK_SAVE)
	finally:
		shutil.rmtree(folder, ignore_errors=True)
	h.EXTRA_FLAGS[:] = ["-tas_test"]

	res = {}
	for case in cases:
		if case == "E1":
			res[case] = run_editor(h)
		elif case in CASES:
			res[case] = run_lockstep(h, case)
		else:
			checks.append((False, "art_regen: unknown case %s" % case))
			continue
		r = res[case]
		h.note("art_regen %s: %.1f s, problem: %s, unknown switch: %s" % (case, r["result"].seconds, r["problem"] or "none",
			r["unknown"]))
		checks.append((r["problem"] is None, "art_regen %s ran%s" % (case, (": " + r["problem"]) if r["problem"] else "")))
		if case in ("A1", "R1", "E1", "A1B"):
			checks.append((not r["unknown"], "art_regen %s K: the game knows %s%s" % (case, SWITCH,
				"" if not r["unknown"] else " (the log says \"%s\")" % UNKNOWN)))

	rates = {}
	for case in CASES:
		if case in res:
			rates[case] = rate(stand_window(res[case]["cond"]["s"][0] or []))
			h.note("art_regen %s standing rate: %s over %.1f game s" % (case, "none" if rates[case][0] is None else
				"%.7f per game s" % rates[case][0], rates[case][1]))
	base = rates.get("R0", (None, 0))[0]
	if "R0" in res:
		checks.append((base is not None and abs(base - STAND_REGEN) <= 2e-5,
			"art_regen B: R0 standing rate %s = stand regen %.6f (2e-5)" % ("none" if base is None else "%.7f" % base, STAND_REGEN)))

	def rate_check(label, case, add, tol):
		got = rates.get(case, (None, 0))[0]
		ok = got is not None and base is not None and abs(got - (base + add)) <= tol
		checks.append((ok, "art_regen %s: %s standing rate %s = R0 %s + %.4f within %g per game s (artefact part %s)" % (
			label, case, "none" if got is None else "%.7f" % got, "none" if base is None else "%.7f" % base, add, tol,
			"none" if got is None or base is None else "%.7f = %.1f %% of %.4f" % (got - base, 100.0 * (got - base) / FLASH_RATE,
			FLASH_RATE))))

	if "A0" in res:
		rate_check("A0r", "A0", FLASH_RATE / 2, 2e-5)
		d = digest(res["A0"])
		if os.environ.get("ART_GOLDEN", "") == "print":
			print("GOLDEN_A0 = %r" % (d,), flush=True)
		if GOLDEN_A0 is None:
			checks.append((False, "art_regen A0g: no golden recorded (GOLDEN_A0 is None; digest %r)" % (d,)))
		else:
			diff = [k for k in ("conditions", "traces", "cond") if d[k] != GOLDEN_A0[k]]
			checks.append((not diff, "art_regen A0g: A0 equals the golden of the build before the switch%s" % (
				"" if not diff else ": differs in %s (%r)" % (", ".join(diff), dict((k, d[k]) for k in diff)))))
	if "R0" in res and "R1" in res:
		ok, text = same(res["R0"], res["R1"])
		checks.append((ok, "art_regen R1: R1 (switch 1, no artefact) equals R0: %s" % text))
	if "A1" in res:
		rate_check("A1r", "A1", FLASH_RATE, 1e-5)
		if "R0" in res:
			bad, n = check_stand_steps(res["A1"], res["R0"])
			checks.append((n > 0 and not bad, "art_regen A1t: every STAND tick regains FLASH_RATE * dt over R0 (%d ticks)%s" % (
				n, "" if not bad else ": %d off, first %s" % (len(bad), "; ".join(bad[:3])))))
	if "A1" in res and "A1B" in res:
		ok, text = same(res["A1"], res["A1B"])
		checks.append((ok, "art_regen A1d: A1 equals A1B (two game starts): %s" % text))

	if "E1" in res:
		lines = res["E1"]["result"].log_lines
		fz, lv = world_run(lines, "fz"), world_run(lines, "lv")
		live = evc.section_lines(lines, "live") or []
		verify = [l for l in live if l.startswith("[tas_editor] verify=")]
		v = verify[-1] if verify else "no verify line"
		for line in lines:
			if line.startswith(("[tas_editor] path ", "[tas_editor] verify=", "[tas_editor] live ended", "[tas_editor] notice")):
				h.note("art_regen E1: " + line)
		n = min(len(fz), len(lv))
		d = evc.compare_events(fz[:n], lv[:n]) if n else (0, "no cond lines (fz %d, lv %d)" % (len(fz), len(lv)))
		ok = n > STAND_TICKS and d is None and (v.startswith("[tas_editor] verify=VERIFIED") or v.startswith("[tas_editor] verify=MATCH"))
		checks.append((ok, "art_regen E1p: prediction cond lines equal the live run's over %d ticks (fz %d, lv %d): %s; %s" % (
			n, len(fz), len(lv), "equal" if d is None else d[1].replace("\n", " |"), v)))
		pw = dict((e.st, float(e.field("power"))) for e in fz)
		got = (pw[290] - pw[10]) / 28.0 if 10 in pw and 290 in pw else None
		ok = got is not None and base is not None and abs(got - (base + FLASH_RATE)) <= 1e-5
		checks.append((ok, "art_regen E1r: prediction standing rate %s = R0 %s + %.4f within 1e-5 per game s" % (
			"none" if got is None else "%.7f" % got, "none" if base is None else "%.7f" % base, FLASH_RATE)))
	return checks
