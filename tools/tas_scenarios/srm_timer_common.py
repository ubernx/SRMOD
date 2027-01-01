"""The parser and the checks of the srm_timer scenarios (plan 2026-11-19-srm-timer-sync, 5.3).

A helper module (no NAME, no run): srm_timer_lockstep and srm_timer_human load it with
h.scenario_helper("srm_timer_common"), and tools/test_srm_timer_common.py imports it. It does
not import the harness: everything here works on log lines and returns values.

The log lines it reads (plan 3.4), each value an integer except tag, level and why:

	[srm_timer] dump tag=<tag> frame=<n> tick=<n> lockstep=<0|1> adv=<0|1> level=<name> ... spd_old_calls=<n>
	[srm_timer] begin frame=<n> tick=<n> igt_paused=<0|1> why=<load_screen|level_ready|unpause|manual>
	[srm_timer] load_gap frame=<n> tick=<n> lockstep=<0|1> running=<0|1> gate=<0|1> wall_us=<n>
	[srm_timer] split frame=<n> tick=<n> n=<count> igt_us=<n>
	[srm_timer] pri_exit_hold on=<0|1> why=<box|level_new|quick_load|unloaded|level> frame=<n> tick=<n> igt_us=<n> [x_mm=<n> y_mm=<n> z_mm=<n>]
	[tas_replayer] autostart (early) at tick <n> step <n>

parse_log() turns them into an ordered list of events (dicts with "kind", "index" and the
fields). Events are attributed to loads by their order: every load prints one load_gap line
(the first timer frame after the load), the script dumps s0, s100, s500, s600 and s802 follow it, and
"the dump before the load" is the last dump line before that load_gap line. Each load is looked
for in a window between two dumps of the test file (LOCKSTEP_LOADS), so one missing line costs
the checks of its own load and nothing else.

lockstep_checks() and human_checks() return (checks, notes): checks a list of (ok, text), the
rules of the plan, notes a list of texts the scenario prints as NOTE lines (the measured
numbers and the predicted values, which never fail a run). A missing dump or field is a failed
check with a text that names it, never an exception.

The five before/after fields (old_*, spd_old_*) are removed by a later build (plan T8). When no
dump carries old_igt_us, the parts of the checks that read them are skipped and one note says
"before/after fields absent".
"""
import os
import re

PREFIX = "[srm_timer] "
KINDS = ("dump", "begin", "load_gap", "split", "pri_exit_hold")
HUD_FIELDS = ("igt_hud", "map_hud", "rta_hud", "ref1_hud")	# what the timer panel shows, "M:SS.fff" ("-": no reference)
TEXT_FIELDS = frozenset(("tag", "level", "why") + HUD_FIELDS)
OLD_FIELDS = ("old_rta_us", "old_igt_us", "spd_old_us", "spd_old_dist_um", "spd_old_calls")
AUTOSTART = re.compile(r"\[tas_replayer\] autostart( \(early\))? at tick (\d+) step (\d+)")
NO_MATCH = "[tas_replayer] no level scripts matched"

SCRIPT_TAGS = ("s0", "s100", "s500", "s600", "s802")
TICK_MS = 10						# the default lockstep tick (tas_lockstep 0 or 1)
PREDICTED_TICK_STEPS = (100, 400, 100, 202)	# the script's waits between its five dumps
FULL_LOAD_MIN_US = 300000			# L4: a full load lasts longer than this
OLD_EXCESS_FRAMES = 28				# S1: frames after a load under the loading picture
ABSENT_NOTE = "before/after fields absent"

# The loads of the lockstep test file: (name, dump that opens the window, dump that closes it,
# kind). "full": a load from the main menu or to another level; "same": a same-level load.
LOCKSTEP_LOADS = (
	("load1", "menu", "after1", "full"),
	("load2", "legacy1", "after2", "same"),
	("load3", "after2", "after3", "same"),
)
OTHER_LOADS = (
	("load4", "after3", "after4", "full"),
	("load5", "after4", "after5", "full"),
)
LAST_LOAD = ("last", "menu2", "unlock", "full")
PACED = {"load1": "paced", "load2": "paced", "load3": "unpaced", "load4": "paced", "load5": "paced"}
HUMAN_DUMPS = ("h0", "h1", "h2")
PAUSE_DUMPS = ("p0", "p1", "p2")
H6_DUMPS = ("h6a", "h6b")


# ---------------------------------------------------------------------------------------------
# Parsing.

def parse_line(line):
	"""The event of one log line, or None when the line is none of ours."""
	at = line.find(PREFIX)
	if at >= 0:
		words = line[at + len(PREFIX):].split()
		if not words or words[0] not in KINDS:
			return None
		event = {"kind": words[0]}
		for word in words[1:]:
			key, sep, value = word.partition("=")
			if not sep:
				continue
			if key in TEXT_FIELDS:
				event[key] = value
			else:
				try:
					event[key] = int(value)
				except ValueError:
					event[key] = None		# unreadable: a check that needs it fails and names it
		return event
	match = AUTOSTART.search(line)
	if match:
		return {"kind": "autostart", "early": bool(match.group(1)), "tick": int(match.group(2)),
			"step": int(match.group(3))}
	if NO_MATCH in line:
		return {"kind": "nomatch"}
	return None


def parse_log(lines):
	"""The ordered events of a log: a text or a list of lines."""
	if isinstance(lines, str):
		lines = lines.replace("\r\n", "\n").split("\n")
	events = []
	for line in lines:
		event = parse_line(line)
		if event is not None:
			event["index"] = len(events)
			event["line"] = line.strip()
			events.append(event)
	return events


def has_old(events):
	"""True when a dump carries the before/after fields."""
	return any(e["kind"] == "dump" and "old_igt_us" in e for e in events)


# ---------------------------------------------------------------------------------------------
# Finding events.

class Missing(Exception):
	"""A line or a field a check needs is not in the log."""


def label(event):
	if event is None:
		return "(missing)"
	if event["kind"] == "dump":
		return "dump %s" % event.get("tag", "?")
	return "%s line frame=%s" % (event["kind"], event.get("frame", "?"))


def field(event, key, what=None):
	"""The integer field of an event; Missing when the event or the field is not there."""
	if event is None:
		raise Missing("no %s in the log" % (what or "line"))
	value = event.get(key)
	if not isinstance(value, int) or isinstance(value, bool):
		raise Missing("%s has no readable %s" % (label(event), key))
	return value


def need(event, what):
	if event is None:
		raise Missing("no %s in the log" % what)
	return event


