#pragma once

// The state of the overlays (timer, speedometer, position) of a demo at any time, from its records
// (design 6.7 with D2 to D5, D9, D10, D14, D18, D19 and D25).
// Build reads the whole take once (worker thread): the timer events and clock points, the changes of a fixed list of
// console variables, a checkpoint per group, the split table from the recorded panels and the font of the take. At
// replays at most the groups since the last checkpoint. Times are file time (the reader front maps demo time).
//
// The take is hostile input: every count has a limit, at which the rest is left out, and nothing is more than
// kOverlayMemory bytes. Records later than the source's CutUs() are not used.
//
// Pure: standard library only, nothing throws. An object belongs to one thread at a time.

#include "../format/SrmRecords.h"
#include "../overlay/SrmOverlayState.h"
#include "SrmReaderInterval.h"

namespace srmd {

// The part of the reader's 256 MiB that an overlay track takes (SrmReaderCore.h, kReaderMemory).
enum { kOverlayMemory = 16u << 20 };

// What the track needs of HEAD (CReaderCore::OverlayHead).
struct SOverlayHead
{
	uint64_t qpc0;				// the QPC of file time 0 (tag 6)
	uint64_t frequency;			// 0: the take has no usable clock, so there are no timer values
	STimerFacts timer;			// tag 13
	bool has_timer;
	uint16_t width, height;		// the recorded picture (tag 11); 0: not known
};

// The dictionary of the take; CReaderCore has this function.
class IOverlayNames
{
public:
	// NULL for an unknown id and for a name that its kind does not allow; kind may be NULL.
	virtual const char* DictString(uint32_t id, uint32_t* kind) const = 0;

protected:
	~IOverlayNames() {}
};

// The 2D lists of a take one after the other, as CReaderCore::List2D builds them.
class CListWalker
{
public:
	explicit CListWalker(IIntervalSource& src);
	~CListWalker();
	// Goes to the key group at or before t_us; the next list is the first one from there.
	void SeekKey(uint64_t t_us);
	// The next complete list, valid until the next call. False at the end of the take.
	bool Next(uint64_t& t_us, S2DList& out);
	// The key group that SeekKey(t_us) goes to lies ahead of where the walker reads.
	bool Behind(uint64_t t_us);

private:
	CListWalker(const CListWalker&);
	CListWalker& operator=(const CListWalker&);
	struct SImpl;
	SImpl* m;
};

class COverlayTrack
{
public:
	COverlayTrack();
	~COverlayTrack();

	// Reads the whole take. 'src' and 'names' must live as long as the track and are read by At. RO_OK (0), RO_IO after a
	// cancel (any value but 0 in *cancel), RO_LIMIT without memory. A damaged or older take is no error (D25).
	uint32_t Build(const SOverlayHead& head, IIntervalSource& src, const IOverlayNames& names, volatile long* cancel);
	void Clear();
	bool Built() const;

	// The state at t_us; the same for any order of calls. False before Build. Zero state where the take has no record.
	bool At(uint64_t t_us, SOverlayState& out);
	// The recorded status text of a variable of the fixed list at t_us. False: not known; out is then empty.
	bool Cvar(uint64_t t_us, const char* name, char* out, uint32_t cap) const;
	// The split table of the configuration that holds at t_us. Rows that no panel showed come from 'game' (this game's
	// timer.ltx) as FillUnseen says. False before Build.
	bool Table(uint64_t t_us, const STimerTable& game, STimerTable& out);
	// The font of the overlays of the take as dictionary ids of font and texture (D6, rules 1 and 2); with 'crosshair'
	// that of the first recorded text of group 3. False: the take has none.
	bool Font(bool crosshair, uint32_t& font, uint32_t& texture) const;
	// The FINISH and RESET events in time order: the record's time and the file time of zero + rta_ticks, where the RTA
	// that the run ends with was taken (D13). False behind the last one.
	bool RunEndEvent(uint32_t i, uint64_t& event_us, uint64_t& taken_us) const;
	uint32_t RunEnds() const;

	uint64_t Memory() const;	// bytes held

private:
	COverlayTrack(const COverlayTrack&);
	COverlayTrack& operator=(const COverlayTrack&);
	struct SImpl;
	SImpl* m;
};

}	// namespace srmd
