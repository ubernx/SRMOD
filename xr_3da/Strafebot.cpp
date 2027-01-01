// Strafebot.cpp - the engine adapter of the model-based strafebot (spec D3, D5, D6).
//
// CActor::shedule_Update calls StrafebotUpdate once per actor update, before g_cl_CheckControls, so the camera
// yaw written here is the one g_cl_Orientate turns into r_model_yaw on this tick and the control vector of the
// next tick is built from. The adapter has no physics knowledge of its own: it reads the actor through the
// read-only CEntityAlive accessors and the physics-world constants through IGame_Level, fills a
// strafe_model::Snapshot, runs strafe_model::Controller::Tick, writes the yaw the controller asks for and
// prints what the controller reports. Engine code must not call xrGame symbols, so every console command is
// read by name through the console, as before.

#include "stdafx.h"
#pragma hdrstop

#include "Strafebot.h"
// The model uses the CRT math names that xrCore marks deprecated (C4995); it has no xrCore dependency by design.
#pragma warning(disable:4995)
#include "StrafeModel.h"
#pragma warning(default:4995)
#include "StrafeSmoothCam.h"
#include "TASLockstep.h"
#include "TASReplayerEditor.h"
#include "device.h"
#include "xr_ioconsole.h"
#include "IGame_Level.h"
#include "xr_object.h"
#include "srm_demo/SRMDemoFacts.h"
#include "xrGame\clsid_game.h"
#include "xrGame\entity_alive.h"

namespace
{
	// Without lockstep the step count of a tick is the number of physics steps between two calls. A gap above
	// this many steps (10 s of physics) says nothing about the coming frame and is clamped, which also keeps
	// the conversion from u64 to int safe.
	static const int kLegacyStepsMax = 1000;

	static BOOL sb_read_bool(LPCSTR cmd, BOOL fallback)
	{
		if (!Console) return fallback;
		LPCSTR value = Console->GetString(cmd);
		if (!value || !*value) return fallback;
		if (!xr_strcmp(value, "on") || !xr_strcmp(value, "1") || !xr_strcmp(value, "true")) return TRUE;
		if (!xr_strcmp(value, "off") || !xr_strcmp(value, "0") || !xr_strcmp(value, "false")) return FALSE;
		return !!atoi(value);
	}

	static float sb_read_float(LPCSTR cmd, float fallback)
	{
		if (!Console) return fallback;
		float v = fallback, mn = 0.f, mx = 0.f;
		Console->GetFloat(cmd, v, mn, mx);
		return v;
	}

	static int sb_read_int(LPCSTR cmd, int fallback)
	{
		if (!Console) return fallback;
		int v = fallback, mn = 0, mx = 0;
		Console->GetInteger(cmd, v, mn, mx);
		return v;
	}

	// The actor as the engine sees it: the current entity (or the view entity) when it is the actor class.
	static CEntityAlive* sb_get_actor()
	{
		if (!g_pGameLevel || !g_pGameLevel->bReady) return nullptr;
		CObject* e = g_pGameLevel->CurrentEntity();
		if (e && e->CLS_ID == CLSID_OBJECT_ACTOR)
			return static_cast<CEntityAlive*>(static_cast<CGameObject*>(e));
		e = g_pGameLevel->CurrentViewEntity();
		if (e && e->CLS_ID == CLSID_OBJECT_ACTOR)
			return static_cast<CEntityAlive*>(static_cast<CGameObject*>(e));
		return nullptr;
	}

	static strafe_model::Vec3 sb_vec(const Fvector& v)
	{
		return strafe_model::MakeVec3(v.x, v.y, v.z);
	}

	// The one controller, and the memory behind the legacy step count: the physics step, the actor and the
	// level the previous call saw.
	static strafe_model::Controller s_controller;
	static bool s_step_valid = false;
	static u64 s_last_step = 0;
	static CEntityAlive* s_last_actor = nullptr;
	static IGame_Level* s_last_level = nullptr;

	static void sb_forget_step()
	{
		s_step_valid = false;
		s_last_step = 0;
		s_last_actor = nullptr;
		s_last_level = nullptr;
	}

