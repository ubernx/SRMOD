"""radmain2 on l10_radar: the editor (prediction and live run) against the true run after the corpse loot.

Kept scenario of the plan (section 4). Every step of that plan
adds its rows here; the interface below is fixed.

Inputs, only read (TAS_USER_APPDATA): the script tas_scripts/radmain2.ltx and the saves savedgames/milstart.sav,
llt_preradarpos.sav, tas_radmain.sav, radarstart.sav and llt_d.sav. Nothing is written there: the saves are copied
into the private saves folder under tas_test_* names and the script is installed as private radmain2 copies
tas_test_<key>.ltx with "save_name = tas_radmain" replaced by "save_name = tas_test_<key>" (the [editor] keys and the
line ends kept). Exactly one copy is installed per game, so the replayer's autostart finds one matching script.

Worlds (LLT_WORLDS; default: every world of the row):
	U   project save made by the job "tas_editor_new test_uu level_hardreload l10_radar arrival 0 <copy of milstart>".
	UP  the same job from llt_preradarpos ("test_up").
	V   the user's own project save tas_radmain.sav.
	F   radarstart.sav used as an existing-save project (the looted corpse has no saved pose).
	D   llt_d.sav used as an existing-save project, tas_radar_exo_loot 0, and a radmain2 copy without the two
	    mouse1click of line 38's inventory double click (every other cell and the tick count kept).
	tas_radar_exo_loot is 1 in every other world; every other console value is the user's (USER_VALUES).
	A world whose save is absent prints "[llt] SKIP world=<w>" and fails the scenario.

Sides of a world: pred (the editor's prediction after open), live_real / live_fast (tas_editor_verify at that pace),
c1 (menu load of the project save + autostart), c2:<base> (menu load of a copy of the base on Military, @move_to the
Radar changer, level change, autostart with the in-place hard reload; the in-place quicksave is kept in LLT_OUT).
Every section runs in LLT_PROCS fresh games (default 3).

Rows (LLT_ROWS, comma list, default t0):
	t0   baseline (plan T0). U: pred, verify real + fast, C1 x1. UP: C2 from llt_preradarpos. V: pred, verify real +
	     fast, C1 x1. F and D: the same as V, recorded as INFO (D also: did the loot open, items moved, the actor's and
	     the corpse's inventory afterwards). Judged: U prediction 1884E390, U real verify DIFFERS at 1375 vel.x, U C1
	     DC35C5E3; UP C2 DC35C5E3; V prediction 1884E390 "stored and recognised", V verifies VERIFIED, V C1 8F222DF3.
	     A true run that leaves the path first at a hit on the actor is lost to the hit and run again in a new game
	     (at most LLT_TRIES tries, default 3).
	t1a  full length (plan T1a). Per process and world: pred, verify real, real, fast, C1 with two loads; U and UP also
	     C2 from their base. U, UP: every trace DC35C5E3 and equal to the prediction cut at the finish, VERIFIED, last
	     jump 14.484|11.019 (speedometer log and jump table). V: every trace 8F222DF3, 14.520|10.961, VERIFIED.
	     F and D: prediction == every live run == C1 on every record of [0, finish), one last jump, VERIFIED; D also no
	     unvouching notice at the loot (st 1373-1376) and the corpse's items (section, rounds) equal in the three.
	     Start keys (plan T1a "from S2 on every true run prints the start-check pass line"): LLT_T1A_KEYS (default 1)
	     first Saves the world's project in the editor (the start keys, one game per world) and every game of the row
	     then uses that script text; every C1 and C2 run must print the start-check pass line (start=pass; in F the
	     pass line with its "(k not comparable)" count, start=notcomparable, as F's objects have no saved pose).
	     LLT_T1A_KEYS=0: the user's text as installed (no start keys; the true runs print "no stored start world").
	     LLT_F_FALLBACK=1 (only after plan step S4): F also passes with the A5 notice "loot of 'rad_stalker_dead': no
	     saved pose" at the loot and live == C1.
	     tas_hardreload_entry_poses (plan 2026-12-05 level_hardreload entry poses, 5.3; the row's effective value, see
	     "Other switches"): with 1 (t1a's default) U and UP are built by a hard job into the entry world (no saved pose on
	     the corpse, fresh bodies as in F) and are judged as F is, not by DC35C5E3 / 14.484|11.019: prediction == every
	     live run == C1 == C2 on every record of [0, finish), one last jump (the first process's jump table) on every
	     side, VERIFIED, the start-check pass line or its "(k not comparable)" form, run check equal. Plus the check
	     "U == UP" (trace and jump table of the two first-process predictions) when both ran, and, when F ran too, one
	     INFO line "U vs F: equal" or the first differing tick and field with both worlds' start_actor keys (recorded in
	     the summary, not a failing check). With 0 (LLT_CFG=tas_hardreload_entry_poses=0) U and UP keep the pinned
	     expectations above. V is judged the same with either value.
	t2   per-tick condition lines (plan T2, step S6), worlds U, V, D: per process pred + live real, C1 (one load) and for U
	     C2 from milstart. The event log's cond lines (the prediction prints them from its samples, the live and true runs
	     from the engine's per-tick hook) are compared st by st over [0, finish) and the ticks both sides have, up to a
	     side's first hit: weight, items, belt, invhash, bag and power equal in pred, live, C1 and C2; health equal in pred,
	     live and C1 (C2's start health differs per entry, plan W2). The inventory dumps after the run (actor and corpse,
	     (section, rounds) in m_all order) are one list on every side of every process. Judged per side; the dumps once per
	     world (a check line).
	t3   click variants (plan T3), world U. Each variant is a radmain2 copy with line 38 changed or cursor cells put
	     before line 9 (the cells measured in round r5): ak (double click on the AK cell only), af (on the artefact only),
	     both (AK then artefact in one tick), left_ak / left_take / left_empty (leftover cursor over the AK cell, over
	     Take All, over empty space), nofirst (the first loot click removed), inv_grenade / inv_pistol (the inventory
	     double click on the grenade cell / the pistol slot cell). Per variant and process: pred, live real, C1.
	     Judged: prediction == live == C1 on every record (from plan step S4, A2). LLT_T3_VARIANTS: a subset.
	t4   double click (plan T4), world U: line 38's inventory double click with its two presses 0, 1, 5, 24, 25, 26, 30
	     ticks apart (1 = radmain2 itself) x {frozen (the prediction), live real, live fast, C1}. The answer of a side:
	     belt (af_electra_flash went ruck->belt: the event log's place line), ruck (no such line), - (no inventory
	     events at all), with the double-click decision and its gap in ms. Judged with the switch
	     tas_replayer_ui_isolation (LLT_ISO, default 0 = the cvar's default): 1: one answer on all four sides; 0: the
	     frozen answer plus the notice "decided by real time" on every gap from 1 tick on (unvouching=0 for 1 and 5,
	     unvouching=1 for 24, 25, 26, 30; gap 1 at st 1376) and none at gap 0 (the notices came with plan step S7).
	     LLT_T4_GAPS: a subset.
	t5   injected real input (plan T5), world U, through tas_test_input: up (mouse 0,-60), left (-90,0), right (200,0)
	     in the poll between the loot press at st 1373 and the release at st 1374, and lshift (LSHIFT down at st 1368,
	     up at st 1379). Per variant and process: pred, two live real runs (the input queued before each), C1.
	     Judged: every live run fires Take All (>= 10 transfers from the corpse) and keeps trace DC35C5E3, at both switch
	     values; C1 fires with LLT_ISO=1, with 0 it equals the baseline row of plan step S1 (trace, fired, transfers);
	     LLT_ISO=1: the second live run's first press at st 1373 is at 512.0,384.0 on the same window part as the first
	     run's (fresh hover). LLT_T5_VARIANTS: a subset.
	t6   seeks and edits across the loot (plan T6, step S4: A3a, the epoch rule), world U, one editor game per process: open,
	     path hash H; seeks 1373, 1374, 1375, 1376, 0, end and back (1376, 1375, 1374, 1373, end), each followed by the
	     path hash; a seek to 1374 (the loot window open in the world) and a restore from there (seek 1300) and end; the
	     edit "second click of line 38 removed" (tas_editor_load_text), end, then the text put back, end; the self-tests
	     "tas_editor_selftest full" (E2 and E3 on every checkpoint) and "tas_editor_selftest quick 1300 1400" (E3 on every
	     checkpoint in 1300..1400). Judged: every path hash outside the edit equals H (the one after the put-back too), no
	     "checkpoint mismatch" line, E2 PASS, E3 PASS in both self-tests, at least one "epoch rule: reboot" line (the seeks
	     back across the loot), every such line counted in the extra field; the hash with the click removed is recorded
	     (INFO in the extra field). E1/E1b/E4 lines are recorded only (selftest E1 fails on fresh-corpse saves, known).
	t6f  world F (plan T6-F): one editor game per process: open (load 1), then 3 times a seek to the end and one back to
	     1300, which the epoch rule serves by a reboot (loads 2-4), then a seek to the end and the path hash. Judged: the
	     four path hashes are one value, 3 "epoch rule: reboot" lines, no "re-run differs" and no "checkpoint mismatch" line.
	t3w  the real windows in frozen ticks (plan step S3, A1), world U: per process pred + live real of radmain2. The window
	     lines of the loot and the inventory double click (st 1373-1380: open, close, press, release and the dialog's
	     double-click decision) of the prediction equal the live run's: the comparable fields, without the decision's gap
	     and clock (frozen tick clock against real time) and with the item id taken out of a cell name; from st 1375 (the
	     inventory window) press and release are compared without at= and took=, because before plan step S4 the frozen
	     Take All moves nothing and the inventory's cells differ. Judged on the prediction: the carbody opens at st 1373,
	     the inventory window opens, its double-click decision is printed, and the lines equal the live run's.
	t7   refusals (plan T7, step S6, A5): radmain2 variants, per variant and process pred + live real. medkit (U): line 38's
	     inventory double click on the medkit cell 126,306 (the measured cell of round r5): the notice "eat 'medkit..."
	     (bit 25). fire (U): line 38 followed by "waitPH(1);rifle;waitPH(100);+fire;waitPH(5);-fire;" (the looted AK,
	     magazine empty): the log line "not predicted: fire|wpn_ak74". unload (D): line 38 opens the loot window with the
	     second use, takes wpn_val by a double click on its cell (781,346), opens the inventory, one tick later (the
	     inventory key's release would hide the box) right-clicks the rifle slot (300,150) and clicks the properties box's
	     second row (240,182; the loot window offers no unload; the inventory cells are taken from inventory_new.xml, the
	     box measured in the S6 gate): "unload|wpn_val".
	     deathdrop (U with tas_radar_exo_loot 0): radmain2 itself; the notice "loot of 'rad_stalker_dead'" at the loot.
	     Judged: the not-predicted log line gives the operation's tick N, and a bit-25 notice mark on N names the item
	     in its reason ("eat 'medkit'", "firing 'wpn_ak74'", "unload magazine of 'wpn_val'", "loot of
	     'rad_stalker_dead'"; the log line alone does not pass); the live run's
	     judge line ("live judge extras") names no judged difference before N; the first difference of the inventory
	     fields of the cond lines (pred vs live) and the judge's first raw difference are at N or later, and one exists.
	     LLT_T7_VARIANTS: a subset.
	t8   switches (plan T8). Parts (LLT_T8_PARTS, default every part): x2, predict0 and switch0.
	     switch0 (plan step S7): world U, per process C1 (one load) with tas_replayer_ui_isolation 0,
	     tas_replayer_startcheck 0 and tas_replayer_runcheck 0 whatever LLT_ISO says, on the script text with the start
	     and run keys of an editor Save (step S10a: so the checks have something to skip): the trace is DC35C5E3 (today's
	     true run) and no start-check or run-check line is printed.
	     predict0: tas_editor_predict_loot 0, world U, per process pred only: prediction HASH_PRED and the notice set of
	     the S0 baseline log (T8_P0_NOTICES: tick, bits, unvouching and reason of every notice line).
	     x2: the declared true-run change of
	     tas_radar_exo_loot 1, world U: per process pred + live real, C1 (one load) and C2 from milstart. Recorded: the
	     actor's looted items (id, section, rounds: the event log's transfer lines joined with the actor's inventory
	     dump), the bag fingerprint at the loot (the bag line at the inventory open, st 1374-1380). Judged: C1 trace
	     DC35C5E3; looted items equal the S1 baseline dump as a multiset of (section, rounds); in each same-section ammo
	     pair the box with the higher id holds the larger count (plan X2, from step S6); bag fingerprint equal in
	     prediction, live, C1 and C2 (from step S6).
	     From plan step S8 every C1 and C2 run with the keys must also print "run check '<script>': equal to the
	     editor's path" (runchk=equal; the editor Save writes run_hash, run_extra and run_blocks beside the start keys).
	t1b  unsuppressed (plan T1b): no tas_test_nohit, fixed counts LLT_T1B_N (default 6), one process: worlds U and V: an
	     editor game with the prediction and N verifies (real), N C1 loads; UP: N C2 runs (and an editor game for the
	     prediction). The keys of an editor Save as in t1a. Every run is compared with the prediction's trace (== its T1a
	     trace) on every record before its first event-log hit: equal there (PASS), else FAIL. Runs equal over the full
	     length are counted (a check line per side). Every true run that kept the path prints the run-check equal line;
	     every true run that left it prints "! run check ...: DIFFERS" (with the block "in ticks a-b" holding its first
	     difference when run_blocks is stored, and the hit attribution "first hit by" when a hit was recorded; both
	     judged from step S10a, as both additions shipped in step S8).
	t1c  tie (plan T1c): per side (U, V: live, c1; UP: c2) at least one unsuppressed run identical to the prediction over
	     the full length. The sides t1b of this invocation already settled need no run; the others get further runs up
	     to a cap (editor +4, C1 +4, C2 +6); cap reached = INCONCLUSIVE (a failing check, not PASS).
	t10a .. t10h  start world (plan T10; W0-W3). The start check's verdict of every true run is the start= field.
	t10a world V (only for the configuration): six job games: tas_editor_new test_ra1/test_ra2 level_hardreload/level_reload
	     l10_radar arrival 0 from a radarstart copy (tas_test_llrs) are refused with the W0 sentence and make nothing;
	     test_ra3 plain level from it is made and logs the warning line; test_rm1..3 from a milstart copy (tas_test_llms) are
	     made for all three types without either line. In the same_plain game the wizard's base picker (type
	     level_hardreload, level_reload, level; l10_radar; arrival 0) shows the radarstart row grey with "target level" only
	     for the two reload types; the milstart row never.
	t10b world V: an editor Save of the V project writes the start keys (the script text is kept for the later t10 rows);
	     C2 from milstart and from llt_preradarpos with those keys: the line "! start world differs from '<script>':
	     rad_stalker_dead saved pose <a>, editor <b>" with a != b (no literal), the HUD line (logged as "start check hud:"
	     with the event log on), the remedy line naming tas_editor_assign_save, tas_startworld_<script>.sav present and
	     md5-equal to the run's in-place save (<user>_quicksave at the end of the run), trace DC35C5E3; from plan step S8
	     also "! run check '<script>': DIFFERS (path)" (V's prediction is V's path; the C2 world loots another corpse pose),
	     with "in ticks 1300-1399" when the keys hold run_blocks. The row runs with tas_hardreload_entry_poses 0 (the
	     reload world before the keeper). With LLT_CFG=tas_hardreload_entry_poses=1 (an old project with keys under the
	     new default) the in-place save is the entry world: judged are the line "! start world differs from '<script>':
	     rad_stalker_dead saved pose -, editor <hash>" (run side "-"), the remedy line naming tas_editor_assign_save and
	     tas_startworld_<script>.sav present and md5-equal to the in-place save; the trace, the last jump, the HUD line
	     and the run check's verdict are INFO in the extra field (info_trace, info_jump, info_hud, info_runchk).
	t10c world V: C2 from milstart (as t10b; no "! start actor differs" line), then one game: tas_editor_assign_save
	     <script> tas_startworld_<script> (the assign line names verified_hash, start_world, start_actor, start_env,
	     start_obj_*, start_hash, the path cache, run_hash, run_extra (and run_blocks when stored) as reset and the save
	     the script now uses; <save>.before_adopt.sav kept), open,
	     Save (start_world renewed), live run real: trace DC35C5E3; from plan step S4 (A2) also the prediction trace
	     DC35C5E3 with the jump table 14.484|11.019, the live run VERIFIED and a Save after it that stores verified_hash
	     equal to the prediction's path hash;
	     then C2 from milstart with the new keys: start check passes and no tas_startworld file is left; from plan step S8
	     the run check of that C2 run says equal.
	t10d worlds V and U: C1 with the world's own keys: start=pass.
	t10e world V: C1 with tas_radar_exo_loot 0 and with tas_strafebot_kick_margin 0.0002: the "! start env differs" line
	     names that value.
	t10f world V: C1 of the user's text (no start keys), of two matching copies, of a copy with a token edited (velH(9.28)
	     -> velH(9.280)): the three "has no stored start world" / "not checked, 2 level scripts matched" / "not checked,
	     stored keys belong to another script text" lines.
	t10g world U: the S table of the listed objects: editor full-load boot (open from the menu), editor quickload boot (open
	     after a load of the project save), C1 and C2 (the "start check object" lines of the event log), per object class:
	     PASS when S is equal in all four for every class (else the class must be stored P-only); C1 and C2 (full length)
	     print no difference line and the run check's equal line. A plain level copy with the same keys, C2 from milstart: the "(plain level entry): not comparable"
	     line and no remedy text.
	t10h world U: C2 from milstart with a sprint and jump program on Military before the move to the changer: "! start actor
	     differs ...: power <p>, editor 1.00" with p < 1 equal (2 decimals) to the cond line's power at st 0, the HUD line,
	     and the "[tas] map switch: stamina" credit line of that entry printed (judged from step S10a).
	t11  run check (plan T11), world U: C1 with U's keys (an editor Save): "run check '<script>': equal to the editor's
	     path"; C1 of a copy whose run_extra has its item count raised by one by hand: "! run check '<script>': DIFFERS
	     (inventory: items <n>, editor <n+1>)" and the HUD line (logged as "run check hud:" with the event log on).
	     Review 1, one game each: def, C1 with U's keys while a default script that takes ticks (tas_test_llt_default.ltx,
	     script_type = default, waitPH(200);) is in the private tas_scripts, so the autostart appends it after the level
	     script: the run check's verdict is taken when the level script's own cells are done, "equal", start pass, and the
	     default script ran (the "script finished" line after the run-check line, or more trace records than the finish);
	     defhand, the hand-edited copy with the same default script: the DIFFERS (inventory) line and the HUD line; the
	     default script is removed right after these two games. nofin, C1 of a copy whose run_hash, run_extra and
	     run_blocks values are emptied (what a Save without a finish writes; start keys untouched): exactly the line
	     "run check '<script>': not checked, the stored prediction has no finish (...)", no HUD and no red run-check line,
	     start pass. t1a expects that line instead of "equal" for a world whose Save wrote no run_hash.
	Baseline and compare modes of t3, t4, t5, t8: LLT_BASELINE_OUT=<dir> writes <dir>/llt_<row>.json with the row's
	values and prints every run as INFO (nothing judged but the games themselves); LLT_BASELINE_IN=<dir> reads them back,
	the plan's conditions are judged and the conditions that compare against the S1 baseline use the file (without it
	they FAIL with "needs LLT_BASELINE_IN").

Other switches: LLT_OUT (folder of traces, logs, saves, summary.tsv; default intermediate/tas_tests/llt), LLT_PROCS,
LLT_TRIES, LLT_NOHIT (default 1: every row but t0 starts its games with -tas_test and the configuration gets
tas_test_nohit 1; t0 always runs without the flag, without tas_test_nohit and without tas_event_log), LLT_ISO (when
set: tas_replayer_ui_isolation <value> in the configuration; the cvar exists from plan step S7 on), LLT_MAKE (1: the U/UP projects are made in this invocation; 0: products kept in
LLT_OUT/saves are used when present), LLT_TAG (run name prefix), LLT_CFG (comma list of <cvar>=<value> put into the
configuration of every game of the invocation, e.g. tas_replayer_startcheck=0; a row's own values win).
tas_hardreload_entry_poses is always written into a game's configuration, also for the project-build jobs of U and UP:
the value LLT_CFG names, else 1 for row t1a and 0 for every other row (they describe the reload world before the keeper
of plan 2026-12-05). The U/UP project is built with the effective value of the row that needs it; the value is recorded
beside the product (LLT_OUT/saves/<save>.sav.entry_poses.txt) and a product is made again when a later row of the
invocation needs the other value; with LLT_MAKE=0 a kept product is reused only when its recorded value equals the row's.
The job game's log must hold exactly one "level_hardreload save: entry poses kept" line with 1, none with 0, and never
"level_hardreload save: no entry snapshot" (tools/tas_keeper_lines.py; a check line per build). A start-check line that
is not red (e.g. "... has an auto-disable flag the game never set in this load ...: compared as clear") changes no
verdict.
Every row but t0 sets tas_event_log 1: the [tas_event] lines of the game (tools/tas_event_compare.py) give the hit
ticks, the transfers, the double-click decisions and the bag fingerprint.

Result: one line per run on stdout and in LLT_OUT/summary.tsv (written anew per invocation):
	[llt] row= world= side= proc= run= trace=<FNV of [0,finish); a trace that ends earlier: FNV of all its records, its
	footer hash> recs= verdict= jump=<jmax>|<gap> start= runchk= miss=<forced misses of tas_test_nohit in the run>
	hit=<first hit st|-> md5=<xrGame>/<XR_3DA> PASS|FAIL|INFO <reason>
hit: with the event log, the st of the run's first "hit" event line (a hit on the actor whose initiator is not the
actor, st >= 0); in t0 (no event log) a health drop (> 0.01 between two ticks of the @conditions file) other than the
fall damage at st 982-983 (the editor's sides have no conditions file: hit=-). miss: "-" without -tas_test. start and
runchk (from plan step S8) is the run check's verdict: equal, differs (path or inventory; the line is in the extra field
runchk_line), nokeys, notchecked, or "-" without a run-check line. At the end a NOTE lists the runs with tas_test_nohit 1 and zero logged
forced misses. The scenario fails (harness exit code 1) when a judged run fails.

The private <user>_quicksave / _autosave / all saves and the private main.ltx are moved aside for the invocation and
put back with an md5 check.
"""
import hashlib
import json
import math
import os
import re
import shutil
import struct
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import tas_event_compare as evc  # noqa: E402  (tools/tas_event_compare.py)
import tas_keeper_lines as tkl  # noqa: E402  (tools/tas_keeper_lines.py)

