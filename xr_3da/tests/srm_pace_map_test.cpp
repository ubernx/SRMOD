// Standalone test of srm_demo/dev/SrmPaceMap (the pace map W, the design
// with its rulings R2 to R4): identity, a lockstep run with slow frames, knots at the pictures, the pieces that stay
// real, Map and Unmap against each other, sentinels, the merge of real pieces, RemovedUs, the memory limit and hostile
// values. From the root of the repository, the second one as the game calculates:
//
//   cmd /c "xr_3da\tests\build_srm_test.bat srm_pace_map_test ../srm_demo/dev/SrmPaceMap.cpp"
//   set SRM_TEST_OUT=srm_pace_map_test_x87 and the same with /arch:SSE /fp:fast /DSRM_TEST_X87_24
//   intermediate/srm_tests_bin/srm_pace_map_test/srm_pace_map_test.exe
#include <float.h>
#include <stdint.h>
#include <stdio.h>
#include <algorithm>
#include <random>
#include <string>
#include <vector>
#include "srm_demo/dev/SrmPaceMap.h"
#include "srm_demo/format/SrmRecords.h"

using namespace srmd;

static int g_failed = 0, g_checks = 0;

static bool check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok && ++g_failed <= 60)
		printf("FAIL: %s\n", what.c_str());
	return ok;
}
static std::string num(int64_t v) { return std::to_string(v); }

static const uint32_t kGame = FRF_ACTIVE | FRF_LEVEL_READY | FRF_RENDERED | FRF_TIMERS_DRIVEN | FRF_DRIVEN_BRANCH;
static const uint64_t kLimit = 1u << 20;
static const uint64_t kNo = kPaceNoPicture;

struct SFact { int kind; SPaceFrame f; };	// kind 0 F, 1 LOADSTEP, 2 break

static uint32_t s_frame = 1000;

// An F record one engine frame after the one before; time_delta is the tick (10 ms unless said).
static SFact F(uint64_t t, uint32_t tg, uint32_t flags = kGame, uint32_t epoch = 0, uint64_t picture = kNo, uint32_t td = 10)
{
	SFact x = {};
	x.f.t_us = t;
	x.f.picture_us = picture;
	x.f.flags = flags;
	x.f.time_global = tg;
	x.f.time_delta = td;
	x.f.frame = ++s_frame;
	x.f.epoch = epoch;
	return x;
}
static SFact LoadStep() { SFact f = {}; f.kind = 1; return f; }
static SFact Broken() { SFact f = {}; f.kind = 2; return f; }

static void build(CPaceMap& w, const std::vector<SFact>& f, uint64_t limit = kLimit)
{
	w.Begin(limit);
	for (size_t i = 0; i < f.size(); ++i) {
		if (f[i].kind == 1) w.LoadStep();
		else if (f[i].kind == 2) w.Break();
		else w.Frame(f[i].f);
	}
	w.End();
}

static void test_identity()
{
	CPaceMap w;
	check(w.IsIdentity() && w.Knots() == 0 && w.Memory() == 0, "identity: a new map holds nothing");
	const uint64_t ts[] = { 0, 1, 999999, 642141349, uint64_t(1) << 40 };
	for (uint64_t t : ts)
		check(w.Map(t) == t && w.Unmap(t) == t && w.UnmapCeil(t) == t, "identity at " + num(int64_t(t)));
	check(w.RemovedUs(5, 900) == 0, "identity removes nothing");
	// Only real pieces: the identity again, nothing held.
	std::vector<SFact> f;
	for (uint32_t i = 0; i < 100; ++i) f.push_back(F(1000000 + i * 15000, 5000, kGame | FRF_PAUSED));
	build(w, f);
	check(w.IsIdentity() && w.Memory() == 0, "identity: paused frames only");
	check(w.Map(1500000) == 1500000, "identity: paused frames keep their time");
}

