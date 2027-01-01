// The FX encoder of the recorder (SrmEncFx.h; spec D.4, D.5, E.6, E.6a FX and ENV BOLT, E.12).

#include "SrmEncFx.h"

#include <stdlib.h>
#include <string.h>

namespace srmd {

namespace {

const uint32_t kPositionBits = 0x47C35000u;		// 100000.f: positions within 100 km (E.12)
const uint32_t kScratch = 512;					// the longest body: LIVE (about 80 bytes)
const float kMaxWallmark = 16.f;				// E.12

bool Finite(float v) { return (FloatBits(v) & 0x7F800000u) != 0x7F800000u; }
bool PositionOk(float v) { return (FloatBits(v) & 0x7FFFFFFFu) <= kPositionBits; }

bool PositionsOk(const float* m, int n)
{
	for (int i = 0; i < n; ++i)
		if (!PositionOk(m[i]))
			return false;
	return true;
}

bool FiniteAll(const float* v, int n)
{
	for (int i = 0; i < n; ++i)
		if (!Finite(v[i]))
			return false;
	return true;
}

bool SameBits(const float* a, const float* b, int n)
{
	for (int i = 0; i < n; ++i)
		if (FloatBits(a[i]) != FloatBits(b[i]))
			return false;
	return true;
}

uint32_t HashOf(uint32_t key) { return (key * 2654435761u) >> 21; }		// 11 bits: kHash = 2048

const float kIdentity[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0 };

}	// namespace

// ---------------------------------------------------------------------------------------------
// Index
// ---------------------------------------------------------------------------------------------

void CFxEncoder::SIndex::Clear()
{
	memset(key, 0, sizeof(key));
}

int CFxEncoder::SIndex::Find(uint32_t k) const
{
	if (!k)
		return -1;
	for (uint32_t s = HashOf(k);; s = (s + 1) & (kHash - 1)) {
		if (!key[s])
			return -1;
		if (key[s] == k)
			return place[s];
	}
}

void CFxEncoder::SIndex::Insert(uint32_t k, uint16_t p)
{
	uint32_t s = HashOf(k);
	while (key[s] && key[s] != k)
		s = (s + 1) & (kHash - 1);
	key[s] = k;
	place[s] = p;
}

// ---------------------------------------------------------------------------------------------
// Life cycle
// ---------------------------------------------------------------------------------------------

CFxEncoder::CFxEncoder()
	: m_effect(nullptr), m_bullet(nullptr), m_effect_index(nullptr), m_bullet_index(nullptr), m_scratch(nullptr),
	  m_effect_count(0), m_bullet_count(0), m_next_effect(1), m_next_bullet(1), m_replaced(0), m_over(0)
{
}

CFxEncoder::~CFxEncoder()
{
	free(m_effect);
	free(m_bullet);
	free(m_effect_index);
	free(m_bullet_index);
	free(m_scratch);
}

bool CFxEncoder::Allocate()
{
	if (m_effect)
		return true;
	m_effect = (SEffect*)calloc(kMaxLiveEffects, sizeof(SEffect));
	m_bullet = (SBullet*)calloc(kMaxLiveBullets, sizeof(SBullet));
	m_effect_index = (SIndex*)calloc(1, sizeof(SIndex));
	m_bullet_index = (SIndex*)calloc(1, sizeof(SIndex));
	m_scratch = (uint8_t*)malloc(kScratch);
	if (m_effect && m_bullet && m_effect_index && m_bullet_index && m_scratch)
		return true;
	free(m_effect); free(m_bullet); free(m_effect_index); free(m_bullet_index); free(m_scratch);
	m_effect = nullptr;
	m_bullet = nullptr;
	m_effect_index = m_bullet_index = nullptr;
	m_scratch = nullptr;
	return false;
}

void CFxEncoder::TakeStart(CGroupOut&)
{
	m_next_effect = 1;
	m_next_bullet = 1;
	m_replaced = m_over = 0;
	Reset();
}

void CFxEncoder::Epoch(uint32_t, CGroupOut&)
{
	// Effects and bullets live inside one epoch; the reader forgets them too, so nothing is written.
	Reset();
}

void CFxEncoder::Reset()
{
	m_effect_count = m_bullet_count = 0;
	if (!Allocate())
		return;
	m_effect_index->Clear();
	m_bullet_index->Clear();
}

void CFxEncoder::Idle(uint64_t t_us, CGroupOut& out)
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

void CFxEncoder::TakeEnd(CGroupOut& out)
{
	Idle(out.Now(), out);
}

void CFxEncoder::Key(uint64_t t_us, CGroupOut& out)
{
	for (uint32_t i = 0; i < m_effect_count; ++i) {
		const SEffect& e = m_effect[i];
		SFxLive r;
		r.fx = e.id;
		r.effect = e.effect;
		r.flags = e.flags;
		const int64_t since = (int64_t)t_us - e.play_us;
		r.since_play_us = (e.flags & EFF_PLAYING) && since > 0 ? (uint64_t)since : 0;
		memcpy(r.matrix, e.have_parent ? e.m : kIdentity, sizeof(r.matrix));
		memcpy(r.velocity, e.v, sizeof(r.velocity));
		Emit(out, BT_FX, t_us, FX_LIVE, r);
	}
}

template <class T> bool CFxEncoder::Emit(CGroupOut& out, uint8_t block, uint64_t t_us, uint8_t type, const T& v)
{
	if (!m_scratch)
		return false;
	const size_t n = Encode(v, m_scratch, kScratch);
	if (!n) {
		// Cannot happen with the values checked here; counted as lost if it does.
		out.Put(block, t_us, type, 0, (size_t)-1);
		return false;
	}
	return out.Put(block, t_us, type, m_scratch, n);
}

// ---------------------------------------------------------------------------------------------
// Tables
// ---------------------------------------------------------------------------------------------

uint32_t CFxEncoder::EffectOf(uint32_t key) const
{
	const int i = m_effect_index ? m_effect_index->Find(key) : -1;
	return i < 0 ? 0 : m_effect[i].id;
}

uint32_t CFxEncoder::BulletOf(uint32_t key) const
{
	const int i = m_bullet_index ? m_bullet_index->Find(key) : -1;
	return i < 0 ? 0 : m_bullet[i].id;
}

CFxEncoder::SEffect* CFxEncoder::FindEffect(uint32_t key)
{
	const int i = m_effect_index->Find(key);
	return i < 0 ? nullptr : &m_effect[i];
}

CFxEncoder::SBullet* CFxEncoder::FindBullet(uint32_t key)
{
	const int i = m_bullet_index->Find(key);
	return i < 0 ? nullptr : &m_bullet[i];
}

void CFxEncoder::Reindex(bool effects)
{
	SIndex& x = effects ? *m_effect_index : *m_bullet_index;
	x.Clear();
	const uint32_t count = effects ? m_effect_count : m_bullet_count;
	for (uint32_t i = 0; i < count; ++i)
		x.Insert(effects ? m_effect[i].key : m_bullet[i].key, (uint16_t)i);
}

void CFxEncoder::RemoveEffect(SEffect* e)
{
	const uint32_t i = (uint32_t)(e - m_effect);
	memmove(m_effect + i, m_effect + i + 1, (m_effect_count - i - 1) * sizeof(SEffect));
	--m_effect_count;
	Reindex(true);
}

void CFxEncoder::RemoveBullet(SBullet* b)
{
	const uint32_t i = (uint32_t)(b - m_bullet);
	memmove(m_bullet + i, m_bullet + i + 1, (m_bullet_count - i - 1) * sizeof(SBullet));
	--m_bullet_count;
	Reindex(false);
}

// A new id for a key. Null: over the limit (counted) or a name that the dictionary refused (counted there).
CFxEncoder::SEffect* CFxEncoder::NewEffect(uint32_t key, const char* name, uint32_t n, uint8_t flags, CGroupOut& out)
{
	if (m_effect_count >= kMaxLiveEffects) {
		++m_over;
		return nullptr;
	}
	const uint32_t effect = out.Dict(DK_PARTICLE, name, n);	// length 0: a name too long for a fact, refused and counted
	if (!effect)
		return nullptr;
	SEffect& e = m_effect[m_effect_count];
	memset(&e, 0, sizeof(e));
	e.key = key;
	e.id = m_next_effect++;
	e.effect = effect;
	e.flags = flags;
	m_effect_index->Insert(key, (uint16_t)m_effect_count);
	++m_effect_count;
	return &e;
}

// ---------------------------------------------------------------------------------------------
// Facts
// ---------------------------------------------------------------------------------------------

void CFxEncoder::Fact(uint16_t ring_type, uint64_t t_us, const void* p, uint32_t n, CGroupOut& out)
{
	if (!m_effect)
		return;
	const uint8_t* b = static_cast<const uint8_t*>(p);
	SFxfKey k = { 0, 0 };
	SEffect* e = nullptr;
	if (ring_type == FXF_PLAY || ring_type == FXF_STOP || ring_type == FXF_DESTROY || ring_type == FXF_OVER) {
		if (n < sizeof(k))
			return;
		memcpy(&k, b, sizeof(k));
		if (ring_type != FXF_OVER) {
			e = FindEffect(k.key);
			if (!e)
				return;			// no id: its CREATE was refused or came before the take
		}
	}
	switch (ring_type) {
	case FXF_CREATE: Create(b, n, t_us, out); break;
	case FXF_PLAY: Play(*e, t_us, out); break;
	case FXF_STOP: Stop(*e, k.arg != 0, t_us, out); break;
	case FXF_PARENT: {
		SFxfParent f;
		if (n < sizeof(f))
			return;
		memcpy(&f, b, sizeof(f));
		e = FindEffect(f.key);
		if (e)
			Parent(*e, f.matrix, f.velocity, f.xform != 0, t_us, out);
		break;
	}
	case FXF_DESTROY: {
		SFxDestroy r = { e->id };
		Emit(out, BT_FX, t_us, FX_DESTROY, r);
		RemoveEffect(e);
		break;
	}
	case FXF_LIVE: Live(b, n, t_us, out); break;
	case FXF_WALLMARK: Wallmark(b, n, t_us, out); break;
	case FXF_BULLET: Bullet(b, n, t_us, out); break;
	case FXF_BULLETEND: BulletEnd(b, n, t_us, out); break;
	case FXF_BOLT: Bolt(b, n, t_us, out); break;
	case FXF_OVER: m_over += k.arg; break;
	default: out.Put(BT_FX, t_us, 0, 0, (size_t)-1); break;		// counted as lost
	}
}

void CFxEncoder::Create(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out)
{
	SFxfCreate f;
	if (n < sizeof(f))
		return;
	memcpy(&f, p, sizeof(f));
	if (!f.key || f.name_len > kFxNameMax || sizeof(f) + (uint32_t)f.name_len > n || FindEffect(f.key))
		return;				// a key is never used twice: a second CREATE is not the capture's
	SEffect* e = NewEffect(f.key, (const char*)p + sizeof(f), f.name_len, (uint8_t)(f.flags & EFF_AUTO_REMOVE), out);
	if (!e)
		return;
	e->play_us = (int64_t)t_us;
	SFxCreate r = { e->id, e->effect, e->flags };
	Emit(out, BT_FX, t_us, FX_CREATE, r);
}

void CFxEncoder::Play(SEffect& e, uint64_t t_us, CGroupOut& out)
{
	e.flags = (uint8_t)((e.flags | EFF_PLAYING) & ~EFF_STOPPING);
	e.play_us = (int64_t)t_us;
	SFxPlay r = { e.id };
	Emit(out, BT_FX, t_us, FX_PLAY, r);
}

void CFxEncoder::Stop(SEffect& e, bool deferred, uint64_t t_us, CGroupOut& out)
{
	// The capture drops a stop of an effect that does not play (D.5), and a second deferred one; one that comes all the
	// same changes nothing. An immediate stop ends a deferred one.
	if (!(e.flags & EFF_PLAYING) || ((e.flags & EFF_STOPPING) && deferred))
		return;
	e.flags = (uint8_t)(deferred ? e.flags | EFF_STOPPING : e.flags & ~(EFF_PLAYING | EFF_STOPPING));
	SFxStop r = { e.id, deferred };
	Emit(out, BT_FX, t_us, FX_STOP, r);
}

void CFxEncoder::Parent(SEffect& e, const float m[12], const float v[3], bool xform, uint64_t t_us, CGroupOut& out)
{
	if (!PositionsOk(m, 12) || !FiniteAll(v, 3)) {
		++m_replaced;			// the last valid parent stands
		return;
	}
	if (e.have_parent && xform == ((e.flags & EFF_PARENT_XFORM) != 0) && SameBits(m, e.m, 12) && SameBits(v, e.v, 3))
		return;
	SFxParent r;
	r.fx = e.id;
	r.flags = xform ? (uint8_t)EPF_XFORM : (uint8_t)0;
	memcpy(r.matrix, m, sizeof(r.matrix));
	memcpy(r.velocity, v, sizeof(r.velocity));
	if (Emit(out, BT_FX, t_us, FX_PARENT, r)) {
		memcpy(e.m, m, sizeof(e.m));
		memcpy(e.v, v, sizeof(e.v));
		e.have_parent = true;
		e.flags = (uint8_t)(xform ? e.flags | EFF_PARENT_XFORM : e.flags & ~EFF_PARENT_XFORM);
	}
}

void CFxEncoder::Live(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out)
{
	SFxfLive f;
	if (n < sizeof(f))
		return;
	memcpy(&f, p, sizeof(f));
	if (!f.key || f.name_len > kFxNameMax || sizeof(f) + (uint32_t)f.name_len > n)
		return;
	const uint8_t flags = (uint8_t)(f.flags & (EFF_AUTO_REMOVE | EFF_PLAYING | EFF_STOPPING));
	const bool parent_ok = f.have_parent && PositionsOk(f.matrix, 12) && FiniteAll(f.velocity, 3);
	if (f.have_parent && !parent_ok)
		++m_replaced;
	const bool xform = parent_ok && (f.flags & FXFF_XFORM) != 0;
	// At most a day back: the time is only for the simulation of the effect.
	const uint64_t since = (flags & EFF_PLAYING) ? (f.since_play_us > 86400000000ull ? 86400000000ull : f.since_play_us) : 0;

	SEffect* e = FindEffect(f.key);
	if (!e) {
		e = NewEffect(f.key, (const char*)p + sizeof(f), f.name_len, flags, out);
		if (!e)
			return;
		e->play_us = (int64_t)t_us - (int64_t)since;
		if (parent_ok) {
			memcpy(e->m, f.matrix, sizeof(e->m));
			memcpy(e->v, f.velocity, sizeof(e->v));
			e->have_parent = true;
			if (xform)
				e->flags |= EFF_PARENT_XFORM;
		}
		SFxLive r;
		r.fx = e->id;
		r.effect = e->effect;
		r.flags = e->flags;
		r.since_play_us = since;
		memcpy(r.matrix, e->have_parent ? e->m : kIdentity, sizeof(r.matrix));
		memcpy(r.velocity, e->v, sizeof(r.velocity));
		Emit(out, BT_FX, t_us, FX_LIVE, r);
		return;
	}
	// A known effect: the records of what changed.
	if (parent_ok)
		Parent(*e, f.matrix, f.velocity, xform, t_us, out);
	const bool was = (e->flags & EFF_PLAYING) != 0, now = (flags & EFF_PLAYING) != 0;
	if (now && (!was || (e->flags & EFF_STOPPING && !(flags & EFF_STOPPING)))) {
		Play(*e, t_us, out);		// the reader takes the time of the record: so does the mirror
	}
	if (was && !now)
		Stop(*e, false, t_us, out);
	else if (now && (flags & EFF_STOPPING) && !(e->flags & EFF_STOPPING))
		Stop(*e, true, t_us, out);
}

void CFxEncoder::Wallmark(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out)
{
	SFxfWallmark f;
	if (n < sizeof(f))
		return;
	memcpy(&f, p, sizeof(f));
	if (f.name_len > kFxNameMax || sizeof(f) + (uint32_t)f.name_len > n)
		return;
	if (!PositionsOk(f.point, 3)) {
		++m_replaced;			// no valid place: left out
		return;
	}
	SFxWallmark r;
	r.texture = out.Dict(DK_TEXTURE, (const char*)p + sizeof(f), f.name_len);
	if (!r.texture)
		return;
	memcpy(r.point, f.point, sizeof(r.point));
	r.size = f.size;
	if (!(Finite(f.size) && f.size >= 0.f && f.size <= kMaxWallmark)) {
		++m_replaced;
		r.size = Finite(f.size) && f.size > kMaxWallmark ? kMaxWallmark : 0.f;
	}
	r.triangle = f.triangle;
	Emit(out, BT_FX, t_us, FX_WALLMARK, r);
}

void CFxEncoder::Bullet(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out)
{
	SFxfBullet f;
	if (n < sizeof(f))
		return;
	memcpy(&f, p, sizeof(f));
	if (!f.key || FindBullet(f.key))
		return;
	if (!PositionsOk(f.position, 3) || !FiniteAll(f.direction, 3) || !Finite(f.speed)) {
		++m_replaced;			// left out; its end finds no id
		return;
	}
	if (m_bullet_count >= kMaxLiveBullets) {
		++m_over;
		return;
	}
	SBullet& b = m_bullet[m_bullet_count];
	b.key = f.key;
	b.id = m_next_bullet++;
	memcpy(b.start, f.position, sizeof(b.start));
	m_bullet_index->Insert(f.key, (uint16_t)m_bullet_count);
	++m_bullet_count;
	SFxBullet r;
	r.bullet = b.id;
	memcpy(r.position, f.position, sizeof(r.position));
	memcpy(r.direction, f.direction, sizeof(r.direction));
	r.speed = f.speed;
	r.flags = (uint8_t)(f.flags & 1);
	r.colour = f.colour;
	Emit(out, BT_FX, t_us, FX_BULLET, r);
}

void CFxEncoder::BulletEnd(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out)
{
	SFxfBulletEnd f;
	if (n < sizeof(f))
		return;
	memcpy(&f, p, sizeof(f));
	SBullet* b = FindBullet(f.key);
	if (!b)
		return;
	SFxBulletEnd r;
	r.bullet = b->id;
	if (PositionsOk(f.position, 3))
		memcpy(r.position, f.position, sizeof(r.position));
	else {
		// The bullet has to end in the file, or the player would keep it in flight: at its start.
		++m_replaced;
		memcpy(r.position, b->start, sizeof(r.position));
	}
	Emit(out, BT_FX, t_us, FX_BULLETEND, r);
	RemoveBullet(b);
}

void CFxEncoder::Bolt(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out)
{
	SFxfBolt f;
	if (n < sizeof(f))
		return;
	memcpy(&f, p, sizeof(f));
	if (f.model > 255 || !PositionsOk(f.matrix, 12) || !Finite(f.life) || f.life < 0.f) {
		++m_replaced;			// left out
		return;
	}
	SEnvBolt r;
	r.model = (uint8_t)f.model;
	memcpy(r.matrix, f.matrix, sizeof(r.matrix));
	r.life = f.life;
	Emit(out, BT_ENV, t_us, ENV_BOLT, r);
}

// ---------------------------------------------------------------------------------------------
// Registration
// ---------------------------------------------------------------------------------------------

namespace {

// The exe's one encoder of the range RT_FX, registered before main like the other encoders. The tests make their own
// objects; this one only takes facts while the writer runs.
struct SRegister
{
	CFxEncoder encoder;
	SRegister() { WriterRegister(RT_FX, &encoder); }
};
SRegister s_register;

}	// namespace

}	// namespace srmd
