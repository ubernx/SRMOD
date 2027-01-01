"""Which start of the user's Bar route gives which pairs (plan 3 Task 18, steps 1 and 3).

The route is the Bar fixture, the user's barlift.ltx (bar_fixture, rulings S-48, S-65). On this build it gives
14.235|9.777 at its first jump and finishes (play test P3: the last landing at tick 2119, the script's end at
tick 2199 with the lift onto the roof). This scenario sweeps the script's start and reports, per variant, the
jmax|gap pair of every jump against the table (barstrafed_common.read_table).

A variant changes only the script's start: "waitPH(N);" as a line of its own in front of the script's first
line (N from 0 to 10), or no line at all ("none", the fixture's text). The grammar takes any number there, and
a wait may be the first item of a script (it opens the first node). As the first item it begins on the
script's first tick and resolves at the earliest on the next advancing tick, so waitPH(0) waits as long as
waitPH(1) (measured: e1_w0 and e1_w1, e0_w0 and e0_w1 give the same pairs); from N = 1 on it waits N physics
steps. Each mode therefore has 11 distinct starts, not 12. Each variant runs in both start modes:
e1 is the user's early autostart (tas_replayer_level_scripts_early 1), e0 the autostart after the precache
and the settle check. Everything else is the user's configuration (barstrafed_common.USER_VALUES).

A variant's script is derived from the fixture without its [editor] section (bar_fixture.without_editor) with
that one line added; "none" is the fixture's text unchanged. It is installed in the private script root under
the key tas_test_bss.ltx (every other active level script of l05_bar in the config folder is switched off for
the run by an override in the private script root, h.hide_level_scripts). Every variant has a game start of its
own: the save is loaded from the main menu, the script autostarts by its start zone, its trace is armed,
and the run lasts at most ROUTE_FRAMES frames (a route that stalls at a zone never ends by itself; a route
that does not stall ends before the cap). With TAS_BS_START_TWICE=1 the save is loaded a second time from
inside the level in the same game start and the variant runs again.

Environment (the harness's command line has no options for this):
  TAS_BS_START        comma-separated variant ids, for example "e1_none,e1_w0,e0_w3", or "all" for all 24
                      (about 24 game starts); default e1_none,e0_none (the fixture's text in both modes)
  TAS_BS_START_SAVE   the save the runs start from: a name in the user's saves folder; default
                      tas_barstrafed, the fixture's save, copied under its own name (bar_fixture.install_save).
                      Any other name is copied (never loaded in place) to tas_test_bss, and the variant's
                      save_name line becomes tas_test_bss. A name the user's folder does not have stops the
                      scenario (FileNotFoundError)
  TAS_BS_START_TWICE  1: every variant runs twice (main menu load, then a load inside the level)
  TAS_BS_START_SAVES  1: no runs; every save of the user's folder is copied to tas_test_u_<name> and
                      "tas_editor_saves" lists the level and the actor's position of each (step 3)
  TAS_BS_START_VALUES console values that differ from the user's for these runs, "key=value,key=value"
                      (not a start variant: for the cheap checks outside the script, such as the pace)
  TAS_BS_START_LABEL  a word put in front of the run labels and the kept traces of such runs
  TAS_BS_START_OLD    <n>: step 4, the build before the editor (761d1065 with the test driver of plan 1
                      Task 1 and its background window, commit 66ef0bb2, built in a scratch worktree and
                      run with this harness copied there). The fixture's text unchanged (under the key
                      tas_test_bss.ltx, save tas_barstrafed: not run since the move to the fixture), in the user's
                      start mode; n game starts, each a load from the main menu and a load inside the level.
                      That build has no speedometer log and its test driver only the waits @wait_menu,
                      @wait_level, @wait_frames, @wait_ms, @wait_script: the pairs come from the traces
                      (trace_pairs()), and a run is the RUN_FRAMES_OLD frames after the level is ready.
  TAS_BS_START_REFERENCE  with TAS_BS_START_OLD: a trace of this build's run of the same start (for
                      example barstrafed_start_fixture_bss_e1_none_full.txt); every old trace is compared
                      with it record by record up to the reference's last landing, once from record 1 and
                      once from record 2 (record 1 differs in the last bits of vel.x in most runs)
  TAS_BS_START_OLD_FIRST  with TAS_BS_START_OLD: the number of the first game start (default 1), so that
                      the starts of several calls get distinct trace names

Per variant one NOTE line "start <id>: ..." (the table row: pairs, leading jumps equal to the table,
jumps equal anywhere, script end, last landing) and the checks:
- "start <id> ran to its cap or its end": the game start finished undisturbed, the run left a trace, and
  the script either finished or ran its ROUTE_FRAMES frames;
- "start <id> twice, same pairs" (with TAS_BS_START_TWICE=1): both runs gave the same pair at every jump.
With TAS_BS_START_OLD one NOTE line per old run (its pairs, and where its trace parts from the reference)
and the check "old build runs complete".
"""
import math
import os
import re

