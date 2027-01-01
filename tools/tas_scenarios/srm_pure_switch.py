"""srm_pure in a level: what is off at 1, what is refused, what a switch ends, and fifty switches with a body in motion.

Part tools (Cordon, the save of the srm_demo scenarios; PURE_PARTS=tools): real input is synthetic (-tas_test).
	0	a marker is on the picture, away at 1 and back at 0. The strafebot writes lines for the jumps, a take holds the
		text of the position display, numpad * speeds the game time up; the time keys are allowed in runs, so srm_pure 1 and 0 leave that as it is. With
		tas_strafebot_smoothcam 1 the view follows a steered jump for ten more seconds; srm_pure 1 ends that too. A script is started; it lends tas_lockstep 1.
	1	the script has ended, tas_lockstep is the player's 0 and not the lent 1; no line of the strafebot for the same jumps, no
		position display in a take, numpad * and / work; every refused command says so; F6 saves in
		the pause (the hard reload by hand) and in play; settings typed now are kept.
	0	the settings typed meanwhile are in effect. srm_pure 1 is refused while the
		development host holds the frames and while the TAS browser is open.
Part load (Cordon; PURE_PARTS=load): numpad * and a save. It runs with the factor of the save, loaded at srm_pure 1 as at 0, a switch does not
	change that, and SrmPureActive does not name it.
Part plain (Cordon, without -tas_test; PURE_PARTS=plain): a test file moves the actor, so srm_pure 1 is refused while one runs.
Part stamp (l12_stancia, the save gunjump of ignore_item_collision; PURE_PARTS=stamp): the fact "dropped item without collision"
	of SrmPureActive (@pure_active). It comes with a drop at tas_ignore_item_collision 1, stays with the switch at 0, is away at
	srm_pure 1 and back at 0, ends when the actor takes the item, comes with a second drop and ends with the level.
Part left (Cordon; PURE_PARTS=left): what only a load ends, and the camera. A level that was loaded with the replayer on keeps the luck of the
	AI, a weather of sv_setweather stays: SrmPureActive names both at srm_pure 0 and 1, until a load, and
	counts them as what only a load ends (the label then does not offer the switch). A replayer that was on for a
	while in a level that was loaded without it leaves nothing. srm_pure 1 ends a flight of demo_play. sv_setenvtime does not move the clock.
Part body (Radar, the user's save tas_radmain; PURE_PARTS=body): the actor drags the corpse of rad_stalker_dead (left shift and
	use) back and forth while srm_pure changes 50 times between 1 and 0. A corpse that lies still falls asleep within seconds
	and an actor on top does not wake it; a dragged one stays awake. A dump before every switch and after the last one shows
	that it is awake and has moved since the dump before. ph_frequency and ph_iterations are not the stock values, so every
	switch changes the solver. The game must run to its end and the settings must be those of the start.
"""
import os
import re
import shutil
import struct

NAME = "srm_pure_switch"
ORDER = 441

REFUSED = ("tas_replayer_run", "tas_replayer_exec jump", "tas_replayer_reload", "tas_replayer_dump main", "tas_replayer_selftest state",
	"tas_editor", "tas_editor_browser", "tas_editor_open x", "tas_editor_new x", "tas_editor_dev ticks 1", "tas_editor_physics_dump", "tas_trace x", "tas_trace_stop",
	"tas_marker_point", "tas_marker_zone 1,1,1,0,0", "tas_marker_point_change 1|0,0,0", "tas_marker_remove 1", "tas_marker_remove_all", "tas_marker_list",
	"+trail", "-trail", "tas_strafebot_rearm", "quickhardload", "sv_setenvtime 12:0:0", "sv_setweather default", "demo_play x")
BODY_SAVE_FROM, BODY_SAVE = "tas_radmain", "tas_test_pure_body"
BODY_ID = 10822
BODY_PLACE = "590.817 -52.443 -272.797"	# on the corpse (hand_play)
BODY_AIM = "yaw(-14.349);pitch(80);waitPH(10)"	# at the corpse (hand_play)
BODY_VALUES = {"tas_strafebot": "on", "tas_lockstep_auto": "on", "tas_zone_crows": "on", "ph_frequency": "50.00000", "ph_iterations": "25",
	"g_eventdelay": "0", "tas_strafebot_kick_margin": "0.0025", "srm_show_position": "on"}
