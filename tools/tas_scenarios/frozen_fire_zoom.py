"""Fire and zoom no longer end the frozen prediction; thrown projectiles are predicted (design
2026-11-27-tas-fire-zoom-prediction, 8, harness list).

All projects (written by this scenario) are default scripts on the test base save (the harness's copy of
cnpptower, or of the save the environment variable TAS_FFZ_SAVE names; logged in a NOTE). The actor stands on a dome roof: the start facing has room ahead (tas_test_moves runs a long
way that way before it falls off), the opposite facing only about 2.5 m (play test 2026-11-27: a run
after a 180 degree turn fell off at about 60 ticks). So the first run leg goes the start facing (a
waitPH(100) without a turn, the draw time of the item), and the later legs first turn the view by 180
degrees with "yawspeed(180); +left; waitPH(100); -left" (one second of look hold at 180 degrees per
second): out, back, out.

What cnpptower holds (play test 2026-11-27, first-person screenshots after each slot pulse): the
binoculars in hand at the start, an AK-74 in the rifle slot with no ammunition (0/0), the bolt; no knife,
no pistol, no grenade. A gun without ammunition does not shoot, so the probe cannot see the rifle; it
still aims. The aim variant therefore zooms with "rifle" when no gun shot: an empty rifle aims, and a save
without a rifle keeps the binoculars it drew, which aim as well.

Game starts (one per variant; a variant the save cannot serve is skipped and logged, not failed):
(The probe and the grenade game run with tas_editor_predict_grenades 0: their grenade checks describe the stand-in
model of design 3.3, the switch-0 path of design 2026-12-08-tas-grenade-prediction.)

1. probe: which items the save can draw. The game has no console print of the inventory, so it is
   inferred: the project tas_test_ffz_probe "knife; waitPH(100); <slot>; waitPH(100); +fire; waitPH(40);
   -fire; waitPH(30); +fire; waitPH(5); -fire; waitPH(150)" is opened without the <slot> pulse for the knife
   (its wait kept: a second knife pulse would put the drawn knife away, a slot key pressed on the active
   slot hiding its item) and loaded again ("tas_editor_load_text") with <slot> pistol, rifle, binoc, nade
   and bolt; each time a dump, every sample of the script's part and "tas_editor_projectiles". The knife
   run is so the same as a run whose slot pulse finds an empty slot. A slot pulse to an empty slot leaves
   the knife in hand, so:
   the knife strikes (bit 18 on a sample) and turns nothing; a rifle shoots (bit 18) and its recoil turns
   the view (yaw or pitch change after the first press, the script sets neither); a pistol shoots (bit
   18), but a single-shot pistol (the PM, fire mode 1) does not turn the view, live or frozen (the recoil
   writes the camera only in auto mode or at the shot stop, Actor_Weapon.cpp update_camera), so the pistol
   is told by its shots alone: the pistol's run draws one item more than the knife's, and when the pistol
   slot is empty the knife stays in hand and strikes on exactly the ticks of the knife's run (the two
   scripts are the same but for the slot pulse, which has no effect on an empty slot), so shots on other
   ticks are the pistol's; the binoculars
   neither shoot nor throw; a grenade or a bolt leaves a projectile record of its kind. A rifle that
   shoots more than once in the first press fires in auto. An empty rifle neither shoots nor raises a
   notice, so the probe cannot tell it from the binoculars. A save with no knife whose start item is a
   loaded single-shot pistol reads as a knife (the knife pulse leaves the pistol in hand), and then as no
   pistol; name a save with a knife, or one that starts with another item, for the pistol's checks.
2. aim (always; the gun is the pistol, else the rifle; with neither, the aim and shot checks are
   skipped): the project tas_test_ffz_aim "<zoom item>; waitPH(100); +autosprint;
   +forward; waitPH(40); +zoom; waitPH(50); -zoom; waitPH(30); -forward; +left; waitPH(100); -left; knife;
   waitPH(100); +forward; waitPH(30); +fire; waitPH(5); -fire; waitPH(30); -forward; +left; waitPH(100);
   -left; <gun>; waitPH(100); +forward; waitPH(30); +fire; waitPH(5); -fire; waitPH(30); -forward;
   -autosprint; waitPH(50)". Checkpoint interval 10 ticks: open, dump, every sample; a seek to tick 5 and
   one to the end (forward from the restore of tick 0 made at the open), a seek back into the aimed span
   (tick 165, the restore of a checkpoint taken while the gun aims) and one to the end; dump and samples
   again; a seek to tick 5 and "tas_editor_verify". When the probe found an auto rifle: "tas_editor_load_text"
   of "rifle; waitPH(100); +fire; waitPH(40); -fire; waitPH(60)", dump and samples, a seek to the end, one
   back into the burst (tick 125) and one to the end, dump and samples again.
3. bolt (when the probe found the bolt): the project tas_test_ffz_bolt "bolt; waitPH(100); +fire;
   waitPH(5); -fire; waitPH(300); +zoom; waitPH(80); -zoom; waitPH(400)": a throw at the constant force and
   one at the force the zoom hold grew. Open, dump, every sample, "tas_editor_projectiles"; then the
   records again (dump and projectiles) after: a seek to the end, back to tick 105 (the restore of the
   checkpoint of tick 100, inside the throw's motion) and to the end; a seek back to tick 165 (a checkpoint
   inside the first flight) and to the end; "tas_editor_checkpoints 0", a seek to tick 50 and to the end
   (both by reload), "tas_editor_checkpoints 1"; the edit "tas_editor_item_set 1 -1 waitPH(101)" (the wait
   before the first throw: both throws move one tick later) and the edit back to waitPH(100) (each a
   re-simulation from a checkpoint before the throw); "tas_editor_reset" (a reset by reload); a seek to
   tick 5, "tas_editor_verify", then "tas_editor_projectiles live" and "tas_editor_projectile_track 0" and
   "1"; last the edit "tas_editor_item_del 1 0" (the +fire of the first throw), dump and projectiles.
4. grenade (when the probe found a grenade): the project tas_test_ffz_nade "nade; waitPH(100); +fire;
   waitPH(5); -fire; waitPH(400)": open, dump, every sample, projectiles; a seek to the end, to tick 105 and
   to the end, dump and projectiles; "tas_editor_reset", dump and projectiles; then "tas_editor_load_text"
   of the primed grenade switched away "nade; waitPH(100); +zoom; waitPH(150); nade; waitPH(50); -zoom;
   waitPH(400)" (the zoom hold keeps the grenade in READY after the pin-pull motion; the second nade pulse,
   pressed on the active grenade slot, runs Activate(NO_ACTIVE_SLOT), which deactivates the grenade and so
   throws it on every save with one, where a knife pulse would do nothing on a save without a knife), dump,
   every sample, projectiles.

Checks:
- probe: every probe ran and fire went past (horizon=end; the grenade's probe may end at the item horizon
  where the live game slots a grenade of another section after the last of its own). What the save has
  is a NOTE line.
- aim: the path ends at its end (horizon=end) past +zoom/-zoom and +fire/-fire; on the ground in the
  aimed span the horizontal speed |vel| (from the bit patterns of vel x and z) is below 0.75 of the run
  speed of the ticks before the zoom and above 0.3 m/s; the sprint bit (mcSprint 0x1000, actor_defs.h) is
  set before the zoom, clear in mstate through the aimed span from 5 ticks after the press, and set again
  within 30 ticks of the release; at the knife's and the gun's fire press while running the sprint bit is
  clear in mstate or wishful on one of the samples from the press tick to 3 after it and set again within
  30 ticks; bit 18 (0x40000, shot not flown) on a sample within 15 ticks of the gun's press; the seek
  re-runs reproduce every sample line and print no "re-run differs" and no checkpoint suspect or mismatch
  line; the verdict is VERIFIED, or DIFFERS at or after the gun's first shot (the recoil's random part is
  seeded differently live: a known limit); the rifle (when run): at least two shots in the burst, the
  yaw or pitch changes between shots, and the re-run from inside the burst reproduces every sample.
- bolt: horizon=end; two records kind=bolt, the first after the +fire press, the second after the -zoom
  release, fuse_ms 2500 to 3500 (3000 at the physics time factor 1), the sample of each record's index
  has bit 22 (0x400000, bolt thrown); every later block of records equals the first, line for line, with
  the same path hash, except the one after the edit to waitPH(101), whose records have their index one
  tick later; the edit that removes +fire leaves one record fewer; no "re-run throw differs", "re-run
  differs" or checkpoint suspect or mismatch line between the first block and a block checked equal (a
  compare-equal re-run keeps the recorded records and only logs such a line); the live run reports two
  throws and the track of each fits best at tick offset 0 (logged; the prediction holds the release
  point for 2 ticks as the game does) and stays within 0.05 m of pred= from the end of that held start
  up to the prediction's first impact (at least 3 points compared; the held start's points, where the
  item may still be in hand, are only logged). Since design 2026-11-27-tas-physics-prediction (6.2, 6.4)
  the flights are the frozen world's simulated tracks: pred= is the predicted path's record of the same
  sample, its impact (read from the reset block's records) and end_index, rest and cut come from the
  ghost's track; the bolt's records still compare equal block to block.
- grenade: a record kind=grenade, fuse_ms 2500, end_index = index + ceil(2500 / tick ms) (index + 250
  at 10 ms ticks, the tick from the dump's lockstep value) with cut=0, or, when the path ends at the item
  horizon before the fuse, cut=1 and end_index the path's last sample; bit 21 (0x200000, grenade thrown) on the
  sample of its index, the path unvouched from that index, and its end at its end or at the item
  horizon where the live game slots a grenade of another section (logged); the records equal after the seek re-run and after the reset,
  with no difference line between the blocks (as for the bolt);
  the primed grenade switched away is thrown within 15 ticks of the second nade pulse.

Console formats read (design 5.5): "[tas_editor] projectile <i> kind= section= index= pos= vel= force=
fuse_ms= live= impact= end_index= end= cut= rest=" (cut= since design 2026-11-27-tas-physics-prediction, 6.4) and "[tas_editor] projectiles count=<n>"; "[tas_editor] track
<i> <k> pos=<X> <X> <X> pred=<X> <X> <X>" and "[tas_editor] track end count=<n>"; the sample line with
"mstate=%x wishful=%x" between power= and contact=; the dump's path line.
"""
import math
import os
import re
import struct

