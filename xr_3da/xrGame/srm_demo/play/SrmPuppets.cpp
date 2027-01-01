// The puppets of an open demo (SrmPuppets.h, design 2026-12-14-srm-demos, G.5). Part of SrmGameUnitPlay.cpp.

#include "SrmPuppets.h"
#include "SrmSession.h"
#include "../../game_object_space.h"
#include "../../../render.h"
#include "../../../SkeletonMotions.h"

ENGINE_API extern float psHUD_FOV;

// HUDManager.cpp: draws the first person model of a demo in place of the game's. NULL without one.
extern void (*g_srm_hud_draw)(u32 pass);

// The friend of CKinematics and CKinematicsAnimated (D.2 row 31): the only code of the player that touches their private
// parts.
struct SSrmSkelAccess
{
	// The model is posed for the engine's present time: CalculateBones and UpdateTracks then do nothing more in this picture.
	static void	Stamp	(CKinematics* K, CKinematicsAnimated* A)
	{
		K->UCalc_Time			= Device.dwTimeGlobal;
		if (A)	A->Update_LastTime	= Device.dwTimeGlobal;
	}
	static void	Calculate	(CKinematics* K, CKinematicsAnimated* A)
	{
		if (A)	A->Update_LastTime	= Device.dwTimeGlobal;	// the blends are of this time already
		K->UCalc_Time			= Device.dwTimeGlobal - 1;	// any other time
		K->UCalc_Visibox		= 0x7FFFFFFE;				// the box is computed now
		K->CalculateBones		(TRUE);
	}
	static bool	HasMotions	(CKinematicsAnimated* A)
	{
		for (u32 i = 0; A->m_Partition && i < A->m_Motions.size(); ++i)
			if (A->m_Motions[i].motions.motion_defs()->size() && A->m_Motions[i].bone_motions.size() >= A->bones->size())
				return true;
		return false;
	}
	static bool	Drawn	(CKinematics* K)	{ return K->UCalc_Time == Device.dwTimeGlobal; }
	// The bones of a mask, as a function of the mask alone. The engine's parts are not: its sorting of the drawn meshes passes
	// over some (Visibility_Update), and a bone that is shown under a hidden one is never calculated and keeps its last
	// matrix. In the game that is the nothing of the time when both were hidden (the grenade of a launcher that is not
	// fitted): so it is here.
	static void	SetMask	(CKinematics* K, u64 mask)
	{
		K->children.insert		(K->children.end(), K->children_invisible.begin(), K->children_invisible.end());
		K->children_invisible.clear();
		K->LL_SetBonesVisible	(mask);
		const u64 reached		= Reached(K, (*K->bones)[K->LL_GetBoneRoot()]);
		for (u16 b = 0; b < K->LL_BoneCount(); ++b)
		{
			if (!K->LL_GetBoneVisible(b) || reached & (u64(1) << b))
				continue;
			CBoneInstance& I	= K->LL_GetBoneInstance(b);
			I.mTransform.scale	(0.f, 0.f, 0.f);
			I.mRenderTransform.mul_43(I.mTransform, ToBone(K, b));
		}
	}
	static const Fmatrix&	ToBone	(CKinematics* K, u32 bone)	{ return (*K->bones)[bone]->m2b_transform; }
	static u32	SetBlends	(CKinematicsAnimated* A, const srmd::SBlendState* list, u32 count);		// those that were dropped

private:
	static u64	Reached		(CKinematics* K, CBoneData* bone)
	{
		if (!K->LL_GetBoneVisible(bone->GetSelfID()))
			return 0;
		u64 bones = u64(1) << bone->GetSelfID();
		for (u32 i = 0; i < bone->children.size(); ++i)
			bones |= Reached(K, bone->children[i]);
		return bones;
	}
	static void	FxStart		(CBoneData* bone, CBlendInstance* instances, CBlend* B)
	{
		instances[bone->GetSelfID()].blend_add(B);
		for (u32 i = 0; i < bone->children.size(); ++i)
			FxStart(bone->children[i], instances, B);
	}
};

