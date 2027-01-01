"""The TAS-free check of the srm demo system (spec 2026-12-14-srm-demos-design, C.6): every rule is proved with a
planted violation in a temporary tree."""
import contextlib
import io
import os
import subprocess
import tempfile
import time
import unittest

try:
	import msvcrt
except ImportError:
	msvcrt = None

from tools import srm_demo_tas_free_check as check

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BAT = 'rem not the include path of the TAS editor: /I..\\xrGame\\tas_editor\nif defined TAS_VCVARS32 echo x\n' \
	'cl /nologo /I.. "%NAME%.cpp" /link user32.lib\n'
HOOKS = "tools/srm_demo_hooks.txt"


class Tree(unittest.TestCase):
	"""A small clean tree; every test plants its files and looks at the findings."""

	def setUp(self):
		holder = tempfile.TemporaryDirectory()
		self.addCleanup(holder.cleanup)
		self.root = holder.name
		subprocess.run(["git", "init", "-q", self.root], check=True)
		self.put(".gitignore", "/intermediate\n")
		self.put("xr_3da/tests/build_srm_test.bat", BAT)
		self.put(HOOKS, "# nothing yet\n")

	def put(self, path, text):
		full = os.path.join(self.root, path)
		os.makedirs(os.path.dirname(full), exist_ok=True)
		with open(full, "wb") as f:
			f.write(text if isinstance(text, bytes) else text.encode("latin-1"))

	def found(self):
		return check.run(self.root)[0]

	def clean(self):
		self.assertEqual(self.found(), [])

	def one(self, where, rule, word=""):
		found = self.found()
		self.assertEqual(len(found), 1, found)
		self.assertTrue(found[0].startswith("%s: rule %d: " % (where, rule)), found[0])
		self.assertIn(word, found[0])


class Rule1(Tree):
	def test_missing_folders_are_notes(self):
		violations, notes = check.run(self.root)
		self.assertEqual(violations, [])
		self.assertEqual(len(notes), 7)

	def test_every_feature_folder_is_checked(self):
		files = ["xr_3da/srm_demo/rec/a.cpp", "xr_3da/xrGame/srm_demo/ed/a.h", "xr_3da/xrGame/srm_ui/a.inl",
			"xrSound/SrmMixer.cpp", "xr_3da/srm_encode/a.cpp", "xr_3da/srm_zlib/a.c", "tools/srm_demo_verify/rules/a.cpp"]
		for path in files:
			self.put(path, "\nint x = tas_replayer;\n")
		self.put("xrSound/SoundRender.cpp", "int x = tas_replayer;\n")
		self.assertEqual([v.split(": rule")[0] for v in self.found()], sorted(p + ":2" for p in files))

	def test_includes(self):
		for path in ("../tas_editor/Ui.h", "TASReplayer.h", "../TasEntryPoses.h", "..\\\\TASTrace.h", "tas_test_util.h"):
			for form in ('#include "%s"', "#  include <%s>", "# /* x */ include \"%s\"", "#incl\\\nude \"%s\""):
				with self.subTest(path=path, form=form):
					self.put("xr_3da/srm_demo/a.h", "#pragma once\n" + form % path + "\n")
					self.one("xr_3da/srm_demo/a.h:2", 1, "include")

	def test_code_words(self):
		for code in ("using namespace tased;", "g_tas_run_inactive = 1;", "x = _tas_y;", "TASReplayerActive ();",
				"bool m_bLockstepOn;", "strafebotRun();", "f = &TASReplayerActive;", "ITASEditorHost* host;",
				"STASEdDeviceCamera c;", "x == eTASTestInputMouse;", "class CCC_TASLockstep;", "TAS_Highlight_Elevator_Zone = 1;"):
			with self.subTest(code=code):
				self.put("xr_3da/srm_demo/a.cpp", "int a;\n\n" + code + "\n")
				self.one("xr_3da/srm_demo/a.cpp:3", 1)

	def test_variable_read_by_name(self):
		self.put("xr_3da/srm_demo/a.cpp", 'x = Console->GetBool("tas_replayer");\n')
		self.one("xr_3da/srm_demo/a.cpp:1", 1, "tas_replayer")

	def test_allowed(self):
		self.put("xr_3da/srm_demo/a.cpp", "// tas_editor, tased:: \\\n   still tased, \" unbalanced\n"
			"/* #include \"TASReplayer.h\"\n tas_x */ int n = 1'000'000; // ' tased\n"
			'const char* s = "/* \\" // "; char q = \'"\'; // tased\n'
			'const char* r = R"x(" // )" )x"; // tased\n'
			'#include "Tasks.h"\n'
			"u32 f = SRMD_FLAVOUR_TAS_CAPABLE | SRMD_FEATURE_LOCKSTEP; say(\"lockstep, strafebot\", \"tas_\");\n"
			"int atas_x, database; TASK_RUN(1); MB_TASKMODAL; GAME_TASK_ID t; STASH_BOX s; m_STASH = TE_TAS_SESSION;\n")
		self.clean()

	def test_code_after_tricky_literals_is_still_code(self):
		for text in ('s = "//"; tased::X();', "c = '\"'; tased::X();", 'r = R"(\\")"; tased::X();',
				"n = 1'000; tased::X(); c = 'a';", "/* // */ tased::X();", 's = "\\\\"; tased::X(); t = "";'):
			with self.subTest(text=text):
				self.put("xr_3da/srm_demo/a.cpp", text + "\n")
				self.one("xr_3da/srm_demo/a.cpp:1", 1, "tased")

	def test_project_file(self):
		self.put("xr_3da/srm_encode/a.vcxproj", '<a>\n<ClCompile Include="..\\TASTrace.cpp" />\n<I>..\\xrGame\\tas_editor;x</I>\n')
		self.assertEqual([v.split(": ")[0][-2:] for v in self.found()], [":2", ":3"])


	def test_feature_file_that_no_rule_reads_is_noted(self):
		self.put("xr_3da/srm_demo/dev/blur.ps", "float4 main();\n")
		self.put("xr_3da/srm_encode/a.def", "EXPORTS\n")
		self.put("xr_3da/srm_demo/a.cpp", "int x;\n")
		self.put("xr_3da/other.ps", "\n")
		violations, notes = check.run(self.root)
		self.assertEqual(violations, [])
		self.assertEqual([n.split(": ")[0] for n in notes if "not searched" in n],
			["xr_3da/srm_demo/dev/blur.ps", "xr_3da/srm_encode/a.def"])


