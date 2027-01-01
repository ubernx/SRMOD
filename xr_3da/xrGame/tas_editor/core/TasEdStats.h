#pragma once

// Statistics of a recorded path, the times at which it crosses splits, and the comparison of two
// paths (spec 13, X14, X15). Pure functions over per-tick samples. Definitions are in TasEdStats.inl.
//
// Conventions:
// - A tick is an index into the path; sample i is tick i and time i * tick_seconds from sample 0.
// - Speeds are horizontal (x and z): the speed of a sample is the length of (vel[0], vel[2]); the
//   average speed is the horizontal distance of the position steps over the duration.
// - path_length and every other length is the sum of the 3D position steps. Sums over a path are
//   taken in double and converted to float in the result. A step with a position that is not
//   finite is left out of every sum and never crosses a split.
// - A jump is a run of more than 3 airborne samples. takeoff_tick is its first airborne sample,
//   landing_tick the first sample after it that is not airborne (the last sample when the path ends
//   in the air), air_seconds is (landing - takeoff) ticks. length is the horizontal distance from
//   takeoff to landing, peak_height the highest y above the takeoff's y. strafed and bot_steered
//   say the same thing: the strafebot steered on some tick of the phase (SSample::flags has
//   kSampleFlagBotSteers). Both members are kept and both are set.
// - A split is a gate, a tasg::SZone used as an oriented box (centre, axes, half extents). A path
//   crosses it on the first tick whose movement segment, from the previous sample's position to
//   this tick's, passes through the box (the executor's segment test, with its 1 mm tolerance); a
//   segment that starts inside crosses at its start. fraction is where on that segment the box is
//   entered. A route beside the box, or one that turns back before it, does not cross it.
// - Signs: in SCompareRow, delta below 0 means path a is ahead; in LeadCurve, a lead above 0 means
//   path a is ahead. Both are "a is ahead" with opposite signs.

#include <map>
#include <string>
#include <utility>
#include <vector>
#include "TASScriptGrammar.h"
#include "TasEdGeometry.h"
#include "TasEdPath.h"
#include "TasEdStatus.h"

