"""The TAS-free check of the srm demo system (design C.6).

    python tools/srm_demo_tas_free_check.py [--root <checkout>]

Run it before every commit of the feature. Exit code 0: clean, 1: at least one line "file:line: rule N: message"
or "file: cannot be read: reason".

  1  no TAS header, namespace, symbol or variable in the feature folders
  2  no TAS macro or atlas name in the toolkit copy srm_ui
  3  the hook manifest and the demo hooks in the engine files agree
  4  the standalone srm tests use no TAS header and no TAS include path
  5  no private key in xr_3da, tools, docs, and the build key file is ignored by git

Comments may say anything. A string literal may speak about TAS ("lockstep") but must not name a tas_* variable,
because that is how the console is read. The preprocessor is not run: code under #if 0 counts as code.
A file that cannot be read is a finding of its own. Feature files of other kinds (.ps, .def) are listed as notes.
"""
import argparse
import bisect
import os
import re
import subprocess
import sys

FEATURE_FOLDERS = ("xr_3da/srm_demo", "xr_3da/xrGame/srm_demo", "xr_3da/xrGame/srm_ui", "xr_3da/srm_encode",
	"xr_3da/srm_zlib", "tools/srm_demo_verify")
FEATURE_PREFIX = "xrSound/Srm"
TOOLKIT = "xr_3da/xrGame/srm_ui/"
ENGINE_FOLDERS = ("xr_3da", "xrCore", "xrSound", "xrCDB")
TESTS = "xr_3da/tests"
BUILD_SCRIPT = TESTS + "/build_srm_test.bat"
MANIFEST = "tools/srm_demo_hooks.txt"
KEY_FOLDERS = ("xr_3da", "tools", "docs")
BUILD_KEY = "intermediate/srm_demo_buildkey.inc"
# The one file that talks to bcrypt.h (spec C.1) has to name the blob type.
CRYPTO_FILE = "xr_3da/srm_demo/crypto/SrmCryptoCng.cpp"

CPP = (".h", ".hpp", ".hxx", ".inl", ".inc", ".c", ".cc", ".cpp", ".cxx", ".rc", ".hlsl", ".fx")
PROJECT = (".vcxproj", ".filters", ".props", ".targets", ".vcproj")

# Names of the speedrun timer, the speedometer and other older srm parts: no demo hooks.
OLD_SRM = re.compile(r"g_srm_(timer|speedometer|show_position|change_level_|active_tutorial_name$|load_redraw$)")
# The demo hooks of the hook list D.2, whatever they are called. The bytes are the quick look before the scanner.
HOOK_START = r"SRM[A-Z]|g_srm_|g_pFSLedgerHook|srm_peek|srm_get_state|srm_host_frame|SSrmSkelAccess|srm_particle_exists|srm_light_update"
HOOK = re.compile(r"(?:%s)\w*$" % HOOK_START, re.A)
HOOK_BYTES = re.compile(HOOK_START.encode())

TAS_SYMBOL = re.compile(r"\b(?:g?_?tas_\w+|tased\b)", re.A)
# TASReplayerActive, CCC_TASLockstep, TAS_Highlight_Elevator_Zone, and with one or two letters in front STASZone,
# ITASEditorHost. Not TASK_RUN, not STASH_BOX, and not a neutral constant with the word in it like TE_TAS_SESSION.
TAS_NAME = re.compile(r"^TAS_|(?:^|_)TAS(?!K)[A-Z]|^[A-Za-z]{1,2}TAS(?!K)[A-Z][a-z]", re.A)
TAS_PART = re.compile(r"strafebot|lockstep", re.I)
# A path with a part that starts with "tas" (Windows ignores the case), but not "task".
TAS_PATH = re.compile(r"(?:^|[\\/;\"'>=\s])(tas(?!k)\w*)", re.I | re.A)

TOKEN = re.compile(r"""
	(?P<comment>//[^\n]*|/\*.*?(?:\*/|\Z))
	|(?P<raw>(?<!\w)(?:u8|[uUL])?R"(?P<delim>[^\s()\\"]{0,16})\((?P<rawtext>.*?)\)(?P=delim)")
	|(?P<include>\#(?:[ \t]|/\*.*?\*/)*(?:include|import)(?:[ \t]|/\*.*?\*/)*(?P<path><[^>\n]*>|"[^"\n]*"))
	|(?P<string>"(?:[^"\\\n]|\\.)*"?)
	|(?P<number>(?<!\w)\.?\d(?:'?\w|\.)*)
	|(?P<char>'(?:[^'\\\n]|\\.)*'?)
	|(?P<name>[A-Za-z_]\w*)
	""", re.X | re.S | re.A)
