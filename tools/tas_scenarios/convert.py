"""A gate becomes a timer, a timer a gate (plan 3 Task 24, spec 11.4, X17): the route's timing and the
path stay as they were.

One game start. The project is tools/tas_tests/scripts/tas_test_base.ltx (the session scenarios'
default script on the harness's copy of the cnpptower save). Node 3 is "waitPH(10); jump" (the
actor runs again since tick 40). The test file:
- opens the project and prints the dump (every node with its tick) and the path's hash;
- "tas_editor_convert 3": the timer becomes a gate where the actor is on its tick; dump, hash, text;
- "tas_editor_convert 3" again: the gate becomes a timer with the count that resolves on its tick;
  dump, hash, text;
- "tas_editor_undo": one step back gives the gate; hash, text;
- (Q3 of play test 2) "tas_editor_jump_add 3 plain 4": a jump after the gate; dump, hash, text;
  "tas_editor_convert 3": the gate before the jump becomes a timer; dump, hash, text;
  "tas_editor_convert 3" again: the timer before the jump becomes a gate again; dump, hash, text;
- closes with discard (the session's recovery copy is removed).

Checks:
- "a timer becomes a gate on its tick": the converted wait is a zone(...), every node keeps its tick
  and the path hash is the one before.
- "a gate becomes a timer on its tick": the wait is waitPH(10) again, every node keeps its tick, the
  hash is the one before.
- "the conversion is one undo step": after one undo the wait is the gate of the first conversion and
  the hash is the one before.
- "a gate before a jump converts to a timer on its tick" and "a timer before a jump converts back to a
  gate on its tick": with a jump after node 3 the wait is waitPH(10), then a zone(...), every node
  keeps its tick and the path hash is the one of the script with the jump.
Each check also wants both "convert node 3 to ..." lines of the command.
"""
import os
import re

NAME = "convert"
ORDER = 97

NODE = 3

TEST = """@log convert begin
@timeout 240
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
@log convert step before
tas_editor_dump
tas_editor_hash
tas_editor_convert %(node)d
@wait editor edit
@log convert step to_gate
tas_editor_dump
tas_editor_hash
tas_editor_text
tas_editor_convert %(node)d
@wait editor edit
@log convert step to_timer
tas_editor_dump
tas_editor_hash
tas_editor_text
tas_editor_undo
@wait editor edit
@log convert step undo
tas_editor_dump
tas_editor_hash
tas_editor_text
tas_editor_jump_add %(node)d plain 4
@wait editor edit
@log convert step jumped
tas_editor_dump
tas_editor_hash
tas_editor_text
tas_editor_convert %(node)d
@wait editor edit
@log convert step jump_timer
tas_editor_dump
tas_editor_hash
tas_editor_text
tas_editor_convert %(node)d
@wait editor edit
@log convert step jump_gate
tas_editor_dump
tas_editor_hash
tas_editor_text
@log convert step end
tas_editor_close discard
@wait_menu
@log convert end
@flush
quit
""" % {"node": NODE}

NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=(-?\d+) tick=(-?\d+) text=(.*)$")
HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=([0-9A-F]{8})$")
CONVERT_LINE = re.compile(r"^\[tas_editor\] convert node (\d+) to (.*)$")


def steps(result):
	"""{step: [lines]} between the "convert step" markers."""
	out, current = {}, None
	for line in result.log_lines:
		if line.startswith("[tas_test] convert step "):
			current = line[len("[tas_test] convert step "):].strip()
			out[current] = []
		elif current is not None:
			out[current].append(line)
	return out


def facts(lines):
	"""(node ticks {node: tick}, (ticks, hash) or None, text lines, wait text of NODE or None)."""
	ticks, wait = {}, None
	for line in lines:
		m = NODE_LINE.match(line)
		if m:
			ticks[int(m.group(1))] = int(m.group(3))
			if int(m.group(1)) == NODE:
				wait = m.group(4)
	hashes = [m.groups() for m in (HASH_LINE.match(line) for line in lines) if m]
	text = [line for line in lines if line.startswith("[tas_editor] text| ")]
	return ticks, hashes[-1] if hashes else None, text, wait


def run(h, options):
	h.install_appdata_script("tas_test_base.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test("convert", TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, "convert")
	result = h.run_game(240)
	problem = h.run_problem(result)
	by_step = steps(result)
	before = facts(by_step.get("before", []))
	gate = facts(by_step.get("to_gate", []))
	timer = facts(by_step.get("to_timer", []))
	undo = facts(by_step.get("undo", []))
	jumped = facts(by_step.get("jumped", []))
	jump_timer = facts(by_step.get("jump_timer", []))
	jump_gate = facts(by_step.get("jump_gate", []))
	converts = [m.group(2) for m in (CONVERT_LINE.match(line) for line in result.log_lines) if m]
	errors = [line for line in result.log_lines if line.startswith("[tas_editor] error")]
	h.note("before: hash %s, node %d %s; converts %s" % (before[1], NODE, before[3], converts))
	checks = []

	def judge(text, state, wait_ok, wanted):
		if problem or errors:
			return (False, "%s: %s" % (text, problem or "; ".join(errors)))
		ticks, digest, lines, wait = state
		ok = (len(converts) == 4 and bool(before[0]) and ticks == before[0] and digest is not None and digest == before[1]
			and wait is not None and wait_ok(wait))
		detail = "conversions %s, node %d is %s, hash %s (before %s), node ticks %s" % (converts, NODE, wait, digest, before[1],
			"equal" if ticks == before[0] else "%s against %s" % (sorted(ticks.items()), sorted(before[0].items())))
		return (ok, "%s (%s)" % (text, detail) if ok else "%s: wanted %s; %s" % (text, wanted, detail))

	checks.append(judge("a timer becomes a gate on its tick", gate, lambda w: w.startswith("zone("), "a zone"))
	checks.append(judge("a gate becomes a timer on its tick", timer, lambda w: w == "waitPH(10)", "waitPH(10)"))
	first_gate = gate[3]
	checks.append(judge("the conversion is one undo step", undo, lambda w: w == first_gate, "the gate %s" % first_gate))

	def judge_jump(text, state, wait_ok, wanted):
		if problem or errors:
			return (False, "%s: %s" % (text, problem or "; ".join(errors)))
		ticks, digest, lines, wait = state
		ok = (len(converts) == 4 and bool(jumped[0]) and ticks == jumped[0] and digest is not None and digest == jumped[1]
			and wait is not None and wait_ok(wait))
		detail = "conversions %s, node %d is %s, hash %s (with the jump %s), node ticks %s" % (converts, NODE, wait, digest, jumped[1],
			"equal" if ticks == jumped[0] else "%s against %s" % (sorted(ticks.items()), sorted(jumped[0].items())))
		return (ok, "%s (%s)" % (text, detail) if ok else "%s: wanted %s; %s" % (text, wanted, detail))

	checks.append(judge_jump("a gate before a jump converts to a timer on its tick", jump_timer, lambda w: w == "waitPH(10)", "waitPH(10)"))
	checks.append(judge_jump("a timer before a jump converts back to a gate on its tick", jump_gate, lambda w: w.startswith("zone("), "a zone"))
	return checks
