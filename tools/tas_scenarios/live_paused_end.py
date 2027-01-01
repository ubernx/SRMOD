"""A live run ends in the script's pause as the prediction does (design
2026-11-25-tas-pulses-keep-prediction, 10).

One game start with "tas_editor_stall_seconds 2" (a stall of 200 paused frames) and four projects on
the test base save, each opened, dumped, verified (the fast live run, which has to end by itself: the
test file's timeout is 90 s, and a hang shows as a timeout line that fails every check) and dumped
again. The projects:
- tas_test_lpause_stall "+forward; waitPH(10); pause; waitPH(5)": the game stays paused, the
  prediction ends at a stall horizon, and the live run ends on the same paused frame.
- tas_test_lpause_end "+forward; waitPH(10); -forward; pause": the program finishes on its pause tick;
  the live run ends with "the script ends while the game is paused". A second, real-time live run
  ends the same way.
- tas_test_lpause_end2 "+forward; waitPH(10); -forward; pause; waitMS(100)": the program finishes on
  a paused frame; same end.
- tas_test_lpause_qsave "+forward; waitPH(10); pause; waitMS(300); quicksave; waitMS(300); pause;
  waitPH(10); -forward; waitPH(5)": the quicksave comes on a paused frame; the live run stops before
  it on a paused frame after the pause tick P (P+1 ticks).
Checks (N is the prediction's tick count, P the tick of node 1 of the qsave project):
- stall, end, end2: the prediction's reason and the "live ended" line carry the same words and N
  ticks; after the live run the verdict is VERIFIED to N-1 ("prediction ends at tick N-1") with the
  same ticks and hash as before; the real-time run of "end" ends the same way.
- qsave: the prediction has horizon end; among the samples 0 to 29 only sample P+1 has item=quicksave,
  with the notice bit 0x20000, and sample P has no item; the live run ends "stopped before
  'quicksave'" with P+1 ticks; the verdict is NEVER with the reason "live run stopped before
  'quicksave' at tick P: agrees to tick P", and the ticks and hash are those of the first dump.
"""
import re

NAME = "live_paused_end"
ORDER = 94

HEAD = ("; live_paused_end (tools/tas_scenarios/live_paused_end.py): a script that ends in the game's pause.\n\n"
	"[script_stats]\nscript_type = default\nsave_name = tas_test_base\n\n[script_event]\n")

# (label, project, body, sample ticks dumped, a real-time live run after the verify)
PROJECTS = (
	("stall", "tas_test_lpause_stall", "+forward\nwaitPH(10)\npause\nwaitPH(5)\n", False, False),
	("end", "tas_test_lpause_end", "+forward\nwaitPH(10)\n-forward\npause\n", False, True),
	("end2", "tas_test_lpause_end2", "+forward\nwaitPH(10)\n-forward\npause\nwaitMS(100)\n", False, False),
	("qsave", "tas_test_lpause_qsave",
		"+forward\nwaitPH(10)\npause\nwaitMS(300)\nquicksave\nwaitMS(300)\npause\nwaitPH(10)\n-forward\nwaitPH(5)\n", True, False),
)
SAMPLE_TICKS = 30
NOTICE_ITEM_NO_EFFECT = 1 << 17   # eNoticeItemNoEffect (TasEdWorld.h)


def test_text():
	lines = ["@log lpause begin", "@timeout 90", "@wait_menu", "tas_editor_stall_seconds 2"]
	for label, project, _, samples, realtime in PROJECTS:
		lines += ["tas_editor_open " + project, "@wait editor edit", "@log lpause %s begin" % label, "tas_editor_dump"]
		if samples:
			lines += ["tas_editor_sample %d" % tick for tick in range(SAMPLE_TICKS)]
		lines += ["tas_editor_verify", "@wait editor edit", "tas_editor_dump"]
		if realtime:
			lines += ["tas_editor_live realtime", "@wait editor edit", "tas_editor_dump"]
		lines += ["@log lpause %s end" % label, "tas_editor_close", "@wait_menu"]
	lines += ["@log lpause end", "@flush", "quit"]
	return "\n".join(lines) + "\n"


PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=(\S+) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=(-?\d+)$")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=(-?\d+) tick=(-?\d+) text=(.*)$")
STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) .* item=(\S+) notices=([0-9a-f]+)$")
LIVE_ENDED = re.compile(r"^\[tas_editor\] live ended: (.*) ticks=(\d+) wall_ms=\d+ paced_ticks=\d+$")


def section(lines, label):
	"""The log lines between "[tas_test] lpause <label> begin" and its end."""
	out, inside = [], False
	for line in lines:
		if line.startswith("[tas_test] lpause %s begin" % label):
			inside = True
		elif line.startswith("[tas_test] lpause %s end" % label):
			return out
		elif inside:
			out.append(line)
	return out