SWITCHES = 50
STAMP_SAVE_FROM, STAMP_SAVE, STAMP_LEVEL = "gunjump", "tas_test_pure_stamp", "l12_stancia"
STAMP_BACK = "894.18 0.2 -225.53"	# the dropped rifle then lies half a metre in front
STAMP_FACT = "dropped item without collision"
POSITION_GROUP = 13	# of the 2D list (Stats.cpp); the display is drawn letter by letter, and only with the timer or the speedometer
SMOOTH_ON = ["tas_strafebot_smoothcam_fadetime 10000", "tas_strafebot_smoothcam 1", "tas_strafebot_debug 1"]
SMOOTH_OFF = ["tas_strafebot_debug 0", "tas_strafebot_smoothcam 0", "tas_strafebot_smoothcam_fadetime 0"]
JUMP = re.compile(r"^\[strafebot\] ")
ACTOR = re.compile(r"^\[tas_test\] actor tick=\d+ pos=(\S+) (\S+) (\S+) .* gtime=([0-9A-Fa-f]{16})")


def key(name, ms=200):
	return ["tas_test_input now key %s down" % name, "@wait_ms %d" % ms, "tas_test_input now key %s up" % name, "@wait_ms 200"]


def jumps(count=3):
	lines = ["tas_test_input now key kW down", "@wait_ms 600"]
	for _ in range(count):
		lines += ["tas_test_input now key kSPACE down", "@wait_ms 150", "tas_test_input now key kSPACE up", "@wait_ms 900"]
	return lines + ["tas_test_input now key kW up", "@wait_ms 300"]


def shot(name):
	return ["tas_editor_ui screenshot " + name, "@wait_frames 5"]


def clock(name):
	"""The game clock two seconds apart."""
	return ["@log %s a" % name, "@actor", "@wait_ms 2000", "@log %s b" % name, "@actor", "@log -"]


def time_key(name):
	"""The same after numpad *; numpad / puts the factor back."""
	return key("kMULTIPLY") + clock(name) + key("kDIVIDE")


def actor(c, lines, name):
	at = lines.index("[tas_test] " + name) if "[tas_test] " + name in lines else len(lines)
	return next((match for match in map(ACTOR.match, lines[at:]) if match), None)


def game_seconds(c, lines, name):
	a, b = actor(c, lines, name + " a"), actor(c, lines, name + " b")
	return (int(b.group(4), 16) - int(a.group(4), 16)) / 1000.0 if a and b else -1.0


def green(h, name):
	"""Pixels in the green of the marker, and the picture as PNG for the eye."""
	image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % name))
	if not image:
		return -1
	h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", name + ".png"))
	count = 0
	for row in image["rows"]:
		count += sum(1 for r, g, b in zip(row[0::3], row[1::3], row[2::3]) if g > 150 and r < 100 and b < 100)
	return count


