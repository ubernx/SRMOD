// Standalone test of xrGame/srm_ui/SrmSpeedMap (spec H.7, L.1). From Git Bash at the root of the repository:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_speed_test /O2"
//   intermediate/srm_tests_bin/srm_speed_test/srm_speed_test.exe
//
// and a second time with "/arch:SSE /fp:fast /DSRM_TEST_X87_24". Both builds must print the same hash.

#include <stdio.h>
#include <float.h>
#include <math.h>
#include <chrono>
#include "xrGame/srm_ui/SrmSpeedMap.inl"

using namespace srmui;

static int g_fail = 0;
#define CHECK(cond) check((cond), #cond, __LINE__)
static void check(bool ok, const char* what, int line)
{
	if (ok) return;
	if (++g_fail <= 40) printf("  FAIL line %d: %s\n", line, what);
}

// Reference values need more precision than the code under test may use.
struct SWide
{
	unsigned old;
	SWide()		{ old = _control87(0, 0); _control87(_PC_53, _MCW_PC); }
	~SWide()	{ _control87(old, _MCW_PC); }
};

static uint64_t g_rng = 0x9E3779B97F4A7C15ull;
static uint64_t rnd() { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 7; g_rng ^= g_rng << 17; return g_rng; }
static int64_t below(int64_t n) { return (int64_t)(rnd() % (uint64_t)n); }

static uint64_t g_hash = 14695981039346656037ull;
static void hash(int64_t v) { for (int i = 0; i < 8; ++i) { g_hash ^= (uint8_t)(v >> (8 * i)); g_hash *= 1099511628211ull; } }

static const int64_t kSecond = 1000000, kHour = 3600 * kSecond;

static void test_mul_div()
{
	CHECK(MulDivFloor(7, 3, 2) == 10);
	CHECK(MulDivFloor(0, 5, 9) == 0);
	CHECK(MulDivFloor(864000000000LL, 864000000000LL, 864000000000LL) == 864000000000LL);
	CHECK(MulDivFloor(1000000000000000LL, 1000000000000000LL, 3000000000000000LL) == 333333333333333LL);
	CHECK(MulDivFloor(999999999999999LL, 3000000000000001LL, 3000000000000000LL) == 999999999999999LL);
	// Exact multiples whose product does not fit into 64 bits.
	CHECK(MulDivFloor((int64_t)1 << 61, 4, (int64_t)1 << 62) == 2);
	CHECK(MulDivFloor((int64_t)1 << 40, (int64_t)3 << 40, (int64_t)3 << 39) == (int64_t)1 << 41);
	for (int i = 0; i < 100000; ++i)
	{
		// floor(a * b / c) is known when a = c * x + y: b * x + floor(b * y / c), the last part small.
		const int64_t c = 1 + below((int64_t)1 << 40), x = below(1 << 20), y = below(1 << 20) % c, b = 1 + below((int64_t)1 << 42);
		CHECK(MulDivFloor(c * x + y, b, c) == b * x + b * y / c);
	}
}

static void test_no_keys_and_one_key()
{
	CSpeedMap m;
	CHECK(m.FilmOfDemo(123456789) == 123456789 && m.DemoOfFilm(-5) == -5 && m.SpeedAt(0) == 1);
	CHECK(m.Build(0, 0));
	SSpeedKey half = { 5 * kSecond, 0.5f };
	CHECK(m.Build(&half, 1));
	CHECK(m.FilmOfDemo(0) == 0 && m.FilmOfDemo(5 * kSecond) == 10 * kSecond && m.FilmOfDemo(10 * kHour) == 20 * kHour);
	CHECK(m.DemoOfFilm(20 * kHour) == 10 * kHour && m.FilmOfDemo(-3) == -6 && m.DemoOfFilm(0) == 0);
	SSpeedKey fast = { 5 * kSecond, 8.f };
	CHECK(m.Build(&fast, 1));
	CHECK(m.FilmOfDemo(8 * kHour + 7) == kHour && m.FilmOfDemo(8 * kHour + 8) == kHour + 1);
	CHECK(m.DemoOfFilm(0) == 0 && m.FilmOfDemo(-1) == -1 && m.FilmOfDemo(-8) == -1 && m.DemoOfFilm(-1) == -8 && m.DemoOfFilm(-100) == -800 && m.DemoOfFilm(kHour) == 8 * kHour);
}

