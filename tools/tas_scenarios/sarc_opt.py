"""The lift watch, the named lift stop causes and the lift key check on the user's Sarcophagus route (plan
2026-12-04-tas-elevator-optimizations, Task 4; the design,
section 9), and the official Bar route without a lift (Review Focus 4).

One game start per stage. A Sarcophagus stage loads a byte copy of the user's save tas_sarcmain with exactly one active
level script of l12u_sarcofag: the stage's synthetic script tas_test_sarc_<stage>.ltx, built from the user's sarcmain
snapshot of 2026-12-03. verified_env "1 1 0.0001 0.0001 nofrontback".

	death     the c2chain script (liftbounce 74, liftaccel 12, zone, liftaccel 25, liftbounce 5, liftaccel 35): the contacts in
	          the shaft at 15.58 m/s kill the actor; the watch names the death and stops the script
	r2watch   sarcmain with the missing ';' after its liftbounce: contacts at 14.60 m/s, the lift ends with liftexit()
	keycheck  liftaccel(back, 20) right after liftprimer(back, forward): back points along the residual
	edeath    the death script opened in the editor: the prediction ends as a stall named 'lift: the actor died' (in the
	          frozen world the kill is a notice, so the session names it from the replayer's lift watch, TASEdLiftOn)
	barmain   the user's tas_scripts/barmain.ltx on tas_barstrafed: the trace equals the Task 0 baseline and no lift line
	fast      (Task 6) sarcmain up to its primer, liftprimerfast(back, forward) in its place, then FAST_TAIL: one line
	          "liftprimerfast release vh=1.3770 lockout=16 predicted window=13" (as measured: lockout <= 16, window 13),
	          the primer's jump on trace record 120 (probe tick 121, the first allowed tick), no stop, the script finishes
	turn180   (Task 7) the R2 column (lead=0 primer, liftbounce 74) with liftturn(6.396, key=back) at the probe's zone y 5,
	          the 81 hand pairs replaced by liftbounce(back, 81, 0, 0), the user's tail (+moveleft: BL): one line
	          "liftturn done after <n> ticks, holding back" with n in 50..56, no stop, the exit at trace record 815 (R2's)
	          with s 30.4920 and its first heading -128.60 (+-0.05)
	turnm60   the same with liftturn(126.396) and liftbounce(forward, ...): done, no stop, first exit heading 81.40 (FL)
	turn20    the same with liftturn(-153.604, key=forward), 20 degrees from the model (a detour): done (the model rests
	          exactly on the target), no stop, first exit heading 161.40 (FL: camera -153.604 - 45)
	turnbad   liftturn(6.396, key=forward): the stop "liftturn: key=forward does not point against the residual at yaw 6.396"
	turnlazy  (Task 10 fix 1) the fast primer, a lazy liftaccel(forward, lazyheight=4, cap=6) and liftturn(126.396,
	          key=forward) directly after it (no tick between, design 6 Use): the lazy stage resolves on the tick after
	          its last release and the turn starts there: plan, "done ... holding forward", no stop, liftexit standing,
	          the script finished
	turnbounce (Task 10 fix 1) turnm60 with liftturn(126.396) directly after the liftbounce (no zone between): the
	          bounce's last fall resolves on the tick after a release and the turn starts there: done, no stop, first
	          exit heading 81.40
	turn0     (final review I1) the playtest's P1d: liftturn(90), then liftturn(0) from the camera's positive side, which
	          the planner could not plan before (the model rests at 2pi there): two plan lines with ticks >= 0, two
	          'liftturn done' lines, no stop
	turnlost  (final review I2) the playtest's b1_cap146: the lazy stage, then liftturn(6.396, key=back) on the slow
	          column, where a solid at y 6 catches the actor (airborne 0, a latched movement bit snaps the model yaw):
	          the stop "liftturn: lift lost: touched a solid", no 'liftturn done' line
	fastp3    (polish P1) the playtest's p3_live: +crouch;+forward;waitPH(60);liftprimerfast(back, forward);waitPH(30); from
	          the save's spot. The token releases forward (its <opposite>) in its own tick, so back brakes the walk: forward
	          leaves mstate_wishful on the record back enters it, then one release line and back released (before: forward
	          and back cancelled and the token waited without a line). The floor of the save's spot keeps a residual of
	          5.094e-09 m/s after the slow release (0.2230 m/s), so the window gate ends it with its stop
	          "liftprimer: no lift window 60 ticks after the key release (vh=5.094e-09)", never a wait without an end. The
	          jump of the same technique on a floor that decays: elev_opt's stage brakeheld.
	watchsolid (polish P3) the playtest's b1z_cap146: turnlost's script with a zone at y 7 before the turn, which the lift
	          never reaches: the solid at y 6 throws the actor (airborne 0) and the watch names the end "touched a solid"
	          (before: "direction change", playtest I5): one 'lift: ended (touched a solid)' line, no 'direction change'
	fastmotion (polish P8) the liftprimerfast 60-tick motion stop: +crouch;+moveleft;waitPH(60);
	          liftprimerfast(back+moveleft, moveleft);waitPH(30);. The opposite moveleft is part of <key>, so it stays held
	          and the body moves back-left, along <opposite>: the motion test fails on the ground for 60 ticks and the
	          script stops with "liftprimerfast: the motion does not point along back+moveleft against moveleft", no release
	          line. (The playtest's P3b, +forward;+moveleft with (back, forward), now releases forward and passes the test.)

The stages to run: TAS_SARC_OPT_STAGES, a comma-separated list (default: DEFAULT_STAGES, every stage but barmain).
barmain runs only when named: the Bar replay is not deterministic run to run on the game copy of 2026-12-04, also with
the d1c0ebe1 binaries that recorded its baseline (fix round 1 of Task 4: that build diverged at record 3261, the builds
after it at 1856, 2207 and 3167; at each point the actor's velocity drops in one step at an unchanged position, a
collision the baseline did not have; the next run of the build with the watch matched the baseline bit for bit). Its
hash assertion stands as it is; a run that names barmain shows the state.
The script is checked against the baseline's md5 first: a changed script is its own failure, and the game is not
started for it.
"""
import hashlib
import math
import os
import re

