"""tas_ignore_item_collision: items the actor drops while the switch is 1 have no collision with the actor; at 0 every
drop collides as vanilla (the gunjump stays).

Input, only read: the user's gunjump spot save gunjump.sav (l12_stancia, actor at 893.330 -0.093 -225.496, holding
wpn_lr300 in the rifle slot, active, and wpn_abakan, wpn_ak74, wpn_val, medkit_scientic and antirad in the bag) from
BACKUP_DIR (IIC_SAVE_DIR overrides it). It is copied into the private saves folder as tas_test_iic. A level script
tas_test_iic.ltx (private script root, start_zone around the actor of the save, save_name tas_test_iic) autostarts the
variant's program at the load, in lockstep (tas_lockstep_auto 1), so every variant starts from the same world state and
runs the same ticks; one game start per variant. Foreign level scripts of l12_stancia are switched off for the run.
Configuration: tas_event_log 1 ([tas_event] reject/drop/press lines), g_autopickup off (the actor must not pick a
dropped item up again), tas_replayer_ui_isolation 1 (window double clicks by the tick clock), tas_test_world_log 1 with
tas_test_world_object <the watched item> (its position per tick), and "tas_editor_dev contactdump 1" before the load
(every contact of the actor's character while the program runs, written as "[tas_editor] cd c ... obj=<owner> ..."
lines when the program ends). The final @actor line comes from @wait_script_actor (the state the last tick left; a line
a few frames later is not deterministic, those frames run unpaced outside lockstep).

The drop from the inventory window: "inventory;waitPH(1);cursorX(104);cursorY(331);mouse1click;waitPH(1);drop;waitPH(3);
inventory". UI point 104,331 is the first bag cell (wpn_abakan at the first opening, wpn_ak74 after it is gone; measured
on a 1280x720 back-buffer screenshot of the open window, "tas_editor_ui screenshot", screen 130,310 x 0.8 / x 1.0667).
Traps met while building it (all vanilla or replayer behaviour of the pre-change build, nothing of the switch):
	- The "drop" pulse in the open inventory window drops the selected item AND the active weapon in the same tick (the
	  press goes on from the window to the actor; seen: wpn_abakan and the active wpn_lr300 both dropped at st=22,
	  with the window still open). So the window variants first make the binoculars active ("binoc;waitPH(60)"): their
	  slot is persistent and the actor refuses to drop them.
	- A click in the tick in which the window opens hits the layout of the previous opening; hence waitPH(1) first.
	- With tas_replayer_ui_isolation 0 and the harness's unpaced lockstep, two clicks 65 ticks apart are a real-time
	  double click: the second one moved wpn_ak74 into the rifle slot (wpn_lr300 to the bag) before the drop.
A window drop appears about 0.9 m above the feet beside the actor and falls to rest about 0.85 m away (yaw -53.3 deg
from the actor); its falling contacts with the actor are do_collide=0 (no joint). MOVE turns to it, walks onto it,
jumps on it and walks back over it: that is where the vanilla joints (j=1) come from and where A0's trace leaves N's.
A key drop of the active rifle looking down (G) touches the actor with joints right after the drop.

Variants (IIC_VARIANTS, comma list, default all):
	N   control: the window program without the drop (the cell is selected, nothing leaves the inventory).
	A0  tas_ignore_item_collision 0, drop of the bag rifle (wpn_abakan) from the window, MOVE.
	A1  as A0 with tas_ignore_item_collision 1 before the drop and 0 again after the window is closed (the stamp stays).
	C   1, drop of item 1 (first bag cell); 0; drop of item 2 (the first bag cell again, now the next rifle); MOVE.
	C0  the C program with both values 0 (vanilla twice; the golden of two drops).
	G0  the active wpn_lr300 dropped with the drop key, looking down (pitch 80), 0; MOVE (the gunjump's drop).
	G1  as G0 with 1 before the drop.

Checks:
	run complete        per run: no harness problem (h.run_problem), the driver finished, "script finished", at least
	                    the program's tick count in trace records, the autostart line.
	window drop         N: no drop by the actor and the press on the first bag cell names wpn_abakan. A0/A1/C/C0: the
	                    press named the expected item and exactly the expected drops by=actor happened (no stray drop
	                    of the active rifle). G0/G1: exactly one drop, wpn_lr300.
	switch exists       variants with 1: the log has no "! Unknown command:  tas_ignore_item_collision" (FAILs on a
	                    build without the switch, as it must).
	reject latency      per drop: ticks from the drop cell (the sum of the waitPH before it) to the [tas_event] drop
	                    line's st=; FAIL when the drop line is missing.
	A0 contact          vanilla: at least one cd contact line of the actor against the dropped item (with j=1, a
	                    joint); a missing dump FAILs.
	A1/G1 no contact    zero cd lines naming the dropped item (the dump must exist and hold other contacts, so an
	                    empty dump cannot pass); the item falls and rests (its world-object y drops by > 0.3 m from
	                    the drop and the last REST_TICKS samples are bit-equal); the drop line's actor_disp is 0,0,0.
	A1 = N              A1's trace is identical to N's (tools/tas_trace_compare.py): the drop leaves the actor exactly
	                    as if nothing was dropped.
	C                   zero cd lines with item 1, at least one j=1 line with item 2.
	G0 contact          at least one j=1 cd line with wpn_lr300.
	golden              IIC_GOLDEN=compare (default when the golden folder has a manifest): N, A0, C0 and G0 must be
	                    bit-identical to the golden of the pre-change build: the trace (compare tool) and the
	                    observation file (drop/reject/press lines without the frame tail, cd lines, world-object
	                    lines, @actor lines without gtime). A missing golden file FAILs.
	                    IIC_GOLDEN=record (or harness --record): writes them into IIC_GOLDEN_DIR with a manifest of
	                    the deployed binaries' md5; every golden variant is run twice and both runs must be identical
	                    (determinism), else nothing is written for it. A recording always runs every golden variant
	                    (whatever IIC_VARIANTS says), so the manifest describes one complete set.
	                    IIC_GOLDEN=off: no golden checks. IIC_GOLDEN_DIR overrides the folder.
NOTE lines: per variant the drops (tick, item, position, actor_disp), the contact counts per object, the trace's
first difference against N, the watched item's last position. Every run's observation file is also written to
intermediate/tas_tests/iic_obs_<label>.txt (for a diff against the golden).

Parts (IIC_PART=world|editor|drops|all, default all): world is the variants above; editor and drops are the parts below.

Editor part: the switch inside the TAS editor and in a plain replayer program. Two game starts, level scripts off
(tas_replayer_level_scripts_early 0, so tick 0 has a checkpoint).
1. editor: the project tas_test_iic_ed (script_type default, save_name tas_test_iic) has a program shaped like the
   user's: walk, "tas_ignore_item_collision 1;binoc;waitPH(60);" + WINDOW_DROP + "tas_ignore_item_collision 0;", then
   more than 100 ticks of movement (forward, a jump). The control project tas_test_iic_ctl is the same program with the
   two switch cells left out. Driver: the switch's status line in the menu; tas_editor_open the project, dump, notices,
   status line, close discard, status line in the menu; then tas_editor_open the control, dump, notices, close.
   Then the project tas_test_iic_hz: "tas_ignore_item_collision 1", 30 ticks, "iic_horizon_probe 1" (no such command:
   it ends the frozen prediction, and a live run in a session does not run it), 30 ticks, "tas_ignore_item_collision 0",
   movement. Its frozen horizon lies between the two switch cells, so the prediction is held with the switch at 1.
   Driver: tas_editor_open, dump, status; tas_editor_seek 0, status; tas_editor_seek 100000 (a live run from tick 0
   to the path's end, the horizon: the run is held there after the "1" cell), dump, status; tas_editor_seek 0 again,
   status; close discard, status in the menu.
2. replayer: load tas_test_iic, status line, tas_replayer_exec "tas_ignore_item_collision 1;waitPH(EXEC_TICKS)" (it
   ends without a 0), a status line while it runs, @wait_script, a status line after it.
Checks:
	E0 editor/replayer run complete: no run problem, the driver finished, no "[tas_editor] error", the dumps exist.
	E1 the frozen horizon of the project is not at a tas_ignore_item_collision cell (its reason does not name the
	   switch) and its horizon tick is beyond the tick of the "0" cell; the control project's horizon is also beyond
	   that tick (the program can be predicted there without the switch at all; otherwise E1 would prove nothing).
	   NOTE lines: both path lines, the "not predicted" lines and notices (a drop "is not predicted" and unvouches the
	   path from that tick: expected, pre-existing).
	E1c the project's horizon kind and tick equal the control's (in a frozen world the switch changes nothing).
	E2 "- tas_ignore_item_collision off" in the menu before the open, in the editor after the prediction and in the menu
	   after the close: the prediction leaves nothing switched on.
	E4 a prediction held between "1" and "0" leaks nothing: tas_test_iic_hz's frozen horizon reason names
	   iic_horizon_probe; the status is "off" after the open and after each seek to tick 0 (the checkpoint-0 restore
	   puts the switch back, TasEdSavestate's "strafebot" chunk), "on" after the live run (held at the horizon, after
	   the "1" cell: the run's own value) and "off" in the menu after the close; no "[tas_editor] checkpoint mismatch"
	   line in that run. Without the switch in the savestate a return to tick 0 kept the "on" of the held run.
	E3 the replayer: off before the program, on while it runs (the cell ran), off after it stopped (the program's start
	   value is put back).

Drops part (IIC_PART=drops; also in all, after the world part): the frozen prediction runs the actor's drops for the
inventory (weight, slots, active item), not for the item's fall (the design,
section 4). Level scripts off (ED_CONFIG), Verify pace
fast, checkpoints every 25 ticks, tas_event_log 1 (cond lines of the prediction w=fz, the live run w=lv, the true run
w=tr). Projects (script_type default, save_name tas_test_iic), each with DR_TAIL (walking and three jumps after the drop:
the jumps' power cost depends on the weight):
	P1   window drop of the bag rifle (wpn_abakan) with the binoculars active, tas_ignore_item_collision 1 (manual 9.3).
	P1n  P1 without the drop (the control: the cell is selected, nothing leaves).
	P2   the drop key on foot, active wpn_lr300, looking down, tas_ignore_item_collision 1.
	P3   window drop with the rifle active: the window drops wpn_abakan and the key also drops wpn_lr300 (trap 1).
	P4   P1 with tas_ignore_item_collision 0.
	P5c  P1 with the window closed in the drop's own tick ("drop;inventory"): at that tick boundary the drop is in flight
	     (requested, not yet rejected) and no window is open, so only the in-flight guard keeps a checkpoint from being
	     taken there.
Game 1 (editor): per project open, dump, notices, export the prediction's trace, tas_editor_verify, dump, export the live
trace, close. P1 also: P5 a seek to DR_SEEK_BEFORE (a checkpoint before the drop) and back to the end, an edit before the
drop (tas_editor_load_text, one waitPH longer) and back, "tas_editor_selftest quick 100 200"; P5b a seek to the drop
cell + 1 (a seek to the cell itself stops before the request's frame; at cell + 1 the request ran, the reject runs in the next tick) and on to
DR_SEEK_PAST (past a stored checkpoint after the drop). P5c also: a seek to DR_SEEK_BEFORE and to the end, and
"tas_editor_selftest quick 100 200" across its drop. Then P6: tas_editor_predict_drops 0, P1 and P2 opened again, then 1.
Games 2-4 (C1): the true run of P1, P2, P3 from the menu (installed as main.ltx, the default script, autostart at load).
Game 5 (P7): the user's radmain.ltx (only read) on a private copy of radarstart.sav (tas_test_iicrad), with the loot
line's Take All followed by a double click on the first cell of the actor's list (RAD_MOVE_CELL), which moves that item
to the corpse; tas_ignore_item_collision 0; opened with tas_editor_predict_drops 1 and 0.
IIC_DROPS=editor,c1,rad (default all three) picks the games.
Checks (each FAILs on missing evidence):
	switch          no "! Unknown command:  tas_editor_predict_drops" in any drops game.
	horizon         every project: horizon=end, horizon_tick >= the program's ticks.
	note            the path hash only guards the route: the drop moves the actor nowhere, so P1, P1n, P4 and P6's P1 share
	                one hash, and "hash stays P1's" proves nothing about the drop itself; the drop/epoch lines, the weight
	                steps and the notices carry the drop's checks.
	drops           P1-P4, P5c: the prediction's drop lines (w=fz) name the expected items and equal the live run's (st, item).
	weight          P1-P4, P5c: the prediction's cond weight changes on the live ticks by the live amounts (and does change).
	vouched         P1-P3, P5c: no notice with bit 16 or 25 and no "not predicted" line from the drop cell's tick on.
	cond            P1-P3, P5c: every cond field of the prediction equals the live run's on every tick.
	Verify          P1-P3, P5c: VERIFIED.  trace: the prediction's trace equals the live trace row for row.
	fall            P4: one unvouching bit-25 notice "the fall of '<item>' at tick N is not predicted: tas_ignore_item_collision 0:
	                live, the item can touch the actor" per drop, at the drop cell's tick .. +2, and no other.
	P1n control     its live weight never changes while P1's does, and the power of P1 and P1n differs after the drop cell
	                (so a prediction without the drop fails the weight, cond and Verify checks).
	P5              the seek and both edits log "epoch rule: reboot ... for=seek|text"; the hash after them is P1's (the
	                edit's is another); no re-run differs / checkpoint suspect or mismatch line; the self-test's "done"
	                line has fail=0 and no FAIL line.
	P5b             the seek back to the drop cell + 1 (the world after the request, before the reject) logs an epoch
	                reboot for=seek and the world epoch there, read from the last "[tas_editor] drop requested/reject ...
	                epoch=N" line, is odd (mid-drop); the seek on to DR_SEEK_PAST restores no
	                checkpoint directly (a reboot or a forward simulation), the hash stays P1's, the world epoch ends at 2.
	                P5 also wants world epoch 2 after its re-run to the end.
	P5c             the in-flight guard: exactly one "[tas_editor] drop in flight at tick <drop cell + 1>" line in the
	                prediction (the boundary after the drop's tick, window already closed); the seeks log no re-run
	                differs / checkpoint suspect or mismatch line and the hash after them is P5c's; the self-test's
	                "done" line has fail=0 and no FAIL line.
	P6              tas_editor_predict_drops 0: P1 has today's "key 'drop' in the inventory window at tick 122 is not
	                predicted" notice (bit 25, unvouching) and its "not predicted tick=122: key|drop" line, P2 today's
	                "drop at tick 30 is not run in the prediction" (bit 16); paths end at the end; hashes equal to
	                DR_OFF_HASH (the build before the feature) where pinned.
	C1              the true trace equals the live and the predicted trace, the true cond lines equal both, the true drops
	                equal the live drops.
	P7              a transfer line (w=fz) from=actor to=rad_stalker_dead; no "fall" notice or "not predicted ...: fall|"
	                line; path hash, notices and transfers equal with tas_editor_predict_drops 1 and 0.

Probe mode (IIC_PROBE=<program>, for measuring cells and menus again): one run of that program, its log, trace and the
newest "tas_editor_ui screenshot iic_<x>" picture as PNG go to IIC_OUT; IIC_WATCH names the watched object.
"""
import hashlib
import os
import re
import shutil
import struct

