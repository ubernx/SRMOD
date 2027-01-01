"""A late way back while another program holds the file under the user's name (fix round 3 of Task 21
of plan 3, the important finding of the second re-review; the marker's variant: fix round 4).

From the job's end on, a way back moves the file found under the user's name aside before it puts the
copy back. When another program holds that file open (without delete sharing), the move aside fails.
Before the repair the helper kept the name it had tried, so every retry once a second logged "moved X
aside as X.tas_replaced" for a file that did not exist, added it to the job's status, rescanned the
saves folder and flushed the log.

First game start, the copy: the arrival job of job_late_putback (base save tasdev_bar_south, the
southern arrival) under the dev switch "tas_editor_dev job_putback_fail 1": the job's ways back fail,
the job is cancelled, its status names the failure. At the line "job_held_putback hold" the harness
writes a new file under the user's autosave name in the test game copy's private saves folder and keeps
it open (Python's open grants no delete sharing), as another program would. The switch goes off; for
about five seconds every retry fails because the file is held. At the line "job_held_putback release"
the harness closes the file, and the retry of the next second completes.

Second game start, the marker: the same job while the private saves folder has no autosave (the
scenario moves the user's autosave to a tas_test name for this start and puts it back afterwards), so
the job leaves "<user>_autosave.sav.tas_absent" and the job's status names that marker. At the line
"job_held_marker hold" the harness holds the file the level change wrote under the name the same way.
When the switch goes off, the late way back removes the marker first and then cannot move the held file
aside. Before the repair the status kept naming the marker that no longer existed.

Checks:
- "job_held_putback driver finished".
- "job_held_putback while the file is held, nothing is named that does not exist and no line repeats":
  between the two lines the log has no "moved" line, no line naming a ".tas_replaced" file, no line
  twice, exactly one job status line (the test's own "tas_editor_job"), which still says
  "<user>_autosave.sav could not be put back (error 32)"; no ".tas_replaced" file exists while the file
  is held; the whole log says "cannot put back <user>_autosave.sav" once.
- "job_held_putback when the file is let go, the way back completes and both files exist": afterwards
  the autosave holds the user's bytes, <user>_autosave.sav.tas_replaced the held file's bytes, no copy
  aside is left, the log says "moved ... aside as <user>_autosave.sav.tas_replaced" and "restored
  <user>_autosave.sav (tried again)", and the last status names the file kept and no failure.
- "job_held_putback user's saves untouched": every file of the user's has the size and time it had
  before (the .tas_replaced file is checked and removed first).
- "job_held_putback marker: driver finished".
- "job_held_putback marker: the job's status names the marker while it exists": the status End wrote
  says "<user>_autosave.sav could not be put back (error 32): its copy lies aside as
  <user>_autosave.sav.tas_absent", and the marker exists at the hold.
- "job_held_putback marker: once the marker is gone, the status names no file that does not exist":
  the marker is gone at the release; between the hold and release lines the log has no "moved" line and
  no editor line other than a status line twice; the last status line there names neither
  ".tas_absent" nor ".tas_replaced" and says "<user>_autosave.sav: the file the job wrote under the
  name could not be moved aside (error 32)"; no ".tas_replaced" file exists while the file is held; the
  whole log says "cannot put back <user>_autosave.sav" once.
- "job_held_putback marker: when the file is let go, it is moved aside and nothing is destroyed":
  afterwards no file lies under the autosave name, <user>_autosave.sav.tas_replaced holds the held
  file's bytes, no marker is left, the log says "moved ... aside as <user>_autosave.sav.tas_replaced"
  and "restored <user>_autosave.sav (tried again)", and the last status names the file kept and no
  failure.
- "job_held_putback marker: user's saves untouched": after the user's autosave is back under its name,
  every file of the user's has the size and time it had before.
"""
import os

NAME = "job_held_putback"
ORDER = 146
NEW_BYTES = b"a newer autosave that another program holds open under the user's name after the job"


def read_bytes(path):
	if not os.path.isfile(path):
		return None
	with open(path, "rb") as f:
		return f.read()


