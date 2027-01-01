// Standalone test of xrSound/SrmMixer.cpp (spec I.9, L.1). From Git Bash at the root of the repository:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_mixer_test ../../xrSound/SrmMixer.cpp /O2"
//   intermediate/srm_tests_bin/srm_mixer_test/srm_mixer_test.exe
//
// and a second time with "/arch:SSE /fp:fast /DSRM_TEST_X87_24". Both builds must print the same hash.
// Arguments: "perf" measures the cost and the filters, "big" writes a file of 4 GiB into the current folder.

#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <float.h>
#include <vector>
#include <xmmintrin.h>
#include <windows.h>
#include "../../xrSound/SrmMixer.h"

using namespace srmd;

static int g_fail = 0, g_checks = 0;

#define CHECK(cond) check((cond), #cond, __LINE__)
static void check(bool ok, const char* what, int line)
{
	++g_checks;
	if (ok) return;
	printf("  FAIL line %d: %s\n", line, what);
	++g_fail;
}
static bool close_to(double a, double b, double eps)
{
	if (fabs(a - b) <= eps) return true;
	printf("  %.9g is not %.9g +- %g\n", a, b, eps);
	return false;
}

static uint32_t g_rng = 0x12345678u;
static uint32_t rnd()
{
	g_rng ^= g_rng << 13;
	g_rng ^= g_rng >> 17;
	g_rng ^= g_rng << 5;
	return g_rng;
}

// The measurements need more precision than the code under test may use.
struct SWide
{
	unsigned old;
	SWide()		{ old = _control87(0, 0); _control87(_PC_53, _MCW_PC); }
	~SWide()	{ _control87(old, _MCW_PC); }
};

static const double PI = 3.14159265358979323846;

static std::vector<short> tone(double hz, double rate, int frames, double amp)
{
	SWide w;
	std::vector<short> s(frames);
	for (int i = 0; i < frames; ++i) s[i] = (short)floor(32768. * amp * sin(2 * PI * hz * i / rate) + .5);
	return s;
}

static SMixListener ear()
{
	SMixListener l = { { 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 }, 1.f };
	return l;
}

static SMixVoice voice(const std::vector<short>& pcm, uint32_t id = 1)
{
	SMixVoice v;
	memset(&v, 0, sizeof(v));
	v.id = id; v.pcm = pcm.data(); v.frames = (uint32_t)pcm.size(); v.channels = 1; v.rate = 44100;
	v.is2d = true; v.volume = 1; v.frequency = 1; v.min_dist = 1; v.max_dist = 100; v.occlusion = 1;
	return v;
}

// One constant voice at 44100, so that the resampler is out of the way: out / LEVEL is the gain.
static const double LEVEL = 0.5;
static std::vector<short> constant(int frames) { return std::vector<short>(frames, (short)16384); }

static void test_coherent_spatial_loops()
{
	std::vector<short> pcm = constant(16000);
	SMixVoice v[87];
	for (int i = 0; i < 87; ++i)
	{
		v[i] = voice(pcm, i + 1);
		v[i].is2d = false;
		v[i].loop = true;
		v[i].pos[2] = .5f + .005f * i;
		v[i].volume = .3f;
	}
	CSrmMixer m;
	m.Reset(44100);
	float out[2 * 800];
	m.Render(ear(), v, 87, out, 800);
	for (int i = 0; i < 800; ++i)
	{
		CHECK(close_to(out[2 * i], LEVEL * .3 * sqrt(.5), 3e-6));
		CHECK(close_to(out[2 * i + 1], out[2 * i], 3e-6));
	}
	// An unrelated one-shot remains additive, even using the very same samples.
	v[2].loop = false;
	m.Reset(44100);
	m.Render(ear(), v, 87, out, 800);
	CHECK(close_to(out[100], LEVEL * .6 * sqrt(.5), 3e-6));
	v[2].loop = true;

	// The large coherent group retains its combined direction, with the strongest emitter setting its magnitude.
	v[0].pos[0] = -1.f; v[0].pos[2] = 0.f; v[0].volume = .8f;
	v[1].pos[0] = 1.f; v[1].pos[2] = 0.f; v[1].volume = .4f;
	m.Reset(44100);
	m.Render(ear(), v, 2, out, 800);
	CHECK(close_to(sqrt(out[100] * out[100] + out[101] * out[101]), LEVEL * .8, 3e-6));
	CHECK(close_to(out[101] / out[100], .5, 3e-6));

	// Independent phases, 2D voices, and exact collocated copies still add as usual.
	v[0].pos[0] = v[1].pos[0] = 0.f; v[0].pos[2] = v[1].pos[2] = .5f;
	m.Reset(44100);
	m.Render(ear(), v, 2, out, 800);
	CHECK(close_to(out[100], LEVEL * 1.2 * sqrt(.5), 3e-6));
	v[1].pos[2] = .6f; v[1].position = int64_t(1000) << 32;
	m.Reset(44100);
	m.Render(ear(), v, 2, out, 800);
	CHECK(close_to(out[700], LEVEL * 1.2 * sqrt(.5), 3e-6));
	v[1].position = 0; v[0].is2d = v[1].is2d = true;
	m.Reset(44100);
	m.Render(ear(), v, 2, out, 800);
	CHECK(close_to(out[100], LEVEL * 1.2 * sqrt(.5), 3e-6));
	v[0].is2d = v[1].is2d = false;
	v[0].pos[2] = .5f; v[1].pos[2] = .6f;
	v[0].volume = v[1].volume = .3f;
	// Drop most of a coherent group close to, and also well within, a control step. The surviving gain must not
	// jump while the former members fade for 5 ms, and the total must stay below that of the original group.
	for (int cut : { 113, 734 })
	{
		m.Reset(44100);
		m.Render(ear(), v, 87, out, cut);
		const float before = out[2 * (cut - 1)];
		m.Render(ear(), v, 1, out, 800);
		CHECK(close_to(out[0], before, 3e-6));
		for (int i = 0; i < 800; ++i)
			CHECK(out[2 * i] <= before + 3e-6);
	}
	// Bringing a spatial loop in mid-step with the same phase must not spike the already playing loop's gain.
	v[0].position = int64_t(1000) << 32;
	v[1].position = int64_t(1848) << 32;
	m.Reset(44100);
	m.Render(ear(), v, 1, out, 735);
	m.Render(ear(), v, 1, out, 113);
	const float before = out[224];
	m.Render(ear(), v, 2, out, 800);
	CHECK(close_to(out[0], before, 3e-6));
	for (int i = 0; i < 800; ++i)
		CHECK(out[2 * i] <= before + 3e-6);

	// Changing the list mid-step, then fading out removed voices, is independent of caller split points.
	for (int i = 0; i < 87; ++i)
		v[i].position = (int64_t(1000) << 32) + (i < 2 ? 0 : 113 * MixSourceStep(44100, 1.f, 48000));
	std::vector<float> whole(4800 * 2), split(4800 * 2);
	for (int kind = 0; kind < 2; ++kind)
	{
		m.Reset(48000);
		std::vector<float>& result = kind ? split : whole;
		int at = 0;
		for (int n : { 113, 2937, 1750 })
		{
			const int count = at < 3050 ? at ? 87 : 2 : 2;
			for (int done = 0; done < n; )
			{
				const int part = kind ? min(n - done, 7) : n;
				m.Render(ear(), v, count, result.data() + 2 * (at + done), part);
				done += part;
			}
			at += n;
		}
	}
	CHECK(0 == memcmp(whole.data(), split.data(), whole.size() * sizeof(float)));
	// Preroll advances virtual voices with null PCM. Supplying the shared data at the seek point must give the
	// same normalized samples as having mixed all along, both on and between control step boundaries.
	SMixVoice dry[87];
	for (int i = 0; i < 87; ++i)
	{
		v[i].position = int64_t(1000) << 32;
		dry[i] = v[i];
		dry[i].pcm = nullptr;
	}
	for (int lead : { 1470, 1583 })
	{
		m.Reset(44100);
		m.Render(ear(), v, 87, nullptr, lead);
		m.Render(ear(), v, 87, whole.data(), 800);
		m.Reset(44100);
		m.Render(ear(), dry, 87, nullptr, lead);
		m.Render(ear(), v, 87, split.data(), 800);
		CHECK(0 == memcmp(whole.data(), split.data(), 1600 * sizeof(float)));
	}
}

