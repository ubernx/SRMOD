#pragma once

#include "TASLockstepMath.h"

// A load under the replayer starts on a held clock (plan 3 Task 20).
//
// At the start of a load (a full load: CGamePersistent::PreStart, before the level is made; a load inside the
// level: CGamePersistent's Game:QuickLoad, before the level's objects are removed) the logical clock
// (dwTimeGlobal, fTimeGlobal) and the global timer are put on the next whole multiple of
// c_tas_load_clock_period_ms above the clock (TASLockstepMath.h) and HELD there until the first FrameMove after
// the load: every time stamp the load takes (at spawn, at registration) is taken at the same distance from a
// multiple of the period in every load, and the clock at the first tick after every load has one phase. From
// that FrameMove on the clock runs as it did: in lockstep by ticks, else from the held value in real time.
// The scheduler's first update after the hold stamps every item as freshly registered (xrSheduler.cpp).
//
// The game's generators are seeded from the load (plan 3 Task 20): at the load's start (tick 0) and on every
// advancing lockstep tick, ::Random and the C runtime's rand() (the scripts' math.random, per thread: the main
// thread's, on which the scripts run) are seeded from the tick counted from the load's start, through
// tas_tick_seed (TASLockstepMath.h) with a stream constant each. Luck is then a function of that tick.
//
// The AI's generators that were seeded from the real-time counter when they were made (the creatures' sound
// players, the sound collections, the ALife simulator's and the spawn registry's generators, every ALife server
// object's, the stalkers' look-out actions; and ::Random32, which runs on across loads, when a load makes its ALife
// simulator) take a seed that repeats instead, under the same guard: tas_tick_seed
// of a key (an object's ID, a hash of the parameters, a count since the load's start) in a stream of their own. The
// sound collections live for the whole process and are seeded again at the first use after every load's start.
//
// The guard is the replayer's switch: only with g_tas_replayer on and outside an editor session (the editor
// keeps its own clock and seeds ::Random itself in its frozen world, from its own tick). With the replayer off
// nothing of this runs and the game is as before.

ENGINE_API void	TASLoadClockHold		();		// a load starts: the clock to the grid, held (guarded as above)
ENGINE_API BOOL	TASLoadClockHeld		();		// a hold is on: from TASLoadClockHold to the first FrameMove after the load
ENGINE_API void	TASLoadClockRelease		();		// FrameMove, the first after the load: the hold ends
ENGINE_API void	TASLoadClockOnTick		();		// FrameMove, every advancing lockstep tick: the tick from the load, the seeds (guarded)
ENGINE_API u64	TASLoadClockTick		();		// lockstep ticks advanced since the last load's start (0 before the first tick)
ENGINE_API BOOL	TASLoadClockSeedsActive	();		// the guard of the seeds: g_tas_replayer on and no editor session
ENGINE_API BOOL	TASLoadClockSeedsUsed	();		// a generator may hold a repeating seed: the guard has held once in this process
ENGINE_API BOOL	TASLoadClockSeedsAI		();		// the same guard, for the code that seeds a generator inside an object of the AI, and only for that: when it
												// holds, it notes that this level has such a generator
ENGINE_API BOOL	TASLoadClockSeedsInLevel	();	// a generator of the AI got a repeating seed since the last load's start; it keeps it until the next load
ENGINE_API BOOL	TASSolverSeeded			();		// CPHWorld::Step: the solver takes its order from the number of the step and not from rand(), as
												// in the stock game. While a replay may run: replayer or lockstep on, or an editor session
ENGINE_API u32	TASLoadClockLoads		();		// the loads that held the clock since the process started: a new value is a new load
ENGINE_API u32	TASLoadClockRandomWord	();		// ::Random's word at the start of this tick's FrameMove, before its seed: every draw of
												// the previous tick's update and of the previous frame's render is in it
