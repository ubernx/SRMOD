"""The elevator zones in the TAS editor (plan 2026-11-24-tas-elevator-zone, Task 11; design 10.3 comparison 3, 13,
14.3, 15.3).

The project of elev_editor (tas_test_elev_ed, its lift script on the save tas_test_elev, elevarea), one game start,
1280 by 720. The anchor level script of elev_common is not in the script root (as in elev_editor). The test:
	open      "tas_editor_open", "@wait editor edit", "tas_editor_export_trace ezed_off"
	off       the shell's free camera 60 m above the save's spot, looking straight down (the pose of "camera top"
	          is not taken: the top view stands 25 m above its focus, "tas_editor_ui camera" sets a pose in free
	          only), 30 frames, "tas_editor_ui rect panel:world", screenshot ezed_off; the free camera 60 m above the far
	          spot (FAR metres from the save's spot in plan, straight down), 30 frames, screenshot ezed_far_off; the
	          camera back at the pose of ezed_off, 30 frames
	top       "tas_highlight_elevator_zone on", elev_zone_view.FILL_WAIT frames (the fill), zonestats, screenshot ezed_on; "tas_editor_selftest
	          quick", "@wait editor edit" (the prediction is computed again with the highlight on),
	          "tas_editor_export_trace ezed_on"
	far       the free camera at the pose of ezed_far_off, elev_zone_view.FILL_WAIT frames, zonestats, screenshot ezed_far
	first     "tas_editor_ui camera first", 30 frames, "@wait editor edit", zonestats, screenshot ezed_first
	off again "tas_highlight_elevator_zone off", 5 frames, zonestats; "tas_editor_close discard"

Checks:
- "the prediction is the same with the highlight on": ezed_off and ezed_on are identical (h.identical_traces);
- "the editor draws the zones": step top has path=editor, frame_tris > 0, cut=0 and near=<n>/<n> with n > 0 (the
  camera is 60 m above the spot: the 80 m are a plan distance), so every bucket within 80 m was built before the
  picture;
- "the top view shows them": in the world panel's rectangle (step off), changed(ezed_on, ezed_off) of
  elev_zone_view (pixels that differ by more than 20 in a channel) is at least 1 % of the rectangle;
- "the editor draws them around its camera": step far has path=editor, frame_tris > 0, cut=0 and near=<n>/<n>
  with n > 0; "the far view shows them": in the world panel's rectangle changed(ezed_far, ezed_far_off) is at
  least 1 % of it. The far
  spot lies FAR (x, z) from the save's spot, 241.7 m in plan, over a farmstead with crates and a roofed shed
  (zones in the view; picked by a probe run, task 2026-11-25-tas-zone-editor-camera): the 80 m around the
  camera and the 80 m around the actor do not overlap, and a view straight down from 60 m does not reach the
  actor's zones, so the picture differs only when the zones are built and drawn around the editor's camera, not
  around the actor;
- "first person draws them": step first has path=editor and frame_tris > 0 (the shell gives no world list
  there: the list holds the zones alone);
- "off inside a session": step off again has cache=none and frame_tris=0;
- "no error line": no "[tas_" line with "error" or "FATAL", and no run problem.
The pictures are written to <OUT_DIR>/screenshots/ezed_*.png.
"""
import os
import re

NAME = "elev_zone_editor"
ORDER = 325

COMMAND = "tas_highlight_elevator_zone"
TIMEOUT_S = 300
HEIGHT = 60.0               # metres above the save's spot
FAR = (100.0, -220.0)       # metres in plan from the save's spot to the far spot (x, z): 241.7 m, more than 2 * 80 m
SHOTS = ("ezed_off", "ezed_on", "ezed_far_off", "ezed_far", "ezed_first")
VISIBLE = 0.01
STEP = "[tas_test] zone editor "
RECT_LINE = re.compile(r"^\[tas_editor\] rect panel:world (\d+),(\d+),(\d+),(\d+)$")