def held_run(h, c, label, name, path):
	"""One game start with the cancelled arrival job and the file under the user's name held from the
	line "<label> hold" to the line "<label> release". Returns the result and what was seen at the hold
	and at the release."""
	replaced = path + ".tas_replaced"
	marker = path + ".tas_absent"
	held = []
	seen = {}

	def hold():
		seen["marker at hold"] = os.path.exists(marker)
		f = open(path, "wb")
		f.write(NEW_BYTES)
		f.flush()
		held.append(f)

	def release():
		seen["replaced while held"] = [p for p in (replaced, replaced + "2") if os.path.exists(p)]
		seen["marker at release"] = os.path.exists(marker)
		while held:
			held.pop().close()

	lines = ["@log %s begin" % label, "@timeout 300", "@wait_menu",
		"tas_editor_dev job_putback_fail 1",
		"tas_editor_new %s level l05_bar arrival 0 tasdev_bar_south" % name,
		"@wait editor job_accept", "tas_editor_job cancel", "@wait editor job_done", "tas_editor_job",
		"@log %s hold" % label, "@flush", "@wait_ms 3000",
		"tas_editor_dev job_putback_fail 0", "@wait_ms 5000", "tas_editor_job",
		"@log %s release" % label, "@flush", "@wait_ms 3000", "tas_editor_job",
		"@log %s end" % label, "@flush", "quit", ""]
	h.install_test(NAME, "\n".join(lines))
	h.write_config(c.OVERRIDES, NAME)
	try:
		result = h.run_game(timeout_s=300, on_line={"[tas_test] %s hold" % label: hold,
			"[tas_test] %s release" % label: release})
	finally:
		while held:
			held.pop().close()
	for line in result.lines("[tas_editor]"):
		if "job" in line or "restored" in line or "aside" in line or line.startswith("[tas_editor] error"):
			h.note(line)
	log = result.log_lines
	start = [i for i, l in enumerate(log) if l.startswith("[tas_test] %s hold" % label)]
	stop = [i for i, l in enumerate(log) if l.startswith("[tas_test] %s release" % label)]
	window = log[start[0] + 1:stop[0]] if start and stop and start[0] < stop[0] else None
	return result, seen, window, start[0] if start else None


def copy_variant(h, c, check):
	name = "job_held"
	autosave = c.autosave_name() + ".sav"
	path = os.path.join(h.saves_dir(), autosave)
	aside = path + ".tas_backup"
	replaced = path + ".tas_replaced"
	c.ensure_user_save(h, c.autosave_name())
	c.project_files(h, name)
	if os.path.exists(aside) or os.path.exists(replaced) or os.path.exists(replaced + "2"):
		check(False, "job_held_putback the private saves folder holds no copy or kept file of the autosave", "found one")
		return
	for extra in (replaced, replaced + "2"):
		if extra not in h._added_files:
			h._added_files.append(extra)
	original = read_bytes(path)
	before = c.user_files(h)
	result, seen, window, _ = held_run(h, c, "job_held_putback", name, path)
	problem = h.run_problem(result)
	check(not problem, "job_held_putback driver finished", problem)

	log = result.log_lines
	failing = "%s could not be put back (error 32)" % autosave
	if window is None:
		check(False, "job_held_putback while the file is held, nothing is named that does not exist and no line repeats",
			"no hold and release lines in the log")
	else:
		editor = [l for l in window if l.startswith("[tas_editor]")]
		named = [l for l in editor if " moved " in l or ".tas_replaced" in l]
		twice = sorted(set(l for l in editor if editor.count(l) > 1))
		states = [m.group(1) for m in (c.STATUS_LINE.match(l) for l in editor) if m]
		said = [l for l in log if l.startswith("[tas_editor] error: cannot put back %s" % autosave)]
		check(not named and not twice and len(states) == 1 and failing in states[0] and ".tas_replaced" not in states[0]
			and not seen.get("replaced while held") and len(said) == 1,
			"job_held_putback while the file is held, nothing is named that does not exist and no line repeats",
			"lines naming a set-aside file %s; lines twice %s; statuses %s; set-aside files while held %s; failure said %s" % (
			named[:3], twice[:3], states[:4], seen.get("replaced while held"), said))
	states = c.statuses(result)
	last = states[-1] if states else ""
	kept = read_bytes(replaced)
	moved = "[tas_editor] moved %s aside as %s" % (autosave, os.path.basename(replaced))
	restored = "[tas_editor] restored %s (tried again)" % autosave
	check(read_bytes(path) == original and kept == NEW_BYTES and not os.path.exists(aside) and not os.path.exists(replaced + "2")
		and result.lines("[tas_editor] moved") == [moved] and restored in result.lines("[tas_editor] restored")
		and last.endswith("kept: %s as %s" % (autosave, os.path.basename(replaced))) and "could not be put back" not in last,
		"job_held_putback when the file is let go, the way back completes and both files exist",
		"autosave is the user's %s, kept file %s, copy left %s, lines %s, last status %r" % (read_bytes(path) == original,
		"the held file" if kept == NEW_BYTES else ("missing" if kept is None else "other bytes"), os.path.exists(aside),
		result.lines("[tas_editor] moved") + result.lines("[tas_editor] restored"), last))
	for extra in (replaced, replaced + "2"):
		if os.path.exists(extra):
			os.remove(extra)
	after = c.user_files(h)
	changes = c.untouched(before, after)
	check(not changes, "job_held_putback user's saves untouched", changes)
	# A failed run leaves the private folder's autosave as it was before the scenario (its bytes and time).
	if original is not None and read_bytes(path) != original:
		with open(path, "wb") as f:
			f.write(original)
		times = before.get(autosave.lower())
		if times:
			os.utime(path, ns=(times[1], times[1]))
	if os.path.exists(aside):
		os.remove(aside)


