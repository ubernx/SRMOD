"""Reloads in the frozen prediction (the design, section 4).

Fixture (the radar fixture of radar_exo_loot.py, loot_live_vs_true.py and the inv4 study): the user's radarstart.sav
(<TAS_USER_APPDATA>/savedgames, only read) copied byte-exact into the private saves folder under its own name, and the
user's route radmain4.ltx (RLP_RADMAIN4, default <USERPROFILE>/Downloads/radmain4.ltx, only read; md5 RADMAIN4_MD5).
Every project is a copy of radmain4 with save_name radarstart: the route to the dead stalker rad_stalker_dead, the loot
(Take All with tas_radar_exo_loot 1: wpn_ak74 with an empty magazine, ammo_5.45x39_fmj boxes of 30 and 3), line 38's
inventory double click, then "tas_ignore_item_collision 1; rifle;" (line RIFLE_LINE). The L projects cut the route after
that line and append a tail (TAILS): the actor stops, the rifle is drawn (waitPH(DRAW)), then the reload. The private
copies are tas_test_rlp_<x>.ltx; at most one of them has autostart on at a time (the true run's), the others autostart =
off (the editor opens a project whatever its autostart). Foreign level scripts of l10_radar are switched off
(hide_level_scripts). Console values: the user's (USER_VALUES, as the inv4 study), tas_event_log 1 (cond lines w=fz
prediction, w=lv live run, w=tr true run), tas_test_nohit 1 (-tas_test: NPC hits are out of scope).

Projects:
	L1   tail "...; reload; waitPH(TAIL_WAIT)": the 30-round box is used up inside the tail, no drop.
	L4s  tail "...; reload; waitPH(MID); binoc; waitPH(...)": a slot change in the middle of the reload motion.
	L4d  tail "...; reload; waitPH(MID); drop; waitPH(...)": the active rifle dropped in the middle of the motion.
	L5   tail "...; +fire; waitPH(5); -fire; waitPH(TAIL_WAIT)": fire with an empty magazine, the automatic reload.
	R4   radmain4 itself (L2), byte-exact but for the file name.
	GJ   gunjump.sav (save_backups, as ignore_item_collision.py; IIC_SAVE_DIR overrides) copied as tas_test_rlg, a
	     default script "waitPH(20); reload; waitPH(100)" with the active wpn_lr300 and no ammo box in the inventory.

Games (RLP_PARTS, comma list of l1,l4,l5,l6,l2,gj; default all; RLP_C1=0 leaves the true runs out):
	E    one editor game: per L project open (dump, notices, prediction trace, a seek to the end and the actor's inventory
	     there), for L1 the L3 block (below), Verify (tas_editor_verify, pace real), dump, live trace, close; then L6:
	     tas_editor_predict_reload 0, L1 and L5 opened again (dump, notices, inventory at the end), the switch back to 1.
	C1   per L project one true run from the menu (start server radarstart, autostart; tas_trace; inventory dump after
	     the script).
	L2   one editor game with R4 (open, dump, notices, trace, inventory at the end, Verify real, dump, live trace) and
	     one true run of R4.
	GJ   one editor game: open, inventory at tick 0 and at the end, Verify (fast), dump, traces.

Reload tick R of an L project: the path's ticks minus POST (the editor's 201 ticks past the program's end) minus the
tail's ticks after the reload pulse (TAIL_AFTER[x]); the
pinned RELOAD_TICK (measured with the build of 2026-12-05 by its reload notice) must agree, else the route moved and
every tick-bound check FAILs. L3 uses relative steps from the path's end (tas_editor_step), the self-test the pinned
range.

Checks (each FAILs on missing evidence):
	switch     the console knows tas_editor_predict_reload (no "! Unknown command:  tas_editor_predict_reload").
	L1         vouched: no notice with bit 16, 19 or 25 from tick R - 2 on and no "not predicted" line there; the
	           box: the cond items fall by one exactly once after R, at the same st in prediction, live and true run;
	           every cond field of prediction, live and true run equal over the common ticks; the prediction's inventory
	           at the end: wpn_ak74 mag=30 and 5.45 boxes [3] (the true run's after the script the same); exactly one
	           "[tas_editor] drop parked: ammo_5.45x39_fmj" line in the open; no "fall" notice, no bit 9 (foreign event)
	           notice, no "phys foreign contact" line naming an ammo box; Verify VERIFIED; prediction trace == live ==
	           true trace.
	L3         (L1's project) a step back to R + 100 (mid-reload) after the box was used up: an epoch reboot line
	           "for=seek" and the inventory there mag=0, boxes [3, 30]; from there (world epoch of the reload motion) a
	           step back to R + 30 and on to R + 100: a direct restore of a mid-reload checkpoint ("checkpoint restored
	           tick=X", R < X < R + USED_UP), no reboot line, no re-run differs line, checkpoint mismatches=0, the
	           inventory again mag=0, boxes [3, 30]; the step on to the end: hash equal to the open's, inventory equal to
	           the open's end; a step back to R - 20 and on to R + 150 and the end: no re-run differs / checkpoint
	           suspect or mismatch line (m_feel_touch ones noted); "tas_editor_selftest quick SELFTEST" (the checkpoints
	           after the box was used up): an "E3 PASS (<n> restores)" line with n > 0 and no E3 FAIL (E1 fails on
	           fresh-corpse saves: noted), checkpoint mismatches=0 in the dump. Every restore before the box was used
	           up reboots from tick 0 through the loot at LOOT_TICK, whose info transfer notice (bit 25) can come and go
	           between boots (the corpse's info portions vary per boot: pre-existing, spec section 4 L3): a re-run
	           differs line of field notices at LOOT_TICK alone is noted, not failed (the checks after it still need
	           their evidence).
	L4s/L4d    vouched as L1 from R on; every cond field equal in prediction, live and true run; L4s no items and no
	           weight step; L4d exactly one items step and one weight step (the rifle's drop, mag 0: 11.466 -> 7.966) at
	           the same st, equal in every world; the prediction's end inventory: L4s wpn_ak74 mag=0,
	           boxes [3, 30]; L4d no wpn_ak74, boxes [3, 30]; the true run's the same; Verify VERIFIED; traces equal.
	L5         as L1 with the automatic reload: R is the -fire tick (FireEnd with an empty magazine; the old build's bit 19
	           notice names it). The fire press keeps the fire/zoom notice "firing 'wpn_ak74' ... its condition is random
	           per run" (bit 25) and its "not predicted ...: fire|" line: noted, not judged (a separate limit).
	L6         with tas_editor_predict_reload 0: L1 has the notice "reload at tick R is not run in the prediction" (bit
	           16, unvouching) and its path hash is L1_OFF_HASH; L5 has the bit 19 notice "the weapon reloads by itself
	           at tick N" and hash L5_OFF_HASH; both end with wpn_ak74 mag=0 and boxes [3, 30] (the box stays); L1's
	           prediction has no items step after R while the live run of the switch-1 open has one (control: the L1
	           box checks can fail).
	L2         R4: no reload notice (bit 16/19 or a bit 25 "the reload of"); Verify VERIFIED, or DIFFERS at tick 2505
	           or later (the psy-antenna hit, spec section 5), never at 1803 power; the cond fields weight, items,
	           invhash, power equal in prediction, live and true run through st 2506; live == true over every cond field
	           and the whole trace; prediction trace == live trace through 2506; the prediction's and the true run's
	           end inventories are the same multiset. NOTE lines: the health/power drops around 2505..2507 per world
	           (the known gap), the first cond differences after 2506.
	GJ         the lr300's magazine at tick 0 is below GJ_MAG_SIZE (else the reload path is not exercised: FAIL); no
	           notice with bit 16, 19 or 25 from tick 20 on; the lr300's magazine at the end equals tick 0's; horizon
	           end; Verify VERIFIED; prediction trace == live trace.
"""
import hashlib
import os
import re
import shutil
import tempfile
from collections import Counter

