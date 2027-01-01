#pragma once

// The sealed stream of a demo, block type 0x33: its records, and the numbers of the items inside a bundle. What the items
// hold is described in the maintainers' documents. Pure: standard library only, no allocation, nothing throws.
//
// A bundle is u32 raw length, raw deflate of the items, zeros up to the size of the beat; it is encrypted in pieces.
// An item is u16 type (bit 15: the next item of this type continues it), u16 version, u64 t_us, u32 length, bytes.
//
// OPEN is the first record of the stream and stands there once; when its status is not 0, no other record follows. TWIN
// stands in front of the first piece of its bundle. The numbers of the bundles rise by 1; a number that is left out is one
// whose bundle the recorder could not write, and the SEAL of that group counts it as dropped. A flush (a snapshot, the end) is
// shorter than SealedFlushBundles says when its group has no more room, so the TWIN of its last bundle names the number.

#include <stddef.h>
#include <stdint.h>

namespace srmd {

enum ESealedRec { SEALED_OPEN = 1, SEALED_TWIN = 2, SEALED_PART = 3 };

enum ESealedItem
{
	SI_CONDITIONS = 1, SI_PURE = 2, SI_CONSOLE = 3, SI_MOUNT = 4, SI_TABLE = 5, SI_EXTENTS = 6, SI_ARCHIVE = 7,
	SI_CONFIG = 8, SI_PARAMS = 9, SI_CODE = 10, SI_LOOSE = 11, SI_END = 12, SI_WITNESS = 13, SI_PROBE = 14,
	SI_SCAN = 15,				// how far the file scan has come
	SI_CODEFULL = 16, SI_LOOSETEXT = 17,
	SI_SCRIPTFILE = 18,			// a file that a script of the game ran past the file system of the engine
	SI_MORE = 0x8000			// or-ed to the type: this item goes on in the next one of the same type
};

enum
{
	kSealedVersion = 1,
	kSealedBeatUs = 5000000,			// one bundle per beat, written behind the first SEAL after its time
	kSealedFull = 256 << 10,			// the largest plaintext of a bundle
	kSealedSmall = 4 << 10,				// the smallest one, and that of the bundle with END
	kSealedSchedule = 3 << 20,			// plaintext of the beats 1 to 54 together, and of a take that ends before them
	kSealedPiece = 64 << 10,			// ciphertext of one PART
	kSealedMaxItems = 512 << 10,		// raw items of one bundle, written
	// what a reader accepts
	kSealedMaxStored = 1 << 20,
	kSealedMaxRaw = 4 << 20,
	kSealedMaxTake = 256 << 20,
	kSealedItemHead = 16
};

// The plaintext of the bundle of beat k, the one that is due at k x 5 s, k from 1: it follows from the number alone.
uint32_t SealedBeatSize(uint64_t k);
// A snapshot and the end behind beat k (0: before the first) write so many bundles of kSealedFull, whatever waits, and then
// the one with END: what the schedule still owes, at least one.
uint32_t SealedFlushBundles(uint64_t k);

// ---------------------------------------------------------------------------------------------
// Records. As in SrmRecords.h: Encode gives the length, or 0 when the body does not fit or a value is outside its range;
// Decode gives false for a body that is too short or has a value outside its range, 'out' is all zero then; bytes behind
// the last field of OPEN and TWIN are ignored. Pointers point into the input.
// ---------------------------------------------------------------------------------------------

struct SSealedOpen
{
	uint8_t version;			// not 0
	uint8_t status;				// ESealStep
	uint8_t key_id[8];
	uint8_t ephemeral[64];		// all zero when status is not 0
};
struct SSealedTwin
{
	uint32_t bundle;
	uint8_t a[32], b[32];
	uint32_t flush = 0;			// in the last bundle of a flush: its bundles, this one included. Else 0, and not in the body
};
enum { SPF_LAST = 1 };			// the last piece of its bundle
struct SSealedPart
{
	uint32_t bundle, piece;
	uint8_t flags;
	uint8_t tag[16];
	uint32_t n;					// 1 to kSealedPiece
	const uint8_t* bytes;
};
enum { kSealedOpenSize = 74, kSealedTwinMax = 74, kSealedPartMax = 27 + kSealedPiece };

size_t Encode(const SSealedOpen& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SSealedOpen& out);
size_t Encode(const SSealedTwin& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SSealedTwin& out);
size_t Encode(const SSealedPart& v, uint8_t* out, size_t cap);
bool Decode(const uint8_t* in, size_t n, SSealedPart& out);

// What the cipher takes beside the key and the bytes of a PART.
enum { kSealedAadSize = 12 + 16 + 4 + 4 + 1 };
void SealedAad(const uint8_t take_id[16], uint32_t bundle, uint32_t piece, uint8_t flags, uint8_t out[kSealedAadSize]);
void SealedNonce(uint32_t piece, uint8_t out[12]);

// ---------------------------------------------------------------------------------------------
// Items
// ---------------------------------------------------------------------------------------------

struct SSealedItem
{
	uint16_t type;				// without SI_MORE
	uint16_t version;
	bool more;					// SI_MORE
	uint64_t t_us;
	uint32_t n;
	const uint8_t* bytes;
};
void EncodeItemHead(const SSealedItem& v, uint8_t out[kSealedItemHead]);

// Walks over the inflated items of one bundle. Unknown types come out as well.
class CSealedItems
{
public:
	CSealedItems(const uint8_t* p, size_t n) : m_p(p), m_left(n), m_bad(false) {}
	bool Next(SSealedItem& out);	// false: the end, or an item that is longer than the rest (Bad)
	bool Bad() const { return m_bad; }

private:
	const uint8_t* m_p;
	size_t m_left;
	bool m_bad;
};

}	// namespace srmd
