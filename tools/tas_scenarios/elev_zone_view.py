"""The elevator zones in the world (plan 2026-11-24-tas-elevator-zone, Task 9; design 11, 12, 14.3, 15.3).

Start 1, on the save elevarea (elev_common: copied as tas_test_elev, the anchor level script marks the end of a
load), 1280 by 720: after the load and "tas_replayer_stop" the one-line script tas_test_elev_view turns the camera
to the save's yaw and PITCH degrees down, so that the floor fills the lower half of the picture. Then:
	off       "tas_editor_dev zonestats", screenshot zone_off: flag=0 cache=none path=none frame_tris=0
	on        "tas_highlight_elevator_zone on", FILL_WAIT frames, zonestats, "tas_editor_dev zonebuild",
	          "tas_editor_dev zone", screenshot zone_on: flag=1, cache=<the level>, path=world, frame_tris > 0, dropped
	          is a number, near=<n>/<n> with n > 0 (every bucket within 80 m of the eye is built); the log has the
	          "[tas_lift_zone]" line once; zonebuild (task rf): max_units (the largest work of one frame) is at most
	          the budget c_work_per_frame, read from TasEdLiftZoneHost.cpp, plus max_cand_units (the largest units of
	          one candidate), both maxima read from the line (the budget applies inside a bucket; max_ms and
	          max_cand_ms are printed, not checked)
	off again "tas_highlight_elevator_zone off", 5 frames, zonestats, screenshot zone_off2: cache=none, frame_tris=0
	on again  "tas_highlight_elevator_zone on", FILL_WAIT frames, zonestats: frame_tris equals the first on value
	reload    "load tas_test_elev", the script start, "tas_replayer_stop", FILL_WAIT frames, zonestats: cache=<the level>,
	          frame_tris > 0 (the same level: the cache is kept and drawn); up to here the log has the
	          "[tas_lift_zone]" line 2 or 3 times (once more after the toggle, once more if the load destroyed the
	          level)
	level     (review R2) "load tas_test_zone_l12" (elev_zone_common key l12, a save on l12_stancia), 3 frames,
	          the level, FILL_WAIT frames, zonestats, "tas_editor_dev zonebuild" (printed) and "tas_editor_dev zone" at
	          the actor: cache=l12_stancia, path=world,
	          candidates other than the on value of l01_escape, frame_tris > 0 (the save's spot is on the l12
	          zone, so the camera is over it; the zone line is noted), near=<n>/<n> with n > 0 (the spot is a roof
	          with one bucket within 80 m, so buckets= shows 1 built of the level's 1275: no stall); after the step's mark the log has a line
	          "[tas_lift_zone] l12_stancia: ..."; in the whole start no "[tas_" line with "error" or "FATAL", no
	          engine error (run_problem)
Before "off" (review R1): "tas_editor_dev floor abc" and "tas_editor_dev zone abc" print "dev floor refused: usage
floor [<x> <y> <z>]" and the same for zone, and probe nothing.
Start 2, with tas_highlight_elevator_zone 1 in the start configuration (the flag is on before a level exists):
the load, FILL_WAIT frames, zonestats: path=world, frame_tris > 0.

The picture check (start 1), in the region x 25 to 75 %, y 55 to 95 %: changed(a, b) is the number of pixels that
differ by more than 20 in a channel. The highlight is visible when changed(zone_on, zone_off) is at least 5 % of the
region and changed(zone_off2, zone_off) at most a third of it. The three pictures are written to
<OUT_DIR>/screenshots/zone_*.png.
"""
import os
import re

HERE = os.path.dirname(os.path.abspath(__file__))
HOST_SOURCE = os.path.join(HERE, "..", "..", "xr_3da", "xrGame", "tas_editor", "TasEdLiftZoneHost.cpp")

NAME = "elev_zone_view"
ORDER = 323

COMMAND = "tas_highlight_elevator_zone"
VIEW_SCRIPT = "tas_test_elev_view"
PITCH = 50.0                # degrees down: the floor fills the lower half of the picture
SHOTS = ("zone_off", "zone_on", "zone_off2")
REGION = (0.25, 0.75, 0.55, 0.95)       # x from, x to, y from, y to (fractions of the picture)
CHANNEL = 20
VISIBLE = 0.05
STEADY = 1.0 / 3.0
STATS = re.compile(r"^\[tas_editor\] zonestats flag=(\d) cache=(\S+) candidates=(\d+) buckets=(\d+)/(\d+) pieces=(\d+) "
	r"dropped=(\S+) path=(\S+) frame_tris=(\d+) frame_lines=(\d+) near=(\d+)/(\d+) cut=([01]) copies=(\d+)$")
