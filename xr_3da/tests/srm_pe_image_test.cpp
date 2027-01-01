// Standalone unit test of srm_demo/format/SrmPeImage and SrmSealedCode (not part of any vcxproj). From Git Bash at the root of the
// repository, plain and with the arithmetic of the game:
//
//   F="../srm_demo/format/SrmPeImage.cpp ../srm_demo/format/SrmSealedCode.cpp ../srm_demo/format/SrmCodec.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_pe_image_test /O2 $F"
//   ... and the same line with /arch:SSE /fp:fast /DSRM_TEST_X87_24
//   intermediate/srm_tests_bin/srm_pe_image_test/srm_pe_image_test.exe binaries/Release [another folder with DLLs]
//
// Every DLL of the folders and some of Windows are loaded, at another place than they ask for, and compared with what CPeImage
// makes of their files. Then the files are damaged: nothing may be read outside of them. The bodies of CODE and CODEFULL go
// there and back, are cut at every length and get noise.
#include "srm_demo/format/SrmPeImage.h"
#include "srm_demo/format/SrmSealedCode.h"

#define NOMINMAX
#include <windows.h>
#include <float.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

using namespace srmd;
typedef std::vector<uint8_t> Bytes;

static int g_fail = 0, g_checks = 0;
static bool check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok && ++g_fail < 60) printf("FAIL: %s\n", what.c_str());
	return ok;
}
static uint32_t g_random = 1;
static uint32_t rnd() { g_random = g_random * 1664525 + 1013904223; return g_random >> 8; }

static Bytes load(const std::string& path)
{
	Bytes b;
	if (FILE* const file = _fsopen(path.c_str(), "rb", _SH_DENYNO))
	{
		fseek(file, 0, SEEK_END);
		b.resize(size_t(ftell(file)));
		fseek(file, 0, SEEK_SET);
		if (fread(b.data(), 1, b.size(), file) != b.size()) b.clear();
		fclose(file);
	}
	return b;
}

struct SCount { uint32_t n; uint32_t text; };

// The file against the loaded module. The number of its sections that were compared.
static uint32_t compare(const std::string& name, const CPeImage& image, HMODULE module, bool whole)
{
	uint32_t compared = 0;
	// By the lists in memory alone, both undone to an image that lies at 0.
	CPeImage lists;
	SPeRange own[kPeLeftOut];
	size_t own_count = 0;
	Bytes copy(image.ImageSize());
	SIZE_T copied = 0;
	const bool all_read = whole && ReadProcessMemory(GetCurrentProcess(), module, copy.data(), copy.size(), &copied);
	if (all_read) check(lists.OpenMemory(copy.data(), copy.size(), uint32_t(uintptr_t(module))) && lists.LeftOut(own, kPeLeftOut, own_count), name + ": the lists in memory hold");
	SPeRange left[kPeLeftOut];
	size_t count = 0;
	check(image.LeftOut(left, kPeLeftOut, count), name + ": the list of what the loader writes holds");
	const uint32_t base = uint32_t(uintptr_t(module)), moved = base - image.Base();
	for (uint32_t i = 0; i < image.Sections(); ++i)
	{
		const SPeSection& s = image.Section(i);
		if (s.writable) continue;
		Bytes a(s.size), b(s.size), raw(s.size);
		SIZE_T got = 0;
		check(image.Read(s.rva, a.data(), s.size), name + ": the file has the section");
		if (!ReadProcessMemory(GetCurrentProcess(), (const void*)(uintptr_t)(base + s.rva), b.data(), s.size, &got)) continue;
		raw = b;
		if (all_read)
		{
			Bytes c = a, d = b;
			check(PeUndo(image, s.rva, c.data(), s.size, image.Base()) && PeUndo(lists, s.rva, d.data(), s.size, lists.Base()), name + ": both lists of relocations hold");
			check(own_count == count && !memcmp(own, left, count * sizeof(own[0])), name + ": the same is left out");
			PeLeaveOut(left, count, s.rva, c.data(), s.size);
			PeLeaveOut(own, own_count, s.rva, d.data(), s.size);
			check(c == d, name + " " + s.name + ": equal by the lists in memory");
		}
		check(PeUndo(image, s.rva, b.data(), s.size, moved), name + ": the list of relocations holds");
		PeLeaveOut(left, count, s.rva, a.data(), s.size);
		PeLeaveOut(left, count, s.rva, b.data(), s.size);
		size_t at = 0;
		while (at < a.size() && a[at] == b[at]) ++at;
		if (whole) check(at == a.size(), name + " " + s.name + ": equal to the file (first difference at " + std::to_string(at) + " of " + std::to_string(a.size()) + ")");
		++compared;
		// The same in two pieces that part a word: the bytes behind the edge of each piece are not told right, the others are.
		if (s.size > 8192)
		{
			Bytes half(raw.begin(), raw.begin() + 4096 + 8);
			PeUndo(image, s.rva, half.data(), uint32_t(half.size()), moved);
			PeLeaveOut(left, count, s.rva, half.data(), uint32_t(half.size()));
			check(!memcmp(half.data(), b.data(), 4096), name + ": a piece of a section");
		}
	}
	return compared;
}