NAME = "reload_prediction"
ORDER = 9020

SAVE = "radarstart"
LEVEL = "l10_radar"
RADMAIN4 = os.environ.get("RLP_RADMAIN4", os.path.join(os.path.expanduser("~"), "Downloads", "radmain4.ltx"))
RADMAIN4_MD5 = "90210d32d3eee4ad0e9373f74f90d22c"
RIFLE_LINE = "zone(590.61, -51.771, -271.844 | 1, 1.5, 0, 22.7, 0); yaw(-4.145);tas_ignore_item_collision 1; rifle;"
SWITCH = "tas_editor_predict_reload"
UNKNOWN = "! Unknown command:  " + SWITCH
KEY_PREFIX = "tas_test_rlp_"
DRAW = 200				# ticks after the rifle pulse before the reload: the draw motion is over (100 was too short: the live
						# game refused the reload at rifle + 100, run 1 of 2026-12-05)
TAIL_WAIT = 250			# ticks after the reload: the 30-round box is used up about 181 ticks after the reload (inv4)
MID = 60				# a slot change or a drop this many ticks into the reload motion
STOP = "-autosprint;-forward;tas_strafebot 0;waitPH(%d);" % DRAW
END = "tas_ignore_item_collision 0;"
TAILS = {
	"L1": STOP + "reload;waitPH(%d);" % TAIL_WAIT + END,
	"L4s": STOP + "reload;waitPH(%d);binoc;waitPH(%d);" % (MID, TAIL_WAIT - MID) + END,
	"L4d": STOP + "reload;waitPH(%d);drop;waitPH(%d);" % (MID, TAIL_WAIT - MID) + END,
	"L5": STOP + "+fire;waitPH(5);-fire;waitPH(%d);" % TAIL_WAIT + END,
}
# Ticks of the program after the reload's tick R (program ticks = R + TAIL_AFTER). L5: the automatic reload starts at the
# fire release (-fire, FireEnd with an empty magazine; measured: press 1591, bit 19 notice 1596, box used up 1777).
TAIL_AFTER = {"L1": TAIL_WAIT, "L4s": TAIL_WAIT, "L4d": TAIL_WAIT, "L5": TAIL_WAIT}
# The editor's path runs this many ticks past the program's end (path ticks = program ticks + POST; measured: radmain4
# 2987 = 2786 + 201, L1 1942 = 1741 + 201).
POST = 201
L_ORDER = ["L1", "L4s", "L4d", "L5"]
# Pinned with the build of 2026-12-05 (xrGame 3afe1838, XR_3DA f8828791) by the reload notices; None: not pinned yet.
# Run 2 of 2026-12-05: the reload at 1591, the box used up live at 1772 (L1) / 1777 (L5, reload 1596).
RELOAD_TICK = {"L1": 1591, "L4s": 1591, "L4d": 1591, "L5": 1596}
L1_OFF_HASH = "F6066425"	# L1's path hash without reload prediction (the build before it; switch 0 after it)
L5_OFF_HASH = "F9BCAB38"
USED_UP = 181			# ticks from the reload to the box used up (L1: 1591 -> st 1772; L5: 1596 -> 1777)
# L3's E3 range: R + 185 .. R + 250 of the pinned L1 tick, the checkpoints after the box was used up (the world's epoch at the
# path's end: direct restores). Each mid-reload checkpoint would reboot from tick 0 through LOOT_TICK (see L3); the direct
# mid-reload restore is the "L3 direct" step.
SELFTEST = (1776, 1841)
LOOT_TICK = 1381		# the Take All of the fixture's route (the loot window opens at 1381)
# L2 (radmain4): the psy-antenna script hit (spec section 5) at true-run tick 2505, the trace difference at 2507.
R4_RELOAD = 1518
R4_CLEAN_TO = 2506
R4_HIT_FROM = 2505
R4_FIELDS = ("weight", "items", "invhash", "power")
GJ_SAVE_DIR = os.environ.get("IIC_SAVE_DIR", os.path.expanduser(r"~\SRMOD-DEVELOPMENT\save_backups\2026-12-03_user_savedgames"))
GJ_KEY = "tas_test_rlg"
GJ_PROGRAM = "waitPH(20);reload;waitPH(100)"
GJ_RELOAD = 20
GJ_MAG_SIZE = 30		# wpn_lr300 ammo_mag_size: a full magazine never calls Reload() (kWPN_RELOAD), nothing would be exercised
AMMO = "ammo_5.45x39_fmj"
RIFLE = "wpn_ak74"
BIT_FOREIGN = 1 << 9
BIT_NOT_RUN = 1 << 16
BIT_RELOAD = 1 << 19
BIT_NOT_PREDICTED = 1 << 25
E_TIMEOUT_S = 1800
C1_TIMEOUT_S = 600
GJ_TIMEOUT_S = 400

USER_VALUES = {
	"tas_replayer": "1", "tas_replayer_level_scripts": "1", "tas_replayer_level_scripts_early": "1",
	"tas_replayer_saveloaded_default": "1", "tas_block_real_input": "1", "tas_lockstep": "0", "tas_lockstep_auto": "1",
	"tas_lockstep_realtime": "1", "tas_stamina_mapswitch": "1", "tas_zone_crows": "1", "tas_strafebot": "1",
	"tas_strafebot_side": "0", "tas_strafebot_kick_margin": "0.0001", "tas_strafebot_band_margin": "0.0001",
	"tas_strafebot_nofrontback": "1", "tas_strafebot_smoothcam": "1", "tas_strafebot_smoothcam_fadetime": "350",
	"tas_strafebot_log": "0", "tas_editor_verify_pace": "real", "tas_editor_verify_on_save": "1",
	"tas_editor_checkpoint_ticks": "25", "cam_inert": "0.1", "g_always_run": "on", "g_autopickup": "off",
	"hud_crosshair": "on", "ph_frequency": "100.00000", "ph_iterations": "18", "g_corpsenum": "10",
	"rs_vis_distance": "1.5", "r__geometry_lod": "0.1", "texture_lod": "4", "srm_speedometer": "1",
	"srm_speedometer_draw_jump_max": "1", "srm_speedometer_draw_jump_gap": "1", "srm_speedometer_log": "1",
	"srm_timer_log": "1", "tas_radar_exo_loot": "1", "tas_replayer_ui_isolation": "0", "g_game_difficulty": "gd_novice",
	"tas_event_log": "1", "tas_test_nohit": "1", "tas_editor_predict_loot": "1", "tas_editor_predict_drops": "1",
	SWITCH: "1",
}
GJ_CONFIG = {
	"tas_replayer": "1", "tas_replayer_level_scripts": "0", "tas_replayer_saveloaded_default": "1",
	"tas_replayer_level_scripts_early": "0", "tas_lockstep": "0", "tas_lockstep_auto": "1", "tas_strafebot": "0",
	"tas_event_log": "1", "g_autopickup": "off", "tas_replayer_ui_isolation": "1", "tas_editor_verify_pace": "fast",
	"tas_editor_checkpoint_ticks": "25", "tas_editor_predict_loot": "1", "tas_editor_predict_drops": "1", SWITCH: "1",
}

