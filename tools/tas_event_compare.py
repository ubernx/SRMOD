"""Compares the [tas_event] lines of two runs field by field (plan 2026-12-03-tas-loot-live-vs-true, part T).

The game prints the lines while the user cvar tas_event_log is 1, in the same format in every world (frozen tick of the
editor's prediction, editor live run, true run, hand play):

	[tas_event] st=<st> <kind> <fields> | w=<fz|lv|tr|hp> f=<frame> g=<g_tas_tick>

Only the part before " | " is compared. A field is "key=value"; a token without "=" is positional and named arg1, arg2,
... after the kind (open's window, transfer's section, dbclick's cell). Values are compared as text (floats exactly as
printed).

Usage:
	python tools/tas_event_compare.py A B [options]

A and B are log files (an engine log, a copy, or a file holding only event lines). Options:
	--section NAME        only the lines between "[tas_test] <word> sec NAME begin" and "... end" (both files)
	--section-a NAME      the section of A (overrides --section for A); --section-b NAME likewise for B
	--before-hit          only lines before the first "hit" line: each side is cut at its own first hit line, and both
	                      sides at the smaller st of the two first hits (st >= 0). A "ghost" line (tas_ghost_bullets 1:
	                      a bullet of another sender passed through the actor) counts as a hit here, since it exists only
	                      in live and true runs, never in the frozen world
	--cond                only the per-tick "cond" lines
	--kinds K1,K2         only these kinds (use, open, close, press, release, dbclick, transfer, take, reject, drop,
	                      place, hit, ghost, bag, cond)
	--subset NAME         a named set of kinds: ui (use open close press release dbclick), inv (transfer take reject
	                      place bag), drop (drop), cond (cond), hit (hit ghost), all (every kind; the default)
	--exclude-kinds K,..  leave these kinds out
	--ignore FIELD,..     leave these fields out of the compare: "field" for every kind or "kind.field"
	--st-from N --st-to N only lines with N <= st (st-from) and st <= N (st-to)
	--program-only        only lines with st >= 0 (a program ran)

Output: "equal: <n> lines" (exit 0) or the first differing line:
	"differs at line <i> (st=<st> A / st=<st> B) kind <kind>: field <field> A=<value> B=<value>" with both lines after it
	(exit 1). A side that ends first: "differs at line <i>: A has <n> lines, B has <m>". Exit 2: a file or a section
	is missing, or a wrong option.

The module is also used by the scenarios (compare_lines, event_lines, parse_line).
"""
import argparse
import re
import sys

EVENT_PREFIX = "[tas_event] "
SEC_LINE = re.compile(r"^\[tas_test\] \S+ sec (\S+) (begin|end)\b")
ST_FIELD = re.compile(r"^st=(-?\d+)$")

KINDS = ("use", "open", "close", "press", "release", "dbclick", "transfer", "take", "reject", "drop", "place", "hit",
	"ghost", "bag", "cond")
SUBSETS = {
	"ui": ("use", "open", "close", "press", "release", "dbclick"),
	"inv": ("transfer", "take", "reject", "place", "bag"),
	"drop": ("drop",),
	"cond": ("cond",),
	"hit": ("hit", "ghost"),	# ghost: tas_ghost_bullets (design 2026-12-10-tas-ghost-bullets, D5)
	"all": KINDS,
}


class Event(object):
	"""One [tas_event] line: st, kind, ordered fields [(name, value)], the comparable text and the whole line."""

	def __init__(self, st, kind, fields, comparable, line):
		self.st, self.kind, self.fields, self.comparable, self.line = st, kind, fields, comparable, line

	def field(self, name, default=None):
		for k, v in self.fields:
			if k == name:
				return v
		return default


def parse_line(line):
	"""An Event for a [tas_event] line (the prefix may follow other text, as in a harness copy), else None."""
	at = line.find(EVENT_PREFIX)
	if at < 0:
		return None
	body = line[at + len(EVENT_PREFIX):].rstrip("\r\n")
	comparable = body.split(" | ", 1)[0].rstrip()
	tokens = comparable.split()
	if len(tokens) < 2:
		return None
	m = ST_FIELD.match(tokens[0])
	if not m:
		return None
	st, kind = int(m.group(1)), tokens[1]
	fields, n = [], 0
	for tok in tokens[2:]:
		if "=" in tok:
			k, v = tok.split("=", 1)
			fields.append((k, v))
		else:
			n += 1
			fields.append(("arg%d" % n, tok))
	return Event(st, kind, fields, comparable, line.rstrip("\r\n"))


def section_lines(lines, name):
	"""The lines between the begin and end markers of section name (None when the section is absent)."""
	out, inside, seen = [], False, False
	for line in lines:
		m = SEC_LINE.match(line)
		if m and m.group(1) == name:
			if m.group(2) == "begin":
				inside, seen = True, True
				out = []
			else:
				inside = False
			continue
		if inside:
			out.append(line)
	return out if seen else None


def event_lines(lines):
	"""The Events of the [tas_event] lines among lines, in order."""
	return [e for e in (parse_line(l) for l in lines) if e is not None]


def first_hit_st(events):
	for e in events:
		if e.kind == "hit":
			return e.st
	return None


def select(events, kinds=None, exclude=(), st_from=None, st_to=None, program_only=False):
	out = []
	for e in events:
		if kinds is not None and e.kind not in kinds:
			continue
		if e.kind in exclude:
			continue
		if program_only and e.st < 0:
			continue
		if st_from is not None and e.st < st_from:
			continue
		if st_to is not None and e.st > st_to:
			continue
		out.append(e)
	return out


