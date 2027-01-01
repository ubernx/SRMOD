#pragma once

// The INDEX payload of a .srdm file (design E.8): a builder that the
// writer and a scanning reader feed with the same blocks and records, and a checked view of a finished payload.
//
// Pure: standard library types only, nothing throws. Every object belongs to one thread.

#include "SrmRecords.h"

namespace srmd {

enum EIndexGroupFlag : uint16_t { IGF_KEY = 1, IGF_GAP = 2, IGF_LOADING = 4, IGF_UNSEALED = 8 };
enum EIndexStream : uint16_t
{
	IGS_DICT = 1 << 0, IGS_LEDGER = 1 << 1, IGS_EVT = 1 << 2, IGS_INPUT = 1 << 3, IGS_FRAME = 1 << 4, IGS_ACTOR = 1 << 5,
	IGS_CAM = 1 << 6, IGS_WORLD = 1 << 7, IGS_ENV = 1 << 8, IGS_FX = 1 << 9, IGS_UI2D = 1 << 10, IGS_SND = 1 << 11
};
enum ESegmentKind : uint8_t { SEG_MENU = 0, SEG_LOADING = 1, SEG_LEVEL = 2, SEG_SEQUENCE = 3, SEG_GAP = 4 };
enum EMarkKind : uint8_t
{
	MARK_RUN_START = 1,		// arg: start reason
	MARK_SPLIT = 2,			// arg: index; text: name
	MARK_FINISH = 3,
	MARK_TIMER_RESET = 4,
	MARK_LEVEL_CHANGE = 5,	// text: level
	MARK_QUICK_LOAD = 6,	// text: save
	MARK_SAVE_WRITTEN = 7,	// text: save
	MARK_DEATH = 8,
	MARK_PAUSE = 9,
	MARK_DROPPED = 10,		// arg: count
	MARK_IGT_SETBACK = 11,
	MARK_SLEEP_GAP = 12,	// arg: seconds
	MARK_FEATURE = 13,		// arg: bit
	MARK_TELEPORT = 14,
	MARK_VIDMODE = 15,
	MARK_SAVE_LOADED = 16	// text: save
};
enum EMarkFlag : uint8_t { MKF_UNSEALED = 1 };

struct SIndexGroup { uint64_t t_us, offset; uint32_t epoch, seq; uint16_t flags, streams; uint32_t blocks; };
struct SIndexSegment { uint8_t kind; uint32_t epoch; uint64_t t0_us, t1_us; uint32_t level, save; };
struct SIndexMark { uint64_t t_us; uint8_t kind, flags; uint32_t arg, arg2, text; };
struct SIndexSummary { uint64_t length_us, run_rta_us, features; uint32_t run_state, first_level, key_groups, dropped; };

// Fed in file order: Block for every block, and right after it Record for every record of it when it is a FRAME or
// an EVT block. The same input gives the same payload. HEAD, INDEX and END blocks change nothing, so a reader may
// pass a whole file.
//
// The lists stop growing at fixed sizes, so a payload never gets larger than 16 MiB and a hostile file cannot take
// memory without end: 262 144 groups (three days) and dictionary blocks, 65 536 segments and marks.
class CIndexBuilder
{
public:
	CIndexBuilder();
	~CIndexBuilder();
	CIndexBuilder(const CIndexBuilder&) = delete;
	CIndexBuilder& operator=(const CIndexBuilder&) = delete;

	void Reset();
	// QPC ticks per second (HEAD tag 6), after Reset. The timer records hold ticks, the summary holds
	// microseconds: without this call run_rta_us is 0.
	void Frequency(uint64_t qpc_frequency);
	void Block(uint8_t type, uint8_t flags, uint32_t seq, uint32_t epoch, uint64_t t_us, uint64_t offset);
	// 'sealed' is false for a record of the unsealed tail (E.11). A record that Decode refuses is ignored.
	void Record(uint8_t block_type, uint64_t t_us, uint8_t rec_type, const uint8_t* body, size_t n, bool sealed);
	// A 'cap' that is always enough for Finish at this moment.
	size_t Bound() const;
	// The payload; 0: does not fit, or there was no memory for a list. The builder can go on afterwards.
	size_t Finish(uint8_t* out, size_t cap) const;

private:
	struct SList { uint8_t* p; uint32_t count, cap; };

	// An EVT record that the segments depend on, or a FRAME with a ready level.
	struct SFact { uint64_t t, us; uint32_t a, b; uint8_t op, flags; };

	struct SSegments
	{
		SIndexSegment now;		// t1_us is not set
		bool open;
		uint8_t before;			// the kind a sequence returns to
		uint32_t epoch, level, save;
		bool loading;			// a loading segment touched the open group
	};
	struct SOut;

	void Evt(uint64_t t_us, uint8_t rec_type, const uint8_t* body, size_t n, bool sealed);
	void Timer(uint64_t t_us, const STimerFacts& tf, uint8_t kind);
	uint64_t RunUs() const;
	void Mark(uint64_t t_us, uint8_t kind, bool sealed, uint32_t arg, uint32_t text);
	void Fact(uint64_t t_us, uint8_t op, uint32_t a, uint32_t b = 0, uint8_t flags = 0, uint64_t us = 0);
	void Drain(uint64_t t_us);
	void CloseGroup(bool sealed);
	void Append(SList& list, const void* item, size_t size, uint32_t limit);
	static void Step(SSegments& s, const SFact& f, uint32_t group_epoch, SOut& out);
	static void Open(SSegments& s, uint8_t kind, uint64_t t_us, SOut& out);
	void Simulate(SSegments& s, SOut& out) const;

	SList m_groups, m_segments, m_dicts, m_marks, m_facts;
	uint32_t m_facts_done;		// facts before this one are in m_seg already
	bool m_failed;
	uint64_t m_frequency;
	uint64_t m_last_t;
	bool m_group_open;
	SIndexGroup m_group;
	SSegments m_seg;
	bool m_have_state;
	SIndexSummary m_sum;		// without length_us and run_rta_us
	uint64_t m_rta_ticks;		// of the last timer record
	bool m_rta_runs;			// the run goes on behind that record
	int64_t m_rta_zero_us;		// then: the time in the take at which the run's RTA is 0
	uint64_t m_sealed_t;		// of the last sealed EVT or FRAME record
	uint32_t m_level;			// of the last LEVEL or STATE
	uint64_t m_features_marked;
};

// Bounds-checked view; the payload has to stay where it is. Whether an offset lies inside the file is the
// caller's check.
class CIndexView
{
public:
	CIndexView();

	// False: a section leaves the payload, stands there twice, is no multiple of its entry size, or file offsets do
	// not rise. Unknown sections are skipped.
	bool Open(const uint8_t* payload, size_t n);

	uint32_t Groups() const { return m_count[2]; }
	uint32_t Segments() const { return m_count[3]; }
	uint32_t Dicts() const { return m_count[4]; }
	uint32_t Marks() const { return m_count[5]; }
	// False: no such entry, a time that does not fit into int64_t, or a segment of unknown kind or negative length.
	bool Group(uint32_t i, SIndexGroup& out) const;
	bool Segment(uint32_t i, SIndexSegment& out) const;
	bool Mark(uint32_t i, SIndexMark& out) const;		// of any kind: skip the unknown ones
	bool Dict(uint32_t i, uint64_t& offset) const;
	bool Summary(SIndexSummary& out) const;

private:
	const uint8_t* m_p[6];		// by section id
	uint32_t m_count[6];
};

}	// namespace srmd
