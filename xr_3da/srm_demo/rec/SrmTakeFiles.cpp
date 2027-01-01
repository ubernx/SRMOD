#include "SrmTakeFiles.h"
#include "SrmTakeMachine.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace srmd {

static const wchar_t kClosed[] = L".srdm";
static const wchar_t kOpen[] = L".srdm.part";
static const wchar_t kCopy[] = L".copy";
static const int kLastSuffix = 9999;

// ---------------------------------------------------------------------------------------------
// Names
// ---------------------------------------------------------------------------------------------

static char Lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }
static bool Kept(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; }

// Returns the length of the result. A run of other characters becomes one '_', but none at either end.
static size_t Reduce(const char* text, size_t n, char* out, size_t room)
{
	size_t len = 0;
	bool gap = false;
	for (size_t i = 0; i < n; ++i)
	{
		const char c = Lower(text[i]);
		if (!Kept(c))
		{
			gap = len != 0;
			continue;
		}
		if (len + (gap ? 2 : 1) > room) break;
		if (gap) out[len++] = '_';
		gap = false;
		out[len++] = c;
	}
	out[len] = 0;
	return len;
}

// Windows gives these names to devices, in some versions with any extension.
static bool IsDeviceName(const char* s)
{
	if (!strcmp(s, "con") || !strcmp(s, "prn") || !strcmp(s, "aux") || !strcmp(s, "nul")) return true;
	return strlen(s) == 4 && (!strncmp(s, "com", 3) || !strncmp(s, "lpt", 3)) && s[3] >= '0' && s[3] <= '9';
}

bool ReduceDemoName(const char* text, SDemoBaseName& out)
{
	static_assert(kDemoUserNameMax + 2 <= kDemoBaseMax, "a reduced name fits");
	out.s[0] = 0;
	if (!text) return false;
	size_t n = strlen(text);
	if (n >= 5 && !_strnicmp(text + n - 5, ".srdm", 5)) n -= 5;
	size_t len = Reduce(text, n, out.s, kDemoUserNameMax);
	if (IsDeviceName(out.s))
	{
		out.s[len++] = '_';
		out.s[len] = 0;
	}
	return len != 0;
}

static void DateText(const STakeDate& d, char (&out)[48])
{
	_snprintf_s(out, _TRUNCATE, "srm_%04u-%02u-%02u_%02u-%02u-%02u", d.year, d.month, d.day, d.hour, d.minute, d.second);
}

void SavedDemoName(const char* user_name, const STakeFileFacts& facts, SDemoBaseName& out)
{
	if (ReduceDemoName(user_name, out)) return;
	char date[48], level[sizeof(facts.level)], rta[24];
	DateText(facts.started, date);
	if (!Reduce(facts.level, strnlen(facts.level, sizeof(facts.level) - 1), level, sizeof(level) - 1)) strcpy_s(level, "menu");
	if (facts.has_run) _snprintf_s(rta, _TRUNCATE, "%u-%02u", facts.run_s / 60, facts.run_s % 60);
	else strcpy_s(rta, "norun");
	_snprintf_s(out.s, _TRUNCATE, "%s_%s_%s", date, level, rta);
}

// ---------------------------------------------------------------------------------------------
// Paths
// ---------------------------------------------------------------------------------------------

static bool IsSeparator(wchar_t c) { return c == L'\\' || c == L'/'; }

// out = folder \ name; name may be null. A path near the old limits (247 characters for a folder, 259 for a file)
// gets the prefix that lifts them.
static bool Join(const wchar_t* folder, const wchar_t* name, SDemoPath& out)
{
	static const size_t kPrefixFrom = 240;
	const wchar_t* const fmt = name ? L"%ls%ls\\%ls" : L"%ls%ls";
	const size_t len = wcslen(folder) + (name ? 1 + wcslen(name) : 0);
	const wchar_t* prefix = L"";
	if (len >= kPrefixFrom && wcsncmp(folder, L"\\\\?\\", 4) != 0 && wcsncmp(folder, L"\\\\.\\", 4) != 0)
	{
		prefix = L"\\\\?\\";
		if (IsSeparator(folder[0]) && IsSeparator(folder[1]))
		{
			prefix = L"\\\\?\\UNC\\";
			folder += 2;
		}
	}
	const bool fits = _snwprintf_s(out.s, _TRUNCATE, fmt, prefix, folder, name) >= 0;
	if (!fits) out.s[0] = 0;
	return fits;
}

static uint32_t LastError()
{
	const DWORD e = GetLastError();
	return e ? e : ERROR_GEN_FAILURE;	// 0 would read as success
}

static bool IsTaken(uint32_t e) { return e == ERROR_ALREADY_EXISTS || e == ERROR_FILE_EXISTS; }

