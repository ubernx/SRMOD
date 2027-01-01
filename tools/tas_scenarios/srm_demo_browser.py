"""The browser of the demo editor (design 2026-12-14-srm-demos, H.1, G.1, L.2 "browser").

Game 1, 1280 by 720: two takes are recorded (one in the menu, saved as srm_test_saved; one over a loaded save), then
"srm_demos_editor" over the running game: the running take is listed as recording, is not touched by Open, Save and
Delete, and goes on after the browser was closed. After srm_demos_record 0 the browser again: select, Check, the report
page, Rename, the Unsaved tab, Check and Save of the second take, Open (no player yet), Delete with two presses (a
double click alone removes nothing), another owner refused, Esc, and the browser that vanishes with "main_menu off".
Game 2, 1920 by 1080: the browser in the main menu with a cut file (not closed) and a file
that is no demo, and the TAS editor's browser beside it for the comparison of the look; the game quits while the browser
is open and checks a demo.
Game 3, 1024 by 768, where the letters are largest: names of 48 characters are not cut and no line leaves its pane; a
list that is read again stays where the wheel left it; a new file while the box of the scroll bar is held, and the browser
closed and opened with the box held: the buttons still take the mouse; a file name with blanks and "%s"; Stop of a long check; a take
over a level that is not installed; a time line that cannot be read (a part of the file is locked by this script); Save
and Delete on the Unsaved tab with a name that nobody's recorder gave; the Close button.
Clicks and keys go through the main menu's input receiver at the controls' places.
Case import, in the main menu: srm_demos_import of a folder outside the game copy (intermediate/tas_tests/
srm_demo_browser/import_source) that holds a renamed byte copy of a fixture take that is not in demos/, its project and a
file that is no demo; the demo comes in under its reduced name with its project, the source stays as it was; a second
import of the folder and one of the file say "here already"; this game's own folder, no path and a missing path are
refused; the browser lists the new demo. Then the import view at 1024 by 768 (a second folder import_source2: the same
take, a new take with its project, a copy of a take that is in demos/, a file that is no demo): the Import button on the
seventh place of the bottom row, the places, a typed folder and Enter, the rows with their states (every cell fits; the level
and the run of each row are read from its time line, and those of Second Take are the Saved list's: the same levels, length
and run lines after the import), a pasted path of a file in quotes (the file is selected), a file that is no demo, a missing
folder and this game's own folder refused (a refusal leaves no rows, no right side, Import and Import all off), Import of
the selected row (back on the Saved tab, the demo selected, the summary), Delete of it, the place Last used, Import all,
Esc; screenshots of the view and of the Saved tab after it; then a third folder with a copy of the take whose file name is
___: its copy is named srm_<date>_l01_escape_<run> (the console imports it, after the case removed the first copy of that
take); and one game at 1920 by 1080 with a screenshot of the view.
The harness never writes the clipboard: "srm_demos_test_browser paste <text>" runs what Ctrl+V does with a text.
Everything the case added is removed at its end; it moves nothing.
Screenshots: intermediate/tas_tests/screenshots/srm_browser_*.png. The private demos folder of an earlier run is moved
to intermediate/tas_tests/srm_demo_browser/; nothing recorded is committed.
SRM_CASES: games 1, 2, 3 (2 and 3 need 1) and import, default "1,2,3,import"; "import" runs that case alone.
"""
import hashlib
import msvcrt
import os
import re
import shutil
import struct
import time
import zlib

NAME = "srm_demo_browser"
ORDER = 420

GAME1 = """@timeout 900
@wait_menu
srm_demos_record 1
@wait_ms 3000
srm_demos_record 0
STATUS ended
srm_demos_savecurrent srm_test_saved
STATUS saved_file
srm_demos_record 1
start server(tas_test_srm/single/alife/load) client(localhost)
@wait_level
@wait_ms 4000
srm_demos_editor
UNTIL over
@log browser over a take
srm_demos_status
srm_demos_test_browser dump
srm_demos_test_browser click unsaved
UNTIL running
@log browser running take
srm_demos_test_browser dump
tas_editor_ui screenshot srm_browser_recording_{size}
@wait_frames 10
srm_demos_test_browser key enter
@log browser running take open
srm_demos_test_browser dump
srm_demos_test_browser key f2
@log browser running take save
srm_demos_test_browser dump
srm_demos_test_browser key delete
@wait_ms 700
srm_demos_test_browser key delete
@wait_ms 1500
@log browser running take delete
srm_demos_test_browser dump
srm_demos_test_browser key esc
@wait_frames 30
@log browser closed over the take
srm_demos_test_browser dump
main_menu off
@wait_ms 1500
srm_demos_status
srm_demos_record 0
STATUS ended_again
srm_demos_editor
UNTIL opened
@log browser opened
srm_demos_test_browser dump
srm_demos_test_browser key s
tas_editor
@wait_frames 5
@log browser still there
srm_demos_test_browser dump
tas_editor_ui screenshot srm_browser_list_{size}
@wait_frames 10
srm_demos_test_browser click check
UNTIL checked
@log browser checked
srm_demos_test_browser dump
tas_editor_ui screenshot srm_browser_checked_{size}
@wait_frames 10
srm_demos_test_browser click report
@wait_frames 10
@log browser report
srm_demos_test_browser dump
tas_editor_ui screenshot srm_browser_report_{size}
@wait_frames 10
srm_demos_test_browser key esc
@wait_ms 700
srm_demos_test_browser click rename
srm_demos_test_browser text Srm-Test:Renamed!
@wait_frames 5
tas_editor_ui screenshot srm_browser_rename_{size}
@wait_frames 10
srm_demos_test_browser key enter
@log browser renamed
srm_demos_test_browser dump
srm_demos_test_browser click unsaved
UNTIL unsaved
@log browser unsaved
srm_demos_test_browser dump
tas_editor_ui screenshot srm_browser_unsaved_{size}
@wait_frames 10
srm_demos_test_browser click check
UNTIL unsaved_checked
@log browser unsaved checked
srm_demos_test_browser dump
tas_editor_ui screenshot srm_browser_unsaved_checked_{size}
@wait_frames 10
srm_demos_test_browser click rename
@log browser save name
srm_demos_test_browser dump
srm_demos_test_browser click rename
@log browser saved
srm_demos_test_browser dump
srm_demos_test_browser click saved
UNTIL both
@log browser both saved
srm_demos_test_browser dump
@wait_ms 700
srm_demos_test_browser double row
@log browser open
srm_demos_test_browser dump
srm_demos_test_browser select srm-test_renamed
srm_demos_test_browser double delete
@log browser delete asked
srm_demos_test_browser dump
tas_editor_ui screenshot srm_browser_delete_{size}
srm_demos_test_browser key esc
@log browser delete taken back
srm_demos_test_browser dump
srm_demos_test_browser click delete
@wait_ms 700
srm_demos_test_browser click delete
@log browser deleted
srm_demos_test_browser dump
srm_demos_test_browser key esc
@log browser closed
srm_demos_test_browser dump
@wait_frames 30
srm_demos_editor
@wait_frames 30
main_menu off
@wait_frames 30
@log browser gone
srm_demos_test_browser dump
@actor
@log browser end
@flush
quit
"""

