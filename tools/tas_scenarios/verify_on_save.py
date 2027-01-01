"""A save verifies, stores the verification in [editor], and an open recognises it; a save keeps the
stored verification only for the path it belongs to (Task 10 of plan 2, spec X4; fix round 2: I3,
question 2).

The projects tas_test_vos and tas_test_vos2 are tools/tas_tests/scripts/tas_test_base.ltx in the
private application-data script root. One game start (tas_editor_verify_on_save at its default, 1):
- tas_test_vos: open, Edit, "tas_editor_save", Edit (the save's fast live run and the second save
  are over), dump, close; open again, Edit, dump; "tas_editor_item_add 0 +crouch", Edit, dump;
  "tas_editor_verify_on_save 0", "tas_editor_save", Edit, close.
- tas_test_vos2: open, Edit, "tas_editor_item_add 0 +crouch", Edit, "tas_editor_verify" (a
  verification by hand of the edited text), Edit, dump, "tas_editor_save" (the preference still 0),
  Edit, close.
- tas_test_vos3 (fix round 3, IMPORTANT 2): open, Edit, seek 300, "tas_editor_limit 150", reset,
  Edit, "tas_editor_verify" (verified to the work-range end), Edit, dump, "tas_editor_limit off",
  Edit (the path grows to the script's end), dump, "tas_editor_save" (the preference still 0), Edit,
  close.
- tas_test_vos4 (fix round 1 of Task 19, the keys belong to the program): "tas_editor_verify_on_save
  1", open, Edit, "tas_editor_save", Edit (verified and stored), "tas_editor_verify_on_save 0",
  "tas_editor_label 1 vos label" (an edit that leaves the program and keeps the verdict), Edit,
  "tas_editor_save", Edit, close; open again, Edit, dump, close.
- tas_test_vos5 (the same script with "autostart = off"): "tas_editor_verify_on_save 1", open, Edit,
  "tas_editor_save", Edit, close; "tas_editor_activate tas_test_vos5" (the browser rewrites the
  header: autostart = on); open, Edit, dump, close. Then the log line "verify_on_save handedit", at
  which the harness adds the token "-crouch" at the top of the file's [script_event] (a release of
  a key that is not pressed: the path's hash stays, the program does not); open, Edit, dump, close.
- tas_test_vos6 (Task 21, finding F1-I1; the script with save_name = tas_test_vos6s, a copy of
  cnpptower named by no other script): "tas_editor_verify_on_save 1", open, Edit, "tas_editor_save", Edit
  (verified and stored), close; "tas_editor_assign_save tas_test_vos6 tas_test_vos6r", where
  tas_test_vos6r is cnpptower unpacked and packed again as one literal run (the same world, the actor in
  the same pose, other bytes); open, Edit, dump, close.
- In the main menu: "tas_editor_projects".

Checks:
- "verification is stored and recognised": the first dump shows verify=VERIFIED, the line
  "verification stored hash=<h> ..." of the save's verification names the path hash of that dump, and
  the dump after the second open shows verify=VERIFIED_STORED.
- "an edit sets it back to NEVER": the third dump shows verify=NEVER.
- "a save without a fresh verification empties the stored one": tas_test_vos holds none of the
  values verified_hash, verified_ticks, verified_finish, verified_env.
- "a save after a verification by hand stores it": the fourth dump shows verify=VERIFIED, and
  tas_test_vos2 holds the four values of that path (its hash and its ticks).
- "the project line shows the stored finish": the project line of tas_test_vos2 says verified=1 and
  a finish time of verified_finish ticks of the stored tick length; the one of tas_test_vos says
  verified=0 finish=-.
- "a verification covers the path it stores": the fifth dump shows VERIFIED up to the work-range end
  (verify_tick 150, 151 ticks); after the limit is off the path is judged again ("verify=NEVER until
  the horizon: the path grows"), the sixth dump shows VERIFIED with verify_tick -1 for the longer
  path, and tas_test_vos3 holds the hash and the ticks of that longer path. Before the fix the sixth
  dump still said VERIFIED up to tick 150 while the save stored the longer path as verified.
- "a save after an edit that keeps the program keeps the stored verification": the seventh dump (the
  open of tas_test_vos4 after the label and its save) shows VERIFIED_STORED. Before the fix the key
  verified_script still named the text before the label, and the open read NEVER.
- "a header operation of the browser keeps the stored verification": the eighth dump (tas_test_vos5
  after "active tas_test_vos5") shows VERIFIED_STORED.
- "a token edited outside the editor is not verified by the stored keys" (E-M20): the ninth dump
  shows NEVER, the path's hash is the eighth dump's, and the file still holds verified_hash.
- "a stored verification belongs to its save" (Task 21, F1-I1): after the assignment the project line
  of tas_test_vos6 says verified=0 and the tenth dump shows no stored verdict (NEVER), although its
  path's hash is the one the save's verification stored. Before the repair the keys stayed in the
  script, the browser said "Verified" and the session read VERIFIED_STORED for a start no live run ran
  from.
"""
import os
import re

