#include "stdafx.h"
#include "missile.h"
#include "WeaponHUD.h"
#include "PhysicsShell.h"
#include "actor.h"
#include "../CameraBase.h"
#include "xrserver_objects_alife.h"
#include "ActorEffector.h"
#include "level.h"
#include "xr_level_controller.h"
#include "../skeletoncustom.h"
#include "ai_object_location.h"
#include "ExtendedGeom.h"
#include "MathUtils.h"
#include "characterphysicssupport.h"
#include "inventory.h"
#ifdef DEBUG
#	include "phdebug.h"
#endif
#include "grenade.h"
#include "bolt.h"
#include "PHWorld.h"
#include "PhysicsCommon.h"
#include "GameMtlLib.h"
#include "../TASEditorHost.h"
#include "tas_editor/TasEdWorld.h"
#include "tas_editor/TasEdPhysics.h"
#include "../TASLockstep.h"
#include "TasFrozenWindows.h"
#include "TasEventLog.h"


#define PLAYING_ANIM_TIME 10000

#include "ui/UIProgressShape.h"
#include "ui/UIXmlInit.h"

CUIProgressShape* g_MissileForceShape = NULL;

void create_force_progress()
{
	VERIFY							(!g_MissileForceShape);
	CUIXml uiXml;
	bool xml_result					= uiXml.Init(CONFIG_PATH, UI_PATH, "grenade.xml");
	R_ASSERT3						(xml_result, "xml file not found", "grenade.xml");

	CUIXmlInit xml_init;
	g_MissileForceShape				= xr_new<CUIProgressShape>();
	xml_init.InitProgressShape		(uiXml, "progress", 0, g_MissileForceShape);
}

CMissile::CMissile(void) 
{
}

CMissile::~CMissile(void) 
{
	HUD_SOUND::DestroySound(sndPlaying);
}

void CMissile::reinit		()
{
	inherited::reinit	();
	m_throw				= false;
	m_constpower = false;
	m_fThrowForce		= 0;
	m_dwDestroyTime		= 0xffffffff;
	m_bPending			= false;
	m_fake_missile		= NULL;
	SetHUDmode			(FALSE);
	SetState			( MS_HIDDEN );
}

void CMissile::Load(LPCSTR section) 
{
	inherited::Load		(section);

	m_fMinForce			= pSettings->r_float(section,"force_min");
	m_fConstForce		= pSettings->r_float(section,"force_const");
	m_fMaxForce			= pSettings->r_float(section,"force_max");
	m_fForceGrowSpeed	= pSettings->r_float(section,"force_grow_speed");

	m_dwDestroyTimeMax	= pSettings->r_u32(section,"destroy_time");
	
	m_vThrowPoint		= pSettings->r_fvector3(section,"throw_point");
	m_vThrowDir			= pSettings->r_fvector3(section,"throw_dir");
	m_vHudThrowPoint	= pSettings->r_fvector3(*hud_sect,"throw_point");
	m_vHudThrowDir		= pSettings->r_fvector3(*hud_sect,"throw_dir");

	//загрузить анимации HUD-а
	m_sAnimShow			= pSettings->r_string(*hud_sect, "anim_show");
	m_sAnimHide			= pSettings->r_string(*hud_sect, "anim_hide");
	m_sAnimIdle			= pSettings->r_string(*hud_sect, "anim_idle");
	m_sAnimPlaying		= pSettings->r_string(*hud_sect, "anim_playing");
	m_sAnimThrowBegin	= pSettings->r_string(*hud_sect, "anim_throw_begin");
	m_sAnimThrowIdle	= pSettings->r_string(*hud_sect, "anim_throw_idle");
	m_sAnimThrowAct		= pSettings->r_string(*hud_sect, "anim_throw_act");
	m_sAnimThrowEnd		= pSettings->r_string(*hud_sect, "anim_throw_end");

	if(pSettings->line_exist(section,"snd_playing"))
		HUD_SOUND::LoadSound(section,"snd_playing",sndPlaying);

	m_ef_weapon_type	= READ_IF_EXISTS(pSettings,r_u32,section,"ef_weapon_type",u32(-1));
}

BOOL CMissile::net_Spawn(CSE_Abstract* DC) 
{
	BOOL l_res = inherited::net_Spawn(DC);

	dwXF_Frame					= 0xffffffff;

	m_throw_direction.set(0.0f, 1.0f, 0.0f);
	m_throw_matrix.identity();

	return l_res;
}

// TAS event log (design 2026-12-08-tas-grenade-prediction, N15): the evidence lines of the fake missiles of the actor's own
// grenades, so that the live timeline compares line by line with the frozen world's virtual fake and ghost. Pure reads of
// the game; the table of thrown fakes (the fake's id and the script tick of its throw) is the log's own.
namespace
{
	struct STasNadeThrow { bool used; u16 fake; int st; };
	STasNadeThrow	s_tas_nade_throws[16];
	u32				s_tas_nade_next		= 0;

