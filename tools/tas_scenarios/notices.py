"""The frozen world notices what it does not simulate, and the path is unvouched from the first of
those notices (spec rows W3, W6 and W9, section 7.3; task 14 of plan 3, findings S7-11, S4-17).

One game start, two projects, each opened, its path sampled at every tick ("tas_editor_sample
<tick>" prints the notices word of that tick) and closed:
- tas_test_notice_bar, a level script on the Bar (the Bar start zone, save_name tas_test_bar, the harness's
  copy of tasdev_bar_south; the other active level scripts of l05_bar in the config folder are switched off
  for the run by overrides in the private script root, h.hide_level_scripts): yaw 95,
  autosprint and forward for 700 ticks. The arrival point lies in a script zone from tick 1 (W6,
  bit 0x20): the restrictor bar_dolg_territory, whose logic section the frozen world does not run, so
  every path from this point is unvouched from tick 1 and only a live run can vouch for it. About 520
  ticks on the sprint ends against a character, a stalker of the Bar (W3, bit 0x02).
- tas_test_base (tools/tas_tests/scripts, a default script on the tower save): the walk leaves the
  online radius of the frozen world (W9, bit 0x800), at tick 566 on this tree.

Two more game starts (fix round 1 of task 14): a job makes the new-game project tas_test_notice_ng
(l01_escape, the start in the trader's bunker, as job_newgame makes one); its script is replaced by a
walk at yaw 11.9 into the bunker's door door0002, a physics shell 1.2 m north of the start, and the
second start opens it and samples it. The start lies in script zones of the bunker as well (bit 0x20
from tick 1).

The objects of the notice classes near the starts were listed with the dev aid "tas_editor_dev
objects <radius>". No breakable object is in reach: the nearest is 178 m from the new-game start
(behind the bunker's doors, which the frozen world holds as fixed geometry) and 412 m from the Bar's
arrival point; the tower save has no object of a notice class within 700 m. No anomaly is in reach
either: the nearest is 26 m from the new-game start, outside the bunker, and 267 m from the Bar's
arrival point, beyond 60 s of walking. The breakable (0x04) and anomaly (0x08) notices stay unproven
in a game.

Checks:
- "<project>: unvouched_from is the first unvouching notice": the path line's unvouched_from equals the
  first sampled tick whose notices word has a bit of the unvouching set (shell, character, breakable,
  anomaly, level changer, script zone, capture, foreign event, beyond online), and the playhead line's
  notices word is the union of the sampled words.
- "bar: the arrival point's script zone is noticed from tick 1": the sample of tick 1 has bit 0x20.
- "bar: a body of the Bar is noticed": a sampled word with the character-contact bit 0x02 at a tick
  above 1, with no earlier tick having it.
- "newgame: unvouched_from is the first unvouching notice", as above.
- "newgame: the door is simulated" (design 2026-11-27-tas-physics-prediction, 4.1; it replaced "a moving
  physics shell is noticed", whose bit 0x01 the door no longer raises): the door joins the simulated set
  ("phys join id=<n> name=door0002"), the walk's samples carry no shell-contact bit 0x01, the door's
  "phys moved" line stands at freeze tick N and the sample N + 1 carries the object-moved bit 0x800000, and
  the path is unvouched from tick 1 (the script zone of the start).
- "tower: leaving the online radius is noticed": a sampled word with bit 0x800 and no other unvouching
  bit before it, the path unvouched from exactly that tick, and the sample of the tick before it has
  no notice.

A notice says why (plan 3 Task 24): every project also prints "tas_editor_notices", the list of its
notice marks (the places the timeline and the world mark) with their reasons in words, the model's
warnings and the first unvouched tick with its reason; a third project of the first start,
tas_test_notice_ext, is an extended script on the tower save (spec R9).
- "<project>: the notices are listed with their reasons": the summary line's unvouched_from is the
  path's, its reason is the sentence of that tick's first unvouching notice (bar: "the actor is in a
  scripted zone at tick 1"; tower: "objects beyond the online radius are not loaded (from tick 566)"),
  and a mark stands on the tick where that notice appears with the same reason; for the bar a mark of
  the character contact stands on its first tick ("contact with a character at tick N").
- "newgame: the door's notice is listed with its reason": a mark on the sample of the door's move, "door0002
  is moved by the prediction at tick N (simulated as live)" (the reason names the moved object, ruling R7).
- "extended: the path is marked as started by the editor": the extended project's warnings hold "start
  tick defined by the editor", the level script's do not.
"""
import os
import re
import struct

