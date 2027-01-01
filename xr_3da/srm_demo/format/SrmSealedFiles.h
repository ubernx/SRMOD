#pragma once

// Bodies of the items of the sealed stream (SrmSealed.h) that tell which files the game was started with: MOUNT, TABLE,
// EXTENTS, ARCHIVE, LOOSE, LOOSETEXT, PROBE, SCAN. rec/SrmFileScan makes them.
//
// All bodies are version 1 and little-endian. Later versions append fields; bytes behind the last known one are ignored.
//
// The order in the stream. Items wait in classes (rec/SrmEncSealed.h), so one may overtake another. What a reader can rely on:
//  - The EXTENTS of an archive come with rising 'first'. ARCHIVE and the archive lines of MOUNT keep their order among each other. So do
//    all loose lines and LOOSE items of one file; those of two files may come in any order.
//  - A LOOSE belongs to the newest loose line of its name in front of it that a MOUNT 'start' or 'later' has ('end' lines do not count).
//    There may be further LOOSE items behind the same line, and a line without one.
//  - The n-th LOOSETEXT of a name belongs to the n-th LOOSE of this name with LOF_TEXT, which stands in front of it. Only the files that come
//    early (below) have texts, and these come before the names and hashes of all other files.
//  - TABLE, EXTENTS, ARCHIVE, PROBE and the archive line of MOUNT are tied by the number of the archive alone. Each may come first. How many
//    extents there are is in ARCHIVE, and they may still be missing when it is there.
//  - The parts of one MOUNT have the same 'mount'. Archives and aliases stand in other parts than loose files, and between the parts of
//    one MOUNT there may be parts of another, and LOOSE items of the files that stand in the parts before. A loose file is in the same
//    class in all of its lines and items, so a part has only files of one class: at most kSealedEarlyLoose files that a configuration
//    includes, that hide an entry of an archive, or that are configuration, XML or script come before all others.
//  - A large TABLE comes behind everything else, and in front of it the EXTENTS of archives with very many extents. The hash of a table is
//    in the line of its archive, the number of the extents in ARCHIVE.
//
// Encode gives the length, or 0 when the body does not fit or a value is outside its range; Decode gives false for a body
// that is cut or has a value outside its range, 'out' is all zero then. Pointers of a decoded body point into the input.
//
// Pure: standard library only, memory from malloc or from the caller, nothing throws.

#include <stddef.h>
#include <stdint.h>

#include "../crypto/SrmCrypto.h"
#include "../rec/SrmArchive.h"

namespace srmd {

enum
{
	kSealedItemLooseText = 17,			// the number of the item LOOSETEXT
	kSealedMaxTable = 4 << 20,			// a table of an archive, stored and decoded
	kSealedMaxExtents = 4096,			// of one EXTENTS item
	kSealedMaxReadable = 64 << 20,		// above it a loose file is named only, and a compressed extent is not unpacked
	kSealedMaxText = 256 << 10,			// a loose file whose text goes along
	kSealedMaxName = 260,
	kSealedMostLoose = 40000,			// loose files that have lines and items of their own. When more of them hide entries or are included, every
										// archive has the same number of places for those that it knows
	kSealedKeptLoose = 2048,			// the last of them are kept for what hides an entry or is included, and for configuration, XML and scripts
	kSealedKeptKnown = 1024,			// and the last of these for what hides an entry or is included
	kSealedEarlyLoose = 4096,
	kSealedMountPart = 256 << 10		// a MOUNT item
};

// ---------------------------------------------------------------------------------------------
// The extents of an archive: the places its table names, each once, in the order in which they first stand there. A row
// without bytes (a folder) has none. The bytes of a row are stored as they are when 'stored' equals 'real'.
//
// The time that Read takes grows with the size of the table only, not with what stands in it.
// ---------------------------------------------------------------------------------------------

struct SArchiveExtent { uint32_t ptr, stored, real; };
const uint32_t kNoExtent = 0xFFFFFFFFu;

class CExtentTable
{
public:
	explicit CExtentTable(IArchiveMemory* memory = nullptr) : m_memory(memory), m_table(nullptr), m_rows(nullptr), m_of(nullptr), m_extents(nullptr), m_row_count(0), m_count(0), m_damaged(false) {}
	~CExtentTable() { Clear(); }
	CExtentTable(const CExtentTable&) = delete;
	CExtentTable& operator=(const CExtentTable&) = delete;

