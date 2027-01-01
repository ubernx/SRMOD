"""A play at speed 1 past dog corpses on the Bar stays a play (the user's bench of 2026-11-21).

The bug: after the first prediction of the user's Bar script, a play at speed 1 ("test replay", not live)
turned into a fast re-simulation to the path's end at about tick 1635. The user's engine log:
	[tas_editor] playing from tick 0 speed 1.000
	[tas_editor] warning: re-run differs at tick 1635 field notices
	[tas_editor] verify=NEVER until the horizon: the path is replaced from tick 1635
Other runs gave ticks 1633, 1636 and 1663, some as "checkpoint suspected at tick <t> field sample.notices"
(a save reload to decide) or a checkpoint mismatch. The field was bit 0x100 of a sample's notices, "a
character is near the actor", shown as a point notice on the timeline.

Root cause: the notice came from CActor::UpdateCL's feel_touch list, which follows the actor's visual sphere.
A render updates that sphere, so the notice's tick depended on how many frames were rendered. A fast
simulation renders once per batch and a play at speed 1 renders every tick. The fix raises the notice in
TasEdWorldTestShapes from physics positions only, once per frozen tick, and only for a living character
(an inventory owner with a physics character) within 2 m of the actor. A corpse has no physics character
and raises nothing.

The place: from about tick 1600 to 1660 the route passes the dogs bar_m_dog_e_0016 (1.7 m from the actor at
tick 1640), bar_m_dog_e_0009, 0012, 0013 and 0015 (4 to 12 m) and the shell bar_surprise_box_0001. All of
them are corpses (fixed positions, "tas_editor_dev objects 12" at ticks 1600 to 1660). No living character
is near, so the fixed build raises no 0x100 there. The bugged build had 0x100 runs at 1644-1655 and
1693-1710 in the first prediction, and at 1633-1662 and 1684-1711 after a play replaced the path. On
2026-11-21 the bugged build failed both plays in every run (wall 8-9 s for 18.6 s of play from tick 1500,
22-24 s for 33.6 s from tick 0); the fixed build passed 3 of 3 (18.5-19.0 s and 33.5 s).

The project tas_test_nc is the user's script l05_bar-export-20112026.ltx from <USER_APPDATA>/tas_scripts, or,
when it is not there, from <USER_APPDATA>/tas_exports (the user moved it there; a NOTE says which folder).
It is only read. Its save_name line is replaced by "save_name = tas_test_nc", and the result goes to the
private script root. The save tas_test_nc is the harness's copy of the user's tas_barstrafed. The copy's
own gamedata/config/l05_bar-export-20112026.ltx is moved aside, so the project is the only level script of
l05_bar. The console values are the harness's pinned ones (the user's user.ltx has the same TAS values).
The script is read live: if the user edits the route, the ticks of the place move. SAMPLE_FROM and
SAMPLE_TO must then be fitted again, and the "objects" NOTE lines show where the dogs are.

One game:
1. Open tas_test_nc and wait for the first prediction ("@wait editor edit"). Log the dump, the notice list,
   the path's hash and the samples of ticks SAMPLE_FROM to SAMPLE_TO.
2. Play A: seek PLAY_A_FROM, play at speed 1, wait for Edit, log the same.
3. Play B: seek 0, play at speed 1 from tick 0 (as the user did), log the same.
4. List the objects near the actor at the ticks OBJECT_TICKS ("tas_editor_dev objects <OBJECT_RADIUS>").
5. Close without saving.
The harness timestamps each play's start and end markers as it reads them (on_line), for the wall time.

Checks:
- "runs complete": the game ended normally, the driver finished, no "[tas_editor] error" line.
- "first prediction": Edit with a path longer than SAMPLE_TO after the open.
- "play from <tick> at speed 1", one per play. All of these must hold:
  - no "re-run differs", "checkpoint suspected/suspicion", "checkpoint mismatch" or "path is replaced"
    line between the play's start and end markers;
  - the path's hash after the play equals the hash before it (the hash covers the trace fields, not the
    notices);
  - the samples' contact and notices words of ticks SAMPLE_FROM to SAMPLE_TO after the play equal those of
    the first prediction (the bugged build's replaced path moved the 0x100 run);
  - the play ends at the path's last tick (dump: playhead = path ticks - 1, state edit);
  - the wall time is at least PACE_MIN of the real time of the ticks played (TICK_MS per tick). A play
    that turned into a fast re-simulation ends much sooner.
  The line names the first differing tick and field when there is one.
- "no near-character notice at the corpses": no sample of ticks SAMPLE_FROM to SAMPLE_TO has bit 0x100,
  in the first prediction or after either play, and every one of those samples was logged.
- NOTE lines, not checks: the near-character runs and the notices words per phase, the near-character marks
  of the whole path, and the objects near the actor.
"""
import os
import re
import time