def cut_before_hit(a, b):
	"""Both sides cut at their own first hit line and at the smaller st (>= 0) of the two first hits. A ghost line
	(tas_ghost_bullets 1, design 2026-12-10-tas-ghost-bullets, D5) counts as a hit: NPC fire that passed the actor."""
	def own(events):
		for i, e in enumerate(events):
			if e.kind in ("hit", "ghost"):
				return events[:i], e.st
		return list(events), None
	a2, ha = own(a)
	b2, hb = own(b)
	limits = [h for h in (ha, hb) if h is not None and h >= 0]
	if limits:
		limit = min(limits)
		a2 = [e for e in a2 if e.st < limit]
		b2 = [e for e in b2 if e.st < limit]
	return a2, b2, (min(limits) if limits else None)


def compared_fields(e, ignore):
	return [(k, v) for k, v in e.fields if k not in ignore and ("%s.%s" % (e.kind, k)) not in ignore]


def compare_events(a, b, ignore=()):
	"""None when equal, else (index, text)."""
	ignore = set(ignore)
	for i in range(max(len(a), len(b))):
		if i >= len(a) or i >= len(b):
			return i, "differs at line %d: A has %d lines, B has %d%s" % (i + 1, len(a), len(b),
				"\n  A: %s" % a[i].comparable if i < len(a) else "\n  B: %s" % b[i].comparable)
		ea, eb = a[i], b[i]
		if ea.st != eb.st:
			return i, "differs at line %d (st=%d A / st=%d B) kind %s/%s: field st A=%d B=%d\n  A: %s\n  B: %s" % (
				i + 1, ea.st, eb.st, ea.kind, eb.kind, ea.st, eb.st, ea.comparable, eb.comparable)
		if ea.kind != eb.kind:
			return i, "differs at line %d (st=%d): kind A=%s B=%s\n  A: %s\n  B: %s" % (i + 1, ea.st, ea.kind, eb.kind,
				ea.comparable, eb.comparable)
		fa, fb = compared_fields(ea, ignore), compared_fields(eb, ignore)
		if fa == fb:
			continue
		for j in range(max(len(fa), len(fb))):
			ka, va = fa[j] if j < len(fa) else ("-", "-")
			kb, vb = fb[j] if j < len(fb) else ("-", "-")
			if (ka, va) != (kb, vb):
				name = ka if ka == kb else "%s/%s" % (ka, kb)
				return i, "differs at line %d (st=%d A / st=%d B) kind %s: field %s A=%s B=%s\n  A: %s\n  B: %s" % (
					i + 1, ea.st, eb.st, ea.kind, name, va, vb, ea.comparable, eb.comparable)
	return None


def compare_lines(lines_a, lines_b, kinds=None, exclude=(), before_hit=False, ignore=(), st_from=None, st_to=None,
		program_only=False):
	"""(equal, message, n_a, n_b) for two lists of log lines (already cut to their sections)."""
	a = select(event_lines(lines_a), kinds, exclude, st_from, st_to, program_only)
	b = select(event_lines(lines_b), kinds, exclude, st_from, st_to, program_only)
	cut = None
	if before_hit:
		a, b, cut = cut_before_hit(a, b)
	d = compare_events(a, b, ignore)
	suffix = "" if cut is None else " (before the first hit at st %d)" % cut
	if d is None:
		return True, "equal: %d lines%s" % (len(a), suffix), len(a), len(b)
	return False, d[1] + ("\n  " + suffix.strip() if suffix else ""), len(a), len(b)


def read_lines(path):
	with open(path, "r", encoding="latin-1", errors="replace") as f:
		return [l.rstrip("\r\n") for l in f]


def kinds_of(args):
	kinds = None
	if args.subset:
		if args.subset not in SUBSETS:
			raise ValueError("unknown subset %r (subsets: %s)" % (args.subset, ", ".join(sorted(SUBSETS))))
		kinds = set(SUBSETS[args.subset])
	if args.kinds:
		listed = set(k.strip() for k in args.kinds.split(",") if k.strip())
		kinds = listed if kinds is None else kinds & listed
	if args.cond:
		kinds = {"cond"}
	return kinds


def main(argv):
	p = argparse.ArgumentParser(description="Compare the [tas_event] lines of two runs.")
	p.add_argument("a")
	p.add_argument("b")
	p.add_argument("--section")
	p.add_argument("--section-a")
	p.add_argument("--section-b")
	p.add_argument("--before-hit", action="store_true")
	p.add_argument("--cond", action="store_true")
	p.add_argument("--kinds")
	p.add_argument("--subset")
	p.add_argument("--exclude-kinds", default="")
	p.add_argument("--ignore", default="")
	p.add_argument("--st-from", type=int)
	p.add_argument("--st-to", type=int)
	p.add_argument("--program-only", action="store_true")
	try:
		args = p.parse_args(argv)
	except SystemExit:
		return 2
	try:
		kinds = kinds_of(args)
	except ValueError as error:
		print(str(error))
		return 2
	sides = []
	for path, sec in ((args.a, args.section_a or args.section), (args.b, args.section_b or args.section)):
		try:
			lines = read_lines(path)
		except (IOError, OSError) as error:
			print("cannot read %s: %s" % (path, error))
			return 2
		if sec:
			cut = section_lines(lines, sec)
			if cut is None:
				print("section %s not found in %s" % (sec, path))
				return 2
			lines = cut
		sides.append(lines)
	exclude = tuple(k.strip() for k in args.exclude_kinds.split(",") if k.strip())
	ignore = tuple(k.strip() for k in args.ignore.split(",") if k.strip())
	ok, text, _, _ = compare_lines(sides[0], sides[1], kinds, exclude, args.before_hit, ignore, args.st_from, args.st_to,
		args.program_only)
	print(text)
	return 0 if ok else 1


if __name__ == "__main__":
	sys.exit(main(sys.argv[1:]))
