// Standalone test of xrSound/SrmMixerHost.cpp (spec I.9, G.7; not part of any vcxproj): a synthetic take is written as
// SND records the way the recorder does it, decoded by the real interval decoder (P23b) and played by the host. From Git
// Bash at the root of the repository:
//
//   D=../srm_demo/format
//   F="../../xrSound/SrmMixerHost.cpp ../../xrSound/SrmMixer.cpp ../srm_demo/dev/SrmReaderInterval.cpp ../srm_demo/dev/SrmPaceMap.cpp $D/SrmCodec.cpp $D/SrmRecords.cpp $D/SrmRecordsWorld.cpp ../srm_demo/crypto/SrmSha256.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_mixer_host_test /O2 $F"
//   SRM_TEST_OUT=srm_mixer_host_test_x87 cmd //c "xr_3da\\tests\\build_srm_test.bat srm_mixer_host_test /O2 /arch:SSE /fp:fast /DSRM_TEST_X87_24 $F"
//
// Both builds must give the hash c_hash. It is that of /O2 builds (/Od and /RTC1 give it as well; /O1 and /Os another
// one), so do not build this test for size. The argument "perf" measures the cost.
#define _CRT_SECURE_NO_WARNINGS
#define SRM_MIXER_HOST_PURE
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <chrono>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include <windows.h>
#undef min
#undef max
#include "../../xrSound/SrmMixerHost.h"
#include "srm_demo/dev/SrmReaderInterval.h"
#include "srm_demo/format/SrmContainer.h"
#include "srm_demo/format/SrmIndex.h"

using namespace srmd;

static const uint32_t c_hash = 0x2ae1293c;		// of everything that test_split renders

static int g_fail = 0, g_checks = 0;
#define CHECK(cond) check((cond), #cond, __LINE__)
static bool check(bool ok, const char* what, int line)
{
	++g_checks;
	if (!ok && ++g_fail <= 60) printf("  FAIL line %d: %s\n", line, what);
	return ok;
}

static uint32_t g_rng = 0x2545F491u;
static uint32_t rnd()
{
	g_rng ^= g_rng << 13;
	g_rng ^= g_rng >> 17;
	g_rng ^= g_rng << 5;
	return g_rng;
}
static float whole(uint32_t below) { return (float)(int)(rnd() % below); }

struct SWide			// the closed forms need more precision than the code under test may use
{
	unsigned old;
	SWide()		{ old = _control87(0, 0); _control87(_PC_53, _MCW_PC); }
	~SWide()	{ _control87(old, _MCW_PC); }
};

typedef std::vector<float> Floats;
typedef std::vector<short> Pcm;

// ---------------------------------------------------------------------------------------------
// Sound files
// ---------------------------------------------------------------------------------------------

struct TFiles : IMixFiles
{
	std::map<std::string, Pcm>	sounds;
	int							open;
	uint64_t					read;
	TFiles() : open(0), read(0) {}

	void* Open(const char* name, uint32_t& frames, uint32_t& rate) override
	{
		auto it = sounds.find(name);
		if (it == sounds.end()) return 0;
		++open;
		frames	= (uint32_t)it->second.size();
		rate	= 44100;
		return &it->second;
	}
	uint32_t Read(void* file, uint32_t first, uint32_t count, short* out) override
	{
		const Pcm& p = *(Pcm*)file;
		if (first >= p.size()) return 0;
		count = std::min<uint32_t>(count, (uint32_t)p.size() - first);
		memcpy(out, p.data() + first, count * 2);
		read += count;
		return count;
	}
	void Close(void*) override { --open; }
};

static Pcm noise(int frames, int amp = 8000)
{
	Pcm p(frames);
	for (short& s : p) s = (short)((int)(rnd() % (2 * amp + 1)) - amp);
	return p;
}

// ---------------------------------------------------------------------------------------------
// The take: sound events with absolute times, written as P07c writes them
// ---------------------------------------------------------------------------------------------

struct TTake : IIntervalSource, IMixDemo
{
	struct SEv { uint64_t t; int kind; SSndStart start; SSndUpdate update; uint32_t offset; SSndGlobals globals; bool natural; };
	struct SBlock { SIvBlock h; std::vector<uint8_t> raw; };
	struct SLive { SSndStart s; uint64_t since; int64_t ran; bool stopping, frozen; };

	std::vector<SEv>			ev;
	std::vector<std::string>	names;		// dictionary ids from 1
	std::vector<SIvGroup>		groups;
	std::vector<SBlock>			blocks;
	CIntervalCache				cache;
	const SSrmInterval*			last;
	int							decoded;		// how often another interval was asked for than the time before

	TTake() : last(0), decoded(0) {}

	uint32_t sound(const std::string& name)
	{
		names.push_back(name);
		return (uint32_t)names.size();
	}
	SEv& add(uint64_t t, int kind)
	{
		SEv e;
		memset(&e, 0, sizeof e);
		e.t = t;
		e.kind = kind;
		ev.push_back(e);
		return ev.back();
	}
	SSndStart& start(uint64_t t, uint32_t id, uint32_t snd, int flags, float x, float y, float z, float vol = .5f,
		float freq = 1.f, float mn = 1.f, float mx = 100.f, int occ = 255)
	{
		SSndStart& s = add(t, SND_START).start;
		s.voice = id; s.sound = snd; s.flags = (uint8_t)flags;
		s.position[0] = x; s.position[1] = y; s.position[2] = z;
		s.volume = vol; s.frequency = freq; s.min_distance = mn; s.max_distance = mx; s.occlusion = (uint8_t)occ;
		return s;
	}
	SSndUpdate& update(uint64_t t, uint32_t id, int mask)
	{
		SSndUpdate& u = add(t, SND_UPDATE).update;
		u.voice = id; u.mask = (uint8_t)mask;
		return u;
	}
	void one(uint64_t t, int kind, uint32_t id) { add(t, kind).update.voice = id; }
	void globals(uint64_t t, float effects, float factor, float music, bool paused = false)
	{
		SSndGlobals g = { effects, factor, music, 1.f, paused };
		add(t, SND_GLOBALS).globals = g;
	}

	template <class T> void put(CRecordWriter& w, uint64_t t, uint8_t type, const T& rec)
	{
		uint8_t body[512];
		const size_t n = Encode(rec, body, sizeof body);
		if (CHECK(n > 0)) CHECK(w.Put(t, type, body, n));
	}

	// Groups of 1 s, a key group every 4 s, up to 'seconds'.
	void write(int seconds)
	{
		std::map<uint32_t, SLive> live;
		SSndGlobals g = { 1, 1, 1, 1, false };
		bool known = false;
		std::stable_sort(ev.begin(), ev.end(), [](const SEv& a, const SEv& b) { return a.t < b.t; });
		groups.clear();
		blocks.clear();
		cache.Reset();
		size_t k = 0;
		for (int s = 0; s < seconds; ++s)
		{
			const uint64_t t0 = s * 1000000ull, t1 = t0 + 1000000;
			std::vector<uint8_t> buf(1 << 20);
			CRecordWriter w;
			w.Begin(buf.data(), buf.size(), t0);
			if (s % 4 == 0)
			{
				if (known) put(w, t0, SND_GLOBALS, g);
				for (auto& it : live)
				{
					const SLive& l = it.second;
					SSndStart c = l.s;
					c.flags |= VOF_CARRIED;
					c.offset_ms = (uint32_t)((c.offset_ms * 1000ll + l.ran + (l.frozen ? 0 : (int64_t)(t0 - l.since))) / 1000);
					put(w, t0, SND_START, c);
					if (l.stopping) put(w, t0, SND_STOPPING, SSndStopping{ it.first });
				}
			}
			for (; k < ev.size() && ev[k].t < t1; ++k) event(w, ev[k], live, g, known);
			SIvGroup gr;
			memset(&gr, 0, sizeof gr);
			gr.t_us = t0; gr.blocks = 1; gr.flags = s % 4 ? 0 : IGF_KEY; gr.streams = IGS_SND;
			groups.push_back(gr);
			SBlock b;
			memset(&b.h, 0, sizeof b.h);
			b.h.type = BT_SND; b.h.version = 1; b.h.t_us = t0;
			b.raw.assign(buf.begin(), buf.begin() + w.Size());
			blocks.push_back(b);
		}
	}
	void event(CRecordWriter& w, const SEv& e, std::map<uint32_t, SLive>& live, SSndGlobals& g, bool& known)
	{
		const uint32_t id = e.kind == SND_START ? e.start.voice : e.update.voice;
		switch (e.kind)
		{
		case SND_START:
			live[id] = SLive{ e.start, e.t, 0, false, false };
			put(w, e.t, SND_START, e.start);
			break;
		case SND_UPDATE: {
			SSndStart& c = live[id].s;
			if (e.update.mask & VUF_POSITION) memcpy(c.position, e.update.position, sizeof c.position);
			if (e.update.mask & VUF_VOLUME) c.volume = e.update.volume;
			if (e.update.mask & VUF_FREQUENCY) c.frequency = e.update.frequency;
			if (e.update.mask & VUF_OCCLUSION) c.occlusion = e.update.occlusion;
			put(w, e.t, SND_UPDATE, e.update);
			break; }
		case SND_REWIND: {
			SLive& l = live[id];
			l.s.offset_ms = e.offset;
			l.since = e.t;
			l.ran = 0;
			l.stopping = false;
			put(w, e.t, SND_REWIND, SSndRewind{ id, e.offset });
			break; }
		case SND_STOPPING:
			live[id].stopping = true;
			put(w, e.t, SND_STOPPING, SSndStopping{ id });
			break;
		case SND_STOP:
			live.erase(id);
			put(w, e.t, SND_STOP, SSndStop{ id, !e.natural });
			break;
		case SND_GLOBALS:
			for (auto& it : live)
			{
				SLive& l = it.second;
				if (e.globals.paused && !g.paused) { l.ran += e.t - l.since; l.frozen = true; }
				if (!e.globals.paused && g.paused && l.frozen) { l.since = e.t; l.frozen = false; }
			}
			g = e.globals;
			known = true;
			put(w, e.t, SND_GLOBALS, g);
			break;
		}
	}

