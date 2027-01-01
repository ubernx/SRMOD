"""tas_zone_crows: in lockstep an anomaly zone is updated as vanilla crow mode would update it, and the editor's anomaly
notice uses the game's membership gate (the actor's feet inside the zone).

The user's case (l07_military, script milmain.ltx, save milstart.sav): the route crosses the east end of the radiation
zone mil_zone_radioactive_average_0002 (one box 115.9 x 9.37 x 18.05 m, Position (-228.041, -9.294, 140.397)). Before
the fix the replayer (lockstep, every object updated every tick) took 11 radiation hits there, one every 20 ticks from
tick 1707 to 1907: the zone's 200 ms cycle ran at full speed. Vanilla updates a zone whose Position is more than 30 m
from the camera only after its scheduled update ("crow" mode), so a quick pass takes 0 or 1 hits. And the editor's
frozen prediction noticed the anomaly at tick 1679 from a fixed 1 m sphere around the physics box centre, about 20 ticks
before the feet are inside the box, which is the only position at which the game adds the actor to the zone
(CActor::feel_touch_on_contact).

Inputs, only read: <USER_APPDATA>/tas_scripts/milmain.ltx and <USER_APPDATA>/savedgames/milstart.sav. The scenario
is skipped (one PASS line that says so, no game start) when either is missing. The script is installed into the private
script root as tas_test_zc.ltx with its save_name line replaced by "save_name = tas_test_zc"; the save is copied as
tas_test_zc; cleanup() removes both, the editor's caches and recovery copies of the project. Foreign level scripts of
l07_military in the game copy are switched off for the run (hide_level_scripts). The console values are the script's
verified_env "1 1 0.0001 0.0001 nofrontback" (early start, kick and band margins 0.0001, nofrontback), difficulty novice.
The editor's path hash of the script is HASH (its verified_hash); if the user edits the route, HASH and the ticks below
must be fitted again.

Health: "@conditions" records the actor's health per tick (the state the previous tick left, so its ticks are the editor's
sample ticks). The actor regains health at +1e-5 per tick; a radiation hit adds radiation, which drains health from then
on, so a hit is a step of the per-tick health rate of about -1.15e-5 (HIT_STEP). A wound's bleeding starts with a step of
about -1.0e-5 right after a big health change (the fall at tick 1914), so a step within BLEED_AFTER ticks of a change of
0.01 or more is not counted.

Four game starts:
1. c1a: the replayer with tas_zone_crows 1 (tas_lockstep 0, tas_lockstep_auto 1, the user's way), trace and conditions.
2. c1b: the same again.
3. c0: the replayer with tas_zone_crows 0 (the legacy lockstep behaviour).
4. editor: tas_editor_open tas_test_zc (frozen prediction): dump, notices, hash, the samples of ticks SAMPLE_FROM to
   SAMPLE_TO; then seek 100 and tas_editor_verify (real pace), dump, notices and hash again; close without saving.

Checks:
- "runs complete" per game: no engine error, the driver finished, the replayer's "script finished" (replayer runs) and
  at least MIN_RECORDS conditions records.
- "deterministic with tas_zone_crows 1": c1a and c1b have identical traces (tools/tas_trace_compare.py), the same trace
  hash and bit-identical per-tick health; the hit count and ticks are in the line.
- "legacy hits with tas_zone_crows 0": at least LEGACY_MIN_HITS hits, every one LEGACY_PERIOD ticks after the previous.
- "fewer hits with tas_zone_crows 1": the hits of c1a are fewer than those of c0 and at most 1 (0 or 1, the vanilla
  range for this crossing).
- "editor anomaly notice at the feet gate": the notice "the actor enters an anomaly at tick N" exists, the actor's feet
  (sample pos, the actor's Position()) at tick N are inside the zone box and those at tick N-1 are not (the box test of
  CSpaceRestrictor::prepared_inside with the sphere radius EPS_L), and N <= the first hit tick of c0.
- "editor path hash": the path hash after the open and after the verification is HASH.
- "verification": after tas_editor_verify the dump says verify=VERIFIED and the log has "re-run identical".
NOTE lines: every health-rate step of each replayer run, the trace hashes, the feet's box margins around N, the
notices, the live run's end line.
"""
import math
import os
import re
import struct

NAME = "zone_crows"
ORDER = 9003

