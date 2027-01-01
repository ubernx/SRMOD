"""The user's Bar route replays the same every time, outside the editor (plan 3 Task 17, step 2).

The route is the Bar fixture, the user's barlift.ltx (bar_fixture.text(), bytes unchanged; rulings S-48,
S-65), installed in the private script root under the key tas_test_bso.ltx, never in gamedata/config. It is
the only active level script: every other one of l05_bar in the config folder is switched off for the run by
an override in the private script root (h.hide_level_scripts). The configuration is the user's own
(barstrafed_common.user_values: read from the user's user.ltx at run time): early autostart, the default
script after a load, lockstep off with its automatic switch at the real pace, the strafebot with the user's
margins, and the speedometer with srm_speedometer_log on.

Per game start, the save tas_barstrafed (the user's, copied under its own name by bar_fixture.install_save)
is loaded from the main menu and then from inside the level as often as RELOADS says; the script autostarts
by its start zone after every load. Every run arms its own trace and leaves the speedometer's line per
landing. A run lasts at most ROUTE_FRAMES frames of its start mode: the route finishes before that (at tick
2199 in the early start, with the lift onto the roof), and a route that went astray and waits at a zone it
never reaches is stopped there.

The route of a run is the part before its first side contact (barstrafed_common.route_landings): after a
load from inside the level the Bar's pseudodogs can reach the actor at another tick in every run (plan 3
Task 19; once, Task 17 fix round 1, during jump 10 of the old route). A contact in the tail does not fail the
checks; one inside the route does, because the route then differs (ruling 2).

Checks per start mode:
- "runs complete": every game start finished undisturbed (no timeout, nothing typed) and every run left a
  trace. How many runs reached the script's end is part of the line, not a condition: a route that ends
  early is what the jump checks show.
- "jump <i> one pair": the i-th jump of the route (barstrafed_common.jumps of the route landings) gave one
  (jmax, gap) pair in every run; a run without an i-th jump gives the pair "none|none". The line names the
  table's pair (barstrafed_common.read_table) and every pair seen with its count, and when several were
  seen, the runs of each. A single pair that differs from the table is a NOTE line, not a failure (the
  user's ruling; ruling S-65: a pair that all runs give alike, but off the table, replaces the table's row).
- "traces identical through the route's last landing": every run's trace equals the first run's up to the
  trace tick of the last route landing of any run (barstrafed_common.first_difference_through); a tick one
  of them lacks and different start ticks fail.
- "all traces identical": the whole traces (tools/tas_trace_compare.py). The pass condition only when every
  run reached the script's end (there is no tail to stand in); otherwise one NOTE line per run with the
  first differing record and field and the run's first side contact.
- "no side contact on the route of a run after a full load" (floor_checks): a run after a load from the
  main menu with a side contact before its last jump fails, so that a neighbour that touched every run at
  the same tick cannot shorten every route unseen.
- "speedometer values match the trace": every landing's logged jmax and gap are what the trace gives
  (barstrafed_common.speedometer_problems): the log line carries the speedometer's values.

--early chooses the start mode; the default is 1, the user's. "--early 0" runs the other mode for
information: one game start, two runs. A run that the harness's time limit or a person cut short shows in
"runs complete"; the other checks then compare what the runs that happened left.
"""
import os

NAME = "barstrafed_outside"
ORDER = 210

SCRIPT_KEY = "tas_test_bso.ltx"		# the private script root's key of the fixture (ruling S-65)
SAVE = "tas_barstrafed"		# the fixture's save_name, bar_fixture.SAVE
# Loads from inside the level after the full load, one entry per game start: 3 game starts, 10 runs. The
# runs are paced at the real time (the user's tas_lockstep_realtime 1), about 30 s each, and the game slot
# is given up between two game starts: four starts did not fit into the ten minutes a call may take.
RELOADS = {"1": (3, 2, 2), "0": (1,)}
GAME_TIMEOUT_S = 300
# Frames a run may last, per start mode. In the user's start mode the fixture finishes at tick 2199 (play
# test P3, 2026-11-22: last landing at tick 2119, then the lift onto the roof), so 2600 leaves 400 frames of
# room; the other mode starts later and keeps the old route's 4500.
ROUTE_FRAMES = {"1": 2600, "0": 4500}


def run_names(start, reloads):
	return ["s%d_full" % start] + ["s%d_reload%d" % (start, index) for index in range(1, reloads + 1)]


