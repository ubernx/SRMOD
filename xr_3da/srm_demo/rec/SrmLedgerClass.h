#pragma once

// The file ledger of the recorder, the part without the engine (design
// E.6a LEDGER, F.2, F.3): the classes of files, what the open hook copies, the ring facts of the range RT_LEDGER, and
// the encoder that turns them into the LEDGER records on the writer thread.
//
// The open hook (any game thread) only decides by the name whether a file is hashed, and copies the bytes that the
// game got into the blob path. It never hashes, never touches the disk and never waits: a full ring or blob path
// costs the file its copy, and the writer reads the file itself ("re-read"). Everything else happens here, on the
// writer thread: hashing, the repeat count, re-reading, the archive tables, the module list.
//
// SrmLedger.cpp holds the engine side: the hook entry functions, the start scan, the copy of the configuration and
// the disk and module access behind ILedgerIo. The allow-list generator of the verifier (P09c) uses the classes here
// and SrmArchive.h.
//
// Pure: standard library types only, memory from malloc, nothing throws.

#include <chrono>

#include "SrmWriter.h"
#include "SrmArchive.h"

namespace srmd {

// ---------------------------------------------------------------------------------------------
// Classes (E.6a)
// ---------------------------------------------------------------------------------------------

// The content folders of fsgame.ltx: what the aliases of kLedgerContentAliases stand for, absolute, the paths with
// their trailing backslash, the root of $level$ as the engine keeps it (with or without one). Filled once by the main
// thread before the first take opens.
const size_t kLedgerContentMax = 16;
struct SLedgerContent
{
	char path[kLedgerContentMax][520];
	size_t n[kLedgerContentMax];
	size_t count;
};
// $game_data$ and every $game_*$ alias of the shipped fsgame.ltx but $game_saves$, NULL-terminated. Each one's root
// may be any other alias (LocatorAPI.cpp), so $game_config$ can lie below $app_data_root$ while $game_data$ does not.
extern const char* const kLedgerContentAliases[];
// The alias whose root, not its path, is a content folder: the engine reads each level's level.ltx through it, from
// that root plus the level's name (CApplication::Level_Set, FS_Path::_set), and its path changes with every level.
// Its root is whatever its line of fsgame.ltx names, so it may lie below $app_data_root$ too.
extern const char* const kLedgerLevelAlias;
// Adds one folder; empty or too long paths and a full list are skipped.
void LedgerContentAdd(SLedgerContent& c, const char* path);
// What one alias of fsgame.ltx stands for: its path, or with 'root' its root as the engine keeps it (FS_Path::m_Root).
// An empty text for an alias that is not there.
typedef void (*LedgerAliasFn)(const char* alias, bool root, char* out, size_t cap, void* user);
// The content folders: the path of every alias of kLedgerContentAliases and the root of kLedgerLevelAlias.
void LedgerContentFill(SLedgerContent& c, LedgerAliasFn fn, void* user);

// The class of a file by its name as the engine opens it (an absolute path, small letters). A .ltx below the
// folder of $app_data_root$ and below none of the content folders is a console configuration (user.ltx, cfg_load),
// any other .ltx a configuration. fsgame.ltx may set $app_data_root$ to the game folder, which holds gamedata\ too,
// or put any content alias below $app_data_root$: the game's own loose configuration must stay class 1 then.
// 'content' has no default: without the content folders every .ltx below $app_data_root$ would get the class that
// X10 does not look up.
uint8_t LedgerClass(const char* name, size_t n, const char* app_data_root, size_t root_n,
                    const SLedgerContent* content);
// Whether this name, below the game folder ("$fs_root$\" may stand in front), is one of the three places where the engine's timer looks for its split table when fsgame.ltx
// is that of the game (SpeedrunTimer.cpp, resolve_timer_config_path). Nobody's name is in these three, whatever the account is called, so
// they are given as they are.
bool LedgerSplitTable(const char* name, size_t n);
// Classes 1 to 5, 7, 11 and 12.
bool LedgerHashed(uint8_t cls);
// Up to how many bytes the open hook copies a file of the class (F.3): 1 MiB for configuration, XML, script and
// console configuration, 256 KiB for the other hashed classes, 0 for the classes that are named only.
uint32_t LedgerCopyLimit(uint8_t cls);
// F.2: every module that is not one of Windows' own, and d3d9.dll, dinput8.dll and *oal.dll wherever they are.
bool LedgerModuleWantsHash(const char* name, size_t n, uint8_t where);

// ---------------------------------------------------------------------------------------------
// Ring facts of the range RT_LEDGER
// ---------------------------------------------------------------------------------------------

// A fact with a string has its uint16_t length as its last fixed member; the bytes follow without a terminator.
enum ELedgerFact
{
	LF_OPEN = RT_LEDGER + 1,	// SLedgerFactOpen + name
	LF_ABORT,					// SLedgerFactAbort: the rest of a file's bytes will not come
	LF_SAVE,					// SLedgerFactSave + name: a save the game wrote; its bytes follow on the blob path
	LF_CONFIG					// SLedgerFactConfig + a piece of the canonical dump of pSettings
};

const uint32_t kLedgerNoArchive = 0xFFFFFFFFu;	// vfs of a loose file

struct SLedgerFactOpen
{
	uint32_t ref;				// open reference, from 1 per take
	uint32_t blob;				// id of the bytes on the blob path; 0: nothing was copied
	uint32_t vfs, ptr, size_real, size_compressed, modif;	// as in the engine's file table
	uint8_t cls, flags;			// EFileClass, EOpenFlag
	uint16_t len[1];			// name
};
struct SLedgerFactAbort { uint32_t blob; };
// The file is u32 raw, then the stored bytes (alife_storage_manager.cpp); the blob carries all 4 + stored bytes.
struct SLedgerFactSave { uint32_t ref, blob, stored, raw; uint16_t len[1]; };
// One run of the dump: pieces 0, 1, ... in order; 'last' ends it. A run that misses a piece is dropped.
struct SLedgerFactConfig { uint32_t run, seq, last, pad; };

// ---------------------------------------------------------------------------------------------
// The open hook, any thread
// ---------------------------------------------------------------------------------------------

// The push of the recorder: SRMDemoPush in the game (refuses while the start of a take is not in the ring),
// RingPush in the tests.
typedef bool (*LedgerPushFn)(uint16_t type, uint64_t qpc, const void* a, uint32_t na, const void* b, uint32_t nb);

struct SLedgerHook
{
	volatile long ref;				// last open reference of the take; the main thread sets 0 at a take start
	volatile long blob;				// last blob id of the process: never reused, so a late piece of an old take finds nothing
	char app_data_root[520];		// set once by the main thread before the first take opens
	size_t root_n;
	SLedgerContent content;			// the content folders, set with app_data_root
	LedgerPushFn push;
};

// The OPEN fact, then the copy of the bytes if the class and the size want one. 'flags': OPF_STREAM for a stream
// reader (data is null then), OPF_START_SCAN for an entry of the start scan. Gives the open reference, 0 when the
// fact was refused.
uint32_t LedgerOpen(SLedgerHook& h, uint64_t qpc, const char* name, uint32_t vfs, uint32_t ptr, uint32_t size_real,
                    uint32_t size_compressed, uint32_t modif, const void* data, uint32_t data_size, uint8_t flags);
// A save written by the game: the fact, then u32 raw and the stored bytes in pieces of kBlobPiece.
uint32_t LedgerSave(SLedgerHook& h, uint64_t qpc, const char* name, const void* stored, uint32_t stored_n, uint32_t raw);

// ---------------------------------------------------------------------------------------------
// What the writer needs of the machine
// ---------------------------------------------------------------------------------------------

struct SLedgerModuleInfo
{
	char name[520];				// file name only, as Windows has it: the longest one has 255 characters of up to two bytes
	SSha256 path;				// a hash of the full path, which itself goes nowhere
	uint8_t where;				// 0 game folder, 1 system (SystemModule, SrmSystem.h), 2 other
	uint32_t size, link_time, mtime;
	uint16_t version[4];
	bool gone;					// it was unloaded since the list was made: only name, path and 'where' are known, the last one by the path alone
};

// Writer thread. Paths are in the game's code page. Times are seconds since 1970 (UTC), as _finddata_t gives them
// to the engine's file table.
struct ILedgerIo
{
	// The archives of the game, i from 0 until false.
	virtual bool Archive(uint32_t i, char* path, size_t cap) = 0;
	virtual bool Stat(const char* path, uint64_t& size, uint32_t& mtime) = 0;
	virtual bool ReadAt(const char* path, uint64_t offset, void* p, uint32_t n) = 0;
	// The whole file through SHA-256; size and time as found when it was opened. HF_FAILED: it cannot be opened or read. HF_MORE: it
	// has more than 'most' bytes, and none of them was read.
	enum EHashFile { HF_FAILED, HF_DONE, HF_MORE };
	virtual EHashFile HashFile(const char* path, uint32_t most, uint64_t& size, uint32_t& mtime, SSha256& out) = 0;
	// The same for one long file, 'most' bytes in one call. first: a new file, and what is left of the one before is given up. After
	// HF_MORE the same file is asked for again with first = false; HashFile may be called for others in between.
	virtual EHashFile HashPiece(const char* path, bool first, uint32_t most, uint64_t& size, uint32_t& mtime, SSha256& out) = 0;
	// Nobody asks for the long file any more: it is closed. Without one this does nothing.
	virtual void HashPieceEnd() = 0;
	// Behind a call that failed: there is no such file (any more). False: another program may hold it, and it can come free.
	virtual bool Gone(const char* path) = 0;
	// An archive entry's stored bytes to its real bytes (the engine's rtc_decompress). False: not possible.
	virtual bool Decompress(const void* in, uint32_t n, void* out, uint32_t out_n) = 0;
	// A new list of the process's modules; their count. whole: false when there are more, or when there is no list.
	virtual uint32_t Modules(bool& whole) = 0;
	virtual bool Module(uint32_t i, SLedgerModuleInfo& out) = 0;
	virtual bool HashModule(uint32_t i, SSha256& out) = 0;
protected:
	~ILedgerIo() {}
};

// Gets the pieces of the configuration dump as they come (LF_CONFIG), so that nobody has to keep a copy of the whole.
// Writer thread.
struct ISrmConfigSink
{
	virtual void ConfigPiece(bool first, const void* bytes, uint32_t n, uint64_t t_us) = 0;	// first: a new run begins
	virtual void ConfigEnd(const SSha256* hash) = 0;		// of the run; null: a piece is missing, or no hash could be made
protected:
	~ISrmConfigSink() {}
};

// ---------------------------------------------------------------------------------------------
// The encoder of the LEDGER stream (and of EVT SAVE_WRITTEN, whose open reference only the ledger knows)
// ---------------------------------------------------------------------------------------------

class CLedgerEncoder : public ISrmStreamEncoder
{
public:
	enum
	{
		kFileSlots = 32768,			// files of one take that the repeat count knows (about 1.8 MiB)
		kEntrySlots = 8192,			// archive entries re-read in this process
		kModuleSlots = 512,
		kHashers = 8,				// files whose bytes come in more than one piece at the same time
		kMaxArchives = 64,
		kMaxQueue = 65536,			// waiting copies and re-reads each; beyond, the HASH of a file is lost and counted
		kRepeatUs = 1000000,		// a count waits about a second (the group's length) for its REPEAT record
		kModuleCheckUs = 60000000,
		kMaxReread = 256 << 20,		// larger hashed archive entries and loose files are "unreadable"
		kRereadPiece = 1 << 20,		// a stored archive entry is read in pieces of this size (D.3: no allocation per entry)
		// How long one Idle and the end of a take re-read. Not the bytes decide with small files but the opens: a virus scanner
		// that sees a file for the first time holds each for some 7 ms, so 25 000 of them are three minutes of work. The
		// writer has a seal to write every second.
		kRereadMs = 100,
		kRereadEndMs = 1000,		// what is left then has no HASH, and is counted as lost
		kFilePiece = 8 << 20,		// of a loose file between two looks at the clock; a longer one is read in such pieces
		// A file that is there and that cannot be opened or read is asked for again so often, 1, 2, 4, 8 and 16 s behind the time before. Only
		// then it is "unreadable". One that comes free before that has a status of its own (HASH_HELD), because its bytes are those of a later
		// time. All that wait have kHeldMs of an Idle, or one of them.
		kHeldTries = 5,
		kHeldUs = 1000000,
		kHeldMs = 20,
		kHeldEndLooks = 5,			// at the end of a take, 10 ms apart
		kWaitUs = 2000000			// a copy whose last piece did not come by then is re-read
	};

