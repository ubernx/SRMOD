// See SrmCodeState.h.

#include "SrmCodeState.h"
#include "SrmSystem.h"
#include "../crypto/SrmCrypto.h"
#include "../format/SrmPeImage.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <initializer_list>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

namespace srmd {

namespace {

enum
{
	kWindow = 256 << 10,		// memory that is compared at a time
	kEdge = 8,					// more of it on both sides: a word that is moved may stand across the border
	kBody = 384 << 10,			// the longest CODEFULL
	kHead = 41,					// SCodeHead
	kSummaries = 8,
	kStarvedMs = 1000,			// without processor time between two slices
	kSlowMs = 2000,				// for one pass, which takes a tenth of a second on a quiet PC
	kWorkUs = 3000,				// at the normal priority: work until the next rest
	kTries = 5,
	kUnfilled = 3,				// passes in a row that begin anew because of an import that the loader has not filled in
	kSettles = 6,				// looks at the list of the modules until it stays the same
	kMostAgain = 32,			// later passes until a full one tries again to read what could not be read
	kGap = 16					// differing bytes with fewer equal ones between them are one range
};

// Functions of Windows that the game takes its time from.
struct SKnown { const wchar_t* module; const char* function; const char* name; };
const SKnown kKnown[] = {
	{ L"kernel32.dll", "QueryPerformanceCounter", "kernel32 QueryPerformanceCounter" },
	{ L"kernelbase.dll", "QueryPerformanceCounter", "kernelbase QueryPerformanceCounter" },
	{ L"ntdll.dll", "RtlQueryPerformanceCounter", "ntdll RtlQueryPerformanceCounter" },
	{ L"kernel32.dll", "QueryPerformanceFrequency", "kernel32 QueryPerformanceFrequency" },
	{ L"kernel32.dll", "GetTickCount", "kernel32 GetTickCount" },
	{ L"winmm.dll", "timeGetTime", "winmm timeGetTime" }
};
enum { kKnownCount = sizeof(kKnown) / sizeof(kKnown[0]), kAllFunctions = kKnownCount + CCodeState::kWatched };

struct SLoaded
{
	uint32_t base, size;
	bool engine, windows;		// of the game folder; one of Windows' own (SystemModule)
	char name[kCodeName + 1];
};
struct SList : SModuleList { SLoaded m[kMost]; };		// m: what is asked for more often, of the same modules

// What the last full pass found of a module, for the later ones.
struct SKeptSection { char name[8]; uint32_t rva, size; bool inside; SSha256 hash; };	// inside: of the module; else it was not looked at
struct SKept
{
	uint32_t base, size, sections, slots;
	SSha256 path;
	SKeptSection section[kPeSections];
	uint32_t* slot;				// the values of the table of imports, in the order of the file
};
struct SFunction { uint32_t address; bool read; uint8_t bytes[16]; };
// What the items have told of a function, and how the last pass found it.
struct SToldFunction { SFunction last, state[CCodeState::kFunctionStates]; uint32_t states, repeats; };

struct SResult { size_t n; uint8_t bytes[1]; };

uint32_t Address(const void* p) { return (uint32_t)(uintptr_t)p; }

bool Copy(uint32_t from, void* to, uint32_t n)
{
	SIZE_T got = 0;
	return ReadProcessMemory(GetCurrentProcess(), (const void*)(uintptr_t)from, to, n, &got) && got == n;
}

bool Same(const SFunction& a, const SFunction& b) { return a.address == b.address && a.read == b.read && !memcmp(a.bytes, b.bytes, sizeof(a.bytes)); }

SSealedField Field(const char* s) { const SSealedField f = { s, strlen(s) }; return f; }

// Memory for the time of a function.
struct SRoom
{
	uint8_t* const p;
	explicit SRoom(uint32_t n) : p((uint8_t*)VirtualAlloc(nullptr, n, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)) {}
	~SRoom() { if (p) VirtualFree(p, 0, MEM_RELEASE); }
	SRoom(const SRoom&) = delete;
	SRoom& operator=(const SRoom&) = delete;
};

// A file as Windows maps it: it costs no memory of the process. Its bytes are read inside of DiskGives.
class CView
{
public:
	CView() : m_p(nullptr), m_n(0) {}
	~CView() { Close(); }
	CView(const CView&) = delete;
	CView& operator=(const CView&) = delete;
	bool Open(const wchar_t* path)
	{
		Close();
		const HANDLE file = OpenRead(path);
		if (file == INVALID_HANDLE_VALUE)
			return false;
		LARGE_INTEGER size;
		if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= kPeMaxImage) {
			if (const HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr)) {
				m_p = (const uint8_t*)MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, (SIZE_T)size.QuadPart);
				m_n = m_p ? (uint32_t)size.QuadPart : 0;
				CloseHandle(mapping);
			}
		}
		CloseHandle(file);
		return m_p != nullptr;
	}
	void Close()
	{
		if (m_p)
			UnmapViewOfFile(m_p);
		m_p = nullptr;
		m_n = 0;
	}
	const uint8_t* Bytes() const { return m_p; }
	uint32_t Size() const { return m_n; }
private:
	const uint8_t* m_p;
	uint32_t m_n;
};

}	// namespace

struct CCodeState::SState
{
	HANDLE stop, thread;
	uint32_t least_ms, most_ms, settle_ms;
	volatile long watch_address[kWatched];
	const char* volatile watch_name[kWatched];

	// The thread writes a summary that nobody reads, then its number. It comes back to the same place eight passes later.
	struct SSummary { SSealedCode v; uint64_t qpc; } summary[kSummaries];
	volatile long summary_at, test_pace, test_stopped, outside;
	volatile long ending;		// Stop asks for the end; the event alone may have been set by somebody else
	void (*test_disk)();
	SResult* volatile result[kKept];

