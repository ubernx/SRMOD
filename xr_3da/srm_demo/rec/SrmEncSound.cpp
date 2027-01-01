// The sound stream of the recorder (SrmEncSound.h; spec C.7.9, D.5, E.6, E.6a SND, E.12).

#include "SrmEncSound.h"

#include <string.h>

namespace srmd {

namespace {

const uint32_t kPositionBits = 0x47C35000u;		// 100000.f: positions within 100 km (E.12)

bool Finite(float v) { return (FloatBits(v) & 0x7F800000u) != 0x7F800000u; }
bool PositionOk(float v) { return (FloatBits(v) & 0x7FFFFFFFu) <= kPositionBits; }
bool InRange(float v, float low, float high) { return Finite(v) && v >= low && v <= high; }

// A START has no value before it: a finite value outside is brought to the nearest limit, one that is not finite
// becomes 'none'. Counted like a replacement.
float Clamp(float v, float low, float high, float none, uint32_t& replaced)
{
	if (InRange(v, low, high))
		return v;
	++replaced;
	if (!Finite(v))
		return none;
	return v < low ? low : high;
}

// The last valid value stands (E.9).
float Keep(float v, float low, float high, float last, uint32_t& replaced)
{
	if (InRange(v, low, high))
		return v;
	++replaced;
	return last;
}

const uint32_t kItemAlign = 4;
uint32_t Padded(uint32_t n) { return (n + kItemAlign - 1) & ~(kItemAlign - 1); }

}	// namespace

uint8_t SndOcclusionToByte(float occlusion)
{
	// The same steps as SndOcclusionByte of xrSound/SrmSoundDiff.cpp, so that an UPDATE with the occlusion bit
	// carries the byte the walk compared.
	if (!Finite(occlusion) || !(occlusion > 0.f))
		return 0;
	if (!(occlusion < 1.f))
		return 255;
	const uint32_t q = (uint32_t)(occlusion * 255.f + .5f);
	return (uint8_t)(q > 255 ? 255 : q);
}

// ---------------------------------------------------------------------------------------------
// CSndFactBuilder
// ---------------------------------------------------------------------------------------------

CSndFactBuilder::CSndFactBuilder()
	: m_buf(0), m_cap(0), m_used(0), m_count(0), m_serial(0), m_timer(0), m_push(0), m_context(0), m_refused(false)
{
}

void CSndFactBuilder::Attach(uint8_t* buffer, uint32_t capacity, FPush push, void* context)
{
	const bool ok = buffer && push && capacity >= kSndFactMin;
	m_buf = ok ? buffer : 0;
	m_cap = ok ? capacity : 0;
	m_push = ok ? push : 0;
	m_context = context;
	m_used = sizeof(SSndFactHead);
	m_count = 0;
}

void CSndFactBuilder::Begin(uint32_t serial, uint32_t timer_ms)
{
	m_serial = serial;
	m_timer = timer_ms;
	m_used = sizeof(SSndFactHead);
	m_count = 0;
}

void CSndFactBuilder::Flush()
{
	if (!m_buf || !m_count)
		return;
	SSndFactHead h;
	h.serial = m_serial;
	h.timer_ms = m_timer;
	h.count = m_count;
	h.bytes = m_used - (uint32_t)sizeof(SSndFactHead);
	memcpy(m_buf, &h, sizeof(h));
	if (!m_push(m_context, m_buf, m_used))
		m_refused = true;
	m_used = sizeof(SSndFactHead);
	m_count = 0;
}

SSndItem* CSndFactBuilder::Item(uint8_t kind, uint32_t id, uint32_t name_len)
{
	if (!m_buf)
		return 0;
	const uint32_t need = (uint32_t)sizeof(SSndItem) + Padded(name_len);
	if (m_used + need > m_cap)
		Flush();
	// kSndFactMin holds a head and the largest item, so there is room now. Items start at multiples of 4 of a
	// buffer from malloc.
	SSndItem* const it = reinterpret_cast<SSndItem*>(m_buf + m_used);
	memset(it, 0, need);
	it->kind = kind;
	it->id = id;
	it->name_len = (uint16_t)name_len;
	m_used += need;
	++m_count;
	return it;
}

void CSndFactBuilder::Start(uint32_t id, const char* name, uint32_t flags, uint32_t offset_ms, const float pos[3],
                            float volume, float frequency, float min_distance, float max_distance, float occlusion,
                            uint32_t object)
{
	uint32_t n = 0;
	if (name)
		while (n < kSndNameMax && name[n])
			++n;
	SSndItem* const it = Item(SI_START, id, n);
	if (!it)
		return;
	it->flags = (uint8_t)(flags & 0x1F);
	it->object = object;
	it->value = offset_ms;
	it->f[0] = pos[0];
	it->f[1] = pos[1];
	it->f[2] = pos[2];
	it->f[3] = volume;
	it->f[4] = frequency;
	it->f[5] = min_distance;
	it->f[6] = max_distance;
	it->f[7] = occlusion;
	if (n)
		memcpy(it + 1, name, n);
}

void CSndFactBuilder::Update(uint32_t id, uint32_t mask, const float pos[3], float volume, float frequency, float occlusion)
{
	SSndItem* const it = Item(SI_UPDATE, id, 0);
	if (!it)
		return;
	it->value = mask;
	it->f[0] = pos[0];
	it->f[1] = pos[1];
	it->f[2] = pos[2];
	it->f[3] = volume;
	it->f[4] = frequency;
	it->f[7] = occlusion;
}

void CSndFactBuilder::Rewind(uint32_t id, uint32_t offset_ms)
{
	if (SSndItem* const it = Item(SI_REWIND, id, 0))
		it->value = offset_ms;
}

void CSndFactBuilder::Stopping(uint32_t id)
{
	Item(SI_STOPPING, id, 0);
}

void CSndFactBuilder::Stop(uint32_t id, uint32_t cut)
{
	if (SSndItem* const it = Item(SI_STOP, id, 0))
		it->value = cut;
}

void CSndFactBuilder::Globals(float effects, float factor, float music, float master, uint32_t paused)
{
	SSndItem* const it = Item(SI_GLOBALS, 0, 0);
	if (!it)
		return;
	it->value = paused;
	it->f[0] = effects;
	it->f[1] = factor;
	it->f[2] = music;
	it->f[3] = master;
}

void CSndFactBuilder::End()
{
	Flush();
}

bool CSndFactBuilder::TakeRefused()
{
	const bool r = m_refused;
	m_refused = false;
	return r;
}

// ---------------------------------------------------------------------------------------------
// CSoundEncoder
// ---------------------------------------------------------------------------------------------

CSoundEncoder::CSoundEncoder()
{
	m_live = 0;
	memset(m_hash, 0xFF, sizeof(m_hash));
	m_next_file = 1;
	m_serial = 0;
	m_serial_known = false;
	m_have_globals = false;
	memset(&m_globals, 0, sizeof(m_globals));
	m_replaced = m_over_limit = 0;
	m_puppets = 0;
}

void CSoundEncoder::TakeStart(CGroupOut&)
{
	m_live = 0;
	memset(m_hash, 0xFF, sizeof(m_hash));
	m_next_file = 1;
	m_serial_known = false;
	m_have_globals = false;
	m_replaced = m_over_limit = 0;
}

template <class T> bool CSoundEncoder::Emit(CGroupOut& out, uint8_t block, uint64_t t_us, uint8_t type, const T& v)
{
	uint8_t body[128];
	const size_t n = Encode(v, body, sizeof(body));
	if (!n) {
		// Cannot happen with the values checked here; counted as lost if it does.
		out.Put(block, t_us, type, 0, (size_t)-1);
		return false;
	}
	return out.Put(block, t_us, type, body, n);
}

// ----- the voice table: an open hash of walk ids, linear probing, removal by shifting back

uint32_t CSoundEncoder::Slot(uint32_t walk) const
{
	uint32_t i = (walk * 2654435761u) % kHash;
	while (m_hash[i] != kNone && m_voice[m_hash[i]].walk != walk)
		i = (i + 1) % kHash;
	return i;
}

int CSoundEncoder::Find(uint32_t walk) const
{
	const uint32_t i = Slot(walk);
	return m_hash[i] == kNone ? -1 : (int)m_hash[i];
}

uint32_t CSoundEncoder::FileId(uint32_t walk_id) const
{
	const int i = Find(walk_id);
	return i < 0 ? 0 : m_voice[i].file;
}

void CSoundEncoder::Insert(uint32_t walk, uint16_t index)
{
	m_hash[Slot(walk)] = index;
}

void CSoundEncoder::Remove(int index)
{
	// Out of the hash: the entries of the cluster behind it move back where their home allows it.
	uint32_t i = Slot(m_voice[index].walk);
	m_hash[i] = kNone;
	for (uint32_t j = (i + 1) % kHash; m_hash[j] != kNone; j = (j + 1) % kHash) {
		const uint32_t home = (m_voice[m_hash[j]].walk * 2654435761u) % kHash;
		// The entry at j may fill the hole at i when its home does not lie cyclically in (i, j].
		const bool between = i <= j ? (home > i && home <= j) : (home > i || home <= j);
		if (!between) {
			m_hash[i] = m_hash[j];
			m_hash[j] = kNone;
			i = j;
		}
	}
	// Out of the array: the last voice takes its place.
	const uint32_t last = m_live - 1;
	if ((uint32_t)index != last) {
		m_voice[index] = m_voice[last];
		m_hash[Slot(m_voice[index].walk)] = (uint16_t)index;
	}
	--m_live;
}

uint32_t CSoundEncoder::Present(const SVoice& v, uint64_t t_us) const
{
	if (v.frozen || t_us <= v.at_us)
		return v.offset_ms;
	const uint64_t o = v.offset_ms + (t_us - v.at_us) / 1000;
	return o > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)o;
}

