"""Past the horizon: advancing the world and the live prediction (Task 9 of plan 3, spec 7.6, 7.7,
W7, W9, W10; fix round 1 of its review).

The project tas_test_advance (written by this scenario, save tas_test_base) is "+forward; waitPH(30);
snd_volume_music 0; waitPH(30); +jump; airborne(); -jump; ground(); -forward". The brief's console
line "g_god on" does not exist in this build ("Unknown command"); "snd_volume_music 0" does, is not on
the frozen world's allow list (so the frozen prediction stops before it), is not on the live run's stop
list, and only sets the volume of the music: nothing the actor, the world or a save holds. Two more
texts: "after" (a waitPH(10) between ground() and -forward: changed after the epoch) and "before" (the
first waitPH(30) is waitPH(25): changed before it).

Game starts 1 and 2, outside the editor: the project, then the "after" text, each as the only default
script of the save, traced to its end.

Game start 3, the editor (early start mode 0); the music volume is set to 0.5 first:
- open tas_test_advance, dump, the music volume [horizon at the item: horizon=item reason=console:
  snd_volume_music 0, world epoch=0, no live sample, the volume still 0.5];
- "tas_editor_advance 2" (node 2, the wait after the item), dump, the volume, export [advanced
  prediction == outside replay: status=PREDICTED horizon=end, "world epoch=<e>" with e the tick after
  node 2's tick, the line "advanced: the world is frozen again at tick <e>", and the exported trace
  equals the outside replay] [the item ran in the advanced world: the volume is 0] [the samples are
  marked: bit 1 on the samples 0 to e-1 and on no other, bit 2 on the samples e to the end];
- load_text "after", dump, export [an edit after the epoch goes by checkpoint: a restore at or after the
  epoch for a changed tick at or after it, no leave, the epoch unchanged, the live samples kept, and the
  export equals the outside replay of the "after" text];
- "tas_editor_seek 5", dump [leaving the advanced world: "the advanced world was left", world epoch=0,
  the item horizon back, playhead 5];
- the base text again, advance 2, load_text "before", dump [an edit before the epoch leaves: one leave
  line "an edit at tick ...", world epoch=0, the item horizon back];
- the base text again, advance 2, "tas_editor_reset", wait for the boot, load_text "before" while it
  boots, dump [an edit before the epoch during a boot leaves: the same, and the boot is not frozen again
  at an epoch];
- the base text again, advance 2; seek to the end; "tas_editor_selftest fault body.pos+=0.001 10";
  seek 110, dump [a checkpoint mismatch in an advanced world leaves it: one mismatch line, "the advanced
  world was left" after it, mismatches=1 enabled=1, world epoch=0, the item horizon back];
- advance 2; "tas_editor_prediction live", dump [frozen to live in an advanced world leaves it: one
  leave line, a "live ended" line, world epoch=0, prediction=live, every sample live, no checkpoint];
  "tas_editor_prediction frozen", dump [live to frozen: the path simulated anew from a reload, no "live
  ended" line, prediction=frozen, the item horizon, no live sample, checkpoints again];
- advance 2; "tas_editor_checkpoints 0"; load_text "after", dump [an edit after the epoch that no
  checkpoint serves leaves the advanced world: one leave line "an edit no checkpoint serves", world
  epoch=0, the item horizon back, no freeze]; checkpoints on, the base text again;
- advance 2; "tas_editor_limit 40"; reset (a reload of the advanced world whose live part ends at the
  work-range end, before the epoch; <t> is the tick the world then stands at), dump [a live part that
  ends before the epoch freezes the world where it ended: "the epoch tick <e> is dropped: the live part
  ended at tick <t>", "advanced: the world is frozen again at tick <t>", world epoch=<t>,
  prediction=frozen, the horizon at the limit 40];
  "tas_editor_limit off" (plan 1 Task 16, additions 3);
- close; open tas_test_base, export (the frozen path); "tas_editor_prediction live"; load_text of
  tas_test_base_wait.ltx, then of tas_test_base.ltx again; dump, export [live prediction: the switch
  re-simulates ("prediction live: the path is simulated anew"), a "live ended" line for it and for each
  of the two texts, prediction=live, and the path of the base text equals its frozen path, record for
  record].
"""
import os
import re

