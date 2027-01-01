"""srm_pure 1 keeps the player's settings: the configuration file is written as if it were 0, and 0 brings every value back.

Every setting that srm_pure looks after, and every other saved setting of the mod, has a value here that is not its default
(VALUES; the scenario fails when the game saves a tas_ or srm_ setting that is not listed). No level is loaded.
Two lines are not in VALUES: srm_pure itself and srm_demos_autorecord (0, its default: 1 would start a take in every game here). Settings of the original game are not touched but for the three
that srm_pure looks after; for the others the comparison of the whole file has the values of the private user.ltx.

Game 1	srm_pure 0: the game writes the file once, so that every line has the game's own form.
Game 2	that file with "srm_pure 1" in the place where the game writes it: start, print the settings, quit. The file must be the
		same byte for byte, and the console must show the player's values.
Game 3	the same with "srm_pure 1" as the last line (the settings are in effect for a moment while the file is read). A take in
		the menu holds what the variables have (the CVARSNAP of its start): the stock values, and
		the player's for the smooth view, which a demo is watched with (LEFT_ALONE). Then srm_pure 0: the variables
		have the player's values again (a second take, and the console). Then srm_pure 1, one setting typed there and back, and
		quit: the same file again.
"""
import os
import re

NAME = "srm_pure_values"
ORDER = 440

# {setting: (value, stock value while srm_pure is 1, or None: not touched)}
VALUES = {
	"ph_frequency": ("50", "100.00000"), "ph_iterations": ("25", "18"), "g_eventdelay": ("5", "0"),
	"tas_replayer": ("on", "off"), "tas_lockstep": ("2", "0"), "tas_strafebot": ("on", "off"), "tas_cgaz": ("1", "off"),
	"tas_highlight_elevator_zone": ("1", "off"), "srm_show_position": ("on", "off"), "tas_radar_exo_loot": ("on", "off"),
	"tas_grenade_stable": ("on", "off"), "tas_stamina_art_regen_true": ("on", "off"), "srm_timer_stutter_threshold_ms": ("40", "0"),
	"tas_run_inactive": ("1", "1"),		# the harness starts with -tas_background
	"tas_lockstep_realtime": ("on", "off"), "tas_lockstep_auto": ("off", "off"), "tas_stamina_mapswitch": ("off", "off"),
	"tas_zone_crows": ("off", "off"), "tas_block_real_input": ("off", "off"), "tas_replayer_level_scripts": ("off", "off"),
	"tas_replayer_level_scripts_early": ("on", "off"), "tas_replayer_saveloaded_default": ("off", "off"),
	"tas_replayer_startcheck": ("off", "off"), "tas_replayer_runcheck": ("off", "off"), "tas_replayer_ui_isolation": ("on", "off"),
	"tas_hardreload_entry_poses": ("off", "off"), "tas_strafebot_side": ("2", "0"), "tas_strafebot_kick_margin": ("0.0025", "0."),
	"tas_strafebot_band_margin": ("0.0015", "0."), "tas_strafebot_nofrontback": ("on", "off"), "tas_strafebot_log": ("off", "off"),
	"tas_strafebot_debug": ("on", "off"), "tas_strafebot_smoothcam": ("on", None), "tas_strafebot_smoothcam_fadetime": ("250", None),
	"tas_marker_color": ("0x112233", None), "tas_marker_trail_color": ("0x445566", None), "tas_cgaz_length": ("5.5", None),
	"tas_cgaz_threshold": ("2.5", None), "tas_cgaz_width": ("0.07", None), "srm_show_position_x": ("60", None),
	"srm_show_position_y": ("190", None), "srm_show_position_size": ("3.", None), "srm_speedometer": ("1", None),
	"srm_speedometer_draw_average": ("0", None), "srm_speedometer_draw_horizontal": ("0", None), "srm_speedometer_draw_accel": ("1", None),
	"srm_speedometer_draw_jerk": ("1", None), "srm_speedometer_draw_vertical": ("0", None), "srm_speedometer_draw_distance": ("0", None),
	"srm_speedometer_draw_max": ("1", None), "srm_speedometer_draw_jump_max": ("1", None), "srm_speedometer_draw_jump_gap": ("1", None),
	"srm_speedometer_draw_jump_speed": ("1", None), "srm_speedometer_draw_labels": ("0", None), "srm_speedometer_x": ("70", None),
	"srm_speedometer_y": ("80", None), "srm_speedometer_size": ("1.5", None), "srm_timer": ("off", None),
	"srm_timer_draw_run_time": ("off", None), "srm_timer_draw_map_time": ("off", None), "srm_timer_draw_real_time": ("off", None),
	"srm_timer_draw_splits": ("off", None), "srm_timer_splits_absolute": ("on", None), "srm_timer_size": ("1.25", None),
	"srm_timer_x": ("11", None), "srm_timer_y": ("12", None), "srm_timer_precision": ("2", None), "srm_load_redraw": ("off", None),
	# The names of the editor's settings match the refused "tas_editor*"; a command that writes a line is not refused.
	"tas_editor_stall_seconds": ("33", None), "tas_editor_checkpoint_ticks": ("40", None), "tas_editor_ui_scale": ("1.25", None),
	"tas_editor_verify_on_save": ("0", None), "tas_editor_verify_pace": ("fast", None), "tas_editor_predict_loot": ("0", None),
	"tas_editor_predict_drops": ("0", None), "tas_editor_predict_reload": ("0", None), "tas_editor_predict_eat": ("0", None),
	"tas_editor_predict_grenades": ("0", None), "tas_editor_predict_zones": ("0", None), "tas_editor_verify_blast_pos": ("0.4", None),
	"tas_editor_verify_blast_vel": ("6.5", None), "tas_editor_verify_blast_ticks": ("2", None), "tas_editor_grid_step": ("0.25", None),
	"tas_editor_angle_step": ("15", None),
	"srm_demos_timer_termination": ("2", None), "srm_demos_privacy_shown": ("2", None), "srm_demos_autosave_min_s": ("7", None), "srm_demos_keep_unsaved": ("5", None),
	"srm_demos_unsaved_max_mb": ("4096", None), "srm_demos_min_free_mb": ("512", None), "srm_demos_max_take_mb": ("2048", None),
	"srm_demos_world_hz": ("20", None), "srm_demos_ui_hz": ("50", None), "srm_demos_record_world": ("0", None),
	"srm_demos_record_ui": ("0", None), "srm_demos_record_sound": ("0", None), "srm_demos_record_input": ("0", None),
	"srm_demos_record_console": ("1", None), "srm_demos_indicator": ("0", None), "srm_demos_chain_code": ("1", None),
	"srm_demos_editor_ui_scale": ("1.5", None), "srm_demos_shotpath_limit": ("12", None),
}
VALUES.update(("srm_timer_%s_color" % name, ("0x0%d0203" % (i % 10), None)) for i, name in enumerate(("heading", "run_idle",
	"run_active", "map_idle", "map_active", "real_idle", "real_active", "splits_maps", "splits_times", "total", "total_time")))
