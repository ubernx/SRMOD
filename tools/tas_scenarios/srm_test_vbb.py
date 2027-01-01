"""The virtual back buffer of the srm demo render job on the live game (design 2026-12-14-srm-demos, I.3, I.6; package P30a).

One game each on R1 and R2, in the 1280x720 window. "srm_demos_test_vbb <w> <h> <subframes> <frames>" (start flag
-srm_test) swaps the virtual pair in, renders 60 warm-up frames and then frames x subframes, writes the last sub-frame
of every output frame to screenshots/srm_vbb_<w>x<h>_<nnn>.tga and swaps back. The first pixel of a file holds the number
of its frame: the command compares it with what comes out of the read-back ring.

 - 3840x2160 and 1080x1920 with 20 frames: files of that size that show the scene; vid_restart is refused in the middle;
   a configuration saved in the middle still has the window's vid_mode; window, swap chain and user.ltx stay;
 - 20 swaps to 3840x2160 and back: device references, targets, video memory and address space are as before;
 - a size that no job may have, and a job over the open main menu, are refused and the game goes on;
 - the main menu opens inside a job and closes after it: no vid_restart follows;
 - a save loads inside a job and the job goes on;
 - 7680x4320: written, or refused for want of memory;
 - after all that vid_restart works, and so does a job after it; two jobs with 16 sub-frames, for the time of a frame
   (with few files the card has no pause in which it catches up); the game quits inside a job.
A second game on each renderer ("seams"):
 - the swap is made to fail for want of memory, at the pair and at the check of the targets: the job is refused with its
   reason, size, targets and device references are those of before, and the next job is written whole;
 - r__supersample 4 on R1 does not enlarge the targets of a job (its supersampling is in its size);
 - the client's text stands in the window beside and over the preview;
 - the window loses the focus inside a job (WM_ACTIVATE from outside, tas_run_inactive 0): the message was posted, it
   arrived while the job still had frames to render, and the game is not paused.
A third one ("level"): a save of another level loads inside a job, once at the window's aspect and once at another. The
 job ends and swaps back while the loading screen is still up and its pump draws at every opened file (srm_load_redraw):
 the renderer has no target at that moment (playtest w3-p30a-lanec-r2, F1). The game goes on and the next job is whole.
P30A_GAME=main, seams or level plays one of the three.
With P30A_ABORT=1 the game is expected to be a build without the refusal of vid_restart: the reset has to abort the job.

Pictures, reduced, stay in intermediate/tas_tests/srm_test_vbb/; the TGA files are deleted.
"""
import ctypes
import glob
import hashlib
import os
import re
from ctypes import wintypes

NAME = "srm_test_vbb"

TEST = """@timeout 600
@wait_menu
start server(tas_test_srm/single/alife/load) client(localhost)
@wait_level
@wait_ms 2000
timer_reset
@wait_frames 5
tas_editor_ui screenshot vbb_RR_before
@wait_frames 3
@log part 4k
srm_demos_test_vbb 3840 2160 1 20
@wait_frames 30
vid_restart
cfg_save tas_vbb_check
@wait_frames 70
@log part portrait
srm_demos_test_vbb 1080 1920 1 20
@wait_frames 100
@log part cycles
%s@log part refused
srm_demos_test_vbb 3842 2160 1 1
@wait_frames 5
main_menu on
@wait_frames 20
timer_reset
srm_demos_test_vbb 1280 720 1 1
@wait_frames 5
main_menu off
@wait_frames 10
timer_reset
@wait_frames 5
@log part menu
srm_demos_test_vbb 1280 720 4 10
@wait_frames 20
main_menu on
@wait_frames 120
main_menu off
@wait_frames 10
timer_reset
@wait_frames 5
@log part load
srm_demos_test_vbb 1920 1080 16 10
@wait_frames 30
load tas_test_srm
@wait_frames 3
@wait_level
@wait_frames 260
timer_reset
@wait_frames 5
@log part 8k
srm_demos_test_vbb 7680 4320 1 3
@wait_frames 75
@log part after
tas_editor_ui screenshot vbb_RR_after
@wait_frames 3
vid_restart
@wait_frames 40
srm_demos_test_vbb 640 480 1 2
@wait_frames 75
@log part time
srm_demos_test_vbb 3840 2160 16 8
@wait_frames 200
srm_demos_test_vbb 1920 1080 16 10
@wait_frames 230
@log part quit
srm_demos_test_vbb 2560 1440 1 1000
@wait_frames 70
@flush
quit
""" % ("srm_demos_test_vbb 3840 2160 1 0\n@wait_frames 6\n" * 20)

