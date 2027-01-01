"""Duplicating, renaming and deleting projects through the console (Task 5 of plan 3, spec P10, P12).

Scripts in the private application-data script root: tas_test_pf_src (a level script for l05_bar on
the save tas_test_pf, a copy of tasdev_bar_south, autostart on) and tas_test_pf_ro (the same text in
a read-only file). In the main menu:
- tas_editor_duplicate tas_test_pf_src tas_test_pf_copy: a new script whose save is a copy of
  tas_test_pf (tas_tas_test_pf_copy) and whose autostart is off;
- tas_editor_duplicate tas_test_pf_src bad-name: refused (the name);
- tas_editor_rename tas_test_pf_copy tas_test_pf_moved: the file is moved, its bytes and save_name kept;
- tas_editor_delete tas_test_pf_moved: the script file and its project save are gone;
- tas_editor_rename tas_test_pf_ro tas_test_pf_ro2 and tas_editor_delete tas_test_pf_ro: refused with
  a reason, the file stays.
"""
import os
import stat

NAME = "project_files"
ORDER = 146

SOURCE = ("[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\n"
	"start_zone = zone(327.039, 5.041, -161.451 | 0.1, 0.1, 0.1, 0, 0)\r\nsave_name = tas_test_pf\r\n\r\n"
	"[script_event]\r\n+forward\r\nwaitPH(10)\r\n-forward\r\n")
COPY_SAVE = "tas_tas_test_pf_copy"


def read(path):
	if not os.path.isfile(path):
		return None
	with open(path, "rb") as f:
		return f.read().decode("latin-1")


def run(h, options):
	root = os.path.join(h.APPDATA, "tas_scripts")
	h.make_dirs(root)
	h.install_saves({"tas_test_pf": "tasdev_bar_south"})
	paths = dict((key, os.path.join(root, key + ".ltx")) for key in
		("tas_test_pf_src", "tas_test_pf_ro", "tas_test_pf_copy", "tas_test_pf_moved", "tas_test_pf_ro2"))
	saves = [os.path.join(h.saves_dir(), COPY_SAVE + extension) for extension in (".sav", ".dds")]
	for path in list(paths.values()) + saves:
		if os.path.exists(path):
			os.chmod(path, stat.S_IREAD | stat.S_IWRITE)
			os.remove(path)
		if path not in h._added_files:
			h._added_files.append(path)
	h.write_text(paths["tas_test_pf_src"], SOURCE)
	h.write_text(paths["tas_test_pf_ro"], SOURCE)
	lines = ["@log project_files begin", "@wait_menu",
		"tas_editor_duplicate tas_test_pf_src tas_test_pf_copy",
		"tas_editor_duplicate tas_test_pf_src bad-name",
		"tas_editor_saves",
		"@log copy written",
		"tas_editor_rename tas_test_pf_copy tas_test_pf_moved",
		"tas_editor_projects",
		"tas_editor_delete tas_test_pf_moved",
		"tas_editor_rename tas_test_pf_ro tas_test_pf_ro2",
		"tas_editor_delete tas_test_pf_ro",
		"tas_editor_projects",
		"@log project_files end", "@flush", "quit", ""]
	h.install_test("project_files", "\n".join(lines))
	h.write_config({"tas_replayer": "1", "tas_replayer_level_scripts": "0", "tas_replayer_saveloaded_default": "0"}, "project_files")
	try:
		os.chmod(paths["tas_test_pf_ro"], stat.S_IREAD)
		result = h.run_game()
	finally:
		os.chmod(paths["tas_test_pf_ro"], stat.S_IREAD | stat.S_IWRITE)
	for line in result.lines("[tas_editor]"):
		if "tas_test_pf" in line and not line.startswith("[tas_editor] save name="):
			h.note(line)

	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	problem = h.run_problem(result)
	check(not problem, "project_files driver finished", problem)
	log = result.lines("[tas_editor]")
	duplicated = "[tas_editor] duplicated tas_test_pf_src as tas_test_pf_copy save=%s autostart=off" % COPY_SAVE in log
	copy_listed = any(line.startswith("[tas_editor] save name=%s valid=1 level=l05_bar " % COPY_SAVE) for line in log)
	check(duplicated and copy_listed, "project_files duplicate copies the script and the save",
		"duplicated line %s, copy listed %s" % (duplicated, copy_listed))
	bad = [line for line in result.lines("[tas_editor] error:") if "bad-name" in line]
	check(len(bad) == 1, "project_files a bad name is refused", "; ".join(bad) or "no error line")
	moved = "[tas_editor] renamed tas_test_pf_copy to tas_test_pf_moved" in log
	# The copy's autostart is off (the listing's active=0), and the rename kept its save_name.
	listed = any(line.startswith("[tas_editor] project key=tas_test_pf_moved status=ready save=%s level=l05_bar active=0 " % COPY_SAVE) for line in log)
	check(moved and listed, "project_files rename keeps the save, the copy's autostart is off", "renamed line %s, listed %s" % (moved, listed))
	deleted = "[tas_editor] deleted tas_test_pf_moved save=%s (deleted)" % COPY_SAVE in log
	gone = not any(os.path.exists(p) for p in (paths["tas_test_pf_copy"], paths["tas_test_pf_moved"], saves[0]))
	check(deleted and gone, "project_files delete removes the script and its project save",
		"deleted line %s, files gone %s" % (deleted, gone))
	refusals = [line for line in result.lines("[tas_editor] error:") if "tas_test_pf_ro" in line]
	ro_kept = read(paths["tas_test_pf_ro"]) == SOURCE and not os.path.exists(paths["tas_test_pf_ro2"])
	check(len(refusals) == 2 and all("cannot be written" in line for line in refusals) and ro_kept,
		"project_files a read-only script refuses rename and delete with a reason", "%s; file kept %s" % ("; ".join(refusals) or "no error line", ro_kept))
	src_kept = read(paths["tas_test_pf_src"]) == SOURCE
	check(src_kept, "project_files the source script is unchanged", "changed")
	return checks
