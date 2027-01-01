"""Shared part of the scenarios that judge a re-run (task 14 of plan 3): not a scenario itself.

A session opens with the playhead on tick 0, and a reset, a verify or a live run returns to the
playhead, so a re-run from tick 0 runs no tick and prints "re-run identical ticks=0". Such a line
proves nothing: a scenario that means to compare a re-run seeks to a late tick first and refuses
that line.
"""
import re

IDENTICAL_LINE = re.compile(r"^\[tas_editor\] re-run identical ticks=(\d+)")


def empty_reruns(lines):
	"""The "re-run identical" lines among `lines` that compared no tick."""
	out = []
	for line in lines:
		m = IDENTICAL_LINE.match(line)
		if m and int(m.group(1)) == 0:
			out.append(line)
	return out


def compared_ticks(lines):
	"""The tick counts of the "re-run identical" lines among `lines`, in order."""
	return [int(m.group(1)) for m in (IDENTICAL_LINE.match(line) for line in lines) if m]
