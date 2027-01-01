"""A script whose file cannot be written is saved as an override in the application-data root (Task 10
of plan 2, spec 5.3, 8.3).

The project tas_test_ovr is tools/tas_tests/scripts/tas_test_base.ltx installed in the game copy's
config folder (root 0) and made read-only by the harness (file attribute). One game start
(tas_editor_verify_on_save 0): open, Edit, "tas_editor_save", Edit, "tas_replayer_list", close.

Task 13 adds the same case for a script of the config folder that can be written (tas_test_ovw): the
editor never writes there. One game start: open, Edit, "tas_editor_item_add 0 +crouch", Edit, three
seconds (the recovery copy), "tas_editor_save", Edit, "tas_replayer_list", close; a second session
opens the script again and prints its text. Check "writable config-folder script": the "saved" line and
the "recovery copy written" line name the override in <APPDATA>\tas_scripts, the original's bytes
are unchanged (hashes), no ".autosave" lies beside the original, the list line says overrides=1, and
the second session's text has the new token.

Fix round 1 of task 13: tas_test_ovb, the same script in the config folder, with a file at its override
path that is not a script (the library does not take it and lists the config file): the first game
start opens it and saves; check "a file at the override path that is not a script refuses the session's
save": the refusal names that file, its bytes and the original's are unchanged.

Check "override save": the "saved" line names <APPDATA>\\tas_scripts\\tas_test_ovr.ltx, that file
holds the script's bytes, the original is unchanged, and the list line of tas_test_ovr says
overrides=1.
"""
import hashlib
import os
import stat

NAME = "save_override"
ORDER = 92

TEST = """@log save_override begin
@timeout 300
@wait_menu
tas_editor_open tas_test_ovr
@wait editor edit
tas_editor_save
@wait editor edit
tas_replayer_list
tas_editor_close
@wait_menu
tas_editor_open tas_test_ovb
@wait editor edit
tas_editor_save
@wait editor edit
tas_editor_close
@wait_menu
@log save_override end
@flush
quit
"""


BROKEN = "; not a script: the user broke this override by hand\r\nthis line is not ltx\r\n"


WRITABLE_TEST = """@log save_override_writable begin
@timeout 300
@wait_menu
tas_editor_open tas_test_ovw
@wait editor edit
tas_editor_item_add 0 +crouch
@wait editor edit
@wait_ms 3000
tas_editor_save
@wait editor edit
tas_replayer_list
tas_editor_close
@wait_menu
tas_editor_open tas_test_ovw
@wait editor edit
tas_editor_text
tas_editor_close
@wait_menu
@log save_override_writable end
@flush
quit
"""


