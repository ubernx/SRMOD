"""stamina_levelloads: a MEASUREMENT tool, not a regression check. The "[tas] load:" wall time of a real level-change load
into every single-player level, on this PC, for the per-level table of xr_3da/TASStaminaMapswitch.h (c_level_loads).

How: an editor start-state job of plain script type "level" from an arrival point ("tas_editor_new <project> level <level>
arrival <index> <base save>", TasEdJobs.cpp) loads the base save and sends the engine's own M_CHANGE_LEVEL to that arrival
(CJob::SendLevelChange): a real level change, autosave written by the server and the destination booted from it. The job is
cancelled at the acceptance page ("tas_editor_job cancel"), so it writes no project save and no script, and the user's
autosave is put back. One base save for every destination (Cordon, tas_srm_escape, copied as tas_test_slbase) keeps the
source-level part of every load equal.

The load line of a sample is the first "[tas] load: N ms ..." after the job's "job status: changing level" line (the base
save's own load logs one too, before it). The destination is confirmed by the "* Loading HOM:" line (or the "Occlusion map ... not found" warning of a level without one)
after "changing level".

Runs: one discovery start ("tas_editor_arrivals <level>" for every level; the arrival of index 0 is used), then
SL_SAMPLES rounds (default 3); a round visits every level once, SL_GROUP levels per game start (default 6), so each sample is
the level's first visit in its process. A (level, round) without a sample (a failed job ends the start at the driver's
timeout) is tried once more in a start of its own.

Options: SL_LEVELS=l05_bar,l02_garbage (subset), SL_SAMPLES=3, SL_GROUP=6, SL_BASE=tas_srm_escape (existing save name).
"tas_harness.py all" skips it (one PASS note, no game start) unless SL_RUN=1; "tas_harness.py stamina_levelloads" runs it.
The rows go to intermediate/tas_tests/stamina_levelloads.txt. Each level is one check: PASS with 2 samples or more.
"""
import os
import re
import shutil
import tempfile

NAME = "stamina_levelloads"
ORDER = 9002

LEVELS = ("l01_escape", "l02_garbage", "l03_agroprom", "l03u_agr_underground", "l04_darkvalley", "l04u_labx18", "l05_bar",
	"l06_rostok", "l07_military", "l08_yantar", "l08u_brainlab", "l10_radar", "l10u_bunker", "l11_pripyat", "l12_stancia",
	"l12_stancia_2", "l12u_sarcofag", "l12u_control_monolith")
BASE_SAVE = "tas_test_slbase"
LEFTOVERS = ("tas_test_escape.ltx", "tas_test_fpause.ltx", "tas_test_pulses.ltx", "pt_decimals.ltx")
LOAD = re.compile(r"\[tas\] load: (\d+) ms from the last frame before the load to the client's game time")
CREDIT = re.compile(r"\[tas\] map switch: stamina ([-0-9.]+) -> ([-0-9.]+) \((\w+): (\d+) ms .*; this load (-?\d+) ms; save (\S+)\)")
# l10u_bunker and l12u_sarcofag have no level.hom: the engine warns "Occlusion map '...' not found" for them instead.
HOM = re.compile(r"(?:\* Loading HOM: |WARNING: Occlusion map ').*levels\\([^\\]+)\\level\.hom", re.IGNORECASE)
CHANGING = "[tas_editor] job status: changing level"


def project(level, round_no):
	return "sl_%s_%d" % (level.replace("_", ""), round_no)