	uint32_t Groups() override { return (uint32_t)groups.size(); }
	bool Group(uint32_t g, SIvGroup& out) override
	{
		if (g >= groups.size()) return false;
		out = groups[g];
		return true;
	}
	bool BlockHead(uint32_t g, uint32_t, SIvBlock& h) override
	{
		if (g >= blocks.size()) return false;
		h = blocks[g].h;
		return true;
	}
	bool BlockPayload(uint32_t g, uint32_t, const uint8_t*& p, uint32_t& n) override
	{
		if (g >= blocks.size()) return false;
		p = blocks[g].raw.data();
		n = (uint32_t)blocks[g].raw.size();
		return true;
	}
	uint64_t CutUs() override { return UINT64_MAX; }
	int64_t FrameGlobalMs(uint64_t) override { return 0; }
	uint32_t DictKind(uint32_t id) override { return id >= 1 && id <= names.size() ? DK_SOUND : 0; }

	const SSrmInterval* IntervalAt(uint64_t t) override
	{
		const SSrmInterval* iv = 0;
		if (cache.At(*this, t, &iv) == IV_NONE) iv = 0;
		if (iv != last) ++decoded;
		last = iv;
		return iv;
	}
	const char* SoundName(uint32_t id) override { return id >= 1 && id <= names.size() ? names[id - 1].c_str() : 0; }
};

// ---------------------------------------------------------------------------------------------
// The view: a straight film, the listener a function of the demo time
// ---------------------------------------------------------------------------------------------

struct TView : IMixView
{
	int64_t		t0_us;
	uint32_t	rate, speed;
	bool		recorded, moves;
	int64_t		jump_at, jump_us;		// from this sample on the film is that much further
	TView(int64_t t, uint32_t r) : t0_us(t), rate(r), speed(1 << 16), recorded(true), moves(false), jump_at(INT64_MAX), jump_us(0) {}

	bool StepAt(int64_t sample, SMixStep& o) override
	{
		// whole seconds apart from the rest, so that nothing overflows
		int64_t q = sample / rate, r = sample % rate;
		if (r < 0) { r += rate; --q; }
		o.t_q16 = t0_us * 65536 + q * 1000000 * speed + r * 1000000 * speed / rate;
		if (sample >= jump_at) o.t_q16 += jump_us * 65536;
		o.speed_q16 = speed;
		o.recorded_listener = recorded;
		SMixListener l = { { 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 }, 1.f };
		if (moves)
		{
			const float a = (float)(int)((o.t_q16 / 65536 / 100) % 100000) * 1e-4f;		// 0 .. 10
			l.pos[0] = a * 3.f - 15.f;
			l.pos[2] = a;
			l.dir[0] = .6f;
			l.dir[2] = .8f;
		}
		o.listener = l;
		return true;
	}
};

static Floats render(CSrmMixerHost& h, int n, int most = 0)
{
	Floats out(n * 2);
	for (int at = 0; at < n;)
	{
		int part = most ? 1 + (int)(rnd() % most) : n;
		part = std::min(part, n - at);
		h.Render(&out[at * 2], part);
		at += part;
	}
	return out;
}

static int differs(const Floats& a, const Floats& b)
{
	for (int i = 0; i < (int)a.size(); ++i)
		if (memcmp(&a[i], &b[i], 4)) return i / 2;
	return -1;
}

static bool silent(const Floats& a, int from, int to)
{
	for (int i = from * 2; i < to * 2; ++i)
		if (a[i] != 0.f) { printf("  sound at %d\n", i / 2); return false; }
	return true;
}

// The gain of a voice by the closed form of I.9, centre of the pan law -3 dB.
static void gains(double x, double y, double z, double vol, double mn, double mx, double& l, double& r)
{
	const double d = sqrt(x * x + y * y + z * z);
	const double c = d < mn ? mn : d > mx ? mx : d;
	const double g = std::min(vol, 1.) * mn / (mn + .75 * (c - mn)), s = d > 1e-4 ? x / d : 0;
	l = g * sqrt(.5 * (1 - s));
	r = g * sqrt(.5 * (1 + s));
}

// Adds what a voice at pitch 1 sounds like at 44100, from output sample 'first' on, its sound at frame 'at'.
static void expect(std::vector<double>& e, const Pcm& p, int first, int64_t at, int last, bool loop, double l, double r)
{
	for (int i = first; i < last && i < (int)e.size() / 2; ++i, ++at)
	{
		if (i < 0) continue;
		if (!loop && at >= (int64_t)p.size()) break;
		const double s = p[(size_t)(at % (int64_t)p.size())] / 32768.;
		e[i * 2] += s * l;
		e[i * 2 + 1] += s * r;
	}
}

static double worst(const Floats& a, const std::vector<double>& e, int from, int to)
{
	double w = 0;
	for (int i = from * 2; i < to * 2; ++i) w = std::max(w, fabs(a[i] - e[i]));
	return w;
}

static int first_sample(int64_t t_us, int64_t t0_us)	// at 44100: the first sample at or after t
{
	const int64_t d = (t_us - t0_us) * 44100;
	return (int)(d >= 0 ? (d + 999999) / 1000000 : -(-d / 1000000));
}

// ---------------------------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------------------------

static void test_expected_wav()
{
	SWide w;
	TFiles f;
	f.sounds["shot"] = noise(20000);
	f.sounds["hum"] = noise(5000);
	f.sounds["tune"] = noise(700000);			// longer than the cache takes: read in windows
	TTake k;
	const uint32_t shot = k.sound("shot"), hum = k.sound("hum"), tune = k.sound("tune"), gone = k.sound("not there");
	k.globals(0, .8f, .5f, .7f);
	k.start(1234567, 1, shot, 0, 5, 0, 0, .9f);							// hard right
	k.start(1234567, 2, gone, 0, 5, 0, 0, .9f);
	k.start(1500001, 3, hum, VOF_LOOP, 0, 3, 4, .6f, 1, 2, 100, 102);	// in front and above, occluded
	k.start(700000, 4, tune, VOF_2D | VOF_MUSIC, -.5f, 0, .3f, .5f, 1, 1, 300);
	k.start(2000000, 5, shot, VOF_2D, 0, 0, 0, 3.f);					// more than full volume
	k.one(2607001, SND_STOP, 3);											// in the middle of a control step
	k.write(4);

	TView v(500000, 44100);
	CSrmMixerHost h(&f);
	CHECK(h.Start(&k, &v, 44100));
	const int n = 44100 * 3;
	const Floats out = render(h, n);

	std::vector<double> e(n * 2);
	double l, r;
	gains(5, 0, 0, .9 * .4, 1, 100, l, r);
	expect(e, f.sounds["shot"], first_sample(1234567, 500000), 0, n, false, l, r);
	gains(0, 3, 4, .6 * .4 * 102 / 255, 2, 100, l, r);
	const int cut = first_sample(2607001, 500000);
	expect(e, f.sounds["hum"], first_sample(1500001, 500000), 0, cut, true, l, r);
	gains(-.5, 0, .3, .5 * .7, 1, 300, l, r);
	expect(e, f.sounds["tune"], first_sample(700000, 500000), 0, n, false, l, r);
	gains(0, 0, 0, 3 * .4, 1, 100, l, r);
	expect(e, f.sounds["shot"], first_sample(2000000, 500000), 0, n, false, l, r);

	const double a = worst(out, e, 0, cut), b = worst(out, e, cut + 221, n);
	printf("  largest error %.2g before the cut, %.2g after it\n", a, b);
	CHECK(a < 1e-6 && b < 1e-6);
	CHECK(silent(out, 0, first_sample(700000, 500000)));
	SMixHostInfo info;
	h.Info(info);
	CHECK(info.missing_sounds == 1 && info.windows == 1);

	// through the file
	const wchar_t* path = L"srm_mixer_host_test.wav";
	Pcm pcm(n * 2);
	FloatToS16(out.data(), pcm.data(), n * 2);
	CSrmWavWriter wav;
	CHECK(wav.Open(path, 44100, 2) && wav.Write(pcm.data(), n) && wav.Close());
	FILE* file = _wfopen(path, L"rb");
	CHECK(file != 0);
	if (file)
	{
		std::vector<uint8_t> raw(44 + n * 4 + 1);
		CHECK(fread(raw.data(), 1, raw.size(), file) == raw.size() - 1);
		fclose(file);
		const short* got = (const short*)(raw.data() + 44);
		int off = 0;
		for (int i = 0; i < n * 2; ++i)
		{
			if (i / 2 >= cut && i / 2 < cut + 221) continue;
			const double x = fabs(e[i]), u = std::max(0., x - .8) / .2, y = std::min(x, .8) + .2 * u / (1 + u);
			if (fabs(got[i] - (e[i] < 0 ? -y : y) * 32768) > .51) ++off;
		}
		CHECK(off == 0);
	}
	DeleteFileW(path);
	h.Stop();
	CHECK(f.open == 0);
}

