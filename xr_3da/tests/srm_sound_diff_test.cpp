// Standalone test of xrSound/SrmSoundDiff.cpp: the START / UPDATE thresholds and the other decisions of the
// sound walk (spec D.5, L.1). From Git Bash at the root of the repository:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_sound_diff_test ../../xrSound/SrmSoundDiff.cpp"
//   intermediate/srm_tests_bin/srm_sound_diff_test/srm_sound_diff_test.exe
//
// and a second time with "/arch:SSE /fp:fast /DSRM_TEST_X87_24". Both builds must print "all ok".

#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <string.h>
#include <float.h>
#include <math.h>
#include <vector>
#include "../../xrSound/SrmSoundDiff.h"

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

enum { EV_START, EV_UPDATE, EV_REWIND, EV_STOPPING, EV_STOP };

struct SEvent
{
	int			op;
	uint32_t	id, a;			// START: flags; UPDATE: mask; REWIND: offset; STOP: cut
	float		pos[3], volume, frequency, occlusion;
	uint32_t	offset;
};

struct CEvents : ISndEvents
{
	std::vector<SEvent> ev;
	void push(int op, uint32_t id, uint32_t a)
	{
		SEvent e;
		memset(&e, 0, sizeof(e));
		e.op = op; e.id = id; e.a = a;
		ev.push_back(e);
	}
	void Start(uint32_t id, uint32_t flags, const SSndSeen& s) override
	{
		push(EV_START, id, flags);
		SEvent& e = ev.back();
		memcpy(e.pos, s.pos, sizeof(e.pos));
		e.volume = s.volume; e.frequency = s.frequency; e.occlusion = s.occlusion; e.offset = s.offset_ms;
	}
	void Update(uint32_t id, uint32_t mask, const float pos[3], float volume, float frequency, float occlusion) override
	{
		push(EV_UPDATE, id, mask);
		SEvent& e = ev.back();
		memcpy(e.pos, pos, sizeof(e.pos));
		e.volume = volume; e.frequency = frequency; e.occlusion = occlusion;
	}
	void Rewind(uint32_t id, uint32_t offset_ms) override	{ push(EV_REWIND, id, offset_ms); }
	void Stopping(uint32_t id) override						{ push(EV_STOPPING, id, 0); }
	void Stop(uint32_t id, uint32_t cut) override			{ push(EV_STOP, id, cut); }
	void clear()											{ ev.clear(); }
	bool one(int op) const									{ return ev.size() == 1 && ev[0].op == op; }
};

static SSndSeen running(float x = 0, float y = 0, float z = 0)
{
	SSndSeen s;
	memset(&s, 0, sizeof(s));
	s.phase = SND_RUNNING;
	s.pos[0] = x; s.pos[1] = y; s.pos[2] = z;
	s.volume = 1; s.frequency = 1; s.min_dist = 1; s.max_dist = 50; s.occlusion = 1;
	s.name = "ambient\\wind";
	return s;
}

static const int SINK_A = 1, SINK_B = 2;

static void test_helpers()
{
	printf("helpers\n");
	CHECK(SndOffsetMs(100, 40) == 60);
	CHECK(SndOffsetMs(40, 100) == 0);
	CHECK(SndOffsetMs(5, 0xFFFFFFF0u) == 21);
	CHECK(SndOffsetMs(7, 7) == 0);

	CHECK(SndOcclusionByte(0.f) == 0);
	CHECK(SndOcclusionByte(1.f) == 255);
	CHECK(SndOcclusionByte(.5f) == 128);
	CHECK(SndOcclusionByte(1.f / 255.f) == 1);
	CHECK(SndOcclusionByte(-1.f) == 0);
	CHECK(SndOcclusionByte(2.f) == 255);
	volatile float zero = 0.f;
	CHECK(SndOcclusionByte(zero / zero) == 0);
	CHECK(SndOcclusionByte(1.f / zero) == 255);

	// A looped sound never ends by itself; a deferred stop that faded out is no cut.
	CHECK(SndStopIsCut(SND_F_LOOP, 0, 1000, 0xFFFFFFFFu) == 1);
	CHECK(SndStopIsCut(SND_F_LOOP, 1, 1000, 0xFFFFFFFFu) == 0);
	CHECK(SndStopIsCut(0, 0, 1000, 1000) == 0);
	CHECK(SndStopIsCut(0, 0, 1001, 1000) == 0);
	CHECK(SndStopIsCut(0, 0, 999, 1000) == 1);
	CHECK(SndStopIsCut(0, 1, 999, 1000) == 0);
	CHECK(SndStopIsCut(SND_F_2D, 0, 999, 1000) == 1);
}

