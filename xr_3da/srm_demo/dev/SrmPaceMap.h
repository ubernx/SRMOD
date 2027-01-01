#pragma once

// The pace map W of a demo (design "W: the pace map", and its
// rulings R2 to R4): file time (QPC microseconds since the take began, spec E.1) to paced time, in which the in-game
// stretches of a lockstep take last as long as the game time they advanced, and everything else (loads, precache,
// menus, pauses, the timer branch, lost or hostile frames) keeps its real length. The file, the recorder and the
// verifier stay in file time; the reader shows paced time.
//
// For two consecutive F records a, b (in file order, decoded against a valid base) the pair is paced when all hold:
// both have LEVEL_READY and DRIVEN_BRANCH, neither has PAUSED, MENU or PRECACHE, one epoch, no LOADSTEP and no break
// (lost records, a sleep gap) between them, b.t > a.t, b.time_delta > 0, dTG = b.dwTimeGlobal - a.dwTimeGlobal equals
// (b.frame - a.frame) * b.time_delta and 0 < dTG <= 250 ms. Then the frame of b lasts dTG * 1000 us; otherwise it
// lasts its real time.
//
// The knot of a frame is where its picture was taken: the camera sample between its F record and the next one (the F
// record is stamped before the frame's update, the picture after the lockstep pacer). A frame without a picture uses
// its F time, except inside a paced run, where its step joins the knot of the next frame with a picture (at most four
// frames: a stretch without camera samples gets a knot at the F record of every fifth frame). Before the first and
// after the last knot the slope is 1; the first knot maps to itself. Knot times rise strictly.
//
// Map rounds down. Unmap(p) is the largest file time x with Map(x) <= p, so that p lies in [W(a), W(b)) exactly when
// Unmap(p) lies in [a, b), and Unmap(Map(x)) >= x.
//
// Storage: two int64 per knot. Consecutive real pieces are one piece (a pure offset); paced pieces are never merged.
// No double anywhere (the game runs the x87 unit at 24 bits): products are 64-bit with a 128-bit path for hostile
// values. Times at or above 2^63 (UINT64_MAX is "none" throughout the reader) and negative signed times (INT64_MIN, a
// negative play_us) pass through unchanged.
//
// Pure: standard library only, nothing throws. An object belongs to one thread at a time.

#include <stdint.h>

namespace srmd {

const uint32_t kPaceMaxStepMs = 250;		// a larger dwTimeGlobal step stays real
const uint32_t kPacedTimeFeatureBit = 1;		// SRMD_FEATURE_LOCKSTEP (SRMDemoFacts.h): only such takes get a W
const uint64_t kPaceNoPicture = UINT64_MAX;
const uint64_t kPaceMaxMemory = uint64_t(32) << 20;

// What the knots of W may take of the reader's memory that is left: 32 MiB at most, and half of it, so that the reads
// after the building (blocks, intervals, caches, the 2D list) never fail because of W. More knots: W is the identity.
inline uint64_t PaceBudget(uint64_t left) { return left / 2 < kPaceMaxMemory ? left / 2 : kPaceMaxMemory; }

// One F record. picture_us: the time of the frame's camera sample, kPaceNoPicture for none.
struct SPaceFrame
{
	uint64_t t_us, picture_us;
	uint32_t flags;				// EFrameFlag
	uint32_t time_global;		// dwTimeGlobal, ms
	uint32_t time_delta;		// dwTimeDelta, ms
	uint32_t frame;				// dwFrame
	uint32_t epoch;				// of its block
};

class CPaceMap
{
public:
	CPaceMap();
	~CPaceMap();

	// Forgets everything and frees the knots: W is the identity.
	void Identity();

	// Building: Begin, then the facts in file order, then End. max_bytes: what the knots may hold; a Frame that would
	// pass it returns false, and End then leaves the identity. So does a knot at or past 2^62 us (file or paced time;
	// only a hostile take has one), and an F record at or past it.
	void Begin(uint64_t max_bytes);
	bool Frame(const SPaceFrame& f);
	// A FRAME LOADSTEP record between two F records: the frame after it is real.
	void LoadStep();
	// The next F does not follow the last one (lost base, damaged or unreadable block, sleep gap): its frame is real.
	void Break();
	// Ends the building. Without a paced piece W is the identity and holds nothing. False: the building failed (memory,
	// a time past the limit), W is the identity.
	bool End();

	bool IsIdentity() const { return m_n == 0; }
	uint32_t Knots() const { return m_n; }
	uint64_t Memory() const { return uint64_t(m_cap) * sizeof(SKnot); }	// bytes held

	uint64_t Map(uint64_t file_us) const;
	int64_t MapSigned(int64_t file_us) const;
	uint64_t Unmap(uint64_t paced_us) const;
	// The first file time whose paced time is at or after paced_us: the file border of a half-open paced range.
	uint64_t UnmapCeil(uint64_t paced_us) const;
	// What W takes out of [a, b]: (b - a) - (W(b) - W(a)); negative where W stretches.
	int64_t RemovedUs(uint64_t a_us, uint64_t b_us) const;

private:
	CPaceMap(const CPaceMap&);
	CPaceMap& operator=(const CPaceMap&);
	struct SKnot { int64_t t, w; };

	bool Push(int64_t t, int64_t w);
	bool Real(int64_t t);
	bool Settle();
	uint64_t FirstAtLeast(int64_t q) const;

	SKnot* m_k;
	uint32_t m_n, m_cap;
	uint64_t m_limit;
	bool m_failed;
	// Building: the F before, whether the piece behind the last knot was real (then the next real piece moves it), and
	// the step of paced frames without a picture that waits for the next knot.
	bool m_have_prev, m_prev_ok, m_last_real, m_loadstep, m_paced_any;
	SPaceFrame m_prev;
	int64_t m_carry;
	int64_t m_carry_at;			// the F time of the last frame whose step is carried
	uint32_t m_carried;			// how many frames are carried
};

}	// namespace srmd
