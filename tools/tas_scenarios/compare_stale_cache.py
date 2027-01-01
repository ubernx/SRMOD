"""A stored path that does not belong to its script is refused (Task 8 of plan 3, Review Focus 5).

Projects in the private application-data script root, each tools/tas_tests/scripts/tas_test_base.ltx
on the harness's copy of cnpptower: tas_test_csc_a (the one the session opens), tas_test_csc_b (its
path cache is written, then its script is changed on disk), tas_test_csc_none (never opened: no
cache), tas_test_csc_cut (its cache is written and then cut by 10 bytes) and tas_test_csc_dirty (its
cache is written at a first close; a second open edits it without saving and closes).

Game 1: open tas_test_csc_b, close; open tas_test_csc_cut, close; open tas_test_csc_dirty, close;
open tas_test_csc_dirty, "tas_editor_item_add 0 +crouch", Edit, close without saving (the caches
are written at the close, and never for unsaved text). Between the games the scenario appends a wait to tas_test_csc_b's [script_event] and cuts
tas_test_csc_cut's cache. Game 2: open tas_test_csc_a, "tas_editor_compare" with each of the three,
"tas_editor_compare tas_test_csc_dirty", "tas_editor_compare off", close.

Checks: "stale cache refused" (the compare with tas_test_csc_b says "the stored path of
tas_test_csc_b belongs to an older version of the script" and prints no split or end row); "missing
and cut caches refused" (the compares with tas_test_csc_none and tas_test_csc_cut give an error and no
row; the two sentences "has no stored path" and "cannot be read"); "cache of unsaved edits not
written" (the compare with tas_test_csc_dirty accepts its stored path: the close with unsaved edits
did not replace the cache, and the game logged that it was not written).
"""
import os

NAME = "compare_stale_cache"
ORDER = 132

FIRST_TEST = """@log compare_stale_cache first begin
@timeout 300
@wait_menu
tas_editor_open tas_test_csc_b
@wait editor edit
tas_editor_close
@wait_menu
tas_editor_open tas_test_csc_cut
@wait editor edit
tas_editor_close
@wait_menu
tas_editor_open tas_test_csc_dirty
@wait editor edit
tas_editor_close
@wait_menu
tas_editor_open tas_test_csc_dirty
@wait editor edit
tas_editor_item_add 0 +crouch
@wait editor edit
tas_editor_close
@wait_menu
@log compare_stale_cache first end
@flush
quit
"""

SECOND_TEST = """@log compare_stale_cache second begin
@timeout 300
@wait_menu
tas_editor_open tas_test_csc_a
@wait editor edit
tas_editor_compare tas_test_csc_b
tas_editor_compare tas_test_csc_none
tas_editor_compare tas_test_csc_cut
tas_editor_compare tas_test_csc_dirty
tas_editor_compare off
tas_editor_close
@wait_menu
@log compare_stale_cache second end
@flush
quit
"""

KEYS = ("tas_test_csc_a", "tas_test_csc_b", "tas_test_csc_none", "tas_test_csc_cut", "tas_test_csc_dirty")


def script_path(h, key):
	return os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")


def config():
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
		"tas_editor_verify_on_save": "0",
	}


def compare_lines(result, key):
	"""The lines after "compare with <key>" (or the error for it) up to the next compare command's."""
	out = []
	inside = False
	for line in result.log_lines:
		if line.startswith("[tas_editor] compare with ") or line.startswith("[tas_editor] compare request "):
			inside = line.split()[3] == key if len(line.split()) > 3 else False
			continue
		if inside and (line.startswith("[tas_editor] compare") or line.startswith("[tas_editor] error: ")):
			out.append(line)
	return out


def run(h, options):
	base = h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	for key in KEYS:
		target = script_path(h, key)
		h.make_dirs(os.path.dirname(target))
		for path in (target, target + ".tmp", target + ".autosave", target + ".path", target + ".path.tmp", target + ".path.old"):
			if path not in h._added_files:
				h._added_files.append(path)
		h.write_text(target, base)
	h.install_saves({"tas_test_base": "cnpptower"})

	h.install_test("compare_stale_cache_first", FIRST_TEST)
	h.write_config(config(), "compare_stale_cache_first")
	first = h.run_game(360)
	for line in first.lines("[tas_editor]"):
		h.note("first: %s" % line)
	problem = h.run_problem(first)

	cache_b = script_path(h, "tas_test_csc_b") + ".path"
	cache_cut = script_path(h, "tas_test_csc_cut") + ".path"
	have = (os.path.isfile(cache_b), os.path.isfile(cache_cut))
	h.write_text(script_path(h, "tas_test_csc_b"), base.rstrip("\r\n") + "\nwaitPH(1)\n")
	if have[1]:
		with open(cache_cut, "rb") as f:
			data = f.read()
		with open(cache_cut, "wb") as f:
			f.write(data[:-10])

	h.install_test("compare_stale_cache", SECOND_TEST)
	h.write_config(config(), "compare_stale_cache")
	second = h.run_game(360)
	for line in second.lines("[tas_editor]"):
		h.note("second: %s" % line)
	problem2 = h.run_problem(second)
	ended = second.lines("[tas_editor] compare off")

	checks = []
	stale = compare_lines(second, "tas_test_csc_b")
	expected = "the stored path of tas_test_csc_b belongs to an older version of the script"
	ok = (not problem and not problem2 and all(have) and any(expected in line for line in stale)
		and not any(" this=" in line for line in stale))
	text = "stale cache refused"
	checks.append((ok, "%s (%s)" % (text, stale) if ok else "%s: problem %r %r, caches written %s, lines %s" % (text, problem, problem2, have, stale)))

	none = compare_lines(second, "tas_test_csc_none")
	cut = compare_lines(second, "tas_test_csc_cut")
	ok = (not problem2 and bool(ended) and any("tas_test_csc_none has no stored path" in l for l in none)
		and any("the stored path of tas_test_csc_cut cannot be read" in l for l in cut)
		and not any(" this=" in l for l in none + cut))
	text = "missing and cut caches refused"
	checks.append((ok, "%s (%s; %s)" % (text, none, cut) if ok else "%s: problem %r, none %s, cut %s, off %s" % (text, problem2, none, cut, ended)))

	dirty = compare_lines(second, "tas_test_csc_dirty")
	not_written = first.lines("[tas_editor] path cache not written: the text is not the saved one")
	ok = (not problem and not problem2 and any(l.startswith("[tas_editor] compare done") for l in dirty)
		and not any("error: " in l for l in dirty) and bool(not_written))
	text = "cache of unsaved edits not written"
	checks.append((ok, "%s (%s; %s)" % (text, dirty, not_written) if ok else "%s: problem %r %r, lines %s, not written lines %s" % (text, problem, problem2, dirty, not_written)))
	return checks