	// The smooth camera of tas_strafebot_smoothcam (StrafeSmoothCam.h): the tracker, whether the last actor camera
	// update put the actor's first-person view into the device (StrafebotSmoothCamView), and the HUD rotation of
	// the swapped render in progress (StrafebotSmoothCamPublishXform, StrafebotSmoothCamRenderXform).
	static strafe_smoothcam::State s_smooth = { false, 0.f, 0.f, 0.f, 0.f, 0.f, false, 0.f, false, false };
	// The same tracker run as if tas_strafebot_smoothcam were on, whatever it says: the smooth view that an srm demo records
	// beside the view drawn (SRMDemoNoteViewTurn), so that the demo can show it with the variable on or off. Display only,
	// like s_smooth; only the demo's records read it (StrafebotSmoothCamDemoOffset).
	static strafe_smoothcam::State s_smooth_demo = { false, 0.f, 0.f, 0.f, 0.f, 0.f, false, 0.f, false, false };
	static bool s_smooth_view = false;
	// tas_strafebot_smoothcam and tas_strafebot_debug as the last actor camera update read them. The render reads
	// these copies, never the console: Console->GetString answers in one static buffer, and outside lockstep the
	// render overlaps the secondary thread.
	static bool s_smooth_enabled = false;
	static bool s_smooth_debug = false;
	static bool s_smooth_xform_valid = false;
	static Fmatrix s_smooth_xform;

	static bool sb_smoothcam_enabled()
	{
		return !!sb_read_bool("tas_strafebot_smoothcam", FALSE);
	}

	// tas_strafebot_smoothcam_fadetime in seconds: how much ground time the hold counts after the bot's last write
	// before the view switches to the real camera (StrafeSmoothCam.h); 0 switches on the first update without a write.
	static float sb_smoothcam_hold()
	{
		const int ms = sb_read_int("tas_strafebot_smoothcam_fadetime", 0);
		return ms > 0 ? (float)ms / 1000.f : 0.f;
	}

	// One tracker tick; dt is the game time of this update (0 while paused, so neither the view's follow nor the hold
	// moves). vel: the actor's linear velocity on this update, whose horizontal heading the view follows. airborne,
	// jumping: the actor's physics state on this update (the hold counts ground time only, see StrafeSmoothCam.h).
	static void sb_smoothcam_tick(bool wrote, float yaw_before, const Fvector& vel, bool airborne, bool jumping)
	{
		const float hold = sb_smoothcam_hold();
		strafe_smoothcam::OnBotTick(s_smooth, sb_smoothcam_enabled(), wrote, yaw_before, vel.x, vel.z,
			hold, Device.fTimeDelta, airborne, jumping);
		strafe_smoothcam::OnBotTick(s_smooth_demo, true, wrote, yaw_before, vel.x, vel.z, hold, Device.fTimeDelta, airborne,
			jumping);
	}

	// One tracker tick on the paths of do_strafebot_update that write no yaw (the bot off, no actor): the view of a
	// steered jump that ended there goes on following the flight heading until the hold has counted the fade time of
	// ground time, then switches to the real camera. The actor's velocity, airborne and jumping state are read through
	// the same accessors as the snapshot; without an actor the velocity is 0 (the target is kept) and the update
	// counts as on the ground and not jumping.
	static void sb_smoothcam_idle()
	{
		CEntityAlive* actor = sb_get_actor();
		Fvector vel;
		vel.set(0.f, 0.f, 0.f);
		if (actor) actor->PHGetLinearVell(vel);
		const bool airborne = actor && !!actor->get_physics_airborne();
		const bool jumping = actor && !!actor->get_physics_jumping();
		sb_smoothcam_tick(false, 0.f, vel, airborne, jumping);
	}

	// The summary of the last jump that ended during an editor session, for StrafebotTakeJumpSummary.
	static bool s_summary_valid = false;
	static SStrafebotJumpSummary s_summary;

	// The summary line of D6, printed once per steered jump when tas_strafebot_log is on. During an editor
	// session the summary is stored for StrafebotTakeJumpSummary instead, and nothing is logged or flushed.
	static void sb_print_summary(const strafe_model::JumpStats& st)
	{
		if (TASEdSessionActive())
		{
			ZeroMemory(&s_summary, sizeof(s_summary));
			s_summary.tick_end = g_tas_tick;
			s_summary.tick_start = g_tas_tick >= st.ticks ? g_tas_tick - st.ticks : 0;
			s_summary.side = st.side;
			s_summary.kicks = st.kicks;
			s_summary.mismatches = st.mismatch_a + st.mismatch_b;
			s_summary.max_velocity_error = st.verr;
			s_summary.speed_start = st.takeoff;
			s_summary.speed_end = st.end;
			s_summary_valid = true;
			return;
		}
		if (!sb_read_bool("tas_strafebot_log", TRUE)) return;
		Msg("[strafebot] jump: ground %.3f takeoff %.3f peak %.3f end %.3f ticks %u kicks %u relatch %u mismatch %u/%u verr %.2e brake %u side %s",
			st.ground, st.takeoff, st.peak, st.end, st.ticks, st.kicks, st.relatch, st.mismatch_a, st.mismatch_b, st.verr, st.brake,
			st.side < 0 ? "left" : (st.side > 0 ? "right" : "none"));
		// The log is only written to disk when the engine flushes it; a script that ends with quit would lose the
		// summary otherwise, so flush it now.
		FlushLog();
	}