def tools(h, c, checks):
	c.set_aside(h, "left_before_" + NAME)
	h.install_saves({c.SAVE: c.SAVE_FROM})
	quick = [os.path.join(h.saves_dir(), "%s_quicksave%s" % (os.environ.get("USERNAME", ""), extension)) for extension in (".sav", ".dds")]
	markers = os.path.join(h.APPDATA, "tas_markers")
	aside = os.path.join(h.OUT_DIR, "srm_pure_quicksave")
	os.makedirs(aside, exist_ok=True)
	for path in quick:
		if os.path.exists(path):
			shutil.move(path, os.path.join(aside, os.path.basename(path)))
	had_markers = os.path.isdir(markers)
	# The way back in front of SMOOTH_ON: the jumps before can end at the wall, and a jump against it turns no view. Three jumps, because now and then
	# a single one is not steered (1 of 4 games); the view of the first steered one goes on for ten seconds.
	config = c.base_config(srm_pure="0", tas_strafebot="1", tas_strafebot_log="1", srm_show_position="1", srm_timer="1", tas_lockstep_auto="1",
		tas_replayer_saveloaded_default="0", renderer=os.environ.get("TAS_RENDERERS", "renderer_r2").split(",")[0])
	lines = ["@timeout 200", "@wait_menu", c.load_line(c.SAVE), "@wait_level", "@wait_ms 1500", "tas_marker_point", "tas_test_input now move 0 900"] + key("kS", 900) \
		+ shot("srm_pure_0") + ["srm_pure 1"] + shot("srm_pure_1") + ["srm_pure 0"] + shot("srm_pure_2") + ["tas_test_input now move 0 -900", "@wait_ms 300", "srm_demos_record 1", "@log jumps 0"] \
		+ jumps() + ["@log -", "srm_demos_record 0", "@wait_ms 1000"] + time_key("clock 0") \
		+ key("kMULTIPLY") + ["srm_pure 1"] + clock("kept 1") + ["srm_pure 0"] + clock("kept 0") + key("kDIVIDE") \
		+ key("kS", 2500) + SMOOTH_ON + jumps() + ["@log smooth before", "@wait_ms 300", "srm_pure 1", "@wait_frames 5", "srm_pure 0", "@log smooth after", "@wait_ms 500", "@log -"] + SMOOTH_OFF \
		+ ["+trail", "tas_replayer 1", "tas_trace srm_pure_switch", "tas_replayer_exec waitPH(100000)", "@wait_script_start", "@wait_ms 300", "@log lent", "tas_lockstep", "@log switch",
			"srm_pure 1", "@log -", "@wait_frames 3", "@log given back", "tas_test_input dump", "tas_lockstep", "tas_replayer", "srm_pure", "@log -"] \
		+ ["srm_demos_record 1", "@log jumps 1"] + jumps() + ["@log -", "srm_demos_record 0", "@wait_ms 1000"] + time_key("clock 1") + clock("clock 1 back") + ["@log refused"] + list(REFUSED) + ["@log -"] \
		+ key("kPAUSE") + ["@log save paused"] + key("kF6") + ["@log -"] + key("kPAUSE") + ["@log save"] + key("kF6") + ["@wait_ms 1000", "@log -",
			"@log typed", "tas_strafebot 0", "tas_lockstep 3", "tas_strafebot_side 1", "tas_strafebot_side 7", "tas_strafebot", "@log -",
			"srm_pure 0", "@log values", "tas_strafebot", "tas_lockstep", "tas_strafebot_side", "tas_replayer", "@log -", "tas_lockstep 0", "tas_replayer 0", "@wait_frames 5"] \
		+ ["tas_marker_remove_all", "tas_editor_dev ticks 1", "@wait_frames 5", "@log held", "srm_pure 1", "@log -", "tas_editor_dev off", "@wait_frames 5",
			"tas_editor", "@wait_frames 10", "@log browser", "srm_pure 1", "srm_pure", "@log -"]
	try:
		result = c.play(h, NAME + "_tools", lines + ["@flush", "quit"], config, flags=("-tas_test",))
		saved_quick = os.path.exists(quick[0])
	finally:
		for path in quick:
			kept = os.path.join(aside, os.path.basename(path))
			if os.path.exists(path):
				os.remove(path)
			if os.path.exists(kept):
				shutil.move(kept, path)
		if not had_markers:
			shutil.rmtree(markers, ignore_errors=True)
	log = result.log_lines
	checks.append(c.ran(h, result, "tools"))

	def count(name):
		return sum(1 for line in c.section(log, name) if JUMP.match(line))

	checks.append((count("jumps 0") > 0, "0: the strafebot works (%d lines)" % count("jumps 0")))
	checks.append((count("jumps 1") == 0, "1: no line of the strafebot (%d)" % count("jumps 1")))
	for pure in ("0", "1"):
		fast = game_seconds(c, log, "clock " + pure)
		checks.append((fast > 1000, "%s: numpad * speeds the game time up (%.0f s of game time in 2 s)" % (pure, fast)))
	back = game_seconds(c, log, "clock 1 back")
	checks.append((0 < back < 60, "1: numpad / puts the factor back (%.1f s)" % back))
	kept = [game_seconds(c, log, "kept 1"), game_seconds(c, log, "kept 0")]
	checks.append((all(seconds > 1000 for seconds in kept), "a switch to srm_pure 1 and back leaves numpad * on (%.0f and %.0f s)" % tuple(kept)))
	smooth = [sum(1 for line in c.section(log, "smooth " + name) if line.startswith("[strafebot] smoothcam frame")) for name in ("before", "after")]
	checks.append((smooth[0] > 0 and smooth[1] == 0, "the smooth view of a jump ends with srm_pure 1 (%d frames before, %d after)" % tuple(smooth)))
	greens = [green(h, "srm_pure_%d" % i) for i in range(3)]
	checks.append((greens[0] > 100 and greens[2] > 100 and 0 <= greens[1] < 10, "the marker: green pixels at 0, 1, 0: %s" % greens))
	takes = [c.read_take(path) for path in sorted(c.demo_files(h).values(), key=os.path.getmtime)]
	texts = [sum(1 for _, group, _ in take.texts if group == POSITION_GROUP) for take in takes]
	checks.append((len(texts) == 2 and texts[0] > 0 and texts[1] == 0, "the position display: its texts in the takes at 0 and 1: %s" % texts))
	checks.append((c.section(log, "lent") == ["- tas_lockstep 1"], "0: the script lends lockstep: %s" % c.section(log, "lent")))
	switch = "\n".join(c.section(log, "switch"))
	checks.append(("[tas_trace] stopped" in switch, "the switch ends the trace of the script"))
	given = c.section(log, "given back")
	checks.append((bool(given) and " st=-1 " in given[0] and "- tas_lockstep 0" in given and any(line.startswith("- tas_replayer on (no effect") for line in given) and "- srm_pure 1" in given,
		"1: the script has ended, the lent value was not kept: %s" % given))
	refused = c.section(log, "refused")
	missing = [command for command in REFUSED if "! %s: refused while srm_pure 1" % command.split(" ")[0] not in refused]
	checks.append((not missing and len(refused) == len(REFUSED), "1: %d commands are refused with one line each%s" % (len(REFUSED), ": not " + ", ".join(missing) if missing else "")))
	paused, playing = "\n".join(c.section(log, "save paused")), "\n".join(c.section(log, "save"))
	checks.append(("sav" in paused and "sav" in playing and saved_quick, "1: F6 saves in the pause and in play (%r; %r)" % (paused, playing)))
	typed = c.section(log, "typed")
	checks.append((typed.count("- tas_lockstep: kept, no effect while srm_pure 1") == 1 and any("Invalid syntax" in line for line in typed)
		and "- tas_strafebot off" in typed, "1: typed values are kept: %s" % typed))
	values = c.section(log, "values")
	checks.append((values == ["- tas_strafebot off", "- tas_lockstep 3", "- tas_strafebot_side 1", "- tas_replayer on"], "0: they are in effect: %s" % values))
	checks.append((any("refused" in line for line in c.section(log, "held")), "refused while the frames are held: %s" % c.section(log, "held")))
	browser = c.section(log, "browser")
	checks.append((any("refused" in line for line in browser) and "- srm_pure 0" in browser, "refused while the browser is open: %s" % browser))