def run_lines(label, name, load, frames):
	"""One run: arm the trace, load, let the script run at most frames frames, stop it if it still runs.

	A route that went astray waits at a zone it never reaches and is stopped, so that the next run still
	happens; a route that is still on its way at the cap is stopped too, and all runs have the same length.
	"""
	return ["@log barstrafed run %s_%s" % (label, name), "tas_trace bs_" + name, load, "@wait_script_start",
		"@wait_frames %d" % frames, "tas_replayer_stop", "@wait_frames 5"]


def test_text(label, start, reloads, frames):
	lines = ["@log barstrafed start %d begin" % start, "@timeout %d" % (GAME_TIMEOUT_S - 20), "@wait_menu"]
	names = run_names(start, reloads)
	lines += run_lines(label, names[0], "start server(%s/single/alife/load) client(localhost)" % SAVE, frames)
	for name in names[1:]:
		lines += run_lines(label, name, "load " + SAVE, frames)
	lines += ["@log barstrafed start %d end" % start, "@flush", "quit", ""]
	return "\n".join(lines)


def make_run(common, name, lines, trace):
	"""One run's record from its log lines: all landings, the first side contact, the route and its jumps."""
	found = common.landings(lines)
	contact = common.first_contact_tick(lines)
	route = common.route_landings(found, contact)
	return {"name": name, "landings": found, "contact": contact, "route": route, "jumps": common.jumps(route), "trace": trace,
		"finished": "[tas_replayer] script finished" in lines}


def pair_checks(prefix, runs, table_pairs):
	"""The "jump <i> one pair" checks over the runs' route jumps, with NOTE lines for pairs off the table."""
	checks = []
	count = max(len(r["jumps"]) for r in runs) if runs else 0
	for index in range(count):
		seen = {}
		for r in runs:
			pair = tuple(r["jumps"][index][3:5]) if index < len(r["jumps"]) else ("none", "none")
			seen.setdefault(pair, []).append(r["name"])
		table = table_pairs[index] if index < len(table_pairs) else ("-", "-")
		ordered = sorted(seen.items(), key=lambda item: -len(item[1]))
		text = "%sjump %d one pair (table %s|%s; %s)" % (prefix, index + 1, table[0], table[1],
			", ".join("%s|%s x%d" % (pair[0], pair[1], len(names)) for pair, names in ordered))
		if len(seen) > 1:
			text += ": runs per pair " + "; ".join("%s|%s: %s" % (pair[0], pair[1], " ".join(names)) for pair, names in ordered)
			cut = ["%s at tick %d" % (r["name"], r["contact"]) for r in runs if index >= len(r["jumps"]) and r["contact"] is not None]
			if cut:
				text += "; route ended by a side contact: " + ", ".join(cut)
		checks.append((len(seen) == 1, text))
		if len(seen) == 1 and ordered[0][0] != table:
			print("NOTE %sjump %d gives %s|%s, the table %s|%s" % (prefix, index + 1, ordered[0][0][0], ordered[0][0][1],
				table[0], table[1]), flush=True)
	return checks


def trace_checks(common, prefix, runs, whole):
	"""The trace checks over runs (the first is the reference); whole is {run name: (ok, compare tool line)} of
	every other run's whole trace against the reference's.

	"traces identical through the route's last landing" is always a check. "all traces identical" is one only
	when every run reached the script's end; otherwise each run's whole-trace result is a NOTE line.
	"""
	checks = []
	last = common.route_end_tick([r["route"] for r in runs])
	differ = []
	for r in runs[1:]:
		where = common.first_difference_through(runs[0]["trace"], r["trace"], last)
		if where:
			differ.append("%s: %s" % (r["name"], where))
	text = "%straces identical through the route's last landing (trace tick %d)" % (prefix, last)
	checks.append((not differ and last > 0 and bool(runs), text if not differ else "%s: %s" % (text, "; ".join(differ))))

	differ = ["%s: %s" % (r["name"], whole[r["name"]][1]) for r in runs[1:] if not whole[r["name"]][0]]
	if runs and all(r["finished"] for r in runs):
		text = "%sall traces identical (%d against %s)" % (prefix, len(runs) - 1, runs[0]["name"])
		checks.append((not differ, text if not differ else "%s: %s" % (text, "; ".join(differ))))
	else:
		for r in runs[1:]:
			print("NOTE %swhole trace %s against %s: %s; first side contact %s" % (prefix, r["name"], runs[0]["name"],
				"identical" if whole[r["name"]][0] else whole[r["name"]][1], "-" if r["contact"] is None else "tick %d" % r["contact"]),
				flush=True)
	return checks