MARK = "[tas_test] rlp "
INV_MARK = re.compile(r"^\[tas_test\] rlpinv (\S+)")
INV_HEADER = re.compile(r"^\[tas_editor\] dev inventory id=(\d+) (?:name=(\S*) count=(\d+)|not found)")
INV_ITEM = re.compile(r"^\s+id=(\d+) section=(\S+) slot=(-?\d+)(?: (.*))?$")
PATH = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=(\S+) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=(-?\d+)")
NOTICE = re.compile(r"^\[tas_editor\] notice tick=(\d+) bits=([0-9a-f]+) unvouching=(\d) reason=(.*)$")
VERIFY = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
NOT_PREDICTED = re.compile(r"^\[tas_editor\] not predicted tick=(-?\d+): (\S+)")
PARKED = re.compile(r"^\[tas_editor\] drop parked: (\S+) id=(\d+)")
REQUESTED = re.compile(r"^\[tas_editor\] drop requested: (\S+) id=(\d+)")
EPOCH = re.compile(r"^\[tas_editor\] epoch rule: reboot world_epoch=(\d+) target_epoch=(\d+) tick=(\d+) for=(\S+)")
RESTORED = re.compile(r"^\[tas_editor\] checkpoint restored tick=(\d+) for (\S+)")
DIFFERS = re.compile(r"^\[tas_editor\] (warning: re-run differs|checkpoint (suspect(ed|ion)|mismatch))")
LOOT_NOTICES = re.compile(r"^\[tas_editor\] warning: re-run differs at tick (\d+) field notices$")
E3_RESTORES = re.compile(r"\((\d+) restores\)")
SELFTEST_LINE = re.compile(r"^\[tas_editor\] selftest (E1b|E1|E2|E3|E4) (PASS|FAIL)(.*)$")
SELFTEST_DONE = re.compile(r"^\[tas_editor\] selftest done pass=(\d+) fail=(\d+)")
CHECKPOINTS = re.compile(r"^\[tas_editor\] checkpoints count=(\d+) bytes=(\d+) mismatches=(\d+)")
FOREIGN = re.compile(r"^\[tas_editor\] phys foreign contact .* name=(\S+)")
FEEL_TOUCH = "m_feel_touch"
FALL_REASON = "the fall of '"


# ---------------------------------------------------------------------------------------------
# Texts.

def md5(path):
	with open(path, "rb") as f:
		return hashlib.md5(f.read()).hexdigest()


def set_autostart(h, text, on):
	"""The script text with autostart = on, or off (h._autostart_off keeps the line ends)."""
	if not on:
		return h._autostart_off(text)
	return re.sub(r"(?im)^autostart\s*=\s*off(\r?)$", lambda m: "autostart = on" + m.group(1), text)


def l_text(user_text, label):
	"""radmain4 cut after RIFLE_LINE with the label's tail; the [editor] section kept; CR LF as the user's file."""
	nl = "\r\n" if "\r\n" in user_text else "\n"
	if user_text.count(RIFLE_LINE) != 1:
		raise ValueError("radmain4 has %d times %r, not once" % (user_text.count(RIFLE_LINE), RIFLE_LINE))
	head = user_text[:user_text.index(RIFLE_LINE) + len(RIFLE_LINE)]
	editor = user_text[user_text.index("[editor]"):]
	return head + nl + TAILS[label] + nl + nl + editor


def key_of(label):
	return KEY_PREFIX + label.lower()


def register_project(h, key):
	"""The editor's caches of a project, for cleanup (as ignore_item_collision.py)."""
	target = os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")
	for path in (target, target + ".tmp", target + ".autosave", target + ".autosave.found", target + ".path", target + ".path.tmp",
			target + ".path.old"):
		if path not in h._added_files:
			h._added_files.append(path)


def open_block(label, key, extra="", verify=True):
	out = ["@log rlp %s open" % label, "tas_editor_open " + key, "@wait editor edit", "tas_editor_dump", "tas_editor_notices",
		"tas_editor_export_trace rlp_%s_pred" % label.lower(), "tas_editor_seek 100000", "@wait editor edit",
		"@log rlpinv %s_end" % label, "tas_editor_dev inventory 0", "@log rlp %s opened" % label, "@flush"]
	text = "\n".join(out) + "\n" + extra
	if verify:
		text += "\n".join(["@log rlp %s verify" % label, "tas_editor_verify", "@wait editor live", "@wait editor edit",
			"@log rlp %s verified" % label, "tas_editor_dump", "tas_editor_export_trace rlp_%s_live live" % label.lower(), "@flush"]) + "\n"
	return text + "\n".join(["@log rlp %s closed" % label, "@flush", "tas_editor_close discard", "@wait_menu"]) + "\n"


def l3_block():
	"""After the open of L1 (playhead at the end, R + TAIL_WAIT - 1): relative steps, the self-test."""
	last = TAIL_WAIT + POST - 1			# the path's last tick is R + last
	back_mid = last - 100				# to R + 100: inside the reload motion, before the box is used up (~R + 181)
	back_before = last + 20				# to R - 20; then 170 on to R + 150
	out = ["@log rlp L3 mid", "tas_editor_seek 100000", "@wait editor edit", "tas_editor_step -%d" % back_mid, "@wait editor edit",
		"tas_editor_dump", "@log rlpinv L3_mid", "tas_editor_dev inventory 0",
		# from R + 100 (the reboot's world, the reload motion's epoch) back to R + 30 and on: a direct mid-reload restore
		"@log rlp L3 direct", "tas_editor_step -70", "@wait editor edit", "tas_editor_step 70", "@wait editor edit",
		"tas_editor_dump", "@log rlpinv L3_direct", "tas_editor_dev inventory 0",
		"@log rlp L3 end1", "tas_editor_seek 100000", "@wait editor edit", "tas_editor_dump", "@log rlpinv L3_end1",
		"tas_editor_dev inventory 0",
		"@log rlp L3 before", "tas_editor_step -%d" % back_before, "@wait editor edit", "tas_editor_step 170", "@wait editor edit",
		"tas_editor_dump", "@log rlp L3 end2", "tas_editor_seek 100000", "@wait editor edit", "tas_editor_dump"]
	if SELFTEST:
		out += ["@log rlp L3 selftest", "tas_editor_selftest quick %d %d" % SELFTEST, "@wait editor edit", "tas_editor_dump"]
	out += ["@log rlp L3 done", "@flush"]
	return "\n".join(out) + "\n"


def editor_text(labels, l3, l6):
	body = "@log rlp begin\n@timeout %d\n@wait_menu\n%s 1\n%s\n@log rlp switch\n" % (E_TIMEOUT_S - 60, SWITCH, SWITCH)
	for label in labels:
		body += open_block(label, key_of(label), l3_block() if (label == "L1" and l3) else "")
	if l6:
		body += "%s 0\n%s\n@log rlp L6 switch\n" % (SWITCH, SWITCH)
		for label in ("L1", "L5"):
			body += open_block("L6" + label, key_of(label), verify=False)
		body += "%s 1\n%s\n@log rlp L6 done\n" % (SWITCH, SWITCH)
	return body + "@log rlp end\n@flush\nquit\n"


def c1_text(label):
	trace = "rlp_%s_c1" % label.lower()
	return "\n".join(["@log rlp begin", "@timeout %d" % (C1_TIMEOUT_S - 60), "@wait_menu", "@log rlp c1 %s" % label,
		"tas_trace " + trace, "start server(%s/single/alife/load) client(localhost)" % SAVE, "@wait_script_start", "@actor",
		"@timeout %d" % (C1_TIMEOUT_S - 90), "@wait_script_actor", "@wait_frames 10", "@actor", "@log rlpinv %s_c1" % label,
		"tas_editor_dev inventory 0", "@log rlp c1 %s end" % label, "@flush", "@log rlp end", "@flush", "quit", ""])


def gj_project():
	return "\n".join(["; Written by tools/tas_scenarios/reload_prediction.py (gunjump regression).", "", "[script_stats]",
		"script_type = default", "save_name = %s" % GJ_KEY, "", "[script_event]", GJ_PROGRAM, ""])


