// Standalone test of P09c (spec F.8, C.7.11, L.1): the allow-list generator "policy make" of srm_demo_verify, the
// info text srmd::InfoFile that srm_demos_info and srm_demo_verify info both print, and that a take's ledger passes
// X10 against a generated list.
//
// A synthetic game folder: two archives in the game folder (the second replaces an entry of the first), one archive
// below the gamedata, entries stored and LZO-compressed (by the in-tree xrCompress\lzo encoder), a folder entry, an
// entry with a wrong CRC, loose files that hide archive entries, loose files that hide none, a game-folder file. The
// list must be exactly the one computed here on its own. Then a take whose ledger opens what the game would get passes
// X10 against it, and a take with a changed file does not. Hostile archives give no list. The tool's fronts
// (srm_demo_verify.exe info and policy make; build it first with tools\srm_demo_verify\build.bat) print the same text
// and write the same list as the library calls.
//
// Build. First the C code of the tree, once and without warnings, from a Visual Studio x86 command prompt at the
// root of the repository: the LZO encoder and decoder of xrCompress\lzo and the zlib files of srm_zlib (its defines).
//
//   mkdir intermediate\srm_tests_bin\srm_c_objs & cd intermediate\srm_tests_bin\srm_c_objs
//   set L=..\..\..\xrCompress\lzo& set Z="..\..\..\3rd party\FreeImage\FreeImage\Source\ZLib"
//   cl /nologo /c /O2 /MD /W0 %L%\lzo1x_1.c %L%\lzo1x_d2.c %L%\lzo_util.c %L%\lzo_ptr.c %L%\lzo_str.c
//   cl /nologo /c /O2 /MD /W0 /DWIN32 /DNDEBUG /DZ_PREFIX /DNO_GZIP %Z%\adler32.c %Z%\crc32.c %Z%\deflate.c
//      %Z%\inffast.c %Z%\inflate.c %Z%\inftrees.c %Z%\trees.c %Z%\zutil.c
//
// Then from Git Bash at the root, plain and with the arithmetic of the game (tools\srm_demo_verify\build.bat first):
//
//   D=../srm_demo; R=../../tools/srm_demo_verify; O=../../intermediate/srm_tests_bin/srm_c_objs
//   F="$R/SrmPolicyMake.cpp $R/rules/SrmInfo.cpp $R/rules/SrmVerify.cpp $R/rules/SrmReport.cpp $R/rules/SrmPolicy.cpp
//      $R/rules/SrmRuleTable.cpp $R/rules/SrmRuleX01.cpp $R/rules/SrmRuleX02.cpp $R/rules/SrmRuleX08.cpp
//      $R/rules/SrmRuleX09.cpp $R/rules/SrmRuleX10.cpp $R/rules/SrmRuleX11.cpp $R/rules/SrmRuleX12.cpp
//      $R/rules/SrmRuleX16.cpp $R/rules/SrmRuleX17.cpp $R/rules/SrmRuleX18.cpp $D/format/SrmSealed.cpp $R/rules/SrmRuleX03.cpp $R/rules/SrmRuleX04.cpp
//      $R/rules/SrmRuleX05.cpp $R/rules/SrmRuleX06.cpp $R/rules/SrmRuleX07.cpp $R/rules/SrmRuleX14.cpp
//      $D/format/SrmRecordsWorld.cpp $D/rec/SrmArchive.cpp $D/rec/SrmLedgerClass.cpp
//      $D/rec/SrmWriter.cpp $D/rec/SrmRing.cpp $D/rec/SrmSanitise.cpp $D/rec/SrmTakeFiles.cpp $D/rec/SrmTakeMachine.cpp
//      $D/format/SrmStructure.cpp $D/format/SrmContainer.cpp $D/format/SrmDeflate.cpp $D/format/SrmCodec.cpp
//      $D/format/SrmRecords.cpp $D/format/SrmIndex.cpp $D/crypto/SrmSha256.cpp $D/crypto/SrmCryptoCng.cpp $D/crypto/SrmSeal.cpp
//      $O/lzo1x_1.obj $O/lzo1x_d2.obj $O/lzo_util.obj $O/lzo_ptr.obj $O/lzo_str.obj $O/adler32.obj $O/crc32.obj
//      $O/deflate.obj $O/inffast.obj $O/inflate.obj $O/inftrees.obj $O/trees.obj $O/zutil.obj"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_policy_make_test /O2 /MD $(echo $F)"
//   SRM_TEST_OUT=srm_policy_make_test_x87 cmd //c "xr_3da\\tests\\build_srm_test.bat srm_policy_make_test /O2 /MD
//      /arch:SSE /fp:fast /DSRM_TEST_X87_24 $(echo $F)"
//   intermediate/srm_tests_bin/srm_policy_make_test/srm_policy_make_test.exe   (SRM_KEEP=1 keeps the folders in %TEMP%)
#include <float.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <algorithm>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "srm_demo/format/SrmIndex.h"
#include "srm_demo/format/SrmNotice.h"
#include "srm_demo/format/SrmSealed.h"
#include "srm_demo/format/SrmStructure.h"
#include "srm_demo/rec/SrmArchive.h"
#include "srm_demo/rec/SrmLedgerClass.h"
#include "srm_demo/rec/SrmIndicator.h"
#include "../../tools/srm_demo_verify/rules/SrmRule.h"
#include "../../xrCompress/lzo/lzo1x.h"

namespace srmd {
int PolicyMake(const wchar_t* game, const wchar_t* gamedata, const wchar_t* out_path, bool keep_hidden, FILE* log);
}

using namespace srmd;
typedef std::vector<uint8_t> Bytes;

static int g_failed = 0, g_checks = 0;

static bool check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok && ++g_failed <= 80)
		printf("FAIL: %s\n", what.c_str());
	return ok;
}
static std::string num(uint64_t v) { return std::to_string(v); }
static void set16(uint8_t* p, uint32_t v) { p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); }
static void set32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i)); }
static void append(Bytes& to, const Bytes& what) { to.insert(to.end(), what.begin(), what.end()); }
static Bytes bytes(const std::string& s) { return Bytes(s.begin(), s.end()); }
static std::string hex(const uint8_t* p, size_t n)
{
	std::string s;
	char b[3];
	for (size_t i = 0; i < n; ++i) {
		sprintf_s(b, "%02x", p[i]);
		s += b;
	}
	return s;
}
static SSha256 sha(const Bytes& b) { return Sha256(b.data(), b.size()); }

// ---------------------------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------------------------

static std::wstring g_root;

static void make_dirs(const std::wstring& path)
{
	for (size_t i = 0; i < path.size(); ++i)
		if (path[i] == L'\\' && i > 2)
			CreateDirectoryW(path.substr(0, i).c_str(), 0);
	CreateDirectoryW(path.c_str(), 0);
}
static void write(const std::wstring& path, const Bytes& b)
{
	make_dirs(path.substr(0, path.rfind(L'\\')));
	FILE* f = 0;
	if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) {
		check(false, "cannot write a test file");
		return;
	}
	if (!b.empty()) fwrite(b.data(), 1, b.size(), f);
	fclose(f);
}
static bool read(const std::wstring& path, std::string& out)
{
	FILE* f = 0;
	out.clear();
	if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return false;
	char buf[4096];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
	fclose(f);
	return true;
}
static bool exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }
static void remove_tree(const std::wstring& dir)
{
	WIN32_FIND_DATAW fd;
	HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
	if (h != INVALID_HANDLE_VALUE) {
		do {
			const std::wstring n = fd.cFileName;
			if (n == L"." || n == L"..") continue;
			const std::wstring p = dir + L"\\" + n;
			if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) remove_tree(p);
			else DeleteFileW(p.c_str());
		} while (FindNextFileW(h, &fd));
		FindClose(h);
	}
	RemoveDirectoryW(dir.c_str());
}

