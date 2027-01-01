// Standalone unit test of srm_demo/rec/SrmFileScan (not part of any vcxproj). From Git Bash at the root of the repository, after
// a build of xrCore (its compressor is used), plain and with the arithmetic of the game:
//
//   D=../srm_demo; F="$D/rec/SrmFileScan.cpp $D/rec/SrmSystem.cpp $D/rec/SrmLedgerClass.cpp $D/rec/SrmArchive.cpp $D/rec/SrmRing.cpp $D/rec/SrmWriter.cpp"
//   F="$F $D/rec/SrmSanitise.cpp $D/rec/SrmTakeFiles.cpp $D/rec/SrmTakeMachine.cpp $D/format/SrmSealedFiles.cpp $D/format/SrmSealed.cpp"
//   F="$F $D/format/SrmContainer.cpp $D/format/SrmCodec.cpp $D/format/SrmRecords.cpp $D/format/SrmIndex.cpp $D/format/SrmDeflate.cpp"
//   F="$F $D/crypto/SrmSha256.cpp $D/crypto/SrmCryptoCng.cpp $D/crypto/SrmSeal.cpp ../../libraries/Release/srm_zlib.lib ../../libraries/Release/xrCore.lib"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_file_scan_test /O2 /MD $F"
//   PATH="$PWD/binaries/Release:<game>/bin:$PATH" intermediate/srm_tests_bin/srm_file_scan_test/srm_file_scan_test.exe
//   ... and the same with /arch:SSE /fp:fast /DSRM_TEST_X87_24
//
// Archives and loose files are made in a folder of the user's temp folder. The scan gets handles that were opened as the engine
// opens them. The digests are compared with hashes that the test makes of its own data.
#include "srm_demo/rec/SrmFileScan.h"
#include "srm_demo/rec/SrmSystem.h"
#include "srm_demo/format/SrmSealedFiles.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winioctl.h>
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <atomic>
#include <map>
#include <set>
#include <string>
#include <thread>
#include <vector>

__declspec(dllimport) unsigned rtc_compress(void* dst, unsigned dst_len, const void* src, unsigned src_len);
__declspec(dllimport) bool rtc_decompress_safe(void* dst, unsigned dst_len, const void* src, unsigned src_len);

using namespace srmd;
typedef std::vector<uint8_t> Bytes;

static int g_fail = 0, g_checks = 0;
static bool check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok && ++g_fail < 60) printf("FAIL: %s\n", what.c_str());
	return ok;
}
static void eq(uint64_t got, uint64_t want, const std::string& what)
{
	check(got == want, what + ": " + std::to_string(got) + ", expected " + std::to_string(want));
}
static uint32_t g_seed = 777;
static uint32_t rnd() { g_seed = g_seed * 1664525u + 1013904223u; return g_seed >> 8; }
static Bytes noise(size_t n) { Bytes b(n); for (uint8_t& c : b) c = uint8_t(rnd()); return b; }
static Bytes text(size_t n) { Bytes b(n); for (size_t i = 0; i < n; ++i) b[i] = uint8_t("some words that come again; "[i % 28]); return b; }
static SSha256 hash_of(const Bytes& b) { return Sha256(b.data(), b.size()); }

static bool unpack(const void* in, uint32_t n, void* out, uint32_t out_n) { return rtc_decompress_safe(out, out_n, in, n); }

// ---------------------------------------------------------------------------------------------
// The folder of the test
// ---------------------------------------------------------------------------------------------

static std::string g_root;
static std::string path(const std::string& name) { return g_root + name; }
static void save(const std::string& name, const Bytes& b)
{
	FILE* f = nullptr;		// a scan that looks at the file refuses it for a moment
	for (int i = 0; i < 100 && fopen_s(&f, path(name).c_str(), "wb"); ++i) Sleep(1);
	if (!check(f != nullptr, "write " + name)) return;
	if (!b.empty()) fwrite(b.data(), 1, b.size(), f);
	fclose(f);
}
static Bytes bytes(const std::string& s) { return Bytes(s.begin(), s.end()); }

struct SMake
{
	Bytes data, table;
	uint32_t rows = 0;
	std::vector<SArchiveExtent> extents;
	std::vector<Bytes> stored, real;

	SMake() : data(8) {}		// the head of chunk 0
	void row(const std::string& name, uint32_t ptr, uint32_t size, uint32_t size_real)
	{
		const uint32_t n = 16 + (uint32_t)name.size(), head[3] = { size_real, size, 0 };
		table.push_back(uint8_t(n));
		table.push_back(uint8_t(n >> 8));
		table.insert(table.end(), (const uint8_t*)head, (const uint8_t*)head + 12);
		table.insert(table.end(), name.begin(), name.end());
		table.insert(table.end(), (const uint8_t*)&ptr, (const uint8_t*)&ptr + 4);
		++rows;
	}
	uint32_t put(const Bytes& b) { const uint32_t at = (uint32_t)data.size(); data.insert(data.end(), b.begin(), b.end()); return at; }
	void known(uint32_t ptr, const Bytes& s, const Bytes& r)
	{
		const SArchiveExtent e = { ptr, (uint32_t)s.size(), (uint32_t)r.size() };
		extents.push_back(e);
		stored.push_back(s);
		real.push_back(r);
	}
	void file(const std::string& name, const Bytes& b)
	{
		const uint32_t at = put(b);
		row(name, at, (uint32_t)b.size(), (uint32_t)b.size());
		known(at, b, b);
	}
	Bytes packed(const Bytes& b)
	{
		Bytes z(b.size() + b.size() / 16 + 64);
		z.resize(rtc_compress(z.data(), (unsigned)z.size(), b.data(), (unsigned)b.size()));
		return z;
	}
	void compressed(const std::string& name, const Bytes& b)
	{
		const Bytes z = packed(b);
		const uint32_t at = put(z);
		row(name, at, (uint32_t)z.size(), (uint32_t)b.size());
		known(at, z, b);
	}
	Bytes finish(uint32_t more = 0)		// more: what the size of the table chunk says beyond its bytes
	{
		Bytes all = data;
		const uint32_t n0 = (uint32_t)data.size() - 8, zero = 0, one = 1, n1 = (uint32_t)table.size() + more;
		memcpy(&all[0], &zero, 4);
		memcpy(&all[4], &n0, 4);
		all.insert(all.end(), (const uint8_t*)&one, (const uint8_t*)&one + 4);
		all.insert(all.end(), (const uint8_t*)&n1, (const uint8_t*)&n1 + 4);
		all.insert(all.end(), table.begin(), table.end());
		return all;
	}
};

static HANDLE open_as_engine(const std::string& name, bool write_shared = false)
{
	return CreateFileA(path(name).c_str(), GENERIC_READ, FILE_SHARE_READ | (write_shared ? FILE_SHARE_WRITE : 0), nullptr, OPEN_EXISTING, 0, nullptr);
}
static uint64_t now() { FILETIME f; GetSystemTimeAsFileTime(&f); return (uint64_t)f.dwHighDateTime << 32 | f.dwLowDateTime; }
static uint64_t size_of(HANDLE h) { LARGE_INTEGER n; return GetFileSizeEx(h, &n) ? (uint64_t)n.QuadPart : 0; }

// ---------------------------------------------------------------------------------------------
// One take
// ---------------------------------------------------------------------------------------------

struct SOut : IScanOut
{
	std::vector<std::pair<uint16_t, Bytes>> items;
	std::vector<int> classes;			// of the same number
	std::vector<uint32_t> asked;
	size_t room = ~(size_t)0;
	bool only_scan = false;				// no room for anything else
	uint64_t probe = 0;

	uint32_t refused = 0;				// calls of Item, not of Room
	std::map<uint16_t, uint32_t> refused_of;

	uint32_t Waiting() override { return 77; }
	bool Room(uint16_t, size_t n, ESealedClass) override { return n <= room; }
	bool Item(uint16_t type, const void* p, size_t n, ESealedClass cls) override
	{
		if (n > room || (only_scan && type != SI_SCAN)) { ++refused; ++refused_of[type]; return false; }
		if (room != ~(size_t)0) room -= n;
		items.push_back({ type, Bytes((const uint8_t*)p, (const uint8_t*)p + n) });
		classes.push_back(cls);
		return true;
	}
	bool ProbeValue(uint32_t number, uint64_t& value) override { asked.push_back(number); value = probe; return true; }
	size_t count(uint16_t type) const { size_t n = 0; for (const auto& i : items) n += i.first == type; return n; }
	SSealedScan scan() const
	{
		SSealedScan v = SSealedScan();
		for (const auto& i : items) if (i.first == SI_SCAN) check(Decode(i.second.data(), i.second.size(), v), "a SCAN item");
		return v;
	}
	SSealedArchive archive(uint32_t index) const
	{
		SSealedArchive v = SSealedArchive(), found = SSealedArchive();
		found.status = 99;
		for (const auto& i : items) if (i.first == SI_ARCHIVE && check(Decode(i.second.data(), i.second.size(), v), "an ARCHIVE item") && v.archive == index) found = v;
		return found;
	}
	// status and digest of every extent of an archive; the runs must follow each other
	void extents(uint32_t index, std::vector<uint8_t>& status, Bytes& digests) const
	{
		for (const auto& i : items)
		{
			SSealedExtents v = SSealedExtents();
			if (i.first != SI_EXTENTS || !check(Decode(i.second.data(), i.second.size(), v), "an EXTENTS item") || v.archive != index) continue;
			eq(v.first, status.size(), "EXTENTS follow each other");
			status.resize(status.size() + v.count);
			for (uint32_t k = 0; k < v.bad_count; ++k) status[v.first + v.Bad(k).at] = v.Bad(k).status;
			digests.insert(digests.end(), v.digests, v.digests + 8 * (size_t)v.count);
		}
	}
	std::map<std::string, std::pair<SSealedLoose, std::string>> loose() const
	{
		std::map<std::string, std::pair<SSealedLoose, std::string>> all;
		for (const auto& i : items)
		{
			SSealedLoose v = SSealedLoose();
			SSealedLooseText t = SSealedLooseText();
			if (i.first == SI_LOOSE && check(Decode(i.second.data(), i.second.size(), v), "a LOOSE item"))
				all[std::string(v.name, v.name_n)] = { v, "" };
			if (i.first == kSealedItemLooseText && check(Decode(i.second.data(), i.second.size(), t), "a LOOSETEXT item"))
			{
				auto at = all.find(std::string(t.name, t.name_n));
				if (check(at != all.end() && (at->second.first.flags & LOF_TEXT), "a text belongs to the LOOSE before it")) at->second.second.assign(t.text, t.text_n);
			}
		}
		return all;
	}
	// Every MOUNT with its parts behind each other, by its number.
	std::map<uint32_t, std::string> all_mounts() const
	{
		std::map<uint32_t, std::map<uint32_t, std::string>> parts;
		for (const auto& i : items)
		{
			SMountLine v = SMountLine();
			CMountReader r((const char*)i.second.data(), i.second.size());
			if (i.first == SI_MOUNT && check(r.Next(v) && v.kind == ML_HEAD, "the first line of a part"))
				check(parts[v.head.mount].insert({ v.head.part, std::string(i.second.begin(), i.second.end()) }).second, "a part comes once");
		}
		std::map<uint32_t, std::string> all;
		for (const auto& m : parts) for (const auto& p : m.second) all[m.first] += p.second;
		return all;
	}
	size_t mounts() const { return all_mounts().size(); }
	std::string mount(size_t which = 0) const
	{
		for (const auto& m : all_mounts()) if (!which--) return m.second;
		return "";
	}
	// The order that the encoder makes when everything waits until the end: by class, and inside a class that of arrival.
	SOut sorted() const
	{
		SOut to;
		for (int cls = 0; cls < 8; ++cls)
			for (size_t i = 0; i < items.size(); ++i)
			{
				if (classes[i] != cls) continue;
				to.items.push_back(items[i]);
				to.classes.push_back(cls);
			}
		return to;
	}
};

// What belongs to what, by the rules in the head of SrmSealedFiles.h: "line | hash of LOOSE | text".
static std::vector<std::string> belongs(const SOut& out, const std::string& what)
{
	std::map<std::string, std::string> line;
	std::map<std::string, std::vector<size_t>> wait;		// LOOSE with a text that has not come yet
	std::map<uint32_t, uint32_t> extents;
	std::map<uint32_t, std::pair<std::set<uint32_t>, uint32_t>> mounts;	// parts, and the last one
	std::map<std::string, uint64_t> size;
	int others_size = 0;
	std::vector<std::string> all;
	std::map<std::string, int> class_of;
	for (size_t i = 0; i < out.items.size(); ++i)
	{
		const Bytes& b = out.items[i].second;
		const uint16_t type = out.items[i].first;
		if (type == SI_MOUNT)
		{
			CMountReader r((const char*)b.data(), b.size());
			SMountLine v;
			SMountHead head = SMountHead();
			size_t loose = 0, others = 0;
			while (r.Next(v))
			{
				if (v.kind == ML_HEAD) head = v.head;
				else if (v.kind == ML_LOOSE)
				{
					++loose;
					const std::string name(v.loose.name, v.loose.name_n);
					check(class_of.insert({ name, out.classes[i] }).first->second == out.classes[i], what + ": a file stays in its class: " + name);
					if (head.kind != MNT_END) size[std::string(v.loose.name, v.loose.name_n)] = v.loose.disk.size;
					if (head.kind != MNT_END) line[std::string(v.loose.name, v.loose.name_n)] = std::to_string(v.loose.disk.size) + "/" + std::to_string(v.loose.disk.usn) + "/" + std::to_string(v.loose.disk.written);
				}
				else ++others;
			}
			check(!r.Bad() && !(loose && others) && (out.classes[i] == SC_SHORT ? !loose : !others), what + ": loose files have parts of their own");
			mounts[head.mount].first.insert(head.part);
			if (!head.more) mounts[head.mount].second = head.part;
		}
		SSealedExtents e;
		if (type == SI_EXTENTS && Decode(b.data(), b.size(), e))
		{
			check(e.first == extents[e.archive], what + ": EXTENTS in order");
			extents[e.archive] = e.first + e.count;
		}
		SSealedLoose l;
		if (type == SI_LOOSE && Decode(b.data(), b.size(), l))
		{
			const std::string name(l.name, l.name_n);
			check(!class_of.count(name) || class_of[name] == out.classes[i], what + ": LOOSE in the class of its line " + name);
			if (!check(line.count(name) != 0, what + ": a line in front of LOOSE " + name)) continue;
			others_size += l.status == LOS_OK && l.size != size[name];
			if (l.flags & LOF_TEXT) wait[name].push_back(all.size());
			all.push_back(name + " " + line[name] + " | " + std::string((const char*)l.hash.b, 32) + " | ");
		}
		SSealedLooseText t;
		if (type == SI_LOOSETEXT && Decode(b.data(), b.size(), t))
		{
			std::vector<size_t>& of = wait[std::string(t.name, t.name_n)];
			if (!check(!of.empty(), what + ": a LOOSE in front of its text")) continue;
			all[of[0]] += std::string(t.text, t.text_n);
			of.erase(of.begin());
		}
	}
	check(others_size <= 1, what + ": the line in front has the size that was hashed");		// one: the test may write between the look and the read
	for (const auto& w : wait) check(w.second.empty(), what + ": every text that is told comes");
	std::stable_sort(all.begin(), all.end(), [](const std::string& a, const std::string& b) { return a.substr(0, a.find(' ')) < b.substr(0, b.find(' ')); });
	for (const auto& m : mounts) check(m.second.first.size() == m.second.second + 1u && *m.second.first.rbegin() == m.second.second, what + ": the parts of a MOUNT");
	return all;
}
static void rules(const SOut& out, const std::string& what)
{
	check(belongs(out, what) == belongs(out.sorted(), what + ", by class"), what + ": the classes change nothing");
}

static bool wait_done(CFileScan& scan, uint32_t ms)
{
	SSealedScan v;
	for (uint32_t t = 0; t < ms; t += 5)
	{
		scan.Progress(v);
		if (v.state == SCAN_DONE || v.state == SCAN_FAILED) return v.state == SCAN_DONE;
		Sleep(5);
	}
	return false;
}

// The scan's thread runs in the background mode, so on a busy PC its last step may wait for the processor. The time is printed; the limit
// only finds a Stop that hangs.
static DWORD g_longest_stop = 0;
static bool stops(CFileScan& scan)
{
	const DWORD start = GetTickCount();
	const bool good = scan.Stop(10000) && scan.Stop(0);
	const DWORD ms = GetTickCount() - start;
	if (ms > g_longest_stop) g_longest_stop = ms;
	return good && ms < 10000;
}

static volatile bool g_level = false;
static bool level() { return g_level; }

static void folders(CScanInput& in)
{
	in.Folders(g_root.c_str(), g_root.c_str());
	in.Alias("$app_data_root$", 0, "c:\\somewhere\\of\\petrov\\", "c:\\somewhere\\of\\petrov\\");
	in.Alias("$game_config$", 1, "gamedata\\config\\", "gamedata\\");
	in.Alias("$game_data$", 1, "gamedata\\", "");
	SPrivacyNames names = SPrivacyNames();
	strcpy_s(names.user, "petrov");
	in.Names(names);
}

static std::vector<std::string> lines_of(const std::string& t, const char* kind)
{
	std::vector<std::string> all;
	for (size_t at = 0; at < t.size();)
	{
		const size_t end = t.find('\n', at);
		const std::string line = t.substr(at, end - at);
		if (!line.compare(0, strlen(kind), kind)) all.push_back(line);
		at = end + 1;
	}
	return all;
}

static SMountHead head_of(const std::string& mount)
{
	SMountLine v = SMountLine();
	CMountReader r(mount.data(), mount.size());
	r.Next(v);
	return v.head;
}

// ---------------------------------------------------------------------------------------------

