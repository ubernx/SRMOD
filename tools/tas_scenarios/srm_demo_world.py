"""Takes full of what the hooks of xrGame record (package P19b): characters, shots, hits, anomalies, artifacts, items,
dialogs, weather, saves and loads.

	cordon	the harness save (Cordon, no weapon): walking among the rookies, inventory and PDA, the actor put into an anomaly and beside it, bolts,
			another weather and back, a save, the main menu over the level, a quick load
	bar		the user's save barplate (Bar, a pistol and a grenade), recorded from inside the level on: shots in the bunker full of
			characters, a bolt, the grenade at the actor's own feet
	cnpp	the user's save cnppclimbstart (CNPP, an AK-74, a medkit and an artifact): shots, a helicopter and soldiers around, the
			medkit, the key that speeds the game time up, a thunderstorm, the rifle dropped and taken again
	edit	the multiplayer dialog of the main menu with letters typed into the player's name and the CD key (their texts have to be stored
			as '*' only), then the harness save: a command by a bound key and one by a script

cnpp and edit end with the death of the actor by a fall, in edit with something in his hands.

The keys are those of the private user.ltx of the game copy. The user's saves are only read; without one of them its take alone
fails. Passes when each take is closed, dropped nothing, has no NOTE record of kind 1 or 6 and no finding of the verifier, and
holds every record of its list. The takes are moved to intermediate/tas_tests/srm_demo/srm_demo_world_<take>.

Environment: TAS_RENDERERS, its first entry (default renderer_r1); TAS_WORLD_TAKES: a list of the names above (default: all);
SRM_DEMO_SELFCHECK=1: the self-check of the hooks (srm_demo_common). With a test build of the exe and xrGame the tables of the hook
times are printed and held against L.3 (the shots, the menu and the loads are in them, so it is no gate run).
"""
import os

NAME = "srm_demo_world"
ORDER = 106
QUICK = "tas_test_srmworld_quick"
SAVES = {"cordon": None, "bar": "barplate", "cnpp": "cnppclimbstart", "edit": None}
BIND_KEY, BIND_COMMAND, SCRIPT_COMMAND = "kHOME", "srm_demos_status", "main_menu off"
CNPP_FALL = "919.1 90 -292.6"
TYPED = "zjxw"		# letters that no text of the game holds in this order

# The records of E.6a that a take must hold: (stream, number, name). First those of every take.
COMMON = [("WORLD", 1, "SPAWN"), ("WORLD", 3, "X"), ("WORLD", 4, "POSE"), ("WORLD", 5, "BLENDS"), ("WORLD", 6, "SPINS"), ("WORLD", 8, "MASK"),
	("WORLD", 10, "TICK"), ("ENV", 1, "LIGHT"), ("ENV", 3, "WEATHER"), ("FX", 1, "CREATE"), ("FX", 2, "PLAY"), ("FX", 4, "PARENT"), ("FX", 5, "DESTROY"),
	("FX", 9, "LIVE"), ("ACTOR", 1, "A"), ("ACTOR", 2, "SLOW"), ("CAM", 2, "PP"), ("CAM", 3, "HUDSET"), ("CAM", 4, "HUDX"), ("CAM", 5, "HUDB"),
	("CAM", 6, "HUDT"), ("INPUT", 3, "LEVEL"), ("INPUT", 4, "LOOK")]
LOAD = [("EVT", 5, "LOADTITLE"), ("EVT", 7, "MENU"), ("EVT", 14, "SAVE_LOAD"), ("EVT", 16, "TIMEFACTOR")]
DEATH = [("EVT", 18, "DEATH")]
SHOOTING = [("EVT", 20, "SHOT"), ("FX", 6, "WALLMARK"), ("FX", 7, "BULLET"), ("FX", 8, "BULLETEND")]
OWN = {"cordon": LOAD + [("WORLD", 2, "DESPAWN"), ("EVT", 6, "QUICKLOAD"), ("EVT", 17, "HIT"), ("EVT", 13, "SAVE_WRITTEN")],
	"bar": SHOOTING + [("FX", 3, "STOP")],
	"edit": LOAD + DEATH + [("EVT", 1, "CMD")],
	"cnpp": LOAD + SHOOTING + DEATH + [("EVT", 21, "USE"), ("EVT", 19, "ITEM"), ("ENV", 4, "BOLT")]}