// The log of one PolicyMake call.
static int make(const std::wstring& game, const std::wstring& gamedata, const std::wstring& out, std::string& log, bool keep_hidden = false)
{
	FILE* f = 0;
	tmpfile_s(&f);
	const int r = PolicyMake(game.c_str(), gamedata.c_str(), out.c_str(), keep_hidden, f ? f : stdout);
	log.clear();
	if (f) {
		rewind(f);
		char buf[1024];
		size_t n;
		while ((n = fread(buf, 1, sizeof(buf), f)) > 0) log.append(buf, n);
		fclose(f);
	}
	return r;
}

// ---------------------------------------------------------------------------------------------
// Archives as xrCompress writes them: chunk 0 with the data, chunk 1 with the table (plain here; the reader of the
// scrambled and LZHUF-compressed table is SrmArchive's and tested in srm_ledger_test)
// ---------------------------------------------------------------------------------------------

struct SArcEntry
{
	std::string name;
	Bytes real;
	bool lzo = false;
	bool bad_crc = false;
	bool folder = false;
};

static Bytes lzo_pack(const Bytes& in)
{
	static std::vector<uint8_t> work(LZO1X_1_MEM_COMPRESS);
	Bytes out(in.size() + in.size() / 64 + 16 + 3 + 64);
	lzo_uint n = lzo_uint(out.size());
	check(lzo1x_1_compress(in.data(), lzo_uint(in.size()), out.data(), &n, work.data()) == LZO_E_OK, "lzo compress");
	out.resize(n);
	return out;
}

// The archive file; 'table' gets the stored bytes of the table chunk (whose SHA-256 is the table hash).
static Bytes make_archive(const std::vector<SArcEntry>& entries, Bytes& table)
{
	Bytes data, tab;
	for (const SArcEntry& e : entries) {
		const Bytes stored = e.folder ? Bytes() : e.lzo ? lzo_pack(e.real) : e.real;
		check(!e.lzo || stored.size() != e.real.size(), "an LZO entry differs in size from its real bytes");
		const uint32_t ptr = uint32_t(8 + data.size());
		append(data, stored);
		uint8_t h[14];
		set16(h, uint32_t(16 + e.name.size()));
		set32(h + 2, uint32_t(e.real.size()));
		set32(h + 6, uint32_t(stored.size()));
		set32(h + 10, Crc32(0, e.real.data(), e.real.size()) ^ (e.bad_crc ? 1u : 0u));
		tab.insert(tab.end(), h, h + 14);
		tab.insert(tab.end(), e.name.begin(), e.name.end());
		uint8_t p[4];
		set32(p, e.folder ? 0 : ptr);
		tab.insert(tab.end(), p, p + 4);
	}
	Bytes file(8);
	set32(&file[0], 0);
	set32(&file[4], uint32_t(data.size()));
	append(file, data);
	uint8_t c[8];
	set32(c, kArchiveTableChunk);
	set32(c + 4, uint32_t(tab.size()));
	file.insert(file.end(), c, c + 8);
	append(file, tab);
	table = tab;
	return file;
}

static Bytes text(const std::string& seed, size_t n)
{
	std::string s;
	while (s.size() < n) s += seed + " = " + num(s.size() % 7) + "\r\n";
	s.resize(n);
	return bytes(s);
}

// ---------------------------------------------------------------------------------------------
// The synthetic game folder and the list expected for it
// ---------------------------------------------------------------------------------------------

struct SGame
{
	std::wstring game, gamedata;
	std::vector<Bytes> tables;							// stored table bytes of every archive
	std::vector<std::wstring> archive_paths;
	std::map<std::string, std::pair<uint8_t, Bytes>> listed;	// name -> class, bytes the game gets
	std::map<std::string, Bytes> loose_hiding_unhashed;	// name -> bytes, listed too
	Bytes hidden_config;								// the archive's version of config\hidden.ltx, not listed
};

static const char kPrefix[] = "$fs_root$\\gamedata\\";

static SGame make_game(const std::wstring& dir)
{
	SGame g;
	g.game = dir + L"\\game";
	g.gamedata = g.game + L"\\gamedata";
	make_dirs(g.gamedata);

	const Bytes system0 = text("system0", 300), system1 = text("system1", 333), script = text("function _g()", 9000);
	const Bytes dds_a(100, 7), dds_b(10, 8), ogf = text("ogf", 512), mixed = text("Mixed", 64), crc = text("crc", 80);
	g.hidden_config = text("hidden archive", 120);
	std::vector<SArcEntry> e0 = {
		{ "config\\", Bytes(), false, false, true },
		{ "config\\system.ltx", system0 },
		{ "scripts\\_g.script", script, true },
		{ "textures\\a.dds", dds_a },
		{ "config\\hidden.ltx", g.hidden_config },
		{ "textures\\b.dds", dds_b },
		{ "meshes\\m.ogf", ogf },
		{ "Config\\Mixed.LTX", mixed },
		{ "config\\crc.ltx", crc, false, true },
	};
	std::vector<SArcEntry> e1 = { { "config\\system.ltx", system1 } };
	const Bytes xml = text("<xml/>", 200);
	std::vector<SArcEntry> e2 = { { "ui\\x.xml", xml, true } };
	Bytes t;
	write(g.game + L"\\gamedata.db0", make_archive(e0, t));
	g.tables.push_back(t);
	g.archive_paths.push_back(g.game + L"\\gamedata.db0");
	write(g.game + L"\\gamedata.db1", make_archive(e1, t));
	g.tables.push_back(t);
	g.archive_paths.push_back(g.game + L"\\gamedata.db1");
	write(g.gamedata + L"\\patch.db0", make_archive(e2, t));	// flat in the gamedata: $game_data$ registers it
	g.tables.push_back(t);
	g.archive_paths.push_back(g.gamedata + L"\\patch.db0");

	const Bytes hidden_loose = text("hidden loose", 140), b_loose(12, 9), c_loose(50, 3), new_script = text("new", 77);
	write(g.gamedata + L"\\config\\hidden.ltx", hidden_loose);
	write(g.gamedata + L"\\textures\\b.dds", b_loose);
	write(g.gamedata + L"\\textures\\c.dds", c_loose);
	write(g.gamedata + L"\\scripts\\new.script", new_script);
	write(g.game + L"\\fsgame.ltx", text("fsgame", 40));				// the game folder: no gamedata
	write(g.game + L"\\readme.txt", text("readme", 40));

	const std::string p = kPrefix;
	g.listed[p + "config\\system.ltx"] = { FC_CONFIG, system1 };		// db1 replaces db0's entry
	g.listed[p + "scripts\\_g.script"] = { FC_SCRIPT, script };
	g.listed[p + "config\\hidden.ltx"] = { FC_CONFIG, hidden_loose };	// the loose file replaces the entry
	g.listed[p + "meshes\\m.ogf"] = { FC_MODEL, ogf };
	g.listed[p + "config\\mixed.ltx"] = { FC_CONFIG, mixed };
	g.listed[p + "config\\crc.ltx"] = { FC_CONFIG, crc };				// the game gets the bytes, CRC or not
	g.listed[p + "scripts\\new.script"] = { FC_SCRIPT, new_script };
	g.listed[p + "patch\\ui\\x.xml"] = { FC_XML, xml };
	g.listed[p + "textures\\b.dds"] = { FC_TEXTURE, b_loose };		// loose, unhashed, hides an entry
	g.loose_hiding_unhashed[p + "textures\\b.dds"] = b_loose;
	return g;
}

