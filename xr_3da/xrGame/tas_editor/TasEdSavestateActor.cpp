#include "stdafx.h"
#include "../Actor.h"
#include "../ActorCondition.h"
#include "../EntityCondition.h"
#include "../Wound.h"
#include "../Inventory.h"
#include "../inventory_item.h"
#include "../HudItem.h"
#include "../WeaponHUD.h"
#include "../CustomOutfit.h"
#include "../material_manager.h"
#include "../CameraLook.h"
#include "../CameraFirstEye.h"
#include "../../CameraBase.h"
#include "../CameraEffector.h"
#include "../Weapon.h"
#include "../WeaponMagazined.h"
#include "../WeaponCustomPistol.h"
#include "../WeaponPistol.h"
#include "../WeaponShotgun.h"
#include "../WeaponMagazinedWGrenade.h"
#include "../RocketLauncher.h"
#include "../CustomRocket.h"
#include "../WeaponRPG7.h"
#include "../WeaponRG6.h"
#include "../WeaponKnife.h"
#include "../WeaponBinoculars.h"
#include "../WeaponBinocularsVision.h"
#include "../WeaponAmmo.h"
#include "../Missile.h"
#include "../Grenade.h"
#include "../Bolt.h"
#include "../EffectorShot.h"
#include "../EffectorZoomInertion.h"
#include "../EffectorBobbing.h"
#include "../EffectorFall.h"
#include "../../CameraManager.h"
#include "TasEdStateIO.h"
#include "TasEdSavestate.h"
#include "TasEdBlast.h"
#include "../TasFrozenWindows.h"

// The actor chunks of the actor savestate (spec 7.5 rows "CActor" and "Conditions", amendments K1, K3,
// K5): the actor's own members, its cameras, its camera manager and the effectors a throw reads, its
// conditions and wounds, the inventory's slot state, the logical state of its HUD items, the fire,
// zoom and throw state of its slot items (design 2026-11-27-tas-fire-zoom-prediction, 4), the outfit
// condition, the belt artefact accumulator and the material manager's last foot material. Every data
// member of every class below is either captured or skipped with its reason. Members of base classes
// that are not listed classes are captured where the actor's run reads them (transform, touch list)
// and named there.

extern float g_actor_belt_update_time;		// Actor.cpp: the belt artefacts' update accumulator
extern float NET_Jump;						// Actor.cpp: the jump request of the current update
extern bool g_bAutoClearCrouch;				// ActorInput.cpp: the crouch toggle mode
class CPHWorld;
extern const CPHWorld*	g_tas_wound_world;		// EntityCondition.cpp: the state of the actor's wound size factor in lockstep
extern u64				g_tas_wound_steps;
extern u64				g_tas_wound_base;
extern u32				g_tas_wound_index;

namespace tased {

namespace {
	// CObject's position history is protected; it is reached through a class derived from CObject.
	struct SObjectAccess : public CObject {
		typedef svector<CObject::SavedPosition,4> Stack;
		static Stack& PositionStack(CObject& o)	{ return static_cast<SObjectAccess&>(o).CObject::PositionStack; }
	private:
		SObjectAccess();
	};

	// The object id of a listed object (the server's id, the same in every load of a save), u16(-1) for none.
	u16 id_object(const CObject* p)				{ return p ? p->ID() : u16(-1); }
	u16 id_item(const CInventoryItem* p)		{ return p ? p->object().ID() : u16(-1); }
	u16 id_rocket(const CCustomRocket* p)		{ return p ? p->ID() : u16(-1); }