NAME = "ignore_item_collision"
ORDER = 9010

KEY = "tas_test_iic"
LEVEL = "l12_stancia"
BACKUP_DIR = os.environ.get("IIC_SAVE_DIR", os.path.expanduser(r"~\SRMOD-DEVELOPMENT\save_backups\2026-12-03_user_savedgames"))
USER_SAVE = "gunjump"
START = (893.330, -0.093, -225.496)
LOAD = "start server(%s/single/alife/load) client(localhost)" % KEY
GOLDEN_DIR = os.environ.get("IIC_GOLDEN_DIR", os.path.expanduser(r"~\SRMOD-DEVELOPMENT\save_backups\2026-12-05_iic_old_build\golden"))
RUN_TIMEOUT_S = 240
REST_TICKS = 20
CVAR = "tas_ignore_item_collision"
UNKNOWN = "! Unknown command:  " + CVAR

ABAKAN = "wpn_abakan10934"
LR300 = "wpn_lr30010446"
CELL = (104, 331)				# first bag cell, UI 1024x768

CONFIG = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "1",
	"tas_replayer_saveloaded_default": "0",
	"tas_lockstep": "0",
	"tas_lockstep_auto": "1",
	"tas_event_log": "1",
	"tas_test_world_log": "1",
	"g_autopickup": "off",
	# The window's double click by the tick clock, not by real time: the harness runs unpaced, so two clicks 65 ticks
	# apart came within the game's 250 ms and the second one moved the rifle to the slot before the drop.
	"tas_replayer_ui_isolation": "1",
}

# One tick between the opening and the click: a click in the tick in which the window opens hits the cell layout of the
# previous opening (in C the second click then hit an empty container cell, "at=CUICellContainer").
OPEN = "inventory;waitPH(1);cursorX(%d);cursorY(%d);mouse1click;waitPH(1);" % CELL
WINDOW_DROP = OPEN + "drop;waitPH(3);inventory;"
WINDOW_NODROP = OPEN + "waitPH(3);inventory;"
# Turn towards the spot where a window drop comes to rest (about 0.85 m away, yaw -53.3 degrees), walk onto the item,
# jump on it, walk back over it.
MOVE = "yaw(-53.3);waitPH(60);+forward;waitPH(40);-forward;waitPH(20);+jump;waitPH(2);-jump;waitPH(80);+back;waitPH(60);-back;waitPH(60)"
# The window variants first make the binoculars active: their slot is persistent, so the drop pulse that also reaches the
# actor while the window is open (see the module text) cannot drop an active rifle.
BINOC = "waitPH(20);binoc;waitPH(60);"
KEY_DROP = "pitch(80);waitPH(10);drop;waitPH(5);"

# label: (program, watched object, golden, expected window press sections, expected drops by the actor in order)
VARIANTS = {
	"N": (BINOC + "%s 0;" % CVAR + WINDOW_NODROP + MOVE, ABAKAN, True, ["wpn_abakan"], []),
	"A0": (BINOC + "%s 0;" % CVAR + WINDOW_DROP + "%s 0;" % CVAR + MOVE, ABAKAN, True, ["wpn_abakan"], ["wpn_abakan"]),
	"A1": (BINOC + "%s 1;" % CVAR + WINDOW_DROP + "%s 0;" % CVAR + MOVE, ABAKAN, False, ["wpn_abakan"], ["wpn_abakan"]),
	"C": (BINOC + "%s 1;" % CVAR + WINDOW_DROP + "%s 0;waitPH(60);" % CVAR + WINDOW_DROP + MOVE, ABAKAN, False,
		["wpn_abakan", "wpn_ak74"], ["wpn_abakan", "wpn_ak74"]),
	"C0": (BINOC + "%s 0;" % CVAR + WINDOW_DROP + "%s 0;waitPH(60);" % CVAR + WINDOW_DROP + MOVE, ABAKAN, True,
		["wpn_abakan", "wpn_ak74"], ["wpn_abakan", "wpn_ak74"]),
	"G0": ("waitPH(20);%s 0;" % CVAR + KEY_DROP + "%s 0;" % CVAR + MOVE, LR300, True, [], ["wpn_lr300"]),
	"G1": ("waitPH(20);%s 1;" % CVAR + KEY_DROP + "%s 0;" % CVAR + MOVE, LR300, False, [], ["wpn_lr300"]),
}
ORDER_OF_VARIANTS = ["N", "A0", "A1", "C", "C0", "G0", "G1"]

EVENT = re.compile(r"^\[tas_event\] st=(-?\d+) (.*?)(?: \| .*)?$")
DROP = re.compile(r"^drop (\S+) id=(\d+) by=(\S+) item=(\S+),(\S+),(\S+) actor_disp=(\S+),(\S+),(\S+)$")
PRESS = re.compile(r"^press btn=1 .* at=cell:(\S+?):(\d+) ")
CD_C = re.compile(r"^\[tas_editor\] cd c t=(\d+) .* j=(\d) .* obj=(\S+) ")
WORLD_OBJECT = re.compile(r"^\[tas_test\] world object tick=(\d+) name=(\S+) (?:pos=([0-9A-F]{8}) ([0-9A-F]{8}) ([0-9A-F]{8})|absent)$")
ACTOR = re.compile(r"^(\[tas_test\] actor tick=\d+ pos=\S+ \S+ \S+ health=\S+ power=\S+) gtime=\S+ (steps=\S+ vel=\S+ \S+ \S+)$")
AUTOSTART = re.compile(r"^\[tas_replayer\] autostart at tick (\d+) step (\d+)")


def fbits(word):
	return struct.unpack(">f", bytes.fromhex(word))[0]


def env_list(name, default):
	return [v.strip() for v in os.environ.get(name, default).split(",") if v.strip()]


def program_ticks(program):
	return sum(int(n) for n in re.findall(r"waitPH\((\d+)\)", program))


def drop_cell_ticks(program):
	"""The program tick of every "drop" token: the sum of the waitPH before it."""
	ticks, now = [], 0
	for token in program.split(";"):
		token = token.strip()
		m = re.match(r"waitPH\((\d+)\)$", token)
		if m:
			now += int(m.group(1))
		elif token == "drop":
			ticks.append(now)
	return ticks


def script_text(program):
	return "\n".join(["[script_stats]", "script_type = level", "level_name = %s" % LEVEL,
		"start_zone = zone(%.3f, %.3f, %.3f | 0.3, 0.3, 0.3, 0, 0)" % START, "save_name = %s" % KEY, "", "[script_event]",
		program, ""])


def test_text(label, watch):
	return "\n".join(["@log iic %s begin" % label, "@timeout %d" % (RUN_TIMEOUT_S - 60), "@wait_menu", "tas_trace iic_%s" % label,
		"tas_editor_dev contactdump 1", "tas_test_world_object %s" % watch, LOAD, "@wait_script_start",
		"@log iic %s script started" % label, "@wait_script_actor", "@wait_frames 5", "tas_editor_dev inventory 0",
		"@log iic %s end" % label, "@flush", "quit", ""])


