"""A job that puts the actor into a level changer fails and changes nothing (fix round 1 of Task 5 of
plan 3, review critical 1; P5, plan 3's first global constraint).

A game runs on the Bar (a copy of tasdev_bar_south, as job_current). In one frame: a current-position
job ("tas_editor_new job_changer level l05_bar current", which waits for rest), a second
"tas_editor_new" and a "tas_editor_open" (both refused while the job runs), and "tas_editor_dev
changer exit_to_garbage_01", which reports a level change request exactly as the touched level
changer's feel_touch_new (level_changer.cpp) and the change-level dialog's OK (UIGameSP.cpp) do,
through TasEdSessionLevelChange. A real touch cannot be staged: during a job lockstep holds the
world, so an actor moved into the changer's shape stands still and the changer's scheduled touch
test did not run within the rest wait (two runs, point inside the shape at y 6 and y 9). After the
job: two refused "tas_editor_new" (one the job refuses, one the console cannot parse), each followed
by "@wait editor job_done" and "tas_editor_job". Then "disconnect".

Checks:
- "the job fails at the level changer": the last status of the job itself is "failed: the actor
  touched the level changer <name>", and no "created" line;
- "a second job and a session are refused while the job runs";
- "a refusal after a job is the job's status": the two refusals are the next two statuses, so
  "@wait editor job_done" never answers with the earlier job's status;
- "the game stays on the Bar": every level geometry the game loaded is the Bar's;
- "the user's saves untouched": with a stand-in for <user>_autosave when the folder has none; no
  project script and no project save are left.
"""
import os
import re

NAME = "job_changer"
ORDER = 146
CHANGER = "exit_to_garbage_01"
HOM_LINE = re.compile(r"^\* Loading HOM: .*levels\\([^\\]+)\\level\.hom", re.IGNORECASE)
TOUCHED = "failed: the actor touched the level changer "


def run(h, options):
	c = h.scenario_helper("job_common")
	name = "job_changer"
	c.ensure_user_save(h, c.autosave_name())
	h.install_saves({"tas_test_job_chg": "tasdev_bar_south"})
	paths = c.project_files(h, name)
	lines = ["@log job_changer begin", "@timeout 300", "@wait_menu",
		"start server(tas_test_job_chg/single/alife/load) client(localhost)", "@wait_level",
		"tas_editor_new %s level l05_bar current" % name,
		"tas_editor_new job_changer_two level l05_bar current",
		"tas_editor_open %s" % name,
		"tas_editor_dev changer %s" % CHANGER,
		"@wait editor job_done", "tas_editor_job",
		"tas_editor_new job_changer_three level l05_bar newgame",
		"@wait editor job_done", "tas_editor_job",
		"tas_editor_new job_changer_four level l05_bar coords nonsense",
		"@wait editor job_done", "tas_editor_job",
		"disconnect", "@wait_menu", "@log job_changer end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(lines))
	h.write_config(c.OVERRIDES, name)
	before = c.user_files(h)
	result = h.run_game(timeout_s=420)
	after = c.user_files(h)
	for line in result.lines("[tas_editor]"):
		if "job" in line or "created" in line or "changer" in line or line.startswith("[tas_editor] error"):
			h.note(line)

	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	problem = h.run_problem(result)
	check(not problem, "job_changer driver finished", problem)
	printed = [line[len("[tas_editor] job status: "):] for line in result.lines("[tas_editor] job status: ")]
	# The statuses "tas_editor_job" printed, in order: the job's end, then the two refusals.
	reported = [line for i, line in enumerate(printed) if i > 0 and printed[i - 1] == line]
	failed = [s for s in printed if s.startswith("failed: ")]
	check(bool(failed) and failed[0] == TOUCHED + CHANGER and not result.lines("[tas_editor] created"),
		"job_changer the job fails at the level changer", " -> ".join(printed) or "no status line")
	errors = result.lines("[tas_editor] error: ")
	check("[tas_editor] error: a job is already running" in errors
		and any(e.startswith("[tas_editor] error: ") and "start-state job" in e for e in errors),
		"job_changer a second job and a session are refused while the job runs", "; ".join(errors) or "no error line")
	# Each refusal is logged when it is set and again by "tas_editor_job": two distinct ones.
	refusals = list(dict.fromkeys(s for s in printed if s.startswith("refused: ")))
	check(len(refusals) == 2 and "new game" in refusals[0] and len(reported) == 3 and reported[0].startswith(TOUCHED)
		and reported[1] == refusals[0] and reported[2] == refusals[1],
		"job_changer a refusal after a job is the job's status", "printed %s" % printed)
	levels = [m.group(1).lower() for m in (HOM_LINE.match(line) for line in result.log_lines) if m]
	check(bool(levels) and all(l == "l05_bar" for l in levels), "job_changer the game stays on the Bar", "geometry %s" % levels)
	changes = c.untouched(before, after)
	left = [p for p in paths if os.path.exists(p)]
	check(not changes and not left, "job_changer the user's saves untouched", "%s; left %s" % (changes or "nothing changed", left))
	return checks