// ---------------------------------------------------------------------------------------------

static double engine_al(double d, double ref, double mx)
{
	double c = d < ref ? ref : d > mx ? mx : d;
	return ref / (ref + .75 * (c - ref));
}

static void test_gain_and_pan()
{
	std::vector<short> pcm = constant(1000);
	struct { float x, y, z, vol, occ, mn, mx; bool flat; } t[] = {
		{ 0, 0, 0, 1, 1, 1, 100, true },			// the weapon in the hand
		{ 0, 0, 5, 1, 1, 1, 100, false },
		{ 5, 0, 0, 1, 1, 1, 100, false },			// hard right
		{ -5, 0, 0, .5f, 1, 1, 100, false },		// hard left
		{ 3, 4, 12, .7f, .4f, 2, 100, false },
		{ 3, 4, -12, .7f, .4f, 2, 100, false },		// behind: the same
		{ .3f, 0, .2f, 1, 1, 1, 100, false },		// nearer than min
		{ 0, 0, 5, 10, 1, 1, 100, false },			// more than full volume is cut before the distance
		{ 0, 0, 50, 2, .4f, 10, 60, false },
		{ 0, 7, 0, 1, 1, 1, 100, false },			// overhead: in the middle
		{ 0, 0, 5, 1, .4f, 1, 3, true },			// 2D: no range limit, no occlusion, but distance up to max
	};
	for (auto& c : t)
	{
		CSrmMixer m;
		m.Reset(44100);
		SMixVoice v = voice(pcm);
		v.loop = true; v.is2d = c.flat; v.pos[0] = c.x; v.pos[1] = c.y; v.pos[2] = c.z;
		v.volume = c.vol; v.occlusion = c.occ; v.min_dist = c.mn; v.max_dist = c.mx;
		float out[2 * 441];
		m.Render(ear(), &v, 1, out, 441);
		double d = sqrt(double(c.x) * c.x + double(c.y) * c.y + double(c.z) * c.z);
		double g = c.vol * (c.flat ? 1 : c.occ);
		if (g > 1) g = 1;
		g *= engine_al(d, c.mn, c.mx);
		double side = d > 0 ? c.x / d : 0;
		for (int i = 0; i < 441; i += 440)
		{
			CHECK(close_to(out[i * 2], LEVEL * g * sqrt(.5 * (1 - side)), 2e-6));
			CHECK(close_to(out[i * 2 + 1], LEVEL * g * sqrt(.5 * (1 + side)), 2e-6));
		}
	}
	// the music pair at -+0.5, 0, 0.3: 59 degrees
	{
		CSrmMixer m;
		m.Reset(44100);
		SMixVoice v = voice(pcm);
		v.loop = true; v.pos[0] = .5f; v.pos[2] = .3f;
		float out[2];
		m.Render(ear(), &v, 1, out, 1);
		const double side = sin(59.036 * PI / 180);
		CHECK(close_to(out[0] / LEVEL, sqrt(.5 * (1 - side)), 1e-4));
		CHECK(close_to(out[1] / LEVEL, sqrt(.5 * (1 + side)), 1e-4));
	}
	// the listener's right hand: looking along +x, the engine's right is -z
	{
		CSrmMixer m;
		m.Reset(44100);
		SMixVoice v = voice(pcm);
		v.loop = true; v.is2d = false; v.pos[0] = 10; v.pos[1] = 2; v.pos[2] = 25;
		SMixListener l = { { 10, 2, 30 }, { 1, 0, 0 }, { 0, 1, 0 }, .5f };
		float out[2];
		m.Render(l, &v, 1, out, 1);
		CHECK(close_to(out[0], 0, 1e-6));
		CHECK(close_to(out[1], LEVEL * .5 * .25, 1e-6));
	}
	// two channels: no panning
	{
		std::vector<short> st(2000);
		for (int i = 0; i < 1000; ++i) { st[i * 2] = 16384; st[i * 2 + 1] = -8192; }
		CSrmMixer m;
		m.Reset(44100);
		SMixVoice v = voice(st);
		v.frames = 1000; v.channels = 2; v.loop = true; v.volume = .5f;
		float out[200];
		m.Render(ear(), &v, 1, out, 100);
		CHECK(close_to(out[0], .25, 1e-6) && close_to(out[1], -.125, 1e-6));
		m.Reset(48000);
		std::vector<float> big(2 * 4800);
		m.Render(ear(), &v, 1, big.data(), 4800);
		CHECK(close_to(big[2 * 4700], .25, 1e-5) && close_to(big[2 * 4700 + 1], -.125, 1e-5));
	}
}