def median(values):
	s = sorted(values)
	n = len(s)
	if not n:
		return None
	return s[n // 2] if n % 2 else (s[n // 2 - 1] + s[n // 2]) / 2.0


def job_lines(level, index, round_no):
	name = project(level, round_no)
	return ["@log sl begin %s %d" % (level, round_no),
		"tas_editor_new %s level %s arrival %d %s" % (name, level, index, BASE_SAVE),
		"@wait editor job_accept", "tas_editor_job", "tas_editor_job cancel",
		"@wait editor job_done", "tas_editor_job",
		"@log sl end %s %d" % (level, round_no)]


def parse_block(lines, level, round_no):
	"""(sample dict or None, why) for the block of one job in a run's log lines."""
	begin = "[tas_test] sl begin %s %d" % (level, round_no)
	end = "[tas_test] sl end %s %d" % (level, round_no)
	try:
		b = lines.index(begin)
	except ValueError:
		return None, "no begin line"
	e = next((i for i in range(b, len(lines)) if lines[i] == end), len(lines))
	block = lines[b:e]
	statuses = [l[len("[tas_editor] job status: "):] for l in block if l.startswith("[tas_editor] job status: ")]
	c = next((i for i, l in enumerate(block) if l.startswith(CHANGING)), -1)
	if c < 0:
		return None, "no 'changing level' status (statuses: %s)" % " -> ".join(statuses)
	base = [int(m.group(1)) for m in (LOAD.search(l) for l in block[:c]) if m]
	after = [(i, int(m.group(1))) for i, m in ((i, LOAD.search(l)) for i, l in enumerate(block) if i > c) if m]
	homs = [m.group(1).lower() for m in (HOM.search(l) for l in block[c:]) if m]
	credit = [m for m in (CREDIT.search(l) for l in block[c:]) if m]
	if not after:
		return None, "no '[tas] load:' line after 'changing level' (statuses: %s)" % " -> ".join(statuses)
	# One '[tas] load:' line per full load (a new CLevel): the first one after 'changing level' is the destination's load.
	sample = {"ms": after[0][1], "base_ms": base[0] if base else None, "hom": homs[0] if homs else None,
		"credit": credit[0].group(0) if credit else None, "this_load": int(credit[0].group(5)) if credit else None,
		"statuses": statuses, "complete": e < len(lines)}
	if sample["hom"] != level:
		return None, "destination geometry %s is not %s" % (sample["hom"], level)
	return sample, ""


def run(h, options):
	if getattr(options, "scenario", "") == "all" and os.environ.get("SL_RUN", "") != "1":
		return [(True, "stamina_levelloads skipped: a measurement tool, not run by 'all' (SL_RUN=1 runs it)")]
	c = h.scenario_helper("job_common")
	levels = [l.strip() for l in os.environ.get("SL_LEVELS", ",".join(LEVELS)).split(",") if l.strip()]
	samples_wanted = int(os.environ.get("SL_SAMPLES", "3"))
	group = max(1, int(os.environ.get("SL_GROUP", "6")))
	base_source = os.environ.get("SL_BASE", "tas_srm_escape")
	checks = []
	scripts_dir = os.path.join(h.APPDATA, "tas_scripts")
	h.make_dirs(scripts_dir)
	saves = h.saves_dir()
	aside = tempfile.mkdtemp(prefix="tas_sl_aside_")
	left = []
	for name in LEFTOVERS:
		path = os.path.join(scripts_dir, name)
		if os.path.isfile(path):
			target = os.path.join(aside, name)
			shutil.move(path, target)
			left.append((target, path))
	saves_before = set(n.lower() for n in os.listdir(saves)) if os.path.isdir(saves) else set()
	rows = []
	try:
		h.install_saves({BASE_SAVE: base_source})
		c.ensure_user_save(h, c.autosave_name())
		config = dict(c.OVERRIDES)
		config["tas_stamina_mapswitch"] = "1"

		# Discovery.
		h.install_test("sl_discovery", "\n".join(["@timeout 120", "@wait_menu"] + ["tas_editor_arrivals " + l for l in levels]
			+ ["@flush", "quit", ""]))
		h.write_config({"tas_replayer": "0"}, "sl_discovery")
		r0 = h.run_game(timeout_s=240)
		arrivals = {}
		for m in (c.ARRIVAL_LINE.match(l) for l in r0.log_lines):
			if m:
				arrivals.setdefault(m.group(1).lower(), []).append(m)
		pick = {}
		for level in levels:
			found = arrivals.get(level.lower(), [])
			zero = [m for m in found if m.group(7) == "0"]
			if zero:
				pick[level] = (0, zero[0].group(2), zero[0].group(3))
			h.note("arrivals %s: %s" % (level, "; ".join("%s from=%s changer=%s" % (m.group(7), m.group(2), m.group(3)) for m in found) or "none"))
			rows.append("arrival %s: %s" % (level, "; ".join("index %s from %s changer %s" % (m.group(7), m.group(2), m.group(3)) for m in found) or "none"))
		problem = h.run_problem(r0)
		checks.append((not problem, "stamina_levelloads discovery run%s" % (": " + problem if problem else "")))

		results = dict((l, {}) for l in levels)
		reasons = dict((l, []) for l in levels)
		todo = [l for l in levels if l in pick]
		for l in levels:
			if l not in pick:
				reasons[l].append("no arrival point listed")

		def one_start(label, jobs):
			lines = ["@log sl start %s" % label, "@timeout 300", "@wait_menu"]
			for level, round_no in jobs:
				c.project_files(h, project(level, round_no))
				lines += job_lines(level, pick[level][0], round_no)
			lines += ["@log sl stop %s" % label, "@flush", "quit", ""]
			h.install_test("sl_" + label, "\n".join(lines))
			h.write_config(config, "sl_" + label)
			r = h.run_game(timeout_s=200 + 150 * len(jobs))
			prob = h.run_problem(r)
			if prob:
				h.note("start %s: %s" % (label, prob))
				rows.append("start %s problem: %s" % (label, prob))
			log = [l.rstrip() for l in r.log_lines]
			for line in log:
				if line.startswith(("[tas] load:", "[tas] map switch:", CHANGING, "[tas_test] sl ", "[tas_editor] error")) or HOM.search(line):
					rows.append("%s log %s" % (label, line))
			for level, round_no in jobs:
				sample, why = parse_block(log, level, round_no)
				if sample:
					results[level][round_no] = sample
					h.note("%s round %d: %d ms (base load %s ms, credit %s)" % (level, round_no, sample["ms"], sample["base_ms"], sample["credit"]))
					if sample["statuses"] and sample["statuses"][-1] != "cancelled":
						rows.append("%s round %d last status %s" % (level, round_no, sample["statuses"][-1]))
				else:
					reasons[level].append("round %d: %s%s" % (round_no, why, ("; run: " + prob) if prob else ""))
					h.note("%s round %d: no sample: %s" % (level, round_no, why))

		for round_no in range(1, samples_wanted + 1):
			for g in range(0, len(todo), group):
				chunk = todo[g:g + group]
				one_start("r%d_g%d" % (round_no, g // group), [(l, round_no) for l in chunk])
		for level in todo:
			for round_no in range(1, samples_wanted + 1):
				if round_no not in results[level]:
					one_start("retry_%s_%d" % (level.replace("_", ""), round_no), [(level, round_no)])

		for level in levels:
			got = [results[level][r]["ms"] for r in sorted(results[level])]
			med = median(got)
			credit_keys = sorted(set(s["credit"].split("(")[1].split(":")[0] for s in results[level].values() if s["credit"]))
			text = "stamina_levelloads %s: samples %s ms, median %s ms; base loads %s ms; credit keys %s%s" % (
				level, got, med, [results[level][r]["base_ms"] for r in sorted(results[level])], credit_keys or "-",
				("; problems: " + " | ".join(reasons[level])) if reasons[level] else "")
			rows.append(text)
			checks.append((len(got) >= 2, text))
	finally:
		for target, path in left:
			if os.path.exists(path):
				os.remove(path)
			shutil.move(target, path)
		shutil.rmtree(aside, ignore_errors=True)
		h.write_text(os.path.join(h.OUT_DIR, "stamina_levelloads.txt"), "\n".join(rows) + "\n")
		if os.path.isdir(saves):
			new = sorted(n for n in os.listdir(saves) if n.lower() not in saves_before)
			if new:
				h.note("files new in the saves folder after the runs (before cleanup()): %s" % new)
	return checks
