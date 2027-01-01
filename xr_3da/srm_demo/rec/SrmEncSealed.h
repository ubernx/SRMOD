#pragma once

// The encoder of the sealed stream, block type 0x33 (format/SrmSealed.h, crypto/SrmSeal.h). It knows nothing of what the
// items hold. Its owner is the writer thread; every function is called there, unless it says otherwise.
//
// One bundle per 5 s of the time of the take. It is made behind the first seal after its time, so up to a second late, or in
// front of a snapshot or the end when they come first. A beat that the writer missed (a sleeping PC) is not made up for.
// Beside that only a snapshot and the end write. Number and size of the bundles follow from the time alone (SealedBeatSize,
// SealedFlushBundles), whatever waits.

#include "SrmWriter.h"
#include "../crypto/SrmSeal.h"
#include "../format/SrmSealed.h"

namespace srmd {

class CSealedEncoder;

// A bundle takes what waits in this order, and inside a class in the order of arrival.
enum ESealedClass
{
	SC_BY_TYPE = -1,		// what the type says
	SC_BEAT = 0,			// PARAMS, CODE, SCAN, WITNESS, PROBE: every beat has them
	SC_SHORT = 1,			// CONDITIONS, PURE, CONSOLE, ARCHIVE, CODEFULL, MOUNT, and every type that is not named here
	SC_LARGE = 2,			// EXTENTS, TABLE, LOOSE
	SC_TEXT = 3,			// LOOSETEXT
	SC_CONFIG = 4,			// CONFIG
	SC_NAMES = 5,			// this one and those below: only when the producer says so. Of what there may be very much
	SC_LATE = 6,			// what is more than usual of EXTENTS
	SC_LAST = 7				// large things that nobody may have to wait for
};

enum ESealedAsk
{
	SA_TAKE_START = 0,		// a new take: the items may wait for its first beat
	SA_BEAT = 1,
	SA_SNAPSHOT = 2,		// the flush in front of a snapshot, and the take goes on
	SA_TAKE_END = 3
};

// Who has something for every beat. Asked right before the bundle is made; the answer is any number of calls of
// CSealedEncoder::Item.
struct ISealedBeat
{
	virtual void Beat(ESealedAsk why, uint64_t t_us, CSealedEncoder& out) = 0;
protected:
	~ISealedBeat() {}
};

class CSealedEncoder : public ISrmStreamEncoder
{
public:
	// Null: the key of this build. Another one is for tests.
	explicit CSealedEncoder(const SPublicKey* seal_key = nullptr);
	~CSealedEncoder();
	CSealedEncoder(const CSealedEncoder&) = delete;
	CSealedEncoder& operator=(const CSealedEncoder&) = delete;

	// Before the first take, any thread (a static object of the source's own file). At most kSources, asked in this order.
	enum { kSources = 8 };
	bool AddBeat(ISealedBeat* source);

	// Copies the bytes. Items wait in the classes above. False: no take, or no room in the 8 MiB for waiting items (counted, END tells
	// it). Every class but the last has a part of them that no other one can take, and what is left is for whoever comes first (kRoom). One CONFIG
	// has at most 4 MiB, and the names leave the class so much. A CONFIG of 2.5 MiB finds room whatever waits in the other classes; a second
	// one, while the first still waits, only when they leave it.
	//
	// Items of one type may wait in two classes when 'cls' says so. Then an item of the later class can be overtaken by one of the earlier
	// class, but never while it is cut: its rest comes first, so the pieces of an item always follow each other. Several late
	// classes may hold a cut item at the same time, each of another type. What comes in the earlier class waits for the rest of the cut one,
	// so a type of which something very large waits in a late class should not come in an earlier one any more.
	bool Item(uint16_t type, uint16_t version, uint64_t t_us, const void* bytes, size_t n, ESealedClass cls = SC_BY_TYPE);
	// Whether Item would take it now. For who can offer it again: a no is not counted.
	bool Room(uint16_t type, size_t n, ESealedClass cls = SC_BY_TYPE) const;
	// One item that comes in pieces and whose length is not known before. Nothing of it is written before PiecesEnd; Piece
	// gives false as Item does, and then the pieces so far are gone. Two such items at a time are not possible.
	bool Piece(uint16_t type, uint16_t version, uint64_t t_us, const void* bytes, size_t n);
	void PiecesEnd();
	void PiecesDrop();