	// Ends a jump from outside the controller (the bot switched off, the actor gone, another actor or level):
	// the summary of an active jump is printed with the stats so far and the controller forgets everything.
	static void sb_finish_jump()
	{
		const strafe_model::Output o = s_controller.Finish();
		if (o.summary) sb_print_summary(o.stats);
	}

	// The model parameters: the runtime values of the physics world and of the actor's character on top of the
	// model's constants (DefaultParams). The step and the mass must stay positive because Step divides by them;
	// the air control factor, the gravity and the air resistance are taken as they are.
	static strafe_model::Params sb_read_params(const CEntityAlive* actor, float kick_margin)
	{
		strafe_model::Params P = strafe_model::DefaultParams();
		float dt = g_pGameLevel->tas_physics_fixed_step();
		if (!(dt > 0.f)) dt = g_tas_lockstep_step_sec;
		if (dt > 0.f) P.dt = dt;
		const float mass = actor->get_physics_mass();
		if (mass > 0.f) P.mass = mass;
		P.air_control = actor->get_physics_air_control();
		P.gravity = g_pGameLevel->tas_physics_gravity();
		P.k_l = g_pGameLevel->tas_physics_air_resistance();
		P.kick_margin = kick_margin;
		return P;
	}

	static void do_strafebot_update(u64 current_step)
	{
		if (!sb_read_bool("tas_strafebot", FALSE))
		{
			// Switched off: a jump steered until now gets its summary, and nothing is remembered.
			sb_finish_jump();
			sb_forget_step();
			sb_smoothcam_idle();
			return;
		}

		CEntityAlive* actor = sb_get_actor();
		if (!actor)
		{
			// The actor is gone (level change): the summary of an active jump is printed and the controller reset.
			sb_finish_jump();
			sb_forget_step();
			sb_smoothcam_idle();
			return;
		}

		// Another actor or level than the previous call: the jump the controller remembers belongs to the old
		// one, and the previous step count says nothing about this level.
		if (s_step_valid && (actor != s_last_actor || g_pGameLevel != s_last_level))
		{
			sb_finish_jump();
			sb_forget_step();
		}

		// The physics steps that run after this update: exactly g_tas_lockstep in lockstep. Without lockstep the
		// count is unknown ahead, so the steps elapsed since the previous call stand in for it, at least 1, and
		// exactly 1 on the first call after a level load or after the bot was switched on.
		const bool lockstep = !!TASLockstepActive();
		int n_steps = 1;
		if (lockstep)
		{
			n_steps = g_tas_lockstep;
		}
		else if (s_step_valid && current_step > s_last_step)
		{
			const u64 elapsed = current_step - s_last_step;
			n_steps = elapsed > (u64)kLegacyStepsMax ? kLegacyStepsMax : (int)elapsed;
		}
		s_step_valid = true;
		s_last_step = current_step;
		s_last_actor = actor;
		s_last_level = g_pGameLevel;

		strafe_model::Settings cfg;
		cfg.side_override = sb_read_int("tas_strafebot_side", 0);
		cfg.kick_margin = sb_read_float("tas_strafebot_kick_margin", 0.003f);
		cfg.band_margin = sb_read_float("tas_strafebot_band_margin", 0.002f);
		cfg.debug = !!sb_read_bool("tas_strafebot_debug", FALSE);
		cfg.no_front_back = !!sb_read_bool("tas_strafebot_nofrontback", FALSE);

		strafe_model::Snapshot s;
		ZeroMemory(&s, sizeof(s));
		s.airborne = actor->get_physics_airborne();
		s.jumping = actor->get_physics_jumping();
		s.lockstep = lockstep;
		s.mstate = actor->get_mstate();
		s.mstate_wishful = actor->get_mstate_wishful();
		s.hit_slowmo = actor->get_hit_slowmo();
		s.model_yaw = actor->get_model_yaw();
		s.model_yaw_dest = actor->get_model_yaw_dest();
		s.cam_yaw = actor->get_camera_yaw();
		Fvector vel;
		actor->PHGetLinearVell(vel);
		s.vel = sb_vec(vel);
		Fvector body;
		actor->get_physics_body_position(body);
		s.body_pos = sb_vec(body);
		Fvector depart;
		if (!actor->get_physics_jump_depart(depart)) depart.set(0.f, 0.f, 0.f);
		s.jump_depart = sb_vec(depart);
		Fvector latched;
		actor->get_physics_control_accel(latched);
		s.latched = sb_vec(latched);
		s.n_steps = n_steps;
		s.params = sb_read_params(actor, cfg.kick_margin);

		const strafe_model::Output o = s_controller.Tick(s, cfg);

		// The keep decision is the exact negation of r_model_yaw and every other yaw lies in (-2pi, 0], so the
		// engine recomputes exactly the r_model_yaw the controller assumed.
		if (o.write_yaw) actor->set_camera_yaw(o.yaw);
		if (o.write_yaw) SRMDemoNoteFeature(SRMD_FEATURE_STRAFEBOT, 0);	// a demo says that the strafebot steered (srm demos, R7)
		// The smooth camera looks where the actor flies: its first write engages the view at the yaw the bot found
		// (s.cam_yaw), then the view follows the heading of the snapshot's velocity; idle ticks after a finished jump
		// keep it until the hold has counted the fade time of ground time, then switch to the real camera.
		sb_smoothcam_tick(o.write_yaw, s.cam_yaw, vel, !!s.airborne, !!s.jumping);
		if (o.idle_reason) Msg("[strafebot] idle: %s", o.idle_reason);
		if (o.model_yaw_mismatch) Msg("[strafebot] model yaw mismatch");
		if (o.approx_warning)
		{
			if (!lockstep)
				Msg("[strafebot] lockstep off, steering is approximate");
			else
				Msg("[strafebot] tas_lockstep %d: %d uncontrolled steps lose the kick", g_tas_lockstep, 3 * (g_tas_lockstep - 1));
		}
		if (o.summary) sb_print_summary(o.stats);
		// One line per active tick: the physics step at the call, the displacement from the jump depart
		// position, the half-angle of the forbidden cone, the candidate chosen, its predicted speed, whether
		// every step of this tick kicks, and the two self-check flags.
		if (cfg.debug && o.write_yaw)
			Msg("[strafebot] tick %I64u d %.3f cone %.2f cand %d score %.4f kick %d mm %d%d",
				current_step, o.debug.dist, o.debug.cone_deg, o.debug.candidate, o.debug.score,
				o.debug.kick_predicted ? 1 : 0, o.debug.mismatch_a ? 1 : 0, o.debug.mismatch_b ? 1 : 0);
	}
}

