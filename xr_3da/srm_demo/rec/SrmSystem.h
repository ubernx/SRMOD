#pragma once

// What more than one part of the recorder asks of Windows: files that another program holds, files that the disk does not give any
// more, threads that do not run, and the modules of the process. Plain types only, nothing throws. A handle is a HANDLE; INVALID_HANDLE_VALUE: none.

#include <stdint.h>

namespace srmd {

// A file or a folder for its attributes alone. Waits for nobody and hinders nobody. The path may be longer than MAX_PATH.
void* OpenLook(const wchar_t* path);

// An open for reading of the file that 'of' is a handle of, which may be one for the attributes alone. CreateFile and ReOpenFile wait
// without a limit while another program has an oplock on the file and does not answer. This one does not: 'held' is true then, and the handle
// that it gives must not be read from. share: FILE_SHARE_. *patience: how many milliseconds it may try again before it says so; null: none.
void* OpenAgain(void* of, unsigned long share, bool& held, unsigned long& error, uint32_t* patience);

// Both, for a file that is read whole and that everybody may go on writing to. A program that gives its oplock back when Windows asks for it needs
// a part of a millisecond, on a full PC some more. A file that is still held after kOpenPatienceMs is not opened.
// *budget: how many milliseconds all files together may still be waited for; what was waited for this one is taken off. null: only the limit for one.
const uint32_t kOpenPatienceMs = 200;
void* OpenRead(const wchar_t* path, uint32_t* budget = nullptr);

// Copies from a mapped view. False: the disk does not give the bytes.
bool CopyView(void* to, const void* view, uint32_t n);

// Runs work(ctx), which reads from a mapped view. False: it stopped in the middle, because the disk did not give a page. Nothing that has a
// destructor may live in the functions that read: they are left without it.
bool DiskGives(void (*work)(void* ctx), void* ctx);
template <class TWork> bool DiskGives(TWork& work) { return DiskGives([](void* p) { (*(TWork*)p)(); }, &work); }

// Whether this thread, which never suspends itself, is held by something outside, or has ended; the caller knows
// whether it should have.
// A suspended one goes on now. It takes some looks within a twentieth of a second, so that a stop of the whole process, whose threads go on one behind
// the other, does not count. A thread that runs costs the caller a millisecond. To be asked every few seconds. null: no.
bool StoppedFromOutside(void* thread);

// A moment that nobody can tell beforehand, once in every span of time.
class COddMoment
{
public:
	COddMoment() : m_at(0) {}
	// Anywhere in the span that begins at from_us, in place of the one before.
	void Choose(uint64_t from_us, uint64_t span_us);
	// True once, at the first question behind the moment.
	bool Due(uint64_t t_us);
private:
	uint64_t m_at;			// 0: none
};

// The modules of this process, in the order in which they were loaded, with the paths that the loader has: letters outside of the code page and paths of
// any length are whole. They are for OpenLook and OpenRead as they stand, with the prefix \\?\ where the loader has one: Windows changes a path without it.
struct SModuleList
{
	enum { kMost = 512, kText = 64 << 10 };
	struct SOne { uint32_t base, size, path; } one[kMost];		// path: a place in text
	uint32_t count, text_n;
	bool whole;				// false: some are left out, or have no path, because there is no more room or the loader has no full one
	wchar_t text[kText];
	const wchar_t* Path(uint32_t i) const { return text + one[i].path; }
};
// Takes the lock of the loader for a moment. False: there is no list, and 'to' is as it was.
bool ListModules(SModuleList& to);
// The path at which the file of a loaded module lies now, for OpenLook and OpenRead. It follows a rename, which the path of the loader does not. That one is
// used only when Windows does not tell the name, or not in a form that opens, and when the header of the file there has the time and the size that the
// module has. null: no such file, also for memory that Windows did not map from a program's file. budget: as in OpenRead.
enum { kModuleFileRoom = 1200 };
const wchar_t* ModuleFile(uint32_t base, const wchar_t* loaded_from, wchar_t (&room)[kModuleFileRoom], uint32_t* budget);
// Whether a path lies below a folder. The prefix \\?\ in front of a drive or a server makes no difference. An empty folder has nothing.
bool Under(const wchar_t* path, const wchar_t* folder);
// Whether a file at this path is one of Windows' own: directly in System32 or SysWOW64 of the Windows folder, or anywhere below WinSxS,
// System32\DriverStore\FileRepository, assembly or Microsoft.NET. Every program may write to some of the other folders there, and to streams of
// them ("...\Tasks:a.dll"), so no path with such a name counts.
bool SystemPlace(const wchar_t* path, const wchar_t* windows);
// The same for a loaded module: for the path that the loader has and for the file behind the memory. A 32-bit process reads SysWOW64 under the
// name System32, so the two names differ. When Windows does not tell the name of that file, the loader's path counts as ModuleFile says.
bool SystemModule(uint32_t base, const wchar_t* loaded_from);
// Whether the loader still has this module. A list is old as soon as it is made, and of a module that was unloaded since then the functions here say
// that it has no file and is none of Windows'. It is gone when the loader has no such path at this place and the memory there is free, or belongs to
// a file of Windows. Another image or memory without a file there counts as this module, whatever name the loader has for it now.
// True also when the loader cannot be asked, and without a path. Takes its lock for a moment.
bool StillLoaded(uint32_t base, const wchar_t* loaded_from);
// SystemPlace with the Windows folder of this PC: all that can be said of a module that is not loaded any more.
bool SystemPath(const wchar_t* path);
// SystemModule for a module of a list, which may have been unloaded meanwhile: then its path decides. One that was loaded again at the same place
// between two questions is asked for once more, kLooksAtModule times in all.
enum { kLooksAtModule = 3 };
bool SystemModuleOfList(uint32_t base, const wchar_t* loaded_from);
// The name of the file at the end of a path in the code page of the PC. '?' stands for every letter that it does not have, never a similar one.
void FileNameOf(const wchar_t* path, char* out, int cap);

}	// namespace srmd