def first(events, kind, tag=None, start=0, end=None):
	"""The first event of a kind (and tag) in events[start:end], or None."""
	for event in events[start:len(events) if end is None else end]:
		if event["kind"] == kind and (tag is None or event.get("tag") == tag):
			return event
	return None


def last(events, kind, start=0, end=None):
	"""The last event of a kind in events[start:end], or None."""
	found = None
	for event in events[start:len(events) if end is None else end]:
		if event["kind"] == kind:
			found = event
	return found


def every(events, kind, start=0, end=None):
	return [e for e in events[start:len(events) if end is None else end] if e["kind"] == kind]


def run_check(text, function):
	"""(ok, text) of a check function that returns (ok, detail); Missing becomes a failed check."""
	try:
		ok, detail = function()
	except Missing as missing:
		return False, "%s: %s" % (text, missing)
	return ok, "%s%s" % (text, ": " + detail if detail else "")


def prediction(text, measured, predicted):
	"""A NOTE text for a predicted value: never a failure."""
	return "%s: measured %s, predicted %s: prediction %s" % (text, measured, predicted,
		"ok" if measured == predicted else "DIFFERS")


def problem_check(name, problem):
	"""(ok, text) of the harness's run_problem() text."""
	return (not problem, "%s: the run has no problem" % name if not problem
		else "%s: the run has a problem: %s" % (name, problem))


# ---------------------------------------------------------------------------------------------
# Loads.

def resolve_load(events, name, start_tag, end_tag, kind):
	"""The events of one load of the test file, as a dict.

	The window runs from the dump start_tag to the dump end_tag (or, when that is missing, to
	the second load_gap line after the start). Its load is the last load_gap line in the window;
	"before" is the last dump before that line; the script dumps are the first s0 after the load
	and then each tag after the one before it.
	"""
	load = {"name": name, "kind": kind, "start": None, "end": None, "gap": None, "before": None,
		"scripts": {}, "splits": [], "begins": [], "autostarts": [], "start_tag": start_tag, "end_tag": end_tag}
	opening = first(events, "dump", start_tag)
	if opening is None:
		return load
	start = opening["index"]
	closing = first(events, "dump", end_tag, start + 1)
	if closing is not None:
		end = closing["index"]
	else:
		gaps = every(events, "load_gap", start + 1)
		end = gaps[1]["index"] if len(gaps) > 1 else len(events)
	load["start"], load["end"] = start, end
	load["autostarts"] = every(events, "autostart", start, end)
	gap = last(events, "load_gap", start, end)
	load["gap"] = gap
	if gap is None:
		return load
	load["before"] = last(events, "dump", 0, gap["index"])
	load["begins"] = every(events, "begin", start, end)
	position = gap["index"] + 1
	for tag in SCRIPT_TAGS:
		dump = first(events, "dump", tag, position, end)
		if dump is None:
			break
		load["scripts"][tag] = dump
		position = dump["index"] + 1
	load["splits"] = every(events, "split", gap["index"], end)
	return load


def script_dumps(load):
	"""The four script dumps of a load in order; Missing when one is not there."""
	dumps = []
	for tag in SCRIPT_TAGS:
		dump = load["scripts"].get(tag)
		if dump is None:
			raise Missing("no script dump %s after the load_gap line of %s" % (tag, load["name"]))
		dumps.append(dump)
	return dumps


def load_gap(load):
	if load["start"] is None:
		raise Missing("no dump %s (the start of %s's window)" % (load["start_tag"], load["name"]))
	return need(load["gap"], "load_gap line for %s (between dumps %s and %s)" % (load["name"], load["start_tag"], load["end_tag"]))


def delta(a, b, key):
	return field(b, key) - field(a, key)


# ---------------------------------------------------------------------------------------------
# The lockstep checks (L1 to L10, S1).

def check_autostart(load):
	def run():
		load_gap(load)
		found = load["autostarts"]
		good = [a for a in found if a["early"] and a["tick"] == 2 and a["step"] == 1]
		lines = "; ".join(a["line"] for a in found) or "none"
		return len(found) == 1 and len(good) == 1, "found %s" % lines
	return run_check("L1 %s: one 'autostart (early) at tick 2 step 1'" % load["name"], run)


def check_no_autostart_after(events, tag):
	def run():
		opening = need(first(events, "dump", tag), "dump %s" % tag)
		found = every(events, "autostart", opening["index"])
		return not found, "found %s" % ("; ".join(a["line"] for a in found) or "none")
	return run_check("L1 last load: no autostart line after dump %s" % tag, run)


def check_ticks_exact(load):
	"""L2: between the script dumps IGT's tick part grows by 10 ms per tick and its wall part not at all; RTA is raw wall time: its tick part stays 0 and its wall part grows."""
	def run():
		dumps = script_dumps(load)
		wrong, steps = [], []
		for a, b in zip(dumps, dumps[1:]):
			ticks = delta(a, b, "tick")
			steps.append(ticks)
			if delta(a, b, "igt_tick_ms") != TICK_MS * ticks:
				wrong.append("igt_tick_ms %s->%s +%d for %d ticks" % (a["tag"], b["tag"], delta(a, b, "igt_tick_ms"), ticks))
			for key in ("igt_wall_us", "rta_tick_ms"):
				if delta(a, b, key) != 0:
					wrong.append("%s %s->%s +%d" % (key, a["tag"], b["tag"], delta(a, b, key)))
			if delta(a, b, "rta_wall_us") <= 0:
				wrong.append("rta_wall_us %s->%s +%d" % (a["tag"], b["tag"], delta(a, b, "rta_wall_us")))
		return not wrong, "; ".join(wrong) if wrong else "tick differences %s" % ", ".join(map(str, steps))
	return run_check("L2 %s (%s): igt_tick_ms grows 10 per tick, igt_wall_us and rta_tick_ms unchanged, rta_wall_us grows, s0 to s802"
		% (load["name"], PACED.get(load["name"], "")), run)


def tick_steps_note(load):
	try:
		dumps = script_dumps(load)
		steps = tuple(delta(a, b, "tick") for a, b in zip(dumps, dumps[1:]))
	except Missing as missing:
		return "L2 %s tick differences: not measured (%s)" % (load["name"], missing)
	return prediction("L2 %s tick differences s0->s100->s500->s600" % load["name"],
		", ".join(map(str, steps)), ", ".join(map(str, PREDICTED_TICK_STEPS)))


