"""A way back that is tried again after the job's end destroys nothing (fix round 1 of Task 21 of plan 3,
the controller's ruling on the review's first important finding).

Only while the job runs may a way back replace or delete the file under the user's name (the engine
has just written it, and the guards keep every other writer out). From the job's end on, every retry
goes the game start's way: a file found under the name is moved to "<name>.sav.tas_replaced[N]" before
the copy is put back (and a marker moves the file aside instead of deleting it).

One game start with the arrival job of job_arrival (base save tasdev_bar_south, the southern arrival)
and the dev switch "tas_editor_dev job_putback_fail 1", under which every way back of the job fails as
if another program held the file: the way back right after the level change fails, the job waits for
acceptance and is cancelled, its way back at the end fails too and the status says so. Then the test
logs "job_late_putback write" and waits; at that line the harness writes a new file under the user's
autosave name (as the user's own game would at the next level change). The switch goes off, the retry
of the next second succeeds, and the game quits.

Checks:
- "job_late_putback the way back fails during the job and the status says so": the status after the
  cancel reads "cancelled; <user>_autosave.sav could not be put back (error 32): ... is tried again".
- "job_late_putback a file written under the name after the job's end is kept, and the copy is back":
  afterwards the autosave holds the user's bytes, <user>_autosave.sav.tas_replaced holds the new file's
  bytes, no copy aside is left, the log says "moved <user>_autosave.sav aside as
  <user>_autosave.sav.tas_replaced" and "restored <user>_autosave.sav (tried again)", and the last status
  names the file kept. Before the repair the retry moved the copy over the new file: it was gone.
- "job_late_putback user's saves untouched": every file of the user's has the size and time it had
  before (the .tas_replaced file is checked and removed first).
"""
import os

NAME = "job_late_putback"
ORDER = 146
NEW_BYTES = b"a newer autosave that the user's own game wrote under the name after the job"


def read_bytes(path):
	if not os.path.isfile(path):
		return None
	with open(path, "rb") as f:
		return f.read()


def run(h, options):
	c = h.scenario_helper("job_common")
	name = "job_late"
	autosave = c.autosave_name() + ".sav"
	path = os.path.join(h.saves_dir(), autosave)
	aside = path + ".tas_backup"
	replaced = path + ".tas_replaced"
	c.ensure_user_save(h, c.autosave_name())
	c.project_files(h, name)
	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	if os.path.exists(aside) or os.path.exists(replaced) or os.path.exists(replaced + "2"):
		check(False, "job_late_putback the private saves folder holds no copy or kept file of the autosave", "found one")
		return checks
	for extra in (replaced, replaced + "2"):
		if extra not in h._added_files:
			h._added_files.append(extra)
	original = read_bytes(path)
	before = c.user_files(h)

	def write_new():
		with open(path, "wb") as f:
			f.write(NEW_BYTES)

	lines = ["@log job_late_putback begin", "@timeout 300", "@wait_menu",
		"tas_editor_dev job_putback_fail 1",
		"tas_editor_new %s level l05_bar arrival 0 tasdev_bar_south" % name,
		"@wait editor job_accept", "tas_editor_job cancel", "@wait editor job_done", "tas_editor_job",
		"@log job_late_putback write", "@flush", "@wait_ms 3000",
		"tas_editor_dev job_putback_fail 0", "@wait_ms 3000", "tas_editor_job",
		"@log job_late_putback end", "@flush", "quit", ""]
	h.install_test(NAME, "\n".join(lines))
	h.write_config(c.OVERRIDES, NAME)
	result = h.run_game(timeout_s=420, on_line={"[tas_test] job_late_putback write": write_new})
	for line in result.lines("[tas_editor]"):
		if "job" in line or "restored" in line or "aside" in line or line.startswith("[tas_editor] error"):
			h.note(line)
	problem = h.run_problem(result)
	check(not problem, "job_late_putback driver finished", problem)
	states = c.statuses(result)
	cancelled = [s for s in states if s.startswith("cancelled")]
	check(bool(cancelled) and "%s could not be put back (error 32)" % autosave in cancelled[0] and cancelled[0].endswith("is tried again"),
		"job_late_putback the way back fails during the job and the status says so", " -> ".join(states) or "no status line")
	kept = read_bytes(replaced)
	moved = "[tas_editor] moved %s aside as %s" % (autosave, os.path.basename(replaced))
	restored = "[tas_editor] restored %s (tried again)" % autosave
	last = states[-1] if states else ""
	check(read_bytes(path) == original and kept == NEW_BYTES and not os.path.exists(aside) and moved in result.lines("[tas_editor] moved")
		and restored in result.lines("[tas_editor] restored") and last.endswith("kept: %s as %s" % (autosave, os.path.basename(replaced))),
		"job_late_putback a file written under the name after the job's end is kept, and the copy is back",
		"autosave is the user's %s, kept file %s, copy left %s, lines %s, last status %r" % (read_bytes(path) == original,
		"the new file" if kept == NEW_BYTES else ("missing" if kept is None else "other bytes"), os.path.exists(aside),
		result.lines("[tas_editor] moved") + result.lines("[tas_editor] restored"), last))
	if os.path.exists(replaced):
		os.remove(replaced)
	after = c.user_files(h)
	changes = c.untouched(before, after)
	check(not changes, "job_late_putback user's saves untouched", changes)
	# A failed run leaves the private folder's autosave as it was before the scenario (its bytes and time).
	if original is not None and read_bytes(path) != original:
		with open(path, "wb") as f:
			f.write(original)
		times = before.get(autosave.lower())
		if times:
			os.utime(path, ns=(times[1], times[1]))
	if os.path.exists(aside):
		os.remove(aside)
	return checks
