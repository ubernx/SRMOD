"""The render job of a demo (design 2026-12-14-srm-demos, I, L.2 "srm_demo_render"; package P31).

Needs the fixtures fx_bar, fx_loads and fx_cordon in the private demos folder, or their folder in SRM_FIXTURES (they are copied then), the test
tool srm_mp4_probe (its head says how it is built) and binaries/Release/srm_encode.exe (xr_3da/srm_encode/build.bat). The
command srm_demos_render reads a project and the presets that this file writes. One game for each case and renderer:

 seq     60 pictures 1920x1080 as TGA files with a WAV file: their number, and the length of the sound to the sample. R1 and R2.
 mp4     300 pictures at 60 and 120 at 60000/1001 per second through srm_encode.exe: number, steps and duration of the pictures and
         the length of the sound; wrong names are refused; a job that is cancelled leaves a good shorter file; a killed and a
         suspended helper end the job and not the game. R2.
 switch  a range over a change of the level and its loading screens: 361 pictures. R2.
 changer the changer's Yes of fx_loads (the Bar to the Garbage, 29.2 to 35.6 s of file time) as 462 TGA pictures 1280x720: no picture is black
         (95 % of its pixels nearly black), from the Bar's last picture over the disconnect and the first frames of the start
         (the timer alone) to the loading screens and the Garbage (G.7). The glow of the loading bar is whole in the pictures where it is
         at least half lit, a saw of spikes (the 2D player culling half of the bar's strip) fails it (BAR_RUN, BAR_COVER).
         Checks the short confirmation before disconnect and 42 pictures across a same-level quickload for black frames
         and shutter samples that mix in loading. R2.
 gamma   the end of the load of the Garbage in fx_loads (34.4 to 36.4 s of file time: the last loading screen, the precache frames,
         the world with its HUD) as 120 TGA pictures 1280x720, three times, the last with srm_demos_test_gamma 1.5 1.5 0.5: every
         picture is the table that the job logged applied to the neutral one (the table lies over the 2D list too, I.7). R1 and R2.
         The glow of the loading bar is whole in its loading screens too (BAR_RUN, BAR_COVER).
         SRM_GAMMA_BASE=<folder> keeps the first neutral film there, or compares it with the one kept before (another build).
 edge    ranges that begin in a menu and in loading screens (first picture without a world); what is not in the files is told: a wrong
         preset file, a preset that is not there, the view "free", a job without a file; a sequence without its first picture keeps its
         number; the mark at 4K. R2.
 sound   a take with one shot put into it: the shot begins in the mp4 where it begins in the take. A loop started during a
         quickload is silent through precache and audible on return to the level. R2.
 blur    a camera turns by 37 and by 147 pixels per picture at 3840x2160 with 16 sub-frames or more: the shutter at 180 degrees
         gives 16 and 19 of them, at 360 degrees 16 and 37, twice the same. R2.
 4k      3840x2160, 16 sub-frames, 2 s of play, with the memory lines. R2.
fx_loads is a take of a TAS run (lockstep): it plays at game pace, in demo time, while its INDEX and the projects on disk hold file
time. The ranges of its cases are written in file time and the job takes them over into demo time, so the counts are those of
demo time (FX_LOADS_DEMO).
SRM_CASES (default all) and TAS_RENDERERS (default r1,r2) choose. The films go to intermediate/tas_tests/srm_demo_render/
with three pictures of each as .png; nothing stays in the game copy.
"""
import math
import os
import re
import shutil
import struct
import subprocess
import zlib

NAME = "srm_demo_render"
ORDER = 429
FLAGS = ("-srm_test", "-tas_test")
BAR = (2935, 73308)						# ms of the level segment of fx_bar
# fx_loads, in file time: the Bar ends with the changer's Yes and its autosave at 29755 ms, the menu segment of the disconnect
# runs to 29991, the loading screens to 34860, then the Garbage.
CHANGER = (29200, 35600)
CHANGER_YES = 29755
CHANGER_BLACK = 0.95
CHANGER_LOADING = 30400				# the loading screen says 'Loading saved game "<account>_autosave.sav"' (from 30333 ms)
# The glow of the loading bar. The strip of the bar is recorded as a list with alternating winding and the 2D player draws without
# culling; with the default culling half of its triangles are gone and the glow is a saw of separate spikes. The box of the bar in the
# 1024x768 layout is scaled to the picture; lit are yellow to orange pixels. In the pictures where the bar is at least half filled
# (changer: from CHANGER_BAR on, where the glow holds half of its final light or more; gamma: the loading screens before the level)
# the longest run of columns with a lit pixel is at least BAR_RUN of the box's width, and the lit columns are at least BAR_COVER of
# the span from the first to the last of them. Measured at 1280x720 (12/2026), the worst picture of each case, with culling /
# without: run 0.04 / 0.29; covered 0.27 (changer R2), 0.35 (gamma R1 and R2) / 0.72 (changer R2), 0.88 (gamma R1 and R2). The bounds
# lie between, with room on both sides. The pictures before half (225 to 350 of the changer, a third to two fifths filled) cover only
# 0.52 to 0.65 also when whole, hence the start of the check at half. The glow is the same on R1 and R2 (playtest T1a).
BAR_BOX = (379, 726, 647, 763)
BAR_RUN = 0.12
BAR_COVER = 0.55
CHANGER_BAR = 34100				# file time of the first picture with the bar at least half filled (picture 372 of the case)
# The demo time (us) of those file times (ms), from the reader's pace map W of the fixture p19b-fix1 (srm_demos_test_segments
# with the file times gives them in a game). Before the Bar (26212 ms) both are equal; the Bar ran faster than real time and
# lasts 4.204478 s more at game pace; the menu and the loading screens after it keep their length.
FX_LOADS_DEMO = {21200: 21200000, 27200: 27212438, 29200: 32107834, 29755: 33959478, 30400: 34604478, 34100: 38304478, 35600: 39804478}
# switch: 21.2 to 27.2 s of file time is 27.212438 - 21.2 = 6.012438 s of demo time, ceil(6.012438 * 60) = 361 pictures.
SWITCH_PICTURES = 361
# changer: 29.2 to 35.6 s of file time is 39.804478 - 32.107834 = 7.696644 s of demo time (the part of the Bar in it lasts
# 1.296644 s more), ceil(7.696644 * 60) = ceil(461.80) = 462 pictures.
CHANGER_PICTURES = 462
# gamma: the end of the load of the Garbage in fx_loads. The level segment of the Garbage begins at 34860 ms of file time
# (39064 ms of demo time, srm_demos_test_segments), picture 29 of the range. A job shows its world from picture 61 on: 61 to 78
# are the precache frames, which still show the loading screen as the 2D list over the world; from 79 on the world and its HUD.
GAMMA_RANGE = (34400, 36400)
GAMMA_TEST = os.environ.get("SRM_GAMMA_TEST", "1.5 1.5 0.5")		# "1 1 1": how well the range repeats itself
# The share of the channels of every picture that equal the table applied to the neutral picture. The mark "TAS" (0.04 %) is
# drawn after the table. Measured on both renderers (12/2026): at least 99.95 % with the table after the 2D list; with the table
# before it 1.5 % in the precache frames (pictures 61 to 78) and 93.4 % in the world (its HUD). R2 gets room for its exposure.
GAMMA_EQUAL_R1 = 0.999
GAMMA_EQUAL_R2 = 0.995
GAMMA_SHOWN = (1, 70, 120)			# as .png: the loading screen, a precache frame, the world with its HUD
GAMMA_TABLE = re.compile(r"srm render: gamma table ([rgb]) ([0-9a-f]{512})$")
SEGMENT = re.compile(r"srm_demos_test: segment=\d+ kind=(\d+) t0=(\d+) t1=(\d+) file_t0=(\d+) file_t1=(\d+) level=(\S+)")
PLACE = (-246.33, -21.6, -133.63, 73)	# where the camera of the case blur stands: a recorded one of fx_cordon (x, y, z, yaw)