static void walk(const CPeImage& image)
{
	SCount c = {};
	image.Relocations([](void* p, uint32_t) { ++((SCount*)p)->n; }, &c);
	image.Imports([](void* p, const SPeImport& v) {
		SCount& to = *(SCount*)p;
		++to.n;
		for (size_t i = 0; i < v.dll_n; ++i) to.text += uint8_t(v.dll[i]);
		for (size_t i = 0; i < v.name_n; ++i) to.text += uint8_t(v.name[i]);
	}, &c);
	SPeRange left[kPeLeftOut];
	size_t count;
	image.LeftOut(left, kPeLeftOut, count);
	uint8_t some[64];
	for (uint32_t i = 0; i < image.Sections(); ++i)
	{
		image.Read(image.Section(i).rva, some, sizeof(some));
		image.Read(image.Section(i).rva + image.Section(i).size - 32, some, sizeof(some));
		image.Read(rnd() * 251, some, sizeof(some));
	}
	PeUndo(image, 4096, some, sizeof(some), 0x10000);
}

// A copy of the file that ends where the memory ends.
struct SGuarded
{
	uint8_t* all;
	uint8_t* p;
	size_t room;
	explicit SGuarded(size_t n) : room((n + 4095) / 4096 * 4096)
	{
		all = (uint8_t*)VirtualAlloc(nullptr, room + 4096, MEM_RESERVE, PAGE_NOACCESS);
		VirtualAlloc(all, room, MEM_COMMIT, PAGE_READWRITE);
		p = all + room - n;
	}
	~SGuarded() { VirtualFree(all, 0, MEM_RELEASE); }
};