ROWS = [name for name, (_, stock) in VALUES.items() if stock is not None]
UNLISTED = ("srm_pure", "srm_demos_autorecord")	# see above
LEFT_ALONE = ("tas_strafebot_smoothcam", "tas_strafebot_smoothcam_fadetime")
# Never saved: a value typed at srm_pure 1 must still come into effect at 0.
UNSAVED = {"tas_ignore_item_collision": "on", "tas_ghost_bullets": "on", "tas_event_log": "1", "tas_test_world_log": "2"}

CVARSNAP = 3
SHOWN = re.compile(r"^(?:- )?(\S+)(?: =)? (\S+)( \(no effect while srm_pure 1\))?$")


def same(a, b):
	"""on and 1 are one value: a class of the mod saves the number and shows the word."""
	words = {"on": "1", "off": "0"}
	a, b = words.get(a, a), words.get(b, b)
	if a == b:
		return True
	try:
		return "x" not in a + b and abs(float(a) - float(b)) < 1e-4
	except ValueError:
		return False


def saved_values(text):
	"""{name: value} of the lines of a configuration file."""
	return dict(line.rstrip("\r\n").split(" ", 1) for line in text.splitlines() if " " in line and not line.startswith(("bind ", "unbind")))


def shown(c, lines, name):
	"""{setting: (value, marked as without effect)} of a section in which the settings were typed without an argument."""
	found = {}
	for line in c.section(lines, name):
		match = SHOWN.match(line)
		if match:
			found[match.group(1)] = (match.group(2), bool(match.group(3)))
	return found