	// The stored bytes of the table chunk. False: it does not decode, is above kSealedMaxTable, is damaged and gives not one row, or
	// there is no memory. Damaged: a name of 260 bytes or more, a row that is cut or too short (nothing behind it is given), or a
	// compressed table that is cut or that takes bytes from a table before it (LzhufDecode). The rows are those that the engine gets, but for
	// such bytes, and their names end where they end for it.
	bool Read(const uint8_t* stored, size_t n, bool compressed);
	void Clear();

	bool Damaged() const { return m_damaged; }
	uint32_t Rows() const { return m_row_count; }
	const SArchiveEntry& Row(uint32_t i) const { return m_rows[i]; }	// the name lives as long as this object
	uint32_t ExtentOf(uint32_t row) const { return m_of[row]; }		// kNoExtent: a folder
	uint32_t Count() const { return m_count; }
	const SArchiveExtent& At(uint32_t i) const { return m_extents[i]; }

private:
	void* Get(size_t n);
	void Give(void* p);

	IArchiveMemory* m_memory;		// null: malloc
	uint8_t* m_table;
	SArchiveEntry* m_rows;
	uint32_t* m_of;
	SArchiveExtent* m_extents;
	uint32_t m_row_count, m_count;
	bool m_damaged;
};

// SHA256("srdm-v1/archive" | u64 size | table hash | u32 n | n digests of 32 bytes over the stored bytes of the extents).
// The digest of an extent that could not be read is all zero.
class CArchiveRoot
{
public:
	void Begin(uint64_t size, const SSha256& table_hash, uint32_t n);
	void Add(const SSha256& stored) { m_hash.Update(stored.b, sizeof(stored.b)); }
	SSha256 Final() { return m_hash.Final(); }
private:
	CSha256 m_hash;
};

// ---------------------------------------------------------------------------------------------
// TABLE: the table chunk of an archive as it is stored
// ---------------------------------------------------------------------------------------------

enum { STF_COMPRESSED = 1, STF_LEFT_OUT = 2,		// left out: above kSealedMaxTable, no bytes follow
	STF_CUT = 4 };				// the chunk says that it goes on behind the end of the file; these are the bytes that are there
struct SSealedTable
{
	uint32_t archive;			// index in mount order
	uint8_t flags;
	uint32_t size;				// of the stored chunk
	const uint8_t* bytes;
};
enum { kSealedTableHead = 9 };
size_t Encode(const SSealedTable& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SSealedTable& out);

// ---------------------------------------------------------------------------------------------
// EXTENTS: 8 bytes per extent, the beginning of the SHA-256 of its unpacked bytes
// ---------------------------------------------------------------------------------------------

// Too large: a compressed one that has more than kSealedMaxReadable bytes, stored or unpacked. Its stored bytes are in the root.
enum EExtentStatus { EXT_OK = 0, EXT_TOO_LARGE = 1, EXT_OUTSIDE = 2, EXT_NOT_UNPACKED = 3, EXT_READ_ERROR = 4, EXT_NO_MEMORY = 5,
	EXT_LEFT_OUT = 6 };			// not read: see ARC_LEFT_OUT
struct SExtentBad { uint32_t at; uint8_t status; };	// at: from 'first'
struct SSealedExtents
{
	uint32_t archive, first, count;
	uint32_t bad_count;
	const uint8_t* bad;			// 5 bytes each: u32 at, u8 status; rising
	const uint8_t* digests;		// 8 bytes each; zero for a bad one

