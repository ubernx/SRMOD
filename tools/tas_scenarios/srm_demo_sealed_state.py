"""Takes that hold the state of the program and the values of the running game (srm_demo/rec/SrmCodeState.h, SrmParams.h). What stands in
the sealed stream cannot be read here: this looks from outside at the takes and at the times.

For every renderer of TAS_RENDERERS (default renderer_r1,renderer_r2), one game: srm_demos_record 1 in the menu, the harness save,
30 s of synthetic input, a saved copy of the running take, the game saved and loaded, 10 s, recording off, a second take of 12 s in
the same process, quit. The two takes and the copy have to be closed, consistent and without a loss; the bundles of the second take
have to be the ones that its length asks for, and every beat of the first one there.
A last game quits about a second after the start of its first take, while the thread is at its first pass: the take has to be closed and
the game must not take longer than QUIT_LIMIT_S to end.
When the exe is a test build with SRM_DEMO_HOOK_TIMES: the limits of the main thread's time in the hooks (L.3).
"""
import os
import time

NAME = "srm_demo_sealed_state"
ORDER = 446
QUICK = "tas_test_srmstate"
QUIT_LINE = "[tas_test] state quit"
QUIT_LIMIT_S = 6.0


def beats_check(c, label, take):
	"""A bundle of the due size for every 5 s of the take, whatever a snapshot wrote between them."""
	last = take.end["t_us"] if take.end else 0
	missing, at = [], 0
	for k in range(1, last // c.BEAT_US + 1):
		found = next((i for i in range(at, len(take.bundles)) if take.bundles[i] >= k * c.BEAT_US and take.bundle_bytes[i] == c.beat_bytes(k)), None)
		if found is None:
			missing.append(k)
		else:
			at = found + 1
	return take.sealed_status == [0] and not missing, "%s: the sealed stream has a bundle for each of %d beats%s" % (label, last // c.BEAT_US,
		", but not for %s" % missing if missing else "")


def play(h, c, renderer):
	name = "%s_%s" % (NAME, renderer[-2:])
	lines = ["@timeout 260", "@wait_menu", "@wait_ms 1000", "srm_demos_record 1", "@wait_ms 1500", c.load_line(c.SAVE), "@wait_level"] + c.play_lines(30) + [
		"srm_demos_savecurrent state_copy", "@wait_ms 3000", "save " + QUICK, "@wait_ms 1000", "load " + QUICK, "@wait_frames 5", "@wait_level"] + c.play_lines(10) + ["srm_demos_record 0", "@wait_ms 2500",
		"srm_demos_record 1"] + c.play_lines(12) + ["@flush", "quit"]
	result = c.play(h, name, lines, c.base_config(renderer=renderer), flags=("-tas_test",))
	checks = [c.ran(h, result, renderer)]
	rows = c.describe(h, renderer, c.demo_files(h))
	checks.append((len(rows) == 3 and all(c.sound(take, report) for _, take, report in rows), "%s: two takes and the copy, closed, nothing dropped: %s" % (
		renderer, "; ".join("%s %s" % (name, report.get("File")) for name, _, report in rows) or "none")))
	for name, take, _ in rows:
		label = "%s, %s" % (renderer, name)
		checks.append(c.no_note_check(label, take))
		if take.ordinal == max(row[1].ordinal for row in rows):
			checks.append(c.sealed_check(label, take))
		elif take.reason() != "SNAPSHOT":
			checks.append(beats_check(c, label, take))
	checks += c.hook_time_checks(h, renderer, result.log_lines)
	c.set_aside(h, "%s_%s" % (NAME, renderer[-2:]))
	return checks


def quit_early(h, c, renderer):
	at = []
	lines = ["@timeout 60", "@wait_menu", "@wait_ms 1000", "srm_demos_record 1", "@wait_ms 500", "@log state quit", "@flush", "@wait_ms 600", "quit"]
	result = c.play(h, NAME + "_quit", lines, c.base_config(renderer=renderer), on_line={QUIT_LINE: lambda: at.append(time.time())})
	took = time.time() - at[0] if at else 0
	rows = c.describe(h, "quit", c.demo_files(h))
	checks = [c.ran(h, result, "quit"), (0 < took < QUIT_LIMIT_S, "quit: the game has ended %.1f s after the line before it (limit %.0f)" % (took, QUIT_LIMIT_S)),
		(len(rows) == 1 and c.sound(rows[0][1], rows[0][2]), "quit: one closed take")]
	checks += [c.sealed_check("quit", take) for _, take, _ in rows]
	c.set_aside(h, NAME + "_quit")
	return checks


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	c.set_aside(h, "left_before_" + NAME)
	h.install_saves({c.SAVE: c.SAVE_FROM})
	renderers = os.environ.get("TAS_RENDERERS", "renderer_r1,renderer_r2").split(",")
	checks = []
	for renderer in renderers:
		checks += play(h, c, renderer)
	return checks + quit_early(h, c, renderers[-1])