static void damage(const std::string& name, const Bytes& file)
{
	SGuarded g(file.size());
	memcpy(g.p, file.data(), file.size());
	const size_t pe = *(const uint32_t*)(file.data() + 0x3C);
	CPeImage image;
	uint32_t opened = 0;
	// The headers, the directories and the tables that they name.
	uint32_t targets[4] = {};
	for (int i = 0; i < 4; ++i)
	{
		static const int directory[4] = { 1, 5, 10, 12 };
		const uint32_t rva = *(const uint32_t*)(file.data() + pe + 24 + 96 + directory[i] * 8);
		if (image.Open(file.data(), file.size()))
			for (uint32_t s = 0; s < image.Sections(); ++s)
				if (rva >= image.Section(s).rva && rva - image.Section(s).rva < image.Section(s).raw_size) targets[i] = image.Section(s).raw + rva - image.Section(s).rva;
	}
	for (int round = 0; round < 4000; ++round)
	{
		size_t at[4], n = 1 + rnd() % 4;
		uint32_t old[4];
		for (size_t i = 0; i < n; ++i)
		{
			const uint32_t from = rnd() % 3 ? uint32_t(pe) : targets[rnd() % 4];
			at[i] = std::min<size_t>((from + rnd() % 512) & ~3u, file.size() - 4);
			memcpy(&old[i], g.p + at[i], 4);
			static const uint32_t hard[] = { 0, 1, 0xFFFFFFFF, 0x7FFFFFFF, 0x80000000, 0xFFFFF000, 8, 0xFFFFFFFC };
			const uint32_t v = rnd() % 2 ? hard[rnd() % 8] : old[i] ^ 1u << rnd() % 32;
			memcpy(g.p + at[i], &v, 4);
		}
		if (image.Open(g.p, file.size()))
		{
			++opened;
			walk(image);
		}
		for (size_t i = n; i--;) memcpy(g.p + at[i], &old[i], 4);
	}
	check(!memcmp(g.p, file.data(), file.size()), name + ": put back");
	// The same with the image as it lies in memory.
	if (image.Open(file.data(), file.size()))
	{
		Bytes flat(image.ImageSize());
		memcpy(flat.data(), file.data(), std::min<size_t>(kPePage, file.size()));
		uint32_t tables[4] = {}, held = 0;
		for (uint32_t s = 0; s < image.Sections(); ++s)
			image.Read(image.Section(s).rva, flat.data() + image.Section(s).rva, uint32_t(std::min<size_t>(image.Section(s).size, flat.size() - image.Section(s).rva)));
		for (int i = 0; i < 4; ++i) { static const int directory[4] = { 1, 5, 10, 12 }; tables[i] = *(const uint32_t*)(file.data() + pe + 24 + 96 + directory[i] * 8); }
		SGuarded m(flat.size());
		memcpy(m.p, flat.data(), flat.size());
		for (int round = 0; round < 4000; ++round)
		{
			const uint32_t from = rnd() % 3 ? uint32_t(pe) : tables[rnd() % 4];
			const size_t at = std::min<size_t>((from + rnd() % 512) & ~3u, flat.size() - 4);
			uint32_t old;
			memcpy(&old, m.p + at, 4);
			const uint32_t v = rnd() % 2 ? 0xFFFFFFFFu << rnd() % 32 : old ^ 1u << rnd() % 32;
			memcpy(m.p + at, &v, 4);
			if (image.OpenMemory(m.p, flat.size(), 0x10000000))
			{
				++held;
				walk(image);
			}
			memcpy(m.p + at, &old, 4);
		}
		check(held > 100, name + ": some of the damaged images still open");
	}
	// Cut files, moved so that they end at the end of the memory.
	for (int round = 0; round < 300; ++round)
	{
		const size_t n = round < 100 ? size_t(round * 16) : rnd() * size_t(97) % file.size();
		uint8_t* const p = g.all + g.room - n;
		memcpy(p, file.data(), n);
		if (image.Open(p, n)) walk(image);
		if (image.OpenMemory(p, n, 0x10000000)) walk(image);
	}
	check(opened > 100, name + ": some of the damaged files still open");
}

static void test_files(const std::string& folder, uint32_t& files, bool own)
{
	WIN32_FIND_DATAA fd;
	const HANDLE h = FindFirstFileA((folder + "\\*").c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE) return;
	do
	{
		const std::string name = fd.cFileName, path = folder + "\\" + name;
		const std::string end = name.size() > 4 ? name.substr(name.size() - 4) : "";
		if (_stricmp(end.c_str(), ".dll") && _stricmp(end.c_str(), ".exe")) continue;
		const Bytes file = load(path);
		CPeImage image;
		if (!image.Open(file.data(), file.size()))
		{
			const size_t pe = file.size() > 64 ? *(const uint32_t*)(file.data() + 0x3C) : 0;
			check(file.size() > pe + 6 && file[pe + 4] == 0x64, path + ": only 64-bit files do not open");
			continue;
		}
		++files;
		SCount sites = {}, imports = {};
		check(image.Relocations([](void* p, uint32_t) { ++((SCount*)p)->n; }, &sites), path + ": relocations");
		check(image.Imports([](void* p, const SPeImport&) { ++((SCount*)p)->n; }, &imports), path + ": imports");
		char full[MAX_PATH];
		GetFullPathNameA(path.c_str(), MAX_PATH, full, nullptr);
		uint32_t sections = 0, moved = 0;
		if (!_stricmp(end.c_str(), ".dll"))
		{
			// Without its imports and without a call of its code.
			const HMODULE module = LoadLibraryExA(full, nullptr, DONT_RESOLVE_DLL_REFERENCES);
			if (check(module != nullptr, path + ": loads"))
			{
				moved = uint32_t(uintptr_t(module)) - image.Base();
				sections = compare(name, image, module, true);
				FreeLibrary(module);
			}
		}
		printf("%-20s %2u sections, %u compared, %6u relocations, %4u imports, moved by %08x\n", name.c_str(), image.Sections(), sections, sites.n, imports.n, moved);
		if (own) damage(name, file);
	} while (FindNextFileA(h, &fd));
	FindClose(h);
}

