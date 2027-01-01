"""A save does not write over a file that was changed outside the editor (Task 19 of plan 2, finding
E-I3 of the whole-branch review).

The project tas_test_soc (tools/tas_tests/scripts/tas_test_base.ltx) in the private application-data
script root, verify on save off. One game start, one session: open, Edit, "tas_editor_label 1 soc
label" (an edit of the document that leaves the program), Edit; the log line "save_outside rewrite",
at which the harness rewrites the script file from outside (a comment line added at its top), three
seconds; "tas_editor_save"; the log line "save_outside refused", at which the harness reads the file,
three seconds; "tas_editor_save over", Edit, "tas_editor_text", close.

Checks:
- "a save over an outside change is refused": the first save logs an error that names the change
  outside the editor and the way on (tas_editor_save over), no "saved" line before "save_outside
  refused", and the file read there is the outside text; the refusal is shown as a toast "Cannot
  save: the file was changed outside the editor ..." (fix round 1 of Task 19: the console's save
  told it in the log only).
- "a save over it keeps the outside text as a found copy": one "saved" line after it; the file then
  holds the document's text as tas_editor_text printed it (with the label), and
  <file>.autosave.found holds the outside text byte for byte.
"""
import os

NAME = "save_outside"
ORDER = 96

TEST = """@log save_outside begin
@timeout 300
@wait_menu
tas_editor_open tas_test_soc
@wait editor edit
tas_editor_label 1 soc label
@wait_frames 5
@wait editor edit
@log save_outside rewrite
@flush
@wait_ms 3000
tas_editor_save
@wait_frames 5
@log save_outside refused
@flush
@wait_ms 3000
tas_editor_save over
@wait_frames 5
@wait editor edit
tas_editor_text
tas_editor_close
@wait_menu
@log save_outside end
@flush
quit
"""

OUTSIDE_LINE = "; changed outside the editor (tools/tas_scenarios/save_outside.py)\r\n"


def run(h, options):
	target = os.path.join(h.APPDATA, "tas_scripts", "tas_test_soc.ltx")
	h.make_dirs(os.path.dirname(target))
	for path in (target, target + ".autosave", target + ".autosave.found", target + ".autosave.found2", target + ".tmp", target + ".path"):
		if path not in h._added_files:
			h._added_files.append(path)
		if path != target and os.path.exists(path):
			os.remove(path)
	original = h.read_text(os.path.join(h.TESTS_DIR, "scripts", "tas_test_base.ltx"))
	h.write_text(target, original)
	outside = OUTSIDE_LINE + original
	read_back = {}

	def rewrite():
		h.write_text(target, outside)

	def snapshot():
		read_back["refused"] = h.read_text(target)

	h.install_saves({"tas_test_base": "cnpptower"})
	h.install_test("save_outside", TEST)
	h.write_config({
		"tas_replayer": "1",
		"tas_replayer_level_scripts": "0",
		"tas_replayer_saveloaded_default": "1",
		"tas_lockstep": "0",
		"tas_strafebot": "0",
		"tas_editor_verify_on_save": "0",
	}, "save_outside")
	result = h.run_game(300, on_line={"[tas_test] save_outside rewrite": rewrite, "[tas_test] save_outside refused": snapshot})
	for line in result.lines("[tas_editor]"):
		h.note(line)
	problem = h.run_problem(result)
	lines = [l.strip() for l in result.log_lines]

	def index(text):
		for i, line in enumerate(lines):
			if line.startswith(text):
				return i
		return -1

	at_rewrite = index("[tas_test] save_outside rewrite")
	at_refused = index("[tas_test] save_outside refused")
	refusals = [l for l in lines[at_rewrite:at_refused] if l.startswith("[tas_editor] error: ") and "changed outside the editor" in l and "tas_editor_save over" in l] if at_rewrite >= 0 and at_refused >= 0 else []
	saved_before = [l for l in lines[:at_refused] if l.startswith("[tas_editor] saved ")] if at_refused >= 0 else []
	saved_after = [l for l in lines[at_refused:] if l.startswith("[tas_editor] saved ")] if at_refused >= 0 else []

	checks = []
	problems = []
	if problem:
		problems.append(problem)
	if not refusals:
		problems.append("no refusal naming the outside change and tas_editor_save over: %s" % [l for l in lines[at_rewrite:at_refused] if "[tas_editor]" in l])
	if saved_before:
		problems.append("saved before the refusal: %s" % saved_before[0])
	toasts = [l for l in lines[at_rewrite:] if l.startswith("[tas_editor] toast Cannot save: the file was changed outside the editor")] if at_rewrite >= 0 else []
	if not toasts:
		problems.append("the refusal of the console's save is not told on screen (no toast 'Cannot save: the file was changed outside the editor ...')")
	if read_back.get("refused") != outside:
		problems.append("the file after the refused save is not the outside text (%r)" % (read_back.get("refused", "")[:80]))
	name = "a save over an outside change is refused"
	checks.append((not problems, name + (" (%s)" % refusals[0] if not problems else ": " + "; ".join(problems))))

	problems = []
	if problem:
		problems.append(problem)
	if len(saved_after) != 1:
		problems.append("%d 'saved' lines after the refusal, wanted 1" % len(saved_after))
	text = [l.split("text| ", 1)[1] if "text| " in l else "" for l in result.log_lines if l.startswith("[tas_editor] text|")]
	after = h.read_text(target)
	file_lines = after.replace("\r\n", "\n").split("\n")
	if file_lines and file_lines[-1] == "":
		file_lines.pop()
	if not text or [t.rstrip() for t in text] != [l.rstrip() for l in file_lines]:
		problems.append("the file is not the document's text (%d lines printed, %d in the file)" % (len(text), len(file_lines)))
	if "soc label" not in after:
		problems.append("the file has no label")
	found = target + ".autosave.found"
	if not os.path.exists(found):
		problems.append("no found copy %s" % found)
	elif h.read_text(found) != outside:
		problems.append("the found copy is not the outside text")
	name = "a save over it keeps the outside text as a found copy"
	checks.append((not problems, name + (" (%s)" % os.path.basename(found) if not problems else ": " + "; ".join(problems))))
	return checks
