"""Light, weather and particles of an open demo (design 2026-12-14-srm-demos, G.6, L.2 "fx_seek"; package P24).

Needs the fixtures of srm_demo_fixture (folder TAS_SRM_FIXTURES) and the recorded takes under TAS_SRM_TAKES. Games for each renderer, chosen by TAS_SRM_GAMES:

 fx			a campfire in the Bar and one on the Cordon, an anomaly and the explosion of a rocket from a free camera: forward play to an exact
			time against a seek there from elsewhere, mean difference below 2 of 255; the explosion is in the picture. The same for an
			exhaust that was stopped long before, for fog with particles of 5 s, for a seek that takes lamps away (R2 fetched their occlusion
			queries twice), for the flare of the sun, for tracers and wallmarks (their number as well) and for an effect with a time limit whose object lives on: it must not make a picture decode what is past. A take in
			the open of the Bar looks the same as the first demo of the process and after demos of other levels
 weather	a take on the Cordon: the cycle changes and changes back, the clock runs a thousand times as fast into the hour of rain and thunder.
			The cycle, the clock of the sky, wind and rain are the same after a seek as in forward play. One picture of the game to look at
 rain		the take of "weather" in a new process, closed in the rain, then a game in the rain: it runs, one picture to look at (needs "weather" before it)
 shots		a burst of the rifle into the ground (the user's save cnppclimbstart, only read), recorded while pictures of the game are kept: the same demo times show the same
			bullet holes, likeness of the detail above 0.8 whatever the light of that moment (the places "tracer" and "marks" of "fx" compare play and seek)
 twice		one range of fx_bar with shots, lamps and cases in the air, rendered twice by the job in one process: the same pictures
 film		a film whose camera drops behind the ground in front of the sun from one picture to the next: the light of the flare fades over several
			pictures, as in the game, and is not gone at once
Pictures: intermediate/tas_tests/srm_demo_fx/.
"""
import os
import re
import shutil

NAME = "srm_demo_fx"
ORDER = 431
FLAGS = ("-srm_test", "-tas_test")
TAKES = os.path.expanduser(r"~\SRMOD-DEVELOPMENT\srm_demo_takes")
MINE, OPEN, CNPP = r"w5-p24-laned-r1\mine_r2", r"w5-p24-laned-r1\nade2_r2", r"p19b-fix1\r2\world_cnpp"		# in TAKES; the others are fixtures
# In the take "over" the campfires are an effect that ends after a second.
OVER = [(b"explosions\\campfire_05", b"monsters\\phantom_birth")]
# label: take, ms where forward play begins, ms of the picture, ms where the seek comes from, free camera
PLACES = {
	"open_first": (OPEN, 2000, 3150, 9492, None),
	"grill": ("fx_bar", 14000, 20000, 60000, "221.5 -4.3 124.6 237 -5 75"),
	"campfire": ("fx_cordon", 14000, 20000, 40000, "-204.4 -18.6 -142 51 -20 75"),
	"anomaly": ("fx_cordon", 24000, 30000, 10000, "-262 -7.5 -41 45 -10 75"),
	"rocket": ("fx_shot", 13000, 15300, 9000, "264 -3.5 -263 -38 -10 75"),
	"rocket_before": ("fx_shot", 13000, 14700, 9000, "264 -3.5 -263 -38 -10 75"),
	"over": ("over", 14000, 20000, 60000, "221.5 -4.3 124.6 237 -5 75"),
	"exhaust": (CNPP, 26000, 30000, 10000, None),
	"fog": (MINE, 8000, 22000, 31000, "-262 -7.5 -41 45 -10 75"),
	"lamps": (MINE, 1030, 2530, 11530, None),
	"flare": (MINE, 12000, 14000, 2000, "-262 60 -41 103 6 75"),
	"tracer": ("fx_shot", 11500, 13100, 9000, "914 2.5 -285 0 2 75"),
	"marks": ("fx_shot", 8000, 20700, 9000, "621 8.2 -4 0 0 75"),
	"marks_before": ("fx_shot", 8000, 9500, 20700, "621 8.2 -4 0 0 75"),
	"fight": (CNPP, 70000, 86000, 5000, "613 9.5 -5 0 0 75"),
	"open_after": (OPEN, 2000, 3150, 9492, None),
}
FX = re.compile(r".*srm_demos_test: fx drawn=(\d+) steps=(\d+) steps_us=(\d+) parts=(\d+) lamps=(\d+) cycle=(\S+) sky=(\d+) wind=([\d.]+) rain=([\d.]+)")
SHOTS = re.compile(r".*srm_demos_test: shots marks=(\d+) marks_us=(\d+) tracers=(\d+) ")
# What the files hold at these times: tracers in the view, marks of the last 290 s.
EXPECTED = {"tracer": (1, 14), "marks": (0, 87), "marks_before": (0, 0), "fight": (0, 242)}
# The seek comes from a time that played in this view, here from below the ground towards the sun: nothing of its flare may stay.
AWAY = {"flare": "-246.7 -23.3 -134.4 111 12 75"}
# The film: above the edge for 200 ms, then behind it (11.7 m lower, less than a jump of the camera), and the view of both.
EDGE, EDGE_VIEW = ("-262,3,-41", "-262,-8.7,-41"), "-103,-6"
SETTLE = ["@wait_ms 3500"]			# the exposure of R2 follows