// ----- facts

void CSoundEncoder::Fact(uint16_t ring_type, uint64_t t_us, const void* p, uint32_t n, CGroupOut& out)
{
	SSndFactHead h;
	if (ring_type != SF_EVENTS || n < sizeof(h)) {
		out.Put(BT_SND, t_us, 0, 0, (size_t)-1);
		return;
	}
	memcpy(&h, p, sizeof(h));
	const uint8_t* at = static_cast<const uint8_t*>(p) + sizeof(h);
	uint32_t left = n - (uint32_t)sizeof(h);
	if (h.bytes < left)
		left = h.bytes;

	// Another sink, or a fact was lost: the walk starts every voice again, so the ones held here end.
	if (m_serial_known && h.serial != m_serial)
		StopAll(t_us, out);
	m_serial = h.serial;
	m_serial_known = true;

	for (uint32_t i = 0; i < h.count; ++i) {
		SSndItem it;
		if (left < sizeof(it))
			break;
		memcpy(&it, at, sizeof(it));
		if (it.kind != SI_START)
			it.name_len = 0;
		const uint32_t need = (uint32_t)sizeof(it) + Padded(it.name_len);
		if (it.name_len > kSndNameMax || need > left)
			break;
		Item(it, reinterpret_cast<const char*>(at + sizeof(it)), t_us, out);
		at += need;
		left -= need;
	}
}

