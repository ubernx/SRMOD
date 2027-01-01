"""Records the demos that the playback scenarios of the srm demo system open (plan 2026-12-15, rule 4 of section 2):

	fx_cordon	the harness save, 60 s of play by synthetic input: walking, turning, jumping, bolts thrown
	fx_loads	a new game, a save and its load on the same level, a level change (the Bar to the Garbage, through
				the changer)
	fx_run		on the harness save: timer start, two splits, reset
	fx_shot		the user's save cnppclimbstart (only read): the rifle is loaded and fired, soldiers around
	fx_bar		the user's save barplate (only read): the play of srm_demo_world in the Bar, some 80 s among 35 stalkers

They are written by the build under test, as <APPDATA>/demos/fx_*.srdm of the private application data folder, and stay
there: the other srm_demo scenarios leave these names alone (srm_demo_common.set_aside). Never commit one. A fixture of an
earlier run is moved to intermediate/tas_tests/srm_demo/fixture_before first. Passes when every file is closed, dropped
nothing and holds what its line above says.

The plan wants a shot and a kill in fx_cordon. The harness save carries no weapon (binoculars and bolts only), so there
the "shot" is a thrown bolt, and fx_shot has the real ones. It is made from cnppclimbstart because that is the only save
of the user with a rifle and rounds for it (cnpptower: an empty AK-74, no ammunition, nobody within 60 m). Whether
somebody dies in it is not steered; the scenario counts the fired rounds in a save made after the take. Without that save
in the user's folder fx_shot alone fails, without barplate fx_bar; the others are recorded.
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import sav_probe

NAME = "srm_demo_fixture"
ORDER = 105		# behind srm_owner, which moves the whole demos folder away, and before srm_demo_null_effect
QUICK = "tas_test_srmfx_quick"
CHANGE_KEY = "tas_test_srmfx_change"
BAR_FROM, BAR = "barplate", "tas_test_srmfx_bar"
SHOT_FROM, SHOT, SHOT_END = "cnppclimbstart", "tas_test_srmfx_shot", "tas_test_srmfx_shot_end"


def stop_and_save(name):
	return ["srm_demos_record 0", "@wait_ms 1500", "srm_demos_savecurrent " + name, "@wait_ms 1500"]


def throw():
	return ["tas_test_input now key k6 down", "@wait_ms 100", "tas_test_input now key k6 up", "@wait_ms 1500",
		"tas_test_input now btn 0 down", "@wait_ms 600", "tas_test_input now btn 0 up", "@wait_ms 1500"]


def cordon(c):
	return ["@timeout 200", "@wait_menu", "srm_demos_record 1", c.load_line(c.SAVE), "@wait_level"] + throw() + c.play_lines(25) + \
		throw() + c.play_lines(30) + stop_and_save("fx_cordon") + ["@log fixture end", "@flush", "quit"]


def cordon_config(c):
	# The timer is part of the recorded 2D list. A desktop profile can put
	# it outside the 1280x720 frame before srm_demo_effectors ever sees it.
	return c.base_config(srm_timer="on", srm_timer_x="0", srm_timer_y="0", srm_timer_size="1",
		srm_timer_draw_map_time="on", srm_timer_map_active_color="0x00BFFF", srm_timer_map_idle_color="0x00BFFF")


def loads(c, lc):
	return ["@timeout 300", "@wait_menu", "srm_demos_record 1", "start server(all/single/alife/new) client(localhost)", "@wait_level",
		"@wait_ms 5000", "save " + QUICK, "@wait_ms 1000", "load " + QUICK, "@wait_frames 5", "@wait_level", "@wait_ms 5000",
		"tas_replayer 1", "tas_replayer_level_scripts 1", "load " + lc.SAVE, "@wait_script_start", "@wait_script", "@wait_frames 30", "@wait_level", "@wait_ms 5000"] + \
		stop_and_save("fx_loads") + ["@log fixture end", "@flush", "quit"]


def timer(c):
	return ["@timeout 120", "@wait_menu", c.load_line(c.SAVE), "@wait_level", "@wait_ms 1000", "timer_reset", "srm_demos_record 1",
		"@wait_ms 2000", "timer_start_split", "@wait_ms 4000", "timer_start_split", "@wait_ms 4000", "timer_start_split", "@wait_ms 4000",
		"timer_reset", "@wait_ms 1500", "srm_demos_savecurrent fx_run", "@wait_ms 1500", "@log fixture end", "@flush", "quit"]


def press(key, ms):
	return ["tas_test_input now key %s down" % key, "@wait_ms 100", "tas_test_input now key %s up" % key, "@wait_ms %d" % ms]


def shot(c):
	fire = []
	for _ in range(4):
		fire += ["tas_test_input now btn 0 down", "@wait_ms 400", "tas_test_input now btn 0 up", "@wait_ms 1500"]
	return ["@timeout 200", "@wait_menu", "srm_demos_record 1", c.load_line(SHOT), "@wait_level", "@wait_ms 1000"] + press("k3", 2500) + \
		press("kR", 4000) + fire + stop_and_save("fx_shot") + ["save " + SHOT_END, "@wait_ms 1000", "@log fixture end", "@flush", "quit"]


def bar(c, world):
	return ["@timeout 400", "@wait_menu", "srm_demos_record 1", c.load_line(BAR), "@wait_level", "@wait_ms 1000"] + world.bar(c) + stop_and_save("fx_bar") + \
		["@log fixture end", "@flush", "quit"]


def rifle_rounds(h, path):
	"""The rounds of the actor's AK-74 and of his boxes for it, in a save."""
	if not os.path.isfile(path):
		return None
	_, objects = h.scenario_helper("srm_demo_null_effect").save_parts(sav_probe.unpack(path))
	# Behind the names of a spawn packet: game type, RP, position, angle, respawn time, then id and parent.
	ids = [struct.unpack_from("<HH", spawn, 2 + len(section) + 1 + len(name) + 1 + 28) for section, name, spawn, _ in objects]
	actor = next(own for (own, _), o in zip(ids, objects) if o[0] == "actor")
	total = 0
	for (_, parent), (section, _, _, update) in zip(ids, objects):
		if parent == actor and section == "wpn_ak74":
			total += struct.unpack_from("<H", update, len(update) - 7)[0]
		elif parent == actor and section.startswith("ammo_5.45x39"):
			total += struct.unpack_from("<H", update, len(update) - 2)[0]
	return total


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	lc = h.scenario_helper("levelchange_common")
	c.set_aside(h, "fixture_before", fixtures=True)
	h.install_saves({c.SAVE: c.SAVE_FROM, lc.SAVE: lc.SAVE_FROM})
	for level in ("l01_escape", "l05_bar", "l02_garbage"):
		h.hide_level_scripts(level)
	h.install_appdata_script(CHANGE_KEY + ".ltx", lc.script_text("srm_demo_fixture", lc.YES_EVENTS))
	checks = []
	users = {"fx_shot": (SHOT_FROM, SHOT), "fx_bar": (BAR_FROM, BAR)}
	replayer = c.base_config(tas_replayer_level_scripts_early="1")		# the replayer itself is switched on for the Bar only
	for name, lines, config in (("fx_cordon", cordon(c), cordon_config(c)), ("fx_loads", loads(c, lc), replayer), ("fx_run", timer(c), c.base_config()),
			("fx_shot", shot(c), c.base_config()), ("fx_bar", bar(c, h.scenario_helper("srm_demo_world")), c.base_config())):
		if name in users:
			try:
				h.install_user_save(*users[name])
			except FileNotFoundError as error:
				checks.append((False, "%s: not recorded: %s" % (name, error)))
				continue
		result = c.play(h, NAME + name[2:], lines, config, flags=("-tas_test",), timeout_s=600)
		checks.append(c.ran(h, result, name))
		files = dict((k, v) for k, v in c.demo_files(h, fixtures=True).items() if k == name + ".srdm")
		rows = c.describe(h, name, files)
		if not rows:
			checks.append((False, "%s: the file was not written" % name))
			continue
		take, report = rows[0][1:]
		checks.append((c.sound(take, report), "%s: %d KB, ended by %s, verifier: %s" % (name, take.size // 1024, take.reason(), report.get("File"))))
		if name == "fx_cordon":
			length = take.end["t_us"] / 1e6 if take.end else 0
			checks.append((length > 60 and take.count("INPUT") > 0, "fx_cordon: %.1f s with %d input records" % (length, take.count("INPUT"))))
		elif name == "fx_loads":
			starts, epochs = take.kernel_kinds.count(c.KERNEL_START), max(block[2] for block in take.blocks)
			levels = [l for l in result.log_lines if lc.HOM_LINE.match(l)]
			checks.append((starts >= 3 and epochs >= 4 and any("l02_garbage" in l.lower() for l in levels),
				"fx_loads: %d starts of a level, load epoch %d at the end, levels loaded: %s" % (starts, epochs,
				" ".join(lc.HOM_LINE.match(l).group(1) for l in levels))))
		elif name == "fx_shot":
			rounds = [rifle_rounds(h, os.path.join(h.saves_dir(), save + ".sav")) for save in (SHOT, SHOT_END)]
			checks.append((None not in rounds and rounds[1] <= rounds[0] - 4, "fx_shot: rounds of the rifle before and after the take: %s; "
				"%d EVT SHOT records (0 until xrGame calls hook 28, package P19b)" % (rounds, take.count("EVT", c.EVT_SHOT))))
		elif name == "fx_bar":
			length = take.end["t_us"] / 1e6 if take.end else 0
			checks.append((length > 60 and take.count("EVT", c.EVT_SHOT) > 0, "fx_bar: %.1f s with %d EVT SHOT records" % (length, take.count("EVT", c.EVT_SHOT))))
		else:
			wanted = [c.TIMER_START, c.TIMER_SPLIT, c.TIMER_SPLIT, c.TIMER_RESET]
			checks.append((take.timer_kinds == wanted, "fx_run: timer events %s (start, split, split, reset: %s)" % (take.timer_kinds, wanted)))
	for extension in (".sav", ".dds"):
		h.remove_file(os.path.join(h.saves_dir(), QUICK + extension))
		h.remove_file(os.path.join(h.saves_dir(), SHOT_END + extension))
	c.set_aside(h, NAME)
	h.note("the fixtures are in %s" % os.path.normpath(c.demos_dir(h)))
	return checks