def fx_state(p, c, log, name):
	m = p.matches(c, log.log_lines, name, FX)
	return m[-1].groups() if m else None


def run_fx(h, c, p, checks, r, out):
	lines, made, last = ["@timeout 800", "@wait_menu"], [], None
	chosen = [x for x in os.environ.get("TAS_SRM_PLACES", ",".join(PLACES)).split(",")]
	places = {label: PLACES[label] for label in PLACES if label in chosen}
	fixtures = os.environ.get("TAS_SRM_FIXTURES", p.FIXTURES)
	for label, (take, t0, t1, other, view) in places.items():
		if take != last:
			name = "fx_p24_" + take.split("\\")[-1]
			target = os.path.join(c.demos_dir(h), name + ".srdm")
			if take == "over":
				changed = h.scenario_helper("srm_demo_level_switch").renamed(os.path.join(fixtures, "fx_bar.srdm"), target, OVER)
				checks.append((changed > 0, "fx_over %s: %d names changed" % (r, changed)))
			else:
				shutil.copyfile(os.path.join(os.environ.get("TAS_SRM_TAKES", TAKES) if "\\" in take else fixtures, take + ".srdm"), target)
			made.append(target)
			if last:
				lines += ["srm_demos_test_open", "@wait_frames 5", "@wait_menu", "@wait_frames 10"]
			lines += p.opened(name)
			last = take
		lines += ["srm_demos_test_hud 0", "srm_demos_test_view " + ("1 " + view if view else "3"), "srm_demos_test_seek %d 1 %d" % (t0, t1), "@wait_ms %d" % (t1 - t0 + 500)] + SETTLE + \
			p.state("fx %s play" % label) + p.shot("fx_%s_%s_play" % (r, label)) + (["srm_demos_test_view 1 " + AWAY[label], "srm_demos_test_seek %d 1" % other,
			"@wait_ms 2000", "srm_demos_test_view 1 " + view] if label in AWAY else ["srm_demos_test_seek %d 0" % other, "@wait_ms 500"]) + ["srm_demos_test_seek %d 0" % t1] + SETTLE + p.state("fx %s seek" % label) + p.shot("fx_%s_%s_seek" % (r, label))
	log = p.play(h, c, "fx", lines + ["srm_demos_test_open", "@wait_frames 5", "@wait_menu", "@log end", "@flush", "quit"], r, timeout_s=900)
	for target in set(made):
		os.remove(target)
	checks.append(c.ran(h, log, "fx " + r))
	kept = {}
	for label in places:
		shots = [p.matches(c, log.log_lines, "fx %s %s" % (label, k), SHOTS) for k in ("play", "seek")]
		shots = [[int(x) for x in m[-1].groups()] if m else [-1, -1, -1] for m in shots]
		if label in EXPECTED:
			tracers, marks = EXPECTED[label]
			checks.append((shots[0][0] == shots[1][0] == marks and shots[0][2] == shots[1][2] >= tracers, "fx_shots %s: %s: after play %d marks and %d tracers, after a seek %d and %d "
				"(expected: %d and at least %d); the marks were built in %d us" % (r, label, shots[0][0], shots[0][2], shots[1][0], shots[1][2], marks, tracers, shots[1][1])))
		a, b = (p.picture(h, out, "fx_%s_%s_%s" % (r, label, k)) for k in ("play", "seek"))
		kept[label] = a
		play, seek = (fx_state(p, c, log, "fx %s %s" % (label, k)) for k in ("play", "seek"))
		mean = p.difference(a, b) if a and b else 999
		checks.append((mean < 2 and bool(play and seek) and play[0] == seek[0] and int(play[0]) > 0 and play[5:] == seek[5:],
			"fx_seek %s: %s: forward play and seek differ by %.2f of 255 (limit 2); %s and %s" % (r, label, mean, play, seek)))
		checks.append((bool(play and seek) and int(play[3]) <= 2 and int(seek[3]) <= 2, "fx_parts %s: %s: a picture that stands asks for %s and %s intervals (limit 2)" %
			(r, label, play and play[3], seek and seek[3])))
	if kept.get("open_first") and kept.get("open_after"):
		mean = p.difference(kept["open_first"], kept["open_after"])
		checks.append((mean < 2, "fx_open %s: the take in the open after demos of other levels: %.2f of 255 against the same as the first one (limit 2)" % (r, mean)))
	if kept.get("flare"):
		sun = [kept["flare"]["rows"][y][3 * x:3 * x + 3] for y in range(246, 262) for x in range(502, 518)]
		yellow = sum(abs(q[0] - q[2]) for q in sun) / len(sun)
		checks.append((yellow > 60, "fx_flare %s: the disc of the sun is there: red and blue differ by %d of 255 in its place (limit 60)" % (r, yellow)))
	if kept.get("marks") and kept.get("marks_before"):
		mean = p.difference(kept["marks"], kept["marks_before"])
		checks.append((mean > 0.01, "fx_shots %s: the marks are in the picture: %.2f of 255 against the time before them" % (r, mean)))
	if kept.get("rocket") and kept.get("rocket_before"):
		mean = p.difference(kept["rocket"], kept["rocket_before"])
		checks.append((mean > 2, "fx_seek %s: the explosion is in the picture: %.2f of 255 against the time before it" % (r, mean)))


