// The key interval decoder and the scene at one instant (SrmReaderInterval.h; design C.7.10, E.6, E.6a, E.12, G.4).
//
// Decoding reads three ranges of groups of one epoch: the history before the key group (wallmarks of 300 s and bullets
// of 4 s from FX, bolts of 10 s from ENV: events in no key group, E.6), the groups of the interval, and the next key
// group, of which only the first sample of every interpolated track is taken. Only the payloads of blocks that a
// range reads are asked for. Records go into per-kind lists tagged with their track; at the end the lists are put
// into track order, so every track's samples are contiguous and in time order, and the lists are freed.

#include "SrmReaderInterval.h"
#include "SrmPaceMap.h"
#include "../format/SrmContainer.h"
#include "../format/SrmIndex.h"

#include <math.h>
#include <new>
#include <stdlib.h>
#include <string.h>

namespace srmd {

namespace {

const uint64_t kNoEnd = UINT64_MAX;
const uint32_t kNone = UINT32_MAX;
const uint32_t kMaxTracks = 1u << 16;		// tracks of one kind in one interval, spawned and gone included

// --- memory --------------------------------------------------------------------------------

struct SBudget
{
	uint64_t used, limit;
	bool over;
};

// A growing array whose capacity counts against the interval's budget. Freed at the start of every decoding, so a
// result never depends on what the object decoded before.
template <class T> struct TArr
{
	T* p;
	uint32_t n, cap;

	bool Grow(SBudget& b, uint64_t need)
	{
		if (need <= cap)
			return true;
		if (b.over)
			return false;
		uint64_t c = cap ? uint64_t(cap) * 2 : 32;
		if (c < need)
			c = need;
		const uint64_t add = (c - cap) * sizeof(T);
		if (c > (0x7FFFFFFFu / sizeof(T)) || b.used + add > b.limit) {
			b.over = true;
			return false;
		}
		void* q = realloc(p, size_t(c * sizeof(T)));
		if (!q) {
			b.over = true;
			return false;
		}
		p = (T*)q;
		b.used += add;
		cap = (uint32_t)c;
		return true;
	}
	bool Push(SBudget& b, const T& v)
	{
		if (!Grow(b, uint64_t(n) + 1))
			return false;
		p[n++] = v;
		return true;
	}
	// Room for exactly 'need' items in an empty array: the final arrays are never larger than the lists they come
	// from, so the interval holds no more after its last step than before it.
	bool Exact(SBudget& b, uint64_t need)
	{
		if (need <= cap)
			return true;
		if (need > (0x7FFFFFFFu / sizeof(T)) || b.used + (need - cap) * sizeof(T) > b.limit) {
			b.over = true;
			return false;
		}
		void* q = realloc(p, size_t(need * sizeof(T)));
		if (!q) {
			b.over = true;
			return false;
		}
		p = (T*)q;
		b.used += (need - cap) * sizeof(T);
		cap = (uint32_t)need;
		return true;
	}
	// Frees the array and gives its bytes back to the budget.
	void Release(SBudget& b)
	{
		b.used -= uint64_t(cap) * sizeof(T);
		Free();
	}
	void Free()
	{
		free(p);
		p = nullptr;
		n = cap = 0;
	}
};

template <class T> struct TRaw { uint32_t track; T v; };

// id -> track, sorted by id.
struct SIdIx { uint32_t id, ix; };

uint32_t FindId(const TArr<SIdIx>& m, uint32_t id)
{
	uint32_t lo = 0, hi = m.n;
	while (lo < hi) {
		const uint32_t mid = lo + (hi - lo) / 2;
		if (m.p[mid].id < id)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo < m.n && m.p[lo].id == id ? m.p[lo].ix : kNone;
}

bool InsertId(SBudget& b, TArr<SIdIx>& m, uint32_t id, uint32_t ix)
{
	if (!m.Grow(b, uint64_t(m.n) + 1))
		return false;
	uint32_t at = m.n;
	while (at > 0 && m.p[at - 1].id > id)
		--at;
	memmove(m.p + at + 1, m.p + at, (m.n - at) * sizeof(SIdIx));
	m.p[at].id = id;
	m.p[at].ix = ix;
	++m.n;
	return true;
}

// --- maths ---------------------------------------------------------------------------------

void Unpack(uint64_t packed, int bits, float out[4]) { QuatUnpack(packed, bits, out); }

float Lerp(float a, float b, float f) { return a + (b - a) * f; }

// Shortest-path slerp; nlerp where the angle is small.
void Slerp(const float a[4], const float b_in[4], float f, float out[4])
{
	float b[4] = { b_in[0], b_in[1], b_in[2], b_in[3] };
	float d = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
	if (d < 0.f) {
		d = -d;
		for (int i = 0; i < 4; ++i)
			b[i] = -b[i];
	}
	float ka, kb;
	if (d > 0.9995f) {
		ka = 1.f - f;
		kb = f;
	}
	else {
		const float th = acosf(d), s = sinf(th);
		ka = sinf((1.f - f) * th) / s;
		kb = sinf(f * th) / s;
	}
	float len = 0.f;
	for (int i = 0; i < 4; ++i) {
		out[i] = a[i] * ka + b[i] * kb;
		len += out[i] * out[i];
	}
	len = sqrtf(len);
	if (len > 0.f)
		for (int i = 0; i < 4; ++i)
			out[i] /= len;
}

// Fraction of t between two sample times; times of one interval differ by far less than 2^24 us, so the float is exact.
float Fraction(uint64_t a, uint64_t b, uint64_t t)
{
	if (b <= a || t <= a)
		return 0.f;
	if (t >= b)
		return 1.f;
	return (float)(int64_t)(t - a) / (float)(int64_t)(b - a);
}

// As Fraction between two samples of lights or the post-process, which were written because a value had changed. Their
// stamps are not those of the world ticks: after a rest they move in the last kTurnUs before b.
float ChangeFraction(uint64_t a, uint64_t b, uint64_t t)
{
	return Fraction(b > a && b - a > kRestUs ? b - kTurnUs : a, b, t);
}

// When a change of a puppet from its record at a to the one at b begins: at the last world tick before b, which found it
// as it was at a, at the earliest at a.
uint64_t MoveBegin(const SSrmInterval& iv, uint64_t a, uint64_t b)
{
	uint32_t lo = 0, hi = iv.ticks;
	while (lo < hi) {
		const uint32_t mid = lo + (hi - lo) / 2;
		if (iv.tick_us[mid] < b)
			lo = mid + 1;
		else
			hi = mid;
	}
	const uint64_t begin = lo && iv.tick_us[lo - 1] > a ? iv.tick_us[lo - 1] : a;
	return b > begin && b - begin > kQuietUs ? b - kTurnUs : begin;
}

// The same for the look. The recorder asks for it together with the animations, and only at a tick that finds these
// moved on: a tick without a record of them says nothing about the look.
uint64_t LookBegin(const SSrmInterval& iv, const SSrmPuppetTrack& p, uint64_t a, uint64_t b)
{
	if (!p.blend_count || p.blend_first > iv.blend_states || p.blend_count > iv.blend_states - p.blend_first)
		return MoveBegin(iv, a, b);
	const SSrmBlendState* s = iv.blend_state + p.blend_first;
	uint32_t k = p.blend_count;
	while (k > 0 && s[k - 1].t_us >= b)
		--k;
	const uint64_t begin = k && s[k - 1].t_us > a ? s[k - 1].t_us : a;
	return b > begin && b - begin > kQuietUs ? b - kTurnUs : begin;
}

// The last item at or before t of a list in time order: index + 1, 0 for none.
template <class T> uint32_t UpTo(const T* s, uint32_t n, uint64_t t)
{
	uint32_t lo = 0, hi = n;
	while (lo < hi) {
		const uint32_t mid = lo + (hi - lo) / 2;
		if (s[mid].t_us <= t)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo;
}

bool PositionOk(const float* p, int n)
{
	for (int i = 0; i < n; ++i)
		if (!(p[i] >= -float(kMaxPosition) && p[i] <= float(kMaxPosition)))
			return false;
	return true;
}

}	// namespace

// ---------------------------------------------------------------------------------------------
// The decoder's state
// ---------------------------------------------------------------------------------------------

struct CReaderInterval::SImpl
{
	enum EMode { M_HISTORY, M_MAIN, M_AFTER };

	// What a track needs while decoding.
	struct SPupTemp
	{
		uint32_t block;					// serial of the block of 'base'
		SWorldX base;
		uint32_t parent;				// id of the attachment's parent, 0: none
		uint32_t kids, kids_with_kids;	// live children, and those of them that have live children (E.12 depth)
		bool has_state;					// blends: a BLENDS came before
		int64_t u;
		uint32_t bl_first, bl_count;	// blends of the last state
		int64_t u_last;					// of the last state pushed (for the sample after the end)
		uint64_t t_last;				// its time
		bool after_x, after_blend, after_bone, after_spins;
	};
	// The last records of one puppet before the key group; 0: none within the reach.
	struct SPast { uint64_t x, blends, spins, bones; };
	struct SHudX { uint32_t group; uint32_t carried; SSrmXSample s; };
	struct SVoiceTemp { SSrmVoiceEvent last; };

	SBudget budget;
	uint32_t refused;

	// Puppets
	TArr<SSrmPuppetTrack> pup;
	TArr<SPupTemp> pup_tmp;
	TArr<SIdIx> pup_ids;
	uint32_t pup_live;
	TArr<TRaw<SSrmXSample> > rx;
	TArr<TRaw<SSrmBlendState> > rstate;
	TArr<SBlendState> blends;
	TArr<TRaw<SSrmBoneSample> > rbone;
	TArr<SSrmBone> bones;
	TArr<TRaw<SSrmPuppetEvent> > revent;
	TArr<uint64_t> masks;
	TArr<SSrmPose> poses;
	TArr<SSrmSpinList> spin_lists;
	TArr<SSrmSpin> spins;
	TArr<SAttachment> attaches;
	TArr<uint32_t> visuals;
	TArr<uint64_t> ticks;
	bool after_tick;
	uint32_t block_serial;

	// What a key group repeats was found at the last tick before it (or earlier), not at the key group's own time.
	TArr<SIdIx> past_ids;
	TArr<SPast> past;
	TArr<SIdIx> past_light_ids;
	TArr<uint64_t> past_light;
	SSrmXSample past_hudx;
	uint32_t past_hudx_group, past_hud_visual;
	bool have_past_hudx;
	uint64_t past_tick, past_pp;		// 0: none
	uint64_t past_from;					// where the reading of them began; kNoEnd: nothing stands before the key group
	// The key section of the group being read: the records at its first stamp, per stream.
	bool group_key;
	uint64_t key_world, key_env, key_cam;
	uint32_t key_puppet;				// whose state the section is giving, 0: none

	// Lights
	TArr<SSrmLightTrack> light;
	TArr<SIdIx> light_ids;
	TArr<uint8_t> light_after;
	uint32_t light_live;
	TArr<TRaw<SSrmLightSample> > rlight;

	// Effects, bullets, wallmarks
	TArr<SSrmEffectTrack> fx;
	TArr<SIdIx> fx_ids;
	uint32_t fx_live;
	TArr<TRaw<SSrmEffectEvent> > rfx;
	TArr<SSrmParent> parents;
	TArr<SSrmBullet> bullets;
	TArr<SIdIx> bullet_ids;
	uint32_t bullets_live;
	TArr<SSrmWallmark> wallmarks;
	TArr<uint32_t> wall_group;		// the group each wallmark came from (the next interval may take them, C4)
	TArr<uint64_t> wall_t;			// their file times when the view is paced; incomplete: the next interval reads anew
	bool paced;						// the view's times went through a W

	// Voices
	TArr<SSrmVoiceTrack> voice;
	TArr<SVoiceTemp> voice_tmp;
	TArr<SIdIx> voice_ids;
	uint32_t voice_live;
	TArr<TRaw<SSrmVoiceEvent> > rvoice;
	TArr<SSrmSndGlobals> globals;

	// HUD, PP, weather, bolts
	TArr<SSrmHudSet> hud_set;
	TArr<SHudX> rhudx;
	TArr<SSrmBlendState> hud_state;
	SPupTemp hud_tmp;
	bool after_hudx, after_pp;
	bool have_after_carried;
	TArr<SSrmPpSample> pp;
	TArr<SSrmWeather> weather;
	TArr<SSrmBolt> bolts;

	// Final arrays
	TArr<SSrmPuppetTrack> f_pup;
	TArr<SSrmXSample> f_x;
	TArr<SSrmBlendState> f_state;
	TArr<SSrmBoneSample> f_bone;
	TArr<SSrmPuppetEvent> f_event;
	TArr<SSrmLightTrack> f_light;
	TArr<SSrmLightSample> f_light_sample;
	TArr<SSrmEffectTrack> f_fx;
	TArr<SSrmEffectEvent> f_fx_event;
	TArr<SSrmVoiceTrack> f_voice;
	TArr<SSrmVoiceEvent> f_voice_event;
	TArr<SSrmXSample> f_hudx;
	TArr<uint32_t> perm, counts;

	// The stream of the decoding
	IIntervalSource* src;
	uint32_t epoch;
	uint64_t t0, t1, cut;
	bool lost_world, lost_env, lost_fx, lost_snd, lost_cam;
	// The group being read and, in the history, which of its streams: FX (wallmarks, and bullets when 'hist_bullets'),
	// ENV (bolts).
	uint32_t group;
	uint16_t group_streams;
	bool hist_fx, hist_bullets, hist_env, hist_past;
	// dwTimeGlobal of the frame of the last blend record's time.
	int64_t end_us;						// of the first frame seen behind t1; INT64_MAX: none yet
	uint64_t frame_t;
	int64_t frame_us;
	bool have_frame;

	SImpl() { memset(this, 0, sizeof *this); }

	template <class F> void ForAll(F f)
	{
		f(pup); f(pup_tmp); f(pup_ids); f(rx); f(rstate); f(blends); f(rbone); f(bones); f(revent); f(masks); f(poses);
		f(spin_lists); f(spins); f(attaches); f(visuals); f(ticks); f(past_ids); f(past);
		f(past_light_ids); f(past_light); f(light); f(light_ids); f(light_after); f(rlight); f(fx);
		f(fx_ids); f(rfx); f(parents); f(bullets); f(bullet_ids); f(wallmarks); f(wall_group); f(wall_t); f(voice); f(voice_tmp);
		f(voice_ids);
		f(rvoice); f(globals); f(hud_set); f(rhudx); f(hud_state); f(pp); f(weather); f(bolts); f(f_pup); f(f_x);
		f(f_state); f(f_bone); f(f_event); f(f_light); f(f_light_sample); f(f_fx); f(f_fx_event); f(f_voice);
		f(f_voice_event); f(f_hudx); f(perm); f(counts);
	}
	struct SFree { template <class A> void operator()(A& a) const { a.Free(); } };
	void FreeAll() { ForAll(SFree()); }

	void Start(uint32_t limit)
	{
		FreeAll();
		budget.used = 0;
		budget.limit = limit;
		budget.over = false;
		refused = 0;
		pup_live = light_live = fx_live = bullets_live = voice_live = 0;
		block_serial = 0;
		memset(&hud_tmp, 0, sizeof hud_tmp);
		after_hudx = after_pp = have_after_carried = after_tick = false;
		lost_world = lost_env = lost_fx = lost_snd = lost_cam = false;
		group = 0;
		group_streams = 0;
		hist_fx = hist_bullets = hist_env = hist_past = false;
		have_past_hudx = false;
		past_hud_visual = kNone;		// the previous HUDSET can be older than the second of history
		past_tick = past_pp = 0;
		past_from = kNoEnd;
		group_key = false;
		key_world = key_env = key_cam = kNoEnd;
		key_puppet = 0;
		have_frame = false;
		end_us = INT64_MAX;
		paced = false;
	}
	// The arrays that only the decoding needs: freed once the final arrays are made, their bytes given back.
	struct SRelease
	{
		SBudget* b;
		template <class A> void operator()(A& a) const { a.Release(*b); }
	};
	template <class... A> void Release(A&... a)
	{
		SRelease r = { &budget };
		int dummy[] = { (r(a), 0)... };
		(void)dummy;
	}
	// U of a blend record (E.6a): the frame's dwTimeGlobal, asked once per record time.
	int64_t FrameUs(uint64_t t)
	{
		if (!have_frame || frame_t != t) {
			frame_t = t;
			frame_us = src->FrameGlobalMs(t) * 1000;
			have_frame = true;
		}
		return frame_us;
	}

	template <class T> bool Push(TArr<T>& a, const T& v) { return a.Push(budget, v); }
	template <class T> bool PushRaw(TArr<TRaw<T> >& a, uint32_t track, const T& v)
	{
		TRaw<T> r;
		r.track = track;
		r.v = v;
		return a.Push(budget, r);
	}
	bool Dict(uint32_t id, uint8_t kind, bool may_be_none) const
	{
		if (!id)
			return may_be_none;
		return src->DictKind(id) == kind;
	}

	// --- loss of a stream: it waits for the next key group (E.12) ---------------------------

	void LoseWorld(uint64_t t)
	{
		lost_world = true;
		for (uint32_t i = 0; i < pup.n; ++i)
			if (pup.p[i].t1_us == kNoEnd)
				pup.p[i].t1_us = t > pup.p[i].t0_us ? t : pup.p[i].t0_us;
		pup_live = 0;
	}
	void LoseEnv(uint64_t t)
	{
		lost_env = true;
		for (uint32_t i = 0; i < light.n; ++i)
			if (light.p[i].t1_us == kNoEnd)
				light.p[i].t1_us = t > light.p[i].t0_us ? t : light.p[i].t0_us;
		light_live = 0;
	}
	void LoseFx(uint64_t t)
	{
		lost_fx = true;
		for (uint32_t i = 0; i < fx.n; ++i)
			if (fx.p[i].t1_us == kNoEnd)
				fx.p[i].t1_us = t > fx.p[i].t0_us ? t : fx.p[i].t0_us;
		fx_live = 0;
		// Bullets too: their BULLETEND may have been in the lost block. The end is the flight position, no impact.
		for (uint32_t i = 0; i < bullets.n; ++i) {
			SSrmBullet& b = bullets.p[i];
			if (b.t1_us != kNoEnd)
				continue;
			b.t1_us = t > b.t0_us ? t : b.t0_us;
			const float s = (float)(int64_t)(b.t1_us - b.t0_us) * 0.000001f * b.speed;
			for (int k = 0; k < 3; ++k)
				b.end[k] = b.pos[k] + b.dir[k] * s;
		}
		bullets_live = 0;
	}
	void LoseSnd(uint64_t t)
	{
		lost_snd = true;
		for (uint32_t i = 0; i < voice.n; ++i)
			if (voice.p[i].t1_us == kNoEnd)
				voice.p[i].t1_us = t > voice.p[i].t0_us ? t : voice.p[i].t0_us;
		voice_live = 0;
	}
	void Lose(uint8_t type, uint64_t t)
	{
		switch (type) {
		case BT_WORLD: LoseWorld(t); break;
		case BT_ENV: LoseEnv(t); break;
		case BT_FX: LoseFx(t); break;
		case BT_SND: LoseSnd(t); break;
		case BT_CAM: lost_cam = true; hud_tmp.has_state = false; break;
		}
	}
	bool Lost(uint8_t type) const
	{
		switch (type) {
		case BT_WORLD: return lost_world;
		case BT_ENV: return lost_env;
		case BT_FX: return lost_fx;
		case BT_SND: return lost_snd;
		case BT_CAM: return lost_cam;
		}
		return true;
	}

	// --- what a key group repeats ------------------------------------------------------

	// Is this record of a key group the repeated state of a puppet? The section stands at one stamp, puppet by puppet,
	// each from its SPAWN to its X.
	bool RepeatsPuppet(uint64_t t, uint8_t type, uint32_t id)
	{
		if (!group_key)
			return false;
		if (key_world == kNoEnd)
			key_world = t;
		if (t != key_world)
			return false;
		if (type == WORLD_SPAWN)
			key_puppet = id;
		const bool same = id && id == key_puppet;
		if (type == WORLD_X)
			key_puppet = 0;
		return same;
	}
	bool AtKey(uint64_t& stamp, uint64_t t) const
	{
		if (group_key && stamp == kNoEnd)
			stamp = t;
		return group_key && t == stamp;
	}
	// The time of a repeated record: that of the record it repeats, or the begin of the reach when that is older.
	uint64_t Since(uint64_t found, uint64_t t) const
	{
		const uint64_t since = found ? found : past_from;
		return since < t ? since : t;
	}
	// A record of the second before the key group: only when it came. Its content is in the key group.
	void Past(uint8_t type, uint32_t id, uint64_t t)
	{
		if (!id || t > t0)
			return;
		past_tick = t;
		if (type != WORLD_X && type != WORLD_BLENDS && type != WORLD_TICK && type != WORLD_SPINS && type != WORLD_BONES)
			return;
		uint32_t ix = FindId(past_ids, id);
		if (ix == kNone) {
			const SPast none = { 0, 0, 0, 0 };
			ix = past.n;
			if (ix >= kMaxTracks || !past.Grow(budget, uint64_t(ix) + 1) || !InsertId(budget, past_ids, id, ix))
				return;
			Push(past, none);
		}
		SPast& p = past.p[ix];
		(type == WORLD_X ? p.x : type == WORLD_SPINS ? p.spins : type == WORLD_BONES ? p.bones : p.blends) = t;
	}
	uint64_t PuppetSince(uint32_t id, uint64_t SPast::*what, uint64_t t) const
	{
		const uint32_t ix = FindId(past_ids, id);
		return Since(ix == kNone ? 0 : past.p[ix].*what, t);
	}

	// Does a blend state, recorded at t behind the interval, stand at or behind the engine time of its end? That time lies
	// below the dwTimeGlobal of the next frame. A state is often older than its record: the first one may be too old.
	bool BehindEnd(int64_t u, uint64_t t)
	{
		if (end_us == INT64_MAX) {
			const int64_t e = FrameUs(t);
			if (e > src->FrameGlobalMs(t1) * 1000)
				end_us = e;
		}
		return u >= end_us;
	}

	// --- blends ------------------------------------------------------------------------

	// A state from a BLENDS or HUDB record; g: FrameUs of its time, since: when the state was found. False: refused.
	bool BlendsRecord(SPupTemp& tmp, const SBlendListView& v, uint64_t since, int64_t g, uint32_t track, bool hud)
	{
		SBlendState items[kMaxBlends];
		for (uint32_t i = 0; i < v.count; ++i)
			if (!Item(v, i, items[i]))
				return false;
		const uint32_t first = blends.n;
		for (uint32_t i = 0; i < v.count; ++i)
			if (!Push(blends, items[i]))
				return false;
		SSrmBlendState s;
		s.u_us = g - int64_t(v.age_ms) * 1000;
		s.first = first;
		s.count = v.count;
		s.full = 1;
		s.t_us = since;
		if (!(hud ? Push(hud_state, s) : PushRaw(rstate, track, s)))
			return false;
		tmp.has_state = true;
		tmp.u = s.u_us;
		tmp.bl_first = first;
		tmp.bl_count = v.count;
		tmp.u_last = s.u_us;
		tmp.t_last = since;
		return true;
	}
	// A state from a TICK or HUDT record: the state before stepped by the gap of U, then the clocks. False: refused;
	// the blends then wait for the next BLENDS.
	bool TickRecord(SPupTemp& tmp, const SBlendTickView& v, uint64_t t, int64_t g, uint32_t track, bool hud)
	{
		if (!tmp.has_state)
			return false;
		const int64_t u = g - int64_t(v.age_ms) * 1000;
		SBlendState items[kMaxBlends];
		int n = (int)tmp.bl_count;
		memcpy(items, blends.p + tmp.bl_first, n * sizeof(SBlendState));
		const int64_t gap = u - tmp.u;
		if (v.flags & BLL_RECORDER_CLOCK) {
			int kept = 0;
			for (int i = 0; i < n; ++i) {
				bool ended;
				SBlendState b = items[i];
				AdvanceBlend(b, gap, ended);
				if (!ended)
					items[kept++] = b;
			}
			n = kept;
		}
		else
			AdvanceBlends(items, n, gap);
		if (v.flags & BLL_CLOCKS) {
			if (v.count != n) {
				tmp.has_state = false;
				return false;
			}
			for (int i = 0; i < n; ++i) {
				SBlendClock c;
				if (!Item(v, (uint32_t)i, c)) {
					tmp.has_state = false;
					return false;
				}
				items[i].time_current = c.time_current;
				items[i].amount = c.amount;
			}
		}
		const uint32_t first = blends.n;
		for (int i = 0; i < n; ++i)
			if (!Push(blends, items[i]))
				return false;
		SSrmBlendState s;
		s.u_us = u;
		s.first = first;
		s.count = (uint32_t)n;
		s.full = 0;
		s.t_us = t;
		if (!(hud ? Push(hud_state, s) : PushRaw(rstate, track, s)))
			return false;
		tmp.u = u;
		tmp.bl_first = first;
		tmp.bl_count = (uint32_t)n;
		tmp.u_last = u;
		tmp.t_last = t;
		return true;
	}

	// --- WORLD ---------------------------------------------------------------------------

	uint32_t OpenPuppet(uint32_t id) const
	{
		const uint32_t ix = FindId(pup_ids, id);
		return ix != kNone && pup.p[ix].t1_us == kNoEnd ? ix : kNone;
	}
	// The depth rule of E.12: the chain from any puppet to its root has at most two links. The format already keeps
	// a parent id below the own id, so there is no cycle.
	// Links from the puppet up to its root over live parents.
	uint32_t Above(uint32_t ix) const
	{
		uint32_t n = 0;
		for (uint32_t id = pup_tmp.p[ix].parent; id && n <= 2;) {
			const uint32_t q = OpenPuppet(id);
			if (q == kNone)
				break;
			++n;
			id = pup_tmp.p[q].parent;
		}
		return n;
	}
	// Levels of live children below the puppet.
	uint32_t Below(uint32_t ix) const
	{
		return !pup_tmp.p[ix].kids ? 0u : pup_tmp.p[ix].kids_with_kids ? 2u : 1u;
	}
	// A puppet with 'below' levels under it may hang from 'parent': a live puppet whose chain leaves room.
	bool ParentOk(uint32_t parent, uint32_t below) const
	{
		if (!parent)
			return true;
		const uint32_t p = OpenPuppet(parent);
		return p != kNone && Above(p) + 1 + below <= 2;
	}
	bool AttachmentOk(const SAttachment& a, uint32_t below) const
	{
		return ParentOk(a.parent, below) && (a.mode == ATT_NONE || PositionOk(a.offset, 12));
	}
	// Counts the puppet as a live child of its live parent (add) or takes it out again. A parent that is gone keeps
	// no counts: it can never be a parent again.
	void Link(uint32_t ix, bool add)
	{
		const uint32_t p = pup_tmp.p[ix].parent ? OpenPuppet(pup_tmp.p[ix].parent) : kNone;
		if (p == kNone)
			return;
		SPupTemp& pt = pup_tmp.p[p];
		const bool had = pt.kids > 0;
		const bool deep = pup_tmp.p[ix].kids > 0;
		if (add) {
			++pt.kids;
			pt.kids_with_kids += deep ? 1u : 0u;
		}
		else {
			--pt.kids;
			pt.kids_with_kids -= deep ? 1u : 0u;
		}
		if (had == (pt.kids > 0))
			return;
		const uint32_t g = pt.parent ? OpenPuppet(pt.parent) : kNone;
		if (g == kNone)
			return;
		if (pt.kids)
			++pup_tmp.p[g].kids_with_kids;
		else
			--pup_tmp.p[g].kids_with_kids;
	}
	bool PushEvent(uint32_t track, uint64_t t, uint32_t kind, uint32_t index)
	{
		SSrmPuppetEvent e;
		e.t_us = t;
		e.kind = kind;
		e.index = index;
		return PushRaw(revent, track, e);
	}

	// One WORLD record. False: the rest of the block is lost.
	bool World(EMode mode, uint64_t t, uint8_t type, const uint8_t* body, size_t n)
	{
		const uint32_t of = PeekId(body, n);
		const bool repeats = RepeatsPuppet(t, type, of);
		if (mode == M_HISTORY) {
			if (!repeats)
				Past(type, of, t);
			return true;
		}
		// The stamps of the world ticks: the last one before the interval, its own and the first one after it.
		if (!repeats && !after_tick && (!ticks.n || t > ticks.p[ticks.n - 1])) {
			Push(ticks, t);
			after_tick = mode == M_AFTER;
		}
		if (type == WORLD_X) {
			const uint32_t ix = FindId(pup_ids, of);
			if (ix == kNone) {
				// A puppet that was refused, or one that the next key group brings: its X is of no use, and the
				// bases of the other puppets do not depend on it.
				if (mode != M_AFTER)
					++refused;
				return true;
			}
			SWorldX base = SWorldX();
			if (pup_tmp.p[ix].block == block_serial)
				base = pup_tmp.p[ix].base;
			SWorldX x;
			if (!srmd::Decode(body, n, base, x))
				return false;		// the base is lost
			SPupTemp& tmp = pup_tmp.p[ix];
			tmp.block = block_serial;
			tmp.base = x;
			const SSrmPuppetTrack& p = pup.p[ix];
			if (p.t1_us != kNoEnd || (mode == M_AFTER && (tmp.after_x || repeats)))
				return true;
			if (tmp.parent) {
				++refused;
				return true;
			}
			SSrmXSample s;
			s.t_us = repeats ? PuppetSince(of, &SPast::x, t) : t;
			for (int i = 0; i < 3; ++i)
				s.pos[i] = (float)x.position[i] * 0.001f;
			Unpack(x.rotation, 15, s.rot);
			s.cut = (x.flags & MVF_CUT) ? 1u : 0u;
			if (mode == M_AFTER)
				tmp.after_x = true;
			PushRaw(rx, ix, s);
			return true;
		}
		if (mode == M_AFTER) {
			// Only the blend states up to the first one behind the engine time of the end, the first bones and the first spins. What the
			// key group repeats is no sample; its blends are the base of the TICKs behind it.
			const uint32_t ix = OpenPuppet(of);
			if (ix == kNone)
				return true;
			SPupTemp& tmp = pup_tmp.p[ix];
			if (type == WORLD_BLENDS && !tmp.after_blend) {
				SWorldBlendsView v;
				if (srmd::Decode(body, n, v)) {
					const bool had = tmp.has_state;
					if (BlendsRecord(tmp, v.blends, repeats && had ? tmp.t_last : t, FrameUs(t), ix, false))
						tmp.after_blend = !repeats && BehindEnd(tmp.u_last, t);
				}
			}
			else if (type == WORLD_TICK && !tmp.after_blend) {
				SWorldTickView v;
				if (srmd::Decode(body, n, v)) {
					if (TickRecord(tmp, v.tick, t, FrameUs(t), ix, false))
						tmp.after_blend = BehindEnd(tmp.u_last, t);
				}
			}
			else if (type == WORLD_SPINS && !tmp.after_spins && !repeats)
				tmp.after_spins = Spins(ix, t, body, n);
			else if (type == WORLD_BONES && !tmp.after_bone && !repeats) {
				SWorldBonesView v;
				if (srmd::Decode(body, n, v) && Bones(ix, t, v))
					tmp.after_bone = true;
			}
			return true;
		}
		switch (type) {
		case WORLD_SPAWN: {
			SWorldSpawn v;
			if (!srmd::Decode(body, n, v) || FindId(pup_ids, v.puppet) != kNone || pup_live >= kLivePuppets ||
				pup.n >= kMaxTracks || !Dict(v.visual, DK_VISUAL, false) || !Dict(v.section, DK_SECTION, false) ||
				!AttachmentOk(v.attachment, 0)) {
				++refused;
				return true;
			}
			SSrmPuppetTrack p = SSrmPuppetTrack();
			p.id = v.puppet;
			p.cls = v.cls;
			p.visual = v.visual;
			p.section = v.section;
			p.flags = v.flags;
			p.t0_us = t;
			p.t1_us = kNoEnd;
			SPupTemp tmp;
			memset(&tmp, 0, sizeof tmp);
			tmp.block = kNone;
			tmp.parent = v.attachment.parent;
			const uint32_t ix = pup.n;
			// Grown first, so that the three arrays never disagree.
			if (!pup.Grow(budget, uint64_t(ix) + 1) || !pup_tmp.Grow(budget, uint64_t(ix) + 1) ||
				!pup_ids.Grow(budget, uint64_t(pup_ids.n) + 1))
				return true;
			Push(pup, p);
			Push(pup_tmp, tmp);
			InsertId(budget, pup_ids, v.puppet, ix);
			++pup_live;
			Link(ix, true);
			// The attachment of SPAWN is the first ATTACH event, so its state is defined from t0 on.
			if (Push(attaches, v.attachment))
				PushEvent(ix, t, SPE_ATTACH, attaches.n - 1);
			return true;
		}
		case WORLD_DESPAWN: {
			SWorldDespawn v;
			const uint32_t ix = srmd::Decode(body, n, v) ? OpenPuppet(v.puppet) : kNone;
			if (ix == kNone) {
				++refused;
				return true;
			}
			Link(ix, false);
			pup.p[ix].t1_us = t;
			--pup_live;
			return true;
		}
		case WORLD_POSE: {
			SWorldPose v;
			const uint32_t ix = srmd::Decode(body, n, v) ? OpenPuppet(v.puppet) : kNone;
			if (ix == kNone) {
				++refused;
				return true;
			}
			SSrmPose p = { v.flags, v.root_bone };
			if (Push(poses, p))
				PushEvent(ix, t, SPE_POSE, poses.n - 1);
			return true;
		}
		case WORLD_MASK: {
			SWorldMask v;
			const uint32_t ix = srmd::Decode(body, n, v) ? OpenPuppet(v.puppet) : kNone;
			if (ix == kNone) {
				++refused;
				return true;
			}
			if (Push(masks, v.bones))
				PushEvent(ix, t, SPE_MASK, masks.n - 1);
			return true;
		}
		case WORLD_VISUAL: {
			SWorldVisual v;
			const uint32_t ix = srmd::Decode(body, n, v) ? OpenPuppet(v.puppet) : kNone;
			if (ix == kNone || !Dict(v.visual, DK_VISUAL, false)) {
				++refused;
				return true;
			}
			if (Push(visuals, v.visual))
				PushEvent(ix, t, SPE_VISUAL, visuals.n - 1);
			return true;
		}
		case WORLD_SPINS: {
			const uint32_t ix = OpenPuppet(of);
			if (ix == kNone || !Spins(ix, repeats ? PuppetSince(of, &SPast::spins, t) : t, body, n))
				++refused;
			return true;
		}
		case WORLD_ATTACH: {
			SWorldAttach v;
			const uint32_t ix = srmd::Decode(body, n, v) ? OpenPuppet(v.puppet) : kNone;
			if (ix == kNone || !AttachmentOk(v.attachment, Below(ix))) {
				++refused;
				return true;
			}
			Link(ix, false);
			pup_tmp.p[ix].parent = v.attachment.parent;
			Link(ix, true);
			if (Push(attaches, v.attachment))
				PushEvent(ix, t, SPE_ATTACH, attaches.n - 1);
			return true;
		}
		case WORLD_BLENDS: {
			SWorldBlendsView v;
			const uint32_t ix = srmd::Decode(body, n, v) ? OpenPuppet(v.puppet) : kNone;
			if (ix == kNone || !BlendsRecord(pup_tmp.p[ix], v.blends, repeats ? PuppetSince(of, &SPast::blends, t) : t,
				FrameUs(t), ix, false))
				++refused;
			return true;
		}
		case WORLD_TICK: {
			SWorldTickView v;
			const uint32_t ix = srmd::Decode(body, n, v) ? OpenPuppet(v.puppet) : kNone;
			if (ix == kNone || !TickRecord(pup_tmp.p[ix], v.tick, t, FrameUs(t), ix, false))
				++refused;
			return true;
		}
		case WORLD_BONES: {
			SWorldBonesView v;
			const uint32_t ix = srmd::Decode(body, n, v) ? OpenPuppet(v.puppet) : kNone;
			if (ix == kNone || !Bones(ix, repeats ? PuppetSince(of, &SPast::bones, t) : t, v))
				++refused;
			return true;
		}
		}
		return true;		// a record type of a later version
	}
	bool Spins(uint32_t ix, uint64_t t, const uint8_t* body, size_t n)
	{
		SWorldSpinsView v;
		if (!srmd::Decode(body, n, v))
			return false;
		SSrmSpin items[kMaxSpins];
		for (uint32_t i = 0; i < v.count; ++i) {
			SSpin s;
			if (!Item(v, i, s))
				return false;
			items[i].bone = s.bone;
			items[i].side = s.side;
			Unpack(s.turn, 15, items[i].rot);
		}
		const SSrmSpinList l = { spins.n, v.count };
		for (uint32_t i = 0; i < v.count; ++i)
			if (!Push(spins, items[i]))
				return true;
		if (Push(spin_lists, l))
			PushEvent(ix, t, SPE_SPINS, spin_lists.n - 1);
		return true;
	}
	bool Bones(uint32_t ix, uint64_t t, const SWorldBonesView& v)
	{
		SSrmBone items[kMaxBones];
		bool seen[kMaxBones] = {};
		for (uint32_t i = 0; i < v.count; ++i) {
			SBonePose b;
			if (!Item(v, i, b) || b.bone >= kMaxBones || seen[b.bone])
				return false;
			seen[b.bone] = true;
			items[i].bone = b.bone;
			Unpack(b.rotation, 10, items[i].rot);
			for (int k = 0; k < 3; ++k)
				items[i].pos[k] = (float)b.position[k] * 0.0005f;
		}
		SSrmBoneSample s = { t, bones.n, v.count };
		for (uint32_t i = 0; i < v.count; ++i)
			if (!Push(bones, items[i]))
				return false;
		return PushRaw(rbone, ix, s);
	}

	// --- ENV -----------------------------------------------------------------------------

	bool Env(EMode mode, uint64_t t, uint8_t type, const uint8_t* body, size_t n)
	{
		if (type == ENV_LIGHT && mode == M_HISTORY && hist_past) {
			const uint32_t id = PeekId(body, n);
			if (!id || t > t0 || AtKey(key_env, t))
				return true;
			const uint32_t ix = FindId(past_light_ids, id);
			if (ix != kNone)
				past_light.p[ix] = t;
			else if (past_light.n < kMaxTracks && past_light.Grow(budget, uint64_t(past_light.n) + 1) &&
				InsertId(budget, past_light_ids, id, past_light.n))
				Push(past_light, t);
			return true;
		}
		const bool repeats = AtKey(key_env, t);
		// Before the key group only the bolts of the last 10 s, whose life may reach into the interval (G.6).
		if (mode == M_HISTORY && (type != ENV_BOLT || t + kBoltReachUs < t0))
			return true;
		if (type == ENV_LIGHT) {
			SEnvLight v;
			if (!srmd::Decode(body, n, v) || !Dict(v.texture, DK_TEXTURE, true)) {
				++refused;
				return true;
			}
			uint32_t ix = FindId(light_ids, v.light);
			if (mode == M_AFTER) {
				if (ix == kNone || light.p[ix].t1_us != kNoEnd || light_after.p[ix] || repeats)
					return true;
				light_after.p[ix] = 1;
			}
			else if (ix == kNone) {
				if (light_live >= kLiveLights || light.n >= kMaxTracks) {
					++refused;
					return true;
				}
				SSrmLightTrack l = { v.light, t, kNoEnd, 0, 0 };
				ix = light.n;
				if (!light.Grow(budget, uint64_t(ix) + 1) || !light_after.Grow(budget, uint64_t(ix) + 1) ||
					!light_ids.Grow(budget, uint64_t(light_ids.n) + 1))
					return true;
				Push(light, l);
				Push(light_after, uint8_t(0));
				InsertId(budget, light_ids, v.light, ix);
				++light_live;
			}
			else if (light.p[ix].t1_us != kNoEnd) {
				++refused;			// ids are never used again
				return true;
			}
			SSrmLightSample s;
			const uint32_t past_ix = repeats ? FindId(past_light_ids, v.light) : kNone;
			s.t_us = repeats ? Since(past_ix == kNone ? 0 : past_light.p[past_ix], t) : t;
			s.flags = v.flags;
			memcpy(s.pos, v.position, sizeof s.pos);
			Unpack(v.rotation, 15, s.rot);
			s.range = (float)v.range_cm * 0.01f;
			s.cone = (float)v.cone * 0.0001f;
			memcpy(s.colour, v.colour, sizeof s.colour);
			s.texture = v.texture;
			PushRaw(rlight, ix, s);
			return true;
		}
		if (mode == M_AFTER)
			return true;
		switch (type) {
		case ENV_LIGHTGONE: {
			SEnvLightGone v;
			const uint32_t ix = srmd::Decode(body, n, v) ? FindId(light_ids, v.light) : kNone;
			if (ix == kNone || light.p[ix].t1_us != kNoEnd) {
				++refused;
				return true;
			}
			light.p[ix].t1_us = t;
			--light_live;
			return true;
		}
		case ENV_WEATHER: {
			SEnvWeather v;
			if (!srmd::Decode(body, n, v) || !Dict(v.cycle, DK_NAME, false) || !Dict(v.effect, DK_NAME, true)) {
				++refused;
				return true;
			}
			SSrmWeather w = { t, v.cycle, v.effect, v.effect_time, v.game_time, v.time_factor, v.wind, v.rain };
			Push(weather, w);
			return true;
		}
		case ENV_BOLT: {
			SEnvBolt v;
			if (!srmd::Decode(body, n, v) || !(v.life >= 0.f && v.life <= kMaxBoltLife)) {
				++refused;
				return true;
			}
			SSrmBolt b;
			b.t_us = t;
			b.model = v.model;
			memcpy(b.matrix, v.matrix, sizeof b.matrix);
			b.life = v.life;
			Push(bolts, b);
			return true;
		}
		}
		return true;
	}

	// --- FX ------------------------------------------------------------------------------

	uint32_t OpenFx(uint32_t id) const
	{
		const uint32_t ix = FindId(fx_ids, id);
		return ix != kNone && fx.p[ix].t1_us == kNoEnd ? ix : kNone;
	}
	bool PushFx(uint32_t ix, uint64_t t, uint32_t kind, uint32_t arg)
	{
		SSrmEffectEvent e = { t, kind, arg };
		return PushRaw(rfx, ix, e);
	}
	bool NewFx(uint32_t id, uint32_t effect, uint32_t flags, uint64_t t, int64_t play, uint32_t& ix)
	{
		if (FindId(fx_ids, id) != kNone || fx_live >= kLiveEffects || fx.n >= kMaxTracks ||
			!Dict(effect, DK_PARTICLE, false))
			return false;
		SSrmEffectTrack f = { id, effect, flags, t, kNoEnd, play, 0, 0 };
		ix = fx.n;
		if (!fx.Grow(budget, uint64_t(ix) + 1) || !fx_ids.Grow(budget, uint64_t(fx_ids.n) + 1))
			return false;
		Push(fx, f);
		InsertId(budget, fx_ids, id, ix);
		++fx_live;
		return true;
	}

	bool Fx(EMode mode, uint64_t t, uint8_t type, const uint8_t* body, size_t n)
	{
		if (mode == M_AFTER)
			return true;
		// Events of the history before the key group: wallmarks of the last 300 s and bullets of the last 4 s.
		const bool history = mode == M_HISTORY;
		const uint64_t wall_from = t0 > kWallmarkReachUs ? t0 - kWallmarkReachUs : 0;
		const uint64_t bullet_from = t0 > kBulletReachUs ? t0 - kBulletReachUs : 0;
		switch (type) {
		case FX_WALLMARK: {
			if (history && t < wall_from)
				return true;
			SFxWallmark v;
			if (!srmd::Decode(body, n, v) || !Dict(v.texture, DK_TEXTURE, false)) {
				++refused;
				return true;
			}
			SSrmWallmark w;
			w.t_us = t;
			w.texture = v.texture;
			w.triangle = v.triangle;
			memcpy(w.point, v.point, sizeof w.point);
			w.size = v.size;
			if (Push(wallmarks, w) && !Push(wall_group, group))
				--wallmarks.n;
			return true;
		}
		case FX_BULLET: {
			if (history && (!hist_bullets || t < bullet_from))
				return true;
			SFxBullet v;
			if (!srmd::Decode(body, n, v) || FindId(bullet_ids, v.bullet) != kNone || bullets_live >= kLiveBullets ||
				bullets.n >= kMaxTracks) {
				++refused;
				return true;
			}
			SSrmBullet b;
			b.id = v.bullet;
			b.flags = v.flags;
			b.colour = v.colour;
			b.t0_us = t;
			b.t1_us = kNoEnd;
			memcpy(b.pos, v.position, sizeof b.pos);
			memcpy(b.dir, v.direction, sizeof b.dir);
			b.speed = v.speed;
			memset(b.end, 0, sizeof b.end);
			const uint32_t ix = bullets.n;
			if (!bullets.Grow(budget, uint64_t(ix) + 1) || !bullet_ids.Grow(budget, uint64_t(bullet_ids.n) + 1))
				return true;
			Push(bullets, b);
			InsertId(budget, bullet_ids, v.bullet, ix);
			++bullets_live;
			return true;
		}
		case FX_BULLETEND: {
			if (history && !hist_bullets)
				return true;
			SFxBulletEnd v;
			if (!srmd::Decode(body, n, v)) {
				++refused;
				return true;
			}
			// A BULLET before the reach is not known: that is no error.
			const uint32_t ix = FindId(bullet_ids, v.bullet);
			if (ix != kNone && bullets.p[ix].t1_us == kNoEnd) {
				bullets.p[ix].t1_us = t;
				memcpy(bullets.p[ix].end, v.position, sizeof v.position);
				--bullets_live;
			}
			return true;
		}
		}
		if (history)
			return true;
		switch (type) {
		case FX_CREATE: {
			SFxCreate v;
			uint32_t ix;
			if (!srmd::Decode(body, n, v) || !NewFx(v.fx, v.effect, v.flags & EFF_AUTO_REMOVE, t, INT64_MIN, ix))
				++refused;
			return true;
		}
		case FX_LIVE: {
			SFxLive v;
			uint32_t ix;
			if (!srmd::Decode(body, n, v) || v.since_play_us > (1ull << 62) || !PositionOk(v.matrix, 12)) {
				++refused;
				return true;
			}
			const int64_t play = (v.flags & (EFF_PLAYING | EFF_STOPPING)) ? int64_t(t) - int64_t(v.since_play_us) : INT64_MIN;
			if (!NewFx(v.fx, v.effect, v.flags & (EFF_AUTO_REMOVE | EFF_PLAYING | EFF_STOPPING), t, play, ix)) {
				++refused;
				return true;
			}
			SSrmParent p;
			memcpy(p.matrix, v.matrix, sizeof p.matrix);
			memcpy(p.velocity, v.velocity, sizeof p.velocity);
			p.flags = v.flags & EFF_PARENT_XFORM ? EPF_XFORM : 0;
			if (Push(parents, p))
				PushFx(ix, t, FX_PARENT, parents.n - 1);
			return true;
		}
		case FX_PLAY: {
			SFxPlay v;
			const uint32_t ix = srmd::Decode(body, n, v) ? OpenFx(v.fx) : kNone;
			if (ix == kNone)
				++refused;
			else
				PushFx(ix, t, FX_PLAY, 0);
			return true;
		}
		case FX_STOP: {
			SFxStop v;
			const uint32_t ix = srmd::Decode(body, n, v) ? OpenFx(v.fx) : kNone;
			if (ix == kNone)
				++refused;
			else
				PushFx(ix, t, FX_STOP, v.deferred ? 1u : 0u);
			return true;
		}
		case FX_PARENT: {
			SFxParent v;
			const uint32_t ix = srmd::Decode(body, n, v) ? OpenFx(v.fx) : kNone;
			if (ix == kNone) {
				++refused;
				return true;
			}
			SSrmParent p;
			memcpy(p.matrix, v.matrix, sizeof p.matrix);
			memcpy(p.velocity, v.velocity, sizeof p.velocity);
			p.flags = v.flags;
			if (Push(parents, p))
				PushFx(ix, t, FX_PARENT, parents.n - 1);
			return true;
		}
		case FX_DESTROY: {
			SFxDestroy v;
			const uint32_t ix = srmd::Decode(body, n, v) ? OpenFx(v.fx) : kNone;
			if (ix == kNone) {
				++refused;
				return true;
			}
			PushFx(ix, t, FX_DESTROY, 0);
			fx.p[ix].t1_us = t;
			--fx_live;
			return true;
		}
		}
		return true;
	}

	// --- SND -----------------------------------------------------------------------------

	uint32_t OpenVoice(uint32_t id) const
	{
		const uint32_t ix = FindId(voice_ids, id);
		return ix != kNone && voice.p[ix].t1_us == kNoEnd ? ix : kNone;
	}
	void VoiceEvent(uint32_t ix, uint64_t t, uint32_t kind)
	{
		SSrmVoiceEvent& e = voice_tmp.p[ix].last;
		e.t_us = t;
		e.kind = kind;
		PushRaw(rvoice, ix, e);
	}

	bool Snd(EMode mode, uint64_t t, uint8_t type, const uint8_t* body, size_t n)
	{
		if (mode != M_MAIN)
			return true;
		switch (type) {
		case SND_START: {
			SSndStart v;
			if (!srmd::Decode(body, n, v) || FindId(voice_ids, v.voice) != kNone || voice_live >= kLiveVoices ||
				voice.n >= kMaxTracks || !Dict(v.sound, DK_SOUND, false)) {
				++refused;
				return true;
			}
			SSrmVoiceTrack tr = SSrmVoiceTrack();
			tr.id = v.voice;
			tr.sound = v.sound;
			tr.flags = v.flags;
			tr.puppet = v.puppet;
			tr.min_distance = v.min_distance;
			tr.max_distance = v.max_distance;
			tr.t0_us = t;
			tr.t1_us = kNoEnd;
			SVoiceTemp tmp;
			memset(&tmp, 0, sizeof tmp);
			SSrmVoiceEvent& e = tmp.last;
			e.offset_ms = v.offset_ms;
			e.offset_t_us = t;
			memcpy(e.pos, v.position, sizeof e.pos);
			e.volume = v.volume;
			e.frequency = v.frequency;
			e.occlusion = v.occlusion;
			const uint32_t ix = voice.n;
			if (!voice.Grow(budget, uint64_t(ix) + 1) || !voice_tmp.Grow(budget, uint64_t(ix) + 1) ||
				!voice_ids.Grow(budget, uint64_t(voice_ids.n) + 1))
				return true;
			Push(voice, tr);
			Push(voice_tmp, tmp);
			InsertId(budget, voice_ids, v.voice, ix);
			++voice_live;
			VoiceEvent(ix, t, SND_START);
			return true;
		}
		case SND_UPDATE: {
			SSndUpdate v;
			const uint32_t ix = srmd::Decode(body, n, v) ? OpenVoice(v.voice) : kNone;
			if (ix == kNone) {
				++refused;
				return true;
			}
			SSrmVoiceEvent& e = voice_tmp.p[ix].last;
			if (v.mask & VUF_POSITION)
				memcpy(e.pos, v.position, sizeof e.pos);
			if (v.mask & VUF_VOLUME)
				e.volume = v.volume;
			if (v.mask & VUF_FREQUENCY)
				e.frequency = v.frequency;
			if (v.mask & VUF_OCCLUSION)
				e.occlusion = v.occlusion;
			VoiceEvent(ix, t, SND_UPDATE);
			return true;
		}
		case SND_REWIND: {
			SSndRewind v;
			const uint32_t ix = srmd::Decode(body, n, v) ? OpenVoice(v.voice) : kNone;
			if (ix == kNone) {
				++refused;
				return true;
			}
			voice_tmp.p[ix].last.offset_ms = v.offset_ms;
			voice_tmp.p[ix].last.offset_t_us = t;
			VoiceEvent(ix, t, SND_REWIND);
			return true;
		}
		case SND_STOPPING: {
			SSndStopping v;
			const uint32_t ix = srmd::Decode(body, n, v) ? OpenVoice(v.voice) : kNone;
			if (ix == kNone) {
				++refused;
				return true;
			}
			voice_tmp.p[ix].last.stopping = 1;
			VoiceEvent(ix, t, SND_STOPPING);
			return true;
		}
		case SND_STOP: {
			SSndStop v;
			const uint32_t ix = srmd::Decode(body, n, v) ? OpenVoice(v.voice) : kNone;
			if (ix == kNone) {
				++refused;
				return true;
			}
			voice_tmp.p[ix].last.cut = v.cut ? 1u : 0u;
			VoiceEvent(ix, t, SND_STOP);
			voice.p[ix].t1_us = t;
			--voice_live;
			return true;
		}
		case SND_GLOBALS: {
			SSndGlobals v;
			if (!srmd::Decode(body, n, v)) {
				++refused;
				return true;
			}
			SSrmSndGlobals s = { t, v.effects, v.factor, v.music, v.master, v.paused ? 1u : 0u };
			Push(globals, s);
			return true;
		}
		}
		return true;
	}

	// --- CAM -----------------------------------------------------------------------------

	bool Cam(EMode mode, uint64_t t, uint8_t type, const uint8_t* body, size_t n)
	{
		const bool repeats = AtKey(key_cam, t);
		if (mode == M_HISTORY && (!hist_past || t > t0 || (repeats && type != CAM_HUDSET) || (type != CAM_PP && type != CAM_HUDX && type != CAM_HUDSET)))
			return true;
		switch (type) {
		case CAM_PP: {
			if (mode == M_HISTORY) {
				past_pp = t;
				return true;
			}
			SCamPp v;
			if (!srmd::Decode(body, n, v)) {
				++refused;
				return true;
			}
			if (mode == M_AFTER) {
				if (after_pp || (repeats && pp.n))
					return true;
				after_pp = true;
			}
			SSrmPpSample s;
			s.t_us = repeats ? Since(past_pp, t) : t;
			memcpy(s.value, v.value, sizeof s.value);
			Push(pp, s);
			return true;
		}
		case CAM_HUDX: {
			SCamHudX v;
			if (!srmd::Decode(body, n, v)) {
				++refused;
				return true;
			}
			SHudX h;
			h.group = group;
			h.carried = (v.flags & HXF_CARRIED) ? 1u : 0u;
			h.s.t_us = t;
			for (int i = 0; i < 3; ++i)
				h.s.pos[i] = (float)v.position[i] * 0.0001f;
			Unpack(v.rotation, 20, h.s.rot);
			h.s.cut = 0;
			if (mode == M_HISTORY) {
				if (!h.carried) {
					past_hudx = h.s;
					past_hudx_group = group;
					have_past_hudx = true;
				}
				return true;
			}
			if (mode == M_AFTER) {
				// A real frame of the next key group, else its carried record.
				if (after_hudx)
					return true;
				if (h.carried) {
					// Kept only while the group has no real frame (Finish), like the carried records of the interval.
					if (have_after_carried)
						return true;
					have_after_carried = true;
				}
				else
					after_hudx = true;
			}
			Push(rhudx, h);
			return true;
		}
		case CAM_HUDB: {
			SCamHudBlendsView v;
			if (mode == M_AFTER) {
				if (hud_tmp.after_blend || !srmd::Decode(body, n, v))
					return true;
				if (BlendsRecord(hud_tmp, v, t, FrameUs(t), 0, true))
					hud_tmp.after_blend = !repeats && BehindEnd(hud_tmp.u_last, t);
				return true;
			}
			if (!srmd::Decode(body, n, v) || !BlendsRecord(hud_tmp, v, t, FrameUs(t), 0, true))
				++refused;
			return true;
		}
		case CAM_HUDT: {
			SCamHudTickView v;
			if (mode == M_AFTER) {
				if (hud_tmp.after_blend || !srmd::Decode(body, n, v))
					return true;
				if (TickRecord(hud_tmp, v, t, FrameUs(t), 0, true))
					hud_tmp.after_blend = BehindEnd(hud_tmp.u_last, t);
				return true;
			}
			if (!srmd::Decode(body, n, v) || !TickRecord(hud_tmp, v, t, FrameUs(t), 0, true))
				++refused;
			return true;
		}
		case CAM_HUDSET: {
			// The next group contributes HUDX and blend lookahead. Keep its model boundaries too.
			if (mode == M_AFTER && after_hudx && hud_tmp.after_blend)
				return true;
			SCamHudSet v;
			if (!srmd::Decode(body, n, v) || !Dict(v.section, DK_SECTION, true) || !Dict(v.visual, DK_VISUAL, true)) {
				++refused;
				return true;
			}
			const uint32_t visual = v.flags & HUF_EXISTS ? v.visual : 0;
			if (mode == M_HISTORY) {
				if (visual != past_hud_visual)
					have_past_hudx = false;
				past_hud_visual = visual;
				return true;
			}
			// Capture the model's boundaries in record order, even when two sets map to one stamp.
			const uint32_t x_first = !hud_set.n && (past_hud_visual == kNone || visual == past_hud_visual) ? 0 : rhudx.n;
			SSrmHudSet s = { t, v.flags, v.section, v.visual, v.bone_mask, v.hud_fov, x_first, hud_state.n };
			Push(hud_set, s);
			return true;
		}
		}
		return true;		// C belongs to the reader core (camera)
	}

	// --- blocks and groups --------------------------------------------------------------

	// Which blocks a range reads; only their payloads are asked for (C3).
	bool Wanted(EMode mode, uint8_t type) const
	{
		switch (mode) {
		case M_HISTORY:
			return (type == BT_FX && hist_fx && (group_streams & IGS_FX)) || (type == BT_ENV && hist_env) ||
				(hist_past && (type == BT_WORLD || type == BT_CAM));
		case M_MAIN:
			return type == BT_WORLD || type == BT_ENV || type == BT_FX || type == BT_SND || type == BT_CAM;
		case M_AFTER:
			return type == BT_WORLD || type == BT_ENV || type == BT_CAM;
		}
		return false;
	}

	void Block(EMode mode, uint32_t i)
	{
		SIvBlock h;
		memset(&h, 0, sizeof h);
		if (!src->BlockHead(group, i, h)) {
			++refused;
			if (mode != M_MAIN)
				return;
			// Unknown which stream it was: every state stream waits for the next key group.
			SIvGroup gr;
			const uint64_t t = src->Group(group, gr) ? gr.t_us : t0;
			LoseWorld(t);
			LoseEnv(t);
			LoseFx(t);
			LoseSnd(t);
			Lose(BT_CAM, t);
			return;
		}
		if (!Wanted(mode, h.type))
			return;
		if (h.version != 1) {
			++refused;		// a later version of a stream: its state waits too
			if (mode == M_MAIN)
				Lose(h.type, h.t_us);
			return;
		}
		if (mode == M_MAIN && Lost(h.type))
			return;
		const uint8_t* payload = nullptr;
		uint32_t n = 0;
		if (!src->BlockPayload(group, i, payload, n)) {
			++refused;
			if (mode == M_MAIN) {
				SIvGroup gr;
				Lose(h.type, h.t_us ? h.t_us : src->Group(group, gr) ? gr.t_us : t0);
			}
			return;
		}
		++block_serial;
		CRecordReader rr;
		rr.Begin(payload, n, h.t_us);
		uint64_t t;
		uint8_t type;
		const uint8_t* body;
		size_t bn;
		while (rr.Next(t, type, body, bn)) {
			if (t > cut)
				return;
			if (budget.over)
				return;
			bool ok = true;
			switch (h.type) {
			case BT_WORLD: ok = World(mode, t, type, body, bn); break;
			case BT_ENV: ok = Env(mode, t, type, body, bn); break;
			case BT_FX: ok = Fx(mode, t, type, body, bn); break;
			case BT_SND: ok = Snd(mode, t, type, body, bn); break;
			case BT_CAM: ok = Cam(mode, t, type, body, bn); break;
			}
			if (!ok) {
				++refused;
				if (mode == M_MAIN)
					Lose(h.type, t);
				return;
			}
		}
		if (rr.Bad()) {
			++refused;
			if (mode == M_MAIN)
				Lose(h.type, h.t_us);
		}
	}

	// Reads group g in a range. In the history 'fx' and 'env' say which streams (C4, C6).
	void Group(EMode mode, uint32_t g, bool read_fx = false, bool read_bullets = false, bool read_env = false,
		bool read_past = false)
	{
		SIvGroup gr;
		if (!src->Group(g, gr) || gr.epoch != epoch)
			return;
		group = g;
		group_streams = gr.streams;
		hist_fx = read_fx;
		hist_bullets = read_bullets;
		hist_env = read_env;
		hist_past = read_past;
		group_key = (gr.flags & IGF_KEY) != 0;
		key_world = key_env = key_cam = kNoEnd;
		key_puppet = 0;
		if (read_past && past_from == kNoEnd)
			past_from = gr.t_us;
		if (mode == M_HISTORY && !(read_fx && (gr.streams & IGS_FX)) && !read_env && !read_past)
			return;
		const uint32_t blocks = gr.blocks;
		for (uint32_t i = 0; i < blocks && !budget.over; ++i)
			Block(mode, i);
	}

	// --- final arrays ---------------------------------------------------------------------

	// Puts the raw items into track order, stable: out holds them track by track, first/count per new track index.
	// The raw list is freed afterwards.
	template <class T, class Set> bool Bucket(TArr<TRaw<T> >& raw, uint32_t ntracks, TArr<T>& out, Set set)
	{
		counts.n = 0;
		if (!counts.Exact(budget, uint64_t(ntracks) + 1) || !out.Exact(budget, raw.n))
			return false;
		counts.n = ntracks + 1;
		memset(counts.p, 0, counts.n * sizeof(uint32_t));
		for (uint32_t i = 0; i < raw.n; ++i)
			++counts.p[perm.p[raw.p[i].track] + 1];
		for (uint32_t k = 0; k < ntracks; ++k) {
			set(k, counts.p[k], counts.p[k + 1]);
			counts.p[k + 1] += counts.p[k];
		}
		for (uint32_t i = 0; i < raw.n; ++i)
			out.p[counts.p[perm.p[raw.p[i].track]]++] = raw.p[i].v;
		out.n = raw.n;
		Release(raw, counts);
		return true;
	}
	// perm: old track index -> position in id order.
	bool Perm(const TArr<SIdIx>& ids, uint32_t ntracks)
	{
		perm.Release(budget);
		if (!perm.Exact(budget, ntracks))
			return false;
		perm.n = ntracks;
		for (uint32_t k = 0; k < ids.n; ++k)
			perm.p[ids.p[k].ix] = k;
		return ids.n == ntracks;
	}
	// Tracks of one kind in id order; the decoding's array is freed.
	template <class T> bool Order(TArr<T>& tracks, const TArr<SIdIx>& ids, TArr<T>& out)
	{
		if (!Perm(ids, tracks.n) || !out.Exact(budget, tracks.n))
			return false;
		out.n = tracks.n;
		for (uint32_t i = 0; i < tracks.n; ++i)
			out.p[perm.p[i]] = tracks.p[i];
		tracks.Release(budget);
		return true;
	}

	// The final arrays. Each is made exactly as large as the list it comes from, which is freed after it, so the
	// interval holds no more afterwards than before; on the way both may exist (Decode gives the room).
	bool Finish(SSrmInterval& v)
	{
		// Puppets in id order.
		const uint32_t np = pup.n;
		if (!Order(pup, pup_ids, f_pup))
			return false;
		SSrmPuppetTrack* P = f_pup.p;
		// The HUD's blend states follow the puppets'.
		if (!f_state.Exact(budget, uint64_t(rstate.n) + hud_state.n))
			return false;
		if (!Bucket(rx, np, f_x, [P](uint32_t k, uint32_t f, uint32_t c) { P[k].x_first = f; P[k].x_count = c; }) ||
			!Bucket(rstate, np, f_state, [P](uint32_t k, uint32_t f, uint32_t c) { P[k].blend_first = f; P[k].blend_count = c; }) ||
			!Bucket(rbone, np, f_bone, [P](uint32_t k, uint32_t f, uint32_t c) { P[k].bone_first = f; P[k].bone_count = c; }) ||
			!Bucket(revent, np, f_event, [P](uint32_t k, uint32_t f, uint32_t c) { P[k].event_first = f; P[k].event_count = c; }))
			return false;
		const uint32_t hud_first = f_state.n;
		const uint32_t hud_count = hud_state.n;
		memcpy(f_state.p + f_state.n, hud_state.p, hud_state.n * sizeof(SSrmBlendState));
		f_state.n += hud_state.n;
		Release(hud_state, pup_tmp, pup_ids, past_ids, past, past_light_ids, past_light);

		// Lights, effects, voices in id order.
		const uint32_t nl = light.n, nf = fx.n, nv = voice.n;
		if (!Order(light, light_ids, f_light))
			return false;
		SSrmLightTrack* L = f_light.p;
		if (!Bucket(rlight, nl, f_light_sample, [L](uint32_t k, uint32_t f, uint32_t c) { L[k].s_first = f; L[k].s_count = c; }))
			return false;
		if (!Order(fx, fx_ids, f_fx))
			return false;
		SSrmEffectTrack* E = f_fx.p;
		if (!Bucket(rfx, nf, f_fx_event, [E](uint32_t k, uint32_t f, uint32_t c) { E[k].ev_first = f; E[k].ev_count = c; }))
			return false;
		if (!Order(voice, voice_ids, f_voice))
			return false;
		SSrmVoiceTrack* V = f_voice.p;
		if (!Bucket(rvoice, nv, f_voice_event, [V](uint32_t k, uint32_t f, uint32_t c) { V[k].ev_first = f; V[k].ev_count = c; }))
			return false;
		Release(light_ids, light_after, fx_ids, voice_tmp, voice_ids, bullet_ids, perm);

		// HUDX: a carried record counts only in a group without a rendered frame (E.6a CAM).
		if (!f_hudx.Exact(budget, rhudx.n))
			return false;
		f_hudx.n = 0;
		uint32_t set_x = 0;
		for (uint32_t i = 0; i < rhudx.n;) {
			uint32_t j = i;
			bool real = false;
			for (; j < rhudx.n && rhudx.p[j].group == rhudx.p[i].group; ++j)
				real |= !rhudx.p[j].carried;
			for (; i < j; ++i) {
				while (set_x < hud_set.n && hud_set.p[set_x].x_first == i)
					hud_set.p[set_x++].x_first = f_hudx.n;
				if (!real || !rhudx.p[i].carried)
					f_hudx.p[f_hudx.n++] = rhudx.p[i].s;
			}
		}
		while (set_x < hud_set.n)
			hud_set.p[set_x++].x_first = f_hudx.n;
		Release(rhudx);

		v.puppet = f_pup.p; v.puppets = f_pup.n;
		v.x = f_x.p; v.xs = f_x.n;
		v.blend_state = f_state.p; v.blend_states = f_state.n;
		v.blends = blends.p; v.blend_count = blends.n;
		v.bone_sample = f_bone.p; v.bone_samples = f_bone.n;
		v.bones = bones.p; v.bone_count = bones.n;
		v.event = f_event.p; v.events = f_event.n;
		v.mask = masks.p; v.masks = masks.n;
		v.pose = poses.p; v.poses = poses.n;
		v.spin_list = spin_lists.p; v.spin_lists = spin_lists.n;
		v.spins = spins.p; v.spin_count = spins.n;
		v.attach = attaches.p; v.attaches = attaches.n;
		v.visual = visuals.p; v.visuals = visuals.n;
		v.tick_us = ticks.p; v.ticks = ticks.n;
		v.light = f_light.p; v.lights = f_light.n;
		v.light_sample = f_light_sample.p; v.light_samples = f_light_sample.n;
		v.effect = f_fx.p; v.effects = f_fx.n;
		v.effect_event = f_fx_event.p; v.effect_events = f_fx_event.n;
		v.parent = parents.p; v.parents = parents.n;
		v.bullet = bullets.p; v.bullets = bullets.n;
		v.wallmark = wallmarks.p; v.wallmarks = wallmarks.n;
		v.voice = f_voice.p; v.voices = f_voice.n;
		v.voice_event = f_voice_event.p; v.voice_events = f_voice_event.n;
		v.globals = globals.p; v.globals_count = globals.n;
		v.hud_set = hud_set.p; v.hud_sets = hud_set.n;
		v.hud_x = f_hudx.p; v.hud_xs = f_hudx.n;
		v.hud_blend_first = hud_first; v.hud_blend_count = hud_count;
		v.pp = pp.p; v.pps = pp.n;
		v.weather = weather.p; v.weathers = weather.n;
		v.bolt = bolts.p; v.bolts = bolts.n;
		return true;
	}

	// Every demo time of the view through W, in place (the arrays are this object's). The fields are those SceneHash
	// reads; u_us of the blend states is engine time and stays. The wallmarks keep their file times for the next
	// interval (C4), when the budget has room for them. offset_t_us is mapped as a time, while offset_ms stays engine
	// time: the mixer's exact search for a voice's start (a 1 ms window) misses inside a paced stretch, and the voice is
	// placed by the key group's whole-ms offset instead, a few ms off at most.
	void Pace(const CPaceMap& w, SSrmInterval& v)
	{
		paced = true;
		if (budget.used + uint64_t(v.wallmarks) * sizeof(uint64_t) <= budget.limit && wall_t.Exact(budget, v.wallmarks)) {
			wall_t.n = v.wallmarks;
			for (uint32_t i = 0; i < v.wallmarks; ++i)
				wall_t.p[i] = v.wallmark[i].t_us;
		}
		struct SMap
		{
			const CPaceMap& w;
			void operator()(uint64_t& t) const { t = w.Map(t); }
			void operator()(int64_t& t) const { t = w.MapSigned(t); }
			SMap& operator=(const SMap&) = delete;
		} m = { w };
		m(v.t0_us);
		m(v.t1_us);
		for (uint32_t i = 0; i < v.puppets; ++i) {
			SSrmPuppetTrack& p = const_cast<SSrmPuppetTrack&>(v.puppet[i]);
			m(p.t0_us);
			m(p.t1_us);
		}
		for (uint32_t i = 0; i < v.xs; ++i) m(const_cast<SSrmXSample&>(v.x[i]).t_us);
		for (uint32_t i = 0; i < v.blend_states; ++i) m(const_cast<SSrmBlendState&>(v.blend_state[i]).t_us);
		for (uint32_t i = 0; i < v.bone_samples; ++i) m(const_cast<SSrmBoneSample&>(v.bone_sample[i]).t_us);
		for (uint32_t i = 0; i < v.events; ++i) m(const_cast<SSrmPuppetEvent&>(v.event[i]).t_us);
		for (uint32_t i = 0; i < v.ticks; ++i) m(const_cast<uint64_t&>(v.tick_us[i]));
		for (uint32_t i = 0; i < v.lights; ++i) {
			SSrmLightTrack& l = const_cast<SSrmLightTrack&>(v.light[i]);
			m(l.t0_us);
			m(l.t1_us);
		}
		for (uint32_t i = 0; i < v.light_samples; ++i) m(const_cast<SSrmLightSample&>(v.light_sample[i]).t_us);
		for (uint32_t i = 0; i < v.effects; ++i) {
			SSrmEffectTrack& f = const_cast<SSrmEffectTrack&>(v.effect[i]);
			m(f.t0_us);
			m(f.t1_us);
			m(f.play_us);
		}
		for (uint32_t i = 0; i < v.effect_events; ++i) m(const_cast<SSrmEffectEvent&>(v.effect_event[i]).t_us);
		for (uint32_t i = 0; i < v.bullets; ++i) {
			SSrmBullet& b = const_cast<SSrmBullet&>(v.bullet[i]);
			m(b.t0_us);
			m(b.t1_us);
		}
		for (uint32_t i = 0; i < v.wallmarks; ++i) m(const_cast<SSrmWallmark&>(v.wallmark[i]).t_us);
		for (uint32_t i = 0; i < v.voices; ++i) {
			SSrmVoiceTrack& s = const_cast<SSrmVoiceTrack&>(v.voice[i]);
			m(s.t0_us);
			m(s.t1_us);
		}
		for (uint32_t i = 0; i < v.voice_events; ++i) {
			SSrmVoiceEvent& e = const_cast<SSrmVoiceEvent&>(v.voice_event[i]);
			m(e.t_us);
			m(e.offset_t_us);
		}
		for (uint32_t i = 0; i < v.globals_count; ++i) m(const_cast<SSrmSndGlobals&>(v.globals[i]).t_us);
		for (uint32_t i = 0; i < v.hud_sets; ++i) m(const_cast<SSrmHudSet&>(v.hud_set[i]).t_us);
		for (uint32_t i = 0; i < v.hud_xs; ++i) m(const_cast<SSrmXSample&>(v.hud_x[i]).t_us);
		for (uint32_t i = 0; i < v.pps; ++i) m(const_cast<SSrmPpSample&>(v.pp[i]).t_us);
		for (uint32_t i = 0; i < v.weathers; ++i) m(const_cast<SSrmWeather&>(v.weather[i]).t_us);
		for (uint32_t i = 0; i < v.bolts; ++i) m(const_cast<SSrmBolt&>(v.bolt[i]).t_us);
	}
};

// ---------------------------------------------------------------------------------------------
// CReaderInterval
// ---------------------------------------------------------------------------------------------

CReaderInterval::CReaderInterval(uint32_t budget) : m_impl(new (std::nothrow) SImpl), m_file_t0(0), m_file_t1(0),
	m_budget(budget), m_key(0), m_next(0), m_result(IV_NONE), m_valid(false)
{
	memset(&m_view, 0, sizeof m_view);
}

CReaderInterval::~CReaderInterval()
{
	if (m_impl) {
		m_impl->FreeAll();
		delete m_impl;
	}
}

void CReaderInterval::Clear()
{
	if (m_impl)
		m_impl->Start(m_budget);
	memset(&m_view, 0, sizeof m_view);
	m_file_t0 = m_file_t1 = 0;
	m_valid = false;
	m_key = m_next = 0;
	m_result = IV_NONE;
}

uint64_t CReaderInterval::Memory() const
{
	return m_impl ? m_impl->budget.used : 0;
}

namespace {

// The first group to read for a reach back from t0: the last group of the same epoch before 'key' whose time lies
// before t0 - reach (it holds the start of the reach), else the first group of the epoch.
uint32_t ReachStart(IIntervalSource& src, uint32_t key, uint32_t epoch, uint64_t t0, uint64_t reach)
{
	const uint64_t from = t0 > reach ? t0 - reach : 0;
	uint32_t first = key;
	while (first > 0) {
		SIvGroup gr;
		if (!src.Group(first - 1, gr) || gr.epoch != epoch)
			break;
		--first;
		if (gr.t_us < from)
			break;			// this group holds the start of the reach
	}
	return first;
}

}	// namespace

uint32_t CReaderInterval::Decode(IIntervalSource& src, uint32_t key, const CReaderInterval* before)
{
	Clear();
	SIvGroup kg;
	if (!m_impl || key >= src.Groups() || !src.Group(key, kg) || !(kg.flags & IGF_KEY))
		return IV_NONE;
	SImpl& d = *m_impl;
	d.src = &src;
	d.epoch = kg.epoch;
	d.t0 = kg.t_us;
	d.t1 = kNoEnd;
	d.cut = src.CutUs();
	const uint32_t groups = src.Groups();
	uint32_t next = groups;
	for (uint32_t g = key + 1; g < groups; ++g) {
		SIvGroup gr;
		if (src.Group(g, gr) && (gr.flags & IGF_KEY)) {
			next = g;
			d.t1 = gr.t_us;
			break;
		}
	}

	// History: wallmarks of 300 s and bullets of 4 s from FX, bolts of 10 s from ENV. Its refusals were counted in
	// the interval they belong to.
	const uint32_t refused0 = d.refused;
	const uint32_t first = ReachStart(src, key, d.epoch, d.t0, kWallmarkReachUs);
	const uint32_t bullets = ReachStart(src, key, d.epoch, d.t0, kBulletReachUs);
	const uint32_t bolts = ReachStart(src, key, d.epoch, d.t0, kBoltReachUs);
	const uint32_t past = ReachStart(src, key, d.epoch, d.t0, kWalkUs);
	// Forward play: the interval before, decoded whole from the same source with its FX stream intact, has read every
	// FX block of the groups [first, bullets) already, in the history or in its own range, with the same tests; its
	// wallmarks of those groups are what the history would give (C4).
	uint32_t fx_from = first;
	const SImpl* b = before && before != this && before->m_impl && before->m_valid ? before->m_impl : nullptr;
	// Its wallmarks are paced when the source has a W: then their file times are kept beside them.
	if (b && before->m_result == IV_OK && before->m_next == key && before->m_key < key && b->epoch == d.epoch &&
		b->cut == d.cut && !b->lost_fx && b->src == &src && (!b->paced || b->wall_t.n == b->wallmarks.n)) {
		const uint64_t from = d.t0 > kWallmarkReachUs ? d.t0 - kWallmarkReachUs : 0;
		for (uint32_t i = 0; i < b->wallmarks.n && !d.budget.over; ++i) {
			const uint32_t g = b->wall_group.p[i];
			SSrmWallmark w = b->wallmarks.p[i];
			if (b->paced)
				w.t_us = b->wall_t.p[i];
			SIvGroup gr;
			if (g < first || g >= bullets || w.t_us < from || !src.Group(g, gr) || !(gr.streams & IGS_FX))
				continue;
			if (d.Push(d.wallmarks, w) && !d.Push(d.wall_group, g))
				--d.wallmarks.n;
		}
		fx_from = bullets;
	}
	for (uint32_t g = first < bolts ? first : bolts; g < key && !d.budget.over; ++g)
		if (g >= fx_from || g >= bolts)
			d.Group(SImpl::M_HISTORY, g, g >= fx_from, g >= bullets, g >= bolts, g >= past);
	d.refused = refused0;
	if (d.past_tick)
		d.Push(d.ticks, d.past_tick);
	if (d.have_past_hudx) {
		const SImpl::SHudX h = { d.past_hudx_group, 0, d.past_hudx };
		d.Push(d.rhudx, h);
	}
	for (uint32_t g = key; g < next && !d.budget.over; ++g)
		d.Group(SImpl::M_MAIN, g);
	// The first sample after the end, from the next key group of the same epoch and what else lies within a second of it
	// (no rule of the scene looks further).
	for (uint32_t g = next; g < groups && !d.budget.over; ++g) {
		SIvGroup gr;
		if (g > next && (!src.Group(g, gr) || gr.t_us >= d.t1 + kWalkUs))
			break;
		d.Group(SImpl::M_AFTER, g);
	}

	m_view.t0_us = d.t0;
	m_view.t1_us = d.t1;
	m_view.epoch = d.epoch;
	// The final arrays need room while the lists they come from still exist: the budget is lent once more for this
	// step. Afterwards the interval holds no more than it did (Finish). When the budget ended the decoding, what came
	// before is still shown.
	const bool over = d.budget.over;
	d.budget.over = false;
	const uint64_t limit = d.budget.limit;
	d.budget.limit += limit;
	const bool finished = d.Finish(m_view);
	d.budget.limit = limit;
	if (!finished) {
		// Only when memory itself runs out: the view keeps its times, nothing else.
		const SSrmInterval keep = m_view;
		d.FreeAll();
		d.budget.used = 0;
		memset(&m_view, 0, sizeof m_view);
		m_view.t0_us = keep.t0_us;
		m_view.t1_us = keep.t1_us;
		m_view.epoch = keep.epoch;
	}
	m_file_t0 = d.t0;
	m_file_t1 = d.t1;
	// Decoding, reaches and the key group are file time; what the interval hands out is demo time.
	if (const CPaceMap* w = src.PaceMap())
		d.Pace(*w, m_view);
	m_view.refused = d.refused;
	m_view.truncated = finished && !over ? 0u : 1u;
	m_key = key;
	m_next = next;
	m_valid = true;
	m_result = m_view.truncated ? IV_LIMIT : IV_OK;
	return m_result;
}

// ---------------------------------------------------------------------------------------------
// CIntervalCache
// ---------------------------------------------------------------------------------------------

CIntervalCache::CIntervalCache(uint32_t budget) : m_iv0(budget), m_iv1(budget), m_last(0), m_decodes(0)
{
	m_result[0] = m_result[1] = IV_NONE;
}

void CIntervalCache::Reset()
{
	m_iv0.Clear();
	m_iv1.Clear();
	m_result[0] = m_result[1] = IV_NONE;
}

uint32_t CIntervalCache::At(IIntervalSource& src, uint64_t t_us, const SSrmInterval** out)
{
	*out = nullptr;
	for (uint32_t s = 0; s < 2; ++s) {
		const CReaderInterval& iv = Slot(s);
		if (iv.Valid() && Live(iv.FileT0(), iv.FileT1(), t_us)) {
			m_last = s;
			*out = &iv.View();
			return m_result[s];
		}
	}
	// The last group at or before t, then back to its key group.
	const uint32_t n = src.Groups();
	uint32_t lo = 0, hi = n;
	while (lo < hi) {
		const uint32_t mid = lo + (hi - lo) / 2;
		SIvGroup g;
		if (!src.Group(mid, g))
			return IV_NONE;
		if (g.t_us <= t_us)
			lo = mid + 1;
		else
			hi = mid;
	}
	if (!lo)
		return IV_NONE;
	uint32_t key = lo - 1;
	for (;;) {
		SIvGroup g;
		if (!src.Group(key, g))
			return IV_NONE;
		if (g.flags & IGF_KEY)
			break;
		if (!key)
			return IV_NONE;
		--key;
	}
	const uint32_t s = 1 - m_last;
	const uint32_t r = Slot(s).Decode(src, key, &Slot(1 - s));
	++m_decodes;
	m_result[s] = r;
	if (r == IV_NONE)
		return IV_NONE;
	m_last = s;
	*out = &Slot(s).View();
	return r;
}

// ---------------------------------------------------------------------------------------------
// The scene at t
// ---------------------------------------------------------------------------------------------

namespace {

// The samples around t and the share of the way from a to b. False: no sample. b null: a holds.
bool Around(const SSrmXSample* s, uint32_t n, uint64_t t_us, const SSrmXSample*& a, const SSrmXSample*& b)
{
	if (!n)
		return false;
	const uint32_t k = UpTo(s, n, t_us);
	a = &s[k ? k - 1 : 0];
	b = !k || k == n || s[k].cut || a->t_us == t_us ? nullptr : &s[k];
	return true;
}

void Between(const SSrmXSample& a, const SSrmXSample* b, float f, float pos[3], float rot[4])
{
	if (!b) {
		memcpy(pos, a.pos, sizeof a.pos);
		memcpy(rot, a.rot, sizeof a.rot);
		return;
	}
	for (int i = 0; i < 3; ++i)
		pos[i] = Lerp(a.pos[i], b->pos[i], f);
	Slerp(a.rot, b->rot, f, rot);
}

// The game moves a creature that nobody draws every 633 ms: it walks from one record to the next, whatever the ticks
// between found.
bool Walks(const SSrmPuppetTrack& p, const SSrmXSample& a, const SSrmXSample& b)
{
	if ((p.cls != PC_STALKER && p.cls != PC_MONSTER) || b.t_us - a.t_us > kWalkUs)
		return false;
	float d = 0.f;
	for (int i = 0; i < 3; ++i)
		d += (b.pos[i] - a.pos[i]) * (b.pos[i] - a.pos[i]);
	return d > kWalkStep * kWalkStep;
}

// A crow far away, recorded once a second.
bool Flies(const SSrmXSample& a, const SSrmXSample& b)
{
	const float x = b.pos[0] - a.pos[0], y = b.pos[1] - a.pos[1], z = b.pos[2] - a.pos[2];
	return b.t_us - a.t_us <= kCrowFarUs && x * x + y * y + z * z >= kCrowFar * kCrowFar;
}

}	// namespace

bool MoveAt(const SSrmXSample* s, uint32_t n, uint64_t t_us, float pos[3], float rot[4])
{
	const SSrmXSample *a, *b;
	if (!Around(s, n, t_us, a, b))
		return false;
	Between(*a, b, b ? Fraction(a->t_us, b->t_us, t_us) : 0.f, pos, rot);
	return true;
}

bool PuppetAt(const SSrmInterval& iv, const SSrmPuppetTrack& p, uint64_t t_us, float pos[3], float rot[4])
{
	const SSrmXSample *a, *b;
	if (!Around(iv.x + p.x_first, p.x_count, t_us, a, b))
		return false;
	float f = 0.f;
	if (b) {
		uint64_t begin = a->t_us;
		if (p.cls == PC_CROW)
			begin = b->t_us - a->t_us > kCrowRestUs && !Flies(*a, *b) ? b->t_us - kCrowStepUs : a->t_us;
		else if (!Walks(p, *a, *b))
			begin = MoveBegin(iv, a->t_us, b->t_us);
		f = Fraction(begin, b->t_us, t_us);
	}
	Between(*a, b, f, pos, rot);
	return true;
}

uint32_t BlendsAt(const SSrmInterval& iv, uint32_t first, uint32_t count, int64_t e_us, SBlendState* out)
{
	if (first > iv.blend_states || count > iv.blend_states - first)
		return 0;
	const SSrmBlendState* s = iv.blend_state + first;
	uint32_t i = count;
	while (i > 0 && s[i - 1].u_us > e_us)
		--i;
	if (!i)
		return 0;
	const SSrmBlendState& a = s[i - 1];
	const SSrmBlendState* b = i < count ? &s[i] : nullptr;
	const int64_t gap = b ? b->u_us - a.u_us : 0;
	if (b && gap <= 0)
		b = nullptr;
	return (uint32_t)BlendsBetween(iv.blends + a.first, (int)a.count, b ? iv.blends + b->first : nullptr,
		b ? (int)b->count : 0, e_us - a.u_us, gap, out, kMaxBlends);
}

uint32_t BonesAt(const SSrmInterval& iv, const SSrmPuppetTrack& p, uint64_t t_us, SSrmBone* out)
{
	if (!p.bone_count)
		return 0;
	const SSrmBoneSample* s = iv.bone_sample + p.bone_first;
	const uint32_t k = UpTo(s, p.bone_count, t_us);
	const SSrmBoneSample& a = s[k ? k - 1 : 0];
	const SSrmBoneSample* b = k && k < p.bone_count ? &s[k] : nullptr;
	const float f = b ? Fraction(MoveBegin(iv, a.t_us, b->t_us), b->t_us, t_us) : 0.f;
	uint32_t n = 0;
	for (uint32_t i = 0; i < a.count && n < (uint32_t)kMaxBones; ++i) {
		const SSrmBone& x = iv.bones[a.first + i];
		const SSrmBone* y = nullptr;
		for (uint32_t j = 0; b && f > 0.f && j < b->count && !y; ++j)
			if (iv.bones[b->first + j].bone == x.bone)
				y = &iv.bones[b->first + j];
		if (!y) {
			out[n++] = x;
			continue;
		}
		SSrmBone o;
		o.bone = x.bone;
		// Normalised linear: the shorter way, then length 1.
		const float d = x.rot[0] * y->rot[0] + x.rot[1] * y->rot[1] + x.rot[2] * y->rot[2] + x.rot[3] * y->rot[3];
		const float sign = d < 0.f ? -1.f : 1.f;
		float len = 0.f;
		for (int c = 0; c < 4; ++c) {
			o.rot[c] = Lerp(x.rot[c], sign * y->rot[c], f);
			len += o.rot[c] * o.rot[c];
		}
		len = sqrtf(len);
		for (int c = 0; c < 4 && len > 0.f; ++c)
			o.rot[c] /= len;
		for (int c = 0; c < 3; ++c)
			o.pos[c] = Lerp(x.pos[c], y->pos[c], f);
		out[n++] = o;
	}
	return n;
}

const SSrmPuppetEvent* EventAt(const SSrmInterval& iv, const SSrmPuppetTrack& p, uint32_t kind, uint64_t t_us)
{
	const SSrmPuppetEvent* e = iv.event + p.event_first;
	for (uint32_t i = UpTo(e, p.event_count, t_us); i-- > 0;)
		if (e[i].kind == kind)
			return &e[i];
	return nullptr;
}

uint32_t SpinsAt(const SSrmInterval& iv, const SSrmPuppetTrack& p, uint64_t t_us, SSrmSpin* out)
{
	const SSrmPuppetEvent* e = iv.event + p.event_first;
	const uint32_t next = UpTo(e, p.event_count, t_us);
	const SSrmPuppetEvent* const a = EventAt(iv, p, SPE_SPINS, t_us);
	if (!a || a->index >= iv.spin_lists)
		return 0;
	const SSrmSpinList& la = iv.spin_list[a->index];
	if (la.first > iv.spin_count || la.count > iv.spin_count - la.first || la.count > (uint32_t)kMaxSpins)
		return 0;
	memcpy(out, iv.spins + la.first, la.count * sizeof(SSrmSpin));
	const SSrmPuppetEvent* b = nullptr;
	for (uint32_t i = next; i < p.event_count && e[i].t_us <= t_us + kQuietUs && !b; ++i)
		if (e[i].kind == SPE_SPINS)
			b = &e[i];
	if (!b || b->index >= iv.spin_lists)
		return la.count;
	const SSrmSpinList& lb = iv.spin_list[b->index];
	if (lb.first > iv.spin_count || lb.count > iv.spin_count - lb.first)
		return la.count;
	const float f = Fraction(LookBegin(iv, p, a->t_us, b->t_us), b->t_us, t_us);
	for (uint32_t i = 0; i < la.count && f > 0.f; ++i)
		for (uint32_t j = 0; j < lb.count; ++j) {
			const SSrmSpin& y = iv.spins[lb.first + j];
			if (y.bone == out[i].bone && y.side == out[i].side) {
				Slerp(iv.spins[la.first + i].rot, y.rot, f, out[i].rot);
				break;
			}
		}
	return la.count;
}

uint32_t VisualAt(const SSrmInterval& iv, const SSrmPuppetTrack& p, uint64_t t_us)
{
	const SSrmPuppetEvent* e = EventAt(iv, p, SPE_VISUAL, t_us);
	return e && e->index < iv.visuals ? iv.visual[e->index] : p.visual;
}

bool LightAt(const SSrmInterval& iv, const SSrmLightTrack& l, uint64_t t_us, SSrmLightSample& out)
{
	const SSrmLightSample* s = iv.light_sample + l.s_first;
	const uint32_t k = UpTo(s, l.s_count, t_us);
	if (!k)
		return false;
	const SSrmLightSample& a = s[k - 1];
	out = a;
	if (k == l.s_count || (s[k].flags & LIF_CUT) || a.t_us == t_us)
		return true;
	const SSrmLightSample& b = s[k];
	const float f = ChangeFraction(a.t_us, b.t_us, t_us);
	for (int i = 0; i < 3; ++i) {
		out.pos[i] = Lerp(a.pos[i], b.pos[i], f);
		out.colour[i] = Lerp(a.colour[i], b.colour[i], f);
	}
	out.range = Lerp(a.range, b.range, f);
	out.cone = Lerp(a.cone, b.cone, f);
	Slerp(a.rot, b.rot, f, out.rot);
	return true;
}

void EffectAt(const SSrmInterval& iv, const SSrmEffectTrack& f, uint64_t t_us, SSrmEffectState& out)
{
	out.flags = f.flags;
	out.play_us = f.play_us;
	out.parent = UINT32_MAX;
	const SSrmEffectEvent* e = iv.effect_event + f.ev_first;
	const uint32_t n = UpTo(e, f.ev_count, t_us);
	for (uint32_t i = 0; i < n; ++i) {
		switch (e[i].kind) {
		case FX_PLAY:
			out.flags = (out.flags | EFF_PLAYING) & ~uint32_t(EFF_STOPPING);
			out.play_us = (int64_t)e[i].t_us;
			break;
		case FX_STOP:
			out.flags = (out.flags & ~uint32_t(EFF_PLAYING)) | EFF_STOPPING;
			break;
		case FX_PARENT:
			if (e[i].arg < iv.parents)
				out.parent = e[i].arg;
			break;
		}
	}
}

bool BulletAt(const SSrmBullet& b, uint64_t t_us, float pos[3])
{
	if (!Live(b.t0_us, b.t1_us, t_us))
		return false;
	const float s = (float)(int64_t)(t_us - b.t0_us) * 0.000001f * b.speed;
	for (int i = 0; i < 3; ++i)
		pos[i] = b.pos[i] + b.dir[i] * s;
	return true;
}

uint32_t WallmarksAt(const SSrmInterval& iv, uint64_t t_us, uint32_t* out, uint32_t cap)
{
	const uint32_t hi = UpTo(iv.wallmark, iv.wallmarks, t_us);
	uint32_t lo = hi;
	while (lo > 0 && iv.wallmark[lo - 1].t_us + kWallmarkReachUs > t_us)
		--lo;
	if (cap > (uint32_t)kWallmarksShown)
		cap = kWallmarksShown;
	if (hi - lo > cap)
		lo = hi - cap;
	for (uint32_t i = lo; i < hi; ++i)
		out[i - lo] = i;
	return hi - lo;
}

const SSrmVoiceEvent* VoiceAt(const SSrmInterval& iv, const SSrmVoiceTrack& v, uint64_t t_us)
{
	const uint32_t k = UpTo(iv.voice_event + v.ev_first, v.ev_count, t_us);
	return k ? &iv.voice_event[v.ev_first + k - 1] : nullptr;
}

const SSrmSndGlobals* GlobalsAt(const SSrmInterval& iv, uint64_t t_us)
{
	const uint32_t k = UpTo(iv.globals, iv.globals_count, t_us);
	return k ? &iv.globals[k - 1] : nullptr;
}

const SSrmHudSet* HudSetAt(const SSrmInterval& iv, uint64_t t_us)
{
	const uint32_t k = UpTo(iv.hud_set, iv.hud_sets, t_us);
	return k ? &iv.hud_set[k - 1] : nullptr;
}

// A model owns the records from its first set to the next model's set, including when those sets share a stamp.
// A change of visibility, FOV or bone mask preserves the model's existing animation and transform samples.
static bool HudRange(const SSrmInterval& iv, uint64_t t_us, uint32_t& a, uint32_t& b)
{
	const uint32_t k = UpTo(iv.hud_set, iv.hud_sets, t_us);
	if (!k || !(iv.hud_set[k - 1].flags & HUF_EXISTS))
		return false;
	const uint32_t visual = iv.hud_set[k - 1].visual;
	a = k - 1;
	b = k;
	while (a && iv.hud_set[a - 1].visual == visual && (iv.hud_set[a - 1].flags & HUF_EXISTS))
		--a;
	while (b < iv.hud_sets && iv.hud_set[b].visual == visual && (iv.hud_set[b].flags & HUF_EXISTS))
		++b;
	return true;
}

bool HudMoveAt(const SSrmInterval& iv, uint64_t t_us, float pos[3], float rot[4])
{
	uint32_t a, b;
	if (!HudRange(iv, t_us, a, b))
		return false;
	const uint32_t first = iv.hud_set[a].x_first;
	const uint32_t end = b < iv.hud_sets ? iv.hud_set[b].x_first : iv.hud_xs;
	return end > first && MoveAt(iv.hud_x + first, end - first, t_us, pos, rot);
}

bool HudBlendsAt(const SSrmInterval& iv, uint64_t t_us, int64_t e_us, SBlendState* out, uint32_t& count)
{
	count = 0;
	uint32_t a, b;
	if (!HudRange(iv, t_us, a, b))
		return false;
	const uint32_t first = iv.hud_set[a].blend_first;
	const uint32_t end = b < iv.hud_sets ? iv.hud_set[b].blend_first : iv.hud_blend_count;
	if (end <= first)
		return false;
	// The first blend record can arrive a tick later than HUDSET. Hold that pose until its clock is reached.
	const int64_t u = iv.blend_state[iv.hud_blend_first + first].u_us;
	count = BlendsAt(iv, iv.hud_blend_first + first, end - first, e_us < u ? u : e_us, out);
	return true;
}

static bool SamplePp(const SSrmInterval& iv, uint64_t t_us, float out[16], bool actor)
{
	const uint32_t k = UpTo(iv.pp, iv.pps, t_us);
	if (!k)
		return false;
	const SSrmPpSample& a = iv.pp[k - 1];
	// Grain switches on immediately, even at zero duality.
	// A normal ramp out of rest would show it 50 ms before the hit.
	if (actor && !ActorPpActive(a.value))
		return false;
	if (k == iv.pps || a.t_us == t_us || (actor && !ActorPpActive(iv.pp[k].value))) {
		memcpy(out, a.value, sizeof a.value);
		return true;
	}
	const SSrmPpSample& b = iv.pp[k];
	const float f = ChangeFraction(a.t_us, b.t_us, t_us);
	for (int i = 0; i < 16; ++i)
		out[i] = Lerp(a.value[i], b.value[i], f);
	return true;
}

bool PpAt(const SSrmInterval& iv, uint64_t t_us, float out[16])
{
	return SamplePp(iv, t_us, out, false);
}

bool ActorPpAt(const SSrmInterval& iv, uint64_t t_us, float out[16])
{
	return SamplePp(iv, t_us, out, true);
}

const SSrmWeather* WeatherAt(const SSrmInterval& iv, uint64_t t_us)
{
	const uint32_t k = UpTo(iv.weather, iv.weathers, t_us);
	return k ? &iv.weather[k - 1] : nullptr;
}

uint32_t BoltsAt(const SSrmInterval& iv, uint64_t t_us, uint32_t* out, uint32_t cap)
{
	uint32_t n = 0;
	const uint32_t hi = UpTo(iv.bolt, iv.bolts, t_us);
	for (uint32_t i = 0; i < hi && n < cap; ++i) {
		const uint64_t life = (uint64_t)(iv.bolt[i].life * 1000000.f);
		if (t_us - iv.bolt[i].t_us < life)
			out[n++] = i;
	}
	return n;
}

// --- the hash ---------------------------------------------------------------------------------

namespace {

struct SHash
{
	uint64_t h;
	SHash() : h(0xCBF29CE484222325ull) {}
	void Bytes(const void* p, size_t n)
	{
		const uint8_t* b = (const uint8_t*)p;
		for (size_t i = 0; i < n; ++i) {
			h ^= b[i];
			h *= 0x100000001B3ull;
		}
	}
	void U32(uint32_t v) { Bytes(&v, 4); }
	void U64(uint64_t v) { Bytes(&v, 8); }
	void F(const float* v, int n) { Bytes(v, n * sizeof(float)); }
	void Blend(const SBlendState& b)
	{
		U32(b.slot); U32(b.motion); U32(b.kind); U32(b.bone_or_part); U32(b.state); U32(b.flags);
		F(&b.amount, 1); F(&b.power, 1); F(&b.accrue, 1); F(&b.falloff, 1);
		F(&b.time_current, 1); F(&b.time_total, 1); F(&b.speed, 1);
	}
};

}	// namespace

uint64_t SceneHash(const SSrmInterval& iv, uint64_t t_us, int64_t e_us)
{
	SHash h;
	h.U64(t_us);
	SBlendState bl[kMaxBlends];
	SSrmBone bo[kMaxBones];
	float pos[3], rot[4];
	for (uint32_t i = 0; i < iv.puppets; ++i) {
		const SSrmPuppetTrack& p = iv.puppet[i];
		if (!Live(p.t0_us, p.t1_us, t_us))
			continue;
		h.U32(p.id); h.U32(p.cls); h.U32(p.section); h.U32(p.flags);
		h.U32(VisualAt(iv, p, t_us));
		if (PuppetAt(iv, p, t_us, pos, rot)) {
			h.F(pos, 3);
			h.F(rot, 4);
		}
		const uint32_t nb = BlendsAt(iv, p.blend_first, p.blend_count, e_us, bl);
		h.U32(nb);
		for (uint32_t k = 0; k < nb; ++k)
			h.Blend(bl[k]);
		const uint32_t nbo = BonesAt(iv, p, t_us, bo);
		h.U32(nbo);
		for (uint32_t k = 0; k < nbo; ++k) {
			h.U32(bo[k].bone);
			h.F(bo[k].rot, 4);
			h.F(bo[k].pos, 3);
		}
		if (const SSrmPuppetEvent* e = EventAt(iv, p, SPE_MASK, t_us))
			h.U64(iv.mask[e->index]);
		if (const SSrmPuppetEvent* e = EventAt(iv, p, SPE_POSE, t_us)) {
			h.U32(iv.pose[e->index].flags);
			h.U32(iv.pose[e->index].root_bone);
		}
		SSrmSpin sp[kMaxSpins];
		const uint32_t ns = SpinsAt(iv, p, t_us, sp);
		h.U32(ns);
		for (uint32_t k = 0; k < ns; ++k) {
			h.U32(sp[k].bone);
			h.U32(sp[k].side);
			h.F(sp[k].rot, 4);
		}
		if (const SSrmPuppetEvent* e = EventAt(iv, p, SPE_ATTACH, t_us)) {
			const SAttachment& a = iv.attach[e->index];
			h.U32(a.parent); h.U32(a.mode); h.Bytes(a.bones, 3);
			h.F(a.offset, 12);
		}
	}
	for (uint32_t i = 0; i < iv.lights; ++i) {
		SSrmLightSample s;
		if (!Live(iv.light[i].t0_us, iv.light[i].t1_us, t_us) || !LightAt(iv, iv.light[i], t_us, s))
			continue;
		h.U32(iv.light[i].id); h.U32(s.flags); h.F(s.pos, 3); h.F(s.rot, 4); h.F(&s.range, 1); h.F(&s.cone, 1);
		h.F(s.colour, 3); h.U32(s.texture);
	}
	for (uint32_t i = 0; i < iv.effects; ++i) {
		const SSrmEffectTrack& f = iv.effect[i];
		if (!Live(f.t0_us, f.t1_us, t_us))
			continue;
		SSrmEffectState s;
		EffectAt(iv, f, t_us, s);
		h.U32(f.id); h.U32(f.effect); h.U32(s.flags); h.U64((uint64_t)s.play_us);
		if (s.parent != UINT32_MAX) {
			h.F(iv.parent[s.parent].matrix, 12);
			h.F(iv.parent[s.parent].velocity, 3);
			h.U32(iv.parent[s.parent].flags);
		}
	}
	for (uint32_t i = 0; i < iv.bullets; ++i)
		if (BulletAt(iv.bullet[i], t_us, pos)) {
			h.U32(iv.bullet[i].id);
			h.F(pos, 3);
		}
	uint32_t idx[kWallmarksShown];
	const uint32_t nw = WallmarksAt(iv, t_us, idx, kWallmarksShown);
	h.U32(nw);
	for (uint32_t k = 0; k < nw; ++k) {
		const SSrmWallmark& w = iv.wallmark[idx[k]];
		h.U64(w.t_us); h.U32(w.texture); h.U32(w.triangle); h.F(w.point, 3); h.F(&w.size, 1);
	}
	for (uint32_t i = 0; i < iv.voices; ++i) {
		const SSrmVoiceTrack& v = iv.voice[i];
		const SSrmVoiceEvent* e = Live(v.t0_us, v.t1_us, t_us) ? VoiceAt(iv, v, t_us) : nullptr;
		if (!e)
			continue;
		h.U32(v.id); h.U32(v.sound); h.U32(v.flags); h.U32(v.puppet);
		h.U32(e->kind); h.U32(e->offset_ms); h.U64(e->offset_t_us); h.F(e->pos, 3); h.F(&e->volume, 1);
		h.F(&e->frequency, 1); h.U32(e->occlusion); h.U32(e->stopping);
	}
	if (const SSrmSndGlobals* g = GlobalsAt(iv, t_us)) {
		h.F(&g->effects, 1); h.F(&g->factor, 1); h.F(&g->music, 1); h.F(&g->master, 1); h.U32(g->paused);
	}
	if (const SSrmHudSet* s = HudSetAt(iv, t_us)) {
		h.U32(s->flags); h.U32(s->section); h.U32(s->visual); h.U64(s->bone_mask); h.F(&s->hud_fov, 1);
	}
	if (HudMoveAt(iv, t_us, pos, rot)) {
		h.F(pos, 3);
		h.F(rot, 4);
	}
	uint32_t nh;
	HudBlendsAt(iv, t_us, e_us, bl, nh);
	h.U32(nh);
	for (uint32_t k = 0; k < nh; ++k)
		h.Blend(bl[k]);
	float pp[16];
	if (PpAt(iv, t_us, pp))
		h.F(pp, 16);
	if (const SSrmWeather* w = WeatherAt(iv, t_us)) {
		h.U32(w->cycle); h.U32(w->effect); h.F(&w->effect_time, 1); h.F(&w->game_time, 1); h.F(&w->time_factor, 1);
		h.F(&w->wind, 1); h.F(&w->rain, 1);
	}
	uint32_t bi[16];
	const uint32_t nbo = BoltsAt(iv, t_us, bi, 16);
	h.U32(nbo);
	for (uint32_t k = 0; k < nbo; ++k) {
		h.U32(iv.bolt[bi[k]].model);
		h.F(iv.bolt[bi[k]].matrix, 12);
	}
	return h.h;
}

}	// namespace srmd