GAME2 = """@timeout 900
@wait_menu
srm_demos_editor
UNTIL two_opened
@log browser two opened
srm_demos_test_browser dump
srm_demos_test_browser click check
UNTIL two_checked
tas_editor_ui screenshot srm_browser_checked_{size}
@wait_frames 10
srm_demos_test_browser click unsaved
UNTIL two_unsaved
@log browser two unsaved
srm_demos_test_browser dump
srm_demos_test_browser key down
UNTIL two_second
@log browser two second
srm_demos_test_browser dump
tas_editor_ui screenshot srm_browser_unsaved_{size}
@wait_frames 10
srm_demos_test_browser key esc
@wait_frames 30
tas_editor
@wait browser list
@wait_frames 30
tas_editor_ui screenshot srm_browser_compare_{size}
@wait_frames 10
tas_editor_browser key esc
@wait browser closed
srm_demos_editor
@wait_ms 1000
srm_demos_test_browser click check
@log browser end
@flush
quit
"""

GAME3 = """@timeout 900
@wait_menu
srm_demos_editor
@wait_ms 1500
srm_demos_test_browser select srm_2026-12-15_20-20-03_l12_stancia_2_100-07
@wait_ms 1000
srm_demos_test_browser click check
UNTIL three_checked
@log browser three checked
srm_demos_test_browser dump
tas_editor_ui screenshot srm_browser_checked_{size}
@wait_frames 10
srm_demos_test_browser select srm_test_row_01
srm_demos_test_browser point row
@wait_frames 3
tas_test_input now wheel -120
@wait_frames 2
tas_test_input now wheel -120
@wait_frames 2
tas_test_input now wheel -120
@wait_frames 2
tas_test_input now wheel -120
@wait_frames 2
tas_test_input now wheel -120
@wait_frames 2
tas_test_input now wheel -120
@wait_frames 2
tas_test_input now wheel -120
@wait_frames 2
tas_test_input now wheel -120
@wait_frames 5
@log browser three scrolled
srm_demos_test_browser dump
@log browser three new file
@flush
UNTIL three_new
@log browser three read again
srm_demos_test_browser dump
tas_editor_ui screenshot srm_browser_read_again_{size}
@wait_frames 10
srm_demos_test_browser select a %s b
@wait_ms 1000
BOX
tas_test_input now btn 0 down
@wait_frames 3
tas_test_input now move 0 40
@wait_frames 3
@log browser three box held
@flush
@wait_ms 2500
@log browser three held
srm_demos_test_browser dump
tas_test_input now move 150 40
@wait_frames 3
tas_test_input now btn 0 up
UNTIL three_held
@log browser three let go
srm_demos_test_browser dump
PRESS unsaved
@wait_ms 500
@log browser three let go unsaved
srm_demos_test_browser dump
srm_demos_test_browser select a %s b
@wait_ms 500
BOX
tas_test_input now btn 0 down
@wait_frames 3
srm_demos_test_browser key esc
@wait_frames 10
tas_test_input now btn 0 up
@wait_frames 10
srm_demos_editor
@wait_ms 1000
PRESS unsaved
@wait_ms 500
@log browser three opened again unsaved
srm_demos_test_browser dump
srm_demos_test_browser select a %s b
@wait_ms 1000
srm_demos_test_browser click check
UNTIL three_hostile
@log browser three hostile
srm_demos_test_browser dump
srm_demos_test_browser click rename
srm_demos_test_browser text My %d Name
srm_demos_test_browser key enter
@log browser three hostile renamed
srm_demos_test_browser dump
srm_demos_test_browser select srm_test_locked
UNTIL three_locked
@log browser three locked
srm_demos_test_browser dump
tas_editor_ui screenshot srm_browser_locked_{size}
@wait_frames 10
srm_demos_test_browser click unsaved
@wait_ms 500
srm_demos_test_browser select srm_test_long
@wait_ms 3000
srm_demos_test_browser click check
@wait_ms 520
srm_demos_test_browser click
UNTIL three_stopped
@log browser three stopped
srm_demos_test_browser dump
srm_demos_test_browser select srm_test_level
UNTIL three_level
@wait_ms 700
srm_demos_test_browser double row
@log browser three level
srm_demos_test_browser dump
tas_editor_ui screenshot srm_browser_unsaved_{size}
@wait_frames 10
srm_demos_test_browser select My Take (2)
UNTIL three_take
srm_demos_test_browser click rename
@log browser three save name
srm_demos_test_browser dump
srm_demos_test_browser key esc
srm_demos_test_browser click delete
@wait_ms 700
srm_demos_test_browser click
@log browser three unsaved deleted
srm_demos_test_browser dump
srm_demos_test_browser click close
@wait_frames 5
@log browser three closed
srm_demos_test_browser dump
@log browser end
@flush
quit
"""

# SOURCE, FILE, OWN and MISSING (the console's folder, its file, this game's demos folder and a folder that is not there) and
# VSRC and VFILE (the view's folder and its file) are put in by game_import. A marker stands before its command: the import
# ends in a later frame, so its lines come after the command.
GAME_IMPORT = """@timeout 900
@wait_menu
@log import first
srm_demos_import SOURCE
WAIT+ import_1
@log import second
srm_demos_import SOURCE\\
WAIT+ import_2
@log import file
srm_demos_import "FILE"
WAIT+ import_3
@log import own
srm_demos_import OWN
@wait_ms 500
@log import empty
srm_demos_import
@wait_ms 500
@log import missing
srm_demos_import MISSING
@wait_ms 500
@log import browser
srm_demos_editor
UNTIL there
srm_demos_test_browser select import_test_demo
UNTIL there_read
@log import listed
srm_demos_test_browser dump
@log view saved
srm_demos_test_browser dump
@log view opened
srm_demos_test_browser click import
@wait_ms 700
srm_demos_test_browser dump
@log view typed
srm_demos_test_browser text VSRC
srm_demos_test_browser key enter
UNTIL+ typed
srm_demos_test_browser dump
@log view read
UNTIL+ read
srm_demos_test_browser dump
tas_editor_ui screenshot srm_browser_import_list_{size}
@wait_frames 10
@log view junk
srm_demos_test_browser select junk
@wait_frames 5
srm_demos_test_browser dump
@log view pasted
srm_demos_test_browser paste "VFILE"
UNTIL+ pasted
srm_demos_test_browser dump
@log view not a demo
srm_demos_test_browser paste VNOTES
UNTIL+ no_demo
srm_demos_test_browser dump
@log view relisted
srm_demos_test_browser paste VSRC
UNTIL+ relisted
srm_demos_test_browser dump
@log view missing
srm_demos_test_browser paste VSRC\\no_such_folder
UNTIL+ no_folder
srm_demos_test_browser dump
@log view relisted again
srm_demos_test_browser paste VSRC
UNTIL+ relisted_again
srm_demos_test_browser dump
@log view own
srm_demos_test_browser paste OWN
UNTIL+ own
srm_demos_test_browser dump
@log view one
srm_demos_test_browser paste VSRC
UNTIL+ one_listed
srm_demos_test_browser select Second Take
@wait_frames 5
srm_demos_test_browser click import
UNTIL+ one
srm_demos_test_browser dump
tas_editor_ui screenshot srm_browser_import_done_{size}
@wait_frames 10
@log view removed
srm_demos_test_browser key delete
@wait_ms 700
srm_demos_test_browser key delete
UNTIL+ removed
srm_demos_test_browser dump
@log view again
srm_demos_test_browser click import
@wait_ms 700
srm_demos_test_browser click last
UNTIL+ again
srm_demos_test_browser dump
@log view all
srm_demos_test_browser click import_all
UNTIL+ all
srm_demos_test_browser dump
@log view back
srm_demos_test_browser click import
@wait_ms 700
srm_demos_test_browser key esc
@wait_frames 10
srm_demos_test_browser dump
@log fallback prep
@flush
UNTIL freed
@log import fallback
srm_demos_import THIRDSRC
WAIT+ import_4
@log browser end
srm_demos_test_browser key esc
@wait_frames 10
@flush
quit
"""

