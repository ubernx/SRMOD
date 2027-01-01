"""A project from a new game (Task 5 of plan 3, spec 10.3, P6).

The private saves folder gets a stand-in for the user's all.sav when it has none. In the main menu:
"tas_editor_new job_newgame level l01_escape newgame", "@wait editor job_done", "tas_editor_job";
then the new project is opened and the session reaches Edit.

Checks: the job started a new game, the intro was skipped (the job's own line: the harness starts
every game with -nointro, which the job's check comes before), the project is on l01_escape, the
user's all.sav has the size and the time it had before, every other file of the user's is
untouched, and the project opens in Edit.

A second game start (task 14 of plan 3, finding S4-18) runs the same job as job_newgame_absent with
no stand-in: the user has no all.sav. Then all.sav must not exist afterwards and no
"all.sav.tas_absent" marker may be left: the job copied nothing but a marker aside, and the engine's
file of the new game is removed again. The same checks as above, except that "all.sav untouched" is
replaced by "no all.sav and no marker are left".
"""
import os

NAME = "job_newgame"
ORDER = 144


def run(h, options):
	all_sav = os.path.join(h.saves_dir(), "all.sav")
	had_all_sav = os.path.isfile(all_sav)
	checks = run_variant(h, "job_newgame", True)
	if not had_all_sav and os.path.isfile(all_sav):
		os.remove(all_sav)		# the stand-in of the first start: the second one is for a user who has no all.sav
	# An all.sav of the private folder's own (left by a killed game, for example) is moved aside for the
	# second start and put back after it.
	aside = all_sav + ".tas_test_aside"
	if os.path.isfile(all_sav) and not os.path.exists(aside):
		os.replace(all_sav, aside)
	else:
		aside = None
	try:
		if not os.path.isfile(all_sav):
			checks += run_variant(h, "job_newgame_absent", False)
		else:
			checks.append((False, "job_newgame_absent: the private saves folder has an all.sav that could not be moved aside"))
	finally:
		if aside and os.path.isfile(aside) and not os.path.exists(all_sav):
			os.replace(aside, all_sav)
	return checks


def run_variant(h, name, stand_in):
	c = h.scenario_helper("job_common")
	if stand_in:
		c.ensure_user_save(h, "all")
	c.project_files(h, name)
	lines = ["@log %s begin" % name, "@timeout 300", "@wait_menu",
		"tas_editor_new %s level l01_escape newgame" % name,
		"@wait editor job_done", "tas_editor_job"] + c.open_lines(name) + ["@log %s end" % name, "@flush", "quit", ""]
	h.install_test(name, "\n".join(lines))
	h.write_config(c.OVERRIDES, name)
	before = c.user_files(h)
	result = h.run_game(timeout_s=420)
	after = c.user_files(h)
	for line in result.lines("[tas_editor]"):
		if "job" in line or "created" in line or "restored" in line or line.startswith("[tas_editor] error"):
			h.note(line)

	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	c.common_checks(h, result, name, name, before, after, check)
	states = c.statuses(result)
	levels = [line for line in result.lines("[tas_editor] save name=tas_%s " % name)]
	check(states[:3] == ["loading base game", "saving", "done"] and bool(levels) and " level=l01_escape " in levels[-1]
		and len(result.lines("[tas_editor] job: intro skipped")) >= 1,
		"%s project from a new game" % name, "%s; %s; intro lines %d" % (" -> ".join(states), levels[-1] if levels else "no save line",
		len(result.lines("[tas_editor] job: intro skipped"))))
	all_sav = os.path.join(h.saves_dir(), "all.sav")
	if stand_in:
		check("all.sav" in before and before.get("all.sav") == after.get("all.sav")
			and "[tas_editor] restored all.sav" in result.lines("[tas_editor] restored"),
			"%s all.sav untouched" % name, "before %s, after %s; %s" % (before.get("all.sav"), after.get("all.sav"),
			"; ".join(result.lines("[tas_editor] restored")) or "no restored line"))
	else:
		copied = result.lines("[tas_editor] job copied")
		restored = result.lines("[tas_editor] restored")
		check("all.sav" not in before and "all.sav" not in after and not os.path.exists(all_sav)
			and not os.path.exists(all_sav + ".tas_absent") and "[tas_editor] job copied all.sav aside" in copied
			and "[tas_editor] restored all.sav" in restored,
			"%s no all.sav and no marker are left" % name,
			"all.sav exists %s, marker exists %s; %s; %s" % (os.path.exists(all_sav), os.path.exists(all_sav + ".tas_absent"),
			"; ".join(copied) or "no copied line", "; ".join(restored) or "no restored line"))
	return checks