	// From here on for the thread only.
	HANDLE heap;
	SSealedCode now;
	uint32_t window;
	bool background, quiet;		// the thread is in the background mode; the processors had idle time
	bool starved;				// that mode was too slow once: never again
	bool unread, blind;			// the last full pass could not read something; the last list could not be taken
	bool unfilled;				// this pass has met an import with the word of the file
	uint32_t refused;			// passes that ended for that, since the last whole one
	bool again;					// it is worth to try that again
	uint32_t again_step, again_in;	// in later passes
	uint64_t ended;				// the end of the last pass
	uint64_t idle, total;		// of all processors, when the thread looked at them last
	ULONGLONG slice, pass;		// when the last slice ended, when the pass began
	uint64_t work;				// and the last rest
	uint64_t frequency;
	wchar_t engine[MAX_PATH];
	SList list, other;
	SKept kept[kCodeModules], fresh[kCodeModules];
	uint32_t kept_count, fresh_count;
	uint32_t known[kKnownCount];	// addresses
	SFunction function[kAllFunctions];
	CSha256Fast hash, of_file, of_memory, of_raw;		// the last three: of a section, for File
	uint8_t from_file[kWindow + 2 * kEdge], from_memory[kWindow + 2 * kEdge], expected[kWindow + 2 * kEdge];
	SPeRange gap[kWindow / kPePage + 3];	// pages of from_memory that nobody may read
	uint32_t gaps;
	uint8_t body[kBody];
	SPeRange left_out[kPeLeftOut];
	SCodeSection section[kPeSections];
	SCodeRange range[kCodeRanges];
	uint8_t range_bytes[kCodeRanges][2][kCodeBytes];
	struct SSlotText { char dll[kCodeName + 1], function[kCodeName + 1]; } slot_text[kCodeSlots];
	SCodeSlot slot[kCodeSlots];
	uint32_t slots, slots_found;
	SSha256 told, told_rest;	// what the last full pass found: all of it, and without the functions
	uint32_t told_functions;	// items that tell of other functions only
	SToldFunction told_function[kAllFunctions];
	uint32_t told_nothing;		// and of those the ones that found no difference any more
	bool in_section;			// a later pass has found other bytes in a section, since the last whole pass

	static DWORD WINAPI Thread(void* p) { ((SState*)p)->Run(); return 0; }
	void Run();
	bool Pace();
	void Background(bool on);
	void Begin() { slice = pass = GetTickCount64(); work = Stamp(); Background(quiet && !starved); }
	bool Wait(uint32_t ms);
	static uint64_t Stamp() { LARGE_INTEGER q; QueryPerformanceCounter(&q); return (uint64_t)q.QuadPart; }
	void Publish(uint8_t state);
	void Hash(const void* p, size_t n, SSha256& out);
	SSha256 Findings(uint8_t flags, const uint8_t* p, size_t n);
	void Keep(uint8_t why, size_t n, size_t functions, uint8_t flags);
	bool Take(SList& to);
	static bool SameEngine(const SList& a, const SList& b);
	int Settle();
	const SLoaded* Where(uint32_t address) const;
	const char* NameAt(uint32_t address) const;
	const wchar_t* PathOf(const SLoaded& m) const { return list.Path((uint32_t)(&m - list.m)); }		// of the list of the pass
	void Memory(uint32_t& regions, uint64_t& bytes, uint64_t& largest) const;
	uint8_t Debuggers() const;
	void Look(SFunction (&out)[kAllFunctions]) const;
	uint32_t LeadsTo(uint32_t address) const;
	void Functions(CByteWriter& w, uint32_t& count);
	bool Module(uint32_t number, const SLoaded& m, CByteWriter& w, SCodeModule& out);
	enum EFile { FILE_DONE, FILE_NOT_THERE, FILE_NO_IMAGE };
	EFile File(uint32_t number, const SLoaded& m, const CView& view, const SKept* before, SKept& k, CByteWriter& w, SCodeModule& out);
	void Disk() { if (test_disk) test_disk(); }
	void Gather(uint32_t base, uint32_t rva, uint32_t n);
	uint32_t Piece(uint32_t base, uint32_t rva, uint32_t n, uint32_t front, uint32_t behind, CSha256Fast& raw);
	bool GapsThere(const SLoaded& m) const;
	uint32_t LeftOutIn(uint32_t rva, uint32_t size, size_t left) const;
	bool MemoryOnly(const SLoaded& m, const SKept* before, SKept& k, CByteWriter& w, SCodeModule& out);
	static bool There(const SLoaded& m, uint32_t rva);
	bool Slots(uint32_t number, const SLoaded& m, const CPeImage& image, const SKept* before, SKept& kept_now);
	int Full(uint8_t why);
	int Later();
	void FreeKept(SKept (&list_of)[kCodeModules], uint32_t& count);
};

// ---------------------------------------------------------------------------------------------
// Small things
// ---------------------------------------------------------------------------------------------

// Between two pieces of work. False: the process ends.
bool CCodeState::SState::Pace()
{
	const ULONGLONG at = GetTickCount64();
	if (background && (at - slice > kStarvedMs || at - pass > kSlowMs)) {
		starved = true;
		Background(false);
	}
	slice = at;
	const bool rest = !background && (Stamp() - work) * 1000000 / frequency > (uint64_t)kWorkUs;
	const bool end = WaitForSingleObject(stop, rest ? 1 : 0) == WAIT_OBJECT_0;
	if (rest)
		work = Stamp();
	return !end;
}

void CCodeState::SState::Background(bool on)
{
	if (on != background)
		SetThreadPriority(GetCurrentThread(), on ? THREAD_MODE_BACKGROUND_BEGIN : THREAD_MODE_BACKGROUND_END);
	background = on;
}

// Outside of a pass, at the normal priority, so that it ends in time. False: the process ends.
bool CCodeState::SState::Wait(uint32_t ms)
{
	Background(false);
	const bool end = WaitForSingleObject(stop, ms) == WAIT_OBJECT_0;
	FILETIME a, b, c;
	if (GetSystemTimes(&a, &b, &c)) {			// the time of the kernel holds the idle time
		const auto of = [](const FILETIME& t) { return (uint64_t)t.dwHighDateTime << 32 | t.dwLowDateTime; };
		const uint64_t idle_now = of(a), total_now = of(b) + of(c);
		if (total_now - total > 5000000) {		// half a second of all processors together, else it says too little
			quiet = (idle_now - idle) * 4 > total_now - total;
			idle = idle_now;
			total = total_now;
		}
	}
	return !end;
}

void CCodeState::SState::Publish(uint8_t state)
{
	const long next = (summary_at + 1) % kSummaries;
	now.state = state;
	summary[next].v = now;
	summary[next].qpc = ended;
	InterlockedExchange(&summary_at, next);
}

void CCodeState::SState::Hash(const void* p, size_t n, SSha256& out)
{
	hash.Update(p, n);
	out = hash.Final();
	if (!hash.Ok())
		out = Sha256(p, n);
}

// The modules of the process. False: the list could not be taken, and 'to' is as it was. This takes the lock of the loader, which the
// game may need too, so never in the background mode, where the thread could hold it for long.
bool CCodeState::SState::Take(SList& to)
{
	const bool was = background;
	Background(false);
	struct SBack { SState& s; bool on; ~SBack() { s.Background(on); } } back = { *this, was };
	if (!ListModules(to))
		return false;
	for (uint32_t i = 0; i < to.count; ++i) {
		SLoaded& m = to.m[i];
		const wchar_t* const path = to.Path(i);
		m.base = to.one[i].base;
		m.size = to.one[i].size;
		m.engine = Under(path, engine);
		m.windows = !m.engine && SystemModuleOfList(m.base, path);
		char name[520];
		FileNameOf(path, name, sizeof(name));
		strncpy_s(m.name, name, _TRUNCATE);
	}
	return true;
}

