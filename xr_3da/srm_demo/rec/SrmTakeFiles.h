#pragma once

// The files of the takes: folders, names, held takes, moving, deleting, free space (spec D.6, D.7, J).
//
//   demos\                 saved demos, *.srdm
//   demos\_unsaved\        the running take *.srdm.part, held takes *.srdm, and *.srdm.part of a process that died;
//                          *.copy: a running take is being copied, or the process died meanwhile. It is no take
//
// Every function that returns uint32_t returns a Windows error code, 0 for success. Nothing throws. Everything
// touches the disk, so it belongs on the writer thread, not on a thread of the game. The objects keep no lock:
// one thread at a time per object. Several processes may use the same folder.

#include <stddef.h>
#include <stdint.h>

namespace srmd {

enum
{
	kDemoPathMax = 1024,	// characters with the terminator; longer paths are refused
	kDemoFileMax = 256,		// one file name with the terminator
	kDemoBaseMax = 160,		// a file name without extension and numeric suffix, with the terminator
	kDemoUserNameMax = 48	// characters of a name given by the player
};

struct SDemoPath { wchar_t s[kDemoPathMax]; };
struct SDemoFileName { wchar_t s[kDemoFileMax]; };
struct SDemoBaseName { char s[kDemoBaseMax]; };

struct STakeDate { uint16_t year, month, day, hour, minute, second; };	// local time

// What the folder code must know of a take. The recorder has it for its own takes; for other files the reader of
// the format fills it.
struct STakeFileFacts
{
	STakeDate started;
	char level[64];			// first level of the take, empty: main menu; always terminated
	bool has_run;
	bool run_finished;
	uint32_t run_s;			// longest run in the take
};

// Reads the facts of one file. False: the file cannot be read. Must not throw and must close the file again.
typedef bool (*FnReadTakeFacts)(void* context, const wchar_t* path, STakeFileFacts& out);

// ---------------------------------------------------------------------------------------------
// Names (no disk access)
// ---------------------------------------------------------------------------------------------

// Reduces text to [a-z0-9_-]: capitals become small, everything else between two kept characters becomes one
// '_', an extension .srdm is dropped, at most kDemoUserNameMax characters stay. A device name (con, lpt1, ...)
// gets a '_' at its end. False: nothing is left.
bool ReduceDemoName(const char* text, SDemoBaseName& out);

// The name of a saved demo without extension: the reduced user_name, or without one (null or nothing left)
// srm_<yyyy-mm-dd>_<hh-mm-ss>_<level or menu>_<rta m-ss or norun>.
void SavedDemoName(const char* user_name, const STakeFileFacts& facts, SDemoBaseName& out);

// ---------------------------------------------------------------------------------------------
// Folders and files
// ---------------------------------------------------------------------------------------------

struct SHeldTake
{
	SDemoFileName name;		// in demos\_unsaved
	uint64_t bytes;
	uint64_t mtime;			// last write, FILETIME as a number
	bool closed;			// .srdm, not .srdm.part
	bool in_use;			// somebody writes to it: a running take of this or another process
	bool facts_known;		// false: facts are empty
	STakeFileFacts facts;
};

class CHeldList
{
public:
	CHeldList() : m_items(nullptr), m_count(0), m_room(0) {}
	~CHeldList();
	CHeldList(const CHeldList&) = delete;
	CHeldList& operator=(const CHeldList&) = delete;

	int Count() const { return m_count; }
	const SHeldTake& operator[](int i) const { return m_items[i]; }
	const SHeldTake* NewestIdle() const;	// the newest that is not in use, or null

private:
	friend class CTakeFiles;
	SHeldTake* Add();

	SHeldTake* m_items;
	int m_count, m_room;
};

struct SPruneResult
{
	int removed;
	int failed;				// could not be deleted; the next take start tries again
	int finished_left;		// takes with a finished run that are still unsaved: the console says so (R1 F18)
};

class CTakeFiles
{
public:
	CTakeFiles();

	// demos: the folder, absolute or relative to the current folder, which may change later. No disk access.
	uint32_t Init(const wchar_t* demos);
	// Creates the folders, missing parents too. The functions that create or move a file call it themselves.
	uint32_t EnsureFolders() const;

	const wchar_t* Demos() const { return m_demos.s; }
	const wchar_t* Unsaved() const { return m_unsaved.s; }
	// The full path of a file in demos\_unsaved. Long paths get the prefix that Windows needs.
	uint32_t UnsavedPath(const wchar_t* name, SDemoPath& out) const;

	// Creates srm_<date>_<time>.srdm.part, with a numeric suffix if the name is taken, and opens it for writing.
	// Others may read it, nobody may write, move or delete it (R1 F25). handle is a HANDLE for the caller to close.
	uint32_t CreateRunning(const STakeDate& started, SDemoFileName& name, void*& handle) const;
	// The same for the copy of a running take: srm_<date>_<time>.copy, which MoveToDemos and DeleteHeld take too.
	uint32_t CreateCopy(const STakeDate& started, SDemoFileName& name, void*& handle) const;
	// Deletes every *.copy in demos\_unsaved that nobody has open.
	void DeleteCopies() const;
	// After the end record is written and the handle is closed: <x>.srdm.part becomes <x>.srdm. name is changed.
	uint32_t MarkClosed(SDemoFileName& name) const;

	// The takes in demos\_unsaved, newest first. A missing folder is an empty list. read may be null.
	uint32_t ListHeld(FnReadTakeFacts read, void* context, CHeldList& out) const;

	// Moves a held take to demos\<base>.srdm, or <base>_2.srdm and so on. Never replaces a file, also when
	// another process saves under the same name at the same time. saved: the full path.
	uint32_t MoveToDemos(const wchar_t* held_name, const SDemoBaseName& base, SDemoPath& saved) const;
	uint32_t DeleteHeld(const wchar_t* held_name) const;

	// Applies Retention to a list that ListHeld filled. current: name of the newest held take of this process, or
	// null. Files in use are left alone. A file whose facts are unknown counts as valuable, unless it is empty.
	uint32_t Prune(const CHeldList& list, const wchar_t* current, int keep_short, uint64_t max_bytes, uint32_t min_s,
		SPruneResult& result) const;

	// Free bytes for this user on the disk of the demos folder. An error means "unknown", not "full".
	uint32_t FreeSpace(uint64_t& bytes) const;

private:
	uint32_t Create(const STakeDate& started, const wchar_t* extension, SDemoFileName& name, void*& handle) const;

	SDemoPath m_demos, m_unsaved;	// absolute, without a separator at the end
};

}
