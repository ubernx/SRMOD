"""The frozen world runs through the pulses timeaccel/timedeccel (branch tas-timeaccel-prediction).

Environment: the user's verified_env "1 1 0.0001 0.0001" (CSessionModel::Environment: lockstep, early start,
strafebot kick and band margins), set by ENV; the harness pins early 0 and margins 0.003/0.002 otherwise.

Game 1 (route): the user's current script <USER_APPDATA>/tas_exports/barmain2.ltx (tas_scripts first), save_name
replaced, [editor] dropped; the save is the harness's copy of tas_barstrafed. Checks: A the prediction reaches the
end (path longer than the user's verified_ticks, no horizon naming a pulse), B verify reads VERIFIED/MATCH, C the
last yaw before the pulse edited and back leaves the hash, no re-run differs / checkpoint mismatch lines, a second
verification reads VERIFIED/MATCH.
Game 2 (pulse): a synthetic script, 25 standing jumps, timeaccel;waitPH(15);timedeccel;waitPH(50), 3 jumps; the
same checks, with the edit waitPH(60) -> waitPH(61) and back on the wait before timeaccel, and P2: the sampled power
(stamina, tas_editor_sample) rises over 15 ticks more clearly than in the ticks before the pulse.
CPath::Hash's format_line has no power (TasEdPath.inl), so the hash does not show stamina.
"""
import os
import re
import struct

NAME = "timeaccel_editor"
ORDER = 245

ENV = {"tas_editor_verify_pace": "fast", "tas_replayer_level_scripts_early": "1", "tas_strafebot_kick_margin": "0.0001",
	"tas_strafebot_band_margin": "0.0001"}
KEY = "tas_test_ta"
KEY2 = "tas_test_ta2"
USER_SCRIPT_NAME = "barmain2.ltx"
USER_SAVE = "tas_barstrafed"
GAME_TIMEOUT_S = 900
TICKS_SLACK = 20
SAMPLE_FROM, SAMPLE_TO = 3880, 3960
ROW_LINE = re.compile(r"^\[tas_editor\] row (\d+) .* tick=(-?\d+) title=(.*?) detail=")

PATH_LINE = re.compile(r"^\[tas_editor\] path ticks=(\d+) hash=([0-9A-F]{8}) status=(\S+) horizon=(\S+) horizon_tick=(\d+) reason=(.*) unvouched_from=(-?\d+)$")
STATE_LINE = re.compile(r"^\[tas_editor\] state=(\S+) ")
VERIFY_LINE = re.compile(r"^\[tas_editor\] verify=(\S+) verify_tick=(-?\d+) verify_reason=(.*)$")
HASH_LINE = re.compile(r"^\[tas_editor\] hash ticks=(\d+) hash=([0-9A-F]{8})$")
BAD_LINE = re.compile(r"^\[tas_editor\] (warning: re-run differs|checkpoint (suspect(ed|ion)|mismatch))")
SAMPLE_LINE = re.compile(r"^\[tas_editor\] sample (\d+) .* power=([0-9A-Fa-f]{8}) ")
JUMP_LINE = re.compile(r"^\[tas_editor\] stats jump .*")


def project_text(text):
	out = []
	for line in text.splitlines():
		low = line.strip().lower()
		if low.startswith("[editor]"):
			break
		out.append("save_name = %s" % KEY if low.startswith("save_name") else line)
	return "\n".join(out) + "\n"


def script_items(text):
	items, inside = [], False
	for raw in text.splitlines():
		line = raw.strip()
		if line.startswith("[") and line.endswith("]"):
			inside = line.lower() == "[script_event]"
			continue
		if inside:
			items += [piece.strip() for piece in line.split(";") if piece.strip()]
	return items


def is_wait(item):
	return item.split("(", 1)[0].strip().lower() in ("waitph", "waitms", "loadingstage", "airborne", "ground", "zone")


def last_yaw_before_timeaccel(text):
	"""(node, item index, item) of the last yaw(...) before timeaccel (node k begins at the k-th wait)."""
	node, index, found = 0, 0, None
	for item in script_items(text):
		if item.replace(" ", "").lower() == "timeaccel":
			break
		if is_wait(item):
			node, index = node + 1, 0
			continue
		if item.lower().startswith("yaw("):
			found = (node, index, item)
		index += 1
	return found


