"""A use on a lootable corpse is predicted in a frozen run (design 2026-12-01-tas-corpse-use-prediction).

Inputs, only read: the user's save radarstart.sav (<TAS_USER_APPDATA>/savedgames) and script radmain.ltx
(<TAS_USER_APPDATA>/tas_scripts). The script runs from the start zone on l10_radar to a dead stalker
(rad_stalker_dead, id 10822) and ends with
	"... pitch(80);ground();-moveleft; yaw(-14.349); use;mouse1click; cursorX(880); cursorY(960);mouse1click;
	waitPH(1);use; waitPH(110);-autosprint;-forward".
Live, the use opens the loot window, the clicks take every item (Take All), the second use closes it one tick
later; the use tick's mstate_wishful loses forward, the next tick has it again.

Before the corpse-ragdoll change (design 2026-12-01-tas-corpse-ragdoll-prediction) the frozen world kept the freshly
spawned corpse in its unsettled tick-0 pose: the prediction landed on a corpse bone at tick 1371 (a shell contact notice,
verify DIFFERS there) and the use ran one tick early and missed. Now the dead ragdoll joins the simulated set, settles and
sleeps as live (it gets the NC class bit and the actor passes through it), so the user's own script is the main case: the
prediction equals live through the landing and the pitch(80) use opens the loot window mirror on the live use tick.

With tas_editor_predict_loot 1 (the default from step S3 of plan 2026-12-03-tas-loot-live-vs-true, A1) the frozen tick
opens the game's own loot window (CUICarBodyWnd) instead of the mirror. TasFrozenWindows.cpp prints the same "loot open" /
"loot close" lines for it. From step S4 (A2) the frozen tick runs the window's transfer as live (the server's frozen filter
lets the reject and take pass): the loot click and the fire hold's press in the window take the items in the prediction
too, so they get no point notice (bit 17) any more. The two bit-17 checks (radmain, radfire) were turned around in S4
(plan A2; the notices "the items it takes live are not moved" end at switch 1); every other check is unchanged.

Installed for the run (cleanup() removes them): savedgames/tas_test_radmain.sav (radarstart.sav) and projects with
save_name = tas_test_radmain:
	tas_test_radmain  the user's script.
	tas_test_radp60   the same with pitch(80) replaced by pitch(60). Live and predicted the crosshair now misses the
	                  corpse at the settled pose (the use is not run, bit 16); kept as a second "miss" case.
	tas_test_radneg   the user's script with pitch(80) replaced by pitch(-30): the crosshair is off the corpse.
	tas_test_radesc   the user's script with the second use replaced by escape.
	tas_test_radpause the user's script with the second use pressed while the script's pause holds the game, with a click
	                  (pause;use;mouse1click;pause): the paused window takes no key, so the mirror stays open.
	tas_test_radfire  the user's script with the clicks replaced by a fire hold (+fire ... -fire): live the window takes
	                  the press of MOUSE_1 as a click, so the hold gets the loot click's notice.
The console values are the other machine's (the user's user.ltx) where they matter; nothing autostarts beside
the session (tas_replayer_level_scripts 0, the active level scripts of l10_radar switched off).

One game start: radneg, radesc, radpause and radfire are opened, dumped and sampled around the use; radp60: dump,
notices, samples, the prediction's trace, tas_editor_verify (live) and the live trace; radmain: dump, notices, samples,
the prediction's trace, a seek to SEEK_TICK (a checkpoint before the use) and one to the end (the re-run through the
use), dump and samples again, then tas_editor_verify and the live trace.

Checks:
- radmain: "phys join id=10822 ... tick=0 ... ragdoll=1" at the freeze; no "phys foreign contact ... id=10822"; no
  notice with bit 0 (shell contact) and none with bit 24 (touched while settling); the predicted trace equals the live
  trace row for row through tick 1374 (first difference not before 1375, live's own spread from the loot items); the use
  tick T (the tick of the last ground() node) has no bit 16 and its item is not use; "loot open tick=T owner=10822" and
  "loot close tick=T+1 by=use" (and again in the seek's re-run); the samples at T have mstate_wishful without the
  forward bit and T+1 with it; the forward drop is on the live trace's drop tick and forward is back at T+1 in both; no
  point notice (bit 17) on T: the click's transfer runs in the prediction (S4, A2); the seek re-run reproduces the samples and
  prints no "re-run differs" or checkpoint suspect or mismatch line; the path ends at its end and its unvouched tick is
  not earlier than UNVOUCHED_BEFORE (the beyond-online notice from 1343 stays).
- radp60: the use stays unvouched (bit 16, item=use) and no loot mirror opens; whether its live run opened the window
  (a forward drop in its live trace) is printed.
- radneg: the use keeps bit 16 with item=use and the reason "use at tick N is not run in the prediction"; no
  "loot open" line.
- radesc: "loot close tick=T+1 by=escape"; the escape has no bit 16 and no item (no main menu mirror).
- radpause: the mirror opens at T and no "loot close ... by=use" follows (the paused window does not act on the use,
  CUIDialogWnd::IR_process); the paused click raises no bit 17 (T+1 to T+3); forward stays off at T+3.
- radfire: the mirror opens at T and closes at T+1 by=use; the sample at T has neither bit 17 nor bit 16 (the fire hold's
  MOUSE_1 press is a click in the real window, which the prediction runs as live from S4, A2).
- the verifies: their verdicts and ticks are printed; VERIFIED is not required (known divergences: the beyond-online
  notice from about tick 1343, live's own spread once the loot items touch the actor from about tick 1375).
"""
import os
import re

