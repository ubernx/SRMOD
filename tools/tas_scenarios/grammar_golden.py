"""The script grammar against golden dumps: does the replayer still parse and compile every
file of the corpus as it did when the golden files were recorded?

The corpus tools/tas_tests/corpus/tasc_*.ltx (written by tools/tas_tests/make_corpus.py) is
installed into <GAME_ROOT>/gamedata/config under its own names. The game waits for the main
menu, reloads the scripts and runs "tas_replayer_dump <name>" for every corpus file, which
writes <APPDATA>/logs/tas_dump_<name>.txt (and, from the shared grammar header on,
tas_dump_<name>.tokens.txt). Each dump is compared byte for byte with
tools/tas_tests/corpus/golden/<name>.txt (<name>.tokens.txt). When the game copy has the
user's own bar.ltx it is dumped too and compared with intermediate/tas_tests/golden_local/,
which is never committed because the script is the user's.

The [tas_replayer] lines that the game logs between "@log grammar_golden begin" and
"@log grammar_golden end", without the "dump ..." lines and without lines about the user's
bar.ltx, are compared in order with tools/tas_tests/corpus/golden/reload_diagnostics.txt:
the texts, owners and order of the reload's diagnostics.

--record rewrites the golden files from this run instead of comparing. Every corpus file
needs both golden dumps; the token dump of the user's bar.ltx is compared only when its
local golden file exists.
"""
import os
import shutil

NAME = "grammar_golden"
ORDER = 30

SUFFIXES = ("", ".tokens")


def corpus_dir(h):
	return os.path.join(h.TESTS_DIR, "corpus")


def first_different_line(a, b):
	"""The 1-based number of the first line in which two byte strings differ, or 0 when equal."""
	if a == b:
		return 0
	lines_a = a.split(b"\n")
	lines_b = b.split(b"\n")
	for index in range(max(len(lines_a), len(lines_b))):
		if index >= len(lines_a) or index >= len(lines_b) or lines_a[index] != lines_b[index]:
			return index + 1
	return max(len(lines_a), len(lines_b))


def read_bytes(path):
	with open(path, "rb") as f:
		return f.read()


def dump_path(h, name, suffix):
	return os.path.join(h.logs_dir(), "tas_dump_%s%s.txt" % (name, suffix))


def test_text(template, names):
	"""The test file of a run and the names it does not dump.

	template is tools/tas_tests/grammar_golden.txt, which dumps every corpus file. A name it
	does not dump (the user's bar.ltx) gets its dump line before "@log grammar_golden end".
	"""
	lines = template.replace("\r\n", "\n").split("\n")
	dumped = [line.split(" ", 1)[1].strip() for line in lines if line.startswith("tas_replayer_dump ")]
	extra = [name for name in names if name not in dumped and name == "bar"]
	missing = [name for name in names if name not in dumped and name != "bar"]
	end = lines.index("@log grammar_golden end")
	lines[end:end] = ["tas_replayer_dump %s" % name for name in extra]
	return "\r\n".join(line for line in lines if line) + "\r\n", missing


DIAGNOSTICS_GOLDEN = "reload_diagnostics.txt"


def reload_diagnostics(lines):
	"""The [tas_replayer] lines of the logged block, without dump lines and lines about bar.ltx."""
	result = []
	inside = False
	for line in lines:
		if line == "[tas_test] grammar_golden begin":
			inside = True
		elif line == "[tas_test] grammar_golden end":
			inside = False
		elif inside and line.startswith("[tas_replayer] ") and not line.startswith("[tas_replayer] dump ") and "'bar.ltx'" not in line:
			result.append(line)
	return result


def run(h, options):
	names = sorted(file_name[:-4] for file_name in os.listdir(corpus_dir(h)) if file_name.endswith(".ltx"))
	h.install_scripts(dict((name + ".ltx", os.path.join(corpus_dir(h), name + ".ltx")) for name in names))

	# The user's own script is only read: it stays where it is and is dumped under its name.
	golden = dict((name, os.path.join(corpus_dir(h), "golden", name)) for name in names)
	if os.path.isfile(os.path.join(h.game_config_dir(), "bar.ltx")):
		names.append("bar")
		golden["bar"] = os.path.join(h.OUT_DIR, "golden_local", "bar")

	for name in names:
		for suffix in SUFFIXES:
			h.remove_file(dump_path(h, name, suffix))
	test, missing = test_text(h.read_text(os.path.join(h.TESTS_DIR, "grammar_golden.txt")), names)
	checks = [(not missing, "grammar test file dumps every corpus file" + (": missing " + ", ".join(missing) if missing else ""))]
	h.install_test("grammar_golden", test)
	h.write_config({"tas_replayer": "1"}, "grammar_golden")
	result = h.run_game()

	problem = h.run_problem(result)
	checks.append((not problem, "grammar driver finished without timeout" + (": " + problem if problem else "")))

	kept_dir = os.path.join(h.OUT_DIR, "grammar")
	os.makedirs(kept_dir, exist_ok=True)
	for name in names:
		for suffix in SUFFIXES:
			label = "grammar %s%s" % (name, " tokens" if suffix else "")
			produced = dump_path(h, name, suffix)
			expected = golden[name] + suffix + ".txt"
			optional = suffix and name == "bar" and not os.path.isfile(expected)
			if not os.path.isfile(produced):
				if optional and not options.record:
					continue
				checks.append((False, "%s: no dump %s" % (label, produced)))
				continue
			kept = os.path.join(kept_dir, os.path.basename(produced))
			shutil.move(produced, kept)
			if options.record:
				os.makedirs(os.path.dirname(expected), exist_ok=True)
				shutil.copyfile(kept, expected)
				checks.append((True, "%s recorded into %s" % (label, expected)))
				continue
			if not os.path.isfile(expected):
				if optional:
					continue
				checks.append((False, "%s: no golden file %s" % (label, expected)))
				continue
			line = first_different_line(read_bytes(kept), read_bytes(expected))
			checks.append((line == 0, label if line == 0 else "%s: first different line %d" % (label, line)))

	diagnostics = reload_diagnostics(result.log_lines)
	expected = os.path.join(corpus_dir(h), "golden", DIAGNOSTICS_GOLDEN)
	label = "grammar reload diagnostics"
	if options.record:
		h.write_text(expected, "".join(line + "\n" for line in diagnostics))
		checks.append((True, "%s recorded into %s (%d lines)" % (label, expected, len(diagnostics))))
	elif not os.path.isfile(expected):
		checks.append((False, "%s: no golden file %s" % (label, expected)))
	else:
		wanted = [line for line in h.read_text(expected).splitlines() if line]
		differ = [i for i in range(max(len(wanted), len(diagnostics)))
			if i >= len(wanted) or i >= len(diagnostics) or wanted[i] != diagnostics[i]]
		checks.append((not differ, label if not differ else "%s: first different line %d (%d logged, %d expected)"
			% (label, differ[0] + 1, len(diagnostics), len(wanted))))
	return checks
