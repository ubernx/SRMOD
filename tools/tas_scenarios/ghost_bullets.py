"""tas_ghost_bullets: bullets of other senders that would hit the actor pass through as a vanilla miss (the design,
test plan section 4).

Fixture (the baseline play test of 2026-12-10): a copy of the user's save tas_radmain.sav (C:/Documents/Stalker-SHOC/
savedgames, only read; installed as tas_test_gb), the level scripts of l10_radar switched off, lockstep (tas_lockstep 1),
the actor moved (@move_to 590.817 -52.443 -272.797) and turned (a short program "yaw(-14.349);pitch(80);waitPH(10)"),
then GB_WALK frames (default 500) forward and GB_STAND frames (default 3000) standing at about 586.55 -53.87 -255.51, in
view of rad_entrance_stalker_monolith1 (id 10893) and monolith4 (id 10884), with an @actor line every 100 frames. A game
plays GB_SECS sections (default 3; a section is one load of the save), about 50 s of game time. Configuration:
tas_event_log 1 ([tas_event] hit and ghost lines), g_autopickup off, no level script, no autostart.

Steps (GB_STEPS, comma list, default "g0,g1,g1r,n1,gx,ed,sc"; g1r and n1 run g1 first when it is not selected):
	g0   tas_ghost_bullets 0, tas_test_nohit 0, start flag -tas_test (the walk is tas_test_input): at least one
	     "hit by=<not the actor> type=8" line, no ghost line (switch 0 unchanged).
	g1   tas_ghost_bullets 1, tas_test_nohit 0, -tas_test: no "hit by=<not the actor> type=8" line, no health drop below
	     the section's first actor line, at least one ghost line, no nohit line. Hit lines of other types (a grenade
	     blast is type 7, outside design D2) are reported as a NOTE with their type, and a health drop in a section that
	     has such a hit is excused with a NOTE (design section 4, review finding 7).
	g1r  g1 again in a fresh process: its actor lines equal g1's.
	n1   tas_ghost_bullets 0, tas_test_nohit 1, -tas_test: its actor lines equal g1's (expected: the skeleton test of D1
	     draws nothing), no ghost line. A difference is reported with its first differing actor line and the fire events
	     of both games before it, not hidden.
	gx   no -tas_test: the command exists, typed bare it shows its value ("- tas_ghost_bullets off" in the menu); a
	     replayer program "tas_ghost_bullets 1;yaw(..);pitch(80);waitPH(10);+forward;waitPH(<walk>);-forward;
	     waitPH(<stand>)" ghosts bullets (at least one ghost line with st >= 0) and no other sender's hit line has
	     st >= 0 (event lines carry st=-1 outside a program); typed bare it shows "on" while the program runs and "off"
	     after it stopped (spec A7: the run puts back its start value 0); the configuration the game wrote at its exit
	     (<private app data>/tas_test.ltx, the -ltx file that stands for user.ltx; cfg_save rewrites it from the
	     commands' Save()) has no tas_ghost_bullets line, although the harness had written "tas_ghost_bullets 0" into it.
	     Only type=8 hits of other senders while the program ran fail; other types are a NOTE.
	ed   (review finding 3; mirrors ignore_item_collision E1, E2 and E4) one editor game, level scripts off. Project
	     tas_test_gb_ed (script_type default, save tas_test_gb): ED_PROGRAM walks, then "tas_ghost_bullets 1", later the
	     non-harmless probe cell "gb_horizon_probe 1" (an unknown console command: it ends the frozen prediction), then
	     "tas_ghost_bullets 0". Driver: status in the menu; tas_editor_open, dump, status; tas_editor_seek 0, status;
	     tas_editor_seek 100000 (a live run held at the horizon, after the "1" cell), dump, status; tas_editor_seek 0,
	     status; tas_editor_seek 100000 again, status; close discard (with the switch on), status in the menu. Checks:
	       ed E1  the frozen horizon reason names gb_horizon_probe, not tas_ghost_bullets, and its tick is past the "1"
	              cell (the prediction runs past the switch's cell);
	       ed E2  status off in the menu before the open, off after the open (after the prediction), on after the second
	              live run (held after the "1" cell, so the close happens with the switch on), off in the menu after the
	              close (D4: the close stops the held program, whose put-back restores the value of the open);
	       ed E4  status off after each seek to 0, on after the live run (held after the "1" cell), and the line
	              "[tas_editor] restore: tas_ghost_bullets on -> off (the value of the restored tick)" between the live
	              run and the second seek's status; no "[tas_editor] checkpoint mismatch" line in the game (the switch is
	              hashed state in the savestate's "strafebot" chunk).
	sc   (review finding 3) in the same editor game, after the ed part: "tas_ghost_bullets 1" typed in the menu, project
	     tas_test_gb_sc (script_type level, level_name l10_radar, a start zone over the whole level, save tas_test_gb, no
	     switch cell) opened, tas_editor_verify_on_save 0, tas_editor_save, close. Checks: status on before and inside
	     the session; the saved start_env holds tas_ghost_bullets=on. Then a second game (tas_replayer 1, level scripts
	     on, the switch at its pinned 0): the menu load of tas_test_gb autostarts the level script, and the start check
	     prints "! start env differs from 'tas_test_gb_sc': tas_ghost_bullets off, editor on". The sc project is written
	     only by this step, after the g steps and gx: those play with tas_replayer 0 at their loads.

NPC fire is random (the NPCs' aim and decisions differ per process): g0 needs at least one NPC hit and g1 at least one
ghost line to say anything. Such a step plays up to GB_TRIES games (default 3) until a game has it; when none has, the
step FAILs as INCONCLUSIVE. A definite failure (a ghost line at 0, an NPC type8 hit, a nohit line or a health drop at 1)
ends the step at once. The actor's lines do not depend on that randomness while no bullet hits the actor, so g1r and n1
play one game each.

Every check line carries the counts per section: NPC hits (all types, type=8 in brackets), ghost lines, nohit lines and
the health range of the actor lines. Logs: GB_OUT (default intermediate/tas_tests/ghost_bullets) holds every game's log
as <step>[_try<k>].log.
"""
import os
import re
import shutil
import struct

