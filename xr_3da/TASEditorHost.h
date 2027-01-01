#ifndef XR_3DA_TAS_EDITOR_HOST_H_INCLUDED
#define XR_3DA_TAS_EDITOR_HOST_H_INCLUDED
#pragma once

// The frame loop's host interface for the in-game TAS editor (spec 7.1, 7.4, amendments F1 to F3, F6, F7,
// F10, F11). CRenderDevice::Run asks the registered host what the next loop iteration is: a normal frame,
// a hold frame or a batch of ticks, and renders through a camera the host supplies. Everything here runs
// on the main thread. Not to be included from a header of xrGame's precompiled-header chain.

#include "srm_demo/SRMFrameHost.h"

enum ETASEdFramePlan { eTASEdPass = 0, eTASEdHold, eTASEdTicks };
// The camera of the neutral frame host (design 2026-12-14-srm-demos, C.3). A host leaves fov_y_deg 0.
typedef SSrmRenderCamera STASEdRenderCamera;

class ITASEditorHost {
public:
	virtual ETASEdFramePlan PlanFrame() = 0;                       // once per loop iteration, after the loading-event branch, before any FrameMove
	virtual BOOL AfterTick() = 0;                                  // after every tick of a Pass or Ticks frame (FrameMove and the inline parallel work); TRUE asks for one more tick (Ticks only).
	                                                               // In a Pass frame outside lockstep it comes after the render and after AfterRender: the tick's parallel work runs on the secondary thread during the render.
	                                                               // While Device.dwPrecacheFrame > 0 a Ticks plan is executed as Pass, and a hold frame does not count the precache down.
	virtual BOOL RenderCamera(STASEdRenderCamera& out) = 0;        // before the render block; FALSE keeps the game's camera
	virtual void AfterRender() = 0;                                // after the render block, with the game's camera values back in the device
};
ENGINE_API void TASEditorSetHost(ITASEditorHost* host);            // NULL removes it; the engine calls the host only while g_tas_editor_session is set, and reads host and flag again before every call, so a host removed during an iteration gets no further call in it
ENGINE_API void TASEditorSetBrowserShown(BOOL shown);         // the TAS browser reports whether it is on screen; with a registered host it holds the srm demo owner "tas_editor" (design 2026-12-14-srm-demos, C.3)
ENGINE_API LPCSTR TASEditorOtherOwner();                       // the srm demo owner when it is not the TAS editor (the demo editor holds the game: TAS entry points refuse), or "srm_pure 1" while that is on, else NULL
ENGINE_API extern BOOL g_tas_editor_session;    // set by the game module while an editor session (or the test host) is active
ENGINE_API extern BOOL g_tas_editor_hold;       // TRUE while a hold frame runs its FrameMoveHeld and its parallel block
ENGINE_API extern BOOL g_tas_editor_tick;       // TRUE while a tick of a Ticks frame runs
ENGINE_API extern BOOL g_tas_world_frozen;      // read by the freeze gates of Task 7
ENGINE_API extern BOOL g_tas_cursor_written;    // a cursorX/cursorY cell of the running program set the UI cursor (cleared at StartProgram; plan 2026-12-03-tas-loot-live-vs-true D: the prediction's leftover-cursor notice)
ENGINE_API extern BOOL g_tas_frozen_cursor;     // the game module swapped the frozen world's own game cursor into CUICursor for this frame (tas_editor_predict_loot, plan 2026-12-03-tas-loot-live-vs-true A1): a frozen run's cursorX/cursorY write it
ENGINE_API extern BOOL g_tas_editor_quiet_load; // loading screens and the precache overlay are not drawn
ENGINE_API extern BOOL g_tas_editor_hide_overlays; // speedometer, timer, position and trace overlays are not drawn
ENGINE_API extern BOOL g_tas_editor_owns_frame;   // a session owns the game in a frozen mode: nothing of the loading picture is drawn, also while a precache counts
// Test evidence of the frozen world (Task 7), counted only while g_tas_world_count is set (the dev host):
// scheduler items and object updates the freeze skipped, and scheduler updates of objects other than the
// actor that ran.
struct STASEdWorldCounters { u32 sched_skipped; u32 objects_skipped; u32 others_updated; };
ENGINE_API extern BOOL g_tas_world_count;
ENGINE_API extern STASEdWorldCounters g_tas_world_counters;
// Logical clock state for checkpoints (Task 12): tick counter, logical time, the driven timers, the precache counter.
struct STASEdClock { u64 tick; u32 time_ms; u32 precache_frames; };
ENGINE_API void TASEditorClockSave(STASEdClock& out);
ENGINE_API void TASEditorClockLoad(const STASEdClock& in);         // only on a hold frame or in PlanFrame
// The end of a precache's visuals now, as CRenderDevice::End ends them at the end of its countdown: its
// light off and destroyed, the loading shaders destroyed, the master volume back to 1 when the countdown
// is over. The counter is kept. For the session only: at a takeover in a frozen mode and when a
// restore lowers a counting precache to 0.
ENGINE_API void TASEditorEndPrecacheVisuals();
ENGINE_API BOOL TASEditorPrecacheLightAlive();     // the precache's light exists (tests)
// The end of a counting precache now, as CRenderDevice::End ends it when its countdown reaches 0: the
// counter 0, the gamma, the light, the master volume back to 1, the loading shaders and the textures the
// precache held. For the session only: it gives the game back without a load while a precache whose
// visuals it ended still counts (the loading picture would be drawn without its shaders, a black frame).
ENGINE_API void TASEditorEndPrecache();

// The editor's input receiver (Task 12 of plan 2, spec 11.8, amendment U2). While it is on top of the
// input stack, real input reaches it in full, also with the real-input block (tas_block_real_input) set.
// While one is set, the game level's default deactivate handler releases nothing and CLevel::IR_OnActivate
// presses nothing (the editor captures and releases above the level without touching the actor).
class ENGINE_API IInputReceiver;
ENGINE_API void TASInputSetExemptReceiver(IInputReceiver* receiver);   // real input reaches this receiver in full while it is on top, also with the real-input block set; NULL clears
ENGINE_API IInputReceiver* TASInputExemptReceiver();                   // the receiver set, or NULL

// Engine only: the registered host, or NULL.
ITASEditorHost* TASEditorGetHost();

#endif // XR_3DA_TAS_EDITOR_HOST_H_INCLUDED
