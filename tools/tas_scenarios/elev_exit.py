"""The two exits from the lift and the speed gates (plan 2026-11-21-tas-elevator, Task 2; design 4.5 and 5).

The lift is the explicit elevator of elev_common (wait 16, 14 pairs) with its exit slab at g + 8: the save has
contacts between about g + 3.4 and g + 5.9 above the spot (the lift passes them at 11.46 m/s), and an exit
there lands on them. Above g + 6 the air is free.

Start 1 (lockstep), one trace per run:
	A  -crouch;waitPH(40);                                                plain -crouch, the lift key held
	B  liftexit();velH(>=1);+moveright;velV(<=-3);-moveright;waitPH(5);  the two key changes mark the resolve ticks
	C  B again
	D  -back;+moveright;waitPH(40);                                       the direction change
	E  the blocked stand-up (review R1, I-3): the walk primer of elev_lift held 10 ticks after its bounce,
	   +crouch;+forward;waitPH(60);liftprimer(forward, back);liftbounce(back, 10, 0.02, 0.01);waitPH(10);liftexit();waitPH(20);
	   liftexit() at about body g + 1.7, under the solid above the spot, where a stand-up is blocked
	V  the gate kinds velH(<) and velV(>) with velV(>=) and velV(<) again, no lift (review R1, M-4):
	   +crouch;+forward;waitPH(60);-forward;velH(<0.5);+moveright;jump;velV(>=1);-moveright;velV(<-0.5);+moveright;
	   velV(>-0.1);-moveright;waitPH(10);   the four moveright changes mark the resolve ticks
Start 2 (legacy: tas_lockstep 0, tas_lockstep_auto 0): run A's script five times (l1 to l5), with waitPH(2)
after the first lower slab: outside lockstep Position() lags less than two steps, the slab resolves before
the apex and +back with a rising speed moves the actor down (design fact 2); two steps later the lift engages.
Then k1 to k4: the same explicit lift with its exit slab at g + 1.45 and the tail -crouch;waitPH(40); (the
blocked stand-up of the unmodified game at about the height of E). Last the run w, velH(>=0);waitPH(2);: the
lockstep warning of the lift tokens is logged once there and never in the lockstep runs.

The legacy reset (l1 to l5) is compared with run B by step offset: with s0 the steps value of the reduced
crouch drop record and d the crouch drop sample of B, the reduced record with steps s0 + k is compared with
sample d + k - 1 of B, up to B's first moveright record after the drop (from there B's speed is no longer the
reset's): reset needs at least MIN_COMPARED matching records, fewer is "short" (no judgement). An "ignored" load
is never a difference (its next frame ran a step first: spec 4.1 point 3, 4.5); only "other" loads differ. The
blocked pair (E against k1 to k4) is judged by blocked_outcome() on the raw records
(their time column, not steps): it passes when at least one k load ends the lift as E does and none resets.

Trace facts used (tools/tas_lift_fit.py): the record of tick T shows the state before step T with the keys of
tick T, Position() lags the body by 2 records. In lockstep the crouch drop record is already after the step
that follows the stand-up; in legacy mode the drop record is before it, so the legacy signature starts at the
next step record.
"""
import math
import os

try:
	from tools import tas_lift_fit
except ImportError:
	import tas_lift_fit

NAME = "elev_exit"
ORDER = 301

WAIT = 16
PAIRS = 14
TOP = 8
FRAMES = 350
LEGACY_LOADS = 5
LEGACY_WAIT_MS = 6000
LAG = 2
A = tas_lift_fit.A
CROUCH = 16
MOVERIGHT = 8
REISSUE = "[tas_lift] uncrouch reissue"
STANDING = "[tas_replayer] liftexit: standing"
VELH_GATE = 1.0
VELV_GATE = -3.0

TAIL_A = "-crouch;waitPH(40);"
TAIL_B = "liftexit();velH(>=1);+moveright;velV(<=-3);-moveright;waitPH(5);"
TAIL_D = "-back;+moveright;waitPH(40);"
SCRIPT_E = ("+crouch;+forward;waitPH(60);liftprimer(forward, back);liftbounce(back, 10, 0.02, 0.01);waitPH(10);liftexit();"
	"waitPH(20);")