def gj_text():
	return "\n".join(["@log rlp begin", "@timeout %d" % (GJ_TIMEOUT_S - 60), "@wait_menu", "%s 1" % SWITCH, SWITCH,
		"@log rlp GJ open", "tas_editor_open " + GJ_KEY, "@wait editor edit", "tas_editor_dump", "tas_editor_notices",
		"tas_editor_export_trace rlp_gj_pred", "tas_editor_seek 0", "@wait editor edit", "@log rlpinv GJ_start",
		"tas_editor_dev inventory 0", "tas_editor_seek 100000", "@wait editor edit", "@log rlpinv GJ_end", "tas_editor_dev inventory 0",
		"@log rlp GJ opened", "@flush", "@log rlp GJ verify", "tas_editor_verify", "@wait editor live", "@wait editor edit",
		"@log rlp GJ verified", "tas_editor_dump", "tas_editor_export_trace rlp_gj_live live", "@log rlp GJ closed", "@flush",
		"tas_editor_close discard", "@wait_menu", "@log rlp end", "@flush", "quit", ""])


# ---------------------------------------------------------------------------------------------
# Log reading.

def segments(lines):
	"""{marker: lines} after each "[tas_test] rlp <marker>" line up to the next marker."""
	out, current = {}, None
	for line in lines:
		if line.startswith(MARK):
			current = line[len(MARK):].strip()
			out[current] = []
		elif current is not None:
			out[current].append(line)
	return out


def inventories(lines):
	"""{label: [(section, extra without cond=)]} of the actor's dumps after "[tas_test] rlpinv <label>"."""
	out, current = {}, None
	for line in lines:
		m = INV_MARK.match(line)
		if m:
			current = m.group(1)
			continue
		if current is None:
			continue
		m = INV_HEADER.match(line)
		if m:
			out[current] = []
			continue
		m = INV_ITEM.match(line)
		if m and current in out:
			extra = " ".join(w for w in (m.group(4) or "").split() if not w.startswith("cond="))
			out[current].append((m.group(2), extra))
			continue
		if current in out:
			current = None
	return out


def inv_state(items):
	"""(wpn_ak74 magazine or None, sorted 5.45 box rounds) of an inventory dump; None without a dump."""
	if items is None:
		return None
	mags = [int(m.group(1)) for s, e in items if s == RIFLE for m in [re.search(r"mag=(\d+)", e)] if m]
	boxes = sorted(int(m.group(1)) for s, e in items if s == AMMO for m in [re.search(r"rounds=(\d+)", e)] if m)
	return (mags[0] if mags else None, boxes)


def path_of(lines):
	found = [m for m in (PATH.match(l) for l in lines) if m]
	return found[-1] if found else None


def path_text(p):
	return "ticks=%s hash=%s horizon=%s horizon_tick=%s unvouched_from=%s" % (p.group(1), p.group(2), p.group(4), p.group(5),
		p.group(7)) if p else "no path line"


def notices(lines):
	return [(int(m.group(1)), int(m.group(2), 16), int(m.group(3)), m.group(4)) for m in (NOTICE.match(l) for l in lines) if m]


def verify_of(lines):
	found = [m for m in (VERIFY.match(l) for l in lines) if m]
	return found[-1] if found else None


def cond_map(h, llt, lines, world):
	return llt.cond_map(llt.evc.event_lines(lines), world)


def items_steps(cmap, start):
	"""[(st, items before, items after)] of the st >= start whose items differ from the previous st's."""
	out, prev = [], None
	for st in sorted(cmap):
		v = cmap[st].get("items")
		if prev is not None and v != prev and st >= start:
			out.append((st, prev, v))
		prev = v
	return out


def weight_steps(cmap, start):
	"""[(st, weight before, weight after)] of the st >= start whose weight differs from the previous st's."""
	out, prev = [], None
	for st in sorted(cmap):
		v = cmap[st].get("weight")
		if prev is not None and v != prev and st >= start:
			out.append((st, prev, v))
		prev = v
	return out


def cond_diff(a, b, fields=None, to=None):
	"""(first differing st or None, text, compared count) over the sts both maps have (st <= to)."""
	common = sorted(st for st in a if st in b and (to is None or st <= to))
	for st in common:
		for f in fields or sorted(set(a[st]) | set(b[st])):
			if a[st].get(f) != b[st].get(f):
				return st, "st %d %s %s vs %s" % (st, f, a[st].get(f), b[st].get(f)), len(common)
	return None, "equal over %d ticks" % len(common), len(common)


# The C1 true runs of this scenario are menu loads of radarstart: not a level entry, so they get neither the hard reload
# nor the map-switch stamina credit that the editor gives a boot of a raw level-change autosave (spec
# 2026-12-05-tas-editor-entry-credit). Their power differs from st 0 by design and is left out of the true-run
# comparisons; the certified true run's power is compared in entry_credit.py (R5d') and hardreload_boot.py (B6).
def no_power(a, b, fields=None):
	"""The cond fields to compare against a menu-load true run: every field but power."""
	if fields is None:
		fields = sorted(set(f for st in a for f in a[st]) | set(f for st in b for f in b[st]))
	return [f for f in fields if f != "power"]


def cond_last(a, b):
	"""The last st both cond maps have (-1 none)."""
	return max([st for st in a if st in b] or [-1])


def trace_diff(llt, a, b, limit=None):
	"""-1 when traces a and b agree on [0, limit) (limit: the larger record count), else the first differing tick."""
	if not a.exists or not b.exists:
		return -2
	n = limit if limit is not None else max(a.records or 0, b.records or 0)
	fd = llt.first_diff(a, b, n)
	if fd is None:
		return -1
	if "missing in both" in fd[1]:
		return -1
	return fd[0]


def complete(h, label, result, extra=()):
	reasons = [p for p in (h.run_problem(result),) if p]
	if not result.driver_finished():
		reasons.append("the driver did not finish")
	reasons += [l for l in result.log_lines if l.startswith("[tas_editor] error")][:3]
	reasons += list(extra)
	return (not reasons, "rlp %s run complete (%.0f s)%s" % (label, result.seconds, ": " + "; ".join(reasons) if reasons else ""))


def drops_hits(cmap, lo, hi):
	"""Health and power drops of a cond map between lo and hi (the psy-antenna hit)."""
	out, prev = [], None
	for st in sorted(cmap):
		try:
			hh, pp = float(cmap[st]["health"]), float(cmap[st]["power"])
		except (KeyError, ValueError):
			continue
		if prev is not None and lo <= st <= hi and (hh < prev[0] - 0.001 or pp < prev[1] - 0.003):
			out.append("%d: health %.4f>%.4f power %.4f>%.4f" % (st, prev[0], hh, prev[1], pp))
		prev = (hh, pp)
	return out


# ---------------------------------------------------------------------------------------------
# Games.

class Fixture(object):
	"""The installed radmain4 copies; one may autostart."""

	def __init__(self, h, user_text):
		self.h, self.texts = h, {}
		for label in L_ORDER:
			self.texts[label] = l_text(user_text, label)
		self.texts["R4"] = user_text

	def install(self, labels, active=None):
		for label in labels:
			key = key_of(label)
			self.h.install_appdata_script(key + ".ltx", set_autostart(self.h, self.texts[label], label == active))
			register_project(self.h, key)

	def remove(self, labels):
		for label in labels:
			path = os.path.join(self.h.APPDATA, "tas_scripts", key_of(label) + ".ltx")
			for p in (path, path + ".path", path + ".path.old", path + ".tmp"):
				if os.path.exists(p):
					os.remove(p)


def run_game(h, test, config, timeout, traces):
	h.install_test(NAME, test)
	h.write_config(config, NAME)
	for name in traces:
		h.keep_trace(name, "stale")
	h.EXTRA_FLAGS[:] = ["-tas_test"]
	result = h.run_game(timeout)
	kept = dict((name, h.keep_trace(name, NAME)) for name in traces)
	h.note("rlp game %s: %.1f s, log %s" % (test.split("\n")[0], result.seconds, result.log_copy))
	return result, kept


