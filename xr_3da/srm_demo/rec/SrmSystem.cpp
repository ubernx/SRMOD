// See SrmSystem.h.

#include "SrmSystem.h"
#include "../crypto/SrmCrypto.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winternl.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

namespace srmd {

namespace {

const int kLooks = 4;					// at a thread that seems to be suspended
const DWORD kLookMs = 15;				// between two of them
const int kLookUs = 1000, kLookAsks = 200;	// how long one of them lasts at least, and how often it asks

int OnlyPage(unsigned long code) { return code == EXCEPTION_IN_PAGE_ERROR ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH; }

// How often a thread is suspended. Asking changes nothing, but Windows answers from 8.1 on only.
DWORD SuspendCount(HANDLE thread)
{
	typedef NTSTATUS (NTAPI* Fn)(HANDLE, ULONG, PVOID, ULONG, PULONG);
	static const Fn query = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread");
	const ULONG kThreadSuspendCount = 35;
	ULONG count = 0;
	if (query && query(thread, kThreadSuspendCount, &count, sizeof(count), nullptr) >= 0)
		return count;
	count = SuspendThread(thread);
	if (count == (DWORD)-1)
		return 0;
	ResumeThread(thread);
	return count;
}

// What the loader has of a module, as far as it is asked for (LDR_DATA_TABLE_ENTRY).
struct SLoaderEntry { LIST_ENTRY links[3]; void* base; void* entry; ULONG size; UNICODE_STRING path; };

bool Drive(const wchar_t* path) { return path[0] && path[1] == L':' && path[2] == L'\\'; }

// The part of a path that is the same with and without the prefix \\?\, which says little in front of a drive or a server only. Every other
// path stays as it is: behind \\?\Volume{...} it would begin in the working directory without the prefix.
const wchar_t* Body(const wchar_t* path, bool& server)
{
	const bool prefix = !wcsncmp(path, L"\\\\?\\", 4);
	server = prefix ? !_wcsnicmp(path + 4, L"UNC\\", 4) : path[0] == L'\\' && path[1] == L'\\' && path[2] != L'.';
	return server ? path + (prefix ? 8 : 2) : prefix && Drive(path + 4) ? path + 4 : path;
}

// The time stamp and the size of the image in the header of a program. False: it is none.
bool HeaderOf(const uint8_t (&head)[4096], uint32_t out[2])
{
	uint32_t pe;
	memcpy(&pe, head + 0x3C, 4);
	if (pe > sizeof(head) - 84 || memcmp(head + pe, "PE\0\0", 4))
		return false;
	memcpy(&out[0], head + pe + 8, 4);
	memcpy(&out[1], head + pe + 80, 4);
	return true;
}

// The name of the file behind the memory of a module, as Windows has it ("\Device\HarddiskVolume3\..."). It follows a rename.
// Null: it tells none, or one of another form.
union SMappedName { UNICODE_STRING name; wchar_t all[kModuleFileRoom - 20]; };
const wchar_t* MappedName(uint32_t base, SMappedName& room)
{
	typedef NTSTATUS (NTAPI* Fn)(HANDLE, PVOID, ULONG, PVOID, SIZE_T, SIZE_T*);
	static const Fn query = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryVirtualMemory");
	const ULONG kMappedFileName = 2;
	if (!query || query(GetCurrentProcess(), (void*)(uintptr_t)base, kMappedFileName, &room, sizeof(room) - sizeof(wchar_t), nullptr) < 0)
		return nullptr;
	wchar_t* const name = room.name.Buffer;
	name[room.name.Length / sizeof(wchar_t)] = 0;
	return !wcsncmp(name, L"\\Device\\", 8) ? name : nullptr;
}

// The Windows folder, and what MappedName calls it. An empty text: Windows does not tell it.
struct SWindowsFolder
{
	wchar_t path[MAX_PATH], device[MAX_PATH * 2];
	SWindowsFolder()
	{
		// Not GetWindowsDirectory: that can be a folder of the user.
		const UINT n = GetSystemWindowsDirectoryW(path, MAX_PATH);
		if (!n || n >= MAX_PATH)
			path[0] = 0;
		device[0] = 0;
		const HANDLE look = path[0] ? OpenLook(path) : INVALID_HANDLE_VALUE;
		if (look == INVALID_HANDLE_VALUE)
			return;
		const DWORD k = GetFinalPathNameByHandleW(look, device, MAX_PATH * 2, VOLUME_NAME_NT);
		if (!k || k >= MAX_PATH * 2)
			device[0] = 0;
		CloseHandle(look);
	}
};

// Under the lock of the loader: copies and nothing else.
void NTAPI AddModule(const SLoaderEntry* e, void* ctx, BOOLEAN*)
{
	SModuleList& to = *(SModuleList*)ctx;
	if (to.count == (uint32_t)SModuleList::kMost) {
		to.whole = false;
		return;
	}
	SModuleList::SOne& m = to.one[to.count++];
	m.base = (uint32_t)(uintptr_t)e->base;
	m.size = e->size;
	m.path = 0;					// the empty text
	const uint32_t n = e->path.Length / sizeof(wchar_t);
	if (n + 1 > (uint32_t)SModuleList::kText - to.text_n) {
		to.whole = false;
		return;
	}
	wchar_t* const path = to.text + to.text_n;
	memcpy(path, e->path.Buffer, n * sizeof(wchar_t));
	path[n] = 0;
	// The loader has full paths only. Any other one would lead to a file below the working directory.
	if (!Drive(path) && wcsncmp(path, L"\\\\", 2) && wcsncmp(path, L"\\??\\", 4)) {
		to.whole = false;
		return;
	}
	m.path = to.text_n;
	to.text_n += n + 1;
}

typedef NTSTATUS (NTAPI* FnEnumerate)(BOOLEAN, void (NTAPI*)(const SLoaderEntry*, void*, BOOLEAN*), void*);
FnEnumerate Enumerate()
{
	return (FnEnumerate)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "LdrEnumerateLoadedModules");
}

// Under the lock of the loader too.
struct SAsked { uint32_t base; const wchar_t* path; size_t n; bool found; };
void NTAPI LookFor(const SLoaderEntry* e, void* ctx, BOOLEAN*)
{
	SAsked& a = *(SAsked*)ctx;
	const size_t n = e->path.Length / sizeof(wchar_t);
	// As in the list, whose texts end at their first zero letter.
	a.found = a.found || ((uint32_t)(uintptr_t)e->base == a.base && n >= a.n && !memcmp(e->path.Buffer, a.path, a.n * sizeof(wchar_t)) && (n == a.n || !e->path.Buffer[a.n]));
}

const SWindowsFolder& Windows()
{
	static const SWindowsFolder windows;
	return windows;
}

}	// namespace