ABORT = """@timeout 300
@wait_menu
start server(tas_test_srm/single/alife/load) client(localhost)
@wait_level
@wait_ms 2000
timer_reset
@wait_frames 5
@log part abort
srm_demos_test_vbb 3840 2160 1 20
@wait_frames 70
vid_restart
@wait_frames 60
tas_editor_ui screenshot vbb_RR_abort
@wait_frames 3
@log part again
srm_demos_test_vbb 1080 1920 1 2
@wait_frames 80
@flush
quit
"""

# The wait before the second picture: after another aspect the camera manager needs some frames back to the window's.
# The sizes differ, so that the files of every job are told apart.
FAILS = (("fail_memory", "640x480", "refused: not enough memory: 0 MiB free"), ("fail_pair", "800x600", "refused: the card gives no target of 3840x2160"),
	("fail_check", "1024x768", "refused: the check of the render targets was made to fail"))

SEAMS = """@timeout 300
@wait_menu
start server(tas_test_srm/single/alife/load) client(localhost)
@wait_level
@wait_ms 2000
timer_reset
@wait_frames 5
tas_editor_ui screenshot vbb_RR_seams_before
@wait_frames 3
%s@log part failed_end
@wait_ms 1500
tas_editor_ui screenshot vbb_RR_seams_after
@wait_frames 3
@log part text
srm_demos_test_vbb 1080 1920 1 2
@wait_frames 75
@log part supersample
r__supersample 4
srm_demos_test_vbb 1920 1080 1 2
@wait_frames 75
r__supersample 1
srm_demos_test_vbb 640 480 1 0
@wait_frames 6
@log part focus
tas_run_inactive 0
srm_demos_test_vbb 1280 720 1 400
@wait_frames 80
@log focus goes
@flush
@wait_frames 400
tas_run_inactive 1
@log part seams_end
@flush
quit
""" % "".join("@log part %s\nsrm_demos_test_vbb 3840 2160 1 2 %s\n@wait_frames 5\nsrm_demos_test_vbb %s 1 2\n@wait_frames 75\n" % (f[0], f[0], f[1].replace("x", " ")) for f in FAILS)

# The pump draws at most every 5 ms in place of 33: a swap back on R1 is hardly longer than its usual interval.
LEVEL = """@timeout 300
@wait_menu
srm_load_redraw on
srm_load_redraw_interval_ms 5
start server(tas_test_srm/single/alife/load) client(localhost)
@wait_level
@wait_ms 2000
timer_reset
@wait_frames 5
@log part level_out
@flush
srm_demos_test_vbb 3840 2160 1 300
@wait_frames 80
load tas_test_srm2
@wait_frames 3
@wait_level
@wait_ms 1500
tas_editor_ui screenshot vbb_RR_level
@wait_frames 3
timer_reset
@wait_frames 5
@log part level_back
@flush
srm_demos_test_vbb 1080 1920 1 300
@wait_frames 80
load tas_test_srm
@wait_frames 3
@wait_level
@wait_ms 1500
timer_reset
@wait_frames 5
@log part level_end
srm_demos_test_vbb 1280 720 1 3
@wait_frames 80
@flush
quit
"""

FACTS = re.compile(r"srm_demos_test_vbb: (before|inside|after): free (\d+) MiB, largest block (\d+) MiB, video memory (\d+) MiB, "
	r"device references (\d+), targets (\d+), window (\d+x\d+), back buffer (\d+x\d+), device (\d+x\d+)")
DONE = re.compile(r"srm_demos_test_vbb: (done|stopped[^,]*(?:, [^,]*)?), (\d+)x(\d+), written (\d+) of (\d+), order errors (\d+), swap back (\d+) us; "
	r"mean of a rendered frame (\d+) us without the files, lock (\d+) us per file, file (\d+) us")


def reduced(image, n):
	"""Every n-th pixel of every n-th row."""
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


def spread(image):
	"""(darkest, brightest, number of different values) over a grid of the picture."""
	values = [v for row in image["rows"][::8] for v in row[::7]]
	return min(values), max(values), len(set(values))