def log_interesting(h, lines, tag):
	for line in lines:
		if (line.startswith(("[tas_editor] not predicted", "[tas_editor] epoch rule", "[tas_editor] checkpoint restored",
				"[tas_editor] selftest", "[tas_editor] path ", "[tas_editor] verify=", "[tas_editor] live judge", "[tas_editor] drop ",
				"[tas_editor] checkpoint refused", "[tas_editor] checkpoints count", MARK, "[tas_test] rlpinv", "! Unknown command",
				"[tas_editor] phys foreign")) or DIFFERS.match(line) or (line.startswith("[tas_editor] notice ") and "tick=1 " not in line)
				or line.startswith("[tas_editor] dev inventory") or INV_ITEM.match(line)):
			h.note("rlp %s: %s" % (tag, line.rstrip()))


def reload_tick(label, path):
	"""(R from the path's ticks, text); R None without a path."""
	if path is None:
		return None, "no path line"
	r = int(path.group(1)) - POST - TAIL_AFTER[label]
	pinned = RELOAD_TICK.get(label)
	return r, "R=%d (path ticks %s - %d - %d; pinned %s)" % (r, path.group(1), POST, TAIL_AFTER[label], pinned)


def reload_notices(ns, lo):
	return [n for n in ns if n[0] >= lo and n[1] & (BIT_NOT_RUN | BIT_RELOAD | BIT_NOT_PREDICTED)]


def editor_game(h, llt, fixture, labels, l3, l6, runs, log_all):
	checks = []
	fixture.install(L_ORDER)
	traces = ["rlp_%s_%s" % (l.lower(), k) for l in labels for k in ("pred", "live")]
	result, kept = run_game(h, editor_text(labels, l3, l6), USER_VALUES, E_TIMEOUT_S, traces)
	log = result.log_lines
	log_all += log
	log_interesting(h, log, "E")
	seg = segments(log)
	inv = inventories(log)
	want = ["%s %s" % (l, s) for l in labels for s in ("open", "opened", "verified", "closed")]
	if l3 and "L1" in labels:
		want += ["L3 mid", "L3 direct", "L3 end1", "L3 before", "L3 end2", "L3 done"]
	if l6:
		want += ["L6L1 opened", "L6L5 opened", "L6 done"]
	missing = [m for m in want if m not in seg]
	checks.append(complete(h, "editor", result, ["missing log sections %s" % missing] if missing else []))
	for label in labels:
		opened = seg.get("%s open" % label, []) + seg.get("%s opened" % label, [])
		live = seg.get("%s verify" % label, [])
		r = {"path": path_of(seg.get("%s open" % label, [])), "notices": notices(opened), "fz": cond_map(h, llt, opened, "fz"),
			"lv": cond_map(h, llt, live, "lv"), "verify": verify_of(seg.get("%s verified" % label, [])),
			"pred": llt.Trace(kept["rlp_%s_pred" % label.lower()]), "live": llt.Trace(kept["rlp_%s_live" % label.lower()]),
			"inv": inv.get("%s_end" % label), "opened": opened,
			"not_predicted": [(int(m.group(1)), m.group(2)) for m in (NOT_PREDICTED.match(l) for l in opened) if m]}
		r["R"], r["Rtext"] = reload_tick(label, r["path"])
		runs[label] = r
		h.note("rlp %s path %s; %s; notices %s; verify %s; end inventory %s" % (label, path_text(r["path"]), r["Rtext"],
			[n for n in r["notices"] if n[0] != 1], r["verify"].group(0) if r["verify"] else "missing", inv_state(r["inv"])))
	if l3 and "L1" in runs:
		checks += l3_checks(h, seg, inv, runs["L1"])
	if l6:
		checks += l6_checks(h, seg, inv, runs)
	return checks


def c1_game(h, llt, fixture, label, runs, log_all):
	fixture.install(L_ORDER + ["R4"] if label == "R4" else L_ORDER, active=label)
	trace = "rlp_%s_c1" % label.lower()
	try:
		result, kept = run_game(h, c1_text(label), USER_VALUES, C1_TIMEOUT_S, [trace])
	finally:
		fixture.install([label], active=None)
	log_all += result.log_lines
	log_interesting(h, [l for l in result.log_lines if not l.startswith("[tas_event]")], "C1 " + label)
	reasons = [] if any(l.startswith("[tas_replayer] script finished") for l in result.log_lines) else ["no '[tas_replayer] script finished'"]
	runs.setdefault(label, {})
	runs[label]["tr"] = cond_map(h, llt, result.log_lines, "tr")
	runs[label]["true"] = llt.Trace(kept[trace])
	runs[label]["c1inv"] = inventories(result.log_lines).get("%s_c1" % label)
	h.note("rlp %s C1: %d cond ticks, %s trace records, inventory %s" % (label, len(runs[label]["tr"]), runs[label]["true"].records,
		inv_state(runs[label]["c1inv"])))
	return [complete(h, "C1 " + label, result, reasons)]


# ---------------------------------------------------------------------------------------------
# Checks.