static SSha256 archives_id(const std::vector<Bytes>& tables)
{
	std::vector<std::string> h;
	for (const Bytes& t : tables) {
		const SSha256 s = sha(t);
		h.push_back(std::string((const char*)s.b, 32));
	}
	std::sort(h.begin(), h.end());
	std::string all;
	for (const std::string& x : h) all += x;
	return Sha256(all.data(), all.size());
}

static std::string expected_list(const SGame& g)
{
	const SSha256 id = archives_id(g.tables);
	std::string s = "archives " + hex(id.b, 32) + "\n";
	for (const auto& kv : g.listed) {
		const SSha256 h = sha(kv.second.second);
		s += num(kv.second.first) + " " + hex(h.b, 32) + " " + num(kv.second.second.size()) + " " + kv.first + "\n";
	}
	return s;
}

// ---------------------------------------------------------------------------------------------
// A small recorder for the ledger: HEAD, one group per seal(), INDEX, END (as in srm_verify_rules_test)
// ---------------------------------------------------------------------------------------------

static const uint64_t kSecond = 1000000;

static SPrivateKey new_key()
{
	CSigningKey k;
	SPrivateKey out = {};
	if (!k.Generate() || !k.Export(out)) check(false, "no key");
	return out;
}
static SSignature sign(const SPrivateKey& key, const SSha256& digest)
{
	CSigningKey k;
	SSignature s = {};
	if (!k.Import(key) || !k.Sign(digest, s)) check(false, "no signature");
	return s;
}
static void fix_crc(Bytes& b) { set32(&b[36], BlockCrc(&b[0], b.data() + 40, b.size() - 40)); }

static Bytes make_block(uint8_t type, uint8_t flags, uint32_t seq, uint64_t t, uint32_t records, const Bytes& raw)
{
	SBlockHeader h = {};
	h.type = type;
	h.version = 1;
	h.flags = flags;
	h.seq = seq;
	h.t_us = t;
	h.records = records;
	h.raw = h.stored = uint32_t(raw.size());
	Bytes b(40);
	EncodeBlockHeader(h, &b[0]);
	append(b, raw);
	fix_crc(b);
	return b;
}

struct SRec { uint64_t t; uint8_t type; Bytes body; };

struct SHeadExtra
{
	bool full = false;			// every tag InfoFile prints
	std::string settings;
};

struct STake
{
	SPrologue p = {};
	Bytes prologue;
	std::vector<Bytes> blocks;
	Bytes trailer;
	SPrivateKey key = {};
	CChain chain;
	std::vector<SSha256> heads;		// the chain head in each SEAL
	uint32_t seals = 0, since = 0;
	uint64_t t = 0;
	std::map<std::pair<int, std::string>, uint32_t> dict_ids;
	uint32_t dict_next = 1;
	std::vector<SRec> dict, ledger;
	uint32_t open_ref = 1;

