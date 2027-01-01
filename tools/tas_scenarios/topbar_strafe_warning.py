"""The strafebot warning of the tick length (Task 11 of plan 3, spec 11.5).

A strafed script (tas_test_prs: tas_strafebot 1 at its start, a short walk; a default script on
tas_test_base, the harness's copy of cnpptower) is opened in the editor twice, once with
tas_lockstep 2 and once with tas_lockstep 1. "tas_editor_dump" prints every warning of the model as
"[tas_editor] warning: <text>": with tick length 2 it holds "tick length 2: the strafebot is exact
only at tick length 1", with tick length 1 no such line. The session is closed as soon as the dump
is written.
"""
import os

NAME = "topbar_strafe_warning"
ORDER = 81

SCRIPT = ("[script_stats]\r\nscript_type = default\r\nsave_name = tas_test_base\r\n\r\n"
	"[script_event]\r\ntas_strafebot 1\r\n+forward\r\nwaitPH(10)\r\n-forward\r\n")

TEST = """@log topbar_strafe_warning begin
@timeout 180
@wait_menu
tas_editor_open tas_test_prs
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log topbar_strafe_warning end
@flush
quit
"""

WARNING = "[tas_editor] warning: tick length 2: the strafebot is exact only at tick length 1"


def run(h, options):
	target = os.path.join(h.APPDATA, "tas_scripts", "tas_test_prs.ltx")
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, SCRIPT)
	h.install_saves({"tas_test_base": "cnpptower"})
	checks = []
	for lockstep in ("2", "1"):
		name = "topbar_strafe_warning_l%s" % lockstep
		h.install_test(name, TEST)
		h.write_config({"tas_replayer": "1", "tas_replayer_level_scripts": "0", "tas_replayer_saveloaded_default": "0",
			"tas_lockstep": lockstep, "tas_strafebot": "0"}, name)
		result = h.run_game(180)
		warnings = result.lines("[tas_editor] warning: ")
		for line in warnings + result.lines("[tas_editor] state="):
			h.note("lockstep %s: %s" % (lockstep, line))
		problem = h.run_problem(result)
		dumped = bool(result.lines("[tas_editor] state="))
		if problem or not dumped:
			checks.append((False, "tas_lockstep %s: %s" % (lockstep, problem or "no dump")))
			continue
		strafe = [l for l in warnings if "the strafebot is exact only at tick length 1" in l]
		if lockstep == "2":
			ok = strafe == [WARNING]
			checks.append((ok, "a strafed script at tick length 2 warns" + ("" if ok else ": %s" % (warnings or "no warning line"))))
		else:
			ok = not strafe
			checks.append((ok, "a strafed script at tick length 1 does not warn" + ("" if ok else ": %s" % strafe)))
	return checks
