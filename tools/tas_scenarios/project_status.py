"""Project statuses, start fix, active scripts and save assignment (Task 3 of plan 3, spec 10.1, 10.2, R10, P2, P11).

Saves for this run: tas_test_ps_bar (a copy of tasdev_bar_south, level l05_bar) and tas_test_ps_bad
(random bytes). Scripts in the private application-data script root, one per row of the status
table of spec 10.1:
- tas_test_ps_ready_a, tas_test_ps_ready_b: level scripts for l05_bar on tas_test_ps_bar whose
  start zone covers the whole level: ready, both active on one start;
- tas_test_ps_mismatch: level script for l05_bar on tas_test_ps_bar with its start zone far below
  the level: start mismatch;
- tas_test_ps_wrong: level script for l01_escape on tas_test_ps_bar: wrong level;
- tas_test_ps_nosave: extended script without save_name: no save;
- tas_test_ps_missing: extended script whose save does not exist: save missing;
- tas_test_ps_invalid: extended script on tas_test_ps_bad: save invalid;
- tas_test_ps_syntax: extended script on tas_test_ps_bar whose file ends in a 0x1A byte, which the
  replayer stops at and the editor's document does not take: read-only syntax.
- tas_test_ps_long: extended script whose save_name is 209 characters long: the listing must not end
  the game (save missing);
- tas_test_ps_twice: extended script without save_name that gets two sources in turn,
  tas_test_ps_lit (tasdev_bar_south unpacked and packed again as one literal run) and
  tas_test_ps_moved (the same with the actor 1 m further along x): both copies have the same size
  and the same fixed file time, and the listing after the second must show the second position;
- tas_test_ps_shared_a, tas_test_ps_shared_b: extended scripts that both name the save
  tas_test_ps_shared: assigning a source to b must not overwrite that save but give b its own;
- tas_test_ps_cfg: a level script in the game's config folder, active, its start zone far below the
  level: the editor never writes it (task 13): what it changes is written as the override of the same
  key in the application-data root, which the harness removes;
- tas_test_ps_below: a level script for l05_bar whose save does not read, so its start is the centre
  of its start zone, inside tas_test_ps_cfg's: tas_editor_activate switches tas_test_ps_cfg off by
  writing its override with autostart = off, the original stays byte for byte (R10);
- tas_test_ps_pic: extended script on the project save tas_tas_test_ps_pic, whose .dds is made
  read-only before the run: the assignment fails at the picture. Since Task 21 (findings F1-M1, F1-M3)
  a copy onto a project's save goes through temporary files and renames: the .sav that was there
  (written by the scenario) keeps its bytes and no temporary file is left.
- tas_test_ps_ovr_old, tas_test_ps_ovr_new (task 13): extended scripts on tas_test_ps_bar in the config
  folder, each with an override of the same key in the application-data root; the harness sets the file
  times: the override of _old is an hour older than the file it hides (the row's text says "older than
  the file it hides: <path>"), the one of _new is an hour newer (no text).
- tas_test_ps_ro_cfg, tas_test_ps_ro_cfg2 (fix round 1 of task 13): active level scripts of the config
  folder on one start far below the level; the override of _ro_cfg exists and is read-only.
  tas_test_ps_ro_act (application-data root, autostart off, its start the centre of its zone on that
  start): tas_editor_activate is refused, the error names the override, no file changes, no override of
  _ro_cfg2 is made;
- tas_test_ps_brk: an active level script of the config folder with a file at its override path that is
  not a script (the library lists the config file): assign save and fix start are refused, both files
  keep their bytes.
- tas_test_ps_quick, tas_test_ps_qshort, tas_test_ps_qassign (Task 21, findings F1-I2 and F1-M5): extended
  scripts whose save_name is <user>_quicksave, the short (8.3) name of that same file, and none. The
  private saves folder gets a stand-in <user>_quicksave.sav (a copy of tasdev_bar_south) when it has
  none, removed afterwards. After the line "project_status quick": tas_editor_duplicate of the first two
  and tas_editor_assign_save tas_test_ps_qassign <short name>: each is refused with the refusal's
  sentence, and no tas_ save and no script of the copies appears. Without 8.3 names on the volume the
  short-name parts are left out (the check says so).
- tas_test_ps_m6 (save_name = tas_tas_test_ps_m6new, a save that does not exist) and tas_test_ps_m6new
  (no save_name) (Task 21, finding F1-M6): "tas_editor_assign_save tas_test_ps_m6new tas_test_ps_bar"
  after the line "project_status quick" gives tas_test_ps_m6new the save tas_tas_test_ps_m6new_2, because
  another script names tas_tas_test_ps_m6new although that save is missing.
- Task 21, the minor findings, after the line "project_status names": tas_editor_duplicate
  tas_test_ps_ready_a con (a device name, F1-M14) and tas_editor_duplicate tas_test_ps_ready_a
  tas_test_ps_plain, where tas_test_ps_plain.ltx is a file of the game's config folder without
  [script_stats] that the harness installs (F1-M13): both refused, no script made; tas_test_ps_del
  and tas_test_ps_ren with a path cache "<file>.path" beside them: tas_editor_delete tas_test_ps_del
  removes its cache, tas_editor_rename tas_test_ps_ren tas_test_ps_ren2 moves it (F1-M12);
  tas_test_ps_rons, a script that the editor reads as view only and that has no save_name, reads
  read_only_syntax, not no_save (F1-M15).
The test file, in the main menu: tas_editor_projects; tas_editor_fix_start tas_test_ps_mismatch;
tas_editor_assign_save tas_test_ps_nosave <user>_quicksave (refused with the sentence of plan 1
Task 8); tas_editor_assign_save tas_test_ps_nosave tas_test_ps_bar (copied to the project save
tas_tas_test_ps_nosave); tas_editor_projects; tas_editor_activate tas_test_ps_ready_b;
tas_editor_projects; tas_editor_activate tas_test_ps_below; tas_editor_fix_start of tas_test_ps_cfg (through
its override) and of tas_test_ps_wrong (refused); tas_editor_assign_save tas_test_ps_pic
tas_test_ps_bar (fails at the picture); the two assignments to tas_test_ps_twice with
tas_editor_saves after each; the assignment to tas_test_ps_shared_b; tas_editor_projects; quit.
"""
import ctypes
import os
import random
import re
import stat
import struct
import time

