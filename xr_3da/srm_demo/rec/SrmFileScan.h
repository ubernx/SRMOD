#pragma once

// The scan of the game's files: a thread of its own reads the archives and the loose files that the engine has in its file
// table, once per process, and makes the items MOUNT, TABLE, EXTENTS, ARCHIVE, LOOSE, LOOSETEXT and PROBE of the sealed stream
// (format/SrmSealedFiles.h). The results stay in memory, so a later take of the process gets them at once.
//
// The archives are read through the engine's own handles (ReOpenFile), never by their paths. A loose file is opened by the name that
// the engine opens it by, relative to the working directory of the process. The thread runs in the background mode of Windows and
// not on processor 0. While a level is loaded it reads at most kFileScanRate.
//
// At first the thread only looks at the archives and loose files on the disk (sizes, times, places). It reads and hashes from Go on: the
// tables of the archives, and for at most two seconds what comes behind them, at the normal priority, then in the background mode. With the tables it chooses the loose files that get
// lines and puts them in order: first all that hide an entry of an archive or are included, then the others; among both configuration, XML and
// scripts, shaders and geometry, the rest. Then the first of them, for some seconds, then archives and loose files in turn, so that neither keeps the others waiting. A loose
// file above kFileScanSmall comes behind all looks.
// Behind its end it takes what the engine registers later, and while a take is open it goes on looking at the loose files, a few at
// a time; one that has changed is hashed again.
//
// On a PC without free time the background mode gives the thread very little, or nothing. The writer thread looks at it with every beat:
// after kFileScanStillMs with less than half of the slices of a trickle it takes the thread out of that mode, and the thread goes on at the
// normal priority (the lower ones get nothing either beside programs that never wait) with one step in kFileScanTrickleMs. When its steps
// come in time and the processors have time to spare again, it goes back. A thread that somebody has suspended is woken, and SCAN says so from then on.
//
// While a level loads the scan begins no new step: a loading time is part of a run. After kFileScanLoadMs in a row it goes on all the same.
// That time does not count for kFileScanStillMs.
//
// A loose file must not hold the scan up. An oplock of another program is asked for its break, but not waited for: the file is told as held
// and tried again later. A call that does not come back for kFileScanCallMs is ended by the writer thread at its next beat.
//
// How long all of it takes follows from the size of the files, not from what stands in them: an archive costs at most about six
// times its size, and all archives together 64 MiB more.
//
// A look at a loose file opens it for a moment in a way that allows no writer, which tells whether there is one. Files are read with
// ReadFile, a range that another program has locked through a mapping, as the engine reads.
//
// This file knows nothing of the engine: SrmFileScanPart.cpp copies the engine's tables on the main thread. Three threads:
// the main thread fills a CScanInput and calls Start, Go, More, Engine and Stop, the writer thread calls Give, everything else runs on
// the scan's thread. There is no lock: results and the lists of files are only added to, a request for a block and a later input
// have one slot each. The writer thread takes no memory from the heap of the scan's thread, which may stand still for long.
// Nothing throws; plain types only, so the header may stand beside the engine's headers.

#include "SrmEncSealed.h"
#include "SrmSanitise.h"
#include "SrmLedgerClass.h"
#include "../format/SrmSealedFiles.h"

