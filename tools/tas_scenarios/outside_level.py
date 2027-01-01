"""The predicted path of a level script equals its replay without the editor (spec E5, row R9;
task 14 of plan 3, finding S6-03).

Every other comparison with a replay outside the editor uses a default script on the tower save.
This one is the script type the user works with: a level script that the autostart picks by its
start zone. One active level project, tas_test_bar_a (a short script for l05_bar with the Bar start
zone, save_name tas_test_bar, the harness's copy of tasdev_bar_south), with every other active level
script of l05_bar in the config folder switched off for the run by an override in the private script
root (h.hide_level_scripts), so that nothing else autostarts there.

Per autostart mode, two game starts:
- editor: "tas_editor_open tas_test_bar_a", Edit, "tas_editor_export_trace ol_editor", close.
- outside, no editor, tas_replayer_level_scripts 1: (a) a full load of tas_test_bar from the main
  menu with trace ol_full armed, the script autostarts by its start zone and runs to its end;
  (b) a second load of the same save from inside the level, trace ol_reload.

Checks per mode: "predicted == full load" and "predicted == load inside the level" (identical
traces). A leg that differs reports the first differing record and field (tools/tas_trace_compare.py).
Both checks also require of the outside game that it has no "[tas_editor]" line and that the script
was matched by its start zone and autostarted in both loads (two "matched level script" and two
"autostart" lines): no editor, started by its zone.
"""
import os
import re

NAME = "outside_level"
ORDER = 87

AUTOSTART_LINE = re.compile(r"^\[tas_replayer\] autostart (\(early\) )?at tick \d+ ")

EDITOR_TEST = """@log outside_level editor begin
@timeout 300
@wait_menu
tas_editor_open tas_test_bar_a
@wait editor edit
tas_editor_export_trace ol_editor
tas_editor_close
@wait_menu
@log outside_level editor end
@flush
quit
"""

OUTSIDE_TEST = """@log outside_level outside begin
@timeout 360
@wait_menu
tas_trace ol_full
start server(tas_test_bar/single/alife/load) client(localhost)
@wait_script
@wait_frames 5
@log outside_level full load done
tas_trace ol_reload
load tas_test_bar
@wait_script
@wait_frames 5
@log outside_level outside end
@flush
quit
"""

BAR_A = ("; outside_level (tools/tas_scenarios/outside_level.py): a short level script for the Bar.\n"
	"[script_stats]\nscript_type = level\nlevel_name = l05_bar\n"
	"start_zone = zone(327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0)\n"
	"save_name = tas_test_bar\n\n[script_event]\nyaw(-44);pitch(25);+forward;\nwaitPH(30);\n-forward\nwaitPH(10)\n")


def overrides(early):
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "1",
		"tas_replayer_saveloaded_default": "0",
		"tas_replayer_level_scripts_early": early,
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}


def run(h, options):
	h.install_appdata_script("tas_test_bar_a.ltx", BAR_A)
	h.hide_level_scripts("l05_bar")
	h.install_saves({"tas_test_bar": "tasdev_bar_south"})
	checks = []
	for early in h.early_modes(options, "both"):
		prefix = "outside_level early=%s " % early
		editor_test = "outside_level_editor_early%s" % early
		outside_test = "outside_level_outside_early%s" % early
		h.install_test(editor_test, EDITOR_TEST)
		h.install_test(outside_test, OUTSIDE_TEST)
		for name in ("ol_editor", "ol_full", "ol_reload"):
			h.keep_trace(name, "stale")
		h.write_config(overrides(early), editor_test)
		editor = h.run_game(360)
		editor_trace = h.keep_trace("ol_editor", editor_test)
		for line in editor.lines("[tas_editor]"):
			h.note("early=%s: %s" % (early, line))
		h.write_config(overrides(early), outside_test)
		outside = h.run_game(420)
		full_trace = h.keep_trace("ol_full", outside_test)
		reload_trace = h.keep_trace("ol_reload", outside_test)

		problems = ["%s: %s" % (name, p) for name, p in (("outside", h.run_problem(outside)), ("editor", h.run_problem(editor))) if p]
		finished = len(outside.lines("[tas_replayer] script finished"))
		if not problems and finished != 2:
			problems.append("outside: %d of 2 scripts finished" % finished)
		# No editor in the outside game, and the script started by its start zone in both loads.
		matched = outside.lines("[tas_replayer] matched level script 'tas_test_bar_a.ltx' ")
		autostarts = [line for line in outside.log_lines if AUTOSTART_LINE.match(line)]
		editor_lines = outside.lines("[tas_editor]")
		if not problems and (len(matched) != 2 or len(autostarts) != 2 or editor_lines):
			problems.append("outside: %d matched lines, %d autostart lines, %d editor lines %s" % (len(matched), len(autostarts),
				len(editor_lines), editor_lines[:1]))
		for text, outside_path in (("predicted == full load", full_trace), ("predicted == load inside the level", reload_trace)):
			text = prefix + text
			if problems:
				checks.append((False, "%s: %s" % (text, "; ".join(problems))))
				continue
			ok, line = h.identical_traces(editor_trace, outside_path)
			checks.append((ok, "%s (%s)" % (text, line) if ok else "%s: %s" % (text, line)))
	return checks
