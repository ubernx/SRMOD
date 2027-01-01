// Cgaz.cpp - the in-world CGaz HUD of the model-based strafebot (spec D4).
//
// The HUD draws world-space lines from the actor's physics body position: cyan along the horizontal velocity,
// yellow along the control vector the physics currently holds, two red ones along the boundaries of the cone
// around the displacement from the jump depart position in which the jump kick no longer fires, and a green
// one along the greedy optimum the strafebot steers to. The green line comes from the same strafe_model::Optimum
// the bot uses, with the bot's frozen side while it steers and the bot's side rule otherwise, so the HUD and
// the bot cannot disagree. The HUD reads the physics state through the CEntityAlive accessors and changes
// nothing.

#include "stdafx.h"
#pragma hdrstop

#include "Cgaz.h"
#include "Strafebot.h"
// The model uses the CRT math names that xrCore marks deprecated (C4995); it has no xrCore dependency by design.
#pragma warning(disable:4995)
#include "StrafeModel.h"
#pragma warning(default:4995)
#include "HW.h"
#include "FVF.h"
#include "device.h"
#include "R_Backend.h"
#include "xr_ioconsole.h"
#include "IGame_Level.h"
#include "xr_object.h"
#include "xrGame/clsid_game.h"
#include "xrGame/entity_alive.h"

namespace
{
	static BOOL read_console_bool(LPCSTR command, BOOL fallback)
	{
		if (!Console) return fallback;
		LPCSTR value = Console->GetString(command);
		if (!value || !*value) return fallback;
		if (!xr_strcmp(value, "on") || !xr_strcmp(value, "1") || !xr_strcmp(value, "true")) return TRUE;
		if (!xr_strcmp(value, "off") || !xr_strcmp(value, "0") || !xr_strcmp(value, "false")) return FALSE;
		return !!atoi(value);
	}

	static float read_console_float(LPCSTR command, float fallback)
	{
		if (!Console) return fallback;
		float value = fallback, mn = 0.f, mx = 0.f;
		Console->GetFloat(command, value, mn, mx);
		return value;
	}

	static int read_console_int(LPCSTR command, int fallback)
	{
		if (!Console) return fallback;
		int value = fallback, mn = 0, mx = 0;
		Console->GetInteger(command, value, mn, mx);
		return value;
	}

	static CEntityAlive* get_actor()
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

	static void draw_world_line(const Fvector& p0, const Fvector& p1, u32 color, float half_width)
	{
		IDirect3DDevice9* dev = HW.pDevice;
		if (!dev) return;

		RCache.OnFrameEnd();
		RCache.set_xform(D3DTS_WORLD,      Fidentity);
		RCache.set_xform(D3DTS_VIEW,       Device.mView);
		RCache.set_xform(D3DTS_PROJECTION, Device.mProject);
		dev->SetFVF(FVF::F_L);

		DWORD oLit, oZW, oAB, oSB, oDB, oCull;
		dev->GetRenderState(D3DRS_LIGHTING,         &oLit);
		dev->GetRenderState(D3DRS_ZWRITEENABLE,     &oZW);
		dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &oAB);
		dev->GetRenderState(D3DRS_SRCBLEND,         &oSB);
		dev->GetRenderState(D3DRS_DESTBLEND,        &oDB);
		dev->GetRenderState(D3DRS_CULLMODE,         &oCull);

		dev->SetRenderState(D3DRS_LIGHTING,         FALSE);
		dev->SetRenderState(D3DRS_ZWRITEENABLE,     FALSE);
		dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
		dev->SetRenderState(D3DRS_SRCBLEND,         D3DBLEND_SRCALPHA);
		dev->SetRenderState(D3DRS_DESTBLEND,        D3DBLEND_INVSRCALPHA);
		dev->SetRenderState(D3DRS_CULLMODE,         D3DCULL_NONE);

		Fvector off; off.mul(Device.vCameraRight, half_width);