KEY = "tas_test_zc"
USER_SCRIPT = "milmain.ltx"
USER_SAVE = "milstart"
LEVEL = "l07_military"
HASH = "41283CDC"
REPLAY_TIMEOUT_S = 300
EDITOR_TIMEOUT_S = 600
MIN_RECORDS = 1900
SAMPLE_FROM = 1550
SAMPLE_TO = 1800
VERIFY_FROM = 100

HIT_STEP = (-1.4e-5, -0.9e-5)
BIG_CHANGE = 0.01
BLEED_AFTER = 3
LEGACY_PERIOD = 20
LEGACY_MIN_HITS = 8

# The zone mil_zone_radioactive_average_0002 (id 10120) from milstart.sav: Position, o_Angle (x, y, z in radians,
# applied as XFORM().setXYZ(x, y, z), which is setHPB(y, x, z)) and its one box shape, diag(size) with no offset.
ZONE_POS = (-228.041015625, -9.293883323669434, 140.39707946777344)
ZONE_ANGLE = (-0.010697747580707073, 0.07865764200687408, 0.05478399619460106)
ZONE_BOX = (115.91742706298828, 9.369999885559082, 18.045997619628906)
EPS_L = 0.001

STRAFE = {
	"tas_strafebot": "0",
	"tas_strafebot_side": "0",
	"tas_strafebot_kick_margin": "0.0001",
	"tas_strafebot_band_margin": "0.0001",
	"tas_strafebot_nofrontback": "1",
	"tas_replayer_level_scripts_early": "1",
	"g_game_difficulty": "gd_novice",
	"srm_speedometer_log": "0",
}
REPLAYER = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "1",
	"tas_replayer_saveloaded_default": "1",
	"tas_lockstep": "0",
	"tas_lockstep_auto": "1",
}
LOAD = "start server(%s/single/alife/load) client(localhost)" % KEY

NOTICE_LINE = re.compile(r"^\[tas_editor\] notice tick=(\d+) bits=([0-9a-f]+) unvouching=(\d) reason=(.*)$")
ANOMALY_REASON = re.compile(r"^the actor enters an anomaly at tick (\d+)$")
HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=([0-9A-F]{8})$")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) status=(\S+) ")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) pos=([0-9A-F]{8}) ([0-9A-F]{8}) ([0-9A-F]{8}) .* health=([0-9A-F]{8}) ")
TRACE_END = re.compile(r"^# end records=(\d+) hash=([0-9A-F]{8})")


def fbits(word):
	return struct.unpack(">f", bytes.fromhex(word))[0]


# ---------------------------------------------------------------------------------------------
# The zone box (Fmatrix::setHPB and CSpaceRestrictor::prepare, in doubles).

def hpb_rows(h, p, b):
	"""The rows i, j, k of Fmatrix::setHPB(h, p, b): a point's world position is x*i + y*j + z*k + c."""
	sh, ch, sp, cp, sb, cb = math.sin(h), math.cos(h), math.sin(p), math.cos(p), math.sin(b), math.cos(b)
	cc, cs, sc, ss = ch * cb, ch * sb, sh * cb, sh * sb
	return ((cc - sp * ss, -cp * sb, sp * cs + sc), (sp * sc + cs, cp * cb, ss - sp * cc), (-cp * sh, sp, cp * ch))


ZONE_ROWS = hpb_rows(ZONE_ANGLE[1], ZONE_ANGLE[0], ZONE_ANGLE[2])


def box_margin(point):
	"""The largest signed distance of the point to the box's six planes (<= 0 inside); the game's test is margin <= EPS_L."""
	d = [point[k] - ZONE_POS[k] for k in range(3)]
	local = [sum(d[k] * row[k] for k in range(3)) for row in ZONE_ROWS]
	return max(abs(local[a]) - ZONE_BOX[a] * 0.5 for a in range(3))


def feet_inside(point):
	return box_margin(point) <= EPS_L


# ---------------------------------------------------------------------------------------------
# Test files.

def replay_text(label):
	return "\n".join(["@log zc %s begin" % label, "@timeout %d" % (REPLAY_TIMEOUT_S - 60), "@wait_menu", "tas_trace zc_%s" % label,
		"@conditions zc_%s_cond" % label, LOAD, "@wait_script_start", "@log zc %s script started" % label, "@wait_script",
		"@log zc %s end" % label, "@flush", "quit", ""])


