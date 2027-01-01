// Standalone unit test of srm_demo/rec/SrmCodeState (not part of any vcxproj). From Git Bash at the root of the repository, plain
// and with the arithmetic of the game:
//
//   F="../srm_demo/rec/SrmCodeState.cpp ../srm_demo/rec/SrmSystem.cpp ../srm_demo/format/SrmPeImage.cpp ../srm_demo/format/SrmSealedCode.cpp"
//   F="$F ../srm_demo/format/SrmCodec.cpp ../srm_demo/crypto/SrmSha256.cpp ../srm_demo/crypto/SrmCryptoCng.cpp ../srm_demo/crypto/SrmSeal.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_code_state_test /O2 $F"
//   ... and the same line with /arch:SSE /fp:fast /DSRM_TEST_X87_24
//   intermediate/srm_tests_bin/srm_code_state_test/srm_code_state_test.exe binaries/Release
//
// Copies some modules of the game beside itself, loads them, and changes this process: a constant, code, an entry of a table of
// imports, a function of Windows. Every change has to be told with its place and its bytes. Then modules come and go as fast as they can.
// Then what cannot be read: files that are away or locked, headers that nobody may read, no list of the modules, a file that is written to
// meanwhile. At the end all processors are busy for some seconds.
#include "srm_demo/rec/SrmCodeState.h"
#include "srm_demo/rec/SrmSystem.h"
#include "srm_demo/crypto/SrmCrypto.h"
#include "srm_demo/format/SrmPeImage.h"

#define NOMINMAX
#include <windows.h>
#include <float.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <atomic>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "winmm.lib")
#include <mmsystem.h>

using namespace srmd;

static int g_fail = 0, g_checks = 0;
// 'what' of a line that waits is made behind the wait: the order of arguments is not fixed.
static bool check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok && ++g_fail < 60) printf("FAIL: %s\n", what.c_str());
	return ok;
}
static std::string str(const SSealedField& f) { return std::string(f.s ? f.s : "", f.n); }

struct SModuleRead { SCodeModule m; std::vector<SCodeSection> sections; std::vector<SCodeRange> ranges; };
struct SFull
{
	SCodeHead head;
	std::vector<SCodeFunction> functions;
	std::vector<SModuleRead> modules;
	std::vector<SCodeSlot> slots;
	size_t bytes = 0;
	bool read(const uint8_t* p, size_t n)
	{
		*this = SFull();
		bytes = n;
		CByteReader r(p, n);
		if (!Get(r, head)) return false;
		functions.resize(head.functions);
		for (SCodeFunction& v : functions) if (!Get(r, v)) return false;
		modules.resize(head.modules);
		for (SModuleRead& v : modules)
		{
			if (!Get(r, v.m)) return false;
			v.sections.resize(v.m.sections);
			for (SCodeSection& s : v.sections) if (!Get(r, s)) return false;
			v.ranges.resize(v.m.ranges);
			for (SCodeRange& s : v.ranges) if (!Get(r, s)) return false;
		}
		slots.resize(head.slots);
		for (SCodeSlot& v : slots) if (!Get(r, v)) return false;
		return !r.Left();
	}
	const SModuleRead* module(const char* name) const
	{
		for (const SModuleRead& v : modules) if (!_stricmp(str(v.m.name).c_str(), name)) return &v;
		return nullptr;
	}
	const SCodeFunction* function(const char* name) const
	{
		for (const SCodeFunction& v : functions) if (str(v.name) == name) return &v;
		return nullptr;
	}
	uint32_t ranges() const { uint32_t n = 0; for (const SModuleRead& v : modules) n += v.m.ranges_found; return n; }
	std::string text() const
	{
		std::string s = "why " + std::to_string(head.why) + ", " + std::to_string(modules.size()) + " modules, " + std::to_string(ranges()) + " ranges, " +
			std::to_string(head.slots_found) + " slots, " + std::to_string(bytes) + " bytes, " + std::to_string(head.took_ms) + " ms";
		for (const SModuleRead& v : modules)
			for (const SCodeRange& r : v.ranges) s += "; " + str(v.m.name) + " " + std::to_string(r.rva) + "+" + std::to_string(r.length);
		for (const SCodeSlot& v : slots) s += "; slot " + str(v.dll) + "!" + str(v.function) + ">" + str(v.leads_to);
		return s;
	}
};

static uint32_t g_full = 0;		// items that were read
static bool next(CCodeState& state, SFull& out, uint32_t ms = 5000)
{
	for (uint32_t waited = 0; waited < ms; waited += 5, Sleep(5))
	{
		size_t n;
		if (const uint8_t* const p = state.Full(g_full, n))
		{
			++g_full;
			const bool good = out.read(p, n);
			SSealedCode v;
			uint64_t qpc;
			Sleep(20);			// the summary comes behind the item
			state.Summary(v, qpc);
			const SSha256 h = Sha256(p, n);
			check(v.kept != g_full || (!memcmp(h.b, v.digest, 32) && v.ranges == out.ranges() && qpc), "the summary belongs to the item");
			return check(good, "the item reads to its end");
		}
	}
	return false;
}
static bool quiet(CCodeState& state, uint32_t ms)
{
	Sleep(ms);
	size_t n;
	return !state.Full(g_full, n);
}

static void write(void* at, const void* from, size_t n)
{
	DWORD old;
	VirtualProtect(at, n, PAGE_EXECUTE_READWRITE, &old);
	memcpy(at, from, n);
	VirtualProtect(at, n, old, &old);
}