	// A list of object pointers: valid within one load (the frozen world creates and destroys nothing).
	// Each element is followed by its object's id (id_name, read by id_of unless that is 0), a plain field: the pointer is compared within one
	// load and never hashed, the id reaches the normalized view, so E1 and E1b see two boots with another
	// order of items or another touched object (minor 17 of the whole-branch review). A restore reads the id
	// and writes nothing with it.
	template <class T> void pointer_list(CStateIO& io, LPCSTR name, LPCSTR id_name, u16 (*id_of)(const T*), xr_vector<T*>& list)
	{
		u32 count		= (u32)list.size();
		io.CountMax		(name, count, u32(-1));
		if (io.Restoring())
			list.resize	(count);
		for (u32 i = 0; i < count; ++i)
		{
			T* p		= io.Capturing() ? list[i] : 0;
			io.Ptr		(name, p);
			if (io.Restoring())
				list[i]	= p;
			if (!id_of)
				continue;
			u16 id		= io.Capturing() ? id_of(list[i]) : u16(-1);
			io.Pod		(id_name, id);
		}
	}
}

// --- CCameraBase (CameraBase.h) and the actor's camera classes -----------------------------------------
static_assert(sizeof(CCameraBase) == 124, "CCameraBase changed: update its tas state function");
static_assert(sizeof(CCameraFirstEye) == 124, "CCameraFirstEye changed: update its tas state function");
static_assert(sizeof(CCameraLook) == 140, "CCameraLook changed: update its tas state function");
static_assert(sizeof(CCameraLook2) == 160, "CCameraLook2 changed: update its tas state function");
void SStateAccess::Camera(CStateIO& io, CCameraBase& c)
{
	io.Skip			("parent");					// the actor: wiring
	io.Pod			("bClampYaw", c.bClampYaw);
	io.Pod			("bClampPitch", c.bClampPitch);
	io.Pod			("bClampRoll", c.bClampRoll);
	io.Pod			("yaw", c.yaw);
	io.Pod			("pitch", c.pitch);
	io.Pod			("roll", c.roll);
	io.Pod			("m_Flags", c.m_Flags);
	io.Pod			("style", c.style);
	io.Pod			("lim_yaw", c.lim_yaw);
	io.Pod			("lim_pitch", c.lim_pitch);
	io.Pod			("lim_roll", c.lim_roll);
	io.Pod			("rot_speed", c.rot_speed);
	io.Pod			("vPosition", c.vPosition);
	io.Pod			("vDirection", c.vDirection);
	io.Pod			("vNormal", c.vNormal);
	io.Pod			("f_fov", c.f_fov);
	io.Pod			("f_aspect", c.f_aspect);
	io.Pod			("tag", c.tag);
	// The derived classes: CCameraFirstEye has no data members of its own.
	CCameraLook* look	= smart_cast<CCameraLook*>(&c);
	const u32 live_kind	= look ? (smart_cast<CCameraLook2*>(&c) ? 2 : 1) : 0;
	u32 kind		= live_kind;
	io.CountLive	("kind", kind, live_kind);
	if (kind >= 1 && look)
	{
		io.Pod		("lim_zoom", look->lim_zoom);
		io.Pod		("dist", look->dist);
		io.Pod		("prev_d", look->prev_d);
	}
	CCameraLook2* look2	= kind == 2 ? smart_cast<CCameraLook2*>(&c) : 0;
	if (kind == 2 && look2)
	{
		io.Ptr		("m_locked_enemy", look2->m_locked_enemy);
		io.Pod		("m_autoaim_inertion_yaw", look2->m_autoaim_inertion_yaw);
		io.Pod		("m_autoaim_inertion_pitch", look2->m_autoaim_inertion_pitch);
	}
}

// The flag of the drop torso motion (ActorAnimation.cpp: set while f_DropPower plays the drop motion, cleared only by
// that blend's end callback, CActor::AnimTorsoPlayCallBack). The blend is in no checkpoint (m_current_torso_blend below),
// so a checkpoint taken while it plays would restore a flag nothing clears again: StateWorldCanCapture refuses there
// (design 2026-12-05-tas-drop-prediction, D5). Only while a blend can still clear it: the callback fires once, for a
// playing stop_at_end blend in eFixed or eAccrue (CKinematicsAnimated::UpdateTracks), never in eFalloff. A flag no
// blend will clear (vanilla can leave it set, e.g. after a visual change during the motion, until the next torso cycle
// started while it is set, which both worlds start at the same tick) stays set in the uninterrupted run too, so a
// capture then is exact (ActorTorsoDropStale strips the restored world's foreign blends), and the refusal must not
// block checkpoints for good.
bool SStateAccess::ActorTorsoPlayed(const CActor& a)
{
	if (!a.m_bAnimTorsoPlayed)
		return false;
	CKinematicsAnimated* ka	= smart_cast<CKinematicsAnimated*>(const_cast<CActor&>(a).Visual());
	if (!ka)
		return false;
	for (u32 part = 0; part < MAX_PARTS; ++part)
	{
		const BlendSVec& blends	= ka->blend_cycle(part);
		for (u32 i = 0; i < (u32)blends.size(); ++i)
		{
			const CBlend* blend	= blends[i];
			if (blend && blend->Callback == CActor::AnimTorsoPlayCallBack && blend->CallbackParam == (void*)&a
				&& blend->playing && blend->stop_at_end && blend->blend != CBlend::eFalloff)
				return true;
		}
	}
	return false;
}

// A restore keeps the model's blends of the world before it. A drop torso blend that world was playing would still end
// with AnimTorsoPlayCallBack and clear the restored flag at a time of that other world (for example inside a drop motion
// the re-run plays again at the same tick: a drop key while nothing can drop changes no epoch, so such a restore is
// direct). A checkpoint never holds a blend that can clear the flag (StateWorldCanCapture refuses there, see
// ActorTorsoPlayed), so every such blend after a restore is the other world's: its callback is taken away whatever the
// restored flag is (a stuck flag restored with the other world's drop blend still playing would be cleared at its time).
void SStateAccess::ActorTorsoDropStale(CActor& a)
{
	CKinematicsAnimated* ka	= smart_cast<CKinematicsAnimated*>(a.Visual());
	if (!ka)
		return;
	for (u32 part = 0; part < MAX_PARTS; ++part)
	{
		const BlendSVec& blends	= ka->blend_cycle(part);
		for (u32 i = 0; i < (u32)blends.size(); ++i)
		{
			CBlend* blend	= blends[i];
			if (blend && blend->Callback == CActor::AnimTorsoPlayCallBack && blend->CallbackParam == (void*)&a)
			{
				blend->Callback		= 0;
				blend->CallbackParam	= 0;
			}
		}
	}
}

// --- CActor (Actor.h) -------------------------------------------------------------------------------
static_assert(sizeof(CActor) == 2352, "CActor changed: update its tas state function");
void SStateAccess::Actor(CStateIO& io, CActor& a)
{
	// Base classes that are not captured classes: what the actor's run reads of them.
	io.Pod			("CObject.XFORM", a.XFORM());		// Position(): zones, waits, feel_touch, the trace
	// The position history decides when the object's spatial entry is moved (CObject::spatial_update).
	SObjectAccess::Stack& stack	= SObjectAccess::PositionStack(a);
	u32 positions	= stack.size();
	io.CountMax		("CObject.PositionStack.count", positions, 4);	// the svector's capacity
	if (io.Restoring())
		stack.resize	(positions);
	for (u32 i = 0; i < positions; ++i)
	{
		CObject::SavedPosition scratch;
		CObject::SavedPosition& p	= io.Capturing() || io.Restoring() ? stack[i] : scratch;
		io.TimeMs	("CObject.PositionStack.dwTime", p.dwTime);
		io.Pod		("CObject.PositionStack.vPosition", p.vPosition);
	}
	// The touch list: with tas_editor_predict_loot at the end, in the cosmetic chunk (below).
	if (!TasFrozenWindowsActive())
		pointer_list	(io, "Feel::Touch.feel_touch", "Feel::Touch.feel_touch.id", id_object, a.feel_touch);
	io.Skip			("Feel::Touch.feel_touch_disable");	// deny list of dropped items (engine private). With tas_editor_predict_drops the frozen world drops items, but no restore crosses a drop (epoch, design 2026-12-05-tas-drop-prediction, D5): only checkpoints after it see the list; not captured, a documented limit (pickups within 2 s of a drop)
	io.Skip			("Feel::Touch.q_nearest");			// scratch of the touch query
	io.Skip			("CStepManager.m_step_info, m_time_anim_started");	// the step phase follows the legs animation: at the end, in the cosmetic chunk
	io.Skip			("CStepManager.m_legs_count, m_steps_map, m_object, m_foot_bones, m_blend");	// configuration and wiring
	// The other base classes. None of their members is written by the actor's frozen run:
	io.Skip			("CInventoryOwner");			// the trade, talk and money state (a talk or trade is reached only through use, a pulse the frozen run leaves out), the inventory (its own chunk), m_tmp_active_slot_num (written only by a load and a take, InventoryOwner.cpp:194, 312; a slot switch keeps it), the character's info and its configuration
	io.Skip			("CEntity");					// team, squad, group, the death time and the killer (a frozen run ends with a death), the hit memory of AI creatures, configuration
	io.Skip			("CGameObject");				// the server object's ids and flags, the script binder (gated in the frozen world), the visual and its callbacks, the AI location (the actor has none that it reads)
	io.Skip			("CPhysicsShellHolder");		// the physics shell of a ragdoll or a dead body (the living actor's physics is the character, its own chunks)
	io.Skip			("CCharacterPhysicsSupport");	// the movement control (its own chunks), the shell of death, its state flags (alive: constant), m_Pred_Time and m_time_delta of the death's animation, the IK and configuration

	io.Skip			("m_snd_noise");				// the loudness of the actor's own sounds for the HUD's noise meter (its only reader, UIMainIngameWnd.cpp): in the cosmetic chunk actor_view
	io.Skip			("m_defferedMessages");			// news messages of the user interface
	io.Skip			("m_game_task_manager, m_statistic_manager, encyclopedia_registry, game_news_registry, m_pPhysics_support");	// owned subsystems: tasks are gated in the frozen world, the physics support has its own chunks
	io.Skip			("m_HeavyBreathSnd, m_BloodSnd");	// sounds
	pointer_list<const CArtefact>(io, "m_ArtefactsOnBelt", 0, 0, a.m_ArtefactsOnBelt);	// no ids: the artefacts are items of the belt, whose ids m_belt carries
	io.Pod			("m_dwWakeUpTime", a.m_dwWakeUpTime);
	io.Pod			("m_fOldTimeFactor", a.m_fOldTimeFactor);
	io.Pod			("m_fOldOnlineRadius", a.m_fOldOnlineRadius);
	io.Pod			("m_fSleepTimeFactor", a.m_fSleepTimeFactor);
	io.Pod			("hit_slowmo", a.hit_slowmo);
	io.Pod			("hit_probability", a.hit_probability);
	io.Skip			("m_sndShockEffector");			// a sound effector of explosions: never started in a frozen tick of the grenade prediction (CActor::Hit; design 2026-12-08-tas-grenade-prediction, N11)
	io.Skip			("sndHit, sndDie");				// sounds
	io.Pod			("m_fLandingTime", a.m_fLandingTime);
	io.Pod			("m_fJumpTime", a.m_fJumpTime);
	io.Pod			("m_fFallTime", a.m_fFallTime);
	io.Pod			("m_fCamHeightFactor", a.m_fCamHeightFactor);
	io.Pod			("b_DropActivated", a.b_DropActivated);
	io.Pod			("f_DropPower", a.f_DropPower);
	// The seeds of the shot effector's recoil and the zoom inertion's sway, set on every fire and zoom
	// press and release (CInventory::Action): from the server clock in a live world (another value in every
	// boot), from the same clock counted from the takeover of the boot in a frozen one (TasEdWorldFrozenSeed,
	// origin TasEdWorldSetSeedOrigin). The next shot or zoom reads them, so they
	// are restored and compared within one load; not hashed, because a live part before the freeze leaves
	// a value of the boot's clock.
	io.Unhashed		("m_ZoomRndSeed", &a.m_ZoomRndSeed, sizeof(a.m_ZoomRndSeed));
	io.Unhashed		("m_ShotRndSeed", &a.m_ShotRndSeed, sizeof(a.m_ShotRndSeed));
	io.Pod			("m_bOutBorder", a.m_bOutBorder);
	io.Skip			("m_feel_touch_characters");	// render-dependent: at the end, in the cosmetic chunk
	io.Pod			("m_bAllowDeathRemove", a.m_bAllowDeathRemove);
	io.Skip			("m_holder");					// a vehicle or mounted weapon ends the prediction (the actor's update path is another one)
	io.Pod			("m_holderID", a.m_holderID);
	io.Pod			("m_bAnimTorsoPlayed", a.m_bAnimTorsoPlayed);
	io.Pod			("r_torso", a.r_torso);
	io.Pod			("r_torso_tgt_roll", a.r_torso_tgt_roll);
	io.Pod			("unaffected_r_torso", a.unaffected_r_torso);
	io.Pod			("r_model_yaw_dest", a.r_model_yaw_dest);
	io.Pod			("r_model_yaw", a.r_model_yaw);
	io.Pod			("r_model_yaw_delta", a.r_model_yaw_delta);
	io.Skip			("m_anims, m_vehicle_anims");	// animation tables (configuration)
	io.Skip			("m_current_legs_blend, m_current_torso_blend, m_current_jump_blend");	// blends of the model, owned by the kinematics; the bones are recalculated after a restore
	// The motions decide when a new animation cycle starts (which draws ::Random for its phase).
	io.Pod			("m_current_legs", a.m_current_legs);
	io.Pod			("m_current_torso", a.m_current_torso);
	io.Pod			("m_current_head", a.m_current_head);
	u32 cameras		= eacMaxCam;
	io.CountLive	("cameras.count", cameras, eacMaxCam);
	for (u32 i = 0; i < cameras && i < eacMaxCam; ++i)
	{
		u32 present	= a.cameras[i] ? 1 : 0;
		io.CountLive("cameras.present", present, a.cameras[i] ? 1 : 0);
		if (present && a.cameras[i])
			Camera	(io, *a.cameras[i]);
	}
	io.Pod			("cam_active", a.cam_active);
	io.Pod			("fPrevCamPos", a.fPrevCamPos);		// the stair smoothing of the camera height
	io.Unhashed		("m_tas_eye_point", &a.m_tas_eye_point, sizeof(a.m_tas_eye_point));	// derived state, rebuilt exactly from hashed state; the changer check interval reads it
	io.Pod			("vPrevCamDir", a.vPrevCamDir);
	io.Pod			("fCurAVelocity", a.fCurAVelocity);
	io.Skip			("pCamBobbing");					// the bobbing effector itself is captured with the camera manager's effectors (CameraManager, below), which sets this pointer when a restore creates or removes it
	io.Skip			("m_pSleepEffector, m_pSleepEffectorPP");	// sleep effectors (sleeping is not simulated)
	// The camera manager and its effectors (CameraManager): its position and direction, and the effectors
	// that write the camera (the shot effector writes the recoil into the first-eye camera's yaw and pitch,
	// Actor_Weapon.cpp) or bend the direction a throw starts along (CMissile::setup_throw_params reads
	// Cameras().Pos() and Dir(), after the bobbing, the shot, the zoom inertion and the fall's dip). Other
	// effectors (a hit's shake) change only the view, and a restore keeps them.
	// The device's view reaches the actor's update in two places. The restrictor against another
	// character is sized by the view direction (CPHMovementControl): a contact the frozen world reports
	// as a notice, after which the prediction is not trusted anyway. And the HUD's pick ray, cast from
	// the device camera on every frame, sets what the actor looks at (the five pointers below and the
	// inventory's target): only the use key, the talk dialog it opens, the pickup mode it sets and the
	// user interface read them, and use is a pulse the frozen run leaves out (an unvouching notice). They are
	// view state: restored in the cosmetic chunk actor_view (ActorView), neither compared nor hashed.
	CameraManager	(io, a);
	io.Skip			("f_Ladder_cam_limit");			// static configuration
	io.Skip			("m_pUsableObject, m_pPersonWeLookingAt, m_pVehicleWeLookingAt, m_pObjectWeLookingAt, m_pInvBoxWeLookingAt");	// the HUD pick: in the cosmetic chunk actor_view (above)
	io.Skip			("m_sDefaultObjAction and the other action texts");	// texts of the user interface
	io.Pod			("m_bPickupMode", a.m_bPickupMode);
	io.Pod			("m_fPickupInfoRadius", a.m_fPickupInfoRadius);
	io.Pod			("mstate_wishful", a.mstate_wishful);
	io.Pod			("mstate_old", a.mstate_old);
	io.Pod			("mstate_real", a.mstate_real);
	io.Pod			("m_bJumpKeyPressed", a.m_bJumpKeyPressed);
	io.Pod			("m_fWalkAccel", a.m_fWalkAccel);
	io.Pod			("m_fJumpSpeed", a.m_fJumpSpeed);
	io.Pod			("m_fRunFactor", a.m_fRunFactor);
	io.Pod			("m_fRunBackFactor", a.m_fRunBackFactor);
	io.Pod			("m_fWalkBackFactor", a.m_fWalkBackFactor);
	io.Pod			("m_fCrouchFactor", a.m_fCrouchFactor);
	io.Pod			("m_fClimbFactor", a.m_fClimbFactor);
	io.Pod			("m_fSprintFactor", a.m_fSprintFactor);
	io.Pod			("m_fWalk_StrafeFactor", a.m_fWalk_StrafeFactor);
	io.Pod			("m_fRun_StrafeFactor", a.m_fRun_StrafeFactor);
	io.Pod			("m_bZoomAimingMode", a.m_bZoomAimingMode);
	io.Pod			("m_fDispBase", a.m_fDispBase);
	io.Pod			("m_fDispAim", a.m_fDispAim);
	io.Pod			("m_fDispVelFactor", a.m_fDispVelFactor);
	io.Pod			("m_fDispAccelFactor", a.m_fDispAccelFactor);
	io.Pod			("m_fDispCrouchFactor", a.m_fDispCrouchFactor);
	io.Pod			("m_fDispCrouchNoAccelFactor", a.m_fDispCrouchNoAccelFactor);
	io.Pod			("m_vMissileOffset", a.m_vMissileOffset);
	io.Pod			("m_r_hand", a.m_r_hand);
	io.Pod			("m_l_finger1", a.m_l_finger1);
	io.Pod			("m_r_finger2", a.m_r_finger2);
	io.Pod			("m_head", a.m_head);
	io.Pod			("m_l_clavicle", a.m_l_clavicle);
	io.Pod			("m_r_clavicle", a.m_r_clavicle);
	io.Pod			("m_spine2", a.m_spine2);
	io.Pod			("m_spine1", a.m_spine1);
	io.Pod			("m_spine", a.m_spine);
	io.Pod			("m_neck", a.m_neck);
	io.Skip			("NET, NET_A, m_States");			// queues of remote-player interpolation: empty for the local actor
	io.Pod			("NET_SavedAccel", a.NET_SavedAccel);
	// The last network state of a remote player: for the local single-player actor it is never written
	// (Actor_Network.cpp, the branch of remote players) and holds what its constructor left; compared
	// within one load and restored, not hashed.
	io.Unhashed		("NET_Last", &a.NET_Last, sizeof(a.NET_Last));
	io.Pod			("NET_WasInterpolating", a.NET_WasInterpolating);
	// The interpolation of a remote player (Actor_Network.cpp): never written for the local actor, so it
	// holds what the constructor left (most of it unset); compared within one load, not hashed.
	io.Unhashed		("NET_Time", &a.NET_Time, sizeof(a.NET_Time));
	io.Unhashed		("SCoeff", &a.SCoeff, sizeof(a.SCoeff));
	io.Unhashed		("HCoeff", &a.HCoeff, sizeof(a.HCoeff));
	io.Unhashed		("IPosS", &a.IPosS, sizeof(a.IPosS));
	io.Unhashed		("IPosH", &a.IPosH, sizeof(a.IPosH));
	io.Unhashed		("IPosL", &a.IPosL, sizeof(a.IPosL));
	io.Unhashed		("LastState", &a.LastState, sizeof(a.LastState));
	io.Unhashed		("RecalculatedState", &a.RecalculatedState, sizeof(a.RecalculatedState));
	io.Unhashed		("PredictedState", &a.PredictedState, sizeof(a.PredictedState));
	io.Unhashed		("IStart", &a.IStart, sizeof(a.IStart));
	io.Unhashed		("IRec", &a.IRec, sizeof(a.IRec));
	io.Unhashed		("IEnd", &a.IEnd, sizeof(a.IEnd));
	io.Pod			("m_bInInterpolation", a.m_bInInterpolation);
	io.Pod			("m_bInterpolate", a.m_bInterpolate);
	io.Unhashed		("m_dwIStartTime", &a.m_dwIStartTime, sizeof(a.m_dwIStartTime));
	io.Unhashed		("m_dwIEndTime", &a.m_dwIEndTime, sizeof(a.m_dwIEndTime));
	io.Pod			("m_dwILastUpdateTime", a.m_dwILastUpdateTime);
	io.Pod			("m_tas_last_accel", a.m_tas_last_accel);	// the control of the last g_Physics, issued again by the liftexit() hook
	io.Unhashed		("m_u16NumBones", &a.m_u16NumBones, sizeof(a.m_u16NumBones));
	io.Skip			("hFriendlyIndicator");			// render geometry
	io.Ptr			("m_input_external_handler", a.m_input_external_handler);
	io.TimeMs		("m_time_lock_accel", a.m_time_lock_accel, 0);	// 0: none (the constructor's value)
	io.Skip			("pStatGraph, m_DefaultVisualOutfit, invincibility_fire_shield_3rd, invincibility_fire_shield_1st, m_sHeadShotParticle");	// statistics, visuals, particles
	io.Skip			("last_hit_frame");				// the hit particles of an invincible player in multiplayer: at the end, in the cosmetic chunk
	io.Pod			("m_AutoPickUp_AABB", a.m_AutoPickUp_AABB);
	io.Pod			("m_AutoPickUp_AABB_Offset", a.m_AutoPickUp_AABB_Offset);
	io.Skip			("m_entity_condition");			// its own chunk (Conditions)
	io.Pod			("m_iLastHitterID", a.m_iLastHitterID);
	io.Pod			("m_iLastHittingWeaponID", a.m_iLastHittingWeaponID);
	io.Pod			("m_s16LastHittedElement", a.m_s16LastHittedElement);
	io.Pod			("m_vLastHitDir", a.m_vLastHitDir);
	io.Pod			("m_vLastHitPos", a.m_vLastHitPos);
	io.Pod			("m_fLastHealth", a.m_fLastHealth);
	io.Pod			("m_bWasHitted", a.m_bWasHitted);
	io.Pod			("m_bWasBackStabbed", a.m_bWasBackStabbed);
	io.Skip			("m_memory");					// the actor's memory of other creatures (scheduled with the AI, gated in the frozen world)
	io.Skip			("RQR, ISpatialResult");			// scratch of queries
	io.Skip			("m_location_manager");			// map spots
	io.Pod			("m_holder_id", a.m_holder_id);

	// The members that follow the model's animation or the rendered frames, not the simulation: restored,
	// never compared. The step phase is driven by the legs animation, whose playback the savestate does
	// not hold (the kinematics' blends); its steps play sounds and particles only. last_hit_frame gates
	// the hit particles of an invincible player in multiplayer.
	io.BeginChunk	("actor_cosmetic", true);
	io.Pod			("CStepManager.m_step_info", a.m_step_info);
	io.TimeMs		("CStepManager.m_time_anim_started", a.m_time_anim_started);
	io.Frame		("last_hit_frame", a.last_hit_frame);
	// m_feel_touch_characters grows by one on every feel_touch_contact call for a character in range, from
	// both loops of Touch::feel_touch_update (feel_touch.cpp), which runs once per tick (CActor::shedule_Update)
	// and once per rendered frame (PickupModeUpdate from CActor::UpdateCL, Actor_Feel.cpp): its value counts the
	// frames drawn. Its only reader, CActor::UpdateCL's resize of a nearby character, is gated in the frozen
	// world. Compared, it gave "checkpoint mismatch ... actor.m_feel_touch_characters" after a reset and seeks.
	io.Pod			("m_feel_touch_characters", a.m_feel_touch_characters);
	// The touch list follows the same two loops of Touch::feel_touch_update with two radii (the scheduled update's and the
	// pickup mode's per rendered frame), so which objects it holds at a boundary depends on the frames drawn. With
	// tas_editor_predict_loot the frozen loot's path (the dropped weapon's push) passes the corpse at a checkpoint tick and
	// the compare refused valid restores (r5-undo-proto caveat 2: "Feel::Touch.feel_touch" at tick 1425): restored, never
	// compared (plan 2026-12-03-tas-loot-live-vs-true A3a). With the switch 0 it stays in the chunk actor (above).
	if (TasFrozenWindowsActive())
		pointer_list	(io, "Feel::Touch.feel_touch", "Feel::Touch.feel_touch.id", id_object, a.feel_touch);
}

// --- CEntityCondition (EntityCondition.h), with CEntityConditionSimple ----------------------------------
static_assert(sizeof(CEntityConditionSimple) == 12, "CEntityConditionSimple changed: update its tas state function");
static_assert(sizeof(CEntityCondition) == 232, "CEntityCondition changed: update its tas state function");
void SStateAccess::EntityCondition(CStateIO& io, CEntityCondition& c)
{
	CEntityConditionSimple& s	= c;
	io.Pod			("m_fHealth", s.m_fHealth);
	io.Pod			("m_fHealthMax", s.m_fHealthMax);
	io.Skip			("CHitImmunity base");			// immunity coefficients (configuration)
	io.Pod			("m_use_limping_state", c.m_use_limping_state);
	io.Skip			("m_object");					// the actor: wiring
	io.Skip			("m_WoundVector");				// at the end of this function (deep copy)
	io.Pod			("m_fPower", c.m_fPower);
	io.Pod			("m_fRadiation", c.m_fRadiation);
	io.Pod			("m_fPsyHealth", c.m_fPsyHealth);
	io.Pod			("m_fEntityMorale", c.m_fEntityMorale);
	io.Pod			("m_fPowerMax", c.m_fPowerMax);
	io.Pod			("m_fRadiationMax", c.m_fRadiationMax);
	io.Pod			("m_fPsyHealthMax", c.m_fPsyHealthMax);
	io.Pod			("m_fEntityMoraleMax", c.m_fEntityMoraleMax);
	io.Pod			("m_fDeltaHealth", c.m_fDeltaHealth);
	io.Pod			("m_fDeltaPower", c.m_fDeltaPower);
	io.Pod			("m_fDeltaRadiation", c.m_fDeltaRadiation);
	io.Pod			("m_fDeltaPsyHealth", c.m_fDeltaPsyHealth);
	io.Pod			("m_fDeltaCircumspection", c.m_fDeltaCircumspection);
	io.Pod			("m_fDeltaEntityMorale", c.m_fDeltaEntityMorale);
	io.Pod			("m_change_v", c.m_change_v);
	io.Pod			("m_fMinWoundSize", c.m_fMinWoundSize);
	io.Pod			("m_bIsBleeding", c.m_bIsBleeding);
	io.Pod			("m_fHealthHitPart", c.m_fHealthHitPart);
	io.Pod			("m_fPowerHitPart", c.m_fPowerHitPart);
	io.Pod			("m_fHealthLost", c.m_fHealthLost);
	io.Pod			("m_iLastTimeCalled", c.m_iLastTimeCalled);		// game time of the last condition update (the game-time anchors are restored with it)
	io.Pod			("m_fDeltaTime", c.m_fDeltaTime);
	io.Ptr			("m_pWho", c.m_pWho);
	io.Pod			("m_iWhoID", c.m_iWhoID);
	io.Pod			("m_fHitBoneScale", c.m_fHitBoneScale);
	io.Pod			("m_fWoundBoneScale", c.m_fWoundBoneScale);
	io.Pod			("m_limping_threshold", c.m_limping_threshold);
	io.Pod			("m_bTimeValid", c.m_bTimeValid);
	io.Pod			("m_bCanBeHarmed", c.m_bCanBeHarmed);
	// The wounds, deep-copied in their order. A restore of another number of wounds rebuilds the
	// vector; the actor's blood and particle lists point into it and are rebuilt right after it
	// (EntityAlive, the next chunk), before anything reads them.
	CEntityCondition::WOUND_VECTOR& wounds	= c.m_WoundVector;
	u32 count		= (u32)wounds.size();
	io.CountMax		("m_WoundVector.count", count, 64);	// one wound per bone (AddWound), at most 64 bones
	if (io.Restoring() && count != wounds.size())
	{
		for (u32 i = 0; i < wounds.size(); ++i)
			xr_delete	(wounds[i]);
		wounds.clear	();
		for (u32 i = 0; i < count; ++i)
			wounds.push_back(xr_new<CWound>(u16(0)));
	}
	for (u32 i = 0; i < count; ++i)
	{
		CWound scratch	(u16(0));
		Wound			(io, (io.Capturing() || io.Restoring()) && i < wounds.size() ? *wounds[i] : scratch);
	}
}

// --- CActorCondition (ActorCondition.h) --------------------------------------------------------------
static_assert(sizeof(CActorCondition) == 344, "CActorCondition changed: update its tas state function");
void SStateAccess::ActorCondition(CStateIO& io, CActorCondition& c)
{
	EntityCondition	(io, c);
	io.Pod			("m_condition_flags", c.m_condition_flags);	// the tutorial thresholds
	io.Skip			("m_object");					// the actor: wiring
	io.Pod			("m_fAlcohol", c.m_fAlcohol);
	io.Pod			("m_fV_Alcohol", c.m_fV_Alcohol);
	io.Pod			("m_fSatiety", c.m_fSatiety);
	io.Pod			("m_fV_Satiety", c.m_fV_Satiety);
	io.Pod			("m_fV_SatietyPower", c.m_fV_SatietyPower);
	io.Pod			("m_fV_SatietyHealth", c.m_fV_SatietyHealth);
	io.Pod			("m_fPowerLeakSpeed", c.m_fPowerLeakSpeed);
	io.Pod			("m_fJumpPower", c.m_fJumpPower);
	io.Pod			("m_fStandPower", c.m_fStandPower);
	io.Pod			("m_fWalkPower", c.m_fWalkPower);
	io.Pod			("m_fJumpWeightPower", c.m_fJumpWeightPower);
	io.Pod			("m_fWalkWeightPower", c.m_fWalkWeightPower);
	io.Pod			("m_fOverweightWalkK", c.m_fOverweightWalkK);
	io.Pod			("m_fOverweightJumpK", c.m_fOverweightJumpK);
	io.Pod			("m_fAccelK", c.m_fAccelK);
	io.Pod			("m_fSprintK", c.m_fSprintK);
	io.Pod			("m_MaxWalkWeight", c.m_MaxWalkWeight);
	io.Pod			("m_bLimping", c.m_bLimping);
	io.Pod			("m_bCantWalk", c.m_bCantWalk);
	io.Pod			("m_bCantSprint", c.m_bCantSprint);
	io.Pod			("m_fLimpingPowerBegin", c.m_fLimpingPowerBegin);
	io.Pod			("m_fLimpingPowerEnd", c.m_fLimpingPowerEnd);
	io.Pod			("m_fCantWalkPowerBegin", c.m_fCantWalkPowerBegin);
	io.Pod			("m_fCantWalkPowerEnd", c.m_fCantWalkPowerEnd);
	io.Pod			("m_fCantSprintPowerBegin", c.m_fCantSprintPowerBegin);
	io.Pod			("m_fCantSprintPowerEnd", c.m_fCantSprintPowerEnd);
	io.Pod			("m_fLimpingHealthBegin", c.m_fLimpingHealthBegin);
	io.Pod			("m_fLimpingHealthEnd", c.m_fLimpingHealthEnd);
}

// --- CWound (Wound.h): one wound of the condition ------------------------------------------------------
static_assert(sizeof(CWound) == 64, "CWound changed: update its tas state function");
void SStateAccess::Wound(CStateIO& io, CWound& w)
{
	// The time of the next blood drop of a bleeding wound: a float stamp of the logical clock,
	// Device.fTimeGlobal plus an interval (CEntityAlive::UpdateBloodDrops), set at the first update after
	// every load. It times a draw of ::Random and a wallmark only, so it is what ::Random is: compared
	// within one load and restored, not hashed (a float of the clock has no exact relative value).
	io.Unhashed		("m_fDropTime", &w.m_fDropTime, sizeof(w.m_fDropTime));
	io.Pod			("m_iBoneNum", w.m_iBoneNum);
	io.Pod			("m_iParticleBoneNum", w.m_iParticleBoneNum);
	io.Skip			("m_sParticleName");			// the particle of a burning wound (cosmetic); a rebuilt wound has none
	io.Pod			("m_Wounds", w.m_Wounds);
	io.Pod			("m_bToBeDestroy", w.m_bToBeDestroy);
}

// --- CEntityAlive (entity_alive.h): the blood and particle lists of the actor, as indices into the
// condition's wounds (captured with the condition, EntityCondition) -------------------------------------
static_assert(sizeof(CEntityAlive) == 552, "CEntityAlive changed: update its tas state function");
void SStateAccess::EntityAlive(CStateIO& io, CEntityAlive& a)
{
	io.Skip			("m_bMobility");				// a creature's ability to move, set by the AI's scripts; never changed for the actor
	io.Skip			("m_fAccuracy, m_fIntelligence");	// parameters of the AI's creatures (configuration); the actor's run reads neither
	io.Skip			("monster_community");			// the creature's community (configuration)
	io.Skip			("m_entity_condition");			// the condition: its own chunk (ActorCondition, with the wounds)
	io.Skip			("m_material_manager");			// its own chunk (MaterialManager)
	io.Skip			("m_ef_creature_type, m_ef_weapon_type, m_ef_detector_type");	// types of the AI's evaluation functions (configuration)
	const xr_vector<CWound*>& wounds	= a.conditions().wounds();
	CEntityAlive::WOUND_VECTOR* lists[2]	= { &a.m_BloodWounds, &a.m_ParticleWounds };
	LPCSTR names[2]			= { "m_BloodWounds", "m_ParticleWounds" };
	for (int l = 0; l < 2; ++l)
	{
		CEntityAlive::WOUND_VECTOR& list	= *lists[l];
		u32 size			= (u32)list.size();
		io.CountMax			(names[l], size, 64);
		if (io.Restoring())
			list.clear		();
		for (u32 i = 0; i < size; ++i)
		{
			u32 index		= u32(-1);
			if (io.Capturing())
			{
				for (u32 k = 0; k < wounds.size(); ++k)
					if (wounds[k] == list[i])
						index	= k;
			}
			io.Pod			(names[l], index);
			if (io.Restoring() && index < wounds.size())
				list.push_back	(wounds[index]);
		}
	}
}

// --- CInventory (Inventory.h): the slot state; the items are compared by pointer within one load ------
static_assert(sizeof(CInventory) == 120, "CInventory changed: update its tas state function");
static_assert(sizeof(CWeaponAmmo) == 688, "CWeaponAmmo changed: update its tas state function");
void SStateAccess::Inventory(CStateIO& io, CInventory& inv)
{
	pointer_list	(io, "m_all", "m_all.id", id_item, inv.m_all);
	pointer_list	(io, "m_ruck", "m_ruck.id", id_item, inv.m_ruck);
	pointer_list	(io, "m_belt", "m_belt.id", id_item, inv.m_belt);
	u32 slots		= (u32)inv.m_slots.size();
	io.CountLive	("m_slots.count", slots, (u32)inv.m_slots.size());
	for (u32 i = 0; i < slots; ++i)
	{
		CInventorySlot scratch;
		CInventorySlot& s	= (io.Capturing() || io.Restoring()) && i < inv.m_slots.size() ? inv.m_slots[i] : scratch;
		io.Ptr		("m_slots.m_pIItem", s.m_pIItem);
		u16 id		= io.Capturing() ? id_item(s.m_pIItem) : u16(-1);
		io.Pod		("m_slots.m_pIItem.id", id);		// as in pointer_list
		io.Pod		("m_slots.m_bPersistent", s.m_bPersistent);
		io.Pod		("m_slots.m_bVisible", s.m_bVisible);
		io.Pod		("m_slots.m_blockCounter", s.m_blockCounter);
		scratch.m_pIItem = 0;
	}
	io.Skip			("m_pTarget");					// the HUD pick's item: in the cosmetic chunk actor_view (ActorView)
	io.Pod			("m_iActiveSlot", inv.m_iActiveSlot);
	io.Pod			("m_iNextActiveSlot", inv.m_iNextActiveSlot);
	io.Pod			("m_iPrevActiveSlot", inv.m_iPrevActiveSlot);
	io.Pod			("m_iLoadActiveSlot", inv.m_iLoadActiveSlot);
	io.Frame		("m_iLoadActiveSlotFrame", inv.m_iLoadActiveSlotFrame);
	io.Skip			("m_pOwner");					// the actor: wiring
	io.Pod			("m_bBeltUseful", inv.m_bBeltUseful);
	io.Pod			("m_bSlotsUseful", inv.m_bSlotsUseful);
	io.Pod			("m_fMaxWeight", inv.m_fMaxWeight);
	io.Pod			("m_fTotalWeight", inv.m_fTotalWeight);
	io.Pod			("m_iMaxBelt", inv.m_iMaxBelt);
	io.Pod			("m_fTakeDist", inv.m_fTakeDist);
	io.Frame		("m_dwModifyFrame", inv.m_dwModifyFrame);
	pointer_list	(io, "m_drop_tasks", "m_drop_tasks.id", id_item, inv.m_drop_tasks);
	io.Pod			("m_drop_last_frame", inv.m_drop_last_frame);
	// CWeaponAmmo (WeaponAmmo.h): the rounds left in each ammo box of the inventory.
	// A reload of a frozen run (tas_editor_predict_reload, design 2026-12-05-tas-reload-prediction, R4) takes rounds from a
	// box (CWeaponAmmo::Get) and an unload tops one up (UnloadMagazine): m_boxCurr of every ammo item in m_all, in m_all's
	// order (the list just restored above), each after its object's id (as m_slots does). The number of boxes must equal the
	// live one, and a restore writes a box's count only when the id read is the live box's: a mismatch stops the stream
	// (Fail), never misapplied. A box the reload empties leaves m_all through a predicted drop, which no restore crosses
	// (epoch, design 2026-12-05-tas-drop-prediction, D5). Everything else of a box is configuration (its section's
	// values) or the item's (CInventoryItem, CPhysicItem: parked drops and the ready-to-destroy flag only after a drop).
	{
		const bool live_list	= io.Capturing() || io.Restoring() || io.Checking();
		u32 live				= 0;
		if (live_list)
			for (u32 i = 0; i < (u32)inv.m_all.size(); ++i)
				if (smart_cast<CWeaponAmmo*>(inv.m_all[i]))
					++live;
		u32 boxes				= live;
		io.CountLive			("m_all.ammo.count", boxes, live);
		u32 next				= 0;
		for (u32 b = 0; b < boxes; ++b)
		{
			CWeaponAmmo* box	= 0;
			if (live_list)
				while (!box && next < (u32)inv.m_all.size())
					box			= smart_cast<CWeaponAmmo*>(inv.m_all[next++]);
			const u16 live_id	= box ? box->ID() : u16(-1);
			// check and restore: the id in the blob, read before the field (check does not write it).
			u16 blob_id			= u16(-1);
			const bool peek		= (io.Checking() || io.Restoring()) && !io.Broken() && io.Remaining() >= sizeof(blob_id);
			if (peek)
				CopyMemory		(&blob_id, io.Peek(), sizeof(blob_id));
			u16 id				= io.Capturing() ? live_id : u16(-1);
			io.Pod				("m_all.ammo.id", id);
			if (peek && blob_id != live_id)
				io.Fail			("m_all.ammo.id");
			u16 count			= io.Capturing() && box ? box->m_boxCurr : u16(0);
			io.Pod				("m_all.ammo.m_boxCurr", count);
			if (io.Restoring() && box)
				box->m_boxCurr	= count;
		}
		io.Skip					("CWeaponAmmo: m_kDist .. m_u8ColorID, m_boxSize, m_tracer");	// the section's values (configuration)
	}
}

// --- CHudItem (HudItem.h): the logical state of a HUD item of the actor -------------------------------
static_assert(sizeof(CHudItem) == 60, "CHudItem changed: update its tas state function");
void SStateAccess::HudItem(CStateIO& io, CHudItem& h)
{
	io.Pod			("m_state", h.m_state);
	io.Pod			("m_nextState", h.m_nextState);
	io.Pod			("m_bPending", h.m_bPending);
	// The HUD model: its animation's end time drives the item's state machine (the end of showing,
	// hiding, reloading); the animation itself is cosmetic and the bones are recalculated after a restore.
	u32 hud			= h.m_pHUD ? 1 : 0;
	io.CountLive	("m_pHUD", hud, h.m_pHUD ? 1 : 0);
	if (hud && h.m_pHUD)
		WeaponHud	(io, *h.m_pHUD);
	io.Pod			("hud_mode", h.hud_mode);
	io.Skip			("hud_sect");					// configuration
	io.Skip			("m_bRenderHud");				// set while the weapon renders (a scope hides the HUD model): in the cosmetic chunk actor_view (ActorView)
	io.Pod			("m_dwStateTime", h.m_dwStateTime);	// the time spent in the state, summed from the frame deltas
	io.Skip			("dwFP_Frame, dwXF_Frame");		// the frames of the render-time transform and fire point caches: recomputed on their next use
	io.Pod			("m_bInertionEnable", h.m_bInertionEnable);
	io.Pod			("m_bInertionAllow", h.m_bInertionAllow);
	io.Pod			("m_animation_slot", h.m_animation_slot);
	io.Skip			("m_object, m_item");			// wiring
}

// --- CWeaponHUD (WeaponHUD.h): the logical part of a HUD model ----------------------------------------
static_assert(sizeof(CWeaponHUD) == 116, "CWeaponHUD changed: update its tas state function");
void SStateAccess::WeaponHud(CStateIO& io, CWeaponHUD& w)
{
	io.Skip			("m_pParentWeapon");			// wiring
	io.Pod			("m_bHidden", w.m_bHidden);
	io.Pod			("m_bVisible", w.m_bVisible);
	io.Skip			("m_Transform");				// recomputed from the camera every frame
	io.Skip			("m_shared_data");				// configuration (the motions and offsets)
	io.Pod			("m_dwAnimTime", w.m_dwAnimTime);
	io.TimeMs		("m_dwAnimEndTime", w.m_dwAnimEndTime, 0);	// a stamp of the logical clock: the end of the animation calls the item back; 0: none
	io.Pod			("m_bStopAtEndAnimIsRunning", w.m_bStopAtEndAnimIsRunning);
	io.Pod			("m_startedAnimState", w.m_startedAnimState);
	io.Ptr			("m_pCallbackItem", w.m_pCallbackItem);
	io.Pod			("m_fZoomRotateX", w.m_fZoomRotateX);
	io.Pod			("m_fZoomRotateY", w.m_fZoomRotateY);
	io.Pod			("m_fZoomOffset", w.m_fZoomOffset);
}

// --- The slot items: their fire, zoom and throw state (design 2026-11-27-tas-fire-zoom-prediction, 4) ----
// A frozen run fires, zooms, stabs and throws with the game's own code of the active item; only what
// reaches outside the actor and its items is left out (the bullet, a launcher's round, the thrown object).
// What that code writes in the item is simulation state: the fire state machine's counters and flags, the
// ammo and the magazine, the condition a shot lowers, the zoom and the throw's force. Configuration (read
// from the item's section at the spawn), sounds, particles, lights and the HUD's motion tables are skipped,
// each with its reason. With tas_editor_predict_reload (design 2026-12-05-tas-reload-prediction) a reload,
// by the key or automatic, runs as live too (the magazine, m_ammoType, m_pAmmo, bMisfire and the boxes'
// counts, CInventory's chunk, are captured; a checkpoint may be taken mid-reload); a launcher's grenade mode,
// RPG7, RG6, a tri-state reload and an unload into a new box are still refused (TasEdWorldWeaponNotRun,
// bit 25 "reload"), and with the switch 0 every reload is. A member that only an ammo switch or a launcher
// switch changes is configuration here: each is a pulse the frozen run leaves out.

namespace {
	// The classes of a slot item that have state of their own, one bit each (SlotItem). The other weapon
	// classes (CWeaponCustomPistol, CWeaponSVD, CWeaponAK74 and the rest) add no member, or only motions
	// and sounds (CWeaponBM16).
	enum {
		c_item_weapon		= 1 << 0,
		c_item_magazined	= 1 << 1,
		c_item_pistol		= 1 << 2,
		c_item_shotgun		= 1 << 3,
		c_item_wgrenade		= 1 << 4,
		c_item_rpg7			= 1 << 5,
		c_item_rg6			= 1 << 6,
		c_item_knife		= 1 << 7,
		c_item_binoculars	= 1 << 8,
		c_item_missile		= 1 << 9,
		c_item_grenade		= 1 << 10,
		c_item_bolt			= 1 << 11,
	};