NAME = "ghost_bullets"
ORDER = 9030

CVAR = "tas_ghost_bullets"
USER_SAVE = "tas_radmain"
KEY = "tas_test_gb"
LEVEL = "l10_radar"
PLACE = "590.817 -52.443 -272.797"
YAW_PITCH = "yaw(-14.349);pitch(80);waitPH(10);"
LOAD = "start server(%s/single/alife/load) client(localhost)" % KEY
RUN_TIMEOUT_S = 900
STEPS = ["g0", "g1", "g1r", "n1", "gx", "ed", "sc"]

CONFIG = {
	"tas_replayer": "0",
	"tas_replayer_level_scripts": "0",
	"tas_replayer_level_scripts_early": "0",
	"tas_replayer_saveloaded_default": "0",
	"tas_block_real_input": "1",
	"tas_lockstep": "1",
	"tas_lockstep_auto": "1",
	"tas_lockstep_realtime": "0",
	"tas_event_log": "1",
	"g_autopickup": "off",
}

MARK = re.compile(r"^\[tas_test\] gb (sec|ready|stand) (\d+)( begin| end)?$")
EVENT = re.compile(r"^\[tas_event\] st=(-?\d+) (.*?)(?: \| .*)?$")
HIT = re.compile(r"^hit by=(\S+) id=(\d+) type=(-?\d+)")
GHOST = re.compile(r"^ghost by=(\S+) id=(\d+)")
NOHIT = re.compile(r"^\[tas_test\] nohit st=(-?\d+) by=(\S+) id=(\d+)")
ACTOR = re.compile(r"^\[tas_test\] actor tick=(\d+) pos=([0-9A-F]{8}) ([0-9A-F]{8}) ([0-9A-F]{8}) health=([0-9A-F]{8}) ")
STATUS = "- %s " % CVAR
UNKNOWN = "! Unknown command:  " + CVAR
RESTORED = "[tas_replayer] restored " + CVAR
BULLET_TYPE = 8			# ALife::eHitTypeFireWound: the bullets design D2 covers


def env_int(name, default):
	return int(os.environ.get(name, str(default)))


def fbits(word):
	return struct.unpack(">f", bytes.fromhex(word))[0]


def decoded(line):
	m = ACTOR.match(line)
	if not m:
		return line[:160]
	return "tick=%s pos=%.3f %.3f %.3f health=%.4f" % (m.group(1), fbits(m.group(2)), fbits(m.group(3)), fbits(m.group(4)),
		fbits(m.group(5)))


def npc_hit(body):
	"""(by, id, type) of a hit line whose sender is not the actor, or None."""
	m = HIT.match(body)
	if m and not m.group(1).startswith("actor"):
		return (m.group(1), m.group(2), int(m.group(3)))
	return None


# ---------------------------------------------------------------------------------------------
# Test texts.