static void test_start()
{
	printf("start\n");
	CSndWalk w;
	CEvents out;
	CHECK(w.Begin(&SINK_A, 1, 1000, out));
	CHECK(out.ev.empty());

	// A new emitter state means "not seen".
	SSndVoiceState v;
	CHECK(v.gen == 0 && v.id == 0 && v.rewinds == 0 && v.slot == 0);

	SSndSeen s = running(1, 2, 3);
	s.flags = SND_F_LOOP | SND_F_MUSIC;
	s.offset_ms = 17;
	w.Seen(v, s, out);
	CHECK(out.one(EV_START));
	CHECK(out.ev[0].a == (SND_F_LOOP | SND_F_MUSIC));
	CHECK(out.ev[0].id != 0);
	CHECK(out.ev[0].offset == 17);
	CHECK(out.ev[0].pos[2] == 3.f);
	CHECK(w.LiveCount() == 1);
	const uint32_t id = out.ev[0].id;

	// Nothing changed: nothing is sent.
	out.clear();
	w.Seen(v, s, out);
	CHECK(out.ev.empty());

	// A second emitter gets another id.
	SSndVoiceState v2;
	out.clear();
	w.Seen(v2, running(), out);
	CHECK(out.one(EV_START) && out.ev[0].id != id && out.ev[0].id != 0);
	CHECK(w.LiveCount() == 2);
	w.End(out);

	// Delayed: no START while it waits, then START with the delayed flag.
	CSndWalk w2;
	CEvents o2;
	w2.Begin(&SINK_A, 10, 0, o2);
	SSndVoiceState d;
	SSndSeen ds = running();
	ds.phase = SND_WAITING;
	ds.delayed = 1;
	w2.Seen(d, ds, o2);
	CHECK(o2.ev.empty());
	CHECK(w2.LiveCount() == 0);
	w2.End(o2);
	CHECK(o2.ev.empty());
	w2.Begin(&SINK_A, 11, 50, o2);
	w2.Seen(d, running(), o2);
	CHECK(o2.one(EV_START) && o2.ev[0].a == SND_F_DELAYED);

	// Starting but paused (waiting, not delayed): no START yet, and no delayed flag later.
	SSndVoiceState p;
	SSndSeen ps = running();
	ps.phase = SND_WAITING;
	o2.clear();
	w2.Seen(p, ps, o2);
	CHECK(o2.ev.empty());
	w2.Seen(p, running(), o2);
	CHECK(o2.one(EV_START) && o2.ev[0].a == 0);

	// Rewound before the first sight: the START carries the offset, no REWIND follows.
	SSndVoiceState r;
	r.rewinds = 2;
	SSndSeen rs = running();
	rs.rewinds = 2;
	o2.clear();
	w2.Seen(r, rs, o2);
	CHECK(o2.one(EV_START));
	o2.clear();
	w2.Seen(r, rs, o2);
	CHECK(o2.ev.empty());

	// Already fading at the first sight: START, then STOPPING.
	SSndVoiceState f;
	SSndSeen fs = running();
	fs.stopping = 1;
	o2.clear();
	w2.Seen(f, fs, o2);
	CHECK(o2.ev.size() == 2 && o2.ev[0].op == EV_START && o2.ev[1].op == EV_STOPPING && o2.ev[1].id == o2.ev[0].id);
}