NAME = "project_status"
ORDER = 121

LEVEL = ("[script_stats]\r\nscript_type = level\r\nlevel_name = %s\r\nstart_zone = %s\r\n"
	"save_name = tas_test_ps_bar\r\n\r\n[script_event]\r\n+forward\r\nwaitPH(10)\r\n-forward\r\n")
EXTENDED = "[script_stats]\r\nscript_type = extended\r\n%s\r\n[script_event]\r\n+forward\r\nwaitPH(10)\r\n-forward\r\n"
EVERYWHERE = "zone(0, 0, 0 | 5000, 5000, 5000, 0, 0)"
FAR_BELOW = "zone(0, -3000, 0 | 1, 1, 1, 0, 0)"
PROJECT_SAVE = "tas_tas_test_ps_nosave"
FIXED_TIME = 978307200		# 2001-01-01 00:00:00 UTC, the project saves' file time

LONG_SAVE = "tas_test_" + "x" * 200
TWICE_SAVE = "tas_tas_test_ps_twice"
SHARED_B_SAVE = "tas_tas_test_ps_shared_b"
SAVE_LINE = re.compile(r"^\[tas_editor\] save name=(\S+) valid=(\d) level=(\S+) pos=(\S+) ")
CFG = ("[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = %s\r\n"
	"save_name = tas_test_ps_bar\r\nautostart = on\r\n\r\n[script_event]\r\n+forward\r\nwaitPH(10)\r\n-forward\r\n")
BELOW = ("[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, -3000, 0 | 0.5, 0.5, 0.5, 0, 0)\r\n"
	"save_name = tas_test_ps_bad\r\nautostart = off\r\n\r\n[script_event]\r\n+forward\r\nwaitPH(10)\r\n-forward\r\n")
RO_ZONE = "zone(0, -6000, 0 | 1, 1, 1, 0, 0)"
BRK_ZONE = "zone(0, -9000, 0 | 1, 1, 1, 0, 0)"
RO_ACT = ("[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nstart_zone = zone(0, -6000, 0 | 0.5, 0.5, 0.5, 0, 0)\r\n"
	"save_name = tas_test_ps_bad\r\nautostart = off\r\n\r\n[script_event]\r\n+forward\r\nwaitPH(10)\r\n-forward\r\n")
BROKEN = "; not a script: the user broke this override by hand\r\nthis line is not ltx\r\n"
PIC_SAVE = "tas_tas_test_ps_pic"
CFGNS_SAVE = "tas_tas_test_ps_cfgns"
PROJECT_LINE = re.compile(r"^\[tas_editor\] project key=(\S+) status=(\S+) save=(\S+) level=(\S+) active=(\d) other_active=(\S+) nodes=(\d+)(?: verified=\d finish=\S+)? text=(.*)$")


def user_name():
	return os.environ.get("USERNAME", "")


def scripts():
	return {
		"tas_test_ps_ready_a": LEVEL % ("l05_bar", EVERYWHERE),
		"tas_test_ps_ready_b": LEVEL % ("l05_bar", EVERYWHERE),
		"tas_test_ps_mismatch": LEVEL % ("l05_bar", FAR_BELOW),
		"tas_test_ps_wrong": LEVEL % ("l01_escape", EVERYWHERE),
		"tas_test_ps_nosave": EXTENDED % "",
		"tas_test_ps_missing": EXTENDED % "save_name = tas_test_ps_nofile\r\n",
		"tas_test_ps_invalid": EXTENDED % "save_name = tas_test_ps_bad\r\n",
		"tas_test_ps_syntax": EXTENDED % "save_name = tas_test_ps_bar\r\n" + "\x1a",
		"tas_test_ps_long": EXTENDED % ("save_name = %s\r\n" % LONG_SAVE),
		"tas_test_ps_twice": EXTENDED % "",
		"tas_test_ps_shared_a": EXTENDED % "save_name = tas_test_ps_shared\r\n",
		"tas_test_ps_shared_b": EXTENDED % "save_name = tas_test_ps_shared\r\n",
		"tas_test_ps_below": BELOW,
		"tas_test_ps_pic": EXTENDED % ("save_name = %s\r\n" % PIC_SAVE),
		"tas_test_ps_ro_act": RO_ACT,
	}