// A busy take of 40 s for the tests of cuts and seeks.
static void busy(TTake& k, TFiles& f)
{
	uint32_t snd[12];
	for (int i = 0; i < 12; ++i)
	{
		char name[16];
		sprintf(name, "s%d", i);
		f.sounds[name] = noise(i == 0 ? 1500000 : i == 1 ? 600000 : 300 + (int)(rnd() % 60000));
		snd[i] = k.sound(name);
	}
	k.globals(0, 1.f, .8f, .7f);
	k.start(100000, 1, snd[0], VOF_2D | VOF_MUSIC, -.5f, 0, .3f, .4f);
	k.start(100000, 2, snd[0], VOF_2D | VOF_MUSIC, .5f, 0, .3f, .4f);
	k.start(333333, 3, snd[1], VOF_LOOP, 4, 0, 2, .7f);						// a long loop
	uint32_t id = 4;
	for (int i = 0; i < 20; ++i, ++id)											// loops, some of them pitched
	{
		// one number per statement: the order of arguments is the compiler's
		const uint64_t t = rnd() % 3000000;
		const uint32_t what = snd[2 + rnd() % 10];
		const float x = whole(40) - 20, z = whole(40) - 20, pitch = i % 3 ? 1.f : .6f + whole(100) * .01f;
		k.start(t, id, what, VOF_LOOP, x, 0, z, .5f, pitch, 1, 25, (int)(rnd() % 256));
	}
	for (int i = 0; i < 200; ++i, ++id)											// short ones
	{
		const uint64_t t = 1000000 + rnd() % 38000000;
		const uint32_t what = snd[2 + rnd() % 10];
		const float x = whole(20) - 10, z = whole(20) - 10;
		k.start(t, id, what, 0, x, 1, z, .8f, i % 4 ? 1.f : 1.3f);
		if (i % 5 == 0) k.one(t + 100000, SND_STOPPING, id);
		if (i % 7 == 0) k.one(t + 70001, SND_REWIND, id);
		k.one(t + 220000 + rnd() % 500000, SND_STOP, id);
	}
	for (int i = 0; i < 400; ++i)												// the loops move, are hidden, change their volume
	{
		const uint64_t t = 3100000 + rnd() % 36000000;
		const uint32_t who = 4 + rnd() % 20;
		SSndUpdate& u = k.update(t, who, i % 10 == 9 && t < 20000000 ? VUF_VOLUME : i % 2 ? VUF_POSITION : VUF_OCCLUSION);
		u.position[0] = whole(60) - 30;
		u.position[2] = whole(60) - 30;
		u.occlusion = (uint8_t)rnd();
		u.volume = .3f + whole(100) * .01f;
	}
	k.write(40);
}

static uint32_t hash(uint32_t h, const Floats& x)
{
	const uint8_t* p = (const uint8_t*)x.data();
	for (size_t i = 0; i < x.size() * 4; ++i) h = (h ^ p[i]) * 16777619u;
	return h;
}

static uint32_t test_split(TTake& k, TFiles& f)
{
	uint32_t h = 2166136261u;
	for (uint32_t rate : { 44100u, 48000u })
		for (uint32_t speed : { 1u << 16, 3u << 16, 20000u })
		{
			TView v(2500000, rate);
			v.moves = true;
			v.speed = speed;
			CSrmMixerHost a(&f), b(&f), c(&f);
			a.Start(&k, &v, rate);
			b.Start(&k, &v, rate);
			c.Start(&k, &v, rate);
			const int n = (int)rate * 4;
			const Floats x = render(a, n), y = render(b, n, 3000), z = render(c, n / 4, 40);
			CHECK(differs(x, y) < 0);
			CHECK(differs(z, x) < 0);
			CHECK(x[2000] != 0.f && x[2 * n - 1] != 0.f);
			h = hash(h, x);
		}
	return h;
}

static void test_seek(TTake& k, TFiles& f)
{
	for (uint32_t rate : { 44100u, 48000u })
		for (uint32_t times : { 1u, 2u })
		{
			TView v(0, rate);
			v.moves = true;
			v.speed = times << 16;
			CSrmMixerHost h(&f);
			h.Start(&k, &v, rate);
			const int film = times == 1 ? 36 : 18;
			const Floats all = render(h, (int)rate * film);
			int loose = 0, exact = 0, tries = 0;
			double most = 0;
			for (int i = 0; i < 30; ++i)
			{
				const int at = 1 + (int)(rnd() % (film * 20 - 41));				// in 1/20 s of film
				TView s((int64_t)at * 50000 * times, rate);
				s.moves = true;
				s.speed = v.speed;
				CSrmMixerHost g(&f);
				g.Start(&k, &s, rate);
				const int n = (int)rate * 2, from = at * (int)rate / 20;
				const Floats x = render(g, n, 5000);
				const Floats want(all.begin() + from * 2, all.begin() + (from + n) * 2);
				const int where = differs(x, want);
				for (int q = 0; q < n * 2; ++q) most = std::max(most, (double)fabsf(x[q] - want[q]));
				if (s.t0_us >= 23000000)										// the volumes change up to 20 s only
				{
					++tries;
					if (where < 0) ++exact;
					else printf("  seek to %lld differs at sample %d\n", s.t0_us, where);
				}
				else if (where >= 0) ++loose;
			}
			printf("  rate %u, speed %u: %d of %d seeks exact; with volumes that change %d of %d not, by %.2g at most\n", rate, times,
				exact, tries, loose, 30 - tries, most);
			CHECK(tries > 0 && exact == tries);
			CHECK(most < 1e-6);
		}
}

// A seek far into the life of loops finds their exact starts in other intervals.
static void test_far_seek()
{
	TFiles f;
	f.sounds["a"] = noise(33333);
	TTake k;
	const uint32_t a = k.sound("a");
	k.start(1234567, 1, a, VOF_LOOP, 2, 0, 1);
	k.start(7999999, 2, a, VOF_LOOP, -2, 0, 1, .5f, .93f);
	k.start(8000400, 3, a, VOF_LOOP, 0, 0, 1);
	k.one(9000000, SND_REWIND, 3);
	k.write(400);
	TView v(380000000, 48000);
	CSrmMixerHost h(&f), g(&f);
	h.Start(&k, &v, 48000);
	render(h, 48000 * 12);
	const Floats x = render(h, 48000);
	TView s(392000000, 48000);
	g.Start(&k, &s, 48000);
	CHECK(differs(x, render(g, 48000)) < 0);

	// against the closed form, 300 s in
	SWide w;
	TView c(300000000, 44100);
	TTake one;
	one.sound("a");
	one.start(1234567, 1, a, VOF_LOOP, 2, 0, 1);
	one.write(310);
	h.Start(&one, &c, 44100);
	const Floats y = render(h, 44100);
	std::vector<double> e(y.size());
	double l, r;
	gains(2, 0, 1, .5, 1, 100, l, r);
	expect(e, f.sounds["a"], 0, -(int64_t)first_sample(1234567, 300000000), 44100, true, l, r);
	CHECK(worst(y, e, 0, 44100) < 1e-6);
}

static void test_pause()
{
	SWide w;
	TFiles f;
	f.sounds["a"] = noise(400000);
	f.sounds["m"] = noise(400000);
	TTake k;
	const uint32_t a = k.sound("a"), m = k.sound("m");
	k.globals(0, 1, 1, 1);
	k.start(1000000, 1, a, 0, 3, 0, 0);
	k.globals(5000000, 1, 1, 1, true);
	k.start(5500000, 2, m, VOF_2D, 0, 0, 0);		// the menu's own sound
	k.one(6500000, SND_STOP, 2);
	k.globals(7000000, 1, 1, 1);
	k.write(12);
	double l, r, lm, rm;
	gains(3, 0, 0, .5, 1, 100, l, r);
	gains(0, 0, 0, .5, 1, 100, lm, rm);
	for (int seek = 0; seek < 2; ++seek)			// from before the pause and from inside of it
	{
		const int64_t t0 = seek ? 6000000 : 4500000;
		TView v(t0, 44100);
		CSrmMixerHost h(&f);
		h.Start(&k, &v, 44100);
		const int n = 44100 * 3, hold = first_sample(5000000, t0), go = first_sample(7000000, t0);
		const int menu = first_sample(5500000, t0), end = first_sample(6500000, t0);
		const Floats x = render(h, n);
		std::vector<double> e(x.size());
		const int64_t held = first_sample(5000000, 0) - first_sample(1000000, 0);
		if (!seek) expect(e, f.sounds["a"], 0, first_sample(4500000, 0) - first_sample(1000000, 0), hold, false, l, r);
		expect(e, f.sounds["m"], std::max(menu, 0), std::max(0, -menu), end, false, lm, rm);
		expect(e, f.sounds["a"], go, held, n, false, l, r);
		if (!seek) CHECK(worst(x, e, 0, hold) < 1e-6 && silent(x, hold + 221, menu));
		CHECK(worst(x, e, std::max(menu, 0), end) < 1e-6);
		CHECK(silent(x, end + 221, go));
		CHECK(worst(x, e, go + 221, n) < 1e-6);
	}

	// the pitch changed before the pause: the place after it is the one that was really reached
	TTake b;
	b.sound("a");
	b.start(1000000, 1, a, 0, 3, 0, 0);
	b.update(2000000, 1, VUF_FREQUENCY).frequency = .5f;
	b.update(3000000, 1, VUF_FREQUENCY).frequency = 1.f;
	b.globals(5000000, 1, 1, 1, true);
	b.globals(7000000, 1, 1, 1);
	b.write(12);
	for (int64_t t0 : { 500000ll, 3500000ll })
	{
		TView v(t0, 44100);
		CSrmMixerHost h(&f);
		h.Start(&b, &v, 44100);
		const int n = first_sample(7500000, t0), from = first_sample(3500000, t0), hold = first_sample(5000000, t0);
		const int go = first_sample(7000000, t0);
		const Floats x = render(h, n);
		std::vector<double> e(x.size());
		expect(e, f.sounds["a"], from, 44100 * 2, hold, false, l, r);
		expect(e, f.sounds["a"], go, 44100 * 7 / 2, n, false, l, r);
		CHECK(worst(x, e, from, hold) < 1e-6 && worst(x, e, go + 221, n) < 1e-6);
	}

	// a key group inside of the pause: the held voice stands still over it, the menu's one plays on
	TTake q;
	q.sound("a");
	q.sound("m");
	q.start(1000000, 1, a, 0, 3, 0, 0);
	q.globals(5000000, 1, 1, 1, true);
	q.start(5500000, 2, m, VOF_2D, 0, 0, 0);
	q.globals(14000000, 1, 1, 1);
	q.write(20);
	for (int64_t t0 : { 4000000ll, 13000000ll })
	{
		TView v(t0, 44100);
		CSrmMixerHost h(&f);
		h.Start(&q, &v, 44100);
		const int n = first_sample(15000000, t0), from = std::max(first_sample(5500000, t0), 0), go = first_sample(14000000, t0);
		const Floats x = render(h, n);
		std::vector<double> e(x.size());
		expect(e, f.sounds["m"], from, std::max(0, -first_sample(5500000, t0)), n, false, lm, rm);
		CHECK(worst(x, e, from, go) < 1e-6);
		expect(e, f.sounds["a"], go, first_sample(5000000, 0) - first_sample(1000000, 0), n, false, l, r);
		CHECK(worst(x, e, go + 221, n) < 1e-6);
	}
}