void* OpenLook(const wchar_t* path)
{
	const auto open = [](const wchar_t* p) {
		return CreateFileW(p, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
	};
	const size_t n = wcslen(path);
	if (n < MAX_PATH || path[1] != L':')
		return open(path);
	// Windows takes a longer one with the prefix only.
	wchar_t* const text = (wchar_t*)malloc((n + 5) * sizeof(wchar_t));
	if (!text)
		return INVALID_HANDLE_VALUE;
	memcpy(text, L"\\\\?\\", 4 * sizeof(wchar_t));
	memcpy(text + 4, path, (n + 1) * sizeof(wchar_t));
	const HANDLE h = open(text);
	free(text);
	return h;
}

void* OpenAgain(void* of, unsigned long share, bool& held, unsigned long& error, uint32_t* patience)
{
	typedef NTSTATUS (NTAPI* Fn)(PHANDLE, ACCESS_MASK, POBJECT_ATTRIBUTES, PIO_STATUS_BLOCK, PLARGE_INTEGER, ULONG, ULONG, ULONG, ULONG, PVOID, ULONG);
	static const Fn create = (Fn)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtCreateFile");
	const NTSTATUS kOplockBreakInProgress = 0x108, kSharingViolation = (NTSTATUS)0xC0000043, kCancelled = (NTSTATUS)0xC0000120;
	const ULONG kOpen = 1, kSequential = 0x4, kSynchronous = 0x20, kNoFolder = 0x40, kCompleteIfOplocked = 0x100;
	UNICODE_STRING none = {};
	OBJECT_ATTRIBUTES at;
	InitializeObjectAttributes(&at, &none, 0, of, nullptr);
	for (;;) {
		IO_STATUS_BLOCK io = {};
		HANDLE h = nullptr;
		const NTSTATUS s = create ? create(&h, FILE_GENERIC_READ, &at, &io, nullptr, 0, share, kOpen, kSequential | kSynchronous | kNoFolder | kCompleteIfOplocked, nullptr, 0) :
			(NTSTATUS)-1;
		held = s == kOplockBreakInProgress;
		error = s >= 0 ? ERROR_SUCCESS : s == kSharingViolation ? ERROR_SHARING_VIOLATION :
			s == kCancelled ? ERROR_OPERATION_ABORTED : ERROR_ACCESS_DENIED;
		if (!held || !patience || !*patience)
			return s >= 0 ? h : INVALID_HANDLE_VALUE;
		CloseHandle(h);
		const DWORD start = GetTickCount();
		Sleep(10);
		const DWORD ms = GetTickCount() - start;
		*patience -= ms < *patience ? ms : *patience;
	}
}

void* OpenRead(const wchar_t* path, uint32_t* budget)
{
	uint32_t patience = !budget || *budget > kOpenPatienceMs ? kOpenPatienceMs : *budget;
	const uint32_t before = patience;
	const HANDLE look = OpenLook(path);
	if (look == INVALID_HANDLE_VALUE)
		return look;
	bool held;
	DWORD error;
	const HANDLE h = OpenAgain(look, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, held, error, &patience);
	if (budget)
		*budget -= before - patience;
	CloseHandle(look);
	if (!held)
		return h;
	CloseHandle(h);
	return INVALID_HANDLE_VALUE;
}

bool CopyView(void* to, const void* view, uint32_t n)
{
	__try {
		memcpy(to, view, n);
	}
	__except (OnlyPage(GetExceptionCode())) {
		return false;
	}
	return true;
}

bool DiskGives(void (*work)(void* ctx), void* ctx)
{
	__try {
		work(ctx);
	}
	__except (OnlyPage(GetExceptionCode())) {
		return false;
	}
	return true;
}

bool StoppedFromOutside(void* thread)
{
	if (!thread)
		return false;
	for (int i = 0; i < kLooks; ++i) {
		if (i)
			Sleep(kLookMs);
		if (WaitForSingleObject(thread, 0) != WAIT_TIMEOUT)
			return true;					// it has ended
		// All of the time and not one moment: when a stop of the whole process ends, this thread may run a few microseconds before the other one does,
		// and it asks just then, because its own rest was over long ago.
		LARGE_INTEGER frequency, begin, now;
		QueryPerformanceFrequency(&frequency);
		QueryPerformanceCounter(&begin);
		int asks = 0, stopped = 0;		// the time alone may go by in another stop
		do {
			// Not the first 0 ends it: a thread that is suspended again and again goes on for a moment in between.
			stopped += SuspendCount(thread) != 0;
			YieldProcessor();		// and not SwitchToThread, which on a full PC gives some milliseconds away each time
			QueryPerformanceCounter(&now);
		} while (++asks < kLookAsks || (now.QuadPart - begin.QuadPart) * 1000000 < kLookUs * frequency.QuadPart);
		if (stopped * 2 <= asks)
			return false;
	}
	for (DWORD left = 2; left > 1 && left != (DWORD)-1;)
		left = ResumeThread(thread);
	return true;
}

void COddMoment::Choose(uint64_t from_us, uint64_t span_us)
{
	uint32_t random = 0;
	RandomBytes(&random, sizeof(random));
	m_at = from_us + (span_us * random >> 32) + 1;
}

bool COddMoment::Due(uint64_t t_us)
{
	if (!m_at || t_us < m_at)
		return false;
	m_at = 0;
	return true;
}

bool ListModules(SModuleList& to)
{
	// CreateToolhelp32Snapshot gives names in the code page, and no list at all while one path has 256 letters or more.
	const FnEnumerate all = Enumerate();
	if (!all)
		return false;
	to.count = 0;
	to.text[0] = 0;
	to.text_n = 1;
	to.whole = true;
	return all(FALSE, AddModule, &to) >= 0 && to.count;
}

const wchar_t* ModuleFile(uint32_t base, const wchar_t* loaded_from, wchar_t (&room)[kModuleFileRoom], uint32_t* budget)
{
	const wchar_t kFront[] = L"\\\\?\\GLOBALROOT";
	const size_t front = sizeof(kFront) / sizeof(wchar_t) - 1;
	SMappedName mapped;
	const void* const at = (const void*)(uintptr_t)base;
	if (const wchar_t* const name = MappedName(base, mapped)) {
		memcpy(room, kFront, sizeof(kFront));
		memcpy(room + front, name, (wcslen(name) + 1) * sizeof(wchar_t));		// the text stands in 'mapped' too, so there is room for it
		const HANDLE look = OpenLook(room);
		if (look != INVALID_HANDLE_VALUE) {
			CloseHandle(look);
			return room;
		}
	}
	// Windows has no name for memory that somebody filled himself either, and a header is copied easily.
	MEMORY_BASIC_INFORMATION memory;
	if (!VirtualQuery(at, &memory, sizeof(memory)) || memory.Type != MEM_IMAGE)
		return nullptr;
	const HANDLE file = OpenRead(loaded_from, budget);
	if (file == INVALID_HANDLE_VALUE)
		return nullptr;
	uint8_t head[4096] = {};
	uint32_t there[2], here[2];
	DWORD got = 0;
	SIZE_T copied = 0;
	bool same = ReadFile(file, head, sizeof(head), &got, nullptr) && HeaderOf(head, there);
	CloseHandle(file);
	same = same && ReadProcessMemory(GetCurrentProcess(), at, head, sizeof(head), &copied) && HeaderOf(head, here) && !memcmp(there, here, sizeof(here));
	return same ? loaded_from : nullptr;
}

bool Under(const wchar_t* path, const wchar_t* folder)
{
	bool a, b;
	path = Body(path, a);
	folder = Body(folder, b);
	const size_t n = wcslen(folder);
	return n && a == b && !_wcsnicmp(path, folder, n) && (folder[n - 1] == L'\\' || path[n] == L'\\');
}

bool SystemPlace(const wchar_t* path, const wchar_t* windows)
{
	if (!Under(path, windows))
		return false;
	bool unused;
	const size_t n = wcslen(Body(windows, unused));
	path = Body(path, unused) + n;
	path += *path == L'\\';
	if (wcschr(path, L':'))
		return false;
	static const wchar_t* const kBelow[] = { L"WinSxS\\", L"System32\\DriverStore\\FileRepository\\", L"assembly\\", L"Microsoft.NET\\" };
	for (const wchar_t* below : kBelow)
		if (!_wcsnicmp(path, below, wcslen(below)))
			return true;
	return (!_wcsnicmp(path, L"System32\\", 9) || !_wcsnicmp(path, L"SysWOW64\\", 9)) && !wcschr(path + 9, L'\\');
}

bool SystemModule(uint32_t base, const wchar_t* loaded_from)
{
	const SWindowsFolder& windows = Windows();
	if (!SystemPlace(loaded_from, windows.path))
		return false;
	SMappedName mapped;
	const wchar_t* const name = windows.device[0] ? MappedName(base, mapped) : nullptr;
	if (name)
		return SystemPlace(name, windows.device);
	wchar_t room[kModuleFileRoom];
	return ModuleFile(base, loaded_from, room, nullptr) != nullptr;
}

bool SystemPath(const wchar_t* path) { return SystemPlace(path, Windows().path); }

bool StillLoaded(uint32_t base, const wchar_t* loaded_from)
{
	const FnEnumerate all = Enumerate();
	SAsked asked = { base, loaded_from, wcslen(loaded_from), false };
	if (!all || !asked.n || all(FALSE, LookFor, &asked) < 0 || asked.found)
		return true;
	// The loader's text may have changed and not the module. What stands in the memory now says more.
	MEMORY_BASIC_INFORMATION memory;
	if (!VirtualQuery((const void*)(uintptr_t)base, &memory, sizeof(memory)) || memory.State == MEM_FREE)
		return false;
	if (memory.Type != MEM_IMAGE)
		return true;
	SMappedName mapped;
	const SWindowsFolder& windows = Windows();
	const wchar_t* const name = windows.device[0] ? MappedName(base, mapped) : nullptr;
	return !name || !SystemPlace(name, windows.device);
}

bool SystemModuleOfList(uint32_t base, const wchar_t* loaded_from)
{
	if (!SystemPath(loaded_from))
		return false;
	for (int i = 0; i < kLooksAtModule; ++i)
		if (SystemModule(base, loaded_from) || !StillLoaded(base, loaded_from))
			return true;
	return false;
}

void FileNameOf(const wchar_t* path, char* out, int cap)
{
	const wchar_t* const slash = wcsrchr(path, L'\\');
	const wchar_t* const name = slash ? slash + 1 : path;
	const bool any = GetACP() == CP_UTF8;		// it has all letters, and the call takes neither of the two then
	if (!WideCharToMultiByte(CP_ACP, any ? 0 : WC_NO_BEST_FIT_CHARS, name, -1, out, cap, any ? nullptr : "?", nullptr) || !out[0])
		strcpy_s(out, cap, "?");
}

}	// namespace srmd
