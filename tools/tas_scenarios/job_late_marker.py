"""The late way back of a marker, and the job's last status while a copy is found gone and another way
back still fails (fix round 2 of Task 21 of plan 3, two minor findings of the re-review).

From the job's end on, a way back destroys nothing: a marker (the user had no such file) is removed and
the file the engine wrote under the name is moved to "<name>.sav.tas_replaced" instead of being
deleted. The job's last status keeps saying which way back still fails when another copy is found gone
later.

One game start with an arrival job from a new game ("tas_editor_new job_late_m level l05_bar arrival 0
*new"): the job copies the user's autosave aside (a stand-in when the private saves folder has none)
and, because the private folder has no all.sav, leaves a marker for the new game's all.sav. The dev
switch "tas_editor_dev job_putback_fail 1" makes every way back fail. The job waits for acceptance and
is cancelled; both ways back fail. At the line "job_late_marker gone" the harness removes the
autosave's copy aside (another game's start would have taken it); the next retry finds it gone while
all.sav still fails. Then the switch goes off, and the retry removes the marker and moves the new
game's all.sav aside.

Checks:
- "job_late_marker driver finished".
- "job_late_marker a copy found gone later keeps the failing way back in the status": the status after
  the removal says "the copy of <user>_autosave.sav aside was gone later" and still "all.sav could not
  be put back (error 32) ... is tried again".
- "job_late_marker a marker's late way back moves the engine's file aside": afterwards no all.sav and
  no all.sav.tas_absent exist, all.sav.tas_replaced does, the log says "moved all.sav aside as
  all.sav.tas_replaced" and "restored all.sav (tried again)", and the last status says the files were
  put back later and names all.sav.tas_replaced, the gone copy still named.
- "job_late_marker user's saves untouched": after the scenario put back the autosave whose copy it
  removed and removed all.sav.tas_replaced, every file of the user's has the size and time it had.
"""
import os

NAME = "job_late_marker"
ORDER = 146


def read_bytes(path):
	if not os.path.isfile(path):
		return None
	with open(path, "rb") as f:
		return f.read()


def run(h, options):
	c = h.scenario_helper("job_common")
	name = "job_late_m"
	folder = h.saves_dir()
	autosave = c.autosave_name() + ".sav"
	auto_path = os.path.join(folder, autosave)
	auto_copy = auto_path + ".tas_backup"
	all_path = os.path.join(folder, "all.sav")
	marker = all_path + ".tas_absent"
	all_kept = all_path + ".tas_replaced"
	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	if os.path.exists(all_path):
		check(False, "job_late_marker the private saves folder holds no all.sav", "it does: the marker case needs none")
		return checks
	left = [p for p in (auto_copy, marker, all_kept, all_kept + "2", auto_path + ".tas_replaced") if os.path.exists(p)]
	if left:
		check(False, "job_late_marker the private saves folder holds no copy or kept file of the job's saves", ", ".join(left))
		return checks
	c.ensure_user_save(h, c.autosave_name())
	c.project_files(h, name)
	for extra in (auto_copy, marker, all_path, all_kept, all_kept + "2", auto_path + ".tas_replaced"):
		if extra not in h._added_files:
			h._added_files.append(extra)
	original = read_bytes(auto_path)
	before = c.user_files(h)

	def remove_copy():
		if os.path.exists(auto_copy):
			os.remove(auto_copy)

	lines = ["@log job_late_marker begin", "@timeout 400", "@wait_menu",
		"tas_editor_dev job_putback_fail 1",
		"tas_editor_new %s level l05_bar arrival 0 *new" % name,
		"@wait editor job_accept", "tas_editor_job cancel", "@wait editor job_done", "tas_editor_job",
		"@log job_late_marker gone", "@flush", "@wait_ms 3000", "tas_editor_job",
		"@log job_late_marker putback", "tas_editor_dev job_putback_fail 0", "@wait_ms 3000", "tas_editor_job",
		"@log job_late_marker end", "@flush", "quit", ""]
	h.install_test(NAME, "\n".join(lines))
	h.write_config(c.OVERRIDES, NAME)
	result = h.run_game(timeout_s=480, on_line={"[tas_test] job_late_marker gone": remove_copy})
	for line in result.lines("[tas_editor]"):
		if "job" in line or "restored" in line or "aside" in line or line.startswith("[tas_editor] error"):
			h.note(line)
	problem = h.run_problem(result)
	check(not problem, "job_late_marker driver finished", problem)
	states = c.statuses(result)
	gone_text = "the copy of %s aside was gone later" % autosave
	after_gone = [s for s in states if gone_text in s]
	check(bool(after_gone) and "all.sav could not be put back (error 32)" in after_gone[0] and "tried again" in after_gone[0],
		"job_late_marker a copy found gone later keeps the failing way back in the status", " -> ".join(states) or "no status line")
	last = states[-1] if states else ""
	moved = "[tas_editor] moved all.sav aside as all.sav.tas_replaced"
	restored = "[tas_editor] restored all.sav (tried again)"
	check(not os.path.exists(all_path) and not os.path.exists(marker) and os.path.isfile(all_kept) and moved in result.lines("[tas_editor] moved")
		and restored in result.lines("[tas_editor] restored") and "put back later" in last and "all.sav as all.sav.tas_replaced" in last and gone_text in last,
		"job_late_marker a marker's late way back moves the engine's file aside",
		"all.sav %s, marker %s, kept %s, lines %s, last status %r" % (os.path.exists(all_path), os.path.exists(marker), os.path.isfile(all_kept),
		result.lines("[tas_editor] moved") + result.lines("[tas_editor] restored"), last))
	# The autosave's copy was removed by the scenario: the file the job's level change wrote stays under
	# the name, as the way back leaves it. The scenario puts the stand-in's bytes and time back.
	if original is not None and read_bytes(auto_path) != original:
		with open(auto_path, "wb") as f:
			f.write(original)
		times = before.get(autosave.lower())
		if times:
			os.utime(auto_path, ns=(times[1], times[1]))
	for path in (all_kept, marker, auto_copy):
		if os.path.exists(path):
			os.remove(path)
	after = c.user_files(h)
	changes = c.untouched(before, after)
	check(not changes, "job_late_marker user's saves untouched", changes)
	return checks
