"""The pace of a verification is a setting (fix round 3 of Task 12 of plan 1, play test finding P2).

At the fast pace a character of the living world can reach the actor where it does not at the game's
own pace, so a fast verdict can be wrong both ways. tas_editor_verify_pace real|fast (default real)
chooses the pace of Verify and of a save's verification; a verdict and a stored verification say
which pace they came from (verified_pace in [editor]; a file without the key reads as fast, because
every stored verification before this round was made at the fast pace).

The projects are tools/tas_tests/scripts/tas_test_base.ltx in the private application-data script
root: tas_test_vp as it is, tas_test_vp_old with a stored verification of its path in [editor]
without verified_pace (hash 893298EB, 723 ticks, finish 522, environment "1 0 0.003 0.002": the
values verify_on_save stores for this text in this configuration). Since Task 21 (finding F1-I1) a
stored verification holds only for its save, so the keys also name the save: verified_save, the FNV-1a
of the bytes of tas_test_base.sav (a copy of cnpptower), worked out by the scenario. One game start, the
configuration without tas_editor_verify_pace: open tas_test_vp, Edit, dump; "tas_editor_verify",
Edit, dump; "tas_editor_verify_pace fast", "tas_editor_verify", Edit, dump; "tas_editor_verify_on_save
0", "tas_editor_save", Edit, close; "tas_editor_verify_pace real"; open tas_test_vp, Edit, dump;
"tas_editor_item_add 0 +crouch", Edit, dump; "tas_editor_undo", Edit, dump; "tas_editor_item_add 0
+crouch", Edit, "tas_editor_item_del 0 2" (the added item), Edit, dump; close; open
tas_test_vp_old, Edit, dump, close.

Checks:
- "the default pace is real": the first dump says "setting verify_pace=real time", the verification
  logs "verify pace=real" and "live realtime", and its dump says verify=VERIFIED, verify_pace=real.
- "with fast the verdict and the stored key say fast": "verify pace=fast", "live fast", the dump
  verify=VERIFIED, verify_pace=fast and "setting verify_pace=fast"; the save logs "verification stored
  ... pace=fast" and the file holds verified_pace = fast.
- "a stored verification of the fast pace is shown with it": opened again under the default pace,
  verify=VERIFIED_STORED, verify_pace=fast.
- "a stored verification without its pace reads as fast": tas_test_vp_old opens with
  verify=VERIFIED_STORED, verify_pace=fast.
- "a stored verification is known again when the text returns to it" (fix round 3, P30): the dumps
  of the second open read VERIFIED_STORED, NEVER after the edit, and VERIFIED_STORED (fast) again
  after the undo and after the deletion of the added item.
- "an edit that leaves the path's hash equal is not verified by the stored keys":
  tas_test_vp_old again, "tas_editor_item_add 0 -crouch" (a release
  of a key that is not held: the path stays bit-identical, hash 893298EB), Edit, dump, "tas_editor_save"
  (verify_on_save is 0 there): the dump reads verify=NEVER with the path hash 893298EB, and the
  saved file holds no verified_hash. Before the repair the stored verdict came back by hash alone
  and the save kept the keys for a text no live run ran.
- "a stored verification of other save bytes is not recognised" (fix round 1 of Task 21, minor finding
  on F1-I1's tests): tas_test_vp_other holds the same text and the same keys as tas_test_vp_old, all of
  them kept, except verified_save, which names other bytes (the hash with its lowest bit flipped). At the
  start of the game "tas_editor_projects" lists tas_test_vp_old with verified=1 and tas_test_vp_other with
  verified=0 (the browser row's derive), and tas_test_vp_other opens with verify=NEVER (the session's
  CheckStoredVerification). Without the comparison of verified_save both would read as verified.
"""
import os
import re

NAME = "verify_pace"
ORDER = 94