class Unreadable(Tree):
	@unittest.skipUnless(msvcrt, "needs the file locks of Windows")
	def test_locked_file_is_a_finding_and_the_rest_is_still_reported(self):
		self.put("xr_3da/srm_demo/a.cpp", "tased::X();\n")
		self.put("xr_3da/srm_demo/b.cpp", "tased::X();\n")
		with open(os.path.join(self.root, "xr_3da/srm_demo/a.cpp"), "rb") as f:
			msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
			try:
				found = self.found()
			finally:
				f.seek(0)
				msvcrt.locking(f.fileno(), msvcrt.LK_UNLCK, 1)
		self.assertEqual(len(found), 2, found)
		self.assertTrue(found[0].startswith("xr_3da/srm_demo/a.cpp: cannot be read"), found[0])
		self.assertTrue(found[1].startswith("xr_3da/srm_demo/b.cpp:1: rule 1: "), found[1])


class Rule2(Tree):
	def test_toolkit_words(self):
		for code in ("TASUI_ASSERT;", "int TASED_X;", 'tex = "$user$tas_ui_atlas";'):
			with self.subTest(code=code):
				self.put("xr_3da/xrGame/srm_ui/SrmUiDraw.h", "\n" + code + " // TASUI_\n")
				self.one("xr_3da/xrGame/srm_ui/SrmUiDraw.h:2", 2)