def editor_test(key, pose, far_pose, fill_wait):
	return "\n".join(["@log zone editor begin", "@timeout %d" % (TIMEOUT_S - 30), "@wait_menu", "tas_editor_open " + key,
		"@wait editor edit", "tas_editor_export_trace ezed_off",
		"tas_editor_ui camera free %s" % pose, "@wait_frames 30", "@log zone editor off", "tas_editor_ui rect panel:world",
		"tas_editor_ui screenshot ezed_off", "@wait_frames 5",
		"tas_editor_ui camera free %s" % far_pose, "@wait_frames 30", "tas_editor_ui screenshot ezed_far_off", "@wait_frames 5",
		"tas_editor_ui camera free %s" % pose, "@wait_frames 30",
		"@log zone editor top", "%s on" % COMMAND, "@wait_frames %d" % fill_wait, "tas_editor_dev zonestats", "tas_editor_ui screenshot ezed_on",
		"@wait_frames 5", "tas_editor_selftest quick", "@wait editor edit", "tas_editor_export_trace ezed_on",
		"@log zone editor far", "tas_editor_ui camera free %s" % far_pose, "@wait_frames %d" % fill_wait, "tas_editor_dev zonestats",
		"tas_editor_ui screenshot ezed_far", "@wait_frames 5",
		"@log zone editor first", "tas_editor_ui camera first", "@wait_frames 30", "@wait editor edit", "tas_editor_dev zonestats",
		"tas_editor_ui screenshot ezed_first", "@wait_frames 5",
		"@log zone editor off again", "%s off" % COMMAND, "@wait_frames 5", "tas_editor_dev zonestats",
		"tas_editor_close discard", "@wait_menu", "@log zone editor end", "@flush", "quit", ""])


def stats_by_step(zv, lines):
	"""{step: the fields of the first zonestats line after "[tas_test] zone editor <step>"}."""
	found, step = {}, None
	for line in lines:
		if line.startswith(STEP):
			step = line[len(STEP):].strip()
			continue
		m = zv.STATS.match(line)
		if m and step is not None and step not in found:
			found[step] = {"cache": m.group(2), "path": m.group(8), "frame_tris": int(m.group(9)), "near_built": int(m.group(11)),
				"near": int(m.group(12)), "cut": int(m.group(13)), "line": line}
	return found


def stats_check(found, step, text, test):
	s = found.get(step)
	if not s:
		return False, "%s: no zonestats line" % text
	ok = test(s)
	return ok, "%s (%s)" % (text, s["line"]) if ok else "%s: %s" % (text, s["line"])


def load_shots(h):
	"""{shot: the image of the screenshot or None}; each image found is also written to <OUT_DIR>/screenshots."""
	images = {}
	for shot in SHOTS:
		image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot))
		if image:
			h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % shot))
		images[shot] = image
	return images


def picture_check(h, zv, lines, images, on_shot, off_shot, text):
	missing = [shot for shot in (off_shot, on_shot) if not images[shot]]
	if missing:
		return False, "%s: no screenshot %s" % (text, ", ".join(missing))
	off, on = images[off_shot], images[on_shot]
	if (on["width"], on["height"]) != (off["width"], off["height"]):
		return False, "%s: the screenshots differ in size" % text
	rects = [m for m in (RECT_LINE.match(line) for line in lines) if m]
	if not rects:
		return False, "%s: no rect panel:world line" % text
	x0, y0, x1, y1 = (int(v) for v in rects[0].groups())
	x0, x1 = max(0, x0), min(off["width"], x1)
	y0, y1 = max(0, y0), min(off["height"], y1)
	size = (x1 - x0) * (y1 - y0)
	if size <= 0:
		return False, "%s: empty world rectangle %s" % (text, rects[0].group(0))
	count = zv.changed(on, off, (x0, x1, y0, y1))
	detail = "world %d,%d,%d,%d of %dx%d: changed(%s, %s)=%d of %d pixels (%.1f %%)" % (x0, y0, x1, y1, off["width"], off["height"],
		on_shot, off_shot, count, size, 100.0 * count / size)
	print("NOTE elev_zone_editor: %s" % detail, flush=True)
	ok = count >= VISIBLE * size
	return ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail)


