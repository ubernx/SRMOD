// Standalone test of srm_demo/dev/SrmOverlayTrack.h (not part of any vcxproj; the design,
// 6.7): made takes whose timer state is known frame by frame. Both variants,
// from Git Bash at the root of the repository:
//
//   D=../srm_demo/format
//   F="../srm_demo/dev/SrmOverlayTrack.cpp ../srm_demo/overlay/SrmPanelText.cpp $D/SrmCodec.cpp $D/SrmRecords.cpp $D/SrmRecordsWorld.cpp $D/SrmIndex.cpp ../srm_demo/crypto/SrmSha256.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_overlay_track_test /O2 $F"
//   SRM_TEST_OUT=srm_overlay_track_test_x87 cmd //c "xr_3da\\tests\\build_srm_test.bat srm_overlay_track_test /O2 /arch:SSE /DSRM_TEST_X87_24 $F"
#define _CRT_SECURE_NO_WARNINGS
#include <float.h>
#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "srm_overlay_fake.h"
#include "srm_demo/dev/SrmOverlayTrack.h"
#include "srm_demo/dev/SrmReaderCore.h"
#include "srm_demo/format/SrmContainer.h"
#include "srm_demo/format/SrmIndex.h"
#include "srm_demo/overlay/SrmPanelText.h"
#include "srm_demo/overlay/SrmSpeedModel.h"

typedef std::vector<uint8_t> Bytes;

const uint64_t kFreq = 10000000;		// ticks per second
const uint64_t kQpc0 = 5000000000ull;
static uint64_t Tk(uint64_t us) { return us * 10; }

static std::string num(uint64_t v) { return std::to_string(v); }

// ---------------------------------------------------------------------------------------------
// A take: records in time order, cut into groups of one second when it is finished
// ---------------------------------------------------------------------------------------------

struct TRec { uint64_t t; uint8_t block, type; Bytes body; SFrameRec f; SActorRec a; };

struct TSource : IIntervalSource, IOverlayNames
{
	struct TBlock { SIvBlock h; Bytes raw; bool bad; };
	struct TGroup { SIvGroup g; std::vector<TBlock> blocks; };
	std::vector<TGroup> groups;
	std::vector<std::pair<uint32_t, std::string> > dict;		// by id - 1
	uint64_t cut;

	TSource() : cut(UINT64_MAX) {}
	uint32_t Dict(uint32_t kind, const std::string& s)
	{
		for (size_t i = 0; i < dict.size(); ++i)
			if (dict[i].first == kind && dict[i].second == s)
				return uint32_t(i) + 1;
		dict.push_back(std::make_pair(kind, s));
		return uint32_t(dict.size());
	}
	const char* DictString(uint32_t id, uint32_t* kind) const override
	{
		if (!id || id > dict.size()) { if (kind) *kind = 0; return NULL; }
		if (kind) *kind = dict[id - 1].first;
		return dict[id - 1].second.c_str();
	}
	uint32_t Groups() override { return uint32_t(groups.size()); }
	bool Group(uint32_t g, SIvGroup& out) override
	{
		if (g >= groups.size()) return false;
		out = groups[g].g;
		return true;
	}
	bool BlockHead(uint32_t g, uint32_t i, SIvBlock& head) override
	{
		if (g >= groups.size() || i >= groups[g].blocks.size() || groups[g].blocks[i].bad) return false;
		head = groups[g].blocks[i].h;
		return true;
	}
	bool BlockPayload(uint32_t g, uint32_t i, const uint8_t*& p, uint32_t& n) override
	{
		if (g >= groups.size() || i >= groups[g].blocks.size()) return false;
		m_out = groups[g].blocks[i].raw;
		p = m_out.data();
		n = uint32_t(m_out.size());
		return true;
	}
	uint64_t CutUs() override { return cut; }
	int64_t FrameGlobalMs(uint64_t) override { return 0; }
	uint32_t DictKind(uint32_t id) override { uint32_t k = 0; DictString(id, &k); return k; }

private:
	Bytes m_out;		// one buffer, as the reader core has
};

template <class T> static Bytes Enc(const T& v)
{
	Bytes b(8192);
	b.resize(Encode(v, b.data(), b.size()));
	return b;
}