NAME = "notices"
ORDER = 96

BAR_TICKS = 700

BAR_SCRIPT = ("; notices (tools/tas_scenarios/notices.py): a sprint from the southern arrival point of the Bar\n"
	"; into a stalker.\n"
	"[script_stats]\nscript_type = level\nlevel_name = l05_bar\n"
	"start_zone = zone(327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0)\nsave_name = tas_test_bar\n\n"
	"[script_event]\nyaw(95);pitch(0);+autosprint;+forward;\nwaitPH(%d);\n-forward\n-autosprint\nwaitPH(10)\n" % BAR_TICKS)

NOTICE_SHELL, NOTICE_CHARACTER, NOTICE_BREAKABLE, NOTICE_ANOMALY = 1, 2, 4, 8
NOTICE_MOVED = 0x800000		# bit 23, object moved (design 2026-11-27-tas-physics-prediction)
NG_DOOR = "door0002"
NG_MOVED = re.compile(r"^\[tas_editor\] phys moved id=(\d+) name=(\S+) tick=(\d+)$")
NG_JOIN = re.compile(r"^\[tas_editor\] phys join id=(\d+) name=(\S+) tick=(\d+) ")
NOTICE_LEVEL_CHANGER, NOTICE_SCRIPT_ZONE, NOTICE_CAPTURE, NOTICE_FOREIGN_EVENT, NOTICE_BEYOND_ONLINE = 0x10, 0x20, 0x80, 0x200, 0x800
NOTICE_NOT_PREDICTED = 0x2000000	# bit 25, an operation the frozen world refuses (plan 2026-12-03-tas-loot-live-vs-true, A5)
NOTICE_UI_DBCLICK_REALTIME = 0x10000000	# bit 28, a double click 11..125 ticks apart decided by real time (same plan, D, switch 0)
UNVOUCHING = (NOTICE_SHELL | NOTICE_CHARACTER | NOTICE_BREAKABLE | NOTICE_ANOMALY | NOTICE_LEVEL_CHANGER
	| NOTICE_SCRIPT_ZONE | NOTICE_CAPTURE | NOTICE_BEYOND_ONLINE | NOTICE_FOREIGN_EVENT | NOTICE_NOT_PREDICTED
	| NOTICE_UI_DBCLICK_REALTIME)

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) .* unvouched_from=(-?\d+)")
PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=\d+ .* notices=([0-9a-f]+) first_notice_tick=(-?\d+) ")
SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) .* notices=([0-9a-f]+)$")
MARK_LINE = re.compile(r"^\[tas_editor\] notice tick=(\d+) bits=([0-9a-f]+) unvouching=([01]) reason=(.*)$")
SUMMARY_LINE = re.compile(r"^\[tas_editor\] notices marks=(\d+) unvouched_from=(-?\d+) tail_covered=([01]) reason=(.*)$")
WARNING_LINE = re.compile(r"^\[tas_editor\] notices warning (.*)$")

EXT_PROJECT = "tas_test_notice_ext"
EXT_SCRIPT = ("; notices (tools/tas_scenarios/notices.py): an extended script, whose start the editor defines.\n"
	"[script_stats]\nscript_type = extended\nsave_name = tas_test_base\n\n[script_event]\n+forward\nwaitPH(10)\n-forward\n")


