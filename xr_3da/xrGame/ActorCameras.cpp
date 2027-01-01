#include "stdafx.h"
#include "Actor.h"
#include "../CameraBase.h"
#ifdef DEBUG
#include "PHDebug.h"
#endif
#include "hit.h"
#include "PHDestroyable.h"
#include "Car.h"

#include "Weapon.h"
#include "Inventory.h"

#include "SleepEffector.h"
#include "ActorEffector.h"
#include "level.h"
#include "../cl_intersect.h"
#include "gamemtllib.h"
#include "elevatorstate.h"
#include "CharacterPhysicsSupport.h"
#include "EffectorShot.h"
#include "phcollidevalidator.h"
#include "PHShell.h"
#include "../Strafebot.h"
void CActor::cam_Set	(EActorCameras style)
{
	CCameraBase* old_cam = cam_Active();
	cam_active = style;
	old_cam->OnDeactivate();
	cam_Active()->OnActivate(old_cam);
}

// Strafebot: directly write the first-eye camera yaw.
// Implemented here (not inline in Actor.h) because CCameraBase is only
// forward-declared in Actor.h; this TU has the full definition via CameraBase.h.
void CActor::set_camera_yaw(float yaw)
{
	cam_Active()->yaw = yaw;
}

void CActor::set_camera_pitch(float pitch)
{
	cam_Active()->pitch = pitch;
}

// Reads the active camera yaw (radians).
// Implemented here because CCameraBase is only forward-declared in Actor.h.
float CActor::get_camera_yaw()
{
	return cam_Active()->yaw;
}

float CActor::get_camera_pitch()
{
	return cam_Active()->pitch;
}

// Direct physics airborne query: no mcFall grace period (0.2 s delay).
// Environment() switches to peInAir the instant the character leaves the ground.
bool CActor::get_physics_airborne() const
{
	CCharacterPhysicsSupport* ph = character_physics_support();
	if (!ph || !ph->movement()) return false;
	return ph->movement()->Environment() == CPHMovementControl::peInAir;
}

// Strafebot accessors. The engine-side controller reads the actor's physics character through
// these CEntityAlive virtuals because it cannot include Actor.h or the physics headers. Each one
// tolerates a missing physics support, movement control or character: the output is then zeroed
// and the inert default of CEntityAlive is returned, and no physics call is made.
static CPHCharacter* sb_physics_character(const CActor* actor)
{
	CCharacterPhysicsSupport* ph = actor->character_physics_support();
	if (!ph || !ph->movement()) return NULL;
	return ph->movement()->PHCharacter();
}

// Raw body position after the last physics step, as CPHCharacter::GetPosition returns it
// (y minus the capsule radius). Not Position(): in lockstep that is an interpolated sample.
void CActor::get_physics_body_position(Fvector& pos) const
{
	CPHCharacter* ch = sb_physics_character(this);
	if (!ch) { pos.set(0.f, 0.f, 0.f); return; }
	ch->GetPosition(pos);
}

// The control vector the physics currently holds, with its magnitude (the dead band of
// CPHActorCharacter::SetAcceleration decides when it changes).
void CActor::get_physics_control_accel(Fvector& accel) const
{
	CPHCharacter* ch = sb_physics_character(this);
	if (!ch) { accel.set(0.f, 0.f, 0.f); return; }
	accel = ch->ControlAccel();
}

// The body position recorded by the physics when the current jump started.
bool CActor::get_physics_jump_depart(Fvector& pos) const
{
	CPHCharacter* ch = sb_physics_character(this);
	if (!ch) { pos.set(0.f, 0.f, 0.f); return false; }
	ch->JumpDepartPosition(pos);
	return true;
}

// True while the character exists, is enabled and is in its jump state (b_jumping or b_jump).
bool CActor::get_physics_jumping() const
{
	CCharacterPhysicsSupport* ph = character_physics_support();
	if (!ph || !ph->movement()) return false;
	return ph->movement()->JumpState();
}

float CActor::get_physics_mass() const
{
	CPHCharacter* ch = sb_physics_character(this);
	return ch ? ch->Mass() : 0.f;
}

float CActor::get_physics_air_control() const
{
	CPHCharacter* ch = sb_physics_character(this);
	return ch ? ch->AirControlFactor() : 0.f;
}

