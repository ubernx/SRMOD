#pragma once

// The WORLD, ENV and HUD encoder of the recorder (design D.4, D.5, E.6,
// E.6a WORLD, ENV, CAM HUDSET to HUDT, E.9, E.12): it reads the facts of the world capture (SRMDemoWorldFacts.h) on the
// writer thread and keeps the mirrors of the three state tables: puppets, lights and weather, and the HUD model.
//
// - Puppet ids rise from 1 per take and are never used again. The capture's keys are mapped to them per epoch. A
//   puppet whose new parent has a higher id than its own is spawned again under a new id (E.12: parent below own id),
//   and so are its children when their parent is spawned again.
// - Blends follow the blend clock rule of E.6a: BLENDS when the set or a field other than the two clocks changed,
//   else TICK, with clocks only when they left the tolerances. The actor's puppet (and the HUD model) use the
//   recorder clock when the engine left them more than 66 ms behind.
//   Such a model stays on the recorder clock until the engine has updated it at three ticks in a row.
// - Key groups rewrite every table. A key BLENDS or HUDB gives its age against the dwTimeGlobal of the last FRAME
//   fact (CGroupOut::TimeGlobal), as the reader forms U from the last F record before it.
// - The HUD records share the CAM block with the evidence encoder's C, whose base is the C before it in the block.
//   So this encoder never opens a CAM block: while the block is fresh it leaves the sample out (and a Key leaves
//   the HUD state for the next sample).
// - Values outside the limits of E.12 are replaced (last valid value, or a neutral one where there is none) and
//   counted in EVT NOTE 1; puppets over the limit of 4096, and blends, spins or bones over the mirror's pools, in
//   NOTE 3, and so are lights over their limit of 256.
//
// Pure: standard library types only, nothing throws. The small tables are allocated at the first take; puppets and
// the blend, spin and bone mirrors in pieces as they are first needed (gate L.3, review w1-laned-r1 A3), and kept
// for the life of the process.

#include "SrmWriter.h"
#include "SrmPuppetMap.h"
#include "../SRMDemoWorldFacts.h"
#include "../format/SrmRecordsWorld.h"

#include <stdlib.h>
#include <string.h>

namespace srmd {

enum
{
	kMaxPuppets = 4096,			// live in a take (E.12)
	kPuppetBlendSets = 256,		// puppets with blends at the same time (measured: at most 95)
	kPuppetSpinSets = 256,		// puppets with spins at the same time (six classes, D.5)
	kPuppetBoneSets = 256,		// puppets with physics bones at the same time (measured: at most 50)
	kMaxLights = kWfMaxLights
};

// kCount items of T, allocated (zeroed) in pieces of kPiece when Ensure first asks for one of a piece.
template <class T, uint32_t kCount, uint32_t kPiece> class CPieces
{
public:
	CPieces() { memset(m_piece, 0, sizeof(m_piece)); }
	~CPieces()
	{
		for (uint32_t i = 0; i < kPieces; ++i)
			free(m_piece[i]);
	}
	CPieces(const CPieces&) = delete;
	CPieces& operator=(const CPieces&) = delete;
	// False: no memory. i < kCount.
	bool Ensure(uint32_t i)
	{
		T*& p = m_piece[i / kPiece];
		if (!p)
			p = (T*)calloc(kPiece, sizeof(T));
		return p != nullptr;
	}
	// Only for an item whose piece Ensure made.
	T& operator[](uint32_t i) const { return m_piece[i / kPiece][i % kPiece]; }
	size_t Bytes() const
	{
		size_t n = 0;
		for (uint32_t i = 0; i < kPieces; ++i)
			n += m_piece[i] ? kPiece * sizeof(T) : 0;
		return n;
	}
private:
	enum : uint32_t { kPieces = (kCount + kPiece - 1) / kPiece };
	T* m_piece[kPieces];
};

// Where a model stands between the engine's clock and the recorder's (E.6a "Recorder clock").
struct SRecorderClock
{
	uint32_t update_time;		// Update_LastTime at the last blend fact
	uint32_t tick;				// the world tick of that fact
	uint8_t fresh_left;			// fresh ticks in a row that still lack; 0: on the engine's clock
};

struct SWfSpawnView;				// a WFI_SPAWN item with its names (SrmEncWorld.cpp)

class CWorldEncoder : public ISrmStreamEncoder, public ISrmPuppetMap
{
public:
	CWorldEncoder();
	~CWorldEncoder();
	CWorldEncoder(const CWorldEncoder&) = delete;
	CWorldEncoder& operator=(const CWorldEncoder&) = delete;