PRESET = {"width": 1920, "height": 1080, "fps_num": 60, "fps_den": 1, "output": "mp4", "codec": "h264", "encoder": "auto", "profile": "high",
	"gop_ms": 2000, "rate_mode": "quality", "qp": 20, "bitrate_kbps": 20000, "container": "mp4", "audio": "aac", "audio_rate": 48000,
	"audio_kbps": 192, "fast_subframes": 0, "subframes": 1, "shutter_deg": 180, "jitter": "off", "supersample": 1, "gamma": "recorded",
	"loads": "keep", "music": "on", "mark_tas": "on"}
BLUR = dict(width=3840, height=2160, subframes=16, fast_subframes=64, jitter="on")
PRESETS = {
	"t_seq": dict(output="tga", audio="wav"),
	"t_seq_small": dict(output="tga", audio="wav", width=1280, height=720),
	"t_seq_quickload": dict(output="tga", audio="wav", width=1280, height=720, subframes=8, shutter_deg=360, jitter="off"),
	"t_mp4": {},
	"t_ntsc": dict(fps_num=60000, fps_den=1001, audio_rate=44100),
	"t_small": dict(width=1280, height=720),
	"t_wav": dict(width=1280, height=720, audio="wav"),
	"t_blur180": BLUR,
	"t_blur360": dict(BLUR, shutter_deg=360),
	"t_4k": BLUR,
}
DONE = re.compile(r"(! )?srm render: '([^']*)' (done|failed): (?:(.*), )?(\d+) pictures(?:, sub-frames (\d+) to (\d+), mean ([\d.]+), largest step ([\d.]+) px)?: (.*)")
VIDEO = re.compile(r"video (\d+x\d+), (\d+) pictures, first at (-?\d+), steps (\d+) to (\d+), duration (\d+), (\d+) equal")
SOUND = re.compile(r"sound (\d+) Hz, (\d+) samples, first at (-?\d+), loudest (\d+), from (-?\d+)")


def preset_file():
	text = "srpreset 1\n"
	for name, changes in PRESETS.items():
		text += "preset %s\n" % name + "".join("%s %s\n" % item for item in dict(PRESET, **changes).items()) + "end\n"
	return text


def varint(value):
	out = bytearray()
	while value > 0x7F:
		out.append(value & 0x7F | 0x80)
		value >>= 7
	out.append(value)
	return bytes(out)


def sounding(path, target, after_ms, name, offset_ms, loop=False):
	"""A copy of a take with one sound in it, because a game without a sound device records none (E.6a, SND): a 2D voice that
	starts 400 ms after the first key group behind after_ms, offset_ms into its file. Returns its time in us. The copy has no index and no end: the
	player reads it as a take that was not closed and whose seals do not fit."""
	blocks = []
	with open(path, "rb") as f:
		data = f.read()
	at = 64
	while data[at:at + 4] == b"SRB1":
		stored = struct.unpack_from("<I", data, at + 24)[0]
		blocks.append((bytearray(data[at:at + 40]), data[at + 40:at + 40 + stored]))
		at += 40 + stored
	blocks = [b for b in blocks if b[0][4] not in (0x31, 0x32)]

	def block(kind, flags, like, t_us, records):
		payload = b"".join(varint(dt) + bytes([number]) + varint(len(body)) + body for dt, number, body in records)
		head = bytearray(like)
		head[4], head[6], head[7] = kind, 0, flags
		struct.pack_into("<QIII", head, 16, t_us, len(payload), len(payload), len(records))
		return head, payload
	key = next(i for i, (head, _) in enumerate(blocks) if head[4] == 0x15 and head[7] & 1 and struct.unpack_from("<Q", head, 16)[0] > after_ms * 1000)
	seal = next(i for i in range(key, len(blocks)) if blocks[i][0][4] == 0x30)
	t_key = struct.unpack_from("<Q", blocks[key][0], 16)[0]
	# The name goes behind the last entry of the dictionary, in a block of its own: ids rise without a hole over the take.
	number, words = 0, max(i for i, (head, _) in enumerate(blocks) if head[4] == 0x02)
	for head, payload in blocks:
		if head[4] == 0x02:
			raw, p = zlib.decompress(payload, -15) if head[6] == 1 else payload, 0
			while p < len(raw):
				fields = []
				while len(fields) < 3:		# dt, then type, length
					if len(fields) == 1:
						fields.append(raw[p])
						p += 1
						continue
					value = shift = 0
					while True:
						byte = raw[p]
						p += 1
						value |= (byte & 0x7F) << shift
						shift += 7
						if byte < 0x80:
							break
					fields.append(value)
				number += fields[1] == 1
				p += fields[2]
	entry = varint(number + 1) + bytes([5]) + varint(len(name)) + name.encode("ascii")
	blocks.insert(words + 1, block(0x02, 0, blocks[words][0], struct.unpack_from("<Q", blocks[words][0], 16)[0], [(0, 1, entry)]))
	start = varint(1) + varint(number + 1) + bytes([3 if loop else 2]) + varint(offset_ms) + struct.pack("<7f", 0, 0, 1, 1, 1, 1, 100) + b"\xFF" + varint(0)
	blocks.insert(seal, block(0x16, 1, blocks[key][0], t_key, [(0, 6, struct.pack("<4f", 1, 1, 1, 1) + b"\0"), (400000, 1, start)]))
	with open(target, "wb") as f:
		f.write(data[:64])
		for i, (head, payload) in enumerate(blocks):
			struct.pack_into("<I", head, 8, i)
			struct.pack_into("<I", head, 36, zlib.crc32(bytes(payload), zlib.crc32(bytes(head[:36]))) & 0xFFFFFFFF)
			f.write(head + payload)
	return t_key + 400000


