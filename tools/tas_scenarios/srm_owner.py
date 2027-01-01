"""The srm demo owner "tas_editor" follows the TAS browser and its hosts (design 2026-12-14-srm-demos, C.3 point 4,
D.2 row "TAS editor session or TAS browser opens / closes"; review w1-p08-r1 F1 and F3).

Game 1 (srm_demos_autorecord 0):
 (a) tas_editor in the menu, open tas_test_base from the browser, close the session back to the browser;
     srm_demos_record 1 there gives no take; Esc; srm_demos_record 1 records; the demo browser (srm_demos_editor,
     owner srm_demos_browser) opens and closes: the same take goes on; srm_demos_record 0.
 (b) load tas_test_srm, tas_editor over the level, main_menu off (the browser vanishes without BrowserClose),
     srm_demos_record 1 records; quit.
Game 2 (srm_demos_autorecord 1):
 (c) a take starts at the start; tas_editor ends it (END reason 9); session from the browser, back to the browser:
     no take records inside the browser; Esc: a take records again; the demo browser changes nothing; quit.
 F3: the first take of game 2 starts at the process start and its HEAD timer tag holds the configured split_count
     (non-zero: the timer's configuration is read before the first take's HEAD).
The takes of each game are moved to intermediate/tas_tests/srm_owner/<game> (nothing is deleted).
"""
import os
import shutil
import struct
import subprocess
import time

NAME = "srm_owner"

GAME1 = """@timeout 300
@log srm_owner begin
@wait_menu
@wait_frames 60
tas_editor
@wait browser list
tas_editor_browser select tas_test_base
tas_editor_browser key enter
@wait editor edit
@wait_frames 60
tas_editor_close
@wait browser list
@wait_frames 30
@log srm_owner a in browser
srm_demos_record 1
@wait_frames 120
@wait_ms 1500
srm_demos_status
srm_demos_record
tas_editor_browser key esc
@wait browser closed
@wait_menu
@wait_frames 60
@log srm_owner a after esc
srm_demos_record 1
@wait_frames 180
@wait_ms 1500
srm_demos_status
srm_demos_record
srm_demos_editor
@wait_ms 1500
@log srm_owner a in demo browser
srm_demos_status
srm_demos_test_browser dump
srm_demos_test_browser key esc
@wait_ms 1500
@log srm_owner a after demo browser
srm_demos_status
srm_demos_test_browser dump
srm_demos_record 0
@wait_frames 60
@log srm_owner b load
start server(tas_test_srm/single/alife/load) client(localhost)
@wait_level
@wait_ms 3000
tas_editor
@wait browser list
@wait_frames 30
@log srm_owner b browser over level
srm_demos_status
main_menu off
@wait_frames 60
@log srm_owner b after main_menu off
srm_demos_record 1
@wait_frames 180
srm_demos_status
srm_demos_record
@log srm_owner end
@flush
quit
"""

GAME2 = """@timeout 300
@log srm_owner c begin
@wait_menu
@wait_frames 120
@log srm_owner c menu
srm_demos_status
tas_editor
@wait browser list
@wait_frames 30
@wait_ms 1500
@log srm_owner c browser
srm_demos_status
tas_editor_browser select tas_test_base
tas_editor_browser key enter
@wait editor edit
@wait_frames 60
tas_editor_close
@wait browser list
@wait_frames 120
@log srm_owner c back in browser
srm_demos_status
srm_demos_record
tas_editor_browser key esc
@wait browser closed
@wait_menu
@wait_frames 180
@log srm_owner c after esc
srm_demos_status
srm_demos_record
srm_demos_editor
@wait_ms 1500
srm_demos_test_browser key esc
@wait_ms 1000
@log srm_owner c end
@flush
quit
"""