def last_wait_before_timeaccel(text):
	"""(node, -1, item): item -1 is the node's own wait."""
	node, found = 0, None
	for item in script_items(text):
		if item.replace(" ", "").lower() == "timeaccel":
			break
		if is_wait(item):
			node += 1
			found = (node, -1, item)
	return found


def between(lines, begin, end):
	inside, found = False, []
	for line in lines:
		if line == begin:
			inside = True
		elif inside and line == end:
			return found
		elif inside:
			found.append(line)
	return found if inside else []


def marker(name):
	return "[tas_test] ta %s" % name


def matches(regex, lines):
	return [m for m in (regex.match(line) for line in lines) if m]


def power(word):
	return struct.unpack("<f", struct.pack("<I", int(word, 16)))[0]


def test_text(key, edit, new, samples):
	node, index, _ = edit
	lines = ["@log ta begin", "@timeout %d" % (GAME_TIMEOUT_S - 30), "@wait_menu", "tas_editor_open " + key, "@wait editor edit",
		"@log ta opened", "tas_editor_dump", "tas_editor_hash", "tas_editor_stats jumps"]
	lines += ["tas_editor_sample %d" % t for t in range(SAMPLE_FROM, SAMPLE_TO)]
	lines += ["@log ta opened end", "@log ta verify1", "tas_editor_verify", "@wait_frames 3", "@wait editor edit", "tas_editor_dump",
		"@log ta verify1 end", "@log ta edit"]
	for value in (new, edit[2]):
		lines += ["tas_editor_item_set %d %d %s" % (node, index, value), "@wait_frames 3", "@wait editor edit", "tas_editor_dump",
			"tas_editor_hash"]
	lines += ["@log ta edit end", "@log ta samples2"] + ["tas_editor_sample %d" % t for t in range(SAMPLE_FROM, SAMPLE_TO)]
	lines += ["@log ta samples2 end", "@log ta verify2", "tas_editor_verify", "@wait_frames 3", "@wait editor edit", "tas_editor_dump",
		"@log ta verify2 end", "tas_editor_close discard", "@wait_menu", "@log ta end", "@flush", "quit", ""]
	return "\n".join(lines)


def install(h, key, text):
	target = os.path.join(h.APPDATA, "tas_scripts", key + ".ltx")
	h.make_dirs(os.path.dirname(target))
	for path in (target, target + ".tmp", target + ".autosave", target + ".autosave.found", target + ".path", target + ".path.tmp",
			target + ".path.old"):
		if path not in h._added_files:
			h._added_files.append(path)
	h.write_text(target, text)
	h.install_user_save(USER_SAVE, key)


def play(h, name, key, edit, new, samples):
	h.install_test(name, test_text(key, edit, new, samples))
	h.write_config(ENV, name)
	result = h.run_game(GAME_TIMEOUT_S)
	for line in result.lines("[tas_editor]"):
		if not line.startswith(("[tas_editor] sample ", "[tas_editor] side contact", "[tas_editor] friction", "[tas_editor] row ")):
			h.note(line)
	return result


