#pragma once

// The hooks of the srm demo recorder (design C.7.6, D.1, D.2).
// Engine header: include it after the engine's stdafx.h.
//
// The cost with the feature off is one test of g_srm_demo_on at the call site:
//
//     if (g_srm_demo_on) SRMDemoOnFrameMove(measured, branch);
//
// g_srm_demo_on is TRUE from the first take of the process on, while the writer thread lives (it has to report
// saves and errors after a take ended); every function below then tests by itself whether a take records.
//
// Called WITHOUT that test, because what they keep has to outlive the time before the first take (FALSE until then):
// SRMDemoStartup, SRMDemoOnTimeFactor (the factor is set once per level load; STATE needs it), SRMDemoOnLoadTitle,
// SRMDemoOnQuickLoad, SRMDemoOnSaveLoad (STATE names the save and the title), SRMDemoConsoleOrigin (both calls of a
// scope: a take can start inside one, for example an exec'd file with srm_demos_record 1, and the closing call must
// restore what the opening one set), and in SRMDemoFacts.h SRMDemoNoteFeature (sticky for the process, R7) and
// SRMDemoExclusiveSet (no take may start inside a TAS session, D.1). Each of them is rare and costs a few stores
// while no take records.
// The hooks run on the thread named in D.2; they copy facts into the ring and do nothing else: no allocation, no
// lock but the ring's, no ::Random, no change of the floating point state, no disk.
//
// Defined by P07 (srm_demo/rec/SrmHooks.cpp), except SRMDemoOnFileOpen (the ledger, P07b),
// SRMDemoOnShaderCreate (the 2D sink, P15) and SpeedrunTimerGetFacts (SpeedrunTimer.cpp, P08).

#include "SRMDemoFacts.h"

ENGINE_API extern BOOL g_srm_demo_on;
// Not 0: the speedometer, the position and the speedrun timer are not drawn over the game's picture (Stats.cpp), because
// they would lie over a text of the demo system. The browser holds its bit while it is on the screen; the notice of the
// first recording (D.7) holds its bit until the console closes. The host frames of a demo hold theirs around the
// statistics of rs_stats only (device.cpp): there the timer and the others are the demo's, not the live ones.
enum { SRM_COVER_BROWSER = 1, SRM_COVER_NOTICE = 2, SRM_COVER_STATS = 4 };
ENGINE_API extern u32 g_srm_overlays_covered;
// TRUE while srm_demos_autorecord 1 waits for the player's consent (SrmNotice.h): SRMDemoOnPresent then draws the notice of the
// main menu, also before the first take.
ENGINE_API extern BOOL g_srm_consent_notice;
extern BOOL g_srm_in_load_draw;		// exe only (device.cpp): TRUE while CApplication::LoadDraw is inside its Device.End() (hook 6a)

ENGINE_API void SRMDemoStartup          ();
ENGINE_API void SRMDemoShutdown         ();
ENGINE_API void SRMDemoOnLoadStep       ();
ENGINE_API void SRMDemoOnFrameMove      (float measured_sec, u32 branch);          // branch: 0 timer, 1 constant fps, 2 lockstep or driven clock
ENGINE_API void SRMDemoOnHostFrame      ();                                        // a frame of SRMFrameHost.h; records nothing
ENGINE_API void SRMDemoOnSamplePoint    ();
ENGINE_API void SRMDemoOnRenderCamera   ();
ENGINE_API void SRMDemoOnPresent        (u32 kind);                                // 0 frame, 1 LoadDraw, 2 load-screen pump
ENGINE_API void SRMDemoOnPause          (BOOL on, BOOL timer, BOOL sound, LPCSTR reason);
ENGINE_API void SRMDemoOnFocus          (BOOL active);
ENGINE_API void SRMDemoOnVidMode        ();
ENGINE_API void SRMDemoOnKernel         (u32 kind, LPCSTR a, LPCSTR b);            // 0 quit, 1 start, 2 disconnect
ENGINE_API void SRMDemoOnConsole        (LPCSTR name, LPCSTR args, BOOL enabled, u32 depth);
ENGINE_API u32  SRMDemoConsoleOrigin    (u32 origin);   // sets, returns the old value: 0 typed, 1 bind, 2 configuration file, 3 script, 4 engine
ENGINE_API void SRMDemoOnDeviceData     (u32 device, const void* records, u32 stride, u32 count, long hresult);   // 0 keyboard, 1 mouse; DIDEVICEOBJECTDATA
ENGINE_API void SRMDemoOnInputDelivered (u32 kind, int key, int dx, int dy);
ENGINE_API void SRMDemoOnLevelInput     (u32 kind, int dik, int action, int dx, int dy);
ENGINE_API void SRMDemoOnMouseLook      (int dx, int dy, float scale_x, float scale_y,
                                         float yaw0, float pitch0, float yaw1, float pitch1);
