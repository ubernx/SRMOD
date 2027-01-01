#ifndef LoadScreenPumpH
#define LoadScreenPumpH
#pragma once

// Cooperative loading-screen redraw: loader code calls LoadScreenPump(site) between work items; the
// loading screen is redrawn (throttled) so the timer panel keeps counting. Never touches Device.dwFrame,
// dwPrecacheFrame, the timers, RNG or the TAS replayer.
ENGINE_API void LoadScreenPump			(LPCSTR site);

// True only while the pump draws its own frame (Speedometer::Update must not sample then).
extern ENGINE_API BOOL g_load_pump_drawing;

// True while the renderer has no target: inside CRenderDevice::Reset and inside the swaps of a render job
// (srm_demo/dev/SrmVirtualBB.cpp). The pump must not draw then.
extern ENGINE_API BOOL g_device_resetting;

// Minimum ms between pump redraws (default 33; 0 = every call, test only).
extern ENGINE_API int g_load_pump_interval_ms;

// Hooks called by CApplication / CRenderDevice.
void LoadScreenPumpOnLoadBegin	();	// first LoadBegin reference: caches the cvars, disarms
void LoadScreenPumpOnLoadDrawn	();	// a LoadDraw frame was presented: arms the pump, stamps the throttle
void LoadScreenPumpOnLoadEnd	();	// last LoadEnd reference: disarms unless a precache countdown follows
void LoadScreenPumpNoteDraw		();	// a precache frame draws: stamps the throttle
void LoadScreenPumpDisarm		();	// precache countdown finished

#endif
