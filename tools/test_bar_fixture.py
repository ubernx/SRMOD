"""The Bar fixture: the user's barlift.ltx as a byte copy, and its helper bar_fixture (ruling S-48)."""

import hashlib
import importlib.util
import os
import unittest

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FIXTURE = os.path.join(REPO, "tools", "tas_tests", "scripts", "barlift.ltx")
HELPER = os.path.join(REPO, "tools", "tas_scenarios", "bar_fixture.py")
COMMON = os.path.join(REPO, "tools", "tas_scenarios", "barstrafed_common.py")


def load_helper():
	"""Loads bar_fixture from its path, the way tas_harness.scenario_helper() does."""
	spec = importlib.util.spec_from_file_location("test_bar_fixture_helper", HELPER)
	module = importlib.util.module_from_spec(spec)
	spec.loader.exec_module(module)
	return module


class BarFixtureTest(unittest.TestCase):
	def setUp(self):
		self.fixture = load_helper()
		with open(FIXTURE, "rb") as f:
			self.data = f.read()

	def test_the_file_is_the_users_barlift(self):
		self.assertEqual(hashlib.sha1(self.data).hexdigest(), "77d0fc0f3e6976ee1b26c78083890fe8de4689ab")
		self.assertEqual(len(self.data), 4819)

	def test_text_gives_the_bytes_of_the_file(self):
		self.assertEqual(self.fixture.text().encode("latin-1"), self.data)

	def test_save_and_start_zone(self):
		self.assertEqual(self.fixture.SAVE, "tas_barstrafed")
		self.assertEqual(self.fixture.START_ZONE, "zone(327.039, 5.042, -161.451 | 0.2, 0.2, 0.2, 0, 0)")
		self.assertEqual(self.fixture.VALUES, {"tas_strafebot_kick_margin": "0.0001", "tas_strafebot_band_margin": "0.0001"})

	def test_without_editor_drops_the_editor_section_and_keeps_crlf(self):
		text = self.fixture.text()
		stripped = self.fixture.without_editor(text)
		self.assertNotIn("[editor]", stripped)
		self.assertTrue(text.startswith(stripped))
		self.assertIn("\r\n", stripped)
		self.assertNotIn("\n", stripped.replace("\r\n", ""))
		self.assertIn("[script_event]\r\n", stripped)


class BarliftTableTest(unittest.TestCase):
	"""tools/tas_tests/barlift-jumps.txt: the jmax | gap of every strafed jump of the fixture (ruling S-65)."""

	def test_the_table_has_the_17_strafed_jumps(self):
		spec = importlib.util.spec_from_file_location("test_bar_fixture_common", COMMON)
		common = importlib.util.module_from_spec(spec)
		spec.loader.exec_module(common)
		pairs = common.read_table()
		self.assertEqual(len(pairs), 17)
		self.assertEqual(pairs[0], ("14.235", "9.777"))
		self.assertEqual(pairs[-1], ("13.693", "7.591"))


if __name__ == "__main__":
	unittest.main()
