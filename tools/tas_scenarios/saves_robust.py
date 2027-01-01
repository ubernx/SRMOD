"""The editor's save reader never trusts a file (Task 3 of plan 3, spec P3, 10.1).

Saves placed in the private saves folder for this run (all named tas_test_*):
- tas_test_valid: a copy of tasdev_bar_south (level l05_bar);
- tas_test_cut: the first 1000 bytes of that save;
- tas_test_random: 50000 random bytes (fixed seed);
- tas_test_empty: a file of 0 bytes;
- tas_test_huge: a valid unpacked-size word and LZO stream whose content is the ALife header chunk
  followed by a chunk that says it is 4 GB long;
- tas_test_sized: a plausible unpacked-size word (4 MB) followed by 50000 random bytes, so that the
  LZO decoder's own checks meet random input;
- tas_test_big: an unpacked-size word of 20 MB (more than the reader's cap of 16 MB) followed by
  random bytes;
- tas_test_gone: a copy of tasdev_bar_south that the test file deletes on the disk after the game
  has started ("@delete_save tas_test_gone"), so the engine's index of the folder still has it.
One extended script per save in the private application-data script root (tas_test_p_<save>),
each with save_name = tas_test_<save>.

The test file, in the main menu: @delete_save, tas_editor_saves, tas_editor_projects, then
tas_editor_open of every project; the invalid ones must be refused with one error line each, the
valid one opens a session, which is closed again; then quit. tas_editor_save_game is refused in
the main menu (no game) and inside the session (nothing saves the game during a session).
"""
import os
import random
import re
import struct

NAME = "saves_robust"
ORDER = 120

EXTENDED = "[script_stats]\r\nscript_type = extended\r\nsave_name = %s\r\n\r\n[script_event]\r\n+forward\r\nwaitPH(10)\r\n-forward\r\n"
BAD = ["cut", "random", "empty", "huge", "sized", "big"]
PROBLEMS = {
	"cut": "the packed data is damaged",
	"random": "the file says it unpacks to 493930487 bytes",
	"empty": "the file is too short (0 bytes)",
	"huge": "chunk 5 is 4294967040 bytes long, only 16 are left",
	"sized": "the packed data is damaged",
	"big": "the file says it unpacks to 20971520 bytes",
}
SAVE_GAME_ERRORS = [
	"[tas_editor] error: no game with a living actor is running",
	"[tas_editor] error: nothing saves the game while an editing session is open",
]
SAVE_LINE = re.compile(r"^\[tas_editor\] save name=(\S+) valid=(\d) level=(\S+) pos=(\S+) project=(\d) refused=(\d) size=(\d+) problem=(.*)$")
PROJECT_LINE = re.compile(r"^\[tas_editor\] project key=(\S+) status=(\S+) save=(\S+) level=(\S+) active=(\d) other_active=(\S+) nodes=(\d+)(?: verified=\d finish=\S+)? text=(.*)$")


def lzo_literals(data):
	"""An LZO1X stream that holds the data as one literal run (4 to 238 bytes) and the end marker."""
	assert 4 <= len(data) <= 238
	return bytes([17 + len(data)]) + data + b"\x11\x00\x00"


def huge_chunk_save():
	unpacked = struct.pack("<III", 0, 4, 1) + struct.pack("<II", 5, 0xFFFFFF00) + b"\x00" * 16
	return struct.pack("<I", len(unpacked)) + lzo_literals(unpacked)


def add_save_file(h, name, data):
	path = os.path.join(h.saves_dir(), name + ".sav")
	os.makedirs(h.saves_dir(), exist_ok=True)
	if path not in h._added_files:
		h._added_files.append(path)
	with open(path, "wb") as f:
		f.write(data)


def install_script(h, key, text):
	target = os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, text)


def test_text():
	lines = ["@log saves_robust begin", "@timeout 240", "@wait_menu", "@delete_save tas_test_gone",
		"tas_editor_saves", "tas_editor_projects", "tas_editor_save_game tas_test_current"]
	for name in BAD + ["gone"]:
		lines += ["tas_editor_open tas_test_p_%s" % name, "@wait_frames 5"]
	lines += ["tas_editor_open tas_test_p_valid", "@wait editor edit", "tas_editor_save_game tas_test_current", "tas_editor_close", "@wait_menu",
		"@log saves_robust end", "@flush", "quit", ""]
	return "\n".join(lines)