	explicit CLedgerEncoder(ILedgerIo& io);
	~CLedgerEncoder();
	CLedgerEncoder(const CLedgerEncoder&) = delete;
	CLedgerEncoder& operator=(const CLedgerEncoder&) = delete;

	// Bytes that one Idle re-reads (at least one file of each list), beside the time and beside one piece of a long file. Default 4 MiB.
	void SetBudget(uint32_t bytes) { m_budget = bytes; }
	// Before the first take.
	void SetConfigSink(ISrmConfigSink* sink) { m_config_sink = sink; }

	void TakeStart(CGroupOut& out) override;
	void Fact(uint16_t ring_type, uint64_t t_us, const void* p, uint32_t n, CGroupOut& out) override;
	void Blob(uint32_t open_ref, const void* bytes, uint32_t n, bool last, CGroupOut& out) override;
	void Key(uint64_t t_us, CGroupOut& out) override;
	void Epoch(uint32_t epoch, CGroupOut& out) override;
	void Idle(uint64_t t_us, CGroupOut& out) override;
	void AfterSeal(uint64_t t_us, CGroupOut& out) override;
	void TakeEnd(CGroupOut& out) override;
	void Wipe() override;

	// For the tests.
	uint32_t Waiting() const;
	uint32_t Queued() const;

