import contextlib
import io
import os
import tempfile
import unittest

from tools import tas_event_compare as ec


A = [
	"[tas_test] llt sec r1 begin",
	"[tas_event] st=-1 drop wpn_pm id=7 by=npc item=1.000000,2.000000,3.000000 actor_disp=0.000000,0.000000,0.000000 | w=hp f=10 g=0",
	"[tas_event] st=0 cond health=1.0000000 power=1.0000000 weight=11.4660 items=18 belt=0 invhash=01020304 bag=0A0B0C0D | w=tr f=31 g=2",
	"[tas_event] st=1373 open carbody holder=level cur=512.0,384.0 vis=1 | w=tr f=1404 g=1375",
	"[tas_event] st=1373 press btn=1 cur=880.0,768.0 win=carbody at=CUI3tButton took=1 | w=tr f=1404 g=1375",
	"[tas_event] st=1374 transfer wpn_ak74 id=6365 from=rad_stalker_dead to=actor | w=tr f=1405 g=1376",
	"[tas_event] st=1380 hit by=stalker_1 id=500 type=7 power=0.100000 impulse=1.000000 | w=tr f=1411 g=1382",
	"[tas_event] st=1381 cond health=0.9000000 power=1.0000000 weight=14.0000 items=19 belt=1 invhash=01020305 bag=0A0B0C0E | w=tr f=1412 g=1383",
	"[tas_test] llt sec r1 end",
]


def b_of(a, old, new):
	return [l.replace(old, new) for l in a]


class ParseTest(unittest.TestCase):
	def test_the_part_before_the_bar_is_parsed_into_st_kind_and_fields(self):
		e = ec.parse_line(A[3])
		self.assertEqual((e.st, e.kind), (1373, "open"))
		self.assertEqual(e.fields[0], ("arg1", "carbody"))
		self.assertEqual(e.field("cur"), "512.0,384.0")
		self.assertNotIn("w=tr", e.comparable)

	def test_other_lines_are_not_events(self):
		self.assertIsNone(ec.parse_line("[tas_test] nohit st=5 by=x id=1"))
		self.assertIsNone(ec.parse_line(A[0]))


class CompareTest(unittest.TestCase):
	def test_equal_runs_ignore_frame_and_world_after_the_bar(self):
		b = b_of(A, "w=tr", "w=lv")
		b = b_of(b, "f=1404", "f=99")
		ok, text, _, _ = ec.compare_lines(A, b)
		self.assertTrue(ok, text)

	def test_the_first_differing_field_is_named_with_its_st(self):
		b = b_of(A, "cur=880.0,768.0", "cur=45.0,360.0")
		ok, text, _, _ = ec.compare_lines(A, b)
		self.assertFalse(ok)
		self.assertIn("st=1373", text)
		self.assertIn("kind press: field cur A=880.0,768.0 B=45.0,360.0", text)

	def test_before_hit_drops_the_lines_from_the_first_hit_on(self):
		b = b_of(A, "items=19", "items=20")
		self.assertFalse(ec.compare_lines(A, b)[0])
		ok, text, _, _ = ec.compare_lines(A, b, before_hit=True)
		self.assertTrue(ok, text)
		self.assertIn("first hit at st 1380", text)

	def test_ghost_lines_are_a_kind_of_the_hit_subset_and_cut_before_hit(self):
		# tas_ghost_bullets (design 2026-12-10-tas-ghost-bullets, D5): the ghost line exists only in live and true runs.
		ghost = "[tas_event] st=1377 ghost by=stalker_1 id=500 | w=tr f=1408 g=1379"
		b = A[:6] + [ghost] + A[6:]
		self.assertIn("ghost", ec.KINDS)
		self.assertIn("ghost", ec.SUBSETS["hit"])
		self.assertIn("ghost", ec.SUBSETS["all"])
		self.assertEqual(ec.parse_line(ghost).kind, "ghost")
		self.assertFalse(ec.compare_lines(A, b)[0])
		self.assertFalse(ec.compare_lines(A, b, kinds=set(ec.SUBSETS["all"]))[0])
		self.assertTrue(ec.compare_lines(A, b, exclude=("ghost",))[0])
		ok, text, _, _ = ec.compare_lines(A, b, before_hit=True)
		self.assertTrue(ok, text)
		self.assertIn("first hit at st 1377", text)

	def test_cond_and_kind_subsets(self):
		b = b_of(A, "to=actor", "to=rad_stalker_dead")
		self.assertTrue(ec.compare_lines(A, b, kinds={"cond"})[0])
		self.assertFalse(ec.compare_lines(A, b, kinds=set(ec.SUBSETS["inv"]))[0])
		self.assertTrue(ec.compare_lines(A, b, exclude=("transfer",))[0])

	def test_ignored_fields(self):
		b = b_of(A, "vis=1", "vis=0")
		self.assertFalse(ec.compare_lines(A, b)[0])
		self.assertTrue(ec.compare_lines(A, b, ignore=("open.vis",))[0])

	def test_a_shorter_side_differs(self):
		ok, text, _, _ = ec.compare_lines(A, A[:-2])
		self.assertFalse(ok)
		self.assertIn("A has 7 lines, B has 6", text)

	def test_program_only_and_st_range(self):
		b = b_of(A, "wpn_pm", "wpn_walther")
		self.assertFalse(ec.compare_lines(A, b)[0])
		self.assertTrue(ec.compare_lines(A, b, program_only=True)[0])
		self.assertTrue(ec.compare_lines(A, b, st_from=0)[0])


class MainTest(unittest.TestCase):
	def setUp(self):
		self.dir = tempfile.TemporaryDirectory()

	def tearDown(self):
		self.dir.cleanup()

	def file(self, name, lines):
		path = os.path.join(self.dir.name, name)
		with open(path, "w") as f:
			f.write("\n".join(lines) + "\n")
		return path

	def run_main(self, *argv):
		out = io.StringIO()
		with contextlib.redirect_stdout(out):
			code = ec.main(list(argv))
		return code, out.getvalue()

	def test_exit_codes(self):
		a = self.file("a.log", ["noise"] + A + ["[tas_event] st=2000 cond health=0 | w=tr f=1 g=1"])
		b = self.file("b.log", b_of(A, "id=6365", "id=6366"))
		self.assertEqual(self.run_main(a, b, "--section", "r1")[0], 1)
		self.assertEqual(self.run_main(a, a, "--section", "r1")[0], 0)
		self.assertEqual(self.run_main(a, b, "--section", "r1", "--cond")[0], 0)
		self.assertEqual(self.run_main(a, b, "--section", "nosuch")[0], 2)
		self.assertEqual(self.run_main(a, b, "--subset", "nosuch")[0], 2)
		code, text = self.run_main(a, b, "--section", "r1", "--subset", "inv")
		self.assertEqual(code, 1)
		self.assertIn("field id A=6365 B=6366", text)


if __name__ == "__main__":
	unittest.main()
