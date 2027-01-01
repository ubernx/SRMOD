"""The frozen world simulates the physics objects the run touches and the thrown projectiles (design
2026-11-27-tas-physics-prediction, branch feat-tas-physics-prediction).

Fixture (the user's rule): tools/tas_tests/scripts/garmain10.ltx is a byte copy of
C:\\Documents\\Stalker-SHOC\\tas_exports\\garmain10.ltx (sha1 below, checked when this module is loaded; .gitattributes
keeps git from touching its line ends); the save is a copy of the user's garstart.sav. The project is the fixture with
save_name replaced by the project key and the [editor] section dropped; the script's [editor] verified_env is applied
when it holds values (it is empty in the fixture: the harness's pinned values stand). The foreign level scripts of
l02_garbage are switched off for the runs (h.hide_level_scripts).

Part "probe" (Task 0, design 4.7): the Garbage gate's real state, by tas_editor_physics_dump.
Game 1: the project opened in the editor; the dump (radius 600 m) at the takeover (the frozen world steps no gate,
so after the first run the gate holds its takeover state).
Game 2: outside the editor, a plain load of the copied save with the replayer and its level scripts off (as the
read-only gate probe drove it); the dump at once, after 300 frames, after quicksave/quickload at once and after 300
frames. Every "[tas_editor] phys" line is logged into the scenario's output (the joint lines carry ODE's own motor
values, ode_force/ode_vel, ruling R6). Checks: in each dump the gate (object gar_physic_destroyable_object, or a
ph_door object with a slider joint, z > 150) is found.

Part "physics" (Task 1, design 4.1-4.6), game 3: the project opened in the editor with checkpoints off (a seek re-runs
from a reload):
- gate (ruling R9, amended): the gate is simulated when the second bolt hits it (its "phys join" line at a tick up to the
  ghost's "phys ghost contact" at the gate); no foreign line or scripted join names it; the actor ends more than 1 m past
  the gate's z (the dump's "phys actor" line after the run) and the path's horizon is the script's end; the gate's
  largest displacement ("phys disp" lines) is logged, not judged. Every "phys foreign contact" line names its object.
- bolt: tas_editor_projectiles has the second bolt (the throw at the gate, garmain10 lines 106/114); game 4 opens the
  project again and seeks to its sample + 10 (a re-run by reload): the dump there lists a ghost of kind bolt, active.
- foreign: the dump after the run lists no simulated object that is not a joinable shell (no NPC), and the log has no
  engine error.
Game 5, "ram": the synthetic project tas_test_phys_ram, garmain10 without the "+zoom;" of its line 106 and the
"-zoom;" of its line 114 (no bolt at the gate: the actor runs into it). Either the gate moves (bit 23, a "phys moved"
line names it) and the actor ends past it, or the gate's motor holds it (the dump's force=10000.0000) and the actor
stops at it; logged which; the check fails only on an engine error or a stall without contact.

Game 10, "cut in a play" (Task 3 fix round 1, design 6.2): the synthetic project tas_test_fp_cut, garmain10 through its
line 114 (the "-zoom;" that throws the second bolt at the gate) plus "waitPH(20); -forward; -autosprint; waitPH(10)",
so the path ends while that bolt flies. After the first run (Edit) tas_editor_projectiles has a record with cut=1; then
a seek before the throw and "tas_editor_play 1" with tas_editor_projectiles printed while the play runs, and a seek
with it printed right after the request, before the seek ends: every record's cut= is the same as in Edit in each
block printed outside Edit (the block's state is logged; a block that already stands in Edit again is only logged).

Task 4 (design 8.2, 10; Review Focus 2 and 4), described at their parts below: game 11 "verify", "free flight" and
"ghost teardown"; games 12-13 "advance throw" (with its track, restore, re-run record and live prediction checks);
games 14-15 "tension" (the arrival job on a copy of the user's pregarbagepos.sav); game 16 "selftest" (E1-E3 of
"tas_editor_selftest quick" on garmain10).
"""
import hashlib
import os
import re

NAME = "frozen_physics"
ORDER = 99

FIXTURE = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tas_tests", "scripts", "garmain10.ltx")
FIXTURE_SHA1 = "6a45da87dabbc0609dd9fdaf0b927ddfce9e7d65"
USER_SAVE = "garstart"
LEVEL = "l02_garbage"
KEY = "tas_test_fp"
PLAIN_SAVE = "tas_test_fp_plain"
DUMP_RADIUS = 600
GATE_MIN_Z = 150.0
WAIT_FRAMES = 300
GAME_TIMEOUT_S = 600

PHYS_LINE = re.compile(r"^\[tas_editor\] phys ")
OBJECT_LINE = re.compile(r"^\[tas_editor\] phys id=(\d+) name=(\S+) class=(.*?) active=(\d) sim=(\d) joinable=(\d) pos=(\S+) (\S+) (\S+)(?: cbits=0x[0-9a-f]+)?$")
JOINT_LINE = re.compile(r"^\[tas_editor\] phys joint id=(\d+) ")
LUA_LINE = re.compile(r"^\[tas_editor\] phys lua id=(\d+) .*scheme=(\S+) ")
COUNT_LINE = re.compile(r"^\[tas_editor\] phys count=(\d+)$")
JOINT_TYPE_LINE = re.compile(r"^\[tas_editor\] phys joint id=(\d+) bone=(\S+) type=(\S+) .* force=(\S+) vel=(\S+) ode_force=(\S+) ode_vel=(\S+)$")
ACTOR_LINE = re.compile(r"^\[tas_editor\] phys actor pos=(\S+) (\S+) (\S+)$")
GHOST_LINE = re.compile(r"^\[tas_editor\] phys ghost serial=(\d+) kind=(\S+) active=(\d) pos=(\S+) (\S+) (\S+)$")
MOVED_LINE = re.compile(r"^\[tas_editor\] phys moved id=(\d+) name=(\S+) tick=(\d+)$")
JOIN_LINE = re.compile(r"^\[tas_editor\] phys join id=(\d+) name=(\S+) tick=(\d+) active=(\d) scripted=(\d) live_projectile=(\d)(?: ragdoll=\d influenced=\d legacy=\d proc=\d)?$")
FOREIGN_LINE = re.compile(r"^\[tas_editor\] phys foreign contact notices=(\S+) id=(\d+) name=(\S+) by=(\S+) tick=(\d+)(?: holder=\d+)?$")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=(\S+) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=(-?\d+)$")
NOTICE_LINE = re.compile(r"^\[tas_editor\] notice tick=(\d+) bits=([0-9a-f]+) unvouching=(\d) reason=(.*)$")
PROJECTILE_LINE = re.compile(r"^\[tas_editor\] projectile (\d+) kind=(\S+) section=(\S+) index=(\d+) ")
GATE_NAME = "gar_physic_destroyable_object"
GATE_X = 24.18
GHOST_CONTACT_LINE = re.compile(r"^\[tas_editor\] phys ghost contact serial=(\d+) tick=(\d+) pos=(\S+) (\S+) (\S+)$")
DISP_LINE = re.compile(r"^\[tas_editor\] phys disp id=(\d+) tick=(\d+) disp=(\S+) max=(\S+)$")
NOTICE_SHELL = 1 << 0
NOTICE_MOVED = 1 << 23
RAM_KEY = "tas_test_phys_ram"
BOLT_AFTER = 10

with open(FIXTURE, "rb") as _f:
	_found = hashlib.sha1(_f.read()).hexdigest()
if _found != FIXTURE_SHA1:
	raise RuntimeError("the garmain10 fixture %s has sha1 %s, expected %s" % (FIXTURE, _found, FIXTURE_SHA1))


def fixture_text():
	"""The fixture's text: its bytes as Latin-1, line ends as they are."""
	with open(FIXTURE, "r", encoding="latin-1", newline="") as f:
		return f.read()


def project_text(text, key):
	"""The script with save_name = key, up to its [editor] section (the stored verification is not the project's)."""
	out = []
	for line in text.splitlines(True):
		low = line.strip().lower()
		if low.startswith("[editor]"):
			break
		out.append("save_name = %s\n" % key if low.startswith("save_name") else line)
	return "".join(out)


def verified_env_values(text):
	"""The configuration values of the script's verified_env (tick steps, early start, kick margin, band margin;
	CSessionModel::Environment), {} when the line is empty."""
	# [ \t], not \s: an empty value must not reach into the next lines.
	m = re.search(r"^verified_env[ \t]*=[ \t]*(\S+)[ \t]+(\S+)[ \t]+(\S+)[ \t]+(\S+)", text, re.M)
	if not m:
		return {}
	return {"tas_replayer_level_scripts_early": m.group(2), "tas_strafebot_kick_margin": m.group(3), "tas_strafebot_band_margin": m.group(4)}


# The user's own values (C:\Documents\Stalker-SHOC\user.ltx, read 2026-11-27: tas_replayer_level_scripts_early on,
# tas_strafebot_kick_margin 0.0001, tas_strafebot_band_margin 0.0001), used when the script's verified_env is empty, as
# it is in garmain10: with the harness's pinned values (early 0, margins 0.003/0.002) the route drifts, meets a
# character at tick 414 and stalls at its second zone (Task 1's RED run), as barmain2 did before its verified_env was
# applied.
USER_ENV = {"tas_replayer_level_scripts_early": "1", "tas_strafebot_kick_margin": "0.0001", "tas_strafebot_band_margin": "0.0001"}


assert verified_env_values("verified_env = \r\nverified_pace = \r\nverified_script = \r\n") == {}
assert verified_env_values("verified_env = 1 0 0.003 0.002\r\n") == {"tas_replayer_level_scripts_early": "0",
	"tas_strafebot_kick_margin": "0.003", "tas_strafebot_band_margin": "0.002"}


def marker(name):
	return "[tas_test] fp %s" % name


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


def dump_lines(tag):
	return ["@log fp %s" % tag, "tas_editor_physics_dump %d" % DUMP_RADIUS, "@log fp %s end" % tag]


def gate_lines(lines):
	"""The ids of the gate of one dump (the object named GATE_NAME, or else a ph_door object with a slider joint, at
	z > GATE_MIN_Z; design appendix: the Garbage gate is a sliding P_DSTRBL) and every phys line of it: (ids, lines)."""
	pos, names, sliders = {}, {}, set()
	for line in lines:
		m = OBJECT_LINE.match(line)
		if m:
			pos[m.group(1)] = float(m.group(9))
			names[m.group(1)] = m.group(2)
		m = JOINT_TYPE_LINE.match(line)
		if m and m.group(3) == "slider":
			sliders.add(m.group(1))
	ids = [i for i, n in names.items() if n == GATE_NAME and pos.get(i, -1e9) > GATE_MIN_Z]
	if not ids:
		for line in lines:
			m = LUA_LINE.match(line)
			if m and m.group(2) == "ph_door" and m.group(1) in sliders and pos.get(m.group(1), -1e9) > GATE_MIN_Z:
				ids.append(m.group(1))
	found = []
	for line in lines:
		m = OBJECT_LINE.match(line) or JOINT_LINE.match(line) or LUA_LINE.match(line)
		if m and m.group(1) in ids:
			found.append(line)
	return ids, found