NAME = "advance"
ORDER = 235

BODY = """+forward
waitPH(30)
snd_volume_music 0
waitPH(30)
+jump
airborne()
-jump
ground()
-forward
"""

HEADER = """; The project of the advance scenario (tools/tas_scenarios/advance.py, Task 9 of plan 3): the
; console line is an item the frozen world does not run, so its prediction stops before it.

[script_stats]
script_type = default
save_name = tas_test_base

[script_event]
"""


def project(body):
	return HEADER + body


def text_of(name):
	if name == "after":
		assert "ground()\n-forward\n" in BODY
		return project(BODY.replace("ground()\n-forward\n", "ground()\nwaitPH(10)\n-forward\n"))
	if name == "before":
		return project(BODY.replace("waitPH(30)\n", "waitPH(25)\n", 1))
	return project(BODY)


OUTSIDE_TEST = """@log advance outside %(trace)s begin
@timeout 240
@wait_menu
tas_trace %(trace)s
start server(tas_test_base/single/alife/load) client(localhost)
@wait_script
@wait_frames 5
@log advance outside %(trace)s end
@flush
quit
"""

EDITOR_TEST = """@log advance begin
@timeout 600
@wait_menu
snd_volume_music 0.5
tas_editor_open tas_test_advance
@wait editor edit
@log frozen begin
tas_editor_dump
snd_volume_music
@log frozen end
tas_editor_advance 2
@wait editor edit
@log advanced begin
tas_editor_dump
snd_volume_music
@log advanced end
tas_editor_export_trace adv_pred
@log after begin
tas_editor_load_text tas_test_advance_after.ltx
@wait editor edit
tas_editor_dump
@log after end
tas_editor_export_trace adv_after
@log leave begin
tas_editor_seek 5
@wait editor edit
tas_editor_dump
@log leave end
tas_editor_load_text tas_test_advance.ltx
@wait editor edit
tas_editor_advance 2
@wait editor edit
@log before begin
tas_editor_load_text tas_test_advance_before.ltx
@wait editor edit
tas_editor_dump
@log before end
tas_editor_load_text tas_test_advance.ltx
@wait editor edit
tas_editor_advance 2
@wait editor edit
@log bootedit begin
tas_editor_reset
@wait editor booting
tas_editor_load_text tas_test_advance_before.ltx
@wait editor edit
tas_editor_dump
@log bootedit end
tas_editor_load_text tas_test_advance.ltx
@wait editor edit
tas_editor_advance 2
@wait editor edit
tas_editor_seek 999
@wait editor edit
@log fault begin
tas_editor_selftest fault body.pos+=0.001 10
tas_editor_seek 110
@wait editor edit
tas_editor_dump
@log fault end
tas_editor_advance 2
@wait editor edit
@log tolive begin
tas_editor_prediction live
@wait editor edit
tas_editor_dump
@log tolive end
@log tofrozen begin
tas_editor_prediction frozen
@wait editor edit
tas_editor_dump
@log tofrozen end
tas_editor_advance 2
@wait editor edit
@log nockpt begin
tas_editor_checkpoints 0
tas_editor_load_text tas_test_advance_after.ltx
@wait editor edit
tas_editor_dump
@log nockpt end
tas_editor_checkpoints 1
tas_editor_load_text tas_test_advance.ltx
@wait editor edit
tas_editor_advance 2
@wait editor edit
@log dropped begin
tas_editor_limit 40
tas_editor_reset
@wait editor edit
tas_editor_dump
@log dropped end
tas_editor_limit off
@wait editor edit
tas_editor_close
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_export_trace adv_frozen
@log live begin
tas_editor_prediction live
@wait editor edit
tas_editor_load_text tas_test_base_wait.ltx
@wait editor edit
tas_editor_load_text tas_test_base.ltx
@wait editor edit
tas_editor_dump
@log live end
tas_editor_export_trace adv_live
tas_editor_close
@wait_menu
@log advance end
@flush
quit
"""

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=\S+ status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=")
EPOCH_LINE = re.compile(r"^\[tas_editor\] world epoch=(\d+)$")
PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=(\d+) ")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=(-?\d+) tick=(-?\d+) text=(.*)$")
COUNT_LINE = re.compile(r"^\[tas_editor\] checkpoints count=(\d+) bytes=\d+ mismatches=(\d+) enabled=(\d)$")
FLAGS_LINE = re.compile(r"^\[tas_editor\] sample_flags live=(\d+) live_first=(-?\d+) live_last=(-?\d+) from_restore=(\d+) from_restore_first=(-?\d+) from_restore_last=(-?\d+)$")
FROZEN_AGAIN = re.compile(r"^\[tas_editor\] advanced: the world is frozen again at tick (\d+)$")
RESTORED_TEXT = re.compile(r"^\[tas_editor\] checkpoint restored tick=(\d+) for text changed_tick=(\d+)")
VOLUME_LINE = re.compile(r"^- snd_volume_music (\S+)$")
LEFT = "[tas_editor] the advanced world was left"
LEFT_EDIT = "[tas_editor] the advanced world was left: an edit at tick "
MISMATCH = "[tas_editor] checkpoint mismatch at tick"
LIVE_ENDED = "[tas_editor] live ended: "
ANEW_LIVE = "[tas_editor] prediction live: the path is simulated anew from a reload"
ANEW_FROZEN = "[tas_editor] prediction frozen: the path is simulated anew from a reload"
ITEM_REASON = "console: snd_volume_music 0"
LEFT_NO_CHECKPOINT = "[tas_editor] the advanced world was left: an edit no checkpoint serves"
DROPPED = re.compile(r"^\[tas_editor\] the epoch tick (\d+) is dropped: the live part ended at tick (\d+), before it")