// The yaw g_cl_CheckControls rotates the control vector by; it follows the camera only while
// mstate_real has a movement bit, so the strafebot reads it instead of assuming the camera yaw.
float CActor::get_model_yaw() const
{
	return r_model_yaw;
}

// The destination of the model yaw turn g_cl_Orientate runs without a movement bit (the turn bit is mcTurn of
// mstate_real); the strafebot's free regime replicates that turn after a lift exit.
float CActor::get_model_yaw_dest() const
{
	return r_model_yaw_dest;
}

// TAS lift primer: the raw jump lockout timer; CanJump accepts a jump only with it at 0 or below.
float CActor::get_jump_time() const
{
	return m_fJumpTime;
}

// TAS lift primer: every term of CanJump (Actor_Movement.cpp) except the timer.
bool CActor::get_jump_blocked() const
{
	CCharacterPhysicsSupport* ph = character_physics_support();
	if (ph && ph->movement() && ph->movement()->PHCapture()) return true;
	return (mstate_real & mcJump) != 0 || m_bJumpKeyPressed || m_bZoomAimingMode;
}

// The hit slow-motion factor g_Physics scales the control vector by (1 - hit_slowmo).
float CActor::get_hit_slowmo() const
{
	return hit_slowmo;
}

// TAS lift watch (design 2026-12-04-tas-elevator-optimizations, 9): read-only, as the strafebot accessors.
bool CActor::get_physics_character_exists() const
{
	CCharacterPhysicsSupport* ph = character_physics_support();
	return ph && ph->movement() && ph->movement()->CharacterExist();
}

float CActor::get_health() const
{
	return GetfHealth();
}

// The health the contact of the last movement update would take: (contact speed - min crash speed) /
// (max - min) above the min crash speed, plus an injurious material (CPHMovementControl::Calculate).
float CActor::get_contact_health_lost() const
{
	CCharacterPhysicsSupport* ph = character_physics_support();
	if (!ph || !ph->movement()) return 0.f;
	return ph->movement()->gcontact_HealthLost;
}

float CActor::get_contact_speed() const
{
	CCharacterPhysicsSupport* ph = character_physics_support();
	if (!ph || !ph->movement()) return 0.f;
	return ph->movement()->GetContactSpeed();
}
float CActor::f_Ladder_cam_limit=1.f;
void CActor::cam_SetLadder()
{
	CCameraBase* C			= cameras[eacFirstEye];
	g_LadderOrient			();
	float yaw				= (-XFORM().k.getH());
	float &cam_yaw			= C->yaw;
	float delta_yaw			= angle_difference_signed(yaw,cam_yaw);

	if(-f_Ladder_cam_limit<delta_yaw&&f_Ladder_cam_limit>delta_yaw)
	{
		yaw					= cam_yaw+delta_yaw;
		float lo			= (yaw-f_Ladder_cam_limit);
		float hi			= (yaw+f_Ladder_cam_limit);
		C->lim_yaw[0]		= lo;
		C->lim_yaw[1]		= hi;
		C->bClampYaw		= true;
	}
}
void CActor::camUpdateLadder(float dt)
{
	if(!character_physics_support()->movement()->ElevatorState())
															return;
	if(cameras[eacFirstEye]->bClampYaw) return;
	float yaw				= (-XFORM().k.getH());

	float & cam_yaw			= cameras[eacFirstEye]->yaw;
	float delta				= angle_difference_signed(yaw,cam_yaw);

	if(-0.05f<delta&&0.05f>delta)
	{
		yaw									= cam_yaw+delta;
		float lo							= (yaw-f_Ladder_cam_limit);
		float hi							= (yaw+f_Ladder_cam_limit);
		cameras[eacFirstEye]->lim_yaw[0]	= lo;
		cameras[eacFirstEye]->lim_yaw[1]	= hi;
		cameras[eacFirstEye]->bClampYaw		= true;
	}else{
		cam_yaw								+= delta * _min(dt*10.f,1.f) ;
	}

	CElevatorState* es = character_physics_support()->movement()->ElevatorState();
	if(es && es->State()==CElevatorState::clbClimbingDown)
	{
		float &cam_pitch					= cameras[eacFirstEye]->pitch;
		const float ldown_pitch				= cameras[eacFirstEye]->lim_pitch.y;
		float delta							= angle_difference_signed(ldown_pitch,cam_pitch);
		if(delta>0.f)
			cam_pitch						+= delta* _min(dt*10.f,1.f) ;
	}
}

