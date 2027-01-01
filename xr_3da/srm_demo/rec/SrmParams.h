#pragma once

// The values that the running game computes with, for the item PARAMS (format/SrmSealedItems.h): the main thread shows them in
// every frame, the writer thread takes once per beat what has come together. Pure: standard library only, no allocation,
// nothing throws.
//
// The main thread never waits and takes no lock. There are two places to write to. The writer turns the pointer to the
// other one and waits until the main thread has left the old one, which is a matter of a microsecond; after kMostWaitMs it gives
// up and takes that place with the next beat.
//
// A name "a.b" belongs to the value "a", which stands before it in the list. While "a" is 0 there is no "a.b": it is not
// looked at, and what the list says for it does not count.

#include "../format/SrmSealedItems.h"
#include "SrmRing.h"

#include <atomic>

namespace srmd {

class CParams
{
public:
	enum { kMostWaitMs = 20 };
	CParams();

	// Main thread, once per frame of a take. 'take': the stamp of its start. The list keeps its order and its length as long as the
	// process lives; the names are copied with the first call. values: float bits.
	void Names(const char* const* names, uint32_t count);
	void Frame(uint64_t take, uint64_t qpc, const uint32_t* values, const char* outfit, const char* belt);

	// Main thread, in front of an end or a snapshot: the body of the item since the last beat, so that a take that begins at once
	// does not take its place. 0: nothing came since then, or no room.
	size_t End(uint64_t take, uint64_t frequency, uint8_t* out, size_t cap);

	// Writer thread: the body of the item since the call before. Without a frame since then: the last values again, without a change. The
	// length; 0: no room.
	size_t Beat(uint64_t take, uint64_t frequency, uint8_t* out, size_t cap);

	// Writer thread, at an end or a snapshot of the take: the body of what a beat has put aside for it, when no beat of the take came since.
	// It is older than what End gave. 0: nothing, or no room.
	size_t Aside(uint64_t take, uint64_t frequency, uint8_t* out, size_t cap);

private:
	enum { kOutfit = 64, kBelt = 256 };
	struct SValue { uint32_t last, smallest, largest, changes; uint64_t first; bool seen; };
	struct SGear { uint64_t qpc; char outfit_or_belt[kBelt]; };
	struct SPlace
	{
		bool used;
		bool told;				// an end or a snapshot has had it; it holds the last values, without a change
		uint64_t take;
		SValue value[kSealedMaxParams];
		SGear gear[2];
	};
	void Add(const SPlace& p, SPlace& to) const;
	void Told(SPlace& p) const;
	size_t Write(const SPlace& p, uint32_t count, uint64_t take, uint64_t frequency, uint8_t* out, size_t cap) const;

	char m_name[kSealedMaxParams][kSealedParamName + 1];
	uint16_t m_owner[kSealedMaxParams];		// of value i + 1, 0: none
	uint32_t m_count;

	SPlace m_place[2];
	std::atomic<uint32_t> m_to;				// the place of the main thread
	std::atomic<bool> m_inside;				// the main thread is at work there

	// Main thread.
	uint64_t m_take;
	uint32_t m_before[kSealedMaxParams];
	bool m_known[kSealedMaxParams];
	SGear m_gear[2];

	// Writer thread.
	bool m_late;							// the place that is not the main thread's was not free the last time
	SPlace m_out;
	SPlace m_next;							// what came for a later take than the one that a beat was asked for
};

}	// namespace srmd