struct TTake
{
	std::vector<TRec> recs;
	TSource src;
	SOverlayHead head;
	TTake()
	{
		memset(&head, 0, sizeof(head));
		head.qpc0 = kQpc0;
		head.frequency = kFreq;
		head.width = 1280;
		head.height = 720;
	}
	void Raw(uint64_t t, uint8_t block, uint8_t type, const Bytes& body)
	{
		TRec r = TRec();
		r.t = t; r.block = block; r.type = type; r.body = body;
		recs.push_back(r);
	}
	template <class T> void Evt(uint64_t t, uint8_t type, const T& v) { Raw(t, BT_EVT, type, Enc(v)); }
	void Frame(uint64_t t, uint32_t flags, float dt, uint32_t time_global, uint32_t time_delta, uint32_t frame)
	{
		TRec r = TRec();
		r.t = t; r.block = BT_FRAME; r.type = FRAME_F;
		r.f.qpc = kQpc0 + Tk(t);
		r.f.flags = flags;
		memcpy(&r.f.ftime_delta, &dt, 4);
		r.f.time_global = time_global;
		r.f.time_delta = time_delta;
		r.f.frame = frame;
		recs.push_back(r);
	}
	void LoadStep(uint64_t t) { SFrameLoadStep s = { 1 }; Raw(t, BT_FRAME, FRAME_LOADSTEP, Enc(s)); }
	void Actor(uint64_t t, const float pos[3], const float vel[3], float yaw, float pitch, uint32_t state, uint32_t flags)
	{
		TRec r = TRec();
		r.t = t; r.block = BT_ACTOR; r.type = ACTOR_A;
		for (int i = 0; i < 3; ++i) { memcpy(&r.a.word[AW_POSITION + i], &pos[i], 4); memcpy(&r.a.word[AW_VELOCITY + i], &vel[i], 4); }
		memcpy(&r.a.word[AW_YAW], &yaw, 4);
		memcpy(&r.a.word[AW_PITCH], &pitch, 4);
		r.a.word[AW_REAL_STATE] = state;
		r.a.word[AW_FLAGS] = flags;
		recs.push_back(r);
	}
	STimerFacts Facts(uint8_t state, uint64_t rta, uint64_t igt, uint64_t zero_us, int split_index, uint32_t splits = 4)
	{
		STimerFacts tf = STimerFacts();
		tf.state = state;
		tf.start_reason = 2;
		tf.rta_ticks = rta;
		tf.igt_ticks = igt;
		tf.zero_qpc = kQpc0 + Tk(zero_us);
		tf.split_index = split_index;
		tf.split_count = splits;
		return tf;
	}
	void Timer(uint64_t t, uint8_t kind, const STimerFacts& tf)
	{
		SEvtTimer e = SEvtTimer();
		e.kind = kind;
		e.tf = tf;
		Evt(t, EVT_TIMER, e);
	}
	void State(uint64_t t, const STimerFacts& tf, const char* level = "l01_escape")
	{
		SEvtState s = SEvtState();
		s.tf = tf;
		s.level = src.Dict(DK_LEVEL, level);
		Evt(t, EVT_STATE, s);
	}
	void Cvar(uint64_t t, const char* name, const char* value)
	{
		SEvtCvar v = { src.Dict(DK_COMMAND, name), src.Dict(DK_TEXT, value) };
		Evt(t, EVT_CVAR, v);
	}
	void List(uint64_t t, const S2DList& list, C2DListState& state)
	{
		Bytes out(65536);
		size_t written = 0;
		uint32_t records = 0;
		check(state.Diff(list, true, out.data(), out.size(), written, records), "a list was encoded");
		CRecordReader rr;
		rr.Begin(out.data(), written, t);
		uint64_t at;
		uint8_t type;
		const uint8_t* body;
		size_t n;
		while (rr.Next(at, type, body, n))
			Raw(t, BT_UI2D, type, Bytes(body, body + n));
	}

	// Groups of one second, one block per stream, each with its own base.
	void Finish(uint64_t group_us = 1000000)
	{
		std::stable_sort(recs.begin(), recs.end(), [](const TRec& a, const TRec& b) { return a.t < b.t; });
		src.groups.clear();
		size_t i = 0;
		while (i < recs.size()) {
			const uint64_t g = recs[i].t / group_us;
			size_t end = i;
			while (end < recs.size() && recs[end].t / group_us == g)
				++end;
			TSource::TGroup grp = TSource::TGroup();
			grp.g.t_us = recs[i].t;
			grp.g.flags = IGF_KEY;
			const uint8_t order[] = { BT_EVT, BT_FRAME, BT_ACTOR, BT_UI2D };
			for (uint8_t block : order) {
				Bytes out(4u << 20);
				CRecordWriter w;
				SActorRec base = SActorRec();
				SFrameAnchor anchor = SFrameAnchor();
				bool begun = false, anchored = false;
				TSource::TBlock b = TSource::TBlock();
				for (size_t k = i; k < end; ++k) {
					const TRec& r = recs[k];
					if (r.block != block)
						continue;
					if (!begun) {
						w.Begin(out.data(), out.size(), r.t);
						b.h.type = block;
						b.h.version = 1;
						b.h.t_us = r.t;
						begun = true;
					}
					if (block == BT_FRAME && !anchored) {
						anchor.qpc = r.f.qpc;
						const Bytes a = Enc(anchor);
						check(w.Put(r.t, FRAME_ANCHOR, a.data(), a.size()), "anchor");
						anchored = true;
					}
					if (block == BT_FRAME && r.type == FRAME_F) {
						uint8_t tmp[128];
						const size_t n = Encode(r.f, anchor, tmp, sizeof(tmp));
						check(n && w.Put(r.t, FRAME_F, tmp, n), "frame");
						Advance(anchor, r.f);
					} else if (block == BT_ACTOR && r.type == ACTOR_A) {
						uint8_t tmp[128];
						const size_t n = Encode(r.a, base, tmp, sizeof(tmp));
						check(n && w.Put(r.t, ACTOR_A, tmp, n), "actor");
						base = r.a;
					} else {
						check(w.Put(r.t, r.type, r.body.data(), r.body.size()), "record");
					}
				}
				if (!begun)
					continue;
				out.resize(w.Size());
				b.raw = out;
				grp.blocks.push_back(b);
			}
			grp.g.blocks = uint32_t(grp.blocks.size());
			src.groups.push_back(grp);
			i = end;
		}
	}
};

static std::unique_ptr<COverlayTrack> Build(TTake& take)
{
	std::unique_ptr<COverlayTrack> t(new COverlayTrack);
	const uint32_t r = t->Build(take.head, take.src, take.src, NULL);
	check(r == RO_OK, "build " + num(r));
	check(t->Memory() <= kOverlayMemory, "memory " + num(t->Memory()));
	return t;
}

static bool Same(const SOverlayState& a, const SOverlayState& b)
{
	SOverlayState x = a, y = b;
	x.level_name = y.level_name = NULL;
	return !memcmp(&x, &y, sizeof(x)) && (a.level_name == b.level_name || (a.level_name && b.level_name && !strcmp(a.level_name, b.level_name)));
}

// ---------------------------------------------------------------------------------------------
// The run: every timer event, with the gate of the IGT and its truth frame by frame
// ---------------------------------------------------------------------------------------------

struct TRun
{
	TTake take;
	enum { N = 2200 };
	uint64_t t[N];			// time of frame k
	uint64_t igt[N];		// truth after frame k, ticks
	uint64_t zero[N];		// zero of the run at frame k, us; 0: no run

