// The object walk of the game capture (SrmCapWorld.h; spec D.3, D.4, D.5): one WF_TICK fact per world tick.

#include "stdafx.h"
#include "SrmCapWorld.h"

#include "../../Level.h"
#include "../../Actor.h"
#include "../../Inventory.h"
#include "../../InventoryOwner.h"
#include "../../inventory_item.h"
#include "../../attachable_item.h"
#include "../../entity_alive.h"
#include "../../HudItem.h"
#include "../../Weapon.h"
#include "../../Missile.h"
#include "../../PhysicsShell.h"
#include "../../PhysicsShellHolder.h"
#include "../../ai/stalker/ai_stalker.h"
#include "../../ai/monsters/basemonster/base_monster.h"
#include "../../clsid_game.h"
#include "../../game_object_space.h"
#include "../../ai/trader/ai_trader.h"
#include "../../ai/monsters/boar/boar.h"
#include "../../helicopter.h"
#include "../../Car.h"
#include "../../../ISpatial.h"

#if defined(DEBUG) || defined(MIXED) || defined(SRM_DEMO_SELFCHECK)
#define SRMD_CAP_SELFCHECK
#endif

namespace srmd {
namespace cap {

bool g_world_tick_for_hud = false;

// The offsets of a weapon in the hands (Weapon.cpp, UpdatePosition): protected members.
SRMD_CAP_ROB(RWeaponOffset, CWeapon, Fmatrix, m_Offset)
SRMD_CAP_ROB(RStrapOffset, CWeapon, Fmatrix, m_StrapOffset)

u32 CopyBlends(CKinematicsAnimated* K, SWfBlend* out)
{
	const TBlendPool& pool = K->*Rob(RBlendPool());
	const TBlendCycles& cycles = K->*Rob(RBlendCycles());
	const BlendSVec& fx = K->*Rob(RBlendFx());
	const CBlend* const first = pool.size() ? &pool[0] : 0;
	u32 n = 0;
	for (u32 p = 0; p <= MAX_PARTS; ++p) {
		const BlendSVec& list = p < MAX_PARTS ? cycles[p] : fx;
		for (u32 i = 0; i < list.size() && n < kWfMaxBlends; ++i) {
			const CBlend& b = *list[i];
			SWfBlend& w = out[n++];
			// The blend's place in the pool is its identity from sample to sample (E.6a BLENDS slot).
			const ptrdiff_t slot = first ? &b - first : 255;
			w.slot = slot >= 0 && slot < (ptrdiff_t)MAX_BLENDED_POOL ? (u8)slot : (u8)255;
			w.kind = p < MAX_PARTS ? 0 : 1;
			w.state = (u8)b.blend;
			w.flags = (u8)((b.playing ? 1 : 0) | (b.stop_at_end ? 2 : 0));
			w.motion = b.motionID.val;
			w.bone_or_part = b.bone_or_part;
			w.amount = b.blendAmount;
			w.power = b.blendPower;
			w.accrue = b.blendAccrue;
			w.falloff = b.blendFalloff;
			w.time_current = b.timeCurrent;
			w.time_total = b.timeTotal;
			w.speed = b.speed;
		}
	}
	return n;
}

u8 CopyName(const char* s, char* out, u32 cap)
{
	u32 n = 0;
	if (s)
		while (n < cap && s[n]) {
			out[n] = s[n];
			++n;
		}
	if (s && s[n]) {
		if (cap)
			out[0] = 0;	// a caller that reads the buffer as text finds it empty
		return 0;		// longer than the room: no part of it is sent (a cut name would be another name)
	}
	return (u8)n;
}

}	// namespace cap

namespace cap_world {		// helpers of this file (C.1: one unit, a namespace per file)

using namespace cap;

enum
{
	kSampleBytes = 512 << 10,	// the recorder's buffer for one fact (SrmHooks.cpp)
	kEntries = 4096,			// objects with a puppet at the same time (E.12)
	kPiece = 512,				// entries are allocated in pieces as the level needs them (gate L.3; S4: 560 objects)
	kHash = 8192,
	kRefresh = 8,				// objects sent whole per tick although nothing changed (a lost fact heals)
	kCrowEvery = 6,				// crows at 5 Hz (D.4)
	kWorstObject = 8192,		// room one object can need: spawn, matrix, skeleton, 64 blends, 8 spins, 64 bones
	kRecorderClockMs = 66		// the engine's limit of one update: older, the encoder runs the actor's clock (E.6a)
};

// What the capture last put into a fact for one object.
struct SEntry
{
	const CObject* object;
	u32 key;
	u16 object_id;
	u32 tick;					// last seen
	bool sent;					// a SPAWN item went out
	u8 class_tag;				// ClassOf, once per object: a class never changes
	bool class_spins;
	// The casts the walk needs, once per object (a dynamic_cast from CObject at every tick costs, review A4).
	CInventoryOwner* owner;
	CEntityAlive* alive;
	CPhysicsShellHolder* holder;
	u8 cls, flags, attach;
	u8 bones[3];
	u32 parent_key;
	float offset[12];
	const void* visual;			// shared_str values: the same text is the same pointer
	const void* section;
	bool have_xform;
	float xform[12];
	bool have_skel;
	u64 mask;
	u16 root;
	u8 skel_flags;
	bool have_update;
	u32 update_time;
	bool awake;					// the shell had an awake element at the last tick
	u64 side_known, side_right;	// by bone: the side of its turn is known, and it is the right one (Spins)
};

SEntry* s_piece[kEntries / kPiece];		// the entries, the live ones in [0, s_count)
u16* s_hash = 0;				// index of an entry + 1, 0: free
u32 s_count = 0;
u32 s_visited = 0;				// entries seen in this tick
u32 s_next_key = 1;				// keys are never used twice in a process
u32 s_tick = 0;
u32 s_refresh = 0;

u32 HashOf(const CObject* o) { return ((u32)(size_t)o * 2654435761u) >> 19; }

SEntry& At(u32 i) { return s_piece[i / kPiece][i % kPiece]; }

// Makes the piece of entry i. False: no memory.
bool Ensure(u32 i)
{
	SEntry*& p = s_piece[i / kPiece];
	if (!p)
		p = (SEntry*)malloc(kPiece * sizeof(SEntry));
	return p != 0;
}

int Find(const CObject* o, u16 id)
{
	for (u32 h = HashOf(o);; h = (h + 1) & (kHash - 1)) {
		const u16 v = s_hash[h];
		if (!v)
			return -1;
		const SEntry& e = At(v - 1);
		if (e.object == o && e.object_id == id)
			return v - 1;
	}
}

void HashAdd(u32 index)
{
	u32 h = HashOf(At(index).object);
	while (s_hash[h])
		h = (h + 1) & (kHash - 1);
	s_hash[h] = (u16)(index + 1);
}

bool Allocate()
{
	if (!s_hash)
		s_hash = (u16*)malloc(kHash * sizeof(u16));
	return s_hash && Ensure(0);
}

void Clear()
{
	s_count = 0;
	memset(s_hash, 0, kHash * sizeof(u16));
}

// Keeps the entries seen in this tick and builds the hash again. Only after a tick that did not see every entry.
void Compact()
{
	u32 kept = 0;
	for (u32 i = 0; i < s_count; ++i)
		if (At(i).tick == s_tick) {
			if (kept != i)
				At(kept) = At(i);
			++kept;
		}
	s_count = kept;
	memset(s_hash, 0, kHash * sizeof(u16));
	for (u32 i = 0; i < s_count; ++i)
		HashAdd(i);
}

// The class tag of SPAWN (E.6a), and whether the bone callbacks of the class may be called (D.5: a fixed list; never
// bloodsucker and controller, whose callbacks move their own clock).
u8 ClassOf(CObject* o, bool& spins)
{
	CGameObject* g = smart_cast<CGameObject*>(o);
	spins = false;
	if (!g)
		return PC_OTHER;
	if (g->cast_actor()) {
		spins = true;
		return PC_ACTOR;
	}
	if (g->cast_stalker()) {
		spins = true;
		return PC_STALKER;
	}
	if (smart_cast<CAI_Trader*>(o)) {
		spins = true;
		return PC_STALKER;
	}
	if (o->CLS_ID == CLSID_AI_CROW)		// by class id: ai_crow.h does not compile beside the skeleton headers
		return PC_CROW;
	if (g->cast_base_monster()) {
		spins = smart_cast<CAI_Boar*>(o) != 0;
		return PC_MONSTER;
	}
	if (smart_cast<CHelicopter*>(o)) {
		spins = true;
		return PC_VEHICLE;
	}
	if (smart_cast<CCar*>(o)) {
		spins = true;
		return PC_VEHICLE;
	}
	if (g->cast_custom_monster())
		return PC_MONSTER;
	if (g->cast_weapon() || smart_cast<CMissile*>(o))
		return PC_WEAPON;
	if (g->cast_inventory_item())
		return PC_ITEM;
	if (g->cast_physics_shell_holder())
		return PC_PHYSICS;
	return PC_OTHER;
}

// The bytes of the fact being built.
struct SFact
{
	u8* p;
	u32 cap, used, count;
	void* Item(u16 kind, u32 key, u32 bytes)
	{
		const u32 padded = WfPadded(bytes);
		if (used + padded > cap)
			return 0;
		u8* const at = p + used;
		memset(at, 0, padded);
		SWfItem* const it = (SWfItem*)at;
		it->kind = kind;
		it->bytes = (u16)padded;
		it->key = key;
		used += padded;
		++count;
		return at;
	}
};

// An object drawn through its parent (D.5 b).
struct SHeld
{
	CObject* object;
	u8 attach;
	u8 bones[3];
	Fmatrix offset;
};

// Number n of what the owner 'pe' shows: his attached items (the engine draws them also when he is dead,
// Actor.cpp:1324), then the weapon or missile in his hands. A man who was killed holds his for half a second and is drawn
// with it as it falls with his hand (ai_stalker_feel.cpp, renderable_Render); only who was dead when he came online has
// none (use_simplified_visual). Asked from the owner's side: the hundreds of
// items in the backpacks of a full level cost nothing. False: no more; held.object 0: nothing under this number.
bool Held(const SEntry& pe, u32 n, SHeld& held)
{
	CInventoryOwner* const owner = pe.owner;
	held.object = 0;
	const xr_vector<CAttachableItem*>& list = owner->attached_objects();
	if (n < list.size()) {
		const CAttachableItem* const a = list[n];
		held.object = &a->item().object();
		held.attach = WFA_BONE;
		held.bones[0] = (u8)a->bone_id();
		held.bones[1] = held.bones[2] = 0;
		held.offset = a->offset();
		return true;
	}
	CEntityAlive* const alive = pe.alive;
	if (n > list.size() || !alive || owner->use_simplified_visual())
		return false;
	CInventoryItem* const item = owner->inventory().ActiveItem();
	if (!item || owner->attached(item))
		return true;
	// Anything else in the hand (an artefact) is not recorded in version 1 (D.5).
	CWeapon* const w = item->cast_weapon();
	CMissile* const m = item->cast_missile();
	if (!w && !m)
		return true;
	// The formula of Weapon.cpp and Missile.cpp (UpdateXForm), with the left-hand bone as the game chooses it now.
	// CEntityAlive's own g_WeaponBones leaves them as they are.
	// The call of a stalker sets the strapped flag of his weapon (object_handler.cpp, weapon_bones). In the game it comes
	// only when the weapon is drawn or fires, and stalker_danger_grenade_actions.cpp reads the flag as it stands: bones and
	// offset follow the flag the call left, as the game would draw it, and then the old flag stands again.
	int left = 0, right = 0, right2 = 0;
	const bool was_strapped = w && w->strapped_mode();
	alive->g_WeaponBones(left, right, right2);
	if (m || (w && (w->HandDependence() == hd1Hand || w->GetState() == CWeapon::eReload || !alive->g_Alive())))
		left = right2;
	held.object = &item->object();
	held.attach = WFA_HANDS;
	held.bones[0] = (u8)right;
	held.bones[1] = (u8)left;
	held.bones[2] = (u8)right2;
	if (w) {
		held.offset = w->strapped_mode() ? w->*Rob(RStrapOffset()) : w->*Rob(RWeaponOffset());
		w->strapped_mode(was_strapped);
	} else
		held.offset = item->offset();
	return true;
}

#ifdef SRMD_CAP_SELFCHECK
// The self-check of the walk (L.4 point 2): the strapped flag is the one member that a virtual called by it writes.
u32 s_check_ticks = 0, s_check_weapons = 0;

u32 StrappedSum(u32& weapons)
{
	u32 sum = 2166136261u;
	weapons = 0;
	CObjectList& objects = Level().Objects;
	for (u32 i = 0, n = objects.o_count(); i < n; ++i)
		if (CWeapon* w = smart_cast<CWeapon*>(objects.o_get_by_iterator(i))) {
			sum = (sum ^ (u32(w->ID()) << 1 | (w->strapped_mode() ? 1u : 0u))) * 16777619u;
			++weapons;
		}
	return sum;
}
#endif

// The turns of the bone callbacks: each callback is called on a copy of the bone that holds the identity, so the
// result is the turn itself; a second call with a general rotation tells from which side it is applied (S1b). The side
// belongs to the code of the callback, so it is asked once per bone and again at every refresh of the entry: the calls
// cost a fifth of the walk in the Bar.
u32 Spins(CKinematics* K, SEntry& e, SWfSpin* out)
{
	u32 n = 0;
	const u16 count = K->LL_BoneCount();
	for (u16 b = 0; b < count && b < 64 && n < kWfMaxSpins; ++b) {
		const CBoneInstance& I = K->LL_GetBoneInstance(b);
		if (!I.Callback || I.Callback_overwrite || I.Callback_type != bctCustom)
			continue;
		CBoneInstance t = I;
		t.mTransform.identity();
		t.Callback(&t);
		const u64 bit = u64(1) << b;
		if (!(e.side_known & bit)) {
			CBoneInstance u = I;
			u.mTransform.setXYZ(0.5f, 0.9f, 1.3f);
			const Fmatrix X = u.mTransform;
			u.Callback(&u);
			Fmatrix a, c;
			a.mul_43(X, t.mTransform);
			c.mul_43(t.mTransform, X);
			const float da = a.i.distance_to(u.mTransform.i) + a.j.distance_to(u.mTransform.j);
			const float dc = c.i.distance_to(u.mTransform.i) + c.j.distance_to(u.mTransform.j);
			// A turn this small is the same from both sides; the answer would be noise.
			const bool clear = t.mTransform.i.distance_to(Fvector().set(1.f, 0.f, 0.f)) + t.mTransform.j.distance_to(Fvector().set(0.f, 1.f, 0.f)) > 0.02f;
			if (clear)
				e.side_known |= bit;
			e.side_right = da < dc ? e.side_right | bit : e.side_right & ~bit;		// X x turn: applied from the right (mulB_43)
		}
		SWfSpin& s = out[n++];
		s.bone = (u8)b;
		s.side = e.side_right & bit ? 1 : 0;
		s.m[0] = t.mTransform.i.x; s.m[1] = t.mTransform.i.y; s.m[2] = t.mTransform.i.z;
		s.m[3] = t.mTransform.j.x; s.m[4] = t.mTransform.j.y; s.m[5] = t.mTransform.j.z;
		s.m[6] = t.mTransform.k.x; s.m[7] = t.mTransform.k.y; s.m[8] = t.mTransform.k.z;
	}
	return n;
}

// Whether an element of the shell is awake. A shell outside of the world's list of active objects is not stepped, so none of
// its elements moves: most shells of a level rest, and their elements are not looked at.
bool Awake(CPhysicsShell* shell)
{
	if (!shell->isEnabled())
		return false;
	const u16 elements = shell->get_ElementsNumber();
	for (u16 e = 0; e < elements; ++e)
		if (shell->get_ElementByStoreOrder(e)->isEnabled())
			return true;
	return false;
}

// The bones a physics shell drives: inverse(shell) x element, for bones with Callback_overwrite (PHElement.cpp).
u32 Bones(CKinematics* K, CPhysicsShell* shell, SWfBone* out)
{
	const u16 elements = shell->get_ElementsNumber();
	Fmatrix inv;
	inv.invert(shell->mXFORM);
	u32 n = 0;
	for (u16 e = 0; e < elements && n < kWfMaxBones; ++e) {
		CPhysicsElement* E = shell->get_ElementByStoreOrder(e);
		if (!E || E->m_SelfID >= K->LL_BoneCount() || E->m_SelfID >= 64 || !K->LL_GetBoneInstance(E->m_SelfID).Callback_overwrite)
			continue;
		Fmatrix m;
		m.mul_43(inv, E->mXFORM);
		SWfBone& b = out[n++];
		b.bone = (u8)E->m_SelfID;
		Rows12(m, b.m);
	}
	return n;
}

// The items of one object. False: the fact has no room left.
bool Object(SFact& f, SEntry& e, const SHeld& held, u32 parent_key, bool refresh)
{
	CObject* const o = held.object;
	const u8 cls = e.class_tag, attach = held.attach;
	const bool spins = e.class_spins;
	const u8* const bones = held.bones;
	if (f.cap - f.used < kWorstObject)
		return false;
	const u32 key = e.key;
	u8 flags = 0;
	if (o->renderable_ShadowGenerate())
		flags |= PUF_CASTS_SHADOW;
	if (o->renderable_ShadowReceive())
		flags |= PUF_RECEIVES_SHADOW;
	if (o == Level().CurrentEntity() && cls == PC_ACTOR)
		flags |= PUF_ACTOR;
	float off[12];
	if (attach != WFA_NONE)
		Rows12(held.offset, off);
	else
		memset(off, 0, sizeof(off));		// nobody reads it (SWfSpawn)
	const void* visual = o->cNameVisual()._get();
	const void* section = o->cNameSect()._get();
	const bool spawn = !e.sent || refresh || e.cls != cls || e.flags != flags || e.visual != visual || e.section != section ||
		e.parent_key != parent_key || e.attach != attach || memcmp(e.bones, bones, 3) ||
		(attach != WFA_NONE && memcmp(e.offset, off, sizeof(off)));
	const bool full = spawn && (!e.sent || refresh);
	bool wrote = false;

	// Crows only every sixth tick (D.4), unless something about them is new.
	if (cls == PC_CROW && !spawn && s_tick % kCrowEvery) {
		f.Item(WFI_LIVE, key, sizeof(SWfItem));
		return true;
	}
	if (spawn) {
		const char* vn = o->cNameVisual().c_str();
		const char* sn = o->cNameSect().c_str();
		const u32 vl = vn ? xr_strlen(vn) : 0, sl = sn ? xr_strlen(sn) : 0;
		const u32 vc = vl < kWfNameMax ? vl : kWfNameMax, sc = sl < kWfNameMax ? sl : kWfNameMax;
		SWfSpawn* s = (SWfSpawn*)f.Item(WFI_SPAWN, key, sizeof(SWfSpawn) + vc + sc);
		s->cls = cls;
		s->flags = flags;
		s->attach = attach;
		s->visual_len = CopyName(vn, (char*)(s + 1), vc);
		memcpy(s->bones, bones, 3);
		s->section_len = CopyName(sn, (char*)(s + 1) + s->visual_len, sc);
		s->parent_key = parent_key;
		s->object = (u32)(size_t)o;
		memcpy(s->offset, off, sizeof(off));
		e.sent = true;
		e.cls = cls;
		e.flags = flags;
		e.visual = visual;
		e.section = section;
		e.parent_key = parent_key;
		e.attach = attach;
		memcpy(e.bones, bones, 3);
		memcpy(e.offset, off, sizeof(off));
		wrote = true;
	}
	if (!parent_key) {
		float m[12];
		Rows12(o->XFORM(), m);
		if (full || !e.have_xform || memcmp(m, e.xform, sizeof(m))) {
			SWfMove* v = (SWfMove*)f.Item(WFI_MOVE, key, sizeof(SWfMove));
			memcpy(v->m, m, sizeof(m));
			memcpy(e.xform, m, sizeof(m));
			e.have_xform = true;
			wrote = true;
		}
	}
	CKinematics* K = PKinematics(o->Visual());
	if (K) {
		CKinematicsAnimated* A = PKinematicsAnimated(o->Visual());
		CPhysicsShell* shell = e.holder ? e.holder->PPhysicsShell() : 0;
		const bool physics = shell && shell->isActive() && shell->get_ElementsNumber() > 1;
		const u8 skel_flags = (u8)((A ? WSF_ANIMATED : 0) | (physics ? WSF_PHYSICS : 0));
		const u64 mask = K->LL_GetBonesVisible();
		const u16 root = K->LL_GetBoneRoot();
		if (full || !e.have_skel || mask != e.mask || root != e.root || skel_flags != e.skel_flags) {
			SWfSkel* v = (SWfSkel*)f.Item(WFI_SKEL, key, sizeof(SWfSkel));
			v->mask = mask;
			v->root = root;
			v->flags = skel_flags;
			e.mask = mask;
			e.root = root;
			e.skel_flags = skel_flags;
			e.have_skel = true;
			wrote = true;
		}
		if (A) {
			const u32 update = A->*Rob(RUpdateTime());
			// The actor's model on R2 is not updated while he holds nothing in first person (D.5): then the encoder
			// runs its clock, and needs the engine's list and the turns of the look at every tick (E.6a).
			const bool stale_actor = (flags & PUF_ACTOR) && (int)(Device.dwTimeGlobal - update) > (int)kRecorderClockMs;
			if (full || !e.have_update || update != e.update_time || stale_actor) {
				SWfBlend blends[kWfMaxBlends];
				const u32 n = CopyBlends(A, blends);
				SWfBlends* v = (SWfBlends*)f.Item(WFI_BLENDS, key, sizeof(SWfBlends) + n * sizeof(SWfBlend));
				v->update_time = update;
				v->count = n;
				memcpy(v + 1, blends, n * sizeof(SWfBlend));
				e.update_time = update;
				e.have_update = true;
				if (spins) {
					SWfSpin list[kWfMaxSpins];
					if (full)
						e.side_known = 0;
					const u32 ns = Spins(K, e, list);
					SWfSpins* sv = (SWfSpins*)f.Item(WFI_SPINS, key, sizeof(SWfSpins) + ns * sizeof(SWfSpin));
					sv->count = ns;
					memcpy(sv + 1, list, ns * sizeof(SWfSpin));
				}
				wrote = true;
			}
		}
		if (physics) {
			const bool awake = Awake(shell);
			// While a shell is awake, and one last sample when it falls asleep (D.5). A resting shell costs no matrix.
			if (awake || e.awake || full) {
				SWfBone list[kWfMaxBones];
				const u32 nb = Bones(K, shell, list);
				SWfBones* v = (SWfBones*)f.Item(WFI_BONES, key, sizeof(SWfBones) + nb * sizeof(SWfBone));
				v->count = nb;
				memcpy(v + 1, list, nb * sizeof(SWfBone));
				wrote = true;
			}
			e.awake = awake;
		} else
			e.awake = false;
	}
	if (!wrote)
		f.Item(WFI_LIVE, key, sizeof(SWfItem));
	return true;
}

// One object of the walk, with its entry. False: the fact is full.
bool Visit(SFact& f, const SHeld& held, u32 parent_key, bool refresh)
{
	CObject* const o = held.object;
	int at = Find(o, o->ID());
	if (at < 0) {
		if (s_count >= kEntries || !Ensure(s_count))
			return true;
		at = (int)s_count++;
		SEntry& e = At(at);
		memset(&e, 0, sizeof(e));
		e.object = o;
		e.object_id = o->ID();
		e.key = s_next_key++;
		if (!s_next_key)
			s_next_key = 1;
		e.class_tag = ClassOf(o, e.class_spins);
		e.owner = smart_cast<CInventoryOwner*>(o);
		e.alive = smart_cast<CEntityAlive*>(o);
		e.holder = smart_cast<CPhysicsShellHolder*>(o);
		HashAdd(at);
	}
	SEntry& e = At(at);
	if (!Object(f, e, held, parent_key, refresh))
		return false;
	e.tick = s_tick;
	++s_visited;
	return true;
}

}	// namespace cap_world

u32 CSrmGameCapture::TableBytes()
{
	using namespace cap_world;
#ifdef SRMD_CAP_SELFCHECK
	if (s_check_ticks)
		Msg("[srm_selfcheck] strapped flag of %u weapons unchanged over %u world ticks", s_check_weapons, s_check_ticks);
#endif
	u32 bytes = s_hash ? kHash * sizeof(u16) : 0;
	for (u32 i = 0; i < kEntries / kPiece; ++i)
		if (s_piece[i])
			bytes += kPiece * sizeof(SEntry);
	return bytes + LightBytes() + FxBytes();
}

void CSrmGameCapture::SampleWorld(ISrmSampleOut& out, u32 flags)
{
	using namespace cap_world;
	g_world_tick_for_hud = true;
	if (!g_pGameLevel || !Allocate())
		return;
#ifdef SRMD_CAP_SELFCHECK
	u32 weapons = 0;
	const u32 strapped = StrappedSum(weapons);
#endif
	const bool first = (flags & 1) != 0;
	if (first)
		Clear();				// a new epoch or take: every object comes again under a new key
	// The effect table: LIVE of every effect after the start of a take or an epoch emptied the encoder, and what is
	// due at a tick (review w1-laned-r1 B1, B2).
	FxWorldTick(first);
	++s_tick;
	u8* const buffer = (u8*)out.Reserve(WF_TICK, kSampleBytes);
	if (!buffer)
		return;
	SFact f = { buffer, kSampleBytes, sizeof(SWfTickHead), 0 };
	bool partial = false;
	const u32 refresh_from = s_refresh;
	u32 index = 0;					// counts the puppets of the walk, for the refresh
	s_visited = 0;

	CObjectList& objects = Level().Objects;
	const u32 count = objects.o_count();
	SHeld held;
	// Parents before children: the encoder needs the parent's puppet first.
	for (u32 i = 0; i < count && !partial; ++i) {
		CObject* o = objects.o_get_by_iterator(i);
		if (!o || o->H_Parent() || o->getDestroy() || !o->Visual() || !o->cNameVisual().size() ||
			(!(o->spatial.type & STYPE_RENDERABLE) && o != Level().CurrentEntity()))
			continue;
		held.object = o;
		held.attach = WFA_NONE;
		held.bones[0] = held.bones[1] = held.bones[2] = 0;
		partial = !Visit(f, held, 0, index++ - refresh_from < (u32)kRefresh);
	}
	// What the owners among them show. The entries made here are no owners' and come behind.
	for (u32 i = 0, owners = s_count; i < owners && !partial; ++i) {
		const SEntry& pe = At(i);
		if (!pe.owner || pe.tick != s_tick)
			continue;
		for (u32 n = 0; !partial && Held(pe, n, held); ++n) {
			CObject* const o = held.object;
			if (!o || o->H_Parent() != pe.object || o->getDestroy() || !o->Visual() || !o->cNameVisual().size())
				continue;
			partial = !Visit(f, held, pe.key, index++ - refresh_from < (u32)kRefresh);
		}
	}
#ifdef SRMD_CAP_SELFCHECK
	R_ASSERT2(StrappedSum(weapons) == strapped, "the world capture changed the strapped flag of a weapon");
	++s_check_ticks;
	s_check_weapons = weapons;
#endif
	s_refresh = index ? (refresh_from + kRefresh) % (index > kRefresh ? index : kRefresh) : 0;

	SWfTickHead h;
	h.time_global = Device.dwTimeGlobal;
	h.flags = (first ? WTF_FIRST : 0) | (partial ? WTF_PARTIAL : 0);
	h.count = f.count;
	h.bytes = f.used - (u32)sizeof(SWfTickHead);
	memcpy(buffer, &h, sizeof(h));
	out.Commit(f.used);
	// An object that was not visited in a partial tick keeps its entry: it was not seen as gone.
	if (!partial) {
		if (s_visited != s_count)
			Compact();
	} else
		for (u32 i = 0; i < s_count; ++i)
			At(i).tick = s_tick;

	SampleLights(out);
	SampleWeather(out, Device.dwTimeGlobal, first);
}

namespace cap_world {		// helpers of this file (C.1: one unit, a namespace per file)
CSrmGameCapture s_capture;		// no state of its own: constructed before DllMain runs
}

ISrmGameCapture* SRMDemoGameCapture()
{
	return &cap_world::s_capture;
}

}	// namespace srmd
