#include "stdafx.h"

#include "PHWorld.h"
#include "tri-colliderknoopc/dTriList.h"
#include "PhysicsCommon.h"
#include "Level.h"
#include "ExtendedGeom.h"
#include "draymotions.h"
#include "PHCollideValidator.h"
#include "gamemtllib.h"
#ifdef    DEBUG
#	include "PHDebug.h"
#endif
#include "PHCommander.h"
#include "PHSimpleCalls.h"
#include "PHSynchronize.h"
#include "phnetstate.h"
#include "../TASLockstep.h"
#include "../TASLoadClock.h"
#include "../TASEditorHost.h"
#include "tas_editor/TasEdWorld.h"
#include "tas_editor/TasEdPhysics.h"
#include "tas_editor/TasEdContactDump.h"
#include "tas_editor/TasEdSideContact.h"
//////////////////////////////////////////////////////////////
//////////////CPHMesh///////////////////////////////////////////
///////////////////////////////////////////////////////////
BOOL g_bDebugDumpPhysicsStep				=					0;

void CPHMesh ::Create(dSpaceID space, dWorldID world){
	Geom = dCreateTriList(space, 0, 0);
	
}
/////////////////////////////////////////////////////////////////////////

////////////////////////////////////////////////////////////////////////////

void CPHMesh ::Destroy(){
	
	dGeomDestroy(Geom);
	dTriListClass=-1;

}



////////////////////////////////////////////////////////////////////////////
///////////CPHWorld/////////////////////////////////////////////////////////
///////////////////////////////////////////////////////////////////////////
//#define PH_PLAIN
#ifdef PH_PLAIN
dGeomID plane;
#endif

#ifdef DEBUG 

void CPHWorld::OnRender()
{

	PH_DBG_Render();
}
#endif
CPHWorld::CPHWorld()
{
	disable_count=0;
	m_frame_time=0.f;
	m_previous_frame_time=0.f;
	b_frame_mark=false;
	m_steps_num=0;
	m_seed_base=0;
	m_tas_scheduled_steps=0;
	m_tas_scheduled_base=0;
	b_tas_scheduled_step=false;
	b_tas_skip_frame=false;
	m_frame_sum=0.f;
	m_delay=0; 
	m_previous_delay=0;
	m_reduce_delay=0;
	m_update_delay_count=0;
	b_world_freezed=false;
	b_processing=false;
	m_gravity	=default_world_gravity;
	b_exist=false;
}
void CPHWorld::SetStep(dReal s)
{
	fixed_step											=	s;
	world_cfm											=	CFM(SPRING_S(base_cfm,base_erp,base_fixed_step),DAMPING(base_cfm,base_erp));
	world_erp											=	ERP(SPRING_S(base_cfm,base_erp,base_fixed_step),DAMPING(base_cfm,base_erp));
	world_spring										=	1.0f*SPRING	(world_cfm,world_erp);
	world_damping										=	1.0f*DAMPING(world_cfm,world_erp);
	if(ph_world&&ph_world->Exist())
	{
		float	frame_time					=	Device.fTimeDelta;
		u32		it_number					=	iFloor	(frame_time /fixed_step);
		frame_time							-=	it_number*fixed_step;
		ph_world->m_previous_frame_time		=	frame_time;
		ph_world->m_frame_time				=	frame_time;
	}
	g_tas_lockstep_step_sec								=	fixed_step;
}
void CPHWorld::Create()
{
	dWorldID phWorld=0;
	if (psDeviceFlags.test(mtPhysics))	Device.seqFrameMT.Add	(this,REG_PRIORITY_HIGH);
	else								Device.seqFrame.Add		(this,REG_PRIORITY_LOW);
	g_tas_lockstep_step_sec				=	fixed_step;
	m_commander							=xr_new<CPHCommander>();
	//dVector3 extensions={2048,256,2048};
	/*
	Fbox	level_box		=	Level().ObjectSpace.GetBoundingVolume();
	Fvector level_size,level_center;
	level_box				.	getsize		(level_size);
	level_box				.	getcenter	(level_center);
	dVector3 extensions		=	{ level_size.x ,256.f,level_size.z};
	dVector3 center			=	{level_center.x,0.f,level_center.z};
	*/

#ifdef ODE_SLOW_SOLVER
#else

	dWorldSetAutoEnableDepthSF1(phWorld, 100000000);
	///dWorldSetContactSurfaceLayer(phWorld,0.f);
	//phWorld->contactp.min_depth =0.f;

#endif
	ContactGroup			= dJointGroupCreate(0);		
	dWorldSetGravity		(phWorld, 0,-Gravity(), 0);//-2.f*9.81f
	Mesh.Create				(0,phWorld);
#ifdef PH_PLAIN
	plane=dCreatePlane(Space,0,1,0,0.3f);
#endif

	//const  dReal k_p=2400000.f;//550000.f;///1000000.f;
	//const dReal k_d=200000.f;
	dWorldSetERP(phWorld, ERP(world_spring,world_damping) );
	dWorldSetCFM(phWorld, CFM(world_spring,world_damping));
	//dWorldSetERP(phWorld,  0.2f);
	//dWorldSetCFM(phWorld,  0.000001f);
	disable_count=0;
	m_motion_ray=dCreateRayMotions(0);
	phBoundaries.set(Level().ObjectSpace.GetBoundingVolume());
	phBoundaries.y1-=30.f;
	CPHCollideValidator::Init();
	b_exist=true;
}
void CPHWorld::ResetPhase()
{
	m_frame_time			=	0.f;
	m_previous_frame_time	=	0.f;
	disable_count			=	0;
	m_seed_base				=	m_steps_num;
	m_tas_scheduled_base	=	m_tas_scheduled_steps;
}

