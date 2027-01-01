"""tas_editor_save_game over a project's save writes another name first and leaves no verification of
the save before (Task 21 of plan 3, findings F1-M7 and F1-I1 of the whole-branch review).

The engine writes a save in place: a save that fails would leave the project without its save. Over a
save that exists, SaveCurrentGameAs lets the engine write "tas_editor_new_save" first and moves it over
the target once it reads back right; the picture, which the engine writes two frames later, follows.
The scripts of the editor's folder that name the save lose a stored verification of the save before.

Files of the run (test names, removed afterwards): tas_test_sgr_base (a copy of tasdev_bar_south, the
running game), tas_test_sgr (the project's save before: a copy of cnpptower, level l12_stancia), the
script tas_test_sgr_p (extended, save_name = tas_test_sgr) with a stored verification whose
verified_save is the hash of that save. One start: "start server(tas_test_sgr_base/single/alife/load)
client(localhost)", "@wait_level", 100 frames, "tas_editor_save_game tas_test_sgr", 30 frames,
"tas_editor_saves", "disconnect", the menu, quit.

Checks:
- "save_game_replace the engine writes another name first, which replaces the save": the engine's
  line "* Game tas_editor_new_save.sav is successfully saved", tas_test_sgr now holds the Bar
  (tas_editor_saves: level l05_bar), and no tas_editor_new_save file is left, also after the menu came
  back (the engine writes the picture of a save made in a running game only when the main menu runs
  its frames again; whether it exists is noted, not checked).
- "save_game_replace no verification of the save before stays": the log says the stored verification
  of tas_test_sgr_p was emptied, and the script holds no verified_hash value.
- "save_game_replace a picture that does not come within 10 s, or whose save is copied over, is not
  followed" (fix round 2 of Task 21, the controller's ruling on the picture that follows a save): after
  the first save the test waits 11 s in the level, and the log says that the picture of
  tas_editor_new_save is not followed any more because it did not come; then a second
  "tas_editor_save_game tas_test_sgr" and "tas_editor_assign_save tas_test_sgr_p tas_test_sgr_base"
  (a copy over tas_test_sgr), and the log says that the picture is not followed any more because its
  save was copied over. A picture the engine writes later belongs to nothing.
"""
import os
import re

NAME = "save_game_replace"
ORDER = 144

SCRIPT = ("[script_stats]\r\nscript_type = extended\r\nsave_name = tas_test_sgr\r\n\r\n[script_event]\r\n+forward\r\nwaitPH(10)\r\n-forward\r\n"
	"\r\n[editor]\r\nverified_hash = 893298EB\r\nverified_ticks = 723\r\nverified_finish = 522\r\nverified_env = 1 0 0.003 0.002\r\n"
	"verified_pace = real\r\nverified_save = %s\r\n")
SAVE_LINE = re.compile(r"^\[tas_editor\] save name=(\S+) valid=(\d) level=(\S+) ")


def fnv1a(data):
	value = 2166136261
	for byte in data:
		value = ((value ^ byte) * 16777619) & 0xFFFFFFFF
	return "%08X" % value


def run(h, options):
	folder = h.saves_dir()
	h.install_saves({"tas_test_sgr_base": "tasdev_bar_south"})
	with open(os.path.join(h.find_save("cnpptower"), "cnpptower.sav"), "rb") as f:
		before = f.read()
	made = [os.path.join(folder, n + e) for n in ("tas_test_sgr", "tas_editor_new_save", "tas_editor_new_save_2") for e in (".sav", ".dds", ".sav.tas_tmp")]
	script = os.path.join(h.APPDATA, "tas_scripts", "tas_test_sgr_p.ltx")
	h.make_dirs(os.path.dirname(script))
	made += [script, script + ".tas_editor_tmp"]
	# The assignment keeps the save it replaces as tas_test_sgr.before_adopt.sav (then _2 ... _99; SaveKeepAside, plan
	# 2026-12-03-tas-loot-live-vs-true W3): leftovers of earlier runs go first, this run's copy goes with its other files.
	made += [os.path.join(folder, "tas_test_sgr.before_adopt" + ("" if n == 1 else "_%d" % n) + e) for n in range(1, 100) for e in (".sav", ".dds")]
	for path in made:
		if path not in h._added_files:
			h._added_files.append(path)
		if os.path.exists(path):
			os.remove(path)
	with open(made[0], "wb") as f:
		f.write(before)
	h.write_text(script, SCRIPT % fnv1a(before))
	lines = ["@log save_game_replace begin", "@timeout 300", "@wait_menu",
		"start server(tas_test_sgr_base/single/alife/load) client(localhost)", "@wait_level", "@wait_frames 100",
		"tas_editor_save_game tas_test_sgr", "@wait_frames 30", "tas_editor_saves", "@wait_ms 11000", "@log save_game_replace second",
		"tas_editor_save_game tas_test_sgr", "tas_editor_assign_save tas_test_sgr_p tas_test_sgr_base", "@wait_frames 5", "disconnect", "@wait_menu",
		"@log save_game_replace end", "@flush", "quit", ""]
	h.install_test(NAME, "\n".join(lines))
	h.write_config({"tas_replayer": "1", "tas_replayer_level_scripts": "0", "tas_replayer_saveloaded_default": "0"}, NAME)
	result = h.run_game(timeout_s=360)
	for line in result.log_lines:
		if "tas_test_sgr" in line or "tas_editor_new_save" in line:
			h.note(line)
	problem = h.run_problem(result)
	if problem:
		return [(False, "save_game_replace: %s" % problem)]
	checks = []

	def check(ok, text, why):
		checks.append((ok, text if ok else "%s: %s" % (text, why)))

	engine = [l for l in result.log_lines if "is successfully saved" in l]
	levels = [m.group(3) for m in (SAVE_LINE.match(l) for l in result.log_lines) if m and m.group(1) == "tas_test_sgr"]
	left = [os.path.basename(p) for p in made[3:9] if os.path.exists(p)]
	check(any("tas_editor_new_save.sav" in l for l in engine) and levels == ["l05_bar"] and not left,
		"save_game_replace the engine writes another name first, which replaces the save",
		"engine lines %s, level %s, left %s (picture %s)" % (engine, levels, left, os.path.isfile(made[1])))
	text = h.read_text(script)
	emptied = [l for l in result.log_lines if l.startswith("[tas_editor] stored verification of tas_test_sgr_p emptied")]
	check(len(emptied) == 1 and re.search(r"verified_hash[ \t]*=[ \t]*[^\s]", text) is None,
		"save_game_replace no verification of the save before stays", "lines %s, script %r" % (emptied, text[-200:]))
	followed = [l for l in result.log_lines if l.startswith("[tas_editor] the picture of save ")]
	wanted = ["[tas_editor] the picture of save 'tas_editor_new_save' is not followed any more: it did not come within 10 s",
		"[tas_editor] the picture of save 'tas_editor_new_save' is not followed any more: save 'tas_test_sgr' was copied over"]
	check(followed == wanted, "save_game_replace a picture that does not come within 10 s, or whose save is copied over, is not followed",
		"lines %s" % followed)
	return checks
