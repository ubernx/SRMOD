#include "stdafx.h"
#include "../Actor.h"
#include "../Level.h"
#include "../PHWorld.h"
#include "../PHObject.h"
#include "../PHShell.h"
#include "../PHElement.h"
#include "../PHJoint.h"
#include "../PHInterpolation.h"
#include "../PhysicsShellHolder.h"
#include "../CharacterPhysicsSupport.h"
#include "../ExtendedGeom.h"
#include "../Geometry.h"
#include "../../SkeletonCustom.h"
#include "../../xr_collide_form.h"
#include "TasEdStateIO.h"
#include "TasEdPhysics.h"
#include "TasEdWorld.h"
#include "../TasFrozenWindows.h"

// The chunk physics_objects of the actor savestate (design 2026-11-27-tas-physics-prediction, 5; the orchestrator's
// ruling R12): the frozen world's simulated set and the glue's state around it, so that a re-run from a checkpoint
// reproduces the first run. It holds:
// - the glue's counters: the frozen tick (the ghosts' ticks are counted in it) and the last ghost serial (R13: serials
//   count from 1 per freeze, a re-run reuses them);
// - the joined shells: their ids first (each must name a live object with a shell), then per shell its flags, its
//   destroy time and join tick, a reference to its baseline (the shell state at the join, savestate bytes of the visitor
//   below, and its transforms) in the session's baseline pool, and its shell state, or a reference to the baseline when
//   the state's bytes are the baseline's (fix wave B, ruling R18: a checkpoint copies no baseline);
// - the ghosts: per ghost its throw data, ticks and position (with a grenade's clock, fuse window, explosion and removal
//   countdown, design 2026-12-08-tas-grenade-prediction, N14), and once active its model's bones and its shell state;
// - the virtual fakes of the grenade prediction and the pending adoption of a freeze's real fakes (N5, N14);
// - the door table's block flags (the motors are in the joints of the shells);
// - the projectiles that left the set for good, and the collide sort's first-seen order (design 4.2);
// - the order of the simulated objects in CPHWorld::m_objects (the actor's character included): the step's collide
//   loop walks it, and the collide order decides the contact order.
//
// A shell's state (PhysShell, also the bytes of a baseline): whether its physics object is active, in the recently
// disabled list (with m_check_count) and dirty, then CPHShell's members, per element the ODE body (SStateAccess::Body),
// the disabling state, the element's own members with its interpolation and CPHGeometryOwner's with each geom's collider
// state (SStateAccess::GeomUserData), and per joint CPHJoint's axes (the motor's force and velocity among them) and the
// ODE joint's own parameters per subtype with its warm-start lambda. Activity and list membership are written only through
// the engine's own calls (EnableObject, DisableObject, put_in_recently_deactivated, remove_from_recently_deactivated):
// CPHObject::m_flags and CPHShell::m_active_count (the object's processing counter) are never copied.
//
// A restore (StateRestore): the ghosts are torn down without a touch step before any state is written
// (TasEdPhysTeardownGhosts); the chunk then puts every shell joined after the checkpoint back to its baseline and out of
// the set, writes the joined shells' states (activity first), creates the captured ghosts and writes theirs; after the
// whole visit (the actor's character has its activity by then) StateFinishPhysObjects puts the simulated objects back in
// their captured order (raw RemoveObject/AddObject: the lists are intrusive), moves their spatial entries, sets their
// dirty flags and copies their transforms into their objects (design 4.6).
//
// What differs per boot is not hashed: the pointers of the first-seen order (Ptr) and a baseline's content hash
// (Unhashed: the hash of a nested copy of state the hash covers where it was taken, which carries the ODE vectors' fourth
// components, padding each copy of ODE leaves as it happens to be). A state stored as a reference hashes the normalized
// hash its fields would give (computed at the capture), so the hash and the normalized compare need no pool. Nothing of the chunk is a frame stamp; the one stamp, a live
// projectile's destroy time, is a stamp of the logical clock.

namespace tased {

void StateCaptureShell	(CPHShell& shell, xr_vector<u8>& out);
void StateCaptureShellFlags(CPHShell& shell, xr_vector<u8>& out, xr_vector<u32>& flag_offsets);
bool StateRestoreShell	(CPHShell& shell, const xr_vector<u8>& in);
bool StateCheckShell	(CPHShell& shell, const xr_vector<u8>& in);
void StateFinishPhysObjects();
void StatePhysPoolClear	();

namespace {
	// The live structure of a field may be missing: in check, compare, hash and describe the blob alone is read (a ghost
	// that no longer flies, a blob of an earlier run), and a restore of a ghost whose shell could not be made writes
	// nothing. The blob's value goes into a local and back into the live field only in a restore.
	template <class T> void pod(CStateIO& io, LPCSTR name, T* live)
	{
		T				value;
		if (live)
			CopyMemory	(&value, live, sizeof(T));
		else
			ZeroMemory	(&value, sizeof(T));
		io.Pod			(name, value);
		if (io.Restoring() && live)
			CopyMemory	(live, &value, sizeof(T));
	}

	// An ODE vector (dVector3): three components hashed, the fourth (padding) compared within one load (CStateIO::Vec3).
	void vec3(CStateIO& io, LPCSTR name, dReal* live)
	{
		dReal			value[4] = { 0.f, 0.f, 0.f, 0.f };
		if (live)
			CopyMemory	(value, live, sizeof(value));
		io.Vec3			(name, value);
		if (io.Restoring() && live)
			CopyMemory	(live, value, sizeof(value));
	}

	// A count of a live structure: checked against it when there is one, else only bounded by the blob.
	void count(CStateIO& io, LPCSTR name, u32& n, bool has_live, u32 live)
	{
		if (has_live)
			io.CountLive(name, n, live);
		else
			io.CountMax	(name, n, 4096);
	}

	// The leaves of a missing structure: SStateAccess::Body and GeomUserData read their live object only in capture and
	// write it only in a restore, so in the other modes a blank one stands for it.
	dxBody				s_blank_body;
	dxGeomUserData		s_blank_user_data;
	CPHIsland			s_blank_island;

	// What a restore leaves for StateFinishPhysObjects: the simulated objects' captured order, the dirty flags (set after
	// the spatial moves, which set them), the shells it moved and the objects it took out of the set.
	struct SOrder { u32 kind; u32 key; };	// kind: 0 the actor's character, 1 a joined shell (key: its id), 2 a ghost (key: its serial)
	enum { eOrderActor = 0, eOrderJoined = 1, eOrderGhost = 2 };
	xr_vector<SOrder>							s_order;
	xr_vector<std::pair<CPHObject*, bool> >		s_dirty;
	xr_vector<u16>								s_left;
	bool										s_finish = false;

	// The session's baseline pool (fix wave B, ruling R18): every baseline a checkpoint referenced, once, until the next
	// boot (StatePhysPoolClear from StateNewLoad: a blob of another load is refused anyway). Keyed by the object's id, its
	// join tick, the sizes and a content hash of the bytes and transforms (two joins of one object at one tick in two
	// freezes of one load differ in content).
	// A joined dead ragdoll's baseline also holds its ramp record and its pick box at the join (design
	// 2026-12-01-tas-corpse-ragdoll-prediction, 5), referenced and never copied into a checkpoint. The ramp record is
	// covered by content and by ramp_hash (its normalized view: the stamps left out, the skin friction only once it was
	// written). The pick box is in neither: its value at the join is a history of render-time ray picks (review round 1),
	// which a re-run's contact join need not repeat, and the bone refresh replaces it anyway.
	struct SPoolEntry { u16 id; u32 tick; u32 content; u32 xforms_hash; u32 state_hash; xr_vector<u8> bytes; xr_vector<Fmatrix> xforms;
						bool ragdoll; STasEdRagdollRamp ramp; STasEdPickBox pick; u32 ramp_hash; };
	xr_vector<SPoolEntry*>		s_pool;

	u32 fnv(const void* p, u32 size, u32 h = 2166136261u)
	{
		const u8* b		= (const u8*)p;
		for (u32 i = 0; i < size; ++i)
		{
			h			^= b[i];
			h			*= 16777619u;
		}
		return h;
	}

	SPoolEntry* pool_find(u16 id, u32 tick, u32 bytes, u32 xforms, u32 content)
	{
		for (u32 i = 0; i < (u32)s_pool.size(); ++i)
		{
			SPoolEntry* p	= s_pool[i];
			if (p->id == id && p->tick == tick && p->content == content && p->bytes.size() == bytes && p->xforms.size() == xforms)
				return p;
		}
		return 0;
	}

	const u32 c_state_tick	= u32(-1);		// the tick field of a pooled resting state (not a baseline)

	// The normalized hash of a baseline's ramp record (2166136261 for an entry that is not a ragdoll).
	u32 ramp_hash(bool ragdoll, const STasEdRagdollRamp& ramp)
	{
		u32 h					= 2166136261u;
		if (!ragdoll)
			return h;
		const u32 pred_set		= ramp.pred_time != 0.f ? 1 : 0;
		const float friction	= pred_set ? ramp.skin_friction : 0.f;
		h						= fnv(&ramp.skel_remain, sizeof(ramp.skel_remain), h);
		h						= fnv(&ramp.skin_remain, sizeof(ramp.skin_remain), h);
		h						= fnv(&ramp.skin_remain_wound, sizeof(ramp.skin_remain_wound), h);
		h						= fnv(&pred_set, sizeof(pred_set), h);
		return fnv				(&friction, sizeof(friction), h);
	}