struct TSceneTake : TTake
{
	enum { SILENT = 11957001, GAME = 11963001, MOVIE = 12023001, RESUME = 20117001, DISCONNECT = 21100000, MENU = 21200000 };
	SMixScene SoundScene(uint64_t t, uint64_t& until) override
	{
		if (t < SILENT) { until = SILENT; return { MIX_GAME, 0 }; }
		if (t < GAME) { until = GAME; return { MIX_SILENT, 0 }; }
		if (t < MOVIE) { until = MOVIE; return { MIX_GAME, 0 }; }
		if (t < RESUME) { until = RESUME; return { MIX_MOVIE, 0 }; }
		if (t < DISCONNECT) { until = DISCONNECT; return { MIX_GAME, 0 }; }
		if (t < MENU) { until = MENU; return { MIX_SILENT, 0 }; }
		until = UINT64_MAX;
		return { MIX_GAME, 6 };
	}
};

static void test_scenes()
{
	SWide w;
	TFiles f;
	const char* const film[] = {
		"intro\\final_immortal_l", "characters_voice\\scenario\\video\\final_immortal_r", "music\\credits"
	};
	const char* const loop = "intro\\loop";	// a loop under intro is still gameplay
	const char* const dialogue = "characters_voice\\scenario\\sarcofag\\monolith";
	const int64_t t0 = 11950000, film_start = 12047000, seek = 20050000;
	TSceneTake k;
	f.sounds[loop] = noise(8765);
	f.sounds[dialogue] = Pcm(44100 * 10, 8000);
	k.start(t0 - 1000000, 1, k.sound(loop), VOF_2D | VOF_LOOP, 0, 0, 0);
	k.start(t0 - 500000, 2, k.sound(dialogue), VOF_2D, 0, 0, 0);
	// The pause holds gameplay, but the soundtrack starts while paused and its carried offsets advance.
	k.globals(film_start, 1, 1, 1, true);
	for (int i = 0; i < 3; ++i)
	{
		f.sounds[film[i]] = noise(44100 * 9, 4000);
		k.start(film_start, i + 3, k.sound(film[i]), VOF_2D, 0, 0, 0);
		k.one(TSceneTake::RESUME, SND_STOP, i + 3);
	}
	k.globals(TSceneTake::RESUME, 1, 1, 1);
	f.sounds["menu"] = Pcm(44100, 3000);
	k.start(TSceneTake::MENU, 6, k.sound("menu"), VOF_2D, 0, 0, 0);
	k.write(24);

	TView v(t0, 44100);
	CSrmMixerHost h(&f);
	const int mute = first_sample(TSceneTake::SILENT, t0), game = first_sample(TSceneTake::GAME, t0);
	const int movie = first_sample(TSceneTake::MOVIE, t0), first = first_sample(film_start, t0);
	const int resume = first_sample(TSceneTake::RESUME, t0), n = resume + 500;
	CHECK(h.Start(&k, &v, 44100));
	const Floats x = render(h, n);
	CHECK(h.Start(&k, &v, 44100));
	CHECK(differs(x, render(h, n, 137)) < 0);
	CHECK(x[(mute - 1) * 2] != 0.f && silent(x, mute, game));
	CHECK(x[(movie - 1) * 2] != 0.f && silent(x, movie, first));

	double l, r;
	gains(0, 0, 0, .5, 1, 100, l, r);
	std::vector<double> e(x.size());
	const int64_t held = first_sample(film_start, t0 - 1000000);
	expect(e, f.sounds[loop], game, 44100 + game, movie, true, l, r);
	expect(e, f.sounds[dialogue], game, 22050 + game, movie, false, l, r);
	for (const char* name : film) expect(e, f.sounds[name], first, 0, resume, false, l, r);
	expect(e, f.sounds[loop], resume, held, n, true, l, r);
	expect(e, f.sounds[dialogue], resume, held - 22050, n, false, l, r);
	CHECK(worst(x, e, game + 221, movie) < 1e-6);
	CHECK(worst(x, e, first, resume) < 1e-6);
	CHECK(worst(x, e, resume + 221, n) < 1e-6);

	TView late(seek, 44100);
	const int at = first_sample(seek, t0);
	const Floats want(x.begin() + at * 2, x.begin() + resume * 2);
	for (bool exact : { false, true })
	{
		CHECK(h.Start(&k, &late, 44100, exact));	// dry preroll starts at a carried key with paused=1
		CHECK(differs(want, render(h, resume - at, 91)) < 0);
	}

	// The old loop is still listed when a menu sound starts. It must not come back with it.
	TView menu(TSceneTake::DISCONNECT, 44100);
	CHECK(h.Start(&k, &menu, 44100));
	const Floats after = render(h, 5000);
	std::vector<double> only_menu(after.size());
	expect(only_menu, f.sounds["menu"], 4410, 0, 5000, false, l, r);
	CHECK(silent(after, 0, 4410) && worst(after, only_menu, 4410, 5000) < 1e-6);
}

static void test_notification()
{
	// A 403 ms PDA cue whose natural STOP is only 350 ms from START in paced time.
	// A key falls in its last 53 ms. Compare with the whole clip over the same gameplay sound.
	TFiles f;
	f.sounds["cue"] = Pcm(17772, 12000);
	f.sounds["world"] = noise(11231);
	TTake whole, paced, cut;
	for (TTake* k : { &whole, &paced, &cut })
	{
		k->start(2000000, 1, k->sound("world"), VOF_LOOP, 0, 0, 1);
		k->start(3620000, 2, k->sound("cue"), VOF_2D | VOF_ACTOR, 0, 0, 0);
		k->one(k == &whole ? 4024000 : 3970000, SND_STOP, 2);
		k->ev.back().natural = k != &cut;
		k->write(8);
	}
	CSrmMixerHost h(&f);
	for (int hz : { 44100, 48000 })
	{
		TView v(3500000, hz);
		CHECK(h.Start(&whole, &v, hz));
		const Floats expected = render(h, hz);
		CHECK(h.Start(&paced, &v, hz));
		CHECK(differs(expected, render(h, hz, 113)) < 0);
		CHECK(h.Start(&cut, &v, hz));
		const Floats stopped = render(h, hz);
		CHECK(differs(expected, stopped) >= hz * 47 / 100);
		CHECK(stopped[hz] != expected[hz]);
		TView seek(4000000, hz);
		const Floats tail(expected.begin() + hz, expected.end());
		for (bool exact : { false, true })
		{
			CHECK(h.Start(&paced, &seek, hz, exact));
			CHECK(differs(tail, render(h, hz / 2, 67)) < 0);
		}
	}

	// A load really does cut the cue. Nothing comes back when the next level opens.
	TSceneTake load;
	load.start(11580000, 1, load.sound("cue"), VOF_2D | VOF_ACTOR, 0, 0, 0);
	load.one(11930000, SND_STOP, 1);
	load.ev.back().natural = true;
	load.write(16);
	TView v(11900000, 44100);
	CHECK(h.Start(&load, &v, 44100));
	const Floats x = render(h, 4410);
	const int until = first_sample(TSceneTake::SILENT, v.t0_us);
	CHECK(x[(until - 1) * 2] != 0.f && silent(x, until, 4410));
}