NAME = "frozen_corpse_use"
ORDER = 99

USER_SAVE = "radarstart"
USER_SCRIPT = "radmain.ltx"
SAVE = "tas_test_radmain"
MAIN = "tas_test_radmain"
P60 = "tas_test_radp60"
NEG = "tas_test_radneg"
ESC = "tas_test_radesc"
PAUSE = "tas_test_radpause"
FIRE = "tas_test_radfire"
CORPSE_ID = 10822					# rad_stalker_dead in radarstart.sav
SAMPLE_FROM, SAMPLE_TO = 1330, 1420	# the use is at tick 1373
SEEK_TICK = 1300					# a checkpoint before the use (interval 25)
UNVOUCHED_BEFORE = 1343				# the path's unvouched tick (beyond online)
SAME_THROUGH = 1374					# the prediction equals live through this tick (the landing is at 1373)
TRACES = {"p60_pred": "corpse_p60_pred", "p60_live": "corpse_p60_live", "main_pred": "corpse_main_pred", "main_live": "corpse_main_live"}

NOTICE_NOT_RUN = 1 << 16			# eNoticeItemNotRun (TasEdWorld.h)
NOTICE_NO_EFFECT = 1 << 17			# eNoticeItemNoEffect: c_loot_click_notice (TasEdSession.cpp)
NOTICE_SHELL = 1 << 0				# eNoticeShellContact
NOTICE_SETTLING = 1 << 24			# eNoticeSettlingContact (design 2026-12-01-tas-corpse-ragdoll-prediction, 6)
FORWARD = 1							# mcFwd (actor_defs.h)
CLICK_REASON = "is not run in the prediction: it clicks in the loot window, and the items it takes live are not moved"

PITCH = "pitch(80)"
USE_LINE = "use;mouse1click; cursorX(880); cursorY(960);mouse1click;waitPH(1);use;"
ESC_LINE = "use;mouse1click; cursorX(880); cursorY(960);mouse1click;waitPH(1);escape;"
PAUSE_LINE = "use;mouse1click; cursorX(880); cursorY(960);mouse1click;waitPH(1);pause;use;mouse1click;pause;"
FIRE_LINE = "use;+fire; cursorX(880); cursorY(960);-fire;waitPH(1);use;"