def load(h, c, checks):
	h.install_saves({c.SAVE: c.SAVE_FROM})
	fast = "tas_test_pure_fast"

	def loaded(name):
		return ["load " + fast, "@wait_frames 5", "@wait_level"] + clock(name)

	lines = ["@timeout 200", "@wait_menu", c.load_line(c.SAVE), "@wait_level", "@wait_ms 1500"] + key("kMULTIPLY") + ["save " + fast, "@wait_ms 1500", "srm_pure 1"] \
		+ loaded("load 1") + ["@log fact 1", "@pure_active", "srm_pure 0"] + clock("load 1, then 0") + loaded("load 0") + ["@log fact 0", "@pure_active", "srm_pure 1"] + clock("load 0, then 1") \
		+ ["@delete_save " + fast, "@flush", "quit"]
	result = c.play(h, NAME + "_load", lines, c.base_config(srm_pure="0", renderer=os.environ.get("TAS_RENDERERS", "renderer_r2").split(",")[0]), flags=("-tas_test",))
	log = result.log_lines
	checks.append(c.ran(h, result, "load"))
	for name in ("load 1", "load 1, then 0", "load 0", "load 0, then 1"):
		seconds = game_seconds(c, log, name)
		checks.append((seconds > 1000, "a save with the factor of numpad *, %s: %.0f s of game time in 2 s" % (name, seconds)))
	for name in ("fact 1", "fact 0"):
		names = next((line for line in log[log.index("[tas_test] " + name):] if line.startswith("[tas_test] pure_active ")), "") if "[tas_test] " + name in log else ""
		checks.append((bool(names) and "game time" not in names, "%s: the factor is not named: %s" % (name, names)))


