"""The Bar fixture: the user's barlift.ltx, mandated by the user on 2026-11-22 (ruling S-48 of plan
2026-11-21-tas-elevator).

tools/tas_tests/scripts/barlift.ltx is a byte copy of C:\\Documents\\Stalker-SHOC\\tas_exports\\barlift.ltx
(sha1 77d0fc0f3e6976ee1b26c78083890fe8de4689ab, 4819 bytes, CR LF; .gitattributes keeps git from touching
its line ends). The scenarios that stand for the user's Bar route run it: stats_compare, view_bar,
browser_activate, baseline_bar. The obsolete bartas route (the user's bar.ltx of 2026-11-10) and the scripts
derived from it are gone.

A helper (no NAME, no run; loaded with h.scenario_helper("bar_fixture")). Copies go into the private script
root under tas_test keys with their bytes unchanged, so their save_name stays tas_barstrafed: install_save(h)
copies the user's save of that name into the private saves folder. A script derived from the fixture starts
from without_editor(text()), so that it carries no stored verification of the original. The sha1 of the file
is checked when this module is loaded.
"""
import hashlib
import os
import re

PATH = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "tas_tests", "scripts", "barlift.ltx")
SHA1 = "77d0fc0f3e6976ee1b26c78083890fe8de4689ab"
SAVE = "tas_barstrafed"


def text():
	"""The fixture's text: its bytes as Latin-1, line ends as they are (CR LF)."""
	with open(PATH, "r", encoding="latin-1", newline="") as f:
		return f.read()


def without_editor(script):
	"""The script up to the line "[editor]": the text without its [editor] section (the stored verification)."""
	at = re.search(r"^\[editor\]", script, re.M)
	return script[:at.start()] if at else script


def install_save(h):
	"""Copies the user's save tas_barstrafed (only read) into the private saves folder under its own name."""
	h.install_user_save(SAVE, SAVE)


with open(PATH, "rb") as _f:
	_found = hashlib.sha1(_f.read()).hexdigest()
if _found != SHA1:
	raise RuntimeError("the Bar fixture %s has sha1 %s, expected %s" % (PATH, _found, SHA1))

START_ZONE = re.search(r"^start_zone\s*=\s*(.*?)\s*$", text(), re.M).group(1)

# The strafebot margins the route was verified with (verified_env = tick steps, early start, kick margin, band
# margin; CSessionModel::Environment): the route reaches its end only with them, the harness pins 0.003 and
# 0.002. A scenario that runs the fixture puts these into its configuration.
_env = re.search(r"^verified_env\s*=\s*(\S+)\s+(\S+)\s+(\S+)\s+(\S+)", text(), re.M)
VALUES = {"tas_strafebot_kick_margin": _env.group(3), "tas_strafebot_band_margin": _env.group(4)}