	// Internal, public for the helpers in the .cpp.
	struct SOpen
	{
		uint64_t t_us;
		uint32_t ref, blob, vfs, ptr, size_real, size_compressed, modif, raw;
		uint8_t cls, flags, kind;	// kind 0 open, 1 save written
		bool done;
		int8_t hasher;
		uint32_t received;			// also: bytes read of a long file that is re-read
		uint32_t length;			// of a long file
		uint32_t archive;			// index + 1, 0: loose
		uint32_t name_at, name_n;
		uint64_t due_us;			// of a file that is held: when it is asked for again
		uint64_t held_us;			// and when it was held for the first time
		uint8_t tries;				// how often it was held
	};
	struct SQueue
	{
		SOpen* items;
		uint32_t head, count, cap;
		char* text;
		uint32_t text_n, text_cap;
	};

private:
	typedef std::chrono::steady_clock::time_point STime;
	struct SFile { uint64_t key; uint32_t ref, size, stored, mtime, vfs, ptr, repeats; uint8_t has_hash; uint8_t hash[16]; };
	struct SEntryHash { uint64_t key; SSha256 hash; };
	struct SModuleHash { bool used; SSha256 key, hash; };
	struct SArchive
	{
		char path[520];
		char base[520];				// small letters: the path without its extension, then a backslash
		uint32_t base_n;
		uint64_t size;
		uint32_t mtime;
		uint32_t vfs;				// the engine's index once an open showed it; kLedgerNoArchive before
		bool placeholder;			// an archive of the engine that the list of ILedgerIo did not name
		CArchiveTable table;
	};