	uint32_t seq() const { return uint32_t(blocks.size()); }
	size_t offset(size_t i) const
	{
		size_t at = prologue.size();
		for (size_t k = 0; k < i; ++k) at += blocks[k].size();
		return at;
	}
	Bytes file() const
	{
		Bytes f = prologue;
		for (const Bytes& b : blocks) append(f, b);
		append(f, trailer);
		return f;
	}
	void put(const Bytes& b)
	{
		blocks.push_back(b);
		chain.Add(b.data(), b.data() + 40, b.size() - 40);
		++since;
	}
	void begin(const SHeadExtra& x = SHeadExtra())
	{
		RandomBytes(p.take_id, 16);
		RandomBytes(p.process_id, 16);
		p.ordinal = 3;
		prologue.resize(64);
		EncodePrologue(p, &prologue[0]);
		key = new_key();
		chain.Start(prologue.data());
		static uint8_t buf[16384];
		CHeadWriter w;
		w.Begin(buf, sizeof(buf));
		w.Text(HT_SCHEMA, "schema=1\n", 9);
		const std::string build = "branch=test\ncommit=unknown\nconfig=Release\nflavour=00000000\n";
		w.Text(HT_BUILD, build.c_str(), build.size());
		w.Bin(HT_KEY0, key.pub.xy, 64);
		uint8_t tmp[256];
		SHeadPrev prev = {};
		if (x.full) {
			memset(prev.take_id, 0xab, 16);
			memset(prev.chain.b, 0xcd, 32);
		}
		w.Bin(HT_PREV, tmp, Encode(prev, tmp, sizeof(tmp)));
		SHeadClock c = {};
		c.qpc = 1000000;
		c.qpc_frequency = 10000000;
		for (int i = 0; i < 8; ++i) c.clock[i] = 100 + i;
		c.utc_filetime = 133000000000000000ull;
		c.bias_min = -60;
		w.Bin(HT_CLOCK, tmp, Encode(c, tmp, sizeof(tmp)));
		if (x.full) {
			SHeadChallenge ch = {};
			ch.type = 1;
			memcpy(ch.text, "word\x01of the day", 15);
			w.Bin(HT_CHALLENGE, tmp, Encode(ch, tmp, sizeof(tmp)));
			const std::string start = "reason=menu\n";
			w.Text(HT_START, start.c_str(), start.size());
			const std::string machine = "os_build=19045\nwine=0\ncpu=test\tcpu\n";
			w.Text(HT_MACHINE, machine.c_str(), machine.size());
			const std::string video = "renderer=r2\n";
			w.Text(HT_VIDEO, video.c_str(), video.size());
			w.Text(HT_SETTINGS, x.settings.c_str(), x.settings.size());
			SHeadTimer tm = {};
			tm.tf.state = 2;
			tm.tf.start_reason = 1;
			tm.tf.rta_ticks = 1234567;
			tm.tf.igt_ticks = 1234000;
			tm.tf.map_ticks = 5;
			tm.tf.zero_qpc = 999;
			tm.tf.split_index = -1;
			tm.tf.split_count = 4;
			tm.tf.stutter_ms = 250;
			tm.take_has_run = true;
			w.Bin(HT_TIMER, tmp, Encode(tm, tmp, sizeof(tmp)));
			const uint8_t privacy[4] = { 1, 0, 0, 0 };
			w.Bin(HT_PRIVACY, privacy, 4);
			const uint8_t sig[64] = {};
			w.Bin(HT_SIGNATURE, sig, 64);
		}
		check(w.Ok(), "HEAD written");
		put(make_block(BT_HEAD, 0, 0, 0, 0, Bytes(buf, buf + w.Size())));
	}
	uint32_t id(int kind, const std::string& s)
	{
		const auto k = std::make_pair(kind, s);
		auto it = dict_ids.find(k);
		if (it != dict_ids.end()) return it->second;
		SDictEntry e = {};
		e.id = dict_next++;
		e.kind = uint8_t(kind);
		e.s = s.data();
		e.n = uint32_t(s.size());
		uint8_t body[600];
		const size_t n = Encode(e, body, sizeof(body));
		check(n > 0, "dict entry encoded: " + s);
		dict.push_back({ t, DICT_ENTRY, Bytes(body, body + n) });
		dict_ids[k] = e.id;
		return e.id;
	}
	template <class T> void rec(uint8_t type, const T& v)
	{
		uint8_t body[4096];
		const size_t n = Encode(v, body, sizeof(body));
		check(n > 0, "record encoded, type " + num(type));
		ledger.push_back({ t, type, Bytes(body, body + n) });
	}
	// An OPEN as the recorder writes it for the name (class by LedgerClass), and its HASH when the class is hashed.
	void open(const std::string& name, const Bytes& got, uint8_t flags)
	{
		SLedgerOpen o = {};
		o.ref = open_ref++;
		o.file = id(DK_FILE, name);
		o.cls = LedgerClass(name.c_str(), name.size(), "", 0, nullptr);
		o.flags = flags;
		o.size = o.stored = uint32_t(got.size());
		rec(LEDGER_OPEN, o);
		if (!LedgerHashed(o.cls)) return;
		SLedgerHash h = {};
		h.ref = o.ref;
		h.status = HASH_EXACT;
		h.hash = sha(got);
		rec(LEDGER_HASH, h);
	}
	void archive(uint32_t index, const std::string& name, const SSha256& table)
	{
		SLedgerArchive a = {};
		a.index = index;
		a.name = id(DK_FILE, name);
		a.size = 1000;
		a.table_hash = table;
		rec(LEDGER_ARCHIVE, a);
	}
	void block_of(uint8_t type, std::vector<SRec>& recs)
	{
		if (recs.empty()) return;
		Bytes raw(512 * 1024);
		CRecordWriter w;
		w.Begin(raw.data(), raw.size(), recs[0].t);
		for (const SRec& r : recs) check(w.Put(r.t, r.type, r.body.data(), r.body.size()), "record put");
		raw.resize(w.Size());
		put(make_block(type, 0, seq(), recs[0].t, w.Count(), raw));
		recs.clear();
	}
	void seal()
	{
		block_of(BT_DICT, dict);
		block_of(BT_LEDGER, ledger);
		const SPrivateKey next = new_key();
		SSealPayload s = {};
		s.index = seals;
		s.blocks = since;
		s.chain = chain.Head();
		heads.push_back(s.chain);
		s.t_us = t;
		for (int i = 0; i < 8; ++i) s.clock[i] = t * 10 + i;
		s.next_key = next.pub;
		s.seq = seq();
		uint8_t pay[kSealSize];
		Encode(s, pay, sizeof(pay));
		s.sig = sign(key, SealDigest(p.take_id, pay));
		Encode(s, pay, sizeof(pay));
		SBlockHeader h = {};
		h.type = BT_SEAL;
		h.version = 1;
		h.seq = seq();
		h.t_us = t;
		h.stored = h.raw = kSealSize;
		Bytes b(40);
		EncodeBlockHeader(h, &b[0]);
		b.insert(b.end(), pay, pay + kSealSize);
		fix_crc(b);
		put(b);
		++seals;
		since = 0;
		key = next;
	}
	void finish()
	{
		t += kSecond;
		seal();
		const size_t at = offset(blocks.size());
		CIndexBuilder ix;
		for (size_t i = 0; i < blocks.size(); ++i) {
			SBlockHeader h = {};
			DecodeBlockHeader(blocks[i].data(), h);
			ix.Block(h.type, h.flags, h.seq, h.epoch, h.t_us, offset(i));
		}
		Bytes index(ix.Bound());
		index.resize(ix.Finish(index.data(), index.size()));
		uint64_t raw = 0;
		for (const Bytes& b : blocks) {
			SBlockHeader h = {};
			DecodeBlockHeader(b.data(), h);
			raw += h.raw;
		}
		const Bytes ib = make_block(BT_INDEX, 0, seq(), t, 0, index);
		put(ib);
		SEndPayload e = {};
		e.reason = 1;
		e.seq = seq();
		e.t_us = t;
		e.seals = seals;
		e.raw_bytes = raw;
		e.chain = chain.Head();
		e.index_hash = Sha256(ib.data() + 40, ib.size() - 40);
		uint8_t pay[kEndSize];
		Encode(e, pay, sizeof(pay));
		e.sig = sign(key, EndDigest(p.take_id, pay));
		Encode(e, pay, sizeof(pay));
		SBlockHeader h = {};
		h.type = BT_END;
		h.version = 1;
		h.seq = seq();
		h.t_us = t;
		h.stored = h.raw = kEndSize;
		Bytes b(40);
		EncodeBlockHeader(h, &b[0]);
		b.insert(b.end(), pay, pay + kEndSize);
		fix_crc(b);
		put(b);
		trailer.resize(16);
		EncodeTrailer(at, &trailer[0]);
	}
};

struct SOut : IVerifyOut
{
	std::vector<SVerifyLine> lines;
	std::string report;
	int reports = 0;
	void Line(const SVerifyLine& l) override { lines.push_back(l); }
	void Report(const char* text) override
	{
		report = text;
		++reports;
	}
	std::string all(const char* rule) const
	{
		std::string s;
		for (const SVerifyLine& l : lines)
			if (strcmp(l.rule, rule) == 0) s += num(l.result) + ": " + l.text + " | ";
		return s;
	}
	bool has(const char* rule, int kind, const std::string& part) const
	{
		for (const SVerifyLine& l : lines)
			if (strcmp(l.rule, rule) == 0 && l.result == kind && std::string(l.text).find(part) != std::string::npos)
				return true;
		return false;
	}
	int count(const char* rule, int kind) const
	{
		int n = 0;
		for (const SVerifyLine& l : lines) n += strcmp(l.rule, rule) == 0 && l.result == kind;
		return n;
	}
};

// The tool beside the test's own output folder: intermediate\srm_demo_verify\srm_demo_verify.exe.
static std::wstring tool_path()
{
	wchar_t exe[MAX_PATH];
	GetModuleFileNameW(0, exe, MAX_PATH);
	std::wstring p = exe;
	for (int i = 0; i < 3; ++i) p = p.substr(0, p.rfind(L'\\'));
	return p + L"\\srm_demo_verify\\srm_demo_verify.exe";
}
// Runs the tool; its standard output as text (line ends as '\n') and its exit code.
static int run_tool(const std::wstring& args, std::string& out)
{
	out.clear();
	const std::wstring cmd = L"\"\"" + tool_path() + L"\" " + args + L"\"";
	FILE* p = _wpopen(cmd.c_str(), L"rt");
	if (!p) return -1;
	char buf[1024];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), p)) > 0) out.append(buf, n);
	return _pclose(p);
}

// ---------------------------------------------------------------------------------------------
// policy make
// ---------------------------------------------------------------------------------------------