void CActor::cam_UnsetLadder()
{
	CCameraBase* C			= cameras[eacFirstEye];
	C->lim_yaw[0]			= 0;
	C->lim_yaw[1]			= 0;
	C->bClampYaw			= false;
}
float CActor::CameraHeight()
{
	Fvector						R;
	character_physics_support()->movement()->Box().getsize		(R);
	return						m_fCamHeightFactor*R.y;
}

IC float viewport_near(float& w, float& h)
{
	w = 2.f*VIEWPORT_NEAR*tan(deg2rad(Device.fFOV)/2.f);
	h = w*Device.fASPECT;
	float	c	= _sqrt					(w*w + h*h);
	return	_max(_max(VIEWPORT_NEAR,_max(w,h)),c);
}

ICF void calc_point(Fvector& pt, float radius, float depth, float alpha)
{
	pt.x	= radius*_sin(alpha);
	pt.y	= radius+radius*_cos(alpha);
	pt.z	= depth;
}

ICF BOOL test_point(xrXRC& xrc, const Fmatrix& xform, const Fmatrix33& mat, const Fvector& ext, float radius, float angle)
{
	Fvector				pt;
	calc_point			(pt,radius,VIEWPORT_NEAR/2,angle);
	xform.transform_tiny(pt);

	CDB::RESULT* it	=xrc.r_begin();
	CDB::RESULT* end=xrc.r_end	();
	for (; it!=end; it++)	{
		CDB::RESULT&	O	= *it;
		if (GMLib.GetMaterialByIdx(O.material)->Flags.is(SGameMtl::flPassable)) continue;
		if (CDB::TestBBoxTri(mat,pt,ext,O.verts,FALSE))
			return		TRUE;
	}
	return FALSE;
}

#include "physics.h"
#include "PHActivationShape.h"
#include "debug_renderer.h"
// The eye point of cam_Update, recomputed with the same expression from the current state. It
// leaves fPrevCamPos and the roll alone: it is called between frames, where no time has passed.
void CActor::TasRefreshEyePoint()
{
	Fvector point={0,CameraHeight(),0};
	Fmatrix xform;
	xform.setXYZ		(0,r_torso.yaw,0);
	xform.translate_over(XFORM().c);
	if (!fis_zero(r_torso.roll))
		calc_point		(point,point.y*0.5f,0,r_torso.roll/2.f);
	float flCurrentPlayerY	= xform.c.y;
	if ((character_physics_support()->movement()->Environment()==peOnGround) && (flCurrentPlayerY-fPrevCamPos>0)){
		float prev			= fPrevCamPos;
		if (prev > flCurrentPlayerY)
			prev			= flCurrentPlayerY;
		if (flCurrentPlayerY-prev>0.2f)
			prev			= flCurrentPlayerY-0.2f;
		point.y				+= prev-flCurrentPlayerY;
	}
	xform.transform_tiny	(point);
	m_tas_eye_point			= point;
}