static void test_rules()
{
	SWide w;
	TFiles f;
	f.sounds["dc"] = Pcm(44100, 16384);
	f.sounds["n"] = noise(44100);
	TTake k;
	const uint32_t dc = k.sound("dc"), n = k.sound("n");
	k.start(1000000, 1, dc, VOF_2D, 0, 0, 0, 1, .5f);					// half pitch: over at its nominal length all the same
	k.start(4500000, 2, dc, VOF_LOOP, 0, 0, 5, 1, 1, 1, 100, 51);		// occluded to 0.2
	k.one(6000000, SND_STOP, 2);
	k.start(8000000, 3, n, VOF_LOOP, 0, 0, 2);
	k.one(8700007, SND_REWIND, 3);
	k.start(8100000, 4, dc, 0, 0, 0, 500, 1, 1, 1, 100);				// out of its range
	k.write(16);

	CSrmMixerHost h(&f);
	TView v(1000000, 44100);
	h.Start(&k, &v, 44100);
	Floats x = render(h, 44100 * 2);
	CHECK(fabs(x[2 * 44000] - .5 * sqrt(.5)) < 1e-5);
	CHECK(silent(x, 44100 + 735 + 221, 44100 * 2));

	double level[2];
	for (int recorded = 0; recorded < 2; ++recorded)
	{
		TView o(5000000, 44100);
		o.recorded = recorded != 0;
		h.Start(&k, &o, 44100);
		level[recorded] = render(h, 2000)[3000];
	}
	CHECK(fabs(level[1] / level[0] - .2) < 1e-5 && fabs(level[0] - .5 * .25 * sqrt(.5)) < 1e-6);

	// the master volume of the recorded game
	TTake quiet;
	quiet.sound("dc");
	quiet.globals(0, 1, 1, 1);
	quiet.ev.back().globals.master = .5f;
	quiet.start(1000000, 1, dc, VOF_LOOP | VOF_2D, 0, 0, 0, .8f);
	quiet.write(4);
	TView m(2000000, 44100);
	h.Start(&quiet, &m, 44100);
	x = render(h, 2000);
	CHECK(fabs(x[0] - .5 * .5 * .8 * sqrt(.5)) < 1e-6 && fabs(x[3999] - .5 * .5 * .8 * sqrt(.5)) < 1e-6);

	// a voice that comes back into its range rises from silence as in the engine, by a tenth of the rest per step
	TTake away;
	away.sound("dc");
	away.start(1000000, 1, dc, VOF_LOOP, 0, 0, 25, .5f, 1, 10, 20);
	SSndUpdate& u = away.update(3000000, 1, VUF_POSITION);
	u.position[0] = u.position[1] = 0;
	u.position[2] = 15;
	away.write(8);
	for (int64_t t0 : { 2500000ll, 500000ll, 2950000ll })
	{
		TView o(t0, 44100);
		h.Start(&away, &o, 44100);
		const int in = first_sample(3000000, t0);			// the beginning of a control step
		x = render(h, in + 735 * 60);
		CHECK(silent(x, 0, in + 1));
		const double full = .5 * .5 * 10 / (10 + .75 * 5) * sqrt(.5);
		for (int s : { 1, 2, 5, 20, 59 }) CHECK(fabs(x[2 * (in + s * 735)] - full * (1 - pow(.9, s))) < 1e-5);
	}

	// a rewind: the old place fades out over 5 ms, the new one is there at once
	TView r(8000000, 44100);
	h.Start(&k, &r, 44100);
	x = render(h, 44100);
	std::vector<double> e(x.size());
	double gl, gr;
	gains(0, 0, 2, .5, 1, 100, gl, gr);
	const int back = first_sample(8700007, 8000000);
	expect(e, f.sounds["n"], 0, 0, back, true, gl, gr);
	expect(e, f.sounds["n"], back, 0, 44100, true, gl, gr);
	CHECK(worst(x, e, 0, back) < 1e-6 && worst(x, e, back + 221, 44100) < 1e-6);

	// a cut of the film
	TView c(8000000, 44100);
	c.jump_at = 735 * 10;
	c.jump_us = 450000;
	h.Start(&k, &c, 44100);
	x = render(h, 44100 / 5);
	std::fill(e.begin(), e.end(), 0.);
	expect(e, f.sounds["n"], 7350, 7350 + 44100 * 45 / 100, 44100 / 5, true, gl, gr);
	CHECK(worst(x, e, 7350 + 221, 44100 / 5) < 1e-6);

	// silence where there is no film, no speed, no demo
	TView z(-3000000, 44100);
	h.Start(&k, &z, 44100);
	CHECK(silent(render(h, 44100 * 2), 0, 44100 * 2));
	TView still(5000000, 44100);
	still.speed = 0;
	h.Start(&k, &still, 44100);
	CHECK(silent(render(h, 4000), 0, 4000));
	h.Stop();
	CHECK(silent(render(h, 100), 0, 100) && f.open == 0);
	CHECK(!h.Start(&k, &v, 22050) && !h.Start(0, &v, 44100) && !h.Start(&k, 0, 44100));
}

// 400 voices: the mixer gets the 256 nearest, and they sound as if the others were not there.
static void test_nearest()
{
	TFiles f;
	f.sounds["a"] = noise(5000, 500);
	TTake all, some;
	all.sound("a");
	some.sound("a");
	std::vector<int> order(400);
	for (int i = 0; i < 400; ++i) order[i] = i;
	for (int i = 399; i > 0; --i) std::swap(order[i], order[rnd() % (i + 1)]);
	for (int i = 0; i < 400; ++i)
	{
		const float d = 2.f + (float)order[i] * .1f;
		all.start(1000000 + i * 100, i + 1, 1, VOF_LOOP, d, 0, 0, .5f, 1, 1, 1000);
		if (order[i] < 256) some.start(1000000 + i * 100, i + 1, 1, VOF_LOOP, d, 0, 0, .5f, 1, 1, 1000);
	}
	all.write(8);
	some.write(8);
	TView v(2000000, 48000);
	CSrmMixerHost a(&f), b(&f);
	a.Start(&all, &v, 48000);
	b.Start(&some, &v, 48000);
	CHECK(differs(render(a, 48000), render(b, 48000)) < 0);
	SMixHostInfo i;
	a.Info(i);
	CHECK(i.voices == 400 && i.listed == 256);
}

// More live voices than the mixer plays: a new one starts at its sample, and nothing depends on the caller's calls.
static void test_crowd()
{
	TFiles f;
	f.sounds["quiet"] = noise(5000, 500);
	f.sounds["shot"] = noise(20000, 8000);
	Floats few;
	for (int loops : { 100, 255, 300, 511 })
	{
		TTake k;
		k.sound("quiet");
		k.sound("shot");
		for (int i = 0; i < loops; ++i) k.start(1000000 + i * 100, i + 1, 1, VOF_LOOP, 3.f + (float)i * .1f, 0, 0, 0.f, 1, 1, 1000);
		k.start(3004000, 1000, 2, 0, 1.f, 0, 0, .5f, 1, 1, 1000);
		k.write(8);
		TView v(2900000, 48000);
		CSrmMixerHost h(&f);
		h.Start(&k, &v, 48000);
		const Floats x = render(h, 14400);
		CHECK(silent(x, 0, 4992) && x[4992 * 2 + 1] != 0.f);		// it is on the right
		if (few.empty()) few = x;
		CHECK(differs(few, x) < 0);
		h.Start(&k, &v, 48000);
		CHECK(differs(few, render(h, 14400, 100)) < 0);
	}

	// the listener walks along a line of loops: the 256 nearest change all the time
	for (int loops : { 257, 300, 400 })
	{
		TTake k;
		k.sound("quiet");
		for (int i = 0; i < loops; ++i)
			k.start(1000000 + i * 100, i + 1, 1, VOF_LOOP, (float)(i - loops / 2) * .2f, 0, 1, .5f, 1, 1, 1000);
		k.write(12);
		TView v(2000000, 48000);
		v.moves = true;
		CSrmMixerHost h(&f);
		h.Start(&k, &v, 48000);
		const Floats x = render(h, 48000);
		h.Start(&k, &v, 48000);
		CHECK(differs(x, render(h, 48000, 3000)) < 0);
		for (int part : { 800, 1920 })
		{
			h.Start(&k, &v, 48000);
			Floats y(x.size());
			for (int at = 0; at < 48000; at += part) h.Render(&y[at * 2], part);
			CHECK(differs(x, y) < 0);
		}
		TView s(2500000, 48000);
		s.moves = true;
		h.Start(&k, &s, 48000);
		CHECK(differs(render(h, 24000), Floats(x.begin() + 48000, x.end())) < 0);
	}
}

// More long sounds than windows: the nearest are heard, wherever the playing began.
static void test_many_long()
{
	TFiles f;
	f.sounds["long"] = noise(600000, 1000);
	TTake all, near_ones;
	all.sound("long");
	near_ones.sound("long");
	for (int i = 0; i < 40; ++i)											// the far ones start first
	{
		const float d = 45.f - (float)i;
		all.start(1000000 + i * 1000, i + 1, 1, VOF_LOOP, d, 0, 0, .5f, 1, 1, 1000);
		if (i >= 40 - SRMD_MIX_LONG) near_ones.start(1000000 + i * 1000, i + 1, 1, VOF_LOOP, d, 0, 0, .5f, 1, 1, 1000);
	}
	all.write(8);
	near_ones.write(8);
	TView v(2000000, 48000);
	CSrmMixerHost a(&f), b(&f);
	a.Start(&all, &v, 48000);
	b.Start(&near_ones, &v, 48000);
	CHECK(differs(render(a, 24000), render(b, 24000)) < 0);

	for (int loops : { 40, 400 })
	{
		TTake k;
		k.sound("long");
		for (int i = 0; i < loops; ++i)
			k.start(1000000 + i * 100, i + 1, 1, VOF_LOOP, (float)(i - loops / 2) * .2f, 0, 1, .5f, 1, 1, 1000);
		k.write(12);
		TView p(2000000, 48000), s(4000000, 48000);
		p.moves = s.moves = true;
		a.Start(&k, &p, 48000);
		render(a, 48000, 1920);
		render(a, 48000);
		b.Start(&k, &s, 48000);
		CHECK(differs(render(a, 24000), render(b, 24000)) < 0);
		SMixHostInfo i;
		a.Info(i);
		CHECK(i.windows >= SRMD_MIX_LONG && i.windows <= SRMD_MIX_WINDOWS);
	}
	a.Stop();
	b.Stop();
	CHECK(f.open == 0);
}

