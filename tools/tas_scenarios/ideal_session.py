"""The editing session in the game (Task 14 of plan 2): the shell, the session's model, the input
receiver, the cameras and the renderers wired together, driven only through synthetic pointer and
key events of "tas_editor_ui".

The project is session_basic's tas_test_base (tools/tas_tests/scripts/tas_test_base.ltx), 1280 by
720, both autostart modes. A test file cannot read the game's answers while it runs, so the game
places the pointer itself: "tas_editor_ui rect <name>" prints the device-pixel rectangle of a named
part of the last frame, "tas_editor_ui at <name>" moves the pointer to its middle (a synthetic
move) and "tas_editor_ui click <name>" moves there, presses and lets go in three frames (see
TasEdFrame.cpp for the names). "tas_editor_project <x> <y> <z>" prints the screen position of a
world point. A screenshot ("tas_editor_ui screenshot ideal_0<n>_e<mode>") follows each of the
eight steps of the storyboard of the shell's task (ideal_01 to ideal_08):
1. the base project opened, Home (the playhead to the start), the opening glide;
2. every node after the start selected (Ctrl+A) and deleted with the Delete key;
3. Home, the Triggers tab, the Gate tile dragged onto the ground half a metre ahead of the actor
   ("ahead:0.5": the script without its nodes ends at once and the actor stands, so there is no
   trail ahead of it to drop onto; from a gate two metres ahead the jump runs off the tower's
   roof and never lands, from half a metre it lands on the roof);
4. the new gate clicked (its outline row);
5. the Macros tab, side Right, the Strafe jump tile dragged onto the gate's row;
6. W and D clicked on the key pad (a key already held at the row is left alone);
7. the yaw dial dragged by 20 degrees (pressed on the dial at the yaw it shows, moved in five
   moves of 4 degrees about the centre the dial had at the press, let go);
8. Space, the end of the path waited for.
Before the screenshots of steps 4 to 7 Home puts the playhead (and the follow camera) back at the
start, and the pointer rests on the outline panel.
Then F5 (a live run), Edit, Ctrl+S (the save). The text, the dump and the predicted path
(tas_editor_export_trace is_editor) are taken, and the jumps of the statistics (tas_editor_stats
jumps); the session is closed.

A second game start replays the saved script without the editor (trace is_outside); main.ltx of
the game's configuration, which the replayer would take as the default script instead, is moved
aside for the scenario.

Checks per mode: "ideal session: document text as expected" (the [script_event] lines of the saved
document with every number written as '#' equal tools/tas_tests/ideal_session.txt); "status
VERIFIED after the live run"; "saved script == outside replay" (the exported prediction after the
save equals the whole outside trace record for record, and the outside script finished); "the
dial's drag of five moves keeps every change" (the saved yaw is the dial's yaw at the press plus
20 degrees, within 1 degree); "the jump lands" (the strafe jump's ground() node has a tick, and the
statistics' jump has a landing tick and a length); "the strafebot's own summary of the jump is kept"
(plan 3 Task 24, spec 13: a "stats bot_jump" line whose steered ticks meet the jump's air, with its
kicks, mismatches and largest velocity error); "eight screenshots written"; "written numbers carry no float noise" (every number of the saved
[script_event] lines has at most three decimals: the gate's zone and the dial's yaw are written as
the decimals the editor shows, Task 16). In the first mode
also "a wait item reports the tick it resolved on": every "token_tick node" line of the opened base
project equals the dump's node tick. Every run fails on a "[tas_editor] error" line and on a
name without a rectangle (" none (" other than a held key's).

The screenshots are written as PNG files to intermediate/tas_tests/screenshots/ (ideal_*.png).
"""
import importlib.util
import os
import re

_spec = importlib.util.spec_from_file_location("tas_scenario_session_basic_helpers_is", os.path.join(os.path.dirname(os.path.abspath(__file__)), "session_basic.py"))
session_basic = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(session_basic)