static void test_update()
{
	printf("update thresholds\n");
	CSndWalk w;
	CEvents out;
	SSndVoiceState v;
	uint32_t now = 1000, u = 1;
	w.Begin(&SINK_A, u, now, out);
	SSndSeen s = running(10, 0, 0);
	w.Seen(v, s, out);
	CHECK(out.one(EV_START));
	const uint32_t id = out.ev[0].id;

	// Position: 6 cm but only 40 ms later: not yet.
	out.clear();
	now += 40;
	w.Begin(&SINK_A, ++u, now, out);
	s.pos[0] = 10.06f;
	w.Seen(v, s, out);
	CHECK(out.ev.empty());
	// 50 ms after the START: sent.
	now += 10;
	w.Begin(&SINK_A, ++u, now, out);
	w.Seen(v, s, out);
	CHECK(out.one(EV_UPDATE) && out.ev[0].id == id && out.ev[0].a == SND_UPD_POS && out.ev[0].pos[0] == 10.06f);

	// 4 cm, long after: not sent; another 3 cm (7 from the sent place): sent.
	out.clear();
	now += 500;
	w.Begin(&SINK_A, ++u, now, out);
	s.pos[0] = 10.10f;
	w.Seen(v, s, out);
	CHECK(out.ev.empty());
	now += 500;
	w.Begin(&SINK_A, ++u, now, out);
	s.pos[1] = 0.f; s.pos[0] = 10.13f;
	w.Seen(v, s, out);
	CHECK(out.one(EV_UPDATE) && out.ev[0].a == SND_UPD_POS);

	// 5 cm on a diagonal is below the limit (exactly 5 cm is not "past 5 cm"); 3 axes count.
	out.clear();
	now += 100;
	w.Begin(&SINK_A, ++u, now, out);
	s.pos[1] = 0.028f; s.pos[2] = 0.028f;	// 3.96 cm
	w.Seen(v, s, out);
	CHECK(out.ev.empty());
	s.pos[2] = 0.045f;						// 5.3 cm
	w.Seen(v, s, out);
	CHECK(out.one(EV_UPDATE) && out.ev[0].a == SND_UPD_POS);

	// Volume and frequency by epsilon, against the value sent last (no creeping).
	out.clear();
	now += 1;
	w.Begin(&SINK_A, ++u, now, out);
	s.volume = 1.f - 0.0005f;
	w.Seen(v, s, out);
	CHECK(out.ev.empty());
	s.volume = 1.f - 0.0009f;
	w.Seen(v, s, out);
	CHECK(out.ev.empty());
	s.volume = 1.f - 0.0011f;
	w.Seen(v, s, out);
	CHECK(out.one(EV_UPDATE) && out.ev[0].a == SND_UPD_VOLUME && out.ev[0].volume == s.volume);
	out.clear();
	s.frequency = 1.002f;
	w.Seen(v, s, out);
	CHECK(out.one(EV_UPDATE) && out.ev[0].a == SND_UPD_FREQ);
	out.clear();
	s.frequency = 1.0015f;
	w.Seen(v, s, out);
	CHECK(out.ev.empty());

	// Occlusion when its byte changes.
	out.clear();
	s.occlusion = 1.f - 0.001f;			// still 255
	w.Seen(v, s, out);
	CHECK(out.ev.empty());
	s.occlusion = 0.99f;				// 252
	w.Seen(v, s, out);
	CHECK(out.one(EV_UPDATE) && out.ev[0].a == SND_UPD_OCCL && out.ev[0].occlusion == 0.99f);

	// Several at once; position still waits for its 50 ms, the others do not.
	out.clear();
	now += 10;
	w.Begin(&SINK_A, ++u, now, out);
	s.pos[0] += 1.f; s.volume = .5f; s.frequency = .5f; s.occlusion = .4f;
	w.Seen(v, s, out);
	CHECK(out.one(EV_UPDATE) && out.ev[0].a == (SND_UPD_VOLUME | SND_UPD_FREQ | SND_UPD_OCCL));
	out.clear();
	now += 40;
	w.Begin(&SINK_A, ++u, now, out);
	w.Seen(v, s, out);
	CHECK(out.one(EV_UPDATE) && out.ev[0].a == SND_UPD_POS);

	// Not a number: sent once, then not again (a NaN never equals itself, the walk must not repeat it).
	out.clear();
	volatile float zero = 0.f;
	s.volume = zero / zero;
	w.Seen(v, s, out);
	CHECK(out.one(EV_UPDATE) && out.ev[0].a == SND_UPD_VOLUME);
	out.clear();
	w.Seen(v, s, out);
	CHECK(out.ev.empty());
	s.volume = .5f;
	w.Seen(v, s, out);
	CHECK(out.one(EV_UPDATE) && out.ev[0].a == SND_UPD_VOLUME);

	// The mask function alone.
	SSndVoiceState m;
	m.pos_ms = 0; m.volume = 1; m.frequency = 1; m.occlusion = 255;
	SSndSeen ms = running();
	CHECK(SndUpdateMask(m, 49, ms) == 0);
	ms.pos[0] = 1;
	CHECK(SndUpdateMask(m, 49, ms) == 0);
	CHECK(SndUpdateMask(m, 50, ms) == SND_UPD_POS);
	// The walk time may wrap around.
	m.pos_ms = 0xFFFFFFF0u;
	CHECK(SndUpdateMask(m, 0x22, ms) == SND_UPD_POS);
	CHECK(SndUpdateMask(m, 0x20, ms) == 0);
}