def config():
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": "0",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}


def section(log, begin, end):
	out = None
	for line in log:
		if out is None and line == "[tas_test] " + begin:
			out = []
		elif out is not None and line == "[tas_test] " + end:
			return out
		elif out is not None:
			out.append(line)
	return None


def first(pattern, lines):
	return next((m for m in (pattern.match(l) for l in lines) if m), None)


def shown(match):
	return match.group(0) if match else None


def outside_run(h, advance, name, trace):
	h.install_appdata_file(advance, text_of(name))
	test = "advance_outside_" + name
	h.install_test(test, OUTSIDE_TEST % {"trace": trace})
	h.write_config(config(), test)
	h.keep_trace(trace, "stale")
	result = h.run_game(240)
	kept = h.keep_trace(trace, test)
	problem = h.run_problem(result)
	if not problem and not result.lines("[tas_replayer] script finished"):
		problem = "the script did not finish"
	return kept, problem


def run(h, options):
	h.install_saves({"tas_test_base": "cnpptower"})
	scripts = os.path.join(h.APPDATA, "tas_scripts")
	advance = os.path.join(scripts, "tas_test_advance.ltx")
	base = os.path.join(scripts, "tas_test_base.ltx")
	base_text = h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))

	# Outside: the project alone autostarts after the load of its save; then the "after" text.
	h.remove_file(base)
	outside, outside_problem = outside_run(h, advance, "base", "adv_out")
	outside_after, after_problem = outside_run(h, advance, "after", "adv_out_after")

	# The editor: both projects, and the texts load_text reads.
	h.install_appdata_file(advance, text_of("base"))
	h.install_appdata_file(base, base_text)
	tests = h.appdata_tests_dir()
	h.install_appdata_file(os.path.join(tests, "tas_test_base.ltx"), base_text)
	h.install_appdata_file(os.path.join(tests, "tas_test_base_wait.ltx"), h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base_wait.ltx")))
	h.install_appdata_file(os.path.join(tests, "tas_test_advance.ltx"), text_of("base"))
	h.install_appdata_file(os.path.join(tests, "tas_test_advance_after.ltx"), text_of("after"))
	h.install_appdata_file(os.path.join(tests, "tas_test_advance_before.ltx"), text_of("before"))
	h.install_test("advance_editor", EDITOR_TEST)
	h.write_config(config(), "advance_editor")
	for name in ("adv_pred", "adv_after", "adv_frozen", "adv_live"):
		h.keep_trace(name, "stale")
	result = h.run_game(600)
	predicted = h.keep_trace("adv_pred", "advance_editor")
	after_trace = h.keep_trace("adv_after", "advance_editor")
	frozen_trace = h.keep_trace("adv_frozen", "advance_editor")
	live_trace = h.keep_trace("adv_live", "advance_editor")
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	log = result.log_lines
	checks = []

	def parts(name):
		inside = section(log, name + " begin", name + " end")
		return inside if inside is not None else []

	def volume(lines):
		m = first(VOLUME_LINE, lines)
		try:
			return float(m.group(1)) if m else None
		except ValueError:
			return None

	def item_horizon(lines, bad):
		path = first(PATH_LINE, lines)
		if not path or path.group(3) != "item" or path.group(5) != ITEM_REASON:
			bad.append("path %s" % shown(path))

	def epoch_is(lines, wanted, bad):
		epoch = first(EPOCH_LINE, lines)
		if not epoch or int(epoch.group(1)) != wanted:
			bad.append("epoch %s, wanted %d" % (shown(epoch), wanted))

	def verdict(text, bad, detail):
		checks.append((not bad, "%s (%s)" % (text, detail) if not bad else "%s: %s" % (text, "; ".join(bad))))

	# The item horizon of the frozen world.
	text = "horizon at the item"
	frozen = parts("frozen")
	path = first(PATH_LINE, frozen)
	flags = first(FLAGS_LINE, frozen)
	bad = []
	if problem:
		bad.append(problem)
	else:
		item_horizon(frozen, bad)
		epoch_is(frozen, 0, bad)
		if not flags or flags.group(1) != "0":
			bad.append("flags %s" % shown(flags))
		if volume(frozen) != 0.5:
			bad.append("music volume %s, wanted 0.5 (the frozen world does not run the item)" % volume(frozen))
	verdict(text, bad, "horizon_tick=%s" % (path.group(4) if path else "-"))

	# The advance to node 2.
	text = "advanced prediction == outside replay"
	advanced = parts("advanced")
	path = first(PATH_LINE, advanced)
	epoch = first(EPOCH_LINE, advanced)
	node2 = next((m for m in (NODE_LINE.match(l) for l in advanced) if m and m.group(1) == "2"), None)
	again = [m for m in (FROZEN_AGAIN.match(l) for l in log) if m]
	e = int(epoch.group(1)) if epoch else -1
	bad = []
	line = "-"
	if problem or outside_problem:
		bad.append(problem or "outside: " + outside_problem)
	else:
		if not path or path.group(2) != "PREDICTED" or path.group(3) != "end":
			bad.append("path %s" % shown(path))
		wanted = int(node2.group(3)) + 1 if node2 else -1
		if e <= 0 or e != wanted:
			bad.append("epoch %s, node 2 %s" % (shown(epoch), shown(node2)))
		if not again or again[0].group(1) != str(e):
			bad.append("frozen again lines %s" % [m.group(0) for m in again])
		same, line = h.identical_traces(predicted, outside)
		if not same:
			bad.append("export: " + line)
	verdict(text, bad, "%s; %s" % (shown(epoch), line))

	# The live world ran the item: the console value the frozen world left at 0.5 is 0.
	text = "the item ran in the advanced world"
	bad = [problem] if problem else ([] if volume(advanced) == 0.0 else ["music volume %s, wanted 0" % volume(advanced)])
	verdict(text, bad, "snd_volume_music %s" % volume(advanced))

	# The samples' bits: live before the epoch, from a restore from it on.
	text = "advanced samples: live before the epoch, from a restore after it"
	flags = first(FLAGS_LINE, advanced)
	ticks = int(path.group(1)) if path else -1
	bad = []
	if problem:
		bad.append(problem)
	elif not flags or e <= 0:
		bad.append("flags %s, epoch %d" % (shown(flags), e))
	else:
		live, live_first, live_last, restored, restored_first, restored_last = [int(x) for x in flags.groups()]
		if (live, live_first, live_last) != (e, 0, e - 1):
			bad.append("live bits %s, epoch %d" % (flags.group(0), e))
		if (restored, restored_first, restored_last) != (ticks - e, e, ticks - 1):
			bad.append("restore bits %s, ticks %d" % (flags.group(0), ticks))
	verdict(text, bad, shown(flags))

	# An edit after the epoch: by the epoch's checkpoint (or a later one), the advanced world kept.
	text = "an edit after the epoch goes by checkpoint == outside replay"
	after = parts("after")
	restored = first(RESTORED_TEXT, after)
	flags = first(FLAGS_LINE, after)
	path = first(PATH_LINE, after)
	bad = []
	line = "-"
	if problem or after_problem:
		bad.append(problem or "outside: " + after_problem)
	else:
		if not restored or int(restored.group(1)) < e or int(restored.group(2)) < e:
			bad.append("restore %s, epoch %d" % (shown(restored), e))
		if [l for l in after if l.startswith(LEFT)]:
			bad.append("left the advanced world")
		epoch_is(after, e, bad)
		if not path or path.group(2) != "PREDICTED" or path.group(3) != "end":
			bad.append("path %s" % shown(path))
		if not flags or int(flags.group(1)) != e or flags.group(3) != str(e - 1):
			bad.append("live samples %s" % shown(flags))
		same, line = h.identical_traces(after_trace, outside_after)
		if not same:
			bad.append("export: " + line)
	verdict(text, bad, "%s; %s" % (shown(restored), line))

	# A seek before the epoch tick.
	text = "leaving the advanced world"
	leave = parts("leave")
	head = first(PLAYHEAD_LINE, leave)
	left = [l for l in leave if l.startswith(LEFT)]
	bad = []
	if problem:
		bad.append(problem)
	else:
		if len(left) != 1:
			bad.append("left lines %s" % left)
		item_horizon(leave, bad)
		epoch_is(leave, 0, bad)
		if not head or head.group(1) != "5":
			bad.append("playhead %s" % shown(head))
	verdict(text, bad, left[0] if left else "-")

	# An edit before the epoch, in Edit and while a boot of the advanced world is under way.
	for name, text in (("before", "an edit before the epoch leaves the advanced world"),
	                   ("bootedit", "an edit before the epoch during a boot leaves the advanced world")):
		inside = parts(name)
		left = [l for l in inside if l.startswith(LEFT)]
		bad = []
		if problem:
			bad.append(problem)
		else:
			if len(left) != 1 or not left[0].startswith(LEFT_EDIT):
				bad.append("left lines %s" % left)
			item_horizon(inside, bad)
			epoch_is(inside, 0, bad)
			frozen_again = [l for l in inside if FROZEN_AGAIN.match(l)]
			if frozen_again:
				bad.append("frozen again %s" % frozen_again)
		verdict(text, bad, left[0] if left else "-")

	# The fallback of a checkpoint mismatch inside an advanced world, by the delayed fault switch.
	text = "a checkpoint mismatch in an advanced world leaves it"
	fault = parts("fault")
	count = first(COUNT_LINE, fault)
	mismatch = [i for i, l in enumerate(fault) if l.startswith(MISMATCH)]
	left = [i for i, l in enumerate(fault) if l.startswith(LEFT)]
	bad = []
	if problem:
		bad.append(problem)
	else:
		if len(mismatch) != 1 or len(left) != 1 or left[0] < mismatch[0]:
			bad.append("mismatch lines %s, left lines %s" % ([fault[i] for i in mismatch], [fault[i] for i in left]))
		if not count or count.groups()[1:] != ("1", "1"):
			bad.append("count %s" % shown(count))
		epoch_is(fault, 0, bad)
		path = first(PATH_LINE, fault)
		if not path or path.group(3) != "item":
			bad.append("path %s" % shown(path))
	verdict(text, bad, fault[mismatch[0]] if mismatch else "-")

	# The switch of the prediction mode, both ways, from an advanced world.
	text = "frozen to live in an advanced world leaves it and runs live"
	tolive = parts("tolive")
	left = [l for l in tolive if l.startswith(LEFT)]
	ended = [l for l in tolive if l.startswith(LIVE_ENDED)]
	flags = first(FLAGS_LINE, tolive)
	path = first(PATH_LINE, tolive)
	count = first(COUNT_LINE, tolive)
	bad = []
	if problem:
		bad.append(problem)
	else:
		if len(left) != 1 or "the prediction is live from here on" not in left[0]:
			bad.append("left lines %s" % left)
		if len(ended) != 1:
			bad.append("live ended lines %s" % ended)
		epoch_is(tolive, 0, bad)
		if "[tas_editor] prediction=live" not in tolive:
			bad.append("no prediction=live in the dump")
		if not path or not flags or int(flags.group(1)) != int(path.group(1)) or flags.group(4) != "0":
			bad.append("flags %s, path %s" % (shown(flags), shown(path)))
		if not count or count.group(1) != "0":
			bad.append("checkpoints %s" % shown(count))
	verdict(text, bad, "%s; %s" % (left[0] if left else "-", ended[0] if ended else "-"))

	text = "live to frozen re-simulates the path frozen"
	tofrozen = parts("tofrozen")
	anew = [l for l in tofrozen if l == ANEW_FROZEN]
	ended = [l for l in tofrozen if l.startswith(LIVE_ENDED)]
	flags = first(FLAGS_LINE, tofrozen)
	count = first(COUNT_LINE, tofrozen)
	bad = []
	if problem:
		bad.append(problem)
	else:
		if len(anew) != 1:
			bad.append("simulated anew lines %s" % anew)
		if ended:
			bad.append("live ended lines %s" % ended)
		if "[tas_editor] prediction=frozen" not in tofrozen:
			bad.append("no prediction=frozen in the dump")
		item_horizon(tofrozen, bad)
		epoch_is(tofrozen, 0, bad)
		if not flags or flags.group(1) != "0":
			bad.append("flags %s" % shown(flags))
		if not count or int(count.group(1)) < 1:
			bad.append("checkpoints %s" % shown(count))
	verdict(text, bad, "%s; %s" % (shown(count), shown(flags)))

	# An edit after the epoch that no checkpoint serves (checkpoints off) leaves the advanced world rather
	# than run it live up to the epoch (spec W7; plan 1 Task 16, additions 3).
	text = "an edit after the epoch that no checkpoint serves leaves the advanced world"
	nockpt = parts("nockpt")
	left = [l for l in nockpt if l.startswith(LEFT)]
	bad = []
	if problem:
		bad.append(problem)
	else:
		if len(left) != 1 or not left[0].startswith(LEFT_NO_CHECKPOINT):
			bad.append("left lines %s" % left)
		item_horizon(nockpt, bad)
		epoch_is(nockpt, 0, bad)
		if [l for l in nockpt if FROZEN_AGAIN.match(l)]:
			bad.append("frozen again in the edit's run")
	verdict(text, bad, left[0] if left else "-")

	# A reload of an advanced world whose live part ends before the epoch (the work range ends at 40): the
	# epoch is dropped and the world is frozen where the live part ended, the new epoch (plan 1 Task 16,
	# additions 3: no live, unfrozen world stands in Edit under the frozen prediction).
	text = "a live part that ends before the epoch freezes the world where it ended"
	dropped = parts("dropped")
	drop = first(DROPPED, dropped)
	again = [m for m in (FROZEN_AGAIN.match(l) for l in dropped) if m]
	path = first(PATH_LINE, dropped)
	bad = []
	if problem:
		bad.append(problem)
	elif not drop:
		bad.append("no dropped line")
	else:
		end = int(drop.group(2))
		if not again or int(again[-1].group(1)) != end:
			bad.append("frozen again lines %s, the live part ended at %d" % ([m.group(0) for m in again], end))
		epoch_is(dropped, end, bad)
		if "[tas_editor] prediction=frozen" not in dropped:
			bad.append("no prediction=frozen in the dump")
		if not path or path.group(3) != "limit" or path.group(4) != "40":
			bad.append("path %s" % shown(path))
	verdict(text, bad, "%s; %s" % (shown(drop), shown(again[-1]) if again else "-"))

	# The live prediction of the base project.
	text = "live prediction"
	live = parts("live")
	ended = [l for l in live if l.startswith(LIVE_ENDED)]
	anew = [l for l in live if l == ANEW_LIVE]
	mode = [l for l in live if l == "[tas_editor] prediction=live"]
	bad = []
	line = "-"
	if problem:
		bad.append(problem)
	else:
		if len(anew) != 1:
			bad.append("simulated anew lines %s" % anew)
		if len(ended) != 3:
			bad.append("live ended lines %s" % ended)
		if not mode:
			bad.append("no prediction=live in the dump")
		same, line = h.identical_traces(live_trace, frozen_trace)
		if not same:
			bad.append("live against frozen: " + line)
	verdict(text, bad, "%s; %s" % (ended[-1] if ended else "-", line))
	return checks
