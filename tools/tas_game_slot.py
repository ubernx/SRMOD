"""One test game at a time on this machine.

Several checkouts run the harness side by side, each with its own game copy and instance name.
The machine cannot run several games smoothly, so every harness takes this slot before it
starts a game and gives it back when the game has ended:

  slot = tas_game_slot.acquire(instance, note)
  ...start the game, wait for its end...
  tas_game_slot.release(slot)

The slot is a named Windows mutex, so it is given back by the system when a harness dies. A
game that outlived its harness is seen through the presence mutex the engine creates for
"-tas_instance <name>" (xr_3da/x_ray.cpp): the next holder waits until no such game is left,
but not for a game that uses no processor time (hung at its start) and not longer than
ORPHAN_MAX_S seconds; then it starts its game anyway. The processor times and the instance
names longer than one character come from wmic; where wmic is missing (recent Windows
versions removed it) only one-character names are seen and every orphan is waited for the
full ORPHAN_MAX_S. The user's own game has no instance name and is never waited for.

Folder SLOT_DIR (outside the checkouts) holds what the harnesses share:
  low_priority.txt   instance names, one per line, whose harnesses let others go first
                     (for at most LOW_PRIORITY_MAX_S seconds per start)
  wait_<instance>_<pid>.txt   a harness that waits with normal priority; refreshed while it waits
"""
import ctypes
import os
import string
import sys
import time

SLOT_DIR = os.environ.get("TAS_GAME_SLOT_DIR", os.path.expanduser(r"~\Documents\stalker-development\tas_game_slot"))
SLOT_MUTEX = "Local\\tas_harness_one_game"
LOW_PRIORITY_MAX_S = 300		# a low priority start competes like any other after this long
ORPHAN_MAX_S = 1500				# a game without a harness is waited for this long, then the wait ends
MARKER_FRESH_S = 30
NOTE_EVERY_S = 60

_WAIT_OBJECT_0 = 0x00000000
_WAIT_ABANDONED = 0x00000080
_WAIT_FAILED = 0xFFFFFFFF
_SYNCHRONIZE = 0x00100000


def _kernel32():
	k = ctypes.windll.kernel32
	k.CreateMutexW.restype = ctypes.c_void_p
	k.CreateMutexW.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_wchar_p]
	k.OpenMutexW.restype = ctypes.c_void_p
	k.OpenMutexW.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_wchar_p]
	k.WaitForSingleObject.restype = ctypes.c_uint32
	k.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
	k.ReleaseMutex.argtypes = [ctypes.c_void_p]
	k.CloseHandle.argtypes = [ctypes.c_void_p]
	return k


def running_instances(names=None):
	"""The instance names of test games that run now.

	Every one-letter or one-digit name is tried, and the longer names given (the harness accepts 1 to
	32 letters, digits and underscores); acquire() gives the names it reads from the games' command
	lines.
	"""
	k = _kernel32()
	found = []
	for name in list(string.ascii_lowercase + string.digits) + sorted(set(names or ()) - set(string.ascii_lowercase + string.digits)):
		handle = k.OpenMutexW(_SYNCHRONIZE, 0, "STALKER-SoC-" + name)
		if handle:
			k.CloseHandle(handle)
			found.append(name)
	return found


def _cpu_time_of_instances():
	"""Processor time used so far by every test game, by instance name; empty when it cannot be read."""
	import re
	import subprocess
	try:
		text = subprocess.run(["wmic", "process", "where", "name='XR_3DA.exe'", "get",
			"CommandLine,KernelModeTime,UserModeTime", "/format:list"],
			stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=20).stdout.decode("ascii", "replace")
	except (OSError, subprocess.SubprocessError):
		return {}
	used = {}
	for block in text.replace("\r", "").split("\n\n"):
		name = re.search(r"-tas_instance\s+(\w+)", block)
		kernel = re.search(r"KernelModeTime=(\d+)", block)
		user = re.search(r"UserModeTime=(\d+)", block)
		if name and kernel and user:
			used[name.group(1)] = used.get(name.group(1), 0) + int(kernel.group(1)) + int(user.group(1))
	return used


_jobs = []		# job objects of the games this harness started; they close when the harness ends