// The engine's update, written out again in plain numbers and stepped beside the mixer.
static void test_engine_smoothing()
{
	std::vector<short> pcm = constant(1000);
	CSrmMixer m;
	m.Reset(44100);
	SMixVoice v = voice(pcm);
	v.loop = true; v.is2d = false; v.min_dist = 2; v.max_dist = 50;
	double vol = 1, occ_to = 1, z = 4;
	double smooth = 0, occ = 0, fade = 1, before = 0;
	bool stopping = false;
	float out[735 * 2] = { 0 };
	double worst = 0;
	for (int step = 0; step < 260; ++step)
	{
		if (step == 10) vol = .3;
		if (step == 40) occ_to = .4;
		if (step == 100) occ_to = 1;
		if (step == 120) z = 60;			// out of range: silent in one update
		if (step == 130) z = 4;				// back: grows from zero
		if (step == 170) vol = .004;		// below the cull limit: the engine fades and then drops it
		if (step == 200) vol = 1;
		if (step == 230) stopping = true;
		v.volume = (float)vol; v.occlusion = (float)occ_to; v.pos[2] = (float)z;
		v.flags = stopping ? SRMD_MIX_STOPPING : 0;
		m.Render(ear(), &v, 1, out, 735);

		if (step == 0) { occ = occ_to; smooth = vol * occ; }
		double g = 0;
		// Out of range the engine leaves these two as they are; the mixer lets them go on, so that a seek that begins while
		// the voice is out of range gives the same sound (P32).
		double att = 2 / (.75 * z);
		if (att > 1) att = 1;
		fade += (stopping || att * vol < .01 ? -1. : 1.) * 10. / 60;
		fade = fade < 0 ? 0 : fade > 1 ? 1 : fade;
		double d = occ_to - occ, most = 1. / 60;
		occ += d > most ? most : d < -most ? -most : d;
		if (z > 50) smooth = 0;
		else
		{
			if (stopping && fade < 1e-6) smooth = 0;
			else smooth = .9 * smooth + .1 * vol * occ * fade;
			g = smooth < .01 ? 0 : smooth > 1 ? 1 : smooth;
		}
		g *= engine_al(z, 2, 50);
		if (step == 0) before = g;
		// the first sample stands at the old gain, the last one a 735th before the new one
		const double unit = LEVEL * sqrt(.5);
		double e = fabs(out[0] / unit - before);
		if (e > worst) worst = e;
		e = fabs(out[734 * 2] / unit - (before + (g - before) * 734 / 735));
		if (e > worst) worst = e;
		if (step == 121) CHECK(out[0] == 0.f && out[734 * 2] == 0.f);
		before = g;
	}
	CHECK(close_to(worst, 0, 3e-6));
	CHECK(out[0] == 0.f && before == 0);
	CHECK(m.VoiceCount() == 1);			// a stopped voice stays silent while it is listed
}

// Takes one frequency out of the left channel by least squares: its amplitude, and the effective value of the rest.
static double residue(const std::vector<float>& x, int from, int n, double hz, double rate, double* amp)
{
	SWide w;
	double ss = 0, cc = 0, sc = 0, xs = 0, xc = 0;
	for (int i = 0; i < n; ++i)
	{
		double s = sin(2 * PI * hz * i / rate), c = cos(2 * PI * hz * i / rate), y = x[(from + i) * 2];
		ss += s * s; cc += c * c; sc += s * c; xs += y * s; xc += y * c;
	}
	double det = ss * cc - sc * sc;
	double a = (xs * cc - xc * sc) / det, b = (xc * ss - xs * sc) / det;
	double e = 0;
	for (int i = 0; i < n; ++i)
	{
		double r = x[(from + i) * 2] - a * sin(2 * PI * hz * i / rate) - b * cos(2 * PI * hz * i / rate);
		e += r * r;
	}
	*amp = sqrt(a * a + b * b);
	return sqrt(e / n);
}

static double effective(const std::vector<float>& x, int from, int n)
{
	SWide w;
	double e = 0;
	for (int i = from; i < from + n; ++i) e += double(x[i * 2]) * x[i * 2];
	return sqrt(e / n);
}

static double db(double x) { return x > 0 ? 20 * log10(x) : -999; }

static std::vector<float> render_tone(double hz, float pitch, uint32_t rate, int n)
{
	std::vector<short> pcm = tone(hz, 44100, 44100, .5);		// whole hertz close the loop
	CSrmMixer m;
	m.Reset(rate);
	SMixVoice v = voice(pcm);
	v.loop = true; v.frequency = pitch;
	std::vector<float> out(n * 2);
	m.Render(ear(), &v, 1, out.data(), n);
	return out;
}

