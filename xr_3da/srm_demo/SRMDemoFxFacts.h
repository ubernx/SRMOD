#pragma once

// The ring facts of the effect capture (design D.2 rows 25 to 27 and
// 39, D.4, D.5, E.6a FX and ENV BOLT): what the hooks of particles, wallmarks, bullets (xrGame.dll) and lightning (the
// exe) push through SRMDemoPush, and what the FX encoder of the exe (rec/SrmEncFx) reads on the writer thread.
//
// It also holds CFxCapture, the table behind the particle and bullet hooks with the two rules that D.5 makes part of
// the hook: a parent update is sent once per world tick (the last one of the tick wins), and a stop of an effect that
// does not play is dropped. It lives here, header only, because xrGame.dll compiles it (cap/SrmCapFx.cpp) and the
// standalone test drives it without the game.
//
// Pure: standard library types only, nothing throws, nothing allocates.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "rec/SrmRing.h"

namespace srmd {

enum EFxFact : uint16_t
{
	FXF_CREATE = RT_FX + 1,		// SFxfCreate + name
	FXF_PLAY = RT_FX + 2,		// SFxfKey
	FXF_STOP = RT_FX + 3,		// SFxfKey, arg: 1 deferred
	FXF_PARENT = RT_FX + 4,		// SFxfParent
	FXF_DESTROY = RT_FX + 5,	// SFxfKey
	FXF_LIVE = RT_FX + 6,		// SFxfLive + name: the whole state of an effect (start of a take, after a lost fact)
	FXF_WALLMARK = RT_FX + 7,	// SFxfWallmark + texture name
	FXF_BULLET = RT_FX + 8,		// SFxfBullet
	FXF_BULLETEND = RT_FX + 9,	// SFxfBulletEnd
	FXF_BOLT = RT_FX + 10,		// SFxfBolt
	FXF_OVER = RT_FX + 11		// SFxfKey, arg: effects and bullets that the capture could not follow (NOTE 3)
};

enum
{
	kFxNameMax = 128,			// bytes of an effect or texture name in a fact (longer: sent with length 0, which the
								// dictionary refuses and counts; a cut name would be taken as another name)
	kFxCapEffects = 1024,		// live effects the capture follows (E.12: 1024 live effects)
	kFxCapBullets = 2048		// bullets in the engine's list that the capture follows
};

// The flags of an effect: those of FX LIVE (EEffectFlag of SrmRecordsWorld.h, repeated here to stay pure).
enum EFxfFlag : uint8_t { FXFF_AUTO_REMOVE = 1, FXFF_PLAYING = 2, FXFF_STOPPING = 4, FXFF_XFORM = 8 };	// XFORM: see SFxfParent

// Keys are the capture's: never 0, never used twice in a process. The encoder maps them to the ids of the take.
struct SFxfKey { uint32_t key, arg; };
struct SFxfCreate { uint32_t key; uint8_t flags; uint8_t pad; uint16_t name_len; };		// flags: FXFF_AUTO_REMOVE
// Rows i, j, k, c. xform: 1 the matrix came from SetXFORM (the effect is simulated in its space), 0 from UpdateParent.
struct SFxfParent { uint32_t key; float matrix[12]; float velocity[3]; uint32_t xform; };
struct SFxfLive
{
	uint32_t key;
	uint8_t flags;				// EFxfFlag
	uint8_t have_parent;		// 0: matrix and velocity are not known yet
	uint16_t name_len;
	uint64_t since_play_us;		// 0: not playing, or the play is older than what the capture knows
	float matrix[12];
	float velocity[3];
	uint32_t pad;
};
struct SFxfWallmark { float point[3]; float size; uint32_t triangle; uint16_t name_len; uint16_t pad; };	// + texture
struct SFxfBullet
{
	uint32_t key;
	float position[3], direction[3];
	float speed;
	uint8_t flags;				// bit 0 tracer
	uint8_t colour;
	uint16_t pad;
};
struct SFxfBulletEnd { uint32_t key; float position[3]; };
struct SFxfBolt { uint32_t model; float matrix[12]; float life; };						// rows i, j, k, c

// ---------------------------------------------------------------------------------------------
// The capture table of the particle and bullet hooks
// ---------------------------------------------------------------------------------------------

// What the engine side gives the table.
struct IFxCaptureHost
{
	// SRMDemoPush. False: no take records, its start is not in the ring yet, or no room.
	virtual bool Push(uint16_t type, uint64_t qpc, const void* a, uint32_t na, const void* b, uint32_t nb) = 0;
	// A static effect of the level (level.ps_static): the player makes those itself, so they are never recorded.
	virtual bool IsStatic(const void* effect) = 0;
protected:
	~IFxCaptureHost() {}
};

// The moment of one hook call.
struct SFxNow
{
	uint64_t qpc;				// SRMDemoStamp
	uint64_t frequency;			// of the QPC
	uint32_t frame;				// Device.dwFrame
	uint32_t tick;				// floor(dwTimeGlobal x hz / 1000), the world tick of D.4
	bool record;				// srm_demos_record_world at the start of the take
};

// One object per process; the caller holds a lock around Begin and the call that follows it, because the hooks run on
// the main and the secondary thread. Effects are known by their address and visual; an address is only compared, the
// table never reads an effect.
//
// - A new effect stays pending until the first hook call of a later frame. Then it is published (CREATE, PARENT,
//   PLAY, STOP as far as they happened) unless the host calls it static: the level makes its static effects with
//   Create, UpdateParent and Play and lists them only afterwards, in the same frame.
// - PARENT of a published effect is kept and sent at the first hook call of the next world tick: the last one of a
//   tick wins. A PLAY or STOP sends a kept parent first, so the effect starts and stops where it was.
// - STOP of an effect that does not play is dropped, and so is a deferred STOP of an effect that stops already (the
//   weather effect is stopped every frame indoors). An immediate STOP ends a deferred one.
// - The world tick calls WorldTick (SampleWorld, under the same lock): it sends what is due without another hook call.
//   At the first tick of a take or an epoch, whose start empties the encoder's tables, every published effect is
//   sent again as LIVE. So is it after a push that failed (no take, no room, recording of the world off).
// - Effects made while the hooks were off are adopted: at their next hook call, or by the walk over the engine's
//   list that the caller makes at the first world tick of a take.
// - Bullets: a copy of the engine's list order (add at the back, remove by moving the last one into the hole) gives
//   each bullet its key. When the counts disagree the copy starts again and the bullets before are not followed.
class CFxCapture
{
public:
	CFxCapture() { Reset(); }