	int tas_nade_throw_slot(u16 fake)
	{
		for (u32 i = 0; i < sizeof(s_tas_nade_throws) / sizeof(s_tas_nade_throws[0]); ++i)
			if (s_tas_nade_throws[i].used && s_tas_nade_throws[i].fake == fake)
				return (int)i;
		return -1;
	}

	void tas_nade_note_throw(u16 fake, int st)
	{
		int slot		= tas_nade_throw_slot(fake);
		if (slot < 0)
		{
			slot		= (int)(s_tas_nade_next++ % (sizeof(s_tas_nade_throws) / sizeof(s_tas_nade_throws[0])));
			s_tas_nade_throws[slot].used	= true;
			s_tas_nade_throws[slot].fake	= fake;
		}
		s_tas_nade_throws[slot].st			= st;
	}

	// 'nade sched' of a scheduled update of the fake: in the hand (its parent is the actor's grenade) or in flight after the
	// actor's throw until its fuse fires. Inside its own update the item is not in the scheduler's list: the clock and the
	// interval recomputed from shedule_Scale() as the scheduler computed it before the call.
	void tas_nade_sched(CMissile& m)
	{
		const bool hand		= smart_cast<CMissile*>(m.H_Parent()) && m.H_Root() == g_actor;
		if (!hand && (m.H_Parent() || m.destroy_time() == 0xffffffff || tas_nade_throw_slot(m.ID()) < 0))
			return;
		const float scale	= m.shedule_Scale();
		u32 interval		= 30 + iFloor(float(1000 - 30) * scale);
		clamp				(interval, u32(30), u32(1000));
		const u32 now		= Device.dwTimeGlobal;
		TasEventNadeSched	(now, now + interval, Device.vCameraPosition.distance_to(m.Position()), hand);
	}

	// 'nade item' (design 2026-12-11-tas-cnpp-pipe-climb, A1): the held grenade item's scheduled update. Read before the
	// inherited update: the place, the last record, the camera distance, the interval (as tas_nade_sched computes it), the
	// active item, processing, the HUD mode, the frames since UpdateXForm; after it: the place again.
	struct STasNadeItemRead { u32 due; u32 next; float d; bool act; bool proc; bool hud; int xf; bool rec_valid; Fvector rec; Fvector before; };
	STasNadeItemRead s_tas_nade_item;

	void tas_nade_item_before(CMissile& m, u32 xf_frame, bool hud)
	{
		STasNadeItemRead& r	= s_tas_nade_item;
		const float scale	= m.shedule_Scale();
		u32 interval		= 30 + iFloor(float(1000 - 30) * scale);
		clamp				(interval, u32(30), u32(1000));
		r.due				= Device.dwTimeGlobal;
		r.next				= r.due + interval;
		r.d					= Device.vCameraPosition.distance_to(m.Position());
		r.act				= g_actor && smart_cast<CMissile*>(g_actor->inventory().ActiveItem()) == &m;
		r.proc				= m.processing_enabled();
		r.hud				= hud;
		r.xf				= xf_frame == 0xffffffff ? -1 : (int)(Device.dwFrame - xf_frame);
		r.rec_valid			= m.ps_Size() != 0;
		if (r.rec_valid)
			r.rec			= m.ps_Element(m.ps_Size() - 1).vPosition;
		else
			r.rec.set		(0.f, 0.f, 0.f);
		r.before			= m.Position();
	}

	void tas_nade_item_after(CMissile& m)
	{
		const STasNadeItemRead& r	= s_tas_nade_item;
		const bool moved	= !r.rec_valid || !r.rec.similar(r.before, 0.05f);
		TasEventNadeItem	(m.ID(), r.due, r.next, r.d, r.act, r.proc, r.hud, r.xf, moved ? 1 : 0, &r.before, &m.Position(), r.rec_valid ? &r.rec : 0, 0);
	}

	void tas_nade_gone(u16 id)
	{
		const int slot		= tas_nade_throw_slot(id);
		if (slot < 0)
			return;
		s_tas_nade_throws[slot].used	= false;
		if (g_tas_event_log && !g_tas_world_frozen)
			TasEventNadeGone();
	}
}

void CMissile::net_Destroy() 
{
	tas_nade_gone			(ID());
	inherited::net_Destroy();
	m_fake_missile = 0;
}

void CMissile::OnActiveItem		()
{
	inherited::OnActiveItem	();
	SetState				( MS_IDLE );
	SetNextState			( MS_IDLE );	
	if (m_pHUD) m_pHUD->Show();
}

void CMissile::OnHiddenItem()
{
	inherited::OnHiddenItem	();
	if (m_pHUD) m_pHUD->Hide();
	SetState				( MS_HIDDEN );
	SetNextState			( MS_HIDDEN );
}