class Rule3(Tree):
	ENGINE = "void f()\n{\n\tif (g_srm_demo_on)\tSRMDemoOnPause(on, a || b);\n}\n"
	ENTRY = "xr_3da/device.cpp | if (g_srm_demo_on) SRMDemoOnPause(on, a || b); | g_srm_demo_on, SRMDemoOnPause\n"

	def test_listed_hook(self):
		self.put("xr_3da/device.cpp", self.ENGINE)
		self.put(HOOKS, "# comment\n\n" + self.ENTRY)
		self.clean()

	def test_unlisted_hook(self):
		for folder in ("xr_3da", "xr_3da/xrGame", "xrCore", "xrSound", "xrCDB"):
			with self.subTest(folder=folder):
				self.put(folder + "/a.cpp", "\nSRMDemoOnFocus(1);\n")
				self.one(folder + "/a.cpp:2", 3, "SRMDemoOnFocus")
				self.put(folder + "/a.cpp", "")

	def test_hooks_with_other_names(self):
		for code, name in (("SRMDraw2DFrameEnd(0);", "SRMDraw2DFrameEnd"), ("SRMExclusiveSet(0);", "SRMExclusiveSet"),
				("if (g_pFSLedgerHook) x();", "g_pFSLedgerHook"), ("IC s32 srm_peek() const;", "srm_peek"),
				("virtual BOOL srm_get_state() = 0;", "srm_get_state"), ("srm_host_frame();", "srm_host_frame"),
				("friend struct SSrmSkelAccess;", "SSrmSkelAccess")):
			with self.subTest(name=name):
				self.put("xr_3da/a.cpp", "\n" + code + "\n")
				self.put(HOOKS, "# nothing yet\n")
				self.one("xr_3da/a.cpp:2", 3, name)
				self.put(HOOKS, "xr_3da/a.cpp | %s | %s\n" % (code, name))
				self.clean()

	def test_second_use_on_another_line(self):
		self.put("xr_3da/device.cpp", self.ENGINE + "SRMDemoOnPause(0, 0);\n")
		self.put(HOOKS, self.ENTRY)
		self.one("xr_3da/device.cpp:5", 3, "SRMDemoOnPause")

	def test_listed_under_one_name_only(self):
		self.put("xr_3da/device.cpp", self.ENGINE)
		self.put(HOOKS, self.ENTRY.replace("g_srm_demo_on, ", ""))
		self.one("xr_3da/device.cpp:3", 3, "g_srm_demo_on")

	def test_entry_not_found_twice_or_dead(self):
		self.put(HOOKS, "\n" + self.ENTRY)
		self.one(HOOKS + ":2", 3, "no file")
		self.put("xr_3da/device.cpp", "int x;\n")
		self.one(HOOKS + ":2", 3, "not found")
		self.put("xr_3da/device.cpp", self.ENGINE + self.ENGINE)
		self.assertIn("found 2 times", self.found()[0])
		self.put("xr_3da/device.cpp", "// " + self.ENGINE.split("\n")[2] + "\n")
		self.assertTrue(all("not in the code" in v for v in self.found()))
		self.assertEqual(len(self.found()), 2)

	def test_trailing_comment_tells_equal_hooks_apart(self):
		self.put("xr_3da/device.cpp", "SRMDemoOnX(); // keys\nSRMDemoOnX(); // mouse\n")
		self.put(HOOKS, "xr_3da/device.cpp | SRMDemoOnX(); // keys | SRMDemoOnX\nxr_3da/device.cpp | SRMDemoOnX(); // mouse | SRMDemoOnX\n")
		self.clean()

	def test_bad_manifest(self):
		for line in ("xr_3da/a.cpp | SRMDemoOnX", "a | b | ", " | b | c", "a | b | c d", "a |  | c"):
			with self.subTest(line=line):
				self.put(HOOKS, line + "\n")
				self.one(HOOKS + ":1", 3, "file | anchor text | function")
		os.remove(os.path.join(self.root, HOOKS))
		self.one(HOOKS, 3, "missing")

	def test_not_hooks(self):
		self.put("xr_3da/a.cpp", "BOOL g_srm_timer_x, g_srm_speedometer, g_srm_load_redraw; SpeedrunTimerReset(); SSrmClock c; srm_timer = 1;\n"
			'#include "srm_demo/SRMDemo.h"\n// SRMDemoOnX\nCMD("g_srm_demo_on");\n')
		self.put("xr_3da/tests/a.cpp", "SRMDemoOnX();\n")
		self.put("xr_3da/srm_demo/a.cpp", "SRMDemoOnX();\n")
		self.put("docs/a.cpp", "SRMDemoOnX();\n")
		self.clean()


class Rule4(Tree):
	def test_test_includes(self):
		for path in ("tas_test_util.h", "../xrGame/tas_editor/ui/TasUiDraw.h", "../TASTrace.h"):
			with self.subTest(path=path):
				self.put("xr_3da/tests/srm_x_test.cpp", '#include <stdio.h>\n#include "%s"\n' % path)
				self.one("xr_3da/tests/srm_x_test.cpp:2", 4)
		self.put("xr_3da/tests/srm_x_test.cpp", '// #include "tas_test_util.h"\n')
		self.put("xr_3da/tests/tas_x_test.cpp", '#include "tas_test_util.h"\n')
		self.clean()

	def test_shared_test_header(self):
		self.put("xr_3da/tests/srm_ui_soft.h", '#include "tas_ui_soft.h"\n')
		self.one("xr_3da/tests/srm_ui_soft.h:1", 4)

	def test_build_script(self):
		self.put("xr_3da/tests/build_srm_test.bat", BAT.replace("cl /nologo", "cl /I..\\xrGame\\tas_editor"))
		self.one("xr_3da/tests/build_srm_test.bat:3", 4, "tas_editor")
		self.put("xr_3da/tests/build_srm_test.bat", "set INCLUDE=x\\tas_editor;%INCLUDE%\n")
		self.one("xr_3da/tests/build_srm_test.bat:1", 4, "tas_editor")
		os.remove(os.path.join(self.root, "xr_3da/tests/build_srm_test.bat"))
		self.one("xr_3da/tests/build_srm_test.bat", 4, "missing")


