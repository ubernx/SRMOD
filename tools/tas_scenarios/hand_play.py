"""Hand play stays vanilla (the plan, T9).

Checks H1-H10 of the hand-play audit (round r7), driven by the harness-only console command tas_test_input (start flag
-tas_test): synthetic DirectInput records fed through CInput as device input. Every check loads a copy of the user's
save tas_radmain.sav (C:/Documents/Stalker-SHOC/savedgames, only read; installed as tas_test_hp), moves the actor
(@move_to) to the place where radmain2 loots the corpse rad_stalker_dead (st 1373 of the true run), waits for the corpse
to come online and turns the camera onto it (yaw -14.349, pitch 80, as radmain2 at that tick) with a short program
"tas_replayer_exec yaw(..);pitch(..);waitPH(10)" that has ended before the check's own input starts. In mode a the
replayer is 0 except for that program (tas_replayer 1 for it, 0 again afterwards); mode b keeps tas_replayer 1 and runs
no other program. Both modes: tas_lockstep 1 (one fixed tick per frame, so frame counts give the same game), tas_event_log
1 ([tas_event] lines), tas_radar_exo_loot 1 (the corpse holds radmain2's loot), tas_test_nohit HP_NOHIT (default 1: no
NPC bullet hits the actor, so a stray shot cannot make the logs differ), no level script and no autostart. HP_ISO (when
set): tas_replayer_ui_isolation <value> in the configuration (plan T9 runs hand play at both values of the switch).

Modes (HP_MODE, comma list, default "a,b"):
	a   tas_replayer 0 (the replayer off; the setup program only)
	b   tas_replayer 1, tas_block_real_input 1, no program during the check

Checks (HP_CHECKS, comma list, default all):
	H1  hold LSHIFT, press F (use) on the corpse, release both: a use line with lshift=1 and person=rad_stalker_dead,
	    no loot window, the corpse's items unchanged.
	H2  SKIP: a captured object has no hand-play observable (the world object line prints only while a program runs).
	H3  use (the loot window opens), the cursor moved into the corner (-5000,-5000), then mouse dx=+200: the cursor goes
	    from 0.0,0.0 to 120.0,0.0 UI units (UICursor::MoveBy: 1.5*200/1280*512).
	H4  in the loot window, three LMB presses on the AK cell: the second 400 ms (real) after the first, the third 100 ms
	    after the second: double-click decisions no, no, db; the AK moves corpse->actor once, after the third press.
	H5  LMB down on the AK cell, mouse moved in 10 steps with LMB held into the actor's list, LMB up: the AK is dragged
	    over (one transfer of wpn_ak74 to the actor).
	H6  hold W 60 frames; GRAVE (console opens), 30 frames; GRAVE (closes) with W still held, 60 frames: the actor moves,
	    stops while the console is open (IR_OnDeactivate releases W), moves again after it closes (IR_OnActivate).
	H7  SKIP: the minimap zoom and the HUD indicators have no log observable outside the editor.
	H8  SKIP: no live NPC in view at a fixed place of this save and no camera line in hand play.
	H9  the corpse online with tas_radar_exo_loot 1, no program: its AK and walther have a condition in 0.76..0.90.
	H10 Take All (a weapon drop of the corpse) and a walk of HP_WALK_FRAMES frames (default 1200) with an @actor line every
	    100 frames; then a program (waitPH(50)) and the inventory opened by hand: no [tas_dfl] or [tas_rw] line, Take All
	    moved at least 10 items, the inventory opened after the program; the cursor dump after the program is logged.

Logs: one file per check and mode, HP_OUT/hp_<mode>_H<k>.log (default intermediate/tas_tests/hp), holding only that
check's lines from its "[tas_test] hp ready" mark on (the load, the move and the aim before it leave random traces: the
death drops and item picks of the level's corpses differ per process), filtered to what a later build must reproduce:
	- [tas_event] lines, the comparable part only (before " | "), the double click's gap= and clock= left out (real time);
	- [tas_test] actor lines (tick, position, health, power, game time, steps, velocity);
	- [tas_test] input lines without f=, g= and st= (the records delivered, the dumps);
	- [tas_test] nohit lines without st=;
	- the [tas_editor] dev inventory dumps;
	- [tas_dfl] and [tas_rw] lines (there must be none);
	- "obs <check> ..." lines this scenario writes: the judged facts, booleans and counts only; "val <check> ..." lines:
	  the measured numbers.
The whole game log is kept as HP_OUT/hp_<mode>_game.log.

Judged (record mode, no HP_GOLDEN): the check's expected vanilla observable (above); a check that cannot be driven
(its precondition fails: the use did not look at the corpse, the window did not open) FAILs with that reason.
Compare mode HP_GOLDEN=<dir>: also each check's log against <dir>/hp_<mode>_H<k>.log: byte-equal, or for a check named
in <dir>/unstable.txt ("H<k>" or "H<k> <mode>" per line) equal on its discrete lines only (the event lines of the kinds
use, open, close, press, release, dbclick, transfer, take, reject, place, bag without cur=, vis=, gap=, clock=, and of
transfer, take and reject only the lines that name the actor or the corpse; the inventory dumps without cond=; the obs
lines; [tas_dfl]/[tas_rw] lines).
HP_GOLDEN_X2=1 (with HP_GOLDEN): the golden was recorded before plan X2 (the declared true-run change of
tas_radar_exo_loot 1: in each same-section ammo pair of the exo set the box with the higher id holds the larger count).
X2 is then applied to the golden before the compare: in every inventory dump of the golden, for each ammo section with
exactly two items, the rounds are given out ascending by id; and the bag lines of both logs are compared without their
fp= value, with the counts of each section that occurs more than once in order= sorted ascending (X2 only swaps counts
inside a section, the order of the sections and each section's multiset of counts stay). Nothing else is relaxed.
Each check prints "[hp] H<k> mode=<m> PASS|FAIL|SKIP <reason>"; a FAIL fails the scenario.

Goldens: record 3 times (HP_OUT=<dir1>, <dir2>, <dir3>), then
	python tools/tas_scenarios/hand_play.py make-golden <golden dir> <dir1> <dir2> <dir3>
copies dir1's logs and writes unstable.txt with every check and mode whose three logs are not byte-equal (it prints
whether their discrete lines are equal; a check whose discrete lines differ is not usable as a golden: exit code 1).
"""
import os
import re
import shutil
import struct
import sys