BUILD = re.compile(r"^\[tas_editor\] zonebuild frames=(\d+) units=(\d+) ms=([\d.]+) max_ms=([\d.]+) max_units=(\d+) "
	r"max_cand_units=(\d+) max_cand_ms=([\d.]+)$")
BUDGET = re.compile(r"^\s*const u32\s+c_work_per_frame\s*=\s*(\d+)\s*;", re.M)
FILL_WAIT = 550             # frames after a switch-on: the fill's frames (269 here, task rf) times 2, rounded up to a multiple of 50
STEP = "[tas_test] zone view "
CACHE_LINE = "[tas_lift_zone] "


def stats_by_step(lines):
	"""{step: the fields of the first zonestats line after "[tas_test] zone view <step>"}, None for a step without one."""
	found, step = {}, None
	for line in lines:
		if line.startswith(STEP):
			step = line[len(STEP):].strip()
			found.setdefault(step, None)
			continue
		m = STATS.match(line)
		if m and step is not None and found.get(step) is None:
			found[step] = {"flag": int(m.group(1)), "cache": m.group(2), "candidates": int(m.group(3)),
				"built": int(m.group(4)), "buckets": int(m.group(5)), "pieces": int(m.group(6)), "dropped": m.group(7),
				"path": m.group(8), "frame_tris": int(m.group(9)), "frame_lines": int(m.group(10)), "near_built": int(m.group(11)), "near": int(m.group(12)),
				"cut": int(m.group(13)), "copies": int(m.group(14)), "line": line}
	return found


def cache_lines(lines, before=None, after=None):
	"""The "[tas_lift_zone]" lines, from the line "[tas_test] zone view <after>" when after is given, up to the line
	"[tas_test] zone view <before>" when before is given."""
	out, inside = [], after is None
	for line in lines:
		if before is not None and line == STEP + before:
			break
		if after is not None and line == STEP + after:
			inside = True
		elif inside and line.startswith(CACHE_LINE):
			out.append(line)
	return out


def work_per_frame(path=HOST_SOURCE):
	"""c_work_per_frame of TasEdLiftZoneHost.cpp (the budget in work units), or None when it cannot be read."""
	try:
		with open(path, encoding="utf-8") as f:
			m = BUDGET.search(f.read())
	except OSError:
		return None
	return int(m.group(1)) if m else None


def build_check(lines, budget=None):
	"""The first zonebuild line after "[tas_test] zone view on": the budget applies inside a bucket, so the largest work
	of one frame (max_units) is at most the budget (c_work_per_frame of the source) plus the largest units of one
	candidate (max_cand_units), both read from the line. max_ms and max_cand_ms are printed, not checked."""
	text = "elev_zone_view: the build stops inside a bucket"
	if budget is None:
		budget = work_per_frame()
	if budget is None:
		return False, "%s: c_work_per_frame not found in %s" % (text, HOST_SOURCE)
	block, inside = None, False
	for line in lines:
		if line == STEP + "on":
			inside = True
		elif inside and BUILD.match(line):
			block = BUILD.match(line)
			break
	if not block:
		return False, "%s: no zonebuild line" % text
	frames, units, ms, max_ms, max_units, max_cand_units, max_cand_ms = block.groups()
	limit = budget + int(max_cand_units)
	print("NOTE elev_zone_view: zonebuild frames=%s units=%s ms=%s max_ms=%s max_units=%s max_cand_units=%s max_cand_ms=%s; "
		"limit %d = budget %d + largest candidate %s" % (frames, units, ms, max_ms, max_units, max_cand_units, max_cand_ms, limit,
		budget, max_cand_units), flush=True)
	ok = int(max_units) <= limit
	detail = "max_units=%s, limit %d (budget %d + largest candidate %s)" % (max_units, limit, budget, max_cand_units)
	return ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail)


def view_script(start, zc):
	return "yaw(%.3f);pitch(%.1f);waitPH(2);" % (zc.save_yaw(start), PITCH)