void CMissile::spawn_fake_missile()
{
	if (OnClient()) return;
	// TAS editor, frozen world (design 2026-11-27-tas-fire-zoom-prediction, 3.3): the frozen world creates no
	// object (a checkpoint could not take it back); the throw is recorded for the editor instead (Throw).
	// With tas_editor_predict_grenades (design 2026-12-08-tas-grenade-prediction, N5) the actor's grenade gets a virtual
	// fake in its place, which keeps the fake's scheduler clock (one per item, as live's !m_fake_missile allows one fake).
	if (g_tas_world_frozen)
	{
		TasEdPhysFakeSpawn	(*this);
		return;
	}

	if (!getDestroy())
	{
		CSE_Abstract		*object = Level().spawn_item(
			*cNameSect(),
			Position(),
			ai_location().level_vertex_id(),
			ID(),
			true
		);

		CSE_ALifeObject				*alife_object = smart_cast<CSE_ALifeObject*>(object);
		VERIFY						(alife_object);
		alife_object->m_flags.set	(CSE_ALifeObject::flCanSave,FALSE);

		NET_Packet			P;
		object->Spawn_Write	(P,TRUE);
		Level().Send		(P,net_flags(TRUE));
		F_entity_Destroy	(object);
	}
}

void CMissile::OnH_A_Chield() 
{
	inherited::OnH_A_Chield();

//	if(!m_fake_missile && !smart_cast<CMissile*>(H_Parent())) 
//		spawn_fake_missile	();
}


void CMissile::OnH_B_Independent(bool just_before_destroy) 
{
	inherited::OnH_B_Independent(just_before_destroy);

	m_pHUD->Hide();

	if(!m_dwDestroyTime && Local()) 
	{
		DestroyObject		();
		return;
	}
}

void CMissile::UpdateCL() 
{
	inherited::UpdateCL();

	if(GetState() == MS_IDLE && m_dwStateTime > PLAYING_ANIM_TIME) 
		OnStateSwitch(MS_PLAYING);
	
	if(GetState() == MS_READY) 
	{
		if(m_throw){ 
			SwitchState(MS_THROW);
		}else 
		{
			CActor	*actor = smart_cast<CActor*>(H_Parent());
			if (actor) {				
				m_fThrowForce		+= (m_fForceGrowSpeed * Device.dwTimeDelta) * .001f;
				clamp(m_fThrowForce, m_fMinForce, m_fMaxForce);
			}
		}
	}

}
void CMissile::shedule_Update(u32 dt)
{
	// TAS event log (design 2026-12-11-tas-cnpp-pipe-climb, A1): the actor's held grenade item's own scheduled update (its
	// spatial_update(0.05) can move it from the hand to the actor's origin), a pure read around the inherited update.
	const bool tas_item		= g_tas_event_log && !g_tas_world_frozen && g_actor && H_Parent() == g_actor && smart_cast<CGrenade*>(this);
	if (tas_item)
		tas_nade_item_before	(*this, dwXF_Frame, GetHUDmode() != 0);
	inherited::shedule_Update(dt);
	if (tas_item)
		tas_nade_item_after		(*this);
	// TAS event log (design 2026-12-08-tas-grenade-prediction, N15): a pure read.
	if (g_tas_event_log && !g_tas_world_frozen && g_actor && smart_cast<CGrenade*>(this))
		tas_nade_sched		(*this);
	if(!H_Parent() && getVisible() && m_pPhysicsShell) 
	{
		if(m_dwDestroyTime <= Level().timeServer()) 
		{
			if (g_tas_event_log && !g_tas_world_frozen && tas_nade_throw_slot(ID()) >= 0)
				TasEventNadeFuse	(s_tas_nade_throws[tas_nade_throw_slot(ID())].st, m_dwDestroyTime, Level().timeServer());
			m_dwDestroyTime = 0xffffffff;
			VERIFY	(!m_pInventory);
			Destroy	();
			return;
		}
	} 
}

void CMissile::StartIdleAnim()
{
	m_pHUD->animDisplay(m_pHUD->animGet(*m_sAnimIdle), TRUE);
}