	void Reset()
	{
		memset(this, 0, sizeof(*this));
		for (uint32_t i = 0; i < kHash; ++i)
			m_hash[i] = kNone;
		for (uint32_t i = 0; i < kFxCapEffects; ++i)
			m_free[i] = (uint16_t)(kFxCapEffects - 1 - i);
		m_free_count = kFxCapEffects;
		m_next_key = 1;
	}

	// First in every hook call: sends what is due.
	void Begin(const SFxNow& now, IFxCaptureHost& host)
	{
		m_now = now;
		m_host = &host;
		if (!m_started) {
			m_started = true;
			m_frame = now.frame;
			m_tick = now.tick;
		}
		if (!now.record)
			m_synced = false;
		else if (!m_synced)
			Resync();
		if (now.frame != m_frame) {
			m_frame = now.frame;
			Publish();
		}
		if (now.tick != m_tick) {
			m_tick = now.tick;
			FlushParents();
		}
		if (m_over && now.record) {
			const SFxfKey f = { 0, m_over };
			if (Push(FXF_OVER, now.qpc, &f, sizeof(f)))
				m_over = 0;
		}
	}

	// At the world tick. first: the first tick of a take or an epoch, whose start empties the encoder's tables.
	void WorldTick(const SFxNow& now, IFxCaptureHost& host, bool first)
	{
		if (first)
			m_synced = false;
		Begin(now, host);
	}

