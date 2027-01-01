"""tas_radar_exo_loot: the fixed loot of the Radar exoskeleton corpse (design 2026-12-02-tas-radar-exo-loot).

Inputs, only read: the user's save radarstart.sav (<TAS_USER_APPDATA>/savedgames) and script radmain.ltx
(<TAS_USER_APPDATA>/tas_scripts). The script runs from the start zone on l10_radar to the dead stalker
rad_stalker_dead (id 10822 in radarstart.sav) and loots it at tick 1373 with
	"use;mouse1click; cursorX(880); cursorY(960);mouse1click;waitPH(1);use;" (open, Take All, close).
The corpse is offline in the save, so vanilla's death_manager drop runs at its first update after every load and
fills it with random items; with tas_radar_exo_loot 1 the engine replaces them, after that drop, with exactly
EXPECTED (the AK-74 with a scope and the Walther with empty magazines, 5.45x39 fmj 30+3, 9x19 fmj 20+17 and one each
of the rest).

Installed for the run (cleanup() removes them): the save radarstart.sav as tas_test_exl and the private script
tas_test_exl.ltx (save_name = tas_test_exl), autostarted live by the level script (tas_replayer_level_scripts 1, the
active level scripts of l10_radar switched off). The replayer runs every level script that matches the start point
one after the other, so only one variant is installed at a time: the harness rewrites tas_test_exl.ltx between loads
(on_line hook at "[tas_test] exl switch <variant>"; the replayer compiles its scripts once per game, so the test
then runs tas_replayer_reload before the next load):
	wait  the loot line replaced by a wait: the corpse is not touched.
	take  the user's script unchanged (only save_name).
	look  the loot line replaced by "use;waitPH(3);tas_editor_ui screenshot exoloot_look;waitPH(3);use;".

One game start, menu loads in the order d, a, b, c (tas_radar_exo_loot is set with plain console lines before each load; the harness pins it
to 0 in the configuration):
	a) 1, wait, 3 loads: after each run "tas_editor_dev inventory 10822" lists exactly EXPECTED, the same list every
	   load, and "[tas] radar exo loot: id=10822 released=N spawned=12" is logged exactly once for that load.
	   Both weapons' condition is within 0.76-0.90 (printed; the list comparison ignores ids and condition).
	   X2 (plan 2026-12-03-tas-loot-live-vs-true, the declared change of the true run): in each same-section ammo pair
	   (5.45x39 30+3, 9x19 20+17) the box with the higher id holds the larger count, every load.
	b) 0, wait, 1 load: no "[tas] radar exo loot" line; the corpse's vanilla loot is printed (wpn_val is there).
	c) 1, take: afterwards the corpse holds none of the EXPECTED sections (what is left is printed) and the actor
	   (inventory 0) gained all of them compared with the actor of a wait run (sections and ammo rounds).
	d) 1, look: the back-buffer screenshot of the open loot window, copied out as PNG to SHOT_OUT (TAS_EXOLOOT_SHOTS
	   overrides it).
With 1 the corpse holds nothing but EXPECTED: the engine's hidden bolt (CInventoryOwner::spawn_supplies, never saved)
is released with the rest. With 0 it is part of the vanilla loot.

Control mode (environment TAS_EXOLOOT_CONTROL=1): the same flow with tas_radar_exo_loot 0 for every load. It checks
only that the game ends normally and that no load logs the apply line, and prints the count of engine exception
lines, to tell whether an exception at level unload comes from the switch or from the flow itself.
"""
import os
import re
import shutil
from collections import Counter

NAME = "radar_exo_loot"
ORDER = 99