	SPoolEntry* make_entry(u16 id, u32 tick, u32 content, u32 xforms_hash, const xr_vector<u8>& bytes, const xr_vector<Fmatrix>& xforms)
	{
		SPoolEntry* p			= xr_new<SPoolEntry>();
		p->id					= id;
		p->ragdoll				= false;
		ZeroMemory				(&p->ramp, sizeof(p->ramp));
		ZeroMemory				(&p->pick, sizeof(p->pick));
		p->ramp_hash			= 2166136261u;
		p->tick					= tick;
		p->content				= content;
		p->xforms_hash			= xforms_hash;
		p->bytes				= bytes;
		p->xforms				= xforms;
		// The normalized hash of the bytes as a shell state (what the fields of PhysShell would hash).
		p->state_hash			= 0;
		if (!p->bytes.empty())
		{
			CStateIO h			(eModeHash, 0, &p->bytes.front(), (u32)p->bytes.size(), 0, 0);
			h.BeginChunk		("baseline", false);
			SStateAccess::PhysShell(h, 0);
			p->state_hash		= h.Hash();
		}
		s_pool.push_back		(p);
		return p;
	}

	// The pool's entry of a resting shell's state.
	SPoolEntry* pool_put_state(u16 id, const xr_vector<u8>& state)
	{
		const u32 content		= fnv(&state.front(), (u32)state.size());
		if (SPoolEntry* found = pool_find(id, c_state_tick, (u32)state.size(), 0, content))
			return found;
		return make_entry		(id, c_state_tick, content, 0, state, xr_vector<Fmatrix>());
	}

	// The pool's entry of a joined shell's baseline, made at its first capture.
	SPoolEntry* pool_put(const STasEdJoined& j)
	{
		const u32 xforms_hash	= j.base_xforms.empty() ? 2166136261u : fnv(&j.base_xforms.front(), (u32)(j.base_xforms.size() * sizeof(Fmatrix)));
		u32 content				= j.baseline.empty() ? 2166136261u : fnv(&j.baseline.front(), (u32)j.baseline.size());
		content					= fnv(&xforms_hash, sizeof(xforms_hash), content);
		if (j.ragdoll)
			content				= fnv(&j.base_ramp, sizeof(j.base_ramp), content);
		if (SPoolEntry* found = pool_find(j.id, j.join_tick, (u32)j.baseline.size(), (u32)j.base_xforms.size(), content))
			return found;
		SPoolEntry* p			= make_entry(j.id, j.join_tick, content, xforms_hash, j.baseline, j.base_xforms);
		p->ragdoll				= j.ragdoll;
		p->ramp					= j.base_ramp;
		p->pick					= j.base_pick;
		p->ramp_hash			= ramp_hash(j.ragdoll, j.base_ramp);
		return p;
	}

	CGameObject* object_by_id(u16 id)
	{
		return g_pGameLevel ? smart_cast<CGameObject*>(Level().Objects.net_Find(id)) : 0;
	}

	CPHShell* shell_of(u16 id)
	{
		CPhysicsShellHolder* holder	= smart_cast<CPhysicsShellHolder*>(object_by_id(id));
		return holder ? dynamic_cast<CPHShell*>(holder->PPhysicsShell()) : 0;
	}

	// A text of a fixed array up to its end, the bytes after it zero (they are not the text's).
	template <size_t N> void bounded_text(char (&out)[N], const char* text)
	{
		char			copy[N];
		ZeroMemory		(copy, N);
		for (size_t i = 0; text && i + 1 < N && text[i]; ++i)
			copy[i]		= text[i];
		CopyMemory		(out, copy, N);
	}