def sha(path):
	with open(path, "rb") as f:
		return hashlib.sha256(f.read()).hexdigest()


def take_focus(h):
	"""Posts the message of a lost focus to the window of the game that runs from the harness's game copy, and to no other.
	Returns the number of windows that got it."""
	posted = []
	user32, kernel32 = ctypes.WinDLL("user32"), ctypes.WinDLL("kernel32")
	kernel32.OpenProcess.restype = wintypes.HANDLE
	kernel32.QueryFullProcessImageNameW.argtypes = [wintypes.HANDLE, wintypes.DWORD, wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD)]
	kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
	user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
	root = os.path.normcase(os.path.abspath(h.GAME_ROOT)) + os.sep

	def visit(hwnd, _):
		pid = wintypes.DWORD()
		user32.GetWindowThreadProcessId(wintypes.HWND(hwnd), ctypes.byref(pid))
		process = kernel32.OpenProcess(0x1000, False, pid.value) if user32.IsWindowVisible(wintypes.HWND(hwnd)) else None
		if process:
			name, size = ctypes.create_unicode_buffer(1024), wintypes.DWORD(1024)
			kernel32.QueryFullProcessImageNameW(process, 0, name, ctypes.byref(size))
			kernel32.CloseHandle(process)
			if os.path.normcase(name.value).startswith(root) and name.value.lower().endswith("xr_3da.exe"):
				if user32.PostMessageW(hwnd, 6, 0, 0):		# WM_ACTIVATE, WA_INACTIVE
					posted.append(hwnd)
		return True
	user32.EnumWindows(ctypes.WINFUNCTYPE(ctypes.c_bool, wintypes.HWND, wintypes.LPARAM)(visit), 0)
	h.note("WM_ACTIVATE (inactive) posted to %d windows of the game" % len(posted))
	return len(posted)


def play(h, checks, r, test, on_line=None):
	h.install_test(NAME, test.replace("RR", r))
	h.write_config({"renderer": "renderer_" + r, "tas_replayer": "0", "tas_lockstep": "0", "tas_replayer_level_scripts": "0",
		"tas_strafebot": "0", "srm_demos_autorecord": "0", "srm_timer": "on", "r2_sun": "on", "r2_tonemap": "on", "rs_stats": "off",
		"rs_vis_distance": "1", "texture_lod": "0",
		# A job puts gamma, brightness and contrast into its picture; the window's screenshot never has them.
		"rs_c_gamma": "1", "rs_c_brightness": "1", "rs_c_contrast": "1"}, NAME)
	h.EXTRA_FLAGS[:] = ["-srm_test"]
	result = h.run_game(timeout_s=700, on_line=on_line)
	problem = h.run_problem(result)
	checks.append((not problem, "%s: run without problem%s" % (r, ": " + problem if problem else "")))
	cycles = False
	for line in result.log_lines:
		if "] part " in line or " part " in line[:40]:
			cycles = line.rstrip().endswith("part cycles")
		if cycles:
			continue
		if "srm_demos" in line or "*** RESET" in line or "vid_restart:" in line:
			h.note("%s log: %s" % (r, line[:330]))
	return dict(re.findall(r"part (\w+)\n(.*?)(?=[^\n]*part \w+\n|\Z)", "\n".join(result.log_lines), re.S))


def whole(text, size, frames):
	m = DONE.search(text)
	return bool(m) and m.group(1) == "done" and "%sx%s" % m.group(2, 3) == size and m.group(4) == m.group(5) == str(frames) and m.group(6) == "0"


def files(h, checks, r, size, frames, reduce, out):
	"""Checks the files of a size, keeps the last one reduced, deletes them. Returns the first one reduced."""
	w, hi = [int(v) for v in size.split("x")]
	paths = sorted(glob.glob(os.path.join(h.screenshots_dir(), "srm_vbb_%s_*.tga" % size)))
	sizes = []
	for p in paths:
		with open(p, "rb") as f:
			head = f.read(18)
		sizes.append((head[12] | head[13] << 8, head[14] | head[15] << 8, os.path.getsize(p)))
	checks.append((sizes == [(w, hi, w * hi * 3 + 18)] * frames, "%s: %d files of %s (%d found)" % (r, frames, size, len(paths))))
	small = []
	for p in (paths[0], paths[-1]) if paths else ():
		small.append(reduced(h.load_image(p), reduce))
	if small:
		h.write_png(small[-1], os.path.join(out, "%s_%s.png" % (r, size)))
		low, high, many = spread(small[-1])
		checks.append((high - low > 60 and many > 40, "%s %s: the picture is not uniform (%d to %d, %d values)" % (r, size, low, high, many)))
	for p in paths:
		os.remove(p)
	return small[0] if small else None