void CMissile::State(u32 state) 
{
	switch(GetState()) 
	{
	case MS_SHOWING:
        {
			m_bPending = true;
			m_pHUD->animPlay(m_pHUD->animGet(*m_sAnimShow), FALSE, this, GetState());
		} break;
	case MS_IDLE:
		{
			m_bPending = false;
			m_pHUD->animPlay(m_pHUD->animGet(*m_sAnimIdle), TRUE, this, GetState());
		} break;
	case MS_HIDING:
		{
			m_bPending = true;
			m_pHUD->animPlay(m_pHUD->animGet(*m_sAnimHide), TRUE, this, GetState());
		} break;
	case MS_HIDDEN:
		{
			
			if (m_pHUD) 
			{
				m_pHUD->StopCurrentAnimWithoutCallback();
				m_pHUD->Hide();
			};
			
			if (H_Parent())
			{				
				setVisible(FALSE);
				setEnabled(FALSE);				
			};
			m_bPending = false;			
		} break;
	case MS_THREATEN:
		{
			m_bPending = true;
			m_fThrowForce = m_fMinForce;
			m_pHUD->animPlay(m_pHUD->animGet(*m_sAnimThrowBegin), TRUE, this, GetState());
		} break;
	case MS_READY:
		{
			m_pHUD->animPlay(m_pHUD->animGet(*m_sAnimThrowIdle), TRUE, this, GetState());
		} break;
	case MS_THROW:
		{
			m_bPending = true;
			m_throw = false;
			m_pHUD->animPlay(m_pHUD->animGet(*m_sAnimThrowAct), TRUE, this, GetState());
		} break;
	case MS_END:
		{
			m_bPending = true;
			m_pHUD->animPlay(m_pHUD->animGet(*m_sAnimThrowEnd), TRUE, this, GetState());
		} break;
	case MS_PLAYING:
		{
			PlaySound(sndPlaying,Position());
			m_pHUD->animPlay(m_pHUD->animGet(*m_sAnimPlaying), TRUE, this, GetState());
		} break;
	}
}

void CMissile::OnStateSwitch	(u32 S)
{
	inherited::OnStateSwitch	(S);
	State						(S);
}


void CMissile::OnAnimationEnd(u32 state) 
{
	switch(state) 
	{
	case MS_HIDING:
		{
			setVisible(FALSE);
			OnStateSwitch(MS_HIDDEN);
		} break;
	case MS_SHOWING:
		{
			setVisible(TRUE);
			OnStateSwitch(MS_IDLE);
		} break;
	case MS_THREATEN:
		{
			if(!m_fake_missile && !smart_cast<CMissile*>(H_Parent())) 
				spawn_fake_missile	();

			if(m_throw) 
				SwitchState(MS_THROW); 
//				OnStateSwitch(MS_THROW); 
			else 
				SwitchState(MS_READY);
//				OnStateSwitch(MS_READY);
		} break;
	case MS_THROW:
		{
			Throw();
			OnStateSwitch(MS_END);
		} break;
	case MS_END:
		{
			OnStateSwitch(MS_SHOWING);
		} break;
	case MS_PLAYING:
		{
			OnStateSwitch(MS_IDLE);
		} break;
	}
}


void CMissile::UpdatePosition(const Fmatrix& trans)
{
	XFORM().mul		(trans,offset());
}

void CMissile::UpdateXForm	()
{
	if (Device.dwFrame!=dwXF_Frame)
	{
		dwXF_Frame			= Device.dwFrame;

		if (0==H_Parent())	return;

		// Get access to entity and its visual
		CEntityAlive*		E		= smart_cast<CEntityAlive*>(H_Parent());
        
		if(!E)				return	;

		const CInventoryOwner	*parent = smart_cast<const CInventoryOwner*>(E);
		if (parent && parent->use_simplified_visual())
			return;

		if (parent->attached(this))
			return;

		VERIFY				(E);
		CKinematics*		V		= smart_cast<CKinematics*>	(E->Visual());
		VERIFY				(V);

		// Get matrices
		int					boneL,boneR,boneR2;
		E->g_WeaponBones	(boneL,boneR,boneR2);

		boneL = boneR2;

		V->CalculateBones	();
		Fmatrix& mL			= V->LL_GetTransform(u16(boneL));
		Fmatrix& mR			= V->LL_GetTransform(u16(boneR));

		// Calculate
		Fmatrix				mRes;
		Fvector				R,D,N;
		D.sub				(mL.c,mR.c);	D.normalize_safe();
		R.crossproduct		(mR.j,D);		R.normalize_safe();
		N.crossproduct		(D,R);			N.normalize_safe();
		mRes.set			(R,N,D,mR.c);
		mRes.mulA_43		(E->XFORM());
		UpdatePosition		(mRes);
	}
}


void CMissile::Show() 
{
	SwitchState(MS_SHOWING);
}

void CMissile::Hide() 
{
	if(IsGameTypeSingle())
		SwitchState(MS_HIDING);
	else
		SwitchState(MS_HIDDEN);
}

void CMissile::setup_throw_params()
{
	CEntity					*entity = smart_cast<CEntity*>(H_Parent());
	VERIFY					(entity);
	CInventoryOwner			*inventory_owner = smart_cast<CInventoryOwner*>(H_Parent());
	VERIFY					(inventory_owner);
	Fmatrix					trans;
	trans.identity			();
	Fvector					FirePos, FireDir;
	if (this == inventory_owner->inventory().ActiveItem())
	{
		CInventoryOwner* io		= smart_cast<CInventoryOwner*>(H_Parent());
		if(NULL == io->inventory().ActiveItem())
		{
				Log("current_state", GetState() );
				Log("next_state", GetNextState());
				Log("state_time", m_dwStateTime);
				Log("item_sect", cNameSect().c_str());
				Log("H_Parent", H_Parent()->cNameSect().c_str());
		}

		entity->g_fireParams(this, FirePos, FireDir);
	}else{
		FirePos				= XFORM().c;
		FireDir				= XFORM().k;
	}
	trans.k.set				(FireDir);
	Fvector::generate_orthonormal_basis(trans.k, trans.j,trans.i);
	trans.c.set				(FirePos);
	m_throw_matrix.set		(trans);
	m_throw_direction.set	(trans.k);
}