def check_menu_armed(events):
	def run():
		menu = need(first(events, "dump", "menu"), "dump menu")
		running, armed = field(menu, "running"), field(menu, "armed")
		return running == 0 and armed == 1, "running=%d armed=%d" % (running, armed)
	return run_check("L3 dump menu: running=0 armed=1", run)


def begin_on_gap(load):
	gap = load_gap(load)
	frame = field(gap, "frame")
	begins = [b for b in load["begins"] if b.get("why") == "level_ready" and b.get("frame") == frame]
	others = ", ".join("frame=%s why=%s" % (b.get("frame"), b.get("why")) for b in load["begins"]) or "none"
	return bool(begins), "load_gap frame=%d, begin lines: %s" % (frame, others)


def check_begin_on_gap(load, rule):
	return run_check("%s %s: begin why=level_ready on the load_gap frame" % (rule, load["name"]), lambda: begin_on_gap(load))


def check_absolute_start(load):
	def run():
		gap = load_gap(load)
		s0 = need(load["scripts"].get("s0"), "script dump s0 after the load_gap line of %s" % load["name"])
		want = (("tick", 2), ("igt_tick_ms", TICK_MS), ("igt_wall_us", 0), ("igt_us", 1000 * TICK_MS),
			("rta_tick_ms", 0))
		wrong = ["%s=%d (want %d)" % (key, field(s0, key), value) for key, value in want if field(s0, key) != value]
		if field(s0, "rta_wall_us") < field(gap, "wall_us"):
			wrong.append("rta_wall_us=%d (want >= W=%d)" % (field(s0, "rta_wall_us"), field(gap, "wall_us")))
		return not wrong, "; ".join(wrong) if wrong else "rta_wall_us=%d >= W=%d" % (field(s0, "rta_wall_us"), field(gap, "wall_us"))
	return run_check("L3 %s s0: tick=2 igt_tick_ms=10 igt_wall_us=0 igt_us=10000 rta_tick_ms=0 rta_wall_us>=W"
		% load["name"], run)


def check_full_load(load, old):
	"""L4 for a full load: the load ran in lockstep with the gate open, and IGT did not take it."""
	def run():
		gap = load_gap(load)
		before = need(load["before"], "dump before the load_gap line of %s" % load["name"])
		s0 = need(load["scripts"].get("s0"), "script dump s0 after the load_gap line of %s" % load["name"])
		w, gate, lockstep = field(gap, "wall_us"), field(gap, "gate"), field(gap, "lockstep")
		wrong = []
		if gate != 1:
			wrong.append("gate=%d" % gate)
		if lockstep != 1:
			wrong.append("lockstep=%d" % lockstep)
		if w <= FULL_LOAD_MIN_US:
			wrong.append("W=%d not above %d" % (w, FULL_LOAD_MIN_US))
		growth = delta(before, s0, "igt_us")
		if growth >= w:
			wrong.append("igt_us grew by %d from %s to s0, not less than W=%d" % (growth, before["tag"], w))
		text = "W=%d, igt_us +%d from %s to s0" % (w, growth, before["tag"])
		if old:
			gap_growth = (field(s0, "old_igt_us") - field(s0, "igt_us")) - (field(before, "old_igt_us") - field(before, "igt_us"))
			text += ", old_igt_us-igt_us +%d" % gap_growth
			if gap_growth < w - 1000 * TICK_MS:
				wrong.append("old_igt_us-igt_us grew by %d, less than W-10000=%d" % (gap_growth, w - 1000 * TICK_MS))
		return not wrong, "; ".join(wrong) + " (" + text + ")" if wrong else text
	return run_check("L4 %s (full load): load_gap gate=1 lockstep=1 W>%d, the load is not in IGT"
		% (load["name"], FULL_LOAD_MIN_US), run)


def check_same_load(load):
	"""L4 for a same-level load (the control): the gate is closed and IGT takes one tick to s0."""
	def run():
		gap = load_gap(load)
		before = need(load["before"], "dump before the load_gap line of %s" % load["name"])
		s0 = need(load["scripts"].get("s0"), "script dump s0 after the load_gap line of %s" % load["name"])
		gate, ticks = field(gap, "gate"), delta(before, s0, "igt_tick_ms")
		return gate == 0 and ticks == TICK_MS, "gate=%d, igt_tick_ms +%d from %s to s0" % (gate, ticks, before["tag"])
	return run_check("L4 %s (same level): load_gap gate=0, igt_tick_ms +10 from the dump before to s0" % load["name"], run)


def same_load_note(load, old):
	try:
		before, s0 = need(load["before"], "dump before the load"), need(load["scripts"].get("s0"), "dump s0")
		text = "L4 %s (same level) %s->s0: igt_us +%d" % (load["name"], before["tag"], delta(before, s0, "igt_us"))
		if old:
			text += ", old_igt_us +%d" % delta(before, s0, "old_igt_us")
		return text
	except Missing as missing:
		return "L4 %s (same level): not measured (%s)" % (load["name"], missing)


def check_split(load):
	"""L5: the split is taken on the tick of s500, and Map restarts there."""
	def run():
		dumps = script_dumps(load)
		s100, s500, s600 = dumps[1], dumps[2], dumps[3]
		splits = [s for s in load["splits"] if s100["index"] < s["index"] < s600["index"]]
		split = need(splits[-1] if splits else None, "split line between s100 and s600 of %s" % load["name"])
		wrong = []
		if field(split, "igt_us") != field(s500, "igt_us"):
			wrong.append("split igt_us=%d, s500 igt_us=%d" % (field(split, "igt_us"), field(s500, "igt_us")))
		if field(s500, "map_us") != 0:
			wrong.append("s500 map_us=%d" % field(s500, "map_us"))
		if field(s600, "map_us") != 1000000:
			wrong.append("s600 map_us=%d" % field(s600, "map_us"))
		return not wrong, "; ".join(wrong) if wrong else "split igt_us=%d" % field(split, "igt_us")
	return run_check("L5 %s: split igt_us == s500 igt_us, map_us 0 at s500 and 1000000 at s600" % load["name"], run)


