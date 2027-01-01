"""The script library from two roots (Task 4 of plan 1).

The replayer collects scripts from the config folder (root 0, <GAME_ROOT>/gamedata/config)
and from <APPDATA>/tas_scripts (root 1; during a test the harness's private application
data folder). The scenario installs, from tools/tas_tests/scripts:
  root 0: roots_a.ltx, sub/roots_b.ltx, roots_bad.ltx (level script without level_name),
          roots_x.ltx, and roots_long.ltx under a name of 70 characters;
  root 1: roots_c.ltx, roots_a_appdata.ltx as roots_a.ltx (overrides root 0),
          roots_x_appdata.ltx as roots_x.ltx (rejected, so root 0's roots_x stays in use),
          roots_main.ltx as main.ltx (the default script; a main.ltx of root 0 is moved aside).

Listing game start (tools/tas_tests/script_roots_list.txt), before any application-data script
is installed: the scripts are reloaded and listed; the folder <APPDATA>/tas_scripts must not
exist afterwards (listing creates nothing).

First game start (tools/tas_tests/script_roots.txt): in the menu the scripts are reloaded,
listed with tas_replayer_list and roots_a and sub\\roots_b are dumped. The list lines of the
roots_ files must be exactly the expected ones, in the expected order (other scripts of the
game copy may stand between them and are ignored), the dump of roots_a must show the
application-data content, and sub\\roots_b must be accepted. Then tas_test_cnpp is loaded:
main.ltx of root 1 autostarts and its trace must have records.

Second game start (tools/tas_tests/script_roots_off.txt): main.ltx gets "autostart = off";
after the load and 300 frames the log must have no autostart line and the list must show the
script with autostart=0. Then tas_replayer_run without a name must report that there is no
default script and start nothing (spec R10), and tas_replayer_run main must start it.

Only the late autostart is run (--early is ignored).
"""
import os

NAME = "script_roots"
ORDER = 50

LONG_KEY = "roots_long_" + "x" * 59		# 70 characters

OVERRIDES = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "1",
	"tas_replayer_saveloaded_default": "1",
	"tas_replayer_level_scripts_early": "0",
}

EXPECTED_SCRIPTS = [
	"key=roots_a root=1 type=extended level=rootsa zone=0 autostart=1 writable=1 overrides=1",
	"key=roots_x root=0 type=extended level=rootsx zone=0 autostart=1 writable=1 overrides=0",
	"key=sub\\roots_b root=0 type=extended level=subrootsb zone=0 autostart=1 writable=1 overrides=0",
	"key=roots_c root=1 type=extended level=rootsc zone=0 autostart=1 writable=1 overrides=0",
]

EXPECTED_REJECTED = [
	"[tas_replayer] rejected root=0 path=roots_bad.ltx reason=level script without level_name",
	"[tas_replayer] rejected root=0 path=%s.ltx reason=name too long" % LONG_KEY,
	"[tas_replayer] rejected root=1 path=roots_x.ltx reason=unknown script_type 'level ; note'",
]

MAIN_ON = "key=main root=1 type=default level=main zone=0 autostart=1 writable=1 overrides=0"
MAIN_OFF = "key=main root=1 type=default level=main zone=0 autostart=0 writable=1 overrides=0"


def appdata_scripts_dir(h):
	return os.path.join(h.APPDATA, "tas_scripts")


def install_appdata_scripts(h, files):
	"""Installs scripts into <APPDATA>/tas_scripts: {relative path: source path}.

	The folder is the harness's private application data folder, so nothing of the user's is
	replaced; the files and the folders created for them go into the harness's own bookkeeping
	and cleanup() removes them.
	"""
	for relative, source in files.items():
		target = os.path.join(appdata_scripts_dir(h), relative)
		h.make_dirs(os.path.dirname(target))
		if target not in h._added_files:
			h._added_files.append(target)
		h.write_text(target, h.read_text(source))


def move_config_file_aside(h, relative):
	"""Moves <GAME_ROOT>/gamedata/config/<relative> to its backup name; cleanup() puts it back."""
	target = os.path.join(h.game_config_dir(), relative)
	backup = target + h.BACKUP_SUFFIX
	if target in h._installed_scripts:
		return
	if os.path.exists(target):
		if os.path.exists(backup):
			# An interrupted run left its file under the original name; the backup is the original.
			os.remove(target)
		else:
			os.replace(target, backup)
	h._installed_scripts.append(target)


def list_lines(lines, begin, end):
	"""The [tas_replayer] script/rejected/list end lines between two [tas_test] marks."""
	result = []
	inside = begin is None
	for line in lines:
		if begin is not None and line == begin:
			inside = True
		elif end is not None and line == end:
			inside = False
		elif inside and line.startswith(("[tas_replayer] script ", "[tas_replayer] rejected ", "[tas_replayer] list end")):
			result.append(line)
	return result