static void test_rewind_stopping_stop()
{
	printf("rewind, stopping, stop\n");
	CSndWalk w;
	CEvents out;
	SSndVoiceState v;
	w.Begin(&SINK_A, 1, 0, out);
	SSndSeen s = running();
	w.Seen(v, s, out);
	const uint32_t id = out.ev[0].id;

	// Deferred stop: one STOPPING.
	out.clear();
	s.stopping = 1;
	w.Seen(v, s, out);
	CHECK(out.one(EV_STOPPING) && out.ev[0].id == id);
	out.clear();
	w.Seen(v, s, out);
	CHECK(out.ev.empty());

	// A rewind (raised by CSoundRender_Emitter::rewind) clears the fade; the next deferred stop is sent again.
	out.clear();
	v.rewinds++;
	s.rewinds = v.rewinds;
	s.stopping = 0;
	s.offset_ms = 3;
	w.Seen(v, s, out);
	CHECK(out.one(EV_REWIND) && out.ev[0].id == id && out.ev[0].a == 3);
	out.clear();
	w.Seen(v, s, out);
	CHECK(out.ev.empty());
	s.stopping = 1;
	w.Seen(v, s, out);
	CHECK(out.one(EV_STOPPING));

	// Two rewinds between two walks give one REWIND; a rewind and a change in one walk: REWIND first.
	out.clear();
	v.rewinds += 2;
	s.rewinds = v.rewinds;
	s.stopping = 0;
	s.volume = .3f;
	w.Seen(v, s, out);
	CHECK(out.ev.size() == 2 && out.ev[0].op == EV_REWIND && out.ev[1].op == EV_UPDATE);

	// Gone: natural end of a non-looped sound.
	out.clear();
	w.Gone(v, 0, 0, out);
	CHECK(out.one(EV_STOP) && out.ev[0].id == id && out.ev[0].a == 0);
	CHECK(w.LiveCount() == 0);
	// Gone twice (cannot happen in the engine) sends nothing.
	out.clear();
	w.Gone(v, 0, 0, out);
	CHECK(out.ev.empty());

	// Gone: a looped one is cut, unless it faded out.
	SSndVoiceState l;
	SSndSeen ls = running();
	ls.flags = SND_F_LOOP;
	w.Seen(l, ls, out);
	out.clear();
	w.Gone(l, 0, 0xFFFFFFFFu, out);
	CHECK(out.one(EV_STOP) && out.ev[0].a == 1);
	SSndVoiceState l2;
	w.Seen(l2, ls, out);
	out.clear();
	w.Gone(l2, 1, 0xFFFFFFFFu, out);
	CHECK(out.one(EV_STOP) && out.ev[0].a == 0);

	// Gone before its START (stopped while delayed): nothing.
	SSndVoiceState d;
	SSndSeen ds = running();
	ds.phase = SND_WAITING;
	ds.delayed = 1;
	out.clear();
	w.Seen(d, ds, out);
	w.Gone(d, 0, 0, out);
	CHECK(out.ev.empty());

	// Cut early: the walk time is before the end time.
	SSndVoiceState c;
	w.Begin(&SINK_A, 2, 500, out);
	w.Seen(c, running(), out);
	out.clear();
	w.Gone(c, 0, 900, out);
	CHECK(out.one(EV_STOP) && out.ev[0].a == 1);
}