static void test_resampler(bool print)
{
	SWide w;			// the measuring needs it; that the mixer does not care is shown by test_split
	const double full = .5 * sqrt(.5);
	// at the file's own rate and pitch 1 the samples are untouched
	{
		std::vector<short> pcm(44100);
		for (auto& s : pcm) s = (short)rnd();
		CSrmMixer m;
		m.Reset(44100);
		SMixVoice v = voice(pcm);
		std::vector<float> out(2 * 44100);
		m.Render(ear(), &v, 1, out.data(), 44100);
		double worst = 0;
		for (int i = 0; i < 44100; ++i)
		{
			double e = fabs(out[i * 2] - pcm[i] / 32768. * sqrt(.5));
			if (e > worst) worst = e;
		}
		CHECK(worst < 2e-7);
	}
	static const float pitches[] = { .5f, .75f, .97f, 1.f, 1.05f, 1.25f, 1.5f, 2.f };
	static const double tones[] = { 100, 1000, 5000, 9000, 12000, 15000, 17000, 20000, 21500 };
	if (print)
	{
		printf("  44100 to 48000. Columns: tone of the file in Hz. Level / everything else, dB; '--': tone above 24 kHz\n  pitch");
		for (double hz : tones) printf("%15.0f", hz);
		printf("\n");
	}
	for (float p : pitches)
	{
		if (print) printf("  %5.2f", p);
		for (double hz : tones)
		{
			std::vector<float> out = render_tone(hz, p, 48000, 12000);
			double amp, rest = residue(out, 2000, 9600, hz * p, 48000, &amp);
			const bool above = hz * p > 24000;		// not possible in the output: all of it is aliasing
			if (above) rest = effective(out, 2000, 9600);
			if (hz * p == 24000) continue;			// the fit has no answer there
			double pass = db(amp / full), noise = db(rest * sqrt(2.) / full);
			if (print) { if (above) printf("     -- /%7.1f", noise); else printf("%7.2f/%7.1f", pass, noise); }
			// The alias of a tone at f lies at 48000 - f and the image of one at 44100 * p - f. Between 22 and 26 kHz
			// is the slope of the filter: its products stay above 22 kHz, where nobody hears them.
			const double out_hz = hz * p;
			if (hz < 21000 && out_hz < 22000) CHECK(noise < -75);
			if (out_hz > 26000) CHECK(noise < -75);
			if (hz <= 17000 && out_hz <= 15000) CHECK(fabs(pass) < .2);
		}
		if (print) printf("\n");
	}
	// the pitch moves exactly: a click after one second of the file
	std::vector<short> mark(44200);
	mark[44100] = 30000;
	for (float p : pitches)
	{
		CSrmMixer m;
		m.Reset(48000);
		SMixVoice v = voice(mark);
		v.frequency = p;
		std::vector<float> out(2 * 100000);
		m.Render(ear(), &v, 1, out.data(), 100000);
		int at = 0;
		for (int i = 0; i < 100000; ++i) if (fabsf(out[i * 2]) > fabsf(out[at * 2])) at = i;
		CHECK(abs(at - (int)(48000 / double(p) + .5)) <= 1);
	}
}

static std::vector<float> render_split(CSrmMixer& m, const SMixListener& l, const SMixVoice* v, int count, int n, int most)
{
	std::vector<float> out(n * 2);
	for (int at = 0; at < n;)
	{
		int part = most ? 1 + (int)(rnd() % most) : n;
		if (part > n - at) part = n - at;
		m.Render(l, v, count, &out[at * 2], part);
		at += part;
	}
	return out;
}

static std::vector<short> noise(int frames)
{
	std::vector<short> s(frames);
	for (auto& x : s) x = (short)((int)(rnd() % 40000) - 20000);
	return s;
}

static uint32_t hash(uint32_t h, const void* p, size_t n)
{
	const unsigned char* b = (const unsigned char*)p;
	for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 16777619u;
	return h;
}

// A voice beyond the end of time that becomes a loop: the place in the loop must not depend on where the calls end.
static void test_far_split()
{
	std::vector<short> pcm = noise(1000);
	static const uint32_t starts[] = { 0x3FFFFFFFu, 0x40000000u, 1221483053u, 0x7FFFFFFFu };
	for (uint32_t start : starts)
	{
		std::vector<float> whole(2 * 4000), part(whole);
		for (int most = 4000; most; most = most == 4000 ? 100 : most == 100 ? 7 : 0)
		{
			std::vector<float>& out = most == 4000 ? whole : part;
			CSrmMixer m;
			m.Reset(48000);
			SMixVoice v = voice(pcm);
			v.position = (int64_t)start << 32;
			m.Render(ear(), &v, 1, out.data(), 100);
			v.loop = true;
			for (int at = 100; at < 4000; at += most) m.Render(ear(), &v, 1, &out[at * 2], min(most, 4000 - at));
			bool sound = false;
			for (float f : out) sound = sound || f != 0.f;
			CHECK(sound);
			CHECK(0 == memcmp(out.data(), whole.data(), out.size() * sizeof(float)));
		}
	}
}

