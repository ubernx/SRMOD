"""An opened and saved script keeps its bytes; a script that opens read-only refuses edits (Task 10 of
plan 2, spec 9.5, 9.6).

Three corpus-style projects in the private application-data script root, each with save_name
tas_test_base (the harness's copy of cnpptower): rt_a in the user's style with a trailing ';' after
every token, rt_b with mixed line endings and comment lines, rt_c with comments, an annotation and an
[editor] section. One game start (tas_editor_verify_on_save 0): each is opened, saved with
"tas_editor_save" without an edit and closed. Then rt_ro, a script with a 0x1A byte at its end (the
replayer stops reading there; the document cannot write it back safely, so it opens read-only):
open, dump, "tas_editor_item_add 0 +crouch", close.

The harness compares the file bytes before and after the save: equal, except for an added save_name
line where it was missing (no project here lacks one: a script without save_name does not open).
Checks: "unedited save keeps the bytes" (per file, and a "saved" line each), "read-only script
refuses edits" (read_only=1 in the dump and an error line naming the read-only document).
"""
import os

NAME = "open_roundtrip"
ORDER = 91

FILES = {
	"tas_test_rt_a": (b"; open_roundtrip: user style, a trailing ';' after every token.\r\n"
		b"[script_stats]\r\nscript_type = default\r\nsave_name = tas_test_base\r\n\r\n[script_event]\r\n"
		b"+autosprint;+forward;\r\nwaitPH(5);\r\n-forward;\r\nwaitPH(20);\r\n-autosprint;\r\n"),
	"tas_test_rt_b": (b"; open_roundtrip: mixed line endings\n[script_stats]\r\nscript_type = default\n"
		b"save_name = tas_test_base\r\n\n[script_event]\n; a comment line\r\n+forward\nwaitPH(10)\r\n"
		b";  another comment\n-forward\r\nwaitPH(3)"),
	"tas_test_rt_c": (b"[script_stats]\r\nscript_type = default\r\nsave_name = tas_test_base   // the attached save\r\n\r\n"
		b"[script_event]\r\n; comment before the first token\r\n+forward ; waitPH(10)\r\n;@ label=\"stop\"\r\n"
		b"waitPH(10); -forward\r\n\r\n[editor]\r\nversion = 1\r\ncamera_1 = 310.5,22.0,-140.0,-0.62,-0.41\r\n"),
	"tas_test_rt_ro": (b"[script_stats]\r\nscript_type = default\r\nsave_name = tas_test_base\r\n\r\n[script_event]\r\n"
		b"+forward\r\nwaitPH(10)\r\n-forward\r\n\x1a"),
}

ROUNDTRIP = ("tas_test_rt_a", "tas_test_rt_b", "tas_test_rt_c")


def target(h, key):
	return os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")


def install(h, key, data):
	path = target(h, key)
	h.make_dirs(os.path.dirname(path))
	for extra in (path, path + ".autosave", path + ".tmp"):
		if extra not in h._added_files:
			h._added_files.append(extra)
	with open(path, "wb") as f:
		f.write(data)


def test_text():
	lines = ["@log open_roundtrip begin", "@timeout 420", "@wait_menu"]
	for key in ROUNDTRIP:
		lines += ["tas_editor_open " + key, "@wait editor edit", "tas_editor_save", "@wait editor edit", "tas_editor_close", "@wait_menu"]
	lines += ["tas_editor_open tas_test_rt_ro", "@wait editor edit", "tas_editor_dump", "tas_editor_item_add 0 +crouch",
		"tas_editor_close", "@wait_menu", "@log open_roundtrip end", "@flush", "quit"]
	return "\n".join(lines) + "\n"


def run(h, options):
	h.install_saves({"tas_test_base": "cnpptower"})
	for key, data in FILES.items():
		install(h, key, data)
	h.install_test("open_roundtrip", test_text())
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
		"tas_editor_verify_on_save": "0",
	}, "open_roundtrip")
	result = h.run_game(480)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)

	checks = []
	saved = result.lines("[tas_editor] saved ")
	for key in ROUNDTRIP:
		text = "unedited save keeps the bytes: %s" % key
		with open(target(h, key), "rb") as f:
			after = f.read()
		said = [line for line in saved if line.lower().endswith("\\" + key + ".ltx")]
		ok = not problem and after == FILES[key] and len(said) == 1
		checks.append((ok, "%s (%d bytes)" % (text, len(after)) if ok else "%s: problem %r, equal %r, saved lines %s"
			% (text, problem, after == FILES[key], said)))

	text = "read-only script refuses edits"
	dumps = [line for line in result.lines("[tas_editor] state=") if "script=tas_test_rt_ro " in line]
	refused = [line for line in result.lines("[tas_editor] error: ") if "read-only" in line]
	ok = not problem and len(dumps) == 1 and " read_only=1 " in dumps[0] + " " and len(refused) == 1
	checks.append((ok, "%s (%s; %s)" % (text, dumps[0], refused[0]) if ok else "%s: problem %r, dumps %s, refusals %s"
		% (text, problem, dumps, refused)))
	return checks