void StrafebotUpdate(u64 current_step) { do_strafebot_update(current_step); }

int StrafebotCurrentSide() { return s_controller.CurrentSide(); }

void StrafebotRearm()
{
	// No pending flag: with the bot off there is nothing to re-arm, and the controller's state is all that the
	// state block saves.
	if (!sb_read_bool("tas_strafebot", FALSE)) return;
	s_controller.Rearm();
	if (!TASEdSessionActive()) Msg("[strafebot] rearmed");
}

void StrafebotLevelUnload()
{
	sb_finish_jump();
	sb_forget_step();
	// A jump cut off by the unload belongs to no run after the load: its summary is not kept for one.
	s_summary_valid = false;
	// Neither does its smooth-camera offset; the next actor publishes its view again on its first camera update.
	strafe_smoothcam::Reset(s_smooth);
	strafe_smoothcam::Reset(s_smooth_demo);
	s_smooth_view = false;
	s_smooth_enabled = false;
	s_smooth_debug = false;
	s_smooth_xform_valid = false;
}

BOOL StrafebotTakeJumpSummary(SStrafebotJumpSummary& out)
{
	if (!s_summary_valid) return FALSE;
	out = s_summary;
	s_summary_valid = false;
	return TRUE;
}

// The state: the controller, whether a previous step count exists, and that count. The actor and the level of
// the previous call are not stored; a load takes the current ones.
u32 StrafebotStateSave(void* buffer, u32 capacity)
{
	const u32 size = (u32)sizeof(s_controller) + 1 + (u32)sizeof(s_last_step);
	if (buffer && capacity >= size)
	{
		u8* p = (u8*)buffer;
		CopyMemory(p, &s_controller, sizeof(s_controller));
		p += sizeof(s_controller);
		*p++ = s_step_valid ? 1 : 0;
		CopyMemory(p, &s_last_step, sizeof(s_last_step));
	}
	return size;
}