static uint32_t test_split()
{
	g_rng = 0x777;
	std::vector<short> a = noise(30000), b = noise(700), c = noise(2 * 9000), d = noise(10);
	SMixVoice v[8];
	for (int i = 0; i < 8; ++i)
	{
		v[i] = voice(i == 3 ? b : i == 4 ? c : i == 7 ? d : a, 100 + i);
		v[i].is2d = false;
		v[i].pos[0] = float(i * 3 - 9); v[i].pos[1] = 1; v[i].pos[2] = float(i - 4);
		v[i].frequency = .4f + .23f * i;
		v[i].volume = .3f + .1f * i; v[i].occlusion = i == 5 ? .4f : 1.f;
		v[i].loop = i == 3 || i == 4 || i == 6 || i == 7;
		v[i].position = (int64_t)(i * 1000 - 2000) * ((int64_t)1 << 31);
	}
	v[4].channels = 2; v[4].frames = 9000;
	v[7].position = -((int64_t)100 << 32);
	SMixListener l = ear();

	static const uint32_t rates[] = { 44100, 48000, 11025, 47999 };
	uint32_t h = 2166136261u;
	for (uint32_t rate : rates)
	{
		std::vector<float> whole;
		for (int kind = 0; kind < 6; ++kind)
		{
			static const int most[] = { 0, 4000, 800, 100, 7, 1 };
			g_rng = 99 + kind;
			CSrmMixer m;
			m.Reset(rate);
			v[2].volume = .5f;
			// three stretches with other arguments, each one cut up by itself
			SMixListener k = l;
			std::vector<float> x = render_split(m, k, v, 8, 13001, most[kind]);
			k.pos[0] = 2; k.dir[0] = 1; k.master = .7f;
			v[2].volume = .05f;
			std::vector<float> y = render_split(m, k, v, 6, 9999, most[kind]);		// two voices leave
			v[2].volume = .5f;
			std::vector<float> z = render_split(m, l, v + 1, 7, 20000, most[kind]);	// one leaves, two come back
			x.insert(x.end(), y.begin(), y.end());
			x.insert(x.end(), z.begin(), z.end());
			if (!kind) { whole = x; h = hash(h, x.data(), x.size() * 4); }
			else
			{
				size_t at = 0;
				while (at < x.size() && 0 == memcmp(&x[at], &whole[at], 4)) ++at;
				CHECK(x.size() == whole.size() && at == x.size());
				if (at < x.size()) printf("    rate %u, calls up to %d: differs at sample %u: %.9g, %.9g\n", rate, most[kind], (unsigned)at / 2, x[at], whole[at]);
			}
		}
		double e = 0;												// not just silence
		for (float f : whole) e += double(f) * f;
		CHECK(e / whole.size() > 1e-4);
	}
	// the same result under the precision and the rounding that the engine sets on its threads, which must survive
	{
		unsigned csr = _mm_getcsr(), cw = _control87(0, 0);
		std::vector<float> r[2];
		for (int i = 0; i < 2; ++i)
		{
			if (i)
			{
				_control87(_PC_24, _MCW_PC);
				_control87(_RC_CHOP, _MCW_RC);
				_mm_setcsr(csr | _MM_ROUND_TOWARD_ZERO);
			}
			unsigned before = _mm_getcsr(), before87 = _control87(0, 0);
			CSrmMixer m;
			m.Reset(48000);
			r[i].resize(2 * 20000);
			m.Render(l, v, 8, r[i].data(), 20000);
			CHECK((_mm_getcsr() & ~0x3Fu) == (before & ~0x3Fu) && _control87(0, 0) == before87);
		}
		_control87(cw, _MCW_PC | _MCW_RC);
		_mm_setcsr(csr);
		CHECK(0 == memcmp(r[0].data(), r[1].data(), r[0].size() * 4));
	}
	return h;
}

// ---------------------------------------------------------------------------------------------

static float biggest_step(const std::vector<float>& x, float* last)
{
	float worst = 0;
	for (size_t i = 0; i < x.size(); ++i)
	{
		float d = fabsf(x[i] - last[i & 1]);
		if (d > worst) worst = d;
		last[i & 1] = x[i];
	}
	return worst;
}

static void test_clicks(bool print)
{
	// a constant voice makes every jump of a gain visible
	std::vector<short> pcm = constant(1000);
	SMixVoice v = voice(pcm);
	v.loop = true; v.is2d = false; v.min_dist = 1; v.max_dist = 60;
	// 1: something at 30 m/s passes at 1 m, with the positions of a 24 fps video, and leaves the range
	{
		CSrmMixer m;
		m.Reset(48000);
		float last[2] = { 0, 0 }, worst = 0;
		for (int f = 0; f < 24 * 5; ++f)
		{
			v.pos[0] = -70 + 30.f * f / 24; v.pos[2] = 1;
			std::vector<float> out(2000 * 2);
			m.Render(ear(), &v, 1, out.data(), 2000);
			float w = biggest_step(out, last);
			if (w > worst) worst = w;
		}
		if (print) printf("  passing source: biggest step between samples %.6f (%.1f dB of full scale)\n", worst, db(worst));
		CHECK(worst > 0 && worst < .001f);
	}
	// 2: the worst single step: straight through the head, from the left ear to the right one
	{
		CSrmMixer m;
		m.Reset(48000);
		std::vector<float> out(1600 * 2);
		v.pos[0] = -.5f; v.pos[2] = 0;
		m.Render(ear(), &v, 1, out.data(), 1600);
		float last[2] = { out[2 * 1599], out[2 * 1599 + 1] };
		v.pos[0] = .5f;
		m.Render(ear(), &v, 1, out.data(), 1600);
		float w = biggest_step(out, last);
		if (print) printf("  through the head: %.6f (%.1f dB)\n", w, db(w));
		CHECK(w > 0 && w < .001f);
	}
	// 3: a voice that disappears fades out in 5 ms, and only then its samples are free
	{
		CSrmMixer m;
		m.Reset(48000);
		v.is2d = true; v.pos[0] = 0;
		std::vector<float> out(1000 * 2), tail(1000 * 2);
		m.Render(ear(), &v, 1, out.data(), 1000);
		CHECK(m.IsUsing(pcm.data()));		// dropped or not: the next call may still read it
		float last[2] = { out[2 * 999], out[2 * 999 + 1] };
		m.Render(ear(), 0, 0, tail.data(), 100);
		CHECK(m.IsUsing(pcm.data()) && m.VoiceCount() == 1);
		m.Render(ear(), 0, 0, &tail[200], 900);
		CHECK(!m.IsUsing(pcm.data()) && m.VoiceCount() == 0);
		float w = biggest_step(tail, last);
		if (print) printf("  dropped voice: %.6f (%.1f dB)\n", w, db(w));
		CHECK(w < LEVEL * .7072 / 240 + 1e-5);
		CHECK(tail[2 * 120] > .1f && tail[2 * 239] > 0 && tail[2 * 240] == 0.f && tail[2 * 999] == 0.f);
	}
	// 4: starts. From the beginning: at once. In the middle (a seek of the player): over 5 ms.
	{
		CSrmMixer m;
		m.Reset(44100);
		v.loop = false;
		float out[2 * 500];
		m.Render(ear(), &v, 1, out, 100);
		CHECK(close_to(out[0], LEVEL * sqrt(.5), 1e-6));
		m.Reset(44100);
		v.position = (int64_t)400 << 32;
		m.Render(ear(), &v, 1, out, 500);
		CHECK(out[0] == 0.f && close_to(out[2 * 220], LEVEL * sqrt(.5), 1e-6));
		// negative: sample exact start later
		m.Reset(44100);
		v.position = -((int64_t)123 << 32);
		m.Render(ear(), &v, 1, out, 500);
		CHECK(out[2 * 122] == 0.f && close_to(out[2 * 123], LEVEL * sqrt(.5), 1e-6));
		// a start inside of a control step has its loudness at once, too
		m.Reset(44100);
		v.position = 0;
		m.Render(ear(), 0, 0, out, 300);
		m.Render(ear(), &v, 1, out, 100);
		CHECK(close_to(out[0], LEVEL * sqrt(.5), 1e-6));
	}
	// 5: a jump inside a sound
	{
		CSrmMixer m;
		m.Reset(44100);
		std::vector<short> two(20000, (short)16384);
		for (int i = 10000; i < 20000; ++i) two[i] = -16384;
		SMixVoice j = voice(two);
		std::vector<float> out(1000 * 2);
		m.Render(ear(), &j, 1, out.data(), 1000);
		float last[2] = { out[2 * 999], out[2 * 999 + 1] };
		j.flags = SRMD_MIX_JUMP; j.position = (int64_t)15000 << 32;
		m.Render(ear(), &j, 1, out.data(), 1000);
		CHECK(biggest_step(out, last) < .004f);
		CHECK(close_to(out[2 * 500], -LEVEL * sqrt(.5), 1e-6));
		CHECK(m.VoiceCount() == 1);
	}
}

