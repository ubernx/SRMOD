#pragma once

// The import of demos, the game's side (design "I. Import",
// rulings R2, R4, R6 to R9): one job for the browser's import view and for "srm_demos_import". It lists a source folder
// and copies demos from it on a worker thread; the decisions and the file work are SrmEdImport.h. Engine header:
// include it after the engine's stdafx.h. Every function is for the main thread.
//
// Life: a list or an import starts a worker (THREAD_MODE_BACKGROUND_BEGIN); while it runs the job is a pureFrame, which
// writes the log line of each file and the summary on the main thread, and a pureAppEnd, which cancels, waits and so
// deletes the temporary file. One runs at a time, for the view and the console together. The rows of the last list stay
// until the next list starts. Part of SrmGameUnitEd.cpp.

#include "SrmEdFacts.h"
#include "SrmEdImport.h"
#include "../../../srm_demo/SRMDemoReader.h"

namespace srmd { namespace ed {

enum EImportBy { eImportByNobody, eImportByView, eImportByConsole };

enum EImportRow
{
	eRowNew,			// not here yet: Import copies it
	eRowHere,			// a demo with its take id and its size lies in demos\ or demos\_unsaved\ (its projects still come)
	eRowNotDemo,		// the reader refuses it
	eRowBeingWritten,	// another program writes it
	eRowImported,		// copied by the last import: imported_as
	eRowFailed			// the copy failed: error (0: too little free space); listed so: a path of MAX_PATH or more (error 206)
};

struct SImportRow
{
	wchar_t			path[kImpPath];
	char			name[kImpName];		// the file name without ".srdm", in the ANSI code page, as the browser shows names
	u64				size, mtime;		// mtime: last write, FILETIME as a number
	SFacts			facts;				// the list reads HEAD and the end of the file (facts.open, facts.info; not indexed): the time line
										// is read for the selected row by the view (FactsRead), as the Saved list does
	char			date[24];			// "yyyy-mm-dd hh:mm:ss" UTC: of the recording, else of the file (the list's order)
	char			base[kImpBase];		// the name its file name gives (ImpFileBase), before a free number is added; empty: nothing is
										// left of it, the copy is named after its date, level and run (ImpCopyDemo)
	bool			selected;			// the file that the source named
	volatile long	state;				// EImportRow; the worker changes it during an import
	// Filled by the import, valid once done is 1.
	volatile long	done;				// the import is through with this row (also when it was skipped)
	char			imported_as[kImpBase];	// the name in demos\ without ".srdm"
	int				projects;			// projects copied into demos\projects\ (R8)
	u32				error;				// Windows error of eRowFailed
	bool			logged;				// main thread only
};

struct SImportProgress
{
	bool			listing, importing;
	int				file, files;		// the file that is copied (1 to files) of the rows that are copied
	int				row;				// its row, -1: none
	u64				done, total;		// bytes of that file (counted in KiB)
};

// Starts to list the folder of source on a worker. False: why (one line, without the log prefix) and nothing has
// changed. The rows of the last list go; ImportListId() names the new list.
bool ImportList(const SImpSource& source, EImportBy by, string256& why);
// Imports one row of the list "list" (ImportListId() when it was started), or every row (row -1): rows that are not
// eRowNew are skipped and counted; a row that is here already gets its projects. False: why, also when another list
// was started since (the console lists too).
bool ImportRows(int row, u32 list, EImportBy by, string256& why);
// srm_demos_import: lists source, then imports its file, or every new demo of the folder.
bool ImportListAndImport(const SImpSource& source, EImportBy by, string256& why);
// "srm_demos_import <file or folder>": refusals and the source as the console gives them.
void ImportConsole(LPCSTR args);

// NULL, or why no list or import may start now: one runs, a demo is open, a render job runs.
LPCSTR ImportRefused();
bool ImportBusy();					// a list or an import runs
EImportBy ImportStartedBy();		// eImportByNobody when nothing runs
void ImportCancel();				// the worker stops after the current block; the temporary file goes
void ImportViewGone();				// the browser closes: cancels what the view started, not what the console started
void ImportProgress(SImportProgress& out);

// The rows of the last list, newest first; NULL and 0 while a list runs. state, done, imported_as, projects and error
// change during an import: read imported_as, projects and error only once done is 1.
const SImportRow* ImportRowList(int& count);
const SImpSource& ImportSource();	// of the last list
u32 ImportSerial();					// counts the lists and imports that ended: the view sees that one is done
u32 ImportListId();					// counts the lists that started
int ImportListResult();				// how the last list ended: its files, -1: the folder cannot be read, -2: stopped
// What the last list or import that ended says, "" while one runs and before the first: "N files in X.", "There are no
// demos in X.", "X cannot be read.", "The listing of X was stopped.", or the summary of an import (ImpSummary).
LPCSTR ImportSummary();
// This game's demos\ and demos\_unsaved\ as full paths.
void ImportOwnFolders(wchar_t (&demos)[kImpPath], wchar_t (&unsaved)[kImpPath]);
// The folder of the last import that brought something (demos\import_from.txt); false: none, or the file is bad.
bool ImportLastFolder(wchar_t (&out)[kImpPath]);

}}