def press(key, ms, hold=100):
	return ["tas_test_input now key %s down" % key, "@wait_ms %d" % hold, "tas_test_input now key %s up" % key, "@wait_ms %d" % ms]


def button(ms, hold):
	return ["tas_test_input now btn 0 down", "@wait_ms %d" % hold, "tas_test_input now btn 0 up", "@wait_ms %d" % ms]


def turn(dx, dy, ms=300):
	return ["tas_test_input now move %d %d" % (dx, dy), "@wait_ms %d" % ms]


def fire(slot, times):
	lines = press(slot, 2500) + press("kR", 3500)
	for k in range(times):
		lines += button(700, 350) + turn(60 if k % 2 else -90, 25 if k % 3 else -40)
	return lines


def bolt():
	return press("k6", 1500) + button(2500, 600)


def fall(place):
	"""From high above a place: the actor dies at the ground (from 60 m he survived the CNPP fall in 2 of 5 runs, bleeding, with 0.4 % health), and the death camera stands metres away in the first frame (F1 of playtest
	w2-p19b-lanec-r1)."""
	return ["@move_to " + place, "@wait_ms 9000"]


def click(x, y):
	"""The menu's cursor into the upper left corner, then to a place of the 1024 x 768 dialog, and a click (window of 1280 x 720, UICursor.cpp's factor 1.5)."""
	return turn(-6000, -6000) + turn(int(x * 2 * 1280 / 1024 / 1.5), int(y * 2 * 720 / 768 / 1.5)) + button(500, 100)


def typed():
	return [line for letter in TYPED for line in press("k" + letter.upper(), 150)]


def multiplayer():
	"""The multiplayer dialog of the main menu, the fourth line of the menu without a level, on its tab "Options": with the list of
	servers the dialog draws over 2000 commands, and behind the limit of 1024 the two texts would be cut (NOTE 5)."""
	return 3 * press("kDOWN", 400) + press("kRETURN", 2500) + click(414, 205) + click(344, 155) + typed() + click(735, 155) + typed() + \
		["@wait_ms 1000"] + press("kESCAPE", 500)


def edit(c):
	# Escape in the menu over a level: its script executes "main_menu off".
	return ["@wait_ms 3000", "bind_console %s %s" % (BIND_COMMAND, BIND_KEY)] + press(BIND_KEY, 500) + ["unbind_console " + BIND_KEY, "main_menu on",
		"@wait_ms 1500"] + press("kESCAPE", 1500) + turn(-600, 60) + bolt() + fall("-62.7 80 169.5")


def cordon(c):
	return c.play_lines(10) + press("kI", 2500) + \
		press("kI", 1000) + press("kP", 2500) + press("kP", 1000) + ["sv_setweather rain", "@wait_ms 2000", "@move_to -62.7 20.5 169.5", "@wait_ms 2000", "@move_to -52.7 21.5 169.5",
		"@wait_ms 1000"] + \
		turn(-600, 60) + bolt() + turn(300, 0) + bolt() + c.play_lines(10) + ["sv_setweather default", "@wait_ms 500", "save " + QUICK, "@wait_ms 1500",
		"main_menu on", "@wait_ms 2000", "main_menu off", "@wait_ms 1500", "load " + QUICK, "@wait_frames 5", "@wait_level", "@wait_ms 5000"] + c.play_lines(5)


def bar(c):
	return fire("k2", 8) + c.play_lines(5) + fire("k2", 8) + bolt() + fire("k2", 6) + \
		press("k4", 2000) + turn(0, 900) + button(7000, 300)


def cnpp(c):
	return fire("k3", 6) + press("kLBRACKET", 1500) + press("kMULTIPLY", 1500) + press("kDIVIDE", 1500) + ["sv_setweather stancia2", "@wait_ms 1000"] + \
		fire("k3", 6) + c.play_lines(20) + bolt() + turn(0, 600) + press("k3", 2500) + press("kG", 2000) + press("kF", 1500) + press("k3", 2500) + fall(CNPP_FALL)