FRAMES_E = 300
BLOCKED_LOADS = 4
BLOCKED_TOP = 1.45
TAIL_K = "-crouch;waitPH(40);"
OFFSET_RECORDS = 6
MIN_COMPARED = 3
SCRIPT_V = ("+crouch;+forward;waitPH(60);-forward;velH(<0.5);+moveright;jump;velV(>=1);-moveright;velV(<-0.5);+moveright;"
	"velV(>-0.1);-moveright;waitPH(10);")
FRAMES_V = 250
FWD = 1
V_GATES = (("velH(<0.5)", lambda r: velh(r) < 0.5), ("velV(>=1)", lambda r: r["vel.y"] >= 1.0),
	("velV(<-0.5)", lambda r: r["vel.y"] < -0.5), ("velV(>-0.1)", lambda r: r["vel.y"] > -0.1))
SCRIPT_W = "velH(>=0);waitPH(2);"
LOCKSTEP_WARNING = "[tas_replayer] lift tokens assume tas_lockstep 1 (now 0)"


def velh(r):
	return math.sqrt(float(r["vel.x"]) ** 2 + float(r["vel.z"]) ** 2)


def note(text):
	print("NOTE elev_exit: %s" % text, flush=True)


def reduce_legacy(records):
	"""The first record of each steps value (a legacy trace has several records per step)."""
	out, seen = [], set()
	for r in records:
		if r["steps"] not in seen:
			seen.add(r["steps"])
			out.append(r)
	return out


def first_lift(records):
	ticks = tas_lift_fit.lift_ticks(records)
	return ticks[0] if ticks else None


def token_index(records, bit, gone, start):
	"""The first index after start whose mstate_wishful lost (gone) or gained the bit, or None."""
	for i in range(max(start, 1), len(records)):
		have, had = records[i]["mstate_wishful"] & bit, records[i - 1]["mstate_wishful"] & bit
		if (gone and had and not have) or (not gone and have and not had):
			return i
	return None


def body_y(records, i):
	return records[i + LAG]["pos.y"] if i + LAG < len(records) else None


def lines_with(lines, text):
	return [line for line in lines if text in line]


def measure(records, bit, gone):
	"""{lift, t, drop, rows}: the first lift tick, the token sample t (the bit lost or gained after the
	lift began), the crouch drop from t, rows (i, vy, velH, crouch, airborne, body y) from t-1 to t+7."""
	lift = first_lift(records)
	if lift is None:
		return None
	t = token_index(records, bit, gone, lift)
	if t is None:
		return {"lift": lift, "t": None, "drop": None, "rows": []}
	drop = tas_lift_fit.crouch_drop_index(records, t)
	rows = []
	for i in range(t - 1, min(t + 8, len(records))):
		r = records[i]
		rows.append((i, r["vel.y"], velh(r), 1 if r["mstate"] & CROUCH else 0, r["airborne"], body_y(records, i)))
	return {"lift": lift, "t": t, "drop": drop, "rows": rows}


def print_rows(label, m):
	if m is None:
		note("%s no lift" % label)
		return
	note("%s lift=%s token=%s crouch_drop=%s" % (label, m["lift"], m["t"], m["drop"]))
	for i, vy, vh, crouch, air, y in m["rows"]:
		note("%s  i=%d vy=%.4f velH=%.6g crouch=%d air=%d body_y=%s" % (label, i, vy, vh, crouch, air,
			"%.4f" % y if y is not None else "none"))


