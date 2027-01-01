"""Compares the contact dumps ("tas_editor_dev contactdump") of the replayer programs in a game log.

A game of baseline_bar runs three programs (full load, quick1, quick2) and writes one dump per
program. For every pair of dumps (0-1, 0-2, 1-2) this prints the first tick at which they differ,
with the dump lines of that tick and the one before in both.

Compared are the contacts that became solver joints ("c ... j=1"), the scheduled step lines (with the
force before the solve and the control state) and every "eff" line (a slowdown effector on the actor).
Left out: the "tri" lines (their vec, h and stale fields show the state of the shared mesh collider,
which differs between loads by itself), the "sup" lines and the contacts without a joint (a
passable material: they never reach the solver), side steps ("sched=0": the world is frozen and the
actor not stepped), the contact index k= (it counts the contacts without a joint) and the sticky
exception flags of MXCSR (bits 0 to 5). Differences only at the tick after the program's end (when
the stop reaches the replayer) are expected.

Usage: python tools/tas_contact_dump_compare.py <game log> [<game log> ...]
"""
import re
import sys


def dumps_of(path):
	dumps, cur = [], None
	with open(path, encoding="latin-1") as f:
		for raw in f:
			i = raw.find("[tas_editor] cd ")
			if i < 0:
				continue
			body = raw[i + len("[tas_editor] cd "):].rstrip("\n")
			if body.startswith("begin"):
				cur = []
				dumps.append(cur)
			elif body == "end":
				cur = None
			elif cur is not None:
				cur.append(body)
	return dumps


def keep(line):
	if line.startswith("c "):
		return " j=1 " in line
	if line.startswith("eff "):
		return True
	return line.startswith("step ") and " sched=0 " not in line


def norm(line):
	line = re.sub(r" k=\d+", "", line)
	return re.sub(r"csr=([0-9A-F]{8})", lambda m: "csr=%08X" % (int(m.group(1), 16) & ~0x3F), line)


def tick(line):
	m = re.search(r" t=(\d+) ", line)
	return int(m.group(1)) if m else -1


def main(paths):
	for path in paths:
		dumps = dumps_of(path)
		print("==", path, "dump lines:", [len(d) for d in dumps])
		for a, b in ((0, 1), (0, 2), (1, 2)):
			if b >= len(dumps):
				continue
			la = [norm(l) for l in dumps[a] if keep(l)]
			lb = [norm(l) for l in dumps[b] if keep(l)]
			for i in range(min(len(la), len(lb))):
				if la[i] != lb[i]:
					t = min(tick(la[i]), tick(lb[i]))
					print("  %d-%d first difference at tick %d" % (a, b, t))
					for name, d in (("A", dumps[a]), ("B", dumps[b])):
						for l in d:
							if tick(l) in (t - 1, t) and " sched=0 " not in l:
								print("    %s %s" % (name, l))
					break
			else:
				print("  %d-%d identical (%d, %d lines)" % (a, b, len(la), len(lb)))
	return 0


if __name__ == "__main__":
	sys.exit(main(sys.argv[1:]))
