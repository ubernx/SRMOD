"""The speedrun timer and a hard reload by hand (plan 2026-11-26-timer-hand-hardreload, section 5 and ruling T2).

A hard reload by hand: a quicksave made before the actor's first update (the "dead window" W that starts at the first
level frame F1 or at a same-level quickload), then a quickload of that save within B = 1000 ms of game clock. The timer
discounts it: IGT goes back to its value at the reset point ("hand_reload confirm"), RTA is untouched.

One game start per run, each run a test file of this module (the texts are ported from the stage-1 drivers tmr_play.py,
win_play.py and the baseline driver tb_play.py: the same pulses and the same dump cells). Every run sets srm_timer_log 1
and dumps the timer ("srm_timer_dump <tag>") on the frames that matter. The saves a run writes are probed with
tools/sav_probe.py (the restrictors with an empty logic header are the dead signature) and removed afterwards; the user's
own saves are only read (install_user_save) and a private <user>_quicksave / <user>_autosave from earlier is moved aside
for the whole scenario and put back.

Runs (SRM_HR_RUNS: comma separated run names or group names, default "table"; "all" runs every run; groups: table, all,
controls, hand, armed, lockstep, hard, negative, editor):
	m0 m0off        full load, no pause (replayer on / off): F1 costs 0 IGT, no hand_reload line
	m1              plain quicksave + quickload
	m2a-m2d b2a-b2c b4a-b4c   a quicksave at least one unpaused frame after the unpause: not a dead save (0 empty headers)
	m3 b3 con       still-paused form: quicksave and quickload while paused (con: named save and console save/load)
	m4 aq qhl qhlc  quickhardload: typed, after timer_reset, as a script token in lockstep, typed with the replayer on
	h0 h3 h8 h10 h30   timed form, run going: pause on F1, unpause+quicksave in one input frame, load n frames later
	                   (b0..b30 of the stage-1 report; b5a = h0, b5b = h8)
	h1f             the same with the quickload in the same input frame
	a0 a3 a10 a30 a1f  as h0.. but the run is armed (timer_reset in the level, then a full load): begin at the unpause
	cp c0 c5 c20 c1f   lockstep: the same chain as script tokens under the replayer
	q2              same-level dead window: save, same-level load, pause on the spawn frame, save, load
	bl              level-change entry, run going: hand reload on the Garbage after the exit from the Bar
	ex              dead save, then 1.5 s live, then the load: expire line, no confirm
	ol              dead save, then a load of another save: cancel other_load
	sq              dead save, then a live save of the same name, then the load: cancel save_after_close
	ed              editor session that saves while paused (live_paused_end's qsave project): no hand_reload line

Asserts (a), (b) and (c) of the plan hold in every run; the other checks pin the table of plan section 5:
(a) a confirm line if and only if the loaded save has the dead signature and the load came within B, scoped by the skip
    event (a dead save whose load applies nothing logs "skip"), the cancel and the expire lines; a quickhardload's own
    load is exempt (its glue cancels the span: no confirm by design). Every confirm carries live_ms <= B, every expire
    live_ms > B.
(b) igt_us == igt_raw_us on every dump before a confirm (exact); after it igt_raw_us - igt_us is the sum of the removed
    amounts (removed_wall_us + 1000 * removed_tick_ms of the confirm lines since the last begin), within SRM_HR_TOL_US
    (default 2) plus the rounding bound of the two clocks: igt and igt_raw are separate 24-bit x87 sums of different
    magnitude, so each frame after the last confirm may round each by half an ulp. Bound = (dump frame - confirm frame)
    * (ulp24(igt_raw) + ulp24(igt)) / 2, ulp24(x) = 2^(floor(log2(x in seconds)) - 23) (about 0.3 ms at 900 frames;
    a lost frame is 3 ms or more). (c), (d) and (e) keep the flat SRM_HR_TOL_US.
(c) rta_us never decreases (a begin line or a dump tagged reset restarts it) and across the frame of a confirm it grows by
    the wall_us of the load_gap line that follows.
(d) a confirm puts IGT back to its base: the igt_us of the nearest open line before it, or 0 when a begin line lies between
    (the run began inside the span). (e) IGT at the load gap is the confirm's. map_us >= 0 on every dump.
Run-specific: the confirm count of the table, required and forbidden hand_reload lines, bl: the split line of the level
change precedes the open line of the Garbage's F1, m0: IGT 0 on the first three level frames, quickhardload runs end with
"* quickhardload: done".

The log lines it reads (SpeedrunTimer.cpp), integers except tag, level, why, name and the *_hud fields:
	[srm_timer] dump tag=<tag> frame=<n> ... rta_us=<n> igt_us=<n> map_us=<n> ... igt_raw_us=<n>
	[srm_timer] begin frame=<n> tick=<n> igt_paused=<0|1> why=<...>
	[srm_timer] load_gap frame=<n> tick=<n> lockstep=<0|1> running=<0|1> gate=<0|1> wall_us=<n>
	[srm_timer] split frame=<n> tick=<n> n=<count> igt_us=<n>
	[srm_timer] hand_reload <open|dead_save|close|expire|cancel|confirm|skip> why=<why|-> frame=<n> tick=<n> igt_us=<n>
		[name=<save>] [live_ms=<n>] [removed_wall_us=<n> removed_tick_ms=<n>]
The checks are a function of the log lines and the save probes (analyse()), so the numbers can be re-checked on a log
copy: python tools/tas_scenarios/srm_timer_handreload.py <run> <log> [<empty-count of the loaded save>].
"""
import os
import math
import re
import shutil
import sys
import tempfile

NAME = "srm_timer_handreload"
ORDER = 25

PREFIX = "[srm_timer] "
KINDS = ("dump", "begin", "load_gap", "split")
TEXT_FIELDS = frozenset(("tag", "level", "why", "name", "igt_hud", "map_hud", "rta_hud", "ref1_hud"))
LOADED = re.compile(r"^\* Game (\S+) is successfully loaded from file")
SAVED = re.compile(r"^\* Game (\S+) is successfully saved to file")
HARD_LOADING = "* quickhardload: loading '"
HARD_DONE = "* quickhardload: done"