class Rule5(Tree):
	# Put together at run time: this file must pass the rule itself.
	NAME = "BCRYPT_ECC" + "PRIVATE_BLOB"
	KEYS = ["-----BEGIN %sPRIVATE KEY-----" % kind for kind in ("", "EC ", "ENCRYPTED ")] + [
		", ".join("0x%02X" % b for b in b"ECS2"), "".join("\\x%02x" % b for b in b"ECS2"), b"ECS2".hex() + "20000000",
		b"ECS2".hex(" "), "0x%08x" % int.from_bytes(b"ECS2", "little"), "ECS2" + " \0\0\0",
		", ".join("0x%02X" % b for b in b"ECK2"), "".join("\\x%02x" % b for b in b"ECK2"), b"ECK2".hex() + "20000000",
		b"ECK2".hex().upper(), b"ECK2".hex(" "), "0x%08x" % int.from_bytes(b"ECK2", "little"),
		"0x%08X" % int.from_bytes(b"ECK2", "little"), "ECK2" + " \0\0\0", "d=" + "5a" * 32, "\td=" + "5A" * 32 + "\r"]

	def test_keys(self):
		for text in self.KEYS + [self.NAME]:
			for path in ("xr_3da/a.inc", "tools/srm_demo_verify/b.txt"):
				with self.subTest(text=text, path=path):
					self.put(path, "x\n" + text + "\n")
					self.one(path + ":2", 5, "private key")
					self.put(path, "")

	def test_no_key_file(self):
		for text in ("xy=" + "5a" * 64, "id=" + "5a" * 32, "d=" + "5a" * 31, "d=" + "5a" * 33, "sha256_of_d=" + "5a" * 32):
			with self.subTest(text=text):
				self.put("xr_3da/a.txt", "x\n" + text + "\n")
				self.clean()

	def test_docs(self):
		self.put("docs/a.md", "The check looks for `%s` and `-----BEGIN .* PRIVATE KEY-----`.\n" % self.NAME)
		self.clean()
		self.put("docs/a.md", self.KEYS[1])
		self.one("docs/a.md:1", 5)

	def test_crypto_file_may_name_the_blob_type_but_hold_no_key(self):
		self.put("xr_3da/srm_demo/crypto/SrmCryptoCng.cpp", "BCryptExportKey(k, 0, %s);\n" % self.NAME)
		self.clean()
		self.put("xr_3da/srm_demo/crypto/SrmCryptoCng.cpp", "BYTE k[] = { %s };\n" % self.KEYS[3])
		self.one("xr_3da/srm_demo/crypto/SrmCryptoCng.cpp:1", 5)

	def test_build_key_is_ignored(self):
		self.put(".gitignore", "*.obj\n")
		self.one("intermediate/srm_demo_buildkey.inc", 5, "git")


class Main(Tree):
	def main(self):
		out = io.StringIO()
		with contextlib.redirect_stdout(out):
			code = check.main(["--root", self.root])
		return code, out.getvalue()

	def test_exit_code(self):
		self.assertEqual(self.main()[0], 0)
		self.put("xr_3da/srm_demo/a.cpp", "tased::X();\n")
		code, text = self.main()
		self.assertEqual(code, 1)
		self.assertIn("xr_3da/srm_demo/a.cpp:1: rule 1: ", text)

	def test_this_checkout(self):
		"""The check does not stumble over itself. Findings in other files are not a test failure. The time is only printed: it says more
		about what else the PC does."""
		start = time.perf_counter()
		found = check.run(REPO)[0]
		print("test_this_checkout: %.1f s" % (time.perf_counter() - start))
		self.assertEqual([v for v in found if "tas_free_check" in v or "hooks.txt" in v.split(": ")[0]], [])


if __name__ == "__main__":
	unittest.main()
