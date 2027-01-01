"""The frozen world simulates the actor alone and changes nothing it predicts (Task 7 of plan 1,
spec 7.3, 14, 21.3 W1 to W4, K8).

The test file tools/tas_tests/frozen_world.txt is a template, as in time_control: the scenario
puts the dev host commands (console "tas_editor_dev") into it. "tas_editor_dev frozen 1" freezes
the world from the tick on which the replayer program starts until it ends, "tas_editor_dev frozen 0"
leaves it live and counts the same; at its end the dev host prints "[tas_editor] dev frozen
ticks=<n> lua_suppressed=<n> events_dropped=<n> notices=<hex> sched_skipped=<n> objects_skipped=<n>
ph_skipped=<n> others_updated=<n> lua=<binder>/<tasks>/<conditions>/<borders>/<effectors>/<items>/<use>"
(lua_suppressed is the sum of the seven per-gate counts).

Per autostart mode, each run in its own game start after a full load of tas_test_cnpp with the
baseline script (tools/tas_tests/scripts/main_base.ltx as main.ltx):
- live: "tas_editor_dev frozen 0"; trace fw_live.
- frozen: "tas_editor_dev frozen 1"; trace fw_frozen.
- frozen_fast: frozen, and "tas_editor_dev ticks 8": eight frozen ticks per frame; trace fw_frozen_fast.
The frozen traces must be identical to the live one. The counters fail the scenario when a gate does
nothing: in both frozen runs ticks, sched_skipped, objects_skipped, ph_skipped and lua_suppressed
are above zero and others_updated (scheduler updates of objects other than the actor) is zero; in
the live run sched_skipped, objects_skipped, ph_skipped and lua_suppressed are zero and
others_updated is above zero. Per Lua gate, the frozen runs need the gates that every frozen tick
hits above zero: the actor's script binder, its task manager and its condition callbacks (LUA_EVERY_TICK);
the live run needs all seven at zero. The border, effector, item (taken, dropped, used) and use-key
gates are not reached by this test script (the actor never crosses a level border, has no script
effector ending, takes, drops or uses nothing and presses no use key): they are not required here.

Then the determinism fall script (main_fall.ltx; the actor is moved 6 m up when the script starts
and takes fall damage) live and frozen, early mode off: the traces must be identical, the health
word of the @actor line printed in the frame of the script's end equal, and below 1.0 in both.
"""
import os
import re
import struct

NAME = "frozen_world"
ORDER = 70

FROZEN_LINE = re.compile(r"^\[tas_editor\] dev frozen ticks=(\d+) lua_suppressed=(\d+) events_dropped=(\d+) notices=([0-9a-fA-F]+)"
	r" sched_skipped=(\d+) objects_skipped=(\d+) ph_skipped=(\d+) others_updated=(\d+)"
	r" lua=(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)/(\d+)$")

FROZEN_FIELDS = ("ticks", "lua_suppressed", "events_dropped", "notices", "sched_skipped", "objects_skipped",
	"ph_skipped", "others_updated", "lua_binder", "lua_tasks", "lua_conditions", "lua_borders",
	"lua_effectors", "lua_items", "lua_use")

LUA_GATES = ("lua_binder", "lua_tasks", "lua_conditions", "lua_borders", "lua_effectors", "lua_items", "lua_use")
LUA_EVERY_TICK = ("lua_binder", "lua_tasks", "lua_conditions")

HEALTH_WORD = re.compile(r"\bhealth=([0-9A-F]{8})\b")

RUNS = (
	# (name, trace, setup lines)
	("live", "fw_live", "tas_editor_dev frozen 0"),
	("frozen", "fw_frozen", "tas_editor_dev frozen 1"),
	("frozen_fast", "fw_frozen_fast", "tas_editor_dev frozen 1\ntas_editor_dev ticks 8"),
)

FALL_RUNS = (
	("fall_live", "fw_fall_live", "tas_editor_dev frozen 0"),
	("fall_frozen", "fw_fall_frozen", "tas_editor_dev frozen 1"),
)


def test_text(template, trace, setup, during):
	text = template.replace("tas_trace TRACE", "tas_trace " + trace)
	text = text.replace(";SETUP", setup or ";")
	return text.replace(";DURING", during or ";")


def frozen_lines(result):
	"""A dict of the FROZEN_FIELDS of every dev frozen line of a run."""
	found = []
	for line in result.lines("[tas_editor] dev frozen ticks="):
		match = FROZEN_LINE.match(line)
		if match:
			values = [int(v, 16) if name == "notices" else int(v) for name, v in zip(FROZEN_FIELDS, match.groups())]
			found.append(dict(zip(FROZEN_FIELDS, values)))
	return found


