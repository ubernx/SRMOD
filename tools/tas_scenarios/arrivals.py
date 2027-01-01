"""Levels and arrival points (Task 4 of plan 3, spec 10.3, 4.2).

tas_editor_levels lists the levels of the game graph, tas_editor_arrivals <level> the arrival
points into a level: one per level changer of the spawn file that leads there. Both work in the
main menu, where no level and no ALife simulator exist, and inside a loaded game.

First game start: in the main menu "tas_editor_levels" and "tas_editor_arrivals l05_bar", then a
load of tas_test_bar (the harness's copy of the fixture save tasdev_bar_south, at the southern
arrival point of the Bar) and the same two commands in the game. Second game start: the load
first, so the spawn file is read for the first time inside a game, then the two commands.

Checks: l05_bar and l01_escape are listed as present on disk; the Bar has at least two arrival
points; one of them comes from the southern neighbour (l02_garbage) and lies within 1 m of the
centre of the start zone of bar.ltx (the default bartas route from before the editor; the numbers
are written here: the scenario never opens that file); the lists are the same in the menu, in the
game after the menu, and in a game that read the spawn file first; the spawn file is read once per
process (one "arrivals: read" line per game start, none for the second call).

The replayer is off, so the user's level script of the Bar does not start.
"""
import math

NAME = "arrivals"
ORDER = 130

OVERRIDES = {
	"tas_replayer": "0",
	"tas_replayer_level_scripts": "0",
	"tas_replayer_saveloaded_default": "0",
}

START_ZONE = (327.039, 5.042, -161.451)
SOUTH = "l02_garbage"

MENU_THEN_GAME = """@log arrivals menu begin
@timeout 240
@wait_menu
tas_editor_levels
tas_editor_arrivals l05_bar
@log arrivals menu end
start server(tas_test_bar/single/alife/load) client(localhost)
@wait_level
@log arrivals game begin
tas_editor_levels
tas_editor_arrivals l05_bar
@log arrivals game end
@flush
quit
"""

GAME_FIRST = """@timeout 240
@wait_menu
start server(tas_test_bar/single/alife/load) client(localhost)
@wait_level
@log arrivals first begin
tas_editor_levels
tas_editor_arrivals l05_bar
@log arrivals first end
@flush
quit
"""


def section(lines, name):
	"""The [tas_editor] level and arrival lines between "[tas_test] arrivals <name> begin" and "... end"."""
	result = []
	inside = False
	for line in lines:
		if line == "[tas_test] arrivals %s begin" % name:
			inside = True
		elif line == "[tas_test] arrivals %s end" % name:
			inside = False
		elif inside and line.startswith(("[tas_editor] level", "[tas_editor] arrival")) and not line.startswith("[tas_editor] arrivals: "):
			result.append(line)
	return result


def fields(line):
	"""The key=value words of a line as a dictionary."""
	result = {}
	for word in line.split(" "):
		if "=" in word:
			key, value = word.split("=", 1)
			result[key] = value
	return result


def arrivals(lines):
	return [fields(line) for line in lines if line.startswith("[tas_editor] arrival ")]


def distance(pos):
	try:
		x, y, z = [float(v) for v in pos.split(",")]
	except ValueError:
		return float("inf")
	return math.sqrt((x - START_ZONE[0]) ** 2 + (y - START_ZONE[1]) ** 2 + (z - START_ZONE[2]) ** 2)


def run(h, options):
	h.install_saves({"tas_test_bar": "tasdev_bar_south"})
	checks = []

	h.install_test("arrivals", MENU_THEN_GAME)
	h.write_config(OVERRIDES, "arrivals")
	result = h.run_game()
	problem = h.run_problem(result)
	checks.append((not problem, "arrivals menu then game driver finished" + (": " + problem if problem else "")))
	menu = section(result.log_lines, "menu")
	game = section(result.log_lines, "game")
	reads = result.lines("[tas_editor] arrivals: ")
	for line in reads:
		h.note("arrivals menu then game: %s" % line)

	levels = [fields(line) for line in menu if line.startswith("[tas_editor] level ")]
	present = dict((l.get("name"), l.get("present")) for l in levels)
	# The install lacks some levels of the game graph (development levels): one of them must be listed
	# as not present, or a flag that is always set would pass.
	ok = present.get("l05_bar") == "1" and present.get("l01_escape") == "1" and "0" in present.values() and \
		"[tas_editor] levels end count=%d" % len(levels) in menu
	checks.append((ok, "levels listed" if ok else "levels listed: %r" % menu[:40]))

	bar = arrivals(menu)
	ok = len(bar) >= 2 and all(a.get("level") == "l05_bar" for a in bar) and \
		"[tas_editor] arrivals end level=l05_bar count=%d" % len(bar) in menu
	checks.append((ok, "bar arrivals listed (%d)" % len(bar) if ok else "bar arrivals listed: %r" % [l for l in menu if "arrival" in l]))

	south = [a for a in bar if a.get("from") == SOUTH]
	near = [a for a in south if distance(a.get("pos", "")) <= 1.0]
	ok = len(near) >= 1
	checks.append((ok, "southern arrival matches the user's start zone (%.3f m)" % distance(near[0]["pos"]) if ok
		else "southern arrival matches the user's start zone: from %s %r" % (SOUTH, south)))

	read_once = len(reads) == 1 and reads[0].startswith("[tas_editor] arrivals: read ")

	h.install_test("arrivals_first", GAME_FIRST)
	h.write_config(OVERRIDES, "arrivals_first")
	result = h.run_game()
	problem = h.run_problem(result)
	checks.append((not problem, "arrivals game first driver finished" + (": " + problem if problem else "")))
	first = section(result.log_lines, "first")
	reads = result.lines("[tas_editor] arrivals: ")
	for line in reads:
		h.note("arrivals game first: %s" % line)
	read_once = read_once and len(reads) == 1 and reads[0].startswith("[tas_editor] arrivals: read ")

	ok = bool(menu) and menu == game and menu == first
	checks.append((ok, "same list in menu and in game" if ok
		else "same list in menu and in game: menu %d lines, game %d, game first %d; differences %r"
			% (len(menu), len(game), len(first), [l for l in game + first if l not in menu][:6])))
	checks.append((read_once, "spawn file read once per process" if read_once else "spawn file read once per process: %r" % reads))
	return checks