static void test_make()
{
	const std::wstring dir = g_root + L"\\make";
	const SGame g = make_game(dir);
	const std::wstring out = dir + L"\\files_test.txt";
	std::string log, got;
	check(make(g.game, g.gamedata, out, log) == 0, "policy make on the synthetic game: " + log);
	check(read(out, got), "the list is written");
	const std::string want = expected_list(g);
	check(got == want, "the list is exactly the expected one:\n--- got\n" + got + "--- want\n" + want);
	check(log.find("3 archives, 9 files listed (3 loose, 2 decompressed)") != std::string::npos, "summary: " + log);
	check(log.find("1 archive entries whose CRC differs") != std::string::npos, "the wrong CRC is told: " + log);
	check(got.find("hidden archive") == std::string::npos, "no name of content");
	check(got.find("a.dds") == std::string::npos && got.find("c.dds") == std::string::npos,
		"textures that hide nothing are not listed");
	check(got.find("fsgame") == std::string::npos && got.find("readme") == std::string::npos,
		"files of the game folder are no gamedata");
	check(got.find("config\\ ") == std::string::npos && got.find("\\\n") == std::string::npos, "no folder entry");

	// The verifier reads the list back: every line parses, the archives line is the take's id.
	CPolicyFileList list;
	check(list.Load(out.c_str()), "CPolicyFileList reads the list");
	check(list.BadLines() == 0, "no bad line, got " + num(list.BadLines()));
	check(list.Count() == 9, "nine entries read back, got " + num(list.Count()));
	const SSha256 id = archives_id(g.tables);
	check(memcmp(list.Archives().b, id.b, 32) == 0, "archives line read back");

	// The archives line from the recorder's own reader of the tables (CArchiveTable, as SrmLedger lists them).
	std::vector<Bytes> via_recorder;
	for (const std::wstring& path : g.archive_paths) {
		std::string bytes_;
		read(path, bytes_);
		struct SMem : IArchiveSource
		{
			const std::string* s;
			uint64_t Size() override { return s->size(); }
			bool ReadAt(uint64_t o, void* p, uint32_t n) override
			{
				if (o > s->size() || n > s->size() - o) return false;
				memcpy(p, s->data() + o, n);
				return true;
			}
		} mem;
		mem.s = &bytes_;
		CArchiveTable t;
		check(t.Read(mem), "CArchiveTable reads the synthetic archive");
		via_recorder.push_back(Bytes(t.TableHash().b, t.TableHash().b + 32));
	}
	std::sort(via_recorder.begin(), via_recorder.end());
	Bytes joined;
	for (const Bytes& b : via_recorder) append(joined, b);
	const SSha256 rid = sha(joined);
	check(memcmp(rid.b, id.b, 32) == 0, "the recorder's table hashes give the same archives line");

	// The tool's front writes the same list.
	if (check(exists(tool_path()), "the tool is built (tools\\srm_demo_verify\\build.bat)")) {
		const std::wstring out2 = dir + L"\\files_tool.txt";
		std::string stdout_, got2;
		const int r = run_tool(L"policy make --out \"" + out2 + L"\" --game \"" + g.game + L"\" --gamedata \"" + g.gamedata
			+ L"\"", stdout_);
		check(r == 0, "the tool's policy make exits 0: " + stdout_);
		check(read(out2, got2) && got2 == got, "the tool writes the same list");
		std::string usage;
		check(run_tool(L"policy make --game \"" + g.game + L"\"", usage) == 3, "the tool refuses missing arguments");
		const std::wstring out3 = dir + L"\\files_tool_kept.txt";
		check(run_tool(L"policy make --keep-hidden --game \"" + g.game + L"\" --gamedata \"" + g.gamedata + L"\" --out \"" + out3
			+ L"\"", stdout_) == 0 && read(out3, got2), "the tool takes --keep-hidden: " + stdout_);
		check(got2.size() > got.size() && std::count(got2.begin(), got2.end(), '\n') == 11, "the tool keeps the hidden entry: " + got2);
	}
}

// --keep-hidden: the archive's own entry of every hashed file that a loose file hides stands in front of that file's line,
// once, and not when both hold the same bytes. Textures are never looked up in an archive, so theirs is left out.
static void test_keep_hidden()
{
	const std::wstring dir = g_root + L"\\kept", data = dir + L"\\game\\gamedata";
	const SGame g = make_game(dir);
	const Bytes ogf = text("ogf", 512), mesh = text("another ogf", 400);
	write(data + L"\\config\\crc.ltx", text("crc", 80));		// the bytes of the entry
	write(data + L"\\meshes\\m.ogf", mesh);					// meshes\ is scanned twice
	std::string log, got;
	check(make(g.game, g.gamedata, dir + L"\\files_k.txt", log, true) == 0, "keep hidden: " + log);
	read(dir + L"\\files_k.txt", got);
	const std::string p = kPrefix;
	const auto line = [&](const std::string& name, const Bytes& b) {
		return num(LedgerClass(name.c_str(), name.size(), "", 0, nullptr)) + " " + hex(sha(b).b, 32) + " " + num(b.size()) + " " + name + "\n";
	};
	std::string want = "archives " + hex(archives_id(g.tables).b, 32) + "\n";
	for (const auto& kv : g.listed) {
		if (kv.first == p + "config\\hidden.ltx") want += line(kv.first, g.hidden_config);
		if (kv.first == p + "meshes\\m.ogf") want += line(kv.first, ogf);
		want += line(kv.first, kv.first == p + "meshes\\m.ogf" ? mesh : kv.second.second);
	}
	check(got == want, "the hidden entries are kept:\n--- got\n" + got + "--- want\n" + want);
	check(log.find("11 files listed (5 loose, ") != std::string::npos && log.find("2 hidden archive entries kept") != std::string::npos,
		"summary: " + log);
}

// The archives line sorts the table hashes: the archive with the larger table hash is found first here.
static void test_archives_order()
{
	const std::wstring dir = g_root + L"\\order";
	const std::wstring game = dir + L"\\game";
	make_dirs(game + L"\\gamedata");
	std::vector<SArcEntry> a = { { "config\\a.ltx", text("a", 50) } }, b = { { "config\\b.ltx", text("b", 60) } };
	Bytes ta, tb;
	const Bytes fa = make_archive(a, ta), fb = make_archive(b, tb);
	const bool a_larger = memcmp(sha(ta).b, sha(tb).b, 32) > 0;
	write(game + L"\\gamedata.db0", a_larger ? fa : fb);
	write(game + L"\\gamedata.db1", a_larger ? fb : fa);
	std::string log, got;
	check(make(game, game + L"\\gamedata", dir + L"\\files_o.txt", log) == 0, "order: " + log);
	read(dir + L"\\files_o.txt", got);
	const SSha256 id = archives_id({ ta, tb });
	check(got.compare(0, 9 + 64, "archives " + hex(id.b, 32)) == 0, "the archives line sorts the table hashes: " + got);
}