static void whole_scan()
{
	SMake a;
	a.row("config\\", 0, 0, 0);
	a.file("config\\system.ltx", bytes("[x]\r\n  #include \"sub\\more.ltx\" ; words\r\n;#include \"no.ltx\"\r\n#include \"config_loose.ltx\"\r\n"));
	a.compressed("config\\packed.ltx", bytes("#include \"from_packed.ltx\"\r\n" + std::string(3000, 'a')));
	a.file("config\\ui\\a.xml", bytes("<w>\r\n#include \"ui\\part.xml\"\r\n #include \"ui\\not.xml\"\r\n</w>"));
	a.compressed("big.dds", text(5 << 20));
	a.file("big.ogg", noise((3 << 20) + 17));
	for (int i = 0; i < 5000; ++i) a.file("small\\" + std::to_string(i), noise(rnd() % 40 + 1));
	const Bytes whole = noise(1000);
	const uint32_t at = a.put(whole);
	a.row("over1", at, 600, 600);
	a.known(at, Bytes(whole.begin(), whole.begin() + 600), Bytes(whole.begin(), whole.begin() + 600));
	a.row("over2", at + 300, 700, 700);
	a.known(at + 300, Bytes(whole.begin() + 300, whole.end()), Bytes(whole.begin() + 300, whole.end()));
	a.row("over1 again", at, 600, 600);
	save("x.db0", a.finish());

	SMake b;		// what is wrong with an archive
	b.row("outside", 0xFFFFFF00u, 100, 100);
	b.row("over the end", 8, 0x7FFFFFFF, 0x7FFFFFFF);
	Bytes z = b.packed(text(100000));
	z[z.size() / 2] ^= 0x55;
	z[z.size() / 2 + 1] ^= 0x55;
	b.row("damaged", b.put(noise(5000)), 5000, 100000);
	b.row("cut", b.put(Bytes(z.begin(), z.begin() + z.size() / 3)), (uint32_t)z.size() / 3, 100000);
	z = b.packed(text(1000));
	b.row("too long", b.put(z), (uint32_t)z.size(), 999);
	b.row("too short", b.put(z), (uint32_t)z.size(), 1001);
	b.row("huge", b.put(z), (uint32_t)z.size(), 0xFFFFFFF0u);
	b.row("nothing stored", 8, 0, 100);
	b.file("good", noise(100));
	save("y.db1", b.finish());

	save("empty.db2", SMake().finish());
	save("no_table.db3", noise(100));
	SMake big;
	Bytes large(kSealedMaxReadable + 5);
	for (size_t i = 0; i < large.size(); i += 4096) large[i] = uint8_t(rnd());
	big.file("large", large);
	save("big.db4", big.finish());

	CreateDirectoryA(path("gamedata").c_str(), nullptr);
	CreateDirectoryA(path("gamedata\\config").c_str(), nullptr);
	const char* const sub[] = { "x", "x\\config", "x\\config\\ui", "x\\config\\sub" };
	for (const char* s : sub) CreateDirectoryA(path(s).c_str(), nullptr);
	const std::string changed = "[a]\r\nowner = petrov\r\nfile = c:\\users\\petrov\\secret\\x.ltx\r\n";
	save("x\\config\\system.ltx", bytes(changed));
	save("x\\config\\new.ltx", bytes("[new]"));
	save("x\\config\\config_loose.ltx", bytes("[included]"));
	save("x\\config\\from_packed.ltx", bytes("[p]"));
	save("x\\config\\no.ltx", bytes("[n]"));
	save("x\\config\\sub\\more.ltx", bytes("[m]"));
	save("x\\config\\ui\\part_16.xml", bytes("<part/>"));
	save("x\\config\\ui\\not.xml", bytes("<part/>"));
	save("x\\take.srdm", noise(500));
	save("x\\empty.dds", Bytes());
	save("x\\config\\packed.ltx", text(kSealedMaxText + 1));
	const Bytes sound = noise((2 << 20) + 5);
	save("x\\big.ogg", sound);

	CScanInput in;
	folders(in);
	in.Alias("$game_levels$", 5, "x\\", "x\\");
	// the configurations of the test lie in x\config
	const char* const names[] = { "x.db0", "y.db1", "empty.db2", "no_table.db3", "big.db4" };
	HANDLE handles[5];
	for (int i = 0; i < 5; ++i)
	{
		handles[i] = open_as_engine(names[i]);
		check(handles[i] != INVALID_HANDLE_VALUE, "open " + std::string(names[i]));
		in.Archive(names[i], handles[i], size_of(handles[i]), i == 2);
	}
	in.Archive("closed.db5", (void*)(size_t)0x7770, 100, false);
	strcpy_s(in.m_config_folder, "x\\config\\");
	const Bytes fsgame = bytes("$game_data$ = true| true| $fs_root$| gamedata\\");
	in.Config(fsgame.data(), fsgame.size());
	const char* const files[] = { "x\\config\\system.ltx", "x\\config\\new.ltx", "x\\config\\config_loose.ltx", "x\\config\\from_packed.ltx", "x\\config\\no.ltx",
		"x\\config\\sub\\more.ltx", "x\\config\\ui\\part_16.xml", "x\\config\\ui\\not.xml", "x\\take.srdm", "x\\empty.dds", "x\\config\\packed.ltx", "x\\big.ogg",
		"x\\gone.dds" };
	for (const char* f : files) in.Loose(f, 5, 1000);
	in.Loose("x\\config\\", 0, 0);
	in.Loose("bin\\a.exe", 5, 0);
	in.Loose("c:\\somewhere\\of\\petrov\\user.ltx", 5, 0);
	eq(in.m_loose_files, 13, "loose files below content folders");
	eq(in.m_other, 2, "other loose files");
	check(in.m_ok, "the input");

	CFileScan scan;
	SOut before;
	scan.Give(SA_TAKE_START, 0, before);
	scan.Give(SA_BEAT, 5000000, before);
	check(before.items.size() == 1 && before.scan().state == SCAN_NOT_BEGUN && before.asked.empty(), "before the start");
	check(scan.Start(&in, unpack, level) && !scan.Start(&in, unpack, level), "Start");
	scan.Go();
	SOut out;
	scan.Give(SA_TAKE_START, 0, out);
	check(!out.count(SI_SCAN), "the SCAN of a take comes with its beats");
	check(wait_done(scan, 60000), "the scan ends");
	scan.Give(SA_BEAT, 5000000, out);

	const SSealedScan s = out.scan();
	check(s.state == SCAN_DONE && !s.slowed && s.archives == 6 && s.archives_done == 6 && s.loose == 13 && s.loose_done == 13 && s.extents == s.extents_done &&
		s.bytes == s.bytes_done && !s.waiting, "SCAN at the end");
	eq(s.extents, a.extents.size() + 9 + 0 + 1, "extents of all archives");
	eq(out.count(SI_TABLE), 3, "TABLE items");

	std::vector<uint8_t> status;
	Bytes digests;
	out.extents(0, status, digests);
	eq(status.size(), a.extents.size(), "extents of the first archive");
	CArchiveRoot root;
	root.Begin(size_of(handles[0]), hash_of(a.table), (uint32_t)a.extents.size());
	int wrong = 0;
	for (size_t i = 0; i < a.extents.size() && i < status.size(); ++i)
	{
		wrong += status[i] || memcmp(&digests[8 * i], hash_of(a.real[i]).b, 8);
		root.Add(hash_of(a.stored[i]));
	}
	eq(wrong, 0, "wrong digests");
	const SSealedArchive first = out.archive(0);
	const SSha256 want = root.Final();
	check(first.status == ARC_OK && !memcmp(first.root.b, want.b, 32) && first.size == size_of(handles[0]) && !first.unreadable && first.hashed_at, "the root");

	status.clear();
	digests.clear();
	out.extents(1, status, digests);
	const uint8_t bad[] = { EXT_OUTSIDE, EXT_OUTSIDE, EXT_NOT_UNPACKED, EXT_NOT_UNPACKED, EXT_NOT_UNPACKED, EXT_NOT_UNPACKED, EXT_TOO_LARGE, EXT_NOT_UNPACKED, EXT_OK };
	eq(status.size(), sizeof(bad), "extents of the damaged archive");
	for (size_t i = 0; i < sizeof(bad) && i < status.size(); ++i) eq(status[i], bad[i], "status of damaged extent " + std::to_string(i));
	eq(out.archive(1).unreadable, 8, "unreadable extents");
	check(out.archive(2).status == ARC_NO_TABLE && out.archive(3).status == ARC_NO_TABLE && out.archive(5).status == ARC_NO_HANDLE, "archives without a table or a handle");
	check(!memcmp(out.archive(2).root.b, hash_of(SMake().finish()).b, 32) && first.rows == a.rows, "the whole file as root, and the rows");
	status.clear();
	digests.clear();
	out.extents(4, status, digests);
	check(status.size() == 1 && status[0] == EXT_OK && !memcmp(digests.data(), hash_of(large).b, 8) && !out.archive(4).unreadable, "a large extent that is stored as it is");
	root.Begin(size_of(handles[4]), hash_of(big.table), 1);
	root.Add(hash_of(large));
	const SSha256 of_large = root.Final();
	check(!memcmp(out.archive(4).root.b, of_large.b, 32), "the root covers a large extent");

	auto loose = out.loose();
	eq(loose.size(), 13, "LOOSE items");
	const auto& changed_item = loose["x\\config\\system.ltx"];
	for (const auto& l : loose) check(l.second.first.hashed_at > now() - 1200000000 && l.second.first.hashed_at <= now(), "the time of a hash");
	check(s.steps > s.extents && !s.waits && !s.trickles, "steps");
	check(changed_item.first.status == LOS_OK && changed_item.first.flags == (LOF_HIDES | LOF_TEXT) &&
		!memcmp(changed_item.first.hash.b, hash_of(bytes(changed)).b, 32), "a changed configuration");
	check(changed_item.second == "[a]\r\nowner = %user%\r\nfile = x.ltx\r\n", "its text: " + changed_item.second);
	const auto flags = [&](const char* name) { return loose[name].first.flags; };
	check(flags("x\\config\\new.ltx") == LOF_TEXT && flags("x\\config\\no.ltx") == LOF_TEXT && flags("x\\config\\ui\\not.xml") == LOF_TEXT, "a file that nothing knows has its text too");
	check(flags("x\\config\\config_loose.ltx") == (LOF_INCLUDED | LOF_TEXT) && flags("x\\config\\from_packed.ltx") == (LOF_INCLUDED | LOF_TEXT) &&
		flags("x\\config\\sub\\more.ltx") == (LOF_INCLUDED | LOF_TEXT) && flags("x\\config\\ui\\part_16.xml") == (LOF_INCLUDED | LOF_TEXT), "included files");
	check(flags("x\\config\\packed.ltx") == LOF_HIDES && flags("x\\big.ogg") == LOF_HIDES, "no text of a long file or a sound");
	check(!memcmp(loose["x\\big.ogg"].first.hash.b, hash_of(sound).b, 32) && loose["x\\big.ogg"].first.size == sound.size(), "a loose file of more than a slice");
	check(loose["x\\take.srdm"].first.status == LOS_NAMED_ONLY && loose["x\\gone.dds"].first.status == LOS_NOT_READABLE, "named only, not there");
	check(loose["x\\empty.dds"].first.status == LOS_OK && !memcmp(loose["x\\empty.dds"].first.hash.b, hash_of(Bytes()).b, 32), "an empty file");

	const std::string mount = out.mount();
	CMountReader r(mount.data(), mount.size());
	SMountLine v;
	int archives = 0, files_n = 0, aliases = 0;
	while (r.Next(v))
	{
		if (v.kind == ML_HEAD)
			check(v.head.kind == MNT_START && v.head.config_known && !memcmp(v.head.config.b, hash_of(fsgame).b, 32) && v.head.archives == 6 && v.head.loose == (v.head.part ? 13u : 0u) &&
				v.head.other == 2 && v.head.looked_at <= 19 && (v.head.more || v.head.looked_at == 19) && v.head.now > v.head.process_start && v.head.process_start, "the first line");
		if (v.kind == ML_ARCHIVE)
		{
			++archives;
			if (v.archive.index < 5)
				check(v.archive.same_known && v.archive.same && v.archive.disk.known && v.archive.writer_at_mount == (v.archive.index == 2), "an archive line");
		}
		if (v.kind == ML_LOOSE) ++files_n;
		if (v.kind == ML_ALIAS) ++aliases;
	}
	check(!r.Bad() && archives == 6 && files_n == 13 && aliases == 4 && s.looked == 13 && s.queued == 77, "MOUNT");
	check(mount.find("petrov") == std::string::npos && mount.find("somewhere") == std::string::npos && mount.find("alias\t$app_data_root$\t0\toutside\n") !=
		std::string::npos && mount.find("alias\t$game_data$\t1\tgamedata\\\n") != std::string::npos, "no private path");

	// Blocks read again.
	check(out.asked.size() == 1 && out.asked[0] == 0, "one block is asked for in the first minute");
	Sleep(200);
	scan.Give(SA_BEAT, 10000000, out);
	check(out.asked.size() == 1 && out.count(SI_PROBE) == 1, "it comes with the next beat, and no other is asked for");
	SSealedProbe p = SSealedProbe();
	for (const auto& i : out.items) if (i.first == SI_PROBE) check(Decode(i.second.data(), i.second.size(), p), "a PROBE item");
	const Bytes all = a.finish();
	check(p.number == 0 && p.archive == 0 && p.offset == 0 && p.size == kProbeBlock && !memcmp(p.hash.b, Sha256(all.data(), kProbeBlock).b, 32), "the block");
	scan.Give(SA_BEAT, 65000000, out);
	check(out.asked.size() == 2 && out.asked[1] == 1, "the second minute");

	// The end: a loose file and the path of an archive have changed.
	save("x\\config\\new.ltx", bytes("[newer]"));
	DeleteFileA(path("x\\config\\no.ltx").c_str());
	scan.Give(SA_TAKE_END, 66000000, out);
	const std::string end = out.mount(1);
	check(lines_of(end, "mount\tend\t").size() == 1 && lines_of(end, "archive").empty() && lines_of(end, "alias").empty(), "MOUNT at the end: " + end);
	const std::vector<std::string> what = lines_of(end, "loose");
	check(what.size() == 2 && what[0].find("new.ltx") != std::string::npos && what[1].find("no.ltx\t1\t5\t1000\t-\t-\t-") != std::string::npos, "the changed files: " + end);

	// The next take of the process has everything at once, a little of it at a time when there is no room.
	SOut second;
	scan.Give(SA_TAKE_START, 0, second);
	eq(second.items.size(), out.items.size() - out.count(SI_SCAN) - out.count(SI_PROBE) - 1, "items of the second take at its start");
	Sleep(100);
	scan.Give(SA_BEAT, 5000000, second);
	check(!second.count(SI_PROBE), "no block of the take before");
	SOut third;
	third.room = 200000;
	scan.Give(SA_TAKE_START, 0, third);
	size_t n = third.items.size();
	check(n > 0 && n < second.items.size(), "no room for all");
	for (int i = 1; i < 500 && (third.scan().waiting || i == 1); ++i)
	{
		third.room = 100000 + (i > 3 ? 1 << 20 : 0);
		scan.Give(SA_BEAT, i * 5000000ull, third);
	}
	eq(third.count(SI_EXTENTS), out.count(SI_EXTENTS), "in the end it has them all");

	rules(out, "the first take");
	rules(third, "the take without room");
	check(third.scan().waits == 0, "nothing keeps the scan any more");
	SOut none;
	none.only_scan = true;
	scan.Give(SA_TAKE_START, 0, none);
	scan.Give(SA_BEAT, 5000000, none);
	check(none.items.size() == 1 && none.scan().waits == SCW_ENCODER && none.scan().state == SCAN_DONE && none.scan().waiting, "results wait, and there is no room");
	none.only_scan = false;
	scan.Give(SA_BEAT, 10000000, none);
	check(!none.scan().waits && !none.scan().waiting, "now there is");
	check(stops(scan), "Stop of a scan that is done");
	for (HANDLE h : handles) CloseHandle(h);
}

// 64 MiB: with a level about 1.6 s, and it can be stopped at any time.
static void pace()
{
	const HANDLE h = open_as_engine("big.db4");
	g_level = true;
	CScanInput in;
	folders(in);
	in.Archive("big.db4", h, size_of(h), false);
	{
		CFileScan scan;
		scan.Start(&in, unpack, level);
		scan.Go();
		const DWORD start = GetTickCount();
		check(wait_done(scan, 20000), "a scan beside a level");
		const DWORD ms = GetTickCount() - start;
		check(ms > 1400, "at most 40 MiB per second: " + std::to_string(ms) + " ms");
		scan.Stop(200);
	}
	for (int i = 0; i < 40; ++i)
	{
		g_level = i & 1;
		CFileScan* const scan = new CFileScan();
		scan->Start(&in, unpack, level);
		if (i % 5) scan->Go();
		Sleep(rnd() % 60);
		check(stops(*scan), "Stop in the middle");
		SOut out;
		scan->Give(SA_TAKE_START, 0, out);
		scan->Give(SA_TAKE_END, 1, out);
		check(out.count(SI_SCAN) == 1, "the writer may still ask");
		delete scan;
	}
	printf("the longest Stop: %u ms\n", (unsigned)g_longest_stop);
	g_level = false;
	CloseHandle(h);
}

// Waits until the slice that was begun has ended. On a busy disk it can hang in one read for seconds, and then its steps stand still as well.
static bool settled(CFileScan& scan)
{
	SSealedScan v;
	scan.Progress(v);
	for (DWORD start = GetTickCount(), still = start; GetTickCount() - start < 5000;) {
		const uint32_t steps = v.steps;
		Sleep(20);
		BOOL reads = FALSE;
		scan.Progress(v);
		if (v.steps != steps || (GetThreadIOPendingFlag(scan.Thread(), &reads) && reads)) still = GetTickCount();
		if (GetTickCount() - still >= 300) return true;
	}
	return false;
}