def run(h, options):
	h.install_saves({"tas_test_valid": "tasdev_bar_south", "tas_test_gone": "tasdev_bar_south"})
	with open(os.path.join(h.saves_dir(), "tas_test_valid.sav"), "rb") as f:
		valid = f.read()
	generator = random.Random(1234)
	add_save_file(h, "tas_test_cut", valid[:1000])
	add_save_file(h, "tas_test_random", bytes(generator.getrandbits(8) for _ in range(50000)))
	add_save_file(h, "tas_test_empty", b"")
	add_save_file(h, "tas_test_huge", huge_chunk_save())
	add_save_file(h, "tas_test_sized", struct.pack("<I", 4 * 1024 * 1024) + bytes(generator.getrandbits(8) for _ in range(50000)))
	add_save_file(h, "tas_test_big", struct.pack("<I", 20 * 1024 * 1024) + bytes(generator.getrandbits(8) for _ in range(50000)))
	for extension in (".sav", ".dds"):
		path = os.path.join(h.saves_dir(), "tas_test_current" + extension)
		if path not in h._added_files:
			h._added_files.append(path)
	for name in ["valid", "gone"] + BAD:
		install_script(h, "tas_test_p_%s" % name, EXTENDED % ("tas_test_" + name))
	h.install_test("saves_robust", test_text())
	h.write_config({"tas_replayer": "1", "tas_replayer_level_scripts": "0", "tas_replayer_saveloaded_default": "0"}, "saves_robust")
	result = h.run_game()
	for line in result.lines("[tas_editor]"):
		h.note(line)

	saves = {}
	for line in result.lines("[tas_editor] save "):
		m = SAVE_LINE.match(line)
		if m:
			saves[m.group(1)] = m
	projects = {}
	for line in result.lines("[tas_editor] project "):
		m = PROJECT_LINE.match(line)
		if m:
			projects[m.group(1)] = m
	errors = result.lines("[tas_editor] error:")
	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	m = saves.get("tas_test_valid")
	check(bool(m) and m.group(2) == "1" and m.group(3) == "l05_bar" and m.group(8) == "-", "saves_robust valid save read",
		m.group(0) if m else "no save line")
	others = [s for name, s in saves.items() if not name.startswith("tas_test_") and s.group(2) != "1"]
	check(not others and len(saves) >= 7, "saves_robust every save of the folder but the damaged ones reads",
		"; ".join(s.group(0) for s in others) or "%d save lines" % len(saves))
	for name, label in (("cut", "truncated"), ("random", "random"), ("empty", "empty"), ("huge", "huge chunk"),
			("sized", "random after a plausible size"), ("big", "over the size cap")):
		save = saves.get("tas_test_" + name)
		project = projects.get("tas_test_p_" + name)
		opened = [e for e in errors if e.startswith("[tas_editor] error: save 'tas_test_%s' cannot be used: " % name)]
		ok = bool(save) and save.group(2) == "0" and save.group(8) == PROBLEMS[name] and bool(project) and project.group(2) == "save_invalid" and len(opened) == 1
		check(ok, "saves_robust %s save reported" % label, "save=%s project=%s open errors=%d" % (
			save.group(0) if save else None, project.group(0) if project else None, len(opened)))
	deleted = "[tas_test] deleted save tas_test_gone ok" in result.lines("[tas_test]")
	project = projects.get("tas_test_p_gone")
	opened = [e for e in errors if e == "[tas_editor] error: save 'tas_test_gone' not found"]
	check(deleted and "tas_test_gone" not in saves and bool(project) and project.group(2) == "save_missing" and len(opened) == 1,
		"saves_robust deleted save reported", "deleted=%s listed=%s project=%s open errors=%d" % (
			deleted, "tas_test_gone" in saves, project.group(0) if project else None, len(opened)))
	save_game = [e for e in errors if e in SAVE_GAME_ERRORS]
	check(save_game == SAVE_GAME_ERRORS and not os.path.exists(os.path.join(h.saves_dir(), "tas_test_current.sav")),
		"saves_robust save_game refused in the menu and in a session", "; ".join(save_game) or "no error line")
	errors = [e for e in errors if e not in SAVE_GAME_ERRORS]
	problem = h.run_problem(result)
	opened_valid = any(line.startswith("[tas_editor] open tas_test_p_valid ") for line in result.lines("[tas_editor] open "))
	if not problem and len(errors) != len(BAD) + 1:
		problem = "%d error lines, wanted %d" % (len(errors), len(BAD) + 1)
	if not problem and not opened_valid:
		problem = "the valid project did not open"
	check(not problem, "saves_robust open refuses invalid saves without a crash", problem)
	return checks