	u32 item_classes(CInventoryItem& item)
	{
		u32 classes		= 0;
		if (smart_cast<CWeapon*>(&item))					classes |= c_item_weapon;
		if (smart_cast<CWeaponMagazined*>(&item))			classes |= c_item_magazined;
		if (smart_cast<CWeaponPistol*>(&item))				classes |= c_item_pistol;
		if (smart_cast<CWeaponShotgun*>(&item))				classes |= c_item_shotgun;
		if (smart_cast<CWeaponMagazinedWGrenade*>(&item))	classes |= c_item_wgrenade;
		if (smart_cast<CWeaponRPG7*>(&item))				classes |= c_item_rpg7;
		if (smart_cast<CWeaponRG6*>(&item))					classes |= c_item_rg6;
		if (smart_cast<CWeaponKnife*>(&item))				classes |= c_item_knife;
		if (smart_cast<CWeaponBinoculars*>(&item))			classes |= c_item_binoculars;
		if (smart_cast<CMissile*>(&item))					classes |= c_item_missile;
		if (smart_cast<CGrenade*>(&item))					classes |= c_item_grenade;
		if (smart_cast<CBolt*>(&item))						classes |= c_item_bolt;
		return classes;
	}

	// A text of a fixed array up to its end, the bytes after it zero: the bytes after the end are what the
	// array held before (another value in every boot), so they are neither compared nor hashed.
	template <size_t N> void bounded_text(char (&out)[N], const char* text)
	{
		ZeroMemory		(out, N);
		for (size_t i = 0; text && i + 1 < N && text[i]; ++i)
			out[i]		= text[i];
	}
}

void SStateAccess::SlotItem(CStateIO& io, CInventoryItem& item)
{
	// The condition: a shot lowers it (CWeapon::FireTrace), and it feeds the misfire's probability and the
	// dispersion of the next shot.
	io.Pod			("item.m_fCondition", item.m_fCondition);
	const u32 live	= item_classes(item);
	u32 classes		= live;
	io.CountLive	("item.classes", classes, live);
	if (classes != live)
		return;
	if (classes & c_item_weapon)		Weapon				(io, *smart_cast<CWeapon*>(&item));
	if (classes & c_item_magazined)		WeaponMagazined		(io, *smart_cast<CWeaponMagazined*>(&item));
	if (classes & c_item_pistol)		WeaponPistol		(io, *smart_cast<CWeaponPistol*>(&item));
	if (classes & c_item_shotgun)		WeaponShotgun		(io, *smart_cast<CWeaponShotgun*>(&item));
	if (classes & c_item_wgrenade)		WeaponWGrenade		(io, *smart_cast<CWeaponMagazinedWGrenade*>(&item));
	if (classes & c_item_rpg7)			WeaponRPG7			(io, *smart_cast<CWeaponRPG7*>(&item));
	if (classes & c_item_rg6)			RocketLauncher		(io, *smart_cast<CWeaponRG6*>(&item));	// CWeaponRG6 has no member of its own: its launcher
	if (classes & c_item_knife)			WeaponKnife			(io, *smart_cast<CWeaponKnife*>(&item));
	if (classes & c_item_binoculars)	WeaponBinoculars	(io, *smart_cast<CWeaponBinoculars*>(&item));
	if (classes & c_item_missile)		Missile				(io, *smart_cast<CMissile*>(&item));
	if (classes & c_item_grenade)		Grenade				(io, *smart_cast<CGrenade*>(&item));
	if (classes & c_item_bolt)			Bolt				(io, *smart_cast<CBolt*>(&item));
}

// --- CWeapon (Weapon.h), with its base CShootingObject (ShootingObject.h) -------------------------------
// CActor::UpdateCL sets the actor's aiming mode from the active weapon's zoom flag on every tick
// (Actor.cpp), and the aiming mode stops running and sprinting (Actor_Movement.cpp): the flag is
// simulation state. The zoom factor goes with it (set by a zoom in, read by the field of view and the
// dispersion); the rotation to the zoom moves the HUD model and the dispersion of a shot only (the view
// chunk actor_view holds it). A fire press runs the weapon's fire state machine (FireStart, state_Fire,
// StopShooting), whose shots take cartridges from the magazine and may misfire.
static_assert(sizeof(CShootingObject) == 200, "CShootingObject changed: update the tas state function of CWeapon");
static_assert(sizeof(CWeapon) == 1544, "CWeapon changed: update its tas state function");
void SStateAccess::Weapon(CStateIO& io, CWeapon& w)
{
	io.Skip			("CHudItemObject base");			// the HUD item (HudItem) and the inventory item (SlotItem: its condition; the inventory's lists)
	// CShootingObject: the trigger held (FireStart, FireEnd, StopShooting) and the time to the next shot
	// (state_Fire adds the fire interval per shot, UpdateCL counts it down).
	io.Pod			("CShootingObject.bWorking", w.bWorking);
	io.Pod			("CShootingObject.fTime", w.fTime);
	// The hit's power and impulse: configuration of a gun, but the knife writes the values of its stab
	// into them at every stab (CWeaponKnife::OnStateSwitch).
	io.Pod			("CShootingObject.fvHitPower", w.fvHitPower);
	io.Pod			("CShootingObject.fHitImpulse", w.fHitImpulse);
	io.Skip			("CShootingObject.m_vCurrentShootDir, m_vCurrentShootPos, m_iCurrentParentID");	// the last bullet's direction, origin and shooter (FireBullet): they feed only that bullet, which a frozen world does not add, and its shot particles; the direction draws rand(), which the session does not seed
	io.Skip			("CShootingObject.m_fPredBulletTime");	// the time of the last bullet, read only by the aim bullet of the next one (the bullet is not added)
	io.Skip			("CShootingObject.fTimeToFire, m_fStartBulletSpeed, fireDistance, fireDispersionBase, m_fMinRadius, m_fMaxRadius, m_fTimeToAim, m_bUseAimBullet, vLoadedShellPoint");	// configuration
	io.Skip			("CShootingObject.light_base_color .. light_time, m_bLightShotEnabled");	// the shot's light (render only; configuration); its frame stamp light_frame, which groups the light's draws of ::Random per frame, is in the cosmetic chunk actor_view (ActorView)
	io.Skip			("CShootingObject.m_sShellParticles, m_sFlameParticlesCurrent, m_sFlameParticles, m_pFlameParticles, m_sSmokeParticlesCurrent, m_sSmokeParticles, m_sShotParticles");	// particles (a silencer picks the current ones: an addon, configuration here)
	// CWeapon.
	io.Skip			("m_dwWeaponRemoveTime, m_dwWeaponIndependencyTime");	// game-time stamps of a dropped weapon: no restore crosses a drop (epoch, design 2026-12-05-tas-drop-prediction, D5), and a checkpoint after it holds the values of the uninterrupted run
	io.Skip			("m_bTriStateReload, m_bAutoSpawnAmmo");	// configuration
	io.Pod			("m_sub_state", w.m_sub_state);		// the tri-state reload's step; a shotgun's fire press during that reload ends it (CWeaponShotgun::Action)
	io.Pod			("bWorking2", w.bWorking2);			// the second fire held (Fire2Start, Fire2End: the knife's heavy stab)
	io.Pod			("bMisfire", w.bMisfire);			// a misfire (CheckForMisfire draws ::Random at every shot): from then on a fire press only clicks
	io.Skip			("m_flagsAddOnState, m_eScopeStatus, m_eSilencerStatus, m_eGrenadeLauncherStatus, m_sScopeName, m_sSilencerName, m_sGrenadeLauncherName, m_iScopeX .. m_iGrenadeLauncherY");	// the addons (configuration; attaching one needs the inventory window, a pulse the frozen run leaves out)
	io.Skip			("m_bZoomEnabled, m_fZoomRotateTime, m_UIScope, m_fIronSightZoomFactor, m_fScopeZoomFactor, m_bHideCrosshairInZoom");	// zoom configuration and the scope texture
	io.Pod			("m_bZoomMode", w.m_bZoomMode);
	io.Pod			("m_fZoomFactor", w.m_fZoomFactor);
	io.Skip			("m_fZoomRotationFactor");			// in the cosmetic chunk actor_view (ActorView)
	io.Skip			("m_strap_bone0, m_strap_bone1, m_StrapOffset, m_strapped_mode, m_can_be_strapped, m_Offset, eHandDependence, m_bIsSingleHanded");	// how the weapon is held and worn (configuration)
	io.Skip			("vLoadedFirePoint, vLoadedFirePoint2, m_firedeps");	// fire points (configuration) and the fire transform, recomputed from the HUD model on its next use in a frame (UpdateFireDependencies); it places the bullet and the particles
	io.Skip			("camMaxAngle .. camStepAngleHorz, fireDispersionConditionFactor, misfireProbability, misfireConditionK, conditionDecreasePerShot, m_fPDM_*, m_fMinRadius, m_fMaxRadius");	// recoil, dispersion and misfire parameters (configuration)
	io.Skip			("m_vRecoilDeltaAngle");			// scratch of GetRecoilDeltaAngle, written before it is returned
	io.Skip			("m_sFlameParticles2, m_pFlameParticles2");	// particles
	// The ammo: a shot takes the magazine's last cartridge (FireTrace, a launcher's round in
	// CWeaponMagazinedWGrenade::state_Fire); the knife refills its two at every stab (KnifeStrike).
	io.Pod			("iAmmoElapsed", w.iAmmoElapsed);
	Magazine		(io, w.m_magazine, false);
	io.Pod			("m_ammoType", w.m_ammoType);
	io.Ptr			("m_pAmmo", w.m_pAmmo);				// the ammo box of the last reload (a refused reload leaves it as it was, TryReload); live leaves it dangling after the box it emptied is destroyed, the frozen world keeps that box (a parked drop): every use writes it before reading it
	io.Pod			("m_set_next_ammoType_on_reload", w.m_set_next_ammoType_on_reload);
	io.Pod			("m_fCurrentCartirdgeDisp", w.m_fCurrentCartirdgeDisp);	// the last cartridge's dispersion factor, written by every GetFireDispersion with the cartridge: the zoom inertion's sway reads it on every tick (CActor::UpdateCL)
	io.Skip			("iMagazineSize, iBuckShot, m_ammoTypes, m_bHasTracers, m_u8TracerColorID, m_bAmmoWasSpawned");	// configuration, or changed only by an ammo switch, a launcher switch or the spawn of ammo (none runs in a frozen world)
	io.Skip			("m_ammoName, m_DefaultCartridge");	// written by a reload (design 2026-12-05-tas-reload-prediction): m_ammoName is the user interface's text of the box's short name; ReloadMagazine loads m_DefaultCartridge again whenever its type is not m_ammoType before it copies it, so a stale one is never used
	io.Skip			("iAmmoCurrent, m_dwAmmoCurrentCalcFrame");	// a cache of the ammo in the inventory's boxes, counted again when the inventory changes (GetAmmoCurrent against CInventory::ModifyFrame); only the user interface, the AI and scripts read it. A restore zeroes the frame (below), so the next read counts the restored boxes again
	if (io.Restoring())
		w.m_dwAmmoCurrentCalcFrame	= 0;
	io.Skip			("m_ef_main_weapon_type, m_ef_weapon_type, m_addon_holder_range_modifier, m_addon_holder_fov_modifier");	// AI evaluation types and addon modifiers (configuration)
}

// --- The magazine (xr_vector<CCartridge>, WeaponAmmo.h) ---------------------------------------------------
// Within one load a frozen world takes cartridges from the end of a magazine (a shot), appends a box's
// cartridges at its end (a reload, with tas_editor_predict_reload: copies of m_DefaultCartridge with the
// box's values, CWeaponAmmo::Get) or, for the knife, refills it to two (KnifeStrike). Every cartridge in it
// is of the magazine's one type (a reload with another type unloads first, CWeaponMagazined::ReloadMagazine), and
// a shot changes the last cartridge only right before it takes it (its tracer flag and colour,
// FireTrace). So its count, its type and the values of its last cartridge (the next one fired) describe
// it. A restore cuts the magazine or appends copies of its last cartridge (by copy-assignment), or, when
// it is empty, cartridges loaded from the section (CCartridge::Load), with the captured values; never a
// byte copy, because the section and the short name are shared strings. The count and the type are
// compared and hashed; the section text and the values follow from the type and are compared within
// one load only (their bytes are those of the load's strings and configuration). The knife's cartridges
// have no section (KnifeStrike builds them on the stack): their type and tracer colour are never set
// and nothing reads them, so they are stored as 0 (the type as an empty magazine's) and a restore
// leaves them.
static_assert(sizeof(CCartridge) == 56, "CCartridge changed: update the tas state function of the magazine");
namespace {
	struct SCartridgeValues {
		float	k_dist, k_disp, k_hit, k_impulse, k_pierce, k_ap, k_air_res;
		s32		buck_shot;
		float	impair;
		float	wallmark_size;
		u8		color_id;
		u8		local_type;
		u16		material;
		u8		flags;
		u8		pad[3];		// zero: the struct is hashed whole
	};