ENGINE_API void SRMDemoOnLoadTitle      (LPCSTR title);
ENGINE_API void SRMDemoOnQuickLoad      (LPCSTR save_name);
ENGINE_API void SRMDemoOnMenu           (BOOL on);
ENGINE_API void SRMDemoOnSaveWritten    (LPCSTR name, const void* stored_bytes, u32 stored, u32 raw);
ENGINE_API void SRMDemoOnSaveLoad       (LPCSTR name);
ENGINE_API void SRMDemoOnTeleport       (const Fvector& position);
ENGINE_API void SRMDemoOnTimeFactor     (float factor);
// A script takes a file that is none of the game's content. how: 1 dofile, 2 loadfile, 3 r_open. On the main thread, also without a take.
ENGINE_API void SRMDemoOnScriptFile     (LPCSTR path, u32 how);
ENGINE_API void SRMDemoOnShaderCreate   (const void* shader, LPCSTR blender);
ENGINE_API void SRMDemoOnActorEvent     (u32 kind, LPCSTR section, float value, const void* who);   // 0 hit, 1 death, 2 take, 3 drop, 4 shot, 5 use
ENGINE_API void SRMDemoOnFileOpen       (LPCSTR name, u32 vfs, u32 ptr, u32 size_real, u32 size_compressed, u32 modif,
                                         const void* data, u32 data_size);         // the callee of g_srm_fs_open_hook; data NULL for a stream
ENGINE_API void SRMDemoOnFatal          ();                                        // the callee of g_srm_fatal_hook (optional)

struct SSrmTimerFacts {
	u32 state;                // bit 0 armed, 1 running, 2 finished, 3 suspended
	u64 rta_ticks, igt_ticks, map_ticks;
	u64 zero_qpc;             // QPC at which the run's RTA is 0: the last timer frame before an automatic start, or the
	                          // reset if that is later; a manual start itself; 0 without a run
	s32 split_index;          // -1 none
	u32 split_count;
	u32 stutter_threshold_ms;
	u32 start_reason;         // 0 none, 1 manual, 2 auto paused, 3 auto
	char split_name[48];      // of split_index; empty without one
};
enum { SRM_TIMER_RESET, SRM_TIMER_START, SRM_TIMER_SPLIT, SRM_TIMER_SKIP, SRM_TIMER_UNDO, SRM_TIMER_FINISH,
       SRM_TIMER_IGT_SETBACK, SRM_TIMER_RELOAD_CONFIG };
// A reset (and a reload of the configuration) is called AFTER the reset and passes the facts saved BEFORE it: they
// decide about the take that ends and go into its TIMER record, while the take that the reset starts reads the timer
// itself (HEAD tag 13, its first STATE) and so starts from the reset timer (D.6).
ENGINE_API void SRMDemoOnTimer          (u32 kind, const SSrmTimerFacts& facts);
ENGINE_API void SpeedrunTimerGetFacts   (SSrmTimerFacts& out);                     // SpeedrunTimer.cpp
