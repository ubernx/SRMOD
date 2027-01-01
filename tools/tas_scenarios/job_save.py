"""A project from an existing save (Task 5 of plan 3, spec 10.3, P2).

In the main menu: "tas_editor_new job_save level l05_bar save tas_test_job_bar" (a copy of
tasdev_bar_south), "@wait editor job_done", "tas_editor_job"; then the new project is opened and the
session reaches Edit, which proves the save boots and the start zone matches.

Checks: the job is done; the script exists and the project is ready; the project save's actor is
where the source save's actor is (the copy); it opens in Edit;
the user's saves are untouched.
"""
import os

NAME = "job_save"
ORDER = 140


def run(h, options):
	c = h.scenario_helper("job_common")
	name = "job_save"
	h.install_saves({"tas_test_job_bar": "tasdev_bar_south"})
	c.project_files(h, name)
	lines = ["@log job_save begin", "@timeout 240", "@wait_menu",
		"tas_editor_new %s level l05_bar save tas_test_job_bar" % name,
		"@wait editor job_done", "tas_editor_job"] + c.open_lines(name) + ["@log job_save end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(lines))
	h.write_config(c.OVERRIDES, name)
	before = c.user_files(h)
	result = h.run_game()
	after = c.user_files(h)
	for line in result.lines("[tas_editor]"):
		if "job" in line or "created" in line or line.startswith("[tas_editor] error"):
			h.note(line)

	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	created = c.common_checks(h, result, name, "job_save", before, after, check)
	source = c.save_position(result, "tas_test_job_bar")
	target = c.save_position(result, "tas_" + name)
	check(source is not None and target is not None and c.distance(source, target) < 0.001 and created is not None,
		"job_save project from an existing save", "source %s, project save %s, %s" % (source, target, created.group(0) if created else "no created line"))
	return checks
