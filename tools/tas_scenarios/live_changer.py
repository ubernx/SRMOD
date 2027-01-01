"""A live run cut at a real level changer of the Bar (fix round 1 of Task 10,
spec F14), approached forwards, backwards and sideways (fix round 1 of
Task 17 of plan 2), and forwards with the binoculars in hand (fix round 2 of Task 17).

The save tasdev_bar_south (as tas_test_bar) stands at the southern arrival point of the Bar, next to
the level changer the actor came through from the Garbage, exit_to_garbage_01 (centre about
350.9, 8.6, -162.9; "tas_editor_dev changer" prints the changers of the level). Four projects, level
scripts with the start zone of bar.ltx (the default bartas route from before the editor), move towards
+x for 1500 ticks: the frozen prediction walks through the changer and on (a frozen world sends
nothing), the live run must end in it.
- tas_test_changer_walk: yaw 90 (facing +x), forward.
- tas_test_changer_back: yaw -90 (facing -x), back.
- tas_test_changer_side: yaw 0 (facing +z), moveright.
- tas_test_changer_wpn: as forwards, from a save with the binoculars in hand (wpn_binoc, a CWeapon;
  the save's actor has no other weapon, and tasdev_bar_south has the bolt in hand). CActor::Radius
  adds the radius of a weapon in hand to the actor's sphere, so the game reaches further. The
  save holds the weapon (a slot pulse such as "binoc" runs in a frozen run now, design
  2026-11-25-tas-pulses-keep-prediction, but the project keeps the save the scenario was made with):
  before this project the test loads tas_test_bar with tas_replayer_level_scripts 0 (no level
  script autostarts), "tas_replayer_exec binoc;waitPH(150);" draws the binoculars, and the job
  "tas_editor_new changer_wpn level l05_bar current" writes the save tas_changer_wpn. The job runs
  in a game start of its own before the others, and the script tas_test_changer_wpn is installed
  only after it: a new project's save never takes a name that a script already names (P2, Task 21
  of plan 3), so with that script in place the job would write tas_changer_wpn_2.

Then one game start, autostart mode 1, per project: open, Edit, dump, the samples of ticks 0 to 1199,
"tas_editor_dev changer" (the first project only), "tas_editor_verify" (the fast live run), Edit,
dump, close. The first project also takes a screenshot of the changer's label (Task 20 of plan 2:
the time of the statistics) before the live run and after it (lc_label_predicted, lc_label_live,
written as PNG files to intermediate/tas_tests/screenshots/ for looking at). Checks per approach (forwards keeps the wording of Task 10's checks, the others name
the approach):
- "a live run ends at the real level changer": the line "live ended: level changer '<name>' at tick
  <n>" with a changer that "tas_editor_dev changer" printed, and before it the session's line "level
  change not sent: level changer '<name>'" with no "dev changer" line in the log (so the hook in
  level_changer.cpp ran, not the dev host's aid); the prediction is longer than the live run.
- "the live run at the level changer is verified": the dump after it reads verify=VERIFIED with the
  reason "level changer '<name>' at tick <n>" (VERIFIED_ALONE where another active level script has
  the same start, as bar.ltx (the default bartas route from before the editor) had in the game
  copies).
- "the frozen prediction notices the level changer and is unvouched from it" (forwards only): the
  first dump's notices word (the union over the path) has the level-changer bit (0x10) and
  unvouched_from equals first_notice_tick. (On the Bar the arrival point touches a script zone, so
  both are tick 1 and the equality is weak; the scenario notices proves the tick with the per-tick
  samples.)
- "the frozen prediction notices the level changer where the live run meets it": the first sample
  with the level-changer bit is after tick 1 and not after the tick at which the live run ended in
  the changer; both ticks are printed.
- "the frozen test's sphere holds the game's": the session's "changer contact" line at the live
  trigger has reach (the distance from the physics box's centre to the actor's visual centre plus
  the visual radius, the weapon's included) at most frozen_radius; with a weapon in hand the line's
  weapon term (the item's Radius(), 0 for the bolt) is above 0 and frozen_radius is at least 1.5 m
  plus that term (the frozen test adds it as CActor::Radius does).
Once: "the frozen prediction with a weapon in hand notices the level changer earlier than without":
the first sample with the bit of the weapon approach is before that of forwards (the same walk);
"the game stays on the Bar": every dump names level=l05_bar, and every level geometry the game
loaded is the Bar's ("* Loading HOM: ...levels\\l05_bar\\level.hom"); "nothing written at the real
level changer": no file of the private saved games folder new or changed (size and time of every
file) but the job's save tas_changer_wpn.
"""
import math
import os
import re

