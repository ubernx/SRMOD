#include "stdafx.h"
#pragma hdrstop

#include "Speedometer.h"
#include "LoadScreenPump.h"
#include "GameFont.h"
#include "device.h"
#include "xr_ioconsole.h"
#include "IGame_Level.h"
#include "xr_object.h"
#include "xrGame\clsid_game.h"
#ifndef THROW
#define THROW(expr) VERIFY(expr)
#endif
#include "xrGame\entity_alive.h"
#include "x_ray.h"
#include "TASLockstep.h"
#include "SpeedrunTimerMath.h"
#include "srm_demo/overlay/SrmSpeedModel.h"
#include "srm_demo/overlay/SrmOverlayLayout.h"
#include "srm_demo/dev/SRMOverlay.h"


namespace
{
	IC BOOL read_console_bool(LPCSTR command, BOOL fallback)
	{
		if (!Console)
			return fallback;

		LPCSTR value = Console->GetString(command);
		if (!value || !*value)
			return fallback;

		if (!xr_strcmp(value, "on") || !xr_strcmp(value, "1") || !xr_strcmp(value, "true"))
			return TRUE;
		if (!xr_strcmp(value, "off") || !xr_strcmp(value, "0") || !xr_strcmp(value, "false"))
			return FALSE;

		char* end_ptr = 0;
		return !!strtol(value, &end_ptr, 10);
	}

	IC float radians_to_degrees(float radians)
	{
		return radians * 180.0f / PI;
	}

	static bool get_actor_physics_position(CEntityAlive* actor, Fvector& out_position)
	{
		if (!actor)
			return false;


		out_position = actor->Position();
		return true;
	}

	static CGameFont* get_overlay_font(CGameFont& fallback_font)
	{
		static CGameFont* s_segoe_font = nullptr;
		if (!s_segoe_font && pSettings && pSettings->section_exist("ui_font_segoe_bold"))
			s_segoe_font = xr_new<CGameFont>("ui_font_segoe_bold", CGameFont::fsDeviceIndependent);

		CGameFont* pFont = &fallback_font;
		if (s_segoe_font)
			pFont = s_segoe_font;
		else if (pApp && pApp->pFontSystem)
			pFont = pApp->pFontSystem;
		return pFont;
	}

	class CSpeedometer
	{
	public:
		CSpeedometer()
		{
			Reset();
		}

		void Reset()
		{
			m_model.Reset();
			m_last_actor = 0;
			m_last_update_frame = u32(-1);
			m_air_start_tick = 0;
		}

		void Render(CGameFont& font)
		{
			Update();

			srmd::SSpeedLook look;
			SRMOverlaySpeedLook(look);

			double value[srmd::SL_COUNT];
			const char* text[srmd::SL_COUNT];
			for (int i = 0; i < srmd::SL_COUNT; ++i) {
				value[i] = m_model.Value(srmd::ESpeedLine(i));
				text[i] = 0;
			}

			// Use the font provided by the caller so the speedometer matches surrounding UI (loading, menu, in-game).
			// Its pen stays at the place of the speedometer, as it did before the drawing moved out.
			font.OutSet(float(look.x), float(look.y));
			COverlayGameFont overlay_font(font);
			srmd::DrawSpeedometer(overlay_font, value, text, look);
		}

	private:
		void Update()
		{
			// The load-screen pump redraws from the last values; sampling here would tie the stats to wall time.
			if (g_load_pump_drawing)
				return;

			CEntityAlive* actor = get_actor();
			if (!actor) {
				Reset();
				return;
			}

			const float time_delta = Device.fTimeDelta;
			if (time_delta <= EPS_S)
				return;

			if (m_last_actor && m_last_actor != actor)
				Reset();
			m_last_actor = actor;

			Fvector velocity;
			actor->PHGetLinearVell(velocity);

			const double horizontal_speed = _sqrt(velocity.x * velocity.x + velocity.z * velocity.z);

			// One update per frame. While the loading picture is still drawn after a load, the overlay is
			// drawn three times per frame (Stats.cpp once, load_draw_internal twice).
			if (m_last_update_frame == Device.dwFrame)
				return;
			m_last_update_frame = Device.dwFrame;

			// Direct physics airborne check with zero delay.
			// get_physics_airborne() returns Environment()==peInAir instantly, bypassing
			// the 0.2-second mcFall grace period that was skewing takeoff timing and
			// therefore the jump gap / javg measurements.
			const bool airborne = !!actor->get_physics_airborne();
			const Fvector position = actor->Position();
			const float at[3] = { position.x, position.y, position.z };

			const bool was_in_air = m_model.in_air;
			const bool landed = m_model.Step(horizontal_speed, velocity.y, time_delta, at, airborne);
			if (!was_in_air && m_model.in_air)
				m_air_start_tick = g_tas_tick;
			if (landed)
				LogJump();
		}