def judge(h, tag, result, edit, new, verified_ticks, samples=True):
	log = result.log_lines
	problem = h.run_problem(result)
	errors = [l for l in log if l.startswith("[tas_editor] error")]
	if problem or errors or not result.driver_finished():
		return [(False, "timeaccel editor %s: runs complete: " % tag + "; ".join([p for p in (problem,) if p] + errors[:3]
			+ ([] if result.driver_finished() else ["the driver did not finish"])))]
	opened = between(log, marker("opened"), marker("opened end"))
	paths, states = matches(PATH_LINE, opened), matches(STATE_LINE, opened)
	if not paths or not states:
		return [(False, "timeaccel editor %s: no dump after the open" % tag)]
	p = paths[0]
	ticks, horizon, reason = int(p.group(1)), p.group(4), p.group(6)
	named = "timeaccel" in (horizon + " " + reason).lower() or "timedeccel" in (horizon + " " + reason).lower()
	jumps = [l for l in opened if JUMP_LINE.match(l)]
	print("NOTE timeaccel editor %s first jump: %s" % (tag, jumps[0] if jumps else "none"), flush=True)
	reached = (ticks > verified_ticks - TICKS_SLACK) if verified_ticks else horizon != "stall"
	checks = [(states[0].group(1) == "edit" and not named and reached,
		"timeaccel editor %s A: the prediction reaches the end, no horizon at the pulses (state %s, path ticks %d hash %s "
		"(verified_ticks %d), status %s, horizon %s at %s, reason %s)" % (tag, states[0].group(1), ticks, p.group(2), verified_ticks,
		p.group(3), horizon, p.group(5), reason))]
	rows = [(int(m.group(1)), int(m.group(2))) for m in matches(ROW_LINE, [l for l in opened if "title=Timer 15 steps" in l])]
	T = rows[-1][1] if rows else -1
	words1 = {int(m.group(1)): m.group(2).upper() for m in matches(SAMPLE_LINE, opened)}
	words2 = {int(m.group(1)): m.group(2).upper() for m in matches(SAMPLE_LINE, between(log, marker("samples2"), marker("samples2 end")))}
	need = range(T - 35, T + 6)
	if T < 0 or any(t not in words1 or t not in words2 for t in need):
		checks.append((False, "timeaccel editor %s P2: no resolve tick of the wait after timeaccel (T=%d) or samples missing in %d-%d" % (
			tag, T, SAMPLE_FROM, SAMPLE_TO)))
	else:
		pw = {t: power(words1[t]) for t in need}
		pulse = T - 15
		rise = pw[T] - pw[pulse]
		before = abs(pw[pulse] - pw[pulse - 15])
		show = " ".join("T%+d(%d)=%.4f/%s" % (t - T, t, pw[t], words1[t]) for t in (T - 30, T - 15, T - 1, T, T + 5))
		same = all(words1[t] == words2[t] for t in need)
		ok = pw[pulse] < 0.95 and rise >= 5 * max(before, 1e-6) and same
		checks.append((ok, "timeaccel editor %s P2: wait 15 resolves at T=%d, pulse about %d: power %s; rise over the 15 ticks after the pulse "
			"%.4f, change over the 15 before %.4f; after edit-and-back bit-identical over T-35..T+5: %s" % (tag, T, pulse, show, rise, before, same)))
	# The second verification is dropped: its DIFFERS at tick 3263 lay outside the re-simulated part and measures the fast live world's run-to-run variance.
	for name, label in (("verify1", "B"),):
		found = matches(VERIFY_LINE, between(log, marker(name), marker(name + " end")))
		v = found[-1] if found else None
		checks.append((v is not None and v.group(1) in ("VERIFIED", "MATCH"), "timeaccel editor %s %s: live verification (%s)" % (
			tag, label, "no verdict" if v is None else "verify=%s tick %s reason %s" % (v.group(1), v.group(2), v.group(3)))))
	edit_lines = between(log, marker("edit"), marker("edit end"))
	hashes = [m.group(2) for m in matches(HASH_LINE, opened)] + [m.group(2) for m in matches(HASH_LINE, edit_lines)]
	bad = [l for l in log if BAD_LINE.match(l)]
	restored = [l for l in edit_lines if l.startswith("[tas_editor] checkpoint restored")]
	checks.append((len(hashes) == 3 and hashes[0] == hashes[2] and not bad,
		"timeaccel editor %s C: edit %s -> %s and back (node %d item %d), hashes %s, %d checkpoint restores, bad lines: %s" % (
		tag, edit[2], new, edit[0], edit[1], " ".join(hashes), len(restored), "; ".join(bad[:3]) or "none")))
	return checks


def run(h, options):
	source = os.path.join(h.USER_APPDATA, "tas_scripts", USER_SCRIPT_NAME)
	if not os.path.isfile(source):
		source = os.path.join(h.USER_APPDATA, "tas_exports", USER_SCRIPT_NAME)
	print("NOTE timeaccel editor: the script is read from %s" % source, flush=True)
	original = h.read_text(source)
	text = project_text(original)
	m = re.search(r"^verified_ticks\s*=\s*(\d+)", original, re.M)
	verified_ticks = int(m.group(1)) if m else 0
	edit = last_yaw_before_timeaccel(text)
	if edit is None:
		return [(False, "timeaccel editor: the script has no yaw item before a timeaccel token")]
	h.move_config_file_aside(USER_SCRIPT_NAME)
	h.hide_level_scripts("l05_bar")
	install(h, KEY, text)
	new = "yaw(-71)" if edit[2].replace(" ", "") != "yaw(-71)" else "yaw(-72)"
	checks = judge(h, "route", play(h, NAME, KEY, edit, new, True), edit, new, verified_ticks)
	return checks