try:
	from tools import tas_lift_fit
except ImportError:
	import tas_lift_fit

NAME = "sarc_opt"
ORDER = 310

GAME_TIMEOUT_S = 420
SARC_SAVE = "tas_sarcmain"
SARC_LEVEL = "l12u_sarcofag"
BAR_SAVE = "tas_barstrafed"
BAR_LEVEL = "l05_bar"
BARMAIN = "C:/Documents/Stalker-SHOC/tas_scripts/barmain.ltx"
BARMAIN_RECORDS = 5144
BARMAIN_HASH = "A05BA880"
BARMAIN_MD5 = "c5b0243b322fe4b4dca0809b3708d33e"		# the script the baseline replayed (Task 0)
CRLF = "\r\n"

# verified_env "1 1 0.0001 0.0001 nofrontback": lockstep 1, early autostart 1, kick and band margins, nofrontback.
ENV = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "1",
	"tas_replayer_level_scripts_early": "1",
	"tas_replayer_saveloaded_default": "0",
	"tas_lockstep": "1",
	"tas_lockstep_auto": "1",
	"tas_lockstep_realtime": "0",
	"tas_strafebot": "0",
	"tas_strafebot_side": "0",
	"tas_strafebot_kick_margin": "0.0001",
	"tas_strafebot_band_margin": "0.0001",
	"tas_strafebot_nofrontback": "1",
	"tas_strafebot_log": "1",
	"tas_strafebot_debug": "1",
}

PAIR_F = "-forward;waitPH(1);+forward;waitPH(1);"
# The user's sarcmain of 2026-12-03 (CRLF, a snapshot):
# its liftbounce line lacks the ';', so the zone after it never runs as a wait (recon R2).
SARCMAIN = CRLF.join([
	"\t\t[script_stats]",
	"script_type = level",
	"level_name = l12u_sarcofag",
	"start_zone = zone(-28.598433, 0.2327652, 46.637505 | 0.1, 0.1, 0.1, 0, 0)",
	"save_name = tas_sarcmain",
	"",
	"[script_event]",
	"tas_strafebot 1;+forward; yaw(147.957);",
	"zone(-28.328, 1.251, 46.618 | 1, 1.5, 0, -158, 0);",
	"+jump;airborne();-jump;+moveright;ground();-moveright; yaw(-173.604);-forward;+back;timeaccel;",
	"zone(-27.865, 1.63, 42.439 | 1, 1.5, 0, -12.5, 0);",
	"liftprimer(back, forward, lead=0);",
	"",
	"liftbounce(forward, 74, 0.0001, 0.0001, ceiling=1.3239)",
	"zone(-27.841, 36.09, 42.769 | 1, 0, 1, 0, 0);",
] + [PAIR_F] * 81 + [
	"",
	"zone(-27.841, 55.13, 42.769 | 1, 0, 1, 0, 0); tas_strafebot_side 2; yaw(6.74);",
	"",
	"liftexit();tas_strafebot_rearm;timedeccel;",
	"+moveleft;waitPH(200);-moveleft;",
	"",
	"[editor]",
	"version = 1",
	"start_hash = 0CB9A67E",
	"verified_hash = ",
	"verified_ticks = ",
	"verified_finish = ",
	"verified_env = ",
	"verified_pace = ",
	"verified_script = ",
	"verified_save = ",
	"",
])

BOUNCE_LINE = "liftbounce(forward, 74, 0.0001, 0.0001, ceiling=1.3239)" + CRLF


def sarcmain_fixed():
	"""sarcmain with the ';' after its liftbounce (recon R2b)."""
	assert SARCMAIN.count(BOUNCE_LINE) == 1
	return SARCMAIN.replace(BOUNCE_LINE, "liftbounce(forward, 74, 0.0001, 0.0001, ceiling=1.3239);" + CRLF)


