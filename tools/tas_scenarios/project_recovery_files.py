"""The recovery copies of a project follow its script (Task 11 of plan 3, spec P10, 11.4).

A script can have two files beside it: "<file>.ltx.autosave" (the recovery copy an editing session
writes) and "<file>.ltx.autosave.found" (a recovery copy found at an open, kept until the user takes
or discards it). Scripts in the private application-data script root, each with both files:
- tas_editor_rename tas_test_prf_a tas_test_prf_b: the script and both copies move, bytes kept;
- tas_editor_rename tas_test_prf_c tas_test_prf_d while a stray "tas_test_prf_d.ltx.autosave.found"
  exists: the copy cannot be moved, the rename fails as a whole, the script and its copies stay under
  the old name and nothing is left under the new one but the stray file;
- tas_editor_delete tas_test_prf_e: the script and both copies are gone;
- tas_editor_duplicate tas_test_prf_f tas_test_prf_g: the duplicate is a new project from the saved
  text and gets no recovery copy; the original keeps both.
Task 15: a script can have more found copies (".autosave.found2" up to ".autosave.found64", the last one
the session model makes): tas_test_prf_h has ".found2", ".found3" and ".found64" besides the two, and is
renamed to tas_test_prf_i; tas_test_prf_j has the same and is deleted. Every copy goes along.
"""
import os

NAME = "project_recovery_files"
ORDER = 147

SOURCE = ("[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\n"
	"start_zone = zone(327.039, 5.041, -161.451 | 0.1, 0.1, 0.1, 0, 0)\r\nsave_name = prf_nosave\r\n\r\n"
	"[script_event]\r\n+forward\r\nwaitPH(10)\r\n-forward\r\n")
AUTO = ".autosave"
FOUND = ".autosave.found"
KEYS = ("a", "b", "c", "d", "e", "f", "g", "h", "i", "j")
MORE = (".autosave.found2", ".autosave.found3", ".autosave.found64")


def read(path):
	if not os.path.isfile(path):
		return None
	with open(path, "rb") as f:
		return f.read().decode("latin-1")


def run(h, options):
	root = os.path.join(h.APPDATA, "tas_scripts")
	h.make_dirs(root)
	path = lambda key, suffix="": os.path.join(root, "tas_test_prf_%s.ltx%s" % (key, suffix))
	for key in KEYS:
		for suffix in ("", AUTO, FOUND) + MORE:
			p = path(key, suffix)
			if os.path.exists(p):
				os.remove(p)
			if p not in h._added_files:
				h._added_files.append(p)
	copies = {}
	for key in ("a", "c", "e", "f"):
		h.write_text(path(key), SOURCE)
		for suffix in (AUTO, FOUND):
			copies[(key, suffix)] = "%s copy of %s\r\n" % (suffix, key)
			h.write_text(path(key, suffix), copies[(key, suffix)])
	for key in ("h", "j"):
		h.write_text(path(key), SOURCE)
		for suffix in (AUTO, FOUND) + MORE:
			copies[(key, suffix)] = "%s copy of %s\r\n" % (suffix, key)
			h.write_text(path(key, suffix), copies[(key, suffix)])
	stray = "a stray recovery copy\r\n"
	h.write_text(path("d", FOUND), stray)
	lines = ["@log project_recovery_files begin", "@wait_menu",
		"tas_editor_rename tas_test_prf_a tas_test_prf_b",
		"tas_editor_rename tas_test_prf_c tas_test_prf_d",
		"tas_editor_delete tas_test_prf_e",
		"tas_editor_duplicate tas_test_prf_f tas_test_prf_g",
		"tas_editor_rename tas_test_prf_h tas_test_prf_i",
		"tas_editor_delete tas_test_prf_j",
		"@log project_recovery_files end", "@flush", "quit", ""]
	h.install_test("project_recovery_files", "\n".join(lines))
	h.write_config({"tas_replayer": "1", "tas_replayer_level_scripts": "0", "tas_replayer_saveloaded_default": "0"}, "project_recovery_files")
	result = h.run_game(120)
	for line in result.lines("[tas_editor]"):
		if "tas_test_prf" in line:
			h.note(line)

	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	problem = h.run_problem(result)
	check(not problem, "project_recovery_files driver finished", problem)
	log = result.lines("[tas_editor]")
	errors = result.lines("[tas_editor] error:")

	renamed = "[tas_editor] renamed tas_test_prf_a to tas_test_prf_b" in log
	moved = [s for s in (AUTO, FOUND) if read(path("b", s)) == copies[("a", s)]]
	left = [s or ".ltx" for s in ("", AUTO, FOUND) if os.path.exists(path("a", s))]
	check(renamed and read(path("b")) == SOURCE and len(moved) == 2 and not left,
		"rename moves the recovery copies with the script",
		"renamed line %s, moved %s, left under the old name %s" % (renamed, moved, left))

	refused = [l for l in errors if "tas_test_prf_c" in l]
	kept = read(path("c")) == SOURCE and all(read(path("c", s)) == copies[("c", s)] for s in (AUTO, FOUND))
	clean = not os.path.exists(path("d")) and not os.path.exists(path("d", AUTO)) and read(path("d", FOUND)) == stray
	check(len(refused) == 1 and kept and clean, "a recovery copy that cannot be moved fails the rename as a whole",
		"error lines %s, old files kept %s, new name clean %s" % (refused, kept, clean))

	deleted = any(l.startswith("[tas_editor] deleted tas_test_prf_e ") for l in log)
	remaining = [s or ".ltx" for s in ("", AUTO, FOUND) if os.path.exists(path("e", s))]
	check(deleted and not remaining, "delete removes the recovery copies with the script",
		"deleted line %s, remaining %s" % (deleted, remaining))

	duplicated = any(l.startswith("[tas_editor] duplicated tas_test_prf_f as tas_test_prf_g ") for l in log)
	dup_copies = [s for s in (AUTO, FOUND) if os.path.exists(path("g", s))]
	orig_kept = all(read(path("f", s)) == copies[("f", s)] for s in (AUTO, FOUND))
	check(duplicated and os.path.exists(path("g")) and not dup_copies and orig_kept,
		"duplicate copies no recovery copy",
		"duplicated line %s, copies of the duplicate %s, original's kept %s" % (duplicated, dup_copies, orig_kept))

	# Task 15: every found copy goes along, up to the last number the session model makes.
	all_copies = (AUTO, FOUND) + MORE
	moved = [sfx for sfx in all_copies if read(path("i", sfx)) == copies[("h", sfx)]]
	left = [sfx or ".ltx" for sfx in ("",) + all_copies if os.path.exists(path("h", sfx))]
	gone = [sfx or ".ltx" for sfx in ("",) + all_copies if os.path.exists(path("j", sfx))]
	check(len(moved) == len(all_copies) and not left and not gone and read(path("i")) == SOURCE,
		"rename and delete take every found copy along (found2, found3, found64)",
		"moved %s, left under the old name %s, left after delete %s" % (moved, left, gone))

	others = [l for l in errors if "tas_test_prf_c" not in l]
	check(not others, "no other error line", "; ".join(others))
	return checks