// The modules of the game only: Windows loads and frees its own all the time.
bool CCodeState::SState::SameEngine(const SList& a, const SList& b)
{
	uint32_t i = 0, k = 0;
	for (;; ++i, ++k) {
		while (i < a.count && !a.m[i].engine) ++i;
		while (k < b.count && !b.m[k].engine) ++k;
		if (i == a.count || k == b.count)
			return i == a.count && k == b.count;
		if (a.m[i].base != b.m[k].base || a.m[i].size != b.m[k].size || wcscmp(a.Path(i), b.Path(k)))
			return false;
	}
}

// Takes the list when it stays the same for a while: the loader may still be at work on a new module, whose imports lead nowhere then.
// 1: it does, or there is none, which a pass can still tell; 0: it changed every time; -1: the process ends.
int CCodeState::SState::Settle()
{
	for (int i = 0; i < (int)kSettles; ++i) {
		const bool first = Take(list);
		if (!Wait(settle_ms))
			return -1;
		if (!first || !Take(other) || SameEngine(list, other))
			return WaitForSingleObject(stop, 0) != WAIT_OBJECT_0 ? 1 : -1;
	}
	return 0;
}

const SLoaded* CCodeState::SState::Where(uint32_t address) const
{
	for (uint32_t i = 0; i < list.count; ++i) {
		if (address >= list.m[i].base && address - list.m[i].base < list.m[i].size)
			return &list.m[i];
	}
	return nullptr;
}

const char* CCodeState::SState::NameAt(uint32_t address) const
{
	const SLoaded* const m = Where(address);
	return m ? m->name : "";
}

void CCodeState::SState::Memory(uint32_t& regions, uint64_t& bytes, uint64_t& largest) const
{
	regions = 0;
	bytes = largest = 0;
	MEMORY_BASIC_INFORMATION i;
	for (const char* at = nullptr; VirtualQuery(at, &i, sizeof(i)) == sizeof(i);) {
		const DWORD execute = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
		if (i.State == MEM_COMMIT && i.Type == MEM_PRIVATE && (i.Protect & execute)) {
			++regions;
			bytes += i.RegionSize;
			largest = i.RegionSize > largest ? i.RegionSize : largest;
		}
		const char* const next = (const char*)i.BaseAddress + i.RegionSize;
		if (next <= at)
			break;
		at = next;
	}
}

uint8_t CCodeState::SState::Debuggers() const
{
	BOOL remote = FALSE;
	CheckRemoteDebuggerPresent(GetCurrentProcess(), &remote);
	return (uint8_t)((IsDebuggerPresent() ? SCF_DEBUGGER : 0) | (remote ? SCF_REMOTE_DEBUGGER : 0));
}

void CCodeState::SState::FreeKept(SKept (&list_of)[kCodeModules], uint32_t& count)
{
	for (uint32_t i = 0; i < count; ++i) {
		if (list_of[i].slot)
			HeapFree(heap, 0, list_of[i].slot);
		list_of[i].slot = nullptr;
	}
	count = 0;
}

// ---------------------------------------------------------------------------------------------
// Functions
// ---------------------------------------------------------------------------------------------

void CCodeState::SState::Look(SFunction (&out)[kAllFunctions]) const
{
	for (uint32_t i = 0; i < (uint32_t)kAllFunctions; ++i) {
		SFunction& f = out[i];
		f.address = i < (uint32_t)kKnownCount ? known[i] : (uint32_t)watch_address[i - kKnownCount];
		memset(f.bytes, 0, sizeof(f.bytes));
		f.read = f.address && Copy(f.address, f.bytes, sizeof(f.bytes));
	}
}

// Where the jumps lead that stand at the beginning of a function, at most eight.
uint32_t CCodeState::SState::LeadsTo(uint32_t address) const
{
	for (int i = 0; i < 8; ++i) {
		uint8_t b[12];
		uint32_t word;
		if (!Copy(address, b, sizeof(b)))
			break;
		// mov edi, edi, the room that Windows leaves for a patch; and with a frame that is made and taken away again, as many
		// functions of kernel32.dll begin that lead to kernelbase.dll.
		static const uint8_t frame[6] = { 0x8B, 0xFF, 0x55, 0x8B, 0xEC, 0x5D };
		const uint32_t skip = !memcmp(b, frame, 6) ? 6 : !memcmp(b, frame, 2) ? 2 : 0;
		if (b[skip] == 0xE9) {
			if (!Copy(address + skip + 1, &word, 4))
				break;
			address += skip + 5 + word;
		}
		else if (b[skip] == 0xEB)
			address += skip + 2 + (uint32_t)(int32_t)(int8_t)b[skip + 1];
		else if (b[skip] == 0xFF && b[skip + 1] == 0x25) {
			if (!Copy(address + skip + 2, &word, 4) || !Copy(word, &word, 4))
				break;
			address = word;
		}
		else if (b[skip] == 0x68 && b[skip + 5] == 0xC3) {			// push, ret
			if (!Copy(address + skip + 1, &word, 4))
				break;
			address = word;
		}
		else
			break;
	}
	return address;
}

void CCodeState::SState::Functions(CByteWriter& w, uint32_t& count)
{
	Look(function);
	CView view;
	CPeImage image;
	const SLoaded* open = nullptr;
	for (uint32_t i = 0; i < (uint32_t)kAllFunctions; ++i) {
		const SFunction& f = function[i];
		if (!f.address)
			continue;
		SCodeFunction v = SCodeFunction();
		const char* const name = i < (uint32_t)kKnownCount ? kKnown[i].name : watch_name[i - kKnownCount];
		v.name = Field(name ? name : "");
		const SLoaded* const m = Where(f.address);
		v.module = Field(m ? m->name : "");
		v.leads_to = Field(NameAt(LeadsTo(f.address)));
		v.rva = m ? f.address - m->base : 0;
		if (f.read) {
			v.flags |= SCU_MEMORY;
			memcpy(v.memory, f.bytes, sizeof(v.memory));
		}
		if (m && m != open) {
			open = nullptr;
			bool good = false;
			auto read = [&] { Disk(); good = image.Open(view.Bytes(), view.Size()); };
			if (view.Open(PathOf(*m)) && DiskGives(read) && good)
				open = m;
		}
		// As the bytes of the file stand in memory: the words that the loader moves are moved.
		uint8_t around[16 + 2 * kEdge];
		bool good = false;
		auto read = [&] {
			Disk();
			good = image.Read(v.rva - kEdge, around, sizeof(around)) && PeUndo(image, v.rva - kEdge, around, sizeof(around), image.Base() - m->base);
		};
		if (m && m == open && v.rva >= (uint32_t)kEdge && DiskGives(read) && good) {
			v.flags |= SCU_FILE;
			memcpy(v.file, around + kEdge, sizeof(v.file));
		}
		Put(w, v);
		++count;
	}
}

