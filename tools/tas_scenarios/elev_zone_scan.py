"""The floor aids of the elevator zone experiment (plan 2026-11-24-tas-elevator-zone, Task 3; design 8.2, 14.1,
14.2): tas_editor_dev floor, tas_editor_dev floorscan and the test directive @move_to.

One game start on the level's save (elev_zone_common.LEVELS and place(); the anchor level script marks the end
of a load, the test stops it): "tas_editor_dev floor" and "tas_editor_dev floorscan 40" at the save position,
then "@move_to <x> <y + 0.5> <z>", 60 frames to fall and settle, and "@actor". On the Bar (the save elevarea, copied
as tas_test_elev) the target is the spot of elev_common.start_state (the end of its calibration walk, 0.92 m from the
save position on free floor; y is the height the actor rested at there); on Cordon (tas_srm_escape, copied as
tas_test_zone_esc; plan Task 4) it is the save position itself.

Checks: the floor line has every field of design 14.1 and exact is 0 or 1; the scan has its summary line, every
line of it parses, the counts of the summary equal the lines where the limits (40 exact, 20 near, 5 slope) allow,
at most 20 seams, and "floorscan end" closes it; @move_to moved the actor: the @actor position is within 0.3 m of
the target in x and z, within 0.6 m in y, and on the Bar at least 0.5 m (in plan) from the save position.

It prints "NOTE elev_zone_scan: <level> exact=<n> near=<n> slope=<n> seams=<n> materials=<list>" and writes the
"[tas_editor] floorscan" lines as logged to <OUT_DIR>/elev_zone_scan_<level>.txt. The level is chosen by the
environment variable TAS_ZONE_LEVEL: bar (the default) or cordon.
"""
import math
import os
import re
import struct

NAME = "elev_zone_scan"
ORDER = 321

RADIUS = 40
LIMITS = {"exact": 40, "near": 20, "slope": 5}
SEAM_LIMIT = 20
LIFT = 0.5              # @move_to puts the actor this far above the spot's resting height
SETTLE_FRAMES = 60
PLAN_TOLERANCE = 0.3
HEIGHT_TOLERANCE = 0.6
AWAY_FROM_SAVE = 0.5

F = r"(-?\d+\.\d+)"
FLOOR_LINE = re.compile(r"^\[tas_editor\] floor pos=%s,%s,%s tri=(\d+) y=([0-9A-F]{8}) ([0-9A-F]{8}) ([0-9A-F]{8}) exact=(\d+) "
	r"tilt=(\S+) mtl=(\S+) flags=([0-9a-f]+) edge=%s other=%s$" % (F, F, F, F, F))
SUMMARY_LINE = re.compile(r"^\[tas_editor\] floorscan r=%s tris=(\d+) exact=(\d+) near=(\d+) slope=(\d+)$" % F)
V = r"%s,%s,%s" % (F, F, F)
TRI_LINE = re.compile(r"^\[tas_editor\] floorscan (exact|near|slope) tri=(\d+) inr=%s tilt=(\S+) mtl=(\S+) v=%s;%s;%s$" % (F, V, V, V))
SEAM_LINE = re.compile(r"^\[tas_editor\] floorscan seam tri=(\d+) tri2=(\d+) p=%s q=%s$" % (V, V))
END_LINE = "[tas_editor] floorscan end"
ACTOR_LINE = re.compile(r"^\[tas_test\] actor tick=\d+ pos=([0-9A-F]{8}) ([0-9A-F]{8}) ([0-9A-F]{8}) ")


def from_bits(word):
	return struct.unpack("<f", struct.pack("<I", int(word, 16)))[0]


def target_of(start):
	"""(x, y, z) of @move_to on the Bar: the calibration spot, LIFT above the height the actor rested at there."""
	sx, sz = start["spot"]
	return sx, start["g"] + LIFT, sz


def test_text(save, target):
	x, y, z = target
	return "\n".join(["@wait_menu", "start server(%s/single/alife/load) client(localhost)" % save, "@wait_script_start",
		"tas_replayer_stop", "tas_editor_dev floor", "tas_editor_dev floorscan %d" % RADIUS, "@move_to %.4f %.4f %.4f" % (x, y, z),
		"@wait_frames %d" % SETTLE_FRAMES, "@actor", "@flush", "quit", ""])


def check_floor(lines):
	"""(ok, text) of the floor line."""
	text = "elev_zone_scan: the floor line is complete"
	found = [line for line in lines if line.startswith("[tas_editor] floor ")]
	if not found:
		return False, "%s: no floor line" % text
	match = FLOOR_LINE.match(found[0])
	if not match:
		return False, "%s: %r" % (text, found[0])
	try:
		float(match.group(9))
	except ValueError:
		return False, "%s: tilt %r is not a number" % (text, match.group(9))
	if match.group(8) not in ("0", "1"):
		return False, "%s: exact=%s" % (text, match.group(8))
	return True, text