	virtual void TakeStart(CGroupOut& out);
	virtual void Fact(uint16_t ring_type, uint64_t t_us, const void* p, uint32_t n, CGroupOut& out);
	virtual void Blob(uint32_t, const void*, uint32_t, bool, CGroupOut&) {}
	virtual void Key(uint64_t t_us, CGroupOut& out);
	virtual void Epoch(uint32_t epoch, CGroupOut& out);
	virtual void Idle(uint64_t t_us, CGroupOut& out);
	virtual void TakeEnd(CGroupOut& out);

	// ISrmPuppetMap: for the encoders that run beside this one.
	virtual uint32_t KeyOf(uint32_t object) const;
	virtual uint32_t PuppetOf(uint32_t key) const;
	virtual void Cut();

	// For the tests.
	uint32_t Live() const { return m_live; }
	uint32_t Lights() const { return m_light_count; }
	size_t TableBytes() const;						// memory of the mirrors

private:
	// b: the mirror. ended_motion: by slot, the motion of a blend the recorder clock ended (SPuppet::ended).
	struct SBlendSet { SBlendState b[kMaxBlends]; uint32_t ended_motion[kMaxBlends]; };
	struct SBoneSet { SBonePose b[kMaxBones]; };
	struct SSpinSet { SSpin s[kMaxSpins]; };
	struct SPuppet
	{
		uint32_t key, id, parent_key;
		uint32_t object;			// address of the game's object, 0: not told
		uint16_t parent;			// slot of the parent puppet, kNone: none
		uint8_t cls, flags;
		uint32_t visual, section;	// dict
		SAttachment attachment;		// parent field: the parent's puppet id
		bool seen;
		// X
		bool have_x;
		SWorldX x;					// the last X written
		uint32_t base_gen;
		SWorldX base;				// the X before in this block (base_gen == m_gen)
		// pose
		bool have_mask, have_pose;
		uint64_t mask;
		uint8_t pose_flags, root;
		uint16_t blends;			// index into m_blend_sets, kNone: none
		uint8_t blend_count;
		bool have_blends;			// the reader holds the state of 'blends'
		uint32_t u_ms;				// U of the state
		uint64_t ended;				// slots the recorder clock ended while the engine still lists them
		SRecorderClock clock;		// the actor's puppet only
		uint8_t spin_count;
		bool have_spins;
		uint16_t spins;				// index into m_spin_sets, kNone: none
		uint16_t bones;				// index into m_bone_sets, kNone: none
		uint8_t bone_count;
	};
	struct SLight { uint32_t key, id; SEnvLight rec; bool seen; };
	enum { kHash = 2 * kMaxPuppets, kNone = 0xFFFF };