BOUND_MS = 1000					# SRM_HAND_RELOAD_LIVE_MS (P1)
TOL_US = int(os.environ.get("SRM_HR_TOL_US", "2") or "2")
TIMEOUT_S = int(os.environ.get("SRM_HR_TIMEOUT", "300") or "300")
DEFAULT_RUNS = "table"
RUN_PREFIX = "tas_hr_"				# the saves a run writes (removed after the run)
SAVE = "tas_test_hr"				# the user's radarraw (the Radar level, 86 empty restrictor headers when dead)
BAR_SAVE = "tas_test_lcbar"			# tasdev_bar_south: the level-change entry run
CHANGER_POINT = "349.80 7.00 -161.45"		# inside exit_to_garbage_01 (start_in_changer.py POINT)
USER = os.environ.get("USERNAME", "player")
QUICK = "%s_quicksave" % USER

LOADR = "start server(%s/single/alife/load) client(localhost)" % SAVE
LOADBAR = "start server(%s/single/alife/load) client(localhost)" % BAR_SAVE
HEAD = ["@timeout 200", "@wait_menu"]
TAIL = ["@wait_frames 30", "srm_timer_dump end", "@flush", "quit", ""]

# Console values of the runs (a scenario's overrides win over the harness's pinned values).
# tas_lockstep_auto 0 outside the lockstep runs, as in the stage-1 drivers: with the pinned value 1 a replayer pulse
# typed during the load turns lockstep on for F1, which then credits one 10 ms tick instead of its wall stretch.
OV_PLAIN = {"srm_timer_log": "1", "tas_lockstep_auto": "0"}
OV_REPLAYER = {"srm_timer_log": "1", "tas_replayer": "1", "tas_replayer_saveloaded_default": "0", "tas_lockstep_auto": "0"}
OV_LOCK = {"srm_timer_log": "1", "tas_replayer": "1", "tas_replayer_saveloaded_default": "0"}	# lockstep auto (pinned 1)
OV_BAR = {"srm_timer_log": "1", "tas_lockstep_auto": "0", "tas_replayer_level_scripts": "0",
	"tas_replayer_saveloaded_default": "0"}
OV_EDITOR = {"srm_timer_log": "1", "tas_replayer": "1", "tas_replayer_level_scripts": "0",
	"tas_replayer_saveloaded_default": "0", "tas_replayer_level_scripts_early": "0", "tas_lockstep": "0",
	"tas_strafebot": "0", "tas_editor_verify_pace": "fast"}


# ---------------------------------------------------------------------------------------------
# The texts of the runs (tests/<name>.txt for the engine's test driver).

def dumps(prefix, n):
	return ["srm_timer_dump %s%03d" % (prefix, i) for i in range(n)]


def tail_load():
	return dumps("r", 120) + ["@wait_level"] + dumps("w", 20) + ["@wait_ms 2000", "srm_timer_dump after2s"] + TAIL


# After a load, the replayer's pause pulse on the first level frame F1 and three paused dumps.
PAUSE_ON_F1 = ["@same_frame 2", "tas_replayer 1", "tas_replayer_exec pause;"] + dumps("p", 3)
PRE_RESET = ["@wait_level", "@wait_ms 2000", "timer_reset", "srm_timer_dump reset"] + dumps("z", 5)


def text_m0():
	return HEAD + [LOADR, "@log nopause"] + dumps("p", 40) + ["@actor", "@actor"] + dumps("x", 5) + TAIL


def text_m1():
	return HEAD + [LOADR, "@wait_level", "@wait_ms 3000"] + dumps("c", 5) + [
		"tas_replayer_exec quicksave;waitMS(300);quickload;"] + dumps("r", 150) + ["@wait_level"] + dumps("w", 20) + [
		"@wait_ms 2000", "srm_timer_dump after2s"] + TAIL


def text_m2(a, b, hold=40):
	# pause pulse on F1, paused frames (dumps), then unpause, wait a, quicksave, wait b, quickload.
	return HEAD + [LOADR, "tas_replayer_exec pause;"] + dumps("p", hold) + [
		"tas_replayer_exec pause;waitMS(%d);quicksave;waitMS(%d);quickload;" % (a, b)] + dumps("r", 120) + [
		"@wait_level"] + dumps("w", 20) + ["@wait_ms 2000", "srm_timer_dump after2s"] + TAIL


def text_b2(a, b):
	# replayer off except for the two pause pulses; the save and the load are the console commands the keys run.
	return HEAD + [LOADR] + PAUSE_ON_F1 + ["@actor", "tas_replayer 0"] + dumps("q", 20) + ["@actor", "@same_frame 2",
		"tas_replayer 1", "tas_replayer_exec pause;", "srm_timer_dump u0", "srm_timer_dump u1", "tas_replayer 0", "@actor"] + (
		["@wait_ms %d" % a] if a else []) + ["save"] + (["@wait_ms %d" % b] if b else []) + ["load " + QUICK] + tail_load()


def text_b4(k, m):
	# as b2, with a dump on every frame between the unpause, the save and the load.
	return HEAD + [LOADR] + PAUSE_ON_F1 + ["tas_replayer 0"] + dumps("q", 10) + ["@same_frame 2", "tas_replayer 1",
		"tas_replayer_exec pause;", "srm_timer_dump u0", "srm_timer_dump u1", "@same_frame 2", "tas_replayer 0",
		"srm_timer_dump u2"] + dumps("k", k) + ["@same_frame 2", "save", "srm_timer_dump s"] + dumps("m", m) + [
		"@same_frame 2", "srm_timer_dump l", "load " + QUICK] + tail_load()


def text_m3():
	# still paused: pause on F1, quicksave and quickload as script tokens while the game is paused.
	return HEAD + [LOADR, "tas_replayer_exec pause;"] + dumps("p", 40) + ["tas_replayer_exec quicksave;"] + dumps("q", 20) + [
		"tas_replayer_exec quickload;"] + dumps("r", 120) + ["@wait_level"] + dumps("w", 20) + [
		"@wait_ms 2000", "srm_timer_dump after2s"] + TAIL