	void cartridge_values(const CCartridge& c, bool has_section, SCartridgeValues& v)
	{
		ZeroMemory		(&v, sizeof(v));
		v.k_dist		= c.m_kDist;
		v.k_disp		= c.m_kDisp;
		v.k_hit			= c.m_kHit;
		v.k_impulse		= c.m_kImpulse;
		v.k_pierce		= c.m_kPierce;
		v.k_ap			= c.m_kAP;
		v.k_air_res		= c.m_kAirRes;
		v.buck_shot		= c.m_buckShot;
		v.impair		= c.m_impair;
		v.wallmark_size	= c.fWallmarkSize;
		v.color_id		= has_section ? c.m_u8ColorID : 0;
		v.local_type	= has_section ? c.m_LocalAmmoType : 0;
		v.material		= c.bullet_material_idx;
		v.flags			= c.m_flags.flags;
	}

	void set_cartridge_values(CCartridge& c, bool has_section, const SCartridgeValues& v)
	{
		c.m_kDist				= v.k_dist;
		c.m_kDisp				= v.k_disp;
		c.m_kHit				= v.k_hit;
		c.m_kImpulse			= v.k_impulse;
		c.m_kPierce				= v.k_pierce;
		c.m_kAP					= v.k_ap;
		c.m_kAirRes				= v.k_air_res;
		c.m_buckShot			= v.buck_shot;
		c.m_impair				= v.impair;
		c.fWallmarkSize			= v.wallmark_size;
		if (has_section)
		{
			c.m_u8ColorID		= v.color_id;
			c.m_LocalAmmoType	= v.local_type;
		}
		c.bullet_material_idx	= v.material;
		c.m_flags.assign		(v.flags);
	}
}

void SStateAccess::Magazine(CStateIO& io, xr_vector<CCartridge>& magazine, bool launcher)
{
	// The names outlive the visit (the compare modes tell a name by its pointer).
	static LPCSTR const names[2][4] = {
		{ "m_magazine.count", "m_magazine.type", "m_magazine.section", "m_magazine.cartridge" },
		{ "m_magazine2.count", "m_magazine2.type", "m_magazine2.section", "m_magazine2.cartridge" },
	};
	LPCSTR const* name	= names[launcher ? 1 : 0];
	u32 count			= io.Capturing() ? (u32)magazine.size() : 0;
	io.CountMax			(name[0], count, 1024);		// far above every magazine of the game
	const CCartridge* last	= io.Capturing() && !magazine.empty() ? &magazine.back() : 0;
	const bool sectioned	= last && last->m_ammoSect.size();
	u32 type			= sectioned ? u32(last->m_LocalAmmoType) : u32(-1);	// u32(-1): an empty magazine, or the knife's
	io.Pod				(name[1], type);
	string64			section;
	bounded_text		(section, sectioned ? *last->m_ammoSect : 0);
	io.Unhashed			(name[2], section, sizeof(section));
	SCartridgeValues	values;
	ZeroMemory			(&values, sizeof(values));
	if (last)
		cartridge_values(*last, sectioned, values);
	io.Unhashed			(name[3], &values, sizeof(values));
	if (!io.Restoring())
		return;
	const bool has_section	= section[0] != 0;
	if (count < magazine.size())
		magazine.erase	(magazine.begin() + count, magazine.end());
	while (magazine.size() < count)
	{
		CCartridge		cartridge;
		if (!magazine.empty())
			cartridge	= magazine.back();
		else if (has_section)
			cartridge.Load	(section, u8(type));
		set_cartridge_values(cartridge, has_section, values);
		magazine.push_back	(cartridge);
	}
}

// --- CWeaponMagazined (WeaponMagazined.h), with CWeaponCustomPistol (WeaponCustomPistol.h) ------------
// The queue of a fire press: how many shots it fires (the fire mode: -1 automatic, 1 single, more a
// burst), how many it has fired, whether its first shot is still to come (state_Fire fires it at once)
// and whether a full queue stopped it; the fire mode itself, which the firemode pulse changes in a
// frozen run. CWeaponCustomPistol adds no member (its fire mode is always single).
static_assert(sizeof(CWeaponMagazined) == 1896, "CWeaponMagazined changed: update its tas state function");
static_assert(sizeof(CWeaponCustomPistol) == sizeof(CWeaponMagazined), "CWeaponCustomPistol gained a member: give it a tas state function");
void SStateAccess::WeaponMagazined(CStateIO& io, CWeaponMagazined& w)
{
	io.Skip			("sndShow, sndHide, sndShot, sndEmptyClick, sndReload, sndSilencerShot, m_pSndShotCurrent, dwUpdateSounds_Frame");	// sounds (a silencer picks the shot sound: an addon) and the frame of their last update
	io.Skip			("m_sSilencerFlameParticles, m_sSilencerSmokeParticles, m_eSoundShow, m_eSoundHide, m_eSoundShot, m_eSoundEmptyClick, m_eSoundReload, mhud");	// particles, the AI's sound types and the HUD's motions (configuration)
	io.Pod			("m_iQueueSize", w.m_iQueueSize);
	io.Pod			("m_iShotNum", w.m_iShotNum);
	// Whether a full queue stopped the last press. No constructor initialises it: it is written only by a
	// fire press (switch2_Fire of CWeaponMagazined, CWeaponCustomPistol, from which the binoculars derive,
	// and CWeaponSVD) and by the last shot of a queue (state_Fire), and read only by the AI. So every weapon
	// that has not fired yet holds what the heap held (another value in every boot). Compared within one
	// load and restored, not hashed, as the fire mode of a weapon without modes below.
	io.Unhashed		("m_bStopedAfterQueueFired", &w.m_bStopedAfterQueueFired, sizeof(w.m_bStopedAfterQueueFired));
	io.Pod			("m_bFireSingleShot", w.m_bFireSingleShot);
	// The fire mode and its text in the user interface, written with the mode (SetQueueSize). A weapon
	// without fire modes never writes either (its constructor and Load leave them as the heap held, unless
	// a saved game's data sets them): there they are compared within one load and not hashed.
	string16		mode_text;
	bounded_text	(mode_text, io.Capturing() ? w.m_sCurFireMode : 0);
	if (w.m_bHasDifferentFireModes)
	{
		io.Pod		("m_iCurFireMode", w.m_iCurFireMode);
		io.Pod		("m_sCurFireMode", mode_text);
	}
	else
	{
		io.Unhashed	("m_iCurFireMode", &w.m_iCurFireMode, sizeof(w.m_iCurFireMode));
		io.Unhashed	("m_sCurFireMode", mode_text, sizeof(mode_text));
	}
	if (io.Restoring())
		strcpy_s	(w.m_sCurFireMode, sizeof(w.m_sCurFireMode), mode_text);
	io.Pod			("m_bLockType", w.m_bLockType);		// set only while a reload refills the magazine (ReloadMagazine)
	io.Skip			("m_vStartPos, m_vStartDir");		// the origin and direction of a queue's first shots (state_Fire): they feed only the bullets
	io.Skip			("m_iShootEffectorStart, m_bHasDifferentFireModes, m_aFireModes, m_iPrefferedFireMode");	// configuration
}

// --- CWeaponPistol (WeaponPistol.h) --------------------------------------------------------------------
static_assert(sizeof(CWeaponPistol) == 2264, "CWeaponPistol changed: update its tas state function");
void SStateAccess::WeaponPistol(CStateIO& io, CWeaponPistol& w)
{
	io.Pod			("m_opened", w.m_opened);			// the slide held open after the last round: it picks the motions of the show, the idle, the shot and the reload
	io.Skip			("sndClose, m_eSoundClose, mhud_pistol, mhud_pistol_r, wm_mhud_r");	// a sound, its AI type and the HUD's motions (configuration)
}

// --- CWeaponShotgun (WeaponShotgun.h) ------------------------------------------------------------------
// The tri-state reload's step is CWeapon::m_sub_state (Weapon).
static_assert(sizeof(CWeaponShotgun) == 2056, "CWeaponShotgun changed: update its tas state function");
void SStateAccess::WeaponShotgun(CStateIO& io, CWeaponShotgun& /*w*/)
{
	io.Skip			("sndShotBoth, m_eSoundShotBoth, m_eSoundOpen, m_eSoundAddCartridge, m_eSoundClose, m_sndOpen, m_sndAddCartridge, m_sndClose");	// sounds and their AI types
	io.Skip			("mhud_shot_boths, mhud_open, mhud_add_cartridge, mhud_close");	// the HUD's motions (configuration)
}

// --- CWeaponMagazinedWGrenade (WeaponMagazinedWGrenade.h) ----------------------------------------------
// The launcher mode decides which magazine and ammo types are the weapon's own (PerformSwitchGL swaps
// them with the second ones). Only the launcher pulse switches it, which the frozen run leaves out: a
// restore into another mode is refused. A shot of the launcher pops its round (state_Fire) and is not
// fired (the round stays attached, the launcher's rockets).
static_assert(sizeof(CWeaponMagazinedWGrenade) == 2368, "CWeaponMagazinedWGrenade changed: update its tas state function");
void SStateAccess::WeaponWGrenade(CStateIO& io, CWeaponMagazinedWGrenade& w)
{
	u32 mode		= w.m_bGrenadeMode ? 1 : 0;
	io.CountLive	("m_bGrenadeMode", mode, w.m_bGrenadeMode ? 1 : 0);
	Magazine		(io, w.m_magazine2, true);			// the magazine of the other mode
	io.Pod			("m_ammoType2", w.m_ammoType2);
	io.Ptr			("m_pAmmo2", w.m_pAmmo2);
	io.Skip			("m_ammoSect2, m_ammoTypes2, m_ammoName2, iMagazineSize2, m_DefaultCartridge2, grenade_bone_name");	// configuration of the other mode, swapped only by a launcher switch
	io.Skip			("sndShotG, sndReloadG, sndSwitch, mhud_idle_g .. mhud_hide_w_gl");	// sounds and the HUD's motions (configuration)
	RocketLauncher	(io, w);
}

// --- CRocketLauncher (RocketLauncher.h) ----------------------------------------------------------------
// The rockets attached to the launcher and those launched and not yet detached: object pointers, valid
// within one load, each followed by its id (as pointer_list does). A frozen world launches none: the
// round stays attached, so a restore finds it where it was.
static_assert(sizeof(CRocketLauncher) == 32, "CRocketLauncher changed: update its tas state function");
void SStateAccess::RocketLauncher(CStateIO& io, CRocketLauncher& l)
{
	pointer_list	(io, "m_rockets", "m_rockets.id", id_rocket, l.m_rockets);
	pointer_list	(io, "m_launched_rockets", "m_launched_rockets.id", id_rocket, l.m_launched_rockets);
	io.Skip			("m_fLaunchSpeed");					// configuration
}

// --- CWeaponRPG7 (WeaponRPG7.h) and CWeaponRG6 (WeaponRG6.h) ---------------------------------------------
static_assert(sizeof(CWeaponRPG7) == 1944, "CWeaponRPG7 changed: update its tas state function");
static_assert(sizeof(CWeaponRG6) == 2088, "CWeaponRG6 changed: give it a tas state function");
void SStateAccess::WeaponRPG7(CStateIO& io, CWeaponRPG7& w)
{
	io.Skip			("m_sGrenadeBoneName, m_sHudGrenadeBoneName, m_sRocketSection");	// configuration
	RocketLauncher	(io, w);
}

// --- CWeaponKnife (WeaponKnife.h) ----------------------------------------------------------------------
// A stab: its first motion runs (m_attackStart), and its end strikes with the hit the stab chose (the
// primary or the heavy one, OnStateSwitch). The hit's type and power are written at the start of every
// stab, before its strike reads them, and are left unset before the first one (another value in every
// boot): compared within one load and restored, not hashed.
static_assert(sizeof(CWeaponKnife) == 1768, "CWeaponKnife changed: update its tas state function");
void SStateAccess::WeaponKnife(CStateIO& io, CWeaponKnife& w)
{
	io.Pod			("m_attackStart", w.m_attackStart);
	io.Unhashed		("m_eHitType", &w.m_eHitType, sizeof(w.m_eHitType));
	io.Unhashed		("fCurrentHit", &w.fCurrentHit, sizeof(w.fCurrentHit));
	io.Skip			("m_eHitType_1, fvHitPower_1, fHitImpulse_1, m_eHitType_2, fvHitPower_2, fHitImpulse_2, fWallmarkSize, knife_material_idx");	// configuration
	io.Skip			("mhud_idle .. mhud_attack2_e, m_sndShot");	// the HUD's motions and a sound
}

// --- CWeaponBinoculars (WeaponBinoculars.h) ------------------------------------------------------------
static_assert(sizeof(CWeaponBinoculars) == 1944, "CWeaponBinoculars changed: update its tas state function");
void SStateAccess::WeaponBinoculars(CStateIO& io, CWeaponBinoculars& w)
{
	io.Pod			("m_fRTZoomFactor", w.m_fRTZoomFactor);	// the zoom factor a zoom out keeps for the next zoom in
	io.Skip			("m_bVision");						// configuration
	io.Skip			("m_binoc_vision");					// the user interface's marks of what the zoom sees: in the cosmetic chunk actor_view (ActorView)
	io.Skip			("sndZoomIn, sndZoomOut");			// sounds
}

// --- CMissile (Missile.h): a grenade or a bolt in hand ------------------------------------------------
// A press asks for the throw (m_throw); fire throws at the constant force, zoom at the force that grows
// while the item is held ready (m_constpower, m_fThrowForce, UpdateCL); the throw's end computes the start
// matrix and direction (setup_throw_params) and records the throw (Throw). The state machine and its
// motion's end are the HUD item's (HudItem).
static_assert(sizeof(CMissile) == 920, "CMissile changed: update its tas state function");
void SStateAccess::Missile(CStateIO& io, CMissile& m)
{
	io.Skip			("CHudItemObject base");			// the HUD item (HudItem) and the inventory item (SlotItem)
	io.Pod			("m_throw", m.m_throw);
	io.Pod			("m_constpower", m.m_constpower);
	io.Pod			("m_fThrowForce", m.m_fThrowForce);
	io.Pod			("m_throw_direction", m.m_throw_direction);
	io.Pod			("m_throw_matrix", m.m_throw_matrix);
	io.Ptr			("m_fake_missile", m.m_fake_missile);	// the spawned missile a live throw releases: a frozen world spawns none; one spawned in a live part stays a child
	io.TimeMs		("m_dwDestroyTime", m.m_dwDestroyTime, 0xffffffff);	// a stamp of the logical clock, set on a thrown missile only; 0xffffffff: none
	io.Skip			("m_dwDestroyTimeMax, m_fMinForce, m_fConstForce, m_fMaxForce, m_fForceGrowSpeed, m_vThrowPoint, m_vThrowDir, m_vHudThrowPoint, m_vHudThrowDir, m_sAnimShow .. m_sAnimThrowEnd, m_ef_weapon_type");	// configuration
	io.Skip			("sndPlaying");						// a sound
}

// --- CGrenade (Grenade.h) ------------------------------------------------------------------------------
static_assert(sizeof(CGrenade) == 1192, "CGrenade changed: update its tas state function");
void SStateAccess::Grenade(CStateIO& io, CGrenade& g)
{
	// m_thrown stays the first field: TasEdWorldFreezeCountThrown (TasEdWorld.cpp) captures a grenade with this
	// visitor and reads byte 0 as m_thrown, because this visitor is the one friend of CGrenade.
	io.Pod			("m_thrown", g.m_thrown);			// thrown and not replaced yet: in a frozen world the same grenade shows again at the throw's end (CGrenade::OnAnimationEnd)
	io.Skip			("CExplosive base");				// the explosion's state: the grenade in hand never explodes, and a frozen world explodes nothing (no missile is spawned, no explosion event sent)
	io.Skip			("m_dwGrenadeIndependencyTime");	// set when the grenade leaves its owner or comes back (OnH_A_Independent, OnH_A_Chield), never in a frozen run
	io.Skip			("m_dwGrenadeRemoveTime, m_grenade_detonation_threshold_hit");	// configuration
	io.Skip			("sndCheckout, m_eSoundCheckout");	// a sound and its AI type
}

// --- CBolt (Bolt.h) ------------------------------------------------------------------------------------
static_assert(sizeof(CBolt) == 928, "CBolt changed: update its tas state function");
void SStateAccess::Bolt(CStateIO& io, CBolt& b)
{
	io.Skip			("IDamageSource base");				// an interface
	io.Pod			("m_thrower_id", b.m_thrower_id);	// the thrower, set when the bolt is taken (OnH_A_Chield)
}

// --- CCameraManager (CameraManager.h): the actor's camera manager and the effectors a throw reads ------
// The camera manager's position and direction follow the actor's camera with an inertion (Update), and
// its effectors bend them; a throw starts at that position along that direction (CActor::g_fireParams),
// and a throw in the first tick after a restore may read them before the actor's update writes them.
// The effectors that a throw reads or that write the camera are captured whole, configuration included,
// in the order of the manager's list (Update applies them from the last to the first, each bending what
// the later ones gave): the bobbing (CEffectorBobbing, the actor's pCamBobbing), the shot effector
// (CCameraShotEffector, added at a shot, removed at a hide; it writes the recoil into the first-eye
// camera's yaw and pitch), the zoom inertion (CEffectorZoomInertion, added at a zoom in, removed at a
// zoom out) and the fall (CEffectorFall, added at every landing, CActor::g_Physics; for about 0.3 s it
// lowers the position by a dip, so a throw or a shot in that time starts lower). A restore rebuilds that
// part of the list: it removes those the capture did not hold, creates those it held (a constructor
// reads the effector's configuration and seeds its generator from the real time; every member is
// written after it) and puts them after the other effectors, in the captured order. The other effectors
// change only the view (a hit's shake) and are kept where they are.
// The fall effector was once removed by every restore instead (StateFixupActor): a restore into the
// time of a landing's dip then lost the dip, and the first tick after it gave the camera manager another
// position than the recorded run (the round trip's "FAIL at tick 126 field actor.camera_manager.vPosition",
// at the one restore tick that lies inside a dip).
static_assert(sizeof(CCameraManager) == 152, "CCameraManager changed: update its tas state function");
namespace {
	enum { c_effector_bobbing = 1, c_effector_shot = 2, c_effector_zoom = 3, c_effector_fall = 4, c_effector_kinds = 4 };