def l_checks(h, llt, label, r, c1):
	"""L1, L4s, L4d, L5 (switch 1)."""
	checks = []
	R = r.get("R")
	tag = "rlp %s" % label
	pinned = RELOAD_TICK.get(label)
	checks.append((R is not None and (pinned is None or R == pinned), "%s the reload tick: %s%s" % (tag, r.get("Rtext"),
		"" if pinned is not None else " (not pinned: no fixture-moved check)")))
	if R is None:
		return checks
	p = r["path"]
	checks.append((p is not None and p.group(4) == "end", "%s the prediction runs to the end: %s" % (tag, path_text(p))))
	# L5: the fire press itself keeps the fire/zoom design's notice "firing '<weapon>' at tick N is not predicted: its
	# condition is random per run" (bit 25, a separate limit, not the reload's): noted, not judged.
	fire = [n for n in r["notices"] if n[1] & BIT_NOT_PREDICTED and n[3].startswith("firing '")]
	for n in fire:
		h.note("%s NOTE fire notice, not judged here: %s" % (tag, n))
	bad = [n for n in reload_notices(r["notices"], R - 2) if n not in fire]
	np_lines = [n for n in r["not_predicted"] if n[0] >= R - 2 and not n[1].startswith("fire|")]
	checks.append((not bad and not np_lines, "%s the reload is vouched: notices with bit 16/19/25 from tick %d %s, not-predicted "
		"lines %s (want none)" % (tag, R - 2, bad or "none", np_lines or "none")))
	fz, lv, tr = r["fz"], r["lv"], r.get("tr", {}) if c1 else None
	steps = {"fz": items_steps(fz, R), "lv": items_steps(lv, R)}
	if c1:
		steps["tr"] = items_steps(tr, R)
	if label in ("L1", "L5"):
		ok = all(len(s) == 1 and int(s[0][2]) == int(s[0][1]) - 1 for s in steps.values()) and len(set(s[0][0] for s in steps.values() if s)) == 1
		checks.append((ok, "%s the used-up box leaves the inventory once, at the same tick in every world: items steps from R %s "
			"(want one -1 step, equal st)" % (tag, steps)))
		parked = [m.group(1) for m in (PARKED.match(l) for l in r["opened"]) if m]
		checks.append((parked == [AMMO], "%s exactly one 'drop parked: %s' line in the prediction: %s" % (tag, AMMO, parked or "none")))
		want_end = (30, [3])
	else:
		wsteps = {"fz": weight_steps(fz, R), "lv": weight_steps(lv, R)}
		if c1:
			wsteps["tr"] = weight_steps(tr, R)
		if label == "L4s":
			ok = all(not s for s in steps.values()) and all(not s for s in wsteps.values())
			checks.append((ok, "%s nothing leaves the inventory after the aborted reload: items steps %s, weight steps %s (want none)" % (
				tag, steps, wsteps)))
			want_end = (0, [3, 30])
		else:
			ok = (all(len(s) == 1 for s in steps.values()) and all(len(s) == 1 for s in wsteps.values())
				and len(set(s[0] for s in steps.values() if s)) == 1 and len(set(s[0] for s in wsteps.values() if s)) == 1
				and all(s[0][0] == x[0][0] for s, x in zip(steps.values(), wsteps.values()) if s and x))
			checks.append((ok, "%s only the rifle's drop changes the inventory, at the same tick by the same weight in every world: "
				"items steps %s, weight steps %s (want one each, equal, same st)" % (tag, steps, wsteps)))
			want_end = (None, [3, 30])
	fall = [n for n in r["notices"] if n[3].startswith(FALL_REASON)]
	foreign = [n for n in r["notices"] if n[1] & BIT_FOREIGN]
	fc = [m.group(1) for m in (FOREIGN.match(l) for l in r["opened"]) if m and m.group(1).startswith("ammo_")]
	checks.append((not fall and not foreign and not fc, "%s no fall notice %s, no foreign-event notice (bit 9) %s, no foreign "
		"contact with an ammo box %s" % (tag, fall or "none", foreign or "none", fc or "none")))
	got = inv_state(r.get("inv"))
	checks.append((got == want_end, "%s the prediction's inventory at the end: wpn_ak74 magazine and 5.45 boxes %s (want %s)" % (
		tag, got, want_end)))
	need = R + TAIL_AFTER[label] - 1		# the program's last tick: the cond lines must reach past the reload
	a, t, n = cond_diff(fz, lv)
	checks.append((a is None and cond_last(fz, lv) >= need, "%s cond lines prediction == live: %s; last common st %d (want >= %d)" % (
		tag, t, cond_last(fz, lv), need)))
	v = r["verify"]
	checks.append((v is not None and v.group(1) == "VERIFIED", "%s Verify: %s (want VERIFIED)" % (tag, v.group(0) if v else "no verify line")))
	fd = trace_diff(llt, r["pred"], r["live"])
	checks.append((fd == -1, "%s prediction trace == live trace: first difference %d (-1 none, -2 a trace is missing; %s / %s records)" % (
		tag, fd, r["pred"].records, r["live"].records)))
	if c1:
		a, t, n = cond_diff(lv, tr, no_power(lv, tr))
		b, t2, m = cond_diff(fz, tr, no_power(fz, tr))
		checks.append((a is None and b is None and cond_last(lv, tr) >= need and cond_last(fz, tr) >= need, "%s cond lines of the true "
			"run == live (%s) and == prediction (%s); last common st %d / %d (want >= %d)" % (tag, t, t2, cond_last(lv, tr),
			cond_last(fz, tr), need)))
		fd1, fd2 = trace_diff(llt, r["true"], r["live"]), trace_diff(llt, r["true"], r["pred"])
		checks.append((fd1 == -1 and fd2 == -1, "%s true trace == live trace (first difference %d) and == prediction (%d)" % (tag, fd1, fd2)))
		got = inv_state(r.get("c1inv"))
		checks.append((got == want_end, "%s the true run's inventory after the script: %s (want %s)" % (tag, got, want_end)))
	return checks


def real_differ(line):
	"""A differs/mismatch line L3 judges: not m_feel_touch, not the loot tick's notices alone (pre-existing, spec 4 L3)."""
	if not DIFFERS.match(line) or FEEL_TOUCH in line:
		return False
	m = LOOT_NOTICES.match(line)
	return not (m and int(m.group(1)) == LOOT_TICK)


def l3_checks(h, seg, inv, r):
	checks = []
	R = r.get("R")
	if R is None:
		return [(False, "rlp L3: no reload tick R of L1")]
	h0 = r["path"].group(2) if r["path"] else None
	mid = seg.get("L3 mid", [])
	rb = [m.group(0) for m in (EPOCH.match(l) for l in mid) if m and m.group(4) == "seek"]
	got_mid = inv_state(inv.get("L3_mid"))
	checks.append((bool(rb) and got_mid == (0, [3, 30]), "rlp L3 a step back into the reload motion (R + ~100) after the box was "
		"used up: epoch reboot %s (want one, for=seek); inventory there %s (want (0, [3, 30]))" % (rb or "none", got_mid)))
	end1 = path_of(seg.get("L3 end1", []))
	got_end = inv_state(inv.get("L3_end1"))
	checks.append((end1 is not None and end1.group(2) == h0 and got_end == inv_state(r.get("inv")) and got_end == (30, [3]),
		"rlp L3 the seek on to the end: hash %s (want %s), inventory %s (want the open's %s and (30, [3]))" % (
		end1.group(2) if end1 else None, h0, got_end, inv_state(r.get("inv")))))
	all3 = sum((seg.get(k, []) for k in ("L3 mid", "L3 direct", "L3 end1", "L3 before", "L3 end2", "L3 selftest")), [])
	differs = [l for l in all3 if real_differ(l)]
	for l in all3:
		if DIFFERS.match(l) and FEEL_TOUCH in l:
			h.note("rlp L3 known latent near-character compare, not failed: %s" % l)
		elif DIFFERS.match(l) and not real_differ(l):
			h.note("rlp L3 NOTE the loot's info transfer notice at %d came or went in a reboot (pre-existing, spec 4 L3), not failed: %s" % (
				LOOT_TICK, l))
	# The direct mid-reload restore: from R + 100 (the reboot's world) back to R + 30 and on to R + 100.
	direct = seg.get("L3 direct", [])
	d_rest = [int(m.group(1)) for m in (RESTORED.match(l) for l in direct) if m]
	d_mid = [x for x in d_rest if R < x < R + USED_UP]
	d_rb = [m.group(0) for m in (EPOCH.match(l) for l in direct) if m]
	d_diff = [l for l in direct if DIFFERS.match(l) and FEEL_TOUCH not in l]
	d_cps = [m for m in (CHECKPOINTS.match(l) for l in direct) if m]
	got_direct = inv_state(inv.get("L3_direct"))
	checks.append((bool(d_mid) and not d_rb and not d_diff and bool(d_cps) and d_cps[-1].group(3) == "0" and got_direct == (0, [3, 30]),
		"rlp L3 a direct restore inside the reload motion: restores %s (want one at R < tick < R + %d = %d..%d), reboot lines %s "
		"(want none), differs lines %s (want none; one at the loot tick drops the checkpoints), checkpoint mismatches %s (want 0), "
		"inventory %s (want (0, [3, 30]))" % (d_rest or "none", USED_UP, R + 1, R + USED_UP - 1, d_rb or "none", d_diff[:2] or "none",
		d_cps[-1].group(3) if d_cps else "no checkpoints line", got_direct)))
	end2 = path_of(seg.get("L3 end2", []))
	restored = [m.group(0) for m in (RESTORED.match(l) for l in seg.get("L3 before", [])) if m]
	h.note("rlp L3 restores in the step back before the reload and on to R + 150: %s" % (restored or "none"))
	checks.append((not differs and end2 is not None and end2.group(2) == h0, "rlp L3 steps before the reload and across it: "
		"differs/mismatch lines %s; hash at the end %s (want %s)" % (differs[:2] or "none", end2.group(2) if end2 else None, h0)))
	if not SELFTEST:
		checks.append((False, "rlp L3 self-test: no pinned range (SELFTEST is None: pin it from the L1 reload tick)"))
		return checks
	st = seg.get("L3 selftest", [])
	lines = [m.groups() for m in (SELFTEST_LINE.match(l) for l in st) if m]
	e3 = [x for x in lines if x[0] == "E3"]
	cps = [m for m in (CHECKPOINTS.match(l) for l in st) if m]
	for x in lines:
		h.note("rlp L3 selftest %s %s%s" % x)
	restores = [int(m.group(1)) for m in (E3_RESTORES.search(x[2]) for x in e3 if x[1] == "PASS") if m]
	ok = bool(e3) and all(x[1] == "PASS" for x in e3) and restores and min(restores) > 0 and bool(cps) and cps[-1].group(3) == "0"
	checks.append((ok, "rlp L3 self-test quick %d..%d after the box was used up: E3 %s (want PASS with n > 0 restores); checkpoint "
		"mismatches %s (want 0)" % (
		SELFTEST[0], SELFTEST[1], [x[1] + x[2][:80] for x in e3] or "no E3 line", cps[-1].group(3) if cps else "no checkpoints line")))
	return checks