	// True when the table follows this effect. Otherwise the caller adopts it before a PLAY, STOP or PARENT.
	bool Known(const void* fx, const void* visual) const { return Find(fx, visual) >= 0; }

	void Create(const void* fx, const void* visual, const char* name, size_t n, bool auto_remove)
	{
		Destroy(fx);			// the address was freed without a destroy that the table saw
		Add(fx, visual, name, n, auto_remove ? FXFF_AUTO_REMOVE : 0, false);
	}

	// An effect that was made while the hooks were off: what the engine can tell about it now. parent: rows i, j, k, c
	// of the parent matrix, null when it is not known; xform: it came from SetXFORM.
	void Adopt(const void* fx, const void* visual, const char* name, size_t n, bool auto_remove, bool playing,
		const float* parent = 0, bool xform = false)
	{
		Destroy(fx);			// another effect had this address
		Add(fx, visual, name, n, (uint8_t)((auto_remove ? FXFF_AUTO_REMOVE : 0) | (playing ? FXFF_PLAYING : 0)), playing);
		if (parent)
			Parent(fx, visual, parent, 0, xform);
	}

	void Play(const void* fx, const void* visual)
	{
		const int i = Find(fx, visual);
		if (i < 0)
			return;
		SEntry& e = m_entry[i];
		e.flags = (uint8_t)((e.flags | FXFF_PLAYING) & ~FXFF_STOPPING);
		e.play_qpc = m_now.qpc;
		if (e.state == ES_PENDING) {
			e.pending_play = true;
			e.pending_stop = false;
			return;
		}
		if (e.state != ES_LIVE)
			return;
		SendParent(e);
		const SFxfKey f = { e.key, 0 };
		Push(FXF_PLAY, m_now.qpc, &f, sizeof(f));
	}

	void Stop(const void* fx, const void* visual, bool deferred)
	{
		const int i = Find(fx, visual);
		if (i < 0)
			return;
		SEntry& e = m_entry[i];
		if (!(e.flags & FXFF_PLAYING) || ((e.flags & FXFF_STOPPING) && deferred))
			return;				// does not play, or stops already: dropped (D.5). An immediate stop ends a deferred one.
		e.flags = (uint8_t)(deferred ? e.flags | FXFF_STOPPING : e.flags & ~(FXFF_PLAYING | FXFF_STOPPING));
		if (e.state == ES_PENDING) {
			e.pending_stop = true;
			e.stop_deferred = deferred;
			e.stop_qpc = m_now.qpc;
			return;
		}
		if (e.state != ES_LIVE)
			return;
		SendParent(e);
		const SFxfKey f = { e.key, deferred ? 1u : 0u };
		Push(FXF_STOP, m_now.qpc, &f, sizeof(f));
	}

	// velocity may be null: zero. xform: the call was SetXFORM, not UpdateParent.
	void Parent(const void* fx, const void* visual, const float m[12], const float v[3], bool xform = false)
	{
		const int i = Find(fx, visual);
		if (i < 0)
			return;
		SEntry& e = m_entry[i];
		memcpy(e.m, m, sizeof(e.m));
		if (v)
			memcpy(e.v, v, sizeof(e.v));
		else
			memset(e.v, 0, sizeof(e.v));
		e.have_parent = true;
		e.flags = (uint8_t)(xform ? e.flags | FXFF_XFORM : e.flags & ~FXFF_XFORM);
		e.parent_qpc = m_now.qpc;
		if (e.state != ES_LIVE)
			return;
		e.dirty = true;
		if (!e.listed_dirty && m_dirty_count < kFxCapEffects) {
			e.listed_dirty = true;
			m_dirty[m_dirty_count++] = (uint16_t)i;
		}
	}