def editor_text():
	lines = ["@log zc editor begin", "@timeout %d" % (EDITOR_TIMEOUT_S - 120), "@wait_menu", "tas_editor_open " + KEY, "@wait editor edit",
		"@log zc opened", "tas_editor_dump", "tas_editor_notices", "tas_editor_hash"]
	lines += ["tas_editor_sample %d" % t for t in range(SAMPLE_FROM, SAMPLE_TO + 1)]
	lines += ["@log zc opened end", "@flush",
		"tas_editor_seek %d" % VERIFY_FROM, "@wait_frames 3", "@wait editor edit",
		"@log zc verify start", "@flush", "tas_editor_verify", "@wait_frames 5", "@wait editor edit", "@log zc verify end",
		"tas_editor_dump", "tas_editor_notices", "tas_editor_hash", "@log zc verified end", "@flush",
		"tas_editor_close discard", "@wait_menu", "@log zc editor end", "@flush", "quit", ""]
	return "\n".join(lines)


# ---------------------------------------------------------------------------------------------
# Reading the results.

def between(lines, begin, end):
	inside, found = False, []
	for line in lines:
		if line == begin:
			inside = True
		elif inside and line == end:
			return found
		elif inside:
			found.append(line)
	return found if inside else []


def read_conditions(path):
	"""The health words of a conditions trace, indexed by tick."""
	if not os.path.isfile(path):
		return []
	words = []
	with open(path, encoding="latin-1") as f:
		for line in f:
			parts = line.split()
			if parts and not line.startswith("#"):
				words.append(parts[1])
	return words


def trace_hash(path):
	if not os.path.isfile(path):
		return None
	found = None
	with open(path, encoding="latin-1") as f:
		for line in f:
			m = TRACE_END.match(line)
			if m:
				found = m.group(2)
	return found


def rate_steps(words):
	"""Every change of the per-tick health rate larger than 3e-7: (tick, rate before, rate after, step)."""
	health = [fbits(w) for w in words]
	rate = [0.0] + [health[i] - health[i - 1] for i in range(1, len(health))]
	steps = []
	for i in range(2, len(rate)):
		step = rate[i] - rate[i - 1]
		if abs(step) > 3e-7:
			steps.append((i, rate[i - 1], rate[i], step))
	return steps, rate


def hit_ticks(words):
	"""The ticks of the radiation hits: rate steps within HIT_STEP, not part of a big change and not a bleeding start."""
	steps, rate = rate_steps(words)
	hits = []
	for tick, before, after, step in steps:
		if not (HIT_STEP[0] <= step <= HIT_STEP[1]):
			continue
		if abs(before) >= BIG_CHANGE or abs(after) >= BIG_CHANGE:
			continue
		if any(abs(rate[t]) >= BIG_CHANGE for t in range(max(0, tick - BLEED_AFTER), tick)):
			continue
		hits.append(tick)
	return hits, steps


def project_text(text):
	"""The user's script with "save_name = KEY" in place of its save_name line."""
	out, replaced = [], False
	for line in text.splitlines():
		if line.strip().lower().startswith("save_name"):
			out.append("save_name = %s" % KEY)
			replaced = True
			continue
		out.append(line)
		if line.strip().lower().startswith("start_zone") and not replaced and "save_name" not in text.lower():
			out.append("save_name = %s" % KEY)
			replaced = True
	return "\n".join(out) + "\n"


def install_project(h, source):
	target = os.path.join(h.APPDATA, "tas_scripts", KEY + ".ltx")
	h.make_dirs(os.path.dirname(target))
	for path in (target, target + ".tmp", target + ".autosave", target + ".autosave.found", target + ".path", target + ".path.tmp",
			target + ".path.old"):
		if path not in h._added_files:
			h._added_files.append(path)
	h.write_text(target, project_text(h.read_text(source)))


def run_complete(h, label, result, replayer, records=None):
	problem = h.run_problem(result)
	reasons = [p for p in (problem,) if p]
	if not result.driver_finished():
		reasons.append("the driver did not finish")
	errors = [line for line in result.log_lines if line.startswith("[tas_editor] error")]
	reasons += errors[:3]
	if replayer:
		if "[tas_replayer] script finished" not in result.log_lines:
			reasons.append("no '[tas_replayer] script finished'")
		if records is None or records < MIN_RECORDS:
			reasons.append("%s conditions records (want >= %d)" % (records, MIN_RECORDS))
	text = "zone_crows %s run complete" % label
	if records is not None:
		text += " (%d conditions records, %.0f s)" % (records, result.seconds)
	return (not reasons, text + (": " + "; ".join(reasons) if reasons else ""))