	// The geom of a CODEGeom that carries the collider state (as CODEGeom::clear_cashed_tries finds it).
	dxGeomUserData* geom_user_data(CODEGeom* geom)
	{
		if (!geom || !geom->geometry_transform())
			return 0;
		dGeomID g		= geom->geom();
		return dGeomGetUserData(g ? g : geom->geometry_transform());
	}
}

// --- CPHShell (PHShell.h), with its CPHObject (PHObject.h) and CPhysicsShell (PhysicsShell.h) parts ----------------
static_assert(sizeof(CPHShell) == 320, "CPHShell changed: update its tas state function");
void SStateAccess::PhysShell(CStateIO& io, CPHShell* s)
{
	CPHObject* o		= s;
	// The physics object's activity, its membership of the recently disabled list with m_check_count, and the dirty flag
	// the collide loop tests. Written through the engine's calls only (design 4.6, ruling R12), the dirty flag after the
	// spatial moves.
	u32 active			= o && o->is_active() ? 1 : 0;
	io.CountMax			("active", active, 1);
	u32 recently		= o && o->m_flags.test(CPHObject::st_recently_deactivated) ? 1 : 0;
	io.CountMax			("recently_deactivated", recently, 1);
	u32 freezed			= o && o->m_flags.test(CPHObject::st_freezed) ? 1 : 0;
	io.CountMax			("freezed", freezed, 0);	// a capture is never inside CPHWorld::Freeze (no step runs then)
	u8 check_count		= o ? o->m_check_count : 0;
	io.Pod				("m_check_count", check_count);
	u32 dirty			= o && o->m_flags.test(CPHObject::st_dirty) ? 1 : 0;
	io.CountMax			("dirty", dirty, 1);
	if (io.Restoring() && s)
	{
		if (active && !o->is_active())
			s->EnableObject	(0);				// CPHObject::activate (out of the recently disabled list), the splitter
		else if (!active && o->is_active())
			s->DisableObject();				// as the step's PhDataUpdate puts a resting shell to sleep
		const bool in_list	= !!o->m_flags.test(CPHObject::st_recently_deactivated);
		if (!active && recently && !in_list)
			o->put_in_recently_deactivated		();
		else if (!recently && in_list)
			o->remove_from_recently_deactivated	();
		o->m_check_count	= check_count;
		s_dirty.push_back	(std::make_pair(o, dirty != 0));
	}
	io.Skip				("ISpatial base");			// the spatial entry: moved after the restore (StateFinishPhysObjects)
	io.Skip				("next, tome");				// the intrusive list links of CPHWorld's lists: the order is restored apart
	io.Skip				("m_flags");				// activity, list membership (above, by the engine's calls), freeze, net interpolation (never set), ray motions (set with the traced geoms)
	Island				(io, o ? o->m_island : s_blank_island);	// its flags (SStateAccess::Island)
	pod					(io, "m_collide_bits", o ? &o->m_collide_bits : 0);
	pod					(io, "m_collide_class_bits", o ? &o->m_collide_class_bits : 0);
	pod					(io, "AABB", o ? &o->AABB : 0);

	pod					(io, "mXFORM", s ? &s->mXFORM : 0);
	io.Skip				("m_pKinematics");			// the visual: wiring
	io.Skip				("m_active_count");			// the object's processing counter: changed only by the engine's calls (design 4.6)
	// The shell's activation must agree; whether it is still activating (the bone callback ends it) and the character
	// collision flag are written.
	u32 shell_active	= s && s->m_flags.test(CPHShell::flActive) ? 1 : 0;
	count				(io, "m_flags.flActive", shell_active, s != 0, s && s->m_flags.test(CPHShell::flActive) ? 1 : 0);
	u8 flags			= s ? s->m_flags.flags : 0;
	io.Pod				("m_flags", flags);
	if (io.Restoring() && s)
		s->m_flags.flags	= u8((flags & ~CPHShell::flActive) | (s->m_flags.flags & CPHShell::flActive));
	u32 elements		= s ? (u32)s->elements.size() : 0;
	count				(io, "elements", elements, s != 0, s ? (u32)s->elements.size() : 0);
	for (u32 i = 0; i < elements; ++i)
		PhysElement		(io, s && i < s->elements.size() ? s->elements[i] : 0);
	u32 joints			= s ? (u32)s->joints.size() : 0;
	count				(io, "joints", joints, s != 0, s ? (u32)s->joints.size() : 0);
	for (u32 i = 0; i < joints; ++i)
	{
		CPHJoint* j		= s && i < s->joints.size() ? s->joints[i] : 0;
		u32 present		= j ? 1 : 0;
		count			(io, "joints.present", present, s != 0, j ? 1 : 0);
		if (present)
			PhysJoint	(io, j);
	}
	io.Skip				("m_spliter_holder");		// empty for a joinable shell (design 4.1); its breaking is an update object frozen ticks skip
	io.Skip				("m_traced_geoms");			// the traced geoms: wiring, set by SetAllGeomTraced when a ghost is made
	io.Skip				("m_space");				// the shell's ODE space: wiring
	pod					(io, "m_object_in_root", s ? &s->m_object_in_root : 0);
}

// --- CPHElement (PHElement.h), with its CPHDisablingFull (PHDisabling.h) and CPhysicsElement parts -------------------
static_assert(sizeof(CPHElement) == 456, "CPHElement changed: update its tas state function");
void SStateAccess::PhysElement(CStateIO& io, CPHElement* e)
{
	pod					(io, "mXFORM", e ? &e->mXFORM : 0);
	pod					(io, "m_SelfID", e ? &e->m_SelfID : 0);
	io.Skip				("CPHSynchronize base");	// interface only
	u32 element_active	= e && e->m_flags.test(CPHElement::flActive) ? 1 : 0;
	count				(io, "m_flags.flActive", element_active, e != 0, e && e->m_flags.test(CPHElement::flActive) ? 1 : 0);
	u8 flags			= e ? e->m_flags.flags : 0;
	io.Pod				("m_flags", flags);			// activating, update, enabled before a freeze, enabled on the step, fixed
	if (io.Restoring() && e)
		e->m_flags.flags	= u8((flags & ~CPHElement::flActive) | (e->m_flags.flags & CPHElement::flActive));
	// The auto-disable state: the shared base once, then the translational and the rotational part.
	CBaseDisableData* base	= e;
	pod					(io, "m_count", base ? &base->m_count : 0);
	pod					(io, "m_frames", base ? &base->m_frames : 0);
	pod					(io, "m_stateL1", base ? &base->m_stateL1 : 0);
	pod					(io, "m_stateL2", base ? &base->m_stateL2 : 0);
	io.Mark				();							// StateCaptureShellFlags: where this element's m_disabled lands
	pod					(io, "m_disabled", base ? &base->m_disabled : 0);
	CPHDisablingBase* translational	= e ? static_cast<CPHDisablingBase*>(static_cast<CPHDisablingTranslational*>(e)) : 0;
	CPHDisablingBase* rotational	= e ? static_cast<CPHDisablingBase*>(static_cast<CPHDisablingRotational*>(e)) : 0;
	pod					(io, "translational.m_mean_velocity", translational ? &translational->m_mean_velocity : 0);
	pod					(io, "translational.m_mean_acceleration", translational ? &translational->m_mean_acceleration : 0);
	pod					(io, "translational.m_params", translational ? &translational->m_params : 0);
	pod					(io, "rotational.m_mean_velocity", rotational ? &rotational->m_mean_velocity : 0);
	pod					(io, "rotational.m_mean_acceleration", rotational ? &rotational->m_mean_acceleration : 0);
	pod					(io, "rotational.m_params", rotational ? &rotational->m_params : 0);

	pod					(io, "m_mass", e ? &e->m_mass : 0);
	u32 body			= e && e->m_body ? 1 : 0;
	count				(io, "m_body", body, e != 0, e && e->m_body ? 1 : 0);
	if (body)
		Body			(io, e && e->m_body ? *e->m_body : s_blank_body);
	pod					(io, "m_l_scale", e ? &e->m_l_scale : 0);
	pod					(io, "m_w_scale", e ? &e->m_w_scale : 0);
	io.Skip				("m_parent_element, m_shell");	// wiring
	// The interpolation ring (two positions, two rotations), in its logical order.
	for (u16 n = 0; n < CPHInterpolation::PH_INTERPOLATION_POINTS; ++n)
	{
		Fvector			p;
		Fquaternion		r;
		p.set			(0.f, 0.f, 0.f);
		r.set			(0.f, 0.f, 0.f, 0.f);
		if (io.Capturing())
		{
			e->m_body_interpolation.GetPosition(p, n);
			e->m_body_interpolation.GetRotation(r, n);
		}
		io.Pod			("m_body_interpolation.position", p);
		io.Pod			("m_body_interpolation.rotation", r);
		if (io.Restoring() && e)
		{
			e->m_body_interpolation.SetPosition(p, n);
			e->m_body_interpolation.SetRotation(r, n);
		}
	}
	// The fractures holder accumulates impacts that only hits bring (applyImpulseTrace), which the frozen world drops
	// (spec W1); a joinable shell breaks only through its splitter holder, which is empty (design 4.1).
	io.Skip				("m_fratures_holder");
	pod					(io, "m_w_limit", e ? &e->m_w_limit : 0);
	pod					(io, "m_l_limit", e ? &e->m_l_limit : 0);
	pod					(io, "k_w", e ? &e->k_w : 0);
	pod					(io, "k_l", e ? &e->k_l : 0);
	GeometryOwner		(io, e);
}

// --- CPHGeometryOwner (PHGeometryOwner.h) --------------------------------------------------------------------------
static_assert(sizeof(CPHGeometryOwner) == 56, "CPHGeometryOwner changed: update its tas state function");
void SStateAccess::GeometryOwner(CStateIO& io, CPHGeometryOwner* g)
{
	u32 geoms			= g ? (u32)g->m_geoms.size() : 0;
	count				(io, "m_geoms", geoms, g != 0, g ? (u32)g->m_geoms.size() : 0);
	for (u32 i = 0; i < geoms; ++i)
	{
		CODEGeom* geom	= g && i < g->m_geoms.size() ? g->m_geoms[i] : 0;
		dxGeomUserData* data	= geom_user_data(geom);
		u32 present		= data ? 1 : 0;
		count			(io, "m_geoms.user_data", present, geom != 0, data ? 1 : 0);
		if (present)
			GeomUserData(io, data ? *data : s_blank_user_data);
	}
	pod					(io, "b_builded", g ? &g->b_builded : 0);
	io.Skip				("m_group");				// the element's ODE space: wiring
	pod					(io, "m_mass_center", g ? &g->m_mass_center : 0);
	io.Skip				("m_phys_ref_object");		// the object: wiring
	pod					(io, "m_volume", g ? &g->m_volume : 0);
	pod					(io, "ul_material", g ? &g->ul_material : 0);
	io.Skip				("contact_callback, object_contact_callback");	// wiring (a ghost's are set when it is made)
}

// --- CPHJoint (PHJoint.h) and its CPhysicsJoint part ---------------------------------------------------------------
static_assert(sizeof(CPHJoint) == 84, "CPHJoint changed: update its tas state function");
void SStateAccess::PhysJoint(CStateIO& io, CPHJoint* j)
{
	u32 active			= j && j->bActive ? 1 : 0;
	count				(io, "bActive", active, j != 0, j && j->bActive ? 1 : 0);
	u32 type			= j ? (u32)j->eType : 0;
	count				(io, "eType", type, j != 0, j ? (u32)j->eType : 0);
	io.Skip				("m_bone_id, pFirst_element, pSecond_element, pFirstGeom, pShell, m_back_ref, m_destroy_info");	// the bone (constant) and wiring; the destroy info is a splitter's (empty, design 4.1)
	pod					(io, "m_erp", j ? &j->m_erp : 0);
	pod					(io, "m_cfm", j ? &j->m_cfm : 0);
	// The axes: limits, zero, limit erp and cfm, coordinate system, the motor's force and velocity (the door rule's
	// SetForceAndVelocity writes them), direction.
	u32 axes			= j ? (u32)j->axes.size() : 0;
	count				(io, "axes", axes, j != 0, j ? (u32)j->axes.size() : 0);
	for (u32 k = 0; k < axes; ++k)
	{
		CPHJoint::SPHAxis* a	= j && k < j->axes.size() ? &j->axes[k] : 0;
		pod				(io, "axes.high", a ? &a->high : 0);
		pod				(io, "axes.low", a ? &a->low : 0);
		pod				(io, "axes.zero", a ? &a->zero : 0);
		pod				(io, "axes.erp", a ? &a->erp : 0);
		pod				(io, "axes.cfm", a ? &a->cfm : 0);
		pod				(io, "axes.vs", a ? &a->vs : 0);
		pod				(io, "axes.force", a ? &a->force : 0);
		pod				(io, "axes.velocity", a ? &a->velocity : 0);
		pod				(io, "axes.direction", a ? &a->direction : 0);
	}
	pod					(io, "anchor", j ? &j->anchor : 0);
	pod					(io, "vs_anchor", j ? &j->vs_anchor : 0);
	// The ODE joints (the main one and, for a slider or a full-control joint, the angular motor m_joint1): ODE applies
	// what they hold, which need not be what the axes above store (design appendix).
	u32 main_joint		= j && j->m_joint ? 1 : 0;
	count				(io, "m_joint", main_joint, j != 0, j && j->m_joint ? 1 : 0);
	if (main_joint)
		OdeJoint		(io, j ? j->m_joint : 0);
	u32 motor_joint		= j && j->m_joint1 ? 1 : 0;
	count				(io, "m_joint1", motor_joint, j != 0, j && j->m_joint1 ? 1 : 0);
	if (motor_joint)
		OdeJoint		(io, j ? j->m_joint1 : 0);
}

// --- dxJointLimitMotor (xrODE/ode/src/joint.h) ----------------------------------------------------------------------
static_assert(sizeof(dxJointLimitMotor) == 44, "dxJointLimitMotor changed: update its tas state function");
void SStateAccess::JointLimitMotor(CStateIO& io, dxJointLimitMotor* l)
{
	pod					(io, "limot.vel", l ? &l->vel : 0);
	pod					(io, "limot.fmax", l ? &l->fmax : 0);
	pod					(io, "limot.lostop", l ? &l->lostop : 0);
	pod					(io, "limot.histop", l ? &l->histop : 0);
	pod					(io, "limot.fudge_factor", l ? &l->fudge_factor : 0);
	pod					(io, "limot.normal_cfm", l ? &l->normal_cfm : 0);
	pod					(io, "limot.stop_erp", l ? &l->stop_erp : 0);
	pod					(io, "limot.stop_cfm", l ? &l->stop_cfm : 0);
	pod					(io, "limot.bounce", l ? &l->bounce : 0);
	pod					(io, "limot.limit", l ? &l->limit : 0);		// written by getInfo1 every step, read by getInfo2
	pod					(io, "limot.limit_err", l ? &l->limit_err : 0);
}

// --- dxJoint and its subtypes (xrODE/ode/src/joint.h) ---------------------------------------------------------------
static_assert(sizeof(dxJoint) == 80, "dxJoint changed: update its tas state function");
static_assert(sizeof(dxJointBall) == 112, "dxJointBall changed: update its tas state function");
static_assert(sizeof(dxJointHinge) == 204, "dxJointHinge changed: update its tas state function");
static_assert(sizeof(dxJointSlider) == 172, "dxJointSlider changed: update its tas state function");
static_assert(sizeof(dxJointHinge2) == 280, "dxJointHinge2 changed: update its tas state function");
static_assert(sizeof(dxJointAMotor) == 324, "dxJointAMotor changed: update its tas state function");
static_assert(sizeof(dxJointUniversal) == 264, "dxJointUniversal changed: update its tas state function");
static_assert(sizeof(dxJointFixed) == 112, "dxJointFixed changed: update its tas state function");
void SStateAccess::OdeJoint(CStateIO& io, dxJoint* j)
{
	u32 type			= j ? (u32)dJointGetType(j) : 0;
	count				(io, "type", type, j != 0, j ? (u32)dJointGetType(j) : 0);
	io.Skip				("dObject base, vtable, flags, node, feedback");	// wiring and the creation's flags
	// The warm start (quickstep.cpp WARM_STARTING): the step's lambda carries over to the next step.
	pod					(io, "lambda", j ? &j->lambda : 0);
	switch (type)
	{
	case dJointTypeBall:
	{
		dxJointBall* b	= j ? static_cast<dxJointBall*>(j) : 0;
		vec3			(io, "ball.anchor1", b ? b->anchor1 : 0);
		vec3			(io, "ball.anchor2", b ? b->anchor2 : 0);
		break;
	}
	case dJointTypeHinge:
	{
		dxJointHinge* h	= j ? static_cast<dxJointHinge*>(j) : 0;
		vec3			(io, "hinge.anchor1", h ? h->anchor1 : 0);
		vec3			(io, "hinge.anchor2", h ? h->anchor2 : 0);
		vec3			(io, "hinge.axis1", h ? h->axis1 : 0);
		vec3			(io, "hinge.axis2", h ? h->axis2 : 0);
		pod				(io, "hinge.qrel", h ? &h->qrel : 0);
		JointLimitMotor	(io, h ? &h->limot : 0);
		break;
	}
	case dJointTypeSlider:
	{
		dxJointSlider* s	= j ? static_cast<dxJointSlider*>(j) : 0;
		vec3			(io, "slider.axis1", s ? s->axis1 : 0);
		pod				(io, "slider.qrel", s ? &s->qrel : 0);
		vec3			(io, "slider.offset", s ? s->offset : 0);
		JointLimitMotor	(io, s ? &s->limot : 0);
		break;
	}
	case dJointTypeHinge2:
	{
		dxJointHinge2* h	= j ? static_cast<dxJointHinge2*>(j) : 0;
		vec3			(io, "hinge2.anchor1", h ? h->anchor1 : 0);
		vec3			(io, "hinge2.anchor2", h ? h->anchor2 : 0);
		vec3			(io, "hinge2.axis1", h ? h->axis1 : 0);
		vec3			(io, "hinge2.axis2", h ? h->axis2 : 0);
		pod				(io, "hinge2.c0", h ? &h->c0 : 0);
		pod				(io, "hinge2.s0", h ? &h->s0 : 0);
		vec3			(io, "hinge2.v1", h ? h->v1 : 0);
		vec3			(io, "hinge2.v2", h ? h->v2 : 0);
		JointLimitMotor	(io, h ? &h->limot1 : 0);
		JointLimitMotor	(io, h ? &h->limot2 : 0);
		pod				(io, "hinge2.susp_erp", h ? &h->susp_erp : 0);
		pod				(io, "hinge2.susp_cfm", h ? &h->susp_cfm : 0);
		break;
	}
	case dJointTypeAMotor:
	{
		dxJointAMotor* m	= j ? static_cast<dxJointAMotor*>(j) : 0;
		pod				(io, "amotor.num", m ? &m->num : 0);
		pod				(io, "amotor.mode", m ? &m->mode : 0);
		pod				(io, "amotor.rel", m ? &m->rel : 0);
		for (int k = 0; k < 3; ++k)
			vec3		(io, "amotor.axis", m ? m->axis[k] : 0);
		for (int k = 0; k < 3; ++k)
			JointLimitMotor(io, m ? &m->limot[k] : 0);
		pod				(io, "amotor.angle", m ? &m->angle : 0);
		vec3			(io, "amotor.reference1", m ? m->reference1 : 0);
		vec3			(io, "amotor.reference2", m ? m->reference2 : 0);
		break;
	}
	case dJointTypeUniversal:
	{
		dxJointUniversal* u	= j ? static_cast<dxJointUniversal*>(j) : 0;
		vec3			(io, "universal.anchor1", u ? u->anchor1 : 0);
		vec3			(io, "universal.anchor2", u ? u->anchor2 : 0);
		vec3			(io, "universal.axis1", u ? u->axis1 : 0);
		vec3			(io, "universal.axis2", u ? u->axis2 : 0);
		pod				(io, "universal.qrel1", u ? &u->qrel1 : 0);
		pod				(io, "universal.qrel2", u ? &u->qrel2 : 0);
		JointLimitMotor	(io, u ? &u->limot1 : 0);
		JointLimitMotor	(io, u ? &u->limot2 : 0);
		break;
	}
	case dJointTypeFixed:
	{
		dxJointFixed* f	= j ? static_cast<dxJointFixed*>(j) : 0;
		pod				(io, "fixed.qrel", f ? &f->qrel : 0);
		vec3			(io, "fixed.offset", f ? f->offset : 0);
		break;
	}
	default:
		io.Skip			("parameters");			// no other type is made by CPHJoint (ball, hinge, hinge2, slider and amotor, full control: ball and amotor)
		break;
	}
}

// --- The order of the simulated objects in CPHWorld::m_objects ------------------------------------------------------
void SStateAccess::PhysOrder(CStateIO& io)
{
	xr_vector<SOrder>	order;
	if (io.Capturing() && ph_world)
	{
		CPHObject* actor	= TasEdWorldActorObject();
		xr_vector<STasEdJoined>& joined	= TasEdPhysJoined();
		xr_vector<STasEdGhost>& ghosts	= TasEdPhysGhosts();
		for (PH_OBJECT_I it = ph_world->m_objects.begin(); ph_world->m_objects.end() != it; ++it)
		{
			CPHObject* obj	= *it;
			SOrder		o	= { 0, 0 };
			bool		found	= false;
			if (obj && obj == actor)
			{
				o.kind		= eOrderActor;
				found		= true;
			}
			for (u32 i = 0; !found && i < joined.size(); ++i)
				if (joined[i].ph == obj)
				{
					o.kind	= eOrderJoined;
					o.key	= joined[i].id;
					found	= true;
				}
			for (u32 i = 0; !found && i < ghosts.size(); ++i)
				if (ghosts[i].shell && dynamic_cast<CPHShell*>(ghosts[i].shell) == obj)
				{
					o.kind	= eOrderGhost;
					o.key	= ghosts[i].serial;
					found	= true;
				}
			if (found)
				order.push_back	(o);
		}
	}
	u32 n				= (u32)order.size();
	io.CountMax			("order", n, 1024);
	order.resize		(n);
	for (u32 i = 0; i < n; ++i)
	{
		io.Pod			("order.kind", order[i].kind);
		io.Pod			("order.key", order[i].key);
	}
	if (io.Restoring())
		s_order.swap	(order);
}

// --- A joined dead ragdoll (design 2026-12-01-tas-corpse-ragdoll-prediction, 5, 7, 8) ---------------------------------
static_assert(sizeof(STasEdRagdollRamp) == 24, "STasEdRagdollRamp changed: update its tas state function");
void SStateAccess::RampRead(CCharacterPhysicsSupport& s, STasEdRagdollRamp& out)
{
	out.skel_remain			= s.skel_remain_time;
	out.skin_remain			= s.skeleton_skin_remain_time;
	out.skin_remain_wound	= s.skeleton_skin_remain_time_after_wound;
	out.skin_friction		= s.m_curr_skin_friction_in_death;
	out.pred_time			= s.m_Pred_Time;
	out.pred_ms				= s.m_tas_pred_time_ms;
}

void SStateAccess::RampWrite(CCharacterPhysicsSupport& s, const STasEdRagdollRamp& in)
{
	// m_time_delta is scratch (written by the delta step, read only by the ramp right after it); m_was_wounded, the
	// ddelays and the factors are set at death and at load and never written by the frozen update.
	s.skel_remain_time						= in.skel_remain;
	s.skeleton_skin_remain_time				= in.skin_remain;
	s.skeleton_skin_remain_time_after_wound	= in.skin_remain_wound;
	s.m_curr_skin_friction_in_death			= in.skin_friction;
	s.m_Pred_Time							= in.pred_time;
	s.m_tas_pred_time_ms					= in.pred_ms;
}

float SStateAccess::RagdollResist(CCharacterPhysicsSupport& s, bool& wounded)
{
	wounded					= s.m_was_wounded;
	return s.skel_ddelay != 0.f ? s.hinge_force_factor1 - (s.skel_remain_time * s.hinge_force_factor1) / s.skel_ddelay : s.hinge_force_factor1;
}

void SStateAccess::PickBoxRead(ICollisionForm& form, STasEdPickBox& out)
{
	out.bv_box				= form.bv_box;
	out.bv_sphere			= form.bv_sphere;
}

void SStateAccess::PickBoxWrite(ICollisionForm& form, const STasEdPickBox& in)
{
	form.bv_box				= in.bv_box;
	form.bv_sphere			= in.bv_sphere;
}

void SStateAccess::PinVisibox(CKinematics& kinematics)
{
	kinematics.UCalc_Visibox	= 0;
}

int SStateAccess::ShellActiveCount(CPHShell& shell)
{
	return shell.m_active_count;
}

namespace {
	// A place of a held grenade item's model (design 2026-12-11-tas-cnpp-pipe-climb, A9), field by field (the field names are
	// literals: CStateIO keeps the pointers). rec: the record's place, else the world's place.
	void NadePlace(CStateIO& io, bool rec, tased::SNadePlace& p)
	{
		io.Pod			(rec ? "nade_item.rec.p" : "nade_item.pos.p", p.p);
		io.Pod			(rec ? "nade_item.rec.tick" : "nade_item.pos.tick", p.tick);
		io.Pod			(rec ? "nade_item.rec.hand" : "nade_item.pos.hand", p.hand);
		io.Pod			(rec ? "nade_item.rec.steady" : "nade_item.pos.steady", p.steady);
		io.Pod			(rec ? "nade_item.rec.yaw" : "nade_item.pos.yaw", p.yaw);
		io.Pod			(rec ? "nade_item.rec.aim" : "nade_item.pos.aim", p.aim);
	}