NAME = "frozen_fire_zoom"
ORDER = 98

HEAD = ("; frozen_fire_zoom (tools/tas_scenarios/frozen_fire_zoom.py): fire, zoom and throws in a frozen run.\n\n"
	"[script_stats]\nscript_type = default\nsave_name = tas_test_base\n\n[script_event]\n")
TURN = "yawspeed(180)\n+left\nwaitPH(100)\n-left\n"

NOTICE_SHOT = 1 << 18           # eNoticeShot (TasEdWorld.h)
NOTICE_GRENADE = 1 << 21        # eNoticeGrenade
NOTICE_BOLT = 1 << 22           # eNoticeBolt
MC_SPRINT = 1 << 12             # mcSprint (actor_defs.h)
MC_AIR = (1 << 7) | (1 << 8) | (1 << 9) | (1 << 10)	# mcJump, mcFall, mcLanding, mcLanding2: not on the ground

PROBE_PROJECT = "tas_test_ffz_probe"
PROBE_SLOTS = ("knife", "pistol", "rifle", "binoc", "nade", "bolt")
PROBE_BODY = "knife\nwaitPH(100)\n%s\nwaitPH(100)\n+fire\nwaitPH(40)\n-fire\nwaitPH(30)\n+fire\nwaitPH(5)\n-fire\nwaitPH(150)\n"
# The knife's run leaves the slot pulse out and keeps its wait: a second knife pulse would put the drawn knife
# away (a slot key on the active slot hides its item), while a pulse to an empty slot does nothing, so this run
# is the one an empty slot gives, which the pistol's run is compared with. The waits, and so the nodes, are the same.
PROBE_KNIFE_BODY = PROBE_BODY.replace("%s\n", "", 1)
PROBE_TICKS = 420               # the script's part is about 425 ticks (the path adds a 200-tick tail)
# Nodes of the probe script (the n-th wait of the dump): node 2 resolves into the first +fire, node 4 into the second.
PROBE_FIRE1, PROBE_FIRE2 = 2, 4

AIM_PROJECT = "tas_test_ffz_aim"
# The fire legs release the autosprint with the press and take it again after the release: held, it presses
# the sprint toggle in the same tick as the press (TASReplayer ExecuteReadyCells, then ProcessAutoSprint, both
# before the actor's update), so no sample could show the press's sprint clear (play test 2026-11-27).
AIM_BODY = ("%(zoom)s\nyawspeed(180)\nwaitPH(100)\n+autosprint\n+forward\nwaitPH(40)\n+zoom\nwaitPH(50)\n-zoom\nwaitPH(30)\n-forward\n"
	"+left\nwaitPH(100)\n-left\nknife\nwaitPH(100)\n+forward\nwaitPH(30)\n-autosprint\n+fire\nwaitPH(5)\n-fire\n+autosprint\nwaitPH(30)\n-forward\n"
	"+left\nwaitPH(100)\n-left\n%(gun)s\nwaitPH(100)\n+forward\nwaitPH(30)\n-autosprint\n+fire\nwaitPH(5)\n-fire\n+autosprint\nwaitPH(30)\n-forward\n"
	"-autosprint\nwaitPH(50)\n")