NAME = "live_changer"
ORDER = 94
SAMPLES = 1200

# (step, project key, approach words in the check texts, script events)
APPROACHES = (
	("forwards", "tas_test_changer_walk", "", "yaw(90);pitch(0);+forward;\nwaitPH(1500);\n-forward\nwaitPH(10)\n"),
	("backwards", "tas_test_changer_back", " backwards", "yaw(-90);pitch(0);+back;\nwaitPH(1500);\n-back\nwaitPH(10)\n"),
	("sideways", "tas_test_changer_side", " sideways", "yaw(0);pitch(0);+moveright;\nwaitPH(1500);\n-moveright\nwaitPH(10)\n"),
	("weapon", "tas_test_changer_wpn", " with a weapon in hand", "yaw(90);pitch(0);+forward;\nwaitPH(1500);\n-forward\nwaitPH(10)\n"),
)

# The save of the weapon approach. The weapon is not drawn by the script: the save holds it (a slot
# pulse runs in a frozen run now, but the project keeps its save). A job "current" makes it
# from tas_test_bar with the pistol drawn by the replayer (no level script autostarts meanwhile).
WEAPON_JOB = "changer_wpn"
WEAPON_SAVE = "tas_" + WEAPON_JOB
WEAPON_SAVE_LINES = ["tas_replayer_level_scripts 0",
	"start server(tas_test_bar/single/alife/load) client(localhost)", "@wait_level", "@wait_frames 100",
	"tas_replayer_exec binoc;waitPH(150);", "@wait_frames 300",
	"tas_editor_new %s level l05_bar current" % WEAPON_JOB, "@wait editor job_done", "tas_editor_job",
	"disconnect", "@wait_menu", "tas_replayer_level_scripts 1"]


# The label above the changer seen from beside the walk (Task 20 of plan 2: the time there is the
# statistics', "reached about <s> s" before the live run, "reached <s> s" after it; "tas_editor_stats
# summary" logs the same contact before each), for looking at:
# the shell's free camera at LABEL_EYE looking at LABEL_TARGET, above the changer's centre (350.9,
# 8.6, -162.9; its box is about 50 m across, so the label stands high), a screenshot.
LABEL_TARGET = (350.916, 22.0, -162.870)
LABEL_EYE = (262.0, 32.0, -222.0)
LABEL_SHOTS = ("lc_label_predicted", "lc_label_live")


def label_shot(name):
	d = [t - e for t, e in zip(LABEL_TARGET, LABEL_EYE)]
	yaw, pitch = math.atan2(d[0], d[2]), -math.atan2(d[1], math.hypot(d[0], d[2]))
	pose = "%.3f,%.3f,%.3f,%.2f,%.2f" % (LABEL_EYE[0], LABEL_EYE[1], LABEL_EYE[2], math.degrees(yaw), math.degrees(pitch))
	return ["tas_editor_ui camera free %s" % pose, "@wait_frames 10", "tas_editor_ui screenshot %s" % name, "@wait_frames 3"]