	TRun()
	{
		uint64_t at = 0;
		for (int k = 0; k < N; ++k) {
			t[k] = at;
			at += k >= 1000 && k < 1100 ? 15000 : 10000;		// lockstep on a slow PC: 15 ms of wall time each
		}
		uint64_t v = 0, z = 0;
		uint32_t tg = 1000;
		bool running = false;
		int done = 0;
		const uint64_t kNow = 100;		// the timer frame runs 100 us behind the F record
		const uint32_t show = take.src.Dict(DK_TEXT, "CChangeLevelWnd_show"), hide = take.src.Dict(DK_TEXT, "CChangeLevelWnd_hide");
		const uint32_t level = take.src.Dict(DK_LEVEL, "l01_escape");

		for (int k = 0; k < N; ++k) {
			const bool ready = k >= 100;
			const bool driven = k >= 1000 && k < 1100;
			const bool paused = k >= 700 && k < 750;
			float dt = paused ? 0.f : 0.01f;
			uint32_t time_delta = paused ? 0 : 10;
			if (k == 960) dt = 0.08f;					// inside the frame times of a load
			if (k == 970) time_delta = 150;				// a stutter
			if (!paused) tg += 10;
			if (k == 10 || k == 20) take.LoadStep(t[k] - 100);
			if (k == 950) take.LoadStep(t[k] - 100);
			if (k == 500) { SEvtLoadTitle lt = { 0 }; take.Evt(t[k] - 100, EVT_LOADTITLE, lt); }
			take.Frame(t[k], (ready ? FRF_LEVEL_READY : 0) | (paused ? FRF_PAUSED : 0) | (driven ? FRF_DRIVEN_BRANCH : 0), dt, tg,
				time_delta, uint32_t(k + 5));

			// The state before this frame's credit, as the events tell it: own time t[k - 1] + 100 us.
			const auto facts = [&](uint8_t state, int split_index) {
				const uint64_t own = t[k - 1] + kNow;
				STimerFacts tf = take.Facts(state, z ? Tk(own - z) : 0, v, z, split_index);
				tf.stutter_ms = 100;
				return tf;
			};
			const uint64_t er = t[k] + 300;
			if (k == 100) {
				SEvtLevel l = { level };
				take.Evt(t[k] + 150, EVT_LEVEL, l);
				z = t[50] + kNow;
				v = 0;
				running = true;
				STimerFacts tf = take.Facts(TFS_RUNNING, 0, 0, z, -1);
				tf.stutter_ms = 100;
				take.Timer(er, TIMER_START, tf);
			}
			if (k == 300) take.Timer(er, TIMER_SPLIT, facts(TFS_RUNNING, 0)), done = 1, split_v[0] = v;
			if (k == 400) take.Timer(er, TIMER_SKIP, facts(TFS_RUNNING, 1)), done = 2, split_v[1] = v;
			if (k == 550) take.Timer(er, TIMER_UNDO, facts(TFS_RUNNING, 0)), done = 1;
			if (k == 600) take.Timer(er, TIMER_SPLIT, facts(TFS_RUNNING, 1)), done = 2, split_v[2] = v;
			if (k == 650) take.State(er, facts(TFS_RUNNING, 1));
			if (k == 800) { SEvtPause p = { true, false, false, show }; take.Evt(er, EVT_PAUSE, p); }
			if (k == 900) { SEvtPause p = { false, false, false, hide }; take.Evt(er, EVT_PAUSE, p); }
			if (k == 1200) {
				STimerFacts tf = facts(TFS_RUNNING, 1);
				tf.igt_ticks = v - 2 * kFreq;
				v = tf.igt_ticks;
				take.Timer(er, TIMER_IGT_SETBACK, tf);
			}
			if (k == 1300) {
				take.Timer(er, TIMER_RESET, facts(TFS_RUNNING, 1));		// the facts from before
				old_run = facts(TFS_RUNNING, 1);
				running = false;
				z = 0;
				v = 0;
				done = 0;
			}
			if (k == 1350) take.State(er, old_run);						// the mirror still holds the old run
			if (k == 1380) take.State(er, take.Facts(TFS_ARMED, 0, 0, 0, -1));
			if (k == 1400) {
				z = t[k] + kNow;
				v = 0;
				running = true;
				STimerFacts tf = take.Facts(TFS_RUNNING, 0, 0, z, -1);
				tf.start_reason = 1;
				take.Timer(er, TIMER_START, tf);
			}
			if (k == 1500) take.State(er, facts(TFS_RUNNING, -1));
			if (k == 1700) {
				take.Timer(er, TIMER_CONFIG_RELOAD, facts(TFS_RUNNING, -1));
				running = false;
				z = 0;
				v = 0;
			}
			if (k == 1800) {
				z = t[k] + kNow;
				v = 0;
				running = true;
				STimerFacts tf = take.Facts(TFS_RUNNING, 0, 0, z, -1);
				tf.start_reason = 1;
				take.Timer(er, TIMER_START, tf);
			}
			if (k == 2000) {
				split_v[3] = v;
				take.Timer(er, TIMER_SPLIT, facts(TFS_RUNNING, 0));
				take.Timer(er + 50, TIMER_FINISH, facts(TFS_FINISHED, 0));
				finish_rta = Tk(t[k - 1] + kNow - z);
				finish_igt = v;
				running = false;
				done = 1;
			}
			if (k == 2100) {
				STimerFacts tf = take.Facts(TFS_FINISHED, finish_rta, finish_igt, z, 0);
				take.State(er, tf);
			}

			// The credit of this frame.
			const bool manual_start = (k == 1400 || k == 1800);
			const bool closed = k == 950 || (k >= 500 && k <= 501) || (k > 800 && k <= 900) || k == 960 || k == 970 ||
				k == 1200 || manual_start || k == 0;
			if (running && !closed) {
				const uint64_t prev_driven = k - 1 >= 1000 && k - 1 < 1100;
				v += prev_driven ? Tk(10000) : Tk(t[k] - t[k - 1]);
				if (k == 1401 || k == 1801)		// behind a manual start: from its zero, not from the F in front of it
					v -= Tk(kNow);
			}
			igt[k] = v;
			zero[k] = z;
			done_at[k] = done;
		}
		take.head.has_timer = true;
		take.head.timer = take.Facts(TFS_ARMED, 0, 0, 0, -1);
		take.Finish();
	}
	uint64_t split_v[4] = {};
	int done_at[N];
	STimerFacts old_run;
	uint64_t finish_rta = 0, finish_igt = 0;
};