def run_weather(h, c, p, checks, r, out):
	name = "fx_p24_weather"
	target = os.path.join(c.demos_dir(h), name + ".srdm")
	if os.path.isfile(target):
		os.remove(target)
	h.install_saves({c.SAVE: c.SAVE_FROM})
	lines = ["@timeout 400", "@wait_menu", c.load_line(c.SAVE), "bind time_accel kADD", "bind time_deccel kSUBTRACT", "@wait_level", "@wait_ms 1000", "tas_test_input now move 0 -300", "@wait_ms 500", "srm_demos_record 1",
		"@wait_ms 3000", "sv_setweather pripyat", "@wait_ms 5000", "sv_setweather default"] + p.press("kADD", 38000) + p.press("kSUBTRACT", 12000) + \
		p.shot("fx_%s_late_live" % r) + ["@wait_ms 1500", "srm_demos_record 0", "@wait_ms 1500",
		"srm_demos_savecurrent " + name, "@wait_ms 1500"] + p.opened(name) + ["srm_demos_test_view 3"]
	times = (2000, 6000, 25000, 50000, 57000)
	for k, t in enumerate(times):
		lines += ["srm_demos_test_seek %d 1 %d" % (max(0, t - 1500), t), "@wait_ms 2500"] + p.state("w play %d" % t)
	for t in (times[3], times[0], times[4], times[2], times[1]):
		lines += ["srm_demos_test_seek %d 0" % t] + SETTLE + p.state("w seek %d" % t) + p.shot("fx_%s_w%d" % (r, t))
	log = p.play(h, c, "weather", lines + ["srm_demos_test_open", "@wait_frames 5", "@wait_menu", "@log end", "@flush", "quit"], r, timeout_s=600)
	checks.append(c.ran(h, log, "weather " + r))
	states = {}
	for t in times:
		play, seek = fx_state(p, c, log, "w play %d" % t), fx_state(p, c, log, "w seek %d" % t)
		states[t] = seek
		checks.append((bool(play and seek) and play[5:] == seek[5:], "weather %s: at %d ms after play %s, after a seek %s" % (r, t, play and play[5:], seek and seek[5:])))
		p.picture(h, out, "fx_%s_w%d" % (r, t))
	p.picture(h, out, "fx_%s_late_live" % r)
	good = all(states.values())
	checks.append((good and states[times[0]][5] == "default" and states[times[1]][5] == "pripyat" and float(states[times[3]][8]) > 0 and
		int(states[times[3]][6]) - int(states[times[1]][6]) > 30000, "weather %s: the cycle and the clock of the sky follow: %s" % (r, [s and s[5:7] for s in states.values()])))
	if os.path.isfile(target):
		os.makedirs(os.path.join(out, "takes"), exist_ok=True)
		shutil.move(target, os.path.join(out, "takes", "%s_%s.srdm" % (name, r)))


