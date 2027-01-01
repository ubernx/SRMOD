#pragma once

// The game's archives (.db*) as the file ledger and the allow-list generator see them (design
// F.2, F.3, F.8): where the table chunk is, its hash, and its entries.
//
// The engine reads an archive in xrCore/LocatorAPI.cpp (open_chunk, ProcessArchive): a list of chunks
// { u32 type, u32 size, bytes }, chunk 1 is the table. With bit 31 of the type set the table is first scrambled by
// the trivial encryptor of xr_3da/trivial_encryptor.h, then compressed with the LZHUF code of xrCore/lzhuf.cpp. The
// table itself is the layout of PROTECTED_BUILD: per entry u16 n, then u32 size_real, u32 size_compressed, u32 crc,
// n - 16 bytes of name, u32 ptr. The engine's LZHUF decoder keeps its state in globals and is not safe beside a
// loading game thread; this one is a copy that keeps it in an object.
//
// The table hash of the ARCHIVE record is SHA-256 over the stored bytes of the table chunk, as they are on disk:
// no decoding is needed to compare it with an allow list.
//
// Pure: standard library types only, memory from malloc, nothing throws. An archive is hostile input: every length
// is checked before use.

#include <stddef.h>
#include <stdint.h>

#include "../crypto/SrmCrypto.h"

namespace srmd {

enum
{
	kArchiveTableChunk = 1,
	kArchiveMaxTable = 64 << 20,		// stored or decoded; the tables of the game are about 560 KB in all
	kArchiveMaxEntries = 1 << 20,
	kArchiveMaxChunks = 1 << 20			// in front of the table, without 'cut'
};
const uint32_t kArchiveCompressMark = 0x80000000u;	// CFS_CompressMark

// Random access to one archive file. False: the bytes are not there.
struct IArchiveSource
{
	virtual uint64_t Size() = 0;
	virtual bool ReadAt(uint64_t offset, void* p, uint32_t n) = 0;
protected:
	~IArchiveSource() {}
};

// The table chunk: where its bytes start, how many, and whether they are scrambled and compressed. False: no chunk 1,
// or a chunk that runs past the end of the file.
//
// With 'cut' the walk is that of the engine, which checks nothing: a size is a signed step, and of a table that runs past the end
// the bytes that are there are given (*cut is true then, and 'size' is their number). There is no limit for the number of chunks then,
// only a walk that comes to the same place again ends, or one that leaves the first 4 GiB, where the engine finds nothing any more: a source that must be able to end it earlier refuses to read.
struct STableChunk { uint64_t offset; uint32_t size; bool compressed; };
bool ArchiveFindTable(IArchiveSource& in, STableChunk& out, bool* cut = nullptr);

// The trivial encryptor, decoding direction, in place. 'russian' selects the seeds of RUSSIAN_BUILD; the engine of
// this mod is built without it.
void ArchiveUnscramble(uint8_t* p, size_t n, bool russian = false);

// Where memory comes from when it must not be malloc: a thread that runs beside the game leaves no used blocks behind in the
// heap that the engine takes its own from.
struct IArchiveMemory
{
	virtual void* Get(size_t n) = 0;		// null: none left
	virtual void Give(void* p) = 0;			// may be null
protected:
	~IArchiveMemory() {}
};

// LZHUF as xrCore/lzhuf.cpp writes it: u32 size of the result, then the code. *out comes from malloc (free it), or from 'memory';
// false and *out null for a stream that is cut, that claims more than 'cap' bytes, or that is empty.
//
// With 'cut' the result is that of the engine: a stream that is cut goes on with zeros (*cut is true then), and the last match is
// written whole, so there may be up to 59 bytes more than the stream claims.
//
// The engine's decoder never sets the last 60 bytes of its window, which is a global: a match that reaches one of them before the stream
// has written it gets what another table has left there. No coder makes such a match. Here these bytes are zero; the stream is refused,
// or with 'cut' *cut is true, because nobody can tell from the stream what the engine got.
bool LzhufDecode(const uint8_t* in, size_t n, uint8_t** out, size_t* out_n, size_t cap = kArchiveMaxTable,
	IArchiveMemory* memory = nullptr, bool* cut = nullptr);

// One entry of the table. 'name' points into the decoded table and has no terminator; it is relative to the folder
// that the archive's name gives (gamedata.db0 -> gamedata\) and in the case of the archive. A zero in it is its end, as for the
// engine. It may be longer than any path.
struct SArchiveEntry
{
	const char* name;
	uint32_t name_n;
	uint32_t size_real, size_compressed, crc, ptr;
};

// Walks the decoded table. Gives the number of entries, or -1 when something is wrong with it. An entry that is longer than the
// engine allows is given all the same, and those behind it, since the release build of the engine does not look. One that is cut or
// too short is the end.
int ArchiveParseTable(const uint8_t* table, size_t n, void (*each)(void* ctx, const SArchiveEntry& e), void* ctx);

// FNV-1a over the name with ASCII letters made small (the engine makes names small with _strlwr).
uint64_t ArchiveNameKey(const char* s, size_t n);

// The table of one archive, read once: its hash and its entries, sorted by name key for the lookups of the ledger.
class CArchiveTable
{
public:
	struct SItem { uint64_t key; uint32_t ptr, size_real, size_compressed; };

	CArchiveTable() : m_items(nullptr), m_count(0), m_table_size(0), m_hash(), m_ok(false) {}
	~CArchiveTable() { Clear(); }
	CArchiveTable(const CArchiveTable&) = delete;
	CArchiveTable& operator=(const CArchiveTable&) = delete;

	// False: no table, a table that does not decode or parse, or no memory. The hash is set whenever the chunk was
	// read, also when its content is bad.
	bool Read(IArchiveSource& in);
	void Clear();

	bool Ok() const { return m_ok; }
	bool HashKnown() const { return m_table_size != 0; }
	const SSha256& TableHash() const { return m_hash; }
	uint32_t Count() const { return m_count; }
	const SItem& Item(uint32_t i) const { return m_items[i]; }
	// The entry of a name relative to the archive's folder, or null.
	const SItem* Find(uint64_t key) const;

private:
	SItem* m_items;
	uint32_t m_count;
	uint32_t m_table_size;
	SSha256 m_hash;
	bool m_ok;
};

}	// namespace srmd