static void test_run()
{
	std::unique_ptr<TRun> run(new TRun);
	TRun& r = *run;
	std::unique_ptr<COverlayTrack> track = Build(r.take);
	std::vector<SOverlayState> forward;
	std::vector<uint64_t> times;

	SOverlayState s;
	int bad = 0;
	for (int k = 0; k < TRun::N; ++k) {
		const uint64_t at = r.t[k] + 500;
		check(track->At(at, s), "at");
		times.push_back(at);
		forward.push_back(s);
		const std::string w = "frame " + num(k);
		if (k >= 100 && k < 1300) {
			check(s.timer_state == TFS_RUNNING && s.counting, w + ": running");
			check(s.rta_ticks == Tk(at - r.zero[k]), w + ": RTA " + num(s.rta_ticks) + " " + num(Tk(at - r.zero[k])));
		}
		if ((k >= 100 && k < 1300) || (k >= 1400 && k < 1700) || (k >= 1800 && k < 2000)) {
			if (s.igt_ticks != r.igt[k] && ++bad <= 5)
				check(false, w + ": IGT " + num(s.igt_ticks) + " truth " + num(r.igt[k]));
			check(s.done == uint32_t(r.done_at[k]), w + ": splits " + num(s.done));
		}
		if ((k >= 1300 && k < 1400) || (k >= 1700 && k < 1800)) {
			check(s.timer_state & TFS_ARMED, w + ": armed behind a reset");
			check(!s.rta_ticks && !s.igt_ticks && !s.done && !s.counting && !s.show_total, w + ": all 0 behind a reset");
		}
		if (k >= 2000) {
			check(s.timer_state == TFS_FINISHED && !s.counting && s.show_total, w + ": finished");
			check(s.rta_ticks == r.finish_rta && s.igt_ticks == r.finish_igt && s.finished_ticks == r.finish_igt, w + ": final");
		}
	}
	check(!bad, "IGT of all frames");

	track->At(r.t[350] + 500, s);
	check(s.done == 1 && s.split[0].state == SPS_DONE && s.split[0].known && s.split[0].run_ticks == r.split_v[0], "a split");
	check(s.map_ticks == s.igt_ticks - r.split_v[0], "Map behind a split");
	track->At(r.t[450] + 500, s);
	check(s.done == 2 && s.split[1].state == SPS_SKIPPED && s.split[1].run_ticks == r.split_v[1], "a skip");
	track->At(r.t[560] + 500, s);
	check(s.done == 1, "undo");
	track->At(r.t[610] + 500, s);
	check(s.done == 2 && s.split[1].state == SPS_DONE && s.split[1].run_ticks == r.split_v[2], "split after undo");

	// The first load of an automatic start (D2): counting from the zero on, before the START record.
	track->At(r.t[30], s);
	check((s.timer_state & TFS_ARMED) && !s.counting && !s.rta_ticks, "armed in front of the zero");
	track->At(r.t[80], s);
	check((s.timer_state & TFS_ARMED) && s.counting && s.rta_ticks == Tk(r.t[80] - (r.t[50] + 100)) && !s.igt_ticks && !s.done,
		"counting in the first load");
	check(!s.actor && s.level_name == NULL, "no actor");

	uint64_t ev = 0, taken = 0;
	check(track->RunEndEvent(0, ev, taken) && ev == r.t[1300] + 300 && taken == r.t[1299] + 100, "a reset's RTA " + num(taken));
	check(track->RunEndEvent(1, ev, taken) && ev == r.t[2000] + 350 && taken == r.t[1999] + 100, "the finish");
	check(!track->RunEndEvent(2, ev, taken), "no third");

	// Any order of times gives what a run from the start gave.
	std::mt19937 rng(7);
	int wrong = 0;
	for (int i = 0; i < 1500; ++i) {
		const size_t k = i % 3 == 1 && i ? rng() % times.size() : (rng() % (times.size() - 3)) + (i % 3);
		track->At(times[k], s);
		if (!Same(s, forward[k]))
			++wrong;
	}
	check(!wrong, "random access " + num(wrong));
}

// ---------------------------------------------------------------------------------------------
// Starting inside a run, a zero of an older build, lost records, the clamp
// ---------------------------------------------------------------------------------------------

static void test_inside_a_run()
{
	TTake take;
	take.head.has_timer = true;
	take.head.timer = take.Facts(TFS_RUNNING, 200 * kFreq, 100 * kFreq, 0, 2);
	take.head.timer.zero_qpc = kQpc0 - 200 * kFreq;		// the run began 200 s before the take
	take.head.timer.map_ticks = 7 * kFreq;
	for (int k = 0; k < 500; ++k)
		take.Frame(uint64_t(k) * 10000, FRF_LEVEL_READY, 0.01f, 10 * k, 10, k);
	take.Finish();
	std::unique_ptr<COverlayTrack> track = Build(take);
	SOverlayState s;
	track->At(5, s);
	check(s.done == 3 && s.split[0].state == SPS_UNKNOWN && !s.split[0].known && !s.split[1].known && s.split[2].known &&
		s.split[2].run_ticks == 93 * kFreq, "HEAD with split_index 2, igt 100 s, map 7 s");
	check(s.map_ticks == 7 * kFreq && s.igt_ticks == 100 * kFreq, "Map");
	check(s.rta_ticks == 200 * kFreq + 50, "RTA behind the take's start " + num(s.rta_ticks));
	track->At(1000500, s);
	check(s.igt_ticks == 101 * kFreq && s.map_ticks == 8 * kFreq, "IGT runs from HEAD " + num(s.igt_ticks));
}