AIM_TICKS = 800                 # the script's part is about 800 ticks
# Nodes of the aim script: 2 resolves into +zoom, 3 into -zoom, 7 into the knife's +fire, 12 into the gun's +fire.
AIM_ZOOM, AIM_UNZOOM, AIM_KNIFE_FIRE, AIM_GUN_FIRE = 2, 3, 7, 12
AIM_INSIDE_ZOOM = 165           # about 25 ticks after the zoom press (node 2 at about tick 140)

RIFLE_TEXT = "tas_test_ffz_rifle.ltx"
RIFLE_BODY = "rifle\nwaitPH(100)\n+fire\nwaitPH(40)\n-fire\nwaitPH(60)\n"
RIFLE_TICKS = 200
RIFLE_FIRE = 1                  # node 1 resolves into the burst's +fire
RIFLE_INSIDE_BURST = 125

BOLT_PROJECT = "tas_test_ffz_bolt"
BOLT_BODY = "bolt\nwaitPH(%d)\n+fire\nwaitPH(5)\n-fire\nwaitPH(300)\n+zoom\nwaitPH(80)\n-zoom\nwaitPH(400)\n"
BOLT_TICKS = 885                # the wait after the first throw was 150 ticks: the bolt was not back in MS_IDLE at the
                                # zoom press, live and frozen alike (one throw in both; play test 2026-11-27)
BOLT_FIRE, BOLT_UNZOOM = 1, 4   # node 1 resolves into +fire, node 4 into -zoom

NADE_PROJECT = "tas_test_ffz_nade"
NADE_BODY = "nade\nwaitPH(100)\n+fire\nwaitPH(5)\n-fire\nwaitPH(400)\n"
NADE_TICKS = 505
PRIMED_TEXT = "tas_test_ffz_primed.ltx"
PRIMED_BODY = "nade\nwaitPH(100)\n+zoom\nwaitPH(150)\nnade\nwaitPH(50)\n-zoom\nwaitPH(400)\n"
PRIMED_TICKS = 700
PRIMED_SWITCH = 2               # node 2 resolves into the second nade pulse, the one that switches the primed grenade away

DEFAULT_SAVE = "cnpptower"       # the save copied to tas_test_base unless TAS_FFZ_SAVE names another
# Saves known to hold a rifle with no ammunition (play test 2026-11-27). The probe cannot see an empty rifle
# (it neither shoots nor raises a notice), so only these name the zoom leg's item "rifle" when no gun shot;
# any other save without a gun that shoots keeps the binoculars in hand for the zoom, and the label says so.
EMPTY_RIFLE_SAVES = ("cnpptower",)
GRENADE_FUSE_MS = 2500
TRACK_TOLERANCE = 0.05

OVERRIDES = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "0",
	"tas_replayer_saveloaded_default": "1",
	"tas_replayer_level_scripts_early": "0",
	"tas_lockstep": "0",
	"tas_strafebot": "0",
	"tas_editor_verify_pace": "fast",
}
# The grenade games (the probe, whose grenade run throws, and step 4) describe the stand-in model of design 3.3: since design
# 2026-12-08-tas-grenade-prediction (N1, its test list) they run with tas_editor_predict_grenades 0, so they stay the
# regression of the switch-0 path, the live grenade track's end included.
GRENADE_OVERRIDES = dict(OVERRIDES, tas_editor_predict_grenades="0")

STATE_LINE = re.compile(r"^\[tas_editor\] state=\S+ script=\S+ save=\S+ level=\S+ early=\d+ lockstep=(\d+) ")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=(\S+) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=(-?\d+)$")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=(-?\d+) tick=(-?\d+) text=(.*)$")
SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) pos=(\S+) (\S+) (\S+) vel=(\S+) (\S+) (\S+) yaw=(\S+) pitch=(\S+) "
	r"health=\S+ power=\S+ mstate=([0-9a-f]+) wishful=([0-9a-f]+) contact=([0-9a-f]+) item=(\S+) notices=([0-9a-f]+)$")
PROJECTILE_LINE = re.compile(r"^\[tas_editor\] projectile (\d+) kind=(\S+) section=(\S+) index=(\d+) pos=(\S+) (\S+) (\S+) "
	r"vel=(\S+) (\S+) (\S+) force=(\S+) fuse_ms=(\d+) live=([01]) impact=(-?\d+) end_index=(\d+) end=(\S+) (\S+) (\S+) cut=([01]) rest=([01])$")
PROJECTILES_COUNT = re.compile(r"^\[tas_editor\] projectiles count=(\d+)")
TRACK_LINE = re.compile(r"^\[tas_editor\] track (\d+) (\d+) ")
TRACK_POS = re.compile(r" pos=([0-9A-Fa-f]{8}) ([0-9A-Fa-f]{8}) ([0-9A-Fa-f]{8})")
TRACK_PRED = re.compile(r" pred=([0-9A-Fa-f]{8}) ([0-9A-Fa-f]{8}) ([0-9A-Fa-f]{8})")
TRACK_END = re.compile(r"^\[tas_editor\] track end count=(\d+)")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
DIFFERS_LINE = re.compile(r"^\[tas_editor\] (warning: re-run differs|re-run throw differs|checkpoint (suspect(ed|ion)|mismatch))")
# A compare-equal re-run keeps the recorded throw records and only logs "re-run throw differs" when its own
# record differs (TasEdSessionModel KeepRecordedThrows), so the printed records alone cannot show a re-run
# that threw differently: the "identical after" checks also read the log between the blocks.

# The prediction holds the release point for this many ticks before the flight starts, as the game's shell
# does (the ghost's activation and its first interpolation, design 2026-11-27-tas-physics-prediction 4.3): the
# live object may still be in hand on those samples, and the track does not mark such points, so the fit
# leaves them out.
FLIGHT_DELAY_TICKS = 2


def bits_float(text):
	return struct.unpack("<f", struct.pack("<I", int(text, 16)))[0]


def samples_block(count):
	"""The sample commands of ticks 0 to count-1, executed in one frame (the driver runs one line per frame)."""
	return "@same_frame %d\n%s" % (count, "".join("tas_editor_sample %d\n" % tick for tick in range(count)))


def block(label, samples=0, projectiles=True, extra=""):
	"""A logged block: the dump, the samples of the script's part, the projectiles."""
	return "@log ffz %s begin\ntas_editor_dump\n%s%s%s@log ffz %s end\n" % (
		label, samples_block(samples) if samples else "", "tas_editor_projectiles\n" if projectiles else "", extra, label)