def run_one(h, checks, r, out):
	user = os.path.join(h.APPDATA, "user.ltx")
	saved = os.path.join(h.APPDATA, "tas_vbb_check.ltx")
	h.prepare_appdata()
	user_before = sha(user)
	parts = play(h, checks, r, TEST)
	text = "\n".join(parts.values())
	facts = [m.groups() for m in FACTS.finditer(text)]
	by_part = {k: [m.groups() for m in FACTS.finditer(v)] for k, v in parts.items()}

	checks.append((whole(parts.get("4k", ""), "3840x2160", 20), "%s: 3840x2160, 20 frames in order" % r))
	checks.append((whole(parts.get("portrait", ""), "1080x1920", 20), "%s: 1080x1920, 20 frames in order" % r))
	checks.append(("vid_restart: refused" in parts.get("4k", "") and "*** RESET" not in parts.get("4k", ""), "%s: vid_restart is refused while the pair is in" % r))
	checks.append((bool(facts) and all(f[6] == "1280x720" and f[7] == "1280x720" for f in facts), "%s: window and swap chain stay 1280x720 (%d looks)" % (r, len(facts))))
	checks.append((bool(facts) and all(f[8] == "1280x720" for f in facts if f[0] != "inside") and
		[f[8] for f in by_part.get("4k", []) + by_part.get("portrait", []) if f[0] == "inside"] == ["3840x2160", "1080x1920"],
		"%s: the device has the size of the job inside it only" % r))
	modes = re.findall(r"^vid_mode (\S+)", open(saved, encoding="latin-1").read(), re.M) if os.path.isfile(saved) else []
	checks.append((modes == ["1280x720"], "%s: a configuration saved inside the job has the window's vid_mode (%s)" % (r, modes)))
	if os.path.isfile(saved):
		os.remove(saved)
	checks.append((sha(user) == user_before, "%s: user.ltx is untouched" % r))

	cycles = by_part.get("cycles", [])
	before, after = [f for f in cycles if f[0] == "before"], [f for f in cycles if f[0] == "after"]
	ok = len(before) == len(after) == 20
	if ok:
		# The driver's heaps take address space in steps of 16 and 32 MiB during the first swaps and then stay (873, 841, 825
		# MiB on R1). So the ten last swaps count: room for one small step, no room for 3 MiB a swap.
		# The same moment of the first and the last swap: right after one the managed textures are not on the card yet.
		for what, looks in (("before a swap", before), ("after a swap", after)):
			a, b = [int(v) for v in looks[0][1:6]], [int(v) for v in looks[-1][1:6]]
			middle = int(looks[9][1])
			h.note("%s: 20 swaps, %s: free, largest, video MiB, device references, targets: first %s last %s" % (r, what, a, b))
			h.note("%s: 20 swaps, %s: free address space after ten of them %d MiB" % (r, what, middle))
			ok = ok and a[3:] == b[3:] and middle - b[0] <= 20 and a[0] - b[0] <= 100 and abs(a[2] - b[2]) <= 8
	checks.append((ok, "%s: 20 swaps without a leak (%d seen)" % (r, len(after))))

	checks.append(("refused: 3842x2160 is not a size" in parts.get("refused", ""), "%s: a width that is not a multiple of 4 is refused" % r))
	checks.append(("refused: the main menu is open" in parts.get("refused", ""), "%s: no job over the open main menu" % r))
	checks.append((whole(parts.get("menu", ""), "1280x720", 10) and "*** RESET" not in parts.get("menu", ""),
		"%s: the menu opens inside a job and closes after it, no vid_restart" % r))
	checks.append((whole(parts.get("load", ""), "1920x1080", 10) and "*** RESET" not in parts.get("load", ""), "%s: a save loads inside a job" % r))
	big = parts.get("8k", "")
	checks.append((whole(big, "7680x4320", 3) or "refused: not enough" in big or "no memory for the read-back" in big,
		"%s: 7680x4320 %s" % (r, "written" if whole(big, "7680x4320", 3) else "refused for want of memory")))
	checks.append(("*** RESET" in parts.get("after", "") and whole(parts.get("after", ""), "640x480", 2), "%s: vid_restart works after the jobs, and a job after it" % r))

	checks.append((len(DONE.findall(parts.get("time", ""))) == 2 and "stopped" not in parts.get("time", ""), "%s: two jobs with 16 sub-frames" % r))

	first = files(h, checks, r, "3840x2160", 20, 3, out)
	files(h, checks, r, "1080x1920", 20, 2, out)
	files(h, checks, r, "1280x720", 10, 1, out)
	files(h, checks, r, "1920x1080", 10, 2, out)
	if whole(big, "7680x4320", 3):
		files(h, checks, r, "7680x4320", 3, 6, out)
	files(h, checks, r, "640x480", 2, 1, out)
	for size in ("3840x2160", "1080x1920"):
		image = h.load_image(os.path.join(h.screenshots_dir(), "srm_preview_%s.tga" % size))
		checks.append((bool(image) and (image["width"], image["height"]) == (1280, 720) and spread(image)[2] > 40, "%s: the preview of %s in the window" % (r, size)))
		if image:
			h.write_png(image, os.path.join(out, "%s_preview_%s.png" % (r, size)))
	for p in glob.glob(os.path.join(h.screenshots_dir(), "srm_vbb_*.tga")) + glob.glob(os.path.join(h.screenshots_dir(), "srm_preview_*.tga")):
		os.remove(p)
	window = {}
	for name in ("before", "after"):
		image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_vbb_%s_%s.tga" % (r, name)))
		if image:
			window[name] = image
			h.write_png(image, os.path.join(out, "%s_window_%s.png" % (r, name)))
	checks.append((len(window) == 2 and window["after"]["width"] == 1280, "%s: the window's pictures before and after" % r))
	if first and "before" in window:
		d = mean_difference(first, window["before"])
		checks.append((d < 20, "%s: 3840x2160 reduced 3:1 shows the window's scene (mean difference %.1f of 255)" % (r, d)))