NAME = "loot_live_vs_true"
ORDER = 99

CORPSE = 10822
CHANGER = "102.562 -13.809 404.135"
USER_SCRIPT = "radmain2.ltx"
SAVE_OLD = "save_name = tas_radmain"
DOUBLE_CLICK_OLD = "inventory;cursorX(45); cursorY(360);mouse1click;waitPH(1);mouse1click;inventory"
DOUBLE_CLICK_NEW = "inventory;cursorX(45); cursorY(360);waitPH(1);inventory"
DOUBLE_CLICK_LINE = 38
LINE38_INDEX = 37				# line 38 of radmain2 (the loot), 0-based
FALL_TICKS = (982, 983)
LOOT_TICKS = (1373, 1376)
HIT_DROP = 0.01
JUMP_MIN_GAP = 0.3

HASH_PRED = "1884E390"
HASH_U = "DC35C5E3"
HASH_V = "8F222DF3"
JUMP_U = "14.484|11.019"
JUMP_V = "14.520|10.961"

WORLDS = {
	"U": {"key": "uu", "make": "milstart", "base_copy": "tas_test_llms", "exo": "1"},
	"UP": {"key": "up", "make": "llt_preradarpos", "base_copy": "tas_test_llpr", "exo": "1"},
	"V": {"key": "vv", "user": "tas_radmain", "exo": "1"},
	"F": {"key": "ff", "user": "radarstart", "exo": "1"},
	"D": {"key": "dd", "user": "llt_d", "exo": "0", "no_double_click": True},
}
WORLD_ORDER = ("U", "UP", "V", "F", "D")
ROWS = ("t0", "t1a", "t1b", "t1c", "t2", "t3", "t3w", "t4", "t5", "t6", "t6f", "t7", "t8", "t10a", "t10b", "t10c", "t10d", "t10e", "t10f", "t10g", "t10h", "t11")
ROW_WORLDS = {"t1b": ("U", "V", "UP"), "t1c": ("U", "V", "UP"), "t11": ("U",), "t2": ("U", "V", "D"), "t7": ("U", "D"), "t3": ("U",), "t3w": ("U",), "t4": ("U",), "t5": ("U",), "t6": ("U",), "t6f": ("F",), "t8": ("U",), "t10a": ("V",), "t10b": ("V",), "t10c": ("V",),
	"t10d": ("V", "U"), "t10e": ("V",), "t10f": ("V",), "t10g": ("U",), "t10h": ("U",)}	# default worlds of a row (else every world)
NO_TEST_FLAG_ROWS = ("t0", "t1b", "t1c")	# unsuppressed rows: no tas_test_nohit (t0 also no -tas_test, no event log)
ENTRY_POSES = "tas_hardreload_entry_poses"	# plan 2026-12-05 level_hardreload entry poses: 1 = the reload world is the entry world
ENTRY_POSES_ON_ROWS = ("t1a",)	# rows that run with the cvar's default 1; every other row describes the old reload world (0)

# Line 38 (the loot) and line 9 (the first line with cells) of radmain2, the anchors of the click variants.
LINE38 = ("use;mouse1click; cursorX(880); cursorY(960);mouse1click;waitPH(1);use;pitch(14);waitPH(1);inventory;"
	"cursorX(45); cursorY(360);mouse1click;waitPH(1);mouse1click;inventory")
LINE9 = "tas_strafebot 1;+autosprint;+forward; yaw(-6.683);pitch(14);"
_INV_TAIL = "waitPH(1);use;pitch(14);waitPH(1);inventory;cursorX(45); cursorY(360);mouse1click;waitPH(1);mouse1click;inventory"
_LOOT_HEAD = "use;mouse1click; cursorX(880); cursorY(960);mouse1click;waitPH(1);use;pitch(14);waitPH(1);inventory;"
T3_VARIANTS = (
	("ak", {"line38": "use;cursorX(781); cursorY(346);mouse1click;mouse1click;" + _INV_TAIL}),
	("af", {"line38": "use;cursorX(812); cursorY(407);mouse1click;mouse1click;" + _INV_TAIL}),
	("both", {"line38": "use;cursorX(781); cursorY(346);mouse1click;cursorX(812); cursorY(407);mouse1click;" + _INV_TAIL}),
	("left_ak", {"prepend": "cursorX(781); cursorY(346); "}),
	("left_take", {"prepend": "cursorX(885); cursorY(745); "}),
	("left_empty", {"prepend": "cursorX(512); cursorY(150); "}),
	("nofirst", {"line38": "use; cursorX(880); cursorY(960);mouse1click;" + _INV_TAIL}),
	("inv_grenade", {"line38": _LOOT_HEAD + "cursorX(296); cursorY(306);mouse1click;waitPH(1);mouse1click;inventory"}),
	("inv_pistol", {"line38": _LOOT_HEAD + "cursorX(169); cursorY(144);mouse1click;waitPH(1);mouse1click;inventory"}),
)
T4_GAPS = (0, 1, 5, 24, 25, 26, 30)
T4_WARN_GAPS = (1, 5)			# switch 0: warning notice (unvouching=0); from 24 on unvouching=1
T4_OWN_TICK = 1376				# radmain2's own double click (gap 1): the second press
T5_VARIANTS = (
	("up", ["tas_test_input st1373 move 0 -60"]),
	("left", ["tas_test_input st1373 move -90 0"]),
	("right", ["tas_test_input st1373 move 200 0"]),
	("lshift", ["tas_test_input st1368 key klshift down", "tas_test_input st1379 key klshift up"]),
)
T5_FIRED_MIN = 10				# Take All moves the whole exo set (12 items); one cell double click moves 1
T8_PARTS = ("x2", "predict0", "switch0")
# Row t7 (plan T7): (name, world, variant spec, config, the text the notice must hold). A variant spec: "line38" replaces
# line 38 of the world's script text, "append38" is put after it.
T7_VARIANTS = (
	("medkit", "U", {"line38": _LOOT_HEAD + "cursorX(126); cursorY(306);mouse1click;waitPH(1);mouse1click;inventory"}, {}, "eat|medkit"),
	("fire", "U", {"append38": ";waitPH(1);rifle;waitPH(100);+fire;waitPH(5);-fire;"}, {}, "fire|wpn_ak74"),
	# The loot window offers no unload (CUICarBodyWnd::ActivatePropertiesBox: eat/use only): wpn_val (magazine 20) is taken
	# by a double click on its cell (781,346, seen in smoke 3 of step S6) into the empty rifle slot, the inventory window's
	# rifle slot (inventory_new.xml dragdrop_automatic 237,118 312x104) is right-clicked at 300,150, and the box (left of the
	# cursor, rows of 18 px: "move to bag", then "unload magazine", then "drop") is clicked on its second row. Measured in the
	# S6 gate: the box opens at 183.2,150 (116.8 x 70); its rows lie at x 198.2-285 (list at +5,+5, row x from the right
	# indent 10, row width 86.8), y 155/173/191, so the second row's middle is 240,182. The right click waits one tick after
	# "inventory": the release of the inventory key comes one tick after its press, and any key event hides an open
	# properties box (CUIInventoryWnd::OnKeyboard -> CUIPropertiesBox::OnKeyboard, vanilla).
	("unload", "D", {"line38": "use;waitPH(1);use;cursorX(781); cursorY(346);mouse1click;mouse1click;waitPH(1);use;pitch(14);"
		"waitPH(1);inventory;waitPH(1);cursorX(300); cursorY(150);mouse2click;waitPH(1);cursorX(240); cursorY(182);mouse1click;waitPH(1);inventory"},
		{}, "unload|wpn_"),
	("deathdrop", "U", {}, {"tas_radar_exo_loot": "0"}, "deathdrop|rad_stalker_dead"),
)
# The words of a t7 operation's notice that name its item (NoticeReason of bit 25, core/TasEdPath.inl not_predicted_text).
T7_PHRASES = {"eat": "eat '%s'", "fire": "firing '%s'", "unload": "unload magazine of '%s'", "deathdrop": "loot of '%s'"}
COND_FIELDS = ("weight", "items", "belt", "invhash", "bag", "power", "health")
COND_INV = ("weight", "items", "belt", "invhash", "bag")
# The notice lines of the U prediction in the S0 baseline log (STRAT/exec/runs/S0/llt_e_t0U1.log): (tick, bits, unvouching,
# reason). tas_editor_predict_loot 0 must give exactly these (plan T8).
T8_P0_NOTICES = [
	(2, "800000", 0, "rad_physic_destroyable_object is moved by the prediction at tick 2 (simulated as live)"),
	(1343, "800", 1, "objects beyond the online radius are not loaded (from tick 1343)"),
	(1373, "20000", 0, "mouse1click at tick 1373 is not run in the prediction: it clicks in the loot window, and the items "
		"it takes live are not moved"),
	(1375, "10000", 1, "inventory at tick 1375 is not run in the prediction"),
]
T3W_KINDS = ("open", "close", "press", "release", "dbclick")
T3W_INV_FROM = 1375				# from here the inventory window: press/release without at= and took= (plan step S3)
LOOT_WINDOW = (1373, 1380)		# st range of the loot and the inventory double click (event lines)
REALTIME_NOTICE = "decided by real time"

# The user's console values (as the measurement scenarios of plan r10); the harness's fixed ones win.
USER_VALUES = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "1",
	"tas_replayer_level_scripts_early": "1",
	"tas_replayer_saveloaded_default": "1",
	"tas_block_real_input": "1",
	"tas_lockstep": "0",
	"tas_lockstep_auto": "1",
	"tas_lockstep_realtime": "1",
	"tas_stamina_mapswitch": "1",
	"tas_zone_crows": "1",
	"tas_strafebot": "1",
	"tas_strafebot_side": "0",
	"tas_strafebot_kick_margin": "0.0001",
	"tas_strafebot_band_margin": "0.0001",
	"tas_strafebot_nofrontback": "1",
	"tas_strafebot_smoothcam": "1",
	"tas_strafebot_smoothcam_fadetime": "350",
	"tas_strafebot_log": "0",
	"tas_editor_verify_pace": "real",
	"tas_editor_verify_on_save": "1",
	"tas_editor_checkpoint_ticks": "25",
	"cam_inert": "0.1",
	"g_always_run": "on",
	"g_autopickup": "off",
	"hud_crosshair": "on",
	"ph_frequency": "100.00000",
	"ph_iterations": "18",
	"g_corpsenum": "10",
	"rs_vis_distance": "1.5",
	"r__geometry_lod": "0.1",
	"texture_lod": "4",
	"srm_speedometer": "1",
	"srm_speedometer_draw_jump_max": "1",
	"srm_speedometer_draw_jump_gap": "1",
	"srm_speedometer_log": "1",
	"srm_timer_log": "1",
	"tas_radar_exo_loot": "1",
}

FIELDS = ["tick", "steps", "time", "pos.x", "pos.y", "pos.z", "vel.x", "vel.y", "vel.z", "yaw", "pitch", "mstate",
	"mstate_wishful", "airborne"]
SEC_LINE = re.compile(r"^\[tas_test\] llt sec (\S+) (begin|end)")
SPEEDO = re.compile(r"^\[tas_test\] speedometer jump (\d+) takeoff_tick (\d+) landing_tick (\d+) jmax (-?\d+\.\d{3}) gap (-?\d+\.\d{3})")
STATS_JUMP = re.compile(r"^\[tas_editor\] stats jump (\d+) takeoff=(\d+) landing=(\d+) length=(-?[\d.]+) .*peak_speed=(-?[\d.]+)")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) status=(\S+)")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
NOTICE_LINE = re.compile(r"^\[tas_editor\] notice tick=(\d+) bits=(\S+) unvouching=(\d) reason=(.*)$")
RECOGNISED = re.compile(r"^\[tas_editor\] verification stored and recognised: ([0-9A-F]{8})")
INV_HEADER = re.compile(r"^\[tas_editor\] dev inventory id=(\d+) (?:name=(\S*) count=(\d+)|not found)")
INV_ITEM = re.compile(r"^\s+id=(\d+) section=(\S+) slot=(-?\d+)(?: (.*))?$")
INV_MARK = re.compile(r"^\[tas_test\] llt inv (\S+) (\S+)")
SIDE_LINE = re.compile(r"^\[tas_editor\] side contact tick=(\d+) in_step=(\d) geom=(\S+) by=(\S+)")
ACTOR_LINE = re.compile(r"^\[tas_test\] actor tick=(\d+) .* steps=(\d+)")


def env_list(name, default=""):
	return [v.strip() for v in os.environ.get(name, default).split(",") if v.strip()]


def md5(path):
	with open(path, "rb") as f:
		return hashlib.md5(f.read()).hexdigest()


def fnv1a_file(path):
	h = 2166136261
	with open(path, "rb") as f:
		for b in f.read():
			h = ((h ^ b) * 16777619) & 0xFFFFFFFF
	return "%08X" % h


def hex_float(text):
	return struct.unpack(">f", bytes.fromhex(text))[0]


# ---------------------------------------------------------------------------------------------
# Traces (tools/tas_trace format: "# ..." header and footer, one record line per tick).

class Trace:
	def __init__(self, path):
		self.path = path
		self.rows, self.lines, self.footer_hash, self.records = {}, {}, None, None
		self.exists = bool(path) and os.path.isfile(path)
		if not self.exists:
			return
		with open(path, "r", encoding="ascii", errors="replace") as f:
			for line in f:
				line = line.rstrip("\r\n")
				if line.startswith("#"):
					m = re.match(r"# end records=(\d+)(?: hash=([0-9A-F]{8}))?", line)
					if m:
						self.records = int(m.group(1))
						self.footer_hash = m.group(2)
				elif line.strip():
					fields = line.split()
					self.rows[int(fields[0])] = fields
					self.lines[int(fields[0])] = line
		if self.records is None:
			self.records = len(self.rows)

	def hash_to(self, finish):
		"""FNV-1a over the record lines of [0, finish) (as TASTrace.cpp), or None when a record is missing."""
		h = 2166136261
		for t in range(finish):
			if t not in self.lines:
				return None
			for b in self.lines[t].encode("ascii"):
				h = ((h ^ b) * 16777619) & 0xFFFFFFFF
		return "%08X" % h

	def hash_shown(self, finish):
		"""hash_to(finish); a trace that ends before finish (its script finished early, or a prediction horizon):
		the FNV-1a over all its records [0, n), which is its footer hash; recs= tells the shorter length."""
		full = self.hash_to(finish)
		if full is not None:
			return full
		n = 0
		while n in self.lines:
			n += 1
		return self.hash_to(n) if n else None

	def jumps(self):
		"""(takeoff, landing, jmax, gap) per airborne phase with a horizontal gap of at least JUMP_MIN_GAP."""
		out, phase, prev = [], None, None
		for t in sorted(self.rows):
			f = self.rows[t]
			if len(f) < 14:
				continue
			air = int(f[13])
			if prev == 0 and air == 1:
				phase = [f]
			elif prev == 1 and air == 1 and phase is not None:
				phase.append(f)
			elif prev == 1 and air == 0 and phase is not None:
				s = phase[0]
				gap = math.hypot(hex_float(f[3]) - hex_float(s[3]), hex_float(f[5]) - hex_float(s[5]))
				jmax = max(math.hypot(hex_float(g[6]), hex_float(g[8])) for g in phase)
				if gap >= JUMP_MIN_GAP:
					out.append((int(s[0]), t, "%.3f" % jmax, "%.3f" % gap))
				phase = None
			prev = air
		return out


def first_diff(a, b, limit):
	"""None when traces a and b agree on every record of [0, limit), else (tick, text)."""
	for t in range(limit):
		fa, fb = a.rows.get(t), b.rows.get(t)
		if fa == fb:
			if fa is None:
				return t, "%d missing in both (identical over [0,%d), both end there)" % (t, t)
			continue
		if fa is None or fb is None:
			return t, "%d missing in %s" % (t, "this run" if fa is None else "the reference")
		i = next(i for i in range(max(len(fa), len(fb))) if (fa[i] if i < len(fa) else None) != (fb[i] if i < len(fb) else None))
		name = FIELDS[i] if i < len(FIELDS) else str(i)
		if 3 <= i <= 10 and i < len(fa) and i < len(fb):
			return t, "%d %s %.6f vs %.6f" % (t, name, hex_float(fa[i]), hex_float(fb[i]))
		return t, "%d %s %s vs %s" % (t, name, fa[i] if i < len(fa) else "-", fb[i] if i < len(fb) else "-")
	return None


def conditions_hit(path):
	"""(first hit st or None, drops text): health drops of an @conditions file, the fall damage at FALL_TICKS left out."""
	if not path or not os.path.isfile(path):
		return None, "no conditions file"
	prev, drops = None, []
	with open(path, "r", encoding="ascii", errors="replace") as f:
		for line in f:
			if line.startswith("#") or not line.strip():
				continue
			fields = line.split()
			try:
				tick, health = int(fields[0]), hex_float(fields[1])
			except (ValueError, IndexError):
				continue
			if prev is not None and health < prev - HIT_DROP and tick not in FALL_TICKS:
				drops.append((tick, round(prev, 4), round(health, 4)))
			prev = health
	return (drops[0][0] if drops else None), ";".join("%d:%.4f>%.4f" % d for d in drops[:6]) or "none"


# ---------------------------------------------------------------------------------------------
# Log sections.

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


def inventories(lines, label):
	"""{owner id: (name, count, [(section, extra)])} of the dumps after the mark "[tas_test] llt inv <run> <label>"."""
	out, inside, items = {}, False, None
	for line in lines:
		m = INV_MARK.match(line)
		if m:
			inside = m.group(2) == label
			items = None
			continue
		if not inside:
			continue
		m = INV_HEADER.match(line)
		if m:
			items = []
			out[int(m.group(1))] = (m.group(2) or "-", int(m.group(3)) if m.group(3) else -1, items)
			continue
		m = INV_ITEM.match(line)
		if m and items is not None:
			items.append((m.group(2), (m.group(4) or "").strip()))
			continue
		if items is not None and len(out) >= 2:
			inside = False
		items = None
	return out


def item_key(section, extra):
	"""(section, rounds) of an item: the rounds of an ammo box, else 0 (weapon conditions are random, plan U2)."""
	m = re.search(r"rounds=(\d+)", extra)
	return section, int(m.group(1)) if m else 0


def inv_text(inv, owner):
	if owner not in inv:
		return "none"
	name, count, items = inv[owner]
	return "%s:%d[%s]" % (name, count, ",".join(sorted("%s%s" % (s, "/" + str(item_key(s, e)[1]) if "rounds" in e else "") for s, e in items)))


def corpse_multiset(inv):
	if CORPSE not in inv:
		return None
	return tuple(sorted(item_key(s, e) for s, e in inv[CORPSE][2]))


def st_offset(lines):
	"""Tick of the run's st 0: actor tick - physics steps of the first @actor line of the run (editor live, C1, C2).

	A C2 run's first @actor line is on Military before the level change (steps > tick there): it is skipped."""
	for line in lines:
		m = ACTOR_LINE.match(line)
		if m and int(m.group(1)) >= int(m.group(2)):
			return int(m.group(1)) - int(m.group(2))
	return None


def side_contacts(lines, offset):
	found = []
	for line in lines:
		m = SIDE_LINE.match(line)
		if m:
			st = int(m.group(1)) - (offset or 0)
			if 1370 <= st <= 1380:
				found.append((st, m.group(4)))
	if not found:
		return "0"
	return "%d@st%s_by_%s" % (len(found), "/".join(str(s) for s in sorted(set(s for s, _ in found))),
		"/".join(sorted(set(b for _, b in found))))


def verdict_of(lines):
	"""The last verify line of a section as VERIFIED, DIFFERS@<tick>:<field>, or the state's name."""
	last = None
	for line in lines:
		m = VERIFY_LINE.match(line)
		if m:
			last = m
	if not last:
		return "-"
	state, tick, reason = last.group(1), int(last.group(2)), last.group(3)
	if state == "DIFFERS":
		m = re.match(r"field (\S+?)[;,]?(?:\s|$)", reason)
		return "DIFFERS@%d:%s" % (tick, m.group(1) if m else reason.split()[0] if reason.split() else "-")
	return state


def speedo_last(lines):
	jumps = [m for m in (SPEEDO.match(l) for l in lines) if m and float(m.group(5)) >= JUMP_MIN_GAP]
	return "%s|%s" % (jumps[-1].group(4), jumps[-1].group(5)) if jumps else None


def table_last(lines):
	"""Last jump of the editor's jump table (tas_editor_stats jumps): peak_speed|length."""
	jumps = [m for m in (STATS_JUMP.match(l) for l in lines) if m and float(m.group(4)) >= JUMP_MIN_GAP]
	if not jumps:
		return None
	return "%.3f|%.3f" % (float(jumps[-1].group(5)), float(jumps[-1].group(4)))


def notices(lines):
	return [(int(m.group(1)), int(m.group(3)), m.group(4)) for m in (NOTICE_LINE.match(l) for l in lines) if m]


# ---------------------------------------------------------------------------------------------
# Event log ([tas_event] lines, tools/tas_event_compare.py) and the test tools' lines.

def forced_misses(lines):
	"""Count of "[tas_test] nohit" lines (tas_test_nohit forced a miss)."""
	return sum(1 for l in lines if l.startswith("[tas_test] nohit "))


def event_hit(events):
	"""(st, initiator) of the first hit event with st >= 0, else (None, None)."""
	for e in events:
		if e.kind == "hit" and e.st >= 0:
			return e.st, e.field("by", "-")
	return None, None


def in_window(events, lo=LOOT_WINDOW[0], hi=None):
	return [e for e in events if e.st >= lo and (hi is None or e.st <= hi)]


def transfers(events, owner="rad_stalker_dead"):
	"""[(section, id)] of the transfer lines from owner to the actor (st >= 0)."""
	return [(e.field("arg1"), e.field("id")) for e in events if e.kind == "transfer" and e.st >= 0
		and e.field("from") == owner and e.field("to") == "actor"]