def chain(tail):
	"""The fixed sarcmain up to its primer, then tail (pt_sarc._chain)."""
	text = sarcmain_fixed()
	return text[:text.index("liftbounce(forward, 74")] + tail + CRLF


C2_TAIL = CRLF.join([
	"liftbounce(forward, 74, 0.0001, 0.0001, ceiling=1.3239);",
	"liftaccel(forward, 12);",
	"zone(-27.841, 15, 42.769 | 1, 0, 1, 0, 0);",
	"liftaccel(forward, 25);",
	"liftbounce(forward, 5, 0, 0);",
	"liftaccel(forward, 35);",
	"liftexit();-forward;waitPH(30);",
])
KEYCHECK_TAIL = "liftaccel(back, 20);" + CRLF + "liftexit();-forward;waitPH(30);"
PRIMER_LINE = "liftprimer(back, forward, lead=0);" + CRLF
FAST_TAIL = "waitPH(20);-forward;waitPH(30);"
FAST_JUMP_RECORD = 120		# probe 4.1: the first allowed jump is the physics step of tick 121, trace record 120
FAST_LINE = re.compile(r"^\[tas_replayer\] liftprimerfast release vh=(\S+) lockout=(-?\d+) predicted window=(-?\d+)\s*$")
BACK_BIT, JUMP_BIT = 2, 128


def fast_script():
	"""The fixed sarcmain up to its primer, liftprimerfast(back, forward) in the primer's place, then FAST_TAIL."""
	text = sarcmain_fixed()
	assert text.count(PRIMER_LINE) == 1
	return text[:text.index(PRIMER_LINE)] + "liftprimerfast(back, forward);" + CRLF + FAST_TAIL + CRLF

# Task 7: liftturn on the R2 column. The turn runs at the probe's zone y 5 (B); the exit zone's
# yaw(6.74) is dropped (liftturn writes the camera); the 81 hand pairs above y 36.09 become one liftbounce of the key the
# turn ends on, with 81 iterations: one released tick each, as the pairs (80 exits two ticks early with one release less,
# record 813 s 30.2958).
TURN_ZONE = "zone(-27.841, 5, 42.769 | 1, 0, 1, 0, 0);"


def turn_script(turn, end_key, zone=TURN_ZONE):
	"""zone None: the turn runs directly after the liftbounce (Task 10 fix 1, stage turnbounce)."""
	return chain(CRLF.join([
		"liftbounce(forward, 74, 0.0001, 0.0001, ceiling=1.3239);",
		"%s %s;" % (zone, turn) if zone else "%s;" % turn,
		"zone(-27.841, 36.09, 42.769 | 1, 0, 1, 0, 0);",
		"liftbounce(%s, 81, 0, 0);" % end_key,
		"zone(-27.841, 55.13, 42.769 | 1, 0, 1, 0, 0); tas_strafebot_side 2;",
		"liftexit();tas_strafebot_rearm;timedeccel;",
		"+moveleft;waitPH(200);-moveleft;",
	]))


TURN_DONE = re.compile(r"^\[tas_replayer\] liftturn done after (\d+) ticks, holding (\S+)\s*$")
TURN_EXIT_RECORD = 815		# R2's first motion after the stand-up (probe 3.3)
TURN_EXIT_S = "30.4920"
TURNBAD_STOP = "[tas_replayer] liftturn: key=forward does not point against the residual at yaw 6.396"
CROUCH_BIT = 16


def turn_exit(records):
	"""(first motion record after the liftexit stand-up, s = -vy of the record before the stand-up, its heading
	atan2(vx, vz) in degrees), or None: the stand-up is the first record after 150 that lost the crouch bit."""
	records = records or []
	drop = next((i for i in range(150, len(records)) if not records[i]["mstate"] & CROUCH_BIT
		and records[i - 1]["mstate"] & CROUCH_BIT), None)
	if drop is None:
		return None
	first = next((i for i in range(drop, len(records)) if math.hypot(records[i]["vel.x"], records[i]["vel.z"]) > 1e-6), None)
	if first is None:
		return None
	r = records[first]
	return first, -records[drop - 1]["vel.y"], math.degrees(math.atan2(r["vel.x"], r["vel.z"]))


def turn_checks(stage, lines, records, heading, key=None, ticks=None, exit_record=False):
	done = [m for m in (TURN_DONE.match(line) for line in lines) if m]
	one = done[0] if len(done) == 1 else None
	stops = [line for line in lines if line.startswith("[tas_replayer] script stopped by ")]
	ex = turn_exit(records)
	text = "record %d s %.4f heading %.2f" % ex if ex else "no exit"
	ok_done = one is not None and (key is None or one.group(2) == key) and (ticks is None or ticks[0] <= int(one.group(1)) <= ticks[1])
	checks = [
		(ok_done, "%s: one 'liftturn done' line%s%s (%s)" % (stage, " holding %s" % key if key else "",
			" after %d..%d ticks" % ticks if ticks else "", [m.group(0) for m in done])),
		(not stops, "%s: no stop (%s)" % (stage, stops or "none")),
		(ex is not None and abs(ex[2] - heading) <= 0.05, "%s: first exit heading %.2f (+-0.05) (%s)" % (stage, heading, text)),
	]
	if exit_record:
		checks.append((ex is not None and ex[0] == TURN_EXIT_RECORD and "%.4f" % ex[1] == TURN_EXIT_S,
			"%s: the exit at record %d with s %s, as R2 (%s)" % (stage, TURN_EXIT_RECORD, TURN_EXIT_S, text)))
	return checks