def scan_lines(lines):
	"""The "[tas_editor] floorscan" lines as logged."""
	return [line for line in lines if line.startswith("[tas_editor] floorscan ")]


def check_scan(lines):
	"""((ok, text), summary) of the scan: summary is {exact, near, slope, seams, materials} or None."""
	text = "elev_zone_scan: the scan is complete"
	scan = scan_lines(lines)
	if not scan:
		return (False, "%s: no floorscan line" % text), None
	match = SUMMARY_LINE.match(scan[0])
	if not match:
		return (False, "%s: the first line is not the summary: %r" % (text, scan[0])), None
	counts = {"exact": int(match.group(3)), "near": int(match.group(4)), "slope": int(match.group(5))}
	if END_LINE not in scan:
		return (False, "%s: no %r" % (text, END_LINE)), None
	body = scan[1:scan.index(END_LINE)]
	shown = dict((kind, 0) for kind in LIMITS)
	seams, materials, problems = 0, set(), []
	for line in body:
		tri = TRI_LINE.match(line)
		if tri:
			shown[tri.group(1)] += 1
			materials.add(tri.group(5))
		elif SEAM_LINE.match(line):
			seams += 1
		else:
			problems.append("unreadable line %r" % line)
	for kind, limit in LIMITS.items():
		if shown[kind] != min(counts[kind], limit):
			problems.append("%s: %d lines for a count of %d (limit %d)" % (kind, shown[kind], counts[kind], limit))
	if seams > SEAM_LIMIT:
		problems.append("%d seam lines (limit %d)" % (seams, SEAM_LIMIT))
	summary = dict(counts, seams=seams, materials=sorted(materials))
	return (not problems, text if not problems else "%s: %s" % (text, "; ".join(problems))), summary


def check_move(lines, target, save_pos, away=True):
	"""(ok, text) of the @actor line after @move_to; away: also at least AWAY_FROM_SAVE from the save position."""
	text = "elev_zone_scan: @move_to moved the actor"
	found = [ACTOR_LINE.match(line) for line in lines]
	found = [match for match in found if match]
	if not found:
		return False, "%s: no @actor line" % text
	x, y, z = (from_bits(found[-1].group(i)) for i in (1, 2, 3))
	tx, ty, tz = target
	problems = []
	if abs(x - tx) > PLAN_TOLERANCE or abs(z - tz) > PLAN_TOLERANCE:
		problems.append("x, z off the target by %.3f, %.3f" % (x - tx, z - tz))
	if abs(y - ty) > HEIGHT_TOLERANCE:
		problems.append("y off the target by %.3f" % (y - ty))
	distance = math.hypot(x - save_pos[0], z - save_pos[2])
	if away and distance < AWAY_FROM_SAVE:
		problems.append("only %.3f m from the save position" % distance)
	where = "actor %.3f,%.3f,%.3f target %.3f,%.3f,%.3f" % (x, y, z, tx, ty, tz)
	return not problems, text if not problems else "%s: %s (%s)" % (text, "; ".join(problems), where)


def run(h, options):
	zc = h.scenario_helper("elev_zone_common")
	level = os.environ.get("TAS_ZONE_LEVEL", "").strip() or "bar"
	if level not in zc.LEVELS:
		return [(False, "elev_zone_scan: TAS_ZONE_LEVEL=%s is not one of %s" % (level, ", ".join(sorted(zc.LEVELS))))]
	c = zc.elev(h)
	zc.install(h, level)
	where = zc.place(h, level)
	if level == "bar":
		target = target_of(c.start_state(h))
	else:
		x, y, z = where["pos"]
		target = (x, y + LIFT, z)
	h.install_appdata_script(c.ANCHOR, c.anchor_text(where))
	h.install_test(NAME, test_text(zc.LEVELS[level]["save"], target))
	h.write_config(c.config(), NAME)
	result = h.run_game(120)
	lines = result.log_lines

	checks = [check_floor(lines)]
	scan_check, summary = check_scan(lines)
	checks.append(scan_check)
	checks.append(check_move(lines, target, where["pos"], away=level == "bar"))

	os.makedirs(h.OUT_DIR, exist_ok=True)
	with open(os.path.join(h.OUT_DIR, "%s_%s.txt" % (NAME, level)), "w", encoding="latin-1", newline="\n") as f:
		f.write("".join(line + "\n" for line in scan_lines(lines)))
	if summary:
		print("NOTE elev_zone_scan: %s exact=%d near=%d slope=%d seams=%d materials=%s" % (level, summary["exact"], summary["near"],
			summary["slope"], summary["seams"], ",".join(summary["materials"]) or "-"), flush=True)

	problem = h.run_problem(result)
	if problem:
		checks.append((False, "elev_zone_scan: run problem: %s" % problem))
	return checks
