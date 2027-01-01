"""A session or a job that takes the game from a running program gives back the user's strafebot
values, not the program's (fix round 2 of Task 5 of plan 3; spec 7.9, K11, A7).

The configuration has tas_strafebot 1, tas_strafebot_side 2, tas_strafebot_kick_margin 0.004 and
tas_strafebot_band_margin 0.001. A game is loaded (tas_test_base, the harness's copy of cnpptower)
and tools/tas_tests/scripts/tas_test_sbvals.ltx is started with "tas_replayer_run": the program sets
tas_strafebot 0, side 1, kick margin 0.009 and band margin 0.007, walks forward and then waits for a
zone it never reaches, so it still runs with the values changed (the console prints them: the
script's values must be in effect). Then, while it runs:

- variant "session": "tas_editor_open tas_test_base", Edit, "tas_editor_close", the main menu;
- variant "job": "tas_editor_new tasjobpv default - current" and, in the same frame, "tas_editor_dev
  changer <name>", which fails the job at once (TasEdSessionLevelChange), so the job ends without
  waiting for the actor.

After the session or the job has ended the console prints the four values: they must be the
configured ones. A session that noted the values before it stopped the program kept the program's
values and applied them at every boot and at the give-back.
"""
import os

NAME = "session_program_values"
ORDER = 90

CONFIG = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "0",
	"tas_replayer_saveloaded_default": "0",
	"tas_lockstep": "0",
	"tas_strafebot": "1",
	"tas_strafebot_side": "2",
	"tas_strafebot_kick_margin": "0.004",
	"tas_strafebot_band_margin": "0.001",
}

PRINT = ["tas_strafebot", "tas_strafebot_side", "tas_strafebot_kick_margin", "tas_strafebot_band_margin"]

START = ["@timeout 300", "@wait_menu",
	"start server(tas_test_base/single/alife/load) client(localhost)", "@wait_level",
	"tas_replayer_run tas_test_sbvals", "@wait_frames 60", "@log session_program_values running"] + PRINT

SESSION = ["tas_editor_open tas_test_base", "@wait editor edit", "tas_editor_close", "@wait_menu"]
JOB = ["tas_editor_new tasjobpv default - current", "tas_editor_dev changer exit_to_garbage_01",
	"@wait editor job_done", "tas_editor_job", "@wait_frames 10"]

PROGRAM_VALUES = {"tas_strafebot": ("0", "off"), "tas_strafebot_side": ("1",),
	"tas_strafebot_kick_margin": 0.009, "tas_strafebot_band_margin": 0.007}
USER_VALUES = {"tas_strafebot": ("1", "on"), "tas_strafebot_side": ("2",),
	"tas_strafebot_kick_margin": 0.004, "tas_strafebot_band_margin": 0.001}


def install_script(h, name):
	target = os.path.join(h.APPDATA, "tas_scripts", name + ".ltx")
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, h.read_text(os.path.join(h.TESTS_DIR, "scripts", name + ".ltx")))


def shown_after(lines, marker):
	"""The values the console printed ("- <name> <value>") after the marker line, up to the next marker."""
	shown = {}
	inside = False
	for line in lines:
		if line.startswith("[tas_test] session_program_values "):
			inside = line.startswith(marker)
			continue
		parts = line.split()
		if inside and len(parts) == 3 and parts[0] == "-" and parts[1] in PRINT:
			shown[parts[1]] = parts[2]
	return shown


def values_are(shown, wanted):
	for key, value in wanted.items():
		if isinstance(value, float):
			try:
				if abs(float(shown.get(key)) - value) > 1e-6:
					return False
			except (TypeError, ValueError):
				return False
		elif shown.get(key) not in value:
			return False
	return True


def run(h, options):
	install_script(h, "tas_test_base")
	install_script(h, "tas_test_sbvals")
	h.install_saves({"tas_test_base": "cnpptower"})
	# The replayer's default script outside the editor is main.ltx of the game's configuration when
	# there is one: it would autostart instead of the test script. cleanup() puts it back.
	h.move_config_file_aside("main.ltx")
	project = [os.path.join(h.APPDATA, "tas_scripts", "tasjobpv.ltx"), os.path.join(h.saves_dir(), "tas_tasjobpv.sav")]
	for path in project:
		if path not in h._added_files:
			h._added_files.append(path)
	checks = []
	for variant, lines in (("session", SESSION), ("job", JOB)):
		test = "session_program_values_" + variant
		text = ["@log session_program_values begin"] + START + lines + ["@log session_program_values after"] + PRINT \
			+ ["@log session_program_values end", "@flush", "quit", ""]
		h.install_test(test, "\n".join(text))
		h.write_config(CONFIG, test)
		result = h.run_game(timeout_s=360)
		for line in result.lines("[tas_editor]"):
			if "job" in line or "open" in line or "close" in line or line.startswith("[tas_editor] error"):
				h.note("%s: %s" % (variant, line))
		problems = []
		problem = h.run_problem(result)
		if problem:
			problems.append(problem)
		running = shown_after(result.log_lines, "[tas_test] session_program_values running")
		if not values_are(running, PROGRAM_VALUES):
			problems.append("the script's values were not in effect while it ran: %s" % running)
		if variant == "session" and not result.lines("[tas_editor] open tas_test_base "):
			problems.append("the session did not open")
		if variant == "job" and not any("failed: the actor touched the level changer" in line for line in result.lines("[tas_editor] job status: ")):
			problems.append("the job did not end as planned: %s" % "; ".join(result.lines("[tas_editor] job status: ")))
		after = shown_after(result.log_lines, "[tas_test] session_program_values after")
		if not values_are(after, USER_VALUES):
			problems.append("after the %s the values are %s, wanted 1, 2, 0.004, 0.001" % (variant, after))
		label = "session_program_values %s gives back the user's strafebot values" % variant
		checks.append((not problems, label if not problems else "%s: %s" % (label, "; ".join(problems))))
	return checks