// While a level loads there is no new step, for a time at most. SCAN says why.
static void beside_a_load()
{
	const HANDLE h = open_as_engine("big.db4");
	CScanInput in;
	folders(in);
	in.Archive("big.db4", h, size_of(h), false);
	CreateDirectoryA(path("gamedata\\config\\load").c_str(), nullptr);
	for (int i = 0; i < 70; ++i) {
		save("gamedata\\config\\load\\" + std::to_string(i) + ".ltx", bytes("[a]"));
		in.Loose(("gamedata\\config\\load\\" + std::to_string(i) + ".ltx").c_str(), 3, 1);
	}
	g_level = true;			// so that it lasts for longer than a second
	CFileScan scan;
	SOut out;
	scan.Times(1500, 100, kFileScanCallMs, 8000);
	scan.Start(&in, unpack, level);
	const auto look = [&] { scan.Give(SA_BEAT, 1, out); return out.scan(); };
	SSealedScan v;
	// From the start of the process on, Go or not.
	scan.Loading(true);
	Sleep(100);
	scan.Go();
	scan.Give(SA_TAKE_START, 0, out);
	Sleep(300);
	const uint32_t none = look().steps;
	Sleep(300);
	v = look();
	check(v.steps == none && !v.archives && v.waits == SCW_LOAD && v.state == SCAN_RUNS, "nothing begins while a level loads: " + std::to_string(v.steps) + " " + std::to_string(v.waits));
	scan.Loading(false);
	for (int i = 0; i < 2000 && !(v.bytes_done || v.steps > 80); ++i) { Sleep(5); scan.Progress(v); }
	check(v.steps > 80, "it goes on behind the load");
	// In the middle.
	DWORD start = GetTickCount();
	scan.Loading(true);
	check(settled(scan), "the slice that was begun ends");
	v = look();
	const uint32_t first = v.steps, waits = v.waits;		// what kept it in front of the load, as a busy disk, may still be told
	for (int i = 0; i < 6; ++i) {
		Sleep(400);
		scan.Loading(true);		// said again: no new time
		v = look();
		check(v.steps == first && (v.waits & SCW_LOAD) && !(v.waits & ~waits) && !v.trickles, "a load of " + std::to_string(GetTickCount() - start) + " ms: it stands still, for the load alone: " + std::to_string(v.waits));
	}
	// Said again in every frame, as the game does: a time that began anew would never be over.
	while (GetTickCount() - start < 16000 && look().steps == first) { scan.Loading(true); Sleep(50); }
	const DWORD waited = GetTickCount() - start;
	check(waited > 7700 && waited < 15000, "for 8 s at most: " + std::to_string(waited));
	Sleep(100);
	look();
	Sleep(100);
	check(!(look().waits & SCW_LOAD), "and then SCAN does not say it any more");
	scan.Loading(false);
	// A load between two beats is told by the next one.
	look();
	scan.Loading(true);
	check(settled(scan), "the slice that was begun ends, again");
	scan.Loading(false);
	Sleep(50);
	v = look();
	check((v.waits & SCW_LOAD) != 0 || v.state == SCAN_DONE, "a load between two beats");
	check(v.state == SCAN_RUNS, "the test is long enough");
	check(!(look().waits & SCW_LOAD), "only once");
	scan.Loading(true);
	check(stops(scan), "Stop during a load");
	g_level = false;
	CloseHandle(h);
	for (int i = 0; i < 70; ++i) DeleteFileA(path("gamedata\\config\\load\\" + std::to_string(i) + ".ltx").c_str());
}