namespace tased {

// kNoticeLevelChanger and kSampleFlagBotSteers: core/TasEdPath.h, next to SSample.
const unsigned kStartHashUnknown = 0;          // the start hash of a project that has none stored; never comparable

// ticks is the number of samples, one more than the ticks that seconds covers. seconds is the
// whole path's duration. finish_tick is the first tick whose notices have kNoticeLevelChanger, -1
// when there is none; finish_seconds is its time, NaN when there is none. finish_is_live is FALSE
// here; a caller that has the live trigger tick sets it. air_seconds adds every airborne phase,
// also those too short to count as jumps.
struct SSummary { unsigned ticks; float seconds; float path_length; float average_speed, top_speed; unsigned jumps; float air_seconds; int finish_tick; bool finish_is_live; float finish_seconds; };
struct SJumpStats { unsigned takeoff_tick, landing_tick; float takeoff_speed, peak_speed, landing_speed, length, air_seconds, peak_height; bool strafed; bool bot_steered; };
// seconds_since_previous is 0 for the first node; node ticks beyond the path are clamped to its
// end. A node tick below 0 (never reached) keeps tick -1 and has NaN numbers; it is not the
// previous node of the next one.
struct SNodeStats { int node; int tick; float seconds_since_previous; float speed; float position[3]; };
struct SSplitTime { int split; int tick; float fraction; float seconds; };        // the tick whose movement segment enters the split's box, and where on the segment
struct SCompareRow { int split; float seconds_a, seconds_b, delta; };              // delta < 0: path a is ahead; the row of the end has split -1

// The contact with a level changer that the statistics show (spec 12, X14: the tile "Level changer")
// and the world's label above the changer repeats (Task 20 of plan 2). predicted_tick: the first tick of
// the predicted path whose notices have kNoticeLevelChanger (SSummary::finish_tick, -1 none).
// live_changer_tick: the tick on which the last live run met a changer and ended there
// (SStatusView::live_changer_tick, -1 none; the live samples carry no changer notice, fix round 1). The
// live tick counts while the verification refers to the script being edited (VerifiesCurrentScript of
// verify) and there is one (live TRUE); else the predicted path's, which is "about" (live FALSE); tick -1
// when the one that counts has none. at_start: the contact is on tick 1 or before (sample 0 is the start
// state; tick 1 is the first the frozen world tests).
struct SChangerContact { int tick; bool live; bool at_start; };
SChangerContact ChangerContact(int predicted_tick, int live_changer_tick, EVerifyStatus verify);

void ComputeSummary(const CPath& path, float tick_seconds, SSummary& out);          // speeds are horizontal; length is the sum of position steps
// ComputeSummary of the first `samples` samples only (all of them when the path has fewer), as if the
// path ended there: the statistics drawer's summary of a run up to the program's finish. A jump of
// the whole path is counted when it takes off among them.
void ComputeSummaryTo(const CPath& path, size_t samples, float tick_seconds, SSummary& out);
void ComputeJumps(const CPath& path, float tick_seconds, std::vector<SJumpStats>& out);                 // one entry per run of more than 3 airborne samples
void ComputeNodeStats(const CPath& path, const std::vector<int>& node_ticks, float tick_seconds, std::vector<SNodeStats>& out);
float ReferenceLength(const std::vector<SVec>& points);                             // the length of the polyline through the points
// FALSE for an empty path or when the sample closest to last comes before the one closest to first.
bool  PathLengthBetween(const CPath& path, const SVec& first, const SVec& last, float& out_length);     // between the samples closest to the two points
// One entry per split the path crosses, in the order of splits; split is the index into splits.
void ComputeSplitTimes(const CPath& path, const std::vector<tasg::SZone>& splits, float tick_seconds, std::vector<SSplitTime>& out);
bool Comparable(unsigned start_hash_a, unsigned start_hash_b, std::string& out_why);   // FALSE when the hashes differ or either is kStartHashUnknown
void Compare(const std::vector<SSplitTime>& a, const std::vector<SSplitTime>& b, float end_seconds_a, float end_seconds_b, std::vector<SCompareRow>& out);   // one row per split both crossed, plus the end
// Per tick i of a: (the first time at which b had made at least the progress a has made at tick i)
// minus (the first time at which a itself had made that progress). Progress is arc length along
// a's polyline: a's own, and for a sample of b the arc length of the point of a nearest to it,
// searched forward from the previous sample's place (within 25 m or 512 segments) and never
// decreasing. When the nearest point in that window is farther than 3 m while b moves (b took a
// short cut), all of a's route ahead is searched through a grid of a's segments, so b's progress
// finds a's route again where b rejoins it, at any distance along a. During a short cut the curve
// first shows b behind for a moment: b's progress stays where it left a's route until b rejoins
// it, and then jumps ahead. When both paths finish (a first kNoticeLevelChanger), b's progress is
// clamped so that b reaches a's finish progress on b's finish tick, and from a's finish on the
// value stays at its value there: the last value is then minus the delta of Compare's end row over
// the two finish times. A path against itself gives 0
// everywhere, also while it stands still. Where b never made that progress the value is the last
// valid one before it (two paths that end at different points), NaN only before the first valid
// one. Nearest-point progress is ambiguous on a hairpin whose legs are close together: the curve
// can show a false lead there; the comparison by splits (Compare) is the exact number.
void LeadCurve(const CPath& a, const CPath& b, float tick_seconds, std::vector<float>& out_lead_seconds);

// LeadCurve as a job that stops and continues (fix round 2 of plan 3 Task 2). It reads a and b
// through the pointers Start gives; both must stay alive, b unchanged, and a changed only by samples
// appended at its end (then Append). Any other change of a or b needs a new Start.
// Step does the work in this order: it takes a's samples into its index (arc length, the segments,
// the grid over a's segments), then works out b's progress per sample and the lead per sample of a,
// the lead as soon as the b samples it needs are done. A unit of work (fix round 3) is a sample (of
// a indexed, of b placed, or a lead value), a window segment, grid entry or group box tested while b
// is placed; a cell of the grid written while a is indexed or looked up while b is placed counts 8
// units (a map access takes about the time of 8 segment tests). Step(budget) starts no
// sample once it has done budget units, and never splits one, so it does fewer than budget plus the
// units of one sample; it returns TRUE when the job is complete. Values() holds the lead values that
// are done, a prefix of a's samples (Done() of them); when the job is complete they are bit for bit
// LeadCurve's.
// Append keeps every value that a's new samples cannot change: a sample of b is redone from the
// first one whose window reached a's old end, or that searched a grid cell (all of a's route ahead:
// a short cut, b off the line, or b beyond a's end) that one of a's new segments lands in (each
// cell keeps the first sample of b that searched it); a lead value is redone from the first one that
// used such a sample of b (or found none). A finish that appears in a's new samples redoes all lead
// values. Append looks up the cells of a's new segments outside any budget (a few map look-ups per
// new sample). Visited() counts the units of work since Start.
struct SLeadBox { float lo[3], hi[3]; };     // the bounding box of a group of consecutive segments of a
struct SLeadCell {
	SLeadCell() : searcher((size_t)-1) {}
	std::vector<size_t> segments;      // the segments of a that touch the cell, in segment order
	size_t searcher;                   // the first sample of b that searched the cell; (size_t)-1 none
};
struct SLeadJob {
	SLeadJob();
	void Start(const CPath& a, const CPath& b, float tick_seconds);
	void Append(const CPath& a);
	bool Step(size_t budget);
	bool Complete() const;
	size_t Done() const { return lead.size(); }
	const std::vector<float>& Values() const { return lead; }
	size_t Visited() const { return visited; }

	const CPath* a; const CPath* b; float tick_seconds; size_t visited;
	// a's index: arc length per sample, the segments with a length (their first sample), the grid
	// (x and z cells of the far distance) of those segments with the first searcher of each cell, and
	// a's and b's first level-changer sample (-1 none). boxes: per group of 16 consecutive segments
	// its bounding box; a search passes over a group whose box is farther than the nearest point it
	// has found, which never changes a result.
	std::vector<double> progress_a; std::vector<size_t> segments; std::vector<SLeadBox> boxes; std::map<std::pair<long long, long long>, SLeadCell> grid;
	int finish_a, finish_b;
	// b: per placed sample its progress (before the finish clamp), the segment it ended at, and the
	// last finite sample up to it (-1 none). first_end: the first placed sample whose window reached
	// a's end (b's size when none).
	std::vector<double> progress_b; std::vector<size_t> segment_b; std::vector<int> moved_b; size_t first_end;
	// Per placed sample of b the grid cells it became the searcher of, so that a cut (Append) resets
	// only the cells of the samples it drops instead of walking the whole grid.
	std::vector< std::vector< std::pair<long long, long long> > > searched_b;
	// The lead values done, and per value the cursors into a and b after it (as FirstTimeAt leaves them).
	std::vector<float> lead; std::vector<size_t> cursor_a, cursor_b;
	// Where the search of b for the lead value scan_for stopped while b was not done that far.
	size_t scan_for, scan_b;
};
// Units of lead work the drawer does per frame: one Step of it took at most about 3 ms at /O2 (x86)
// on a straight run, b 3.5 m off the line and a corridor walked six times (fix round 3).
const size_t kLeadStepBudget = 100000;

}