def check_a(records):
	"""Plain -crouch: the crouch bit drops one sample after the token, vy changes by -A once, then stays
	frozen while the body rises."""
	m = measure(records, CROUCH, True) if records else None
	if not m or m["t"] is None or m["drop"] is None:
		return False, "no lift or no crouch drop"
	t = m["t"]
	if m["drop"] != t + 1 or t + 8 + LAG >= len(records):
		return False, "crouch drop %s, token %s" % (m["drop"], t)
	dv = records[t + 1]["vel.y"] - records[t]["vel.y"]
	frozen = all(abs(records[t + k]["vel.y"] - records[t + 1]["vel.y"]) < 1e-5 for k in range(2, 7))
	rise = body_y(records, t + 6) - body_y(records, t + 1)
	ok = abs(dv + A) < 1e-3 and frozen and rise > 0.01
	return ok, "dv %.5f, frozen %s, rise %.4f m" % (dv, frozen, rise)


def check_b(records):
	"""liftexit(): on the crouch drop sample (one after the token) |vy| <= 0.01 and velH <= 1e-6; then vy
	falls by A per tick, velH grows by about 0.125 per tick with the lift key held, the body does not rise.
	Returns (ok, vy, velH, reason)."""
	m = measure(records, CROUCH, True) if records else None
	if not m or m["t"] is None or m["drop"] is None:
		return False, None, None, "no lift or no crouch drop"
	t, d = m["t"], m["drop"]
	if d != t + 1 or d + 6 + LAG >= len(records):
		return False, None, None, "crouch drop %s, token %s" % (d, t)
	vy0, vh0 = records[d]["vel.y"], velh(records[d])
	falls = [records[d + k]["vel.y"] - records[d + k - 1]["vel.y"] for k in range(1, 6)]
	grows = [velh(records[d + k]) - velh(records[d + k - 1]) for k in range(1, 6)]
	heights = [body_y(records, i) for i in range(t, d + 6)]
	held = all(heights[k] <= heights[k - 1] + 1e-5 for k in range(1, len(heights)))
	ok = (abs(vy0) <= 0.01 and vh0 <= 1e-6 and all(abs(f + A) < 1e-3 for f in falls) and all(0.08 < g < 0.17 for g in grows)
		and held)
	return ok, vy0, vh0, "falls %s, velH steps %s, height held %s" % (",".join("%.4f" % f for f in falls),
		",".join("%.4f" % g for g in grows), held)


def check_d(records):
	"""The direction change: one gravity step per tick from the stored falling speed. (ok, vy at the token, reason)."""
	m = measure(records, MOVERIGHT, False) if records else None
	if not m or m["t"] is None:
		return False, None, "no lift or no token"
	t = m["t"]
	if t + 7 >= len(records):
		return False, None, "trace too short"
	steps = [records[t + k]["vel.y"] - records[t + k - 1]["vel.y"] for k in range(1, 7)]
	ok = all(abs(s + A) < 1e-3 for s in steps) and records[t]["vel.y"] < -1.0
	return ok, records[t]["vel.y"], "steps %s" % ",".join("%.4f" % s for s in steps)


def check_gates(records):
	"""velH(>=1) and velV(<=-3) after the exit of run B: the moveright bit of mstate_wishful first shows on
	the first sample after the exit with velH >= 1 and first disappears on the first sample with vy <= -3."""
	m = measure(records, CROUCH, True) if records else None
	if not m or m["drop"] is None:
		return False, "no crouch drop"
	d = m["drop"]
	want_on = next((i for i in range(d, len(records)) if velh(records[i]) >= VELH_GATE), None)
	got_on = token_index(records, MOVERIGHT, False, d)
	if want_on is None or got_on is None:
		return False, "velH >= 1 at %s, moveright on at %s" % (want_on, got_on)
	want_off = next((i for i in range(got_on + 1, len(records)) if records[i]["vel.y"] <= VELV_GATE), None)
	got_off = token_index(records, MOVERIGHT, True, got_on + 1)
	ok = want_on == got_on and want_off is not None and want_off == got_off
	return ok, "velH >= 1 first at %s, moveright on at %s; vy <= -3 first at %s, moveright off at %s" % (want_on, got_on,
		want_off, got_off)


