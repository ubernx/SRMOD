////////////////////////////////////////////////////////////////////////////
//	Module 		: level_changer.cpp
//	Created 	: 10.07.2003
//  Modified 	: 10.07.2003
//	Author		: Dmitriy Iassenev
//	Description : Level change object
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "level_changer.h"
#include "hit.h"
#include "actor.h"
#include "xrserver_objects_alife.h"
#include "level.h"
#include "ai_object_location.h"
#include "ai_space.h"
#include "level_graph.h"
#include "game_level_cross_table.h"

#include "HudManager.h"

// tas_editor/TasEdSession.cpp: true when an editor session exists; it took the request, which is not
// sent (spec F14). Declared here: the session's header brings the C++ standard library.
bool TasEdSessionLevelChange(LPCSTR changer_name);
bool TasEdSessionExists();
// tas_editor/TasEdSession.cpp: a No was answered while a session or job exists. Nothing is sent and the run
// does not end (a job still fails); the caller mirrors the box.
bool TasEdSessionLevelChangeRejected(LPCSTR changer_name, u16 changer_id);
bool TasEdSessionJobActive();
// tas_editor/TasEdWorld.cpp: the centre of the actor's physics box and the radius of the TAS contact
// stand-in sphere (spec 5.3). Declared here for the same reason.
bool TasActorPhysicsCentre(CActor* A, Fvector& out);
float TasChangerStandInRadius(CActor* A);
float TasChangerSupersetRadius();
float TasChangerStickyRadius();
#include "../TASLevelChange.h"
#include "../TASEditorHost.h"
#include "UIGameSP.h"

xr_vector<CLevelChanger*>	g_lchangers;

CLevelChanger::~CLevelChanger	()
{
}

void CLevelChanger::Center		(Fvector& C) const
{
	XFORM().transform_tiny		(C,CFORM()->getSphere().P);
}

float CLevelChanger::Radius		() const
{
	return CFORM()->getRadius	();
}

void CLevelChanger::net_Destroy	() 
{
	inherited ::net_Destroy	();
	// A destroyed changer asks nothing more: its sticky No ends.
	TASLevelChangeLeft		(ID());
	xr_vector<CLevelChanger*>::iterator it = std::find(g_lchangers.begin(), g_lchangers.end(), this);
	if(it != g_lchangers.end())
		g_lchangers.erase(it);
}

BOOL CLevelChanger::net_Spawn	(CSE_Abstract* DC) 
{
	m_entrance_time				= 0;
	m_entrance_ms				= 0;
	CCF_Shape *l_pShape			= xr_new<CCF_Shape>(this);
	collidable.model			= l_pShape;
	
	CSE_Abstract				*l_tpAbstract = (CSE_Abstract*)(DC);
	CSE_ALifeLevelChanger		*l_tpALifeLevelChanger = smart_cast<CSE_ALifeLevelChanger*>(l_tpAbstract);
	R_ASSERT					(l_tpALifeLevelChanger);

	m_game_vertex_id			= l_tpALifeLevelChanger->m_tNextGraphID;
	m_level_vertex_id			= l_tpALifeLevelChanger->m_dwNextNodeID;
	m_position					= l_tpALifeLevelChanger->m_tNextPosition;
	m_angles					= l_tpALifeLevelChanger->m_tAngles;

	m_bSilentMode				= !!l_tpALifeLevelChanger->m_bSilentMode;
	if (ai().get_level_graph()) {
		//. this information should be computed in xrAI
		ai_location().level_vertex	(ai().level_graph().vertex(u32(-1),Position()));
		ai_location().game_vertex	(ai().cross_table().vertex(ai_location().level_vertex_id()).game_vertex_id());
	}

	feel_touch.clear			();
	
	for (u32 i=0; i < l_tpALifeLevelChanger->shapes.size(); ++i) {
		CSE_Shape::shape_def	&S = l_tpALifeLevelChanger->shapes[i];
		switch (S.type) {
			case 0 : {
				l_pShape->add_sphere(S.data.sphere);
				break;
			}
			case 1 : {
				l_pShape->add_box(S.data.box);
				break;
			}
		}
	}

	BOOL						bOk = inherited::net_Spawn(DC);
	if (bOk) {
		l_pShape->ComputeBounds	();
		Fvector					P;
		XFORM().transform_tiny	(P,CFORM()->getSphere().P);
		setEnabled				(TRUE);
	}
	g_lchangers.push_back		(this);
	return						(bOk);
}