	SExtentBad Bad(uint32_t i) const;
	const uint8_t* Digest(uint32_t i) const { return digests + 8 * (size_t)i; }
};
enum { kSealedExtentsHead = 16, kSealedExtentsMax = kSealedExtentsHead + 13 * kSealedMaxExtents };
size_t Encode(uint32_t archive, uint32_t first, uint32_t count, const SExtentBad* bad, uint32_t bad_count, const uint8_t* digests,
	uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SSealedExtents& out);

// ---------------------------------------------------------------------------------------------
// ARCHIVE: one archive is complete
// ---------------------------------------------------------------------------------------------

enum EArchiveStatus
{
	ARC_OK = 0,
	ARC_NO_HANDLE = 1,			// no root, no extents
	ARC_NO_TABLE = 2,			// no table that can be read: no extents, the root is the SHA-256 of the whole file
	ARC_DAMAGED = 3,			// the table is damaged (CExtentTable::Damaged, STF_CUT): the extents of the rows that it gives all the
								// same; the root is the SHA-256 of the whole file
	ARC_LEFT_OUT = 4			// the extents lie over each other or unpack to so much that the largest were left out
								// (EXT_LEFT_OUT); the root is the SHA-256 of the whole file
};
// Of ARCHIVE and PROBE. A part of the file was locked by another program (LockFile): ReadFile refuses it. A mapping, with which the
// engine reads, does not, so the scan took such a part from one.
enum { SRF_LOCKED = 1 };
struct SSealedArchive
{
	uint32_t archive;
	uint8_t status;
	uint64_t size;				// of the file itself, also when it has more than 32 bits, of which the engine keeps no more
	SSha256 root;				// all zero for that of a whole file that could not be read
	uint32_t extents, unreadable;
	uint64_t hashed_at;			// FILETIME, UTC
	uint32_t ms;				// how long it took
	uint32_t rows;				// of the table
	uint8_t flags;				// SRF_
};
enum { kSealedArchiveSize = 70 };
size_t Encode(const SSealedArchive& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SSealedArchive& out);

// ---------------------------------------------------------------------------------------------
// LOOSE and LOOSETEXT: one loose file below a content folder. Names as in MOUNT.
// ---------------------------------------------------------------------------------------------

enum ELooseStatus { LOS_OK = 0, LOS_NOT_READABLE = 1, LOS_NAMED_ONLY = 2 };
// A file that could not be read is tried again, some times, when it can be opened: another LOOSE.
enum { LOF_TEXT = 1,				// a LOOSETEXT of this file follows
	LOF_HIDES = 2,				// a mounted archive has an entry of this name
	LOF_INCLUDED = 4,			// a configuration in an archive includes it
	LOF_LOCKED = 8,				// as SRF_LOCKED
	LOF_HELD = 16 };			// with LOS_NOT_READABLE: an open or a read did not come back within some seconds, or another program has an
								// oplock on the file and does not give it back
struct SSealedLoose
{
	uint8_t status, flags, cls;	// cls: EFileClass
	uint64_t size;				// the bytes that were hashed
	SSha256 hash;
	uint64_t hashed_at;			// FILETIME, UTC: when the last byte was read, or when that was given up
	const char* name;
	uint32_t name_n;
};
enum { kSealedLooseMax = 53 + kSealedMaxName };
size_t Encode(const SSealedLoose& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SSealedLoose& out);

struct SSealedLooseText
{
	const char* name;
	uint32_t name_n;
	const char* text;
	uint32_t text_n;
	uint32_t changed;			// how many places of the text are not those of the file: %user%, %pc%, paths, ends of lines that were cut
};
enum { kSealedLooseTextHead = 10 };	// u16 length of the name, name, u32 changed, u32 length of the text, text
size_t Encode(const SSealedLooseText& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SSealedLooseText& out);

// ---------------------------------------------------------------------------------------------
// PROBE: a block of an archive, read again
// ---------------------------------------------------------------------------------------------

enum { kProbeBlock = 1 << 20 };
struct SSealedProbe
{
	uint32_t number;			// minute of the take, from 0
	uint32_t archive;
	uint64_t offset;			// a multiple of kProbeBlock
	uint32_t size;				// kProbeBlock, less at the end of the archive; 0: it could not be read
	SSha256 hash;
	uint8_t flags;				// SRF_
};
enum { kSealedProbeSize = 53 };
size_t Encode(const SSealedProbe& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SSealedProbe& out);
// Where the block lies: the archives in mount order, cut into blocks, block 'value' modulo their number. False: no bytes.
bool ProbePlace(uint64_t value, const uint64_t* sizes, uint32_t n, uint32_t& archive, uint64_t& offset, uint32_t& size);

// ---------------------------------------------------------------------------------------------
// SCAN: how far the scan has come
// ---------------------------------------------------------------------------------------------

enum EScanState { SCAN_NOT_BEGUN = 0, SCAN_RUNS = 1, SCAN_DONE = 2, SCAN_FAILED = 3 };
// Why it (nearly) stands still; 0: it does not, or there is nothing to do.
enum
{
	SCW_PROCESSOR = 1,			// the scan runs, does less than a MiB, or some files, in two seconds and gets next to no processor time
	SCW_ENCODER = 2,			// results wait, and the encoder of the stream had no room for a single one; the scan itself goes on
	SCW_DISK = 4,				// the scan runs, as slowly: an open or a read has not come back
	SCW_HELD = 8,				// a command of a test (-srm_test) has stopped the scan in this process; it stays when the scan goes on
	SCW_LOAD = 16,				// since the SCAN before, the scan has rested because a level was loading
	SCW_OUTSIDE = 32			// something outside of the recorder has suspended or ended the thread of the scan in this process; a suspended one was woken, and this stays
};
struct SSealedScan
{
	uint8_t state, slowed;		// slowed: a level is loaded, so the scan keeps to its limit
	uint8_t waits;				// SCW_
	uint8_t trickles;			// 1: it (nearly) stood still for a minute and does a MiB, or some files, a second now, at the normal priority
	uint32_t steps;				// reads, extents, tables and looks at files so far, of the process: it rises as long as anything moves
	uint32_t archives_done, archives, extents_done, extents;
	uint64_t bytes_done, bytes;	// of the extents
	uint32_t loose_done, loose;	// hashed, and all that have or get lines; 0 until the scan has chosen them
	uint32_t waiting;			// results that the encoder of the stream has not taken for this take yet
	uint32_t looked;			// loose files that were looked at on the disk: so many have a line
	uint32_t queued;			// items of every kind that wait in the encoder and are not in the stream yet
};
enum { kSealedScanSize = 60 };
size_t Encode(const SSealedScan& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SSealedScan& out);

// ---------------------------------------------------------------------------------------------
// MOUNT: lines that end in \n, fields parted by a tab, in the code page of the engine
// ---------------------------------------------------------------------------------------------
//
//   mount    start|later|end, time now, start time of the process, SHA-256 of fsgame.ltx as the engine read it, archives, aliases,
//            loose files, other loose files, how many of the archives and loose files were looked at on the disk, from which one on
//            (the archives, then the loose files, in the order of their lines; it goes on at the first behind the last), number of
//            this part from 0, 1 when a part with a higher number exists, loose files that were left out for want of memory, the working
//            directory of the process is the folder that its path leads to (1, 0), USN that the volume of the working directory
//            would have given next when the process began, the engine has archives or loose files that are in no line yet (1, 0),
//            number of the MOUNT in this process, the same in all of its parts (those of other takes are missing), number of loose files
//            above kSealedMostLoose, which have no line and no items, the SHA-256 over them (CLooseRest) or '-' without any
//   archive  index, name, size, SHA-256 of the stored table, writer_at_mount, then of the disk: write time, change time,
//            the path leads to the file that the engine has open (1, 0), USN, time when the main thread of the game told of it
//   alias    name, flags (FS_Path), path
//   loose    name, class, size and time that the engine registered (seconds since 1970), then of the disk: size, write time,
//            change time, USN, the highest USN of the folders between the game folder and the file, the name leads out of its
//            place below the game folder (1, 0), it is the file of the first look (1, 0), another program has it open for writing or
//            has a view that it can write to (1, 0; '-' also when an oplock hides the answer), the engine's table leads to this file (1; 0: to an
//            entry of the same name in an archive)
//
// start: what the engine had when it began, and the disk as it was at the first look, which begins with the process; the take may have
// begun much later. It comes in parts, as the looks go on: configuration, scripts, shaders and geometry first. later: what the engine has
// registered since, and loose files whose disk part or whose last field changed; a LOOSE of the file follows, unless only the last two fields
// are others or the file was hashed too often. end: the first line, and the archives and loose files, of those that have a line, whose disk
// part is not that of their first line. The numbers of archives and loose files are those of the moment, archives: of the engine itself,
// loose files: all that have or get lines (0: they are not chosen yet). The two about the look are 0 in a later item; else the last part
// has the final number of files looked at.
//
// An item has at most kSealedMountPart bytes. Times are FILETIME values in UTC. '-' is a value that could not be found out. A USN is
// the number of the last entry about a file in the change journal of its volume; '-' also for another volume than that of the working
// directory. Names and paths are relative to the game folder, a path below another content folder begins with its alias, any other is
// the word 'outside', for an archive with its file name. The name of a loose file that an archive has too, or that a configuration in an
// archive includes, is given as it is, and so are the three names gamedata\speedrun\timer.ltx, gamedata\config\speedrun\timer.ltx and
// gamedata\config\timer.ltx, where the timer looks for its split table. In all others the names of the account and the PC become %user% and %pc%.

// Collects lines. After a failed allocation Ok is false and nothing more is taken.
class CMountLines
{
public:
	explicit CMountLines(IArchiveMemory* memory = nullptr) : m_memory(memory), m_p(nullptr), m_n(0), m_cap(0), m_ok(true), m_first(true) {}
	~CMountLines();
	CMountLines(const CMountLines&) = delete;
	CMountLines& operator=(const CMountLines&) = delete;