def check_gates_v(records):
	"""Run v (the gate kinds velH(<) and velV(>), with velV(>=) and velV(<) again): from the sample where forward
	leaves mstate_wishful, for each gate of V_GATES in order the first sample whose velocity meets it equals the
	sample of the next moveright change (gained, lost, gained, lost); each search starts after the previous mark.
	Returns (ok, the want and got of each gate)."""
	start = token_index(records, FWD, True, 1) if records else None
	if start is None:
		return False, "no forward release"
	ok, parts, mark, gained = True, [], start, True
	for index, (name, meets) in enumerate(V_GATES):
		first = mark if index == 0 else mark + 1
		want = next((i for i in range(first, len(records)) if meets(records[i])), None)
		got = token_index(records, MOVERIGHT, not gained, first)
		parts.append("%s want %s got %s" % (name, want, got))
		if want is None or got is None or want != got:
			ok = False
		if got is None:
			break
		mark, gained = got, not gained
	return ok, "; ".join(parts)


def offset_equal(reduced, drop, b_records, b_drop):
	"""(all compared match, number compared): each of the OFFSET_RECORDS reduced legacy records after the crouch
	drop, with steps s0 + k (s0 the steps value of the drop record, k from 1, a first record with k = 2
	included), is compared with sample b_drop + k - 1 of run B: vy within 0.01, velH within 1e-3, the same crouch
	bit. The comparison stops at the first record whose B sample lies at or after B's first moveright record
	after the drop: from there run B holds +moveright and its speed is no longer the reset's."""
	if not b_records or b_drop is None:
		return False, 0
	b_key = token_index(b_records, MOVERIGHT, False, b_drop)
	s0 = reduced[drop]["steps"]
	compared = 0
	for r in reduced[drop + 1:drop + 1 + OFFSET_RECORDS]:
		j = b_drop + (r["steps"] - s0) - 1
		if b_key is not None and j >= b_key:
			break
		if j < b_drop or j >= len(b_records):
			return False, compared
		b = b_records[j]
		compared += 1
		if (abs(r["vel.y"] - b["vel.y"]) > 0.01 or abs(velh(r) - velh(b)) > 1e-3
				or bool(r["mstate"] & CROUCH) != bool(b["mstate"] & CROUCH)):
			return False, compared
	return True, compared


def legacy_outcome(records, b_records=None, b_drop=None):
	"""(frames, outcome, signature) of a legacy run; outcome reset, short, ignored, other, no-lift or no-drop.

	reset: the records after the crouch drop match run B by step offset (offset_equal), at least MIN_COMPARED of
	them before B's key change; short: all compared match but fewer than MIN_COMPARED (no judgement); else ignored when the
	OFFSET_RECORDS reduced records after the crouch drop all have the same vy (within 1e-4) and that vy lies
	k gravity steps below the vy of the raw record of the crouch token, k = 1, 2 or 3; else other.
	frames: the frame records with the steps value of the crouch drop record, the frames between the stand-up
	and the next step (frames per step at the release). The signature (tools/tas_lift_fit.exit_signature)
	starts at the first step record after the crouch drop; it also carries "frames_per_step" (the mean over the
	10 steps before the release frame), "steps_in_release_frame" and "release_frame_ms" (time of the record
	after the crouch token minus time of the token record)."""
	reduced = reduce_legacy(records)
	if first_lift(reduced) is None:
		return None, "no-lift", None
	drop = tas_lift_fit.crouch_drop_index(reduced)
	if drop is None or drop + 1 >= len(reduced):
		return None, "no-drop", None
	sig = tas_lift_fit.exit_signature(records, drop + 1)
	release = token_index(records, CROUCH, True, 1)
	s = records[release]["steps"] if release is not None else reduced[drop]["steps"]
	sig["frames_per_step"] = sum(1 for r in records if s - 10 <= r["steps"] < s) / 10.0
	sig["steps_in_release_frame"] = records[release + 1]["steps"] - s if release is not None and release + 1 < len(records) else None
	sig["release_frame_ms"] = (float(records[release + 1]["time"]) - float(records[release]["time"])
		if release is not None and release + 1 < len(records) else None)
	frames = sum(1 for r in records if r["steps"] == reduced[drop]["steps"])
	equal, compared = offset_equal(reduced, drop, b_records, b_drop)
	sig["compared"] = compared
	if equal and compared >= MIN_COMPARED:
		outcome = "reset"
	elif equal:
		outcome = "short"
	else:
		# The stand-up and the steps around it may share frames: the frozen speed after the drop lies one to three
		# gravity steps below the speed of the raw record of the crouch token.
		after = [r["vel.y"] for r in reduced[drop + 1:drop + 1 + OFFSET_RECORDS]]
		frozen = len(after) == OFFSET_RECORDS and all(abs(vy - after[0]) < 1e-4 for vy in after)
		below = (records[release]["vel.y"] - after[0]) if frozen and release is not None else None
		ignored = below is not None and any(abs(below - k * A) < 1e-3 for k in (1, 2, 3))
		outcome = "ignored" if ignored else "other"
	return frames, outcome, sig