# ---------------------------------------------------------------------------------------------
# One run and its evidence.

def evidence(lines):
	ev = {"drops": [], "press": [], "cd": [], "world": [], "actor": [], "obs": [], "autostart": None, "unknown": False,
		"finished": "[tas_replayer] script finished" in lines, "cd_dump": False}
	for line in lines:
		if line.startswith(UNKNOWN):
			ev["unknown"] = True
		m = AUTOSTART.match(line)
		if m and ev["autostart"] is None:
			ev["autostart"] = int(m.group(1))
		if line.startswith("[tas_editor] cd begin"):
			ev["cd_dump"] = True
	start = ev["autostart"]
	for line in lines:
		m = EVENT.match(line)
		if m:
			st, body = int(m.group(1)), m.group(2)
			d = DROP.match(body)
			if d and d.group(3) == "actor" and st >= 0:
				ev["drops"].append({"st": st, "section": d.group(1), "id": int(d.group(2)), "name": d.group(1) + d.group(2),
					"pos": tuple(float(d.group(k)) for k in (4, 5, 6)), "disp": tuple(float(d.group(k)) for k in (7, 8, 9))})
			p = PRESS.match(body)
			if p and st >= 0:
				ev["press"].append((st, p.group(1), int(p.group(2))))
			if st >= 0 and body.split(" ", 1)[0] in ("drop", "reject", "press", "release", "open", "close"):
				ev["obs"].append("[tas_event] st=%d %s" % (st, body))
			continue
		m = CD_C.match(line)
		if m:
			ev["cd"].append((int(m.group(1)), int(m.group(2)), m.group(3)))
			ev["obs"].append(line)
			continue
		m = WORLD_OBJECT.match(line)
		if m and start is not None and int(m.group(1)) >= start:
			ev["world"].append((int(m.group(1)), None if m.group(3) is None else tuple(fbits(m.group(k)) for k in (3, 4, 5)),
				line))
			ev["obs"].append(line)
			continue
		m = ACTOR.match(line)
		if m:
			ev["actor"].append(line)
			ev["obs"].append(m.group(1) + " " + m.group(2))
	return ev


def contacts(ev, name):
	lines = [c for c in ev["cd"] if c[2] == name]
	return len(lines), len([c for c in lines if c[1] == 1])


def object_counts(ev):
	counts = {}
	for _, j, name in ev["cd"]:
		total, joints = counts.get(name, (0, 0))
		counts[name] = (total + 1, joints + j)
	return counts


def run_variant(h, label, out_label=None):
	program, watch, _, _, _ = VARIANTS[label]
	out_label = out_label or label
	h.install_appdata_script(KEY + ".ltx", script_text(program))
	h.install_test(NAME, test_text(out_label, watch))
	h.write_config(CONFIG, NAME)
	result = h.run_game(RUN_TIMEOUT_S)
	trace = h.keep_trace("iic_%s" % out_label, NAME)
	ev = evidence(result.log_lines)
	ev["result"], ev["trace"], ev["program"], ev["watch"], ev["label"] = result, trace, program, watch, out_label
	records = h.trace_records(trace)
	reasons = [p for p in (h.run_problem(result),) if p]
	if not ev["finished"]:
		reasons.append("no '[tas_replayer] script finished'")
	if ev["autostart"] is None:
		reasons.append("no autostart line")
	if records is None or records < program_ticks(program):
		reasons.append("%s trace records (want >= %d)" % (records, program_ticks(program)))
	ev["obs_path"] = os.path.join(h.OUT_DIR, "iic_obs_%s.txt" % out_label)
	os.makedirs(h.OUT_DIR, exist_ok=True)
	with open(ev["obs_path"], "w", encoding="latin-1", newline="\n") as f:
		f.write(obs_text(ev))
	ev["complete"] = (not reasons, "iic %s run complete (%s records, %.0f s)%s" % (out_label, records, result.seconds,
		": " + "; ".join(reasons) if reasons else ""))
	for d in ev["drops"]:
		print("NOTE iic %s drop st=%d %s item=%.3f,%.3f,%.3f actor_disp=%g,%g,%g" % ((out_label, d["st"], d["name"]) + d["pos"]
			+ d["disp"]), flush=True)
	print("NOTE iic %s contacts per object (lines, j=1): %s" % (out_label, object_counts(ev)), flush=True)
	if ev["world"]:
		print("NOTE iic %s %s last world object line: %s" % (out_label, watch, ev["world"][-1][2]), flush=True)
	return ev


# ---------------------------------------------------------------------------------------------
# Checks.

def drop_check(ev, label):
	_, _, _, presses, drops = VARIANTS[label]
	got_press = [p[1] for p in ev["press"]]
	got_drops = [d["section"] for d in ev["drops"]]
	ok = len(got_press) == len(presses) and all(w is None or w == g for w, g in zip(presses, got_press))
	ok = ok and len(got_drops) == len(drops) and all(w is None or w == g for w, g in zip(drops, got_drops))
	if label.startswith("C") and len(got_press) == 2 and len(got_drops) == 2:
		ok = ok and got_press[1] == got_drops[1] and got_drops[1] != got_drops[0]
	return (ok, "iic %s drops: presses %s (want %s), drops by the actor %s (want %s)" % (ev["label"], got_press, presses,
		got_drops, drops))


def latency_checks(ev):
	checks = []
	cells = drop_cell_ticks(ev["program"])
	for i, cell in enumerate(cells):
		if i < len(ev["drops"]):
			d = ev["drops"][i]
			lat = d["st"] - cell
			checks.append((0 <= lat <= 10, "iic %s reject latency of drop %d (%s): drop cell tick %d, drop line st=%d, %d tick(s)" % (
				ev["label"], i + 1, d["name"], cell, d["st"], lat)))
		else:
			checks.append((False, "iic %s reject latency of drop %d: no drop line (drop cell tick %d)" % (ev["label"], i + 1, cell)))
	return checks


def switch_check(ev):
	return (not ev["unknown"], "iic %s the console knows %s%s" % (ev["label"], CVAR,
		"" if not ev["unknown"] else ": the log has '%s' (a build without the switch)" % UNKNOWN))


def contact_check(ev, name, want):
	"""want 'some': at least one j=1 line; 'none': no line at all (the dump must exist and hold other contacts)."""
	total, joints = contacts(ev, name)
	if not ev["cd_dump"]:
		return (False, "iic %s contacts with %s: no contact dump in the log" % (ev["label"], name))
	if want == "some":
		return (joints > 0, "iic %s actor contacts with %s: %d lines, %d with a joint (want >= 1 joint)" % (ev["label"], name,
			total, joints))
	others = len(ev["cd"]) - total
	return (total == 0 and others > 0, "iic %s actor contacts with %s: %d lines (want 0; %d other contact lines in the dump)" % (
		ev["label"], name, total, others))


def rest_check(ev, name):
	drop = next((d for d in ev["drops"] if d["name"] == name), None)
	if drop is None:
		return (False, "iic %s %s falls and rests: no drop line" % (ev["label"], name))
	after = [w for w in ev["world"] if w[1] is not None and w[0] - (ev["autostart"] or 0) > drop["st"]]
	if len(after) < REST_TICKS:
		return (False, "iic %s %s falls and rests: %d world object samples after the drop" % (ev["label"], name, len(after)))
	last = after[-REST_TICKS:]
	still = all(w[1] == last[0][1] for w in last)
	fell = drop["pos"][1] - last[-1][1][1]
	disp0 = drop["disp"] == (0.0, 0.0, 0.0)
	return (still and fell > 0.3 and disp0, "iic %s %s falls and rests: from y=%.3f to y=%.3f (fell %.3f m, want > 0.3), last %d "
		"samples %s, actor_disp %s (want 0,0,0)" % (ev["label"], name, drop["pos"][1], last[-1][1][1], fell, REST_TICKS,
		"equal" if still else "NOT equal", ",".join("%g" % v for v in drop["disp"])))


# ---------------------------------------------------------------------------------------------
# Golden.

def md5(path):
	with open(path, "rb") as f:
		return hashlib.md5(f.read()).hexdigest()


def deployed_md5(h):
	return {name: md5(os.path.join(h.GAME_ROOT, "bin", name)) for name in ("xrGame.dll", "XR_3DA.exe")}


def golden_paths(label):
	return os.path.join(GOLDEN_DIR, "iic_%s_trace.txt" % label), os.path.join(GOLDEN_DIR, "iic_%s_obs.txt" % label)


def obs_text(ev):
	return "\n".join(ev["obs"]) + "\n"


def golden_mode(options):
	mode = os.environ.get("IIC_GOLDEN", "")
	if getattr(options, "record", False):
		mode = "record"
	if not mode:
		mode = "compare" if os.path.isfile(os.path.join(GOLDEN_DIR, "manifest.txt")) else "off"
	return mode


def compare_golden(h, ev):
	trace_g, obs_g = golden_paths(ev["label"])
	missing = [p for p in (trace_g, obs_g) if not os.path.isfile(p)]
	if missing:
		return (False, "iic %s golden: missing %s" % (ev["label"], ", ".join(missing)))
	same_trace, line = h.identical_traces(trace_g, ev["trace"])
	want = h.read_text(obs_g).replace("\r\n", "\n")
	got = obs_text(ev)
	diff = None
	if want != got:
		a, b = want.split("\n"), got.split("\n")
		i = next((k for k, (x, y) in enumerate(zip(a, b)) if x != y), min(len(a), len(b)))
		diff = "first difference at line %d: golden %r, now %r" % (i + 1, a[i] if i < len(a) else None, b[i] if i < len(b) else None)
	return (same_trace and diff is None, "iic %s bit-identical to the golden of the old build: trace %s; observations %s" % (
		ev["label"], line, "equal (%d lines)" % len(ev["obs"]) if diff is None else diff))


# ---------------------------------------------------------------------------------------------
# Editor part: the frozen prediction runs through the switch's cells; nothing leaks after a stopped program.

ED_KEY = "tas_test_iic_ed"
CTL_KEY = "tas_test_iic_ctl"
ED_TIMEOUT_S = 400
EXEC_TICKS = 300
ED_WALK = "waitPH(20);+forward;waitPH(30);-forward;waitPH(10);"
ED_TAIL = "+forward;waitPH(40);+jump;waitPH(2);-jump;waitPH(60);yaw(90);waitPH(20);-forward;waitPH(40)"
ED_PROGRAM = ED_WALK + "%s 1;binoc;waitPH(60);" % CVAR + WINDOW_DROP + "%s 0;" % CVAR + ED_TAIL
CTL_PROGRAM = ED_WALK + "binoc;waitPH(60);" + WINDOW_DROP + ED_TAIL
HZ_KEY = "tas_test_iic_hz"
HZ_PROBE = "iic_horizon_probe"
HZ_PROGRAM = ED_WALK + "%s 1;waitPH(30);%s 1;waitPH(30);%s 0;" % (CVAR, HZ_PROBE, CVAR) + ED_TAIL
ED_CONFIG = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "0",
	"tas_replayer_saveloaded_default": "1",
	"tas_replayer_level_scripts_early": "0",
	"tas_lockstep": "0",
	"tas_lockstep_auto": "1",
	"tas_strafebot": "0",
	"tas_event_log": "1",
	"g_autopickup": "off",
	"tas_replayer_ui_isolation": "1",
}
ED_PATH = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=(\S+) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=(-?\d+)")
ED_NOTICE = re.compile(r"^\[tas_editor\] notice tick=(\d+) bits=([0-9a-f]+) unvouching=(\d) reason=(.*)$")
STATUS = "- %s " % CVAR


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