def double_click_answer(events, gap):
	"""(answer, decision) of the inventory double click on af_electra_flash.

	answer: belt (a place line af_electra_flash ...->belt from st 1374 on), ruck (inventory events, no such line), -
	(no event of the double click's window at all). decision: the result and gap of the last dbclick line on the
	artefact's cell or on the inventory window (the dialog converts the press: "dbclick inventory ...") in the window,
	as db/<ms> or no/<ms>, else -."""
	hi = LOOT_WINDOW[1] + gap + 2
	win = in_window(events, 1374, hi)
	belt = [e for e in win if e.kind == "place" and e.field("arg1") == "af_electra_flash" and (e.field("arg2") or "").endswith("->belt")]
	seen = [e for e in win if e.kind in ("open", "press", "release", "dbclick", "place")]
	dec = [e for e in win if e.kind == "dbclick" and ((e.field("arg1") or "").startswith("cell:af_electra_flash")
		or e.field("arg1") == "inventory")]
	decision = "%s/%s" % (dec[-1].field("result"), dec[-1].field("gap")) if dec else "-"
	return ("belt" if belt else "ruck" if seen else "-"), decision


def first_press(events, st=LOOT_WINDOW[0]):
	"""(cursor, at) of the first press event at st, else (None, None)."""
	for e in events:
		if e.kind == "press" and e.st == st:
			return e.field("cur"), e.field("at")
	return None, None


def window_lines(events):
	"""Row t3w: the comparable window lines of radmain2's loot and inventory double click (st LOOT_WINDOW), as texts.

	open/close/press/release: every comparable field, a cell name without its item id; from T3W_INV_FROM press and release
	without at= and took=. dbclick: only the dialog's own decision (carbody, inventory) with its result (gap and clock are
	the frozen tick clock against real time)."""
	out = []
	for e in in_window(events, LOOT_WINDOW[0], LOOT_WINDOW[1]):
		if e.kind not in T3W_KINDS:
			continue
		if e.kind == "dbclick":
			if e.field("arg1") in ("carbody", "inventory"):
				out.append("st=%d dbclick %s result=%s" % (e.st, e.field("arg1"), e.field("result")))
			continue
		parts = []
		for k, v in e.fields:
			if e.kind in ("press", "release") and e.st >= T3W_INV_FROM and k in ("at", "took"):
				continue
			if k == "at":
				v = re.sub(r"^(cell:[^:]+):\d+$", r"\1", v)
			parts.append(v if k.startswith("arg") else "%s=%s" % (k, v))
		out.append("st=%d %s %s" % (e.st, e.kind, " ".join(parts)))
	return out


def bag_at_loot(events):
	"""fp of the first bag line in the loot window (the inventory open of line 38), else None."""
	for e in in_window(events, LOOT_WINDOW[0], LOOT_WINDOW[1]):
		if e.kind == "bag":
			return e.field("fp")
	return None


def dump_items(lines, label, owner=0):
	"""{id: (section, rounds)} of owner's dump after the mark "[tas_test] llt inv <run> <label>" (None: no dump)."""
	out, inside, current = None, False, None
	for line in lines:
		m = INV_MARK.match(line)
		if m:
			inside = m.group(2) == label
			current = None
			continue
		if not inside:
			continue
		m = INV_HEADER.match(line)
		if m:
			current = int(m.group(1))
			if current == owner:
				out = {}
			continue
		m = INV_ITEM.match(line)
		if m and current == owner and out is not None:
			out[m.group(1)] = item_key(m.group(2), (m.group(4) or "").strip())
	return out


def looted_items(events, lines, label):
	"""[(id, section, rounds)] of the items the transfer lines moved to the actor; rounds from the actor's dump
	(None when the item is not in it)."""
	dump = dump_items(lines, label) or {}
	out, ids = [], set()
	for section, item_id in transfers(events):
		if item_id is None or item_id in ids:
			continue
		ids.add(item_id)
		out.append((item_id, section, dump[item_id][1] if item_id in dump else None))
	return out


def pair_rule(items):
	"""Plan X2: in each same-section ammo pair the box with the higher id holds the larger count. (ok, text)."""
	by_sec = {}
	for item_id, section, rnd in items:
		if section.startswith("ammo_"):
			by_sec.setdefault(section, []).append((int(item_id), rnd))
	bad, seen = [], []
	for section, boxes in sorted(by_sec.items()):
		if len(boxes) != 2:
			continue
		lo, hi = sorted(boxes)
		seen.append("%s:%d/%d<%d/%d" % (section, lo[0], lo[1], hi[0], hi[1]))
		if hi[1] < lo[1]:
			bad.append("%s id %d holds %d, id %d holds %d" % (section, hi[0], hi[1], lo[0], lo[1]))
	return not bad, ("; ".join(bad) if bad else ",".join(seen) or "no pair")


def cond_map(events, world_tag):
	"""{st: {field: value}} of the cond event lines of one world (w=fz prediction, lv live run, tr true run). The lines
	are cut into programs where st goes back; the prediction keeps its first program (a seek re-simulates ticks it
	already printed), a live or true run its last (a C2 run first runs a wait program on Military)."""
	runs, prev = [], None
	for e in events:
		if e.kind != "cond" or e.st < 0:
			continue
		if (" w=%s " % world_tag) not in (e.line + " "):
			continue
		if prev is None or e.st <= prev:
			runs.append({})
		prev = e.st
		runs[-1].setdefault(e.st, dict((k, v) for k, v in e.fields))
	if not runs:
		return {}
	return runs[0] if world_tag == "fz" else runs[-1]


def cond_compare(a, b, fields, limit, hit_a=None, hit_b=None):
	"""(first differing st or None, text, compared count): the cond maps a and b over st < limit both have, cut at the
	smaller first hit."""
	cut = [x for x in (limit, hit_a, hit_b) if x is not None]
	end = min(cut) if cut else None
	common = sorted(st for st in a if st in b and (end is None or st < end))
	for st in common:
		for f in fields:
			if a[st].get(f) != b[st].get(f):
				return st, "st %d %s %s vs %s" % (st, f, a[st].get(f), b[st].get(f)), len(common)
	return None, "equal over %d ticks%s" % (len(common), "" if end is None else " (to st %d)" % end), len(common)


def ordered_items(inv, owner):
	"""The (section, rounds) of owner's dump in m_all order, as a tuple (None without a dump)."""
	if owner not in inv:
		return None
	return tuple(item_key(s, e) for s, e in inv[owner][2])


LIVE_JUDGE = re.compile(r"^\[tas_editor\] live judge extras: compared=(-?\d+) cut=(-?\d+) first=(-?\d+):(\S+) verdict=(\S+) tick=(-?\d+) "
	r"field=(\S+) warning=(-?\d+):(\S+) hit=(\S+)@(-?\d+) hits=(\d+)")
NOT_PREDICTED_LINE = re.compile(r"^\[tas_editor\] not predicted tick=(-?\d+): (\S+)")


# ---------------------------------------------------------------------------------------------

START_DIFF = re.compile(r"^! start (world|actor|env) differs from '([^']*)': (.*)$")
START_LINE = re.compile(r"^\[tas_replayer\] start check(?: '([^']*)')?: (.*)$")
START_OBJ = re.compile(r"^\[tas_replayer\] start check object (\S+) cls=(\S+) found=(\d) pose=(\S+) shell=(\S+) editor_pose=(\S+) "
	r"editor_shell=(\S+)$")
START_HUD = re.compile(r"^\[tas_replayer\] start check hud: (.*)$")
RUN_LINE = re.compile(r"^(?:\[tas_replayer\] |! )run check(?: '([^']*)')?: (.*)$")
RUN_HUD = re.compile(r"^\[tas_replayer\] run check hud: (.*)$")
RUN_BLOCK = re.compile(r"DIFFERS \(path\) in ticks (\d+)-(\d+)")
# The run check's body for a script Saved from a prediction without a finish (start_world stored, run_hash empty).
RUN_NO_FINISH = ("not checked, the stored prediction has no finish (the editor's prediction stops before the program's end, "
	"for example at a level changer)")
# A default script that takes ticks (t11 def/defhand): appended after the level script by the autostart.
DEFAULT_SCRIPT = "tas_test_llt_default"
DEFAULT_TEXT = "[script_stats]\nscript_type = default\n\n[script_event]\nwaitPH(200);\n"
CREDIT_LINE = re.compile(r"^\[tas\] map switch: stamina (\S+) -> (\S+) ")
EPOCH_REBOOT = re.compile(r"^\[tas_editor\] epoch rule: reboot world_epoch=(\d+) target_epoch=(\d+) tick=(\d+) for=(\S+)")
SELFTEST_LINE = re.compile(r"^\[tas_editor\] selftest (E1b|E1|E2|E3|E4) (PASS|FAIL)(.*)$")
T6_SEEKS = (1373, 1374, 1375, 1376, 0, 100000, 1376, 1375, 1374, 1373, 100000)
# Line 38 with the second loot click (Take All) removed (plan T6 edit; RC-B: the prediction is then 1884E390).
LINE38_NO_TAKE = ("use;mouse1click; cursorX(880); cursorY(960);waitPH(1);use;pitch(14);waitPH(1);inventory;"
	"cursorX(45); cursorY(360);mouse1click;waitPH(1);mouse1click;inventory")
KEY_LINE = re.compile(r"^\s*(start_world|start_actor|start_env|start_obj_\d+|start_hash|verified_\w+|save_name|run_hash|run_extra|run_blocks)\s*=\s*(.*?)\s*$")


def start_verdict(lines):
	"""pass|differs|notcomparable|nokeys|notchecked|- of the start check lines among lines (the first check)."""
	verdict = "-"
	for l in lines:
		if START_DIFF.match(l):
			return "differs"
		m = START_LINE.match(l)
		if not m or l.startswith("[tas_replayer] start check object") or l.startswith("[tas_replayer] start check hud"):
			continue
		body = m.group(2)
		if "has no stored start world" in body or "malformed stored start world" in body:
			verdict = "nokeys"
		elif body.startswith("not checked"):
			verdict = "notchecked"
		elif "not comparable), actor and env as in the editor" in body:
			verdict = "notcomparable"
		elif body.endswith("actor and env as in the editor") and verdict == "-":
			verdict = "pass"
	return verdict


def run_check(lines):
	"""(verdict, line) of the run check among lines (the last line of a check): equal|differs|nokeys|notchecked|-."""
	verdict, found = "-", "-"
	for l in lines:
		m = RUN_LINE.match(l)
		if not m:
			continue
		body = m.group(2)
		found = l
		if body.startswith("DIFFERS"):
			verdict = "differs"
		elif body == "equal to the editor's path":
			verdict = "equal"
		elif "has no stored editor path" in body or "malformed stored editor path" in body:
			verdict = "nokeys"
		elif body.startswith("not checked"):
			verdict = "notchecked"
	return verdict, found


def script_keys(text):
	"""{key: value} of the [editor] and [script_stats] keys the t10 rows read (first value of each key)."""
	out = {}
	for line in text.splitlines():
		m = KEY_LINE.match(line)
		if m and m.group(1) not in out:
			out[m.group(1)] = m.group(2)
	return out