def plain(h, c, checks):
	h.install_saves({c.SAVE: c.SAVE_FROM})
	lines = ["@timeout 200", "@wait_menu", c.load_line(c.SAVE), "@wait_level", "@wait_ms 1500", "@log start", "@actor", "@log switch", "srm_pure 1", "srm_pure", "@log -",
		"@wait_ms 1000", "@move_up 3", "@log moved", "@actor", "@log still", "srm_pure", "@log -", "@flush", "quit"]
	result = c.play(h, NAME + "_plain", lines, c.base_config(srm_pure="0", renderer=os.environ.get("TAS_RENDERERS", "renderer_r2").split(",")[0]))
	log = result.log_lines
	checks.append(c.ran(h, result, "plain"))
	switch = c.section(log, "switch")
	checks.append(("! srm_pure 1 refused: a test file runs" in switch and "- srm_pure 0" in switch, "refused while a test file runs without -tas_test: %s" % switch))
	height = [struct.unpack(">f", bytes.fromhex(match.group(2)))[0] if match else 0.0 for match in (actor(c, log, "start"), actor(c, log, "moved"))]
	rise = height[1] - height[0]
	checks.append((rise > 1 and c.section(log, "still") == ["- srm_pure 0"], "the test file moved the actor (%.2f m up), at srm_pure 0: %s" % (rise, c.section(log, "still"))))


