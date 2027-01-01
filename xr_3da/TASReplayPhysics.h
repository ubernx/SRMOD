#ifndef XR_3DA_TAS_REPLAY_PHYSICS_H_INCLUDED
#define XR_3DA_TAS_REPLAY_PHYSICS_H_INCLUDED
#pragma once

ENGINE_API void TASReplayPhysicsOnWorldStep(u32 step_start_ms, u32 step_end_ms);
ENGINE_API void TASReplayPhysicsReset();
ENGINE_API bool TASReplayPhysicsHasStepClock();
ENGINE_API u64 TASReplayPhysicsCurrentStep();
ENGINE_API u32 TASReplayPhysicsCurrentTimeMS();
ENGINE_API float TASReplayPhysicsStepSeconds();
// The whole step clock, for the replayer's execution state (TASEdExecStateSave/Load).
void TASReplayPhysicsGetClock(u64& step, u32& time_ms, float& step_seconds, bool& valid);
void TASReplayPhysicsSetClock(u64 step, u32 time_ms, float step_seconds, bool valid);

// TRUE while a liftexit() token of the replayer waits (design 2026-11-21-tas-elevator, 4.2): an actor update
// in the air in which a box probe zeroed the control vector issues the update's control again, as a frame
// without a physics step would. Written only by the replayer; default FALSE.
ENGINE_API extern BOOL g_tas_uncrouch_reissue;
// TRUE while g_tas_uncrouch_reissue is on and the run was not started by an editor session (design 2026-11-21-
// tas-elevator, 4.2, ruling 11.11; review R1 M-6): the hook logs its line only then. Written by the replayer
// in the same place as g_tas_uncrouch_reissue; default FALSE.
ENGINE_API extern BOOL g_tas_uncrouch_reissue_log;

#endif // XR_3DA_TAS_REPLAY_PHYSICS_H_INCLUDED

