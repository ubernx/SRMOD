"""The game is killed while it records (design 2026-12-14-srm-demos, D.1, E.11, L.2 crash_recovery).

Game 1 records the harness save and is ended from outside (TerminateProcess) in the middle of the play. The file must
keep its running name (.srdm.part) in demos/_unsaved/, the verifier must call it "not closed" and name the last seal, and
at most 1.1 s of the play may be missing: the wall clock at the kill minus the wall clock of the take's start (HEAD tag 6)
minus the time of the last SEAL (the verifier prints only tenths of a second). A group closes 1.000 s after the one before at
the earliest and is written in the same cycle of the writer, so a kill right before that misses a little more than 1 s.
Nothing in it may be damaged but the torn end.
Game 2, a fresh process: srm_demos_status names the file of the earlier session and says that it is not closed;
srm_demos_savecurrent takes it (rule 3 of D.6), says both again, and moves it unchanged; the verifier still calls it "not
closed".
Not here: "the demo opens and plays" (no player before package P23a).
"""
import hashlib
import os
import re
import time

NAME = "srm_demo_crash_recovery"
KILL_LINE = "[tas_test] crash now"
LIMIT_S = 1.1


def sha(path):
	with open(path, "rb") as f:
		return hashlib.sha256(f.read()).hexdigest()


def run(h, options):
	c = h.scenario_helper("srm_demo_common")
	c.set_aside(h, "left_before_" + NAME)
	h.install_saves({c.SAVE: c.SAVE_FROM})
	checks, killed_at = [], []

	lines = ["@timeout 120", "@wait_menu", "srm_demos_record 1", c.load_line(c.SAVE), "@wait_level"] + c.play_lines(10) + [
		"tas_test_input now key kW down", "@log crash now", "@flush", "@wait_ms 30000", "quit"]
	first = c.play(h, NAME + "_1", lines, c.base_config(), flags=("-tas_test",), kill_when=KILL_LINE,
		on_line={KILL_LINE: lambda: killed_at.append(time.time())})
	checks.append((first.killed and bool(killed_at), "crash: the game was killed while it recorded"))
	files = c.demo_files(h)
	checks.append((len(files) == 1 and list(files)[0].startswith("_unsaved/") and list(files)[0].endswith(".srdm.part"),
		"crash: one running file is left: %s" % (", ".join(files) or "none")))
	if len(files) != 1 or not killed_at:
		return checks
	path = list(files.values())[0]
	take, report = c.describe(h, "crash", files)[0][1:]
	match = re.match(r"not closed: ends at (\S+), last seal (\S+) s earlier$", report.get("File", ""))
	checks.append((bool(match), "crash: the verifier names the last seal: %s" % report.get("File")))
	torn = [text for text in take.damaged if not text.startswith("torn block")]
	checks.append((take.end is None and not torn, "crash: no END and nothing damaged but a torn end: %s" % (", ".join(take.damaged) or "clean cut")))
	start = c.take_start_utc(h, path)
	seals = [t_us / 1e6 for stream, t_us, _, _, _ in take.blocks if stream == "SEAL"]
	if match and start and seals:
		lasted = killed_at[0] - start
		missing = lasted - seals[-1]
		checks.append((-0.2 <= missing <= LIMIT_S, "crash: killed %.2f s after the take's start, the file ends at %.2f s: %.2f s missing (limit %.1f)"
			% (lasted, seals[-1], missing, LIMIT_S)))
	else:
		checks.append((False, "crash: the missing time cannot be worked out"))
	before = sha(path)

	second = c.play(h, NAME + "_2", ["@timeout 60", "@wait_menu", "@wait_frames 60", "@log crash next start", "srm_demos_status",
		"@log crash save", "srm_demos_savecurrent crash_kept", "@wait_ms 2000", "@log crash saved", "srm_demos_status", "@log crash end", "@flush", "quit"], c.base_config())
	checks.append(c.ran(h, second, "crash, next start"))
	told = [line.strip() for line in c.section(second.log_lines, "crash next start") if "earlier session" in line]
	checks.append((told == ["a take of an earlier session is in demos\\_unsaved: %s, not closed" % os.path.basename(path)],
		"crash, next start: srm_demos_status: %s" % (told or "nothing about the file")))
	said = [line for line in second.log_lines if line.startswith("srm_demos: saved demos\\")]
	checks.append((said == ["srm_demos: saved demos\\crash_kept.srdm (from an earlier session, not closed)"], "crash, next start: %s" % (said or "nothing saved")))
	left = [line.strip() for line in c.section(second.log_lines, "crash saved") if "earlier session" in line]
	checks.append((not left, "crash, next start: srm_demos_status after the save: %s" % (left or "no file of an earlier session")))
	files = c.demo_files(h)
	kept = files.get("crash_kept.srdm")
	checks.append((len(files) == 1 and bool(kept) and sha(kept) == before, "crash, next start: the file was moved unchanged: %s" % ", ".join(files)))
	if kept:
		state = c.verify(h, kept).get("File", "")
		checks.append((state == report.get("File"), "crash, next start: the verifier still says: %s" % state))
	c.set_aside(h, NAME)
	return checks