def section_lines(s, walk, stand):
	"""One section of the probe of 2026-12-10, unchanged: load, move, turn, walk with tas_test_input, stand."""
	lines = ["@log gb sec %d begin" % s, LOAD, "@wait_level", "@wait_frames 20", "tas_lockstep 1", "@move_to " + PLACE,
		"@wait_frames 300", "tas_replayer 1", 'tas_replayer_exec "%s"' % YAW_PITCH, "@wait_script", "tas_replayer 0",
		"tas_lockstep 1", "@wait_frames 5", "@log gb ready %d" % s, "@actor", "tas_test_input now key kw down"]
	for _ in range(walk // 100):
		lines += ["@wait_frames 100", "@actor"]
	lines += ["tas_test_input now key kw up", "@log gb stand %d" % s]
	for _ in range(stand // 100):
		lines += ["@wait_frames 100", "@actor"]
	return lines + ["@log gb sec %d end" % s, "@flush"]


def g_text(secs, walk, stand):
	lines = ["@log gb test begin", "@timeout 600", "@wait_menu", CVAR, "@log gb switch"]
	for s in range(secs):
		if s:
			lines += ["disconnect", "@wait_menu"]
		lines += section_lines(s, walk, stand)
	return "\n".join(lines + ["@log gb test end", "@flush", "quit", ""])


def gx_program(walk, stand):
	return "%s 1;%s+forward;waitPH(%d);-forward;waitPH(%d);" % (CVAR, YAW_PITCH, walk, stand)


def gx_text(walk, stand):
	lines = ["@log gb gx begin", "@timeout 600", "@wait_menu", CVAR, "@log gb gx menu", LOAD, "@wait_level",
		"@wait_frames 20", "tas_lockstep 1", "@move_to " + PLACE, "@wait_frames 300", CVAR, "@log gb gx before",
		"tas_replayer 1", 'tas_replayer_exec "%s"' % gx_program(walk, stand), "@wait_script_start", "@wait_frames 20", CVAR,
		"@log gb gx during", "@actor"]
	# The program runs 10 + walk + stand ticks, one per frame in lockstep: the @actor lines end well before it does, so
	# @wait_script_actor sees it running and then its end.
	for _ in range((walk + stand) // 500 - 1):
		lines += ["@wait_frames 500", "@actor"]
	lines += ["@wait_script_actor", "@wait_frames 5", CVAR, "@log gb gx after", "tas_replayer 0", "@log gb gx end", "@flush",
		"quit", ""]
	return "\n".join(lines)


# ---------------------------------------------------------------------------------------------
# Evidence of one game.

def statuses(lines, marker):
	"""The switch's status lines up to the "[tas_test] <marker>" line, from the previous "[tas_test] gb " line on."""
	found = []
	for line in lines:
		if line.startswith("[tas_test] gb "):
			if line == "[tas_test] " + marker:
				return found
			found = []
		elif line.startswith(STATUS):
			found.append(line[len(STATUS):].strip())
	return None


def new_section(index):
	return {"index": index, "items": [], "actor": [], "hits": [], "ghost": [], "nohit": []}


def evidence(lines):
	"""Per section (between "gb sec <n> begin" and "gb sec <n> end"): the actor lines, the NPC hit, ghost and nohit lines,
	and "items", all of them in log order as (kind, line). "all" holds the same for the whole log, with st."""
	ev = {"sections": [], "unknown": any(l.startswith(UNKNOWN) for l in lines), "all_hits": [], "all_ghost": [],
		"all_nohit": [], "restored": [l for l in lines if l.startswith(RESTORED)]}
	current = None
	for line in lines:
		m = MARK.match(line)
		if m:
			if m.group(1) == "sec" and m.group(3) == " begin":
				current = new_section(int(m.group(2)))
				ev["sections"].append(current)
			elif m.group(1) == "sec" and m.group(3) == " end":
				current = None
			continue
		kind = None
		e = EVENT.match(line)
		if e:
			st, body = int(e.group(1)), e.group(2)
			hit = npc_hit(body)
			if hit:
				kind = "hits"
				ev["all_hits"].append((st, hit, line))
			elif GHOST.match(body):
				kind = "ghost"
				ev["all_ghost"].append((st, GHOST.match(body).groups(), line))
		elif NOHIT.match(line):
			kind = "nohit"
			ev["all_nohit"].append(line)
		elif ACTOR.match(line):
			kind = "actor"
		if kind and current is not None:
			current[kind].append(line)
			current["items"].append((kind, line))
	return ev


def health_range(actor_lines):
	values = [fbits(ACTOR.match(l).group(5)) for l in actor_lines]
	return (min(values), max(values)) if values else None


def section_text(sec):
	types = {}
	for line in sec["hits"]:
		t = npc_hit(EVENT.match(line).group(2))[2]
		types[t] = types.get(t, 0) + 1
	type8 = types.get(8, 0)
	hr = health_range(sec["actor"])
	return "s%d npc_hits=%d (type8 %d) ghost=%d nohit=%d health=%s actor_lines=%d" % (sec["index"], len(sec["hits"]), type8,
		len(sec["ghost"]), len(sec["nohit"]), "%.4f..%.4f" % hr if hr else "-", len(sec["actor"]))


def counts(ev):
	hits = sum(len(s["hits"]) for s in ev["sections"])
	type8 = sum(1 for s in ev["sections"] for l in s["hits"] if npc_hit(EVENT.match(l).group(2))[2] == 8)
	ghost = sum(len(s["ghost"]) for s in ev["sections"])
	nohit = sum(len(s["nohit"]) for s in ev["sections"])
	return hits, type8, ghost, nohit


def senders(ev, kinds=("hits", "ghost", "nohit")):
	by = {}
	for s in ev["sections"]:
		for kind in kinds:
			for line in s[kind]:
				m = re.search(r"by=(\S+) id=(\d+)", line)
				if m:
					key = "%s:%s/%s" % (kind, m.group(1), m.group(2))
					by[key] = by.get(key, 0) + 1
	return by


def actor_lines(ev):
	return [line for s in ev["sections"] for line in s["actor"]]


# ---------------------------------------------------------------------------------------------
# Games.

def out_dir(h):
	path = os.environ.get("GB_OUT") or os.path.join(h.OUT_DIR, "ghost_bullets")
	os.makedirs(path, exist_ok=True)
	return path


def play(h, label, text, config, flags):
	"""One game; returns (result, problem, kept log path)."""
	h.install_test(NAME, text)
	h.write_config(config, NAME)
	h.EXTRA_FLAGS[:] = flags
	try:
		result = h.run_game(timeout_s=RUN_TIMEOUT_S)
	finally:
		h.EXTRA_FLAGS[:] = []
	kept = os.path.join(out_dir(h), label + ".log")
	if result.log_copy and os.path.isfile(result.log_copy):
		shutil.copyfile(result.log_copy, kept)
	else:
		with open(kept, "w", encoding="latin-1", newline="\n") as f:
			f.write("\n".join(result.log_lines))
	problem = h.run_problem(result)
	print("NOTE ghost_bullets %s: %.1f s, log %s, problem %s" % (label, result.seconds, kept, problem or "none"), flush=True)
	return result, problem, kept


def g_game(h, label, ghost, nohit, secs, walk, stand):
	"""One -tas_test game of GB_SECS sections; returns (ev, reasons the game is not complete)."""
	config = dict(CONFIG)
	config[CVAR] = ghost
	config["tas_test_nohit"] = nohit
	result, problem, kept = play(h, label, g_text(secs, walk, stand), config, ["-tas_test"])
	ev = evidence(result.log_lines)
	ev["log"], ev["label"] = kept, label
	reasons = [problem] if problem else []
	want_lines = 1 + walk // 100 + stand // 100
	if len(ev["sections"]) != secs:
		reasons.append("%d sections (want %d)" % (len(ev["sections"]), secs))
	short = ["s%d %d" % (s["index"], len(s["actor"])) for s in ev["sections"] if len(s["actor"]) != want_lines]
	if short:
		reasons.append("actor lines per section %s (want %d)" % (", ".join(short), want_lines))
	if ev["unknown"]:
		reasons.append("'%s' in the log (a build without the switch)" % UNKNOWN)
	status = statuses(result.log_lines, "gb switch")
	want_status = ["on"] if ghost == "1" else ["off"]
	if status != want_status:
		reasons.append("typed bare in the menu the switch showed %s (want %s)" % (status, want_status))
	ev["status"] = status
	for s in ev["sections"]:
		print("NOTE ghost_bullets %s %s" % (label, section_text(s)), flush=True)
	print("NOTE ghost_bullets %s senders %s" % (label, senders(ev)), flush=True)
	return ev, reasons


def summary(ev):
	hits, type8, ghost, nohit = counts(ev)
	return "NPC hits %d (type8 %d), ghost lines %d, nohit lines %d; %s" % (hits, type8, ghost, nohit,
		"; ".join(section_text(s) for s in ev["sections"]))


def g0_step(h, tries, secs, walk, stand):
	for k in range(1, tries + 1):
		label = "g0_try%d" % k
		ev, reasons = g_game(h, label, "0", "0", secs, walk, stand)
		hits, type8, ghost, nohit = counts(ev)
		if reasons:
			return [(False, "ghost_bullets g0 (ghost 0, nohit 0) %s incomplete: %s; %s" % (label, "; ".join(reasons), summary(ev)))]
		if ghost:
			return [(False, "ghost_bullets g0 (ghost 0, nohit 0) %s: %d ghost line(s) at switch 0 (want 0); %s" % (label, ghost,
				summary(ev)))]
		if type8:
			return [(True, "ghost_bullets g0 (ghost 0, nohit 0) %s: NPC type8 hits %d (want >= 1), ghost lines 0 (want 0); %s" % (
				label, type8, summary(ev)))]
		print("NOTE ghost_bullets g0 %s: no NPC type8 hit, %s" % (label, "trying again" if k < tries else "no try left"), flush=True)
	return [(False, "ghost_bullets g0 INCONCLUSIVE: no NPC type8 hit in %d game(s), so switch 0 was not seen to keep hits"
		% tries)]


def other_type_hits(sec):
	"""(type, line) of the section's hit lines of other senders whose type is not the bullet's (design D2 scope)."""
	out = []
	for line in sec["hits"]:
		t = npc_hit(EVENT.match(line).group(2))[2]
		if t != BULLET_TYPE:
			out.append((t, line))
	return out


def g1_failures(ev):
	"""(failures, notes) of a ghost 1 game (design section 4, review finding 7): only bullet hits (type 8) of other
	senders fail; other hit types are a NOTE. Health is judged against the section's first actor line; a drop in a
	section that has a hit of another type is excused with a NOTE."""
	_, type8, ghost, nohit = counts(ev)
	failures, notes = [], []
	if type8:
		failures.append("%d 'hit by=<not actor> type=8' line(s) (want 0)" % type8)
	if nohit:
		failures.append("%d nohit line(s) (want 0, tas_test_nohit is 0)" % nohit)
	low = []
	for s in ev["sections"]:
		other = other_type_hits(s)
		for t, line in other:
			notes.append("s%d hit of another type (type=%d, outside design D2): %s" % (s["index"], t, line[:140]))
		if not s["actor"]:
			continue
		values = [fbits(ACTOR.match(l).group(5)) for l in s["actor"]]
		if values[0] != 1.0:
			notes.append("s%d first actor line health %.4f (not 1.0)" % (s["index"], values[0]))
		if min(values) < values[0]:
			if other:
				notes.append("s%d health %.4f..%.4f below its first line, excused: the section has %d hit(s) of another type "
					"(%s)" % (s["index"], min(values), values[0], len(other), sorted(set(t for t, _ in other))))
			else:
				low.append("s%d %.4f < %.4f" % (s["index"], min(values), values[0]))
	if low:
		failures.append("health below the section's first actor line without a non-bullet hit: %s" % ", ".join(low))
	return failures, notes


def g1_step(h, tries, secs, walk, stand):
	"""Returns (checks, the accepted g1 evidence or None)."""
	for k in range(1, tries + 1):
		label = "g1_try%d" % k
		ev, reasons = g_game(h, label, "1", "0", secs, walk, stand)
		if reasons:
			return [(False, "ghost_bullets g1 (ghost 1, nohit 0) %s incomplete: %s; %s" % (label, "; ".join(reasons),
				summary(ev)))], None
		failures, notes = g1_failures(ev)
		for text in notes:
			print("NOTE ghost_bullets g1 %s: %s" % (label, text), flush=True)
		if failures:
			return [(False, "ghost_bullets g1 (ghost 1, nohit 0) %s: %s; %s" % (label, "; ".join(failures), summary(ev)))], None
		ghost = counts(ev)[2]
		if ghost:
			sections = [s["actor"] for s in ev["sections"]]
			same = all(a == sections[0] for a in sections)
			print("NOTE ghost_bullets g1 actor lines of all %d sections equal: %s" % (len(sections), same), flush=True)
			hr = health_range(actor_lines(ev))
			return [(True, "ghost_bullets g1 (ghost 1, nohit 0) %s: ghost lines %d (want >= 1), NPC type8 hits 0, nohit lines 0, "
				"no health drop below a section's first line in %d actor lines (health %s), notes %d; %s" % (label, ghost,
				len(actor_lines(ev)), "%.4f..%.4f" % hr if hr else "-", len(notes), summary(ev)))], ev
		print("NOTE ghost_bullets g1 %s: no ghost line, %s" % (label, "trying again" if k < tries else "no try left"), flush=True)
	return [(False, "ghost_bullets g1 INCONCLUSIVE: no ghost line in %d game(s), so no bullet was seen to pass" % tries)], None


def first_difference(a, b):
	"""(index, line of a or None, line of b or None) of the first differing actor line, or None."""
	for i in range(max(len(a), len(b))):
		x = a[i] if i < len(a) else None
		y = b[i] if i < len(b) else None
		if x != y:
			return i, x, y
	return None


def events_before(ev, section, actor_index):
	"""The fire events of a section before its actor line number actor_index: counts and the first of each kind."""
	seen, out, first = 0, {"hits": 0, "ghost": 0, "nohit": 0}, {}
	for kind, line in ev["sections"][section]["items"]:
		if kind == "actor":
			if seen == actor_index:
				break
			seen += 1
			continue
		out[kind] += 1
		first.setdefault(kind, line[:140])
	return out, first


def compare_step(name, ev, base, extra_ok=True, extra_text=""):
	a, b = actor_lines(base), actor_lines(ev)
	diff = first_difference(a, b)
	if diff is None:
		return (extra_ok, "ghost_bullets %s actor lines equal to g1's (%d lines, %s vs %s)%s; %s" % (name, len(a), base["label"],
			ev["label"], extra_text, summary(ev)))
	i, x, y = diff
	per = len(base["sections"][0]["actor"]) if base["sections"] else 0
	sec, k = (i // per, i % per) if per else (0, i)
	cause = ""
	if sec < len(base["sections"]) and sec < len(ev["sections"]):
		e_base, f_base = events_before(base, sec, k)
		e_ev, f_ev = events_before(ev, sec, k)
		cause = "; fire events of section %d before that line: g1 %s first %s, %s %s first %s" % (sec, e_base, f_base, name,
			e_ev, f_ev)
		if x and y and ACTOR.match(x) and ACTOR.match(y):
			hx, hy = ACTOR.match(x).group(5), ACTOR.match(y).group(5)
			cause += "; the health %s (%s vs %s), the position %s" % ("differs: a hit" if hx != hy else "is equal", decoded(x),
				decoded(y), "differs" if ACTOR.match(x).groups()[1:4] != ACTOR.match(y).groups()[1:4] else "is equal")
	return (False, "ghost_bullets %s actor lines differ from g1's at line %d of %d/%d (section %d, line %d): g1 %s / %s %s%s%s; %s"
		% (name, i, len(a), len(b), sec, k, decoded(x) if x else "missing", name, decoded(y) if y else "missing", cause,
		extra_text, summary(ev)))


def gx_step(h, walk, stand):
	config = dict(CONFIG)
	config[CVAR] = "0"
	# The harness's own file, as play() writes it again: it holds the pinned "tas_ghost_bullets 0" line.
	h.write_config(config, NAME)
	path = os.path.join(h.APPDATA, h.CONFIG_NAME)
	before = h.read_text(path) if os.path.isfile(path) else ""
	had_line = any(h.line_has_key(l, CVAR) for l in h.split_lines(before))
	result, problem, kept = play(h, "gx", gx_text(walk, stand), config, [])
	after_text = h.read_text(path) if os.path.isfile(path) else None
	lines = result.log_lines
	ev = evidence(lines)
	checks = []
	finished = "[tas_replayer] script finished" in lines
	reasons = [problem] if problem else []
	if not finished:
		reasons.append("no '[tas_replayer] script finished'")
	checks.append((not reasons, "ghost_bullets gx game complete (%.0f s, log %s)%s" % (result.seconds, kept,
		": " + "; ".join(reasons) if reasons else "")))
	menu, pre, during, after = (statuses(lines, "gb gx " + m) for m in ("menu", "before", "during", "after"))
	ok = not ev["unknown"] and menu == ["off"]
	checks.append((ok, "ghost_bullets gx the command exists without -tas_test and typed bare shows its value: %s; menu %s "
		"(want ['off'])" % ("'%s' in the log" % UNKNOWN if ev["unknown"] else "known", menu)))
	run_ghost = [g for g in ev["all_ghost"] if g[0] >= 0]
	run_hits = [x for x in ev["all_hits"] if x[0] >= 0 and x[1][2] == BULLET_TYPE]
	run_other = [x for x in ev["all_hits"] if x[0] >= 0 and x[1][2] != BULLET_TYPE]
	for x in run_other:
		print("NOTE ghost_bullets gx hit of another type while the program ran (type=%d, outside design D2): %s" % (x[1][2],
			x[2][:140]), flush=True)
	out_hits = [x for x in ev["all_hits"] if x[0] < 0]
	out_ghost = [g for g in ev["all_ghost"] if g[0] < 0]
	actor = [l for l in lines if ACTOR.match(l)]
	hr = health_range(actor)
	by = {}
	for g in run_ghost:
		key = "%s/%s" % g[1]
		by[key] = by.get(key, 0) + 1
	text = ("ghost lines while the program ran %d (want >= 1, by %s), other senders' type8 hit lines while it ran %d (want 0)%s, "
		"hits of other types %d; outside the program: ghost %d, hits %d; health of %d actor lines %s" % (len(run_ghost), by,
		len(run_hits), " first %s" % run_hits[0][2][:140] if run_hits else "", len(run_other), len(out_ghost), len(out_hits), len(actor),
		"%.4f..%.4f" % hr if hr else "-"))
	if not run_hits and not run_ghost:
		checks.append((False, "ghost_bullets gx INCONCLUSIVE: no NPC fire reached the actor while the program ran; " + text))
	else:
		checks.append((bool(run_ghost) and not run_hits, "ghost_bullets gx a program holding %s 1 ghosts bullets: %s" % (CVAR,
			text)))
	ok = pre == ["off"] and during == ["on"] and after == ["off"]
	checks.append((ok, "ghost_bullets gx A7 the program puts the switch back: before %s, while it runs %s, after it stopped "
		"%s (want ['off'], ['on'], ['off']); restore lines %s" % (pre, during, after, ev["restored"] or "none")))
	saved = [l for l in lines if l.startswith("Config-file [") and h.CONFIG_NAME in l and "saved successfully" in l]
	written = [l.rstrip("\r\n") for l in h.split_lines(after_text or "") if h.line_has_key(l, CVAR)]
	ok = bool(saved) and after_text is not None and not written and had_line
	checks.append((ok, "ghost_bullets gx the configuration the game wrote at exit (%s) has no %s line: %s; the harness's file "
		"before the game had one: %s; cfg_save line %s" % (path, CVAR, written or "none" if after_text is not None else
		"file missing", had_line, "found" if saved else "missing")))
	return checks


# ---------------------------------------------------------------------------------------------
# Editor steps (review finding 3): ed mirrors ignore_item_collision E1, E2 and E4; sc the start check of start_env.

ED_KEY = "tas_test_gb_ed"
SC_KEY = "tas_test_gb_sc"
ED_TIMEOUT_S = 900
SC_TIMEOUT_S = 300
ED_PROBE = "gb_horizon_probe"
ED_WALK = "waitPH(20);+forward;waitPH(30);-forward;waitPH(10);"
ED_PROGRAM = ED_WALK + "%s 1;waitPH(30);%s 1;waitPH(30);%s 0;waitPH(60);" % (CVAR, ED_PROBE, CVAR)
SC_PROGRAM = ED_WALK + "waitPH(60);"
SC_ZONE = "zone(-3000, -1000, -3000 | 3000, 1000, 3000)"
ED_CONFIG = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "0",
	"tas_replayer_saveloaded_default": "0",
	"tas_replayer_level_scripts_early": "0",
	"tas_lockstep": "0",
	"tas_lockstep_auto": "1",
	"tas_lockstep_realtime": "0",
	"tas_block_real_input": "1",
	"tas_event_log": "1",
	"g_autopickup": "off",
}
ED_PATH = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=(\S+) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=(-?\d+)")
ED_RESTORE = re.compile(r"^\[tas_editor\] restore: tas_ghost_bullets (on|off) -> (on|off) \(the value of the restored tick\)$")
SC_ENV = re.compile(r"! start env differs from '([^']*)': (.*)$")
SC_WANT = "! start env differs from '%s': %s off, editor on" % (SC_KEY, CVAR)


def cell_tick(program, cell):
	"""The program tick of the first cell equal to `cell`: the sum of the waitPH before it."""
	now = 0
	for token in program.split(";"):
		token = token.strip()
		m = re.match(r"waitPH\((\d+)\)$", token)
		if m:
			now += int(m.group(1))
		elif token == cell:
			return now
	return None


def install_project(h, key, stats, program):
	text = "\n".join(["; Written by tools/tas_scenarios/ghost_bullets.py (editor steps).", "", "[script_stats]"] + stats
		+ ["save_name = %s" % KEY, "", "[script_event]", program, ""])
	h.install_appdata_script(key + ".ltx", text)
	target = os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")
	for path in (target + ".tmp", target + ".autosave", target + ".autosave.found", target + ".path", target + ".path.tmp",
			target + ".path.old"):
		if path not in h._added_files:
			h._added_files.append(path)
	return target


def editor_text():
	return "\n".join(["@log gb ed begin", "@timeout %d" % (ED_TIMEOUT_S - 60), "@wait_menu", CVAR, "@log gb ed menu",
		"tas_editor_open " + ED_KEY, "@wait editor edit", "@log gb ed opened", "tas_editor_dump", CVAR, "@log gb ed opened end",
		"tas_editor_seek 0", "@wait editor edit", CVAR, "@log gb ed zero", "tas_editor_seek 100000", "@wait editor edit",
		"@log gb ed run", "tas_editor_dump", CVAR, "@log gb ed run end", "tas_editor_seek 0", "@wait editor edit", CVAR,
		"@log gb ed zero2",
		# E2 (review round 2, finding 1): a second live run held after the "1" cell, so the close happens with the switch on.
		"tas_editor_seek 100000", "@wait editor edit", CVAR, "@log gb ed run2", "@flush",
		"tas_editor_close discard", "@wait_menu", CVAR, "@log gb ed closed", "@flush",
		# sc: the switch typed on before the open, the project saved with it.
		CVAR + " 1", CVAR, "@log gb sc typed", "tas_editor_open " + SC_KEY, "@wait editor edit", "@log gb sc opened",
		"tas_editor_dump", CVAR, "@log gb sc opened end", "tas_editor_verify_on_save 0", "tas_editor_save", "@wait_ms 1500",
		"@wait editor edit", "@log gb sc saved", "@flush", "tas_editor_close discard", "@wait_menu", CVAR, "@log gb sc closed",
		CVAR + " 0", "@log gb ed end", "@flush", "quit", ""])


def true_run_text():
	return "\n".join(["@log gb sct begin", "@timeout %d" % (SC_TIMEOUT_S - 60), "@wait_menu", CVAR, "@log gb sct menu", LOAD,
		"@wait_script_start", "@log gb sct started", "@wait_script", "@wait_frames 5", "@log gb sct end", "@flush", "quit", ""])


def between(lines, begin, end):
	inside, found = False, []
	for line in lines:
		if line == begin:
			inside = True
		elif inside and line == end:
			return found
		elif inside:
			found.append(line)
	return found if inside else None


def game_complete(h, label, result, extra):
	reasons = [p for p in (h.run_problem(result),) if p]
	if not result.driver_finished():
		reasons.append("the driver did not finish")
	reasons += [l for l in result.log_lines if l.startswith("[tas_editor] error")][:3]
	reasons += extra
	return (not reasons, "ghost_bullets %s game complete (%.0f s)%s" % (label, result.seconds, ": " + "; ".join(reasons) if
		reasons else ""))


def keep_log(h, label, result):
	kept = os.path.join(out_dir(h), label + ".log")
	if result.log_copy and os.path.isfile(result.log_copy):
		shutil.copyfile(result.log_copy, kept)
	else:
		with open(kept, "w", encoding="latin-1", newline="\n") as f:
			f.write("\n".join(result.log_lines))
	print("NOTE ghost_bullets %s: %.1f s, log %s" % (label, result.seconds, kept), flush=True)
	return kept


def start_env_of(path):
	if not os.path.isfile(path):
		return None
	with open(path, "r", encoding="latin-1") as f:
		m = re.search(r"^\s*start_env\s*=\s*(.*?)\s*$", f.read(), re.M)
	return m.group(1) if m else ""


def editor_steps(h, want_ed, want_sc):
	checks = []
	install_project(h, ED_KEY, ["script_type = default"], ED_PROGRAM)
	sc_path = install_project(h, SC_KEY, ["script_type = level", "level_name = %s" % LEVEL, "start_zone = %s" % SC_ZONE],
		SC_PROGRAM)
	on_tick, probe_tick = cell_tick(ED_PROGRAM, CVAR + " 1"), cell_tick(ED_PROGRAM, ED_PROBE + " 1")
	h.note("ghost_bullets editor program ('1' cell at tick %d, probe at tick %d): %s" % (on_tick, probe_tick, ED_PROGRAM))

	# 1. The editor game: ed, then the sc Save.
	h.install_test(NAME, editor_text())
	h.write_config(ED_CONFIG, NAME)
	h.EXTRA_FLAGS[:] = []
	result = h.run_game(ED_TIMEOUT_S)
	keep_log(h, "ed", result)
	log = result.log_lines
	opened = between(log, "[tas_test] gb ed opened", "[tas_test] gb ed opened end")
	run_dump = between(log, "[tas_test] gb ed run", "[tas_test] gb ed run end")
	path = [m.groups() for m in (ED_PATH.match(l) for l in opened or []) if m]
	end = [m.groups() for m in (ED_PATH.match(l) for l in run_dump or []) if m]
	restores = [(i, l) for i, l in enumerate(log) if ED_RESTORE.match(l)]
	mismatch = [l for l in log if l.startswith("[tas_editor] checkpoint mismatch")]
	unknown = any(l.startswith(UNKNOWN) for l in log)
	for line in log:
		if line.startswith("[tas_editor] path ") or line.startswith("[tas_editor] not predicted") or ED_RESTORE.match(line) \
				or line.startswith("[tas_editor] start env") or line.startswith("[tas_editor] checkpoint"):
			h.note("ghost_bullets editor: " + line[:220])
	checks.append(game_complete(h, "editor", result, (["no path line of %s" % ED_KEY] if not path else [])
		+ (["'%s' in the log (a build without the switch)" % UNKNOWN] if unknown else [])))
	if want_ed:
		if path:
			p = path[-1]
			reason, tick = p[5], int(p[4])
			ok = ED_PROBE in reason and CVAR not in reason and tick > on_tick
			checks.append((ok, "ghost_bullets ed E1 the prediction runs past the switch's cell: horizon=%s horizon_tick=%d "
				"reason=%r unvouched_from=%s (want the reason to name %s, not %s, and the tick > %d, the '1' cell; the probe is "
				"at %d)" % (p[3], tick, reason, p[6], ED_PROBE, CVAR, on_tick, probe_tick)))
		else:
			checks.append((False, "ghost_bullets ed E1 the prediction runs past the switch's cell: no path line after the open"))
		menu, inside, closed = statuses(log, "gb ed menu"), statuses(log, "gb ed opened end"), statuses(log, "gb ed closed")
		run2 = statuses(log, "gb ed run2")
		ok = menu == ["off"] and inside == ["off"] and run2 == ["on"] and closed == ["off"]
		checks.append((ok, "ghost_bullets ed E2 nothing leaks from the prediction or the editor: status in the menu %s, in the "
			"editor after the prediction %s (want ['off'] each), after the second live run %s (want ['on'], held after the "
			"'1' cell: the close happens with the switch on), in the menu after the close %s (want ['off'])"
			% (menu, inside, run2, closed)))
		zero, ran, zero2 = statuses(log, "gb ed zero"), statuses(log, "gb ed run end"), statuses(log, "gb ed zero2")
		after_run = between(log, "[tas_test] gb ed run end", "[tas_test] gb ed zero2") or []
		back = [l for l in after_run if ED_RESTORE.match(l)]
		ok = (zero == ["off"] and ran == ["on"] and zero2 == ["off"] and back
			and ED_RESTORE.match(back[-1]).groups() == ("on", "off") and not mismatch)
		checks.append((ok, "ghost_bullets ed E4 the savestate puts the switch back: status after the seek to 0 %s, after the "
			"live run %s (path %s; want ['on'], held after the '1' cell), after the second seek to 0 %s (want ['off'] for "
			"the seeks); restore lines between the live run and the second seek's status %s (want '... on -> off ...'); "
			"restore lines in the game %d; checkpoint mismatch lines %s" % (zero, ran, "ticks=%s status=%s horizon_tick=%s"
			% (end[-1][0], end[-1][2], end[-1][4]) if end else "missing", zero2, back or "none", len(restores),
			mismatch[:2] or "none")))
	if not want_sc:
		return checks
	typed, sc_inside = statuses(log, "gb sc typed"), statuses(log, "gb sc opened end")
	sc_closed = statuses(log, "gb sc closed")
	saved = "[tas_test] gb sc saved" in log
	env = start_env_of(sc_path)
	has_on = bool(env) and re.search(r"(^| )%s=on( |$)" % CVAR, env) is not None
	ok = saved and (typed or [None])[-1] == "on" and sc_inside == ["on"] and has_on
	checks.append((ok, "ghost_bullets sc the Save stores the switch: status typed in the menu %s, in the session %s (want "
		"'on'); Save reached %s; the project's start_env %s (want %s=on); status after the close %s (not judged)" % (typed,
		sc_inside, saved, env[-80:] if env else ("missing" if env is None else "empty"), CVAR, sc_closed)))
	if not has_on:
		checks.append((False, "ghost_bullets sc true run not played: the project holds no %s=on" % CVAR))
		return checks

	# 2. The true run with the switch 0: the level script autostarts and the start check names the switch.
	config = dict(ED_CONFIG)
	config["tas_replayer_level_scripts"] = "1"
	h.install_test(NAME, true_run_text())
	h.write_config(config, NAME)
	result = h.run_game(SC_TIMEOUT_S)
	keep_log(h, "sc", result)
	log = result.log_lines
	started = "[tas_test] gb sct started" in log
	checks.append(game_complete(h, "sc true run", result, [] if started else ["the level script did not start"]))
	for line in log:
		if "start check" in line or SC_ENV.search(line) or line.startswith("[tas_replayer] autostart"):
			h.note("ghost_bullets sc: " + line[:220])
	menu = statuses(log, "gb sct menu")
	envs = [l for l in log if SC_ENV.search(l)]
	ok = menu == ["off"] and any(l.endswith(SC_WANT) for l in envs)
	checks.append((ok, "ghost_bullets sc the true run's start check names the switch: status in the menu %s (want ['off']); "
		"env lines %s (want '%s')" % (menu, [l[-120:] for l in envs] or "none", SC_WANT)))
	return checks


def run(h, options):
	steps = [s.strip() for s in os.environ.get("GB_STEPS", ",".join(STEPS)).split(",") if s.strip()]
	unknown = [s for s in steps if s not in STEPS]
	if unknown or not steps:
		return [(False, "ghost_bullets: unknown GB_STEPS %s (known %s)" % (unknown or steps, STEPS))]
	tries = env_int("GB_TRIES", 3)
	secs, walk, stand = env_int("GB_SECS", 3), env_int("GB_WALK", 500), env_int("GB_STAND", 3000)
	if tries < 1 or secs < 1 or walk < 100 or stand < 500:
		return [(False, "ghost_bullets: GB_TRIES >= 1, GB_SECS >= 1, GB_WALK >= 100 and GB_STAND >= 500 needed")]
	try:
		h.install_user_save(USER_SAVE, KEY)
	except FileNotFoundError as error:
		return [(False, "ghost_bullets: %s" % error)]
	h.hide_level_scripts(LEVEL)
	h.note("ghost_bullets steps %s, tries %d, sections %d, walk %d, stand %d" % (steps, tries, secs, walk, stand))
	checks = []
	if "g0" in steps:
		checks += g0_step(h, tries, secs, walk, stand)
	g1 = None
	if any(s in steps for s in ("g1", "g1r", "n1")):
		g1_checks, g1 = g1_step(h, tries, secs, walk, stand)
		checks += g1_checks
	for name, ghost, nohit in (("g1r", "1", "0"), ("n1", "0", "1")):
		if name not in steps:
			continue
		if g1 is None:
			checks.append((False, "ghost_bullets %s not compared: no accepted g1 game" % name))
			continue
		ev, reasons = g_game(h, name, ghost, nohit, secs, walk, stand)
		if reasons:
			checks.append((False, "ghost_bullets %s incomplete: %s; %s" % (name, "; ".join(reasons), summary(ev))))
			continue
		if name == "n1":
			ghost_lines = counts(ev)[2]
			checks.append(compare_step(name, ev, g1, ghost_lines == 0, ", ghost lines %d (want 0, switch 0)" % ghost_lines))
		else:
			checks.append(compare_step(name, ev, g1))
	if "gx" in steps:
		checks += gx_step(h, walk, stand)
	if "ed" in steps or "sc" in steps:
		checks += editor_steps(h, "ed" in steps, "sc" in steps)
	return checks