static void test_old_zero()
{
	TTake take;
	// The zero of an older build lies 5.5 s behind the zero of RTA.
	const uint64_t real_zero_us = 1000000, told_us = 6500000;
	for (int k = 0; k < 2000; ++k) {
		const uint64_t t = uint64_t(k) * 10000;
		take.Frame(t, FRF_LEVEL_READY, 0.01f, 10 * k, 10, k);
		if (k >= 800 && k % 200 == 0) {
			const uint64_t own = t - 10000 + 100;
			take.Timer(t + 300, k == 800 ? TIMER_SPLIT : TIMER_SPLIT, take.Facts(TFS_RUNNING, Tk(own - real_zero_us), Tk(own - real_zero_us), told_us, 0));
		}
	}
	take.Finish();
	std::unique_ptr<COverlayTrack> track = Build(take);
	SOverlayState s;
	track->At(15000000, s);
	check(s.rta_ticks >= Tk(13980000) && s.rta_ticks <= Tk(14000000), "the zero of an old take " + num(s.rta_ticks));
}

static void test_lost()
{
	TTake take;
	const uint64_t zero = 100;
	for (int k = 0; k < 1000; ++k) {
		const uint64_t t = uint64_t(k) * 10000;
		take.Frame(t, FRF_LEVEL_READY, 0.01f, 10 * k, 10, k);
		if (k == 1)
			take.Timer(t + 300, TIMER_START, take.Facts(TFS_RUNNING, 0, 0, zero, -1));
		if (k == 100)
			take.Timer(t + 300, TIMER_SPLIT, take.Facts(TFS_RUNNING, Tk(t - 10000), Tk(t - 10000), zero, 0));
		if (k == 300) {
			SEvtGap g = { 3 };
			take.Evt(t, EVT_GAP, g);
		}
		if (k == 400) {
			STimerFacts tf = take.Facts(TFS_RUNNING, Tk(t - 10000), Tk(t - 10000), zero, 2);
			tf.map_ticks = Tk(500000);
			take.State(t + 300, tf);
		}
	}
	take.Finish();
	std::unique_ptr<COverlayTrack> track = Build(take);
	SOverlayState s;
	track->At(3900000, s);
	check(s.done == 1, "before the STATE");
	track->At(4500000, s);
	check(s.done == 3 && s.split[0].known && s.split[1].state == SPS_UNKNOWN && !s.split[1].known && s.split[2].known,
		"after a gap the STATE's splits are taken " + num(s.done));

	// A damaged block is as a gap.
	take.src.groups[3].blocks[1].bad = true;
	track = Build(take);
	track->At(4500000, s);
	check(s.done == 3, "after a damaged block");
}

static void test_clamp()
{
	TTake take;
	const uint64_t zero = 100;
	for (int k = 0; k < 600; ++k) {
		const uint64_t t = uint64_t(k) * 10000;
		take.Frame(t, FRF_LEVEL_READY, 0.01f, 10 * k, 10, k);
		if (k == 1)
			take.Timer(t + 300, TIMER_START, take.Facts(TFS_RUNNING, 0, 0, zero, -1));
		// What the records cannot tell: from frame 100 to 200 nothing counted.
		if (k == 201)
			take.State(t + 300, take.Facts(TFS_RUNNING, Tk(t - 10000), Tk(1000000 - 100), zero, -1));
		if (k == 400)		// a hand reload: IGT is set back
			take.Timer(t + 300, TIMER_IGT_SETBACK, take.Facts(TFS_RUNNING, Tk(t - 10000), Tk(200000), zero, -1));
	}
	take.Finish();
	std::unique_ptr<COverlayTrack> track = Build(take);
	SOverlayState s;
	uint64_t last = 0;
	bool rising = true, held = true;
	for (int k = 1; k < 399; ++k) {
		track->At(uint64_t(k) * 10000 + 500, s);
		rising = rising && s.igt_ticks >= last;
		held = held && (k > 200 || s.igt_ticks <= Tk(1000000 - 100) + Tk(10000));
		last = s.igt_ticks;
	}
	check(rising && held, "held at the next clock point");
	track->At(3900000, s);
	check(s.igt_ticks > Tk(2500000), "a setback does not hold the sum in front of it " + num(s.igt_ticks));
	track->At(4000500, s);
	check(s.igt_ticks == Tk(200000), "the setback from its record on");
}

// ---------------------------------------------------------------------------------------------
// Speed, position, level
// ---------------------------------------------------------------------------------------------