NAME = "barstrafed_start"
ORDER = 211

SCRIPT_KEY = "tas_test_bss.ltx"		# the private script root's key of the variant (ruling S-65)
SAVE = "tas_test_bss"		# the copy of a TAS_BS_START_SAVE other than the default
DEFAULT_SAVE = "tas_barstrafed"		# the fixture's save_name (bar_fixture.SAVE), copied under its own name
# Frames a run may last. The fixture finishes at tick 2199 in the early start (play test P3, 2026-11-22: last
# landing at tick 2119, then the lift onto the roof), so 2600 leaves 400 frames of room for a later start.
ROUTE_FRAMES = 2600
GAME_TIMEOUT_S = 240
WAITS = ["none"] + ["w%d" % n for n in range(0, 11)]
VARIANTS = ["e1_" + w for w in WAITS] + ["e0_" + w for w in WAITS]
# The run without options (and so the scenario's part of "tas_harness.py all"): the fixture's text unchanged in
# both start modes, two game starts. The whole sweep is TAS_BS_START=all.
DEFAULT_VARIANTS = ["e1_none", "e0_none"]


def selected_variants():
	text = os.environ.get("TAS_BS_START", "").strip()
	if not text:
		return list(DEFAULT_VARIANTS)
	if text == "all":
		return list(VARIANTS)
	chosen = [item.strip() for item in text.split(",") if item.strip()]
	unknown = [item for item in chosen if item not in VARIANTS]
	if unknown:
		raise ValueError("unknown variants %s (known: %s)" % (", ".join(unknown), ", ".join(VARIANTS)))
	return chosen


def variant_text(source, variant):
	"""The script with the variant's line in front of its first line (after "[script_event]")."""
	wait = variant.split("_", 1)[1]
	if wait == "none":
		return source
	marker = "[script_event]"
	at = source.find(marker)
	if at < 0:
		raise ValueError("no [script_event] in the script")
	end = source.find("\n", at) + 1
	if end == 0:
		# "[script_event]" is the file's last line and has no line end: give it one.
		ending = "\r\n" if "\r\n" in source else "\n"
		return source + ending + "waitPH(%s);%s" % (wait[1:], ending)
	ending = "\r\n" if source[end - 2:end] == "\r\n" else "\n"
	return source[:end] + "waitPH(%s);%s" % (wait[1:], ending) + source[end:]


def fixture_variant(fixture, variant, save=DEFAULT_SAVE):
	"""The variant's script from the fixture: for "none" with the default save the fixture's text unchanged;
	otherwise derived from the fixture without its [editor] section with the variant's line, and with another
	save its save_name line set to that save."""
	if variant.endswith("_none") and save == DEFAULT_SAVE:
		return fixture.text()
	text = variant_text(fixture.without_editor(fixture.text()), variant)
	if save != DEFAULT_SAVE:
		text = re.sub(r"^save_name[ \t]*=[^\r\n]*", "save_name = " + save, text, count=1, flags=re.M)
	return text


def run_lines(run_label, trace, load):
	return ["@log barstrafed run %s" % run_label, "tas_trace " + trace, load, "@wait_script_start",
		"@wait_frames %d" % ROUTE_FRAMES, "tas_replayer_stop", "@wait_frames 5"]


