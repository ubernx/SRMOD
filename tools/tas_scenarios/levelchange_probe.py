"""Probe of the levelchange(n) gate (Task 9 of the levelchange gate plan): two facts in game.

(1) S1, the TAS contact stand-in (c_tas_changer_body_radius of TasEdWorld.cpp, a sphere about the actor's
physics box centre plus the weapon term), must lie inside the game's own body sphere in every gait: per
live "changer contact: actor sphere offset=<o> radius=<R> ... weapon=<w>" line, R - o must stay at
least stand_in, and o + R - w at most the superset's body part (frozen_radius - w, 1.5 m).
(2) The reject point of exit_to_garbage_01: a levelchange(0) touch in a live run logs
"[tas] level change rejected warp: ..." (or "... has no reject point") from Level.cpp.

Projects from the save tasdev_bar_south (as tas_test_bar), walks towards the Bar's changer to the Garbage:
forward, sprint forward (+autosprint;+forward, the user's route), a strafe jump approach modelled on the user's
route lines (tas_strafebot 1, +autosprint;+forward, alternating +moveright/+moveleft jumps), back, side, crouched
back/forward/side, jumping back, binoculars forward (the save of live_changer's weapon job), and "reject"
(levelchange(0) while walking back). The checks read the stand-in radius from the line itself (stand_in=, the
compiled constant plus the weapon term). The contact line carries an airborne flag (the jumping approaches touched on the
ground: airborne=0 at every contact, so a touch in mid-air is not covered); one trigger-tick sample per run.
"""
import os
import re

NAME = "levelchange_probe"
ORDER = 307

WALK = "waitPH(1500);\n"
APPROACHES = (
	("forward", "tas_test_lcp_fwd", "yaw(90);pitch(0);+forward;\n" + WALK + "-forward\nwaitPH(10)\n"),
	("back", "tas_test_lcp_back", "yaw(-90);pitch(0);+back;\n" + WALK + "-back\nwaitPH(10)\n"),
	("side", "tas_test_lcp_side", "yaw(0);pitch(0);+moveright;\n" + WALK + "-moveright\nwaitPH(10)\n"),
	("crouched back", "tas_test_lcp_crouch", "yaw(-90);pitch(0);+crouch;\nwaitPH(30);\n+back;\nwaitPH(4000);\n" + "-back\nwaitPH(10)\n"),
	("jumping back", "tas_test_lcp_jump", "yaw(-90);pitch(0);+back;\n" + "+jump;\nairborne();\n-jump;\nground();\n" * 12 + "-back\nwaitPH(10)\n"),
	("crouched forward", "tas_test_lcp_crouchf", "yaw(90);pitch(0);+crouch;\nwaitPH(30);\n+forward;\nwaitPH(4000);\n-forward\nwaitPH(10)\n"),
	("sprint forward", "tas_test_lcp_sprint", "yaw(90);pitch(0);+autosprint;+forward;\n" + WALK + "-forward\nwaitPH(10)\n"),
	("strafe jump", "tas_test_lcp_sjump", "tas_strafebot 1;yaw(90);pitch(25);+autosprint;+forward;\n"
		+ ("+jump;airborne();+moveright;-jump;ground();-moveright;waitPH(2);\n"
			"+jump;airborne();+moveleft;-jump;ground();-moveleft;waitPH(2);\n") * 12
		+ "-forward\nwaitPH(10)\n"),
	("crouched side", "tas_test_lcp_crouchs", "yaw(0);pitch(0);+crouch;\nwaitPH(30);\n+moveright;\nwaitPH(4000);\n-moveright\nwaitPH(10)\n"),
	("binoculars forward", "tas_test_lcp_wpn", "yaw(90);pitch(0);+forward;\n" + WALK + "-forward\nwaitPH(10)\n"),
	("reject", "tas_test_lcp_reject", "yaw(-90);pitch(0);+back;\nlevelchange(0);\n-back;\nwaitPH(100);\n"),
)
WEAPON_STEP = "binoculars forward"

WEAPON_JOB = "changer_wpn"
WEAPON_SAVE = "tas_" + WEAPON_JOB
WEAPON_SAVE_LINES = ["tas_replayer_level_scripts 0",
	"start server(tas_test_bar/single/alife/load) client(localhost)", "@wait_level", "@wait_frames 100",
	"tas_replayer_exec binoc;waitPH(150);", "@wait_frames 300",
	"tas_editor_new %s level l05_bar current" % WEAPON_JOB, "@wait editor job_done", "tas_editor_job",
	"disconnect", "@wait_menu", "tas_replayer_level_scripts 1"]

CONTACT_LINE = re.compile(r"^\[tas_editor\] changer contact: actor sphere offset=(\S+) radius=(\S+) reach=(\S+) item=(\S+) weapon=(\S+) frozen_radius=(\S+) stand_in=(\S+)(?: airborne=(\d))?$")
REJECT_LINE = re.compile(r"\[tas\] level change rejected.*")


