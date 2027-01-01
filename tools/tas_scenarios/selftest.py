"""The editor's self-test (Task 12 of plan 1, spec 17.3, amendment W5).

The project is tools/tas_tests/scripts/tas_test_base.ltx (see session_basic). The brief names the
moves project of state_roundtrip; that script does not finish (its horizon is a stall), and a live
run of it (E4) has no end, so the self-test runs on the base project. One game start per
early mode: open, Edit, "tas_editor_selftest full" (E1, E1b, E2, E3 on every checkpoint, E4 at the
paces fast, real time and pass, the performance line), Edit, dump, close.

E1 compares a same-level reload with the boot from the menu, two boots of different kinds: the start
states without the boot clocks (fix round 3 of Task 11; TasEdSelftest.cpp, c_boot_clocks), whose
differences its line prints. In early mode 0 one more game start proves that a field outside that list
still fails E1: the test aid "tas_editor_dev perturb_state actor.m_fJumpSpeed" flips the lowest bit of
that field in the reload's start capture before E1 compares, and that self-test ends after E1. A
second such start perturbs the boot clock net.m_qwStartGameTime: the game-time clocks must differ by one
amount (fix round 4 of Task 11, I-1), so E1 fails and names that field with the first of its group.

Check [selftest early=<m>]: the done line says fail=0; every E line is noted.
Check [selftest E1 outside the boot clocks early=0]: the perturbed self-test's done line says fail=1, its
E1 line fails on the perturbed field, and the only field outside the boot clocks that differs is that one.
Check [selftest E1 boot clocks of one offset early=0]: the same with the boot clock perturbed; the one
difference is "net.m_qwStartGameTime(<delta>)!=<the group's first field>(<delta>)".
"""
import os
import re

NAME = "selftest"
ORDER = 97

TEST = """@log selftest begin
@timeout 900
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_dump
tas_editor_selftest full
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log selftest end
@flush
quit
"""

PERTURB_FIELD = "actor.m_fJumpSpeed"	# a configuration value no tick changes
PERTURB_CLOCK = "net.m_qwStartGameTime"	# a boot clock whose group must keep one offset (fix round 4 of Task 11, I-1)
PERTURB_TEST = """@log selftest perturb begin
@timeout 300
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_dev perturb_state %s
tas_editor_selftest quick
@wait editor edit
tas_editor_close
@wait_menu
@log selftest perturb end
@flush
quit
"""

DONE_LINE = re.compile(r"^\[tas_editor\] selftest done pass=(\d+) fail=(\d+)$")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=(\S+) ")
E1_FAIL = re.compile(r"^\[tas_editor\] selftest E1 FAIL .* first field (\S+) \(")
E1_DIFFERENCES = re.compile(r"^\[tas_editor\] selftest E1 normalized differences: (.*)$")


def config(early):
	return {
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_replayer_level_scripts_early": early,
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}


def run_perturbed(h, field, text, is_failure):
	"""A perturbed self-test in early mode 0: E1 must fail with exactly one difference outside the boot
	clocks, which is_failure accepts."""
	test = "selftest_perturb_early0"
	h.install_test(test, PERTURB_TEST % field)
	h.write_config(config("0"), test)
	result = h.run_game(300)
	lines = result.lines("[tas_editor] selftest") + result.lines("[tas_editor] dev perturb_state")
	for line in lines:
		h.note("early=0 perturb %s: %s" % (field, line))
	problem = h.run_problem(result)
	if problem:
		return (False, "%s: %s" % (text, problem))
	done = [m for m in (DONE_LINE.match(line) for line in result.log_lines) if m]
	fails = [m for m in (E1_FAIL.match(line) for line in result.log_lines) if m]
	differences = [m.group(1).split(" ") for m in (E1_DIFFERENCES.match(line) for line in result.log_lines) if m]
	ok = (len(done) == 1 and int(done[0].group(2)) == 1 and len(fails) == 1 and is_failure(fails[0].group(1))
		and len(differences) == 1 and len(differences[0]) == 1 and is_failure(differences[0][0]))
	detail = "; ".join(line for line in lines if " E1 " in line)
	return (ok, "%s (%s)" % (text, detail) if ok else "%s: %s; %s" % (text, done[0].group(0) if done else "no done line", detail))


def run(h, options):
	h.install_appdata_script("tas_test_base.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	h.install_saves({"tas_test_base": "cnpptower"})
	checks = []
	for early in h.early_modes(options, "both"):
		test = "selftest_early%s" % early
		h.install_test(test, TEST)
		h.write_config(config(early), test)
		result = h.run_game(900)
		lines = result.lines("[tas_editor] selftest")
		for line in lines + result.lines("[tas_editor] checkpoint"):
			h.note("early=%s: %s" % (early, line))
		problem = h.run_problem(result)
		done = [m for m in (DONE_LINE.match(line) for line in result.log_lines) if m]
		paths = [m.group(2) for m in (PATH_LINE.match(line) for line in result.log_lines) if m]
		text = "selftest early=%s" % early
		if problem:
			checks.append((False, "%s: %s" % (text, problem)))
		elif len(done) != 1:
			checks.append((False, "%s: %d done lines" % (text, len(done))))
		else:
			fails = [line for line in lines if " FAIL " in line]
			same_path = len(paths) >= 2 and paths[0] == paths[-1]
			ok = int(done[0].group(2)) == 0 and same_path
			detail = "%s; path %s" % (done[0].group(0), "kept" if same_path else "hashes %s" % paths)
			checks.append((ok, "%s (%s)" % (text, detail) if ok else "%s: %s; %s" % (text, detail, "; ".join(fails[:6]))))
		if early == "0":
			checks.append(run_perturbed(h, PERTURB_FIELD, "selftest E1 outside the boot clocks early=0",
				lambda name: name.startswith(PERTURB_FIELD + "=")))
			# A boot clock moved by another amount than the clocks of its group: the pair is named
			# ("<field>(<delta>)!=<first of the group>(<delta>)").
			checks.append(run_perturbed(h, PERTURB_CLOCK, "selftest E1 boot clocks of one offset early=0",
				lambda name: "!=" in name and PERTURB_CLOCK + "(" in name))
	return checks
