// Definitions of core/TasEdProjectile.h. Compiled once per program: by the game module through
// TasEdFrontendUnit.cpp, by a standalone test through its only source file.
//
// The flight of a throw is the frozen world's own simulation of it (design 2026-11-27-tas-physics-prediction, 4.3
// and 6.2): a ghost projectile flies in the physics world as the live one would, and the session keeps its latched
// samples as the record's track. What is left here is reading that track: where the flight starts to move, where it
// first touches something, where it ends and how.

#include <float.h>
#include <math.h>
#include "TasEdProjectile.h"

namespace tased {

namespace projectile_detail {

// _finite, not a comparison: under /fp:fast the compiler may assume that no value is a NaN.
inline bool FlightFinite(float f) { return _finite((double)f) != 0; }
inline bool FlightFinite(const SVec& v) { return FlightFinite(v.x) && FlightFinite(v.y) && FlightFinite(v.z); }

// The ticks from the throw's sample to its fuse (or lifetime) end, ceil(fuse_ms / tick_ms). The quotient is
// lowered by a thousandth first, so that a fuse of a whole number of ticks is not counted one tick long by the
// quotient's rounding. The game module counts a ghost's end the same way (TasEdPhysics.cpp, fuse_ticks).
inline unsigned FuseTicks(unsigned fuse_ms, float tick_ms)
{
	const float q = (float)fuse_ms / tick_ms - 1e-3f;
	return q <= 0.f ? 0u : (unsigned)ceilf(q);
}

}

void BuildFlight(const SThrow& t, const STrack& track, unsigned path_end, SFlight& out)
{
	using namespace projectile_detail;
	out.points.clear();
	out.first_impact = -1;
	out.rests = false;
	out.cut = false;
	out.fuse_uncertain = false;
	const SVec start = { t.pos[0], t.pos[1], t.pos[2] };

	// Point k is the sample t.index + k. Until the ghost is active (pending in the tick of the throw, design 4.3) it
	// stands at the release point; a value that is not finite (never expected) repeats the point before it.
	bool ended = false;
	const size_t n = track.points.size();
	for (size_t k = 0; k < n; ++k)
	{
		const STrackPoint& p = track.points[k];
		SVec pos = (p.flags & kTrackActive) ? p.pos : start;
		// An end point that carries no position of its own (an object found gone) is where the flight was last.
		if (!(p.flags & kTrackActive) && (p.flags & kTrackEnded) && !out.points.empty()) pos = out.points.back();
		if (!FlightFinite(pos)) pos = out.points.empty() ? start : out.points.back();
		out.points.push_back(pos);
		if ((p.flags & kTrackContact) && out.first_impact < 0) out.first_impact = (int)k;
		// A bolt whose shell fell asleep has landed there: the flight ends, though the ghost lies on to its lifetime.
		if (t.kind != kThrowGrenade && (p.flags & kTrackActive) && (p.flags & kTrackAsleep))
		{
			out.rests = true;
			break;
		}
		// The ghost's end: a grenade at its fuse (at rest when it lies asleep there), a bolt at its lifetime unrested.
		if (p.flags & kTrackEnded)
		{
			ended = true;
			out.rests = t.kind == kThrowGrenade && (p.flags & kTrackAsleep) != 0;
			out.fuse_uncertain = (p.flags & kTrackFuseEdge) != 0;
			break;
		}
	}
	const bool from_track = !out.points.empty();
	// A grenade whose track stops before its fuse (the prediction's end) lies at rest when it is asleep there.
	if (from_track && !ended && t.kind == kThrowGrenade && (track.points[out.points.size() - 1].flags & kTrackAsleep)) out.rests = true;
	if (!from_track) out.points.push_back(start);
	const size_t last = out.points.size() - 1;
	out.end_index = last > (size_t)(0xffffffffu - t.index) ? 0xffffffffu : t.index + (unsigned)last;
	// The prediction ended before the projectile did: its track reaches the path's last sample without an end (while
	// a run still grows the path, the flight is under way at its present end, which is the same words).
	out.cut = from_track && !ended && !(out.rests && t.kind != kThrowGrenade) && out.end_index == path_end;
	out.end_pos = out.points.back();
}

}