def project_script(program):
	return "\n".join(["; Written by tools/tas_scenarios/ignore_item_collision.py (editor part).", "", "[script_stats]",
		"script_type = default", "save_name = %s" % KEY, "", "[script_event]", program, ""])


def install_project(h, key, program):
	h.install_appdata_script(key + ".ltx", project_script(program))
	target = os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")
	for path in (target + ".tmp", target + ".autosave", target + ".autosave.found", target + ".path", target + ".path.tmp",
			target + ".path.old"):
		if path not in h._added_files:
			h._added_files.append(path)


def editor_test_text():
	return "\n".join(["@log iic ed begin", "@timeout %d" % (ED_TIMEOUT_S - 60), "@wait_menu", CVAR, "@log iic ed menu",
		"tas_editor_open " + ED_KEY, "@wait editor edit", "@log iic ed opened", "tas_editor_dump", "tas_editor_notices", CVAR,
		"@log iic ed opened end", "@flush", "tas_editor_close discard", "@wait_menu", CVAR, "@log iic ed closed", "@flush",
		"tas_editor_open " + CTL_KEY, "@wait editor edit", "@log iic ctl opened", "tas_editor_dump", "tas_editor_notices",
		"@log iic ctl opened end", "@flush", "tas_editor_close discard", "@wait_menu", "@log iic ed end", "@flush",
		"tas_editor_open " + HZ_KEY, "@wait editor edit", "@log iic hz opened", "tas_editor_dump", CVAR, "@log iic hz opened end",
		"tas_editor_seek 0", "@wait editor edit", CVAR, "@log iic hz zero", "tas_editor_seek 100000", "@wait editor edit",
		"@log iic hz run", "tas_editor_dump", CVAR, "@log iic hz run end", "tas_editor_seek 0", "@wait editor edit", CVAR,
		"@log iic hz zero2", "@flush", "tas_editor_close discard", "@wait_menu",
		CVAR, "@log iic hz closed", "@flush", "quit", ""])


def exec_test_text():
	return "\n".join(["@log iic ex begin", "@timeout %d" % (RUN_TIMEOUT_S - 60), "@wait_menu", LOAD, "@wait_level",
		"@wait_frames 30", CVAR, "@log iic ex before", 'tas_replayer_exec "%s 1;waitPH(%d);"' % (CVAR, EXEC_TICKS),
		"@wait_script_start", "@wait_frames 20", CVAR, "@log iic ex during", "@wait_script", "@wait_frames 5", CVAR,
		"@log iic ex after", "@flush", "quit", ""])


def statuses(lines, marker):
	"""The switch's status lines in the log up to the "[tas_test] <marker>" line, from the previous marker on."""
	found = []
	for line in lines:
		if line.startswith("[tas_test] iic "):
			if line == "[tas_test] " + marker:
				return found
			found = []
		elif line.startswith(STATUS):
			found.append(line[len(STATUS):].strip())
	return None


def ed_complete(h, label, result, extra):
	reasons = [p for p in (h.run_problem(result),) if p]
	if not result.driver_finished():
		reasons.append("the driver did not finish")
	reasons += [l for l in result.log_lines if l.startswith("[tas_editor] error")][:3]
	reasons += extra
	return (not reasons, "iic %s run complete (%.0f s)%s" % (label, result.seconds, ": " + "; ".join(reasons) if reasons else ""))


def editor_part(h):
	checks = []
	install_project(h, ED_KEY, ED_PROGRAM)
	install_project(h, CTL_KEY, CTL_PROGRAM)
	install_project(h, HZ_KEY, HZ_PROGRAM)
	on_tick, off_tick = cell_tick(ED_PROGRAM, CVAR + " 1"), cell_tick(ED_PROGRAM, CVAR + " 0")
	h.note("iic editor program (%d ticks; '1' cell at tick %d, '0' cell at tick %d): %s" % (program_ticks(ED_PROGRAM), on_tick,
		off_tick, ED_PROGRAM))

	# 1. The editor.
	h.install_test(NAME, editor_test_text())
	h.write_config(ED_CONFIG, NAME)
	result = h.run_game(ED_TIMEOUT_S)
	log = result.log_lines
	ed = between(log, "[tas_test] iic ed opened", "[tas_test] iic ed opened end")
	ctl = between(log, "[tas_test] iic ctl opened", "[tas_test] iic ctl opened end")
	ed_path = [m.groups() for m in (ED_PATH.match(l) for l in ed or []) if m]
	ctl_path = [m.groups() for m in (ED_PATH.match(l) for l in ctl or []) if m]
	missing = []
	if not ed_path:
		missing.append("no path line of %s" % ED_KEY)
	if not ctl_path:
		missing.append("no path line of %s" % CTL_KEY)
	checks.append(ed_complete(h, "editor", result, missing))
	for line in log:
		if line.startswith("[tas_editor] not predicted") or line.startswith("[tas_editor] predicted ") \
				or line.startswith("[tas_editor] path ") or "console" in line and line.startswith("[tas_editor]"):
			h.note("iic editor: " + line)
	for label, lines in (("project", ed or []), ("control", ctl or [])):
		for m in (ED_NOTICE.match(l) for l in lines):
			if m:
				h.note("iic editor %s notice: %s" % (label, m.group(0)[len("[tas_editor] "):]))
	if ed_path and ctl_path:
		p, c = ed_path[-1], ctl_path[-1]
		reason, tick = p[5], int(p[4])
		ok = CVAR not in reason and tick > off_tick and int(c[4]) > off_tick and CVAR not in c[5]
		checks.append((ok, "iic E1 the prediction runs past the switch's cells: project horizon=%s horizon_tick=%d reason=%r "
			"unvouched_from=%s (want no '%s' in the reason and tick > %d, the '0' cell); control horizon=%s horizon_tick=%s "
			"reason=%r (want tick > %d)" % (p[3], tick, reason, p[6], CVAR, off_tick, c[3], c[4], c[5], off_tick)))
		checks.append((p[3] == c[3] and p[4] == c[4], "iic E1c project horizon %s/%s equals the control's %s/%s (path ticks %s/%s, "
			"hash %s/%s)" % (p[3], p[4], c[3], c[4], p[0], c[0], p[1], c[1])))
	else:
		checks.append((False, "iic E1 the prediction runs past the switch's cells: %s" % "; ".join(missing)))
	menu = statuses(log, "iic ed menu")
	inside = statuses(log, "iic ed opened end")
	closed = statuses(log, "iic ed closed")
	ok = menu == ["off"] and inside == ["off"] and closed == ["off"]
	checks.append((ok, "iic E2 nothing leaks from the prediction: status in the menu %s, in the editor after the prediction %s, "
		"in the menu after the close %s (want ['off'] each)" % (menu, inside, closed)))
	hz_open = between(log, "[tas_test] iic hz opened", "[tas_test] iic hz opened end")
	hz_run = between(log, "[tas_test] iic hz run", "[tas_test] iic hz run end")
	hz_path = [m.groups() for m in (ED_PATH.match(l) for l in hz_open or []) if m]
	hz_end = [m.groups() for m in (ED_PATH.match(l) for l in hz_run or []) if m]
	opened, zero = statuses(log, "iic hz opened end"), statuses(log, "iic hz zero")
	ran, closed = statuses(log, "iic hz run end"), statuses(log, "iic hz closed")
	zero2 = statuses(log, "iic hz zero2")
	mismatch = [l for l in log if l.startswith("[tas_editor] checkpoint mismatch")]
	held = bool(hz_path) and HZ_PROBE in hz_path[-1][5]
	ok = (held and opened == ["off"] and zero == ["off"] and ran == ["on"] and zero2 == ["off"] and closed == ["off"]
		and not mismatch)
	checks.append((ok, "iic E4 a prediction held between the switch's cells leaks nothing: horizon %s (want the reason to "
		"name %s); status after the open %s, after the seek to 0 %s, after the live run %s (path %s; want ['on'], held "
		"after the '1' cell), after the second seek to 0 %s, in the menu after the close %s (want ['off'] for these); "
		"checkpoint mismatch lines %s" % (
		"%s/%s reason=%r" % (hz_path[-1][3], hz_path[-1][4], hz_path[-1][5]) if hz_path else "missing", HZ_PROBE, opened, zero,
		ran, "ticks=%s status=%s" % (hz_end[-1][0], hz_end[-1][2]) if hz_end else "missing", zero2, closed,
		mismatch[:2] or "none")))

	# 2. A plain replayer program that ends at 1.
	h.install_test(NAME, exec_test_text())
	h.write_config(ED_CONFIG, NAME)
	result = h.run_game(RUN_TIMEOUT_S)
	log = result.log_lines
	before, during, after = statuses(log, "iic ex before"), statuses(log, "iic ex during"), statuses(log, "iic ex after")
	finished = "[tas_replayer] script finished" in log
	checks.append(ed_complete(h, "replayer", result, [] if finished else ["no '[tas_replayer] script finished'"]))
	for line in log:
		if line.startswith("[tas_replayer]") and ("exec" in line or "finished" in line or "stopped" in line or "restor" in line):
			h.note("iic replayer: " + line)
	ok = before == ["off"] and during == ["on"] and after == ["off"]
	checks.append((ok, "iic E3 a program that ends at 1 puts the switch back: before %s, while it runs %s, after it stopped %s "
		"(want ['off'], ['on'], ['off'])" % (before, during, after)))
	return checks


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


# ---------------------------------------------------------------------------------------------
# Drops part (IIC_PART=drops): the frozen prediction runs the actor's drops for the inventory, not for the item's fall
# (the design, section 4). See the module text.

DROPS = "tas_editor_predict_drops"
DROPS_UNKNOWN = "! Unknown command:  " + DROPS
DR_TIMEOUT_S = 1200
DR_C1_TIMEOUT_S = 240
DR_RAD_TIMEOUT_S = 900
# Jumps and walking after the drop: every jump costs jump_power + jump_weight_power * weight / max_weight, so the power of
# the ticks after a jump tells whether the drop changed the weight.
DR_TAIL = ("+forward;waitPH(30);+jump;waitPH(2);-jump;waitPH(50);+jump;waitPH(2);-jump;waitPH(50);-forward;waitPH(20);+jump;"
	"waitPH(2);-jump;waitPH(60)")