// Frames every 15 ms of QPC that advance the game by 10 ms each: 10 ms per frame paced.
static void test_lockstep()
{
	CPaceMap w;
	std::vector<SFact> f;
	const uint64_t t0 = 3000000;
	for (uint32_t i = 0; i <= 100; ++i) f.push_back(F(t0 + i * 15000, 40000 + i * 10));
	build(w, f);
	check(!w.IsIdentity(), "lockstep: not the identity");
	check(w.Map(t0) == t0 && w.Map(t0 - 7) == t0 - 7 && w.Map(5) == 5, "lockstep: before the first knot the time stays");
	bool exact = true;
	for (uint32_t i = 0; i <= 100; ++i)
		exact &= w.Map(t0 + i * 15000) == t0 + i * 10000 && w.UnmapCeil(t0 + i * 10000) == t0 + i * 15000;
	check(exact, "lockstep: 10 ms per frame paced, and back");
	check(w.Map(t0 + 7500) == t0 + 5000, "lockstep: half a frame is half a step");
	check(w.Map(t0 + 1500000 + 777) == t0 + 1000000 + 777, "lockstep: after the last knot the slope is 1");
	check(w.Unmap(t0 + 1000000 + 777) == t0 + 1500000 + 777, "lockstep: Unmap after the last knot");
	// Unmap is the largest file time that maps at or before: 1.5 file us per paced us here.
	check(w.Unmap(t0 + 10000) == t0 + 15001 && w.Map(t0 + 15001) == t0 + 10000 && w.Map(t0 + 15002) == t0 + 10001,
		"lockstep: Unmap rounds to the largest x (" + num(int64_t(w.Unmap(t0 + 10000) - t0)) + ")");
	check(w.RemovedUs(t0, t0 + 1500000) == 500000 && w.RemovedUs(0, t0) == 0, "lockstep: RemovedUs " + num(w.RemovedUs(t0, t0 + 1500000)));
	check(w.RemovedUs(t0 + 1500000, t0 + 9000000) == 0, "lockstep: nothing removed after the last knot");
	// Without pictures a knot stands at the F record of every fifth frame.
	check(w.Knots() == 21 && w.Memory() >= 21 * 16, "lockstep: a knot per five frames without pictures (" + num(w.Knots()) + ")");
}

// Knots at the pictures: a picture taken 2 to 9 ms after its F record still lands exactly a tick after the one before.
static void test_pictures()
{
	std::mt19937 rng(3);
	CPaceMap w;
	std::vector<SFact> f;
	std::vector<uint64_t> pics;
	const uint64_t t0 = 5000000;
	uint64_t t = t0;
	for (uint32_t i = 0; i <= 50; ++i) {
		const uint64_t pic = t + 2000 + rng() % 7000;
		pics.push_back(pic);
		f.push_back(F(t, 100 + i * 10, kGame, 0, pic));
		t = pic + 1000 + rng() % 12000;
	}
	build(w, f);
	bool even = true;
	for (uint32_t i = 0; i <= 50; ++i) even &= w.Map(pics[i]) == pics[0] + i * 10000;
	check(even, "pictures: every picture a tick after the one before");
	check(w.Map(t0) == t0 && w.Map(pics[0]) == pics[0], "pictures: the first knot is the first picture");
	check(w.Knots() == 51, "pictures: one knot per picture (" + num(w.Knots()) + ")");

	// A frame without a picture inside a paced run: its step joins the next picture.
	CPaceMap g;
	build(g, { F(0, 0, kGame, 0, 4000), F(10000, 10, kGame, 0, 14000), F(20000, 20, kGame, 0, kNo), F(30000, 30, kGame, 0, 33000),
		F(40000, 40, kGame, 0, 44000) });
	check(g.Knots() == 4 && g.Map(33000) == 4000 + 30000 && g.Map(44000) == 4000 + 40000, "pictures: a frame without one gets no knot (" +
		num(g.Knots()) + ", " + num(int64_t(g.Map(33000))) + ")");
	// ... and before a real frame its step gets the knot of its F record.
	CPaceMap h;
	build(h, { F(0, 0, kGame, 0, 4000), F(10000, 10, kGame, 0, kNo), F(30000, 10, kGame | FRF_PAUSED, 0, 34000) });
	check(h.Knots() == 3 && h.Map(10000) == 14000 && h.Map(34000) == 38000, "pictures: a carried step before a real frame (" +
		num(int64_t(h.Map(10000))) + ", " + num(int64_t(h.Map(34000))) + ")");
	// A picture outside its frame (at or before its F record) is not one.
	CPaceMap k;
	build(k, { F(0, 0), F(10000, 10, kGame, 0, 9000), F(20000, 20) });
	check(k.Map(10000) == 10000 && k.Map(20000) == 20000, "pictures: one before its F record is ignored");
}