// TAS editor (design 2026-11-27-tas-fire-zoom-prediction, 3.3 and 5.1): the record of a throw by the item, for
// the editor's flight model. Pure reads only, so that the live report changes nothing in the game: no
// CalculateBones, no ray query, no draw from ::Random or rand(), no write to a game object. The start
// matrix, the direction and the force are those CMissile::Throw computed; the thrower's velocity is the one
// CMissile::activate_physic_shell adds; the shape, the mass and the material are the item visual's root
// bone data, from which the shell is built; nothing is recorded for a missile that is neither a grenade
// nor a bolt.
static void tas_report_throw(CMissile& item, const Fmatrix& matrix, const Fvector& direction, float force, u32 fuse_ms, bool live, u16 object_id, u32 ghost)
{
	CGrenade*			grenade = smart_cast<CGrenade*>(&item);
	CBolt*				bolt = grenade ? 0 : smart_cast<CBolt*>(&item);
	if (!grenade && !bolt)
		return;
	STasEdThrow			t;
	ZeroMemory			(&t, sizeof(t));
	t.kind				= grenade ? eTasEdThrowGrenade : eTasEdThrowBolt;
	strncpy_s			(t.section, sizeof(t.section), *item.cNameSect(), _TRUNCATE);
	t.pos[0]			= matrix.c.x;	t.pos[1] = matrix.c.y;	t.pos[2] = matrix.c.z;
	Fvector				dir;
	dir.set				(direction);
	dir.normalize_safe	();
	t.dir[0]			= dir.x;		t.dir[1] = dir.y;		t.dir[2] = dir.z;
	t.force				= force;
	// The shell's initial linear velocity, computed as CMissile::activate_physic_shell does.
	Fvector				l_vel;
	l_vel.set			(dir);
	l_vel.mul			(force);
	CEntityAlive*		entity_alive = smart_cast<CEntityAlive*>(item.H_Root());
	if (entity_alive && entity_alive->character_physics_support())
	{
		Fvector			parent_vel;
		entity_alive->character_physics_support()->movement()->GetCharacterVelocity(parent_vel);
		l_vel.add		(parent_vel);
	}
	t.vel[0]			= l_vel.x;		t.vel[1] = l_vel.y;		t.vel[2] = l_vel.z;
	t.gravity			= ph_world ? ph_world->Gravity() : 0.f;
	// The linear air resistance of the shell: CMissile::activate_physic_shell sets 0, CBolt::activate_physic_shell
	// then sets this constant.
	t.air_k				= bolt ? .0001f : 0.f;
	CKinematics*		kinematics = smart_cast<CKinematics*>(item.Visual());
	if (kinematics)
	{
		CBoneData&		bone = kinematics->LL_GetData(kinematics->LL_GetBoneRoot());
		t.mass			= bone.mass > 0.f ? bone.mass : 0.f;
		// The radius that keeps the shape off a surface: a spinning box or cylinder reaches its largest
		// half extent.
		switch (bone.shape.type)
		{
		case SBoneShape::stSphere:		t.radius = bone.shape.sphere.R;	break;
		case SBoneShape::stBox:			t.radius = _max(bone.shape.box.m_halfsize.x, _max(bone.shape.box.m_halfsize.y, bone.shape.box.m_halfsize.z));	break;
		case SBoneShape::stCylinder:	t.radius = _max(bone.shape.cylinder.m_radius, .5f * bone.shape.cylinder.m_height);	break;
		default:						t.radius = 0.f;	break;
		}
		if (bone.game_mtl_idx < GMLib.CountMaterial())
		{
			SGameMtl*	material = GMLib.GetMaterialByIdx(bone.game_mtl_idx);
			t.bounce		= material->fPHBouncing;
			t.bounce_vel	= material->fPHBounceStartVelocity;
			t.friction		= material->fPHFriction;
			t.bounceable	= material->Flags.test(SGameMtl::flBounceable) ? 1 : 0;
		}
	}
	t.fuse_ms			= fuse_ms;
	// The radii CExplosive::Load reads from the same section (its members are not reachable from here).
	if (grenade)
	{
		LPCSTR section	= *item.cNameSect();
		t.blast_r		= pSettings->line_exist(section, "blast_r") ? pSettings->r_float(section, "blast_r") : 0.f;
		t.frags_r		= pSettings->line_exist(section, "frags_r") ? pSettings->r_float(section, "frags_r") : 0.f;
	}
	t.live				= live ? 1 : 0;
	t.object_id			= object_id;
	// The serial of the frozen world's ghost that flies it (design 2026-11-27-tas-physics-prediction, 4.3), stored
	// before the record is latched.
	t.ghost				= ghost;
	TasEdWorldThrow		(t);
}