static void test_sweep_and_generations()
{
	printf("sweep and generations\n");
	CSndWalk w;
	CEvents out;
	SSndVoiceState a, b;
	CHECK(w.Begin(&SINK_A, 5, 0, out));
	w.Seen(a, running(), out);
	w.Seen(b, running(), out);
	const uint32_t ida = out.ev[0].id, idb = out.ev[1].id;
	w.End(out);
	CHECK(out.ev.size() == 2);

	// Next update: only b is met, a vanished outside the walk (the core cleared its emitters).
	out.clear();
	CHECK(!w.Begin(&SINK_A, 6, 10, out));
	w.Seen(b, running(), out);
	CHECK(out.ev.empty());
	w.End(out);
	CHECK(out.one(EV_STOP) && out.ev[0].id == ida && out.ev[0].a == 1);
	CHECK(w.LiveCount() == 1);
	const uint32_t gen = w.Generation();

	// Another sink: the voices of the old generation are stopped, the emitters start again with new ids.
	out.clear();
	CHECK(w.Begin(&SINK_B, 7, 20, out));
	CHECK(w.Generation() != gen && w.Generation() != 0);
	CHECK(out.one(EV_STOP) && out.ev[0].id == idb && out.ev[0].a == 1);
	CHECK(w.LiveCount() == 0);
	out.clear();
	w.Seen(b, running(), out);
	CHECK(out.one(EV_START) && out.ev[0].id != idb && out.ev[0].id != ida);
	w.End(out);

	// An update without a sink in between (update number jumps): new generation, even with the same sink.
	out.clear();
	CHECK(!w.Begin(&SINK_B, 8, 30, out));
	w.Seen(b, running(), out);
	w.End(out);
	CHECK(out.ev.empty());
	CHECK(w.Begin(&SINK_B, 10, 50, out));
	CHECK(out.one(EV_STOP));
	out.clear();
	w.Seen(b, running(), out);
	CHECK(out.one(EV_START));

	// Globals: always in a new generation, then only on change.
	SSndGlobals g = { 1.f, 1.f, .5f, 1.f, 0 };
	CHECK(w.GlobalsChanged(g));
	CHECK(!w.GlobalsChanged(g));
	g.paused = 1;
	CHECK(w.GlobalsChanged(g));
	CHECK(!w.GlobalsChanged(g));
	g.music = .4f;
	CHECK(w.GlobalsChanged(g));
	w.End(out);
	w.Begin(&SINK_A, 11, 60, out);
	CHECK(w.GlobalsChanged(g));
	CHECK(!w.GlobalsChanged(g));
	w.End(out);

	// The update number may wrap.
	CSndWalk z;
	CHECK(z.Begin(&SINK_A, 0xFFFFFFFFu, 0, out));
	CHECK(!z.Begin(&SINK_A, 0, 1, out));
}

static void test_full_table()
{
	printf("full table\n");
	CSndWalk* w = new CSndWalk;
	CEvents out;
	std::vector<SSndVoiceState> v(SND_LIVE_MAX + 1);
	w->Begin(&SINK_A, 1, 0, out);
	for (uint32_t i = 0; i < SND_LIVE_MAX + 1; ++i) w->Seen(v[i], running(), out);
	CHECK(out.ev.size() == SND_LIVE_MAX);
	CHECK(w->LiveCount() == SND_LIVE_MAX);
	// Ids are unique and never 0.
	bool unique = true;
	for (size_t i = 0; i < out.ev.size(); ++i)
		unique = unique && out.ev[i].id != 0 && (i == 0 || out.ev[i].id != out.ev[i - 1].id);
	CHECK(unique);
	CHECK(v[SND_LIVE_MAX].gen == 0);

	// One goes, the waiting one starts in the next walk.
	out.clear();
	w->Gone(v[3], 0, 0, out);
	CHECK(out.one(EV_STOP));
	out.clear();
	w->Seen(v[SND_LIVE_MAX], running(), out);
	CHECK(out.one(EV_START));
	CHECK(w->LiveCount() == SND_LIVE_MAX);

	// The sweep frees all slots that were not met; afterwards the table is usable again.
	out.clear();
	w->End(out);
	CHECK(out.ev.empty());
	w->Begin(&SINK_A, 2, 10, out);
	w->Seen(v[0], running(), out);
	w->End(out);
	CHECK(out.ev.size() == SND_LIVE_MAX - 1);
	CHECK(w->LiveCount() == 1);
	out.clear();
	for (uint32_t i = 0; i < 100; ++i)
	{
		SSndVoiceState n;
		w->Seen(n, running(), out);
	}
	CHECK(out.ev.size() == 100 && w->LiveCount() == 101);
	delete w;
}

// A long random life of emitters: every START has exactly one STOP, ids are never reused, nothing is sent for an
// emitter that was not started, and updates respect the 20 Hz rule.
static uint32_t g_rng = 0x2545F491u;
static uint32_t rnd()
{
	g_rng ^= g_rng << 13;
	g_rng ^= g_rng >> 17;
	g_rng ^= g_rng << 5;
	return g_rng;
}