DR_BINOC = "binoc;waitPH(60);"
# label: (project key, program, sections the actor drops (sorted), vouched)
DR_VARIANTS = {
	"P1": ("tas_test_iicd_p1", ED_WALK + "%s 1;" % CVAR + DR_BINOC + WINDOW_DROP + "%s 0;" % CVAR + DR_TAIL, ["wpn_abakan"], True),
	"P1n": ("tas_test_iicd_p1n", ED_WALK + "%s 1;" % CVAR + DR_BINOC + WINDOW_NODROP + "%s 0;" % CVAR + DR_TAIL, [], True),
	"P2": ("tas_test_iicd_p2", "waitPH(20);%s 1;" % CVAR + KEY_DROP + "%s 0;pitch(0);" % CVAR + DR_TAIL, ["wpn_lr300"], True),
	"P3": ("tas_test_iicd_p3", ED_WALK + "%s 1;" % CVAR + WINDOW_DROP + "%s 0;" % CVAR + DR_TAIL, ["wpn_abakan", "wpn_lr300"], True),
	"P4": ("tas_test_iicd_p4", ED_WALK + "%s 0;" % CVAR + DR_BINOC + WINDOW_DROP + DR_TAIL, ["wpn_abakan"], False),
	"P5c": ("tas_test_iicd_p5c", ED_WALK + "%s 1;" % CVAR + DR_BINOC + OPEN + "drop;inventory;waitPH(3);" + "%s 0;" % CVAR + DR_TAIL,
		["wpn_abakan"], True),
}
DR_ORDER = ["P1", "P1n", "P2", "P3", "P4", "P5c"]
DR_INFLIGHT = re.compile(r"^\[tas_editor\] drop in flight at tick (-?\d+): (\S+) id=(\d+)")
DR_C1 = ["P1", "P2", "P3"]
# P5: a checkpoint before the drop (interval 25), an edit before the drop (and back), the self-test's E3 range across it.
DR_SEEK_BEFORE = 100
DR_EDIT = ("-forward;waitPH(10);", "-forward;waitPH(11);")
DR_SELFTEST = (100, 200)
# P5b: a seek to the drop cell's tick + 1 stands between the window drop's request (it runs in the frame that logs the
# drop token's tick, after a seek to that tick has stopped: seen in round 1) and its reject (the next frame, after the cond
# line of cell + 1); then on past a stored checkpoint.
DR_SEEK_PAST = 310
# P6 (tas_editor_predict_drops 0): the path hashes of the build before the feature (xrGame 977bf339, XR_3DA 1fb48971);
# None: not pinned, the hash is only printed.
DR_OFF_HASH = {"P1": "EF2DDB21", "P2": "F4627FFA"}
NOTICE_NOT_RUN_BIT = 1 << 16		# eNoticeItemNotRun
NOTICE_NOT_PREDICTED_BIT = 1 << 25	# kNoticeNotPredicted
FALL_REASON = "the fall of '"
FALL_WHY = "is not predicted: tas_ignore_item_collision 0: live, the item can touch the actor"
DR_MARK = "[tas_test] iicd "
DR_COND = re.compile(r"^\[tas_event\] st=(-?\d+) cond (.*?) \| w=(\S+) ")
DR_DROP = re.compile(r"^\[tas_event\] st=(-?\d+) drop (\S+) id=(\d+) by=actor .* \| w=(\S+) ")
DR_TRANSFER = re.compile(r"^\[tas_event\] st=(-?\d+) transfer (\S+) id=(\d+) from=(\S+) to=(\S+) \| w=(\S+) ")
DR_PRESS = re.compile(r"^\[tas_event\] st=(-?\d+) press .* \| w=(\S+) ")
DR_VERIFY = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
DR_EPOCH = re.compile(r"^\[tas_editor\] epoch rule: reboot world_epoch=(\d+) target_epoch=(\d+) tick=(\d+) for=(\S+)")
DR_FRAME = re.compile(r"\| w=\S+ f=(\d+) ")
# The frozen world's epoch (TasFrozenEpoch) after each drop operation. The dump's "world epoch=" line is the advance's
# epoch tick (CSession::WorldEpochTick), not this counter.
DR_DROP_EPOCH = re.compile(r"^\[tas_editor\] drop (requested|reject): (\S+) id=(\d+) .*epoch=(\d+)$")
DR_RESTORED = re.compile(r"^\[tas_editor\] checkpoint restored tick=(\d+) for (\S+)")
DR_NOT_PREDICTED = re.compile(r"^\[tas_editor\] not predicted tick=(-?\d+): (\S+)")
DR_DIFFERS = re.compile(r"^\[tas_editor\] (warning: re-run differs|checkpoint (suspect(ed|ion)|mismatch))")
DR_SELFTEST_DONE = re.compile(r"^\[tas_editor\] selftest done pass=(\d+) fail=(\d+)")
DR_SELFTEST_FAIL = re.compile(r"^\[tas_editor\] selftest (\S+) FAIL")
# Radar (P7): the user's radmain.ltx (only read) on a private copy of radarstart.sav, as frozen_corpse_use.py.
RAD_USER_SAVE = "radarstart"
RAD_USER_SCRIPT = "radmain.ltx"
RAD_KEY = "tas_test_iicrad"
RAD_LEVEL = "l10_radar"
RAD_CORPSE = "rad_stalker_dead"
RAD_USE_LINE = "use;mouse1click; cursorX(880); cursorY(960);mouse1click;waitPH(1);use;"
# After Take All (880,960) a double click on the first cell of the actor's list (carbody_new.xml: our list at 49..311 x
# 305..715, the same offset as the corpse cell 781,346 of loot_live_vs_true.py) moves that item to the corpse.
RAD_MOVE_CELL = (116, 346)
RAD_MOVE_LINE = ("use;mouse1click; cursorX(880); cursorY(960);mouse1click;waitPH(1);cursorX(%d); cursorY(%d);mouse1click;mouse1click;"
	"waitPH(1);use;" % RAD_MOVE_CELL)
RAD_CONFIG = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "0",
	"tas_replayer_level_scripts_early": "1",
	"tas_replayer_saveloaded_default": "1",
	"tas_lockstep": "0",
	"tas_lockstep_auto": "1",
	"tas_lockstep_realtime": "1",
	"tas_stamina_mapswitch": "1",
	"tas_block_real_input": "1",
	"tas_strafebot": "1",
	"tas_strafebot_side": "0",
	"tas_strafebot_kick_margin": "0.0001",
	"tas_strafebot_band_margin": "0.0001",
	"tas_strafebot_nofrontback": "1",
	"tas_strafebot_smoothcam": "1",
	"tas_strafebot_smoothcam_fadetime": "350",
	"tas_strafebot_log": "0",
	"tas_zone_crows": "1",
	"cam_inert": "0.1",
	"g_always_run": "on",
	"g_autopickup": "off",
	"hud_crosshair": "on",
	"tas_editor_checkpoint_ticks": "25",
	"tas_event_log": "1",
	"tas_ignore_item_collision": "0",
}


FEEL_TOUCH = "m_feel_touch"		# the known latent near-character compare (frozen_corpse_use.py): noted, not failed


def read_rows(path):
	"""{tick: the whole row} of a trace (as frozen_corpse_use.py)."""
	rows = {}
	if path and os.path.isfile(path):
		with open(path, "r", encoding="ascii", errors="replace") as f:
			for line in f:
				if line.strip() and not line.startswith("#"):
					rows[int(line.split()[0])] = line.strip()
	return rows


def first_difference(a, b):
	"""The first tick whose rows differ (or that one of the traces lacks), -1 when none does."""
	return next((t for t in sorted(set(a) | set(b)) if a.get(t) != b.get(t)), -1)


def dr_config():
	config = dict(ED_CONFIG)
	config.update({"tas_editor_verify_pace": "fast", "tas_editor_checkpoint_ticks": "25", CVAR: "0"})
	return config


def dr_segments(lines):
	"""{marker: lines} of the log: the lines after each "[tas_test] iicd <marker>" line up to the next marker."""
	out, current = {}, None
	for line in lines:
		if line.startswith(DR_MARK):
			current = line[len(DR_MARK):].strip()
			out[current] = []
		elif current is not None:
			out[current].append(line)
	return out


def dr_cond_map(lines, world):
	"""{st: {field: value}} of the cond event lines of one world (fz prediction, lv live run, tr true run); where st goes
	back (a seek re-simulates) the first run is kept for the prediction, the last for the others."""
	runs, prev = [], None
	for line in lines:
		m = DR_COND.match(line)
		if not m or m.group(3) != world or int(m.group(1)) < 0:
			continue
		st = int(m.group(1))
		if prev is None or st <= prev:
			runs.append({})
		prev = st
		runs[-1].setdefault(st, dict(kv.split("=", 1) for kv in m.group(2).split()))
	if not runs:
		return {}
	return runs[0] if world == "fz" else runs[-1]


def dr_weight_steps(cmap):
	"""[(st, weight before, weight after)] of a cond map: every st whose weight differs from the previous st's."""
	steps, prev = [], None
	for st in sorted(cmap):
		w = cmap[st].get("weight")
		if prev is not None and w != prev:
			steps.append((st, prev, w))
		prev = w
	return steps


def dr_cond_diff(a, b, fields=None):
	"""(first differing st or None, text, compared count) of two cond maps over the sts both have."""
	common = sorted(st for st in a if st in b)
	for st in common:
		for f in fields or sorted(set(a[st]) | set(b[st])):
			if a[st].get(f) != b[st].get(f):
				return st, "st %d %s %s vs %s" % (st, f, a[st].get(f), b[st].get(f)), len(common)
	return None, "equal over %d ticks" % len(common), len(common)


def dr_drops(lines, world):
	"""[(st, section)] of the actor's drop lines of one world. The st is the one of the cond line of the same frame (f): a
	frozen tick labels an event processed after the tick's cond line (the reject, ProcessGameEvents) with the next tick
	(TasEventTick: the session's RunCursor has already moved on), the live and true runs with the tick itself, while the
	drop runs at the same place of the same frame (seen: P1 fz cond st=123 f=188, drop st=124 f=188; lv cond st=123
	f=6176, drop st=123 f=6176; tr cond st=123 f=188, drop st=123 f=188)."""
	frame_st = {}
	for l in lines:
		m = DR_COND.match(l)
		f = DR_FRAME.search(l)
		if m and f and m.group(3) == world:
			frame_st.setdefault(int(f.group(1)), int(m.group(1)))
	out = []
	for l in lines:
		m = DR_DROP.match(l)
		if not m or m.group(4) != world or int(m.group(1)) < 0:
			continue
		f = DR_FRAME.search(l)
		out.append((frame_st.get(int(f.group(1)), int(m.group(1))) if f else int(m.group(1)), m.group(2)))
	return sorted(out)


def dr_path(lines):
	paths = [m for m in (ED_PATH.match(l) for l in lines) if m]
	return paths[-1] if paths else None


def dr_notices(lines):
	return [(int(m.group(1)), int(m.group(2), 16), int(m.group(3)), m.group(4)) for m in (ED_NOTICE.match(l) for l in lines) if m]


def dr_verify(lines):
	found = [m for m in (DR_VERIFY.match(l) for l in lines) if m]
	return found[-1] if found else None


def dr_path_text(p):
	return "horizon=%s horizon_tick=%s ticks=%s hash=%s unvouched_from=%s reason=%r" % (p.group(4), p.group(5), p.group(1),
		p.group(2), p.group(7), p.group(6)) if p else "no path line"


def register_project(h, key):
	"""The editor's caches of a project, for cleanup (as install_project)."""
	target = os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")
	for path in (target, target + ".tmp", target + ".autosave", target + ".autosave.found", target + ".path", target + ".path.tmp",
			target + ".path.old"):
		if path not in h._added_files:
			h._added_files.append(path)


