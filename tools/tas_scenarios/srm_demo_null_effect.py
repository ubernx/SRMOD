"""Recording does not change the game (design 2026-12-14-srm-demos, L.4 point 1; R5).

Two parts per renderer, under lockstep, with games that record and games that do not in turn (off, on, off, on ...):
- route: the user's verified route garmain13 (l02_garbage, save garstart; both only read) with the environment it was
  verified with (verified_env). Its TAS trace must be bit-identical (tools/tas_trace_compare.py). Three changes: the save's
  name, no [editor] part, and the last hop into the level changer replaced by a stop (the run ends on the level). One game of each.
- stand: the same start, the actor stands for 1000 ticks, then a save. Compared are trace, world, ::Random and the save.
  SRM_NULL_GAMES games of each kind: 2 when it is not set, 10 for the gate of a release.

Why not simply "the same ::Random word and the same save hash at the end of the route", as L.4 says: both differ between two
runs with recording OFF (measured by this package, see its report), so equality would say nothing about the recorder.
- The world: the hash over all online creatures (tas_test_world_log 1) is equal on every tick of the standing part. On the
  route it parts after some 1540 ticks, recording off or on (the world is known not to repeat for ever: scenario
  world_repeat); the tick is printed.
- ::Random: every tick is seeded (TASLoadClock.h) and the log gives the word before the next seed, so the draws of every tick
  can be counted. A few follow real-time timers of the engine with a period of 100 ms and a random phase: two runs with
  recording off differ by 2 draws in many ticks, while their sums over the 1000 ticks agree within 2 of 1.1 million. The
  sums, and the draws of one tick, may differ by MAX_DRAWS.
- The save, unpacked: everything must be equal but what also differs between two runs with recording off. Each place is
  named exactly and everything beside it is compared: one word of a weapon's spawn packet and the last byte of its update
  packet (uninitialised), the order in which a stalker remembers the objects he saw (accepted is a permutation of 46-byte
  pieces anywhere in his spawn packet), the info portions that xr_info.script deals out to other characters by
  math.random, and the order of the list of characters in use (accepted is a permutation of name records, name, 0 and
  4 bytes, anywhere behind the info portions). The numbers are printed; 415 pairs of kept saves agree under this rule.

What must hold in the standing part, one attempt for every game:
- Trace and world hash of every game are equal to those of the first one.
- The draws of ::Random and the save are those of the state that most games without recording have. The first game is not
  the reference by its place: it may be the one that is different. When two states have the same number of games, the one
  that is not the second state below is taken.
- One other state is allowed, on R2 only and only exactly: SECOND_STATE, the number of draws and the last word of ::Random. Its
  save is another one, so it is compared with that of the first game in this state; one such game alone says "not compared".
- Everything else is a failure, also in a game without recording.

The second state. R2 draws small objects that are equal in all else in the order of the addresses of their textures
(cmp_textures_lexN_mat in r__dsgraph_render.cpp), and the first drawing of a creature draws from ::Random
(CROS_impl::update), so the order deals out the numbers. When the textures of the two kinds of bandits lie the other way round,
the game has 1158649 draws instead of 1158449, first at tick 184, and another save; trace and world hash stay equal. A build that
turns the addresses round has this state in every game without any recording. The recorder takes memory, which moves the
addresses: recording makes the state more frequent. Counted before this rule: 8 of 75 recorded games on R2 and none of 65
others, none on R1; 2 of 10 and 0 of 10 with it. So it is an effect of recording on the draws, known and accepted, and its share is printed.
Another number of draws on R2, or any difference on R1, is something new. Until 2026-12-25 fields that were never set
(CSector::r_marker, light::hom, CAI_Crow::vOldPosition) made such states too; they are set now.
A change of the engine, of the route or of its save can give both states other numbers: then no game is in the reference state
of this text, which is no failure, but the second state fails until its numbers are taken anew.

A run with recording on must leave one take that recorded to the quit: closed, nothing dropped, with the feature bits of
the replayer and lockstep.

Environment: TAS_RENDERERS (default renderer_r1,renderer_r2); SRM_NULL_GAMES (see above); SRM_DEMO_SELFCHECK=1: srm_demos_selfcheck 1 in the recorded
runs (L.4 point 2; srm_demo_common says which builds have it).
"""
import collections
import os
import re
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import sav_probe