NAME = "verify_on_save"
ORDER = 93

TEST = """@log verify_on_save begin
@timeout 600
@wait_menu
tas_editor_open tas_test_vos
@wait editor edit
tas_editor_save
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
tas_editor_open tas_test_vos
@wait editor edit
tas_editor_dump
tas_editor_item_add 0 +crouch
@wait editor edit
tas_editor_dump
tas_editor_verify_on_save 0
tas_editor_save
@wait editor edit
tas_editor_close
@wait_menu
tas_editor_open tas_test_vos2
@wait editor edit
tas_editor_item_add 0 +crouch
@wait editor edit
tas_editor_verify
@wait editor edit
tas_editor_dump
tas_editor_save
@wait editor edit
tas_editor_close
@wait_menu
tas_editor_open tas_test_vos3
@wait editor edit
tas_editor_seek 300
@wait editor edit
tas_editor_limit 150
tas_editor_reset
@wait editor edit
tas_editor_verify
@wait editor edit
tas_editor_dump
tas_editor_limit off
@wait editor edit
tas_editor_dump
tas_editor_save
@wait editor edit
tas_editor_close
@wait_menu
tas_editor_verify_on_save 1
tas_editor_open tas_test_vos4
@wait editor edit
tas_editor_save
@wait editor edit
tas_editor_verify_on_save 0
tas_editor_label 1 vos label
@wait_frames 5
@wait editor edit
tas_editor_save
@wait editor edit
tas_editor_close
@wait_menu
tas_editor_open tas_test_vos4
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
tas_editor_verify_on_save 1
tas_editor_open tas_test_vos5
@wait editor edit
tas_editor_save
@wait editor edit
tas_editor_close
@wait_menu
tas_editor_activate tas_test_vos5
tas_editor_open tas_test_vos5
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log verify_on_save handedit
@flush
@wait_ms 3000
tas_editor_open tas_test_vos5
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
tas_editor_verify_on_save 1
tas_editor_open tas_test_vos6
@wait editor edit
tas_editor_save
@wait editor edit
tas_editor_close
@wait_menu
tas_editor_assign_save tas_test_vos6 tas_test_vos6r
tas_editor_open tas_test_vos6
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
tas_editor_projects
@log verify_on_save end
@flush
quit
"""

VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) ")
PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) ")
STORED_LINE = re.compile(r"^\[tas_editor\] verification stored hash=([0-9A-F]{8}) ticks=(\d+) finish=(-?\d+) env=(.*)$")
PROJECT_LINE = re.compile(r"^\[tas_editor\] project key=(\S+) .* nodes=\d+ verified=(\d) finish=(\S+) text=")
KEYS = ("verified_hash", "verified_ticks", "verified_finish", "verified_env")