def check_turn180(lines, records):
	return turn_checks("turn180", lines, records, -128.60, key="back", ticks=(50, 56), exit_record=True)


def check_turnm60(lines, records):
	return turn_checks("turnm60", lines, records, 81.40)


def check_turn20(lines, records):
	return turn_checks("turn20", lines, records, 161.40, key="forward")


def turn_start(records, key):
	"""The record of the turn's first camera write: the first record after the first lift tick (held with key) whose camera
	yaw differs from the record before (the turn writes the camera in its own tick, and the record of a tick has it), or None."""
	records = records or []
	lift = tas_lift_fit.lift_ticks(records, key=key)
	if not lift:
		return None
	return next((i for i in range(lift[0] + 1, len(records)) if records[i]["yaw"] != records[i - 1]["yaw"]), None)


def check_turnbounce(lines, records):
	# Adjacency (as turnlazy's): liftbounce logs no line at its end, so the trace shows it. The bounce's last fall resolves
	# on the tick after a released step and presses forward again; the turn starts in that tick: the record of its first
	# write holds forward, and the record before it holds no movement key (the released step).
	t = turn_start(records, FWD_BIT)
	ok = t is not None and records[t - 1]["mstate_wishful"] & 15 == 0 and records[t]["mstate_wishful"] & FWD_BIT
	text = "turnbounce: the turn's first camera write on the tick after the bounce's last released step (record %s%s)" % (t,
		", keys before %d, at %d" % (records[t - 1]["mstate_wishful"] & 15, records[t]["mstate_wishful"] & 15) if t else "")
	return turn_checks("turnbounce", lines, records, 81.40) + [(bool(ok), text)]


# Task 10 fix 1: liftturn directly after a lazy stage (the editor proof's project without its waitPH(1)).
TURNLAZY_TAIL = CRLF.join([
	"liftprimerfast(back, forward);",
	"liftaccel(forward, lazyheight=4, cap=6);",
	"liftturn(126.396, key=forward);",
	"waitPH(5);liftexit();-forward;waitPH(30);",
])
LAZY_BUILT = "[tas_replayer] liftaccel built y="
TURN_PLAN = "[tas_replayer] liftturn plan "


def turnlazy_script():
	text = sarcmain_fixed()
	assert text.count(PRIMER_LINE) == 1
	return text[:text.index(PRIMER_LINE)] + TURNLAZY_TAIL + CRLF


def check_turnlazy(lines):
	built = [i for i, line in enumerate(lines) if line.startswith(LAZY_BUILT)]
	plans = [i for i, line in enumerate(lines) if line.startswith(TURN_PLAN)]
	done = [m for m in (TURN_DONE.match(line) for line in lines) if m]
	stops = [line for line in lines if line.startswith("[tas_replayer] script stopped by ")]
	between = [line for line in lines[built[0] + 1:plans[0]] if line.startswith(PREFIX)] if (len(built) == 1 and len(plans) == 1
		and built[0] < plans[0]) else None
	return [
		(between == [], "turnlazy: one 'liftaccel built' line, then the 'liftturn plan' line with no replayer line between (%s)"
			% ([lines[i] for i in built + plans] if between is None else between or "none between")),
		(len(done) == 1 and done[0].group(2) == "forward", "turnlazy: one 'liftturn done' line holding forward (%s)"
			% [m.group(0) for m in done]),
		(not stops, "turnlazy: no stop (%s)" % (stops or "none")),
		(any(line.startswith(STANDING) for line in lines), "turnlazy: '%s' logged" % STANDING),
		("[tas_replayer] script finished" in lines, "turnlazy: the script finished"),
	]


def check_turnbad(lines):
	return [
		(TURNBAD_STOP in lines, "turnbad: '%s' logged" % TURNBAD_STOP),
		("[tas_replayer] script stopped by liftturn" in lines, "turnbad: the script stopped by liftturn"),
		(not any(line.startswith("[tas_replayer] liftturn plan") for line in lines), "turnbad: no liftturn plan"),
	]