	void Begin(uint64_t t_us, CGroupOut& out);
	void LoadArchives();
	void WriteArchive(uint32_t i, uint64_t t_us, CGroupOut& out);
	void WriteModules(uint64_t t_us, CGroupOut& out, bool all);
	void Resolve(SOpen& o, const char* name, const SSha256* exact, CGroupOut& out);
	// The files that wait to be re-read: what the game itself opened, what the start scan found of the files that an archive knows, and
	// the others of the scan. There can be any number of files in each, so each has a share of the time and holds up no other. A long
	// file waits in a list of its own; there the first three stand for the kinds of files. So does a file that another program holds.
	enum ELane { LANE_GAME, LANE_KNOWN, LANE_OTHER, LANE_LONG, LANE_HELD, kLanes };
	// False: the file is held, and nothing was told of it.
	bool Reread(const SOpen& o, const char* name, CGroupOut& out, uint32_t& bytes);
	void Held(const SOpen& o, const char* name, CGroupOut& out);
	void DrainHeld(CGroupOut& out, uint32_t budget, STime end, bool ending);
	static ELane LongKind(const SOpen& o);
	bool RereadPiece(int kind, CGroupOut& out);
	void HashRecord(const SOpen& o, const char* name, SLedgerHash h, CGroupOut& out);
	uint32_t HeldMs(const SOpen& o) const;
	static uint8_t FileStatus(const SOpen& o, uint64_t size, uint32_t mtime);
	void ToReread(const SOpen& o, const char* name, ELane lane, CGroupOut& out);
	bool HashStored(const char* path, uint32_t offset, uint32_t size, SSha256& out);
	void Abort(SOpen& o, CGroupOut& out);
	uint32_t MapArchive(const SOpen& o, const char* name, CGroupOut& out);
	bool Hides(const char* name, uint32_t n) const;
	SFile* FindFile(uint64_t key, bool insert);
	void FlushRepeat(SFile& f, uint64_t t_us, CGroupOut& out);
	void FlushRepeats(uint64_t t_us, CGroupOut& out);
	uint32_t Drain(CGroupOut& out, ELane lane, uint32_t budget, STime end);
	SOpen* FindWaiting(uint32_t blob);
	void Timeouts(uint64_t t_us, CGroupOut& out);
	void Config(const SLedgerFactConfig& f, const uint8_t* bytes, uint32_t n, uint64_t t_us, CGroupOut& out);