void CLevelChanger::shedule_Update(u32 dt)
{
	inherited::shedule_Update	(dt);

	const Fsphere				&s = CFORM()->getSphere();
	Fvector						P;
	XFORM().transform_tiny		(P,s.P);
	// While the TAS contact stand-in is in force, the candidates must include every object whose
	// stand-in sphere can touch the shape. The actor is found through its spatial sphere (the visual's),
	// which a frozen world leaves stale, so the radius is widened by the stand-in's radius and by the
	// distance between the physics box's centre and that sphere's centre. The extra candidates add no
	// touch: they still go through feel_touch_contact. The stand-in's radius counts twice, so that the
	// box test's sharp corners are covered unconditionally.
	float						R = s.R;
	if (TASLevelChangeExactContact()) {
		Fvector					centre;
		if (g_actor && TasActorPhysicsCentre(g_actor,centre))
			R					+= 2.f*TasChangerStandInRadius(g_actor) + centre.distance_to(g_actor->spatial.sphere.P);
		else
			R					+= 2.f;
	}
	feel_touch_update			(P,R);

	// A sticky No ends only when the sticky sphere (the superset of the body spheres with a margin, from physics
	// state alone) no longer contacts this changer's shapes: the stand-in leaving first must not end it, or the
	// vanilla body sphere could make a new touch and the default Yes would change the level (spec 5.2).
	if (TASLevelChangeIsSticky(ID())) {
		Fsphere					S;
		S.R						= TasChangerStickyRadius();
		if (!g_actor || !TasActorPhysicsCentre(g_actor,S.P) || !((CCF_Shape*)CFORM())->ContactSphere(S))
			TASLevelChangeLeft	(ID());
	}

	update_actor_invitation		();
}
#include "patrol_path.h"
#include "patrol_path_storage.h"
// A No in an editor world: the session mirrors the box (its effects now, the answer at the next frame top). A
// start-state job fails on the touch instead and nothing answers: the latched answer is dropped and no mirror
// opens. False when neither took it.
static bool tas_editor_reject(LPCSTR name, u16 id)
{
	const bool job					= TasEdSessionJobActive();
	if (!TasEdSessionLevelChangeRejected(name, id))
		return false;
	if (job)
		TASLevelChangeAbort			();
	else
		TasLevelChangeBoxEffects	(true);
	return true;
}

void CLevelChanger::feel_touch_new	(CObject *tpObject)
{
	CActor*			l_tpActor = smart_cast<CActor*>(tpObject);
	VERIFY			(l_tpActor);

	// The replayer's answer (-1: none, today's code runs unchanged). A silent changer never shows the box and
	// ignores a No (spec 5.2).
	const int a = TASLevelChangeDecide(ID(), m_bSilentMode ? TRUE : FALSE, FALSE);
	if (a >= 0 && !m_bSilentMode && TasEdSessionExists()) {
		// An editor world shows no box: Yes ends as today, No does what the box does without the window and
		// the answer follows at the top of the next frame (TASReplayerBeforeFrame).
		if (a == 1) {
			if (TasEdSessionLevelChange(*cName()))	return;
		} else if (tas_editor_reject(*cName(), ID())) {
			m_entrance_time				= Device.fTimeGlobal;
			m_entrance_ms				= Device.dwTimeGlobal;
			return;
		}
	}

	// A silent changer cannot be rejected: a levelchange(0) gate waiting here is answered Yes anyway, and the log
	// says so, because the editor shows the ordinary approved mark.
	if (m_bSilentMode && TasEdSessionExists() && TASLevelChangeWaitingGate() == 0)
		Msg("[tas] level change approved: silent changer '%s' cannot be rejected", *cName());

	// While an editor session exists no level change is sent and no dialog asks for one.
	if(TasEdSessionLevelChange(*cName()))	return;

	if(m_bSilentMode)
	{
		NET_Packet								p;
		p.w_begin								(M_CHANGE_LEVEL);
		p.w										(&m_game_vertex_id,sizeof(m_game_vertex_id));
		p.w										(&m_level_vertex_id,sizeof(m_level_vertex_id));
		p.w_vec3								(m_position);
		p.w_vec3								(m_angles);
		Level().Send							(p,net_flags(TRUE));
	}else{
		Fvector p,r;
		bool b = get_reject_pos(p,r);
		CUIGameSP* pGameSP = smart_cast<CUIGameSP*>(HUD().GetUI()->UIGame());

		if(pGameSP)pGameSP->ChangeLevel(m_game_vertex_id,m_level_vertex_id,m_position,m_angles,p,r,b);
		m_entrance_time		= Device.fTimeGlobal;
		m_entrance_ms		= Device.dwTimeGlobal;
	}
}