// Two frames a, b 30 ms of QPC apart: paced 10 ms or real 30 ms.
static int64_t piece(const std::vector<SFact>& f)
{
	CPaceMap w;
	build(w, f);
	uint64_t a = 0, b = 0;
	bool first = true;
	for (size_t i = 0; i < f.size(); ++i)
		if (f[i].kind == 0) {
			if (first) a = f[i].f.t_us;
			b = f[i].f.t_us;
			first = false;
		}
	return int64_t(w.Map(b) - w.Map(a));
}

static void test_real_pieces()
{
	const uint64_t a = 10000000, b = a + 30000;
	struct SCase { const char* what; uint32_t fa, fb; int64_t want; };
	const SCase cases[] = {
		{ "both in game", kGame, kGame, 10000 },
		{ "a paused", kGame | FRF_PAUSED, kGame, 30000 },
		{ "b paused", kGame, kGame | FRF_PAUSED, 30000 },
		{ "a precache", kGame | FRF_PRECACHE, kGame, 30000 },
		{ "b precache", kGame, kGame | FRF_PRECACHE, 30000 },
		{ "a menu", kGame | FRF_MENU, kGame, 30000 },
		{ "b menu", kGame, kGame | FRF_MENU, 30000 },
		{ "a no level", kGame & ~FRF_LEVEL_READY, kGame, 30000 },
		{ "b no level", kGame, kGame & ~FRF_LEVEL_READY, 30000 },
		{ "a timer branch", kGame & ~FRF_DRIVEN_BRANCH, kGame, 30000 },
		{ "b timer branch", kGame, kGame & ~FRF_DRIVEN_BRANCH, 30000 },
		{ "both timer branch", kGame & ~FRF_DRIVEN_BRANCH, kGame & ~FRF_DRIVEN_BRANCH, 30000 },
		{ "constant fps", (kGame & ~FRF_DRIVEN_BRANCH) | FRF_CONSTANT_FPS, (kGame & ~FRF_DRIVEN_BRANCH) | FRF_CONSTANT_FPS, 30000 },
	};
	for (const SCase& c : cases) {
		const int64_t got = piece({ F(a, 5000, c.fa), F(b, 5010, c.fb) });
		check(got == c.want, std::string("real pieces: ") + c.what + " lasts " + num(got));
	}
	check(piece({ F(a, 5000), LoadStep(), F(b, 5010) }) == 30000, "real pieces: a LOADSTEP between");
	check(piece({ F(a, 5000), LoadStep(), LoadStep(), F(b, 5010), F(b + 30000, 5020) }) == 30000 + 10000,
		"real pieces: a LOADSTEP holds for one piece only");
	check(piece({ F(a, 5000), F(b, 5010, kGame, 1) }) == 30000, "real pieces: another epoch");
	check(piece({ F(a, 5000), Broken(), F(b, 5010) }) == 30000, "real pieces: a break between");
	check(piece({ F(a, 5000), F(b, 5000) }) == 30000, "real pieces: dTG 0");
	check(piece({ F(a, 5000), F(b, 4990) }) == 30000, "real pieces: dTG below 0");
	check(piece({ F(a, 5000), F(b, 5251, kGame, 0, kNo, 251) }) == 30000, "real pieces: dTG 251 ms");
	check(piece({ F(a, 5000), F(b, 5250, kGame, 0, kNo, 250) }) == 250000, "paced pieces: dTG 250 ms");
	check(piece({ F(a, 5000), F(b, 5015) }) == 30000, "real pieces: dTG is not the tick (a clock jump)");
	check(piece({ F(a, 5000), F(b, 5010, kGame, 0, kNo, 0) }) == 30000, "real pieces: time_delta 0");
	check(piece({ F(a, 0xFFFFFFF0u), F(b, 0) }) == 30000, "real pieces: dwTimeGlobal wraps");
	check(piece({ F(a, 5000), F(b, 5010), F(b + 30000, 5020) }) == 20000, "paced pieces: two");
	{
		// Two engine frames behind one F (a refused record): twice the tick.
		std::vector<SFact> f = { F(a, 5000), F(b, 5020) };
		f[1].f.frame = f[0].f.frame + 2;
		check(piece(f) == 20000, "paced pieces: an F for two frames");
	}
	// No jump rule: an F at the time of the one before, or earlier, is real.
	{
		CPaceMap w;
		build(w, { F(a, 5000), F(a, 5010), F(b, 5020) });
		check(w.Map(a) == a && w.Map(b) == a + 10000, "real pieces: an F at the same time adds nothing, the next is paced (" +
			num(int64_t(w.Map(b) - a)) + ")");
	}
	check(piece({ F(a, 5000), F(a - 100, 5010), F(b, 5020) }) == 30000, "real pieces: time going back");
}