def text_b3(save=None):
	# still paused: the console save and load while the game is paused (the Esc-menu path below the dialog).
	return HEAD + [LOADR] + PAUSE_ON_F1 + ["@actor", "tas_replayer 0"] + dumps("q", 20) + ["@actor",
		"save" + (" " + save if save else "")] + dumps("s", 10) + ["@actor", "load " + (save or QUICK)] + tail_load()


def text_m4():
	return HEAD + [LOADR, "@wait_level", "@wait_ms 2000", "save", "@wait_frames 30"] + dumps("c", 5) + [
		"quickhardload"] + dumps("r", 150) + ["@wait_level"] + dumps("w", 20) + ["@wait_ms 2000", "srm_timer_dump after2s"] + TAIL


def text_aq():
	return HEAD + [LOADR] + PRE_RESET + ["quickhardload " + SAVE] + dumps("r", 150) + ["@wait_level"] + dumps("w", 20) + [
		"@wait_ms 2000", "srm_timer_dump after2s"] + TAIL


def text_qhl():
	# quickhardload as a script token in a replayer program (replayer on, lockstep auto).
	return HEAD + [LOADR, "@wait_level", "@wait_ms 2000", "@actor"] + dumps("c", 5) + [
		'tas_replayer_exec "waitPH(20);srm_timer_dump s_before;quickhardload %s;srm_timer_dump s_after;waitPH(200);"' % SAVE] + \
		dumps("r", 200) + ["@wait_level"] + dumps("w", 20) + ["@wait_ms 2000", "srm_timer_dump after2s"] + TAIL


def text_qhlc():
	# quickhardload typed by the driver with the replayer on (lockstep auto: the load turns lockstep on).
	return HEAD + [LOADR, "@wait_level", "@wait_ms 2000", "@actor"] + dumps("c", 5) + ["quickhardload " + SAVE] + \
		dumps("r", 200) + ["@wait_level"] + dumps("w", 20) + ["@wait_ms 2000", "srm_timer_dump after2s"] + TAIL


def hand_head(reset):
	# reset: the run is reset in the level, then a full load (begin at the unpause); else the run begins at the menu load.
	return HEAD + ([LOADR] + PRE_RESET + ["@same_frame 2", "disconnect", LOADR] if reset else [LOADR])


def text_hand(m, reset):
	# pause pulse on F1, unpause and quicksave in one input frame (no wait between them), the load m frames later.
	return hand_head(reset) + PAUSE_ON_F1 + ["tas_replayer 0"] + dumps("q", 10) + ["@same_frame 2", "tas_replayer 1",
		"tas_replayer_exec pause;quicksave;"] + dumps("u", 3) + ["@same_frame 2", "tas_replayer 0", "srm_timer_dump u3"] + \
		dumps("m", m) + ["@same_frame 2", "srm_timer_dump l", "load " + QUICK] + tail_load()


def text_hand1f(reset):
	# unpause, quicksave and quickload pulses in one input frame, replayer off around them.
	return hand_head(reset) + PAUSE_ON_F1 + ["tas_replayer 0"] + dumps("q", 10) + ["@same_frame 2", "tas_replayer 1",
		"tas_replayer_exec pause;quicksave;quickload;"] + dumps("u", 3) + ["@same_frame 2", "tas_replayer 0",
		"srm_timer_dump u3"] + tail_load()


def text_lock(script):
	# replayer on from the config, lockstep auto: one script from the load on.
	return HEAD + [LOADR, 'tas_replayer_exec "%s"' % script] + dumps("p", 200) + ["@wait_level"] + dumps("w", 20) + [
		"@wait_ms 2000", "srm_timer_dump after2s"] + TAIL


def text_q2():
	# a live save, a same-level load of it, the pause on the spawn frame after it (a dead window of the load), a save, a load.
	return HEAD + [LOADR, "@wait_level", "@wait_ms 2000", "save tas_hr_base", "@wait_frames 10", "@actor",
		"srm_timer_dump pre", "@log LOADCMD", "load tas_hr_base", "@actor", "@same_frame 3", "tas_replayer 1",
		"tas_replayer_exec pause;", "srm_timer_dump x0", "@actor", "@actor"] + dumps("p", 40) + ["tas_replayer 0",
		"@actor", "@same_frame 2", "srm_timer_dump s", "save tas_hr_q2", "@actor", "@actor", "@same_frame 2",
		"srm_timer_dump l", "load tas_hr_q2"] + dumps("r", 120) + ["@wait_level", "@wait_ms 3000", "srm_timer_dump after3s",
		"save tas_hr_q2_after"] + TAIL


def text_bl():
	# The Bar save as tas_test_lcbar, menu load (the run begins), a replayer program owns the level, @move_to into
	# exit_to_garbage_01, the default answer Yes ends the program in the load frame of the Garbage; the line after
	# @wait_script runs there, so the pause pulse lands on the Garbage's F1; then the timed form (unpause+quicksave in one
	# input frame, load at once).
	return HEAD + [LOADBAR, "@wait_level", "@wait_ms 2000", "@actor", "srm_timer_dump bar0", "@log BL program",
		"@same_frame 2", "tas_replayer 1", 'tas_replayer_exec "waitPH(30000);"', "srm_timer_dump bar1", "@log BL move",
		"@move_to " + CHANGER_POINT, "@wait_script", "tas_replayer_exec pause;"] + dumps("p", 3) + ["tas_replayer 0"] + \
		dumps("q", 10) + ["@actor", "@same_frame 2", "tas_replayer 1", "tas_replayer_exec pause;quicksave;"] + \
		dumps("u", 3) + ["@same_frame 2", "tas_replayer 0", "srm_timer_dump u3", "@same_frame 2", "srm_timer_dump l",
		"load " + QUICK] + tail_load()


def hand_to_u3():
	# the timed form up to the dump after the unpause+quicksave frame (run going, full load, dead save).
	return hand_head(False) + PAUSE_ON_F1 + ["tas_replayer 0"] + dumps("q", 10) + ["@same_frame 2", "tas_replayer 1",
		"tas_replayer_exec pause;quicksave;"] + dumps("u", 3) + ["@same_frame 2", "tas_replayer 0", "srm_timer_dump u3"]