# Final review I1: the playtest's P1d (final-runs/p1d_live/script.ltx).
TURN0_TAIL = CRLF.join([
	"liftprimer(back, forward);",
	"liftbounce(forward, 74, 0.0001, 0.0001, ceiling=1.3239);",
	"liftturn(90);",
	"liftturn(0);",
	"zone(-27.841, 36.09, 42.769 | 1, 0, 1, 0, 0);",
	"liftexit();-forward;-back;-moveleft;-moveright;timedeccel;waitPH(30);",
])
# Final review I2: the playtest's b1_cap146 (final-runs/b1_cap146_live/script.ltx).
TURNLOST_TAIL = CRLF.join([
	"liftprimer(back, forward);",
	"liftbounce(forward, 60, 0.0001, 0.0001, ceiling=1.3239);",
	"liftaccel(forward, lazyheight=30, floor=1.0, cap=14.6, ceiling=1.3239);",
	"liftturn(6.396, key=back);",
	"zone(-27.841, 36.09, 42.769 | 1, 0, 1, 0, 0);",
	"liftbounce(back, 81, 0, 0);",
	"zone(-27.841, 55.13, 42.769 | 1, 0, 1, 0, 0); tas_strafebot_side 1;",
	"liftexit();tas_strafebot_rearm;timedeccel;",
	"+moveleft;waitPH(200);-moveleft;",
])
WATCHSOLID_TAIL = TURNLOST_TAIL.replace("liftturn(6.396, key=back);", "zone(-27.841, 7, 42.769 | 1, 0, 1, 0, 0);" + CRLF
	+ "liftturn(6.396, key=back);")
TURN_PLAN_LINE = re.compile(r"^\[tas_replayer\] liftturn plan model=\S+ target=\S+ ticks=(-?\d+)\s*$")
TURNLOST_STOP = "[tas_replayer] liftturn: lift lost: touched a solid"


def tail_after_primer(tail):
	"""The fixed sarcmain up to its primer line, then tail (the primer line is part of tail)."""
	text = sarcmain_fixed()
	assert text.count(PRIMER_LINE) == 1
	return text[:text.index(PRIMER_LINE)] + tail + CRLF


def check_turn0(lines):
	plans = [m for m in (TURN_PLAN_LINE.match(line) for line in lines) if m]
	done = [m for m in (TURN_DONE.match(line) for line in lines) if m]
	stops = [line for line in lines if line.startswith("[tas_replayer] script stopped by ")]
	return [
		(len(plans) == 2 and all(int(m.group(1)) >= 0 for m in plans), "turn0: two liftturn plans with ticks >= 0 (%s)"
			% [m.group(0) for m in plans]),
		(len(done) == 2, "turn0: two 'liftturn done' lines (%s)" % [m.group(0) for m in done]),
		(not stops, "turn0: no stop (%s)" % (stops or "none")),
	]


def check_turnlost(lines):
	lost = [line for line in lines if line.startswith("[tas_replayer] liftturn: lift lost: ")]
	return [
		(TURNLOST_STOP in lines, "turnlost: '%s' logged (%s)" % (TURNLOST_STOP, lost or "no lift lost line")),
		("[tas_replayer] script stopped by liftturn" in lines, "turnlost: the script stopped by liftturn"),
		(not any(TURN_DONE.match(line) for line in lines), "turnlost: no 'liftturn done' line"),
	]


# Polish P1/P8: scripts of their own from the save's spot (the playtest's p3 form: the stats, then one event line).
FAST_P3_EVENT = "+crouch;+forward;waitPH(60);liftprimerfast(back, forward);waitPH(30);"
FAST_MOTION_EVENT = "+crouch;+moveleft;waitPH(60);liftprimerfast(back+moveleft, moveleft);waitPH(30);"
FAST_MOTION_STOP = "[tas_replayer] liftprimerfast: the motion does not point along back+moveleft against moveleft"
FAST_P3_GATE = "[tas_replayer] liftprimer: no lift window 60 ticks after the key release (vh=5.094e-09)"
FWD_BIT = 1
FAST_MOTION_RECORDS = (59,)		# the playtest's P3b: the cell on record 60, the stop in tick 119, 119 records


def event_script(event):
	"""sarcmain's stats section, then event as the whole [script_event] (no [editor] section)."""
	head = SARCMAIN[:SARCMAIN.index("[script_event]")] + "[script_event]" + CRLF
	return head + event + CRLF


def check_fastp3(lines, records):
	records = records or []
	gain = lambda field, bit: next((i for i in range(1, len(records)) if records[i][field] & bit and not records[i - 1][field] & bit), None)
	lose = lambda field, bit: next((i for i in range(1, len(records)) if not records[i][field] & bit and records[i - 1][field] & bit), None)
	back_on, fwd_off = gain("mstate_wishful", BACK_BIT), lose("mstate_wishful", FWD_BIT)
	back_off = lose("mstate_wishful", BACK_BIT)
	found = [m for m in (FAST_LINE.match(line) for line in lines) if m]
	stops = [line for line in lines if line.startswith("[tas_replayer] script stopped by ")]
	return [
		(back_on is not None and fwd_off == back_on, "fastp3: forward leaves mstate_wishful on the record back enters it (back %s, "
			"forward %s)" % (back_on, fwd_off)),
		(len(found) == 1, "fastp3: one release line (%s)" % [m.group(0) for m in found]),
		(back_on is not None and back_off is not None and back_off > back_on, "fastp3: back released after it braked (record %s)"
			% back_off),
		(FAST_P3_GATE in lines and stops == ["[tas_replayer] script stopped by liftprimer"],
			"fastp3: the window gate's stop '%s' (%s)" % (FAST_P3_GATE, stops or "no stop")),
	]