void CSoundEncoder::Item(const SSndItem& it, const char* name, uint64_t t_us, CGroupOut& out)
{
	switch (it.kind) {
	case SI_START:
		Start(it, name, t_us, out);
		break;
	case SI_UPDATE:
		Update(it, t_us, out);
		break;
	case SI_REWIND: {
		const int i = Find(it.id);
		if (i < 0)
			return;
		SVoice& v = m_voice[i];
		SSndRewind r = { v.file, it.value };
		Emit(out, BT_SND, t_us, SND_REWIND, r);
		v.offset_ms = it.value;
		v.at_us = t_us;
		v.stopping = false;			// a rewind ends a fade (D.5)
		break;
	}
	case SI_STOPPING: {
		const int i = Find(it.id);
		if (i < 0)
			return;
		SSndStopping s = { m_voice[i].file };
		Emit(out, BT_SND, t_us, SND_STOPPING, s);
		m_voice[i].stopping = true;
		break;
	}
	case SI_STOP: {
		const int i = Find(it.id);
		if (i < 0)
			return;
		SSndStop s = { m_voice[i].file, it.value != 0 };
		Emit(out, BT_SND, t_us, SND_STOP, s);
		Remove(i);
		break;
	}
	case SI_GLOBALS:
		Globals(it, t_us, out);
		break;
	default:
		break;
	}
}