static void test_end_and_loop()
{
	std::vector<short> pcm(1000);
	for (int i = 0; i < 1000; ++i) pcm[i] = (short)(i + 1);
	CSrmMixer m;
	m.Reset(44100);
	SMixVoice v = voice(pcm);
	std::vector<float> out(2 * 2600);
	m.Render(ear(), &v, 1, out.data(), 2600);
	CHECK(close_to(out[2 * 999] * 32768, 1000 * sqrt(.5), .01) && out[2 * 1000] == 0.f && out[2 * 2500] == 0.f);
	v.loop = true;
	m.Reset(44100);
	m.Render(ear(), &v, 1, out.data(), 2600);
	CHECK(close_to(out[2 * 1000] * 32768, 1 * sqrt(.5), .01) && close_to(out[2 * 2599] * 32768, 600 * sqrt(.5), .01));
	// a loop through the filter has no seam: 441 Hz, 10 whole periods, at another rate
	std::vector<short> t = tone(441, 44100, 1000, .5);
	v = voice(t);
	v.loop = true;
	m.Reset(48000);
	std::vector<float> w(2 * 24000);
	m.Render(ear(), &v, 1, w.data(), 24000);
	double amp, rest = residue(w, 2000, 20000, 441, 48000, &amp);
	CHECK(db(rest / amp) < -80);
}

static void test_hostile()
{
	std::vector<short> pcm = noise(1000);
	static const uint32_t bits[] = { 0x7FC00000u, 0x7F800000u, 0xFF800000u, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x00000001u, 0u, 0x3F800000u };
	CSrmMixer m;
	std::vector<float> out(2 * 2000);
	std::vector<short> s(2 * 2000);
	bool good = true;
	for (int round = 0; round < 3000 && good; ++round)
	{
		if (round % 100 == 0) m.Reset(rnd() % 5 ? 48000 : rnd());
		SMixVoice v[6];
		int count = rnd() % 7;
		for (int i = 0; i < count; ++i)
		{
			v[i] = voice(pcm, rnd() % 8);
			float* f[] = { &v[i].pos[0], &v[i].pos[1], &v[i].pos[2], &v[i].volume, &v[i].frequency, &v[i].min_dist, &v[i].max_dist, &v[i].occlusion };
			for (float* p : f) if (rnd() % 4 == 0) memcpy(p, &bits[rnd() % 8], 4);
			v[i].is2d = 0 != (rnd() & 1); v[i].loop = 0 != (rnd() & 1);
			v[i].flags = rnd() & 3;
			v[i].frames = rnd() % 3 ? rnd() % 1001 : 1000;
			v[i].channels = rnd() % 8 ? 1 : rnd() % 2 ? 2 : (int)rnd();
			if (v[i].channels == 2) v[i].frames /= 2;
			if (rnd() % 9 == 0) v[i].pcm = 0;
			if (rnd() % 3 == 0) v[i].rate = rnd() >> (rnd() % 32);
			if (rnd() % 3 == 0) v[i].position = (int64_t)((uint64_t)rnd() << 32 | rnd()) >> (rnd() % 40);
		}
		SMixListener l = ear();
		if (rnd() % 4 == 0) memcpy(&l.dir[rnd() % 3], &bits[rnd() % 8], 4);
		if (rnd() % 4 == 0) memcpy(&l.pos[rnd() % 3], &bits[rnd() % 8], 4);
		if (rnd() % 4 == 0) memcpy(&l.up[rnd() % 3], &bits[rnd() % 8], 4);
		int n = rnd() % 2000;
		m.Render(l, v, count, out.data(), n);
		for (int i = 0; i < n * 2; ++i)
		{
			uint32_t b;
			memcpy(&b, &out[i], 4);
			if ((b & 0x7F800000) == 0x7F800000) good = false;
		}
		FloatToS16(out.data(), s.data(), n * 2);
	}
	CHECK(good);
	// more voices than places, and two with one number
	std::vector<SMixVoice> many(400, voice(pcm));
	for (int i = 0; i < 400; ++i) many[i].id = 1000 + i;
	m.Reset(48000);
	m.Render(ear(), many.data(), 400, out.data(), 100);
	CHECK(m.VoiceCount() == SRMD_MIX_MAX_VOICES);
	// Voices that fade out take no place from new ones: three times another 256 within 5 ms, each is heard at once. When
	// even the places for fading ones are full, the oldest go.
	m.Reset(44100);
	std::vector<short> flat(4000, 16384);
	for (int set = 0; set < 3; ++set)
	{
		for (int i = 0; i < 256; ++i)
		{
			many[i] = voice(flat);
			many[i].id = 1 + (i * 3 + set);
			many[i].volume = set == 2 ? .02f : 0.f;
		}
		m.Render(ear(), many.data(), 256, out.data(), 60);
		CHECK(m.VoiceCount() == (set ? SRMD_MIX_SLOTS : 256));
	}
	CHECK(close_to(out[0], 256 * .02 * .5 * sqrt(.5), 1e-5) && out[0] == out[118]);
	for (int i = 0; i < 256; ++i) { many[i].flags = SRMD_MIX_JUMP; many[i].position = (int64_t)(i % 200 + 1) << 32; }
	m.Render(ear(), many.data(), 256, out.data(), 60);				// the same with jumps
	CHECK(m.VoiceCount() == SRMD_MIX_SLOTS && close_to(out[0], 256 * .02 * .5 * sqrt(.5) * 2, 1e-4));
	m.Render(ear(), 0, 0, out.data(), 240);
	CHECK(m.VoiceCount() == 0);
	m.Reset(48000);
	many[1].id = many[0].id;
	m.Render(ear(), many.data(), 2, out.data(), 100);
	CHECK(m.VoiceCount() == 1);
	// frames that the caller did not ask for stay untouched
	out[20] = 77.f;
	m.Render(ear(), many.data(), 2, out.data(), 10);
	CHECK(out[20] == 77.f);
}