def project(take, name, ranges, shots=""):
	"""ranges: (name, first ms, last ms, preset[, view])."""
	with open(take, "rb") as f:
		take_id = f.read(32)[16:].hex()
	text = "srproj 1\ntake %s\ntake_name %s\nhud groups=31742 model=1\npreset 1080p60\n" % (take_id, name)
	for title, t0, t1, preset, *view in ranges:
		text += "range in=%d out=%d name=%s preset=%s view=%s\n" % (t0 * 1000, t1 * 1000, title, preset, view[0] if view else "first")
	return text + shots + "end\n"


def turn(name, t0, t1, pixels, height=2160, fps=60):
	"""A path shot at PLACE that turns by so many pixels per picture: fov 90 is 50.625 degrees high at 16:9."""
	focal = height / 2.0 / math.tan(math.radians(90 * 9 / 16.0 / 2))
	degrees = math.degrees(pixels / focal) * fps * (t1 - t0) / 1000.0
	x, y, z, yaw = PLACE or (0, 0, 0, 0)
	place = "%s,%s,%s" % (x, y, z)
	text = "shot kind=path name=%s in=%d out=%d first=%d dir=0,0 distance=0 height=0 lag=0 chase=0\n" % (name, t0 * 1000, t1 * 1000, t0 * 1000)
	text += "srcam 1\nanchor %s %s\ncurve linear\nease_ends 0\n" % (place, yaw)
	for t, angle in ((0, yaw), ((t1 - t0) * 1000, yaw + degrees)):
		text += "key t=%d mask=PDRF pos=%s dir=%.6f,0 roll=0 fov=90\n" % (t, place, angle)
	return text + "end\n"


def probe(h, path, pictures=()):
	"""(size, pictures, first, smallest step, largest step, duration, equal), (rate, samples, first, loudest, onset) of a video."""
	exe = os.path.join(h.REPO, "intermediate", "srm_tests_bin", "srm_mp4_probe", "srm_mp4_probe.exe")
	video = sound = None
	for number, tga in pictures or [(None, None)]:
		done = subprocess.run([exe, path] + ([str(number), tga] if tga else []), capture_output=True, text=True, timeout=600)
		video, sound = VIDEO.search(done.stdout), SOUND.search(done.stdout)
	h.note("%s: %s" % (os.path.basename(path), done.stdout.strip().replace("\n", "; ")))
	return (video.groups() if video else None), (tuple(int(v) for v in sound.groups()) if sound else None)


