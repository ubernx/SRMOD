"""The frame host of the srm demo system over a loaded level (design 2026-12-14-srm-demos, G.2, G.3; package P22).

The command srm_demos_test_host exists only with the start flag -srm_test.

Game "main", on R1 and R2: load a save, "timer_reset" (the timer is armed and stands), "srm_demos_test_host 300". The
command's host makes 300 frames: the live level goes on at 16 ms per frame, a camera flies a circle, the second half of
the frames uses a true vertical angle of 30 degrees. Of every ten frames one is refused (BeginShow FALSE), one is not
presented and shows a clock 5 ms ahead with a step of 0, one is a job frame of 1 ms. The host looks at the device
before, inside and after the show window and counts errors. It starts with the device clock 200 ms ahead of the timer,
which the first host frame must not set back. In the middle the main menu opens and closes: the unpause
would start the armed timer. After the host:
 - all 300 frames planned, 270 shown and rendered, End() left out 30 Presents, no error of any kind;
 - the timer does not run inside the host nor right after it; the same menu toggle without a host starts it (control);
 - the game goes on: its time runs in 2 s of the wall clock as far as it did before the host;
 - the pictures of the game, the host's first half and its second half differ.

Game "edge", on R1 and R2: the command is refused while the timer runs; the writer's answer to srm_demos_discardcurrent
comes while the host runs; a save of the same level is loaded inside a host and the host and the game go on.

Game "plain": without the flag the command does not exist.
The pictures stay in intermediate/tas_tests/srm_test_host/.
"""
import os
import re

NAME = "srm_test_host"

LOAD = """@timeout 300
@wait_menu
start server(tas_test_srm/single/alife/load) client(localhost)
@wait_level
@wait_ms 2000
"""

MAIN = LOAD + """@actor
@wait_ms 2000
@actor
timer_reset
@wait_frames 5
srm_timer_dump before
tas_editor_ui screenshot host_RR_game
@wait_frames 3
srm_demos_test_host 300
@wait_frames 40
tas_editor_ui screenshot host_RR_wide
@wait_frames 40
main_menu on
@wait_frames 20
main_menu off
@wait_frames 20
srm_timer_dump inside
@wait_frames 60
tas_editor_ui screenshot host_RR_narrow
@wait_frames 200
srm_timer_dump after
@wait_ms 500
@actor
@wait_ms 2000
@actor
tas_editor_ui screenshot host_RR_back
@wait_frames 3
main_menu on
@wait_frames 20
main_menu off
@wait_frames 20
srm_timer_dump control
@flush
quit
"""

EDGE = LOAD + """srm_timer_dump running
srm_demos_test_host 10
@wait_frames 3
timer_reset
@wait_frames 5
@log discard inside the host
srm_demos_test_host 200
@wait_frames 20
srm_demos_discardcurrent
@wait_frames 200
@log load inside the host
srm_demos_test_host 400
@wait_frames 60
load tas_test_srm
@wait_frames 3
@wait_level
@wait_frames 420
@log after the load
@actor
@wait_ms 2000
@actor
@flush
quit
"""

PLAIN = """@timeout 120
@wait_menu
srm_demos_test_host 10
@wait_frames 5
@flush
quit
"""

HOST_END = re.compile(r"srm_demos_test_host: (done|stopped[^,]*, the level is gone), (\d+) of (\d+) frames, shown (\d+), refused (\d+), "
	r"rendered (\d+), not presented (\d+), window errors (\d+), restore errors (\d+), order errors (\d+), clock errors (\d+)")


def differing(a, b):
	"""The share of the pixels of which a channel differs by more than 24."""
	n = 0
	for x, y in zip(a["rows"], b["rows"]):
		for i in range(0, len(x), 3):
			n += max(abs(x[i] - y[i]), abs(x[i + 1] - y[i + 1]), abs(x[i + 2] - y[i + 2])) > 24
	return n / float(a["width"] * a["height"])


def game(h, checks, test, name, renderer, flags):
	"""One game; returns its log lines."""
	h.install_test(NAME, test.replace("RR", renderer))
	h.write_config({"renderer": "renderer_" + renderer, "tas_replayer": "0", "tas_lockstep": "0",
		"tas_replayer_level_scripts": "0", "tas_strafebot": "0", "srm_demos_autorecord": "0", "srm_timer": "on"}, NAME)
	h.EXTRA_FLAGS[:] = flags
	result = h.run_game(timeout_s=400)
	problem = h.run_problem(result)
	checks.append((not problem, "%s %s: run without problem%s" % (renderer, name, ": " + problem if problem else "")))
	for line in result.log_lines:
		if "srm_demos" in line or "[srm_timer] dump" in line or "[tas_test] actor" in line:
			h.note("%s %s log: %s" % (renderer, name, line[:260]))
	return result.log_lines


