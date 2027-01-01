"""A project from the current position (Task 5 of plan 3, spec 10.3, P4).

A game runs on the Bar: "start server(tas_test_job_cur/single/alife/load) client(localhost)" (a copy
of tasdev_bar_south), "@wait_level", 100 frames; then "tas_editor_new job_current level l05_bar
current", "@wait editor job_done", "tas_editor_job". The game is left with "disconnect"; the new
project is opened from the menu and the session reaches Edit.

Before it (Task 21, finding F1-M10): "tas_editor_new job_current_c level l05_bar coords 0,0,0,90"
without a base save, 30 frames, "tas_editor_job cancel" (which ends a job that was let through), "@wait
editor job_done", "tas_editor_job": spec 10.3 names a save for a start by
coordinates, and the user's running game is never moved, so it is refused at once.

Checks: a start by coordinates without a base save is refused and no job runs; the job waited for rest and saved without asking for acceptance (an actor at rest moves
nothing, fix round 2); the project save's actor stands within 0.3 m of the
actor of the running game's save (it starts at rest); the project opens in Edit; the user's saves
are untouched.
"""
import os

NAME = "job_current"
ORDER = 143


def run(h, options):
	c = h.scenario_helper("job_common")
	name = "job_current"
	h.install_saves({"tas_test_job_cur": "tasdev_bar_south"})
	c.project_files(h, name)
	lines = ["@log job_current begin", "@timeout 300", "@wait_menu",
		"start server(tas_test_job_cur/single/alife/load) client(localhost)", "@wait_level", "@wait_frames 100",
		"tas_editor_new %s_c level l05_bar coords 0,0,0,90" % name, "@wait_frames 30", "tas_editor_job cancel", "@wait editor job_done", "tas_editor_job",
		"tas_editor_new %s level l05_bar current" % name,
		"@wait editor job_done", "tas_editor_job", "disconnect", "@wait_menu"] + c.open_lines(name) + [
		"@log job_current end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(lines))
	h.write_config(c.OVERRIDES, name)
	before = c.user_files(h)
	result = h.run_game(timeout_s=420)
	after = c.user_files(h)
	for line in result.lines("[tas_editor]"):
		if "job" in line or "created" in line or line.startswith("[tas_editor] error"):
			h.note(line)

	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	c.common_checks(h, result, name, "job_current", before, after, check)
	all_states = c.statuses(result)
	refused = [st for st in all_states if st.startswith("refused: ")]
	check(len(refused) >= 1 and "needs a base save" in refused[0] and not result.lines("[tas_editor] job job_current_c "),
		"job_current a start by coordinates without a base save is refused, the running game is not moved", " -> ".join(all_states))
	states = [st for st in all_states if not st.startswith("refused: ")]
	source = c.save_position(result, "tas_test_job_cur")
	position = c.save_position(result, "tas_" + name)
	check(states[:3] == ["waiting for the actor to rest", "saving", "done"] and source is not None and position is not None
		and c.distance(source, position) <= 0.3,
		"job_current project from the current position", "%s; running game's save %s, project save %s" % (" -> ".join(states), source, position))
	return checks
