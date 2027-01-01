"""A start inside a level changer's volume (fix round 1 of Task 17 of plan 2, play test finding P28).

What the game does with an actor who stands inside a level changer: the changer's scheduled update
(CLevelChanger::shedule_Update, feel_touch_update) sees the actor and calls feel_touch_new, the
level change request, on its first update with the actor inside. The editor takes that request
(TasEdSessionLevelChange): while a job runs it sends nothing and the job fails, so no project can
start inside a changer. This scenario shows both with a project from typed coordinates (the flow of
job_coords) on the save tasdev_bar_south, at a point inside the Bar's level changer
exit_to_garbage_01 (box centre 350.9, 8.6, -162.9, half sizes 2.3 along x, 30.1 up, 40.5 along z),
1.2 m east of its western face. One game start: in the main menu "tas_editor_new
tas_test_in_changer level l05_bar coords <point,90> tasdev_bar_south", "@wait editor job_done",
"tas_editor_job", quit.

Checks:
- "the game's level changer sees an actor who stands inside it": the line "level change not sent:
  level changer 'exit_to_garbage_01' (a job runs)" while the job waits for the actor to rest;
- "no project starts inside a level changer": the job's last status is "failed: the actor touched
  the level changer exit_to_garbage_01", and neither the project's script nor its save exists.
"""
import os
import re

NAME = "start_in_changer"
ORDER = 95
PROJECT = "tas_test_in_changer"
CHANGER = "exit_to_garbage_01"
POINT = (349.80, 7.00, -161.45)
YAW_DEG = 90.0
NOT_SENT = re.compile(r"^\[tas_editor\] level change not sent: level changer '([^']+)' \((.*)\)$")


def run(h, options):
	c = h.scenario_helper("job_common")
	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	paths = c.project_files(h, PROJECT)
	coords = "%.2f,%.2f,%.2f,%.0f" % (POINT + (YAW_DEG,))
	lines = ["@log start_in_changer begin", "@timeout 180", "@wait_menu",
		"tas_editor_new %s level l05_bar coords %s tasdev_bar_south" % (PROJECT, coords),
		"@wait editor job_done", "tas_editor_job", "@log start_in_changer end", "@flush", "quit", ""]
	h.install_test("start_in_changer", "\n".join(lines))
	overrides = dict(c.OVERRIDES)
	overrides["tas_replayer_level_scripts_early"] = "1"
	h.write_config(overrides, "start_in_changer")
	result = h.run_game(timeout_s=180)
	for line in result.lines("[tas_editor]"):
		if "job" in line or "created" in line or "level change" in line or "error" in line:
			h.note(line)
	problem = h.run_problem(result)
	not_sent = [m.groups() for m in (NOT_SENT.match(l) for l in result.log_lines) if m]
	check(not problem and (CHANGER, "a job runs") in not_sent, "the game's level changer sees an actor who stands inside it (%s)" % not_sent,
		problem or "not sent lines %s" % not_sent)
	states = c.statuses(result)
	left = [p for p in paths if os.path.exists(p)]
	check(not problem and bool(states) and states[-1] == "failed: the actor touched the level changer %s" % CHANGER and not left,
		"no project starts inside a level changer (last status '%s')" % (states[-1] if states else None),
		problem or "statuses %s, files left %s" % (" -> ".join(states), left))
	return checks
