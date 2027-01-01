#pragma once

// The way of an item of the sealed stream (format/SrmSealed.h) from the main thread to its encoder: facts of the ring. Main
// thread only, because the pieces of one item must follow each other. Code on the writer thread calls CSealedEncoder::Item.

#include "SrmRing.h"

namespace srmd {

enum
{
	RT_SEALED_ITEM = RT_SEALED + 1,		// SFactSealed, then the bytes
	kSealedPushPiece = 64 << 10,		// bytes of one fact
	SFS_MORE = 0x8000,					// in SFactSealed::item: the next fact goes on with this item
	SFS_GOES_ON = 0x4000				// this fact goes on with the item of the one before
};
struct SFactSealed { uint16_t item, version; uint32_t length; };	// length: of the whole item, in every fact

// False: the ring had no room. The item is not in the stream then, not even in part; it may be pushed again later.
// The longest one that an empty ring takes has a little less than kRingBuffer - kRingControlRoom, 7.75 MiB. True does not
// say that the encoder keeps it: all that waits there has 8 MiB together. An item that finds no room is left out, and END
// counts it.
inline bool SealedPush(uint16_t item, uint16_t version, uint64_t qpc, const void* bytes, size_t n)
{
	const uint8_t* p = static_cast<const uint8_t*>(bytes);
	SFactSealed f = { item, version, uint32_t(n) };
	for (;;)
	{
		const uint32_t part = n < kSealedPushPiece ? uint32_t(n) : uint32_t(kSealedPushPiece);
		n -= part;
		f.item = uint16_t((f.item & ~SFS_MORE) | (n ? SFS_MORE : 0));
		if (!RingPush(RT_SEALED_ITEM, qpc, &f, sizeof(f), p, part)) return false;
		if (!n) return true;
		p += part;
		f.item |= SFS_GOES_ON;
	}
}

}	// namespace srmd