def l6_checks(h, seg, inv, runs):
	checks = []
	for label, pinned, bit, text in (("L1", L1_OFF_HASH, BIT_NOT_RUN, "reload at tick %d is not run in the prediction"),
			("L5", L5_OFF_HASH, BIT_RELOAD, "the weapon reloads by itself at tick %d")):
		lines = seg.get("L6%s open" % label, []) + seg.get("L6%s opened" % label, [])
		p, ns = path_of(lines), notices(lines)
		R = runs.get(label, {}).get("R")
		if R is None:
			r, _ = reload_tick(label, p)
			R = r
		hit = [n for n in ns if R is not None and abs(n[0] - R) <= 2 and n[1] & bit and n[2] == 1
			and n[3].startswith(text.split("%d")[0]) and n[3].startswith(text % n[0])]
		got = inv_state(inv.get("L6%s_end" % label))
		h.note("rlp L6 %s with %s 0: path %s; notices %s; end inventory %s" % (label, SWITCH, path_text(p), [n for n in ns if n[0] != 1], got))
		hash_ok = p is not None and (pinned is None or p.group(2) == pinned)
		checks.append((bool(hit) and hash_ok and got == (0, [3, 30]), "rlp L6 %s with %s 0: today's notice %r near tick %s %s; "
			"hash %s (pinned %s); end inventory %s (want (0, [3, 30]))" % (label, SWITCH, text, R, "found" if hit else "MISSING",
			p.group(2) if p else None, pinned or "not pinned", got)))
	lines = seg.get("L6L1 open", []) + seg.get("L6L1 opened", [])
	R = runs.get("L1", {}).get("R")
	if R is None or "L1" not in runs:
		checks.append((False, "rlp L6 control: no L1 reload tick to judge it by"))
		return checks
	off_steps = items_steps(cond_map_cached(runs, lines), R)
	live_steps = items_steps(runs["L1"]["lv"], R)
	checks.append((not off_steps and len(live_steps) == 1, "rlp L6 control: with %s 0 the prediction keeps the box (items steps "
		"from R %s, want none) while the live run uses it up (%s, want one)" % (SWITCH, off_steps, live_steps)))
	return checks


def cond_map_cached(runs, lines):
	llt = runs["_llt"]
	return llt.cond_map(llt.evc.event_lines(lines), "fz")


def l2_checks(h, llt, r):
	checks = []
	ns = r["notices"]
	rel = [n for n in ns if (n[1] & (BIT_NOT_RUN | BIT_RELOAD) and "reload" in n[3]) or (n[1] & BIT_NOT_PREDICTED and "the reload of" in n[3])]
	checks.append((not rel and r["path"] is not None, "rlp L2 radmain4: no reload notice (bit 16/19, or bit 25 'the reload of'): %s; "
		"path %s" % (rel or "none", path_text(r["path"]))))
	v = r["verify"]
	ok = v is not None and (v.group(1) == "VERIFIED" or (v.group(1) == "DIFFERS" and int(v.group(2)) >= R4_HIT_FROM))
	checks.append((ok, "rlp L2 Verify: %s (want VERIFIED, or DIFFERS at %d or later: the psy-antenna hit; never 1803 power)" % (
		v.group(0) if v else "no verify line", R4_HIT_FROM)))
	fz, lv, tr = r["fz"], r["lv"], r.get("tr", {})
	for a_name, b_name in (("fz", "lv"), ("fz", "tr"), ("lv", "tr")):
		fields = no_power({}, {}, list(R4_FIELDS)) if "tr" in (a_name, b_name) else R4_FIELDS
		a, t, n = cond_diff(r[a_name] if a_name != "tr" else tr, r[b_name] if b_name != "tr" else tr, fields, R4_CLEAN_TO)
		checks.append((a is None and n >= R4_CLEAN_TO - 5, "rlp L2 cond %s of %s == %s through st %d: %s" % ("/".join(fields),
			a_name, b_name, R4_CLEAN_TO, t)))
		a2, t2, _ = cond_diff(r[a_name] if a_name != "tr" else tr, r[b_name] if b_name != "tr" else tr)
		h.note("rlp L2 every cond field %s vs %s over the whole run: %s" % (a_name, b_name, t2))
	# The L2 true run is a menu load of radarstart: not a level entry, so its level_hardreload script runs without the
	# hard reload and its live restrictors give the psy-antenna hit at 2505. The editor boots a level_hardreload project
	# through the dead save (spec 2026-12-05-tas-editor-hardreload-boot), so its live run has no psi hit: the two are
	# compared up to the hit; the certified true run (hardreload_boot.py B6a) equals the editor over the whole run.
	a, t, n = cond_diff(lv, tr, no_power(lv, tr), R4_CLEAN_TO)
	checks.append((a is None and n >= R4_CLEAN_TO - 5, "rlp L2 live == true run (menu load, no hard reload, no credit), every cond field but power "
		"through st %d: %s" % (R4_CLEAN_TO, t)))
	fd = trace_diff(llt, r["live"], r["true"])
	checks.append((fd == -1 or fd > R4_CLEAN_TO, "rlp L2 live trace == true trace (menu load) through %d: first difference %d (-1 none; "
		"%s / %s records)" % (R4_CLEAN_TO, fd, r["live"].records, r["true"].records)))
	if fd > R4_CLEAN_TO:
		h.note("rlp L2 NOTE the menu-load true run leaves the live one at %d: its world has live restrictors (no hard reload, "
			"the psy-antenna hit); the editor's boots through the dead save" % fd)
	fd = trace_diff(llt, r["pred"], r["live"])
	checks.append((fd == -1 or fd > R4_CLEAN_TO, "rlp L2 prediction trace == live trace through %d: first difference %d" % (R4_CLEAN_TO, fd)))
	if fd > R4_CLEAN_TO:
		h.note("rlp L2 NOTE the prediction's trace leaves the live one at %d: the psy-antenna script hit (spec section 5, a separate "
			"gap, not judged here)" % fd)
	for name, cmap in (("prediction", fz), ("live", lv), ("true", tr)):
		h.note("rlp L2 NOTE %s health/power drops in %d..%d: %s" % (name, R4_HIT_FROM - 5, R4_CLEAN_TO + 5,
			drops_hits(cmap, R4_HIT_FROM - 5, R4_CLEAN_TO + 5) or "none"))
	pi, ti = r.get("inv"), r.get("c1inv")
	same = pi is not None and ti is not None and Counter(pi) == Counter(ti)
	checks.append((same, "rlp L2 the prediction's inventory at the end == the true run's after the script: %s / %s" % (inv_state(pi), inv_state(ti))))
	return checks