// Somebody writes into an archive while it is open: the engine shares it then, and so does the scan.
static void writer()
{
	const HANDLE w = CreateFileA(path("y.db1").c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
	check(open_as_engine("y.db1") == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION, "a writer is noticed");
	const HANDLE h = open_as_engine("y.db1", true);
	CScanInput in;
	folders(in);
	in.Archive("y.db1", h, size_of(h), true);
	CFileScan scan;
	scan.Start(&in, unpack, level);
	scan.Go();
	check(wait_done(scan, 10000), "the scan beside a writer");
	SOut out;
	scan.Give(SA_TAKE_START, 0, out);
	check(out.archive(0).status == ARC_OK && out.archive(0).extents == 9, "an archive that somebody writes");
	scan.Stop(200);
	CloseHandle(w);
	CloseHandle(h);
}

static void texts()
{
	std::vector<std::string> found;
	const auto each = [](void* ctx, const char* name) { ((std::vector<std::string>*)ctx)->push_back(name); };
	const std::string xml = "#include \"ui\\a.xml\"\n#include \"ui\\b\"\r#include \"c.xml\"\n// #include \"d\"\n#include\n#include \"";
	FindIncludes("g\\config\\ui\\x.xml", xml.data(), xml.size(), "g\\config\\", each, &found);
	const std::vector<std::string> want = { "g\\config\\ui\\a.xml", "g\\config\\ui\\a_16.xml", "g\\config\\ui\\b", "g\\config\\ui\\b_16", "g\\config\\ui\\b.xml", "g\\config\\c.xml" };
	check(found == want, "includes of an XML file: " + std::to_string(found.size()));
	for (int i = 0; i < 20000; ++i)
	{
		Bytes b(rnd() % 60);
		for (uint8_t& c : b) c = uint8_t("#include \"\\.;/\n"[rnd() % 15]);
		if (b.size() > 20) memcpy(&b[rnd() % 10], "#include \"", 10);
		FindIncludes(i & 1 ? "a\\b.ltx" : "b.xml", (const char*)b.data(), b.size(), "", each, &found);
	}

	SPrivacyNames names = SPrivacyNames();
	strcpy_s(names.user, "petrov");
	CScanHeap heap;
	char* out;
	size_t n;
	std::string in, expect;
	for (int i = 0; i < 3000; ++i)
	{
		in += "a = petrov, petrovich, " + std::string(rnd() % 30, 'x');
		expect += "a = %user%, petrovich, " + std::string(in.end() - (in.size() - in.rfind(' ') - 1), in.end());
		if (i % 100 == 99) { in += "\r\n\n"; expect += "\r\n\n"; }
	}
	uint32_t changed = 0;
	check(TreatLines(heap, names, in.data(), in.size(), &out, &n, &changed) && std::string(out, n) == expect && changed == 3000, "long lines");
	heap.Give(out);
	in = std::string(100000, 'q');
	check(TreatLines(heap, names, in.data(), in.size(), &out, &n) && n < 3000, "a line without a place to cut");
	heap.Give(out);
	// A private path at every place of a line that has to be cut, with all characters that a path may hold.
	for (const std::string where : { "c:\\my files\\bank, taxes; wife\\private (old) {x}\\x.ltx", "d:/Private, old/Family = Kowal/notes/x.ltx", "\\\\server\\private, a\\private; b\\x.ltx" })
		for (size_t pad = 0; pad < 1200; pad += 7)
		{
			in = "a = " + std::string(pad, 'q') + ", \"" + where + "\", " + std::string(1500, 'z') + "=b, petrov";
			check(TreatLines(heap, names, in.data(), in.size(), &out, &n), "a long line with a path");
			const std::string got(out, n);
			check(got.find("rivate") == std::string::npos && got.find("Kowal") == std::string::npos && got.find("petrov") == std::string::npos && got.find("x.ltx") != std::string::npos,
				"a path in a long line, " + std::to_string(pad) + ": " + got);
			heap.Give(out);
		}
	in = std::string(50000, '\n');
	check(TreatLines(heap, names, in.data(), in.size(), &out, &n) && std::string(out, n) == in, "empty lines");
	heap.Give(out);
	check(TreatLines(heap, names, "", 0, &out, &n) && !n, "an empty text");
	heap.Give(out);
	in.clear();
	for (int i = 0; i < 30000; ++i) in += "petrov,"[i % 7];
	check(TreatLines(heap, names, in.data(), in.size(), &out, &n) && std::string(out, n).find("petrov") == std::string::npos, "only names");
	heap.Give(out);
}

// ---------------------------------------------------------------------------------------------
// Unusual tables, many files, files that change, files that come later
// ---------------------------------------------------------------------------------------------

static uint64_t bytes_read() { IO_COUNTERS c = {}; GetProcessIoCounters(GetCurrentProcess(), &c); return c.ReadTransferCount; }

struct SScanned
{
	CScanInput in;
	CFileScan scan;
	SOut out;
	std::vector<HANDLE> handles;
	uint64_t read = 0;
	uint32_t ms = 0;

	SScanned() { folders(in); }
	~SScanned() { rules(out, "a scan"); scan.Stop(2000); for (HANDLE h : handles) CloseHandle(h); }
	void archive(const char* name)
	{
		handles.push_back(open_as_engine(name));
		in.Archive(name, handles.back(), size_of(handles.back()), false);
	}
	void run(const std::string& what, uint32_t limit = 60000)
	{
		const DWORD start = GetTickCount();
		const uint64_t before = bytes_read();
		scan.Start(&in, unpack, level);
		scan.Go();
		check(wait_done(scan, limit), what + ": the scan ends");
		ms = GetTickCount() - start;
		read = bytes_read() - before;
		scan.Give(SA_TAKE_START, 0, out);
		scan.Give(SA_BEAT, 5000000, out);
		const SSealedScan s = out.scan();
		check(s.extents == s.extents_done && s.bytes == s.bytes_done && s.archives == s.archives_done && s.loose == s.loose_done, what + ": the counts agree");
		for (const auto& i : out.items) check(i.second.size() <= (size_t)kFileScanMostResult && (i.first != SI_MOUNT || i.second.size() <= (size_t)kSealedMountPart), what + ": size of an item");
	}
};

static void row_of(Bytes& t, const char* name, uint32_t ptr, uint32_t size, uint32_t real) { SMake m; m.row(name, ptr, size, real); t.insert(t.end(), m.table.begin(), m.table.end()); }

static void damaged_table()
{
	SMake a;
	const Bytes one = noise(1000), two = noise(3000);
	a.file("config\\system.ltx", one);
	a.file("b.ogg", two);
	Bytes bad;
	row_of(bad, "z", 8, 1, 1);
	a.table.insert(a.table.end(), bad.begin(), bad.end() - 4);
	const Bytes cut = a.finish();
	save("gamedata.db0", cut);
	SMake none;
	none.put(noise(500));
	none.table = Bytes(5, 0);
	const Bytes whole = none.finish();
	save("gamedata.db1", whole);
	save("gamedata\\config\\system.ltx", bytes("[actor]\r\n"));
	SScanned s;
	s.archive("gamedata.db0");
	s.archive("gamedata.db1");
	s.in.Loose("gamedata\\config\\system.ltx", 10, 10);
	s.run("damaged table");
	const SSealedArchive v = s.out.archive(0);
	check(v.status == ARC_DAMAGED && v.rows == 2 && v.extents == 2 && !v.unreadable, "an archive with a table that is damaged behind row 2");
	check(!memcmp(v.root.b, hash_of(cut).b, 32), "with a damaged table the root is the hash of the file");
	std::vector<uint8_t> status;
	Bytes digests;
	s.out.extents(0, status, digests);
	check(status.size() == 2 && !memcmp(&digests[0], hash_of(one).b, 8) && !memcmp(&digests[8], hash_of(two).b, 8), "the digests of its rows");
	const auto loose = s.out.loose();
	check(loose.size() == 1 && loose.begin()->second.first.flags == (LOF_HIDES | LOF_TEXT), "its names count");
	const SSealedArchive w = s.out.archive(1);
	check(w.status == ARC_NO_TABLE && !w.extents && !memcmp(w.root.b, hash_of(whole).b, 32), "without a table the root is the hash of the file");
}

// Tables that the engine reads although something is wrong with them. Three files with bytes, all of which it can open.
static void odd_tables()
{
	const std::string zero(1, '\0');
	const char* const system = "config\\system.ltx";
	const Bytes one = noise(1000), two = noise(3000), three = noise(500);
	for (int kind = 0; kind < 5; ++kind)
	{
		const char* const kinds[] = { "a long name in the middle", "a long name with a zero in it", "a zero in a name", "a chunk that goes on behind the end", "a chunk in front of the first one" };
		const std::string what = kinds[kind];
		SMake a;
		a.file("first.txt", one);
		if (kind == 0) a.row(std::string(300, 'n'), 8, 1000, 1000);
		if (kind == 1) a.row("note.txt" + zero + std::string(300, 'x'), 8, 1000, 1000);
		a.file(kind == 2 ? system + zero + "q" : std::string(system), two);
		a.file("a.ogg", three);
		uint32_t more = 0;
		if (kind == 3)
		{
			Bytes last;
			row_of(last, "z", 8, 1000, 1000);
			a.table.insert(a.table.end(), last.begin(), last.end() - 4);
			more = 4;
		}
		Bytes all = a.finish(more);
		if (kind == 4)
		{	// Chunk 0 has the size -4: the engine goes back by that and finds the head of an empty chunk there, then one that leads to the table.
			SMake b;
			b.data.resize(8 + 12);
			b.file("first.txt", one);
			b.file(system, two);
			b.file("a.ogg", three);
			all = b.finish();
			const uint32_t head[5] = { 7, 0xFFFFFFFCu, 0, 0, (uint32_t)b.data.size() - 20 };
			memcpy(&all[0], head, sizeof(head));
			// at 0: 7, -4. At 4: 0xFFFFFFFC, 0. At 12: 0, the rest of the data.
			a = b;
		}
		SOut outs[2];
		SSealedArchive v[2];
		for (int turn = 0; turn < 2; ++turn)
		{
			if (turn) all[a.extents.back().ptr + 5] ^= 1;		// one byte of the last file
			save("gamedata.db0", all);
			save("gamedata\\config\\system.ltx", bytes("[actor]\r\n"));
			SScanned s;
			s.archive("gamedata.db0");
			s.in.Loose("gamedata\\config\\system.ltx", 10, 10);
			s.run(what);
			outs[turn] = s.out;
			v[turn] = s.out.archive(0);
		}
		const bool good = kind == 2 || kind == 4;
		const uint32_t rows = kind < 2 ? 4 : 3;
		check(v[0].status == (good ? ARC_OK : ARC_DAMAGED) && v[0].rows == rows && v[0].extents == 3 && !v[0].unreadable, what + ": the archive, status " + std::to_string(v[0].status) + ", rows " + std::to_string(v[0].rows));
		std::vector<uint8_t> status;
		Bytes digests;
		outs[0].extents(0, status, digests);
		check(digests.size() == 24 && !memcmp(&digests[0], hash_of(one).b, 8) && !memcmp(&digests[8], hash_of(two).b, 8) && !memcmp(&digests[16], hash_of(three).b, 8), what + ": the digests");
		const auto loose = outs[0].loose();
		check(loose.size() == 1 && loose.begin()->second.first.flags == (LOF_HIDES | LOF_TEXT), what + ": the name of a loose file is found");
		check(memcmp(v[0].root.b, v[1].root.b, 32) != 0, what + ": another root for another byte");
		eq(outs[0].count(SI_TABLE), 1, what + ": TABLE items");
		for (const auto& i : outs[0].items)
		{
			SSealedTable t = SSealedTable();
			if (i.first == SI_TABLE)
				check(Decode(i.second.data(), i.second.size(), t) && t.size == a.table.size() && !memcmp(t.bytes, a.table.data(), t.size) && t.flags == (kind == 3 ? STF_CUT : 0), what + ": TABLE");
		}
	}
}

// Another program has a range of the files locked. The engine reads them through mappings all the same.
static void locked_ranges()
{
	SMake a;
	const Bytes one = noise(300000), two = text(200000);
	a.file("a.ogg", one);
	a.compressed("b.dds", two);
	const Bytes all = a.finish(), sound = noise(50000);
	save("gamedata.db0", all);
	save("gamedata\\loose.ogg", sound);
	const HANDLE x = open_as_engine("gamedata.db0"), y = open_as_engine("gamedata\\loose.ogg");
	check(LockFile(x, 8, 0, (DWORD)a.data.size() - 8, 0) && LockFile(y, 0, 0, 0xFFFFFFFF, 0), "lock");
	SScanned s;
	s.archive("gamedata.db0");
	s.in.Loose("gamedata\\loose.ogg", 50000, 10);
	s.run("locked ranges");
	for (int i = 0; i < 1000 && !s.out.count(SI_PROBE); ++i, Sleep(10)) s.scan.Give(SA_BEAT, 10000000, s.out);
	const SSealedArchive v = s.out.archive(0);
	check(v.status == ARC_OK && v.extents == 2 && !v.unreadable && (v.flags & SRF_LOCKED), "an archive with a locked range");
	std::vector<uint8_t> status;
	Bytes digests;
	s.out.extents(0, status, digests);
	check(digests.size() == 16 && !memcmp(&digests[0], hash_of(one).b, 8) && !memcmp(&digests[8], hash_of(two).b, 8), "digests of locked ranges");
	const SSealedLoose l = s.out.loose()["gamedata\\loose.ogg"].first;
	check(l.status == LOS_OK && (l.flags & LOF_LOCKED) && !memcmp(l.hash.b, hash_of(sound).b, 32), "a locked loose file");
	SSealedProbe p = SSealedProbe();
	for (const auto& i : s.out.items) if (i.first == SI_PROBE) check(Decode(i.second.data(), i.second.size(), p), "a PROBE item");
	check(p.size == all.size() && (p.flags & SRF_LOCKED) && !memcmp(p.hash.b, hash_of(all).b, 32), "a locked block");
	CloseHandle(x);
	CloseHandle(y);
}

// The work follows from the size of all archives together, also when there are many small ones.
static void small_archives()
{
	const uint32_t n = 200, body = 100000;
	SMake a;
	a.put(noise(body));
	for (uint32_t i = 0; i < 400; ++i) a.row("", 8 + i, body - 400, body - 400);
	const Bytes all = a.finish();
	SScanned s;
	std::vector<std::string> names;
	for (uint32_t i = 0; i < n; ++i)
	{
		names.push_back("small" + std::to_string(i) + ".db0");
		save(names.back(), all);
		s.archive(names.back().c_str());
	}
	s.run("small archives");
	const uint64_t size = n * (uint64_t)all.size(), work = s.out.scan().bytes;
	printf("small archives: %u ms, %.0f MB hashed of %.0f MB\n", s.ms, work / 1e6, size / 1e6);
	check(work < 3 * size + (65 << 20), "small archives: hashed " + std::to_string(work));
	check(s.out.archive(n - 1).status == ARC_LEFT_OUT && !memcmp(s.out.archive(n - 1).root.b, hash_of(all).b, 32), "the last small archive");
}

static void overlapping()
{
	const uint32_t size = 18 << 20, rows = 200000;
	SMake a;
	Bytes data(size + rows + 16);
	for (size_t i = 0; i < data.size(); i += 512) data[i] = uint8_t(rnd());
	a.put(data);
	for (uint32_t i = 0; i < rows; ++i) a.row("", 8 + i, i == 5000 ? 700 : size, i == 5000 ? 700 : size);
	const Bytes all = a.finish();
	save("gamedata.dbz", all);
	SMake b;
	b.file("a", text(24 << 20));
	save("gamedata.db0", b.finish());
	{
		SScanned s;
		s.archive("gamedata.dbz");
		s.archive("gamedata.db0");
		s.run("extents over each other");
		printf("extents over each other: %u ms, %.0f MB read\n", s.ms, s.read / 1e6);
		check(s.read < 220000000, "it reads a few times the size: " + std::to_string(s.read));
		check(s.out.archive(1).status == ARC_OK, "the other archive is complete");
		const SSealedArchive v = s.out.archive(0);
		check(v.status == ARC_LEFT_OUT && v.extents == rows && !memcmp(v.root.b, hash_of(all).b, 32), "its root is the hash of the file");
		std::vector<uint8_t> status;
		Bytes digests;
		s.out.extents(0, status, digests);
		size_t read = 0, left = 0;
		for (uint8_t x : status) { read += x == EXT_OK; left += x == EXT_LEFT_OUT; }
		check(status.size() == rows && !status[5000] && !memcmp(&digests[8 * 5000], hash_of(Bytes(data.begin() + 5000, data.begin() + 5700)).b, 8) && read == 4 && read + left == rows,
			"the smallest extents are read: " + std::to_string(read));
	}
	// Small configurations in two places in turn, far from each other.
	SMake c;
	c.put(data);
	for (uint32_t i = 0; i < 150000; ++i) c.row("a.ltx", 8 + (i & 1 ? 10 << 20 : 0) + i, 1, 1);
	for (uint32_t i = 0; i < 50000; ++i) c.row("b.ltx", 8 + i, 1 << 20, 1);
	save("gamedata.dby", c.finish());
	g_level = true;
	SScanned s;
	s.archive("gamedata.dby");
	s.in.Loose("gamedata\\config\\new.ltx", 10, 10);
	s.run("rows far from each other");
	g_level = false;
	printf("rows far from each other: %u ms, %.0f MB read\n", s.ms, s.read / 1e6);
	check(s.read < 400000000, "what is read ahead has a limit: " + std::to_string(s.read));
}

// MOUNT in several items: one of this size would find no room in the encoder. Files above the limit are counted and hashed together.
static void many_loose()
{
	SMake a;
	a.file("a", noise(100));
	save("gamedata.db0", a.finish());
	SScanned s;
	s.archive("gamedata.db0");
	const uint32_t n = 45000, most = kSealedMostLoose - kSealedKeptLoose;		// no configuration among them
	const auto name = [](uint32_t i) { return "gamedata\\textures\\a_folder_with_a_long_name\\another_folder_with_a_long_name\\" + std::to_string(i) + ".dds"; };
	CLooseRest rest;
	for (uint32_t i = 0; i < n; ++i)
	{
		s.in.Loose(name(i).c_str(), i, 5);
		if (i >= most) rest.Add(name(i).c_str(), name(i).size(), i, 5);
	}
	s.run("many loose files");
	SSha256 want = rest.Final();
	uint32_t parts = 0, lines = 0;
	const std::string mount = s.out.mount();
	CMountReader r(mount.data(), mount.size());
	SMountLine v;
	while (r.Next(v))
	{
		if (v.kind == ML_HEAD)
			check(v.head.part == parts++ && (v.head.part ? v.head.loose == most && v.head.rest == n - most && v.head.rest_known && !memcmp(v.head.rest_hash.b, want.b, 32) : !v.head.loose), "a part of MOUNT");
		lines += v.kind == ML_LOOSE;
	}
	check(!r.Bad() && parts > 5 && lines == most, "all parts of MOUNT: " + std::to_string(parts));
	eq(s.out.loose().size(), most, "LOOSE items");
	eq(s.out.scan().loose, most, "loose files of SCAN");
	check(!s.out.loose().count(name(most)), "none of the others");
	// The looks at the end go on where the last one ended.
	uint32_t next = 0, seen = 0;
	for (int i = 0; i < 2000 && seen < most + 1; ++i)
	{
		SOut out;
		s.scan.Give(SA_SNAPSHOT, 1, out);
		const SMountHead h = head_of(out.mount());
		check(h.kind == MNT_END && h.looked_from == next && h.looked_at && h.rest == n - most, "a look at the end");
		next = (next + h.looked_at) % (most + 1);
		seen += h.looked_at;
	}
	check(seen >= most + 1, "all files in turn");
	// A list in which only one of the others is new, then one in which one of them has another time, then the same again.
	const size_t mounts = s.out.mounts();
	CScanInput more;
	folders(more);
	for (int turn = 0; turn < 3; ++turn)
	{
		more.Again();
		CLooseRest others;
		for (uint32_t i = 0; i <= n; ++i)
		{
			const uint32_t time = turn && i == n - 1 ? 6 : 5;
			more.Loose(name(i).c_str(), i, time);
			if (i >= most) others.Add(name(i).c_str(), name(i).size(), i, time);
		}
		want = others.Final();
		s.scan.More(&more);
		for (int k = 0; k < 2000 && !s.scan.MoreFree(); ++k) Sleep(5);
		check(s.scan.MoreFree() && wait_done(s.scan, 10000), "a later list");
		s.scan.Give(SA_BEAT, 10000000, s.out);
		const size_t now_n = mounts + (turn ? 2 : 1);
		eq(s.out.mounts(), now_n, "a MOUNT for other files without lines, turn " + std::to_string(turn));
		const std::string later = s.out.mount(now_n - 1);
		const SMountHead h = head_of(later);
		check(h.kind == MNT_LATER && h.rest == n + 1 - most && !memcmp(h.rest_hash.b, want.b, 32) && lines_of(later, "loose").empty() && lines_of(later, "archive").empty(), "their number and hash");
	}
	eq(s.out.loose().size(), most, "no LOOSE for them");
}

static void set_times(const std::string& name, const FILE_BASIC_INFO& t)
{
	const HANDLE h = CreateFileA(name.c_str(), FILE_WRITE_ATTRIBUTES, 7, nullptr, OPEN_EXISTING, 0, nullptr);
	FILE_BASIC_INFO v = t;
	check(SetFileInformationByHandle(h, FileBasicInfo, &v, sizeof(v)) != 0, "set the times");
	CloseHandle(h);
}
static FILE_BASIC_INFO times(const std::string& name)
{
	FILE_BASIC_INFO v = {};
	const HANDLE h = CreateFileA(name.c_str(), FILE_READ_ATTRIBUTES, 7, nullptr, OPEN_EXISTING, 0, nullptr);
	check(GetFileInformationByHandleEx(h, FileBasicInfo, &v, sizeof(v)) != 0, "read the times");
	CloseHandle(h);
	return v;
}
static void shell(const std::string& command) { check(system((command + " >nul 2>nul").c_str()) == 0, command); }
static SMountLine loose_line(const std::string& mount, const char* name)
{
	SMountLine v, found = SMountLine();
	CMountReader r(mount.data(), mount.size());
	while (r.Next(v)) if (v.kind == ML_LOOSE && std::string(v.loose.name, v.loose.name_n) == name) found = v;
	return found;
}

// Which file is hashed, and what the lines say about its place, its folders and the change journal.
static void moved_folders()
{
	char old[520];
	GetCurrentDirectoryA(sizeof(old), old);
	const char* const dirs[] = { "mod", "mod\\gamedata", "mod\\gamedata\\textures", "stock", "stock\\gamedata", "stock\\gamedata\\textures", "g2", "g2\\gamedata", "g2\\gamedata\\sounds" };
	for (const char* d : dirs) CreateDirectoryA(path(d).c_str(), nullptr);
	save("mod\\gamedata\\textures\\wall.dds", bytes("AAAA AAAA"));
	save("stock\\gamedata\\textures\\wall.dds", bytes("BBBB BBBB"));
	const char* const wall = "gamedata\\textures\\wall.dds";
	const auto input = [](CScanInput& in, const SBeginning& began)
	{
		char here[520];
		GetCurrentDirectoryA(sizeof(here), here);
		in.Folders(here, here);
		in.Began(began);
		in.Alias("$game_data$", 1, "gamedata\\", "");
	};

	{	// The folder of the game is a link that is changed while the process runs.
		shell("mklink /J \"" + path("game") + "\" \"" + path("mod") + "\"");
		SetCurrentDirectoryA(path("game").c_str());
		CScanInput in;
		input(in, TheBeginning());
		in.Loose(wall, 8, 5);
		shell("rmdir \"" + path("game") + "\"");
		shell("mklink /J \"" + path("game") + "\" \"" + path("stock") + "\"");
		CFileScan scan;
		SOut out;
		scan.Start(&in, unpack, level);
		scan.Go();
		check(wait_done(scan, 10000), "the scan in a moved folder");
		scan.Give(SA_TAKE_START, 0, out);
		scan.Give(SA_TAKE_END, 1, out);
		check(!memcmp(out.loose()[wall].first.hash.b, hash_of(bytes("AAAA AAAA")).b, 32), "the file that the engine opens is hashed");
		const SMountHead a = head_of(out.mount(0)), b = head_of(out.mount(1));
		check(a.folder_known && !a.folder_same && b.kind == MNT_END && b.folder_known && !b.folder_same, "the working directory is not what its path leads to");
		check(loose_line(out.mount(), wall).loose.disk.elsewhere_known && !loose_line(out.mount(), wall).loose.disk.elsewhere, "the file is in its place");
		scan.Stop(1000);
	}

	SetCurrentDirectoryA(path("g2").c_str());
	save("g2\\gamedata\\sounds\\s.ogg", bytes("AAAA AAAA"));
	save("g2\\gamedata\\sounds\\quiet.ogg", bytes("QUIET"));
	shell("mklink /J \"" + path("g2\\gamedata\\textures") + "\" \"" + path("mod\\gamedata\\textures") + "\"");
	const FILE_BASIC_INFO was = times(path("g2\\gamedata\\sounds\\s.ogg"));
	Sleep(50);
	const SBeginning began = TheBeginning();
	const char *const sound = "gamedata\\sounds\\s.ogg", *const quiet = "gamedata\\sounds\\quiet.ogg";
	if (!check(began.known, "the change journal")) return;
	{	// The journal and the times of a file, a folder that is a link, a file that changes behind the first look.
		save("g2\\gamedata\\sounds\\s.ogg", bytes("BBBB BBBB"));
		set_times(path("g2\\gamedata\\sounds\\s.ogg"), was);
		const FILE_BASIC_INFO now = times(path("g2\\gamedata\\sounds\\s.ogg"));
		check(now.ChangeTime.QuadPart == was.ChangeTime.QuadPart && now.LastWriteTime.QuadPart == was.LastWriteTime.QuadPart, "the times");
		CScanInput in;
		input(in, began);
		in.Loose(sound, 8, 5);
		in.Loose(quiet, 5, 5);
		in.Loose(wall, 8, 5);
		CFileScan scan;
		SOut out;
		scan.Start(&in, unpack, level);
		Sleep(300);			// a take that begins later
		SSealedScan none;
		scan.Progress(none);
		check(none.state == SCAN_NOT_BEGUN, "nothing is read before the first take");
		// Between the first look and the take.
		save("g2\\gamedata\\sounds\\quiet.ogg", bytes("OTHER"));
		scan.Go();
		check(wait_done(scan, 10000), "the scan of changed files");
		scan.Give(SA_TAKE_START, 0, out);
		const std::string mount = out.mount();
		const SMountHead h = head_of(mount);
		check(h.usn_known && h.usn == began.next && h.folder_known && h.folder_same, "the first line");
		const SMountLoose s = loose_line(mount, sound).loose, q = loose_line(mount, quiet).loose, w = loose_line(mount, wall).loose;
		check(s.disk.usn_known && s.disk.usn >= began.next && s.disk.folders_known && s.disk.folders < began.next && !s.disk.elsewhere && s.disk.first, "usn and folders of a file written after the start");
		check(q.disk.usn_known && q.disk.usn < began.next && !q.disk.elsewhere, "usn of a file written before the start");
		check(w.disk.elsewhere_known && w.disk.elsewhere && w.disk.usn < began.next, "elsewhere of a file behind a link");
		const std::string later = out.mount(1);
		check(head_of(later).kind == MNT_LATER && loose_line(later, quiet).loose.disk.usn >= began.next, "changed between the look and the take: " + later);
		check(!memcmp(out.loose()[quiet].first.hash.b, hash_of(bytes("OTHER")).b, 32), "the hash is that of the last line");

		// While the take runs: the file is hashed again, and a file that takes the place of another one is noticed.
		save("g2\\gamedata\\sounds\\s.ogg", bytes("A THIRD TEXT"));
		save("g2\\gamedata\\sounds\\new", bytes("QUIET"));
		bool moved = false;		// not while somebody has it open, and the scan looks at it now and then
		for (int i = 0; i < 100 && !moved; ++i, Sleep(10)) moved = MoveFileExA(path("g2\\gamedata\\sounds\\new").c_str(), path("g2\\gamedata\\sounds\\quiet.ogg").c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
		check(moved, "replace a file: " + std::to_string(GetLastError()));
		for (int i = 0; i < 600 && out.count(SI_LOOSE) < 5; ++i) { Sleep(100); scan.Give(SA_BEAT, 1, out); }
		eq(out.count(SI_LOOSE), 5, "both are hashed again");
		check(!memcmp(out.loose()[sound].first.hash.b, hash_of(bytes("A THIRD TEXT")).b, 32) && !memcmp(out.loose()[quiet].first.hash.b, hash_of(bytes("QUIET")).b, 32), "the new hashes");
		SOut end;
		scan.Give(SA_TAKE_END, 1, end);
		const SMountLoose e = loose_line(end.mount(), quiet).loose;
		check(e.disk.known && e.disk.first_known && !e.disk.first, "another file under the old name: " + end.mount());
		scan.Stop(1000);
	}
	{	// The folder has a new entry in the journal, its file has not.
		const SBeginning now = TheBeginning();
		check(MoveFileA(path("g2\\gamedata\\sounds").c_str(), path("g2\\gamedata\\away").c_str()) != 0 &&
			MoveFileA(path("stock\\gamedata\\textures").c_str(), path("g2\\gamedata\\sounds").c_str()) != 0, "rename two folders");
		CScanInput in;
		input(in, now);
		in.Loose("gamedata\\sounds\\wall.dds", 8, 5);
		CFileScan scan;
		SOut out;
		scan.Start(&in, unpack, level);
		scan.Go();
		check(wait_done(scan, 10000), "the scan of renamed folders");
		scan.Give(SA_TAKE_START, 0, out);
		const SMountLoose w = loose_line(out.mount(), "gamedata\\sounds\\wall.dds").loose;
		check(w.disk.usn < now.next && w.disk.folders_known && w.disk.folders >= now.next, "folders after a rename");
		scan.Stop(1000);
	}
	SetCurrentDirectoryA(old);
	shell("rmdir \"" + path("game") + "\"");
	shell("rmdir \"" + path("g2\\gamedata\\textures") + "\"");
}

// The last field of a loose line, and the entry in the change journal behind it.
static void open_for_writing()
{
	save("gamedata\\w.ogg", bytes("AAAA"));
	const std::string full = path("gamedata\\w.ogg");
	for (int kind = 0; kind < 2; ++kind)
	{
		const std::string what = kind ? "a view that can be written" : "a handle that can write";
		HANDLE w = CreateFileA(full.c_str(), GENERIC_READ | GENERIC_WRITE, 7, nullptr, OPEN_EXISTING, 0, nullptr);
		void* view = nullptr;
		if (kind)
		{
			const HANDLE m = CreateFileMappingA(w, nullptr, PAGE_READWRITE, 0, 0, nullptr);
			view = MapViewOfFile(m, FILE_MAP_WRITE, 0, 0, 0);
			CloseHandle(m);
			CloseHandle(w);
			w = nullptr;
			check(view != nullptr, what);
		}
		CScanInput in;
		folders(in);
		in.Began(TheBeginning());
		in.Loose("gamedata\\w.ogg", 4, 5);
		CFileScan scan;
		SOut out, end;
		scan.Start(&in, unpack, level);
		scan.Go();
		check(wait_done(scan, 10000), what + ": the scan");
		scan.Give(SA_TAKE_START, 0, out);
		scan.Give(SA_SNAPSHOT, 1, out);
		const SMountLoose a = loose_line(out.mount(), "gamedata\\w.ogg").loose;
		check(a.disk.writer_known && a.disk.writer, what + ": the field is 1: " + out.mount());
		check(out.loose()["gamedata\\w.ogg"].first.status == LOS_OK && out.count(SI_LOOSE) == 1, what + ": the file is hashed");
		check(lines_of(out.mount(1), "loose").empty(), what + ": the same at the next look");
		if (view) UnmapViewOfFile(view);
		if (w) CloseHandle(w);
		scan.Give(SA_TAKE_END, 2, end);
		const SMountLoose b = loose_line(end.mount(), "gamedata\\w.ogg").loose;
		check(b.disk.writer_known && !b.disk.writer, what + ": the field is 0 when it is closed: " + end.mount());
		// Nobody is kept from writing for longer than a look takes.
		HANDLE again = INVALID_HANDLE_VALUE;
		for (int i = 0; i < 100 && again == INVALID_HANDLE_VALUE; ++i, Sleep(1)) again = CreateFileA(full.c_str(), GENERIC_WRITE, 7, nullptr, OPEN_EXISTING, 0, nullptr);
		check(again != INVALID_HANDLE_VALUE, what + ": it can be opened for writing");
		CloseHandle(again);
		check(stops(scan), what + ": Stop");
	}
}

// What the lines tell about an archive whose path leads to another file than the one that is open.
static void path_of_archive()
{
	SMake a;
	a.file("a", noise(100));
	CreateDirectoryA(path("p1").c_str(), nullptr);
	CreateDirectoryA(path("p2").c_str(), nullptr);
	save("p1\\x.db0", a.finish());
	save("p2\\x.db0", a.finish());
	shell("mklink /J \"" + path("link") + "\" \"" + path("p1") + "\"");
	SScanned s;
	s.archive("link\\x.db0");
	s.run("an archive behind a link");
	const auto line = [](const std::string& mount) { SMountLine v, found = SMountLine(); CMountReader r(mount.data(), mount.size()); while (r.Next(v)) if (v.kind == ML_ARCHIVE) found = v; return found; };
	SMountLine v = line(s.out.mount());
	check(v.archive.same_known && v.archive.same, "the path leads to the open file");
	SOut one, two, three;
	s.scan.Give(SA_SNAPSHOT, 1, one);
	check(line(one.mount()).kind == ML_UNKNOWN, "no line without a change");
	shell("rmdir \"" + path("link") + "\"");
	s.scan.Give(SA_SNAPSHOT, 1, two);
	v = line(two.mount());
	check(v.kind == ML_ARCHIVE && v.archive.same_known && !v.archive.same, "the path leads nowhere: " + two.mount());
	shell("mklink /J \"" + path("link") + "\" \"" + path("p2") + "\"");
	s.scan.Give(SA_TAKE_END, 1, three);
	v = line(three.mount());
	check(v.kind == ML_ARCHIVE && v.archive.same_known && !v.archive.same && v.archive.index == 0, "the path leads to another file: " + three.mount());
	shell("rmdir \"" + path("link") + "\"");
}

// One loose file is hashed at most 1 + kFileScanAgain times; the lines go on telling of it.
static void changes_often()
{
	const char* const name = "gamedata\\often.ogg";
	save(name, bytes("0"));
	SScanned s;
	s.in.Loose(name, 1, 1);
	s.run("a file that changes often");
	CScanInput more;
	folders(more);
	for (uint32_t i = 1; i <= kFileScanAgain + 4u; ++i)
	{
		save(name, bytes(std::string(i + 1, 'x')));
		more.Again();
		more.Loose(name, i + 1, i + 1);
		s.scan.More(&more);
		for (int k = 0; k < 1000 && !s.scan.MoreFree(); ++k) Sleep(5);
		check(s.scan.MoreFree() && wait_done(s.scan, 10000), "a later input is taken");
	}
	save(name, bytes("the last one"));
	Sleep(6000);		// longer than one round of the looks behind the end
	s.scan.Give(SA_BEAT, 6000000, s.out);
	eq(s.out.count(SI_LOOSE), 1 + kFileScanAgain, "LOOSE items of a file that changes often");
	SOut end;
	s.scan.Give(SA_TAKE_END, 7000000, end);
	check(loose_line(end.mount(), name).loose.disk.size == 12, "the end tells of it: " + end.mount());
}

// A configuration that is changed twice before the texts go into the stream: each text finds the hash that it was read with.
static void texts_that_change()
{
	const char* const name = "gamedata\\config\\system.ltx";
	SMake a;
	a.file("config\\system.ltx", bytes("[stock]"));
	save("gamedata.db0", a.finish());
	save(name, bytes("[one]"));
	SScanned s;
	s.archive("gamedata.db0");
	s.in.Loose(name, 5, 1);
	s.run("a configuration that changes");
	CScanInput more;
	folders(more);
	for (const char* text : { "[two] ", "[three] " })
	{
		save(name, bytes(text));
		more.Again();
		more.Loose(name, (uint32_t)strlen(text), (uint32_t)strlen(text));
		s.scan.More(&more);
		for (int k = 0; k < 1000 && !s.scan.MoreFree(); ++k) Sleep(5);
		check(s.scan.MoreFree() && wait_done(s.scan, 10000), "it is taken");
		s.scan.Give(SA_BEAT, 1, s.out);
	}
	const std::vector<std::string> all = belongs(s.out.sorted(), "changing texts");
	SOut second;			// has all of it at once
	s.scan.Give(SA_TAKE_START, 0, second);
	const std::vector<std::string> again = belongs(second, "changing texts, the second take");
	check(again.size() >= all.size() && std::equal(all.begin(), all.end(), again.begin()), "the second take has the same");
	// The looks behind the end may see a file before the later list comes, so there can be more than three.
	const std::string want[] = { "[one]", "[two] ", "[three] " };
	size_t at = 0;
	for (const std::string& one : all)
	{
		const size_t end = one.rfind(" | ");
		const std::string text = one.substr(end + 3);
		check(one.substr(end - 32, 32) == std::string((const char*)hash_of(bytes(text)).b, 32), "the hash is that of the text: " + text);
		if (at < 3 && text == want[at]) ++at;
	}
	check(at == 3, "all three texts in order: " + std::to_string(all.size()));
}

// A program that has a file open for writing for a moment now and then: lines, no new hash, and a change is still hashed afterwards.
static void writers_come_and_go()
{
	const char* const name = "gamedata\\open.ogg";
	save(name, bytes("SOUND"));
	SScanned s;
	s.in.Loose(name, 5, 1);
	s.run("a file that is opened often");
	const size_t before = s.out.count(SI_LOOSE);
	for (int i = 0; i < 2; ++i)
	{
		HANDLE w = INVALID_HANDLE_VALUE;
		for (int k = 0; k < 100 && w == INVALID_HANDLE_VALUE; ++k, Sleep(1)) w = CreateFileA(path(name).c_str(), GENERIC_READ | GENERIC_WRITE, 7, nullptr, OPEN_EXISTING, 0, nullptr);
		check(w != INVALID_HANDLE_VALUE, "open for writing");
		const size_t mounts = s.out.mounts();
		for (int k = 0; k < 120 && s.out.mounts() == mounts; ++k) { Sleep(100); s.scan.Give(SA_BEAT, 1, s.out); }
		check(loose_line(s.out.mount(mounts), name).loose.disk.writer, "a line tells of the writer");
		CloseHandle(w);
		for (int k = 0; k < 120 && s.out.mounts() == mounts + 1; ++k) { Sleep(100); s.scan.Give(SA_BEAT, 1, s.out); }
		check(s.out.mounts() == mounts + 2 && !loose_line(s.out.mount(mounts + 1), name).loose.disk.writer, "and one that he is gone");
	}
	eq(s.out.count(SI_LOOSE), before, "the file is not hashed for that");
	save(name, bytes("OTHER SOUND"));
	for (int k = 0; k < 120 && s.out.count(SI_LOOSE) == before; ++k) { Sleep(100); s.scan.Give(SA_BEAT, 1, s.out); }
	check(!memcmp(s.out.loose()[name].first.hash.b, hash_of(bytes("OTHER SOUND")).b, 32), "a change is hashed");
}

// An archive of 'mib' MiB of zeros in one entry that is stored as it is; the file takes no time to write.
static void large_archive(const std::string& name, uint32_t mib)
{
	SMake m;
	m.row("large", 8, mib << 20, mib << 20);
	const uint32_t head[2] = { 0, mib << 20 }, behind[2] = { 1, (uint32_t)m.table.size() };
	const HANDLE h = CreateFileA(path(name).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
	DWORD n;
	DeviceIoControl(h, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &n, nullptr);
	WriteFile(h, head, 8, &n, nullptr);
	LARGE_INTEGER at;
	at.QuadPart = 8 + ((int64_t)mib << 20);
	SetFilePointerEx(h, at, nullptr, FILE_BEGIN);
	WriteFile(h, behind, 8, &n, nullptr);
	check(WriteFile(h, m.table.data(), (DWORD)m.table.size(), &n, nullptr) != 0, "write " + name);
	CloseHandle(h);
}

// 0: very low, that of the background mode; 2: normal.
static int io_priority(void* thread)
{
	typedef long (NTAPI* Fn)(HANDLE, int, void*, ULONG, ULONG*);
	static const Fn query = (Fn)(void*)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryInformationThread");
	ULONG v = 99, n;
	return query && query(thread, 22, &v, sizeof(v), &n) >= 0 ? (int)v : -1;
}

struct SBusy
{
	volatile bool on = true;
	std::vector<HANDLE> threads;
	SBusy()
	{
		SYSTEM_INFO info;
		GetSystemInfo(&info);
		for (DWORD i = 0; i < 4 * info.dwNumberOfProcessors; ++i)
			threads.push_back(CreateThread(nullptr, 0, [](void* p) -> DWORD { while (((SBusy*)p)->on) {} return 0; }, this, 0, nullptr));
	}
	~SBusy()
	{
		on = false;
		for (HANDLE h : threads) { WaitForSingleObject(h, 10000); CloseHandle(h); }
	}
};

// A PC without free time. The times are shorter here than in the game: 1.5 s until the trickle, a step in 100 ms.
static void full_pc()
{
	large_archive("gamedata.db0", 1000);
	SScanned s;
	s.archive("gamedata.db0");
	s.scan.Times(1500, 100);
	check(s.scan.Start(&s.in, unpack, level), "Start");
	s.scan.Hold(true);
	g_level = true;			// at most 40 steps a second
	s.scan.Go();
	s.scan.Give(SA_TAKE_START, 0, s.out);
	SSealedScan v;
	for (int i = 0; i < 400; ++i) { s.scan.Progress(v); if (v.state == SCAN_RUNS && v.extents) break; Sleep(5); }
	check(v.state == SCAN_RUNS, "the scan runs");
	Sleep(1700);
	s.scan.Give(SA_BEAT, 1, s.out);
	check(s.out.scan().waits == SCW_HELD && !s.out.scan().trickles, "held by the test: SCAN says so, and nothing else");

	const int priority = GetThreadPriority(GetCurrentThread());
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
	const auto look = [&] { s.scan.Give(SA_BEAT, 1, s.out); return v = s.out.scan(); };
	{
		SBusy busy;
		Sleep(200);
		s.scan.Hold(false);
		bool waited = false;
		DWORD start = GetTickCount();
		while (GetTickCount() - start < 40000 && !look().trickles && v.state == SCAN_RUNS) { waited = waited || (v.waits & SCW_PROCESSOR); Sleep(250); }
		const DWORD after = GetTickCount() - start;
		check(v.trickles && (waited || (v.waits & SCW_PROCESSOR)), "it nearly stands still for want of processor time, and trickles");
		check((look().waits & SCW_HELD) != 0, "that it was held stays");
		Sleep(1000);		// it leaves the background mode with its next step
		const uint32_t first = look().steps;
		const int io = io_priority(s.scan.Thread());
		start = GetTickCount();
		Sleep(5000);
		const DWORD ms = GetTickCount() - start;
		const uint32_t steps = look().steps - first;
		printf("full PC: trickle after %u ms, then %u steps in %u ms\n", (unsigned)after, steps, (unsigned)ms);
		check(v.trickles && steps >= 10 && steps <= ms / 100 + 5, "one step in 100 ms: " + std::to_string(steps) + " in " + std::to_string(ms));
		check(io == 2 && GetThreadPriority(s.scan.Thread()) == THREAD_PRIORITY_NORMAL, "out of the background mode: " + std::to_string(io));
		eq(s.scan.Trickles(), 1, "it does not go back while the PC is full");
	}
	SetThreadPriority(GetCurrentThread(), priority);
	const DWORD start = GetTickCount();
	while (GetTickCount() - start < 30000 && look().trickles && v.state == SCAN_RUNS) Sleep(100);
	check(!v.trickles && v.state == SCAN_RUNS, "with time again it goes back before the end");
	Sleep(300);
	eq(io_priority(s.scan.Thread()), 0, "in the background mode again");
	// Other work of the PC may slow it down for a while. At the pace of a trickle it would need more than three seconds for them.
	uint32_t most = 0;
	for (int i = 0; i < 15 && v.state != SCAN_DONE && most <= 30; ++i) { const uint32_t from = look().steps; Sleep(2000); most = std::max(most, look().steps - from); }
	check(v.state == SCAN_DONE || most > 30, "and it is as fast as before: " + std::to_string(most));
	g_level = false;
	check(wait_done(s.scan, 60000), "it ends");
	look();
	check(!v.trickles && v.waits == SCW_HELD && s.out.archive(0).status == ARC_OK && !s.out.archive(0).unreadable, "and is as before");
}

// The coder of the engine (xrCore/LzHuf.cpp) with tokens that the test chooses, and the scrambler.
struct SCoder
{
	enum { kN = 4096, kF = 60, kTh = 2, kNC = 256 - kTh + kF, kT = kNC * 2 - 1, kR = kT - 1 };
	unsigned freq[kT + 1];
	int prnt[kT + kNC + 1], son[kT];
	Bytes out;
	unsigned buf = 0, len = 0;
	explicit SCoder(uint32_t size)
	{
		for (int i = 0; i < 4; ++i) out.push_back((uint8_t)(size >> 8 * i));
		int i, j;
		for (i = 0; i < kNC; i++) { freq[i] = 1; son[i] = i + kT; prnt[i + kT] = i; }
		for (i = 0, j = kNC; j <= kR; i += 2, j++) { freq[j] = freq[i] + freq[i + 1]; son[j] = i; prnt[i] = prnt[i + 1] = j; }
		freq[kT] = 0xffff;
		prnt[kR] = 0;
	}
	void bit(int b) { buf = buf << 1 | b; if (++len == 8) { out.push_back((uint8_t)buf); buf = len = 0; } }
	void bits(unsigned v, int n) { while (n--) bit(v >> n & 1); }
	void token(int c)
	{
		std::vector<int> way;
		int k = prnt[c + kT];
		do { way.push_back(k & 1); k = prnt[k]; } while (k != kR);
		for (size_t i = way.size(); i--;) bit(way[i]);
		int i, j, l;
		c = prnt[c + kT];
		do {
			k = ++freq[c];
			if ((unsigned)k > freq[l = c + 1]) {
				while ((unsigned)k > freq[++l]) {}
				l--;
				freq[c] = freq[l];
				freq[l] = k;
				i = son[c]; prnt[i] = l; if (i < kT) prnt[i + 1] = l;
				j = son[l]; son[l] = i; prnt[j] = c; if (j < kT) prnt[j + 1] = c;
				son[c] = j;
				c = l;
			}
		} while ((c = prnt[c]) != 0);
	}
	void far_match(int length, unsigned back)		// back: 63 * 64 or more
	{
		token(255 - kTh + length);
		bits(0xFF, 8);
		bits(back & 63, 6);
	}
	Bytes done() { while (len) bit(0); return out; }
};
static Bytes scrambled(const Bytes& b)
{
	Bytes out(b.size());
	for (int v = 0; v < 256; ++v)
	{
		Bytes t(b.size(), (uint8_t)v);
		ArchiveUnscramble(t.data(), t.size());
		for (size_t i = 0; i < b.size(); ++i) if (t[i] == b[i]) out[i] = (uint8_t)v;
	}
	return out;
}

// A table that takes three bytes from what the table of the archive before it has left in the window of the engine's decoder.
static void stale_window()
{
	const Bytes one = text(5000), two = noise(5000);
	Bytes codes[2];
	for (int kind = 0; kind < 2; ++kind)
	{
		SMake a;
		const uint32_t first = a.put(one);
		a.put(Bytes(0x2008 - a.data.size()));
		const uint32_t second = a.put(two);
		a.row("textures\\wall.dds", kind ? second : first, 5000, 5000);		// 35 bytes; its last field begins at 31
		SCoder c((uint32_t)a.table.size());
		for (size_t i = 0; i < a.table.size();)
			if (kind && i == 32) { c.far_match(3, 4095); i += 3; }
			else c.token(a.table[i++]);
		codes[kind] = c.done();
		const Bytes t = scrambled(codes[kind]);
		Bytes all = a.data;
		const uint32_t n0 = (uint32_t)a.data.size() - 8, head[2] = { 0x80000001u, (uint32_t)t.size() };
		memcpy(&all[4], &n0, 4);
		all.insert(all.end(), (const uint8_t*)head, (const uint8_t*)head + 8);
		all.insert(all.end(), t.begin(), t.end());
		save("gamedata.db0", all);
		SScanned s;
		s.archive("gamedata.db0");
		s.run("a table and the one before it");
		const SSealedArchive v = s.out.archive(0);
		check(v.status == (kind ? ARC_DAMAGED : ARC_OK) && v.rows == 1 && (memcmp(v.root.b, hash_of(all).b, 32) != 0) == !kind, "a table that takes bytes of another one is damaged: " + std::to_string(v.status));
	}
	for (int kind = 0; kind < 2; ++kind)
	{
		uint8_t* out;
		size_t n;
		bool cut = false;
		const bool plain = LzhufDecode(codes[kind].data(), codes[kind].size(), &out, &n);
		check(plain == !kind, "without 'cut' it is refused");
		free(out);
		Bytes results[2];
		for (Bytes& result : results)
		{
			// Something else in the blocks of the heap.
			SCoder other(4000);
			for (int i = 0; i < 4000; ++i) other.token(rnd() & 255);
			const Bytes z = other.done();
			if (check(LzhufDecode(z.data(), z.size(), &out, &n), "another stream")) free(out);
			check(LzhufDecode(codes[kind].data(), codes[kind].size(), &out, &n, 1 << 20, nullptr, &cut) && cut == (kind != 0), "with it, it is told");
			result.assign(out, out + n);
			free(out);
		}
		check(results[0] == results[1], "the same result after other streams");
	}
}

struct SCount : IArchiveSource
{
	const Bytes& b;
	uint32_t reads = 0, most;
	SCount(const Bytes& bytes, uint32_t limit) : b(bytes), most(limit) {}
	uint64_t Size() override { return b.size(); }
	bool ReadAt(uint64_t at, void* p, uint32_t n) override { if (++reads > most) return false; memcpy(p, &b[(size_t)at], n); return true; }
};

// More empty chunks in front of the table than the ledger accepts, and walks that never end.
static void chunks_in_front()
{
	SMake m;
	const Bytes own = noise(3000);
	const uint32_t front = ((1u << 20) + 1) * 8;
	m.data.insert(m.data.end(), own.begin(), own.end());
	m.row("config\\creatures\\actor.ltx", 8 + front, 3000, 3000);
	const Bytes rest = m.finish();
	Bytes all(front);
	all.insert(all.end(), rest.begin(), rest.end());
	save("gamedata.db0", all);
	CreateDirectoryA(path("gamedata\\config\\creatures").c_str(), nullptr);
	save("gamedata\\config\\creatures\\actor.ltx", noise(3000));
	{
		SScanned s;
		s.archive("gamedata.db0");
		s.in.Loose("gamedata\\config\\creatures\\actor.ltx", 3000, 1);
		s.run("many chunks");
		const SSealedArchive v = s.out.archive(0);
		check(v.status == ARC_OK && v.rows == 1 && v.extents == 1 && (s.out.loose().begin()->second.first.flags & LOF_HIDES), "a table behind a million chunks: status " + std::to_string(v.status));
	}
	STableChunk chunk;
	bool cut;
	SCount count(all, 5000);
	check(ArchiveFindTable(count, chunk, &cut) && count.reads < 2100, "with few reads: " + std::to_string(count.reads));
	SCount limit(all, 1 << 30);
	check(!ArchiveFindTable(limit, chunk), "the ledger has its limit");
	// Forward by k chunks, then back to the first one or into the middle.
	for (uint32_t k : { 0u, 1u, 5u, 1000u })
	{
		Bytes ring(8 * (k + 1) + 64);
		const uint32_t head[2] = { 7, 0u - 8 * (k + 1) };
		memcpy(&ring[8 * k], head, 8);
		SCount round(ring, 100000);
		check(!ArchiveFindTable(round, chunk, &cut) && round.reads < 100000, "a walk that comes to the same place again ends: " + std::to_string(round.reads));
	}
}

// Which files get lines, and what comes before the archives.
static void order_of_files()
{
	SMake a;
	a.file("config\\creatures\\actor.ltx", noise(3000));
	a.file("textures\\hidden.dds", noise(3000));
	save("gamedata.db0", a.finish());
	CreateDirectoryA(path("gamedata\\a").c_str(), nullptr);
	const Bytes changed = bytes("[actor]\r\n; petrov\r\nx = c:\\users\\somebody\\x.ltx\r\n");
	save("gamedata\\config\\creatures\\actor.ltx", changed);
	{	// The texts of new files have a room of their own: however many there are, a file that hides an entry keeps its place.
		SScanned s;
		s.archive("gamedata.db0");
		const uint32_t n = 20, size = 200 << 10;
		for (uint32_t i = 0; i < n; ++i)
		{
			const std::string name = "gamedata\\config\\flood" + std::to_string(i) + ".ltx";
			std::string text;		// in lines: a word without an end would be shortened
			while (text.size() < size) text += "key" + std::string(1, char('a' + i)) + " = 123456789 ; words\r\n";
			text.resize(size);
			save(name, bytes(text));
			s.in.Loose(name.c_str(), size, 1);
		}
		s.in.Loose("gamedata\\config\\creatures\\actor.ltx", (uint32_t)changed.size(), 1);
		s.run("many new texts", 120000);
		auto loose = s.out.loose();
		uint32_t with = 0;
		for (const auto& l : loose) with += l.second.first.flags == LOF_TEXT;
		eq(with, (uint32_t)kFileScanNewTexts / size, "texts of new files");
		check(loose.size() == n + 1 && loose["gamedata\\config\\creatures\\actor.ltx"].first.flags == (LOF_HIDES | LOF_TEXT), "every one has its hash, and the known one its text");
	}
	{	// More names than there are lines. What hides an entry has one all the same.
		SScanned s;
		s.archive("gamedata.db0");
		const uint32_t n = 45000;
		for (uint32_t i = 0; i < n; ++i) s.in.Loose(("gamedata\\a\\" + std::to_string(100000 + i) + (i & 1 ? ".ltx" : ".dds")).c_str(), 0, 1);
		s.in.Loose("gamedata\\config\\creatures\\actor.ltx", (uint32_t)changed.size(), 1);
		s.in.Loose("gamedata\\meshes\\a.ogf", 5, 1);
		s.in.Loose("gamedata\\textures\\hidden.dds", 5, 1);
		s.run("many names", 120000);
		const std::string mount = s.out.mount();
		uint32_t ltx = 0, dds = 0, at = 0, own = 0;
		SMountHead head = SMountHead();
		CMountReader r(mount.data(), mount.size());
		SMountLine v;
		while (r.Next(v))
		{
			if (v.kind == ML_HEAD) head = v.head;
			if (v.kind != ML_LOOSE) continue;
			++at;
			const std::string name(v.loose.name, v.loose.name_n);
			if (name == "gamedata\\config\\creatures\\actor.ltx") own = at;
			else if (name.find("\\a\\") != std::string::npos) ++(name.find(".ltx") != std::string::npos ? ltx : dds);
		}
		check(own == 1 && ltx == n / 2, "the changed file has the first line, and every configuration has one: " + std::to_string(own) + ", " + std::to_string(ltx));
		check(ltx + dds + 3 == at && at <= (uint32_t)kSealedMostLoose && head.rest == n + 3 - at && !head.more && head.loose == at, "the others are counted: " + std::to_string(at) + ", " + std::to_string(head.rest));
		check(mount.find("\\meshes\\a.ogf\t") != std::string::npos && mount.find("\\hidden.dds\t") != std::string::npos, "shape, and what hides an entry");
		size_t early = 0, text_at = 0;
		for (size_t i = 0; i < s.out.items.size(); ++i)
		{
			early += s.out.items[i].first == SI_LOOSE && s.out.classes[i] == SC_LARGE;
			if (s.out.items[i].first == SI_LOOSETEXT) { text_at = i; check(s.out.classes[i] == SC_TEXT, "the class of a text"); }
		}
		check(early == (size_t)kSealedEarlyLoose && text_at, "so many come early: " + std::to_string(early));
		check(s.out.loose()["gamedata\\config\\creatures\\actor.ltx"].first.flags == (LOF_HIDES | LOF_TEXT), "its text");
		for (const auto& i : s.out.items)
		{
			SSealedLooseText t;
			if (i.first == SI_LOOSETEXT && Decode(i.second.data(), i.second.size(), t)) eq(t.changed, 2, "places that are not as in the file");
		}
		// A configuration that comes later still gets a line, a picture does not.
		CScanInput more;
		folders(more);
		save("gamedata\\config\\later.ltx", bytes("[later]"));
		for (uint32_t i = 0; i < n; ++i) more.Loose(("gamedata\\a\\" + std::to_string(100000 + i) + (i & 1 ? ".ltx" : ".dds")).c_str(), 0, 1);
		for (int i = 0; i < 100; ++i) more.Loose(("gamedata\\b\\" + std::to_string(i) + ".dds").c_str(), 0, 1);
		more.Loose("gamedata\\config\\later.ltx", 7, 1);
		s.scan.More(&more);
		for (int k = 0; k < 4000 && !s.scan.MoreFree(); ++k) Sleep(5);
		check(wait_done(s.scan, 20000), "the later list");
		s.scan.Give(SA_BEAT, 10000000, s.out);
		const std::string later = s.out.mount(s.out.mounts() - 1);
		check(lines_of(later, "loose").size() == 1 && later.find("later.ltx") != std::string::npos && head_of(later).rest == n + 101 - (at - 3) - 1, "only it: " + later.substr(0, 600));
	}
	{	// Large files and a level: they do not keep the archives waiting.
		save("gamedata.db1", a.finish());
		g_level = true;
		SScanned s;
		s.archive("gamedata.db0");
		s.archive("gamedata.db1");
		for (int i = 0; i < 12; ++i)
		{
			const std::string name = "gamedata\\a\\large" + std::to_string(i) + ".dds";
			large_archive(name, 60);
			s.in.Loose(name.c_str(), 60 << 20, 1);
		}
		s.scan.Start(&s.in, unpack, level);
		s.scan.Go();
		s.scan.Give(SA_TAKE_START, 0, s.out);
		for (int i = 0; i < 80 && s.out.count(SI_ARCHIVE) < 2; ++i) { Sleep(100); s.scan.Give(SA_BEAT, 1, s.out); }
		const SSealedScan v = s.out.scan();
		check(s.out.count(SI_ARCHIVE) == 2 && v.state == SCAN_RUNS && v.loose_done < 6 && v.loose == 12 && v.looked == 12, "both archives are done before the large files: " + std::to_string(v.loose_done));
		g_level = false;
		check(wait_done(s.scan, 200000), "all of them");
		s.scan.Give(SA_BEAT, 1, s.out);
		eq(s.out.count(SI_LOOSE), 12, "LOOSE of the large files");
	}
}

// Files that nothing in the archives knows of, as many as there are lines, do not take the places of those that hide an entry.
static void known_first()
{
	const char* const changed[] = { "config\\creatures\\actor.ltx", "levels\\l01\\level.geom", "shaders\\r2\\a.ps", "spawns\\all.spawn", "textures\\act.dds", "meshes\\stalker.ogf", "scripts\\a.script" };
	SMake a;
	for (const char* name : changed) a.file(name, noise(3000));
	a.file("textures\\later.dds", noise(100));
	save("gamedata.db0", a.finish());
	SScanned s;
	s.archive("gamedata.db0");
	const auto junk = [](CScanInput& to) { for (uint32_t i = 0; i < 40000; ++i) to.Loose(("gamedata\\config\\a\\" + std::to_string(i) + ".ltx").c_str(), 0, 1); };
	junk(s.in);
	for (const char* name : changed) s.in.Loose((std::string("gamedata\\") + name).c_str(), 3000, 1);
	s.run("40000 files of configuration", 120000);
	const std::string mount = s.out.mount();
	const auto loose = s.out.loose();
	for (const char* name : changed)
	{
		const std::string full = std::string("gamedata\\") + name;
		check(loose.count(full) && lines_of(mount, ("loose\t" + full + "\t").c_str()).size() == 1, "a line and a LOOSE: " + full);
		for (size_t i = 0; i < s.out.items.size(); ++i)
		{
			SSealedLoose v;
			if (s.out.items[i].first == SI_LOOSE && Decode(s.out.items[i].second.data(), s.out.items[i].second.size(), v) && full == std::string(v.name, v.name_n)) check(s.out.classes[i] == SC_LARGE, "early: " + full);
		}
	}
	eq(s.out.scan().loose, kSealedMostLoose - kSealedKeptKnown, "lines");
	// And one that comes later has a place too.
	CScanInput more;
	folders(more);
	junk(more);
	for (const char* name : changed) more.Loose((std::string("gamedata\\") + name).c_str(), 3000, 1);
	more.Loose("gamedata\\textures\\later.dds", 5, 1);
	s.scan.More(&more);
	for (int k = 0; k < 4000 && !s.scan.MoreFree(); ++k) Sleep(5);
	check(wait_done(s.scan, 20000), "the later list");
	s.scan.Give(SA_BEAT, 10000000, s.out);
	const std::string later = s.out.mount(s.out.mounts() - 1);
	check(lines_of(later, "loose").size() == 1 && later.find("later.dds") != std::string::npos, "only the one that hides an entry: " + later.substr(0, 600));
}

// One more archive whose names take all places: those of the files that hide an entry of the first one are kept, and they come early. The
// same with a configuration that includes as many names.
static void known_shared_out()
{
	const char* const changed[] = { "config\\creatures\\actor.ltx", "levels\\l01\\level.geom", "shaders\\r2\\a.ps", "spawns\\all.spawn", "textures\\act.dds", "meshes\\stalker.ogf", "scripts\\a.script" };
	const uint32_t n = 40000;
	const auto name = [](uint32_t i) { char s[64]; sprintf_s(s, "config\\a\\%05u.ltx", i); return std::string(s); };
	SMake a;
	for (const char* c : changed) a.file(c, noise(3000));
	save("gamedata.db0", a.finish());
	SMake b;
	b.put(noise(16));
	for (uint32_t i = 0; i < n; ++i) b.row(name(i).c_str(), 8, 4, 4);
	save("gamedata.db1", b.finish());
	std::string includes;
	for (uint32_t i = 0; i < n; ++i) { char s[64]; sprintf_s(s, "#include \"%05u.ltx\"\r\n", i); includes += s; }
	SMake c;
	c.file("config\\a\\all.ltx", bytes(includes));
	save("gamedata.db2", c.finish());
	for (int turn = 0; turn < 2; ++turn)
	{
		SScanned s;
		s.archive("gamedata.db0");
		s.archive(turn ? "gamedata.db2" : "gamedata.db1");
		for (uint32_t i = 0; i < n; ++i) s.in.Loose(("gamedata\\" + name(i)).c_str(), 0, 1);
		for (const char* f : changed) s.in.Loose((std::string("gamedata\\") + f).c_str(), 3000, 1);
		s.run("40000 known files", 120000);
		const std::string mount = s.out.mount();
		const auto loose = s.out.loose();
		for (const char* f : changed)
		{
			const std::string full = std::string("gamedata\\") + f;
			check(loose.count(full) && lines_of(mount, ("loose\t" + full + "\t").c_str()).size() == 1, "a line and a LOOSE beside known ones: " + full);
		}
		size_t at = 0;
		for (size_t i = 0; i < s.out.items.size(); ++i)
		{
			SSealedLoose v;
			if (s.out.items[i].first == SI_LOOSE && Decode(s.out.items[i].second.data(), s.out.items[i].second.size(), v) && std::string(v.name, v.name_n) == "gamedata\\config\\creatures\\actor.ltx") { at = i; check(s.out.classes[i] == SC_LARGE, "the configuration comes early"); }
		}
		check(at != 0, "its LOOSE");
		eq(s.out.scan().loose, kSealedMostLoose, "all places are used");
		eq(loose.size(), kSealedMostLoose, "as many LOOSE");
		eq(head_of(mount.substr(mount.find("\nmount\t") + 1)).rest, n + 7 - kSealedMostLoose, "the others are counted");
	}
}

// The writer thread asks while the scan's thread adds: what a take has got at any moment holds the LOOSE of every text.
static void texts_behind_loose()
{
	const uint32_t n = 3000;
	const auto name = [](uint32_t i) { return "config\\many\\" + std::to_string(i) + ".ltx"; };
	CreateDirectoryA(path("gamedata\\config\\many").c_str(), nullptr);
	SMake a;
	for (uint32_t i = 0; i < n; ++i) { a.file(name(i), noise(10)); save("gamedata\\" + name(i), bytes("[a]\r\nx = " + std::to_string(i))); }
	save("gamedata.db0", a.finish());
	uint32_t asked = 0, wrong = 0;
	for (int turn = 0; turn < 3; ++turn)
	{
		SScanned s;
		s.archive("gamedata.db0");
		for (uint32_t i = 0; i < n; ++i) s.in.Loose(("gamedata\\" + name(i)).c_str(), 10, 1);
		s.scan.Start(&s.in, unpack, level);
		s.scan.Go();
		for (bool done = false; !done;)
		{
			SSealedScan v;
			s.scan.Progress(v);
			done = v.state == SCAN_DONE;
			struct SCountTexts : IScanOut
			{
				std::map<std::string, int> loose;
				uint32_t early = 0, texts = 0, slow = 0;
				uint32_t Waiting() override { return 0; }
				bool ProbeValue(uint32_t, uint64_t&) override { return false; }
				bool Item(uint16_t type, const void* p, size_t size, ESealedClass) override
				{
					SSealedLoose l;
					SSealedLooseText t;
					if (type == SI_LOOSE && Decode((const uint8_t*)p, size, l) && l.flags & LOF_TEXT) ++loose[std::string(l.name, l.name_n)];
					if (type == SI_LOOSETEXT && Decode((const uint8_t*)p, size, t)) { if (!texts++) Sleep(slow); early += --loose[std::string(t.name, t.name_n)] < 0; }
					return true;
				}
			} out;
			out.slow = turn ? 0 : 20;		// a writer thread that is interrupted
			s.scan.Give(SA_TAKE_START, 0, out);
			++asked;
			wrong += out.early != 0;
			Sleep(1);
		}
		// A LOOSE that finds no room holds its text back.
		SOut small;
		small.room = 100000;
		s.scan.Give(SA_TAKE_START, 0, small);
		check(small.count(SI_LOOSE) && !small.count(SI_LOOSETEXT) && !small.refused, "the texts wait, and what comes again is not refused");
		// Nothing fits now. The last look at the files and the SCAN are made anew for every ask, so they are offered without a question before.
		small.room = 0;
		s.scan.Give(SA_SNAPSHOT, 1, small);
		std::string of;
		const auto tell = [&] { for (const auto& c : small.refused_of) if (c.first != SI_MOUNT && c.first != SI_SCAN) of += std::to_string(c.first) + ":" + std::to_string(c.second) + " "; };
		tell();
		check(of == "", "nor at a snapshot: the take goes on: " + of);
		s.scan.Give(SA_TAKE_END, 2, small);
		tell();
		check(of != "", "at the end it is " + of);
		small.room = ~(size_t)0;
		s.scan.Give(SA_BEAT, 1, small);
		rules(small, "in two parts");
		eq(small.count(SI_LOOSETEXT), n, "all texts");
	}
	check(asked > 20 && !wrong, "a text without its LOOSE in front: " + std::to_string(wrong) + " of " + std::to_string(asked));
}

// Extra archives with very many extents: theirs come at the end, those of the others do not wait. What is mostly holes is read last.
static void many_extents()
{
	SMake a;
	a.file("config\\actor.ltx", noise(100));
	for (int i = 0; i < 2000; ++i) a.file("t" + std::to_string(i), noise(3000));
	save("gamedata.db0", a.finish());
	SMake b;
	const Bytes four = noise(4);
	b.put(noise(400000));
	for (uint32_t i = 0; i < 90000; ++i) b.row(std::to_string(i), 8 + 4 * i, 4, 4);
	save("gamedata.db1", b.finish());
	large_archive("gamedata.db2", 3);		// a hole, smaller than the others
	SMake c;
	c.file("c", noise(5000000));
	save("gamedata.db3", c.finish());
	SScanned s;
	for (const char* name : { "gamedata.db0", "gamedata.db1", "gamedata.db2", "gamedata.db3" }) s.archive(name);
	s.run("many extents");
	std::string order;
	uint32_t late[4] = {}, early[4] = {};
	for (size_t i = 0; i < s.out.items.size(); ++i)
	{
		const Bytes& p = s.out.items[i].second;
		SSealedArchive v;
		SSealedExtents e;
		if (s.out.items[i].first == SI_ARCHIVE && Decode(p.data(), p.size(), v)) order += std::to_string(v.archive);
		if (s.out.items[i].first == SI_EXTENTS && Decode(p.data(), p.size(), e)) (s.out.classes[i] == SC_LATE ? late : early)[e.archive] += e.count;
	}
	check(order == "1302", "the order of the archives: " + order);
	check(early[0] == 2001 && !late[0] && late[1] == 90000 && !early[1] && early[2] == 1 && early[3] == 1, "the classes of the extents: " + std::to_string(early[0]) + ", " + std::to_string(late[1]));
}

// The name of the account is the word of a file of the game.
static void names_as_they_are()
{
	SMake a;
	a.file("config\\creatures\\actor.ltx", bytes("#include \"part_actor.ltx\"\r\n"));
	save("gamedata.db0", a.finish());
	save("gamedata\\config\\creatures\\actor.ltx", bytes("[a]"));
	save("gamedata\\config\\creatures\\part_actor.ltx", bytes("[b]"));
	save("gamedata\\config\\creatures\\actor.xml", bytes("[c]"));
	for (const char* user : { "actor", "creatures" })
	{
		SScanned s;
		SPrivacyNames names = SPrivacyNames();
		strcpy_s(names.user, user);
		s.in.Names(names);
		s.archive("gamedata.db0");
		s.in.Loose("gamedata\\config\\creatures\\actor.ltx", 3, 1);
		s.in.Loose("gamedata\\config\\creatures\\actor.xml", 3, 1);
		s.in.Loose("gamedata\\config\\creatures\\part_actor.ltx", 3, 1);
		s.run("the name of the account");
		const std::string mount = s.out.mount(), private_name = !strcmp(user, "actor") ? "gamedata\\config\\creatures\\%user%.xml" : "gamedata\\config\\%user%\\actor.xml";
		const auto loose = s.out.loose();
		for (const char* name : { "gamedata\\config\\creatures\\actor.ltx", "gamedata\\config\\creatures\\part_actor.ltx" })
			check(loose.count(name) && lines_of(mount, ("loose\t" + std::string(name) + "\t").c_str()).size() == 1, std::string(name) + " with the account " + user);
		check(loose.size() == 3 && loose.count(private_name) && lines_of(mount, ("loose\t" + private_name + "\t").c_str()).size() == 1, "another name: " + private_name);
		save("gamedata\\config\\creatures\\actor.xml", bytes("[c] "));
		save("gamedata\\config\\creatures\\actor.ltx", bytes("[a] "));
		SOut last;
		s.scan.Give(SA_TAKE_END, 1, last);
		const std::string end = last.mount(last.mounts() - 1);
		check(end.find(private_name) != std::string::npos && end.find("\\creatures\\actor.ltx\t") != std::string::npos, "the end: " + end);
	}
}

// A PC without free time on which a level loads again and again: the scan leaves the background mode all the same, as late as without loads. The
// times are 1/40 of those of the game: 1.5 s until the trickle, a load of 8 s (0.2 s here) in every 50 s, and one of 5 s in every 20 s.
static void full_pc_with_loads()
{
	large_archive("gamedata.db0", 1000);
	const DWORD_PTR all = [] { DWORD_PTR mine = 0, system = 0; GetProcessAffinityMask(GetCurrentProcess(), &mine, &system); return mine; }();
	SetProcessAffinityMask(GetCurrentProcess(), all & 0xC ? all & 0xC : all);		// the rest of the PC stays free
	const struct { DWORD every, lasts; } loads[] = { { 1250, 200 }, { 500, 125 } };
	for (const auto& load : loads) {
		SScanned s;
		s.archive("gamedata.db0");
		s.scan.Times(1500, 25);
		g_level = true;
		check(s.scan.Start(&s.in, unpack, level), "Start");
		s.scan.Go();
		s.scan.Give(SA_TAKE_START, 0, s.out);
		SSealedScan v;
		for (int i = 0; i < 400; ++i) { s.scan.Progress(v); if (v.state == SCAN_RUNS && v.extents) break; Sleep(5); }
		const int priority = GetThreadPriority(GetCurrentThread());
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
		DWORD after = 0, loaded = 0;
		{
			SBusy busy;
			const DWORD start = GetTickCount();
			DWORD beat = start, on_at = 0;
			bool on = false;
			while (!after && GetTickCount() - start < 15000) {
				const DWORD t = GetTickCount();
				const bool now = (t - start) % load.every >= load.every - load.lasts;
				if (now != on) {
					s.scan.Loading(on = now);
					if (on) on_at = t; else loaded += t - on_at;
				}
				if (int(t - beat) >= 0) {
					beat += 125;
					s.scan.Give(SA_BEAT, 1, s.out);
					if (s.out.scan().trickles) after = t - start;
				}
				Sleep(5);
			}
		}
		SetThreadPriority(GetCurrentThread(), priority);
		s.scan.Loading(false);
		const std::string what = "a load of " + std::to_string(load.lasts) + " ms in every " + std::to_string(load.every) + ": trickle after " + std::to_string(after) + " ms, " + std::to_string(loaded) + " of them loads";
		printf("full PC, %s\n", what.c_str());
		check(after >= 1400 + loaded && after < 10000, what);
		check(stops(s.scan), "Stop");
	}
	g_level = false;
	SetProcessAffinityMask(GetCurrentProcess(), all);
}

// A look at a thread that nobody has suspended costs a millisecond of work. It gives no processor away: on a full PC every such gift is some milliseconds long.
static void look_on_full_pc()
{
	const DWORD_PTR all = [] { DWORD_PTR mine = 0, system = 0; GetProcessAffinityMask(GetCurrentProcess(), &mine, &system); return mine; }();
	SetProcessAffinityMask(GetCurrentProcess(), all & 0xC ? all & 0xC : all);
	std::atomic<bool> end(false);
	std::thread other([&] { while (!end) Sleep(1); });
	const int priority = GetThreadPriority(GetCurrentThread());
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
	DWORD ms = 0;
	bool told = false;
	{
		SBusy busy;
		Sleep(100);
		const DWORD start = GetTickCount();
		for (int i = 0; i < 20; ++i) told |= StoppedFromOutside(other.native_handle());
		ms = GetTickCount() - start;
	}
	SetThreadPriority(GetCurrentThread(), priority);
	SetProcessAffinityMask(GetCurrentProcess(), all);
	end = true;
	other.join();
	printf("full PC, twenty looks at a thread: %lu ms\n", ms);
	check(!told && ms < 200, "twenty looks at a thread on a full PC: " + std::to_string(ms) + " ms");
}

static void odd_moments()
{
	const uint64_t span = 5000000;
	COddMoment odd;
	check(!odd.Due(~0ull), "none is chosen");
	uint64_t least = span, most = 0;
	for (uint64_t k = 0; k < 2000; ++k)
	{
		const uint64_t from = k * span;
		odd.Choose(from, span);
		uint64_t a = from, b = from + span;		// the moment lies behind a and not behind b
		check(!odd.Due(a), "not at the begin of the span");
		while (b - a > 1000) { COddMoment copy = odd; const uint64_t m = a + (b - a) / 2; (copy.Due(m) ? b : a) = m; }
		check(odd.Due(b) && !odd.Due(b + span), "once in the span");
		least = std::min(least, b - from);
		most = std::max(most, b - from);
	}
	check(least < span / 50 && most > span - span / 50, "anywhere in it: " + std::to_string(least) + " to " + std::to_string(most));
}

// The timer's split table: whatever the account is called, and whether an archive has the name or not.
static void split_table()
{
	SMake a;
	a.file("config\\system.ltx", bytes("[a]"));
	save("gamedata.db0", a.finish());
	const char* const places[] = { "gamedata\\speedrun\\timer.ltx", "gamedata\\config\\speedrun\\timer.ltx", "gamedata\\config\\timer.ltx" };
	const char* const others[] = { "gamedata\\timer.ltx", "gamedata\\config\\speedrun\\timer.xml", "gamedata\\config\\old\\timer.ltx", "gamedata\\config\\speedrun\\old\\timer.ltx" };
	for (const char* s : { "gamedata\\speedrun", "gamedata\\config\\speedrun", "gamedata\\config\\old", "gamedata\\config\\speedrun\\old" })
		CreateDirectoryA(path(s).c_str(), nullptr);
	for (const char* user : { "timer", "speedrun", "config" }) {
		SScanned s;
		SPrivacyNames names = SPrivacyNames();
		strcpy_s(names.user, user);
		s.in.Names(names);
		s.archive("gamedata.db0");
		for (const char* name : places) { save(name, bytes("[a]")); s.in.Loose(name, 3, 1); }
		for (const char* name : others) { save(name, bytes("[a]")); s.in.Loose(name, 3, 1); }
		s.run("the split table");
		const std::string mount = s.out.mount();
		const auto loose = s.out.loose();
		for (const char* name : places)
			check(loose.count(name) && lines_of(mount, ("loose\t" + std::string(name) + "\t").c_str()).size() == 1, std::string(name) + " with the account " + user);
		for (const char* name : others)
			check(!strstr(name, user) || !loose.count(name), std::string(name) + " is no place of the timer, with the account " + user);
	}
	for (const char* name : places) DeleteFileA(path(name).c_str());
	for (const char* name : others) DeleteFileA(path(name).c_str());
	// An fsgame.ltx that keeps the configuration in a folder with the name of the account.
	CreateDirectoryA(path("mod_johndoe").c_str(), nullptr);
	CreateDirectoryA(path("mod_johndoe\\config").c_str(), nullptr);
	SScanned s;
	SPrivacyNames names = SPrivacyNames();
	strcpy_s(names.user, "johndoe");
	s.in.Names(names);
	s.in.Alias("$game_config$", 1, "mod_johndoe\\config\\", "$fs_root$");
	s.archive("gamedata.db0");
	const char* const mine = "mod_johndoe\\config\\timer.ltx";
	save(mine, bytes("[a]"));
	s.in.Loose(mine, 3, 1);
	s.run("a folder with the name of the account");
	const std::string mount = s.out.mount();
	check(s.out.loose().count("mod_%user%\\config\\timer.ltx") && mount.find("johndoe") == std::string::npos, "the name of the account is masked: " + mount);
	DeleteFileA(path(mine).c_str());
	RemoveDirectoryA(path("mod_johndoe\\config").c_str());
	RemoveDirectoryA(path("mod_johndoe").c_str());
}

// The last field of a loose line: an archive that came later has taken the row of the table over.
static void taken_over()
{
	SMake a;
	a.file("one.ogg", bytes("ARCHIVE"));
	save("gamedata.db0", a.finish());
	save("gamedata\\one.ogg", bytes("ONE"));
	save("gamedata\\two.ogg", bytes("TWO"));
	SScanned s;
	s.archive("gamedata.db0");
	s.in.Loose("gamedata\\one.ogg", 3, 1, false);
	s.in.Loose("gamedata\\two.ogg", 3, 1);
	s.run("rows that are taken over");
	check(!loose_line(s.out.mount(), "gamedata\\one.ogg").loose.used && loose_line(s.out.mount(), "gamedata\\two.ogg").loose.used, "the field at the start: " + s.out.mount());
	CScanInput more;
	folders(more);
	more.Loose("gamedata\\one.ogg", 3, 1);
	more.Loose("gamedata\\two.ogg", 3, 1, false);
	check(more.Mark() != s.in.Mark(), "it is another list");
	s.scan.More(&more);
	for (int k = 0; k < 1000 && !s.scan.MoreFree(); ++k) Sleep(5);
	check(wait_done(s.scan, 5000), "it is taken");
	s.scan.Give(SA_BEAT, 1, s.out);
	const std::string later = s.out.mount(1);
	check(loose_line(later, "gamedata\\one.ogg").loose.used && lines_of(later, "loose").size() == 2 && !loose_line(later, "gamedata\\two.ogg").loose.used, "later: " + later);
	eq(s.out.count(SI_LOOSE), 2, "no new hash for that");
	SOut end;
	s.scan.Give(SA_TAKE_END, 2, end);
	check(lines_of(end.mount(), "loose").size() == 2, "the end tells it too");
}

// The other program: an oplock that it does not give back. Null: refused.
struct SOplock
{
	HANDLE h, event;
	OVERLAPPED o;
	explicit SOplock(const std::string& name, DWORD share = 7) : o()
	{
		h = CreateFileA(name.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
		event = o.hEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
		DWORD n = 0;
		check(!DeviceIoControl(h, FSCTL_REQUEST_BATCH_OPLOCK, nullptr, 0, nullptr, 0, &n, &o) && GetLastError() == ERROR_IO_PENDING, "an oplock on " + name);
	}
	void give_back() { if (h) CloseHandle(h); h = nullptr; }
	~SOplock() { give_back(); CloseHandle(event); }
};

static void oplocks()
{
	SMake a;
	a.file("config\\system.ltx", noise(1000));
	save("gamedata.db0", a.finish());
	const char* const names[] = { "gamedata\\config\\held.ltx", "gamedata\\config\\free.ltx" };
	for (const char* name : names) save(name, bytes("[x]"));
	SOplock held(path(names[0]));
	SScanned s;
	s.archive("gamedata.db0");
	for (const char* name : names) s.in.Loose(name, 3, 1);
	s.scan.Start(&s.in, unpack, level);
	s.scan.Go();
	s.scan.Give(SA_TAKE_START, 0, s.out);
	check(wait_done(s.scan, 15000), "an oplock does not hold the scan up");
	s.scan.Give(SA_BEAT, 1, s.out);
	auto loose = s.out.loose();
	check(s.out.archive(0).status == ARC_OK && loose[names[1]].first.status == LOS_OK && loose[names[0]].first.status == LOS_NOT_READABLE && (loose[names[0]].first.flags & LOF_HELD), "the file is told as held");
	check(!loose_line(s.out.mount(), names[0]).loose.disk.writer_known && loose_line(s.out.mount(), names[0]).loose.disk.size == 3 && loose_line(s.out.mount(), names[1]).loose.disk.writer_known, "its line: " + s.out.mount());
	{	// Taken behind the end of the scan, on the writer thread.
		SOplock second(path(names[1]));
		const DWORD start = GetTickCount();
		SOut end;
		s.scan.Give(SA_SNAPSHOT, 1, end);
		check(GetTickCount() - start < 2000, "the end does not wait: " + std::to_string(GetTickCount() - start));
		check(loose_line(end.mount(), names[1]).kind == ML_LOOSE && !loose_line(end.mount(), names[1]).loose.disk.writer_known, "and tells it: " + end.mount());
	}
	held.give_back();
	for (int i = 0; i < 120 && s.out.loose()[names[0]].first.status != LOS_OK; ++i) { Sleep(100); s.scan.Give(SA_BEAT, 1, s.out); }
	loose = s.out.loose();
	check(loose[names[0]].first.status == LOS_OK && !(loose[names[0]].first.flags & LOF_HELD) && !memcmp(loose[names[0]].first.hash.b, hash_of(bytes("[x]")).b, 32), "it is hashed when it is free");
}

// The open of the thread that writes the demo: a file that another program holds is none, and nobody waits for it.
static void open_to_read()
{
	const char* const name = "gamedata\\config\\read.ltx";
	save(name, bytes("[read]"));
	const std::string all = path(name);
	const std::wstring w(all.begin(), all.end());
	{
		const HANDLE h = OpenRead(w.c_str());
		char b[6];
		DWORD n = 0;
		check(h != INVALID_HANDLE_VALUE && ReadFile(h, b, 6, &n, nullptr) && n == 6 && !memcmp(b, "[read]", 6), "a file that is free");
		const HANDLE writes = CreateFileW(w.c_str(), GENERIC_READ | GENERIC_WRITE, 7, nullptr, OPEN_EXISTING, 0, nullptr);
		check(writes != INVALID_HANDLE_VALUE, "everybody may write to it meanwhile");
		const HANDLE beside = OpenRead(w.c_str());
		check(beside != INVALID_HANDLE_VALUE, "a file that somebody writes to");
		for (HANDLE x : { h, writes, beside }) CloseHandle(x);
	}
	{
		SOplock held(all);
		const DWORD start = GetTickCount();
		check(OpenRead(w.c_str()) == INVALID_HANDLE_VALUE && GetTickCount() - start < 500, "a file that another program holds: " + std::to_string(GetTickCount() - start) + " ms");
	}
	{
		// One budget for many of them.
		uint32_t budget = 2 * kOpenPatienceMs;
		const std::string other = path("gamedata\\config\\read2.ltx");
		save("gamedata\\config\\read2.ltx", bytes("[read]"));
		const std::wstring free_one(other.begin(), other.end());
		const auto opens = [&](const std::wstring& of) { const HANDLE h = OpenRead(of.c_str(), &budget); if (h != INVALID_HANDLE_VALUE) CloseHandle(h); return h != INVALID_HANDLE_VALUE; };
		SOplock held(all);
		int open = 0;
		DWORD start = GetTickCount();
		while (GetTickCount() - start < 600) open += opens(free_one);
		check(open && budget == 2 * kOpenPatienceMs, "files that nobody holds cost nothing: " + std::to_string(budget));
		check(!opens(w + L"x") && !opens(L"") && budget == 2 * kOpenPatienceMs, "a file that is not there costs nothing: " + std::to_string(budget));
		check(!opens(w) && budget >= kOpenPatienceMs - 20 && budget <= kOpenPatienceMs, "one costs its own time: " + std::to_string(budget));
		{
			SOplock second(other);
			std::thread gives([&] { WaitForSingleObject(second.event, 5000); second.give_back(); });
			check(opens(free_one) && budget > kOpenPatienceMs / 2, "one that is given back at once: " + std::to_string(budget));
			gives.join();
		}
		start = GetTickCount();
		for (int i = 0; i < 20; ++i) check(!opens(w), "a held file");
		check(!budget && GetTickCount() - start < kOpenPatienceMs + 100, "twenty of them: " + std::to_string(GetTickCount() - start) + " ms");
	}
	for (int i = 0; i < 5; ++i)
	{
		// One that gives it back as soon as Windows asks for it.
		SOplock held(all);
		std::thread gives([&] { WaitForSingleObject(held.event, 5000); held.give_back(); });
		const HANDLE h = OpenRead(w.c_str());
		gives.join();
		check(h != INVALID_HANDLE_VALUE, "a file that the other program gives back at once");
		CloseHandle(h);
	}
	{
		// A path that is longer than MAX_PATH.
		std::wstring deep = w.substr(0, w.rfind(L'\\'));
		std::vector<std::wstring> made;
		while (deep.size() < 330) { deep += L"\\" + std::wstring(60, L'd'); made.push_back(L"\\\\?\\" + deep); CreateDirectoryW(made.back().c_str(), nullptr); }
		const std::wstring file = deep + L"\\read.ltx";
		CopyFileW(w.c_str(), (L"\\\\?\\" + file).c_str(), FALSE);
		const HANDLE h = OpenRead(file.c_str());
		check(h != INVALID_HANDLE_VALUE, "a long path");
		CloseHandle(h);
		DeleteFileW((L"\\\\?\\" + file).c_str());
		while (made.size()) { RemoveDirectoryW(made.back().c_str()); made.pop_back(); }
	}
	HANDLE h = INVALID_HANDLE_VALUE;
	for (int i = 0; i < 100 && h == INVALID_HANDLE_VALUE; ++i, Sleep(10)) h = OpenRead(w.c_str());
	check(h != INVALID_HANDLE_VALUE, "and when it is free again");
	CloseHandle(h);
	const std::wstring folder = w.substr(0, w.rfind(L'\\'));
	check(OpenRead(folder.c_str()) == INVALID_HANDLE_VALUE && OpenRead((w + L"x").c_str()) == INVALID_HANDLE_VALUE, "a folder, and nothing");
}

// A page that the disk does not give ends the work and not the process. Every other fault stays one.
static void lost_pages()
{
	int at = 0;
	auto work = [&] { at = 1; RaiseException(EXCEPTION_IN_PAGE_ERROR, 0, 0, nullptr); at = 2; };
	check(!DiskGives(work) && at == 1, "a page is missing");
	auto fine = [&] { at = 3; };
	check(DiskGives(fine) && at == 3, "all are there");
	char to[4] = {};
	check(CopyView(to, "abc", 4) && !strcmp(to, "abc"), "a copy");
	bool other = false;
	auto fault = [&] { RaiseException(EXCEPTION_ACCESS_VIOLATION, 0, 0, nullptr); };
	struct SCall { static bool faults(void (*f)(void*), void* p) { __try { f(p); } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION) { return true; } return false; } };
	other = SCall::faults([](void* p) { DiskGives(*(decltype(fault)*)p); }, &fault);
	check(other, "another fault goes through");
}

// The events of this process that are not set and stay so when somebody sets them, as those that end the threads of the recorder are.
static std::vector<HANDLE> events()
{
	typedef LONG (WINAPI* Fn)(HANDLE, int, void*, ULONG, ULONG*);
	const Fn query = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryEvent");
	std::vector<HANDLE> all;
	for (uintptr_t h = 4; h < 8000; h += 4) { LONG v[2] = {}; if (query((HANDLE)h, 0, v, sizeof(v), nullptr) >= 0 && !v[0] && !v[1]) all.push_back((HANDLE)h); }
	return all;
}
static void set_new(const std::vector<HANDLE>& before)
{
	int n = 0;
	for (HANDLE h : events()) if (std::find(before.begin(), before.end(), h) == before.end()) { SetEvent(h); ++n; }
	check(n > 0, "one event at least is new");		// Windows may have made some as well
}

// Suspends a thread in turns of less than a millisecond, with nothing in between, for as long as it lives.
struct STurns
{
	std::atomic<bool> end;
	std::thread of;
	STurns(HANDLE thread, int off_us) : end(false), of([=] {
		LARGE_INTEGER f, a, b;
		QueryPerformanceFrequency(&f);
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
		while (!end)
		{
			SuspendThread(thread);
			QueryPerformanceCounter(&a);
			do { YieldProcessor(); QueryPerformanceCounter(&b); } while ((b.QuadPart - a.QuadPart) * 1000000 < off_us * f.QuadPart);
			ResumeThread(thread);
		}
	}) {}
	~STurns() { end = true; of.join(); }
};

// Somebody has suspended the thread of the scan, or ended it: SCAN says so for the rest of the process with the next beat, however often one comes.
// A suspended one goes on, and the scan comes to its end.
static void stopped_from_outside()
{
	large_archive("gamedata.db0", 100);
	const auto beat = [](SScanned& s, int ms) { Sleep(ms); s.scan.Give(SA_BEAT, 1, s.out); return s.out.scan(); };
	const auto begin = [](SScanned& s, const char* name = "gamedata.db0") {
		s.archive(name);
		g_level = true;
		check(s.scan.Start(&s.in, unpack, level), "Start");
		s.scan.Go();
		s.scan.Give(SA_TAKE_START, 0, s.out);
	};
	{
		SScanned s;
		begin(s);
		for (int i = 0; i < 50; ++i) check(!(beat(s, 20).waits & SCW_OUTSIDE), "nobody has stopped it");
		for (int i = 0; i < 3; ++i) SuspendThread(s.scan.Thread());
		check((beat(s, 100).waits & SCW_OUTSIDE) != 0, "the next beat tells it");
		g_level = false;
		check(wait_done(s.scan, 15000), "it goes on, although it was suspended three times");
		const SSealedScan v = beat(s, 100);
		check(v.state == SCAN_DONE && v.waits == SCW_OUTSIDE, "it stays behind the end: " + std::to_string(v.waits));
		SOut second;
		s.scan.Give(SA_TAKE_START, 0, second);
		s.scan.Give(SA_BEAT, 1, second);
		check((second.scan().waits & SCW_OUTSIDE) != 0, "and in the next take");
	}
	{
		// It runs for 10 ms of every second: it has processor time from one beat to the next.
		SScanned s;
		begin(s);
		std::atomic<bool> end(false);
		const HANDLE thread = s.scan.Thread();
		std::thread turns([&] { while (!end) { SuspendThread(thread); for (int i = 0; i < 100 && !end; ++i) Sleep(10); ResumeThread(thread); Sleep(10); } });
		int beats = 1;
		while (!(beat(s, 1300).waits & SCW_OUTSIDE) && beats < 10) ++beats;
		check(beats < 5, "short turns: told at beat " + std::to_string(beats));
		end = true;
		turns.join();
	}
	{
		SScanned s;
		begin(s);
		STurns turns(s.scan.Thread(), 400);
		int beats = 1;
		while (!(beat(s, 100).waits & SCW_OUTSIDE) && beats < 10) ++beats;
		check(beats < 5, "turns of 400 us: told at beat " + std::to_string(beats));
	}
	{
		// The event that ends the thread was set, but not by Stop.
		SScanned s;
		large_archive("event.db0", 5);
		const std::vector<HANDLE> before = events();
		begin(s, "event.db0");
		g_level = false;
		check(wait_done(s.scan, 15000) && !(beat(s, 100).waits & SCW_OUTSIDE), "a scan that is done");
		set_new(before);
		check(WaitForSingleObject(s.scan.Thread(), 5000) == WAIT_OBJECT_0 && (beat(s, 0).waits & SCW_OUTSIDE) != 0, "an end that Stop has not asked for");
	}
	{
		// The thread that asks has stood still as well, for longer than two beats.
		SScanned s;
		begin(s);
		beat(s, 100);
		SuspendThread(s.scan.Thread());
		check((beat(s, 10500).waits & SCW_OUTSIDE) != 0, "a beat that comes late");
	}
	{	// It runs around every beat and is suspended in between.
		SScanned s;
		s.archive("gamedata.db0");
		check(s.scan.Start(&s.in, unpack, level), "Start");
		s.scan.Go();
		s.scan.Give(SA_TAKE_START, 0, s.out);
		const HANDLE thread = s.scan.Thread();
		check(wait_done(s.scan, 15000) && !(beat(s, 0).waits & SCW_OUTSIDE), "a scan that is done");
		SuspendThread(thread);
		s.scan.Awake();
		check(!ResumeThread(thread), "a look between two beats wakes it");
		check((beat(s, 0).waits & SCW_OUTSIDE) != 0, "and the next beat tells it");
		check(stops(s.scan), "Stop");
	}
	{
		// Suspended for less than one look at it needs.
		SScanned s;
		begin(s);
		const HANDLE thread = s.scan.Thread();
		SuspendThread(thread);
		std::thread wakes([&] { Sleep(5); ResumeThread(thread); });
		check(!(beat(s, 0).waits & SCW_OUTSIDE), "a moment is not told");
		wakes.join();
		g_level = false;
		check(stops(s.scan), "Stop");
		check(!(beat(s, 0).waits & SCW_OUTSIDE), "the end that Stop asks for is none from outside");
	}
	{
		SScanned& s = *new SScanned;		// for good: the thread may have held anything
		large_archive("ended.db0", 5);
		begin(s, "ended.db0");
		g_level = false;
		check(wait_done(s.scan, 15000) && !(beat(s, 100).waits & SCW_OUTSIDE), "a scan that is done waits for work");
		TerminateThread(s.scan.Thread(), 0);
		WaitForSingleObject(s.scan.Thread(), 5000);
		check((beat(s, 100).waits & SCW_OUTSIDE) != 0, "a thread that was ended");
		check((beat(s, 100).waits & SCW_OUTSIDE) != 0, "and it stays");
	}
}

// The engine keeps 32 bits of the size of an archive. The scan takes the size from the file, so it finds the table where the engine does.
static void above_4_gib()
{
	SMake m;
	const Bytes one = noise(5000);
	m.row("config\\system.ltx", 8, 5000, 5000);
	const uint32_t first = 200u << 20;
	const uint32_t head[2] = { 0, first }, behind[2] = { 1, (uint32_t)m.table.size() };
	const char* const name = "gamedata.db0";
	const HANDLE h = CreateFileA(path(name).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
	DWORD n;
	check(DeviceIoControl(h, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &n, nullptr) != 0, "a sparse file");
	WriteFile(h, head, 8, &n, nullptr);
	WriteFile(h, one.data(), 5000, &n, nullptr);
	LARGE_INTEGER at;
	at.QuadPart = 8 + (int64_t)first;
	SetFilePointerEx(h, at, nullptr, FILE_BEGIN);
	WriteFile(h, behind, 8, &n, nullptr);
	WriteFile(h, m.table.data(), (DWORD)m.table.size(), &n, nullptr);
	at.QuadPart = (4ll << 30) + (100 << 20);
	SetFilePointerEx(h, at, nullptr, FILE_BEGIN);
	check(SetEndOfFile(h) != 0, "of more than 4 GiB");
	CloseHandle(h);
	SScanned s;
	s.handles.push_back(open_as_engine(name));
	s.in.Archive(name, s.handles.back(), (uint32_t)at.QuadPart, false);
	s.run("an archive above 4 GiB");
	const SSealedArchive v = s.out.archive(0);
	check(v.status == ARC_OK && v.size == (uint64_t)at.QuadPart && v.rows == 1 && !v.unreadable, "its table is found: status " + std::to_string(v.status) + ", size " + std::to_string(v.size));
	check(s.out.mount().find(std::to_string((uint64_t)at.QuadPart)) != std::string::npos, "MOUNT has the size of the file");
	DeleteFileA(path(name).c_str());
}

// Another program has it open and shares nothing, and closes it behind the end of the scan.
static void not_shared()
{
	SMake a;
	a.file("config\\system.ltx", noise(1000));
	save("gamedata.db0", a.finish());
	const char* const name = "gamedata\\config\\system.ltx";
	save(name, bytes("[changed]"));
	const HANDLE own = CreateFileA(path(name).c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
	SScanned s;
	s.archive("gamedata.db0");
	s.in.Loose(name, 9, 1);
	s.scan.Start(&s.in, unpack, level);
	s.scan.Go();
	s.scan.Give(SA_TAKE_START, 0, s.out);
	check(wait_done(s.scan, 15000), "the scan ends");
	Sleep(11000);		// two rounds
	s.scan.Give(SA_BEAT, 1, s.out);
	SSealedLoose v = s.out.loose()[name].first;
	check(s.out.count(SI_LOOSE) == 1 && v.status == LOS_NOT_READABLE && !(v.flags & LOF_HELD), "not readable, and not tried as long as it is open");
	CloseHandle(own);
	for (int i = 0; i < 120 && s.out.count(SI_LOOSE) < 2; ++i) { Sleep(100); s.scan.Give(SA_BEAT, 1, s.out); }
	const auto now_loose = s.out.loose()[name];
	check(now_loose.first.status == LOS_OK && now_loose.first.flags == (LOF_HIDES | LOF_TEXT) && now_loose.second == "[changed]" && !memcmp(now_loose.first.hash.b, hash_of(bytes("[changed]")).b, 32), "hash and text when it is closed");
	Sleep(6000);
	s.scan.Give(SA_BEAT, 1, s.out);
	eq(s.out.count(SI_LOOSE), 2, "once");
}

// The reason 'disk': the open of a second handle on an archive waits, because the handle that the scan was given has an oplock.
static void disk_that_waits()
{
	SMake a;
	a.file("a", noise(1000));
	save("gamedata.db0", a.finish());
	SOplock engine(path("gamedata.db0"), FILE_SHARE_READ);
	SScanned s;
	s.in.Archive("gamedata.db0", engine.h, size_of(engine.h), false);
	s.scan.Times(1500, 100);
	s.scan.Start(&s.in, unpack, level);
	s.scan.Go();
	s.scan.Give(SA_TAKE_START, 0, s.out);
	uint8_t waits = 0;
	for (int i = 0; i < 40 && !waits; ++i) { Sleep(100); s.scan.Give(SA_BEAT, 1, s.out); waits = s.out.scan().waits; }
	check(waits == SCW_DISK && s.out.scan().state == SCAN_RUNS, "an open that does not come back is told before anything was read: " + std::to_string(waits));
	engine.give_back();
	check(wait_done(s.scan, 10000), "it goes on");
	s.scan.Give(SA_BEAT, 1, s.out);
}

// Tables above those of a game wait behind everything else, and so do all behind the first one.
static void large_tables()
{
	SScanned s;
	for (int i = 0; i < 3; ++i)
	{
		SMake a;
		a.file("a", noise(100));
		while (i == 1 && a.table.size() < 2 << 20) a.row(std::string(200, 'n') + std::to_string(rnd()), 8, 1, 1);
		const std::string name = "gamedata.db" + std::to_string(i);
		save(name, a.finish());
		s.archive(name.c_str());
	}
	s.run("large tables");
	std::string classes;
	for (size_t i = 0; i < s.out.items.size(); ++i) if (s.out.items[i].first == SI_TABLE) classes += char('0' + s.out.classes[i]);
	check(classes == "277", "the classes of the tables: " + classes);
	// No room for a large one is no reason for the others to wait.
	SOut out;
	out.room = 1 << 20;
	s.scan.Give(SA_TAKE_START, 0, out);
	check(out.count(SI_TABLE) == 1 && out.count(SI_ARCHIVE) == 3 && out.count(SI_EXTENTS) == s.out.count(SI_EXTENTS), "the others are given");
}

// What the engine registers behind the start of the scan.
static void later_files()
{
	SMake a, b;
	a.file("config\\scripts\\logic.ltx", bytes("BBBB BBBB"));
	b.file("logic.ltx", bytes("AAAA AAAA"));
	save("gamedata.db0", a.finish());
	CreateDirectoryA(path("gamedata\\config\\scripts").c_str(), nullptr);
	save("gamedata\\config\\one.ltx", bytes("ONE"));
	save("gamedata\\config\\two.ltx", bytes("TWO"));
	SScanned s;
	s.archive("gamedata.db0");
	s.in.Loose("gamedata\\config\\one.ltx", 3, 100);
	s.run("before anything new");
	size_t mounts = s.out.mounts();
	CScanInput more;
	folders(more);
	check(s.scan.MoreFree(), "room for a later input");
	// Nothing new.
	more.Loose("gamedata\\config\\one.ltx", 3, 100);
	more.Loose("_appdata\\a.sav", 3, 100);
	check(more.Mark() == s.in.Mark(), "the same loose files");
	s.scan.Engine(1, true);
	SOut end;
	s.scan.Give(SA_SNAPSHOT, 1, end);
	check(head_of(end.mount()).behind && head_of(end.mount()).archives == 1, "the engine is ahead");
	s.scan.More(&more);
	for (int i = 0; i < 200 && !s.scan.MoreFree(); ++i) Sleep(10);
	check(s.scan.MoreFree() && wait_done(s.scan, 5000), "it is taken");
	s.scan.Engine(1, false);
	s.scan.Give(SA_BEAT, 1, s.out);
	eq(s.out.mounts(), mounts, "nothing new, no line");
	// An archive, a file, and a file that the engine has registered again.
	save("gamedata\\config\\scripts.dbz", b.finish());
	save("gamedata\\config\\one.ltx", bytes("ONE MORE"));
	more.Again();
	const HANDLE h = open_as_engine("gamedata\\config\\scripts.dbz");
	s.handles.push_back(h);
	more.Archive("gamedata\\config\\scripts.dbz", h, size_of(h), false);
	more.Loose("gamedata\\config\\one.ltx", 8, 200);
	more.Loose("gamedata\\config\\two.ltx", 3, 100);
	check(more.Mark() != s.in.Mark(), "other loose files");
	const uint64_t told = now();
	Sleep(100);
	s.scan.More(&more);
	s.scan.Engine(2, false);
	SSealedScan v;
	s.scan.Progress(v);
	check(v.state == SCAN_RUNS || s.scan.MoreFree(), "the scan runs again");
	for (int i = 0; i < 300 && s.out.archive(1).status == 99; ++i) { Sleep(10); s.scan.Give(SA_BEAT, 1, s.out); }
	check(wait_done(s.scan, 5000), "it ends again");
	s.scan.Give(SA_TAKE_END, 2, s.out);
	v = s.out.scan();
	check(v.state == SCAN_DONE && v.archives == 2 && v.archives_done == 2 && v.loose == 2 && v.loose_done == 2, "the counts");
	const std::string later = s.out.mount(mounts);
	check(head_of(later).kind == MNT_LATER && lines_of(later, "archive\t1\tgamedata\\config\\scripts.dbz\t").size() == 1 &&
		lines_of(later, "loose\tgamedata\\config\\one.ltx\t1\t8\t200\t8\t").size() == 1 && lines_of(later, "loose\tgamedata\\config\\two.ltx\t1\t3\t100\t3\t").size() == 1, "MOUNT later: " + later);
	SMountLine line;
	CMountReader r(later.data(), later.size());
	while (r.Next(line)) if (line.kind == ML_ARCHIVE) check(line.archive.noticed <= told && line.archive.noticed + 100000000 > told, "the time of a later archive");
	std::vector<uint8_t> status;
	Bytes digests;
	s.out.extents(1, status, digests);
	check(status.size() == 1 && !memcmp(&digests[0], hash_of(bytes("AAAA AAAA")).b, 8), "the digest of the later archive");
	check(!memcmp(s.out.loose()["gamedata\\config\\one.ltx"].first.hash.b, hash_of(bytes("ONE MORE")).b, 32) && s.out.loose().size() == 2, "the later loose files");
	eq(head_of(s.out.mount(s.out.mounts() - 1)).archives, 2, "archives at the end");
}

// Two lists of loose files for which a chain of multiplications that begins with a known value gives one result.
static void marks()
{
	CScanInput a, b, c;
	for (CScanInput* in : { &a, &b, &c })
	{
		folders(*in);
		in->Loose("gamedata\\config\\a.ltx", 100, 1700000000);
		in->Loose("gamedata\\config\\b.ltx", 100, 1700000000);
	}
	check(a.Mark() == c.Mark(), "the same list, the same mark");
	b.Loose("gamedata\\config\\system.ltx", 5000, 1700000400);
	b.Loose("gamedata\\z692031", 3716, 1692653204);
	check(a.Mark() != b.Mark(), "another list, another mark");
}

static void unpacker()
{
	const Bytes plain = text(70000);
	Bytes z(plain.size() + 5000), back(plain.size());
	z.resize(rtc_compress(z.data(), (unsigned)z.size(), plain.data(), (unsigned)plain.size()));
	check(unpack(z.data(), (uint32_t)z.size(), back.data(), (uint32_t)back.size()) && back == plain, "the unpacker of the engine");
	uint8_t* const page = (uint8_t*)VirtualAlloc(nullptr, 1 << 20, MEM_RESERVE, PAGE_NOACCESS);
	VirtualAlloc(page, 73728, MEM_COMMIT, PAGE_READWRITE);		// 18 pages, nothing behind them
	int good = 0;
	for (int i = 0; i < 20000; ++i)
	{
		Bytes b = z;
		for (uint32_t k = rnd() % 4 + 1; k; --k) b[rnd() % b.size()] = uint8_t(rnd());
		if (i & 1) b.resize(rnd() % b.size() + 1);
		const uint32_t n = rnd() % 70000;
		good += unpack(b.data(), (uint32_t)b.size(), page + 73728 - n, n);
	}
	printf("damaged extents that unpack: %d of 20000\n", good);
	VirtualFree(page, 0, MEM_RELEASE);
}

int main()
{
#ifdef SRM_TEST_X87_24
	unsigned control;
	_controlfp_s(&control, _PC_24, _MCW_PC);
#endif
	char temp[MAX_PATH];
	GetTempPathA(MAX_PATH, temp);
	g_root = std::string(temp) + "srm_file_scan_test_" + std::to_string(GetCurrentProcessId()) + "\\";
	CreateDirectoryA(g_root.c_str(), nullptr);
	SetCurrentDirectoryA(g_root.c_str());
	texts();
	unpacker();
	whole_scan();
	pace();
	beside_a_load();
	writer();
	damaged_table();
	odd_tables();
	locked_ranges();
	small_archives();
	overlapping();
	many_loose();
	moved_folders();
	open_for_writing();
	path_of_archive();
	changes_often();
	marks();
	later_files();
	texts_that_change();
	writers_come_and_go();
	stale_window();
	chunks_in_front();
	order_of_files();
	known_first();
	known_shared_out();
	texts_behind_loose();
	many_extents();
	names_as_they_are();
	split_table();
	taken_over();
	oplocks();
	open_to_read();
	lost_pages();
	above_4_gib();
	stopped_from_outside();
	not_shared();
	disk_that_waits();
	large_tables();
	full_pc();
	full_pc_with_loads();
	look_on_full_pc();
	odd_moments();
	SetCurrentDirectoryA("C:\\");
	const std::string all = g_root.substr(0, g_root.size() - 1);
	const std::string command = "rmdir /s /q \"" + all + "\"";
	system(command.c_str());
	printf("%d checks, %d failed\n", g_checks, g_fail);
	return g_fail ? 1 : 0;
}
