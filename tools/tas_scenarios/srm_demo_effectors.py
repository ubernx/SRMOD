"""World effects in the live demo editor and the exported frames.

Needs fx_cordon.srdm in the private demos folder or SRM_FIXTURES. TAS_RENDERERS
selects r2 (controls and individual effects) and r1 (smoke test). Each uses a
fresh copy of the take and temporary projects. Pictures go to
intermediate/tas_tests/srm_demo_effectors/. Set SRM_EFFECTS_PREVIEW to default,
balanced or full to run just the moving R2 preview benchmark. Full keeps the
selected ray grid while moving. All modes use only GI and reflections.

SRM_EFFECTS_GRID=1080 or 2160 instead compares 1080p, 1440p and 2160p rays
at the chosen output height on R2. The 1080 run also steps through F7 on a
720p window. The 2160 run needs a private profile without render_presets.ltx.
Pictures go into grid_1080 or grid_2160 under the usual output directory.
"""
import os
from pathlib import Path
import shutil
import tempfile
import time

NAME = "srm_demo_effectors"
ORDER = 433

# User graphics settings survive the preset script unless explicitly overridden.
# Log their active values from inside the game before opening the demo.
GRAPHICS = dict(_preset="Extreme", texture_lod="0", r__geometry_lod="1.2", r__detail_density="0.2",
	r__tf_aniso="16", rs_vis_distance="1.5", r2_tf_mipbias="0", r1_tf_mipbias="0", r2_ls_squality="1",
	r2_sun="on", r2_sun_details="on", r2_sun_focus="on", r2_sun_tsm="on", r2_tonemap="on",
	r2_aa="on", r2_aa_kernel="0.7", r2_ls_bloom_fast="off", r1_dlights="on", r__supersample="4")


def path_shot(name, position, yaw, pitch, end_yaw=None, duration=4000000):
	"""Keep the camera fixed through the warm-up and export unless a pan is requested."""
	return f"""shot kind=path name={name} in=18000000 out={18000000 + duration} first=18000000 dir=0,0 distance=0 height=0 lag=0 chase=0
srcam 1
anchor {position} {yaw}
curve linear
ease_ends 0
key t=0 mask=PDRF pos={position} dir={yaw},{pitch} roll=0 fov=75
key t={duration} mask=PDRF pos={position} dir={yaw if end_yaw is None else end_yaw},{pitch} roll=0 fov=75
end
"""


# The campfire of srm_demo_fx. Editor angles use the opposite sign to srm_demos_test_view.
SHOT = path_shot("fire", "-204.4,-18.6,-142", -51, 20)
VILLAGE = path_shot("village", "-206,-16,-152", 0, 7)
PAN = path_shot("pan", "-206,-16,-152", -35, 7, end_yaw=35, duration=14000000)

# The 5 degree/s village pan of the measurements on an RTX 4060.
# The driver executes one command per frame. DUMP expands to three commands,
# and its flush takes a fourth, giving 48 frames between the two markers.
PREVIEW = """HOLD k5 50
srm_demos_test_shell seek 20000
@wait_frames 8
HOLD kF7 50
srm_demos_test_shell point away
HOLD kSPACE 50
DUMP pan_start
@flush
@wait_frames 44
DUMP pan_end
@flush
@wait_ms 750
SHOT moving
HOLD kSPACE 50
@wait_frames 8
SHOT paused
"""

# Start with 1080p selected at 720p. Step through both larger grids while
# paused, then check Fast and Balanced during playback and pause again.
GRID_EDITOR = """HOLD k5 50
HOLD kH 50
srm_demos_test_shell seek 20000
@wait_frames 8
HOLD kF7 50
srm_demos_test_shell point 3 717
SHOT ray1080
AT 1257 181
srm_demos_test_shell point 3 717
SHOT ray1440
AT 1257 181
srm_demos_test_shell point 3 717
SHOT ray2160
HOLD kSPACE 50
SHOT fast
AT 1166 207
srm_demos_test_shell point 3 717
SHOT balanced
AT 1257 207
HOLD kSPACE 50
srm_demos_test_shell point 3 717
SHOT paused
CTRL kS
@flush
"""