def tie_to_harness(process):
	"""Makes the system end the game when this harness ends, however it ends.

	Without it a harness that is ended from outside (a tool's time limit) leaves its game behind;
	a game that hung at its start then blocks its game copy for good. The game is put into a job
	object with "kill on job close"; the job's only handle is held by this process.
	"""
	try:
		k = ctypes.windll.kernel32

		class _Basic(ctypes.Structure):
			_fields_ = [("PerProcessUserTimeLimit", ctypes.c_longlong), ("PerJobUserTimeLimit", ctypes.c_longlong),
				("LimitFlags", ctypes.c_uint32), ("MinimumWorkingSetSize", ctypes.c_size_t),
				("MaximumWorkingSetSize", ctypes.c_size_t), ("ActiveProcessLimit", ctypes.c_uint32),
				("Affinity", ctypes.c_size_t), ("PriorityClass", ctypes.c_uint32), ("SchedulingClass", ctypes.c_uint32)]

		class _Extended(ctypes.Structure):
			_fields_ = [("BasicLimitInformation", _Basic), ("IoInfo", ctypes.c_ulonglong * 6),
				("ProcessMemoryLimit", ctypes.c_size_t), ("JobMemoryLimit", ctypes.c_size_t),
				("PeakProcessMemoryUsed", ctypes.c_size_t), ("PeakJobMemoryUsed", ctypes.c_size_t)]

		k.CreateJobObjectW.restype = ctypes.c_void_p
		k.CreateJobObjectW.argtypes = [ctypes.c_void_p, ctypes.c_wchar_p]
		k.SetInformationJobObject.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p, ctypes.c_uint32]
		k.AssignProcessToJobObject.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
		job = k.CreateJobObjectW(None, None)
		if not job:
			return False
		info = _Extended()
		info.BasicLimitInformation.LimitFlags = 0x2000		# JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
		if not k.SetInformationJobObject(job, 9, ctypes.byref(info), ctypes.sizeof(info)):		# extended limit information
			return False
		if not k.AssignProcessToJobObject(job, int(process._handle)):
			return False
		_jobs.append(job)
		return True
	except Exception:
		return False


def _low_priority(instance):
	try:
		with open(os.path.join(SLOT_DIR, "low_priority.txt"), encoding="ascii", errors="replace") as f:
			return instance in [line.strip() for line in f if line.strip() and not line.startswith("#")]
	except OSError:
		return False


def _normal_waiters():
	"""Count of harnesses that wait with normal priority (markers refreshed in the last seconds)."""
	count = 0
	try:
		names = os.listdir(SLOT_DIR)
	except OSError:
		return 0
	now = time.time()
	for name in names:
		if not name.startswith("wait_"):
			continue
		path = os.path.join(SLOT_DIR, name)
		try:
			if now - os.path.getmtime(path) <= MARKER_FRESH_S:
				count += 1
			elif now - os.path.getmtime(path) > 600:
				os.remove(path)		# left by a harness that died
		except OSError:
			pass
	return count


def _touch(path):
	try:
		with open(path, "w", encoding="ascii") as f:
			f.write("%d\n" % os.getpid())
	except OSError:
		pass


def acquire(instance, note=None):
	"""Waits until this harness may start a game and returns the slot to pass to release()."""
	say = note if note else (lambda text: None)
	if "unittest" in sys.modules:
		return None		# the harness's own unit tests start no real game and must not wait for one
	try:
		os.makedirs(SLOT_DIR, exist_ok=True)
	except OSError:
		pass
	k = _kernel32()
	handle = k.CreateMutexW(None, 0, SLOT_MUTEX)
	if not handle:
		say("game slot: the mutex could not be created; starting without it")
		return None
	started = time.time()
	last_note = started
	low = _low_priority(instance)
	marker = os.path.join(SLOT_DIR, "wait_%s_%d.txt" % (instance, os.getpid()))
	have = False
	try:
		while not have:
			now = time.time()
			if low and now - started < LOW_PRIORITY_MAX_S and _normal_waiters() > 0:
				time.sleep(3.0)
			else:
				if not low:
					_touch(marker)
				result = k.WaitForSingleObject(handle, 5000)
				have = result in (_WAIT_OBJECT_0, _WAIT_ABANDONED)
				if result == _WAIT_FAILED:
					time.sleep(5.0)		# a failed wait returns at once: the loop must not spin
			if not have and time.time() - last_note >= NOTE_EVERY_S:
				last_note = time.time()
				say("waiting for the game slot for %d s (one test game at a time on this machine; running: %s)"
					% (last_note - started, ",".join(running_instances()) or "none"))
	finally:
		try:
			os.remove(marker)
		except OSError:
			pass
	# A game whose harness died still runs: wait for its end, but not for ever. A game that hangs
	# at its start (the engine's known loader deadlock) uses no processor time and never ends by
	# itself: it is no running game and is not waited for.
	orphan_since = time.time()
	while True:
		before = _cpu_time_of_instances()
		others = [name for name in running_instances(before) if name != instance]
		if not others:
			break
		time.sleep(10.0)
		after = _cpu_time_of_instances()
		others = [name for name in running_instances(set(before) | set(after)) if name != instance]
		if not others:
			break
		if all(name in before and before.get(name) == after.get(name) for name in others):
			say("game slot: test game(s) %s use no processor time (hung at their start, their harness is gone); not waited for"
				% ",".join(others))
			break
		if time.time() - orphan_since >= ORPHAN_MAX_S:
			say("game slot: test game(s) %s still run without a harness after %d s; starting anyway"
				% (",".join(others), ORPHAN_MAX_S))
			break
		if time.time() - last_note >= NOTE_EVERY_S:
			last_note = time.time()
			say("waiting for the test game(s) %s to end (their harness is gone)" % ",".join(others))
		time.sleep(2.0)
	waited = time.time() - started
	if waited >= 5.0:
		say("game slot taken after %d s" % waited)
	return handle


def release(slot):
	"""Gives the slot back. Safe to call with None."""
	if not slot:
		return
	k = _kernel32()
	k.ReleaseMutex(slot)
	k.CloseHandle(slot)
