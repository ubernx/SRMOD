"""Two active level scripts with the same start in the browser (Task 6 of plan 3, Review Focus 3).

tas_test_bar_a and tas_test_bar_b (the projects of live_run's Bar part: the same start zone on
l05_bar, both active, save tas_test_bar, a copy of tasdev_bar_south) in the private
application-data script root. In the browser: both rows are "ready, active"; tas_test_bar_a offers
"Make active" and its info names tas_test_bar_b ("also starts with it: tas_test_bar_b", spec 7.7), both
rows carry the mark " +1"; Enter opens it anyway, and before any run the top bar's warnings
name tas_test_bar_b ("warning: also autostarts: tas_test_bar_b"); "tas_editor_verify" says
VERIFIED_ALONE; back in the browser "Make active" switches tas_test_bar_b off; the row of
tas_test_bar_b is "ready" without "active", the button of tas_test_bar_a reads "Open"; opened and
verified again it says VERIFIED.

Task 13: the Bar fixture (bar_fixture: the user's barlift.ltx, bytes unchanged, its save tas_barstrafed
copied under its own name), installed in the game copy's config folder as tas_test_cfg_bar.ltx, starts where
these scripts start and is active, so each row carries one more script (" +2") and the info names it; Make
active switches it off through an override copy (tas_scripts/tas_test_cfg_bar.ltx of the application data,
with autostart = off), the installed config file stays byte for byte. A second game start loads the save with
the level scripts on: only tas_test_bar_a is matched, tas_test_cfg_bar is not.

Before anything is installed, h.hide_level_scripts("l05_bar") switches the foreign active level scripts of
the config folder off by overrides; an active foreign level script of l05_bar already in the private script
root (which Make active would write) is the FAIL "foreign scripts at the Bar start" (RF-M8), and nothing runs.
"""
import hashlib
import os
import re

NAME = "browser_activate"
ORDER = 161

BUTTON = re.compile(r"^\[tas_editor\] browser button primary caption=(.*) enabled=(\d)$")
VERIFY = re.compile(r"^\[tas_editor\] verify=(\S+) ")
CFG_BAR = "tas_test_cfg_bar"		# the name of the old Bar script installed in the config folder

HEADER = """[script_stats]
script_type = level
level_name = l05_bar
start_zone = zone(327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0)
save_name = tas_test_bar
"""
BAR_A = ("; browser_activate (tools/tas_scenarios/browser_activate.py): the project.\n" + HEADER
	+ "\n[script_event]\nyaw(-44);pitch(25);+forward;\nwaitPH(30);\n-forward\nwaitPH(10)\n")
BAR_B = ("; browser_activate (tools/tas_scenarios/browser_activate.py): another active level script with the same start.\n"
	+ HEADER + "\n[script_event]\nwaitPH(10)\n")

REPLAY = """@log browser_activate_replay begin
@timeout 300
@wait_menu
tas_replayer 1
start server(tas_test_bar/single/alife/load) client(localhost)
@wait_level
@wait_frames 120
@log browser_activate_replay end
@flush
quit
"""

TEST = """@log browser_activate begin
@timeout 400
@wait_menu
tas_editor
@wait browser list
tas_editor_browser select tas_test_bar_a
@log browser_activate before
tas_editor_browser dump
tas_editor_browser key enter
@wait editor edit
@log browser_activate opened
tas_editor_dump
tas_editor_verify
@wait editor edit
@log browser_activate alone
tas_editor_dump
tas_editor_close
@wait browser list
tas_editor_browser select tas_test_bar_a
@wait_ms 600
tas_editor_browser button primary
@log browser_activate after
tas_editor_browser dump
tas_editor_browser select tas_test_bar_b
@log browser_activate other
tas_editor_browser dump
tas_editor_browser select tas_test_bar_a
tas_editor_browser key enter
@wait editor edit
tas_editor_verify
@wait editor edit
@log browser_activate verified
tas_editor_dump
tas_editor_close
@wait browser list
tas_editor_browser key esc
@wait browser closed
@wait_menu
@log browser_activate end
@flush
quit
"""