def small(h, tga, png, n):
	image = h.load_image(tga)
	if not image:
		return False
	rows = []
	for row in image["rows"][::n]:
		out = bytearray(len(row[0::3 * n]) * 3)
		for c in range(3):
			out[c::3] = row[c::3 * n]
		rows.append(bytes(out))
	h.write_png({"width": len(rows[0]) // 3, "height": len(rows), "rows": rows}, png)
	return True


def films(result):
	"""{range: [(good, message, pictures, (fewest, largest, mean, step), file)]} of a game."""
	found = {}
	for line in result.log_lines:
		match = DONE.match(line)
		if match:
			bad, name, _, message, pictures, fewest, largest, mean, step, path = match.groups()
			found.setdefault(name, []).append((not bad, message or "", int(pictures), (fewest, largest, mean, step), path))
	return found


def take_films(h, out, label, found):
	"""Moves the files of a game into out; {range: [path]} of the files without extension."""
	folder, moved = os.path.join(h.APPDATA, "demos", "renders"), {}
	for name, entries in found.items():
		for entry in entries:
			if entry[4] == "no file":
				moved.setdefault(name, []).append("")
				continue
			base = os.path.basename(entry[4]).replace("_*.tga", "").replace(".part.mp4", "").replace(".mp4", "")
			target = os.path.join(out, label + "_" + base)
			for file in os.listdir(folder):
				if file.startswith(base):
					os.replace(os.path.join(folder, file), target + file[len(base):])
			moved.setdefault(name, []).append(target)
	return moved


def job(name, project_name="p31"):
	return ["@log part " + name, "srm_demos_render %s %s" % (project_name, name), "@wait_frames 3", "@wait render -", "@wait_frames 5"]


def play(h, c, test, r, demo, ranges, lines, shots="", **more):
	demos = c.demos_dir(h)
	take = os.path.join(demos, demo + ".srdm")
	os.makedirs(os.path.join(demos, "projects"), exist_ok=True)
	with open(os.path.join(demos, "projects", "p31.srproj"), "w", newline="\n") as f:
		f.write(project(take, demo, ranges, shots))
	with open(os.path.join(demos, "render_presets.ltx"), "w", newline="\n") as f:
		f.write(preset_file())
	lines = ["@timeout 900", "@wait_menu", "srm_demos_test_open " + demo, "@wait_ms 1500", "@wait_level", "@wait_frames 5",
		"srm_demos_test_seek %d 0" % ranges[0][1], "@wait_frames 10", "@wait_level", "srm_demos_test_seek"] + lines + ["@log end", "@flush", "quit"]
	config = c.base_config(renderer="renderer_" + r, srm_timer="on", srm_demos_indicator="0", rs_stats="off")
	result = c.play(h, NAME + "_" + test, lines, config, flags=FLAGS, timeout_s=1500, **more)
	for line in result.log_lines:
		if "srm render:" in line or "srm demo:" in line or "srm_demos_test:" in line:
			h.note("%s %s log: %s" % (r, test, line[:330]))
	return result


def check_video(h, checks, label, path, size, pictures, num, den, rate, shots=(), png=2):
	tgas = [(n, "%s_%d.tga" % (path, n)) for n in shots]
	video, sound = probe(h, path + ".mp4", tgas) if os.path.isfile(path + ".mp4") else (None, None)
	for n, tga in tgas:
		small(h, tga, "%s_%d.png" % (path, n), png)
		if os.path.isfile(tga):
			os.remove(tga)
	length = 10000000.0 * pictures * den / num
	step = 10000000.0 * den / num
	good = video and video[0] == size and int(video[1]) == pictures and abs(int(video[2])) <= 1 and abs(int(video[3]) - step) <= 2 and \
		abs(int(video[4]) - step) <= 2 and abs(int(video[5]) - length) < 400000
	checks.append((bool(good), "%s: %d pictures %s, steps of %.0f, %.3f s (%s)" % (label, pictures, size, step, length / 1e7, video)))
	# The last block of AAC is filled up: up to 1024 samples more, and its own first block of 1024 is left out by the reader or not.
	wanted = rate * pictures * den / num
	checks.append((bool(sound) and sound[0] == rate and abs(sound[1] - wanted) <= 2 * 1024 + 1 and abs(sound[2]) <= 1, "%s: sound of %d samples wanted, %s" %
		(label, wanted, sound)))
	return video, sound


def run_seq(h, c, checks, r, out):
	result = play(h, c, "seq", r, "fx_bar", [("second", BAR[0] + 20000, BAR[0] + 21000, "t_seq")], job("second"))
	found = films(result)
	checks.append(c.ran(h, result, "seq " + r))
	one = found.get("second", [(False, "", 0, (), "")])[0]
	path = take_films(h, out, "seq_" + r, found).get("second", [""])[0]
	files = ["%s_%06d.tga" % (path, n) for n in range(1, 61)]
	count = len([f for f in os.listdir(out) if path and f.startswith(os.path.basename(path)) and f.endswith(".tga")])
	whole = all(os.path.isfile(f) and os.path.getsize(f) == 18 + 1920 * 1080 * 3 for f in files)
	checks.append((one[0] and one[2] == count == 60 and whole, "seq %s: 60 pictures of 1920x1080: %s, %d files" % (r, one[:3], count)))
	samples = 0
	if os.path.isfile(path + ".wav"):
		with open(path + ".wav", "rb") as f:
			head = f.read(44)
		rate, data = struct.unpack_from("<I", head, 24)[0], struct.unpack_from("<I", head, 40)[0]
		samples = data // 4 if rate == 48000 and data + 44 == os.path.getsize(path + ".wav") else -1
	checks.append((samples == 48000, "seq %s: the sound has %d samples, 48000 wanted" % (r, samples)))
	for n in (1, 30, 60):
		small(h, files[n - 1], "%s_%06d.png" % (path, n), 2)
	for f in files:
		if os.path.isfile(f):
			os.remove(f)


def run_mp4(h, c, checks, r, out):
	enc = h.scenario_helper("srm_test_enc").Helper(h)
	b = BAR[0]
	ranges = [("five", b + 10000, b + 15000, "t_mp4"), ("ntsc", b + 30000, b + 32002, "t_ntsc"), ("long", b + 1000, b + 61000, "t_small")]
	lines = job("five") + job("ntsc") + ["@log part refused", "srm_demos_render p31 nothing", "srm_demos_render other five", "srm_demos_render cancel",
		"@log part cancelled", "srm_demos_render p31 long", "@wait_frames 250", "srm_demos_render cancel", "@wait render -", "@wait_frames 5",
		"@log part killed", "srm_demos_render p31 long", "@wait_frames 250", "@log helper dies", "@flush", "@wait render -", "@wait_frames 5",
		"@log part stuck", "srm_demos_render p31 long", "@wait_frames 250", "@log helper sleeps", "@flush", "@wait render -", "@wait_frames 5",
		"@log part escape", "srm_demos_render p31 long", "@wait_frames 250"] + ["tas_test_input now key kESCAPE down", "@wait_frames 5",
		"tas_test_input now key kESCAPE up", "@wait_frames 5"] * 2 + ["@wait render -", "@wait_frames 5",
		"@log part closed", "srm_demos_render p31 long", "@wait_frames 250", "srm_demos_test_open", "@wait_frames 10", "@wait render -", "@wait_menu"]
	result = play(h, c, "mp4", r, "fx_bar", ranges, lines, on_line={"helper dies": lambda: enc.end(True), "helper sleeps": lambda: enc.end(False)})
	found = films(result)
	checks.append(c.ran(h, result, "mp4 " + r))
	paths = take_films(h, out, "mp4_" + r, found)
	for name, pictures, num, den, rate in (("five", 300, 60, 1, 48000), ("ntsc", 120, 60000, 1001, 44100)):
		one = found.get(name, [(False, "", 0)])[0]
		checks.append((one[0] and one[2] == pictures, "mp4 %s %s: done (%s)" % (r, name, one[:3])))
		check_video(h, checks, "mp4 %s %s" % (r, name), paths.get(name, [""])[0], "1920x1080", pictures, num, den, rate, (0, pictures // 2, pictures - 1))
	refused = [line for line in c.section(result.log_lines, "part refused") if "srm render:" in line]
	checks.append((len(refused) == 3 and "no such range" in refused[0] and "cannot be read" in refused[1] and "no job" in refused[2],
		"mp4 %s: wrong names are told in one line each: %s" % (r, refused)))
	jobs = found.get("long", []) + [(True, "missing", 0)] * 5
	checks.append((jobs[0][0] and "cancelled" in jobs[0][1] and 20 < jobs[0][2] < 3600, "mp4 %s: the cancelled job is a good end (%s)" % (r, jobs[0][:3])))
	if jobs[0][2] > 20:
		check_video(h, checks, "mp4 %s cancelled" % r, paths["long"][0], "1280x720", jobs[0][2], 60, 1, 48000)
	checks.append((not jobs[1][0] and "ended by itself" in jobs[1][1], "mp4 %s: a killed helper ends the job with its reason (%s)" % (r, jobs[1][:3])))
	checks.append((jobs[3][0] and "cancelled" in jobs[3][1] and 0 < jobs[3][2] < 3600, "mp4 %s: Esc twice cancels (%s)" % (r, jobs[3][:3])))
	checks.append((not jobs[4][0] and "closed" in jobs[4][1] and 20 < jobs[4][2] < 3600, "mp4 %s: closing the demo ends the job (%s)" % (r, jobs[4][:3])))
	if jobs[4][2] > 20:
		check_video(h, checks, "mp4 %s closed" % r, paths["long"][4], "1280x720", jobs[4][2], 60, 1, 48000)
	checks.append((not jobs[2][0] and "does not answer" in jobs[2][1], "mp4 %s: a suspended helper ends the job with its reason (%s)" % (r, jobs[2][:3])))



def run_switch(h, c, checks, r, out):
	result = play(h, c, "switch", r, "fx_loads", [("over", 21200, 27200, "t_small")], job("over"))
	found = films(result)
	checks.append(c.ran(h, result, "switch " + r))
	one = found.get("over", [(False, "", 0)])[0]
	n = SWITCH_PICTURES
	checks.append((one[0] and one[2] == n, "switch %s: a film over a change of the level is whole, %d pictures (%s)" % (r, n, one[:3])))
	path = take_films(h, out, "mp4_" + r, found).get("over", [""])[0]
	check_video(h, checks, "switch %s" % r, path, "1280x720", n, 60, 1, 48000, (0, 100, n - 1))



def black_share(h, tga):
	"""The share of nearly black pixels (sum of the channels below 24) of a picture, every 4th pixel of every 4th row; None
	without one."""
	image = h.load_image(tga)
	if not image:
		return None
	black = total = 0
	for row in image["rows"][::4]:
		for i in range(0, len(row) - 2, 12):
			total += 1
			black += row[i] + row[i + 1] + row[i + 2] < 24
	return black / float(total) if total else None


def bar_glow(h, tga):
	"""(lit pixels, longest run of columns with a lit pixel, lit columns, span of the lit columns, width of the box) of the box of the
	loading bar in a picture; None without one."""
	image = h.load_image(tga)
	if not image:
		return None
	w, high = image["width"], image["height"]
	x0, x1 = BAR_BOX[0] * w // 1024, BAR_BOX[2] * w // 1024
	y0, y1 = BAR_BOX[1] * high // 768, BAR_BOX[3] * high // 768
	columns = [0] * (x1 - x0)
	for row in image["rows"][y0:y1]:
		for x in range(x0, x1):
			red, green, blue = row[x * 3], row[x * 3 + 1], row[x * 3 + 2]
			if red > 140 and green > 90 and blue < 90 and red > blue + 80:
				columns[x - x0] += 1
	longest = run = 0
	for lit in columns:
		run = run + 1 if lit else 0
		longest = max(longest, run)
	lit_columns = [i for i, lit in enumerate(columns) if lit]
	return sum(columns), longest, len(lit_columns), (lit_columns[-1] - lit_columns[0] + 1) if lit_columns else 0, x1 - x0


def keep_bar(h, tga, png):
	"""The bar of a picture with a margin, in full size, as a .png file."""
	image = h.load_image(tga)
	if image:
		w, high = image["width"], image["height"]
		x0, x1 = (BAR_BOX[0] - 40) * w // 1024, (BAR_BOX[2] + 40) * w // 1024
		y0, y1 = (BAR_BOX[1] - 12) * high // 768, (BAR_BOX[3] + 12) * high // 768
		rows = [row[x0 * 3:x1 * 3] for row in image["rows"][y0:y1]]
		h.write_png({"width": x1 - x0, "height": len(rows), "rows": rows}, png)


def bar_checks(checks, label, glow, numbers):
	"""Three checks on the bar_glow() results of the pictures numbers (the bar at least half filled in each): all there and lit, the
	longest run, the covered columns."""
	have = [n for n in numbers if glow.get(n)]
	peak = max([glow[n][0] for n in have] or [0])
	runs = [glow[n][1] / float(glow[n][4]) for n in have]
	covers = [glow[n][2] / float(glow[n][3]) if glow[n][3] else 0.0 for n in have]
	checks.append((len(have) == len(numbers) and peak > 0, "%s: the loading bar glows in %d pictures with the bar half filled or more (the brightest has %d lit pixels)"
		% (label, len(have), peak)))
	checks.append((bool(have) and min(runs) >= BAR_RUN, "%s: the glow of the bar is whole: longest run of lit columns %s of its width at the least, %.2f wanted"
		% (label, "%.2f" % min(runs) if have else "-", BAR_RUN)))
	checks.append((bool(have) and min(covers) >= BAR_COVER, "%s: the glow of the bar has no gaps: lit columns of their span %s at the least, %.2f wanted"
		% (label, "%.2f" % min(covers) if have else "-", BAR_COVER)))


def run_changer(h, c, checks, r, out):
	"""The level change of fx_loads through the changer's Yes (the Bar to the Garbage): its autosave, the menu segment of the
	disconnect, the loading screens and the first second of the Garbage, as TGA pictures. No picture may be black (G.7)."""
	t0, t1, fps = CHANGER[0], CHANGER[1], 60
	# The same-level quickload enters SEG_LEVEL at 13780.718 ms and holds the last gameplay picture until loading
	# resumes at 14396.587 ms. Picture 39 starts at 14383.333 ms, but its last shutter sample would fall at
	# 14397.916 ms. It should still show held gameplay; picture 40 is back in loading.
	ranges = [("yes", t0, t1, "t_seq_small"), ("quickload", 13750, 14450, "t_seq_quickload")]
	result = play(h, c, "changer", r, "fx_loads", ranges, job("yes") + job("quickload"))
	found = films(result)
	checks.append(c.ran(h, result, "changer " + r))
	pictures = CHANGER_PICTURES
	one = found.get("yes", [(False, "", 0, (), "")])[0]
	checks.append((one[0] and one[2] == pictures, "changer %s: %d pictures over the change of the level (%s)" % (r, pictures, one[:3])))
	paths = take_films(h, out, "changer_" + r, found)
	path = paths.get("yes", [""])[0]
	shares = [black_share(h, "%s_%06d.tga" % (path, n)) for n in range(1, pictures + 1)]
	# Picture n shows the demo time d0 + (n - 1) / fps; the picture of a file time x is the one of its demo time.
	d0 = FX_LOADS_DEMO[t0] / 1000.0
	at = lambda x: int((FX_LOADS_DEMO[x] / 1000.0 - d0) * fps / 1000)
	dark = [(n, d0 + (n - 1) * 1000.0 / fps, s) for n, s in enumerate(shares, 1) if s is None or s >= CHANGER_BLACK]
	runs = []
	for n, t, s in dark:
		if runs and runs[-1][1] == n - 1:
			runs[-1][1], runs[-1][3] = n, t
		else:
			runs.append([n, n, t, t])
	h.note("changer %s: black share of every 30th picture: %s" % (r, ", ".join("%d %.0f%%" % (n, 100 * s) for n, s in enumerate(shares, 1)
		if s is not None and n % 30 == 1)))
	checks.append((not dark, "changer %s: no black picture (%.0f %% of the pixels or more): %s" % (r, 100 * CHANGER_BLACK,
		"; ".join("pictures %d to %d, %.0f to %.0f ms of demo time" % tuple(x) for x in runs) or "none")))
	# The Bar prompt opened at 33880.421 ms of demo time and was answered 2.901 ms later, between two UI samples.
	# Its yellow warning ring should first appear in picture 108 and stay on the last picture before disconnect.
	def warning_ring(n):
		image = h.load_image("%s_%06d.tga" % (path, n))
		if not image or (image["width"], image["height"]) != (1280, 720):
			return -1
		return sum(row[i] > 200 and row[i + 1] > 110 and row[i + 2] < 100 and row[i + 1] > row[i + 2] + 60
			for row in image["rows"][290:371] for i in range(289 * 3, 394 * 3, 3))

	ring = [warning_ring(n) for n in (107, 108, 112)]
	checks.append((0 <= ring[0] < 500 and min(ring[1:]) > 1200, "changer %s: confirmation appears on time (yellow pixels before, during, last: %s)" %
		(r, ring)))
	# The bar of the loading screens, from the first picture of the loading to the end: the glow is whole (G1).
	first = at(CHANGER_LOADING) + 1
	glow = dict((n, bar_glow(h, "%s_%06d.tga" % (path, n))) for n in range(first, pictures + 1))
	half = [n for n in range(at(CHANGER_BAR) + 1, pictures + 1) if glow[n]]
	h.note("changer %s: bar glow (lit pixels, longest run of lit columns, lit columns of their span) of every 30th picture: %s" % (r, ", ".join(
		"%d: %d, %d, %d/%d" % ((n,) + glow[n][:4]) for n in sorted(glow) if glow[n] and (n - first) % 30 == 0)))
	bar_checks(checks, "changer " + r, glow, range(at(CHANGER_BAR) + 1, pictures + 1))
	if half:
		keep_bar(h, "%s_%06d.tga" % (path, half[-1]), "%s_%06d_bar.png" % (path, half[-1]))
	kept = [1, 107, 108, pictures, at(CHANGER_LOADING) + 1] + [x[0] for x in runs[:3]] + [at(CHANGER_YES) + k for k in (0, 10, 20)]
	for n in sorted(set(kept)):
		if 1 <= n <= pictures:
			small(h, "%s_%06d.tga" % (path, n), "%s_%06d.png" % (path, n), 2)
	for n in range(1, pictures + 1):
		if os.path.isfile("%s_%06d.tga" % (path, n)):
			os.remove("%s_%06d.tga" % (path, n))

	one = found.get("quickload", [(False, "", 0, (), "")])[0]
	path = paths.get("quickload", [""])[0]
	checks.append((one[0] and one[2] == 42 and bool(path), "changer %s: 42 pictures over the same-level quickload (%s; %s)" %
		(r, one[:3], path or "no output path")))
	if not path:
		return

	held, boundary, loading = (tga_body("%s_%06d.tga" % (path, n)) for n in (38, 39, 40))
	mix = None
	if held and boundary and loading and len(held) == len(boundary) == len(loading):
		# Project the change from 38 to 39 onto the change from 38 to 40. Allow 5% for exposure variation;
		# one of eight loading samples would move the picture about 12.5% toward loading in a linear blend.
		toward_loading = transition = 0
		for before, edge, after in zip(held[::7], boundary[::7], loading[::7]):
			delta = after - before
			toward_loading += (edge - before) * delta
			transition += delta * delta
		if transition:
			mix = toward_loading / transition
	checks.append((mix is not None and mix <= 0.05, "changer %s: quickload picture 39 moves %s from held picture 38 toward loading picture 40 (at most 5%%)" %
		(r, "%.1f%%" % (100 * mix) if mix is not None else "an unknown amount: missing or incomparable pictures")))

	dark = []
	for n in range(1, 43):
		tga = "%s_%06d.tga" % (path, n)
		share = black_share(h, tga)
		if share is None or share >= CHANGER_BLACK:
			dark.append(n)
		if os.path.isfile(tga):
			if n in (38, 39, 40):
				small(h, tga, "%s_%06d.png" % (path, n), 2)
			os.remove(tga)
	checks.append((not dark, "changer %s: no black or missing picture over the same-level quickload (%.0f %% threshold): %s" %
		(r, 100 * CHANGER_BLACK, dark or "none")))


def tga_body(path):
	"""The pixel bytes of a TGA file as SrmTga writes it (BGR from the bottom row up), None without one."""
	if not os.path.isfile(path):
		return None
	with open(path, "rb") as f:
		data = f.read()
	return data[18 + data[0]:] if len(data) > 18 else None


def run_gamma(h, c, checks, r, out):
	"""The gamma table "as recorded" lies over the whole picture, also over the 2D list: the end of the load of the Garbage
	(loading screen, precache frames, the world with its HUD) rendered as TGA three times: neutral, neutral and with
	srm_demos_test_gamma. Every picture of the third film is the table that the job logged applied to the picture of the
	second. The first film only makes the next two alike: its world is not the same as that of a later job (on R1 a third of
	the channels of the world one or two codes off), the world of the second and the third is (on R1 at most a few channels). The mark "TAS" is not under the table. With SRM_GAMMA_BASE
	(a folder) the pictures of the first film are kept there, or compared byte for byte with those kept by an earlier build."""
	t0, t1, fps = GAMMA_RANGE[0], GAMMA_RANGE[1], 60
	lines = ["srm_demos_test_segments"] + job("load") + job("load") + ["srm_demos_test_gamma " + GAMMA_TEST] + job("load") + ["srm_demos_test_gamma off"]
	result = play(h, c, "gamma", r, "fx_loads", [("load", t0, t1, "t_seq_small")], lines)
	found = films(result)
	checks.append(c.ran(h, result, "gamma " + r))
	jobs = found.get("load", [])
	count = jobs[0][2] if jobs else 0
	checks.append((len(jobs) == 3 and all(j[0] for j in jobs) and count > 60 and jobs[1][2] == jobs[2][2] == count,
		"gamma %s: the range three times, the last with the test gamma (%s)" % (r, [j[:3] for j in jobs])))
	films_of = (take_films(h, out, "gamma_" + r, found).get("load", []) + ["", "", ""])[:3]
	early, paths = films_of[0], films_of[1:]
	table = {}
	for line in result.log_lines:
		match = GAMMA_TABLE.search(line)
		if match:
			table.setdefault(match.group(1), bytes.fromhex(match.group(2)))
	said = any("test gamma %s in place of the recorded one" % GAMMA_TEST in line for line in result.log_lines)
	checks.append((len(table) == 3 and said, "gamma %s: the job took the test gamma and logged its table (%s)" % (r, "".join(sorted(table)))))
	# Picture n shows the demo time d0 + (n - 1) / fps; the level segment keeps the distance of file time and demo time.
	level = next(((int(m.group(2)), int(m.group(4))) for m in map(SEGMENT.search, result.log_lines) if m and m.group(1) == "2" and
		t0 < int(m.group(4)) < t1), None)
	first = int(math.ceil((level[1] - t0) * fps / 1000.0)) + 1 if level else 0
	h.note("gamma %s: the level segment of the Garbage begins at %s ms (demo time, file time); picture %d is its first" % (r, level, first))
	bound = GAMMA_EQUAL_R1 if r == "r1" else GAMMA_EQUAL_R2
	shares, worst, bad = [], (2.0, 0, 0), []
	base = os.environ.get("SRM_GAMMA_BASE", "")
	same = kept = 0
	other = []
	for n in range(1, count + 1):
		neutral, gamma = tga_body("%s_%06d.tga" % (paths[0], n)), tga_body("%s_%06d.tga" % (paths[1], n))
		if base:
			kept_file, film = os.path.join(base, "neutral_%s_%06d.tga" % (r, n)), "%s_%06d.tga" % (early, n)
			if os.path.isfile(kept_file):
				a, b = tga_body(kept_file), tga_body(film)
				if a == b:
					same += 1
				else:
					other.append((n, sum(x == y for x, y in zip(a, b)) / float(len(a)) if a and b and len(a) == len(b) else 0.0))
				kept += 1
			elif os.path.isfile(film):
				os.makedirs(base, exist_ok=True)
				shutil.copyfile(film, kept_file)
		if neutral is None or gamma is None or len(table) != 3 or len(neutral) != len(gamma):
			shares.append(0.0)
			bad.append(n)
			continue
		want = bytearray(neutral)
		for i, channel in enumerate("bgr"):
			want[i::3] = neutral[i::3].translate(table[channel])
		if want == gamma:
			share, far = 1.0, 0
		else:
			equal = far = 0
			for a, b in zip(want, gamma):
				if a == b:
					equal += 1
				elif abs(a - b) > far:
					far = abs(a - b)
			share = equal / float(len(want))
		shares.append(share)
		worst = min(worst, (share, n, far))
		if share < bound:
			bad.append(n)
	runs = []
	for n in bad:
		if runs and runs[-1][1] == n - 1:
			runs[-1][1] = n
		else:
			runs.append([n, n])
	h.note("gamma %s: share of equal channels of every 10th picture: %s" % (r, ", ".join("%d %.4f" % (n, s) for n, s in enumerate(shares, 1) if n % 10 == 1)))
	if bad:
		h.note("gamma %s: pictures below the bound: %s" % (r, ", ".join("%d %.4f" % (n, shares[n - 1]) for n in bad)))
	checks.append((count > 0 and not bad, "gamma %s: every picture of %d is the table over the neutral one (%.1f %% of the channels or more equal); worst: "
		"picture %d, %.4f %%, largest difference %d; failing: %s" % (r, count, 100 * bound, worst[1], 100 * worst[0], worst[2],
		", ".join("%d to %d" % tuple(x) for x in runs) or "none")))
	if base and kept:
		# The world of a game is not always the same to the bit as that of another game (particles): a picture that differs
		# has to be equal in the share of the bound.
		checks.append((kept == count and all(s >= bound for _, s in other), "gamma %s: the first neutral film and the one kept in %s: %d of %d "
			"pictures equal byte for byte; others (share of equal channels): %s" % (r, base, same, kept, ", ".join("%d %.6f" % x for x in other) or "none")))
	numbers = range(1, first)		# the loading screens of the neutral film, the bar of the end of the load is full
	glow = dict((n, bar_glow(h, "%s_%06d.tga" % (paths[0], n))) for n in numbers)
	h.note("gamma %s: bar glow (lit pixels, longest run of lit columns, lit columns of their span) of every 10th loading picture: %s" % (r, ", ".join(
		"%d: %d, %d, %d/%d" % ((n,) + glow[n][:4]) for n in numbers if glow[n] and n % 10 == 1)))
	bar_checks(checks, "gamma " + r, glow, numbers)
	for n in GAMMA_SHOWN:
		if 1 <= n <= count:
			for i, label in enumerate(("neutral", "gamma")):
				small(h, "%s_%06d.tga" % (paths[i], n), "%s_%s_%06d.png" % (paths[i], label, n), 2)
	for path in films_of:
		for n in range(1, count + 1):
			if path and os.path.isfile("%s_%06d.tga" % (path, n)):
				os.remove("%s_%06d.tga" % (path, n))


def run_edge(h, c, checks, r, out):
	# fx_loads: level to 21650 ms, menu to 22066, loading screen to 26212; a menu and the first loading screen at 0. Before the
	# Bar (26212 ms) file time and demo time are equal.
	renders, presets = os.path.join(h.APPDATA, "demos", "renders"), os.path.join(c.demos_dir(h), "render_presets.ltx")
	ranges = [("free", 10000, 10500, "t_small", "free"), ("menu", 21700, 22700, "t_small"), ("loading", 22500, 23500, "t_small"),
		("start", 0, 1000, "t_small"), ("tga", 22500, 22600, "t_seq"), ("nothere", 10000, 10100, "t_none"), ("mark", 10000, 10100, "t_4k")]

	gone = []

	def cut():
		for file in os.listdir(renders):
			if "_tga_" in file and not file.endswith("_000003.tga"):
				os.remove(os.path.join(renders, file))
				gone.append(file)

	def spoil():
		with open(presets, "w", newline="\n") as f:
			f.write(preset_file().replace("width 1280", "width wide", 1))
	lines = sum([job(name) for name in ("free", "menu", "loading", "start", "tga")], []) + ["@log sequence loses pictures", "@flush", "@wait_ms 4000"] + job("tga") + \
		job("nothere") + job("mark") + ["@log part none", "srm_demos_render p31 menu", "srm_demos_render cancel", "@wait render -", "@wait_frames 5",
		"@log presets go bad", "@flush", "@wait_ms 4000", "@log part bad", "srm_demos_render p31 free", "@wait_frames 3", "@log part end"]
	result = play(h, c, "edge", r, "fx_loads", ranges, lines, on_line={"sequence loses pictures": cut, "presets go bad": spoil})
	found = films(result)
	checks.append(c.ran(h, result, "edge " + r))
	log = [line for line in result.log_lines if "srm render:" in line]
	for name, count in (("free", 30), ("menu", 60), ("loading", 60), ("start", 60), ("tga", 6), ("nothere", 6), ("mark", 6)):
		one = found.get(name, [(False, "", 0)])[0]
		checks.append((one[0] and one[2] == count, "edge %s %s: %d pictures (%s)" % (r, name, count, one[:3])))
	names = [os.path.basename(one[4]) for one in found.get("tga", [])]
	checks.append((len(gone) == 6 and len(names) == 2 and "_001_" in names[0] and "_002_" in names[1], "edge %s: a sequence without its first picture keeps its number (%s)" % (r, names)))
	jobs = found.get("menu", [])
	checks.append((len(jobs) == 2 and jobs[1][0] and jobs[1][2] == 0 and jobs[1][4] == "no file", "edge %s: a job without a picture has no file (%s)" % (r, jobs[1:])))
	checks.append((any("no free camera" in line for line in log), "edge %s: the view free is told" % r))
	checks.append((any("no preset 't_none': '1080p60' is used" in line for line in log), "edge %s: a preset that is not there is told" % r))
	bad = [line for line in c.section(result.log_lines, "part bad") if "srm render:" in line]
	checks.append((len(bad) == 1 and "refused" in bad[0] and re.search(r"render_presets.ltx, line \d+: this line is wrong", bad[0]) is not None,
		"edge %s: a wrong preset file is refused in one line (%s)" % (r, bad)))
	paths = take_films(h, out, "edge_" + r, found)
	for name, size, count in (("menu", "1280x720", 60), ("loading", "1280x720", 60), ("start", "1280x720", 60), ("mark", "3840x2160", 6)):
		check_video(h, checks, "edge %s %s" % (r, name), paths.get(name, [""])[0], size, count, 60, 1, 48000, (0, count - 1), 1 if name == "mark" else 2)
	for file in os.listdir(out):
		if file.endswith(".tga"):
			os.remove(os.path.join(out, file))


def run_sound(h, c, checks, r, out):
	b, demos = BAR[0], c.demos_dir(h)
	copy = os.path.join(demos, "fx_sound.srdm")
	t_us = sounding(os.path.join(demos, "fx_bar.srdm"), copy, b + 13000, "weapons\\t_beretta_shot", 283)
	first = t_us // 1000 - 500
	# A film mixes with the present volumes, and the harness runs with both at 0.
	volumes = ["snd_volume_eff 1", "snd_volume_music 1"]
	result = play(h, c, "sound", r, "fx_sound", [("shot", first, first + 1500, "t_small"), ("exact", first, first + 1500, "t_wav")], volumes + job("shot") + job("exact"))
	os.remove(copy)
	found = films(result)
	checks.append(c.ran(h, result, "sound " + r))
	paths = take_films(h, out, "mp4_" + r, found)
	_, sound = check_video(h, checks, "sound %s" % r, paths.get("shot", [""])[0], "1280x720", 90, 60, 1, 48000)
	# The WAV file has the mixer's own samples: the voice begins at the sample of its record (the first 283 ms of the file are
	# silent and are left out). AAC is not exact, so the mp4 is held against the WAV at the same level.
	exact, samples = paths.get("exact", [""])[0] + ".wav", ()
	if os.path.isfile(exact):
		with open(exact, "rb") as f:
			samples = struct.unpack("<%dh" % ((os.path.getsize(exact) - 44) // 2), f.read()[44:])
	begin = next((i // 2 for i, v in enumerate(samples) if v), -1)
	loud = next((i // 2 for i, v in enumerate(samples) if abs(v) > 256), -1)
	want = (t_us - first * 1000) * 48 // 1000
	checks.append((len(samples) == 2 * 72000 and 0 <= begin - want < 48, "sound %s: the voice begins at sample %d, its record stands at %d" % (r, begin, want)))
	checks.append((bool(sound) and loud > 0 and abs(sound[4] - loud) <= 48, "sound %s: the shot is loud from sample %d on in the mp4, %d in the WAV" %
		(r, sound[4] if sound else -1, loud)))

	# fx_loads has no sound device. Put a live voice in the new epoch, before the first level camera and before
	# precache ends (16619.572 ms). The WAV must contain no trace of it until the level is ready, even on a seek.
	sounding(os.path.join(demos, "fx_loads.srdm"), copy, 13781, "alexmx\\helicopter", 0, loop=True)
	try:
		result = play(h, c, "sound_load", r, "fx_sound", [("reload", 16500, 16750, "t_wav")], volumes + job("reload"))
	finally:
		os.remove(copy)
	checks.append(c.ran(h, result, "sound reload " + r))
	wav = take_films(h, out, "reload_" + r, films(result)).get("reload", [""])[0] + ".wav"
	pcm = b""
	if os.path.isfile(wav):
		with open(wav, "rb") as f:
			pcm = f.read()[44:]
	ready = (119572 * 48 + 999) // 1000
	first = next((i // 4 for i, v in enumerate(pcm) if v), -1)
	checks.append((len(pcm) == 12000 * 4 and ready <= first < ready + 48,
		"sound %s: quickload silent until sample %d, loop audible from sample %d" % (r, ready, first)))


def run_blur(h, c, checks, r, out):
	ranges, shots, want = [], "", {}
	for i, (pixels, preset, count) in enumerate(((37, "t_blur180", 16), (147, "t_blur180", 19), (37, "t_blur360", 16), (147, "t_blur360", 37))):
		t = 30000 + i * 1000
		name = "turn%d_%s" % (pixels, preset[-3:])
		ranges.append((name, t, t + 100, preset))
		shots += turn(name, t, t + 500, pixels)
		want[name] = str(count)
	lines = []
	for name in want:
		lines += job(name) + job(name)
	result = play(h, c, "blur", r, "fx_cordon", ranges, lines, shots)
	found = films(result)
	checks.append(c.ran(h, result, "blur " + r))
	paths = take_films(h, out, "blur_" + r, found)
	for name, count in want.items():
		jobs = found.get(name, [])
		checks.append((len(jobs) == 2 and all(j[0] and j[2] == 6 and j[3][0] == j[3][1] == count for j in jobs) and jobs[0][3] == jobs[1][3],
			"blur %s: %s: %s sub-frames in each picture, twice (%s)" % (r, name, count, [j[1:4] for j in jobs])))
		if jobs:
			check_video(h, checks, "blur %s %s" % (r, name), paths[name][0], "3840x2160", 6, 60, 1, 48000, (3,))


def run_4k(h, c, checks, r, out):
	result = play(h, c, "4k", r, "fx_cordon", [("big", 30000, 32000, "t_4k")], job("big"))
	found = films(result)
	checks.append(c.ran(h, result, "4k " + r))
	one = found.get("big", [(False, "", 0)])[0]
	checks.append((one[0] and one[2] == 120, "4k %s: done (%s)" % (r, one[:4])))
	inside = [line for line in result.log_lines if "srm render: inside:" in line]
	checks.append((len(inside) == 1, "4k %s: memory: %s" % (r, inside)))
	path = take_films(h, out, "4k_" + r, found).get("big", [""])[0]
	check_video(h, checks, "4k " + r, path, "3840x2160", 120, 60, 1, 48000, (0, 60, 119), 3)


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	demos, given = c.demos_dir(h), os.environ.get("SRM_FIXTURES", "")
	os.makedirs(demos, exist_ok=True)
	for name in ("fx_bar.srdm", "fx_loads.srdm", "fx_cordon.srdm"):
		if given:
			shutil.copyfile(os.path.join(given, name), os.path.join(demos, name))
		if not os.path.isfile(os.path.join(demos, name)):
			return [(False, "no fixture %s: run srm_demo_fixture first or set SRM_FIXTURES" % name)]
	out = os.path.join(h.OUT_DIR, NAME)
	shutil.rmtree(out, ignore_errors=True)
	os.makedirs(out)
	shutil.rmtree(os.path.join(demos, "renders"), ignore_errors=True)
	renderers = [r.replace("renderer_", "") for r in os.environ.get("TAS_RENDERERS", "r1,r2").split(",")]
	cases = os.environ.get("SRM_CASES", "seq,mp4,switch,changer,gamma,edge,sound,blur,4k").split(",")
	helper = h.scenario_helper("srm_test_enc").Helper(h)
	helper.install()
	checks = []
	try:
		for r in renderers:
			for name, case in (("seq", run_seq), ("mp4", run_mp4), ("switch", run_switch), ("changer", run_changer), ("gamma", run_gamma), ("edge", run_edge),
					("sound", run_sound), ("blur", run_blur), ("4k", run_4k)):
				if name in cases and (r == "r2" or name in ("seq", "gamma")):
					case(h, c, checks, r, out)
	finally:
		helper.remove()
		shutil.rmtree(os.path.join(demos, "renders"), ignore_errors=True)
		for file in (os.path.join(demos, "projects", "p31.srproj"), os.path.join(demos, "render_presets.ltx")):
			if os.path.isfile(file):
				os.remove(file)
	return checks
