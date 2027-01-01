"""The frame rate with many marker zones on the screen (2026-11-26, batched marker drawing).

One game start on the user's save cordonbox, viewed straight down as in marker_point_chain: BASE_FRAMES frames
without markers, then ZONES_X by ZONES_Z small zones in a grid around the feet (all in view, so the frustum culling
does not help: this measures the drawing itself), ZONE_FRAMES frames with them. The harness notes the wall time at the
log lines that bracket each stretch; the log is read every POLL_S = 0.5 s, so each stretch's time is good to about
0.5 s, a few per cent of a stretch of 6 s or more.

Check: the frame rate with the zones is at least MIN_RATIO of the one without. Before the batched drawing every zone
cost 13 draws with their own state changes, and this grid dropped the rate far below that.
"""
import time

NAME = "marker_zone_perf"
ORDER = 331

SOURCE = "cordonbox"
SAVE = "tas_test_mkperf"
ANCHOR = "tas_test_mkperf_anchor.ltx"
VIEW_SCRIPT = "tas_test_mkperf_view"
LEVEL = "l01_escape"
SAVE_POS = (-247.600, -24.373, -135.520)
TOP = -24.3716
BASE_FRAMES = 6000
ZONE_FRAMES = 4000
ZONES_X, ZONES_Z = 20, 15
SPACING = 0.1
HALF = 0.04
MIN_RATIO = 0.5
MARKS = ("base start", "base end", "zones start", "zones end")


def test_lines():
	lines = ["@timeout 600", "@wait_menu", "start server(%s/single/alife/load) client(localhost)" % SAVE,
		"@wait_script_start", "tas_replayer_stop", "@wait_frames 5",
		"tas_replayer_run %s" % VIEW_SCRIPT, "@wait_script_start", "@wait_frames 30", "tas_replayer_stop", "@wait_frames 30",
		"tas_marker_remove_all", "@wait_frames 30",
		"@log mkperf base start", "@flush", "@wait_frames %d" % BASE_FRAMES, "@log mkperf base end", "@flush"]
	zones = []
	for i in range(ZONES_X):
		for k in range(ZONES_Z):
			x = SAVE_POS[0] + (i - (ZONES_X - 1) * 0.5) * SPACING
			z = SAVE_POS[2] + (k - (ZONES_Z - 1) * 0.5) * SPACING
			zones.append("tas_marker_zone %.4f,%.4f,%.4f|%.3f,%.3f,%.3f,0,0" % (x, TOP + HALF, z, HALF, HALF, HALF))
	lines += ["@same_frame %d" % len(zones)] + zones
	lines += ["@wait_frames 30", "tas_marker_list", "@log mkperf zones start", "@flush", "@wait_frames %d" % ZONE_FRAMES,
		"@log mkperf zones end", "@flush", "tas_marker_remove_all", "@flush", "quit", ""]
	return lines


def run(h, options):
	c = h.scenario_helper("elev_common")
	h.install_user_save(SOURCE, SAVE)
	h.install_appdata_script(ANCHOR, c.anchor_text({"level": LEVEL, "pos": list(SAVE_POS)}))
	h.install_appdata_script(VIEW_SCRIPT + ".ltx", c.script("pitch(89.0);waitPH(2);"))
	h.install_test(NAME, "\n".join(test_lines()))
	h.write_config(c.config(), NAME)
	seen = {}

	def stamp(mark):
		return lambda: seen.setdefault(mark, time.time())

	result = h.run_game(600, on_line={"[tas_test] mkperf %s" % mark: stamp(mark) for mark in MARKS})
	lines = result.log_lines
	checks = []
	zone_lines = [line for line in lines if "zone  #" in line]
	checks.append((len(zone_lines) == ZONES_X * ZONES_Z, "%s: %d zones listed (expected %d)" % (NAME, len(zone_lines), ZONES_X * ZONES_Z)))
	if all(mark in seen for mark in MARKS):
		base = BASE_FRAMES / max(seen["base end"] - seen["base start"], 1e-3)
		zones = ZONE_FRAMES / max(seen["zones end"] - seen["zones start"], 1e-3)
		print("NOTE %s: %.1f frames/s without markers, %.1f frames/s with %d zones (ratio %.2f)" % (NAME, base, zones,
			ZONES_X * ZONES_Z, zones / base), flush=True)
		checks.append((zones >= MIN_RATIO * base, "%s: the rate with the zones is %.2f of the rate without (at least %.2f)" % (NAME,
			zones / base, MIN_RATIO)))
	else:
		checks.append((False, "%s: the timing lines were not all seen: %s" % (NAME, sorted(seen))))
	bad = [line for line in lines if line.startswith("[tas_") and ("error" in line.lower() or "FATAL" in line)]
	checks.append((not bad, "%s: no error line" % NAME if not bad else "%s: error lines: %s" % (NAME, bad[:3])))
	problem = h.run_problem(result)
	checks.append((not problem, "%s: no run problem" % NAME if not problem else "%s: run problem: %s" % (NAME, problem)))
	return checks