		// With srm_speedometer_log on (off by default, not saved), one line per landing with the
		// values jmax and gap exactly as the speedometer draws them, the lockstep tick of the take-off
		// frame and of the landing frame, and the count of landings since the last reset.
		void LogJump()
		{
			if (!read_console_bool("srm_speedometer_log", FALSE))
				return;
			SSrmPrecise precise;	// as inside the update
			char jmax[128];
			char gap[128];
			srmd::FormatSpeedLine(jmax, false, srmd::SL_JUMP_MAX, m_model.last_jump_speed_max);
			srmd::FormatSpeedLine(gap, false, srmd::SL_JUMP_GAP, m_model.last_jump_gap);
			Msg("[tas_test] speedometer jump %u takeoff_tick %I64u landing_tick %I64u jmax %s gap %s",
				m_model.jump_count, m_air_start_tick, g_tas_tick, jmax, gap);
			FlushLog();
		}

		static CEntityAlive* get_actor()
		{
			if (!g_pGameLevel || !g_pGameLevel->bReady)
				return 0;

			CObject* entity = g_pGameLevel->CurrentEntity();
			if (entity && entity->CLS_ID == CLSID_OBJECT_ACTOR)
				return static_cast<CEntityAlive*>(static_cast<CGameObject*>(entity));

			entity = g_pGameLevel->CurrentViewEntity();
			if (entity && entity->CLS_ID == CLSID_OBJECT_ACTOR)
				return static_cast<CEntityAlive*>(static_cast<CGameObject*>(entity));

			return 0;
		}

	public:
		// The totals for SpeedometerGetTotals (the timer's dump).
		void GetTotals(double& total_time, double& distance, u32& calls) const
		{
			total_time = m_model.total_time;
			distance = m_model.horizontal_distance;
			calls = m_model.update_calls;
		}

	private:
		srmd::SSpeedModel	m_model;
		CEntityAlive* 	m_last_actor;
		u32	m_last_update_frame; // Device.dwFrame of the last update that added time, u32(-1) after a reset
		u64	m_air_start_tick; // g_tas_tick of the take-off frame (for the jump log)
	};

	CSpeedometer& speedometer()
	{
		static CSpeedometer instance;
		return instance;
	}

	class CShowPositionOverlay
	{
	public:
		void Render(CGameFont& font)
		{
			CEntityAlive* actor = get_actor();

			srmd::SPositionLook look;
			SRMOverlayPositionLook(look);

			srmd::SPositionValues values;
			ZeroMemory(&values, sizeof(values));
			Fvector actor_position;
			if (get_actor_physics_position(actor, actor_position)) {
				values.actor = true;
				values.position[0] = actor_position.x;
				values.position[1] = actor_position.y;
				values.position[2] = actor_position.z;
				values.yaw = radians_to_degrees(angle_normalize_signed(actor->get_camera_yaw()));
				values.pitch = radians_to_degrees(angle_normalize_signed(actor->get_camera_pitch()));
			}
			values.level = (g_pGameLevel && g_pGameLevel->bReady) ? g_pGameLevel->name().c_str() : 0;

			const char* const text[4] = { 0, 0, 0, 0 };
			font.OutSet(float(look.x), float(look.y));
			COverlayGameFont overlay_font(font);
			srmd::DrawPosition(overlay_font, values, text, look);
		}

	private:
		static CEntityAlive* get_actor()
		{
			if (!g_pGameLevel || !g_pGameLevel->bReady)
				return 0;

			CObject* entity = g_pGameLevel->CurrentEntity();
			if (entity && entity->CLS_ID == CLSID_OBJECT_ACTOR)
				return static_cast<CEntityAlive*>(static_cast<CGameObject*>(entity));

			entity = g_pGameLevel->CurrentViewEntity();
			if (entity && entity->CLS_ID == CLSID_OBJECT_ACTOR)
				return static_cast<CEntityAlive*>(static_cast<CGameObject*>(entity));

			return 0;
		}
	};

	CShowPositionOverlay& show_position_overlay()
	{
		static CShowPositionOverlay instance;
		return instance;
	}
}

BOOL SpeedometerEnabled()
{
	return read_console_bool("srm_speedometer", FALSE);
}

void SpeedometerRender(CGameFont& font)
{
	if (!SpeedometerEnabled())
		return;

	CGameFont* pFont = get_overlay_font(font);
	speedometer().Render(*pFont);
}

void SpeedometerReset()
{
	speedometer().Reset();
}

void SpeedometerGetTotals(double& total_time, double& distance, u32& calls)
{
	speedometer().GetTotals(total_time, distance, calls);
}

BOOL ShowPositionEnabled()
{
	return read_console_bool("srm_show_position", FALSE);
}

void ShowPositionRender(CGameFont& font)
{
	if (!ShowPositionEnabled())
		return;

	CGameFont* pFont = get_overlay_font(font);
	show_position_overlay().Render(*pFont);
}