def project_test(name, label, ticks):
	text = "@log notices %s begin\ntas_editor_open %s\n@wait editor edit\ntas_editor_dump\ntas_editor_notices\n" % (label, name)
	text += "".join("tas_editor_sample %d\n" % tick for tick in range(ticks))
	return text + "@log notices %s end\ntas_editor_close\n@wait_menu\n" % label


def test(base_ticks):
	return ("@log notices begin\n@timeout 420\n@wait_menu\n" + project_test("tas_test_notice_bar", "bar", BAR_TICKS)
		+ project_test("tas_test_base", "tower", base_ticks) + project_test(EXT_PROJECT, "extended", 0) + "@log notices end\n@flush\nquit\n")


def read_project(result, label):
	"""(path unvouched_from, playhead notices word, first_notice_tick, {tick: notices word}) of one project."""
	inside = False
	unvouched = notices = first = None
	samples = {}
	for line in result.log_lines:
		if line.startswith("[tas_test] notices %s begin" % label):
			inside = True
		elif line.startswith("[tas_test] notices %s end" % label):
			inside = False
		elif inside:
			m = PATH_LINE.match(line)
			if m:
				unvouched = int(m.group(2))
			m = PLAYHEAD_LINE.match(line)
			if m:
				notices, first = int(m.group(1), 16), int(m.group(2))
			m = SAMPLE_LINE.match(line)
			if m:
				samples[int(m.group(1))] = int(m.group(2), 16)
	return unvouched, notices, first, samples


def read_list(result, label):
	"""(marks [(tick, bits, unvouching, reason)], summary (marks, unvouched_from, tail_covered, reason) or None, warnings) of one project."""
	inside = False
	marks, summary, warnings = [], None, []
	for line in result.log_lines:
		if line.startswith("[tas_test] notices %s begin" % label):
			inside = True
		elif line.startswith("[tas_test] notices %s end" % label):
			inside = False
		elif inside:
			m = MARK_LINE.match(line)
			if m:
				marks.append((int(m.group(1)), int(m.group(2), 16), m.group(3) == "1", m.group(4)))
			m = SUMMARY_LINE.match(line)
			if m:
				summary = (int(m.group(1)), int(m.group(2)), m.group(3) == "1", m.group(4))
			m = WARNING_LINE.match(line)
			if m:
				warnings.append(m.group(1))
	return marks, summary, warnings


def list_check(text, problem, unvouched, marks, summary, want_reason, more=()):
	"""The summary names the first unvouched tick with want_reason, and a mark on that tick says it too;
	more: further (tick, reason prefix) a mark must carry."""
	if problem:
		return (False, "%s: %s" % (text, problem))
	mark_at = dict((tick, reason) for tick, bits, unvouching, reason in marks)
	wanted = [(unvouched, want_reason)] + list(more)
	ok = (summary is not None and summary[1] == unvouched and summary[3].startswith(want_reason)
		and all(tick in mark_at and mark_at[tick].startswith(reason) for tick, reason in wanted))
	detail = "summary %s; marks %s" % (summary, ["%d: %s" % (tick, reason) for tick, bits, unvouching, reason in marks[:8]])
	return (ok, "%s (%s)" % (text, detail) if ok else "%s: wanted %s; %s" % (text, wanted, detail))


def first_tick(samples, mask):
	hits = [tick for tick in sorted(samples) if samples[tick] & mask]
	return hits[0] if hits else None


def invariant_check(text, unvouched, notices, samples):
	union = 0
	for word in samples.values():
		union |= word
	first = first_tick(samples, UNVOUCHING)
	detail = "unvouched_from=%s, first unvouching sample %s, notices word %s, union of %d samples %x" % (
		unvouched, first, None if notices is None else "%x" % notices, len(samples), union)
	ok = bool(samples) and first is not None and unvouched == first and notices == union
	return (ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail))


NG_PROJECT = "tas_test_notice_ng"
NG_TICKS = 271		# waitPH(60), waitPH(10) and the tail of 200 ticks after the end, and tick 0
NG_WALK = "[script_event]\nyaw(11.9);pitch(0);+forward;\nwaitPH(60);\n-forward\nwaitPH(10)\n"
NG_POS = re.compile(r"^\[tas_editor\] sample (\d+) pos=([0-9A-F]{8}) ([0-9A-F]{8}) ([0-9A-F]{8}) ")


