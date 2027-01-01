#pragma once

// TAS lockstep: game time advances in fixed ticks of g_tas_lockstep physics steps.
#include "TASLockstepMath.h"

ENGINE_API extern int	g_tas_lockstep;				// 0 off, else physics steps per tick (1..4)
ENGINE_API extern float	g_tas_lockstep_step_sec;	// mirror of xrGame fixed_step, default 0.01f, written by CPHWorld
ENGINE_API extern u64	g_tas_tick;					// ticks advanced since lockstep last turned on (reset to 0 on each off->on)
ENGINE_API extern BOOL	g_tas_lockstep_realtime;	// pace frames to wall time
ENGINE_API extern BOOL	g_tas_lockstep_auto;		// replayer enables lockstep at level-ready (autostart) and on script start
ENGINE_API extern BOOL	g_tas_block_real_input;		// CInput drops real device input while set
ENGINE_API extern BOOL	g_tas_block_real_input_cfg;	// console default for the block (1)
ENGINE_API extern BOOL	g_tas_run_inactive;			// TRUE: the window counts as active even without focus
// TRUE from an accepted quickhardload command to its end or abort. xrGame/HardReload.cpp is the only writer.
// The replayer runs no cells and no autostart while it is set, so a script cannot interleave with the reload.
ENGINE_API extern BOOL	g_tas_hard_reload_busy;
// Counts the quickhardload runs that reached their end (the machine's eDoFinish). xrGame/HardReload.cpp is the only writer.
ENGINE_API extern u32	g_tas_hard_reload_done;
// TRUE once a scheduler pass ran unpaused with an actor since the last loading title: CGamePersistent::OnFrame sets it at its
// scheduler point, CGamePersistent::LoadTitle clears it. A quicksave is a live save only after that pass (plan
// 2026-11-27-tas-level-reload-types, ruling L1). Plan 2026-11-30-level-reload-timing: the replayer's level_reload start and the
// editor's level_reload job save right after that pass (TASReplayerLiveSavePoint); a level_hardreload start saves in place only
// while it is still FALSE (a dead save), and falls back to quickhardload of the entry save once it is TRUE; the editor's
// level_hardreload job fails instead once it is TRUE.
ENGINE_API extern BOOL	g_tas_live_pass;

ENGINE_API BOOL		TASLockstepActive();				// g_tas_lockstep > 0 && g_pGameLevel && g_pGameLevel->bReady
ENGINE_API BOOL		TASLockstepAdvancedThisFrame();		// set by FrameMove; false until then
ENGINE_API void		TASLockstepSetAdvanced(BOOL b);		// FrameMove writes it
ENGINE_API float	TASLockstepTickSeconds();			// g_tas_lockstep_step_sec * g_tas_lockstep
ENGINE_API u32		TASLockstepTickMs();				// tas_tick_delta_ms(g_tas_lockstep_step_sec, g_tas_lockstep)
ENGINE_API void		TASLockstepPace();					// realtime pacing: wait until tick time matches wall time