static void test_windows()
{
	for (const char* const name : { "kernel32.dll", "ntdll.dll", "kernelbase.dll", "winmm.dll", "user32.dll", "d3d9.dll", "dinput8.dll" })
	{
		const HMODULE module = LoadLibraryA(name);
		char path[MAX_PATH];
		if (!check(module && GetModuleFileNameA(module, path, MAX_PATH), std::string(name) + ": is there")) continue;
		const Bytes file = load(path);
		CPeImage image;
		check(image.Open(file.data(), file.size()), std::string(name) + ": opens");
		CPeImage headers;
		bool same = headers.OpenHeaders((const uint8_t*)module, kPePage) && headers.Sections() == image.Sections() && headers.ImageSize() == image.ImageSize();
		for (uint32_t i = 0; same && i < image.Sections(); ++i)
			same = headers.Section(i).rva == image.Section(i).rva && headers.Section(i).size == image.Section(i).size && headers.Section(i).writable == image.Section(i).writable;
		check(same, std::string(name) + ": the same sections from the headers in memory");
		printf("%-20s %u sections compared, moved by %08x\n", name, compare(name, image, module, false), uint32_t(uintptr_t(module)) - image.Base());
	}
}

// ---------------------------------------------------------------------------------------------

static SSealedField field(const char* s) { const SSealedField f = { s, strlen(s) }; return f; }
static std::string str(const SSealedField& f) { return std::string(f.s ? f.s : "", f.n); }

// As a reader has to do it. False: something does not hold.
static bool read_full(const uint8_t* p, size_t n, std::string& text)
{
	CByteReader r(p, n);
	SCodeHead h;
	if (!Get(r, h)) return false;
	text = "head " + std::to_string(h.why) + " " + std::to_string(h.slots_found);
	for (uint32_t i = 0; i < h.functions; ++i)
	{
		SCodeFunction v;
		if (!Get(r, v)) return false;
		text += "; " + str(v.name) + "=" + str(v.module) + ">" + str(v.leads_to) + " " + std::to_string(v.memory[15]) + " " + std::to_string(v.file[0]);
	}
	for (uint32_t i = 0; i < h.modules; ++i)
	{
		SCodeModule m;
		if (!Get(r, m)) return false;
		text += "; " + str(m.name) + " " + std::to_string(m.file_hash[31]);
		for (uint32_t k = 0; k < m.sections; ++k)
		{
			SCodeSection v;
			if (!Get(r, v)) return false;
			text += " " + std::string(v.name, strnlen(v.name, 8)) + (memcmp(v.file_hash, v.memory_hash, 32) ? "!" : "");
		}
		for (uint32_t k = 0; k < m.ranges; ++k)
		{
			SCodeRange v;
			if (!Get(r, v)) return false;
			text += " @" + std::to_string(v.rva) + "+" + std::to_string(v.length) + ":" + std::to_string(v.file[v.n - 1]) + ">" + std::to_string(v.memory[0]);
		}
	}
	for (uint32_t i = 0; i < h.slots; ++i)
	{
		SCodeSlot v;
		if (!Get(r, v)) return false;
		text += "; " + str(v.dll) + "!" + str(v.function) + ">" + str(v.leads_to);
	}
	return true;
}

