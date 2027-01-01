"""Editing by console commands, the save and the replay of the saved file outside the editor (Task 10
of plan 2, spec 9.5 to 9.7, 16, E6).

The project is tools/tas_tests/scripts/tas_test_base.ltx in the private application-data script
root (writable, so the save goes to the file itself). Game starts:
- probe (once): open, Edit, "tas_editor_sample 0" and "tas_editor_sample 4": the start position and
  the direction the actor runs in at the start.
- editor, per autostart mode: open; "tas_editor_node_del 1" eight times (every node after the start);
  "tas_editor_item_add 0 +forward"; a gate node "tas_editor_node_add 0 zone(...)", a small box two
  metres ahead of the start in the running direction; "tas_editor_jump_add 1 right 4";
  "tas_editor_item_add 1 yaw(20)"; then "tas_editor_item_add 1 -forward" and "tas_editor_item_add 1
  -autosprint", so that the jump is taken standing (the roof of this start ends a few metres ahead:
  a running jump falls off it, ground() never resolves and the script never finishes outside); Edit
  after each; "tas_editor_save" (tas_editor_verify_on_save 0);
  "tas_editor_export_trace ec_editor"; close.
- outside, per autostart mode: no editor; the saved file is the default script of the save and
  autostarts after a full load; trace ec_outside.

Checks: "edited and saved script == outside replay" (the traces are identical, record for record);
"saved text compiles to the simulated program" (a "saved" line and no "compiles differently" line).
"""
import math
import os
import re
import struct

NAME = "edit_console"
ORDER = 90

PROBE_TEST = """@log edit_console probe begin
@timeout 240
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_sample 0
tas_editor_sample 4
tas_editor_close
@wait_menu
@log edit_console probe end
@flush
quit
"""

EDITOR_HEAD = """@log edit_console editor begin
@timeout 300
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
"""

EDITOR_TAIL = """tas_editor_text
tas_editor_dump
tas_editor_save
@wait editor edit
tas_editor_export_trace ec_editor
tas_editor_close
@wait_menu
@log edit_console editor end
@flush
quit
"""

OUTSIDE_TEST = """@log edit_console outside begin
@timeout 240
@wait_menu
tas_trace ec_outside
start server(tas_test_base/single/alife/load) client(localhost)
@wait_script
@wait_frames 5
@log edit_console outside end
@flush
quit
"""

SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) pos=([0-9A-F]{8}) ([0-9A-F]{8}) ([0-9A-F]{8}) vel=([0-9A-F]{8}) ([0-9A-F]{8}) ([0-9A-F]{8}) yaw=([0-9A-F]{8}) ")


def bits_float(text):
	return struct.unpack("<f", struct.pack("<I", int(text, 16)))[0]


def script_target(h):
	return os.path.join(h.APPDATA, "tas_scripts", "tas_test_base.ltx")


def install_project(h):
	target = script_target(h)
	h.make_dirs(os.path.dirname(target))
	for path in (target, target + ".autosave", target + ".tmp"):
		if path not in h._added_files:
			h._added_files.append(path)
	h.write_text(target, h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))


def config(early):
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": early,
		"tas_lockstep": "0",
		"tas_strafebot": "0",
		"tas_editor_verify_on_save": "0",
	}


def probe_tokens(probe):
	"""The gate two metres ahead of the start, or None when the probe printed no samples."""
	samples = {}
	for line in probe.log_lines:
		m = SAMPLE_LINE.match(line)
		if m:
			samples[int(m.group(1))] = [bits_float(m.group(k)) for k in range(2, 8)]
	if 0 not in samples or 4 not in samples:
		return None
	x, y, z = samples[0][0:3]
	vx, vz = samples[4][3], samples[4][5]
	length = math.hypot(vx, vz)
	if length < 1e-3:
		return None
	gx, gz = x + 2.0 * vx / length, z + 2.0 * vz / length
	return "zone(%.3f, %.3f, %.3f | 1, 2, 1, 0, 0)" % (gx, y + 1.0, gz)


def editor_test(gate):
	lines = []
	for _ in range(8):
		lines += ["tas_editor_node_del 1", "@wait editor edit"]
	for command in ("tas_editor_item_add 0 +forward", "tas_editor_node_add 0 " + gate, "tas_editor_jump_add 1 right 4",
			"tas_editor_item_add 1 yaw(20)", "tas_editor_item_add 1 -forward", "tas_editor_item_add 1 -autosprint"):
		lines += [command, "@wait editor edit"]
	return EDITOR_HEAD + "\n".join(lines) + "\n" + EDITOR_TAIL


def run(h, options):
	h.install_saves({"tas_test_base": "cnpptower"})
	# The replayer's default script outside the editor is main.ltx of the game's configuration when
	# there is one: it would autostart instead of the test script. cleanup() puts it back.
	h.move_config_file_aside("main.ltx")
	install_project(h)
	modes = h.early_modes(options, "both")

	h.install_test("edit_console_probe", PROBE_TEST)
	h.write_config(config(modes[0]), "edit_console_probe")
	probe = h.run_game()
	for line in probe.lines("[tas_editor] sample"):
		h.note("probe: " + line)
	gate = probe_tokens(probe)
	if h.run_problem(probe) or not gate:
		return [(False, "edit_console probe: %s" % (h.run_problem(probe) or "no samples 0 and 4"))]
	h.note("gate: %s" % gate)

	checks = []
	for early in modes:
		prefix = "edit_console early=%s " % early
		install_project(h)
		test = "edit_console_editor_early%s" % early
		h.install_test(test, editor_test(gate))
		h.write_config(config(early), test)
		h.keep_trace("ec_editor", "stale")
		editor = h.run_game(360)
		editor_trace = h.keep_trace("ec_editor", test)
		for line in editor.lines("[tas_editor]"):
			h.note("early=%s: %s" % (early, line))

		test_out = "edit_console_outside_early%s" % early
		h.install_test(test_out, OUTSIDE_TEST)
		h.write_config(config(early), test_out)
		h.keep_trace("ec_outside", "stale")
		outside = h.run_game()
		outside_trace = h.keep_trace("ec_outside", test_out)

		errors = [line for line in editor.lines("[tas_editor] error:")]
		text = prefix + "edited and saved script == outside replay"
		problems = ["%s: %s" % (name, p) for name, p in (("editor", h.run_problem(editor)), ("outside", h.run_problem(outside))) if p]
		if not problems and errors:
			problems.append("editor errors %s" % errors)
		if not problems and not outside.lines("[tas_replayer] script finished"):
			problems.append("outside: the script did not finish")
		if problems:
			checks.append((False, "%s: %s" % (text, "; ".join(problems))))
		else:
			ok, line = h.identical_traces(editor_trace, outside_trace)
			checks.append((ok, "%s (%s)" % (text, line) if ok else "%s: %s" % (text, line)))

		text = prefix + "saved text compiles to the simulated program"
		saved = editor.lines("[tas_editor] saved ")
		differs = [line for line in editor.log_lines if "compiles differently" in line]
		ok = len(saved) == 1 and not differs and not h.run_problem(editor)
		checks.append((ok, "%s (%s)" % (text, saved[0]) if ok else "%s: saved %s, differs %s, problem %r" % (text, saved, differs, h.run_problem(editor))))
	return checks