def install_project(h, key, text):
	target = os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")
	h.make_dirs(os.path.dirname(target))
	for path in (target, target + ".tmp", target + ".autosave", target + ".autosave.found", target + ".path", target + ".path.tmp",
			target + ".path.old"):
		if path not in h._added_files:
			h._added_files.append(path)
	h.write_text(target, text)
	h.install_user_save(USER_SAVE, key)


def judge_dumps(h, checks, result, tags, game):
	problem = h.run_problem(result)
	if problem or not result.driver_finished():
		checks.append((False, "frozen_physics probe %s: the run completes (%s)" % (game, problem or "the driver did not finish")))
	log = result.log_lines
	for tag in tags:
		lines = between(log, marker(tag), marker(tag + " end"))
		phys = [l for l in lines if PHYS_LINE.match(l)]
		for line in phys:
			h.note("%s: %s" % (tag, line))
		ids, gate = gate_lines(phys)
		count = [COUNT_LINE.match(l) for l in phys if COUNT_LINE.match(l)]
		for line in gate:
			print("NOTE frozen_physics gate %s: %s" % (tag, line), flush=True)
		checks.append((len(ids) > 0, "frozen_physics probe %s: the gate (%s, or a sliding ph_door, z > %g) is found: ids %s, %s objects dumped" % (
			tag, GATE_NAME, GATE_MIN_Z, " ".join(ids) or "none", count[-1].group(1) if count else "no count line")))


