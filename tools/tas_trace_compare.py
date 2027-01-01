"""Compare two TAS tick traces written by the engine (tas_trace v1).

Usage: python tools/tas_trace_compare.py <trace_a> <trace_b>
Exit codes: 0 identical, 1 diverged, 2 header mismatch, 3 record count mismatch
(also used for a trace that lacks its "# end" line, i.e. the game did not close it).

Records are relative to the trace start (tick, steps and time are 0 in record 1), so two
runs of the same script compare field by field.
"""
import sys

FIELDS = ["tick", "steps", "time", "pos.x", "pos.y", "pos.z", "vel.x", "vel.y", "vel.z",
	"yaw", "pitch", "mstate", "mstate_wishful", "airborne"]

INFORMATIONAL = {"build", "start_tick", "start_time", "end"}

EXIT_CODES = {"identical": 0, "diverged": 1, "header": 2, "length": 3}


def parse(path):
	"""Return (headers dict key -> value text, records list of (line_no, fields), duplicate keys)."""
	headers = {}
	records = []
	duplicates = []
	with open(path, "r", encoding="ascii", errors="replace") as f:
		for line_no, raw in enumerate(f, 1):
			line = raw.rstrip("\r\n")
			if not line.strip():
				continue
			if line.startswith("#"):
				parts = line[1:].strip().split(None, 1)
				if parts:
					if parts[0] in headers and parts[0] not in duplicates:
						duplicates.append(parts[0])
					headers[parts[0]] = parts[1] if len(parts) > 1 else ""
				continue
			records.append((line_no, line.split()))
	return headers, records, duplicates


def compare(path_a, path_b):
	headers_a, records_a, duplicates_a = parse(path_a)
	headers_b, records_b, duplicates_b = parse(path_b)

	for path, duplicates in ((path_a, duplicates_a), (path_b, duplicates_b)):
		if duplicates:
			return "header", "duplicate header key in %s: %s" % (path, ", ".join(duplicates))

	for key in list(headers_a) + [k for k in headers_b if k not in headers_a]:
		if key in INFORMATIONAL:
			continue
		va = headers_a.get(key)
		vb = headers_b.get(key)
		if va != vb:
			return "header", "header mismatch: %s: %r vs %r" % (key, va, vb)

	for index, ((line_a, fa), (line_b, fb)) in enumerate(zip(records_a, records_b), 1):
		if fa == fb:
			continue
		for fi in range(max(len(fa), len(fb))):
			va = fa[fi] if fi < len(fa) else "<missing>"
			vb = fb[fi] if fi < len(fb) else "<missing>"
			if va != vb:
				name = FIELDS[fi] if fi < len(FIELDS) else "field%d" % (fi + 1)
				return "diverged", "first divergence at record %d (line %d), field %s: %s vs %s" % (
					index, line_a, name, va, vb)

	unterminated = [path for path, headers in ((path_a, headers_a), (path_b, headers_b))
		if "end" not in headers]

	if len(records_a) != len(records_b):
		message = "record count differs: %d vs %d (first %d identical)" % (
			len(records_a), len(records_b), min(len(records_a), len(records_b)))
		if unterminated:
			message = "unterminated: %s (no '# end' in %s)" % (message, ", ".join(unterminated))
		return "length", message

	if unterminated:
		return "length", "unterminated trace: %s" % ", ".join(unterminated)

	return "identical", "identical: %d records" % len(records_a)


def main(argv=None):
	if argv is None:
		argv = sys.argv[1:]
	if len(argv) != 2:
		print("usage: tas_trace_compare.py <trace_a> <trace_b>", file=sys.stderr)
		return 2
	status, message = compare(argv[0], argv[1])
	print(message)
	return EXIT_CODES[status]


if __name__ == "__main__":
	sys.exit(main())