bool CLevelChanger::get_reject_pos(Fvector& p, Fvector& r)
{
		p.set(0,0,0);
		r.set(0,0,0);
//--		db.actor:set_actor_position(patrol("t_way"):point(0))
//--		local dir = patrol("t_look"):point(0):sub(patrol("t_way"):point(0))
//--		db.actor:set_actor_direction(-dir:getH())

		if(m_ini_file && m_ini_file->section_exist("pt_move_if_reject"))
		{
			LPCSTR p_name = m_ini_file->r_string("pt_move_if_reject", "path");
			const CPatrolPath*		patrol_path = ai().patrol_paths().path(p_name);
			VERIFY					(patrol_path);
			
			const CPatrolPoint*		pt;
			pt						= &patrol_path->vertex(0)->data();
			p						= pt->position();

			Fvector tmp;
			pt						= &patrol_path->vertex(1)->data();
			tmp.sub					(pt->position(),p);
			tmp.getHP				(r.y,r.x);
			return true;
		}
		return false;
}

BOOL CLevelChanger::feel_touch_contact	(CObject *object)
{
	CActor* actor = smart_cast<CActor*>(object);
	// While a levelchange(0) gate waits or a sticky No exists, a fixed sphere about the actor's physics box replaces the
	// animated visual sphere, which a frozen world cannot reproduce (spec 5.3).
	if (TASLevelChangeExactContact()) {
		Fsphere					S;
		if (!actor || !TasActorPhysicsCentre(actor,S.P))
			return				FALSE;
		S.R						= TasChangerStandInRadius(actor);
		return					((CCF_Shape*)CFORM())->ContactSphere(S);
	}
	// A frozen editor world has no visual sphere to test; the editor's own shape test stands in.
	if (g_tas_world_frozen)
		return					FALSE;
	return	(((CCF_Shape*)CFORM())->Contact(object)) && actor;
}

void CLevelChanger::feel_touch_delete	(CObject* O)
{
	Feel::Touch::feel_touch_delete	(O);
}

// In a TAS run the check interval is measured from the actor's eye point, which is what the camera
// position is in the game and is not reproducible in the frozen world otherwise (spec 5.9).
float CLevelChanger::shedule_Scale		()
{
	if (TASReplayOwnsLevel() && g_actor)
		return g_actor->TasEyePoint().distance_to(Position())/200.f;
	return inherited::shedule_Scale		();
}

// Opts in to the scheduler's frozen pass, so the changer's check keeps running while the world is frozen.
BOOL CLevelChanger::shedule_TasFrozenRun()
{
	return TRUE;
}

void CLevelChanger::update_actor_invitation()
{
	if(m_bSilentMode)						return;
	// The invitation is not repeated while an editor session exists (feel_touch_new took the request),
	// unless a replay owns the level: then the replayer answers the re-ask, as it answers the first touch.
	const bool tas_owns						= !!TASReplayOwnsLevel();
	if(TasEdSessionExists() && !tas_owns)	return;
	xr_vector<CObject*>::iterator it		= feel_touch.begin();
	xr_vector<CObject*>::iterator it_e		= feel_touch.end();

	for(;it!=it_e;++it){
		CActor*			l_tpActor = smart_cast<CActor*>(*it);
		VERIFY			(l_tpActor);

		// While a replay owns the level the 5 s are counted in integer milliseconds, so that the re-ask moment
		// does not depend on float rounding of the time in seconds (the difference is signed, so that a backward jump of the logical clock cannot fire a re-ask at once); otherwise the vanilla float test runs.
		const bool due						= tas_owns ? ((s32)(Device.dwTimeGlobal - m_entrance_ms) > 5000) : (m_entrance_time+5.0f < Device.fTimeGlobal);
		if(due){
			if (tas_owns) {
				const int a = TASLevelChangeDecide(ID(), FALSE, TRUE);
				if (TasEdSessionExists()) {
					// An editor world: no window. No answer (a < 0) asks nothing, as before.
					if (a < 0)
						continue;
					m_entrance_time			= Device.fTimeGlobal;
					m_entrance_ms			= Device.dwTimeGlobal;
					if (a == 1)
						TasEdSessionLevelChange	(*cName());
					else
						tas_editor_reject		(*cName(), ID());
					continue;
				}
			}
			CUIGameSP* pGameSP = smart_cast<CUIGameSP*>(HUD().GetUI()->UIGame());
			Fvector p,r;
			bool b = get_reject_pos(p,r);
			if(pGameSP)pGameSP->ChangeLevel(m_game_vertex_id,m_level_vertex_id,m_position,m_angles,p,r,b);
			m_entrance_time		= Device.fTimeGlobal;
			m_entrance_ms		= Device.dwTimeGlobal;
		}
	}
}