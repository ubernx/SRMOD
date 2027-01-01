"""Prediction-only check of the user's bardefault2.ltx (Task 10, step 5): "approved (default)" at the Military changer.

tools/tas_tests/scripts/bardefault2.ltx is a byte copy of C:\\Documents\\Stalker-SHOC\\tas_exports\\bardefault2.ltx
(never modified here). It is opened as the project tas_test_lcb with its save tas_barstrafed
(bar_fixture.install_save), without its [editor] section. No live run. Check: a "level change approved" mark
(bit 0x1000) exists and the predicted trace's position at its tick is within the bounding radius + 3 m of
exit_to_military_01 ("tas_editor_dev changer" lists the centres).
"""
import hashlib
import math
import os
import re

NAME = "levelchange_bardefault"
ORDER = 312
SHA1 = "594e8f81a181190ba1bb737702b76434da49ac69"		# the byte copy of the user's file (5883 bytes), as bar_fixture pins barlift.ltx
CHANGER = re.compile(r"^\[tas_editor\] changer name=(\S+) center=(\S+),(\S+),(\S+) radius=(\S+)$")


def run(h, options):
	lc = h.scenario_helper("levelchange_common")
	common = h.scenario_helper("barstrafed_common")
	fixture = h.scenario_helper("bar_fixture")
	path = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tas_tests", "scripts", "bardefault2.ltx")
	with open(path, "rb") as f:
		found = hashlib.sha1(f.read()).hexdigest()
	if found != SHA1:
		return [(False, "levelchange_bardefault: %s has sha1 %s, expected %s" % (path, found, SHA1))]
	with open(path, "r", encoding="latin-1", newline="") as f:
		text = fixture.without_editor(f.read())
	lc.install_project(h, "tas_test_lcb", text)
	fixture.install_save(h)
	values = lc.prepare(h, ("l05_bar",))
	values["tas_strafebot"] = "1"
	h.keep_trace("lcb_editor", "stale")
	h.install_test("levelchange_bardefault", lc.editor_test("tas_test_lcb", "lcb", False))
	h.write_config(values, "levelchange_bardefault")
	result = h.run_game(lc.GAME_TIMEOUT_S)
	trace = h.keep_trace("lcb_editor", "levelchange_bardefault")
	problem = h.run_problem(result)
	opened = lc.between(result.log_lines, "[tas_test] lcb opened", "[tas_test] lcb opened end")
	for line in opened:
		if line.startswith(("[tas_editor] notice", "[tas_editor] path")):
			h.note(line)
	marks = [m for m in lc.matches(lc.NOTICE_LINE, opened) if int(m.group(2), 16) & lc.BIT_APPROVED]
	changers = {m.group(1): tuple(float(m.group(i)) for i in (2, 3, 4, 5)) for m in map(CHANGER.match, opened) if m}
	start, rows = common.read_trace_rows(trace)
	detail, ok = "no approved mark or no exit_to_military_01", False
	if marks and "exit_to_military_01" in changers:
		tick = int(marks[0].group(1))
		# the exported trace may end a tick or two before the mark's tick: the last record at or before it
		before = [t for t in rows if t <= tick + (start or 0) + 1]
		row = rows[max(before)] if before and max(before) >= tick + (start or 0) - 5 else None
		if row:
			p = [common.hex_float(row[i]) for i in (3, 4, 5)]
			c = changers["exit_to_military_01"]
			d = math.dist(p, c[:3])
			ok = d <= c[3] + 3.0
			detail = "mark at tick %d, position %.1f,%.1f,%.1f is %.1f m from exit_to_military_01 (radius %.1f)" % (tick, p[0], p[1], p[2], d, c[3])
	return [(ok and not problem, "levelchange_bardefault approved (default) near exit_to_military_01: %s; marks %s%s" % (
		detail, [(m.group(1), m.group(2)) for m in marks], "; " + problem if problem else ""))]