u64 CPHWorld::TASScheduledSteps() const
{
	return m_tas_scheduled_steps - m_tas_scheduled_base;
}

// The QuickStep seed of a step, from a step number counted from the last ResetPhase.
static unsigned long tas_step_seed(u64 step)
{
	return (unsigned long)((step * 0x9E3779B97F4A7C15ull) >> 32);
}

/////////////////////////////////////////////////////////////////////////////

void CPHWorld::Destroy()
{
	r_spatial.clear();
	xr_delete(m_commander);
	Mesh.Destroy();
#ifdef PH_PLAIN
	dGeomDestroy(plane);
#endif
#ifdef DEBUG
	PH_DBG_Clear();
#endif
	dGeomDestroy(m_motion_ray);
	dJointGroupEmpty(ContactGroup);
	dJointGroupDestroy(ContactGroup);
	ContactFeedBacks.clear();
	ContactEffectors.clear();
	dCloseODE();
	dCylinderClassUser=-1;
	dRayMotionsClassUser=-1;
	Device.seqFrameMT.Remove	(this);
	Device.seqFrame.Remove		(this);
	b_exist=false;
}
void CPHWorld::SetGravity(float g)
{
	m_gravity				=g;
	dWorldID phWorld		=0;
	dWorldSetGravity		(phWorld, 0,-m_gravity, 0);//-2.f*9.81f

}

static u32 start_time=0;
void CPHWorld::OnFrame()
{
	// A hold frame of the editor simulates nothing (TASEditorHost.h).
	if (g_tas_editor_hold)	return;
	// Msg									("------------- physics: %d / %d",u32(Device.dwFrame),u32(m_steps_num));
	//просчитать полет пуль
	/*
	Device.Statistic->TEST0.Begin		();
	Level().BulletManager().Update		();
	Device.Statistic->TEST0.End			();
	*/
#ifdef DEBUG 
	DBG_DrawFrameStart();
	DBG_DrawStatBeforeFrameStep();
#endif
	Device.Statistic->Physics.Begin		();
	if (b_tas_skip_frame)
	{
		// A same-level load ran in this frame: no step, so that the actor is handed to a script
		// after the same number of steps as after a full load (whose loading frames step nothing).
		b_tas_skip_frame				=	false;
	}
	else if (TASLockstepActive() && !IsFreezed() && Device.fTimeDelta > 0.f)
	{
		// TAS proof switch (tas_editor/TasEdSideContact.h): a neighbour's contact between two ticks.
		if (g_tas_sidecontact_poison_from >= 0)	TasEdSideContactPoison(false);
		FPU::m24r						();
		b_processing					=	true;
		start_time						=	Device.dwTimeGlobal;
		m_frame_time					=	0.f;
		m_previous_frame_time			=	0.f;
		// TAS editor, frozen world: the cost count of the joined dead ragdolls (logging only, design
		// 2026-12-01-tas-corpse-ragdoll-prediction, 11).
		if (g_tas_world_frozen)			TasEdPhysStepsBegin();
		for (int i = 0; i < g_tas_lockstep; ++i)
		{
			b_tas_scheduled_step		=	true;
			Step						();
		}
		b_processing					=	false;
		// TAS editor, frozen world (design 2026-11-27-tas-physics-prediction, 4.3, 4.6): the tick's end, after
		// its physics and before the next frame's top takes the sample (device.cpp:727): the ghosts' samples
		// and ends, the moved notices, the visuals of the joined shells. Outside the processing, so that a
		// ghost's end may deactivate its shell.
		if (g_tas_world_frozen)			TasEdPhysTickEnd();
	}
	else
		FrameStep						(Device.fTimeDelta);
	Device.Statistic->Physics.End		();
#ifdef DEBUG
	DBG_DrawStatAfterFrameStep();

#endif
}

