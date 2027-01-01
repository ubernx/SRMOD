#pragma once

// The thrown projectiles of a TAS editor session (design 2026-11-27-tas-fire-zoom-prediction, 5): the record of
// one throw of a grenade or a bolt by the actor, as the game module's CMissile::Throw computed it, and its flight
// from the sample that takes the throw to its end (a grenade's explosion, a bolt at rest or at its lifetime), made
// from the track the frozen world simulated (design 2026-11-27-tas-physics-prediction, 6.2). Pure logic: nothing
// of the engine is included. Definitions are in TasEdProjectile.inl.

#include <vector>
#include "TasEdGeometry.h"

namespace tased {

const unsigned kThrowGrenade = 1, kThrowBolt = 2;    // SThrow::kind; mirrors ETasEdThrowKind of the game module (TasEdWorld.h)

// One throw: the fields of the game module's STasEdThrow (TasEdWorld.h) as plain types, plus the sample that
// takes it. index: the sample whose notices carry the grenade or bolt bit (a throw made during tick k lands on
// sample k + 1, as every latched notice does); the first points of its flight are the start, because the shell
// stays at the release point until its activation and its first step (design 2026-11-27-tas-physics-prediction, 4.3).
struct SThrow {
	unsigned kind;                 // kThrowGrenade or kThrowBolt
	char section[32];              // the item's section, NUL-terminated ("grenade_f1", "grenade_rgd5", "bolt")
	float pos[3];                  // start point
	float dir[3];                  // throw direction, normalised
	float force;                   // the throw force used
	float vel[3];                  // initial linear velocity: dir * force + thrower velocity
	float gravity;                 // the physics world's gravity (19.62)
	float air_k;                   // linear air resistance of the shell: 0 grenade, 0.0001 bolt
	float mass, radius;            // of the item's root bone shape, 0 when unknown (the flight then uses defaults)
	float bounce, bounce_vel, friction; unsigned bounceable;   // the shape's game material, 0 when unknown
	unsigned fuse_ms;              // grenade: its destroy time (2500); bolt: its lifetime
	float blast_r, frags_r;        // the explosive's radii of a grenade, 0 for a bolt
	unsigned live;                 // 1 when the world was live (the real projectile flies too)
	unsigned short object_id;      // live: the flying object's id, else 0xffff
	unsigned index;                // the sample that takes the throw
	unsigned ghost;                // the frozen world's ghost projectile that flies it (design 2026-11-27-tas-physics-prediction, 4.3), 0 for none
};

// The flags of one track sample; the same bits as the game module's ETasEdGhostFlag (TasEdWorld.h).
// kTrackFuseEdge (design 2026-12-08-tas-grenade-prediction, N4, N5): on a grenade's Ended sample, its fuse was uncertain
// (live can explode a few ticks earlier or later).
enum { kTrackActive = 1, kTrackContact = 2, kTrackAsleep = 4, kTrackEnded = 8, kTrackFuseEdge = 16 };

// The flown projectile of a throw as the frozen world simulated it (design 2026-11-27-tas-physics-prediction, 6.1): one
// point per sample from the record's sample on, its position and flags (kTrack*).
struct STrackPoint { SVec pos; unsigned flags; };
struct STrack { std::vector<STrackPoint> points; };   // points[k] is the sample t.index + k

// The flight of one throw.
struct SFlight {
	std::vector<SVec> points;      // one per sample from index (the start until the ghost's activation) to the end, inclusive
	int first_impact;              // point index of the first contact, -1 when none
	unsigned end_index;            // the sample index of the end
	bool rests;                    // a bolt came to rest (its end), or a grenade lies at rest at its fuse
	SVec end_pos;
	bool cut;                      // the run ended before the projectile did (design 2026-11-27-tas-physics-prediction, 6.2)
	bool fuse_uncertain;           // the end sample carries kTrackFuseEdge: the explosion tick is uncertain (design 2026-12-08-tas-grenade-prediction, N4)
	SFlight() : first_impact(-1), end_index(0), rests(false), cut(false), fuse_uncertain(false) { end_pos.x = end_pos.y = end_pos.z = 0.f; }
};

// The flight of t from its simulated track (design 2026-11-27-tas-physics-prediction, 6.2): points from the record's
// sample to the track's last sample (the start where the ghost is not active yet), the first impact at the first
// contact flag, a bolt's end where its shell first fell asleep (rests), a grenade's end at the ghost's end (rests when
// it lies asleep there), cut when the track has no end and its last point is path_end, the predicted path's last
// sample: the projectile is still under way where the prediction ends. A track that stops earlier without an end (a
// teardown) ends at its last point, not cut. An empty track gives the start only, not cut. path_end is decided from the
// data alone, so the flight reads the same in every session state (a play or a seek over the finished path included).
// fuse_uncertain is set when the end sample (kTrackEnded) carries kTrackFuseEdge.
void BuildFlight(const SThrow& t, const STrack& track, unsigned path_end, SFlight& out);

// The fuse a grenade has left at the sample p, ms, as the world layer's count shows it (design 2026-12-08-tas-grenade-
// prediction, N4; fixer round 2). A flight that is not cut and ends at most kFuseEndSlackTicks ticks after its fuse ran out
// ends at its explosion: the ticks to its end (at_explosion true). Any other flight counts fuse_ms less the ticks flown, as
// before: a cut flight, and a live grenade's track with tas_editor_predict_grenades 0, which ends when its hidden object is
// destroyed (explode_duration, 3 to 5 s, after the explosion). The slack is the largest cadence (101 ticks at 1000 ms) and
// a margin; a destroy end lies 300 ticks or more after the fuse.
const unsigned kFuseEndSlackTicks = 110;
inline float FuseLeftMs(const SThrow& t, const SFlight& f, unsigned p, float tick_ms, bool* at_explosion)
{
	const float fuse_ticks = tick_ms > 0.f ? (float)t.fuse_ms / tick_ms : 0.f;
	const bool at = !f.cut && f.end_index >= t.index && (float)(f.end_index - t.index) <= fuse_ticks + (float)kFuseEndSlackTicks;
	if (at_explosion) *at_explosion = at;
	return at ? ((float)f.end_index - (float)p) * tick_ms : (float)t.fuse_ms - ((float)p - (float)t.index) * tick_ms;
}

}