void CSoundEncoder::Start(const SSndItem& it, const char* name, uint64_t t_us, CGroupOut& out)
{
	if (Find(it.id) >= 0)
		return;						// the walk never starts a live id twice; a stray fact cannot add a second voice
	if (m_live >= kMaxVoices) {
		++m_over_limit;
		return;
	}
	SVoice v;
	memset(&v, 0, sizeof(v));
	v.walk = it.id;
	v.sound = out.Dict(DK_SOUND, name, it.name_len);
	if (!v.sound)
		return;						// refused and counted by the dictionary (NOTE 6)
	v.flags = (uint8_t)(it.flags & (VOF_LOOP | VOF_2D | VOF_MUSIC | VOF_DELAYED | VOF_ACTOR));
	for (int k = 0; k < 3; ++k) {
		v.position[k] = it.f[k];
		if (!PositionOk(v.position[k])) {
			v.position[k] = 0;
			++m_replaced;
		}
	}
	v.volume = Clamp(it.f[3], 0.f, 16.f, 0.f, m_replaced);
	v.frequency = Clamp(it.f[4], 0.01f, 100.f, 1.f, m_replaced);
	v.min_distance = Clamp(it.f[5], 0.01f, 10000.f, 1.f, m_replaced);
	v.max_distance = Clamp(it.f[6], 0.01f, 10000.f, 100.f, m_replaced);
	v.occlusion = SndOcclusionToByte(it.f[7]);
	v.offset_ms = it.value;
	v.at_us = t_us;
	v.file = m_next_file;
	// The world tick that brings a new object can come a little later than its first sound: Key asks again.
	v.start_us = t_us;
	v.object = it.object;
	v.puppet_key = m_puppets ? m_puppets->KeyOf(it.object) : 0;
	// A voice that starts while the core is paused plays: the core pauses only the emitters that exist.
	v.frozen = false;
	if (!PutStart(v, 0, v.offset_ms, t_us, out))
		return;						// not in the file: its events would name a voice that no reader knows
	++m_next_file;
	m_voice[m_live] = v;
	Insert(v.walk, (uint16_t)m_live);
	++m_live;
}

bool CSoundEncoder::PutStart(const SVoice& v, uint8_t extra_flags, uint32_t offset_ms, uint64_t t_us, CGroupOut& out)
{
	SSndStart s;
	s.voice = v.file;
	s.sound = v.sound;
	s.flags = (uint8_t)(v.flags | extra_flags);
	s.offset_ms = offset_ms;
	memcpy(s.position, v.position, sizeof(s.position));
	s.volume = v.volume;
	s.frequency = v.frequency;
	s.min_distance = v.min_distance;
	s.max_distance = v.max_distance;
	s.occlusion = v.occlusion;
	s.puppet = m_puppets && v.puppet_key ? m_puppets->PuppetOf(v.puppet_key) : 0;
	return Emit(out, BT_SND, t_us, SND_START, s);
}

void CSoundEncoder::Update(const SSndItem& it, uint64_t t_us, CGroupOut& out)
{
	const int i = Find(it.id);
	if (i < 0)
		return;
	SVoice& v = m_voice[i];
	SSndUpdate u;
	memset(&u, 0, sizeof(u));
	u.voice = v.file;
	u.mask = (uint8_t)(it.value & (VUF_POSITION | VUF_VOLUME | VUF_FREQUENCY | VUF_OCCLUSION));
	if (!u.mask)
		return;
	if (u.mask & VUF_POSITION) {
		for (int k = 0; k < 3; ++k) {
			if (PositionOk(it.f[k]))
				v.position[k] = it.f[k];
			else
				++m_replaced;
		}
		memcpy(u.position, v.position, sizeof(u.position));
	}
	if (u.mask & VUF_VOLUME)
		u.volume = v.volume = Keep(it.f[3], 0.f, 16.f, v.volume, m_replaced);
	if (u.mask & VUF_FREQUENCY)
		u.frequency = v.frequency = Keep(it.f[4], 0.01f, 100.f, v.frequency, m_replaced);
	if (u.mask & VUF_OCCLUSION)
		u.occlusion = v.occlusion = SndOcclusionToByte(it.f[7]);
	Emit(out, BT_SND, t_us, SND_UPDATE, u);
}