static void test_step_grid()
{
	static const uint32_t rates[] = { 44100, 48000, 47999, 8000 };
	for (uint32_t rate : rates)
	{
		CSrmMixer m;
		m.Reset(rate);
		std::vector<float> out(2 * 4000);
		int64_t at = 0;
		bool good = true;
		for (int k = 1; k <= 600; ++k)
		{
			int n = m.SamplesToStep();
			m.Render(ear(), 0, 0, out.data(), n);
			at += n;
			good = good && at == (int64_t)k * rate / 60;
		}
		CHECK(good);
	}
}

static void test_frame_counts()
{
	struct { uint32_t num, den; int64_t frames, seconds_num, seconds_den; } t[] = {
		{ 24, 1, 24 * 3600, 3600, 1 }, { 60, 1, 60 * 3600, 3600, 1 },
		{ 60000, 1001, 216000, 216000ll * 1001, 60000 }, { 30000, 1001, 108000, 108000ll * 1001, 30000 } };
	static const uint32_t rates[] = { 48000, 44100 };
	for (auto& c : t) for (uint32_t rate : rates)
	{
		int64_t sum = 0, lo = 1 << 30, hi = 0;
		bool good = true;
		for (int64_t n = 0; n < c.frames; ++n)
		{
			int64_t k = MixSamplesUpTo(n + 1, rate, c.num, c.den) - MixSamplesUpTo(n, rate, c.num, c.den);
			sum += k;
			if (k < lo) lo = k;
			if (k > hi) hi = k;
			// never a whole sample away from the true time
			int64_t err = (n + 1) * rate * c.den - sum * c.num;
			good = good && err >= 0 && err < (int64_t)c.num;
		}
		CHECK(good);
		CHECK(hi - lo <= 1);
		CHECK(sum == c.seconds_num * rate / c.seconds_den);
	}
	CHECK(MixSamplesUpTo(1, 48000, 60000, 1001) == 800);		// 800.8
	CHECK(MixSamplesUpTo(5, 48000, 60000, 1001) == 4004);
	CHECK(MixSamplesUpTo(216000, 48000, 60000, 1001) == 172972800);
	CHECK(MixSamplesUpTo(0, 48000, 24, 1) == 0 && MixSamplesUpTo(5, 48000, 0, 1) == 0);
}

static void test_limiter()
{
	std::vector<float> in;
	std::vector<short> out;
	for (int i = -26214; i <= 26214; ++i) in.push_back(i / 32768.f);
	out.resize(in.size());
	FloatToS16(in.data(), out.data(), (int)in.size());
	bool exact = true;
	for (int i = -26214; i <= 26214; ++i) exact = exact && out[i + 26214] == i;
	CHECK(exact);
	// grows everywhere, without a corner at the knee, and never turns around
	in.clear();
	for (int i = 0; i < 100000; ++i) in.push_back(i * 1e-4f);
	in.push_back(1e30f);
	out.assign(in.size(), 0);
	FloatToS16(in.data(), out.data(), (int)in.size());
	bool grows = true;
	for (size_t i = 1; i < in.size(); ++i) grows = grows && out[i] >= out[i - 1] && (i == 100000 || out[i] - out[i - 1] <= 4);
	CHECK(grows);
	CHECK(out[10000] >= 29490 && out[10000] <= 29492);			// 1.0 becomes 0.9
	CHECK(out.back() == 32767 && out[99999] < 32767);
	float odd[7] = { .1f, -.1f, 2.f, -2.f, 0.f, -1e30f, .5f };
	uint32_t nan = 0x7FC00000u;
	memcpy(&odd[4], &nan, 4);
	short s[8] = { 0, 0, 0, 0, 0, 0, 0, 1234 };
	FloatToS16(odd, s, 7);
	CHECK(s[0] == 3277 && s[1] == -3277 && s[2] == -s[3] && s[2] > 31000 && s[4] == 32767 && s[5] < -32760 && s[6] == 16384 && s[7] == 1234);
	// every part gives the same
	short p[7];
	FloatToS16(odd, p, 3);
	FloatToS16(odd + 3, p + 3, 4);
	CHECK(0 == memcmp(p, s, sizeof(p)));
}