def test_one(c, second_save):
	load = "start server(%s/single/alife/load) client(localhost)" % c.SAVE
	lines = ["@timeout 200", "@wait_menu", load, "@wait_script_start", "tas_replayer_stop",
		"tas_replayer_run %s" % VIEW_SCRIPT, "@wait_script_start", "@wait_frames 30", "tas_replayer_stop", "@wait_frames 10",
		"@log zone view refused", "tas_editor_dev floor abc", "tas_editor_dev zone abc",
		"@log zone view off", "tas_editor_dev zonestats", "tas_editor_ui screenshot zone_off", "@wait_frames 5",
		"@log zone view on", "%s on" % COMMAND, "@wait_frames %d" % FILL_WAIT, "tas_editor_dev zonestats", "tas_editor_dev zonebuild",
		"tas_editor_dev zone",
		"tas_editor_ui screenshot zone_on", "@wait_frames 5",
		"@log zone view off again", "%s off" % COMMAND, "@wait_frames 5", "tas_editor_dev zonestats",
		"tas_editor_ui screenshot zone_off2", "@wait_frames 5",
		"@log zone view on again", "%s on" % COMMAND, "@wait_frames %d" % FILL_WAIT, "tas_editor_dev zonestats",
		"@log zone view reload", "load %s" % c.SAVE, "@wait_script_start", "tas_replayer_stop", "@wait_frames %d" % FILL_WAIT,
		"tas_editor_dev zonestats",
		"@log zone view level", "load %s" % second_save, "@wait_frames 3", "@wait_level", "@wait_frames %d" % FILL_WAIT,
		"tas_editor_dev zonestats", "tas_editor_dev zonebuild", "tas_editor_dev zone",
		"@log zone view end", "@flush", "quit", ""]
	return "\n".join(lines)


def test_two(c):
	load = "start server(%s/single/alife/load) client(localhost)" % c.SAVE
	return "\n".join(["@timeout 200", "@wait_menu", load, "@wait_script_start", "tas_replayer_stop", "@wait_frames %d" % FILL_WAIT,
		"@log zone view start on", "tas_editor_dev zonestats", "@log zone view end", "@flush", "quit", ""])


def refused_check(lines):
	"""The two refusals between "[tas_test] zone view refused" and "[tas_test] zone view off", and no probe line."""
	block, inside = [], False
	for line in lines:
		if line == STEP + "refused":
			inside = True
		elif line == STEP + "off":
			break
		elif inside:
			block.append(line)
	want = ["[tas_editor] dev %s refused: usage %s [<x> <y> <z>]" % (word, word) for word in ("floor", "zone")]
	probes = [line for line in block if line.startswith(("[tas_editor] floor ", "[tas_editor] zone "))]
	ok = all(line in block for line in want) and not probes
	text = "elev_zone_view: floor abc and zone abc are refused"
	return ok, text if ok else "%s: %s" % (text, block or "no lines")


def changed(a, b, region):
	"""The pixels of the region (x0, x1, y0, y1 in pixels) whose channels differ by more than CHANNEL in one."""
	x0, x1, y0, y1 = region
	count = 0
	for y in range(y0, y1):
		ra, rb = a["rows"][y], b["rows"][y]
		for i in range(x0 * 3, x1 * 3, 3):
			if (abs(ra[i] - rb[i]) > CHANNEL or abs(ra[i + 1] - rb[i + 1]) > CHANNEL
					or abs(ra[i + 2] - rb[i + 2]) > CHANNEL):
				count += 1
	return count


def picture_check(h):
	images = {}
	for shot in SHOTS:
		image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot))
		if image:
			h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % shot))
		images[shot] = image
	text = "elev_zone_view: the highlight is visible"
	missing = [shot for shot in SHOTS if not images[shot]]
	if missing:
		return False, "%s: no screenshot %s" % (text, ", ".join(missing))
	off = images["zone_off"]
	if any((images[shot]["width"], images[shot]["height"]) != (off["width"], off["height"]) for shot in SHOTS):
		return False, "%s: the screenshots differ in size" % text
	w, hgt = off["width"], off["height"]
	region = (int(w * REGION[0]), int(w * REGION[1]), int(hgt * REGION[2]), int(hgt * REGION[3]))
	size = (region[1] - region[0]) * (region[3] - region[2])
	on, again = changed(images["zone_on"], off, region), changed(images["zone_off2"], off, region)
	print("NOTE elev_zone_view: %dx%d, region %d pixels: changed(on, off)=%d (%.1f %%), changed(off2, off)=%d (%.1f %%)"
		% (w, hgt, size, on, 100.0 * on / size, again, 100.0 * again / size), flush=True)
	ok = on >= VISIBLE * size and again <= STEADY * size
	return ok, text if ok else "%s: changed(on, off)=%d, changed(off2, off)=%d of %d pixels" % (text, on, again, size)


def stats_check(found, step, text, test):
	s = found.get(step)
	if not s:
		return False, "%s: no zonestats line" % text
	ok = test(s)
	return ok, text if ok else "%s: %s" % (text, s["line"])


def number(text):
	try:
		int(text)
		return True
	except ValueError:
		return False