void CMissile::Throw() 
{
	// TAS editor, frozen world (design 2026-11-27-tas-fire-zoom-prediction, 3.3): nothing is thrown. The throw's
	// parameters are computed by the game's own code and recorded for the editor; m_fake_missile is not
	// touched (null in a frozen world, or a child left from a live part, which stays a child).
	if (g_tas_world_frozen)
	{
		VERIFY							(smart_cast<CEntity*>(H_Parent()));
		setup_throw_params				();
		CInventoryOwner					*tas_owner = smart_cast<CInventoryOwner*>(H_Parent());
		const float tas_force			= (!tas_owner || tas_owner->use_default_throw_force()) ? (m_constpower ? m_fConstForce : m_fThrowForce) : tas_owner->missile_throw_force();
		// The fuse of the grenade's own section (live, the fake of the same section gets it); a bolt's lifetime
		// as CBolt::Throw sets it.
		const u32 tas_fuse				= smart_cast<CBolt*>(this) ? u32(m_dwDestroyTimeMax/phTimefactor) : m_dwDestroyTimeMax;
		// The frozen world flies the throw as its own ghost projectile (design 2026-11-27-tas-physics-prediction, 4.3):
		// a shell of the glue's, pending until the tick and phase where the live reject would activate the fake's.
		const u32 tas_kind				= smart_cast<CGrenade*>(this) ? eTasEdThrowGrenade : (smart_cast<CBolt*>(this) ? eTasEdThrowBolt : 0);
		// A fake left from a live part has its own scheduler item: its due time gives the bolt's scheduled updates their phase
		// (design 2026-12-07-tas-electra-bolt, B2; a read only). 0: no fake, the cadence starts at the activation.
		// A grenade with tas_editor_predict_grenades (design 2026-12-08-tas-grenade-prediction, N5) takes the clock of its
		// virtual fake instead (an adopted one replaces a real fake's stale times): its due time, its place in the hand, its
		// margin and flag; the destroy time is this frame's clock plus the fuse, as CGrenade::Throw sets the fake's live.
		u32 tas_due = 0, tas_last = 0;
		STasEdNadeClock					tas_clock;
		const STasEdNadeClock*			tas_nade = 0;
		if (tas_kind == eTasEdThrowGrenade && TasFrozenGrenadesActive())
		{
			TasEdPhysFakeTake			(ID(), tas_clock);
			tas_clock.destroy_ms		= Device.dwTimeGlobal + tas_fuse;
			tas_clock.item_id			= ID();
			tas_nade					= &tas_clock;
		}
		else if (!m_fake_missile || !Engine.Sheduler.TASGetItemTimes(m_fake_missile, tas_due, tas_last))
			tas_due						= 0;
		else if (!tas_due)
			tas_due						= 1;
		const u32 tas_ghost				= tas_kind ? TasEdPhysGhostThrow(*this, m_throw_matrix, m_throw_direction, tas_force, tas_kind, tas_fuse, tas_due, tas_nade) : 0;
		tas_report_throw				(*this, m_throw_matrix, m_throw_direction, tas_force, tas_fuse, false, u16(-1), tas_ghost);
		m_fThrowForce					= m_fMinForce;
		return;
	}
	VERIFY								(smart_cast<CEntity*>(H_Parent()));
	setup_throw_params					();
	
	m_fake_missile->m_throw_direction	= m_throw_direction;
	m_fake_missile->m_throw_matrix		= m_throw_matrix;
		
	CInventoryOwner						*inventory_owner = smart_cast<CInventoryOwner*>(H_Parent());
	VERIFY								(inventory_owner);
	if (inventory_owner->use_default_throw_force())
		m_fake_missile->m_fThrowForce	= m_constpower ? m_fConstForce : m_fThrowForce; 
	else
		m_fake_missile->m_fThrowForce	= inventory_owner->missile_throw_force(); 
	
	// TAS editor (design 2026-11-27-tas-fire-zoom-prediction, 3.3): the live report of the actor's throw while
	// an editor session is active, a pure read; the force is the fake's, because m_fThrowForce is reset below.
	if (g_tas_editor_session && g_actor && H_Parent() == g_actor)
		tas_report_throw				(*this, m_throw_matrix, m_throw_direction, m_fake_missile->m_fThrowForce,
										 smart_cast<CBolt*>(this) ? u32(m_dwDestroyTimeMax/phTimefactor) : m_dwDestroyTimeMax, true, m_fake_missile->ID(), 0);
	// TAS event log (design 2026-12-08-tas-grenade-prediction, N15): the script tick of the actor's grenade throw, for its
	// fake's 'nade fuse' line (the log's own table; a pure read of the game).
	if (g_tas_event_log && g_actor && H_Parent() == g_actor && smart_cast<CGrenade*>(this))
		tas_nade_note_throw				(m_fake_missile->ID(), TasEventTick());

	m_fThrowForce						= m_fMinForce;

	if (Local() && H_Parent()) {
		NET_Packet						P;
		u_EventGen						(P,GE_OWNERSHIP_REJECT,ID());
		P.w_u16							(u16(m_fake_missile->ID()));
		u_EventSend						(P);
	}
}

