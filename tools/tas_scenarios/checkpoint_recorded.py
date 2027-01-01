"""A refused sample of a restored world leaves the recorded finish alone, and a reload's agreement
vouches for a sample (fix round 4 of Task 12 of plan 1, findings I-A and I-B of the re-review of its
rounds 1 and 2).

The project is tools/tas_tests/scripts/tas_test_base.ltx (see session_basic), early start mode 0 by
default.

Game start 1 (I-A): open, Edit, dump, export; seek 200; "tas_editor_selftest fault
replayer.exec_state.wait_target_step+=-100 200" (200 frozen ticks after the next restore the target of
the replayer's current wait, the last waitPH(300), is moved 100 steps earlier: in the restored world
the program finishes 100 ticks before the recorded path does); between markers seek 100 (restores 75,
checked up to 100) and play 0 to the end (the fault shows at the restored world's early finish, after
the checked stretch: the restore is suspected and the reload decides, rulings R3 and R4); dump,
export [a refused sample of a restored world leaves the recorded finish: one "checkpoint mismatch ...
after the checked stretch" line, and the finish tick, the path's ticks, hash, status, horizon and
horizon tick, the node ticks and the exported trace are those of the first dump and export].

Game start 2 (I-B): open, Edit; load_text tools/tas_tests/scripts/tas_test_base_wait.ltx (a
re-simulation by checkpoint from 75: the samples from the changed tick 113 on are recorded in a
restored world and carry the provenance bit, ruling R2); seek to the end (by checkpoint: a restored
world compares, it vouches for nothing); dump; reset between markers (a reload to the end that
compares every sample and agrees); dump; seek 400 (the target the perturbed reset returns to);
"tas_editor_dev perturb 200 every" (every run turns the camera after the sample of tick 200, so that it
differs at 201); reset between markers (a reload to 400); dump. Checks:
[a difference after a reload that agreed is a re-run difference] the perturbed reset prints "re-run
differs at tick 201", no "checkpoint mismatch" line, and the checkpoint count is the one before it;
[the rule of a re-run difference applies to it] the return after the horizon differs again and the
session stands in Edit at tick 200, STALE, "the simulation was not reproducible at tick 201",
rerun_differs=201.

A seek pushes no sample, so the samples with the bit come from the re-simulation by checkpoint here.
"""
import os
import re

NAME = "checkpoint_recorded"
ORDER = 99

FAULT = "tas_editor_selftest fault replayer.exec_state.wait_target_step+=-100 200"

FINISH_TEST = """@log checkpoint_recorded finish begin
@timeout 600
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_dump
tas_editor_export_trace %(before)s
tas_editor_seek 200
@wait editor edit
%(fault)s
@log first begin
tas_editor_seek 100
@wait editor edit
tas_editor_play 0
@wait editor edit
@log first end
tas_editor_dump
tas_editor_export_trace %(after)s
tas_editor_close
@wait_menu
@log checkpoint_recorded finish end
@flush
quit
"""

VOUCH_TEST = """@log checkpoint_recorded vouch begin
@timeout 600
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_load_text tas_test_base_wait.ltx
@wait editor edit
tas_editor_seek 100000
@wait editor edit
tas_editor_dump
@log agree begin
tas_editor_reset
@wait editor edit
@log agree end
tas_editor_dump
tas_editor_seek 400
@wait editor edit
tas_editor_dev perturb 200 every
@log differs begin
tas_editor_reset
@wait editor edit
@log differs end
tas_editor_dump
tas_editor_close
@wait_menu
@log checkpoint_recorded vouch end
@flush
quit
"""

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=(\S+) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=")
PLAYHEAD_LINE = re.compile(r"^\[tas_editor\] playhead=(\d+) simulated_to=\d+ notices=\S+ first_notice_tick=-?\d+ rerun_differs=(-?\d+)$")
FINISH_LINE = re.compile(r"^\[tas_editor\] finish_tick=(-?\d+)$")
COUNT_LINE = re.compile(r"^\[tas_editor\] checkpoints count=\d+ bytes=\d+ mismatches=(\d+) enabled=(\d)$")
NODE_LINE = re.compile(r"^\[tas_editor\] node (\d+) token=-?\d+ tick=(-?\d+) ")
MISMATCH = "[tas_editor] checkpoint mismatch at tick"
DIFFERS = "[tas_editor] warning: re-run differs at tick"
DUMP_END = "[tas_editor] dump end"


def config(early):
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": early,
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


def after(log, marker):
	for i, line in enumerate(log):
		if line == "[tas_test] " + marker:
			return log[i + 1:]
	return []


def first_dump(lines):
	"""The first dump in lines: path (ticks, hash, status, horizon, horizon tick, reason), playhead and
	rerun_differs, finish tick, (mismatches, enabled), node ticks."""
	out = {"path": None, "head": None, "finish": None, "count": None, "nodes": []}
	for line in lines:
		m = PATH_LINE.match(line)
		if m and out["path"] is None:
			out["path"] = m.groups()
		m = PLAYHEAD_LINE.match(line)
		if m and out["head"] is None:
			out["head"] = (int(m.group(1)), int(m.group(2)))
		m = FINISH_LINE.match(line)
		if m and out["finish"] is None:
			out["finish"] = int(m.group(1))
		m = COUNT_LINE.match(line)
		if m and out["count"] is None:
			out["count"] = m.groups()
		m = NODE_LINE.match(line)
		if m:
			out["nodes"].append(m.group(2))
		if line == DUMP_END and out["path"] is not None:
			break
	return out