# At 1280x720, open with F7, close and reopen with the toolbar. Try GI and undo.
# Turn Curves on, advance the formula, reset, undo, then save with preview bypassed.
EDITOR = """HOLD k5 50
HOLD kH 50
srm_demos_test_shell seek 20000
@wait_ms 2500
HOLD kF7 50
srm_demos_test_shell point away
SHOT panel
AT 120 12
SHOT closed
AT 120 12
AT 1125 107
AT 1210 155
srm_demos_test_shell point away
SHOT gi
CTRL kZ
AT 1180 127
SHOT original
AT 1210 155
AT 1257 207
DUMP changed
AT 1205 84
DUMP reset
CTRL kZ
DUMP restored
srm_demos_test_shell point away
SHOT enabled
AT 1095 84
srm_demos_test_shell point away
SHOT bypass
CTRL kS
@flush
"""

# Keep the actual defaults separate from the deliberately coarse, stronger stress cases.
DEFAULT_RAYS = dict(giOn=1, reflOn=1)
GRID_RAYS = {"warm": {}, "off": {}, "gi450": dict(giOn=1), "gi1080": dict(giOn=1, rayScale=4),
	"ray1080": dict(DEFAULT_RAYS, rayScale=4),
	"ray1440": dict(DEFAULT_RAYS, rayScale=5), "ray2160": dict(DEFAULT_RAYS, rayScale=6),
	"repeat": dict(DEFAULT_RAYS, rayScale=4)}
PREVIEW_MODES = {"default": DEFAULT_RAYS, "full": dict(DEFAULT_RAYS, rayPreview=1), "balanced": dict(DEFAULT_RAYS, rayPreview=2)}
GI = dict(giOn=1, rayScale=0, giQuality=1)
REFLECT = dict(reflOn=1, rayScale=0, reflSamples=1, groundStrength=.7, stoneStrength=.7)
ALL = dict(GI, **REFLECT, giSpecQuality=1, aoOn=1, hdrOn=1, curveOn=1)
VILLAGE_FX = dict(giOn=1, reflOn=1, aoOn=1, hdrOn=1, curveOn=1, rayScale=2, aoQuality=4)


def cases(renderer):
	# The first job primes the world for repeatable exports (srm_demo_render).
	items = {"warm": {}, "off": {}, "ao": dict(aoOn=1)}
	if renderer == "r2":
		# "curves" is the project saved from the actual editor controls.
		items.update(curves={}, hdr=dict(hdrOn=1), first={}, firstfx=dict(curveOn=1),
			gi_default=dict(giOn=1), gi_bounce=dict(giOn=1, giAO=0), reflect_default=dict(reflOn=1), both_default=DEFAULT_RAYS,
			gi=GI, reflect=REFLECT, combined=ALL, reordered=ALL,
			again=dict(ALL, rayDebug=3, aoDebug=1, hdrDebug=1), gamma=ALL, compute=dict(ALL, backend=1),
			village={}, villagefx=VILLAGE_FX, villagefine=dict(VILLAGE_FX, rayScale=4, giQuality=3, reflSamples=3, aoRate=0))
	else:
		items.update(combined=ALL, reordered=ALL)
	items["reset"] = {}
	return items


def difference(a, b, area=(430, 250, 1010, 520)):
	"""Share of visibly changed pixels and mean channel error in a grid over the campfire."""
	x0, y0, x1, y1 = area
	changed = total = n = 0
	for y in range(y0, y1, 4):
		left, right = a["rows"][y], b["rows"][y]
		for i in range(3*x0, 3*x1, 12):
			d = [abs(left[j] - right[j]) for j in range(i, i + 3)]
			changed += max(d) >= 3
			total += sum(d)
			n += 1
	return changed / n, total / (3 * n)


def editor_shots(h, demo, out, prefix, shots, checks):
	images = {}
	for name in shots:
		path = Path(h.screenshots_dir()) / (demo + "_" + name + ".tga")
		image = h.load_image(path)
		if image:
			images[name] = image
			h.write_png(image, out / (prefix + name + ".png"))
		path.unlink(missing_ok=True)
	checks.append((len(images) == len(shots), "r2: editor screenshots, found %s" % list(images)))
	return images