static void test_bodies()
{
	uint8_t body[2048];
	SSealedCode c = SSealedCode();
	c.state = SCS_RUNS; c.flags = 1; c.full = 2; c.later = 3; c.last_us = 0x123456789ull; c.changes = 4; c.modules = 5; c.differ = 6; c.ranges = 7;
	c.slots = 8; c.regions = 9; c.region_bytes = 0x1FFFFFFFFull; c.kept = 10; c.not_kept = 11; c.digest[31] = 12;
	check(Encode(c, body, sizeof(body)) == kSealedCodeSize && !Encode(c, body, kSealedCodeSize - 1), "CODE has its size");
	SSealedCode d;
	uint8_t again[256];
	check(Decode(body, kSealedCodeSize, d) && Encode(d, again, sizeof(again)) == kSealedCodeSize && !memcmp(body, again, kSealedCodeSize) && d.region_bytes == 0x1FFFFFFFFull &&
		d.last_us == 0x123456789ull && d.not_kept == 11, "CODE there and back");
	for (size_t n = 0; n < kSealedCodeSize; ++n) check(!Decode(body, n, d) && !d.full, "CODE cut");
	body[0] = 9;
	check(!Decode(body, kSealedCodeSize, d), "CODE with a state that there is not");

	CByteWriter w(body, sizeof(body));
	SCodeHead h = SCodeHead();
	h.why = 3; h.functions = 1; h.modules = 2; h.slots = 1; h.slots_found = 70;
	Put(w, h);
	SCodeFunction f = SCodeFunction();
	f.name = field("timer"); f.module = field("a.dll"); f.leads_to = field("b\n.dll"); f.memory[15] = 15; f.file[0] = 16;
	Put(w, f);
	SCodeModule m = SCodeModule();
	m.name = field("game.dll"); m.sections = 2; m.ranges = 1; m.file_hash[31] = 31;
	Put(w, m);
	SCodeSection s = SCodeSection();
	memcpy(s.name, ".text\0\0", 8); s.flags = SCT_DIFFERS; s.memory_hash[0] = 1;
	Put(w, s);
	memcpy(s.name, "eight888", 8); s.flags = 0;
	Put(w, s);
	const uint8_t one[2] = { 1, 2 }, two[2] = { 3, 4 };
	SCodeRange r = { 100, 200, 2, one, two };
	Put(w, r);
	const std::string longer(100, 'x');
	m = SCodeModule();
	m.name = field(longer.c_str()); m.status = SCM_NO_FILE;
	Put(w, m);
	SCodeSlot t = SCodeSlot();
	t.dll = field("kernel32.dll"); t.function = field("#17"); t.leads_to = field("");
	Put(w, t);
	{
		uint8_t room[128];
		CByteWriter sw(room, sizeof(room));
		SCodeSection a = SCodeSection(), b;
		a.flags = SCT_MEMORY_ONLY; a.file_hash[0] = 7; a.memory_hash[0] = 9;
		Put(sw, a);
		CByteReader sr(room, sw.Size());
		check(sw.Size() == 8 + 4 + 4 + 1 + 32 && Get(sr, b) && !b.file_hash[0] && b.memory_hash[0] == 9 && !sr.Left(), "a section without a file has the hash of the memory");
		const uint8_t flags[3] = { SCT_MEMORY_ONLY | SCT_NOT_READ | SCT_FROM_ZERO, SCT_NOT_READ | SCT_DIFFERS, SCT_NOT_READ }, file[3] = { 0, 7, 7 }, memory[3] = { 9, 9, 0 };
		for (int i = 0; i < 3; ++i)
		{
			CByteWriter tw(room, sizeof(room));
			a.flags = flags[i];
			Put(tw, a);
			CByteReader tr(room, tw.Size());
			check(Get(tr, b) && b.file_hash[0] == file[i] && b.memory_hash[0] == memory[i] && !tr.Left(), "a section with pages that nobody may read " + std::to_string(i));
		}
	}
	std::string text;
	check(w.Ok() && read_full(body, w.Size(), text) && text == "head 3 70; timer=a.dll>b?.dll 15 16; game.dll 31 .text! eight888 @100+200:2>3; " + std::string(63, 'x') +
		" 0; kernel32.dll!#17>", "CODEFULL there and back: " + text);
	const size_t n = w.Size();
	for (size_t cut = 0; cut < n; ++cut)
	{
		SGuarded g(cut ? cut : 1);
		memcpy(g.p, body, cut);
		check(!read_full(g.p, cut, text), "CODEFULL cut at " + std::to_string(cut));
	}
	SGuarded g(n);
	for (int i = 0; i < 100000; ++i)
	{
		memcpy(g.p, body, n);
		for (uint32_t k = rnd() % 4 + 1; k--;) g.p[rnd() % n] = uint8_t(rnd());
		read_full(g.p, n, text);
	}
}

int main(int argc, char** argv)
{
#ifdef SRM_TEST_X87_24
	unsigned int old;
	_controlfp_s(&old, _PC_24, _MCW_PC);
#endif
	test_bodies();
	uint32_t files = 0;
	for (int i = 1; i < argc; ++i) test_files(argv[i], files, i == 1);
	check(files > 5, "there are files to look at: give the folder binaries/Release");
	test_windows();
	printf("%d checks, %d failed\n", g_checks, g_fail);
	return g_fail ? 1 : 0;
}