def test_text():
	lines = ["@log live_changer begin", "@timeout 420", "@wait_menu"]
	for i, (step, key, _, _) in enumerate(APPROACHES):
		lines += ["tas_editor_open %s" % key, "@wait editor edit", "@log live_changer step %s" % step, "tas_editor_dump"]
		lines += ["tas_editor_sample %d" % tick for tick in range(SAMPLES)]
		if i == 0:
			lines.append("tas_editor_dev changer")
			lines += ["tas_editor_stats summary"] + label_shot("lc_label_predicted")
		lines += ["tas_editor_verify", "@wait editor edit"]
		if i == 0:
			lines += ["tas_editor_stats summary"] + label_shot("lc_label_live") + ["tas_editor_ui camera follow", "@wait_frames 3"]
		lines += ["tas_editor_dump", "tas_editor_close", "@wait_menu"]
	lines += ["@log live_changer end", "@flush", "quit", ""]
	return "\n".join(lines)


def save_test_text():
	"""The game start before the others: the job writes the weapon approach's save (WEAPON_SAVE)."""
	lines = ["@log live_changer_save begin", "@timeout 180", "@wait_menu"] + WEAPON_SAVE_LINES
	lines += ["@log live_changer_save end", "@flush", "quit", ""]
	return "\n".join(lines)


def script_text(key, events, save="tas_test_bar"):
	return ("; live_changer (tools/tas_scenarios/live_changer.py): %s, from the southern arrival point of the\n"
		"; Bar into the level changer to the Garbage.\n"
		"[script_stats]\nscript_type = level\nlevel_name = l05_bar\n"
		"start_zone = zone(327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0)\nsave_name = %s\n\n"
		"[script_event]\n%s" % (key, save, events))

STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) .* level=(\S+) ")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) .* unvouched_from=(-?\d+)")
PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=\d+ .* notices=([0-9a-f]+) first_notice_tick=(-?\d+) ")
NOTICE_LEVEL_CHANGER = 0x10
BODY_RADIUS = 1.5          # c_changer_sphere_radius of TasEdWorld.cpp: the body's part of the frozen sphere
SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) .* notices=([0-9a-f]+)$")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
CHANGER_LINE = re.compile(r"^\[tas_editor\] changer name=(\S+) center=")
ENDED_LINE = re.compile(r"^\[tas_editor\] live ended: level changer '([^']+)' at tick (\d+) ticks=(\d+) ")
CONTACT_LINE = re.compile(r"^\[tas_editor\] changer contact: actor sphere offset=(\S+) radius=(\S+) reach=(\S+) item=(\S+) weapon=(\S+) frozen_radius=(\S+)(?: stand_in=\S+)?(?: airborne=\S+)?$")
STATS_CHANGER_LINE = re.compile(r"^\[tas_editor\] stats changer tick=(-?\d+) live=(\d) at_start=(\d)$")
HOM_LINE = re.compile(r"^\* Loading HOM: .*levels\\([^\\]+)\\level\.hom", re.IGNORECASE)


def install_appdata_script(h, relative, text):
	target = os.path.join(h.APPDATA, "tas_scripts", relative)
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, text)


def saved_files(h):
	"""Per file of the private saved games folder: (size, modification time)."""
	folder = os.path.join(h.APPDATA, "savedgames")
	result = {}
	for name in (os.listdir(folder) if os.path.isdir(folder) else []):
		path = os.path.join(folder, name)
		result[name] = (os.path.getsize(path), os.path.getmtime(path))
	return result


def by_step(result):
	"""The log lines of each step, from its "@log live_changer step" line to the next."""
	steps = {}
	step = None
	for line in result.log_lines:
		line = line.strip()
		if line.startswith("[tas_test] live_changer step "):
			step = line.split("live_changer step ", 1)[1].strip()
			steps[step] = []
			continue
		if step:
			steps[step].append(line)
	return steps


def dumps(lines):
	out = []
	current = None
	for line in lines:
		m = STATE_LINE.match(line)
		if m:
			current = {"state": m.group(1), "level": m.group(2)}
			out.append(current)
			continue
		if current is None:
			continue
		m = PATH_LINE.match(line)
		if m:
			current["ticks"], current["unvouched_from"] = int(m.group(1)), int(m.group(2))
		m = PLAYHEAD_LINE.match(line)
		if m:
			current["notices"], current["first_notice_tick"] = int(m.group(1), 16), int(m.group(2))
		m = VERIFY_LINE.match(line)
		if m:
			current.update(verify=m.group(1), verify_tick=int(m.group(2)), verify_reason=m.group(3))
	return out