// ---------------------------------------------------------------------------------------------
// A module
// ---------------------------------------------------------------------------------------------

bool CCodeState::SState::Slots(uint32_t number, const SLoaded& m, const CPeImage& image, const SKept* before, SKept& kept_now)
{
	struct SWalk { SState& s; const CPeImage& image; uint32_t number; const SLoaded& m; const SKept* before; SKept& kept; bool read, more; uint32_t room; };
	SWalk walk = { *this, image, number, m, before, kept_now, true, false, 0 };
	bool good = image.Imports([](void* ctx, const SPeImport&) { ++((SWalk*)ctx)->room; }, &walk);
	if (walk.room)
		kept_now.slot = (uint32_t*)HeapAlloc(heap, HEAP_ZERO_MEMORY, walk.room * sizeof(uint32_t));
	if (walk.room && !kept_now.slot)
		return false;
	good = image.Imports([](void* ctx, const SPeImport& v) {
		SWalk& w = *(SWalk*)ctx;
		SState& s = w.s;
		// Somebody may write to the file: it can have more entries now than it had for the first walk.
		if (w.kept.slots == w.room) {
			w.more = true;
			return;
		}
		uint32_t value = 0;
		const uint32_t at = w.kept.slots++;			// 0 there: not read
		if (!Copy(w.m.base + v.slot, &value, 4)) {
			w.read = false;
			return;
		}
		uint32_t word;
		s.unfilled |= w.image.Read(v.slot, &word, 4) && word == value;
		w.kept.slot[at] = value;
		const SLoaded* const to = s.Where(value);
		uint8_t flags = to && (to->engine || to->windows) ? 0 : SCP_OUTSIDE;
		if (w.before && at < w.before->slots && w.before->slot[at] && w.before->slot[at] != value)
			flags |= SCP_OTHER_THAN_BEFORE;
		if (!flags)
			return;
		if (s.slots_found++ >= (uint32_t)kCodeSlots)
			return;
		SSlotText& text = s.slot_text[s.slots];
		SCodeSlot& out = s.slot[s.slots++];
		// By their lengths, not up to a terminator: it may be gone.
		const auto copy = [](char (&to_text)[kCodeName + 1], const char* s, size_t n) {
			n = n < (size_t)kCodeName ? n : (size_t)kCodeName;
			memcpy(to_text, s, n);
			to_text[n] = 0;
		};
		copy(text.dll, v.dll, v.dll_n);
		if (v.name)
			copy(text.function, v.name, v.name_n);
		else
			sprintf_s(text.function, "#%u", v.ordinal);
		out.module = w.number;
		out.rva = v.slot;
		out.flags = flags;
		out.dll = Field(text.dll);
		out.function = Field(text.function);
		out.leads_to = Field(to ? to->name : "");
	}, &walk) && good;
	if (!walk.read)
		now.flags |= SCF_INCOMPLETE;
	return good && !walk.more;
}

// Memory of the module that could not be read: it is there, only nobody may read it.
bool CCodeState::SState::There(const SLoaded& m, uint32_t rva)
{
	MEMORY_BASIC_INFORMATION info;
	return VirtualQuery((const void*)(uintptr_t)(m.base + rva), &info, sizeof(info)) && info.State == MEM_COMMIT && Address(info.AllocationBase) == m.base;
}

// Copies memory of a module to from_memory. Pages that nobody may read become zeros and are listed.
void CCodeState::SState::Gather(uint32_t base, uint32_t rva, uint32_t n)
{
	gaps = 0;
	if (Copy(base + rva, from_memory, n))
		return;
	for (uint32_t at = 0, part; at < n; at += part) {
		part = kPePage - (base + rva + at) % kPePage;
		part = part < n - at ? part : n - at;
		if (Copy(base + rva + at, from_memory + at, part))
			continue;
		memset(from_memory + at, 0, part);
		const SPeRange r = { rva + at, part };
		gap[gaps++] = r;
	}
}

// A piece of a section, with 'front' and 'behind' bytes more around it. The piece alone goes into the hash that passes compare with each
// other, and behind it the places that nobody may read. How many of them it has.
uint32_t CCodeState::SState::Piece(uint32_t base, uint32_t rva, uint32_t n, uint32_t front, uint32_t behind, CSha256Fast& raw)
{
	Gather(base, rva - front, front + n + behind);
	raw.Update(from_memory + front, n);
	uint32_t lost = 0;
	for (uint32_t i = 0; i < gaps; ++i) {
		const uint32_t at = gap[i].rva > rva ? gap[i].rva : rva;
		if (at - rva >= n || at >= gap[i].rva + gap[i].n)
			continue;
		raw.Update(&at, sizeof(at));
		++lost;
	}
	return lost;
}

bool CCodeState::SState::GapsThere(const SLoaded& m) const
{
	for (uint32_t i = 0; i < gaps; ++i) {
		if (!There(m, gap[i].rva))
			return false;
	}
	return true;
}

// Bytes of a section that are left out.
uint32_t CCodeState::SState::LeftOutIn(uint32_t rva, uint32_t size, size_t left) const
{
	uint32_t bytes = 0;
	for (size_t l = 0; l < left; ++l) {
		const SPeRange& r = left_out[l];
		// Counted once: only a range that no earlier one holds.
		bool twice = false;
		for (size_t o = 0; o < l && !twice; ++o)
			twice = r.rva >= left_out[o].rva && r.rva - left_out[o].rva < left_out[o].n;
		if (!twice && r.rva >= rva && r.rva - rva < size)
			bytes += r.n;
	}
	return bytes;
}