// Bone_Motion_Start_IM and Bone_Motion_Start of the engine, for a list that is complete.
u32 SSrmSkelAccess::SetBlends(CKinematicsAnimated* A, const srmd::SBlendState* list, u32 count)
{
	const u32 bones = A->bones->size();
	for (u32 p = 0; p < MAX_PARTS; ++p)
		A->blend_cycles[p].clear();
	A->blend_fx.clear();
	for (u32 b = 0; b < bones; ++b)
		A->blend_instances[b].Blend.clear();
	for (u32 k = 0; k < A->blend_pool.size(); ++k)
		A->blend_pool[k].blend = CBlend::eFREE_SLOT;
	u32 used = 0, dropped = 0;
	for (u32 i = 0; i < count; ++i)
	{
		const srmd::SBlendState& b = list[i];
		const bool fx = b.kind == srmd::BLK_FX;
		MotionID id;
		id.val = u16(b.motion);
		bool good = b.motion < 0xffff && used < A->blend_pool.size() && A->m_Partition && id.slot < A->m_Motions.size() &&
			b.bone_or_part < (fx ? bones : u32(MAX_PARTS)) && b.time_current > -1e6f && b.time_current < 1e6f;
		if (good)
		{
			CKinematicsAnimated::SMotionsSlot& slot = A->m_Motions[id.slot];
			good = id.idx < slot.motions.motion_defs()->size() && slot.bone_motions.size() >= bones;
			for (u32 k = 0; good && k < bones; ++k)
				good = slot.bone_motions[k] && id.idx < slot.bone_motions[k]->size();
		}
		BlendSVec* const to = !good ? NULL : fx ? &A->blend_fx : &A->blend_cycles[b.bone_or_part];
		if (!to || to->size() >= MAX_BLENDED)
		{
			++dropped;
			continue;
		}
		CBlend& B		= A->blend_pool[used++];
		ZeroMemory		(&B, sizeof(B));
		B.blendAmount	= b.amount;
		B.timeCurrent	= b.time_current;
		B.timeTotal		= b.time_total;
		B.motionID		= id;
		B.bone_or_part	= b.bone_or_part;
		B.blend			= CBlend::ECurvature(b.state);
		B.blendAccrue	= b.accrue;
		B.blendFalloff	= b.falloff;
		B.blendPower	= b.power;
		B.speed			= b.speed;
		B.playing		= b.flags & srmd::BLF_PLAYING ? TRUE : FALSE;
		B.stop_at_end	= b.flags & srmd::BLF_STOP_AT_END ? TRUE : FALSE;
		to->push_back	(&B);
		if (fx)
			FxStart		((*A->bones)[b.bone_or_part], A->blend_instances, &B);
		else
		{
			const CPartDef& part = A->m_Partition->part(b.bone_or_part);
			for (u32 k = 0; k < part.bones.size(); ++k)
				if (part.bones[k] < bones)
					A->blend_instances[part.bones[k]].blend_add(&B);
		}
	}
	return dropped;
}