		FVF::L v[4];
		v[0].set(Fvector().sub(p0, off), color);
		v[1].set(Fvector().add(p0, off), color);
		v[2].set(Fvector().sub(p1, off), color);
		v[3].set(Fvector().add(p1, off), color);
		dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(FVF::L));

		dev->SetRenderState(D3DRS_LIGHTING,         oLit);
		dev->SetRenderState(D3DRS_ZWRITEENABLE,     oZW);
		dev->SetRenderState(D3DRS_ALPHABLENDENABLE, oAB);
		dev->SetRenderState(D3DRS_SRCBLEND,         oSB);
		dev->SetRenderState(D3DRS_DESTBLEND,        oDB);
		dev->SetRenderState(D3DRS_CULLMODE,         oCull);
	}

	// Draws a line of the given length from the origin along the unit horizontal direction (x, z).
	static void draw_direction(const Fvector& origin, float x, float z, float length, u32 color, float half_width)
	{
		Fvector end;
		end.set(origin.x + length * x, origin.y, origin.z + length * z);
		draw_world_line(origin, end, color, half_width);
	}

	static strafe_model::Vec3 to_vec(const Fvector& v)
	{
		return strafe_model::MakeVec3(v.x, v.y, v.z);
	}

	// The side the green line is computed for: the bot's frozen side while it steers, else the side
	// tas_strafebot_side forces, else the controller's own automatic rule (D3 step 6).
	static int cgaz_side(const strafe_model::Snapshot& s)
	{
		const int steering = StrafebotCurrentSide();
		if (steering != 0) return steering;
		const int forced = read_console_int("tas_strafebot_side", 0);
		if (forced == 1) return -1;
		if (forced == 2) return 1;
		return strafe_model::Controller::AutoSideOf(s);
	}

	static void render_cgaz()
	{
		CEntityAlive* actor = get_actor();
		if (!actor) return;

		// Without a physics character there is no body position to draw from.
		Fvector depart;
		if (!actor->get_physics_jump_depart(depart)) return;
		Fvector body;
		actor->get_physics_body_position(body);
		Fvector vel;
		actor->PHGetLinearVell(vel);
		Fvector latched;
		actor->get_physics_control_accel(latched);
		const bool jumping = actor->get_physics_jumping();

		const float len       = read_console_float("tas_cgaz_length",    7.0f);
		const float threshold = read_console_float("tas_cgaz_threshold", 3.0f);
		const float width_raw = read_console_float("tas_cgaz_width",     0.05f);

		const float safe_len   = (len       > 0.1f  ) ? len            : 7.0f;
		const float half_width = (width_raw > 0.001f) ? width_raw*0.5f : 0.005f;

		// The lines start 5 cm above the raw body position (the feet, as GetPosition returns it).
		Fvector origin;
		origin.set(body.x, body.y + 0.05f, body.z);

		const u32 C_VEL     = D3DCOLOR_ARGB(220,   0, 255, 255);   // cyan
		const u32 C_LATCHED = D3DCOLOR_ARGB(220, 255, 255,   0);   // yellow
		const u32 C_CONE    = D3DCOLOR_ARGB(220, 255,   0,   0);   // red
		const u32 C_OPT     = D3DCOLOR_ARGB(220,   0, 255,   0);   // green

		// Cyan: the horizontal velocity direction, while moving.
		const float speed = _sqrt(vel.x * vel.x + vel.z * vel.z);
		if (speed > EPS_S)
			draw_direction(origin, vel.x / speed, vel.z / speed, safe_len, C_VEL, half_width);

		// Yellow: the latched control direction, while the physics holds a control vector.
		const float latched_mag = _sqrt(latched.x * latched.x + latched.z * latched.z);
		if (latched_mag > EPS_S)
			draw_direction(origin, latched.x / latched_mag, latched.z / latched_mag, safe_len, C_LATCHED, half_width);

		if (!jumping) return;

		// The model's constants with the bot's kick margin, so that the green line is the direction the bot aims
		// for; the red cone uses the engine's own kick distance without the margin.
		strafe_model::Params P = strafe_model::DefaultParams();
		P.kick_margin = read_console_float("tas_strafebot_kick_margin", 0.003f);

		// Red: the two boundaries of the cone in which the kick no longer fires, d^ +- acos(kick_dist / |d|),
		// once the horizontal displacement d from the jump depart position reaches the kick distance.
		const float dx = body.x - depart.x;
		const float dz = body.z - depart.z;
		const float dist = _sqrt(dx * dx + dz * dz);
		if (dist >= P.kick_dist)
		{
			float c = P.kick_dist / dist;
			if (c > 1.f) c = 1.f;
			const float phi = acosf(c);
			const float base = atan2f(dx, dz);
			draw_direction(origin, _sin(base - phi), _cos(base - phi), safe_len, C_CONE, half_width);
			draw_direction(origin, _sin(base + phi), _cos(base + phi), safe_len, C_CONE, half_width);
		}

		// Green: the greedy optimum the bot steers to, above the speed threshold.
		if (speed < threshold) return;
		strafe_model::Snapshot s;
		ZeroMemory(&s, sizeof(s));
		s.vel = to_vec(vel);
		s.body_pos = to_vec(body);
		s.jump_depart = to_vec(depart);
		s.cam_yaw = actor->get_camera_yaw();
		s.mstate_wishful = actor->get_mstate_wishful();
		strafe_model::State st;
		st.p = s.body_pos;
		st.v = s.vel;
		st.p0 = s.jump_depart;
		st.drag = strafe_model::MakeVec3(0.f, 0.f, 0.f);
		strafe_model::Vec3 dir;
		if (strafe_model::Optimum(st, cgaz_side(s), P, dir))
			draw_direction(origin, dir.x, dir.z, safe_len, C_OPT, half_width);
	}
}

BOOL CgazEnabled()  { return read_console_bool("tas_cgaz", FALSE); }
void CgazRender()   { if (CgazEnabled()) render_cgaz(); }