static void test_bad_keys()
{
	CSpeedMap m;
	const uint32_t nan_bits = 0x7FC00000, inf_bits = 0x7F800000;
	float nan, inf; memcpy(&nan, &nan_bits, 4); memcpy(&inf, &inf_bits, 4);
	const float bad[] = { 0, 0.049f, 8.01f, -1, nan, inf, -inf };
	for (int i = 0; i < 7; ++i) { SSpeedKey k = { 0, bad[i] }; CHECK(!m.Build(&k, 1)); }
	SSpeedKey same[2] = { { 5, 1 }, { 5, 2 } };
	CHECK(!m.Build(same, 2));
	SSpeedKey back[2] = { { 5, 1 }, { 4, 2 } };
	CHECK(!m.Build(back, 2));
	SSpeedKey early = { -1, 1 }, late = { kCamMaxTime + 1, 1 };
	CHECK(!m.Build(&early, 1) && !m.Build(&late, 1));
	CHECK(!m.Build(&early, -1) && !m.Build(0, 1) && !m.Build(&early, kSpeedMaxKeys + 1));
	CHECK(m.FilmOfDemo(77) == 77);
	SSpeedKey limits[2] = { { 0, kSpeedMin }, { kCamMaxTime, kSpeedMax } };
	CHECK(m.Build(limits, 2));
}

// Film and demo time agree to the microsecond, at t and around it.
static void agree(const CSpeedMap& m, int64_t t)
{
	const int64_t f = m.FilmOfDemo(t), back = m.DemoOfFilm(f);
	hash(f); hash(back);
	CHECK(m.FilmOfDemo(t + 1) >= f);
	CHECK(back <= t && m.FilmOfDemo(back) == f);                      // the first time with this film time
	if (m.SpeedAt(t) <= 0.9999f && m.SpeedAt(t - 1) <= 0.9999f) CHECK(back == t);
	else CHECK(t - back <= 8);
	const int64_t r = m.DemoOfFilm(f + 1);
	CHECK(r > t && m.FilmOfDemo(r) >= f + 1 && m.FilmOfDemo(r - 1) < f + 1);
	if (m.SpeedAt(r) >= 1.0001f && m.SpeedAt(r - 1) >= 1.0001f) CHECK(m.FilmOfDemo(r) == f + 1);
}

static void test_inverse()
{
	// A 10 hour take: long ramps, short ones, intervals shorter than the table, equal neighbours.
	const SSpeedKey take[] = { { 3 * kSecond, 1 }, { 4 * kSecond, 0.25f }, { 6 * kSecond, 0.25f }, { 6 * kSecond + 100, 4 },
		{ kHour, 0.05f }, { 2 * kHour, 8 }, { 2 * kHour + 1, 0.3f }, { 5 * kHour, 1.7f }, { 5 * kHour + 2 * kSecond, 1 }, { 10 * kHour, 0.05f } };
	CSpeedMap m;
	const int n = sizeof(take) / sizeof(take[0]);
	CHECK(m.Build(take, n));
	for (int i = 0; i < n; ++i) for (int64_t d = -300; d <= 300; ++d) agree(m, take[i].t_us + d);
	for (int i = 0; i < 200000; ++i) agree(m, below(11 * kHour));
	for (int i = 0; i < 2000; ++i) agree(m, 6 * kSecond - 50 + below(200));
	const SSpeedKey longest[2] = { { 0, 0.05f }, { kCamMaxTime, 8 } };
	CHECK(m.Build(longest, 2));
	for (int i = 0; i < 100000; ++i) agree(m, below(kCamMaxTime));
	for (int k = 0; k < 300; ++k)
	{
		SSpeedKey r[12];
		int64_t t = below(kHour);
		for (int i = 0; i < 12; ++i)
		{
			r[i].t_us = t; r[i].v = 0.05f + (float)below(7950) * 0.001f;
			t += 1 + below(i & 1 ? 1000 : 20 * 60 * kSecond);
		}
		CHECK(m.Build(r, 12));
		for (int i = 0; i < 200; ++i) agree(m, below(t + kSecond));
	}
}

// Against the integral itself, by Simpson in 53 bits.
static void test_integral()
{
	const float pair[][2] = { { 1, 0.25f }, { 0.25f, 1 }, { 1, 2 }, { 0.5f, 4 }, { 8, 0.05f } };
	for (int p = 0; p < 5; ++p)
	{
		const int64_t length = 10 * kSecond;
		const SSpeedKey key[2] = { { kSecond, pair[p][0] }, { kSecond + length, pair[p][1] } };
		CSpeedMap m;
		CHECK(m.Build(key, 2));
		const int steps = 4096;
		int64_t film[steps / 16 + 1];
		for (int i = 0; i <= steps / 16; ++i) film[i] = m.FilmOfDemo(kSecond + length * i / (steps / 16)) - m.FilmOfDemo(kSecond);
		SWide wide;
		volatile double sum = 0;
		double worst = 0, end = 0;
		for (int i = 0; i < steps; ++i)
		{
			double f[3];
			for (int j = 0; j < 3; ++j)
			{
				const double x = (i + j * 0.5) / steps;
				f[j] = 1 / (pair[p][0] + ((double)pair[p][1] - pair[p][0]) * x * x * (3 - 2 * x));
			}
			sum = sum + (f[0] + 4 * f[1] + f[2]) / 6 * ((double)length / steps);
			if ((i + 1) % 16 == 0)
			{
				end = fabs(sum - (double)film[(i + 1) / 16]);
				if (end > worst) worst = end;
			}
		}
		printf("  v %.2f to %.2f over 10 s: %.1f us off at most, %.1f us at the end\n", pair[p][0], pair[p][1], worst, end);
		CHECK(worst < (p < 4 ? 200 : 6000));
		CHECK(end < (p < 4 ? 3 : 10));
	}
}