def section(lines, label):
	"""The log lines between "[tas_test] ffz <label> begin" and its end."""
	out, inside = [], False
	for line in lines:
		if line.rstrip() == "[tas_test] ffz %s begin" % label:
			inside = True
		elif line.rstrip() == "[tas_test] ffz %s end" % label:
			return out
		elif inside:
			out.append(line)
	return out


def between(lines, first, last):
	"""The log lines from the begin marker of block `first` to the end marker of block `last`."""
	out, inside = [], False
	for line in lines:
		if line.rstrip() == "[tas_test] ffz %s begin" % first:
			inside = True
		if inside:
			out.append(line)
		if line.rstrip() == "[tas_test] ffz %s end" % last:
			break
	return out


class Block(object):
	"""What one logged block says: the path line, the tick length, the node ticks, the samples, the records."""

	def __init__(self, lines):
		self.path, self.tick_ms, self.nodes, self.samples, self.raw = None, 10, {}, {}, []
		self.records, self.record_lines, self.count = [], [], None
		for line in lines:
			m = STATE_LINE.match(line)
			if m:
				self.tick_ms = 10 * max(1, int(m.group(1)))
			m = PATH_LINE.match(line)
			if m:
				self.path = m
			m = NODE_LINE.match(line)
			if m:
				self.nodes[int(m.group(1))] = int(m.group(3))
			m = SAMPLE_LINE.match(line)
			if m:
				self.raw.append(line)
				self.samples[int(m.group(1))] = {
					"pos": [bits_float(m.group(i)) for i in (2, 3, 4)],
					"vel": [bits_float(m.group(i)) for i in (5, 6, 7)],
					"look": (m.group(8), m.group(9)),
					"mstate": int(m.group(10), 16), "wishful": int(m.group(11), 16),
					"notices": int(m.group(14), 16)}
			m = PROJECTILE_LINE.match(line)
			if m:
				self.record_lines.append(line)
				self.records.append({
					"i": int(m.group(1)), "kind": m.group(2), "section": m.group(3), "index": int(m.group(4)),
					"pos": [bits_float(m.group(i)) for i in (5, 6, 7)], "force": bits_float(m.group(11)),
					"fuse_ms": int(m.group(12)), "live": int(m.group(13)), "impact": int(m.group(14)),
					"end_index": int(m.group(15)), "cut": int(m.group(19)), "rest": int(m.group(20))})
			m = PROJECTILES_COUNT.match(line)
			if m:
				self.count = int(m.group(1))

	def horizon(self):
		return self.path.group(4) if self.path else None

	def path_text(self):
		return self.path.group(0) if self.path else "no path line"

	def node(self, n):
		return self.nodes.get(n, -1)

	def speed(self, tick):
		"""The horizontal speed of a sample on the ground, None in the air or when the sample is missing."""
		s = self.samples.get(tick)
		if s is None or s["mstate"] & MC_AIR:
			return None
		return math.hypot(s["vel"][0], s["vel"][2])

	def mean_speed(self, first, last):
		values = [v for v in (self.speed(t) for t in range(first, last + 1)) if v is not None]
		return sum(values) / len(values) if values else None

	def sprint(self, tick, field="mstate"):
		s = self.samples.get(tick)
		return None if s is None else bool(s[field] & MC_SPRINT)

	def notice_ticks(self, bit, first=0, last=1 << 30):
		return sorted(t for t, s in self.samples.items() if first <= t <= last and s["notices"] & bit)

	def records_equal(self, other):
		return (self.path is not None and other.path is not None and self.path.group(2) == other.path.group(2)
			and self.record_lines == other.record_lines and self.count == other.count)


def records_text(b):
	return "%s; %d records %s" % (b.path_text(), len(b.records), ", ".join("%s index=%d fuse_ms=%d force=%.2f impact=%d end_index=%d cut=%d rest=%d" % (
		r["kind"], r["index"], r["fuse_ms"], r["force"], r["impact"], r["end_index"], r["cut"], r["rest"]) for r in b.records))


def differs_between(lines, first, last):
	"""The re-run differs, re-run throw differs and checkpoint suspect or mismatch lines from block `first` to block `last`."""
	return [line for line in between(lines, first, last) if DIFFERS_LINE.match(line)]


def same_records_check(checks, text, b, other, differs):
	"""Records equal to the first block's, and no re-run between them logged a difference."""
	ok = b.records_equal(other) and not differs
	result_check(checks, text, ok, "%d records" % len(b.records), "%s%s" % (records_text(other), "; " + "; ".join(differs[:3]) if differs else ""))


def failed(checks, text, why):
	checks.append((False, "%s: %s" % (text, why)))


def result_check(checks, text, ok, good, bad):
	checks.append((ok, "%s (%s)" % (text, good) if ok else "%s: %s" % (text, bad)))


def start(h, test_name, text, timeout_s, overrides=OVERRIDES):
	h.install_test(test_name, text)
	h.write_config(overrides, test_name)
	result = h.run_game(timeout_s)
	for line in result.lines("[tas_editor] path ") + result.lines("[tas_editor] projectile") + result.lines("[tas_editor] verify=") \
			+ result.lines("[tas_editor] track end") + result.lines("[tas_editor] live ended") + result.lines("[tas_editor] warning") \
			+ result.lines("[tas_editor] error"):
		h.note("%s: %s" % (test_name, line))
	return result, h.run_problem(result)