namespace srmd {

enum
{
	kFileScanSlice = 1 << 20,			// one read
	kFileScanRate = 40 << 20,			// bytes per second while a level is loaded
	kFileScanTexts = 4 << 20,			// all LOOSETEXT of a process
	kFileScanNewTexts = 2 << 20,		// and of files that no archive and no configuration knows, so that they never take the room of the others
	kFileScanInclude = 1 << 20,			// a larger configuration in an archive is not searched for includes
	kFileScanIncludes = 64 << 20,		// all of them
	kFileScanAgain = 8,					// how often one loose file is hashed again
	kFileScanWriters = 32,				// how many lines tell only that a program has it open for writing, or no longer
	kFileScanWriterLines = 4096,		// and of all files
	kFileScanStillMs = 60000,
	kFileScanTrickleMs = 1000,
	kFileScanLoadMs = 60000,
	kFileScanInTime = 10,				// steps one behind the other
	kFileScanSmall = 1 << 20,
	kFileScanDigests = 512 << 10,		// of all EXTENTS; those of the archives with the most extents come behind the names when there are more
	kFileScanTables = 1 << 20,			// so many bytes of tables wait among the EXTENTS, the tables behind them at the very end
	kFileScanFirstTurnMs = 10000,		// for loose files before the first archive, and between two archives
	kFileScanTurnMs = 3000,
	kFileScanTurn = 64 << 20,			// bytes, of both
	kFileScanCallMs = 8000,
	kFileScanPatienceMs = 1000,			// waiting for oplocks, of a process
	kFileScanMostResult = kSealedMaxTable + 1024	// the largest item, a table: far below the room of the encoder
};

// A heap of its own for what the scan and its input take: the blocks that they give back never reach the engine, which reads
// memory that it has not set. Only what Windows itself takes for the name of a file that is opened, and the copy that OpenLook makes
// of a drive path of 260 letters or more, come from the heap of the process.
class CScanHeap : public IArchiveMemory
{
public:
	CScanHeap();
	~CScanHeap();
	CScanHeap(const CScanHeap&) = delete;
	CScanHeap& operator=(const CScanHeap&) = delete;
	void* Get(size_t n) override;
	void Give(void* p) override;
	void* Zeroed(size_t n);
	void* More(void* p, size_t n);		// as realloc
private:
	void* m_heap;
};

// The working directory and the place in the change journal of its volume. No rights needed. A relative name that is opened starts at the
// directory that the process has open, whatever its path leads to later; "." does not (Windows opens the path then). So the folder
// is opened as early as possible and stays open.
struct SBeginning { void* folder; bool known; uint32_t volume; uint64_t next; };	// folder: a handle, or null
SBeginning TheBeginning();

// What the engine has in memory. The main thread fills it and does not touch it after Start or More.
class CScanInput
{
public:
	CScanInput();
	~CScanInput();
	CScanInput(const CScanInput&) = delete;
	CScanInput& operator=(const CScanInput&) = delete;

	// First. Absolute paths: the folder of the game, and the working directory, to which the engine's names are relative.
	void Folders(const char* game, const char* working);
	void Names(const SPrivacyNames& names) { m_names = names; }
	// As early as the process can tell it.
	void Began(const SBeginning& at) { m_began = at; }
	// The bytes of fsgame.ltx as the engine read them; copied.
	void Config(const void* bytes, size_t n);
	// The aliases of fsgame.ltx, before the loose files: they say which folders hold content. 'root' as in FS_Path.
	void Alias(const char* name, uint32_t flags, const char* path, const char* root);
	// In mount order, as soon as the engine has it: the time is taken here. 'file' stays open as long as the process lives or until Stop.
	void Archive(const char* path, void* file, uint64_t size, bool writer_at_mount);
	// Any file of the engine's table that lies in no archive. Those outside the content folders are only counted.
	// used: the row of the table leads to this file, not to an entry of an archive.
	void Loose(const char* name, uint32_t size, uint32_t mtime, bool used = true);
	// Forgets archives and loose files, for the next More.
	void Again();
	// Another value for another list of loose files, given in the same order. Only for a comparison within the process.
	uint64_t Mark() const { return m_mark; }

	// The rest is for the scan.
	struct SArchive { uint32_t path, base_n; void* file; uint64_t size, noticed; bool writer_at_mount; };	// base: path without the extension
	struct SAlias { uint32_t name, path, flags; bool content; };
	struct SLoose { uint32_t name, size, mtime; uint8_t cls; bool used; };
	const char* Text(uint32_t at) const { return m_text + at; }
	// The name as MOUNT has it. The length, at most kSealedMaxName. plain: the names of the account and the PC stay in it.
	size_t Shown(const char* path, char out[kSealedMaxName], bool file_name = false, bool plain = false) const;
	bool Wide(const char* path, wchar_t* out, size_t cap) const;	// as the engine opens it: a relative name stays one