def script_entries(lines):
	"""[(index, rest)] of the "[tas_replayer] script <index> key=..." lines."""
	entries = []
	for line in lines:
		parts = line.split(" ", 3)
		if len(parts) == 4 and parts[1] == "script" and parts[2].isdigit() and parts[3].startswith("key="):
			entries.append((int(parts[2]), parts[3]))
	return entries


def trace_records(path):
	if not os.path.isfile(path):
		return 0
	return len([line for line in open(path, "r", encoding="latin-1") if line.strip() and not line.startswith("#")])


def lines_between(lines, begin, end):
	"""The lines strictly between two marks."""
	result = []
	inside = False
	for line in lines:
		if line == begin:
			inside = True
		elif line == end:
			inside = False
		elif inside:
			result.append(line)
	return result


def run(h, options):
	scripts = os.path.join(h.TESTS_DIR, "scripts")
	checks = []

	# Listing game start: reload and list with no application-data script; nothing may be created.
	existed = os.path.isdir(appdata_scripts_dir(h))
	h.install_test("script_roots_list", h.read_text(os.path.join(h.TESTS_DIR, "script_roots_list.txt")))
	h.write_config(OVERRIDES, "script_roots_list")
	result = h.run_game()
	problem = h.run_problem(result)
	listed = list_lines(result.log_lines, "[tas_test] script_roots_list begin", "[tas_test] script_roots_list end")
	ends = [line for line in listed if line.startswith("[tas_replayer] list end ")]
	created = os.path.isdir(appdata_scripts_dir(h))
	ok = not problem and not existed and not created and len(ends) == 1
	checks.append((ok, "script_roots listing creates no tas_scripts folder" if ok
		else "script_roots listing creates no tas_scripts folder: problem %r, existed before %r, exists after %r, end lines %r"
			% (problem, existed, created, ends)))

	h.install_saves({"tas_test_cnpp": "cnpptower"})
	h.install_scripts({
		"roots_a.ltx": os.path.join(scripts, "roots_a.ltx"),
		os.path.join("sub", "roots_b.ltx"): os.path.join(scripts, "roots_b.ltx"),
		"roots_bad.ltx": os.path.join(scripts, "roots_bad.ltx"),
		"roots_x.ltx": os.path.join(scripts, "roots_x.ltx"),
		LONG_KEY + ".ltx": os.path.join(scripts, "roots_long.ltx"),
	})
	move_config_file_aside(h, "main.ltx")
	install_appdata_scripts(h, {
		"roots_c.ltx": os.path.join(scripts, "roots_c.ltx"),
		"roots_a.ltx": os.path.join(scripts, "roots_a_appdata.ltx"),
		"roots_x.ltx": os.path.join(scripts, "roots_x_appdata.ltx"),
		"main.ltx": os.path.join(scripts, "roots_main.ltx"),
	})

	# First game start: list, dumps, autostart of main.ltx from root 1.
	dumps = {"roots_a": os.path.join(h.logs_dir(), "tas_dump_roots_a.txt"),
		"sub_roots_b": os.path.join(h.logs_dir(), "tas_dump_sub_roots_b.txt")}
	token_dumps = [os.path.join(h.logs_dir(), "tas_dump_roots_a.tokens.txt"),
		os.path.join(h.logs_dir(), "tas_dump_sub_roots_b.tokens.txt")]
	for path in list(dumps.values()) + token_dumps:
		h.remove_file(path)
	h.install_test("script_roots", h.read_text(os.path.join(h.TESTS_DIR, "script_roots.txt")))
	h.write_config(OVERRIDES, "script_roots")
	h.keep_trace("roots_main", "stale")
	result = h.run_game()
	kept = h.keep_trace("roots_main", "script_roots")
	problem = h.run_problem(result)
	checks.append((not problem, "script_roots driver finished without timeout" + (": " + problem if problem else "")))

	listed = list_lines(result.log_lines, "[tas_test] script_roots begin", "[tas_test] script_roots end")
	entries = script_entries(listed)
	roots = [(index, rest) for index, rest in entries if " ".join(rest.split()[:1]) in
		("key=roots_a", "key=roots_x", "key=sub\\roots_b", "key=roots_c", "key=" + LONG_KEY, "key=roots_bad")]
	got = [rest for index, rest in roots]
	ordered = all(roots[i][0] < roots[i + 1][0] for i in range(len(roots) - 1))
	ok = got == EXPECTED_SCRIPTS and ordered
	checks.append((ok, "script_roots script lines" if ok else "script_roots script lines: got %r" % roots))
	rejected = sorted(line for line in listed if line.startswith("[tas_replayer] rejected ") and " path=roots_" in line)
	ok = rejected == sorted(EXPECTED_REJECTED)
	checks.append((ok, "script_roots rejected lines" if ok else "script_roots rejected lines: got %r" % rejected))
	ends = [line for line in listed if line.startswith("[tas_replayer] list end ")]
	counted = len(entries)
	counted_rejected = len([line for line in listed if line.startswith("[tas_replayer] rejected ")])
	ok = ends == ["[tas_replayer] list end scripts=%d rejected=%d" % (counted, counted_rejected)]
	checks.append((ok, "script_roots list end line" if ok else "script_roots list end line: got %r" % ends))
	overridden = [line for line in result.log_lines if line.startswith("[tas_replayer] script 'roots_a' is overridden by ")]
	ok = len(overridden) == 1 and overridden[0].lower().endswith(os.path.abspath(os.path.join(appdata_scripts_dir(h), "roots_a.ltx")).lower())
	checks.append((ok, "script_roots override logged once" if ok else "script_roots override logged once: got %r" % overridden))

	dump_a = h.read_text(dumps["roots_a"]) if os.path.isfile(dumps["roots_a"]) else ""
	ok = "accepted 1\r\n" in dump_a and "event waitPH(2)\r\n" in dump_a
	checks.append((ok, "script_roots dump roots_a shows the application-data file" if ok
		else "script_roots dump roots_a shows the application-data file: %r" % dump_a[:200]))
	dump_b = h.read_text(dumps["sub_roots_b"]) if os.path.isfile(dumps["sub_roots_b"]) else ""
	ok = "accepted 1\r\n" in dump_b and "event waitPH(3)\r\n" in dump_b and any(rest.startswith("key=sub\\roots_b ") for index, rest in entries)
	checks.append((ok, "script_roots sub\\roots_b accepted" if ok else "script_roots sub\\roots_b accepted: %r" % dump_b[:200]))
	for path in list(dumps.values()) + token_dumps:
		h.remove_file(path)

	main_on = [rest for index, rest in entries if rest.startswith("key=main ")]
	autostarted = [line for line in result.lines("[tas_replayer] autostart")]
	records = trace_records(kept)
	ok = main_on == [MAIN_ON] and len(autostarted) == 1 and records > 0 and bool(result.lines("[tas_replayer] script finished"))
	checks.append((ok, "script_roots main.ltx of the application-data root autostarts" if ok
		else "script_roots main.ltx of the application-data root autostarts: list %r, %d autostart lines, %d trace records (%s)"
			% (main_on, len(autostarted), records, kept)))

	# Second game start: autostart = off.
	text = h.read_text(os.path.join(scripts, "roots_main.ltx")).replace("script_type = default\n", "script_type = default\nautostart = off\n")
	target = os.path.join(appdata_scripts_dir(h), "main.ltx")
	h.write_text(target, text)
	h.install_test("script_roots_off", h.read_text(os.path.join(h.TESTS_DIR, "script_roots_off.txt")))
	h.write_config(OVERRIDES, "script_roots_off")
	result = h.run_game()
	problem = h.run_problem(result)
	checks.append((not problem, "script_roots off driver finished without timeout" + (": " + problem if problem else "")))
	listed = list_lines(result.log_lines, "[tas_test] script_roots_off begin", "[tas_test] script_roots_off end")
	main_off = [rest for index, rest in script_entries(listed) if rest.startswith("key=main ")]
	autostarted = result.lines("[tas_replayer] autostart")
	ok = not problem and main_off == [MAIN_OFF] and not autostarted
	checks.append((ok, "script_roots autostart off is respected" if ok
		else "script_roots autostart off is respected: list %r, autostart lines %r" % (main_off, autostarted)))
	without_name = lines_between(result.log_lines, "[tas_test] script_roots_off run without a name", "[tas_test] script_roots_off run by key")
	ok = "[tas_replayer] main/default script not found" in without_name and not [line for line in without_name if line.startswith("[tas_replayer] running ")]
	checks.append((ok, "script_roots run without a name finds no default script" if ok
		else "script_roots run without a name finds no default script: %r" % [line for line in without_name if line.startswith("[tas_replayer]")]))
	by_key = lines_between(result.log_lines, "[tas_test] script_roots_off run by key", "[tas_test] script_roots_off end")
	ok = [line for line in by_key if line.startswith("[tas_replayer] running 'main.ltx' ")] != []
	checks.append((ok, "script_roots run by key starts the autostart-off script" if ok
		else "script_roots run by key starts the autostart-off script: %r" % [line for line in by_key if line.startswith("[tas_replayer]")]))
	return checks