void CActor::cam_Update(float dt, float fFOV)
{
	// tas_strafebot_smoothcam: in a holder the holder's camera is in the device, not the actor's first-person view.
	if(m_holder)		StrafebotSmoothCamView(FALSE);
	if(m_holder)		return;

	if(mstate_real & mcClimb&&cam_active!=eacFreeLook)
		camUpdateLadder(dt);

	Fvector point={0,CameraHeight(),0}, dangle={0,0,0};
	

	Fmatrix				xform,xformR;
	xform.setXYZ		(0,r_torso.yaw,0);
	xform.translate_over(XFORM().c);

	// lookout
	if (this == Level().CurrentControlEntity())
	{
		if (!fis_zero(r_torso_tgt_roll)){
			Fvector src_pt,tgt_pt;
			float radius		= point.y*0.5f;
			float alpha			= r_torso_tgt_roll/2.f;
			float dZ			= ((PI_DIV_2-((PI+alpha)/2)));
			calc_point			(tgt_pt,radius,0,alpha);
			src_pt.set			(0,tgt_pt.y,0);
			// init valid angle
			float valid_angle	= alpha;
			// xform with roll
			xformR.setXYZ		(-r_torso.pitch,r_torso.yaw,-dZ);
			Fmatrix33			mat; 
			mat.i				= xformR.i;
			mat.j				= xformR.j;
			mat.k				= xformR.k;
			// get viewport params
			float w,h;
			float c				= viewport_near(w,h); w/=2.f;h/=2.f;
			// find tris
			Fbox box;
			box.invalidate		();
			box.modify			(src_pt);
			box.modify			(tgt_pt);
			box.grow			(c);

			// query
			Fvector				bc,bd		;
			Fbox				xf			; 
			xf.xform			(box,xform)	;
			xf.get_CD			(bc,bd)		;

			xrXRC				xrc			;
			xrc.box_options		(0)			;
			xrc.box_query		(Level().ObjectSpace.GetStaticModel(), bc, bd)		;
			u32 tri_count		= xrc.r_count();
			if (tri_count)		{
				float da		= 0.f;
				BOOL bIntersect	= FALSE;
				Fvector	ext		= {w,h,VIEWPORT_NEAR/2};
				if (test_point(xrc,xform,mat,ext,radius,alpha)){
					da			= PI/1000.f;
					if (!fis_zero(r_torso.roll))
						da		*= r_torso.roll/_abs(r_torso.roll);
					float angle;
					for (angle=0.f; _abs(angle)<_abs(alpha); angle+=da)
						if (test_point(xrc,xform,mat,ext,radius,angle)) { bIntersect=TRUE; break; } 
						valid_angle	= bIntersect?angle:alpha;
				} 
			}
			r_torso.roll		= valid_angle*2.f;
			r_torso_tgt_roll	= r_torso.roll;
		}
		else
		{	
			r_torso_tgt_roll = 0.f;
			r_torso.roll = 0.f;
		}
	}
	if (!fis_zero(r_torso.roll))
	{
		float radius		= point.y*0.5f;
		float valid_angle	= r_torso.roll/2.f;
		calc_point			(point,radius,0,valid_angle);
		dangle.z			= (PI_DIV_2-((PI+valid_angle)/2));
	}

	float flCurrentPlayerY	= xform.c.y;

	// Smooth out stair step ups
	if ((character_physics_support()->movement()->Environment()==peOnGround) && (flCurrentPlayerY-fPrevCamPos>0)){
		fPrevCamPos			+= dt*1.5f;
		if (fPrevCamPos > flCurrentPlayerY)
			fPrevCamPos		= flCurrentPlayerY;
		if (flCurrentPlayerY-fPrevCamPos>0.2f)
			fPrevCamPos		= flCurrentPlayerY-0.2f;
		point.y				+= fPrevCamPos-flCurrentPlayerY;
	}else{
		fPrevCamPos			= flCurrentPlayerY;
	}
	float _viewport_near			= VIEWPORT_NEAR;
	// calc point
	xform.transform_tiny			(point);
	m_tas_eye_point					= point;

	CCameraBase* C					= cam_Active();

	if(eacFirstEye == cam_active)
	{
//		CCameraBase* C				= cameras[eacFirstEye];
	
		xrXRC						xrc			;
		xrc.box_options				(0)			;
		xrc.box_query				(Level().ObjectSpace.GetStaticModel(), point, Fvector().set(VIEWPORT_NEAR,VIEWPORT_NEAR,VIEWPORT_NEAR) );
		u32 tri_count				= xrc.r_count();
		if (tri_count)
		{
			_viewport_near			= 0.01f;
		}
		else
		{
			xr_vector<ISpatial*> ISpatialResult;
			g_SpatialSpacePhysic->q_box(ISpatialResult, 0, STYPE_PHYSIC, point, Fvector().set(VIEWPORT_NEAR,VIEWPORT_NEAR,VIEWPORT_NEAR));
			for (u32 o_it=0; o_it<ISpatialResult.size(); o_it++)
			{
				CPHShell*		pCPHS= smart_cast<CPHShell*>(ISpatialResult[o_it]);
				if (pCPHS)
				{
					_viewport_near			= 0.01f;
					break;
				}
			}
		}
	}
/*
	{
		CCameraBase* C				= cameras[eacFirstEye];
		float oobox_size			= 2*VIEWPORT_NEAR;


		Fmatrix						_rot;
		_rot.k						= C->vDirection;
		_rot.c						= C->vPosition;
		_rot.i.crossproduct			(C->vNormal,	_rot.k);
		_rot.j.crossproduct			(_rot.k,		_rot.i);

		
		Fvector						vbox; 
		vbox.set					(oobox_size, oobox_size, oobox_size);


		Level().debug_renderer().draw_aabb  (C->vPosition, 0.05f, 0.051f, 0.05f, D3DCOLOR_XRGB(0,255,0));
		Level().debug_renderer().draw_obb  (_rot, Fvector().div(vbox,2.0f), D3DCOLOR_XRGB(255,0,0));

		dMatrix3					d_rot;
		PHDynamicData::FMXtoDMX		(_rot, d_rot);

		CPHActivationShape			activation_shape;
		activation_shape.Create		(point, vbox, this);

		dBodySetRotation			(activation_shape.ODEBody(), d_rot);

		CPHCollideValidator::SetDynamicNotCollide(activation_shape);
		activation_shape.Activate	(vbox,1,1.f,0.0F);

		point.set					(activation_shape.Position());
		
		activation_shape.Destroy	();
	}
*/
	C->Update						(point,dangle);
	C->f_fov						= fFOV;
	if(eacFirstEye != cam_active)
	{
		cameras[eacFirstEye]->Update	(point,dangle);
		cameras[eacFirstEye]->f_fov		= fFOV;
	}
	
	if( psActorFlags.test(AF_PSP) )
	{
		Cameras().Update			(C);
	}else
	{
		Cameras().Update			(cameras[eacFirstEye]);
	}
	// tas_strafebot_smoothcam: the render offset passes through the same direction filter as the update above
	// (CCameraManager::Update: psCamInert, none for a camera with a rigid direction).
	{
		CCameraBase* updated			= psActorFlags.test(AF_PSP) ? C : cameras[eacFirstEye];
		StrafebotSmoothCamCameraUpdate	(updated->m_Flags.is(CCameraBase::flDirectionRigid) ? 0.f : psCamInert);
	}

	fCurAVelocity			= vPrevCamDir.sub(cameras[eacFirstEye]->vDirection).magnitude()/Device.fTimeDelta;
	vPrevCamDir				= cameras[eacFirstEye]->vDirection;

	// tas_strafebot_smoothcam: whether this call puts the actor's first-person camera into the device.
	BOOL first_person_view		= FALSE;
	if (Level().CurrentEntity() == this)
	{
		Level().Cameras().Update	(C);
		if(eacFirstEye == cam_active && !Level().Cameras().GetCamEffector(cefDemo)){
			Cameras().ApplyDevice	(_viewport_near);
			first_person_view		= TRUE;
		}
	}
	StrafebotSmoothCamView		(first_person_view);
}