# The other machine's user.ltx where it matters (the baseline playtest of 2026-12-01).
CONFIG = {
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
	"tas_editor_verify_pace": "fast",
	"tas_editor_checkpoint_ticks": "25",
}

VARIANT = """@log corpse %(label)s begin
tas_editor_open %(key)s
@wait editor edit
tas_editor_dump
tas_editor_notices
%(samples)s@log corpse %(label)s end
@flush
tas_editor_close discard
@wait_menu
"""

VERIFIED = """@log corpse %(label)s begin
tas_editor_open %(key)s
@wait editor edit
tas_editor_dump
tas_editor_notices
%(samples)stas_editor_export_trace %(pred)s
@log corpse %(label)s end
@flush
%(seek)stas_editor_verify
@wait editor edit
@log corpse %(label)s_verify begin
tas_editor_dump
tas_editor_export_trace %(live)s live
@log corpse %(label)s_verify end
@flush
tas_editor_close discard
@wait_menu
"""

SEEK = """@log corpse seek begin
tas_editor_seek %(tick)d
@wait editor edit
tas_editor_seek 100000
@wait editor edit
tas_editor_dump
%(samples)s@log corpse seek end
@flush
"""

TEST = """@log corpse run begin
@timeout 1500
@wait_menu
%(body)s@log corpse run end
@flush
quit
"""

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=\S+ status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=(-?\d+)$")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=(-?\d+) tick=(-?\d+) text=(.*)$")
SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) .* mstate=([0-9a-f]+) wishful=([0-9a-f]+) contact=\S+ item=(\S+) notices=([0-9a-f]+)$")
NOTICE_LINE = re.compile(r"^\[tas_editor\] notice tick=(\d+) bits=([0-9a-f]+) unvouching=(\d) reason=(.*)$")
LOOT_OPEN = re.compile(r"^\[tas_editor\] loot open tick=(-?\d+) owner=(\d+) name=(\S*) items=(\d+)$")
LOOT_CLOSE = re.compile(r"^\[tas_editor\] loot close tick=(-?\d+) by=(\S+)$")
JOIN_LINE = re.compile(r"^\[tas_editor\] phys join id=(\d+) name=(\S+) tick=(\d+) active=(\d) scripted=(\d) live_projectile=(\d) ragdoll=(\d) influenced=(\d) legacy=(\d) proc=(\d)$")
FOREIGN_LINE = re.compile(r"^\[tas_editor\] phys foreign contact notices=(\S+) id=(\d+) name=(\S+) by=(\S+) tick=(\d+)")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
DIFFERS_LINE = re.compile(r"^\[tas_editor\] (warning: re-run differs|checkpoint (suspect(ed|ion)|mismatch))")
# The known latent checkpoint compare of the render-dependent near-character set (TasEdSavestateActor.cpp), not caused by
# the loot mirror: noted, not failed.
FEEL_TOUCH = "m_feel_touch"


def section(lines, label):
	"""The log lines between "[tas_test] corpse <label> begin" and its end."""
	out, inside = [], False
	for line in lines:
		if line.startswith("[tas_test] corpse %s begin" % label):
			inside = True
		elif line.startswith("[tas_test] corpse %s end" % label):
			return out
		elif inside:
			out.append(line)
	return out


