// Standalone unit test of the flight of a thrown projectile (core/TasEdProjectile.inl, design
// 2026-11-27-tas-physics-prediction 6.2; not part of any vcxproj): BuildFlight makes the flight from the track the
// frozen world simulated: the start held until the ghost's activation, the first impact at the first contact flag, a
// bolt that rests where its shell fell asleep, a grenade that rests until its fuse, a flight cut at the path's last
// sample, an empty track, and the remaining-fuse arithmetic of the fuse pill.
// Build and run from the repository root in Git Bash:
//   cmd //c "xr_3da\\tests\\build_test.bat tas_projectile_test" && intermediate/tas_tests_bin/tas_projectile_test.exe
// The last line of a passing run is "all ok".
#define _CRT_SECURE_NO_WARNINGS
#include <float.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include "core/TasEdProjectile.inl"

using namespace tased;

static int g_fail = 0;          // failed checks of the whole run
static int g_test_fail = 0;     // failed checks of the running test

static void check(bool ok, const char* what, int line)
{
	if (ok) return;
	printf("  FAIL line %d: %s\n", line, what);
	++g_test_fail;
}
#define CHECK(cond) check((cond), #cond, __LINE__)

static void run(const char* name, void (*test)())
{
	g_test_fail = 0;
	test();
	printf("%s: %s\n", g_test_fail ? "FAIL" : "ok", name);
	g_fail += g_test_fail;
}

// The end of main: prints "all ok" or the number of failed checks, and gives the exit code.
static int finish()
{
	if (g_fail)
	{
		printf("FAILED: %d checks\n", g_fail);
		return 1;
	}
	printf("all ok\n");
	return 0;
}