// The order of the shipped fsgame.ltx (SrmPolicyMake.cpp head): the game folder's archives, the gamedata flat, the
// alias folders recursively (meshes\ twice), levels\ once more flat. Loose files below no alias folder are listed
// beside the archive entry of their name; an archive there counts for the archives line only.
static void test_engine_order()
{
	const std::wstring dir = g_root + L"\\engine_order";
	const std::wstring game = dir + L"\\game", data = game + L"\\gamedata";
	make_dirs(data + L"\\config");
	make_dirs(data + L"\\foo");
	make_dirs(data + L"\\meshes\\a");
	make_dirs(data + L"\\levels\\l");
	make_dirs(data + L"\\sub");
	const Bytes system = text("system", 90), bar_entry = text("bar entry", 90), bar_loose = text("bar loose", 91);
	const Bytes x_entry = text("x entry", 200), x_loose = text("x loose", 201);
	const Bytes m_entry = text("mesh entry", 70), m_loose = text("mesh loose", 71);
	const Bytes l_entry = text("level entry", 60), l_loose = text("level loose", 61), y = text("y", 30);
	std::vector<Bytes> tables(5);
	write(game + L"\\gamedata.db0", make_archive({ { "config\\system.ltx", system }, { "foo\\bar.ltx", bar_entry } },
		tables[0]));
	// gamedata\config.db0 is registered by the flat scan, before the alias folder config\: the loose file wins.
	write(data + L"\\config.db0", make_archive({ { "x.ltx", x_entry } }, tables[1]));
	write(data + L"\\config\\x.ltx", x_loose);
	// foo\ is no alias folder: its loose file is never registered, the game's file system gives the entry.
	write(data + L"\\foo\\bar.ltx", bar_loose);
	// meshes\a.db0 sorts after the folder a\, but meshes\ is scanned twice: the loose file registers last.
	write(data + L"\\meshes\\a.db0", make_archive({ { "b.ltx", m_entry } }, tables[2]));
	write(data + L"\\meshes\\a\\b.ltx", m_loose);
	// levels\ once recursively, once flat: the archive after its folder wins.
	write(data + L"\\levels\\l.db0", make_archive({ { "x.ltx", l_entry } }, tables[3]));
	write(data + L"\\levels\\l\\x.ltx", l_loose);
	// An archive below no alias folder: never registered.
	write(data + L"\\sub\\patch.db0", make_archive({ { "y.ltx", y } }, tables[4]));

	std::string log, got;
	const std::wstring out = dir + L"\\files_e.txt";
	check(make(game, data, out, log) == 0, "engine order: " + log);
	read(out, got);
	const std::string p = kPrefix;
	const std::vector<std::pair<std::string, Bytes>> want_files = {
		{ p + "config\\system.ltx", system },
		{ p + "config\\x.ltx", x_loose },
		{ p + "foo\\bar.ltx", bar_entry },
		{ p + "foo\\bar.ltx", bar_loose },
		{ p + "levels\\l\\x.ltx", l_entry },
		{ p + "meshes\\a\\b.ltx", m_loose },
	};
	std::string want = "archives " + hex(archives_id(tables).b, 32) + "\n";
	for (const auto& f : want_files) {
		const uint8_t cls = LedgerClass(f.first.c_str(), f.first.size(), "", 0, nullptr);
		want += num(cls) + " " + hex(sha(f.second).b, 32) + " " + num(f.second.size()) + " " + f.first + "\n";
	}
	check(got == want, "the list follows the shipped fsgame.ltx:\n--- got\n" + got + "--- want\n" + want);
	check(log.find("5 archives, 6 files listed (3 loose, 0 decompressed)") != std::string::npos, "summary: " + log);
}

// Archives that do not hold together, and other things the generator refuses: no list is written.
static void test_hostile()
{
	const auto archive_with = [](const std::wstring& game, const std::function<void(Bytes&)>& damage) {
		std::vector<SArcEntry> e = { { "config\\system.ltx", text("system", 100) }, { "scripts\\a.script", text("a", 300), true } };
		Bytes t;
		Bytes f = make_archive(e, t);
		damage(f);
		write(game + L"\\gamedata.db0", f);
	};
	const std::vector<std::pair<std::string, std::function<void(const std::wstring&)>>> cases = {
		{ "an entry past the end of the archive", [&](const std::wstring& game) {
			archive_with(game, [](Bytes& f) { set32(&f[f.size() - 4], 0x7fffff00u); });	// ptr of the last entry
		} },
		{ "a table chunk past the end", [&](const std::wstring& game) {
			archive_with(game, [](Bytes& f) { f.resize(f.size() - 3); });
		} },
		{ "an archive without a table", [&](const std::wstring& game) { write(game + L"\\gamedata.db5", text("junk", 40)); } },
		{ "an LZO entry that does not decode", [&](const std::wstring& game) {
			// The compressed entry is the second; its stored bytes lie behind the first's 100 bytes.
			archive_with(game, [](Bytes& f) { for (size_t i = 8 + 100; i < 8 + 100 + 20; ++i) f[i] = 0xff; });
		} },
		{ "a name with a control character", [&](const std::wstring& game) {
			std::vector<SArcEntry> e = { { "config\\a\x01.ltx", text("x", 10) } };
			Bytes t;
			write(game + L"\\gamedata.db0", make_archive(e, t));
		} },
		{ "a cut table entry", [&](const std::wstring& game) {
			archive_with(game, [](Bytes& f) {
				// The table's length field one byte short: the last entry is cut.
				const size_t chunk = f.size() - (2 + 16 + 17) - (2 + 16 + 16) - 8;
				uint32_t n = f[chunk + 4] | f[chunk + 5] << 8;
				set32(&f[chunk + 4], n - 1);
				f.resize(f.size() - 1);
			});
		} },
		{ "no archive at all", [&](const std::wstring&) {} },
	};
	int k = 0;
	for (const auto& c : cases) {
		const std::wstring dir = g_root + L"\\hostile" + std::to_wstring(k++);
		const std::wstring game = dir + L"\\game";
		make_dirs(game + L"\\gamedata");
		c.second(game);
		std::string log;
		const std::wstring out = dir + L"\\files_x.txt";
		check(make(game, game + L"\\gamedata", out, log) == 1, c.first + ": refused, log " + log);
		check(!exists(out), c.first + ": no list written");
		check(!log.empty(), c.first + ": the reason is told");
	}
	std::string log;
	check(make(g_root + L"\\nothing_here", g_root, g_root + L"\\files_y.txt", log) == 1, "a missing game folder");
}

// ---------------------------------------------------------------------------------------------
// X10 against the generated list
// ---------------------------------------------------------------------------------------------

static void test_x10()
{
	const std::wstring dir = g_root + L"\\x10";
	const SGame g = make_game(dir);
	const std::wstring policy = dir + L"\\policy";
	make_dirs(policy);
	std::string log;
	check(make(g.game, g.gamedata, policy + L"\\files_synthetic.txt", log) == 0, "list for X10: " + log);

	// What the game opens: every listed file with the bytes it got, plus a texture that hides nothing.
	const auto take_with = [&](const std::function<void(STake&)>& change) {
		STake a;
		a.begin();
		for (size_t i = 0; i < g.tables.size(); ++i) a.archive(uint32_t(i), "archive" + num(i), sha(g.tables[i]));
		for (const auto& kv : g.listed) {
			const bool loose = kv.first.find("hidden.ltx") != std::string::npos || kv.first.find("b.dds") != std::string::npos
				|| kv.first.find("new.script") != std::string::npos;
			const bool hides = loose && kv.first.find("new.script") == std::string::npos;
			if (g.loose_hiding_unhashed.count(kv.first)) continue;	// below, by name and size
			a.open(kv.first, kv.second.second, hides ? OPF_HIDES_ARCHIVE : 0);
		}
		a.open(std::string(kPrefix) + "textures\\b.dds", Bytes(12, 9), OPF_HIDES_ARCHIVE);
		a.open(std::string(kPrefix) + "textures\\c.dds", Bytes(50, 3), 0);
		a.open(std::string(kPrefix) + "textures\\a.dds", Bytes(100, 7), 0);
		change(a);
		a.t = kSecond;
		a.seal();
		a.finish();
		return a.file();
	};
	const auto verify = [&](const std::wstring& name, const Bytes& file) {
		const std::wstring path = dir + L"\\" + name;
		write(path, file);
		SOut out;
		SVerifyOptions o = { policy.c_str(), 0, 0, 0 };
		check(VerifyFile(path.c_str(), o, out) == 0, "verified to the end");
		return out;
	};
	{
		const SOut r = verify(L"pass.srdm", take_with([](STake&) {}));
		check(r.has("X10", VR_PASS, "8 hashed files and 1 loose files over archive entries are in the file list files_synthetic "),
			"X10 passes against the generated list: " + r.all("X10"));
		check(r.count("X10", VR_FINDING) == 0 && r.count("X10", VR_UNKNOWN) == 0, "X10 no finding: " + r.all("X10"));
	}
	{
		const SOut r = verify(L"changed.srdm", take_with([&](STake& a) {
			a.open(std::string(kPrefix) + "scripts\\new.script", text("new, changed", 77), 0);
			a.open(std::string(kPrefix) + "config\\hidden.ltx", g.hidden_config, 0);	// the entry the loose file hides
			a.open(std::string(kPrefix) + "textures\\b.dds", Bytes(13, 9), OPF_HIDES_ARCHIVE);
		}));
		check(r.has("X10", VR_FINDING, "unknown file $fs_root$\\gamedata\\scripts\\new.script"), "X10 changed script: "
			+ r.all("X10"));
		check(r.has("X10", VR_FINDING, "unknown file $fs_root$\\gamedata\\config\\hidden.ltx"),
			"X10 the hidden archive entry is not in the list: " + r.all("X10"));
		check(r.has("X10", VR_FINDING, "over an archive entry: $fs_root$\\gamedata\\textures\\b.dds"),
			"X10 a hiding texture of another size: " + r.all("X10"));
		check(r.count("X10", VR_PASS) == 0, "X10 no pass with findings");
	}
	{
		// A take of another game: its archives line matches no list.
		const SOut r = verify(L"other.srdm", take_with([](STake& a) { a.archive(9, "other", sha(bytes("other"))); }));
		check(r.has("X10", VR_UNKNOWN, "no file list for this game"), "X10 another game: " + r.all("X10"));
	}
}