def run_seams(h, checks, r, out):
	posted = []
	parts = play(h, checks, r, SEAMS, {"focus goes": lambda: posted.append(take_focus(h))})
	for word, size, refusal in FAILS:
		text = parts.get(word, "")
		looks = [m.groups() for m in FACTS.finditer(text)][:2]
		checks.append((refusal in text, "%s %s: refused with the reason" % (r, word)))
		same = len(looks) == 2 and [v[0] for v in looks] == ["before", "after"] and looks[0][4:] == looks[1][4:] and looks[1][8] == "1280x720"
		checks.append((same, "%s %s: references, targets and sizes as before (%s)" % (r, word, [v[4:] for v in looks])))
		checks.append((whole(text, size, 2), "%s %s: the next job is whole" % (r, word)))
		files(h, checks, r, size, 2, 1, out)
	checks.append((all("*** RESET" not in t for t in parts.values()), "%s: no device reset" % r))
	window = {}
	for name in ("before", "after"):
		image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_vbb_%s_seams_%s.tga" % (r, name)))
		if image:
			window[name] = image
			h.write_png(image, os.path.join(out, "%s_seams_%s.png" % (r, name)))
	d = mean_difference(window["before"], window["after"]) if len(window) == 2 else 255.0
	checks.append((d < 20, "%s: the window shows its scene after the failed swaps (mean difference %.1f of 255)" % (r, d)))

	# The preview of the portrait job covers columns 437 to 842 of the window; beside it the window is grey but for the text.
	image = h.load_image(os.path.join(h.screenshots_dir(), "srm_preview_1080x1920.tga"))
	if image:
		h.write_png(image, os.path.join(out, "%s_seams_preview.png" % r))
		head = sum(1 for row in image["rows"][:40] for x in range(430) if row[3 * x] > 160)
		rest = {row[3 * x] for row in image["rows"][60:] for x in range(430)}
		checks.append((head > 50 and rest == {32}, "%s: the client's text in the window (%d bright pixels, below it only %s)" % (r, head, sorted(rest)[:5])))
	else:
		checks.append((False, "%s: no preview" % r))

	if r == "r1":
		sizes = re.findall(r"\* SSample: (\d+x\d+)", parts.get("supersample", ""))
		checks.append((sizes[:1] == ["1920x1080"] and whole(parts["supersample"], "1920x1080", 2), "r1: r__supersample 4 leaves a job's targets alone (%s)" % sizes))
	checks.append((bool(posted) and posted[0] >= 1, "%s: the message of a lost focus went to the game's window (%s)" % (r, posted)))
	m = re.search(r"srm_demos_test_vbb: the window lost the focus, (\d+) of (\d+) frames are still to come", parts.get("focus", ""))
	checks.append((bool(m) and int(m.group(1)) >= 30, "%s: it arrived inside the job (%s frames to come)" % (r, m and m.group(1))))
	m = re.search(r"srm_demos_test_vbb: (\d+) frames found the game paused or inactive", parts.get("focus", ""))
	checks.append((bool(m) and m.group(1) == "0" and whole(parts["focus"], "1280x720", 400), "%s: a job goes on without the focus (%s frames paused or inactive)" % (r, m and m.group(1))))
	for p in glob.glob(os.path.join(h.screenshots_dir(), "srm_vbb_*.tga")) + glob.glob(os.path.join(h.screenshots_dir(), "srm_preview_*.tga")):
		os.remove(p)