def dr_variant_text(label, key, extra=""):
	return "\n".join(["@log iicd %s open" % label, "tas_editor_open " + key, "@wait editor edit", "tas_editor_dump",
		"tas_editor_notices", "tas_editor_export_trace iicd_%s_pred" % label, "@log iicd %s opened" % label, "@flush"]) + "\n" \
		+ extra + "\n".join(["@log iicd %s verify" % label, "tas_editor_verify", "@wait editor edit", "@log iicd %s verified" % label,
		"tas_editor_dump", "tas_editor_export_trace iicd_%s_live live" % label, "@log iicd %s closed" % label, "@flush",
		"tas_editor_close discard", "@wait_menu"]) + "\n"


def dr_p5_text():
	seek = "tas_editor_seek %d\n@wait editor edit\n"
	edit = "tas_editor_load_text %s\n@wait_frames 3\n@wait editor edit\ntas_editor_seek 100000\n@wait editor edit\ntas_editor_dump\n"
	return ("@log iicd P5 seek\n" + seek % DR_SEEK_BEFORE + seek % 100000 + "tas_editor_dump\n"
		+ "@log iicd P5 edit\n" + edit % "iicd_p1_edit.ltx"
		+ "@log iicd P5 back\n" + edit % "iicd_p1_orig.ltx"
		+ "@log iicd P5 selftest\ntas_editor_selftest quick %d %d\n@wait editor edit\n" % DR_SELFTEST
		+ "@log iicd P5b mid\n" + seek % (drop_cell_ticks(DR_VARIANTS["P1"][1])[0] + 1) + "tas_editor_dump\n"
		+ "@log iicd P5b fwd\n" + seek % DR_SEEK_PAST + "tas_editor_dump\n" + seek % 100000 + "tas_editor_dump\n"
		+ "@log iicd P5 done\n@flush\n")


def dr_p5c_text():
	seek = "tas_editor_seek %d\n@wait editor edit\n"
	return ("@log iicd P5c seek\n" + seek % DR_SEEK_BEFORE + seek % 100000 + "tas_editor_dump\n"
		+ "@log iicd P5c selftest\ntas_editor_selftest quick %d %d\n@wait editor edit\n" % DR_SELFTEST
		+ "@log iicd P5c done\n@flush\n")


def dr_p6_text():
	out = ["%s 0" % DROPS, DROPS, "@log iicd P6 switch"]
	for label in ("P1", "P2"):
		out += ["@log iicd P6 %s open" % label, "tas_editor_open " + DR_VARIANTS[label][0], "@wait editor edit", "tas_editor_dump",
			"tas_editor_notices", "@log iicd P6 %s opened" % label, "@flush", "tas_editor_close discard", "@wait_menu"]
	out += ["%s 1" % DROPS, "@log iicd P6 done", "@flush"]
	return "\n".join(out) + "\n"


def dr_editor_text():
	body = "@log iicd begin\n@timeout %d\n@wait_menu\n" % (DR_TIMEOUT_S - 60)
	for label in DR_ORDER:
		body += dr_variant_text(label, DR_VARIANTS[label][0], {"P1": dr_p5_text, "P5c": dr_p5c_text}.get(label, str)())
	body += dr_p6_text()
	return body + "@log iicd end\n@flush\nquit\n"


def dr_c1_text(label):
	return "\n".join(["@log iicd c1 %s begin" % label, "@timeout %d" % (DR_C1_TIMEOUT_S - 60), "@wait_menu",
		"tas_trace iicd_c1_%s" % label, LOAD, "@wait_script_start", "@log iicd c1 %s started" % label, "@wait_script",
		"@wait_frames 5", "@log iicd c1 %s end" % label, "@flush", "quit", ""])


def dr_rad_text():
	out = ["@log iicd rad begin", "@timeout %d" % (DR_RAD_TIMEOUT_S - 60), "@wait_menu", "%s 0" % CVAR]
	for value in ("1", "0"):
		out += ["%s %s" % (DROPS, value), "@log iicd P7 %s open" % value, "tas_editor_open " + RAD_KEY, "@wait editor edit",
			"tas_editor_dump", "tas_editor_notices", "@log iicd P7 %s opened" % value, "@flush", "tas_editor_close discard",
			"@wait_menu"]
	out += ["%s 1" % DROPS, "@log iicd rad end", "@flush", "quit", ""]
	return "\n".join(out)


def drops_part(h):
	checks = []
	only = env_list("IIC_DROPS", "editor,c1,rad")
	log_all = []
	runs = {}
	if "editor" in only:
		checks += dr_editor_game(h, runs, log_all)
	if "c1" in only:
		checks += dr_c1_games(h, runs, log_all)
	if "rad" in only:
		checks += dr_rad_game(h, log_all)
	unknown = any(l.startswith(DROPS_UNKNOWN) for l in log_all)
	checks.insert(0, (not unknown, "iicd the console knows %s%s" % (DROPS, "" if not unknown else ": the log has '%s' (a build "
		"without the switch)" % DROPS_UNKNOWN)))
	return checks