static void test_sentinels()
{
	CPaceMap w;
	build(w, { F(1000, 10), F(31000, 20), F(61000, 30) });
	check(!w.IsIdentity(), "sentinels: a map");
	check(w.Map(UINT64_MAX) == UINT64_MAX && w.Unmap(UINT64_MAX) == UINT64_MAX, "sentinels: ~0 passes");
	check(w.UnmapCeil(UINT64_MAX) == UINT64_MAX, "sentinels: ~0 passes the ceiling");
	check(w.Map(uint64_t(1) << 63) == uint64_t(1) << 63, "sentinels: 2^63 passes");
	check(w.MapSigned(INT64_MIN) == INT64_MIN && w.MapSigned(-5) == -5, "sentinels: negative signed times pass");
	check(w.MapSigned(61000) == 21000 && w.MapSigned(0) == 0, "sentinels: MapSigned maps the rest");
	check(w.Map(0) == 0 && w.Unmap(0) == 0, "sentinels: 0 stays 0");
}

static void test_merge()
{
	CPaceMap w;
	std::vector<SFact> f;
	uint64_t t = 1000000;
	uint32_t tg = 100;
	f.push_back(F(t, tg));
	f.push_back(F(t += 20000, tg += 10));						// paced
	for (int i = 0; i < 100; ++i) f.push_back(F(t += 13000, tg, kGame | FRF_PAUSED));	// real, merged
	f.push_back(F(t += 20000, tg += 10));						// real: the frame before was paused
	f.push_back(F(t += 20000, tg += 10));						// paced
	build(w, f);
	check(w.Knots() == 4, "merge: knots " + num(w.Knots()) + ", want 4");
	check(w.Map(t) == t - 20000, "merge: the end " + num(int64_t(t - w.Map(t))));
}

// Random takes: Map is monotone, Unmap is the largest x with Map(x) <= p, the ceiling the smallest with Map(x) >= p.
static void test_random()
{
	std::mt19937 rng(11);
	int bad_mono = 0, bad_unmap = 0, bad_ceil = 0, bad_range = 0;
	for (int take = 0; take < 200; ++take) {
		std::vector<SFact> f;
		uint64_t t = rng() % 5000000;
		uint32_t tg = rng();
		uint32_t epoch = 0;
		const int n = 1 + int(rng() % 300);
		std::vector<uint64_t> times;
		for (int i = 0; i < n; ++i) {
			const uint32_t r = rng() % 100;
			if (r < 3) f.push_back(LoadStep());
			else if (r < 5) f.push_back(Broken());
			else if (r < 6) ++epoch;
			const uint32_t step = r < 10 ? 0 : r < 80 ? 10 : r < 90 ? rng() % 300 : rng() % 100000;
			const uint64_t dt = r < 8 ? 0 : r < 95 ? 1 + rng() % 40000 : 1 + rng() % 8000000;
			t += dt;
			tg += step;
			uint32_t flags = kGame;
			if (rng() % 20 == 0) flags |= FRF_PAUSED;
			if (rng() % 30 == 0) flags |= FRF_PRECACHE;
			if (rng() % 40 == 0) flags &= ~FRF_LEVEL_READY;
			const uint64_t pic = rng() % 3 ? t + 1 + rng() % 20000 : kNo;
			f.push_back(F(t, tg, flags, epoch, pic, rng() % 4 ? (step ? step : 10) : 10));
			times.push_back(t);
		}
		CPaceMap w;
		build(w, f);
		std::vector<uint64_t> xs;
		for (int i = 0; i < 400; ++i) xs.push_back(rng() % (t + 100000));
		for (uint64_t k : times) { xs.push_back(k); if (k) xs.push_back(k - 1); xs.push_back(k + 1); xs.push_back(w.Map(k)); }
		std::sort(xs.begin(), xs.end());
		uint64_t pm = 0, pu = 0;
		for (size_t i = 0; i < xs.size(); ++i) {
			const uint64_t x = xs[i], m = w.Map(x), u = w.Unmap(x), uc = w.UnmapCeil(x);
			if (i && (m < pm || u < pu) && ++bad_mono < 4)
				check(false, "random: not monotone at " + num(int64_t(x)));
			pm = m;
			pu = u;
			if (!(w.Map(u) <= x && w.Map(u + 1) > x && w.Unmap(m) >= x) && ++bad_unmap < 4)
				check(false, "random: Unmap at " + num(int64_t(x)));
			if (!(w.Map(uc) >= x && (uc == 0 || w.Map(uc - 1) < x)) && ++bad_ceil < 4)
				check(false, "random: ceiling at " + num(int64_t(x)));
		}
		// p in [W(a), W(b)) exactly when Unmap(p) in [a, b).
		for (int i = 0; i < 200; ++i) {
			uint64_t a = xs[rng() % xs.size()], b = xs[rng() % xs.size()];
			if (a > b) std::swap(a, b);
			const uint64_t p = rng() % (t + 100000);
			const bool in_p = p >= w.Map(a) && p < w.Map(b), in_f = w.Unmap(p) >= a && w.Unmap(p) < b;
			if (in_p != in_f && ++bad_range < 4)
				check(false, "random: range at " + num(int64_t(p)));
		}
		const uint64_t a = xs[xs.size() / 3], b = xs[xs.size() * 2 / 3];
		check(w.RemovedUs(a, b) == int64_t(b - a) - (int64_t(w.Map(b)) - int64_t(w.Map(a))), "random: RemovedUs");
	}
	check(bad_mono == 0, "random: monotone");
	check(bad_unmap == 0, "random: Unmap is the largest x with Map(x) <= p");
	check(bad_ceil == 0, "random: ceilings");
	check(bad_range == 0, "random: ranges map onto ranges");
}

