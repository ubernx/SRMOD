#pragma once

// The FX encoder of the recorder (design D.4, D.5, E.6, E.6a FX and
// ENV BOLT, E.12): it reads the facts of the effect capture (SRMDemoFxFacts.h) on the writer thread and keeps the
// state table of the FX stream: the live effects.
//
// - Effect and bullet ids rise from 1 per take and are never used again. The capture's keys are mapped to them per
//   epoch; a fact of a key that has no id is ignored.
// - A key group writes LIVE for every live effect in rising id order. Wallmarks and bullets are events and are in no
//   key group (E.6); the encoder only keeps the bullets in flight to map their keys.
// - LIVE of the capture (the start of a take, or after a lost fact) gives a new effect a LIVE record, which carries
//   the time since its PLAY; for an effect that has an id it gives the records of what changed.
// - Values outside the limits of E.12 are replaced by the last valid one or the record is left out, and counted in
//   EVT NOTE 1; effects and bullets over the limits of E.12 (1024 each), and what the capture could not follow, in
//   NOTE 3.
// - ENV BOLT (lightning) goes into the ENV block, which has no base and is shared with the world encoder.
//
// Pure: standard library types only, nothing throws. The tables are allocated once, at the first take.

#include "SrmWriter.h"
#include "../SRMDemoFxFacts.h"
#include "../format/SrmRecordsWorld.h"

namespace srmd {

enum
{
	kMaxLiveEffects = 1024,		// E.12
	kMaxLiveBullets = 1024		// E.12
};

class CFxEncoder : public ISrmStreamEncoder
{
public:
	CFxEncoder();
	~CFxEncoder();
	CFxEncoder(const CFxEncoder&) = delete;
	CFxEncoder& operator=(const CFxEncoder&) = delete;

	virtual void TakeStart(CGroupOut& out);
	virtual void Fact(uint16_t ring_type, uint64_t t_us, const void* p, uint32_t n, CGroupOut& out);
	virtual void Blob(uint32_t, const void*, uint32_t, bool, CGroupOut&) {}
	virtual void Key(uint64_t t_us, CGroupOut& out);
	virtual void Epoch(uint32_t epoch, CGroupOut& out);
	virtual void Idle(uint64_t t_us, CGroupOut& out);
	virtual void TakeEnd(CGroupOut& out);

	// For the tests.
	uint32_t Effects() const { return m_effect_count; }
	uint32_t Bullets() const { return m_bullet_count; }
	uint32_t EffectOf(uint32_t key) const;		// 0: no id
	uint32_t BulletOf(uint32_t key) const;		// 0: no id

private:
	struct SEffect
	{
		uint32_t key, id;
		uint32_t effect;		// dict particle effect
		uint8_t flags;			// EEffectFlag
		bool have_parent;
		int64_t play_us;		// time of the last PLAY in the take, may lie before its start
		float m[12], v[3];
	};
	struct SBullet { uint32_t key, id; float start[3]; };
	enum { kHash = 2 * kMaxLiveEffects, kNone = 0xFFFF };

	// Key to place, open addressing; keys are never 0. A removal moves the places behind it, so the table is built
	// again then (at most 1024 entries, on the writer thread).
	struct SIndex
	{
		uint32_t key[kHash];
		uint16_t place[kHash];
		void Clear();
		int Find(uint32_t k) const;
		void Insert(uint32_t k, uint16_t p);
	};

	SEffect* FindEffect(uint32_t key);
	SBullet* FindBullet(uint32_t key);
	SEffect* NewEffect(uint32_t key, const char* name, uint32_t n, uint8_t flags, CGroupOut& out);
	void RemoveEffect(SEffect* e);
	void RemoveBullet(SBullet* b);
	void Reindex(bool effects);

	void Create(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out);
	void Live(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out);
	void Play(SEffect& e, uint64_t t_us, CGroupOut& out);
	void Stop(SEffect& e, bool deferred, uint64_t t_us, CGroupOut& out);
	void Parent(SEffect& e, const float m[12], const float v[3], bool xform, uint64_t t_us, CGroupOut& out);
	void Wallmark(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out);
	void Bullet(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out);
	void BulletEnd(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out);
	void Bolt(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out);

	template <class T> bool Emit(CGroupOut& out, uint8_t block, uint64_t t_us, uint8_t type, const T& v);
	bool Allocate();
	void Reset();					// empty tables: a take or an epoch begins

	SEffect* m_effect;				// kMaxLiveEffects, in rising id order (the ids rise with the place)
	SBullet* m_bullet;				// kMaxLiveBullets, in rising id order
	SIndex* m_effect_index;			// key to place
	SIndex* m_bullet_index;
	uint8_t* m_scratch;				// one record body
	uint32_t m_effect_count, m_bullet_count;
	uint32_t m_next_effect, m_next_bullet;
	uint32_t m_replaced, m_over;	// NOTE 1, NOTE 3
};

}	// namespace srmd