def text_ex():
	# the dead save, 1.5 s of live play (more than B), then the load of it.
	return hand_to_u3() + ["@wait_ms 1500", "srm_timer_dump l", "load " + QUICK] + tail_load()


def text_ol():
	# the dead save, then the load of another save (the installed copy of the user's save).
	return hand_to_u3() + dumps("m", 3) + ["@same_frame 2", "srm_timer_dump l", "load " + SAVE] + tail_load()


def text_sq():
	# the dead save, then a live quicksave of the same name, then the load.
	return hand_to_u3() + dumps("m", 3) + ["@same_frame 2", "save"] + dumps("n", 3) + ["@same_frame 2", "srm_timer_dump l",
		"load " + QUICK] + tail_load()


ED_PROJECT = "tas_test_hred_qsave"
ED_BASE = "tas_test_base"
ED_HEAD = ("; srm_timer_handreload (tools/tas_scenarios/srm_timer_handreload.py): a quicksave on a paused frame in an editor session.\n\n"
	"[script_stats]\nscript_type = default\nsave_name = %s\n\n[script_event]\n" % ED_BASE)
ED_BODY = "+forward\nwaitPH(10)\npause\nwaitMS(300)\nquicksave\nwaitMS(300)\npause\nwaitPH(10)\n-forward\nwaitPH(5)\n"


def text_ed():
	return ["@log hr_ed begin", "@timeout 90", "@wait_menu", "tas_editor_stall_seconds 2", "srm_timer_dump ed_menu",
		"tas_editor_open " + ED_PROJECT, "@wait editor edit", "srm_timer_dump ed_open", "tas_editor_dump", "tas_editor_verify",
		"@wait editor edit", "srm_timer_dump ed_verify", "tas_editor_dump", "tas_editor_close", "@wait_menu",
		"srm_timer_dump ed_closed", "@log hr_ed end", "@flush", "quit", ""]


class Run:
	"""One run: its text, its console values and what the table of plan section 5 expects.

	confirms   the number of "hand_reload confirm" lines
	need       (event, why or None) pairs that must appear at least once
	forbid     (event, why or None) pairs that must not appear
	groups     the group names that select it
	reset_tags dump tags whose predecessor is not compared for RTA (the run was reset there)
	hard       a quickhardload run: "* quickhardload: done" must appear and its load is exempt from (a)
	bar        the level-change entry run: the split of F1 precedes the open line
	f1_zero    IGT is 0 on the first three level frames (the control full load)
	editor     an editor session: no hand_reload line at all
	"""

	def __init__(self, text, overrides, confirms, groups, need=(), forbid=(), reset_tags=(), hard=False, bar=False,
			f1_zero=False, editor=False, saves=("radar",)):
		self.text = text
		self.overrides = overrides
		self.confirms = confirms
		self.groups = tuple(groups)
		self.need = tuple(need)
		self.forbid = tuple(forbid)
		self.reset_tags = tuple(reset_tags)
		self.hard = hard
		self.bar = bar
		self.f1_zero = f1_zero
		self.editor = editor
		self.saves = saves


DEAD = ("dead_save", None)
CONFIRM = ("confirm", None)
NO_CONFIRM = (CONFIRM,)
NOT_DEAD = (DEAD, CONFIRM)


def build_runs():
	runs = {}
	table = ("table",)

	def add(name, text, overrides, confirms, groups, **kw):
		runs[name] = Run("\n".join(text), overrides, confirms, ("all",) + tuple(groups), **kw)

	add("m0", text_m0(), OV_REPLAYER, 0, table + ("controls",), forbid=(DEAD, CONFIRM), f1_zero=True)
	add("m0off", text_m0(), OV_PLAIN, 0, ("controls",), forbid=(DEAD, CONFIRM), f1_zero=True)
	add("m1", text_m1(), OV_REPLAYER, 0, table + ("controls",), forbid=NOT_DEAD)
	for n, (a, b) in zip("abcd", ((0, 0), (16, 16), (50, 50), (100, 100))):
		add("m2" + n, text_m2(a, b), OV_REPLAYER, 0, table + ("controls",) if n == "a" else ("controls",), forbid=NOT_DEAD)
	for n, (a, b) in zip("abc", ((0, 0), (50, 50), (150, 100))):
		add("b2" + n, text_b2(a, b), OV_PLAIN, 0, table + ("controls",) if n == "a" else ("controls",), forbid=NOT_DEAD)
	for n, (k, m) in zip("abc", ((0, 0), (6, 6), (15, 10))):
		add("b4" + n, text_b4(k, m), OV_PLAIN, 0, table + ("controls",) if n == "a" else ("controls",), forbid=NOT_DEAD)
	add("m3", text_m3(), OV_REPLAYER, 1, table + ("hand",), need=(DEAD,))
	add("b3", text_b3(), OV_PLAIN, 1, table + ("hand",), need=(DEAD,))
	add("con", text_b3("tas_hr_con"), OV_PLAIN, 1, table + ("hand",), need=(DEAD,))
	add("m4", text_m4(), OV_PLAIN, 0, table + ("hard",), forbid=NOT_DEAD, hard=True)
	add("aq", text_aq(), OV_PLAIN, 0, table + ("hard",), forbid=NOT_DEAD, hard=True, reset_tags=("reset",))
	add("qhl", text_qhl(), OV_LOCK, 0, table + ("hard", "lockstep"), forbid=NOT_DEAD, hard=True)
	add("qhlc", text_qhlc(), OV_LOCK, 0, table + ("hard", "lockstep"), forbid=NOT_DEAD, hard=True)
	for m in (0, 3, 8, 10, 30):
		add("h%d" % m, text_hand(m, False), OV_PLAIN, 1, table + ("hand",) if m in (0, 10, 30) else ("hand",), need=(DEAD,))
	add("h1f", text_hand1f(False), OV_PLAIN, 1, ("hand",), need=(DEAD,))
	for m in (0, 3, 10, 30):
		add("a%d" % m, text_hand(m, True), OV_PLAIN, 1, table + ("armed",) if m in (0, 10) else ("armed",), need=(DEAD,),
			reset_tags=("reset",))
	add("a1f", text_hand1f(True), OV_PLAIN, 1, table + ("armed",), need=(DEAD,), reset_tags=("reset",))
	for name, script in (("cp", "pause;waitMS(100);quicksave;waitMS(50);quickload;"),
			("c0", "pause;waitMS(100);pause;quicksave;waitMS(0);quickload;"),
			("c5", "pause;waitMS(100);pause;quicksave;waitMS(50);quickload;"),
			("c20", "pause;waitMS(100);pause;quicksave;waitMS(200);quickload;"),
			("c1f", "pause;waitMS(100);pause;quicksave;quickload;")):
		add(name, text_lock(script), OV_LOCK, 1, table + ("lockstep",) if name in ("cp", "c1f", "c5") else ("lockstep",),
			need=(DEAD,))
	add("q2", text_q2(), OV_PLAIN, 1, table + ("hand",), need=(DEAD,))
	add("bl", text_bl(), OV_BAR, 1, table + ("hand",), need=(DEAD,), bar=True, saves=("bar",))
	add("ex", text_ex(), OV_PLAIN, 0, table + ("negative",), need=(DEAD, ("expire", "live_timeout")), forbid=NO_CONFIRM)
	add("ol", text_ol(), OV_PLAIN, 0, table + ("negative",), need=(DEAD, ("cancel", "other_load")), forbid=NO_CONFIRM)
	add("sq", text_sq(), OV_PLAIN, 0, table + ("negative",), need=(DEAD, ("cancel", "save_after_close")), forbid=NO_CONFIRM)
	add("ed", text_ed(), OV_EDITOR, 0, table + ("editor",), editor=True, saves=("editor",))
	return runs