def lzo1x_decompress(data, size):
	"""The reference LZO1X decoder for a trusted stream of exactly size bytes."""
	out = bytearray()
	ip = 0
	t = 0

	def long_length(base):
		nonlocal ip
		n = 0
		while data[ip] == 0:
			n += 255
			ip += 1
		n += base + data[ip]
		ip += 1
		return n

	def copy_match(dist, length):
		start = len(out) - dist
		for i in range(length):
			out.append(out[start + i])

	if data[ip] > 17:
		t = data[ip] - 17
		ip += 1
		if t < 4:
			state = "match_next"
		else:
			out += data[ip:ip + t]
			ip += t
			state = "first_literal_run"
	else:
		state = "loop"
	while True:
		if state == "loop":
			t = data[ip]
			ip += 1
			if t >= 16:
				state = "match"
				continue
			if t == 0:
				t = long_length(15)
			out += data[ip:ip + t + 3]
			ip += t + 3
			state = "first_literal_run"
		if state == "first_literal_run":
			t = data[ip]
			ip += 1
			if t >= 16:
				state = "match"
				continue
			dist = 1 + 0x0800 + (t >> 2) + (data[ip] << 2)
			ip += 1
			copy_match(dist, 3)
			state = "match_done"
		if state == "match":
			if t >= 64:
				dist = 1 + ((t >> 2) & 7) + (data[ip] << 3)
				ip += 1
				length = (t >> 5) + 1
			elif t >= 32:
				t &= 31
				if t == 0:
					t = long_length(31)
				dist = 1 + (data[ip] >> 2) + (data[ip + 1] << 6)
				ip += 2
				length = t + 2
			elif t >= 16:
				dist = (t & 8) << 11
				t &= 7
				if t == 0:
					t = long_length(7)
				dist += (data[ip] >> 2) + (data[ip + 1] << 6)
				ip += 2
				if dist == 0:
					if len(out) != size or ip != len(data):
						raise ValueError("the stream unpacks to %d bytes, wanted %d" % (len(out), size))
					return bytes(out)
				dist += 0x4000
				length = t + 2
			else:
				dist = 1 + (t >> 2) + (data[ip] << 2)
				ip += 1
				length = 2
			copy_match(dist, length)
			state = "match_done"
		if state == "match_done":
			t = data[ip - 2] & 3
			if t == 0:
				state = "loop"
				continue
			state = "match_next"
		if state == "match_next":
			out += data[ip:ip + t]
			ip += t
			t = data[ip]
			ip += 1
			state = "match"


def lzo1x_literals(data):
	"""An LZO1X stream that holds the data (at least 19 bytes) as one literal run, then the end marker."""
	n = len(data) - 18
	if n < 1:
		raise ValueError("too short for a long literal run")
	head = bytearray([0])
	while n > 255:
		head.append(0)
		n -= 255
	head.append(n)
	return bytes(head) + data + b"\x11\x00\x00"


def moved_save(packed, dx):
	"""The save unpacked and packed again as one literal run, with the actor's spawn and update
	positions moved by dx along x. The layout is the one TasEdSaves.cpp reads (read_actor)."""
	size = struct.unpack_from("<I", packed)[0]
	data = bytearray(lzo1x_decompress(packed[4:], size))
	at = 0
	while True:
		chunk, length = struct.unpack_from("<II", data, at)
		if chunk == 2:		# OBJECT_CHUNK_DATA
			break
		at += 8 + length
	record = at + 8 + 4		# chunk header, object count
	spawn_size = struct.unpack_from("<H", data, record)[0]
	p = record + 2 + 2		# record size, M_SPAWN
	p = data.index(0, p) + 1	# section
	p = data.index(0, p) + 1	# replace section
	p += 2				# game type, RP
	struct.pack_into("<f", data, p, struct.unpack_from("<f", data, p)[0] + dx)
	u = record + 2 + spawn_size + 2 + 2 + 4 + 4 + 1		# record size, M_UPDATE, health, timestamp, flags
	struct.pack_into("<f", data, u, struct.unpack_from("<f", data, u)[0] + dx)
	return struct.pack("<I", size) + lzo1x_literals(bytes(data))


def save_x(lines, name):
	for line in lines:
		m = SAVE_LINE.match(line)
		if m and m.group(1) == name:
			return float(m.group(4).split(",")[0])
	return None


EXPECTED_FIRST = {
	"tas_test_ps_ready_a": "ready",
	"tas_test_ps_mismatch": "start_mismatch",
	"tas_test_ps_wrong": "wrong_level",
	"tas_test_ps_nosave": "no_save",
	"tas_test_ps_missing": "save_missing",
	"tas_test_ps_invalid": "save_invalid",
	"tas_test_ps_syntax": "read_only_syntax",
}


def blocks(result):
	"""The project lines of each tas_editor_projects listing: [{key: match}]."""
	listings, current = [], {}
	for line in result.lines("[tas_editor] project"):
		if line.startswith("[tas_editor] projects end"):
			listings.append(current)
			current = {}
			continue
		m = PROJECT_LINE.match(line)
		if m and m.group(1).startswith("tas_test_ps_"):
			current[m.group(1)] = m
	return listings


def short_name(path):
	"""The 8.3 name of the file without its extension, lower case, or None when the volume has none."""
	buffer = ctypes.create_unicode_buffer(1024)
	if not ctypes.windll.kernel32.GetShortPathNameW(path, buffer, 1024):
		return None
	name = os.path.basename(buffer.value)
	if name.lower() == os.path.basename(path).lower() or "~" not in name:
		return None
	return os.path.splitext(name)[0].lower()


def set_read_only(path, read_only):
	if os.path.exists(path):
		os.chmod(path, stat.S_IREAD if read_only else stat.S_IREAD | stat.S_IWRITE)


def before_adopt_files(folder, saves):
	"""The copies an assignment keeps of the project saves it replaces (SaveKeepAside, plan 2026-12-03-tas-loot-live-vs-true
	W3): <save>.before_adopt, then <save>.before_adopt_2 ... _99, .sav (and .dds, should one appear) of these saves only."""
	return [os.path.join(folder, save + ".before_adopt" + ("" if n == 1 else "_%d" % n) + e)
		for save in saves for n in range(1, 100) for e in (".sav", ".dds")]