	// Puppets.
	int Find(uint32_t key) const;
	uint32_t Slot(uint32_t key) const;
	void HashInsert(uint32_t key, uint16_t index);
	void HashRemove(uint32_t key);
	void Despawn(int index, uint64_t t_us, CGroupOut& out, bool write);
	void DespawnAll(uint64_t t_us, CGroupOut& out, bool write);
	int Spawn(const SWfSpawnView& s, int parent, uint64_t t_us, CGroupOut& out);
	void Respawn(int index, uint64_t t_us, CGroupOut& out);
	bool PutSpawn(SPuppet& p, uint64_t t_us, CGroupOut& out);
	void WriteFull(SPuppet& p, uint64_t t_us, CGroupOut& out, bool cut);
	void Unorder(uint16_t index);
	void SpawnItem(int& index, const SWfSpawnView& s, uint64_t t_us, CGroupOut& out);
	void Move(SPuppet& p, const float m[12], uint64_t t_us, CGroupOut& out);
	void Skel(SPuppet& p, const SWfSkel& s, uint64_t t_us, CGroupOut& out);
	void Spins(SPuppet& p, const SWfSpin* items, uint32_t count, uint64_t t_us, CGroupOut& out);
	void Bones(SPuppet& p, const SWfBone* items, uint32_t count, uint64_t t_us, CGroupOut& out);
	void Tick(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out);

	// The blends of a fact, checked against E.12 (the rule itself is a function of the .cpp).
	uint32_t CleanBlends(const SWfBlend* in, uint32_t n, SBlendState* out);

	// ENV and HUD.
	void Lights(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out);
	void Weather(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out);
	void Hud(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out);
	void HudState(uint64_t t_us, CGroupOut& out);

	bool PutWorld(CGroupOut& out, uint64_t t_us, uint8_t type, const uint8_t* body, size_t n);
	template <class T> bool Emit(CGroupOut& out, uint8_t block, uint64_t t_us, uint8_t type, const T& v);
	float Keep(float v, float low, float high, float last);
	uint32_t KeyTime(const CGroupOut& out) const;
	bool Allocate();
	void Reset();					// empty tables: a take or an epoch begins
	// Takes an item of a pool, its piece made. -1: none left or no memory (counted in NOTE 3).
	template <class P> int Take(P& pieces, uint16_t* free_list, uint32_t& free_count);

	CPieces<SPuppet, kMaxPuppets, 512> m_puppet;	// slots
	uint16_t* m_order;				// live slots in rising id order
	uint16_t* m_free;				// free slots, the lowest on top
	uint16_t* m_hash;				// slot by key, kNone: free; null until the first take
	CPieces<SBlendSet, kPuppetBlendSets, 16> m_blend_sets;
	uint16_t* m_blend_free;
	CPieces<SSpinSet, kPuppetSpinSets, 64> m_spin_sets;
	uint16_t* m_spin_free;
	CPieces<SBoneSet, kPuppetBoneSets, 32> m_bone_sets;
	uint16_t* m_bone_free;
	uint32_t m_live, m_free_count, m_blend_free_count, m_spin_free_count, m_bone_free_count;
	uint32_t m_next_id;
	uint32_t m_gen;					// counts WORLD blocks
	uint32_t m_ticks;				// counts WF_TICK facts
	bool m_cut_actor;				// the next X of the actor's puppet is a cut (a teleport)
	uint32_t m_time_global;			// the newest dwTimeGlobal of a fact
	uint8_t* m_scratch;				// one record body

	SLight m_light[kMaxLights];
	uint32_t m_light_count, m_next_light;

	bool m_have_weather;
	SEnvWeather m_weather;

	// HUD
	bool m_hud_set_written, m_hud_due, m_have_hudx;
	SCamHudSet m_hud_set;
	SCamHudX m_hudx;
	SBlendState m_hud_blend[kMaxBlends];
	uint8_t m_hud_blend_count;
	bool m_hud_have_blends;
	uint32_t m_hud_u_ms;
	uint64_t m_hud_ended;
	uint32_t m_hud_ended_motion[kMaxBlends];
	SRecorderClock m_hud_clock;

	uint32_t m_replaced, m_over;	// NOTE 1, NOTE 3
};

// The puppets of the exe's own encoder, the one that is registered.
ISrmPuppetMap& WorldPuppets();

}	// namespace srmd