static bool IsFolder(const wchar_t* path)
{
	SDemoPath p;
	if (!Join(path, nullptr, p)) return false;
	const DWORD a = GetFileAttributesW(p.s);
	return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

// Creates path and every missing parent.
static uint32_t MakeFolder(const wchar_t* path)
{
	SDemoPath part, p;
	if (IsFolder(path)) return 0;
	wcscpy_s(part.s, path);
	// Back to the nearest folder that is there, then forward again.
	wchar_t* const first = part.s;
	wchar_t* end = first + wcslen(first);
	wchar_t* const last = end;
	while (end > first)
	{
		while (end > first && *end != L'\\') --end;
		*end = 0;
		if (end == first || IsFolder(first)) break;
	}
	if (end == first) return ERROR_PATH_NOT_FOUND;
	while (end < last)
	{
		*end = L'\\';
		end += wcslen(end);
		if (!Join(first, nullptr, p)) return ERROR_FILENAME_EXCED_RANGE;
		if (CreateDirectoryW(p.s, nullptr)) continue;
		const uint32_t e = LastError();
		if (!IsFolder(first)) return e;		// another process may have created it at the same time
	}
	return 0;
}

static bool EndsWith(const wchar_t* name, const wchar_t* end)
{
	const size_t n = wcslen(name), e = wcslen(end);
	return n > e && !_wcsicmp(name + n - e, end);
}

// The length of the name of a take or of a copy without its extension, 0 if it is not the plain name of one.
static size_t StemLength(const wchar_t* name, bool& closed)
{
	closed = false;
	if (!name) return 0;
	const size_t n = wcslen(name);
	if (n >= kDemoFileMax) return 0;
	for (size_t i = 0; i < n; ++i) if (name[i] < 32 || wcschr(L"\\/:*?\"<>|", name[i])) return 0;
	closed = EndsWith(name, kClosed);
	if (closed) return n - wcslen(kClosed);
	return EndsWith(name, kOpen) ? n - wcslen(kOpen) : EndsWith(name, kCopy) ? n - wcslen(kCopy) : 0;
}

// stem + "" or "_2", "_3" ... + extension
static bool Numbered(const wchar_t* stem, int number, const wchar_t* extension, SDemoFileName& out)
{
	if (number < 2) return _snwprintf_s(out.s, _TRUNCATE, L"%ls%ls", stem, extension) >= 0;
	return _snwprintf_s(out.s, _TRUNCATE, L"%ls_%d%ls", stem, number, extension) >= 0;
}

// Moves a file to the first free name in folder. The check for a free name is the move itself.
static uint32_t MoveToFree(const SDemoPath& from, const wchar_t* folder, const wchar_t* stem, SDemoFileName& name, SDemoPath& to)
{
	for (int i = 1; i <= kLastSuffix; ++i)
	{
		if (!Numbered(stem, i, kClosed, name) || !Join(folder, name.s, to)) return ERROR_FILENAME_EXCED_RANGE;
		if (MoveFileExW(from.s, to.s, 0)) return 0;
		const uint32_t e = LastError();
		if (!IsTaken(e)) return e;
	}
	return ERROR_FILE_EXISTS;
}

// ---------------------------------------------------------------------------------------------
// CHeldList
// ---------------------------------------------------------------------------------------------

CHeldList::~CHeldList() { free(m_items); }

SHeldTake* CHeldList::Add()
{
	if (m_count == m_room)
	{
		if (m_room >= 1 << 20) return nullptr;
		const int room = m_room ? m_room * 2 : 16;
		void* const p = realloc(m_items, room * sizeof(SHeldTake));
		if (!p) return nullptr;
		m_items = (SHeldTake*)p;
		m_room = room;
	}
	memset(&m_items[m_count], 0, sizeof(SHeldTake));
	return &m_items[m_count++];
}

const SHeldTake* CHeldList::NewestIdle() const
{
	for (int i = 0; i < m_count; ++i) if (!m_items[i].in_use) return &m_items[i];
	return nullptr;
}

static int __cdecl NewestFirst(const void* pa, const void* pb)
{
	const SHeldTake& a = *(const SHeldTake*)pa;
	const SHeldTake& b = *(const SHeldTake*)pb;
	if (a.mtime != b.mtime) return a.mtime > b.mtime ? -1 : 1;
	return wcscmp(b.name.s, a.name.s);
}

// ---------------------------------------------------------------------------------------------
// CTakeFiles
// ---------------------------------------------------------------------------------------------

CTakeFiles::CTakeFiles()
{
	m_demos.s[0] = m_unsaved.s[0] = 0;
}

uint32_t CTakeFiles::Init(const wchar_t* demos)
{
	m_demos.s[0] = m_unsaved.s[0] = 0;
	if (!demos || !*demos) return ERROR_INVALID_NAME;
	// Room for "\_unsaved\", any file name and the prefix, so that no later function can run out of it.
	const DWORD limit = kDemoPathMax - 10 - kDemoFileMax - 8;
	SDemoPath full;
	const DWORD n = GetFullPathNameW(demos, kDemoPathMax, full.s, nullptr);
	if (!n) return LastError();
	if (n >= limit) return ERROR_FILENAME_EXCED_RANGE;
	for (size_t i = n; i > 0 && IsSeparator(full.s[i - 1]); --i) full.s[i - 1] = 0;
	m_demos = full;
	_snwprintf_s(m_unsaved.s, _TRUNCATE, L"%ls\\_unsaved", full.s);
	return 0;
}

uint32_t CTakeFiles::EnsureFolders() const
{
	if (!m_demos.s[0]) return ERROR_PATH_NOT_FOUND;
	return MakeFolder(m_unsaved.s);
}

uint32_t CTakeFiles::UnsavedPath(const wchar_t* name, SDemoPath& out) const
{
	out.s[0] = 0;
	bool closed;
	if (!m_demos.s[0]) return ERROR_PATH_NOT_FOUND;
	if (!StemLength(name, closed)) return ERROR_INVALID_NAME;
	return Join(m_unsaved.s, name, out) ? 0 : ERROR_FILENAME_EXCED_RANGE;
}

uint32_t CTakeFiles::CreateRunning(const STakeDate& started, SDemoFileName& name, void*& handle) const
{
	return Create(started, kOpen, name, handle);
}

uint32_t CTakeFiles::CreateCopy(const STakeDate& started, SDemoFileName& name, void*& handle) const
{
	return Create(started, kCopy, name, handle);
}

void CTakeFiles::DeleteCopies() const
{
	SDemoPath path;
	if (!m_demos.s[0] || !Join(m_unsaved.s, L"*.copy", path)) return;
	WIN32_FIND_DATAW d;
	const HANDLE find = FindFirstFileW(path.s, &d);
	if (find == INVALID_HANDLE_VALUE) return;
	do
	{
		// Windows refuses a file that a copy is being written to.
		if (!(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && EndsWith(d.cFileName, kCopy)) DeleteHeld(d.cFileName);
	}
	while (FindNextFileW(find, &d));
	FindClose(find);
}

uint32_t CTakeFiles::Create(const STakeDate& started, const wchar_t* extension, SDemoFileName& name, void*& handle) const
{
	handle = nullptr;
	name.s[0] = 0;
	const uint32_t e = EnsureFolders();
	if (e) return e;
	char date[48];
	wchar_t stem[48];
	DateText(started, date);
	_snwprintf_s(stem, _TRUNCATE, L"%hs", date);
	for (int i = 1; i <= kLastSuffix; ++i)
	{
		SDemoPath path;
		SDemoFileName candidate;
		if (!Numbered(stem, i, extension, candidate) || !Join(m_unsaved.s, candidate.s, path)) return ERROR_FILENAME_EXCED_RANGE;
		const HANDLE h = CreateFileW(path.s, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (h != INVALID_HANDLE_VALUE)
		{
			name = candidate;
			handle = h;
			return 0;
		}
		const uint32_t failed = LastError();
		if (!IsTaken(failed)) return failed;
	}
	return ERROR_FILE_EXISTS;
}

uint32_t CTakeFiles::MarkClosed(SDemoFileName& name) const
{
	SDemoPath from, to;
	const uint32_t e = UnsavedPath(name.s, from);
	if (e) return e;
	bool closed;
	SDemoFileName stem = name, closed_name;
	stem.s[StemLength(name.s, closed)] = 0;
	if (closed || EndsWith(name.s, kCopy)) return ERROR_INVALID_NAME;
	const uint32_t failed = MoveToFree(from, m_unsaved.s, stem.s, closed_name, to);
	if (!failed) name = closed_name;
	return failed;
}

uint32_t CTakeFiles::ListHeld(FnReadTakeFacts read, void* context, CHeldList& out) const
{
	out.m_count = 0;
	if (!m_demos.s[0]) return ERROR_PATH_NOT_FOUND;
	SDemoPath path;
	if (!Join(m_unsaved.s, L"*", path)) return ERROR_FILENAME_EXCED_RANGE;
	WIN32_FIND_DATAW d;
	const HANDLE find = FindFirstFileW(path.s, &d);
	if (find == INVALID_HANDLE_VALUE)
	{
		const uint32_t e = LastError();
		return e == ERROR_PATH_NOT_FOUND || e == ERROR_FILE_NOT_FOUND ? 0 : e;
	}
	uint32_t result = 0;
	do
	{
		bool closed;
		if ((d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !StemLength(d.cFileName, closed) || EndsWith(d.cFileName, kCopy)) continue;
		if (!Join(m_unsaved.s, d.cFileName, path)) continue;
		SHeldTake* const t = out.Add();
		if (!t)
		{
			result = ERROR_NOT_ENOUGH_MEMORY;
			break;
		}
		wcscpy_s(t->name.s, d.cFileName);
		t->closed = closed;
		t->bytes = (uint64_t)d.nFileSizeHigh << 32 | d.nFileSizeLow;
		t->mtime = (uint64_t)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime;

		// This open does not allow writers, so it fails while somebody has the file open for writing.
		const HANDLE h = CreateFileW(path.s, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
		if (h == INVALID_HANDLE_VALUE)
		{
			t->in_use = GetLastError() == ERROR_SHARING_VIOLATION;
			continue;
		}
		// The folder entry may lag behind the file.
		LARGE_INTEGER size;
		FILETIME written;
		if (GetFileSizeEx(h, &size)) t->bytes = (uint64_t)size.QuadPart;
		if (GetFileTime(h, nullptr, nullptr, &written)) t->mtime = (uint64_t)written.dwHighDateTime << 32 | written.dwLowDateTime;
		CloseHandle(h);
		t->facts_known = read && read(context, path.s, t->facts);
		if (!t->facts_known) memset(&t->facts, 0, sizeof(t->facts));
		t->facts.level[sizeof(t->facts.level) - 1] = 0;
	}
	while (FindNextFileW(find, &d));
	FindClose(find);
	if (out.m_count) qsort(out.m_items, out.m_count, sizeof(SHeldTake), NewestFirst);
	return result;
}

uint32_t CTakeFiles::MoveToDemos(const wchar_t* held_name, const SDemoBaseName& base, SDemoPath& saved) const
{
	saved.s[0] = 0;
	SDemoPath from, to;
	uint32_t e = UnsavedPath(held_name, from);
	if (e) return e;
	const size_t n = strnlen(base.s, kDemoBaseMax);
	if (!n || n == kDemoBaseMax) return ERROR_INVALID_NAME;
	for (size_t i = 0; i < n; ++i) if (!Kept(base.s[i])) return ERROR_INVALID_NAME;
	e = EnsureFolders();
	if (e) return e;
	wchar_t stem[kDemoBaseMax];
	_snwprintf_s(stem, _TRUNCATE, L"%hs", base.s);
	SDemoFileName name;
	e = MoveToFree(from, m_demos.s, stem, name, to);
	if (!e) saved = to;
	return e;
}

uint32_t CTakeFiles::DeleteHeld(const wchar_t* held_name) const
{
	SDemoPath path;
	const uint32_t e = UnsavedPath(held_name, path);
	if (e) return e;
	return DeleteFileW(path.s) ? 0 : LastError();
}

uint32_t CTakeFiles::Prune(const CHeldList& list, const wchar_t* current, int keep_short, uint64_t max_bytes, uint32_t min_s,
	SPruneResult& result) const
{
	result = SPruneResult();
	const int room = list.Count();
	if (!room) return 0;
	SHeldFile* const files = (SHeldFile*)calloc(room, sizeof(SHeldFile) + sizeof(bool) + sizeof(int));
	if (!files) return ERROR_NOT_ENOUGH_MEMORY;
	int* const index = (int*)(files + room);
	bool* const remove = (bool*)(index + room);
	int count = 0;
	for (int i = 0; i < room; ++i)
	{
		const SHeldTake& t = list[i];
		if (t.in_use) continue;
		SHeldFile& f = files[count];
		f.path = t.name.s;
		f.bytes = t.bytes;
		f.mtime = t.mtime;
		f.run_finished = t.facts.run_finished;
		// What cannot be judged is not thrown away for its number; the size limit still holds.
		f.run_s = t.facts_known || !t.bytes ? t.facts.run_s : UINT32_MAX;
		f.is_current = current && !_wcsicmp(current, t.name.s);
		index[count++] = i;
	}
	Retention(files, count, keep_short, max_bytes, min_s, remove);
	uint32_t error = 0;
	for (int i = 0; i < count; ++i)
	{
		if (remove[i])
		{
			const uint32_t e = DeleteHeld(list[index[i]].name.s);
			if (!e) ++result.removed;
			if (!e || e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) continue;
			++result.failed;
			error = e;
		}
		if (files[i].run_finished) ++result.finished_left;
	}
	free(files);
	return error;
}

uint32_t CTakeFiles::FreeSpace(uint64_t& bytes) const
{
	bytes = 0;
	if (!m_demos.s[0]) return ERROR_PATH_NOT_FOUND;
	SDemoPath path;
	if (!Join(m_demos.s, nullptr, path)) return ERROR_FILENAME_EXCED_RANGE;
	ULARGE_INTEGER n;
	if (!GetDiskFreeSpaceExW(path.s, &n, nullptr, nullptr)) return LastError();
	bytes = n.QuadPart;
	return 0;
}

}
