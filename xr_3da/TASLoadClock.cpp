#include "stdafx.h"
#pragma hdrstop

#include "TASLoadClock.h"
#include "TASLockstep.h"
#include "TASReplayer.h"
#include "TASEditorHost.h"
#include "SrmPure.h"
#include "IGame_Level.h"

// xrSheduler.cpp: the next update stamps every item as registered at the held clock.
extern BOOL g_tas_sheduler_restamp;
extern u32	g_tas_sheduler_restamp_ms;

static BOOL s_tas_load_clock_held = FALSE;
static BOOL s_tas_seeds_used	= FALSE;
static BOOL s_tas_seeds_level	= FALSE;		// an object of the AI got one since the last load's start
static u32	s_tas_loads				= 0;		// holds since the process started
static u64	s_tas_load_tick			= 0;		// lockstep ticks since the last load's start
static u32	s_tas_random_word		= 0;		// ::Random's word before this tick's seed

// The seeds of the load's tick (TASLoadClock.h). Called only when the guard holds.
static void tas_seed_generators()
{
	::Random.seed	(s32(tas_tick_seed(s_tas_load_tick, c_tas_seed_stream_random)));
	srand			(tas_tick_seed(s_tas_load_tick, c_tas_seed_stream_crt));
}

ENGINE_API BOOL TASLoadClockSeedsActive()
{
	if (!g_tas_replayer || g_tas_editor_session)
		return FALSE;
	s_tas_seeds_used	= TRUE;
	return TRUE;
}

ENGINE_API BOOL TASLoadClockSeedsAI()
{
	if (!TASLoadClockSeedsActive())
		return FALSE;
	s_tas_seeds_level	= TRUE;
	return TRUE;
}

ENGINE_API BOOL TASLoadClockSeedsUsed()
{
	return s_tas_seeds_used;
}

ENGINE_API BOOL TASLoadClockSeedsInLevel()
{
	return s_tas_seeds_level;
}

// Not TASLockstepActive: the actor's spawn in a load runs through the solver before the level is ready.
ENGINE_API BOOL TASSolverSeeded()
{
	return (g_tas_replayer || g_tas_lockstep > 0 || g_tas_editor_session) && !SrmPureOn();
}

ENGINE_API u32 TASLoadClockLoads()
{
	return s_tas_loads;
}

ENGINE_API void TASLoadClockHold()
{
	s_tas_seeds_level	= FALSE;
	if (!g_tas_replayer || g_tas_editor_session || s_tas_load_clock_held)
		return;
	CTimer_paused*	timer	= Device.GetTimerGlobal();
	const u32		old_ms	= Device.dwTimeGlobal;
	// Above the clock and above what the global timer has shown since the last frame: neither ever moves back.
	const u32		held_ms	= tas_load_clock_ms(_max(old_ms, timer->GetElapsed_ms()));
	Device.dwTimeGlobal		= held_ms;
	Device.fTimeGlobal		= float(double(held_ms) * 0.001);
	timer->Drive			(tas_ms_to_ticks(held_ms, CPU::qpc_freq));
	s_tas_load_clock_held	= TRUE;
	++s_tas_loads;
	// The scheduler's next update (a load inside the level: the rest of this frame; a full load: the first tick)
	// stamps every item as registered at the held clock, the survivors of the load and the items the load registered
	// alike, so that none of them runs with the jump as its elapsed time and none keeps a stamp of the run before,
	// and both kinds of load run their items first on their first tick.
	g_tas_sheduler_restamp	= TRUE;
	g_tas_sheduler_restamp_ms	= held_ms;
	// A load inside the level keeps the level: its game-time anchors move with the clock, so that the jump adds
	// no game time (CLevel::tas_on_clock_jump). A full load has no level yet.
	if (g_pGameLevel)
		g_pGameLevel->tas_on_clock_jump	(old_ms, held_ms);
	// The load's draws (the server side of the spawns among them) come from the seed of its tick 0.
	s_tas_load_tick			= 0;
	tas_seed_generators		();
	s_tas_seeds_used		= TRUE;
	s_tas_seeds_level		= TRUE;
	Msg("[tas_replayer] the load starts on the held clock %u ms (from %u ms)", held_ms, old_ms);
}

ENGINE_API BOOL TASLoadClockHeld()
{
	return s_tas_load_clock_held;
}

ENGINE_API void TASLoadClockOnTick()
{
	s_tas_random_word		= u32(*(const s32*)&::Random);
	if (!TASLoadClockSeedsActive())
		return;
	++s_tas_load_tick;
	tas_seed_generators		();
}

ENGINE_API u64 TASLoadClockTick()
{
	return s_tas_load_tick;
}

ENGINE_API u32 TASLoadClockRandomWord()
{
	return s_tas_random_word;
}

ENGINE_API void TASLoadClockRelease()
{
	if (!s_tas_load_clock_held)
		return;
	s_tas_load_clock_held	= FALSE;
}
