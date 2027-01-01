"""Motion blur, colour and the encoder process of the srm demo render job on the live game (design 2026-12-14-srm-demos, I.4 to
I.8a; package P30b).

One game each on R1 and R2, in the 1280x720 window, with "srm_demos_test_vbb <w> <h> <subframes> <frames> [words]"
(start flag -srm_test; SrmVbbTest.cpp lists the words). The pictures of a job are added up, converted to NV12 on the card, read
back and go to srm_encode.exe, which runs beside the game.

 - without srm_encode.exe a job is refused with that reason; the file is put beside XR_3DA.exe while the game runs and
   deleted at the end (binaries/Release/srm_encode.exe, built by xr_3da/srm_encode/build.bat; never a file of the game
   copy: this scenario does not start when the copy holds one);
 - 16 sub-frames of the moving game: the picture is the mean that the processor computes from the same sub-frames, in FP32 to
   one code of rounding, in FP16 to one code; the NV12 bytes are those of BgraToNv12, also with a gamma table;
 - the paused game: 16 sub-frames give the picture of one within a code (3840x2160, 60 frames), but for the few channels that
   still move in a paused game; a picture of the mp4 is the TGA picture of the same view;
 - 300 frames 1920x1080 go into an mp4 beside the running engine: 300 pictures in exact steps, most of them new;
 - the helper is killed, and in another job suspended: the game says so (at once, after 10 s) and goes on, the next job works;
 - the game quits inside a job: it ends as always and the helper with it;
 - times per output frame and the memory of the helper are printed.
P30B_R=r1 or r2 plays one renderer. Pictures stay, reduced, in intermediate/tas_tests/srm_test_enc/; videos and TGA files are deleted.
"""
import ctypes
import glob
import hashlib
import os
import re
import shutil
import subprocess
import threading
import time
from ctypes import wintypes

NAME = "srm_test_enc"

TEST = """@timeout 900
@wait_menu
start server(tas_test_srm/single/alife/load) client(localhost)
@wait_level
@wait_ms 2000
timer_reset
@wait_frames 5
@log part missing
srm_demos_test_vbb 1280 720 1 5 enc
@wait_frames 5
@log helper comes
@flush
@wait_ms 2500
@log part moving
srm_demos_test_vbb 1920 1080 16 11 check enc
@wait_frames 245
@log part moving16
srm_demos_test_vbb 1920 1080 16 11 check fp16 enc
@wait_frames 245
@log part gamma
rs_c_gamma 1.2
rs_c_brightness 1.1
srm_demos_test_vbb 1280 720 4 2 check enc
@wait_frames 75
rs_c_gamma 1
rs_c_brightness 1
@log part still
srm_demos_test_vbb 1920 1080 16 2 check still
@wait_frames 100
@log part still_video
srm_demos_test_vbb 1920 1080 1 30 check still enc
@wait_frames 100
@log part big
srm_demos_test_vbb 3840 2160 16 60 check still enc
@wait_frames 1030
@log part film
srm_demos_test_vbb 1920 1080 1 300 enc
@wait_frames 370
@log part blur
srm_demos_test_vbb 1920 1080 16 60 enc
@wait_frames 1030
@log part blur16
srm_demos_test_vbb 1920 1080 16 60 enc fp16
@wait_frames 1030
@log part killed
srm_demos_test_vbb 1920 1080 1 900 enc
@wait_frames 150
@log helper dies
@flush
@wait_frames 900
@log part stuck
srm_demos_test_vbb 1920 1080 1 900 enc
@wait_frames 150
@log helper sleeps
@flush
@wait_frames 900
@log part after
srm_demos_test_vbb 1280 720 2 10 enc
@wait_frames 90
tas_editor_ui screenshot enc_RR_after
@wait_frames 3
@log part quit
srm_demos_test_vbb 1280 720 2 2000 enc
@wait_frames 120
@flush
quit
"""

DONE = re.compile(r"srm_demos_test_vbb: (done|stopped[^,]*(?:, [^,]*)?), (\d+x\d+), written (\d+) of (\d+), order errors (\d+), swap back (\d+) us; "
	r"mean of a rendered frame (\d+) us without the files, lock (\d+) us per file, file (\d+) us")