//////////////////////////////////////////////////////////////////////////////
//static dReal frame_time=0.f;
void CPHWorld::Step()
{
#ifdef DEBUG
	dbg_reused_queries_per_step	=0			;
	dbg_new_queries_per_step	=0			;
#endif
	
	VERIFY(b_processing||IsFreezed());
	// TAS (tas_editor/TasEdSideContact.h): a step is running.
	++g_tas_ph_step_depth;

	PH_OBJECT_I			i_object;
	PH_UPDATE_OBJECT_I	i_update_object;

	// TAS editor, frozen world (spec 7.3, W2; design 2026-11-27-tas-physics-prediction, 4.2): only the
	// simulated set (the actor's character, the ghost projectiles and the joined shells,
	// TasEdPhysSimulates) collides, is tuned, stepped and updated; the update objects and the world
	// commander are skipped. Not while the engine has frozen the world itself (activation steps), which
	// steps the unfrozen objects alone anyway; the world commander is skipped in those side steps of a
	// frozen tick too. Every skipped object of the collide, tune, step and update loops and every skipped
	// update object is counted (ph_skipped).
	const bool			tas_frozen		=	!!g_tas_world_frozen && !IsFreezed();

	// TAS: in lockstep a side step (one the frame stepping did not call) leaves the scheduled
	// counter, the auto-disable cycle and the replayer's step clock alone, and every step takes
	// its solver seed from the scheduled steps since the last ResetPhase. A Step nested in a
	// scheduled one is a side step too, so the mark is taken and cleared here.
	const bool			tas_scheduled	=	b_tas_scheduled_step;
	b_tas_scheduled_step				=	false;
	const bool			tas_lockstep	=	!!TASLockstepActive();
	const bool			tas_side_step	=	tas_lockstep && !tas_scheduled;

	if(!tas_side_step)
	{
		if(disable_count==0)
		{
			disable_count=worldDisablingParams.objects_params.L2frames;
			for(i_object=m_recently_disabled_objects.begin();m_recently_disabled_objects.end() != i_object;)
			{
				CPHObject* obj=(*i_object);
				// TAS editor, frozen world (design 2026-11-27-tas-physics-prediction, 4.2): the pass writes
				// m_check_count and the list membership, which no checkpoint holds for an object outside
				// the simulated set, so a frozen tick runs it for simulated objects only.
				if(!tas_frozen || TasEdPhysCheckRecentlyDisabled(obj))	obj->check_recently_deactivated();
				++i_object;
			}
		}
		--disable_count;
	}

	++m_steps_num;
	if(tas_scheduled)	++m_tas_scheduled_steps;
	const unsigned long	step_seed		=	tas_lockstep ? tas_step_seed(TASScheduledSteps()) : tas_step_seed(m_steps_num - m_seed_base);
	dQuickStepSetRandomSeed(step_seed);
	dQuickStepSetStockShuffle(!TASSolverSeeded());	// without a replay the order and the draws of the stock solver
	if(g_tas_contact_dump)	TasEdContactDumpStepBegin(TASScheduledSteps(),step_seed,tas_scheduled);
	// TAS proof switch (tas_editor/TasEdSideContact.h): a neighbour's contact inside the step.
	if(tas_scheduled && g_tas_sidecontact_poison_from>=0)	TasEdSideContactPoison(true);
	Device.Statistic->ph_collision.Begin	();

	// TAS editor, frozen world (design 2026-11-27-tas-physics-prediction, 4.1): a joinable shell an engine
	// path other than a contact woke since the last step (the real fake missile of a live throw whose
	// reject a frozen tick handles) joins before anything of this step writes it.
	if(tas_frozen)
	{
		for(i_object=m_objects.begin();m_objects.end() != i_object;)
		{
			CPHObject* obj=(*i_object);
			++i_object;
			TasEdPhysJoinActivated(obj);
		}
	}

	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{
		CPHObject* obj=(*i_object);
		if(!tas_frozen || TasEdPhysSimulates(obj))	obj->Collide();
		else										TasEdWorldCountPhSkipped();

		++i_object;
	}
	Device.Statistic->ph_collision.End	();

#ifdef DEBUG
	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{
		CPHObject* obj=(*i_object);
		DBG_DrawPHObject(obj);
		++i_object;
	}
#endif

	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{	
		CPHObject* obj=(*i_object);
		++i_object;
		if(tas_frozen && !TasEdPhysSimulates(obj))	{ TasEdWorldCountPhSkipped(); continue; }
		obj->PhTune(fixed_step);
	}

	for(i_update_object=m_update_objects.begin();m_update_objects.end() != i_update_object;)
	{	CPHUpdateObject* obj=(*i_update_object);
		++i_update_object;
		if(tas_frozen)	{ TasEdWorldCountPhSkipped(); continue; }
		obj->PhTune(fixed_step);
	}

	Device.Statistic->ph_core.Begin		();
#ifdef DEBUG
	dbg_bodies_num=0;
	dbg_joints_num=0;
	dbg_islands_num=0;
#endif
//////////////////////////////////////////////////////////////////////
	if(!g_tas_world_frozen)	m_commander				->update();
	if(g_tas_contact_dump)	TasEdContactDumpBeforeSolve();
//////////////////////////////////////////////////////////////////////
	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{	
		CPHObject* obj=(*i_object);
		++i_object;
		if(tas_frozen && !TasEdPhysSimulates(obj))	{ TasEdWorldCountPhSkipped(); continue; }
#ifdef DEBUG
		if(ph_dbg_draw_mask.test(phDbgDrawObjectStatistics))
		{
			if(obj->Island().IsActive())
			{
				dbg_islands_num++;
				dbg_joints_num+=obj->Island().nj;
				dbg_bodies_num+=obj->Island().nb;
			}
		}
#endif

		obj->IslandStep(fixed_step);
	}

	Device.Statistic->ph_core.End		();
	if(g_tas_contact_dump)	TasEdContactDumpAfterSolve();


	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{
		CPHObject* obj=(*i_object);
		++i_object;
		if(tas_frozen && !TasEdPhysSimulates(obj))	{ TasEdWorldCountPhSkipped(); continue; }
		obj->IslandReinit();
		obj->PhDataUpdate(fixed_step);
		obj->spatial_move();
	}

	for(i_update_object=m_update_objects.begin();m_update_objects.end() != i_update_object;)
	{	CPHUpdateObject* obj=*i_update_object;
	++i_update_object;
	if(tas_frozen)	{ TasEdWorldCountPhSkipped(); continue; }
	obj->PhDataUpdate(fixed_step);
	}
#ifdef DEBUG
	dbg_contacts_num=ContactGroup->num;
#endif
	if(g_tas_contact_dump)	TasEdContactDumpStepEnd();
	dJointGroupEmpty(ContactGroup);//this is to be called after PhDataUpdate!!!-the order is critical!!!
	ContactFeedBacks.empty();
	ContactEffectorsRewind();



	if(physics_step_time_callback && !tas_side_step) 
	{
		physics_step_time_callback(start_time,start_time+u32(fixed_step*1000));	
		start_time += u32(fixed_step*1000);
	};
	--g_tas_ph_step_depth;


}

