// Standalone test of xrGame/srm_demo/play/SrmFilm (spec H.7, I.4, I.10): the times of a film, the count of sub-frames, names.
// From Git Bash at the root of the repository, the second one as the game calculates:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_film_test ../xrGame/srm_demo/play/SrmFilm.cpp ../../xrSound/SrmMixer.cpp"
//   (the same with /arch:SSE /fp:fast /DSRM_TEST_X87_24)
//   intermediate/srm_tests_bin/srm_film_test/srm_film_test.exe

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "xrGame/srm_demo/play/SrmFilm.h"
#include "xrGame/srm_ui/SrmSpeedMap.inl"
#include "srm_encode/SrmEncShared.h"
#include "../../xrSound/SrmMixer.h"

using namespace srmd::play;
using srmui::SSpeedKey;

static int g_fail = 0, g_checks = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond) && ++g_fail <= 40) printf("  FAIL line %d: %s\n", __LINE__, #cond); } while (0)

static void test_clock()
{
	// 60000/1001 for ten hours: a whole number of frames every 1001 s, so no drift at all there.
	CFilm f;
	CHECK(f.Build(0, 36036LL * 1000000, 0, 0, 0, 0, 60000, 1001, 180));
	CHECK(f.Frames() == 36LL * 60000);
	for (int i = 0; i <= 36; ++i)
		CHECK(f.FilmTime(i * 60000LL, 0, 1) == i * 1001LL * 1000000);
	for (int64_t n = 0; n < f.Frames(); n += 9973)
	{
		CHECK(f.FilmTime(n, 0, 1) == n * 1001000000LL / 60000);
		CHECK(f.FilmTime(n, 0, 16) == f.FilmTime(n, 0, 1) && f.FilmTime(n, 0, 1) == srmui::CSpeedMap::FrameTime(n, 60000, 1001));
		CHECK(f.At(f.FilmTime(n, 0, 1)).t_us == f.FilmTime(n, 0, 1));
	}
	// The frames that a range gives: exact lengths, one microsecond more and less.
	CHECK(f.Build(5000000, 10000000, 0, 0, 0, 0, 60, 1, 180) && f.Frames() == 300);
	CHECK(f.Build(5000000, 10000001, 0, 0, 0, 0, 60, 1, 180) && f.Frames() == 301);
	CHECK(f.Build(5000000, 9999999, 0, 0, 0, 0, 60, 1, 180) && f.Frames() == 300);
	CHECK(f.Build(5000000, 5000001, 0, 0, 0, 0, 60, 1, 180) && f.Frames() == 1);
	CHECK(f.Build(0, 2002000, 0, 0, 0, 0, 60000, 1001, 180) && f.Frames() == 120);
	CHECK(!f.Build(5, 5, 0, 0, 0, 0, 60, 1, 180) && !f.Build(0, 5, 0, 0, 0, 0, 0, 1, 180) && !f.Build(0, 5, 0, 0, 0, 0, 60, 1, 361));
	CHECK(!f.Build(-1, 5, 0, 0, 0, 0, 60, 1, 180) && f.Frames() == 0);
}

static void test_shutter()
{
	CFilm f;
	CHECK(f.Build(1000000, 3000000, 0, 0, 0, 0, 50, 1, 180));
	for (int n = 1; n <= 64; n *= 2)
		for (int k = 0; k <= n; ++k)
			CHECK(f.FilmTime(7, k, n) == 140000 + 10000 * k / n);			// half of 20 ms
	CHECK(f.Step(7) == 20000);
	CHECK(f.Build(0, 1000000, 0, 0, 0, 0, 60, 1, 360) && f.FilmTime(5, 8, 8) == f.FilmTime(6, 0, 8));
	CHECK(f.Build(0, 1000000, 0, 0, 0, 0, 60, 1, 0) && f.FilmTime(5, 8, 8) == f.FilmTime(5, 0, 8));
	// The film ends inside the shutter: the last instant stands.
	CHECK(f.At(f.FilmTime(59, 0, 1)).t_us < 1000000 && f.At(5000000).t_us == 999999);
}

static void test_speed()
{
	const SSpeedKey half[] = { { 0, 0.5f } }, two[] = { { 0, 2.f } };
	CFilm f;
	CHECK(f.Build(4000000, 6000000, half, 1, 0, 0, 60, 1, 180) && f.Length() == 4000000 && f.Frames() == 240);
	CHECK(f.At(f.FilmTime(120, 0, 1)).t_us == 5000000 && f.Step(120) == 8333);
	CHECK(f.Build(4000000, 6000000, two, 1, 0, 0, 60, 1, 180) && f.Frames() == 60 && f.At(f.FilmTime(30, 0, 1)).t_us >= 4999999 && f.Step(3) == 33332);
	const SSpeedKey ramp[] = { { 1000000, 1.f }, { 2000000, 0.1f }, { 3000000, 4.f } };
	CHECK(f.Build(500000, 3500000, ramp, 3, 0, 0, 60, 1, 180));
	int64_t last = -1;
	for (int64_t n = 0; n < f.Frames(); ++n)
		for (int k = 0; k < 4; ++k)
		{
			const int64_t t = f.At(f.FilmTime(n, k, 4)).t_us;
			CHECK(t >= last && t >= 500000 && t < 3500000);
			last = t;
		}
	CHECK(f.At(0).t_us == 500000);
}

static void test_cuts()
{
	const SFilmCut cut[] = { { 0, 1500000 }, { 2000000, 2500000 }, { 2500000, 3000000 }, { 4000000, 9000000 } };
	CFilm f;
	CHECK(f.Build(1000000, 5000000, 0, 0, cut, 4, 50, 1, 180) && f.Pieces() == 2 && f.Length() == 1500000 && f.Frames() == 75);
	CHECK(f.Piece(0).t0_us == 1500000 && f.Piece(0).t1_us == 2000000 && f.Piece(1).t0_us == 3000000 && f.Piece(1).t1_us == 4000000);
	CHECK(f.At(0).t_us == 1500000 && f.At(499999).t_us == 1999999 && f.At(499999).piece == 0);
	CHECK(f.At(500000).t_us == 3000000 && f.At(500000).piece == 1 && f.At(1499999).t_us == 3999999);
	const SFilmCut all[] = { { 0, 9000000 } };
	CHECK(!f.Build(1000000, 5000000, 0, 0, all, 1, 50, 1, 180));
}

static void test_samples()
{
	// The three places that count samples agree: the mixer's function, the helper's and what a whole film gets.
	const uint32_t rates[] = { 48000, 44100 }, fps[][2] = { { 60, 1 }, { 60000, 1001 }, { 24000, 1001 }, { 25, 1 } };
	for (int r = 0; r < 2; ++r)
		for (int i = 0; i < 4; ++i)
		{
			srmd::SEncSettings s = {};
			s.fps_num = fps[i][0]; s.fps_den = fps[i][1]; s.audio_rate = rates[r];
			int64_t sum = 0;
			for (int64_t n = 0; n < 5000; ++n)
				sum += srmd::MixSamplesUpTo(n + 1, rates[r], fps[i][0], fps[i][1]) - srmd::MixSamplesUpTo(n, rates[r], fps[i][0], fps[i][1]);
			CHECK(sum == srmd::MixSamplesUpTo(5000, rates[r], fps[i][0], fps[i][1]) && sum == (int64_t)srmd::EncSamplesUpTo(s, 5000));
			CHECK(sum == 5000LL * rates[r] * fps[i][1] / fps[i][0]);
		}
	CFilm f;
	CHECK(f.Build(3000000, 8000000, 0, 0, 0, 0, 60, 1, 180));
	CHECK(f.SampleTime(0, 48000) == 3000000LL * 65536 && f.SampleTime(48000, 48000) == 4000000LL * 65536);
	CHECK(f.SampleTime(-48000, 48000) == 2000000LL * 65536 && f.SampleTime(-5 * 48000, 48000) < 0);
	for (int64_t s = -2000; s < 4000; ++s)
	{
		const int64_t step = f.SampleTime(s + 1, 44100) - f.SampleTime(s, 44100), exact = 65536LL * 1000000 / 44100;
		CHECK(step >= exact - 2 && step <= exact + 2);
	}
	const SSpeedKey half[] = { { 0, 0.5f } };
	CHECK(f.Build(3000000, 8000000, half, 1, 0, 0, 60, 1, 180));
	CHECK(f.SampleTime(48000, 48000) == 3500000LL * 65536 && f.SampleTime(-48000, 48000) == 2500000LL * 65536);
}

// The buffer of one picture's sound against what the job asks for; a product of 32 bits overflowed at the second rate.
static void test_most()
{
	const uint32_t fps[][2] = { { 1000000, 250000 }, { 1000000, 89479 }, { 1000000, 100000 }, { 60000, 1001 }, { 60, 1 } };
	for (int i = 0; i < 5; ++i)
		for (uint32_t rate = 44100; rate <= 48000; rate += 3900)
		{
			int64_t largest = 0;
			for (int64_t n = 0; n < 700; ++n)
			{
				const int64_t now = srmd::MixSamplesUpTo(n + 1, rate, fps[i][0], fps[i][1]) - srmd::MixSamplesUpTo(n, rate, fps[i][0], fps[i][1]);
				largest = now > largest ? now : largest;
			}
			const int64_t most = srmd::MixSamplesMost(rate, fps[i][0], fps[i][1]);
			CHECK(largest <= most && most <= largest + 1);
		}
}

static SFilmCamera turned(float degrees, float x = 0.f)
{
	const float a = degrees * 0.017453292f;
	const SFilmCamera c = { { x, 0, 0 }, { sinf(a), 0, cosf(a) }, { 0, 1, 0 }, { cosf(a), 0, -sinf(a) } };
	return c;
}

static void test_subframes()
{
	// 4K, the vertical angle of a 90 degree picture: one pixel in the middle is so many degrees.
	const float fov_y = 58.7155f, focal = 1080.f / tanf(fov_y * 0.5f * 0.017453292f), pixel = 1.f / focal / 0.017453292f;
	float move = 0.f;
	// The numbers of strategist stop 3: 37 and 147 pixels per picture, shutter 180 and 360.
	CHECK(SubframesFor(turned(0), turned(18.5f * pixel), 2160, fov_y, 16, 64, &move) == 16 && fabsf(move - 18.5f) < 0.05f);
	CHECK(SubframesFor(turned(30), turned(30 + 73.5f * pixel), 2160, fov_y, 16, 64, &move) == 19 && fabsf(move - 73.5f) < 0.1f);
	CHECK(SubframesFor(turned(0), turned(37 * pixel), 2160, fov_y, 16, 64) == 16);
	CHECK(SubframesFor(turned(-170), turned(-170 - 147 * pixel), 2160, fov_y, 16, 64) == 37);
	CHECK(SubframesFor(turned(0), turned(5), 2160, fov_y, 16, 32) == 32 && SubframesFor(turned(0), turned(180), 2160, fov_y, 16, 64) == 64);
	CHECK(SubframesFor(turned(0), turned(90), 2160, fov_y, 1, 64) == 1 && SubframesFor(turned(0), turned(90), 2160, fov_y, 8, 8) == 8);
	CHECK(SubframesFor(turned(7), turned(7), 2160, fov_y, 4, 64, &move) == 4 && move == 0.f);
	// 10 cm of way count as for a thing 2 m away.
	CHECK(SubframesFor(turned(0), turned(0, 0.1f), 2160, fov_y, 2, 64, &move) == (int)ceilf(0.05f * focal / 4.f) && fabsf(move - 0.05f * focal) < 0.1f);
	SFilmCamera broken = turned(0);
	broken.pos[0] = 1e30f;
	CHECK(SubframesFor(turned(0), broken, 2160, fov_y, 2, 64) == 64);
	float mx = 0.f, my = 0.f, x, y;
	for (int k = 0; k < 64; ++k)
	{
		SubframeJitter(k, x, y);
		CHECK(x >= -0.5f && x <= 0.5f && y >= -0.5f && y <= 0.5f);
		mx += x; my += y;
	}
	CHECK(fabsf(mx) < 1.f && fabsf(my) < 2.f);
	SubframeJitter(0, x, y);
	CHECK(x == 0.f && fabsf(y + 1.f / 6.f) < 1e-6f);
}

static void test_names()
{
	char name[64];
	CHECK(FilmName("bar", "r1", 1920, 1080, 60, 1, 1, 7, name, sizeof(name)) && !strcmp(name, "bar_r1_1920x1080_60_007"));
	CHECK(FilmName("bar", "r1", 3840, 2160, 60000, 1001, 16, 12, name, sizeof(name)) && !strcmp(name, "bar_r1_3840x2160_59.94_b16_012"));
	CHECK(FilmName("bar", "r1", 1920, 1080, 24000, 1001, 1, 1, name, sizeof(name)) && !strcmp(name, "bar_r1_1920x1080_23.98_001"));
	CHECK(!FilmName("bar", "r1", 1920, 1080, 60, 1, 1, 7, name, 16));
}

// show_dt (I.4): the steps of all pictures together are the demo time of the film, with and without blur.
static void test_shown()
{
	for (int n = 1; n <= 16; n += 15)
	{
		const SFilmCut cut = { 2000000, 2500000 };
		CFilm f;
		CShownStep shown;
		CHECK(f.Build(1000000, 4000000, 0, 0, &cut, 1, 60, 1, 180) && f.Pieces() == 2);
		int64_t sum = 0, want = 0, last = 0;
		int piece = -1, still = 0;
		for (int64_t frame = 0; frame < f.Frames(); ++frame)
			for (int k = 0; k < n; ++k)
			{
				const SFilmPlace at = f.At(f.FilmTime(frame, k, n));
				if (at.piece != piece)
				{
					shown.Cut();
					want -= at.t_us - last;						// the jump itself is no step
					piece = at.piece;
				}
				want += at.t_us - last;
				last = at.t_us;
				CHECK(shown.To(at.t_us) == shown.To(at.t_us));	// a picture that did not come is planned again
				sum += shown.To(at.t_us);
				still += shown.To(at.t_us) == 0;
				shown.Shown(at.t_us);
			}
		CHECK(sum == want && sum > 2400000 && still == 2);		// the first picture of each piece
	}
	CShownStep back;
	back.Shown(500);
	CHECK(back.To(400) == 0 && back.To(700) == 200);
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	test_clock();
	test_shutter();
	test_speed();
	test_cuts();
	test_samples();
	test_most();
	test_subframes();
	test_names();
	test_shown();
	printf("%s, %d checks, %d failed\n", g_fail ? "FAILED" : "all ok", g_checks, g_fail);
	return g_fail != 0;
}
