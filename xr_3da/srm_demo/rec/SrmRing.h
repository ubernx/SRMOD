#pragma once

// The way from the threads of the game to the writer thread (design
// D.3, F.3): the ring for facts and the blob path for the bytes of files. Both copy under a lock that is held for the
// copy only, never allocate and never wait for room: what does not fit is refused and counted.
//
// The memory exists from WriterStart to WriterStop. Outside of that every call gives false and counts nothing.

#include <stddef.h>
#include <stdint.h>

namespace srmd {

// ---------------------------------------------------------------------------------------------
// Producers: any thread
// ---------------------------------------------------------------------------------------------

// False: no room; the record is counted as dropped, and the demo says at this place that records are missing.
bool RingPush(uint16_t type, uint64_t qpc, const void* a, uint32_t na, const void* b = 0, uint32_t nb = 0);
// QueryPerformanceCounter. A hook reads it once and passes it to all its pushes.
uint64_t RingStamp();
// Since WriterStart.
uint32_t RingDropped();

enum { kBlobPiece = 256 << 10 };
// Blob path. A file is sent in pieces of at most 256 KiB; 'last' ends it. The fact that tells the encoder about
// open_ref has to be in the ring before the first piece.
// False: no room; the caller stops sending this file and its hash gets the status "re-read". The writer counts the
// refusal in a NOTE by itself.
bool BlobPush(uint32_t open_ref, const void* bytes, uint32_t n, bool last);

// First ring type of each owner's range of 256 types:
enum
{
	RT_CONTROL = 0x0000, RT_EVIDENCE = 0x0100, RT_LEDGER = 0x0200, RT_UI2D = 0x0300, RT_SOUND = 0x0400,
	RT_WORLD = 0x0500, RT_FX = 0x0600, RT_SEALED = 0x0700, RT_SEALED_RAW = 0x0800, RT_SEALED_STATE = 0x0900
};

// ---------------------------------------------------------------------------------------------
// Writer side: SrmWriter.cpp only
// ---------------------------------------------------------------------------------------------

enum
{
	kRingBuffer = 8 << 20,			// two of them
	kRingControlRoom = 256 << 10,	// of each buffer, only for the types of RT_CONTROL: an END must never be lost
	kRingWake = 1 << 20,			// the writer is woken when a buffer passes this
	kBlobBuffer = 16 << 20,
	kBlobWake = 4 << 20,
	RT_DROPPED = RT_CONTROL + 0xFF	// made by the ring itself: u32 count of records that were refused at this place
};

// Around every lock that the writer takes and a thread of the game may wait for: the writer runs below normal, and when
// all processors are busy it could lose its own in the middle and keep the game waiting. Gives the old priority.
int WriterHurry();
void WriterCalm(int old_priority);

// The payload follows, and the next record starts at the next multiple of 8.
struct SRingRecord { uint16_t type, thread; uint32_t len; uint64_t qpc; };

struct SRingBatch { const uint8_t* p; size_t n; };

// The memory is touched here, so that no push ever meets a page fault. wake_event: a HANDLE.
bool RingOpen(void* wake_event);
void RingClose();
// Gives the records since the last call. They stay valid until the next call.
void RingSwap(SRingBatch& out);
// Takes the next record off the batch.
bool RingNext(SRingBatch& batch, SRingRecord& record, const uint8_t*& payload);

// Positions in the blob path only rise.
uint64_t BlobHead();
// The oldest piece, if it lies before 'limit'. Valid until BlobPop.
bool BlobFront(uint64_t limit, uint32_t& open_ref, const uint8_t*& bytes, uint32_t& n, bool& last);
void BlobPop();
// For the fatal path: false when a lock of this file stays taken, because a thread died while it held it.
bool RingUsable(uint32_t timeout_ms);
// Refused pieces since RingOpen. A caller stops after the first one, so this counts files.
uint32_t BlobRefused();

// Standalone tests only: another clock instead of QueryPerformanceCounter, null for the real one.
void RingTestClock(uint64_t (*now)());

}	// namespace srmd