// 'half': in the second half only every other frame has an actor record, as with the recorder's 144 per second.
static void test_speed(bool half)
{
	TTake take;
	const uint32_t level = take.src.Dict(DK_LEVEL, "l02_garbage");
	struct SSample { float pos[3], vel[3]; bool air, gone, written; };
	std::vector<SSample> a(3000);
	for (int k = 0; k < 3000; ++k) {
		const uint64_t t = uint64_t(k) * 5000;
		const float dt = 0.005f;
		if (k == 1500) {
			SEvtLevel l = { level };
			take.Evt(t - 100, EVT_LEVEL, l);
		}
		take.Frame(t, FRF_LEVEL_READY, dt, 5 * k, 5, k);
		const float pos[3] = { 0.01f * k, 1.f, -0.02f * k };
		const float vel[3] = { 3.f + 0.001f * (k % 300), 0.5f, 4.f };
		const bool air = (k % 400) >= 300;
		const bool gone = k >= 2500 && k < 2510;
		const bool written = !half || k < 1600 || !(k & 1) || k == 2999;
		if (written)
			take.Actor(t + 200, pos, vel, 7.0f, 0.5f, air ? (1u << 7) : 0, gone ? 0 : ACF_PRESENT);
		SSample& s = a[k];
		memcpy(s.pos, pos, sizeof(pos));
		memcpy(s.vel, vel, sizeof(vel));
		s.air = air;
		s.gone = gone;
		s.written = written;
	}
	// The truth, as the live speedometer makes it: the update of frame k is drawn behind the physics of the frame, which
	// is the state that the first record behind F(k+1) holds.
	SSpeedModel model;
	std::vector<std::pair<uint64_t, SSpeedModel> > truth;
	std::vector<int> waiting;
	const auto Step = [&](SSpeedModel& m, const SSample& s) {
		volatile float xx = s.vel[0] * s.vel[0], zz = s.vel[2] * s.vel[2], sum = xx + zz, root = sqrtf(sum);
		m.Step(double(root), s.vel[1], 0.005f, s.pos, s.air);
	};
	for (int k = 0; k < 3000; ++k) {
		if (k == 1500) {
			model.Reset();
			waiting.clear();
		}
		if (a[k].written) {
			if (a[k].gone) {
				model.Reset();
				waiting.clear();
			} else {
				for (size_t i = 0; i < waiting.size(); ++i)
					Step(model, a[k]);
				waiting.clear();
			}
		}
		if (!(a[k].written && a[k].gone))
			waiting.push_back(k);
		int next = k + 1;
		while (next < 3000 && !a[next].written)
			++next;
		int last = k;
		while (!a[last].written)
			--last;
		SSpeedModel shown = model;
		// Behind a level change the record ahead is of another world: the last one then.
		const SSample& s = a[next < 3000 && !(k < 1500 && next >= 1500) ? next : last];
		if (!s.gone)
			for (size_t i = 0; i < waiting.size(); ++i)
				Step(shown, s);
		truth.push_back(std::make_pair(uint64_t(k) * 5000 + 300, shown));
	}
	take.Finish();
	std::unique_ptr<COverlayTrack> track = Build(take);
	SOverlayState s;
	int wrong = 0;
	std::mt19937 rng(3);
	for (int i = 0; i < 1000; ++i) {
		const size_t k = 1 + rng() % (truth.size() - 1);
		if (k >= 2500 && k < 2510)
			continue;
		track->At(truth[k].first, s);
		for (int line = 0; line < SL_COUNT; ++line)
			if (s.speed[line] != truth[k].second.Value(ESpeedLine(line))) {
				++wrong;
				break;
			}
	}
	check(!wrong, std::string(half ? "half rate: " : "") + "the speed model in any order " + num(wrong));
	track->At(1600 * 5000 + 300, s);
	check(s.actor && s.level && s.level_name && !strcmp(s.level_name, "l02_garbage"), "level name");
	check(s.position[0] == 0.01f * 1600 && fabsf(s.yaw - OverlayDegrees(7.f)) < 1e-4f, "position and yaw in degrees");
	track->At(2505 * 5000 + 300, s);
	check(!s.actor && !s.level_name && !s.speed[SL_HORIZONTAL], "no actor: all 0");
}

// ---------------------------------------------------------------------------------------------
// The Pripyat exit hold, a manual start, records at a group's end
// ---------------------------------------------------------------------------------------------

// The actor is in the exit cube of the stadium from 1 s to 3 s; at 3 s 'kind' comes.
static uint64_t HoldTake(uint8_t kind, uint64_t at_us)
{
	TTake take;
	const uint32_t pripyat = take.src.Dict(DK_LEVEL, "l11_pripyat"), other = take.src.Dict(DK_LEVEL, "l01_escape");
	const float in[3] = { SRM_PRI_EXIT_X, SRM_PRI_EXIT_Y, SRM_PRI_EXIT_Z }, out[3] = { 0, 0, 0 }, vel[3] = { 0, 0, 0 };
	for (int k = 0; k < 1100; ++k) {
		const uint64_t t = uint64_t(k) * 10000;
		if (k == 0) {
			SEvtLevel l = { pripyat };
			take.Evt(t, EVT_LEVEL, l);
			take.Timer(t + 1, TIMER_START, take.Facts(TFS_RUNNING, 0, 0, 0, -1));
		}
		if (k == 300 && kind == EVT_QUICKLOAD)
			take.Raw(t - 100, BT_EVT, EVT_QUICKLOAD, Bytes());
		if (k == 300 && kind == EVT_LEVEL) {
			SEvtLevel l = { other };
			take.Evt(t - 100, EVT_LEVEL, l);
		}
		take.Frame(t, FRF_LEVEL_READY, 0.01f, 10 * k, 10, k);
		take.Actor(t + 200, k >= 100 && k < 300 ? in : out, vel, 0, 0, 0, ACF_PRESENT);
	}
	take.Finish();
	std::unique_ptr<COverlayTrack> track = Build(take);
	SOverlayState s;
	track->At(at_us, s);
	return s.igt_ticks;
}

static void test_pripyat_hold()
{
	const uint64_t held = HoldTake(0, 2500000);
	check(held >= Tk(980000) && held <= Tk(1030000), "IGT stands in the exit cube " + num(held));
	check(HoldTake(0, 6000000) == held, "and stays without a load");
	for (const uint8_t kind : { uint8_t(EVT_QUICKLOAD), uint8_t(EVT_LEVEL) }) {
		const uint64_t a = HoldTake(kind, 4000000), b = HoldTake(kind, 6000000);
		check(a > held + Tk(900000) && a < held + Tk(1100000), "IGT runs again behind a load " + num(a));
		check(b - a == Tk(2000000), "and keeps running " + num(b - a));
	}
}