NAME = "play_near_character"
ORDER = 240

KEY = "tas_test_nc"
USER_SCRIPT_NAME = "l05_bar-export-20112026.ltx"
USER_SAVE = "tas_barstrafed"
GAME_TIMEOUT_S = 900
WAIT_TIMEOUT_S = 420
SAMPLE_FROM = 1550
SAMPLE_TO = 1750
PLAY_A_FROM = 1500
OBJECT_TICKS = (1600, 1620, 1630, 1635, 1640, 1660)
OBJECT_RADIUS = 12
NOTICE_NEAR = 0x100
TICK_MS = 10.0			# the path's ticks are 10 ms apart (NextTickMs; "play paused ticks=148 wall_ms=1488" in the user's log)
PACE_MIN = 0.8

STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=(-?\d+)$")
PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=(\d+) simulated_to=(\d+) notices=([0-9a-f]+) first_notice_tick=(-?\d+) rerun_differs=(-?\d+)$")
HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=([0-9A-F]{8})$")
SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) .* contact=([0-9a-f]+) item=\S+ notices=([0-9a-f]+)$")
NOTICE_LINE = re.compile(r"^\[tas_editor\] notice tick=(\d+) bits=([0-9a-f]+) unvouching=(\d) reason=(.*)$")
DIFFERS_LINE = re.compile(r"^\[tas_editor\] warning: re-run differs at tick (\d+) field (\S+)")
SUSPECT_LINE = re.compile(r"^\[tas_editor\] checkpoint (suspect(ed|ion)|mismatch) at tick (\d+)")
OBJECT_LINE = re.compile(r"^\[tas_editor\] object class=(\S+) name=(\S+) section=(\S+) pos=(\S+) dist=(\S+)$")
OBJECTS_END = re.compile(r"^\[tas_editor\] objects end count=(\d+) radius=\S+ actor=(\S+)$")

PLAYS = (("a", PLAY_A_FROM), ("b", 0))


def project_text(text):
	"""The user's script with save_name = KEY in place of its save_name line (after start_zone without one)."""
	out, replaced = [], False
	for line in text.splitlines():
		if line.strip().lower().startswith("save_name"):
			out.append("save_name = %s" % KEY)
			replaced = True
			continue
		out.append(line)
		if line.strip().lower().startswith("start_zone") and not replaced and "save_name" not in text:
			out.append("save_name = %s" % KEY)
			replaced = True
	return "\n".join(out) + "\n"


def marker(name):
	return "[tas_test] near %s" % name


def sample_lines():
	return ["tas_editor_sample %d" % tick for tick in range(SAMPLE_FROM, SAMPLE_TO + 1)]


def snapshot(label):
	return ["@log near %s" % label, "tas_editor_dump", "tas_editor_notices", "tas_editor_hash"] + sample_lines() + \
		["@log near %s end" % label, "@flush"]


def test_text():
	lines = ["@log near begin", "@timeout %d" % WAIT_TIMEOUT_S, "@wait_menu", "tas_editor_open " + KEY, "@wait editor edit"]
	lines += snapshot("opened")
	for label, start in PLAYS:
		lines += ["tas_editor_seek %d" % start, "@wait_frames 3", "@wait editor edit",
			"tas_editor_hash", "@log near play_%s start" % label, "@flush",
			"tas_editor_play 1", "@wait_frames 3", "@wait editor edit",
			"@log near play_%s end" % label, "@flush"]
		lines += snapshot("after_%s" % label)
	lines += ["@log near objects"]
	for tick in OBJECT_TICKS:
		lines += ["tas_editor_seek %d" % tick, "@wait_frames 3", "@wait editor edit", "@log near objects at %d" % tick,
			"tas_editor_dev objects %d" % OBJECT_RADIUS]
	lines += ["@log near objects end", "@flush"]
	lines += ["tas_editor_close discard", "@wait_menu", "@log near end", "@flush", "quit", ""]
	return "\n".join(lines)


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


def matches(regex, lines):
	return [m for m in (regex.match(line) for line in lines) if m]


def near_runs(samples):
	"""The ticks with the near-character bit as runs "a-b", and every distinct notices word of the range."""
	ticks = sorted(t for t, (_, n) in samples.items() if n & NOTICE_NEAR)
	runs, start, prev = [], None, None
	for t in ticks:
		if start is None:
			start = prev = t
		elif t == prev + 1:
			prev = t
		else:
			runs.append((start, prev))
			start = prev = t
	if start is not None:
		runs.append((start, prev))
	return " ".join("%d-%d" % r if r[0] != r[1] else "%d" % r[0] for r in runs) or "none"