def float_of(bits):
	return struct.unpack("<f", struct.pack("<I", int(bits, 16)))[0]


def run_newgame(h):
	"""The new-game project's walk into the bunker's door: two game starts (the job, the sampling)."""
	c = h.scenario_helper("job_common")
	c.ensure_user_save(h, "all")
	c.project_files(h, NG_PROJECT)
	h.install_test("notices_ng_job", "\n".join(["@log notices newgame job begin", "@timeout 300", "@wait_menu",
		"tas_editor_new %s level l01_escape newgame" % NG_PROJECT, "@wait editor job_done", "tas_editor_job",
		"@log notices newgame job end", "@flush", "quit", ""]))
	h.write_config(c.OVERRIDES, "notices_ng_job")
	result = h.run_game(timeout_s=300)
	problem = h.run_problem(result)
	script = os.path.join(h.APPDATA, "tas_scripts", NG_PROJECT + ".ltx")
	if problem or not os.path.isfile(script):
		text = "newgame: the job made the project"
		return [(False, "%s: %s" % (text, problem or "no script %s" % script))]
	head = h.read_text(script).split("[script_event]")[0]
	h.write_text(script, head + NG_WALK)
	h.install_test("notices_ng", "@log notices begin\n@timeout 200\n@wait_menu\n" + project_test(NG_PROJECT, "newgame", NG_TICKS)
		+ "@log notices end\n@flush\nquit\n")
	h.write_config(c.OVERRIDES, "notices_ng")
	result = h.run_game(timeout_s=200)
	problem = h.run_problem(result)
	unvouched, notices, first, samples = read_project(result, "newgame")
	h.note("newgame: unvouched_from=%s notices=%s first_notice_tick=%s" % (unvouched, notices, first))
	checks = []
	text = "newgame: unvouched_from is the first unvouching notice"
	checks.append((False, "%s: %s" % (text, problem)) if problem else invariant_check(text, unvouched, notices, samples))

	text = "newgame: the door is simulated"
	joins = [m for m in (NG_JOIN.match(line) for line in result.log_lines) if m and m.group(2) == NG_DOOR]
	moves = [m for m in (NG_MOVED.match(line) for line in result.log_lines) if m and m.group(2) == NG_DOOR]
	tick = int(moves[0].group(3)) + 1 if moves else None	# the freeze's tick N is the sample N + 1
	shell = [t for t in sorted(samples) if samples[t] & NOTICE_SHELL]
	ok = (not problem and joins and tick is not None and bool(samples.get(tick, 0) & NOTICE_MOVED) and not shell
		and unvouched == 1 and bool(samples.get(1, 0) & NOTICE_SCRIPT_ZONE))
	detail = "joins %s; moved %s; sample %s notices %s; shell-contact samples %s; notices word %s, unvouched_from %s" % (
		[m.group(0) for m in joins], [m.group(0) for m in moves], tick, "%x" % samples[tick] if tick in samples else None, shell[:5] or "none",
		None if notices is None else "%x" % notices, unvouched)
	checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, problem or detail)))

	marks, summary, warnings = read_list(result, "newgame")
	checks.append(list_check("newgame: the door's notice is listed with its reason", problem, unvouched, marks, summary,
		"the actor is in a scripted zone at tick 1", [(tick, "%s is moved by the prediction at tick %s" % (NG_DOOR, tick))] if tick else [(-1, "?")]))
	return checks