void CPHWorld::StepTouch()
{
	PH_OBJECT_I			i_object;
	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{
		CPHObject* obj=(*i_object);
		obj->Collide();

		++i_object;
	}

	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{
		CPHObject* obj=(*i_object);
		++i_object;
		obj->Island().Enable();
	}
	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{
		CPHObject* obj=(*i_object);
		++i_object;
		obj->IslandReinit();
		obj->spatial_move();
	}
	dJointGroupEmpty(ContactGroup);
	ContactFeedBacks.empty();
	ContactEffectorsRewind();
}

u32 CPHWorld::CalcNumSteps (u32 dTime)
{
	if (dTime < m_frame_time*1000) return 0;
	u32 res = iCeil((float(dTime) - m_frame_time*1000) / (fixed_step*1000));
//	if (dTime < fixed_step*1000) return 0;
//	u32 res = iFloor((float(dTime) / 1000 / fixed_step)+0.5f);
	return res;
};

void CPHWorld::FrameStep(dReal step)
{
	if(IsFreezed())		return;
	
	VERIFY		(_valid(step))	;
	step	*=	phTimefactor	;
	// compute contact joints and forces

	//step+=astep;

	//const  dReal k_p=24000000.f;//550000.f;///1000000.f;
	//const dReal k_d=400000.f;
	u32 it_number;
	float frame_time=m_frame_time;
	frame_time+=step;
	//m_frame_sum+=step;
#ifdef DEBUG
	if(ph_dbg_draw_mask.test(phDbgDrawObjectStatistics))
	{
		static float dbg_iterations=0.f;
		dbg_iterations=dbg_iterations*0.9f+step/fixed_step*0.1f;
		b_processing=true;
		DBG_OutText("phys steps per frame %2.1f",dbg_iterations);
		b_processing=false;
	}
#endif
	if(!(frame_time<fixed_step))
	{
		it_number				=	iFloor	(frame_time/fixed_step);
		frame_time				-=	it_number*fixed_step;
		m_previous_frame_time	=	m_frame_time;
		m_frame_time			=	frame_time;
		b_frame_mark			=	!b_frame_mark;
	}
	else
	{
		m_frame_time=	frame_time;
		return		;
	}
	//for(UINT i=0;i<(m_reduce_delay+1);++i)
	b_processing=true;

	start_time = Device.dwTimeGlobal;// - u32(m_frame_time*1000);
	if(g_bDebugDumpPhysicsStep&&it_number>20)Msg("!!!TOO MANY PHYSICS STEPS PER FRAME = %d !!!",it_number);
	for(UINT i=0; i<it_number;++i)
	{
		b_tas_scheduled_step	=	true;
		Step();
	}
	b_processing=false;
}