def blocked_outcome(records, g):
	"""The end of a lift by a stand-up, on the records as they are (a legacy trace is reduced to one record per
	step only to find the first lift tick: a legacy stand-up probe itself raises the steps column, so the time
	column counts around a stand-up). {class, height, frozen, step, frame_ms, stand_ms, release, event}:
	release: the first record after the first lift tick whose mstate_wishful lost the crouch bit; stand: the first
	record after it whose mstate has no crouch bit (may be missing); event: the first record after the release,
	not after stand, with vel.x and vel.z exactly 0 (the lift ended); frozen: vy of the release record; step:
	vy(event) minus vy of the record before it; frame_ms: time of the record after the release minus time of the
	release record; stand_ms: time(stand) - time(release); height: pos.y - g of the release record (lockstep: the
	body, LAG records ahead).
	class: no-lift; no-end (no release); with an event: not-blocked (the crouch bit of mstate is gone at the
	event), reset (|vy(event)| <= 0.01), else ended; without an event: goes-on (stand exists, 0 < velH(stand) <
	1e-19 and a later record is at least 0.5 m above pos.y(stand): the release was ignored), else no-end."""
	out = {"class": "no-lift", "height": None, "frozen": None, "step": None, "frame_ms": None, "stand_ms": None,
		"release": None, "event": None}
	if not records:
		return out
	legacy = tas_lift_fit._is_legacy(records)
	steps = reduce_legacy(records) if legacy else records
	lift = first_lift(steps)
	if lift is None:
		return out
	if legacy:
		begin = next((i for i, r in enumerate(records) if r["steps"] >= steps[lift]["steps"]), None)
		release = token_index(records, CROUCH, True, begin + 1) if begin is not None else None
	else:
		release = token_index(records, CROUCH, True, lift + 1)
	if release is None:
		out["class"] = "no-end"
		return out
	out["release"] = release
	body = release + LAG if not legacy and release + LAG < len(records) else release
	out["height"] = records[body]["pos.y"] - g
	out["frozen"] = records[release]["vel.y"]
	if release + 1 < len(records):
		out["frame_ms"] = float(records[release + 1]["time"]) - float(records[release]["time"])
	stand = next((i for i in range(release + 1, len(records)) if not records[i]["mstate"] & CROUCH), None)
	if stand is not None:
		out["stand_ms"] = float(records[stand]["time"]) - float(records[release]["time"])
	last = stand if stand is not None else len(records) - 1
	event = next((i for i in range(release + 1, last + 1) if records[i]["vel.x"] == 0.0 and records[i]["vel.z"] == 0.0), None)
	if event is None:
		if (stand is not None and 0 < velh(records[stand]) < 1e-19
				and any(r["pos.y"] >= records[stand]["pos.y"] + 0.5 for r in records[stand + 1:])):
			out["class"] = "goes-on"
		else:
			out["class"] = "no-end"
		return out
	out["event"] = event
	out["step"] = records[event]["vel.y"] - records[event - 1]["vel.y"]
	if not records[event]["mstate"] & CROUCH:
		out["class"] = "not-blocked"
	elif abs(records[event]["vel.y"]) <= 0.01:
		out["class"] = "reset"
	else:
		out["class"] = "ended"
	return out