def test_text():
	lines = ["@log levelchange_probe begin", "@timeout 480", "@wait_menu"]
	for step, key, _ in APPROACHES:
		lines += ["tas_editor_open %s" % key, "@wait editor edit", "@log levelchange_probe step %s" % step,
			"tas_editor_verify", "@wait editor edit", "tas_editor_dump", "tas_editor_close", "@wait_menu"]
	lines += ["@log levelchange_probe end", "@flush", "quit", ""]
	return "\n".join(lines)


def save_test_text():
	lines = ["@log levelchange_probe_save begin", "@timeout 180", "@wait_menu"] + WEAPON_SAVE_LINES
	lines += ["@log levelchange_probe_save end", "@flush", "quit", ""]
	return "\n".join(lines)


def script_text(key, events, save="tas_test_bar"):
	return ("; levelchange_probe (tools/tas_scenarios/levelchange_probe.py): %s\n"
		"[script_stats]\nscript_type = level\nlevel_name = l05_bar\n"
		"start_zone = zone(327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0)\nsave_name = %s\n\n"
		"[script_event]\n%s" % (key, save, events))


def by_step(result):
	steps, step = {}, None
	for line in result.log_lines:
		line = line.strip()
		if line.startswith("[tas_test] levelchange_probe step "):
			step = line.split("levelchange_probe step ", 1)[1].strip()
			steps[step] = []
			continue
		if step:
			steps[step].append(line)
	return steps


def run(h, options):
	h.hide_level_scripts("l05_bar")
	h.install_saves({"tas_test_bar": "tasdev_bar_south"})
	h.scenario_helper("job_common").project_files(h, WEAPON_JOB)
	config = {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "1",
		"tas_replayer_saveloaded_default": "0",
		"tas_replayer_level_scripts_early": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}
	h.install_test("levelchange_probe_save", save_test_text())
	h.write_config(config, "levelchange_probe_save")
	save_result = h.run_game(180)
	for step, key, events in APPROACHES:
		h.install_appdata_script(key + ".ltx", script_text(key, events, WEAPON_SAVE if step == WEAPON_STEP else "tas_test_bar"))
	h.install_test("levelchange_probe", test_text())
	h.write_config(config, "levelchange_probe")
	result = h.run_game(480)
	for line in result.lines("[tas_editor]"):
		if not line.startswith("[tas_editor] sample "):
			h.note(line)
	problem = h.run_problem(save_result) or h.run_problem(result)
	steps = by_step(result)
	checks = []
	lows, highs, fails = [], [], []
	reject = None
	for step, _, _ in APPROACHES:
		lines = steps.get(step, [])
		contacts = [m for m in (CONTACT_LINE.match(l) for l in lines) if m]
		if step == "reject":
			rej = [l for l in result.log_lines if REJECT_LINE.search(l)]
			reject = REJECT_LINE.search(rej[0]).group(0) if rej else None
			continue
		if not contacts:
			checks.append((False, "%s: %s" % (step, problem or "no 'changer contact' line")))
			fails.append(step)
			continue
		# per sample: R - o against the stand-in radius of the line (compiled constant plus weapon), and
		# o + R - w against the superset's body part (frozen_radius - w)
		inner = [float(m.group(2)) - float(m.group(1)) - float(m.group(7)) for m in contacts]
		outer = [float(m.group(1)) + float(m.group(2)) - float(m.group(5)) - (float(m.group(6)) - float(m.group(5))) for m in contacts]
		body = [float(m.group(2)) - float(m.group(5)) - float(m.group(1)) for m in contacts]
		high = [float(m.group(1)) + float(m.group(2)) - float(m.group(5)) for m in contacts]
		lows += inner
		highs += outer
		weapon_ok = step != WEAPON_STEP or all(float(m.group(5)) > 0 for m in contacts)
		checks.append((weapon_ok, "%s: min(R - w - o) %.3f, max(o + R - w) %.3f, margin to stand-in %.3f, to superset %.3f over %d line(s): %s" % (
			step, min(body), max(high), min(inner), -max(outer), len(contacts), "; ".join("o=%s R=%s w=%s stand_in=%s airborne=%s" % (m.group(1), m.group(2), m.group(5), m.group(7), m.group(8) or "?") for m in contacts))))
	ok = not problem and bool(lows) and not fails and min(lows) >= 0
	checks.append((ok, "S1 stand-in inside the body sphere in every gait (smallest margin R - o - stand_in %s)" % (min(lows) if lows else None)))
	ok = not problem and bool(highs) and not fails and max(highs) <= 0
	checks.append((ok, "body sphere inside the 1.5 m superset (largest o + R - frozen_radius %s)" % (max(highs) if highs else None)))
	h.note("NOTE reject point: %s" % (reject or "no 'level change rejected' line in the log"))
	checks.append((True, "NOTE reject point: %s" % (reject or "no 'level change rejected' line")))
	return checks
