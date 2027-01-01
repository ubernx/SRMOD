"""An interrupted job puts the user's file back at the next game start (Task 5 of plan 3, P5).

Two game starts. The first runs the arrival job of job_arrival (base save tasdev_bar_south, the
southern arrival) and is ended by the harness the moment "[tas_editor] job: the level is unloaded for
the level change" is in its log (the job flushes the log there; the engine's "* Game
<user>_autosave.sav is successfully saved" before it is not flushed by itself): the level change has
then written the user's autosave, and the job's copy of it lies aside. The second start only waits for the menu and quits.

Checks: after the first start the autosave differs from the user's and the copy aside exists (<user>_autosave.sav.tas_backup) and holds the
user's bytes; the second start logs "[tas_editor] restored <user>_autosave.sav"; afterwards the
autosave has the user's bytes, size and file time, no copy is left, and every other file of the
user's is untouched. Since Task 21 (finding F1-I3) the start destroys nothing under the user's name: the
file the killed job's engine wrote is kept as <user>_autosave.sav.tas_replaced (checked by its bytes,
then removed by the scenario).

A third start (task 14 of plan 3, finding S4-18) finds the marker of a job for a user who has no all.sav:
the private folder gets an all.sav (the engine's file, as a killed job leaves it) and an empty
all.sav.tas_absent, and the start only waits for the menu and quits. Check: it logs "[tas_editor]
restored all.sav", and afterwards neither all.sav nor the marker exists and no other file of the user's changed;
since Task 21 the engine's all.sav is not deleted but kept as all.sav.tas_replaced (checked, then removed).
"""
import os
import shutil

NAME = "job_recovery"
ORDER = 145
STATUS_LINE = "[tas_editor] job status: changing level"


def read_bytes(path):
	if not os.path.isfile(path):
		return None
	with open(path, "rb") as f:
		return f.read()


def run(h, options):
	c = h.scenario_helper("job_common")
	name = "job_recovery"
	autosave = c.autosave_name() + ".sav"
	path = os.path.join(h.saves_dir(), autosave)
	aside = path + ".tas_backup"
	c.ensure_user_save(h, c.autosave_name())
	c.project_files(h, name)
	replaced = path + ".tas_replaced"
	if replaced not in h._added_files:
		h._added_files.append(replaced)
	if os.path.exists(replaced):
		os.remove(replaced)
	original = read_bytes(path)
	before = c.user_files(h)

	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	lines = ["@log job_recovery begin", "@timeout 300", "@wait_menu",
		"tas_editor_new %s level l05_bar arrival 0 tasdev_bar_south" % name,
		"@wait editor job_done", "@log job_recovery not killed", "@flush", "quit", ""]
	h.install_test(name, "\n".join(lines))
	h.write_config(c.OVERRIDES, name)
	kill_line = "[tas_editor] job: the level is unloaded for the level change"
	first = h.run_game(timeout_s=420, kill_when=kill_line)
	for line in first.lines("[tas_editor]"):
		h.note("first: " + line)
	overwritten = read_bytes(path)
	h.note("job_recovery: the engine had overwritten the user's autosave when the game was ended: %s" % (overwritten != original))
	check(first.killed and STATUS_LINE in first.lines("[tas_editor] job status") and bool(first.lines("* Game %s is successfully saved" % autosave)) and read_bytes(aside) == original
		and overwritten is not None and overwritten != original,
		"job_recovery the game is ended in the middle of the job with the user's autosave aside",
		"killed %s, statuses %s, copy aside %s, autosave changed %s" % (first.killed, c.statuses(first),
		"equal" if read_bytes(aside) == original else ("missing" if read_bytes(aside) is None else "different"), overwritten != original))

	h.install_test(name, "@log job_recovery second\n@wait_menu\n@flush\nquit\n")
	second = h.run_game()
	# The engine's autosave of the killed job is kept under a name of its own (F1-I3): checked, then removed.
	kept = read_bytes(replaced)
	moved_line = "[tas_editor] moved %s aside as %s" % (autosave, os.path.basename(replaced))
	check(kept is not None and kept == overwritten and moved_line in second.lines("[tas_editor] moved"),
		"job_recovery the file under the user's name is kept, not destroyed",
		"kept %s, equals the engine's file %s, lines %s" % (kept is not None, kept == overwritten, second.lines("[tas_editor] moved")))
	if os.path.exists(replaced):
		os.remove(replaced)
	after = c.user_files(h)
	for line in second.lines("[tas_editor]"):
		h.note("second: " + line)
	problem = h.run_problem(second)
	check(not problem, "job_recovery second start finished", problem)
	restored = "[tas_editor] restored %s" % autosave
	changes = c.untouched(before, after)
	check(restored in second.lines("[tas_editor] restored") and read_bytes(path) == original and not os.path.exists(aside) and not changes,
		"job_recovery interrupted job restores the user's file",
		"%s; autosave equals the user's %s; copy left %s; %s" % ("; ".join(second.lines("[tas_editor] restored")) or "no restored line",
		read_bytes(path) == original, os.path.exists(aside), changes or "nothing else changed"))
	checks += run_absent(h, c)
	return checks