def probe(h, checks):
	"""Which items the save can draw: {slot: bool} and {slot: "the section of its throw"}."""
	tests = h.appdata_tests_dir()
	h.install_appdata_script(PROBE_PROJECT + ".ltx", HEAD + PROBE_KNIFE_BODY)
	lines = ["@log ffz probe_all begin", "@timeout 600", "@wait_menu", "tas_editor_checkpoint_ticks 10",
		"tas_editor_open %s" % PROBE_PROJECT, "@wait editor edit"]
	text = "\n".join(lines) + "\n" + block("probe knife", PROBE_TICKS)
	for slot in PROBE_SLOTS[1:]:
		name = "tas_test_ffz_probe_%s.ltx" % slot
		h.install_appdata_file(os.path.join(tests, name), HEAD + PROBE_BODY % slot)
		text += "tas_editor_load_text %s\n@wait_frames 3\n@wait editor edit\n%s" % (name, block("probe " + slot, PROBE_TICKS))
	text += "tas_editor_close\n@wait_menu\n@log ffz probe_all end\n@flush\nquit\n"
	result, problem = start(h, "frozen_fire_zoom_probe", text, 900, GRENADE_OVERRIDES)
	present, sections, bad = {}, {}, []
	knife_shots = None
	for slot in PROBE_SLOTS:
		b = Block(section(result.log_lines, "probe " + slot))
		fire1, fire2 = b.node(PROBE_FIRE1), b.node(PROBE_FIRE2)
		if problem or b.path is None or fire1 < 0:
			present[slot] = False
			bad.append("%s: %s" % (slot, problem or "%s, fire node tick %d" % (b.path_text(), fire1)))
			continue
		shots = b.notice_ticks(NOTICE_SHOT, fire1)
		first_press = [t for t in shots if fire2 < 0 or t < fire2]
		look0 = b.samples[fire1]["look"] if fire1 in b.samples else None
		recoil = look0 is not None and any(s["look"] != look0 for t, s in b.samples.items() if t >= fire1)
		kinds = [r["kind"] for r in b.records]
		if slot == "knife":
			present[slot] = bool(shots) and not recoil
			knife_shots = shots if present[slot] else None
		elif slot == "pistol":
			# A single-shot pistol turns no view, so its shots alone tell it. They must not be the knife's:
			# with an empty pistol slot the knife stays in hand and strikes on the knife run's ticks, because
			# the pulse to the empty slot does nothing, the knife run has no slot pulse, and the frozen run is
			# deterministic.
			present[slot] = bool(shots) and (recoil or knife_shots is None or shots != knife_shots)
		elif slot == "rifle":
			present[slot] = bool(shots) and recoil
		elif slot == "binoc":
			present[slot] = not shots and not b.records
		elif slot == "nade":
			present[slot] = "grenade" in kinds
		else:
			present[slot] = "bolt" in kinds
		if present[slot] and b.records:
			sections[slot] = b.records[0]["section"]
		if slot == "rifle":
			present["rifle_auto"] = present[slot] and len(first_press) >= 2
		h.note("frozen_fire_zoom probe %s: present=%d shots=%s first_press=%d recoil=%d records=%s horizon=%s reason=%s" % (
			slot, 1 if present[slot] else 0, shots, len(first_press), 1 if recoil else 0,
			["%s/%s@%d" % (r["kind"], r["section"], r["index"]) for r in b.records], b.horizon(), b.path.group(6)))
		# Fire goes past: only a throw after which the live game slots a grenade of another section may end the
		# path (an item horizon on that throw); the last one of its section alone leaves the hands empty and goes on.
		last_grenade = b.horizon() == "item" and "thrown" in b.path.group(6) and "grenade" in kinds
		if b.horizon() != "end" and not last_grenade:
			bad.append("%s: %s" % (slot, b.path_text()))
	text = "probe: every probe ran and the path went on past fire"
	has = ", ".join(s for s in PROBE_SLOTS if present.get(s)) or "nothing"
	result_check(checks, text, not bad, "has: %s" % has, "; ".join(bad))
	for slot in PROBE_SLOTS:
		if not present.get(slot):
			h.note("frozen_fire_zoom: the save has no %s (or the probe could not tell): its checks are skipped" % slot)
	return present, sections, bool(problem)


def sprint_drop(b, press):
	"""(set before, dropped at the press, set again after) of the sprint bit around a fire press tick."""
	before = any(b.sprint(t) for t in range(press - 10, press))
	dropped = any(b.sprint(t) is False or b.sprint(t, "wishful") is False for t in range(press, press + 4))
	again = any(b.sprint(t) for t in range(press + 4, press + 30))
	return before, dropped, again


