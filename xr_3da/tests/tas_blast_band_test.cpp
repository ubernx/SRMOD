// Standalone unit test for core/TasEdBlastBand.h (design 2026-12-08-tas-grenade-prediction, section 4; not part of any
// vcxproj). Build as the zone band test is built (no extra flags):
//   cmd //c "xr_3da\\tests\\build_test.bat tas_blast_band_test" && intermediate/tas_tests_bin/tas_blast_band_test.exe
// The constants marked "T5" in the header come from T5's live measurement; the expectations that read them (the stand-in
// boxes, the hand margin) follow them.
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include "core/TasEdBlastBand.h"

static int g_fail = 0;

static void check(bool ok, const char* what)
{
	printf("%s: %s\n", ok ? "ok" : "FAIL", what);
	if (!ok) g_fail = 1;
}

static bool near(double a, double b, double eps)
{
	const double d = a - b;
	return d <= eps && -d <= eps;
}

// ------------------------------------------------------------------------------------------------ the held grenade item
// (design 2026-12-11-tas-cnpp-pipe-climb, A2, A5, A6; section 6's unit cases and scripted sequences)
namespace item {
using namespace tased;

SNadePlace Exact(float x, float y, float z, unsigned tick)
{
	SNadePlace p;
	p.p[0] = x; p.p[1] = y; p.p[2] = z;
	p.tick = tick; p.hand = false; p.steady = false; p.yaw = 0.f; p.aim[0] = p.aim[1] = 0.f;
	return p;
}
SNadePlace Hand(float x, float y, float z, unsigned tick, bool steady, float yaw, float aim0 = 0.f, float aim1 = 0.f)
{
	SNadePlace p = Exact(x, y, z, tick);
	p.hand = true; p.steady = steady; p.yaw = yaw; p.aim[0] = aim0; p.aim[1] = aim1;
	return p;
}
SNadeRec RecNone() { SNadeRec r; r.kind = eNadeRecNone; r.at = Exact(0.f, 0.f, 0.f, 0); r.slack = 0.f; return r; }
SNadeRec RecUnknown() { SNadeRec r = RecNone(); r.kind = eNadeRecUnknown; return r; }
SNadeRec RecAt(const SNadePlace& at, float slack) { SNadeRec r; r.kind = eNadeRecAt; r.at = at; r.slack = slack; return r; }
SNadeItemWorld World(const SNadePlace& pos, const SNadeRec& rec) { SNadeItemWorld w; w.pos_known = true; w.pos = pos; w.rec = rec; return w; }
SNadeItemWorld WorldUnknown(const SNadeRec& rec) { SNadeItemWorld w; w.pos_known = false; w.pos = Exact(0.f, 0.f, 0.f, 0); w.rec = rec; return w; }
SNadeItemModel Model(const SNadeItemWorld& w) { SNadeItemModel m; m.count = 1; m.w[0] = w; return m; }

// The stand-in of a synthetic run (synth.py's standin()): the actor's origin plus kNadeHandOffset turned by the heading
// (forward (sin yaw, 0, cos yaw), right (cos yaw, 0, -sin yaw)).
void StandIn(const float o[3], float yaw, float out[3])
{
	out[0] = o[0] + kNadeHandOffset[0] * cosf(yaw) + kNadeHandOffset[2] * sinf(yaw);
	out[1] = o[1] + kNadeHandOffset[1];
	out[2] = o[2] - kNadeHandOffset[0] * sinf(yaw) + kNadeHandOffset[2] * cosf(yaw);
}

// A synthetic run (synth.py's run()): the actor moves at v m/s along the heading yaw from tick 0 (ticks of 10 ms, counted
// from kBase so that the start place can lie one tick before); the item's scheduled update (S) on s_first and every 4
// ticks after it, its UpdateCL (U) and the draw (R) on every tick, in the frame's order S, the take, U, R. A place drawn on
// tick t is steady unless the settle key changed on key_change <= t less than kNadeItemSettleTicks ticks before (also a
// turn of 0.01 rad from turn_at on, which changes the key there), or the item's state is not MS_THREATEN (3), or the
// movement state holds a bit other than mcFwd and mcSprint (0x1001). No draws from hide_at on. start: 0 a known hand place
// (of the tick before) and an unknown record, 1 place and record unknown. takes[t - kBase] receives the take's place read on
// tick t (as certain).
const unsigned kBase = 1000;
struct SRun
{
	float v, yaw; unsigned ticks, s_first; int start; int key_change, turn_at, state; unsigned ms; int hide_at;
	SRun(float v_, float yaw_, unsigned ticks_) : v(v_), yaw(yaw_), ticks(ticks_), s_first(0), start(0), key_change(-100000), turn_at(-1), state(3), ms(0x1001), hide_at(-1) {}
};
void Origin(const SRun& r, int t, float out[3])
{
	out[0] = r.v * 0.01f * (float)t * sinf(r.yaw);
	out[1] = 0.f;
	out[2] = r.v * 0.01f * (float)t * cosf(r.yaw);
}
SNadePlace Drawn(const SRun& r, int t)
{
	int settle = t - r.key_change;
	const bool turned = r.turn_at >= 0 && t >= r.turn_at;
	if (turned && t - r.turn_at < settle) settle = t - r.turn_at;
	const float yaw = r.yaw + (turned ? 0.01f : 0.f);
	float o[3], s[3];
	Origin(r, t, o);
	StandIn(o, yaw, s);
	const bool steady = settle >= (int)kNadeItemSettleTicks && r.state == 3 && (r.ms & ~0x1001u) == 0;
	return Hand(s[0], s[1], s[2], (unsigned)((int)kBase + t), steady, yaw);
}
void Run(const SRun& r, ENadeTakePlace* takes, SNadeItemModel* end = 0)
{
	SNadeItemModel m = r.start == 0 ? Model(World(Drawn(r, -1), RecUnknown())) : Model(WorldUnknown(RecUnknown()));
	for (int t = 0; t < (int)r.ticks; ++t)
	{
		float o[3];
		Origin(r, t, o);
		const unsigned tick = kBase + (unsigned)t;
		if (t >= (int)r.s_first && (t - (int)r.s_first) % 4 == 0)
			NadeItemTest(m, kNadeItemEpsSched, o, tick);
		takes[t] = NadeItemTake(m, true, tick);
		NadeItemTest(m, kNadeItemEpsUpdate, o, tick);
		if (r.hide_at < 0 || t < r.hide_at)
			NadeItemDraw(m, Drawn(r, t));
	}
	if (end) *end = m;
}
const char* TakeName(ENadeTakePlace p) { return p == eNadeTakeOrigin ? "origin" : p == eNadeTakeHand ? "hand" : "hand_alt"; }
}

