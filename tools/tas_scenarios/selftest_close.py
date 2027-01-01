"""A session that ends during the editor's self-test leaves nothing of it behind (fix round 1 of Task 12
of plan 1, finding I3 of the deep review: the self-test and the checkpoint state belong to one session).

The project is tools/tas_tests/scripts/tas_test_base.ltx (see session_basic). One game start, early
mode 0 by default (nothing here depends on the start mode): open, Edit, "tas_editor_selftest full",
1.5 s later "tas_editor_selftest interactive tas_test_base_yaw.ltx" (the self-test's first boot is
under way, the session is not in Edit), then "tas_editor_close" 1.5 s after that; the main menu;
"tas_editor_new tas_test_base level l12_stancia current" (a project of that name exists, so a job
that is not refused for an open session is refused for the name, and nothing starts);
"tas_editor_selftest interactive tas_test_base_yaw.ltx" without a session; a second open to Edit; close.

Checks:
- [an interactive self-test is refused outside Edit]: the refusal line during the self-test's boot.
- [no session is left after a close during the self-test]: the job is refused for its name, not with
  "an editing session is open" (the same pending requests postpone the autosave and stop level
  changers: TasEdSessionExists reads them).
- [an interactive self-test without a session is refused].
- [a new session continues no self-test]: after the second open no self-test line until Edit.
"""
import os

NAME = "selftest_close"
ORDER = 98

TEST = """@log selftest_close begin
@timeout 300
@wait_menu
tas_editor_open tas_test_base
@wait editor edit
tas_editor_selftest full
@wait_ms 1500
tas_editor_selftest interactive tas_test_base_yaw.ltx
@wait_ms 1500
tas_editor_close
@wait_menu
@log closed
tas_editor_new tas_test_base level l12_stancia current
tas_editor_selftest interactive tas_test_base_yaw.ltx
@log reopen begin
tas_editor_open tas_test_base
@wait editor edit
@log reopen end
tas_editor_close
@wait_menu
@log selftest_close end
@flush
quit
"""


def section(log, begin, end):
	"""The lines between the markers begin and end ("[tas_test] <marker>"), or None."""
	out = None
	for line in log:
		if out is None and line == "[tas_test] " + begin:
			out = []
		elif out is not None and line == "[tas_test] " + end:
			return out
		elif out is not None:
			out.append(line)
	return None


def run(h, options):
	h.install_appdata_script("tas_test_base.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	h.install_appdata_file(os.path.join(h.appdata_tests_dir(), "tas_test_base_yaw.ltx"),
		h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base_yaw.ltx")))
	h.install_saves({"tas_test_base": "cnpptower"})
	checks = []
	for early in h.early_modes(options, "0"):
		prefix = "early=%s " % early
		test = "selftest_close_early%s" % early
		h.install_test(test, TEST)
		h.write_config({
			"tas_replayer": "1",
			"tas_replayer_level_scripts": "0",
			"tas_replayer_saveloaded_default": "1",
			"tas_replayer_level_scripts_early": early,
			"tas_lockstep": "0",
			"tas_strafebot": "0",
		}, test)
		result = h.run_game(300)
		for line in result.lines("[tas_editor]"):
			h.note("%s%s" % (prefix, line))
		problem = h.run_problem(result)
		log = result.log_lines
		during = section(log, "selftest_close begin", "closed") or []
		after = section(log, "closed", "reopen begin") or []
		reopen = section(log, "reopen begin", "reopen end")
		names = ("an interactive self-test is refused outside Edit", "no session is left after a close during the self-test",
			"an interactive self-test without a session is refused", "a new session continues no self-test")
		if problem:
			checks += [(False, "%s%s: %s" % (prefix, name, problem)) for name in names]
			continue

		text = prefix + names[0]
		refused = [l for l in during if l == "[tas_editor] error: selftest interactive needs a session standing in Edit"]
		begun = [l for l in during if l == "[tas_editor] selftest full begin"]
		ok = bool(refused) and bool(begun)
		checks.append((ok, text if ok else "%s: refusal lines %d, begin lines %d" % (text, len(refused), len(begun))))

		text = prefix + names[1]
		errors = [l for l in after if l.startswith("[tas_editor] error")]
		ok = any("exists already" in l for l in errors) and not any("an editing session is open" in l for l in errors)
		checks.append((ok, "%s (%s)" % (text, errors[0]) if ok else "%s: errors %s" % (text, errors)))

		text = prefix + names[2]
		ok = "[tas_editor] error: no session" in after
		checks.append((ok, text if ok else "%s: errors %s" % (text, errors)))

		text = prefix + names[3]
		if reopen is None:
			checks.append((False, "%s: the second open did not reach Edit" % text))
		else:
			lines = [l for l in reopen if l.startswith("[tas_editor] selftest")]
			checks.append((not lines, text if not lines else "%s: %s" % (text, "; ".join(lines[:4]))))
	return checks