class Dump(object):
	"""What one section's dump, notices, samples and loot lines say."""

	def __init__(self, lines):
		self.path, self.nodes, self.samples, self.raw, self.notices = None, [], {}, [], []
		self.opens, self.closes, self.verify, self.joins, self.foreign = [], [], None, [], []
		for line in lines:
			m = JOIN_LINE.match(line)
			if m:
				self.joins.append(m)
			m = FOREIGN_LINE.match(line)
			if m:
				self.foreign.append(m)
			m = PATH_LINE.match(line)
			if m:
				self.path = m
			m = NODE_LINE.match(line)
			if m:
				self.nodes.append((int(m.group(1)), int(m.group(3)), m.group(4)))
			m = SAMPLE_LINE.match(line)
			if m:
				self.samples[int(m.group(1))] = (int(m.group(2), 16), int(m.group(3), 16), m.group(4), int(m.group(5), 16))
				self.raw.append(line)
			m = NOTICE_LINE.match(line)
			if m:
				self.notices.append((int(m.group(1)), int(m.group(2), 16), int(m.group(3)), m.group(4)))
			m = LOOT_OPEN.match(line)
			if m:
				self.opens.append((int(m.group(1)), int(m.group(2)), m.group(3), int(m.group(4))))
			m = LOOT_CLOSE.match(line)
			if m:
				self.closes.append((int(m.group(1)), m.group(2)))
			m = VERIFY_LINE.match(line)
			if m:
				self.verify = m

	def use_tick(self):
		"""The tick of the last ground() node: the use runs right after it in the same tick."""
		ticks = [tick for _, tick, text in self.nodes if text.strip() == "ground()"]
		return ticks[-1] if ticks else -1

	def path_text(self):
		return self.path.group(0) if self.path else "no path line"

	def verify_text(self):
		return self.verify.group(0) if self.verify else "no verify line"

	def path_not_worse(self):
		"""The path ends at its end and is unvouched no earlier than UNVOUCHED_BEFORE."""
		return (self.path is not None and self.path.group(3) == "end"
			and (int(self.path.group(6)) < 0 or int(self.path.group(6)) >= UNVOUCHED_BEFORE))


def read_trace(path):
	"""{tick: (mstate, mstate_wishful, airborne)} of a trace."""
	rows = {}
	if path and os.path.isfile(path):
		with open(path, "r", encoding="ascii", errors="replace") as f:
			for line in f:
				if line.strip() and not line.startswith("#"):
					fields = line.split()
					rows[int(fields[0])] = (int(fields[11]), int(fields[12]), int(fields[13]) if len(fields) > 13 else -1)
	return rows


def read_rows(path):
	"""{tick: the whole row} of a trace."""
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


def forward_drop(rows, start):
	"""(drop tick, landing tick) of a trace: the first tick from start whose wish has no forward bit, and the last
	tick at or before it where the actor touched the ground after being airborne (without a drop: the last landing of
	the trace); -1 where there is none."""
	drop = next((t for t in sorted(rows) if t >= start and not rows[t][1] & FORWARD), -1)
	land = -1
	for t in sorted(rows):
		if drop >= 0 and t > drop:
			break
		if t >= start and rows[t][2] == 0 and rows.get(t - 1, (0, 0, 0))[2] == 1:
			land = t
	return drop, land


def script_variant(text, *replace):
	"""The user's script with save_name = SAVE and each (old, new) text replaced; raises when an old text is not
	there exactly once."""
	out = []
	for line in text.splitlines():
		if line.strip().lower().startswith("save_name"):
			line = "save_name = %s" % SAVE
		out.append(line)
	text = "\n".join(out) + "\n"
	for old, new in replace:
		if text.count(old) != 1:
			raise ValueError("the script %s has %d times %r, not once" % (USER_SCRIPT, text.count(old), old))
		text = text.replace(old, new)
	return text