	SArchive* m_archive;
	SAlias* m_alias;
	SLoose* m_loose;
	uint32_t m_archives, m_aliases, m_loose_files, m_other;
	uint32_t m_missing;				// loose files that found no memory
	uint64_t m_mark;
	SPrivacyNames m_names;
	SBeginning m_began;
	uint32_t m_config, m_config_n;	// place and length of the bytes of fsgame.ltx
	bool m_config_known;
	bool m_ok;						// false: no memory for an archive or an alias
	char m_game[520], m_working[520], m_config_folder[520];		// the last one: $game_config$ as the engine names it

private:
	CScanHeap m_heap;
	uint32_t Keep(const void* p, uint32_t n, bool& ok);
	uint32_t Keep(const char* s, bool& ok);
	SLedgerContent m_content;
	char m_app_data_root[520];
	char* m_text;
	uint32_t m_text_n, m_text_mark, m_text_cap, m_archive_cap, m_alias_cap, m_loose_cap;
};

// Any thread, no state, checks both ends of both buffers. False: 'in' is not the compressed form of 'out_n' bytes.
typedef bool (*ScanUnpackFn)(const void* in, uint32_t n, void* out, uint32_t out_n);

// Where the items go: the encoder of the sealed stream.
struct IScanOut
{
	// Asked before an item that comes again with the next beat when there is none.
	virtual bool Room(uint16_t, size_t, ESealedClass) { return true; }
	// False: no room.
	virtual bool Item(uint16_t type, const void* bytes, size_t n, ESealedClass cls) = 0;
	virtual uint32_t Waiting() = 0;			// how many items it has that are not in the stream yet
	virtual bool ProbeValue(uint32_t number, uint64_t& value) = 0;			// which block is read in this minute of the take
protected:
	~IScanOut() {}
};

class CFileScan
{
public:
	CFileScan();
	~CFileScan();		// for the tests: the game never destroys the one it has, the writer may still ask it at the end
	CFileScan(const CFileScan&) = delete;
	CFileScan& operator=(const CFileScan&) = delete;
	// Begins the look at the disk; 'input' lives as long as this object. 'level' says whether a level is loaded; it is asked on the
	// scan's thread. False: there is no thread, and the SCAN items say so.
	bool Start(const CScanInput* input, ScanUnpackFn unpack, bool (*level)());
	void Go();						// the first take begins: the files are read from here on
	// What the engine has registered since: archives that were not told of yet, and all its loose files; known ones are passed over.
	// 'input' belongs to the scan until MoreFree. Folders, names and aliases as in the first input.
	void More(const CScanInput* input);
	bool MoreFree() const;
	// How many archives the engine has now, and whether it has registered something that More has not told yet.
	void Engine(uint32_t archives, bool behind);
	// A level loads, or no longer. Main thread, as often as it likes; true again without a false in between begins no new time.
	void Loading(bool on);
	// The process ends. Waits at most 'ms'; the thread ends by itself then or dies with the process.
	bool Stop(uint32_t ms);

	void Give(ESealedAsk why, uint64_t t_us, IScanOut& out);		// writer thread, in ISealedBeat::Beat
	// Writer thread, also between two beats: wakes the scan's thread when somebody has suspended it. SCW_OUTSIDE from then on, also when somebody has ended it.
	void Awake();
	void Progress(SSealedScan& out) const;		// any thread; 'waiting' stays 0, 'waits' is that of the last beat

	// For the tests. Before Start: other times than kFileScanStillMs, kFileScanTrickleMs, kFileScanCallMs and kFileScanLoadMs. Any thread: no step until it is
	// called again; SCAN tells it from then on. How often the thread began to trickle.
	void Times(uint32_t still_ms, uint32_t trickle_ms, uint32_t call_ms = kFileScanCallMs, uint32_t load_ms = kFileScanLoadMs);
	void Hold(bool on);
	uint32_t Trickles() const;
	void* Thread() const;

private:
	struct SState;
	SState* m;
};

// For the tests as well.

// Calls 'each' for every file that a configuration includes, by the rules of the engine (xrCore/Xr_ini.cpp, xrXMLParser.cpp):
// 'name' is the engine's name of the configuration, 'config' the folder $game_config$. The names given are not always there.
void FindIncludes(const char* name, const char* text, size_t n, const char* config, void (*each)(void* ctx, const char* name), void* ctx);
// A whole text by the rule of TreatText, line by line. *out comes from 'heap'. 'changed': how many places are not as in the text. False: no
// memory.
bool TreatLines(CScanHeap& heap, const SPrivacyNames& names, const char* text, size_t n, char** out, size_t* out_n, uint32_t* changed = nullptr);

}	// namespace srmd