def ui_checks(h, flow, result, demo, project, out, checks):
	states = flow.dumps(result.log_lines)
	counts = [states.get(step, {}).get("undo") for step in ("changed", "reset", "restored")]
	checks.append((counts == [2, 3, 2], "r2: toggle, formula, group reset and undo in Effects, undo counts %s" % counts))
	settings = [line.split()[1:] for line in project.read_text().splitlines() if line.startswith("effect ")]
	checks.append((settings == [["curveOn", "1"], ["curveShape", "5"]], "r2: saved Curves settings %s" % settings))
	shots = ("panel", "closed", "gi", "original", "enabled", "bypass")
	images = editor_shots(h, demo, out, "editor_", shots, checks)
	if len(images) == len(shots):
		panel, _ = difference(images["panel"], images["closed"], (1040, 40, 1260, 500))
		gi, _ = difference(images["original"], images["gi"])
		on, _ = difference(images["original"], images["enabled"])
		bypass, _ = difference(images["original"], images["bypass"])
		checks.append((panel > .1, "r2: F7 and toolbar change %.1f%% of the panel" % (panel * 100)))
		checks.append((gi > .01, "r2: GI changed %.1f%% of the preview" % (gi * 100)))
		checks.append((on > .1 and bypass < on / 4, "r2: Curves changed %.1f%% of the preview, bypass %.1f%%" % (on * 100, bypass * 100)))


def preserved(label, before, after, box, colour):
	"""Opaque text and HUD colours should be unchanged even where the world is graded."""
	x0, y0, x1, y1 = box
	same = count = 0
	for a, b in zip(before["rows"][y0:y1], after["rows"][y0:y1]):
		for i in range(3*x0, 3*x1, 3):
			if a[i:i+3] == colour:
				count += 1
				same += b[i:i+3] == colour
	return count > 50 and same > .95 * count, "%s colour preserved at %d/%d pixels" % (label, same, count)


def drum_detail(before, after):
	"""Compare horizontal brightness differences on the front of the campfire drum.

	Returns their cosine similarity and the RMS contrast relative to before. Reflections may
	lift the whole surface. The original texture should still have its light and dark details
	in the same places. A flat reflection or uncorrelated noise has a similarity of zero.
	Similarity cannot see a texture that is flattened evenly, contrast can.
	"""
	w, h = before["width"], before["height"]
	x0, x1 = round(562*w/1280), round(690*w/1280)
	y0, y1 = round(337*h/720), round(383*h/720)
	step = max(1, round(2*w/1280))

	def gradient(row, x):
		i, j = 3*x, 3*(x+step)
		return 3*(row[j]-row[i]) + 6*(row[j+1]-row[i+1]) + row[j+2]-row[i+2]

	aa = ab = bb = 0
	for y in range(y0, y1):
		left, right = before["rows"][y], after["rows"][y]
		for x in range(x0, x1 - step):
			a, b = gradient(left, x), gradient(right, x)
			aa += a*a
			ab += a*b
			bb += b*b
	return (ab / (aa*bb)**.5, (bb/aa)**.5) if aa and bb else (0, 0)


def brightness(image):
	"""Rows of (3R + 6G + B), ten times the brightness in 8-bit levels."""
	return [[3*r + 6*g + b for r, g, b in zip(row[0::3], row[1::3], row[2::3])] for row in image["rows"]]


def pixel_noise(rows, blocks, size=16):
	"""RMS difference between a pixel and the mean of its four neighbours, for each block."""
	noise = []
	for x0, y0 in blocks:
		total = 0
		for y in range(y0, y0 + size):
			above, row, below = rows[y-1], rows[y], rows[y+1]
			for x in range(x0, x0 + size):
				total += (4*row[x] - above[x] - below[x] - row[x-1] - row[x+1])**2
		noise.append(total / (size*size))
	return noise


