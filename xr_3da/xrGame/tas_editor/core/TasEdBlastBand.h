#pragma once

// The pure rules of the grenade prediction (design 2026-12-08-tas-grenade-prediction, N5, N8, N10): the scheduler cadence of
// a thrown grenade's fake (its fuse is tested only on its scheduled updates), the fuse window, the game's cube test of who
// is in a blast, the stand-in boxes of the actor that CExplosive::ExplosionEffect sees, the effect band, the fragment classes
// and the band of health and stamina a blast adds. No engine types: the game module (tas_editor/TasEdPhysics.cpp,
// tas_editor/TasEdBlast.cpp) feeds it, and xr_3da/tests/tas_blast_band_test.cpp tests it.
//
// The constants marked "T5" are set from task T5's live measurement (the scenario tools/tas_scenarios/pri_nade.py, steps m1
// and m2, on pristart at the editor's pass pace; the numbers are in its docstring); the unit test's expectations follow them.

#include <math.h>
#include "TasEdZoneBand.h"

namespace tased {

// ------------------------------------------------------------------------------------------------ the fake's scheduler (N5)
// The frames of the live trace of a pin pull's end (N5): the spawn request (frame A), the object spawned and taken by the
// item (A + kNadeTakeTicks), the scheduler registration (A + kNadeRegisterTicks), and the frames from the moment live's
// countdown says the exploded object is destroyed to its removal (kNadeRemoveTicks, N6).
const unsigned kNadeTakeTicks     = 1;     // T5: the frozen take on live's path tick in every run (238, 4297); its actor place is the take tick's sample
const unsigned kNadeRegisterTicks = 2;     // T5: the first frozen sched line on live's path tick in every run
const unsigned kNadeRemoveTicks   = 2;     // T5: the frozen 'nade gone' on live's path tick (1024, 1022)
// The fake's place at the take, in the actor's frame (x right, y up, z forward; metres), as the item's Position() gives it
// at the reference pace (every tick rendered: the true run, the editor's pass pace).
const float kNadeHandOffset[3]    = { 0.4784f, 1.3067f, 0.1414f };   // T5: the mean take place of 41 pass-pace runs
// The margin of that place: the pose spread at the reference pace, metres.
const float kNadeHandMargin       = 0.624f;   // T5: largest deviation 0.574 (primain4's strafe-jump wind-up) + 0.05
// The render lag of the editor's fast and real paces, in ticks of the actor's motion (NadeHandMargin).
const float kNadeStaleTicks       = 14.0f;     // T5: largest lag 12.8 ticks (walking, fast pace), rounded up, + 1
// The spread of the camera distance d of a grenade in flight between identical live runs, metres.
// Fixer round 2: the frozen d equals live's to the printed 0.0001 m on every shared in-flight sched tick of 32 live runs
// (T5's fuse step: eight standing throws, pass and real pace); the old margin 0.001 flagged two of them (d 2.0615 and 2.0625).
const float kNadeFlightMargin     = 0.0002f;  // T5 + fixer round 2: the printed resolution 0.0001 + 0.0001
// The camera distance at which the scheduler interval crosses a multiple of 10 ms: 200 x 10 / 970 m.
const float kNadeCadenceStep      = 2.0619f;

// The interval of the fake's next scheduled update for the camera distance d (m), ms: 30 + iFloor(970 x (d / 200)) clamped
// to 30..1000, float math in this order, as the engine's scheduler (xr_3da/xrSheduler.cpp tas_shedule_interval with
// CObject::shedule_Scale; tas_editor/TasEdPhysics.cpp ghost_shedule_interval for the bolt ghosts).
inline unsigned NadeIntervalMs(float d)
{
	const float scale = d / 200.f;
	const int update = 30 + (int)floorf(float(1000 - 30) * scale);
	return update < 30 ? 30u : update > 1000 ? 1000u : (unsigned)update;
}
// The ticks from one scheduled update to the next at the tick length tick_ms: an update runs in the first scheduler pass
// whose clock is greater than its due time.
inline unsigned NadeCadenceTicks(float d, unsigned tick_ms)
{
	return NadeIntervalMs(d) / (tick_ms ? tick_ms : 10u) + 1;
}
// Whether the cadence can differ within margin of d (a cadence step lies between d - margin and d + margin): the fuse
// is then uncertain. False for margin <= 0.
inline bool NadeCadenceEdge(float d, float margin, unsigned tick_ms)
{
	if (!(margin > 0.f)) return false;
	const float lo = d - margin;
	return NadeCadenceTicks(lo > 0.f ? lo : 0.f, tick_ms) != NadeCadenceTicks(d + margin, tick_ms);
}
// The margin of a virtual fake's place: the pose spread plus the render lag of the editor's other paces at the actor's
// speed (m/s) at the take.
inline float NadeHandMargin(float speed, unsigned tick_ms)
{
	return kNadeHandMargin + speed * kNadeStaleTicks * (float)tick_ms / 1000.f;
}
// The last tick of the fuse window E0..E9 (N5): one live update falls in every span of a cadence from E0 on, the cadence
// taken at the larger camera distance of the ghost's last update (d_last) and of E0 (d_now), plus one cadence step (live's
// last update ran on another tick), plus the distance the camera can gain within one interval (rate: how fast the camera
// distance changes, m/s, >= 0).
inline unsigned NadeFuseWindowLast(unsigned e0, float d_last, float d_now, float rate, unsigned tick_ms)
{
	const float dmax = d_last > d_now ? d_last : d_now;
	return e0 + NadeCadenceTicks(dmax + kNadeCadenceStep + rate * (float)NadeIntervalMs(dmax) / 1000.f, tick_ms) - 1;
}

// ------------------------------------------------------------------------------------------------ the held grenade item (design 2026-12-11-tas-cnpp-pipe-climb, A2, A5, A6)
// The grenade item in the actor's hand is itself a scheduled object: its CObject::shedule_Update runs spatial_update(0.05)
// and its UpdateCL spatial_update(0.25). When its Position() differs from its last record (PositionStack.back()) by eps or
// more on an axis, spatial_move puts Position() at the actor's origin (CHudItemObject::use_parent_ai_locations while
// UpdateXForm has not run in the frame); the HUD draw at the frame's end (CMissile::UpdateXForm) puts it back in the hand.
// When the item's own scheduled update falls on the frame the fake missile is taken, the fake is taken where the item is:
// at the actor's origin, or in the hand. This is the pure model of that item: candidate worlds (its place and its record)
// that follow the engine's tests with a certainty, and the take's place. The game module (tas_editor/TasEdPhysics.cpp) feeds
// it, xr_3da/tests/tas_blast_band_test.cpp tests it. The constants are fixed by the design (revision 4, A5); the sway is a
// measured envelope, not a proven bound.

// The engine's two record tests: CObject::shedule_Update's spatial_update(0.05) and CObject::UpdateCL's (0.25).
const float kNadeItemEpsSched     = 0.05f;    // xr_object.cpp base_spu_epsP
const float kNadeItemEpsUpdate    = 0.25f;    // xr_object.cpp base_spu_epsP x 5
// The most candidate worlds a model keeps; more collapse into one (A2). Revision 4: the twin over 18 recorded runs peaked at 4.
const unsigned kNadeItemWorldsMax = 8;
// The envelope of the hand's motion: how much e(t) = the true hand place rendered on tick t less the stand-in of tick t
// changes per tick, in the actor's frame (m a tick). Measured over the settled MS_THREATEN pairs of 9 pass-pace runs (the
// route's pass0 and pass1; pri_nade m2's standing, forward and strafing wind-ups and primain4; X1) at most 0.0262 forward,
// 0.0342 sideways and 0.0229 up (the six true runs of the route: 0.0338, 0.0124, 0.0274 m on world x, y, z, X3); the
// constants are those maxima with a quarter to a third on top.
const float kNadeItemSwayFwd      = 0.035f;   // measured 0.0262 (0.0274 on world z in the true runs)
const float kNadeItemSwayLat      = 0.045f;   // measured 0.0342
const float kNadeItemSwayUp       = 0.030f;   // measured 0.0229
// The ticks after a change of the settle key (A4) before a drawn hand place is steady: measured 41 (X1), 50 taken.
const unsigned kNadeItemSettleTicks = 50;
// A turn or an aim change above this (rad a tick) changes the settle key: no settled pair had one (X1; a turn of 0.53 rad on
// tick 40 moved e by 0.149 m without a change of the old pose key).
const float kNadeItemTurn         = 0.002f;
// The hand's lever: metres of hand motion per rad of heading or aim change between two places (added to the sway).
const float kNadeItemArm          = 1.0f;
// How far the true hand can lie from the stand-in (kNadeHandOffset), m, on world x and z / on y: over every drawn tick of
// the 18 recorded runs at most 1.20, 0.67 and 1.05 m on x, y and z (X1, X3).
const float kNadeItemReachH       = 1.5f;
const float kNadeItemReachV       = 0.9f;
// A drawn item is nearer to the camera than this (m): the largest live d of a drawn item was 1.16 m (A4).
const float kNadeItemHandCam      = 1.5f;

// A place of the item: an exact point (hand false: an actor origin, or a place read from the game) or the hand stand-in of a
// draw (hand true); tick: the frozen tick it belongs to; for a hand place, at that tick's end: steady (A5), yaw (the heading
// of the actor's XFORM) and aim (the torso's yaw less that heading, the torso's pitch).
struct SNadePlace { float p[3]; unsigned tick; bool hand; bool steady; float yaw; float aim[2]; };
// The item's last record (PositionStack.back().vPosition): none (the engine's empty PositionStack: the next test moves),
// unknown, or at a place; the true record lies within slack of that place's true point on every axis.
enum ENadeRecKind { eNadeRecNone, eNadeRecUnknown, eNadeRecAt };
struct SNadeRec { ENadeRecKind kind; SNadePlace at; float slack; };
// A candidate world: the item's Position() as the true run has it before the next frame's scheduler pass (a place, or
// unknown) and its record.
struct SNadeItemWorld { bool pos_known; SNadePlace pos; SNadeRec rec; };
// The model: 1 to kNadeItemWorldsMax candidate worlds.
struct SNadeItemModel { unsigned count; SNadeItemWorld w[kNadeItemWorldsMax]; };
// The take's place (A6): the hand stand-in, the actor's origin, or the hand stand-in with the origin as a second candidate.
enum ENadeTakePlace { eNadeTakeHand, eNadeTakeOrigin, eNadeTakeHandAlt };
// What one world's test read, for the log: the answer, the axis with the largest d less u (-1 where a place or the record is
// unknown or missing), its d and its u (the sway plus the record's slack).
struct SNadeTestWorld { int res; int axis; float d; float u; };

namespace nade_item_detail {
const float kPi = 3.14159265358979f;
inline float Wrap(float a)
{
	while (a > kPi) a -= 2.f * kPi;
	while (a < -kPi) a += 2.f * kPi;
	return a;
}
inline bool SamePlace(const SNadePlace& a, const SNadePlace& b)
{
	return a.hand == b.hand && a.tick == b.tick && a.p[0] == b.p[0] && a.p[1] == b.p[1] && a.p[2] == b.p[2];
}
inline bool SameWorld(const SNadeItemWorld& a, const SNadeItemWorld& b)
{
	if (a.pos_known != b.pos_known) return false;
	if (a.pos_known && !SamePlace(a.pos, b.pos)) return false;
	if (a.rec.kind != b.rec.kind) return false;
	return a.rec.kind != eNadeRecAt || (SamePlace(a.rec.at, b.rec.at) && a.rec.slack == b.rec.slack);
}
// Merges equal worlds (the first of each kept, in order) into model; more than kNadeItemWorldsMax worlds collapse into one:
// its place the common one when every world has the same known place, else unknown; its record unknown. TRUE on a collapse.
inline bool Merge(SNadeItemModel& model, const SNadeItemWorld* in, unsigned n)
{
	SNadeItemWorld out[2 * kNadeItemWorldsMax];
	unsigned m = 0;
	for (unsigned i = 0; i < n; ++i)
	{
		bool dup = false;
		for (unsigned k = 0; k < m && !dup; ++k) dup = SameWorld(out[k], in[i]);
		if (!dup) out[m++] = in[i];
	}
	if (m > kNadeItemWorldsMax)
	{
		bool common = out[0].pos_known;
		for (unsigned k = 1; k < m && common; ++k) common = out[k].pos_known && SamePlace(out[k].pos, out[0].pos);
		SNadeItemWorld c = out[0];
		c.pos_known = common;
		c.rec.kind = eNadeRecUnknown;
		c.rec.slack = 0.f;
		model.count = 1;
		model.w[0] = c;
		return true;
	}
	model.count = m;
	for (unsigned k = 0; k < m; ++k) model.w[k] = out[k];
	return false;
}
}

// How far the true difference of two places can lie from the difference of their model points, per world axis (x, y, z;
// A5). Two exact places: 0. A hand place and an exact one: the reach. Two hand places of the same tick: 0. Two steady hand
// places n <= kNadeItemSettleTicks ticks apart: the envelope per tick in the actor's frame turned into world x and z (the
// larger over the two headings), n x kNadeItemSwayUp on y, plus kNadeItemArm x (the heading's and the aims' change), capped
// at twice the reach. Two hand places otherwise: twice the reach (never decided).
inline void NadePlaceSway(const SNadePlace& a, const SNadePlace& b, float out[3])
{
	if (!a.hand && !b.hand) { out[0] = out[1] = out[2] = 0.f; return; }
	if (a.hand != b.hand) { out[0] = kNadeItemReachH; out[1] = kNadeItemReachV; out[2] = kNadeItemReachH; return; }
	const unsigned n = a.tick > b.tick ? a.tick - b.tick : b.tick - a.tick;
	if (!n) { out[0] = out[1] = out[2] = 0.f; return; }
	const float cap_h = 2.f * kNadeItemReachH, cap_v = 2.f * kNadeItemReachV;
	if (!a.steady || !b.steady || n > kNadeItemSettleTicks) { out[0] = cap_h; out[1] = cap_v; out[2] = cap_h; return; }
	const float f = kNadeItemSwayFwd * (float)n, l = kNadeItemSwayLat * (float)n, u = kNadeItemSwayUp * (float)n;
	const float sa = fabsf(sinf(a.yaw)), ca = fabsf(cosf(a.yaw)), sb = fabsf(sinf(b.yaw)), cb = fabsf(cosf(b.yaw));
	const float xa = f * sa + l * ca, xb = f * sb + l * cb;
	const float za = f * ca + l * sa, zb = f * cb + l * sb;
	const float arm = kNadeItemArm * (fabsf(nade_item_detail::Wrap(a.yaw - b.yaw)) + fabsf(nade_item_detail::Wrap(a.aim[0] - b.aim[0]))
		+ fabsf(a.aim[1] - b.aim[1]));
	const float x = (xa > xb ? xa : xb) + arm, y = u + arm, z = (za > zb ? za : zb) + arm;
	out[0] = x < cap_h ? x : cap_h;
	out[1] = y < cap_v ? y : cap_v;
	out[2] = z < cap_h ? z : cap_h;
}

// The engine's record test on one world with a certainty (A2): 1 moved, 0 not moved, 2 undecided. No record: 1. An unknown
// place or record: 2. Else per axis d = |pos - rec| and u = the sway of the two places plus the record's slack: 1 when
// d >= eps + u on some axis, 0 when d + u < eps on every axis, else 2. With u = 0 it is CObject::spatial_update's rule float
// for float (moved when not Fvector::similar(eps)) and never 2.
inline int NadeItemMoved(const SNadeItemWorld& w, float eps, SNadeTestWorld* detail = 0)
{
	if (detail) { detail->axis = -1; detail->d = 0.f; detail->u = 0.f; }
	int res;
	if (w.rec.kind == eNadeRecNone) res = 1;
	else if (!w.pos_known || w.rec.kind == eNadeRecUnknown) res = 2;
	else
	{
		float s[3];
		NadePlaceSway(w.pos, w.rec.at, s);
		bool moved = false, still = true;
		int axis = 0;
		float best = 0.f, bd = 0.f, bu = 0.f;
		for (int k = 0; k < 3; ++k)
		{
			const float d = fabsf(w.pos.p[k] - w.rec.at.p[k]);
			const float u = s[k] + w.rec.slack;
			if (d >= eps + u) moved = true;
			if (!(d + u < eps)) still = false;
			if (!k || d - u > best) { best = d - u; axis = k; bd = d; bu = u; }
		}
		if (detail) { detail->axis = axis; detail->d = bd; detail->u = bu; }
		res = moved ? 1 : still ? 0 : 2;
	}
	if (detail) detail->res = res;
	return res;
}

// One engine test on every world (A2): eps, the actor's origin of this tick. A moved world (answers 1 and 2): its record the
// place before the test with the slack 0 (unknown when that place is unknown), its place the exact origin. A not-moved world
// (answers 0 and 2): the place stays; the record stays too, unless the place is known and the record unknown or its sway
// plus slack is above eps on some axis: then it becomes the place with the slack eps (the test read "not moved", so the
// true record lies within eps of the true place). Equal worlds merge; more than kNadeItemWorldsMax collapse into one.
// Returns 1 when every world moved, 0 when none did, else 2. per (kNadeItemWorldsMax entries, optional): each world's read,
// in the order of the worlds before the test. collapsed (optional): the worlds collapsed.
inline int NadeItemTest(SNadeItemModel& model, float eps, const float origin[3], unsigned tick, SNadeTestWorld* per = 0, bool* collapsed = 0)
{
	SNadeItemWorld out[2 * kNadeItemWorldsMax];
	unsigned n = 0;
	bool all1 = true, all0 = true;
	SNadePlace o;
	o.p[0] = origin[0]; o.p[1] = origin[1]; o.p[2] = origin[2];
	o.tick = tick; o.hand = false; o.steady = false; o.yaw = 0.f; o.aim[0] = o.aim[1] = 0.f;
	for (unsigned i = 0; i < model.count; ++i)
	{
		const SNadeItemWorld& w = model.w[i];
		SNadeTestWorld detail;
		const int r = NadeItemMoved(w, eps, &detail);
		if (per) per[i] = detail;
		if (r != 1) all1 = false;
		if (r != 0) all0 = false;
		if (r != 0)
		{
			SNadeItemWorld m;
			m.pos_known = true;
			m.pos = o;
			m.rec.slack = 0.f;
			m.rec.at = w.pos;
			m.rec.kind = w.pos_known ? eNadeRecAt : eNadeRecUnknown;
			out[n++] = m;
		}
		if (r != 1)
		{
			SNadeItemWorld k = w;
			if (w.pos_known)
			{
				bool loose = w.rec.kind == eNadeRecUnknown;
				if (w.rec.kind == eNadeRecAt)
				{
					float s[3];
					NadePlaceSway(w.pos, w.rec.at, s);
					for (int a = 0; a < 3; ++a) loose = loose || s[a] + w.rec.slack > eps;
				}
				if (loose)
				{
					k.rec.kind = eNadeRecAt;
					k.rec.at = w.pos;
					k.rec.slack = eps;
				}
			}
			out[n++] = k;
		}
	}
	const bool c = nade_item_detail::Merge(model, out, n);
	if (collapsed) *collapsed = c;
	return all1 ? 1 : all0 ? 0 : 2;
}

// The HUD draw (A2): every world's place becomes the hand place; equal worlds merge.
inline void NadeItemDraw(SNadeItemModel& model, const SNadePlace& hand)
{
	SNadeItemWorld out[kNadeItemWorldsMax];
	for (unsigned i = 0; i < model.count; ++i)
	{
		out[i] = model.w[i];
		out[i].pos_known = true;
		out[i].pos = hand;
	}
	nade_item_detail::Merge(model, out, model.count);
}

// The take's place on tick (A6): the origin when certain and every world's place is the exact origin of this tick (the
// item's update ran on this tick and moved it in every world); the hand when certain and every world's place is the hand
// place drawn on the tick before; else the hand with the origin as a second candidate.
inline ENadeTakePlace NadeItemTake(const SNadeItemModel& model, bool certain, unsigned tick)
{
	if (!certain || !model.count) return eNadeTakeHandAlt;
	bool origin = true, hand = true;
	for (unsigned i = 0; i < model.count; ++i)
	{
		const SNadeItemWorld& w = model.w[i];
		origin = origin && w.pos_known && !w.pos.hand && w.pos.tick == tick;
		hand = hand && w.pos_known && w.pos.hand && w.pos.tick + 1 == tick;
	}
	return origin ? eNadeTakeOrigin : hand ? eNadeTakeHand : eNadeTakeHandAlt;
}

// ------------------------------------------------------------------------------------------------ the blast (N7, N8, N11)
// The order of the wave's batch and the actor's own UpdateCL in a frame, and the actor's queue place when the real query did
// not return it (true: the front of the list, processed last).
const bool kBlastWaveBeforeActor  = true;    // T5: the explosion centre in the actor's frame equal frozen and live in all 30 runs, moving too
const bool kBlastActorLast        = true;    // T5: G10: see pri_nade.py
// The calls of the game's ExplosionEffect whose mean is the predicted effect outside the inner box.
const unsigned kBlastSamples      = 16;
// How far the effect band is widened beyond the smallest and largest call.
const float kBlastEffectMargin    = 0.05f;
// The rays of one ExplosionEffect call (Explosive.cpp TEST_RAYS_PER_OBJECT); the effect is their mean. Fixer round 3: a ray
// whose end point lies behind an obstacle passes little or nothing, and 16 calls (80 rays) can miss that case: live effects
// fell up to 0.13 below the smallest call (fuse dn100 0.7172 against 0.8496, one ray's share 0.17). So the lower end of the
// outside band also allows one ray lost: the largest call over the rays.
const unsigned kBlastRaysPerCall  = 5;
// How far the spatial tree's sphere of the actor can lag behind it (the reach's undecided edge), metres.
const float kBlastReachMargin     = 0.5f;
// The reach of an explosion's camera shake (effExplodeHit within 30 m) plus a metre.
const float kNadeShakeReach       = 31.0f;

// The game's list query (ISpatial_DB::q_sphere calls q_box): an object is in a blast when on every axis its sphere's centre
// lies within blast_r + its radius of the explosion's centre.
inline bool BlastCubeHolds(const float centre[3], const float pos[3], float blast_r, float radius)
{
	const float reach = blast_r + radius;
	for (int k = 0; k < 3; ++k)
	{
		const float d = centre[k] - pos[k];
		if (d > reach || -d > reach) return false;
	}
	return true;
}

// The actor's box as ExplosionEffect sees it (BoundingBox(), from the animated bones) and its centre (Center()), local to
// the actor's XFORM, per stance: an inner box every live box contains, an outer box that contains every live box, each with
// a 0.03 m margin, and the mean of the live centres (T5: 32 standing and 6 crouching live boxes at the pass pace, items F1, none, AK74).
struct SBlastBox { float min[3], max[3]; };
const SBlastBox kBlastActorBoxIn   = { { -0.2967f, 0.0315f, -0.3562f }, { 0.4055f, 1.6872f, 0.4052f } };   // T5
const SBlastBox kBlastActorBoxOut  = { { -0.4176f, -0.0641f, -0.7154f }, { 0.603f, 1.8757f, 0.5543f } };   // T5
const float kBlastActorCentre[3]   = { 0.056f, 0.8891f, -0.0214f };   // T5
const SBlastBox kBlastCrouchBoxIn  = { { -0.2091f, 0.0281f, -0.5213f }, { 0.5041f, 1.1934f, 0.5826f } };   // T5
const SBlastBox kBlastCrouchBoxOut = { { -0.2832f, -0.0527f, -0.6026f }, { 0.6891f, 1.5008f, 0.6641f } };   // T5
const float kBlastCrouchCentre[3]  = { 0.1799f, 0.6448f, 0.0307f };   // T5
// The centre of the standing actor with empty hands (no active item: the arms hang behind, so Center() lies 0.08 m further
// back): the boxes stay the standing ones (they hold the empty-hands boxes), only the hit's direction reads it. Fixer round 2,
// from T5's pass-pace m1/probe lines (the mean of the standing-still runs; CNPP's three live runs lie within 0.04 m of it).
const float kBlastEmptyCentre[3]   = { 0.0441f, 0.8619f, -0.0974f };

// One stance's stand-in: the inner and outer box, their mean box (corner by corner) and the centre.
struct SBlastStandIn { float in_min[3], in_max[3], out_min[3], out_max[3], mean_min[3], mean_max[3], centre[3]; };
namespace blast_detail {
inline SBlastStandIn MakeStandIn(const SBlastBox& in, const SBlastBox& out, const float centre[3])
{
	SBlastStandIn s;
	for (int k = 0; k < 3; ++k)
	{
		s.in_min[k] = in.min[k]; s.in_max[k] = in.max[k];
		s.out_min[k] = out.min[k]; s.out_max[k] = out.max[k];
		s.mean_min[k] = (in.min[k] + out.min[k]) * 0.5f;
		s.mean_max[k] = (in.max[k] + out.max[k]) * 0.5f;
		s.centre[k] = centre[k];
	}
	return s;
}
inline bool InBox(const float lo[3], const float hi[3], const float p[3])
{
	for (int k = 0; k < 3; ++k) if (p[k] < lo[k] || p[k] > hi[k]) return false;
	return true;
}
}
inline const SBlastStandIn& BlastStandIn(bool crouch)
{
	static const SBlastStandIn standing = blast_detail::MakeStandIn(kBlastActorBoxIn, kBlastActorBoxOut, kBlastActorCentre);
	static const SBlastStandIn crouching = blast_detail::MakeStandIn(kBlastCrouchBoxIn, kBlastCrouchBoxOut, kBlastCrouchCentre);
	return crouch ? crouching : standing;
}
// The stand-in with the hands' state: standing with empty hands takes kBlastEmptyCentre (the boxes are the standing ones);
// crouching has one set.
inline const SBlastStandIn& BlastStandIn(bool crouch, bool empty_hands)
{
	static const SBlastStandIn standing_empty = blast_detail::MakeStandIn(kBlastActorBoxIn, kBlastActorBoxOut, kBlastEmptyCentre);
	return !crouch && empty_hands ? standing_empty : BlastStandIn(crouch);
}

// Where the explosion's centre (local, in the actor's frame) lies against the stand-in: inside the inner box (the effect is
// 1 in every live run), outside the outer box (ExplosionEffect's rays in every live run), or between (undecided).
enum EBlastBox { eBlastInside, eBlastOutside, eBlastEdge };
inline EBlastBox BlastBoxClass(const SBlastStandIn& s, const float local[3])
{
	if (blast_detail::InBox(s.in_min, s.in_max, local)) return eBlastInside;
	if (!blast_detail::InBox(s.out_min, s.out_max, local)) return eBlastOutside;
	return eBlastEdge;
}
inline bool BlastMeanBoxHolds(const SBlastStandIn& s, const float local[3])
{
	return blast_detail::InBox(s.mean_min, s.mean_max, local);
}

// The predicted effect and the band live's lies in (N8), from n calls of the game's ExplosionEffect (samples): inside, 1
// exactly; outside, the mean, the band the smallest call less the larger of kBlastEffectMargin and one ray's share (the
// largest call / kBlastRaysPerCall; fixer round 3) to the largest call plus kBlastEffectMargin, the lower end clamped at 0;
// between the boxes, 1 when the mean box contains the centre, else the mean, the band the smallest call to the larger of 1
// and the largest call widened by kBlastEffectMargin. No upper clamp at 1: a ray of ExplosionEffect adds
// sqrt(l_S / max_s) x its pass effect, and l_S / max_s exceeds 1 for a ray across the box's diagonal (live effects up to
// 1.09 measured; fixer round 2).
struct SBlastEffect { float effect, lo, hi; };
inline SBlastEffect BlastEffectBand(EBlastBox cls, bool mean_holds, const float* samples, unsigned n)
{
	SBlastEffect e = { 1.f, 1.f, 1.f };
	if (cls == eBlastInside) return e;
	float sum = 0.f, mn = 0.f, mx = 0.f;
	for (unsigned i = 0; i < n; ++i)
	{
		const float v = samples[i];
		sum += v;
		if (!i || v < mn) mn = v;
		if (!i || v > mx) mx = v;
	}
	const float mean = n ? sum / (float)n : 0.f;
	if (cls == eBlastOutside)
	{
		e.effect = mean;
		const float ray = mx / (float)kBlastRaysPerCall;
		e.lo = mn - (ray > kBlastEffectMargin ? ray : kBlastEffectMargin);
		e.hi = mx + kBlastEffectMargin;
		if (e.lo < 0.f) e.lo = 0.f;
		return e;
	}
	e.effect = mean_holds ? 1.f : mean;
	e.lo = n ? mn : e.effect;
	e.hi = n && mx + kBlastEffectMargin > 1.f ? mx + kBlastEffectMargin : 1.f;
	if (e.lo > e.effect) e.lo = e.effect;
	return e;
}

// A blast's spread added to the electra design's band (N8): the prediction applied p_mid, live some power between p_lo and
// p_hi; per_power is the (negative) health or stamina cost of power 1 measured at the landing. As ZoneBandAdd, without the
// zone's 0.01 cut-off.
inline void BlastBandAdd(SZoneCondBand& b, float p_lo, float p_mid, float p_hi, float health_per_power, float stamina_per_power)
{
	const float d_lo = p_lo - p_mid;
	const float d_hi = p_hi - p_mid;
	const float h1 = health_per_power * d_lo, h2 = health_per_power * d_hi;
	const float t1 = stamina_per_power * d_lo, t2 = stamina_per_power * d_hi;
	b.health_lo  += h1 < h2 ? h1 : h2;
	b.health_hi  += h1 < h2 ? h2 : h1;
	b.stamina_lo += t1 < t2 ? t1 : t2;
	b.stamina_hi += t1 < t2 ? t2 : t1;
}

// ------------------------------------------------------------------------------------------------ tas_grenade_stable (design 2026-12-09-tas-grenade-stable, S5 to S7)
// With the switch tas_grenade_stable 1 the blast of the actor's own explosive on the actor is computed by one rule in the
// true run, the editor's live runs and the frozen prediction (CExplosive::TasStableBlast): no visual box, no Center(), no
// ::Random. These are its pure parts.

// A band of the centre of the actor's box (Center()) in the actor's frame (x right, y up, z forward; metres): the smallest
// and largest centre of the actor's live box per stance, no margin. Measured by task T4 (spec S7 and section 10, pri_nade.py
// step stm): 465 rendered live boxes (pass and real pace, switch 0) of the grenade work and T4; the empty-hands band leaves
// out the four boxes of the throw's follow-through (pri_nade variant twov: the F1 left the hand 43 ticks before the blast).
struct SBlastStableBand { float lo[3], hi[3]; };
const SBlastStableBand kBlastStableBandItem   = { { 0.0254f, 0.8385f, -0.0998f }, { 0.1029f, 0.9494f, 0.1068f } };    // standing, an item in the hands
const SBlastStableBand kBlastStableBandEmpty  = { { 0.0124f, 0.8034f, -0.1251f }, { 0.0460f, 0.9014f, -0.0750f } };   // standing, empty hands
const SBlastStableBand kBlastStableBandCrouch = { { 0.1405f, 0.6074f, 0.0307f }, { 0.2082f, 0.7241f, 0.0308f } };     // crouching (one set)

// The band of a stance (S5: crouch = mcCrouch without mcClimb; a ladder takes the standing set; empty hands = no active item).
inline const SBlastStableBand& BlastStableBand(bool crouch, bool empty_hands)
{
	if (crouch) return kBlastStableBandCrouch;
	return empty_hands ? kBlastStableBandEmpty : kBlastStableBandItem;
}

// true: the steepest direction of the band (the default, the highest launch); false: the band's middle, an average vanilla
// direction (spec Q4).
const bool kBlastStableSteepest = true;

// The stable centre in the actor's frame (S7). e: the explosion's place in the actor's frame. With steepest: the point of the
// band whose hit direction (out - e + (0, up, 0)) has the largest elevation whenever that direction points up: y the band's
// top, x and z the band's point nearest to e (an explosion right under the band gives a vertical hit). For an explosion more
// than about 1 m above the centre vanilla's own direction is not a number (spec section 4), so no other case exists.
// Without steepest: the band's middle on all three axes.
inline void BlastStableCentre(const SBlastStableBand& band, const float e[3], bool steepest, float out[3])
{
	if (!steepest)
	{
		for (int k = 0; k < 3; ++k) out[k] = (band.lo[k] + band.hi[k]) * 0.5f;
		return;
	}
	out[1] = band.hi[1];
	for (int k = 0; k < 3; k += 2)
		out[k] = e[k] < band.lo[k] ? band.lo[k] : e[k] > band.hi[k] ? band.hi[k] : e[k];
}

// The effect is rounded down to a multiple of 1 / kBlastStableSteps, so that an input that differs in its last bit cannot
// move the hit (S6); kBlastStableEffectCap above 0 limits it (0: no cap, the strongest roll, spec Q1's default; Q1's other
// answer is 1.0).
const unsigned kBlastStableSteps = 1024;
const float kBlastStableEffectCap = 0.f;
inline float BlastStableQuantise(float effect)
{
	if (!(effect > 0.f)) return 0.f;
	float q = floorf(effect * (float)kBlastStableSteps) / (float)kBlastStableSteps;
	if (q > kBlastStableEffectCap && kBlastStableEffectCap > 0.f) q = kBlastStableEffectCap;
	return q;
}

// One of the 27 points of the grid (S6): offsets -1, 0, +1 times the half size on each axis, index 0..26 with x the fastest
// (index % 3), then y ((index / 3) % 3), then z (index / 9). Index 13 is the centre, 0 and 26 opposite corners. Used for the
// explosion cube's source points (world axes, as GetRayExplosionSourcePos spans it) and the box's end points (actor's frame).
inline void BlastStableGridPoint(unsigned index, const float half[3], float out[3])
{
	out[0] = (float)((int)(index % 3) - 1) * half[0];
	out[1] = (float)((int)((index / 3) % 3) - 1) * half[1];
	out[2] = (float)((int)(index / 9) - 1) * half[2];
}

// The direction term of CExplosive::ExplosionEffect for one ray, in its own order: V = the product of the box's half extents,
// max_s = V / the smallest half extent, l_S = V x (|u.x| / half.x + |u.y| / half.y + |u.z| / half.z); sqrt(l_S / max_s).
// u: the unit ray direction in the box's frame. 1 along the axis of the smallest half extent; at most
// G = sqrt(|A| / max A), A = (hy hz, hx hz, hx hy), for u along A.
inline float BlastStableRayShare(const float half[3], const float u[3])
{
	const float V = half[0] * half[1] * half[2];
	const float mn = half[0] < half[1] ? (half[0] < half[2] ? half[0] : half[2]) : (half[1] < half[2] ? half[1] : half[2]);
	const float max_s = V / mn;
	const float l_S = V * (fabsf(u[0]) / half[0] + fabsf(u[1]) / half[1] + fabsf(u[2]) / half[2]);
	return sqrtf(l_S / max_s);
}

// Round 2 ruling 1 (S6): the explosion's place (local, in the actor's frame) lies in the inner box of the stance's stand-in
// (BlastStandIn(crouch, empty_hands)), edges included: the stable effect is 1 exactly. The same test as BlastBoxClass's
// eBlastInside; a place between the inner and the mean box is not inside (the rays decide there).
inline bool BlastStableInside(bool crouch, bool empty_hands, const float local[3])
{
	const SBlastStandIn& s = BlastStandIn(crouch, empty_hands);
	return blast_detail::InBox(s.in_min, s.in_max, local);
}

// ------------------------------------------------------------------------------------------------ fragments (N10)
// The actor's area a fragment can hit, m^2; the distance within which a fragment skips its thrower (PARENT_IGNORE_DIST,
// counted at each 33 ms step's start); the distance beyond which one bounce can bring a fragment back to the thrower
// (3 x cos 30 degrees).
const float kFragActorArea  = 0.9f;
const float kFragIgnoreDist = 3.0f;
const float kFragBounceDist = 2.6f;

// None: beyond frags_r. Direct: the straight-flight distance <= d <= frags_r (an estimate of a direct hit). Bounce: kFragBounceDist
// <= d < the straight-flight distance (only a fragment that bounced). Bounce2: nearer (two or more bounces).
enum EFragClass { eFragNone, eFragDirect, eFragBounce, eFragBounce2 };
// The distance a fragment has flown straight when its thrower is no longer skipped: whole steps of speed x step_s
// (fragment_speed, [bullet_manager] time_step in seconds) until 3 m are counted (RGD5 6.6 m, F1 3.3 m).
inline float FragStraightDist(float speed, float step_s)
{
	const float step = speed * step_s;
	if (!(step > 0.f)) return kFragIgnoreDist;
	return step * ceilf(kFragIgnoreDist / step);
}
inline EFragClass FragClass(float d, float frags_r, float speed, float step_s)
{
	if (d > frags_r) return eFragNone;
	if (d >= FragStraightDist(speed, step_s)) return eFragDirect;
	if (d >= kFragBounceDist) return eFragBounce;
	return eFragBounce2;
}
// The estimate of a direct hit by one of frags fragments at the distance d, permille: 1 - (1 - A / (4 pi d^2))^frags with
// A = kFragActorArea; no line-of-sight test, bounces not counted.
inline unsigned FragHitPermille(float d, unsigned frags)
{
	const double share = d > 0.f ? (double)kFragActorArea / (4.0 * 3.14159265358979 * (double)d * (double)d) : 1.0;
	if (share >= 1.0) return frags ? 1000u : 0u;
	const double p = 1.0 - pow(1.0 - share, (double)frags);
	const unsigned permille = (unsigned)(p * 1000.0 + 0.5);
	return permille > 1000u ? 1000u : permille;
}

}