TEST = """@log verify_pace begin
@timeout 420
@wait_menu
tas_editor_saves
tas_editor_projects
@log other begin
tas_editor_open tas_test_vp_other
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log other end
tas_editor_open tas_test_vp
@wait editor edit
tas_editor_dump
@log default begin
tas_editor_verify
@wait editor edit
tas_editor_dump
@log default end
tas_editor_verify_pace fast
tas_editor_verify
@wait editor edit
tas_editor_dump
tas_editor_verify_on_save 0
tas_editor_save
@wait editor edit
tas_editor_close
@wait_menu
@log fast end
tas_editor_verify_pace real
tas_editor_open tas_test_vp
@wait editor edit
tas_editor_dump
tas_editor_item_add 0 +crouch
@wait editor edit
tas_editor_dump
tas_editor_undo
@wait editor edit
tas_editor_dump
tas_editor_item_add 0 +crouch
@wait editor edit
tas_editor_item_del 0 2
@wait editor edit
tas_editor_dump
tas_editor_close
@wait_menu
@log stored end
tas_editor_open tas_test_vp_old
@wait editor edit
tas_editor_dump
@log old end
tas_editor_item_add 0 -crouch
@wait editor edit
tas_editor_dump
tas_editor_save
@wait editor edit
tas_editor_close
@wait_menu
tas_editor_verify_on_save 1
@log verify_pace end
@flush
quit
"""

OLD_EDITOR = ("\r\n[editor]\r\nverified_hash = 893298EB\r\nverified_ticks = 723\r\nverified_finish = 522\r\n"
	"verified_env = 1 0 0.003 0.002\r\n")

VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=")
PACE_LINE = re.compile(r"^\[tas_editor\] verify_pace=(\S+)$")
SETTING_LINE = re.compile(r"^\[tas_editor\] setting verify_pace=(.*)$")
PROJECT_VERIFIED = re.compile(r"^\[tas_editor\] project key=(\S+) status=\S+ .* verified=(\d) ")
PATH_HASH_LINE = re.compile(r"^\[tas_editor\] path ticks=\d+ hash=([0-9A-F]{8}) ")


def fnv1a(data):
	"""The hash verified_save stores: FNV-1a over the bytes, eight hexadecimal digits."""
	value = 2166136261
	for byte in data:
		value = ((value ^ byte) * 16777619) & 0xFFFFFFFF
	return "%08X" % value


def between(lines, begin, end):
	inside = None
	for line in lines:
		if inside is None and line.startswith(begin):
			inside = []
		elif inside is not None and line.startswith(end):
			return inside
		elif inside is not None:
			inside.append(line)
	return None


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


def matches(regex, lines):
	return [m.group(1).strip() for m in (regex.match(l) for l in lines) if m]


