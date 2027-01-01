"""Quitting during a session gives back what the session borrowed (Task 8 of plan 1, spec 7.9,
amendment K11; additions item 4).

The configuration has tas_replayer 0, tas_lockstep 0, tas_strafebot 1, tas_strafebot_side 2,
tas_strafebot_kick_margin 0.004 and tas_strafebot_band_margin 0.001.
The test opens tools/tas_tests/scripts/tas_test_base.ltx from the menu (the session switches the
replayer and lockstep on), waits for Edit and quits from inside the session. The harness then reads
the configuration file the game wrote at its exit, <APPDATA>/tas_test.ltx (the engine's
"Config-file [...] saved successfully" line must be in the log, so the file is the game's and not
the harness's own): it must hold tas_replayer 0 (or off), tas_lockstep 0, tas_strafebot 1 (or on),
tas_strafebot_side 2 and both margins as configured.

A second variant (Task 9, additions item 3) opens tools/tas_tests/scripts/tas_test_stall.ltx with
tas_editor_stall_seconds 3 and quits at its stall horizon, while the program still runs: the
session must stop it and give everything back when the quit is typed, so the session is no longer
open when the level is destroyed (no "session ended: the level was unloaded" line).

Three more variants (fix round 1 of Task 10, ruling 6 of Task 9; spec A7) open
tools/tas_tests/scripts/tas_test_sbvals.ltx with tas_editor_stall_seconds 3, whose program sets
tas_strafebot 0, side 1, kick margin 0.009 and band margin 0.007 and then stalls, so that in Edit the
program still runs with the values changed (the console prints them: the script's values must be in
effect); one quits in Edit, one types "disconnect" in Edit and quits from the menu, one closes with
"tas_editor_close stay" and quits in the level. All four values must be the configured ones in each.
"""
import os
import re

NAME = "session_restore_on_quit"
ORDER = 82

TEST = """@log session_restore_on_quit begin
@timeout 240
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
@log session_restore_on_quit quit
@flush
quit
"""

WANTED = (
	("tas_replayer", ("0", "off")),
	("tas_lockstep", ("0",)),
	("tas_strafebot", ("1", "on")),
	("tas_strafebot_side", ("2",)),
)
# The margins are floats: compared by value.
WANTED_FLOATS = (
	("tas_strafebot_kick_margin", 0.004),
	("tas_strafebot_band_margin", 0.001),
)

SBVALS_QUIT_TEST = """@log session_restore_on_quit begin
@timeout 240
@wait_menu
tas_editor_stall_seconds 3
tas_editor_open tas_test_sbvals
@wait editor edit
tas_editor_seek 300
@wait editor edit
tas_editor_dump
tas_strafebot
tas_strafebot_side
tas_strafebot_kick_margin
tas_strafebot_band_margin
@log session_restore_on_quit quit
@flush
quit
"""

SBVALS_DISCONNECT_TEST = """@log session_restore_on_quit begin
@timeout 240
@wait_menu
tas_editor_stall_seconds 3
tas_editor_open tas_test_sbvals
@wait editor edit
tas_editor_seek 300
@wait editor edit
tas_editor_dump
tas_strafebot
tas_strafebot_side
tas_strafebot_kick_margin
tas_strafebot_band_margin
@log session_restore_on_quit quit
disconnect
@wait_menu
@flush
quit
"""

SBVALS_STAY_TEST = """@log session_restore_on_quit begin
@timeout 240
@wait_menu
tas_editor_stall_seconds 3
tas_editor_open tas_test_sbvals
@wait editor edit
tas_editor_seek 300
@wait editor edit
tas_editor_dump
tas_strafebot
tas_strafebot_side
tas_strafebot_kick_margin
tas_strafebot_band_margin
@log session_restore_on_quit quit
tas_editor_close stay
@wait editor idle
@wait_frames 10
@flush
quit
"""