NAME = "ideal_session"
ORDER = 220

STEPS = 8

EDITOR_TEST = """@log ideal_session editor begin
@timeout 560
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_dump
tas_editor_token_ticks
tas_editor_ui at panel:outline
tas_editor_ui key kHOME
tas_editor_ui keyup kHOME
@wait_frames 2
@wait editor edit
@wait_frames 150
@log ideal_session step 1
tas_editor_ui screenshot ideal_01_e{early}
@wait_frames 3
tas_editor_ui key kLCONTROL
tas_editor_ui key kA
tas_editor_ui keyup kA
tas_editor_ui keyup kLCONTROL
@wait_frames 2
tas_editor_ui key kDELETE
tas_editor_ui keyup kDELETE
@wait_frames 2
@wait editor edit
@wait_frames 30
@log ideal_session step 2
tas_editor_ui screenshot ideal_02_e{early}
@wait_frames 3
tas_editor_ui key kHOME
tas_editor_ui keyup kHOME
@wait_frames 2
@wait editor edit
@wait_frames 10
tas_editor_ui click text:palette:Triggers
@wait_frames 5
tas_editor_ui rect tile:Gate
tas_editor_ui at tile:Gate
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui rect ahead:0.5
tas_editor_ui at ahead:0.5
@wait_frames 3
tas_editor_ui at ahead:0.5
@wait_frames 2
tas_editor_ui up 0
@wait_frames 2
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 30
@log ideal_session step 3
tas_editor_ui screenshot ideal_03_e{early}
@wait_frames 3
tas_editor_ui click text:outline:Gate
@wait_frames 5
@wait editor edit
@wait_frames 20
tas_editor_ui key kHOME
tas_editor_ui keyup kHOME
@wait_frames 2
@wait editor edit
@wait_frames 20
@log ideal_session step 4
tas_editor_ui screenshot ideal_04_e{early}
@wait_frames 3
tas_editor_ui click text:palette:Macros
@wait_frames 5
tas_editor_ui click text:palette:Right
@wait_frames 5
tas_editor_ui rect tile:Strafe_jump
tas_editor_ui at tile:Strafe_jump
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui at text:outline:Gate
@wait_frames 3
tas_editor_ui at text:outline:Gate
@wait_frames 2
tas_editor_ui up 0
@wait_frames 2
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 30
tas_editor_ui key kHOME
tas_editor_ui keyup kHOME
@wait_frames 2
@wait editor edit
@wait_frames 20
@log ideal_session step 5
tas_editor_ui screenshot ideal_05_e{early}
@wait_frames 3
tas_editor_ui click key_unheld:0
@wait_frames 5
@wait editor edit
tas_editor_ui click key_unheld:3
@wait_frames 5
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 20
tas_editor_ui key kHOME
tas_editor_ui keyup kHOME
@wait_frames 2
@wait editor edit
@wait_frames 20
@log ideal_session step 6
tas_editor_ui screenshot ideal_06_e{early}
@wait_frames 3
tas_editor_ui keyup kLCONTROL
tas_editor_ui keyup kRCONTROL
@wait_frames 2
tas_editor_ui rect dial
tas_editor_ui at dial:0
@wait_frames 2
tas_editor_ui down 0
@wait_frames 2
tas_editor_ui at dial:4
@wait_frames 3
tas_editor_ui at dial:8
@wait_frames 3
tas_editor_ui at dial:12
@wait_frames 3
tas_editor_ui at dial:16
@wait_frames 3
tas_editor_ui at dial:20
@wait_frames 3
tas_editor_ui up 0
@wait_frames 2
@wait editor edit
tas_editor_ui at panel:outline
@wait_frames 20
tas_editor_ui key kHOME
tas_editor_ui keyup kHOME
@wait_frames 2
@wait editor edit
@wait_frames 20
@log ideal_session step 7
tas_editor_ui screenshot ideal_07_e{early}
@wait_frames 3
tas_editor_ui key kSPACE
tas_editor_ui keyup kSPACE
@wait_frames 5
@wait editor edit
@wait_frames 10
@log ideal_session step 8
tas_editor_ui screenshot ideal_08_e{early}
@wait_frames 3
tas_editor_ui key kF5
tas_editor_ui keyup kF5
@wait_frames 5
@wait editor edit
@log ideal_session step live
tas_editor_dump
tas_editor_ui key kLCONTROL
tas_editor_ui key kS
tas_editor_ui keyup kS
tas_editor_ui keyup kLCONTROL
@wait_frames 5
@wait editor edit
@log ideal_session step saved
tas_editor_text
tas_editor_dump
tas_editor_stats jumps
tas_editor_export_trace is_editor
tas_editor_close
@wait_menu
@log ideal_session editor end
@flush
quit
"""