def snapshot(c, path):
	"""{command: status} of the first CVARSNAP record of a take."""
	import zlib
	take = c.read_take(path)
	with open(path, "rb") as f:
		data = f.read()
	at = 64
	while at + 40 <= len(data) and data[at:at + 4] == b"SRB1":
		stored = int.from_bytes(data[at + 24:at + 28], "little")
		payload = data[at + 40:at + 40 + stored]
		if data[at + 4] == 0x21:
			body = zlib.decompress(payload, -15) if data[at + 6] == 1 else payload
			i = 0
			while i < len(body):
				i = c.varint(body, i)[1]
				kind = body[i]
				size, i = c.varint(body, i + 1)
				if kind == CVARSNAP:
					record, j, out = body[i:i + size], 1, {}
					count, j = c.varint(record, j)
					for _ in range(count):
						name, j = c.varint(record, j)
						status, j = c.varint(record, j)
						out[take.dict.get(name, "?")] = take.dict.get(status, "?")
					return out
				i += size
		at += 40 + stored
	return {}


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	c.set_aside(h, "left_before_" + NAME)
	checks = []
	target = os.path.join(h.APPDATA, h.CONFIG_NAME)

	def difference(want, got):
		a, b = want.split("\n"), got.split("\n")
		return next(("line %d: %r, wanted %r" % (i + 1, y, x) for i, (x, y) in enumerate(zip(a, b)) if x != y),
			"%d lines, wanted %d" % (len(b), len(a)))

	def game(test, lines, text=None):
		"""One game; text: the configuration, else VALUES over the private user.ltx. Returns the run and the file it wrote."""
		h.install_test(test, "\n".join(lines + ["@flush", "quit", ""]))
		overrides = {name: value for name, (value, _) in VALUES.items()}
		overrides["srm_demos_autorecord"] = "0"
		h.write_config(overrides, test)
		if text is not None:
			h.write_text(target, text + "tas_autotest %s\r\n" % test)
		h.EXTRA_FLAGS[:] = ["-tas_test"]	# without it tas_autotest is refused at 1
		result = h.run_game()
		checks.append(c.ran(h, result, test))
		return result, h.read_text(target)

	def print_all(section):
		return ["@log " + section] + ROWS + ["@log -"]

	_, base = game("srm_pure_values_1", ["@timeout 120", "@wait_menu"])
	saved = saved_values(base)
	unlisted = [name for name in saved if name.startswith(("tas_", "srm_")) and name not in VALUES and name not in UNLISTED]
	checks.append((not unlisted, "every saved setting of the mod has a value here%s" % (": not " + ", ".join(unlisted) if unlisted else "")))
	wrong = [name for name, (value, _) in VALUES.items() if not same(saved.get(name, "-"), value)]
	checks.append((not wrong, "srm_pure 0: the file holds the %d values%s" % (len(VALUES), ": not " + ", ".join(wrong) if wrong else "")))
	checks.append(("srm_pure 0\r\n" in base, "srm_pure 0 is saved"))
	if "srm_pure 0\r\n" not in base:
		return checks
	pure = base.replace("srm_pure 0\r\n", "srm_pure 1\r\n")

	result, text = game("srm_pure_values_2", ["@timeout 120", "@wait_menu"] + print_all("values"), pure)
	checks.append((text == pure, "srm_pure 1 in its place: the file is the same, byte for byte (%d bytes)%s" % (len(pure),
		"" if text == pure else "; " + difference(pure, text))))
	values = shown(c, result.log_lines, "values")
	wrong = [name for name in ROWS if not same(values.get(name, ("-",))[0], saved[name] if name in saved else "-")]
	checks.append((not wrong, "srm_pure 1: the console shows the %d kept values%s" % (len(ROWS), ": not " + ", ".join(wrong) if wrong else "")))

	last = pure.replace("srm_pure 1\r\n", "") + "srm_pure 1\r\n"
	take = ["srm_demos_record 1", "@wait_ms 1500", "srm_demos_record 0", "@wait_ms 2000"]
	lines = ["@timeout 120", "@wait_menu"] + ["%s %s" % item for item in UNSAVED.items()] + take + ["srm_pure 0", "@wait_frames 5"] + print_all("back") \
		+ ["@log back unsaved"] + list(UNSAVED) + ["@log -"] + take + ["srm_pure 1", "tas_strafebot_side 1", "tas_strafebot_side 2", "@wait_frames 5"]
	result, text = game("srm_pure_values_3", lines, last)
	checks.append((text == pure, "srm_pure 1 as the last line, 0 and 1 again: the file is the same%s" % ("" if text == pure else "; " + difference(pure, text))))
	takes = sorted(c.demo_files(h).values(), key=os.path.getmtime)
	checks.append((len(takes) == 2, "two takes in the menu (%d)" % len(takes)))
	if len(takes) == 2:
		on, off = snapshot(c, takes[0]), snapshot(c, takes[1])
		stock = {name: VALUES[name][1] for name in ROWS}
		stock.update({name: "0" for name in UNSAVED})
		wrong = ["%s %s" % (name, on.get(name)) for name, value in stock.items() if not same(on.get(name, "-"), value)]
		checks.append((not wrong, "srm_pure 1: the variables hold the %d stock values%s" % (len(stock), ": not " + ", ".join(wrong) if wrong else "")))
		wrong = ["%s %s" % (name, on.get(name)) for name in LEFT_ALONE if not same(on.get(name, "-"), VALUES[name][0])]
		checks.append((not wrong, "srm_pure 1: the smooth view of a demo keeps the player's values%s" % (": not " + ", ".join(wrong) if wrong else "")))
		mine = {name: saved[name] for name in ROWS if name in saved}
		mine.update(UNSAVED)
		wrong = ["%s %s" % (name, off.get(name)) for name, value in mine.items() if not same(off.get(name, "-"), value)]
		checks.append((not wrong, "srm_pure 0 again: the variables hold the %d values of the player%s" % (len(mine), ": not " + ", ".join(wrong) if wrong else "")))
	back = shown(c, result.log_lines, "back")
	wrong = [name for name in ROWS if not same(back.get(name, ("-",))[0], saved[name]) or back[name][1]]
	checks.append((not wrong, "srm_pure 0 again: the console shows them%s" % (": not " + ", ".join(wrong) if wrong else "")))
	c.set_aside(h, NAME)
	return checks