	void TakeStart(CGroupOut& out) override;
	void Fact(uint16_t ring_type, uint64_t t_us, const void* p, uint32_t n, CGroupOut& out) override;
	void Blob(uint32_t, const void*, uint32_t, bool, CGroupOut&) override {}
	void Key(uint64_t, CGroupOut&) override {}
	void Epoch(uint32_t, CGroupOut&) override {}
	void Idle(uint64_t t_us, CGroupOut& out) override;
	void AfterSeal(uint64_t t_us, CGroupOut& out) override;
	void Snapshot(CGroupOut& out) override { Flush(SA_SNAPSHOT, out); }
	void TakeEnd(CGroupOut& out) override;
	// Standalone tests only: a flush fills its bundles however long that takes.
	void NoHurry() { m_no_hurry = true; }
	void Wipe() override;
	void WipeNow() override;

	// Writer thread: the first bytes of HMAC(K_mark, "probe" | n). False: no take.
	bool ProbeValue(uint32_t n, uint64_t& value) const;

	size_t Waiting() const { return m_bytes; }		// memory of the items that wait
	uint32_t Count() const;							// writer thread: how many they are, also the one that is not whole yet

private:
	struct SNode;
	struct SList { SNode *first, *last; };
	enum { kClasses = 8 };
	static const size_t kRoom[kClasses];

	size_t Collected() const;		// memory of the pieces so far
	bool Fits(int cls, size_t n) const;
	SNode* Make(uint16_t type, uint16_t version, uint64_t t_us, size_t room, ESealedClass cls = SC_BY_TYPE);
	void Free(SNode* node);
	static ESealedClass ClassOf(uint16_t type);
	static void Append(SList& list, SNode* node);
	void FreeList(SList& list);
	void Queue(SNode* node);
	SNode* Begun(int cls, uint16_t type) const;
	void DropJoin(bool count);
	void Clear();
	void Ask(ESealedAsk why, uint64_t t_us);
	size_t Walk(size_t limit, bool take);
	bool Lay(size_t raw, size_t plain);
	bool Pack(size_t plain, size_t& limit);
	bool Bundle(size_t plain, uint64_t t_us, CGroupOut& out);
	bool Write(size_t plain, uint64_t t_us, CGroupOut& out, uint32_t flush = 0);
	void Beat(uint64_t t_us, CGroupOut& out);
	void Flush(ESealedAsk why, CGroupOut& out);
	void Tint(uint64_t t_us, const CGroupOut& out);

	const SPublicKey m_seal_key;
	ISealedBeat* m_source[kSources];
	int m_sources;

	volatile bool m_on;			// a take is open and its stream has begun; WipeNow clears it from any thread
	STakeKeys m_keys;
	SSha256 m_state;
	uint32_t m_bundle;			// number of the next one
	uint64_t m_beat;			// k of the last beat whose time has come, 0: none
	uint32_t m_tint_slot;		// of the bits that the main thread has, 0xFFFFFFFF: none

	SList m_waiting[kClasses];
	size_t m_used[kClasses];	// memory of the items of each class, also of those that are not whole yet
	SList m_pieces;				// of the item that Piece collects
	SNode* m_join;				// the item whose pieces are coming through the ring
	size_t m_bytes;
	uint32_t m_left_out;
	bool m_no_hurry;
	void* m_heap;				// of the items that wait

	uint8_t* m_memory;			// one piece for the four below
	uint8_t *m_raw, *m_plain, *m_spare, *m_cipher;
	CDeflater m_deflate;
	size_t m_deflated;			// bytes of the last text that fitted
};

// The one of the exe. It is never destroyed: the writer may still run while the process ends.
CSealedEncoder& SealedEncoder();

// For SRMDemoTintWord. Any thread, no hashing: the 32 bits of the stretch of 4 s that 'qpc' lies in, when the writer has
// made them for that take.
bool SealedTintWord(const uint8_t take_id[16], uint64_t qpc, uint32_t& slot, uint32_t& bits);

}	// namespace srmd