OUTSIDE_TEST = """@log ideal_session outside begin
@timeout 150
@wait_menu
tas_trace is_outside
start server(tas_test_base/single/alife/load) client(localhost)
@wait_script
@wait_frames 5
@log ideal_session outside end
@flush
quit
"""

EXPECTED = "ideal_session.txt"
NUMBER = re.compile(r"-?\d+(\.\d+)?")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=(-?\d+) tick=(-?\d+) ")
TOKEN_LINE = re.compile(r"^\[tas_editor\] token_tick node (\d+) item=(-?\d+) tick=(-?\d+)$")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) ")
DIAL_LINE = re.compile(r"^\[tas_editor\] dial \S+ yaw=(-?[\d.]+) ")
YAW_ITEM = re.compile(r"yaw\((-?[\d.]+)\)")
JUMP_LINE = re.compile(r"^\[tas_editor\] stats jump \d+ takeoff=(\d+) landing=(\d+) length=([\d.]+) ")
BOT_JUMP_LINE = re.compile(r"^\[tas_editor\] stats bot_jump \d+ start=(\d+) end=(\d+) side=(-?\d+) kicks=(\d+) mismatches=(\d+) max_velocity_error=([\d.]+)$")


def shape(lines):
	"""The [script_event] lines of a document with every number written as '#', without blank lines."""
	out = []
	inside = False
	for line in lines:
		stripped = line.strip()
		if stripped.startswith("["):
			inside = stripped.lower() == "[script_event]"
			continue
		if inside and stripped and not stripped.startswith(";"):
			out.append(NUMBER.sub("#", stripped))
	return out


def l_text(match):
	"""The text of a node line's match."""
	return match.string.split(" text=", 1)[1].strip() if " text=" in match.string else ""


def by_step(result):
	"""The lines after each "@log ideal_session step <name>", by name."""
	found = {}
	step = None
	for line in result.log_text.splitlines():
		line = line.strip()
		if line.startswith("[tas_test] ideal_session step "):
			step = line.split(" step ", 1)[1].strip()
			found[step] = []
			continue
		if step:
			found[step].append(line)
	return found