// A module without a file that says what should stand there: the hashes of its sections, and those of the bytes as they are for the later passes.
bool CCodeState::SState::MemoryOnly(const SLoaded& m, const SKept* before, SKept& k, CByteWriter& w, SCodeModule& v)
{
	now.flags |= SCF_INCOMPLETE;
	again = true;
	CPeImage image;
	if (!Copy(m.base, from_memory, kPePage)) {
		if (!There(m, 0))
			return false;
		v.flags |= SCM_NO_HEADERS;
	}
	else if (image.OpenHeaders(from_memory, kPePage)) {
		v.link_time = image.LinkTime();
		v.image_size = image.ImageSize();
	}
	if (before && before->sections) {		// as the file had them
		k.sections = before->sections;
		memcpy(k.section, before->section, sizeof(k.section));
	}
	else for (uint32_t i = 0; i < image.Sections(); ++i) {
		const SPeSection& s = image.Section(i);
		if (s.writable || !s.size)
			continue;
		SKeptSection& keep = k.section[k.sections++];
		memcpy(keep.name, s.name, sizeof(keep.name));
		keep.rva = s.rva;
		keep.size = s.size;
	}
	// Its own lists of what the loader has changed: without them a hash holds the place where the module happens to lie. They are read
	// from a copy, so that they stay the same.
	const SRoom room(image.Sections() && m.size <= (uint32_t)kPeMaxImage ? m.size : 0);
	CPeImage lists;
	size_t left = 0;
	bool from_zero = false;
	if (room.p) {
		for (uint32_t at = 0; at < m.size; at += window) {
			if (!Pace())
				return false;
			const uint32_t n = m.size - at < window ? m.size - at : window;
			Gather(m.base, at, n);
			if (!GapsThere(m))
				return false;
			memcpy(room.p + at, from_memory, n);
		}
		from_zero = lists.OpenMemory(room.p, m.size, m.base) && lists.LeftOut(left_out, kPeLeftOut, left) && lists.Relocations([](void*, uint32_t) {}, nullptr);
		if (!from_zero)
			v.flags |= SCM_LISTS;
	}
	for (uint32_t i = 0; i < k.sections; ++i) {
		SKeptSection& keep = k.section[i];
		SCodeSection& out = section[v.sections++];
		out = SCodeSection();
		memcpy(out.name, keep.name, sizeof(out.name));
		out.rva = keep.rva;
		out.size = keep.size;
		out.flags = SCT_MEMORY_ONLY | (from_zero ? SCT_FROM_ZERO : 0);
		keep.inside = keep.rva < m.size && keep.size <= m.size - keep.rva;
		if (!keep.inside) {
			if (!There(m, keep.rva))
				return false;
			memset(&keep.hash, 0, sizeof(keep.hash));
			out.flags = SCT_MEMORY_ONLY | SCT_NOT_READ;
			continue;
		}
		CSha256Fast raw, memory_hash;
		for (uint32_t at = 0; at < keep.size; at += window) {
			if (!Pace())
				return false;
			const uint32_t n = keep.size - at < window ? keep.size - at : window;
			const uint32_t front = at ? kEdge : 0, behind = keep.size - at - n < (uint32_t)kEdge ? keep.size - at - n : (uint32_t)kEdge;
			const uint32_t begin = keep.rva + at - front, all = front + n + behind;
			if (Piece(m.base, keep.rva + at, n, front, behind, raw))
				out.flags |= SCT_NOT_READ;
			if (!GapsThere(m))
				return false;
			if (from_zero) {
				PeUndo(lists, begin, from_memory, all, m.base);
				PeLeaveOut(left_out, left, begin, from_memory, all);
				PeLeaveOut(gap, gaps, begin, from_memory, all);
			}
			memory_hash.Update(from_memory + front, n);
		}
		if (from_zero)
			v.left_out += LeftOutIn(keep.rva, keep.size, left);
		keep.hash = raw.Final();
		const SSha256 h = memory_hash.Final();
		memcpy(out.memory_hash, h.b, sizeof(out.memory_hash));
		if (before && before->sections && memcmp(before->section[i].hash.b, keep.hash.b, sizeof(keep.hash.b)))
			out.flags |= SCT_OTHER_THAN_BEFORE;
	}
	if (before && before->slots) {			// for the pass that has the file again
		k.slot = (uint32_t*)HeapAlloc(heap, 0, before->slots * sizeof(uint32_t));
		if (k.slot) {
			memcpy(k.slot, before->slot, before->slots * sizeof(uint32_t));
			k.slots = before->slots;
		}
	}
	Put(w, v);
	for (uint32_t i = 0; i < v.sections; ++i)
		Put(w, section[i]);
	return true;
}

// FILE_NOT_THERE: as Module gives false. This reads from the view, so it may be left in the middle (DiskGives): nothing here has a destructor.
CCodeState::SState::EFile CCodeState::SState::File(uint32_t number, const SLoaded& m, const CView& view, const SKept* before, SKept& k, CByteWriter& w,
	SCodeModule& v)
{
	CPeImage image;
	SSha256 h;
	v.file_size = view.Size();
	for (uint32_t at = 0; at < view.Size(); at += window) {
		if (!Pace())
			return FILE_NOT_THERE;
		const uint32_t n = view.Size() - at < window ? view.Size() - at : window;
		Disk();
		memcpy(from_file, view.Bytes() + at, n);
		hash.Update(from_file, n);
	}
	h = hash.Final();
	if (!hash.Ok())
		h = Sha256(view.Bytes(), view.Size());
	memcpy(v.file_hash, h.b, sizeof(v.file_hash));
	if (!image.Open(view.Bytes(), view.Size()))
		return FILE_NO_IMAGE;
	v.link_time = image.LinkTime();
	v.image_size = image.ImageSize();
	uint32_t time = 0, size = 0;
	if (!Copy(m.base + image.TimeAt(), &time, 4) || !Copy(m.base + image.SizeAt(), &size, 4)) {
		if (!There(m, 0))
			return FILE_NOT_THERE;
		v.flags |= SCM_NO_HEADERS;
		now.flags |= SCF_INCOMPLETE;
		again = true;
	}
	else if (time != image.LinkTime() || size != image.ImageSize())
		v.flags |= SCM_OTHER_FILE;
	if (!Slots(number, m, image, before, k))
		v.flags |= SCM_LISTS;
	// The module was loaded again at the same place, and the loader is at work on it. Or it is only mapped, and nobody fills it in.
	if (unfilled && refused < (uint32_t)kUnfilled)
		return FILE_NOT_THERE;
	size_t left = 0;
	if (!image.LeftOut(left_out, kPeLeftOut, left))
		v.flags |= SCM_LISTS;
	const uint32_t moved = m.base - image.Base();

	for (uint32_t i = 0; i < image.Sections(); ++i) {
		const SPeSection& s = image.Section(i);
		if (s.writable || !s.size)
			continue;
		SCodeSection& out = section[v.sections++];
		SKeptSection& keep = k.section[k.sections++];
		out = SCodeSection();
		memcpy(out.name, s.name, sizeof(out.name));
		memcpy(keep.name, s.name, sizeof(keep.name));
		out.rva = keep.rva = s.rva;
		out.size = keep.size = s.size;
		for (CSha256Fast* const of : { &of_file, &of_memory, &of_raw })
			of->Reset();			// a pass that ended in the middle of a section
		keep.inside = s.rva < m.size && s.size <= m.size - s.rva;
		if (!keep.inside && !There(m, s.rva))
			return FILE_NOT_THERE;
		bool whole = keep.inside, differs = false;
		v.left_out += LeftOutIn(s.rva, s.size, left);
		uint32_t equal = kGap;			// bytes since the last one that differed
		for (uint32_t at = 0; at < s.size; at += window) {
			if (!Pace())
				return FILE_NOT_THERE;
			const uint32_t n = s.size - at < window ? s.size - at : window;
			const uint32_t front = at ? kEdge : 0, behind = s.size - at - n < (uint32_t)kEdge ? s.size - at - n : (uint32_t)kEdge;
			const uint32_t begin = s.rva + at - front, all = front + n + behind;
			Disk();
			image.Read(begin, from_file, all);
			PeLeaveOut(left_out, left, begin, from_file, all);
			of_file.Update(from_file + front, n);
			if (!keep.inside)
				continue;
			if (Piece(m.base, s.rva + at, n, front, behind, of_raw))
				whole = false;
			if (gaps) {
				// What should stand in the pages that nobody may read, so that the words across their borders come out right.
				if (!GapsThere(m))
					return FILE_NOT_THERE;
				image.Read(begin, expected, all);
				PeUndo(image, begin, expected, all, 0u - moved);
				for (uint32_t g = 0; g < gaps; ++g)
					memcpy(from_memory + (gap[g].rva - begin), expected + (gap[g].rva - begin), gap[g].n);
			}
			if (!PeUndo(image, begin, from_memory, all, moved))
				v.flags |= SCM_LISTS;
			PeLeaveOut(left_out, left, begin, from_memory, all);
			const uint8_t *const a = from_file + front, *const b = from_memory + front;
			of_memory.Update(b, n);
			if (!memcmp(a, b, n)) {
				equal = kGap;
				continue;
			}
			differs = true;
			for (uint32_t x = 0; x < n; ++x) {
				if (a[x] == b[x]) {
					equal += equal < (uint32_t)kGap;
					continue;
				}
				const uint32_t rva = s.rva + at + x;
				if (equal >= (uint32_t)kGap && v.ranges_found++ < (uint32_t)kCodeRanges) {
					SCodeRange& r = range[v.ranges];
					uint8_t (&bytes)[2][kCodeBytes] = range_bytes[v.ranges++];
					r.rva = rva;
					r.n = n - x < (uint32_t)kCodeBytes ? n - x : (uint32_t)kCodeBytes;
					memcpy(bytes[0], a + x, r.n);
					memcpy(bytes[1], b + x, r.n);
					r.file = bytes[0];
					r.memory = bytes[1];
				}
				if (v.ranges_found == v.ranges && v.ranges)
					range[v.ranges - 1].length = rva + 1 - range[v.ranges - 1].rva;
				equal = 0;
			}
		}
		h = of_file.Final();
		memcpy(out.file_hash, h.b, sizeof(h.b));
		if (!whole) {
			out.flags |= SCT_NOT_READ;
			now.flags |= SCF_INCOMPLETE;
		}
		if (keep.inside) {
			keep.hash = of_raw.Final();
			h = of_memory.Final();
			if (differs) {
				out.flags |= SCT_DIFFERS;
				memcpy(out.memory_hash, h.b, sizeof(h.b));
			}
		}
		for (uint32_t o = 0; before && o < before->sections; ++o) {
			const SKeptSection& old = before->section[o];
			if (old.rva == keep.rva && old.size == keep.size && memcmp(old.hash.b, keep.hash.b, sizeof(keep.hash.b)))
				out.flags |= SCT_OTHER_THAN_BEFORE;
		}
	}
	for (uint32_t i = 0; i < v.ranges; ++i)
		range[i].n = range[i].n < range[i].length ? range[i].n : range[i].length;
	Put(w, v);
	for (uint32_t i = 0; i < v.sections; ++i)
		Put(w, section[i]);
	for (uint32_t i = 0; i < v.ranges; ++i)
		Put(w, range[i]);
	return FILE_DONE;
}