BOOL StrafebotStateLoad(const void* buffer, u32 size)
{
	if (!buffer || size != (u32)sizeof(s_controller) + 1 + (u32)sizeof(s_last_step)) return FALSE;
	const u8* p = (const u8*)buffer;
	CopyMemory(&s_controller, p, sizeof(s_controller));
	p += sizeof(s_controller);
	s_step_valid = *p++ != 0;
	CopyMemory(&s_last_step, p, sizeof(s_last_step));
	s_last_actor = s_step_valid ? sb_get_actor() : nullptr;
	s_last_level = s_step_valid ? g_pGameLevel : nullptr;
	return TRUE;
}

void StrafebotSmoothCamCameraUpdate(float inert)
{
	s_smooth_enabled = sb_smoothcam_enabled();
	s_smooth_debug = s_smooth_enabled && !!sb_read_bool("tas_strafebot_debug", FALSE);
	// The render offset is taken from the actor's camera yaw of this update, so that the view points at the smooth
	// heading whatever turned the gameplay camera since the strafebot update (mouse, recoil).
	CEntityAlive* actor = sb_get_actor();
	const float camera_yaw = actor ? actor->get_camera_yaw() : 0.f;
	strafe_smoothcam::OnCameraUpdate(s_smooth, s_smooth_enabled, inert, actor != nullptr, camera_yaw);
	strafe_smoothcam::OnCameraUpdate(s_smooth_demo, true, inert, actor != nullptr, camera_yaw);
}

void StrafebotSmoothCamView(BOOL first_person)
{
	s_smooth_view = !!first_person;
}

void StrafebotSmoothCamReset()
{
	strafe_smoothcam::Reset(s_smooth);
	strafe_smoothcam::Reset(s_smooth_demo);
}

BOOL StrafebotSmoothCamRenderXform(Fmatrix& out)
{
	if (!s_smooth_xform_valid) return FALSE;
	out = s_smooth_xform;
	return TRUE;
}

float StrafebotSmoothCamHudOffset()
{
	return StrafebotSmoothCamOffsetNow();
}

// The tracker alone, apart from the controller block: it is render-only, so the editor savestate keeps it in its
// cosmetic view chunk, which is restored but neither compared nor hashed. The view flag is not stored.
u32 StrafebotSmoothCamStateSave(void* buffer, u32 capacity)
{
	const u32 size = (u32)sizeof(s_smooth);
	if (buffer && capacity >= size) CopyMemory(buffer, &s_smooth, sizeof(s_smooth));
	return size;
}

BOOL StrafebotSmoothCamStateLoad(const void* buffer, u32 size)
{
	if (!buffer || size != (u32)sizeof(s_smooth)) return FALSE;
	CopyMemory(&s_smooth, buffer, sizeof(s_smooth));
	// The demo's tracker is not saved (no demo records inside an editor session): it takes the restored one, which is
	// the same while the variable was on, and reset with it off, so that it engages again at the next write.
	s_smooth_demo = s_smooth;
	return TRUE;
}

float StrafebotSmoothCamOffsetNow()
{
	// The variable as the last camera update read it (with it off, that update also reset the tracker).
	if (!s_smooth_enabled || !s_smooth_view || Device.dwPrecacheFrame) return 0.f;
	return strafe_smoothcam::RenderOffset(s_smooth);
}

float StrafebotSmoothCamDemoOffset()
{
	if (!s_smooth_view || Device.dwPrecacheFrame) return 0.f;
	return strafe_smoothcam::RenderOffset(s_smooth_demo);
}

void StrafebotSmoothCamPublishXform(const Fmatrix* xform)
{
	s_smooth_xform_valid = xform != nullptr;
	if (xform) s_smooth_xform = *xform;
}

BOOL StrafebotSmoothCamDebugLog()
{
	return s_smooth_debug ? TRUE : FALSE;
}
