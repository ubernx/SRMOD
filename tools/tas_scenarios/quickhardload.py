"""The console command quickhardload (plan 2026-11-26-quickhardload).

quickhardload [save_name] full-loads the save, pauses on the first frame of the level, on the next frame
unpauses, saves to <user>_quicksave and loads it. That save is written before the actor binder's first
update, so the space restrictors near the actor keep empty logic headers: the "hard reload" state, which
persists through later saves. tools/sav_probe.py reads that state from a save (empty_ids()).

The save is the user's radarraw (install_user_save, the user's folder is only read) as tas_test_hr; without
it the harness's tasdev_bar_south (a NOTE: then the counts are not the Radar's 86). A private
<user>_quicksave.sav from earlier is moved aside for the run and put back afterwards; the saves the runs
write are removed.

Game 1 (pinned values: replayer off, lockstep 0): full load, a control save, quickhardload tas_test_hr, a
save after it, then quickhardload of a missing save (refused). Game 2 (tas_replayer 1,
tas_replayer_saveloaded_default 0): quickhardload inside a tas_replayer_exec script with a srm_timer_dump
cell after it, then a save.

Checks:
- both runs complete (driver done, exit code 0, not killed);
- game 1: the four "* quickhardload:" lines of a good run in order and no "! quickhardload aborted";
- the control save has no empty restrictor; the private quicksave has some; the after-save has the
  quicksave's empty id set;
- game 1: the refusal for the missing save;
- game 2: the "[srm_timer] dump" line tagged hr_cell comes after "* quickhardload: done", and its empty id
  set equals game 1's.
NOTE lines: the empty counts (86 expected with radarraw) and the number of xrLUA.dll exception lines (a
known caught exception at the disconnect of a hard-reloaded world).
"""
import glob
import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import sav_probe  # noqa: E402

NAME = "quickhardload"
ORDER = 213

SAVE = "tas_test_hr"
GAME_TIMEOUT_S = 300
LOAD = "start server(%s/single/alife/load) client(localhost)" % SAVE

GOOD_LINES = ("* quickhardload: full load of '%s'" % SAVE, "* quickhardload: paused on the first frame of the level",
	"* quickhardload: loading '", "* quickhardload: done")
REFUSAL = "! quickhardload refused: cannot find saved game 'tas_test_no_such_save'"
ABORTED = "! quickhardload aborted"
DUMP = "[srm_timer] dump tag=hr_cell"
RUN_SAVES = ("tas_test_hr_ctrl", "tas_test_hr_after", "tas_test_hr_after2")

TEXT1 = ["@timeout %d" % (GAME_TIMEOUT_S - 100), "@wait_menu", LOAD, "@wait_level", "@wait_ms 3000",
	"save tas_test_hr_ctrl", "quickhardload " + SAVE, "@wait_level", "@wait_ms 3000", "save tas_test_hr_after",
	"quickhardload tas_test_no_such_save", "@wait_frames 60", "@flush", "quit", ""]
TEXT2 = ["@timeout %d" % (GAME_TIMEOUT_S - 100), "@wait_menu", LOAD, "@wait_level", "@wait_ms 3000",
	'tas_replayer_exec "quickhardload %s;srm_timer_dump hr_cell;"' % SAVE, "@wait_level", "@wait_ms 3000",
	"save tas_test_hr_after2", "@wait_frames 60", "@flush", "quit", ""]


def quicksaves(h):
	return glob.glob(os.path.join(h.saves_dir(), "*_quicksave.*"))


def lines_in_order(log_lines, wanted):
	"""TRUE when every wanted text appears in a log line, in the given order."""
	at = 0
	for line in log_lines:
		if at < len(wanted) and wanted[at] in line:
			at += 1
	return at == len(wanted)


def first_index(log_lines, text):
	for index, line in enumerate(log_lines):
		if text in line:
			return index
	return -1


def probe_empty(path):
	"""The empty-header restrictor id set of a save, or None when it is missing or unreadable."""
	if not os.path.isfile(path):
		return None
	try:
		return sav_probe.empty_ids(sav_probe.probe(path))
	except Exception as error:  # a broken save is a failed check, not a crash of the scenario
		print("NOTE cannot probe %s: %s" % (path, error), flush=True)
		return None