// False: memory of the module is not there, so the list may be old; or its imports are not filled in; or the process ends.
bool CCodeState::SState::Module(uint32_t number, const SLoaded& m, CByteWriter& w, SCodeModule& v)
{
	v = SCodeModule();
	v.name = Field(m.name);
	SKept& k = fresh[fresh_count++];
	memset(&k, 0, sizeof(k));
	k.base = m.base;
	k.size = m.size;
	const wchar_t* const path = PathOf(m);
	Hash(path, wcslen(path) * sizeof(wchar_t), k.path);
	const SKept* before = nullptr;
	for (uint32_t i = 0; i < kept_count && !before; ++i) {
		if (kept[i].base == m.base && kept[i].size == m.size && !memcmp(kept[i].path.b, k.path.b, sizeof(k.path.b)))
			before = &kept[i];
	}

	CView view;
	v.status = SCM_NO_FILE;
	if (view.Open(path)) {
		const uint32_t slots_before = slots, found_before = slots_found;
		const bool unfilled_before = unfilled;
		EFile done = FILE_NOT_THERE;
		v.status = SCM_CHECKED;
		auto read = [&] { done = File(number, m, view, before, k, w, v); };
		if (!DiskGives(read)) {
			// Nothing of it is written yet. What it has left behind goes, and the module is told as one without a file.
			for (CSha256Fast* const h : { &hash, &of_file, &of_memory, &of_raw })
				h->Reset();
			slots = slots_before;
			slots_found = found_before;
			unfilled = unfilled_before;
			if (k.slot)
				HeapFree(heap, 0, k.slot);
			k.slot = nullptr;
			k.slots = k.sections = 0;
			v = SCodeModule();
			v.name = Field(m.name);
			v.status = SCM_NO_FILE;
		}
		else if (done != FILE_NO_IMAGE)
			return done == FILE_DONE;
		else
			v.status = SCM_NO_IMAGE;
	}
	return MemoryOnly(m, before, k, w, v);
}

// ---------------------------------------------------------------------------------------------
// Passes
// ---------------------------------------------------------------------------------------------

// What a pass has found, without its times and the private memory, which are never the same.
SSha256 CCodeState::SState::Findings(uint8_t flags, const uint8_t* p, size_t n)
{
	SSha256 h;
	hash.Update(&flags, 1);
	hash.Update(&slots_found, sizeof(slots_found));
	hash.Update(p, n);
	h = hash.Final();
	return hash.Ok() ? h : Sha256(p, n);
}