def probe(h, checks, env):
	"""Game 1: the dump at the editor's takeover. Game 2: outside the editor, the dumps after a plain load."""
	name = "tas_test_fp_probe_editor"
	# Since Task 1 the first run moves the gate; a return to tick 0 with checkpoints off reloads and holds the world at
	# the takeover point with no tick run, where the dump reads the takeover state.
	text = ["@log fp begin", "@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu", "tas_editor_checkpoints 0", "tas_editor_open " + KEY,
		"@wait editor edit", "tas_editor_seek 0", "@wait_frames 3", "@wait editor edit"]
	text += dump_lines("takeover")
	text += ["tas_editor_close discard", "@wait_menu", "@log fp end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(text))
	h.write_config(env, name)
	result = h.run_game(GAME_TIMEOUT_S)
	judge_dumps(h, checks, result, ("takeover",), "editor")

	name = "tas_test_fp_probe_plain"
	h.install_user_save(USER_SAVE, PLAIN_SAVE)
	text = ["@log fp begin", "@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu",
		"start server(%s/single/alife/load) client(localhost)" % PLAIN_SAVE, "@wait_level"]
	text += dump_lines("load") + ["@wait_frames %d" % WAIT_FRAMES] + dump_lines("load_300")
	text += ["quicksave", "@wait_frames 10", "quickload", "@wait_frames 5", "@wait_level"]
	text += dump_lines("quickload") + ["@wait_frames %d" % WAIT_FRAMES] + dump_lines("quickload_300")
	text += ["@log fp end", "@flush", "quit", ""]
	h.install_test(name, "\r\n".join(text))
	values = dict(env)
	values.update({"tas_replayer": "0", "tas_replayer_level_scripts": "0", "tas_replayer_saveloaded_default": "0"})
	h.write_config(values, name)
	result = h.run_game(GAME_TIMEOUT_S)
	judge_dumps(h, checks, result, ("load", "load_300", "quickload", "quickload_300"), "plain")


def ram_text(text):
	"""garmain10 without the "+zoom;" of its line 106 and the "-zoom;" of its line 114 (1-based): the bolt is not thrown
	at the gate and the actor runs into it (synthetic, named as such: tas_test_phys_ram)."""
	lines = text.splitlines(True)
	for number, token in ((106, "+zoom;"), (114, "-zoom;")):
		if token not in lines[number - 1]:
			raise RuntimeError("garmain10 line %d has no %s: %r" % (number, token, lines[number - 1]))
		lines[number - 1] = lines[number - 1].replace(token, "", 1)
	return "".join(lines)


def section(lines, tag):
	return between(lines, marker(tag), marker(tag + " end"))


def phys_report(h, tag, lines):
	"""Every phys line of a block into the scenario's output."""
	for line in lines:
		if PHYS_LINE.match(line):
			h.note("%s: %s" % (tag, line))


def engine_lines(log, regex):
	return [m for m in (regex.match(l) for l in log) if m]


def editor_block(tag, extra=()):
	"""A logged block after a run: the path, the notices, the projectiles, the physics dump."""
	return (["@log fp %s" % tag, "tas_editor_dump", "tas_editor_notices", "tas_editor_projectiles"] + list(extra)
		+ ["tas_editor_physics_dump %d" % DUMP_RADIUS, "@log fp %s end" % tag])


def gate_of(lines):
	"""(id, z, the gate's phys lines) of the gate in a dump block, (None, None, []) when it is missing."""
	ids, found = gate_lines([l for l in lines if PHYS_LINE.match(l)])
	if not ids:
		return None, None, []
	for line in lines:
		m = OBJECT_LINE.match(line)
		if m and m.group(1) == ids[0]:
			return ids[0], float(m.group(9)), found
	return ids[0], None, found


def actor_z(lines):
	m = [ACTOR_LINE.match(l) for l in lines if ACTOR_LINE.match(l)]
	return float(m[-1].group(3)) if m else None


def path_of(lines):
	m = [PATH_LINE.match(l) for l in lines if PATH_LINE.match(l)]
	return m[-1] if m else None


def physics(h, checks, env):
	"""Game 3: gate, bolt and foreign on the user's route (design 4.1-4.6)."""
	name = "tas_test_fp_physics"
	# After the first run the playhead stands at tick 0; the seek to the end (a re-run by reload, checkpoints off) puts
	# the world at the run's last sample, where the dump's "phys actor" line reads the actor's end.
	text = ["@log fp begin", "@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu", "tas_editor_checkpoints 0", "tas_editor_open " + KEY, "@wait editor edit",
		"tas_editor_seek 100000", "@wait_frames 3", "@wait editor edit"]
	text += editor_block("run")
	# The second bolt's sample is known only after this run: game 4 seeks to it.
	text += ["tas_editor_close discard", "@wait_menu", "@log fp end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(text))
	h.write_config(env, name)
	result = h.run_game(GAME_TIMEOUT_S)
	problem = h.run_problem(result)
	log = result.log_lines
	run = section(log, "run")
	phys_report(h, "run", run)
	for line in engine_lines(log, JOIN_LINE) + engine_lines(log, MOVED_LINE) + engine_lines(log, FOREIGN_LINE):
		h.note("physics: %s" % line.group(0))
	for line in log:
		if line.startswith("[tas_editor] phys ghost ") or line.startswith("[tas_editor] phys freeze") or line.startswith("[tas_editor] phys door"):
			h.note("physics: %s" % line)
	completed = not problem and result.driver_finished()
	checks.append((completed, "frozen_physics physics: the run completes (%s)" % (problem or ("ok" if completed else "the driver did not finish"))))

	gate_id, gate_z, gate = gate_of(run)
	for line in gate:
		print("NOTE frozen_physics gate after the run: %s" % line, flush=True)
	path = path_of(run)
	z = actor_z(run)
	# Ruling R9 (amended): the gate is simulated when the second bolt hits it, the bolt's ghost touches it, the actor ends
	# past it at the script's end and nothing names it as foreign or scripted; the gate's largest displacement is logged
	# (live and predicted alike it stays below the 1 cm moved threshold on this route: the motor holds it, Task 1 report).
	contacts = [m for m in engine_lines(log, GHOST_CONTACT_LINE) if m.group(1) == "2"]
	at_gate = [m for m in contacts if gate_z is not None and abs(float(m.group(5)) - gate_z) < 1.5 and abs(float(m.group(3)) - GATE_X) < 2.0]
	hit_tick = int(at_gate[0].group(2)) if at_gate else None
	joins = [m for m in engine_lines(log, JOIN_LINE) if m.group(1) == gate_id]
	joined_in_time = [m for m in joins if hit_tick is not None and int(m.group(3)) <= hit_tick]
	foreign_gate = [m for m in engine_lines(log, FOREIGN_LINE) if m.group(2) == gate_id]
	scripted_gate = [m for m in joins if m.group(5) == "1"]
	disp = [float(m.group(4)) for m in engine_lines(log, DISP_LINE) if m.group(1) == gate_id]
	moved = [m for m in engine_lines(log, MOVED_LINE) if m.group(1) == gate_id]
	detail = ("gate %s z=%s; joins at ticks %s; the second bolt's contacts at the gate %s; actor z=%s; %s; foreign lines for it %d, "
		"scripted joins %d; the gate's largest displacement %s m (moved lines %d)") % (
		gate_id, gate_z, [m.group(3) for m in joins], ["%s@%s %s %s" % (m.group(2), m.group(3), m.group(4), m.group(5)) for m in at_gate],
		z, path.group(0) if path else "no path line", len(foreign_gate), len(scripted_gate), "%.5f" % max(disp) if disp else "below 1 mm", len(moved))
	h.note("physics gate: %s" % detail)
	ok = (gate_id is not None and gate_z is not None and z is not None and path is not None and path.group(4) == "end"
		and z > gate_z + 1.0 and at_gate and joined_in_time and not foreign_gate and not scripted_gate)
	checks.append((ok, "frozen_physics gate: the gate is simulated when the bolt's ghost hits it, the actor ends past it at the script's end, "
		"nothing names it as foreign or scripted (%s)" % detail))

	# Every foreign contact names the object it met (a joined shell's untraced geoms carry only its reference object).
	unnamed = [m.group(0) for m in engine_lines(log, FOREIGN_LINE) if m.group(2) == "65535"]
	checks.append((not unnamed, "frozen_physics foreign names: every foreign contact line names its object (%d lines%s)" % (
		len(engine_lines(log, FOREIGN_LINE)), "; unnamed: " + "; ".join(unnamed[:3]) if unnamed else "")))

	# Foreign: no simulated object in the dump that is not a joined (joinable) shell, no engine error.
	sim = [m for m in (OBJECT_LINE.match(l) for l in run) if m and m.group(5) == "1"]
	bad = ["%s %s (%s)" % (m.group(1), m.group(2), m.group(3)) for m in sim if m.group(6) != "1"]
	detail = "simulated in the dump: %s; %s" % (", ".join("%s %s" % (m.group(2), m.group(3)) for m in sim) or "none", problem or "no engine error")
	checks.append((completed and not bad, "frozen_physics foreign: no simulated NPC or other foreign object, no assert or crash (%s%s)" % (
		detail, "; not joinable: " + ", ".join(bad) if bad else "")))

	# The bolt: the second bolt record (the throw at the gate) and the dump at its sample + BOLT_AFTER, re-run by a reload.
	records = [m for m in (PROJECTILE_LINE.match(l) for l in run) if m and m.group(2) == "bolt"]
	if len(records) < 2:
		checks.append((False, "frozen_physics bolt: the second bolt record exists (%d bolt records)" % len(records)))
		return
	index = int(records[1].group(4))
	target = index + BOLT_AFTER
	name = "tas_test_fp_bolt"
	text = ["@log fp begin", "@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu", "tas_editor_checkpoints 0", "tas_editor_open " + KEY, "@wait editor edit",
		"tas_editor_seek %d" % target, "@wait_frames 3", "@wait editor edit"]
	text += dump_lines("bolt")
	text += ["tas_editor_close discard", "@wait_menu", "@log fp end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(text))
	h.write_config(env, name)
	result = h.run_game(GAME_TIMEOUT_S)
	problem = h.run_problem(result)
	block = section(result.log_lines, "bolt")
	phys_report(h, "bolt", block)
	ghosts = [m for m in (GHOST_LINE.match(l) for l in block) if m]
	active = [m for m in ghosts if m.group(2) == "bolt" and m.group(3) == "1"]
	detail = "record index %d, seek %d; ghost lines: %s; %s" % (index, target, "; ".join(m.group(0) for m in ghosts) or "none", problem or "no engine error")
	checks.append((not problem and result.driver_finished() and len(active) > 0,
		"frozen_physics bolt: the dump at the throw's sample + %d lists the bolt's ghost, active (%s)" % (BOLT_AFTER, detail)))


def ram(h, checks, env, original):
	"""Game 5: the synthetic ram project: the actor runs into the gate without a bolt."""
	install_project(h, RAM_KEY, project_text(ram_text(original), RAM_KEY))
	name = "tas_test_fp_ram"
	text = ["@log fp begin", "@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu", "tas_editor_checkpoints 0", "tas_editor_open " + RAM_KEY, "@wait editor edit",
		"tas_editor_seek 100000", "@wait_frames 3", "@wait editor edit"]
	text += editor_block("ram")
	text += ["tas_editor_close discard", "@wait_menu", "@log fp end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(text))
	h.write_config(env, name)
	result = h.run_game(GAME_TIMEOUT_S)
	problem = h.run_problem(result)
	log = result.log_lines
	block = section(log, "ram")
	phys_report(h, "ram", block)
	for line in engine_lines(log, JOIN_LINE) + engine_lines(log, MOVED_LINE) + engine_lines(log, FOREIGN_LINE):
		h.note("ram: %s" % line.group(0))
	gate_id, gate_z, gate = gate_of(block)
	path = path_of(block)
	z = actor_z(block)
	ghosts = [l for l in log if l.startswith("[tas_editor] phys ghost throw")]
	joined = [m for m in engine_lines(log, JOIN_LINE) if m.group(1) == gate_id]
	moved = [m for m in engine_lines(log, MOVED_LINE) if m.group(1) == gate_id]
	held = any(m.group(1) == gate_id and m.group(4) == "10000.0000" for m in (JOINT_TYPE_LINE.match(l) for l in gate) if m)
	through = gate_z is not None and z is not None and z > gate_z + 1.0
	if moved and through:
		outcome = "the actor moved the gate (bit 23) and ended past it"
	elif held:
		outcome = "the gate's motor holds it (force 10000): the actor stopped at it"
	elif moved:
		outcome = "the actor moved the gate (bit 23) but did not end past it"
	else:
		outcome = "the gate did not move"
	stall = path is not None and path.group(4) != "end" and not joined
	detail = "%s; gate %s z=%s; actor z=%s; %s; bolt throws %d; joins %s; moved %s" % (outcome, gate_id, gate_z, z, path.group(0) if path else "no path line",
		len(ghosts), [m.group(3) for m in joined], [m.group(3) for m in moved])
	h.note("ram: %s" % detail)
	ok = not problem and result.driver_finished() and path is not None and not stall
	checks.append((ok, "frozen_physics ram: no crash, no stall without contact (%s%s)" % (detail, "; " + problem if problem else "")))


# Part "checkpoints" (Task 2, design 5): the physics_objects chunk of the savestate.
# Game 6, survey: the project opened with checkpoints every 10 ticks; the path, the projectiles and every SURVEY_STEP-th
# sample, from which the seek targets of games 7 and 8 come (the second bolt's sample, the ghost's first contact at the
# gate, the tick where the actor crosses the gate's z, the tick before the zone of garmain10 line 106 whose +zoom starts
# the second throw's hold).
# Game 7, "round trip": checkpoints every 10 ticks; the first run's records, then a seek into the bolt's flight, to just
# after the ghost's first contact at the gate and to the actor's crossing of the gate's line, each followed by a seek to
# the end; then "tas_editor_checkpoints 0" and the bolt's seek again (by reload) and the end. No "re-run differs" (or
# "re-run throw differs", checkpoint mismatch or suspicion) line; the path hash, the projectile records and the
# projectile_track lines of every block equal the first run's.
# Game 8, "unjoin" (ruling R2): checkpoints every 10 ticks; the dump at tick 0 (the gate's takeover state), the first run's
# hash; a seek into the bolt's flight, then back before line 106's zone; tas_editor_load_text of garmain10 cut after its
# line 105 plus "-forward; -autosprint; waitPH(100)", a seek to the end: the gate (awake at the freeze, joined at tick 0)
# has no contact of the second bolt's ghost (serial 2), no ghost is listed, and its door's joint position equals the
# takeover's within 1e-4 m; then the original text again and a seek to the end: the hash equals the first run's.
RT_KEY = "tas_test_fp_rt"
RT_SURVEY_KEY = "tas_test_fp_rts"
UJ_KEY = "tas_test_fp_uj"
SURVEY_STEP = 5
CHECKPOINT_TICKS = 10
GATE_AFTER_CONTACT = 3
ZOOM_ZONE_Z = 166.457		# garmain10 line 106: zone(27.447, 1.399, 166.457 | ...), then +zoom on the same line
ZOOM_ZONE_MARGIN = 3.0		# the seek goes to the last survey sample more than this before the zone's z
UNJOIN_TAIL = "-forward; -autosprint; waitPH(100)"
HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=(\S+)$")
SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) pos=(\S+) (\S+) (\S+) ")
TRACK_ANY = re.compile(r"^\[tas_editor\] (track |error: no live throw)")
DIFFERS_LINE = re.compile(r"^\[tas_editor\] (warning: re-run differs|re-run throw differs|checkpoint (suspect(ed|ion)|mismatch))")


def bits_float(text):
	import struct
	return struct.unpack("<f", struct.pack("<I", int(text, 16)))[0]


def ck_block(tag, samples=None):
	"""A logged block of the checkpoint games: path, hash, projectiles, the two live tracks, the physics dump, and the
	samples of the given ticks."""
	lines = ["@log fp %s" % tag, "tas_editor_dump", "tas_editor_hash", "tas_editor_projectiles", "tas_editor_projectile_track 0",
		"tas_editor_projectile_track 1"]
	if samples:
		lines += ["@same_frame %d" % len(samples)] + ["tas_editor_sample %d" % t for t in samples]
	lines += ["tas_editor_physics_dump %d" % DUMP_RADIUS, "@log fp %s end" % tag]
	return lines


def seek(tick):
	return ["tas_editor_seek %d" % tick, "@wait_frames 3", "@wait editor edit"]


def records_of(lines):
	"""What a block holds that a re-run must reproduce: the hash, the projectile lines, the track lines."""
	hashes = [m.group(2) for m in (HASH_LINE.match(l) for l in lines) if m]
	projectiles = [l for l in lines if l.startswith("[tas_editor] projectile")]
	tracks = [l for l in lines if TRACK_ANY.match(l)]
	return hashes[-1] if hashes else None, projectiles, tracks


def survey(h, checks, env, original):
	"""Game 6: the seek targets. None when the run does not give them (a check says why)."""
	install_project(h, RT_SURVEY_KEY, project_text(original, RT_SURVEY_KEY))
	name = "tas_test_fp_survey"
	text = ["@log fp begin", "@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu", "tas_editor_checkpoint_ticks %d" % CHECKPOINT_TICKS,
		"tas_editor_open " + RT_SURVEY_KEY, "@wait editor edit"]
	text += ck_block("survey", list(range(0, 5536, SURVEY_STEP)) + [5535])
	text += ["tas_editor_close discard", "@wait_menu", "@log fp end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(text))
	h.write_config(env, name)
	result = h.run_game(GAME_TIMEOUT_S)
	problem = h.run_problem(result)
	log = result.log_lines
	block = section(log, "survey")
	samples = {}
	for m in (SAMPLE_LINE.match(l) for l in block):
		if m:
			samples[int(m.group(1))] = (bits_float(m.group(2)), bits_float(m.group(3)), bits_float(m.group(4)))
	records = [m for m in (PROJECTILE_LINE.match(l) for l in block) if m and m.group(2) == "bolt"]
	gate_id, gate_z, _ = gate_of(block)
	contacts = [m for m in engine_lines(log, GHOST_CONTACT_LINE) if m.group(1) == "2" and gate_z is not None
		and abs(float(m.group(5)) - gate_z) < 1.5 and abs(float(m.group(3)) - GATE_X) < 2.0]
	ticks = sorted(samples)
	cross = [t for t in ticks if gate_z is not None and samples[t][2] > gate_z]
	reach = [t for t in ticks if samples[t][2] >= ZOOM_ZONE_Z - ZOOM_ZONE_MARGIN]
	before_zoom = [t for t in ticks if reach and t < reach[0]]
	path = path_of(block)
	targets = None
	if not problem and len(records) >= 2 and contacts and cross and before_zoom and path:
		# The last survey sample before the route (north from z -305) first comes within the margin of the zone.
		zoom_seek = before_zoom[-1]
		targets = {"bolt": int(records[1].group(4)) + BOLT_AFTER, "contact": int(contacts[0].group(2)) + GATE_AFTER_CONTACT, "cross": cross[0],
			"zoom": zoom_seek, "gate": gate_id, "ticks": int(path.group(1))}
	detail = "%s; bolt records %d; gate %s z=%s; contacts at the gate %s; first sample past the gate %s; targets %s" % (
		problem or "no engine error", len(records), gate_id, gate_z, [m.group(2) for m in contacts], cross[:1], targets)
	h.note("survey: %s" % detail)
	checks.append((targets is not None, "frozen_physics survey: the seek targets are found (%s)" % detail))
	return targets


def round_trip(h, checks, env, original, targets):
	"""Game 7: re-runs from checkpoints and from a reload reproduce the first run (design 5, acceptance)."""
	install_project(h, RT_KEY, project_text(original, RT_KEY))
	name = "tas_test_fp_round_trip"
	text = ["@log fp begin", "@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu", "tas_editor_checkpoint_ticks %d" % CHECKPOINT_TICKS,
		"tas_editor_open " + RT_KEY, "@wait editor edit"]
	text += ck_block("rt first")
	for tag in ("bolt", "contact", "cross"):
		text += seek(targets[tag]) + seek(100000) + ck_block("rt " + tag)
	text += ["tas_editor_checkpoints 0"] + seek(targets["bolt"]) + seek(100000) + ck_block("rt reload") + ["tas_editor_checkpoints 1"]
	text += ["tas_editor_close discard", "@wait_menu", "@log fp end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(text))
	h.write_config(env, name)
	result = h.run_game(GAME_TIMEOUT_S)
	problem = h.run_problem(result)
	log = result.log_lines
	differs = [l for l in log if DIFFERS_LINE.match(l)]
	first = records_of(section(log, "rt first"))
	bad = []
	for tag in ("bolt", "contact", "cross", "reload"):
		got = records_of(section(log, "rt " + tag))
		h.note("round trip %s: hash %s, %d projectile lines, %d track lines" % (tag, got[0], len(got[1]), len(got[2])))
		if got[0] is None or got[0] != first[0]:
			bad.append("%s: hash %s (first %s)" % (tag, got[0], first[0]))
		if got[1] != first[1]:
			bad.append("%s: projectile lines differ (%d against %d)" % (tag, len(got[1]), len(first[1])))
		if got[2] != first[2]:
			bad.append("%s: track lines differ" % tag)
	for line in differs[:5]:
		h.note("round trip: %s" % line)
	ok = not problem and result.driver_finished() and first[0] is not None and len(first[1]) >= 2 and not differs and not bad
	checks.append((ok, "frozen_physics round trip: seeks into the bolt's flight (%d), after its gate contact (%d) and to the actor's "
		"crossing (%d), each with a seek to the end, and a reload seek, re-run as the first run (hash %s, %d projectile lines; %s%s%s)" % (
		targets["bolt"], targets["contact"], targets["cross"], first[0], len(first[1]), problem or "no engine error",
		"; differs: " + " | ".join(differs[:3]) if differs else "", "; " + "; ".join(bad) if bad else "")))


def joint_position(lines, gate_id):
	"""The gate's slider position (the joint line's angle) in a dump block, None when missing."""
	for m in (JOINT_TYPE_LINE.match(l) for l in lines):
		if m and m.group(1) == gate_id and m.group(3) == "slider":
			a = re.search(r" angle=(\S+) ", m.group(0))
			return float(a.group(1)) if a and a.group(1) != "-" else None
	return None


def unjoin(h, checks, env, original, targets):
	"""Game 8 (ruling R2): a re-simulation from before the second throw that throws nothing, then the original again."""
	install_project(h, UJ_KEY, project_text(original, UJ_KEY))
	lines = original.splitlines(True)
	cut = "".join(lines[:105])
	if not cut.endswith("\n"):
		cut += "\n"
	cut += UNJOIN_TAIL + "\n"
	tests = h.appdata_tests_dir()
	h.install_appdata_file(os.path.join(tests, "tas_test_fp_uj_cut.ltx"), project_text(cut, UJ_KEY))
	h.install_appdata_file(os.path.join(tests, "tas_test_fp_uj_full.ltx"), project_text(original, UJ_KEY))
	name = "tas_test_fp_unjoin"
	text = ["@log fp begin", "@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu", "tas_editor_checkpoint_ticks %d" % CHECKPOINT_TICKS,
		"tas_editor_open " + UJ_KEY, "@wait editor edit"]
	text += ck_block("uj first")
	text += seek(0) + ["@log fp uj takeover", "tas_editor_physics_dump %d" % DUMP_RADIUS, "@log fp uj takeover end"]
	text += seek(targets["bolt"]) + seek(targets["zoom"])
	text += ["@log fp uj cut", "tas_editor_load_text tas_test_fp_uj_cut.ltx", "@wait_frames 3", "@wait editor edit"] + seek(100000)
	text += ck_block("uj cut dump") + ["@log fp uj cut end"]
	text += ["tas_editor_load_text tas_test_fp_uj_full.ltx", "@wait_frames 3", "@wait editor edit"] + seek(100000) + ck_block("uj again")
	text += ["tas_editor_close discard", "@wait_menu", "@log fp end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(text))
	h.write_config(env, name)
	result = h.run_game(GAME_TIMEOUT_S)
	problem = h.run_problem(result)
	log = result.log_lines
	gate_id = targets["gate"]
	takeover = joint_position(section(log, "uj takeover"), gate_id)
	cut_lines = section(log, "uj cut")
	cut_dump = section(log, "uj cut dump")
	phys_report(h, "unjoin cut", cut_dump)
	after = joint_position(cut_dump, gate_id)
	contacts = [m.group(0) for m in engine_lines(cut_lines, GHOST_CONTACT_LINE) if m.group(1) == "2"]
	ghosts = [m.group(0) for m in (GHOST_LINE.match(l) for l in cut_dump) if m]
	cut_path = path_of(cut_dump)
	first = records_of(section(log, "uj first"))[0]
	again = records_of(section(log, "uj again"))[0]
	# A checkpoint mismatch would carry the re-simulations out by reload, which reproduces the first run without the restore.
	differs = [l for l in log if DIFFERS_LINE.match(l)]
	detail = ("gate %s position at the takeover %s, after the cut run %s; contacts of ghost 2 in the cut run %s; ghosts listed %s; cut path %s; "
		"hash first %s, again %s; differs lines %s; %s") % (gate_id, takeover, after, contacts[:2] or "none", ghosts or "none",
		cut_path.group(0) if cut_path else "none", first, again, differs[:2] or "none", problem or "no engine error")
	h.note("unjoin: %s" % detail)
	ok = (not problem and result.driver_finished() and takeover is not None and after is not None and abs(after - takeover) <= 1e-4
		and not contacts and not ghosts and cut_path is not None and cut_path.group(4) == "end" and first is not None and again == first and not differs)
	checks.append((ok, "frozen_physics unjoin: a re-simulation without the second throw leaves the gate in its takeover state, the "
		"original text again re-runs as the first run (%s)" % detail))


# Part "late join" (Task 2 fix round 1): the path that puts a shell joined after a checkpoint back to its baseline.
# Game 9: the synthetic project tas_test_fp_latejoin (named as such) on garstart: from the start the actor sprints (jump
# held) north-west to x 34, north to z -277.4, east until the rack under the sleeping crates gar_surprise_box_0012/0013
# stops it (at the takeover: id 2175 at 40.37 1.94 -276.76, asleep, joinable; walking into it was tried first: the rack
# and a wall at z -293.8 keep the actor off), then throws its bolt at the crate from about 1.3 m: the ghost's contact
# joins the crate (tick 927 on this build). Checkpoints off: open, seek 0 (a reload holds the takeover), the
# dump (the crate's baseline pose); checkpoints on, every 10 ticks: a seek to the end builds them (the first run's hash);
# a seek back to LATE_JOIN_BACK (before any crate is reached) and its dump; a seek to the end again. Checks: an object
# joins at a tick after LATE_JOIN_BACK; the seek back logs "phys unjoin id=" for it; the dump there shows it not simulated
# at its takeover position (4 decimals); no re-run differs or checkpoint mismatch line; the end hash equals the first run's.
LJ_KEY = "tas_test_fp_latejoin"
LATE_JOIN_RUN = 200
LATE_JOIN_THROW_YAW = 130	# from where the rack stops the actor (about 39.36, -275.90) to the crate 2175: the bolt's ghost joins it
LATE_JOIN_BACK = 50
UNJOIN_LINE = re.compile(r"^\[tas_editor\] phys unjoin id=(\d+) tick=(\d+)$")


def late_join_text(original):
	"""The fixture's [script_stats] (start zone, save) and a sprint at the crates (synthetic: tas_test_fp_latejoin)."""
	head = original.split("[script_event]")[0]
	return head + ("[script_event]\nyaw(-27.58);pitch(0);+autosprint;+forward;+jump;\nzone(20, -5, -310 | 34, 10, -250)\nyaw(0);\n"
		"zone(20, -5, -277.4 | 45, 10, -250)\nyaw(90);\nwaitPH(%d);-jump;-forward;-autosprint;waitPH(50);\n"
		"yaw(%g);pitch(0);+zoom;waitPH(40);-zoom;waitPH(200)\n" % (LATE_JOIN_RUN, LATE_JOIN_THROW_YAW))


def object_pos(lines, oid):
	for m in (OBJECT_LINE.match(l) for l in lines):
		if m and m.group(1) == oid:
			return m
	return None


def late_join(h, checks, env, original):
	"""Game 9: a shell that joins after a checkpoint, then a restore of that checkpoint."""
	install_project(h, LJ_KEY, project_text(late_join_text(original), LJ_KEY))
	name = "tas_test_fp_latejoin"
	text = ["@log fp begin", "@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu", "tas_editor_checkpoint_ticks %d" % CHECKPOINT_TICKS,
		"tas_editor_checkpoints 0", "tas_editor_open " + LJ_KEY, "@wait editor edit"] + seek(0)
	text += ["@log fp lj takeover", "tas_editor_physics_dump %d" % DUMP_RADIUS, "@log fp lj takeover end", "tas_editor_checkpoints 1"]
	text += seek(100000) + ck_block("lj first") + ["@log fp lj back"] + seek(LATE_JOIN_BACK)
	text += ["tas_editor_physics_dump %d" % DUMP_RADIUS, "@log fp lj back end"] + seek(100000) + ck_block("lj again")
	text += ["tas_editor_close discard", "@wait_menu", "@log fp end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(text))
	h.write_config(env, name)
	result = h.run_game(GAME_TIMEOUT_S)
	problem = h.run_problem(result)
	log = result.log_lines
	for line in log:
		if line.startswith("[tas_editor] phys join ") or line.startswith("[tas_editor] phys unjoin") or line.startswith("[tas_editor] phys error"):
			h.note("late join: %s" % line)
	late = [m for m in engine_lines(log, JOIN_LINE) if int(m.group(3)) > LATE_JOIN_BACK]
	oid = late[0].group(1) if late else None
	back = section(log, "lj back")
	unjoins = [m for m in engine_lines(back, UNJOIN_LINE) if m.group(1) == oid]
	before = object_pos(section(log, "lj takeover"), oid) if oid else None
	after = object_pos(back, oid) if oid else None
	same_pose = before is not None and after is not None and before.group(7, 8, 9) == after.group(7, 8, 9)
	differs = [l for l in log if DIFFERS_LINE.match(l)]
	first = records_of(section(log, "lj first"))[0]
	again = records_of(section(log, "lj again"))[0]
	detail = ("late joins %s; unjoin lines for %s: %d; takeover %s; after the seek back %s; differs %s; hash first %s, again %s; %s") % (
		["%s@%s" % (m.group(1), m.group(3)) for m in late], oid, len(unjoins), before.group(0) if before else "none",
		after.group(0) if after else "none", differs[:2] or "none", first, again, problem or "no engine error")
	h.note("late join: %s" % detail)
	ok = (not problem and result.driver_finished() and oid is not None and unjoins and after is not None and after.group(5) == "0"
		and same_pose and not differs and first is not None and again == first)
	checks.append((ok, "frozen_physics late join: a shell joined after a checkpoint goes back to its baseline and out of the set at a "
		"seek before its join, and the run to the end again equals the first (%s)" % detail))


CUT_KEY = "tas_test_fp_cut"
CUT_LINES = 114			# garmain10 line 114 throws the second bolt ("-zoom;" in its zone at z 225)
CUT_TAIL = "waitPH(20); -forward; -autosprint; waitPH(10)"
CUT_PLAY_FROM = 5100	# before the second bolt's sample (5180)
STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
CUT_FIELD = re.compile(r"^\[tas_editor\] projectile (\d+) kind=(\S+) .* index=(\d+) .* end_index=(\d+) .* cut=([01]) rest=([01])$")


def cut_values(lines):
	"""The state of a block and its records' (i, kind, index, end_index, cut, rest)."""
	states = [m.group(1) for m in (STATE_LINE.match(l) for l in lines) if m]
	records = [m.groups() for m in (CUT_FIELD.match(l) for l in lines) if m]
	return (states[-1] if states else None), records


def cut_in_play(h, checks, env, original):
	"""Game 10: a flight cut by the path's end reads cut=1 in a play and a seek over the finished path, as in Edit."""
	lines = original.splitlines(True)
	text = "".join(lines[:CUT_LINES])
	if not text.endswith("\n"):
		text += "\n"
	text += CUT_TAIL + "\n"
	install_project(h, CUT_KEY, project_text(text, CUT_KEY))
	name = "tas_test_fp_cut_play"
	block = lambda tag: ["@log fp %s" % tag, "tas_editor_dump", "tas_editor_projectiles", "@log fp %s end" % tag]
	script = ["@log fp begin", "@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu", "tas_editor_checkpoint_ticks %d" % CHECKPOINT_TICKS,
		"tas_editor_open " + CUT_KEY, "@wait editor edit"] + seek(100000) + block("cut edit")
	script += seek(CUT_PLAY_FROM) + ["tas_editor_play 1", "@wait_ms 1500"] + block("cut play") + ["tas_editor_pause", "@wait editor edit"]
	script += ["tas_editor_seek 100000", "@wait_frames 1"] + block("cut seek") + ["@wait editor edit"] + block("cut after")
	script += ["tas_editor_close discard", "@wait_menu", "@log fp end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(script))
	h.write_config(env, name)
	result = h.run_game(GAME_TIMEOUT_S)
	problem = h.run_problem(result)
	log = result.log_lines
	state0, edit = cut_values(section(log, "cut edit"))
	bad, seen = [], []
	if state0 != "edit" or not any(r[4] == "1" for r in edit):
		bad.append("Edit block: state %s, records %s (want a cut=1)" % (state0, edit))
	edit_cut = [(r[1], r[2], r[4]) for r in edit]
	compared = 0
	for tag in ("cut play", "cut seek", "cut after"):
		state, recs = cut_values(section(log, tag))
		got = [(r[1], r[2], r[4]) for r in recs]
		seen.append("%s: state %s, %s" % (tag, state, " ".join("%s@%s cut=%s" % g for g in got)))
		if got != edit_cut:
			bad.append("%s (state %s): %s, Edit %s" % (tag, state, got, edit_cut))
		if state not in (None, "edit"):
			compared += 1
	for line in seen:
		h.note("cut in a play: %s" % line)
	if compared == 0:
		bad.append("no block was printed outside Edit")
	ok = not problem and result.driver_finished() and not bad
	checks.append((ok, "frozen_physics cut in a play: a flight cut by the path's end reads the same cut= in a play and a seek "
		"over the finished path as in Edit (Edit %s; %s; %s%s)" % (" ".join("%s@%s cut=%s" % g for g in edit_cut), "; ".join(seen),
		problem or "no engine error", "; " + "; ".join(bad) if bad else "")))


# Part "verify" (Task 4, design 8.2 checks 1 and 2, Review Focus 2), game 11: garmain10 with checkpoints every 10 ticks
# and the fast verify pace. The first run's records; a seek into the second bolt's flight and the dump there ("flight
# 1"); "tas_editor_verify" started while that ghost flies (a live run from a reload); the verdict, the live records and
# the live tracks 0 and 1 with their pred= points; a seek into the flight again ("flight 2"); "tas_editor_reset" (a reset
# by reload) and the seek into the flight once more ("flight 3"); "tas_editor_close discard" while the ghost flies.
# Checks:
# - verify: VERIFIED, or DIFFERS after the gate's first contact (the second bolt's ghost at the gate, survey); the field
#   and the tick are logged.
# - free flight: per live track, every pred= point equals the live point within FREE_FLIGHT_TOLERANCE up to the first
#   contact (the predicted record's impact= point, the free flight before it); the distance per tick after it is logged
#   (its largest, and for the gate's bolt the one at the gate's first contact).
# - ghost teardown: no assert, crash or "phys error" line, the game exits cleanly; the three flight dumps list the same
#   ghosts and the same count of physics objects (no shell is left behind by the live run or by the reset); the hash
#   after the reset equals the first run's.
V_KEY = "tas_test_fp_v"
FREE_FLIGHT_TOLERANCE = 0.001
FLIGHT_DELAY_TICKS = 2		# the held start of a flight (frozen_fire_zoom, design 4.3): left out of the free-flight comparison
VERIFY_ENV = {"tas_editor_verify_pace": "fast"}
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
PROJ_FULL = re.compile(r"^\[tas_editor\] projectile (\d+) kind=(\S+) section=\S+ index=(\d+) .* live=([01]) impact=(-?\d+) end_index=(\d+) "
	r"end=\S+ \S+ \S+ cut=([01]) rest=([01])$")
TRACK_POINT = re.compile(r"^\[tas_editor\] track (\d+) (\d+) pos=([0-9A-Fa-f]{8}) ([0-9A-Fa-f]{8}) ([0-9A-Fa-f]{8}) "
	r"pred=(?:([0-9A-Fa-f]{8}) ([0-9A-Fa-f]{8}) ([0-9A-Fa-f]{8})|-)$")
PHYS_ERROR = re.compile(r"^\[tas_editor\] phys error")


def records_full(lines):
	"""[(i, kind, index, live, impact, end_index, cut, rest)] of the projectile lines of a block."""
	return [(int(m.group(1)), m.group(2), int(m.group(3)), int(m.group(4)), int(m.group(5)), int(m.group(6)), int(m.group(7)), int(m.group(8)))
		for m in (PROJ_FULL.match(l) for l in lines) if m]


def track_of(lines, i):
	"""{k: (live point, predicted point or None)} of live track i in a block."""
	out = {}
	for m in (TRACK_POINT.match(l) for l in lines):
		if m and int(m.group(1)) == i:
			live = tuple(bits_float(m.group(j)) for j in (3, 4, 5))
			pred = tuple(bits_float(m.group(j)) for j in (6, 7, 8)) if m.group(6) else None
			out[int(m.group(2))] = (live, pred)
	return out


def distance(a, b):
	return sum((a[j] - b[j]) ** 2 for j in range(3)) ** 0.5


def ghosts_and_count(lines):
	ghosts = [m.group(1, 2, 3) for m in (GHOST_LINE.match(l) for l in lines) if m]
	count = [m.group(1) for m in (COUNT_LINE.match(l) for l in lines) if m]
	return ghosts, (count[-1] if count else None)


def verify_flight(h, checks, env, original, targets):
	"""Game 11: Verify, the live tracks against the prediction, and the ghost's teardown by a live run, a reset and a close."""
	install_project(h, V_KEY, project_text(original, V_KEY))
	name = "tas_test_fp_verify"
	bolt = targets["bolt"]
	text = ["@log fp begin", "@timeout %d" % (VERIFY_TIMEOUT_S - 30), "@wait_menu", "tas_editor_checkpoint_ticks %d" % CHECKPOINT_TICKS,
		"tas_editor_open " + V_KEY, "@wait editor edit"]
	text += ck_block("v first")
	text += seek(bolt) + dump_lines("v flight1")
	text += ["tas_editor_verify", "@wait_frames 3", "@wait editor edit", "@log fp v verify", "tas_editor_dump", "tas_editor_projectiles live",
		"tas_editor_projectile_track 0", "tas_editor_projectile_track 1", "@log fp v verify end"]
	text += seek(bolt) + dump_lines("v flight2")
	text += ["tas_editor_reset", "@wait_frames 3", "@wait editor edit"] + seek(bolt) + dump_lines("v flight3") + ck_block("v reset")
	text += ["tas_editor_close discard", "@wait_menu", "@log fp end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(text))
	values = dict(env)
	values.update(VERIFY_ENV)
	h.write_config(values, name)
	result = h.run_game(VERIFY_TIMEOUT_S)
	problem = h.run_problem(result)
	log = result.log_lines
	completed = not problem and result.driver_finished()
	first_block = section(log, "v first")
	verify_block = section(log, "v verify")
	contact = targets["contact"] - GATE_AFTER_CONTACT

	# Verify.
	verdict = [VERIFY_LINE.match(l) for l in verify_block if VERIFY_LINE.match(l)]
	v = verdict[-1] if verdict else None
	if v:
		h.note("verify: %s (the gate's first contact at tick %d)" % (v.group(0), contact))
	ok = completed and v is not None and (v.group(1) == "VERIFIED" or (v.group(1) == "DIFFERS" and int(v.group(2)) > contact))
	checks.append((ok, "frozen_physics verify: VERIFIED, or DIFFERS after the gate's first contact at tick %d (%s; %s)" % (
		contact, v.group(0) if v else "no verify line", problem or "no engine error")))

	# Free flight.
	predicted = records_full(first_block)
	for line in [l for l in verify_block if l.startswith("[tas_editor] projectile")]:
		h.note("verify live record: %s" % line)
	bad, good = [], []
	for i in (0, 1):
		track = track_of(verify_block, i)
		if not track:
			bad.append("track %d: no points" % i)
			continue
		live_index = [r for r in records_full(verify_block) if r[0] == i]
		index = live_index[0][2] if live_index else None
		same = [r for r in predicted if r[2] == index and r[1] == (live_index[0][1] if live_index else None)]
		impact = same[0][4] if same else -1
		# The held start (points before FLIGHT_DELAY_TICKS) is left out, as frozen_fire_zoom does: the live point 0 is
		# the real object's position before the reject moved it into the throw (where the fake missile stood), the
		# prediction's point 0 is the release point. Its distances are logged.
		held = ["%d:%.4f" % (k, distance(p[0], p[1])) for k, p in sorted(track.items()) if p[1] is not None and k < FLIGHT_DELAY_TICKS]
		before = [(k, distance(p[0], p[1])) for k, p in sorted(track.items()) if p[1] is not None and k >= FLIGHT_DELAY_TICKS
			and (impact < 0 or k < impact)]
		after = [(k, distance(p[0], p[1])) for k, p in sorted(track.items()) if p[1] is not None and impact >= 0 and k >= impact]
		missing = [k for k, p in track.items() if p[1] is None and (impact < 0 or k < impact)]
		worst = max(before, key=lambda e: e[1]) if before else None
		at_gate = [distance(p[0], p[1]) for k, p in track.items() if p[1] is not None and index is not None and index + k == contact]
		nonzero = [e for e in after if e[1] > 0.0]
		detail = ("track %d (index %s, impact point %d, %d points): held start %s; from point %d up to the first contact %d points, largest "
			"distance %s; missing pred %s; after it (%d points) largest %s, first non-zero %s, at the gate's first contact (tick %d) %s; per tick "
			"after it %s") % (i, index, impact, len(track), " ".join(held) or "-", FLIGHT_DELAY_TICKS, len(before),
			"%.6f m at point %d" % (worst[1], worst[0]) if worst else "-", missing[:5] or "none", len(after),
			"%.6f m at point %d" % max(after, key=lambda e: e[1])[::-1] if after else "-", "%d:%.6f" % nonzero[0] if nonzero else "none",
			contact, "%.6f m" % at_gate[0] if at_gate else "-", " ".join("%d:%.4f" % e for e in after[:40]) + (" ..." if len(after) > 40 else ""))
		h.note("free flight: " + detail)
		if not before or missing or worst[1] > FREE_FLIGHT_TOLERANCE:
			bad.append(detail)
		else:
			good.append("track %d: %d points up to the first contact, largest %.6f m" % (i, len(before), worst[1]))
	checks.append((completed and not bad, "frozen_physics free flight: every predicted point equals the live point within %g m up to the first "
		"contact (%s%s)" % (FREE_FLIGHT_TOLERANCE, "; ".join(good), "; " + " | ".join(bad) if bad else "")))

	# Ghost teardown.
	flights = [ghosts_and_count(section(log, "v flight%d" % n)) for n in (1, 2, 3)]
	phys_report(h, "v flight1", section(log, "v flight1"))
	errors = [l for l in log if PHYS_ERROR.match(l)]
	first_hash = records_of(first_block)[0]
	reset_hash = records_of(section(log, "v reset"))[0]
	same = flights[0][0] and all(f == flights[0] for f in flights)
	detail = ("flight dumps (ghosts, object count): %s; hash first %s, after the reset %s; phys error lines %s; %s") % (
		" | ".join("%s count=%s" % (["%s %s active=%s" % g for g in f[0]], f[1]) for f in flights), first_hash, reset_hash, errors[:2] or "none",
		problem or "no engine error, the game exited cleanly")
	h.note("ghost teardown: " + detail)
	ok = completed and same and not errors and first_hash is not None and reset_hash == first_hash
	checks.append((ok, "frozen_physics ghost teardown: a live run, a reset by reload and a close started while the bolt's ghost flies leave "
		"no shell behind and end without an assert (%s)" % detail))


# Part "advance throw" (Task 4, Review Focus 4, rulings R3 and R15), games 12 and 13: the synthetic project
# tas_test_fp_adv on garstart (named as such), ADV_BODY: garstart starts with the bolt in hand (no slot pulse, R3), but
# R3's "waitPH(20)" before the "+fire" threw nothing (path 526 ticks, no record: the bolt is not ready to throw 20 ticks
# after the load), so the press waits 100 ticks. Game 12: the frozen first run gives the throw's sample S (the record's
# index). Game 13: checkpoints every 5 ticks; probes "tas_editor_advance tick S-1" (the throw is frozen: a ghost) and
# "tick S+1" (the real bolt is already active at the freeze: it joins in the freeze's scan of the awake shells), each
# with the records and the dump at its epoch + ADV_AFTER, logged; then the run: "tas_editor_advance tick S" (the world
# stands at the throw's sample: the throw ran live and its reject event is still queued, the first frozen tick handles
# it and the real bolt joins at its activation, "phys join activated"): the path, its records, a seek to the epoch +
# ADV_AFTER and the dump there, a seek to the end and its block; then a seek back to the epoch + ADV_AFTER + 2 (a
# checkpoint after the join) and to the end; then a seek to the epoch + 1 (the epoch checkpoint: taken before the first
# frozen tick, so before the join, R15) and to the end again; at last "tas_editor_prediction live" (the live-part track
# path: every re-simulation a live run) and its records and live track 0, logged.
# Checks:
# - advance throw: the real bolt joins as a live projectile at its activation in the first frozen tick ("phys join ...
#   live_projectile=1" and "phys join activated" for its id), the dump at the epoch + ADV_AFTER lists it simulated, the
#   path's record of the throw is live and its flight goes on past the epoch;
# - advance throw track: the record's end point equals the real bolt's position in the dump at the path's end within
#   1e-4 m (the dump's resolution): its track follows its object;
# - advance throw restore: the re-runs from the checkpoint after the join and from the epoch checkpoint before it give
#   the advance's hash, with no re-run-differs or checkpoint mismatch line, and the seek back restored the epoch.
ADV_KEY = "tas_test_fp_adv"
ADV_BODY = "waitPH(100); +fire; waitPH(5); -fire; waitPH(300)\n"
ADV_CHECKPOINT_TICKS = 5
ADV_AFTER = 10
JOIN_ACTIVATED = re.compile(r"^\[tas_editor\] phys join activated id=(\d+) tick=(\d+) before_wake=(\d)$")
PROJ_END = re.compile(r"^\[tas_editor\] projectile \d+ kind=bolt .* end=([0-9A-Fa-f]{8}) ([0-9A-Fa-f]{8}) ([0-9A-Fa-f]{8}) cut=")
RESTORED = re.compile(r"^\[tas_editor\] checkpoint restored tick=(\d+) ")
LEAVE_LINE = re.compile(r"^\[tas_editor\] phys leave id=(\d+) name=\S+ tick=(\d+) \(its destroy time\)$")


def adv_text(original):
	return original.split("[script_event]")[0] + "[script_event]\n" + ADV_BODY


def adv_noted(line):
	return (line.startswith("[tas_editor] phys join") or line.startswith("[tas_editor] phys unjoin") or line.startswith("[tas_editor] phys error")
		or line.startswith("[tas_editor] phys moved") or line.startswith("[tas_editor] phys leave") or line.startswith("[tas_editor] phys ghost throw")
		or line.startswith("[tas_editor] advance") or line.startswith("[tas_editor] advanced") or line.startswith("[tas_editor] checkpoint restored")
		or line.startswith("[tas_editor] phys freeze") or line.startswith("[tas_editor] the epoch") or line.startswith("[tas_editor] projectile")
		or line.startswith("[tas_editor] path ") or line.startswith("[tas_editor] live") or TRACK_ANY.match(line) is not None or "name=bolt" in line)


def advance_throw(h, checks, env, original):
	"""Games 12 and 13: the advance's freeze right after a live throw."""
	install_project(h, ADV_KEY, project_text(adv_text(original), ADV_KEY))
	name = "tas_test_fp_adv_first"
	text = ["@log fp begin", "@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu", "tas_editor_checkpoint_ticks %d" % ADV_CHECKPOINT_TICKS,
		"tas_editor_open " + ADV_KEY, "@wait editor edit"] + ck_block("adv first")
	text += ["tas_editor_close discard", "@wait_menu", "@log fp end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(text))
	h.write_config(env, name)
	result = h.run_game(GAME_TIMEOUT_S)
	problem = h.run_problem(result)
	first = section(result.log_lines, "adv first")
	frozen = [r for r in records_full(first) if r[1] == "bolt"]
	for line in first:
		if line.startswith("[tas_editor] projectile") or line.startswith("[tas_editor] path "):
			h.note("advance throw first: %s" % line)
	if problem or not frozen:
		checks.append((False, "frozen_physics advance throw: the frozen run throws the bolt (%s; records %s)" % (problem or "no engine error", frozen)))
		return
	index = frozen[0][2]
	epoch = index
	name = "tas_test_fp_adv"
	text = ["@log fp begin", "@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu", "tas_editor_checkpoint_ticks %d" % ADV_CHECKPOINT_TICKS,
		"tas_editor_open " + ADV_KEY, "@wait editor edit"]
	for e in (index - 1, index + 1):
		text += ["@log fp adv probe %d" % e, "tas_editor_advance tick %d" % e, "@wait_frames 3", "@wait editor edit", "tas_editor_projectiles"]
		text += seek(e + ADV_AFTER) + ["tas_editor_physics_dump %d" % DUMP_RADIUS, "@log fp adv probe %d end" % e]
	text += ["@log fp adv run", "tas_editor_advance tick %d" % epoch, "@wait_frames 3", "@wait editor edit", "@log fp adv run end"]
	text += ck_block("adv advanced")
	text += seek(epoch + ADV_AFTER) + dump_lines("adv flight") + seek(100000) + ck_block("adv after")
	text += ["@log fp adv late"] + seek(epoch + ADV_AFTER + 2) + ["@log fp adv late end"] + seek(100000) + ck_block("adv after join")
	text += ["@log fp adv back"] + seek(epoch + 1) + ["@log fp adv back end"] + seek(100000) + ck_block("adv before join")
	text += ["tas_editor_prediction live", "@wait_frames 3", "@wait editor edit", "@log fp adv lp", "tas_editor_dump", "tas_editor_projectiles",
		"tas_editor_projectiles live", "tas_editor_projectile_track 0", "@log fp adv lp end", "tas_editor_prediction frozen", "@wait_frames 3",
		"@wait editor edit"]
	text += ["tas_editor_close discard", "@wait_menu", "@log fp end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(text))
	h.write_config(env, name)
	result = h.run_game(GAME_TIMEOUT_S)
	problem = h.run_problem(result)
	log = result.log_lines
	completed = not problem and result.driver_finished()
	for e in (index - 1, index + 1):
		for line in section(log, "adv probe %d" % e):
			if adv_noted(line):
				h.note("advance throw probe epoch %d: %s" % (e, line))
	run = section(log, "adv run") + section(log, "adv advanced")
	for tag in ("adv run", "adv advanced", "adv after", "adv late", "adv back", "adv lp"):
		for line in section(log, tag):
			if adv_noted(line):
				h.note("advance throw %s: %s" % (tag[4:], line))
	advanced = section(log, "adv advanced")
	live_joins = [m for m in engine_lines(run, JOIN_LINE) if m.group(6) == "1"]
	bolt_id = live_joins[0].group(1) if live_joins else None
	activated = [m for m in engine_lines(run, JOIN_ACTIVATED) if m.group(1) == bolt_id]
	flight = section(log, "adv flight")
	obj = object_pos(flight, bolt_id) if bolt_id else None
	rec = [r for r in records_full(advanced) if r[1] == "bolt" and r[2] == index]
	detail = ("throw sample %d, epoch %d; live projectile joins %s (freeze ticks); join activated %s; the bolt in the dump at %d: %s; the "
		"path's records %s (frozen run %s); %s") % (index, epoch, ["%s %s@%s" % (m.group(1), m.group(2), m.group(3)) for m in live_joins],
		[m.group(0) for m in activated], epoch + ADV_AFTER, obj.group(0) if obj else "not listed", rec, frozen[0], problem or "no engine error")
	h.note("advance throw: " + detail)
	ok = (completed and bolt_id is not None and activated and obj is not None and obj.group(5) == "1" and rec and rec[0][3] == 1
		and rec[0][5] >= epoch + ADV_AFTER)
	checks.append((ok, "frozen_physics advance throw: the real bolt thrown live joins at its activation in the advance's first frozen tick, "
		"the dump lists it simulated and its flight goes on (%s)" % detail))

	# The live-part track: the record's end point against the real bolt's position at the path's end.
	end_block = section(log, "adv after")
	ends = [PROJ_END.match(l) for l in end_block if PROJ_END.match(l)]
	end_obj = object_pos(end_block, bolt_id) if bolt_id else None
	gap = None
	if ends and end_obj:
		gap = distance([bits_float(ends[0].group(j)) for j in (1, 2, 3)], [float(end_obj.group(j)) for j in (7, 8, 9)])
	detail = "record end %s, the bolt at the path's end %s, distance %s" % (
		" ".join("%.4f" % bits_float(ends[0].group(j)) for j in (1, 2, 3)) if ends else "none", end_obj.group(0) if end_obj else "not listed",
		"%.6f m" % gap if gap is not None else "-")
	h.note("advance throw track: " + detail)
	checks.append((completed and gap is not None and gap <= 1e-4, "frozen_physics advance throw track: the live part's throw has a track that "
		"follows its object (%s)" % detail))
	# The live part's track ends at the real bolt's destroy time in the frozen part (final review, design 4.1): the
	# frozen world never destroys it, it leaves the set there ("phys leave ... (its destroy time)", its tick counted from
	# the freeze) and its track ends at that tick, not cut by the path's end (ADV_BODY's path runs about 140 ticks past it).
	leaves = [int(m.group(2)) for m in engine_lines(run, LEAVE_LINE) if m.group(1) == bolt_id]
	end_rec = [r for r in records_full(end_block) if r[1] == "bolt" and r[2] == index]
	destroy_tick = epoch + leaves[0] if leaves else None
	detail = "leave tick %s (destroy tick %s), record %s" % (leaves[0] if leaves else "none", destroy_tick, end_rec[0] if end_rec else "none")
	h.note("advance throw destroy: " + detail)
	checks.append((completed and destroy_tick is not None and end_rec and abs(end_rec[0][5] - destroy_tick) <= 1 and end_rec[0][6] == 0,
		"frozen_physics advance throw destroy: the live part's track ends at the real bolt's destroy time, not cut (%s)" % detail))

	# R15: the restores after the join and before it. On this build the epoch checkpoint of a freeze inside the reject
	# window is refused ("the client holds a packet of type 1": the queued reject event), so no checkpoint lies between
	# the activation and the join: the seek back re-runs by reload (the advance again) and its join is the woken path
	# of a fresh freeze. When the epoch checkpoint exists, the seek back must restore it.
	base = records_of(advanced)[0]
	after = records_of(end_block)[0]
	after_join = records_of(section(log, "adv after join"))[0]
	before_join = records_of(section(log, "adv before join"))[0]
	late = [int(m.group(1)) for m in engine_lines(section(log, "adv late"), RESTORED)]
	back = [int(m.group(1)) for m in engine_lines(section(log, "adv back"), RESTORED)]
	refused = [l for l in run if l.startswith("[tas_editor] the epoch checkpoint is refused")]
	rejoined = [m.group(0) for m in engine_lines(section(log, "adv back"), JOIN_ACTIVATED)]
	differs = [l for l in log if DIFFERS_LINE.match(l)]
	samples_differ = [l for l in differs if not l.startswith("[tas_editor] re-run throw differs")]
	detail = ("hash of the advance %s, at the end %s, after a restore past the join (checkpoint %s) %s, after the seek back to the epoch + 1 "
		"(%s) %s; epoch checkpoint %s; joins activated by that re-run %s; differs %s") % (base, after, late or "none", after_join,
		"restored %s" % back if back else "by reload", before_join, refused[0][len("[tas_editor] "):] if refused else "taken", rejoined or "none",
		differs[:3] or "none")
	h.note("advance throw restore: " + detail)
	ok = (completed and base is not None and after == base and after_join == base and before_join == base and not samples_differ
		and late and late[-1] > epoch and (back == [epoch] if not refused else (not back and rejoined)))
	checks.append((ok, "frozen_physics advance throw restore: re-runs from a checkpoint after the real bolt's join and from before it give the "
		"advance's hash (%s)" % detail))
	# A re-run by reload across the live throw: its throw record must equal the recorded one (the reload gives the real bolt
	# another id; KeepRecordedThrows leaves SThrow::object_id out of its comparison since fix wave A, Task 4 defect D1).
	throw_differs = [l for l in differs if l.startswith("[tas_editor] re-run throw differs")]
	ids = sorted(set(m.group(1) for m in engine_lines(log, JOIN_LINE) if m.group(6) == "1"))
	checks.append((completed and not throw_differs, "frozen_physics advance throw re-run record: a re-run by reload across the live throw keeps "
		"an equal throw record (%s; the real bolt's ids over the runs of this game %s)" % (throw_differs[:2] or "no re-run throw differs line", ids)))
	# The live prediction (every re-simulation a live run): the record of the live throw follows its object to its end.
	lp = [r for r in records_full(section(log, "adv lp")) if r[1] == "bolt" and r[2] == index]
	lp_end = [PROJ_END.match(l) for l in section(log, "adv lp") if PROJ_END.match(l)]
	lp_gap = None
	if lp_end and end_obj:
		lp_gap = distance([bits_float(lp_end[0].group(j)) for j in (1, 2, 3)], [float(end_obj.group(j)) for j in (7, 8, 9)])
	detail = "record %s, end %s, distance to where the bolt lies %s" % (lp, " ".join("%.4f" % bits_float(lp_end[0].group(j)) for j in (1, 2, 3))
		if lp_end else "none", "%.4f m" % lp_gap if lp_gap is not None else "-")
	h.note("advance throw live prediction: " + detail)
	checks.append((completed and lp_gap is not None and lp_gap <= 0.01, "frozen_physics advance throw live prediction: the live prediction's "
		"record of the throw follows its object to where it lies (%s)" % detail))


# Part "tension" (Task 4, design 8.2 check 6), games 14 and 15: when the user's pregarbagepos.sav exists, a copy of it
# (only read) is the base of the editor's arrival job: game 14 lists the arrivals of l02_garbage (the one from
# l01_escape is used); game 15 makes the fresh-entry project tas_test_phys_fresh with "tas_editor_new ... arrival
# <index> <copy>", accepts the settled position, opens the project with checkpoints off, holds the takeover (a seek
# to 0) and dumps: the gate's phys lua and joint lines are logged (tension expected: force=200.0000, or the lock's
# 10000.0000). Skipped with a NOTE when the save is missing or the job does not end done.
TENSION_SAVE = "pregarbagepos"
TENSION_COPY = "tas_test_fp_pregarb"
TENSION_KEY = "tas_test_phys_fresh"
TENSION_FROM = "l01_escape"


def tension(h, checks, env):
	"""Games 14 and 15: the gate's state on a fresh entry into the Garbage."""
	source = os.path.join(h.USER_APPDATA, "savedgames", TENSION_SAVE + ".sav")
	if not os.path.isfile(source):
		h.note("tension: SKIPPED, no %s" % source)
		return
	c = h.scenario_helper("job_common")
	h.install_user_save(TENSION_SAVE, TENSION_COPY)
	name = "tas_test_fp_arrivals"
	h.install_test(name, "\n".join(["@timeout 120", "@wait_menu", "tas_editor_arrivals " + LEVEL, "@flush", "quit", ""]))
	h.write_config(c.OVERRIDES, name)
	result = h.run_game(180)
	arrivals = [m for m in (c.ARRIVAL_LINE.match(l) for l in result.log_lines) if m and m.group(1) == LEVEL]
	for m in arrivals:
		h.note("tension arrival: %s" % m.group(0))
	pick = [m for m in arrivals if m.group(2) == TENSION_FROM]
	if not pick:
		h.note("tension: SKIPPED, no arrival of %s from %s (%s)" % (LEVEL, TENSION_FROM, h.run_problem(result) or "no engine error"))
		return
	index = int(pick[0].group(7))
	c.ensure_user_save(h, c.autosave_name())
	c.project_files(h, TENSION_KEY)
	name = "tas_test_fp_tension"
	text = ["@log fp begin", "@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu",
		"tas_editor_new %s level %s arrival %d %s" % (TENSION_KEY, LEVEL, index, TENSION_COPY), "@wait editor job_accept", "tas_editor_job",
		"tas_editor_job accept", "@wait editor job_done", "tas_editor_job", "tas_editor_checkpoints 0", "tas_editor_open " + TENSION_KEY,
		"@wait editor edit"] + seek(0) + dump_lines("tension")
	text += ["tas_editor_close discard", "@wait_menu", "@log fp end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(text))
	values = dict(c.OVERRIDES)
	values.update(env)
	h.write_config(values, name)
	result = h.run_game(GAME_TIMEOUT_S)
	problem = h.run_problem(result)
	states = c.statuses(result)
	h.note("tension job: %s" % " -> ".join(states))
	block = section(result.log_lines, "tension")
	phys_report(h, "tension", block)
	gate_id, gate_z, gate = gate_of(block)
	if not states or states[-1] != "done" or not block:
		h.note("tension: SKIPPED, the job did not end done or the project did not open (%s; %s)" % (" -> ".join(states) or "no status",
			problem or "no engine error"))
		return
	for line in gate:
		print("NOTE frozen_physics tension gate: %s" % line, flush=True)
	forces = [m.group(4) for m in (JOINT_TYPE_LINE.match(l) for l in gate) if m]
	detail = "gate %s z=%s; joint force %s; %d gate lines; %s" % (gate_id, gate_z, forces or "none", len(gate), problem or "no engine error")
	h.note("tension: " + detail)
	checks.append((not problem and result.driver_finished() and gate_id is not None,
		"frozen_physics tension: the fresh-entry project's takeover dump lists the gate with its joint and Lua lines (%s)" % detail))


# Part "selftest" (Task 4, the E1 cross-boot self-test with joined shells and ghosts), game 16: garmain10 opened in the
# editor, "tas_editor_selftest quick": E1 (a same-level reload against the first boot: the first 200 samples and the
# normalized start capture; the gate is joined from tick 0, the first ghost flies only later), E2 (the whole path in
# render mode against fast: both bolts' ghosts and the joined shells), E3 (five checkpoints restored and run to the
# horizon), E4 (the fast live run against the prediction: logged, it differs after the gate's hit as the verify check
# reads). Checks: E2 and E3 pass; E1 passes, or fails only in its start-state comparison ("E1 FAIL start state at
# checkpoint ...": the first 200 samples were equal and the captures of both boots were compared) and its normalized
# differences name no field of the physics chunks (physics_objects, the ghosts, the joined shells). Any other E1 FAIL
# (the samples differ, or no capture pair to compare, where no differences line is printed) fails the check. Before fix
# wave A, E1 failed on garmain10 on the tick latch's object_name (clear_tick zeroed only its first byte; it zeroes the
# whole name since) and on replayer.exec_state, strafebot.controller and the wound counters (conditions.g_tas_wound_*).
SELFTEST_TIMEOUT_S = 1800
SELFTEST_LINE = re.compile(r"^\[tas_editor\] selftest (E1b?|E2|E3|E4) (PASS|FAIL)(.*)$")


def selftest(h, checks, env):
	name = "tas_test_fp_selftest"
	text = ["@log fp begin", "@timeout %d" % (SELFTEST_TIMEOUT_S - 30), "@wait_menu", "tas_editor_checkpoint_ticks %d" % CHECKPOINT_TICKS,
		"tas_editor_open " + KEY, "@wait editor edit", "tas_editor_selftest quick", "@wait_frames 3", "@wait editor edit", "tas_editor_dump",
		"tas_editor_close discard", "@wait_menu", "@log fp end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(text))
	values = dict(env)
	values.update(VERIFY_ENV)
	h.write_config(values, name)
	result = h.run_game(SELFTEST_TIMEOUT_S)
	problem = h.run_problem(result)
	lines = result.lines("[tas_editor] selftest")
	for line in lines:
		h.note("selftest: %s" % line)
	got, detail = {}, {}
	for m in (SELFTEST_LINE.match(l) for l in lines):
		if m:
			got[m.group(1)] = m.group(2)
			detail[m.group(1)] = m.group(3).strip()
	diffs = []
	for line in lines:
		m = re.match(r"^\[tas_editor\] selftest E1 normalized differences: (.*)$", line)
		if m and m.group(1) != "none":
			diffs += [f.split("=")[0] for f in m.group(1).split(" ")]
	physical = [f for f in diffs if f.startswith("physics_objects") or "ghost" in f or "joined" in f]
	e1_ok = got.get("E1") == "PASS" or (got.get("E1") == "FAIL" and detail.get("E1", "").startswith("start state at checkpoint")
		and diffs and not physical)
	# E3 on actor.m_feel_touch_characters alone is a NOTE (parked ruling of Task 4, kept by the final fix wave): the base
	# build a22b620d fails E3 the same way (1 of 3 runs, checkpoint 28, tick 380), so it is not the branch's; the actor's
	# character touch list follows its visual sphere (spec W1). Any other E3 field fails.
	e3_note = got.get("E3") == "FAIL" and re.match(r"^checkpoint \d+: tick \d+ field actor\.m_feel_touch_characters$", detail.get("E3", "")) is not None
	if e3_note:
		h.note("selftest: E3 FAIL on actor.m_feel_touch_characters only, accepted as a known flake (seen on the base build): %s" % detail["E3"])
	ok = not problem and result.driver_finished() and got.get("E2") == "PASS" and (got.get("E3") == "PASS" or e3_note) and e1_ok
	checks.append((ok, "frozen_physics selftest: E2 and E3 pass on garmain10 with the joined gate and the ghosts, E1 passes or differs only in "
		"its start state and names no physics field (%s; E1 detail %s; E1 differences %s; physics fields among them %s; %s)" % (
		" ".join("%s=%s" % kv for kv in sorted(got.items())) or "no E lines", detail.get("E1", "-")[:200] or "-", diffs or "none",
		physical or "none", problem or "no engine error")))


VERIFY_TIMEOUT_S = 1200
DIFF_FROM, DIFF_TO = 5190, 5330


def diff_probe(h, checks, env, original):
	"""A diagnostic (TAS_FP_ONLY=diffprobe, no check): the frozen samples DIFF_FROM..DIFF_TO of garmain10, then the same
	samples of the live prediction (every re-simulation a live run at the fast pace), noted side by side with the first
	sample whose position or velocity bits differ (where the Verify reads DIFFERS)."""
	name = "tas_test_fp_diffprobe"
	ticks = list(range(DIFF_FROM, DIFF_TO + 1))
	text = ["@log fp begin", "@timeout %d" % (VERIFY_TIMEOUT_S - 30), "@wait_menu", "tas_editor_open " + KEY, "@wait editor edit",
		"@log fp frozen", "@same_frame %d" % len(ticks)] + ["tas_editor_sample %d" % t for t in ticks] + ["@log fp frozen end",
		"tas_editor_prediction live", "@wait_frames 3", "@wait editor edit", "@log fp live", "@same_frame %d" % len(ticks)]
	text += ["tas_editor_sample %d" % t for t in ticks] + ["@log fp live end", "tas_editor_close discard", "@wait_menu", "@log fp end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(text))
	values = dict(env)
	values.update(VERIFY_ENV)
	h.write_config(values, name)
	result = h.run_game(VERIFY_TIMEOUT_S)
	full = re.compile(r"^\[tas_editor\] sample (\d+) pos=(\S+) (\S+) (\S+) vel=(\S+) (\S+) (\S+) .* contact=(\S+) item=\S+ notices=(\S+)$")
	got = {}
	for tag in ("frozen", "live"):
		got[tag] = dict((int(m.group(1)), m.groups()[1:]) for m in (full.match(l) for l in section(result.log_lines, tag)) if m)
	first = None
	for t in ticks:
		a, b = got["frozen"].get(t), got["live"].get(t)
		if a is None or b is None:
			continue
		fa = [bits_float(x) for x in a[:6]]
		fb = [bits_float(x) for x in b[:6]]
		if first is None and a[:6] != b[:6]:
			first = t
		h.note("diff probe %d: frozen pos %s vel %s contact %s | live pos %s vel %s contact %s | dpos %.6f dvel %.6f" % (t,
			" ".join("%.4f" % x for x in fa[:3]), " ".join("%.4f" % x for x in fa[3:]), a[6], " ".join("%.4f" % x for x in fb[:3]),
			" ".join("%.4f" % x for x in fb[3:]), b[6], distance(fa[:3], fb[:3]), distance(fa[3:], fb[3:])))
	h.note("diff probe: first sample with other bits %s; %s" % (first, h.run_problem(result) or "no engine error"))


def run(h, options):
	original = fixture_text()
	env = verified_env_values(original) or dict(USER_ENV)
	h.note("frozen_physics: fixture %s (sha1 %s), environment %s (%s)" % (FIXTURE, FIXTURE_SHA1, env,
		"the script's verified_env" if verified_env_values(original) else "verified_env is empty: the user's own values"))
	h.hide_level_scripts(LEVEL)
	install_project(h, KEY, project_text(original, KEY))
	checks = []
	# "checkpoints": games 6-11 alone; "latejoin": game 9; "cut": game 10; "verify": games 6 and 11; "advance": 12-13;
	# "tension": 14-15; "selftest": 16; "task4": games 6 and 11-16; "diffprobe": the diagnostic of the Verify DIFFERS (no check).
	only = os.environ.get("TAS_FP_ONLY", "")
	if only == "latejoin":
		late_join(h, checks, env, original)
		return checks
	if only == "cut":
		cut_in_play(h, checks, env, original)
		return checks
	if only == "advance":
		advance_throw(h, checks, env, original)
		return checks
	if only == "tension":
		tension(h, checks, env)
		return checks
	if only == "selftest":
		selftest(h, checks, env)
		return checks
	if only == "diffprobe":
		diff_probe(h, checks, env, original)
		return checks
	if only in ("verify", "task4"):
		targets = survey(h, checks, env, original)
		if targets:
			verify_flight(h, checks, env, original, targets)
		if only == "task4":
			advance_throw(h, checks, env, original)
			tension(h, checks, env)
			selftest(h, checks, env)
		return checks
	if only != "checkpoints":
		probe(h, checks, env)
		physics(h, checks, env)
		ram(h, checks, env, original)
	targets = survey(h, checks, env, original)
	if targets:
		round_trip(h, checks, env, original, targets)
		unjoin(h, checks, env, original, targets)
		verify_flight(h, checks, env, original, targets)
	late_join(h, checks, env, original)
	cut_in_play(h, checks, env, original)
	if only != "checkpoints":
		advance_throw(h, checks, env, original)
		tension(h, checks, env)
		selftest(h, checks, env)
	return checks