int main()
{
	using namespace tased;

	// The scheduler interval: 30 + iFloor(970 x (d / 200)) clamped to 30..1000, in float.
	check(NadeIntervalMs(0.f) == 30 && NadeIntervalMs(-1.f) == 30, "at the camera (and below 0): 30 ms");
	check(NadeIntervalMs(2.06f) == 39 && NadeIntervalMs(2.0619f) == 40, "the first 10 ms step lies at 2.0619 m");
	check(NadeIntervalMs(10.f) == 78, "10 m: 30 + floor(48.5)");
	check(NadeIntervalMs(200.f) == 1000 && NadeIntervalMs(300.f) == 1000, "at and beyond 200 m: 1000 ms");
	{
		// The float order: the quotient first, then the product (970 x 0.0103095 is 10.0002, not below 10).
		const float d = 2.0619f;
		const float scale = d / 200.f;
		check(NadeIntervalMs(d) == (unsigned)(30 + (int)floorf(970.f * scale)), "the float order of the engine");
	}

	// The cadence at a 10 ms tick: interval / 10 + 1 ticks; 4 within 2.06 m, a step every 2.0619 m.
	check(NadeCadenceTicks(0.f, 10) == 4 && NadeCadenceTicks(2.06f, 10) == 4, "4 ticks within 2.06 m");
	check(NadeCadenceTicks(2.0619f, 10) == 5 && NadeCadenceTicks(4.1f, 10) == 5 && NadeCadenceTicks(4.1239f, 10) == 6, "a step every 2.0619 m");
	check(NadeCadenceTicks(0.f, 0) == 4, "a tick length of 0 counts as 10 ms");
	check(NadeCadenceTicks(200.f, 10) == 101, "1000 ms: 101 ticks");
	// The edge rule: a cadence step within the margin.
	check(NadeCadenceEdge(2.f, 0.1f, 10) && NadeCadenceEdge(2.1f, 0.05f, 10), "a step within the margin is an edge");
	check(!NadeCadenceEdge(1.f, 0.1f, 10) && !NadeCadenceEdge(3.f, 0.5f, 10), "no step within the margin");
	check(!NadeCadenceEdge(2.06f, 0.f, 10) && !NadeCadenceEdge(2.06f, -1.f, 10), "margin 0 or below: never an edge");
	check(NadeCadenceEdge(0.05f, 0.1f, 10) == false, "near the camera the lower end clamps at 0");
	check(kNadeCadenceStep == 2.0619f, "the cadence step");
	// The in-flight margin (fixer round 2): d 2.0615 and 2.0625 at the 2.0619 m step are certain, 2.0618 is not.
	check(!NadeCadenceEdge(2.0615f, kNadeFlightMargin, 10) && !NadeCadenceEdge(2.0625f, kNadeFlightMargin, 10) && NadeCadenceEdge(2.0618f, kNadeFlightMargin, 10),
		"the flight margin 0.0002");

	// The hand margin: the pose spread, plus the render lag at the actor's speed.
	check(near(NadeHandMargin(0.f, 10), kNadeHandMargin, 1e-7), "standing still: the pose spread alone");
	check(near(NadeHandMargin(5.f, 10), kNadeHandMargin + 5.0 * kNadeStaleTicks * 0.01, 1e-6), "moving: plus speed x stale ticks x tick");
	check(near(NadeHandMargin(5.f, 10), 1.324, 1e-5), "T5: 0.624 + 5 x 14 x 0.01 = 1.324");

	// The fuse window's last tick: the cadence at the larger distance plus a step plus the distance gained in one interval.
	check(NadeFuseWindowLast(1000, 1.f, 0.5f, 0.f, 10) == 1004, "near: cadence at 3.0619 m is 5 ticks: E0 .. E0 + 4");
	check(NadeFuseWindowLast(1000, 0.5f, 1.f, 0.f, 10) == 1004, "the larger of the two distances");
	check(NadeFuseWindowLast(1000, 1.f, 0.5f, 10.f, 10) == 1004, "10 m/s over 34 ms: 0.34 m more, still 5 ticks");
	check(NadeFuseWindowLast(1000, 1.f, 0.5f, 100.f, 10) == 1006, "100 m/s over 34 ms: 3.4 m more, 7 ticks");
	check(NadeFuseWindowLast(1000, 20.5f, 20.f, 0.f, 10) == 1013 && NadeCadenceTicks(22.5619f, 10) == 14, "far: 22.56 m, 139 ms, 14 ticks");

	// The game's cube test: every axis on its own, the diagonal inside the cube.
	{
		const float c[3] = { 0.f, 0.f, 0.f };
		const float px[3] = { 9.f, 0.f, 0.f }, py[3] = { 0.f, -9.f, 0.f }, pz[3] = { 0.f, 0.f, 9.f };
		const float qx[3] = { 9.3f, 0.f, 0.f }, qy[3] = { 0.f, -9.3f, 0.f }, qz[3] = { 0.f, 0.f, 9.3f };
		const float diag[3] = { 9.f, 9.f, -9.f };
		check(BlastCubeHolds(c, px, 8.f, 1.2f) && BlastCubeHolds(c, py, 8.f, 1.2f) && BlastCubeHolds(c, pz, 8.f, 1.2f), "9 m on one axis: inside 8 + 1.2");
		check(!BlastCubeHolds(c, qx, 8.f, 1.2f) && !BlastCubeHolds(c, qy, 8.f, 1.2f) && !BlastCubeHolds(c, qz, 8.f, 1.2f), "9.3 m on one axis: outside");
		check(BlastCubeHolds(c, diag, 8.f, 1.2f), "the cube's corner (15.6 m away) is inside");
		const float pri[3] = { 0.f, 0.f, 11.95f };
		check(!BlastCubeHolds(c, pri, 8.f, 1.30f + kBlastReachMargin), "primain4: 11.95 m along z against 8 + 1.30 + 0.5");
	}

	// The stand-in boxes, both stances: the mean box is the mean of the inner and outer box, corner by corner.
	{
		const SBlastStandIn& st = BlastStandIn(false);
		const SBlastStandIn& cr = BlastStandIn(true);
		bool mean_ok = true;
		for (int k = 0; k < 3; ++k)
		{
			mean_ok = mean_ok && st.mean_min[k] == (st.in_min[k] + st.out_min[k]) * 0.5f && st.mean_max[k] == (st.in_max[k] + st.out_max[k]) * 0.5f;
			mean_ok = mean_ok && cr.mean_min[k] == (cr.in_min[k] + cr.out_min[k]) * 0.5f && cr.mean_max[k] == (cr.in_max[k] + cr.out_max[k]) * 0.5f;
			mean_ok = mean_ok && st.in_min[k] >= st.out_min[k] && st.in_max[k] <= st.out_max[k] && cr.in_min[k] >= cr.out_min[k] && cr.in_max[k] <= cr.out_max[k];
		}
		check(mean_ok, "the mean boxes; the inner box inside the outer one");
		check(st.in_max[1] == kBlastActorBoxIn.max[1] && cr.in_max[1] == kBlastCrouchBoxIn.max[1] && st.centre[1] == kBlastActorCentre[1] && cr.centre[1] == kBlastCrouchCentre[1],
			"each stance has its own boxes and centre");
		check(&BlastStandIn(false) == &st && &BlastStandIn(true) == &cr, "one stand-in per stance");
		const SBlastStandIn& em = BlastStandIn(false, true);
		check(&BlastStandIn(true, true) == &cr && &BlastStandIn(false, false) == &st && &em != &st, "empty hands: its own standing set, crouching unchanged");
		check(em.centre[2] == kBlastEmptyCentre[2] && em.centre[1] == kBlastEmptyCentre[1] && em.in_min[0] == st.in_min[0] && em.out_max[2] == st.out_max[2]
			&& em.mean_max[1] == st.mean_max[1], "empty hands: the standing boxes with the empty-hands centre");
		const float centre_st[3] = { 0.f, 1.f, 0.f }, edge_st[3] = { 0.45f, 1.f, 0.f }, edge_out[3] = { 0.55f, 1.f, 0.f }, far_st[3] = { 0.65f, 1.f, 0.f };
		const float feet[3] = { 0.f, 0.f, 0.f }, below[3] = { 0.f, -0.2f, 0.f };
		check(BlastBoxClass(st, centre_st) == eBlastInside && BlastBoxClass(st, edge_st) == eBlastEdge && BlastBoxClass(st, far_st) == eBlastOutside, "standing: inside, edge, outside");
		check(BlastMeanBoxHolds(st, edge_st) && !BlastMeanBoxHolds(st, edge_out) && BlastBoxClass(st, edge_out) == eBlastEdge, "standing: the mean box at x 0.504");
		const float sole[3] = { 0.f, -0.05f, 0.f };
		check(BlastBoxClass(st, feet) == eBlastEdge && BlastMeanBoxHolds(st, feet) && BlastBoxClass(st, sole) == eBlastEdge && !BlastMeanBoxHolds(st, sole)
			&& BlastBoxClass(st, below) == eBlastOutside, "standing: a grenade at the feet");
		const float head_cr[3] = { 0.f, 1.25f, 0.f }, over_cr[3] = { 0.f, 1.42f, 0.f }, top_cr[3] = { 0.f, 1.55f, 0.f };
		check(BlastBoxClass(st, head_cr) == eBlastInside && BlastBoxClass(cr, head_cr) == eBlastEdge && BlastMeanBoxHolds(cr, head_cr), "crouching: 1.25 m is between the boxes, in the mean box");
		check(BlastBoxClass(cr, over_cr) == eBlastEdge && !BlastMeanBoxHolds(cr, over_cr) && BlastBoxClass(cr, top_cr) == eBlastOutside, "crouching: above the mean box at 1.347, outside at 1.501");
	}

	// The effect band.
	{
		SBlastEffect e = BlastEffectBand(eBlastInside, false, 0, 0);
		check(e.effect == 1.f && e.lo == 1.f && e.hi == 1.f, "inside: 1, exact");
		const float s1[3] = { 0.2f, 0.3f, 0.4f };
		e = BlastEffectBand(eBlastOutside, false, s1, 3);
		check(near(e.effect, 0.3, 1e-6) && near(e.lo, 0.12, 1e-6) && near(e.hi, 0.45, 1e-6), "outside: the mean, min - one ray's share (max / 5) .. max + 0.05");
		const float s8[2] = { 0.1f, 0.2f };
		e = BlastEffectBand(eBlastOutside, false, s8, 2);
		check(near(e.lo, 0.05, 1e-6) && near(e.hi, 0.25, 1e-6), "outside: min - 0.05 when one ray's share is smaller (fixer round 3)");
		const float s9[2] = { 0.8496f, 0.9094f };
		e = BlastEffectBand(eBlastOutside, false, s9, 2);
		check(e.lo < 0.7172f, "outside: one ray lost stays in the band (fuse dn100 pass1, live 0.7172; fixer round 3)");
		const float s2[2] = { 0.01f, 0.02f }, s3[2] = { 0.97f, 1.f };
		e = BlastEffectBand(eBlastOutside, false, s2, 2);
		check(e.lo == 0.f && near(e.hi, 0.07, 1e-6) && near(e.effect, 0.015, 1e-6), "outside: the band clamps at 0");
		e = BlastEffectBand(eBlastOutside, false, s3, 2);
		check(near(e.hi, 1.05, 1e-6) && near(e.lo, 0.77, 1e-6), "outside: no clamp at 1 (fixer round 2)");
		const float s5[3] = { 0.98f, 1.02f, 1.06f };
		e = BlastEffectBand(eBlastOutside, false, s5, 3);
		check(near(e.effect, 1.02, 1e-6) && near(e.lo, 0.768, 1e-6) && near(e.hi, 1.11, 1e-6) && e.effect <= e.hi, "outside: calls above 1 (diagonal rays) keep the effect in the band");
		const float s4[2] = { 0.5f, 0.8f };
		e = BlastEffectBand(eBlastEdge, true, s4, 2);
		check(e.effect == 1.f && near(e.lo, 0.5, 1e-6) && e.hi == 1.f, "edge in the mean box: 1, the smallest call to 1");
		e = BlastEffectBand(eBlastEdge, false, s4, 2);
		check(near(e.effect, 0.65, 1e-6) && near(e.lo, 0.5, 1e-6) && e.hi == 1.f, "edge outside the mean box: the mean, the smallest call to 1");
		e = BlastEffectBand(eBlastEdge, true, 0, 0);
		check(e.effect == 1.f && e.lo == 1.f && e.hi == 1.f, "edge without calls: 1");
		const float s6[2] = { 0.9f, 1.04f };
		e = BlastEffectBand(eBlastEdge, false, s6, 2);
		check(near(e.effect, 0.97, 1e-6) && near(e.lo, 0.9, 1e-6) && near(e.hi, 1.09, 1e-6), "edge: a call above 1 widens the band beyond 1");
		const float s7[2] = { 1.02f, 1.04f };
		e = BlastEffectBand(eBlastEdge, true, s7, 2);
		check(e.effect == 1.f && e.lo == 1.f && near(e.hi, 1.09, 1e-6), "edge in the mean box with calls above 1: the band holds 1");
		check(kBlastSamples == 16 && kBlastEffectMargin == 0.05f && kBlastRaysPerCall == 5, "16 calls, margin 0.05, 5 rays a call");
	}

	// BlastBandAdd: as ZoneBandAdd, without the zone's 0.01 cut-off.
	{
		SZoneCondBand b = { 0.f, 0.f, 0.f, 0.f };
		BlastBandAdd(b, 1.2f, 1.4f, 1.5f, -0.1f, -0.01f);
		check(near(b.health_lo, -0.01, 1e-6) && near(b.health_hi, 0.02, 1e-6), "health: the weaker blast costs less, the stronger more");
		check(near(b.stamina_lo, -0.001, 1e-6) && near(b.stamina_hi, 0.002, 1e-6), "stamina likewise");
		SZoneCondBand small = { 0.f, 0.f, 0.f, 0.f }, zone = small;
		BlastBandAdd(small, 0.002f, 0.005f, 0.008f, -1.f, -0.1f);
		const SZoneStrike st = { 0.002f, 0.005f, 0.008f };
		ZoneBandAdd(zone, st, -1.f, -0.1f);
		check(near(small.health_lo, -0.003, 1e-6) && near(small.health_hi, 0.003, 1e-6) && ZoneBandEmpty(zone), "below 0.01: a blast still counts, a zone strike does not");
		BlastBandAdd(b, 1.f, 1.f, 1.f, -0.1f, -0.01f);
		check(near(b.health_lo, -0.01, 1e-6) && near(b.health_hi, 0.02, 1e-6), "an exact blast adds nothing");
	}

	// Fragments: RGD5 (frags_r 15, fragment_speed 200) and F1 (frags_r 20, fragment_speed 50), steps of 33 ms.
	{
		const float step = 0.033f;
		check(near(FragStraightDist(200.f, step), 6.6, 1e-4) && near(FragStraightDist(50.f, step), 3.3, 1e-4), "straight flight: 6.6 m RGD5, 3.3 m F1");
		check(FragStraightDist(0.f, step) == kFragIgnoreDist, "no speed: the ignore distance");
		const float d[9] = { 1.4f, 2.5f, 2.7f, 3.2f, 3.4f, 6.5f, 6.7f, 15.1f, 20.1f };
		const EFragClass rgd5[9] = { eFragBounce2, eFragBounce2, eFragBounce, eFragBounce, eFragBounce, eFragBounce, eFragDirect, eFragNone, eFragNone };
		const EFragClass f1[9] = { eFragBounce2, eFragBounce2, eFragBounce, eFragBounce, eFragDirect, eFragDirect, eFragDirect, eFragDirect, eFragNone };
		bool ok_r = true, ok_f = true;
		for (int i = 0; i < 9; ++i)
		{
			ok_r = ok_r && FragClass(d[i], 15.f, 200.f, step) == rgd5[i];
			ok_f = ok_f && FragClass(d[i], 20.f, 50.f, step) == f1[i];
		}
		check(ok_r, "RGD5 classes at 1.4 .. 20.1 m");
		check(ok_f, "F1 classes at 1.4 .. 20.1 m");
		const unsigned want[9] = { 360, 129, 112, 81, 72, 20, 19, 4, 2 };
		bool ok_p = true;
		for (int i = 0; i < 9; ++i) ok_p = ok_p && FragHitPermille(d[i], 12) == want[i];
		check(ok_p, "the direct-hit estimate, 12 fragments, permille");
		check(FragHitPermille(0.3f, 12) == 1000 && FragHitPermille(0.2f, 12) == 1000 && FragHitPermille(5.f, 0) == 0, "very near: 1000; no fragments: 0");
		check(kFragActorArea == 0.9f && kFragIgnoreDist == 3.f && kFragBounceDist == 2.6f, "the fragment constants");
	}

	// tas_grenade_stable (design 2026-12-09-tas-grenade-stable, S5 to S7): the band per stance.
	check(&BlastStableBand(true, false) == &kBlastStableBandCrouch && &BlastStableBand(true, true) == &kBlastStableBandCrouch, "stable band: crouching has one set");
	check(&BlastStableBand(false, true) == &kBlastStableBandEmpty && &BlastStableBand(false, false) == &kBlastStableBandItem, "stable band: standing, empty hands or an item");
	check(kBlastStableSteepest, "stable centre: the steepest direction is the default (Q4)");
	{
		const SBlastStableBand& b = kBlastStableBandItem;
		float out[3];
		const float front[3] = { 0.05f, 0.2f, 1.0f };
		BlastStableCentre(b, front, true, out);
		check(out[0] == 0.05f && out[1] == b.hi[1] && out[2] == b.hi[2], "stable centre: an explosion in front, the band's top and front, x as e's");
		const float behind[3] = { 0.05f, 0.2f, -1.0f };
		BlastStableCentre(b, behind, true, out);
		check(out[0] == 0.05f && out[1] == b.hi[1] && out[2] == b.lo[2], "stable centre: behind, the band's back");
		const float beside[3] = { 1.0f, 0.2f, 0.0f };
		BlastStableCentre(b, beside, true, out);
		check(out[0] == b.hi[0] && out[1] == b.hi[1] && out[2] == 0.0f, "stable centre: beside, the band's side, z as e's");
		const float left[3] = { -1.0f, 0.2f, 0.0f };
		BlastStableCentre(b, left, true, out);
		check(out[0] == b.lo[0] && out[2] == 0.0f, "stable centre: the other side");
		const float under[3] = { 0.06f, -0.5f, 0.01f };
		BlastStableCentre(b, under, true, out);
		check(out[0] == under[0] && out[2] == under[2] && out[1] == b.hi[1], "stable centre: right under the band, a vertical hit");
		const float above[3] = { -1.0f, b.hi[1] + 2.0f, 1.0f };
		BlastStableCentre(b, above, true, out);
		check(out[0] == b.lo[0] && out[1] == b.hi[1] && out[2] == b.hi[2], "stable centre: 2 m above the band, still the nearest point and the top");
		bool mid = true;
		const float* es[4] = { front, behind, under, above };
		for (int i = 0; i < 4; ++i)
		{
			BlastStableCentre(b, es[i], false, out);
			for (int k = 0; k < 3; ++k) mid = mid && out[k] == (b.lo[k] + b.hi[k]) * 0.5f;
		}
		check(mid, "stable centre without steepest: the band's middle on all three axes, whatever e is");
		const SBlastStableBand& c = kBlastStableBandCrouch;
		BlastStableCentre(c, front, true, out);
		check(out[1] == c.hi[1] && out[2] == c.hi[2] && out[0] == c.lo[0], "stable centre: crouching (z band 0.0307..0.0308)");
		// The bands T4 measured (spec section 10): an item in hand, empty hands (the throw's follow-through left out), crouching.
		check(b.lo[0] == 0.0254f && b.lo[1] == 0.8385f && b.lo[2] == -0.0998f && b.hi[0] == 0.1029f && b.hi[1] == 0.9494f && b.hi[2] == 0.1068f, "stable band: item (T4)");
		const SBlastStableBand& m = kBlastStableBandEmpty;
		check(m.lo[0] == 0.0124f && m.lo[1] == 0.8034f && m.lo[2] == -0.1251f && m.hi[0] == 0.0460f && m.hi[1] == 0.9014f && m.hi[2] == -0.0750f, "stable band: empty hands (T4)");
		check(c.lo[0] == 0.1405f && c.lo[1] == 0.6074f && c.lo[2] == 0.0307f && c.hi[0] == 0.2082f && c.hi[1] == 0.7241f && c.hi[2] == 0.0308f, "stable band: crouching (T4)");
	}
	// The effect: rounded down to 1/1024, no cap (Q1's default).
	{
		check(kBlastStableSteps == 1024 && kBlastStableEffectCap == 0.f, "stable effect: 1024 steps, no cap");
		check(BlastStableQuantise(0.5f) == 0.5f && BlastStableQuantise(1.f) == 1.f && BlastStableQuantise(1.1796875f) == 1.1796875f, "stable effect: an exact multiple stays");
		check(BlastStableQuantise(0.75f + 1.f / 2048.f) == 0.75f && BlastStableQuantise(1.0009f) == 1.f, "stable effect: rounds down");
		check(BlastStableQuantise(1.f - 1.f / 4096.f) == 1023.f / 1024.f, "stable effect: just below 1 rounds to 1023/1024");
		check(BlastStableQuantise(0.f) == 0.f && BlastStableQuantise(-0.3f) == 0.f && BlastStableQuantise(0.0001f) == 0.f, "stable effect: 0, a negative and a tiny value give 0");
		// The cap rule through a local copy (the constant is 0): above the cap the cap, else the quantised value.
		struct capped { static float q(float e, float cap) { float v = BlastStableQuantise(e); return cap > 0.f && v > cap ? cap : v; } };
		check(capped::q(1.18f, 1.f) == 1.f && capped::q(0.8f, 1.f) == 0.7998046875f && capped::q(1.18f, 0.f) == BlastStableQuantise(1.18f), "stable effect: the cap 1.0 (Q1's other answer)");
	}
	// The 27-point grid.
	{
		const float half[3] = { 0.5f, 2.f, 3.f };
		float p[27][3];
		for (unsigned i = 0; i < 27; ++i) BlastStableGridPoint(i, half, p[i]);
		bool distinct = true;
		for (int i = 0; i < 27; ++i)
			for (int j = i + 1; j < 27; ++j)
				distinct = distinct && !(p[i][0] == p[j][0] && p[i][1] == p[j][1] && p[i][2] == p[j][2]);
		check(distinct, "stable grid: 27 distinct points");
		check(p[13][0] == 0.f && p[13][1] == 0.f && p[13][2] == 0.f, "stable grid: index 13 is the centre");
		check(p[0][0] == -0.5f && p[0][1] == -2.f && p[0][2] == -3.f && p[26][0] == 0.5f && p[26][1] == 2.f && p[26][2] == 3.f, "stable grid: 0 and 26 opposite corners");
		check(p[1][0] == 0.f && p[1][1] == -2.f && p[3][1] == 0.f && p[3][0] == -0.5f && p[9][2] == 0.f && p[9][0] == -0.5f, "stable grid: x the fastest, then y, then z");
	}
	// The ray's direction term.
	{
		const float half[3] = { 0.3f, 0.9f, 0.5f };
		const float ux[3] = { 1.f, 0.f, 0.f }, uy[3] = { 0.f, -1.f, 0.f }, uz[3] = { 0.f, 0.f, 1.f };
		check(near(BlastStableRayShare(half, ux), 1.0, 1e-6), "ray share: along the smallest half extent, 1");
		check(near(BlastStableRayShare(half, uy), sqrt(0.3 / 0.9), 1e-6) && near(BlastStableRayShare(half, uz), sqrt(0.3 / 0.5), 1e-6), "ray share: along another axis, sqrt(min / that half)");
		const double A[3] = { 0.9 * 0.5, 0.3 * 0.5, 0.3 * 0.9 };
		const double la = sqrt(A[0] * A[0] + A[1] * A[1] + A[2] * A[2]);
		const float ud[3] = { (float)(A[0] / la), (float)(-A[1] / la), (float)(A[2] / la) };
		const double G = sqrt(la / 0.45);
		check(near(BlastStableRayShare(half, ud), G, 1e-5), "ray share: the diagonal along A gives G = sqrt(|A| / max A)");
		bool sup = true;
		for (unsigned i = 0; i < 27; ++i)
		{
			const float one[3] = { 1.f, 1.f, 1.f };
			float u[3];
			BlastStableGridPoint(i, one, u);
			const float m = sqrtf(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
			if (m == 0.f) continue;
			for (int k = 0; k < 3; ++k) u[k] /= m;
			sup = sup && BlastStableRayShare(half, u) <= G + 1e-5;
		}
		check(sup, "ray share: no grid direction above G");
		for (int s = 0; s < 2; ++s)
		{
			const SBlastStandIn& in = BlastStandIn(s == 1);
			float h[3];
			for (int k = 0; k < 3; ++k) h[k] = (in.mean_max[k] - in.mean_min[k]) * 0.5f;
			const double a[3] = { (double)h[1] * h[2], (double)h[0] * h[2], (double)h[0] * h[1] };
			const double l = sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
			const double mx = a[0] > a[1] ? (a[0] > a[2] ? a[0] : a[2]) : (a[1] > a[2] ? a[1] : a[2]);
			const float u[3] = { (float)(a[0] / l), (float)(a[1] / l), (float)(a[2] / l) };
			const float g = BlastStableRayShare(h, u);
			check(near(g, sqrt(l / mx), 1e-5) && near(g, s ? 1.17 : 1.18, 0.01), s ? "ray share: G of the crouching mean box 1.17" : "ray share: G of the standing mean box 1.18");
		}
	}

	// Round 2 ruling 1: inside the inner box the stable effect is 1; between the inner and the mean box, or outside the mean
	// box, the rays decide. Per stance; z forward: standing inner 0.4052, mean 0.47975; crouching inner 0.5826, mean 0.62335.
	{
		const float st_in[3] = { 0.05f, 0.9f, 0.40f }, st_mid[3] = { 0.05f, 0.9f, 0.44f }, st_out[3] = { 0.05f, 0.9f, 0.50f };
		const float cr_in[3] = { 0.15f, 0.6f, 0.58f }, cr_mid[3] = { 0.15f, 0.6f, 0.60f }, cr_out[3] = { 0.15f, 0.6f, 0.65f };
		check(BlastMeanBoxHolds(BlastStandIn(false), st_mid) && !BlastMeanBoxHolds(BlastStandIn(false), st_out)
			&& BlastMeanBoxHolds(BlastStandIn(true), cr_mid) && !BlastMeanBoxHolds(BlastStandIn(true), cr_out), "stable inside: the test points lie as named");
		for (int e = 0; e < 2; ++e)
		{
			check(BlastStableInside(false, e == 1, st_in) && !BlastStableInside(false, e == 1, st_mid) && !BlastStableInside(false, e == 1, st_out),
				e ? "stable inside: standing, empty hands: inner box yes, between the boxes no, outside the mean box no" : "stable inside: standing, an item: inner box yes, between the boxes no, outside the mean box no");
			check(BlastStableInside(true, e == 1, cr_in) && !BlastStableInside(true, e == 1, cr_mid) && !BlastStableInside(true, e == 1, cr_out),
				"stable inside: crouching: inner box yes, between the boxes no, outside the mean box no");
		}
		const float edge[3] = { BlastStandIn(false).in_max[0], BlastStandIn(false).in_min[1], BlastStandIn(false).in_max[2] };
		bool same = BlastStableInside(false, false, edge);
		const float* ps[6] = { st_in, st_mid, st_out, cr_in, cr_mid, cr_out };
		for (int i = 0; i < 6; ++i)
			for (int c = 0; c < 2; ++c)
				for (int e = 0; e < 2; ++e)
					same = same && BlastStableInside(c == 1, e == 1, ps[i]) == (BlastBoxClass(BlastStandIn(c == 1, e == 1), ps[i]) == eBlastInside);
		check(same, "stable inside: edges included, the same answer as BlastBoxClass's eBlastInside");
	}

	check(kBlastReachMargin == 0.5f && kNadeShakeReach == 31.f, "the reach constants");

	// ------------------------------------------------------------------------------------------------ the held grenade item
	// (design 2026-12-11-tas-cnpp-pipe-climb, A2, A5, A6)
	{
		using namespace item;
		check(kNadeItemEpsSched == 0.05f && kNadeItemEpsUpdate == 0.25f && kNadeItemWorldsMax == 8, "item: the engine's two eps, 8 worlds");
		check(kNadeItemSwayFwd == 0.035f && kNadeItemSwayLat == 0.045f && kNadeItemSwayUp == 0.030f && kNadeItemSettleTicks == 50 && kNadeItemTurn == 0.002f
			&& kNadeItemArm == 1.f && kNadeItemReachH == 1.5f && kNadeItemReachV == 0.9f && kNadeItemHandCam == 1.5f, "item: the revision 4 constants");

		// NadeItemMoved with u = 0 (two exact places, slack 0): the engine's rule, never undecided.
		{
			const SNadePlace rec = Exact(10.f, 0.f, -5.f, 1);
			const float below = 0.05f - 1e-6f;
			check(NadeItemMoved(World(Exact(10.f + below, 0.f, -5.f, 2), RecAt(rec, 0.f)), 0.05f) == 0, "moved, u 0: just below eps on one axis: not moved");
			check(NadeItemMoved(World(Exact(10.f, 0.f, -5.f + 0.05f, 2), RecAt(Exact(10.f, 0.f, 0.f + -5.f, 1), 0.f)), 0.05f)
				== (fabsf((-5.f + 0.05f) - -5.f) >= 0.05f ? 1 : 0), "moved, u 0: at eps the float decides as the engine's similar()");
			check(NadeItemMoved(World(Exact(0.25f, 0.f, 0.f, 2), RecAt(Exact(0.f, 0.f, 0.f, 1), 0.f)), 0.25f) == 1, "moved, u 0: exactly eps (0.25 is exact in float): moved");
			check(NadeItemMoved(World(Exact(0.04f, -0.04f, 0.04f, 2), RecAt(Exact(0.f, 0.f, 0.f, 1), 0.f)), 0.05f) == 0, "moved, u 0: 0.04 on all three axes (0.069 m apart): not moved");
			check(NadeItemMoved(World(Exact(0.f, 0.f, 0.f, 2), RecNone()), 0.05f) == 1, "moved: no record: moved");
			check(NadeItemMoved(WorldUnknown(RecNone()), 0.05f) == 1, "moved: no record and an unknown place: moved");
			check(NadeItemMoved(WorldUnknown(RecAt(rec, 0.f)), 0.05f) == 2 && NadeItemMoved(World(rec, RecUnknown()), 0.05f) == 2, "moved: an unknown place or record: undecided");
			bool never2 = true;
			for (int i = 0; i < 200; ++i)
			{
				const float d = 0.0005f * (float)i;
				never2 = never2 && NadeItemMoved(World(Exact(d, 0.5f * d, -d, 2), RecAt(Exact(0.f, 0.f, 0.f, 1), 0.f)), 0.05f) == (d >= 0.05f ? 1 : 0);
			}
			check(never2, "moved, u 0: 0 .. 0.1 m: the engine's rule, never undecided");
			// With a slack (exact against exact): decided moved, decided not moved, undecided.
			check(NadeItemMoved(World(Exact(0.f, 0.f, 0.11f, 2), RecAt(Exact(0.f, 0.f, 0.f, 1), 0.05f)), 0.05f) == 1, "moved, slack 0.05: 0.11 >= 0.10: moved");
			check(NadeItemMoved(World(Exact(0.f, 0.f, 0.07f, 2), RecAt(Exact(0.f, 0.f, 0.f, 1), 0.05f)), 0.05f) == 2, "moved, slack 0.05: 0.07: undecided");
			check(NadeItemMoved(World(Exact(0.f, 0.f, 0.1f, 2), RecAt(Exact(0.f, 0.f, 0.f, 1), 0.05f)), 0.25f) == 0, "moved, slack 0.05, eps 0.25: 0.10 + 0.05 < 0.25: not moved");
			// With a sway (two steady hand places one tick apart, heading 0: z 0.035, x 0.045, y 0.030).
			const SNadePlace h0 = Hand(0.f, 1.3f, 0.f, 10, true, 0.f);
			check(NadeItemMoved(World(Hand(0.f, 1.3f, 0.09f, 11, true, 0.f), RecAt(h0, 0.f)), 0.05f) == 1, "moved, sway: z 0.09 >= 0.05 + 0.035: moved");
			check(NadeItemMoved(World(Hand(0.f, 1.3f, 0.07f, 11, true, 0.f), RecAt(h0, 0.f)), 0.05f) == 2, "moved, sway: z 0.07 between 0.015 and 0.085: undecided");
			check(NadeItemMoved(World(Hand(0.f, 1.3f, 0.1f, 11, true, 0.f), RecAt(h0, 0.f)), 0.25f) == 0, "moved, sway: eps 0.25, z 0.1 + 0.035 < 0.25: not moved");
			SNadeTestWorld dt;
			NadeItemMoved(World(Hand(0.f, 1.3f, 0.09f, 11, true, 0.f), RecAt(h0, 0.f)), 0.05f, &dt);
			check(dt.res == 1 && dt.axis == 2 && near(dt.d, 0.09, 1e-6) && near(dt.u, 0.035, 1e-6), "moved: the log's axis, d and u");
			// A hand place against an exact one: the reach; the stand-in lies 1.31 m above the origin, so "moved" even in a test of 0.25.
			check(NadeItemMoved(World(Exact(0.f, 0.f, 0.f, 11), RecAt(Hand(0.47f, 1.3067f, 0.14f, 10, true, 0.f), 0.f)), 0.25f) == 1, "moved: an origin against a hand place: moved by y");
			check(NadeItemMoved(World(Hand(0.47f, 0.8f, 0.14f, 11, true, 0.f), RecAt(Exact(0.f, 0.f, 0.f, 10), 0.f)), 0.05f) == 2, "moved: a hand place 0.8 m above an origin: undecided");
		}

		// NadePlaceSway.
		{
			float s[3];
			NadePlaceSway(Exact(1.f, 2.f, 3.f, 5), Exact(4.f, 5.f, 6.f, 9), s);
			check(s[0] == 0.f && s[1] == 0.f && s[2] == 0.f, "sway: exact against exact: 0");
			NadePlaceSway(Hand(1.f, 2.f, 3.f, 5, true, 0.3f), Exact(4.f, 5.f, 6.f, 9), s);
			check(s[0] == kNadeItemReachH && s[1] == kNadeItemReachV && s[2] == kNadeItemReachH, "sway: hand against exact: the reach (1.5, 0.9, 1.5)");
			NadePlaceSway(Exact(4.f, 5.f, 6.f, 9), Hand(1.f, 2.f, 3.f, 9, false, 0.3f), s);
			check(s[0] == kNadeItemReachH && s[1] == kNadeItemReachV && s[2] == kNadeItemReachH, "sway: exact against hand, the same tick, not steady: the reach");
			NadePlaceSway(Hand(1.f, 2.f, 3.f, 7, false, 0.3f), Hand(1.f, 2.f, 3.f, 7, false, 1.3f), s);
			check(s[0] == 0.f && s[1] == 0.f && s[2] == 0.f, "sway: two hand places of the same tick: 0");
			// Steady pairs 1 to 4 ticks apart at the headings 0, 0.073, pi/4 and pi/2.
			const float yaws[4] = { 0.f, 0.073f, 0.78539816f, 1.5707963f };
			bool per = true;
			for (int y = 0; y < 4; ++y)
				for (unsigned n = 1; n <= 4; ++n)
				{
					NadePlaceSway(Hand(0.f, 0.f, 0.f, 100, true, yaws[y]), Hand(0.f, 0.f, 0.f, 100 + n, true, yaws[y]), s);
					const double sn = fabs(sin((double)yaws[y])), cs = fabs(cos((double)yaws[y]));
					per = per && near(s[0], n * (0.035 * sn + 0.045 * cs), 1e-5) && near(s[2], n * (0.035 * cs + 0.045 * sn), 1e-5) && near(s[1], n * 0.030, 1e-5);
				}
			check(per, "sway: steady pairs 1..4 ticks apart at headings 0, 0.073, pi/4, pi/2: n x the envelope per axis");
			NadePlaceSway(Hand(0.f, 0.f, 0.f, 100, true, 0.f), Hand(0.f, 0.f, 0.f, 101, true, 0.f), s);
			check(near(s[0], 0.045, 1e-6) && near(s[2], 0.035, 1e-6), "sway: heading 0: x sideways 0.045, z forward 0.035");
			NadePlaceSway(Hand(0.f, 0.f, 0.f, 100, true, 1.5707963f), Hand(0.f, 0.f, 0.f, 101, true, 1.5707963f), s);
			check(near(s[0], 0.035, 1e-6) && near(s[2], 0.045, 1e-6), "sway: heading pi/2: the forward and the sideways constant change places");
			NadePlaceSway(Hand(0.f, 0.f, 0.f, 100, true, 0.0733f), Hand(0.f, 0.f, 0.f, 101, true, 0.0733f), s);
			check(near(s[2], 0.0382, 1e-4), "sway: the route's heading 0.0733: 0.0382 m a tick on z");
			// The larger of the two headings' terms.
			NadePlaceSway(Hand(0.f, 0.f, 0.f, 100, true, 0.f), Hand(0.f, 0.f, 0.f, 101, true, 0.f), s);
			float s2[3];
			NadePlaceSway(Hand(0.f, 0.f, 0.f, 100, true, 0.f), Hand(0.f, 0.f, 0.f, 101, true, 0.5f), s2);
			check(s2[2] > s[2] && near(s2[2], 0.035 * cos(0.5) + 0.045 * sin(0.5) + 0.5, 1e-5) && near(s2[0], 0.035 * sin(0.5) + 0.045 * cos(0.5) + 0.5, 1e-5),
				"sway: a turn of 0.5 rad: the larger heading term plus the arm x 0.5");
			// The arm term: heading and aim changes (wrapped).
			NadePlaceSway(Hand(0.f, 0.f, 0.f, 100, true, 0.f, 0.f, 0.f), Hand(0.f, 0.f, 0.f, 101, true, 0.f, 0.01f, -0.02f), s);
			check(near(s[0], 0.045 + 0.03, 1e-6) && near(s[1], 0.030 + 0.03, 1e-6) && near(s[2], 0.035 + 0.03, 1e-6), "sway: aim changes 0.01 and 0.02 add 0.03 m on every axis");
			NadePlaceSway(Hand(0.f, 0.f, 0.f, 100, true, 3.14f), Hand(0.f, 0.f, 0.f, 101, true, -3.14f), s);
			check(s[0] < 0.1f && s[2] < 0.1f, "sway: a heading across +-pi is wrapped (0.003 rad, not 6.28)");
			// The caps.
			NadePlaceSway(Hand(0.f, 0.f, 0.f, 100, true, 0.f, 0.f, 0.f), Hand(0.f, 0.f, 0.f, 140, true, 0.f, 2.f, 0.f), s);
			check(s[0] == 2.f * kNadeItemReachH && s[1] == 2.f * kNadeItemReachV && s[2] == 2.f * kNadeItemReachH, "sway: capped at twice the reach");
			// Not steady, and more than kNadeItemSettleTicks apart.
			NadePlaceSway(Hand(0.f, 0.f, 0.f, 100, false, 0.f), Hand(0.f, 0.f, 0.f, 101, true, 0.f), s);
			check(s[0] == 3.f && s[1] == 1.8f && s[2] == 3.f, "sway: one place not steady: twice the reach");
			NadePlaceSway(Hand(0.f, 0.f, 0.f, 100, true, 0.f), Hand(0.f, 0.f, 0.f, 150, true, 0.f), s);
			check(near(s[1], 1.5, 1e-5) && s[1] < 1.8f, "sway: 50 ticks apart: the envelope (y 1.5)");
			NadePlaceSway(Hand(0.f, 0.f, 0.f, 100, true, 0.f), Hand(0.f, 0.f, 0.f, 151, true, 0.f), s);
			check(s[0] == 3.f && s[1] == 1.8f && s[2] == 3.f, "sway: 51 ticks apart: twice the reach");
		}

		// NadeItemTest: the two worlds of an undecided test, the record pinned, merging, the collapse.
		{
			const SNadePlace h0 = Hand(0.f, 1.3f, 0.f, 10, true, 0.f);
			const SNadePlace h1 = Hand(0.f, 1.3f, 0.07f, 11, true, 0.f);
			SNadeItemModel m = Model(World(h1, RecAt(h0, 0.f)));
			const float o[3] = { 0.f, 0.f, 0.1f };
			SNadeTestWorld per[kNadeItemWorldsMax];
			bool col = true;
			check(NadeItemTest(m, 0.05f, o, 12, per, &col) == 2 && m.count == 2 && !col && per[0].res == 2, "test: undecided: two worlds, no collapse");
			check(m.w[0].pos_known && !m.w[0].pos.hand && m.w[0].pos.tick == 12 && m.w[0].pos.p[2] == 0.1f && m.w[0].rec.kind == eNadeRecAt && m.w[0].rec.at.tick == 11
				&& m.w[0].rec.slack == 0.f, "test: the moved world: the origin, the record the place before with the slack 0");
			check(m.w[1].pos.tick == 11 && m.w[1].pos.hand && m.w[1].rec.kind == eNadeRecAt && m.w[1].rec.at.tick == 10 && m.w[1].rec.slack == 0.f,
				"test: the not-moved world: place and record kept (sway 0.045 + slack 0 <= 0.05)");
			// Pinned: an unknown record, and one whose sway plus slack is above eps.
			m = Model(World(h1, RecUnknown()));
			check(NadeItemTest(m, 0.05f, o, 12) == 2 && m.count == 2 && m.w[1].rec.kind == eNadeRecAt && m.w[1].rec.at.tick == 11 && m.w[1].rec.slack == 0.05f
				&& m.w[0].rec.kind == eNadeRecAt && m.w[0].rec.at.tick == 11, "test: an unknown record: pinned to the place with the slack eps");
			const SNadePlace h4 = Hand(0.f, 1.3f, 0.04f, 14, true, 0.f);
			m = Model(World(h4, RecAt(h0, 0.f)));   // 4 ticks: sway x 0.18 > 0.05, d z 0.04: undecided in a test of 0.05
			check(NadeItemTest(m, 0.05f, o, 15) == 2 && m.count == 2 && m.w[1].rec.at.tick == 14 && m.w[1].rec.slack == 0.05f, "test: a record looser than eps: pinned");
			m = Model(World(h1, RecAt(h0, 0.f)));
			check(NadeItemTest(m, 0.25f, o, 12) == 0 && m.count == 1 && m.w[0].rec.at.tick == 10 && m.w[0].rec.slack == 0.f, "test: decided not moved with a tight record: kept");
			m = Model(World(h4, RecAt(h0, 0.f)));
			check(NadeItemTest(m, 0.25f, o, 15) == 0 && m.count == 1 && m.w[0].rec.at.tick == 10, "test: eps 0.25, sway 0.18 <= 0.25: kept");
			// An unknown place: the moved world's record is unknown, the not-moved world keeps place and record.
			m = Model(WorldUnknown(RecAt(h0, 0.f)));
			check(NadeItemTest(m, 0.05f, o, 12) == 2 && m.count == 2 && m.w[0].pos_known && m.w[0].rec.kind == eNadeRecUnknown && !m.w[1].pos_known
				&& m.w[1].rec.kind == eNadeRecAt && m.w[1].rec.at.tick == 10, "test: an unknown place: the moved world's record unknown, the other kept");
			// Merging: two worlds that both move become one.
			SNadeItemModel two;
			two.count = 2;
			two.w[0] = World(Hand(0.f, 1.3f, 0.3f, 11, true, 0.f), RecAt(h0, 0.f));
			two.w[1] = World(Hand(0.f, 1.3f, 0.3f, 11, true, 0.f), RecAt(Hand(0.f, 1.3f, 0.1f, 9, true, 0.f), 0.f));
			check(NadeItemTest(two, 0.05f, o, 12) == 1 && two.count == 1, "test: two worlds that both move merge into one");
			two.w[1] = two.w[0];
			two.count = 2;
			NadeItemDraw(two, h0);
			check(two.count == 1 && two.w[0].pos.tick == 10, "draw: equal worlds merge");
			// The collapse: 8 worlds with the place O and distinct records within the slack eps, each undecided: the 8 kept
			// not-moved worlds and the 1 merged moved world are 9; O is the origin of this tick, so all 9 share the place.
			const SNadePlace O = Exact(5.f, 0.f, 5.f, 20);
			SNadeItemModel eight;
			eight.count = 8;
			for (unsigned i = 0; i < 8; ++i)
				eight.w[i] = World(O, RecAt(Exact(5.f, 0.f, 5.f + 0.02f + 0.01f * (float)i, 19), 0.05f));
			const float oo[3] = { 5.f, 0.f, 5.f };
			col = false;
			check(NadeItemTest(eight, 0.05f, oo, 20, 0, &col) == 2 && col && eight.count == 1 && eight.w[0].pos_known && eight.w[0].pos.tick == 20 && !eight.w[0].pos.hand
				&& eight.w[0].pos.p[2] == 5.f && eight.w[0].rec.kind == eNadeRecUnknown, "test: nine worlds collapse into one: the common place kept, the record unknown");
			for (unsigned i = 0; i < 8; ++i)
				eight.w[i] = World(Exact(5.f, 0.f, 5.f, 19), RecAt(Exact(5.f, 0.f, 5.f + 0.02f + 0.01f * (float)i, 18), 0.05f));
			eight.count = 8;
			check(NadeItemTest(eight, 0.05f, oo, 20, 0, &col) == 2 && col && eight.count == 1 && !eight.w[0].pos_known && eight.w[0].rec.kind == eNadeRecUnknown,
				"test: a collapse of worlds with different places: the place unknown");
		}

		// NadeItemTake.
		{
			SNadeItemModel m = Model(World(Exact(0.f, 0.f, 0.f, 30), RecAt(Hand(0.f, 1.3f, 0.f, 29, true, 0.f), 0.f)));
			check(NadeItemTake(m, true, 30) == eNadeTakeOrigin && NadeItemTake(m, false, 30) == eNadeTakeHandAlt && NadeItemTake(m, true, 31) == eNadeTakeHandAlt,
				"take: the exact origin of this tick (certain): origin; uncertain or another tick: hand_alt");
			m = Model(World(Hand(0.f, 1.3f, 0.f, 29, true, 0.f), RecUnknown()));
			check(NadeItemTake(m, true, 30) == eNadeTakeHand && NadeItemTake(m, true, 31) == eNadeTakeHandAlt, "take: the hand place drawn on the tick before: hand; older: hand_alt");
			m.count = 2;
			m.w[1] = World(Exact(0.f, 0.f, 0.f, 30), RecUnknown());
			check(NadeItemTake(m, true, 30) == eNadeTakeHandAlt, "take: worlds that disagree: hand_alt");
		}

		// The scripted sequences (section 6), the expectations worked out by hand and with the twin (synth.py).
		// (1) The route's window, the true run's values (spec section 10, revision 4): heading 0.0733, aims 0, steady,
		// MS_THREATEN; from one world after S 190 moved (the origin of 190, the record the hand place of 189).
		{
			const float org[10][3] = {
				{ 916.8715f, -0.0056f, -276.8965f }, { 916.8649f, -0.0055f, -276.8039f }, { 916.8582f, -0.0055f, -276.7113f }, { 916.8516f, -0.0055f, -276.6187f },
				{ 916.8449f, -0.0055f, -276.5261f }, { 916.8383f, -0.0054f, -276.4335f }, { 916.8316f, -0.0054f, -276.3409f }, { 916.8249f, -0.0054f, -276.2484f },
				{ 916.8182f, -0.0054f, -276.1558f }, { 916.8115f, -0.0054f, -276.0632f } };
			const float hs[9][3] = {
				{ 917.3382f, 1.3011f, -276.7204f }, { 917.3316f, 1.3012f, -276.6278f }, { 917.3249f, 1.3012f, -276.5353f }, { 917.3183f, 1.3012f, -276.4427f },
				{ 917.3116f, 1.3012f, -276.3501f }, { 917.3050f, 1.3013f, -276.2575f }, { 917.2983f, 1.3013f, -276.1649f }, { 917.2917f, 1.3013f, -276.0723f },
				{ 917.2850f, 1.3013f, -275.9797f } };
			const float yaw = 0.0733f;
			// index i = tick - 189
			#define HS(t) Hand(hs[(t) - 189][0], hs[(t) - 189][1], hs[(t) - 189][2], (t), true, yaw)
			#define OR(t) org[(t) - 189]
			SNadeItemModel m = Model(World(Exact(OR(190)[0], OR(190)[1], OR(190)[2], 190), RecAt(HS(189), 0.f)));
			SNadeTestWorld per[kNadeItemWorldsMax];
			int r;
			bool ok = true;
			// U 190 moved: the origin of 190 against the hand place of 189 (the reach: y 1.31 >= 0.25 + 0.9).
			r = NadeItemTest(m, 0.25f, OR(190), 190); ok = ok && r == 1 && m.count == 1; NadeItemDraw(m, HS(190));
			// U 191 moved: the hand place of 190 against the origin of 190.
			r = NadeItemTest(m, 0.25f, OR(191), 191); ok = ok && r == 1 && m.count == 1; NadeItemDraw(m, HS(191));
			check(ok, "seq 1: U 190 and U 191 moved");
			// U 192 not moved: hand 191 against hand 190, 1 tick: z 0.0926 + 0.0382 < 0.25 (x 0.0067 + 0.0474).
			r = NadeItemTest(m, 0.25f, OR(192), 192); check(r == 0 && m.count == 1 && m.w[0].rec.at.tick == 190, "seq 1: U 192 not moved, the record of 190 kept"); NadeItemDraw(m, HS(192));
			// U 193 undecided: 2 ticks, z 0.1852 + 0.0764 = 0.2616 >= 0.25 and 0.1852 < 0.25 + 0.0764: two worlds (records 192 and 190).
			r = NadeItemTest(m, 0.25f, OR(193), 193, per);
			check(r == 2 && m.count == 2 && m.w[0].rec.at.tick == 192 && m.w[1].rec.at.tick == 190 && per[0].axis == 2 && near(per[0].d, 0.1852, 2e-4) && near(per[0].u, 0.0764, 2e-4),
				"seq 1: U 193 undecided, two worlds (records of 192 and 190)");
			NadeItemDraw(m, HS(193));
			// S 194 moved in both: hand 193 against 192 (z 0.0926 >= 0.05 + 0.0382) and against 190 (0.2778 >= 0.05 + 0.1146): one world.
			r = NadeItemTest(m, 0.05f, OR(194), 194, per);
			check(r == 1 && m.count == 1 && per[0].res == 1 && per[1].res == 1 && m.w[0].pos.tick == 194 && !m.w[0].pos.hand, "seq 1: S 194 moved in both worlds, one world");
			// U 194 moved (the origin of 194 against the hand of 193), U 195 moved (the hand of 194 against the origin of 194).
			r = NadeItemTest(m, 0.25f, OR(194), 194); ok = r == 1 && m.count == 1; NadeItemDraw(m, HS(194));
			r = NadeItemTest(m, 0.25f, OR(195), 195); ok = ok && r == 1 && m.count == 1; NadeItemDraw(m, HS(195));
			check(ok, "seq 1: U 194 and U 195 moved");
			// U 196 not moved (the one-tick difference 0.0926 on z, sway 0.0382).
			r = NadeItemTest(m, 0.25f, OR(196), 196); check(r == 0 && m.count == 1, "seq 1: U 196 not moved"); NadeItemDraw(m, HS(196));
			// U 197 undecided, two worlds (records of 196 and 194).
			r = NadeItemTest(m, 0.25f, OR(197), 197);
			check(r == 2 && m.count == 2 && m.w[0].rec.at.tick == 196 && m.w[1].rec.at.tick == 194, "seq 1: U 197 undecided, two worlds (records of 196 and 194)");
			NadeItemDraw(m, HS(197));
			// S 198 moved in both: z 0.0926 against 0.05 + 0.0382 = 0.0882 (decided by 0.0044 m) and 0.2778 against 0.05 + 0.1146.
			r = NadeItemTest(m, 0.05f, OR(198), 198, per);
			check(r == 1 && m.count == 1 && per[0].axis == 2 && near(per[0].d, 0.0926, 2e-4) && near(per[0].u, 0.0382, 2e-4) && near(per[1].d, 0.2778, 2e-4)
				&& near(per[1].u, 0.1146, 2e-4), "seq 1: S 198 moved in both (0.0926 against 0.0382, 0.2778 against 0.1146), one world");
			check(NadeItemTake(m, true, 198) == eNadeTakeOrigin && m.w[0].pos.p[2] == OR(198)[2], "seq 1: the take on 198 is at the origin of 198");
			#undef HS
			#undef OR
		}
		// (2) A steady run along z and along x at 9.0, 9.3, 11 and 14 m/s, from a known hand place and an unknown record:
		// from the third update (tick 8) on, origin on an update's tick, hand on the three ticks between. (S tick: the hand
		// of t - 1 against the record pinned at the last update's draw t - 4 within 0.05, or the exact draw of t - 4 when
		// that update was decided: 0.0926 x 4 = 0.37 against 0.05 + 4 x 0.035 + 0.05.)
		{
			const float speeds[4] = { 9.0f, 9.3f, 11.f, 14.f };
			const float yaws[2] = { 0.f, 1.5707963f };
			bool ok = true;
			for (int s = 0; s < 4; ++s)
				for (int y = 0; y < 2; ++y)
				{
					ENadeTakePlace takes[40];
					Run(SRun(speeds[s], yaws[y], 40), takes);
					for (int t = 8; t < 40; ++t)
						ok = ok && takes[t] == (t % 4 == 0 ? eNadeTakeOrigin : eNadeTakeHand);
					if (!ok) { printf("  seq 2: v %.1f yaw %.2f\n", speeds[s], yaws[y]); break; }
				}
			check(ok, "seq 2: a steady run along z and x at 9.0 .. 14 m/s: origin on an update's tick, hand between");
		}
		// (3) 9.3 m/s on a heading of pi/4 (0.066 m a tick on each axis against 0.05 + 0.0566), and along z at 8.0, 6.0 and
		// 1.5 m/s: hand_alt on an update's tick, hand between.
		{
			bool ok = true;
			const float vs[4] = { 9.3f, 8.f, 6.f, 1.5f };
			const float ys[4] = { 0.78539816f, 0.f, 0.f, 0.f };
			for (int i = 0; i < 4; ++i)
			{
				ENadeTakePlace takes[40];
				Run(SRun(vs[i], ys[i], 40), takes);
				for (int t = 8; t < 40; ++t)
					ok = ok && takes[t] == (t % 4 == 0 ? eNadeTakeHandAlt : eNadeTakeHand);
				if (!ok) { printf("  seq 3: v %.1f\n", vs[i]); break; }
			}
			check(ok, "seq 3: 9.3 m/s at pi/4, 8.0, 6.0, 1.5 m/s along z: hand_alt on an update's tick, hand between");
		}
		// (4) Standing: hand_alt on an update's tick, hand between.
		{
			ENadeTakePlace takes[40];
			Run(SRun(0.f, 0.f, 40), takes);
			bool ok = true;
			for (int t = 8; t < 40; ++t)
				ok = ok && takes[t] == (t % 4 == 0 ? eNadeTakeHandAlt : eNadeTakeHand);
			check(ok, "seq 4: standing: hand_alt on an update's tick, hand between");
		}
		// (5) 9.3 m/s along z: a known hand place and an unknown record: hand_alt on the first update's tick, origin on the
		// second. Place and record unknown (the first update before the first draw): hand_alt on the first two, origin on the third.
		{
			ENadeTakePlace takes[40];
			Run(SRun(9.3f, 0.f, 40), takes);
			check(takes[0] == eNadeTakeHandAlt && takes[4] == eNadeTakeOrigin && takes[8] == eNadeTakeOrigin, "seq 5: a known hand place, an unknown record: hand_alt, then origin");
			SRun r(9.3f, 0.f, 40);
			r.start = 1;
			Run(r, takes);
			check(takes[0] == eNadeTakeHandAlt && takes[4] == eNadeTakeHandAlt && takes[8] == eNadeTakeOrigin && takes[12] == eNadeTakeOrigin,
				"seq 5: place and record unknown: hand_alt on the first two updates, origin on the third");
		}
		// (6) The settle key changed c ticks before a take on an update's tick (tick 100): c = 50: the draw of 99 is 49 ticks
		// after the change, not steady: hand_alt; c = 55: the draws from 95 on are steady: origin.
		{
			ENadeTakePlace takes[101];
			SRun r(9.3f, 0.f, 101);
			r.key_change = 100 - 50;
			Run(r, takes);
			const ENadeTakePlace c50 = takes[100];
			r.key_change = 100 - 55;
			Run(r, takes);
			check(c50 == eNadeTakeHandAlt && takes[100] == eNadeTakeOrigin, "seq 6: a key change 50 ticks before the take: hand_alt; 55: origin");
		}
		// (7) A turn of 0.01 rad at the last draw before the take (that place and the later ones not steady); an item state
		// other than MS_THREATEN; a strafe bit in the movement state: each hand_alt on an update's tick.
		{
			ENadeTakePlace takes[101];
			SRun r(9.3f, 0.f, 101);
			r.turn_at = 99;
			Run(r, takes);
			const ENadeTakePlace turn = takes[100];
			r.turn_at = -1;
			r.state = 2;
			Run(r, takes);
			const ENadeTakePlace state = takes[100];
			r.state = 3;
			r.ms = 0x1005;
			Run(r, takes);
			check(turn == eNadeTakeHandAlt && state == eNadeTakeHandAlt && takes[100] == eNadeTakeHandAlt, "seq 7: a turn, another item state, a strafe bit: hand_alt");
		}
		// (8) An item never drawn, its place and record the same exact point: every test 0, one world, exact.
		{
			const SNadePlace P = Exact(3.f, 0.f, -7.f, 0);
			SNadeItemModel m = Model(World(P, RecAt(P, 0.f)));
			SRun run(9.3f, 0.f, 40);
			bool ok = true;
			for (int t = 0; t < 40; ++t)
			{
				float o[3];
				Origin(run, t, o);
				if (t % 4 == 0) ok = ok && NadeItemTest(m, 0.05f, o, kBase + t) == 0;
				ok = ok && NadeItemTest(m, 0.25f, o, kBase + t) == 0 && m.count == 1 && m.w[0].pos_known && !m.w[0].pos.hand && m.w[0].pos.p[2] == -7.f;
			}
			check(ok, "seq 8: never drawn: every test not moved, one world at the exact place");
		}
		// (9) A draw: active on tick A, no draw on A, the first draw at the end of A + 1. An update on A + 1 (before that draw)
		// reads the stuck place: not moved; an update on A + 2 reads the hand place against the exact record: moved (y 1.31).
		{
			const unsigned A = kBase + 20;
			const SNadePlace P = Exact(0.f, 0.f, 0.f, A - 1);
			SRun run(9.3f, 0.f, 40);
			float o1[3], o2[3];
			Origin(run, 21, o1);
			Origin(run, 22, o2);
			SNadeItemModel m = Model(World(P, RecAt(P, 0.f)));
			const int s1 = NadeItemTest(m, 0.05f, o1, A + 1);
			const int u1 = NadeItemTest(m, 0.25f, o1, A + 1);
			NadeItemDraw(m, Drawn(run, 21));
			const int s2 = NadeItemTest(m, 0.05f, o2, A + 2);
			check(s1 == 0 && u1 == 0 && s2 == 1 && NadeItemTake(m, true, A + 2) == eNadeTakeOrigin, "seq 9: the first draw: the update on A + 1 not moved, on A + 2 moved");
		}
		// (10) A hide: the draws stop two ticks before a take that is not on an update's tick (no draws from 98, take on 99).
		{
			ENadeTakePlace takes[101];
			SRun r(9.3f, 0.f, 101);
			r.hide_at = 98;
			Run(r, takes);
			check(takes[99] == eNadeTakeHandAlt, "seq 10: the draws stop two ticks before the take: hand_alt");
		}
		// (11) Nine distinct worlds collapse into one (the place kept, the record unknown); in a 9.3 m/s run the take reads
		// origin again on the second update after the collapse.
		{
			SRun run(9.3f, 0.f, 40);
			float o0[3];
			Origin(run, 0, o0);
			SNadeItemModel m;
			m.count = 8;
			const SNadePlace O = Exact(o0[0], o0[1], o0[2], kBase);
			for (unsigned i = 0; i < 8; ++i)
				m.w[i] = World(O, RecAt(Exact(o0[0], o0[1], o0[2] + 0.02f + 0.01f * (float)i, kBase - 1), 0.05f));
			bool col = false;
			NadeItemTest(m, 0.05f, o0, kBase, 0, &col);
			const bool collapsed = col && m.count == 1 && m.w[0].pos_known && m.w[0].rec.kind == eNadeRecUnknown;
			ENadeTakePlace takes[40];
			for (int t = 0; t < 40; ++t)
			{
				float o[3];
				Origin(run, t, o);
				const unsigned tick = kBase + (unsigned)t;
				if (t > 0 && t % 4 == 0)
					NadeItemTest(m, 0.05f, o, tick);
				takes[t] = NadeItemTake(m, true, tick);
				NadeItemTest(m, 0.25f, o, tick);
				NadeItemDraw(m, Drawn(run, t));
			}
			check(collapsed && takes[4] == eNadeTakeHandAlt && takes[8] == eNadeTakeOrigin && takes[12] == eNadeTakeOrigin && takes[9] == eNadeTakeHand,
				"seq 11: the collapse, then hand_alt on the first update, origin on the second");
		}
	}

	printf("%s\n", g_fail ? "FAILED" : "PASSED");
	return g_fail;
}
