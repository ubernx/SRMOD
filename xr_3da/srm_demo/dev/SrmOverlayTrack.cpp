// The overlay track of a demo; see SrmOverlayTrack.h.
//
// Build works in three passes: the EVT records of the whole take (timer events, clock points, the variables of the
// fixed list), one replay of all records that saves a checkpoint per group, and a walk over the 2D lists for the split
// table and the font. The replay is one function of the records up to t, so At gives the same for any order of calls.
//
// IGT between two clock points is computed as the timer credits it (SpeedrunTimer.cpp, OnFrame, and srm_credit), one
// FRAME record for one timer frame, and held at or below the next clock point (D4).

#define _CRT_SECURE_NO_WARNINGS	// _controlfp of SpeedrunTimerMath.h
#include "SrmOverlayTrack.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "../../SpeedrunTimerMath.h"
#include "../format/SrmIndex.h"
#include "../overlay/SrmOverlayLayout.h"
#include "../overlay/SrmPanelText.h"
#include "../overlay/SrmSpeedModel.h"
#include "SrmReaderCore.h"
#include "SrmTrueRta.h"

#pragma warning(push)
#pragma warning(disable: 4995)

namespace srmd {

namespace {

enum
{
	kMaxEvents = 65536, kMaxClocks = 65536, kMaxCvars = 4096, kCvarText = 30, kMaxCheckpoints = 3072,
	kGroupFrames = 32768, kGroupActors = 4096, kMaxConfigs = 8, kMaxPanels = 256, kMaxRuns = 4096,
	kOwed = 16		// frames that can wait for an actor record: up to 16 x 144 per second
};

const uint64_t kNever = ~uint64_t(0);
const uint32_t kNoIndex = ~0u;
// MovementManager's mcJump and mcFall of the recorded real state: the actor is in the air (D18).
const uint32_t kAirborne = (1u << 7) | (1u << 8);
// The frame times of a load that the timer does not count (SpeedrunTimer.cpp, m_sync_lower_bound, m_sync_upper_bound).
const float kSyncLower = 0.057f, kSyncUpper = 0.11f;
const float kEpsS = 0.0000001f;		// EPS_S

enum EKind : uint8_t { EV_TIMER, EV_STATE, EV_QUICKLOAD, EV_KERNEL, EV_LEVEL, EV_LOADTITLE, EV_BOX_SHOW, EV_BOX_HIDE, EV_LOST };

struct SEvt
{
	uint64_t t;
	uint64_t rta, igt, map, zero_qpc;
	int64_t zero;				// QPC ticks from file time 0 to the zero of its run's RTA
	uint32_t run;				// 0: no run
	uint32_t arg;				// level: dictionary id
	uint32_t stutter_ms, split_count;
	int32_t split_index;
	uint32_t next_start;		// the first automatic START event at or behind this one
	uint8_t kind, sub, state, start_reason;
};

struct SClock { uint64_t t, igt; uint32_t run; bool setback; };
struct SRunEnd { uint64_t event_us, taken_us; };
struct SCvarChange { uint64_t t; uint16_t name; char value[kCvarText]; };

enum EFrameKind : uint8_t { FK_F, FK_LOADSTEP };
struct SFrame
{
	uint64_t t, qpc;
	uint32_t flags, time_global, time_delta, frame;
	float dt;
	uint8_t kind;
};
struct SActor
{
	uint64_t t;
	uint32_t word[kActorWords];
	uint32_t item;
	uint8_t zoom, dialog, slow;
};

struct SReplay
{
	uint32_t ev, clock, fi, ai;			// cursors; fi and ai in the decoded group
	// the timer
	uint8_t bits;						// ETimerState
	bool timer_seen, started, lost, show_total;
	uint32_t run, done, split_count, stutter_ms, config;
	int64_t zero;
	uint64_t igt, rta_fixed, finished, open_amount;
	uint64_t head_qpc;					// of the timer frame whose values HEAD holds, until the first FRAME; 0: none
	SOverlaySplit split[kOverlayMaxSplits];
	// the frames
	SFrame f;
	bool have_f, pending, load_gap, have_title, box, pri_hold, pripyat;
	// The frames whose speedometer update waits for an actor record (their fTimeDelta), oldest first.
	float owed[kOwed];
	uint32_t nowed;
	uint32_t title_frame, level;
	// the actor
	bool have_a, a_old;				// a_old: from before a quickload or another level
	uint32_t a[kActorWords];
	uint32_t item;
	uint8_t zoom, dialog;
	SSpeedModel speed;
};

struct SGroupData { uint32_t group, nf, na; SFrame* f; SActor* a; };

// floor(t * f / 1e6) for t below 2^50 and f up to 1e10.
uint64_t UsToTicks(uint64_t us, uint64_t frequency)
{
	if (us > (1ull << 50))
		us = 1ull << 50;
	return us / 1000000 * frequency + us % 1000000 * frequency / 1000000;
}

uint64_t TicksToUsClamped(int64_t ticks, uint64_t frequency)
{
	if (ticks <= 0 || !frequency)
		return 0;
	const uint64_t a = uint64_t(ticks);
	if (a / frequency > (1ull << 40))
		return 1ull << 60;
	return a / frequency * 1000000 + a % frequency * 1000000 / frequency;
}

int64_t Ticks(uint64_t v) { return int64_t(v > (1ull << 61) ? (1ull << 61) : v); }

// q - qpc0 with a sign, held to 2^61 to each side.
int64_t Relative(uint64_t q, uint64_t qpc0)
{
	return q >= qpc0 ? Ticks(q - qpc0) : -Ticks(qpc0 - q);
}

// A sort that keeps the order of equal times, with a buffer of the same size: the records of a take come in order but
// for the blocks of one group, and a hostile file may have them in any order.
template <class T> void SortByTime(T* a, T* tmp, uint32_t n)
{
	for (uint32_t w = 1; w < n; w *= 2) {
		for (uint32_t i = 0; i + w < n; i += 2 * w) {
			const uint32_t m = i + w, end = i + 2 * w < n ? i + 2 * w : n;
			if (!(a[m].t < a[m - 1].t))
				continue;
			memcpy(tmp, a + i, (end - i) * sizeof(T));
			uint32_t l = 0, r = m - i, o = i;
			while (l < m - i && r < end - i)
				a[o++] = tmp[r].t < tmp[l].t ? tmp[r++] : tmp[l++];
			while (l < m - i)
				a[o++] = tmp[l++];
		}
	}
}

// The variables whose recorded values are kept (PLAN 6.8 and the looks of the overlays, which the take test draws).
bool KeptName(const char* n)
{
	static const char* const starts[] = { "srm_timer", "srm_speedometer", "srm_show_position" };
	for (int i = 0; i < 3; ++i)
		if (!strncmp(n, starts[i], strlen(starts[i])))
			return true;
	return !strcmp(n, "hud_crosshair") || !strcmp(n, "hud_crosshair_dist") || !strcmp(n, "cl_dynamiccrosshair") ||
		!strcmp(n, "rs_vis_distance");
}

bool IsOn(const char* v) { return !strcmp(v, "on") || !strcmp(v, "1") || !strcmp(v, "true"); }

bool Cancelled(volatile long* cancel) { return cancel && *cancel != 0; }

bool GrowBuffer(uint8_t*& p, uint32_t& cap, uint32_t need)
{
	if (need <= cap)
		return true;
	void* q = realloc(p, need);
	if (!q)
		return false;
	p = (uint8_t*)q;
	cap = need;
	return true;
}

}	// namespace

// --------------------------------------------------------------------------------------------- the lists

struct CListWalker::SImpl
{
	IIntervalSource* src;
	C2DListState state;
	uint32_t group, block;
	uint8_t* buf;
	uint32_t cap;
	CRecordReader rr;			// over buf, where the last list ended
	bool loaded;
};

CListWalker::CListWalker(IIntervalSource& src) : m(new SImpl)
{
	m->src = &src;
	m->group = m->block = 0;
	m->buf = NULL;
	m->cap = 0;
	m->loaded = false;
}

CListWalker::~CListWalker()
{
	free(m->buf);
	delete m;
}

namespace {
uint32_t KeyGroupAt(IIntervalSource& src, uint64_t t_us)
{
	uint32_t lo = 0, hi = src.Groups();
	SIvGroup g;
	while (lo < hi) {
		const uint32_t mid = lo + (hi - lo) / 2;
		if (src.Group(mid, g) && g.t_us <= t_us)
			lo = mid + 1;
		else
			hi = mid;
	}
	uint32_t key = lo ? lo - 1 : 0;
	while (key > 0 && src.Group(key, g) && !(g.flags & IGF_KEY))
		--key;
	return key;
}
}	// namespace

void CListWalker::SeekKey(uint64_t t_us)
{
	m->group = KeyGroupAt(*m->src, t_us);
	m->block = 0;
	m->loaded = false;
	m->state.Reset();
}

bool CListWalker::Behind(uint64_t t_us) { return KeyGroupAt(*m->src, t_us) > m->group; }

bool CListWalker::Next(uint64_t& t_us, S2DList& out)
{
	IIntervalSource& src = *m->src;
	const uint64_t cut = src.CutUs();
	SIvGroup g;
	for (; m->group < src.Groups() && src.Group(m->group, g); ++m->group, m->block = 0) {
		for (; m->block < g.blocks; ++m->block, m->loaded = false) {
			if (!m->loaded) {
				SIvBlock head;
				if (!src.BlockHead(m->group, m->block, head)) {
					m->state.Reset();
					continue;
				}
				if (head.type != BT_UI2D || head.version != 1)
					continue;
				const uint8_t* p;
				uint32_t n;
				if (!src.BlockPayload(m->group, m->block, p, n) || !GrowBuffer(m->buf, m->cap, n ? n : 1)) {
					m->state.Reset();
					continue;
				}
				memcpy(m->buf, p, n);		// the source has one buffer, and At reads other blocks between two lists
				m->rr.Begin(m->buf, n, head.t_us);
				m->loaded = true;
			}
			CRecordReader& rr = m->rr;
			uint64_t t;
			uint8_t type;
			const uint8_t* body;
			size_t bn;
			while (rr.Next(t, type, body, bn)) {
				if (t <= cut && m->state.Apply(type, body, bn)) {
					t_us = t;
					out = m->state.List();
					return true;
				}
			}
			if (rr.Bad())
				m->state.Reset();
		}
	}
	return false;
}

// --------------------------------------------------------------------------------------------- the track

struct COverlayTrack::SImpl
{
	IIntervalSource* src;
	const IOverlayNames* names;
	SOverlayHead head;
	uint64_t frequency;			// 0: no timer values
	uint64_t cut;
	uint32_t groups;