	void Destroy(const void* fx)
	{
		const int i = Find(fx, 0);
		if (i < 0)
			return;
		SEntry& e = m_entry[i];
		if (e.state == ES_LIVE) {
			const SFxfKey f = { e.key, 0 };
			Push(FXF_DESTROY, m_now.qpc, &f, sizeof(f));
		}
		Free(i);
	}

	void Wallmark(const char* texture, size_t n, const float point[3], float size, uint32_t triangle)
	{
		if (!m_now.record || !n)
			return;
		SFxfWallmark f;
		memset(&f, 0, sizeof(f));
		memcpy(f.point, point, sizeof(f.point));
		f.size = size;
		f.triangle = triangle;
		f.name_len = (uint16_t)(n > kFxNameMax ? 0 : n);
		Push(FXF_WALLMARK, m_now.qpc, &f, sizeof(f), texture, f.name_len);
	}

	// index: the place of the new bullet in the engine's list, count: the length of the list with it.
	void BulletAdd(uint32_t index, uint32_t count, const float position[3], const float direction[3], float speed,
		bool tracer, uint8_t colour)
	{
		if (count > kFxCapBullets || index + 1 != count) {
			if (m_bullets_valid)
				++m_over;
			m_bullets_valid = false;
			return;
		}
		if (!m_bullets_valid || index != m_bullet_count) {
			// The copy starts again: the bullets before are not followed (their keys are 0).
			memset(m_bullet, 0, sizeof(m_bullet));
			m_bullets_valid = true;
		}
		SFxfBullet f;
		memset(&f, 0, sizeof(f));
		f.key = NewKey();
		m_bullet[index] = f.key;
		m_bullet_count = count;
		memcpy(f.position, position, sizeof(f.position));
		memcpy(f.direction, direction, sizeof(f.direction));
		f.speed = speed;
		f.flags = tracer ? 1 : 0;
		f.colour = colour;
		if (m_now.record)
			Push(FXF_BULLET, m_now.qpc, &f, sizeof(f));
	}

	// index: the place of the bullet that goes, count: the length of the list before.
	void BulletRemove(uint32_t index, uint32_t count, const float position[3])
	{
		if (!m_bullets_valid || count != m_bullet_count || index >= count) {
			m_bullets_valid = false;
			return;
		}
		const uint32_t key = m_bullet[index];
		m_bullet[index] = m_bullet[count - 1];
		m_bullet[count - 1] = 0;
		m_bullet_count = count - 1;
		if (!key || !m_now.record)
			return;
		SFxfBulletEnd f;
		f.key = key;
		memcpy(f.position, position, sizeof(f.position));
		Push(FXF_BULLETEND, m_now.qpc, &f, sizeof(f));
	}

	// For the tests.
	uint32_t Effects() const { return kFxCapEffects - m_free_count; }
	uint32_t KeyOf(const void* fx) const { const int i = Find(fx, 0); return i < 0 ? 0 : m_entry[i].key; }
	bool Synced() const { return m_synced; }

private:
	enum { kHash = 2 * kFxCapEffects, kNone = 0xFFFF };
	enum EState : uint8_t { ES_FREE = 0, ES_PENDING = 1, ES_LIVE = 2, ES_STATIC = 3 };
	struct SEntry
	{
		const void* fx;
		const void* visual;
		uint32_t key;
		uint8_t state;			// EState
		uint8_t flags;			// EFxfFlag
		bool have_parent, dirty;
		bool listed_dirty, listed_pending;		// in m_dirty, m_pending; cleared only by the walk over the list
		bool pending_play, pending_stop, stop_deferred;
		uint16_t live_at;		// place in m_live
		uint64_t create_qpc, play_qpc, stop_qpc, parent_qpc;
		float m[12], v[3];
		uint16_t name_len;
		char name[kFxNameMax];
	};