STALL_TEST = """@log session_restore_on_quit begin
@timeout 240
@wait_menu
tas_editor_stall_seconds 3
tas_editor_open tas_test_stall
@wait editor edit
tas_editor_dump
@log session_restore_on_quit quit
@flush
quit
"""


def install_script(h, name):
	target = os.path.join(h.APPDATA, "tas_scripts", name + ".ltx")
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, h.read_text(os.path.join(h.TESTS_DIR, "scripts", name + ".ltx")))


def run(h, options):
	install_script(h, "tas_test_base")
	install_script(h, "tas_test_stall")
	install_script(h, "tas_test_sbvals")
	h.install_saves({"tas_test_base": "cnpptower"})
	checks = []
	for variant, test_text in ((" ", TEST), (" stall", STALL_TEST), (" strafebot quit", SBVALS_QUIT_TEST),
			(" strafebot disconnect", SBVALS_DISCONNECT_TEST), (" strafebot close stay", SBVALS_STAY_TEST)):
		checks.append(run_variant(h, variant.rstrip(), test_text))
	return checks


def run_variant(h, variant, test_text):
	"""One game start; variant " stall" quits while the program of a stall horizon still runs."""
	test = "session_restore_on_quit" + variant.strip().replace(" ", "_")
	h.install_test(test, test_text)
	h.write_config({
		"tas_replayer": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "1",
		"tas_strafebot_side": "2",
		"tas_strafebot_kick_margin": "0.004",
		"tas_strafebot_band_margin": "0.001",
	}, test)
	config = os.path.join(h.APPDATA, h.CONFIG_NAME)
	result = h.run_game()
	problems = []
	problem = h.run_problem(result)
	if problem:
		problems.append(problem)
	if not result.lines("[tas_test] session_restore_on_quit quit"):
		problems.append("the session never reached Edit")
	if variant in (" stall", " strafebot quit", " strafebot disconnect", " strafebot close stay") and not any("horizon=stall" in line for line in result.lines("[tas_editor] path ")):
		problems.append("the session did not stop at a stall horizon")
	if any("session ended: the level was unloaded" in line for line in result.lines("[tas_editor]")):
		problems.append("the session was still open when the level was destroyed")
	if not any("saved successfully" in line and h.CONFIG_NAME in line for line in result.log_lines):
		problems.append("no 'Config-file ... saved successfully' line: the game did not write the configuration")
	values = {}
	if os.path.isfile(config):
		for line in h.read_text(config).splitlines():
			parts = line.split()
			if len(parts) >= 2:
				values[parts[0]] = parts[1]
	for key, accepted in WANTED:
		if values.get(key) not in accepted:
			problems.append("%s is %r, wanted %s" % (key, values.get(key), " or ".join(accepted)))
	if variant.startswith(" strafebot"):
		shown = {}
		for line in result.log_lines:
			if line.startswith("[tas_test] session_restore_on_quit quit"):
				break
			parts = line.split()
			if len(parts) == 3 and parts[0] == "-" and parts[1].startswith("tas_strafebot"):
				shown[parts[1]] = parts[2]
		in_effect = shown.get("tas_strafebot") in ("0", "off") and shown.get("tas_strafebot_side") == "1"
		try:
			in_effect = (in_effect and abs(float(shown.get("tas_strafebot_kick_margin")) - 0.009) < 1e-6
				and abs(float(shown.get("tas_strafebot_band_margin")) - 0.007) < 1e-6)
		except (TypeError, ValueError):
			in_effect = False
		if not in_effect:
			problems.append("the script's values were not in effect in Edit: %s" % shown)
	for key, wanted in WANTED_FLOATS:
		try:
			ok = abs(float(values.get(key)) - wanted) < 1e-6
		except (TypeError, ValueError):
			ok = False
		if not ok:
			problems.append("%s is %r, wanted %g" % (key, values.get(key), wanted))
	text = "session_restore_on_quit" + variant
	return (not problems, text if not problems else "%s: %s" % (text, "; ".join(problems)))