def run_absent(h, c):
	"""run_absent_start with an all.sav of the private folder's own (left by a killed game, for example)
	moved aside for the start and put back after it."""
	all_sav = os.path.join(h.saves_dir(), "all.sav")
	marker = all_sav + ".tas_absent"
	aside = all_sav + ".tas_test_aside"
	moved = os.path.isfile(all_sav) and not os.path.exists(marker) and not os.path.exists(aside)
	if moved:
		os.replace(all_sav, aside)
	try:
		return run_absent_start(h, c)
	finally:
		if moved:
			for path in (all_sav, marker):
				if os.path.exists(path):
					os.remove(path)
				if path in h._added_files:
					h._added_files.remove(path)
			os.replace(aside, all_sav)


def run_absent_start(h, c):
	"""A start that finds a ".tas_absent" marker (the user had no all.sav, a job was ended after the
	engine wrote one): the engine's file is removed again, with the marker, before anything else."""
	all_sav = os.path.join(h.saves_dir(), "all.sav")
	marker = all_sav + ".tas_absent"
	replaced = all_sav + ".tas_replaced"
	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	if os.path.exists(all_sav) or os.path.exists(marker):
		check(False, "job_recovery marker start", "the private saves folder has an all.sav or a marker of its own")
		return checks
	before = c.user_files(h)
	# The engine's file as a killed job leaves it, and the marker the job made before the engine wrote it.
	shutil.copyfile(os.path.join(h.find_save("cnpptower"), "cnpptower.sav"), all_sav)
	with open(marker, "wb"):
		pass
	for path in (all_sav, marker, replaced):
		if path not in h._added_files:
			h._added_files.append(path)
	if os.path.exists(replaced):
		os.remove(replaced)
	h.install_test("job_recovery_absent", "@log job_recovery absent\n@wait_menu\n@flush\nquit\n")
	h.write_config(c.OVERRIDES, "job_recovery_absent")
	result = h.run_game()
	with open(os.path.join(h.find_save("cnpptower"), "cnpptower.sav"), "rb") as f:
		engine_file = f.read()
	kept = read_bytes(replaced)
	if os.path.exists(replaced):
		os.remove(replaced)
	after = c.user_files(h)
	for line in result.lines("[tas_editor]"):
		h.note("absent: " + line)
	problem = h.run_problem(result)
	check(not problem, "job_recovery marker start finished", problem)
	changes = c.untouched(before, after)
	check("[tas_editor] restored all.sav" in result.lines("[tas_editor] restored") and not os.path.exists(all_sav)
		and not os.path.exists(marker) and not changes and kept == engine_file
		and "[tas_editor] moved all.sav aside as all.sav.tas_replaced" in result.lines("[tas_editor] moved"),
		"job_recovery an absent-file marker moves the engine's file aside",
		"%s; all.sav exists %s; marker exists %s; kept as all.sav.tas_replaced %s; %s" % ("; ".join(result.lines("[tas_editor] restored")) or "no restored line",
		os.path.exists(all_sav), os.path.exists(marker), kept == engine_file, changes or "nothing else changed"))
	return checks