	void Field(const char* s, size_t n);	// a control character becomes '?'
	void Field(const char* s);
	void Number(uint64_t v);
	void Hash(const SSha256& v);
	void Unknown() { Field("-", 1); }
	void End();								// of the line
	void Clear() { m_n = 0; m_first = true; }	// keeps its memory; Ok stays as it is
	bool Ok() const { return m_ok; }
	const char* Text() const { return m_p; }
	size_t Size() const { return m_n; }

private:
	void Add(const char* s, size_t n);
	IArchiveMemory* m_memory;		// null: malloc
	char* m_p;
	size_t m_n, m_cap;
	bool m_ok, m_first;
};

struct SDiskFacts
{
	bool known;
	uint64_t size, written, changed;
	bool usn_known; uint64_t usn;
	// Of a loose file only.
	bool folders_known; uint64_t folders;		// the highest USN of its folders
	bool elsewhere_known, elsewhere;
	bool first_known, first;					// the file of the first look
	bool writer_known, writer;					// an open for reading that allows no writer is refused
};
enum EMountKind { MNT_START = 0, MNT_LATER = 1, MNT_END = 2 };
struct SMountHead
{
	EMountKind kind;
	uint64_t now, process_start;
	bool config_known;
	SSha256 config;
	uint32_t archives, aliases, loose, other, looked_at, looked_from, part;
	bool more;
	uint32_t missing;
	bool folder_known, folder_same;
	bool usn_known; uint64_t usn;
	bool behind;
	uint32_t mount, rest;
	bool rest_known; SSha256 rest_hash;
};
struct SMountArchive
{
	uint32_t index;
	const char* name; uint32_t name_n;
	uint64_t size;
	bool table_known;
	SSha256 table;
	bool writer_at_mount;
	SDiskFacts disk;			// size: not in the line, 0
	bool same_known, same;
	uint64_t noticed;
};
struct SMountAlias { const char *name, *path; uint32_t name_n, path_n; uint32_t flags; };
struct SMountLoose { const char* name; uint32_t name_n; uint8_t cls; uint32_t size, mtime; SDiskFacts disk; bool used; };	// used: by the engine's table

// SHA256 over the loose files that have no lines, in the order of the engine's table: name as a line would have it, a zero byte, u32 size,
// u32 time as the engine registered them.
class CLooseRest
{
public:
	CLooseRest() { m_hash.Reset(); }
	void Add(const char* name, size_t n, uint32_t size, uint32_t mtime);
	SSha256 Final() { return m_hash.Final(); }
private:
	CSha256 m_hash;
};

void AddLine(CMountLines& out, const SMountHead& v);
void AddLine(CMountLines& out, const SMountArchive& v);
void AddLine(CMountLines& out, const SMountAlias& v);
void AddLine(CMountLines& out, const SMountLoose& v);

enum EMountLine { ML_UNKNOWN = 0, ML_HEAD, ML_ARCHIVE, ML_ALIAS, ML_LOOSE };
struct SMountLine { EMountLine kind; SMountHead head; SMountArchive archive; SMountAlias alias; SMountLoose loose; };
class CMountReader
{
public:
	CMountReader(const char* p, size_t n) : m_p(p), m_left(n), m_bad(false) {}
	bool Next(SMountLine& out);		// false: the end, or a line that is cut or has a wrong field (Bad)
	bool Bad() const { return m_bad; }
private:
	const char* m_p;
	size_t m_left;
	bool m_bad;
};

}	// namespace srmd