def aim(h, checks, present, save):
	gun = "pistol" if present.get("pistol") else "rifle" if present.get("rifle") else None
	# The zoom leg needs an item that aims, not one that shoots: an empty rifle aims, and without a rifle the
	# binoculars the save starts with stay in hand and aim as well (see the module text).
	zoom_item = gun or "rifle"
	aims = gun is not None or bool(present.get("binoc"))
	# What the label names: the gun, the empty rifle of a save known to hold one, else the binoculars, which
	# stay in hand when the rifle pulse finds an empty slot.
	aim_label = gun or ("rifle" if save in EMPTY_RIFLE_SAVES else "binoculars")
	if gun is None:
		h.note("frozen_fire_zoom aim: no gun shot in the probe: the shot checks are skipped, the knife stands in for the "
			"gun's fire leg, and the zoom leg draws \"rifle\" (an empty rifle aims; without one the binoculars stay)%s" % (
			"" if aims else "; no binoculars either: the aim checks are skipped"))
	h.install_appdata_script(AIM_PROJECT + ".ltx", HEAD + AIM_BODY % {"gun": gun or "knife", "zoom": zoom_item})
	rifle = bool(present.get("rifle_auto"))
	if rifle:
		h.install_appdata_file(os.path.join(h.appdata_tests_dir(), RIFLE_TEXT), HEAD + RIFLE_BODY)
	text = ("@log ffz aim_all begin\n@timeout 900\n@wait_menu\ntas_editor_checkpoint_ticks 10\ntas_editor_open %s\n@wait editor edit\n"
		% AIM_PROJECT + block("aim first", AIM_TICKS, False)
		+ "tas_editor_seek 5\n@wait editor edit\ntas_editor_seek 100000\n@wait editor edit\n"
		+ "tas_editor_seek %d\n@wait editor edit\ntas_editor_seek 100000\n@wait editor edit\n" % AIM_INSIDE_ZOOM
		+ block("aim second", AIM_TICKS, False)
		+ "tas_editor_seek 5\n@wait editor edit\ntas_editor_verify\n@wait editor edit\n" + block("aim verify", 0, False))
	if rifle:
		text += ("tas_editor_load_text %s\n@wait_frames 3\n@wait editor edit\n" % RIFLE_TEXT + block("rifle first", RIFLE_TICKS, False)
			+ "tas_editor_seek 100000\n@wait editor edit\ntas_editor_seek %d\n@wait editor edit\n" % RIFLE_INSIDE_BURST
			+ "tas_editor_seek 100000\n@wait editor edit\n" + block("rifle second", RIFLE_TICKS, False))
	text += "tas_editor_close\n@wait_menu\n@log ffz aim_all end\n@flush\nquit\n"
	result, problem = start(h, "frozen_fire_zoom_aim", text, 1200)
	b = Block(section(result.log_lines, "aim first"))
	b2 = Block(section(result.log_lines, "aim second"))

	text = "aim: the path goes on past +zoom/-zoom and +fire/-fire to its end"
	if problem or b.path is None:
		failed(checks, text, problem or "no path line")
		return
	result_check(checks, text, b.horizon() == "end", b.path_text(), b.path_text())
	h.note("frozen_fire_zoom aim: node ticks %s" % sorted(b.nodes.items()))

	zoom, unzoom = b.node(AIM_ZOOM), b.node(AIM_UNZOOM)
	if aims:
		text = "aim: walk speed on the ground while aimed (%s)" % aim_label
		run = b.mean_speed(zoom - 8, zoom - 1) if zoom >= 0 else None
		aimed = b.mean_speed(zoom + 25, unzoom - 1) if zoom >= 0 and unzoom > zoom else None
		detail = "zoom tick %d, unzoom tick %d, run %s m/s, aimed %s m/s" % (zoom, unzoom,
			"%.3f" % run if run is not None else "-", "%.3f" % aimed if aimed is not None else "-")
		ok = run is not None and aimed is not None and run > 1.0 and 0.3 < aimed < 0.75 * run
		result_check(checks, text, ok, detail, detail)

		text = "aim: no sprint while aimed, the sprint again after the release"
		before = any(b.sprint(t) for t in range(zoom - 10, zoom))
		clear = zoom >= 0 and unzoom > zoom + 5 and all(b.sprint(t) is False for t in range(zoom + 5, unzoom))
		again = any(b.sprint(t) for t in range(unzoom + 1, unzoom + 30))
		detail = "sprint before %d, clear while aimed %d, again %d; mstate %s" % (before, clear, again,
			["%d:%x" % (t, b.samples[t]["mstate"]) for t in range(zoom - 2, unzoom + 6) if t in b.samples][::4])
		result_check(checks, text, before and clear and again, detail, detail)

	for label, node, run_it in (("knife", AIM_KNIFE_FIRE, True), (gun or "knife", AIM_GUN_FIRE, gun is not None)):
		if not run_it:
			continue
		press = b.node(node)
		text = "aim: the %s's fire press drops the sprint and the autosprint brings it back" % label
		before, dropped, again = sprint_drop(b, press)
		detail = "press tick %d, sprint before %d, dropped %d, again %d; mstate/wishful %s" % (press, before, dropped, again,
			["%d:%x/%x" % (t, b.samples[t]["mstate"], b.samples[t]["wishful"]) for t in range(press - 1, press + 6) if t in b.samples])
		result_check(checks, text, press >= 0 and before and dropped and again, detail, detail)

	shot_tick = -1
	if gun is not None:
		press = b.node(AIM_GUN_FIRE)
		shots = b.notice_ticks(NOTICE_SHOT, press, press + 15) if press >= 0 else []
		shot_tick = shots[0] if shots else -1
		text = "aim: the %s's shot carries bit 18 (shot not flown)" % gun
		result_check(checks, text, bool(shots), "press tick %d, shot samples %s" % (press, shots),
			"press tick %d, no bit 18 in ticks %d to %d; every bit-18 tick %s" % (press, press, press + 15, b.notice_ticks(NOTICE_SHOT)))
	h.note("frozen_fire_zoom aim: knife strike samples with bit 18: %s" % b.notice_ticks(NOTICE_SHOT, b.node(AIM_KNIFE_FIRE), b.node(AIM_KNIFE_FIRE) + 15))

	text = "aim: the seeks (forward, and back into the aimed span) reproduce every sample, nothing differs or mismatches"
	differs = [line for line in between(result.log_lines, "aim first", "aim second") if DIFFERS_LINE.match(line)]
	ok = b2.path is not None and b.path.group(0) == b2.path.group(0) and b.raw == b2.raw and len(b.raw) == AIM_TICKS and not differs
	result_check(checks, text, ok, b.path_text(), differs or "%d and %d sample lines; paths %s / %s" % (
		len(b.raw), len(b2.raw), b.path_text(), b2.path_text()))

	text = "aim: the verification of the zoom, knife and %s script" % (gun or "knife")
	verify = None
	for line in section(result.log_lines, "aim verify"):
		m = VERIFY_LINE.match(line)
		if m:
			verify = (m.group(1), int(m.group(2)), m.group(3))
	if verify is None:
		failed(checks, text, "no verify line")
	else:
		h.note("frozen_fire_zoom aim verdict: verify=%s verify_tick=%d verify_reason=%s (first %s shot sample %d)" % (verify + (gun or "-", shot_tick)))
		ok = verify[0] == "VERIFIED" or (verify[0] == "DIFFERS" and shot_tick >= 0 and verify[1] >= shot_tick - 1)
		result_check(checks, text, ok, "verify=%s verify_tick=%d (a DIFFERS at or after the shot of sample %d is the recoil's known limit)" % (
			verify[0], verify[1], shot_tick), "verify=%s verify_tick=%d verify_reason=%s, first shot sample %d" % (verify + (shot_tick,)))

	if not rifle:
		h.note("frozen_fire_zoom: no auto rifle: the burst checks are skipped")
		return
	r1 = Block(section(result.log_lines, "rifle first"))
	r2 = Block(section(result.log_lines, "rifle second"))
	text = "rifle: the burst shoots and its recoil turns the view between shots"
	press = r1.node(RIFLE_FIRE)
	shots = r1.notice_ticks(NOTICE_SHOT, max(press, 0), press + 50) if press >= 0 else []
	looks = [r1.samples[t]["look"] for t in shots]
	turns = sum(1 for a, c in zip(looks, looks[1:]) if a != c)
	detail = "%s; press tick %d, shot samples %s, yaw/pitch changes between shots %d" % (r1.path_text(), press, shots, turns)
	result_check(checks, text, r1.horizon() == "end" and len(shots) >= 2 and turns >= 1, detail, detail)
	text = "rifle: the re-run from a checkpoint inside the burst reproduces every sample"
	differs = [line for line in between(result.log_lines, "rifle first", "rifle second") if DIFFERS_LINE.match(line)]
	ok = r1.path is not None and r2.path is not None and r1.path.group(0) == r2.path.group(0) and r1.raw == r2.raw and len(r1.raw) == RIFLE_TICKS and not differs
	result_check(checks, text, ok, r1.path_text(), differs or "%d and %d sample lines; paths %s / %s" % (
		len(r1.raw), len(r2.raw), r1.path_text(), r2.path_text()))


def track_points(lines, i):
	"""{k: (pos, pred)} of the live flight track of throw i; pred is None where the line has none."""
	points = {}
	for line in lines:
		m = TRACK_LINE.match(line)
		if not m or int(m.group(1)) != i:
			continue
		pos, pred = TRACK_POS.search(line), TRACK_PRED.search(line)
		points[int(m.group(2))] = ([bits_float(pos.group(j)) for j in (1, 2, 3)] if pos else None,
			[bits_float(pred.group(j)) for j in (1, 2, 3)] if pred else None)
	return points


def track_fit(points, impact):
	"""(offset, max error, compared points) of the best start offset d: track point k against pred point k - d,
	for the prediction's points from the end of its held start (FLIGHT_DELAY_TICKS) to before its first impact
	(to its end when it has none). With the held start the live track lines up at offset 0."""
	pred = dict((k, p[1]) for k, p in points.items() if p[1] is not None)
	pos = dict((k, p[0]) for k, p in points.items() if p[0] is not None)
	best = None
	for d in range(-3, 8):
		errors = []
		for k, p in pos.items():
			j = k - d
			# The held start's points are left out: the live object may still be the attached item there.
			if j < FLIGHT_DELAY_TICKS or j not in pred or (impact >= 0 and j >= impact):
				continue
			errors.append(math.sqrt(sum((p[a] - pred[j][a]) ** 2 for a in range(3))))
		if len(errors) >= 3 and (best is None or max(errors) < best[1]):
			best = (d, max(errors), len(errors))
	return best