	static uint32_t HashOf(const void* p)
	{
		const uint64_t a = (uint64_t)(uintptr_t)p;
		return (uint32_t)((a ^ (a >> 32)) * 2654435761u) >> 21;		// 11 bits: kHash = 2048
	}

	// visual 0: any visual.
	int Find(const void* fx, const void* visual) const
	{
		if (!fx)
			return -1;
		for (uint32_t s = HashOf(fx);; s = (s + 1) & (kHash - 1)) {
			const uint16_t i = m_hash[s];
			if (i == kNone)
				return -1;
			if (m_entry[i].fx == fx)
				return visual && m_entry[i].visual != visual ? -1 : i;
		}
	}

	uint32_t NewKey()
	{
		const uint32_t k = m_next_key++;
		if (!m_next_key)
			m_next_key = 1;
		return k;
	}

	void Add(const void* fx, const void* visual, const char* name, size_t n, uint8_t flags, bool playing)
	{
		if (!fx || !m_free_count) {
			++m_over;
			return;
		}
		const uint16_t i = m_free[--m_free_count];
		SEntry& e = m_entry[i];
		const bool lp = e.listed_pending, ld = e.listed_dirty;
		memset(&e, 0, sizeof(e));
		e.listed_pending = lp;
		e.listed_dirty = ld;
		e.fx = fx;
		e.visual = visual;
		e.key = NewKey();
		e.state = ES_PENDING;
		e.flags = flags;
		e.create_qpc = m_now.qpc;
		if (playing) {
			// The play happened before the table knew the effect: its time is not known.
			e.pending_play = true;
			e.play_qpc = 0;
		}
		e.name_len = (uint16_t)(n > kFxNameMax ? 0 : n);
		if (name)
			memcpy(e.name, name, e.name_len);
		uint32_t s = HashOf(fx);
		while (m_hash[s] != kNone)
			s = (s + 1) & (kHash - 1);
		m_hash[s] = i;
		if (!e.listed_pending && m_pending_count < kFxCapEffects) {
			e.listed_pending = true;
			m_pending[m_pending_count++] = i;
		}
	}

	void Free(int i)
	{
		SEntry& e = m_entry[i];
		if (e.state == ES_LIVE) {
			const uint16_t last = m_live[--m_live_count];
			m_live[e.live_at] = last;
			m_entry[last].live_at = e.live_at;
		}
		// Linear probing: the entries behind the hole that would not be found any more move up.
		uint32_t hole = HashOf(e.fx);
		while (m_hash[hole] != i)
			hole = (hole + 1) & (kHash - 1);
		m_hash[hole] = kNone;
		for (uint32_t s = (hole + 1) & (kHash - 1); m_hash[s] != kNone; s = (s + 1) & (kHash - 1)) {
			const uint32_t home = HashOf(m_entry[m_hash[s]].fx);
			const bool stays = hole <= s ? (home > hole && home <= s) : (home > hole || home <= s);
			if (!stays) {
				m_hash[hole] = m_hash[s];
				m_hash[s] = kNone;
				hole = s;
			}
		}
		const bool lp = e.listed_pending, ld = e.listed_dirty;
		memset(&e, 0, sizeof(e));
		e.listed_pending = lp;
		e.listed_dirty = ld;
		m_free[m_free_count++] = (uint16_t)i;
	}

	bool Push(uint16_t type, uint64_t qpc, const void* a, uint32_t na, const void* b = 0, uint32_t nb = 0)
	{
		if (!m_now.record || !m_host->Push(type, qpc, a, na, b, nb)) {
			m_synced = false;
			return false;
		}
		return true;
	}

	void SendParent(SEntry& e)
	{
		if (!e.dirty)
			return;
		e.dirty = false;
		SFxfParent f;
		f.key = e.key;
		memcpy(f.matrix, e.m, sizeof(f.matrix));
		memcpy(f.velocity, e.v, sizeof(f.velocity));
		f.xform = e.flags & FXFF_XFORM ? 1 : 0;
		Push(FXF_PARENT, e.parent_qpc, &f, sizeof(f));
	}