RUNS = build_runs()


def select_runs(spec):
	"""(run names in catalogue order, unknown words) of a comma separated run / group list."""
	words = [w.strip() for w in spec.split(",") if w.strip()]
	names, unknown = [], []
	for word in words:
		found = [n for n, r in RUNS.items() if n == word or word in r.groups]
		if not found:
			unknown.append(word)
		for n in found:
			if n not in names:
				names.append(n)
	return [n for n in RUNS if n in names], unknown


# ---------------------------------------------------------------------------------------------
# Parsing.

def norm(name):
	"""A save name as the timer compares it: lower case, without ".sav"."""
	name = name.lower()
	return name[:-4] if name.endswith(".sav") else name


def parse_line(line):
	"""The event of one log line, or None when the line is none of ours."""
	at = line.find(PREFIX)
	if at >= 0:
		words = line[at + len(PREFIX):].split()
		if not words:
			return None
		if words[0] == "hand_reload" and len(words) > 1:
			event, rest = {"kind": "hand_reload", "event": words[1]}, words[2:]
		elif words[0] in KINDS:
			event, rest = {"kind": words[0]}, words[1:]
		else:
			return None
		for word in rest:
			key, sep, value = word.partition("=")
			if not sep:
				continue
			if key in TEXT_FIELDS:
				event[key] = value
			else:
				try:
					event[key] = int(value)
				except ValueError:
					event[key] = None
		return event
	line = line.strip()
	match = LOADED.match(line)
	if match:
		return {"kind": "load", "name": norm(match.group(1))}
	match = SAVED.match(line)
	if match:
		return {"kind": "save", "name": norm(match.group(1))}
	if HARD_LOADING in line:
		return {"kind": "hardload"}
	if HARD_DONE in line:
		return {"kind": "harddone"}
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


def num(event, key):
	value = event.get(key) if event else None
	return value if isinstance(value, int) and not isinstance(value, bool) else None


def label(event):
	if event is None:
		return "(missing)"
	if event["kind"] == "dump":
		return "dump %s" % event.get("tag", "?")
	if event["kind"] == "hand_reload":
		return "hand_reload %s frame=%s" % (event.get("event"), event.get("frame", "?"))
	return "%s line frame=%s" % (event["kind"], event.get("frame", "?"))


# ---------------------------------------------------------------------------------------------
# The checks.

def hr_events(events, name, why=None):
	return [e for e in events if e["kind"] == "hand_reload" and e.get("event") == name and (why is None or e.get("why") == why)]


def window_events(events, loads, k):
	"""The events strictly between load line k-1 and load line k."""
	start = loads[k - 1]["index"] + 1 if k else 0
	return [e for e in events[start:loads[k]["index"]]]


def check_loads(events, dead):
	"""(a): a confirm if and only if the loaded save has the dead signature and the load came within B."""
	checks = []
	loads = [e for e in events if e["kind"] == "load"]
	for k, load in enumerate(loads):
		window = window_events(events, loads, k)
		name = load["name"]
		confirms = [e for e in window if e["kind"] == "hand_reload" and e["event"] == "confirm" and norm(e.get("name", "")) == name]
		if any(e["kind"] == "hardload" for e in window):
			checks.append((not confirms, "(a) load %d of %s is quickhardload's own: no confirm (its glue cancels the span)"
				% (k, name)))
			continue
		written = any(e["kind"] == "save" and e["name"] == name for e in events[:load["index"]])
		if not written:
			checks.append((not confirms, "(a) load %d of %s, not a save of this run: no confirm" % (k, name)))
			continue
		count = dead.get(name)
		if count is None:
			continue			# not probed (the file was written again after the load, or is unreadable): no verdict
		if any(e["kind"] == "save" and e["name"] == name for e in events[load["index"] + 1:]):
			continue			# written again after this load (quickhardload's save after its full load): the probe reads a later state
		skip = [e for e in window if e["kind"] == "hand_reload" and e["event"] == "skip" and norm(e.get("name", "")) == name]
		cancel = [e for e in window if e["kind"] == "hand_reload" and e["event"] == "cancel" and e.get("why") != "level_new"]
		expire = [e for e in window if e["kind"] == "hand_reload" and e["event"] == "expire"]
		want = count > 0 and not (skip or cancel or expire)
		checks.append((bool(confirms) == want,
			"(a) load %d of %s: %d empty restrictor headers, confirm %s, skip %s, cancel %s, expire %s: a confirm iff dead and "
			"within B and not skipped" % (k, name, count, bool(confirms), [e.get("why") for e in skip],
				[e.get("why") for e in cancel], bool(expire))))
	for e in hr_events(events, "confirm"):
		live = num(e, "live_ms")
		checks.append((live is not None and live <= BOUND_MS, "(a) the confirm at frame %s is within B: live_ms=%s <= %d"
			% (e.get("frame"), live, BOUND_MS)))
	for e in hr_events(events, "expire"):
		live = num(e, "live_ms")
		checks.append((live is not None and live > BOUND_MS, "(a) the expire at frame %s is beyond B: live_ms=%s > %d"
			% (e.get("frame"), live, BOUND_MS)))
	return checks