# The view at 1920 by 1080.
GAME_IMPORT_WIDE = """@timeout 900
@wait_menu
srm_demos_editor
@wait_ms 2000
srm_demos_test_browser click import
@wait_ms 700
srm_demos_test_browser text VSRC
srm_demos_test_browser key enter
UNTIL wide
@log view wide
srm_demos_test_browser dump
tas_editor_ui screenshot srm_browser_import_{size}
@wait_frames 10
srm_demos_test_browser key esc
@wait_frames 10
@flush
quit
"""

IMPORT_FIXTURE = "fx_run"						# fixture takes that are not in the game copy's demos folder
IMPORT_FIXTURE2 = "fx_shot"
IMPORT_FIXTURES = os.path.expanduser(r"~\SRMOD-DEVELOPMENT\srm_demo_takes\p19b-fix1\fixtures")
IMPORT_NAME = "Import Test Demo.srdm"			# reduced: import_test_demo

PREFIX = "[srm_editor] "


DUMP_BEGINS = ("browser page=", "browser closed, ")
DUMPED = DUMP_BEGINS + ("row ", "imp ", "info ", "field ", "tabs ", "status ", "button ", "places ", "from ")


def dump(lines):
	"""What the browser printed last: from the last first line of a dump on."""
	lines = [l[len(PREFIX):] for l in lines if l.startswith(PREFIX)]
	at = [i for i, l in enumerate(lines) if l.startswith(DUMP_BEGINS)]
	return lines[at[-1]:] if at else []


def has(*parts):
	"""Every part ("<kind of line> <text>") stands in one line of that kind."""
	def condition(lines):
		s = dump(lines)
		return all(any(text in l for l in having(s, kind + " ")) for kind, text in (p.split(" ", 1) for p in parts))
	return condition


def summary(lines):
	return any(l.startswith((PREFIX + "Imported ", PREFIX + "Nothing was imported ")) for l in lines)


def listed(count, *parts):
	"""The import view lists so many files (None: some) and knows what each of them is."""
	def condition(lines):
		rows = having(dump(lines), "imp ")
		return bool(rows) and (count is None or len(rows) == count) and all(r.split(" | ")[1] in ("new", "here already", "not a demo") for r in rows) and has(*parts)(lines)
	return condition


def times_read(lines):
	rows = having(dump(lines), "imp ")
	return bool(rows) and not any("..." in c for r in rows if "| not a demo |" not in r for c in r.split(" | ")[:6])


def waits_for(h, text, conditions):
	"""on_line for the UNTIL lines of a test text."""
	waits, marker = {}, ""
	for line in text.splitlines():
		word, _, name = line.partition(" ")
		if word == "@log":
			marker = name
		if word in ("UNTIL", "UNTIL+", "WAIT+", "STATUS"):
			seen, go = h.go_when(name, marker if word.endswith("+") else "until " + name, conditions[name])
			waits[seen] = go
	return waits


def script(text, size):
	"""The test file: "UNTIL <name>" asks for a dump of the browser until the condition of that name (waits_for) holds, STATUS for
	the state of the recorder; UNTIL+ reads the lines behind the last @log and has no mark of its own, WAIT+ does too and asks for nothing. "click <control>" and "double <control>" become the pointer on it and the press frames later."""
	# The box of the scroll bar of a list that stands at its top, at 1024 by 768 (a count of the mouse is 0.75 units there).
	text = text.replace("BOX\n", "tas_test_input now move -9000 -9000\n@wait_frames 3\ntas_test_input now move 828 367\n@wait_frames 3\n")
	# A press of the mouse itself: "click" below goes to the main menu's receiver, behind the window's input.
	text = re.sub(r"(?m)^PRESS (\w+)$", r"srm_demos_test_browser point \1\n@wait_frames 4\ntas_test_input now btn 0 down\n"
		r"@wait_frames 2\ntas_test_input now btn 0 up", text)
	text = re.sub(r"(?m)^(srm_demos_test_browser) (click|double) (\w+)$", r"\1 point \3\n@wait_frames 3\n\1 \2", text)
	text = re.sub(r"(?m)^WAIT\+ (\w+)$", r"@until 500 \1", text)
	text = re.sub(r"(?m)^UNTIL\+ (\w+)$", r"@until 500 \1 srm_demos_test_browser dump", text)
	text = re.sub(r"(?m)^UNTIL (\w+)$", r"@log until \1\n@until 500 \1 srm_demos_test_browser dump", text)
	text = re.sub(r"(?m)^STATUS (\w+)$", r"@log until \1\n@until 500 \1 srm_demos_status", text)
	return text.format(size=size)


CUT = "srm_2026-01-02_03-04-05.srdm.part"
NOT_A_DEMO = "srm_test_text.srdm"


WIDE = ["srm_2026-12-15_20-20-03_l12_stancia_2_100-07", "any_percent_run_no_major_glitches_attempt_17_of_x"[:48]]


def blocks(data):
	"""(offset, type, codec, stored) of every block; layout of design E.3 and E.4."""
	found, at = [], 64
	while data[at:at + 4] == b"SRB1":
		stored = struct.unpack_from("<I", data, at + 24)[0]
		found.append((at, data[at + 4], data[at + 6], stored))
		at += 40 + stored
	return found


def block(header, payload):
	"""A block with this header (36 bytes without the CRC) and a matching CRC."""
	return header + struct.pack("<I", zlib.crc32(payload, zlib.crc32(header))) + payload


def long_take(data):
	"""A take that was not closed, with 100 000 blocks of an unknown type behind its last seal: it takes a while to read."""
	index = [b for b in blocks(data) if b[1] == 0x32][0][0]
	seal = [b for b in blocks(data) if b[1] == 0x30][-1][0]
	seq, epoch, t_us = struct.unpack_from("<IIQ", data, seal + 8)
	payload = bytes(4096)
	yield data[:index]
	for i in range(100000):
		header = b"SRB1" + struct.pack("<BBBBIIQIII", 0x40, 1, 0, 0, seq + 1 + i, epoch, t_us, len(payload), len(payload), 0)
		yield block(header, payload)


def other_level_take(data):
	"""A take that was not closed, over the level l99_escape (no game has it): the name is changed in the dictionary."""
	out, changed = data[:64], 0
	for at, kind, codec, stored in blocks(data):
		if kind in (0x31, 0x32):
			break
		payload = data[at + 40:at + 40 + stored]
		if kind == 0x02 and codec == 1:
			raw = zlib.decompress(payload, -15)
			if b"l01_escape" in raw:
				changed += 1
				pack = zlib.compressobj(9, zlib.DEFLATED, -15)
				payload = pack.compress(raw.replace(b"l01_escape", b"l99_escape")) + pack.flush()
		out += block(data[at:at + 24] + struct.pack("<I", len(payload)) + data[at + 28:at + 36], payload)
	return out if changed else None


def demos_dir(h):
	return os.path.join(h.APPDATA, "demos")


def move_demos(h, label):
	root = demos_dir(h)
	if os.path.isdir(root):
		target = os.path.join(h.OUT_DIR, NAME, label + time.strftime("_%H%M%S"))
		os.makedirs(os.path.dirname(target), exist_ok=True)
		shutil.move(root, target)


def section(lines, marker):
	"""The browser's lines behind a mark. Of several dumps only the last one: a wait asks for one after the other."""
	out, inside = [], False
	for line in lines:
		if line.startswith("[tas_test] "):
			inside = line == "[tas_test] " + marker
		elif inside and line.startswith((PREFIX, "! ")):
			line = line[len(PREFIX):] if line.startswith(PREFIX) else line
			if line.startswith(DUMP_BEGINS):
				out = [l for l in out if not l.startswith(DUMPED)]
			out.append(line)
	return out


def having(lines, start):
	return [l[len(start):] for l in lines if l.startswith(start)]