def dr_editor_game(h, runs, log_all):
	checks = []
	for label in DR_ORDER:
		install_project(h, DR_VARIANTS[label][0], DR_VARIANTS[label][1])
	tests = os.path.join(h.APPDATA, "tas_tests")
	p1 = DR_VARIANTS["P1"][1]
	if p1.count(DR_EDIT[0]) != 1:
		return [(False, "iicd P5: the P1 program has %d times %r, not once" % (p1.count(DR_EDIT[0]), DR_EDIT[0]))]
	h.install_appdata_file(os.path.join(tests, "iicd_p1_edit.ltx"), project_script(p1.replace(DR_EDIT[0], DR_EDIT[1])))
	h.install_appdata_file(os.path.join(tests, "iicd_p1_orig.ltx"), project_script(p1))
	for label in DR_ORDER:
		h.note("iicd %s program (%d ticks, drop cell ticks %s): %s" % (label, program_ticks(DR_VARIANTS[label][1]),
			drop_cell_ticks(DR_VARIANTS[label][1]), DR_VARIANTS[label][1]))
	h.install_test(NAME, dr_editor_text())
	h.write_config(dr_config(), NAME)
	traces = ["iicd_%s_%s" % (l, k) for l in DR_ORDER for k in ("pred", "live")]
	for name in traces:
		h.keep_trace(name, "stale")
	result = h.run_game(DR_TIMEOUT_S)
	log = result.log_lines
	log_all += log
	kept = dict((name, h.keep_trace(name, NAME)) for name in traces)
	seg = dr_segments(log)
	missing = [m for m in ["%s %s" % (l, s) for l in DR_ORDER for s in ("open", "verify", "verified")] + ["P6 P1 open", "P6 P2 open",
		"P5 done", "P6 done"] if m not in seg]
	checks.append(ed_complete(h, "drops editor", result, ["missing log sections %s" % missing] if missing else []))
	for line in log:
		if (line.startswith(("[tas_editor] not predicted", "[tas_editor] epoch rule", "[tas_editor] checkpoint restored",
				"[tas_editor] selftest done", "[tas_editor] load_text", "[tas_editor] path ", "[tas_editor] verify=",
				"[tas_editor] live judge", "[tas_editor] world epoch", "[tas_editor] return to tick", "[tas_editor] drop ",
				"[tas_editor] checkpoint refused")) or DR_SELFTEST_FAIL.match(line) or DR_DIFFERS.match(line) or line.startswith(DR_MARK)
				or DR_DROP.match(line) or (line.startswith("[tas_editor] notice ") and "tick=1 " not in line)):
			h.note("iicd log: " + line)

	for label in DR_ORDER:
		key, program, want_drops, vouched = DR_VARIANTS[label]
		opened, live_seg, verified = seg.get("%s open" % label, []), seg.get("%s verify" % label, []), seg.get("%s verified" % label, [])
		cell = (drop_cell_ticks(program) or [cell_tick(program, "inventory") + 2])[0]
		r = {"path": dr_path(opened), "notices": dr_notices(opened), "fz": dr_cond_map(opened, "fz"), "lv": dr_cond_map(live_seg, "lv"),
			"fz_drops": dr_drops(opened, "fz"), "lv_drops": dr_drops(live_seg, "lv"), "verify": dr_verify(verified),
			"pred": read_rows(kept["iicd_%s_pred" % label]), "live": read_rows(kept["iicd_%s_live" % label]), "cell": cell,
			"not_predicted": [(int(m.group(1)), m.group(2)) for m in (DR_NOT_PREDICTED.match(l) for l in opened) if m]}
		runs[label] = r
		ticks = program_ticks(program)
		h.note("iicd %s path %s; notices %s; drops fz %s lv %s; weight steps fz %s lv %s; verify %s" % (label, dr_path_text(r["path"]),
			[n for n in r["notices"] if n[0] != 1], r["fz_drops"], r["lv_drops"], dr_weight_steps(r["fz"]), dr_weight_steps(r["lv"]),
			r["verify"].group(0) if r["verify"] else "missing"))
		p = r["path"]
		checks.append((p is not None and p.group(4) == "end" and int(p.group(5)) >= ticks, "iicd %s the prediction runs to the end, "
			"past the drop at tick %d: %s (want horizon=end, horizon_tick >= %d)" % (label, cell, dr_path_text(p), ticks)))
		if label == "P1n":
			continue
		got = sorted(s for _, s in r["fz_drops"])
		checks.append((got == want_drops and r["fz_drops"] == r["lv_drops"], "iicd %s the prediction drops %s as live: prediction %s, "
			"live %s (want %s on the live ticks)" % (label, want_drops, r["fz_drops"], r["lv_drops"], want_drops)))
		fz_steps, lv_steps = dr_weight_steps(r["fz"]), dr_weight_steps(r["lv"])
		checks.append((bool(lv_steps) and fz_steps == lv_steps and len(r["fz"]) >= ticks, "iicd %s the prediction's cond weight "
			"falls on the live tick by the live amount: prediction %s, live %s (%d / %d cond ticks)" % (label, fz_steps, lv_steps,
			len(r["fz"]), len(r["lv"]))))
		if vouched:
			bad = [n for n in r["notices"] if n[0] >= cell and n[1] & (NOTICE_NOT_RUN_BIT | NOTICE_NOT_PREDICTED_BIT)]
			np_lines = [n for n in r["not_predicted"] if n[0] >= cell]
			checks.append((not bad and not np_lines and r["path"] is not None, "iicd %s the drop is vouched: notices with bit 16/25 "
				"from tick %d %s, not-predicted lines %s (want none)" % (label, cell, bad or "none", np_lines or "none")))
			first, text, n = dr_cond_diff(r["fz"], r["lv"])
			checks.append((first is None and n >= ticks, "iicd %s cond lines of the prediction equal the live run's: %s (want "
				">= %d ticks)" % (label, text, ticks)))
			v = r["verify"]
			checks.append((v is not None and v.group(1) == "VERIFIED", "iicd %s Verify: %s (want VERIFIED)" % (label,
				v.group(0) if v else "no verify line")))
			fd = first_difference(r["pred"], r["live"])
			checks.append((bool(r["pred"]) and fd < 0 and len(r["pred"]) >= ticks, "iicd %s prediction trace == live trace: first "
				"difference at %d (-1: none; %d / %d rows)" % (label, fd, len(r["pred"]), len(r["live"]))))
		else:
			fall = [n for n in r["notices"] if n[1] & NOTICE_NOT_PREDICTED_BIT and n[3].startswith(FALL_REASON) and FALL_WHY in n[3]]
			at = [n for n in fall if cell <= n[0] <= cell + 2 and n[2] == 1]
			checks.append((len(at) == len(want_drops) and len(fall) == len(at), "iicd %s tas_ignore_item_collision 0: one unvouching "
				"'fall' notice (bit 25) per drop at the reject (ticks %d..%d): %s (all notices %s)" % (label, cell, cell + 2, at or "none",
				[n for n in r["notices"] if n[0] != 1])))
			v = r["verify"]
			h.note("iicd %s (fall not vouched) Verify %s; trace first difference %d" % (label, v.group(0) if v else "missing",
				first_difference(r["pred"], r["live"])))

	# P1n, the control: without the drop the live weight never changes and the power after the jumps differs from P1's, so
	# the weight and power checks above can fail.
	if "P1" in runs and "P1n" in runs:
		a, b = runs["P1"]["lv"], runs["P1n"]["lv"]
		first, text, _ = dr_cond_diff(a, b, ["power"])
		ok = not dr_weight_steps(b) and bool(dr_weight_steps(a)) and first is not None and first > runs["P1"]["cell"]
		checks.append((ok, "iicd P1n control: live weight steps %s (want none), P1's %s; power of P1 and P1n differs first at %s "
			"(want after the drop cell %d)" % (dr_weight_steps(b), dr_weight_steps(a), text, runs["P1"]["cell"])))

	# P5 / P5b: seeks, edits and the self-test across the simulated drop.
	if "P1" in runs and runs["P1"]["path"] is not None:
		h0 = runs["P1"]["path"].group(2)
		all_p5 = sum((seg.get(k, []) for k in ("P5 seek", "P5 edit", "P5 back", "P5 selftest", "P5b mid", "P5b fwd")), [])
		differs = [l for l in all_p5 if DR_DIFFERS.match(l) and FEEL_TOUCH not in l]
		for l in all_p5:
			if DR_DIFFERS.match(l) and FEEL_TOUCH in l:
				h.note("iicd known latent near-character compare, not failed: %s" % l)

		def reboots(key, kind):
			return [m.group(0) for m in (DR_EPOCH.match(l) for l in seg.get(key, [])) if m and m.group(4) == kind]

		def seg_hash(key):
			p = dr_path(seg.get(key, []))
			return p.group(2) if p else None

		def seg_epochs(key):
			# The frozen world's epoch at the end of the segment: the last drop request/reject line's (the segment's
			# re-runs log them; a direct restore logs none). [] when the segment has none.
			found = [int(m.group(4)) for m in (DR_DROP_EPOCH.match(l.rstrip()) for l in seg.get(key, [])) if m]
			return found[-1:]

		rb = reboots("P5 seek", "seek")
		ep = seg_epochs("P5 seek")
		checks.append((bool(rb) and seg_hash("P5 seek") == h0 and not differs and ep == [2], "iicd P5 a seek to %d (before the "
			"drop) after the drop was simulated reboots: %s; hash after the re-run to the end %s (want %s); world epoch at the end "
			"%s (want [2]: request and reject of the one drop); differs/mismatch lines %s" % (DR_SEEK_BEFORE,
			rb or "no epoch reboot line", seg_hash("P5 seek"), h0, ep, differs[:2] or "none")))
		re1, re2 = reboots("P5 edit", "text"), reboots("P5 back", "text")
		checks.append((bool(re1) and bool(re2) and seg_hash("P5 edit") not in (None, h0) and seg_hash("P5 back") == h0,
			"iicd P5 an edit before the drop and back reboot: edit %s hash %s (want another hash), back %s hash %s (want %s)" % (
			re1 or "no epoch reboot", seg_hash("P5 edit"), re2 or "no epoch reboot", seg_hash("P5 back"), h0)))
		done = [m for m in (DR_SELFTEST_DONE.match(l) for l in seg.get("P5 selftest", [])) if m]
		fails = [l for l in seg.get("P5 selftest", []) if DR_SELFTEST_FAIL.match(l)]
		checks.append((bool(done) and int(done[-1].group(1)) > 0 and done[-1].group(2) == "0" and not fails, "iicd P5 self-test "
			"quick with E3 over %d..%d across the drop: %s; FAIL lines %s" % (DR_SELFTEST[0], DR_SELFTEST[1],
			done[-1].group(0) if done else "no done line", fails[:3] or "none")))
		# The seek back to the mid-drop tick crosses the simulated drop (a reboot) and stands at an odd epoch (the request
		# counted, the reject not yet), which no checkpoint holds (the inventory window refuses checkpoints anyway). The seek
		# on past a stored checkpoint then reboots or simulates forward from the mid-drop world (both right); it must never
		# restore a checkpoint directly (a restore line before any reboot line in that segment).
		mid_rb, mid_ep = reboots("P5b mid", "seek"), seg_epochs("P5b mid")
		fwd, fwd_ep = seg.get("P5b fwd", []), seg_epochs("P5b fwd")
		direct, rebooted = [], False
		for l in fwd:
			m = DR_EPOCH.match(l)
			if m and m.group(4) == "seek":
				rebooted = True
			m = DR_RESTORED.match(l)
			if m and not rebooted:
				direct.append(m.group(0))
		ok = (bool(mid_rb) and len(mid_ep) == 1 and mid_ep[0] % 2 == 1 and not direct and seg_hash("P5b fwd") == h0
			and fwd_ep[-1:] == [2])
		checks.append((ok, "iicd P5b a seek to tick %d (after the window drop's request, before its reject) reboots: %s; "
			"world epoch there %s (want one odd value: mid-drop); the seek on to %d (past a stored checkpoint): reboots %s, direct "
			"restores %s (want none); hash %s (want %s); world epochs %s (want the last 2)" % (runs["P1"]["cell"] + 1,
			mid_rb or "no epoch reboot line", mid_ep, DR_SEEK_PAST, reboots("P5b fwd", "seek") or "none",
			direct or "none", seg_hash("P5b fwd"), h0, fwd_ep)))

	# P5c: the in-flight guard is the only refusal at the boundary after the drop's tick (the window closed in that tick).
	if "P5c" in runs and runs["P5c"]["path"] is not None:
		hc, cell = runs["P5c"]["path"].group(2), runs["P5c"]["cell"]
		inflight = [(int(m.group(1)), m.group(2)) for m in (DR_INFLIGHT.match(l) for l in seg.get("P5c open", [])) if m]
		# The line names the boundary (checkpoint tick cell + 1: the state after the drop's tick), as the session's run tick
		# has advanced there.
		checks.append((inflight == [(cell + 1, "wpn_abakan")], "iicd P5c the in-flight guard refuses the capture at the boundary "
			"after the drop's tick (window closed in that tick): drop in flight lines %s (want exactly [(%d, 'wpn_abakan')])" % (
			inflight or "none", cell + 1)))
		c_all = seg.get("P5c seek", []) + seg.get("P5c selftest", [])
		c_differs = [l for l in c_all if DR_DIFFERS.match(l) and FEEL_TOUCH not in l]
		c_hash = dr_path(seg.get("P5c seek", []))
		c_done = [m for m in (DR_SELFTEST_DONE.match(l) for l in seg.get("P5c selftest", [])) if m]
		c_fails = [l for l in seg.get("P5c selftest", []) if DR_SELFTEST_FAIL.match(l)]
		ok = (c_hash is not None and c_hash.group(2) == hc and not c_differs and bool(c_done) and int(c_done[-1].group(1)) > 0
			and c_done[-1].group(2) == "0" and not c_fails)
		checks.append((ok, "iicd P5c seeks across the in-flight drop and the self-test over %d..%d: hash after the seeks %s (want %s); "
			"differs/mismatch lines %s; %s; FAIL lines %s" % (DR_SELFTEST[0], DR_SELFTEST[1], c_hash.group(2) if c_hash else "none",
			hc, c_differs[:2] or "none", c_done[-1].group(0) if c_done else "no done line", c_fails[:3] or "none")))

	# P6: tas_editor_predict_drops 0 keeps today's notices and paths.
	for label in ("P1", "P2"):
		lines = seg.get("P6 %s open" % label, [])
		p, notices = dr_path(lines), dr_notices(lines)
		cell = drop_cell_ticks(DR_VARIANTS[label][1])[0]
		if label == "P1":
			want = "key 'drop' in the inventory window at tick %d is not predicted" % cell
			hit = [n for n in notices if n[0] == cell and n[1] & NOTICE_NOT_PREDICTED_BIT and n[2] == 1 and n[3].startswith(want)]
			np_ok = (cell, "key|drop") in [(int(m.group(1)), m.group(2)) for m in (DR_NOT_PREDICTED.match(l) for l in lines) if m]
		else:
			want = "drop at tick %d is not run in the prediction" % cell
			hit = [n for n in notices if n[0] == cell and n[1] & NOTICE_NOT_RUN_BIT and n[2] == 1 and n[3] == want]
			np_ok = True
		pinned = DR_OFF_HASH[label]
		hash_ok = p is not None and (pinned is None or p.group(2) == pinned)
		checks.append((bool(hit) and np_ok and hash_ok and p is not None and p.group(4) == "end", "iicd P6 %s with %s 0: today's notice %r at tick %d "
			"%s; path %s (pinned hash %s)" % (label, DROPS, want, cell, "found" if hit and np_ok else "MISSING (notices %s)" % notices,
			dr_path_text(p), pinned or "not pinned")))
	return checks


def dr_c1_games(h, runs, log_all):
	"""C1: the true run of P1, P2 and P3 from the menu (main.ltx, the default script, autostarts at the load)."""
	checks = []
	for label in DR_C1:
		key, program = DR_VARIANTS[label][0], DR_VARIANTS[label][1]
		h.install_appdata_script("main.ltx", project_script(program))
		h.install_test(NAME, dr_c1_text(label))
		h.write_config(dr_config(), NAME)
		h.keep_trace("iicd_c1_%s" % label, "stale")
		result = h.run_game(DR_C1_TIMEOUT_S)
		log_all += result.log_lines
		trace = h.keep_trace("iicd_c1_%s" % label, NAME)
		tr = dr_cond_map(result.log_lines, "tr")
		rows = read_rows(trace)
		drops = dr_drops(result.log_lines, "tr")
		reasons = [] if "[tas_replayer] script finished" in result.log_lines else ["no '[tas_replayer] script finished'"]
		checks.append(ed_complete(h, "drops C1 %s" % label, result, reasons))
		ref = runs.get(label)
		if ref is None:
			checks.append((False, "iicd C1 %s: no editor run of %s to compare with (IIC_DROPS without editor)" % (label, label)))
			continue
		fd_live, fd_pred = first_difference(rows, ref["live"]), first_difference(rows, ref["pred"])
		c_live, t_live, n = dr_cond_diff(tr, ref["lv"])
		c_pred, t_pred, m = dr_cond_diff(tr, ref["fz"])
		ok = bool(rows) and fd_live < 0 and fd_pred < 0 and c_live is None and c_pred is None and n > 0 and m > 0 and drops == ref["lv_drops"]
		checks.append((ok, "iicd C1 %s the true run equals the live run and the prediction: trace first difference live %d, "
			"prediction %d (-1: none; %d rows); cond vs live %s, vs prediction %s; drops %s (live %s)" % (label, fd_live, fd_pred,
			len(rows), t_live, t_pred, drops, ref["lv_drops"])))
	return checks


