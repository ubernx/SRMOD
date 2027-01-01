// The WORLD, ENV and HUD encoder of the recorder (SrmEncWorld.h; spec D.4, D.5, E.6, E.6a, E.9, E.12).

#include "SrmEncWorld.h"
#include "SrmEncEvidence.h"

#include <stdlib.h>
#include <string.h>

namespace srmd {

// A WFI_SPAWN item with its names, checked.
struct SWfSpawnView
{
	SWfSpawn s;
	const char* visual;
	const char* section;
};

namespace {

const uint32_t kPositionBits = 0x47C35000u;		// 100000.f: positions within 100 km (E.12)
const int32_t kMaxMm = 100000000;
const uint32_t kScratch = 8192;					// the longest body: BLENDS with 64 items (2 444 bytes)
const int64_t kRecorderClockMs = 66;			// the engine's own limit of one update (E.6a)
const float kClockTolerance = 0.0005f, kAmountTolerance = 0.002f;
const uint8_t kFreshTicks = 3;					// updated ticks in a row that end the recorder clock (E.6a)
const int32_t kCutMoveMm = 30000;				// a longer step between two X is a cut (E.6a WORLD X)
const float kCutLight = 8.f;					// metres, the same for a light

bool Finite(float v) { return (FloatBits(v) & 0x7F800000u) != 0x7F800000u; }
bool PositionOk(float v) { return (FloatBits(v) & 0x7FFFFFFFu) <= kPositionBits; }
bool InRange(float v, float low, float high) { return Finite(v) && v >= low && v <= high; }

// A value that has no valid value before it: a finite one is brought to the nearest limit, one that is not finite
// becomes 'none'. Counted.
float Clamp(float v, float low, float high, float none, uint32_t& replaced)
{
	if (InRange(v, low, high))
		return v;
	++replaced;
	if (!Finite(v))
		return none;
	return v < low ? low : high;
}

bool MatrixOk(const float* m, int n)
{
	for (int i = 0; i < n; ++i)
		if (!PositionOk(m[i]))
			return false;
	return true;
}

// Round to the nearest integer of 'unit' parts, within [low, high]. False: not finite or outside.
bool ToFixed(float v, float unit, int32_t low, int32_t high, int32_t& out)
{
	if (!Finite(v))
		return false;
	const float f = v * unit;
	if (!(f >= (float)low - 0.5f && f <= (float)high + 0.5f))
		return false;
	int32_t r = (int32_t)(f < 0.f ? f - 0.5f : f + 0.5f);
	out = r < low ? low : r > high ? high : r;
	return true;
}

// The orientation of rows i, j, k as the engine's Fquaternion::set gives it, packed with 'bits' per component.
uint64_t PackRows(const float* i, const float* j, const float* k, int bits)
{
	float q[4];
	CameraQuat(i, j, k, q);
	return QuatPack(q, bits);
}

bool SameBits(const float* a, const float* b, int n)
{
	for (int i = 0; i < n; ++i)
		if (FloatBits(a[i]) != FloatBits(b[i]))
			return false;
	return true;
}

bool SameAttachment(const SAttachment& a, const SAttachment& b)
{
	return a.parent == b.parent && a.mode == b.mode && !memcmp(a.bones, b.bones, 3) &&
		(a.mode == ATT_NONE || SameBits(a.offset, b.offset, 12));
}

// The fields of a blend that only a BLENDS record changes: all but the two clocks.
bool SameShape(const SBlendState& a, const SBlendState& b)
{
	return a.slot == b.slot && a.motion == b.motion && a.kind == b.kind && a.bone_or_part == b.bone_or_part &&
		a.state == b.state && a.flags == b.flags && FloatBits(a.power) == FloatBits(b.power) &&
		FloatBits(a.accrue) == FloatBits(b.accrue) && FloatBits(a.falloff) == FloatBits(b.falloff) &&
		FloatBits(a.time_total) == FloatBits(b.time_total) && FloatBits(a.speed) == FloatBits(b.speed);
}

float Abs(float v) { return v < 0.f ? -v : v; }

int FindSlot(const SBlendState* list, int n, uint8_t slot)
{
	for (int i = 0; i < n; ++i)
		if (list[i].slot == slot)
			return i;
	return -1;
}

uint32_t HashOf(uint32_t key) { return (key * 2654435761u) >> 19; }		// 13 bits: kHash = 8192

}	// namespace

// ---------------------------------------------------------------------------------------------
// The blend clock rule (E.6a), for WORLD and the HUD
// ---------------------------------------------------------------------------------------------

namespace {

enum EBlendOut { BO_NONE, BO_BLENDS, BO_TICK };

// The mirror after the rule, and the record that tells the reader about it.
struct SBlendStep
{
	SBlendState next[kMaxBlends];
	int count;
	uint32_t u_ms;
	int32_t age_ms;
	uint8_t flags;				// EBlendListFlag
	SBlendClock clocks[kMaxBlends];
	uint8_t clock_count;
	// Recorder clock: the slots whose blend the mirror's own step ended while the engine's list still holds them, with
	// their motion. Not written, not counted.
	uint64_t ended;
	uint32_t ended_motion[kMaxBlends];
};

bool SameMotion(const SBlendState& a, const SBlendState& b)
{
	return a.motion == b.motion && a.kind == b.kind && a.bone_or_part == b.bone_or_part;
}

// Whether the engine's blend is the one the mirror holds in this slot. A cycle the mirror fades out and the engine mixes
// in is another start of the same motion: only the game closes a cycle.
bool SameBlend(const SBlendState& mirror, const SBlendState& engine)
{
	return SameMotion(mirror, engine) &&
		!(mirror.kind == BLK_CYCLE && mirror.state == BLC_FALLOFF && engine.state != BLC_FALLOFF);
}

// Whether the engine still lists a blend that the mirror's own step ended. A cycle ends only when it fades out, so one that
// the engine mixes in or holds is another start.
bool StillEnded(const SBlendState& engine, uint64_t ended, const uint32_t* ended_motion)
{
	return (ended >> engine.slot & 1) && ended_motion[engine.slot] == engine.motion &&
		(engine.kind != BLK_CYCLE || engine.state == BLC_FALLOFF);
}

// What the game did to a blend of a model on the recorder clock: everything but the two clocks, in which the mirror is
// ahead. Its own steps also take it from accrue to fixed (an fx on to falloff) and end the play before the engine's do:
// these two never go back. True: something changed.
bool TakeShape(SBlendState& b, const SBlendState& e)
{
	const SBlendState old = b;
	b.power = e.power;
	b.accrue = e.accrue;
	b.falloff = e.falloff;
	b.time_total = e.time_total;
	b.speed = e.speed;
	b.flags = (uint8_t)((e.flags & ~BLF_PLAYING) | (b.flags & e.flags & BLF_PLAYING));
	if (e.state == BLC_FALLOFF)
		b.state = BLC_FALLOFF;
	return !SameShape(b, old);
}

// Whether the model is on the recorder clock at this tick (E.6a): from a tick at which the engine left it behind until
// the engine has updated it at three ticks in a row. One fresh tick comes from every new blend (IBlend_Create), and the
// engine's list then still holds the old clocks. tick: counts the world ticks.
bool OnRecorderClock(SRecorderClock& c, uint32_t update_time, uint32_t time_global, uint32_t tick)
{
	const bool moved = update_time != c.update_time, in_a_row = tick == c.tick + 1;
	c.update_time = update_time;
	c.tick = tick;
	if ((int32_t)(time_global - update_time) > kRecorderClockMs) {
		c.fresh_left = kFreshTicks;
		return true;
	}
	if (!c.fresh_left)
		return false;
	if (!moved || !in_a_row)
		c.fresh_left = kFreshTicks;
	if (moved)
		--c.fresh_left;
	return c.fresh_left != 0;
}

// 'have': the reader holds 'mirror' with its U. 'recorder_clock': the actor and the HUD model (they alone can run on the
// recorder clock); 'on_clock': this one does now. 'ended', 'ended_motion': the ended slots of the step before (SBlendStep).
EBlendOut BlendRule(const SBlendState* mirror, int n, bool have, uint32_t u_ms, const SBlendState* engine, int ne,
	uint32_t update_time, uint32_t time_global, bool recorder_clock, bool on_clock, uint64_t ended, const uint32_t* ended_motion,
	SBlendStep& s)
{
	s.flags = 0;
	s.clock_count = 0;
	s.ended = 0;
	int32_t engine_age = (int32_t)(time_global - update_time);
	if (engine_age < 0)
		engine_age = 0;

	if (have && recorder_clock && on_clock) {
		// The engine left the model behind: the mirror runs on by the whole time since its U, without the limit. Blends
		// that its own step ended stay ended while the engine's list holds their slot with the same motion (the engine
		// removes them only when it updates the model); blends the engine closed or gave another motion leave; new blends
		// of the engine come in at 0, at a fresh tick with the engine's clocks.
		const bool fresh = engine_age <= kRecorderClockMs;
		const int64_t step = (int64_t)(int32_t)(time_global - u_ms);
		bool changed = false;
		s.count = 0;
		for (int i = 0; i < n; ++i) {
			SBlendState b = mirror[i];
			bool over;
			AdvanceBlend(b, step * 1000, over);
			const int k = FindSlot(engine, ne, b.slot);
			const bool same = k >= 0 && SameBlend(mirror[i], engine[k]);
			if (over) {
				if (same) {
					s.ended |= 1ull << b.slot;
					s.ended_motion[b.slot] = b.motion;
				}
				continue;			// the reader's step ends it too
			}
			if (!same) {
				changed = true;
				continue;
			}
			if (TakeShape(b, engine[k]))
				changed = true;
			s.next[s.count++] = b;
		}
		for (int i = 0; i < ne; ++i) {
			const SBlendState& e = engine[i];
			const int k = FindSlot(mirror, n, e.slot);
			if (k >= 0 && SameBlend(mirror[k], e))
				continue;			// kept, or ended by this step
			if (StillEnded(e, ended, ended_motion)) {
				s.ended |= 1ull << e.slot;
				s.ended_motion[e.slot] = e.motion;
				continue;			// ended before: stays ended
			}
			SBlendState b = e;
			if (!fresh)
				b.time_current = 0.f;
			s.next[s.count++] = b;
			changed = true;
		}
		s.u_ms = time_global;
		s.age_ms = 0;
		s.flags = BLL_RECORDER_CLOCK;
		return changed ? BO_BLENDS : BO_TICK;
	}

	// A model that just left the recorder clock: the engine's list still holds the blends the mirror's own step ended, at
	// the engine's stale amount. They stay ended while their slot
	// holds the same motion, and are left out of the list compared and taken (review w1-laned-r2 A11).
	SBlendState kept[kMaxBlends];
	if (have && recorder_clock && ended) {
		int m = 0;
		for (int i = 0; i < ne; ++i) {
			const SBlendState& e = engine[i];
			if (StillEnded(e, ended, ended_motion)) {
				s.ended |= 1ull << e.slot;
				s.ended_motion[e.slot] = e.motion;
				continue;
			}
			kept[m++] = e;
		}
		engine = kept;
		ne = m;
	}

	s.u_ms = update_time;
	s.age_ms = engine_age;
	if (!have) {
		memcpy(s.next, engine, ne * sizeof(SBlendState));
		s.count = ne;
		return BO_BLENDS;
	}
	// The mirror stepped once by the gap between the two U, as the reader will.
	memcpy(s.next, mirror, n * sizeof(SBlendState));
	s.count = n;
	if (update_time != u_ms)
		AdvanceBlends(s.next, s.count, (int64_t)(int32_t)(update_time - u_ms) * 1000);
	bool shape = s.count == ne;
	for (int i = 0; shape && i < s.count; ++i) {
		const int k = FindSlot(engine, ne, s.next[i].slot);
		shape = k >= 0 && SameShape(s.next[i], engine[k]);
	}
	if (!shape) {
		memcpy(s.next, engine, ne * sizeof(SBlendState));
		s.count = ne;
		return BO_BLENDS;
	}
	bool clocks = false;
	for (int i = 0; i < s.count; ++i) {
		const SBlendState& e = engine[FindSlot(engine, ne, s.next[i].slot)];
		if (Abs(e.time_current - s.next[i].time_current) > kClockTolerance || Abs(e.amount - s.next[i].amount) > kAmountTolerance)
			clocks = true;
	}
	if (update_time == u_ms && !clocks)
		return BO_NONE;			// Update_LastTime stands and nothing moved
	if (clocks) {
		for (int i = 0; i < s.count; ++i) {
			const SBlendState& e = engine[FindSlot(engine, ne, s.next[i].slot)];
			s.next[i].time_current = e.time_current;
			s.next[i].amount = e.amount;
			s.clocks[i].time_current = e.time_current;
			s.clocks[i].amount = e.amount;
		}
		s.clock_count = (uint8_t)s.count;
		s.flags = BLL_CLOCKS;
	}
	return BO_TICK;
}

}	// namespace

// The blends of a fact as the format takes them: items that break a rule of E.12 are left out, values outside their
// limits are brought into them. Both count as replaced.
uint32_t CWorldEncoder::CleanBlends(const SWfBlend* in, uint32_t n, SBlendState* out)
{
	uint64_t slots = 0;
	uint32_t per_part[kMaxParts] = {}, fx = 0, kept = 0;
	for (uint32_t i = 0; i < n && i < kWfMaxBlends; ++i) {
		SWfBlend w;
		memcpy(&w, in + i, sizeof(w));
		const bool is_fx = w.kind == BLK_FX;
		if (w.slot >= kMaxBlends || (slots >> w.slot & 1) || w.kind > BLK_FX || w.state < BLC_FIXED || w.state > BLC_FALLOFF ||
			w.bone_or_part >= (is_fx ? kMaxBones : kMaxParts) || (is_fx ? fx : per_part[w.bone_or_part]) >= kMaxPartBlends) {
			++m_replaced;
			continue;
		}
		slots |= 1ull << w.slot;
		++(is_fx ? fx : per_part[w.bone_or_part]);
		SBlendState& b = out[kept++];
		b.slot = w.slot;
		b.motion = w.motion;
		b.kind = w.kind;
		b.bone_or_part = w.bone_or_part;
		b.state = w.state;
		b.flags = (uint8_t)(w.flags & (BLF_PLAYING | BLF_STOP_AT_END));
		const float most = is_fx ? (float)kMaxFxPower : 1.001f;
		b.amount = Clamp(w.amount, 0.f, most, 0.f, m_replaced);
		b.power = Clamp(w.power, 0.f, most, 0.f, m_replaced);
		b.accrue = Clamp(w.accrue, 0.f, 1000.f, 0.f, m_replaced);
		b.falloff = Clamp(w.falloff, 0.f, 1000.f, 0.f, m_replaced);
		b.time_current = Clamp(w.time_current, 0.f, 1000000.f, 0.f, m_replaced);
		b.time_total = Clamp(w.time_total, 0.f, 3600.f, 0.f, m_replaced);
		b.speed = Clamp(w.speed, -16.f, 16.f, 0.f, m_replaced);
	}
	if (n > kWfMaxBlends)
		m_replaced += n - kWfMaxBlends;
	return kept;
}

// ---------------------------------------------------------------------------------------------
// Life of the encoder
// ---------------------------------------------------------------------------------------------

CWorldEncoder::CWorldEncoder()
	: m_order(nullptr), m_free(nullptr), m_hash(nullptr), m_blend_free(nullptr), m_spin_free(nullptr), m_bone_free(nullptr),
	  m_live(0), m_free_count(0), m_blend_free_count(0), m_spin_free_count(0), m_bone_free_count(0),
	  m_next_id(1), m_gen(1), m_ticks(0), m_cut_actor(false), m_time_global(0), m_scratch(nullptr), m_light_count(0), m_next_light(1),
	  m_have_weather(false), m_hud_set_written(false), m_hud_due(false), m_have_hudx(false),
	  m_hud_blend_count(0), m_hud_have_blends(false), m_hud_u_ms(0), m_hud_ended(0), m_replaced(0), m_over(0)
{
	memset(&m_weather, 0, sizeof(m_weather));
	memset(&m_hud_set, 0, sizeof(m_hud_set));
	memset(&m_hudx, 0, sizeof(m_hudx));
	memset(m_hud_ended_motion, 0, sizeof(m_hud_ended_motion));
	memset(&m_hud_clock, 0, sizeof(m_hud_clock));
}

CWorldEncoder::~CWorldEncoder()
{
	free(m_order);
	free(m_free);
	free(m_hash);
	free(m_blend_free);
	free(m_spin_free);
	free(m_bone_free);
	free(m_scratch);
}

bool CWorldEncoder::Allocate()
{
	if (m_hash)
		return true;
	m_order = (uint16_t*)calloc(kMaxPuppets, sizeof(uint16_t));
	m_free = (uint16_t*)calloc(kMaxPuppets, sizeof(uint16_t));
	m_blend_free = (uint16_t*)calloc(kPuppetBlendSets, sizeof(uint16_t));
	m_spin_free = (uint16_t*)calloc(kPuppetSpinSets, sizeof(uint16_t));
	m_bone_free = (uint16_t*)calloc(kPuppetBoneSets, sizeof(uint16_t));
	m_scratch = (uint8_t*)malloc(kScratch);
	m_hash = (uint16_t*)calloc(kHash, sizeof(uint16_t));
	if (m_order && m_free && m_blend_free && m_spin_free && m_bone_free && m_scratch && m_hash)
		return true;
	free(m_order); free(m_free); free(m_blend_free); free(m_spin_free); free(m_bone_free); free(m_scratch); free(m_hash);
	m_order = m_free = m_hash = m_blend_free = m_spin_free = m_bone_free = nullptr;
	m_scratch = nullptr;
	return false;
}

template <class P> int CWorldEncoder::Take(P& pieces, uint16_t* free_list, uint32_t& free_count)
{
	if (!free_count || !pieces.Ensure(free_list[free_count - 1])) {
		++m_over;
		return -1;
	}
	return free_list[--free_count];
}

size_t CWorldEncoder::TableBytes() const
{
	size_t n = m_puppet.Bytes() + m_blend_sets.Bytes() + m_spin_sets.Bytes() + m_bone_sets.Bytes();
	if (m_hash)
		n += (2 * kMaxPuppets + kPuppetBlendSets + kPuppetSpinSets + kPuppetBoneSets + kHash) * sizeof(uint16_t) + kScratch;
	return n;
}

void CWorldEncoder::Cut()
{
	m_cut_actor = true;
}

void CWorldEncoder::TakeStart(CGroupOut&)
{
	m_next_id = 1;
	m_next_light = 1;
	m_replaced = m_over = 0;
	m_time_global = 0;
	Reset();
}

void CWorldEncoder::Epoch(uint32_t, CGroupOut&)
{
	// Every table of the encoder lives inside one epoch; the reader forgets them too, so nothing is written.
	Reset();
}

void CWorldEncoder::Reset()
{
	if (!Allocate()) {
		m_live = 0;
		return;
	}
	m_live = 0;
	m_free_count = kMaxPuppets;
	for (uint32_t i = 0; i < kMaxPuppets; ++i)
		m_free[i] = (uint16_t)(kMaxPuppets - 1 - i);
	for (uint32_t i = 0; i < kHash; ++i)
		m_hash[i] = kNone;
	m_blend_free_count = kPuppetBlendSets;
	for (uint32_t i = 0; i < kPuppetBlendSets; ++i)
		m_blend_free[i] = (uint16_t)(kPuppetBlendSets - 1 - i);
	m_spin_free_count = kPuppetSpinSets;
	for (uint32_t i = 0; i < kPuppetSpinSets; ++i)
		m_spin_free[i] = (uint16_t)(kPuppetSpinSets - 1 - i);
	m_bone_free_count = kPuppetBoneSets;
	for (uint32_t i = 0; i < kPuppetBoneSets; ++i)
		m_bone_free[i] = (uint16_t)(kPuppetBoneSets - 1 - i);
	++m_gen;
	m_cut_actor = false;
	memset(&m_hud_clock, 0, sizeof(m_hud_clock));
	m_light_count = 0;
	m_have_weather = false;
	m_hud_set_written = m_hud_due = m_have_hudx = m_hud_have_blends = false;
	m_hud_blend_count = 0;
	m_hud_ended = 0;
}

void CWorldEncoder::Idle(uint64_t t_us, CGroupOut& out)
{
	if (m_over) {
		SEvtNote note = { NOTE_PUPPET_LIMIT, m_over };
		m_over = 0;
		Emit(out, BT_EVT, t_us, EVT_NOTE, note);
	}
	if (m_replaced) {
		SEvtNote note = { NOTE_NOT_FINITE, m_replaced };
		m_replaced = 0;
		Emit(out, BT_EVT, t_us, EVT_NOTE, note);
	}
}

void CWorldEncoder::TakeEnd(CGroupOut& out)
{
	Idle(out.Now(), out);
}

// ---------------------------------------------------------------------------------------------
// Records
// ---------------------------------------------------------------------------------------------

template <class T> bool CWorldEncoder::Emit(CGroupOut& out, uint8_t block, uint64_t t_us, uint8_t type, const T& v)
{
	if (!m_scratch)
		return false;
	const size_t n = Encode(v, m_scratch, kScratch);
	if (!n) {
		// Cannot happen with the values checked here; counted as lost if it does.
		out.Put(block, t_us, type, 0, (size_t)-1);
		return false;
	}
	if (block == BT_WORLD)
		return PutWorld(out, t_us, type, m_scratch, n);
	// The HUD never opens a CAM block: the C of the evidence encoder takes its base from the C before it in the
	// block, and only sees a block start that it makes itself.
	if (block == BT_CAM && out.BlockStart(BT_CAM))
		return false;
	return out.Put(block, t_us, type, m_scratch, n);
}

bool CWorldEncoder::PutWorld(CGroupOut& out, uint64_t t_us, uint8_t type, const uint8_t* body, size_t n)
{
	if (out.BlockStart(BT_WORLD))
		++m_gen;			// a new block: every X base is zero again
	return out.Put(BT_WORLD, t_us, type, body, n);
}

// The dwTimeGlobal a reader pairs with a record written now: that of the last FRAME fact (E.6a; the reader takes
// the dwTimeGlobal of the last F before the record). Without one, the newest of a world fact.
uint32_t CWorldEncoder::KeyTime(const CGroupOut& out) const
{
	uint32_t ms;
	return out.TimeGlobal(ms) ? ms : m_time_global;
}

float CWorldEncoder::Keep(float v, float low, float high, float last)
{
	if (InRange(v, low, high))
		return v;
	++m_replaced;
	return last;
}

// ---------------------------------------------------------------------------------------------
// The puppet table
// ---------------------------------------------------------------------------------------------

uint32_t CWorldEncoder::Slot(uint32_t key) const
{
	uint32_t s = HashOf(key);
	while (m_hash[s] != kNone && m_puppet[m_hash[s]].key != key)
		s = (s + 1) & (kHash - 1);
	return s;
}

int CWorldEncoder::Find(uint32_t key) const
{
	if (!m_hash || !key)
		return -1;
	const uint32_t s = Slot(key);
	return m_hash[s] == kNone ? -1 : m_hash[s];
}

uint32_t CWorldEncoder::PuppetOf(uint32_t key) const
{
	const int i = Find(key);
	return i < 0 ? 0 : m_puppet[i].id;
}

// A few calls per second at most (a sound starts, the actor is hit): a walk over the live puppets is enough. The
// newest first: within one fact a new object can stand beside the one whose address it got.
uint32_t CWorldEncoder::KeyOf(uint32_t object) const
{
	if (object)
		for (uint32_t i = m_live; i-- > 0;)
			if (m_puppet[m_order[i]].object == object)
				return m_puppet[m_order[i]].key;
	return 0;
}

void CWorldEncoder::HashInsert(uint32_t key, uint16_t index)
{
	m_hash[Slot(key)] = index;
}

void CWorldEncoder::HashRemove(uint32_t key)
{
	uint32_t s = Slot(key);
	if (m_hash[s] == kNone)
		return;
	m_hash[s] = kNone;
	// Shift back the entries behind it whose search would pass the hole.
	for (uint32_t j = (s + 1) & (kHash - 1); m_hash[j] != kNone; j = (j + 1) & (kHash - 1)) {
		const uint32_t home = HashOf(m_puppet[m_hash[j]].key);
		const bool between = s <= j ? (home > s && home <= j) : (home > s || home <= j);
		if (between)
			continue;
		m_hash[s] = m_hash[j];
		m_hash[j] = kNone;
		s = j;
	}
}

// Takes a live slot out of the order by id (binary search: the order rises).
void CWorldEncoder::Unorder(uint16_t index)
{
	const uint32_t id = m_puppet[index].id;
	uint32_t lo = 0, hi = m_live;
	while (lo < hi) {
		const uint32_t mid = (lo + hi) / 2;
		if (m_puppet[m_order[mid]].id < id)
			lo = mid + 1;
		else
			hi = mid;
	}
	if (lo < m_live && m_order[lo] == index) {
		memmove(m_order + lo, m_order + lo + 1, (m_live - lo - 1) * sizeof(uint16_t));
		--m_live;
	}
}

void CWorldEncoder::Despawn(int index, uint64_t t_us, CGroupOut& out, bool write)
{
	// Children first: they have higher ids, and a reader must never hold a child without its parent.
	for (uint32_t i = m_live; i-- > 0;)
		if (i < m_live && m_puppet[m_order[i]].parent == (uint16_t)index)
			Despawn(m_order[i], t_us, out, write);
	SPuppet& p = m_puppet[index];
	if (write) {
		SWorldDespawn d = { p.id };
		Emit(out, BT_WORLD, t_us, WORLD_DESPAWN, d);
	}
	if (p.blends != kNone)
		m_blend_free[m_blend_free_count++] = p.blends;
	if (p.spins != kNone)
		m_spin_free[m_spin_free_count++] = p.spins;
	if (p.bones != kNone)
		m_bone_free[m_bone_free_count++] = p.bones;
	p.blends = p.spins = p.bones = kNone;
	HashRemove(p.key);
	Unorder((uint16_t)index);
	m_free[m_free_count++] = (uint16_t)index;
	p.key = 0;
}

void CWorldEncoder::DespawnAll(uint64_t t_us, CGroupOut& out, bool write)
{
	while (m_live)
		Despawn(m_order[m_live - 1], t_us, out, write);
}

bool CWorldEncoder::PutSpawn(SPuppet& p, uint64_t t_us, CGroupOut& out)
{
	SWorldSpawn s;
	s.puppet = p.id;
	s.cls = p.cls;
	s.visual = p.visual;
	s.section = p.section;
	s.flags = p.flags;
	s.attachment = p.attachment;
	s.attachment.parent = p.parent == kNone ? 0 : m_puppet[p.parent].id;
	return Emit(out, BT_WORLD, t_us, WORLD_SPAWN, s);
}

// Everything the reader needs of one puppet: the SPAWN and the records of its present state.
void CWorldEncoder::WriteFull(SPuppet& p, uint64_t t_us, CGroupOut& out, bool cut)
{
	PutSpawn(p, t_us, out);
	if (p.have_mask) {
		SWorldMask m = { p.id, p.mask };
		Emit(out, BT_WORLD, t_us, WORLD_MASK, m);
	}
	if (p.have_pose) {
		SWorldPose m = { p.id, p.pose_flags, p.root };
		Emit(out, BT_WORLD, t_us, WORLD_POSE, m);
	}
	if (p.have_blends && p.blends != kNone) {
		SWorldBlends b;
		b.puppet = p.id;
		b.blends.age_ms = (int32_t)(KeyTime(out) - p.u_ms);
		b.blends.flags = 0;
		b.blends.count = p.blend_count;
		b.blends.items = m_blend_sets[p.blends].b;
		p.have_blends = Emit(out, BT_WORLD, t_us, WORLD_BLENDS, b);
		if (p.have_blends)
			p.u_ms = KeyTime(out) - (uint32_t)b.blends.age_ms;
	}
	if (p.have_spins && p.spin_count && p.spins != kNone) {
		SWorldSpins s = { p.id, p.spin_count, m_spin_sets[p.spins].s };
		Emit(out, BT_WORLD, t_us, WORLD_SPINS, s);
	}
	if (p.bones != kNone && p.bone_count) {
		SWorldBones b = { p.id, p.bone_count, m_bone_sets[p.bones].b };
		Emit(out, BT_WORLD, t_us, WORLD_BONES, b);
	}
	if (p.have_x && p.parent == kNone) {
		if (out.BlockStart(BT_WORLD))
			++m_gen;
		SWorldX zero;
		memset(&zero, 0, sizeof(zero));
		SWorldX x = p.x;
		x.puppet = p.id;
		x.flags = cut ? (uint8_t)MVF_CUT : (uint8_t)0;
		const SWorldX& base = p.base_gen == m_gen ? p.base : zero;
		const size_t n = Encode(x, base, m_scratch, kScratch);
		if (n && PutWorld(out, t_us, WORLD_X, m_scratch, n)) {
			p.base = x;
			p.base_gen = m_gen;
		}
	}
}

int CWorldEncoder::Spawn(const SWfSpawnView& v, int parent, uint64_t t_us, CGroupOut& out)
{
	if (m_live >= kMaxPuppets || !m_free_count || !m_puppet.Ensure(m_free[m_free_count - 1])) {
		++m_over;
		return -1;
	}
	const uint32_t visual = out.Dict(DK_VISUAL, v.visual, v.s.visual_len);
	const uint32_t section = out.Dict(DK_SECTION, v.section, v.s.section_len);
	if (!visual || !section)
		return -1;				// refused and counted by the dictionary (NOTE 6)
	const uint16_t index = m_free[--m_free_count];
	SPuppet& p = m_puppet[index];
	memset(&p, 0, sizeof(p));
	p.key = v.s.h.key;
	p.id = m_next_id++;
	p.parent_key = v.s.parent_key;
	p.object = v.s.object;
	p.parent = parent < 0 ? (uint16_t)kNone : (uint16_t)parent;
	p.cls = v.s.cls <= PC_CROW ? v.s.cls : (uint8_t)PC_OTHER;
	p.flags = (uint8_t)(v.s.flags & (PUF_CASTS_SHADOW | PUF_RECEIVES_SHADOW | PUF_ACTOR));
	p.visual = visual;
	p.section = section;
	p.blends = p.spins = p.bones = kNone;
	p.seen = true;
	if (parent >= 0) {
		p.attachment.mode = v.s.attach <= WFA_HANDS ? v.s.attach : (uint8_t)WFA_NONE;
		const int used = p.attachment.mode == ATT_HANDS ? 3 : p.attachment.mode == ATT_BONE ? 1 : 0;
		for (int i = 0; i < 3; ++i)
			p.attachment.bones[i] = i < used && v.s.bones[i] < kMaxBones ? v.s.bones[i] : 0;
		for (int i = 0; i < used; ++i)
			if (v.s.bones[i] >= kMaxBones)
				++m_replaced;
		if (MatrixOk(v.s.offset, 12))
			memcpy(p.attachment.offset, v.s.offset, sizeof(p.attachment.offset));
		else {
			++m_replaced;
			p.attachment.offset[0] = p.attachment.offset[4] = p.attachment.offset[8] = 1.f;
		}
	}
	HashInsert(p.key, index);
	m_order[m_live++] = index;		// the highest id so far
	PutSpawn(p, t_us, out);
	return index;
}

// A puppet that has to come back under a new id (its new parent has a higher one), with its children.
void CWorldEncoder::Respawn(int index, uint64_t t_us, CGroupOut& out)
{
	uint16_t tree[kMaxPuppets];
	uint32_t n = 0;
	tree[n++] = (uint16_t)index;
	for (uint32_t k = 0; k < n; ++k)
		for (uint32_t i = 0; i < m_live; ++i)
			if (m_puppet[m_order[i]].parent == tree[k])
				tree[n++] = m_order[i];
	// Out of the reader, children first.
	for (uint32_t k = n; k-- > 0;) {
		SPuppet& p = m_puppet[tree[k]];
		SWorldDespawn d = { p.id };
		Emit(out, BT_WORLD, t_us, WORLD_DESPAWN, d);
		Unorder(tree[k]);
	}
	// Back with new ids, parents first.
	for (uint32_t k = 0; k < n; ++k) {
		SPuppet& p = m_puppet[tree[k]];
		p.id = m_next_id++;
		p.base_gen = 0;
		m_order[m_live++] = tree[k];
		WriteFull(p, t_us, out, true);
	}
}

void CWorldEncoder::SpawnItem(int& index, const SWfSpawnView& v, uint64_t t_us, CGroupOut& out)
{
	int parent = -1;
	if (v.s.parent_key && v.s.parent_key != v.s.h.key) {
		parent = Find(v.s.parent_key);
		if (parent < 0) {
			// The parent is not known (yet): such a child cannot be shown. The capture's refresh brings it again.
			if (index >= 0)
				Despawn(index, t_us, out, true);
			index = -1;
			return;
		}
	}
	if (index < 0) {
		index = Spawn(v, parent, t_us, out);
		return;
	}
	SPuppet& p = m_puppet[index];
	p.seen = true;
	const uint8_t cls = v.s.cls <= PC_CROW ? v.s.cls : (uint8_t)PC_OTHER;
	const uint8_t flags = (uint8_t)(v.s.flags & (PUF_CASTS_SHADOW | PUF_RECEIVES_SHADOW | PUF_ACTOR));
	const uint32_t section = out.Dict(DK_SECTION, v.section, v.s.section_len);
	if (cls != p.cls || flags != p.flags || section != p.section) {
		// Another kind of thing under the same key: a new puppet.
		Despawn(index, t_us, out, true);
		index = Spawn(v, parent, t_us, out);
		return;
	}
	const uint32_t visual = out.Dict(DK_VISUAL, v.visual, v.s.visual_len);
	if (!visual) {
		Despawn(index, t_us, out, true);
		index = -1;
		return;
	}
	if (visual != p.visual) {
		SWorldVisual r = { p.id, visual };
		if (Emit(out, BT_WORLD, t_us, WORLD_VISUAL, r))
			p.visual = visual;
	}
	SAttachment a;
	memset(&a, 0, sizeof(a));
	if (parent >= 0) {
		a.mode = v.s.attach <= WFA_HANDS ? v.s.attach : (uint8_t)WFA_NONE;
		const int used = a.mode == ATT_HANDS ? 3 : a.mode == ATT_BONE ? 1 : 0;
		for (int i = 0; i < used; ++i)
			a.bones[i] = v.s.bones[i] < kMaxBones ? v.s.bones[i] : p.attachment.bones[i];
		if (MatrixOk(v.s.offset, 12))
			memcpy(a.offset, v.s.offset, sizeof(a.offset));
		else {
			++m_replaced;
			memcpy(a.offset, p.attachment.offset, sizeof(a.offset));
		}
	}
	const uint16_t new_parent = parent < 0 ? (uint16_t)kNone : (uint16_t)parent;
	a.parent = p.parent;				// compared as slots
	SAttachment old = p.attachment;
	old.parent = p.parent;
	if (new_parent == p.parent && SameAttachment(a, old))
		return;
	const bool was_free = p.parent == kNone;
	p.parent = new_parent;
	p.parent_key = v.s.parent_key;
	p.attachment = a;
	if (p.parent != kNone && m_puppet[p.parent].id > p.id) {
		Respawn(index, t_us, out);
		return;
	}
	if (p.parent == kNone && !was_free)
		p.have_x = false;				// back on its own: the next X is a cut
	SWorldAttach r;
	r.puppet = p.id;
	r.attachment = a;
	r.attachment.parent = p.parent == kNone ? 0 : m_puppet[p.parent].id;
	Emit(out, BT_WORLD, t_us, WORLD_ATTACH, r);
}

void CWorldEncoder::Move(SPuppet& p, const float m[12], uint64_t t_us, CGroupOut& out)
{
	if (p.parent != kNone)
		return;							// a puppet with a parent has no X records
	SWorldX x;
	x.puppet = p.id;
	x.flags = 0;
	bool ok = MatrixOk(m, 12);
	for (int i = 0; ok && i < 3; ++i)
		ok = ToFixed(m[9 + i], 1000.f, -kMaxMm, kMaxMm, x.position[i]);
	if (!ok) {
		// The last valid X stands. A crow is no fault of the recorder: the engine flies it with values it never set
		// (report P17), and after some loads every crow of the level has a matrix that is not finite.
		if (p.cls != PC_CROW)
			++m_replaced;
		return;
	}
	x.rotation = PackRows(m, m + 3, m + 6, 15);
	if (p.have_x && !memcmp(x.position, p.x.position, sizeof(x.position)) && x.rotation == p.x.rotation)
		return;
	// A cut (E.6a): the first X, also after a parent; the actor's first X behind a teleport; a step no body makes in a tick.
	const bool teleported = m_cut_actor && (p.flags & PUF_ACTOR) != 0;
	if (!p.have_x || teleported)
		x.flags = MVF_CUT;
	else {
		int64_t far2 = 0;
		for (int i = 0; i < 3; ++i) {
			const int64_t d = (int64_t)x.position[i] - p.x.position[i];
			far2 += d * d;
		}
		if (far2 > (int64_t)kCutMoveMm * kCutMoveMm)
			x.flags = MVF_CUT;
	}
	if (out.BlockStart(BT_WORLD))
		++m_gen;
	SWorldX zero;
	memset(&zero, 0, sizeof(zero));
	const SWorldX& base = p.base_gen == m_gen ? p.base : zero;
	const size_t n = Encode(x, base, m_scratch, kScratch);
	if (!n) {
		out.Put(BT_WORLD, t_us, WORLD_X, 0, (size_t)-1);
		return;
	}
	if (!PutWorld(out, t_us, WORLD_X, m_scratch, n))
		return;
	p.base = x;
	p.base_gen = m_gen;
	p.x = x;
	p.have_x = true;
	if (teleported)
		m_cut_actor = false;
}

void CWorldEncoder::Skel(SPuppet& p, const SWfSkel& s, uint64_t t_us, CGroupOut& out)
{
	if (!p.have_mask || s.mask != p.mask) {
		SWorldMask m = { p.id, s.mask };
		if (Emit(out, BT_WORLD, t_us, WORLD_MASK, m)) {
			p.mask = s.mask;
			p.have_mask = true;
		}
	}
	uint8_t root = p.have_pose ? p.root : 0;
	if (s.root < kMaxBones)
		root = (uint8_t)s.root;
	else
		++m_replaced;
	const uint8_t flags = (uint8_t)(s.flags & (WSF_ANIMATED | WSF_PHYSICS));
	if (!p.have_pose || root != p.root || flags != p.pose_flags) {
		SWorldPose m = { p.id, flags, root };
		if (Emit(out, BT_WORLD, t_us, WORLD_POSE, m)) {
			p.root = root;
			p.pose_flags = flags;
			p.have_pose = true;
		}
	}
}

void CWorldEncoder::Spins(SPuppet& p, const SWfSpin* items, uint32_t count, uint64_t t_us, CGroupOut& out)
{
	SSpin list[kMaxSpins];
	uint8_t n = 0;
	for (uint32_t i = 0; i < count; ++i) {
		SWfSpin w;
		memcpy(&w, items + i, sizeof(w));
		if (i >= kMaxSpins || w.bone >= kMaxBones || w.side > 1 || !MatrixOk(w.m, 9)) {
			++m_replaced;
			continue;
		}
		list[n].bone = w.bone;
		list[n].side = w.side;
		list[n].turn = PackRows(w.m, w.m + 3, w.m + 6, 15);
		++n;
	}
	bool same = p.have_spins && n == p.spin_count;
	const SSpin* old = p.spins != kNone ? m_spin_sets[p.spins].s : nullptr;
	for (uint8_t i = 0; same && i < n; ++i)
		same = list[i].bone == old[i].bone && list[i].side == old[i].side && list[i].turn == old[i].turn;
	if (same)
		return;
	if (n && p.spins == kNone) {
		const int set = Take(m_spin_sets, m_spin_free, m_spin_free_count);
		if (set < 0)
			return;
		p.spins = (uint16_t)set;
	}
	SWorldSpins r = { p.id, n, list };
	if (Emit(out, BT_WORLD, t_us, WORLD_SPINS, r)) {
		if (n)
			memcpy(m_spin_sets[p.spins].s, list, n * sizeof(SSpin));
		p.spin_count = n;
		p.have_spins = true;
	}
}

void CWorldEncoder::Bones(SPuppet& p, const SWfBone* items, uint32_t count, uint64_t t_us, CGroupOut& out)
{
	SBonePose list[kMaxBones];
	uint8_t n = 0;
	uint64_t seen = 0;
	for (uint32_t i = 0; i < count; ++i) {
		SWfBone w;
		memcpy(&w, items + i, sizeof(w));
		int32_t pos[3];
		bool ok = i < kMaxBones && w.bone < kMaxBones && !(seen >> w.bone & 1) && MatrixOk(w.m, 12);
		for (int k = 0; ok && k < 3; ++k)
			ok = ToFixed(w.m[9 + k], 2000.f, -32768, 32767, pos[k]);
		if (!ok) {
			++m_replaced;
			continue;
		}
		seen |= 1ull << w.bone;
		SBonePose& b = list[n++];
		b.bone = w.bone;
		b.rotation = (uint32_t)PackRows(w.m, w.m + 3, w.m + 6, 10);
		for (int k = 0; k < 3; ++k)
			b.position[k] = (int16_t)pos[k];
	}
	if (p.bones == kNone) {
		if (!n)
			return;
		const int set = Take(m_bone_sets, m_bone_free, m_bone_free_count);
		if (set < 0)
			return;
		p.bones = (uint16_t)set;
		p.bone_count = 0;
	} else if (n == p.bone_count) {
		const SBonePose* old = m_bone_sets[p.bones].b;
		bool same = true;
		for (uint8_t i = 0; same && i < n; ++i)
			same = old[i].bone == list[i].bone && old[i].rotation == list[i].rotation && !memcmp(old[i].position, list[i].position, 6);
		if (same)
			return;
	}
	SWorldBones r = { p.id, n, list };
	if (!Emit(out, BT_WORLD, t_us, WORLD_BONES, r))
		return;
	if (!n) {
		m_bone_free[m_bone_free_count++] = p.bones;
		p.bones = kNone;
		p.bone_count = 0;
		return;
	}
	memcpy(m_bone_sets[p.bones].b, list, n * sizeof(SBonePose));
	p.bone_count = n;
}

// ---------------------------------------------------------------------------------------------
// Facts
// ---------------------------------------------------------------------------------------------

void CWorldEncoder::Fact(uint16_t ring_type, uint64_t t_us, const void* p, uint32_t n, CGroupOut& out)
{
	if (!m_hash)
		return;
	const uint8_t* b = static_cast<const uint8_t*>(p);
	switch (ring_type) {
	case WF_TICK: Tick(b, n, t_us, out); break;
	case WF_LIGHTS: Lights(b, n, t_us, out); break;
	case WF_WEATHER: Weather(b, n, t_us, out); break;
	case WF_HUD: Hud(b, n, t_us, out); break;
	default: out.Put(BT_WORLD, t_us, 0, 0, (size_t)-1); break;		// counted as lost
	}
}

void CWorldEncoder::Tick(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out)
{
	SWfTickHead h;
	if (n < sizeof(h))
		return;
	memcpy(&h, p, sizeof(h));
	m_time_global = h.time_global;
	++m_ticks;
	if (h.flags & WTF_FIRST)
		DespawnAll(t_us, out, true);		// normally empty: the epoch has just begun
	for (uint32_t i = 0; i < m_live; ++i)
		m_puppet[m_order[i]].seen = false;

	const uint8_t* at = p + sizeof(h);
	uint32_t left = n - (uint32_t)sizeof(h);
	if (h.bytes < left)
		left = h.bytes;
	uint32_t key = 0;
	int index = -1;
	for (uint32_t i = 0; i < h.count; ++i) {
		SWfItem it;
		if (left < sizeof(it))
			break;
		memcpy(&it, at, sizeof(it));
		if (it.bytes < sizeof(it) || it.bytes > left || it.bytes % kWfAlign || !it.key)
			break;
		const uint8_t* const body = at;
		at += it.bytes;
		left -= it.bytes;
		if (it.key != key) {
			key = it.key;
			index = Find(key);
		}
		if (index >= 0)
			m_puppet[index].seen = true;
		switch (it.kind) {
		case WFI_LIVE:
			break;
		case WFI_SPAWN: {
			SWfSpawnView v;
			if (it.bytes < sizeof(v.s))
				break;
			memcpy(&v.s, body, sizeof(v.s));
			if (v.s.visual_len > kWfNameMax || v.s.section_len > kWfNameMax ||
				sizeof(v.s) + v.s.visual_len + v.s.section_len > it.bytes)
				break;
			v.visual = (const char*)body + sizeof(v.s);
			v.section = v.visual + v.s.visual_len;
			SpawnItem(index, v, t_us, out);
			break;
		}
		case WFI_MOVE: {
			SWfMove v;
			if (index >= 0 && it.bytes >= sizeof(v)) {
				memcpy(&v, body, sizeof(v));
				Move(m_puppet[index], v.m, t_us, out);
			}
			break;
		}
		case WFI_SKEL: {
			SWfSkel v;
			if (index >= 0 && it.bytes >= sizeof(v)) {
				memcpy(&v, body, sizeof(v));
				Skel(m_puppet[index], v, t_us, out);
			}
			break;
		}
		case WFI_BLENDS: {
			SWfBlends v;
			if (index < 0 || it.bytes < sizeof(v))
				break;
			memcpy(&v, body, sizeof(v));
			if (v.count > kWfMaxBlends || sizeof(v) + v.count * sizeof(SWfBlend) > it.bytes)
				break;
			SPuppet& pp = m_puppet[index];
			if (pp.blends == kNone) {
				const int set = Take(m_blend_sets, m_blend_free, m_blend_free_count);
				if (set < 0)
					break;
				pp.blends = (uint16_t)set;
				pp.have_blends = false;
				pp.blend_count = 0;
				pp.ended = 0;
			}
			SBlendState engine[kMaxBlends];
			const int ne = (int)CleanBlends((const SWfBlend*)(body + sizeof(v)), v.count, engine);
			SBlendStep s;
			SBlendSet& set = m_blend_sets[pp.blends];
			const bool actor = (pp.flags & PUF_ACTOR) != 0;
			const bool on_clock = actor && OnRecorderClock(pp.clock, v.update_time, h.time_global, m_ticks);
			const EBlendOut o = BlendRule(set.b, pp.blend_count, pp.have_blends, pp.u_ms, engine, ne, v.update_time,
				h.time_global, actor, on_clock, pp.ended, set.ended_motion, s);
			bool put = false;
			if (o == BO_BLENDS) {
				SWorldBlends r;
				r.puppet = pp.id;
				r.blends.age_ms = s.age_ms;
				r.blends.flags = s.flags;
				r.blends.count = (uint8_t)s.count;
				r.blends.items = s.next;
				put = Emit(out, BT_WORLD, t_us, WORLD_BLENDS, r);
			} else if (o == BO_TICK) {
				SWorldTick r;
				r.puppet = pp.id;
				r.tick.age_ms = s.age_ms;
				r.tick.flags = s.flags;
				r.tick.count = s.clock_count;
				r.tick.items = s.clocks;
				put = Emit(out, BT_WORLD, t_us, WORLD_TICK, r);
			}
			if (o == BO_NONE) {
				pp.ended = s.ended;		// the ended slots the engine's list still holds (a subset of those before)
				break;
			}
			if (put) {
				memcpy(set.b, s.next, s.count * sizeof(SBlendState));
				memcpy(set.ended_motion, s.ended_motion, sizeof(set.ended_motion));
				pp.ended = s.ended;
				pp.blend_count = (uint8_t)s.count;
				pp.u_ms = s.u_ms;
				pp.have_blends = true;
			} else {
				pp.have_blends = false;		// the reader lost the state: the next record is a BLENDS
				pp.ended = 0;
			}
			break;
		}
		case WFI_SPINS: {
			SWfSpins v;
			if (index < 0 || it.bytes < sizeof(v))
				break;
			memcpy(&v, body, sizeof(v));
			if (v.count > kWfMaxSpins || sizeof(v) + v.count * sizeof(SWfSpin) > it.bytes)
				break;
			Spins(m_puppet[index], (const SWfSpin*)(body + sizeof(v)), v.count, t_us, out);
			break;
		}
		case WFI_BONES: {
			SWfBones v;
			if (index < 0 || it.bytes < sizeof(v))
				break;
			memcpy(&v, body, sizeof(v));
			if (v.count > kWfMaxBones || sizeof(v) + v.count * sizeof(SWfBone) > it.bytes)
				break;
			Bones(m_puppet[index], (const SWfBone*)(body + sizeof(v)), v.count, t_us, out);
			break;
		}
		default:
			break;
		}
	}
	if (h.flags & WTF_PARTIAL)
		return;
	// What the capture did not list is gone. From the highest id down, so a child goes before its parent.
	for (uint32_t i = m_live; i-- > 0;)
		if (i < m_live && !m_puppet[m_order[i]].seen)
			Despawn(m_order[i], t_us, out, true);
}

void CWorldEncoder::Key(uint64_t t_us, CGroupOut& out)
{
	if (!m_hash)
		return;
	for (uint32_t i = 0; i < m_live; ++i)
		WriteFull(m_puppet[m_order[i]], t_us, out, false);
	if (m_have_weather)
		Emit(out, BT_ENV, t_us, ENV_WEATHER, m_weather);
	for (uint32_t i = 0; i < m_light_count; ++i) {
		SEnvLight l = m_light[i].rec;
		l.flags = (uint8_t)(l.flags & ~LIF_CUT);
		Emit(out, BT_ENV, t_us, ENV_LIGHT, l);
	}
	// The HUD: only behind a C of this group (the evidence encoder's Key writes the carried C first).
	if (out.BlockStart(BT_CAM)) {
		m_hud_due = true;
		return;
	}
	HudState(t_us, out);
	if (m_have_hudx) {
		SCamHudX x = m_hudx;
		x.flags = HXF_CARRIED;
		Emit(out, BT_CAM, t_us, CAM_HUDX, x);
	}
}

// HUDSET and HUDB from the mirror: a key group, or the first sample after a key group that could not write them.
void CWorldEncoder::HudState(uint64_t t_us, CGroupOut& out)
{
	if (m_hud_set_written && !Emit(out, BT_CAM, t_us, CAM_HUDSET, m_hud_set)) {
		m_hud_due = true;
		return;
	}
	if (m_hud_have_blends) {
		SCamHudBlends b;
		b.age_ms = (int32_t)(KeyTime(out) - m_hud_u_ms);
		b.flags = 0;
		b.count = m_hud_blend_count;
		b.items = m_hud_blend;
		if (Emit(out, BT_CAM, t_us, CAM_HUDB, b))
			m_hud_u_ms = KeyTime(out) - (uint32_t)b.age_ms;
		else
			m_hud_have_blends = false;
	}
	m_hud_due = false;
}

void CWorldEncoder::Lights(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out)
{
	SWfLightsHead h;
	if (n < sizeof(h))
		return;
	memcpy(&h, p, sizeof(h));
	if (h.count > kWfMaxLights || sizeof(h) + (uint64_t)h.count * sizeof(SWfLight) > n)
		return;
	m_over += h.over;
	for (uint32_t i = 0; i < m_light_count; ++i)
		m_light[i].seen = false;
	for (uint32_t i = 0; i < h.count; ++i) {
		SWfLight w;
		memcpy(&w, p + sizeof(h) + i * sizeof(SWfLight), sizeof(w));
		if (!w.key || w.type > 2 || w.texture_len > kWfTextureMax)
			continue;
		int at = -1;
		for (uint32_t k = 0; k < m_light_count; ++k)
			if (m_light[k].key == w.key) {
				at = (int)k;
				break;
			}
		const SEnvLight* last = at >= 0 ? &m_light[at].rec : nullptr;
		SEnvLight l;
		memset(&l, 0, sizeof(l));
		l.flags = (uint8_t)(w.type | (w.flags & WLF_ON ? LIF_ON : 0) | (w.flags & WLF_SHADOW ? LIF_SHADOW : 0));
		if (MatrixOk(w.position, 3))
			memcpy(l.position, w.position, sizeof(l.position));
		else if (last) {
			++m_replaced;
			memcpy(l.position, last->position, sizeof(l.position));
		} else {
			++m_replaced;
			continue;
		}
		if (MatrixOk(w.direction, 3) && MatrixOk(w.right, 3)) {
			// The rows of the light's basis as the renderers build it: right, up = direction x right, direction.
			const float* d = w.direction;
			const float* r = w.right;
			const float up[3] = { d[1] * r[2] - d[2] * r[1], d[2] * r[0] - d[0] * r[2], d[0] * r[1] - d[1] * r[0] };
			l.rotation = PackRows(r, up, d, 15);
		} else {
			++m_replaced;
			const float q[4] = { 0, 0, 0, 1 };
			l.rotation = last ? last->rotation : QuatPack(q, 15);
		}
		int32_t v;
		if (ToFixed(w.range, 100.f, 0, 65535, v))
			l.range_cm = (uint16_t)v;
		else {
			++m_replaced;
			l.range_cm = last ? last->range_cm : (Finite(w.range) && w.range > 0.f ? (uint16_t)65535 : (uint16_t)0);
		}
		if (ToFixed(w.cone, 10000.f, 0, 65535, v))
			l.cone = (uint16_t)v;
		else {
			++m_replaced;
			l.cone = last ? last->cone : 0;
		}
		for (int k = 0; k < 3; ++k)
			l.colour[k] = Finite(w.colour[k]) ? w.colour[k] : (++m_replaced, last ? last->colour[k] : 0.f);
		l.texture = w.texture_len ? out.Dict(DK_TEXTURE, w.texture, w.texture_len) : 0;
		if (at < 0) {
			if (m_light_count >= kMaxLights) {
				++m_over;
				continue;
			}
			l.light = m_next_light;
			l.flags |= LIF_CUT;
			if (!Emit(out, BT_ENV, t_us, ENV_LIGHT, l))
				continue;
			++m_next_light;
			SLight& s = m_light[m_light_count++];
			s.key = w.key;
			s.id = l.light;
			memcpy(&s.rec, &l, sizeof(l));		// whole bytes: the mirror is compared with memcmp
			s.rec.flags = (uint8_t)(l.flags & ~LIF_CUT);
			s.seen = true;
			continue;
		}
		SLight& s = m_light[at];
		s.seen = true;
		l.light = s.id;
		if (!memcmp(&l, &s.rec, sizeof(l)))
			continue;
		SEnvLight put;
		memcpy(&put, &l, sizeof(l));
		float far2 = 0.f;
		for (int k = 0; k < 3; ++k)
			far2 += (l.position[k] - s.rec.position[k]) * (l.position[k] - s.rec.position[k]);
		if (far2 > kCutLight * kCutLight)
			put.flags |= LIF_CUT;				// a lamp that went with a teleport; never in the mirror
		if (Emit(out, BT_ENV, t_us, ENV_LIGHT, put))
			memcpy(&s.rec, &l, sizeof(l));
	}
	uint32_t kept = 0;
	for (uint32_t i = 0; i < m_light_count; ++i) {
		if (!m_light[i].seen) {
			SEnvLightGone g = { m_light[i].id };
			if (Emit(out, BT_ENV, t_us, ENV_LIGHTGONE, g))
				continue;
		}
		if (kept != i)
			memcpy(&m_light[kept], &m_light[i], sizeof(SLight));
		++kept;
	}
	m_light_count = kept;
}

void CWorldEncoder::Weather(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out)
{
	SWfWeather w;
	if (n < sizeof(w))
		return;
	memcpy(&w, p, sizeof(w));
	if (!w.cycle_len || w.cycle_len > kWfTextureMax || w.effect_len > kWfTextureMax)
		return;
	SEnvWeather v;
	memset(&v, 0, sizeof(v));
	v.cycle = out.Dict(DK_NAME, w.cycle, w.cycle_len);
	if (!v.cycle)
		return;
	v.effect = w.effect_len ? out.Dict(DK_NAME, w.effect, w.effect_len) : 0;
	const SEnvWeather* last = m_have_weather ? &m_weather : nullptr;
	const float big = 3.0e38f;
	v.effect_time = last ? Keep(w.effect_time, -big, big, last->effect_time) : Clamp(w.effect_time, -big, big, 0.f, m_replaced);
	v.game_time = last ? Keep(w.game_time, 0.f, 86400.f, last->game_time) : Clamp(w.game_time, 0.f, 86400.f, 0.f, m_replaced);
	v.time_factor = last ? Keep(w.time_factor, 0.f, 100000.f, last->time_factor) : Clamp(w.time_factor, 0.f, 100000.f, 1.f, m_replaced);
	v.wind = last ? Keep(w.wind, -big, big, last->wind) : Clamp(w.wind, -big, big, 0.f, m_replaced);
	v.rain = last ? Keep(w.rain, -big, big, last->rain) : Clamp(w.rain, -big, big, 0.f, m_replaced);
	if (last && !memcmp(&v, last, sizeof(v)))
		return;
	if (Emit(out, BT_ENV, t_us, ENV_WEATHER, v)) {
		memcpy(&m_weather, &v, sizeof(v));
		m_have_weather = true;
	}
}

void CWorldEncoder::Hud(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out)
{
	SWfHud h;
	if (n < sizeof(h))
		return;
	memcpy(&h, p, sizeof(h));
	if (h.count > kWfMaxBlends || sizeof(h) + (uint64_t)h.count * sizeof(SWfBlend) > n || h.section_len > kWfNameMax ||
		h.visual_len > kWfNameMax)
		return;
	m_time_global = h.time_global;
	// The sample is left out while the CAM block is fresh (header). Nothing of it is kept: the next one compares again.
	if (out.BlockStart(BT_CAM))
		return;
	const bool exists = (h.flags & WHF_EXISTS) != 0;
	SCamHudSet set;
	memset(&set, 0, sizeof(set));
	set.flags = (uint8_t)(exists ? HUF_EXISTS | (h.flags & WHF_DRAWN ? HUF_DRAWN : 0) : 0);
	if (exists) {
		set.section = h.section_len ? out.Dict(DK_SECTION, h.section, h.section_len) : 0;
		set.visual = h.visual_len ? out.Dict(DK_VISUAL, h.visual, h.visual_len) : 0;
		set.bone_mask = h.mask;
	}
	set.hud_fov = m_hud_set_written ? Keep(h.hud_fov, 0.05f, 2.f, m_hud_set.hud_fov) : Clamp(h.hud_fov, 0.05f, 2.f, 0.45f, m_replaced);
	// The mirror is what the reader is to hold; m_hud_due says that it does not hold it yet.
	if (!m_hud_set_written || memcmp(&set, &m_hud_set, sizeof(set))) {
		if (set.visual != m_hud_set.visual || !m_hud_set_written)
			m_hud_have_blends = false;		// another model: its blends start again
		memcpy(&m_hud_set, &set, sizeof(set));
		m_hud_set_written = true;
		m_hud_due = true;
	}
	if (m_hud_due) {
		HudState(t_us, out);
		if (m_hud_due)
			return;
	}
	if (!exists) {
		m_have_hudx = false;
		m_hud_have_blends = false;
		return;
	}

	SCamHudX x;
	x.flags = 0;
	bool ok = MatrixOk(h.rel, 12);
	int32_t pos[3] = { 0, 0, 0 };
	for (int i = 0; ok && i < 3; ++i)
		ok = ToFixed(h.rel[9 + i], 10000.f, -32767, 32767, pos[i]);
	if (ok) {
		for (int i = 0; i < 3; ++i)
			x.position[i] = (int16_t)pos[i];
		x.rotation = PackRows(h.rel, h.rel + 3, h.rel + 6, 20);
		if (Emit(out, BT_CAM, t_us, CAM_HUDX, x)) {
			m_hudx = x;
			m_have_hudx = true;
		}
	} else
		++m_replaced;			// the last HUDX stands

	if (!(h.flags & WHF_TICK))
		return;
	SBlendState engine[kMaxBlends];
	const int ne = (int)CleanBlends((const SWfBlend*)(p + sizeof(h)), h.count, engine);
	SBlendStep s;
	const bool on_clock = OnRecorderClock(m_hud_clock, h.update_time, h.time_global, m_ticks);
	const EBlendOut o = BlendRule(m_hud_blend, m_hud_blend_count, m_hud_have_blends, m_hud_u_ms, engine, ne, h.update_time,
		h.time_global, true, on_clock, m_hud_ended, m_hud_ended_motion, s);
	bool put = false;
	if (o == BO_BLENDS) {
		SCamHudBlends r;
		r.age_ms = s.age_ms;
		r.flags = s.flags;
		r.count = (uint8_t)s.count;
		r.items = s.next;
		put = Emit(out, BT_CAM, t_us, CAM_HUDB, r);
	} else if (o == BO_TICK) {
		SCamHudTick r;
		r.age_ms = s.age_ms;
		r.flags = s.flags;
		r.count = s.clock_count;
		r.items = s.clocks;
		put = Emit(out, BT_CAM, t_us, CAM_HUDT, r);
	}
	if (o == BO_NONE) {
		m_hud_ended = s.ended;		// the ended slots the engine's list still holds (a subset of those before)
		return;
	}
	if (put) {
		memcpy(m_hud_blend, s.next, s.count * sizeof(SBlendState));
		memcpy(m_hud_ended_motion, s.ended_motion, sizeof(m_hud_ended_motion));
		m_hud_ended = s.ended;
		m_hud_blend_count = (uint8_t)s.count;
		m_hud_u_ms = s.u_ms;
		m_hud_have_blends = true;
	} else {
		m_hud_have_blends = false;
		m_hud_ended = 0;
	}
}

// ---------------------------------------------------------------------------------------------
// Registration
// ---------------------------------------------------------------------------------------------

namespace {

// The exe's one encoder of the range RT_WORLD, registered before main like the other encoders. The tests make their
// own objects; this one only takes facts while the writer runs.
struct SRegister
{
	CWorldEncoder encoder;
	SRegister() { WriterRegister(RT_WORLD, &encoder); }
};
SRegister s_register;

}	// namespace

ISrmPuppetMap& WorldPuppets() { return s_register.encoder; }

}	// namespace srmd