SPLICE = re.compile(r"\\\r?\n")


def scan_cpp(text):
	"""Yields (kind, line, text) for every include path, string literal and name in C++ text."""
	if "\\\n" in text or "\\\r\n" in text:
		# A backslash at the end of a line joins it with the next one, even inside a comment or a word.
		joined, length, removed = [], 0, []
		pieces = SPLICE.split(text)
		for piece in pieces:
			joined.append(piece)
			length += len(piece)
			removed.append(length)
		text = "".join(joined)
		removed.pop()
	else:
		removed = []
	ends = [m.start() for m in re.finditer("\n", text)]
	for m in TOKEN.finditer(text):
		kind = m.lastgroup
		if kind in ("comment", "number", "char"):
			continue
		# A name that starts exactly at a joint belongs to the second line.
		line = 1 + bisect.bisect_left(ends, m.start()) + bisect.bisect_right(removed, m.start())
		if kind == "include":
			yield "include", line, m["path"][1:-1]
		elif kind == "string":
			yield "string", line, m["string"].strip('"')
		elif kind == "raw":
			yield "string", line, m["rawtext"]
		else:
			yield "name", line, m["name"]


class Checker:
	def __init__(self, root):
		self.root = root
		self.violations = []
		self.unreadable = {}
		self.notes = []
		self.files = sorted(self.walk())

	def walk(self):
		for top in sorted(set(ENGINE_FOLDERS + KEY_FOLDERS)):
			for folder, folders, names in os.walk(os.path.join(self.root, top)):
				folders[:] = [f for f in folders if f not in ("__pycache__", ".vs", ".git")]
				place = os.path.relpath(folder, self.root).replace(os.sep, "/")
				for name in names:
					yield place + "/" + name

	def read(self, path):
		try:
			with open(os.path.join(self.root, path), "rb") as f:
				return f.read()
		except FileNotFoundError:
			return b""		# deleted since the walk: builds and other sessions work in the same checkout
		except OSError as e:
			self.unreadable[path] = e.strerror or str(e)
			return b""

	def text(self, path):
		# Some engine files hold Windows-1251 text; everything the check looks for is ASCII.
		return self.read(path).decode("latin-1")

	def exists(self, path):
		return os.path.exists(os.path.join(self.root, path))

	def bad(self, path, line, rule, message):
		self.violations.append((path, line or 0, rule, message))

	@staticmethod
	def is_feature(path):
		return path.startswith(FEATURE_PREFIX) or path.startswith(tuple(f + "/" for f in FEATURE_FOLDERS))

	def check_feature(self):
		for folder in FEATURE_FOLDERS:
			if not self.exists(folder):
				self.notes.append("%s: not there yet, skipped" % folder)
		if not any(p.startswith(FEATURE_PREFIX) for p in self.files):
			self.notes.append("%s*: not there yet, skipped" % FEATURE_PREFIX)
		for path in filter(self.is_feature, self.files):
			if path.lower().endswith(CPP):
				self.check_feature_code(path)
			elif path.lower().endswith(PROJECT):
				for number, line in enumerate(self.text(path).splitlines(), 1):
					m = TAS_PATH.search(line)
					if m:
						self.bad(path, number, 1, "project file names the TAS path '%s'" % m[1])
			else:
				self.notes.append("%s: not searched for TAS names, the check does not know this kind of file" % path)

	def check_feature_code(self, path):
		for kind, line, text in scan_cpp(self.text(path)):
			if kind == "include":
				if TAS_PATH.search(text):
					self.bad(path, line, 1, "include of a TAS header: %s" % text)
				continue
			word = next((w for w in ("TASUI_", "TASED_", "$user$tas_") if w in text), None)
			if word and path.startswith(TOOLKIT):
				self.bad(path, line, 2, "'%s' of the TAS toolkit in srm_ui: %s" % (word, text))
			else:
				self.check_word(path, kind, line, text)

	def check_word(self, path, kind, line, text):
		m = TAS_SYMBOL.search(text)
		if m:
			self.bad(path, line, 1, "TAS symbol %s'%s'" % ("in a string: " if kind == "string" else "", m[0]))
		# The neutral facts that the TAS side pushes have names like SRMD_FEATURE_LOCKSTEP (spec C.2).
		elif kind == "name" and (TAS_NAME.search(text) or TAS_PART.search(text)) and not text.startswith("SRMD_"):
			self.bad(path, line, 1, "TAS name: %s (only SRMD_* constants may carry the word)" % text)

	def check_hooks(self):
		covered = self.read_manifest()
		for path in self.files:
			if not path.startswith(tuple(f + "/" for f in ENGINE_FOLDERS)) or not path.lower().endswith(CPP):
				continue
			if self.is_feature(path) or path.startswith(TESTS + "/") or not HOOK_BYTES.search(self.read(path)):
				continue
			seen = set()
			for kind, line, name in scan_cpp(self.text(path)):
				if kind != "name" or not HOOK.match(name) or OLD_SRM.match(name):
					continue
				if (path, line, name) not in covered and (line, name) not in seen:
					seen.add((line, name))
					self.bad(path, line, 3, "%s is used here but not listed in %s" % (name, MANIFEST))

	def read_manifest(self):
		"""Checks the entries and returns the hook uses they cover as (file, line, name)."""
		covered = set()
		if not self.exists(MANIFEST):
			self.bad(MANIFEST, None, 3, "the hook manifest is missing")
			return covered
		names_of = {}
		for number, entry in enumerate(self.text(MANIFEST).splitlines(), 1):
			if not entry.strip() or entry.lstrip().startswith("#"):
				continue
			# The anchor stands in the middle, so it may itself contain the separator.
			parts = [p.strip() for p in entry.split("|", 1)]
			parts[1:] = [p.strip() for p in parts[-1].rsplit("|", 1)] if len(parts) == 2 else []
			names = [n.strip() for n in parts[2].split(",")] if len(parts) == 3 else []
			if not names or not parts[0] or not parts[1] or not all(re.fullmatch(r"[A-Za-z_]\w*", n, re.A) for n in names):
				self.bad(MANIFEST, number, 3, "an entry is 'file | anchor text | function[, function]': %s" % entry.strip())
				continue
			path, anchor = parts[0], " ".join(parts[1].split())
			if not os.path.isfile(os.path.join(self.root, path)):
				self.bad(MANIFEST, number, 3, "there is no file %s" % path)
				continue
			if path not in names_of:
				text = self.text(path)
				places = {}
				for kind, line, name in scan_cpp(text):
					if kind == "name":
						places.setdefault(line, set()).add(name)
				names_of[path] = [" ".join(l.split()) for l in text.split("\n")], places
			lines, places = names_of[path]
			hits = [i for i, line in enumerate(lines, 1) for _ in range(line.count(anchor))]
			if len(hits) != 1:
				self.bad(MANIFEST, number, 3, "anchor %s in %s, expected exactly once: %s"
					% ("found %d times" % len(hits) if hits else "not found", path, anchor))
				continue
			for name in names:
				if name in places.get(hits[0], ()):
					covered.add((path, hits[0], name))
				else:
					self.bad(MANIFEST, number, 3, "%s is not in the code of %s:%d" % (name, path, hits[0]))
		return covered

	def check_tests(self):
		for path in self.files:
			if path.startswith(TESTS + "/srm_") and path.lower().endswith(CPP):
				for kind, line, text in scan_cpp(self.text(path)):
					if kind == "include" and TAS_PATH.search(text):
						self.bad(path, line, 4, "srm test includes a TAS header: %s" % text)
		if not self.exists(BUILD_SCRIPT):
			self.bad(BUILD_SCRIPT, None, 4, "the build script of the srm tests is missing")
			return
		for number, line in enumerate(self.text(BUILD_SCRIPT).splitlines(), 1):
			if re.match(r"\s*@?\s*(rem\b|::)", line, re.I):
				continue
			if "tas_editor" in line.lower():
				self.bad(BUILD_SCRIPT, number, 4, "tas_editor in the build of the srm tests: %s" % line.strip())

	# Every pattern has a plain byte string that must occur first; that keeps 80 MB of files cheap. No pattern
	# matches its own source text.
	PEM = re.compile(rb"-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY-----")
	BLOB_NAME = re.compile(rb"BCRYPT_ECC[P]RIVATE")
	KEY_PATTERNS = (
		(b"PRIVATE KEY--", PEM, "PEM text"),
		(b"BCRYPT_ECC", BLOB_NAME, "CNG private blob type"),
		# The magics of the ECDSA and of the ECDH private blob.
		(b"0x45", re.compile(rb"0x45\s*,\s*0x43\s*,\s*0x(?:53|4[Bb])\s*,\s*0x32"), "blob magic"),
		(b"\\x45", re.compile(rb"\\x45\\x43\\x(?:53|4[Bb])\\x32"), "blob magic"),
		(b"435332", re.compile(rb"(?<![0-9A-Fa-f])45[4]35332"), "blob magic"),
		(b"434b32", re.compile(rb"(?<![0-9A-Fa-f])45[4]34b32"), "blob magic"),
		(b"434B32", re.compile(rb"(?<![0-9A-Fa-f])45[4]34B32"), "blob magic"),
		(b"45 43 53", re.compile(rb"\b45 43 53 [3]2\b"), "blob magic"),
		(b"45 43 4", re.compile(rb"\b45 43 4[Bb] [3]2\b"), "blob magic"),
		(b"32534345", re.compile(rb"0[xX]3[2]534345"), "blob magic"),
		(b"324b4345", re.compile(rb"0[xX]3[2]4b4345"), "blob magic"),
		(b"324B4345", re.compile(rb"0[xX]3[2]4B4345"), "blob magic"),
		(b"ECS2", re.compile(rb"ECS2[ ]\0\0\0"), "binary key blob"),
		(b"ECK2", re.compile(rb"ECK2[ ]\0\0\0"), "binary key blob"),
		# The line of a key file with the private number. (Starting with a letter keeps the search fast.)
		(b"d=", re.compile(rb"d(?<![^\s]d)=[0-9A-Fa-f]{64}(?![0-9A-Fa-f])"), "key file"),
	)

	def check_keys(self):
		for path in self.files:
			if not path.startswith(tuple(f + "/" for f in KEY_FOLDERS)):
				continue
			data = self.read(path)
			for plain, pattern, what in self.KEY_PATTERNS:
				if plain not in data:
					continue
				# The name of the blob type is no key: prose and the CNG file may use it.
				if pattern is self.BLOB_NAME and (path == CRYPTO_FILE or path.lower().endswith(".md")):
					continue
				for m in pattern.finditer(data):
					self.bad(path, data.count(b"\n", 0, m.start()) + 1, 5, "looks like a private key (%s)" % what)
		try:
			code = subprocess.run(["git", "-C", self.root, "check-ignore", "-q", BUILD_KEY],
				stderr=subprocess.DEVNULL).returncode
		except OSError:
			code = -1
		if code == 1:
			self.bad(BUILD_KEY, None, 5, "the build key file is not ignored by git")
		elif code:
			self.bad(BUILD_KEY, None, 5, "git could not say whether the build key file is ignored (code %d)" % code)


def run(root):
	"""Returns (violations, notes), both lists of lines."""
	c = Checker(root)
	c.check_feature()
	c.check_hooks()
	c.check_tests()
	c.check_keys()
	lines = ["%s: rule %d: %s" % (path + (":%d" % line if line else ""), rule, message)
		for path, line, rule, message in sorted(c.violations)]
	return ["%s: cannot be read: %s" % item for item in sorted(c.unreadable.items())] + lines, c.notes


def main(argv=None):
	parser = argparse.ArgumentParser(description="TAS-free check of the srm demo system (spec C.6)")
	parser.add_argument("--root", default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
		help="the checkout to look at (default: the one this script is in)")
	violations, notes = run(parser.parse_args(argv).root)
	for note in notes:
		print("note: " + note)
	for violation in violations:
		print(violation)
	print("TAS-free check: %s" % ("%d violation(s)" % len(violations) if violations else "clean"))
	return 1 if violations else 0


if __name__ == "__main__":
	sys.exit(main())