// Makes an item of the body of a pass. A program that takes its jump out of a function and puts it back for every call would use up all
// places, so a pass in which only functions differ needs one that has something new to tell, or has not come and gone often. That
// counts for every function by itself: what one does takes no place from another. Bytes of a section that are back before the pass comes
// to them have their place as well.
void CCodeState::SState::Keep(uint8_t why, size_t n, size_t functions, uint8_t flags)
{
	const SSha256 all = Findings(flags, body + kHead, n - kHead), rest = Findings(flags, body + kHead + functions, n - kHead - functions);
	const bool same = !memcmp(told.b, all.b, sizeof(all.b)), only_functions = !in_section && !(why & (SCR_FIRST | SCR_MODULES)) && !memcmp(told_rest.b, rest.b, sizeof(rest.b));
	told = all;
	told_rest = rest;
	in_section = false;
	if (same && why == SCR_AGAIN)
		return;
	enum { SAME, FRESH, REPEATED, TOO_OFTEN } change[kAllFunctions];
	bool news = !only_functions || (same && told_nothing < (uint32_t)kFunctionRepeats);
	for (uint32_t i = 0; i < (uint32_t)kAllFunctions; ++i) {
		const SFunction& f = function[i];
		SToldFunction& t = told_function[i];
		change[i] = SAME;
		if (!f.address)
			continue;
		bool told_before = t.states == (uint32_t)kFunctionStates;
		for (uint32_t s = 0; s < t.states && !told_before; ++s)
			told_before = Same(t.state[s], f);
		if (!told_before)
			change[i] = FRESH;
		else if (!Same(t.last, f))
			change[i] = t.repeats < (uint32_t)kFunctionRepeats ? REPEATED : TOO_OFTEN;
		news |= change[i] == FRESH || change[i] == REPEATED;
		t.last = f;
	}
	const bool room = news && now.kept < (uint32_t)kKept && !(only_functions && told_functions >= (uint32_t)kKeptFunctions);
	SResult* const r = room ? (SResult*)HeapAlloc(heap, 0, sizeof(SResult) + n) : nullptr;
	if (!r) {
		++now.not_kept;
		return;
	}
	r->n = n;
	memcpy(r->bytes, body, n);
	SSha256 h;
	Hash(body, n, h);
	memcpy(now.digest, h.b, sizeof(now.digest));
	told_functions += only_functions;
	told_nothing += only_functions && same;
	for (uint32_t i = 0; i < (uint32_t)kAllFunctions; ++i) {
		SToldFunction& t = told_function[i];
		if (change[i] == FRESH)
			t.state[t.states++] = function[i];
		t.repeats += only_functions && change[i] == REPEATED;
	}
	InterlockedExchangePointer((void* volatile*)&result[now.kept++], r);
}

// 1: done; 0: the modules changed under it; -1: the process ends.
int CCodeState::SState::Full(uint8_t why)
{
	const ULONGLONG begin = GetTickCount64();
	blind = false;
	if (!(why & (SCR_FIRST | SCR_MODULES))) {
		blind = !Take(other);
		if (!blind && !SameEngine(list, other))
			return 0;
		if (!blind)
			memcpy(&list, &other, sizeof(list));		// with what Windows has loaded meanwhile
	}
	Begin();
	again = unfilled = false;
	now.flags = Debuggers() | (list.whole ? 0 : SCF_INCOMPLETE);
	slots = slots_found = 0;
	FreeKept(fresh, fresh_count);
	CByteWriter w(body + kHead, sizeof(body) - kHead);
	SCodeHead head = SCodeHead();
	Functions(w, head.functions);
	const size_t functions = w.Size();
	uint32_t differ = 0, ranges = 0;
	for (uint32_t i = 0; i < list.count; ++i) {
		if (!list.m[i].engine)
			continue;
		if (head.modules == (uint32_t)kCodeModules) {
			now.flags |= SCF_INCOMPLETE;
			break;
		}
		SCodeModule v;
		const uint32_t slots_before = slots, found_before = slots_found;
		if (!Module(head.modules, list.m[i], w, v)) {
			if (!Pace())
				return -1;
			if (unfilled && refused < (uint32_t)kUnfilled) {
				++refused;
				return 0;
			}
			if (Take(other) && !SameEngine(list, other))
				return 0;
			// It is in the list and its memory is not there: a new pass would find the same.
			SKept& k = fresh[fresh_count - 1];
			k.sections = 0;
			slots = slots_before;
			slots_found = found_before;
			v = SCodeModule();
			v.name = Field(list.m[i].name);
			v.status = SCM_NOT_READ;
			now.flags |= SCF_INCOMPLETE;
			again = true;
			Put(w, v);
		}
		differ += v.ranges_found || (v.flags & SCM_OTHER_FILE) ? 1 : 0;
		ranges += v.ranges_found;
		++head.modules;
	}
	if (!Take(other))
		blind = true;
	else if (!SameEngine(list, other))
		return Pace() ? 0 : -1;
	if (!Pace())
		return -1;
	refused = 0;
	if (blind) {
		now.flags |= SCF_INCOMPLETE;
		again = true;
	}
	for (uint32_t i = 0; i < slots; ++i)
		Put(w, slot[i]);
	head.why = why;
	head.flags = now.flags;
	FILETIME at;
	GetSystemTimeAsFileTime(&at);
	head.at = (uint64_t)at.dwHighDateTime << 32 | at.dwLowDateTime;
	head.took_ms = (uint32_t)(GetTickCount64() - begin);
	Memory(head.regions, head.region_bytes, head.largest);
	head.slots_found = slots_found;
	head.slots = slots;
	CByteWriter front(body, kHead);
	Put(front, head);

	now.modules = head.modules;
	now.differ = differ;
	now.ranges = ranges;
	now.slots = slots_found;
	now.regions = head.regions;
	now.region_bytes = head.region_bytes;
	++now.full;
	const size_t n = kHead + w.Size();
	if (w.Ok() && front.Ok())
		Keep(why, n, functions, now.flags);
	else
		++now.not_kept;
	unread = (now.flags & SCF_INCOMPLETE) != 0;
	again_step = !again ? 0 : !again_step ? 1 : again_step < (uint32_t)kMostAgain ? again_step * 2 : (uint32_t)kMostAgain;
	again_in = again_step;
	ended = Stamp();
	FreeKept(kept, kept_count);
	memcpy(kept, fresh, sizeof(kept));
	kept_count = fresh_count;
	memset(fresh, 0, sizeof(fresh));
	fresh_count = 0;
	return 1;
}

// 0: all as before; -1: the process ends; else SCR_*.
int CCodeState::SState::Later()
{
	int why = 0;
	blind = !Take(other);			// what is known is looked at all the same
	Begin();
	if (!blind && !SameEngine(list, other))
		why |= SCR_MODULES;
	for (uint32_t i = 0; !why && i < kept_count; ++i) {
		const SKept& k = kept[i];
		for (uint32_t s = 0; !why && s < k.sections; ++s) {
			const SKeptSection& old = k.section[s];
			if (!old.inside)
				continue;
			CSha256Fast raw;
			for (uint32_t at = 0; at < old.size; at += window) {
				if (!Pace())
					return -1;
				Piece(k.base, old.rva + at, old.size - at < window ? old.size - at : window, 0, 0, raw);
			}
			const SSha256 h = raw.Final();
			if (memcmp(h.b, old.hash.b, sizeof(h.b))) {
				why |= SCR_BYTES;
				in_section = true;
			}
		}
	}
	SFunction seen[kAllFunctions];
	Look(seen);
	for (uint32_t i = 0; i < (uint32_t)kAllFunctions; ++i) {
		const SFunction &a = function[i], &b = seen[i];
		if (b.address && !Same(a, b))
			why |= SCR_BYTES;
	}
	uint64_t largest;
	Memory(now.regions, now.region_bytes, largest);
	now.flags = (uint8_t)(Debuggers() | (unread || blind ? SCF_INCOMPLETE : 0));
	++now.later;
	ended = Stamp();
	if (why)
		++now.changes;
	else if (again && !--again_in)
		why = SCR_AGAIN;
	return why;
}