// shot effector stuff
void CActor::update_camera (CCameraShotEffector* effector)
{
	if (!effector) return;
	//	if (Level().CurrentViewEntity() != this) return;

	CCameraBase* pACam = cam_FirstEye();
	if (!pACam) return;

	if (pACam->bClampPitch)
	{
		while (pACam->pitch < pACam->lim_pitch[0])
			pACam->pitch += PI_MUL_2;
		while (pACam->pitch > pACam->lim_pitch[1])
			pACam->pitch -= PI_MUL_2;
	};

	effector->ApplyLastAngles(&(pACam->pitch), &(pACam->yaw));

	if (pACam->bClampYaw)	clamp(pACam->yaw,pACam->lim_yaw[0],pACam->lim_yaw[1]);
	if (pACam->bClampPitch)	clamp(pACam->pitch,pACam->lim_pitch[0],pACam->lim_pitch[1]);
}


#ifdef DEBUG
void dbg_draw_frustum (float FOV, float _FAR, float A, Fvector &P, Fvector &D, Fvector &U);
extern	Flags32	dbg_net_Draw_Flags;

void CActor::OnRender	()
{
	if (!bDebug)				return;

	if ((dbg_net_Draw_Flags.is_any((1<<5))))
		character_physics_support()->movement()->dbg_Draw	();

	OnRender_Network();

	inherited::OnRender();
}
#endif
/*
void CActor::LoadShootingEffector (LPCSTR section)
{

	if(!m_pShootingEffector) 
		m_pShootingEffector = xr_new<SShootingEffector>();


	m_pShootingEffector->ppi.duality.h		= pSettings->r_float(section,"duality_h");
	m_pShootingEffector->ppi.duality.v		= pSettings->r_float(section,"duality_v");
	m_pShootingEffector->ppi.gray				= pSettings->r_float(section,"gray");
	m_pShootingEffector->ppi.blur				= pSettings->r_float(section,"blur");
	m_pShootingEffector->ppi.noise.intensity	= pSettings->r_float(section,"noise_intensity");
	m_pShootingEffector->ppi.noise.grain		= pSettings->r_float(section,"noise_grain");
	m_pShootingEffector->ppi.noise.fps		= pSettings->r_float(section,"noise_fps");
	VERIFY(!fis_zero(m_pShootingEffector->ppi.noise.fps));

	sscanf(pSettings->r_string(section,"color_base"),	"%f,%f,%f", &m_pShootingEffector->ppi.color_base.r, &m_pShootingEffector->ppi.color_base.g, &m_pShootingEffector->ppi.color_base.b);
	sscanf(pSettings->r_string(section,"color_gray"),	"%f,%f,%f", &m_pShootingEffector->ppi.color_gray.r, &m_pShootingEffector->ppi.color_gray.g, &m_pShootingEffector->ppi.color_gray.b);
	sscanf(pSettings->r_string(section,"color_add"),	"%f,%f,%f", &m_pShootingEffector->ppi.color_add.r,  &m_pShootingEffector->ppi.color_add.g,	&m_pShootingEffector->ppi.color_add.b);

	m_pShootingEffector->time				= pSettings->r_float(section,"time");
	m_pShootingEffector->time_attack		= pSettings->r_float(section,"time_attack");
	m_pShootingEffector->time_release		= pSettings->r_float(section,"time_release");

}*/