static void test_random_life()
{
	printf("random life\n");
	struct SEm { SSndVoiceState v; SSndSeen s; bool alive; uint32_t tts; };
	std::vector<SEm> em(300);
	for (size_t i = 0; i < em.size(); ++i) em[i].alive = false;
	CSndWalk* w = new CSndWalk;
	CEvents out;
	std::vector<int> state(1 << 20, 0);			// per id: 0 unknown, 1 live, 2 stopped
	std::vector<uint32_t> last_pos(1 << 20, 0);
	uint32_t now = 0, u = 0;
	bool ok = true;
	const int SINKS[2] = { SINK_A, SINK_B };
	int sink = 0;
	for (int step = 0; step < 20000; ++step)
	{
		now += 1 + rnd() % 30;
		++u;
		if (rnd() % 2000 == 0) sink ^= 1;
		if (rnd() % 3000 == 0) ++u;				// an update without a sink
		out.clear();
		w->Begin(&SINKS[sink], u, now, out);
		for (size_t i = 0; i < em.size(); ++i)
		{
			SEm& e = em[i];
			if (!e.alive)
			{
				if (rnd() % 50) continue;
				e.v = SSndVoiceState();
				e.s = running((float)(rnd() % 100), 0, 0);
				e.s.flags = rnd() % 2 ? SND_F_LOOP : 0;
				e.s.phase = rnd() % 4 ? SND_RUNNING : SND_WAITING;
				e.s.delayed = e.s.phase == SND_WAITING;
				e.tts = now + rnd() % 3000;
				e.alive = true;
			}
			if (rnd() % 100 == 0)				// cleared elsewhere: never passes Gone
			{
				e.alive = false;
				continue;
			}
			if (rnd() % 60 == 0)
			{
				w->Gone(e.v, e.s.stopping, e.tts, out);
				e.alive = false;
				continue;
			}
			if (e.s.phase == SND_WAITING && rnd() % 10 == 0) e.s.phase = SND_RUNNING;
			if (rnd() % 3 == 0) e.s.pos[0] += (float)(rnd() % 100) / 1000.f;
			if (rnd() % 7 == 0) e.s.volume = (float)(rnd() % 1000) / 1000.f;
			if (rnd() % 40 == 0) e.s.stopping = 1;
			if (rnd() % 80 == 0) { e.v.rewinds++; e.s.stopping = 0; }
			e.s.rewinds = e.v.rewinds;
			w->Seen(e.v, e.s, out);
		}
		w->End(out);
		for (size_t k = 0; k < out.ev.size(); ++k)
		{
			const SEvent& ev = out.ev[k];
			if (ev.id >= state.size()) { ok = false; break; }
			if (ev.op == EV_START)
			{
				ok = ok && state[ev.id] == 0;
				state[ev.id] = 1;
				last_pos[ev.id] = now;
			}
			else
			{
				ok = ok && state[ev.id] == 1;
				if (ev.op == EV_STOP) state[ev.id] = 2;
				if (ev.op == EV_UPDATE && (ev.a & SND_UPD_POS))
				{
					ok = ok && now - last_pos[ev.id] >= SND_POS_MIN_MS;
					last_pos[ev.id] = now;
				}
			}
		}
		if (!ok)
		{
			printf("  step %d\n", step);
			break;
		}
	}
	CHECK(ok);
	// After a last walk with a new sink every started voice is stopped.
	out.clear();
	w->Begin(&SINKS[sink ^ 1], u + 1, now, out);
	w->End(out);
	for (size_t k = 0; k < out.ev.size(); ++k)
		if (out.ev[k].op == EV_STOP && out.ev[k].id < state.size()) state[out.ev[k].id] = 2;
	size_t live = 0, total = 0;
	for (size_t i = 0; i < state.size(); ++i)
	{
		live += state[i] == 1;
		total += state[i] != 0;
	}
	CHECK(live == 0);
	CHECK(total > 1000);
	printf("  %u voices\n", (unsigned)total);
	delete w;
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
	printf("x87 at 24 bits\n");
#endif
	test_helpers();
	test_start();
	test_update();
	test_rewind_stopping_stop();
	test_sweep_and_generations();
	test_full_table();
	test_random_life();
	if (g_fail)
	{
		printf("FAILED: %d of %d checks\n", g_fail, g_checks);
		return 1;
	}
	printf("all ok, %d checks\n", g_checks);
	return 0;
}