def run_level(h, checks, r, out):
	parts = play(h, checks, r, LEVEL)
	for part, size in (("level_out", "3840x2160"), ("level_back", "1080x1920")):
		m = DONE.search(parts.get(part, ""))
		checks.append((bool(m) and m.group(1) == "stopped, the level is gone" and "%sx%s" % m.group(2, 3) == size,
			"%s %s: the job of %s ends with its level (%s)" % (r, part, size, m and m.group(1))))
		looks = [f.groups() for f in FACTS.finditer(parts.get(part, ""))]
		checks.append((len(looks) == 3 and looks[2][0] == "after" and looks[2][8] == "1280x720" and looks[2][5] == looks[0][5],
			"%s %s: size and targets of the window afterwards (%s)" % (r, part, looks and looks[-1][5:])))
	checks.append((whole(parts.get("level_end", ""), "1280x720", 3), "%s: a job after it" % r))
	checks.append((bool(parts) and all("*** RESET" not in t for t in parts.values()), "%s: no device reset by the load" % r))
	image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_vbb_%s_level.tga" % r))
	checks.append((bool(image) and image["width"] == 1280 and spread(image)[2] > 40, "%s: the window shows the other level" % r))
	if image:
		h.write_png(image, os.path.join(out, "%s_window_level.png" % r))
	for p in glob.glob(os.path.join(h.screenshots_dir(), "srm_vbb_*.tga")) + glob.glob(os.path.join(h.screenshots_dir(), "srm_preview_*.tga")):
		os.remove(p)


def run_abort(h, checks, r, out):
	parts = play(h, checks, r, ABORT)
	text = parts.get("abort", "")
	checks.append(("the render job is aborted" in text and "*** RESET" in text and "stopped, the device was reset" in text and "ERROR" not in text,
		"%s: a device reset inside a job aborts it and succeeds at once" % r))
	checks.append((whole(parts.get("again", ""), "1080x1920", 2), "%s: a job after it" % r))
	image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_vbb_%s_abort.tga" % r))
	checks.append((bool(image) and image["width"] == 1280, "%s: the window's picture after the reset" % r))
	if image:
		h.write_png(image, os.path.join(out, "%s_window_abort.png" % r))
	for p in glob.glob(os.path.join(h.screenshots_dir(), "srm_vbb_*.tga")):
		os.remove(p)


def run(h, options):
	checks = []
	out = os.path.join(h.OUT_DIR, NAME)
	os.makedirs(out, exist_ok=True)
	h.install_saves({"tas_test_srm": "tas_srm_escape", "tas_test_srm2": "cnpptower"})
	for r in os.environ.get("P30A_R", "r1 r2").split():
		if os.environ.get("P30A_ABORT") == "1":
			run_abort(h, checks, r, out)
			continue
		if os.environ.get("P30A_GAME", "main") == "main":
			run_one(h, checks, r, out)
		if os.environ.get("P30A_GAME", "seams") == "seams":
			run_seams(h, checks, r, out)
		if os.environ.get("P30A_GAME", "level") == "level":
			run_level(h, checks, r, out)
	return checks
