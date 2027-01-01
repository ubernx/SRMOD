#ifndef PH_WORLD_H
#define PH_WORLD_H
#include "Physics.h"

// refs
struct	SGameMtlPair;
class	CPHCommander;
class	CPHCondition;
class	CPHAction;
struct	SPHNetState;
class	CPHSynchronize;
typedef  xr_vector<std::pair<CPHSynchronize*,SPHNetState> > V_PH_WORLD_STATE;
class CPHMesh {
	dGeomID Geom;
public:
	dGeomID GetGeom(){return Geom;}
	void Create(dSpaceID space, dWorldID world);
	void Destroy();
};

#define PHWORLD_SOUND_CACHE_SIZE 8
namespace tased { struct SStateAccess; }

////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////

class CPHWorld	: public pureFrame
#ifdef DEBUG
, public pureRender
#endif
{
	friend struct tased::SStateAccess;
	double						m_start_time												;
	u32							m_delay														;
	u32							m_previous_delay											;
	u32							m_reduce_delay												;
	u32							m_update_delay_count										;
	bool						b_world_freezed												;
	bool						b_processing;
	bool						b_exist;
	static const u32			update_delay=1												;
///	dSpaceID					Space														;

	CPHMesh						Mesh														;
	PH_OBJECT_STORAGE			m_objects													;
	PH_OBJECT_STORAGE			m_freezed_objects											;
	PH_OBJECT_STORAGE			m_recently_disabled_objects									;
	PH_UPDATE_OBJECT_STORAGE	m_update_objects											;
	PH_UPDATE_OBJECT_STORAGE	m_freezed_update_objects									;
	dGeomID						m_motion_ray;
	CPHCommander				*m_commander;
public:
	xr_vector<ISpatial*>		r_spatial;
public:
	u64							m_steps_num													;
	u64							m_seed_base													;	// m_steps_num at the last ResetPhase: QuickStep seeds count from here
	// TAS: the scheduled steps, the ones the frame stepping runs (OnFrame, FrameStep). A side
	// step (an activation shape, a ragdoll, a restrictor resize: a Step called from anywhere
	// else) does not count. In lockstep the solver seed, the auto-disable cycle and the
	// replayer's step clock follow this counter only.
	u64							m_tas_scheduled_steps										;	// since the world was created
	u64							m_tas_scheduled_base										;	// m_tas_scheduled_steps at the last ResetPhase
	bool						b_tas_scheduled_step										;	// set by the frame stepping for the Step it calls next
	bool						b_tas_skip_frame											;	// the next OnFrame runs no step (a same-level load)
	double						m_frame_sum													;
	dReal						m_previous_frame_time										;
	bool						b_frame_mark												;
	dReal						m_frame_time												;
	float						m_update_time												;
	u16							disable_count												;
	float						m_gravity													;
								CPHWorld						()							;
	virtual						~CPHWorld						(){}						;

//IC	dSpaceID					GetSpace						()			{return Space;}	;
IC	bool						Exist							()			{return b_exist ;}
	void						Create							()							;
	void						ResetPhase						()							;
	u64							TASScheduledSteps				() const					;	// scheduled steps since the last ResetPhase
	void						TASSkipNextFrame				()							{b_tas_skip_frame=true;}
	void						SetGravity						(float	g)					;
IC	float						Gravity							()							{return m_gravity;}
	void						AddObject						(CPHObject* object)			;
	void						AddUpdateObject					(CPHUpdateObject* object)	;
	void						AddRecentlyDisabled				(CPHObject* object)			;
	void						RemoveFromRecentlyDisabled		(PH_OBJECT_I i)				;
	void						RemoveObject					(PH_OBJECT_I i)				;
	void						RemoveUpdateObject				(PH_UPDATE_OBJECT_I i)		;
	dGeomID						GetMeshGeom						()							{return Mesh.GetGeom();}
IC	dGeomID						GetMotionRayGeom				()							{return m_motion_ray;}
	void			static		SetStep							(dReal s)					;
	void						Destroy							()							;
IC	float						FrameTime						(bool frame_mark){return b_frame_mark==frame_mark ? m_frame_time :m_previous_frame_time;}
	
	void						FrameStep						(dReal step=0.025f)			;
	void						Step							()							;
	void						StepTouch						()							;
	void						CutVelocity						(float l_limit, float a_limit);
	void						GetState						(V_PH_WORLD_STATE& state)		;
	void 						Freeze							()							;
	void 						UnFreeze						()							;
	void						AddFreezedObject				(CPHObject* obj)			;
	void						RemoveFreezedObject				(PH_OBJECT_I i)				;
	bool 						IsFreezed						()							;
IC	bool						Processing						()							{return b_processing;}
	u32							CalcNumSteps					(u32 dTime)					;
	u16							ObjectsNumber					()							;
	u16							UpdateObjectsNumber				()							;
	void						NetRelcase						(CPhysicsShell* s)			;
	void						AddCall							(CPHCondition*c,CPHAction*a);
#ifdef DEBUG
	virtual void 				OnRender						()							;
#endif
	virtual void				OnFrame							()							;

	DECLARE_SCRIPT_REGISTER_FUNCTION
};
add_to_type_list(CPHWorld)
#undef script_type_list
#define script_type_list save_type_list(CPHWorld)
#endif