USER_SAVE = "radarstart"
USER_SCRIPT = "radmain.ltx"
SAVE = "tas_test_exl"				# the installed copy of radarstart and the name of the one script variant
WAIT, TAKE, LOOK = "wait", "take", "look"
CORPSE_ID = 10822					# rad_stalker_dead in radarstart.sav
ACTOR_ID = 0
SHOT_NAME = "exoloot_look"			# tas_editor_ui screenshot -> $screenshots$\tas_test_exoloot_look.tga
CONTROL = os.environ.get("TAS_EXOLOOT_CONTROL", "") == "1"
SHOT_OUT = os.environ.get("TAS_EXOLOOT_SHOTS", os.path.join(os.environ.get("TEMP", "."), "exoloot_shots"))

USE_LINE = "use;mouse1click; cursorX(880); cursorY(960);mouse1click;waitPH(1);use;"
WAIT_LINE = "waitPH(3);"
LOOK_LINE = "use;waitPH(3);tas_editor_ui screenshot %s;waitPH(3);use;" % SHOT_NAME

# (section, extra) of every object the corpse must hold with the switch on; extra is the dump's tail.
EXPECTED = Counter([
	("wpn_ak74", "mag=0 scope=1"),
	("wpn_walther", "mag=0 scope=0"),
	("ammo_5.45x39_fmj", "rounds=30"),
	("ammo_5.45x39_fmj", "rounds=3"),
	("ammo_9x19_fmj", "rounds=20"),
	("ammo_9x19_fmj", "rounds=17"),
	("grenade_rgd5", ""),
	("grenade_f1", ""),
	("medkit", ""),
	("medkit_scientic", ""),
	("antirad", ""),
	("af_electra_flash", ""),
])
EXPECTED_ROUNDS = {"ammo_5.45x39_fmj": 33, "ammo_9x19_fmj": 37}

CONFIG = {
	"tas_replayer": "1",
	"tas_replayer_level_scripts": "1",
	"tas_replayer_level_scripts_early": "1",
	"tas_replayer_saveloaded_default": "0",
	"tas_lockstep": "0",
	"tas_lockstep_auto": "1",
	"tas_lockstep_realtime": "1",
	"tas_stamina_mapswitch": "1",
	"tas_block_real_input": "1",
	"tas_strafebot": "1",
	"tas_strafebot_side": "0",
	"tas_strafebot_kick_margin": "0.0001",
	"tas_strafebot_band_margin": "0.0001",
	"tas_strafebot_nofrontback": "1",
	"tas_strafebot_smoothcam": "1",
	"tas_strafebot_smoothcam_fadetime": "350",
	"tas_strafebot_log": "0",
	"tas_zone_crows": "1",
	"cam_inert": "0.1",
	"g_always_run": "on",
	"g_autopickup": "off",
	"hud_crosshair": "on",
}

# (label, script variant, switch): the runs in order.
RUNS = [
	("look", LOOK, 1),
	("on1", WAIT, 1), ("on2", WAIT, 1), ("on3", WAIT, 1),
	("off1", WAIT, 0),
	("take", TAKE, 1),
]

SWITCH = """@log exl switch %(variant)s
@flush
@wait_ms 3000
tas_replayer_reload
"""

RUN = """%(switch_variant)stas_radar_exo_loot %(switch)d
%(load)s@log exl %(label)s begin
@wait_script_start
@wait_script
@wait_frames 10
tas_editor_dev inventory %(corpse)d
tas_editor_dev inventory %(actor)d
@log exl %(label)s end
@flush
@wait_ms 1500
"""

TEST = """@log exl test begin
@timeout 300
@wait_menu
%(body)stas_radar_exo_loot 0
@log exl test end
@flush
quit
"""

HEADER = re.compile(r"^\[tas_editor\] dev inventory id=(\d+) (?:name=(\S*) count=(\d+)|not found)")
ITEM = re.compile(r"^\s*id=(\d+) section=(\S+) slot=(-?\d+)(?: (.*))?$")
APPLY = re.compile(r"^\[tas\] radar exo loot: id=(\d+) released=(\d+) spawned=(\d+)")