def check_fastmotion(lines, records):
	records = records or []
	found = [line for line in lines if FAST_LINE.match(line)]
	gain = next((i for i in range(1, len(records)) if records[i]["mstate_wishful"] & BACK_BIT
		and not records[i - 1]["mstate_wishful"] & BACK_BIT), None)
	return [
		(FAST_MOTION_STOP in lines, "fastmotion: '%s' logged" % FAST_MOTION_STOP),
		("[tas_replayer] script stopped by liftprimerfast" in lines, "fastmotion: the script stopped by liftprimerfast"),
		(not found, "fastmotion: no release line (%s)" % (found or "none")),
		(gain is not None and len(records) - gain in FAST_MOTION_RECORDS, "fastmotion: the trace ends %s records after the token's "
			"record (token record %s, %d records)" % ("/".join(str(n) for n in FAST_MOTION_RECORDS), gain, len(records))),
	]


def check_watchsolid(lines):
	ended = [line for line in lines if line.startswith("[tas_replayer] lift: ended (")]
	return [
		(len(ended) == 1 and ended[0].startswith("[tas_replayer] lift: ended (touched a solid) at y="),
			"watchsolid: one 'lift: ended (touched a solid)' line (%s)" % (ended or "none")),
		(not any("(direction change)" in line for line in ended), "watchsolid: no 'direction change' end"),
	]


PREFIX = "[tas_replayer] "
DIED = "[tas_replayer] lift: the actor died at y="
STOPPED_BY_LIFT = "[tas_replayer] script stopped by lift"
NOT_JUMPING = "lift lost: not jumping"
ENDED = "[tas_replayer] lift: ended ("
STANDING = "[tas_replayer] liftexit: standing"
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=\S+ status=\S+ horizon=(\S+) horizon_tick=(-?\d+) reason=(.*) unvouched_from=")
EDEATH_REASON = "lift: the actor died"
KEYCHECK_STOP = "[tas_replayer] liftaccel: back does not point against the residual (the lift holds with forward)"


def read_text(path):
	with open(path, "r", encoding="latin-1", newline="") as f:
		return f.read()


def contact_lines(lines, speed):
	return [line for line in lines if line.startswith("[tas_replayer] lift contact: s=%s " % speed)]


def check_death(lines):
	contacts = contact_lines(lines, "15.5819")
	return [
		(len(contacts) > 0, "death: %d 'lift contact: s=15.5819' lines" % len(contacts)),
		(any(line.startswith(DIED) for line in lines), "death: '%s...' logged" % DIED),
		(STOPPED_BY_LIFT in lines, "death: '%s' logged" % STOPPED_BY_LIFT),
		(not any(NOT_JUMPING in line for line in lines), "death: no '%s' line" % NOT_JUMPING),
	]


def check_r2watch(lines):
	contacts = contact_lines(lines, "14.6009")
	standing = [i for i, line in enumerate(lines) if line.startswith(STANDING)]
	ended = [i for i, line in enumerate(lines) if line.startswith(ENDED)]
	after_exit = bool(standing) and all(i > standing[0] for i in ended)
	return [
		(len(contacts) > 0, "r2watch: %d 'lift contact: s=14.6009' lines" % len(contacts)),
		(bool(standing), "r2watch: '%s' logged" % STANDING),
		(not ended or after_exit, "r2watch: %d 'lift: ended (' lines, all after the liftexit line" % len(ended)),
		(not any(line.startswith(DIED) for line in lines), "r2watch: no death in the shaft"),
	]


def check_keycheck(lines):
	return [
		(KEYCHECK_STOP in lines, "keycheck: '%s' logged" % KEYCHECK_STOP),
		("[tas_replayer] script stopped by liftaccel" in lines, "keycheck: the script stopped by liftaccel"),
		(not any(line.startswith("[tas_replayer] liftaccel plan") for line in lines), "keycheck: no liftaccel plan"),
	]


def check_edeath(lines):
	paths = [m for m in (PATH_LINE.match(line) for line in lines) if m]
	last = paths[-1] if paths else None
	text = "horizon=%s horizon_tick=%s reason=%s" % (last.group(2), last.group(3), last.group(4)) if last else "no path line"
	return [
		(last is not None and last.group(2) == "stall" and last.group(4) == EDEATH_REASON,
			"edeath: the prediction ends as a stall named '%s' (%s)" % (EDEATH_REASON, text)),
		(not any(line.startswith(PREFIX + "lift") for line in lines), "edeath: no replayer lift line inside the editor session"),
	]