def held_start_errors(points):
	"""The errors (m) of the held start's track points at offset 0, logged only: the item may still be in hand there."""
	out = []
	for k in range(FLIGHT_DELAY_TICKS + 1):
		p = points.get(k)
		if p is None or p[0] is None or p[1] is None:
			out.append("%d:-" % k)
		else:
			out.append("%d:%.4f" % (k, math.sqrt(sum((p[0][a] - p[1][a]) ** 2 for a in range(3)))))
	return " ".join(out)


def bolt(h, checks):
	h.install_appdata_script(BOLT_PROJECT + ".ltx", HEAD + BOLT_BODY % 100)
	text = ("@log ffz bolt_all begin\n@timeout 900\n@wait_menu\ntas_editor_checkpoint_ticks 10\ntas_editor_open %s\n@wait editor edit\n"
		% BOLT_PROJECT + block("bolt first", BOLT_TICKS)
		+ "tas_editor_seek 100000\n@wait editor edit\ntas_editor_seek 105\n@wait editor edit\ntas_editor_seek 100000\n@wait editor edit\n"
		+ block("bolt motion")
		+ "tas_editor_seek 165\n@wait editor edit\ntas_editor_seek 100000\n@wait editor edit\n" + block("bolt flight")
		+ "tas_editor_checkpoints 0\ntas_editor_seek 50\n@wait editor edit\ntas_editor_seek 100000\n@wait editor edit\ntas_editor_checkpoints 1\n"
		+ block("bolt reload")
		+ "tas_editor_item_set 1 -1 waitPH(101)\n@wait_frames 3\n@wait editor edit\n" + block("bolt later")
		+ "tas_editor_item_set 1 -1 waitPH(100)\n@wait_frames 3\n@wait editor edit\n" + block("bolt back")
		+ "tas_editor_reset\n@wait_frames 3\n@wait editor edit\n" + block("bolt reset")
		+ "tas_editor_seek 5\n@wait editor edit\ntas_editor_verify\n@wait editor edit\n"
		+ "@log ffz bolt verify begin\ntas_editor_dump\ntas_editor_projectiles live\ntas_editor_projectile_track 0\n"
		+ "tas_editor_projectile_track 1\n@log ffz bolt verify end\n"
		+ "tas_editor_item_del 1 0\n@wait_frames 3\n@wait editor edit\n" + block("bolt removed")
		+ "tas_editor_close\n@wait_menu\n@log ffz bolt_all end\n@flush\nquit\n")
	result, problem = start(h, "frozen_fire_zoom_bolt", text, 1500)
	b = Block(section(result.log_lines, "bolt first"))
	text = "bolt: two throws, by fire and by zoom: records kind=bolt with bit 22 on their samples"
	if problem or b.path is None:
		failed(checks, text, problem or "no path line")
		return
	fire, unzoom = b.node(BOLT_FIRE), b.node(BOLT_UNZOOM)
	bolts = [r for r in b.records if r["kind"] == "bolt"]
	bad = []
	if b.horizon() != "end":
		bad.append(b.path_text())
	if len(bolts) != 2 or len(b.records) != 2 or b.count != 2:
		bad.append("count=%s, %d bolt records" % (b.count, len(bolts)))
	else:
		if not fire < bolts[0]["index"] < unzoom:
			bad.append("first throw at %d, not between the fire press %d and the release %d" % (bolts[0]["index"], fire, unzoom))
		if not bolts[1]["index"] > unzoom:
			bad.append("second throw at %d, not after the release %d" % (bolts[1]["index"], unzoom))
		for r in bolts:
			if not 2500 <= r["fuse_ms"] <= 3500:
				bad.append("fuse_ms=%d" % r["fuse_ms"])
			s = b.samples.get(r["index"])
			if s is None or not s["notices"] & NOTICE_BOLT:
				bad.append("sample %d notices %s" % (r["index"], "%x" % s["notices"] if s else "missing"))
	h.note("frozen_fire_zoom bolt: fire node %d, release node %d; %s; bit-22 samples %s" % (fire, unzoom, records_text(b), b.notice_ticks(NOTICE_BOLT)))
	result_check(checks, text, not bad, records_text(b), "; ".join(bad) + "; " + records_text(b))

	for label, what in (("motion", "a seek re-run from the checkpoint inside the throw's motion"),
			("flight", "a seek re-run from a checkpoint inside the flight"),
			("reload", "a re-run by reload with checkpoints off"),
			("back", "an edit before the throw and its undoing (re-simulations from a checkpoint)"),
			("reset", "a reset by reload")):
		other = Block(section(result.log_lines, "bolt " + label))
		text = "bolt: the records are identical after %s" % what
		same_records_check(checks, text, b, other, differs_between(result.log_lines, "bolt first", "bolt " + label))

	later = Block(section(result.log_lines, "bolt later"))
	text = "bolt: the edit of the wait before the throws moves both records one tick later"
	ok = (len(later.records) == len(b.records) == 2 and all(r2["index"] == r1["index"] + 1 for r1, r2 in zip(b.records, later.records))
		and all(r2["kind"] == r1["kind"] for r1, r2 in zip(b.records, later.records)))
	result_check(checks, text, ok, records_text(later), records_text(later))

	removed = Block(section(result.log_lines, "bolt removed"))
	text = "bolt: the edit that removes the +fire removes its record"
	ok = (removed.path is not None and len(removed.records) == len(b.records) - 1 and removed.count == len(removed.records)
		and all(r["index"] > unzoom for r in removed.records))
	result_check(checks, text, ok, records_text(removed), records_text(removed))

	verify_lines = section(result.log_lines, "bolt verify")
	for line in verify_lines:
		m = VERIFY_LINE.match(line)
		if m:
			h.note("frozen_fire_zoom bolt verdict: %s" % line)
	live = [r for r in Block(verify_lines).records if r["live"] == 1]
	text = "bolt: the live run's flights follow the prediction within %.2f m up to the first impact" % TRACK_TOLERANCE
	if len(live) != 2:
		failed(checks, text, "%d live throw records (want 2): %s" % (len(live), records_text(Block(verify_lines))))
		return
	# The prediction's first impact: the predicted path's record of the same sample (the live records have none:
	# a live object's contacts are not latched).
	predicted = Block(section(result.log_lines, "bolt reset")).records
	bad, good = [], []
	for i, r in enumerate(live):
		points = track_points(verify_lines, i)
		same = [p for p in predicted if p["index"] == r["index"] and p["kind"] == r["kind"]]
		impact = same[0]["impact"] if same else r["impact"]
		fit = track_fit(points, impact)
		if fit is None:
			bad.append("throw %d: %d track points, no fit of 3 points (impact %d)" % (i, len(points), impact))
			continue
		h.note("frozen_fire_zoom bolt track %d: start offset %d ticks, max error %.4f m over %d points, impact point %d; held start %s" % (
			i, fit[0], fit[1], fit[2], impact, held_start_errors(points)))
		# The prediction holds the start as the game's shell does, so any offset but 0 means the flight starts on another tick.
		(good if fit[0] == 0 and fit[1] <= TRACK_TOLERANCE else bad).append("throw %d: offset %d (want 0), max %.4f m over %d points" % ((i,) + fit))
	result_check(checks, text, not bad, "; ".join(good), "; ".join(bad + good))