def section(lines, label):
	"""The log lines between "[tas_test] exl <label> begin" and its end."""
	out, inside = [], False
	for line in lines:
		if line.startswith("[tas_test] exl %s begin" % label):
			inside = True
		elif line.startswith("[tas_test] exl %s end" % label):
			return out
		elif inside:
			out.append(line)
	return out


def between(lines, start_label, end_label):
	"""The log lines from "[tas_test] exl <start_label> begin" (excluded) up to the start of end_label's section,
	or the end of the test; the load of a run comes before its begin marker, so a run's apply line falls between
	the previous run's end and its own end."""
	out, inside = [], start_label is None
	for line in lines:
		if start_label is not None and line.startswith("[tas_test] exl %s end" % start_label):
			inside = True
			continue
		if line.startswith("[tas_test] exl %s end" % end_label):
			return out
		if inside:
			out.append(line)
	return out


def dumps(lines):
	"""{owner id: (name, count, [(id, section, slot, extra)])} of the inventory dumps in lines."""
	out, current = {}, None
	for line in lines:
		m = HEADER.match(line)
		if m:
			owner = int(m.group(1))
			current = [] if m.group(2) is not None else None
			out[owner] = (m.group(2), int(m.group(3)) if m.group(3) else -1, current if current is not None else [])
			continue
		m = ITEM.match(line)
		if m and current is not None:
			current.append((int(m.group(1)), m.group(2), int(m.group(3)), (m.group(4) or "").strip()))
			continue
		current = None
	return out


def loot_key(item):
	"""(section, the dump's tail without cond) of one dumped item."""
	_, sect, _, extra = item
	return (sect, " ".join(w for w in extra.split() if not w.startswith("cond=")))


def describe(items):
	return ", ".join("%s%s" % (sect, " [%s]" % extra if extra else "") for _, sect, _, extra in items) or "nothing"


def rounds(items):
	total = Counter()
	for _, sect, _, extra in items:
		m = re.search(r"rounds=(\d+)", extra)
		if m:
			total[sect] += int(m.group(1))
	return total


def script_variant(text, save, replace=None):
	"""The user's script with save_name = save and the loot line replaced (once, exactly)."""
	out = []
	for line in text.splitlines():
		if line.strip().lower().startswith("save_name"):
			line = "save_name = %s" % save
		out.append(line)
	text = "\n".join(out) + "\n"
	if replace is not None:
		if text.count(USE_LINE) != 1:
			raise ValueError("the script %s has %d times %r, not once" % (USER_SCRIPT, text.count(USE_LINE), USE_LINE))
		text = text.replace(USE_LINE, replace)
	return text


def copy_shot(h):
	"""Copies the loot window's screenshot out of the game copy as PNG and removes it there; the PNG's path or None."""
	shot = h.newest_screenshot("tas_test_" + SHOT_NAME)
	if not shot:
		return None
	os.makedirs(SHOT_OUT, exist_ok=True)
	png = os.path.join(SHOT_OUT, "radar_exo_loot_look.png")
	image = h.load_image(shot)
	if image:
		h.write_png(image, png)
	else:
		png = os.path.join(SHOT_OUT, "radar_exo_loot_look.tga")
		shutil.copyfile(shot, png)
	os.remove(shot)
	return png