def ulp24_us(value_us):
	"""One ulp of a 24-bit float holding value_us microseconds as seconds, in microseconds."""
	if value_us <= 0:
		return 0.0
	return math.ldexp(1.0, math.floor(math.log2(value_us / 1e6)) - 23) * 1e6


def drift_bound_us(frames, igt_raw_us, igt_us):
	"""The worst-case rounding drift of the two 24-bit sums over <frames> frames (half an ulp of each per frame)."""
	return max(0, frames) * (ulp24_us(igt_raw_us) + ulp24_us(igt_us)) / 2


def check_raw(events, tol_us):
	"""(b): igt_us == igt_raw_us before a confirm, igt_raw_us - igt_us = the removed amounts after it (tol_us plus the
	rounding bound since the last confirm)."""
	dumps_ = [e for e in events if e["kind"] == "dump"]
	missing = [label(e) for e in dumps_ if num(e, "igt_us") is None or num(e, "igt_raw_us") is None]
	if not dumps_ or missing:
		return [(False, "(b) every dump has igt_us and igt_raw_us (%d dumps, without: %s)"
			% (len(dumps_), ", ".join(missing[:3]) or "no dump at all"))]
	removed = 0
	confirmed = False
	confirm_frame = None
	bad, worst, worst_share = [], 0, 0.0
	for e in events:
		if e["kind"] == "begin":
			removed, confirmed, confirm_frame = 0, False, None
		elif e["kind"] == "hand_reload" and e["event"] == "confirm":
			wall, ticks = num(e, "removed_wall_us"), num(e, "removed_tick_ms")
			if wall is None or ticks is None:
				return [(False, "(b) the confirm at frame %s has removed_wall_us and removed_tick_ms" % e.get("frame"))]
			removed += wall + 1000 * ticks
			confirmed = True
			confirm_frame = num(e, "frame")
		elif e["kind"] == "dump":
			diff = e["igt_raw_us"] - e["igt_us"]
			error = abs(diff - removed)
			limit = 0
			if confirmed:
				frames = (num(e, "frame") or 0) - (confirm_frame or 0) if confirm_frame is not None else 0
				limit = tol_us + drift_bound_us(frames, e["igt_raw_us"], e["igt_us"])
				worst = max(worst, error)
				worst_share = max(worst_share, error / limit if limit else 0.0)
			if error > limit:
				bad.append("%s raw-igt=%d expected %d (limit %.2f us)" % (label(e), diff, removed, limit))
	text = ("(b) igt_us == igt_raw_us before a confirm; raw - igt = the removed amounts after it (tolerance %d us plus the "
		"24-bit rounding bound, worst %d us, %.2f of the limit)") % (tol_us, worst, worst_share)
	return [(not bad, text if not bad else "%s: %d dumps off, first %s" % (text, len(bad), "; ".join(bad[:3])))]


def check_rta(events, reset_tags, tol_us):
	"""(c): rta_us never decreases and grows by the load_gap wall_us across the frame of a confirm."""
	checks = []
	previous, begin_between, drops = None, False, []
	for e in events:
		if e["kind"] == "begin":
			begin_between = True
		elif e["kind"] == "dump":
			rta = num(e, "rta_us")
			if rta is None:
				return [(False, "(c) every dump has rta_us (%s)" % label(e))]
			if previous is not None and not begin_between and e.get("tag") not in reset_tags and rta < previous:
				drops.append("%s %d < %d" % (label(e), rta, previous))
			previous, begin_between = rta, False
	checks.append((not drops, "(c) rta_us never decreases%s" % ("" if not drops else ": %d drops, first %s" % (len(drops), drops[0]))))
	for c in hr_events(events, "confirm"):
		gap = next((e for e in events[c["index"] + 1:] if e["kind"] == "load_gap"), None)
		if gap is None:
			checks.append((False, "(c) a load_gap line follows the confirm at frame %s" % c.get("frame")))
			continue
		wall, frame = num(gap, "wall_us"), num(gap, "frame")
		before = next((e for e in reversed(events[:gap["index"]]) if e["kind"] == "dump"), None)
		after = next((e for e in events[gap["index"] + 1:] if e["kind"] == "dump" and (num(e, "frame") or 0) >= (frame or 0)), None)
		if None in (wall, frame) or before is None or after is None:
			checks.append((False, "(c) dumps around the load_gap line after the confirm at frame %s" % c.get("frame")))
			continue
		grown = num(after, "rta_us") - num(before, "rta_us")
		adjacent = num(before, "frame") == frame - 1 and num(after, "frame") == frame
		ok = abs(grown - wall) <= tol_us if adjacent else grown >= wall
		checks.append((ok, "(c) rta grows by the load_gap wall_us across the confirm frame: %s -> %s grew %d us, wall_us %d%s" % (
			label(before), label(after), grown, wall, "" if adjacent else " (dumps not on adjacent frames: at least)")))
	return checks