	// The corpse fields of a joined entry, after its shell state, so that a restore writes the shell, then the ramp
	// record (design 2026-12-01-tas-corpse-ragdoll-prediction, 5). The kinematics (bones, the visual box and its counter)
	// and the collide form's pick box are not captured: the glue refreshes them from the shell (design 7).
	void phys_ragdoll_entry(CStateIO& io, STasEdJoined& e, CPHShell* shell)
	{
		// A key of what follows, checked against the live class test.
		u32 ragdoll			= e.ragdoll ? 1 : 0;
		count				(io, "joined.ragdoll", ragdoll, shell != 0, shell && TasEdPhysIsDeadRagdoll(shell) ? 1 : 0);
		e.ragdoll			= ragdoll != 0;
		io.Pod				("joined.proc", e.proc);
		io.Pod				("joined.influenced", e.influenced);
		io.Pod				("joined.legacy", e.legacy);
		io.Pod				("joined.touched_settling", e.touched_settling);
		// The moved test's reference after the first touch (empty for nearly every entry).
		u32 touch			= (u32)e.touch_xforms.size();
		io.CountMax			("joined.touch_xforms", touch, 1024);
		if (!io.Capturing())
			e.touch_xforms.resize	(touch);
		for (u32 k = 0; k < touch; ++k)
			io.Pod			("joined.touch_xforms.m", e.touch_xforms[k]);
		if (!ragdoll)
			return;
		STasEdRagdollRamp	ramp;
		ZeroMemory			(&ramp, sizeof(ramp));
		if (io.Capturing())
			TasEdPhysRampRead	(e.id, ramp);
		io.Pod				("joined.ramp.skel_remain", ramp.skel_remain);
		io.Pod				("joined.ramp.skin_remain", ramp.skin_remain);
		io.Pod				("joined.ramp.skin_remain_wound", ramp.skin_remain_wound);
		// m_Pred_Time is read by the update only through being non-zero (the whole-ms step): that, hashed, and its raw
		// value restored (a float stamp of a clock the normalized view rewinds). The skin friction is written by the
		// first update only: not hashed before it.
		u32 pred_set		= ramp.pred_time != 0.f ? 1 : 0;
		io.Count			("joined.ramp.pred_set", pred_set);
		if (pred_set)
			io.Pod			("joined.ramp.skin_friction", ramp.skin_friction);
		else
			io.Unhashed		("joined.ramp.skin_friction", &ramp.skin_friction, sizeof(ramp.skin_friction));
		io.Unhashed			("joined.ramp.pred_time", &ramp.pred_time, sizeof(ramp.pred_time));
		io.TimeMs			("joined.ramp.pred_ms", ramp.pred_ms, 0);
		// The collide form's pick box (bv_box, bv_sphere) is not captured (review round 1): CCF_Skeleton::BuildTopLevel
		// averages it with the visual's box once per rendered frame of any ray pick (xr_collide_form.cpp:165-177, 181), so
		// its bits depend on the render cadence (the rain's picks, held frames), and StateEqual compares even unhashed
		// fields. The bone refresh derives it from the visual box at every tick's end and after a restore
		// (TasEdPhysRagdollBones from PhysFinish, design 7).
		if (io.Restoring() && shell)
			TasEdPhysRampWrite	(e.id, ramp);
		// With tas_editor_predict_loot the corpse's transform follows live's rule (written by its UpdateCL glue while the shell
		// is fully active, never copied at the tick's end: TasEdPhysVisualUpdate), so it is state: a restore writes it before
		// the bone refresh derives the bones from the shell and it (plan 2026-12-03-tas-loot-live-vs-true A2; r5-undo-proto
		// G8: without it the use at the corpse behaved otherwise after a restore).
		if (TasFrozenWindowsActive())
		{
			CGameObject* object	= shell ? object_by_id(e.id) : 0;
			pod				(io, "joined.xform", object ? &object->XFORM() : (Fmatrix*)0);
		}
	}
}

// --- The chunk -------------------------------------------------------------------------------------------------------
void SStateAccess::PhysObjects(CStateIO& io)
{
	io.BeginChunk		("physics_objects", false);
	if (io.Restoring())
	{
		s_order.clear	();
		s_dirty.clear	();
		s_left.clear	();
		s_finish		= true;
	}
	u32 tick			= TasEdPhysTick();
	io.Pod				("tick", tick);
	u32 serial			= TasEdPhysSerial();
	io.Pod				("serial", serial);
	if (io.Restoring())
	{
		TasEdPhysTick()		= tick;
		TasEdPhysSerial()	= serial;
	}

	// The joined set: the ids first, each a live object with a shell; a restore then puts every shell joined after the
	// checkpoint back to its baseline and out of the set, before any captured state is written (design 5).
	xr_vector<STasEdJoined>& joined	= TasEdPhysJoined();
	u32 joined_count	= (u32)joined.size();
	io.CountMax			("joined.count", joined_count, 1024);
	xr_vector<u16>		ids(joined_count);
	xr_vector<CPHShell*> shells(joined_count, (CPHShell*)0);
	for (u32 i = 0; i < joined_count; ++i)
	{
		// A count field: every mode reads it from the blob (the check needs the object it names).
		u32 id32		= io.Capturing() ? joined[i].id : u32(-1);
		io.Count		("joined.id", id32);
		const u16 id	= u16(id32);
		ids[i]			= id;
		CPHShell* shell	= io.Capturing() ? dynamic_cast<CPHShell*>(joined[i].shell) : shell_of(id);
		u32 exists		= shell ? 1 : 0;
		io.CountLive	("joined.exists", exists, shell ? 1 : 0);
		shells[i]		= io.Capturing() || io.Restoring() || io.Checking() ? shell : 0;
	}
	xr_vector<STasEdJoined>	restored;
	if (io.Restoring())
	{
		for (u32 k = 0; k < joined.size(); ++k)
		{
			STasEdJoined& j	= joined[k];
			if (std::find(ids.begin(), ids.end(), j.id) != ids.end())
				continue;
			// Joined after the checkpoint: its baseline back (also when it never moved, so the list membership and the
			// disabling state are as before the join), and out of the set; its object is drawn there (design 4.6).
			if (j.shell && shell_of(j.id) == j.shell)
			{
				TasEdPhysRestoreShell	(*j.shell, j.baseline);
				// A shell whose baseline holds it awake because nothing took one before its wake (STasEdJoined::woken):
				// back to sleep through the engine's call, else it would stay awake outside the set and the next step's
				// TasEdPhysJoinActivated would join it again from the checkpoint on (Task 2 fix round 1).
				if (j.woken && j.ph && j.ph->is_active())
				{
					// A ragdoll's DisableObject sets cbNCClassCharacter over the restored class bits (PHShell.cpp:80-86): the
					// baseline's bits are written back (design 2026-12-01-tas-corpse-ragdoll-prediction, 5).
					const _flags<CLClassBits> bits	= j.ph->m_collide_class_bits;
					j.shell->Disable	();
					if (j.ragdoll)
						j.ph->m_collide_class_bits	= bits;
				}
				// A ragdoll's ramp record and pick box at the join (its baseline's, design 5); its bones follow in
				// PhysFinish. The pick box written here is overwritten there by TasEdPhysRagdollBones for a ragdoll whose
				// shell is active; it stands for a shell left inactive, whose bones are not refreshed.
				if (j.ragdoll)
				{
					TasEdPhysRampWrite	(j.id, j.base_ramp);
					TasEdPhysPickWrite	(j.id, j.base_pick);
				}
				s_left.push_back		(j.id);
			}
			Msg			("[tas_editor] phys unjoin id=%u tick=%u", (u32)j.id, tick);
		}
		restored.reserve(joined_count);
	}
	u32 ragdolls		= 0;
	u32 ragdolls_awake	= 0;
	for (u32 i = 0; i < joined_count; ++i)
	{
		STasEdJoined	e;
		if (io.Capturing())
			e			= joined[i];
		else
		{
			e.id		= ids[i];
			e.ph		= shells[i];
			e.shell		= shells[i];
			e.moved		= false;
			e.scripted	= false;
			e.live_projectile = false;
			e.woken		= false;
			e.destroy_time	= 0;
			e.join_tick	= 0;
			e.ragdoll	= false;
			e.proc		= false;
			e.influenced	= false;
			e.legacy	= false;
			e.touched_settling	= false;
			ZeroMemory	(&e.base_ramp, sizeof(e.base_ramp));
			ZeroMemory	(&e.base_pick, sizeof(e.base_pick));
		}
		io.Pod			("joined.moved", e.moved);
		io.Pod			("joined.scripted", e.scripted);
		io.Pod			("joined.live_projectile", e.live_projectile);
		io.Pod			("joined.woken", e.woken);
		io.TimeMs		("joined.destroy_time", e.destroy_time, 0);	// a stamp of the logical clock (Level().timeServer()), 0 for none
		// Read from the blob in every mode: the check looks the baseline up by it.
		if (!io.Capturing() && io.Remaining() >= sizeof(e.join_tick))
			CopyMemory	(&e.join_tick, io.Peek(), sizeof(e.join_tick));
		io.Pod			("joined.join_tick", e.join_tick);
		// The baseline (fix wave B, ruling R18): in the session's pool, referenced by key (the id, the join tick, the
		// sizes and a content hash of its bytes and transforms), never copied into a checkpoint.
		SPoolEntry*		pooled	= io.Capturing() ? pool_put(e) : 0;
		u32 bytes		= pooled ? (u32)pooled->bytes.size() : 0;
		io.Count		("joined.baseline.size", bytes);		// a key field: no loop reads the blob by it (CountMax would bound it by the bytes left)
		u32 xforms		= pooled ? (u32)pooled->xforms.size() : 0;
		io.Count		("joined.base_xforms", xforms);
		// The content hash covers the ODE vectors' padding (see the head of the file): compared within one load, not
		// hashed, as the bytes were before; read from the blob in every mode, the check and the restore look it up.
		u32 content		= pooled ? pooled->content : 0;
		if (!io.Capturing() && io.Remaining() >= sizeof(content))
			CopyMemory	(&content, io.Peek(), sizeof(content));
		io.Unhashed		("joined.baseline.key", &content, sizeof(content));
		// The baseline transforms are plain floats (no padding): their hash is hashed, as the transforms were.
		u32 xforms_hash	= pooled ? pooled->xforms_hash : 0;
		io.Pod			("joined.base_xforms.hash", xforms_hash);
		// The baseline's ramp record (a ragdoll's, design 2026-12-01-tas-corpse-ragdoll-prediction, 5): its normalized
		// hash; the bytes themselves are in the pool entry (the key's content covers them; the pick box rides along
		// outside both).
		u32 base_ramp_hash	= pooled ? pooled->ramp_hash : 0;
		io.Pod			("joined.base_ramp.hash", base_ramp_hash);
		// Not on a stream already broken (a refused restore): its fields are not read, and the lookup would name a
		// spurious object (65535) as missing from the pool.
		if ((io.Checking() || io.Restoring()) && !io.Broken())
		{
			SPoolEntry* found	= pool_find(e.id, e.join_tick, bytes, xforms, content);
			// Not a field of the blob: a check fails when the load's pool lacks the baseline (never expected: the pool lives
			// as long as the load's checkpoints).
			if (!found)
			{
				Msg			("[tas_editor] phys error: the baseline of object %u (join tick %u) is not in the pool", (u32)e.id, e.join_tick);
				io.Fail		("joined.baseline.pooled");
			}
			if (io.Restoring() && found)
			{
				e.baseline		= found->bytes;
				e.base_xforms	= found->xforms;
				e.base_ramp		= found->ramp;
				e.base_pick		= found->pick;
			}
		}
		// The shell's state (fix wave B): 1, a reference to the baseline when its bytes are the baseline's (a shell
		// awake at the freeze, untouched since); 2, a reference to a pooled state when the shell rests (a resting shell's
		// state stays the same from checkpoint to checkpoint, so one pool entry serves them all); 0, the state itself.
		// The kind is a function of the state and the baseline, so equal states take the same kind.
		xr_vector<u8>	state;
		if (io.Capturing() && shells[i])
			StateCaptureShell(*shells[i], state);
		SPoolEntry*		state_entry	= 0;
		u32 kind		= 0;
		if (io.Capturing() && pooled && state == pooled->bytes)
		{
			kind		= 1;
			state_entry	= pooled;
		}
		else if (io.Capturing() && shells[i] && !static_cast<CPHObject*>(shells[i])->is_active() && !state.empty())
		{
			kind		= 2;
			state_entry	= pool_put_state(e.id, state);
		}
		io.CountMax		("joined.state_kind", kind, 2);
		if (kind)
		{
			u32 state_size	= state_entry ? (u32)state_entry->bytes.size() : 0;
			io.Count	("joined.state.size", state_size);
			u32 state_content	= state_entry ? state_entry->content : 0;
			if (!io.Capturing() && io.Remaining() >= sizeof(state_content))
				CopyMemory	(&state_content, io.Peek(), sizeof(state_content));
			io.Unhashed	("joined.state.key", &state_content, sizeof(state_content));
			// Its normalized hash (computed at the capture: the hash and the normalized compare need no pool) stands for
			// the fields PhysShell would hash.
			u32 state_hash	= state_entry ? state_entry->state_hash : 0;
			io.Pod		("joined.state_hash", state_hash);
			SPoolEntry* found	= 0;
			if (io.Checking() || io.Restoring())
				found	= kind == 1 ? pool_find(e.id, e.join_tick, bytes, xforms, content) : pool_find(e.id, c_state_tick, state_size, 0, state_content);
			if (io.Checking())
			{
				if (!found)
					io.Fail	("joined.state.pooled");		// not a field of the blob (as above)
				else if (shells[i] && !StateCheckShell(*shells[i], found->bytes))
					io.Fail	("joined.state_kind");
			}
			if (io.Restoring() && shells[i] && found)
				StateRestoreShell(*shells[i], found->bytes);
		}
		else
			PhysShell	(io, shells[i]);
		phys_ragdoll_entry	(io, e, shells[i]);
		if (io.Capturing() && e.ragdoll)
		{
			++ragdolls;
			if (shells[i] && static_cast<CPHObject*>(shells[i])->is_active())
				++ragdolls_awake;
		}
		if (io.Restoring())
			restored.push_back	(e);
	}
	if (io.Restoring())
		joined.swap		(restored);
	// One line per capture (a checkpoint, or a re-run's compare at a checkpoint tick): a corpse that never sleeps stays a
	// full state in every checkpoint (design 2026-12-01-tas-corpse-ragdoll-prediction, 5, 11).
	if (io.Capturing())
		Msg				("[tas_editor] phys checkpoint tick=%u ragdolls=%u ragdolls_awake=%u", tick, ragdolls, ragdolls_awake);

	// The ghosts (torn down by StateRestore before the visit): each one's throw data and ticks, and once active a new
	// model and shell, made as at its activation, with the captured state written over them.
	xr_vector<STasEdGhost>& ghosts	= TasEdPhysGhosts();
	xr_vector<u32>& contact_prev	= TasEdPhysContactPrev();
	if (io.Restoring())
	{
		TasEdPhysTeardownGhosts	();				// done already; a second call finds none
		contact_prev.clear		();
	}
	u32 ghost_count		= (u32)ghosts.size();
	io.CountMax			("ghosts", ghost_count, c_tas_ghosts_max);
	if (io.Restoring())
		ghosts.reserve	(ghost_count);
	for (u32 i = 0; i < ghost_count; ++i)
	{
		STasEdGhost		g;
		string128		visual;
		ZeroMemory		(visual, sizeof(visual));
		if (io.Capturing())
		{
			g			= ghosts[i];
			bounded_text(g.section, ghosts[i].section);
			bounded_text(visual, g.visual.size() ? *g.visual : "");
		}
		else
		{
			ZeroMemory	(g.section, sizeof(g.section));
			g.serial	= 0;
			g.kind		= 0;
			g.matrix.identity	();
			g.force		= 0.f;
			g.air_k		= 0.f;
			g.throw_tick = g.activate_tick = g.end_tick = 0;
			g.shell		= 0;
			g.model		= 0;
			g.contact_tick	= false;
			g.dir.set	(0.f, 0.f, 0.f);
			g.pos.set	(0.f, 0.f, 0.f);
			g.xform.identity	();
			g.xform_prev.identity	();
			g.ps_pos.set	(0.f, 0.f, 0.f);
			g.sp_centre.set	(0.f, 0.f, 0.f);
			g.sched_due	= 0;
			g.item_id	= 0;
			g.destroy_ms	= 0;
			g.hand_pos.set	(0.f, 0.f, 0.f);
			g.hand_margin	= 0.f;
			g.fuse_edge	= false;
			g.fuse_first = g.fuse_last = 0;
			g.fuse_fired	= false;
			g.fuse_notice	= false;
			g.exploded	= false;
			g.explode_tick	= 0;
			g.explode_pos.set	(0.f, 0.f, 0.f);
			g.explode_left	= 0.f;
			g.remove_left	= 0;
			g.d_last	= 0.f;
			g.d_tick	= 0.f;
			g.alt		= false;
			g.alt_pos.set	(0.f, 0.f, 0.f);
		}
		io.Pod			("ghost.serial", g.serial);
		io.Pod			("ghost.kind", g.kind);
		io.Pod			("ghost.section", g.section);
		io.Pod			("ghost.visual", visual);
		io.Pod			("ghost.matrix", g.matrix);
		io.Pod			("ghost.dir", g.dir);
		io.Pod			("ghost.force", g.force);
		io.Pod			("ghost.air_k", g.air_k);
		io.Pod			("ghost.throw_tick", g.throw_tick);
		io.Pod			("ghost.activate_tick", g.activate_tick);
		io.Pod			("ghost.end_tick", g.end_tick);
		io.Pod			("ghost.contact_tick", g.contact_tick);
		io.Pod			("ghost.pos", g.pos);
		// The whole transform of pos: a predicted electra tests the bolt's visual sphere at it (design 2026-12-07-tas-electra-bolt, B2).
		io.Pod			("ghost.xform", g.xform);
		// The transform of the tick before, the bolt's last recorded position and its sphere's centre in the spatial tree: a
		// predicted electra's UpdateCL strike and its feel_touch_update read them (design 2026-12-07-tas-electra-bolt, B2, B3).
		io.Pod			("ghost.xform_prev", g.xform_prev);
		io.Pod			("ghost.ps_pos", g.ps_pos);
		io.Pod			("ghost.sp_centre", g.sp_centre);
		// The due time of the bolt's next scheduled update (its spatial_update(0.05, 0.05); before its activation: the live fake's due time read at the throw, or 0 when there is none).
		io.TimeMs		("ghost.sched_due", g.sched_due, 0);
		// The grenade prediction's fields (design 2026-12-08-tas-grenade-prediction, N5, N6, N14; all zero for a bolt and a
		// grenade thrown with the switch off): the lending item, the destroy time (a stamp of the clock, 0 for none), the
		// virtual fake's place and margin, the fuse flag and window, the fuse and the explosion, the countdown to the removal
		// and the camera distances the window and the cadence read.
		io.Pod			("ghost.item_id", g.item_id);
		io.TimeMs		("ghost.destroy_ms", g.destroy_ms, 0);
		io.Pod			("ghost.hand_pos", g.hand_pos);
		io.Pod			("ghost.hand_margin", g.hand_margin);
		io.Pod			("ghost.fuse_edge", g.fuse_edge);
		io.Pod			("ghost.fuse_first", g.fuse_first);
		io.Pod			("ghost.fuse_last", g.fuse_last);
		io.Pod			("ghost.fuse_fired", g.fuse_fired);
		io.Pod			("ghost.fuse_notice", g.fuse_notice);
		io.Pod			("ghost.exploded", g.exploded);
		io.Pod			("ghost.explode_tick", g.explode_tick);
		io.Pod			("ghost.explode_pos", g.explode_pos);
		io.Pod			("ghost.explode_left", g.explode_left);
		io.Pod			("ghost.remove_left", g.remove_left);
		io.Pod			("ghost.d_last", g.d_last);
		io.Pod			("ghost.d_tick", g.d_tick);
		// The take's second candidate place (design 2026-12-11-tas-cnpp-pipe-climb, A7, A9).
		io.Pod			("ghost.alt", g.alt);
		io.Pod			("ghost.alt_pos", g.alt_pos);
		// Whether the ghost's last tick had a contact: only the log line of a contact streak's first tick reads it.
		u32 prev		= io.Capturing() && std::find(contact_prev.begin(), contact_prev.end(), g.serial) != contact_prev.end() ? 1 : 0;
		io.Unhashed		("ghost.contact_prev", &prev, sizeof(prev));
		u32 active		= io.Capturing() && g.shell ? 1 : 0;
		io.CountMax		("ghost.active", active, 1);
		CPHShell* shell	= io.Capturing() ? dynamic_cast<CPHShell*>(g.shell) : 0;
		CKinematics* model	= io.Capturing() ? g.model : 0;
		if (io.Restoring())
		{
			if (visual[0])
				g.visual	= visual;
			g.shell		= 0;
			g.model		= 0;
			ghosts.push_back	(g);
			STasEdGhost& live	= ghosts.back();
			if (active && !TasEdPhysGhostRecreate(live))
			{
				Msg		("[tas_editor] phys error: the ghost %u (visual %s) cannot be made again: it flies no more", live.serial, visual[0] ? visual : "-");
				FlushLog();
				live.end_tick	= tick;
			}
			if (prev)
				contact_prev.push_back	(live.serial);
			shell		= dynamic_cast<CPHShell*>(live.shell);
			model		= live.model;
		}
		if (!active)
			continue;
		// The model instance's bones (the activation's CalculateBones put them there; nothing calculates them since).
		u32 bones		= model ? model->LL_BoneCount() : 0;
		count			(io, "ghost.bones", bones, model != 0, model ? model->LL_BoneCount() : 0);
		for (u32 b = 0; b < bones; ++b)
		{
			CBoneInstance* bone	= model && b < model->LL_BoneCount() ? &model->LL_GetBoneInstance(u16(b)) : 0;
			pod			(io, "ghost.bone.mTransform", bone ? &bone->mTransform : 0);
			pod			(io, "ghost.bone.mRenderTransform", bone ? &bone->mRenderTransform : 0);
		}
		PhysShell		(io, shell);
		// An exploded grenade ghost (design 2026-12-08-tas-grenade-prediction, N6, N14) is hidden as live's HideExplosive left
		// it: its shell disabled (the state above writes the activity; this only makes sure) and its collision on (the blast
		// enabled it again; a shell made anew has it on).
		if (io.Restoring() && g.exploded && shell)
		{
			if (static_cast<CPHObject*>(shell)->is_active())
				shell->Disable	();
			shell->EnableCollision	();
		}
	}

	// The virtual fakes of the grenade prediction (design 2026-12-08-tas-grenade-prediction, N5, N14), after the ghosts (the
	// teardown above empties them), and whether the freeze's real fakes are still to be adopted (a restore of the freeze's
	// own checkpoint adopts again).
	xr_vector<STasEdNadeFake>& fakes	= TasEdPhysNadeFakes();
	u32 fake_count		= (u32)fakes.size();
	io.CountMax			("nade_fakes", fake_count, c_tas_nade_fakes_max);
	xr_vector<STasEdNadeFake>	fake_list(fake_count);
	for (u32 i = 0; i < fake_count; ++i)
	{
		STasEdNadeFake& f	= fake_list[i];
		if (io.Capturing())
			f			= fakes[i];
		else
		{
			f.item_id	= 0;
			f.spawn_tick	= 0;
			f.placed	= false;
			f.hand_pos.set	(0.f, 0.f, 0.f);
			f.margin	= 0.f;
			f.due		= 0;
			f.uncertain	= false;
			f.alt		= false;
			f.alt_pos.set	(0.f, 0.f, 0.f);
		}
		io.Pod			("nade_fake.item_id", f.item_id);
		io.Pod			("nade_fake.spawn_tick", f.spawn_tick);
		io.Pod			("nade_fake.placed", f.placed);
		io.Pod			("nade_fake.hand_pos", f.hand_pos);
		io.Pod			("nade_fake.margin", f.margin);
		io.TimeMs		("nade_fake.due", f.due, 0);		// 0: not registered yet
		io.Pod			("nade_fake.uncertain", f.uncertain);
		io.Pod			("nade_fake.alt", f.alt);			// design 2026-12-11-tas-cnpp-pipe-climb, A7, A9
		io.Pod			("nade_fake.alt_pos", f.alt_pos);
	}
	if (io.Restoring())
		fakes.swap		(fake_list);
	bool& adopt_pending	= TasEdPhysAdoptPending();
	u8 adopt			= io.Capturing() && adopt_pending ? 1 : 0;
	io.Pod				("nade_adopt_pending", adopt);
	if (io.Restoring())
		adopt_pending	= adopt != 0;

	// The held grenade items (design 2026-12-11-tas-cnpp-pipe-climb, A3, A9): every field, the model's worlds with their places
	// and records field by field (no padding bytes in the hash); due relative, as the fakes' (0: unknown); the ticks are s_tick's,
	// which the checkpoint holds.
	xr_vector<STasEdNadeItem>& items	= TasEdPhysNadeItems();
	u32 item_count		= (u32)items.size();
	io.CountMax			("nade_items", item_count, c_tas_nade_items_max);
	xr_vector<STasEdNadeItem>	item_list(item_count);
	for (u32 i = 0; i < item_count; ++i)
	{
		STasEdNadeItem& e	= item_list[i];
		if (io.Capturing())
			e			= items[i];
		else
			ZeroMemory	(&e, sizeof(e));
		io.Pod			("nade_item.id", e.id);
		io.TimeMs		("nade_item.due", e.due, 0);
		io.Pod			("nade_item.certain", e.certain);
		io.Pod			("nade_item.hand_tick", e.hand_tick);
		io.Pod			("nade_item.ran_tick", e.ran_tick);
		io.Pod			("nade_item.ran_res", e.ran_res);
		io.Pod			("nade_item.key_valid", e.key_valid);
		io.Pod			("nade_item.key_mstate", e.key_mstate);
		io.Pod			("nade_item.key_state", e.key_state);
		io.Pod			("nade_item.key_heading", e.key_heading);
		io.Pod			("nade_item.key_aim", e.key_aim);
		io.Pod			("nade_item.settle_tick", e.settle_tick);
		io.Pod			("nade_item.retired", e.retired);
		u32 worlds		= e.model.count;
		io.CountMax		("nade_item.worlds", worlds, tased::kNadeItemWorldsMax);
		e.model.count	= worlds;
		for (u32 k = 0; k < worlds; ++k)
		{
			tased::SNadeItemWorld& w	= e.model.w[k];
			io.Pod		("nade_item.pos_known", w.pos_known);
			NadePlace	(io, false, w.pos);
			u32 kind	= (u32)w.rec.kind;
			io.Pod		("nade_item.rec.kind", kind);
			if (io.Restoring())
				w.rec.kind	= (tased::ENadeRecKind)kind;
			NadePlace	(io, true, w.rec.at);
			io.Pod		("nade_item.rec.slack", w.rec.slack);
		}
	}
	if (io.Restoring())
		items.swap		(item_list);

	// The door table: its block flags (its motors are in the shells' joints above).
	xr_vector<STasEdDoor>& doors	= TasEdPhysDoors();
	u32 door_count		= (u32)doors.size();
	io.CountLive		("doors", door_count, (u32)doors.size());
	for (u32 i = 0; i < door_count; ++i)
	{
		STasEdDoor* d	= i < doors.size() ? &doors[i] : 0;
		u32 id			= d ? d->id : 0;
		io.CountLive	("doors.id", id, d ? d->id : 0);
		u8 block		= d && d->block ? 1 : 0;
		io.Pod			("doors.block", block);
		if (io.Restoring() && d)
			d->block	= block != 0;
	}

	// The live-part projectiles that left the set for good (design 4.1).
	xr_vector<u16>& never	= TasEdPhysNever();
	u32 never_count		= (u32)never.size();
	io.CountMax			("never", never_count, 1024);
	xr_vector<u16>		never_ids(never_count);
	for (u32 i = 0; i < never_count; ++i)
	{
		never_ids[i]	= io.Capturing() ? never[i] : 0;
		io.Pod			("never.id", never_ids[i]);
	}
	if (io.Restoring())
		never.swap		(never_ids);

	// The collide sort's first-seen order of the objects without a freeze key (design 4.2), in that order: the objects
	// by their pointers (nothing is destroyed in a frozen world but ghosts, which never enter it), the indices hashed.
	xr_map<ISpatial*, u32>& seen	= TasEdPhysSeen();
	xr_vector<std::pair<u32, ISpatial*> >	seen_list;
	if (io.Capturing())
	{
		for (xr_map<ISpatial*, u32>::const_iterator it = seen.begin(); it != seen.end(); ++it)
			seen_list.push_back	(std::make_pair(it->second, it->first));
		std::sort		(seen_list.begin(), seen_list.end());
	}
	u32 seen_count		= (u32)seen_list.size();
	io.CountMax			("seen", seen_count, 4096);
	seen_list.resize	(seen_count, std::make_pair(0u, (ISpatial*)0));
	for (u32 i = 0; i < seen_count; ++i)
	{
		io.Ptr			("seen.object", seen_list[i].second);
		io.Pod			("seen.index", seen_list[i].first);
	}
	u32 seen_next		= TasEdPhysSeenCount();
	io.Pod				("seen_count", seen_next);
	if (io.Restoring())
	{
		seen.clear		();
		for (u32 i = 0; i < seen_count; ++i)
			seen.insert	(std::make_pair(seen_list[i].second, seen_list[i].first));
		TasEdPhysSeenCount()	= seen_next;
	}

	PhysOrder			(io);

	// The displacement log (evidence only) starts again, so that a re-run's "phys disp" lines are not suppressed.
	if (io.Restoring())
		TasEdPhysClearDispLog	();
}

void StateVisitPhysObjects(CStateIO& io)
{
	SStateAccess::PhysObjects(io);
}

// After a restore's whole visit (the actor's character has its activity by then): the simulated objects back in their
// captured order in CPHWorld::m_objects (raw RemoveObject/AddObject: the list is intrusive), their spatial entries moved,
// their dirty flags set (spatial_move sets them), their transforms copied into their objects (design 4.6), also for the
// objects the restore put back to their baselines.
void StateFinishPhysObjects()
{
	SStateAccess::PhysFinish();
}

void SStateAccess::PhysFinish()
{
	if (!s_finish)
		return;
	s_finish			= false;
	xr_vector<STasEdJoined>& joined	= TasEdPhysJoined();
	xr_vector<STasEdGhost>& ghosts	= TasEdPhysGhosts();
	if (ph_world)
	{
		CPHObject* actor	= TasEdWorldActorObject();
		for (u32 i = 0; i < s_order.size(); ++i)
		{
			CPHObject* obj	= 0;
			if (s_order[i].kind == eOrderActor)
				obj		= actor;
			for (u32 k = 0; !obj && s_order[i].kind == eOrderJoined && k < joined.size(); ++k)
				if (joined[k].id == s_order[i].key)
					obj	= joined[k].ph;
			for (u32 k = 0; !obj && s_order[i].kind == eOrderGhost && k < ghosts.size(); ++k)
				if (ghosts[k].serial == s_order[i].key && ghosts[k].shell)
					obj	= dynamic_cast<CPHShell*>(ghosts[k].shell);
			if (!obj || !obj->is_active() || obj->IsFreezed())
				continue;
			ph_world->RemoveObject	(PH_OBJECT_I(obj));
			ph_world->AddObject		(obj);
		}
	}
	for (u32 i = 0; i < joined.size(); ++i)
		if (joined[i].shell && joined[i].shell->isActive())
			joined[i].ph->spatial_move	();
	for (u32 i = 0; i < ghosts.size(); ++i)
		if (ghosts[i].shell && ghosts[i].shell->isActive())
			dynamic_cast<CPHShell*>(ghosts[i].shell)->spatial_move	();
	for (u32 i = 0; i < s_left.size(); ++i)
	{
		CPHShell* shell	= shell_of(s_left[i]);
		if (shell && shell->isActive())
			shell->spatial_move	();
	}
	for (u32 i = 0; i < s_dirty.size(); ++i)
		s_dirty[i].first->m_flags.set	(CPHObject::st_dirty, s_dirty[i].second ? TRUE : FALSE);
	TasEdPhysVisualUpdate	();
	for (u32 i = 0; i < s_left.size(); ++i)
	{
		CGameObject* object	= object_by_id(s_left[i]);
		CPHShell* shell	= shell_of(s_left[i]);
		if (object && shell && shell->isActive())
			shell->InterpolateGlobalTransform	(&object->XFORM());
	}
	// The bones of the joined ragdolls and of the ragdolls the restore put back to their baselines, from their shells
	// (design 2026-12-01-tas-corpse-ragdoll-prediction, 7), with their pick boxes.
	TasEdPhysRagdollBonesAll	();
	for (u32 i = 0; i < s_left.size(); ++i)
	{
		CPHShell* shell	= shell_of(s_left[i]);
		if (shell && shell->isActive() && TasEdPhysIsDeadRagdoll(shell))
			TasEdPhysRagdollBones	(s_left[i]);
	}
	s_order.clear		();
	s_dirty.clear		();
	s_left.clear		();
}

// A shell's state as savestate bytes (a join's baseline, design 4.1), and back: checked against the live shell first,
// nothing written when it does not fit. A restore outside a checkpoint's (the blast's Hold/Release put-back of a foreign
// shell, TasEdBlast.cpp) leaves its dirty flag as the spatial move left it, and its (object, dirty) entry stays in s_dirty
// until the next checkpoint restore clears it (review round 3: harmless, the entry is only read by a checkpoint's finish).
void StateCaptureShell(CPHShell& shell, xr_vector<u8>& out)
{
	out.clear			();
	CStateIO io			(eModeCapture, &out, 0, 0, 0, 0);
	io.BeginChunk		("baseline", false);
	SStateAccess::PhysShell(io, &shell);
}

// StateCaptureShell's bytes, and in flag_offsets one offset per physics element: where that element's
// CBaseDisableData::m_disabled byte lies in out (the start check's S, plan 2026-12-05, section 10).
void StateCaptureShellFlags(CPHShell& shell, xr_vector<u8>& out, xr_vector<u32>& flag_offsets)
{
	out.clear			();
	flag_offsets.clear	();
	CStateIO io			(eModeCapture, &out, 0, 0, 0, 0);
	io.SetMarks			(&flag_offsets);
	io.BeginChunk		("baseline", false);
	SStateAccess::PhysShell(io, &shell);
}

void StatePhysPoolClear()
{
	for (u32 i = 0; i < (u32)s_pool.size(); ++i)
		xr_delete		(s_pool[i]);
	s_pool.clear		();
}

bool StateCheckShell(CPHShell& shell, const xr_vector<u8>& in)
{
	if (in.empty())
		return false;
	CStateIO check		(eModeCheck, 0, &in.front(), (u32)in.size(), 0, 0);
	check.BeginChunk	("baseline", false);
	SStateAccess::PhysShell(check, &shell);
	return !check.Broken() && !check.Remaining();
}

bool StateRestoreShell(CPHShell& shell, const xr_vector<u8>& in)
{
	if (in.empty())
		return false;
	{
		CStateIO check	(eModeCheck, 0, &in.front(), (u32)in.size(), 0, 0);
		check.BeginChunk("baseline", false);
		SStateAccess::PhysShell(check, &shell);
		if (check.Broken() || check.Remaining())
		{
			Msg			("[tas_editor] phys error: a baseline does not fit its shell (%s)", check.Broken() ? check.Difference() : "size");
			return false;
		}
	}
	CStateIO io			(eModeRestore, 0, &in.front(), (u32)in.size(), 0, 0);
	io.BeginChunk		("baseline", false);
	SStateAccess::PhysShell(io, &shell);
	return !io.Broken();
}

}