NAME = "hand_play"
ORDER = 99

USER_SAVE = "tas_radmain"
SAVE = "tas_test_hp"
CORPSE = 10822
CORPSE_NAME = "rad_stalker_dead"
# Where radmain2 loots the corpse (true run, st 1373: 590.817 -52.743 -272.797), 0.3 m higher: the actor falls onto it.
LOOT_PLACE = "590.817 -52.443 -272.797"
AIM = "yaw(-14.349);pitch(80);waitPH(10);"
ONLINE_FRAMES = 300
CHECKS = ("H1", "H2", "H3", "H4", "H5", "H6", "H7", "H8", "H9", "H10")
SKIPPED = {
	"H2": "a captured object has no hand-play observable (the world object line prints only while a program runs)",
	"H7": "the minimap zoom and the HUD indicators have no log observable outside the editor",
	"H8": "no live NPC in view at a fixed place of this save and no camera line in hand play",
}
MUST_DRIVE = ("H1", "H3", "H4", "H5", "H6", "H9", "H10")

# Cursor (UI units 1024x768) per mouse count at 1280x720 (UICursor::MoveBy, sensitivity 1.5): x 0.6, y 0.8.
AK_CELL = (1302, 432)			# from the corner: 781.2,345.6 inside wpn_ak74 [704,305,859,387] of carbody_others
TAKE_ALL = (1475, 931)			# from the corner: 885.0,744.8 inside Take All [830,725,987,773]
DRAG_STEPS = [(-97, 19)] * 9 + [(-96, 22)]	# AK cell -> 199.8,500.0 inside carbody_ours [59,305,338,715]
H3_MOVE = 200
H3_EXPECT = (120.0, 0.0)
COND_RANGE = (0.76, 0.90)
MOVE_MIN = 0.3					# metres between two @actor lines that count as moving (H6)
STILL_MAX = 0.05

DISCRETE_KINDS = ("use", "open", "close", "press", "release", "dbclick", "transfer", "take", "reject", "place", "bag")
SEC_LINE = re.compile(r"^\[tas_test\] hp sec (\S+) (begin|end)")
EVENT = re.compile(r"^\[tas_event\] (.*?)(?: \| .*)?$")
ACTOR = re.compile(r"^\[tas_test\] actor tick=\d+ pos=([0-9A-F]{8}) ([0-9A-F]{8}) ([0-9A-F]{8})")
INV_HEAD = re.compile(r"^\[tas_editor\] dev inventory id=(\d+)(?: name=(\S*) count=(\d+)| not found)")
INV_ITEM = re.compile(r"^\s+id=(\d+) section=(\S+) slot=(-?\d+)(?: (.*))?$")
DUMP = re.compile(r"^\[tas_test\] input dump .*cur=(-?[\d.]+),(-?[\d.]+)")
DROP_FIELDS = re.compile(r" (?:f|g|st)=-?\d+")