def run(h, options):
	# Leftovers of earlier runs (review 1, finding 3) go first; the copies this run makes go with the run's other files.
	adopted = before_adopt_files(h.saves_dir(), (PROJECT_SAVE, TWICE_SAVE, SHARED_B_SAVE, PIC_SAVE, CFGNS_SAVE,
		"tas_tas_test_ps_m6new", "tas_tas_test_ps_m6new_2", "tas_tas_test_ps_qdup", "tas_tas_test_ps_qdup2", "tas_tas_test_ps_qassign"))
	for path in adopted:
		if os.path.isfile(path):
			os.remove(path)
		# The harness noted the private saves before run(): a copy this run makes under a leftover's name keeps the
		# replaced project save's size and file time and would read as that original, so cleanup() would keep it.
		h._private_saves_before.pop(os.path.normcase(os.path.abspath(path)), None)
		if path not in h._added_files:
			h._added_files.append(path)
	cfg_source = os.path.join(h.APPDATA, "tas_test_ps_cfg.source")
	h.make_dirs(os.path.dirname(cfg_source))
	if cfg_source not in h._added_files:
		h._added_files.append(cfg_source)
	h.write_text(cfg_source, CFG % FAR_BELOW)
	# Two overrides with file times set by the harness: the first is older than the file it hides.
	ovr_text = EXTENDED % ("save_name = tas_test_ps_bar" + chr(13) + chr(10) + "autostart = off" + chr(13) + chr(10))
	ovr_source = os.path.join(h.APPDATA, "tas_test_ps_ovr.source")
	if ovr_source not in h._added_files:
		h._added_files.append(ovr_source)
	h.write_text(ovr_source, ovr_text)
	h.install_scripts({"tas_test_ps_ovr_old.ltx": ovr_source, "tas_test_ps_ovr_new.ltx": ovr_source})
	now = time.time()
	for key, config_age, override_age in (("tas_test_ps_ovr_old", 0, 3600), ("tas_test_ps_ovr_new", 3600, 0)):
		override = os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")
		h.make_dirs(os.path.dirname(override))
		for path in (override, override + ".tas_editor_tmp"):
			if path not in h._added_files:
				h._added_files.append(path)
		h.write_text(override, ovr_text)
		os.utime(os.path.join(h.game_config_dir(), key + ".ltx"), (now - config_age, now - config_age))
		os.utime(override, (now - override_age, now - override_age))
	cfgns_source = os.path.join(h.APPDATA, "tas_test_ps_cfgns.source")
	if cfgns_source not in h._added_files:
		h._added_files.append(cfgns_source)
	h.write_text(cfgns_source, EXTENDED % "")
	h.install_scripts({"tas_test_ps_cfg.ltx": cfg_source, "tas_test_ps_cfgns.ltx": cfgns_source})
	# Fix round 1: two active config-folder scripts on one start, the override of the first read-only;
	# the activation of tas_test_ps_ro_act on that start is refused and writes none of its files. And a
	# config-folder script with a file at its override path that is not a script.
	for name, text in (("tas_test_ps_ro_cfg", CFG % RO_ZONE), ("tas_test_ps_ro_cfg2", CFG % RO_ZONE), ("tas_test_ps_brk", CFG % BRK_ZONE)):
		path = os.path.join(h.APPDATA, name + ".source")
		if path not in h._added_files:
			h._added_files.append(path)
		h.write_text(path, text)
		h.install_scripts({name + ".ltx": path})
	ro_override = os.path.join(h.APPDATA, "tas_scripts", "tas_test_ps_ro_cfg.ltx")
	brk_override = os.path.join(h.APPDATA, "tas_scripts", "tas_test_ps_brk.ltx")
	ro2_override = os.path.join(h.APPDATA, "tas_scripts", "tas_test_ps_ro_cfg2.ltx")
	for path in (ro_override, brk_override, ro2_override) + tuple(p + ".tas_editor_tmp" for p in (ro_override, brk_override, ro2_override)):
		if path not in h._added_files:
			h._added_files.append(path)
	set_read_only(ro_override, False)
	if os.path.exists(ro2_override):
		os.remove(ro2_override)
	h.write_text(ro_override, CFG % RO_ZONE)
	h.write_text(brk_override, BROKEN)
	cfgns_override = os.path.join(h.APPDATA, "tas_scripts", "tas_test_ps_cfgns.ltx")
	for path in (cfgns_override, cfgns_override + ".tas_editor_tmp") + tuple(os.path.join(h.saves_dir(), CFGNS_SAVE + e) for e in (".sav", ".dds")):
		if path not in h._added_files:
			h._added_files.append(path)
	# Every change of the config-folder script is written as its override (task 13): the harness removes it.
	cfg_override = os.path.join(h.APPDATA, "tas_scripts", "tas_test_ps_cfg.ltx")
	h.make_dirs(os.path.dirname(cfg_override))
	for path in (cfg_override, cfg_override + ".tas_editor_tmp", cfg_override + ".autosave"):
		if path not in h._added_files:
			h._added_files.append(path)
	h.install_saves({"tas_test_ps_bar": "tasdev_bar_south", "tas_test_ps_shared": "tasdev_bar_south"})
	with open(os.path.join(h.find_save("tasdev_bar_south"), "tasdev_bar_south.sav"), "rb") as f:
		packed = f.read()
	for name, dx in (("tas_test_ps_lit", 0.0), ("tas_test_ps_moved", 1.0)):
		path = os.path.join(h.saves_dir(), name + ".sav")
		if path not in h._added_files:
			h._added_files.append(path)
		with open(path, "wb") as f:
			f.write(moved_save(packed, dx))
	bad = os.path.join(h.saves_dir(), "tas_test_ps_bad.sav")
	if bad not in h._added_files:
		h._added_files.append(bad)
	generator = random.Random(99)
	with open(bad, "wb") as f:
		f.write(bytes(generator.getrandbits(8) for _ in range(20000)))
	for extension, save in [(e, s) for e in (".sav", ".dds") for s in (PROJECT_SAVE, TWICE_SAVE, SHARED_B_SAVE, PIC_SAVE)]:
		path = os.path.join(h.saves_dir(), save + extension)
		if path not in h._added_files:
			h._added_files.append(path)
	# The project save's picture cannot be replaced: the copy of the assignment fails at the picture and
	# leaves the project save that was there (Task 21).
	pic_sav = os.path.join(h.saves_dir(), PIC_SAVE + ".sav")
	pic_dds = os.path.join(h.saves_dir(), PIC_SAVE + ".dds")
	pic_tmp = [pic_sav + ".tas_tmp", pic_dds + ".tas_tmp"]
	set_read_only(pic_dds, False)
	for path in [pic_sav, pic_dds] + pic_tmp:
		if path not in h._added_files:
			h._added_files.append(path)
		if os.path.exists(path):
			os.remove(path)
	with open(pic_dds, "wb") as f:
		f.write(b"not a picture")
	PIC_OLD = b"the project save that was there"
	with open(pic_sav, "wb") as f:
		f.write(PIC_OLD)
	for key, text in scripts().items():
		target = os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")
		h.make_dirs(os.path.dirname(target))
		if target not in h._added_files:
			h._added_files.append(target)
		h.write_text(target, text)
	quick = "%s_quicksave" % user_name()
	# Task 21: a stand-in quicksave (only when the private folder has none) and the scripts that name it.
	quick_path = os.path.join(h.saves_dir(), quick + ".sav")
	if not os.path.isfile(quick_path):
		with open(os.path.join(h.find_save("tasdev_bar_south"), "tasdev_bar_south.sav"), "rb") as f:
			data = f.read()
		with open(quick_path, "wb") as f:
			f.write(data)
		if quick_path not in h._added_files:
			h._added_files.append(quick_path)
	quick_short = short_name(quick_path)
	quick_scripts = {"tas_test_ps_quick": EXTENDED % ("save_name = %s\r\n" % quick), "tas_test_ps_qassign": EXTENDED % ""}
	if quick_short:
		quick_scripts["tas_test_ps_qshort"] = EXTENDED % ("save_name = %s\r\n" % quick_short)
	quick_made = [os.path.join(h.APPDATA, "tas_scripts", n + ".ltx") for n in ("tas_test_ps_qdup", "tas_test_ps_qdup2")]
	quick_made += [os.path.join(h.saves_dir(), "tas_" + n + e) for n in ("tas_test_ps_qdup", "tas_test_ps_qdup2", "tas_test_ps_qassign") for e in (".sav", ".dds")]
	for key, text in quick_scripts.items():
		target = os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")
		quick_made.append(target + ".tas_editor_tmp")
		if target not in h._added_files:
			h._added_files.append(target)
		h.write_text(target, text)
	for path in quick_made:
		if path not in h._added_files:
			h._added_files.append(path)
		if os.path.exists(path):
			os.remove(path)
	# F1-M6: a new project save's name is free among the save names of the scripts too.
	m6_saves = [os.path.join(h.saves_dir(), "tas_tas_test_ps_m6new" + x + e) for x in ("", "_2") for e in (".sav", ".dds")]
	for key, text in (("tas_test_ps_m6", EXTENDED % "save_name = tas_tas_test_ps_m6new\r\n"), ("tas_test_ps_m6new", EXTENDED % "")):
		target = os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")
		m6_saves += [target, target + ".tas_editor_tmp"]
		h.write_text(target, text)
	for path in m6_saves:
		if path not in h._added_files:
			h._added_files.append(path)
	for path in m6_saves[:4]:
		if os.path.exists(path):
			os.remove(path)
	# Task 21, the minor findings: names, the path cache of Delete and Rename, a view-only script without a save.
	plain_source = os.path.join(h.APPDATA, "tas_test_ps_plain.source")
	if plain_source not in h._added_files:
		h._added_files.append(plain_source)
	h.write_text(plain_source, "; a config file of the game, no script\r\n[some_section]\r\nvalue = 1\r\n")
	h.install_scripts({"tas_test_ps_plain.ltx": plain_source})
	# A user's level script of l05_bar in the config folder can start where the test scripts start: the
	# activation would switch it off through an override copy of it. The harness writes that override
	# itself, with autostart = off, and removes it afterwards; the user's file is not touched.
	h.hide_level_scripts("l05_bar")
	minor_paths = [os.path.join(h.APPDATA, "tas_scripts", n + ".ltx") for n in ("tas_test_ps_plain", "tas_test_ps_ren2")]
	minor_paths += [p + ".path" for p in minor_paths]
	for key, text in (("tas_test_ps_del", EXTENDED % ""), ("tas_test_ps_ren", EXTENDED % ""), ("tas_test_ps_rons", EXTENDED % "" + "\x1a")):
		target = os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")
		h.write_text(target, text)
		minor_paths += [target, target + ".path", target + ".tas_editor_tmp"]
		if key != "tas_test_ps_rons":
			h.write_text(target + ".path", "a path cache")
	for path in minor_paths:
		if path not in h._added_files:
			h._added_files.append(path)
	for path in minor_paths[:4]:
		if os.path.exists(path):
			os.remove(path)
	quick_lines = ["@log project_status quick", "tas_editor_assign_save tas_test_ps_m6new tas_test_ps_bar",
		"tas_editor_duplicate tas_test_ps_quick tas_test_ps_qdup"]
	if quick_short:
		quick_lines += ["tas_editor_duplicate tas_test_ps_qshort tas_test_ps_qdup2", "tas_editor_assign_save tas_test_ps_qassign %s" % quick_short]
	lines = ["@log project_status begin", "@wait_menu", "tas_editor_projects",
		"tas_editor_fix_start tas_test_ps_mismatch",
		"tas_editor_assign_save tas_test_ps_nosave %s" % quick,
		"tas_editor_assign_save tas_test_ps_nosave tas_test_ps_bar",
		"tas_editor_projects",
		"tas_editor_activate tas_test_ps_ready_b",
		"tas_editor_projects",
		"tas_editor_activate tas_test_ps_below",
		"tas_editor_fix_start tas_test_ps_cfg",
		"tas_editor_fix_start tas_test_ps_wrong",
		"tas_editor_assign_save tas_test_ps_cfgns tas_test_ps_bar",
		"tas_editor_assign_save tas_test_ps_pic tas_test_ps_bar",
		"tas_editor_assign_save tas_test_ps_twice tas_test_ps_lit",
		"tas_editor_saves",
		"tas_editor_assign_save tas_test_ps_twice tas_test_ps_moved",
		"tas_editor_assign_save tas_test_ps_shared_b tas_test_ps_bar",
		"tas_editor_activate tas_test_ps_ro_act",
		"tas_editor_assign_save tas_test_ps_brk tas_test_ps_bar",
		"tas_editor_fix_start tas_test_ps_brk",
		"tas_editor_saves",
		"tas_editor_projects"] + quick_lines + ["@log project_status names", "tas_editor_duplicate tas_test_ps_ready_a con",
		"tas_editor_duplicate tas_test_ps_ready_a tas_test_ps_plain", "tas_editor_delete tas_test_ps_del",
		"tas_editor_rename tas_test_ps_ren tas_test_ps_ren2"] + [
		"@log project_status end", "@flush", "quit", ""]
	h.install_test("project_status", "\n".join(lines))
	h.write_config({"tas_replayer": "1", "tas_replayer_level_scripts": "0", "tas_replayer_saveloaded_default": "0"}, "project_status")
	def file_bytes(path):
		if not os.path.exists(path):
			return None
		with open(path, "rb") as f:
			return f.read()

	ro_files = [os.path.join(h.APPDATA, "tas_scripts", "tas_test_ps_ro_act.ltx"), ro_override,
		os.path.join(h.game_config_dir(), "tas_test_ps_ro_cfg.ltx"), os.path.join(h.game_config_dir(), "tas_test_ps_ro_cfg2.ltx"),
		brk_override, os.path.join(h.game_config_dir(), "tas_test_ps_brk.ltx")]
	before = [file_bytes(p) for p in ro_files]
	try:
		set_read_only(pic_dds, True)
		set_read_only(ro_override, True)
		result = h.run_game()
	finally:
		set_read_only(pic_dds, False)
		set_read_only(ro_override, False)
	after = [file_bytes(p) for p in ro_files]
	for line in result.lines("[tas_editor]"):
		h.note(line)
	sav = os.path.join(h.saves_dir(), PROJECT_SAVE + ".sav")
	copy_time = int(os.path.getmtime(sav)) if os.path.isfile(sav) else None
	pic_bytes = open(pic_sav, "rb").read() if os.path.isfile(pic_sav) else None
	pic_left = [os.path.basename(p) for p in pic_tmp if os.path.exists(p)]

	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	listings = blocks(result)
	problem = h.run_problem(result)
	if problem or len(listings) != 4:
		checks.append((False, "project_status driver finished: %s" % (problem or "%d listings, wanted 4" % len(listings))))
		return checks
	first, second, third, fourth = listings
	for key, status in EXPECTED_FIRST.items():
		m = first.get(key)
		check(bool(m) and m.group(2) == status, "project_status %s" % status.replace("_", " "), m.group(0) if m else "no line for %s" % key)

	m = second.get("tas_test_ps_mismatch")
	check(bool(m) and m.group(2) == "ready", "project_status fix_start turns start mismatch into ready", m.group(0) if m else "no line")

	a, b = first.get("tas_test_ps_ready_a"), first.get("tas_test_ps_ready_b")
	two = bool(a) and bool(b) and a.group(5) == "1" and b.group(5) == "1" \
		and "tas_test_ps_ready_b" in a.group(6).split(",") and "tas_test_ps_ready_a" in b.group(6).split(",")
	same_start = ["tas_test_ps_ready_a", "tas_test_ps_ready_b", "tas_test_ps_mismatch"]
	active_after = [key for key in same_start if key in third and third[key].group(5) == "1"]
	after_b = third.get("tas_test_ps_ready_b")
	check(two and active_after == ["tas_test_ps_ready_b"] and bool(after_b) and after_b.group(6) == "-",
		"project_status one active script per start", "before: %s | %s; active after: %s; b after: %s" % (
			a.group(0) if a else None, b.group(0) if b else None, active_after, after_b.group(0) if after_b else None))

	refusal = "[tas_editor] error: save '%s' cannot be used (quicksave and autosave are refused)" % quick
	# The errors before the line "project_status quick"; those after it are Task 21's.
	marker = "[tas_test] project_status quick"
	split = result.log_lines.index(marker) if marker in result.log_lines else len(result.log_lines)
	all_errors = [l for l in result.log_lines[:split] if l.startswith("[tas_editor] error:")]
	names_marker = "[tas_test] project_status names"
	names_at = result.log_lines.index(names_marker) if names_marker in result.log_lines else len(result.log_lines)
	quick_errors = [l for l in result.log_lines[split:names_at] if l.startswith("[tas_editor] error:")]
	names_errors = [l for l in result.log_lines[names_at:] if l.startswith("[tas_editor] error:")]
	cfg_errors = [e for e in all_errors if e.startswith("[tas_editor] error: script 'tas_test_ps_cfg' ")]
	wrong_errors = [e for e in all_errors if e.startswith("[tas_editor] error: script 'tas_test_ps_wrong' ")]
	pic_errors = [e for e in all_errors if PIC_SAVE in e]
	ro_errors = [e for e in all_errors if "tas_test_ps_ro_" in e]
	brk_errors = [e for e in all_errors if "tas_test_ps_brk" in e]
	errors = [e for e in all_errors if e not in cfg_errors and e not in wrong_errors and e not in pic_errors
		and e not in ro_errors and e not in brk_errors]
	check(errors == [refusal], "project_status assign_save refuses the quicksave", "; ".join(errors) or "no error line")

	m = second.get("tas_test_ps_nosave")
	check(bool(m) and m.group(2) == "ready" and m.group(3) == PROJECT_SAVE and copy_time == FIXED_TIME,
		"project_status assign_save copies to the project save with the fixed file time",
		"%s; file time %s" % (m.group(0) if m else "no line", copy_time))

	m = first.get("tas_test_ps_long")
	check(bool(m) and m.group(2) in ("save_missing", "save_invalid"), "project_status a long save name is reported",
		m.group(0) if m else "no line")

	with open(os.path.join(h.game_config_dir(), "tas_test_ps_cfg.ltx"), "rb") as f:
		cfg_unchanged = f.read().decode("latin-1") == CFG % FAR_BELOW
	cfg_override_text = None
	if os.path.exists(cfg_override):
		with open(cfg_override, "rb") as f:
			cfg_override_text = f.read().decode("latin-1")
	# Task 13: nothing is written into the config folder. The activation of tas_test_ps_below switched
	# tas_test_ps_cfg off, which wrote its override with autostart = off; the fix of its start zone
	# then changed the override, not the original.
	zone = re.search(r"start_zone\s*=\s*(zone\([^)]*\))", cfg_override_text or "")
	check(not cfg_errors and cfg_unchanged and cfg_override_text is not None and bool(zone) and zone.group(1) != FAR_BELOW
		and bool(fourth.get("tas_test_ps_cfg")) and fourth["tas_test_ps_cfg"].group(2) == "ready",
		"project_status a script in the config folder is changed through its override",
		"%s; file unchanged %s; override zone %s; row %s" % ("; ".join(cfg_errors) or "no error line", cfg_unchanged,
			zone.group(1) if zone else None, fourth["tas_test_ps_cfg"].group(0) if fourth.get("tas_test_ps_cfg") else "no line"))

	with open(os.path.join(h.APPDATA, "tas_scripts", "tas_test_ps_below.ltx"), "rb") as f:
		below_text = f.read().decode("latin-1")
	activated = [line for line in result.lines("[tas_editor] ") if line in ("[tas_editor] active tas_test_ps_below",
		"[tas_editor] autostart off for tas_test_ps_cfg", "[tas_editor] autostart off for tas_test_ps_ready_b")]
	rows = [fourth.get(k) for k in ("tas_test_ps_below", "tas_test_ps_cfg", "tas_test_ps_ready_b")]
	check(len(activated) == 3 and bool(re.search(r"autostart\s*=\s*on", below_text)) and cfg_unchanged
		and cfg_override_text is not None and bool(re.search(r"autostart\s*=\s*off", cfg_override_text)) and all(rows)
		and [r.group(5) for r in rows] == ["1", "0", "0"],
		"project_status make active switches an active config-folder script off through its override",
		"%s; cfg unchanged %s; rows %s" % (activated, cfg_unchanged, [r.group(0) if r else None for r in rows]))

	# Assign save on a script of the config folder that has no save_name: the override names the save
	# (the project save of the script's key), the original is not written, the row opens.
	cfgns_file = os.path.join(h.game_config_dir(), "tas_test_ps_cfgns.ltx")
	with open(cfgns_file, "rb") as f:
		cfgns_unchanged = f.read().decode("latin-1") == EXTENDED % ""
	cfgns_text = ""
	if os.path.exists(cfgns_override):
		with open(cfgns_override, "rb") as f:
			cfgns_text = f.read().decode("latin-1")
	cfgns_row = fourth.get("tas_test_ps_cfgns")
	check(cfgns_unchanged and bool(re.search(r"save_name\s*=\s*" + CFGNS_SAVE + r"\s", cfgns_text)) and bool(cfgns_row)
		and cfgns_row.group(2) == "ready" and cfgns_row.group(3) == CFGNS_SAVE and not [e for e in all_errors if "cfgns" in e],
		"project_status assign_save on a config-folder script without save_name writes its override",
		"file unchanged %s; override %r; row %s; errors %s" % (cfgns_unchanged, cfgns_text[:160], cfgns_row.group(0) if cfgns_row else "no line",
			[e for e in all_errors if "cfgns" in e]))

	# Fix round 1: the activation that would switch off a config-folder script whose override is
	# read-only is refused, names the override, and writes none of its files; the other active script
	# of that start gets no override.
	ro_rows = [fourth.get(k) for k in ("tas_test_ps_ro_act", "tas_test_ps_ro_cfg", "tas_test_ps_ro_cfg2")]
	check(len(ro_errors) == 1 and ro_errors[0].lower().endswith(ro_override.lower()) and before[:4] == after[:4]
		and None not in before[:4] and not os.path.exists(ro2_override) and all(ro_rows)
		and [r.group(5) for r in ro_rows] == ["0", "1", "1"] and not result.lines("[tas_editor] active tas_test_ps_ro_act"),
		"project_status a refused activation writes none of its files",
		"errors %s; files unchanged %s; second override made %s; rows %s" % (ro_errors, [b == a for b, a in zip(before[:4], after[:4])],
			os.path.exists(ro2_override), [r.group(0) if r else None for r in ro_rows]))
	# A file at the override path that the library does not take: assign save and fix start are refused,
	# the file and the original keep their bytes.
	check(len(brk_errors) == 2 and all(e.lower().endswith(brk_override.lower()) for e in brk_errors) and before[4:] == after[4:]
		and None not in before[4:],
		"project_status a file at the override path that is not a script is never replaced",
		"errors %s; files unchanged %s" % (brk_errors, [b == a for b, a in zip(before[4:], after[4:])]))

	old, new = first.get("tas_test_ps_ovr_old"), first.get("tas_test_ps_ovr_new")
	hidden_old = os.path.join(h.game_config_dir(), "tas_test_ps_ovr_old.ltx")
	check(bool(old) and bool(new) and old.group(2) == "ready" and new.group(2) == "ready"
		and old.group(8) == "older than the file it hides: " + hidden_old and new.group(8) == "-",
		"project_status an override older than the file it hides is flagged",
		"%s | %s" % (old.group(0) if old else None, new.group(0) if new else None))

	check(len(pic_errors) == 1 and "picture" in pic_errors[0] and pic_bytes == PIC_OLD and not pic_left,
		"project_status a copy that fails at the picture leaves the project save that was there",
		"%s; the save keeps its bytes %s; temporary files left %s" % ("; ".join(pic_errors) or "no error line", pic_bytes == PIC_OLD, pic_left))

	check(len(wrong_errors) == 1 and "level" in wrong_errors[0], "project_status fix_start refuses a save on another level",
		"; ".join(wrong_errors) or "no error line")

	saves_lines = result.lines("[tas_editor] save")
	ends = [i for i, line in enumerate(saves_lines) if line.startswith("[tas_editor] saves end")]
	lit_x = moved_x = first_x = second_x = None
	if len(ends) == 2:
		first_list, second_list = saves_lines[:ends[0]], saves_lines[ends[0] + 1:ends[1]]
		lit_x, moved_x = save_x(first_list, "tas_test_ps_lit"), save_x(first_list, "tas_test_ps_moved")
		first_x, second_x = save_x(first_list, TWICE_SAVE), save_x(second_list, TWICE_SAVE)
	twice = fourth.get("tas_test_ps_twice")
	check(None not in (lit_x, moved_x, first_x, second_x) and abs(moved_x - lit_x - 1.0) < 0.01
		and abs(first_x - lit_x) < 0.01 and abs(second_x - moved_x) < 0.01 and bool(twice) and twice.group(3) == TWICE_SAVE,
		"project_status a second source replaces the project save's position",
		"lit %s moved %s; project save after the first %s, after the second %s; %s" % (
			lit_x, moved_x, first_x, second_x, twice.group(0) if twice else "no line"))

	a, b = fourth.get("tas_test_ps_shared_a"), fourth.get("tas_test_ps_shared_b")
	check(bool(a) and bool(b) and a.group(3) == "tas_test_ps_shared" and b.group(3) == SHARED_B_SAVE,
		"project_status assign_save keeps a save another script names",
		"%s | %s" % (a.group(0) if a else None, b.group(0) if b else None))

	# Task 21 (F1-I2, F1-M5): Duplicate tests the source of its copy as every other way does, and the
	# test compares the file, not its spelling.
	wanted = [refusal]
	if quick_short:
		short_refusal = "[tas_editor] error: save '%s' cannot be used (quicksave and autosave are refused)" % quick_short
		wanted += [short_refusal, short_refusal]
	left = [os.path.basename(path) for path in quick_made if os.path.exists(path)]
	check(marker in result.log_lines and quick_errors == wanted and not left,
		"project_status a quicksave never becomes a project's save, by name or by its short name%s" % ("" if quick_short else " (no 8.3 names: short name not tried)"),
		"errors %s, wanted %s; files made %s" % (quick_errors, wanted, left))
	m6_text = h.read_text(os.path.join(h.APPDATA, "tas_scripts", "tas_test_ps_m6new.ltx"))
	check(os.path.isfile(m6_saves[2]) and not os.path.isfile(m6_saves[0]) and re.search(r"save_name\s*=\s*tas_tas_test_ps_m6new_2\s", m6_text) is not None,
		"project_status a new save name is free among the save names of the scripts",
		"tas_tas_test_ps_m6new.sav %s, tas_tas_test_ps_m6new_2.sav %s, script %r" % (os.path.isfile(m6_saves[0]), os.path.isfile(m6_saves[2]), m6_text[:200]))
	ren = os.path.join(h.APPDATA, "tas_scripts", "tas_test_ps_ren")
	made_names = [os.path.basename(p) for p in minor_paths[:1] if os.path.exists(p)]
	check(names_marker in result.log_lines and len(names_errors) == 2 and "device" in names_errors[0]
		and "config folder has a file named 'tas_test_ps_plain.ltx'" in names_errors[1] and not made_names,
		"project_status a device name and a config file's name are refused for a new project", "errors %s; made %s" % (names_errors, made_names))
	del_cache = os.path.join(h.APPDATA, "tas_scripts", "tas_test_ps_del.ltx.path")
	check(not os.path.exists(del_cache) and not os.path.exists(ren + ".ltx.path") and os.path.isfile(ren + "2.ltx.path"),
		"project_status the path cache goes with its script at Delete and Rename",
		"delete left it %s; rename left it %s, moved %s" % (os.path.exists(del_cache), os.path.exists(ren + ".ltx.path"), os.path.isfile(ren + "2.ltx.path")))
	rons = fourth.get("tas_test_ps_rons")
	check(bool(rons) and rons.group(2) == "read_only_syntax", "project_status a view-only script without a save is view only",
		rons.group(0) if rons else "no line")
	return checks