	u32 effector_kind(CEffectorCam* e)
	{
		if (smart_cast<CEffectorBobbing*>(e))		return c_effector_bobbing;
		if (smart_cast<CCameraShotEffector*>(e))	return c_effector_shot;
		if (smart_cast<CEffectorZoomInertion*>(e))	return c_effector_zoom;
		if (smart_cast<CEffectorFall*>(e))			return c_effector_fall;
		return 0;
	}

	CEffectorCam* find_effector(EffectorCamVec& list, u32 kind)
	{
		for (u32 i = 0; i < list.size(); ++i)
			if (effector_kind(list[i]) == kind)
				return list[i];
		return 0;
	}

	// The objects the modes that write nothing visit (check, compare, hash, describe): they read only the
	// fields' sizes, never the objects.
	CEffectorBobbing&		scratch_bobbing	()	{ static CEffectorBobbing s;							return s; }
	CCameraShotEffector&	scratch_shot	()	{ static CCameraShotEffector s(1.f, 1.f, 1.f, 1.f, 1.f);	return s; }
	CEffectorZoomInertion&	scratch_zoom	()	{ static CEffectorZoomInertion s;						return s; }
	CEffectorFall&			scratch_fall	()	{ static CEffectorFall s(0.f);							return s; }
}

void SStateAccess::CameraManager(CStateIO& io, CActor& a)
{
	CCameraManager& m	= a.Cameras();
	io.Pod			("camera_manager.vPosition", m.vPosition);
	io.Pod			("camera_manager.vDirection", m.vDirection);
	io.Pod			("camera_manager.vNormal", m.vNormal);
	io.Pod			("camera_manager.vRight", m.vRight);
	io.Skip			("camera_manager.fFov, fFar, fAspect");	// the projection, eased toward the camera's every update: in the cosmetic chunk actor_view (ActorView)
	io.Skip			("camera_manager.m_bAutoApply");	// configuration
	io.Skip			("camera_manager.pp_affected, m_EffectorsPP");	// the post-process and its effectors (render only)
	EffectorCamVec& list	= m.m_EffectorsCam;
	u32 kinds[c_effector_kinds];
	u32 count		= 0;
	if (io.Capturing())
		for (u32 i = 0; i < list.size() && count < c_effector_kinds; ++i)
			if (const u32 kind = effector_kind(list[i]))
				kinds[count++]	= kind;
	io.CountMax		("camera_manager.effectors", count, c_effector_kinds);
	CEffectorCam* ordered[c_effector_kinds];
	u32 seen		= 0;
	for (u32 i = 0; i < count; ++i)
	{
		u32 kind	= io.Capturing() ? kinds[i] : 0;
		io.Count	("camera_manager.effector", kind);
		// The manager holds one effector of a type (AddCamEffector removes the one there was).
		if (!io.Capturing() && !io.Broken() && (kind < 1 || kind > c_effector_kinds || (seen & (1 << kind))))
			io.Fail	("camera_manager.effector");
		if (io.Broken())
			return;
		seen		|= 1 << kind;
		CEffectorCam* live	= io.Capturing() || io.Restoring() ? find_effector(list, kind) : 0;
		if (io.Restoring() && !live)
		{
			if (kind == c_effector_bobbing)
				live		= a.pCamBobbing = xr_new<CEffectorBobbing>();
			else if (kind == c_effector_shot)
				live		= xr_new<CCameraShotEffector>(1.f, 1.f, 1.f, 1.f, 1.f);
			else if (kind == c_effector_zoom)
				live		= xr_new<CEffectorZoomInertion>();
			else
				live		= xr_new<CEffectorFall>(0.f);
			list.push_back	(live);
		}
		if (io.Restoring())
			ordered[i]	= live;
		if (kind == c_effector_bobbing)
			Bobbing		(io, live ? *smart_cast<CEffectorBobbing*>(live) : scratch_bobbing());
		else if (kind == c_effector_shot)
			ShotEffector(io, live ? *smart_cast<CCameraShotEffector*>(live) : scratch_shot());
		else if (kind == c_effector_zoom)
			ZoomInertion(io, live ? *smart_cast<CEffectorZoomInertion*>(live) : scratch_zoom());
		else
			FallEffector(io, live ? *smart_cast<CEffectorFall*>(live) : scratch_fall());
	}
	if (!io.Restoring())
		return;
	// The captured effectors are taken out and put back at the end in their order; the others of their
	// kinds are deleted (the actor's pointer to its bobbing with them).
	for (u32 k = 0; k < list.size(); )
	{
		CEffectorCam* e	= list[k];
		bool captured	= false;
		for (u32 i = 0; i < count; ++i)
			captured	= captured || ordered[i] == e;
		if (!captured && !effector_kind(e))
		{
			++k;
			continue;
		}
		list.erase		(list.begin() + k);
		if (!captured)
		{
			if (e == a.pCamBobbing)
				a.pCamBobbing	= 0;
			xr_delete	(e);
		}
	}
	for (u32 i = 0; i < count; ++i)
		list.push_back	(ordered[i]);
}

// --- CEffectorBobbing (EffectorBobbing.h) --------------------------------------------------------------
// The walk's sway of the camera: its phase advances by the frame time on every update and fades in and
// out as the actor starts and stops (Process); the actor sets its movement state on every update
// (SetState).
static_assert(sizeof(CEffectorBobbing) == 72, "CEffectorBobbing changed: update its tas state function");
void SStateAccess::Bobbing(CStateIO& io, CEffectorBobbing& e)
{
	io.Pod			("bobbing.eType", e.eType);
	io.Pod			("bobbing.fLifeTime", e.fLifeTime);
	io.Pod			("bobbing.fTime", e.fTime);
	io.Pod			("bobbing.fReminderFactor", e.fReminderFactor);
	io.Pod			("bobbing.dwMState", e.dwMState);
	io.Pod			("bobbing.is_limping", e.is_limping);
	io.Pod			("bobbing.m_bZoomMode", e.m_bZoomMode);
	// The configuration (section bobbing_effector), written into an effector a restore creates.
	io.Pod			("bobbing.m_fAmplitudeRun", e.m_fAmplitudeRun);
	io.Pod			("bobbing.m_fAmplitudeWalk", e.m_fAmplitudeWalk);
	io.Pod			("bobbing.m_fAmplitudeLimp", e.m_fAmplitudeLimp);
	io.Pod			("bobbing.m_fSpeedRun", e.m_fSpeedRun);
	io.Pod			("bobbing.m_fSpeedWalk", e.m_fSpeedWalk);
	io.Pod			("bobbing.m_fSpeedLimp", e.m_fSpeedLimp);
	// Declared and never written or read: they hold what the heap held (another value in every boot).
	io.Unhashed		("bobbing.vAngleAmplitude", &e.vAngleAmplitude, sizeof(e.vAngleAmplitude));
	io.Unhashed		("bobbing.fYAmplitude", &e.fYAmplitude, sizeof(e.fYAmplitude));
	io.Unhashed		("bobbing.fSpeed", &e.fSpeed, sizeof(e.fSpeed));
}

// --- CEffectorFall (EffectorFall.h) --------------------------------------------------------------------
// The dip of a landing: its phase advances by the frame time on every update, and while it is below 1 it
// lowers the camera manager's position by the landing's power (Process); at 1 it ends its life, and the
// next update removes it. The constructor writes every member.
static_assert(sizeof(CEffectorFall) == 20, "CEffectorFall changed: update its tas state function");
void SStateAccess::FallEffector(CStateIO& io, CEffectorFall& e)
{
	io.Pod			("fall.eType", e.eType);
	io.Pod			("fall.fLifeTime", e.fLifeTime);
	io.Pod			("fall.fPower", e.fPower);
	io.Pod			("fall.fPhase", e.fPhase);
}

// --- CCameraShotEffector (EffectorShot.h), with CWeaponShotEffector ------------------------------------
// The recoil of the shots: each shot kicks the angles by draws of the effector's own generator, seeded
// once per burst from the actor's shot seed (SetRndSeed, m_LastSeed); the angles relax on every update.
// An automatic or burst shot writes the kick into the first-eye camera at once, a single shot at the
// next shot (CActor::on_weapon_shot_start). The generator and the seed are what the actor's shot seed is
// (Actor): restored and compared within one load, not hashed.
static_assert(sizeof(CWeaponShotEffector) == 60, "CWeaponShotEffector changed: update the tas state function of the shot effector");
static_assert(sizeof(CCameraShotEffector) == 76, "CCameraShotEffector changed: update its tas state function");
void SStateAccess::ShotEffector(CStateIO& io, CCameraShotEffector& e)
{
	CWeaponShotEffector& s	= e;
	io.Pod			("shot.eType", e.eType);
	io.Pod			("shot.fLifeTime", e.fLifeTime);
	io.Pod			("shot.fAngleVert", s.fAngleVert);
	io.Pod			("shot.fAngleVertMax", s.fAngleVertMax);
	io.Pod			("shot.fAngleVertFrac", s.fAngleVertFrac);
	io.Pod			("shot.fAngleHorz", s.fAngleHorz);
	io.Pod			("shot.fAngleHorzMax", s.fAngleHorzMax);
	io.Pod			("shot.fAngleHorzStep", s.fAngleHorzStep);
	io.Pod			("shot.fRelaxSpeed", s.fRelaxSpeed);
	io.Pod			("shot.fLastDeltaVert", s.fLastDeltaVert);
	io.Pod			("shot.fLastDeltaHorz", s.fLastDeltaHorz);
	io.Pod			("shot.bActive", s.bActive);
	io.Pod			("shot.bSingleShoot", s.bSingleShoot);
	io.Pod			("shot.bSSActive", s.bSSActive);
	io.Unhashed		("shot.m_Random", (void*)&s.m_Random, sizeof(s.m_Random));
	io.Unhashed		("shot.m_LastSeed", &s.m_LastSeed, sizeof(s.m_LastSeed));
	io.Ptr			("shot.m_pActor", e.m_pActor);
}

// --- CEffectorZoomInertion (EffectorZoomInertion.h) ----------------------------------------------------
// The aim's sway while zoomed: a point that moves toward targets drawn from the effector's own
// generator, seeded at every zoom in from the actor's zoom seed (CWeaponMagazined::OnZoomIn); the
// dispersion of the weapon sizes it on every tick (SetParams, CActor::UpdateCL). The generator is what the
// zoom seed is (Actor): restored and compared within one load, not hashed.
static_assert(sizeof(CEffectorZoomInertion) == 116, "CEffectorZoomInertion changed: update its tas state function");
void SStateAccess::ZoomInertion(CStateIO& io, CEffectorZoomInertion& e)
{
	io.Pod			("zoom.eType", e.eType);
	io.Pod			("zoom.fLifeTime", e.fLifeTime);
	io.Pod			("zoom.m_fFloatSpeed", e.m_fFloatSpeed);
	io.Pod			("zoom.m_fDispRadius", e.m_fDispRadius);
	io.Pod			("zoom.m_fEpsilon", e.m_fEpsilon);
	io.Pod			("zoom.m_vCurrentPoint", e.m_vCurrentPoint);
	io.Pod			("zoom.m_vLastPoint", e.m_vLastPoint);
	io.Pod			("zoom.m_vTargetPoint", e.m_vTargetPoint);
	io.Pod			("zoom.m_vTargetVel", e.m_vTargetVel);
	// The direction of the last update: no constructor or Load writes it, and the first Process reads it
	// before it writes it, so an effector created in a tick and captured before its first update holds what
	// the heap held (another value in every boot). Compared within one load and restored, not hashed.
	io.Unhashed		("zoom.m_vOldCameraDir", &e.m_vOldCameraDir, sizeof(e.m_vOldCameraDir));
	io.Pod			("zoom.m_dwTimePassed", e.m_dwTimePassed);
	// The configuration (section zoom_inertion_effector and the weapon's own ezi_ lines, Init), written
	// into an effector a restore creates.
	io.Pod			("zoom.m_fCameraMoveEpsilon", e.m_fCameraMoveEpsilon);
	io.Pod			("zoom.m_fDispMin", e.m_fDispMin);
	io.Pod			("zoom.m_fSpeedMin", e.m_fSpeedMin);
	io.Pod			("zoom.m_fZoomAimingDispK", e.m_fZoomAimingDispK);
	io.Pod			("zoom.m_fZoomAimingSpeedK", e.m_fZoomAimingSpeedK);
	io.Pod			("zoom.m_dwDeltaTime", e.m_dwDeltaTime);
	io.Unhashed		("zoom.m_Random", (void*)&e.m_Random, sizeof(e.m_Random));
}

// --- The view state of the actor: what it looks at, and the rotation of its weapons to the zoom --------
// Restored, neither compared nor hashed (the comment at the pointers in Actor above). The pointers are
// valid within one load. The rotation to the zoom advances with the frame time and decides, while the
// weapon renders, whether a scope hides the HUD model (CHudItem::m_bRenderHud): both follow the rendered
// frames, not the ticks. The camera manager's projection eases toward the camera's on every update and
// reaches only the device. A weapon's light_frame is the frame of its last shot's light: a shot in the
// same frame draws no new colour from ::Random (CShootingObject::Light_Start), so the stamp groups those
// draws by the rendered frames; it is uninitialised before the first shot. The binoculars' vision marks
// what the zoom sees for the user interface; a restore creates or deletes it to match the capture (a new
// one starts with no marks and finds them on its next update).
void SStateAccess::ActorView(CStateIO& io, CActor& a)
{
	io.BeginChunk	("actor_view", true);
	io.Ptr			("m_pUsableObject", a.m_pUsableObject);
	io.Ptr			("m_pPersonWeLookingAt", a.m_pPersonWeLookingAt);
	io.Ptr			("m_pVehicleWeLookingAt", a.m_pVehicleWeLookingAt);
	io.Ptr			("m_pObjectWeLookingAt", a.m_pObjectWeLookingAt);
	io.Ptr			("m_pInvBoxWeLookingAt", a.m_pInvBoxWeLookingAt);
	io.Ptr			("inventory.m_pTarget", a.inventory().m_pTarget);
	// The noise meter of the HUD: raised when the actor hears its own sounds (CActor::feel_sound_new,
	// called by the sound engine's update, not by a tick), lowered every frame (CActor::UpdateCL).
	io.Pod			("m_snd_noise", a.m_snd_noise);
	// The step sound timer of the material manager (Task 18 of plan 2): its only reader is the step
	// sound in CMaterialManager::update, which nothing calls in this game, and nothing initialises it
	// (the constructor and reinit leave it), so a boot gives whatever the heap held (0 against 75202C44
	// between two boots, E1b). It times a sound and a draw of ::Random only: cosmetic.
	io.Pod			("m_time_to_step", a.material().m_time_to_step);
	const u32 slots	= (u32)a.inventory().m_slots.size();
	for (u32 i = 0; i < slots; ++i)
	{
		PIItem item		= a.inventory().m_slots[i].m_pIItem;
		CHudItem* hud	= item ? smart_cast<CHudItem*>(item) : 0;
		u32 has_hud		= hud ? 1 : 0;
		io.CountLive	("hud_item", has_hud, hud ? 1 : 0);
		if (has_hud && hud)
			io.Pod		("m_bRenderHud", hud->m_bRenderHud);
		CWeapon* weapon	= item ? smart_cast<CWeapon*>(item) : 0;
		u32 present		= weapon ? 1 : 0;
		io.CountLive	("weapon", present, weapon ? 1 : 0);
		if (present && weapon)
		{
			io.Pod		("m_fZoomRotationFactor", weapon->m_fZoomRotationFactor);
			io.Frame	("light_frame", weapon->light_frame);
		}
		CWeaponBinoculars* binoculars	= item ? smart_cast<CWeaponBinoculars*>(item) : 0;
		u32 has_binoculars	= binoculars ? 1 : 0;
		io.CountLive	("binoculars", has_binoculars, binoculars ? 1 : 0);
		if (has_binoculars && binoculars)
		{
			u32 vision	= binoculars->m_binoc_vision ? 1 : 0;
			io.Pod		("m_binoc_vision", vision);
			if (io.Restoring() && vision && !binoculars->m_binoc_vision)
				binoculars->m_binoc_vision	= xr_new<CBinocularsVision>(binoculars);
			else if (io.Restoring() && !vision && binoculars->m_binoc_vision)
				xr_delete	(binoculars->m_binoc_vision);
		}
	}
	CCameraManager& cameras	= a.Cameras();
	io.Pod			("camera_manager.fFov", cameras.fFov);
	io.Pod			("camera_manager.fFar", cameras.fFar);
	io.Pod			("camera_manager.fAspect", cameras.fAspect);
}

// --- CMaterialManager (material_manager.h): the last foot material and the step state -----------------
static_assert(sizeof(CMaterialManager) == 48, "CMaterialManager changed: update its tas state function");
void SStateAccess::MaterialManager(CStateIO& io, CMaterialManager& m)
{
	io.Pod			("m_run_mode", m.m_run_mode);
	io.Skip			("m_time_to_step");				// the step sound timer: in the cosmetic chunk actor_view (ActorView)
	io.Pod			("m_step_id", m.m_step_id);
	io.Pod			("m_my_material_idx", m.m_my_material_idx);
	io.Skip			("m_step_sound");				// sounds
	io.Skip			("m_object, m_movement_control");	// wiring
	io.Pod			("m_last_material_idx", m.m_last_material_idx);	// read by the injurious-material health loss and the hit type
}

// --- CInventoryItem (inventory_item.h): only the condition, of the worn outfit (the slot items' own
// condition: SlotItem) --------------------------------------------------------------------------------
static_assert(sizeof(CInventoryItem) == 216, "CInventoryItem changed: update its tas state function");
void SStateAccess::ItemCondition(CStateIO& io, CInventoryItem& item)
{
	io.Skip			("CAttachableItem, CHitImmunity, pureRender bases");	// attachment configuration, immunities (configuration), rendering
	io.Skip			("m_flags");					// item flags: from the configuration (sprint allowed, belt, ...), or set by a drop or the network interpolation of an item held by another; a frozen run changes them only at a predicted drop (tas_editor_predict_drops), which no restore crosses (epoch, design 2026-12-05-tas-drop-prediction, D5)
	io.Skip			("m_pInventory, m_object, m_net_updateData");	// wiring; the network interpolation of items held by others
	io.Skip			("m_name, m_nameShort, m_nameComplex, m_Description, m_icon_name");	// texts of the user interface
	io.Skip			("m_eItemPlace, m_slot");		// where the item is: the inventory's lists and slots (Inventory)
	io.Skip			("m_cost, m_weight, m_fControlInertionFactor, m_holder_range_modifier, m_holder_fov_modifier");	// configuration
	io.Skip			("m_dwItemRemoveTime, m_dwItemIndependencyTime");	// game-time stamps of dropped items: no restore crosses a predicted drop (epoch, design 2026-12-05-tas-drop-prediction, D5), and a checkpoint after it holds the values of the uninterrupted run
	io.Pod			("outfit.m_fCondition", item.m_fCondition);
}

// The actor chunks in their order.
void StateVisitActor(CStateIO& io)
{
	CActor& actor		= *g_actor;
	io.BeginChunk		("actor", false);
	// File-scope values of the actor's update.
	io.Pod				("NET_Jump", NET_Jump);
	io.Pod				("g_bAutoClearCrouch", g_bAutoClearCrouch);
	SStateAccess::Actor	(io, actor);	// ends with its cosmetic chunk

	io.BeginChunk		("conditions", false);
	SStateAccess::ActorCondition(io, actor.conditions());
	io.Pod				("g_actor_belt_update_time", g_actor_belt_update_time);
	// The wound size factor of lockstep: a function of the physics step and of the number of the wound
	// within that step. A restore puts the step counters back, so the numbering must come back too.
	io.Ptr				("g_tas_wound_world", g_tas_wound_world);
	io.SchedStep		("g_tas_wound_steps", g_tas_wound_steps, u64(-1));	// copies of the world's scheduled steps and base; u64(-1): none yet
	io.SchedStep		("g_tas_wound_base", g_tas_wound_base, u64(-1));
	io.Pod				("g_tas_wound_index", g_tas_wound_index);
	// The outfit's condition: every hit lowers it and it scales the protection of the next hit.
	CCustomOutfit* outfit	= actor.GetOutfit();
	u32 has_outfit		= outfit ? 1 : 0;
	io.CountLive		("outfit", has_outfit, outfit ? 1 : 0);
	if (has_outfit && outfit)
		SStateAccess::ItemCondition(io, *outfit);

	io.BeginChunk		("wounds", false);
	SStateAccess::EntityAlive(io, actor);

	io.BeginChunk		("inventory", false);
	SStateAccess::Inventory(io, actor.inventory());
	// The items of the slots: the logical state of the HUD items (state, next state, pending, state time),
	// then each item's own state (SlotItem: its condition, and the fire, zoom and throw state of its classes).
	const u32 slots		= (u32)actor.inventory().m_slots.size();
	for (u32 i = 0; i < slots; ++i)
	{
		PIItem item		= actor.inventory().m_slots[i].m_pIItem;
		CHudItem* hud	= item ? smart_cast<CHudItem*>(item) : 0;
		u32 present		= hud ? 1 : 0;
		io.CountLive	("hud_item", present, hud ? 1 : 0);
		if (present && hud)
			SStateAccess::HudItem(io, *hud);
		u32 has_item	= item ? 1 : 0;
		io.CountLive	("slot_item", has_item, item ? 1 : 0);
		if (has_item && item)
			SStateAccess::SlotItem(io, *item);
	}

	io.BeginChunk		("material", false);
	SStateAccess::MaterialManager(io, actor.material());

	SStateAccess::ActorView(io, actor);
}

// After a restore (K5): the bones of the actor and of its items are recalculated on their next use
// (the models' animation is not part of the savestate: see the Task 11 report), and the fall
// effectors the run added are removed (the position history is a captured field).
void StateFixupActor()
{
	CActor& actor		= *g_actor;
	CKinematics* k		= smart_cast<CKinematics*>(actor.Visual());
	if (k)
		k->CalculateBones_Invalidate();
	const u32 slots		= (u32)actor.inventory().m_slots.size();
	for (u32 i = 0; i < slots; ++i)
	{
		PIItem item		= actor.inventory().m_slots[i].m_pIItem;
		CObject* object	= item ? item->object().dcast_CObject() : 0;
		CKinematics* ik	= object ? smart_cast<CKinematics*>(object->Visual()) : 0;
		if (ik)
			ik->CalculateBones_Invalidate();
	}
	// The drop torso blends of the world before the restore (design 2026-12-05-tas-drop-prediction, D5).
	SStateAccess::ActorTorsoDropStale(actor);
	// A predicted grenade's blast of the world before the restore (design 2026-12-08-tas-grenade-prediction, N14): its waves,
	// pending hits and the camera shake a frozen tick made (no checkpoint holds them; the world chunk put the blasted set back).
	TasEdBlastRestoreCleanup	();
	// The effectors are not touched here: the bobbing, shot, zoom inertion and fall effectors are captured
	// state, and the restore of the camera manager (CameraManager) already removed or created them to
	// match the capture. A fall effector removed here would drop a landing's dip that the capture held.
}

// The test of the collision damage's bone (scenario contact_bone): the actor's wounds in their order,
// each as its bone and its total size.
void StateLogWounds()
{
	if (!g_actor)
	{
		Msg				("[tas_editor] wounds: no actor");
		FlushLog		();
		return;
	}
	const xr_vector<CWound*>& wounds	= g_actor->conditions().wounds();
	string1024			line;
	sprintf_s			(line, sizeof(line), "[tas_editor] wounds count=%u", (u32)wounds.size());
	for (u32 i = 0; i < wounds.size() && i < 32; ++i)
	{
		const float size	= wounds[i]->TotalSize();
		u32 bits;
		CopyMemory		(&bits, &size, sizeof(bits));
		string64		item;
		sprintf_s		(item, sizeof(item), " %u:%08X", u32(wounds[i]->GetBoneNum()), bits);
		strcat_s		(line, sizeof(line), item);
	}
	Msg					("%s", line);
	FlushLog			();
}

}
