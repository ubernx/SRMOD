"""Helpers of the project browser and wizard scenarios (Task 6 of plan 3): reading the dump of
"tas_editor_browser dump" and installing scripts in the private application-data script root.

A helper module: it has no NAME and no run, so the harness does not take it for a scenario. A
scenario loads it with h.scenario_helper("browser_common").
"""
import os
import re

ROW = re.compile(r"^\[tas_editor\] browser row (.*?) \| (.*?) \| (.*?) \| (.*?) \| grey=(\d) selected=(\d)$")
PAGE = re.compile(r"^\[tas_editor\] browser page=(\S+) holder=(\S+) level_loaded=(\d) level=(\S+) session=(\d)$")
CLOSED = re.compile(r"^\[tas_editor\] browser closed level_loaded=(\d) menu=(\d)$")
BUTTON = re.compile(r"^\[tas_editor\] browser button (\S+) caption=(.*) enabled=(\d)$")
STATUS = re.compile(r"^\[tas_editor\] browser status (.*)$")
STOCK = re.compile(r"^\[tas_editor\] browser stock shown=(\d)$")


def install_appdata_script(h, relative, text):
	"""Writes <application data>\\tas_scripts\\<relative>; cleanup() removes it."""
	target = os.path.join(h.APPDATA, "tas_scripts", relative)
	h.make_dirs(os.path.dirname(target))
	if target not in h._added_files:
		h._added_files.append(target)
	h.write_text(target, text)
	return target


def section(lines, marker):
	"""The lines after the line "[tas_test] <marker>" up to the next "[tas_test]" marker."""
	out, inside = [], False
	for line in lines:
		if line == "[tas_test] " + marker:
			inside = True
			continue
		if inside and line.startswith("[tas_test] "):
			break
		if inside:
			out.append(line)
	return out


def rows(lines):
	"""[(name, type, status, date, grey, selected)] of the dump's rows."""
	return [m.groups() for m in (ROW.match(l) for l in lines) if m]


def buttons(lines):
	"""{button name: (caption, enabled)} of the dump's buttons."""
	return {m.group(1): (m.group(2), m.group(3)) for m in (BUTTON.match(l) for l in lines) if m}


def status(lines):
	"""The dump's status line, or None."""
	found = [m.group(1) for m in (STATUS.match(l) for l in lines) if m]
	return found[0] if found else None


def page(lines):
	"""(page, holder, level_loaded, level, session) of the dump, or None."""
	found = [m.groups() for m in (PAGE.match(l) for l in lines) if m]
	return found[0] if found else None


def stock_shown(lines):
	"""The dump's "stock shown" flag (the stock main-menu dialog the browser stopped), or None."""
	found = [m.group(1) for m in (STOCK.match(l) for l in lines) if m]
	return found[0] if found else None
