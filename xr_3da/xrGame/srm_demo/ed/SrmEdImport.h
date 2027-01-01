#pragma once

// The import of demos of another PC or another installation (design
// "I. Import", rulings R1, R6 to R9): the decisions and the file work, without the engine. Win32 and the C
// library only, nothing of the engine's allocator: every function may run on a worker thread. The game reads demos
// through callbacks (the reader there, a fake one in tests/srm_import_test.cpp), and reduces names through a callback
// (SRMDemoReduceName in the game). Part of SrmGameUnitEdPure.cpp.
//
// A source is only read; a demo is opened with sharing that lets others read, write and delete it. A file in demos\ is
// never replaced (spec D.6): a demo comes in under a free numbered name, a project only when its name is free. Every
// function that writes leaves no file behind when it fails.

#include <stddef.h>
#include <stdint.h>

namespace srmd { namespace ed {

enum
{
	kImpPath	= 520,		// characters of a path with its terminator (the browser's c_path)
	kImpName	= 260,		// one file name with its terminator
	kImpBase	= 160		// a demo name without extension and numeric suffix, with its terminator
};

// ---------------------------------------------------------------------------------------------
// The names of demos (shared with the browser: one "never replace" rule)
// ---------------------------------------------------------------------------------------------

// Length of a file name without ".srdm" or ".srdm.part"; 0: another file.
size_t EdStemLength(const wchar_t* name);
// Moves a file to <folder>\<base>.srdm, or <base>_2.srdm and so on; never replaces a file. Returns a Windows error, 0:
// done. to: the new path (cap characters). A file that already has the name stays where it is.
uint32_t EdMoveToFree(const wchar_t* from, const wchar_t* folder, const char* base, wchar_t* to, size_t cap);

// ---------------------------------------------------------------------------------------------
// The source
// ---------------------------------------------------------------------------------------------

enum EImpSource
{
	eImpSourceOk,
	eImpSourceEmpty,		// nothing but blanks and quotes
	eImpSourceTooLong,		// a text longer than kImpPath - 1, or a full path of MAX_PATH characters or more (no long paths)
	eImpSourceMissing,		// no such file or folder
	eImpSourceNotDemo		// a file that is not *.srdm
};

struct SImpSource
{
	wchar_t	folder[kImpPath];	// full path, without a separator at its end ("C:\" keeps its own)
	wchar_t	file[kImpName];		// a file of that folder that was named: selected, or imported alone; empty: none
	bool	through_demos;		// the folder that was named holds no demo; its subfolder demos\ does
};

// A pasted or typed text as a path, no disk access: the first line that holds anything, blanks around it, one pair of
// double quotes (what follows the closing one is dropped) and separators at its end go. Returns eImpSourceOk, Empty or
// TooLong (out has cap characters).
int ImpCleanText(const wchar_t* text, wchar_t* out, size_t cap);
// The full path of a cleaned text on the disk: a folder, or a *.srdm file (its folder, with the file selected). A
// folder without *.srdm that holds a subfolder demos\ with *.srdm is read through it.
int ImpResolve(const wchar_t* path, SImpSource& out);
// Both: what a source field or the console gives.
int ImpParseSource(const wchar_t* text, SImpSource& out);

// The folder holds at least one *.srdm file.
bool ImpHasDemos(const wchar_t* folder);
// The folder is this game's demos\ or demos\_unsaved\ (full paths, letters of any case): its demos are saved, not
// imported.
bool ImpOwnFolder(const wchar_t* folder, const wchar_t* demos, const wchar_t* unsaved);

// ---------------------------------------------------------------------------------------------
// Listing
// ---------------------------------------------------------------------------------------------

struct SImpFile
{
	wchar_t		name[kImpName];		// with ".srdm"
	uint64_t	size, mtime;		// mtime: last write, FILETIME as a number
	bool		in_use;				// another program writes it
};
// Called for each file; false stops the listing.
typedef bool (*FnImpFile)(void* context, const SImpFile& file);

// The *.srdm files of the folder: not *.srdm.part, not subfolders. Returns their count, -1: the folder cannot be read.
int ImpListFolder(const wchar_t* folder, FnImpFile each, void* context);
// Somebody holds the file open for writing (a recorder, also over a network share).
bool ImpInUse(const wchar_t* path);

// ---------------------------------------------------------------------------------------------
// Takes
// ---------------------------------------------------------------------------------------------

// What the import needs of a demo. The caller's reader fills it from HEAD and the summary at the end of the file.
struct SImpTake
{
	uint8_t		id[16];
	char		recorded_utc[24];	// "yyyy-mm-dd hh:mm:ss..." in UTC; empty: not known
	char		first_level[64];	// empty: the main menu
	bool		run;
	uint32_t	run_s;				// the run's time in seconds
};
// True: the file is a demo that this game can list (SRM_OPEN_OK or SRM_OPEN_VERSION); out is filled.
typedef bool (*FnImpRead)(void* context, const wchar_t* path, SImpTake& out);
// As SRMDemoReduceName: [a-z0-9_-], at most 48 characters. False: nothing is left.
typedef bool (*FnImpReduce)(const char* text, char* out, uint32_t cap);

// The name a demo gets in demos\ from its file name alone: the file name reduced. False: nothing is left of it (no letter or
// digit); out is then empty.
bool ImpFileBase(FnImpReduce reduce, const wchar_t* file_name, char (&out)[kImpBase]);
// The name a demo gets in demos\: its file name, reduced (ImpFileBase). A name without any letter or digit counts as
// empty; then srm_<local date>_<level or menu>_<run m-ss or norun>, as the browser offers for Save, or "imported" when the
// take has no date. take must hold what the browser's facts hold (the time line has been read, SrmEdFacts.h): a take that
// was read from HEAD and the end of the file alone has no first level.
void ImpBaseName(FnImpReduce reduce, const wchar_t* file_name, const SImpTake& take, char (&out)[kImpBase]);
// A demo with this take id and this size lies in demos\ or demos\_unsaved\ (*.srdm and *.srdm.part). Only files of the
// same size are read.
bool ImpHereAlready(const wchar_t* demos, const wchar_t* unsaved, const uint8_t (&id)[16], uint64_t size, FnImpRead read,
	void* context);

// ---------------------------------------------------------------------------------------------
// Copies
// ---------------------------------------------------------------------------------------------

struct SImpCopy
{
	const wchar_t*	demos;				// this game's demos\, made when it is missing
	uint64_t		min_free;			// bytes that stay free on its disk beside the copy (srm_demos_min_free_mb)
	volatile long*	cancel;				// not 0: stop; may be NULL
	void			(*progress)(void* context, uint64_t done, uint64_t total);	// may be NULL
	FnImpRead		check;				// the copy is a demo (HEAD and the end of the file); NULL: not checked
	FnImpRead		facts;				// base NULL: the copy's facts with its time line (first level, run); NULL: check's take
										// stands
	FnImpReduce		reduce;				// base NULL: reduces the file name (NULL: the name is "imported")
	void*			context;			// of progress, check and facts
};

enum EImpCopy { eImpCopied, eImpCopyCancelled, eImpCopyNotDemo, eImpCopyNoSpace, eImpCopyFailed };

// Copies a demo to demos\~srm_import_<pid>_<n>.tmp, checks the copy (taken: what check read of it), then moves it to
// demos\<base>.srdm, <base>_2.srdm ... (EdMoveToFree). base NULL: the name is made after the check, from the source's file
// name (ImpFileBase with c.reduce); when nothing is left of it, from the date, the first level and the run, as
// ImpBaseName says, with the facts of the copy: taken is then what c.facts read of it (the time line, so the level and the
// run are those that the browser shows), or what check read when c.facts is NULL or fails. Only
// the size the source had when it was opened is copied (and checked against the free space). The temporary file is
// flushed and stays open until it has its name, so that ImpCleanLeftovers of another game leaves it alone. Every outcome
// but eImpCopied leaves no file. error: a Windows error for eImpCopyFailed.
int ImpCopyDemo(const wchar_t* source, const char* base, const SImpCopy& c, wchar_t (&to)[kImpPath], SImpTake& taken,
	uint32_t& error);

// Deletes demos\~srm_import_*.tmp that nobody holds open: left by a game that was killed during a copy. Returns how
// many went.
int ImpCleanLeftovers(const wchar_t* demos);

struct SImpProjects { int copied, kept, failed; };
// The projects of a take (R8): <source>\projects\<id8>_<name>.srproj, <name> of a-z 0-9 _ -, are copied to
// demos\projects\ under the same name, when no file has that name there (kept). Names put aside by the editor
// (<name>_old<n>) and projects\_recovery\ are not copied. The copy keeps the source's last write time, not its
// attributes (a read-only file arrives writable).
void ImpCopyProjects(const wchar_t* source_folder, const wchar_t* demos, const uint8_t (&id)[16], SImpProjects& out);

// ---------------------------------------------------------------------------------------------
// The summary and the last folder
// ---------------------------------------------------------------------------------------------

struct SImpCounts
{
	int		imported, projects;				// copied
	int		here, not_demo, being_written, failed;	// skipped
	bool	cancelled;
};
// "Imported 3 demos and 1 project from <folder>; 1 was here already, 1 is not a demo." Only what is not 0, in the
// singular or the plural; "Nothing was imported from <folder>" when nothing came; "There are no demos in <folder>."
// when there was nothing to import (and it was not stopped); " The import was stopped." at the end when it was
// cancelled.
void ImpSummary(const SImpCounts& c, const char* folder, char* out, size_t cap);

// demos\import_from.txt: the folder of the last import, one line of UTF-8. Written after an import that brought
// something. The reading is strict: anything but one absolute path of valid UTF-8 without control characters is
// ignored (false).
bool ImpWriteLastFolder(const wchar_t* demos, const wchar_t* folder);
bool ImpReadLastFolder(const wchar_t* demos, wchar_t* out, size_t cap);

}}