def marker_variant(h, c, check):
	name = "job_held_m"
	folder = h.saves_dir()
	autosave = c.autosave_name() + ".sav"
	path = os.path.join(folder, autosave)
	marker = path + ".tas_absent"
	aside = path + ".tas_backup"
	replaced = path + ".tas_replaced"
	# The user's autosave waits under a tas_test name during this start, never in the list of files the
	# harness removes: it goes back under its name below, whatever the run did.
	hidden = os.path.join(folder, "tas_test_held_user_autosave.hidden")
	c.ensure_user_save(h, c.autosave_name())
	c.project_files(h, name)
	left = [p for p in (marker, aside, replaced, replaced + "2", hidden) if os.path.exists(p)]
	if left:
		check(False, "job_held_putback marker: the private saves folder holds no copy, marker or kept file of the autosave", ", ".join(left))
		return
	for extra in (marker, replaced, replaced + "2"):
		if extra not in h._added_files:
			h._added_files.append(extra)
	before = c.user_files(h)
	os.replace(path, hidden)
	try:
		marker_checks(h, c, check, autosave, path, marker, replaced, name)
	finally:
		# What lies under the name now is the engine's file or the held one, never the user's: it goes, and
		# the user's autosave comes back under its name (a rename keeps its bytes and time).
		for extra in (path, replaced, replaced + "2", marker):
			if os.path.exists(extra):
				os.remove(extra)
		os.replace(hidden, path)
	after = c.user_files(h)
	changes = c.untouched(before, after)
	check(not changes, "job_held_putback marker: user's saves untouched", changes)


def marker_checks(h, c, check, autosave, path, marker, replaced, name):
	result, seen, window, hold_at = held_run(h, c, "job_held_marker", name, path)
	problem = h.run_problem(result)
	check(not problem, "job_held_putback marker: driver finished", problem)

	log = result.log_lines
	end_failing = "%s could not be put back (error 32): its copy lies aside as %s.tas_absent" % (autosave, autosave)
	end_states = [m.group(1) for m in (c.STATUS_LINE.match(l) for l in (log[:hold_at] if hold_at is not None else [])) if m]
	check(bool(end_states) and end_failing in end_states[-1] and seen.get("marker at hold") is True,
		"job_held_putback marker: the job's status names the marker while it exists",
		"status before the hold %r, marker at the hold %s" % (end_states[-1] if end_states else None, seen.get("marker at hold")))
	gone_failing = "%s: the file the job wrote under the name could not be moved aside (error 32)" % autosave
	if window is None:
		check(False, "job_held_putback marker: once the marker is gone, the status names no file that does not exist",
			"no hold and release lines in the log")
	else:
		editor = [l for l in window if l.startswith("[tas_editor]")]
		# The new status itself says "could not be moved aside": only the log's "moved X aside as" line counts.
		named = [l for l in editor if l.startswith("[tas_editor] moved ") or ".tas_replaced" in l]
		others =[l for l in editor if not c.STATUS_LINE.match(l)]
		twice = sorted(set(l for l in others if others.count(l) > 1))
		states = [m.group(1) for m in (c.STATUS_LINE.match(l) for l in editor) if m]
		last_held = states[-1] if states else ""
		said = [l for l in log if l.startswith("[tas_editor] error: cannot put back %s" % autosave)]
		check(seen.get("marker at release") is False and not named and not twice and gone_failing in last_held
			and ".tas_absent" not in last_held and ".tas_replaced" not in last_held
			and not seen.get("replaced while held") and len(said) == 1,
			"job_held_putback marker: once the marker is gone, the status names no file that does not exist",
			"marker at the release %s; lines naming a set-aside file %s; lines twice %s; statuses %s; set-aside files while held %s; failure said %s" % (
			seen.get("marker at release"), named[:3], twice[:3], states[:4], seen.get("replaced while held"), said))
	states = c.statuses(result)
	last = states[-1] if states else ""
	kept = read_bytes(replaced)
	moved = "[tas_editor] moved %s aside as %s" % (autosave, os.path.basename(replaced))
	restored = "[tas_editor] restored %s (tried again)" % autosave
	check(not os.path.exists(path) and kept == NEW_BYTES and not os.path.exists(marker) and not os.path.exists(replaced + "2")
		and result.lines("[tas_editor] moved") == [moved] and restored in result.lines("[tas_editor] restored")
		and last.endswith("kept: %s as %s" % (autosave, os.path.basename(replaced))) and "could not" not in last,
		"job_held_putback marker: when the file is let go, it is moved aside and nothing is destroyed",
		"file under the name %s, kept file %s, marker left %s, lines %s, last status %r" % (os.path.exists(path),
		"the held file" if kept == NEW_BYTES else ("missing" if kept is None else "other bytes"), os.path.exists(marker),
		result.lines("[tas_editor] moved") + result.lines("[tas_editor] restored"), last))


def run(h, options):
	c = h.scenario_helper("job_common")
	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	copy_variant(h, c, check)
	marker_variant(h, c, check)
	return checks
