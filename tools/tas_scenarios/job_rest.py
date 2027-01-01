"""The two ways the rest wait of a start-state job fails (fix round 2 of Task 5 of plan 3, spec P7).

One game start. In the main menu:

- "tas_editor_new jobfall level l05_bar coords <x,y,z,90> tasdev_bar_south" with the point 80 m
  above the ground near the Bar start: the actor falls in the running world and the landing kills
  it; "@wait editor job_done", "tas_editor_job"; then "disconnect";
- "tas_editor_dev job_restless 1" (a test aid: the job's rest test never passes), then
  "tas_editor_new jobrestless level l05_bar coords <x,y,z,90> tasdev_bar_south" with a point on the
  ground: the job waits its 2000 ticks; "@wait editor job_done", "tas_editor_job".

Checks: the first job ends with "failed: the actor is dead", the second with "failed: the actor did
not come to rest"; neither came to the acceptance; no project script and no project save is left;
the user's saves are untouched.
"""
import os

NAME = "job_rest"
ORDER = 147
HIGH = (323.43, 84.15, -157.90)
GROUND = (323.43, 4.20, -157.90)


def run(h, options):
	c = h.scenario_helper("job_common")
	paths = c.project_files(h, "jobfall") + c.project_files(h, "jobrestless")
	lines = ["@log job_rest begin", "@timeout 300", "@wait_menu",
		"tas_editor_new jobfall level l05_bar coords %.2f,%.2f,%.2f,90 tasdev_bar_south" % HIGH,
		"@wait editor job_done", "tas_editor_job", "disconnect", "@wait_menu",
		"tas_editor_dev job_restless 1",
		"tas_editor_new jobrestless level l05_bar coords %.2f,%.2f,%.2f,90 tasdev_bar_south" % GROUND,
		"@wait editor job_done", "tas_editor_job", "tas_editor_dev job_restless 0", "disconnect", "@wait_menu",
		"@log job_rest end", "@flush", "quit", ""]
	h.install_test(NAME, "\n".join(lines))
	h.write_config(c.OVERRIDES, NAME)
	before = c.user_files(h)
	result = h.run_game(timeout_s=420)
	after = c.user_files(h)
	for line in result.lines("[tas_editor]"):
		if "job" in line or "created" in line or line.startswith("[tas_editor] error"):
			h.note(line)

	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	problem = h.run_problem(result)
	check(not problem, "job_rest driver finished", problem)
	states = c.statuses(result)
	ends = [s for s in states if s.startswith("failed: ") or s == "done"]
	ends = [s for i, s in enumerate(ends) if i == 0 or ends[i - 1] != s]	# "tas_editor_job" prints the end again
	check(len(ends) >= 1 and ends[0] == "failed: the actor is dead", "job_rest a fall that kills fails the job",
		" -> ".join(states) or "no status line")
	check(len(ends) >= 2 and ends[1] == "failed: the actor did not come to rest", "job_rest no rest within the limit fails the job",
		" -> ".join(states) or "no status line")
	left = [p for p in paths if os.path.exists(p)]
	changes = c.untouched(before, after)
	check(not any(s.startswith("waiting for acceptance") for s in states) and not result.lines("[tas_editor] created")
		and not left and not changes, "job_rest nothing saved, the user's saves untouched",
		"%s; left %s; %s" % (" -> ".join(states), left, changes or "user's saves unchanged"))
	return checks
