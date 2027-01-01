"""A take with sound, the recording half (design 2026-12-14-srm-demos, L.2 sound_take; plan 2026-12-15, wave 1 point 7).

Run it with TAS_SOUND=1: the harness then leaves the two volume lines out of the test configuration and the game plays
aloud. The harness save is recorded for 20 s of synthetic input. Passes when the take holds SND records with started voices
and effects volume above 0. Without TAS_SOUND=1, or when the engine's log says that it could not create a sound device, the
scenario says "not run" and passes: the check then belongs to the user's list (plan, section 6). The HEAD of the take must
agree with that log: sound=none without a device, the setting (hardware or software) with one.
The rendering half (mixer WAV, mp4) is package P31b.
"""
import re

NAME = "srm_demo_sound_take"


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	if not h.sound_on():
		return [(True, "sound_take: not run: start the harness with TAS_SOUND=1")]
	c.set_aside(h, "left_before_" + NAME)
	h.install_saves({c.SAVE: c.SAVE_FROM})
	lines = ["@timeout 120", "@wait_menu", c.load_line(c.SAVE), "@wait_level", "srm_demos_record 1"] + c.play_lines(20) + \
		["snd_volume_eff", "srm_demos_record 0", "@wait_ms 1500", "@log sound end", "@flush", "quit"]
	result = c.play(h, NAME, lines, c.base_config(), flags=("-tas_test",))
	checks = [c.ran(h, result, "sound_take")]
	files = c.demo_files(h)
	rows = c.describe(h, "sound_take", files)
	if len(rows) != 1:
		return checks + [(False, "sound_take: one take expected, %d found" % len(rows))]
	name, take, report = rows[0]
	machine = dict(re.findall(r"^\s+(sound|nosound|dsound)=(\S*)", c.tool(h, "info", files[name]), re.M))
	no_device = []
	for line in result.log_lines:
		if line.startswith("SOUND:") or "OpenAL" in line:
			h.note("sound_take log: " + line)
			if "Can't create sound device" in line:
				no_device.append(line)
	c.set_aside(h, NAME)
	checks.append((c.sound(take, report), "sound_take: %s ended by %s, verifier: %s" % (name, take.reason(), report.get("File"))))
	checks.append(((machine.get("sound") == "none") == bool(no_device), "sound_take: HEAD says sound=%s, the engine's log %s" % (
		machine.get("sound"), "names no device" if no_device else "names a device")))
	starts, records = take.count("SND", c.SND_START), take.count("SND")
	if no_device:
		checks.append((not records, "sound_take: not run: the game got no sound device (%s); %d SND records" % (no_device[0], records)))
		return checks
	volumes = [v for v in take.snd_volumes if v[0] > 0]
	checks.append((records > 0 and starts > 0 and bool(volumes), "sound_take: %d SND records, %d voices started, volumes (effects, music) %s, HEAD: %s"
		% (records, starts, sorted(set((round(a, 2), round(b, 2)) for a, b in take.snd_volumes)), machine)))
	return checks