def format_blocked(label, b):
	def num(value, fmt="%.4f"):
		return fmt % value if value is not None else "none"
	return "%s class=%s height g%s frozen=%s step=%s frame_ms=%s stand_ms=%s release=%s event=%s" % (label, b["class"],
		"%+.4f" % b["height"] if b["height"] is not None else " none", num(b["frozen"]), num(b["step"]),
		num(b["frame_ms"], "%.0f"), num(b["stand_ms"], "%.0f"), b["release"], b["event"])


def b_signature(records):
	m = measure(records, CROUCH, True) if records else None
	if not m or m["drop"] is None:
		return None
	return tas_lift_fit.exit_signature(records, m["drop"])


def format_signature(sig):
	return " ".join("(%.4f,%.4g,%d,%d)" % s for s in sig["samples"]) if sig else "none"


def run(h, options):
	c = h.scenario_helper("elev_common")
	c.install(h)
	start = c.start_state(h)

	def lift(tail):
		return c.explicit_lift(start, WAIT, pairs=PAIRS, top=TOP, tail=tail)

	scripts = [("a", lift(TAIL_A)), ("b", lift(TAIL_B)), ("c", lift(TAIL_B)), ("d", lift(TAIL_D)), ("e", SCRIPT_E), ("v", SCRIPT_V)]
	frames = dict((label, FRAMES) for label, _ in scripts)
	frames["e"] = FRAMES_E
	frames["v"] = FRAMES_V
	result, traces, logs = c.run_scripts(h, NAME, scripts, frames, start=start)
	records = {}
	for label, _ in scripts:
		if os.path.isfile(traces[label]):
			records[label] = tas_lift_fit.load(traces[label])
			if label not in ("e", "v"):
				print_rows(label, measure(records[label], MOVERIGHT if label == "d" else CROUCH, label != "d"))
		else:
			note("%s no trace" % label)
	checks = []

	ok, why = check_a(records.get("a"))
	text = "elev_exit: plain -crouch is ignored (one gravity step, climb goes on)"
	checks.append((ok, text if ok else "%s [%s]" % (text, why)))

	ok, vy, vh, why = check_b(records.get("b"))
	text = "elev_exit: liftexit() resets the speed (vy %s, velH %s, height held)" % (
		"%.4f" % vy if vy is not None else "none", "%.3g" % vh if vh is not None else "none")
	checks.append((ok, text if ok else "%s [%s]" % (text, why)))

	ok, vy, why = check_d(records.get("d"))
	text = "elev_exit: direction change keeps the falling speed (%s m/s)" % ("%.4f" % -vy if vy is not None else "none")
	checks.append((ok, text if ok else "%s [%s]" % (text, why)))

	ok, why = check_gates(records.get("b"))
	note("gates: %s" % why)
	text = "elev_exit: velV and velH resolve on the first sample past the threshold"
	checks.append((ok, text if ok else "%s [%s]" % (text, why)))

	ok, why = check_gates_v(records.get("v"))
	note("gates v: %s" % why)
	text = "elev_exit: velH(<), velV(>=), velV(<) and velV(>) resolve on the first sample past the threshold (run v)"
	checks.append((ok, text if ok else "%s [%s]" % (text, why)))

	ok, line = h.identical_traces(traces["b"], traces["c"])
	text = "elev_exit: two liftexit runs are identical"
	checks.append((ok, text if ok else "%s [%s]" % (text, line)))

	labels = ["l%d" % k for k in range(1, LEGACY_LOADS + 1)]
	lines = scripts[0][1].split("\n")
	lines.insert(2, "waitPH(2);")	# after the walk and jump line and the first lower slab
	legacy = [(label, "\n".join(lines)) for label in labels]
	blocked_labels = ["k%d" % k for k in range(1, BLOCKED_LOADS + 1)]
	k_lines = c.explicit_lift(start, WAIT, pairs=PAIRS, top=BLOCKED_TOP, tail=TAIL_K).split("\n")
	k_lines.insert(2, "waitPH(2);")	# the same insert as the l runs
	legacy += [(label, "\n".join(k_lines)) for label in blocked_labels]
	legacy.append(("w", SCRIPT_W))
	legacy_result, legacy_traces, legacy_logs = c.run_scripts(h, "elev_exit_legacy", legacy, FRAMES,
		overrides={"tas_lockstep": "0", "tas_lockstep_auto": "0"}, wait_ms=LEGACY_WAIT_MS, start=start)

	counts = {}
	for label in ("a", "b", "c", "d", "e", "v"):
		counts[label] = (lines_with(logs.get(label, []), REISSUE), lines_with(logs.get(label, []), STANDING))
	for label in labels + blocked_labels:
		counts[label] = (lines_with(legacy_logs.get(label, []), REISSUE), lines_with(legacy_logs.get(label, []), STANDING))
	for label in sorted(counts):
		note("%s engine lines: reissue %s standing %s" % (label, counts[label][0], counts[label][1]))
	liftexit_ok = all(len(counts[label][0]) == 1 and counts[label][0][0].rstrip().endswith("stood=1") and len(counts[label][1]) == 1
		for label in ("b", "c"))
	silent_ok = all(not counts[label][0] and not counts[label][1] for label in ["a", "d", "v"] + labels + blocked_labels)
	def ran(log, label):
		return bool(lines_with(log.get(label, []), "running 'tas_test_elev_%s.ltx'" % label))
	logged = (all(ran(logs, label) for label in ("a", "b", "c", "d", "v")) and all(ran(legacy_logs, label)
		for label in labels + blocked_labels + ["w"]))
	ok = liftexit_ok and silent_ok and logged
	text = 'elev_exit: engine lines (B and C one reissue with stood=1 and one "liftexit: standing" each; A, D, L none)'
	checks.append((ok, text if ok else "%s [B/C %s, others silent %s, every run logged %s]" % (text, liftexit_ok, silent_ok, logged)))

	warned_w = lines_with(legacy_logs.get("w", []), LOCKSTEP_WARNING)
	warned_lockstep = dict((label, lines_with(logs.get(label, []), LOCKSTEP_WARNING)) for label in ("a", "b", "c", "d", "e"))
	ok = len(warned_w) == 1 and not any(warned_lockstep.values())
	text = "elev_exit: the lockstep warning is logged once outside lockstep (run w), never in lockstep"
	checks.append((ok, text if ok else "%s [w %d, %s]" % (text, len(warned_w), ", ".join("%s %d" % (label, len(warned_lockstep[label]))
		for label in sorted(warned_lockstep)))))

	sig_b = b_signature(records.get("b"))
	note("b signature %s" % format_signature(sig_b))
	m_b = measure(records["b"], CROUCH, True) if records.get("b") else None
	b_drop = m_b["drop"] if m_b else None
	outcomes = []
	for label in labels:
		if not os.path.isfile(legacy_traces[label]):
			note("%s no trace" % label)
			outcomes.append((label, None, "no-trace", None))
			continue
		frames, outcome, sig = legacy_outcome(tas_lift_fit.load(legacy_traces[label]), records.get("b"), b_drop)
		outcomes.append((label, frames, outcome, sig))
		note("%s outcome=%s frames_per_step=%s mean_10_steps=%s steps_in_release_frame=%s release_frame_ms=%s signature %s" % (label,
			outcome, frames, sig["frames_per_step"] if sig else None, sig["steps_in_release_frame"] if sig else None,
			sig["release_frame_ms"] if sig else None, format_signature(sig)))
	unjudged = ["%s %s (release_frame_ms %s, frames_per_step %s)" % (label, outcome, sig["release_frame_ms"], sig["frames_per_step"])
		for label, _, outcome, sig in outcomes if outcome in ("short", "ignored") and sig]
	if unjudged:
		note("short and ignored loads: %s" % ", ".join(unjudged))
	resets = [(label, frames, sig) for label, frames, outcome, sig in outcomes if outcome == "reset"]
	engaged = [item for item in outcomes if item[2] not in ("no-lift", "no-trace")]
	# An ignored load is never a difference: its next frame ran a step first (spec 4.1 point 3, 4.5).
	frame_counts = [sig["frames_per_step"] for _, _, _, sig in engaged if sig and sig.get("frames_per_step") is not None]
	differ = ["%s %s (%s frames)" % (label, outcome, frames) for label, frames, outcome, _ in engaged if outcome == "other"]
	if differ:
		checks.append((False, "elev_exit: legacy reset differs from liftexit() [%s]" % ", ".join(differ)))
	elif resets:
		mean = sum(frames for _, frames, _ in resets) / float(len(resets))
		checks.append((True, "elev_exit: legacy game resets the same way (%d of 5 loads, %.1f frames per step)" % (len(resets), mean)))
	elif not engaged:
		print("NOTE elev_exit: no ground truth, the lift did not engage in legacy mode", flush=True)
	elif frame_counts and max(frame_counts) < 2:
		print("NOTE elev_exit: no ground truth, %.1f frames per step on every load" % max(frame_counts), flush=True)
	else:
		checks.append((False, "elev_exit: legacy reset differs from liftexit() [no reset although a load had %s frames per step: %s]"
			% (max(frame_counts) if frame_counts else "unknown", ", ".join("%s %s" % (label, outcome) for label, _, outcome, _ in outcomes))))

	g = start["g"]
	e = blocked_outcome(records.get("e"), g)
	note("blocked %s" % format_blocked("e", e))
	e_reissue, e_standing = counts["e"]
	e_ok = (e["class"] == "ended" and e["event"] is not None and e["release"] is not None and e["event"] == e["release"] + 1
		and len(e_reissue) >= 1 and all(line.rstrip().endswith("stood=0") for line in e_reissue) and len(e_standing) == 1)
	text = "elev_exit: blocked stand-up: liftexit() ends the lift without a reset (vy %s to %s, velH 0, crouch kept)" % (
		"%.4f" % e["frozen"] if e["frozen"] is not None else "none",
		"%.4f" % (e["frozen"] + e["step"]) if e["step"] is not None else "none")
	checks.append((e_ok, text if e_ok else "%s [class %s, release %s, event %s, reissue %s, standing %d]" % (text, e["class"],
		e["release"], e["event"], [line.rstrip()[-7:] for line in e_reissue], len(e_standing))))

	blocked = []
	for label in blocked_labels:
		if not os.path.isfile(legacy_traces[label]):
			note("blocked %s no trace" % label)
			blocked.append((label, {"class": "no-lift"}))
			continue
		b = blocked_outcome(tas_lift_fit.load(legacy_traces[label]), g)
		if b["class"] == "goes-on":
			note("blocked %s goes-on (the release was ignored, frame of %.0f ms at the release)" % (label, b["frame_ms"]))
		note("blocked %s" % format_blocked(label, b))
		blocked.append((label, b))

	listing = ", ".join("%s %s" % (label, b["class"]) for label, b in blocked)
	ended = [label for label, b in blocked if b["class"] == "ended"]
	if any(b["class"] == "reset" for _, b in blocked):
		checks.append((False, "elev_exit: blocked stand-up: legacy differs from liftexit() [%s]" % listing))
	elif ended:
		checks.append((True, "elev_exit: blocked stand-up: the legacy game ends the lift the same way (%d of %d loads)" % (len(ended),
			BLOCKED_LOADS)))
	else:
		print("NOTE elev_exit: blocked stand-up: no ground truth (%s)" % listing, flush=True)

	for which, res in (("lockstep", result), ("legacy", legacy_result)):
		problem = h.run_problem(res)
		if problem:
			checks.append((False, "elev_exit: %s run: %s" % (which, problem)))
	return checks