def view(c, lines):
	rows = {r[0]: r[2] for r in c.rows(lines)}
	button = [m.group(1) for m in (BUTTON.match(l) for l in lines) if m]
	info = [l for l in lines if l.startswith("[tas_editor] browser info 3 ")]
	verify = [m.group(1) for m in (VERIFY.match(l) for l in lines) if m]
	return rows, button, info, verify


def run(h, options):
	c = h.scenario_helper("browser_common")
	# Make active writes every other active script of the start: a script of the user's there would be written.
	# The config folder's are switched off by overrides; one in the private script root is returned.
	foreign = h.hide_level_scripts("l05_bar")
	if foreign:
		return [(False, "browser_activate: foreign scripts at the Bar start, not run (Make active would switch them off by "
			"writing them or an override copy): %s" % ", ".join(foreign))]
	# The Bar fixture as a level script of the config folder, tas_test_cfg_bar.ltx, starts where these
	# scripts start (as in project_status). Make active switches it off through an override copy of it,
	# which the harness removes; the installed file itself must not change.
	bar_fixture = h.scenario_helper("bar_fixture")
	fixture_dir = os.path.join(h.OUT_DIR, "bar_fixture")
	os.makedirs(fixture_dir, exist_ok=True)
	fixture = os.path.join(fixture_dir, CFG_BAR + ".ltx")
	h.write_text(fixture, bar_fixture.text())
	h.install_scripts({CFG_BAR + ".ltx": fixture})
	bar_fixture.install_save(h)
	bar_file = os.path.join(h.game_config_dir(), CFG_BAR + ".ltx")
	with open(bar_file, "rb") as f:
		bar_before = hashlib.sha1(f.read()).hexdigest()
	bar_override = os.path.join(h.APPDATA, "tas_scripts", CFG_BAR + ".ltx")
	h.make_dirs(os.path.dirname(bar_override))
	for path in (bar_override, bar_override + ".tas_editor_tmp", bar_override + ".autosave"):
		if path not in h._added_files:
			h._added_files.append(path)
	c.install_appdata_script(h, "tas_test_bar_a.ltx", BAR_A)
	c.install_appdata_script(h, "tas_test_bar_b.ltx", BAR_B)
	h.install_saves({"tas_test_bar": "tasdev_bar_south"})
	h.install_test(NAME, TEST)
	h.write_config({"tas_replayer": "1", "tas_replayer_level_scripts": "1", "tas_replayer_saveloaded_default": "0",
		"tas_replayer_level_scripts_early": "1", "tas_lockstep": "0", "tas_strafebot": "0"}, NAME)
	result = h.run_game(420)
	for line in result.lines("[tas_editor] browser") + result.lines("[tas_editor] verify=") + result.lines("[tas_editor] error"):
		h.note(line)
	problem = h.run_problem(result)
	checks = []
	rows, button, info, _ = view(c, c.section(result.log_lines, "browser_activate before"))
	text = "the browser shows both as active"
	ok = (not problem and rows.get("tas_test_bar_a", "").startswith("ready, active") and rows.get("tas_test_bar_b", "").startswith("ready, active")
		and button == ["Make active"] and info and "tas_test_bar_b" in info[0])
	checks.append((ok, "%s (%s; %s)" % (text, button, info[:1]) if ok else "%s: %s" % (text, problem or (rows, button, info))))
	# Spec 7.7: the selected project's info names the other script that starts with it, and the row
	# of each of the two carries the mark of one more script.
	text = "the browser names the other script that starts with it"
	ok = (not problem and rows.get("tas_test_bar_a") == "ready, active +2" and rows.get("tas_test_bar_b") == "ready, active +2"
		and len(info) == 1 and info[0].startswith("[tas_editor] browser info 3 Active; also starts with it: ")
		and sorted(info[0].split(": ", 1)[1].split(", ")) == sorted([CFG_BAR, "tas_test_bar_b"]))      # R3 of play test 3: a comma and a space between the names
	checks.append((ok, "%s (%s; %s)" % (text, rows, info[:1]) if ok else "%s: %s" % (text, problem or (rows, info))))
	# Spec 7.7: the top bar warns for the open project as soon as it is open, before any run.
	opened = c.section(result.log_lines, "browser_activate opened")
	warned = [l for l in opened if l.startswith("[tas_editor] warning: also autostarts: ")]
	text = "the open project warns of the other script before any run"
	ok = not problem and len(warned) == 1 and set(warned[0].split(": ", 2)[2].split()) == {"tas_test_bar_b", CFG_BAR}
	checks.append((ok, "%s (%s)" % (text, warned) if ok else "%s: %s" % (text, problem or warned or opened[-5:])))
	_, _, _, verify = view(c, c.section(result.log_lines, "browser_activate alone"))
	text = "VERIFIED (alone) before make active"
	ok = not problem and verify == ["VERIFIED_ALONE"]
	checks.append((ok, text if ok else "%s: %s" % (text, problem or verify)))
	rows, button, info, _ = view(c, c.section(result.log_lines, "browser_activate after"))
	text = "make active switches the other off"
	ok = (not problem and rows.get("tas_test_bar_a") == "ready, active" and rows.get("tas_test_bar_b") == "ready"
		and ", active" not in rows.get(CFG_BAR, "") and button == ["Open"] and bool(result.lines("[tas_editor] browser activated tas_test_bar_a")))
	checks.append((ok, "%s (%s)" % (text, rows) if ok else "%s: %s" % (text, problem or (rows, button))))
	# Task 15 (P23): the level script left off says what is true: Make active would switch the active one off.
	_, _, info, _ = view(c, c.section(result.log_lines, "browser_activate other"))
	text = "the inactive level script says that Make active switches the other off"
	# R3 of play test 3: the line is longer than the frame, so it ends with the ellipsis; its beginning, the name, stays.
	ok = not problem and len(info) == 1 and info[0].startswith("[tas_editor] browser info 3 Not active; from its start now start: tas_test_bar_a, which") and info[0].endswith("..")
	checks.append((ok, text if ok else "%s: %s" % (text, problem or info)))
	_, _, _, verify = view(c, c.section(result.log_lines, "browser_activate verified"))
	text = "VERIFIED after make active"
	ok = not problem and verify == ["VERIFIED"]
	checks.append((ok, text if ok else "%s: %s" % (text, problem or verify)))
	# Task 13: tas_test_cfg_bar.ltx of the config folder was switched off through its override copy, not written.
	with open(bar_file, "rb") as f:
		bar_after = hashlib.sha1(f.read()).hexdigest()
	override_text = ""
	if os.path.exists(bar_override):
		with open(bar_override, "rb") as f:
			override_text = f.read().decode("latin-1")
	text = "make active leaves the config file as it is and switches it off in its override"
	ok = (not problem and bar_after == bar_before and bool(re.search(r"autostart\s*=\s*off", override_text))
		and bool(result.lines("[tas_editor] autostart off for " + CFG_BAR)))
	checks.append((ok, text if ok else "%s: %s" % (text, problem or ("config file unchanged %s" % (bar_after == bar_before), override_text[:200]))))
	# Outside the editor only the activated script starts: a game start with the level scripts on.
	h.install_test("browser_activate_replay", REPLAY)
	h.write_config({"tas_replayer": "1", "tas_replayer_level_scripts": "1", "tas_replayer_saveloaded_default": "0",
		"tas_replayer_level_scripts_early": "0", "tas_lockstep": "0", "tas_strafebot": "0"}, "browser_activate_replay")
	replay = h.run_game(300)
	replay_problem = h.run_problem(replay)
	matched = replay.lines("[tas_replayer] matched level script")
	for line in matched:
		h.note(line)
	text = "outside the editor only the activated script starts"
	ok = not replay_problem and len(matched) == 1 and "tas_test_bar_a" in matched[0]
	checks.append((ok, "%s (%s)" % (text, matched[0]) if ok else "%s: %s" % (text, replay_problem or matched)))
	return checks