static bool same(const SVec& a, const SVec& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
static bool close_enough(float a, float b) { return fabsf(a - b) <= 1e-3f; }
static SVec P(float x, float y, float z) { SVec v = { x, y, z }; return v; }

// A grenade (or with kind kThrowBolt a bolt) thrown from (1, 2, 3) at sample index.
static SThrow MakeThrow(unsigned kind, unsigned fuse_ms, unsigned index)
{
	SThrow t;
	memset(&t, 0, sizeof t);
	t.kind = kind;
	strcpy(t.section, kind == kThrowGrenade ? "grenade_f1" : "bolt");
	t.pos[0] = 1.f; t.pos[1] = 2.f; t.pos[2] = 3.f;
	t.dir[0] = 1.f; t.force = 20.f; t.vel[0] = 20.f;
	t.gravity = 19.62f;
	t.fuse_ms = fuse_ms;
	t.object_id = 0xffff;
	t.index = index;
	t.ghost = 1;
	return t;
}

// A track of n points: `inactive` pending points first (their position garbage: the flight holds the start there),
// then active points along x, each 0.1 m further than the last.
static STrack MakeTrack(unsigned n, unsigned inactive)
{
	STrack track;
	for (unsigned k = 0; k < n; ++k)
	{
		STrackPoint p;
		p.pos = k < inactive ? P(-7.f, -7.f, -7.f) : P(1.f + 0.1f * (float)(k - inactive), 2.f, 3.f);
		p.flags = k < inactive ? 0u : (unsigned)kTrackActive;
		track.points.push_back(p);
	}
	return track;
}

// The remaining fuse at sample p (design 2026-11-27-tas-fire-zoom-prediction 5.2): fuse_ms - (p - index) * tick_ms.
// The world layer computes the same for its fuse pill.
static float RemainingFuseMs(const SThrow& t, unsigned p, float tick_ms) { return (float)t.fuse_ms - (float)(p - t.index) * tick_ms; }

// The pending points (before the ghost's activation) and the first active one, which the engine latches at the
// release point (its first interpolation is at the frame's time 0), are the start; then the track.
static void test_start_hold()
{
	const SThrow t = MakeThrow(kThrowBolt, 3000, 100);
	STrack track = MakeTrack(10, 2);
	track.points[2].pos = P(1.f, 2.f, 3.f);
	SFlight f;
	BuildFlight(t, track, UINT_MAX, f);
	CHECK(f.points.size() == 10);
	const SVec start = P(1.f, 2.f, 3.f);
	for (unsigned k = 0; k <= 2 && k < f.points.size(); ++k) CHECK(same(f.points[k], start));
	for (unsigned k = 3; k < f.points.size(); ++k) CHECK(same(f.points[k], track.points[k].pos));
	CHECK(f.first_impact == -1 && !f.rests && !f.cut);
	CHECK(f.end_index == 109 && same(f.end_pos, f.points.back()));
}

static void test_impact_index()
{
	const SThrow t = MakeThrow(kThrowBolt, 3000, 50);
	STrack track = MakeTrack(20, 1);
	track.points[7].flags |= kTrackContact;
	track.points[12].flags |= kTrackContact;
	SFlight f;
	BuildFlight(t, track, UINT_MAX, f);
	CHECK(f.first_impact == 7);
	CHECK(f.points.size() == 20 && f.end_index == 69);
}

// A bolt's shell that falls asleep has landed: the flight ends there, though the ghost lies on to its lifetime.
static void test_bolt_rest()
{
	const SThrow t = MakeThrow(kThrowBolt, 3000, 200);
	STrack track = MakeTrack(301, 1);
	for (unsigned k = 40; k < 301; ++k) { track.points[k].flags |= kTrackAsleep; track.points[k].pos = track.points[40].pos; }
	track.points[300].flags |= kTrackEnded;
	SFlight f;
	BuildFlight(t, track, 200 + 300, f);
	CHECK(f.rests && !f.cut);
	CHECK(f.end_index == 200 + 40);
	CHECK(f.points.size() == 41);
	CHECK(same(f.end_pos, track.points[40].pos) && same(f.points.back(), track.points[40].pos));
}

// A grenade that comes to rest before its fuse lies there and is removed at the fuse: the flight goes on to the
// ended point, rest set (plan Review Focus 5).
static void test_grenade_rest_until_fuse()
{
	const SThrow t = MakeThrow(kThrowGrenade, 2500, 1000);
	STrack track = MakeTrack(251, 1);
	for (unsigned k = 60; k < 251; ++k) { track.points[k].flags |= kTrackAsleep; track.points[k].pos = track.points[60].pos; }
	track.points[250].flags |= kTrackEnded;
	SFlight f;
	BuildFlight(t, track, 1250, f);
	CHECK(f.rests && !f.cut);
	CHECK(f.end_index == 1000 + 250);
	CHECK(f.points.size() == 251);
	bool lies = f.points.size() == 251;
	for (unsigned k = 60; lies && k < 251; ++k) lies = same(f.points[k], f.points[60]);
	CHECK(lies);
	CHECK(same(f.end_pos, track.points[60].pos));
	// Woken again before its fuse (something hit it), it explodes where it then is, not at rest.
	track.points[200].flags &= ~(unsigned)kTrackAsleep;
	for (unsigned k = 200; k < 251; ++k) { track.points[k].flags &= ~(unsigned)kTrackAsleep; track.points[k].pos = P(9.f, 9.f, (float)k); }
	BuildFlight(t, track, 1250, f);
	CHECK(!f.rests && f.end_index == 1250 && same(f.end_pos, P(9.f, 9.f, 250.f)));
	// A grenade in flight at its fuse explodes in the air.
	track = MakeTrack(251, 1);
	track.points[250].flags |= kTrackEnded;
	BuildFlight(t, track, 1250, f);
	CHECK(!f.rests && !f.cut && f.end_index == 1250);
}

// The prediction ended before the projectile did: its track reaches the path's last sample without an end, and the
// flight is cut there. The rule reads the data only, so a play or a seek over the finished path (a compare run in any
// session state) sees the same cut; a track that stops before the path's end without an end (a teardown) is not cut.
static void test_cut()
{
	const SThrow t = MakeThrow(kThrowBolt, 3000, 10);
	const STrack track = MakeTrack(30, 1);
	SFlight f;
	BuildFlight(t, track, 39, f);
	CHECK(f.cut && !f.rests);
	CHECK(f.end_index == 10 + 29 && f.points.size() == 30 && same(f.end_pos, track.points[29].pos));
	// A track that stopped short of the path's end without an end: it ends at its last point, not cut.
	BuildFlight(t, track, 100, f);
	CHECK(!f.cut && !f.rests && f.end_index == 39);
	BuildFlight(t, track, UINT_MAX, f);
	CHECK(!f.cut && f.end_index == 39);
	// An ended track is no cut, also when it ends on the path's last sample.
	STrack ended = track;
	ended.points.back().flags |= kTrackEnded;
	BuildFlight(t, ended, 39, f);
	CHECK(!f.cut && !f.rests && f.end_index == 39);
	// A bolt that rests on the path's last sample has landed, not cut.
	STrack rested = track;
	rested.points.back().flags |= kTrackAsleep;
	BuildFlight(t, rested, 39, f);
	CHECK(!f.cut && f.rests && f.end_index == 39);
	// A grenade asleep on the path's last sample before its fuse is still waiting for it: cut, at rest.
	const SThrow g = MakeThrow(kThrowGrenade, 2500, 10);
	BuildFlight(g, rested, 39, f);
	CHECK(f.cut && f.rests && f.end_index == 39);
	// The points after an end (never latched by the engine) are not the flight's.
	ended.points.push_back(ended.points.back());
	BuildFlight(t, ended, 40, f);
	CHECK(f.points.size() == 30 && f.end_index == 39 && !f.cut);
}

// No track (a throw beyond the ghosts' limit: ghost 0): the start only, never cut, wherever the path ends.
static void test_empty_track()
{
	SThrow t = MakeThrow(kThrowGrenade, 2500, 77);
	t.ghost = 0;
	const STrack track;
	SFlight f;
	const unsigned ends[] = { 77u, 78u, 500u, UINT_MAX };
	for (size_t e = 0; e < sizeof ends / sizeof ends[0]; ++e)
	{
		BuildFlight(t, track, ends[e], f);
		CHECK(f.points.size() == 1 && same(f.points[0], P(1.f, 2.f, 3.f)));
		CHECK(f.end_index == 77 && f.first_impact == -1 && !f.rests);
		CHECK(!f.cut);
		CHECK(same(f.end_pos, P(1.f, 2.f, 3.f)));
	}
	// A flight the struct's own constructor made is empty and cut-free.
	SFlight fresh;
	CHECK(fresh.points.empty() && fresh.first_impact == -1 && !fresh.rests && !fresh.cut && fresh.end_index == 0 && !fresh.fuse_uncertain);
}

// A live part's track (the object's position per sample, design 2026-11-27-tas-physics-prediction 6.1): the object found
// gone ends the track with a point that carries no position of its own; the flight ends where the object was last, not
// at the release point (ruling R16). The session writes that point as active with the last position; both read alike.
static void test_live_track_end()
{
	SThrow t = MakeThrow(kThrowBolt, 3000, 300);
	t.live = 1; t.object_id = 1234; t.ghost = 0;
	STrack track = MakeTrack(20, 0);
	STrackPoint gone;
	gone.pos = P(0.f, 0.f, 0.f);
	gone.flags = kTrackEnded;
	track.points.push_back(gone);
	SFlight f;
	BuildFlight(t, track, UINT_MAX, f);
	CHECK(f.points.size() == 21 && f.end_index == 320 && !f.cut && !f.rests);
	CHECK(same(f.end_pos, track.points[19].pos) && same(f.points[20], track.points[19].pos));
	CHECK(!same(f.end_pos, P(1.f, 2.f, 3.f)));
	// The session's form: the ended point active, at the last position.
	track.points.back().pos = track.points[19].pos;
	track.points.back().flags = kTrackActive | kTrackEnded;
	BuildFlight(t, track, 320, f);
	CHECK(f.points.size() == 21 && f.end_index == 320 && !f.cut && same(f.end_pos, track.points[19].pos));
	// Gone at the first sample: the start is all there is.
	STrack only;
	only.points.push_back(gone);
	BuildFlight(t, only, UINT_MAX, f);
	CHECK(f.points.size() == 1 && same(f.end_pos, P(1.f, 2.f, 3.f)) && f.end_index == 300);
}

// The fuse pill's arithmetic, against a grenade's flight that ends at its fuse: the ended point is the sample
// index + ceil(fuse_ms / tick_ms), as the engine counts it (TasEdPhysics.cpp fuse_ticks).
static void test_remaining_fuse()
{
	const unsigned fuses[] = { 2500, 2505, 1000 };
	for (unsigned spt = 1; spt <= 3; ++spt)
		for (size_t i = 0; i < sizeof fuses / sizeof fuses[0]; ++i)
		{
			const float tick_ms = (float)spt * 10.f;
			const unsigned ticks = projectile_detail::FuseTicks(fuses[i], tick_ms);
			const SThrow t = MakeThrow(kThrowGrenade, fuses[i], 20);
			STrack track = MakeTrack(ticks + 1, 1);
			track.points.back().flags |= kTrackEnded;
			SFlight f;
			BuildFlight(t, track, UINT_MAX, f);
			CHECK(close_enough(RemainingFuseMs(t, 20, tick_ms), (float)fuses[i]));
			// The explosion is the first sample whose remaining fuse is no longer positive (to rounding).
			CHECK(RemainingFuseMs(t, f.end_index, tick_ms) <= 1e-2f);
			CHECK(RemainingFuseMs(t, f.end_index - 1, tick_ms) > 1e-2f);
		}
	const SThrow t = MakeThrow(kThrowGrenade, 2500, 10);
	CHECK(close_enough(RemainingFuseMs(t, 140, 10.f), 1200.f));
}

// An uncertain fuse (design 2026-12-08-tas-grenade-prediction, N4): the end sample's kTrackFuseEdge sets fuse_uncertain;
// the flag elsewhere on the track, a cut flight and an end without it leave it false; a flight built again clears it.
static void test_fuse_edge()
{
	CHECK(kTrackFuseEdge == 16 && (kTrackFuseEdge & (kTrackActive | kTrackContact | kTrackAsleep | kTrackEnded)) == 0);
	const SThrow t = MakeThrow(kThrowGrenade, 2500, 1000);
	STrack track = MakeTrack(256, 1);
	track.points[255].flags |= kTrackEnded | kTrackFuseEdge;
	SFlight f;
	BuildFlight(t, track, UINT_MAX, f);
	CHECK(f.fuse_uncertain && !f.cut && f.end_index == 1255 && f.points.size() == 256);
	// The same end without the flag: certain; and a flight built again after one with the flag clears it.
	track.points[255].flags &= ~(unsigned)kTrackFuseEdge;
	BuildFlight(t, track, UINT_MAX, f);
	CHECK(!f.fuse_uncertain && f.end_index == 1255);
	// The flag on an earlier point than the end does not count.
	track.points[100].flags |= kTrackFuseEdge;
	BuildFlight(t, track, UINT_MAX, f);
	CHECK(!f.fuse_uncertain);
	// A flight cut at the path's end (no Ended sample) is not uncertain, whatever its points carry.
	STrack open = MakeTrack(30, 1);
	open.points[29].flags |= kTrackFuseEdge;
	BuildFlight(t, open, 1029, f);
	CHECK(f.cut && !f.fuse_uncertain);
	// The flag on the end of a grenade at rest there.
	STrack rest = MakeTrack(256, 1);
	for (unsigned k = 60; k < 256; ++k) rest.points[k].flags |= kTrackAsleep;
	rest.points[255].flags |= kTrackEnded | kTrackFuseEdge;
	BuildFlight(t, rest, UINT_MAX, f);
	CHECK(f.rests && f.fuse_uncertain && f.end_index == 1255);
}

// The world layer's fuse count (fixer round 2): from the flight's end only when that end can be the explosion.
static void test_fuse_left()
{
	const SThrow t = MakeThrow(kThrowGrenade, 2500, 1000);
	SFlight f;
	bool at = false;
	// Exploded on its fuse's tick + 4 (the switch's predicted or live end): the ticks to the end.
	f.end_index = 1254; f.cut = false;
	CHECK(close_enough(FuseLeftMs(t, f, 1100, 10.f, &at), 1540.f) && at);
	// Far away: the cadence can reach 101 ticks; still the explosion.
	f.end_index = 1000 + 250 + 101;
	CHECK(close_enough(FuseLeftMs(t, f, 1000, 10.f, &at), 3510.f) && at);
	// A live track that ends at the hidden object's destroy (switch 0, RGD5: 5 s after the explosion): fuse less flown.
	f.end_index = 1000 + 252 + 500;
	CHECK(close_enough(FuseLeftMs(t, f, 1000, 10.f, &at), 2500.f) && !at);
	CHECK(close_enough(FuseLeftMs(t, f, 1100, 10.f, &at), 1500.f) && !at);
	// The switch-0 frozen ghost ends at throw + 250: both counts agree.
	f.end_index = 1250;
	CHECK(close_enough(FuseLeftMs(t, f, 1100, 10.f, &at), 1500.f) && at);
	// A cut flight: fuse less flown.
	f.end_index = 1030; f.cut = true;
	CHECK(close_enough(FuseLeftMs(t, f, 1020, 10.f, &at), 2300.f) && !at);
	// The null pointer is allowed.
	CHECK(close_enough(FuseLeftMs(t, f, 1020, 10.f, 0), 2300.f));
}

int main()
{
	run("start_hold", test_start_hold);
	run("impact_index", test_impact_index);
	run("bolt_rest", test_bolt_rest);
	run("grenade_rest_until_fuse", test_grenade_rest_until_fuse);
	run("cut", test_cut);
	run("empty_track", test_empty_track);
	run("live_track_end", test_live_track_end);
	run("remaining_fuse", test_remaining_fuse);
	run("fuse_edge", test_fuse_edge);
	run("fuse_left", test_fuse_left);
	return finish();
}