NAME = "srm_demo_null_effect"
ORDER = 110
SCRIPT, USER_SAVE, LEVEL = "garmain13.ltx", "garstart", "l02_garbage"
KEY = "tas_test_srmnull"			# the script's key and the copy of the save
END_SAVE = "tas_test_srmnull_end"
LAST_HOP = re.compile(r"\ntas_strafebot 0;\s*\n\+jump;.*\Z", re.S)
MIN_TICKS = {"route": 5000, "stand": 1000}
MAX_DRAWS = 4
SECOND_STATE = {"renderer_r2": (1158649, 0xF18F2DA9)}		# draws of the standing part and the last word
ROUTE_GAMES = 1

WORLD_TICK = re.compile(r"^\[tas_test\] world tick=(\d+) n=\d+ hash=([0-9A-F]{8}) live=([0-9A-F]{8}) rnd=([0-9A-F]{8})$")
RANDOM_STREAM, MASK = 0x52414E44, 0xFFFFFFFF	# c_tas_seed_stream_random (TASLockstepMath.h)
DRAWS_CAP = 200000


def scripts(h):
	"""({part: script text}, environment) from the user's file."""
	with open(os.path.join(h.USER_APPDATA, "tas_scripts", SCRIPT), "r", encoding="latin-1", newline="") as f:
		text = f.read().replace("\r\n", "\n")
	env = re.search(r"^verified_env[ \t]*=[ \t]*\S+[ \t]+(\S+)[ \t]+(\S+)[ \t]+(\S+)([^\n]*)", text, re.M)
	body = text.split("[editor]")[0]
	if not env or not LAST_HOP.search(body):
		raise RuntimeError("%s is not the route this scenario was written for" % SCRIPT)
	body = re.sub(r"^save_name.*$", "save_name = " + KEY, body, flags=re.M)
	stand = body[:body.index("[script_event]")] + "[script_event]\nwaitPH(1000);\nsave %s;\nwaitPH(5);\n" % END_SAVE
	return {"route": LAST_HOP.sub("\n-forward;-autosprint;waitPH(20);\n", body), "stand": stand}, {"tas_replayer_level_scripts_early": env.group(1), "tas_strafebot_kick_margin": env.group(2),
		"tas_strafebot_band_margin": env.group(3), "tas_strafebot_nofrontback": "1" if "nofrontback" in env.group(4) else "0"}


def mix(x):
	"""tas_mix32 (TASLockstepMath.h)."""
	x ^= x >> 16
	x = x * 0x85EBCA6B & MASK
	x ^= x >> 13
	x = x * 0xC2B2AE35 & MASK
	return x ^ x >> 16


def draws(tick, word):
	"""How often ::Random was drawn between its seed of the tick before and this tick's line, or None."""
	x = mix((tick - 1) * 0x9E3779B1 & MASK ^ RANDOM_STREAM)
	for n in range(DRAWS_CAP):
		if x == word:
			return n
		x = (x * 214013 + 2531011) & MASK	# CRandom::randI (xrCore/_random.h)
	return None


def save_parts(data):
	"""({chunk id: bytes} without the objects, [(section, name, spawn packet, update packet)]) of an unpacked save."""
	chunks, objects, at = {}, [], 0
	while at + 8 <= len(data):
		number, size = struct.unpack_from("<II", data, at)
		number, size = number & 0x7FFFFFFF, size & 0x7FFFFFFF
		if number != sav_probe.OBJECT_CHUNK:
			chunks[number] = data[at + 8:at + 8 + size]
		else:
			here, end = at + 12, at + 8 + size
			while here < end:
				packets = []
				for _ in range(2):
					length = struct.unpack_from("<H", data, here)[0]
					packets.append(data[here + 2:here + 2 + length])
					here += 2 + length
				section, name = packets[0][2:].split(b"\0", 2)[:2]
				objects.append((section.decode("latin-1"), name.decode("latin-1"), packets[0], packets[1]))
		at += 8 + size
	return chunks, objects