def list_saves(h, common):
	"""Step 3: the level and the actor's position of every save of the user's folder."""
	source_dir = os.path.join(h.USER_APPDATA, "savedgames")
	names = sorted(name[:-4] for name in os.listdir(source_dir) if name.lower().endswith(".sav"))
	for name in names:
		h.install_user_save(name, "tas_test_u_" + name)
	test = "barstrafed_start_saves"
	h.install_test(test, "\n".join(["@timeout 100", "@wait_menu", "tas_editor_saves", "@flush", "quit", ""]))
	h.write_config(dict(common.USER_VALUES), test)
	result = h.run_game(120)
	problem = h.run_problem(result)
	found = [line for line in result.log_lines if line.startswith("[tas_editor] save name=tas_test_u_")]
	zone = (327.039, 5.042, -161.451)
	inside = []
	for line in found:
		print("NOTE " + line, flush=True)
		fields = dict(part.split("=", 1) for part in line.split()[1:] if "=" in part)
		try:
			x, y, z = (float(value) for value in fields.get("pos", "").split(","))
		except ValueError:
			continue
		if all(abs(a - b) <= 0.2 for a, b in zip((x, y, z), zone)):
			inside.append(fields["name"][len("tas_test_u_"):])
	print("NOTE saves in the start zone: %s" % (", ".join(inside) or "none"), flush=True)
	text = "start saves listed (%d of %d)" % (len(found), len(names))
	ok = not problem and len(found) == len(names)
	return [(ok, text if ok else "%s: %s" % (text, problem or "missing lines"))]


def row(user_pairs, jumps):
	"""(pairs text, leading equal, equal anywhere, last landing tick) of one run."""
	pairs = [(jmax, gap) for _, _, _, jmax, gap in jumps]
	leading = 0
	while leading < len(pairs) and leading < len(user_pairs) and pairs[leading] == user_pairs[leading]:
		leading += 1
	anywhere = sum(1 for i, pair in enumerate(pairs) if i < len(user_pairs) and pair == user_pairs[i])
	last = jumps[-1][2] if jumps else -1
	return " ".join("%s|%s" % pair for pair in pairs), leading, anywhere, last


def trace_record_list(common, path):
	"""The records of a trace in their order, as barstrafed_common.read_trace() reads them:
	[(x, y, z, vx, vy, vz, airborne)]; [] without the file."""
	_, records = common.read_trace(path)
	return [records[tick] for tick in sorted(records)]


def trace_pairs(records):
	"""[(takeoff record, landing record, jmax, gap)] of every airborne phase of a trace's records (a list as
	trace_record_list() gives it; the record numbers are list indices, counted from 0).

	The speedometer's values as Task 17 matched them to the trace: the take-off is the first record with
	airborne 1, the landing the next record with airborne 0; jmax is the largest horizontal speed of the
	records from the take-off up to the one before the landing, gap the horizontal distance between the
	positions at the take-off and at the landing. Values are texts with 3 decimals, as the speedometer
	draws them."""
	pairs, takeoff = [], None
	for index, record in enumerate(records):
		if record[6] == 1 and takeoff is None:
			takeoff = index
		elif record[6] == 0 and takeoff is not None:
			a, b = records[takeoff], record
			gap = math.sqrt((b[0] - a[0]) ** 2 + (b[2] - a[2]) ** 2)
			jmax = max(math.sqrt(r[3] ** 2 + r[5] ** 2) for r in records[takeoff:index])
			pairs.append((takeoff, index, "%.3f" % jmax, "%.3f" % gap))
			takeoff = None
	return pairs