def check_barmain(lines):
	stopped = "[tas_trace] stopped sarc_barmain: %d records, hash %s" % (BARMAIN_RECORDS, BARMAIN_HASH)
	found = [line for line in lines if line.startswith("[tas_trace] stopped sarc_barmain:")]
	lifts = [line for line in lines if line.startswith("[tas_replayer] lift")]
	return [
		(stopped in lines, "barmain: trace equals the baseline (%s)" % (found[0] if found else "no trace line")),
		(not lifts, "barmain: no '[tas_replayer] lift' line (%s)" % (lifts[0] if lifts else "none")),
	]


def fast_jump(records):
	"""The record of the primer's jump step: after the first loss of back in mstate_wishful (the primer's release), the
	first record whose mstate gains the jump bit (the step that jumps: its vel.y is the take-off speed; mstate_wishful
	has the bit one record earlier, the tick the jump pulse is pressed); None when missing."""
	def edge(i, field, bit, on):
		have, had = records[i][field] & bit, records[i - 1][field] & bit
		return bool(have and not had) if on else bool(had and not have)
	records = records or []
	release = next((i for i in range(1, len(records)) if edge(i, "mstate_wishful", BACK_BIT, False)), None)
	if release is None:
		return None
	return next((i for i in range(release + 1, len(records)) if edge(i, "mstate", JUMP_BIT, True)), None)


def check_fast(lines, records):
	found = [m for m in (FAST_LINE.match(line) for line in lines) if m]
	one = found[0] if len(found) == 1 else None
	jump = fast_jump(records)
	stops = [line for line in lines if line.startswith("[tas_replayer] script stopped by ")]
	return [
		(one is not None and int(one.group(2)) <= 16 and int(one.group(3)) == 13,
			"fast: one release line with lockout <= 16 and predicted window 13 (%s)" % [m.group(0) for m in found]),
		(jump == FAST_JUMP_RECORD, "fast: the primer's jump on trace record %d (record %s)" % (FAST_JUMP_RECORD, jump)),
		(not stops and "[tas_replayer] script finished" in lines, "fast: no stop, the script finished (%s)" % (stops or "no stop")),
	]


WAIT_STOP = lambda frames: ["@wait_script_start", "@wait_frames %d" % frames, "tas_replayer_stop", "@wait_frames 5"]
WAIT_END = ["@wait_script_start", "@wait_script", "@wait_frames 5", "tas_replayer_stop", "@wait_frames 5"]


def editor_lines(stage):
	"""The editor opens the stage's script from the menu, predicts it and dumps the path line."""
	return ["tas_editor_open tas_test_sarc_%s" % stage, "@wait editor edit", "tas_editor_dump", "tas_editor_close discard", "@wait_menu"]

STAGES = {
	"death": {"script": lambda: chain(C2_TAIL), "save": SARC_SAVE, "level": SARC_LEVEL, "wait": WAIT_STOP(1300),
		"check": check_death},
	"r2watch": {"script": sarcmain_fixed, "save": SARC_SAVE, "level": SARC_LEVEL, "wait": WAIT_STOP(1400),
		"check": check_r2watch},
	"keycheck": {"script": lambda: chain(KEYCHECK_TAIL), "save": SARC_SAVE, "level": SARC_LEVEL, "wait": WAIT_STOP(400),
		"check": check_keycheck},
	"edeath": {"script": lambda: chain(C2_TAIL), "save": SARC_SAVE, "level": SARC_LEVEL, "editor": True, "check": check_edeath},
	"barmain": {"script": lambda: read_text(BARMAIN), "save": BAR_SAVE, "level": BAR_LEVEL, "wait": WAIT_END,
		"check": check_barmain},
	"fast": {"script": fast_script, "save": SARC_SAVE, "level": SARC_LEVEL, "wait": WAIT_END, "check": check_fast, "records": True},
	# The actor may die at the landing after the exit (R2 at 949): the turn stages stop the replay after the exit.
	"turn180": {"script": lambda: turn_script("liftturn(6.396, key=back)", "back"), "save": SARC_SAVE, "level": SARC_LEVEL,
		"wait": WAIT_STOP(1100), "check": check_turn180, "records": True},
	"turnm60": {"script": lambda: turn_script("liftturn(126.396)", "forward"), "save": SARC_SAVE, "level": SARC_LEVEL,
		"wait": WAIT_STOP(1100), "check": check_turnm60, "records": True},
	"turn20": {"script": lambda: turn_script("liftturn(-153.604, key=forward)", "forward"), "save": SARC_SAVE, "level": SARC_LEVEL,
		"wait": WAIT_STOP(1100), "check": check_turn20, "records": True},
	"turnbad": {"script": lambda: turn_script("liftturn(6.396, key=forward)", "forward"), "save": SARC_SAVE, "level": SARC_LEVEL,
		"wait": WAIT_STOP(500), "check": check_turnbad},
	"turnlazy": {"script": turnlazy_script, "save": SARC_SAVE, "level": SARC_LEVEL, "wait": WAIT_END, "check": check_turnlazy},
	"turnbounce": {"script": lambda: turn_script("liftturn(126.396)", "forward", zone=None), "save": SARC_SAVE,
		"level": SARC_LEVEL, "wait": WAIT_STOP(1100), "check": check_turnbounce, "records": True},
	"turn0": {"script": lambda: tail_after_primer(TURN0_TAIL), "save": SARC_SAVE, "level": SARC_LEVEL, "wait": WAIT_STOP(700),
		"check": check_turn0},
	"turnlost": {"script": lambda: tail_after_primer(TURNLOST_TAIL), "save": SARC_SAVE, "level": SARC_LEVEL,
		"wait": WAIT_STOP(700), "check": check_turnlost},
	"watchsolid": {"script": lambda: tail_after_primer(WATCHSOLID_TAIL), "save": SARC_SAVE, "level": SARC_LEVEL,
		"wait": WAIT_STOP(700), "check": check_watchsolid},
	"fastp3": {"script": lambda: event_script(FAST_P3_EVENT), "save": SARC_SAVE, "level": SARC_LEVEL, "wait": WAIT_END,
		"check": check_fastp3, "records": True},
	"fastmotion": {"script": lambda: event_script(FAST_MOTION_EVENT), "save": SARC_SAVE, "level": SARC_LEVEL, "wait": WAIT_END,
		"check": check_fastmotion, "records": True},
}
STAGE_ORDER = ("death", "r2watch", "keycheck", "edeath", "barmain", "fast", "turn180", "turnm60", "turn20", "turnbad", "turnlazy",
	"turnbounce", "turn0", "turnlost", "watchsolid", "fastp3", "fastmotion")