// Full cache, and more short sounds than there are windows: the long one finds its window all the same.
static void test_long_beside_short()
{
	SWide w;
	TFiles f;
	TTake k;
	const int fit = 33, more = SRMD_MIX_WINDOWS + 10;							// of 1 MB each
	const Pcm quiet(500000, 1);
	for (int i = 0; i < fit + more; ++i)
	{
		const std::string name = "q" + std::to_string(i);
		f.sounds[name] = quiet;
		k.start(1000000, i + 1, k.sound(name), VOF_2D, 0, 0, 0, 0.f);
	}
	f.sounds["long"] = noise(600000);
	k.start(1500000, 1000, k.sound("long"), VOF_LOOP, 2, 0, 1);					// asks after all the others
	k.write(8);
	TView v(1000000, 44100);
	CSrmMixerHost h(&f);
	h.Start(&k, &v, 44100);
	const Floats x = render(h, 44100);
	std::vector<double> e(x.size());
	double l, r;
	gains(2, 0, 1, .5, 1, 100, l, r);
	expect(e, f.sounds["long"], first_sample(1500000, 1000000), 0, 44100, true, l, r);
	CHECK(worst(x, e, 0, 44100) < 1e-6);
	SMixHostInfo i;
	h.Info(i);
	CHECK(i.windows == SRMD_MIX_LONG + 1 && i.cache_bytes == (uint32_t)fit * 1000000);
}

// The limit of long sounds is reached by those in range. The ones beyond their range stay listed beside them, so one
// that comes back rises from silence and does not begin as a new voice.
static void test_long_out_of_range()
{
	SWide w;
	TFiles f;
	f.sounds["dc"] = Pcm(600000, 16384);
	TTake k;
	k.sound("dc");
	uint32_t id = 1;
	for (int i = 0; i < SRMD_MIX_LONG + 1; ++i, ++id)
		k.start(1000000, id, 1, VOF_LOOP, 0, 0, 16.f + (float)i * .1f, 0.f, 1, 10, 20);
	const uint32_t back = id + 20;
	for (int i = 0; i < 40; ++i, ++id) k.start(1000000, id, 1, VOF_LOOP, 0, 0, 25, .5f, 1, 10, 20);
	SSndUpdate& u = k.update(3000000, back, VUF_POSITION);
	u.position[0] = u.position[1] = 0;
	u.position[2] = 15;
	k.write(8);
	TView v(2500000, 44100);
	CSrmMixerHost h(&f);
	h.Start(&k, &v, 44100);
	const int in = first_sample(3000000, 2500000);			// the beginning of a control step
	const Floats x = render(h, in + 735 * 60);
	CHECK(silent(x, 0, in + 1));
	const double full = .5 * .5 * 10 / (10 + .75 * 5) * sqrt(.5);
	for (int s : { 1, 2, 5, 20, 59 }) CHECK(fabs(x[2 * (in + s * 735)] - full * (1 - pow(.9, s))) < 1e-5);
}

struct TWalk : TView			// the listener stands at 0 and from one sample on at x = 30
{
	int64_t		at;
	TWalk(int64_t t, uint32_t r, int64_t a) : TView(t, r), at(a) {}
	bool StepAt(int64_t sample, SMixStep& o) override
	{
		if (!TView::StepAt(sample, o)) return false;
		if (sample >= at) o.listener.pos[0] = 30;
		return true;
	}
};

// 33 long loops in a row: the step to the other end lets the last one in. It has a window from the first sample on, while
// the one that goes still fades out of its own.
static void test_long_exchange()
{
	SWide w;
	TFiles f;
	f.sounds["long"] = noise(600000);
	TTake k;
	k.sound("long");
	const int loops = SRMD_MIX_LONG + 1, step = 735 * 10, n = 44100 / 2;
	for (int i = 1; i <= loops; ++i)
		k.start(1000000, i, 1, VOF_LOOP, (float)i, 0, 0, i == loops ? .5f : 0.f);
	k.write(8);
	TWalk v(2000000, 44100, step);
	CSrmMixerHost h(&f);
	h.Start(&k, &v, 44100);
	const Floats x = render(h, n);
	std::vector<double> e(x.size());
	double l, r;
	gains(loops - 30, 0, 0, .5, 1, 100, l, r);
	expect(e, f.sounds["long"], step, 44100 + step, n, true, l, r);
	for (int i = 0; i < 220; ++i)												// it comes in over 5 ms
	{
		e[(step + i) * 2] *= i / 220.;
		e[(step + i) * 2 + 1] *= i / 220.;
	}
	CHECK(silent(x, 0, step));
	CHECK(worst(x, e, step, n) < 1e-6);
}

// A full cache, and the only sound that does not play any more is still fading out: it stays until the fade is over.
static void test_evict_fading()
{
	SWide w;
	TFiles f;
	TTake k;
	const int held = 33;														// of 1 MB each; one more does not fit
	for (int i = 0; i < held + 2; ++i)
	{
		const std::string name = "e" + std::to_string(i);
		f.sounds[name] = noise(500000, i < held - 1 ? 1 : 8000);
		k.sound(name);
	}
	for (int i = 0; i < held; ++i) k.start(1000000, i + 1, i + 1, VOF_2D, 0, 0, 0, i < held - 1 ? 0.f : .5f);
	k.one(2000000, SND_STOP, held);												// one goes, the next comes at that sample
	k.start(2000000, held + 1, held + 1, VOF_2D, 0, 0, 0);
	k.one(3000000, SND_STOP, held + 1);
	k.start(4000000, held + 2, held + 2, VOF_2D, 0, 0, 0);						// takes the place of the first
	k.write(8);
	TView v(1000000, 44100);
	CSrmMixerHost h(&f);
	h.Start(&k, &v, 44100);
	const Floats x = render(h, 44100 * 4);
	std::vector<double> e(x.size());
	double l, r;
	gains(0, 0, 0, .5, 1, 100, l, r);
	expect(e, f.sounds["e" + std::to_string(held - 1)], 0, 0, 44100, false, l, r);
	expect(e, f.sounds["e" + std::to_string(held)], 44100, 0, 88200, false, l, r);
	expect(e, f.sounds["e" + std::to_string(held + 1)], 44100 * 3, 0, 44100 * 4, false, l, r);
	const Pcm& old = f.sounds["e" + std::to_string(held - 1)];
	for (int i = 0; i < 220; ++i)												// the click guard, 5 ms
	{
		const double s = old[(size_t)(44100 + i)] / 32768. * (220 - i) / 220;
		e[(44100 + i) * 2] += s * l;
		e[(44100 + i) * 2 + 1] += s * r;
	}
	CHECK(worst(x, e, 0, 88200) < 1e-6);
	CHECK(worst(x, e, 88200 + 221, 44100 * 4) < 1e-6);
	SMixHostInfo i;
	h.Info(i);
	CHECK(i.cache_bytes == (uint32_t)held * 1000000);
}

// More decoded sound than the cache takes, and more long sounds than there are windows.
static void test_cache()
{
	SWide w;
	TFiles f;
	TTake k;
	double l, r;
	gains(0, 0, 0, .5, 1, 100, l, r);
	for (int i = 0; i < 50; ++i)
	{
		const std::string name = "c" + std::to_string(i);
		f.sounds[name] = noise(500000, 2000);
		const uint32_t s = k.sound(name);
		k.start(1000000 + i * 200000, i + 1, s, VOF_2D, 0, 0, 0);
		k.one(1400000 + i * 200000, SND_STOP, i + 1);
	}
	for (int i = 0; i < 70; ++i) k.start(13000000, 100 + i, 1 + i % 50, VOF_2D, 0, 0, 0);
	k.write(16);
	TView v(1000000, 44100);
	CSrmMixerHost h(&f);
	h.Start(&k, &v, 44100);
	const int n = 8820 * 50;
	const Floats x = render(h, n);
	std::vector<double> e(x.size());
	for (int i = 0; i < 50; ++i) expect(e, f.sounds["c" + std::to_string(i)], i * 8820, 0, (i + 2) * 8820, false, l, r);
	double off = 0;
	for (int i = 2; i < 50; ++i) off = std::max(off, worst(x, e, i * 8820 + 221, (i + 1) * 8820));
	CHECK(off < 1e-6);
	SMixHostInfo i;
	h.Info(i);
	CHECK(i.cache_bytes <= SRMD_MIX_CACHE_BYTES && i.cache_bytes > SRMD_MIX_CACHE_BYTES - 2000000);
	TView late(13000000, 44100);
	h.Start(&k, &late, 44100);
	render(h, 44100);
	h.Info(i);
	printf("  50 sounds of 1 MB at once: cache %u KB, %u windows\n", i.cache_bytes / 1024, i.windows);
	CHECK(i.cache_bytes <= SRMD_MIX_CACHE_BYTES && i.windows > 0 && i.windows <= SRMD_MIX_WINDOWS);
	h.Stop();
	CHECK(f.open == 0);

	// a window reads what is played, not the whole sound, also over the end of a loop
	TFiles g;
	g.sounds["long"] = noise(600000);
	TTake q;
	q.sound("long");
	q.start(500000, 1, 1, VOF_LOOP, 0, 0, 1);
	q.write(40);
	TView u(13000000, 44100);
	CSrmMixerHost p(&g);
	p.Start(&q, &u, 44100);
	const Floats y = render(p, 44100 * 3, 2000);
	std::vector<double> d(y.size());
	gains(0, 0, 1, .5, 1, 100, l, r);
	expect(d, g.sounds["long"], 0, -(int64_t)first_sample(500000, 13000000), 44100 * 3, true, l, r);
	CHECK(worst(y, d, 0, 44100 * 3) < 1e-6);
	CHECK(g.read < 44100 * 4);
}

