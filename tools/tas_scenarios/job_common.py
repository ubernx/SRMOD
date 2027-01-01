"""Shared parts of the start-state job scenarios (Task 5 of plan 3): not a scenario itself.

A job scenario installs nothing but its test file and, when the private saves folder has none, two
stand-ins for the user's own saves that a job makes the engine overwrite: <user>_autosave (a copy of
cnpptower with an old file time) and all.sav (likewise). It removes the new project's script and
save before and after the run. "Untouched" is proved by the size and the file time of every file of
the saves folder whose name does not start with tas_, taken before and after the run; a copy that a
job left aside (".tas_backup", ".tas_absent") would show up there as a new file.
"""
import math
import os
import re
import shutil

OLD_TIME = 1104537600		# 2005-01-01 00:00:00 UTC: a stand-in's file time, unlike anything a game writes now

OVERRIDES = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "0",
	"tas_replayer_saveloaded_default": "0",
	"tas_lockstep": "0",
	"tas_strafebot": "0",
}

STATUS_LINE = re.compile(r"^\[tas_editor\] job status: (.*)$")
CREATED_LINE = re.compile(r"^\[tas_editor\] created (\S+) save=(\S+) start_zone=(.*) autostart=(\S+)")
SAVE_LINE = re.compile(r"^\[tas_editor\] save name=(\S+) valid=(\d) level=(\S+) pos=([-0-9.]+),([-0-9.]+),([-0-9.]+) ")
PROJECT_LINE = re.compile(r"^\[tas_editor\] project key=(\S+) status=(\S+) save=(\S+) level=(\S+) ")
ARRIVAL_LINE = re.compile(r"^\[tas_editor\] arrival level=(\S+) from=(\S+) changer=(\S+) pos=([-0-9.]+),([-0-9.]+),([-0-9.]+) .* index=(\d+)$")


def user_name():
	return os.environ.get("USERNAME", "").lower()


def autosave_name():
	return "%s_autosave" % user_name()


def user_files(h):
	"""{file name: (size, mtime_ns)} of every file of the saves folder that does not start with tas_."""
	out = {}
	folder = h.saves_dir()
	if os.path.isdir(folder):
		for name in os.listdir(folder):
			path = os.path.join(folder, name)
			if os.path.isfile(path) and not name.lower().startswith("tas_"):
				status = os.stat(path)
				out[name.lower()] = (status.st_size, status.st_mtime_ns)
	return out


def untouched(before, after):
	"""An empty string when both snapshots are equal, else what differs."""
	changes = []
	for name in sorted(set(before) | set(after)):
		if before.get(name) != after.get(name):
			changes.append("%s %s -> %s" % (name, before.get(name), after.get(name)))
	return "; ".join(changes)


def ensure_user_save(h, name):
	"""A stand-in for the user's save <name> when the private folder has none; cleanup() removes it."""
	folder = h.saves_dir()
	target = os.path.join(folder, name + ".sav")
	if os.path.isfile(target):
		return
	shutil.copyfile(os.path.join(h.find_save("cnpptower"), "cnpptower.sav"), target)
	os.utime(target, (OLD_TIME, OLD_TIME))
	if target not in h._added_files:
		h._added_files.append(target)


def project_files(h, name):
	"""The files a job for the project <name> writes: its script and its save. They are removed now and by cleanup()."""
	paths = [os.path.join(h.APPDATA, "tas_scripts", name + ".ltx")]
	paths += [os.path.join(h.saves_dir(), "tas_%s%s" % (name, extension)) for extension in (".sav", ".dds")]
	h.make_dirs(os.path.join(h.APPDATA, "tas_scripts"))
	for path in paths:
		if os.path.exists(path):
			os.remove(path)
		if path not in h._added_files:
			h._added_files.append(path)
	return paths


def open_lines(name):
	"""Test lines that open the new project and wait for Edit: the save boots and the start matches."""
	return ["tas_editor_saves", "tas_editor_projects", "tas_editor_open %s" % name, "@wait editor edit",
		"tas_editor_dump", "tas_editor_close", "@wait_menu"]


def statuses(result):
	return [m.group(1) for m in (STATUS_LINE.match(line) for line in result.lines("[tas_editor] job status")) if m]


def save_position(result, save):
	"""The position the last tas_editor_saves listing gives for that save, or None."""
	found = None
	for line in result.lines("[tas_editor] save name="):
		m = SAVE_LINE.match(line)
		if m and m.group(1) == save:
			found = (float(m.group(4)), float(m.group(5)), float(m.group(6)))
	return found


def project_status(result, key):
	found = None
	for line in result.lines("[tas_editor] project key="):
		m = PROJECT_LINE.match(line)
		if m and m.group(1) == key:
			found = m.group(2)
	return found


def opened(result, name):
	"""The session opened the project and reached Edit."""
	return any(line.startswith("[tas_editor] open %s " % name) for line in result.lines("[tas_editor] open")) \
		and any(line.startswith("[tas_editor] state=edit script=%s " % name) for line in result.lines("[tas_editor] state="))


def common_checks(h, result, name, label, before, after, check):
	"""The checks every job scenario makes: the job is done, the script and the save exist, the project
	opens in Edit, and the user's files are untouched."""
	problem = h.run_problem(result)
	check(not problem, "%s driver finished" % label, problem)
	states = statuses(result)
	check(bool(states) and states[-1] == "done", "%s job done" % label, " -> ".join(states) or "no status line")
	created = [m for m in (CREATED_LINE.match(line) for line in result.lines("[tas_editor] created")) if m and m.group(1) == name]
	script = os.path.join(h.APPDATA, "tas_scripts", name + ".ltx")
	check(bool(created) and os.path.isfile(script) and project_status(result, name) == "ready",
		"%s script written, project ready" % label, "%s; file %s; status %s" % (
			created[0].group(0) if created else "no created line", os.path.isfile(script), project_status(result, name)))
	check(opened(result, name), "%s the new project opens in Edit" % label, "; ".join(result.lines("[tas_editor] state=")) or "no dump")
	changes = untouched(before, after)
	check(not changes, "%s user's saves untouched" % label, changes)
	return created[0] if created else None


def horizontal(a, b):
	return math.hypot(a[0] - b[0], a[2] - b[2])


def distance(a, b):
	return math.sqrt(sum((a[i] - b[i]) ** 2 for i in range(3)))
