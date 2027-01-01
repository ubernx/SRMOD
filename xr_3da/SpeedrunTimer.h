#ifndef XR_3DA_SPEEDRUN_TIMER_H_INCLUDED
#define XR_3DA_SPEEDRUN_TIMER_H_INCLUDED
#pragma once

class ENGINE_API CGameFont;

ENGINE_API BOOL SpeedrunTimerEnabled();
ENGINE_API void SpeedrunTimerOnFrame();
ENGINE_API void SpeedrunTimerRender(CGameFont& font);
ENGINE_API void SpeedrunTimerReset();
ENGINE_API void SpeedrunTimerStartSplit();
ENGINE_API void SpeedrunTimerSkip();
ENGINE_API void SpeedrunTimerUndo();
ENGINE_API void SpeedrunTimerReloadConfig();
ENGINE_API void SpeedrunTimerNotifyLoading();
ENGINE_API void SpeedrunTimerNotifyLoadGap();	// the stretch that ends on the next timer frame is not credited to IGT; unlike NotifyLoading it does not mark a loading-screen frame
ENGINE_API void SpeedrunTimerSetSuspended(BOOL suspended);	// no run start, no split, no accumulation; the game-time gate is still computed
ENGINE_API BOOL SpeedrunTimerGameTimeGateOpen();	// TRUE when IGT would count this frame: a level is loaded and did not unload this frame, no loading screen in the last 2 frames, no hitch, stutter or zero-delta pause, no level-change prompt, no main menu without a level. Set by SpeedrunTimerOnFrame; FALSE before the first frame. Independent of whether a run is going or finished. The gate is not the amount: the first timer frame after a loading title credits no IGT even when the gate is open. The Pripyat exit hold (manual 5.1) stops IGT but is not part of the gate.
ENGINE_API void SpeedrunTimerHandReloadLevelNew();	// IGame_Level constructor: the hand-reload window opens at the next scheduler point (F1)
ENGINE_API void SpeedrunTimerHandReloadSchedulerPoint(BOOL actor_present);	// before every Engine.Sheduler.Update point of CGamePersistent::OnFrame, paused or not: opens, closes or expires the window
ENGINE_API void SpeedrunTimerHandReloadSaveWritten(LPCSTR file_name, BOOL actor_present);	// after a save file was written: a save in the window with an actor is the dead save
ENGINE_API void SpeedrunTimerHandReloadQuickLoad(LPCSTR save_name);	// Game:QuickLoad, before the objects are removed: a load of the dead save in time sets IGT back to the copy, then a new window opens
ENGINE_API void SpeedrunTimerHandReloadCancel();	// drops a hand-reload span (quickhardload's own save)
ENGINE_API void SpeedrunTimerDump(LPCSTR tag);	// one "[srm_timer] dump" line in the log (timer state, speedometer totals, igt_raw_us: IGT without hand-reload discounts), then FlushLog; an empty tag prints as "-"

#endif // XR_3DA_SPEEDRUN_TIMER_H_INCLUDED