def check_leaving_lockstep(events, old):
	"""L6: from after1 to legacy1 the game plays outside lockstep: wall time only."""
	def run():
		a = need(first(events, "dump", "after1"), "dump after1")
		b = need(first(events, "dump", "legacy1", a["index"] + 1), "dump legacy1 after after1")
		wrong = []
		for dump in (a, b):
			if field(dump, "lockstep") != 0:
				wrong.append("%s lockstep=%d" % (dump["tag"], field(dump, "lockstep")))
		ticks, wall = delta(a, b, "igt_tick_ms"), delta(a, b, "igt_wall_us")
		if ticks != 0:
			wrong.append("igt_tick_ms +%d" % ticks)
		if wall <= 0:
			wrong.append("igt_wall_us +%d" % wall)
		text = "igt_wall_us +%d" % wall
		if old:
			grown = delta(a, b, "old_igt_us")
			text += ", old_igt_us +%d" % grown
			# Both sums add the same wall deltas, but at the engine's 24-bit FPU precision and at different
			# magnitudes (old_igt_us also holds the lockstep frames' wall time), so every add may round
			# differently: up to 1 us per frame between the two dumps.
			if abs(grown - wall) > max(2, delta(a, b, "frame")):
				wrong.append("old_igt_us +%d against igt_wall_us +%d" % (grown, wall))
		return not wrong, "; ".join(wrong) + " (" + text + ")" if wrong else text
	return run_check("L6 after1->legacy1: lockstep=0, igt_tick_ms unchanged, igt_wall_us grows"
		+ (", old_igt_us grows the same within 1 us per frame" if old else ""), run)


def check_exact_600(load):
	"""L7 rule: the 600 ticks from s0 to s600 are exactly 6 s of IGT, to the microsecond."""
	def run():
		dumps = script_dumps(load)
		growth = delta(dumps[0], dumps[3], "igt_us")
		return growth == 600 * 1000 * TICK_MS, "igt_us +%d" % growth
	return run_check("L7 %s (%s): igt_us grows exactly 6000000 from s0 to s600" % (load["name"], PACED.get(load["name"], "")), run)