def notices_words(samples):
	"""The ticks where the notices word changes inside the sampled range, as "tick:word"."""
	out, last = [], None
	for t in sorted(samples):
		word = samples[t][1]
		if word != last:
			out.append("%d:%x" % (t, word))
			last = word
	return " ".join(out)


def snapshot_info(lines):
	info = {}
	states, paths, heads, hashes = matches(STATE_LINE, lines), matches(PATH_LINE, lines), matches(PLAYHEAD_LINE, lines), matches(HASH_LINE, lines)
	info["state"] = states[0].group(1) if states else None
	info["path"] = paths[0] if paths else None
	info["head"] = heads[0] if heads else None
	info["hash"] = hashes[0].group(2) if hashes else None
	info["samples"] = {int(m.group(1)): (int(m.group(2), 16), int(m.group(3), 16)) for m in matches(SAMPLE_LINE, lines)}
	info["notices"] = [(int(m.group(1)), m.group(2), m.group(4)) for m in matches(NOTICE_LINE, lines)]
	return info


def describe(info):
	p, h = info["path"], info["head"]
	return "state %s, path ticks %s hash %s status %s horizon %s at %s reason %s, playhead %s, notices %s first at %s, rerun_differs %s" % (
		info["state"], p.group(1) if p else "-", p.group(2) if p else "-", p.group(3) if p else "-", p.group(4) if p else "-",
		p.group(5) if p else "-", p.group(6) if p else "-", h.group(1) if h else "-", h.group(3) if h else "-",
		h.group(4) if h else "-", h.group(5) if h else "-")