struct TOutput : IMixOutput
{
	bool		device, opened;
	int			opens;
	uint32_t	queued, offset;
	Pcm			got;
	TOutput() : device(true), opened(false), opens(0), queued(0), offset(0) {}
	bool Open(uint32_t) override
	{
		if (!device) return false;
		opened = true;
		++opens;
		queued = 0;
		offset = 0;
		got.clear();
		return true;
	}
	uint32_t Queued(uint32_t& played_frames) override
	{
		played_frames = queued ? offset : 0;
		return queued;
	}
	void Queue(const short* s, uint32_t n) override
	{
		CHECK(opened);
		got.insert(got.end(), s, s + n * 2);
		++queued;
	}
	void Close() override { opened = false; queued = 0; }
};

static void test_tinnitus()
{
	// The blast is behind the moving listener. Only the actor's hit sound should follow the listener.
	SWide w;
	const int hz = 44100;
	const char* name = "affects\\tinnitus3a";
	TFiles f;
	f.sounds[name] = noise(6 * hz);
	f.sounds["step"] = Pcm(hz, 8000);
	TTake k;
	const uint32_t sound = k.sound(name);
	k.globals(3000000, .5f, .1f, 1);
	k.start(3500000, 1, sound, VOF_ACTOR, 50, 0, 0, .5f, 1, 1, 10, 0);
	k.start(3500000, 2, sound, VOF_ACTOR | VOF_2D, 1, 0, 0, 1);	// scripted use, panned and deafened
	k.start(3500000, 3, sound, 0, 50, 0, 0, 1, 1, 1, 10);
	k.start(3500000, 4, k.sound("step"), VOF_ACTOR, 50, 0, 0, 1, 1, 1, 10);
	k.write(12);

	CSrmMixerHost h(&f);
	TView v(3400000, hz);
	v.moves = true;
	CHECK(h.Start(&k, &v, hz));
	const int first = hz / 10, n = first + 6 * hz + 100;
	const Floats film = render(h, n);
	std::vector<double> expected(film.size());
	double l, r;
	gains(0, 0, 0, .25, 1, 10, l, r);
	expect(expected, f.sounds[name], first, 0, n, false, l, r);
	expect(expected, f.sounds[name], first, 0, n, false, 0, .05);
	CHECK(worst(film, expected, 0, n) < 1e-6);

	// A cold preview seek starts its preroll at a carried key. Keep the original sample offset.
	const int64_t seek = 8500000;
	TOutput out;
	CSrmSoundPreview preview(&f, &out);
	const SMixListener listener = { { 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 }, 1.f };
	preview.Frame(&k, seek * 65536, listener, true, true);
	Pcm want(CSrmSoundPreview::BLOCK * CSrmSoundPreview::BLOCKS * 2);
	FloatToS16(film.data() + (first + 5 * hz) * 2, want.data(), (int)want.size());
	CHECK(out.opened && out.got == want);
}

// The present volumes (IMixDemo::Volumes) take the place of the recorded snd_volume_eff and snd_volume_music.
struct TVolumes : TTake
{
	bool	present;
	float	effects, music;
	TVolumes() : present(false), effects(0), music(0) {}
	bool Volumes(float& e, float& m) const override
	{
		if (!present) return false;
		e = effects;
		m = music;
		return true;
	}
};

static void test_volumes()
{
	SWide w;
	const int hz = 44100, n = hz;
	const char* name = "affects\\tinnitus3a";
	TFiles f;
	f.sounds[name] = noise(2 * hz);
	f.sounds["world"] = noise(11231);
	f.sounds["tune"] = noise(9001);
	f.sounds["cue"] = Pcm(17772, 12000);
	// an effect, music, the ringing after a blast, a notification that is finished behind its STOP
	auto build = [&](TVolumes& k, bool globals, float effects, float factor, float music)
	{
		if (globals) k.globals(0, effects, factor, music);
		k.start(1000000, 1, k.sound("world"), VOF_LOOP, 0, 0, 1);
		k.start(1000000, 2, k.sound("tune"), VOF_LOOP | VOF_2D | VOF_MUSIC, .5f, 0, .3f);
		k.start(3000000, 3, k.sound(name), VOF_ACTOR, 50, 0, 0, .5f, 1, 1, 10);
		k.start(3120000, 4, k.sound("cue"), VOF_2D | VOF_ACTOR, 0, 0, 0);
		k.one(3470000, SND_STOP, 4);
		k.ev.back().natural = true;
		k.write(8);
	};
	CSrmMixerHost h(&f);
	TView v(2900000, hz);
	auto play = [&](bool globals, float effects, float factor, float music, const float* now)
	{
		TVolumes k;
		if (now) { k.present = true; k.effects = now[0]; k.music = now[1]; }
		build(k, globals, effects, factor, music);
		CHECK(h.Start(&k, &v, hz));
		const Floats x = render(h, n);
		h.Stop();
		return x;
	};
	const float now[2] = { .8f, .7f };
	const Floats want = play(true, .8f, .5f, .7f, 0);
	CHECK(differs(want, play(true, .2f, .5f, .3f, 0)) >= 0);			// the recorded ones count without an answer
	CHECK(differs(want, play(true, .2f, .5f, .3f, now)) < 0);
	CHECK(differs(want, play(true, 0.f, .5f, 1.f, now)) < 0);
	CHECK(differs(want, play(true, .2f, .25f, .3f, now)) >= 0);		// the factor stays the recorded one
	CHECK(differs(play(true, .8f, .25f, .7f, 0), play(true, .2f, .25f, .3f, now)) < 0);
	CHECK(differs(play(false, 1, 1, 1, now), play(true, .8f, 1.f, .7f, 0)) < 0);	// a take without globals

	// held to 0 .. 1; what is no number leaves the recorded one
	const float wild[2] = { 3.f, -1.f };
	CHECK(differs(play(true, 1.f, .5f, 0.f, 0), play(true, .2f, .5f, .3f, wild)) < 0);
	uint32_t bits[2] = { 0x7fc00000u, 0x7f800000u };
	float no_number[2];
	memcpy(no_number, bits, sizeof no_number);
	CHECK(differs(play(true, .2f, .5f, .3f, 0), play(true, .2f, .5f, .3f, no_number)) < 0);
}

static void test_initial_pause_baseline()
{
	TFiles f;
	f.sounds["loop"] = noise(8765);
	struct TBaseline : TTake
	{
		uint64_t from = 0;
		uint64_t PauseFromUs() const override { return from; }
	};
	TBaseline stale, running, resumed;
	stale.from = UINT64_MAX;
	resumed.from = 15000000;
	for (TTake* take : { &stale, &running, &resumed })
	{
		take->globals(1000000, 1, 1, 1, take != &running);
		take->start(1500000, 1, take->sound("loop"), VOF_LOOP | VOF_2D, 0, 0, 0);
		take->globals(9000000, .5f, 1, 1, take != &running);
		if (take == &resumed)
		{
			take->globals(15000000, .5f, 1, 1);
			take->globals(17000000, .5f, 1, 1, true);
		}
		take->write(28);
	}

	const int64_t seek = 13000000;
	const int n = CSrmSoundPreview::BLOCK * CSrmSoundPreview::BLOCKS;
	TView v(seek, 44100), late(25000000, 44100);
	CSrmMixerHost h(&f);
	CHECK(h.Start(&running, &v, 44100, false));
	const Floats want = render(h, n);
	CHECK(want != Floats(n * 2, 0.f));
	for (bool exact : { false, true })
	{
		CHECK(h.Start(&stale, &v, 44100, exact));
		CHECK(differs(want, render(h, n)) < 0);
		// A cold seek past a real transition still freezes the carried voice.
		CHECK(h.Start(&resumed, &late, 44100, exact));
		CHECK(silent(render(h, n), 0, n));
		// Seeking back must also recover the initial baseline.
		CHECK(h.Start(&resumed, &v, 44100, exact));
		CHECK(differs(want, render(h, n)) < 0);
	}

	TOutput out;
	CSrmSoundPreview preview(&f, &out);
	const SMixListener l = { { 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 }, 1.f };
	preview.Frame(&stale, seek * 65536, l, true, true);
	Pcm pcm(n * 2);
	FloatToS16(want.data(), pcm.data(), n * 2);
	CHECK(out.opened && out.got == pcm);
}