# Container layout (design E.1 to E.4): a 64-byte file header, then blocks of a 40-byte header
# ("SRB1", type, version, codec, flags, seq, epoch, t_us, stored, raw, records, crc) and their payload.
# Only the END block (type 0x31, codec 0, 192 bytes) is decoded: its first byte is the reason.
BT_END = 0x31
REASONS = {1: "STOP", 2: "QUIT", 3: "TIMER", 4: "EDITOR", 5: "DISK", 6: "WRITE_ERROR", 7: "SNAPSHOT", 8: "SIZE",
	9: "TAS_SESSION"}


def end_reason(path):
	"""The reason name of the take's END block, or None when it has none."""
	with open(path, "rb") as f:
		data = f.read()
	at = 64
	reason = None
	while at + 40 <= len(data) and data[at:at + 4] == b"SRB1":
		btype, codec = data[at + 4], data[at + 6]
		stored = struct.unpack_from("<I", data, at + 24)[0]
		if btype == BT_END and codec == 0 and stored == 192 and at + 40 < len(data):
			reason = REASONS.get(data[at + 40], "?")
		at += 40 + stored
	return reason


def verify_exe(h):
	return os.path.join(h.BUILT_DIR, "srm_demo_verify.exe")


def demos_dir(h):
	return os.path.join(h.APPDATA, "demos")


def takes(h):
	found = []
	for folder, _, files in os.walk(demos_dir(h)):
		for name in files:
			if name.lower().endswith(".srdm"):
				found.append(os.path.join(folder, name))
	return sorted(found)


def move_demos(h, label):
	root = demos_dir(h)
	if not os.path.isdir(root):
		return None
	target = os.path.join(h.OUT_DIR, NAME, label)
	if os.path.exists(target):
		target = target + "_" + time.strftime("%H%M%S")
	os.makedirs(os.path.dirname(target), exist_ok=True)
	shutil.move(root, target)
	return target


def section(lines, marker):
	out, inside = [], False
	for l in lines:
		if l.startswith("[tas_test] "):
			inside = l == "[tas_test] " + marker
			continue
		if inside:
			out.append(l)
	return out


def status(lines):
	s = [l for l in lines if l.startswith("srm_demos: ") and "what a demo holds" not in l and "takes are not signed" not in l]
	return s[0] if s else None


def describe(h, label):
	"""(file name, END reason, verifier report, split_count of the HEAD timer tag) per take, in name order."""
	rows = []
	for path in takes(h):
		reason = end_reason(path)
		tool = subprocess.run([verify_exe(h), path], capture_output=True, text=True, errors="replace")
		info = subprocess.run([verify_exe(h), "info", path], capture_output=True, text=True, errors="replace")
		splits = None
		for l in info.stdout.splitlines():
			for word in l.split():
				if word.startswith("split_count="):
					splits = int(word.split("=", 1)[1])
		h.note("%s %s: END %s, split_count %s, %s" % (label, os.path.basename(path), reason, splits,
			(tool.stdout.splitlines() or ["(no verifier output)"])[0]))
		rows.append((os.path.basename(path), reason, tool.stdout, splits))
	return rows


def game(h, text, config, label):
	h.install_test(NAME, text)
	h.write_config(config, NAME)
	result = h.run_game(timeout_s=400)
	for line in result.log_lines:
		if "srm_demos" in line or line.startswith("[tas_test] srm_owner") or "[tas_editor] browser" in line or \
				"[tas_editor] session" in line or "[tas_editor] error" in line:
			h.note("%s log: %s" % (label, line))
	return result


