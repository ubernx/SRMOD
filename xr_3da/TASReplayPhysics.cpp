#include "stdafx.h"
#pragma hdrstop

#include "TASReplayPhysics.h"
#include "TASReplayer.h"
#include "TASLockstep.h"
#include "IGame_Level.h"

namespace
{
	struct STASPhysicsClock
	{
		u64		step;
		u32		time_ms;
		float	step_seconds;
		bool	valid;
	};

	static STASPhysicsClock g_tas_physics_clock = {0, 0, 0.01f, false};
}

ENGINE_API BOOL g_tas_uncrouch_reissue = FALSE;
ENGINE_API BOOL g_tas_uncrouch_reissue_log = FALSE;

void TASReplayPhysicsOnWorldStep(u32 step_start_ms, u32 step_end_ms)
{
	if (g_pGameLevel && g_pGameLevel->tas_physics_frozen())
		return;

	g_tas_physics_clock.valid = true;
	++g_tas_physics_clock.step;
	g_tas_physics_clock.time_ms = step_end_ms;

	const u32 delta_ms = (step_end_ms >= step_start_ms) ? (step_end_ms - step_start_ms) : 0;
	g_tas_physics_clock.step_seconds = delta_ms ? (float(delta_ms) * 0.001f) : g_tas_lockstep_step_sec;

	TASReplayerOnPhysicsStep();
}

void TASReplayPhysicsReset()
{
	g_tas_physics_clock.step = 0;
	g_tas_physics_clock.time_ms = 0;
	g_tas_physics_clock.step_seconds = g_tas_lockstep_step_sec;
	g_tas_physics_clock.valid = false;
}

bool TASReplayPhysicsHasStepClock()
{
	return g_tas_physics_clock.valid;
}

u64 TASReplayPhysicsCurrentStep()
{
	return g_tas_physics_clock.step;
}

u32 TASReplayPhysicsCurrentTimeMS()
{
	return g_tas_physics_clock.time_ms;
}

float TASReplayPhysicsStepSeconds()
{
	return g_tas_physics_clock.step_seconds;
}

void TASReplayPhysicsGetClock(u64& step, u32& time_ms, float& step_seconds, bool& valid)
{
	step = g_tas_physics_clock.step;
	time_ms = g_tas_physics_clock.time_ms;
	step_seconds = g_tas_physics_clock.step_seconds;
	valid = g_tas_physics_clock.valid;
}

void TASReplayPhysicsSetClock(u64 step, u32 time_ms, float step_seconds, bool valid)
{
	g_tas_physics_clock.step = step;
	g_tas_physics_clock.time_ms = time_ms;
	g_tas_physics_clock.step_seconds = step_seconds;
	g_tas_physics_clock.valid = valid;
}