void CActor::LoadSleepEffector	(LPCSTR section)
{
	if(!m_pSleepEffector) 
		m_pSleepEffector = xr_new<SSleepEffector>();

	m_pSleepEffector->ppi.duality.h			= pSettings->r_float(section,"duality_h");
	m_pSleepEffector->ppi.duality.v			= pSettings->r_float(section,"duality_v");
	m_pSleepEffector->ppi.gray				= pSettings->r_float(section,"gray");
	m_pSleepEffector->ppi.blur				= pSettings->r_float(section,"blur");
	m_pSleepEffector->ppi.noise.intensity	= pSettings->r_float(section,"noise_intensity");
	m_pSleepEffector->ppi.noise.grain		= pSettings->r_float(section,"noise_grain");
	m_pSleepEffector->ppi.noise.fps			= pSettings->r_float(section,"noise_fps");
	VERIFY(!fis_zero(m_pSleepEffector->ppi.noise.fps));

	sscanf(pSettings->r_string(section,"color_base"),	"%f,%f,%f", &m_pSleepEffector->ppi.color_base.r, &m_pSleepEffector->ppi.color_base.g, &m_pSleepEffector->ppi.color_base.b);
	sscanf(pSettings->r_string(section,"color_gray"),	"%f,%f,%f", &m_pSleepEffector->ppi.color_gray.r, &m_pSleepEffector->ppi.color_gray.g, &m_pSleepEffector->ppi.color_gray.b);
	sscanf(pSettings->r_string(section,"color_add"),	"%f,%f,%f", &m_pSleepEffector->ppi.color_add.r,  &m_pSleepEffector->ppi.color_add.g,  &m_pSleepEffector->ppi.color_add.b);

	m_pSleepEffector->time				= pSettings->r_float(section,"time");
	m_pSleepEffector->time_attack		= pSettings->r_float(section,"time_attack");
	m_pSleepEffector->time_release		= pSettings->r_float(section,"time_release");
}