	ILedgerIo& m_io;
	uint32_t m_budget;
	bool m_started, m_head_due, m_modules_due, m_modules_cut;
	uint64_t m_now, m_last_repeat, m_last_module_check;

	SFile* m_files;
	uint32_t m_file_count;
	bool m_repeats_due;
	SEntryHash* m_entries;
	uint32_t m_entry_count;
	SModuleHash* m_module_hashes;
	uint32_t m_module_hash_count;
	SSha256* m_modules_written;
	uint32_t m_modules_written_count;
	SSha256* m_paths_written;		// of the modules of this take
	uint32_t m_paths_written_count;

	SArchive* m_archives;
	uint32_t m_archive_count;
	bool m_archives_loaded;

	SQueue m_wait, m_reread[kLanes];
	bool m_long_game = false;		// the last long file that was finished was one that the game opened
	CSha256Fast* m_hasher;			// kHashers of them
	bool m_hasher_used[kHashers];
	CSha256Fast m_one;				// single pieces and archive entries
	uint8_t* m_piece;				// kRereadPiece bytes, once per process
	CSha256Fast m_cfg;				// the running dump of the configuration

	uint32_t m_cfg_run, m_cfg_seq;
	bool m_cfg_ok;
	ISrmConfigSink* m_config_sink;
};

}	// namespace srmd