def approach_checks(step, words, lines, changers, dev, problem, checks):
	found = dumps(lines)
	ended = [m for m in (ENDED_LINE.match(line) for line in lines) if m]

	text = "a live run%s ends at the real level changer" % words
	name = ended[0].group(1) if ended else None
	not_sent = [l for l in lines if name and l.startswith("[tas_editor] level change not sent: level changer '%s'" % name)]
	predicted = found[0].get("ticks", 0) if found else 0
	live_ticks = int(ended[0].group(3)) if ended else 0
	ok = (not problem and len(ended) == 1 and name in changers and bool(not_sent) and not dev
		and predicted > live_ticks > 0)
	detail = "%s; changers %s; not sent %d; dev lines %d; predicted %d ticks, live %d" % (
		ended[0].group(0) if ended else "no 'live ended: level changer' line", changers, len(not_sent), len(dev), predicted, live_ticks)
	checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, problem or detail)))

	text = "the live run%s at the level changer is verified" % words
	if problem or len(found) < 2 or not ended:
		checks.append((False, "%s: %s" % (text, problem or "%d dumps, ended %s" % (len(found), [m.group(0) for m in ended]))))
	else:
		d = found[1]
		want = "level changer '%s' at tick %s" % (name, ended[0].group(2))
		ok = d.get("state") == "edit" and d.get("verify") in ("VERIFIED", "VERIFIED_ALONE") and d.get("verify_reason") == want
		checks.append((ok, "%s (%s)" % (text, d) if ok else "%s: %s, wanted %s" % (text, d, want)))

	if step == "forwards":
		text = "the frozen prediction notices the level changer and is unvouched from it"
		if problem or not found:
			checks.append((False, "%s: %s" % (text, problem or "no dump")))
		else:
			d = found[0]
			ok = bool(d.get("notices", 0) & NOTICE_LEVEL_CHANGER) and d.get("unvouched_from", -1) >= 0 \
				and d.get("unvouched_from") == d.get("first_notice_tick")
			detail = "notices=%x unvouched_from=%s first_notice_tick=%s" % (d.get("notices", 0), d.get("unvouched_from"), d.get("first_notice_tick"))
			checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, detail)))

	# The changer's own tick: the first sample of the prediction with the level-changer bit, after the
	# start and not after the tick at which the live run ended in the changer.
	text = "the frozen prediction%s notices the level changer where the live run meets it" % words
	samples = dict((int(m.group(1)), int(m.group(2), 16)) for m in (SAMPLE_LINE.match(line) for line in lines) if m)
	hits = [tick for tick in sorted(samples) if samples[tick] & NOTICE_LEVEL_CHANGER]
	live_tick = int(ended[0].group(2)) if ended else -1
	ok = not problem and bool(hits) and 1 < hits[0] <= live_tick
	detail = "first sample with bit 0x10 at tick %s of %d samples, live run ended in the changer at tick %d" % (
		hits[0] if hits else None, len(samples), live_tick)
	checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, problem or detail)))

	if step == "forwards":
		# The time the tile "Level changer" and the label above the changer show (ChangerContact, fix round 1
		# of Task 20 of plan 2): the prediction's first notice ("about") before the live run, the tick the
		# live run met the changer on (without "about") after its verification.
		text = "the level changer's time is the prediction's before the verification and the live run's after it"
		contacts = [(int(m.group(1)), int(m.group(2))) for m in (STATS_CHANGER_LINE.match(line) for line in lines) if m]
		ok = not problem and len(contacts) == 2 and bool(hits) and contacts[0] == (hits[0], 0) and contacts[1] == (live_tick, 1) and live_tick > 0
		detail = "contacts (tick, live) %s; predicted first notice %s, live run ended at tick %d" % (contacts, hits[0] if hits else None, live_tick)
		checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, problem or detail)))

	text = "the frozen test's sphere holds the game's%s" % words
	contact = [m for m in (CONTACT_LINE.match(line) for line in lines) if m]
	ok = not problem and bool(contact) and all(float(m.group(3)) <= float(m.group(6)) for m in contact)
	if step == "weapon":
		# The item in hand is a weapon, and the frozen test adds its radius as CActor::Radius does.
		ok = ok and all(float(m.group(5)) > 0 and float(m.group(6)) >= BODY_RADIUS + float(m.group(5)) - 0.0005 for m in contact)
	detail = "; ".join("offset %s radius %s reach %s, item %s, weapon %s, frozen radius %s" % m.groups() for m in contact) or "no 'changer contact' line"
	checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s" % (text, problem or detail)))
	return found, (hits[0] if hits else None)


