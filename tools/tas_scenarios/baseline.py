"""The lockstep baseline (spec 17.4): repeatability and reload consistency, unattended.

Does one replayer script, autostarted from one save, give byte-identical traces after a
full load, after a same-level load and across two game starts? The save is a copy of the
user's cnpptower, tas_test_cnpp. tools/tas_tests/scripts/main_base.ltx is installed as the
default script main.ltx and autostarts after every load (tools/tas_tests/baseline.txt).

Four checks per autostart mode, two game starts each. --early chooses the modes: 0 is the
autostart after the precache and the settle check, 1 the early autostart, both (the
default) runs the two one after the other.
"""
import os

NAME = "baseline"
ORDER = 10


def run(h, options):
	h.install_scripts({"main.ltx": os.path.join(h.TESTS_DIR, "scripts", "main_base.ltx")})
	h.install_saves({"tas_test_cnpp": "cnpptower"})
	h.install_test("baseline", h.read_text(os.path.join(h.TESTS_DIR, "baseline.txt")))
	checks = []
	for early in h.early_modes(options, "both"):
		overrides = {
			"tas_replayer": "1",
			"tas_replayer_level_scripts": "0",
			"tas_replayer_saveloaded_default": "1",
			"tas_replayer_level_scripts_early": early,
			"tas_strafebot": "0",
		}
		checks += h.reload_checks("early=%s " % early, "baseline_early%s" % early, "baseline", overrides,
			("base_full", "base_quick1", "base_quick2"))
	return checks
