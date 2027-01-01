"""The speedrun timer's Pripyat exit hold and split (the spec).

On l11_pripyat, once the actor stands inside the cube of side 1.5 m around the stadium warp point (33.459, -0.683,
463.038), IGT stops (a latch). The next load or level change drops it. RTA is not changed. The frame the hold starts
records one completed split, once per stay on Pripyat (the changer to CNPP is silent and records none).

Fixture (only read): pristart.sav of PRI_DIR (default ~/SRMOD-DEVELOPMENT/save_backups/2026-12-06_pri), copied
as the private save pristart. The private <user>_quicksave / _autosave / all / pristart saves are moved aside for the
invocation and put back; the foreign level scripts of l11_pripyat and l12_stancia are switched off. Every game runs with
-tas_test, the user's console values (entry_credit.USER_VALUES) and srm_timer_log 1.

Games, one game start each:
	G1  hold through the level change: menu load of pristart, dumps a0 and a1 (IGT grows), then the level change pattern
	    tas_replayer_exec "levelchange(1);waitPH(30000);", @move_to the warp point, @wait_script; on l12_stancia the dumps c0
	    and c1.
	    G1a  a0, a1 on l11_pripyat, pri_hold=0, IGT grows.
	    G1b  exactly one 'pri_exit_hold on=1' line, x_mm/y_mm/z_mm within 750 of the warp point.
	    G1c  a later 'pri_exit_hold on=0 why=level_new' line with the on line's igt_us.
	    G1d  c0, c1 on l12_stancia, pri_hold=0, c1.igt_us > c0.igt_us.
	    G1e  exactly one 'split' line, on the on line's frame with its igt_us; a1 splits=0, c0 and c1 splits=1.
	G2  the latch survives leaving, a load drops it: menu load, dump b0, @move_to the warp point, two frames, @move_to the
	    actor's start position (G1's @actor line: at least 15 m away), dumps b1, b2 (60 frames apart), then
	    "load pristart", dumps b3 and b4; then @move_to the warp point again, two frames, dump b5, and the changer takes the
	    actor to l12_stancia (dump b6).
	    G2a  one 'on=1' line before b1; b1.igt_us == b2.igt_us, pri_hold=1 and igt_open=0 on both (frozen outside the cube).
	    G2b  an 'on=0' line with why quick_load or level_new after b2.
	    G2c  b3, b4: pri_hold=0, b4.igt_us > b3.igt_us.
	    G2d  the second entry: an 'on=1' line after b4; exactly one 'split' line in the game (the first
	         entry, before b1); b1 to b5 splits=1, and b6 splits=1 when it is on l12_stancia.
	    A G2 whose changer fired before b4 (a dump b0 to b4 on l12_stancia, or a level_new drop before b1) is INCONCLUSIVE:
	    it is run once more.

Environment: TAS_GAME_ROOT, PRIHOLD_OUT (default intermediate/tas_tests/srm_timer_pri_exit_hold: logs, summary.txt), PRI_DIR.
"""
import math
import os
import re
import shutil
import struct
import tempfile

NAME = "srm_timer_pri_exit_hold"
ORDER = 26

SAVE = "pristart"
CENTRE = (33.459, -0.683, 463.038)
CENTRE_MM = (33459, -683, 463038)
HALF_MM = 750
MIN_FAR_M = 15.0
ACTOR_LINE = re.compile(r"^\[tas_test\] actor tick=(\d+) pos=(\S+) (\S+) (\S+) ")
LEVEL_PRI, LEVEL_CNPP = "l11_pripyat", "l12_stancia"
OFF_WHY_G2 = ("quick_load", "level_new")


def hexf(word):
	try:
		return struct.unpack("<f", struct.pack("<I", int(word, 16)))[0]
	except (ValueError, struct.error):
		return None


def text_g1():
	return "\n".join([
		"@log prihold test begin", "@timeout 600", "@wait_menu",
		"start server(%s/single/alife/load) client(localhost)" % SAVE,
		"@wait_level", "@wait_frames 30", "@actor", "srm_timer_dump a0", "@wait_frames 30", "srm_timer_dump a1",
		"@timeout 180",
		'tas_replayer_exec "levelchange(1);waitPH(30000);"',
		"@move_to %.3f %.3f %.3f" % CENTRE,
		"@wait_script", "@wait_level", "srm_timer_dump c0", "@wait_frames 60", "srm_timer_dump c1", "@wait_frames 30",
		"@log prihold test end", "@flush", "quit", ""])