def dr_rad_game(h, log_all):
	"""P7: an actor-to-corpse move in the Radar loot window with tas_ignore_item_collision 0: the same path and notices with
	tas_editor_predict_drops 1 and 0, no 'fall' notice."""
	path = os.path.join(h.USER_APPDATA, "tas_scripts", RAD_USER_SCRIPT)
	if not os.path.isfile(path):
		return [(False, "iicd P7: the user's script %s is missing" % path)]
	text = h.read_text(path)
	out = []
	for line in text.splitlines():
		if line.strip().lower().startswith("save_name"):
			line = "save_name = %s" % RAD_KEY
		out.append(line)
	text = "\n".join(out) + "\n"
	if text.count(RAD_USE_LINE) != 1:
		return [(False, "iicd P7: %s has %d times %r, not once" % (RAD_USER_SCRIPT, text.count(RAD_USE_LINE), RAD_USE_LINE))]
	h.install_user_save(RAD_USER_SAVE, RAD_KEY)
	h.install_appdata_script(RAD_KEY + ".ltx", text.replace(RAD_USE_LINE, RAD_MOVE_LINE))
	register_project(h, RAD_KEY)
	h.hide_level_scripts(RAD_LEVEL)
	h.install_test(NAME, dr_rad_text())
	h.write_config(RAD_CONFIG, NAME)
	result = h.run_game(DR_RAD_TIMEOUT_S)
	log_all += result.log_lines
	seg = dr_segments(result.log_lines)
	checks = [ed_complete(h, "drops radar", result, [] if "P7 0 opened" in seg else ["no 'P7 0 opened' section"])]
	got = {}
	for value in ("1", "0"):
		lines = seg.get("P7 %s open" % value, [])
		got[value] = (dr_path(lines), dr_notices(lines), [m.groups()[:5] for m in (DR_TRANSFER.match(l) for l in lines) if m
			and m.group(6) == "fz"], [l for l in lines if DR_PRESS.match(l) and " w=fz " in l],
			[m.group(0) for m in (DR_NOT_PREDICTED.match(l) for l in lines) if m])
		h.note("iicd P7 %s %s: path %s; transfers %s; not predicted %s; notices %s" % (DROPS, value, dr_path_text(got[value][0]),
			got[value][2], got[value][4], got[value][1]))
		for press in got[value][3]:
			h.note("iicd P7 %s press: %s" % (value, press))
	(p1, n1, t1, _, np1), (p0, n0, t0, _, np0) = got["1"], got["0"]
	moved = [t for t in t1 if t[3] == "actor" and t[4] == RAD_CORPSE]
	fall = [n for n in n1 if n[3].startswith(FALL_REASON)] + [l for l in np1 if ": fall|" in l]
	same = p1 is not None and p0 is not None and p1.group(2) == p0.group(2) and n1 == n0 and t1 == t0
	checks.append((bool(moved) and not fall and same, "iicd P7 an actor-to-corpse move with %s 0 (predict_drops 1 vs 0): moves "
		"%s (want >= 1 from=actor to=%s); fall notices %s (want none); hash %s / %s, notices %s, transfers %s" % (CVAR,
		moved or "none", RAD_CORPSE, fall or "none", p1.group(2) if p1 else None, p0.group(2) if p0 else None,
		"equal" if n1 == n0 else "differ", "equal" if t1 == t0 else "differ")))
	return checks


# ---------------------------------------------------------------------------------------------

def probe(h, program):
	"""IIC_PROBE=<program>: one run of that program (for measuring cell and menu points); the log, the trace and the
	newest "tas_editor_ui screenshot iic_<x>" picture (as PNG) go to IIC_OUT. Watches IIC_WATCH (default ABAKAN)."""
	VARIANTS["probe"] = (program, os.environ.get("IIC_WATCH", ABAKAN), False, [], [])
	ev = run_variant(h, "probe")
	out = os.environ.get("IIC_OUT", os.path.join(os.environ.get("TEMP", "."), "iic_probe"))
	os.makedirs(out, exist_ok=True)
	with open(os.path.join(out, "game.log"), "w", encoding="latin-1") as f:
		f.write("\n".join(ev["result"].log_lines))
	if os.path.isfile(ev["trace"]):
		shutil.copyfile(ev["trace"], os.path.join(out, "trace.txt"))
	shot = h.newest_screenshot("tas_test_iic")
	if shot:
		h.write_png(h.load_image(shot), os.path.join(out, os.path.basename(shot)[:-4] + ".png"))
		os.remove(shot)
	return [ev["complete"]]


def run(h, options):
	save = os.path.join(BACKUP_DIR, USER_SAVE + ".sav")
	if not os.path.isfile(save):
		return [(False, "iic: the save %s is missing" % save)]
	h._copy_save(BACKUP_DIR, USER_SAVE, KEY)
	h.hide_level_scripts(LEVEL)
	if os.environ.get("IIC_PROBE"):
		return probe(h, os.environ["IIC_PROBE"])
	part = os.environ.get("IIC_PART", "all")
	if part not in ("world", "editor", "drops", "all"):
		return [(False, "iic: unknown IIC_PART %r (world, editor, drops or all)" % part)]
	if part == "drops":
		return drops_part(h)
	checks = editor_part(h) if part in ("editor", "all") else []
	if part == "editor":
		return checks
	checks += world_part(h, options)
	return checks + drops_part(h) if part == "all" else checks


def world_part(h, options):
	labels =[l for l in ORDER_OF_VARIANTS if l in env_list("IIC_VARIANTS", ",".join(ORDER_OF_VARIANTS))]
	unknown = [l for l in env_list("IIC_VARIANTS", "") if l not in VARIANTS]
	if unknown:
		return [(False, "iic: unknown variants %s (known %s)" % (unknown, ORDER_OF_VARIANTS))]
	mode = golden_mode(options)
	if mode == "record":
		# The manifest describes one complete set: a recording always runs every golden variant.
		labels = [l for l in ORDER_OF_VARIANTS if l in labels or VARIANTS[l][2]]
	h.note("iic golden mode %s, folder %s" % (mode, GOLDEN_DIR))
	checks = []
	runs = {}
	for label in labels:
		ev = run_variant(h, label)
		runs[label] = ev
		checks.append(ev["complete"])
		checks.append(drop_check(ev, label))
		if (CVAR + " 1;") in ev["program"]:
			checks.append(switch_check(ev))
		checks += latency_checks(ev)

	def first_drop(label, k=0):
		d = runs[label]["drops"]
		return d[k]["name"] if len(d) > k else None

	if "A0" in runs:
		checks.append(contact_check(runs["A0"], ABAKAN, "some"))
		if "N" in runs:
			# The control must be able to fail: the vanilla drop changes the actor's path, so "A1 = N" means something.
			code, line = h.compare_traces(runs["N"]["trace"], runs["A0"]["trace"])
			checks.append((code == 1, "iic A0 trace differs from N (the vanilla drop moves the actor): %s" % line))
	if "C0" in runs:
		for k in (0, 1):
			name = first_drop("C0", k)
			checks.append(contact_check(runs["C0"], name, "some") if name else (False, "iic C0 drop %d missing" % (k + 1)))
	if "G0" in runs:
		checks.append(contact_check(runs["G0"], LR300, "some"))
	if "A1" in runs:
		checks.append(contact_check(runs["A1"], ABAKAN, "none"))
		checks.append(rest_check(runs["A1"], ABAKAN))
		if "N" in runs:
			ok, line = h.identical_traces(runs["N"]["trace"], runs["A1"]["trace"])
			checks.append((ok, "iic A1 trace identical to N (the stamped drop leaves the actor as no drop): %s" % line))
	if "C" in runs:
		name1, name2 = first_drop("C", 0), first_drop("C", 1)
		checks.append(contact_check(runs["C"], name1, "none") if name1 else (False, "iic C item 1 not dropped"))
		checks.append(contact_check(runs["C"], name2, "some") if name2 else (False, "iic C item 2 not dropped"))
		if name1:
			checks.append(rest_check(runs["C"], name1))
	if "G1" in runs:
		checks.append(contact_check(runs["G1"], LR300, "none"))
		checks.append(rest_check(runs["G1"], LR300))
	if "N" in runs:
		for label in ("A0", "C0", "G0"):
			if label in runs:
				print("NOTE iic %s against N: %s" % (label, h.identical_traces(runs["N"]["trace"], runs[label]["trace"])[1]), flush=True)

	golden_labels = [l for l in labels if VARIANTS[l][2]]
	if mode == "compare":
		for label in golden_labels:
			checks.append(compare_golden(h, runs[label]))
	elif mode == "record":
		os.makedirs(GOLDEN_DIR, exist_ok=True)
		binaries = deployed_md5(h)
		recorded = []
		for label in golden_labels:
			again = run_variant(h, label, label + "_again")
			checks.append(again["complete"])
			same_trace, line = h.identical_traces(runs[label]["trace"], again["trace"])
			same_obs = obs_text(runs[label]) == obs_text(again)
			ok = same_trace and same_obs and runs[label]["complete"][0] and again["complete"][0]
			checks.append((ok, "iic %s deterministic over two game starts (trace %s; observations %s)" % (label, line,
				"equal" if same_obs else "differ")))
			if ok:
				trace_g, obs_g = golden_paths(label)
				shutil.copyfile(runs[label]["trace"], trace_g)
				with open(obs_g, "w", encoding="latin-1", newline="\n") as f:
					f.write(obs_text(runs[label]))
				recorded.append(label)
		with open(os.path.join(GOLDEN_DIR, "manifest.txt"), "w", newline="\n") as f:
			f.write("tas_ignore_item_collision golden (tools/tas_scenarios/ignore_item_collision.py)\n")
			for name, value in sorted(binaries.items()):
				f.write("md5 %s %s\n" % (name, value))
			f.write("variants %s\n" % " ".join(recorded))
			for label in recorded:
				f.write("program %s %s\n" % (label, VARIANTS[label][0]))
		checks.append((recorded == golden_labels, "iic golden recorded into %s: %s (want %s), binaries %s" % (GOLDEN_DIR, recorded,
			golden_labels, binaries)))
	elif not os.environ.get("IIC_GOLDEN", ""):
		# Off only because the folder has no manifest (another machine, a moved backup): a check line, not only a
		# note, so a pass without the bit-identity proof against the pre-change build is visible.
		checks.append((True, "iic golden SKIPPED: no manifest in %s, so cvar 0 was not compared with the pre-change build "
			"(set IIC_GOLDEN_DIR; IIC_GOLDEN=off skips it without this line)" % GOLDEN_DIR))
	return checks