DEFAULT_STAGES = ("death", "r2watch", "keycheck", "edeath", "fast", "turn180", "turnm60", "turn20", "turnbad", "turnlazy",
	"turnbounce", "turn0", "turnlost", "watchsolid", "fastp3", "fastmotion")


def selected_stages():
	text = os.environ.get("TAS_SARC_OPT_STAGES", "").strip()
	if not text:
		return list(DEFAULT_STAGES)
	names = [name.strip() for name in text.split(",") if name.strip()]
	unknown = [name for name in names if name not in STAGES]
	if unknown:
		raise ValueError("TAS_SARC_OPT_STAGES: no stage %s (stages: %s)" % (", ".join(unknown), ", ".join(STAGE_ORDER)))
	return names


def script_path(h, stage):
	return os.path.join(h.APPDATA, "tas_scripts", "tas_test_sarc_%s.ltx" % stage)


def barmain_changed():
	"""A text when the user's barmain is no longer the script of the baseline, else None."""
	if not os.path.isfile(BARMAIN):
		return "no file %s" % BARMAIN
	with open(BARMAIN, "rb") as f:
		md5 = hashlib.md5(f.read()).hexdigest()
	return None if md5 == BARMAIN_MD5 else "md5 %s, the baseline replayed %s" % (md5, BARMAIN_MD5)


def run_stage(h, stage):
	spec = STAGES[stage]
	if stage == "barmain":
		changed = barmain_changed()
		if changed:
			return [(False, "barmain: the script is the baseline's (%s)" % changed)]
	# Exactly one active level script of the level: the scripts of the stages before are taken away.
	for other in STAGES:
		if other != stage:
			h.remove_file(script_path(h, other))
	h.install_user_save(spec["save"], spec["save"])
	h.install_appdata_script("tas_test_sarc_%s.ltx" % stage, spec["script"]())
	h.hide_level_scripts(spec["level"])
	trace = "sarc_" + stage
	if spec.get("editor"):
		# The editor's side files of the script (its path cache, a recovery copy) go with the script at clean-up.
		target = script_path(h, stage)
		for path in (target + ".tmp", target + ".autosave", target + ".autosave.found", target + ".path", target + ".path.tmp",
				target + ".path.old"):
			if path not in h._added_files:
				h._added_files.append(path)
		body = editor_lines(stage)
	else:
		body = ["tas_trace " + trace, "start server(%s/single/alife/load) client(localhost)" % spec["save"]] + spec["wait"]
	lines = ["@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu", "@log sarc_opt run %s" % stage] + body + [
		"@log sarc_opt end %s" % stage, "@flush", "quit", ""]
	test = "sarc_opt_%s" % stage
	h.install_test(test, "\n".join(lines))
	h.write_config(dict(ENV), test)
	h.keep_trace(trace, "stale")
	result = h.run_game(GAME_TIMEOUT_S)
	kept = h.keep_trace(trace, test)
	problem = h.run_problem(result)
	checks = [(not problem and result.driver_finished(), "%s: run complete (%s)" % (stage, problem or "ok"))]
	if spec.get("records"):
		records = tas_lift_fit.load(kept) if os.path.isfile(kept) else None
		return checks + spec["check"](result.log_lines, records)
	return checks + spec["check"](result.log_lines)


def run(h, options):
	checks = []
	for stage in selected_stages():
		checks += run_stage(h, stage)
	return checks
