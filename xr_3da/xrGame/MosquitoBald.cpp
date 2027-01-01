#include "stdafx.h"
#include "mosquitobald.h"
#include "hudmanager.h"
#include "ParticlesObject.h"
#include "level.h"
#include "physicsshellholder.h"
#include "../TASEditorHost.h"
#include "TasEventLog.h"
#include "tas_editor/TasEdWorld.h"
CMosquitoBald::CMosquitoBald(void) 
{
	m_dwDeltaTime			= 0;
	m_fHitImpulseScale		= 1.f;

	m_bLastBlowoutUpdate	= false;
}

CMosquitoBald::~CMosquitoBald(void) 
{
}

void CMosquitoBald::Load(LPCSTR section) 
{
	inherited::Load(section);
}


void CMosquitoBald::Postprocess(f32 /**val/**/) 
{
}

bool CMosquitoBald::BlowoutState()
{
	bool result = inherited::BlowoutState();
	if(!result)
	{
		m_bLastBlowoutUpdate = false;
		UpdateBlowout();
	}
	else if(!m_bLastBlowoutUpdate)
	{
		m_bLastBlowoutUpdate = true;
		UpdateBlowout();
	}

	return result;
}

void CMosquitoBald::Affect(SZoneObjectInfo* O) 
{
	CPhysicsShellHolder *pGameObject = smart_cast<CPhysicsShellHolder*>(O->object);
	if(!pGameObject) return;

	if(O->zone_ignore) return;

	Fvector P; 
	XFORM().transform_tiny(P,CFORM()->getSphere().P);

#ifdef DEBUG
	char l_pow[255]; 
	sprintf(l_pow, "zone hit. %.1f", Power(pGameObject->Position().distance_to(P)));
	if(bDebug) Msg("%s %s",*pGameObject->cName(), l_pow);
#endif

	Fvector hit_dir; 
	hit_dir.set(::Random.randF(-.5f,.5f), 
		::Random.randF(.0f,1.f), 
		::Random.randF(-.5f,.5f)); 
	hit_dir.normalize();


	Fvector position_in_bone_space;

	VERIFY(!pGameObject->getDestroy());

	float dist = pGameObject->Position().distance_to(P) - pGameObject->Radius();
	// TAS editor (design 2026-12-06-tas-electra-prediction, E4, E8): in the frozen world a predicted zone strikes the actor
	// with a stand-in for its animated radius (TasEdWorldZoneAffect); live, the event log notes the actor's radius parts.
	const bool tas_predicted = g_tas_world_frozen && TasPredicted();
	if (tas_predicted)
		dist = TasEdWorldZoneAffect(this, pGameObject, P, dist);
	else if (g_tas_event_log)
		TasEdWorldZoneAffectLog(this, pGameObject, P);
	float power = Power(dist>0.f?dist:0.f);
	float impulse = m_fHitImpulseScale*power*pGameObject->GetMass();

	//статистика по объекту
	O->total_damage += power;
	O->hit_num++;

	if(power > 0.01f) 
	{
		m_dwDeltaTime = 0;
		position_in_bone_space.set(0.f,0.f,0.f);

		CreateHit(pGameObject->ID(),ID(),hit_dir,power,0,position_in_bone_space,impulse,m_eHitTypeBlowout);
		// The frozen world delivers no hit to another object than the actor (xrServer_process_event.cpp): it is noticed here.
		if (tas_predicted)
			TasEdWorldZoneVictim(this, pGameObject, power);

		PlayHitParticles(pGameObject);
	}
}

// TAS editor, frozen world (design 2026-12-07-tas-electra-bolt, B3): Affect on a ghost bolt member, in its place among the
// members. The live bolt's power (its distance minus its visual radius) and counts; the hit is not delivered (no object):
// a mark instead. The ::Random draws live makes for that member: the hit direction's three, and PlayHitParticles' bone
// (CParticlesPlayer::GetRandomBone) when the zone has the hit particles for the bolt's size, after PlayHitParticles' hit sound
// (its emitter draws ::Random while it plays). A ghost that has ended is skipped without a draw, as live skips a bolt that is
// being destroyed. The bolt's position: from the zone's UpdateCL (fast mode), which live runs before the bolt's own UpdateCL,
// the one of the tick before: the live fake missile joins the active objects at its net_Spawn, at the end of the throw's
// MS_THREATEN, after the zone's last switch to fast mode. A zone that goes slow and fast again during the flight (the camera
// crosses its fast-mode distance) is appended after the bolt and reads its current transform live (manual 11.11). From its
// scheduled update, the current one, which is also the previous frame's UpdateCL (TasEdPhysGhostActivatePending).
void CMosquitoBald::TasAffectGhost(SZoneObjectInfo* O)
{
	if(O->zone_ignore) return;
	STasEdGhostBody body;
	if (!TasEdWorldGhostBolt(O->tas_ghost, body)) return;

	Fvector P;
	XFORM().transform_tiny(P,CFORM()->getSphere().P);

	::Random.randF(-.5f,.5f);
	::Random.randF(.0f,1.f);
	::Random.randF(-.5f,.5f);

	const Fvector& pos = o_fastmode ? body.pos_prev : body.pos;
	float dist = pos.distance_to(P) - body.radius;
	float power = Power(dist>0.f?dist:0.f);

	O->total_damage += power;
	O->hit_num++;

	if(power > 0.01f)
	{
		m_dwDeltaTime = 0;
		TasEdWorldZoneGhostStrike(this, O->tas_ghost, dist, power);
		m_hit_sound.play_at_pos(0, pos);
		const shared_str& particles = body.radius < SMALL_OBJECT_RADIUS ? m_sHitParticlesSmall : m_sHitParticlesBig;
		if (particles.size() && body.particle_bones)
			::Random.randI(body.particle_bones);
	}
}

#include "script_space.h"

using namespace luabind;

#pragma optimize("s",on)
void CMosquitoBald::script_register	(lua_State *L)
{
	module(L)
	[
		class_<CMosquitoBald,CGameObject>("CMosquitoBald")
			.def(constructor<>())
	];
}
