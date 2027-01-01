// See SrmRing.h.

#include "SrmRing.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <string.h>

namespace srmd {

namespace {

class CLock
{
public:
	explicit CLock(SRWLOCK& lock) : m_lock(lock) { AcquireSRWLockExclusive(&m_lock); }
	~CLock() { ReleaseSRWLockExclusive(&m_lock); }
private:
	CLock(const CLock&);
	CLock& operator=(const CLock&);
	SRWLOCK& m_lock;
};

class CWriterLock
{
public:
	explicit CWriterLock(SRWLOCK& lock) : m_lock(lock), m_priority(WriterHurry()) { AcquireSRWLockExclusive(&m_lock); }
	~CWriterLock()
	{
		ReleaseSRWLockExclusive(&m_lock);
		WriterCalm(m_priority);
	}
private:
	CWriterLock(const CWriterLock&);
	CWriterLock& operator=(const CWriterLock&);
	SRWLOCK& m_lock;
	int m_priority;
};

const size_t kHeader = sizeof(SRingRecord);
const size_t kMarker = kHeader + 8;				// an RT_DROPPED record
static_assert(sizeof(SRingRecord) == 16, "a record header is a multiple of 8");

size_t Round(size_t n) { return (n + 7) & ~(size_t)7; }

struct SRing
{
	SRWLOCK lock;
	uint8_t* buffer[2];		// null: closed
	int front;
	size_t used;			// of the front buffer
	uint32_t pending;		// refused since the last record that fitted
	uint64_t pending_qpc;	// of the first of them
	uint32_t dropped;
	HANDLE wake;
};

struct SBlob
{
	SRWLOCK lock;
	uint8_t* buffer;
	uint64_t head, tail;	// positions, the place in the buffer is the position modulo its size
	uint32_t refused;
	HANDLE wake;
};

// Before the bytes of a piece.
struct SPiece { uint32_t open_ref, length; };
const uint32_t kLastPiece = 0x80000000u, kFiller = 0xFFFFFFFFu;

// Statically initialised, so a push before WriterStart and after WriterStop is harmless.
SRing g_ring = { SRWLOCK_INIT };
SBlob g_blob = { SRWLOCK_INIT };
uint64_t (*g_test_clock)() = nullptr;

void Append(uint16_t type, uint64_t qpc, const void* a, uint32_t na, const void* b, uint32_t nb)
{
	SRingRecord h;
	h.type = type;
	h.thread = (uint16_t)GetCurrentThreadId();
	h.len = na + nb;
	h.qpc = qpc;
	uint8_t* const p = g_ring.buffer[g_ring.front] + g_ring.used;
	memcpy(p, &h, kHeader);
	if (na)
		memcpy(p + kHeader, a, na);
	if (nb)
		memcpy(p + kHeader + na, b, nb);
	g_ring.used += kHeader + Round(na + nb);
}

void AppendMarker()
{
	const uint32_t n = g_ring.pending;
	g_ring.pending = 0;
	Append(RT_DROPPED, g_ring.pending_qpc, &n, sizeof(n), nullptr, 0);
}

}	// namespace

// ---------------------------------------------------------------------------------------------
// Ring
// ---------------------------------------------------------------------------------------------

uint64_t RingStamp()
{
	if (g_test_clock)
		return g_test_clock();
	LARGE_INTEGER t;
	QueryPerformanceCounter(&t);
	return (uint64_t)t.QuadPart;
}

void RingTestClock(uint64_t (*now)()) { g_test_clock = now; }

bool RingPush(uint16_t type, uint64_t qpc, const void* a, uint32_t na, const void* b, uint32_t nb)
{
	HANDLE wake = nullptr;
	{
		CLock hold(g_ring.lock);
		if (!g_ring.buffer[0])
			return false;
		// One marker always stays free for RingSwap.
		size_t room = kRingBuffer - kMarker - g_ring.used;
		if (type >= RT_CONTROL + 0x100)
			room = room > kRingControlRoom ? room - kRingControlRoom : 0;
		const size_t marker = g_ring.pending ? kMarker : 0;
		// The two lengths first one by one: their sum may not fit into 32 bits.
		if (na > kRingBuffer || nb > kRingBuffer || marker + kHeader + Round((size_t)na + nb) > room) {
			if (!g_ring.pending)
				g_ring.pending_qpc = qpc;
			++g_ring.pending;
			++g_ring.dropped;
			return false;
		}
		const size_t before = g_ring.used;
		if (marker)
			AppendMarker();
		Append(type, qpc, a, na, b, nb);
		if (before < kRingWake && g_ring.used >= kRingWake)
			wake = g_ring.wake;
	}
	// Outside of the lock, and once per swap at most.
	if (wake)
		SetEvent(wake);
	return true;
}

uint32_t RingDropped()
{
	CLock hold(g_ring.lock);
	return g_ring.dropped;
}

bool RingOpen(void* wake_event)
{
	uint8_t* p[3];
	const size_t size[3] = { kRingBuffer, kRingBuffer, kBlobBuffer };
	bool good = true;
	for (int i = 0; i < 3; ++i) {
		p[i] = (uint8_t*)VirtualAlloc(nullptr, size[i], MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
		good = good && p[i];
		for (size_t k = 0; p[i] && k < size[i]; k += 4096)
			*(volatile uint8_t*)(p[i] + k) = 0;
	}
	if (!good) {
		for (int i = 0; i < 3; ++i) {
			if (p[i])
				VirtualFree(p[i], 0, MEM_RELEASE);
		}
		return false;
	}
	{
		CLock hold(g_ring.lock);
		g_ring.buffer[0] = p[0];
		g_ring.buffer[1] = p[1];
		g_ring.front = 0;
		g_ring.used = 0;
		g_ring.pending = g_ring.dropped = 0;
		g_ring.wake = wake_event;
	}
	CLock hold(g_blob.lock);
	g_blob.buffer = p[2];
	g_blob.head = g_blob.tail = 0;
	g_blob.refused = 0;
	g_blob.wake = wake_event;
	return true;
}

void RingClose()
{
	uint8_t* p[3];
	{
		CLock hold(g_ring.lock);
		p[0] = g_ring.buffer[0];
		p[1] = g_ring.buffer[1];
		g_ring.buffer[0] = g_ring.buffer[1] = nullptr;
		g_ring.wake = nullptr;
	}
	{
		CLock hold(g_blob.lock);
		p[2] = g_blob.buffer;
		g_blob.buffer = nullptr;
		g_blob.wake = nullptr;
	}
	for (int i = 0; i < 3; ++i) {
		if (p[i])
			VirtualFree(p[i], 0, MEM_RELEASE);
	}
}

void RingSwap(SRingBatch& out)
{
	out.p = nullptr;
	out.n = 0;
	CWriterLock hold(g_ring.lock);
	if (!g_ring.buffer[0])
		return;
	if (g_ring.pending)
		AppendMarker();
	out.p = g_ring.buffer[g_ring.front];
	out.n = g_ring.used;
	g_ring.front ^= 1;
	g_ring.used = 0;
}

bool RingNext(SRingBatch& batch, SRingRecord& record, const uint8_t*& payload)
{
	if (batch.n < kHeader)
		return false;
	memcpy(&record, batch.p, kHeader);
	payload = batch.p + kHeader;
	const size_t n = kHeader + Round(record.len);
	batch.p += n;
	batch.n -= n;
	return true;
}

// ---------------------------------------------------------------------------------------------
// Blob path
// ---------------------------------------------------------------------------------------------

bool BlobPush(uint32_t open_ref, const void* bytes, uint32_t n, bool last)
{
	HANDLE wake = nullptr;
	{
		CLock hold(g_blob.lock);
		if (!g_blob.buffer)
			return false;
		const size_t need = sizeof(SPiece) + Round(n);
		const size_t place = (size_t)(g_blob.head % kBlobBuffer);
		// A piece lies in one part. What is left at the end of the buffer is filled when it is too small.
		const size_t filler = n <= kBlobPiece && kBlobBuffer - place < need ? kBlobBuffer - place : 0;
		const size_t used = (size_t)(g_blob.head - g_blob.tail);
		if (n > kBlobPiece || used + filler + need > kBlobBuffer) {
			++g_blob.refused;
			return false;
		}
		if (filler) {
			const SPiece skip = { 0, kFiller };
			memcpy(g_blob.buffer + place, &skip, sizeof(skip));
			g_blob.head += filler;
		}
		uint8_t* const p = g_blob.buffer + (size_t)(g_blob.head % kBlobBuffer);
		const SPiece piece = { open_ref, n | (last ? kLastPiece : 0) };
		memcpy(p, &piece, sizeof(piece));
		if (n)
			memcpy(p + sizeof(piece), bytes, n);
		g_blob.head += need;
		if (used < kBlobWake && used + filler + need >= kBlobWake)
			wake = g_blob.wake;
	}
	if (wake)
		SetEvent(wake);
	return true;
}

uint64_t BlobHead()
{
	CWriterLock hold(g_blob.lock);
	return g_blob.head;
}

bool BlobFront(uint64_t limit, uint32_t& open_ref, const uint8_t*& bytes, uint32_t& n, bool& last)
{
	CWriterLock hold(g_blob.lock);
	while (g_blob.buffer && g_blob.tail < g_blob.head && g_blob.tail < limit) {
		const size_t place = (size_t)(g_blob.tail % kBlobBuffer);
		SPiece piece;
		memcpy(&piece, g_blob.buffer + place, sizeof(piece));
		if (piece.length == kFiller) {
			g_blob.tail += kBlobBuffer - place;
			continue;
		}
		open_ref = piece.open_ref;
		bytes = g_blob.buffer + place + sizeof(piece);
		n = piece.length & ~kLastPiece;
		last = (piece.length & kLastPiece) != 0;
		return true;
	}
	return false;
}

void BlobPop()
{
	CWriterLock hold(g_blob.lock);
	if (!g_blob.buffer || g_blob.tail >= g_blob.head)
		return;
	SPiece piece;
	memcpy(&piece, g_blob.buffer + (size_t)(g_blob.tail % kBlobBuffer), sizeof(piece));
	g_blob.tail += sizeof(piece) + Round(piece.length & ~kLastPiece);
}

uint32_t BlobRefused()
{
	CWriterLock hold(g_blob.lock);
	return g_blob.refused;
}

int WriterHurry()
{
	const int old = GetThreadPriority(GetCurrentThread());
	if (old < THREAD_PRIORITY_NORMAL)
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
	return old;
}

void WriterCalm(int old_priority)
{
	if (old_priority < THREAD_PRIORITY_NORMAL)
		SetThreadPriority(GetCurrentThread(), old_priority);
}

bool RingUsable(uint32_t timeout_ms)
{
	SRWLOCK* const locks[2] = { &g_ring.lock, &g_blob.lock };
	for (int i = 0; i < 2; ++i) {
		while (!TryAcquireSRWLockExclusive(locks[i])) {
			if (!timeout_ms--)
				return false;
			Sleep(1);
		}
		ReleaseSRWLockExclusive(locks[i]);
	}
	return true;
}

}	// namespace srmd