def replay(h, label, crows):
	h.install_test(NAME, replay_text(label))
	values = dict(STRAFE)
	values.update(REPLAYER)
	values["tas_zone_crows"] = crows
	h.write_config(values, NAME)
	result = h.run_game(REPLAY_TIMEOUT_S)
	trace = h.keep_trace("zc_%s" % label, NAME)
	cond = h.keep_trace("zc_%s_cond" % label, NAME)
	words = read_conditions(cond)
	hits, steps = hit_ticks(words)
	for tick, before, after, step in steps:
		print("NOTE zone_crows %s health rate step at tick %d: %+.7f -> %+.7f (step %+.7f)%s" % (label, tick, before, after, step,
			" hit" if tick in hits else ""), flush=True)
	print("NOTE zone_crows %s (tas_zone_crows %s): trace hash %s, %d conditions records, %d radiation hits at ticks %s" % (label, crows,
		trace_hash(trace), len(words), len(hits), hits), flush=True)
	return {"result": result, "trace": trace, "cond": cond, "words": words, "hits": hits, "hash": trace_hash(trace)}


def run(h, options):
	script = os.path.join(h.USER_APPDATA, "tas_scripts", USER_SCRIPT)
	save = os.path.join(h.USER_APPDATA, "savedgames", USER_SAVE + ".sav")
	missing = [p for p in (script, save) if not os.path.isfile(p)]
	if missing:
		h.note("zone_crows: SKIPPED, missing %s" % ", ".join(missing))
		return [(True, "zone_crows skipped: the user's inputs are missing (%s)" % ", ".join(missing))]
	install_project(h, script)
	h.install_user_save(USER_SAVE, KEY)
	h.hide_level_scripts(LEVEL)
	checks = []

	runs = {}
	for label, crows in (("c1a", "1"), ("c1b", "1"), ("c0", "0")):
		runs[label] = replay(h, label, crows)
		checks.append(run_complete(h, label, runs[label]["result"], True, len(runs[label]["words"])))

	a, b, zero = runs["c1a"], runs["c1b"], runs["c0"]
	same_trace, compare_line = h.identical_traces(a["trace"], b["trace"])
	same_health = bool(a["words"]) and a["words"] == b["words"]
	diff = next((i for i, (x, y) in enumerate(zip(a["words"], b["words"])) if x != y), None)
	ok = same_trace and same_health and a["hash"] is not None and a["hash"] == b["hash"] and a["hits"] == b["hits"]
	checks.append((ok, "zone_crows deterministic with tas_zone_crows 1 (trace %s; hashes %s / %s; health %s; hits %d at %s / %d at %s)" % (
		compare_line, a["hash"], b["hash"], "bit-identical over %d ticks" % len(a["words"]) if same_health else
		"differs (first at tick %s, records %d / %d)" % (diff, len(a["words"]), len(b["words"])), len(a["hits"]), a["hits"],
		len(b["hits"]), b["hits"])))

	gaps = [zero["hits"][i] - zero["hits"][i - 1] for i in range(1, len(zero["hits"]))]
	ok = len(zero["hits"]) >= LEGACY_MIN_HITS and all(g == LEGACY_PERIOD for g in gaps)
	checks.append((ok, "zone_crows legacy hits with tas_zone_crows 0: %d hits at %s (gaps %s; want >= %d, every %d ticks)" % (
		len(zero["hits"]), zero["hits"], sorted(set(gaps)), LEGACY_MIN_HITS, LEGACY_PERIOD)))
	checks.append((bool(zero["words"]) and bool(a["words"]) and len(a["hits"]) < len(zero["hits"])
		and len(a["hits"]) <= 1,
		"zone_crows fewer hits with tas_zone_crows 1: %d (ticks %s) < %d (ticks %s), want <= 1" % (len(a["hits"]), a["hits"], len(zero["hits"]),
		zero["hits"])))
	print("NOTE zone_crows trace hash with tas_zone_crows 1 %s, with 0 %s (%s)" % (a["hash"], zero["hash"],
		h.identical_traces(a["trace"], zero["trace"])[1]), flush=True)

	# The editor.
	h.install_test(NAME, editor_text())
	values = dict(STRAFE)
	values["tas_zone_crows"] = "1"
	values["tas_editor_verify_pace"] = "real"
	h.write_config(values, NAME)
	result = h.run_game(EDITOR_TIMEOUT_S)
	log = result.log_lines
	checks.append(run_complete(h, "editor", result, False))
	opened = between(log, "[tas_test] zc opened", "[tas_test] zc opened end")
	verified = between(log, "[tas_test] zc verify end", "[tas_test] zc verified end")
	during = between(log, "[tas_test] zc verify start", "[tas_test] zc verify end")
	for line in log:
		if line.startswith("[tas_editor] verification stored"):
			h.note(line)
	notices = [m for m in (NOTICE_LINE.match(l) for l in opened) if m]
	for m in notices:
		h.note("zone_crows editor notice: " + m.group(0)[len("[tas_editor] "):])
	samples = {}
	for line in opened:
		m = SAMPLE_LINE.match(line)
		if m:
			samples[int(m.group(1))] = tuple(fbits(m.group(k)) for k in (2, 3, 4))
	anomaly = [int(m.group(1)) for m in notices if ANOMALY_REASON.match(m.group(4)) and SAMPLE_FROM < int(m.group(1)) <= SAMPLE_TO]
	first_hit = zero["hits"][0] if zero["hits"] else None
	if anomaly:
		n = anomaly[0]
		for t in range(n - 3, n + 4):
			if t in samples:
				p = samples[t]
				print("NOTE zone_crows editor feet at tick %d: %.3f %.3f %.3f, box margin %+.4f m%s" % (t, p[0], p[1], p[2], box_margin(p),
					" (inside)" if feet_inside(p) else ""), flush=True)
		inside_n = n in samples and feet_inside(samples[n])
		outside_before = (n - 1) in samples and not feet_inside(samples[n - 1])
		early = first_hit is not None and n <= first_hit
		ok = inside_n and outside_before and early
		detail = "notice tick %d; feet at %d %s (margin %s), at %d %s (margin %s); first legacy hit %s" % (n, n,
			"inside" if inside_n else "NOT inside", "%+.4f" % box_margin(samples[n]) if n in samples else "-", n - 1,
			"outside" if outside_before else "NOT outside", "%+.4f" % box_margin(samples[n - 1]) if (n - 1) in samples else "-", first_hit)
	else:
		ok, detail = False, "no 'the actor enters an anomaly' notice in ticks %d-%d (%d notices)" % (SAMPLE_FROM, SAMPLE_TO, len(notices))
	checks.append((ok, "zone_crows editor anomaly notice at the feet gate (%s)" % detail))
	if first_hit is not None and first_hit in samples:
		p = samples[first_hit]
		print("NOTE zone_crows editor feet at the first legacy hit tick %d: box margin %+.4f m" % (first_hit, box_margin(p)), flush=True)

	hashes = [m.group(2) for m in (HASH_LINE.match(l) for l in opened + verified) if m]
	paths = [m.group(2) for m in (PATH_LINE.match(l) for l in opened + verified) if m]
	ok = len(hashes) == 2 and all(x == HASH for x in hashes + paths)
	checks.append((ok, "zone_crows editor path hash %s after the open and after the verification (hash lines %s, path lines %s)" % (
		HASH, hashes, paths)))

	verdicts = [m.group(1) for m in (VERIFY_LINE.match(l) for l in verified) if m]
	identical = [l for l in during if l.startswith("[tas_editor] re-run identical")]
	ended = [l for l in during if l.startswith("[tas_editor] live ended")]
	for line in ended + identical + [l for l in during if "re-run differs" in l or "checkpoint mismatch" in l]:
		h.note("zone_crows editor verify: " + line)
	ok = verdicts == ["VERIFIED"] and bool(identical)
	checks.append((ok, "zone_crows editor verification (pace real): verify=%s, %s, %s" % ("/".join(verdicts) or "-",
		identical[0][len("[tas_editor] "):] if identical else "no 're-run identical'", ended[0][len("[tas_editor] "):] if ended else
		"no 'live ended'")))
	return checks