def run(h, options):
	checks = []
	rows = [r for r in env_list("LLT_ROWS", "t0")]
	bad = [r for r in rows if r not in ROWS]
	if bad:
		return [(False, "%s: rows %s are not built (rows: %s)" % (NAME, ",".join(bad), ",".join(ROWS)))]
	worlds_asked = env_list("LLT_WORLDS")
	bad = [w for w in worlds_asked if w not in WORLDS]
	if bad:
		return [(False, "%s: unknown worlds %s (worlds: %s)" % (NAME, ",".join(bad), ",".join(WORLD_ORDER)))]
	procs = int(os.environ.get("LLT_PROCS", "3"))
	tries = int(os.environ.get("LLT_TRIES", "3"))
	nohit = os.environ.get("LLT_NOHIT", "1") == "1"
	iso_env = os.environ.get("LLT_ISO", "").strip()
	iso = iso_env == "1"				# the switch the judges assume (unset = the cvar's default 0, user decision U1)
	base_out = os.environ.get("LLT_BASELINE_OUT", "").strip()
	base_in = os.environ.get("LLT_BASELINE_IN", "").strip()
	t3_names = env_list("LLT_T3_VARIANTS") or [n for n, _ in T3_VARIANTS]
	t4_gaps = [int(g) for g in env_list("LLT_T4_GAPS")] or list(T4_GAPS)
	t5_names = env_list("LLT_T5_VARIANTS") or [n for n, _ in T5_VARIANTS]
	t8_parts = env_list("LLT_T8_PARTS") or list(T8_PARTS)
	t7_names = env_list("LLT_T7_VARIANTS") or [v[0] for v in T7_VARIANTS]
	for label, asked, known in (("LLT_T7_VARIANTS", t7_names, [v[0] for v in T7_VARIANTS]),("LLT_T3_VARIANTS", t3_names, [n for n, _ in T3_VARIANTS]),
			("LLT_T4_GAPS", t4_gaps, list(T4_GAPS)), ("LLT_T5_VARIANTS", t5_names, [n for n, _ in T5_VARIANTS]),
			("LLT_T8_PARTS", t8_parts, list(T8_PARTS))):
		bad = [str(a) for a in asked if a not in known]
		if bad:
			return [(False, "%s: %s %s are not built (built: %s)" % (NAME, label, ",".join(bad), ",".join(str(k) for k in known)))]
	make_fresh = os.environ.get("LLT_MAKE", "1") != "0"
	f_fallback = os.environ.get("LLT_F_FALLBACK", "0") == "1"
	t1a_keys = os.environ.get("LLT_T1A_KEYS", "1") != "0"
	tag = os.environ.get("LLT_TAG", "")
	extra_cfg = dict(kv.split("=", 1) for kv in env_list("LLT_CFG") if "=" in kv)
	out = os.environ.get("LLT_OUT") or os.path.join(h.OUT_DIR, "llt")
	state = {"row": None}				# the row whose games run now (start flag, configuration, event log)
	baselines = {}						# row: {key: values} written to LLT_BASELINE_OUT
	zero_miss = []						# runs with tas_test_nohit 1 and no forced miss

	def baseline_in(row):
		"""The S1 baseline of a row ({key: values}) or None."""
		if not base_in:
			return None
		p = os.path.join(base_in, "llt_%s.json" % row)
		if not os.path.isfile(p):
			return None
		with open(p, "r") as f:
			return json.load(f).get("entries", {})
	kept_saves = os.path.join(out, "saves")
	os.makedirs(kept_saves, exist_ok=True)
	summary = os.path.join(out, "summary.tsv")
	with open(summary, "w") as f:
		f.write("row\tworld\tside\tproc\trun\ttrace\trecs\tverdict\tjump\tstart\truncheck\tmiss\thit\tmd5\tstatus\treason\textra\n")

	bin_dir = os.path.join(h.GAME_ROOT, "bin")
	stamp = "%s/%s" % tuple(md5(os.path.join(bin_dir, n))[:8] if os.path.isfile(os.path.join(bin_dir, n)) else "missing"
		for n in ("xrGame.dll", "XR_3DA.exe"))
	print("NOTE %s: game bin md5 xrGame.dll/XR_3DA.exe = %s; out %s; rows %s; procs %d; nohit %d (t0 0); iso %s; "
		"baseline out %s in %s; cfg %s" % (NAME, stamp, out, ",".join(rows), procs, nohit, iso_env or "unset(0)", base_out or "-",
		base_in or "-", ",".join("%s=%s" % kv for kv in sorted(extra_cfg.items())) or "-"), flush=True)

	user_saves = os.path.join(h.USER_APPDATA, "savedgames")
	user_script = os.path.join(h.USER_APPDATA, "tas_scripts", USER_SCRIPT)
	user_text = h.read_text(user_script)
	m = re.search(r"verified_finish\s*=\s*(\d+)", user_text)
	finish = int(m.group(1)) if m else 1719

	saves = h.saves_dir()
	os.makedirs(saves, exist_ok=True)
	scripts_dir = os.path.join(h.APPDATA, "tas_scripts")
	h.make_dirs(scripts_dir)
	user = os.environ.get("USERNAME", "").lower()
	quick, auto = user + "_quicksave", user + "_autosave"
	aside = tempfile.mkdtemp(prefix="tas_llt_aside_")
	moved = []
	for name in (quick, auto, "all"):
		for ext in (".sav", ".dds"):
			path = os.path.join(saves, name + ext)
			if os.path.isfile(path):
				target = os.path.join(aside, name + ext)
				moved.append((target, path, md5(path)))
				shutil.move(path, target)
	main_path = os.path.join(scripts_dir, "main.ltx")
	main_moved = None
	if os.path.isfile(main_path):
		main_moved = os.path.join(aside, "main.ltx")
		shutil.move(main_path, main_moved)
	job_common = h.scenario_helper("job_common")
	browser_common = h.scenario_helper("browser_common")
	installed = []			# private files of this scenario that go between games
	results = []			# per run: dict

	def note(text):
		print("NOTE " + text, flush=True)

	def copy_out(src, name):
		if src and os.path.isfile(src):
			shutil.copyfile(src, os.path.join(out, name))
			return os.path.join(out, name)
		return None

	def add_file(src, target):
		shutil.copyfile(src, target)
		if target not in h._added_files:
			h._added_files.append(target)
		installed.append(target)

	def remove_private(*names):
		for name in names:
			for ext in (".sav", ".dds"):
				p = os.path.join(saves, name + ext)
				if os.path.exists(p):
					os.remove(p)

	def clear_installed():
		for p in installed:
			if os.path.exists(p):
				os.remove(p)
		del installed[:]

	def save_of(w):
		return "tas_test_" + WORLDS[w]["key"]

	def world_source(w):
		"""Path of the save a world's games load (None when absent)."""
		spec = WORLDS[w]
		if "user" in spec:
			p = os.path.join(user_saves, spec["user"] + ".sav")
		else:
			p = os.path.join(kept_saves, save_of(w) + ".sav")
		return p if os.path.isfile(p) else None

	def script_text(w, variant=None):
		new = "save_name = " + save_of(w)
		if user_text.count(SAVE_OLD) != 1 or len(new) != len(SAVE_OLD):
			raise ValueError("save_name replace not possible for world %s" % w)
		text = user_text.replace(SAVE_OLD, new)
		variant = variant or {}
		if "line38" in variant:
			if text.count(LINE38) != 1:
				raise ValueError("line 38 of %s does not hold the loot line once" % USER_SCRIPT)
			text = text.replace(LINE38, variant["line38"])
		if "prepend" in variant:
			if text.count(LINE9) != 1:
				raise ValueError("line 9 of %s does not hold its first cells once" % USER_SCRIPT)
			text = text.replace(LINE9, variant["prepend"] + LINE9)
		if WORLDS[w].get("no_double_click"):
			lines = h.split_lines(text)
			i = DOUBLE_CLICK_LINE - 1
			if len(lines) <= i or lines[i].count(DOUBLE_CLICK_OLD) != 1:
				raise ValueError("line %d of %s does not hold the inventory double click once" % (DOUBLE_CLICK_LINE, USER_SCRIPT))
			lines[i] = lines[i].replace(DOUBLE_CLICK_OLD, DOUBLE_CLICK_NEW)
			text = "".join(lines)
		return text

	def install_world(w, variant=None):
		"""The world's save as tas_test_<key> and its one radmain2 copy (a click variant applied); nothing else of this
		scenario stays."""
		clear_installed()
		src = world_source(w)
		for ext in (".sav", ".dds"):
			s = src[:-4] + ext
			if os.path.isfile(s):
				add_file(s, os.path.join(saves, save_of(w) + ext))
		target = os.path.join(scripts_dir, save_of(w) + ".ltx")
		text = (variant or {}).get("text") or script_text(w, variant)
		h.install_appdata_script(save_of(w) + ".ltx", text)
		installed.append(target)
		for name, other in (variant or {}).get("also", ()):		# further scripts beside the world's copy (t10f)
			h.install_appdata_script(name + ".ltx", other)
			installed.append(os.path.join(scripts_dir, name + ".ltx"))
		return "save %s from %s fnv1a=%s" % (save_of(w), src, fnv1a_file(src))

	def test_flag():
		return state["row"] != "t0"

	def nohit_on():
		return nohit and state["row"] not in NO_TEST_FLAG_ROWS

	def events_on():
		return state["row"] != "t0"

	def entry_poses(row=None):
		"""The effective tas_hardreload_entry_poses of a row's games ("0"/"1"): LLT_CFG's value when it names the cvar, else
		1 for the rows of ENTRY_POSES_ON_ROWS and 0 for every other row (they describe the reload world before the keeper)."""
		if ENTRY_POSES in extra_cfg:
			return "0" if extra_cfg[ENTRY_POSES].strip() in ("0", "off", "false") else "1"
		return "1" if (row or state["row"]) in ENTRY_POSES_ON_ROWS else "0"

	def config(w):
		values = dict(USER_VALUES)
		values["tas_radar_exo_loot"] = WORLDS[w]["exo"]
		if test_flag():
			values["tas_test_nohit"] = "1" if nohit_on() else "0"
		if events_on():
			values["tas_event_log"] = "1"
		if iso_env and state["row"] != "t0":
			values["tas_replayer_ui_isolation"] = iso_env
		values.update(extra_cfg)				# LLT_CFG
		values[ENTRY_POSES] = entry_poses()		# always written: LLT_CFG's value or the row's rule
		values.update(state.get("cfg") or {})	# a row's own values for the next game (t10)
		return values

	def go(test, text, w, timeout, on_line=None):
		h.install_test(test, text)
		h.write_config(config(w), test)
		h.EXTRA_FLAGS[:] = ["-tas_test"] if test_flag() else []
		r = h.run_game(timeout_s=timeout, on_line=on_line)
		copy_out(r.log_copy, "%s.log" % test)
		problem = h.run_problem(r)
		note("%s: %.1f s, problem: %s" % (test, r.seconds, problem or "none"))
		checks.append((not problem, "%s game %s: %s" % (NAME, test, problem or "ended normally")))
		return r

	def keep(name):
		"""The trace tas_trace_<name> moved out of the game's logs into LLT_OUT; its path or None."""
		kept = h.keep_trace(name, NAME)
		if os.path.isfile(kept):
			target = os.path.join(out, name + ".txt")
			shutil.move(kept, target)
			return target
		return None

	def stale(*names):
		for n in names:
			h.keep_trace(n, "stale")

	def sec(run_name, body):
		return "@log llt sec %s begin\n%s@log llt sec %s end\n@flush\n" % (run_name, body, run_name)

	def inv(run_name, label):
		return "@log llt inv %s %s\ntas_editor_dev inventory 0\ntas_editor_dev inventory %d\n@flush\n" % (run_name, label, CORPSE)

	def record(row, w, side, proc, run_name, trace_path=None, lines=(), verdict="-", jump=None, hit=None, extra=None):
		tr = Trace(trace_path)
		events = evc.event_lines(lines) if events_on() else []
		miss = forced_misses(lines) if test_flag() else None
		extra = dict(extra or {})
		if events_on():
			ev_st, ev_by = event_hit(events)
			if ev_st is not None:
				extra["hit_by"] = ev_by
			hit = ev_st
		if nohit_on() and miss == 0 and side != "pred":
			zero_miss.append(run_name)
		d = {"row": row, "world": w, "side": side, "proc": proc, "run": run_name, "trace": tr,
			"hash": tr.hash_shown(finish) if tr.exists else "-", "recs": tr.records if tr.exists else "-",
			"verdict": verdict, "jump_speedo": speedo_last(lines), "jump_trace": None, "jump_table": None,
			"hit": hit, "miss": miss, "events": events, "lines": list(lines), "extra": extra, "status": "INFO",
			"reason": ""}
		js = tr.jumps() if tr.exists else []
		d["jump_trace"] = "%s|%s" % (js[-1][2], js[-1][3]) if js else None
		d["jump"] = jump or d["jump_speedo"] or d["jump_trace"] or "-"
		d["start"] = start_verdict(lines)
		d["runchk"], d["runchk_line"] = run_check(lines)
		if d["runchk"] not in ("-", "equal"):
			d["extra"]["runchk_line"] = d["runchk_line"][:300]
		results.append(d)
		return d

	def emit(d):
		ex = d["extra"]
		ex.setdefault("jump_trace", d["jump_trace"] or "-")
		ex.setdefault("jump_speedo", d["jump_speedo"] or "-")
		extra = " ".join("%s=%s" % (k, str(v).replace(" ", "_")) for k, v in sorted(ex.items()))
		hit = "-" if d["hit"] is None else str(d["hit"])
		miss = "-" if d.get("miss") is None else str(d["miss"])
		line = "[llt] row=%s world=%s side=%s proc=%s run=%s trace=%s recs=%s verdict=%s jump=%s start=%s runchk=%s miss=%s " \
			"hit=%s md5=%s %s %s" % (d["row"], d["world"], d["side"], d["proc"], d["run"], d["hash"], d["recs"], d["verdict"],
			d["jump"], d.get("start", "-"), d.get("runchk", "-"), miss, hit, stamp, d["status"], d["reason"])
		print(line, flush=True)
		if extra:
			print("[llt]   %s extra %s" % (d["run"], extra), flush=True)
		with open(summary, "a") as f:
			f.write("\t".join(str(v) for v in (d["row"], d["world"], d["side"], d["proc"], d["run"], d["hash"], d["recs"],
				d["verdict"], d["jump"], d.get("start", "-"), d.get("runchk", "-"), miss, hit, stamp, d["status"], d["reason"], extra)) + "\n")
		if d["status"] == "FAIL":
			checks.append((False, "%s %s %s %s %s: %s" % (NAME, d["row"], d["world"], d["side"], d["run"], d["reason"])))
		elif d["status"] == "PASS":
			checks.append((True, "%s %s %s %s %s: %s" % (NAME, d["row"], d["world"], d["side"], d["run"], d["reason"])))

	# ---- parts --------------------------------------------------------------------------------

	def make(w):
		"""The arrival job of the build in the game bin, from a copy of the world's base, with the row's effective
		tas_hardreload_entry_poses; product to LLT_OUT/saves, the value beside it in <product>.entry_poses.txt. A kept product
		(LLT_MAKE=0) is reused only when its recorded value equals the row's."""
		spec = WORLDS[w]
		value = entry_poses()
		product = os.path.join(kept_saves, save_of(w) + ".sav")
		value_file = product + ".entry_poses.txt"
		kept_value = None
		if os.path.isfile(value_file):
			with open(value_file, "r") as f:
				kept_value = f.read().strip()
		if not make_fresh and os.path.isfile(product):
			if kept_value == value:
				note("make %s: kept product %s fnv1a=%s %s=%s (LLT_MAKE=0)" % (w, product, fnv1a_file(product), ENTRY_POSES, value))
				return True
			note("make %s: kept product %s was built with %s=%s, this row needs %s: made anew" % (w, product, ENTRY_POSES,
				kept_value or "unrecorded", value))
		if os.path.isfile(product):
			os.remove(product)
		if os.path.isfile(value_file):
			os.remove(value_file)
		keys_text.pop(w, None)		# start keys of an earlier product of this world belong to that save
		base = os.path.join(user_saves, spec["make"] + ".sav")
		if not os.path.isfile(base):
			return False
		clear_installed()
		proj = "test_" + spec["key"]
		remove_private(quick, auto, "all")
		for ext in (".sav", ".dds"):
			s = os.path.join(user_saves, spec["make"] + ext)
			if os.path.isfile(s):
				add_file(s, os.path.join(saves, spec["base_copy"] + ext))
		job_common.ensure_user_save(h, auto)
		job_common.ensure_user_save(h, "all")
		job_common.ensure_user_save(h, quick)
		pic = os.path.join(saves, quick + ".dds")
		with open(pic, "wb") as f:
			f.write(b"tas stand-in picture")
		os.utime(pic, (job_common.OLD_TIME, job_common.OLD_TIME))
		if pic not in h._added_files:
			h._added_files.append(pic)
		paths = job_common.project_files(h, proj)
		before = job_common.user_files(h)
		lines = ["@log llt job begin %s" % w, "@timeout 540", "@wait_menu",
			"tas_editor_new %s level_hardreload l10_radar arrival 0 %s" % (proj, spec["base_copy"]),
			"@wait editor job_done", "tas_editor_job", "tas_editor_saves", "tas_editor_projects",
			"@log llt job end %s" % w, "@flush", "quit", ""]
		r = go("%sllt_make_%s" % (tag, w), "\n".join(lines), w, 600)
		after = job_common.user_files(h)
		sts = job_common.statuses(r)
		psave = os.path.join(saves, save_of(w) + ".sav")
		ok = os.path.isfile(psave) and bool(sts) and sts[-1] == "done" and not job_common.untouched(before, after)
		if os.path.isfile(psave):
			for ext in (".sav", ".dds"):
				s = os.path.join(saves, save_of(w) + ext)
				if os.path.isfile(s):
					shutil.copyfile(s, os.path.join(kept_saves, save_of(w) + ext))
			with open(value_file, "w") as f:
				f.write(value + "\n")
			spath = os.path.join(scripts_dir, proj + ".ltx")
			if os.path.isfile(spath):
				shutil.copyfile(spath, os.path.join(kept_saves, "job_script_%s.ltx" % proj))
		note("make %s from %s: statuses %s; product %s fnv1a=%s; %s=%s; saves folder untouched: %s" % (w, spec["make"],
			" -> ".join(sts) or "-", psave if os.path.isfile(psave) else "missing",
			fnv1a_file(psave) if os.path.isfile(psave) else "-", ENTRY_POSES, value, job_common.untouched(before, after) or "yes"))
		checks.append((ok, "%s make %s (job arrival from %s): %s" % (NAME, w, spec["make"], "done" if ok else "FAILED")))
		# The keeper's log rule (plan 2026-12-05, 5.3): the hard job's project save is one kept save with the cvar on, none off.
		kc = tkl.counts(r.log_lines)
		want = 1 if value == "1" else 0
		kok = kc["keeper"] == want and kc["nosnap"] == 0
		checks.append((kok, "%s make %s keeper lines (%s=%s): %d '%s' (expected %d), %d '%s' (expected 0), job saves %d" % (NAME, w,
			ENTRY_POSES, value, kc["keeper"], tkl.KEEPER_TEXT, want, kc["nosnap"], tkl.NO_SNAPSHOT, kc["jobs"])))
		remove_private(quick, auto, "all")
		for p in paths:
			if os.path.exists(p):
				os.remove(p)
		clear_installed()
		return ok

	def editor(row, w, proc, paces, variant=None):
		"""pred + one verify per pace of paces (real/fast); returns (pred record, [live records])."""
		info = install_world(w, variant)
		save = save_of(w)
		pred = "%s%s%s_pred%d" % (tag, row, w, proc)
		body = ("tas_editor_open %s\n@wait editor edit\ntas_editor_dump\ntas_editor_sample 0\ntas_editor_hash\n"
			"tas_editor_stats summary\ntas_editor_stats jumps\ntas_editor_notices\ntas_editor_export_trace llt_%s\n@flush\n"
			% (save, pred))
		body += "tas_editor_seek 1370\n@wait editor edit\n" + inv(pred, "before")
		body += "tas_editor_seek %d\n@wait editor edit\n" % finish + inv(pred, "after")
		text = "@log llt test begin\n@timeout 1200\n@wait_menu\n" + sec(pred, body)
		lives = []
		for k, pace in enumerate(paces, 1):
			name = "%s%s%s_v%s%d_%d" % (tag, row, w, pace[0], proc, k)
			lives.append((name, pace))
			if pace == "real":
				body = ("tas_editor_verify_pace real\ntas_editor_verify\n@wait editor live\n@wait_ms 5000\n@actor\n@wait_ms 12500\n"
					"@actor\n" + inv(name, "after") + "@wait editor edit\ntas_editor_dump\ntas_editor_export_trace llt_%s live\n" % name)
			else:
				body = ("tas_editor_verify_pace fast\ntas_editor_verify\n@wait editor edit\ntas_editor_dump\n"
					"tas_editor_export_trace llt_%s live\ntas_editor_verify_pace real\n" % name)
			text += sec(name, body)
		text += "tas_editor_verify_pace real\ntas_editor_close discard\n@wait_menu\n@log llt test end\n@flush\nquit\n"
		stale("llt_" + pred, *["llt_" + n for n, _ in lives])
		r = go("%sllt_e_%s%s%d" % (tag, row, w, proc), text, w, 900 + 200 * len(paces))
		secs = sections(r.log_lines)
		pl = secs.get(pred, [])
		paths = [m for m in (PATH_LINE.match(l) for l in pl) if m]
		recog = [m.group(1) for m in (RECOGNISED.match(l) for l in pl) if m]
		nts = notices(pl)
		before = inventories(pl, "before")
		after = inventories(pl, "after")
		ex = {"path_hash": paths[0].group(2) if paths else "-", "ticks": paths[0].group(1) if paths else "-",
			"status": paths[0].group(3) if paths else "-", "finish": finish, "recognised": recog[0] if recog else "-",
			"notices": "|".join("%d:%d:%s" % (t, u, rs[:60]) for t, u, rs in nts),
			"corpse_before": inv_text(before, CORPSE), "actor_before": inv_text(before, 0),
			"corpse_pred_after": inv_text(after, CORPSE), "actor_pred_after": inv_text(after, 0)}
		dp = record(row, w, "pred", proc, pred, keep("llt_" + pred), pl, verdict_of(pl), table_last(pl), None, ex)
		dp["path_hash"] = ex["path_hash"]
		dp["recognised"] = ex["recognised"]
		dp["notices"] = nts
		dp["inv_before"], dp["inv_after"] = before, after
		dp["jump_table"] = table_last(pl)
		dp["info"] = info
		out_lives = []
		for name, pace in lives:
			ll = secs.get(name, [])
			lt = keep("llt_" + name)
			ia = inventories(ll, "after")
			off = st_offset(ll)
			ex = {"side_contacts": side_contacts(ll, off) if pace == "real" else "-"}
			if pace == "real":
				ex["corpse_after"] = inv_text(ia, CORPSE)
				ex["actor_after"] = inv_text(ia, 0)
			d = record(row, w, "live_" + pace, proc, name, lt, ll, verdict_of(ll), None, None, ex)
			d["inv_after"] = ia if pace == "real" else None
			out_lives.append(d)
		return dp, out_lives

	def c1(row, w, proc, loads, attempt=1, variant=None, inputs=(), label="", wait_ms=55000):
		"""C1 of world w: loads menu loads of the project save with autostart; inputs = tas_test_input commands queued
		before each load (the queue cleared first)."""
		info = install_world(w, variant)
		save = save_of(w)
		names = []
		text = "@log llt test begin\n@timeout 900\n@wait_menu\n"
		for i in range(1, loads + 1):
			name = "%s%s%s%s_c1p%d_m%d%s" % (tag, row, w, label, proc, i, "" if attempt == 1 else "_t%d" % attempt)
			names.append(name)
			queue = "".join(c + "\n" for c in (["tas_test_input clear"] + list(inputs))) if inputs else ""
			body = ("disconnect\n@wait_menu\n" if i > 1 else "") + queue + "tas_trace llt_%s\n@conditions lltc_%s\n" % (name, name) \
				+ "start server(%s/single/alife/load) client(localhost)\n@wait_script_start\n" % save \
				+ "@wait_ms 5000\n@actor\n@wait_ms %d\ntas_replayer_stop\n@wait_frames 10\n@actor\n" % wait_ms + inv(name, "after")
			text += sec(name, body)
		text += "@log llt test end\n@flush\nquit\n"
		stale(*(["llt_" + n for n in names] + ["lltc_" + n for n in names]))
		r = go("%sllt_c1_%s%s%s%d%s" % (tag, row, w, label, proc, "" if attempt == 1 else "_t%d" % attempt), text, w,
			300 + 150 * loads)
		secs = sections(r.log_lines)
		out_runs = []
		for name in names:
			ll = secs.get(name, [])
			hit, drops = conditions_hit(keep("lltc_" + name))
			ia = inventories(ll, "after")
			ex = {"side_contacts": side_contacts(ll, st_offset(ll)), "health_drops": drops,
				"corpse_after": inv_text(ia, CORPSE), "actor_after": inv_text(ia, 0)}
			d = record(row, w, "c1", proc, name, keep("llt_" + name), ll, "-", None, hit, ex)
			d["inv_after"] = ia
			d["info"] = info
			out_runs.append(d)
		return out_runs

	def c2(row, w, proc, attempt=1, variant=None, base_world=None, pre="", label="", wait_ms=55000):
		"""C2 of world w (the base of base_world, default w): pre = harness lines run on Military before the move to the changer
		(t10h's sprint); the private tas_startworld_<script>.sav the run writes is kept in LLT_OUT as sw_<run>.sav."""
		spec = WORLDS[base_world or w]
		info = install_world(w, variant)
		remove_private(quick, auto, "all")
		for ext in (".sav", ".dds"):
			s = os.path.join(user_saves, spec["make"] + ext)
			if os.path.isfile(s):
				add_file(s, os.path.join(saves, spec["base_copy"] + ext))
		name = "%s%s%s%s_c2p%d%s" % (tag, row, w, label, proc, "" if attempt == 1 else "_t%d" % attempt)
		startworld = "tas_startworld_" + save_of(w)
		remove_private(startworld)
		body = "start server(%s/single/alife/load) client(localhost)\n" % spec["base_copy"] \
			+ "@wait_level\n@wait_ms 2000\n@actor\n" + pre \
			+ "tas_replayer_exec \"waitPH(30000);\"\n@move_to %s\n@wait_script\n" % CHANGER \
			+ "tas_trace llt_%s\n@conditions lltc_%s\n@wait_script_start\n" % (name, name) \
			+ "@wait_ms 5000\n@actor\n@wait_ms %d\ntas_replayer_stop\n@wait_frames 10\n@actor\n" % wait_ms + inv(name, "after") \
			+ "@log llt qs %s\n@flush\n@wait_ms 2500\n" % name
		text = "@log llt test begin\n@timeout 600\n@wait_menu\n" + sec(name, body) + "@log llt test end\n@flush\nquit\n"
		grabbed = {}

		def grab():
			for src, prefix in ((quick, "qs_"), (auto, "as_")):
				for ext in (".sav", ".dds"):
					p = os.path.join(saves, src + ext)
					if os.path.isfile(p):
						copy_out(p, prefix + name + ext)
			q = os.path.join(out, "qs_" + name + ".sav")
			grabbed["qs"] = fnv1a_file(q) if os.path.isfile(q) else "-"
			grabbed["qs_md5"] = md5(q) if os.path.isfile(q) else "-"
			sw = os.path.join(saves, startworld + ".sav")
			grabbed["sw_md5"] = md5(sw) if os.path.isfile(sw) else "-"
			if os.path.isfile(sw):
				copy_out(sw, "sw_" + name + ".sav")
		stale("llt_" + name, "lltc_" + name)
		r = go("%sllt_c2_%s%s%s%d%s" % (tag, row, w, label, proc, "" if attempt == 1 else "_t%d" % attempt), text, w, 400,
			on_line={"[tas_test] llt qs %s" % name: grab})
		remove_private(quick, auto, "all")
		grabbed["sw_after"] = os.path.isfile(os.path.join(saves, startworld + ".sav"))
		remove_private(startworld)
		ll = sections(r.log_lines).get(name, [])
		hit, drops = conditions_hit(keep("lltc_" + name))
		ia = inventories(ll, "after")
		ex = {"side_contacts": side_contacts(ll, st_offset(ll)), "health_drops": drops, "inplace_qs": grabbed.get("qs", "-"),
			"corpse_after": inv_text(ia, CORPSE), "actor_after": inv_text(ia, 0)}
		d = record(row, w, "c2:" + spec["make"], proc, name, keep("llt_" + name), ll, "-", None, hit, ex)
		d["inv_after"] = ia
		d["info"] = info
		d["grabbed"] = dict(grabbed)
		return d

	# ---- judging ------------------------------------------------------------------------------

	def diff_text(d, ref):
		if ref is None or not ref["trace"].exists or not d["trace"].exists:
			return "no trace"
		fd = first_diff(d["trace"], ref["trace"], finish)
		# Two traces that end together before the finish (world F: the script ends at 1697) and agree on every record.
		if fd is not None and d["trace"].records == ref["trace"].records and "missing in both" in fd[1]:
			return "identical"
		return "identical" if fd is None else fd[1]

	def lost_to_hit(d, ref):
		"""True when the true run d left the reference path first at or after its first hit."""
		if d["hit"] is None or ref is None or not d["trace"].exists or not ref["trace"].exists:
			return False
		fd = first_diff(d["trace"], ref["trace"], finish)
		return fd is not None and fd[0] >= d["hit"]

	def judge(d, ok, good, bad):
		d["status"] = "PASS" if ok else "FAIL"
		d["reason"] = good if ok else bad

	def info(d, text):
		d["status"] = "INFO"
		d["reason"] = text

	def true_runs_t0(w, kind, pinned, pred, refs, proc):
		"""C1 (kind c1) or C2 of world w with up to tries attempts while a run is lost to a hit; returns the last runs."""
		for attempt in range(1, tries + 1):
			runs = c1("t0", w, proc, 1, attempt) if kind == "c1" else [c2("t0", w, proc, attempt)]
			lost = []
			for d in runs:
				ref = refs.get(w) or pred
				d["extra"]["vs_pred"] = diff_text(d, pred) if pred else "-"
				if d["hash"] == pinned:
					refs.setdefault(w, d)
					judge(d, True, "trace %s" % pinned, "")
				elif lost_to_hit(d, ref):
					info(d, "lost to a hit at st %s (first difference %s); attempt %d of %d" % (d["hit"], diff_text(d, ref), attempt, tries))
					lost.append(d)
				else:
					judge(d, False, "", "trace %s, expected %s (vs reference: %s; hit %s)" % (d["hash"], pinned, diff_text(d, ref),
						d["hit"] if d["hit"] is not None else "-"))
			for d in runs:
				if d in lost and attempt == tries:
					judge(d, False, "", "lost to a hit at st %s in every one of %d attempts" % (d["hit"], tries))
				emit(d)
			if not lost:
				return

	def row_t0(w):
		refs = {}
		for proc in range(1, procs + 1):
			if w == "UP":
				true_runs_t0(w, "c2", HASH_U, None, refs, proc)
				continue
			dp, lives = editor("t0", w, proc, ("real", "fast"))
			ex = dp["extra"]
			if w == "U":
				judge(dp, dp["path_hash"] == HASH_PRED, "prediction %s" % HASH_PRED, "prediction %s, expected %s" % (dp["path_hash"], HASH_PRED))
			elif w == "V":
				judge(dp, dp["path_hash"] == HASH_PRED and dp["recognised"] == HASH_PRED, "prediction %s stored and recognised" % HASH_PRED,
					"prediction %s recognised %s, expected %s stored and recognised" % (dp["path_hash"], dp["recognised"], HASH_PRED))
			else:
				info(dp, "prediction %s ticks %s notices %s" % (dp["path_hash"], ex["ticks"], ex["notices"] or "-"))
			emit(dp)
			for d in lives:
				d["extra"]["vs_pred"] = diff_text(d, dp)
				if w == "U" and d["side"] == "live_real":
					judge(d, d["verdict"] == "DIFFERS@1375:vel.x", "verify DIFFERS at 1375 vel.x (baseline RED)",
						"verify %s, expected DIFFERS@1375:vel.x" % d["verdict"])
				elif w == "V":
					judge(d, d["verdict"] == "VERIFIED", "verify VERIFIED", "verify %s, expected VERIFIED" % d["verdict"])
				else:
					info(d, "verify %s; live vs prediction: %s" % (d["verdict"], d["extra"]["vs_pred"]))
				if w == "D" and d["side"] == "live_real":
					d["extra"].update(loot_facts(dp, d))
				emit(d)
			if w in ("U", "V"):
				true_runs_t0(w, "c1", HASH_U if w == "U" else HASH_V, dp, refs, proc)
			else:
				for d in c1("t0", w, proc, 1):
					live = [x for x in lives if x["side"] == "live_real"]
					d["extra"]["vs_pred"] = diff_text(d, dp)
					d["extra"]["vs_live"] = diff_text(d, live[0]) if live else "-"
					if w == "D":
						d["extra"].update(loot_facts(dp, d))
					info(d, "C1 trace %s; vs live: %s" % (d["hash"], d["extra"]["vs_live"]))
					emit(d)

	def loot_facts(dp, d):
		"""World D: did the loot happen (items left the corpse), how many, the inventories afterwards."""
		b = dp["inv_before"].get(CORPSE)
		a = (d.get("inv_after") or {}).get(CORPSE)
		if b is None or a is None:
			return {"loot": "unknown (corpse dump missing)"}
		moved = b[1] - a[1]
		return {"loot_opened": "yes" if moved > 0 else "no(no item left the corpse)", "items_moved": moved,
			"corpse_count": "%d->%d" % (b[1], a[1])}

	t1a_refs = {}			# t1a: world -> the prediction of its first process (the world's reference)
	t1a_done = set()		# t1a: the cross-world lines already given

	def t1a_cross():
		"""t1a with tas_hardreload_entry_poses 1, once both worlds ran: the check U == UP (trace and last jump of the two
		references) and the INFO line U vs F (equal, or the first differing tick and field with both start_actor keys)."""
		if entry_poses() != "1":
			return
		if "U" in t1a_refs and "UP" in t1a_refs and "U==UP" not in t1a_done:
			t1a_done.add("U==UP")
			a, b = t1a_refs["U"], t1a_refs["UP"]
			vs = diff_text(b, a)
			ja, jb = a["jump_table"], b["jump_table"]
			ok = vs == "identical" and ja is not None and ja == jb
			text = "%s t1a U == UP (%s=1): trace %s / %s (%s), last jump %s / %s" % (NAME, ENTRY_POSES, a["hash"], b["hash"], vs,
				ja or "-", jb or "-")
			print("[llt] %s %s" % ("PASS" if ok else "FAIL", text), flush=True)
			checks.append((ok, text))
		if "U" in t1a_refs and "F" in t1a_refs and "UvsF" not in t1a_done:
			t1a_done.add("UvsF")
			a, b = t1a_refs["U"], t1a_refs["F"]
			vs = diff_text(a, b)
			keys = dict((w_, script_keys(keys_text.get(w_, "")).get("start_actor", "-")) for w_ in ("U", "F"))
			if vs == "identical":
				text = "U vs F: equal (trace %s / %s, last jump %s / %s)" % (a["hash"], b["hash"], a["jump_table"] or "-",
					b["jump_table"] or "-")
			else:
				text = "U vs F: first difference %s; start_actor U %s, F %s" % (vs, keys["U"], keys["F"])
			print("[llt] row=t1a INFO %s" % text, flush=True)		# recorded, not a check (plan 5.3)
			with open(summary, "a") as f:
				f.write("\t".join(("t1a", "U|F", "cross", "1", "-", a["hash"] + "|" + b["hash"], "-", "-", "-", "-", "-", "-", "-",
					stamp, "INFO", text.replace("\t", " "), "")) + "\n")

	def row_t1a(w):
		ref_pred = None			# F, D: the prediction of the first process is the reference of every run
		inv_sets = []			# D: (run, corpse multiset)
		variant = None			# LLT_T1A_KEYS: the script text with the start keys of an editor Save
		no_finish = False		# the Save wrote start keys and an empty run_hash (its prediction has no finish)
		# tas_hardreload_entry_poses 1: U and UP are built by a hard job into the entry world (no saved pose on the corpse,
		# fresh bodies as in F): judged as F is. 0: the old reload world (DC35C5E3, 14.484|11.019).
		entry_new = w in ("U", "UP") and entry_poses() == "1"
		if t1a_keys:
			if not need_keys("t1a", w, 1):
				checks.append((False, "%s t1a: the editor Save of %s wrote no start keys" % (NAME, w)))
				return
			variant = {"text": keys_text[w]}
			no_finish = not script_keys(keys_text[w]).get("run_hash")
		for proc in range(1, procs + 1):
			dp, lives = editor("t1a", w, proc, ("real", "real", "fast"), variant)
			truth = c1("t1a", w, proc, 2, variant=variant)
			if w in ("U", "UP"):
				truth.append(c2("t1a", w, proc, variant=variant))
			if ref_pred is None:
				ref_pred = dp
			pinned, jump = {"U": (HASH_U, JUMP_U), "UP": (HASH_U, JUMP_U), "V": (HASH_V, JUMP_V)}.get(w, (None, None))
			if entry_new:		# U/UP with the keeper on: a new world, judged as F (no pinned trace or jump)
				pinned, jump = None, None
			# prediction
			if pinned:
				ok = dp["hash"] == pinned and dp["jump_table"] == jump
				judge(dp, ok, "prediction trace %s, jump table %s" % (pinned, jump),
					"prediction trace %s jump table %s, expected %s %s" % (dp["hash"], dp["jump_table"], pinned, jump))
			else:
				same = diff_text(dp, ref_pred)
				ok = same == "identical"
				fails = []
				if not ok:
					fails.append("prediction vs proc 1: %s" % same)
				if w == "D":
					unv = [n for n in dp["notices"] if LOOT_TICKS[0] <= n[0] <= LOOT_TICKS[1] and n[1]]
					if unv:
						fails.append("unvouching notice at the loot: %s" % "; ".join("%d %s" % (t, r) for t, _, r in unv))
				judge(dp, not fails, "prediction %s (trace %s)" % (dp["path_hash"], dp["hash"]), "; ".join(fails))
			emit(dp)
			if w == "D":
				inv_sets.append((dp["run"], corpse_multiset(dp["inv_after"])))
			for d in lives + truth:
				fails = []
				vs = diff_text(d, dp)
				d["extra"]["vs_pred"] = vs
				if pinned and d["hash"] != pinned:
					fails.append("trace %s, expected %s" % (d["hash"], pinned))
				if vs != "identical":
					fails.append("vs prediction: %s" % vs)
				if not pinned:
					vr = diff_text(d, ref_pred)
					if vr != "identical":
						fails.append("vs prediction of proc 1: %s" % vr)
				if d["side"].startswith("live") and d["verdict"] != "VERIFIED":
					fails.append("verify %s" % d["verdict"])
				want_jump = jump or ref_pred["jump_table"]
				got = [j for j in (d["jump_speedo"], d["jump_trace"]) if j]
				if not got or any(j != want_jump for j in got):
					fails.append("last jump speedometer %s trace %s, expected %s" % (d["jump_speedo"] or "-", d["jump_trace"] or "-", want_jump))
				# F: the save's objects are offline (no saved pose), so its pass line counts them "not comparable".
				start_ok = ("pass", "notcomparable") if w == "F" or entry_new else ("pass",)
				if t1a_keys and (d["side"] == "c1" or d["side"].startswith("c2")) and d["start"] not in start_ok:
					fails.append("start check %s, expected pass: %s" % (d["start"], start_info(d["lines"])[:200]))
				# Plan step S8 (R): every true run with the keys prints the run-check equal line; a Save whose prediction has no
				# finish (start keys, run_hash empty) prints the not-checked line of review 1, finding 2.
				if t1a_keys and (d["side"] == "c1" or d["side"].startswith("c2")):
					if no_finish:
						if d["runchk"] != "notchecked" or not d["runchk_line"].endswith(": " + RUN_NO_FINISH):
							fails.append("run check %s, expected the no-finish line: %s" % (d["runchk"], d["runchk_line"][:200]))
					elif d["runchk"] != "equal":
						fails.append("run check %s, expected equal: %s" % (d["runchk"], d["runchk_line"][:200]))
				if w == "D" and d.get("inv_after") is not None:
					inv_sets.append((d["run"], corpse_multiset(d["inv_after"])))
				if w == "F" and fails and f_fallback:
					fb = [n for n in ref_pred["notices"] if LOOT_TICKS[0] <= n[0] <= LOOT_TICKS[1]
						and "no saved pose" in n[2] and "rad_stalker_dead" in n[2]]
					c1_ref = [t for t in truth if t["side"] == "c1"]
					live_eq = d["side"] == "c1" or (c1_ref and diff_text(d, c1_ref[0]) == "identical")
					if fb and live_eq:
						fails = []
						d["extra"]["fallback"] = "A5 notice at %d, live == C1" % fb[0][0]
				hit = "" if d["hit"] is None else " (hit at st %s)" % d["hit"]
				judge(d, not fails, "trace %s, %s%s" % (d["hash"], "VERIFIED" if d["side"].startswith("live") else "equal", hit),
					"; ".join(fails) + hit)
				emit(d)
		if ref_pred is not None:
			t1a_refs[w] = ref_pred
			t1a_cross()
		if w == "D":
			sets = set(s for _, s in inv_sets)
			ok = len(sets) == 1 and None not in sets
			checks.append((ok, "%s t1a D corpse items (section, rounds) equal in prediction, live and C1 (%d dumps, %d distinct)"
				% (NAME, len(inv_sets), len(sets))))
			if not ok:
				for run_name, s in inv_sets:
					print("[llt]   D corpse %s: %s" % (run_name, s), flush=True)

	# ---- rows t3, t4, t5, t8 (plan S1 test tools) ---------------------------------------------

	def editor_light(row, w, proc, label, variant, lives):
		"""One editor game: pred (open, hash, jump table, notices, prediction trace), then one verify per (pace, inputs)
		of lives, the tas_test_input commands queued (queue cleared first) before its verify. Returns (pred, [lives])."""
		info = install_world(w, variant)
		save = save_of(w)
		pred = "%s%s%s%s_pred%d" % (tag, row, w, label, proc)
		body = ("tas_editor_open %s\n@wait editor edit\ntas_editor_dump\ntas_editor_hash\ntas_editor_stats jumps\ntas_editor_notices\n"
			"tas_editor_export_trace llt_%s\n@flush\n" % (save, pred))
		text = "@log llt test begin\n@timeout 1500\n@wait_menu\n" + sec(pred, body)
		names = []
		for k, (pace, inputs) in enumerate(lives, 1):
			name = "%s%s%s%s_v%s%d_%d" % (tag, row, w, label, pace[0], proc, k)
			names.append((name, pace))
			queue = "".join(c + "\n" for c in (["tas_test_input clear"] + list(inputs))) if inputs else ""
			wait = "@wait editor live\n@wait editor edit\n" if pace == "real" else "@wait editor edit\n"
			body = queue + "tas_editor_verify_pace %s\ntas_editor_verify\n%stas_editor_dump\ntas_editor_export_trace llt_%s live\n" \
				"tas_editor_verify_pace real\n" % (pace, wait, name)
			text += sec(name, body)
		text += "tas_editor_verify_pace real\ntas_editor_close discard\n@wait_menu\n@log llt test end\n@flush\nquit\n"
		stale("llt_" + pred, *["llt_" + n for n, _ in names])
		r = go("%sllt_e_%s%s%s%d" % (tag, row, w, label, proc), text, w, 600 + 300 * len(lives))
		secs = sections(r.log_lines)
		pl = secs.get(pred, [])
		paths = [m for m in (PATH_LINE.match(l) for l in pl) if m]
		nts = notices(pl)
		ex = {"path_hash": paths[0].group(2) if paths else "-", "status": paths[0].group(3) if paths else "-",
			"notices": "|".join("%d:%d:%s" % (t, u, rs[:60]) for t, u, rs in nts)}
		dp = record(row, w, "pred", proc, pred, keep("llt_" + pred), pl, verdict_of(pl), table_last(pl), None, ex)
		dp["path_hash"], dp["notices"], dp["info"] = ex["path_hash"], nts, info
		out_lives = []
		for name, pace in names:
			ll = secs.get(name, [])
			out_lives.append(record(row, w, "live_" + pace, proc, name, keep("llt_" + name), ll, verdict_of(ll), None, None, {}))
		return dp, out_lives

	def trace_eq(a, b):
		"""'identical (n)' when traces a and b agree on every record both have (at least 1700 of them), else the text."""
		if not a["trace"].exists or not b["trace"].exists:
			return "no trace"
		n = min(len(a["trace"].rows), len(b["trace"].rows))
		fd = first_diff(a["trace"], b["trace"], n)
		if fd is not None:
			return fd[1]
		if n < 1700:
			return "only %d records in common" % n
		return "identical (%d)" % n

	def is_eq(text):
		return text.startswith("identical")

	def ev_eq(a, b, kinds):
		ok, text, _, _ = evc.compare_lines(a["lines"], b["lines"], kinds=set(kinds), program_only=True)
		return "equal" if ok else text.splitlines()[0]

	def base_store(row, key, values):
		baselines.setdefault(row, {})[key] = values

	def need_base(row):
		b = baseline_in(row)
		return b, (None if b is not None else "needs LLT_BASELINE_IN (no %s)" % os.path.join(base_in or "<unset>",
			"llt_%s.json" % row))

	def row_t3(w):
		for name, variant in T3_VARIANTS:
			if name not in t3_names:
				continue
			for proc in range(1, procs + 1):
				dp, lives = editor_light("t3", w, proc, "_" + name, variant, [("real", [])])
				truth = c1("t3", w, proc, 1, variant=variant, label="_" + name)
				live = lives[0] if lives else None
				for d in [dp] + lives + truth:
					ans, dec = double_click_answer(d["events"], 1)
					d["extra"].update({"variant": name, "transfers": len(transfers(d["events"])), "af": ans, "dbclick": dec})
				dp["extra"]["vs_live"] = trace_eq(dp, live) if live else "-"
				for d in truth:
					d["extra"]["vs_pred"] = trace_eq(d, dp)
					d["extra"]["vs_live"] = trace_eq(d, live) if live else "-"
					d["extra"]["ev_inv_vs_live"] = ev_eq(d, live, evc.SUBSETS["inv"]) if live else "-"
				if live:
					live["extra"]["vs_pred"] = trace_eq(live, dp)
				for d in [dp] + lives + truth:
					base_store("t3", "%s/%s/%d" % (name, d["side"], proc), {"hash": d["hash"], "recs": d["recs"],
						"transfers": d["extra"]["transfers"], "af": d["extra"]["af"]})
					if base_out:
						info(d, "baseline %s: trace %s transfers %s af %s" % (name, d["hash"], d["extra"]["transfers"], d["extra"]["af"]))
					elif d["side"] == "pred":
						ok = live is not None and is_eq(dp["extra"]["vs_live"])
						judge(d, ok, "%s: prediction == live (%s)" % (name, dp["extra"]["vs_live"]),
							"%s: prediction vs live: %s" % (name, dp["extra"]["vs_live"]))
					elif d["side"] == "c1":
						ok = is_eq(d["extra"]["vs_pred"]) and is_eq(d["extra"]["vs_live"])
						judge(d, ok, "%s: C1 == prediction == live" % name,
							"%s: C1 vs prediction: %s; vs live: %s" % (name, d["extra"]["vs_pred"], d["extra"]["vs_live"]))
					else:
						ok = is_eq(d["extra"]["vs_pred"])
						judge(d, ok, "%s: live == prediction" % name, "%s: live vs prediction: %s" % (name, d["extra"]["vs_pred"]))
					emit(d)

	def t4_variant(gap):
		if gap == 1:
			return None
		if gap == 0:
			return {"line38": _LOOT_HEAD + "cursorX(45); cursorY(360);mouse1click;mouse1click;waitPH(1);inventory"}
		return {"line38": _LOOT_HEAD + "cursorX(45); cursorY(360);mouse1click;waitPH(%d);mouse1click;inventory" % gap}

	def row_t4(w):
		for gap in t4_gaps:
			for proc in range(1, procs + 1):
				label = "_g%d" % gap
				dp, lives = editor_light("t4", w, proc, label, t4_variant(gap), [("real", []), ("fast", [])])
				truth = c1("t4", w, proc, 1, variant=t4_variant(gap), label=label)
				sides = [dp] + lives + truth
				answers = {}
				for d in sides:
					ans, dec = double_click_answer(d["events"], gap)
					d["extra"].update({"gap": gap, "answer": ans, "dbclick": dec})
					answers[d["side"]] = ans
				rt = [n for n in dp["notices"] if REALTIME_NOTICE in n[2]]
				dp["extra"]["realtime_notices"] = "|".join("%d:%d" % (t, u) for t, u, _ in rt) or "none"
				for d in sides:
					base_store("t4", "g%d/%s/%d" % (gap, d["side"], proc), {"answer": d["extra"]["answer"],
						"dbclick": d["extra"]["dbclick"], "hash": d["hash"]})
				base_store("t4", "g%d/notices/%d" % (gap, proc), dp["extra"]["realtime_notices"])
				answer_text = " ".join("%s=%s" % (s, a) for s, a in answers.items())
				for d in sides:
					if base_out:
						info(d, "baseline gap %d: answer %s dbclick %s (%s)" % (gap, d["extra"]["answer"], d["extra"]["dbclick"], answer_text))
					elif iso:
						ok = d["extra"]["answer"] != "-" and d["extra"]["answer"] == dp["extra"]["answer"]
						judge(d, ok, "gap %d switch 1: answer %s on every side" % (gap, d["extra"]["answer"]),
							"gap %d switch 1: answer %s, prediction %s (%s)" % (gap, d["extra"]["answer"], dp["extra"]["answer"], answer_text))
					elif d["side"] == "pred":
						fails = []
						if dp["extra"]["answer"] == "-":
							fails.append("no frozen answer (no inventory events in the prediction)")
						if gap == 0:
							if rt:
								fails.append("notice '%s' at gap 0: %s" % (REALTIME_NOTICE, dp["extra"]["realtime_notices"]))
						else:
							want = 0 if gap in T4_WARN_GAPS else 1
							lo, hi = LOOT_WINDOW[0], 1375 + gap + 1
							got = [n for n in rt if lo <= n[0] <= hi and n[1] == want]
							if gap == 1:
								got = [n for n in got if n[0] == T4_OWN_TICK]
							if not got:
								fails.append("no notice '%s' with unvouching=%d%s (seen: %s)" % (REALTIME_NOTICE, want,
									" at st %d" % T4_OWN_TICK if gap == 1 else " at st %d-%d" % (lo, hi), dp["extra"]["realtime_notices"]))
						judge(d, not fails, "gap %d switch 0: frozen answer %s, notices %s" % (gap, dp["extra"]["answer"],
							dp["extra"]["realtime_notices"]), "gap %d switch 0: %s" % (gap, "; ".join(fails)))
					else:
						info(d, "gap %d switch 0: answer %s dbclick %s" % (gap, d["extra"]["answer"], d["extra"]["dbclick"]))
					emit(d)

	def row_t5(w):
		base, base_missing = (None, None) if base_out else need_base("t5")
		for name, inputs in T5_VARIANTS:
			if name not in t5_names:
				continue
			for proc in range(1, procs + 1):
				label = "_" + name
				dp, lives = editor_light("t5", w, proc, label, None, [("real", inputs), ("real", inputs)])
				truth = c1("t5", w, proc, 1, inputs=inputs, label=label)
				for d in [dp] + lives + truth:
					ntr = len(transfers(d["events"]))
					cur, at = first_press(d["events"])
					delivered = sum(1 for l in d["lines"] if l.startswith("[tas_test] input ") and " delivered=" in l)
					d["extra"].update({"variant": name, "transfers": ntr, "fired": int(ntr >= T5_FIRED_MIN),
						"first_press": "%s@%s" % (cur, at), "delivered": delivered})
					base_store("t5", "%s/%s/%d/%s" % (name, d["side"], proc, d["run"][-1]), {"hash": d["hash"],
						"fired": d["extra"]["fired"], "transfers": ntr, "first_press": d["extra"]["first_press"]})
				emit_info = bool(base_out)
				dp["extra"]["vs_live1"] = trace_eq(dp, lives[0]) if lives else "-"
				if emit_info:
					info(dp, "baseline %s: prediction %s" % (name, dp["path_hash"]))
				else:
					info(dp, "%s: prediction %s (not judged in t5)" % (name, dp["path_hash"]))
				emit(dp)
				pinned = HASH_U if w in ("U", "UP") else None
				for k, d in enumerate(lives):
					if emit_info:
						info(d, "baseline %s live %d: trace %s fired %d (%d transfers), first press %s, %d records delivered" % (
							name, k + 1, d["hash"], d["extra"]["fired"], d["extra"]["transfers"], d["extra"]["first_press"],
							d["extra"]["delivered"]))
					else:
						fails = []
						if not d["extra"]["fired"]:
							fails.append("Take All did not fire (%d transfers)" % d["extra"]["transfers"])
						if pinned and d["hash"] != pinned:
							fails.append("trace %s, expected %s" % (d["hash"], pinned))
						if k == 1 and iso:
							cur0, at0 = first_press(lives[0]["events"])
							cur1, at1 = first_press(d["events"])
							if cur1 != "512.0,384.0" or at1 != at0:
								fails.append("second live run's first press %s@%s, expected 512.0,384.0@%s (first run)" % (cur1, at1, at0))
						judge(d, not fails, "%s live %d: Take All fired, trace %s" % (name, k + 1, d["hash"]), "%s live %d: %s" % (
							name, k + 1, "; ".join(fails)))
					emit(d)
				for d in truth:
					row_vals = (d["hash"], d["extra"]["fired"], d["extra"]["transfers"])
					if emit_info:
						info(d, "baseline %s C1: trace %s fired %d (%d transfers)" % ((name,) + row_vals))
					elif iso:
						judge(d, bool(d["extra"]["fired"]), "%s C1 switch 1: Take All fired" % name,
							"%s C1 switch 1: Take All did not fire (%d transfers)" % (name, d["extra"]["transfers"]))
					elif base is None:
						judge(d, False, "", "%s C1 switch 0: %s" % (name, base_missing))
					else:
						rows_b = [(v["hash"], v["fired"], v["transfers"]) for k2, v in sorted(base.items())
							if k2.startswith("%s/c1/" % name)]
						judge(d, row_vals in rows_b, "%s C1 switch 0: equals the S1 baseline row %s" % (name, row_vals),
							"%s C1 switch 0: %s, S1 baseline %s" % (name, row_vals, sorted(set(rows_b)) or "none"))
					emit(d)

	# ---- rows t6, t6f (plan step S4: A3a, the epoch rule) ---------------------------------------

	def hash_steps(lines):
		"""[(label, path hash)] of the t6 / t6f game: each "@log llt t6 step <label>" followed by a path line."""
		out, label = [], None
		for l in lines:
			m = re.match(r"^\[tas_test\] llt t6 step (\S+)", l)
			if m:
				label = m.group(1)
				continue
			p = PATH_LINE.match(l)
			if p and label is not None:
				out.append((label, p.group(2)))
				label = None
		return out

	def step(label, commands):
		return "@log llt t6 step %s\n%s@wait editor edit\ntas_editor_dump\n@flush\n" % (label, commands)

	def row_t6(w):
		for proc in range(1, procs + 1):
			info_text = install_world(w)
			save = save_of(w)
			text0 = script_text(w)
			removed = script_text(w, {"line38": LINE38_NO_TAKE})
			tests = os.path.join(h.APPDATA, "tas_tests")
			h.install_appdata_file(os.path.join(tests, "llt_t6_removed.ltx"), removed)
			h.install_appdata_file(os.path.join(tests, "llt_t6_orig.ltx"), text0)
			name = "%st6%s_p%d" % (tag, w, proc)
			body = "tas_editor_open %s\n" % save + step("open", "")
			for k, t in enumerate(T6_SEEKS):
				body += step("seek%d_%d" % (k, t), "tas_editor_seek %d\n" % t)
			body += step("window1374", "tas_editor_seek 1374\n") + "tas_editor_dump\n"
			body += step("restore1300", "tas_editor_seek 1300\n") + step("end_after_restore", "tas_editor_seek 100000\n")
			body += step("edit_removed", "tas_editor_load_text llt_t6_removed.ltx\n@wait_frames 3\n@wait editor edit\ntas_editor_seek 100000\n")
			body += step("edit_readded", "tas_editor_load_text llt_t6_orig.ltx\n@wait_frames 3\n@wait editor edit\ntas_editor_seek 100000\n")
			body += "tas_editor_notices\n@log llt t6 selftest full\ntas_editor_selftest full\n@wait editor edit\n" + step("after_selftest_full", "")
			body += "@log llt t6 selftest range\ntas_editor_selftest quick 1300 1400\n@wait editor edit\n" + step("after_selftest_range", "")
			body += "tas_editor_dump\n"
			text = "@log llt test begin\n@timeout 3300\n@wait_menu\n" + sec(name, body) \
				+ "tas_editor_close discard\n@wait_menu\n@log llt test end\n@flush\nquit\n"
			r = go("%sllt_e_t6%s%d" % (tag, w, proc), text, w, 3600)
			lines = sections(r.log_lines).get(name, [])
			hs = hash_steps(lines)
			reboots = [m.groups() for m in (EPOCH_REBOOT.match(l) for l in lines) if m]
			mism = [l for l in lines if "checkpoint mismatch" in l]
			selft = [m.groups() for m in (SELFTEST_LINE.match(l) for l in lines) if m]
			# the two self-tests: the E lines before / after the "llt t6 selftest range" mark
			cut = next((i for i, l in enumerate(lines) if l.startswith("[tas_test] llt t6 selftest range")), len(lines))
			full_e = [m.groups() for m in (SELFTEST_LINE.match(l) for l in lines[:cut]) if m]
			range_e = [m.groups() for m in (SELFTEST_LINE.match(l) for l in lines[cut:]) if m]
			fails = []
			h0 = hs[0][1] if hs else None
			if not hs or hs[0][0] != "open":
				fails.append("no path hash after the open")
			unstable = [(lb, hv) for lb, hv in hs if lb != "edit_removed" and hv != h0]
			if unstable:
				fails.append("path hash not stable: %s (open %s)" % (", ".join("%s=%s" % x for x in unstable[:6]), h0))
			if mism:
				fails.append("%d checkpoint mismatch lines: %s" % (len(mism), mism[0][:160]))
			if not reboots:
				fails.append("no 'epoch rule: reboot' line")
			for label, es in (("full", full_e), ("range", range_e)):
				for e in ("E2", "E3"):
					got = [x for x in es if x[0] == e]
					if not got or got[-1][1] != "PASS":
						fails.append("selftest %s %s %s" % (label, e, (got[-1][1] + got[-1][2][:120]) if got else "missing"))
			removed_hash = [hv for lb, hv in hs if lb == "edit_removed"]
			ex = {"path_hash": h0 or "-", "hashes": len(hs), "removed_click_hash": removed_hash[0] if removed_hash else "-",
				"epoch_reboots": len(reboots), "reboot_for": "|".join("%s@%s:%s>%s" % (x[3], x[2], x[0], x[1]) for x in reboots[:40]),
				"selftest": "|".join("%s:%s" % (x[0], x[1]) for x in selft), "mismatches": len(mism), "world": info_text[:60]}
			d = record("t6", w, "pred", proc, name, None, lines, "-", None, None, ex)
			judge(d, not fails, "t6: %d path hashes = %s outside the edit; %d epoch reboots; E2/E3 PASS in full and in 1300..1400; 0 "
				"checkpoint mismatches" % (len(hs), h0, len(reboots)), "t6: " + "; ".join(fails))
			emit(d)

	def row_t6f(w):
		for proc in range(1, procs + 1):
			install_world(w)
			save = save_of(w)
			name = "%st6f%s_p%d" % (tag, w, proc)
			body = "tas_editor_open %s\n" % save + step("load1", "tas_editor_seek 100000\n")
			for k in (2, 3, 4):
				body += step("before_load%d" % k, "tas_editor_seek 100000\n")
				body += step("load%d_at1300" % k, "tas_editor_seek 1300\n")
				body += step("load%d" % k, "tas_editor_seek 100000\n")
			body += "tas_editor_notices\ntas_editor_export_trace llt_%s\n@flush\n" % name
			text = "@log llt test begin\n@timeout 1500\n@wait_menu\n" + sec(name, body) \
				+ "tas_editor_close discard\n@wait_menu\n@log llt test end\n@flush\nquit\n"
			stale("llt_" + name)
			r = go("%sllt_e_t6f%s%d" % (tag, w, proc), text, w, 1800)
			lines = sections(r.log_lines).get(name, [])
			hs = dict(hash_steps(lines))
			loads = [hs.get("load%d" % k) for k in (1, 2, 3, 4)]
			reboots = [m.groups() for m in (EPOCH_REBOOT.match(l) for l in lines) if m]
			rerun = [l for l in lines if "re-run differs" in l]
			mism = [l for l in lines if "checkpoint mismatch" in l]
			fails = []
			if None in loads or len(set(loads)) != 1:
				fails.append("prediction hashes after loads 1-4: %s" % ", ".join(str(x) for x in loads))
			if len(reboots) != 3:
				fails.append("%d 'epoch rule: reboot' lines, expected 3" % len(reboots))
			if rerun:
				fails.append("%d re-run differs lines: %s" % (len(rerun), rerun[0][:160]))
			if mism:
				fails.append("%d checkpoint mismatch lines: %s" % (len(mism), mism[0][:160]))
			ex = {"loads": "|".join(str(x) for x in loads), "epoch_reboots": len(reboots), "reruns": len(rerun),
				"notices": "|".join("%d:%d:%s" % (t, u, rs[:50]) for t, u, rs in notices(lines))}
			d = record("t6f", w, "pred", proc, name, keep("llt_" + name), lines, "-", table_last(lines), None, ex)
			judge(d, not fails, "t6f: prediction %s after each of 4 loads (3 epoch reboots)" % loads[0], "t6f: " + "; ".join(fails))
			emit(d)

	def row_t3w(w):
		for proc in range(1, procs + 1):
			dp, lives = editor_light("t3w", w, proc, "", None, [("real", [])])
			live = lives[0] if lives else None
			wp = window_lines(dp["events"])
			wl = window_lines(live["events"]) if live else []
			dp["extra"]["windows"] = len(wp)
			for i, l in enumerate(wp):
				print("[llt]   t3w pred %d: %s" % (i, l), flush=True)
			for i, l in enumerate(wl):
				print("[llt]   t3w live %d: %s" % (i, l), flush=True)
			fails = []
			if not any(l.startswith("st=%d open carbody " % LOOT_WINDOW[0]) for l in wp):
				fails.append("no carbody open at st %d" % LOOT_WINDOW[0])
			if not any(" open inventory " in l for l in wp):
				fails.append("no inventory open")
			if not any(" dbclick inventory " in l for l in wp):
				fails.append("no double-click decision of the inventory window")
			if not live:
				fails.append("no live run")
			elif wp != wl:
				k = next((i for i in range(max(len(wp), len(wl))) if i >= len(wp) or i >= len(wl) or wp[i] != wl[i]), 0)
				fails.append("window line %d: prediction %r, live %r" % (k, wp[k] if k < len(wp) else "-", wl[k] if k < len(wl) else "-"))
			if live:
				live["extra"]["windows"] = len(wl)
				live["extra"]["vs_pred"] = trace_eq(live, dp)
			judge(dp, not fails, "t3w: %d window lines equal to the live run's (prediction %s, notices %s)" % (len(wp), dp["path_hash"],
				dp["extra"]["notices"] or "-"), "t3w: " + "; ".join(fails))
			emit(dp)
			for d in lives:
				info(d, "t3w live: verify %s, %d window lines; trace vs prediction: %s" % (d["verdict"], len(wl), d["extra"].get("vs_pred")))
				emit(d)

	def row_t2(w):
		"""Plan T2 (step S6): the cond lines of pred, live, C1 (and C2 for U) st by st; the inventory dumps across processes."""
		dumps = []					# (run, actor list, corpse list)
		tags = {"pred": "fz", "live_real": "lv", "c1": "tr"}
		for proc in range(1, procs + 1):
			dp, lives = editor("t2", w, proc, ("real",))
			truth = c1("t2", w, proc, 1)
			if "make" in WORLDS[w]:
				truth.append(c2("t2", w, proc))
			sides = [dp] + lives + truth
			ref = cond_map(dp["events"], "fz")
			for d in sides:
				inv = d.get("inv_after") or {}
				dumps.append((d["run"], ordered_items(inv, 0), ordered_items(inv, CORPSE)))
				if d is dp:
					d["extra"]["cond_ticks"] = len(ref)
					ok = len(ref) >= 1000
					judge(d, ok, "prediction cond lines: %d ticks" % len(ref), "prediction cond lines: %d ticks (expected the whole path)" % len(ref))
					emit(d)
					continue
				tag = tags.get(d["side"], "tr")
				mine = cond_map(d["events"], tag)
				fields = COND_FIELDS if not d["side"].startswith("c2") else tuple(f for f in COND_FIELDS if f != "health")
				at, text, n = cond_compare(ref, mine, fields, finish, None, d["hit"])
				d["extra"]["cond"] = text
				fails = []
				if at is not None:
					fails.append("cond vs prediction: %s" % text)
				if n < 1000:
					fails.append("cond lines in common: %d ticks" % n)
				judge(d, not fails, "cond lines equal to the prediction (%s; %s)" % (", ".join(fields), text), "; ".join(fails))
				emit(d)
		actors = set(a for _, a, _ in dumps)
		corpses = set(c for _, _, c in dumps)
		ok = len(actors) == 1 and len(corpses) == 1 and None not in actors
		checks.append((ok, "%s t2 %s inventory dumps (actor and corpse, m_all order) equal on every side of %d processes (%d dumps; %d actor "
			"lists, %d corpse lists)" % (NAME, w, procs, len(dumps), len(actors), len(corpses))))
		if not ok:
			for run_name, a, c in dumps:
				print("[llt]   t2 %s %s actor %s corpse %s" % (w, run_name, a, c), flush=True)

	def t7_text(w, spec):
		"""World w's script text with the t7 variant's line 38 change."""
		text = script_text(w)
		lines = h.split_lines(text)
		i = LINE38_INDEX
		if len(lines) <= i or "use;" not in lines[i]:
			raise ValueError("line %d of %s is not the loot line" % (i + 1, USER_SCRIPT))
		body = lines[i].rstrip("\r\n")
		end = lines[i][len(body):]
		if "line38" in spec:
			body = spec["line38"]
		if "append38" in spec:
			body = body + spec["append38"]
		lines[i] = body + end
		return "".join(lines)

	def row_t7(w):
		"""Plan T7 (step S6, A5): the refusals give their named notice, and the live run differs in the inventory only from the
		notice tick on."""
		for name, vw, spec, cfg, want in T7_VARIANTS:
			if name not in t7_names or vw != w:
				continue
			for proc in range(1, procs + 1):
				state["cfg"] = dict(cfg)
				try:
					dp, lives = editor_light("t7", w, proc, "_" + name, {"text": t7_text(w, spec)}, [("real", [])])
				finally:
					state["cfg"] = {}
				# The not-predicted log line, one per operation with its tick, and the operation's own bit-25 mark on that
				# tick whose reason names the item (S6 gate row 3: a bit-25 sample is a new mark when its notice object
				# differs from the last one, so an operation 3 ticks after the corpse's info transfer has its own mark, and
				# the info transfer gives way to an operation of the same tick).
				logged = [(int(m.group(1)), m.group(2)) for m in (NOT_PREDICTED_LINE.match(l) for l in dp["lines"]) if m]
				hits_want = [(t, what) for t, what in logged if what.startswith(want)]
				tick = hits_want[0][0] if hits_want else None
				kind, _, item = hits_want[0][1].partition("|") if hits_want else ("", "", "")
				phrase = T7_PHRASES.get(kind, "%s '%%s'" % kind) % item
				marks = [(int(m.group(1)), int(m.group(2), 16), m.group(4)) for m in (NOTICE_LINE.match(l) for l in dp["lines"]) if m]
				with25 = [(t, r) for t, b, r in marks if b & 0x2000000 and t == tick and phrase in r]
				fails = []
				if tick is None:
					fails.append("no 'not predicted' line for %s (lines: %s)" % (want, " ".join("%d:%s" % x for x in logged) or "none"))
				elif not with25:
					fails.append("no bit-25 notice mark at tick %d naming %s (marks there: %s)" % (tick, phrase,
						" | ".join(r[:120] for t, b, r in marks if t == tick) or "none"))
				dp["extra"].update({"variant": name, "notice_tick": tick if tick is not None else "-",
					"not_predicted": " ".join("%d:%s" % x for x in logged)[:200] or "-", "mark": with25[-1][1][:160] if with25 else "-"})
				judge(dp, not fails, "%s: not predicted at tick %s (%s); mark %s" % (name, tick, want, dp["extra"]["mark"]),
					"%s: %s" % (name, "; ".join(fails)))
				emit(dp)
				ref = cond_map(dp["events"], "fz")
				for d in lives:
					fails = []
					jl = [m for m in (LIVE_JUDGE.match(l) for l in d["lines"]) if m]
					mine = cond_map(d["events"], "lv")
					at, text, n = cond_compare(ref, mine, COND_INV, None, None, d["hit"])
					d["extra"].update({"variant": name, "cond_inv": text, "judge": jl[-1].group(0)[len("[tas_editor] "):] if jl else "-"})
					if not jl:
						fails.append("no live judge line")
					if tick is None:
						fails.append("no notice tick")
					else:
						if jl and jl[-1].group(5) == "differs" and int(jl[-1].group(6)) < tick:
							fails.append("judged difference at %s %s before the notice at %d" % (jl[-1].group(6), jl[-1].group(7), tick))
						raw = int(jl[-1].group(3)) if jl else -1
						if raw >= 0 and raw < tick:
							fails.append("judge's first extra difference %d %s before the notice at %d" % (raw, jl[-1].group(4), tick))
						if at is not None and at < tick:
							fails.append("cond inventory fields differ before the notice at %d: %s" % (tick, text))
						if at is None and raw < 0:
							fails.append("the live run does not differ in the inventory after the notice (%s)" % text)
					judge(d, not fails, "%s: live differs only from tick %s on (cond: %s; judge first %s)" % (name, tick, text,
						jl[-1].group(3) if jl else "-"), "%s: %s" % (name, "; ".join(fails)))
					emit(d)

	def row_t8(w):
		if "predict0" in t8_parts:
			row_t8_predict0(w)
		if "switch0" in t8_parts:
			row_t8_switch0(w)
		if "x2" not in t8_parts:
			return
		base, base_missing = (None, None) if base_out else need_base("t8")
		multisets = []
		for proc in range(1, procs + 1):
			dp, lives = editor_light("t8", w, proc, "_x2", None, [("real", [])])
			truth = c1("t8", w, proc, 1, label="_x2")
			if "make" in WORLDS[w]:
				truth.append(c2("t8", w, proc))
			sides = [dp] + lives + truth
			bags = {}
			for d in sides:
				bags[d["side"]] = bag_at_loot(d["events"])
				d["extra"]["bag"] = bags[d["side"]] or "-"
			c1d = [d for d in truth if d["side"] == "c1"]
			looted = looted_items(c1d[0]["events"], c1d[0]["lines"], "after") if c1d else []
			ms = sorted((s, r) for _, s, r in looted)
			multisets.append(ms)
			pr_ok, pr_text = pair_rule(looted)
			base_store("t8", "x2/%d" % proc, {"looted": [[i, s, r] for i, s, r in looted], "hash": c1d[0]["hash"] if c1d else "-",
				"bags": bags})
			print("[llt]   x2 proc %d looted (id, section, rounds): %s" % (proc, " ".join("%s:%s:%s" % t for t in looted) or "none"),
				flush=True)
			bag_vals = set(bags.values())
			for d in sides:
				if d["side"] != "c1":
					if base_out:
						info(d, "baseline x2: bag %s" % d["extra"]["bag"])
					else:
						ok = len(bag_vals) == 1 and None not in bag_vals
						judge(d, ok, "x2: bag %s on every side" % d["extra"]["bag"], "x2: bag fingerprints %s" % bags)
					emit(d)
					continue
				d["extra"].update({"looted": len(looted), "pair_rule": pr_text})
				if base_out:
					info(d, "baseline x2: trace %s, %d looted items, pairs %s, bag %s" % (d["hash"], len(looted), pr_text, d["extra"]["bag"]))
				else:
					fails = []
					if w in ("U", "UP") and d["hash"] != HASH_U:
						fails.append("trace %s, expected %s" % (d["hash"], HASH_U))
					if base is None:
						fails.append(base_missing)
					else:
						b_sets = [sorted((s, r) for _, s, r in v["looted"]) for k2, v in sorted(base.items()) if k2.startswith("x2/")]
						if not b_sets or ms != [tuple(x) for x in b_sets[0]]:
							fails.append("looted (section, rounds) %s, S1 baseline %s" % (ms, b_sets[0] if b_sets else "none"))
					if not pr_ok:
						fails.append("pair rule: %s" % pr_text)
					if len(bag_vals) != 1 or None in bag_vals:
						fails.append("bag fingerprints %s" % bags)
					judge(d, not fails, "x2: trace %s, looted items as the S1 baseline, pairs %s, bag %s" % (d["hash"], pr_text,
						d["extra"]["bag"]), "x2: " + "; ".join(fails))
				emit(d)
		if base_out:
			same = len(set(tuple(m) for m in multisets)) == 1
			note("x2 baseline: looted (section, rounds) multiset %s in %d processes" % ("equal" if same else "DIFFERENT",
				len(multisets)))

	def row_t8_switch0(w):
		"""tas_replayer_ui_isolation 0 and the read-only checks off (plan T8, step S7): C1 keeps today's trace. The script
		text holds the start and run keys of an editor Save (step S10a), so the two checks would print their lines with the
		switches 1: with 0 no start-check and no run-check line may appear."""
		variant = None
		if need_keys("t8", w, 1):
			variant = {"text": keys_text[w]}
		else:
			checks.append((False, "%s t8 switch0: the editor Save of %s wrote no start keys" % (NAME, w)))
		for proc in range(1, procs + 1):
			state["cfg"] = {"tas_replayer_ui_isolation": "0", "tas_replayer_startcheck": "0", "tas_replayer_runcheck": "0"}
			try:
				truth = c1("t8", w, proc, 1, variant=variant, label="_s0")
			finally:
				state["cfg"] = {}
			for d in truth:
				d["extra"]["part"] = "switch0"
				shown = [l for l in d["lines"] if START_LINE.match(l) or START_DIFF.match(l) or RUN_LINE.match(l)]
				fails = []
				if w in ("U", "UP") and d["hash"] != HASH_U:
					fails.append("C1 trace %s, expected %s" % (d["hash"], HASH_U))
				if variant is None:
					fails.append("no start keys in the text (the switches 0 are not exercised)")
				if shown:
					fails.append("%d start/run check lines with the checks 0: %s" % (len(shown), shown[0][:160]))
				if w in ("U", "UP"):
					judge(d, not fails, "switch0: C1 trace %s with the switches 0, keys in the text, no check line" % d["hash"],
						"switch0: " + "; ".join(fails))
				else:
					info(d, "switch0: C1 trace %s with the switches 0; %s" % (d["hash"], "; ".join(fails) or "no check line"))
				emit(d)

	def row_t8_predict0(w):
		"""tas_editor_predict_loot 0 (plan T8, step S3): today's prediction and today's notices."""
		for proc in range(1, procs + 1):
			state["cfg"] = {"tas_editor_predict_loot": "0"}
			try:
				dp, _ = editor_light("t8", w, proc, "_p0", None, [])
			finally:
				state["cfg"] = {}
			got = [(int(m.group(1)), m.group(2), int(m.group(3)), m.group(4)) for m in (NOTICE_LINE.match(l) for l in dp["lines"]) if m]
			fails = []
			if dp["path_hash"] != HASH_PRED:
				fails.append("prediction %s, expected %s" % (dp["path_hash"], HASH_PRED))
			if got != T8_P0_NOTICES:
				fails.append("notices %s, S0 baseline %s" % (got, T8_P0_NOTICES))
			dp["extra"]["part"] = "predict0"
			judge(dp, not fails, "predict0: prediction %s and the S0 notice set (%d notices)" % (HASH_PRED, len(got)),
				"predict0: " + "; ".join(fails))
			emit(dp)

	# ---- t10: start world (plan W0-W3, section 4 T10) ------------------------------------------

	keys_text = {}			# world: the script text after an editor Save of its project (start keys written)
	# About 40 s of sprinting in a small square with two jumps a second, as five short programs (one long exec line was cut
	# off by the console after about 13 s): the stamina credit of the map switch (stand_power 0.005 per game second over
	# about 56 s at time factor 10, about 0.28) must not refill it. Measured drain with two jumps a second: about 0.013 per
	# 100 ticks; a drain of 0.12 (smoke 3) and 0.07 (smoke 2) was refilled to 1.00.
	SPRINT = "".join('tas_replayer_exec "+autosprint;+forward;' + "".join("yaw(%d);+jump;waitPH(2);-jump;waitPH(48);+jump;waitPH(2);"
		"-jump;waitPH(48);" % (90 * (i % 4)) for i in range(8)) + '-forward;-autosprint;"\n@wait_script\n' for _ in range(5))

	def start_info(lines):
		"""The start check lines of a run (for the summary), joined."""
		return " || ".join(l for l in lines if START_DIFF.match(l) or (START_LINE.match(l) and " start check object " not in l))

	def simple(row, w, side, run_name, lines, ok, good, bad, extra=None):
		d = record(row, w, side, 1, run_name, None, lines, "-", None, None, extra)
		judge(d, ok, good, bad)
		emit(d)
		return d

	def private_script(w):
		return os.path.join(scripts_dir, save_of(w) + ".ltx")

	def editor_save(row, w, proc, quick_boot=False, label=""):
		"""Opens the world's project (full load from the menu, or quickload after a load of the project save), Saves (the start
		keys), closes; keys_text[w] = the script text the Save wrote. Returns (text, keys, lines)."""
		state["cfg"] = {"tas_editor_verify_on_save": "0"}
		install_world(w, {"text": keys_text[w]} if w in keys_text else None)
		name = "%s%s%s%s_es%d%s" % (tag, row, w, label, proc, "q" if quick_boot else "f")
		body = ""
		if quick_boot:
			body += ("start server(%s/single/alife/load) client(localhost)\n@wait_script_start\n@wait_ms 1000\ntas_replayer_stop\n"
				"@wait_frames 10\n" % save_of(w))
		body += ("tas_editor_open %s\n@wait editor edit\ntas_editor_save\n@wait_ms 1500\n@wait editor edit\ntas_editor_dump\n"
			"tas_editor_close discard\n@wait_ms 2000\n" % save_of(w))
		text = "@log llt test begin\n@timeout 900\n@wait_menu\n" + sec(name, body) + "@log llt test end\n@flush\nquit\n"
		r = go("%sllt_es_%s%s%d%s" % (tag, row, w, proc, "q" if quick_boot else "f"), text, w, 900)
		state["cfg"] = {}
		saved = h.read_text(private_script(w)) if os.path.isfile(private_script(w)) else ""
		copy_out(private_script(w), "script_%s.ltx" % name)
		keys = script_keys(saved)
		if keys.get("start_world"):
			keys_text[w] = saved
		ll = sections(r.log_lines).get(name, [])
		stored = [l for l in ll if "start world stored:" in l or "start world captured:" in l]
		note("%s: %s; keys %s" % (name, " | ".join(stored) or "no capture/store line",
			" ".join("%s=%s" % (k, v.replace(" ", "_")) for k, v in sorted(keys.items()) if k.startswith("start_") or k.startswith("run_"))))
		if keys.get("start_world") and not keys.get("run_hash"):
			note("%s: the Save wrote start keys but no run_hash (prediction without a finish); its true runs print 'run check "
				"'<script>': %s'" % (name, RUN_NO_FINISH))
		return saved, keys, ll

	def obj_names(keys):
		out = {}
		for k, v in keys.items():
			if k.startswith("start_obj_"):
				f = v.split()
				if len(f) == 3:
					out[f[0]] = (f[1], f[2])
		return out

	def need_keys(row, w, proc):
		if w not in keys_text:
			editor_save(row, w, proc)
		return w in keys_text

	def row_t10a(w):
		"""W0: the job refusals, the plain-level warning, milstart made for all three types, the wizard's grey rows."""
		# The wizard's save picker leaves project saves (tas_*) out: its rows are checked on copies under llt_wiz_* names.
		job_common_saves = {"tas_test_llrs": "radarstart", "tas_test_llms": "milstart", "llt_wiz_rs": "radarstart",
			"llt_wiz_ms": "milstart"}
		for rtype, proj, base, label in (("level_hardreload", "test_ra1", "tas_test_llrs", "same_hard"),
				("level_reload", "test_ra2", "tas_test_llrs", "same_soft"), ("level", "test_ra3", "tas_test_llrs", "same_plain"),
				("level_hardreload", "test_rm1", "tas_test_llms", "mil_hard"), ("level_reload", "test_rm2", "tas_test_llms", "mil_soft"),
				("level", "test_rm3", "tas_test_llms", "mil_plain")):
			clear_installed()
			remove_private(quick, auto, "all")
			for name, src in job_common_saves.items():
				for ext in (".sav", ".dds"):
					p = os.path.join(user_saves, src + ext)
					if os.path.isfile(p):
						add_file(p, os.path.join(saves, name + ext))
			job_common.ensure_user_save(h, auto)
			job_common.ensure_user_save(h, "all")
			job_common.ensure_user_save(h, quick)
			paths = job_common.project_files(h, proj)
			# A plain level arrival job stops at the acceptance of the settled position (the reload types save at once).
			accept = ["@wait editor job_accept", "tas_editor_job", "tas_editor_job accept"] if rtype == "level" else []
			lines = ["@log llt test begin", "@timeout 600", "@wait_menu", "@log llt t10a %s" % label,
				"tas_editor_new %s %s l10_radar arrival 0 %s" % (proj, rtype, base)] + accept + ["@wait editor job_done", "tas_editor_job",
				"@log llt t10a end"]
			if label == "same_plain":		# the wizard's base picker, once
				for wt in ("level_hardreload", "level_reload", "level"):
					lines += ["tas_editor", "@wait browser list", "tas_editor_browser button new", "@wait browser new",
						"tas_editor_browser field type %s" % wt, "tas_editor_browser field level l10_radar",
						"tas_editor_browser field start arrival", "tas_editor_browser field arrival 0", "tas_editor_browser value base",
						"tas_editor_browser value base", "@wait browser saves", "@log llt t10a wiz_%s" % wt, "tas_editor_browser dump",
						"@log llt t10a wiz_end", "tas_editor_browser key esc", "@wait browser new", "tas_editor_browser key esc",
						"tas_editor_browser key esc", "@wait_ms 500"]
			lines += ["@log llt test end", "@flush", "quit", ""]
			r = go("%sllt_t10a_%s" % (tag, label), "\n".join(lines), w, 600)
			ll = r.log_lines
			made = os.path.isfile(os.path.join(saves, "tas_%s.sav" % proj))
			refusal = "base save '%s' is already on" % base
			sentence = "an arrival starts on another level; use a save from before the level changer"
			warning = "objects that are online in it keep their state; a real entry from another level builds them anew"
			sec_lines = browser_common.section(ll, "llt t10a %s" % label)
			refused = [l for l in sec_lines if refusal in l and sentence in l]
			warned = [l for l in sec_lines if refusal in l and warning in l]
			sts = job_common.statuses(r)
			if label in ("same_hard", "same_soft"):
				ok = bool(refused) and not made
				simple("t10a", w, "job:" + label, proj, sec_lines, ok, "refused with the sentence: %s" % refused[0][:160] if refused else "",
					"refusal sentence %s, project made %s, statuses %s" % ("found" if refused else "MISSING", made, sts))
			elif label == "same_plain":
				ok = bool(warned) and made and not refused
				simple("t10a", w, "job:" + label, proj, sec_lines, ok, "made, warning: %s" % (warned[0][:160] if warned else ""),
					"warning %s, made %s, refused %s, statuses %s" % ("found" if warned else "MISSING", made, bool(refused), sts))
				for wt in ("level_hardreload", "level_reload", "level"):
					dump = browser_common.section(ll, "llt t10a wiz_%s" % wt)
					rows_ = [rw for rw in browser_common.rows(dump) if rw[0].strip().lower() == "llt_wiz_rs"]
					mil = [rw for rw in browser_common.rows(dump) if rw[0].strip().lower() == "llt_wiz_ms"]
					grey = bool(rows_) and rows_[0][4] == "1" and any("target level" in c for c in rows_[0][:4])
					mil_ok = bool(mil) and not any("target level" in c for c in mil[0][:4])
					want = wt != "level"
					ok = bool(rows_) and (grey == want) and mil_ok and (want or not any("target level" in c for c in rows_[0][:4]))
					simple("t10a", w, "wizard:" + wt, "wiz_" + wt, dump, ok, "radarstart row %s, milstart row %s" % (rows_[0] if rows_ else "-",
						mil[0] if mil else "-"), "radarstart row %s (want grey 'target level' %s), milstart row %s" % (rows_[0] if rows_ else
						"MISSING", want, mil[0] if mil else "MISSING"))
			else:
				ok = made and not refused and not warned
				simple("t10a", w, "job:" + label, proj, sec_lines, ok, "made from milstart (statuses %s)" % " -> ".join(sts),
					"made %s, refused %s, warned %s, statuses %s" % (made, bool(refused), bool(warned), sts))
			for p in paths:
				if os.path.exists(p):
					os.remove(p)
			remove_private(quick, auto, "all", "tas_test_llrs", "tas_test_llms", "llt_wiz_rs", "llt_wiz_ms")
			clear_installed()

	def judge_differs(d, want_name="rad_stalker_dead", sw_md5=True):
		"""T10b: the difference line names the object with two different values, the HUD line, the copy equal to the in-place save."""
		ll = d["lines"]
		diffs = [m for m in (START_DIFF.match(l) for l in ll) if m and m.group(1) == "world"]
		named = [m for m in diffs if m.group(3).startswith(want_name + " saved pose ")]
		two = False
		if named:
			vals = re.findall(r"saved pose (\S+), editor (\S+)", named[0].group(3))
			two = bool(vals) and vals[0][0] != vals[0][1]
		hud = [m.group(1) for m in (START_HUD.match(l) for l in ll) if m]
		remedy = [l for l in ll if "tas_editor_assign_save" in l and "tas_startworld_" in l]
		g = d.get("grabbed", {})
		same = g.get("sw_md5", "-") != "-" and g.get("sw_md5") == g.get("qs_md5")
		fails = []
		if not named or not two:
			fails.append("difference line for %s with two values: %s" % (want_name, [m.group(0) for m in diffs] or "none"))
		if not hud:
			fails.append("no HUD line")
		if not remedy:
			fails.append("no remedy line with tas_editor_assign_save")
		if sw_md5 and not same:
			fails.append("tas_startworld copy md5 %s, in-place save md5 %s" % (g.get("sw_md5", "-"), g.get("qs_md5", "-")))
		if d["hash"] != HASH_U:
			fails.append("trace %s, expected %s" % (d["hash"], HASH_U))
		d["extra"]["start_lines"] = start_info(ll)[:400]
		judge(d, not fails, "difference line %s; HUD %s; copy md5 %s = in-place save; trace %s" % (named[0].group(0) if named else "-",
			hud[0] if hud else "-", g.get("sw_md5", "-"), d["hash"]), "; ".join(fails))

	def judge_run_differs(d, keys):
		"""Plan T10b from step S8: the run check reads DIFFERS (path), with the block 1300-1399 when run_blocks is stored, and
		logs its HUD line. Adds to the verdict judge_differs gave."""
		fails = [] if d["status"] == "PASS" else [d["reason"]]
		line = d["runchk_line"]
		if d["runchk"] != "differs" or "DIFFERS (path)" not in line:
			fails.append("run check %s, expected DIFFERS (path): %s" % (d["runchk"], line[:200]))
		elif keys.get("run_blocks"):
			b = RUN_BLOCK.search(line)
			if not b or (b.group(1), b.group(2)) != ("1300", "1399"):
				fails.append("run check block %s, expected 1300-1399" % ("%s-%s" % b.groups() if b else "missing"))
		hud = [m.group(1) for m in (RUN_HUD.match(l) for l in d["lines"]) if m]
		if not hud:
			fails.append("no run-check HUD line")
		d["extra"]["runchk_line"] = line[:300]
		judge(d, len(fails) == 0, d["reason"] + "; run check: " + line, "; ".join(fails))

	def judge_differs_entry(d, w):
		"""T10b with tas_hardreload_entry_poses 1 (an old project V with keys under the new default): the in-place save keeps
		the entry world, where the corpse has no saved pose: "! start world differs from '<script>': rad_stalker_dead saved
		pose -, editor <hash>", the remedy line naming tas_editor_assign_save, tas_startworld_<script>.sav present and
		md5-equal to the in-place save. Trace, last jump and the run check's verdict are INFO in the extra field."""
		ll = d["lines"]
		diffs = [m for m in (START_DIFF.match(l) for l in ll) if m and m.group(1) == "world"]
		named = [m for m in diffs if m.group(2) == save_of(w) and m.group(3).startswith("rad_stalker_dead saved pose ")]
		vals = re.findall(r"saved pose (\S+), editor (\S+)", named[0].group(3)) if named else []
		run_side = vals[0][0].rstrip(",;") if vals else None
		editor_side = vals[0][1].rstrip(",;") if vals else None
		remedy = [l for l in ll if "tas_editor_assign_save" in l and "tas_startworld_" in l]
		g = d.get("grabbed", {})
		same = g.get("sw_md5", "-") != "-" and g.get("sw_md5") == g.get("qs_md5")
		fails = []
		if not named or run_side != "-" or editor_side in (None, "-"):
			fails.append("difference line \"rad_stalker_dead saved pose -, editor <hash>\" of '%s': %s" % (save_of(w),
				[m.group(0) for m in diffs] or "none"))
		if not remedy:
			fails.append("no remedy line with tas_editor_assign_save")
		if not same:
			fails.append("tas_startworld copy md5 %s, in-place save md5 %s" % (g.get("sw_md5", "-"), g.get("qs_md5", "-")))
		hud = [m.group(1) for m in (START_HUD.match(l) for l in ll) if m]
		ex = d["extra"]
		ex["start_lines"] = start_info(ll)[:400]
		ex["info_trace"] = d["hash"]
		ex["info_jump"] = d["jump"]
		ex["info_runchk"] = d["runchk"]
		ex["runchk_line"] = d["runchk_line"][:300]
		ex["info_hud"] = hud[0][:120] if hud else "-"
		ex["entry_poses"] = "1"
		judge(d, not fails, "difference line %s; remedy line; copy md5 %s = in-place save (%s=1; trace %s, run check %s: INFO)" % (
			named[0].group(0) if named else "-", g.get("sw_md5", "-"), ENTRY_POSES, d["hash"], d["runchk"]), "; ".join(fails))

	def row_t10b(w):
		"""Project V with start keys; C2 from milstart and from llt_preradarpos: the difference line, the HUD line, the copy."""
		for proc in range(1, procs + 1):
			if not need_keys("t10b", w, proc):
				checks.append((False, "%s t10b: the editor Save of %s wrote no start keys" % (NAME, w)))
				return
			for base in ("U", "UP"):
				d = c2("t10b", w, proc, variant={"text": keys_text[w]}, base_world=base, label=base)
				if entry_poses() == "1":
					judge_differs_entry(d, w)
				else:
					judge_differs(d)
					judge_run_differs(d, script_keys(keys_text[w]))
				emit(d)

	def row_t10c(w):
		"""assign: backup, keys reset, message; open: live run DC35C5E3; Save; C2 again passes, no tas_startworld file."""
		for proc in range(1, procs + 1):
			if not need_keys("t10c", w, proc):
				checks.append((False, "%s t10c: the editor Save of %s wrote no start keys" % (NAME, w)))
				return
			d = c2("t10c", w, proc, variant={"text": keys_text[w]}, base_world="U", label="pre")
			judge_differs(d)
			# Plan T10h: "The normal C2 run of T10c prints no actor line" (the post run's start=pass covers it there).
			actor = [l for l in d["lines"] if l.startswith("! start actor differs")]
			if actor:
				judge(d, False, "", "%s; actor line in a normal C2 run: %s" % (d["reason"], actor[0][:160]))
			emit(d)
			sw = os.path.join(out, "sw_" + d["run"] + ".sav")
			if not os.path.isfile(sw):
				checks.append((False, "%s t10c: no tas_startworld copy from %s" % (NAME, d["run"])))
				return
			# assign + open + live run + Save, one game.
			state["cfg"] = {"tas_editor_verify_on_save": "0"}
			install_world(w, {"text": keys_text[w]})
			swname = "tas_startworld_" + save_of(w)
			add_file(sw, os.path.join(saves, swname + ".sav"))
			name = "%st10c%s_as%d" % (tag, w, proc)
			live = "%st10c%s_lv%d" % (tag, w, proc)
			pred = "%st10c%s_pr%d" % (tag, w, proc)
			body = ("tas_editor_assign_save %s %s\n@wait_ms 1000\ntas_editor_open %s\n@wait editor edit\ntas_editor_dump\n"
				"tas_editor_hash\ntas_editor_stats jumps\ntas_editor_export_trace llt_%s\ntas_editor_save\n@wait_ms 1500\n@wait editor edit\n"
				% (save_of(w), swname, save_of(w), pred))
			lbody = ("tas_editor_verify_pace real\ntas_editor_verify\n@wait editor live\n@wait_ms 17500\n@wait editor edit\ntas_editor_dump\n"
				"tas_editor_export_trace llt_%s live\n" % live)
			# Plan T10c after step S4: the Save after the verify stores the verification (VERIFIED).
			sbody = "tas_editor_save\n@wait_ms 1500\n@wait editor edit\ntas_editor_dump\n"
			text = "@log llt test begin\n@timeout 1200\n@wait_menu\n" + sec(name, body) + sec(live, lbody) + sec(name + "_sv", sbody) \
				+ "tas_editor_close discard\n@wait_menu\n@log llt test end\n@flush\nquit\n"
			stale("llt_" + live, "llt_" + pred)
			script_before = h.read_text(private_script(w))
			r = go("%sllt_t10c_%s%d" % (tag, w, proc), text, w, 1300)
			state["cfg"] = {}
			secs = sections(r.log_lines)
			al = secs.get(name, [])
			after_text = h.read_text(private_script(w)) if os.path.isfile(private_script(w)) else ""
			copy_out(private_script(w), "script_%s.ltx" % name)
			kept = os.path.join(saves, save_of(w) + ".before_adopt.sav")
			backup = os.path.isfile(kept)
			if backup and kept not in h._added_files:
				h._added_files.append(kept)
			assigned = [l for l in al if l.startswith("[tas_editor] assign %s: reset " % save_of(w))]
			# Plan W3 / T10c "message complete": the verification, the start and run keys (S8), start_hash, the path cache
			# and the save name the script now uses.
			reset_words = ("verified_hash", "start_world", "start_actor", "start_env", "start_obj_*", "start_hash", "path cache",
				"run_hash", "run_extra", "the script now uses save ")
			if script_keys(script_before).get("run_blocks"):
				reset_words += ("run_blocks",)
			reset_ok = bool(assigned) and all(k in assigned[0] for k in reset_words)
			kept_line = [l for l in al if "the replaced project save is kept as" in l]
			before_keys, after_keys = script_keys(script_before), script_keys(after_text)
			fails = []
			if not assigned:
				fails.append("no assign line")
			elif not reset_ok:
				fails.append("assign line lacks %s: %s" % (" / ".join(k for k in reset_words if k not in assigned[0]), assigned[0]))
			if not backup or not kept_line:
				fails.append("backup %s (line %s)" % (backup, bool(kept_line)))
			if after_keys.get("start_world") == before_keys.get("start_world"):
				fails.append("start_world not renewed by the Save after the assign")
			dd = simple("t10c", w, "assign", name, al, not fails, "%s; %s; new start_world %s" % (assigned[0] if assigned else "-",
				kept_line[0] if kept_line else "-", after_keys.get("start_world", "-")), "; ".join(fails))
			if backup:
				os.remove(kept)
			# The prediction of the adopted world (plan T10c after step S4): trace DC35C5E3, jump table 14.484|11.019.
			dpr = record("t10c", w, "pred", proc, pred, keep("llt_" + pred), al, verdict_of(al), table_last(al))
			dpr["jump_table"] = table_last(al)
			judge(dpr, dpr["hash"] == HASH_U and dpr["jump_table"] == JUMP_U, "prediction trace %s, jump table %s" % (HASH_U, JUMP_U),
				"prediction trace %s jump table %s, expected %s %s" % (dpr["hash"], dpr["jump_table"], HASH_U, JUMP_U))
			emit(dpr)
			lv = record("t10c", w, "live_real", proc, live, keep("llt_" + live), secs.get(live, []), verdict_of(secs.get(live, [])))
			lv["extra"]["vs_pred"] = diff_text(lv, dpr)
			judge(lv, lv["hash"] == HASH_U and lv["verdict"] == "VERIFIED", "live run %s, VERIFIED" % lv["hash"],
				"live run %s verdict %s, expected %s VERIFIED (vs prediction: %s)" % (lv["hash"], lv["verdict"], HASH_U, lv["extra"]["vs_pred"]))
			emit(lv)
			saved_keys = script_keys(after_text)
			# Plan T10c "Save VERIFIED": the Save after the verify stores the verification of this prediction's path.
			pl_paths = [m.group(2) for m in (PATH_LINE.match(l) for l in al) if m]
			vh = saved_keys.get("verified_hash", "").split()[0] if saved_keys.get("verified_hash") else ""
			checks.append((bool(vh) and bool(pl_paths) and vh == pl_paths[0], "%s t10c %s: the Save after the verify stores the "
				"verification of the prediction's path (verified_hash %s, path %s)" % (NAME, w, vh or "missing",
				pl_paths[0] if pl_paths else "-")))
			if after_keys.get("start_world"):
				keys_text[w] = after_text
			d2 = c2("t10c", w, proc, variant={"text": keys_text[w]}, base_world="U", label="post")
			g = d2.get("grabbed", {})
			ok = d2["start"] == "pass" and not g.get("sw_after") and g.get("sw_md5", "-") == "-" and d2["runchk"] == "equal"
			d2["extra"]["start_lines"] = start_info(d2["lines"])[:400]
			judge(d2, ok, "start check passes, run check equal, no tas_startworld file; trace %s" % d2["hash"],
				"start %s, run check %s (%s), tas_startworld present %s/%s" % (d2["start"], d2["runchk"], d2["runchk_line"][:160],
				g.get("sw_md5", "-"), g.get("sw_after")))
			emit(d2)
			keys_text.pop(w, None)		# the project save is the adopted one now; later rows Save again
			remove_private(swname)
			# the adopted project save stays only for this row: the world's save is installed anew by install_world

	def row_t10d(w):
		"""C1 of the world with its own keys: pass."""
		for proc in range(1, procs + 1):
			if not need_keys("t10d", w, proc):
				checks.append((False, "%s t10d: the editor Save of %s wrote no start keys" % (NAME, w)))
				return
			for d in c1("t10d", w, proc, 1, variant={"text": keys_text[w]}, wait_ms=20000):
				d["extra"]["start_lines"] = start_info(d["lines"])[:400]
				judge(d, d["start"] == "pass", "start check passes", "start %s: %s" % (d["start"], start_info(d["lines"])[:300]))
				emit(d)

	def row_t10e(w):
		"""C1 with tas_radar_exo_loot 0, and with another kick margin: the env line."""
		for proc in range(1, procs + 1):
			if not need_keys("t10e", w, proc):
				checks.append((False, "%s t10e: the editor Save of %s wrote no start keys" % (NAME, w)))
				return
			for label, cfg, want in (("exo0", {"tas_radar_exo_loot": "0"}, "tas_radar_exo_loot "),
					("kick", {"tas_strafebot_kick_margin": "0.0002"}, "tas_strafebot_kick_margin ")):
				state["cfg"] = cfg
				runs = c1("t10e", w, proc, 1, variant={"text": keys_text[w]}, label=label, wait_ms=5000)
				state["cfg"] = {}
				for d in runs:
					env = [m.group(3) for m in (START_DIFF.match(l) for l in d["lines"]) if m and m.group(1) == "env"]
					ok = bool(env) and env[0].startswith(want)
					d["extra"]["start_lines"] = start_info(d["lines"])[:400]
					judge(d, ok, "env line: %s" % (env[0] if env else "-"), "env line %s, want '%s...'" % (env or "none", want))
					emit(d)

	def row_t10f(w):
		"""No keys; two matched level scripts; a token edited by hand: the three lines."""
		for proc in range(1, procs + 1):
			if not need_keys("t10f", w, proc):
				checks.append((False, "%s t10f: the editor Save of %s wrote no start keys" % (NAME, w)))
				return
			plain = script_text(w)		# the user's text: [editor] without start keys
			edited = keys_text[w].replace("velH(9.28);", "velH(9.280);", 1)
			if edited == keys_text[w]:
				checks.append((False, "%s t10f: velH(9.28) not found for the token edit" % NAME))
				return
			cases = (("nokeys", {"text": plain}, "nokeys", "has no stored start world (open and Save it in the editor)"),
				("two", {"text": keys_text[w], "also": [("tas_test_v2", keys_text[w])]}, "notchecked", "not checked, 2 level scripts matched"),
				("token", {"text": edited}, "notchecked", "not checked, stored keys belong to another script text"))
			for label, variant, want, part in cases:
				for d in c1("t10f", w, proc, 1, variant=variant, label=label, wait_ms=5000):
					found = [l for l in d["lines"] if part in l]
					d["extra"]["start_lines"] = start_info(d["lines"])[:400]
					judge(d, d["start"] == want and bool(found), "%s: %s" % (want, found[0] if found else "-"),
						"start %s, line '%s' %s" % (d["start"], part, "found" if found else "MISSING"))
					emit(d)

	def row_t10g(w):
		"""S table: editor full-load boot, editor quickload boot, C1, C2 of one world, per object class; a plain level entry of a
		script that lists a corpse: the not-comparable line, no remedy text."""
		for proc in range(1, procs + 1):
			table = {}			# name: {boot: (pose, shell)}
			classes = {}
			_, kf, _ = editor_save("t10g", w, proc, quick_boot=False)
			for n, v in obj_names(kf).items():
				table.setdefault(n, {})["E-full"] = v
			full_text = keys_text.get(w)
			_, kq, _ = editor_save("t10g", w, proc, quick_boot=True)
			for n, v in obj_names(kq).items():
				table.setdefault(n, {})["E-quick"] = v
			if not full_text:
				checks.append((False, "%s t10g: no start keys from the editor Save" % NAME))
				return
			# Full length (plan T10g "no difference line and the equal line"): the run check prints at the finish.
			runs = c1("t10g", w, proc, 1, variant={"text": full_text})
			runs.append(c2("t10g", w, proc, variant={"text": full_text}, base_world="U"))
			for d in runs:
				boot = "C1" if d["side"] == "c1" else "C2"
				for m in (START_OBJ.match(l) for l in d["lines"]):
					if m:
						table.setdefault(m.group(1), {})[boot] = (m.group(4), m.group(5))
						classes[m.group(1)] = m.group(2)
				d["extra"]["start_lines"] = start_info(d["lines"])[:400]
				fails = []
				if d["start"] not in ("pass", "notcomparable"):
					fails.append("start %s: %s" % (d["start"], start_info(d["lines"])[:300]))
				if d["runchk"] != "equal":
					fails.append("run check %s: %s" % (d["runchk"], d["runchk_line"][:200]))
				judge(d, not fails, "no difference line (start %s), run check equal" % d["start"], "; ".join(fails))
				emit(d)
			by_class = {}
			for n, boots in sorted(table.items()):
				cls = classes.get(n, "?")
				shells = [boots.get(b, ("?", "?"))[1] for b in ("E-full", "E-quick", "C1", "C2")]
				poses = [boots.get(b, ("?", "?"))[0] for b in ("E-full", "E-quick", "C1", "C2")]
				print("[llt]   t10g S table proc %d %s cls=%s P=%s S=%s" % (proc, n, cls, "/".join(poses), "/".join(shells)), flush=True)
				by_class.setdefault(cls, []).append(len(set(shells)) == 1 and "?" not in shells)
			unstable = sorted(c for c, v in by_class.items() if not all(v))
			simple("t10g", w, "s_table", "s_table_p%d" % proc, [], not unstable and bool(table),
				"S equal in all four boots for every class (%s)" % " ".join("%s:%d" % (c, len(v)) for c, v in sorted(by_class.items())),
				"S not equal in the four boots for classes %s (store them P-only: tased::StartShellClassComparable) or table empty" %
				(" ".join(unstable) or "-"))
			# Plain level entry: the same keys in a script of type level; C2 enters Radar without a reload.
			plain_text = full_text.replace("script_type = level_hardreload", "script_type = level", 1)
			d = c2("t10g", w, proc, variant={"text": plain_text}, base_world="U", label="plain", wait_ms=5000)
			lines_nc = [l for l in d["lines"] if "(plain level entry): not comparable" in l]
			remedy = [l for l in d["lines"] if "tas_editor_assign_save" in l or "tas_editor_new" in l]
			d["extra"]["start_lines"] = start_info(d["lines"])[:400]
			judge(d, bool(lines_nc) and not remedy and d["start"] in ("notcomparable", "differs"),
				"plain entry: %s (start %s)" % (lines_nc[0] if lines_nc else "-", d["start"]),
				"plain entry: not-comparable line %s, remedy text %s, start %s" % (bool(lines_nc), remedy, d["start"]))
			emit(d)

	def row_t10h(w):
		"""C2 that reaches the changer with drained stamina: the actor line (power at st 0), the map-switch credit line."""
		for proc in range(1, procs + 1):
			if not need_keys("t10h", w, proc):
				checks.append((False, "%s t10h: the editor Save of %s wrote no start keys" % (NAME, w)))
				return
			d = c2("t10h", w, proc, variant={"text": keys_text[w]}, base_world="U", pre=SPRINT, label="drain", wait_ms=5000)
			act = [m.group(3) for m in (START_DIFF.match(l) for l in d["lines"]) if m and m.group(1) == "actor"]
			credit = [l for l in d["lines"] if CREDIT_LINE.match(l)]
			hud = [m.group(1) for m in (START_HUD.match(l) for l in d["lines"]) if m]
			# st 0 of the Radar program: the cond line after the start check (the sprint program on Military has its own st 0).
			at = max([i for i, l in enumerate(d["lines"]) if START_LINE.match(l) or START_DIFF.match(l)] or [-1])
			cond0 = [e for e in evc.event_lines(d["lines"][at + 1:]) if e.kind == "cond" and e.st == 0]
			p0 = float(cond0[0].field("power")) if cond0 and cond0[0].field("power") else None
			mp = re.match(r"power (\S+), editor (\S+)", act[0]) if act else None
			fails = []
			if not mp:
				fails.append("actor line %s" % (act or "none"))
			else:
				p = float(mp.group(1))
				if not p < 1.0:
					fails.append("power %s not below 1" % mp.group(1))
				if mp.group(2) != "1.00":
					fails.append("editor %s, expected 1.00" % mp.group(2))
				if p0 is None or abs(p - p0) > 0.0051:
					fails.append("power %s vs cond st 0 power %s" % (mp.group(1), p0))
			if not hud:
				fails.append("no HUD line")
			if not credit:		# plan T10h: "the map-switch credit line of that entry in the log"
				fails.append("no '[tas] map switch: stamina' credit line")
			d["extra"]["credit"] = credit[-1][:200] if credit else "-"
			d["extra"]["start_lines"] = start_info(d["lines"])[:400]
			note("t10h %s: map-switch credit line: %s" % (d["run"], credit[-1] if credit else "none"))
			judge(d, not fails, "actor line '%s', cond st 0 power %s, credit %s" % (act[0] if act else "-", p0, credit[-1][:120] if credit else "-"),
				"; ".join(fails))
			emit(d)

	# ---- rows t1b, t1c (plan T1b, T1c) and t11 (plan T11), step S8 -------------------------------------------------

	t1b_n = int(os.environ.get("LLT_T1B_N", "6"))
	tie = {}				# (world, side kind): True when a run of that side equalled the prediction over the full length
	t1_ref = {}				# world: the prediction record of row t1b / t1c (the reference trace)
	t1_blocks = {}			# world: True when the keys of row t1b / t1c hold run_blocks

	def t1_kind(d):
		return "live" if d["side"].startswith("live") else ("c2" if d["side"].startswith("c2") else d["side"])

	def t1_true(d):
		return d["side"] == "c1" or d["side"].startswith("c2")

	def t1_judge(d, ref):
		"""T1b: equal to ref on every record before the run's first hit; a true run's run-check line says whether it kept the
		path. Returns True when the run equals ref over the full length."""
		fails = []
		full = diff_text(d, ref)
		same = full == "identical"
		d["extra"]["vs_pred"] = full
		if not same:
			fd = first_diff(d["trace"], ref["trace"], finish) if d["trace"].exists and ref["trace"].exists else None
			if fd is None and not (d["trace"].exists and ref["trace"].exists):
				fails.append("no trace")
			elif d["hit"] is None or fd is None or fd[0] < d["hit"]:
				fails.append("left the prediction at %s before any hit (hit %s)" % (full, d["hit"] if d["hit"] is not None else "-"))
		if t1_true(d):
			if same and d["runchk"] != "equal":
				fails.append("kept the path, run check %s: %s" % (d["runchk"], d["runchk_line"][:160]))
			if not same and d["runchk"] != "differs":
				fails.append("left the path, run check %s: %s" % (d["runchk"], d["runchk_line"][:160]))
			b = RUN_BLOCK.search(d["runchk_line"]) if not same else None
			if b:
				d["extra"]["runchk_block"] = "%s-%s" % b.groups()
			# Plan T1b with the R additions that shipped in step S8 (run_blocks and hit attribution): the DIFFERS line names
			# the block that holds the run's first difference, and the first hit when the run recorded one.
			if not same and d["runchk"] == "differs":
				fd = first_diff(d["trace"], ref["trace"], finish) if d["trace"].exists and ref["trace"].exists else None
				if t1_blocks.get(d["world"]) and fd is not None:
					if not b:
						fails.append("DIFFERS line without its block: %s" % d["runchk_line"][:160])
					elif not int(b.group(1)) <= fd[0] <= int(b.group(2)):
						fails.append("DIFFERS block %s-%s does not hold the first difference at %d" % (b.group(1), b.group(2), fd[0]))
				if d["hit"] is not None and "first hit by " not in d["runchk_line"]:
					fails.append("DIFFERS line without the hit attribution (hit at st %s): %s" % (d["hit"], d["runchk_line"][:160]))
		hit = "" if d["hit"] is None else " (hit at st %s)" % d["hit"]
		judge(d, not fails, ("equal over the full length" if same else "equal before the hit, then %s" % full) + hit
			+ ("; run check %s" % d["runchk"] if t1_true(d) else ""), "; ".join(fails) + hit)
		if same:
			tie[(d["world"], t1_kind(d))] = True
		emit(d)
		return same

	def t1_keys(row, w):
		if not need_keys(row, w, 1):
			checks.append((False, "%s %s: the editor Save of %s wrote no start keys" % (NAME, row, w)))
			return None
		t1_blocks[w] = bool(script_keys(keys_text[w]).get("run_blocks"))
		return {"text": keys_text[w]}

	def t1_runs(row, w, variant, n_live, n_c1, n_c2, proc=1):
		"""One editor game (prediction + n_live real verifies; the prediction is the reference), n_c1 C1 loads in one game,
		n_c2 C2 games. proc names the games (t1c: 10 + the further run). Returns the counts (runs, full-length equal) per
		side kind."""
		counts = {}
		if w not in t1_ref or n_live:
			dp, lives = editor(row, w, proc, ("real",) * n_live, variant)
			if w not in t1_ref:
				t1_ref[w] = dp
				info(dp, "prediction %s (trace %s), the reference of %s" % (dp["path_hash"], dp["hash"], row))
				emit(dp)
		else:
			lives = []
		ref = t1_ref[w]
		truth = c1(row, w, proc, n_c1, variant=variant) if n_c1 else []
		for k in range(n_c2):
			truth.append(c2(row, w, proc + k, variant=variant))
		for d in lives + truth:
			kind = t1_kind(d)
			runs, full = counts.get(kind, (0, 0))
			counts[kind] = (runs + 1, full + (1 if t1_judge(d, ref) else 0))
		return counts

	def row_t1b(w):
		variant = t1_keys("t1b", w)
		if variant is None:
			return
		n = t1b_n
		counts = t1_runs("t1b", w, variant, n if w != "UP" else 0, n if w != "UP" else 0, n if w == "UP" else 0)
		for kind, (runs, full) in sorted(counts.items()):
			checks.append((True, "%s t1b %s %s: %d runs, %d equal to the prediction over the full length" % (NAME, w, kind, runs, full)))
			note("t1b %s %s: %d runs, %d equal over the full length" % (w, kind, runs, full))

	def row_t1c(w):
		variant = t1_keys("t1c", w)
		if variant is None:
			return
		caps = {"live": 4, "c1": 4, "c2": 6}
		kinds = ("c2",) if w == "UP" else ("live", "c1")
		for kind in kinds:
			extra = 0
			while not tie.get((w, kind)) and extra < caps[kind] + (0 if ("t1b" in rows) else 1):
				extra += 1
				t1_runs("t1c", w, variant, 1 if kind == "live" else 0, 1 if kind == "c1" else 0, 1 if kind == "c2" else 0,
					proc=10 + extra)
			ok = bool(tie.get((w, kind)))
			checks.append((ok, "%s t1c %s %s: %s after %d further runs" % (NAME, w, kind, "a run identical to the prediction over the "
				"full length" if ok else "INCONCLUSIVE (cap reached, no identical run)", extra)))
			note("t1c %s %s: %s, %d further runs" % (w, kind, "tie" if ok else "INCONCLUSIVE", extra))

	def default_ran(d):
		"""TRUE when the appended default script ran after the run check's verdict: the program's "script finished" line comes
		after the run-check line, or the trace holds more records than the finish. Returns (ok, text)."""
		lines = d["lines"]
		i_rc = max([i for i, l in enumerate(lines) if RUN_LINE.match(l)] or [-1])
		i_sf = max([i for i, l in enumerate(lines) if l.startswith("[tas_replayer] script finished")] or [-1])
		recs = d["trace"].records if d["trace"].exists else None
		ok = (i_rc >= 0 and i_sf > i_rc) or (recs is not None and recs > finish)
		return ok, "run-check line %d, script finished line %d, trace records %s (finish %d)" % (i_rc, i_sf, recs if recs is not None else "-", finish)

	def row_t11(w):
		"""C1 of U with its keys: equal; C1 of a copy with run_extra's item count raised by one: DIFFERS (inventory). With
		an appended default script that takes ticks (review 1, finding 1): def (equal) and defhand (DIFFERS (inventory)).
		With the run keys emptied (a Save without a finish, finding 2): nofin (the not-checked line)."""
		variant = t1_keys("t11", w)
		if variant is None:
			return
		text = keys_text[w]
		keys = script_keys(text)
		for proc in range(1, procs + 1):
			for d in c1("t11", w, proc, 1, variant=variant):
				judge(d, d["runchk"] == "equal" and d["start"] == "pass", "run check equal (%s); start %s" % (d["runchk_line"], d["start"]),
					"run check %s (%s), start %s" % (d["runchk"], d["runchk_line"][:200], d["start"]))
				emit(d)
		extra_v = keys.get("run_extra", "")
		f = extra_v.split()
		if len(f) != 5:
			checks.append((False, "%s t11: the Save wrote no run_extra (%r)" % (NAME, extra_v)))
			return
		edited = " ".join([f[0], str(int(f[1]) + 1)] + f[2:])
		m = re.search(r"(?m)^(\s*run_extra\s*=\s*)" + re.escape(extra_v) + r"[ \t]*(?=\r?$)", text)
		if not m:
			checks.append((False, "%s t11: the run_extra line of the saved text is not found" % NAME))
			return
		hand = text[:m.start()] + m.group(1) + edited + text[m.end():]
		want = "DIFFERS (inventory: items %s, editor %d)" % (f[1], int(f[1]) + 1)
		for d in c1("t11", w, 1, 1, variant={"text": hand}, label="hand"):
			hud = [x.group(1) for x in (RUN_HUD.match(l) for l in d["lines"]) if x]
			ok = d["runchk"] == "differs" and want in d["runchk_line"] and bool(hud)
			judge(d, ok, "hand-edited run_extra (items %s -> %d): %s; HUD %s" % (f[1], int(f[1]) + 1, d["runchk_line"], hud[0] if hud else "-"),
				"run check %s, line '%s', expected '%s'; HUD %s" % (d["runchk"], d["runchk_line"][:200], want, hud[0] if hud else "MISSING"))
			emit(d)
		# Review 1, finding 1: a default script holding waitPH(200) is appended after the level script (only for these two
		# games; removed through the install list right after them). The run check takes its verdict when the level
		# script's own cells are done. The wait covers the 200 extra ticks.
		also = [(DEFAULT_SCRIPT, DEFAULT_TEXT)]
		for d in c1("t11", w, 1, 1, variant={"text": text, "also": also}, label="def", wait_ms=65000):
			ran, ran_text = default_ran(d)
			ok = d["runchk"] == "equal" and d["start"] == "pass" and ran
			judge(d, ok, "default script appended: run check equal (%s); start %s; %s; trace %s" % (d["runchk_line"], d["start"], ran_text, d["hash"]),
				"default script appended: run check %s (%s), start %s; default script ran %s (%s)" % (d["runchk"], d["runchk_line"][:200],
				d["start"], ran, ran_text))
			emit(d)
		for d in c1("t11", w, 1, 1, variant={"text": hand, "also": also}, label="defhand", wait_ms=65000):
			hud = [x.group(1) for x in (RUN_HUD.match(l) for l in d["lines"]) if x]
			ok = d["runchk"] == "differs" and want in d["runchk_line"] and bool(hud)
			judge(d, ok, "default script appended, hand-edited run_extra (items %s -> %d): %s; HUD %s" % (f[1], int(f[1]) + 1,
				d["runchk_line"], hud[0] if hud else "-"), "default script appended: run check %s, line '%s', expected '%s'; HUD %s"
				% (d["runchk"], d["runchk_line"][:200], want, hud[0] if hud else "MISSING"))
			emit(d)
		clear_installed()
		# Review 1, finding 2: the run keys emptied (the keys stay with an empty value; what a Save without a finish writes).
		nofin, n = re.subn(r"(?m)^(\s*run_(?:hash|extra|blocks)\s*=)[^\r\n]*", r"\1", text)
		if n != 3 or not script_keys(nofin).get("start_world"):
			checks.append((False, "%s t11 nofin: %d run keys emptied (expected 3), start_world %s" % (NAME, n,
				"stored" if script_keys(nofin).get("start_world") else "MISSING")))
			return
		want_line = "[tas_replayer] run check '%s': %s" % (save_of(w), RUN_NO_FINISH)
		for d in c1("t11", w, 1, 1, variant={"text": nofin}, label="nofin"):
			hud = [l for l in d["lines"] if RUN_HUD.match(l)]
			red = [l for l in d["lines"] if l.startswith("! run check")]
			got = [l for l in d["lines"] if RUN_LINE.match(l)]
			ok = d["runchk"] == "notchecked" and got == [want_line] and not hud and not red and d["start"] == "pass"
			judge(d, ok, "run keys emptied: %s; start %s" % (d["runchk_line"], d["start"]),
				"run keys emptied: run check %s, lines %s, expected '%s'; HUD lines %d, red lines %d, start %s" % (d["runchk"],
				[l[:200] for l in got], want_line, len(hud), len(red), d["start"]))
			emit(d)

	# ---- the invocation -----------------------------------------------------------------------

	try:
		for level in ("l10_radar", "l07_military"):
			h.hide_level_scripts(level)
		made = {}
		for row in rows:
			state["row"] = row
			worlds = worlds_asked or list(ROW_WORLDS.get(row, WORLD_ORDER))
			for w in worlds:
				spec = WORLDS[w]
				if "make" in spec and made.get(w) != entry_poses():	# made once per world and effective cvar value
					make(w)
					made[w] = entry_poses()
				src = world_source(w)
				base_missing = "make" in spec and not os.path.isfile(os.path.join(user_saves, spec["make"] + ".sav"))
				if src is None or base_missing:
					print("[llt] SKIP world=%s" % w, flush=True)
					checks.append((False, "%s %s SKIP world=%s: save missing (%s)" % (NAME, row, w,
						spec.get("user") or spec.get("make"))))
					continue
				note("row %s world %s save %s fnv1a=%s" % (row, w, src, fnv1a_file(src)))
				{"t0": row_t0, "t1a": row_t1a, "t1b": row_t1b, "t1c": row_t1c, "t11": row_t11, "t2": row_t2, "t3": row_t3, "t3w": row_t3w, "t4": row_t4, "t5": row_t5, "t6": row_t6, "t6f": row_t6f, "t7": row_t7, "t8": row_t8, "t10a": row_t10a, "t10b": row_t10b,
					"t10c": row_t10c, "t10d": row_t10d, "t10e": row_t10e, "t10f": row_t10f, "t10g": row_t10g, "t10h": row_t10h}[row](w)
		if zero_miss:
			note("runs with tas_test_nohit 1 and no forced miss (%d): %s" % (len(zero_miss), " ".join(zero_miss)))
		if base_out:
			os.makedirs(base_out, exist_ok=True)
			for row, entries in sorted(baselines.items()):
				p = os.path.join(base_out, "llt_%s.json" % row)
				with open(p, "w") as f:
					json.dump({"row": row, "md5": stamp, "iso": iso_env or "unset", "nohit": int(nohit), "procs": procs,
						"entries": entries}, f, indent=1, sort_keys=True)
				note("baseline of row %s written: %s (%d entries)" % (row, p, len(entries)))
	finally:
		clear_installed()
		remove_private(quick, auto, "all")
		for target, path, digest in moved:
			while path in h._added_files:
				h._added_files.remove(path)
			shutil.move(target, path)
			if md5(path) != digest:
				checks.append((False, "%s: private %s changed its md5" % (NAME, path)))
		if main_moved:
			if os.path.exists(main_path):
				os.remove(main_path)
			shutil.move(main_moved, main_path)
		shutil.rmtree(aside, ignore_errors=True)
	return checks
