"""A project from an arrival point (Task 5 of plan 3, spec 10.3, P5).

The private saves folder gets a stand-in for the user's autosave when it has none. In the main
menu: "tas_editor_arrivals l05_bar" (stable order: the southern arrival, from l02_garbage, is index
0), "tas_editor_new job_arrival_x level l05_bar arrival exit_to_bar_01 tasdev_bar_south" (refused:
three changers into the Bar share that name), then "tas_editor_new job_arrival level l05_bar
arrival 0 tasdev_bar_south", "@wait editor job_accept", "tas_editor_job", "tas_editor_job accept",
"@wait editor job_done", "tas_editor_job"; then the new project is opened and the session reaches Edit.

Before it the base game "<user>_quicksave" and "<user>_autosave" are refused with the sentence of every
other refusal of them (task 13). Checks: the ambiguous name is refused with the list; index 0 is the southern arrival; the job ran
through "loading base game", "changing level", "waiting for the actor to rest", "waiting for
acceptance: ...", "saving" and "done" (fix round 2); the project save's actor stands
within 0.5 m of the arrival's position; the user's autosave has the size and the time it had before
(and every other file of the user's is untouched); the project opens in Edit.
"""
import os

NAME = "job_arrival"
ORDER = 141
SOUTH = "l02_garbage"


def test_lines(c, name):
	return ["@log job_arrival begin", "@timeout 300", "@wait_menu",
		"tas_editor_arrivals l05_bar",
		"tas_editor_new %s_q level l05_bar arrival 0 %s_quicksave" % (name, c.user_name()),
		"tas_editor_new %s_q level l05_bar arrival 0 %s" % (name, c.autosave_name()),
		"tas_editor_new %s_x level l05_bar arrival exit_to_bar_01 tasdev_bar_south" % name,
		"tas_editor_new %s level l05_bar arrival 0 tasdev_bar_south" % name,
		"@wait editor job_accept", "tas_editor_job", "tas_editor_job accept",
		"@wait editor job_done", "tas_editor_job"]


def run(h, options):
	c = h.scenario_helper("job_common")
	name = "job_arrival"
	c.ensure_user_save(h, c.autosave_name())
	c.project_files(h, name)
	c.project_files(h, name + "_x")
	c.project_files(h, name + "_q")
	lines = test_lines(c, name) + c.open_lines(name) + ["@log job_arrival end", "@flush", "quit", ""]
	h.install_test(name, "\n".join(lines))
	h.write_config(c.OVERRIDES, name)
	before = c.user_files(h)
	result = h.run_game(timeout_s=420)
	after = c.user_files(h)
	for line in result.lines("[tas_editor]"):
		if "job" in line or "created" in line or "restored" in line or "aside" in line or line.startswith(("[tas_editor] error", "[tas_editor] arrival ")):
			h.note(line)

	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	refused = [line for line in result.lines("[tas_editor] error:") if "quicksave and autosave are refused" in line]
	check(refused == ["[tas_editor] error: save '%s_quicksave' cannot be used (quicksave and autosave are refused)" % c.user_name(),
			"[tas_editor] error: save '%s' cannot be used (quicksave and autosave are refused)" % c.autosave_name()],
		"job_arrival the quicksave and the autosave are refused as the base game", "; ".join(refused) or "no error line")
	errors = [line for line in result.lines("[tas_editor] error:") if "exit_to_bar_01" in line]
	check(len(errors) == 1 and "give the index" in errors[0] and errors[0].count("index ") == 3,
		"job_arrival a changer name shared by three arrivals is refused with the list", "; ".join(errors) or "no error line")
	arrivals = [m for m in (c.ARRIVAL_LINE.match(line) for line in result.lines("[tas_editor] arrival ")) if m]
	first = [m for m in arrivals if m.group(7) == "0"]
	check(bool(first) and first[0].group(2) == SOUTH, "job_arrival index 0 is the southern arrival",
		first[0].group(0) if first else "no arrival lines")
	created = c.common_checks(h, result, name, "job_arrival", before, after, check)
	states = c.statuses(result)
	# The refused ambiguous request is the status before the job (a refusal is the job's status when
	# no job runs, fix round 1); the job's own steps follow it.
	steps = [state for state in states if not state.startswith("refused: ")]
	steps = [s for i, s in enumerate(steps) if i == 0 or steps[i - 1] != s]	# "tas_editor_job" prints the status again
	check(len(states) > len(steps) and states[0].startswith("refused: ")
		and [s.split(":")[0] for s in steps[:6]] == ["loading base game", "changing level", "waiting for the actor to rest",
		"waiting for acceptance", "saving", "done"], "job_arrival the job's steps",
		" -> ".join(states))
	arrival = tuple(float(first[0].group(i)) for i in (4, 5, 6)) if first else None
	position = c.save_position(result, "tas_" + name)
	check(arrival is not None and position is not None and c.distance(arrival, position) <= 0.5,
		"job_arrival project from an arrival point", "arrival %s, project save %s" % (arrival, position))
	autosave = c.autosave_name() + ".sav"
	check(autosave in before and before.get(autosave) == after.get(autosave)
		and any(line == "[tas_editor] restored %s" % autosave for line in result.lines("[tas_editor] restored")),
		"job_arrival user autosave untouched", "before %s, after %s; %s" % (before.get(autosave), after.get(autosave),
		"; ".join(result.lines("[tas_editor] restored")) or "no restored line"))
	return checks
