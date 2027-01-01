"""A new level project through the wizard (Task 6 of plan 3, spec 10.3, 10.4).

In the main menu: "tas_editor", New; type level, level l05_bar, start "existing save"; the save is
looked at on the save picker page (it lists the user's saves on l05_bar only, never a tas_ save, the
quicksave and autosave greyed), tasdev_bar_south is chosen there (the wizard shows it), the picker is
opened again and left with Esc, and the save is set with "field save tas_test_wiz_bar" (a copy of
tasdev_bar_south: a tas_ name, which the picker leaves out as a project save); the name
wizard_bar; Create. The job page shows "done"; Back shows the list, where wizard_bar is ready.
Task 13 (spec W5): the browser is opened again, wizard_bar is opened (a session on l05_bar) and
"tas_editor_close" returns to the browser with the session's level loaded and thawed under the main
menu. That level is not a running game: the wizard does not offer the start "current" ("field start
current" is refused), "tas_editor_new" refuses "current", an arrival and coordinates without a base
save with the reason, and "main_menu off" typed over that level disconnects it instead of handing it to
the player (the main menu is there again, "@wait_menu" ends; the log has the line of the watch).
Fix round 1: the browser again, wizard_bar opened and closed to the browser (the level is held), then
"tas_editor_open wizard_bar" in the console (a session that does not pass through the browser) and
"tas_editor_close stay": the browser logs that it left for that session, the watch never that it left the level, and
the level is still loaded after the reload ("a level the user stays in after a session is not
disconnected").
Checks: "picker lists the level's saves", "job done on the progress page", "new project listed as
ready", and the user's saves untouched.
"""
import os

NAME = "wizard_create"
ORDER = 163

TEST = """@log wizard_create begin
@timeout 360
@wait_menu
tas_editor
@wait browser list
tas_editor_browser button new
@wait browser new
tas_editor_browser field type default
tas_editor_browser page saves
@wait browser saves
@log wizard_create all_saves
tas_editor_browser dump
tas_editor_browser select {autosave}
@log wizard_create autosave_row
tas_editor_browser dump
tas_editor_browser key esc
@wait browser new
tas_editor_browser field type level
tas_editor_browser field level l05_bar
tas_editor_browser field start save
@log wizard_create wizard
tas_editor_browser dump
tas_editor_browser page saves
@wait browser saves
@log wizard_create picker
tas_editor_browser dump
tas_editor_browser select tasdev_bar_south
@wait_ms 600
tas_editor_browser button choose
@wait browser new
@log wizard_create chosen
tas_editor_browser dump
tas_editor_browser page saves
@wait browser saves
tas_editor_browser key esc
@wait browser new
tas_editor_browser field save tas_test_wiz_bar
tas_editor_browser field name wizard_bar
@wait_ms 600
tas_editor_browser button create
@wait browser job
@log wizard_create job
tas_editor_browser dump
tas_editor_browser button back
@wait browser list
@log wizard_create list
tas_editor_browser dump
tas_editor_browser key esc
@wait browser closed
tas_editor
@wait browser list
tas_editor_browser select wizard_bar
tas_editor_browser key enter
@wait editor edit
tas_editor_close
@wait browser list
@log wizard_create held
tas_editor_browser button new
@wait browser new
tas_editor_browser field type level
tas_editor_browser field level l05_bar
@log wizard_create held_field
tas_editor_browser field start current
@log wizard_create held_refusals
tas_editor_new wiz_held1 level l05_bar current
tas_editor_new wiz_held2 level l05_bar arrival 0
tas_editor_new wiz_held3 level l05_bar coords 1,2,3,0
@log wizard_create held_menu_off
main_menu off
@wait_menu
@wait_frames 30
@log wizard_create held_after
tas_editor_browser dump
tas_editor
@wait browser list
tas_editor_browser select wizard_bar
tas_editor_browser key enter
@wait editor edit
tas_editor_close
@wait browser list
@log wizard_create stay_open
tas_editor_open wizard_bar
@wait editor edit
@log wizard_create stay_sent
tas_editor_close stay
@wait editor idle
@wait_level
@wait_frames 60
@log wizard_create stay_after
tas_editor_browser dump
@log wizard_create end
@flush
quit
"""