static void test_manual_start()
{
	TTake take;
	for (int k = 0; k < 100; ++k) {
		const uint64_t t = uint64_t(k) * 16000;
		take.Frame(t, FRF_LEVEL_READY, 0.016f, 16 * k, 16, k);
		if (k == 10) {
			STimerFacts tf = take.Facts(TFS_RUNNING, 0, 0, t + 12000, -1);
			tf.start_reason = 1;
			take.Timer(t + 12000, TIMER_START, tf);
		}
	}
	take.Finish();
	std::unique_ptr<COverlayTrack> track = Build(take);
	SOverlayState s;
	for (int k = 11; k < 60; ++k) {
		track->At(uint64_t(k) * 16000 + 100, s);
		check(s.igt_ticks <= s.rta_ticks && s.rta_ticks - s.igt_ticks <= Tk(100),
			"IGT is not ahead of RTA behind a manual start: " + num(s.igt_ticks) + " " + num(s.rta_ticks));
	}
}

static void test_group_end()
{
	TTake take;
	const float pos[3] = { 0, 0, 0 }, vel[3] = { 2, 0, 0 };
	for (int k = 0; k < 300; ++k) {
		const uint64_t t = uint64_t(k) * 10000;
		take.Frame(t, FRF_LEVEL_READY, 0.01f, 10 * k, 10, k);
		take.Actor(t + 200, pos, vel, 0, 0, 0, ACF_PRESENT);
	}
	take.Finish();
	// The records of each group are stamped later than the next group begins, as a writer may.
	for (size_t g = 0; g + 1 < take.src.groups.size(); ++g)
		take.src.groups[g + 1].g.t_us -= 20000;
	std::unique_ptr<COverlayTrack> track = Build(take);
	SOverlayState s;
	track->At(2990200, s);
	check(fabs(s.speed[SL_DISTANCE] - 6.0) < 1e-4, "no frame is lost at the end of a group " + num(uint64_t(s.speed[SL_DISTANCE] * 1000)));
}

static void test_no_clock()
{
	std::unique_ptr<TRun> run(new TRun);
	run->take.head.frequency = 0;
	std::unique_ptr<COverlayTrack> track = Build(run->take);
	SOverlayState s;
	track->At(run->t[610] + 500, s);
	check(s.counting && s.done == 2 && s.split[0].state == SPS_DONE && !s.split[0].known && !s.split[0].run_ticks &&
		!s.rta_ticks && !s.igt_ticks && !s.map_ticks && !s.frequency, "no clock: the run without its times " + num(s.done));
	track->At(run->t[2050], s);
	check(s.show_total && !s.counting && s.done == 1 && !s.finished_ticks && !s.rta_ticks, "no clock: finished");
}

// A block of very many lists is read once, not once per list.
static void test_walker()
{
	TTake take;
	static SLiveList list;
	list.Clear(640, 480);
	CListFont f(list);
	f.Begin(0, 11, g_table.t, 1, 20.f);
	f.Out(0, 0, "a");
	f.Flush();
	list.cmd[0].font = 5;
	C2DListState state;
	take.List(0, list.List(), state);
	Bytes out(65536);
	size_t written = 0;
	uint32_t records = 0;
	check(state.Diff(list.List(), false, out.data(), out.size(), written, records) && records, "the same list again");
	CRecordReader rr;
	rr.Begin(out.data(), written, 0);
	std::vector<std::pair<uint8_t, Bytes> > again;
	uint64_t at;
	uint8_t type;
	const uint8_t* body;
	size_t n;
	while (rr.Next(at, type, body, n))
		again.push_back(std::make_pair(type, Bytes(body, body + n)));
	const int kLists = 100000;
	for (int i = 1; i < kLists; ++i)
		for (auto& r : again)
			take.Raw(0, BT_UI2D, r.first, r.second);
	take.Finish();
	CListWalker walker(take.src);
	walker.SeekKey(0);
	uint64_t t;
	S2DList got;
	int lists = 0;
	const auto a = std::chrono::steady_clock::now();
	while (walker.Next(t, got) && std::chrono::steady_clock::now() - a < std::chrono::seconds(10))
		++lists;
	printf("  %d lists of %d records each: %d ms\n", lists, int(again.size()), int(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - a).count()));
	check(lists == kLists, "100000 lists of one block in 10 s: " + num(lists));
}

// ---------------------------------------------------------------------------------------------
// Variables, panels, table, font
// ---------------------------------------------------------------------------------------------

static void test_panels()
{
	TTake take;
	STable table;
	static SLiveList list;
	C2DListState state;
	const uint32_t texture = 77, zero = 100;
	SFakePanel p;
	p.rows = { { "Cordon", "0:13.000", true, 13.0, SPS_DONE, true, 12.5 },
		{ "Garbage", "0:30.000", true, 30.0, SPS_PENDING, false, 0 }, { "Bar", "1:00.000", true, 60.0, SPS_PENDING, false, 0 } };
	p.done = 0;
	p.rta = p.igt = p.map = 1.0;
	for (int k = 0; k < 600; ++k) {
		const uint64_t t = uint64_t(k) * 10000;
		take.Frame(t, FRF_LEVEL_READY, 0.01f, 10 * k, 10, k);
		if (k == 1) {
			take.Timer(t + 300, TIMER_START, take.Facts(TFS_RUNNING, 0, 0, zero, -1, 3));
			take.Cvar(t + 310, "srm_timer", "on");
			take.Cvar(t + 320, "srm_timer_precision", "3");
			take.Cvar(t + 330, "g_god", "on");
		}
		if (k == 250) take.Cvar(t, "srm_timer_precision", "2");
		if (k == 300)
			take.Timer(t + 300, TIMER_SPLIT, take.Facts(TFS_RUNNING, Tk(t), Tk(12500000), zero, 0, 3));
		if (k == 2 || k == 302) {
			list.Clear(1280, 720);
			CListFont f(list);
			f.Begin(0, 11, table.t, texture, table.t[kFontLineHeight]);
			p.done = k == 302 ? 1 : 0;
			float a, b, c;
			DrawTimerPanel(f, p, TimerLook(), a, b, c);
			for (uint32_t i = 0; i < list.count; ++i)
				list.cmd[i].font = 5;		// a dictionary id, as a recorded list has
			take.List(t + 400, list.List(), state);
		}
	}
	take.head.has_timer = true;
	take.head.timer = take.Facts(TFS_ARMED, 0, 0, 0, -1, 3);
	take.Finish();
	std::unique_ptr<COverlayTrack> track = Build(take);

	char v[64];
	check(track->Cvar(2000000, "srm_timer_precision", v, sizeof(v)) && !strcmp(v, "3"), "a variable");
	check(track->Cvar(2600000, "srm_timer_precision", v, sizeof(v)) && !strcmp(v, "2"), "its change");
	check(!track->Cvar(5, "srm_timer", v, sizeof(v)) && !v[0], "before the first record");
	check(!track->Cvar(5000000, "g_god", v, sizeof(v)), "not kept");

	STimerTable game = STimerTable(), out;
	strcpy(game.category, "game");
	check(track->Table(5000000, game, out), "table");
	check(out.count == 3 && !strcmp(out.split[0].id, "Cordon") && !strcmp(out.split[1].id, "Garbage") &&
		!strcmp(out.split[2].id, "Bar"), "names from the panels");
	check(out.split[1].has_ref && fabs(out.split[1].ref_s - 30.0) < 1e-9 && out.split[0].has_ref &&
		fabs(out.split[0].ref_s - 13.0) < 1e-9, "references from pending rows");
	uint32_t font, tex;
	check(track->Font(false, font, tex) && font == 5 && tex == texture, "the overlay font");
	check(!track->Font(true, font, tex), "no crosshair text");
}