def counter_problems(name, result, frozen):
	"""What the counters of a run say against a working freeze (frozen) or a live world."""
	lines = frozen_lines(result)
	if len(lines) != 1:
		return ["%s run: %d dev frozen lines, wanted 1" % (name, len(lines))]
	c = lines[0]
	problems = []
	if c["ticks"] == 0:
		problems.append("%s run: ticks=0" % name)
	for field in ("sched_skipped", "objects_skipped", "ph_skipped", "lua_suppressed"):
		if frozen and c[field] == 0:
			problems.append("%s run: %s=0" % (name, field))
		if not frozen and c[field] != 0:
			problems.append("%s run: %s=%d in a live world" % (name, field, c[field]))
	if sum(c[g] for g in LUA_GATES) != c["lua_suppressed"]:
		problems.append("%s run: per-gate Lua counts do not add up to lua_suppressed" % name)
	for field in LUA_GATES:
		if frozen and field in LUA_EVERY_TICK and c[field] == 0:
			problems.append("%s run: %s=0" % (name, field))
		if not frozen and c[field] != 0:
			problems.append("%s run: %s=%d in a live world" % (name, field, c[field]))
	if frozen and c["others_updated"] != 0:
		problems.append("%s run: others_updated=%d in a frozen world" % (name, c["others_updated"]))
	if not frozen and c["others_updated"] == 0:
		problems.append("%s run: others_updated=0 in a live world" % name)
	return problems


def health_value(word):
	return struct.unpack("<f", struct.pack("<I", int(word, 16)))[0]


def health_words(result):
	words = []
	for line in result.lines("[tas_test] actor "):
		match = HEALTH_WORD.search(line)
		if match:
			words.append(match.group(1))
	return words


def play(h, template, test, trace, setup, during, early):
	h.install_test(test, test_text(template, trace, setup, during))
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": early,
		"tas_strafebot": "0",
	}, test)
	h.keep_trace(trace, "stale")
	result = h.run_game()
	for line in result.lines("[tas_editor] dev frozen"):
		h.note("%s: %s" % (test, line))
	return result, h.keep_trace(trace, test)


def run(h, options):
	h.install_saves({"tas_test_cnpp": "cnpptower"})
	template = h.read_text(os.path.join(h.TESTS_DIR, "frozen_world.txt"))
	checks = []

	h.install_scripts({"main.ltx": os.path.join(h.TESTS_DIR, "scripts", "main_base.ltx")})
	for early in h.early_modes(options, "both"):
		results = {}
		traces = {}
		for name, trace, setup in RUNS:
			results[name], traces[name] = play(h, template, "frozen_world_%s_early%s" % (name, early), trace, setup, "", early)
		prefix = "frozen_world early=%s " % early
		for name, text in (("frozen", "frozen == live"), ("frozen_fast", "frozen fast == live")):
			text = prefix + text
			problems = [p for p in (h.run_problem(results[name]), h.run_problem(results["live"])) if p]
			if not problems and not results[name].lines("[tas_replayer] script finished"):
				problems.append("the script did not finish")
			if problems:
				checks.append((False, "%s: %s" % (text, "; ".join(problems))))
				continue
			ok, line = h.identical_traces(traces[name], traces["live"])
			checks.append((ok, "%s (%s)" % (text, line) if ok else "%s: %s" % (text, line)))
		text = prefix + "counters"
		problems = []
		for name in ("live", "frozen", "frozen_fast"):
			problems += counter_problems(name, results[name], name != "live")
		checks.append((not problems, text if not problems else "%s: %s" % (text, "; ".join(problems))))

	h.install_scripts({"main.ltx": os.path.join(h.TESTS_DIR, "scripts", "main_fall.ltx")})
	healths = {}
	fall_traces = {}
	problems = []
	for name, trace, setup in FALL_RUNS:
		result, fall_traces[name] = play(h, template, "frozen_world_" + name, trace, setup, "@wait_script_start\n@move_up 6", "0")
		problem = h.run_problem(result)
		if problem:
			problems.append("%s: %s" % (name, problem))
		words = health_words(result)
		if len(words) != 1:
			problems.append("%s: %d @actor lines, wanted 1" % (name, len(words)))
		else:
			healths[name] = words[0]
		if not problem and not result.lines("[tas_replayer] script finished"):
			problems.append("%s: the script did not finish" % name)
		problems += counter_problems(name, result, name == "fall_frozen")
	text = "frozen_world fall frozen == live, damage taken"
	if not problems and healths["fall_live"] != healths["fall_frozen"]:
		problems.append("health live %s, frozen %s" % (healths["fall_live"], healths["fall_frozen"]))
	if not problems:
		for name in ("fall_live", "fall_frozen"):
			if not health_value(healths[name]) < 1.0:
				problems.append("%s: no damage, health %s" % (name, healths[name]))
	if not problems:
		ok, line = h.identical_traces(fall_traces["fall_frozen"], fall_traces["fall_live"])
		if not ok:
			problems.append(line)
		else:
			text = "%s (%s)" % (text, line)
	if not problems:
		h.note("frozen_world fall: health word %s" % healths["fall_live"])
	checks.append((not problems, text if not problems else "%s: %s" % (text, "; ".join(problems))))
	return checks