def run(h, options):
	c = h.scenario_helper("job_common")
	b = h.scenario_helper("browser_common")
	c.ensure_user_save(h, c.autosave_name())
	h.install_saves({"tas_test_wiz_bar": "tasdev_bar_south", "tas_test_base": "cnpptower"})
	for name in ("wizard_bar", "wiz_held1", "wiz_held2", "wiz_held3"):
		c.project_files(h, name)
	h.install_test(NAME, TEST.replace("{autosave}", c.autosave_name()))
	h.write_config(c.OVERRIDES, NAME)
	before = c.user_files(h)
	result = h.run_game(360)
	after = c.user_files(h)
	for line in result.lines("[tas_editor]"):
		if "browser" in line or "job" in line or "created" in line or "error" in line:
			h.note(line)
	problem = h.run_problem(result)
	checks = []
	picker = b.rows(b.section(result.log_lines, "wizard_create picker"))
	text = "picker lists the level's saves"
	ok = (not problem and bool(b.section(result.log_lines, "wizard_create picker"))
		and all(r[1] in ("l05_bar", "-") for r in picker) and not any(r[0].startswith("tas_") for r in picker)
		and any(r[0] == "tasdev_bar_south" and r[4] == "0" for r in picker)
		and all(r[4] == "1" for r in picker if r[0].endswith("_autosave") or r[0].endswith("_quicksave")))
	checks.append((ok, "%s (%d rows)" % (text, len(picker)) if ok else "%s: %s" % (text, problem or picker)))
	every = b.rows(b.section(result.log_lines, "wizard_create all_saves"))
	reason = b.status(b.section(result.log_lines, "wizard_create autosave_row"))
	text = "a greyed save gives its reason when its row is selected"
	ok = (not problem and any(r[0] == c.autosave_name() and r[4] == "1" for r in every)
		and reason is not None and "cannot be used" in reason and c.autosave_name() in reason)
	checks.append((ok, "%s (%s)" % (text, reason) if ok else "%s: %s" % (text, problem or (every, reason))))
	chosen = b.section(result.log_lines, "wizard_create chosen")
	text = "choose puts the save into the wizard"
	ok = not problem and "[tas_editor] browser field save value=tasdev_bar_south" in chosen
	checks.append((ok, text if ok else "%s: %s" % (text, problem or chosen)))
	job = b.rows(b.section(result.log_lines, "wizard_create job"))
	text = "job done on the progress page"
	ok = not problem and bool(job) and job[-1][0] == "done"
	checks.append((ok, text if ok else "%s: %s" % (text, problem or job)))
	listed = {r[0]: r for r in b.rows(b.section(result.log_lines, "wizard_create list"))}
	text = "new project listed as ready"
	ok = (not problem and "wizard_bar" in listed and listed["wizard_bar"][1] == "level" and listed["wizard_bar"][2].startswith("ready")
		and listed["wizard_bar"][5] == "1" and os.path.isfile(os.path.join(h.APPDATA, "tas_scripts", "wizard_bar.ltx")))
	checks.append((ok, "%s (%s)" % (text, listed.get("wizard_bar")) if ok else "%s: %s" % (text, problem or listed)))
	# Task 13: the level a session left under the browser is not a running game.
	field = b.section(result.log_lines, "wizard_create held_field")
	refusals = b.section(result.log_lines, "wizard_create held_refusals")
	left = "[tas_editor] browser: the main menu was closed over the session's level: it is left"
	after_off = b.section(result.log_lines, "wizard_create held_after")
	text = "a level left by a session is not a running game"
	new_errors = [l for l in refusals if l.startswith("[tas_editor] error: ")]
	ok = (not problem and bool(refusals) and "[tas_editor] error: start 'current' is not offered here" in field
		and len(new_errors) == 3
		# The start by coordinates is refused by the newer rule first (it needs a base save of the level:
		# the running game is never moved); both refusals tell the user to choose a save.
		and all("not a running game" in l or "needs a base save of the level" in l for l in new_errors)
		and any("not a running game" in l for l in new_errors)
		and not [l for l in result.lines("[tas_editor] job ") if " wiz_held" in l] and left in result.log_lines
		and any(l.startswith("[tas_editor] browser closed level_loaded=0") for l in after_off))
	checks.append((ok, text if ok else "%s: %s" % (text, problem or (field, new_errors, left in result.log_lines, after_off[:3]))))
	# Fix round 1: a session opened by the console over the held level takes it over; "tas_editor_close
	# stay" then leaves the level to the user, and it is not disconnected.
	after_stay = b.section(result.log_lines, "wizard_create stay_after")
	marks = [i for i, l in enumerate(result.log_lines) if l in ("[tas_test] wizard_create stay_open", "[tas_test] wizard_create end")]
	stay_part = result.log_lines[marks[0]:marks[-1]] if len(marks) == 2 else []
	took = "[tas_editor] browser left for a session opened by the console"
	text = "a level the user stays in after a session is not disconnected"
	ok = (not problem and took in stay_part and left not in stay_part
		and any(l.startswith("[tas_editor] browser closed level_loaded=1") for l in after_stay))
	checks.append((ok, text if ok else "%s: %s" % (text, problem or (took in stay_part, left in stay_part, after_stay[:3]))))
	changes = c.untouched(before, after)
	checks.append((not changes, "user's saves untouched" if not changes else "user's saves changed: %s" % changes))
	return checks