def run_rain(h, c, p, checks, r, out):
	take = os.path.join(out, "takes", "fx_p24_weather_%s.srdm" % r)
	if not os.path.isfile(take):
		checks.append((False, "rain %s: no take of the game weather" % r))
		return
	target = os.path.join(c.demos_dir(h), "fx_p24_rain.srdm")
	shutil.copyfile(take, target)
	h.install_saves({c.SAVE: c.SAVE_FROM})
	lines = ["@timeout 300", "@wait_menu"] + p.opened("fx_p24_rain") + ["srm_demos_test_view 3", "srm_demos_test_seek 50000 1", "@wait_ms 3000"] + p.state("rain demo") + \
		["srm_demos_test_open", "@wait_frames 5", "@wait_menu", c.load_line(c.SAVE), "@wait_level", "@wait_ms 5000", "@move_to -262 -6.5 -44", "tas_test_input now move 0 -300", "@wait_ms 500",
		"sv_setweather rain", "@wait_ms 4000"] + p.shot("fx_%s_rain" % r)
	log = p.play(h, c, "rain", lines + ["@log end", "@flush", "quit"], r, timeout_s=400)
	os.remove(target)
	checks.append(c.ran(h, log, "rain " + r))
	demo = fx_state(p, c, log, "rain demo")
	checks.append((bool(demo) and float(demo[8]) > 0 and bool(p.picture(h, out, "fx_%s_rain" % r)), "rain %s: the demo was closed in the rain: %s; the game after it stands in "
		"the rain as well (a picture to look at: thin drops give no number)" % (r, demo)))


def run_shots(h, c, p, checks, r, out):
	save, name, label = "tas_test_srmfx_shot", "fx_p24_shots", "fx_%s_shots" % r
	try:
		h.install_user_save("cnppclimbstart", save)
	except FileNotFoundError as error:
		checks.append((False, "shots %s: not recorded: %s" % (r, error)))
		return
	target = os.path.join(c.demos_dir(h), name + ".srdm")
	if os.path.isfile(target):
		os.remove(target)
	# A burst before the feet, the pictures when its dust is gone. The tracers of the own rifle are too thin from here: "tracer" looks from the side.
	lines = ["@timeout 300", "@wait_menu", c.load_line(save), "@wait_level", "@wait_ms 1000", "srm_demos_record 1", "@wait_ms 500"] + p.press("k3", 2500) + p.press("kR", 4000) + \
		["tas_test_input now move 0 2000", "@wait_ms 500", "tas_test_input now btn 0 down", "@wait_ms 500", "tas_test_input now btn 0 up", "@wait_ms 3000",
		"srm_demos_test_bones live 3 20 tas_test_" + label, "@wait_ms 1500", "srm_demos_record 0", "@wait_ms 1500", "srm_demos_savecurrent " + name, "@wait_ms 1500"] + p.opened(name) + \
		["srm_demos_test_view 3", "srm_demos_test_bones compare tas_test_%s_demo" % label, "@wait_ms 25000"] + p.state("shots end")
	log = p.play(h, c, "shots", lines + ["srm_demos_test_open", "@wait_frames 5", "@wait_menu", "@log end", "@flush", "quit"], r, timeout_s=400)
	if os.path.isfile(target):
		os.makedirs(os.path.join(out, "takes"), exist_ok=True)
		shutil.move(target, os.path.join(out, "takes", "%s_%s.srdm" % (name, r)))
	checks.append(c.ran(h, log, "shots " + r))
	for k in range(3):
		a, b = p.picture(h, out, "%s%d" % (label, k)), p.picture(h, out, "%s_demo%d" % (label, k))
		same, mean = (p.likeness(a, b), p.difference(a, b)) if a and b else (0, 999)
		checks.append((same > 0.8, "shots %s: picture %d: likeness of the detail of game and demo %.3f (limit 0.8), mean difference %.2f of 255" % (r, k, same, mean)))