def first_parting(path_a, path_b, last_record, first=1):
	"""The first record from record <first> up to <last_record> in which two traces differ (fields 3 to 13:
	position, velocity, view, movement state, airborne), as "record <n> field <name>", or "" when they agree.

	Records are counted from 1, as tools/tas_trace_compare.py counts them (record 1 is the script's first
	tick), and matched by their order, not by their tick: the old build's traces start on other ticks.
	barstrafed_common.first_difference_through() matches by tick and needs equal start ticks."""
	names = ("pos.x", "pos.y", "pos.z", "vel.x", "vel.y", "vel.z", "yaw", "pitch", "mstate", "mstate_wishful", "airborne")
	rows = []
	for path in (path_a, path_b):
		with open(path, "r", encoding="ascii", errors="replace") as f:
			rows.append([line.split() for line in f if line.strip() and not line.startswith("#")])
	for number in range(first, last_record + 1):
		if number > len(rows[0]) or number > len(rows[1]):
			return "record %d missing" % number
		a, b = rows[0][number - 1][3:14], rows[1][number - 1][3:14]
		if a != b:
			at = next(i for i in range(len(a)) if a[i] != b[i])
			return "record %d field %s" % (number, names[at])
	return ""


RUN_FRAMES_OLD = 3900


def run_old(h, common, starts):
	"""Step 4: the fixture's text, unchanged, on the build before the editor (see TAS_BS_START_OLD)."""
	fixture = h.scenario_helper("bar_fixture")
	fixture.install_save(h)
	h.install_appdata_script(SCRIPT_KEY, fixture.text())
	h.hide_level_scripts("l05_bar")
	reference = os.environ.get("TAS_BS_START_REFERENCE", "").strip()
	reference_pairs = trace_pairs(trace_record_list(common, reference)) if reference else []
	reference_jumps = [p for p in reference_pairs if float(p[3]) >= common.JUMP_MIN_GAP]
	# The last landing as a record number counted from 1 (trace_pairs() counts from 0).
	last_landing = reference_jumps[-1][1] + 1 if reference_jumps else 0
	table_pairs = common.read_table()
	problems, count = [], 0
	first = int(os.environ.get("TAS_BS_START_OLD_FIRST", "1"))
	for start in range(first, first + starts):
		test = "bso_s%d" % start
		lines = ["@timeout %d" % (GAME_TIMEOUT_S - 20), "@wait_menu"]
		for name, load in (("full", "start server(%s/single/alife/load) client(localhost)" % DEFAULT_SAVE), ("reload", "load " + DEFAULT_SAVE)):
			trace = "bso_s%d_%s" % (start, name)
			h.keep_trace(trace, "stale")
			lines += ["@log barstrafed run old_s%d_%s" % (start, name), "tas_trace " + trace, load, "@wait_frames 3",
				"@wait_level", "@wait_frames %d" % RUN_FRAMES_OLD, "tas_replayer_stop", "@wait_frames 5"]
		lines += ["@flush", "quit", ""]
		h.install_test(test, "\n".join(lines))
		h.write_config(dict(common.USER_VALUES), test)
		result = h.run_game(GAME_TIMEOUT_S)
		problem = h.run_problem(result)
		if problem:
			problems.append("start %d: %s" % (start, problem))
		for name in ("full", "reload"):
			trace = h.keep_trace("bso_s%d_%s" % (start, name), "barstrafed_start_old")
			records = h.trace_records(trace)
			if records is None:
				problems.append("s%d_%s: no trace" % (start, name))
				continue
			count += 1
			pairs = trace_pairs(trace_record_list(common, trace))
			jumps = [p for p in pairs if float(p[3]) >= common.JUMP_MIN_GAP]
			leading = 0
			while leading < len(jumps) and leading < len(table_pairs) and (jumps[leading][2], jumps[leading][3]) == table_pairs[leading]:
				leading += 1
			if reference:
				# Record 1 (the script's first tick) differs in the last bits of vel.x in most runs; the second
				# parting, from record 2 on, is where the runs really go apart.
				parting = "%s, after record 1: %s" % (first_parting(reference, trace, last_landing) or "identical",
					first_parting(reference, trace, last_landing, first=2) or "identical")
			else:
				parting = "no reference"
			print("NOTE old s%d_%s: trace %d records, jumps %d, leading equal %d, against this build through record %d "
				"(counted from 1): %s, pairs %s (take-off and landing records counted from 0)" % (start, name, records,
				len(jumps), leading, last_landing, parting, " ".join("%s|%s@%d-%d" % (p[2], p[3], p[0], p[1]) for p in jumps)),
				flush=True)
	text = "old build runs complete (%d runs in %d game starts)" % (count, starts)
	return [(not problems, text if not problems else "%s: %s" % (text, "; ".join(problems)))]