def run_writable(h, original):
	common = h.scenario_helper("recovery_copy")
	h.install_scripts({"tas_test_ovw.ltx": os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")})
	config_file = os.path.join(h.game_config_dir(), "tas_test_ovw.ltx")
	override = os.path.join(h.APPDATA, "tas_scripts", "tas_test_ovw.ltx")
	h.make_dirs(os.path.dirname(override))
	for path in (override, override + ".autosave", override + ".tmp", override + ".autosave.found"):
		if path not in h._added_files:
			h._added_files.append(path)
	with open(config_file, "rb") as f:
		before = hashlib.sha1(f.read()).hexdigest()
	h.install_test("save_override_writable", WRITABLE_TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
		"tas_editor_verify_on_save": "0",
	}, "save_override_writable")
	result = h.run_game(300)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	saved = result.lines("[tas_editor] saved ")
	copies = result.lines("[tas_editor] recovery copy written ")
	listed = [line for line in result.lines("[tas_replayer] script ") if " key=tas_test_ovw " in line]
	with open(config_file, "rb") as f:
		after = hashlib.sha1(f.read()).hexdigest()
	blocks = common.texts(result)
	node0 = common.node0(original.decode("latin-1").splitlines())
	ok = (not problem and len(saved) == 1 and saved[0].lower().endswith(override.lower())
		and len(copies) >= 1 and all(c.lower().endswith((override + ".autosave").lower()) for c in copies)
		and before == after and not os.path.exists(config_file + ".autosave") and not os.path.exists(config_file + ".tmp")
		and os.path.exists(override) and len(listed) == 1 and " overrides=1" in listed[0]
		and len(blocks) == 1 and blocks[0] == node0 + ["+crouch"])
	detail = "problem %r, saved %s, recovery copies %s, original kept %r, list %s, second session text %s (wanted %s)" % (
		problem, saved, copies, before == after, listed, blocks[0] if blocks else None, node0 + ["+crouch"])
	text = "writable config-folder script"
	first = (ok, "%s (%s; %s)" % (text, saved[0], listed[0]) if ok else "%s: %s" % (text, detail))
	# Task 15: the first save of a config-folder script removes the recovery copy at once (after the
	# library lists the override), not only the clean close: the line comes before the replayer's list.
	log = result.log_lines
	at_saved = [i for i, l in enumerate(log) if l.startswith("[tas_editor] saved ")]
	at_removed = [i for i, l in enumerate(log) if l == "[tas_editor] recovery copy removed"]
	at_list = [i for i, l in enumerate(log) if l.startswith("[tas_replayer] script ") and " key=tas_test_ovw " in l]
	text = "the first save of a config-folder script removes its recovery copy"
	ok = (not problem and len(at_saved) == 1 and bool(at_list) and any(i < at_list[0] for i in at_removed))
	return [first, (ok, text if ok else "%s: saved %s, removed %s, list %s" % (text, at_saved, at_removed, at_list[:1]))]


def run(h, options):
	source = os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")
	with open(source, "rb") as f:
		original = f.read()
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_scripts({"tas_test_ovr.ltx": source, "tas_test_ovb.ltx": source})
	# Fix round 1: a file at the override path of tas_test_ovb that the library does not take (not a
	# script): the session's save is refused and the file keeps its bytes.
	broken = os.path.join(h.APPDATA, "tas_scripts", "tas_test_ovb.ltx")
	h.make_dirs(os.path.dirname(broken))
	for path in (broken, broken + ".autosave", broken + ".tmp"):
		if path not in h._added_files:
			h._added_files.append(path)
	h.write_text(broken, BROKEN)
	config_file = os.path.join(h.game_config_dir(), "tas_test_ovr.ltx")
	override = os.path.join(h.APPDATA, "tas_scripts", "tas_test_ovr.ltx")
	h.make_dirs(os.path.dirname(override))
	for path in (override, override + ".autosave", override + ".tmp"):
		if path not in h._added_files:
			h._added_files.append(path)
	os.chmod(config_file, stat.S_IREAD)
	try:
		h.install_test("save_override", TEST)
		h.write_config({
			"tas_replayer": "1",
			"tas_replayer_level_scripts": "0",
			"tas_replayer_saveloaded_default": "1",
			"tas_lockstep": "0",
			"tas_strafebot": "0",
			"tas_editor_verify_on_save": "0",
		}, "save_override")
		result = h.run_game(300)
	finally:
		os.chmod(config_file, stat.S_IREAD | stat.S_IWRITE)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	saved = [line for line in result.lines("[tas_editor] saved ") if "tas_test_ovb" not in line]
	listed = [line for line in result.lines("[tas_replayer] script ") if " key=tas_test_ovr " in line]
	written = None
	if os.path.exists(override):
		with open(override, "rb") as f:
			written = f.read()
	with open(config_file, "rb") as f:
		kept = f.read()
	text = "override save"
	ok = (not problem and len(saved) == 1 and saved[0].lower().endswith(override.lower()) and written == original
		and kept == original and len(listed) == 1 and " overrides=1" in listed[0])
	detail = "problem %r, saved %s, override written %r, original kept %r, list %s" % (problem, saved, written == original, kept == original, listed)
	first = (ok, "%s (%s; %s)" % (text, saved[0], listed[0]) if ok else "%s: %s" % (text, detail))
	with open(broken, "rb") as f:
		broken_kept = f.read() == BROKEN.encode("latin-1")
	with open(os.path.join(h.game_config_dir(), "tas_test_ovb.ltx"), "rb") as f:
		ovb_kept = f.read() == original
	refused = [line for line in result.lines("[tas_editor]") if "tas_test_ovb" in line and "kept as it is" in line]
	text = "a file at the override path that is not a script refuses the session's save"
	ok = (not problem and len(refused) >= 1 and refused[0].lower().endswith(broken.lower()) and broken_kept and ovb_kept
		and not os.path.exists(broken + ".tmp"))
	broken_check = (ok, text if ok else "%s: problem %r, refusal %s, file kept %r, original kept %r" % (text, problem, refused, broken_kept, ovb_kept))
	return [first, broken_check] + run_writable(h, original)