static void test_limits()
{
	// The memory limit: the knots do not fit, W is the identity.
	CPaceMap w;
	std::vector<SFact> f;
	for (uint32_t i = 0; i < 1000; ++i) f.push_back(F(i * 15000, i * 10));
	w.Begin(512);
	bool all = true;
	for (const SFact& x : f) all &= w.Frame(x.f);
	w.End();
	check(!all && w.IsIdentity() && w.Memory() == 0, "limits: too many knots give the identity");
	// A paced piece over a huge stretch of QPC: the product needs 128 bits.
	CPaceMap h;
	const uint64_t a = 1000, b = a + (uint64_t(1) << 61);
	build(h, { F(a, 10), F(b, 260, kGame, 0, kNo, 250) });
	check(h.Map(a + (b - a) / 2) == a + 125000, "limits: half of a huge piece is half its step (" + num(int64_t(h.Map(a + (b - a) / 2))) + ")");
	check(h.UnmapCeil(a + 125000) == a + (b - a) / 2, "limits: and back");
	check(h.Unmap(a + 125000) == a + (b - a) / 2 + (b - a) / 250000, "limits: the largest x of a paced us");
	check(h.Map(b) == a + 250000 && h.Map(b + 5) == a + 250005, "limits: the end of a huge piece");
	check(h.Map((uint64_t(1) << 63) - 1) == (uint64_t(1) << 63) - 1 - (b - a) + 250000, "limits: the largest time");
	// Rebuilding forgets the old map.
	build(h, { F(5, 10) });
	check(h.IsIdentity(), "limits: a new build forgets the old one");
}