COST = re.compile(r"per output frame: passes (\d+) us on the processor, (\d+) us with the card waited for \((\d+) looks\), read-back queued in (\d+) us, hand-over to the encoder (\d+) us")
CHECK = re.compile(r"check, ([^:]+): equal (\d+), one code off (\d+), more (\d+), worst (\d+)")
CLOSED = re.compile(r"(srm_vbb_\S+\.mp4) is closed, (\d+) pictures, (\d+) KiB, in (\d+) ms")
STOPPED = re.compile(r"the encoder stopped after (\d+) ms: (.*)")
VIDEO = re.compile(r"video (\d+x\d+), (\d+) pictures, first at (-?\d+), steps (\d+) to (\d+), duration (\d+), (\d+) equal")


class Helper:
	"""The srm_encode.exe of this game copy: the file, and the process that a job started from it. A file that the copy
	holds already is used as it is and stays; only one that install() put there is removed. A note in the output folder
	says so too, for a run that was killed before its remove()."""

	def __init__(self, h):
		self.h = h
		self.path = os.path.join(h.GAME_ROOT, "bin", "srm_encode.exe")
		self.peak = {}
		self.part = ""
		self.stop = False
		self.own = False
		self.note = os.path.join(h.OUT_DIR, "srm_test_enc.installed")
		self.kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
		self.psapi = ctypes.WinDLL("psapi")
		self.kernel32.OpenProcess.restype = wintypes.HANDLE
		self.kernel32.QueryFullProcessImageNameW.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD)]
		for function in (self.kernel32.CloseHandle, self.kernel32.TerminateProcess):
			function.argtypes = [wintypes.HANDLE] if function is self.kernel32.CloseHandle else [wintypes.HANDLE, wintypes.UINT]

	def find(self, access):
		"""A handle of the process, or None."""
		ids, size = (wintypes.DWORD * 4096)(), wintypes.DWORD()
		self.psapi.EnumProcesses(ids, ctypes.sizeof(ids), ctypes.byref(size))
		for pid in ids[:size.value // 4]:
			process = self.kernel32.OpenProcess(0x1000 | access, False, pid)
			if process:
				name, length = ctypes.create_unicode_buffer(1024), wintypes.DWORD(1024)
				self.kernel32.QueryFullProcessImageNameW(process, 0, name, ctypes.byref(length))
				if os.path.normcase(name.value) == os.path.normcase(os.path.abspath(self.path)):
					return process
				self.kernel32.CloseHandle(process)
		return None

	def left_behind(self):
		"""Whether the file is one that an earlier run installed and did not remove: the note names this copy, and the file
		is still that one, or the built one that deploy_binaries has renewed it with."""
		if not os.path.isfile(self.note) or not os.path.isfile(self.path):
			return False

		def digest(path):
			with open(path, "rb") as f:
				return hashlib.sha256(f.read()).hexdigest()
		with open(self.note, encoding="utf-8") as f:
			noted = f.read().split("\n")
		built = os.path.join(self.h.BUILT_DIR, "srm_encode.exe")
		return noted[0] == self.path and digest(self.path) in noted[1:2] + ([digest(built)] if os.path.isfile(built) else [])

	def install(self):
		if os.path.exists(self.path):
			self.own = self.own or self.left_behind()
			if not self.own:
				self.h.note("%s is there already: it is used and stays" % self.path)
			return
		self.own = True
		shutil.copyfile(os.path.join(self.h.BUILT_DIR, "srm_encode.exe"), self.path)
		os.makedirs(self.h.OUT_DIR, exist_ok=True)
		with open(self.path, "rb") as f, open(self.note, "w", encoding="utf-8") as note:
			note.write("%s\n%s" % (self.path, hashlib.sha256(f.read()).hexdigest()))
		self.h.note("srm_encode.exe copied beside the game")

	def remove(self):
		if not self.own:
			return
		# The note goes first: without it a file is never taken for one of ours.
		if os.path.isfile(self.note):
			os.remove(self.note)
		for _ in range(20):
			if not os.path.exists(self.path):
				return
			try:
				os.remove(self.path)
			except OSError:
				time.sleep(0.25)
		raise RuntimeError("cannot delete %s" % self.path)

	def end(self, kill):
		process = self.find(0x1 if kill else 0x800)
		if not process:
			self.h.note("no process of the helper found")
			return
		if kill:
			self.kernel32.TerminateProcess(process, 9)
		else:
			ctypes.WinDLL("ntdll").NtSuspendProcess(wintypes.HANDLE(process))
		self.kernel32.CloseHandle(process)
		self.h.note("the helper was %s" % ("killed" if kill else "suspended"))

	def watch(self):
		"""The largest private memory of the helper, MiB, by picture size (a process for every job)."""

		class Counters(ctypes.Structure):
			_fields_ = [("cb", wintypes.DWORD), ("faults", wintypes.DWORD)] + [(n, ctypes.c_size_t) for n in ("peak_set", "set", "a", "b", "c", "d", "pagefile", "peak")]
		while not self.stop:
			process = self.find(0x10)
			if process:
				counters = Counters(ctypes.sizeof(Counters))
				while not self.stop and self.psapi.GetProcessMemoryInfo(wintypes.HANDLE(process), ctypes.byref(counters), ctypes.sizeof(counters)):
					code = wintypes.DWORD()
					self.kernel32.GetExitCodeProcess(wintypes.HANDLE(process), ctypes.byref(code))
					if code.value != 259:
						break
					self.peak[process] = max(self.peak.get(process, 0), counters.peak >> 20)
					time.sleep(0.1)
				self.kernel32.CloseHandle(process)
				self.all = getattr(self, "all", []) + [self.peak.pop(process, 0)]
			time.sleep(0.1)


def probe(h, path, picture=None, tga=None):
	exe = os.path.join(h.REPO, "intermediate", "srm_tests_bin", "srm_mp4_probe", "srm_mp4_probe.exe")
	done = subprocess.run([exe, path] + ([str(picture), tga] if tga else []), capture_output=True, text=True, timeout=300)
	h.note("%s: %s" % (os.path.basename(path), done.stdout.strip()))
	m = VIDEO.search(done.stdout)
	return m.groups() if m and done.returncode == 0 else None


def reduced(image, n):
	rows = []
	for row in image["rows"][::n]:
		out = bytearray(len(row[0::3 * n]) * 3)
		for c in range(3):
			out[c::3] = row[c::3 * n]
		rows.append(bytes(out))
	return {"width": len(rows[0]) // 3, "height": len(rows), "rows": rows}


def mean_difference(a, b):
	total = sum(abs(x - y) for p, q in zip(a["rows"], b["rows"]) for x, y in zip(p, q))
	return total / float(a["width"] * a["height"] * 3)


def whole(text, size, frames):
	m = DONE.search(text)
	return bool(m) and m.group(1) == "done" and m.group(2) == size and m.group(3) == m.group(4) == str(frames) and m.group(5) == "0"


def looks(text):
	return {m.group(1): [int(v) for v in m.groups()[1:]] for m in CHECK.finditer(text)}


def run_one(h, checks, r, out):
	renders = os.path.join(h.APPDATA, "demos", "renders")
	helper = Helper(h)
	if os.path.exists(helper.path):
		if not helper.left_behind():
			raise FileExistsError("%s is there already: this scenario needs a copy without it" % helper.path)
		# Left by a killed run: away with it, since the first part needs a copy without it.
		helper.own = True
		helper.remove()
	h.prepare_appdata()
	h.install_test(NAME, TEST.replace("RR", r))
	h.write_config({"renderer": "renderer_" + r, "tas_replayer": "0", "tas_lockstep": "0", "tas_replayer_level_scripts": "0",
		"tas_strafebot": "0", "srm_demos_autorecord": "0", "srm_timer": "on", "r2_sun": "on", "r2_tonemap": "on", "rs_stats": "off",
		"rs_vis_distance": "1", "texture_lod": "0", "rs_c_gamma": "1", "rs_c_brightness": "1", "rs_c_contrast": "1"}, NAME)
	h.EXTRA_FLAGS[:] = ["-srm_test"]
	watcher = threading.Thread(target=helper.watch, daemon=True)
	watcher.start()
	try:
		result = h.run_game(timeout_s=1000, on_line={"helper comes": helper.install, "helper dies": lambda: helper.end(True), "helper sleeps": lambda: helper.end(False)})
	finally:
		helper.stop = True
		watcher.join()
		last = helper.find(0x1)
		if last:
			helper.end(True)
		helper.remove()
	# The jobs of 1920x1080 whose helper was killed or suspended leave theirs, as they should (I.10).
	checks.append((not last and "started, 1280x720, 2 sub-frames, 2000 frames" in result.log_text and not glob.glob(os.path.join(renders, "srm_vbb_1280x720_*.part.mp4")),
		"%s: the helper ends with a game that quits inside a job, and its unfinished file is gone" % r))
	problem = h.run_problem(result)
	checks.append((not problem, "%s: run without problem%s" % (r, ": " + problem if problem else "")))
	for line in result.log_lines:
		if "srm_demos" in line or " part " in line[:40]:
			h.note("%s log: %s" % (r, line[:330]))
	parts = dict(re.findall(r"part (\w+)\n(.*?)(?=[^\n]*part \w+\n|\Z)", "\n".join(result.log_lines), re.S))
	h.note("%s: private memory of the helper, job by job: %s MiB" % (r, getattr(helper, "all", [])))

	checks.append(("refused: the encoder: srm_encode.exe is missing" in parts.get("missing", ""), "%s: without the helper a job is refused" % r))

	for part, size, frames, one in (("moving", "1920x1080", 11, 0.02), ("moving16", "1920x1080", 11, 1.0), ("gamma", "1280x720", 2, 0.02)):
		text = parts.get(part, "")
		seen = looks(text)
		checks.append((whole(text, size, frames), "%s %s: %d frames of %s in order" % (r, part, frames, size)))
		s = seen.get("sum on the processor", [0, 0, 1, 0])
		# With a gamma table one code before it may be two behind it.
		checks.append((s[0] > 0 and (s[2] == 0 or part == "gamma" and s[3] <= 2) and s[1] + s[2] <= one * sum(s[:3]),
			"%s %s: the picture is the mean of its sub-frames (equal, one off, more, worst: %s)" % (r, part, s)))
		for plane in ("NV12 luma", "NV12 chroma"):
			s = seen.get(plane, [0, 0, 1, 0])
			checks.append((s[0] > 0 and s[2] == 0 and s[1] <= 0.001 * s[0], "%s %s: %s as on the processor (%s)" % (r, part, plane, s)))
	checks.append(("sub-frames: FP32" in parts.get("moving", "") and "sub-frames: FP16" in parts.get("moving16", ""), "%s: FP32 and FP16 were used" % r))
	s = looks(parts.get("moving", "")).get("last sub-frame alone", [0, 0, 0, 0])
	checks.append((s[2] > 0, "%s moving: the picture is not the last sub-frame (%s)" % (r, s)))

	for part, size, frames in (("still", "1920x1080", 2), ("still_video", "1920x1080", 30), ("big", "3840x2160", 60)):
		text = parts.get(part, "")
		s = looks(text).get("last sub-frame alone", [0, 0, 1, 0])
		checks.append((whole(text, size, frames), "%s %s: %d frames of %s in order" % (r, part, frames, size)))
		# The sum has to be exact. The view is not quite still: exposure, particles and skeleton blends go on in a paused game.
		exact = looks(text).get("sum on the processor", [0, 0, 1, 0])
		checks.append((exact[0] > 0 and exact[1] + exact[2] == 0, "%s %s: the picture is the mean of its sub-frames (%s)" % (r, part, exact)))
		checks.append((s[0] > 0 and s[2] <= 1e-5 * sum(s[:3]), "%s %s: a still view comes out as without blur, but for 10 channels in a million (%s)" % (r, part, s)))

	videos = {}
	for part, text in parts.items():
		m = CLOSED.search(text)
		if m:
			videos[part] = (os.path.join(renders, m.group(1)), int(m.group(2)))
	tga = os.path.join(out, "%s_video.tga" % r)
	for part, size, frames, picture in (("still_video", "1920x1080", 30, 20), ("big", "3840x2160", 60, None), ("film", "1920x1080", 300, 150),
			("blur", "1920x1080", 60, 30), ("after", "1280x720", 10, None)):
		v = probe(h, videos[part][0], picture, tga if picture is not None else None) if part in videos else None
		good = bool(v) and v[0] == size and int(v[1]) == frames == videos[part][1] and v[2] == "0"
		# 60 pictures per second: steps of 166666.7, the file counts in 1 / 60000 s; the duration to the picture's end.
		good = good and 166000 <= int(v[3]) <= int(v[4]) <= 167400 and abs(int(v[5]) - frames * 10000000 // 60) <= 2000
		checks.append((good, "%s %s: the mp4 holds %d pictures of %s in exact steps (%s)" % (r, part, frames, size, v)))
		if part == "film":
			checks.append((bool(v) and int(v[6]) < 30, "%s film: the pictures move (%s equal to the one before)" % (r, v and v[6])))
		image = h.load_image(tga) if picture is not None and v else None
		if image:
			h.write_png(reduced(image, 2), os.path.join(out, "%s_%s.png" % (r, part)))
			os.remove(tga)
			if part == "still_video":
				paths = sorted(glob.glob(os.path.join(h.screenshots_dir(), "srm_vbb_1920x1080_*.tga")))
				d = mean_difference(reduced(image, 3), reduced(h.load_image(paths[-1]), 3)) if paths else 255.0
				checks.append((d < 3, "%s: a picture of the mp4 is the TGA picture of the view (mean difference %.2f of 255)" % (r, d)))

	for part, limit, words in (("killed", 1000, "ended by itself"), ("stuck", 11000, "does not answer")):
		text = parts.get(part, "")
		m = STOPPED.search(text)
		d = DONE.search(text)
		checks.append((bool(m) and int(m.group(1)) <= limit and words in m.group(2), "%s %s: the game says so (%s)" % (r, part, m and m.groups())))
		checks.append((bool(d) and d.group(1) == "stopped, an error", "%s %s: the job ends (%s)" % (r, part, d and d.group(1))))
	checks.append((whole(parts.get("after", ""), "1280x720", 10), "%s: the next job is whole" % r))
	image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_enc_%s_after.tga" % r))
	checks.append((bool(image) and image["width"] == 1280, "%s: the window's picture afterwards" % r))
	if image:
		h.write_png(image, os.path.join(out, "%s_window_after.png" % r))

	for part in ("film", "blur", "blur16", "big"):
		c, d = COST.search(parts.get(part, "")), DONE.search(parts.get(part, ""))
		if c and d:
			# Passes with the card waited for, read-back (queue and lock), hand-over: L.3.
			total = (int(c.group(2)) + int(c.group(4)) + int(d.group(8)) + int(c.group(5))) / 1000.0
			h.note("%s %s: passes %s us (processor) %s us (card waited for), read-back %s us (queue) %s us (lock), hand-over %s us, rendered frame %s us" % (r, part, c.group(1), c.group(2), c.group(4), d.group(8), c.group(5), d.group(7)))
			if part == "film":
				checks.append((total <= 5.0, "%s: the job costs %.2f ms per 1080p frame beside the engine's render (limit 5)" % (r, total)))
	for pattern in ("srm_vbb_*.tga", "srm_preview_*.tga"):
		for p in glob.glob(os.path.join(h.screenshots_dir(), pattern)):
			os.remove(p)
	for p in glob.glob(os.path.join(renders, "srm_vbb_*.mp4")):
		os.remove(p)


def run(h, options):
	checks = []
	out = os.path.join(h.OUT_DIR, NAME)
	os.makedirs(out, exist_ok=True)
	build = subprocess.run(["cmd", "/c", "xr_3da\\tests\\build_srm_test.bat srm_mp4_probe ../srm_demo/dev/SrmColour.cpp ../srm_demo/dev/SrmTga.cpp /O2"],
		cwd=h.REPO, capture_output=True, text=True)
	if build.returncode or not os.path.isfile(os.path.join(h.BUILT_DIR, "srm_encode.exe")):
		return [(False, "srm_mp4_probe and srm_encode.exe are built (%s)" % build.stdout[-300:])]
	h.install_saves({"tas_test_srm": "tas_srm_escape"})
	for r in os.environ.get("P30B_R", "r1 r2").split():
		run_one(h, checks, r, out)
	return checks