	void FlushParents()
	{
		for (uint32_t k = 0; k < m_dirty_count; ++k) {
			SEntry& e = m_entry[m_dirty[k]];
			e.listed_dirty = false;
			if (e.state == ES_LIVE)
				SendParent(e);
		}
		m_dirty_count = 0;
	}

	// Pending effects become live or static. Called at the first call of a new frame, before its own work: so every
	// pending effect is of an earlier frame.
	void Publish()
	{
		for (uint32_t k = 0; k < m_pending_count; ++k) {
			const uint16_t i = m_pending[k];
			SEntry& e = m_entry[i];
			e.listed_pending = false;
			if (e.state != ES_PENDING)
				continue;
			if (m_host->IsStatic(e.fx)) {
				e.state = ES_STATIC;
				continue;
			}
			e.state = ES_LIVE;
			e.live_at = (uint16_t)m_live_count;
			m_live[m_live_count++] = i;
			SFxfCreate c = { e.key, (uint8_t)(e.flags & FXFF_AUTO_REMOVE), 0, e.name_len };
			Push(FXF_CREATE, e.create_qpc, &c, sizeof(c), e.name, e.name_len);
			if (e.have_parent) {
				e.dirty = true;
				SendParent(e);
			}
			if (e.pending_play) {
				const SFxfKey f = { e.key, 0 };
				Push(FXF_PLAY, e.play_qpc ? e.play_qpc : m_now.qpc, &f, sizeof(f));
			}
			if (e.pending_stop) {
				const SFxfKey f = { e.key, e.stop_deferred ? 1u : 0u };
				Push(FXF_STOP, e.stop_qpc, &f, sizeof(f));
			}
			e.pending_play = e.pending_stop = false;
		}
		m_pending_count = 0;
	}

	// Every published effect as LIVE. Stops at the first refused push: the next call tries again.
	void Resync()
	{
		m_synced = true;
		for (uint32_t k = 0; k < m_live_count; ++k) {
			SEntry& e = m_entry[m_live[k]];
			SFxfLive f;
			memset(&f, 0, sizeof(f));
			f.key = e.key;
			f.flags = e.flags;
			f.have_parent = e.have_parent ? 1 : 0;
			f.name_len = e.name_len;
			if ((e.flags & FXFF_PLAYING) && e.play_qpc && m_now.frequency && m_now.qpc > e.play_qpc) {
				const uint64_t ticks = m_now.qpc - e.play_qpc;
				f.since_play_us = ticks / m_now.frequency * 1000000 + ticks % m_now.frequency * 1000000 / m_now.frequency;
			}
			memcpy(f.matrix, e.m, sizeof(f.matrix));
			memcpy(f.velocity, e.v, sizeof(f.velocity));
			if (!m_host->Push(FXF_LIVE, m_now.qpc, &f, sizeof(f), e.name, e.name_len)) {
				m_synced = false;
				return;
			}
			e.dirty = false;
		}
	}

	SFxNow m_now;
	IFxCaptureHost* m_host;
	bool m_started, m_synced, m_bullets_valid;
	uint32_t m_frame, m_tick;
	uint32_t m_next_key, m_over;

	SEntry m_entry[kFxCapEffects];
	uint16_t m_hash[kHash];
	uint16_t m_free[kFxCapEffects];
	uint16_t m_live[kFxCapEffects];
	uint16_t m_pending[kFxCapEffects];
	uint16_t m_dirty[kFxCapEffects];
	uint32_t m_free_count, m_live_count, m_pending_count, m_dirty_count;

	uint32_t m_bullet[kFxCapBullets];
	uint32_t m_bullet_count;
};

}	// namespace srmd