def grenade(h, checks):
	h.install_appdata_script(NADE_PROJECT + ".ltx", HEAD + NADE_BODY)
	h.install_appdata_file(os.path.join(h.appdata_tests_dir(), PRIMED_TEXT), HEAD + PRIMED_BODY)
	text = ("@log ffz nade_all begin\n@timeout 900\n@wait_menu\ntas_editor_checkpoint_ticks 10\ntas_editor_open %s\n@wait editor edit\n"
		% NADE_PROJECT + block("nade first", NADE_TICKS)
		+ "tas_editor_seek 100000\n@wait editor edit\ntas_editor_seek 105\n@wait editor edit\ntas_editor_seek 100000\n@wait editor edit\n"
		+ block("nade seek")
		+ "tas_editor_reset\n@wait_frames 3\n@wait editor edit\n" + block("nade reset")
		+ "tas_editor_load_text %s\n@wait_frames 3\n@wait editor edit\n" % PRIMED_TEXT + block("nade primed", PRIMED_TICKS)
		+ "tas_editor_close\n@wait_menu\n@log ffz nade_all end\n@flush\nquit\n")
	result, problem = start(h, "frozen_fire_zoom_nade", text, 1200, GRENADE_OVERRIDES)
	b = Block(section(result.log_lines, "nade first"))
	text = "grenade: the throw's record (fuse 2500 ms, its end at the fuse, bit 21, unvouched from its sample)"
	if problem or b.path is None:
		failed(checks, text, problem or "no path line")
		return
	nades = [r for r in b.records if r["kind"] == "grenade"]
	if len(nades) != 1:
		failed(checks, text, records_text(b))
	else:
		r = nades[0]
		want_end = r["index"] + int(math.ceil(GRENADE_FUSE_MS / float(b.tick_ms)))
		s = b.samples.get(r["index"])
		last = b.horizon() == "item" and "thrown" in b.path.group(6)
		bad = []
		if r["fuse_ms"] != GRENADE_FUSE_MS:
			bad.append("fuse_ms=%d" % r["fuse_ms"])
		# The flight is the ghost's (design 2026-11-27-tas-physics-prediction, 6.2): it ends at the fuse, or is cut at
		# the path's last sample when the run ends first (the item horizon).
		last_sample = int(b.path.group(1)) - 1
		if r["cut"]:
			if r["end_index"] != last_sample or want_end <= last_sample:
				bad.append("cut=1 with end_index=%d, the path's last sample %d, the fuse's end %d" % (r["end_index"], last_sample, want_end))
		elif r["end_index"] != want_end:
			bad.append("end_index=%d, want %d (tick %d ms)" % (r["end_index"], want_end, b.tick_ms))
		if s is None or not s["notices"] & NOTICE_GRENADE:
			bad.append("sample %d notices %s" % (r["index"], "%x" % s["notices"] if s else "missing"))
		if int(b.path.group(7)) != r["index"]:
			bad.append("unvouched_from %s, the throw's sample %d" % (b.path.group(7), r["index"]))
		if b.horizon() != "end" and not last:
			bad.append(b.path_text())
		h.note("frozen_fire_zoom grenade: %s (section %s, end_index - index = %d at %d ms ticks)%s" % (
			records_text(b), r["section"], r["end_index"] - r["index"], b.tick_ms,
			"; the last %s: the live game slots a grenade of another section, the path ends at the item horizon" % r["section"] if last else ""))
		result_check(checks, text, not bad, records_text(b), "; ".join(bad) + "; " + records_text(b))

	for label, what in (("seek", "a seek re-run from the checkpoint inside the throw's motion"), ("reset", "a reset by reload")):
		other = Block(section(result.log_lines, "nade " + label))
		text = "grenade: the records are identical after %s" % what
		same_records_check(checks, text, b, other, differs_between(result.log_lines, "nade first", "nade " + label))

	primed = Block(section(result.log_lines, "nade primed"))
	text = "grenade: a primed grenade switched away by a second nade pulse is thrown"
	switch = primed.node(PRIMED_SWITCH)
	thrown = [r for r in primed.records if r["kind"] == "grenade" and switch >= 0 and switch <= r["index"] <= switch + 15]
	s = primed.samples.get(thrown[0]["index"]) if thrown else None
	ok = bool(thrown) and s is not None and bool(s["notices"] & NOTICE_GRENADE) and thrown[0]["fuse_ms"] == GRENADE_FUSE_MS
	result_check(checks, text, ok, "nade pulse tick %d; %s" % (switch, records_text(primed)), "nade pulse tick %d; %s" % (switch, records_text(primed)))


def run(h, options):
	# cnpptower has no knife, pistol, loaded gun or grenade, so a save that has them can be named to run those
	# checks too; the probe still finds what the save holds and skips the rest.
	save = os.environ.get("TAS_FFZ_SAVE", "").strip() or DEFAULT_SAVE
	h.note("frozen_fire_zoom: the test base save is %s (TAS_FFZ_SAVE, default %s)" % (save, DEFAULT_SAVE))
	h.install_saves({"tas_test_base": save})
	checks = []
	present, sections, probe_failed = probe(h, checks)
	if probe_failed:
		# The design's save has a knife, a pistol and a zoomable weapon: the aim variant still runs with them.
		present = {"knife": True, "pistol": True}
		h.note("frozen_fire_zoom: the probe failed: the aim variant runs with the pistol, the throws are skipped")
	aim(h, checks, present, save)
	if present.get("bolt"):
		bolt(h, checks)
	else:
		h.note("frozen_fire_zoom: no bolt: the bolt checks are skipped")
	if present.get("nade"):
		h.note("frozen_fire_zoom: the grenade in the save: %s" % sections.get("nade", "-"))
		grenade(h, checks)
	else:
		h.note("frozen_fire_zoom: no grenade: the grenade checks are skipped")
	return checks