def run(h, options):
	source = os.path.join(h.USER_APPDATA, "tas_scripts", USER_SCRIPT_NAME)
	if not os.path.isfile(source):
		source = os.path.join(h.USER_APPDATA, "tas_exports", USER_SCRIPT_NAME)
	print("NOTE play near character: the user's script is read from %s" % source, flush=True)
	text = project_text(h.read_text(source))
	h.move_config_file_aside(USER_SCRIPT_NAME)
	target = os.path.join(h.APPDATA, "tas_scripts", KEY + ".ltx")
	h.make_dirs(os.path.dirname(target))
	for path in (target, target + ".tmp", target + ".autosave", target + ".autosave.found", target + ".path", target + ".path.tmp",
			target + ".path.old"):
		if path not in h._added_files:
			h._added_files.append(path)
	h.write_text(target, text)
	h.install_user_save(USER_SAVE, KEY)
	h.install_test(NAME, test_text())
	h.write_config({}, NAME)

	stamps = {}

	def stamp(name):
		return lambda: stamps.__setitem__(name, time.time())
	on_line = {}
	for label, _ in PLAYS:
		for edge in ("start", "end"):
			on_line[marker("play_%s %s" % (label, edge))] = stamp("%s %s" % (label, edge))
	result = h.run_game(GAME_TIMEOUT_S, on_line=on_line)
	log = result.log_lines
	for line in result.lines("[tas_editor]"):
		if not line.startswith(("[tas_editor] sample ", "[tas_editor] side contact", "[tas_editor] friction")):
			h.note(line)

	checks = []
	problem = h.run_problem(result)
	errors = [line for line in log if line.startswith("[tas_editor] error")]
	text = "play near character: runs complete"
	if problem or errors or not result.driver_finished():
		checks.append((False, "%s: %s" % (text, "; ".join([p for p in (problem,) if p] + errors[:3]
			+ ([] if result.driver_finished() else ["the driver did not finish"])))))
	else:
		checks.append((True, text))

	opened = snapshot_info(between(log, marker("opened"), marker("opened end")))
	print("NOTE play near character first prediction: " + describe(opened), flush=True)
	print("NOTE play near character first prediction: near-character ticks (0x100) in %d-%d: %s; notices words: %s" % (
		SAMPLE_FROM, SAMPLE_TO, near_runs(opened["samples"]), notices_words(opened["samples"])), flush=True)
	for tick, bits, reason in opened["notices"]:
		if SAMPLE_FROM - 200 <= tick <= SAMPLE_TO + 200:
			print("NOTE play near character first prediction notice tick %d bits %s: %s" % (tick, bits, reason), flush=True)
	ok = opened["state"] == "edit" and opened["path"] is not None and int(opened["path"].group(1)) > SAMPLE_TO
	checks.append((ok, "play near character first prediction (%s)" % describe(opened)))

	before_hash = opened["hash"]
	for label, start in PLAYS:
		play = between(log, marker("play_%s start" % label), marker("play_%s end" % label))
		after = snapshot_info(between(log, marker("after_%s" % label), marker("after_%s end" % label)))
		differs = matches(DIFFERS_LINE, play)
		suspects = [l for l in play if SUSPECT_LINE.match(l)]
		replaced = [l for l in play if "the path is replaced from tick" in l]
		loads = len([l for l in play if l.startswith("Loading saved game")])
		ticks = int(after["path"].group(1)) if after["path"] else 0
		played = (ticks - 1 - start) if ticks else 0
		wall = stamps.get("%s end" % label, 0) - stamps.get("%s start" % label, 0) if ("%s start" % label) in stamps and ("%s end" % label) in stamps else -1
		real = played * TICK_MS / 1000.0
		paced = wall >= 0 and real > 0 and wall >= PACE_MIN * real
		at_end = after["state"] == "edit" and after["head"] is not None and ticks and int(after["head"].group(1)) == ticks - 1
		same_hash = before_hash is not None and after["hash"] == before_hash
		print("NOTE play near character play %s from %d: %s" % (label, start, describe(after)), flush=True)
		print("NOTE play near character play %s: near-character ticks (0x100) in %d-%d after the play: %s; notices words: %s" % (
			label, SAMPLE_FROM, SAMPLE_TO, near_runs(after["samples"]), notices_words(after["samples"])), flush=True)
		for line in play:
			if line.startswith("[tas_editor]") and not line.startswith("[tas_editor] sample "):
				print("NOTE play near character play %s log: %s" % (label, line), flush=True)
		changed = sorted(t for t in opened["samples"] if after["samples"].get(t) != opened["samples"][t])
		same_notices = bool(opened["samples"]) and not changed and len(after["samples"]) == len(opened["samples"])
		ok = not differs and not suspects and not replaced and same_hash and same_notices and bool(at_end) and paced
		detail = "wall %.1f s for %d ticks (real time %.1f s), hash %s -> %s, loads %d, playhead %s of %d" % (wall, played, real,
			before_hash, after["hash"], loads, after["head"].group(1) if after["head"] else "-", ticks)
		if differs:
			detail += "; re-run differs at tick %s field %s" % (differs[0].group(1), differs[0].group(2))
		if suspects:
			detail += "; " + suspects[0][len("[tas_editor] "):]
		if not paced:
			detail += "; not real-time paced"
		if not same_notices:
			detail += "; sampled contact/notices differ from the first prediction at %d ticks (first %s)" % (len(changed),
				changed[0] if changed else "-")
		checks.append((ok, "play near character play from %d at speed 1 (%s)" % (start, detail)))
		before_hash = after["hash"]

	# The dogs near the route here are corpses: the fixed notice comes from living characters only.
	phases = (("first prediction", opened), ("after play a", snapshot_info(between(log, marker("after_a"), marker("after_a end")))),
		("after play b", snapshot_info(between(log, marker("after_b"), marker("after_b end")))))
	expected = SAMPLE_TO - SAMPLE_FROM + 1
	found = ["%s: %s" % (name, near_runs(info["samples"])) for name, info in phases if near_runs(info["samples"]) != "none"]
	short = ["%s: %d of %d samples" % (name, len(info["samples"]), expected) for name, info in phases if len(info["samples"]) != expected]
	text = "play near character no near-character notice (0x100) at the corpses in ticks %d-%d" % (SAMPLE_FROM, SAMPLE_TO)
	checks.append((not found and not short, text + (" (%s)" % "; ".join(found + short) if found or short else "")))
	marks = [(tick, bits, reason) for tick, bits, reason in opened["notices"] if int(bits, 16) & NOTICE_NEAR]
	print("NOTE play near character near-character marks of the whole first prediction: %s" % (
		", ".join("tick %d (bits %s)" % (t, b) for t, b, _ in marks) or "none"), flush=True)

	objects = between(log, "[tas_test] near objects", "[tas_test] near objects end")
	tick = None
	for line in objects:
		if line.startswith("[tas_test] near objects at "):
			tick = line.split()[-1]
			continue
		m = OBJECT_LINE.match(line)
		if m:
			print("NOTE play near character objects at tick %s: %s %s (%s) at %s, %s m" % (tick, m.group(1), m.group(2), m.group(3),
				m.group(4), m.group(5)), flush=True)
		m = OBJECTS_END.match(line)
		if m:
			print("NOTE play near character objects at tick %s: %s within %d m, actor at %s" % (tick, m.group(1), OBJECT_RADIUS, m.group(2)),
				flush=True)
		if DIFFERS_LINE.match(line) or SUSPECT_LINE.match(line):
			print("NOTE play near character objects seek: " + line, flush=True)
	return checks