def pictures(h, names, size, checks):
	for name in names:
		shot = "srm_browser_%s_%s" % (name, size)
		path = os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot)
		image = h.load_image(path)
		if image:
			os.makedirs(os.path.join(h.OUT_DIR, "screenshots"), exist_ok=True)
			h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % shot))
			h.remove_file(path)
		checks.append((image is not None, "screenshot %s%s" % (shot, " (%dx%d)" % (image["width"], image["height"]) if image else ": none")))


def run(h, options):
	checks = []
	cases = [c.strip() for c in os.environ.get("SRM_CASES", "1,2,3,import").split(",")]
	config = {"tas_replayer": "0", "tas_lockstep": "0", "tas_replayer_level_scripts": "0", "tas_replayer_saveloaded_default": "1",
		"tas_strafebot": "0", "srm_demos_autorecord": "0"}

	def check(good, text, seen):
		checks.append((bool(good), text if good else "%s: %s" % (text, seen)))

	if "import" in cases:
		game_import(h, config, check, checks)
	if "1" in cases:
		games(h, config, check, checks, cases)
	return checks


def games(h, config, check, checks, cases):
	move_demos(h, "before")
	h.install_saves({"tas_test_srm": "tas_srm_escape"})
	h.install_test(NAME, script(GAME1, "720"))
	h.write_config(config, NAME)
	saved_file = os.path.join(demos_dir(h), "srm_test_saved.srdm")
	stopped = lambda lines: any("not recording" in l for l in lines)
	result = h.run_game(1500, on_line=waits_for(h, GAME1, {"ended": stopped, "saved_file": lambda lines: os.path.exists(saved_file), "ended_again": stopped,
		"over": has("tabs Unsaved 1"), "running": has("row | recording |", "info being recorded now"),
		"opened": has("row srm_test_saved |", "tabs Unsaved 1", "info not checked", "info main menu only"),
		"checked": has("browser checking=0", "info File consistent"), "unsaved": has("browser tab=unsaved", "row |", "info l01_escape"),
		"unsaved_checked": has("browser checking=0", "info File consistent"), "both": lambda lines: len(having(dump(lines), "row ")) == 2}))
	for line in result.log_lines:
		if line.startswith((PREFIX, "! ", "srm_demos", "[tas_test]", "[tas_editor] error")):
			h.note("1: " + line)
	problem = h.run_problem(result)
	check(not problem, "game 1 without problem", problem)
	log = result.log_lines

	s = section(log, "browser over a take")
	check(any("owner=srm_demos_browser" in l for l in s), "holds the neutral owner srm_demos_browser", s)
	check(any("covers_timer=1" in l for l in s), "the speedrun timer is not drawn over the list", s)
	check(any("Unsaved 1" in l for l in having(s, "tabs ")), "the running take is counted on the Unsaved tab", s)
	s = section(log, "browser running take")
	check(len(having(s, "row ")) == 1 and "| recording |" in having(s, "row ")[0] and "being recorded now" in " ".join(having(s, "info ")),
		"the running take is listed as recording", s)
	check(having(s, "button rename caption=Save enabled=0"), "Save is off for the running take", s)
	check(all(having(s, "button %s caption=%s enabled=0" % b) for b in (("open", "Open"), ("check", "Check"), ("delete", "Delete"))),
		"and so are Open, Check and Delete", having(s, "button "))
	check("TAS: built in" in having(s, "info "), "the running take does not say that no TAS tool was used", having(s, "info "))
	for part in ("open", "save", "delete"):
		s = section(log, "browser running take " + part)
		check(any("still being recorded" in l for l in having(s, "status ")) and len(having(s, "row ")) == 1 and not having(s, "field "),
			"%s is refused for the running take" % part, s)
	# From the browser over the running take to its end; the waits before and behind ask for the state too.
	begin, end = (log.index("[tas_test] until " + name) if "[tas_test] until " + name in log else 0 for name in ("over", "ended_again"))
	after = [l for l in log[begin:end] if l.startswith("srm_demos: ") and "what a demo holds" not in l]
	check(sum(l.startswith("srm_demos: recording") for l in after) >= 2 and not any("not recording" in l for l in after),
		"the take is still recording while the browser is open and after it closed", after)
	s = section(log, "browser closed over the take")
	check(having(s, "browser closed, owner=free covers_timer=0"), "Esc over the running take frees the owner and gives the timer back", s)
	s = section(log, "browser opened")
	check(having(s, "browser page=list tab=saved level_loaded=1") and having(s, "row srm_test_saved | "),
		"opens over the running game and lists the saved demo", s)
	check(any("not checked" in l for l in having(s, "info ")) and "main menu only" in " ".join(having(s, "info ")),
		"right side from HEAD and INDEX, marked not checked", s)
	check(any("Unsaved 1" in l for l in having(s, "tabs ")), "the take that srm_demos_record 0 ended is counted on the Unsaved tab", s)
	s = section(log, "browser still there")
	check(having(s, "browser page=list") and any(l.startswith("[tas_editor] error: srm_demos_browser holds the game") for l in log),
		"a key of the stock menu and tas_editor do not get past it", s)
	s = section(log, "browser checked")
	info = " ".join(having(s, "info "))
	check("File consistent, closed" in info and "Signatures" in info and "Findings " in info and "Unknown " in info,
		"Check fills the right side from the report", s)
	s = section(log, "browser report")
	check(having(s, "browser page=report") and having(s, "button close caption=Back"), "a click on the counts opens the report", s)
	s = section(log, "browser renamed")
	check(having(s, "row srm-test_renamed | ") and "File consistent" in " ".join(having(s, "info ")),
		"Rename reduces the name and keeps the report", s)
	s = section(log, "browser unsaved")
	check(having(s, "browser page=list tab=unsaved") and len(having(s, "row ")) == 1 and "l01_escape" in " ".join(having(s, "info ")),
		"the Unsaved tab lists the second take with its level", s)
	s = section(log, "browser unsaved checked")
	check("File consistent, closed" in " ".join(having(s, "info ")), "Check of the unsaved demo", s)
	s = section(log, "browser save name")
	field = (having(s, "field ") or [""])[0]
	check(re.match(r"srm_[0-9_-]+_l01_escape_\d+-\d\d$", field), "Save offers date, level and run as the name", s)
	s = section(log, "browser saved")
	check(not having(s, "row ") and any("was saved as " + field in l for l in having(s, "status ")), "Save moves it away from the tab", s)
	s = section(log, "browser both saved")
	check(len(having(s, "row ")) == 2 and field in (having(s, "row ") or [""])[0], "both are saved now, the newer one first", s)
	s = section(log, "browser open")
	check(any("ends the current game" in l for l in having(s, "status ")), "a double click opens: over a game it asks first", s)
	s = section(log, "browser delete asked")
	check(having(s, "row srm-test_renamed") and any("Press Delete again" in l for l in having(s, "status ")),
		"a double click on Delete only asks", s)
	s = section(log, "browser delete taken back")
	check(having(s, "browser page=list") and any("Nothing was done" in l for l in having(s, "status ")), "Esc takes the question back", s)
	s = section(log, "browser deleted")
	check(not having(s, "row srm-test_renamed") and len(having(s, "row ")) == 1, "two presses of Delete remove the demo", s)
	s = section(log, "browser closed")
	check(having(s, "browser closed, owner=free"), "Esc closes and frees the owner", s)
	s = section(log, "browser gone")
	check(having(s, "browser closed, owner=free"), "main_menu off over the browser frees the owner", s)
	saved = sorted(n for n in os.listdir(demos_dir(h)) if n.endswith(".srdm")) if os.path.isdir(demos_dir(h)) else []
	check(saved == [field + ".srdm"], "the folder holds the one demo that is left", saved)
	pictures(h, ("recording", "list", "checked", "report", "rename", "unsaved", "unsaved_checked", "delete"), "720", checks)
	if not saved:
		return
	with open(os.path.join(demos_dir(h), saved[0]), "rb") as f:
		data = f.read()
	if "2" in cases:
		game2(h, config, data, check, checks)
	if "3" in cases:
		game3(h, config, data, check, checks)
	move_demos(h, "after")