static uint32_t r32(const unsigned char* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static void test_wav()
{
	const wchar_t* name = L"srm_mixer_test_\x0434\x0435\x043C\x043E.tmp.wav";	// the folder of the user may have any letters
	CSrmWavWriter w;
	CHECK(!w.Open(L"no_such_folder/x.wav", 48000, 2) && !w.Write(0, 1) && !w.Close());
	CHECK(!w.Open(name, 48000, 3));
	CHECK(w.Open(name, 48000, 2));
	short s[6] = { 1, -2, 300, -400, 32767, -32768 };
	CHECK(w.Write(s, 1) && w.Write(s + 2, 2));
	CHECK(w.DataBytes() == 12);
	CHECK(w.Close());
	unsigned char b[100];
	FILE* f = _wfopen(name, L"rb");
	size_t n = f ? fread(b, 1, sizeof(b), f) : 0;
	if (f) fclose(f);
	CHECK(n == 56);
	CHECK(!memcmp(b, "RIFF", 4) && r32(b + 4) == 48 && !memcmp(b + 8, "WAVEfmt ", 8) && r32(b + 16) == 16);
	CHECK(r32(b + 20) == (1 | 2 << 16) && r32(b + 24) == 48000 && r32(b + 28) == 192000 && r32(b + 32) == (4 | 16 << 16));
	CHECK(!memcmp(b + 36, "data", 4) && r32(b + 40) == 12 && !memcmp(b + 44, s, 12));
	_wremove(name);
	CHECK(CSrmWavWriter::Fits(0xFFFFFFFFull - 36) && !CSrmWavWriter::Fits(0xFFFFFFFFull - 35) && !CSrmWavWriter::Fits(1ull << 40));
}

static void big_wav()
{
	const wchar_t* name = L"srm_mixer_test.big.wav";
	CSrmWavWriter w;
	std::vector<short> block(2 * (1 << 20));
	CHECK(w.Open(name, 48000, 2));
	int blocks = 0;
	while (w.Write(block.data(), 1 << 20)) ++blocks;
	CHECK(blocks == 1023);
	CHECK(w.Write(block.data(), (1 << 20) - 10));				// 40 bytes below 4 GiB, and the size field counts 36 more
	CHECK(!w.Write(block.data(), 1));
	const uint64_t data = w.DataBytes();
	CHECK(data == (1ull << 32) - 40);
	CHECK(w.Close());
	unsigned char b[44];
	FILE* f = _wfopen(name, L"rb");
	CHECK(f && fread(b, 1, 44, f) == 44);
	if (!f) return;
	CHECK(r32(b + 4) == 0xFFFFFFFCu && r32(b + 40) == (uint32_t)data);
	_fseeki64(f, 0, SEEK_END);
	CHECK(_ftelli64(f) == (int64_t)data + 44);
	printf("  %lld bytes written\n", _ftelli64(f));
	fclose(f);
	_wremove(name);
}

static double seconds()
{
	LARGE_INTEGER a, b;
	QueryPerformanceCounter(&a);
	QueryPerformanceFrequency(&b);
	return (double)a.QuadPart / (double)b.QuadPart;
}

static void perf()
{
	SWide wide;
	std::vector<short> pcm = noise(200000);
	for (int kind = 0; kind < 4; ++kind)
	{
		CSrmMixer m;
		m.Reset(48000);
		SMixVoice v[32];
		for (int i = 0; i < 32; ++i)
		{
			v[i] = voice(pcm, i);
			v[i].loop = true; v[i].is2d = false; v[i].pos[0] = float(i - 16); v[i].pos[2] = 3; v[i].position = (int64_t)(i * 5000) << 32;
			v[i].frequency = kind == 0 ? 1.f : kind == 1 ? .9f + i * .006f : 2.f;
			if (kind == 3) v[i].rate = 44100 * 8;
		}
		std::vector<float> out(2 * 48000);
		double first = 0, best = 1e9;
		for (int r = 0; r < 6; ++r)
		{
			double t = seconds();
			for (int at = 0; at < 48000; at += 800) m.Render(ear(), v, 32, &out[at * 2], 800);
			t = seconds() - t;
			if (!r) first = t;
			else if (t < best) best = t;
		}
		static const char* names[] = { "pitch 1", "pitches 0.9 to 1.09", "pitch 2", "pitch 2, film speed 8" };
		printf("  32 voices, 1 s at 48 kHz, %-22s: %7.2f ms (the first second, with the filter tables: %.2f ms)\n", names[kind], best * 1000, first * 1000);
	}
	printf("  size of CSrmMixer: %u bytes\n", (unsigned)sizeof(CSrmMixer));
}

int main(int argc, char** argv)
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	const bool print = argc > 1 && !strcmp(argv[1], "perf");
	struct { const char* name; void (*f)(); } t[] = {
		{ "gain and pan", test_gain_and_pan }, { "engine smoothing", test_engine_smoothing }, { "end and loop", test_end_and_loop },
		{ "coherent spatial loops", test_coherent_spatial_loops },
		{ "hostile input", test_hostile }, { "step grid", test_step_grid }, { "samples per video frame", test_frame_counts },
		{ "limiter", test_limiter }, { "wav", test_wav } };
	for (auto& c : t) { int f = g_fail; c.f(); printf("%s: %s\n", g_fail == f ? "ok" : "FAIL", c.name); }
	{ int f = g_fail; test_resampler(print); printf("%s: resampler\n", g_fail == f ? "ok" : "FAIL"); }
	{ int f = g_fail; test_clicks(print); printf("%s: clicks\n", g_fail == f ? "ok" : "FAIL"); }
	{ int f = g_fail; uint32_t h = test_split(); printf("%s: split calls, hash %08x\n", g_fail == f ? "ok" : "FAIL", h); }
	{ int f = g_fail; test_far_split(); printf("%s: split calls, far positions\n", g_fail == f ? "ok" : "FAIL"); }
	if (print) perf();
	if (argc > 1 && !strcmp(argv[1], "big")) big_wav();
	if (g_fail) printf("FAILED: %d of %d checks\n", g_fail, g_checks);
	else printf("all ok, %d checks\n", g_checks);
	return g_fail ? 1 : 0;
}