void CMissile::OnEvent(NET_Packet& P, u16 type) 
{
	inherited::OnEvent		(P,type);
	u16						id;
	switch (type) {
		case GE_OWNERSHIP_TAKE : {
			P.r_u16(id);
			CMissile		*missile = smart_cast<CMissile*>(Level().Objects.net_Find(id));			
			m_fake_missile	= missile;
			missile->H_SetParent(this);
			missile->Position().set(Position());
			// TAS event log (design 2026-12-08-tas-grenade-prediction, N15): the actor's grenade takes its fake (a pure read).
			if (g_tas_event_log && !g_tas_world_frozen && g_actor && missile->H_Root() == g_actor && smart_cast<CGrenade*>(missile))
				TasEventNadeTake	(ID(), *cNameSect(), missile->Position());
			break;
		} 
		case GE_OWNERSHIP_REJECT : {
			P.r_u16			(id);
			bool IsFakeMissile = false;
			if (m_fake_missile && (id == m_fake_missile->ID()))
			{
				m_fake_missile	= NULL;
				IsFakeMissile = true;
			}

			CMissile		*missile = smart_cast<CMissile*>(Level().Objects.net_Find(id));
			if (!missile)
			{
				break;
			}
			missile->H_SetParent(0,!P.r_eof() && P.r_u8());
			if (IsFakeMissile && OnClient()) 
				missile->set_destroy_time(m_dwDestroyTimeMax);
			break;
		}
	}
}

void CMissile::Destroy() 
{
	if (Local())		DestroyObject();
}

bool CMissile::Action(s32 cmd, u32 flags) 
{
	if(inherited::Action(cmd, flags)) return true;

	switch(cmd) 
	{
	case kWPN_FIRE:
		{
			m_constpower = true;			
			if(flags&CMD_START) 
			{
				m_throw = true;
				if(GetState() == MS_IDLE) 
					SwitchState(MS_THREATEN);
			} 
			return true;
		}break;

	case kWPN_ZOOM:
		{
			m_constpower = false;
        	if(flags&CMD_START) 
			{
				m_throw = false;
				if(GetState() == MS_IDLE) 
					SwitchState(MS_THREATEN);
				else if(GetState() == MS_READY)
				{
					m_throw = true; 
				}

			} 
			else if(GetState() == MS_READY || GetState() == MS_THREATEN || GetState() == MS_IDLE) 
			{
				m_throw = true; 
				if(GetState() == MS_READY) SwitchState(MS_THROW);
			}
			return true;
		}break;
	}
	return false;
}

void  CMissile::UpdateFireDependencies_internal	()
{
	if (0==H_Parent())		return;

    if (Device.dwFrame!=dwFP_Frame){
		dwFP_Frame = Device.dwFrame;

		UpdateXForm			();
		
		if (GetHUDmode() && !IsHidden()){
			// 1st person view - skeletoned
			CKinematics* V			= smart_cast<CKinematics*>(m_pHUD->Visual());
			VERIFY					(V);
			V->CalculateBones		();

			// fire point&direction
			Fmatrix& parent			= m_pHUD->Transform	();
			m_throw_direction.set	(parent.k);
		}else{
			// 3rd person
			Fmatrix& parent			= H_Parent()->XFORM();

			m_throw_direction.set	(m_vThrowDir);
			parent.transform_dir	(m_throw_direction);
		}
	}
}