def run(h, options):
	checks = []
	moved = move_demos(h, "left_before")
	if moved:
		h.note("a demos folder of an earlier run was moved to %s" % moved)
	browser = h.scenario_helper("browser_common")
	browser.install_appdata_script(h, "tas_test_base.ltx", h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx")))
	h.install_saves({"tas_test_base": "tas_srm_escape", "tas_test_srm": "tas_srm_escape"})
	config = {
		"tas_replayer": "0",
		"tas_lockstep": "0",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_strafebot": "0",
		"srm_demos_autorecord": "0",
	}

	r1 = game(h, GAME1, config, "g1")
	problem = h.run_problem(r1)
	checks.append((not problem, "game 1 without problem" + ("" if not problem else ": %s" % problem)))
	a_in = status(section(r1.log_lines, "srm_owner a in browser"))
	a_out = status(section(r1.log_lines, "srm_owner a after esc"))
	d_in, d_out = section(r1.log_lines, "srm_owner a in demo browser"), section(r1.log_lines, "srm_owner a after demo browser")
	b_in = status(section(r1.log_lines, "srm_owner b browser over level"))
	b_out = status(section(r1.log_lines, "srm_owner b after main_menu off"))
	checks.append((bool(a_in) and ("not recording" in a_in or "no take recorded" in a_in),
		"(a) session closed to the browser: srm_demos_record 1 there gives no take (%s)" % a_in))
	checks.append((bool(a_out) and a_out.startswith("srm_demos: recording"),
		"(a) after Esc srm_demos_record 1 records (%s)" % a_out))
	checks.append(((status(d_in) or "").startswith("srm_demos: recording") and any("owner=srm_demos_browser" in l for l in d_in),
		"(a) the demo browser is open: the take goes on (%s)" % status(d_in)))
	checks.append(((status(d_out) or "").startswith("srm_demos: recording") and any("owner=free" in l for l in d_out),
		"(a) the demo browser is closed: the take goes on (%s)" % status(d_out)))
	checks.append((bool(b_in) and "not recording" in b_in, "(b) the browser over the level: not recording (%s)" % b_in))
	checks.append((bool(b_out) and b_out.startswith("srm_demos: recording"),
		"(b) main_menu off, srm_demos_record 1 records (%s)" % b_out))
	rows = describe(h, "g1")
	ends = [(n, e) for n, e, _, _ in rows]
	consistent = bool(rows) and all("consistent, closed" in t for _, _, t, _ in rows)
	checks.append(([e for _, e in ends] == ["STOP", "QUIT"] and consistent,
		"game 1 has two takes, (a) ended by srm_demos_record 0, (b) by the quit, both consistent and closed: %s" % ends))
	h.note("game 1 takes moved to %s" % move_demos(h, "g1"))

	config2 = dict(config)
	config2["srm_demos_autorecord"] = "1"
	r2 = game(h, GAME2, config2, "g2")
	problem = h.run_problem(r2)
	checks.append((not problem, "game 2 without problem" + ("" if not problem else ": %s" % problem)))
	c_menu = status(section(r2.log_lines, "srm_owner c menu"))
	c_browser = status(section(r2.log_lines, "srm_owner c browser"))
	c_back = status(section(r2.log_lines, "srm_owner c back in browser"))
	c_esc = status(section(r2.log_lines, "srm_owner c after esc"))
	checks.append((bool(c_menu) and c_menu.startswith("srm_demos: recording"), "(c) autorecord: a take records in the menu (%s)" % c_menu))
	checks.append((bool(c_browser) and "not recording" in c_browser, "(c) the browser ends it (%s)" % c_browser))
	checks.append((bool(c_back) and "not recording" in c_back,
		"(c) back in the browser after the session: no take begins inside the browser (%s)" % c_back))
	checks.append((bool(c_esc) and c_esc.startswith("srm_demos: recording"), "(c) after Esc a take records again (%s)" % c_esc))
	rows = describe(h, "g2")
	ends = [(n, e) for n, e, _, _ in rows]
	consistent = bool(rows) and all("consistent, closed" in t for _, _, t, _ in rows)
	checks.append(([e for _, e in ends] == ["TAS_SESSION", "QUIT"] and consistent,
		"game 2 has two takes, the first ended by the browser (reason 9), the second by the quit; no third: %s" % ends))
	first_splits = rows[0][3] if rows else None
	checks.append((bool(first_splits), "F3: the first take's HEAD timer tag holds the configured split_count (%s)" % first_splits))
	h.note("game 2 takes moved to %s" % move_demos(h, "g2"))
	return checks