def remove_run_saves(h):
	for name in RUN_SAVES:
		for ext in (".sav", ".dds"):
			path = os.path.join(h.saves_dir(), name + ext)
			if os.path.isfile(path):
				os.remove(path)
	for path in quicksaves(h):
		os.remove(path)


def finished(result):
	return result.driver_finished() and not result.killed and result.exit_code == 0


def run(h, options):
	checks = []
	try:
		h.install_user_save("radarraw", SAVE)
		radar = True
	except FileNotFoundError:
		h.install_saves({SAVE: "tasdev_bar_south"})
		radar = False
		print("NOTE the user's radarraw save is missing: tas_test_hr is tasdev_bar_south, the counts are not the Radar's", flush=True)

	os.makedirs(h.saves_dir(), exist_ok=True)
	aside = tempfile.mkdtemp(prefix="tas_hr_aside_")
	moved = []
	for path in quicksaves(h):
		target = os.path.join(aside, os.path.basename(path))
		shutil.move(path, target)
		moved.append((target, path))
	try:
		# Game 1: replayer off, lockstep 0 (the pinned values).
		h.install_test("quickhardload_1", "\n".join(TEXT1))
		h.write_config({}, "quickhardload_1")
		r1 = h.run_game(timeout_s=GAME_TIMEOUT_S)
		ok1 = finished(r1)
		checks.append((ok1, "game 1 completes (driver done %s, killed %s, exit %s)" % (r1.driver_finished(), r1.killed, r1.exit_code)))
		log1 = r1.log_lines
		checks.append((lines_in_order(log1, GOOD_LINES) and first_index(log1, ABORTED) < 0,
			"game 1: the four quickhardload lines of a good run in order, no abort"))
		checks.append((first_index(log1, REFUSAL) >= 0, "game 1: refusal for a missing save"))
		ctrl = probe_empty(os.path.join(h.saves_dir(), "tas_test_hr_ctrl.sav"))
		qs_files = [p for p in quicksaves(h) if p.lower().endswith(".sav")]
		quick = probe_empty(qs_files[0]) if qs_files else None
		after = probe_empty(os.path.join(h.saves_dir(), "tas_test_hr_after.sav"))
		checks.append((ctrl is not None and len(ctrl) == 0, "control save has no empty restrictor (%s)" % (None if ctrl is None else len(ctrl))))
		checks.append((quick is not None and len(quick) > 0, "the private quicksave has empty restrictors (%s)" % (None if quick is None else len(quick))))
		checks.append((after is not None and quick is not None and after == quick, "the after-save keeps the quicksave's empty id set"))
		print("NOTE empty restrictors: control %s, quicksave %s, after %s (86 expected with radarraw; radarraw used: %s)" % (
			None if ctrl is None else len(ctrl), None if quick is None else len(quick), None if after is None else len(after), radar), flush=True)
		print("NOTE game 1: %d xrLUA.dll exception lines (known, caught at the disconnect of a hard-reloaded world)" % sum(
			1 for line in log1 if "xrLUA.dll" in line), flush=True)
		remove_run_saves(h)

		# Game 2: the command as a script cell under the replayer.
		h.install_test("quickhardload_2", "\n".join(TEXT2))
		h.write_config({"tas_replayer": "1", "tas_replayer_saveloaded_default": "0"}, "quickhardload_2")
		r2 = h.run_game(timeout_s=GAME_TIMEOUT_S)
		checks.append((finished(r2), "game 2 completes (driver done %s, killed %s, exit %s)" % (r2.driver_finished(), r2.killed, r2.exit_code)))
		log2 = r2.log_lines
		done = first_index(log2, "* quickhardload: done")
		dump = first_index(log2, DUMP)
		checks.append((done >= 0 and dump > done and first_index(log2, ABORTED) < 0,
			"game 2: the cell after the token runs after '* quickhardload: done' (done %d, dump %d)" % (done, dump)))
		after2 = probe_empty(os.path.join(h.saves_dir(), "tas_test_hr_after2.sav"))
		checks.append((after2 is not None and quick is not None and after2 == quick,
			"game 2: the after-save has game 1's empty id set (%s)" % (None if after2 is None else len(after2))))
		print("NOTE game 2: %d xrLUA.dll exception lines" % sum(1 for line in log2 if "xrLUA.dll" in line), flush=True)
	finally:
		remove_run_saves(h)
		for target, path in moved:
			shutil.move(target, path)
		shutil.rmtree(aside, ignore_errors=True)
	return checks