def run(h, options):
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_appdata_script("tas_test_base.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	h.install_appdata_file(os.path.join(h.appdata_tests_dir(), "tas_test_base_wait.ltx"),
		h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base_wait.ltx")))
	checks = []
	for early in h.early_modes(options, "0"):
		checks += run_finish(h, early)
		checks += run_vouch(h, early)
	return checks


def run_finish(h, early):
	prefix = "early=%s " % early
	test = "checkpoint_recorded_finish_early%s" % early
	before, later = "crf_before_e%s" % early, "crf_after_e%s" % early
	h.install_test(test, FINISH_TEST % {"fault": FAULT, "before": before, "after": later})
	h.write_config(config(early), test)
	h.keep_trace(before, "stale")
	h.keep_trace(later, "stale")
	result = h.run_game(600)
	kept_before = h.keep_trace(before, test)
	kept_after = h.keep_trace(later, test)
	for line in result.lines("[tas_editor]"):
		h.note("%s%s" % (prefix, line))
	problem = h.run_problem(result)
	log = result.log_lines

	text = prefix + "a refused sample of a restored world leaves the recorded finish"
	inside = section(log, "first begin", "first end")
	if problem or inside is None:
		return [(False, "%s: %s" % (text, problem or "no markers"))]
	start = first_dump(after(log, "checkpoint_recorded finish begin"))
	end = first_dump(after(log, "first end"))
	mismatch = [l for l in inside if l.startswith(MISMATCH)]
	dropped = [l for l in inside if " of a refused sample is dropped" in l]
	same, line = h.identical_traces(kept_after, kept_before)
	bad = []
	if len(mismatch) != 1 or "after the checked stretch" not in mismatch[0]:
		bad.append("mismatch lines %s" % mismatch)
	if start["finish"] is None or end["finish"] != start["finish"]:
		bad.append("finish tick %s, first %s" % (end["finish"], start["finish"]))
	if start["path"] is None or end["path"] != start["path"]:
		bad.append("path %s, first %s" % (end["path"], start["path"]))
	if end["nodes"] != start["nodes"]:
		bad.append("node ticks %s, first %s" % (end["nodes"], start["nodes"]))
	if not same:
		bad.append("export: " + line)
	detail = "%s; %s; finish %s; %s; %s" % (mismatch[0] if mismatch else "-", dropped[0] if dropped else "no finish dropped",
		end["finish"], end["path"][:5] if end["path"] else "-", line)
	return [(not bad, "%s (%s)" % (text, detail) if not bad else "%s: %s" % (text, "; ".join(bad)))]


def run_vouch(h, early):
	prefix = "early=%s " % early
	test = "checkpoint_recorded_vouch_early%s" % early
	h.install_test(test, VOUCH_TEST)
	h.write_config(config(early), test)
	result = h.run_game(600)
	for line in result.lines("[tas_editor]"):
		h.note("%s%s" % (prefix, line))
	problem = h.run_problem(result)
	log = result.log_lines
	names = ("a difference after a reload that agreed is a re-run difference", "the rule of a re-run difference applies to it")
	agree = section(log, "agree begin", "agree end")
	differs = section(log, "differs begin", "differs end")
	if problem or agree is None or differs is None:
		return [(False, "%s%s: %s" % (prefix, name, problem or "no markers")) for name in names]
	start = first_dump(after(log, "checkpoint_recorded vouch begin"))
	middle = first_dump(after(log, "agree end"))
	end = first_dump(after(log, "differs end"))
	restored = [l for l in log if l.startswith("[tas_editor] checkpoint restored") and " for text " in l]
	checks = []

	text = prefix + names[0]
	warning = [l for l in differs if l.startswith(DIFFERS)]
	mismatch = [l for l in agree + differs if l.startswith(MISMATCH)]
	agreed = [l for l in agree if l.startswith("[tas_editor] re-run identical")]
	bad = []
	if not restored:
		bad.append("no restore for the text")
	if not agreed or [l for l in agree if l.startswith(DIFFERS)]:
		bad.append("the first reset did not agree: %s" % agree[-3:])
	if not warning or not warning[0].startswith(DIFFERS + " 201 "):
		bad.append("re-run differs lines %s" % warning[:2])
	if mismatch:
		bad.append(mismatch[0])
	if start["count"] is None or end["count"] != start["count"] or middle["count"] != start["count"]:
		bad.append("counts %s, %s, %s" % (start["count"], middle["count"], end["count"]))
	detail = "%s; %s; mismatches=%s" % (restored[0] if restored else "-", warning[0] if warning else "-", end["count"][0] if end["count"] else "-")
	checks.append((not bad, "%s (%s)" % (text, detail) if not bad else "%s: %s" % (text, "; ".join(bad))))

	text = prefix + names[1]
	path, head = end["path"], end["head"]
	ok = path is not None and head is not None and path[2] == "STALE" and path[5] == "the simulation was not reproducible at tick 201" \
		and head == (200, 201)
	checks.append((ok, "%s (%s; playhead %s)" % (text, path[2] + " " + path[5] if path else "-", head) if ok else "%s: path %s, playhead %s" % (text, path, head)))
	return checks