def stamp(h, c, checks):
	h._copy_save(h.scenario_helper("ignore_item_collision").BACKUP_DIR, STAMP_SAVE_FROM, STAMP_SAVE)
	h.hide_level_scripts(STAMP_LEVEL)
	config = c.base_config(srm_pure="0", tas_ignore_item_collision="0", tas_event_log="1", renderer=os.environ.get("TAS_RENDERERS", "renderer_r2").split(",")[0])

	def look(name):
		return ["@log stamp " + name, "@pure_active"]

	drop = ["tas_ignore_item_collision 1"] + key("kG") + ["@wait_ms 500"]
	# The rifle lies at the feet, nearer than the lowest gaze, and never quite the same way: a step back, then use while the
	# gaze goes over the ground in rows. The actor may take it again after 2 s.
	take = ["@move_to " + STAMP_BACK, "@wait_ms 2500", "tas_test_input now move 0 3000", "tas_test_input now move -800 0", "@wait_ms 300"]
	for i in range(108):
		take += ["tas_test_input now key kF down", "@wait_ms 30", "tas_test_input now key kF up",
			"tas_test_input now move %s" % ("0 -60" if i % 9 == 8 else "-200 0" if i // 9 % 2 else "200 0"), "@wait_ms 70"]
	lines = ["@timeout 200", "@wait_menu", c.load_line(STAMP_SAVE), "@wait_level", "tas_test_nohit 1", "@wait_ms 2000", "tas_test_input now move 0 3000", "@wait_ms 300"] + look("start") \
		+ drop + look("dropped") + ["tas_ignore_item_collision 0"] + look("switch 0") + ["srm_pure 1"] + look("pure 1") + ["srm_pure 0"] + look("pure 0") \
		+ take + look("taken") + ["@wait_ms 1500"] + drop + ["tas_ignore_item_collision 0"] + look("dropped again") + ["disconnect", "@wait_menu", "@wait_ms 500"] + look("menu") + ["@flush", "quit"]
	result = c.play(h, NAME + "_stamp", lines, config, flags=("-tas_test",))
	log = result.log_lines
	checks.append(c.ran(h, result, "stamp"))
	events = [line for line in log if re.match(r"^\[tas_event\] .*\b(drop|take) ", line)]
	for name, wanted in (("start", False), ("dropped", True), ("switch 0", True), ("pure 1", False), ("pure 0", True), ("taken", False), ("dropped again", True), ("menu", False)):
		at = log.index("[tas_test] stamp " + name) if "[tas_test] stamp " + name in log else len(log)
		line = next((line for line in log[at:] if line.startswith("[tas_test] pure_active ")), None)
		has = line is not None and STAMP_FACT in line[len("[tas_test] pure_active "):].split(", ")
		checks.append((line is not None and has == wanted, "the fact of a dropped item, %s: %s (%s)" % (name, "there" if has else "not there", line)))
	h.note("stamp: the drops and takes: %s" % events)


LUCK, WEATHER = "AI luck of a replay (load a save)", "weather set by hand (load a save)"
ANEW = "stock, seeded anew after a replay"


def left(h, c, checks):
	h.install_saves({c.SAVE: c.SAVE_FROM})
	flight = os.path.join(h.saves_dir(), "tas_test_flight.xrdemo")
	with open(flight, "wb") as f:		# a camera that stands still, one matrix per key
		f.write(struct.pack("<16f", 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1) * 200)

	def look(name):
		return ["@wait_frames 5", "@log left " + name, "@pure_active"]

	def again():
		return ["load " + c.SAVE, "@wait_frames 5", "@wait_level", "@wait_ms 500"]

	lines = ["@timeout 200", "@wait_menu", c.load_line(c.SAVE), "@wait_level", "@wait_ms 1000"] + look("replayer on") + ["tas_replayer 0"] + look("off") + ["tas_lockstep 1"] + look("lockstep") + ["tas_lockstep 0"] \
		+ ["srm_pure 1"] + look("pure 1") + again() + look("pure 1, loaded") + ["srm_pure 0"] \
		+ ["tas_replayer 1", "@wait_ms 1500", "tas_replayer 0"] + look("for a while") + ["tas_replayer 1", "@wait_frames 3", "tas_lockstep 1", "@wait_ms 1000", "tas_lockstep 0", "tas_replayer 0"] + look("for a while, lockstep") \
		+ ["sv_setweather default"] + look("weather") + ["srm_pure 1"] + look("weather, pure 1") + ["srm_pure 0"] \
		+ ["tas_replayer 1", "load " + c.SAVE, "@wait_frames 5", "@wait_level", "@wait_ms 500", "tas_replayer 0", "sv_setweather default"] + look("both") + again() + look("weather, loaded") \
		+ ["sv_setweather default", "disconnect", "@wait_menu", "@wait_ms 500"] + look("menu") + [c.load_line(c.SAVE), "@wait_level", "@wait_ms 500"] + look("loaded from the menu") \
		+ ["@log time a", "@actor", "sv_setenvtime 3:0:0", "@wait_ms 1000", "@log time b", "@actor"] + look("time") \
		+ ["@log flight", "demo_play tas_test_flight", "@wait_frames 60", "@wait_ms 500", "@log flight pure 1", "srm_pure 1", "@wait_frames 5", "@log -", "srm_pure 0", "@wait_ms 500", "@flush", "quit"]
	try:
		result = c.play(h, NAME + "_left", lines, c.base_config(srm_pure="0", tas_replayer="1", tas_replayer_saveloaded_default="0",
			renderer=os.environ.get("TAS_RENDERERS", "renderer_r2").split(",")[0]), flags=("-tas_test",))
	finally:
		os.remove(flight)
	log = result.log_lines
	checks.append(c.ran(h, result, "left"))
	for name, luck, weather, words in (("replayer on", False, False, "repeated at every load and tick"), ("off", True, False, ANEW + "; those of the AI repeat until the next load"),
			("lockstep", False, False, "stock; repeated ones were in use before"), ("pure 1", True, False, ANEW + "; those of the AI repeat until the next load"),
			("pure 1, loaded", False, False, ANEW), ("for a while", False, False, ANEW), ("for a while, lockstep", False, False, ANEW),
			("weather", False, True, ANEW), ("weather, pure 1", False, True, ANEW), ("both", True, True, ANEW + "; those of the AI repeat until the next load"), ("weather, loaded", False, False, ANEW), ("menu", False, False, ANEW),
			("loaded from the menu", False, False, ANEW), ("time", False, False, ANEW)):
		at = log.index("[tas_test] left " + name) if "[tas_test] left " + name in log else len(log)
		names = next((line for line in log[at:] if line.startswith("[tas_test] pure_active ")), "[tas_test] pure_active none")[len("[tas_test] pure_active "):].split(", ")
		seeds = next((line for line in log[at:] if line.startswith("[tas_test] random_words ")), " | none").split(" | ")[1]
		stay = next((line for line in log[at:] if line.startswith("[tas_test] pure_until_load ")), "none").split(" ")[-1]
		checks.append((stay == str(luck + weather), "left, %s: %s of the names stay until a load" % (name, stay)))
		checks.append((names != ["none"] and (LUCK in names, WEATHER in names, seeds) == (luck, weather, words), "left, %s: %s; %s" % (name, ", ".join(names), seeds)))
	times = [int(match.group(4), 16) / 1000.0 if match else 0.0 for match in (actor(c, log, "time a"), actor(c, log, "time b"))]
	checks.append((0 < times[1] - times[0] < 60, "sv_setenvtime does not move the clock of the sky (%.1f s from the line before it to a second behind it)" % (times[1] - times[0])))
	flights = [c.section(log, name) for name in ("flight", "flight pure 1")]		# the line with the frame rate comes when a flight ends that got through its 50 frames of precache
	checks.append((any("Playing demo" in line for line in flights[0]) and [any(line.startswith("* [DEMO] FPS") for line in lines) for lines in flights] == [False, True],
		"srm_pure 1 ends the flight of demo_play: %s" % flights))


def body_state(lines):
	"""(awake, pose) of the corpse in the lines of one tas_editor_physics_dump, None without it."""
	head = next((line for line in lines if line.startswith("[tas_editor] phys id=%d " % BODY_ID)), None)
	bones = [line for line in lines if line.startswith("[tas_editor] phys bones id=%d " % BODY_ID)]
	return (" active=1 " in head, bones) if head and bones else None


def body(h, c, checks):
	h.install_user_save(BODY_SAVE_FROM, BODY_SAVE)
	config = c.base_config(srm_pure="0", renderer=os.environ.get("TAS_RENDERERS", "renderer_r2").split(",")[0], **BODY_VALUES)
	names = list(BODY_VALUES)
	lines = ["@timeout 200", "@wait_menu", c.load_line(BODY_SAVE), "@wait_level", "tas_test_nohit 1", "@move_to " + BODY_PLACE, "tas_replayer 1", "@wait_ms 1000",
			"tas_replayer_exec " + BODY_AIM, "@wait_script", "@wait_frames 5", "tas_replayer 0", "tas_test_input now key kLSHIFT down", "@wait_frames 5"] + key("kF") + ["tas_test_input now key kLSHIFT up", "@log before"] \
		+ names + ["@log -"]
	for i in range(SWITCHES):
		if i % 10 == 0:
			lines += ["tas_test_input now key %s up" % ("kW" if i % 20 else "kS"), "tas_test_input now key %s down" % ("kS" if i % 20 else "kW")]
		lines += ["@log body %d" % i, "tas_editor_physics_dump 4", "@log -", "srm_pure 1", "@wait_frames %d" % (1 + i % 7), "srm_pure 0", "@wait_frames %d" % (1 + i % 4),
			"@wait_ms 40"]	# at least one physics step of 20 ms between two dumps
	lines += ["@log body %d" % SWITCHES, "tas_editor_physics_dump 4", "@log -", "tas_test_input now key kS up", "tas_test_input now key kW up", "@log after"] + names + ["@log -", "@wait_ms 1500", "@log end", "@flush", "quit"]
	result = c.play(h, NAME + "_body", lines, config, flags=("-tas_test",))
	log = result.log_lines
	checks.append(c.ran(h, result, "body"))
	before, after = c.section(log, "before"), c.section(log, "after")
	checks.append((len(before) == len(names) and before == after, "%d switches: the settings are those of the start%s" % (SWITCHES, "" if before == after else ": %s, %s" % (before, after))))
	switches = sum(1 for line in log if line.startswith("- srm_pure 1: "))
	checks.append((switches == SWITCHES, "%d switches to 1" % switches))
	states = [body_state(c.section(log, "body %d" % i)) for i in range(SWITCHES + 1)]
	awake = sum(1 for state in states if state and state[0])
	moved = sum(1 for a, b in zip(states, states[1:]) if a and b and a[1] != b[1])
	checks.append((awake == SWITCHES + 1 and moved == SWITCHES, "the body is awake at %d of %d dumps and moved during %d of %d switches" % (awake, SWITCHES + 1, moved, SWITCHES)))


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	checks = []
	parts = os.environ.get("PURE_PARTS", "tools,load,plain,stamp,left,body").split(",")
	if "tools" in parts:
		tools(h, c, checks)
	if "load" in parts:
		load(h, c, checks)
	if "plain" in parts:
		plain(h, c, checks)
	if "stamp" in parts:
		stamp(h, c, checks)
	if "left" in parts:
		left(h, c, checks)
	if "body" in parts:
		body(h, c, checks)
	c.set_aside(h, NAME)
	return checks