namespace srmd { namespace play {

namespace puppet_detail {

void Matrix(const float rot[4], const float pos[3], Fmatrix& out)
{
	Fquaternion q;
	q.set		(rot[3], rot[0], rot[1], rot[2]);	// w first
	out.rotation(q);
	out.c.set	(pos[0], pos[1], pos[2]);
}

void Matrix12(const float* f, Fmatrix& out)
{
	out.identity();
	out.i.set(f[0], f[1], f[2]);
	out.j.set(f[3], f[4], f[5]);
	out.k.set(f[6], f[7], f[8]);
	out.c.set(f[9], f[10], f[11]);
}

IRender_Visual* Create(u32 dict)
{
	u32 kind = 0;
	LPCSTR name = Session().Reader().DictString(dict, &kind);
	if (kind != DK_VISUAL || !CSrmSession::VisualExists(name))
		name = SRM_MISSING_NAME;			// the preload told it
	return ::Render->model_Create(name);
}

u64 NowUs()
{
	static LARGE_INTEGER frequency = { 0 };
	if (!frequency.QuadPart)
		QueryPerformanceFrequency(&frequency);
	LARGE_INTEGER t;
	QueryPerformanceCounter(&t);
	return u64(t.QuadPart / frequency.QuadPart) * 1000000 + u64(t.QuadPart % frequency.QuadPart) * 1000000 / frequency.QuadPart;
}

}	// namespace puppet_detail

// -------------------------------------------------------------------------------------------------
// The skeleton
// -------------------------------------------------------------------------------------------------

u32 CPuppetSkeleton::s_dropped = 0;

void CPuppetSkeleton::Attach(IRender_Visual* visual)
{
	m_visual	= visual;
	m_posed		= false;
	m_spins		= m_bones = 0;				// model_Create gives bones without callbacks
}

void CPuppetSkeleton::OnSpin(CBoneInstance* B)
{
	const SMatrix& s	= *(const SMatrix*)B->Callback_Param;
	const Fvector c		= B->mTransform.c;
	if (s.right)
		B->mTransform.mulB_43(s.m);
	else
		B->mTransform.mulA_43(s.m);
	B->mTransform.c		= c;
}

void CPuppetSkeleton::OnBone(CBoneInstance* B)
{
	B->mTransform		= ((const SMatrix*)B->Callback_Param)->m;
}

void CPuppetSkeleton::Pose(const SPoseInput& in)
{
	using namespace puppet_detail;
	CKinematics* const K			= PKinematics(m_visual);
	if (!K)
		return;								// the grey box, and a thing without bones
	CKinematicsAnimated* const A	= PKinematicsAnimated(m_visual);
	if (m_posed && in.mask == m_last.mask && in.has_mask == m_last.has_mask && in.root == m_last.root &&
		in.blends == m_last.blends && in.spins == m_last.spins && in.bones == m_last.bones &&
		!memcmp(in.blend, m_last.blend, in.blends * sizeof(in.blend[0])) &&
		!memcmp(in.spin, m_last.spin, in.spins * sizeof(in.spin[0])) && !memcmp(in.bone, m_last.bone, in.bones * sizeof(in.bone[0])))
	{
		SSrmSkelAccess::Stamp(K, A);
		return;
	}

	const u32 count = K->LL_BoneCount();
	for (u32 i = 0; i < m_spins; ++i)
		K->LL_GetBoneInstance(m_spin_at[i]).reset_callback();
	for (u32 i = 0; i < m_bones; ++i)
		K->LL_GetBoneInstance(m_bone_at[i]).reset_callback();
	m_spins = m_bones = 0;
	for (u32 i = 0; i < in.spins; ++i)
	{
		if (in.spin[i].bone >= count)
		{
			++s_dropped;
			continue;
		}
		static const float none[3] = { 0.f, 0.f, 0.f };
		SMatrix& s		= m_spin[m_spins];
		Matrix			(in.spin[i].rot, none, s.m);
		s.right			= in.spin[i].side;
		K->LL_GetBoneInstance(u16(in.spin[i].bone)).set_callback(bctCustom, OnSpin, &s, FALSE);
		m_spin_at[m_spins++] = u8(in.spin[i].bone);
	}
	// An animated model whose file of motions is not installed, or is another one, has nothing to play: its bind pose.
	const u32 refused	= A ? SSrmSkelAccess::SetBlends(A, in.blend, in.blends) : 0;
	s_dropped			+= refused;
	const bool bind		= A && (!SSrmSkelAccess::HasMotions(A) || (in.blends && refused == in.blends));
	if ((in.bones || bind) && m_bone.empty())
		m_bone.resize	(kMaxBones);
	for (u32 i = 0; i < in.bones; ++i)
	{
		if (in.bone[i].bone >= count)
		{
			++s_dropped;
			continue;
		}
		SMatrix& s		= m_bone[m_bones];
		Matrix			(in.bone[i].rot, in.bone[i].pos, s.m);
		K->LL_GetBoneInstance(in.bone[i].bone).set_callback(bctCustom, OnBone, &s, TRUE);
		m_bone_at[m_bones++] = in.bone[i].bone;
	}
	for (u32 i = 0; bind && !in.bones && i < count && i < kMaxBones; ++i)
	{
		SMatrix& s		= m_bone[m_bones];
		s.m.invert		(SSrmSkelAccess::ToBone(K, i));
		K->LL_GetBoneInstance(u16(i)).set_callback(bctCustom, OnBone, &s, TRUE);
		m_bone_at[m_bones++] = u8(i);
	}
	// The pool hands a model out with the root and the mask of its last user. Without a mask all bones are shown.
	if (in.root != u32(-1) && in.root < count)
		K->LL_SetBoneRoot(u16(in.root));
	const u64 mask		= in.has_mask ? in.mask : ~u64(0);
	if (!m_posed || m_last.root != in.root || mask != (m_last.has_mask ? m_last.mask : ~u64(0)))
		SSrmSkelAccess::SetMask(K, mask);
	SSrmSkelAccess::Calculate(K, A);
	m_last				= in;
	m_posed				= true;
}

// -------------------------------------------------------------------------------------------------
// One puppet
// -------------------------------------------------------------------------------------------------

CSrmPuppet::CSrmPuppet(u32 id, u32 visual_dict, u32 cls, u32 flags, IRender_Visual* visual)
	: ISpatial(g_SpatialSpace), m_id(id), m_visual_dict(visual_dict), m_class(cls), m_flags(flags), m_parent(0), m_shown(false), m_lit(false)
{
	spatial.type		|= STYPE_RENDERABLE;
	renderable.visual	= visual;			// ~IRenderable gives it back
	m_skeleton.Attach	(visual);
}

void CSrmPuppet::renderable_Render()
{
	::Render->set_Transform	(&renderable.xform);
	::Render->add_Visual	(renderable.visual);
	for (u32 i = 0; i < m_children.size(); ++i)
		m_children[i]->renderable_Render();
}

void CSrmPuppet::Place()
{
	const Fsphere& s	= renderable.visual->vis.sphere;
	Fvector P;
	renderable.xform.transform_tiny(P, s.P);
	// A model without one visible bone has no box, and a hostile demo may give any numbers.
	if (!_valid(P) || !_valid(s.R) || !(s.R >= 0.f) || s.R > 1000.f || P.square_magnitude() > 1e10f)
	{
		m_shown			= false;
		return;
	}
	const Fvector& old	= spatial.sphere.P;
	if (P.x == old.x && P.y == old.y && P.z == old.z && s.R == spatial.sphere.R)
		return;
	spatial.sphere.P	= P;
	spatial.sphere.R	= s.R;
	spatial.type		|= STYPEFLAG_INVALIDSECTOR;		// also while it is not in the database (R1 asks for the sector)
	spatial_move		();
}

void CSrmPuppet::InWorld(bool on)
{
	if (on && !spatial.node_ptr)
		spatial_register	();
	else if (!on && spatial.node_ptr)
		spatial_unregister	();
}

// -------------------------------------------------------------------------------------------------
// The scene
// -------------------------------------------------------------------------------------------------

CPuppetScene& Puppets()
{
	static CPuppetScene s_scene;
	return s_scene;
}

CPuppetScene::CPuppetScene() : m_actor(NULL), m_first_person(false), m_shown(0), m_last_us(0), m_pose_us(0), m_light_us(0),
	m_hud(NULL), m_hud_dict(0), m_hud_shown(false), m_hud_fov(-1.f)
{
}

CSrmPuppet* CPuppetScene::Find(u32 id) const
{
	u32 lo = 0, hi = m_list.size();
	while (lo < hi)
	{
		const u32 mid = (lo + hi) / 2;
		if (m_list[mid]->m_id < id)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo < m_list.size() && m_list[lo]->m_id == id ? m_list[lo] : NULL;
}

void CPuppetScene::Sync(const SSrmInterval* iv, u64 t_us)
{
	if (!iv)
	{
		Clear();
		return;
	}
	// Both lists rise by id. A puppet with another model (an outfit) is another puppet.
	m_next.clear();
	u32 old = 0;
	for (u32 i = 0; i < iv->puppets; ++i)
	{
		const SSrmPuppetTrack& p = iv->puppet[i];
		while (old < m_list.size() && m_list[old]->m_id < p.id)
			xr_delete(m_list[old++]);
		CSrmPuppet* have = old < m_list.size() && m_list[old]->m_id == p.id ? m_list[old++] : NULL;
		const bool live = Live(p.t0_us, p.t1_us, t_us);
		const u32 visual = live ? VisualAt(*iv, p, t_us) : 0;
		if (have && (!live || have->m_visual_dict != visual || have->m_flags != p.flags))
			xr_delete(have);
		if (live && !have)
			have = xr_new<CSrmPuppet>(p.id, visual, p.cls, p.flags, puppet_detail::Create(visual));
		if (have)
			m_next.push_back(have);
	}
	while (old < m_list.size())
		xr_delete(m_list[old++]);
	m_list.swap(m_next);
	m_next.clear();
	m_actor = NULL;							// Show finds him; nothing draws before it
	g_srm_view_object = NULL;
	SyncHud(*iv, t_us);
	g_srm_hud_draw = OnHudDraw;
}

void CPuppetScene::Clear()
{
	g_srm_hud_draw		= NULL;
	g_srm_view_object	= NULL;
	for (u32 i = 0; i < m_list.size(); ++i)
		xr_delete(m_list[i]);
	m_list.clear	();
	m_actor			= NULL;
	m_shown			= 0;
	DropHud			();
	if (m_hud_fov >= 0.f)
		psHUD_FOV	= m_hud_fov;
	m_hud_fov		= -1.f;
}

// The matrix of a puppet that hangs on another one, whose bones are done.
void CPuppetScene::PlaceChild(CSrmPuppet& p, const SAttachment& a)
{
	CSrmPuppet* const parent	= Find(a.parent);
	p.m_parent					= a.parent;
	if (!parent || !parent->m_shown || parent == &p)
		return;
	CKinematics* const K		= PKinematics(parent->renderable.visual);
	Fmatrix offset, at;
	puppet_detail::Matrix12		(a.offset, offset);
	if (!K)
		at						= parent->renderable.xform;		// a grey box holds its weapon at its middle
	else if (a.mode == ATT_BONE)
	{
		if (a.bones[0] >= K->LL_BoneCount())
			return;
		at.mul_43				(parent->renderable.xform, K->LL_GetTransform(a.bones[0]));
	}
	else
	{
		// CWeapon::UpdateXForm (Weapon.cpp) and CMissile's.
		if (a.bones[0] >= K->LL_BoneCount() || a.bones[1] >= K->LL_BoneCount())
			return;
		const Fmatrix& mR		= K->LL_GetTransform(a.bones[0]);
		const Fmatrix& mL		= K->LL_GetTransform(a.bones[1]);
		Fvector R, D, N;
		D.sub					(mL.c, mR.c);
		if (fis_zero(D.magnitude()))
		{
			at.set				(parent->renderable.xform);
			at.c.set			(mR.c);
		}
		else
		{
			D.normalize			();
			R.crossproduct		(mR.j, D);
			N.crossproduct		(D, R);
			N.normalize			();
			at.set				(R, N, D, mR.c);
			at.mulA_43			(parent->renderable.xform);
		}
	}
	p.renderable.xform.mul_43	(at, offset);
	p.m_shown					= true;
}

void CPuppetScene::Input(const SSrmInterval& iv, const SSrmPuppetTrack& track, u64 t_us, s64 global_us, SPoseInput& in)
{
	const SSrmPuppetEvent* e = EventAt(iv, track, SPE_MASK, t_us);
	in.has_mask		= e && e->index < iv.masks ? 1 : 0;
	in.mask			= in.has_mask ? iv.mask[e->index] : 0;
	e				= EventAt(iv, track, SPE_POSE, t_us);
	const SSrmPose none = { POF_ANIMATED | POF_PHYSICS, u32(-1) };
	const SSrmPose& pose = e && e->index < iv.poses ? iv.pose[e->index] : none;
	in.root			= pose.root_bone;
	in.blends		= pose.flags & POF_ANIMATED ? BlendsAt(iv, track.blend_first, track.blend_count, global_us, in.blend) : 0;
	in.spins		= SpinsAt(iv, track, t_us, in.spin);
	in.bones		= pose.flags & POF_PHYSICS ? BonesAt(iv, track, t_us, in.bone) : 0;
}

void CPuppetScene::Show(const SSrmInterval* iv, u64 t_us, s64 global_us, const Fvector* camera, const Fvector* hud_shift)
{
	using namespace puppet_detail;
	if (!iv)
		return;
	const u64 begin	= NowUs();
	const CRandom saved = ::Random;			// the model's box draws from it, and the puppets may not change the rain
	for (u32 i = 0; i < m_list.size(); ++i)
	{
		m_list[i]->m_children.clear();
		m_list[i]->m_shown = false;
	}
	m_actor			= NULL;
	m_shown			= 0;
	u32 at			= 0;
	for (u32 i = 0; i < iv->puppets; ++i)	// a parent stands before its children
	{
		const SSrmPuppetTrack& track = iv->puppet[i];
		while (at < m_list.size() && m_list[at]->m_id < track.id)
			++at;
		if (at >= m_list.size() || m_list[at]->m_id != track.id || !Live(track.t0_us, track.t1_us, t_us))
			continue;
		CSrmPuppet& p = *m_list[at];
		p.m_parent = 0;
		const SSrmPuppetEvent* const attach = EventAt(*iv, track, SPE_ATTACH, t_us);
		const SAttachment* const a = attach && attach->index < iv->attaches ? iv->attach + attach->index : NULL;
		if (a && a->parent && a->mode != ATT_NONE)
			PlaceChild(p, *a);
		else
		{
			float pos[3], rot[4];
			const SSrmXSample* const x = iv->x + track.x_first;
			if (track.x_count && x->t_us <= t_us && PuppetAt(*iv, track, t_us, pos, rot))
			{
				Matrix(rot, pos, p.renderable.xform);
				p.m_shown = true;
			}
		}
		if (!p.m_shown)
			continue;

		Input			(*iv, track, t_us, global_us, m_input);
		p.m_skeleton.Pose(m_input);
		p.Place			();
		if (!p.m_shown)
			continue;
		if (p.m_parent)
			Find(p.m_parent)->m_children.push_back(&p);		// PlaceChild found him
		++m_shown;
		if (p.m_flags & PUF_ACTOR)
			m_actor		= &p;
	}
	::Random		= saved;

	// The recorded camera at the eyes of the body: first person. Behind him, or where he died: his body is seen.
	m_first_person	= false;
	if (camera && m_actor && m_actor->m_shown)
	{
		const Fvector& c	= m_actor->renderable.xform.c;
		m_first_person		= _sqr(camera->x - c.x) + _sqr(camera->z - c.z) < 1.f && _abs(camera->y - c.y) < 2.5f;
	}
	for (u32 i = 0; i < m_list.size(); ++i)
	{
		CSrmPuppet& p = *m_list[i];
		p.InWorld(p.m_shown && !p.m_parent && !(m_first_person && &p == m_actor));
	}
	ShowHud			(*iv, t_us, global_us, hud_shift);
	g_srm_view_object = m_first_person ? m_actor : NULL;
	const u64 posed	= NowUs();
	m_pose_us		= u32(posed - begin);

	// Light (G.5): all of it at once for what appeared, and after a jump for what is in front of the camera. Between
	// that the renderer follows it as in the game.
	const bool jump	= t_us > m_last_us + 500000 || t_us + 500000 < m_last_us;
	m_last_us		= t_us;
	bool lit		= false;
	for (u32 i = 0; i < m_list.size(); ++i)
	{
		CSrmPuppet& p = *m_list[i];
		if (!p.m_shown || p.m_parent)
		{
			p.m_lit	= false;
			continue;
		}
		Fvector d;
		d.sub		(p.spatial.sphere.P, Device.vCameraPosition);
		if (p.m_lit && !(jump && (&p == m_actor || d.dotproduct(Device.vCameraDirection) > -p.spatial.sphere.R)))
			continue;
		::Render->srm_light_update(&p);
		p.m_lit		= lit = true;
	}
	if (lit)
		m_light_us	= u32(NowUs() - posed);
}

// -------------------------------------------------------------------------------------------------
// The first person model
// -------------------------------------------------------------------------------------------------

void CPuppetScene::DropHud()
{
	if (m_hud)
		::Render->model_Delete(m_hud);
	m_hud			= NULL;
	m_hud_dict		= 0;
	m_hud_shown		= false;
}

void CPuppetScene::SyncHud(const SSrmInterval& iv, u64 t_us)
{
	const SSrmHudSet* const set = HudSetAt(iv, t_us);
	const u32 dict	= set && set->flags & HUF_EXISTS ? set->visual : 0;
	if (dict == m_hud_dict)
		return;
	DropHud			();
	m_hud_dict		= dict;
	u32 kind		= 0;
	LPCSTR name		= dict ? Session().Reader().DictString(dict, &kind) : NULL;
	if (kind != DK_VISUAL || !CSrmSession::VisualExists(name))
		return;								// no grey box before the eyes
	m_hud			= ::Render->model_Create(name);
	m_hud_skeleton.Attach(m_hud);
}

void CPuppetScene::ShowHud(const SSrmInterval& iv, u64 t_us, s64 global_us, const Fvector* shift)
{
	m_hud_shown		= false;
	const SSrmHudSet* const set = HudSetAt(iv, t_us);
	if (!set)
		return;
	if (m_hud_fov < 0.f)
		m_hud_fov	= psHUD_FOV;
	if (set->hud_fov >= 0.05f && set->hud_fov <= 2.f)
		psHUD_FOV	= set->hud_fov;
	float pos[3], rot[4];
	if (!m_hud || !m_first_person || !(set->flags & HUF_DRAWN) || !HudMoveAt(iv, t_us, pos, rot))
		return;
	puppet_detail::Matrix(rot, pos, m_hud_relative);
	if (shift)
		m_hud_relative.c.add(*shift);

	SPoseInput& in	= m_input;
	in.has_mask		= 1;
	in.mask			= set->bone_mask;
	in.root			= u32(-1);
	in.spins		= in.bones = 0;
	if (!HudBlendsAt(iv, t_us, global_us, in.blend, in.blends))
		return;
	const CRandom saved = ::Random;
	m_hud_skeleton.Pose(in);
	::Random		= saved;
	m_hud_shown		= true;
}

void CPuppetScene::OnHudDraw(u32 pass)
{
	Puppets().DrawHud(pass);
}

void CPuppetScene::DrawHud(u32 pass)
{
	if (!m_first_person || !m_actor)
		return;
	if (!pass)
	{
		// R1: the shadow of the body that is not seen, as CHUDManager::Render_First; without what hangs on him, as
		// CActor::renderable_Render leaves it out in this view.
		::Render->set_Invisible	(TRUE);
		::Render->set_Object	(m_actor);
		::Render->set_Transform	(&m_actor->renderable.xform);
		::Render->add_Visual	(m_actor->renderable.visual);
		::Render->set_Invisible	(FALSE);
		return;
	}
	if (!m_hud_shown)
		return;
	Fmatrix camera;
	camera.invert			(Device.mView);
	m_hud_matrix.mul_43		(camera, m_hud_relative);
	::Render->set_HUD		(TRUE);
	::Render->set_Object	(m_actor);		// it gives the light
	::Render->set_Transform	(&m_hud_matrix);
	::Render->add_Visual	(m_hud);
	::Render->set_HUD		(FALSE);
}

}}