void CSoundEncoder::Globals(const SSndItem& it, uint64_t t_us, CGroupOut& out)
{
	SSndGlobals g;
	if (m_have_globals) {
		g.effects = Keep(it.f[0], 0.f, 16.f, m_globals.effects, m_replaced);
		g.factor = Keep(it.f[1], 0.f, 16.f, m_globals.factor, m_replaced);
		g.music = Keep(it.f[2], 0.f, 16.f, m_globals.music, m_replaced);
		g.master = Keep(it.f[3], 0.f, 16.f, m_globals.master, m_replaced);
	} else {
		g.effects = Clamp(it.f[0], 0.f, 16.f, 1.f, m_replaced);
		g.factor = Clamp(it.f[1], 0.f, 16.f, 1.f, m_replaced);
		g.music = Clamp(it.f[2], 0.f, 16.f, 1.f, m_replaced);
		g.master = Clamp(it.f[3], 0.f, 16.f, 1.f, m_replaced);
	}
	g.paused = it.value != 0;
	const bool was_paused = m_have_globals && m_globals.paused;
	// The core pauses the emitters that exist at the pause and lets them go on at its end: their offsets stand
	// still in between (SoundRender_Emitter_FSM.cpp moves dwTimeStarted along).
	if (g.paused && !was_paused) {
		for (uint32_t i = 0; i < m_live; ++i) {
			SVoice& v = m_voice[i];
			v.offset_ms = Present(v, t_us);
			v.at_us = t_us;
			v.frozen = true;
		}
	} else if (!g.paused && was_paused) {
		for (uint32_t i = 0; i < m_live; ++i) {
			SVoice& v = m_voice[i];
			if (v.frozen) {
				v.frozen = false;
				v.at_us = t_us;
			}
		}
	}
	m_globals = g;
	m_have_globals = true;
	Emit(out, BT_SND, t_us, SND_GLOBALS, g);
}

void CSoundEncoder::StopAll(uint64_t t_us, CGroupOut& out)
{
	for (uint32_t i = 0; i < m_live; ++i) {
		SSndStop s = { m_voice[i].file, true };
		Emit(out, BT_SND, t_us, SND_STOP, s);
	}
	m_live = 0;
	memset(m_hash, 0xFF, sizeof(m_hash));
}

// ----- state

void CSoundEncoder::Key(uint64_t t_us, CGroupOut& out)
{
	if (m_have_globals)
		Emit(out, BT_SND, t_us, SND_GLOBALS, m_globals);
	for (uint32_t i = 0; i < m_live; ++i) {
		SVoice& v = m_voice[i];
		if (!v.puppet_key && v.object && m_puppets) {
			v.puppet_key = m_puppets->KeyOf(v.object);
			// An address that had no puppet for a second is not asked for again: it may get another owner.
			if (t_us > v.start_us + 1000000)
				v.object = 0;
		}
		if (PutStart(v, VOF_CARRIED, Present(v, t_us), t_us, out) && v.stopping) {
			// The fade is part of the state: a reader that starts here must know it.
			SSndStopping s = { v.file };
			Emit(out, BT_SND, t_us, SND_STOPPING, s);
		}
	}
}

void CSoundEncoder::Epoch(uint32_t, CGroupOut&)
{
	// The voices go on playing through a load: the walk stops those that end, and the key group of the epoch
	// lists the others. Their objects are gone, and a puppet lives inside one epoch only.
	for (uint32_t i = 0; i < m_live; ++i)
		m_voice[i].puppet_key = m_voice[i].object = 0;
}

void CSoundEncoder::Idle(uint64_t t_us, CGroupOut& out)
{
	if (m_over_limit) {
		SEvtNote note = { NOTE_VOICE_LIMIT, m_over_limit };
		m_over_limit = 0;
		Emit(out, BT_EVT, t_us, EVT_NOTE, note);
	}
	if (m_replaced) {
		SEvtNote note = { NOTE_NOT_FINITE, m_replaced };
		m_replaced = 0;
		Emit(out, BT_EVT, t_us, EVT_NOTE, note);
	}
}

void CSoundEncoder::TakeEnd(CGroupOut& out)
{
	Idle(out.Now(), out);
}

}	// namespace srmd
