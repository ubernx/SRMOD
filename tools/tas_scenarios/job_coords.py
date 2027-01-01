"""A project from typed coordinates (Task 5 of plan 3, spec 10.3, P4, P7; fix round 2: the actor
settles in a running world and the settled position is accepted before the save).

The point is 5 m from the Bar start along bar.ltx (the default bartas route from before the editor;
tick 70 of its baseline trace), 2 m above the ground there (the ground is at y 4.15), with yaw 90. Two
game starts:

- "accept", in early start mode 1 (the mode the user plays with): in the main menu "tas_editor_new
  job_coords level l05_bar coords <x,y,z,90> tasdev_bar_south", "@wait editor job_accept",
  "tas_editor_job", "tas_editor_job accept", "@wait editor job_done", "tas_editor_job"; then the new
  project is opened and the session reaches Edit.
- "cancel", in early start mode 0: the same job, then "tas_editor_job cancel" at the acceptance.

Before the job the base game "<user>_quicksave" and "<user>_autosave" are refused with the sentence of
every other refusal of them (task 13). Checks of "accept": the job loaded, moved the actor, waited for rest, stood at the acceptance,
saved; the acceptance line shows a position on the ground (its height differs from the typed one by
more than a metre, and it is within 0.3 m horizontally of the point); the project save's actor
position equals the settled one (to the millimetre of the printed values); the camera yaw stored in
the save (the torso yaw negated) equals what yaw(90) sets, pi/2; the project opens in Edit; the
user's saves are untouched. Checks of "cancel": the job's last status is "cancelled", no project
script and no project save exist, the user's saves are untouched.
"""
import math
import os
import re

NAME = "job_coords"
ORDER = 142
START = (327.039, 5.041, -161.451)
POINT = (323.43, 6.15, -157.90)
YAW_DEG = 90.0
SAVE_LINE = re.compile(r"^\[tas_editor\] job save (\S+) pos=([-0-9.]+),([-0-9.]+),([-0-9.]+) torso_yaw=([-0-9.]+) camera_yaw=([-0-9.]+)$")
ACCEPT_STATUS = re.compile(r"^waiting for acceptance: settled at ([-0-9.]+),([-0-9.]+),([-0-9.]+) yaw ([-0-9.]+), moved ([-0-9.]+) m from the requested point$")


def angle_difference(a, b):
	return abs((a - b + math.pi) % (2.0 * math.pi) - math.pi)


def run(h, options):
	c = h.scenario_helper("job_common")
	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	name = "job_coords"
	coords = "%.2f,%.2f,%.2f,%.0f" % (POINT + (YAW_DEG,))
	new = "tas_editor_new %s level l05_bar coords %s tasdev_bar_south" % (name, coords)

	# Accepted, in early start mode 1.
	c.project_files(h, name)
	c.project_files(h, name + "_q")
	lines = ["@log job_coords begin", "@timeout 300", "@wait_menu",
		"tas_editor_new %s_q level l05_bar coords %s %s_quicksave" % (name, coords, c.user_name()),
		"tas_editor_new %s_q level l05_bar coords %s %s" % (name, coords, c.autosave_name()), new,
		"@wait editor job_accept", "tas_editor_job", "tas_editor_job accept",
		"@wait editor job_done", "tas_editor_job"] + c.open_lines(name) + ["@log job_coords end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(lines))
	overrides = dict(c.OVERRIDES)
	overrides["tas_replayer_level_scripts_early"] = "1"
	h.write_config(overrides, name)
	before = c.user_files(h)
	result = h.run_game(timeout_s=420)
	after = c.user_files(h)
	for line in result.lines("[tas_editor]"):
		if "job" in line or "created" in line or line.startswith("[tas_editor] error"):
			h.note("accept: " + line)
	c.common_checks(h, result, name, "job_coords early=1", before, after, check)
	states = c.statuses(result)
	accepting = [m for m in (ACCEPT_STATUS.match(s) for s in states) if m]
	refused = [s for s in states if s.startswith("refused: ")]
	check(refused == ["refused: save '%s_quicksave' cannot be used (quicksave and autosave are refused)" % c.user_name(),
			"refused: save '%s' cannot be used (quicksave and autosave are refused)" % c.autosave_name()],
		"job_coords the quicksave and the autosave are refused as the base game", " -> ".join(states))
	steps = [("waiting for acceptance" if s.startswith("waiting for acceptance: ") else s) for s in states if not s.startswith("refused: ")]
	steps = [s for i, s in enumerate(steps) if i == 0 or steps[i - 1] != s]	# "tas_editor_job" prints the status again
	check(steps[:5] == ["loading base game", "waiting for the actor to rest", "waiting for acceptance", "saving", "done"],
		"job_coords early=1 the job's steps", " -> ".join(states))
	settled = tuple(float(accepting[0].group(i)) for i in (1, 2, 3)) if accepting else None
	check(settled is not None and abs(settled[1] - POINT[1]) > 1.0 and c.horizontal(settled, POINT) <= 0.3
		and abs(float(accepting[0].group(5)) - c.distance(settled, POINT)) < 0.01,
		"job_coords early=1 the acceptance shows the settled position on the ground",
		"typed %s, acceptance %s" % (POINT, accepting[0].group(0) if accepting else "none"))
	saved = [m for m in (SAVE_LINE.match(line) for line in result.lines("[tas_editor] job save ")) if m]
	position = tuple(float(saved[0].group(i)) for i in (2, 3, 4)) if saved else None
	camera_yaw = float(saved[0].group(6)) if saved else None
	wanted = math.radians(YAW_DEG)
	check(position is not None and settled is not None and c.distance(position, settled) <= 0.0015
		and c.horizontal(START, POINT) > 4.9 and angle_difference(camera_yaw, wanted) < 1e-4,
		"job_coords early=1 project from coordinates: the save holds the settled position",
		"settled %s, project save %s, camera yaw %s, wanted %.5f" % (settled, position, camera_yaw, wanted))

	# Cancelled at the acceptance, in early start mode 0.
	paths = c.project_files(h, name)
	lines = ["@log job_coords begin", "@timeout 300", "@wait_menu", new,
		"@wait editor job_accept", "tas_editor_job", "tas_editor_job cancel",
		"@wait editor job_done", "tas_editor_job", "disconnect", "@wait_menu",
		"@log job_coords end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(lines))
	h.write_config(c.OVERRIDES, name)
	before = c.user_files(h)
	result = h.run_game(timeout_s=420)
	after = c.user_files(h)
	for line in result.lines("[tas_editor]"):
		if "job" in line or "created" in line or line.startswith("[tas_editor] error"):
			h.note("cancel: " + line)
	problem = h.run_problem(result)
	check(not problem, "job_coords cancel driver finished", problem)
	states = c.statuses(result)
	left = [p for p in paths if os.path.exists(p)]
	changes = c.untouched(before, after)
	check(bool(states) and states[-1] == "cancelled" and any(s.startswith("waiting for acceptance: ") for s in states)
		and not result.lines("[tas_editor] created") and not result.lines("[tas_editor] job save ") and not left and not changes,
		"job_coords cancelled: no save, no script, the user's saves untouched",
		"%s; left %s; %s" % (" -> ".join(states), left, changes or "user's saves unchanged"))
	return checks
