"""The settings of the editor's settings page (Task 11 of plan 3, spec 11.1, 11.4, X4).

The project tas_test_prset (a short default script on tas_test_base, the harness's copy of
cnpptower) is opened with tas_editor_grid_step 0.25 in the configuration. "tas_editor_dump" prints
one line "[tas_editor] setting <id>=<choice text>" per setting of the model:
- first: grid_step=0.25 m, angle_step=5 degrees, verify_on_save=on, verify_pace=real time (its default,
  fix round 3 of plan 1 Task 12);
- then "tas_editor_grid_step 0.3" is refused with the list of values and changes nothing,
  "tas_editor_angle_step 15" and "tas_editor_verify_on_save 0" change what the model reports:
  grid_step=0.25 m, angle_step=15 degrees, verify_on_save=off, verify_pace=real time.
The session is closed as soon as the second dump is written.
"""
import os
import re

NAME = "editor_settings"
ORDER = 82

SCRIPT = ("[script_stats]\r\nscript_type = default\r\nsave_name = tas_test_base\r\n\r\n"
	"[script_event]\r\n+forward\r\nwaitPH(10)\r\n-forward\r\n")

TEST = """@log editor_settings begin
@timeout 180
@wait_menu
tas_editor_open tas_test_prset
@wait editor edit
@log editor_settings first
tas_editor_dump
tas_editor_grid_step 0.3
tas_editor_angle_step 15
tas_editor_verify_on_save 0
@log editor_settings second
tas_editor_dump
tas_editor_close
@wait_menu
@log editor_settings end
@flush
quit
"""

SETTING = re.compile(r"^\[tas_editor\] setting (\w+)=(.*)$")


def settings(lines):
	"""The settings of the dump after a mark, as {id: choice text}; the degree sign is dropped."""
	out = {}
	for line in lines:
		m = SETTING.match(line.strip())
		if m:
			out[m.group(1)] = re.sub(r"[^\x20-\x7e]", "", m.group(2))
	return out


def run(h, options):
	target = os.path.join(h.APPDATA, "tas_scripts", "tas_test_prset.ltx")
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, SCRIPT)
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test(NAME, TEST)
	h.write_config({"tas_replayer": "1", "tas_replayer_level_scripts": "0", "tas_replayer_saveloaded_default": "0",
		"tas_lockstep": "0", "tas_strafebot": "0", "tas_editor_grid_step": "0.25", "tas_editor_angle_step": "5",
		"tas_editor_verify_on_save": "1"}, NAME)
	result = h.run_game(180)
	for line in result.lines("[tas_editor] setting ") + result.lines("[tas_editor] error"):
		h.note(line)
	problem = h.run_problem(result)
	checks = []
	if problem:
		return [(False, "editor_settings run: %s" % problem)]
	lines = result.log_lines
	marks = [i for i, l in enumerate(lines) if l.strip().startswith("[tas_test] editor_settings ")]
	def section(name):
		start = next((i for i, l in enumerate(lines) if l.strip() == "[tas_test] editor_settings %s" % name), None)
		if start is None:
			return []
		end = next((i for i in marks if i > start), len(lines))
		return lines[start:end]
	first, second = settings(section("first")), settings(section("second"))
	want = {"grid_step": "0.25 m", "angle_step": "5", "verify_on_save": "on", "verify_pace": "real time"}
	checks.append((first == want, "the model reports the console values" + ("" if first == want else ": %s, wanted %s" % (first, want))))
	want = {"grid_step": "0.25 m", "angle_step": "15", "verify_on_save": "off", "verify_pace": "real time"}
	checks.append((second == want, "a console value changes what the model reports" + ("" if second == want else ": %s, wanted %s" % (second, want))))
	refused = [l for l in result.lines("[tas_editor] error:") if "tas_editor_grid_step" in l]
	ok = len(refused) == 1 and "0.1, 0.25, 0.5, 1" in refused[0]
	checks.append((ok, "a wrong value is refused with the list" + ("" if ok else ": %s" % refused)))
	others = [l for l in result.lines("[tas_editor] error") if "tas_editor_grid_step" not in l]
	checks.append((not others, "no other error line" + ("" if not others else ": %s" % others)))
	return checks