def run_twice(h, c, p, checks, r, out):
	j = h.scenario_helper("srm_demo_render")
	demo = os.path.join(c.demos_dir(h), "fx_bar.srdm")
	copied = not os.path.isfile(demo)
	if copied:
		shutil.copyfile(os.path.join(os.environ.get("TAS_SRM_FIXTURES", p.FIXTURES), "fx_bar.srdm"), demo)
	lines = ["srm_demos_test_seek 30000 1", "@wait_ms 300"] + j.job("twice") + ["@log stands", "srm_demos_test_seek", "@log -", "@wait_frames 20", "@log still",
		"srm_demos_test_seek", "@log -"] + j.job("twice")
	result = j.play(h, c, "twice", r, "fx_bar", [("twice", 11500, 12000, "t_seq")], lines)
	if copied:
		os.remove(demo)
	found = j.films(result)
	checks.append(c.ran(h, result, "twice " + r))
	paths = j.take_films(h, out, "twice_" + r, found).get("twice", [])
	equal = total = 0
	worst = 0.0
	for n in range(1, 31):
		files = ["%s_%06d.tga" % (path, n) for path in paths]
		if len(files) != 2 or not all(os.path.isfile(f) for f in files):
			break
		total += 1
		with open(files[0], "rb") as a, open(files[1], "rb") as b:
			same = a.read() == b.read()
		equal += same
		if not same:
			worst = max(worst, p.difference(h.load_image(files[0]), h.load_image(files[1])))
		if n in (5, 10):
			j.small(h, files[0], os.path.join(out, "twice_%s_%d.png" % (r, n)), 2)
	for path in paths:
		for file in os.listdir(out):
			if path and file.startswith(os.path.basename(path)) and file.endswith((".tga", ".wav")):
				os.remove(os.path.join(out, file))
	checks.append((total == 30 and worst < (0.5 if r == "r1" else 2), "twice %s: %d of %d pictures are equal byte for byte, the others within %.2f of 255" % (r, equal, total, worst)))
	times = [re.search(r" t=(\d+) .* speed=([-\d.]+)", " ".join(c.section(result.log_lines, name))) for name in ("stands", "still")]
	times = [m.groups() if m else None for m in times]
	checks.append((times[0] == times[1] and bool(times[0]) and 30000 < int(times[0][0]) < 32000 and float(times[0][1]) == 0,
		"twice %s: after the job the demo stands where it stood before it: %s" % (r, times)))


def run_film(h, c, p, checks, r, out):
	j = h.scenario_helper("srm_demo_render")
	target = os.path.join(c.demos_dir(h), "fx_p24_film.srdm")
	shutil.copyfile(os.path.join(os.environ.get("TAS_SRM_TAKES", TAKES), MINE + ".srdm"), target)
	shot = "shot kind=path name=film in=14000000 out=14600000 first=14000000 dir=0,0 distance=0 height=0 lag=0 chase=0\nsrcam 1\nanchor %s -103\ncurve linear\nease_ends 0\n" % EDGE[0]
	for t, place in ((0, EDGE[0]), (200500, EDGE[0]), (216000, EDGE[1]), (600000, EDGE[1])):
		shot += "key t=%d mask=PDRF pos=%s dir=%s roll=0 fov=90\n" % (t, place, EDGE_VIEW)
	result = j.play(h, c, "film", r, "fx_p24_film", [("film", 14000, 14600, "t_seq")], j.job("film"), shot + "end\n")
	os.remove(target)
	checks.append(c.ran(h, result, "film " + r))
	path = (j.take_films(h, out, "film_" + r, j.films(result)).get("film") or [""])[0]
	warm = {}
	for n in range(13, 37):							# 13 is the last one above the edge
		file = "%s_%06d.tga" % (path, n)
		image = h.load_image(file) if os.path.isfile(file) else None
		if image:
			rows = [row[1500:3000] for row in image["rows"][200:600:4]]	# round the sun; the light of the flare is red and yellow
			warm[n] = sum(sum(row[0::12]) - sum(row[2::12]) for row in rows) / float(sum(len(row[0::12]) for row in rows))
		if n in (13, 14, 18, 36) and image:
			j.small(h, file, os.path.join(out, "film_%s_%d.png" % (r, n)), 2)
	for file in os.listdir(out):
		if path and file.startswith(os.path.basename(path)) and file.endswith((".tga", ".wav")):
			os.remove(os.path.join(out, file))
	left = [warm[n] - warm[36] for n in range(14, 36)] if len(warm) == 24 else []
	checks.append((bool(left) and left[0] > 5 and left[0] > left[1] > left[2] > left[3] > 0.1 * left[0] and max(left[15:]) < 0.1 * left[0],
		"film %s: behind the edge the light of the flare fades over several pictures (red above blue, of 255, against the last picture): %s" % (r, " ".join("%.2f" % x for x in left))))


def run(h, options):
	c, p = h.scenario_helper("srm_demo_common"), h.scenario_helper("srm_demo_playback")
	out = os.path.join(h.OUT_DIR, NAME)
	os.makedirs(out, exist_ok=True)
	checks = []
	games = os.environ.get("TAS_SRM_GAMES", "fx,weather,rain,shots,twice,film").split(",")
	for r in [x.replace("renderer_", "") for x in os.environ.get("TAS_RENDERERS", "r1,r2").split(",")]:
		for name, game in (("fx", run_fx), ("weather", run_weather), ("rain", run_rain), ("shots", run_shots), ("twice", run_twice), ("film", run_film)):
			if name in games:
				game(h, c, p, checks, r, out)
	c.set_aside(h, NAME)
	return checks