def run(h, options):
	h.install_appdata_script("tas_test_notice_bar.ltx", BAR_SCRIPT)
	h.install_appdata_script("tas_test_base.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	h.install_appdata_script(EXT_PROJECT + ".ltx", EXT_SCRIPT)
	h.hide_level_scripts("l05_bar")
	h.install_saves({"tas_test_bar": "tasdev_bar_south", "tas_test_base": "cnpptower"})
	base_ticks = 723
	h.install_test("notices", test(base_ticks))
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "1",
		"tas_replayer_saveloaded_default": "0",
		"tas_replayer_level_scripts_early": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, "notices")
	result = h.run_game(420)
	problem = h.run_problem(result)
	checks = []
	bar_unvouched, bar_notices, bar_first, bar = read_project(result, "bar")
	tower_unvouched, tower_notices, tower_first, tower = read_project(result, "tower")
	h.note("bar: unvouched_from=%s notices=%s first_notice_tick=%s" % (bar_unvouched, bar_notices, bar_first))
	h.note("tower: unvouched_from=%s notices=%s first_notice_tick=%s" % (tower_unvouched, tower_notices, tower_first))

	for text, args in (("bar: unvouched_from is the first unvouching notice", (bar_unvouched, bar_notices, bar)),
			("tower: unvouched_from is the first unvouching notice", (tower_unvouched, tower_notices, tower))):
		checks.append((False, "%s: %s" % (text, problem)) if problem else invariant_check(text, *args))

	text = "bar: the arrival point's script zone is noticed from tick 1"
	ok = not problem and bool(bar.get(1, 0) & NOTICE_SCRIPT_ZONE) and bar_first == 1
	checks.append((ok, "%s (sample 1 notices=%x first_notice_tick=%s)" % (text, bar.get(1, 0), bar_first) if ok
		else "%s: %s" % (text, problem or "sample 1 notices=%x first_notice_tick=%s" % (bar.get(1, 0), bar_first))))

	text = "bar: a body of the Bar is noticed"
	tick = first_tick(bar, NOTICE_CHARACTER)
	ok = not problem and tick is not None and tick > 1 and bool((bar_notices or 0) & NOTICE_CHARACTER)
	checks.append((ok, "%s (character contact from tick %s, notices word %x)" % (text, tick, bar_notices or 0) if ok
		else "%s: %s" % (text, problem or "first character contact tick %s, notices word %s" % (tick, bar_notices))))

	text = "tower: leaving the online radius is noticed"
	tick = first_tick(tower, NOTICE_BEYOND_ONLINE)
	before = first_tick(tower, UNVOUCHING & ~NOTICE_BEYOND_ONLINE)
	ok = (not problem and tick is not None and tower_unvouched == tick and (before is None or before > tick)
		and tick > 0 and tower.get(tick - 1, -1) == 0)
	checks.append((ok, "%s (from tick %s, unvouched_from %s)" % (text, tick, tower_unvouched) if ok
		else "%s: %s" % (text, problem or "beyond-online tick %s, other unvouching notice from %s, unvouched_from %s, word before %s"
			% (tick, before, tower_unvouched, tower.get((tick or 1) - 1)))))

	bar_marks, bar_summary, bar_warnings = read_list(result, "bar")
	contact = first_tick(bar, NOTICE_CHARACTER)
	checks.append(list_check("bar: the notices are listed with their reasons", problem, bar_unvouched, bar_marks, bar_summary,
		"the actor is in a scripted zone at tick 1", [(contact, "contact with a character at tick %s" % contact)] if contact else [(-1, "?")]))
	tower_marks, tower_summary, tower_warnings = read_list(result, "tower")
	checks.append(list_check("tower: the notices are listed with their reasons", problem, tower_unvouched, tower_marks, tower_summary,
		"objects beyond the online radius are not loaded (from tick %s)" % tower_unvouched))
	ext_marks, ext_summary, ext_warnings = read_list(result, "extended")
	text = "extended: the path is marked as started by the editor"
	ok = (not problem and ext_summary is not None and any(w.startswith("start tick defined by the editor") for w in ext_warnings)
		and not any(w.startswith("start tick defined by the editor") for w in bar_warnings))
	detail = "extended warnings %s, bar warnings %s" % (ext_warnings, bar_warnings)
	checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, problem or detail)))
	checks += run_newgame(h)
	return checks
