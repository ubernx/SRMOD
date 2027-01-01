#ifndef XR_3DA_TAS_REPLAYER_H_INCLUDED
#define XR_3DA_TAS_REPLAYER_H_INCLUDED
#pragma once

ENGINE_API extern BOOL g_tas_replayer;
ENGINE_API extern BOOL g_tas_replayer_level_scripts;
ENGINE_API extern BOOL g_tas_replayer_saveloaded_default;
ENGINE_API extern BOOL g_tas_replayer_level_scripts_early;
ENGINE_API extern BOOL g_tas_replayer_startcheck;		// tas_replayer_startcheck (plan 2026-12-03-tas-loot-live-vs-true, W2)
ENGINE_API extern BOOL g_tas_replayer_runcheck;			// tas_replayer_runcheck (plan 2026-12-03-tas-loot-live-vs-true, R)
// tas_replayer_ui_isolation (plan 2026-12-03-tas-loot-live-vs-true, D2-D4; default 0 = today's true run, user decision U1):
// while a program runs under lockstep the game cursor starts at UI 512,384 with fresh window state (at the program's start and
// when it crosses a load), the double click runs on the tick clock, and game code reads the real keys and buttons as up.
ENGINE_API extern BOOL g_tas_replayer_ui_isolation;
ENGINE_API extern int g_tas_marker_color;
ENGINE_API extern int g_tas_marker_trail_color;

ENGINE_API void TASReplayerOnFrame();
ENGINE_API void TASReplayerOnPhysicsStep();
// CGamePersistent::OnFrame, right after a scheduler pass that ran unpaused with an actor: the save point of an armed
// level_reload start (plan 2026-11-30-level-reload-timing, R2) and the editor observer's OnLiveSavePoint.
ENGINE_API void TASReplayerLiveSavePoint();
// CRenderDevice::FrameMove, right before SpeedrunTimerOnFrame: notifies a load gap when a reload will run from this frame
// (plan 2026-11-30-level-reload-timing, R6), so a reload never counts IGT. Changes no state but the header cache; the gap is the timer's.
ENGINE_API void TASReplayerBeforeTimerFrame();
ENGINE_API void TASReplayerRender();
ENGINE_API void TASReplayerNotifyLoading();
ENGINE_API void TASReplayerNotifyLoadStage(int stage);
ENGINE_API void TASReplayerReloadScripts();
ENGINE_API void TASReplayerRunDefaultScript();
ENGINE_API void TASReplayerRunScriptByName(LPCSTR script_name);
ENGINE_API void TASReplayerExecuteInline(LPCSTR script_text);
ENGINE_API void TASReplayerDump(LPCSTR file_name);
ENGINE_API void TASReplayerSelftest(LPCSTR name);		// tas_replayer_selftest <state|swap>: [tas_replayer] selftest <name> PASS or FAIL <why>
ENGINE_API void TASReplayerStop();
// Before srm_pure 1 keeps the console values: ends a running program and gives back every lent value, the pending
// autostart, the trace and the level. Releases keys only when a program ran.
ENGINE_API void TASReplayerGiveBack();
ENGINE_API BOOL TASReplayerMarkersDrawn();		// marker points, zones or the trail were drawn on the level in the last frame
ENGINE_API void TASReplayerShutdown();			// at exit, before the console saves its configuration: stops a running program (spec A7)
ENGINE_API BOOL TASReplayerIsRunning();
// The start check's HUD line (W2): one line for 10 s after a check that found a difference (Stats.cpp, next to the trace line).
class CGameFont;
ENGINE_API BOOL TASStartCheckHudActive();
ENGINE_API void TASStartCheckRender(CGameFont& F);
// The running program's script tick: g_tas_tick minus g_tas_tick at its StartProgram, the editor's script tick and the
// trace record index (a true run started by an autostart after a load has g_tas_tick = st + 2). -1 while no program
// runs, in a frozen tick of the editor, and when a load inside a running program set g_tas_tick below the start value.
ENGINE_API int TASReplayerScriptTick();
// Whether the running program holds +autosprint (the replayer re-pulses the sprint toggle the tick a hit clears it). The
// editor's electra prediction reads it (design 2026-12-06-tas-electra-prediction, E4). FALSE once a program stopped.
ENGINE_API BOOL TASReplayerAutosprintOn();

// The hit record (plan 2026-12-03-tas-loot-live-vs-true, part E1/R): every hit on the actor by another object while a
// program runs outside a frozen tick (true run, editor live run), in memory only, cleared at every StartProgram. The game
// module adds (CActor::Hit); the live-run judge and the run check read. Holds at most 1024 records (count keeps counting).
struct STASHitRecord
{
	int		st;			// TASReplayerScriptTick() at the hit
	u64		tick;		// g_tas_tick at the hit
	u16		who_id;		// the initiator's id (0xffff none)
	int		hit_type;	// ALife::EHitType
	float	power;
	float	impulse;
	char	who[64];	// the initiator's name ("-" none)
};
ENGINE_API void TASHitRecordAdd(u16 who_id, LPCSTR who, int hit_type, float power, float impulse);	// no-op unless recording
ENGINE_API u32 TASHitRecordCount();					// hits since the program start (also those beyond the stored 1024)
ENGINE_API BOOL TASHitRecordGet(u32 index, STASHitRecord& out);	// FALSE when index is not stored
ENGINE_API int TASHitRecordFirstTick();				// st of the first recorded hit, -1 none
ENGINE_API void TASMarkerAddPoint(LPCSTR args);
ENGINE_API void TASMarkerAddZone(LPCSTR args);
ENGINE_API void TASMarkerChangePoint(LPCSTR args);
ENGINE_API void TASMarkerChangeZone(LPCSTR args);
ENGINE_API void TASMarkerList();
ENGINE_API void TASMarkerRemove(LPCSTR args);
ENGINE_API void TASMarkerRemoveAll();
ENGINE_API u32 TASMarkerPointPositions(Fvector* out, u32 max_count);	// number of marker points of the current level in chain order; copies the first min(count, max_count) positions into out
ENGINE_API void TASTrailStart();
ENGINE_API void TASTrailStop();

#endif // XR_3DA_TAS_REPLAYER_H_INCLUDED