def calm_blocks(rows, size=16, count=200):
	"""The calmest blocks of medium brightness below the HUD timer, where added grain shows first."""
	h, w = len(rows), len(rows[0])
	blocks = []
	for y0 in range(h//4//size*size, h - 2*size, size):
		for x0 in range(size, w - 2*size, size):
			mean = sum(sum(rows[y][x0:x0+size]) for y in range(y0, y0 + size)) / (size*size)
			if 250 < mean < 2000:
				blocks.append((x0, y0))
	noise = pixel_noise(rows, blocks, size)
	return [block for _, block in sorted(zip(noise, blocks))[:count]]


def quality_checks(images, names, checks):
	"""Look for black holes, grain and a flattened texture in the finished pictures.

	The limits fit the campfire shot only. A grainy dark room would need its own. The first two
	checks do not fit jobs with AO either, which darkens on purpose. At 1280x720 they
	give 15395 dark pixels and a noise ratio of 1.58 there. The values next to the limits
	below were measured at the same size on a Radeon 760M.
	"""
	before = brightness(images["off"])
	blocks = calm_blocks(before)
	base = sum(pixel_noise(before, blocks))
	checks.append((len(blocks) == 200 and base > 0, "r2: %d calm blocks for the noise check" % len(blocks)))
	if not base:
		return
	limit = 50 * len(before) * len(before[0]) / (1280*720)
	for name in names:
		if name not in images:
			continue
		after = brightness(images[name])
		# Pixels that lost more than 10 levels and ended at 8 or below. All four jobs had none.
		dark = sum(b <= 80 and a - b > 100 for left, right in zip(before, after) for a, b in zip(left, right))
		checks.append((dark <= limit, "r2 %s: %d new dark pixels, maximum %d" % (name, dark, limit)))
		# gi_default .988, gi_bounce 1.015, reflect_default 1.002, both_default .989
		noise = (sum(pixel_noise(after, blocks)) / base)**.5
		checks.append((noise <= 1.1, "r2 %s: noise on calm surfaces %.3f of off, maximum 1.10" % (name, noise)))
		# gi_default .915, gi_bounce .867, reflect_default 1.000, both_default .915
		_, contrast = drum_detail(images["off"], images[name])
		least = .9 if name == "reflect_default" else .75
		checks.append((contrast >= least, "r2 %s: drum contrast %.3f of off, minimum %.2f" % (name, contrast, least)))


def grid_checks(images, height, checks):
	"""Only the ray grid should change. Use a second 1080p trace to measure run-to-run drift."""
	width = height * 16 // 9
	sizes = {(p["width"], p["height"]) for p in images.values()}
	ok = sizes == {(width, height)} and images.keys() == GRID_RAYS.keys()
	checks.append((ok, "r2 grid: all jobs at %dx%d, found %s" % (width, height, sizes)))
	if not ok:
		return
	area = tuple(round(v * height / 720) for v in (430, 100, 1010, 520))
	_, noise = difference(images["ray1080"], images["repeat"], area)
	checks.append((noise < .25, "r2 grid: repeated 1080p trace mean difference %.4f/255" % noise))
	for name in ("gi450", "gi1080", "ray1080", "ray1440", "ray2160"):
		changed, mean = difference(images["off"], images[name], area)
		score, _ = drum_detail(images["off"], images[name])
		checks.append((changed > .01 and score >= .55, "r2 %s vs off: %.2f%% changed by >=3, mean %.3f/255, drum detail %.3f"
			% (name, 100*changed, mean, score)))
	for a, b in (("gi450", "gi1080"), ("ray1080", "ray1440"), ("ray1440", "ray2160"), ("ray1080", "ray2160")):
		changed, mean = difference(images[a], images[b], area)
		checks.append((mean > 2*noise + .001, "r2 %s vs %s: %.2f%% changed by >=3, mean %.4f/255" % (a, b, 100*changed, mean)))


def film_checks(h, render, result, renderer, jobs, demo, out, checks, grid=""):
	found, images = render.films(result), {}
	folder = Path(h.APPDATA) / "demos" / "renders"
	for name in jobs:
		done = found.get(name, [])
		# Use the exporter's exact filename pattern. A prefix like gi_* also matches gi_default.
		pattern = Path(done[0][-1]).name if len(done) == 1 else ""
		files = sorted(folder.glob(pattern)) if pattern.startswith(demo + "_" + name + "_") else []
		image = h.load_image(files[-1]) if files else None
		ok = len(done) == 1 and done[0][0] and done[0][2] == len(files) == 2 and image is not None
		checks.append((ok, "%s %s: two exported frames, found %d" % (renderer, name, len(files))))
		if ok:
			images[name] = image
			h.write_png(image, out / (renderer + "_" + name + ".png"))
	for line in result.log_lines:
		if "SRM rays:" in line or "SRM effects:" in line or line.startswith("! srm render:"):
			h.note(renderer + " " + line)
	errors = [line for line in result.log_lines if "! SRM effects:" in line]
	checks.append((not errors, "%s: no effects errors %s" % (renderer, errors[:2])))
	# The editor and consecutive jobs can reuse the ray scene, so the device is logged only at creation.
	section = h.scenario_helper("srm_demo_common").section
	devices = lambda lines: [line.split(": ", 1)[1] for line in lines
		if line.startswith(("* SRM rays: DXR", "* SRM rays: Compute"))]
	first = next((i for i, line in enumerate(result.log_lines) if line.startswith("[tas_test] part ")), 0)
	backend = (devices(result.log_lines[:first]) or [""])[-1]
	for name in jobs:
		backend = (devices(section(result.log_lines, "part " + name)) or [backend])[-1]
		if name in ("combined", "compute", "ray1080"):
			checks.append((bool(backend) and (name != "compute" or backend.startswith("Compute")),
				"%s %s ray backend: %s" % (renderer, name, backend)))
	if grid:
		grid_checks(images, int(grid), checks)
		return
	if "off" not in images:
		return
	for name in ("reflect_default", "both_default"):
		if name in images:
			score, _ = drum_detail(images["off"], images[name])
			checks.append((score >= .55, "r2 %s: drum detail similarity %.3f, minimum 0.55" % (name, score)))
	if renderer == "r2":
		quality_checks(images, ("gi_default", "gi_bounce", "reflect_default", "both_default"), checks)
	if "gi_bounce" in images:
		# With GI occlusion disabled, check for a real gain over the ungraded picture.
		brighter = darker = 0
		for a, b in zip(images["off"]["rows"], images["gi_bounce"]["rows"]):
			for before, after in zip(a, b):
				brighter += after - before >= 2
				darker += before - after >= 2
		checks.append((brighter > darker and brighter > 100, "r2 GI bounce without occlusion: %d channels brighter by >=2, %d darker" % (brighter, darker)))
	if "first" in images and "firstfx" in images:
		a, b = images["first"], images["firstfx"]
		changed, _ = difference(a, b)
		checks.append((changed > .01, "r2: Curves changed %.2f%% of the first person view" % (100*changed)))
		checks.append(preserved("r2 HUD", a, b, (0, a["height"]*4//5, a["width"]//8, a["height"]), bytes((16, 227, 206))))
	for name in ("villagefx", "villagefine"):
		if "village" in images and name in images:
			changed, mean = difference(images["village"], images[name], (100, 100, 1800, 1000))
			checks.append((changed > .1, "r2 %s: %.2f%% of the 1080p view changed, mean %.3f/255" % (name, 100*changed, mean)))
	for name in ("gi_default", "reflect_default", "both_default", "gi", "reflect", "ao", "hdr", "curves", "combined", "compute", "reset"):
		if name not in images:
			continue
		changed, mean = difference(images["off"], images[name])
		ok = mean < .25 if name == "reset" else changed > .01
		checks.append((ok, "%s %s vs off: %.2f%% changed by >=3, mean %.3f/255" % (renderer, name, 100*changed, mean)))
	if "combined" not in images:
		return
	combined = images["combined"]
	checks.append(preserved(renderer + " timer", images["off"], combined, (0, 0, 400, 230), bytes((0, 191, 255))))
	if "reordered" in images:
		changed, mean = difference(combined, images["reordered"])
		checks.append((changed > .01, "%s: reordering the same effects changed %.2f%% of pixels, mean %.3f/255"
			% (renderer, 100*changed, mean)))
		checks.append(preserved(renderer + " reordered timer", images["off"], images["reordered"],
			(0, 0, 400, 230), bytes((0, 191, 255))))
	for name, tolerance in (("again", .25), ("compute", 2.0)):
		if name in images:
			_, mean = difference(combined, images[name])
			checks.append((mean < tolerance, "%s: combined vs %s, mean %.3f/255" % (renderer, name, mean)))
	if "gamma" in images:
		table = {m[1]: bytes.fromhex(m[2]) for m in map(render.GAMMA_TABLE.search, result.log_lines) if m}
		want = bytearray(b"".join(combined["rows"]))
		got = b"".join(images["gamma"]["rows"])
		for i, key in enumerate("rgb"):
			if key in table:
				want[i::3] = want[i::3].translate(table[key])
		share = sum(a == b for a, b in zip(want, got)) / len(want)
		checks.append((len(table) == 3 and share >= render.GAMMA_EQUAL_R2, "r2: gamma over combined effects and timer, %.4f%% equal" % (100*share)))


def timed_preview(h, c, mode, lines, config, flags, checks):
	"""Use the game's log flush time and cross-check with a monotonic timer."""
	times = []

	def mark():
		times.append((os.stat(h.game_log_path()).st_mtime_ns, time.perf_counter()))

	callbacks = {"[tas_test] DUMP pan_start": mark, "[tas_test] DUMP pan_end": mark}
	poll = h.POLL_S
	try:
		h.POLL_S = .01
		result = c.play(h, NAME + "_r2", lines, config, flags=flags, timeout_s=500, on_line=callbacks)
	finally:
		h.POLL_S = poll
	flow = h.scenario_helper("srm_demo_editor_flow")
	states = flow.dumps(result.log_lines)
	start, end = states.get("pan_start", {}), states.get("pan_end", {})
	backend = next((line for line in result.log_lines if line.startswith(("* SRM rays: DXR", "* SRM rays: Compute"))), "")
	errors = [line for line in result.log_lines if "! SRM effects:" in line]
	checks.append((bool(backend) and not errors, "r2 preview: %s %s" % (backend, errors[:2])))
	frames = end.get("hook", 0) - start.get("hook", 0)
	yaw = start.get("yaw", 0), end.get("yaw", 0)
	moving = all(s.get("playing") == 1 and s.get("view") == 5 and s.get("size") == "1280x720" for s in (start, end))
	checks.append((moving and frames == 48 and yaw[1] > yaw[0], "r2 preview: %d frames, yaw %.2f to %.2f" % (frames, *yaw)))
	if len(times) != 2:
		checks.append((False, "r2 preview: missing timing marker"))
		return result
	seconds = (times[1][0] - times[0][0]) / 1e9
	observed = times[1][1] - times[0][1]
	checks.append((seconds > 0 and abs(seconds - observed) < .1, "r2 %s preview: %d frames in %.3f s, %.2f fps (poll %.3f s)"
		% (mode, frames, seconds, frames / seconds if seconds > 0 else 0, observed)))
	return result


def effect_lines(settings):
	return "".join("effect %s %s\n" % pair for pair in settings.items())


def play(h, c, render, renderer, take, preset, out, checks, preview, grid):
	flow = h.scenario_helper("srm_demo_editor_flow")
	demo = take.stem
	with take.open("rb") as f:
		editor = f.read(20)[16:].hex() + "_" + demo
	jobs = {} if preview else GRID_RAYS if grid else cases(renderer)
	lines = ["@timeout 450", "@wait_menu", "@wait_ms 1000", "@log quality", "renderer"] + list(GRAPHICS) + ["@log -", "@flush"]
	editor_file = take.parent / "projects" / (editor + ".srproj")
	if preview or grid == "1080":
		effects = effect_lines(PREVIEW_MODES[preview] if preview else GRID_RAYS["ray1080"])
		h.install_appdata_file(str(editor_file), render.project(take, demo, [], effects + (PAN if preview else SHOT)))
	if renderer == "r2" and grid != "2160":
		script = PREVIEW if preview else GRID_EDITOR if grid else EDITOR
		lines += ["srm_demos_editor " + demo] + [line.replace("tas_test_flow_", demo + "_") for line in flow.expand("OPEN\n" + script)]
	else:
		lines += ["srm_demos_test_open " + demo, "@wait_ms 1500", "@wait_level", "srm_demos_test_seek 20000 0", "@wait_frames 10"]
	for name, settings in jobs.items():
		title = editor if name == "curves" else demo + "_" + name
		project = take.parent / "projects" / (title + ".srproj")
		effects = effect_lines(settings)
		if name == "reordered":
			# Both ray layers run after a full-screen effect, with separate
			# passes on opposite sides of AO and HDR. No change to ray settings.
			effects += "effect_order curves reflection ao hdr gi\n"
		village = name.startswith("village")
		shot = "" if name.startswith("first") else VILLAGE if village else SHOT
		ranges = [(name, 20000, 20030, "image_sequence" if village else preset, "path" if shot else "first")]
		text = render.project(take, demo, ranges, effects + shot)
		if village or grid:
			text = text.replace("hud groups=31742 model=1", "hud groups=0 model=0")
		h.install_appdata_file(str(project), text)
		if name == "gamma":
			lines += ["srm_demos_test_gamma 1.5 1.5 0.5"]
		lines += render.job(name, title) + ["@flush"]
		if name == "gamma":
			lines += ["srm_demos_test_gamma off"]
	config = c.base_config(renderer="renderer_" + renderer, srm_timer="on", srm_demos_indicator="0", rs_stats="off", srm_demos_editor_ui_scale="1", **GRAPHICS)
	flags = render.FLAGS + (("-smap4096",) if renderer == "r2" else ())
	lines += ["@log end", "@flush", "quit"]
	if preview:
		result = timed_preview(h, c, preview, lines, config, flags, checks)
	else:
		result = c.play(h, NAME + "_" + renderer, lines, config, flags=flags, timeout_s=500)
	checks.append(c.ran(h, result, renderer))
	quality = c.section(result.log_lines, "quality")
	h.note("%s active quality: %s" % (renderer, " ".join(quality)))
	active = dict(line[2:].rstrip(".").split(" ", 1) for line in quality if line.startswith("- ") and " " in line[2:])
	different = [key for key, value in dict(GRAPHICS, renderer="renderer_" + renderer).items() if active.get(key) != value]
	checks.append((not different, "%s: Extreme graphics, mismatched settings %s" % (renderer, different)))
	if preview:
		# The F7 status line displays the actual grid. Take both shots after timing.
		editor_shots(h, demo, out, "preview_" + preview + "_", ("moving", "paused"), checks)
		return
	if grid == "1080":
		editor_shots(h, demo, out, "editor_", ("ray1080", "ray1440", "ray2160", "fast", "balanced", "paused"), checks)
		checks.append(("effect rayScale 6" in editor_file.read_text().splitlines(), "r2 F7: saved the 2160p ray grid"))
	elif renderer == "r2" and not grid:
		ui_checks(h, flow, result, demo, editor_file, out, checks)
	film_checks(h, render, result, renderer, jobs, demo, out, checks, grid)


def run(h, options):
	c, render = h.scenario_helper("srm_demo_common"), h.scenario_helper("srm_demo_render")
	demos, out = Path(c.demos_dir(h)), Path(h.OUT_DIR) / NAME
	fixture = Path(os.environ.get("SRM_FIXTURES") or demos) / "fx_cordon.srdm"
	if not fixture.is_file():
		return [(False, "missing fx_cordon.srdm, set SRM_FIXTURES")]
	preview = os.environ.get("SRM_EFFECTS_PREVIEW", "")
	if preview and preview not in PREVIEW_MODES:
		return [(False, "SRM_EFFECTS_PREVIEW must be default, balanced or full")]
	grid = os.environ.get("SRM_EFFECTS_GRID", "")
	if grid:
		if grid not in ("1080", "2160") or preview:
			return [(False, "SRM_EFFECTS_GRID must be 1080 or 2160 with SRM_EFFECTS_PREVIEW unset")]
		out = out / ("grid_" + grid)
	demos.mkdir(parents=True, exist_ok=True)
	out.mkdir(parents=True, exist_ok=True)
	presets = demos / "render_presets.ltx"
	preset = "image_sequence"
	if grid == "2160":
		if presets.exists():
			return [(False, "use a private profile without render_presets.ltx for the 2160p image sequence")]
		preset = "t_grid_4k"
		settings = dict(render.PRESET, width=3840, height=2160, output="tga", audio="wav")
		text = "srpreset 1\npreset " + preset + "\n" + "".join("%s %s\n" % pair for pair in settings.items()) + "end\n"
		h.install_appdata_file(str(presets), text)
	elif not grid and not preview and not presets.exists():
		h.install_appdata_file(str(presets), render.preset_file())
		preset = "t_seq_small"
	checks = []
	renderers = ["r2"] if preview or grid else os.environ.get("TAS_RENDERERS", "r2,r1").replace("renderer_", "").split(",")
	for renderer in renderers:
		with tempfile.NamedTemporaryFile(dir=demos, prefix="fx_test_", suffix=".srdm", delete=False) as copy:
			take = Path(copy.name)
		try:
			shutil.copyfile(fixture, take)
			play(h, c, render, renderer, take, preset, out, checks, preview, grid)
		finally:
			take.unlink(missing_ok=True)
			for path in (demos / "renders").glob(take.stem + "_*"):
				if path.suffix in (".tga", ".wav"):
					path.unlink()
			for path in (demos / "projects" / "_recovery").glob("????????_" + take.stem + ".srproj"):
				path.unlink()
	return checks