def run(h, options):
	common = h.scenario_helper("barstrafed_common")
	if os.environ.get("TAS_BS_START_SAVES") == "1":
		return list_saves(h, common)
	if os.environ.get("TAS_BS_START_OLD"):
		return run_old(h, common, int(os.environ["TAS_BS_START_OLD"]))
	variants = selected_variants()
	twice = os.environ.get("TAS_BS_START_TWICE") == "1"
	save_source = os.environ.get("TAS_BS_START_SAVE", DEFAULT_SAVE).strip() or DEFAULT_SAVE
	save_label = "" if save_source == DEFAULT_SAVE else save_source + "_"
	label = os.environ.get("TAS_BS_START_LABEL", "").strip()
	if label:
		save_label = label + "_" + save_label
	extra = dict(item.split("=", 1) for item in os.environ.get("TAS_BS_START_VALUES", "").split(",") if "=" in item)

	fixture = h.scenario_helper("bar_fixture")
	save = DEFAULT_SAVE if save_source == DEFAULT_SAVE else SAVE
	if save == DEFAULT_SAVE:
		fixture.install_save(h)
	else:
		h.install_user_save(save_source, SAVE)
	table_pairs = common.read_table()
	checks = []
	for variant in variants:
		early = variant[1]
		h.install_appdata_script(SCRIPT_KEY, fixture_variant(fixture, variant, save))
		h.hide_level_scripts("l05_bar")		# after the first install; a later call finds the overrides there and writes nothing
		values = dict(common.USER_VALUES)
		values["tas_replayer_level_scripts_early"] = early
		values.update(extra)
		test = "bss_" + variant
		names = ["full", "reload"] if twice else ["full"]
		lines = ["@timeout %d" % (GAME_TIMEOUT_S - 20), "@wait_menu"]
		for name in names:
			trace = "bss_%s_%s" % (variant, name)
			h.keep_trace(trace, "stale")
			load = "start server(%s/single/alife/load) client(localhost)" % save if name == "full" else "load " + save
			lines += run_lines("%s%s_%s" % (save_label, variant, name), trace, load)
		lines += ["@flush", "quit", ""]
		h.install_test(test, "\n".join(lines))
		h.write_config(values, test)
		result = h.run_game(GAME_TIMEOUT_S)
		problem = h.run_problem(result)
		per_run = common.lines_by_run(result.log_lines)
		problems = [problem] if problem else []
		seen = []
		for name in names:
			run_label = "%s%s_%s" % (save_label, variant, name)
			logged = per_run.get(run_label, [])
			finished = "[tas_replayer] script finished" in logged
			all_landings = common.landings(logged)
			jumps = common.jumps(all_landings)
			trace = h.keep_trace("bss_%s_%s" % (variant, name), "barstrafed_start_" + (save_label or "fixture_").rstrip("_"))
			records = h.trace_records(trace)
			if records is None:
				problems.append("%s: no trace" % name)
			elif not finished and records < ROUTE_FRAMES:
				problems.append("%s: neither finished nor %d frames (trace %d records)" % (name, ROUTE_FRAMES, records))
			pairs, leading, anywhere, last = row(table_pairs, jumps)
			print("NOTE start %s%s %s: early=%s jumps %d, leading equal %d, equal anywhere %d, end %s, last landing tick %d, "
				"trace %s records, pairs %s" % (save_label, variant, name, early, len(jumps), leading, anywhere,
				"yes" if finished else "no", last, records, pairs), flush=True)
			seen.append(pairs)
		text = "start %s%s ran to its cap or its end" % (save_label, variant)
		checks.append((not problems, text if not problems else "%s: %s" % (text, "; ".join(problems))))
		if twice:
			same = len(seen) == 2 and seen[0] == seen[1] and bool(seen[0])
			checks.append((same, "start %s%s twice, same pairs" % (save_label, variant) if same else
				"start %s%s twice, same pairs: %s" % (save_label, variant, " / ".join(seen))))
	return checks