def run(h, options):
	session_basic.install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.install_saves({"tas_test_base": "cnpptower"})
	# The replayer's default script outside the editor is main.ltx of the game's configuration when
	# there is one (FindDefaultScript), else the first default script: the saved project must be
	# the one that autostarts. cleanup() puts the file back.
	h.move_config_file_aside("main.ltx")
	expected_path = os.path.join(h.TESTS_DIR, EXPECTED)
	expected = [l.rstrip("\r\n") for l in h.read_text(expected_path).splitlines() if l.strip()] if os.path.isfile(expected_path) else None
	checks = []
	for index, early in enumerate(h.early_modes(options, "both")):
		prefix = "ideal session early=%s: " % early
		# The saved script of the mode before must not be the start of this one.
		session_basic.install_appdata_script(h, "tas_test_base.ltx", os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
		shots = ["ideal_%02d_e%s" % (n, early) for n in range(1, STEPS + 1)]
		for name in shots:
			h.remove_file(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % name))
		editor, editor_trace = session_basic.play(h, "ideal_session_editor_early%s" % early, EDITOR_TEST.replace("{early}", early), early, "is_editor")
		problem = h.run_problem(editor)
		if problem:
			checks.append((False, prefix + "editor run: %s" % problem))
		for line in editor.lines("[tas_editor] "):
			if any(word in line for word in (" rect ", " at ", " dial ", " click ", " project ", "frame glue", "error", "verify=", "token_tick", " node ", "saved")):
				h.note("early=%s: %s" % (early, line))
		steps = by_step(editor)
		script_path = os.path.join(h.APPDATA, "tas_scripts", "tas_test_base.ltx")
		saved_text = h.read_text(script_path) if os.path.isfile(script_path) else ""
		h.note("early=%s: the script file after the editor run: %s" % (early, " | ".join(l.strip() for l in saved_text.splitlines() if l.strip() and not l.startswith(";"))))

		if index == 0:
			nodes = {}
			tokens = {}
			for line in editor.lines("[tas_editor] node "):
				m = NODE_LINE.match(line)
				if m and int(m.group(1)) not in nodes:
					nodes[int(m.group(1))] = int(m.group(3))
			for line in editor.lines("[tas_editor] token_tick node "):
				m = TOKEN_LINE.match(line)
				if m:
					tokens[int(m.group(1))] = int(m.group(3))
			problems = ["node %d: token_tick %d, dump %s" % (n, t, nodes.get(n)) for n, t in sorted(tokens.items()) if nodes.get(n) != t]
			if not tokens:
				problems.append("no token_tick lines")
			text = "a wait item reports the tick it resolved on"
			checks.append((not problems, text + ("" if not problems else ": " + "; ".join(problems))))

		texts = [l.split("text| ", 1)[1] if "text| " in l else "" for l in editor.lines("[tas_editor] text|")]
		got = shape(texts)
		h.note("early=%s: shape %s" % (early, " | ".join(got)))
		text = prefix + "document text as expected"
		if expected is None:
			candidate = os.path.join(h.OUT_DIR, "ideal_session_candidate.txt")
			h.write_text(candidate, "\n".join(got) + "\n")
			checks.append((False, "%s: no %s (the candidate is %s)" % (text, expected_path, candidate)))
		else:
			checks.append((got == expected, text if got == expected else "%s: got %s" % (text, " | ".join(got))))

		verify = None
		for line in steps.get("live", []):
			m = VERIFY_LINE.match(line)
			if m and verify is None:
				verify = m.group(1)
		text = prefix + "status VERIFIED after the live run"
		checks.append((verify == "VERIFIED", text if verify == "VERIFIED" else "%s: verify=%s" % (text, verify)))

		outside, outside_trace = session_basic.play(h, "ideal_session_outside_early%s" % early, OUTSIDE_TEST, early, "is_outside")
		text = prefix + "saved script == outside replay"
		problems = ["%s: %s" % (name, p) for name, p in (("outside", h.run_problem(outside)), ("editor", problem)) if p]
		records = h.trace_records(editor_trace)
		if not problems and not records:
			problems.append("the exported prediction has no record")
		if not problems and not outside.lines("[tas_replayer] script finished"):
			problems.append("outside: the script did not finish")
		if problems:
			checks.append((False, "%s: %s" % (text, "; ".join(problems))))
		else:
			ok, line = h.identical_traces(editor_trace, outside_trace)
			checks.append((ok, "%s (%s)" % (text, line) if ok else "%s: %s" % (text, line)))

		# The dial: the yaw it showed at the press ("dial:0") plus 20 degrees, dragged in five moves.
		text = prefix + "the dial's drag of five moves keeps every change"
		base = None
		for line in steps.get("6", []):
			m = DIAL_LINE.match(line)
			if m and base is None:
				base = float(m.group(1))
		saved_yaw = [float(m.group(1)) for m in (YAW_ITEM.search(l) for l in texts) if m]
		if base is None or not saved_yaw:
			checks.append((False, "%s: base %s, saved yaw items %s" % (text, base, saved_yaw)))
		else:
			want = (base + 20.0 + 180.0) % 360.0 - 180.0
			diff = abs((saved_yaw[-1] - want + 180.0) % 360.0 - 180.0)
			line = "yaw %.1f, wanted %.1f (the dial's %.1f plus 20)" % (saved_yaw[-1], want, base)
			checks.append((diff <= 1.0, "%s (%s)" % (text, line) if diff <= 1.0 else "%s: %s" % (text, line)))

		# The jump lands: its ground() node has a tick, the statistics' jump a landing and a length.
		text = prefix + "the jump lands"
		ground = [m for m in (NODE_LINE.match(l) for l in steps.get("saved", [])) if m and l_text(m) == "ground()"]
		jumps = [m for m in (JUMP_LINE.match(l) for l in steps.get("saved", [])) if m]
		problems = []
		if not ground or int(ground[-1].group(3)) < 0:
			problems.append("ground() has no tick")
		if not jumps or float(jumps[-1].group(3)) <= 0:
			problems.append("no jump with a length in the statistics")
		line = "ground() at tick %s, jump takeoff %s landing %s length %s m" % (ground[-1].group(3) if ground else "-", jumps[-1].group(1) if jumps else "-", jumps[-1].group(2) if jumps else "-", jumps[-1].group(3) if jumps else "-")
		checks.append((not problems, "%s (%s)" % (text, line) if not problems else "%s: %s (%s)" % (text, "; ".join(problems), line)))

		text = prefix + "the strafebot's own summary of the jump is kept"
		bots = [m for m in (BOT_JUMP_LINE.match(l) for l in steps.get("saved", [])) if m]
		meets = [m for m in bots if jumps and int(m.group(1)) <= int(jumps[-1].group(2)) and int(m.group(2)) >= int(jumps[-1].group(1))]
		line = "; ".join(m.group(0)[len("[tas_editor] stats "):] for m in bots) or "no bot_jump line"
		checks.append((bool(meets), "%s (%s)" % (text, line) if meets else "%s: %s" % (text, line)))

		written = []
		for name in shots:
			image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % name))
			if image:
				written.append(name)
				h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % name))
		text = prefix + "eight screenshots written"
		missing = [n for n in shots if n not in written]
		checks.append((not missing, text if not missing else "%s: missing %s" % (text, ", ".join(missing))))

		# Task 16 (the play test's P26): the numbers the editor wrote (the dropped gate's zone, the dial's
		# yaw) are the decimals it shows: three for a zone's coordinates, one for an angle; no float noise.
		text = prefix + "written numbers carry no float noise"
		event_lines = []
		inside = False
		for line in texts:
			stripped = line.strip()
			if stripped.startswith("["):
				inside = stripped.lower() == "[script_event]"
				continue
			if inside and stripped and not stripped.startswith(";"):
				event_lines.append(stripped)
		noisy = [n for l in event_lines for n in [m.group(0) for m in NUMBER.finditer(l)] if "." in n and len(n.split(".")[1]) > 3]
		checks.append((bool(event_lines) and not noisy, "%s (%s)" % (text, " | ".join(event_lines)) if event_lines and not noisy else "%s: %s in %s" % (text, ", ".join(noisy) or "no text", " | ".join(event_lines))))

		errors = [l for l in editor.lines("[tas_editor] error")] + [l for l in editor.lines("[tas_editor] ") if " none (" in l and "(held)" not in l]
		checks.append((not errors, prefix + "no error line" + ("" if not errors else ": " + "; ".join(errors))))
	return checks
