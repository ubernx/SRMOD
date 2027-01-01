"""The stream switches srm_demos_record_world and _input are read when a take begins (design 2026-12-14-srm-demos, C.7.5, J).

One game with two takes in the harness save. In the middle of the first one both switches go to 0: its last seconds still have
the records of the streams, as its HEAD says. The second one begins with both at 0; in its middle they go back to 1. It has none of
them, and its HEAD names neither. The key groups, one in 4 s, repeat the last state of a stream even when nothing new comes, all
of it at one time. So the times are counted and not the records. TAS_RENDERERS, its first entry (default renderer_r1).
"""
import os
import re

NAME = "srm_demo_streams"
ORDER = 447
WORLD, INPUT = ("CAM", "WORLD", "ENV", "FX"), ("INPUT",)


def switches(value):
	return ["srm_demos_record_world %d" % value, "srm_demos_record_input %d" % value]


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	c.set_aside(h, "left_before_" + NAME)
	h.install_saves({c.SAVE: c.SAVE_FROM})
	renderer = os.environ.get("TAS_RENDERERS", "renderer_r1").split(",")[0]
	lines = ["@timeout 200", "@wait_menu", c.load_line(c.SAVE), "@wait_level", "@wait_ms 1000", "srm_demos_record 1", "@wait_ms 500"] + \
		c.play_lines(5) + switches(0) + c.play_lines(10) + ["srm_demos_record 0", "@wait_ms 2500", "srm_demos_record 1", "@wait_ms 500"] + \
		c.play_lines(5) + switches(1) + c.play_lines(10) + ["srm_demos_record 0", "@wait_ms 2500", "@flush", "quit"]
	result = c.play(h, NAME, lines, c.base_config(renderer=renderer), flags=("-tas_test",))
	checks = [c.ran(h, result, renderer)]
	rows = c.describe(h, renderer, c.demo_files(h))
	checks.append((len(rows) == 2 and all(c.sound(take, report) for _, take, report in rows), "two closed takes, nothing dropped"))
	for (name, take, _), on in zip(rows, (True, False)):
		text = c.tool(h, "info", c.demo_files(h)[name])
		found = re.search(r"streams=(\S*)", text)
		named = found.group(1).split(",") if found else []
		checks.append((("world" in named, "input" in named) == (on, on) and "ui" in named, "take %d: HEAD names the streams %s" % (take.ordinal, named)))
		last = take.end["t_us"] if take.end else 0
		for stream in WORLD + INPUT:
			late = sum(1 for t_us in take.moments.get(stream, ()) if t_us > last - 5000000)
			checks.append((late > 2 if on else not take.count(stream), "take %d: %s has %d records, at %d times in its last 5 s" % (take.ordinal, stream,
				take.count(stream), late)))
	c.set_aside(h, NAME)
	return checks
