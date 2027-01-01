"""Keeper-line rule of a game log (plan 2026-12-05 level_hardreload entry poses, 3.2 and 5.3). Read-only.

usage: python tools/tas_keeper_lines.py [--off] LOG...

Per log it counts
	reloads    "[tas_replayer] level_hardreload: dead quicksave and quickload before ..." (the replayer's in-place reloads)
	job saves  "[tas_editor] job: level_hardreload dead quicksave at the autostart point ..." (hard editor jobs)
	keeper     "[tas] level_hardreload save: entry poses kept, <n> objects (...)" (one line per kept save)
	no-snap    "! [tas] level_hardreload save: no entry snapshot of this world ..." (must never appear)
PASS per log: keeper == reloads + job saves (with --off, tas_hardreload_entry_poses 0: keeper == 0) and no-snap == 0.
Exit 0 when every log passes, 1 otherwise.

Importable: counts(lines) -> dict, judge(lines, off=False) -> (ok, text), KEEPER (regex with n, c, s, i).
"""
import re
import sys

RELOAD = "[tas_replayer] level_hardreload: dead quicksave and quickload before "
JOB_SAVE = "[tas_editor] job: level_hardreload dead quicksave at the autostart point"
KEEPER_TEXT = "[tas] level_hardreload save: entry poses kept"
NO_SNAPSHOT = "[tas] level_hardreload save: no entry snapshot"
KEEPER = re.compile(r"\[tas\] level_hardreload save: entry poses kept, (\d+) objects \((\d+) creatures, (\d+) skeletons, "
	r"(\d+) ground items\)")


def counts(lines):
	"""{"reloads", "jobs", "keeper", "nosnap"} of the log lines."""
	out = {"reloads": 0, "jobs": 0, "keeper": 0, "nosnap": 0}
	for line in lines:
		if line.startswith(RELOAD):
			out["reloads"] += 1
		elif line.startswith(JOB_SAVE):
			out["jobs"] += 1
		elif KEEPER_TEXT in line:
			out["keeper"] += 1
		elif NO_SNAPSHOT in line:
			out["nosnap"] += 1
	return out


def keeper_counts(lines):
	"""[(n, c, s, i)] of the keeper lines among lines."""
	return [tuple(int(x) for x in m.groups()) for m in (KEEPER.search(l) for l in lines) if m]


def judge(lines, off=False):
	"""(ok, text): the rule of the module docstring on the log lines."""
	c = counts(lines)
	want = 0 if off else c["reloads"] + c["jobs"]
	ok = c["keeper"] == want and c["nosnap"] == 0
	text = "reloads %d, job saves %d, keeper lines %d (expected %d%s), no-snapshot lines %d" % (
		c["reloads"], c["jobs"], c["keeper"], want, ", cvar off" if off else "", c["nosnap"])
	return ok, text


def read_lines(path):
	with open(path, "r", encoding="latin-1", newline="") as f:
		return [l.rstrip("\r\n") for l in f.read().split("\n")]


def main(argv):
	off = "--off" in argv
	logs = [a for a in argv if a != "--off"]
	if not logs:
		print(__doc__)
		return 2
	bad = 0
	for path in logs:
		ok, text = judge(read_lines(path), off)
		print("%s %s: %s" % ("PASS" if ok else "FAIL", path, text))
		bad += 0 if ok else 1
	return 0 if not bad else 1


if __name__ == "__main__":
	sys.exit(main(sys.argv[1:]))