def gj_game(h, llt, log_all):
	checks = []
	save = os.path.join(GJ_SAVE_DIR, "gunjump.sav")
	if not os.path.isfile(save):
		return [(False, "rlp GJ: the save %s is missing" % save)]
	h._copy_save(GJ_SAVE_DIR, "gunjump", GJ_KEY)
	h.hide_level_scripts("l12_stancia")
	h.install_appdata_script(GJ_KEY + ".ltx", gj_project())
	register_project(h, GJ_KEY)
	result, kept = run_game(h, gj_text(), GJ_CONFIG, GJ_TIMEOUT_S, ["rlp_gj_pred", "rlp_gj_live"])
	log_all += result.log_lines
	log_interesting(h, result.log_lines, "GJ")
	seg = segments(result.log_lines)
	inv = inventories(result.log_lines)
	checks.append(complete(h, "GJ", result, [] if "GJ verified" in seg else ["no 'GJ verified' section"]))
	opened = seg.get("GJ open", []) + seg.get("GJ opened", [])
	p, ns = path_of(seg.get("GJ open", [])), notices(opened)
	bad = reload_notices(ns, GJ_RELOAD)
	h.note("rlp GJ path %s; notices %s" % (path_text(p), ns))
	checks.append((p is not None and p.group(4) == "end" and not bad, "rlp GJ reload with no ammo box: path %s; notices with bit "
		"16/19/25 from tick %d %s (want none)" % (path_text(p), GJ_RELOAD, bad or "none")))
	start, end = inv.get("GJ_start"), inv.get("GJ_end")
	mag = lambda items: [e for s, e in (items or []) if s == "wpn_lr300"]
	rounds = [int(m.group(1)) for m in (re.search(r"mag=(\d+)", e) for e in mag(start)) if m]
	checks.append((bool(rounds) and rounds[0] < GJ_MAG_SIZE, "rlp GJ the lr300's magazine at tick 0 is below %d (the reload runs and "
		"finds no ammo): %s" % (GJ_MAG_SIZE, mag(start) or "no lr300")))
	checks.append((start is not None and end is not None and mag(start) and mag(start) == mag(end), "rlp GJ the lr300 is unchanged: "
		"tick 0 %s, end %s" % (mag(start), mag(end))))
	v = verify_of(seg.get("GJ verified", []))
	fd = trace_diff(llt, llt.Trace(kept["rlp_gj_pred"]), llt.Trace(kept["rlp_gj_live"]))
	checks.append((v is not None and v.group(1) == "VERIFIED" and fd == -1, "rlp GJ Verify %s (want VERIFIED); prediction trace == "
		"live trace: first difference %d" % (v.group(0) if v else "no verify line", fd)))
	return checks


def env_list(name, default):
	return [v.strip().lower() for v in os.environ.get(name, default).split(",") if v.strip()]


def run(h, options):
	llt = h.scenario_helper("loot_live_vs_true")
	parts = env_list("RLP_PARTS", "l1,l4,l5,l6,l2,gj")
	c1 = os.environ.get("RLP_C1", "1") != "0"
	unknown = [p for p in parts if p not in ("l1", "l4", "l5", "l6", "l2", "gj")]
	if unknown:
		return [(False, "rlp: unknown RLP_PARTS %s" % unknown)]
	checks, runs, log_all = [], {"_llt": llt}, []
	h.note("rlp parts %s, true runs %s; pinned reload ticks %s, L1/L5 off hashes %s/%s, self-test %s" % (parts, c1, RELOAD_TICK,
		L1_OFF_HASH, L5_OFF_HASH, SELFTEST))
	if any(p in parts for p in ("l1", "l4", "l5", "l6", "l2")):
		if not os.path.isfile(RADMAIN4):
			return [(False, "rlp: radmain4 %s is missing (RLP_RADMAIN4)" % RADMAIN4)]
		digest = md5(RADMAIN4)
		checks.append((digest == RADMAIN4_MD5, "rlp the fixture route %s is the measured radmain4 (md5 %s, want %s)" % (RADMAIN4, digest,
			RADMAIN4_MD5)))
		user_text = h.read_text(RADMAIN4)
		fixture = Fixture(h, user_text)
		saves = h.saves_dir()
		user = os.environ.get("USERNAME", "").lower()
		aside = tempfile.mkdtemp(prefix="tas_rlp_aside_")
		moved = []
		for name in (user + "_quicksave", user + "_autosave", "all"):
			for ext in (".sav", ".dds"):
				path = os.path.join(saves, name + ext)
				if os.path.isfile(path):
					moved.append((os.path.join(aside, name + ext), path))
					shutil.move(path, os.path.join(aside, name + ext))
		try:
			h.install_user_save(SAVE, SAVE)
			h.hide_level_scripts(LEVEL)
			labels = [l for l in L_ORDER if (l == "L1" and ("l1" in parts or "l6" in parts)) or (l.startswith("L4") and "l4" in parts)
				or (l == "L5" and ("l5" in parts or "l6" in parts))]
			if labels:
				checks += editor_game(h, llt, fixture, labels, "l1" in parts, "l6" in parts, runs, log_all)
				for label in labels:
					if c1 and (label != "L5" or "l5" in parts) and (label != "L1" or "l1" in parts):
						checks += c1_game(h, llt, fixture, label, runs, log_all)
				for label in labels:
					if (label == "L1" and "l1" in parts) or (label.startswith("L4") and "l4" in parts) or (label == "L5" and "l5" in parts):
						checks += l_checks(h, llt, label, runs[label], c1)
			if "l2" in parts:
				checks += l2_game(h, llt, fixture, runs, log_all, c1)
		finally:
			for target, path in moved:
				while path in h._added_files:
					h._added_files.remove(path)
				if os.path.exists(path):
					os.remove(path)
				shutil.move(target, path)
			shutil.rmtree(aside, ignore_errors=True)
	if "gj" in parts:
		checks += gj_game(h, llt, log_all)
	unknown_switch = [l for l in log_all if l.startswith(UNKNOWN)]
	checks.insert(0, (bool(log_all) and not unknown_switch, "rlp the console knows %s%s" % (SWITCH, ": the log has '%s' (a build "
		"without the switch)" % UNKNOWN if unknown_switch else "")))
	return checks


def l2_game(h, llt, fixture, runs, log_all, c1):
	checks = []
	fixture.install(L_ORDER, active=None)
	fixture.install(["R4"], active="R4")
	text = "@log rlp begin\n@timeout %d\n@wait_menu\n%s 1\n%s\n" % (E_TIMEOUT_S - 60, SWITCH, SWITCH) + open_block("R4", key_of("R4")) \
		+ "@log rlp end\n@flush\nquit\n"
	result, kept = run_game(h, text, USER_VALUES, E_TIMEOUT_S, ["rlp_r4_pred", "rlp_r4_live"])
	log_all += result.log_lines
	log_interesting(h, result.log_lines, "L2")
	seg = segments(result.log_lines)
	inv = inventories(result.log_lines)
	checks.append(complete(h, "L2 editor", result, [] if "R4 verified" in seg else ["no 'R4 verified' section"]))
	opened = seg.get("R4 open", []) + seg.get("R4 opened", [])
	r = {"path": path_of(seg.get("R4 open", [])), "notices": notices(opened), "fz": cond_map(h, llt, opened, "fz"),
		"lv": cond_map(h, llt, seg.get("R4 verify", []), "lv"), "verify": verify_of(seg.get("R4 verified", [])),
		"pred": llt.Trace(kept["rlp_r4_pred"]), "live": llt.Trace(kept["rlp_r4_live"]), "inv": inv.get("R4_end")}
	runs["R4"] = r
	h.note("rlp L2 path %s; notices %s; verify %s" % (path_text(r["path"]), [n for n in r["notices"] if n[0] != 1],
		r["verify"].group(0) if r["verify"] else "missing"))
	if not c1:
		r["tr"], r["true"], r["c1inv"] = {}, llt.Trace(None), None
		return checks + [(False, "rlp L2 needs the true run (RLP_C1=0)")]
	checks += c1_game(h, llt, fixture, "R4", runs, log_all)
	fixture.install(["R4"], active=None)
	return checks + l2_checks(h, llt, runs["R4"])