void CPHWorld::AddObject(CPHObject* object){
	m_objects.push_back(object);
	//xr_list <CPHObject*> ::iterator i= m_objects.end();
	//return (--m_objects.end());
};
void CPHWorld::AddRecentlyDisabled(CPHObject* object)
{
	m_recently_disabled_objects.push_back(object);
}
void CPHWorld::RemoveFromRecentlyDisabled(PH_OBJECT_I i)
{
	m_recently_disabled_objects.erase(i);
}

void CPHWorld::AddUpdateObject(CPHUpdateObject* object)
{
//.	if(object->IsFreezed())m_freezed_update_objects.erase(i);
	m_update_objects.push_back(object);
}

void CPHWorld::RemoveUpdateObject(PH_UPDATE_OBJECT_I i)
{
	m_update_objects.erase(i);
}

void CPHWorld::RemoveObject(PH_OBJECT_I i){
	m_objects.erase((i));
};

void CPHWorld::AddFreezedObject(CPHObject* obj)
{
	m_freezed_objects.push_back(obj);
}

void CPHWorld::RemoveFreezedObject(PH_OBJECT_I i)
{
	m_freezed_objects.erase(i);
}
void CPHWorld::Freeze()
{
	R_ASSERT2(!b_world_freezed,"already freezed!!!");
	m_freezed_objects.move_items(m_objects);
	PH_OBJECT_I iter=m_freezed_objects.begin(),
		e=	m_freezed_objects.end()	;
	
	for(; e != iter;++iter)
		(*iter)->FreezeContent();
	m_freezed_update_objects.move_items(m_update_objects);
	b_world_freezed=true;
}
void CPHWorld::UnFreeze()
{
	R_ASSERT2(b_world_freezed,"is not freezed!!!");
	PH_OBJECT_I iter=m_freezed_objects.begin(),
		e=	m_freezed_objects.end()	;
	for(; e != iter;++iter)
		(*iter)->UnFreezeContent();
	m_objects.move_items(m_freezed_objects);
	m_update_objects.move_items(m_freezed_update_objects);
	b_world_freezed=false;
}
bool CPHWorld::IsFreezed()
{
	return b_world_freezed;
}

void CPHWorld::CutVelocity(float l_limit,float a_limit)
{
	PH_OBJECT_I			i_object;
	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{
		CPHObject* obj=(*i_object);
		obj->CutVelocity(l_limit,a_limit);
		++i_object;
	}
}
void CPHWorld::NetRelcase(CPhysicsShell *s)
{
	CPHReqComparerHasShell c(s);
	m_commander->remove_calls(&c);
}
void CPHWorld::AddCall(CPHCondition*c,CPHAction*a)
{
	m_commander->add_call(c,a);
}
u16 CPHWorld::ObjectsNumber()
{
	return m_objects.count();
}
u16 CPHWorld::UpdateObjectsNumber()
{
	return m_update_objects.count();
}
void CPHWorld::GetState(V_PH_WORLD_STATE& state)
{
	state.clear();
	PH_OBJECT_I			i_object;
	for(i_object=m_objects.begin();m_objects.end() != i_object;)
	{
		CPHObject* obj=(*i_object);
		const u16 els=obj->get_elements_number();
		for(u16 i=0;els>i;++i)
		{
			std::pair<CPHSynchronize*,SPHNetState> s;
			s.first=obj->get_element_sync(i);
			s.first->get_State(s.second);
			state.push_back(s);
		}
		++i_object;
	}	
}