def env_list(name, default=""):
	return [v.strip() for v in os.environ.get(name, default).split(",") if v.strip()]


def hexf(text):
	return struct.unpack(">f", bytes.fromhex(text))[0]


# ---------------------------------------------------------------------------------------------
# The test text.

def key(name, down):
	return "tas_test_input now key %s %s" % (name, "down" if down else "up")


def tap(name, frames=3):
	return [key(name, True), "@wait_frames %d" % frames, key(name, False), "@wait_frames %d" % frames]


def click(frames=2):
	return ["tas_test_input now btn 0 down", "@wait_frames %d" % frames, "tas_test_input now btn 0 up", "@wait_frames %d" % frames]


def move(dx, dy, frames=2):
	return ["tas_test_input now move %d %d" % (dx, dy), "@wait_frames %d" % frames]


def corner():
	return move(-5000, -5000)


def open_loot():
	return tap("kf") + ["@wait_frames 10"]


def run_program(mode, text):
	lines = ["tas_replayer 1"] if mode == "a" else []
	lines += ['tas_replayer_exec "%s"' % text, "@wait_script"]
	if mode == "a":
		lines.append("tas_replayer 0")
	return lines + ["tas_lockstep 1", "@wait_frames 5"]


def inv_dump(owner):
	return "tas_editor_dev inventory %d" % owner