def run(h, options):
	base = h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	with open(os.path.join(h.find_save("cnpptower"), "cnpptower.sav"), "rb") as f:
		save_hash = fnv1a(f.read())
	old_editor = OLD_EDITOR + "verified_save = %s\r\n" % save_hash
	other_editor = OLD_EDITOR + "verified_save = %08X\r\n" % (int(save_hash, 16) ^ 1)
	targets = {}
	for key, text in (("tas_test_vp", base), ("tas_test_vp_old", base.rstrip("\r\n") + "\r\n" + old_editor),
			("tas_test_vp_other", base.rstrip("\r\n") + "\r\n" + other_editor)):
		target = os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")
		h.make_dirs(os.path.dirname(target))
		for path in (target, target + ".autosave", target + ".autosave.found", target + ".tmp", target + ".path"):
			if path not in h._added_files:
				h._added_files.append(path)
		h.write_text(target, text)
		targets[key] = target
	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test(NAME, TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
	}, NAME)
	result = h.run_game(420)
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	log = result.log_lines
	listing = between(log, "[tas_test] verify_pace begin", "[tas_test] other begin")
	other = between(log, "[tas_test] other begin", "[tas_test] other end")
	first = between(log, "[tas_test] other end", "[tas_test] default begin")
	default = between(log, "[tas_test] default begin", "[tas_test] default end")
	fast = between(log, "[tas_test] default end", "[tas_test] fast end")
	stored = between(log, "[tas_test] fast end", "[tas_test] stored end")
	old = between(log, "[tas_test] stored end", "[tas_test] old end")
	neutral = between(log, "[tas_test] old end", "[tas_test] verify_pace end")
	names = ("the default pace is real", "with fast the verdict and the stored key say fast",
		"a stored verification of the fast pace is shown with it", "a stored verification without its pace reads as fast",
		"a stored verification is known again when the text returns to it",
		"an edit that leaves the path's hash equal is not verified by the stored keys",
		"a stored verification of other save bytes is not recognised")
	if problem or None in (listing, other, first, default, fast, stored, old, neutral):
		return [(False, "%s: %s" % (name, problem or "markers missing")) for name in names]
	checks = []

	def check(ok, name, detail):
		checks.append((ok, "%s (%s)" % (name, detail) if ok else "%s: %s" % (name, detail)))

	setting = matches(SETTING_LINE, first)
	started = [l for l in default if l in ("[tas_editor] verify pace=real", "[tas_editor] live realtime", "[tas_editor] live fast")]
	verify, pace = matches(VERIFY_LINE, default), matches(PACE_LINE, default)
	check(setting == ["real time"] and started == ["[tas_editor] verify pace=real", "[tas_editor] live realtime"] and verify == ["VERIFIED"] and pace == ["real"],
		names[0], "setting %s, lines %s, verify %s, pace %s" % (setting, started, verify, pace))

	started = [l for l in fast if l in ("[tas_editor] verify pace=fast", "[tas_editor] live realtime", "[tas_editor] live fast")]
	verify, pace, setting = matches(VERIFY_LINE, fast), matches(PACE_LINE, fast), matches(SETTING_LINE, fast)
	stored_lines = [l for l in fast if l.startswith("[tas_editor] verification stored ")]
	file_pace = editor_values(h.read_text(targets["tas_test_vp"])).get("verified_pace")
	check(started == ["[tas_editor] verify pace=fast", "[tas_editor] live fast"] and verify[:1] == ["VERIFIED"] and pace[:1] == ["fast"]
		and setting[:1] == ["fast"] and len(stored_lines) == 1 and stored_lines[0].endswith(" pace=fast") and file_pace == "fast",
		names[1], "lines %s, verify %s, pace %s, setting %s, stored %s, file verified_pace %s" % (started, verify, pace, setting, stored_lines, file_pace))

	verify, pace = matches(VERIFY_LINE, stored), matches(PACE_LINE, stored)
	check(verify[:1] == ["VERIFIED_STORED"] and pace[:1] == ["fast"], names[2], "verify %s, pace %s" % (verify[:1], pace[:1]))
	check(verify == ["VERIFIED_STORED", "NEVER", "VERIFIED_STORED", "VERIFIED_STORED"] and pace == ["fast", "-", "fast", "fast"], names[4],
		"verify %s, pace %s" % (verify, pace))

	verify, pace = matches(VERIFY_LINE, old), matches(PACE_LINE, old)
	check(verify == ["VERIFIED_STORED"] and pace == ["fast"], names[3], "verify %s, pace %s" % (verify, pace))

	verify = matches(VERIFY_LINE, neutral)
	hashes = matches(PATH_HASH_LINE, neutral)
	file_hash = editor_values(h.read_text(targets["tas_test_vp_old"])).get("verified_hash", "")
	check(verify == ["NEVER"] and hashes[-1:] == ["893298EB"] and file_hash == "", names[5],
		"verify %s, path hash %s, file verified_hash %r" % (verify, hashes[-1:], file_hash))

	flags = {m.group(1): m.group(2) for m in (PROJECT_VERIFIED.match(l) for l in listing) if m}
	verify = matches(VERIFY_LINE, other)
	check(flags.get("tas_test_vp_old") == "1" and flags.get("tas_test_vp_other") == "0" and verify == ["NEVER"], names[6],
		"listed verified old=%s other=%s, other opens with verify %s" % (flags.get("tas_test_vp_old"), flags.get("tas_test_vp_other"), verify))
	return checks