void CCodeState::SState::Run()
{
	LARGE_INTEGER f;
	QueryPerformanceFrequency(&f);
	frequency = (uint64_t)f.QuadPart;
	Wait(0);			// from here on it counts how busy the PC is
	quiet = true;
	// These take the lock of the loader, which the game may need too: once, and never in the background mode.
	for (uint32_t i = 0; i < (uint32_t)kKnownCount; ++i) {
		const HMODULE module = GetModuleHandleW(kKnown[i].module);
		known[i] = module ? Address((const void*)GetProcAddress(module, kKnown[i].function)) : 0;
	}
	DWORD_PTR mine = 0, system = 0;
	if (GetProcessAffinityMask(GetCurrentProcess(), &mine, &system) && (mine & ~(DWORD_PTR)1))
		SetThreadAffinityMask(GetCurrentThread(), mine & ~(DWORD_PTR)1);
	const DWORD n = GetModuleFileNameW(nullptr, engine, MAX_PATH);
	wchar_t* const name = n && n < MAX_PATH ? wcsrchr(engine, L'\\') : nullptr;
	if (name)
		name[1] = 0;
	else
		engine[0] = 0;

	uint8_t why = SCR_FIRST;
	for (;;) {
		// The bytes that a pass has found are looked at at once; only a list that has changed needs time to settle.
		int done = 0;
		for (int i = 0; !done && i < kTries; ++i) {
			const int settled = why & (SCR_FIRST | SCR_MODULES) ? Settle() : 1;
			if (settled < 0)
				return;
			if (settled)
				done = Full(why);
			if (!done)
				why |= SCR_MODULES;
		}
		if (done < 0)
			return;
		if (!done)
			now.flags |= SCF_INCOMPLETE;
		Publish((uint8_t)(now.full ? SCS_RUNS : SCS_FIRST));
		for (int found = 0; !found;) {
			uint32_t random = 0;
			RandomBytes(&random, sizeof(random));
			if (!Wait(test_pace == CCodeState::PACE_WITHOUT_PAUSE ? 0 : least_ms + (uint32_t)((uint64_t)(most_ms - least_ms) * random >> 32)))
				return;
			while (test_pace == CCodeState::PACE_NONE)
				if (!Wait(100))
					return;
			found = done ? Later() : SCR_MODULES;		// no full pass came to its end: try again
			if (found < 0)
				return;
			if (done)
				Publish(SCS_RUNS);
			why = (uint8_t)found;
		}
	}
}

// ---------------------------------------------------------------------------------------------

CCodeState::CCodeState() : m_state((SState*)VirtualAlloc(nullptr, sizeof(SState), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE))
{
	// All zero; the hash objects are the only members that zero is not enough for.
	if (m_state)
		for (CSha256Fast* const h : { &m_state->hash, &m_state->of_file, &m_state->of_memory, &m_state->of_raw })
			new (h) CSha256Fast();
	Times(5000, 15000, 500);
	Window(kWindow);
}

CCodeState::~CCodeState()
{
	if (!m_state)
		return;
	if (!Stop(INFINITE))
		return;
	for (CSha256Fast* const h : { &m_state->hash, &m_state->of_file, &m_state->of_memory, &m_state->of_raw })
		h->~CSha256Fast();
	if (m_state->heap)
		HeapDestroy(m_state->heap);
	if (m_state->stop)
		CloseHandle(m_state->stop);
	VirtualFree(m_state, 0, MEM_RELEASE);
}

void CCodeState::Times(uint32_t least_ms, uint32_t most_ms, uint32_t settle_ms)
{
	if (!m_state)
		return;
	m_state->least_ms = least_ms;
	m_state->most_ms = most_ms;
	m_state->settle_ms = settle_ms;
}

void CCodeState::Pace(EPace pace)
{
	if (!m_state)
		return;
	if (pace == PACE_NONE)
		m_state->test_stopped = 1;
	m_state->test_pace = pace;
}

void CCodeState::Window(uint32_t bytes)
{
	if (m_state)
		m_state->window = bytes < (uint32_t)kEdge ? (uint32_t)kEdge : bytes < (uint32_t)kWindow ? bytes : (uint32_t)kWindow;
}

void CCodeState::Watch(uint32_t i, const char* name, const void* address)
{
	if (!m_state || i >= (uint32_t)kWatched)
		return;
	m_state->watch_name[i] = name;
	m_state->watch_address[i] = (long)Address(address);
}

void CCodeState::Start()
{
	if (!m_state || m_state->thread || m_state->summary[m_state->summary_at].v.state == SCS_FAILED)
		return;
	m_state->summary[m_state->summary_at].v.state = SCS_FIRST;
	m_state->heap = HeapCreate(0, 0, 0);
	m_state->stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	if (m_state->heap && m_state->stop)
		m_state->thread = CreateThread(nullptr, 256 << 10, SState::Thread, m_state, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
	if (!m_state->thread)
		m_state->summary[m_state->summary_at].v.state = SCS_FAILED;
}

bool CCodeState::Stop(uint32_t ms)
{
	if (!m_state || !m_state->thread)
		return true;
	InterlockedExchange(&m_state->ending, 1);
	SetEvent(m_state->stop);
	return WaitForSingleObject(m_state->thread, ms) == WAIT_OBJECT_0;
}

void CCodeState::Summary(SSealedCode& out, uint64_t& qpc) const
{
	out = SSealedCode();
	qpc = 0;
	if (!m_state) {
		out.state = SCS_FAILED;
		return;
	}
	const SState::SSummary& s = m_state->summary[InterlockedCompareExchange(&m_state->summary_at, 0, 0)];
	out = s.v;
	if (m_state->test_stopped)
		out.flags |= SCF_STOPPED;
	if (m_state->outside)
		out.flags |= SCF_OUTSIDE;
	qpc = s.qpc;
}

void CCodeState::Awake()
{
	if (m_state && StoppedFromOutside(m_state->thread) && !InterlockedCompareExchange(&m_state->ending, 0, 0))
		m_state->outside = 1;
}

void CCodeState::Disk(void (*reads)())
{
	if (m_state)
		m_state->test_disk = reads;
}

void* CCodeState::Thread() const { return m_state ? m_state->thread : nullptr; }

const uint8_t* CCodeState::Full(uint32_t i, size_t& n) const
{
	n = 0;
	const SResult* const r = m_state && i < (uint32_t)kKept ? (const SResult*)InterlockedCompareExchangePointer((void* volatile*)&m_state->result[i], nullptr, nullptr) : nullptr;
	if (!r)
		return nullptr;
	n = r->n;
	return r->bytes;
}

}	// namespace srmd