def editor_values(text):
	stored = {}
	section = ""
	for raw in text.splitlines():
		line = raw.strip()
		if line.startswith("[") and line.endswith("]"):
			section = line[1:-1].strip().lower()
		elif section == "editor" and "=" in line:
			key, value = line.split("=", 1)
			stored[key.strip()] = value.strip()
	return stored


def run(h, options):
	targets = {}
	base = h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	for key in ("tas_test_vos", "tas_test_vos2", "tas_test_vos3", "tas_test_vos4", "tas_test_vos5", "tas_test_vos6"):
		target = os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")
		h.make_dirs(os.path.dirname(target))
		for path in (target, target + ".autosave", target + ".autosave.found", target + ".tmp"):
			if path not in h._added_files:
				h._added_files.append(path)
		if key == "tas_test_vos5":
			h.write_text(target, base.replace("save_name = tas_test_base", "save_name = tas_test_base\nautostart = off", 1))
		elif key == "tas_test_vos6":
			h.write_text(target, base.replace("save_name = tas_test_base", "save_name = tas_test_vos6s", 1))
		else:
			h.write_text(target, base)
		targets[key] = target

	def hand_edit():
		text = h.read_text(targets["tas_test_vos5"])
		h.write_text(targets["tas_test_vos5"], re.sub(r"\[script_event\](\r?\n)", lambda m: m.group(0) + "-crouch" + m.group(1), text, count=1))
	h.install_saves({"tas_test_base": "cnpptower", "tas_test_vos6s": "cnpptower"})
	# The same world as cnpptower in other bytes (project_status's repacking, the actor not moved).
	with open(os.path.join(h.find_save("cnpptower"), "cnpptower.sav"), "rb") as f:
		packed = f.read()
	repacked = os.path.join(h.saves_dir(), "tas_test_vos6r.sav")
	if repacked not in h._added_files:
		h._added_files.append(repacked)
	# The assignment keeps the save it replaces as tas_test_vos6s.before_adopt.sav (plan 2026-12-03-tas-loot-live-vs-true,
	# W3): it goes with the other files of the run.
	for ext in (".sav", ".dds"):
		adopted = os.path.join(h.saves_dir(), "tas_test_vos6s.before_adopt" + ext)
		if adopted not in h._added_files:
			h._added_files.append(adopted)
	with open(repacked, "wb") as f:
		f.write(h.scenario_helper("project_status").moved_save(packed, 0.0))
	h.install_test("verify_on_save", TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, "verify_on_save")
	result = h.run_game(660, on_line={"[tas_test] verify_on_save handedit": hand_edit})
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	verifies = [VERIFY_LINE.match(line).group(1) for line in result.log_lines if VERIFY_LINE.match(line)]
	verify_ticks = [int(VERIFY_LINE.match(line).group(2)) for line in result.log_lines if VERIFY_LINE.match(line)]
	hashes = [PATH_LINE.match(line).group(2) for line in result.log_lines if PATH_LINE.match(line)]
	ticks = [int(PATH_LINE.match(line).group(1)) for line in result.log_lines if PATH_LINE.match(line)]
	rejudged = result.lines("[tas_editor] verify=NEVER until the horizon: the path grows")
	stored_lines = [STORED_LINE.match(line) for line in result.log_lines if STORED_LINE.match(line)]
	projects = dict((m.group(1), m) for m in (PROJECT_LINE.match(line) for line in result.log_lines) if m)
	vos = editor_values(h.read_text(targets["tas_test_vos"]))
	vos2 = editor_values(h.read_text(targets["tas_test_vos2"]))
	vos3 = editor_values(h.read_text(targets["tas_test_vos3"]))
	vos5_text = h.read_text(targets["tas_test_vos5"])
	vos5 = editor_values(vos5_text)
	six = len(verifies) == 10 and len(hashes) == 10

	checks = []

	def check(ok, name, detail):
		checks.append((ok, "%s (%s)" % (name, detail) if ok else "%s: problem %r, %s" % (name, problem, detail)))

	check(not problem and six and verifies[0] == "VERIFIED" and verifies[1] == "VERIFIED_STORED" and len(stored_lines) >= 1
		and stored_lines[0].group(1) == hashes[0],
		"verification is stored and recognised", "verify %s, hashes %s, stored %s" % (verifies, hashes, [m.group(0) for m in stored_lines]))
	check(not problem and six and verifies[2] == "NEVER", "an edit sets it back to NEVER", "verify %s" % verifies)
	check(not problem and all(vos.get(k, "") == "" for k in KEYS), "a save without a fresh verification empties the stored one",
		"tas_test_vos [editor] %s" % dict((k, vos.get(k)) for k in KEYS))
	check(not problem and six and verifies[3] == "VERIFIED" and vos2.get("verified_hash", "").upper() == hashes[3]
		and all(vos2.get(k, "") != "" for k in KEYS) and len(stored_lines) == 6 and stored_lines[1].group(1) == hashes[3]
		and vos2.get("verified_ticks") == stored_lines[1].group(2),
		"a save after a verification by hand stores it", "verify %s, hashes %s, tas_test_vos2 [editor] %s" % (verifies, hashes,
		dict((k, vos2.get(k)) for k in KEYS)))
	expected = None
	try:
		expected = int(vos2.get("verified_finish", "")) * 0.01 * int(vos2.get("verified_env", "").split()[0])
	except (ValueError, IndexError):
		pass
	p2, p1 = projects.get("tas_test_vos2"), projects.get("tas_test_vos")
	finish_ok = False
	if p2 and expected is not None and p2.group(3) != "-":
		try:
			finish_ok = abs(float(p2.group(3)) - expected) < 0.0015
		except ValueError:
			pass
	check(not problem and bool(p2) and p2.group(2) == "1" and finish_ok and bool(p1) and p1.group(2) == "0" and p1.group(3) == "-",
		"the project line shows the stored finish", "expected %s s; %s | %s" % (expected, p2.group(0) if p2 else "no line for tas_test_vos2",
		p1.group(0) if p1 else "no line for tas_test_vos"))
	check(not problem and six and verifies[4] == "VERIFIED" and verify_ticks[4] == 150 and ticks[4] == 151 and len(rejudged) == 1
		and verifies[5] == "VERIFIED" and verify_ticks[5] == -1 and ticks[5] > ticks[4] and vos3.get("verified_hash", "").upper() == hashes[5]
		and vos3.get("verified_ticks") == str(ticks[5]),
		"a verification covers the path it stores", "verify %s, verify_tick %s, ticks %s, path grows lines %d, tas_test_vos3 [editor] %s" % (
		verifies[4:6], verify_ticks[4:6], ticks[4:6], len(rejudged), dict((k, vos3.get(k)) for k in KEYS)))
	check(not problem and six and verifies[6] == "VERIFIED_STORED", "a save after an edit that keeps the program keeps the stored verification",
		"verify %s" % verifies)
	check(not problem and six and verifies[7] == "VERIFIED_STORED" and "autostart = on" in vos5_text,
		"a header operation of the browser keeps the stored verification", "verify %s, autostart = on in the file %r" % (verifies,
		"autostart = on" in vos5_text))
	check(not problem and six and verifies[8] == "NEVER" and hashes[8] == hashes[7] and vos5.get("verified_hash", "") != ""
		and re.search(r"\[script_event\]\r?\n-crouch\r?\n", vos5_text) is not None,
		"a token edited outside the editor is not verified by the stored keys", "verify %s, hashes %s, verified_hash %r" % (verifies[7:],
		hashes[7:], vos5.get("verified_hash")))
	p6 = projects.get("tas_test_vos6")
	check(not problem and six and verifies[9] == "NEVER" and hashes[9] == stored_lines[-1].group(1) and bool(p6) and p6.group(2) == "0",
		"a stored verification belongs to its save", "verify %s, hash %s, stored %s, %s" % (verifies[9:], hashes[9:],
		stored_lines[-1].group(0) if stored_lines else None, p6.group(0) if p6 else "no line for tas_test_vos6"))
	return checks