static void test_preview(TTake& k, TFiles& f)
{
	TOutput o;
	CSrmSoundPreview p(&f, &o);
	const SMixListener l = { { 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 }, 1.f };
	int64_t t = 5000000;
	p.Frame(&k, t * 65536, l, true, false);
	CHECK(o.opens == 0);
	for (int i = 0; i < 200; ++i, t += 20000)				// the device plays one block a frame
	{
		if (i && o.queued) --o.queued;
		p.Frame(&k, t * 65536, l, true, true);
		CHECK(o.queued == CSrmSoundPreview::BLOCKS);
	}
	CHECK(o.opens == 1);
	TView v(5000000, 44100);
	CSrmMixerHost h(&f);
	h.Start(&k, &v, 44100, false);
	const int n = (int)o.got.size() / 2;
	const Floats x = render(h, n);
	Pcm want(n * 2);
	FloatToS16(x.data(), want.data(), n * 2);
	CHECK(want == o.got && n == 207 * CSrmSoundPreview::BLOCK);

	p.Frame(&k, (t + 60000) * 65536, l, true, true);		// the picture a little ahead: goes on
	CHECK(o.opens == 1);
	p.Frame(&k, (t + 9000000) * 65536, l, true, true);		// a seek
	CHECK(o.opens == 2 && o.queued == CSrmSoundPreview::BLOCKS);
	p.Frame(&k, (t + 9000000) * 65536, l, true, false);		// paused
	CHECK(!o.opened);
	o.device = false;
	p.Frame(&k, t * 65536, l, true, true);
	o.device = true;
	p.Frame(&k, t * 65536, l, true, true);					// does not ask again and again
	CHECK(o.opens == 2);
	p.Frame(&k, t * 65536, l, true, false);
	p.Frame(&k, t * 65536, l, true, true);
	CHECK(o.opens == 3);

	// With 840 of 882 frames played, the picture is only 82 ms ahead of
	// the sound. Counting from the block start would restart it mid-flight.
	o.offset = 840;
	p.Frame(&k, (t + 101000) * 65536, l, true, true);
	CHECK(o.opens == 3 && o.queued == CSrmSoundPreview::BLOCKS);
	p.Frame(&k, (t + 120000) * 65536, l, true, true);		// now the actual drift exceeds 100 ms
	CHECK(o.opens == 4 && o.queued == CSrmSoundPreview::BLOCKS);
	p.Stop();
	CHECK(!o.opened);
}

// Each preview owns a mixer. Keep the three independent fixtures off one Win32 stack frame.
static void test_preview_movie()
{
	const SMixListener l = { { 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 }, 1.f };
	// The sound card is still on the previous block when the editor enters a
	// movie. The normal 100 ms drift allowance must not keep that block alive.
	TSceneTake cut;
	cut.start(11000000, 1, cut.sound("game"), VOF_LOOP | VOF_2D, 0, 0, 0);
	cut.write(15);
	TFiles scene_files;
	scene_files.sounds["game"] = Pcm(44100, 8000);
	TOutput device;
	CSrmSoundPreview preview(&scene_files, &device);
	const int64_t entry = TSceneTake::MOVIE;
	preview.Frame(&cut, (entry - 40000) * 65536, l, true, true);
	CHECK(device.opens == 1 && !device.got.empty() && device.got[0] != 0);
	device.offset = 840;
	preview.Frame(&cut, entry * 65536, l, true, true);
	CHECK(device.opens == 2 && device.queued == CSrmSoundPreview::BLOCKS);
	CHECK(device.got == Pcm(device.got.size(), 0));
}

static void test_preview_far()
{
	const SMixListener l = { { 0, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 }, 1.f };
	TOutput o;
	// Loops from all over a long film: the start of the preview does not look for each one's beginning.
	TFiles g;
	g.sounds["a"] = noise(33333);
	TTake q;
	q.sound("a");
	for (int i = 0; i < 40; ++i) q.start(500000 + i * 8000000ll, i + 1, 1, VOF_LOOP, 2, 0, 1);
	q.write(340);
	CSrmSoundPreview far_one(&g, &o);
	far_one.Frame(&q, 330000000ll * 65536, l, true, true);
	CHECK(o.opened && q.decoded <= 5);
	const int at_start = q.decoded;
	CSrmMixerHost exact(&g);
	TView late(330000000, 44100);
	exact.Start(&q, &late, 44100);
	printf("  key intervals asked for: %d by the preview, %d by an exact start\n", at_start, q.decoded - at_start);
	CHECK(q.decoded - at_start > 20);
}

struct TJumpy : IMixView
{
	bool StepAt(int64_t, SMixStep& o) override
	{
		memset(&o, 0, sizeof o);
		o.t_q16 = rnd() % 40 ? (3990000ll + rnd() % 100000) * 65536 : (int64_t)((uint64_t)rnd() << 32) * (rnd() % 2 ? 1 : -1);
		o.speed_q16 = rnd() % 10 ? 65536 : rnd() >> (rnd() % 32);
		o.recorded_listener = 1;
		o.listener.dir[2] = o.listener.up[1] = o.listener.master = 1;
		if (rnd() % 50 == 0) memset(o.listener.pos, 0xff, 12);
		return rnd() % 20 != 0;
	}
};

// Values at the limits of the format, offsets of weeks, a view that jumps: no crash, no endless run, finite sound.
static void test_hostile()
{
	TFiles f;
	f.sounds["x"] = noise(1);
	f.sounds["y"] = noise(17);
	f.sounds["z"] = noise(530000);
	const float ext[] = { 0.f, .01f, 1.f, 16.f, 100.f, 10000.f, 100000.f };
	for (int round = 0; round < 60; ++round)
	{
		TTake k;
		k.sound("x");
		k.sound("y");
		k.sound("z");
		k.sound("none");
		for (uint32_t id = 1; id <= 700; ++id)
		{
			const uint64_t t = round % 2 ? rnd() % 12000000 : 4000000 + rnd() % 3000;
			SSndStart& s = k.start(t, id, 1 + rnd() % 4, (int)(rnd() & 31), ext[rnd() % 7], -ext[rnd() % 7], ext[rnd() % 7],
				ext[rnd() % 4], ext[1 + rnd() % 4], ext[1 + rnd() % 5], ext[1 + rnd() % 5], (int)(rnd() % 256));
			s.offset_ms = rnd() % 3 ? 0 : rnd();
			if (rnd() % 2)
			{
				TTake::SEv& r = k.add(t + rnd() % 5000, SND_REWIND);
				r.update.voice = id;
				r.offset = rnd() % 2 ? rnd() : 0;
			}
			if (rnd() % 2) k.update(t + rnd() % 5000, id, VUF_FREQUENCY).frequency = ext[1 + rnd() % 4];
			if (rnd() % 2) k.one(t + 5000 + rnd() % 100000, SND_STOP, id);
			if (id % 50 == 0) k.globals(t, ext[rnd() % 4], 16, 16, rnd() % 2 != 0);
		}
		k.write(16);
		TJumpy j;
		CSrmMixerHost h(&f);
		h.Start(&k, &j, 48000);
		const Floats x = render(h, 24000, 2000);
		bool good = true;
		for (float q : x) if (!_finite(q) || fabsf(q) > 1e5f) good = false;
		CHECK(good);
		TView v(3500000, 44100);
		h.Start(&k, &v, 44100);
		render(h, 44100, 3000);
		h.Stop();
		CHECK(f.open == 0);
	}
}

static void perf(TTake& k, TFiles& f)
{
	typedef std::chrono::high_resolution_clock C;
	typedef std::chrono::duration<double, std::milli> Ms;
	TView v(20000000, 48000);
	CSrmMixerHost h(&f);
	for (int i = 0; i < 3; ++i)
	{
		const auto a = C::now();
		h.Start(&k, &v, 48000);
		const auto b = C::now();
		render(h, 48000 * 4, 800);
		const auto c = C::now();
		SMixHostInfo info;
		h.Info(info);
		printf("  seek %.2f ms, one second of sound %.2f ms, %u voices\n", Ms(b - a).count(), Ms(c - b).count() / 4, info.voices);
	}
}

int main(int argc, char** argv)
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
	printf("x87 at 24 bits\n");
#endif
	TFiles f;
	TTake k;
	busy(k, f);
	if (argc > 1 && !strcmp(argv[1], "perf")) { perf(k, f); return 0; }
#define RUN(name, call) { const int before = g_fail; call; printf("%s: %s\n", g_fail == before ? "ok" : "FAIL", name); fflush(stdout); }
	RUN("expected WAV", test_expected_wav());
	uint32_t h = 0;
	RUN("one call and many calls", h = test_split(k, f));
	RUN("seek equals play", test_seek(k, f));
	RUN("seek far into old loops", test_far_seek());
	RUN("pause", test_pause());
	RUN("initial pause baseline", test_initial_pause_baseline());
	RUN("notification over gameplay", test_notification());
	RUN("rules", test_rules());
	RUN("nearest 256", test_nearest());
	RUN("more than 256 voices", test_crowd());
	RUN("more than 32 long sounds", test_many_long());
	RUN("a long sound beside a full cache", test_long_beside_short());
	RUN("long sounds beyond their range", test_long_out_of_range());
	RUN("a long sound comes in for another", test_long_exchange());
	RUN("a full cache and a fading voice", test_evict_fading());
	RUN("cache and windows", test_cache());
	RUN("preview", test_preview(k, f));
	RUN("preview at a movie", test_preview_movie());
	RUN("preview far into a take", test_preview_far());
	RUN("hostile", test_hostile());
	RUN("sound scenes", test_scenes());
	RUN("grenade tinnitus in film and preview", test_tinnitus());
	RUN("present volumes", test_volumes());
	printf("hash %08x\n", h);
	CHECK(h == c_hash);
	if (g_fail) printf("FAILED: %d of %d checks\n", g_fail, g_checks);
	else printf("all ok, %d checks\n", g_checks);
	return g_fail ? 1 : 0;
}
