"""Export script: the console command tas_editor_export (the editor's "Export script" feature).

The project is session_basic's tas_test_base on the Cordon save tas_srm_escape, installed with an [editor] section that
holds non-empty verified_hash, verified_finish and verified_save values. One game start, early start mode 0: open the
project; one edit ("tas_editor_node_del 1", the document is dirty); "tas_editor_export Harness_Export"
(writes); the same again (refused: exists already); "tas_editor_export Harness_Export OVER" (writes
over the file); "tas_editor_export bad/name" (refused); "tas_editor_close discard".

Checks: <APPDATA>/tas_exports lists exactly "Harness_Export.ltx" (the case of the name kept); the export has the same
verified_* keys as the project and every one of them is empty; it carries the edit (differs from the project file,
fewer lines); the project's own file is byte-identical to before and still holds its non-empty verified_* values;
the log has the "exported" lines (second one "over the file that was there") and the two refusals;
no "saved" line for the project.
"""
import importlib.util
import os
import re

_spec = importlib.util.spec_from_file_location("tas_scenario_session_basic_helpers_ex", os.path.join(os.path.dirname(os.path.abspath(__file__)), "session_basic.py"))
session_basic = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(session_basic)

NAME = "export_script"
ORDER = 226

VERIFIED = (
	"\r\n\r\n[editor]\r\nverified_hash = 893298EB\r\nverified_ticks = 723\r\nverified_finish = 522\r\n"
	"verified_env = 1 0 0.003 0.002\r\nverified_save = 5A3C91E7\r\n"
)
VERIFIED_LINE = re.compile(r"^\s*(verified_\w*)\s*=\s*(.*?)\s*$")


def verified_values(text):
	"""The verified_* keys of a script text, as {key: value}."""
	found = {}
	for line in text.splitlines():
		m = VERIFIED_LINE.match(line)
		if m:
			found[m.group(1)] = m.group(2)
	return found

TEST = """@log export_script begin
@timeout 200
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_node_del 1
@wait editor edit
tas_editor_export Harness_Export
@wait_frames 3
@log export_script second
tas_editor_export Harness_Export
@wait_frames 3
@log export_script over
tas_editor_export Harness_Export OVER
@wait_frames 3
@log export_script bad
tas_editor_export bad/name
@wait_frames 3
@log export_script close
tas_editor_close discard
@wait_menu
@flush
quit
"""


def run(h, options):
	source = os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")
	session_basic.install_appdata_script(h, "tas_test_base.ltx", source)
	# The installed copy carries a verification (the keys the editor's StoreVerification writes), so that the checks below
	# can fail if the project's file is touched or the export keeps a verified_ value.
	target = os.path.join(h.APPDATA, "tas_scripts", "tas_test_base.ltx")
	base_text = h.read_text(source).rstrip("\r\n")
	h.write_text(target, base_text + VERIFIED)
	h.install_saves({"tas_test_base": "tas_srm_escape"})
	script_path = os.path.join(h.APPDATA, "tas_scripts", "tas_test_base.ltx")
	exports_dir = os.path.join(h.APPDATA, "tas_exports")
	export_path = os.path.join(exports_dir, "Harness_Export.ltx")
	if os.path.isdir(exports_dir):
		for stale in os.listdir(exports_dir):
			if stale.lower() == "harness_export.ltx":
				h.remove_file(os.path.join(exports_dir, stale))
	if export_path not in h._added_files:
		h._added_files.append(export_path)
	h.remove_file(script_path + ".autosave")
	before = open(script_path, "rb").read()
	h.install_test("export_script", TEST)
	h.write_config(session_basic.overrides("0"), "export_script")
	result = h.run_game()
	checks = []
	problem = h.run_problem(result)
	if problem:
		checks.append((False, "export_script run: %s" % problem))
	text = result.log_text
	for line in text.splitlines():
		if "[tas_editor]" in line and any(w in line for w in ("export", "saved", "error")):
			h.note(line.strip())

	listed = os.listdir(exports_dir) if os.path.isdir(exports_dir) else []
	exists = os.path.isfile(export_path) and "Harness_Export.ltx" in listed
	checks.append((listed == ["Harness_Export.ltx"] and exists, "tas_exports lists exactly Harness_Export.ltx" + ("" if listed == ["Harness_Export.ltx"] else ": %s" % listed)))
	exported = open(export_path, "rb").read().decode("utf-8", "replace") if exists else ""
	project = before.decode("utf-8", "replace")
	project_keys = verified_values(project)
	export_keys = verified_values(exported)
	full = [k for k, v in project_keys.items() if not v]
	ok = exists and not full and "verified_hash" in project_keys and "verified_finish" in project_keys and "verified_save" in project_keys
	checks.append((ok, "the installed project holds non-empty verified_hash, verified_finish, verified_save" + ("" if ok else ": %s" % project_keys)))
	filled = {k: v for k, v in export_keys.items() if v}
	ok = exists and set(export_keys) == set(project_keys) and not filled
	checks.append((ok, "the export has the same verified_* keys, all empty" + ("" if ok else ": export %s, project %s" % (export_keys, sorted(project_keys)))))
	count = lambda t: len(t.splitlines())
	ok = exists and exported != project and count(exported) < count(project)
	checks.append((ok, "the export carries the edit (differs from the project file, fewer lines: %d vs %d)" % (count(exported), count(project))))
	after = open(script_path, "rb").read() if os.path.isfile(script_path) else None
	h.remove_file(script_path + ".autosave")
	checks.append((after == before, "the project's own file is byte-identical to before the run"))
	after_keys = verified_values(after.decode("utf-8", "replace")) if after else {}
	ok = after_keys == project_keys and all(after_keys.values())
	checks.append((ok, "the project's own file still holds its non-empty verified_* values" + ("" if ok else ": %s" % after_keys)))

	lines = text.splitlines()
	exp = [l for l in lines if "exported" in l and "[tas_editor]" in l]
	over = [l for l in exp if "over the file that was there" in l]
	refused_exists = [l for l in lines if "[tas_editor] error:" in l and "exists already" in l]
	refused_name = [l for l in lines if "[tas_editor] error:" in l and "bad/name" not in l and ("A-Z" in l or "characters" in l)]
	ok = len(exp) == 2 and len(over) == 1 and len(refused_exists) == 1 and len(refused_name) >= 1
	checks.append((ok, "log: 2 exported lines (1 over), refusal exists-already, refusal bad name" + ("" if ok else ": exported %s, over %s, exists %s, name %s" % (exp, over, refused_exists, refused_name))))
	saved = [l for l in lines if "[tas_editor] saved " in l]
	checks.append((not saved, "no saved line for the project" + ("" if not saved else ": %s" % saved)))
	return checks