def whole_hosts(log):
	"""(frames, right) of every host that ended: right when all its frames were made as planned and no error was counted."""
	hosts = []
	for m in HOST_END.finditer(log):
		planned, frames, shown, refused, rendered, hidden = [int(v) for v in m.groups()[1:7]]
		# Frame k of a run is refused for k % 10 == 4 and not presented for k % 10 == 7, but never the last one.
		want_refused, want_hidden = [sum(1 for k in range(frames - 1) if k % 10 == n) for n in (4, 7)]
		hosts.append((frames, m.group(1) == "done" and planned == frames and refused == want_refused and
			shown == rendered == frames - want_refused and hidden == want_hidden and m.groups()[7:] == ("0",) * 4))
	return hosts


def game_ms(log):
	return [int(t, 16) for t in re.findall(r"\[tas_test\] actor .*?gtime=([0-9a-fA-F]+)", log)]


def run_main(h, checks, r, out):
	log = "\n".join(game(h, checks, MAIN, "main", r, ["-srm_test"]))
	hosts = whole_hosts(log)
	checks.append((hosts == [(300, True)], "%s: 300 host frames, shown, refused and not presented as planned, clocks and camera right "
		"inside the window and put back (%s)" % (r, hosts)))
	running = dict(re.findall(r"\[srm_timer\] dump tag=(\w+) .*?running=(\d)", log))
	checks.append((running.get("before") == "0" and running.get("inside") == "0" and running.get("after") == "0",
		"%s: the armed timer does not start in the host frames (%s)" % (r, running)))
	checks.append((running.get("control") == "1", "%s: control: without a host the same menu toggle starts it" % r))
	times = game_ms(log)
	before, after = (times[1] - times[0], times[3] - times[2]) if len(times) == 4 else (0, 0)
	checks.append((before > 0 and 0.8 < float(after) / before < 1.25,
		"%s: the game goes on at its speed: game time in 2 s %d before the host, %d after it" % (r, before, after)))

	shots = {}
	for name in ("game", "wide", "narrow", "back"):
		image = h.load_image(os.path.join(h.screenshots_dir(), "tas_test_host_%s_%s.tga" % (r, name)))
		if image:
			h.write_png(image, os.path.join(out, "%s_%s.png" % (r, name)))
			shots[name] = image
	checks.append((len(shots) == 4, "%s: four pictures (%s)" % (r, sorted(shots))))
	if len(shots) == 4:
		for a, b in (("game", "wide"), ("wide", "narrow"), ("narrow", "back")):
			share = differing(shots[a], shots[b])
			checks.append((share > 0.05, "%s: pictures %s and %s differ (%.0f %% of the pixels)" % (r, a, b, share * 100)))


def run_edge(h, checks, r):
	log = "\n".join(game(h, checks, EDGE, "edge", r, ["-srm_test"]))
	head, _, rest = log.partition("discard inside the host")
	discard, _, load = rest.partition("load inside the host")
	checks.append(("dump tag=running" in head and "srm_demos_test_host: the timer runs" in head and
		"srm_demos_test_host: started" not in head, "%s: the command is refused while the timer runs" % r))
	checks.append((whole_hosts(discard) == [(200, True)], "%s: a host of 200 frames without an error (%s)" % (r, whole_hosts(discard))))
	answer = re.search(r"srm_demos: no demo to discard", discard)
	done = discard.find("srm_demos_test_host: done")
	checks.append((bool(answer) and answer.start() < done, "%s: the writer answers while the host runs (%s)" %
		(r, answer.group(0) if answer else "no answer")))
	checks.append((whole_hosts(load) == [(400, True)], "%s: a save of the same level loads inside a host (%s)" % (r, whole_hosts(load))))
	times = game_ms(load.partition("after the load")[2])
	passed = times[1] - times[0] if len(times) == 2 else 0
	checks.append((15000 < passed < 25000, "%s: the game goes on after that load: game time in 2 s %d" % (r, passed)))


def run(h, options):
	checks = []
	out = os.path.join(h.OUT_DIR, NAME)
	os.makedirs(out, exist_ok=True)
	h.install_saves({"tas_test_srm": "tas_srm_escape"})
	for r in ("r1", "r2"):
		run_main(h, checks, r, out)
		run_edge(h, checks, r)
	log = "\n".join(game(h, checks, PLAIN, "plain", "r1", []))
	checks.append((re.search(r"Unknown command:\s+srm_demos_test_host", log) is not None and "srm_demos_test_host:" not in log,
		"without -srm_test the command does not exist"))
	return checks