def hud_text(ms):
	"""The timer panel's "M:SS.fff" of whole milliseconds."""
	return "%d:%02d.%03d" % (ms // 60000, ms % 60000 // 1000, ms % 1000)


def text_field(event, key):
	value = event.get(key)
	if not isinstance(value, str):
		raise Missing("%s has no %s" % (label(event), key))
	return value


def hud_checks(events, loads):
	"""L10: what the timer panel shows. In a run without wall time in IGT (load 1) igt_hud is the
	text of igt_tick_ms and map_hud the text of Map in whole ms at every script dump; for the other
	runs a note with igt_hud beside igt_us at s600. A missing hud field fails the check."""
	checks, notes, exact = [], [], []
	for load in loads:
		dumps = [load["scripts"].get(tag) for tag in SCRIPT_TAGS]
		present = [d for d in dumps if d is not None]
		if present and all(d.get("igt_wall_us") == 0 for d in present):
			exact.append(load)
		elif load["scripts"].get("s600") is not None:
			d = load["scripts"]["s600"]
			notes.append("L10 %s s600: igt_hud=%s igt_us=%s" % (load["name"], d.get("igt_hud"), d.get("igt_us")))
		else:
			notes.append("L10 %s s600: no dump" % load["name"])
	for load in exact:
		def run(load=load):
			wrong = []
			for d in script_dumps(load):
				igt_hud, map_hud = text_field(d, "igt_hud"), text_field(d, "map_hud")
				want_igt, want_map = hud_text(field(d, "igt_tick_ms")), hud_text((field(d, "map_us") + 500) // 1000)
				if igt_hud != want_igt:
					wrong.append("%s igt_hud=%s, igt_tick_ms gives %s" % (d["tag"], igt_hud, want_igt))
				if map_hud != want_map:
					wrong.append("%s map_hud=%s, map_us gives %s" % (d["tag"], map_hud, want_map))
			return not wrong, "; ".join(wrong) if wrong else ", ".join(
				"%s %s/%s" % (d["tag"], d["igt_hud"], d["map_hud"]) for d in script_dumps(load))
		checks.append(run_check("L10 %s: what the HUD shows: igt_hud is igt_tick_ms and map_hud is Map in whole ms at every script dump"
			% load["name"], run))
	if not exact:
		checks.append((False, "L10 what the HUD shows: no script run with igt_wall_us 0 at every script dump"))
	return checks, notes


def reproduction_note(load):
	"""L7: the growth over the 600 ticks from s0 to s600, old and new."""
	try:
		dumps = script_dumps(load)
		s0, s600 = dumps[0], dumps[3]
		return "L7 %s (%s) s0->s600 (%d ticks): old_igt_us +%d, igt_us +%d (new: 6000000 expected)" % (
			load["name"], PACED.get(load["name"], ""), delta(s0, s600, "tick"), delta(s0, s600, "old_igt_us"),
			delta(s0, s600, "igt_us"))
	except Missing as missing:
		return "L7 %s: not measured (%s)" % (load["name"], missing)


def check_last_load(events, load, old):
	"""L8: the user's situation, replayer on and no program: the load is not in IGT after the unlock."""
	checks, notes = [], []

	def gap_run():
		gap = load_gap(load)
		gate, lockstep = field(gap, "gate"), field(gap, "lockstep")
		begun, begin_text = begin_on_gap(load)
		ok = gate == 1 and lockstep == 1 and begun
		return ok, "gate=%d lockstep=%d, %s" % (gate, lockstep, begin_text)
	checks.append(run_check("L8 last load: load_gap gate=1 lockstep=1, begin why=level_ready on its frame", gap_run))

	def unlock_run():
		gap = load_gap(load)
		w = field(gap, "wall_us")
		unlock = need(first(events, "dump", "unlock", load["start"]), "dump unlock after menu2")
		lockstep, ticks = field(unlock, "lockstep"), field(unlock, "igt_tick_ms")
		wrong = []
		if lockstep != 0:
			wrong.append("lockstep=%d" % lockstep)
		if ticks < 2 * TICK_MS:
			wrong.append("igt_tick_ms=%d below 20" % ticks)
		if old:
			old_igt, igt = field(unlock, "old_igt_us"), field(unlock, "igt_us")
			if old_igt < w:
				wrong.append("old_igt_us=%d below W=%d" % (old_igt, w))
			if old_igt - igt < w - 1000 * ticks:
				wrong.append("old_igt_us-igt_us=%d below W-1000*igt_tick_ms=%d" % (old_igt - igt, w - 1000 * ticks))
		text = "W=%d igt_tick_ms=%d" % (w, ticks)
		return not wrong, "; ".join(wrong) + " (" + text + ")" if wrong else text
	checks.append(run_check("L8 dump unlock: lockstep=0, igt_tick_ms>=20"
		+ (", old_igt_us>=W, old_igt_us-igt_us>=W-1000*igt_tick_ms" if old else ""), unlock_run))

	try:
		gap = load_gap(load)
		unlock = need(first(events, "dump", "unlock", load["start"]), "dump unlock after menu2")
		text = "L8 unlock: W=%d igt_us=%d igt_tick_ms=%d" % (field(gap, "wall_us"), field(unlock, "igt_us"),
			field(unlock, "igt_tick_ms"))
		if old:
			text += " old_igt_us=%d" % field(unlock, "old_igt_us")
		notes.append(text)
		notes.append(prediction("L8 unlock igt_tick_ms", field(unlock, "igt_tick_ms"), 2 * TICK_MS))
	except Missing as missing:
		notes.append("L8 unlock: not measured (%s)" % missing)
	return checks, notes


def check_pause(events):
	"""L9: a pause in lockstep: no tick, no IGT, RTA gets the wall time."""
	def run():
		p0 = need(first(events, "dump", "p0"), "dump p0")
		p1 = need(first(events, "dump", "p1", p0["index"] + 1), "dump p1 after p0")
		p2 = need(first(events, "dump", "p2", p1["index"] + 1), "dump p2 after p1")
		wrong = []
		for dump in (p1, p2):
			if field(dump, "lockstep") != 1 or field(dump, "adv") != 0:
				wrong.append("%s lockstep=%d adv=%d" % (dump["tag"], field(dump, "lockstep"), field(dump, "adv")))
		igt, wall = delta(p1, p2, "igt_us"), delta(p1, p2, "rta_wall_us")
		if igt != 0:
			wrong.append("igt_us +%d" % igt)
		if wall <= 0:
			wrong.append("rta_wall_us +%d" % wall)
		return not wrong, "; ".join(wrong) if wrong else "igt_us +0, rta_wall_us +%d" % wall
	return run_check("L9 pause in lockstep: p1, p2 lockstep=1 adv=0, igt_us unchanged, rta_wall_us grows", run)


def check_speedometer(load):
	"""S1: one speedometer update per tick between the script dumps."""
	def run():
		dumps = script_dumps(load)
		wrong = []
		for a, b in zip(dumps, dumps[1:]):
			ticks, calls = delta(a, b, "tick"), delta(a, b, "spd_calls")
			if calls != ticks:
				wrong.append("%s->%s spd_calls +%d for %d ticks" % (a["tag"], b["tag"], calls, ticks))
		return not wrong, "; ".join(wrong)
	return run_check("S1 %s: spd_calls grows by the tick difference between script dumps" % load["name"], run)


def check_speedometer_time(load):
	"""S1: the speedometer's time is exactly one tick per tick after the first, to the microsecond."""
	def run():
		wrong = []
		for d in script_dumps(load):
			tick, spd_us = field(d, "tick"), field(d, "spd_us")
			if spd_us != 1000 * TICK_MS * (tick - 1):
				wrong.append("%s spd_us=%d, 10000*(tick-1)=%d" % (d["tag"], spd_us, 1000 * TICK_MS * (tick - 1)))
		return not wrong, "; ".join(wrong)
	return run_check("S1 %s: spd_us == 10000*(tick-1) at every script dump" % load["name"], run)


def speedometer_notes(load, old):
	notes = []
	for tag in SCRIPT_TAGS:
		dump = load["scripts"].get(tag)
		if dump is None:
			notes.append("S1 %s %s: no dump" % (load["name"], tag))
			continue
		try:
			tick, calls, spd_us = field(dump, "tick"), field(dump, "spd_calls"), field(dump, "spd_us")
			parts = ["S1 %s %s: tick=%d spd_calls=%d spd_us=%d" % (load["name"], tag, tick, calls, spd_us)]
			parts.append("spd_calls=tick-1 prediction %s" % ("ok" if calls == tick - 1 else "DIFFERS"))
			if old:
				excess = field(dump, "spd_old_calls") - calls
				predicted = 2 * min(tick - 1, OLD_EXCESS_FRAMES)
				parts.append("spd_old_calls=%d excess %d, predicted %d: prediction %s" % (field(dump, "spd_old_calls"), excess,
					predicted, "ok" if excess == predicted else "DIFFERS"))
			notes.append(", ".join(parts))
		except Missing as missing:
			notes.append("S1 %s %s: not measured (%s)" % (load["name"], tag, missing))
	return notes


def gap_notes(events, loads):
	"""W of every load_gap line, named by the load it belongs to."""
	names = dict((load["gap"]["index"], load["name"]) for load in loads if load.get("gap") is not None)
	notes = []
	for gap in every(events, "load_gap"):
		notes.append("W %s: load_gap frame=%s tick=%s lockstep=%s running=%s gate=%s wall_us=%s" % (
			names.get(gap["index"], "(no load of the test)"), gap.get("frame"), gap.get("tick"), gap.get("lockstep"),
			gap.get("running"), gap.get("gate"), gap.get("wall_us")))
	if not notes:
		notes.append("W: no load_gap line in the log")
	return notes


def other_level(events, loads):
	"""(True, text) when load4 reached another level than load1, else (False, why)."""
	def level_of(load):
		for dump in (load["scripts"].get("s0"), first(events, "dump", load["end_tag"])):
			if dump is not None and dump.get("level") not in (None, "", "-"):
				return dump["level"]
		return None
	a, b = level_of(loads[0]), level_of(loads[3])
	if a is None or b is None:
		return False, "the level of load1 (%s) or of load4 (%s) is not in the log" % (a, b)
	if a == b:
		return False, "tas_test_other is on the same level as tas_test_srm (%s)" % a
	return True, "load1 on %s, load4 on %s" % (a, b)


def lockstep_checks(events, other_installed, pause_included, ref1=(None, "no timer.ltx given")):
	"""The checks and notes of srm_timer_lockstep for the parsed log of its run."""
	checks, notes = [], []
	old = has_old(events)
	if not old:
		notes.append(ABSENT_NOTE)
	loads = [resolve_load(events, *spec) for spec in LOCKSTEP_LOADS]
	if other_installed:
		loads += [resolve_load(events, *spec) for spec in OTHER_LOADS]
	last_load = resolve_load(events, *LAST_LOAD)

	for load in loads:
		checks.append(check_autostart(load))
	checks.append(check_no_autostart_after(events, "menu2"))
	for load in loads:
		checks.append(check_ticks_exact(load))
		notes.append(tick_steps_note(load))
	checks.append(check_menu_armed(events))
	checks.append(check_begin_on_gap(loads[0], "L3"))
	checks.append(check_absolute_start(loads[0]))
	checks.append(check_full_load(loads[0], old))
	for load in loads[1:3]:
		checks.append(check_same_load(load))
		notes.append(same_load_note(load, old))
	if other_installed:
		is_other, why = other_level(events, loads)
		if is_other:
			notes.append("other-level block: " + why)
			for load in loads[3:5]:
				checks.append(check_full_load(load, old))
		else:
			notes.append("other-level checks not run: " + why)
	else:
		notes.append("other-level checks not run: no save on another level")
	for load in loads:
		checks.append(check_split(load))
	checks.append(check_leaving_lockstep(events, old))
	for load in loads[1:3]:
		checks.append(check_exact_600(load))
	if old:
		for load in loads[1:3]:
			notes.append(reproduction_note(load))
	more_checks, more_notes = hud_checks(events, loads)
	checks += more_checks
	notes += more_notes
	more_checks, more_notes = reference_checks(loads[0], ref1)
	checks += more_checks
	notes += more_notes
	more_checks, more_notes = check_last_load(events, last_load, old)
	checks += more_checks
	notes += more_notes
	if pause_included:
		checks.append(check_pause(events))
	else:
		notes.append("L9 not run (SRM_TIMER_NO_PAUSE_CHECK=1)")
	for load in loads:
		checks.append(check_speedometer(load))
		checks.append(check_speedometer_time(load))
		notes += speedometer_notes(load, old)
	notes += gap_notes(events, loads + [last_load])
	return checks, notes


# ---------------------------------------------------------------------------------------------
# The human checks (H1 to H4, H6, S2).

def human_points(events):
	"""{h0, h1, h2: dump or None, "A", "B": load_gap or None}: load A before h0, load B between h1 and h2."""
	points = {}
	position = 0
	for tag in HUMAN_DUMPS:
		dump = first(events, "dump", tag, position)
		points[tag] = dump
		if dump is not None:
			position = dump["index"] + 1
	h0, h1, h2 = points["h0"], points["h1"], points["h2"]
	points["A"] = last(events, "load_gap", 0, h0["index"]) if h0 is not None else None
	points["B"] = last(events, "load_gap", h1["index"] + 1, h2["index"]) if h1 is not None and h2 is not None else None
	return points


def igt_shift(events, dump):
	"""What the old accounting put into IGT and the new one did not, up to a dump: the W of every
	load_gap line with gate=1 and running=1 since the last begin line before it."""
	shift = 0
	for event in events[:dump["index"]]:
		if event["kind"] == "begin":
			shift = 0
		elif event["kind"] == "load_gap" and event.get("gate") == 1 and event.get("running") == 1:
			shift += field(event, "wall_us")
	return shift


def human_checks(events, h6_included, ref1=(None, "no timer.ltx given")):
	"""The checks and notes of srm_timer_human for the parsed log of its run."""
	checks, notes = [], []
	old = has_old(events)
	if not old:
		notes.append(ABSENT_NOTE)
	points = human_points(events)
	dumps = every(events, "dump")

	def h1_run():
		for tag in HUMAN_DUMPS:
			need(points[tag], "dump %s" % tag)
		wrong = ["%s %s=%d" % (d.get("tag"), key, field(d, key)) for d in dumps
			for key in ("lockstep", "igt_tick_ms", "rta_tick_ms") if field(d, key) != 0]
		return not wrong, "; ".join(wrong) if wrong else "%d dumps" % len(dumps)
	checks.append(run_check("H1 every dump: lockstep=0 igt_tick_ms=0 rta_tick_ms=0", h1_run))

	def h3_run():
		a = need(points["A"], "load_gap line before dump h0")
		b = need(points["B"], "load_gap line between dumps h1 and h2")
		gates = (field(a, "gate"), field(b, "gate"))
		if gates != (0, 0):
			return False, "bug B is reachable in plain play (gate=%d on the first load, gate=%d on the same-level load)" % gates
		return True, ""
	checks.append(run_check("H3 both load_gap lines gate=0", h3_run))

	if old:
		def h2_run():
			for tag in HUMAN_DUMPS:
				need(points[tag], "dump %s" % tag)
			wrong = []
			for d in dumps:
				shift = igt_shift(events, d)
				igt, old_igt = field(d, "igt_us"), field(d, "old_igt_us")
				if (shift == 0 and igt != old_igt) or (shift and abs(igt - (old_igt - shift)) > 2):
					wrong.append("%s igt_us=%d old_igt_us=%d%s" % (d.get("tag"), igt, old_igt, " (W in old: %d)" % shift if shift else ""))
				if field(d, "rta_us") != field(d, "old_rta_us"):
					wrong.append("%s rta_us=%d old_rta_us=%d" % (d.get("tag"), field(d, "rta_us"), field(d, "old_rta_us")))
			return not wrong, "; ".join(wrong)
		checks.append(run_check("H2 every dump: igt_us == old_igt_us, rta_us == old_rta_us", h2_run))

	def h4_run():
		h1, h2 = need(points["h1"], "dump h1"), need(points["h2"], "dump h2 after h1")
		b = need(points["B"], "load_gap line between dumps h1 and h2")
		w = field(b, "wall_us")
		igt, rta = delta(h1, h2, "igt_us"), delta(h1, h2, "rta_us")
		ok = igt > 0 and rta - igt >= w - 2
		return ok, "igt_us +%d, rta_us +%d, W=%d" % (igt, rta, w)
	checks.append(run_check("H4 h1->h2: igt_us grows, and rta_us grows by at least W more than igt_us", h4_run))

	def s2_run():
		a = need(points["A"], "load_gap line before dump h0")
		wrong, parts = [], []
		for tag in ("h0", "h1"):
			d = need(points[tag], "dump %s" % tag)
			frames = field(d, "frame") - field(a, "frame") + 1
			calls = field(d, "spd_calls")
			parts.append("%s spd_calls=%d frames=%d" % (tag, calls, frames))
			if calls > frames:
				wrong.append(parts[-1])
		return not wrong, "; ".join(wrong) if wrong else ", ".join(parts)
	checks.append(run_check("S2 h0, h1: spd_calls <= frames since the load", s2_run))

	for tag, gap, predicted in (("h0", "A", 56), ("h1", "A", 56), ("h2", "B", 58)):
		d = points[tag]
		if d is None:
			notes.append("S2 %s: no dump" % tag)
			continue
		try:
			text = "S2 %s: sim_us-igt_us=%d spd_calls=%d spd_us=%d" % (tag, field(d, "sim_us") - field(d, "igt_us"),
				field(d, "spd_calls"), field(d, "spd_us"))
			if old:
				excess = field(d, "spd_old_calls") - field(d, "spd_calls")
				text += ", spd_old_us-spd_us=%d, spd_old_calls-spd_calls=%d, predicted %d: prediction %s" % (
					field(d, "spd_old_us") - field(d, "spd_us"), excess, predicted, "ok" if excess == predicted else "DIFFERS")
			notes.append(text)
		except Missing as missing:
			notes.append("S2 %s: not measured (%s)" % (tag, missing))

	if h6_included:
		def h6_run():
			a = need(first(events, "dump", H6_DUMPS[0]), "dump %s" % H6_DUMPS[0])
			b = need(first(events, "dump", H6_DUMPS[1], a["index"] + 1), "dump %s after %s" % (H6_DUMPS[1], H6_DUMPS[0]))
			igt = delta(a, b, "igt_us")
			wrong = []
			if not 500000 <= igt <= 2000000:
				wrong.append("igt_us +%d, not about 1 s" % igt)
			text = "igt_us +%d" % igt
			if old:
				grown = delta(a, b, "old_igt_us")
				text += ", old_igt_us +%d" % grown
				if abs(grown - igt) > 2:
					wrong.append("old_igt_us +%d against igt_us +%d" % (grown, igt))
			return not wrong, "; ".join(wrong) + " (" + text + ")" if wrong else text
		checks.append(run_check("H6 pause outside lockstep: igt_us grows about 1 s" + (", as old_igt_us" if old else ""), h6_run))

	checks.append(check_reference_h1(points["h1"], ref1))
	named = [dict(name=n, gap=points[k]) for n, k in (("first load", "A"), ("same-level load", "B"))]
	notes += gap_notes(events, named)
	return checks, notes


# ---------------------------------------------------------------------------------------------
# Test files.

BLOCK_MARK = ";; block "


def select_blocks(template, keep):
	"""The test text of the named blocks of a template, CR LF, block marks and comments dropped.

	A template is a test file whose blocks start with a line ";; block <name>" (a comment for
	the test driver). Lines before the first mark always stay, apart from comments.
	"""
	lines, current = [], None
	for line in template.replace("\r\n", "\n").split("\n"):
		if line.startswith(BLOCK_MARK):
			current = line[len(BLOCK_MARK):].strip()
			continue
		if line.strip() and not line.lstrip().startswith(";") and (current is None or current in keep):
			lines.append(line.rstrip())
	return "\r\n".join(lines) + "\r\n"


# ---------------------------------------------------------------------------------------------
# The user's Bar route (srm_timer_bar).

EVENT_SECTION = re.compile(r"^[ \t]*\[script_event\][^\r\n]*", re.M)
NEXT_SECTION = re.compile(r"^[ \t]*\[", re.M)
# A zone wait token: it starts a line or follows ';', and a ';' or the line end follows it.
ZONE_TOKEN = re.compile(r"(?:^|(?<=;))[ \t]*zone\([^()]*\)(?=[ \t]*(?:;|\r?$))", re.M)
BAR_END = "bar_end"
ROUTE_TAG = re.compile(r"^(z\d+|%s)$" % BAR_END)


def instrument_route(text):
	"""(text, zones): the route with a console cell "srm_timer_dump z<n>" after every zone wait of
	its [script_event] section (n from 1) and "srm_timer_dump bar_end" as its last token.

	Only the [script_event] section changes (the start_zone of [script_stats] stays); every other
	byte stays as it was. A console cell costs no tick, so the route's timing does not change.
	ValueError when the text has no [script_event] section.
	"""
	header = EVENT_SECTION.search(text)
	if header is None:
		raise ValueError("the route has no [script_event] section")
	start = header.end()
	following = NEXT_SECTION.search(text, start)
	end = following.start() if following else len(text)
	zones = [0]

	def dump_after(match):
		zones[0] += 1
		return "%s;srm_timer_dump z%d" % (match.group(0), zones[0])
	body = ZONE_TOKEN.sub(dump_after, text[start:end])
	stripped = body.rstrip()
	separator = "" if not stripped.strip() or stripped.endswith(";") else ";"
	body = "%s%s%s%s" % (stripped, separator, "srm_timer_dump " + BAR_END, body[len(stripped):])
	return text[:start] + body + text[end:], zones[0]


def route_tags(zones):
	return ["z%d" % n for n in range(1, zones + 1)] + [BAR_END]


def bar_checks(events, zones):
	"""The checks and notes of srm_timer_bar for the parsed log of its run; zones: the zone waits
	of the installed route."""
	checks, notes = [], []
	old = has_old(events)
	if not old:
		notes.append(ABSENT_NOTE)
	tags = route_tags(zones)
	dumps = [e for e in events if e["kind"] == "dump" and ROUTE_TAG.match(e.get("tag", ""))]
	first_dump = dumps[0] if dumps else None
	gap = last(events, "load_gap", 0, first_dump["index"]) if first_dump is not None else None

	def matched_run():
		found = every(events, "nomatch")
		if found:
			return False, "%s (the save is not in the route's start zone)" % found[0]["line"]
		return True, ""
	checks.append(run_check("bar: the route matched (no 'no level scripts matched')", matched_run))

	def autostart_run():
		found = every(events, "autostart")
		good = [a for a in found if a["early"] and a["tick"] == 2 and a["step"] == 1]
		return len(found) == 1 and len(good) == 1, "found %s" % ("; ".join(a["line"] for a in found) or "none")
	checks.append(run_check("bar: one 'autostart (early) at tick 2 step 1'", autostart_run))

	def present_run():
		seen = [d.get("tag") for d in dumps]
		missing = [t for t in tags if t not in seen]
		return not missing and seen == tags, "missing %s; seen %s" % (", ".join(missing) or "none", ", ".join(seen) or "none")
	checks.append(run_check("bar: every route dump present (z1..z%d, %s) in order" % (zones, BAR_END), present_run))

	def ticks_run():
		need(first_dump, "route dump")
		wrong = []
		for d in dumps:
			tick, ticks, wall, lockstep = field(d, "tick"), field(d, "igt_tick_ms"), field(d, "igt_wall_us"), field(d, "lockstep")
			if lockstep != 1 or ticks != TICK_MS * (tick - 1) or wall != 0:
				wrong.append("%s tick=%d lockstep=%d igt_tick_ms=%d igt_wall_us=%d" % (d["tag"], tick, lockstep, ticks, wall))
		return not wrong, "; ".join(wrong) if wrong else "%d dumps" % len(dumps)
	checks.append(run_check("bar: every route dump lockstep=1, igt_tick_ms == 10*(tick-1), igt_wall_us == 0", ticks_run))

	def load_run():
		need(first_dump, "route dump")
		g = need(gap, "load_gap line before the first route dump")
		w, gate, lockstep = field(g, "wall_us"), field(g, "gate"), field(g, "lockstep")
		wrong = []
		if gate != 1 or lockstep != 1:
			wrong.append("gate=%d lockstep=%d" % (gate, lockstep))
		text = "W=%d" % w
		if old:
			kept_out = field(first_dump, "old_igt_us") - field(first_dump, "igt_us")
			text += ", old_igt_us-igt_us=%d at %s" % (kept_out, first_dump["tag"])
			if kept_out < w - 1000 * TICK_MS:
				wrong.append("old_igt_us-igt_us=%d below W-10000=%d" % (kept_out, w - 1000 * TICK_MS))
		return not wrong, "; ".join(wrong) + " (" + text + ")" if wrong else text
	checks.append(run_check("bar: load_gap gate=1 lockstep=1" + (", old_igt_us-igt_us >= W-10000 at the first route dump" if old else ""),
		load_run))

	w = gap.get("wall_us") if gap is not None else None
	notes.append("bar W: %s" % (w if isinstance(w, int) else "no load_gap line before the first route dump"))
	for d in dumps:
		try:
			tick, igt, calls = field(d, "tick"), field(d, "igt_us"), field(d, "spd_calls")
			spd_us, dist = field(d, "spd_us"), field(d, "spd_dist_um")
			parts = ["bar %s: tick=%d igt=%.3f s" % (d["tag"], tick, igt / 1e6)]
			if isinstance(d.get("igt_hud"), str):
				parts[0] += " igt_hud=%s" % d["igt_hud"]
			if old and isinstance(w, int):
				parts.append("old_igt_us-W-igt_us=%d" % (field(d, "old_igt_us") - w - igt))
			parts.append("spd_calls=%d against tick-1=%d: prediction %s" % (calls, tick - 1, "ok" if calls == tick - 1 else "DIFFERS"))
			parts.append("spd_us=%d" % spd_us)
			if old:
				old_us, old_dist = field(d, "spd_old_us"), field(d, "spd_old_dist_um")
				parts.append("spd_old_us=%d" % old_us)
				parts.append("avg new %s m/s, old %s m/s" % ("%.3f" % (dist / spd_us) if spd_us else "-",
					"%.3f" % (old_dist / old_us) if old_us else "-"))
			notes.append(", ".join(parts))
		except Missing as missing:
			notes.append("bar %s: not measured (%s)" % (d.get("tag"), missing))
	return checks, notes


# ---------------------------------------------------------------------------------------------
# The reference times of the splits table (gamedata\speedrun\timer.ltx).

def reference_text(value):
	"""The panel's "M:SS.fff" of a timer.ltx time ("M:SS.fff", "M:SS.f", "SS.fff", "H:MM:SS.fff", a
	comma for the point), truncated to whole milliseconds without floating point; None when the
	text is no time."""
	text = value.split(";", 1)[0].strip().replace(",", ".")
	parts = text.split(":")
	if not text or len(parts) > 3:
		return None
	whole, _, fraction = parts[-1].partition(".")
	if not whole.isdigit() or (fraction and not fraction.isdigit()) or not all(p.isdigit() for p in parts[:-1]):
		return None
	minutes = 0
	for part in parts[:-1]:
		minutes = minutes * 60 + int(part)
	return hud_text((minutes * 60 + int(whole)) * 1000 + int((fraction + "000")[:3]))


def first_reference(text):
	"""(panel text, None) of the first value of the [splits_table] section of a timer.ltx text, or
	(None, why)."""
	inside = False
	for line in text.replace("\r\n", "\n").split("\n"):
		stripped = line.strip()
		if stripped.startswith("["):
			if inside:
				break
			inside = stripped.split("]", 1)[0][1:].strip().lower() == "splits_table"
			continue
		if not inside or not stripped or stripped.startswith(";") or "=" not in stripped:
			continue
		value = stripped.split("=", 1)[1]
		converted = reference_text(value)
		if converted is None:
			return None, "the first value of [splits_table] is no time: %r" % value.strip()
		return converted, None
	return None, "timer.ltx has %s" % ("no value in [splits_table]" if inside else "no [splits_table] section")


def reference_checks(load, ref1):
	"""L10: the first reference row reads as timer.ltx says, at every script dump of load 1."""
	expected, why = ref1

	def run():
		if expected is None:
			raise Missing("no reference time: %s" % why)
		wrong = []
		for d in script_dumps(load):
			shown = text_field(d, "ref1_hud")
			if shown != expected:
				wrong.append("%s ref1_hud=%s" % (d["tag"], shown))
		return not wrong, "%stimer.ltx gives %s" % ("; ".join(wrong) + ", " if wrong else "", expected)
	return [run_check("L10 %s: the first reference row reads as timer.ltx says" % load["name"], run)], []


def check_reference_h1(dump, ref1):
	"""H5: plain play shows the first reference row as timer.ltx writes it."""
	expected, why = ref1

	def run():
		if expected is None:
			raise Missing("no reference time: %s" % why)
		shown = text_field(need(dump, "dump h1"), "ref1_hud")
		return shown == expected, "ref1_hud=%s, timer.ltx gives %s" % (shown, expected)
	return run_check("H5 the first reference row reads as timer.ltx says at h1", run)


def timer_paths(game_root, repo):
	"""The timer.ltx files to read the reference times from: the game copy's, then the repository's."""
	return [os.path.join(game_root, "gamedata", "speedrun", "timer.ltx"), os.path.join(repo, "gamedata", "speedrun", "timer.ltx")]


def reference_from_files(paths, read):
	"""(panel text, None) of the first reference time in the first of the paths that exists, or
	(None, why); read(path) returns a file's text."""
	for path in paths:
		if os.path.isfile(path):
			try:
				expected, why = first_reference(read(path))
			except (OSError, UnicodeError) as error:
				return None, "cannot read %s: %s" % (path, error)
			return (expected, None) if expected is not None else (None, "%s: %s" % (path, why))
	return None, "no timer.ltx in %s" % " or ".join(paths)