def text_g2(start):
	return "\n".join([
		"@log prihold test begin", "@timeout 600", "@wait_menu",
		"start server(%s/single/alife/load) client(localhost)" % SAVE,
		"@wait_level", "@wait_frames 30", "srm_timer_dump b0",
		"@move_to %.3f %.3f %.3f" % CENTRE, "@wait_frames 2",
		"@move_to %.3f %.3f %.3f" % start, "@actor",
		"@wait_frames 60", "srm_timer_dump b1", "@wait_frames 60", "srm_timer_dump b2",
		"load " + SAVE, "@wait_ms 3000", "@wait_level", "srm_timer_dump b3", "@wait_frames 60", "srm_timer_dump b4",
		"@move_to %.3f %.3f %.3f" % CENTRE, "@wait_frames 2", "srm_timer_dump b5",
		"@wait_ms 3000", "@wait_level", "@wait_frames 30", "srm_timer_dump b6",
		"@wait_frames 30", "@log prihold test end", "@flush", "quit", ""])


def run(h, options):
	common = h.scenario_helper("srm_timer_common")
	ec = h.scenario_helper("entry_credit")
	checks = []
	out = os.environ.get("PRIHOLD_OUT") or os.path.join(h.OUT_DIR, NAME)
	src = os.environ.get("PRI_DIR", os.path.expanduser("~/SRMOD-DEVELOPMENT/save_backups/2026-12-06_pri"))
	os.makedirs(out, exist_ok=True)
	summary = []

	def note(t):
		summary.append("NOTE " + t)
		print("NOTE " + t, flush=True)

	def check(ok, text):
		checks.append((bool(ok), text))
		summary.append(("PASS " if ok else "FAIL ") + text)
		print(("PASS " if ok else "FAIL ") + text, flush=True)

	save_src = os.path.join(src, SAVE + ".sav")
	if not os.path.isfile(save_src):
		return [(False, "%s: input missing: %s" % (NAME, save_src))]

	values = dict(ec.USER_VALUES)
	values.update({"srm_timer_log": "1"})

	saves = h.saves_dir()
	h.make_dirs(saves)
	user = os.environ.get("USERNAME", "").lower()
	aside = tempfile.mkdtemp(prefix="tas_prihold_aside_")
	moved = []
	for name in (user + "_quicksave", user + "_autosave", "all", SAVE):
		for ext in (".sav", ".dds"):
			p = os.path.join(saves, name + ext)
			if os.path.isfile(p):
				moved.append((os.path.join(aside, name + ext), p))
				shutil.move(p, os.path.join(aside, name + ext))
	h.hide_level_scripts(LEVEL_PRI)
	h.hide_level_scripts(LEVEL_CNPP)
	installed = []
	for ext in (".sav", ".dds"):
		s = os.path.splitext(save_src)[0] + ext
		if os.path.isfile(s):
			target = os.path.join(saves, SAVE + ext)
			shutil.copyfile(s, target)
			if target not in h._added_files:
				h._added_files.append(target)
			installed.append(target)

	def go(test, text, timeout):
		h.install_test(test, text)
		h.write_config(values, test)
		h.EXTRA_FLAGS[:] = ["-tas_test"]
		r = h.run_game(timeout_s=timeout)
		if r.log_copy and os.path.isfile(r.log_copy):
			shutil.copyfile(r.log_copy, os.path.join(out, test + ".log"))
		problem = h.run_problem(r)
		note("%s: %.1f s, problem: %s" % (test, r.seconds, problem or "none"))
		check(not problem, "prihold game %s: %s" % (test, problem or "ended normally"))
		return r

	def dump(events, tag):
		return next((e for e in events if e["kind"] == "dump" and e.get("tag") == tag), None)

	def holds(events):
		return [e for e in events if e["kind"] == "pri_exit_hold"]

	def show(events):
		for e in events:
			if e["kind"] in ("pri_exit_hold", "split", "begin", "load_gap"):
				note("log: " + e["line"])

	def igt(e):
		v = e.get("igt_us") if e else None
		return v if isinstance(v, int) else None

	def inside(e):
		xyz = tuple(e.get(k) for k in ("x_mm", "y_mm", "z_mm"))
		return all(isinstance(v, int) and abs(v - c) <= HALF_MM for v, c in zip(xyz, CENTRE_MM)), xyz

	start_pos = None
	try:
		# ---- G1 ----
		r1 = go("prihold_g1", text_g1(), 900)
		ev1 = common.parse_log(r1.log_lines)
		show(ev1)
		for l in r1.log_lines:
			m = ACTOR_LINE.match(l)
			if m and start_pos is None:
				p = tuple(hexf(m.group(i)) for i in (2, 3, 4))
				if None not in p:
					start_pos = p
					note("G1 actor start position (%.3f %.3f %.3f)" % p)
		a0, a1, c0, c1 = (dump(ev1, t) for t in ("a0", "a1", "c0", "c1"))
		check(all((a0, a1)) and a0.get("level") == LEVEL_PRI and a1.get("level") == LEVEL_PRI and a0.get("pri_hold") == 0
			and a1.get("pri_hold") == 0 and igt(a1) is not None and igt(a0) is not None and igt(a1) > igt(a0),
			"G1a a0/a1 on %s, pri_hold=0, IGT grows: a0 igt_us=%s a1 igt_us=%s" % (LEVEL_PRI, igt(a0), igt(a1)))
		hs = holds(ev1)
		ons = [e for e in hs if e.get("on") == 1]
		offs = [e for e in hs if e.get("on") == 0]
		ok = len(ons) == 1
		xyz = None
		if ok:
			ok, xyz = inside(ons[0])
			ok = ok and ons[0].get("why") == "box" and a1 is not None and ons[0]["index"] > a1["index"]
		check(ok, "G1b exactly one 'pri_exit_hold on=1' (%d), position mm %s within %d of %s: %s"
			% (len(ons), xyz, HALF_MM, CENTRE_MM, ons[0]["line"] if ons else "none"))
		off = next((e for e in offs if ons and e["index"] > ons[0]["index"]), None)
		check(bool(ons) and off is not None and off.get("why") == "level_new" and igt(off) == igt(ons[0]),
			"G1c later 'on=0 why=level_new' with the on line's igt_us: on igt_us=%s, off %s" % (
				igt(ons[0]) if ons else None, off["line"] if off else "none"))
		if ons and off:
			note("G1 on->off distance: %d frames, %d ticks (changer took that long)" % (
				(off.get("frame") or 0) - (ons[0].get("frame") or 0), (off.get("tick") or 0) - (ons[0].get("tick") or 0)))
			between = [e["line"] for e in ev1 if e["kind"] == "split" and ons[0]["index"] < e["index"] < off["index"]]
			note("G1 split lines between on and off: %s" % (between or "none"))
		note("G1 all pri_exit_hold lines: %s" % ([e["line"] for e in hs] or "none"))
		check(all((c0, c1)) and c0.get("level") == LEVEL_CNPP and c1.get("level") == LEVEL_CNPP and c0.get("pri_hold") == 0
			and c1.get("pri_hold") == 0 and igt(c0) is not None and igt(c1) is not None and igt(c1) > igt(c0),
			"G1d c0/c1 on %s, pri_hold=0, IGT counts: c0 igt_us=%s c1 igt_us=%s" % (LEVEL_CNPP, igt(c0), igt(c1)))
		splits1 = [e for e in ev1 if e["kind"] == "split"]
		check(len(splits1) == 1 and len(ons) == 1 and splits1[0].get("frame") == ons[0].get("frame")
			and igt(splits1[0]) == igt(ons[0]) and a1 is not None and a1.get("splits") == 0
			and c0 is not None and c0.get("splits") == 1 and c1 is not None and c1.get("splits") == 1,
			"G1e one split at the hold (%d split lines: %s), a1/c0/c1 splits=%s/%s/%s" % (
				len(splits1), [e["line"] for e in splits1] or "none", a1.get("splits") if a1 else None,
				c0.get("splits") if c0 else None, c1.get("splits") if c1 else None))

		# ---- G2 ----
		if start_pos is None:
			check(False, "G2: no @actor start position from G1")
			return checks
		dist = math.hypot(start_pos[0] - CENTRE[0], start_pos[2] - CENTRE[2])
		note("G2 start position is %.1f m (horizontal) from the cube" % dist)
		if dist < MIN_FAR_M:
			check(False, "G2: the start position is only %.1f m from the cube (need %.0f)" % (dist, MIN_FAR_M))
			return checks
		far = (start_pos[0], start_pos[1] + 0.3, start_pos[2])
		conclusive = False
		for attempt in (1, 2):
			r2 = go("prihold_g2_%d" % attempt, text_g2(far), 900)
			ev2 = common.parse_log(r2.log_lines)
			show(ev2)
			b = [dump(ev2, t) for t in ("b0", "b1", "b2", "b3", "b4")]
			b0, b1, b2, b3, b4 = b
			b5, b6 = dump(ev2, "b5"), dump(ev2, "b6")
			hs2 = holds(ev2)
			on2 = [e for e in hs2 if e.get("on") == 1 and b1 is not None and e["index"] < b1["index"]]
			fired = any(e is not None and e.get("level") == LEVEL_CNPP for e in b) or (
				b1 is not None and any(e.get("on") == 0 and e.get("why") == "level_new" and e["index"] < b1["index"] for e in hs2))
			if fired or not all(b):
				note("G2 attempt %d INCONCLUSIVE: %s" % (attempt, "the changer fired (a dump on %s or a level_new drop before b1)" % LEVEL_CNPP
					if fired else "a dump is missing: %s" % [t for t, e in zip(("b0", "b1", "b2", "b3", "b4"), b) if e is None]))
				continue
			conclusive = True
			far2 = None
			for l in r2.log_lines:
				m = ACTOR_LINE.match(l)
				if m:
					p = tuple(hexf(m.group(i)) for i in (2, 3, 4))
					if None not in p:
						far2 = p
					break
			far_ok = far2 is not None and (math.hypot(far2[0] - CENTRE[0], far2[2] - CENTRE[2]) >= MIN_FAR_M
				or any(abs(a - c) > HALF_MM / 1000.0 for a, c in zip(far2, CENTRE)))
			note("G2 attempt %d all pri_exit_hold lines: %s" % (attempt, [e["line"] for e in hs2] or "none"))
			check(far_ok and b1.get("gate") == 1 and b2.get("gate") == 1 and len(on2) == 1 and b1.get("pri_hold") == 1 and b2.get("pri_hold") == 1 and b1.get("igt_open") == 0
				and b2.get("igt_open") == 0 and igt(b1) == igt(b2) and on2[0]["index"] < b1["index"],
				"G2a second @actor outside the cube (%s), b1/b2 gate=1 (%s/%s), one 'on=1' (%d), b1/b2 pri_hold=1 igt_open=0 and equal igt_us outside the cube: b1 %s/%s/%s b2 %s/%s/%s"
				% (far2, b1.get("gate"), b2.get("gate"), len(on2), b1.get("pri_hold"), b1.get("igt_open"), igt(b1), b2.get("pri_hold"), b2.get("igt_open"), igt(b2)))
			off2 = next((e for e in hs2 if e.get("on") == 0 and e["index"] > b2["index"]), None)
			check(off2 is not None and off2.get("why") in OFF_WHY_G2,
				"G2b an 'on=0' line with why quick_load or level_new after b2: %s" % (off2["line"] if off2 else "none"))
			check(b3.get("pri_hold") == 0 and b4.get("pri_hold") == 0 and igt(b3) is not None and igt(b4) is not None
				and igt(b4) > igt(b3),
				"G2c b3/b4 pri_hold=0, IGT counts after the load: b3 level=%s igt_us=%s b4 igt_us=%s" % (
					b3.get("level"), igt(b3), igt(b4)))
			on2b = [e for e in hs2 if e.get("on") == 1 and e["index"] > b4["index"]]
			splits2 = [e for e in ev2 if e["kind"] == "split"]
			counts = [e.get("splits") if e else None for e in (b1, b2, b3, b4, b5)]
			check(len(on2b) >= 1 and b5 is not None and len(splits2) == 1
				and splits2[0]["index"] < b1["index"] and counts == [1, 1, 1, 1, 1]
				and (b6 is None or b6.get("level") != LEVEL_CNPP or b6.get("splits") == 1),
				"G2d second entry re-holds (%d 'on=1' after b4, b5 pri_hold=%s) but does not split again: %d split lines %s,"
				" b1..b5 splits=%s, b6 %s" % (len(on2b), b5.get("pri_hold") if b5 else None, len(splits2),
					[e["line"] for e in splits2] or "none", counts,
					"level=%s splits=%s" % (b6.get("level"), b6.get("splits")) if b6 else "absent"))
			break
		if not conclusive:
			check(False, "G2 INCONCLUSIVE twice (the changer fired or a dump is missing both times)")
	finally:
		for p in installed:
			if os.path.exists(p):
				os.remove(p)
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
