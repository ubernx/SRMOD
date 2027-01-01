#include "stdafx.h"
#pragma hdrstop

#include "TASLockstep.h"
#include "IGame_Level.h"

ENGINE_API int		g_tas_lockstep				= 0;
ENGINE_API float	g_tas_lockstep_step_sec		= 0.01f;
ENGINE_API u64		g_tas_tick					= 0;
ENGINE_API BOOL		g_tas_lockstep_realtime		= FALSE;
ENGINE_API BOOL		g_tas_lockstep_auto			= TRUE;
ENGINE_API BOOL		g_tas_block_real_input		= FALSE;
ENGINE_API BOOL		g_tas_block_real_input_cfg	= TRUE;
ENGINE_API BOOL		g_tas_run_inactive			= FALSE;
ENGINE_API BOOL		g_tas_hard_reload_busy		= FALSE;
ENGINE_API u32		g_tas_hard_reload_done		= 0;
ENGINE_API BOOL		g_tas_live_pass				= FALSE;

static BOOL s_tas_lockstep_advanced = FALSE;

ENGINE_API BOOL TASLockstepActive()
{
	return (g_tas_lockstep > 0 && g_pGameLevel && g_pGameLevel->bReady) ? TRUE : FALSE;
}

ENGINE_API BOOL TASLockstepAdvancedThisFrame()
{
	return s_tas_lockstep_advanced;
}

ENGINE_API void TASLockstepSetAdvanced(BOOL b)
{
	s_tas_lockstep_advanced = b;
}

ENGINE_API float TASLockstepTickSeconds()
{
	return g_tas_lockstep_step_sec * (float)g_tas_lockstep;
}

ENGINE_API u32 TASLockstepTickMs()
{
	return tas_tick_delta_ms(g_tas_lockstep_step_sec, g_tas_lockstep);
}

ENGINE_API void TASLockstepPace()
{
	static BOOL	s_prev_active	= FALSE;
	static BOOL	s_prev_realtime	= FALSE;
	static u64	s_origin_qpc	= 0;
	static u64	s_target_ms		= 0;

	const BOOL active	= TASLockstepActive();
	const BOOL realtime	= g_tas_lockstep_realtime;
	const BOOL reset	= (!s_prev_active || !s_prev_realtime) ? TRUE : FALSE;
	s_prev_active		= active;
	s_prev_realtime		= realtime;
	if (!(realtime && active))	return;

	// Rebase on entry and on frames that did not advance (pause): no catch-up afterwards
	if (reset || !TASLockstepAdvancedThisFrame())
	{
		s_origin_qpc	= CPU::QPC();
		s_target_ms		= 0;
		return;
	}

	// Accumulate per tick so a tick-size change only affects ticks after it
	s_target_ms			+= u64(TASLockstepTickMs());
	u64 elapsed_ms		= ((CPU::QPC() - s_origin_qpc) * u64(1000)) / CPU::qpc_freq;
	while (elapsed_ms < s_target_ms)
	{
		Sleep			(0);
		elapsed_ms		= ((CPU::QPC() - s_origin_qpc) * u64(1000)) / CPU::qpc_freq;
	}
	// Frame ran late: rebase so a slow frame never causes a catch-up burst
	if (elapsed_ms > s_target_ms)
	{
		s_origin_qpc	= CPU::QPC();
		s_target_ms		= 0;
	}
}