def run(h, options):
	c = h.scenario_helper("elev_common")
	zc = h.scenario_helper("elev_zone_common")
	zc.install(h, "l12")
	start = c.start_state(h)
	level = start["level"]
	second = zc.place(h, "l12")["level"]
	for shot in SHOTS:
		h.remove_file(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot))

	# Start 1: off, on, off again, on again, reload.
	h.install_appdata_script(c.ANCHOR, c.anchor_text(start))
	h.install_appdata_script(VIEW_SCRIPT + ".ltx", c.script(view_script(start, zc)))
	h.install_test(NAME, test_one(c, zc.LEVELS["l12"]["save"]))
	h.write_config(c.config(), NAME)
	result = h.run_game(200)
	lines = result.log_lines
	found = stats_by_step(lines)
	checks = [refused_check(lines)]
	checks.append(stats_check(found, "off", "elev_zone_view: off draws nothing",
		lambda s: s["flag"] == 0 and s["cache"] == "none" and s["path"] == "none" and s["frame_tris"] == 0))
	checks.append(stats_check(found, "on", "elev_zone_view: on builds and draws in the world",
		lambda s: s["flag"] == 1 and s["cache"] == level and s["path"] == "world" and s["frame_tris"] > 0 and number(s["dropped"])
		and s["near"] > 0 and s["near_built"] == s["near"]))
	checks.append(build_check(lines))
	ok = len(cache_lines(lines, "off again")) == 1
	checks.append((ok, "elev_zone_view: one cache line after on" if ok else
		"elev_zone_view: one cache line after on: %s" % (cache_lines(lines, "off again") or "none")))
	checks.append(stats_check(found, "off again", "elev_zone_view: off again frees the cache",
		lambda s: s["cache"] == "none" and s["frame_tris"] == 0))
	first = (found.get("on") or {}).get("frame_tris")
	checks.append(stats_check(found, "on again", "elev_zone_view: on again draws the same",
		lambda s: first is not None and s["frame_tris"] == first))
	checks.append(stats_check(found, "reload", "elev_zone_view: after a reload of the same save the cache is kept and drawn",
		lambda s: s["cache"] == level and s["frame_tris"] > 0))
	count = len(cache_lines(lines, "level"))
	checks.append((count in (2, 3), "elev_zone_view: cache lines up to the level change: %d" % count))
	candidates = (found.get("on") or {}).get("candidates")
	checks.append(stats_check(found, "level", "elev_zone_view: a level change builds the new level's cache and draws it",
		lambda s: s["flag"] == 1 and s["cache"] == second and s["path"] == "world" and candidates is not None
		and s["candidates"] != candidates and s["frame_tris"] > 0 and s["near"] > 0 and s["near_built"] == s["near"]))
	new = [line for line in cache_lines(lines, after="level") if line.startswith("%s%s: " % (CACHE_LINE, second))]
	checks.append((bool(new), "elev_zone_view: a cache line of %s after the level change" % second if new else
		"elev_zone_view: a cache line of %s after the level change: %s" % (second, cache_lines(lines, after="level") or "none")))
	# The lines of the TAS code (the engine's own error text is a run problem below). Every start of this game copy
	# logs its command line (-silent_error_mode) and "***FATAL***: Too many lmap-textures", which ends nothing.
	bad = [line for line in lines if line.startswith("[tas_") and ("error" in line.lower() or "FATAL" in line)]
	checks.append((not bad, "elev_zone_view: no error line" if not bad else "elev_zone_view: error lines: %s" % bad[:3]))
	zone = [line for line in lines if line.startswith("[tas_editor] zone ")]
	for line in zone:
		print("NOTE elev_zone_view: %s" % line, flush=True)
	for step in ("on", "reload", "level"):
		if found.get(step):
			print("NOTE elev_zone_view: %s: %s" % (step, found[step]["line"]), flush=True)
	for line in lines:
		if BUILD.match(line):
			print("NOTE elev_zone_view: %s" % line, flush=True)
	checks.append(picture_check(h))
	problem = h.run_problem(result)
	if problem:
		checks.append((False, "elev_zone_view: run problem (start 1): %s" % problem))

	# Start 2: the flag is on in the start configuration, before a level exists.
	h.install_test(NAME + "_on", test_two(c))
	h.write_config(c.config({COMMAND: "1"}), NAME + "_on")
	result = h.run_game(200)
	found = stats_by_step(result.log_lines)
	checks.append(stats_check(found, "start on", "elev_zone_view: on from the start configuration draws once a level exists",
		lambda s: s["path"] == "world" and s["frame_tris"] > 0))
	problem = h.run_problem(result)
	if problem:
		checks.append((False, "elev_zone_view: run problem (start 2): %s" % problem))
	return checks