static void test_speed_at()
{
	const SSpeedKey key[2] = { { kSecond, 1 }, { 3 * kSecond, 0.5f } };
	CSpeedMap m;
	CHECK(m.Build(key, 2));
	CHECK(m.SpeedAt(0) == 1 && m.SpeedAt(9 * kSecond) == 0.5f && fabsf(m.SpeedAt(2 * kSecond) - 0.75f) < 1e-6f);
	// The slope of the film time is 1 / v.
	for (int64_t t = kSecond; t < 3 * kSecond; t += 10007)
	{
		const float slope = (float)(m.FilmOfDemo(t + 1000) - m.FilmOfDemo(t - 1000)) / 2000.f;
		CHECK(fabsf(slope * m.SpeedAt(t) - 1) < 0.002f);
	}
}

static void test_frame_times()
{
	// 60000/1001 over one hour and more: 60000 frames are 1001 s, always.
	for (int64_t k = 0; k <= 40; ++k) CHECK(CSpeedMap::FrameTime(60000 * k, 60000, 1001) == 1001 * kSecond * k);
	int64_t last = -1;
	for (int64_t n = 0; n < 216000; ++n)
	{
		const int64_t t = CSpeedMap::FrameTime(n, 60000, 1001);
		CHECK(t * 60000 <= n * 1001 * kSecond && (t + 1) * 60000 > n * 1001 * kSecond);
		CHECK(t - last >= 16683 - (n == 0 ? 16682 : 0));
		last = t;
		hash(t);
	}
	CHECK(CSpeedMap::FrameTime(8640000, 240, 1) == 10 * kHour);
	CHECK(CSpeedMap::FrameTime(5 * 64 + 63, 60 * 64, 1) == 5 * 1000000 / 60 + 16406);
	CHECK(CSpeedMap::FrameTime(0, 60, 1) == 0 && CSpeedMap::FrameTime(3, 0, 1) == 0);
	// Output frames through a speed map: demo times rise, film times are met.
	const SSpeedKey key[2] = { { kSecond, 1 }, { 3 * kSecond, 0.1f } };
	CSpeedMap m;
	CHECK(m.Build(key, 2));
	int64_t demo = -1;
	for (int64_t n = 0; n < 1200; ++n)
	{
		const int64_t t = m.DemoOfFilm(CSpeedMap::FrameTime(n, 60, 1));
		CHECK(t > demo);
		demo = t;
	}
}

static void perf()
{
	const SSpeedKey key[3] = { { 0, 1 }, { kHour, 0.1f }, { 10 * kHour, 4 } };
	CSpeedMap m;
	m.Build(key, 3);
	int64_t sum = 0;
	const auto a = std::chrono::steady_clock::now();
	for (int i = 0; i < 100000; ++i) sum += m.FilmOfDemo(i * 360000ll);
	const auto b = std::chrono::steady_clock::now();
	for (int i = 0; i < 100000; ++i) sum += m.DemoOfFilm(i * 360000ll);
	const auto c = std::chrono::steady_clock::now();
	printf("  FilmOfDemo %d ns, DemoOfFilm %d ns (%d)\n", (int)(std::chrono::duration_cast<std::chrono::nanoseconds>(b - a).count() / 100000),
		(int)(std::chrono::duration_cast<std::chrono::nanoseconds>(c - b).count() / 100000), (int)(sum & 1));
}

static void run(const char* name, void (*test)())
{
	const int before = g_fail;
	test();
	printf("%s: %s\n", g_fail == before ? "ok" : "FAIL", name);
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	run("mul_div", test_mul_div);
	run("no_keys_and_one_key", test_no_keys_and_one_key);
	run("bad_keys", test_bad_keys);
	run("inverse", test_inverse);
	run("integral", test_integral);
	run("speed_at", test_speed_at);
	run("frame_times", test_frame_times);
	run("perf", perf);
	printf("hash %016llx\n", (unsigned long long)g_hash);
	if (g_fail) { printf("FAILED: %d checks\n", g_fail); return 1; }
	printf("all ok\n");
	return 0;
}