def run(h, options):
	user_text = h.read_text(os.path.join(h.USER_APPDATA, "tas_scripts", USER_SCRIPT))
	h.install_user_save(USER_SAVE, SAVE)
	h.install_appdata_script(MAIN + ".ltx", script_variant(user_text))
	h.install_appdata_script(P60 + ".ltx", script_variant(user_text, (PITCH, "pitch(60)")))
	h.install_appdata_script(NEG + ".ltx", script_variant(user_text, (PITCH, "pitch(-30)")))
	h.install_appdata_script(ESC + ".ltx", script_variant(user_text, (USE_LINE, ESC_LINE)))
	h.install_appdata_script(PAUSE + ".ltx", script_variant(user_text, (USE_LINE, PAUSE_LINE)))
	h.install_appdata_script(FIRE + ".ltx", script_variant(user_text, (USE_LINE, FIRE_LINE)))
	h.hide_level_scripts("l10_radar")
	samples = "".join("tas_editor_sample %d\n" % t for t in range(SAMPLE_FROM, SAMPLE_TO + 1))
	body = "".join(VARIANT % {"label": label, "key": key, "samples": samples} for label, key in (("neg", NEG), ("esc", ESC), ("pause", PAUSE), ("fire", FIRE)))
	body += VERIFIED % {"label": "p60", "key": P60, "samples": samples, "pred": TRACES["p60_pred"], "live": TRACES["p60_live"],
		"seek": ""}
	body += VERIFIED % {"label": "main", "key": MAIN, "samples": samples, "pred": TRACES["main_pred"], "live": TRACES["main_live"],
		"seek": SEEK % {"tick": SEEK_TICK, "samples": samples}}
	h.install_test("frozen_corpse_use", TEST % {"body": body})
	h.write_config(CONFIG, "frozen_corpse_use")
	for name in TRACES.values():
		h.keep_trace(name, "stale")
	result = h.run_game(1600)
	kept = dict((key, h.keep_trace(name, "frozen_corpse_use")) for key, name in TRACES.items())
	for line in result.lines("[tas_editor]"):
		if not line.startswith(("[tas_editor] sample ", "[tas_editor] phys ", "[tas_editor] side contact", "[tas_editor] row ")):
			h.note(line)
	problem = h.run_problem(result)
	p60 = Dump(section(result.log_lines, "p60"))
	seek = Dump(section(result.log_lines, "seek"))
	p60_verify = Dump(section(result.log_lines, "p60_verify"))
	main = Dump(section(result.log_lines, "main"))
	main_verify = Dump(section(result.log_lines, "main_verify"))
	neg = Dump(section(result.log_lines, "neg"))
	esc = Dump(section(result.log_lines, "esc"))
	pause = Dump(section(result.log_lines, "pause"))
	fire = Dump(section(result.log_lines, "fire"))
	checks = [(not problem, "the game run ends normally: %s" % (problem or "log %s" % result.log_copy))]

	# a) The user's script: the corpse settled as live, the landing and the use as live.
	joins = [m for m in main.joins if int(m.group(1)) == CORPSE_ID]
	text = "radmain: the corpse joins at the freeze as a settling ragdoll (phys join id=%d tick=0 ragdoll=1 influenced=0 legacy=0)" % CORPSE_ID
	ok = bool(joins) and all(m.group(3) == "0" and m.group(7) == "1" and m.group(8) == "0" and m.group(9) == "0" for m in joins)
	checks.append((ok, "%s (%s)" % (text, [m.group(0).split("phys join ")[1] for m in joins] or "no join line")))

	foreign = [m.group(0) for m in main.foreign + seek.foreign if int(m.group(2)) == CORPSE_ID]
	shell = [n for n in main.notices if n[1] & (NOTICE_SHELL | NOTICE_SETTLING)]
	text = "radmain: no foreign contact with the corpse, no shell-contact (bit 0) and no touched-while-settling (bit 24) notice"
	checks.append((not foreign and not shell, "%s%s" % (text, ": %s %s" % (foreign, shell) if foreign or shell else "")))

	pred_rows, live_rows = read_rows(kept["main_pred"]), read_rows(kept["main_live"])
	first = first_difference(pred_rows, live_rows)
	text = "radmain: the predicted trace equals the live trace through tick %d (first difference not before %d)" % (SAME_THROUGH, SAME_THROUGH + 1)
	ok = bool(pred_rows) and bool(live_rows) and (first < 0 or first > SAME_THROUGH) and all(t in pred_rows for t in range(0, SAME_THROUGH + 1))
	checks.append((ok, "%s (first difference at %d; %d / %d rows; %s)" % (text, first, len(pred_rows), len(live_rows), main_verify.verify_text())))

	tick = main.use_tick()
	s_at, s_next = main.samples.get(tick), main.samples.get(tick + 1)
	text = "radmain: the use tick has no bit 16 and its item is not use"
	ok = s_at is not None and not s_at[3] & NOTICE_NOT_RUN and s_at[2] != "use" and s_next is not None and not s_next[3] & NOTICE_NOT_RUN
	checks.append((ok, "%s (T=%d: item=%s notices=%x; T+1: %s)" % (text, tick, s_at[2] if s_at else None, s_at[3] if s_at else 0,
		"item=%s notices=%x" % (s_next[2], s_next[3]) if s_next else None)))

	text = "radmain: the log has loot open tick=T owner=%d and loot close tick=T+1 by=use" % CORPSE_ID
	ok = len(main.opens) == 1 and main.opens[0][:2] == (tick, CORPSE_ID) and main.closes == [(tick + 1, "use")]
	checks.append((ok, "%s (T=%d; opens %s; closes %s)" % (text, tick, main.opens, main.closes)))

	text = "radmain: the seek re-run opens and closes the loot mirror on the same ticks"
	ok = len(seek.opens) == 1 and seek.opens[0][:2] == (tick, CORPSE_ID) and seek.closes == [(tick + 1, "use")]
	checks.append((ok, "%s (opens %s; closes %s)" % (text, seek.opens, seek.closes)))

	text = "radmain: the sample at T has mstate_wishful without forward, T+1 with it"
	ok = s_at is not None and s_next is not None and not s_at[1] & FORWARD and s_next[1] & FORWARD
	checks.append((ok, "%s (wishful at T %s, at T+1 %s)" % (text, "%x" % s_at[1] if s_at else None, "%x" % s_next[1] if s_next else None)))

	text = "radmain: the forward drop is on the live tick and forward is back on the next tick in both"
	p_drop, p_land = forward_drop(read_trace(kept["main_pred"]), SAMPLE_FROM)
	live_t = read_trace(kept["main_live"])
	l_drop, l_land = forward_drop(live_t, SAMPLE_FROM)
	pred_t = read_trace(kept["main_pred"])
	back = bool(l_drop >= 0 and live_t.get(l_drop + 1, (0, 0, 0))[1] & FORWARD and pred_t.get(p_drop + 1, (0, 0, 0))[1] & FORWARD)
	detail = "prediction drop %d landing %d, live drop %d landing %d" % (p_drop, p_land, l_drop, l_land)
	checks.append((p_drop == tick and p_drop == l_drop and p_land == l_land and back, "%s (%s)" % (text, detail)))

	text = "radmain: no loot click notice (bit 17) on T: the prediction runs the click's transfer (plan step S4, A2)"
	marks = [n for n in main.notices if n[0] == tick and (n[1] & NOTICE_NO_EFFECT or CLICK_REASON in n[3])]
	ok = s_at is not None and not s_at[3] & NOTICE_NO_EFFECT and not marks
	checks.append((bool(ok), "%s (marks %s; sample %s)" % (text, marks or "none", s_at)))

	text = "radmain: the seek re-run through T reproduces the samples, nothing differs or mismatches"
	differs = [line for line in result.log_lines if DIFFERS_LINE.match(line) and FEEL_TOUCH not in line]
	for line in result.log_lines:
		if DIFFERS_LINE.match(line) and FEEL_TOUCH in line:
			h.note("known latent near-character compare, not failed: %s" % line)
	ok = main.raw and main.raw == seek.raw and main.path_text() == seek.path_text() and not differs
	checks.append((bool(ok), text if ok else "%s: %s" % (text, differs or "%d and %d sample lines; paths %s / %s" % (
		len(main.raw), len(seek.raw), main.path_text(), seek.path_text()))))

	text = "radmain: the path ends at its end and is unvouched no earlier than tick %d" % UNVOUCHED_BEFORE
	checks.append((main.path_not_worse(), "%s (%s)" % (text, main.path_text())))

	# a2) pitch(60): the crosshair misses the settled corpse; the use stays unvouched.
	p_tick = p60.use_tick()
	p_at = p60.samples.get(p_tick)
	text = "radp60: the use stays unvouched (bit 16, item=use) and no loot mirror opens"
	ok = p_at is not None and p_at[3] & NOTICE_NOT_RUN and p_at[2] == "use" and not p60.opens
	checks.append((bool(ok), "%s (T=%d: sample %s; opens %s)" % (text, p_tick, p_at, p60.opens)))
	l60_drop, l60_land = forward_drop(read_trace(kept["p60_live"]), SAMPLE_FROM)
	h.note("radp60: live forward drop %d landing %d (-1: the live use did not open the window either); %s" % (
		l60_drop, l60_land, p60_verify.verify_text()))

	# b) The crosshair off the corpse.
	n_tick = neg.use_tick()
	n_at = neg.samples.get(n_tick)
	marks = [n for n in neg.notices if n[0] == n_tick and n[1] & NOTICE_NOT_RUN]
	text = "radneg: the use stays unvouched (bit 16, item=use) and no loot mirror opens"
	ok = (n_at is not None and n_at[3] & NOTICE_NOT_RUN and n_at[2] == "use" and not neg.opens and len(marks) == 1
		and marks[0][3] == "use at tick %d is not run in the prediction" % n_tick)
	checks.append((bool(ok), "%s (T=%d: sample %s; marks %s; opens %s)" % (text, n_tick, n_at, marks, neg.opens)))

	# c) The second use replaced by escape.
	e_tick = esc.use_tick()
	e_next = esc.samples.get(e_tick + 1)
	text = "radesc: the escape closes the loot mirror (by=escape) and opens no main menu mirror"
	ok = (len(esc.opens) == 1 and esc.opens[0][:2] == (e_tick, CORPSE_ID) and esc.closes == [(e_tick + 1, "escape")]
		and e_next is not None and not e_next[3] & NOTICE_NOT_RUN and e_next[2] == "-")
	checks.append((bool(ok), "%s (T=%d; opens %s; closes %s; sample T+1 %s)" % (text, e_tick, esc.opens, esc.closes, e_next)))

	# c2) The second use pressed while the script's pause holds the game.
	pz_tick = pause.use_tick()
	text = "radpause: the paused use leaves the loot mirror open and the paused click raises no bit 17"
	later = [pause.samples.get(t) for t in range(pz_tick + 1, pz_tick + 4)]
	ok = (len(pause.opens) == 1 and pause.opens[0][:2] == (pz_tick, CORPSE_ID) and not [c for c in pause.closes if c[1] == "use"]
		and all(s is not None and not s[3] & NOTICE_NO_EFFECT for s in later) and later[-1] is not None and not later[-1][1] & FORWARD)
	checks.append((bool(ok), "%s (T=%d; opens %s; closes %s; samples T+1..T+3 %s)" % (text, pz_tick, pause.opens, pause.closes, later)))

	# c3) A fire hold inside the open mirror: the window takes its MOUSE_1 press as a click.
	f_tick = fire.use_tick()
	f_at = fire.samples.get(f_tick)
	text = "radfire: the fire hold in the open loot window is a click the prediction runs (no bit 17, no bit 16; plan step S4, A2)"
	ok = (len(fire.opens) == 1 and fire.opens[0][:2] == (f_tick, CORPSE_ID) and fire.closes == [(f_tick + 1, "use")]
		and f_at is not None and not f_at[3] & NOTICE_NO_EFFECT and not f_at[3] & NOTICE_NOT_RUN)
	checks.append((bool(ok), "%s (T=%d; opens %s; closes %s; sample T %s)" % (text, f_tick, fire.opens, fire.closes, f_at)))

	# d) The live verifies: printed, not required.
	h.note("known divergences: beyond online from about tick 1343; live's own spread from about tick 1375 (the loot items touch the actor)")
	for label, dump in (("radmain", main_verify), ("radp60", p60_verify)):
		v = dump.verify
		checks.append((v is not None and v.group(1) != "NEVER", "%s: the live verify ran (%s; VERIFIED not required)" % (
			label, dump.verify_text())))
	return checks
