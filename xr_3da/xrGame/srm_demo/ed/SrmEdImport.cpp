// The import of demos (SrmEdImport.h): no engine header and no precompiled header. Part of SrmGameUnitEdPure.cpp, after
// the files that must not see windows.h; built alone by tests/srm_import_test.cpp.

#ifndef WIN32_LEAN_AND_MEAN
#	define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#	define NOMINMAX
#endif
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "SrmEdImport.h"

namespace srmd { namespace ed {

namespace import_detail {

const wchar_t	c_temp_prefix[]	= L"~srm_import_";
const wchar_t	c_last_file[]	= L"import_from.txt";
const DWORD		c_chunk			= 1 << 20;		// bytes per read of a copy

volatile long	s_temp_serial	= 0;

bool separator(wchar_t c) { return c == L'\\' || c == L'/'; }

bool blank(wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == 0x00a0 || c == 0x3000 || c == 0xfeff; }

bool ends_with(const wchar_t* text, const wchar_t* end)
{
	const size_t n = wcslen(text), e = wcslen(end);
	return n > e && !_wcsicmp(text + n - e, end);
}

// out = folder \ name, without a doubled separator. False: it does not fit.
bool join(const wchar_t* folder, const wchar_t* name, wchar_t* out, size_t cap)
{
	const size_t n = wcslen(folder);
	const wchar_t* between = n && separator(folder[n - 1]) ? L"" : L"\\";
	return _snwprintf_s(out, cap, _TRUNCATE, L"%s%s%s", folder, between, name) >= 0;
}

// Separators at the end go, but not the one of a drive ("C:\") or of a root.
void trim_separators(wchar_t* path)
{
	size_t n = wcslen(path);
	while (n > 1 && separator(path[n - 1]) && !(n == 3 && path[1] == L':'))
		path[--n] = 0;
}

// The full path, without a separator at its end. False: it does not fit or is no path.
bool full_path(const wchar_t* path, wchar_t* out, size_t cap)
{
	const DWORD n = GetFullPathNameW(path, DWORD(cap), out, NULL);
	if (!n || n >= cap)
		return false;
	trim_separators(out);
	return true;
}

bool is_folder(const wchar_t* path)
{
	const DWORD a = GetFileAttributesW(path);
	return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool make_folder(const wchar_t* path)
{
	return CreateDirectoryW(path, NULL) || GetLastError() == ERROR_ALREADY_EXISTS;
}

uint32_t last_error()
{
	const DWORD e = GetLastError();
	return e ? e : ERROR_GEN_FAILURE;		// 0 would read as success
}

uint64_t file_size(const WIN32_FIND_DATAW& d) { return uint64_t(d.nFileSizeHigh) << 32 | d.nFileSizeLow; }

// A demo: *.srdm, a file.
bool demo_entry(const WIN32_FIND_DATAW& d)
{
	return !(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && ends_with(d.cFileName, L".srdm");
}

// A new temporary file demos\~srm_import_<pid>_<n>.tmp, created for writing. Others may read it and rename or delete
// it (the reader and the move), nobody else may write it.
HANDLE create_temp(const wchar_t* demos, wchar_t (&path)[kImpPath])
{
	for (int tries = 0; tries < 100; ++tries)
	{
		wchar_t name[64];
		_snwprintf_s(name, _TRUNCATE, L"%s%lu_%ld.tmp", c_temp_prefix, GetCurrentProcessId(), InterlockedIncrement(&s_temp_serial));
		if (!join(demos, name, path, kImpPath))
			return INVALID_HANDLE_VALUE;
		const HANDLE h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
		if (h != INVALID_HANDLE_VALUE || GetLastError() != ERROR_FILE_EXISTS)
			return h;
	}
	SetLastError(ERROR_FILE_EXISTS);
	return INVALID_HANDLE_VALUE;
}

// Up to the closing quote of a text that begins with one.
void unquote(wchar_t* text)
{
	if (text[0] != L'"')
		return;
	const size_t n = wcslen(text);
	memmove(text, text + 1, n * sizeof(wchar_t));
	if (wchar_t* close = wcschr(text, L'"'))
		*close = 0;
}

void trim_blanks(wchar_t* text)
{
	size_t n = wcslen(text), first = 0;
	while (first < n && blank(text[first]))
		++first;
	while (n > first && blank(text[n - 1]))
		--n;
	memmove(text, text + first, (n - first) * sizeof(wchar_t));
	text[n - first] = 0;
}

// 1 to 63 of a-z 0-9 _ - (srmui::CamNameValid): the editor reads no other project name.
bool project_name(const wchar_t* stem, size_t n)
{
	if (!n || n > 63)
		return false;
	for (size_t i = 0; i < n; ++i)
	{
		const wchar_t c = stem[i];
		if (!((c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9') || c == L'_' || c == L'-'))
			return false;
	}
	return true;
}

// <name>_old<n>: a file that the editor put aside (AsideName, SrmEdCommands.cpp).
bool aside_name(const wchar_t* stem, size_t n)
{
	while (n && stem[n - 1] >= L'0' && stem[n - 1] <= L'9')
		--n;
	return stem[n] != L'.' && stem[n] != 0 && n > 4 && !wcsncmp(stem + n - 4, L"_old", 4);
}

bool letter_or_digit(const char* text)
{
	for (; *text; ++text)
		if ((*text >= 'a' && *text <= 'z') || (*text >= 'A' && *text <= 'Z') || (*text >= '0' && *text <= '9'))
			return true;
	return false;
}

// Copies a file to path through a temporary name in demos\ that nobody else writes; never replaces a file. The time of
// the source is kept, its attributes are not (a read-only project could not be saved by the editor). The temporary file
// is held open until it has its name, so that ImpCleanLeftovers of another game leaves it alone. 0, ERROR_FILE_EXISTS:
// the name is taken; else a Windows error.
uint32_t copy_small(const wchar_t* source, const wchar_t* demos, const wchar_t* path)
{
	const HANDLE in = CreateFileW(source, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
		FILE_FLAG_SEQUENTIAL_SCAN, NULL);
	if (in == INVALID_HANDLE_VALUE)
		return last_error();
	wchar_t temp[kImpPath];
	const HANDLE out = create_temp(demos, temp);
	const DWORD chunk = 64 << 10;
	char* const buffer = out != INVALID_HANDLE_VALUE ? (char*)malloc(chunk) : NULL;
	uint32_t e = out == INVALID_HANDLE_VALUE ? last_error() : buffer ? 0 : ERROR_NOT_ENOUGH_MEMORY;
	while (!e)
	{
		DWORD got = 0, put = 0;
		if (!ReadFile(in, buffer, chunk, &got, NULL))
			e = last_error();
		else if (!got)
			break;
		else if (!WriteFile(out, buffer, got, &put, NULL) || put != got)
			e = last_error();
	}
	free(buffer);
	FILETIME written;
	if (!e && (!GetFileTime(in, NULL, NULL, &written) || !SetFileTime(out, NULL, NULL, &written) || !FlushFileBuffers(out)))
		e = last_error();
	CloseHandle(in);
	if (out == INVALID_HANDLE_VALUE)
		return e;
	const HANDLE hold = !e ? CreateFileW(temp, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
		0, NULL) : INVALID_HANDLE_VALUE;
	if (!e && hold == INVALID_HANDLE_VALUE)
		e = last_error();
	CloseHandle(out);
	if (!e && !MoveFileExW(temp, path, 0))
	{
		e = last_error();
		if (e == ERROR_ALREADY_EXISTS)
			e = ERROR_FILE_EXISTS;
	}
	if (e)
		DeleteFileW(temp);
	if (hold != INVALID_HANDLE_VALUE)
		CloseHandle(hold);
	return e;
}

void append(char* out, size_t cap, const char* text)
{
	strncat_s(out, cap, text, _TRUNCATE);
}

}	// namespace import_detail

using namespace import_detail;

// ---------------------------------------------------------------------------------------------
// Names

size_t EdStemLength(const wchar_t* name)
{
	static const wchar_t* const ends[2] = { L".srdm", L".srdm.part" };
	const size_t n = wcslen(name);
	for (int i = 0; i < 2; ++i)
	{
		const size_t e = wcslen(ends[i]);
		if (n > e && !_wcsicmp(name + n - e, ends[i]))
			return n - e;
	}
	return 0;
}

uint32_t EdMoveToFree(const wchar_t* from, const wchar_t* folder, const char* base, wchar_t* to, size_t cap)
{
	for (int i = 1; i < 10000; ++i)
	{
		const int n = i == 1 ? _snwprintf_s(to, cap, _TRUNCATE, L"%s\\%hs.srdm", folder, base) :
			_snwprintf_s(to, cap, _TRUNCATE, L"%s\\%hs_%d.srdm", folder, base, i);
		if (n < 0)
			return ERROR_FILENAME_EXCED_RANGE;
		if (!_wcsicmp(from, to) || MoveFileExW(from, to, 0))
			return 0;
		const uint32_t e = GetLastError();
		if (e != ERROR_ALREADY_EXISTS && e != ERROR_FILE_EXISTS)
			return e ? e : ERROR_GEN_FAILURE;
	}
	return ERROR_FILE_EXISTS;
}

// ---------------------------------------------------------------------------------------------
// The source

int ImpCleanText(const wchar_t* text, wchar_t* out, size_t cap)
{
	out[0] = 0;
	// The first line that holds more than blanks.
	const wchar_t* line = text;
	size_t n = 0;
	for (;;)
	{
		n = wcscspn(line, L"\r\n");
		size_t k = 0;
		while (k < n && blank(line[k]))
			++k;
		if (k < n || !line[n])
			break;
		line += n + 1;
	}
	if (n >= cap)
		return eImpSourceTooLong;
	wmemcpy(out, line, n);
	out[n] = 0;
	trim_blanks(out);
	unquote(out);
	trim_blanks(out);
	trim_separators(out);
	if (out[0] == L'"' && !out[1])
		out[0] = 0;
	return out[0] ? eImpSourceOk : eImpSourceEmpty;
}

int ImpResolve(const wchar_t* path, SImpSource& out)
{
	memset(&out, 0, sizeof(out));
	if (!path[0])
		return eImpSourceEmpty;
	if (wcslen(path) >= kImpPath)
		return eImpSourceTooLong;
	wchar_t full[kImpPath];
	const DWORD n = GetFullPathNameW(path, kImpPath, full, NULL);
	// The exe is not long-path aware: Win32 finds nothing at MAX_PATH characters and more.
	if (n >= MAX_PATH)
		return eImpSourceTooLong;
	if (!n || wcspbrk(full + (full[1] == L':' ? 2 : 0), L"<>|?*\""))
		return eImpSourceMissing;
	trim_separators(full);
	const DWORD a = GetFileAttributesW(full);
	if (a == INVALID_FILE_ATTRIBUTES)
		return eImpSourceMissing;
	if (!(a & FILE_ATTRIBUTE_DIRECTORY))
	{
		wchar_t* name = full + wcslen(full);
		while (name > full && !separator(name[-1]))
			--name;
		if (!ends_with(name, L".srdm"))
			return eImpSourceNotDemo;
		if (wcslen(name) >= kImpName || name == full)
			return eImpSourceTooLong;
		wcscpy_s(out.file, name);
		*name = 0;
		trim_separators(full);
		wcscpy_s(out.folder, full);
		return eImpSourceOk;
	}
	wcscpy_s(out.folder, full);
	wchar_t demos[kImpPath];
	if (!ImpHasDemos(full) && join(full, L"demos", demos, kImpPath) && is_folder(demos) && ImpHasDemos(demos))
	{
		wcscpy_s(out.folder, demos);
		out.through_demos = true;
	}
	return eImpSourceOk;
}

int ImpParseSource(const wchar_t* text, SImpSource& out)
{
	memset(&out, 0, sizeof(out));
	wchar_t clean[kImpPath];
	const int r = ImpCleanText(text, clean, kImpPath);
	return r != eImpSourceOk ? r : ImpResolve(clean, out);
}

bool ImpHasDemos(const wchar_t* folder)
{
	wchar_t pattern[kImpPath];
	if (!join(folder, L"*.srdm*", pattern, kImpPath))
		return false;
	WIN32_FIND_DATAW d;
	const HANDLE find = FindFirstFileW(pattern, &d);
	if (find == INVALID_HANDLE_VALUE)
		return false;
	bool found = false;
	do
		found = demo_entry(d);
	while (!found && FindNextFileW(find, &d));
	FindClose(find);
	return found;
}

bool ImpOwnFolder(const wchar_t* folder, const wchar_t* demos, const wchar_t* unsaved)
{
	wchar_t a[kImpPath], b[kImpPath];
	if (!full_path(folder, a, kImpPath))
		return false;
	const wchar_t* const own[2] = { demos, unsaved };
	for (int i = 0; i < 2; ++i)
		if (own[i] && full_path(own[i], b, kImpPath) && !_wcsicmp(a, b))
			return true;
	return false;
}

// ---------------------------------------------------------------------------------------------
// Listing

int ImpListFolder(const wchar_t* folder, FnImpFile each, void* context)
{
	wchar_t pattern[kImpPath];
	if (!join(folder, L"*", pattern, kImpPath) || !is_folder(folder))
		return -1;
	WIN32_FIND_DATAW d;
	const HANDLE find = FindFirstFileW(pattern, &d);
	if (find == INVALID_HANDLE_VALUE)
		return GetLastError() == ERROR_FILE_NOT_FOUND ? 0 : -1;
	int count = 0;
	do
	{
		SImpFile f;
		if (!demo_entry(d) || wcslen(d.cFileName) >= kImpName || !join(folder, d.cFileName, pattern, kImpPath))
			continue;
		memset(&f, 0, sizeof(f));
		wcscpy_s(f.name, d.cFileName);
		f.size = file_size(d);
		f.mtime = uint64_t(d.ftLastWriteTime.dwHighDateTime) << 32 | d.ftLastWriteTime.dwLowDateTime;
		f.in_use = ImpInUse(pattern);
		// The folder's entry of a file that is being written may name an old size.
		WIN32_FILE_ATTRIBUTE_DATA now;
		if (f.in_use && GetFileAttributesExW(pattern, GetFileExInfoStandard, &now))
			f.size = uint64_t(now.nFileSizeHigh) << 32 | now.nFileSizeLow;
		++count;
		if (!each(context, f))
			break;
	}
	while (FindNextFileW(find, &d));
	FindClose(find);
	return count;
}

bool ImpInUse(const wchar_t* path)
{
	const HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
	if (h == INVALID_HANDLE_VALUE)
		return GetLastError() == ERROR_SHARING_VIOLATION;
	CloseHandle(h);
	return false;
}

// ---------------------------------------------------------------------------------------------
// Takes

bool ImpFileBase(FnImpReduce reduce, const wchar_t* file_name, char (&out)[kImpBase])
{
	out[0] = 0;
	char narrow[kImpName * 2];
	if (WideCharToMultiByte(CP_ACP, 0, file_name, -1, narrow, sizeof(narrow), NULL, NULL) && reduce(narrow, out, kImpBase) &&
		letter_or_digit(out))
		return true;
	out[0] = 0;
	return false;
}

void ImpBaseName(FnImpReduce reduce, const wchar_t* file_name, const SImpTake& take, char (&out)[kImpBase])
{
	if (ImpFileBase(reduce, file_name, out))
		return;
	// As the browser offers for Save (StartNameEdit): the date of the take, its first level, its run.
	int y, mo, d, h, mi, s;
	SYSTEMTIME utc, local;
	memset(&utc, 0, sizeof(utc));
	if (sscanf_s(take.recorded_utc, "%d-%d-%d %d:%d:%d", &y, &mo, &d, &h, &mi, &s) != 6 || y < 1601 || y > 30827 || mo < 1 || mo > 12)
	{
		strcpy_s(out, "imported");
		return;
	}
	utc.wYear = WORD(y);	utc.wMonth = WORD(mo);	utc.wDay = WORD(d);
	utc.wHour = WORD(h);	utc.wMinute = WORD(mi);	utc.wSecond = WORD(s);
	if (!SystemTimeToTzSpecificLocalTime(NULL, &utc, &local))
	{
		strcpy_s(out, "imported");
		return;
	}
	char level[64], run[24];
	if (!reduce(take.first_level, level, sizeof(level)) || !letter_or_digit(level))
		strcpy_s(level, "menu");
	if (take.run)
		_snprintf_s(run, _TRUNCATE, "%u-%02u", take.run_s / 60, take.run_s % 60);
	else
		strcpy_s(run, "norun");
	_snprintf_s(out, _TRUNCATE, "srm_%04u-%02u-%02u_%02u-%02u-%02u_%s_%s", local.wYear, local.wMonth, local.wDay, local.wHour,
		local.wMinute, local.wSecond, level, run);
}

bool ImpHereAlready(const wchar_t* demos, const wchar_t* unsaved, const uint8_t (&id)[16], uint64_t size, FnImpRead read, void* context)
{
	const wchar_t* const folders[2] = { demos, unsaved };
	for (int i = 0; i < 2; ++i)
	{
		wchar_t pattern[kImpPath], path[kImpPath];
		if (!folders[i] || !join(folders[i], L"*.srdm*", pattern, kImpPath))
			continue;
		WIN32_FIND_DATAW d;
		const HANDLE find = FindFirstFileW(pattern, &d);
		if (find == INVALID_HANDLE_VALUE)
			continue;
		bool found = false;
		do
		{
			SImpTake take;
			found = !(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && EdStemLength(d.cFileName) && file_size(d) == size &&
				join(folders[i], d.cFileName, path, kImpPath) && read(context, path, take) && !memcmp(take.id, id, sizeof(id));
		}
		while (!found && FindNextFileW(find, &d));
		FindClose(find);
		if (found)
			return true;
	}
	return false;
}

// ---------------------------------------------------------------------------------------------
// Copies

int ImpCopyDemo(const wchar_t* source, const char* base, const SImpCopy& c, wchar_t (&to)[kImpPath], SImpTake& taken, uint32_t& error)
{
	to[0] = 0;
	memset(&taken, 0, sizeof(taken));
	error = 0;
	const HANDLE in = CreateFileW(source, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
		FILE_FLAG_SEQUENTIAL_SCAN, NULL);
	if (in == INVALID_HANDLE_VALUE)
	{
		error = last_error();
		return eImpCopyFailed;
	}
	LARGE_INTEGER size;
	ULARGE_INTEGER free_bytes;
	if (!GetFileSizeEx(in, &size) || !make_folder(c.demos))
	{
		error = last_error();
		CloseHandle(in);
		return eImpCopyFailed;
	}
	// An error means "not known", not "full": the copy then finds out.
	if (GetDiskFreeSpaceExW(c.demos, &free_bytes, NULL, NULL) && free_bytes.QuadPart < uint64_t(size.QuadPart) + c.min_free)
	{
		CloseHandle(in);
		return eImpCopyNoSpace;
	}
	wchar_t temp[kImpPath];
	const HANDLE out = create_temp(c.demos, temp);
	char* const buffer = out != INVALID_HANDLE_VALUE ? (char*)malloc(c_chunk) : NULL;
	if (!buffer)
	{
		error = out == INVALID_HANDLE_VALUE ? last_error() : ERROR_NOT_ENOUGH_MEMORY;
		if (out != INVALID_HANDLE_VALUE)
		{
			CloseHandle(out);
			DeleteFileW(temp);
		}
		CloseHandle(in);
		return eImpCopyFailed;
	}
	int result = eImpCopied;
	const uint64_t total = uint64_t(size.QuadPart);
	uint64_t done = 0;
	// Up to the size that the free space was checked for: a source that grows meanwhile is not followed.
	while (done < total)
	{
		if (c.cancel && *c.cancel)
		{
			result = eImpCopyCancelled;
			break;
		}
		DWORD got = 0, put = 0;
		const DWORD want = total - done < c_chunk ? DWORD(total - done) : c_chunk;
		if (!ReadFile(in, buffer, want, &got, NULL))
		{
			error = last_error();
			result = eImpCopyFailed;
			break;
		}
		if (!got)
			break;
		if (!WriteFile(out, buffer, got, &put, NULL) || put != got)
		{
			error = last_error();
			result = eImpCopyFailed;
			break;
		}
		done += got;
		if (c.progress)
			c.progress(c.context, done, total);
	}
	free(buffer);
	CloseHandle(in);
	if (result == eImpCopied && c.cancel && *c.cancel)
		result = eImpCopyCancelled;
	// On the disk before it gets a demo's name: after a power loss no named demo lacks its data.
	if (result == eImpCopied && !FlushFileBuffers(out))
	{
		error = last_error();
		result = eImpCopyFailed;
	}
	// The copy stays open while it is checked and moved: a cleaner of another game leaves it alone (ImpCleanLeftovers).
	const HANDLE hold = result == eImpCopied ? CreateFileW(temp, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		NULL, OPEN_EXISTING, 0, NULL) : INVALID_HANDLE_VALUE;
	if (result == eImpCopied && hold == INVALID_HANDLE_VALUE)
	{
		error = last_error();
		result = eImpCopyFailed;
	}
	CloseHandle(out);
	if (result == eImpCopied && c.check && !c.check(c.context, temp, taken))
		result = eImpCopyNotDemo;
	if (result == eImpCopied && c.cancel && *c.cancel)
		result = eImpCopyCancelled;
	char made[kImpBase];
	if (result == eImpCopied && !base)
	{
		const wchar_t* file = wcsrchr(source, L'\\');
		file = file ? file + 1 : source;
		if (c.reduce && ImpFileBase(c.reduce, file, made))
			base = made;
		else
		{
			// Nothing is left of the file's name: it is made of the date, the first level and the run, which the time line of
			// the copy gives (a lockstep take is read through for that, so only now).
			SImpTake full;
			if (c.facts && c.facts(c.context, temp, full))
				taken = full;
			if (c.reduce)
				ImpBaseName(c.reduce, file, taken, made);
			else
				strcpy_s(made, "imported");
			base = made;
		}
		if (c.cancel && *c.cancel)
			result = eImpCopyCancelled;
	}
	if (result == eImpCopied)
	{
		error = EdMoveToFree(temp, c.demos, base, to, kImpPath);
		if (error)
			result = eImpCopyFailed;
	}
	if (result != eImpCopied)
	{
		to[0] = 0;
		DeleteFileW(temp);
	}
	if (hold != INVALID_HANDLE_VALUE)
		CloseHandle(hold);
	return result;
}

int ImpCleanLeftovers(const wchar_t* demos)
{
	wchar_t pattern[kImpPath], path[kImpPath];
	if (!join(demos, L"~srm_import_*.tmp", pattern, kImpPath))
		return 0;
	WIN32_FIND_DATAW d;
	const HANDLE find = FindFirstFileW(pattern, &d);
	if (find == INVALID_HANDLE_VALUE)
		return 0;
	int removed = 0;
	do
	{
		if ((d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || _wcsnicmp(d.cFileName, c_temp_prefix, wcslen(c_temp_prefix)) ||
			!ends_with(d.cFileName, L".tmp") || !join(demos, d.cFileName, path, kImpPath))
			continue;
		// Without sharing: a file that somebody holds open is not opened, so it is not deleted.
		const HANDLE h = CreateFileW(path, DELETE, 0, NULL, OPEN_EXISTING, FILE_FLAG_DELETE_ON_CLOSE, NULL);
		if (h == INVALID_HANDLE_VALUE)
			continue;
		CloseHandle(h);
		removed += GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES ? 1 : 0;
	}
	while (FindNextFileW(find, &d));
	FindClose(find);
	return removed;
}

void ImpCopyProjects(const wchar_t* source_folder, const wchar_t* demos, const uint8_t (&id)[16], SImpProjects& out)
{
	memset(&out, 0, sizeof(out));
	wchar_t projects[kImpPath], pattern[kImpPath], mine[kImpPath], from[kImpPath], to[kImpPath], id8[16];
	_snwprintf_s(id8, _TRUNCATE, L"%02x%02x%02x%02x_", id[0], id[1], id[2], id[3]);
	wchar_t mask[32];
	_snwprintf_s(mask, _TRUNCATE, L"%s*.srproj", id8);
	if (!join(source_folder, L"projects", projects, kImpPath) || !join(projects, mask, pattern, kImpPath) ||
		!join(demos, L"projects", mine, kImpPath))
		return;
	WIN32_FIND_DATAW d;
	const HANDLE find = FindFirstFileW(pattern, &d);
	if (find == INVALID_HANDLE_VALUE)
		return;
	do
	{
		const wchar_t* name = d.cFileName;
		const size_t n = wcslen(name), e = wcslen(L".srproj");
		// FindFirstFileW knows no case: the name is checked again, letter by letter.
		if ((d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || n <= e || wcscmp(name + n - e, L".srproj") || wcsncmp(name, id8, 9) ||
			!project_name(name, n - e) || aside_name(name, n - e) || !join(projects, name, from, kImpPath) || !join(mine, name, to, kImpPath))
			continue;
		if (GetFileAttributesW(to) != INVALID_FILE_ATTRIBUTES)
		{
			++out.kept;
			continue;
		}
		uint32_t e2 = make_folder(demos) && make_folder(mine) ? 0 : last_error();
		if (!e2)
			e2 = copy_small(from, demos, to);
		if (!e2)
			++out.copied;
		else if (e2 == ERROR_FILE_EXISTS)
			++out.kept;
		else
			++out.failed;
	}
	while (FindNextFileW(find, &d));
	FindClose(find);
}

// ---------------------------------------------------------------------------------------------
// The summary and the last folder

void ImpSummary(const SImpCounts& c, const char* folder, char* out, size_t cap)
{
	if (!cap)
		return;
	out[0] = 0;
	char part[128];
	const bool skipped = c.here || c.not_demo || c.being_written || c.failed;
	if (!c.imported && !c.projects && !skipped && !c.cancelled)
		_snprintf_s(part, _TRUNCATE, "There are no demos in ");
	else if (!c.imported && !c.projects)
		_snprintf_s(part, _TRUNCATE, "Nothing was imported from ");
	else
	{
		char demos[48] = "", projects[48] = "";
		if (c.imported)
			_snprintf_s(demos, _TRUNCATE, "%d demo%s", c.imported, c.imported == 1 ? "" : "s");
		if (c.projects)
			_snprintf_s(projects, _TRUNCATE, "%d project%s", c.projects, c.projects == 1 ? "" : "s");
		_snprintf_s(part, _TRUNCATE, "Imported %s%s%s from ", demos, c.imported && c.projects ? " and " : "", projects);
	}
	append(out, cap, part);
	append(out, cap, folder);
	const struct { int count; const char* one; const char* more; } tail[4] = {
		{ c.here,			"%d was here already",		"%d were here already" },
		{ c.not_demo,		"%d is not a demo",			"%d are not demos" },
		{ c.being_written,	"%d is being written",		"%d are being written" },
		{ c.failed,			"%d could not be copied",	"%d could not be copied" },
	};
	bool first = true;
	for (int i = 0; i < 4 && (c.imported || c.projects || skipped); ++i)
	{
		if (!tail[i].count)
			continue;
		append(out, cap, first ? "; " : ", ");
		first = false;
		_snprintf_s(part, _TRUNCATE, tail[i].count == 1 ? tail[i].one : tail[i].more, tail[i].count);
		append(out, cap, part);
	}
	append(out, cap, ".");
	if (c.cancelled)
		append(out, cap, " The import was stopped.");
}

bool ImpWriteLastFolder(const wchar_t* demos, const wchar_t* folder)
{
	char text[kImpPath * 4 + 2];
	wchar_t path[kImpPath], part[kImpPath];
	const int n = WideCharToMultiByte(CP_UTF8, 0, folder, -1, text, sizeof(text) - 2, NULL, NULL);
	if (n <= 1 || !join(demos, c_last_file, path, kImpPath) || _snwprintf_s(part, _TRUNCATE, L"%s.tmp", path) < 0 || !make_folder(demos))
		return false;
	strcat_s(text, "\r\n");
	const HANDLE h = CreateFileW(part, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (h == INVALID_HANDLE_VALUE)
		return false;
	DWORD put = 0;
	const DWORD size = DWORD(strlen(text));
	const bool good = WriteFile(h, text, size, &put, NULL) && put == size;
	CloseHandle(h);
	// The file is this game's own, not a demo: it may be replaced.
	if (good && MoveFileExW(part, path, MOVEFILE_REPLACE_EXISTING))
		return true;
	DeleteFileW(part);
	return false;
}

bool ImpReadLastFolder(const wchar_t* demos, wchar_t* out, size_t cap)
{
	out[0] = 0;
	wchar_t path[kImpPath];
	if (!join(demos, c_last_file, path, kImpPath))
		return false;
	const HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
	if (h == INVALID_HANDLE_VALUE)
		return false;
	char text[kImpPath * 4 + 4];
	DWORD got = 0;
	const bool read = ReadFile(h, text, sizeof(text) - 1, &got, NULL) != 0;
	CloseHandle(h);
	if (!read || got >= sizeof(text) - 1)
		return false;
	text[got] = 0;
	size_t n = got;
	if (n >= 2 && text[n - 2] == '\r' && text[n - 1] == '\n')
		n -= 2;
	else if (n >= 1 && text[n - 1] == '\n')
		n -= 1;
	text[n] = 0;
	for (size_t i = 0; i < n; ++i)
		if ((unsigned char)text[i] < 0x20 || text[i] == 0x7f)
			return false;
	if (!n || strlen(text) != n)
		return false;
	const int w = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, out, int(cap));
	const bool absolute = w > 3 && ((out[1] == L':' && separator(out[2])) || (separator(out[0]) && separator(out[1])));
	if (!absolute)
		out[0] = 0;
	return absolute;
}

}}