def dumps(lines):
	"""One dict per dump of a section: state, path fields, verify fields, nodes (tick by index)."""
	out, current = [], None
	for line in lines:
		m = STATE_LINE.match(line)
		if m:
			current = {"state": m.group(1), "nodes": {}}
			out.append(current)
			continue
		if current is None:
			continue
		m = PATH_LINE.match(line)
		if m:
			current.update(ticks=int(m.group(1)), hash=m.group(2), status=m.group(3), horizon=m.group(4),
				horizon_tick=int(m.group(5)), reason=m.group(6))
		m = VERIFY_LINE.match(line)
		if m:
			current.update(verify=m.group(1), verify_tick=int(m.group(2)), verify_reason=m.group(3))
		m = NODE_LINE.match(line)
		if m:
			current["nodes"][int(m.group(1))] = int(m.group(3))
	return out


def ended_lines(lines):
	return [m for m in (LIVE_ENDED.match(line) for line in lines) if m]


def run(h, options):
	h.install_saves({"tas_test_base": "cnpptower"})
	for _, project, body, _, _ in PROJECTS:
		h.install_appdata_script(project + ".ltx", HEAD + body)
	h.install_test("live_paused_end", test_text())
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "0",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
		"tas_editor_verify_pace": "fast",
	}, "live_paused_end")
	result = h.run_game(420)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	checks = []

	def common(label, words, expect_ended):
		"""The two checks of a project that ends on its own words; returns its dumps."""
		lines = section(result.log_lines, label)
		found = dumps(lines)
		ended = ended_lines(lines)
		d1 = found[0] if len(found) > 0 else {}
		text = "%s: the live run ends with '%s' on the prediction's last tick" % (label, words)
		ok = (not problem and len(found) >= 2 and len(ended) == expect_ended and d1.get("reason") == words
			and all(m.group(1) == words and int(m.group(2)) == d1.get("ticks") for m in ended))
		checks.append((ok, "%s (%s; %s)" % (text, d1.get("reason"), [m.group(0) for m in ended]) if ok
			else "%s: %s" % (text, problem or "%d dumps, reason %s, ended %s" % (len(found), d1.get("reason"), [m.group(0) for m in ended]))))
		d2 = found[1] if len(found) > 1 else {}
		n = d1.get("ticks", 0)
		text = "%s: the verdict is VERIFIED to the prediction's last tick" % label
		ok = (not problem and d2.get("state") == "edit" and d2.get("verify") == "VERIFIED" and d2.get("verify_tick") == n - 1
			and d2.get("verify_reason") == "prediction ends at tick %d" % (n - 1) and d2.get("ticks") == n and d2.get("hash") == d1.get("hash"))
		checks.append((ok, "%s (%s)" % (text, d2) if ok else "%s: %s" % (text, problem or d2)))
		return found

	found = common("stall", "the game stays paused", 1)
	d = found[0] if found else {}
	text = "stall: the prediction ends at a stall horizon"
	ok = not problem and d.get("horizon") == "stall"
	checks.append((ok, "%s (%s)" % (text, d.get("horizon")) if ok else "%s: %s" % (text, problem or d)))

	common("end", "the script ends while the game is paused", 2)
	common("end2", "the script ends while the game is paused", 1)

	lines = section(result.log_lines, "qsave")
	found = dumps(lines)
	ended = ended_lines(lines)
	d1 = found[0] if len(found) > 0 else {}
	d2 = found[1] if len(found) > 1 else {}
	p = d1.get("nodes", {}).get(1, -1)
	samples = {}
	for line in lines:
		m = SAMPLE_LINE.match(line)
		if m:
			samples[int(m.group(1))] = (m.group(2), int(m.group(3), 16))
	quick = sorted(t for t, v in samples.items() if v[0] == "quicksave")
	text = "qsave: the quicksave lands on the tick after the pause's sample, with the notice"
	ok = (not problem and p >= 0 and d1.get("horizon") == "end" and quick == [p + 1]
		and bool(samples[p + 1][1] & NOTICE_ITEM_NO_EFFECT) and samples.get(p, ("?", 0))[0] == "-")
	checks.append((ok, "%s (P=%d, %s)" % (text, p, d1.get("horizon")) if ok
		else "%s: %s" % (text, problem or "P=%d horizon %s quicksave samples %s sample P %s" % (p, d1.get("horizon"), quick, samples.get(p)))))
	text = "qsave: the live run stops before the quicksave with P+1 ticks (its last tick the pause's)"
	ok = (not problem and p >= 0 and len(ended) == 1 and ended[0].group(1) == "stopped before 'quicksave'" and int(ended[0].group(2)) == p + 1)
	checks.append((ok, "%s (%s)" % (text, ended[0].group(0)) if ok else "%s: %s" % (text, problem or [m.group(0) for m in ended])))
	text = "qsave: the verdict stays NEVER with the break tick, over the same path"
	ok = (not problem and p >= 0 and d2.get("state") == "edit" and d2.get("verify") == "NEVER"
		and d2.get("verify_reason") == "live run stopped before 'quicksave' at tick %d: agrees to tick %d" % (p, p)
		and d2.get("ticks") == d1.get("ticks") and d2.get("hash") == d1.get("hash"))
	checks.append((ok, "%s (%s)" % (text, d2) if ok else "%s: %s" % (text, problem or d2)))
	return checks