// ---------------------------------------------------------------------------------------------
// The info text
// ---------------------------------------------------------------------------------------------

static std::vector<std::string> info_lines(const std::wstring& path, int& result)
{
	SOut out;
	result = InfoFile(path.c_str(), out);
	std::vector<std::string> lines;
	for (const SVerifyLine& l : out.lines) {
		check(l.rule[0] == 0 && l.result == VR_LISTED && l.t_us == 0, "info line: no rule, listed, no time");
		check(strlen(l.text) < sizeof(l.text), "info line fits");
		lines.push_back(l.text);
	}
	check(out.reports == 0, "InfoFile does not call Report");
	return lines;
}

static void test_info()
{
	const std::wstring dir = g_root + L"\\info";
	make_dirs(dir);
	// A settings tag with a value of 255 bytes: its line is longer than one SVerifyLine and goes on in the next.
	SHeadExtra x;
	x.full = true;
	x.settings = "fov=67.5\nlong=" + std::string(255, 'v') + "\n";
	STake a;
	a.begin(x);
	a.t = kSecond;
	a.seal();
	a.finish();
	const Bytes file = a.file();
	const std::wstring path = dir + L"\\take.srdm";
	write(path, file);

	int result = -1;
	const std::vector<std::string> got = info_lines(path, result);
	check(result == 0, "info of a take: 0");
	uint8_t ab[16], cd[32];
	memset(ab, 0xab, 16);
	memset(cd, 0xcd, 32);
	const size_t kKeyLine = 24;		// the take's first public key, which the take does not keep: checked by its form
	const std::vector<std::string> expect = {
		"take id     " + hex(a.p.take_id, 16),
		"process id  " + hex(a.p.process_id, 16),
		"ordinal     3",
		"file bytes  " + num(file.size()),
		"schema (tag 1)", "  schema=1",
		"build (tag 2)", "  branch=test", "  commit=unknown", "  config=Release", "  flavour=00000000",
		"start (tag 9)", "  reason=menu",
		"machine (tag 10)", "  os_build=19045", "  wine=0", "  cpu=test?cpu",
		"video (tag 11)", "  renderer=r2",
		"settings (tag 12)", "  fov=67.5",
		"  long=" + std::string(189 - 5, 'v'),
		"  " + std::string(255 - (189 - 5), 'v'),
		"public key 0 (tag 3)", "",
		"take before (tag 5)", "  take id " + hex(ab, 16), "  chain head " + hex(cd, 32),
		"clocks (tag 6)",
		"  qpc=1000000 qpc_frequency=10000000 utc_filetime=133000000000000000 bias_min=-60",
		"  tuple 100 101 102 103 104 105 106 107",
		"challenge (tag 7)", "  type=1 text=word?of the day",
		"timer at the start (tag 13), take_has_run=1",
		"  state=2 start_reason=1 rta_ticks=1234567 igt_ticks=1234000 map_ticks=5",
		"  zero_qpc=999 split_index=-1 split_count=4 stutter_ms=250",
		"privacy summary accepted (tag 14)", "  version 1",
		"release signature (tag 15)", "  present",
		"encrypted part: none",
	};
	check(got.size() == expect.size(), "info: " + num(expect.size()) + " lines, got " + num(got.size()));
	for (size_t i = 0; i < got.size() && i < expect.size(); ++i) {
		if (i == kKeyLine)
			check(got[i].size() == 2 + 128 && got[i].compare(0, 2, "  ") == 0
				&& got[i].find_first_not_of("0123456789abcdef", 2) == std::string::npos, "info: the public key line: " + got[i]);
		else
			check(got[i] == expect[i], "info line " + num(i) + ": want '" + expect[i] + "', got '" + got[i] + "'");
	}

	// The tool prints exactly these lines.
	if (check(exists(tool_path()), "the tool is built (tools\\srm_demo_verify\\build.bat)")) {
		std::string stdout_;
		const int code = run_tool(L"info \"" + path + L"\"", stdout_);
		std::string joined;
		for (const std::string& s : got) joined += s + "\n";
		check(code == 0, "the tool's info exits 0");
		check(stdout_ == joined, "the tool prints the same info text:\n--- tool\n" + stdout_ + "--- library\n" + joined);
		// "codes": one line per seal, with the code that the game draws for this chain head.
		std::string codes;
		for (size_t i = 0; i < a.heads.size(); ++i) {
			char chain_code[kChainCodeLength + 1];
			ChainCode(a.heads[i], chain_code);
			codes += "00:00:0" + num(i + 1) + ".0  " + chain_code + "  seal " + num(i) + "\n";
		}
		check(!a.heads.empty() && run_tool(L"codes \"" + path + L"\"", stdout_) == 0 && stdout_ == codes,
			"the tool's codes:\n--- tool\n" + stdout_ + "--- chain\n" + codes);
		const std::wstring junk = dir + L"\\junk.srdm";
		write(junk, bytes("not a demo at all"));
		check(run_tool(L"info \"" + junk + L"\"", stdout_) == 1 && stdout_ == "not a demo, or cannot be read\n",
			"the tool on a file that is no demo: " + stdout_);
	}

	// A running take: the recorder holds it open for writing and shares reading only.
	{
		const HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, 0, OPEN_EXISTING, 0, 0);
		check(h != INVALID_HANDLE_VALUE, "the take is held open for writing");
		int r2 = -1;
		const std::vector<std::string> held = info_lines(path, r2);
		check(r2 == 0 && held == got, "info of a take held open for writing");
		CloseHandle(h);
	}
	// Not a demo, missing, and a prologue without a HEAD.
	{
		const std::wstring junk = dir + L"\\junk.srdm";
		write(junk, bytes("not a demo at all"));
		int r2 = -1;
		std::vector<std::string> l = info_lines(junk, r2);
		check(r2 == 1 && l.size() == 1 && l[0] == "not a demo, or cannot be read", "info of junk");
		l = info_lines(dir + L"\\missing.srdm", r2);
		check(r2 == 1 && l.size() == 1 && l[0] == "not a demo, or cannot be read", "info of a missing file");
		const std::wstring cut = dir + L"\\cut.srdm";
		write(cut, Bytes(file.begin(), file.begin() + 64 + 20));
		l = info_lines(cut, r2);
		check(r2 == 1 && l.size() == 5 && l[0] == expect[0] && l[4] == "no readable HEAD",
			"info of a prologue without a HEAD: " + (l.empty() ? std::string() : l.back()));
	}
	// The encrypted part: two blocks. The first one begins with OPEN, each has a TWIN in the middle. Then a status, and a first record
	// that is no OPEN.
	{
		const auto with = [&](uint8_t kind, uint8_t status, uint8_t key = 0xDC) {
			STake b;
			b.begin();
			for (int i = 0; i < 2; ++i) {
				b.t += kSecond;
				Bytes raw(1000);
				CRecordWriter w;
				w.Begin(raw.data(), raw.size(), b.t);
				uint8_t body[1000];
				const uint8_t head[] = { 1, status, key, 0xE5, 0x46, 0x8A, 0x9B, 0x85, 0x4D, 0x08 };
				memset(body, 0x55, sizeof(body));
				memcpy(body, head, sizeof(head));
				if (!i) w.Put(b.t + 200, kind, body, kSealedOpenSize);
				SSealedTwin twin = SSealedTwin();
				twin.bundle = uint32_t(6 + i);
				memset(twin.a, 0xA0 + i, sizeof(twin.a));
				memset(twin.b, 0xB0 + i, sizeof(twin.b));
				w.Put(b.t + 200, SEALED_TWIN, body, Encode(twin, body, sizeof(body)));
				memset(body, SEALED_TWIN, sizeof(body));
				w.Put(b.t + 200, SEALED_PART, body, raw.size() - w.Size() - 4);
				check(w.Size() == raw.size(), "a block of 1000 bytes: " + num(w.Size()));
				SBlockHeader h = {};
				h.type = BT_SEALED;
				h.version = 1;
				h.seq = b.seq();
				h.t_us = b.t;
				h.records = 1;
				h.raw = h.stored = uint32_t(raw.size());
				Bytes block(40);
				EncodeBlockHeader(h, &block[0]);
				block.insert(block.end(), raw.begin(), raw.end());
				b.put(block);
				b.seal();
			}
			b.finish();
			const std::wstring name = dir + L"\\sealed.srdm";
			write(name, b.file());
			int r2 = -1;
			const std::vector<std::string> l = info_lines(name, r2);
			check(r2 == 0, "info of a take with an encrypted part");
			std::vector<std::string> tail;
			for (size_t i = 0; i < l.size(); ++i)
				if (!tail.empty() || l[i].compare(0, 14, "encrypted part") == 0) tail.push_back(l[i]);
			return tail;
		};
		std::vector<std::string> l = with(1, 0);
		const uint8_t a7 = 0xA1, b7 = 0xB1;
		std::string a_hex, b_hex;
		for (int i = 0; i < 32; ++i) { a_hex += hex(&a7, 1); b_hex += hex(&b7, 1); }
		const std::vector<std::string> want = { "encrypted part: 2000 bytes", "  readable by the holder of the key only", "  key id dce5468a9b854d08",
			"  its last bundle is number 7, with the hashes", "  A " + a_hex, "  B " + b_hex };
		check(l.size() == want.size() + kNoticeFacts, "info: the lines of the encrypted part: " + num(l.size()));
		for (size_t i = 0; i < want.size() && i < l.size(); ++i) check(l[i] == want[i], "info: want '" + want[i] + "', got '" + l[i] + "'");
		for (uint32_t i = 0; i < kNoticeFacts && i + want.size() < l.size(); ++i) check(l[i + want.size()] == std::string("  ") + NoticeLine(i, true), "info: what the part holds, sealed for the development key");
		l = with(1, 0, 0xDD);
		check(l.size() == want.size() + kNoticeFacts && l[want.size()] == std::string("  ") + NoticeLine(0, false), "info: a part for another key");
		l = with(1, 3);
		check(l.size() > 1 && l[1] == "  empty: it could not be made (step 3)", "info: a status");
		l = with(2, 0);
		check(l.size() > 1 && l[1] == "  its first record cannot be read", "info: no OPEN");
	}
	// A file of block headers without payload: the game reads this on its main thread, so the walk has an end.
	{
		SBlockHeader h = {};
		h.type = BT_SEALED;
		h.version = 1;
		Bytes empty(40);
		EncodeBlockHeader(h, &empty[0]);
		h.stored = h.raw = 100;
		Bytes full(140);
		EncodeBlockHeader(h, &full[0]);
		const auto walk = [&](size_t headers) {
			Bytes many(file.begin(), file.begin() + 64);
			many.insert(many.end(), a.blocks[0].begin(), a.blocks[0].end());
			many.insert(many.end(), full.begin(), full.end());
			many.reserve(many.size() + headers * empty.size() + full.size());
			for (size_t i = 0; i < headers; ++i) many.insert(many.end(), empty.begin(), empty.end());
			many.insert(many.end(), full.begin(), full.end());
			const std::wstring name = dir + L"\\many.srdm";
			write(name, many);
			int r2 = -1;
			const ULONGLONG start = GetTickCount64();
			const std::vector<std::string> l = info_lines(name, r2);
			const ULONGLONG ms = GetTickCount64() - start;
			printf("info over %u empty blocks: %u ms\n", unsigned(headers), unsigned(ms));
			check(r2 == 0 && ms < 2000, "info of many empty blocks comes at once");
			std::string all;
			for (const std::string& s : l) all += s + "\n";
			return all;
		};
		std::string all = walk(399000);
		check(all.find("encrypted part: 200 bytes\n") != std::string::npos, "info: both ends of a long file are counted");
		all = walk(5000000);
		check(all.find("encrypted part: at least 100 bytes (too many blocks, the rest was not read)\n") != std::string::npos, "info: the walk ends");
	}
	// A HEAD with only the tags every take has.
	{
		STake b;
		b.begin();
		b.t = kSecond;
		b.seal();
		b.finish();
		const std::wstring plain = dir + L"\\plain.srdm";
		write(plain, b.file());
		int r2 = -1;
		const std::vector<std::string> l = info_lines(plain, r2);
		check(r2 == 0, "info of a plain take");
		const std::string all = [&] { std::string s; for (const std::string& x : l) s += x + "\n"; return s; }();
		check(all.find("challenge") == std::string::npos && all.find("timer") == std::string::npos
			&& all.find("release signature") == std::string::npos, "info prints only the tags there are:\n" + all);
		check(all.find("take before (tag 5)\n  take id " + std::string(32, '0')) != std::string::npos,
			"info: an empty take before is printed as zeros");
	}
}

int wmain()
{
#ifdef SRM_TEST_X87_24
	unsigned int cw = 0;
	_controlfp_s(&cw, _PC_24, _MCW_PC);
#endif
	wchar_t tmp[MAX_PATH];
	GetTempPathW(MAX_PATH, tmp);
	g_root = std::wstring(tmp) + L"srm_policy_make_test_" + std::to_wstring(GetCurrentProcessId());
	CreateDirectoryW(g_root.c_str(), 0);

	test_make();
	test_keep_hidden();
	test_archives_order();
	test_engine_order();
	test_hostile();
	test_x10();
	test_info();

	if (!GetEnvironmentVariableW(L"SRM_KEEP", 0, 0)) remove_tree(g_root);
	printf("%d checks, %d failed\n", g_checks, g_failed);
	printf(g_failed ? "FAILED\n" : "all ok\n");
	return g_failed ? 1 : 0;
}