def lines_of(c, take, save):
	play = {"cordon": cordon, "bar": bar, "cnpp": cnpp, "edit": edit}[take](c)
	start = ["srm_demos_record 1", "@wait_ms 1500"]
	load = [c.load_line(save), "@wait_level", "@log world level"]
	# The take of the Bar begins inside the level: the effects that live already have to come with their places.
	menu = multiplayer() if take == "edit" else []
	return ["@timeout 400", "@wait_menu"] + c.selfcheck_lines() + (load + start if take == "bar" else start + menu + load) + play + \
		["@log world end", "srm_demos_status", "srm_demos_record 0", "@wait_ms 2000", "@flush", "quit"]


def judge(h, c, take, result):
	checks = [c.ran(h, result, take)] + c.selfcheck_checks(take, result.log_lines) + c.hook_time_checks(h, take, result.log_lines)
	tables = c.capture_tables(result.log_lines)
	checks.append((tables is not None and tables > 0, "%s: tables of the game capture: %s KiB" % (take, tables)))
	rows = c.describe(h, take, c.demo_files(h))
	if len(rows) != 1:
		return checks + [(False, "%s: %d takes, not one" % (take, len(rows)))]
	_, demo, report = rows[0]
	checks.append((c.sound(demo, report), "%s: closed, nothing dropped, verifier: %s%s" % (take, report.get("File"),
		"; damaged: " + ", ".join(demo.damaged) if demo.damaged else "")))
	odd = [(kind, count) for kind, count in demo.notes if kind in (1, 6)]
	checks.append((not odd, "%s: no NOTE of kind 1 or 6%s" % (take, ": %s" % odd[:6] if odd else "")))
	missing = [name for stream, number, name in COMMON + OWN[take] if not demo.count(stream, number)]
	checks.append((not missing, "%s: every record of its list is in the take%s" % (take, ", missing: " + " ".join(missing) if missing else "")))
	if demo.deaths:
		late = [(t - death) // 1000 for death in demo.deaths for t in demo.hudx if 0 <= t - death < 1000000]
		checks.append((not late, "%s: no HUD model behind the death: the game draws none from the death camera%s" % (take,
			", HUDX %s ms later" % late[:5] if late else "")))
	if take == "edit":
		checks += judge_edit(c, demo)
	found = c.findings(report)
	checks.append((not found, "%s: no finding%s" % (take, ": " + "; ".join(found) if found else "")))
	for key in ("Listed", "Unknown"):
		if report.get(key):
			h.note("%s verifier: %s %s" % (take, key, report[key]))
	return checks


def judge_edit(c, demo):
	commands = demo.commands()
	wanted = [(BIND_COMMAND.split()[0], c.ORIGIN_BIND), (SCRIPT_COMMAND.split()[0], c.ORIGIN_SCRIPT)]
	masked = {text for mask, _, text in demo.texts if mask}
	clear = {text for mask, _, text in demo.texts if not mask}
	# No text of a control goes into a message: one of them can be the player's CD key.
	bare = sum(1 for text in masked if text.strip("*"))
	leaks = sum(1 for text in clear if TYPED in text.lower().replace("-", ""))
	# The field of the CD key writes a hyphen behind every fourth character, so its text is the longer one.
	return [(not [w for w in wanted if w not in commands], "edit: a command of a key has origin 1, one of a script origin 3"),
		(max(map(len, masked), default=0) > len(TYPED) and not bare and not leaks,
		"edit: %d different texts of edit controls, up to %d characters, %d with anything but '*', %d typed texts in clear"
		% (len(masked), max(map(len, masked), default=0), bare, leaks))]


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	c.set_aside(h, "left_before_" + NAME)
	renderer = os.environ.get("TAS_RENDERERS", "renderer_r1").split(",")[0]
	checks = []
	for take in os.environ.get("TAS_WORLD_TAKES", "cordon,bar,cnpp,edit").split(","):
		save = c.SAVE if SAVES[take] is None else "tas_test_srmworld_" + take
		try:
			h.install_saves({save: SAVES[take] or c.SAVE_FROM})
		except Exception as error:
			checks.append((False, "%s: not recorded: %s" % (take, error)))
			continue
		result = c.play(h, NAME + "_" + take, lines_of(c, take, save), c.base_config(renderer=renderer), timeout_s=600, flags=("-tas_test",))
		checks += judge(h, c, take, result)
		c.set_aside(h, NAME + "_" + take)
	return checks