def floor_checks(common, prefix, runs):
	"""The floor under the route rule: a run after a load from the main menu has no side contact before its last
	jump. route_landings cuts a run's route at its first contact; a neighbour that touched every run at the
	same tick would cut every route there, and the other checks would pass over the shorter part. No run after
	a full load had a contact within 3000 ticks in Task 17, so one before its last jump fails."""
	cut = []
	for r in runs:
		if not r["name"].endswith("_full") or r["contact"] is None:
			continue
		late = [landing for landing in r["landings"] if landing[2] >= r["contact"] and float(landing[4]) >= common.JUMP_MIN_GAP]
		if late:
			cut.append("%s: contact at tick %d, a jump landed at tick %d" % (r["name"], r["contact"], late[-1][2]))
	text = "%sno side contact on the route of a run after a full load" % prefix
	return [(not cut, text if not cut else "%s: %s" % (text, "; ".join(cut)))]


def run(h, options):
	common = h.scenario_helper("barstrafed_common")
	fixture = h.scenario_helper("bar_fixture")
	h.install_appdata_script(SCRIPT_KEY, fixture.text())
	fixture.install_save(h)
	h.hide_level_scripts("l05_bar")
	table_pairs = common.read_table()
	base, notes = common.user_values(os.path.join(h.USER_APPDATA, "user.ltx"))
	for note in notes:
		print("NOTE barstrafed configuration: " + note, flush=True)
	checks = []
	for early in h.early_modes(options, "1"):
		label = "early%s" % early
		prefix = "barstrafed early=%s " % early
		values = dict(base)
		values["tas_replayer_level_scripts_early"] = early
		runs = []
		problems = []
		for start, reloads in enumerate(RELOADS[early], 1):
			test = "barstrafed_%s_s%d" % (label, start)
			names = run_names(start, reloads)
			h.install_test(test, test_text(label, start, reloads, ROUTE_FRAMES[early]))
			for name in names:
				h.keep_trace("bs_" + name, "stale")
			h.write_config(values, test)
			result = h.run_game(GAME_TIMEOUT_S)
			problem = h.run_problem(result)
			if problem:
				problems.append("start %d: %s" % (start, problem))
			per_run = common.lines_by_run(result.log_lines)
			for name in names:
				run_label = "%s_%s" % (label, name)
				trace = h.keep_trace("bs_" + name, "barstrafed_" + label)
				if h.trace_records(trace) is None:
					problems.append("%s: no trace" % run_label)
				runs.append(make_run(common, run_label, per_run.get(run_label, []), trace))
		finished = sum(1 for r in runs if r["finished"])
		text = "%sruns complete (%d runs in %d game starts, %d reached the script's end)" % (prefix, len(runs),
			len(RELOADS[early]), finished)
		checks.append((not problems, text if not problems else "%s: %s" % (text, "; ".join(problems))))

		for r in runs:
			print("NOTE %s%s: %d route jumps, %d landings, first side contact %s, trace %s records: %s" % (prefix, r["name"],
				len(r["jumps"]), len(r["landings"]), "-" if r["contact"] is None else "tick %d" % r["contact"], h.trace_records(r["trace"]),
				" ".join("%s|%s@%d-%d" % (jmax, gap, t0, t1) for _, t0, t1, jmax, gap in r["landings"])), flush=True)
		checks += pair_checks(prefix, runs, table_pairs)
		whole = {r["name"]: h.identical_traces(runs[0]["trace"], r["trace"]) for r in runs[1:]}
		checks += trace_checks(common, prefix, runs, whole)
		checks += floor_checks(common, prefix, runs)

		wrong, compared, skipped = [], 0, 0
		for r in runs:
			count, passed_over, found = common.speedometer_problems(r["landings"], r["trace"])
			compared += count
			skipped += passed_over
			wrong += ["%s %s" % (r["name"], problem) for problem in found]
		text = "%sspeedometer values match the trace (%d landings compared, %d not comparable: outside the trace or on one tick)" % (
			prefix, compared, skipped)
		checks.append((not wrong and compared > 0, text if not wrong else "%s: %s" % (text, "; ".join(wrong[:8]))))
	return checks