def check_confirms(events, tol_us):
	"""(d) a confirm puts IGT back to its base; (e) IGT at the load gap is the confirm's."""
	checks = []
	for c in hr_events(events, "confirm"):
		igt = num(c, "igt_us")
		base_event = next((e for e in reversed(events[:c["index"]]) if e["kind"] == "begin"
			or (e["kind"] == "hand_reload" and e["event"] == "open")), None)
		if base_event is None or igt is None:
			checks.append((False, "(d) a begin or open line precedes the confirm at frame %s" % c.get("frame")))
			continue
		if base_event["kind"] == "begin":
			base, what = 0, "0 (the run began inside the span)"
		else:
			base, what = num(base_event, "igt_us"), "the igt_us of the open line at frame %s" % base_event.get("frame")
		checks.append((base is not None and abs(igt - base) <= tol_us,
			"(d) the confirm at frame %s puts IGT back to %s: igt_us=%s, base %s" % (c.get("frame"), what, igt, base)))
		gap = next((e for e in events[c["index"] + 1:] if e["kind"] == "load_gap"), None)
		after = None
		if gap is not None and num(gap, "frame") is not None:
			after = next((e for e in events[gap["index"] + 1:] if e["kind"] == "dump" and num(e, "frame") == gap["frame"]), None)
		if after is None:
			checks.append((False, "(e) a dump on the load_gap frame after the confirm at frame %s (gap %s)" % (c.get("frame"), label(gap))))
		else:
			checks.append((abs(num(after, "igt_us") - igt) <= tol_us,
				"(e) IGT at the load gap is the confirm's: %s igt_us=%s, confirm igt_us=%s" % (label(after), num(after, "igt_us"), igt)))
	return checks


def check_map(events):
	bad = [label(e) for e in events if e["kind"] == "dump" and (num(e, "map_us") is None or num(e, "map_us") < 0)]
	return [(not bad, "map_us >= 0 on every dump%s" % ("" if not bad else ": %s" % ", ".join(bad[:3])))]


def check_level_change(events):
	"""bl: the split line of the level change (the timer call of F1) precedes the open line of the new level's F1."""
	pairs = [(s, o) for s in events if s["kind"] == "split" for o in hr_events(events, "open", "level_new")
		if o.get("frame") == s.get("frame") and o["index"] > s["index"]]
	return [(bool(pairs), "level change: the split line at F1 precedes the open why=level_new line of the same frame (%s)"
		% (", ".join("frame %s" % s.get("frame") for s, _ in pairs) or "none found"))]


def check_f1_zero(events):
	"""m0: the first three frames after the begin credit no IGT (F1 and the two long frames after it)."""
	begin = next((e for e in events if e["kind"] == "begin"), None)
	if begin is None or num(begin, "frame") is None:
		return [(False, "F1: a begin line")]
	first = [e for e in events if e["kind"] == "dump" and begin["frame"] <= (num(e, "frame") or -1) <= begin["frame"] + 2]
	bad = [label(e) for e in first if num(e, "igt_us") != 0]
	return [(bool(first) and not bad, "F1: IGT is 0 on the dumps of frames %d..%d (%d dumps%s)" % (
		begin["frame"], begin["frame"] + 2, len(first), "" if not bad else ", not 0: " + ", ".join(bad)))]


def analyse(run, events, dead, tol_us=TOL_US):
	"""The (ok, text) checks of one run, from its parsed log and {save name: number of empty restrictor headers}."""
	checks = []
	hand = [e for e in events if e["kind"] == "hand_reload"]
	if run.editor:
		checks.append((not hand, "the editor session logs no hand_reload line (%d: %s)" % (len(hand),
			"; ".join(e["line"] for e in hand[:2]))))
		checks += check_raw(events, tol_us)
		checks += check_map(events)
		return checks
	confirms = hr_events(events, "confirm")
	checks.append((len(confirms) == run.confirms, "%d hand_reload confirm line(s), the table expects %d" % (len(confirms), run.confirms)))
	for event, why in run.need:
		found = hr_events(events, event, why)
		checks.append((bool(found), "a hand_reload %s%s line appears" % (event, " why=" + why if why else "")))
	for event, why in run.forbid:
		found = hr_events(events, event, why)
		checks.append((not found, "no hand_reload %s%s line (%d)" % (event, " why=" + why if why else "", len(found))))
	if run.hard:
		checks.append((any(e["kind"] == "harddone" for e in events), "quickhardload ran to '* quickhardload: done'"))
	checks += check_loads(events, dead)
	checks += check_raw(events, tol_us)
	checks += check_rta(events, run.reset_tags, tol_us)
	checks += check_confirms(events, tol_us)
	checks += check_map(events)
	if run.bar:
		checks += check_level_change(events)
	if run.f1_zero:
		checks += check_f1_zero(events)
	return checks


def notes_of(events, dead):
	"""NOTE texts: the confirm numbers and the empty counts of the probed saves."""
	notes = ["empty restrictor headers: %s" % (", ".join("%s %s" % (k, v) for k, v in sorted(dead.items())) or "no save probed")]
	for e in hr_events(events, "confirm"):
		notes.append("confirm frame=%s tick=%s igt_us=%s live_ms=%s removed_wall_us=%s removed_tick_ms=%s" % (
			e.get("frame"), e.get("tick"), e.get("igt_us"), e.get("live_ms"), e.get("removed_wall_us"), e.get("removed_tick_ms")))
	counts = {}
	for e in events:
		if e["kind"] == "hand_reload":
			key = e["event"] + (" why=" + e["why"] if e.get("why") and e["why"] != "-" else "")
			counts[key] = counts.get(key, 0) + 1
	notes.append("hand_reload lines: %s" % (", ".join("%s x%d" % kv for kv in sorted(counts.items())) or "none"))
	return notes


# ---------------------------------------------------------------------------------------------
# The saves and the runs.

def user_saves(h):
	"""The private <user>_quicksave and <user>_autosave files (any extension)."""
	folder = h.saves_dir()
	if not os.path.isdir(folder):
		return []
	return [os.path.join(folder, n) for n in sorted(os.listdir(folder))
		if n.lower().endswith((".sav", ".dds")) and ("_quicksave." in n.lower() or "_autosave." in n.lower())]


def run_saves(h):
	folder = h.saves_dir()
	if not os.path.isdir(folder):
		return []
	return [os.path.join(folder, n) for n in sorted(os.listdir(folder)) if n.lower().startswith(RUN_PREFIX)] + user_saves(h)


