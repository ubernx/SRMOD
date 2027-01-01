"""The explicit elevator ("lift") in a TAS tick trace (tas_trace v1): lift ticks and the two-mode law.

Usage: python tools/tas_lift_fit.py <trace>
Prints one line:
	lift ticks=<n> releases=<n> max_dv=<x> max_dy=<x> top_speed=<x>
Exit codes: 0 done, 2 wrong usage or unreadable file.

The law (design 2026-11-21-tas-elevator, section 2 fact 3), DT = 0.01 s, A = g*DT = 0.1962 m/s: a step whose
record holds the lift key while the actor falls (vy < 0) is a lift tick, vy' = vy and y' = y - vy*DT; every
other step is a normal step, vy' = vy - A and y' = y + vy'*DT. The record of tick T shows the state before
step T with the keys of tick T, so the step of record i turns record i into record i+1. vel is the body's
current velocity; pos is Position(), which lags the body by `lag` records (2 in lockstep), so the body's
height at record i is pos.y of record i + lag.

Bits of mstate_wishful and mstate (xrGame/actor_defs.h): forward 1, back 2, moveleft 4, moveright 8, crouch
16, jump 128. A held key shows only in mstate_wishful; the crouch state is read from mstate.
"""
import math
import sys

try:
	from tools import tas_trace_jump
except ImportError:
	import tas_trace_jump

DT = 0.01
A = 0.1962
CROUCH = 16
SIGNATURE_STEPS = 5
LAG_CANDIDATES = range(0, 5)


def load(path):
	"""The records of a trace file."""
	return tas_trace_jump.parse_trace(path)[1]


def _held(record, key):
	return bool(record["mstate_wishful"] & key) and record["vel.y"] < 0


def lift_ticks(records, key=2):
	"""Indices i whose record holds the key with vy < 0 and whose step froze the speed (vy[i+1] == vy[i])."""
	return [i for i in range(len(records) - 1)
		if _held(records[i], key) and records[i + 1]["vel.y"] == records[i]["vel.y"]]


def crouch_drop_index(records, start=0):
	"""The first index from start whose mstate has no crouch bit while the record before has it, or None."""
	for i in range(max(start, 1), len(records)):
		if not records[i]["mstate"] & CROUCH and records[i - 1]["mstate"] & CROUCH:
			return i
	return None


def _lift_range(records, key):
	"""(first lift tick, last record) of the lift, or None without a lift tick: the steps i of the lift are
	first <= i < last, the last record is the one before the crouch drop (or the trace's last record)."""
	ticks = lift_ticks(records, key)
	if not ticks:
		return None
	first = ticks[0]
	drop = crouch_drop_index(records, first)
	last = drop - 1 if drop is not None else len(records) - 1
	return first, last


def step_residuals(records, key=2, lag=2):
	"""[(i, dv, dy)] of the two-mode law for each step i of the lift (first lift tick to the record before
	the crouch drop), [] without a lift tick.

	A step is held when its record has the key bit and vy < 0, released otherwise. The heights are pos.y
	lag records later; dy is None for a step whose heights lie beyond the trace.
	"""
	found = _lift_range(records, key)
	if found is None:
		return []
	first, last = found
	result = []
	for i in range(first, last):
		vy = records[i]["vel.y"]
		if _held(records[i], key):
			want_vy = vy
			step = -vy * DT
		else:
			want_vy = vy - A
			step = want_vy * DT
		dv = abs(records[i + 1]["vel.y"] - want_vy)
		dy = None
		if i + 1 + lag < len(records):
			dy = abs(records[i + 1 + lag]["pos.y"] - (records[i + lag]["pos.y"] + step))
		result.append((i, dv, dy))
	return result


def law_residuals(records, key=2, lag=2):
	"""(max_dv, max_dy) of step_residuals(), or (None, None) without a lift tick."""
	if _lift_range(records, key) is None:
		return None, None
	steps = step_residuals(records, key, lag)
	return (max([dv for _, dv, _ in steps] or [0.0]), max([dy for _, _, dy in steps if dy is not None] or [0.0]))


def key_delay(records, key=2):
	"""Samples between the first sample of the first lift hold (key bit, vy < 0) and the first later sample
	whose vy equals the one before it (the freeze shows); None when either is missing. Expected 1."""
	hold = next((i for i in range(len(records)) if _held(records[i], key)), None)
	if hold is None:
		return None
	for j in range(hold + 1, len(records)):
		if records[j]["vel.y"] == records[j - 1]["vel.y"]:
			return j - hold
	return None


def position_lag(records, key=2):
	"""The lag from 0 to 4 with the smallest max_dy of the law, or None without a lift tick. Expected 2."""
	best = None
	for lag in LAG_CANDIDATES:
		dy = law_residuals(records, key, lag)[1]
		if dy is None:
			return None
		if best is None or dy < best[1]:
			best = (lag, dy)
	return best[0]


def _is_legacy(records):
	return bool(records) and all(r["tick"] == 0 for r in records) and len(set(r["steps"] for r in records)) < len(records)


def exit_signature(records, index=None):
	"""{"frames_per_step": f, "samples": [(vy, velH, crouch, airborne)]} from the crouch drop (or index): the
	first sample and the next 5 steps (fewer at the trace's end); None without a crouch drop.

	A legacy trace (every tick 0, several records per steps value) is first reduced to the first record of
	each steps value, and index counts in the reduced records; f is the mean number of records per steps
	value over the 10 steps before the drop (1.0 for a lockstep trace).
	"""
	reduced = records
	if _is_legacy(records):
		reduced = []
		seen = set()
		for r in records:
			if r["steps"] not in seen:
				seen.add(r["steps"])
				reduced.append(r)
	drop = crouch_drop_index(reduced) if index is None else index
	if drop is None or drop >= len(reduced):
		return None
	steps = reduced[drop]["steps"]
	span = min(10, steps - reduced[0]["steps"])
	if span > 0:
		frames = sum(1 for r in records if steps - span <= r["steps"] < steps) / float(span)
	else:
		frames = 1.0
	samples = []
	for r in reduced[drop:drop + 1 + SIGNATURE_STEPS]:
		samples.append((r["vel.y"], math.hypot(r["vel.x"], r["vel.z"]), 1 if r["mstate"] & CROUCH else 0, r["airborne"]))
	return {"frames_per_step": frames, "samples": samples}


def summary(records, key=2):
	"""The text "lift ticks=<n> releases=<n> max_dv=<x> max_dy=<x> top_speed=<x>": releases are the released
	steps of the lift (first lift tick to the record before the crouch drop), top_speed the largest -vy
	of its records."""
	ticks = lift_ticks(records, key)
	found = _lift_range(records, key)
	if found is None:
		return "lift ticks=0 releases=0 max_dv=none max_dy=none top_speed=none"
	first, last = found
	releases = sum(1 for i in range(first, last) if not _held(records[i], key))
	top = max(-records[i]["vel.y"] for i in range(first, last + 1))
	dv, dy = law_residuals(records, key)
	return "lift ticks=%d releases=%d max_dv=%.6g max_dy=%.6g top_speed=%.6g" % (len(ticks), releases, dv, dy, top)


def main(argv=None):
	if argv is None:
		argv = sys.argv[1:]
	if len(argv) != 1:
		print("usage: tas_lift_fit.py <trace>", file=sys.stderr)
		return 2
	path = argv[0]
	try:
		records = load(path)
	except (OSError, ValueError) as error:
		print("error: %s: %s" % (path, error), file=sys.stderr)
		return 2
	print(summary(records))
	return 0


if __name__ == "__main__":
	sys.exit(main())