	SEvt* ev; uint32_t nev;
	SClock* clock; uint32_t nclock;
	SCvarChange* cvar; uint32_t ncvar, cvar_cap;
	char cvar_name[64][48]; uint32_t ncvar_name;
	uint32_t cvar_last[64];		// 1 + the index of the last change of each name, 0: none
	SRunEnd* end; uint32_t nend;		// the FINISH and RESET events in time order
	SReplay* ck; uint32_t nck, stride;

	SGroupData cache[2];
	uint32_t cache_last;
	SReplay cur;
	uint32_t cur_group;
	uint64_t cur_t;
	bool cur_valid;

	STimerTable* table;			// kMaxConfigs
	uint8_t (*seen)[kOverlayMaxSplits];
	uint32_t font[2], texture[2];
	bool have_font[2];
	bool built;
	uint64_t memory;

	void* Alloc(size_t n)
	{
		void* p = malloc(n ? n : 1);
		if (p) {
			memset(p, 0, n);
			memory += n;
		}
		return p;
	}
	uint64_t GroupStart(uint32_t g)
	{
		SIvGroup info;
		return src->Group(g, info) ? info.t_us : kNever;
	}

	bool Collect(volatile long* cancel);
	void Cvar(uint64_t t, const char* name, const char* value);
	const char* CvarText(uint64_t t, const char* name) const;
	void Push(const SEvt& e);
	bool Runs();
	void Init(SReplay& s) const;
	const SGroupData& Load(uint32_t group);
	static void Step(SSpeedModel& speed, const uint32_t* actor, float dt);
	bool NextActor(const SReplay& s, uint32_t* word);
	void Frame(SReplay& s, const SFrame& f) const;
	void Actor(SReplay& s, const SActor& a) const;
	void Event(SReplay& s, const SEvt& e) const;
	void Run(SReplay& s, const SGroupData& g, uint64_t limit) const;
	bool Seek(uint64_t t_us);
	void State(uint64_t t_us, SOverlayState& out);
	void Panels(volatile long* cancel);
};

void COverlayTrack::SImpl::Push(const SEvt& e)
{
	if (nev < kMaxEvents)
		ev[nev++] = e;
}

void COverlayTrack::SImpl::Cvar(uint64_t t, const char* name, const char* value)
{
	if (!name || !value || !KeptName(name) || strlen(name) >= sizeof(cvar_name[0]) || strlen(value) >= kCvarText)
		return;
	uint32_t n = 0;
	while (n < ncvar_name && strcmp(cvar_name[n], name))
		++n;
	if (n == ncvar_name) {
		if (n >= 64)
			return;
		strcpy(cvar_name[ncvar_name++], name);
	}
	// A snapshot repeats every value: only changes are kept.
	if (cvar_last[n] && !strcmp(cvar[cvar_last[n] - 1].value, value))
		return;
	if (ncvar >= kMaxCvars)
		return;
	cvar_last[n] = ncvar + 1;
	cvar[ncvar].t = t;
	cvar[ncvar].name = uint16_t(n);
	strcpy(cvar[ncvar++].value, value);
}

const char* COverlayTrack::SImpl::CvarText(uint64_t t, const char* name) const
{
	const char* found = NULL;
	uint64_t at = 0;
	for (uint32_t i = 0; i < ncvar; ++i)
		if (cvar[i].t <= t && (!found || cvar[i].t >= at) && !strcmp(cvar_name[cvar[i].name], name)) {
			found = cvar[i].value;
			at = cvar[i].t;
		}
	return found;
}

static void FromFacts(SEvt& e, const STimerFacts& tf)
{
	e.state = tf.state;
	e.start_reason = tf.start_reason;
	e.rta = tf.rta_ticks;
	e.igt = tf.igt_ticks;
	e.map = tf.map_ticks;
	e.zero_qpc = tf.zero_qpc;
	e.split_index = tf.split_index;
	e.split_count = tf.split_count;
	e.stutter_ms = tf.stutter_ms;
}

// The EVT records of the take, in time order.
bool COverlayTrack::SImpl::Collect(volatile long* cancel)
{
	uint8_t* buf = NULL;
	uint32_t buf_cap = 0;
	bool ok = true;
	for (uint32_t g = 0; g < groups && ok; ++g) {
		if (Cancelled(cancel)) {
			ok = false;
			break;
		}
		SIvGroup info;
		if (!src->Group(g, info))
			break;
		for (uint32_t i = 0; i < info.blocks; ++i) {
			SIvBlock head_;
			const uint8_t* p;
			uint32_t n;
			SEvt lost = SEvt();
			lost.t = info.t_us;
			lost.kind = EV_LOST;
			if (!src->BlockHead(g, i, head_)) {
				Push(lost);
				continue;
			}
			if (head_.type != BT_EVT || head_.version != 1)
				continue;
			lost.t = head_.t_us;
			if (!src->BlockPayload(g, i, p, n) || !GrowBuffer(buf, buf_cap, n ? n : 1)) {
				Push(lost);
				continue;
			}
			memcpy(buf, p, n);
			CRecordReader rr;
			rr.Begin(buf, n, head_.t_us);
			uint64_t t;
			uint8_t type;
			const uint8_t* body;
			size_t bn;
			while (rr.Next(t, type, body, bn)) {
				if (t > cut)
					break;
				SEvt e = SEvt();
				e.t = t;
				uint32_t kind;
				if (type == EVT_TIMER) {
					SEvtTimer v;
					if (!Decode(body, bn, v) || v.kind > TIMER_CONFIG_RELOAD)
						continue;
					e.kind = EV_TIMER;
					e.sub = v.kind;
					FromFacts(e, v.tf);
				} else if (type == EVT_STATE) {
					SEvtState v;
					if (!Decode(body, bn, v))
						continue;
					e.kind = EV_STATE;
					e.arg = v.level;
					FromFacts(e, v.tf);
				} else if (type == EVT_QUICKLOAD) {
					e.kind = EV_QUICKLOAD;
				} else if (type == EVT_KERNEL) {
					e.kind = EV_KERNEL;
				} else if (type == EVT_LOADTITLE) {
					e.kind = EV_LOADTITLE;
				} else if (type == EVT_GAP) {
					e.kind = EV_LOST;
				} else if (type == EVT_LEVEL) {
					SEvtLevel v;
					if (!Decode(body, bn, v))
						continue;
					e.kind = EV_LEVEL;
					e.arg = v.level;
				} else if (type == EVT_PAUSE) {
					SEvtPause v;
					if (!Decode(body, bn, v))
						continue;
					const char* reason = names->DictString(v.reason, &kind);
					if (!reason || kind != DK_TEXT)
						continue;
					if (v.on && !strcmp(reason, "CChangeLevelWnd_show"))
						e.kind = EV_BOX_SHOW;
					else if (!v.on && !strcmp(reason, "CChangeLevelWnd_hide"))
						e.kind = EV_BOX_HIDE;
					else
						continue;
				} else if (type == EVT_CVAR) {
					SEvtCvar v;
					if (Decode(body, bn, v)) {
						const char* name = names->DictString(v.name, &kind);
						if (name && kind == DK_COMMAND)
							Cvar(t, name, names->DictString(v.status, &kind));
					}
					continue;
				} else if (type == EVT_CVARSNAP) {
					SEvtCvarSnapView v;
					if (!Decode(body, bn, v))
						continue;
					SCvarItem it;
					for (uint32_t k = 0; k < v.count && Item(v, k, it); ++k) {
						const char* name = names->DictString(it.name, &kind);
						if (name && kind == DK_COMMAND && KeptName(name))
							Cvar(t, name, names->DictString(it.status, &kind));
					}
					continue;
				} else {
					continue;
				}
				Push(e);
			}
			if (rr.Bad())
				Push(lost);
		}
	}
	free(buf);
	return ok;
}

// The runs of the take, the zero of each and the clock points.
bool COverlayTrack::SImpl::Runs()
{
	struct SRun { uint64_t zero_qpc; int64_t zero, least; bool bad, has_least; };
	SRun* run = (SRun*)malloc(kMaxRuns * sizeof(SRun));
	SEvt* tmp = (SEvt*)malloc((nev ? nev : 1) * sizeof(SEvt));
	if (!run || !tmp) {
		free(run);
		free(tmp);
		return false;
	}
	SortByTime(ev, tmp, nev);
	free(tmp);

	const uint64_t qpc0 = head.qpc0;
	uint32_t nrun = 1, cur_run = 0;
	memset(run, 0, sizeof(SRun));
	const auto New = [&](uint64_t zero_qpc) -> uint32_t {
		if (nrun >= kMaxRuns)
			return 0;
		SRun& r = run[nrun];
		memset(&r, 0, sizeof(r));
		r.zero_qpc = zero_qpc;
		r.zero = Relative(zero_qpc, qpc0);
		return nrun++;
	};
	const auto Least = [&](uint32_t r, uint64_t t, uint64_t rta) {
		const int64_t z = Ticks(UsToTicks(t, frequency)) - Ticks(rta);
		if (!run[r].has_least || z < run[r].least) {
			run[r].least = z;
			run[r].has_least = true;
		}
	};
	const auto Running = [](uint8_t state) { return (state & (TFS_RUNNING | TFS_FINISHED | TFS_SUSPENDED)) == TFS_RUNNING; };

	bool seen_timer = false, lost = false;
	if (head.has_timer && (head.timer.state & (TFS_RUNNING | TFS_FINISHED))) {
		cur_run = New(head.timer.zero_qpc);
		if (cur_run && Running(head.timer.state))
			Least(cur_run, 0, head.timer.rta_ticks);
	}
	for (uint32_t i = 0; i < nev; ++i) {
		SEvt& e = ev[i];
		if (e.kind == EV_LOST) {
			lost = true;
			continue;
		}
		if (e.kind != EV_TIMER && e.kind != EV_STATE)
			continue;
		const bool alive = (e.state & (TFS_RUNNING | TFS_FINISHED)) != 0;
		const bool reset = e.kind == EV_TIMER && (e.sub == TIMER_RESET || e.sub == TIMER_CONFIG_RELOAD);
		if (e.kind == EV_TIMER) {
			seen_timer = true;
			if (e.sub == TIMER_START)
				cur_run = New(e.zero_qpc);
			else if (!reset && alive && (!cur_run || run[cur_run].zero_qpc != e.zero_qpc))
				cur_run = New(e.zero_qpc);		// the start of this run was lost
		} else {
			// A STATE belongs to the current run or to none; it opens one only where no event tells of it.
			if (alive && (!cur_run || run[cur_run].zero_qpc != e.zero_qpc) && (lost || (!seen_timer && !cur_run)))
				cur_run = New(e.zero_qpc);
			lost = false;
		}
		e.run = cur_run && (reset || run[cur_run].zero_qpc == e.zero_qpc) ? cur_run : 0;
		if (e.run && !reset && Running(e.state)) {
			// The facts are those of the timer frame before the record: zero + RTA lies at or before it. A zero of an
			// older build lies later (D14).
			if (Ticks(e.rta) + run[e.run].zero > Ticks(UsToTicks(e.t, frequency) + frequency / 1000))
				run[e.run].bad = true;
			Least(e.run, e.t, e.rta);
		}
		if (reset)
			cur_run = 0;
	}

	for (uint32_t r = 1; r < nrun; ++r)
		if (run[r].bad && run[r].has_least)
			run[r].zero = run[r].least;

	// Clock points at their own time, zero + rta_ticks.
	const auto Point = [&](uint32_t r, uint64_t rta, uint64_t igt, bool setback) {
		if (!r || !rta || nclock >= kMaxClocks)
			return;
		SClock& c = clock[nclock++];
		c.t = TicksToUsClamped(run[r].zero + Ticks(rta), frequency);
		c.igt = igt;
		c.run = r;
		c.setback = setback;
	};
	if (head.has_timer && (head.timer.state & (TFS_RUNNING | TFS_FINISHED)) && nrun > 1)
		Point(1, head.timer.rta_ticks, head.timer.igt_ticks, false);
	for (uint32_t i = 0; i < nev; ++i) {
		SEvt& e = ev[i];
		if ((e.kind != EV_TIMER && e.kind != EV_STATE) || !e.run)
			continue;
		e.zero = run[e.run].zero;
		if ((e.state & (TFS_RUNNING | TFS_FINISHED)) && !(e.kind == EV_TIMER && e.sub == TIMER_START))
			Point(e.run, e.rta, e.igt, e.kind == EV_TIMER && e.sub == TIMER_IGT_SETBACK);
	}
	uint32_t next = kNoIndex;
	for (uint32_t i = nev; i-- > 0;) {
		if (ev[i].kind == EV_TIMER && ev[i].sub == TIMER_START && ev[i].start_reason >= 2 && ev[i].run)
			next = i;
		ev[i].next_start = next;
	}
	free(run);

	// Once, here: the reader front asks for them by number.
	uint32_t ends = 0;
	for (uint32_t i = 0; i < nev; ++i)
		ends += ev[i].kind == EV_TIMER && (ev[i].sub == TIMER_FINISH || ev[i].sub == TIMER_RESET) && ev[i].run;
	end = (SRunEnd*)Alloc(ends * sizeof(SRunEnd));
	if (!end)
		return false;
	for (uint32_t i = 0; i < nev; ++i) {
		const SEvt& e = ev[i];
		if (e.kind != EV_TIMER || (e.sub != TIMER_FINISH && e.sub != TIMER_RESET) || !e.run)
			continue;
		end[nend].event_us = e.t;
		end[nend++].taken_us = TicksToUsClamped(e.zero + Ticks(e.rta), frequency);
	}

	SClock* ctmp = (SClock*)malloc((nclock ? nclock : 1) * sizeof(SClock));
	if (!ctmp)
		return false;
	SortByTime(clock, ctmp, nclock);
	free(ctmp);
	return true;
}

static void Unknown(SOverlaySplit& s)
{
	s.state = SPS_UNKNOWN;
	s.known = false;
	s.run_ticks = 0;
}

// Splits 0 .. split_index made at unknown times; only the last has a known one, IGT - Map (D5).
static void TakeSplits(SReplay& s, int32_t split_index, uint64_t igt, uint64_t map)
{
	const uint32_t n = split_index < 0 ? 0 : uint32_t(split_index) < kOverlayMaxSplits ? uint32_t(split_index) + 1 : kOverlayMaxSplits;
	const bool grown = n > s.done;
	for (uint32_t i = s.done; i < n; ++i)
		Unknown(s.split[i]);
	s.done = n;
	if (grown && map <= igt) {
		s.split[n - 1].known = true;
		s.split[n - 1].run_ticks = igt - map;
	}
}

void COverlayTrack::SImpl::Init(SReplay& s) const
{
	memset(&s, 0, sizeof(s));
	s.speed.Reset();
	if (!head.has_timer)
		return;
	const STimerFacts& tf = head.timer;
	s.started = true;
	s.bits = tf.state;
	s.split_count = tf.split_count;
	s.stutter_ms = tf.stutter_ms;
	if (tf.state & (TFS_RUNNING | TFS_FINISHED)) {
		s.run = 1;
		s.zero = Relative(tf.zero_qpc, head.qpc0);
		// The zero of the run as Runs found it: that of the first of its events, if it has one.
		for (uint32_t i = 0; i < nev; ++i)
			if (ev[i].run == 1) {
				s.zero = ev[i].zero;
				break;
			}
		TakeSplits(s, tf.split_index, tf.igt_ticks, tf.map_ticks);
		s.igt = tf.igt_ticks;
		if (!(tf.state & TFS_FINISHED) && Ticks(tf.rta_ticks) + s.zero > 0)
			s.head_qpc = head.qpc0 + uint64_t(Ticks(tf.rta_ticks) + s.zero);
		else if (!(tf.state & TFS_FINISHED) && uint64_t(-(Ticks(tf.rta_ticks) + s.zero)) < head.qpc0)
			s.head_qpc = head.qpc0 - uint64_t(-(Ticks(tf.rta_ticks) + s.zero));
		if (tf.state & TFS_FINISHED) {
			s.rta_fixed = tf.rta_ticks;
			s.finished = tf.igt_ticks;
			s.show_total = true;
		}
	}
}

const SGroupData& COverlayTrack::SImpl::Load(uint32_t group)
{
	for (int i = 0; i < 2; ++i)
		if (cache[i].group == group) {
			cache_last = i;
			return cache[i];
		}
	cache_last ^= 1;
	SGroupData& c = cache[cache_last];
	c.group = group;
	c.nf = c.na = 0;
	SIvGroup info;
	if (!src->Group(group, info))
		return c;
	// A record stamped at or behind the start of the next group counts at the end of its own: it would be lost.
	const uint64_t next = group + 1 < groups ? GroupStart(group + 1) : kNever;
	const uint64_t last = next == kNever ? kNever : next ? next - 1 : 0;
	for (uint32_t i = 0; i < info.blocks; ++i) {
		SIvBlock h;
		const uint8_t* p;
		uint32_t n;
		if (!src->BlockHead(group, i, h) || (h.type != BT_FRAME && h.type != BT_ACTOR) || h.version != 1 ||
			!src->BlockPayload(group, i, p, n))
			continue;
		CRecordReader rr;
		rr.Begin(p, n, h.t_us);
		uint64_t t;
		uint8_t type;
		const uint8_t* body;
		size_t bn;
		SFrameAnchor anchor = SFrameAnchor();
		bool have_anchor = false;
		SActorRec base = SActorRec();
		while (rr.Next(t, type, body, bn) && t <= cut) {
			if (h.type == BT_FRAME) {
				SFrame v = SFrame();
				v.t = t < last ? t : last;
				if (type == FRAME_ANCHOR) {
					if (!Decode(body, bn, anchor))
						break;
					have_anchor = true;
					continue;
				}
				if (type == FRAME_LOADSTEP) {
					v.kind = FK_LOADSTEP;
				} else if (type == FRAME_F) {
					SFrameRec f;
					if (!have_anchor || !Decode(body, bn, anchor, f))
						break;			// the base is lost
					Advance(anchor, f);
					v.kind = FK_F;
					v.qpc = f.qpc;
					v.flags = f.flags;
					v.time_global = f.time_global;
					v.time_delta = f.time_delta;
					v.frame = f.frame;
					memcpy(&v.dt, &f.ftime_delta, 4);
					if (!(v.dt >= 0.f && v.dt < 1000.f))
						v.dt = 0.f;
				} else {
					continue;
				}
				if (c.nf < kGroupFrames)
					c.f[c.nf++] = v;
			} else {
				SActor v = SActor();
				v.t = t < last ? t : last;
				if (type == ACTOR_A) {
					SActorRec r;
					if (!Decode(body, bn, base, r))
						break;
					base = r;
					memcpy(v.word, r.word, sizeof(v.word));
				} else if (type == ACTOR_SLOW) {
					SActorSlow r;
					if (!Decode(body, bn, r))
						continue;
					v.slow = 1;
					v.zoom = r.zoom;
					v.dialog = r.dialog;
					v.item = r.active_item;
				} else {
					continue;
				}
				if (c.na < kGroupActors)
					c.a[c.na++] = v;
			}
		}
	}
	return c;
}

static float Word(uint32_t w)
{
	float f;
	memcpy(&f, &w, 4);
	return f >= -1e9f && f <= 1e9f ? f : 0.f;
}

// One update of the speedometer for a frame of length dt with an actor record (D18).
void COverlayTrack::SImpl::Step(SSpeedModel& speed, const uint32_t* a, float dt)
{
	if (!(a[AW_FLAGS] & ACF_PRESENT))
		return;
	// Rounded to float after every operation, whatever the precision of the x87 unit is on this thread: the worker's
	// checkpoints and a later replay must agree.
	const float vx = Word(a[AW_VELOCITY]), vz = Word(a[AW_VELOCITY + 2]);
	volatile float xx = vx * vx;
	volatile float zz = vz * vz;
	volatile float sum = xx + zz;
	volatile float root = sqrtf(sum);
	const float position[3] = { Word(a[AW_POSITION]), Word(a[AW_POSITION + 1]), Word(a[AW_POSITION + 2]) };
	speed.Step(double(root), Word(a[AW_VELOCITY + 1]), dt, position, (a[AW_REAL_STATE] & kAirborne) != 0);
}

// The first actor record that is not processed yet, in the decoded group or the next one. False: none before the end
// of these, or a quickload or another level lies in front of it.
bool COverlayTrack::SImpl::NextActor(const SReplay& s, uint32_t* word)
{
	for (uint32_t pass = 0; pass < 2 && cur_group + pass < groups; ++pass) {
		const SGroupData& g = Load(cur_group + pass);
		for (uint32_t i = pass ? 0 : s.ai; i < g.na; ++i) {
			if (g.a[i].slow)
				continue;
			for (uint32_t k = s.ev; k < nev && ev[k].t <= g.a[i].t; ++k)
				if (ev[k].kind == EV_QUICKLOAD || ev[k].kind == EV_KERNEL || ev[k].kind == EV_LEVEL)
					return false;
			memcpy(word, g.a[i].word, sizeof(g.a[i].word));
			return true;
		}
	}
	return false;
}

void COverlayTrack::SImpl::Frame(SReplay& s, const SFrame& f) const
{
	if (f.kind == FK_LOADSTEP) {
		s.load_gap = true;
		return;
	}
	// The speedometer is drawn behind the frame's physics, the actor is sampled in front of it: the update of the frame
	// that ends here takes the first actor record behind this one.
	if (s.pending) {
		if (s.nowed == kOwed) {
			Step(s.speed, s.a, s.owed[0]);
			memmove(s.owed, s.owed + 1, (kOwed - 1) * sizeof(s.owed[0]));
			--s.nowed;
		}
		s.owed[s.nowed++] = s.f.dt;
	}
	const bool ready = (f.flags & FRF_LEVEL_READY) != 0;
	const bool present = s.have_a && !s.a_old && (s.a[AW_FLAGS] & ACF_PRESENT);
	srm_pri_exit_hold_step(s.pri_hold, ready, ready && s.pripyat,
		present && srm_pri_exit_box_contains(Word(s.a[AW_POSITION]), Word(s.a[AW_POSITION + 1]), Word(s.a[AW_POSITION + 2])),
		(s.bits & TFS_SUSPENDED) != 0);
	s.open_amount = 0;
	// The take began between two timer frames: HEAD holds the values of the one before, so the stretch up to the first
	// FRAME is still to be counted.
	if (!s.have_f && s.head_qpc) {
		if (ready && frequency && !s.load_gap && !(f.dt > kSyncLower && f.dt < kSyncUpper) &&
			!(s.stutter_ms && f.time_delta >= s.stutter_ms) && (s.bits & (TFS_RUNNING | TFS_FINISHED | TFS_SUSPENDED)) == TFS_RUNNING &&
			f.qpc > s.head_qpc && f.qpc - s.head_qpc < frequency)
			s.igt += f.qpc - s.head_qpc;
		s.head_qpc = 0;
	}
	if (s.have_f) {
		const SFrame& p = s.f;
		const bool open =
			(ready || (!(f.flags & FRF_MENU) && !(p.flags & FRF_LEVEL_READY))) &&
			(!s.have_title || uint32_t(f.frame - s.title_frame) > 2) &&
			!(f.dt > kSyncLower && f.dt < kSyncUpper) &&
			!s.box &&
			!(!(f.flags & FRF_PAUSED) && f.dt <= kEpsS && f.time_global == p.time_global) &&
			!(s.stutter_ms && f.time_delta >= s.stutter_ms) &&
			!s.pri_hold;
		if (open && !s.load_gap && frequency) {
			uint64_t amount = 0;
			if (p.flags & FRF_DRIVEN_BRANCH)		// one lockstep tick: the game time of it, not the wall time
				amount = uint64_t(p.time_delta) * frequency / 1000;
			else if (f.qpc > p.qpc && f.qpc - p.qpc < (1ull << 50))
				amount = f.qpc - p.qpc;
			s.open_amount = amount;
			if ((s.bits & (TFS_RUNNING | TFS_FINISHED | TFS_SUSPENDED)) == TFS_RUNNING && amount) {
				s.igt += amount;
				// Points of other runs lie between only where records are stale: a few are passed over.
				for (uint32_t i = s.clock; i < nclock && i - s.clock < 64; ++i) {
					if (clock[i].run != s.run)
						continue;
					if (!clock[i].setback && s.igt > clock[i].igt)
						s.igt = clock[i].igt;
					break;
				}
			}
		}
	}
	s.f = f;
	s.have_f = true;
	s.load_gap = false;
	s.pending = ready && f.dt > kEpsS;
}

void COverlayTrack::SImpl::Actor(SReplay& s, const SActor& a) const
{
	if (a.slow) {
		s.zoom = a.zoom;
		s.dialog = a.dialog;
		s.item = a.item;
		return;
	}
	memcpy(s.a, a.word, sizeof(s.a));
	s.have_a = true;
	s.a_old = false;
	if (!(s.a[AW_FLAGS] & ACF_PRESENT)) {
		s.speed.Reset();
		s.pending = false;
	} else {
		for (uint32_t i = 0; i < s.nowed; ++i)
			Step(s.speed, s.a, s.owed[i]);
	}
	s.nowed = 0;
}

void COverlayTrack::SImpl::Event(SReplay& s, const SEvt& e) const
{
	switch (e.kind) {
	case EV_QUICKLOAD:
	case EV_KERNEL:
	case EV_LEVEL: {
		s.speed.Reset();
		s.pending = false;
		s.nowed = 0;
		s.box = false;
		// The live timer drops the Pripyat exit hold at once (PriExitHoldDrop), and the last position is not of the
		// world that comes now.
		s.pri_hold = false;
		s.a_old = true;
		if (e.kind != EV_LEVEL)
			return;
		s.level = e.arg;
		uint32_t kind = 0;
		const char* name = names->DictString(e.arg, &kind);
		s.pripyat = name && kind == DK_LEVEL && !_stricmp(name, "l11_pripyat");
		return;
	}
	case EV_LOADTITLE:
		s.title_frame = s.f.frame;
		s.have_title = true;
		s.load_gap = true;
		return;
	case EV_BOX_SHOW:
		s.box = true;
		return;
	case EV_BOX_HIDE:
		s.box = false;
		return;
	case EV_LOST:
		s.lost = true;
		return;
	case EV_STATE: {
		if (!s.level && e.arg) {
			s.level = e.arg;
			uint32_t kind = 0;
			const char* name = names->DictString(e.arg, &kind);
			s.pripyat = name && kind == DK_LEVEL && !_stricmp(name, "l11_pripyat");
		}
		s.stutter_ms = e.stutter_ms;
		if (e.split_count)
			s.split_count = e.split_count;
		// The state is taken only where no event tells it: at the start without HEAD 13, after a lost START, and
		// after lost records (D3).
		const bool start = !s.timer_seen && (!s.started || (!(s.bits & (TFS_RUNNING | TFS_FINISHED)) && e.run));
		if (!start && !s.lost)
			return;
		s.started = true;
		s.lost = false;
		s.bits = e.state;
		if (!(e.state & (TFS_RUNNING | TFS_FINISHED))) {
			s.done = 0;
			s.run = 0;
			s.igt = 0;
			s.show_total = false;
			return;
		}
		if (e.run && e.run != s.run) {
			s.run = e.run;
			s.zero = e.zero;
			s.done = 0;
			s.igt = e.igt;
		}
		if (e.split_index + 1 >= 0 && uint32_t(e.split_index + 1) < s.done)
			s.done = uint32_t(e.split_index + 1);
		TakeSplits(s, e.split_index, e.igt, e.map);
		if (e.state & TFS_FINISHED) {
			s.rta_fixed = e.rta;
			s.finished = e.igt;
			s.show_total = true;
		}
		return;
	}
	case EV_TIMER:
		break;
	default:
		return;
	}

	s.timer_seen = s.started = true;
	s.stutter_ms = e.stutter_ms;
	if (e.sub == TIMER_RESET || e.sub == TIMER_CONFIG_RELOAD) {
		// The facts are those from before (D3): behind the record the timer is armed and empty.
		if (e.sub == TIMER_CONFIG_RELOAD && s.config + 1 < kMaxConfigs)
			++s.config;
		s.bits = TFS_ARMED | (s.bits & TFS_SUSPENDED);
		s.run = s.done = 0;
		s.igt = s.rta_fixed = s.finished = 0;
		s.show_total = false;
		return;
	}
	if (e.split_count)
		s.split_count = e.split_count;
	if (e.sub == TIMER_START) {
		s.bits = e.state | TFS_RUNNING;
		s.run = e.run;
		s.zero = e.zero;
		s.done = 0;
		s.rta_fixed = s.finished = 0;
		s.show_total = false;
		// An automatic start is made in a timer frame and takes that frame's credit; a manual one gets none.
		s.igt = e.start_reason >= 2 ? s.open_amount : 0;
		// A manual one counts from its own zero on, not from the FRAME in front of it.
		if (e.start_reason == 1 && e.run && frequency && s.have_f) {
			const uint64_t zero_qpc = head.qpc0 + uint64_t(e.zero);
			if (zero_qpc > s.f.qpc)
				s.f.qpc = zero_qpc;
		}
		return;
	}
	if (e.run && e.run != s.run) {			// the START of this run was lost
		s.run = e.run;
		s.zero = e.zero;
		s.done = 0;
		s.bits = e.state;
		s.igt = e.igt;
	}
	switch (e.sub) {
	case TIMER_SPLIT:
	case TIMER_SKIP: {
		if (e.split_index < 0 || e.split_index >= kOverlayMaxSplits)
			return;
		const uint32_t i = uint32_t(e.split_index);
		for (uint32_t k = s.done; k < i; ++k)
			Unknown(s.split[k]);
		s.split[i].state = e.sub == TIMER_SKIP ? SPS_SKIPPED : SPS_DONE;
		s.split[i].known = true;
		s.split[i].run_ticks = e.igt;
		s.done = i + 1;
		return;
	}
	case TIMER_UNDO:
		if (s.done)
			--s.done;
		s.show_total = false;
		return;
	case TIMER_FINISH:
		s.bits = TFS_FINISHED | (s.bits & TFS_SUSPENDED);
		s.rta_fixed = e.rta;
		s.igt = s.finished = e.igt;
		s.show_total = true;
		return;
	case TIMER_IGT_SETBACK:
		s.igt = e.igt;
		return;
	}
}

// Every record at or before limit: of the decoded group, of the events and of the clock points, in time order; at
// equal times in the order frame, actor, event, clock point.
void COverlayTrack::SImpl::Run(SReplay& s, const SGroupData& g, uint64_t limit) const
{
	for (;;) {
		const uint64_t tf = s.fi < g.nf ? g.f[s.fi].t : kNever;
		const uint64_t ta = s.ai < g.na ? g.a[s.ai].t : kNever;
		const uint64_t te = s.ev < nev ? ev[s.ev].t : kNever;
		const uint64_t tc = s.clock < nclock ? clock[s.clock].t : kNever;
		uint64_t t = tf;
		if (ta < t)
			t = ta;
		if (te < t)
			t = te;
		if (tc < t)
			t = tc;
		if (t > limit || t == kNever)
			return;
		if (t == tf)
			Frame(s, g.f[s.fi++]);
		else if (t == ta)
			Actor(s, g.a[s.ai++]);
		else if (t == te)
			Event(s, ev[s.ev++]);
		else {
			const SClock& c = clock[s.clock++];
			if (c.run == s.run && !c.setback && (s.bits & (TFS_RUNNING | TFS_FINISHED)))
				s.igt = c.igt;
		}
	}
}

// Brings 'cur' to the state at t_us.
bool COverlayTrack::SImpl::Seek(uint64_t t_us)
{
	if (!built)
		return false;
	if (t_us > cut)
		t_us = cut;
	uint32_t lo = 0, hi = groups;
	while (lo < hi) {
		const uint32_t mid = lo + (hi - lo) / 2;
		if (GroupStart(mid) <= t_us)
			lo = mid + 1;
		else
			hi = mid;
	}
	const uint32_t g = lo ? lo - 1 : 0;
	if (!groups) {
		Init(cur);
		const SGroupData none = SGroupData();
		Run(cur, none, t_us);
		return true;
	}
	const uint32_t from = g / stride * stride;
	if (!cur_valid || t_us < cur_t || cur_group > g || cur_group < from) {
		cur = ck[g / stride];
		cur_group = from;
	}
	while (cur_group < g) {
		Run(cur, Load(cur_group), GroupStart(cur_group + 1) - 1);
		++cur_group;
		cur.fi = cur.ai = 0;
	}
	Run(cur, Load(g), t_us);
	cur_t = t_us;
	cur_valid = true;
	return true;
}

void COverlayTrack::SImpl::State(uint64_t t_us, SOverlayState& out)
{
	const SReplay& s = cur;
	memset(&out, 0, sizeof(out));
	out.frequency = frequency;
	out.split_count = s.split_count;

	// The actor.
	const bool ready = s.have_f && (s.f.flags & FRF_LEVEL_READY);
	const bool present = ready && s.have_a && (s.a[AW_FLAGS] & ACF_PRESENT);
	out.level = out.actor = present;
	out.zoom = s.zoom;
	out.dialog = s.dialog;
	out.active_item = s.item;
	if (present) {
		for (int i = 0; i < 3; ++i)
			out.position[i] = Word(s.a[AW_POSITION + i]);
		out.yaw = OverlayDegrees(Word(s.a[AW_YAW]));
		out.pitch = OverlayDegrees(Word(s.a[AW_PITCH]));
		out.actor_flags = s.a[AW_FLAGS];
		out.real_state = s.a[AW_REAL_STATE];
		uint32_t kind = 0;
		const char* name = names->DictString(s.level, &kind);
		out.level_name = name && kind == DK_LEVEL ? name : NULL;
		SSpeedModel speed = s.speed;
		if (s.nowed || s.pending) {		// the updates whose actor record lies ahead
			uint32_t word[kActorWords];
			if (!NextActor(s, word))
				memcpy(word, s.a, sizeof(word));
			for (uint32_t i = 0; i < s.nowed; ++i)
				Step(speed, word, s.owed[i]);
			if (s.pending)
				Step(speed, word, s.f.dt);
		}
		for (int i = 0; i < SL_COUNT; ++i)
			out.speed[i] = speed.Value(ESpeedLine(i));
	}

	// The timer.
	out.timer_state = s.bits;
	const int64_t now = Ticks(UsToTicks(t_us, frequency));
	if (s.bits & TFS_FINISHED) {
		out.rta_ticks = s.rta_fixed;
	} else if (s.bits & TFS_RUNNING) {
		out.rta_ticks = now > s.zero ? uint64_t(now - s.zero) : 0;
		out.counting = !(s.bits & TFS_SUSPENDED);
	} else {
		// An automatic start counts from its zero on, before the record of it (D2): the whole first load.
		const uint32_t next = s.ev < nev ? ev[s.ev].next_start : kNoIndex;
		if (frequency && next != kNoIndex && ev[next].zero <= now) {
			out.rta_ticks = uint64_t(now - ev[next].zero);
			out.counting = !(s.bits & TFS_SUSPENDED);
		}
		return;
	}
	out.show_total = s.show_total;
	out.igt_ticks = s.igt;
	out.finished_ticks = s.finished;
	out.done = s.done;
	memcpy(out.split, s.split, s.done * sizeof(SOverlaySplit));
	out.map_ticks = s.igt;
	if (s.done && s.split[s.done - 1].known)
		out.map_ticks = s.igt > s.split[s.done - 1].run_ticks ? s.igt - s.split[s.done - 1].run_ticks : 0;
	// Without a clock the events still tell what the timer did; only its times are unknown (D25).
	if (!frequency) {
		out.rta_ticks = out.igt_ticks = out.map_ticks = out.finished_ticks = 0;
		for (uint32_t i = 0; i < out.done; ++i) {
			out.split[i].known = false;
			out.split[i].run_ticks = 0;
		}
	}
}

// The split table of every configuration from the recorded panels, and the fonts of the take (D6, D9).
void COverlayTrack::SImpl::Panels(volatile long* cancel)
{
	// Which of the three overlays was ever on: without one there is nothing of it to look for in the whole take.
	bool known = false, timer_on = false, any_on = false;
	for (uint32_t i = 0; i < ncvar; ++i) {
		const char* n = cvar_name[cvar[i].name];
		const bool timer = !strcmp(n, "srm_timer");
		if (!timer && strcmp(n, "srm_speedometer") && strcmp(n, "srm_show_position"))
			continue;
		known = true;
		if (IsOn(cvar[i].value)) {
			any_on = true;
			timer_on |= timer;
		}
	}
	bool need_title = !known || timer_on;
	const bool need_font = !known || any_on;

	uint32_t title_font = 0, title_texture = 0;		// of group 14, the second rule
	bool have_title_font = false;
	uint32_t target = 0, panels = 0;
	const auto NextTarget = [&]() {
		while (target < nev && !(ev[target].kind == EV_TIMER && need_title))
			++target;
	};
	NextTarget();

	CListWalker walker(*src);
	walker.SeekKey(0);
	uint64_t t;
	S2DList list;
	SPanelText* panel = (SPanelText*)malloc(sizeof(SPanelText));
	bool title_seen = false;
	while (panel && !Cancelled(cancel) && walker.Next(t, list)) {
		bool titled = false;
		for (uint32_t i = 0; i < list.count; ++i) {
			const S2DCmd& c = list.cmd[i];
			if (c.prim != kPanelPrimText)
				continue;
			const int which = c.group >= 11 && c.group <= 13 ? 0 : c.group == 3 ? 1 : -1;
			if (which >= 0 && !have_font[which]) {
				font[which] = c.font;
				texture[which] = c.texture;
				have_font[which] = true;
			}
			if (c.group == 14 && !have_title_font) {
				title_font = c.font;
				title_texture = c.texture;
				have_title_font = true;
			}
			if (need_title && c.group == 11 && !strncmp(c.text, kOverlayTitle, sizeof(c.text)))
				titled = true;
		}
		const bool behind = target < nev && t > ev[target].t;
		if (titled && panels < kMaxPanels && (!title_seen || behind) && ReadPanel(list, *panel)) {
			title_seen = true;
			++panels;
			if (Seek(t)) {
				const char* absolute = CvarText(t, "srm_timer_splits_absolute");
				MergePanel(*panel, cur.done, absolute && IsOn(absolute), cur.split, frequency, table[cur.config], seen[cur.config]);
			}
		}
		if (behind) {
			while (target < nev && ev[target].t < t) {
				++target;
				NextTarget();
			}
		}
		if (panels >= kMaxPanels)
			need_title = false;
		const bool title_done = !need_title || (title_seen && target >= nev);
		const bool font_done = have_font[0] || (!need_font && have_title_font);
		if (title_done && font_done)
			break;
		// Nothing is left to find before the next event: go on at its key group.
		if (need_title && title_seen && target < nev && have_font[0] && walker.Behind(ev[target].t))
			walker.SeekKey(ev[target].t);
	}
	free(panel);
	if (!have_font[0] && have_title_font) {
		font[0] = title_font;
		texture[0] = title_texture;
		have_font[0] = true;
	}
}

COverlayTrack::COverlayTrack() : m(NULL) {}
COverlayTrack::~COverlayTrack() { Clear(); }

void COverlayTrack::Clear()
{
	if (!m)
		return;
	free(m->ev);
	free(m->clock);
	free(m->cvar);
	free(m->end);
	free(m->ck);
	free(m->table);
	free(m->seen);
	for (int i = 0; i < 2; ++i) {
		free(m->cache[i].f);
		free(m->cache[i].a);
	}
	delete m;
	m = NULL;
}

bool COverlayTrack::Built() const { return m && m->built; }
uint64_t COverlayTrack::Memory() const { return m ? m->memory : 0; }

// An array that was filled up to 'used' is given back the rest.
template <class T> static void Shrink(T*& p, uint32_t used, uint32_t cap, uint64_t& memory)
{
	void* q = realloc(p, (used ? used : 1) * sizeof(T));
	if (q) {
		p = (T*)q;
		memory -= uint64_t(cap - (used ? used : 1)) * sizeof(T);
	}
}

uint32_t COverlayTrack::Build(const SOverlayHead& head, IIntervalSource& src, const IOverlayNames& names,
                              volatile long* cancel)
{
	Clear();
	m = new SImpl();		// zeroes every member
	m->src = &src;
	m->names = &names;
	m->head = head;
	m->frequency = head.frequency >= 1000 && head.frequency <= 10000000000ull ? head.frequency : 0;
	m->cut = src.CutUs();
	m->groups = src.Groups();
	m->stride = m->groups > kMaxCheckpoints ? (m->groups + kMaxCheckpoints - 1) / kMaxCheckpoints : 1;
	m->nck = m->groups ? (m->groups - 1) / m->stride + 1 : 1;
	m->memory = sizeof(SImpl);

	m->ev = (SEvt*)m->Alloc(kMaxEvents * sizeof(SEvt));
	m->clock = (SClock*)m->Alloc(kMaxClocks * sizeof(SClock));
	m->cvar = (SCvarChange*)m->Alloc(kMaxCvars * sizeof(SCvarChange));
	m->table = (STimerTable*)m->Alloc(kMaxConfigs * sizeof(STimerTable));
	m->seen = (uint8_t(*)[kOverlayMaxSplits])m->Alloc(kMaxConfigs * kOverlayMaxSplits);
	bool ok = m->ev && m->clock && m->cvar && m->table && m->seen;
	for (int i = 0; i < 2; ++i) {
		m->cache[i].group = kNoIndex;
		m->cache[i].f = (SFrame*)m->Alloc(kGroupFrames * sizeof(SFrame));
		m->cache[i].a = (SActor*)m->Alloc(kGroupActors * sizeof(SActor));
		ok = ok && m->cache[i].f && m->cache[i].a;
	}
	uint32_t result = RO_LIMIT;
	if (ok && !m->Collect(cancel))
		result = RO_IO, ok = false;
	ok = ok && m->Runs();
	if (ok) {
		Shrink(m->ev, m->nev, kMaxEvents, m->memory);
		Shrink(m->clock, m->nclock, kMaxClocks, m->memory);
		Shrink(m->cvar, m->ncvar, kMaxCvars, m->memory);
		m->ck = (SReplay*)m->Alloc(m->nck * sizeof(SReplay));
		ok = m->ck != NULL;
	}
	if (ok) {
		SReplay s;
		m->Init(s);
		if (!m->groups)
			m->ck[0] = s;
		for (uint32_t g = 0; g < m->groups; ++g) {
			if (Cancelled(cancel)) {
				result = RO_IO, ok = false;
				break;
			}
			if (g % m->stride == 0)
				m->ck[g / m->stride] = s;
			if (g + 1 < m->groups) {
				m->Run(s, m->Load(g), m->GroupStart(g + 1) - 1);
				s.fi = s.ai = 0;
			}
		}
	}
	if (ok) {
		m->built = true;
		m->Panels(cancel);
		if (Cancelled(cancel))
			result = RO_IO, ok = false;
	}
	if (!ok) {
		Clear();
		return result;
	}
	return RO_OK;
}

bool COverlayTrack::At(uint64_t t_us, SOverlayState& out)
{
	if (!m || !m->Seek(t_us)) {
		memset(&out, 0, sizeof(out));
		return false;
	}
	m->State(t_us > m->cut ? m->cut : t_us, out);
	return true;
}

bool COverlayTrack::Cvar(uint64_t t_us, const char* name, char* out, uint32_t cap) const
{
	if (!out || !cap)
		return false;
	out[0] = 0;
	const char* value = m && name ? m->CvarText(t_us, name) : NULL;
	if (!value)
		return false;
	uint32_t i = 0;
	for (; i + 1 < cap && value[i]; ++i)
		out[i] = value[i];
	out[i] = 0;
	return true;
}

bool COverlayTrack::Table(uint64_t t_us, const STimerTable& game, STimerTable& out)
{
	if (!m || !m->Seek(t_us)) {
		memset(&out, 0, sizeof(out));
		return false;
	}
	const uint32_t c = m->cur.config;
	out = m->table[c];
	const uint32_t count = m->cur.split_count > out.count ? m->cur.split_count : out.count;
	FillUnseen(out, count, game, m->seen[c]);
	return true;
}

bool COverlayTrack::Font(bool crosshair, uint32_t& font, uint32_t& texture) const
{
	const int i = crosshair ? 1 : 0;
	const bool have = m && m->have_font[i];
	font = have ? m->font[i] : 0;
	texture = have ? m->texture[i] : 0;
	return have;
}

uint32_t COverlayTrack::RunEnds() const { return m ? m->nend : 0; }

bool COverlayTrack::RunEndEvent(uint32_t i, uint64_t& event_us, uint64_t& taken_us) const
{
	if (i >= RunEnds())
		return false;
	event_us = m->end[i].event_us;
	taken_us = m->end[i].taken_us;
	return true;
}

}	// namespace srmd

#pragma warning(pop)