def probe_empty(h, name):
	"""The number of empty-header restrictors of the private save <name>.sav, or None (missing or unreadable)."""
	folder = h.saves_dir()
	path = next((os.path.join(folder, n) for n in os.listdir(folder) if n.lower() == name + ".sav"), None) \
		if os.path.isdir(folder) else None
	if path is None:
		return None
	try:
		sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
		import sav_probe
		return len(sav_probe.empty_ids(sav_probe.probe(path)))
	except Exception as error:		# a broken save is no verdict on (a), not a crash of the scenario
		print("NOTE cannot probe %s: %s" % (path, error), flush=True)
		return None


def probe_loaded(h, events):
	"""{name: empty count} of the saves of the run that a load line names, unless the file was written again after
	its last load (the probe would read another state than the load did)."""
	loads = [e for e in events if e["kind"] == "load"]
	dead = {}
	for name in sorted({e["name"] for e in loads}):
		last_load = max(e["index"] for e in loads if e["name"] == name)
		saves = [e for e in events if e["kind"] == "save" and e["name"] == name]
		if not saves or any(e["index"] > last_load for e in saves):
			continue
		count = probe_empty(h, name)
		if count is not None:
			dead[name] = count
	return dead


def finished(result):
	return result.driver_finished() and not result.killed and result.exit_code == 0


def install_saves_for(h, selected):
	"""Installs the saves the selected runs need; returns (missing: {kind: text}, notes)."""
	need = {kind for name in selected for kind in RUNS[name].saves}
	missing, notes = {}, []
	if "radar" in need:
		try:
			h.install_user_save("radarraw", SAVE)
		except FileNotFoundError:
			try:
				h.install_saves({SAVE: "tasdev_bar_south"})
				notes.append("the user's radarraw save is missing: %s is tasdev_bar_south, the counts are not the Radar's" % SAVE)
			except FileNotFoundError as error:
				missing["radar"] = str(error)
	if "bar" in need:
		try:
			h.install_saves({BAR_SAVE: "tasdev_bar_south"})
		except FileNotFoundError as error:
			missing["bar"] = str(error)
	if "editor" in need:
		for existing in ("cnpptower", "tasdev_bar_south"):
			try:
				h.install_saves({ED_BASE: existing})
				h.install_appdata_script(ED_PROJECT + ".ltx", ED_HEAD + ED_BODY)
				missing.pop("editor", None)
				break
			except FileNotFoundError as error:
				missing["editor"] = str(error)
	return missing, notes


def save_out(h, name, result, out_dir):
	if not out_dir:
		return
	os.makedirs(os.path.join(out_dir, name), exist_ok=True)
	with open(os.path.join(out_dir, name + ".log"), "w", encoding="utf-8", errors="replace") as f:
		f.write("\n".join(result.log_lines))
	for path in run_saves(h):
		shutil.copy2(path, os.path.join(out_dir, name, os.path.basename(path)))


def remove_run_saves(h):
	for path in run_saves(h):
		os.remove(path)


def run(h, options):
	selected, unknown = select_runs(os.environ.get("SRM_HR_RUNS", "") or DEFAULT_RUNS)
	checks = []
	if unknown or not selected:
		return [(False, "%s: SRM_HR_RUNS names no run or group: %s (runs: %s; groups: all table controls hand armed lockstep hard "
			"negative editor)" % (NAME, ", ".join(unknown) or "nothing selected", " ".join(RUNS)))]
	missing, notes = install_saves_for(h, selected)
	for text in notes:
		print("NOTE %s %s" % (NAME, text), flush=True)
	out_dir = os.environ.get("SRM_HR_OUT", "")
	os.makedirs(h.saves_dir(), exist_ok=True)
	aside = tempfile.mkdtemp(prefix="tas_hr_aside_")
	moved = []
	for path in user_saves(h):
		target = os.path.join(aside, os.path.basename(path))
		shutil.move(path, target)
		moved.append((target, path))
	remove_run_saves(h)
	print("NOTE %s runs: %s" % (NAME, " ".join(selected)), flush=True)
	try:
		for name in selected:
			spec = RUNS[name]
			lacking = [k for k in spec.saves if k in missing]
			if lacking:
				checks.append((False, "%s %s: no save for %s (%s)" % (NAME, name, "/".join(lacking), missing[lacking[0]])))
				continue
			h.install_test("srm_timer_hr_" + name, spec.text)
			h.write_config(spec.overrides, "srm_timer_hr_" + name)
			result = h.run_game(timeout_s=TIMEOUT_S)
			print("NOTE %s run %s log %s lines %d" % (NAME, name, result.log_copy, len(result.log_lines)), flush=True)
			problem = h.run_problem(result)
			checks.append((not problem, "%s run %s: the run has no problem%s" % (NAME, name, ": " + problem if problem else "")))
			events = parse_log(result.log_lines)
			dead = {} if spec.editor else probe_loaded(h, events)
			for text in notes_of(events, dead):
				print("NOTE %s run %s %s" % (NAME, name, text), flush=True)
			if problem and not events:
				remove_run_saves(h)
				continue
			checks += [(ok, "%s run %s: %s" % (NAME, name, text)) for ok, text in analyse(spec, events, dead)]
			save_out(h, name, result, out_dir)
			remove_run_saves(h)
	finally:
		remove_run_saves(h)
		for target, path in moved:
			shutil.move(target, path)
		shutil.rmtree(aside, ignore_errors=True)
	return checks


def main(argv):
	"""Re-checks a log copy: <run> <log file> [<empty count of the loaded save of the run>]."""
	if len(argv) < 2 or argv[0] not in RUNS:
		print("usage: srm_timer_handreload.py <run: %s> <log file> [empty count of the loaded save]" % " ".join(RUNS))
		return 2
	with open(argv[1], encoding="utf-8", errors="replace") as f:
		events = parse_log(f.read())
	loads = [e["name"] for e in events if e["kind"] == "load"]
	dead = {loads[-1]: int(argv[2])} if len(argv) > 2 and loads else {}
	failed = 0
	for ok, text in analyse(RUNS[argv[0]], events, dead):
		print(("PASS " if ok else "FAIL ") + text)
		failed += not ok
	for text in notes_of(events, dead):
		print("NOTE " + text)
	return 1 if failed else 0


if __name__ == "__main__":
	sys.exit(main(sys.argv[1:]))
