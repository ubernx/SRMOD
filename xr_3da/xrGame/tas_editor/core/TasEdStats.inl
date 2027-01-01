// Definitions of core/TasEdStats.h.

#include <math.h>
#include <algorithm>
#include <limits>
#include <map>
#include <utility>
#include "TasEdStats.h"

namespace tased {

namespace stats_detail {

inline float HorizontalSpeed(const SSample& s) { return sqrtf(s.vel[0] * s.vel[0] + s.vel[2] * s.vel[2]); }

inline bool Finite(const SSample& s)
{
	for (int k = 0; k < 3; ++k) if (!(fabsf(s.pos[k]) <= 3.0e38f)) return false;
	return true;
}

// The 3D and the horizontal length of a step, in double; 0 for a step with a position that is not finite.
inline double Step3(const SSample& a, const SSample& b)
{
	if (!Finite(a) || !Finite(b)) return 0.0;
	const double dx = (double)b.pos[0] - a.pos[0], dy = (double)b.pos[1] - a.pos[1], dz = (double)b.pos[2] - a.pos[2];
	return sqrt(dx * dx + dy * dy + dz * dz);
}

inline double Step2(const SSample& a, const SSample& b)
{
	if (!Finite(a) || !Finite(b)) return 0.0;
	const double dx = (double)b.pos[0] - a.pos[0], dz = (double)b.pos[2] - a.pos[2];
	return sqrt(dx * dx + dz * dz);
}

inline SVec Pos(const SSample& s) { SVec v = { s.pos[0], s.pos[1], s.pos[2] }; return v; }

inline double Dot(const double d[3], const tasg::SVec3& axis) { return d[0] * axis.x + d[1] * axis.y + d[2] * axis.z; }

// Where on the segment from p to q the zone's box is entered, as the executor's
// tasg::ZoneSegmentIntersects tests it (slabs in the zone's frame, 1 mm tolerance); FALSE when the
// segment misses the box. 0 when p is inside.
inline bool SegmentEntersZone(const SSample& p, const SSample& q, const tasg::SZone& zone, float& out_fraction)
{
	const double c[3] = { zone.center.x, zone.center.y, zone.center.z };
	const double d0[3] = { p.pos[0] - c[0], p.pos[1] - c[1], p.pos[2] - c[2] };
	const double d1[3] = { q.pos[0] - c[0], q.pos[1] - c[1], q.pos[2] - c[2] };
	const tasg::SVec3* axes[3] = { &zone.axis_length, &zone.axis_height, &zone.axis_width };
	const float halves[3] = { zone.extents.x, zone.extents.y, zone.extents.z };
	double t_min = 0.0, t_max = 1.0;
	for (int k = 0; k < 3; ++k) {
		const double start = Dot(d0, *axes[k]);
		const double direction = Dot(d1, *axes[k]) - start;
		const double half = (double)halves[k] + tasg::detail::kZoneContainsEpsilon;
		if (fabs(direction) <= tasg::detail::kEpsS) {
			if (fabs(start) > half) return false;
			continue;
		}
		double t1 = (-half - start) / direction, t2 = (half - start) / direction;
		if (t1 > t2) { const double t = t1; t1 = t2; t2 = t; }
		if (t1 > t_min) t_min = t1;
		if (t2 < t_max) t_max = t2;
		if (t_min > t_max) return false;
	}
	out_fraction = (float)t_min;
	return true;
}

const unsigned kMinJumpSamples = 4;     // an airborne phase must have more than 3 samples

// The first time (in ticks, interpolated) at which the progress, a non-decreasing sequence, reaches
// at least p, searching from index k on and leaving k there; FALSE when it never does. A tolerance
// of 0.1 mm keeps a path against itself, or a standstill, from slipping to the next movement.
inline bool FirstTimeAt(const std::vector<double>& progress, double p, size_t& k, double& out_ticks)
{
	const double tolerance = 1e-4;
	while (k < progress.size() && progress[k] < p - tolerance) ++k;
	if (k >= progress.size()) return false;
	if (k == 0 || progress[k] <= progress[k - 1]) { out_ticks = (double)k; return true; }
	double f = (p - progress[k - 1]) / (progress[k] - progress[k - 1]);
	if (f < 0) f = 0;
	if (f > 1) f = 1;
	out_ticks = (double)(k - 1) + f;
	return true;
}

}

void ComputeJumps(const CPath& path, float tick_seconds, std::vector<SJumpStats>& out)
{
	out.clear();
	const size_t n = path.Size();
	size_t i = 0;
	while (i < n) {
		if (!path.At(i).airborne) { ++i; continue; }
		size_t end = i;
		while (end < n && path.At(end).airborne) ++end;       // first sample after the phase, or n
		const size_t landing = end < n ? end : n - 1;
		if (end - i >= stats_detail::kMinJumpSamples) {
			SJumpStats j;
			j.takeoff_tick = (unsigned)i;
			j.landing_tick = (unsigned)landing;
			j.air_seconds = (float)(landing - i) * tick_seconds;
			j.takeoff_speed = stats_detail::HorizontalSpeed(path.At(i));
			j.landing_speed = stats_detail::HorizontalSpeed(path.At(landing));
			j.peak_speed = 0; j.peak_height = 0; j.strafed = false; j.bot_steered = false;
			for (size_t k = i; k <= landing; ++k) {
				const SSample& s = path.At(k);
				const float speed = stats_detail::HorizontalSpeed(s);
				if (speed > j.peak_speed) j.peak_speed = speed;
				const float height = s.pos[1] - path.At(i).pos[1];
				if (height > j.peak_height) j.peak_height = height;
				if (k < end && (s.flags & kSampleFlagBotSteers)) j.bot_steered = true;
			}
			j.strafed = j.bot_steered;
			j.length = (float)stats_detail::Step2(path.At(i), path.At(landing));
			out.push_back(j);
		}
		i = end;
	}
}

SChangerContact ChangerContact(int predicted_tick, int live_changer_tick, EVerifyStatus verify)
{
	SChangerContact c;
	c.live = live_changer_tick >= 0 && VerifiesCurrentScript(verify);
	c.tick = c.live ? live_changer_tick : predicted_tick;
	c.at_start = c.tick >= 0 && c.tick <= 1;
	return c;
}

void ComputeSummary(const CPath& path, float tick_seconds, SSummary& out)
{
	ComputeSummaryTo(path, path.Size(), tick_seconds, out);
}

void ComputeSummaryTo(const CPath& path, size_t samples, float tick_seconds, SSummary& out)
{
	out = SSummary();
	const size_t n = samples < path.Size() ? samples : path.Size();
	out.ticks = (unsigned)n;
	out.finish_tick = -1;
	out.finish_seconds = std::numeric_limits<float>::quiet_NaN();
	out.finish_is_live = false;
	if (!n) return;
	out.seconds = (float)(n - 1) * tick_seconds;
	double length = 0, horizontal = 0;
	size_t air_ticks = 0;
	for (size_t i = 0; i < n; ++i) {
		const SSample& s = path.At(i);
		const float speed = stats_detail::HorizontalSpeed(s);
		if (speed > out.top_speed) out.top_speed = speed;
		if (out.finish_tick < 0 && (s.notices & kNoticeLevelChanger)) {
			out.finish_tick = (int)i;
			out.finish_seconds = (float)((double)i * tick_seconds);
		}
		if (i) {
			length += stats_detail::Step3(path.At(i - 1), s);
			horizontal += stats_detail::Step2(path.At(i - 1), s);
		}
	}
	// Time airborne: (landing - takeoff) ticks of every airborne phase, as a jump counts it.
	for (size_t i = 0; i < n;) {
		if (!path.At(i).airborne) { ++i; continue; }
		size_t end = i;
		while (end < n && path.At(end).airborne) ++end;
		air_ticks += (end < n ? end : n - 1) - i;
		i = end;
	}
	out.path_length = (float)length;
	out.average_speed = out.seconds > 0 ? (float)(horizontal / out.seconds) : 0.f;
	out.air_seconds = (float)((double)air_ticks * tick_seconds);
	// The jumps of the whole path (their values are the Jumps table's), counted when they take off here.
	std::vector<SJumpStats> jumps;
	ComputeJumps(path, tick_seconds, jumps);
	for (size_t j = 0; j < jumps.size(); ++j) if (jumps[j].takeoff_tick < n) ++out.jumps;
}

void ComputeNodeStats(const CPath& path, const std::vector<int>& node_ticks, float tick_seconds, std::vector<SNodeStats>& out)
{
	out.clear();
	if (!path.Size()) return;
	const float nan = std::numeric_limits<float>::quiet_NaN();
	const int last = (int)path.Size() - 1;
	int previous = -1;
	for (size_t k = 0; k < node_ticks.size(); ++k) {
		SNodeStats ns;
		ns.node = (int)k;
		int tick = node_ticks[k];
		if (tick < 0) {
			ns.tick = -1;
			ns.seconds_since_previous = ns.speed = nan;
			ns.position[0] = ns.position[1] = ns.position[2] = nan;
			out.push_back(ns);
			continue;
		}
		if (tick > last) tick = last;
		const SSample& s = path.At((size_t)tick);
		ns.tick = tick;
		ns.seconds_since_previous = previous >= 0 ? (float)(tick - previous) * tick_seconds : 0.f;
		ns.speed = stats_detail::HorizontalSpeed(s);
		ns.position[0] = s.pos[0]; ns.position[1] = s.pos[1]; ns.position[2] = s.pos[2];
		out.push_back(ns);
		previous = tick;
	}
}

float ReferenceLength(const std::vector<SVec>& points)
{
	double length = 0;
	for (size_t i = 1; i < points.size(); ++i) length += Length(Sub(points[i], points[i - 1]));
	return (float)length;
}

bool PathLengthBetween(const CPath& path, const SVec& first, const SVec& last, float& out_length)
{
	const size_t n = path.Size();
	if (!n) return false;
	size_t ia = 0, ib = 0;
	float da = 1e30f, db = 1e30f;
	for (size_t i = 0; i < n; ++i) {
		const SVec p = stats_detail::Pos(path.At(i));
		const float a = Length(Sub(p, first)), b = Length(Sub(p, last));
		if (a < da) { da = a; ia = i; }
		if (b < db) { db = b; ib = i; }
	}
	if (ib < ia) return false;
	double length = 0;
	for (size_t i = ia + 1; i <= ib; ++i) length += stats_detail::Step3(path.At(i - 1), path.At(i));
	out_length = (float)length;
	return true;
}

void ComputeSplitTimes(const CPath& path, const std::vector<tasg::SZone>& splits, float tick_seconds, std::vector<SSplitTime>& out)
{
	out.clear();
	const size_t n = path.Size();
	for (size_t k = 0; k < splits.size(); ++k) {
		for (size_t i = 1; i < n; ++i) {
			const SSample& p = path.At(i - 1);
			const SSample& q = path.At(i);
			if (!stats_detail::Finite(p) || !stats_detail::Finite(q)) continue;
			float fraction = 0;
			if (!stats_detail::SegmentEntersZone(p, q, splits[k], fraction)) continue;
			SSplitTime t;
			t.split = (int)k;
			t.tick = (int)i;
			t.fraction = fraction;
			t.seconds = (float)(((double)(i - 1) + fraction) * tick_seconds);
			out.push_back(t);
			break;
		}
	}
}

bool Comparable(unsigned start_hash_a, unsigned start_hash_b, std::string& out_why)
{
	if (start_hash_a == kStartHashUnknown || start_hash_b == kStartHashUnknown) {
		out_why = "the start of a path is not known (no start hash stored), so its times cannot be compared";
		return false;
	}
	if (start_hash_a == start_hash_b) return true;
	out_why = "the two paths start from different situations (position, state or loaded game), so their times cannot be compared";
	return false;
}

void Compare(const std::vector<SSplitTime>& a, const std::vector<SSplitTime>& b, float end_seconds_a, float end_seconds_b, std::vector<SCompareRow>& out)
{
	out.clear();
	for (size_t i = 0; i < a.size(); ++i) {
		for (size_t j = 0; j < b.size(); ++j) {
			if (b[j].split != a[i].split) continue;
			SCompareRow row;
			row.split = a[i].split;
			row.seconds_a = a[i].seconds;
			row.seconds_b = b[j].seconds;
			row.delta = row.seconds_a - row.seconds_b;
			out.push_back(row);
			break;
		}
	}
	SCompareRow end;
	end.split = -1;
	end.seconds_a = end_seconds_a;
	end.seconds_b = end_seconds_b;
	end.delta = end_seconds_a - end_seconds_b;
	out.push_back(end);
}

namespace stats_detail {

// The constants of LeadCurve's search: the forward window, and the distance beyond which (while b
// moves) all of a's route ahead is searched through the grid of cells that size.
const double kLeadWindowLength = 25.0;
const size_t kLeadWindowSegments = 512;
const double kLeadFarDistance = 3.0;
const double kLeadCell = kLeadFarDistance;
// The units of one look-up of a grid cell (a map access): about the time of this many segment tests
// at /O2 (fix round 3).
const size_t kLeadCellUnits = 8;
// Consecutive segments (entries of SLeadJob::segments) that share one bounding box (fix round 3).
const size_t kLeadGroupSegments = 16;

// A lower bound of the squared distance from s to every segment in the box, made smaller by far
// more than the rounding of LeadNearest: a group whose bound exceeds the best distance so far holds
// no segment that is nearer or as near, so it can be passed over without changing any result.
inline double LeadBoxBound(const SLeadBox& box, const SSample& s)
{
	double d2 = 0;
	for (int k = 0; k < 3; ++k)
	{
		const double v = s.pos[k], lo = box.lo[k], hi = box.hi[k];
		const double d = v < lo ? lo - v : v > hi ? v - hi : 0.0;
		d2 += d * d;
	}
	return d2 * (1 - 1e-9) - 1e-12;
}

inline void LeadBoxAdd(SLeadBox& box, const SSample& p)
{
	for (int k = 0; k < 3; ++k)
	{
		if (p.pos[k] < box.lo[k]) box.lo[k] = p.pos[k];
		if (p.pos[k] > box.hi[k]) box.hi[k] = p.pos[k];
	}
}

// The point of a's segment i nearest to s: its squared distance and its progress.
inline void LeadNearest(const CPath& a, const std::vector<double>& progress_a, size_t i, const SSample& s, double& out_distance, double& out_progress)
{
	const SSample& p = a.At(i);
	const SSample& q = a.At(i + 1);
	const double e[3] = { (double)q.pos[0] - p.pos[0], (double)q.pos[1] - p.pos[1], (double)q.pos[2] - p.pos[2] };
	const double d[3] = { (double)s.pos[0] - p.pos[0], (double)s.pos[1] - p.pos[1], (double)s.pos[2] - p.pos[2] };
	const double ee = e[0] * e[0] + e[1] * e[1] + e[2] * e[2];
	double t = (d[0] * e[0] + d[1] * e[1] + d[2] * e[2]) / ee;
	if (t < 0) t = 0;
	if (t > 1) t = 1;
	const double r[3] = { d[0] - t * e[0], d[1] - t * e[1], d[2] - t * e[2] };
	out_distance = r[0] * r[0] + r[1] * r[1] + r[2] * r[2];
	out_progress = progress_a[i] + t * (progress_a[i + 1] - progress_a[i]);
}

// The cells of the grid that the x-z bounding box of the segment from p to q touches.
inline void LeadSegmentCells(const SSample& p, const SSample& q, long long& x0, long long& x1, long long& z0, long long& z1)
{
	const double lx = p.pos[0] < q.pos[0] ? p.pos[0] : q.pos[0], hx = p.pos[0] < q.pos[0] ? q.pos[0] : p.pos[0];
	const double lz = p.pos[2] < q.pos[2] ? p.pos[2] : q.pos[2], hz = p.pos[2] < q.pos[2] ? q.pos[2] : p.pos[2];
	x0 = (long long)floor(lx / kLeadCell); x1 = (long long)floor(hx / kLeadCell);
	z0 = (long long)floor(lz / kLeadCell); z1 = (long long)floor(hz / kLeadCell);
}

}

SLeadJob::SLeadJob() : a(0), b(0), tick_seconds(0), visited(0), finish_a(-1), finish_b(-1), first_end(0), scan_for((size_t)-1), scan_b(0) {}

void SLeadJob::Start(const CPath& path_a, const CPath& path_b, float seconds)
{
	a = &path_a; b = &path_b; tick_seconds = seconds; visited = 0;
	progress_a.clear(); segments.clear(); boxes.clear(); grid.clear();
	finish_a = -1; finish_b = -1;
	for (size_t j = 0; j < b->Size() && finish_b < 0; ++j) if (b->At(j).notices & kNoticeLevelChanger) finish_b = (int)j;
	progress_b.clear(); segment_b.clear(); moved_b.clear(); searched_b.clear(); first_end = b->Size();
	lead.clear(); cursor_a.clear(); cursor_b.clear();
	scan_for = (size_t)-1; scan_b = 0;
}

void SLeadJob::Append(const CPath& path_a)
{
	using namespace stats_detail;
	a = &path_a;
	const size_t na = a->Size();
	if (na <= progress_a.size()) return;
	// b from the first sample whose window reached a's end, or that searched a cell of the grid that a
	// new segment lands in (a sample that searched the grid can change only then); the lead from the
	// first value that used such a sample, or found none. A new segment is a step not yet in the index
	// that the index will put into the grid: one with a length, finite ends and no teleport (taken a
	// micrometre wider than the index takes it, which can only keep less).
	size_t keep_b = first_end < progress_b.size() ? first_end : progress_b.size();
	for (size_t i = progress_a.size() ? progress_a.size() : 1; i < na && keep_b > 0; ++i)
	{
		const SSample& p = a->At(i - 1);
		const SSample& q = a->At(i);
		const double step = Step3(p, q);
		if (!(step > 0) || !Finite(p) || !Finite(q) || step > 50.0 + 1e-6) continue;
		long long x0, x1, z0, z1;
		LeadSegmentCells(p, q, x0, x1, z0, z1);
		for (long long x = x0; x <= x1; ++x)
			for (long long z = z0; z <= z1; ++z)
			{
				const std::map<std::pair<long long, long long>, SLeadCell>::const_iterator c = grid.find(std::make_pair(x, z));
				if (c != grid.end() && c->second.searcher < keep_b) keep_b = c->second.searcher;
			}
	}
	if (keep_b < progress_b.size())
	{
		// Only the cells that the dropped samples registered as searcher: the cut costs what they searched.
		for (size_t k = keep_b; k < searched_b.size(); ++k)
			for (size_t n = 0; n < searched_b[k].size(); ++n)
			{
				const std::map<std::pair<long long, long long>, SLeadCell>::iterator c = grid.find(searched_b[k][n]);
				if (c != grid.end() && c->second.searcher == k) c->second.searcher = (size_t)-1;
			}
		progress_b.resize(keep_b); segment_b.resize(keep_b); moved_b.resize(keep_b);
		if (searched_b.size() > keep_b) searched_b.resize(keep_b);
	}
	first_end = b->Size();
	const size_t keep_lead = (size_t)(std::lower_bound(cursor_b.begin(), cursor_b.end(), keep_b) - cursor_b.begin());
	lead.resize(keep_lead); cursor_a.resize(keep_lead); cursor_b.resize(keep_lead);
	scan_for = (size_t)-1;
}

bool SLeadJob::Complete() const
{
	if (!a || progress_a.size() < a->Size()) return false;
	return a->Size() == 0 || (progress_b.size() == b->Size() && lead.size() == a->Size());
}

bool SLeadJob::Step(size_t budget)
{
	using namespace stats_detail;
	if (!a) return true;
	const size_t na = a->Size(), nb = b->Size();
	const float nan = std::numeric_limits<float>::quiet_NaN();
	size_t units = 0;
	while (units < budget)
	{
		// a's index: arc length, the segments with a length, the grid (each segment in every cell its
		// x-z bounding box touches, in segment order), the finish.
		if (progress_a.size() < na)
		{
			const size_t i = progress_a.size();
			if (i == 0) progress_a.push_back(0.0);
			else
			{
				const double step = Step3(a->At(i - 1), a->At(i));
				progress_a.push_back(progress_a[i - 1] + step);
				if (step > 0)
				{
					const size_t w = segments.size();
					segments.push_back(i - 1);
					const SSample& p = a->At(i - 1);
					const SSample& q = a->At(i);
					if (w / kLeadGroupSegments == boxes.size())
					{
						SLeadBox box;
						for (int k = 0; k < 3; ++k) box.lo[k] = box.hi[k] = p.pos[k];
						boxes.push_back(box);
					}
					LeadBoxAdd(boxes.back(), p); LeadBoxAdd(boxes.back(), q);
					if (Finite(p) && Finite(q) && !(progress_a[i] - progress_a[i - 1] > 50.0))       // a teleport is not a route to rejoin
					{
						long long x0, x1, z0, z1;
						LeadSegmentCells(p, q, x0, x1, z0, z1);
						for (long long x = x0; x <= x1; ++x)
							for (long long z = z0; z <= z1; ++z) { grid[std::make_pair(x, z)].segments.push_back(w); units += kLeadCellUnits; visited += kLeadCellUnits; }
					}
				}
			}
			if (finish_a < 0 && (a->At(i).notices & kNoticeLevelChanger))
			{
				finish_a = (int)i;
				if (finish_b >= 0) { lead.clear(); cursor_a.clear(); cursor_b.clear(); scan_for = (size_t)-1; }   // the finish clamp changes every value
			}
			++units; ++visited;
			continue;
		}
		if (na == 0) break;

		// The next lead value, when the samples of b it needs are placed.
		if (lead.size() < na)
		{
			const size_t i = lead.size();
			const bool both_finish = finish_a >= 0 && finish_b >= 0;
			if (both_finish && (int)i > finish_a)
			{
				lead.push_back(lead[(size_t)finish_a]); cursor_a.push_back(cursor_a.back()); cursor_b.push_back(cursor_b.back());
				++units; ++visited;
				continue;
			}
			const double end = both_finish ? progress_a[(size_t)finish_a] : 0.0, below = end - 2e-4;   // below FirstTimeAt's tolerance
			struct SClamped {
				const std::vector<double>* p; bool both; int finish_b; double end, below;
				double operator()(size_t j) const
				{
					double v = (*p)[j];
					if (!both) return v;
					if ((int)j < finish_b) { if (v > below) v = below; }
					else if ((int)j == finish_b) v = end;
					else if (v < end) v = end;
					return v;
				}
			};
			const SClamped pb = { &progress_b, both_finish, finish_b, end, below };
			const double x = progress_a[i], tolerance = 1e-4;
			size_t ka = i ? cursor_a[i - 1] : 0;
			double ta = 0;
			FirstTimeAt(progress_a, x, ka, ta);
			size_t kb = scan_for == i ? scan_b : (i ? cursor_b[i - 1] : 0);
			const size_t placed = progress_b.size();
			while (kb < placed && pb(kb) < x - tolerance) ++kb;
			if (kb < placed || placed == nb)
			{
				float value;
				if (kb >= placed) value = i ? lead[i - 1] : nan;          // b never made that progress: the last valid value
				else
				{
					double tb;
					if (kb == 0 || pb(kb) <= pb(kb - 1)) tb = (double)kb;
					else
					{
						double f = (x - pb(kb - 1)) / (pb(kb) - pb(kb - 1));
						if (f < 0) f = 0;
						if (f > 1) f = 1;
						tb = (double)(kb - 1) + f;
					}
					value = (float)((tb - ta) * tick_seconds);
				}
				lead.push_back(value); cursor_a.push_back(ka); cursor_b.push_back(kb);
				scan_for = (size_t)-1;
				++units; ++visited;
				continue;
			}
			scan_for = i; scan_b = kb;        // wait for more of b
		}

		// The next sample of b: the arc length on a of the point of a nearest to it, searched forward
		// from the previous sample's segment, never decreasing. The window is the fast path; when its
		// best point is farther than the far distance while b moves, all of a's route ahead is searched
		// through the grid.
		if (progress_b.size() < nb)
		{
			const size_t j = progress_b.size();
			const size_t from = j ? segment_b[j - 1] : 0;
			const double previous = j ? progress_b[j - 1] : 0.0;
			const int moved_from = j ? moved_b[j - 1] : -1;
			const SSample& s = b->At(j);
			double best_progress = previous, best_distance = 1e300;
			size_t best_segment = from;
			bool reached_end = false;
			int moved = moved_from;
			size_t work = 1;                    // the sample, its window segments, its cells and their grid entries
			if (Finite(s))
			{
				// The window: segments from `from` on, at most kLeadWindowSegments of them, up to the first
				// that starts more than kLeadWindowLength beyond from's start (the window ends there). Once a
				// nearest point is known, a group whose box is farther is passed over (LeadBoxBound).
				const size_t count = segments.size();
				const size_t cap = from >= count ? from : (count - from > kLeadWindowSegments ? from + kLeadWindowSegments : count);
				const double start = from < count ? progress_a[segments[from]] : 0.0;
				size_t w = from;
				bool ended = false;
				while (w < cap && !ended)
				{
					const size_t group_end = (w / kLeadGroupSegments + 1) * kLeadGroupSegments < cap ? (w / kLeadGroupSegments + 1) * kLeadGroupSegments : cap;
					if (best_distance < 1e300)
					{
						++work;
						if (LeadBoxBound(boxes[w / kLeadGroupSegments], s) > best_distance)
						{
							const size_t last = group_end - 1;
							if (last > from && progress_a[segments[last]] - start > kLeadWindowLength) break;     // the window ends inside the group
							w = group_end;
							continue;
						}
					}
					for (; w < group_end; ++w)
					{
						const size_t i = segments[w];
						if (w > from && progress_a[i] - start > kLeadWindowLength) { ended = true; break; }
						double distance, progress;
						LeadNearest(*a, progress_a, i, s, distance, progress);
						++work;
						if (distance < best_distance) { best_distance = distance; best_segment = w; best_progress = progress; }
					}
				}
				if (w >= count) reached_end = true;
				const bool moving = moved_from >= 0 && Step3(b->At((size_t)moved_from), s) > 0;
				if (best_distance > kLeadFarDistance * kLeadFarDistance && moving && from + 1 < segments.size())
				{
					// The cells within the far distance of s: a segment nearer than that touches one of them.
					// Each cell remembers the first sample of b that searched it (Append).
					double far_best = kLeadFarDistance * kLeadFarDistance;
					size_t far_segment = segments.size();
					double far_progress = 0;
					const long long cx0 = (long long)floor((s.pos[0] - kLeadFarDistance) / kLeadCell), cx1 = (long long)floor((s.pos[0] + kLeadFarDistance) / kLeadCell);
					const long long cz0 = (long long)floor((s.pos[2] - kLeadFarDistance) / kLeadCell), cz1 = (long long)floor((s.pos[2] + kLeadFarDistance) / kLeadCell);
					for (long long cx = cx0; cx <= cx1; ++cx)
					{
						for (long long cz = cz0; cz <= cz1; ++cz)
						{
							SLeadCell& cell = grid[std::make_pair(cx, cz)];
							work += kLeadCellUnits;
							if (cell.searcher > j)
							{
								cell.searcher = j;
								if (searched_b.size() <= j) searched_b.resize(j + 1);
								searched_b[j].push_back(std::make_pair(cx, cz));
							}
							const std::vector<size_t>& list = cell.segments;
							size_t group = (size_t)-1;
							double bound = 0;
							for (std::vector<size_t>::const_iterator it = std::upper_bound(list.begin(), list.end(), from); it != list.end(); ++it)
							{
								if (*it / kLeadGroupSegments != group) { group = *it / kLeadGroupSegments; bound = LeadBoxBound(boxes[group], s); ++work; }
								++work;                                   // every grid entry tested counts, also one passed over
								if (bound > far_best) continue;           // no segment of the group is as near
								double distance, progress;
								LeadNearest(*a, progress_a, segments[*it], s, distance, progress);
								if (distance < far_best || (distance == far_best && *it < far_segment)) { far_best = distance; far_segment = *it; far_progress = progress; }
							}
						}
					}
					if (far_segment < segments.size() && far_best < best_distance) { best_distance = far_best; best_segment = far_segment; best_progress = far_progress; }
				}
				moved = (int)j;
			}
			if (best_progress < previous) best_progress = previous;
			progress_b.push_back(best_progress); segment_b.push_back(best_segment); moved_b.push_back(moved);
			if (searched_b.size() < progress_b.size()) searched_b.resize(progress_b.size());
			if (reached_end && j < first_end) first_end = j;
			units += work; visited += work;
			continue;
		}
		break;
	}
	return Complete();
}

// Per tick i of a: the first time b made a's progress at i minus the first time a made it. The job
// run to its end.
void LeadCurve(const CPath& a, const CPath& b, float tick_seconds, std::vector<float>& out_lead_seconds)
{
	SLeadJob job;
	job.Start(a, b, tick_seconds);
	job.Step((size_t)-1);
	out_lead_seconds = job.Values();
}

}