def run(h, options):
	user_text = h.read_text(os.path.join(h.USER_APPDATA, "tas_scripts", USER_SCRIPT))
	texts = {WAIT: script_variant(user_text, SAVE, WAIT_LINE), TAKE: script_variant(user_text, SAVE),
		LOOK: script_variant(user_text, SAVE, LOOK_LINE)}
	h.install_user_save(USER_SAVE, SAVE)
	h.install_appdata_script(SAVE + ".ltx", texts[RUNS[0][1]])
	h.hide_level_scripts("l10_radar")
	body, hooks, installed = [], {}, RUNS[0][1]
	for i, (label, variant, switch) in enumerate(RUNS):
		if CONTROL:
			switch = 0
		load = ("start server(%s/single/alife/load) client(localhost)\n" if i == 0 else "load %s\n@wait_frames 5\n") % SAVE
		switch_variant = ""
		if variant != installed:
			switch_variant = SWITCH % {"variant": variant}
			hooks["[tas_test] exl switch %s" % variant] = (lambda v=variant: h.install_appdata_script(SAVE + ".ltx", texts[v]))
			installed = variant
		body.append(RUN % {"switch_variant": switch_variant, "switch": switch, "load": load, "label": label,
			"corpse": CORPSE_ID, "actor": ACTOR_ID})
	h.install_test(NAME, TEST % {"body": "".join(body)})
	h.write_config(CONFIG, NAME)
	shots = {}
	hooks["[tas_test] exl look end"] = lambda: shots.update(png=copy_shot(h))
	result = h.run_game(2400, on_line=hooks)
	if "png" not in shots or not shots["png"]:
		shots["png"] = copy_shot(h)
	for path in [h.newest_screenshot("tas_test_" + SHOT_NAME)]:
		if path:
			os.remove(path)
	problem = h.run_problem(result)
	checks = [(not problem, "the game run ends normally: %s" % (problem or "log %s" % result.log_copy))]
	for line in result.log_lines:
		if line.startswith(("[tas] radar exo loot", "[tas_test] exl", "! ", "[error]", "FATAL")):
			h.note(line)

	if CONTROL:
		applies = [line for line in result.log_lines if APPLY.match(line)]
		exceptions = [line for line in result.log_lines if line.startswith("! exception")]
		h.note("control: %d exception lines %s" % (len(exceptions), exceptions))
		checks.append((not applies, "control: no \"[tas] radar exo loot\" line with the switch at 0 on every load (%s)"
			% (applies or "none")))
		return checks

	previous = None
	runs = {}
	for label, save, switch in RUNS:
		lines = section(result.log_lines, label)
		applies = [APPLY.match(line) for line in between(result.log_lines, previous, label) if APPLY.match(line)]
		runs[label] = (dumps(lines), applies, lines)
		previous = label

	# a) on: exactly the set, the same every load, one apply line per load.
	lists = []
	for label in ("on1", "on2", "on3"):
		inv, applies, lines = runs[label]
		corpse = inv.get(CORPSE_ID)
		items = corpse[2] if corpse else []
		got = Counter(loot_key(item) for item in items)
		h.note("%s: corpse %s" % (label, describe(items)))
		weapons = [item for item in items if item[1].startswith("wpn_")]
		ok = corpse is not None and corpse[1] == len(items) and got == EXPECTED
		checks.append((ok, "%s: the corpse holds exactly the fixed set (%d objects%s)" % (label, len(items),
			"" if ok else "; missing %s; extra %s" % (dict(EXPECTED - got), dict(got - EXPECTED)))))
		ok = len(applies) == 1 and int(applies[0].group(1)) == CORPSE_ID and int(applies[0].group(3)) == sum(EXPECTED.values())
		checks.append((ok, "%s: one \"[tas] radar exo loot\" line for the load with id=%d spawned=%d (%s)" % (label, CORPSE_ID,
			sum(EXPECTED.values()), [m.group(0) for m in applies] or "none")))
		h.note("%s: weapons %s" % (label, [(sect, extra) for _, sect, _, extra in weapons]))
		conds = [(sect, float(m.group(1))) for _, sect, _, extra in weapons for m in [re.search(r"cond=([0-9.]+)", extra)] if m]
		h.note("%s: weapon conditions %s" % (label, conds))
		ok = len(conds) == 2 and all(0.755 <= c <= 0.905 for _, c in conds)
		checks.append((ok, "%s: both weapons' condition within 0.76-0.90 (%s)" % (label, conds)))
		lists.append(sorted(loot_key(item) for item in items))
		boxes = {}
		for item_id, sect, _, extra in items:
			m = re.search(r"rounds=(\d+)", extra)
			if sect.startswith("ammo_") and m:
				boxes.setdefault(sect, []).append((item_id, int(m.group(1))))
		pairs = []
		ok = len(boxes) == 2
		for sect, got_boxes in sorted(boxes.items()):
			got_boxes.sort()
			pairs.append("%s %s" % (sect, " < ".join("id %d:%d" % b for b in got_boxes)))
			ok = ok and len(got_boxes) == 2 and got_boxes[1][1] > got_boxes[0][1]
		checks.append((ok, "%s: X2, the higher id of each same-section ammo pair holds the larger count (%s)" % (label,
			"; ".join(pairs) or "no ammo")))
	checks.append((lists[0] == lists[1] == lists[2] and bool(lists[0]), "on1..on3: the three loads give the identical list"
		" (sections, rounds, magazines, scope; ids and condition ignored)"))

	# b) off: vanilla.
	for label in ("off1",):
		inv, applies, lines = runs[label]
		corpse = inv.get(CORPSE_ID)
		items = corpse[2] if corpse else []
		h.note("%s (switch 0, vanilla): corpse %s" % (label, describe(items)))
		checks.append((not applies, "%s: no \"[tas] radar exo loot\" line with the switch at 0 (%s)" % (label,
			[m.group(0) for m in applies] or "none")))
		checks.append((corpse is not None and any(item[1] == "wpn_val" for item in items),
			"%s: the corpse holds the vanilla loot (wpn_val is there; %d objects)" % (label, len(items))))

	# c) take: the corpse is empty of the set, the actor gained it.
	inv, applies, lines = runs["take"]
	corpse = inv.get(CORPSE_ID)
	left = corpse[2] if corpse else []
	h.note("take: the corpse keeps %s" % describe(left))
	listed = set(sect for sect, _ in EXPECTED)
	stays = [item for item in left if item[1] in listed]
	checks.append((corpse is not None and not stays, "take: the corpse holds none of the fixed set's sections afterwards (%s)"
		% (describe(stays) if stays else "ok")))
	checks.append((corpse is not None and corpse[1] == 0, "take: the corpse is empty afterwards (%s)" % describe(left)))
	checks.append((len(applies) == 1, "take: one \"[tas] radar exo loot\" line for the load (%s)" % ([m.group(0) for m in applies] or "none")))
	before = runs["on3"][0].get(ACTOR_ID)
	after = inv.get(ACTOR_ID)
	if before is None or after is None:
		checks.append((False, "take: the actor dumps of on3 and take are there (%s, %s)" % (before is not None, after is not None)))
	else:
		gained = Counter(item[1] for item in after[2]) - Counter(item[1] for item in before[2])
		lost = Counter(item[1] for item in before[2]) - Counter(item[1] for item in after[2])
		want = Counter(sect for sect, _ in EXPECTED.elements())
		round_gain = rounds(after[2]) - rounds(before[2])
		h.note("take: actor gained %s, lost %s, rounds gained %s" % (dict(gained), dict(lost), dict(round_gain)))
		ok = gained == want and not lost and all(round_gain.get(s, 0) == n for s, n in EXPECTED_ROUNDS.items())
		checks.append((ok, "take: the actor gained exactly the fixed set's objects and 33 + 37 rounds"))
		weapons = [item for item in after[2] if item[1] in ("wpn_ak74", "wpn_walther") and item[0] not in set(i[0] for i in before[2])]
		h.note("take: the actor's new weapons %s" % [(sect, extra) for _, sect, _, extra in weapons])

	# d) look: the screenshot.
	inv, applies, lines = runs["look"]
	checks.append((len(applies) == 1, "look: one \"[tas] radar exo loot\" line for the load (%s)" % ([m.group(0) for m in applies] or "none")))
	checks.append((bool(shots.get("png")), "look: the loot window's screenshot is copied out (%s)" % (shots.get("png") or "none")))
	return checks