def game2(h, config, data, check, checks):
	unsaved = os.path.join(demos_dir(h), "_unsaved")
	os.makedirs(unsaved, exist_ok=True)
	with open(os.path.join(unsaved, CUT), "wb") as f:
		f.write(data[:len(data) * 2 // 3])
	with open(os.path.join(unsaved, NOT_A_DEMO), "wb") as f:
		f.write(b"this is a text\n" * 20)
	h.install_test(NAME, script(GAME2, "1080"))
	h.write_config(config, NAME, video_mode="1920x1080")
	def selected(row):
		"""This row of the Unsaved tab is selected and the right side names what is wrong with its file."""
		def condition(lines):
			rows, info = having(dump(lines), "row "), " ".join(having(dump(lines), "info "))
			return len(rows) == 2 and "selected=1" in rows[row] and ("not a demo" in info or "was not closed" in info)
		return condition

	result = h.run_game(1500, on_line=waits_for(h, GAME2, {"two_opened": has("row |"), "two_checked": has("browser checking=0", "info File consistent"),
		"two_unsaved": selected(0), "two_second": selected(1)}))
	for line in result.log_lines:
		if line.startswith((PREFIX, "! ", "[tas_test]", "[tas_editor] error")):
			h.note("2: " + line)
	problem = h.run_problem(result)
	check(not problem, "game 2 without problem", problem)
	check(result.hang is None, "the quit with the browser open and a check running ends the process", result.hang)
	log = result.log_lines
	s = section(log, "browser two opened")
	check(having(s, "browser page=list tab=saved level_loaded=0") and len(having(s, "row ")) == 1, "opens in the main menu", s)
	s = section(log, "browser two unsaved") + section(log, "browser two second")
	info = " ".join(having(s, "info "))
	check("This file is not a demo." in info and "the recording was not closed" in info, "a cut file and a text file are named as such", s)
	check(any("| not closed |" in l for l in having(s, "row ")), "the cut file has the chip not closed", s)
	check("TAS: built in" in having(s, "info ") and "TAS: built in, not used" not in having(s, "info "),
		"a cut file does not say that no TAS tool was used", having(s, "info "))
	pictures(h, ("checked", "unsaved", "compare"), "1080", checks)


def game3(h, config, data, check, checks):
	"""1024 by 768 and files that no recorder makes. data: the take over l01_escape."""
	move_demos(h, "game2")
	root = demos_dir(h)
	unsaved = os.path.join(root, "_unsaved")
	os.makedirs(unsaved)

	def put(folder, name, content):
		with open(os.path.join(folder, name), "wb") as f:
			f.write(content)

	for name in WIDE + ["a %s b", "srm_test_locked"]:
		put(root, name + ".srdm", data)
	# Files with old dates, so that they stand below the takes and the list is longer than its pane.
	old = time.time() - 400 * 86400
	for i in range(16):
		put(root, "srm_test_row_%02d.srdm" % i, b"this is a text\n")
		os.utime(os.path.join(root, "srm_test_row_%02d.srdm" % i), (old - i * 86400, old - i * 86400))
	put(unsaved, "My Take (2).srdm", data)
	other = other_level_take(data)
	check(other is not None, "the level's name stands in the dictionary of the take", "not found")
	put(unsaved, "srm_test_level.srdm.part", other or b"")
	long_path = os.path.join(unsaved, "srm_test_long.srdm.part")
	with open(long_path, "wb") as f:
		for part in long_take(data):
			f.write(part)

	# Blocks behind the dictionary: the beginning and the end of the file stay readable.
	places = blocks(data)
	locked = open(os.path.join(root, "srm_test_locked.srdm"), "rb")
	locked.seek(places[2][0])
	msvcrt.locking(locked.fileno(), msvcrt.LK_NBLCK, 40)
	h.EXTRA_FLAGS[:] = ["-tas_test"]
	try:
		h.install_test(NAME, script(GAME3, "768"))
		h.write_config(config, NAME, video_mode="1024x768")
		waits = waits_for(h, GAME3, {"three_checked": has("browser checking=0", "info Findings "), "three_new": has("row srm_test_new |"),
			"three_held": has("row srm_test_held |"), "three_hostile": has("status a %s b was checked"), "three_locked": has("info time line cannot be read"),
			"three_stopped": has("status The check was stopped.", "browser checking=0"), "three_level": has("info l99_escape"), "three_take": has("info l01_escape")})
		waits.update({"[tas_test] browser three new file": lambda: put(root, "srm_test_new.srdm", data),
			"[tas_test] browser three box held": lambda: put(root, "srm_test_held.srdm", data)})
		result = h.run_game(1500, on_line=waits)
	finally:
		h.EXTRA_FLAGS[:] = []
		locked.seek(places[2][0])
		msvcrt.locking(locked.fileno(), msvcrt.LK_UNLCK, 40)
		locked.close()
		h.remove_file(long_path)
	for line in result.log_lines:
		if line.startswith((PREFIX, "! ", "[tas_test]")):
			h.note("3: " + line)
	problem = h.run_problem(result)
	check(not problem, "game 3 without problem", problem)
	log = result.log_lines
	check(not any("info line too wide" in l for l in log), "no line of the right side is wider than its pane", [l for l in log if "too wide" in l])
	s = section(log, "browser three checked")
	rows = having(s, "row ")
	check(all(any(r.startswith(n + " |") and "cut=0" in r for r in rows) for n in WIDE), "names of 44 and 48 characters are shown whole", rows)
	info = having(s, "info ")
	check(any(l.startswith("Findings ") for l in info) and "> the whole report" in info, "the counts and the way to the report", info)

	def shown(lines):
		return [r.split(" |")[0] for r in having(lines, "row ") if "shown=1" in r]

	before, again = section(log, "browser three scrolled"), section(log, "browser three read again")
	check(shown(before) and shown(before)[0] != WIDE[0] and "srm_test_row_01" not in shown(before), "the wheel moves the selected row out of sight", shown(before))
	check(len(having(again, "row ")) == len(having(before, "row ")) + 1 and shown(again) == shown(before),
		"a new file does not move the list", (shown(before), shown(again)))
	check(any(r.startswith("srm_test_row_01 |") and "selected=1" in r for r in having(again, "row ")), "and the selection stays", having(again, "row "))
	held, free = section(log, "browser three held"), section(log, "browser three let go")
	check(shown(held) and shown(held)[0] != "a %s b" and not having(held, "row srm_test_held |") and having(free, "row srm_test_held |"),
		"the list waits while its scroll box is held, then it shows the new file", (having(held, "row "), having(free, "row ")))
	check(shown(held) == shown(free), "and stays where the box left it", (shown(held), shown(free)))
	for part in ("let go", "opened again"):
		s = section(log, "browser three %s unsaved" % part)
		check(having(s, "browser page=list tab=unsaved"), "a button takes the mouse after the box was held (%s)" % part, s[:1])
	s = section(log, "browser three hostile")
	check(any(l.startswith("a %s b was checked") for l in having(s, "status ")), "a name with blanks and a percent sign is checked", s)
	s = section(log, "browser three hostile renamed")
	check(any(l.startswith("a %s b is now my_d_name.") for l in having(s, "status ")), "and renamed", having(s, "status "))
	s = section(log, "browser three locked")
	check("the time line cannot be read" in having(s, "info ") and "main menu only" not in " ".join(having(s, "info ")),
		"a time line that cannot be read is named as such", s)
	check("TAS: built in" in having(s, "info "), "and it does not say that no TAS tool was used", having(s, "info "))
	s = section(log, "browser three stopped")
	check("The check was stopped." in having(s, "status ") and having(s, "button check caption=Check") and "checking=0" in " ".join(s),
		"Stop ends a long check", s)
	s = section(log, "browser three level")
	check("srm_test_level needs the level l99_escape, which is not installed." in having(s, "status "), "a level that is not installed is named", having(s, "status "))
	s = section(log, "browser three save name")
	field = (having(s, "field ") or [""])[0]
	check(re.match(r"my_take_2_l01_escape_\d+-\d\d$", field), "Save offers a reduced name", field)
	s = section(log, "browser three unsaved deleted")
	check("My Take (2) was removed." in having(s, "status ") and not os.path.exists(os.path.join(unsaved, "My Take (2).srdm")),
		"Delete on the Unsaved tab", having(s, "status "))
	s = section(log, "browser three closed")
	check(having(s, "browser closed, owner=free"), "the Close button closes", s)
	pictures(h, ("checked", "read_again", "locked", "unsaved"), "768", checks)


def tree_state(folder):
	"""{path below folder: (size, sha256)} of every file."""
	state = {}
	for parent, _, names in os.walk(folder):
		for name in names:
			path = os.path.join(parent, name)
			with open(path, "rb") as f:
				state[os.path.relpath(path, folder)] = (os.path.getsize(path), hashlib.sha256(f.read()).hexdigest())
	return state


def game_import(h, config, check, checks):
	"""Case import: srm_demos_import in the main menu, then the browser lists the new demo. The game copy's demos folder
	keeps its fixtures; the case removes what it added."""
	root = demos_dir(h)
	projects = os.path.join(root, "projects")
	source = os.path.abspath(os.path.join(h.OUT_DIR, NAME, "import_source"))
	source2 = os.path.abspath(os.path.join(h.OUT_DIR, NAME, "import_source2"))
	source3 = os.path.abspath(os.path.join(h.OUT_DIR, NAME, "import_source3"))
	fixtures = os.environ.get("TAS_SRM_FIXTURES", IMPORT_FIXTURES)
	fixture = os.path.join(fixtures, IMPORT_FIXTURE + ".srdm")
	with open(fixture, "rb") as f:
		data = f.read()
	with open(os.path.join(fixtures, IMPORT_FIXTURE2 + ".srdm"), "rb") as f:
		data2 = f.read()
	take_id = data[16:32].hex()
	take_id2 = data2[16:32].hex()
	project = "%s_import_test.srproj" % take_id[:8]
	project2 = "%s_second_take.srproj" % take_id2[:8]
	last = os.path.join(root, "import_from.txt")

	def here():
		"""The takes in demos\\ by take id."""
		found = {}
		for name in os.listdir(root) if os.path.isdir(root) else []:
			if name.lower().endswith(".srdm"):
				with open(os.path.join(root, name), "rb") as f:
					found[f.read(32)[16:].hex()] = name
		return found

	if take_id in here() or take_id2 in here():
		check(False, "the import fixtures are not in the demos folder", here())
		return
	# A copy of a take that is in demos\ already (a row "here already" beside the new ones), when the fixture is there.
	bar = os.path.join(root, "fx_bar.srdm")
	shutil.rmtree(source, ignore_errors=True)
	shutil.rmtree(source2, ignore_errors=True)
	shutil.rmtree(source3, ignore_errors=True)
	os.makedirs(source3)
	os.makedirs(os.path.join(source, "projects"))
	os.makedirs(os.path.join(source2, "projects"))
	with open(os.path.join(source, IMPORT_NAME), "wb") as f:
		f.write(data)
	with open(os.path.join(source, "junk.srdm"), "wb") as f:
		f.write(b"this is not a demo\n" * 20)
	with open(os.path.join(source, "projects", project), "w", newline="\n") as f:
		f.write("srproj 1\ntake %s\ntake_name import_test\nhud groups=31742 model=1\npreset 1080p60\nend\n" % take_id)
	# The view's source: the take of the console's import (here already by then), a new one with its project, a copy of
	# a take that is in demos\, a file that is no demo.
	with open(os.path.join(source2, IMPORT_NAME), "wb") as f:
		f.write(data)
	with open(os.path.join(source2, "Second Take.srdm"), "wb") as f:
		f.write(data2)
	if os.path.exists(bar):
		shutil.copyfile(bar, os.path.join(source2, "Bar Copy.srdm"))
	with open(os.path.join(source2, "junk.srdm"), "wb") as f:
		f.write(b"this is not a demo\n" * 20)
	with open(os.path.join(source2, "notes.txt"), "w") as f:
		f.write("a file that is not a demo\n")
	# A take whose file name is no use (nothing is left of it), as the fixture starts in l01_escape: its copy is named after its
	# date, its level and its run. By then the console has imported the same take as import_test_demo; the case removes that.
	with open(os.path.join(source3, "___.srdm"), "wb") as f:
		f.write(data)
	with open(os.path.join(source2, "projects", project2), "w", newline="\n") as f:
		f.write("srproj 1\ntake %s\ntake_name second_take\nhud groups=31742 model=1\npreset 1080p60\nend\n" % take_id2)
	before = tree_state(source)
	before2 = tree_state(source2)
	before3 = tree_state(source3)
	demos_before = set(os.listdir(root)) if os.path.isdir(root) else set()
	projects_existed = os.path.isdir(projects)
	last_text = open(last, "rb").read() if os.path.exists(last) else None

	def fill(text):
		text = text.replace("VNOTES", os.path.join(source2, "notes.txt")).replace("THIRDSRC", source3)
		text = text.replace("VSRC", source2).replace("VFILE", os.path.join(source2, IMPORT_NAME))
		text = text.replace("SOURCE", source).replace("FILE", os.path.join(source, IMPORT_NAME)).replace("OWN", root + "\\")
		return text.replace("MISSING", os.path.join(source, "no_such_folder"))

	text = fill(GAME_IMPORT)
	try:
		h.install_test(NAME, script(text, "768"))
		h.write_config(config, NAME, video_mode="1024x768")
		seen = {}

		def free_the_take():
			# What the console and the view imported is read now: the take that the console imported first would make the third
			# folder "here already", so it goes.
			new_file, mine_file = os.path.join(root, "import_test_demo.srdm"), os.path.join(projects, project)
			seen["new"] = open(new_file, "rb").read() if os.path.exists(new_file) else None
			seen["project"] = open(mine_file, "rb").read() if os.path.exists(mine_file) else None
			seen["temporary"] = [n for n in os.listdir(root) if n.lower().startswith("~srm_import_")]
			seen["added"] = sorted(set(os.listdir(root)) - demos_before)
			seen["last"] = open(last, "rb").read() if os.path.exists(last) else None
			h.remove_file(new_file)
			h.remove_file(mine_file)

		count = 4 if os.path.exists(bar) else 3
		waits = waits_for(h, GAME_IMPORT, {"import_1": summary, "import_2": summary, "import_3": summary, "import_4": summary,
			"there": has("row import_test_demo |"), "there_read": has("info length "),
			"typed": listed(count), "read": times_read, "pasted": lambda lines: listed(count)(lines) and any(l.startswith("Import Test Demo |") and "selected=1" in l
				for l in having(dump(lines), "imp ")),
			"no_demo": has("status is not a demo (*.srdm)."), "no_folder": has("status does not exist."), "own": has("status use Save"),
			"relisted": listed(count, "button import caption=Import enabled=1"), "relisted_again": listed(count, "button import_all caption=Import all enabled=1"),
			"one_listed": listed(count, "button import caption=Import enabled=1"), "one": has("browser page=list", "status Imported ", "info length "),
			"removed": lambda lines: has("browser page=list")(lines) and not any(l.startswith("second_take |") for l in having(dump(lines), "row ")),
			"again": listed(count), "all": has("browser page=list", "status Imported ", "row second_take |"), "freed": lambda lines: "last" in seen})
		waits["[tas_test] fallback prep"] = free_the_take
		result = h.run_game(1500, on_line=waits)
		for line in result.log_lines:
			if line.startswith((PREFIX, "! ", "[tas_test]")):
				h.note("import: " + line)
		problem = h.run_problem(result)
		check(not problem, "game import without problem", problem)
		log = result.log_lines
		folder = source.lower()

		s = section(log, "import first")
		check(any(l.lower() == "import: reading " + folder for l in s), "the folder is read", s)
		check("import %s: imported as import_test_demo, 1 project" % IMPORT_NAME in s, "the demo comes in under its reduced name, with its project", s)
		check("import junk.srdm: not a demo" in s, "a file that is not a demo is named as such", s)
		check(any(l.lower() == ("Imported 1 demo and 1 project from %s; 1 is not a demo." % source).lower() for l in s), "the summary", s)
		check(seen.get("new") == data, "demos\\import_test_demo.srdm is a byte copy", seen.get("new") is not None)
		check(seen.get("project") == open(os.path.join(source, "projects", project), "rb").read(), "the project is in demos\\projects",
			seen.get("project") is not None)
		check(not seen.get("temporary"), "no temporary file is left", seen.get("temporary"))
		check(seen.get("added") == sorted({"import_test_demo.srdm", "second_take.srdm", "import_from.txt", "projects"} - demos_before),
			"nothing else came into demos\\ (no junk): the console's and the view's demo", seen.get("added"))
		check(seen.get("last") is not None and seen["last"].decode("utf-8").strip().lower() == source2.lower(),
			"import_from.txt names the folder of the last import (the view's)", seen.get("last"))

		s = section(log, "import second")
		check("import %s: here already" % IMPORT_NAME in s and not any("imported as" in l for l in s),
			"a second import says here already and copies nothing", s)
		check(any(l.lower() == ("Nothing was imported from %s; 1 was here already, 1 is not a demo." % source).lower() for l in s),
			"and its summary", s)
		s = section(log, "import file")
		check([l.lower() for l in s] == [("import: reading " + source).lower(), ("import %s: here already" % IMPORT_NAME).lower(),
			("Nothing was imported from %s; 1 was here already." % source).lower()], "a file in quotes: that file alone", s)
		check(not [n for n in os.listdir(root) if n.lower().startswith("import_test_demo_")], "no second copy", os.listdir(root))
		s = section(log, "import own")
		check(s == ["srm_demos_import: these are this game's demos; use Save"], "this game's own folder is refused", s)
		s = section(log, "import empty")
		check(len(s) == 1 and s[0].startswith("srm_demos_import: no file or folder given"), "no path is refused", s)
		s = section(log, "import missing")
		check(len(s) == 1 and s[0].startswith("srm_demos_import: ") and s[0].endswith(" does not exist"), "a missing path is refused", s)
		s = section(log, "import listed")
		check(any(l.startswith("row import_test_demo | ") and "selected=1" in l for l in s), "the browser lists the new demo", s)
		check(tree_state(source) == before, "the source is unchanged (sizes and hashes)", tree_state(source))

		# The import view.
		def imp(lines, name):
			return next((l for l in having(lines, "imp ") if l.startswith(name + " |")), "")

		s = section(log, "view saved")
		check(all(having(s, "button %s caption=%s enabled=1" % b) for b in (("open", "Open"), ("check", "Check"), ("rename", "Rename"),
			("delete", "Delete"), ("folder", "Folder"), ("import", "Import"), ("close", "Close"))), "the bottom row has seven buttons, Import among them",
			having(s, "button "))
		s = section(log, "view opened")
		check(having(s, "browser page=import") and not having(s, "imp ") and any("Esc goes back" in l for l in having(s, "status ")),
			"Import opens the view, with an empty list", s)
		places = (having(s, "places ") or [""])[0]
		check("Last used" in places and "Downloads" in places and "Documents" in places and "Desktop" in places,
			"the places that exist are shown, the last folder of an import too", places)
		check(having(s, "button import caption=Import enabled=0") and having(s, "button import_all caption=Import all enabled=0") and
			having(s, "button back caption=Back enabled=1"), "Import and Import all wait for a list; Back is there", having(s, "button "))
		s = section(log, "view typed")
		rows = having(s, "imp ")
		check(len(rows) == (4 if os.path.exists(bar) else 3), "a typed folder and Enter list it: the files of the folder", rows)
		check(imp(s, "Second Take").startswith("Second Take | new |") and "selected=1" in imp(s, "Second Take"),
			"the first new row is selected", rows)
		check(imp(s, "Import Test Demo").startswith("Import Test Demo | here already |") and imp(s, "junk").startswith("junk | not a demo |") and
			(not os.path.exists(bar) or imp(s, "Bar Copy").startswith("Bar Copy | here already |")), "states: new, here already, not a demo", rows)
		check(all("cut=0" in r and "shown=1" in r for r in rows), "every cell fits its column at 1024 by 768", rows)
		check("new: Import copies it as second_take" in having(s, "info "), "the right side names the name it gets", having(s, "info "))
		check(having(s, "button import caption=Import enabled=1") and having(s, "button import_all caption=Import all enabled=1"),
			"Import and Import all are on", having(s, "button "))
		check(not any("info line too wide" in l for l in s), "no line of the right side is wider than its pane", s)
		typed_info = having(s, "info ")

		# The facts of a row are those of the Saved list: the time line is read for the rows, the first level and the run are
		# the same text in both (the list used to say "menu" for every row).
		def cells(line):
			return [c.strip() for c in line.split(" | ")]

		def run_of(line):
			found = re.search(r"run (\d+:\d\d(?::\d\d)?)(\.\d+)?", line)
			return found.group(1) if found else ("no run" if line.endswith("no run") else None)

		def line_of(lines, start):
			return next((l for l in lines if l.startswith(start)), "")

		s = section(log, "view read")
		rows_read = having(s, "imp ")
		check(len(rows_read) == len(rows) and all("cut=0" in r and "shown=1" in r for r in rows_read),
			"after the time lines are read every cell still fits", rows_read)
		check(cells(imp(s, "Second Take"))[2] == "l12_stancia", "the level cell of a take that starts in a level: its first level, not menu",
			imp(s, "Second Take"))
		check(cells(imp(s, "Import Test Demo"))[2] == "l01_escape" and (not os.path.exists(bar) or cells(imp(s, "Bar Copy"))[2] == "l05_bar"),
			"and of the other rows", rows_read)
		check(not any("..." in c for c in sum((cells(r)[:6] for r in rows_read if "| not a demo |" not in r), [])), "no cell waits for its time line",
			rows_read)
		read_info = having(s, "info ")
		check(any(l.startswith("l12_stancia") for l in read_info) and not any("main menu only" in l for l in read_info),
			"the right side names the level, not main menu only", read_info)
		second_cells = cells(imp(s, "Second Take"))
		s = section(log, "view junk")
		check("selected=1" in imp(s, "junk") and any(l.startswith("not a demo") for l in having(s, "info ")) and
			having(s, "button import caption=Import enabled=0") and having(s, "button import_all caption=Import all enabled=1"),
			"a file that is not a demo: named, Import is off", s)
		s = section(log, "view pasted")
		check("selected=1" in imp(s, "Import Test Demo") and len(having(s, "imp ")) == len(rows),
			"a pasted path of a file (in quotes) lists its folder and selects that file", having(s, "imp "))
		def refused(lines, what):
			# A refusal leaves no list: no rows, no right side, Import and Import all off.
			check(not having(lines, "imp ") and not having(lines, "info ") and having(lines, "button import caption=Import enabled=0") and
				having(lines, "button import_all caption=Import all enabled=0"), what + ": no rows, no right side, Import and Import all off", lines)

		s = section(log, "view not a demo")
		check(any("is not a demo (*.srdm)." in l for l in having(s, "status ")), "a file that is not a demo is refused, with the reason", having(s, "status "))
		refused(s, "a file that is not a demo")
		s = section(log, "view relisted")
		check(len(having(s, "imp ")) == len(rows) and having(s, "button import caption=Import enabled=1"), "a folder lists again after a refusal", s)
		s = section(log, "view missing")
		check(any(l.endswith(" does not exist.") for l in having(s, "status ")), "a missing folder is said", having(s, "status "))
		refused(s, "a missing folder")
		s = section(log, "view relisted again")
		check(len(having(s, "imp ")) == len(rows) and having(s, "button import_all caption=Import all enabled=1"), "and lists again", s)
		s = section(log, "view own")
		check("these are this game's demos; use Save" in having(s, "status "), "this game's own folder is refused in the view", having(s, "status "))
		refused(s, "this game's own folder")
		s = section(log, "view one")
		check(having(s, "browser page=list tab=saved") and "selected=1" in " ".join(l for l in having(s, "row ") if l.startswith("second_take |")),
			"Import of the selected row: back on the Saved tab, the new demo selected", having(s, "row "))
		check(any(l.startswith("Imported 1 demo and 1 project from ") for l in having(s, "status ")), "with the summary in the status line", having(s, "status "))
		check("import Second Take.srdm: imported as second_take, 1 project" in section(log, "view one") + section(log, "view removed"),
			"and in the log", section(log, "view one"))
		check(len(having(s, "button ")) == 7, "the list's seven buttons are back", having(s, "button "))
		saved_info = having(s, "info ")
		# The same strings in both views: the levels line, the length and the run, for the demo that was just imported.
		length_at = next((i for i, l in enumerate(saved_info) if l.startswith("length ")), -1)
		import_at = next((i for i, l in enumerate(read_info) if l.startswith("length ")), -1)
		check(length_at > 0 and import_at > 0 and saved_info[length_at] == read_info[import_at] and saved_info[length_at - 1] == read_info[import_at - 1],
			"the right side of the import view and the Saved list say the same levels, length and run", (read_info, saved_info))
		saved_run = run_of(line_of(saved_info, "length "))
		check(saved_run is not None and second_cells[3] == saved_run, "and the run cell is the run that the Saved list shows", (second_cells, saved_info))
		s = section(log, "view removed")
		check(not any(l.startswith("second_take |") for l in having(s, "row ")) and any("Second Take" in l or "second_take" in l for l in having(s, "status ")),
			"Delete of the imported demo", s)
		s = section(log, "view again")
		check(having(s, "browser page=import") and imp(s, "Second Take").startswith("Second Take | new |") and
			any(l.lower().endswith(os.path.basename(source2).lower()) for l in having(s, "from ")), "the place Last used lists the last folder again", s)
		s = section(log, "view all")
		check(having(s, "browser page=list tab=saved") and any(l.startswith("second_take |") and "selected=1" in l for l in having(s, "row ")) and
			any(l.startswith("Imported 1 demo from ") for l in having(s, "status ")), "Import all: the new demo comes, the Saved tab selects it", s)
		s = section(log, "view back")
		check(having(s, "browser page=list tab=saved"), "Esc in the view goes back to the Saved tab", s)
		new2 = os.path.join(root, "second_take.srdm")
		check(os.path.exists(new2) and open(new2, "rb").read() == data2, "demos\\second_take.srdm is a byte copy", os.path.exists(new2))
		mine2 = os.path.join(projects, project2)
		check(os.path.exists(mine2) and open(mine2, "rb").read() == open(os.path.join(source2, "projects", project2), "rb").read(),
			"its project is in demos\\projects", os.path.exists(mine2))
		check(tree_state(source2) == before2, "the view's source is unchanged (sizes and hashes)", tree_state(source2))
		pictures(h, ("import_list", "import_done"), "768", checks)

		# A file name that is no use gives srm_<date>_<first level>_<run>, the level and the run of the time line (as Save offers
		# for an unsaved demo): the copy of the fixture that starts in l01_escape, with the run that its row in the view shows.
		s = section(log, "import fallback")
		stem = next((m.group(1) for m in (re.match(r"import ___\.srdm: imported as (\S+)$", l) for l in s) if m), "")
		run_cell = cells(imp(section(log, "view read"), "Import Test Demo"))[3]
		parts = [int(x) for x in re.findall(r"\d+", run_cell)] if run_cell not in ("no run", "a run") else []
		suffix = "%d-%02d" % (sum(parts[:-2]) * 60 + parts[-2], parts[-1]) if len(parts) >= 2 else "norun"
		check(re.match(r"srm_\d{4}-\d\d-\d\d_\d\d-\d\d-\d\d_l01_escape_%s$" % suffix, stem) is not None,
			"a file named ___ is imported as srm_<date>_l01_escape_<run>, not as menu", (stem, run_cell, s))
		fallback = os.path.join(root, stem + ".srdm")
		check(stem and os.path.exists(fallback) and open(fallback, "rb").read() == data, "and it is a byte copy", fallback)
		check(tree_state(source3) == before3, "the third source is unchanged", tree_state(source3))

		# And at 1920 by 1080.
		h.install_test(NAME, script(fill(GAME_IMPORT_WIDE), "1080"))
		h.write_config(config, NAME, video_mode="1920x1080")
		for name in (new2, mine2):
			h.remove_file(name)
		result = h.run_game(1500, on_line=waits_for(h, GAME_IMPORT_WIDE, {"wide": lambda lines: listed(None)(lines) and times_read(lines)}))
		for line in result.log_lines:
			if line.startswith((PREFIX, "! ", "[tas_test]")):
				h.note("import wide: " + line)
		problem = h.run_problem(result)
		check(not problem, "game import (1920 by 1080) without problem", problem)
		s = section(result.log_lines, "view wide")
		check(len(having(s, "imp ")) == len(rows) and all("cut=0" in r for r in having(s, "imp ")), "the same list at 1920 by 1080, every cell fits", having(s, "imp "))
		pictures(h, ("import",), "1080", checks)
		check(tree_state(source2) == before2, "the view's source is unchanged after the second game", tree_state(source2))
	finally:
		for name in os.listdir(root) if os.path.isdir(root) else []:
			if name.lower().startswith(("import_test_demo", "second_take", "~srm_import_")) or (name.lower().endswith(".srdm") and name not in demos_before):
				h.remove_file(os.path.join(root, name))
		h.remove_file(os.path.join(projects, project))
		h.remove_file(os.path.join(projects, project2))
		if not projects_existed and os.path.isdir(projects) and not os.listdir(projects):
			os.rmdir(projects)
		if last_text is None:
			h.remove_file(last)
		else:
			with open(last, "wb") as f:
				f.write(last_text)
		shutil.rmtree(source, ignore_errors=True)
		shutil.rmtree(source2, ignore_errors=True)
		shutil.rmtree(source3, ignore_errors=True)
	left = sorted(set(os.listdir(root)) - demos_before) if os.path.isdir(root) else []
	check(not left, "everything the case added is removed", left)