def check_body(check, mode, walk_frames):
	b = []
	if check == "H1":
		b += [key("klshift", True), "@wait_frames 3"] + tap("kf") + [key("klshift", False), "@wait_frames 20",
			"tas_test_input dump", inv_dump(CORPSE)]
	elif check == "H3":
		b += open_loot() + ["tas_test_input dump"] + corner() + ["tas_test_input dump"] + move(H3_MOVE, 0) + \
			["tas_test_input dump"] + tap("kf") + ["@wait_frames 10"]
	elif check == "H4":
		b += open_loot() + corner() + move(*AK_CELL) + click() + ["@wait_ms 400"] + click() + ["@wait_ms 100"] + click() + \
			["@wait_frames 10", inv_dump(CORPSE), inv_dump(0)] + tap("kf") + ["@wait_frames 10"]
	elif check == "H5":
		b += open_loot() + corner() + move(*AK_CELL) + ["tas_test_input now btn 0 down", "@wait_frames 2"]
		for dx, dy in DRAG_STEPS:
			b += move(dx, dy, 1)
		b += ["@wait_frames 2", "tas_test_input dump", "tas_test_input now btn 0 up", "@wait_frames 10", inv_dump(CORPSE),
			inv_dump(0)] + tap("kf") + ["@wait_frames 10"]
	elif check == "H6":
		b += ["@actor", key("kw", True)]
		b += ["@wait_frames 30", "@actor", "@wait_frames 30", "@actor"]
		b += tap("kgrave", 1) + ["@wait_frames 8", "@actor", "@wait_frames 20", "@actor"]
		b += tap("kgrave", 1) + ["@wait_frames 28", "@actor", "@wait_frames 30", "@actor"]
		b += [key("kw", False), "@wait_frames 10", "@actor"]
	elif check == "H9":
		b += [inv_dump(CORPSE)]
	elif check == "H10":
		b += open_loot() + corner() + move(*TAKE_ALL) + click() + ["@wait_frames 10"] + tap("kf") + ["@wait_frames 10"]
		b += [inv_dump(CORPSE), "@actor", key("kw", True)]
		for _ in range(max(1, walk_frames // 100)):
			b += ["@wait_frames 100", "@actor"]
		b += [key("kw", False), "@wait_frames 10", "@actor"]
		b += run_program(mode, "waitPH(50);")
		b += ["tas_test_input dump"] + tap("ki") + ["@wait_frames 10", "tas_test_input dump"] + tap("ki") + \
			["@wait_frames 10", "tas_test_input dump"]
	return b


def test_text(mode, checks, walk_frames):
	lines = ["@log hp test begin %s" % mode, "@timeout 300", "@wait_menu"]
	first = True
	for check in checks:
		lines.append("@log hp sec %s begin" % check)
		if not first:
			lines += ["disconnect", "@wait_menu"]
		first = False
		lines += ["start server(%s/single/alife/load) client(localhost)" % SAVE, "@wait_level", "@wait_frames 20",
			"tas_lockstep 1", "@move_to %s" % LOOT_PLACE, "@wait_frames %d" % ONLINE_FRAMES]
		lines += run_program(mode, AIM)
		lines += ["tas_test_input clear", "@log hp ready %s" % check, "@actor", inv_dump(CORPSE), inv_dump(0)]
		lines += check_body(check, mode, walk_frames)
		lines += ["@log hp sec %s end" % check, "@flush"]
	lines += ["@log hp test end", "@flush", "quit", ""]
	return "\n".join(lines)


# ---------------------------------------------------------------------------------------------
# Log filter and observables.

def sections(lines):
	out, current = {}, None
	for line in lines:
		m = SEC_LINE.match(line)
		if m:
			if m.group(2) == "begin":
				current = m.group(1)
				out[current] = []
			else:
				current = None
			continue
		if current:
			out[current].append(line)
	return out


def strip_event(comparable):
	return re.sub(r" (?:gap|clock)=\d+", "", comparable)


def kept_lines(lines):
	"""The lines of a check that go into its log (see the module text)."""
	out, in_inv = [], False
	ready = [i for i, l in enumerate(lines) if l.startswith("[tas_test] hp ready ")]
	for line in lines[ready[0] + 1:] if ready else lines:
		if line.startswith("[tas_event] "):
			m = EVENT.match(line)
			out.append("[tas_event] " + strip_event(m.group(1) if m else line[12:]))
			in_inv = False
		elif line.startswith("[tas_test] actor "):
			out.append(line)
			in_inv = False
		elif line.startswith("[tas_test] input ") or line.startswith("[tas_test] nohit "):
			out.append(DROP_FIELDS.sub("", line))
			in_inv = False
		elif line.startswith("[tas_editor] dev inventory"):
			out.append(line)
			in_inv = True
		elif in_inv and INV_ITEM.match(line):
			out.append(line.rstrip())
		elif line.startswith("[tas_dfl]") or line.startswith("[tas_rw]"):
			out.append(line)
			in_inv = False
		else:
			in_inv = False
	return out


def discrete(lines):
	"""The discrete lines of a check's log (see the module text)."""
	out = []
	for line in lines:
		if line.startswith("[tas_event] "):
			parts = line[12:].split()
			if len(parts) < 2 or parts[1] not in DISCRETE_KINDS:
				continue
			if parts[1] in ("take", "reject", "transfer") and not [p for p in parts[2:] if p.split("=")[-1] in ("actor", CORPSE_NAME)]:
				continue
			out.append("[tas_event] " + " ".join(p for p in parts if not p.startswith(("cur=", "vis=", "gap=", "clock="))))
		elif line.startswith("[tas_editor] dev inventory") or INV_ITEM.match(line):
			out.append(re.sub(r" cond=[\d.]+", "", line))
		elif line.startswith(("obs ", "[tas_dfl]", "[tas_rw]")):
			out.append(line)
	return out


def events(lines):
	out = []
	for line in lines:
		m = EVENT.match(line)
		if m:
			p = m.group(1).split()
			if len(p) >= 2 and p[0].startswith("st="):
				fields = {}
				n = 0
				for tok in p[2:]:
					if "=" in tok:
						k, v = tok.split("=", 1)
						fields[k] = v
					else:
						n += 1
						fields["arg%d" % n] = tok
				out.append((p[1], fields))
	return out


def inventories(lines):
	"""[(owner id, count, [(id, section, extra)])] of the dumps, in order."""
	out, cur = [], None
	for line in lines:
		m = INV_HEAD.match(line)
		if m:
			cur = (int(m.group(1)), int(m.group(3)) if m.group(3) else -1, [])
			out.append(cur)
			continue
		m = INV_ITEM.match(line)
		if m and cur is not None:
			cur[2].append((m.group(1), m.group(2), (m.group(4) or "").strip()))
			continue
		cur = None
	return out


def corpse_counts(lines):
	return [c for o, c, _ in inventories(lines) if o == CORPSE]


def actor_positions(lines):
	return [(hexf(m.group(1)), hexf(m.group(2)), hexf(m.group(3))) for m in (ACTOR.match(l) for l in lines) if m]


def dumps(lines):
	return [(float(m.group(1)), float(m.group(2))) for m in (DUMP.match(l) for l in lines) if m]


def dist(a, b):
	return ((a[0] - b[0]) ** 2 + (a[2] - b[2]) ** 2) ** 0.5


def looked_at_corpse(evs):
	uses = [f for k, f in evs if k == "use"]
	return bool(uses) and uses[0].get("person") == CORPSE_NAME, uses


def observe(check, lines, evs):
	"""(ok, reason, obs lines, val lines) of a check's expected vanilla observable."""
	obs, val = [], []
	opens = [f for k, f in evs if k == "open"]
	carbody = [f for f in opens if f.get("arg1") == "carbody"]
	ak_moves = [f for k, f in evs if k == "transfer" and f.get("arg1") == "wpn_ak74" and f.get("to") == "actor"]
	if check == "H1":
		seen, uses = looked_at_corpse(evs)
		counts = corpse_counts(lines)
		obs.append("obs H1 use_on_corpse=%d lshift=%s carbody_open=%d corpse_unchanged=%d" % (seen,
			uses[0].get("lshift") if uses else "-", len(carbody), int(len(counts) >= 2 and counts[0] == counts[-1])))
		if not seen:
			return False, "not driven: the use did not look at %s (%s)" % (CORPSE_NAME, uses[0] if uses else "no use line"), obs, val
		ok = uses[0].get("lshift") == "1" and not carbody and len(counts) >= 2 and counts[0] == counts[-1]
		return ok, "LSHIFT+use: carbody %d, corpse %s" % (len(carbody), counts), obs, val
	if check == "H3":
		d = dumps(lines)
		val.append("val H3 cursor %s" % " ".join("%.1f,%.1f" % p for p in d))
		if not carbody:
			return False, "not driven: no loot window opened", obs, val
		moved = (round(d[2][0] - d[1][0], 1), round(d[2][1] - d[1][1], 1)) if len(d) >= 3 else None
		ok = moved == H3_EXPECT and d[1] == (0.0, 0.0)
		obs.append("obs H3 carbody_open=1 corner=%d moved_as_expected=%d" % (int(len(d) >= 2 and d[1] == (0.0, 0.0)), int(ok)))
		return ok, "cursor %s -> %s (moved %s, expected %s)" % (d[1] if len(d) > 1 else "-", d[2] if len(d) > 2 else "-",
			moved, H3_EXPECT), obs, val
	if check == "H4":
		if not carbody:
			return False, "not driven: no loot window opened", obs, val
		# A press line is printed after the window's OnMouse, so a transfer the third press causes comes before its line.
		# Counted from the window's open: presses before the AK's transfer, double-click decisions before it.
		after_open = evs[[i for i, (k, f) in enumerate(evs) if k == "open" and f.get("arg1") == "carbody"][-1]:]
		at = [i for i, (k, f) in enumerate(after_open) if k == "transfer" and f.get("arg1") == "wpn_ak74" and f.get("to") == "actor"]
		before = after_open[:at[0]] if at else after_open
		presses = sum(1 for k, _ in before if k == "press")
		dec = ["%s:%s" % (f.get("arg1"), f.get("result")) for k, f in before if k == "dbclick"]
		obs.append("obs H4 presses_before_move=%d decisions=%s ak_moves=%d" % (presses, ",".join(dec) or "-", len(ak_moves)))
		val.append("val H4 presses_at=%s" % ",".join(f.get("at", "-") for k, f in after_open if k == "press"))
		ok = len(ak_moves) == 1 and presses == 2 and bool(dec) and dec[-1].endswith(":db") and \
			not [d for d in dec[:-1] if d.endswith(":db")]
		return ok, "AK transfers %d, during press %d, decisions before it %s (expected 1, the third press, the last db)" % (
			len(ak_moves), presses + 1, dec), obs, val
	if check == "H5":
		if not carbody:
			return False, "not driven: no loot window opened", obs, val
		obs.append("obs H5 ak_moves=%d" % len(ak_moves))
		val.append("val H5 cursor %s" % " ".join("%.1f,%.1f" % p for p in dumps(lines)))
		return len(ak_moves) == 1, "AK dragged to the actor: %d transfer(s)" % len(ak_moves), obs, val
	if check == "H6":
		p = actor_positions(lines)
		# @actor lines: 0 ready, 1 before W, 2 +30, 3 +60, 4 console +8, 5 +28, 6 closed +28, 7 +58, 8 W up
		if len(p) < 9:
			return False, "not driven: %d @actor lines, 9 wanted" % len(p), obs, val
		walk1, still, walk2 = dist(p[2], p[3]), dist(p[4], p[5]), dist(p[6], p[7])
		val.append("val H6 walk1=%.4f still=%.4f walk2=%.4f" % (walk1, still, walk2))
		ok = walk1 >= MOVE_MIN and still <= STILL_MAX and walk2 >= MOVE_MIN
		obs.append("obs H6 moving=%d stopped_in_console=%d moving_after=%d" % (walk1 >= MOVE_MIN, still <= STILL_MAX,
			walk2 >= MOVE_MIN))
		return ok, "walk %.3f m, console open %.3f m, walk again %.3f m" % (walk1, still, walk2), obs, val
	if check == "H9":
		inv = [x for x in inventories(lines) if x[0] == CORPSE]
		last = inv[-1][2] if inv else []
		conds = {}
		for _, section, extra in last:
			m = re.search(r"cond=([\d.]+)", extra)
			if section in ("wpn_ak74", "wpn_walther") and m:
				conds[section] = float(m.group(1))
		val.append("val H9 cond %s" % " ".join("%s=%.2f" % kv for kv in sorted(conds.items())))
		inr = {s: COND_RANGE[0] <= c <= COND_RANGE[1] for s, c in conds.items()}
		obs.append("obs H9 %s" % " ".join("%s_in_range=%d" % (s, v) for s, v in sorted(inr.items())))
		if len(conds) < 2:
			return False, "not driven: the corpse's dump has %s (AK and walther wanted)" % (sorted(conds) or "no weapon"), obs, val
		return all(inr.values()), "conditions %s (range %s)" % (conds, COND_RANGE), obs, val
	if check == "H10":
		bad = [l for l in lines if l.startswith(("[tas_dfl]", "[tas_rw]"))]
		moved = [f for k, f in evs if k == "transfer" and f.get("from") == CORPSE_NAME and f.get("to") == "actor"]
		inv_open = [f for f in opens if f.get("arg1") == "inventory"]
		obs.append("obs H10 dfl_rw_lines=%d take_all_moved=%d inventory_opened=%d" % (len(bad), len(moved), len(inv_open)))
		val.append("val H10 cursor %s" % " ".join("%.1f,%.1f" % p for p in dumps(lines)))
		if not carbody:
			return False, "not driven: no loot window opened", obs, val
		ok = not bad and len(moved) >= 10 and bool(inv_open)
		return ok, "%d [tas_dfl]/[tas_rw] lines, Take All moved %d, inventory opened %d" % (len(bad), len(moved), len(inv_open)), obs, val
	return False, "unknown check", obs, val


# ---------------------------------------------------------------------------------------------
# Goldens.

def read_lines(path):
	with open(path, "r", encoding="latin-1") as f:
		return f.read().splitlines()


def unstable_set(folder):
	p = os.path.join(folder, "unstable.txt")
	out = set()
	if os.path.isfile(p):
		for line in read_lines(p):
			parts = line.split("#", 1)[0].split()
			if parts:
				out.add((parts[0], parts[1] if len(parts) > 1 else None))
	return out


def is_unstable(unstable, check, mode):
	return (check, None) in unstable or (check, mode) in unstable


X2_AMMO = re.compile(r"^(\s+id=(\d+) section=(ammo_\S+) slot=-?\d+ rounds=)(\d+)(.*)$")
BAG_LINE = re.compile(r"^(\[tas_event\] \S+ bag .*?)fp=[0-9A-Fa-f]+(.*? order=)(\S*)(.*)$")


def golden_x2(lines):
	"""The golden's lines with plan X2 applied to its inventory dumps (module text, HP_GOLDEN_X2)."""
	out = list(lines)
	i = 0
	while i < len(out):
		if not INV_HEAD.match(out[i]):
			i += 1
			continue
		j = i + 1
		by_sec = {}
		while j < len(out) and INV_ITEM.match(out[j]):
			m = X2_AMMO.match(out[j])
			if m:
				by_sec.setdefault(m.group(3), []).append(j)
			j += 1
		for ks in by_sec.values():
			if len(ks) != 2:
				continue
			ms = [X2_AMMO.match(out[k]) for k in ks]
			want = dict(zip(sorted(int(m.group(2)) for m in ms), sorted(int(m.group(4)) for m in ms)))
			for k, m in zip(ks, ms):
				out[k] = "%s%d%s" % (m.group(1), want[int(m.group(2))], m.group(5))
		i = j
	return out


def bag_x2(lines):
	"""The lines with every bag line's fp= masked and the counts of a repeated section sorted (HP_GOLDEN_X2)."""
	out = []
	for line in lines:
		m = BAG_LINE.match(line)
		if not m:
			out.append(line)
			continue
		entries = [e for e in m.group(3).split(",") if e]
		counts = {}
		for e in entries:
			if ":" in e:
				sec, n = e.rsplit(":", 1)
				counts.setdefault(sec, []).append(n)
		for sec in counts:
			counts[sec].sort(key=lambda v: (0, int(v), "") if v.isdigit() else (1, 0, v))
		order = []
		for e in entries:
			if ":" in e:
				sec = e.rsplit(":", 1)[0]
				order.append("%s:%s" % (sec, counts[sec].pop(0)))
			else:
				order.append(e)
		out.append("%sfp=*%s%s%s" % (m.group(1), m.group(2), ",".join(order), m.group(4)))
	return out


def first_difference(a, b):
	for i in range(max(len(a), len(b))):
		la = a[i] if i < len(a) else "<end>"
		lb = b[i] if i < len(b) else "<end>"
		if la != lb:
			return "line %d: run %r, golden %r" % (i + 1, la, lb)
	return None


def make_golden(target, folders):
	"""Writes the golden folder from recordings; returns the exit code (1: a check's discrete lines differ)."""
	os.makedirs(target, exist_ok=True)
	names = sorted(n for n in os.listdir(folders[0]) if re.match(r"^hp_[ab]_H\d+\.log$", n))
	unstable, code = [], 0
	for n in names:
		logs = []
		for f in folders:
			p = os.path.join(f, n)
			logs.append(read_lines(p) if os.path.isfile(p) else None)
		if any(l is None for l in logs):
			print("%s: missing in %s" % (n, [f for f, l in zip(folders, logs) if l is None]))
			code = 1
			continue
		shutil.copyfile(os.path.join(folders[0], n), os.path.join(target, n))
		mode, check = n[3], n[5:-4]
		if all(l == logs[0] for l in logs):
			print("%s: byte-equal in %d recordings" % (n, len(logs)))
			continue
		unstable.append("%s %s" % (check, mode))
		d = [discrete(l) for l in logs]
		same = all(x == d[0] for x in d)
		print("%s: not byte-equal (%s); discrete lines %s" % (n, first_difference(logs[1] if logs[1] != logs[0] else logs[2],
			logs[0]), "equal" if same else "DIFFER: " + str(first_difference(d[1] if d[1] != d[0] else d[2], d[0]))))
		if not same:
			code = 1
	with open(os.path.join(target, "unstable.txt"), "w") as f:
		f.write("# checks compared on their discrete lines only (three recordings were not byte-equal)\n")
		for u in unstable:
			f.write(u + "\n")
	print("golden %s: %d logs, unstable: %s" % (target, len(names), ", ".join(unstable) or "none"))
	return code


# ---------------------------------------------------------------------------------------------

def run(h, options):
	checks = []
	modes = env_list("HP_MODE", "a,b")
	asked = env_list("HP_CHECKS") or list(CHECKS)
	bad = [m for m in modes if m not in ("a", "b")] + [c for c in asked if c not in CHECKS]
	if bad:
		return [(False, "%s: unknown modes or checks %s" % (NAME, ",".join(bad)))]
	out = os.environ.get("HP_OUT") or os.path.join(h.OUT_DIR, "hp")
	golden = os.environ.get("HP_GOLDEN", "").strip()
	golden_x2_on = bool(golden) and os.environ.get("HP_GOLDEN_X2", "").strip() == "1"
	nohit = os.environ.get("HP_NOHIT", "1") == "1"
	walk_frames = int(os.environ.get("HP_WALK_FRAMES", "1200"))
	iso = os.environ.get("HP_ISO", "").strip()
	os.makedirs(out, exist_ok=True)
	unstable = unstable_set(golden) if golden else set()
	bin_dir = os.path.join(h.GAME_ROOT, "bin")
	stamp = "/".join(h_md5(os.path.join(bin_dir, n)) for n in ("xrGame.dll", "XR_3DA.exe"))
	print("NOTE %s: game bin md5 xrGame.dll/XR_3DA.exe = %s; modes %s; checks %s; out %s; golden %s%s; iso %s" % (NAME,
		stamp, ",".join(modes), ",".join(asked), out, golden or "-", " +X2" if golden_x2_on else "", iso or "unset(0)"),
		flush=True)

	def report(check, mode, status, reason):
		print("[hp] %s mode=%s %s %s" % (check, mode, status, reason), flush=True)
		if status != "SKIP":
			checks.append((status == "PASS", "%s %s mode=%s: %s" % (NAME, check, mode, reason)))

	h.install_user_save(USER_SAVE, SAVE)
	h.hide_level_scripts("l10_radar")
	driven = [c for c in asked if c not in SKIPPED]
	for mode in modes:
		for c in asked:
			if c in SKIPPED:
				report(c, mode, "SKIP", SKIPPED[c])
		if not driven:
			continue
		test = "hp_%s" % mode
		h.install_test(test, test_text(mode, driven, walk_frames))
		values = {
			"tas_replayer": "0" if mode == "a" else "1",
			"tas_replayer_level_scripts": "0",
			"tas_replayer_level_scripts_early": "0",
			"tas_replayer_saveloaded_default": "0",
			"tas_block_real_input": "1",
			"tas_lockstep": "1",
			"tas_lockstep_auto": "1",
			"tas_lockstep_realtime": "0",
			"tas_radar_exo_loot": "1",
			"tas_event_log": "1",
			"tas_test_nohit": "1" if nohit else "0",
			"g_autopickup": "off",
		}
		if iso:
			values["tas_replayer_ui_isolation"] = iso
		h.write_config(values, test)
		h.EXTRA_FLAGS[:] = ["-tas_test"]
		r = h.run_game(timeout_s=1500)
		if r.log_copy and os.path.isfile(r.log_copy):
			shutil.copyfile(r.log_copy, os.path.join(out, "hp_%s_game.log" % mode))
		problem = h.run_problem(r)
		print("NOTE %s mode %s: %.1f s, problem: %s" % (NAME, mode, r.seconds, problem or "none"), flush=True)
		checks.append((not problem, "%s game mode %s: %s" % (NAME, mode, problem or "ended normally")))
		secs = sections(r.log_lines)
		for c in driven:
			raw = secs.get(c)
			if raw is None:
				report(c, mode, "FAIL", "no section in the log (the game did not reach it)")
				continue
			kept = kept_lines(raw)
			evs = events(kept)
			ok, reason, obs, val = observe(c, kept, evs)
			log_lines = kept + obs + val
			path = os.path.join(out, "hp_%s_%s.log" % (mode, c))
			with open(path, "w", encoding="latin-1", newline="\n") as f:
				f.write("\n".join(log_lines) + "\n")
			status = "PASS" if ok else "FAIL"
			if golden:
				gp = os.path.join(golden, "hp_%s_%s.log" % (mode, c))
				if not os.path.isfile(gp):
					status, reason = "FAIL", "no golden %s; %s" % (gp, reason)
				else:
					g = read_lines(gp)
					mine = log_lines
					if golden_x2_on:
						g, mine = bag_x2(golden_x2(g)), bag_x2(log_lines)
					if is_unstable(unstable, c, mode):
						d = first_difference(discrete(mine), discrete(g))
						how = "discrete lines"
					else:
						d = first_difference(mine, g)
						how = "byte-equal"
					if golden_x2_on:
						how += ", golden+X2"
					if d:
						status, reason = "FAIL", "differs from the golden (%s) at %s; %s" % (how, d, reason)
					else:
						reason = "golden %s; %s" % (how, reason)
			report(c, mode, status, reason)
	h.EXTRA_FLAGS[:] = []
	return checks


def h_md5(path):
	import hashlib
	if not os.path.isfile(path):
		return "missing"
	with open(path, "rb") as f:
		return hashlib.md5(f.read()).hexdigest()[:8]


if __name__ == "__main__":
	if len(sys.argv) >= 4 and sys.argv[1] == "make-golden":
		sys.exit(make_golden(sys.argv[2], sys.argv[3:]))
	print("usage: python tools/tas_scenarios/hand_play.py make-golden <golden dir> <recording dir> [<recording dir> ...]")
	sys.exit(2)