REGISTRY_CHUNK = 9
RANDOM_INFOS = (b"encyclopedy_", b"stalker_story_")	# what xr_info.script gives a character by math.random
MEMORY_RECORD = 46		# one object a creature remembers to have seen (CVisualMemoryManager::save)
PROFILE = re.compile(rb"[!-~]+\0.{4}", re.S)	# one character and how often it is in use (the registry of the characters)


def weapon_difference(index, a, b):
	"""Uninitialised bytes of a weapon: one word of the spawn packet, at a fixed distance behind the two names, and the
	last byte of the update packet."""
	x, y = a[index], b[index]
	word = len(a[0]) + len(a[1]) + 68
	places = range(word, word + 4) if index == 2 else (len(x) - 1,)
	return all(x[i] == y[i] or i in places for i in range(len(x)))


def memory_difference(x, y):
	"""A permutation of MEMORY_RECORD-byte pieces, at any place of the packet, and nothing else."""
	apart = [i for i in range(len(x)) if x[i] != y[i]]
	for start in range(max(0, apart[0] - MEMORY_RECORD + 1), apart[0] + 1):
		end = start + ((apart[-1] - start) // MEMORY_RECORD + 1) * MEMORY_RECORD
		cut = [sorted(p[i:i + MEMORY_RECORD] for i in range(start, end, MEMORY_RECORD)) for p in (x, y)]
		if end <= len(x) and cut[0] == cut[1]:
			return True
	return False


def registry(data):
	"""({id: [(info portion, time)]}, the bytes behind this first registry) of the registry chunk."""
	count, at, infos = struct.unpack_from("<I", data)[0], 4, {}
	for _ in range(count):
		who, number = struct.unpack_from("<HI", data, at)
		at += 6
		infos[who] = []
		for _ in range(number):
			end = data.index(b"\0", at)
			infos[who].append((data[at:end], data[end + 1:end + 9]))
			at = end + 9
	return infos, data[at:]


def compare_registries(a, b, known):
	"""The problems of two registry chunks; what is known to differ is counted in <known>."""
	(infos_a, rest_a), (infos_b, rest_b) = registry(a), registry(b)
	problems = []
	for who in sorted(set(infos_a) | set(infos_b)):
		x, y = infos_a.get(who, []), infos_b.get(who, [])
		if x == y:
			continue
		if who != 0 and all(name.startswith(RANDOM_INFOS) for name, _ in x + y):
			known["character's random info portions"] += 1
		else:
			problems.append("info portions of object %d" % who)
	if rest_a != rest_b:
		if sorted(PROFILE.findall(rest_a)) == sorted(PROFILE.findall(rest_b)) and PROFILE.sub(b"", rest_a) == PROFILE.sub(b"", rest_b):
			known["order of the characters in use"] += 1
		else:
			problems.append("registries behind the info portions")
	return problems


def compare_saves(a, b):
	"""(equal but for the known places, text)."""
	if not a or not b:
		return False, "a save is missing"
	chunks_a, objects_a = save_parts(a)
	chunks_b, objects_b = save_parts(b)
	problems = ["chunk %d" % n for n in sorted(set(chunks_a) | set(chunks_b)) if n != REGISTRY_CHUNK and chunks_a.get(n) != chunks_b.get(n)]
	if len(objects_a) != len(objects_b):
		problems.append("%d and %d objects" % (len(objects_a), len(objects_b)))
	known = collections.Counter()
	problems += compare_registries(chunks_a[REGISTRY_CHUNK], chunks_b[REGISTRY_CHUNK], known)
	for x, y in zip(objects_a, objects_b):
		if x[:2] != y[:2]:
			problems.append("another object: %s and %s" % (x[1], y[1]))
			break
		for index, packet in ((2, "spawn"), (3, "update")):
			if x[index] == y[index]:
				continue
			same_size = len(x[index]) == len(y[index])
			if same_size and x[0].startswith("wpn_") and weapon_difference(index, x, y):
				known["weapon " + packet] += 1
			elif same_size and x[0].startswith("stalker") and index == 2 and memory_difference(x[index], y[index]):
				known["stalker's order of seen objects"] += 1
			else:
				problems.append("%s packet of %s (%s)" % (packet, x[1], x[0]))
	text = "%d objects, %d bytes, bytes %s; known differences: %s" % (len(objects_a), len(a), "equal" if a == b else "different",
		", ".join("%s %d" % item for item in sorted(known.items())) or "none")
	return not problems, text + ("; OTHERS: " + ", ".join(problems[:8]) + (" and %d more" % (len(problems) - 8) if len(problems) > 8 else "") if problems else "")


class Outcome:
	pass


def one_run(h, c, checks, label, part, renderer, env, record):
	"""One game; what it did as an Outcome. A game that records has to leave one take."""
	path = os.path.join(h.saves_dir(), END_SAVE + ".sav")
	h.remove_file(path)
	trace = "srm_null"
	h.keep_trace(trace, "stale")
	config = c.base_config(renderer=renderer, tas_replayer="1", tas_replayer_level_scripts="1", **env)
	selfcheck = c.selfcheck_lines() if record else []
	lines = ["@timeout 300", "@wait_menu", "@wait_frames 30"] + selfcheck + ["srm_demos_record %d" % (1 if record else 0), "@wait_ms 1000",
		"tas_test_world_log 1", "tas_trace " + trace, c.load_line(KEY), "@wait_script", "@log null script over", "srm_demos_status",
		"@flush", "quit"]
	result = c.play(h, NAME, lines, config, timeout_s=600)
	checks.append(c.ran(h, result, label))
	if selfcheck:
		checks += c.selfcheck_checks(label, result.log_lines)
	out = Outcome()
	out.status = c.status(result.log_lines, "null script over")
	out.recording = c.recording(result.log_lines, "null script over")
	out.trace = h.keep_trace(trace, "%s_%s" % (NAME, label.replace(" ", "_")))
	out.ticks = h.trace_records(out.trace) or 0
	out.world = []
	for line in result.log_lines:
		match = WORLD_TICK.match(line)
		if match:
			out.world.append((int(match.group(1)), match.group(2), match.group(3), int(match.group(4), 16)))
	out.save = sav_probe.unpack(path) if os.path.isfile(path) else None
	out.label, out.record = label, record
	out.draws = [draws(line[0], line[3]) for line in out.world[1:]]
	out.sum = sum(n for n in out.draws if n is not None)
	out.word = out.world[-1][3] if out.world else None
	checks.append((out.ticks >= MIN_TICKS[part] and len(out.world) >= MIN_TICKS[part] and bool(out.save) == (part == "stand"),
		"%s: the script ran: %d trace records, %d world lines, last ::Random word %s%s" % (label, out.ticks, len(out.world),
		"%08X" % out.world[-1][3] if out.world else None, ", save %d bytes" % len(out.save) if out.save else "")))
	return out


def same_draws(a, b):
	"""The draws of two games are equal but for those of the real-time timers."""
	return None not in a.draws + b.draws and len(a.draws) == len(b.draws) and abs(a.sum - b.sum) <= MAX_DRAWS and \
		all(abs(x - y) <= MAX_DRAWS for x, y in zip(a.draws, b.draws))


def second_state(renderer, game):
	return SECOND_STATE.get(renderer) == (game.sum, game.word) and None not in game.draws


def reference(renderer, games):
	"""The first game of the state that most games without recording have, and how many of them have it."""
	states = []
	for game in (g for g in games if not g.record):
		for state in states:
			if same_draws(state[0], game):
				state.append(game)
				break
		else:
			states.append([game])
	best = max(states, key=lambda state: (len(state), not second_state(renderer, state[0])))
	return best[0], len(best)


def same_world(h, checks, part, first, game):
	"""Trace and, in the standing part, world hash of a game against the first one."""
	equal, line = h.identical_traces(first.trace, game.trace)
	checks.append((equal, "%s: TAS trace: %s" % (game.label, line)))
	common = min(len(first.world), len(game.world))
	parted = next((i for i in range(common) if first.world[i][:3] != game.world[i][:3]), common)
	text = "equal on every tick up to %d of %d" % (game.world[parted - 1][0] if parted else 0, game.world[-1][0] if game.world else 0)
	if part == "route":
		print("NOTE %s: %s: world hash %s" % (NAME, game.label, text), flush=True)
	else:
		checks.append((common > 0 and parted == common and len(first.world) == len(game.world), "%s: world hash: %s" % (game.label, text)))


def judge(checks, label, renderer, games):
	"""::Random and the save of the standing games."""
	most, count = reference(renderer, games)
	off = sum(not g.record for g in games)
	checks.append((bool(most.sum) and None not in most.draws, "%s: the state of most games without recording: %d draws, last word %s, %d of %d games (%s is the first)" % (label,
		most.sum, "%08X" % (most.word or 0), count, off, most.label)))
	second = {False: 0, True: 0}
	first_second = None
	for game in games:
		apart = [i for i in range(min(len(most.draws), len(game.draws))) if most.draws[i] != game.draws[i]]
		text = "%d draws, last word %08X" % (game.sum, game.word or 0)
		if apart:
			text += "; %d ticks differ, first %d" % (len(apart), most.world[apart[0] + 1][0])
		if same_draws(most, game):
			ok, save = compare_saves(most.save, game.save)
			checks.append((ok, "%s: ::Random as in most games: %s; save: %s" % (game.label, text, save)))
		else:
			known = ok = second_state(renderer, game)
			second[game.record] += known
			save = "not compared"
			if known and first_second:
				ok, save = compare_saves(first_second.save, game.save)
				save = "as in %s: %s" % (first_second.label, save)
			elif known:
				first_second = game
				save += ", it is the first game in this state"
			checks.append((ok, "%s: ::Random %s: %s; save: %s" % (game.label, "in the known second state" if known else "in a state that is NOT KNOWN", text, save)))
	print("NOTE %s: %s: the known second state: %d of %d recorded games, %d of %d others" % (NAME, label, second[True], len(games) - off, second[False], off), flush=True)


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	c.set_aside(h, "left_before_" + NAME)
	texts, env = scripts(h)
	h.note("%s with its verified environment %s" % (SCRIPT, env))
	h.install_user_save(USER_SAVE, KEY)
	checks = []
	foreign = h.hide_level_scripts(LEVEL)
	if foreign:
		checks.append((False, "null_effect: foreign level scripts of %s in the private script root: %s" % (LEVEL, ", ".join(foreign))))
	count = max(1, int(os.environ.get("SRM_NULL_GAMES", "2")))
	for renderer in [r for r in os.environ.get("TAS_RENDERERS", "renderer_r1,renderer_r2").split(",") if r]:
		for part in ("stand", "route"):
			h.install_appdata_script(KEY + ".ltx", texts[part])
			label = "%s %s" % (renderer, part)
			games = []
			for number in range(2 * (count if part == "stand" else ROUTE_GAMES)):
				record = number % 2 == 1
				name = "%s %02d %s" % (label, number + 1, "on" if record else "off")
				game = one_run(h, c, checks, name, part, renderer, env, record)
				rows = c.describe(h, name, c.demo_files(h))
				if record:
					checks.append((game.recording and len(rows) == 1 and c.sound(rows[0][1], rows[0][2]) and rows[0][1].reason() == "QUIT" and
						rows[0][1].end["features"] & 3 == 3,
						"%s: recorded to its end (%s) and left one take, closed, nothing dropped: %s" % (name,
						game.status, ["ended by %s, features %#x" % (row[1].reason(), row[1].end["features"]) for row in rows if row[1].end])))
				else:
					checks.append((not rows, "%s: no take" % name))
				c.set_aside(h, "%s_%s_%s" % (NAME, renderer, part))
				games.append(game)
				if number:
					same_world(h, checks, part, games[0], game)
			if part == "stand":
				judge(checks, label, renderer, games)
	h.remove_file(os.path.join(h.saves_dir(), END_SAVE + ".sav"))
	h.remove_file(os.path.join(h.saves_dir(), END_SAVE + ".dds"))
	return checks