struct SFind { const char* name; uint32_t slot; };
static void test_changes(CCodeState& state, HMODULE ode, const std::string& path)
{
	SFull f;
	if (!check(next(state, f), "the first pass")) return;
	printf("%s\n", f.text().c_str());
	check(f.head.why == SCR_FIRST && !(f.head.flags & SCF_INCOMPLETE), "it is the first one and whole");
	check(f.module("ode.dll") && f.module("xrCPU_Pipe.dll") && f.module("srm_code_state_test.exe") && !f.module("ntdll.dll"), "the modules beside the exe and no others");
	check(!f.ranges() && !f.head.slots_found, "nothing differs in a process that nobody changed");
	const SCodeFunction* const timer = f.function("ntdll RtlQueryPerformanceCounter");
	check(timer && str(timer->module) == "ntdll.dll" && timer->flags == (SCU_MEMORY | SCU_FILE) && !memcmp(timer->memory, timer->file, 16), "a function as its file has it");
	for (const SCodeFunction& v : f.functions) check(!memcmp(v.memory, v.file, 16) && !str(v.leads_to).empty(), str(v.name) + ": as in its file, leads to " + str(v.leads_to));
	check(f.function("watched") && str(f.function("watched")->module) == "srm_code_state_test.exe", "a function that was told");
	check(quiet(state, 400), "and nothing follows while nothing changes");
	SSealedCode v;
	uint64_t qpc;
	state.Summary(v, qpc);
	check(v.state == SCS_RUNS && v.full == 1 && v.later >= 2 && !v.changes && v.kept == 1 && !v.differ, "later passes go on");

	FILE* const file = _fsopen(path.c_str(), "rb", _SH_DENYNO);
	std::vector<uint8_t> bytes(4 << 20);
	bytes.resize(fread(bytes.data(), 1, bytes.size(), file));
	fclose(file);
	CPeImage image;
	check(image.Open(bytes.data(), bytes.size()), "the file of ode.dll");
	SPeRange left[kPeLeftOut];
	size_t count;
	image.LeftOut(left, kPeLeftOut, count);
	SFind find = { "malloc", 0 };
	image.Imports([](void* ctx, const SPeImport& i) {
		SFind& to = *(SFind*)ctx;
		if (!to.slot || (i.name && !strcmp(std::string(i.name, i.name_n).c_str(), to.name))) to.slot = i.slot;
	}, &find);

	// A constant: the last words of .rdata that are no part of a table.
	uint8_t* const base = (uint8_t*)ode;
	uint32_t rdata = 0, text = 0;
	for (uint32_t i = 0; i < image.Sections(); ++i)
	{
		if (!strcmp(image.Section(i).name, ".rdata")) rdata = image.Section(i).rva + 0x1000;
		if (!strcmp(image.Section(i).name, ".text")) text = image.Section(i).rva + 0x800;
	}
	uint8_t old[16];
	memcpy(old, base + rdata, 4);
	const float other = 123.5f;
	write(base + rdata, &other, 4);
	if (check(next(state, f), "a constant was changed"))
	{
		printf("%s\n", f.text().c_str());
		const SModuleRead* const m = f.module("ode.dll");
		const uint32_t rva = m && m->ranges.size() ? m->ranges[0].rva : 0;
		check(f.head.why == SCR_BYTES && f.ranges() == 1 && rva >= rdata && rva < rdata + 4 && !memcmp(m->ranges[0].memory, (const uint8_t*)&other + (rva - rdata), 4 - (rva - rdata)),
			"one range at the constant with its new bytes");
	}
	write(base + rdata, old, 4);
	check(next(state, f) && !f.ranges() && f.head.why == SCR_BYTES, "the constant is back: that is told too");

	// Five bytes of code, over a word that the loader has moved or not.
	const uint8_t jump[5] = { 0xE9, 1, 2, 3, 4 };
	memcpy(old, base + text, 5);
	write(base + text, jump, 5);
	if (check(next(state, f), "code was changed"))
	{
		const SModuleRead* const m = f.module("ode.dll");
		check(f.ranges() == 1 && m && m->ranges[0].rva >= text && m->ranges[0].rva + m->ranges[0].length <= text + 5, "one range inside the five bytes: " + f.text());
		uint32_t differ = 0;
		for (const SCodeSection& s : m->sections) differ += (s.flags & SCT_DIFFERS) != 0;
		check(differ == 1, "one section differs");
	}
	write(base + text, old, 5);
	check(next(state, f) && !f.ranges(), "the code is back");

	// An entry of the table of imports.
	void* const page = VirtualAlloc(nullptr, 8192, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
	memset(page, 0xC3, 16);
	const uint32_t regions = f.head.regions;
	memcpy(old, base + find.slot, 4);
	write(base + find.slot, &page, 4);
	if (check(next(state, f), "an import was changed"))
	{
		printf("%s\n", f.text().c_str());
		check(f.head.slots_found == 1 && f.slots[0].rva == find.slot && str(f.modules[f.slots[0].module].m.name) == "ode.dll" && str(f.slots[0].leads_to).empty() &&
			f.slots[0].flags == (SCP_OUTSIDE | SCP_OTHER_THAN_BEFORE) && !str(f.slots[0].function).empty(), "the entry, with the function and no module behind it");
		check(!f.ranges(), "the table itself is not compared with the file");
		check(f.head.regions == regions + 1 && f.head.region_bytes >= 8192, "one more piece of private memory that may be executed");
	}
	// To a function inside the game's own modules.
	const void* const inside = (const void*)&write;
	write(base + find.slot, &inside, 4);
	check(next(state, f) && f.head.slots_found == 1 && f.slots[0].flags == SCP_OTHER_THAN_BEFORE && str(f.slots[0].leads_to) == "srm_code_state_test.exe", "an entry that leads elsewhere than before: " + f.text());
	write(base + find.slot, old, 4);
	check(next(state, f) && f.head.slots_found == 1 && f.slots[0].flags == SCP_OTHER_THAN_BEFORE, "the import is back");

	// A function of Windows gets a jump.
	uint8_t* const get = (uint8_t*)GetProcAddress(GetModuleHandleA("winmm.dll"), "timeGetTime");
	uint8_t hook[5] = { 0xE9 };
	const int32_t way = int32_t((uint8_t*)page - (get + 5));
	memcpy(hook + 1, &way, 4);
	memcpy(old, get, 5);
	write(get, hook, 5);
	const bool told = next(state, f);
	write(get, old, 5);
	const SCodeFunction* const hooked = f.function("winmm timeGetTime");
	check(told && hooked && !memcmp(hooked->memory, hook, 5) && !memcmp(hooked->file, old, 5) && !_stricmp(str(hooked->module).c_str(), "winmm.dll") && str(hooked->leads_to).empty(),
		"a function with a jump at its beginning, which leads into no module: " + std::to_string(told) + (hooked ? " " + str(hooked->module) + ">" + str(hooked->leads_to) + " " +
		std::to_string(hooked->memory[0]) + " " + std::to_string(hooked->file[0]) + " " + std::to_string(old[0]) : ""));
	check(next(state, f) && !memcmp(f.function("winmm timeGetTime")->memory, old, 5), "the function is back");
	VirtualFree(page, 0, MEM_RELEASE);
	state.Summary(v, qpc);
	check(v.changes == g_full - 1 && v.full == g_full, "every one of them was a change");
}

static void test_modules(CCodeState& state, const std::string& folder)
{
	SFull f;
	HMODULE m = LoadLibraryA((folder + "xrXMLParser_copy.dll").c_str());
	check(m && next(state, f) && f.head.why & SCR_MODULES && f.module("xrXMLParser_copy.dll") && !f.ranges() && !f.head.slots_found, "a module has come: " + f.text());
	FreeLibrary(m);
	check(next(state, f) && f.head.why & SCR_MODULES && !f.module("xrXMLParser_copy.dll"), "a module has gone");
	// As fast as it goes. No fault, and nothing that differs from its file.
	const ULONGLONG begin = GetTickCount64();
	uint32_t times = 0, items = 0;
	bool good = true;
	// A pass comes to its end only when no module comes or goes meanwhile, which on a busy PC is rare.
	while (GetTickCount64() - begin < 6000 || (items < 5 && GetTickCount64() - begin < 60000))
	{
		size_t n;
		if (GetTickCount64() - begin >= 6000) for (int i = 0; i < 300 && !state.Full(g_full, n); ++i) Sleep(10);
		m = LoadLibraryA((folder + "xrXMLParser_copy.dll").c_str());
		if (times % 7 == 0) Sleep(times % 60);
		FreeLibrary(m);
		if (times++ % 5 == 0) Sleep(times % 40);
		while (const uint8_t* const p = state.Full(g_full, n))
		{
			++g_full;
			++items;
			good &= f.read(p, n) && !f.ranges() && !f.head.slots_found;
			if (!good) printf("%s\n", f.text().c_str());
			if (!good) break;
		}
	}
	check(good, "nothing differs while modules come and go");
	check(items >= 5, "and passes were made meanwhile: " + std::to_string(items));
	printf("%u times loaded and freed, %u items\n", times, items);
}

// ---------------------------------------------------------------------------------------------
// What cannot be read. Each with an object of its own.

static SSealedCode summary(CCodeState& state)
{
	SSealedCode v;
	uint64_t qpc;
	state.Summary(v, qpc);
	return v;
}
template <class F> static bool until(F good, uint32_t ms)
{
	for (const ULONGLONG begin = GetTickCount64(); GetTickCount64() - begin < ms; Sleep(5)) if (good()) return true;
	return good();
}
static std::string text_of(const SSealedCode& v)
{
	return "state " + std::to_string(v.state) + " flags " + std::to_string(v.flags) + " full " + std::to_string(v.full) + " later " + std::to_string(v.later) + " changes " + std::to_string(v.changes) +
		" differ " + std::to_string(v.differ) + " kept " + std::to_string(v.kept) + "+" + std::to_string(v.not_kept);
}
static const SCodeSection* section_of(const SFull& f, const char* module, const char* name)
{
	const SModuleRead* const m = f.module(module);
	if (m) for (const SCodeSection& s : m->sections) if (!strncmp(s.name, name, 8)) return &s;
	return nullptr;
}
static void flip(uint8_t* at) { const uint8_t other = uint8_t(*at ^ 0x55); write(at, &other, 1); }

// The first entry of a table of imports, or the one with this name.
static uint32_t* slot_of(HMODULE module, const char* name)
{
	uint8_t* const b = (uint8_t*)module;
	const IMAGE_NT_HEADERS32* const nt = (const IMAGE_NT_HEADERS32*)(b + ((const IMAGE_DOS_HEADER*)b)->e_lfanew);
	for (const IMAGE_IMPORT_DESCRIPTOR* d = (const IMAGE_IMPORT_DESCRIPTOR*)(b + nt->OptionalHeader.DataDirectory[1].VirtualAddress); d->Name; ++d)
	{
		const uint32_t* names = (const uint32_t*)(b + d->OriginalFirstThunk);
		for (uint32_t* slot = (uint32_t*)(b + d->FirstThunk); *names; ++names, ++slot)
			if (!name || (!(*names & 0x80000000u) && !strcmp((const char*)b + *names + 2, name))) return slot;
	}
	return nullptr;
}

// What anybody can make of the file alone, to compare the hash of a module with that was found without it.
static bool as_file(const std::string& path, const SCodeSection* s)
{
	FILE* const file = _fsopen(path.c_str(), "rb", _SH_DENYNO);
	if (!file || !s) return false;
	std::vector<uint8_t> bytes(32 << 20);
	bytes.resize(fread(bytes.data(), 1, bytes.size(), file));
	fclose(file);
	CPeImage image;
	SPeRange left[kPeLeftOut];
	size_t count;
	if (!image.Open(bytes.data(), bytes.size()) || !image.LeftOut(left, kPeLeftOut, count)) return false;
	std::vector<uint8_t> v(s->size);
	if (!image.Read(s->rva, v.data(), s->size) || !PeUndo(image, s->rva, v.data(), s->size, image.Base())) return false;
	PeLeaveOut(left, count, s->rva, v.data(), s->size);
	return !memcmp(Sha256(v.data(), v.size()).b, s->memory_hash, 32);
}

static void test_no_file(uint8_t* ode, const std::string& path, bool lock)
{
	const std::string label = lock ? "a locked file: " : "a file that is away: ", away = path + ".away";
	uint8_t* const code = ode + 0x1800;
	HANDLE held = nullptr;
	const auto take = [&] {
		if (!lock) return MoveFileA(path.c_str(), away.c_str()) != 0;
		held = CreateFileA(path.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		return held != INVALID_HANDLE_VALUE;
	};
	const auto back = [&] { if (lock) CloseHandle(held); else MoveFileA(away.c_str(), path.c_str()); };
	DeleteFileA(away.c_str());
	if (!check(take(), label + "taken")) return;
	g_full = 0;
	CCodeState state;
	state.Times(50, 90, 60);
	state.Start();
	SFull f;
	check(next(state, f, 20000) && f.module("ode.dll") && f.module("ode.dll")->m.status == SCM_NO_FILE && f.head.flags & SCF_INCOMPLETE, label + "it is told");
	const SCodeSection* s = section_of(f, "ode.dll", ".text");
	const uint8_t none[32] = {}, alone = SCT_MEMORY_ONLY | SCT_FROM_ZERO;
	if (!lock) for (const char* const name : { ".text", ".rdata", ".rsrc", ".reloc" })
	{
		const SCodeSection* const one = section_of(f, "ode.dll", name);
		check(!one || as_file(away, one), label + name + " has the hash that the file gives, wherever the module lies");
	}
	{
		const bool good = until([&] { return summary(state).full >= 5; }, 60000);
		const SSealedCode v = summary(state);
		check(good && v.kept == 1 && !v.not_kept && !v.changes && v.later >= v.full * 2, label + "tried again at growing distances, without an item that says the same: " + text_of(v));
	}
	check(s && s->flags == alone && memcmp(s->memory_hash, none, 32) && !memcmp(s->file_hash, none, 32), label + "its sections are there with the hash of the memory");
	flip(code);
	check(next(state, f, 20000) && (s = section_of(f, "ode.dll", ".text")) != nullptr && s->flags == (alone | SCT_OTHER_THAN_BEFORE), label + "a change of its code is seen");
	if (!lock) check(!as_file(away, s), label + "its hash is not that of the file then");
	back();
	bool range = false;
	while (!range && next(state, f, 20000)) range = f.ranges() == 1;
	check(range && f.head.why == SCR_AGAIN && !(f.head.flags & SCF_INCOMPLETE) && f.module("ode.dll")->m.status == SCM_CHECKED, label + "it is read when it is back: " + f.text());
	flip(code);
	check(next(state, f, 20000) && !f.ranges() && f.head.why == SCR_BYTES, label + "later changes as ever");
	const uint32_t full = summary(state).full;
	Sleep(500);
	check(summary(state).full == full, label + "and no more passes without a reason");
	// Once more, now that a pass with the file has been: the sections are those of that pass.
	if (!check(take(), label + "taken again")) return;
	DWORD old;
	if (lock) VirtualProtect(ode, 4096, PAGE_NOACCESS, &old);
	flip(code);
	check(next(state, f, 20000) && (s = section_of(f, "ode.dll", ".text")) != nullptr && s->flags == ((lock ? (int)SCT_MEMORY_ONLY : alone) | SCT_OTHER_THAN_BEFORE) &&
		f.module("ode.dll")->m.flags == (lock ? SCM_NO_HEADERS : 0), label + "code changed while it is away again");
	if (lock) VirtualProtect(ode, 4096, old, &old);
	flip(code);
	// An import that is changed meanwhile is told when the file is back.
	uint32_t* const slot = slot_of((HMODULE)ode, nullptr);
	const uint32_t was = *slot, inside = (uint32_t)(uintptr_t)&write;
	write(slot, &inside, 4);
	check(next(state, f, 20000) && f.module("ode.dll")->m.status == SCM_NO_FILE, label + "an import changed while it is away");
	back();
	bool told = false;
	while (!told && next(state, f, 20000)) told = f.module("ode.dll")->m.status == SCM_CHECKED;
	check(told && f.head.slots_found == 1 && f.slots[0].rva == (uint32_t)((uint8_t*)slot - ode) && f.slots[0].flags == SCP_OTHER_THAN_BEFORE, label + "the import leads elsewhere than before the file was gone: " + f.text());
	write(slot, &was, 4);
	{
		const bool good = until([&] { const SSealedCode v = summary(state); return !(v.flags & SCF_INCOMPLETE) && !v.differ; }, 20000);
		check(good, label + "whole again: " + text_of(summary(state)));
	}
}

static void test_headers(uint8_t* ode, bool first)
{
	const std::string label = first ? "headers nobody may read from the start: " : "headers nobody may read later: ";
	uint8_t* const pipe = (uint8_t*)GetModuleHandleA("xrCPU_Pipe.dll");
	uint8_t* const code = ode + 0x1800;
	DWORD old;
	g_full = 0;
	CCodeState state;
	state.Times(50, 90, 60);
	SFull f;
	if (first) VirtualProtect(pipe, 4096, PAGE_NOACCESS, &old);
	state.Start();
	bool good = next(state, f, 20000);
	if (first) check(good && f.head.flags & SCF_INCOMPLETE && f.module("xrCPU_Pipe.dll")->m.flags == SCM_NO_HEADERS && f.module("xrCPU_Pipe.dll")->sections.size(), label + "the pass ends and tells it");
	if (!first) VirtualProtect(pipe, 4096, PAGE_NOACCESS, &old);
	flip(code);
	good = next(state, f, 20000);
	check(good && f.ranges() == 1 && f.head.flags & SCF_INCOMPLETE && f.module("xrCPU_Pipe.dll")->m.flags == SCM_NO_HEADERS, label + "a change elsewhere is told: " + text_of(summary(state)));
	flip(code);
	VirtualProtect(pipe, 4096, old, &old);
	good = until([&] { const SSealedCode v = summary(state); return !(v.flags & SCF_INCOMPLETE) && !v.differ && v.state == SCS_RUNS; }, 20000);
	check(good, label + "whole again: " + text_of(summary(state)));
}

// Every other page of the code cannot be read: the others are looked at as ever, with the words across the borders.
static void test_pages(uint8_t* ode, const std::string& path, bool file)
{
	const std::string label = file ? "pages nobody may read: " : "pages nobody may read, without the file: ", away = path + ".away";
	if (!file) MoveFileA(path.c_str(), away.c_str());
	g_full = 0;
	CCodeState state;
	state.Window(file ? 32771 : 256 << 10);
	state.Times(50, 90, 60);
	state.Start();
	SFull f;
	const int stock = file ? 0 : SCT_MEMORY_ONLY | SCT_FROM_ZERO;
	const SCodeSection* s = nullptr;
	const auto text = [&] { s = section_of(f, "ode.dll", ".text"); return s ? s->flags : -1; };
	if (!check(next(state, f, 20000) && text() == stock, label + "the first pass"))
	{
		if (!file) MoveFileA(away.c_str(), path.c_str());
		return;
	}
	const uint32_t begin = s->rva, size = s->size;
	std::vector<DWORD> old(size / 4096);
	// All at once, else there is a pass in between.
	std::vector<uint32_t> pages;
	for (uint32_t i = 1; i < size / 4096; i += 2) pages.push_back(i);
	for (const uint32_t i : pages) VirtualProtect(ode + begin + i * 4096, 4096, PAGE_NOACCESS, &old[i]);
	const auto settled = [&](uint32_t want) {
		bool good = false;
		while (!good && next(state, f, 5000)) good = f.ranges() == want;
		Sleep(400);
		size_t n;
		while (const uint8_t* const p = state.Full(g_full, n)) { ++g_full; f.read(p, n); }
		return f.ranges() == want;
	};
	{
		// Without the file one more pass follows, for which it is not other than before.
		const bool good = settled(0) && (text() | SCT_OTHER_THAN_BEFORE) == (stock | SCT_NOT_READ | SCT_OTHER_THAN_BEFORE) && f.head.flags & SCF_INCOMPLETE;
		check(good, label + "told, and nothing differs: " + std::to_string(text()) + " " + f.text());
	}
	uint8_t hash[32];
	memcpy(hash, s->memory_hash, 32);
	for (const uint32_t at : { 2 * 4096 + 0x80u, 4 * 4096 + 0x90u })
	{
		flip(ode + begin + at);
		const bool good = next(state, f, 20000);
		check(good && text() == (stock | SCT_NOT_READ | SCT_OTHER_THAN_BEFORE | (file ? SCT_DIFFERS : 0)) && memcmp(hash, s->memory_hash, 32), label + "a change in another page: " + text_of(summary(state)));
		if (file) check(good && f.ranges() == 1 && f.module("ode.dll")->ranges.size() == 1 && f.module("ode.dll")->ranges[0].rva == begin + at, label + "with its place: " + f.text());
		flip(ode + begin + at);
		check(next(state, f, 20000) && !f.ranges() && text() == (stock | SCT_NOT_READ | SCT_OTHER_THAN_BEFORE) && !(memcmp(hash, s->memory_hash, 32)), label + "and back");
	}
	const uint32_t changes = summary(state).changes, later = summary(state).later;
	until([&] { return summary(state).later > later + 4; }, 20000);
	check(summary(state).changes == changes, label + "it stays as it is");
	for (const uint32_t i : pages) VirtualProtect(ode + begin + i * 4096, 4096, old[i], &old[i]);
	if (!file) MoveFileA(away.c_str(), path.c_str());
	const bool good = until([&] { const SSealedCode v = summary(state); return !(v.flags & SCF_INCOMPLETE) && !v.differ; }, 20000);
	check(good, label + "whole again: " + text_of(summary(state)));
}

// The memory of a module goes, its entry in the list stays. The last test: such a process does not end well.
static void test_unmapped(uint8_t* ode, const std::string& folder)
{
	const HMODULE m = LoadLibraryExA((folder + "xrXMLParser_copy.dll").c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
	g_full = 0;
	CCodeState state;
	state.Times(50, 90, 60);
	state.Start();
	SFull f;
	check(next(state, f, 20000) && f.module("xrXMLParser_copy.dll") && f.module("xrXMLParser_copy.dll")->m.status == SCM_CHECKED, "memory that goes: the first pass");
	UnmapViewOfFile(m);
	const SModuleRead* gone = nullptr;
	check(next(state, f, 20000) && (gone = f.module("xrXMLParser_copy.dll")) != nullptr && gone->m.status == SCM_NOT_READ && gone->sections.empty() && f.head.flags & SCF_INCOMPLETE &&
		f.module("ode.dll")->m.status == SCM_CHECKED, "memory that goes: it is told, and the others are there: " + f.text());
	check(summary(state).flags & SCF_INCOMPLETE, "memory that goes: CODE says it too");
	flip(ode + 0x1800);
	check(next(state, f, 20000) && f.ranges() == 1 && f.module("xrXMLParser_copy.dll")->m.status == SCM_NOT_READ, "memory that goes: a change elsewhere is told");
	flip(ode + 0x1800);
	state.Stop(INFINITE);
}

static FARPROC (WINAPI* g_address)(HMODULE, LPCSTR);		// the slot that is changed is the one of this program as well
static FARPROC WINAPI no_list(HMODULE m, LPCSTR name) { return (uintptr_t)name > 0xFFFF && !strcmp(name, "LdrEnumerateLoadedModules") ? nullptr : g_address(m, name); }
static void test_no_list(uint8_t* ode, bool first)
{
	const std::string label = first ? "no list of the modules from the start: " : "no list of the modules later: ";
	uint32_t* const slot = slot_of(GetModuleHandleA(nullptr), "GetProcAddress");
	if (!check(slot != nullptr, "the import of the test")) return;
	const uint32_t was = *slot, other = (uint32_t)(uintptr_t)&no_list;
	g_address = (FARPROC (WINAPI*)(HMODULE, LPCSTR))(uintptr_t)was;
	uint8_t* const code = ode + 0x1800;
	g_full = 0;
	CCodeState state;
	state.Times(50, 90, 60);
	SFull f;
	if (first) write(slot, &other, 4);
	state.Start();
	check(next(state, f, 20000), label + "a first pass");
	if (first) check(f.head.flags & SCF_INCOMPLETE, label + "which is not whole");
	else
	{
		write(slot, &other, 4);
		flip(code);
		bool range = false;
		while (!range && next(state, f, 20000)) range = f.module("ode.dll") && f.module("ode.dll")->m.ranges_found == 1;
		check(range && f.head.flags & SCF_INCOMPLETE, label + "a change of code is told all the same");
		flip(code);
	}
	const uint32_t later = summary(state).later;
	{ const bool good = until([&] { return summary(state).later > later + 2; }, 20000) && summary(state).flags & SCF_INCOMPLETE; check(good, label + "later passes go on and tell it: " + text_of(summary(state))); }
	write(slot, &was, 4);
	{
		const bool good = until([&] { const SSealedCode v = summary(state); return !(v.flags & SCF_INCOMPLETE) && !v.differ && v.modules >= 3; }, 30000);
		check(good, label + "whole again: " + text_of(summary(state)));
	}
}

// Code that is back before the full pass comes to it: every time has its item.
static void test_flash(uint8_t* ode)
{
	uint8_t* const code = ode + 0x1800;
	g_full = 0;
	CCodeState state;
	state.Times(20, 30, 20);
	state.Start();
	SFull f;
	check(next(state, f, 20000), "code that is back at once: the first pass");
	uint32_t nothing = 0;
	for (int i = 0; i < 12; ++i)
	{
		const uint32_t changes = summary(state).changes;
		flip(code);
		for (const ULONGLONG begin = GetTickCount64(); summary(state).changes == changes && GetTickCount64() - begin < 20000;) Sleep(0);
		flip(code);
		Sleep(100);
		if (check(next(state, f, 20000), "code that is back at once: told")) nothing += !f.ranges();
		size_t n;
		while (state.Full(g_full, n)) ++g_full;
	}
	const bool good = until([&] { const SSealedCode v = summary(state); return !v.differ; }, 20000);
	check(good && nothing && !summary(state).not_kept, "code that is back at once: " + std::to_string(nothing) + " times of 12 it was back: " + text_of(summary(state)));
	printf("%u times of 12 the code was back before the full pass came to it\n", nothing);
}

// A program that takes its jump out of a function for every call.
static void test_functions()
{
	uint8_t* const target = (uint8_t*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
	memset(target, 0x90, 128);
	g_full = 0;
	CCodeState state;
	state.Times(1, 5, 1);
	state.Watch(0, "watched", target);
	state.Watch(1, "another", target + 64);
	state.Start();
	SFull f;
	check(next(state, f, 20000), "functions: the first pass");
	bool on = false;
	{
		const bool good = until([&] { on = !on; target[0] = uint8_t(on ? 0xE9 : 0x90); Sleep(15); return summary(state).changes >= 80; }, 60000);
		check(good, "a jump comes and goes: " + text_of(summary(state)));
	}
	SSealedCode v = summary(state);
	check(v.kept >= 2 + CCodeState::kFunctionRepeats && v.kept <= 2 + 2 * CCodeState::kFunctionRepeats, "it is told a few times and takes no more places: " + text_of(v));
	g_full = v.kept;
	// Other functions behind it, while it goes on.
	std::atomic<bool> end(false);
	std::thread noise([&] { while (!end) { target[0] ^= 0xE9 ^ 0x90; Sleep(15); } });
	uint8_t* const timer = (uint8_t*)GetProcAddress(GetModuleHandleA("winmm.dll"), "timeGetTime");
	uint8_t jump[5] = { 0xE9 }, was[5];
	const int32_t way = int32_t(target + 128 - (timer + 5));
	target[128] = 0xC3;
	memcpy(jump + 1, &way, 4);
	memcpy(was, timer, 5);
	write(timer, jump, 5);
	// An item with these bytes in this function; one of the noise may come first.
	const SCodeFunction* found = nullptr;
	const auto told = [&](const char* name, const uint8_t* bytes, size_t n) {
		while (next(state, f, 10000)) if ((found = f.function(name)) != nullptr && !memcmp(found->memory, bytes, n)) return true;
		return false;
	};
	check(told("winmm timeGetTime", jump, 5) && !memcmp(found->file, was, 5), "a jump in a timer behind a function that comes and goes");
	target[64] = 0xE9;
	check(told("another", target + 64, 1), "a jump in another function that is watched");
	write(timer, was, 5);
	check(told("winmm timeGetTime", was, 5), "the timer is back");
	end = true;
	noise.join();
	target[0] = 0xCC;
	check(told("watched", target, 1), "a new state of the function that came and went");
	// All of them change all the time: places are left for the rest.
	for (int i = 0; i < 400; ++i)
	{
		for (int k = 0; k < 2; ++k) target[k * 64] = uint8_t(i);
		Sleep(5);
	}
	Sleep(200);
	v = summary(state);
	check(v.kept <= 1 + CCodeState::kKeptFunctions && v.not_kept > 10, "there is a limit: " + text_of(v));
	g_full = v.kept;
	uint8_t* const own = (uint8_t*)GetModuleHandleA(nullptr) + 0x1200;
	flip(own);
	check(next(state, f, 20000) && f.ranges() == 1, "a change of code is told behind them");
	flip(own);
	state.Stop(INFINITE);
	VirtualFree(target, 0, MEM_RELEASE);
}

static std::atomic<int> g_reads(0), g_lost(0);
// A page of the file does not come, as when a drive is taken away. The same exception as that of Windows.
static void lose_a_page()
{
	if (++g_reads == g_lost) RaiseException(EXCEPTION_IN_PAGE_ERROR, 0, 0, nullptr);
}

// The disk does not give a page of a module's file, at every place where one is read: the pass goes on, the module is told as one without
// a file, with the hashes of its memory, and the next full pass finds all as it should be.
static void test_lost_page(uint8_t* ode)
{
	(void)ode;
	uint32_t with = 0, without = 0;
	int last = 1000000;
	for (int at = 1; at <= last; at += at < 60 ? 1 : last / 40 + 1)
	{
		g_full = 0;
		g_reads = 0;
		g_lost = at;
		CCodeState state;
		state.Times(10, 20, 10);
		state.Disk(lose_a_page);
		state.Start();
		SFull f;
		if (!check(next(state, f, 20000), "a pass although a page is lost, at read " + std::to_string(at))) return;
		const int reads = g_reads;
		uint32_t gone = 0;
		for (const SModuleRead& m : f.modules)
		{
			if (m.m.status == SCM_CHECKED) continue;
			++gone;
			check(m.m.status == SCM_NO_FILE && !m.m.file_size && !m.m.ranges && m.sections.size() > 0, "a module without a file: " + str(m.m.name));
			for (const SCodeSection& s : m.sections) check((s.flags & SCT_MEMORY_ONLY) != 0, "its sections are from the memory");
		}
		check(gone <= 1 && f.ranges() == 0 && f.head.slots_found == 0, "one module at most, and nothing else is told: " + f.text());
		check(!gone || (f.head.flags & SCF_INCOMPLETE), "the pass says that something is missing");
		(gone ? with : without) += 1;
		if (gone)
		{
			check(next(state, f, 20000) && f.modules.size() && f.module("ode.dll") && f.module("ode.dll")->m.status == SCM_CHECKED && !(f.head.flags & SCF_INCOMPLETE) && !f.ranges(), "the next full pass reads it: " + f.text());
		}
		if (at == 1) last = reads;
		check(state.Stop(5000), "ends in time");
	}
	check(with > 10 && without > 5 && (int)(with + without) == last, "pages lost in modules " + std::to_string(with) + " times, for functions " + std::to_string(without) + " times, of " + std::to_string(last));
}

// Another program holds the file of a module: nobody waits for it.
static void test_held(const std::string& path)
{
	const std::string away = path + ".held";
	DeleteFileA(away.c_str());
	MoveFileA(path.c_str(), away.c_str());
	CopyFileA(away.c_str(), path.c_str(), FALSE);		// a new file that no memory belongs to, so that an oplock is given
	const HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, 7, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
	OVERLAPPED o = {};
	o.hEvent = CreateEventA(nullptr, TRUE, FALSE, nullptr);
	DWORD n = 0;
	check(!DeviceIoControl(h, FSCTL_REQUEST_BATCH_OPLOCK, nullptr, 0, nullptr, 0, &n, &o) && GetLastError() == ERROR_IO_PENDING, "an oplock");
	{
		g_full = 0;
		CCodeState state;
		state.Times(10, 20, 10);
		state.Start();
		SFull f;
		check(next(state, f, 10000) && f.module("ode.dll") && f.module("ode.dll")->m.status == SCM_NO_FILE, "a file that another program holds: the pass does not wait: " + f.text());
		CloseHandle(h);
		check(state.Stop(5000), "ends in time");
	}
	CloseHandle(o.hEvent);
	DeleteFileA(path.c_str());
	MoveFileA(away.c_str(), path.c_str());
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
	check(n == 1, "one event is new: " + std::to_string(n));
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

// A second process looks at a thread of its own that is busy, and is stopped and goes on as a whole meanwhile: none of it is told.
static int stopped_child()
{
	const HANDLE busy = CreateThread(nullptr, 0, [](void*) -> DWORD { for (volatile uint32_t i = 0;; i = i + 1) {} }, nullptr, 0, nullptr);
	int told = 0, looks = 0;
	for (const DWORD start = GetTickCount(); GetTickCount() - start < 8000; ++looks) told += StoppedFromOutside(busy);
	printf("a process that is stopped as a whole: %d of %d looks\n", told, looks);
	fflush(stdout);
	TerminateProcess(GetCurrentProcess(), told || looks < 100 ? 1 : 0);
	return 1;
}
static void test_whole_process()
{
	typedef LONG (WINAPI* Fn)(HANDLE);
	const Fn stop = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtSuspendProcess"), go = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtResumeProcess");
	char exe[MAX_PATH], line[MAX_PATH + 20];
	GetModuleFileNameA(nullptr, exe, MAX_PATH);
	sprintf_s(line, "\"%s\" stopped", exe);
	STARTUPINFOA si = { sizeof(si) };
	PROCESS_INFORMATION pi = {};
	if (!check(CreateProcessA(nullptr, line, nullptr, nullptr, TRUE, 0, nullptr, nullptr, &si, &pi) != 0, "a second process")) return;
	while (WaitForSingleObject(pi.hProcess, 0) == WAIT_TIMEOUT) { stop(pi.hProcess); Sleep(2); go(pi.hProcess); Sleep(1); }
	DWORD code = 1;
	GetExitCodeProcess(pi.hProcess, &code);
	check(!code, "a stop of the whole process is not one of the thread");
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
}

// Somebody has suspended the thread: it is woken, and CODE says so from then on.
static void test_stopped_from_outside()
{
	g_full = 0;
	CCodeState state;
	state.Times(10, 20, 10);
	state.Awake();
	check(!state.Thread(), "no thread yet");
	state.Start();
	SFull f;
	check(next(state, f), "the first pass");
	const auto beat = [&] { Sleep(100); state.Awake(); return summary(state); };
	for (int i = 0; i < 50; ++i) beat();
	check(!(summary(state).flags & SCF_OUTSIDE), "nobody has stopped it");
	SuspendThread(state.Thread());
	SuspendThread(state.Thread());
	const uint32_t passes = summary(state).later;
	SSealedCode v = beat();
	check((v.flags & SCF_OUTSIDE) != 0, "stopped from outside");
	check(until([&] { return summary(state).later > passes + 2; }, 20000), "it runs again");
	check((summary(state).flags & SCF_OUTSIDE) != 0, "and it stays");
	check(state.Stop(5000), "ends in time");
	{
		g_full = 0;
		CCodeState other;
		other.Times(10, 20, 10);
		other.Start();
		check(next(other, f), "a pass");
		check(other.Stop(5000), "Stop");
		other.Awake();
		check(!(summary(other).flags & SCF_OUTSIDE), "the end that Stop asks for is none from outside");
	}
	{
		CCodeState other;
		other.Times(10, 20, 10);
		other.Start();
		STurns turns(other.Thread(), 400);
		int beats = 1;
		for (; !(summary(other).flags & SCF_OUTSIDE) && beats < 10; ++beats) { Sleep(100); other.Awake(); }
		check(beats < 6, "turns of 400 us: told at beat " + std::to_string(beats - 1));
	}
	{
		g_full = 0;
		CCodeState other;
		other.Times(10, 20, 10);
		const std::vector<HANDLE> before = events();
		other.Start();
		set_new(before);
		check(WaitForSingleObject(other.Thread(), 20000) == WAIT_OBJECT_0, "the event ends the thread");
		other.Awake();
		check((summary(other).flags & SCF_OUTSIDE) != 0, "an end that Stop has not asked for");
	}
	CCodeState& ended = *new CCodeState;		// for good: the thread may have held anything
	ended.Times(20000, 20000, 10);
	g_full = 0;
	ended.Start();
	check(next(ended, f), "a pass");
	ended.Awake();
	check(!(summary(ended).flags & SCF_OUTSIDE), "a thread that waits between two passes");
	Sleep(300);
	TerminateThread(ended.Thread(), 0);
	WaitForSingleObject(ended.Thread(), 5000);
	ended.Awake();
	check((summary(ended).flags & SCF_OUTSIDE) != 0, "a thread that was ended");
}

// The list of the modules with paths and names that are not easy. Nothing of them takes the others away.
static void test_list(const std::string& folder_a)
{
	const std::wstring folder(folder_a.begin(), folder_a.end());
	std::wstring deep = folder;
	std::vector<std::wstring> made;
	while (deep.size() < 300) { deep += std::wstring(60, L'd') + L"\\"; made.push_back(L"\\\\?\\" + deep); CreateDirectoryW(made.back().c_str(), nullptr); }
	const struct { std::wstring path, load; std::string name; } odd[] = {
		{ folder + L"\xFF58rGame.dll", folder + L"\xFF58rGame.dll", "?rGame.dll" },		// a wide x, which Windows would write as x
		{ folder + L"od\x0117.dll", folder + L"od\x0117.dll", "od?.dll" },
		{ L"\\\\?\\" + deep + L"far.dll", L"\\\\?\\" + deep + L"far.dll", "far.dll" },		// as it was loaded
	};
	std::vector<HMODULE> loaded;
	for (const auto& o : odd)
	{
		check(CopyFileW((folder + L"xrCPU_Pipe.dll").c_str(), o.load.c_str(), FALSE) != 0, "a copy of a DLL");
		loaded.push_back(LoadLibraryW(o.load.c_str()));
		check(loaded.back() != nullptr, "it is loaded");
	}
	SModuleList& list = *new SModuleList;
	check(ListModules(list) && list.whole && list.count > 5, "the list");
	for (size_t i = 0; i < loaded.size(); ++i)
	{
		int found = 0;
		for (uint32_t k = 0; k < list.count; ++k)
			if (list.one[k].base == (uint32_t)(uintptr_t)loaded[i])
			{
				char name[520];
				FileNameOf(list.Path(k), name, sizeof(name));
				check(!_wcsicmp(list.Path(k), odd[i].path.c_str()) && odd[i].name == name, "its path and its name: " + std::string(name));
				const HANDLE h = OpenRead(list.Path(k));
				check(h != INVALID_HANDLE_VALUE, "its file");
				CloseHandle(h);
				++found;
			}
		check(found == 1, "it is in the list once");
	}
	check(list.one[0].base == (uint32_t)(uintptr_t)GetModuleHandleW(nullptr), "the exe is the first");
	delete &list;
	{
		// All three are below the folder of the exe, so they are modules of the game.
		g_full = 0;
		CCodeState state;
		state.Times(10, 20, 10);
		state.Start();
		SFull f;
		check(next(state, f, 20000) && !(f.head.flags & SCF_INCOMPLETE), "a whole pass with them: " + f.text());
		for (const auto& o : odd) check(f.module(o.name.c_str()) && f.module(o.name.c_str())->m.status == SCM_CHECKED, "module " + o.name);
		check(state.Stop(5000), "ends in time");
	}
	for (size_t i = 0; i < loaded.size(); ++i) { FreeLibrary(loaded[i]); DeleteFileW(odd[i].load.c_str()); }
	while (made.size()) { RemoveDirectoryW(made.back().c_str()); made.pop_back(); }
}

static void test_under()
{
	const struct { const wchar_t *path, *folder; bool under; } all[] = {
		{ L"C:\\game\\a.dll", L"c:\\Game", true }, { L"C:\\game\\a.dll", L"C:\\game\\", true }, { L"C:\\games\\a.dll", L"C:\\game", false }, { L"C:\\game\\a.dll", L"", false },
		{ L"\\\\?\\C:\\game\\a.dll", L"C:\\game", true }, { L"C:\\game\\a.dll", L"\\\\?\\C:\\game\\", true }, { L"\\\\?\\D:\\game\\a.dll", L"C:\\game", false },
		{ L"\\\\?\\UNC\\nas\\game\\a.dll", L"\\\\nas\\game", true }, { L"\\\\nas\\game\\a.dll", L"\\\\nas\\game", true }, { L"\\\\nas\\C:\\a.dll", L"C:\\", false },
		{ L"\\\\?\\Volume{1}\\game\\a.dll", L"Volume{1}\\game", false }, { L"\\\\?\\GLOBALROOT\\a.dll", L"\\\\GLOBALROOT", false },
	};
	for (const auto& a : all) check(Under(a.path, a.folder) == a.under, "Under " + std::to_string(&a - all));
}

// Which places below the Windows folder are Windows' own, by the path alone and for loaded modules.
static void test_system_place(const std::string& folder_a)
{
	const struct { const wchar_t* path; bool system; } all[] = {
		{ L"C:\\Windows\\System32\\a.dll", true }, { L"c:\\windows\\syswow64\\A.DLL", true }, { L"\\\\?\\C:\\Windows\\System32\\a.dll", true },
		{ L"C:\\Windows\\WinSxS\\x86_x\\a.dll", true }, { L"C:\\Windows\\System32\\DriverStore\\FileRepository\\n.inf\\b\\a.dll", true },
		{ L"C:\\Windows\\assembly\\NativeImages\\a.dll", true }, { L"C:\\Windows\\Microsoft.NET\\Framework\\v4\\a.dll", true },
		{ L"C:\\Windows\\a.dll", false }, { L"C:\\Windows\\Temp\\a.dll", false }, { L"C:\\Windows\\System32\\Tasks\\a.dll", false }, { L"C:\\Windows\\System32\\spool\\drivers\\color\\a.dll", false },
		{ L"C:\\Windows\\SysWOW64\\DriverStore\\FileRepository\\a.dll", false }, { L"C:\\Windows\\System32\\DriverStore\\a.dll", false }, { L"C:\\Windows\\System32x\\a.dll", false },
		{ L"C:\\Windows\\System32 \\a.dll", false }, { L"C:\\Windows \\System32\\a.dll", false }, { L"C:\\Windows2\\System32\\a.dll", false }, { L"D:\\Windows\\System32\\a.dll", false },
		{ L"C:\\Windows\\SysWOW64\\Tasks:a.dll", false }, { L"C:\\Windows\\System32\\a.dll:b.dll", false }, { L"\\\\?\\C:\\Windows\\System32\\Tasks:a.dll", false },
		{ L"C:\\Windows\\WinSxS\\x:a.dll", false }, { L"C:\\Windows\\System32\\DriverStore\\FileRepository\\n.inf:a.dll", false }, { L"C:\\Windows\\assembly\\temp:a.dll", false },
		{ L"C:\\Windows\\Microsoft.NET\\x\\y:a.dll", false },
		{ L"C:\\Windows\\Tasks\\WinSxS\\a.dll", false }, { L"C:\\Windows\\WinSxS.dll", false }, { L"C:\\Windows", false }, { L"", false },
	};
	for (const auto& a : all)
		check(SystemPlace(a.path, L"C:\\Windows") == a.system && SystemPlace(a.path, L"C:\\Windows\\") == a.system, "SystemPlace " + std::to_string(&a - all));
	check(!SystemPlace(L"\\System32\\a.dll", L""), "SystemPlace without a folder");
	check(SystemPlace(L"\\Device\\HarddiskVolume3\\Windows\\SysWOW64\\a.dll", L"\\Device\\HarddiskVolume3\\Windows") &&
		!SystemPlace(L"\\Device\\HarddiskVolume4\\Windows\\SysWOW64\\a.dll", L"\\Device\\HarddiskVolume3\\Windows"), "SystemPlace, names of devices");

	const auto system = [](const void* base, const std::wstring& path) { return SystemModule((uint32_t)(uintptr_t)base, path.c_str()); };
	SModuleList& list = *new SModuleList;
	check(ListModules(list), "the list");
	wchar_t windows[MAX_PATH], dir[MAX_PATH];
	GetSystemWindowsDirectoryW(windows, MAX_PATH);
	GetSystemDirectoryW(dir, MAX_PATH);
	int own = 0;
	for (uint32_t i = 0; i < list.count; ++i) {
		const bool below = Under(list.Path(i), windows);
		own += below;
		char name[520];
		FileNameOf(list.Path(i), name, sizeof(name));
		check(system((const void*)(uintptr_t)list.one[i].base, list.Path(i)) == below, std::string("a module of this process: ") + name);
	}
	check(own > 5, "modules of Windows");
	delete &list;
	// A DLL of Windows in other places, and one of another file under the name of a place that is right.
	const std::wstring folder(folder_a.begin(), folder_a.end()), in_system = std::wstring(dir) + L"\\version.dll";
	for (const std::wstring& at : { folder + L"place.dll", std::wstring(windows) + L"\\Temp\\srm_place_test.dll" }) {
		if (!CopyFileW(in_system.c_str(), at.c_str(), FALSE)) { printf("no file can be written to a folder of Windows: left out\n"); continue; }
		const HMODULE module = LoadLibraryW(at.c_str());
		check(module && !system(module, at), "a copy in another place");
		check(module && !system(module, in_system), "the loader names a right place, the file is another one");
		FreeLibrary(module);
		DeleteFileW(at.c_str());
	}
	// Memory of which Windows has no name, because no file stands behind it. A header can be copied.
	void* const copy = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
	memcpy(copy, GetModuleHandleW(L"kernel32.dll"), 4096);
	check(!system(copy, std::wstring(dir) + L"\\kernel32.dll") && !system(copy, in_system), "private memory with the header of a DLL of Windows");
	VirtualFree(copy, 0, MEM_RELEASE);
}

// A DLL in a stream of a folder has no further backslash in its path. The name behind the memory has the stream too.
static void test_stream(const std::string& folder_a)
{
	const std::wstring folder(folder_a.begin(), folder_a.end()), at = folder.substr(0, folder.size() - 1) + L":srm_stream.dll";
	wchar_t dir[MAX_PATH];
	GetSystemDirectoryW(dir, MAX_PATH);
	if (!CopyFileW((std::wstring(dir) + L"\\version.dll").c_str(), at.c_str(), FALSE)) { printf("this disk has no streams: left out\n"); return; }
	const HMODULE module = LoadLibraryW(at.c_str());
	check(module != nullptr, "a DLL in a stream is loaded: " + std::to_string(GetLastError()));
	SModuleList& list = *new SModuleList;
	check(ListModules(list), "the list");
	for (uint32_t i = 0; i < list.count; ++i)
		if (list.one[i].base == (uint32_t)(uintptr_t)module) {
			const std::wstring path = list.Path(i), above = folder.substr(0, folder.rfind(L'\\', folder.size() - 2));
			check(path.find(L":srm_stream.dll") != std::wstring::npos, "the loader names the stream");
			wchar_t room[kModuleFileRoom];
			const wchar_t* const now = ModuleFile(list.one[i].base, path.c_str(), room, nullptr);
			check(now && wcsstr(now, L":srm_stream.dll"), "so does the memory");
		}
	delete &list;
	FreeLibrary(module);
	DeleteFileW(at.c_str());
}

// Modules that are unloaded while a list of them is looked at. A module of Windows is one of Windows', or the loader does not have it any more.
static void test_unloaded()
{
	std::atomic<bool> stop(false);
	std::thread other([&] { while (!stop) { const HMODULE m = LoadLibraryW(L"wsock32.dll"), v = LoadLibraryW(L"msimg32.dll"); if (v) FreeLibrary(v); if (m) FreeLibrary(m); } });
	SModuleList& list = *new SModuleList;
	wchar_t windows[MAX_PATH];
	GetSystemWindowsDirectoryW(windows, MAX_PATH);
	int gone = 0, wrong = 0, seen = 0;
	const ULONGLONG from = GetTickCount64();
	while (GetTickCount64() - from < (gone < 3 ? 30000u : 3000u)) {
		if (!ListModules(list)) continue;
		for (uint32_t i = 0; i < list.count; ++i) {
			const uint32_t base = list.one[i].base;
			const wchar_t* const path = list.Path(i);
			if (!wcsstr(path, L"SOCK") && !wcsstr(path, L"sock") && !wcsstr(path, L"msimg")) continue;
			++seen;
			gone += !SystemModule(base, path);
			wrong += !SystemModuleOfList(base, path);
			check(SystemPath(path), "its path is still one of Windows'");
		}
	}
	stop = true;
	other.join();
	void* const room = VirtualAlloc(nullptr, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
	const uint32_t unused = (uint32_t)(uintptr_t)room;
	check(StillLoaded(unused, list.Path(0)), "memory without a file is in use");
	VirtualFree(room, 0, MEM_RELEASE);
	check(ListModules(list) && StillLoaded(list.one[0].base, list.Path(0)) && !StillLoaded(unused, list.Path(0)) && StillLoaded(list.one[0].base, L"C:\\a.dll") && StillLoaded(1, L"") &&
		!StillLoaded((uint32_t)(uintptr_t)GetModuleHandleW(L"kernel32.dll"), L"C:\\a.dll"), "what the loader has");
	delete &list;
	printf("modules that come and go: %d looked at, %d gone meanwhile, %d told wrong\n", seen, gone, wrong);
	check(gone > 0 && !wrong, "modules that were unloaded meanwhile");
}

// The path of an entry differs from the file behind its memory, or there is memory without a file. The module is not told as unloaded, and what stands in
// the memory decides where it lies. Then it is unloaded, and its path decides.
static void test_renamed_entry(const std::string& folder_a)
{
	struct SEntry { LIST_ENTRY links[3]; void* base; void* entry; ULONG size; struct { USHORT length, room; wchar_t* text; } path; };
	struct SFind { void* base; SEntry* entry; };
	typedef LONG (NTAPI* FnAll)(BOOLEAN, void (NTAPI*)(SEntry*, void*, BOOLEAN*), void*);
	const std::wstring at = std::wstring(folder_a.begin(), folder_a.end()) + L"renamed.dll";
	wchar_t dir[MAX_PATH], other[MAX_PATH];
	GetSystemDirectoryW(dir, MAX_PATH);
	GetSystemWindowsDirectoryW(other, MAX_PATH);
	wcscat_s(other, L"\\SysWOW64\\renamed.dll");
	CopyFileW((std::wstring(dir) + L"\\version.dll").c_str(), at.c_str(), FALSE);
	const HMODULE module = LoadLibraryW(at.c_str());
	SFind find = { module, nullptr };
	((FnAll)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrEnumerateLoadedModules"))(FALSE,
		[](SEntry* e, void* ctx, BOOLEAN*) { SFind& f = *(SFind*)ctx; if (e->base == f.base) f.entry = e; }, &find);
	check(module && find.entry, "the entry of the loader");
	if (!module || !find.entry) return;
	const uint32_t base = (uint32_t)(uintptr_t)module;
	const auto was = find.entry->path;
	const USHORT n = (USHORT)(wcslen(other) * sizeof(wchar_t));
	SModuleList& list = *new SModuleList;
	for (int how = 0; how < 3; ++how) {
		// The other path stays (0), with a zero letter that counts (1), or the right one is back behind the list (2).
		find.entry->path = { USHORT(how == 1 ? n + 2 : n), USHORT(n + 2), other };
		check(ListModules(list), "the list");
		if (how == 2) find.entry->path = was;
		std::wstring path;
		for (uint32_t i = 0; i < list.count; ++i)
			if (list.one[i].base == base) path = list.Path(i);
		const std::string what = "a module under another name, " + std::to_string(how);
		check(path == other, what + ": the list has it");
		check(StillLoaded(base, path.c_str()), what + ": it is not gone");
		check(!SystemModuleOfList(base, path.c_str()), what + ": it is none of Windows'");
		find.entry->path = was;
	}
	// Memory without a file.
	void* const room = VirtualAlloc(nullptr, 0x10000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
	const uint32_t at_room = (uint32_t)(uintptr_t)room;
	check(StillLoaded(at_room, other) && !SystemModuleOfList(at_room, other), "memory without a file: not gone, none of Windows'");
	VirtualFree(room, 0, MEM_RELEASE);
	check(!StillLoaded(at_room, other), "free memory: gone");
	delete &list;
	FreeLibrary(module);
	check(!StillLoaded(base, other) && SystemModuleOfList(base, other), "a module that is unloaded: its path decides");
	DeleteFileW(at.c_str());
}

// A DLL that was loaded through the name of its volume, or of a device. Below the working directory lies another file, to which its path would lead
// without the prefix. The path in the list opens the file that was loaded.
static void test_volume(const std::string& folder_a)
{
	const std::wstring folder(folder_a.begin(), folder_a.end()), file = folder + L"volume.dll";
	const auto id = [](HANDLE h) { BY_HANDLE_FILE_INFORMATION i = {}; const bool ok = GetFileInformationByHandle(h, &i) != 0; CloseHandle(h); return ok ? (uint64_t)i.nFileIndexHigh << 32 | i.nFileIndexLow : 0; };
	wchar_t volume[100], old[MAX_PATH], system[MAX_PATH], drive[] = { folder[0], L':', L'\\', 0 };
	GetSystemDirectoryW(system, MAX_PATH);		// a DLL without a manifest: Windows does not load one with it from such a path
	check(GetVolumeNameForVolumeMountPointW(drive, volume, 100) != 0 && CopyFileW((std::wstring(system) + L"\\version.dll").c_str(), file.c_str(), FALSE), "a copy, and the name of its volume");
	GetCurrentDirectoryW(MAX_PATH, old);
	const uint64_t mine = id(OpenLook(file.c_str()));
	SModuleList& list = *new SModuleList;
	for (const std::wstring& front : { std::wstring(volume), L"\\\\?\\GLOBALROOT\\??\\" + std::wstring(drive), L"\\\\.\\" + std::wstring(drive) })
	{
		const std::wstring load = front + file.substr(3), rest = load.substr(4);
		wchar_t temp[MAX_PATH];
		GetTempPathW(MAX_PATH, temp);
		std::wstring at = std::wstring(temp) + L"srm_volume_test\\";
		CreateDirectoryW(at.c_str(), nullptr);
		SetCurrentDirectoryW(at.c_str());
		std::vector<std::wstring> made(1, at);
		if (rest.find(L"??") == std::wstring::npos && rest[1] != L':')		// a name that a folder can have
		{
			for (size_t i = 0, e; (e = rest.find(L'\\', i)) != std::wstring::npos; i = e + 1) { at += rest.substr(i, e - i) + L"\\"; CreateDirectoryW(at.c_str(), nullptr); made.push_back(at); }
			check(CopyFileW((folder + L"ode.dll").c_str(), (at + L"volume.dll").c_str(), FALSE) && GetFileAttributesW(rest.c_str()) != INVALID_FILE_ATTRIBUTES, "another file below the working directory");
		}
		const HMODULE module = LoadLibraryW(load.c_str());
		check(module != nullptr, "it is loaded: " + std::to_string(GetLastError()));
		check(ListModules(list) && list.whole, "the list");
		int found = 0;
		for (uint32_t k = 0; k < list.count; ++k)
			if (list.one[k].base == (uint32_t)(uintptr_t)module)
			{
				++found;
				check(id(OpenLook(list.Path(k))) == mine && id(OpenRead(list.Path(k))) == mine, "its path leads to the file that was loaded");
			}
		check(found == 1, "it is in the list once");
		FreeLibrary(module);
		SetCurrentDirectoryW(old);
		DeleteFileW((at + L"volume.dll").c_str());
		while (made.size()) { RemoveDirectoryW(made.back().c_str()); made.pop_back(); }
	}
	delete &list;
	DeleteFileW(file.c_str());
}

// The file of a loaded DLL is renamed, and another one is put in its place. The path of the loader leads to the other one, ModuleFile to the one that was loaded.
static void test_renamed(const std::string& folder_a)
{
	const std::wstring folder(folder_a.begin(), folder_a.end()), file = folder + L"renamed.dll", away = folder + L"renamed.away", pipe = folder + L"xrCPU_Pipe.dll", other = folder + L"ode.dll";
	const auto id = [](HANDLE h) { BY_HANDLE_FILE_INFORMATION i = {}; const bool ok = GetFileInformationByHandle(h, &i) != 0; CloseHandle(h); return ok ? (uint64_t)i.nFileIndexHigh << 32 | i.nFileIndexLow : 0; };
	const auto now = [](const void* base, const std::wstring& path, uint32_t* budget = nullptr) { wchar_t room[kModuleFileRoom]; const wchar_t* const p = ModuleFile((uint32_t)(uintptr_t)base, path.c_str(), room, budget); return std::wstring(p ? p : L""); };
	DeleteFileW(away.c_str());
	check(CopyFileW(pipe.c_str(), file.c_str(), FALSE) != 0, "a copy");
	const uint64_t mine = id(OpenLook(file.c_str()));
	const HMODULE module = LoadLibraryW(file.c_str());
	uint32_t budget = 400;
	check(module && mine && id(OpenRead(now(module, file, &budget).c_str())) == mine && budget == 400, "the file that was loaded");
	check(MoveFileW(file.c_str(), away.c_str()) && CopyFileW(other.c_str(), file.c_str(), FALSE), "another one in its place");
	check(id(OpenLook(file.c_str())) != mine && id(OpenRead(now(module, file).c_str())) == mine, "the file that was loaded, behind a rename");
	{
		// The pass over the program compares the memory with what lies at the path of the loader.
		g_full = 0;
		CCodeState state;
		state.Times(10, 20, 10);
		state.Start();
		SFull f;
		const bool read = next(state, f, 20000);
		const SModuleRead* const m = f.module("renamed.dll");		// NOT_READ: the other file has parts that the memory has not
		check(read && m && ((m->m.flags & SCM_OTHER_FILE) || (m->m.status == SCM_NOT_READ && (f.head.flags & SCF_INCOMPLETE))), "the pass does not take it for the same file");
		check(state.Stop(5000), "ends in time");
	}
	{
		// Private memory with the header of a DLL: no file stands behind it.
		void* const copy = VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
		memcpy(copy, module, 4096);
		check(now(copy, away).empty() && now(copy, file).empty() && now(copy, folder + L"nothing.dll").empty(), "private memory");
		VirtualFree(copy, 0, MEM_RELEASE);
		check(now(copy, away).empty(), "no memory");
	}
	FreeLibrary(module);
	DeleteFileW(file.c_str());
	DeleteFileW(away.c_str());
}

// The file of a loaded module is a new one, and its list of imports grows and shrinks while it is read. The heap must survive that.
static void test_file_written(const std::string& path)
{
	const std::string away = path + ".away";
	DeleteFileA(away.c_str());
	MoveFileA(path.c_str(), away.c_str());
	CopyFileA(away.c_str(), path.c_str(), FALSE);
	const HANDLE file = CreateFileA(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
	const HANDLE mapping = CreateFileMappingA(file, nullptr, PAGE_READWRITE, 0, 0, nullptr);
	uint8_t* const p = (uint8_t*)MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, 0);
	CPeImage image;
	if (check(p && image.Open(p, GetFileSize(file, nullptr)), "a new file in the place of the old one"))
	{
		const auto raw = [&](uint32_t rva) {
			for (uint32_t i = 0; i < image.Sections(); ++i) if (rva >= image.Section(i).rva && rva - image.Section(i).rva < image.Section(i).raw_size) return image.Section(i).raw + rva - image.Section(i).rva;
			return 0u;
		};
		const uint32_t import = *(uint32_t*)(p + *(uint32_t*)(p + 0x3C) + 24 + 96 + 8);
		volatile uint32_t* const word = (uint32_t*)(p + raw(*(uint32_t*)(p + raw(import))));
		const uint32_t was = *word;
		std::atomic<bool> end(false);
		std::thread writer([&] { while (!end) { *word = 0; Sleep(0); *word = was; Sleep(0); } });
		for (int i = 0; i < 150; ++i)
		{
			CCodeState state;
			state.Times(1, 2, 1);
			state.Start();
			until([&] { return summary(state).full > 0; }, 500);
		}
		end = true;
		writer.join();
		check(HeapValidate(GetProcessHeap(), 0, nullptr) != 0, "a file that is written to while it is read");
	}
	UnmapViewOfFile(p);
	CloseHandle(mapping);
	CloseHandle(file);
	DeleteFileA(path.c_str());
	MoveFileA(away.c_str(), path.c_str());
}

// Words that the loader has moved stand across the border of two pieces: with an odd size many of them do.
static void test_borders(const std::string& folder, const std::string& from)
{
	for (const char* const name : { "xrGame.dll", "xrCore.dll" })
	{
		const std::string path = folder + name;
		CopyFileA((from + name).c_str(), path.c_str(), FALSE);
		const HMODULE m = LoadLibraryExA(path.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
		check(m != nullptr, std::string(name) + " loads");
	}
	g_full = 0;
	CCodeState state;
	state.Window(32771);
	state.Times(50, 90, 60);
	state.Start();
	SFull f;
	const bool there = next(state, f, 60000) && f.module("xrGame.dll") && f.module("xrCore.dll");
	check(there && !f.ranges(), "pieces of an odd size, nothing differs: " + std::to_string(f.ranges()) + " ranges");
	for (const char* const name : { "xrGame.dll", "xrCore.dll" })
	{
		FILE* const file = _fsopen((folder + name).c_str(), "rb", _SH_DENYNO);
		std::vector<uint8_t> head(4096);
		fread(head.data(), 1, head.size(), file);
		fclose(file);
		CPeImage image;
		check(image.OpenHeaders(head.data(), head.size()) && image.Base() != (uint32_t)(uintptr_t)GetModuleHandleA(name), std::string(name) + " does not lie where its file wants to");
	}
	const uint32_t later = summary(state).later;
	check(until([&] { return summary(state).later > later + 1; }, 30000) && !summary(state).changes, "nor do the later passes find anything");
}

// Twice as many threads as processors, all of them at work: the first pass has to end, and later ones have to come in time.
static void test_busy()
{
	SYSTEM_INFO info;
	GetSystemInfo(&info);
	std::atomic<bool> end(false);
	std::vector<std::thread> busy;
	for (DWORD i = 0; i < info.dwNumberOfProcessors * 2; ++i) busy.emplace_back([&] { while (!end) for (volatile int k = 0; k < 100000; ++k) {} });
	Sleep(300);
	g_full = 0;
	{
		CCodeState state;
		state.Times(1000, 1000, 500);
		const ULONGLONG begin = GetTickCount64();
		state.Start();
		const bool first = until([&] { return summary(state).full > 0; }, 40000);
		const ULONGLONG took = GetTickCount64() - begin;
		uint32_t later = 0;
		ULONGLONG last = GetTickCount64(), most = 0;
		while (first && later < 6 && GetTickCount64() - last < 40000)
		{
			Sleep(10);
			const uint32_t now = summary(state).later;
			if (now == later) continue;
			most = GetTickCount64() - last > most ? GetTickCount64() - last : most;
			last = GetTickCount64();
			later = now;
		}
		printf("all processors busy: first pass after %llu ms, at most %llu ms between two later ones that wait 1000 ms\n", took, most);
		check(first && took < 10000, "the first pass ends on a busy PC");
		check(later >= 6 && most < 6000, "later passes come in time on a busy PC");
		end = true;
		for (std::thread& t : busy) t.join();
	}
}

static double thread_ms(CCodeState& state, uint32_t ms)
{
	FILETIME a, b, k, u, k2, u2;
	SSealedCode v, w;
	uint64_t qpc;
	state.Summary(v, qpc);
	GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u);
	Sleep(ms);
	GetProcessTimes(GetCurrentProcess(), &a, &b, &k2, &u2);
	state.Summary(w, qpc);
	const auto of = [](const FILETIME& t) { return double(uint64_t(t.dwHighDateTime) << 32 | t.dwLowDateTime) / 10000; };
	return (of(k2) + of(u2) - of(k) - of(u)) / (w.later - v.later ? w.later - v.later : 1);
}

int main(int argc, char** argv)
{
#ifdef SRM_TEST_X87_24
	unsigned int old_word;
	_controlfp_s(&old_word, _PC_24, _MCW_PC);
#endif
	setvbuf(stdout, nullptr, _IONBF, 0);		// what was printed is there when it ends in a fault
	if (argc < 2) return printf("give the folder binaries/Release\n"), 2;
	if (!strcmp(argv[1], "stopped")) return stopped_child();
	timeGetTime();
	char own[MAX_PATH];
	GetModuleFileNameA(nullptr, own, MAX_PATH);
	*(strrchr(own, '\\') + 1) = 0;
	const std::string folder = own, from = std::string(argv[1]) + "\\";
	for (const char* const name : { "ode.dll", "xrCPU_Pipe.dll", "xrCore.dll" }) CopyFileA((from + name).c_str(), (folder + name).c_str(), FALSE);
	CopyFileA((from + "xrCPU_Pipe.dll").c_str(), (folder + "xrXMLParser_copy.dll").c_str(), FALSE);
	const HMODULE ode = LoadLibraryA((folder + "ode.dll").c_str()), pipe = LoadLibraryA((folder + "xrCPU_Pipe.dll").c_str());
	if (!check(ode && pipe, "the modules load")) return 1;
	{
		CCodeState state;
		SSealedCode v;
		uint64_t qpc;
		state.Summary(v, qpc);
		check(v.state == SCS_NOT_BEGUN && !qpc, "not begun");
		state.Times(50, 90, 60);
		state.Watch(1, "watched", (const void*)&write);
		state.Start();
		state.Start();
		test_changes(state, ode, folder + "ode.dll");
		// A test stops the later passes: CODE says so from then on, also when they go on.
		check(!(summary(state).flags & SCF_STOPPED), "nobody has stopped them");
		state.Pace(CCodeState::PACE_NONE);
		check((summary(state).flags & SCF_STOPPED) != 0, "stopped by a test");
		state.Pace(CCodeState::PACE_USUAL);
		const uint32_t passes = summary(state).later;
		{ const bool good = until([&] { return summary(state).later > passes + 1; }, 20000); check(good && (summary(state).flags & SCF_STOPPED), "it stays when they go on"); }
		printf("%.2f ms of processor time for a later pass over these modules\n", thread_ms(state, 2000));
		test_modules(state, folder);
		check(state.Stop(5000), "ends in time");
	}
	{
		CCodeState state;
		state.Start();
		check(state.Stop(5000), "ends when it has just begun");
	}
	// More changes than there is room for.
	{
		g_full = 0;
		CCodeState state;
		state.Times(1, 2, 1);
		state.Start();
		SFull f;
		check(next(state, f), "a second one");
		uint8_t* const at = (uint8_t*)ode + 0x1800;
		const uint8_t was = *at;
		SSealedCode v = SSealedCode();
		uint64_t qpc;
		for (int i = 0; i < 4000 && v.not_kept < 3; ++i)
		{
			const uint8_t other = uint8_t(*at + 1);
			write(at, &other, 1);
			Sleep(10);
			state.Summary(v, qpc);
		}
		check(v.kept == CCodeState::kKept && v.not_kept >= 3 && v.full == v.kept + v.not_kept, "a process keeps 64 items and counts the others");
		write(at, &was, 1);
	}
	test_no_file((uint8_t*)ode, folder + "ode.dll", false);
	test_no_file((uint8_t*)ode, folder + "ode.dll", true);
	test_pages((uint8_t*)ode, folder + "ode.dll", true);
	test_pages((uint8_t*)ode, folder + "ode.dll", false);
	test_headers((uint8_t*)ode, true);
	test_headers((uint8_t*)ode, false);
	test_no_list((uint8_t*)ode, true);
	test_no_list((uint8_t*)ode, false);
	test_flash((uint8_t*)ode);
	test_functions();
	test_lost_page((uint8_t*)ode);
	test_held(folder + "ode.dll");
	test_stopped_from_outside();
	test_whole_process();
	test_list(folder);
	test_under();
	test_volume(folder);
	test_system_place(folder);
	test_stream(folder);
	test_renamed_entry(folder);
	test_unloaded();
	test_renamed(folder);
	test_busy();
	test_borders(folder, from);
	test_file_written(folder + "ode.dll");
	test_unmapped((uint8_t*)ode, folder);
	printf("%d checks, %d failed\n", g_checks, g_fail);
	TerminateProcess(GetCurrentProcess(), g_fail ? 1 : 0);
}