def run(h, options):
	for step, key, _, events in APPROACHES:
		if step != "weapon":
			install_appdata_script(h, key + ".ltx", script_text(key, events))
	h.install_saves({"tas_test_bar": "tasdev_bar_south"})
	h.scenario_helper("job_common").project_files(h, WEAPON_JOB)
	config = {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "1",
		"tas_replayer_saveloaded_default": "0",
		"tas_replayer_level_scripts_early": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}
	shots = [os.path.join(h.screenshots_dir(), "tas_test_%s.tga" % name) for name in LABEL_SHOTS]
	for path in shots:
		h.remove_file(path)
	before = saved_files(h)
	# The weapon approach's save first, while no script names it (P2: see the module's text).
	h.install_test("live_changer_save", save_test_text())
	h.write_config(config, "live_changer_save")
	save_result = h.run_game(180)
	for step, key, _, events in APPROACHES:
		if step == "weapon":
			install_appdata_script(h, key + ".ltx", script_text(key, events, WEAPON_SAVE))
	h.install_test("live_changer", test_text())
	h.write_config(config, "live_changer")
	result = h.run_game(420)
	after = saved_files(h)
	for name, path in zip(LABEL_SHOTS, shots):
		image = h.load_image(path)
		if image:
			h.write_png(image, os.path.join(h.OUT_DIR, "screenshots", "%s.png" % name))
			h.note("screenshot %s.png" % name)
	for line in result.lines("[tas_editor]"):
		if not line.startswith("[tas_editor] sample "):
			h.note(line)
	for line in save_result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(save_result) or h.run_problem(result)
	steps = by_step(result)
	changers = [m.group(1) for m in (CHANGER_LINE.match(line) for line in result.log_lines) if m]
	dev = result.lines("[tas_editor] dev changer ")
	checks = []
	found = []
	first = {}
	for step, _, words, _ in APPROACHES:
		lines = steps.get(step, [])
		dumped, first[step] = approach_checks(step, words, lines, changers, dev, problem or ("" if lines else "no lines of step %s" % step), checks)
		found += dumped

	# The same walk forwards with and without the weapon: the frozen sphere is larger by the weapon's
	# radius, so its first notice comes earlier.
	text = "the frozen prediction with a weapon in hand notices the level changer earlier than without"
	ok = not problem and first.get("weapon") is not None and first.get("forwards") is not None and first["weapon"] < first["forwards"]
	checks.append((ok, "%s (first notice with the weapon at tick %s, without at tick %s)" % (text, first.get("weapon"), first.get("forwards"))))

	text = "the game stays on the Bar"
	levels = [m.group(1).lower() for m in (HOM_LINE.match(line) for line in result.log_lines) if m]
	ok = not problem and len(found) >= 2 * len(APPROACHES) and all(d.get("level") == "l05_bar" for d in found) and levels and all(l == "l05_bar" for l in levels)
	checks.append((ok, "%s (geometry loaded %d times, all l05_bar)" % (text, len(levels)) if ok else "%s: %s" % (text, problem or "dumps %s, geometry %s" % ([d.get("level") for d in found], levels))))

	text = "nothing written at the real level changer"
	changed = sorted(n for n in set(before) | set(after) if before.get(n) != after.get(n) and not n.lower().startswith(WEAPON_SAVE + "."))
	ok = not problem and not changed
	checks.append((ok, text if ok else "%s: %s" % (text, problem or changed)))
	return checks