// Review of the branch, findings 4 and 5: times near 2^63 stop the building (identity, End says so), no product or sum
// overflows, and W takes at most 32 MiB or half of the reader's memory that is left.
static void test_hostile()
{
	const uint64_t top = uint64_t(1) << 62, high = uint64_t(1) << 63;
	// The review's take: 60 000 paced frames 3 us apart from 2^63 - 200 000.
	{
		CPaceMap w;
		std::vector<SFact> f;
		for (uint32_t i = 0; i < 60000; ++i) f.push_back(F(high - 200000 + i * 3, 5000 + i * 10));
		w.Begin(kLimit * 64);
		for (const SFact& x : f) w.Frame(x.f);
		const bool ended = w.End();
		check(!ended && w.IsIdentity(), "hostile: F records near 2^63 give the identity and End says so");
		const uint64_t base = high - 200000;
		check(w.Map(base + 179999) == base + 179999 && w.Map(base + 179999) < high, "hostile: a time stays a time");
	}
	// F records below 2^62 whose paced time would pass it (frames 1 us apart, 250 ms each).
	{
		CPaceMap w;
		std::vector<SFact> f;
		for (uint32_t i = 0; i < 2000; ++i) f.push_back(F(top - 100000 + i, 5000 + i * 250, kGame, 0, kNo, 250));
		build(w, f);
		check(w.IsIdentity(), "hostile: a paced time past 2^62 gives the identity");
	}
	// An F at 2^62 after a good map: the identity, not half a map.
	{
		CPaceMap w;
		w.Begin(kLimit);
		bool all = true;
		for (uint32_t i = 0; i < 10; ++i) all &= w.Frame(F(1000000 + i * 15000, 100 + i * 10).f);
		const bool late = w.Frame(F(top, 300).f);
		check(all && !late && !w.End() && w.IsIdentity(), "hostile: an F at 2^62 stops the building");
	}
	// Frame numbers far apart with a large tick: the pair is real, the check does not multiply them.
	{
		CPaceMap w;
		SFact a = F(1000000, 5000), b = F(1015000, 5010, kGame, 0, kNo, 0xFFFFFFFFu);
		a.f.frame = 1;
		b.f.frame = 0x80000001u;
		build(w, { a, b });
		check(w.IsIdentity() && w.Map(1015000) == 1015000, "hostile: far frame numbers stay real");
	}
	// A map whose paced time runs ahead of the file time (fast frames): Map and Unmap stay below 2^63 up to the top.
	{
		CPaceMap w;
		std::vector<SFact> f;
		for (uint32_t i = 0; i <= 20; ++i) f.push_back(F(1000000 + i * 1000, 100 + i * 10));
		build(w, f);
		check(!w.IsIdentity() && w.Map(1020000) == 1200000, "hostile: a fast map (" + num(int64_t(w.Map(1020000))) + ")");
		const uint64_t xs[] = { high - 1000000, high - 180001, high - 180000, high - 179999, high - 2, high - 1 };
		bool below = true, mono = true;
		uint64_t before = 0;
		for (uint64_t x : xs) {
			const uint64_t m = w.Map(x), u = w.Unmap(x);
			below &= m < high && u < high;
			mono &= m >= before;
			before = m;
		}
		check(below && mono, "hostile: Map and Unmap stay times at the top, Map monotone");
		check(w.Map(high - 1) == high - 1 && w.Map(high - 180001) == high - 1 && w.Unmap(high - 2) == high - 2 - 180000, "hostile: the top (" +
			num(int64_t(w.Unmap(high - 2) - (high - 180000))) + ")");
	}
	// The budget: 32 MiB at most, and half of what is left.
	check(PaceBudget(0) == 0 && PaceBudget(1000) == 500 && PaceBudget(uint64_t(40) << 20) == uint64_t(20) << 20 &&
		PaceBudget(uint64_t(200) << 20) == uint64_t(32) << 20 && PaceBudget(UINT64_MAX) == uint64_t(32) << 20, "budget: min(32 MiB, half)");
	{
		CPaceMap w;
		std::vector<SFact> f;
		for (uint32_t i = 0; i < 1000; ++i) f.push_back(F(1000000 + i * 15000, 100 + i * 10, kGame, 0, 1000000 + i * 15000 + 3000));
		build(w, f, PaceBudget(16 * 1000));		// 8000 bytes: 500 knots, 1000 are needed (one per picture)
		check(w.IsIdentity() && w.Memory() == 0, "budget: over it the identity");
		build(w, f, PaceBudget(64 * 1000));
		check(!w.IsIdentity() && w.Memory() <= 32 * 1000, "budget: within it a map of " + num(int64_t(w.Memory())) + " bytes");
	}
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	test_identity();
	test_lockstep();
	test_pictures();
	test_real_pieces();
	test_sentinels();
	test_merge();
	test_random();
	test_limits();
	test_hostile();
	printf("%s: %d checks, %d failed\n", g_failed ? "FAILED" : "passed", g_checks, g_failed);
	return g_failed ? 1 : 0;
}