void CMissile::activate_physic_shell()
{
	if (!smart_cast<CMissile*>(H_Parent())) {
		inherited::activate_physic_shell();
		if(m_pPhysicsShell&&m_pPhysicsShell->isActive()&&!IsGameTypeSingle())
		{
				m_pPhysicsShell->add_ObjectContactCallback		(ExitContactCallback);
				m_pPhysicsShell->set_CallbackData	(smart_cast<CPhysicsShellHolder*>(H_Root()));
		}
		return;
	}

	Fvector				l_vel;
	l_vel.set			(m_throw_direction);
	l_vel.normalize_safe();
	l_vel.mul			(m_fThrowForce);

	Fvector				a_vel;
	CInventoryOwner		*inventory_owner = smart_cast<CInventoryOwner*>(H_Root());
	// TAS (design 2026-11-27-tas-physics-prediction, 4.4): in lockstep the actor's throw spins from a private generator
	// seeded by the physics world's scheduled steps, the same in the live world and in the editor's frozen one (whose
	// ghost uses the same helper); the three ::Random draws are still made and dropped, so that every later draw of the
	// tick is unchanged. NPC throws and play outside lockstep keep the vanilla spin.
	if (inventory_owner && inventory_owner->use_throw_randomness() && TASLockstepActive() && g_actor && H_Root() == g_actor)
		TasEdPhysThrowSpin	(a_vel);
	else if (inventory_owner && inventory_owner->use_throw_randomness()) {
		float			fi,teta,r;
		fi				= ::Random.randF(0.f,2.f*M_PI);
		teta			= ::Random.randF(0.f,M_PI);
		r				= ::Random.randF(2.f*M_PI,3.f*M_PI);
		float			rxy = r*_sin(teta);
		a_vel.set		(rxy*_cos(fi),rxy*_sin(fi),r*_cos(teta));
	}
	else
		a_vel.set		(0.f,0.f,0.f);

	XFORM().set			(m_throw_matrix);

	CEntityAlive		*entity_alive = smart_cast<CEntityAlive*>(H_Root());
	if (entity_alive && entity_alive->character_physics_support()){
		Fvector			parent_vel;
		entity_alive->character_physics_support()->movement()->GetCharacterVelocity(parent_vel);
		l_vel.add		(parent_vel);
	}

	VERIFY								(!m_pPhysicsShell);
	create_physic_shell					();
	m_pPhysicsShell->Activate			(m_throw_matrix, l_vel, a_vel);
//	m_pPhysicsShell->AddTracedGeom		();
	m_pPhysicsShell->SetAllGeomTraced	();
	m_pPhysicsShell->add_ObjectContactCallback		(ExitContactCallback);
	m_pPhysicsShell->set_CallbackData	(smart_cast<CPhysicsShellHolder*>(entity_alive));
//	m_pPhysicsShell->remove_ObjectContactCallback	(ExitContactCallback);
	m_pPhysicsShell->SetAirResistance	(0.f,0.f);
	m_pPhysicsShell->set_DynamicScales	(1.f,1.f);

	CKinematics							*kinematics = smart_cast<CKinematics*>(Visual());
	VERIFY								(kinematics);
	kinematics->CalculateBones_Invalidate();
	kinematics->CalculateBones			();
}
void	CMissile::net_Relcase(CObject* O)
{
	inherited::net_Relcase(O);
	if(PPhysicsShell()&&PPhysicsShell()->isActive())
	{
		if(O==smart_cast<CObject*>((CPhysicsShellHolder*)PPhysicsShell()->get_CallbackData()))
		{
			PPhysicsShell()->remove_ObjectContactCallback(ExitContactCallback);
			PPhysicsShell()->set_CallbackData(NULL);
		}
	}

}
void CMissile::create_physic_shell	()
{
	//create_box2sphere_physic_shell();
	CInventoryItemObject::CreatePhysicsShell();
}

void CMissile::setup_physic_shell	()
{
	VERIFY(!m_pPhysicsShell);
	create_physic_shell();
	m_pPhysicsShell->Activate	(XFORM(),0,XFORM());//,true 
	CKinematics					*kinematics = smart_cast<CKinematics*>(Visual());
	VERIFY						(kinematics);
	kinematics->CalculateBones_Invalidate();
	kinematics->CalculateBones			();
}

u32	CMissile::ef_weapon_type		() const
{
	VERIFY	(m_ef_weapon_type != u32(-1));
	return	(m_ef_weapon_type);
}


void CMissile::OnDrawUI()
{
	if(GetState()==MS_READY && !m_throw) 
	{
		CActor	*actor = smart_cast<CActor*>(H_Parent());
		if (actor) {
			if(!g_MissileForceShape) create_force_progress();
			float k = (m_fThrowForce-m_fMinForce)/(m_fMaxForce-m_fMinForce);
			g_MissileForceShape->SetPos	(k);
			g_MissileForceShape->Draw	();
		}
	}	
}

void	 CMissile::ExitContactCallback(bool& do_colide,bool bo1,dContact& c,SGameMtl * /*material_1*/,SGameMtl * /*material_2*/)
{
	dxGeomUserData	*gd1=NULL,	*gd2=NULL;
	if(bo1)
	{
		gd1 =retrieveGeomUserData(c.geom.g1);
		gd2 =retrieveGeomUserData(c.geom.g2);
	}
	else
	{
		gd2 =retrieveGeomUserData(c.geom.g1);
		gd1 =retrieveGeomUserData(c.geom.g2);
	}
	if(gd1&&gd2&&(CPhysicsShellHolder*)gd1->callback_data==gd2->ph_ref_object)	
																				do_colide=false;
}

void CMissile::GetBriefInfo(xr_string& str_name, xr_string& icon_sect_name, xr_string& str_count)
{
	str_name		= NameShort();
	str_count		= "";
	icon_sect_name	= "";
}