// ---------------------------------------------------------------------------------------------
// Hostile takes and the limit
// ---------------------------------------------------------------------------------------------

static void test_hostile()
{
	std::mt19937 rng(11);
	for (int round = 0; round < 60; ++round) {
		std::unique_ptr<TRun> run(new TRun);
		TTake& take = run->take;
		for (auto& g : take.src.groups)
			for (auto& b : g.blocks) {
				const int what = rng() % 8;
				if (what == 0 && !b.raw.empty())
					for (int i = 0; i < 20; ++i)
						b.raw[rng() % b.raw.size()] = uint8_t(rng());
				else if (what == 1)
					b.raw.resize(b.raw.empty() ? 0 : rng() % b.raw.size());
				else if (what == 2)
					b.bad = true;
				else if (what == 3)
					b.h.t_us = rng();
			}
		if (round % 5 == 1) take.head.frequency = 0;
		if (round % 5 == 2) take.head.frequency = UINT64_MAX;
		if (round % 5 == 3) take.head.qpc0 = UINT64_MAX;
		if (round % 5 == 4) {
			take.head.timer = take.Facts(TFS_RUNNING, UINT64_MAX, UINT64_MAX, 0, INT32_MAX, UINT32_MAX);
			take.head.timer.zero_qpc = UINT64_MAX;
		}
		if (round % 7 == 0)
			take.src.cut = rng() % 20000000;
		COverlayTrack track;
		check(track.Build(take.head, take.src, take.src, NULL) == RO_OK, "a hostile take is built " + num(round));
		SOverlayState s;
		STimerTable game = STimerTable(), out;
		for (int i = 0; i < 40; ++i) {
			const uint64_t t = i == 39 ? UINT64_MAX : rng() % 30000000;
			track.At(t, s);
			check(s.done <= kOverlayMaxSplits, "splits in bounds");
			track.Table(t, game, out);
			check(out.count <= kOverlayMaxSplits, "table in bounds");
		}
	}
	// Split numbers over the limit, and a cancel.
	TTake take;
	take.Frame(0, FRF_LEVEL_READY, 0.01f, 0, 10, 0);
	take.Timer(10, TIMER_START, take.Facts(TFS_RUNNING, 0, 0, 5, -1));
	take.Timer(20, TIMER_SPLIT, take.Facts(TFS_RUNNING, 1, 1, 5, 1000));
	take.Timer(30, TIMER_SPLIT, take.Facts(TFS_RUNNING, 1, 1, 5, 63));
	take.Finish();
	std::unique_ptr<COverlayTrack> track = Build(take);
	SOverlayState s;
	track->At(100, s);
	check(s.done == 64, "the last split that fits");
	volatile long cancel = 1;
	COverlayTrack stopped;
	check(stopped.Build(take.head, take.src, take.src, &cancel) == RO_IO && !stopped.Built(), "cancel");
	check(!stopped.At(0, s), "nothing without Build");
	// No record at all.
	TTake empty;
	track = Build(empty);
	check(track->At(1000, s) && !s.rta_ticks && !s.actor, "an empty take");
}

static void test_memory()
{
	TTake take;
	for (int k = 0; k < 20000; ++k) {
		const uint64_t t = uint64_t(k) * 250000;
		take.Frame(t, FRF_LEVEL_READY, 0.01f, 10 * k, 10, k);
		for (int i = 0; i < 4; ++i)
			take.State(t + 10 + i, take.Facts(TFS_RUNNING, Tk(t), Tk(t), 0, -1));
	}
	take.Finish(250000);
	std::unique_ptr<COverlayTrack> track = Build(take);
	printf("  20000 groups, 80000 events: %llu bytes\n", (unsigned long long)track->Memory());
	SOverlayState s;
	track->At(4000000000ull, s);
	check(s.frequency == kFreq, "a long take");
}

int main()
{
#ifdef SRM_TEST_X87_24
	unsigned cw;
	_controlfp_s(&cw, _PC_24, _MCW_PC);
#endif
	test_run();
	test_inside_a_run();
	test_old_zero();
	test_lost();
	test_clamp();
	test_speed(false);
	test_speed(true);
	test_pripyat_hold();
	test_manual_start();
	test_group_end();
	test_no_clock();
	test_walker();
	test_panels();
	test_hostile();
	test_memory();
	printf("%s: %d checks, %d failed\n", g_failed ? "FAILED" : "passed", g_checks, g_failed);
	return g_failed ? 1 : 0;
}