def run(h, options):
	c = h.scenario_helper("elev_common")
	ed = h.scenario_helper("elev_editor")
	zv = h.scenario_helper("elev_zone_view")
	c.install(h)
	start = c.start_state(h)
	anchor = os.path.join(h.APPDATA, "tas_scripts", c.ANCHOR)
	if os.path.isfile(anchor):
		os.remove(anchor)
	target = os.path.join(h.APPDATA, "tas_scripts", ed.KEY + ".ltx")
	h.make_dirs(os.path.dirname(target))
	for path in (target, target + ".tmp", target + ".autosave", target + ".autosave.found", target + ".path", target + ".path.tmp",
			target + ".path.old"):
		if path not in h._added_files:
			h._added_files.append(path)
	h.write_text(target, ed.project_text(c, start))
	for name in ("ezed_off", "ezed_on"):
		h.keep_trace(name, "stale")
	for shot in SHOTS:
		h.remove_file(os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % shot))

	x, y, z = start["pos"]
	pose = "%.3f,%.3f,%.3f,0,90" % (x, y + HEIGHT, z)
	far_pose = "%.3f,%.3f,%.3f,0,90" % (x + FAR[0], y + HEIGHT, z + FAR[1])
	print("NOTE elev_zone_editor: far pose %s" % far_pose, flush=True)
	h.install_test(NAME, editor_test(ed.KEY, pose, far_pose, zv.FILL_WAIT))
	h.write_config(c.config(), NAME)
	result = h.run_game(TIMEOUT_S)
	off_trace = h.keep_trace("ezed_off", NAME)
	on_trace = h.keep_trace("ezed_on", NAME)
	lines = result.log_lines
	found = stats_by_step(zv, lines)
	for step in ("top", "far", "first", "off again"):
		if found.get(step):
			print("NOTE elev_zone_editor: %s: %s" % (step, found[step]["line"]), flush=True)

	checks = []
	same, how = h.identical_traces(off_trace, on_trace)
	text = "elev_zone_editor: the prediction is the same with the highlight on"
	checks.append((same, "%s (%s)" % (text, how) if same else "%s: %s" % (text, how)))
	checks.append(stats_check(found, "top", "elev_zone_editor: the editor draws the zones",
		lambda s: s["path"] == "editor" and s["frame_tris"] > 0 and s["cut"] == 0 and s["near"] > 0 and s["near_built"] == s["near"]))
	images = load_shots(h)
	checks.append(picture_check(h, zv, lines, images, "ezed_on", "ezed_off", "elev_zone_editor: the top view shows them"))
	checks.append(stats_check(found, "far", "elev_zone_editor: the editor draws them around its camera",
		lambda s: s["path"] == "editor" and s["frame_tris"] > 0 and s["cut"] == 0 and s["near"] > 0 and s["near_built"] == s["near"]))
	checks.append(picture_check(h, zv, lines, images, "ezed_far", "ezed_far_off", "elev_zone_editor: the far view shows them"))
	checks.append(stats_check(found, "first", "elev_zone_editor: first person draws them",
		lambda s: s["path"] == "editor" and s["frame_tris"] > 0))
	checks.append(stats_check(found, "off again", "elev_zone_editor: off inside a session",
		lambda s: s["cache"] == "none" and s["frame_tris"] == 0))
	bad = [line for line in lines if line.startswith("[tas_") and ("error" in line.lower() or "FATAL" in line)]
	problem = h.run_problem(result)
	problems = bad[:3] + ([problem] if problem else [])
	checks.append((not problems, "elev_zone_editor: no error line" if not problems else "elev_zone_editor: no error line: %s" % problems))
	return checks
