#include "stdafx.h"
#pragma hdrstop

#include <xmmintrin.h>
#include "LoadScreenPump.h"
#include "x_ray.h"
#include "device.h"
#include "xr_ioconsole.h"
#include "IGame_Persistent.h"
#include "TASEditorHost.h"
#include "srm_demo/SRMDemo.h"

ENGINE_API BOOL g_load_pump_drawing = FALSE;
ENGINE_API BOOL g_device_resetting = FALSE;
ENGINE_API int	g_load_pump_interval_ms	= 33;	// srm_load_redraw_interval_ms; 0 = draw on every call (test only)
extern ENGINE_API BOOL g_appLoaded;
extern ENGINE_API BOOL g_bRendering;

namespace
{
	// Default interval is 33 ms: 30 Hz is enough for a ms readout and keeps Present from queueing under vsync
	const u32	GAP_LOG_MS			= 50;

	BOOL		s_armed				= FALSE;
	BOOL		s_in_pump			= FALSE;
	BOOL		s_enabled			= TRUE;
	BOOL		s_log				= FALSE;
	u32			s_interval_ms		= 33;
	DWORD		s_main_thread		= 0;
	u64			s_last_draw			= 0;	// QPC at the end of the last Present of any loading frame
	u64			s_last_call			= 0;	// QPC of the previous pump call, any site
	LPCSTR		s_last_site			= "";

	BOOL read_console_bool(LPCSTR command, BOOL fallback)
	{
		if (!Console)
			return fallback;

		LPCSTR value = Console->GetString(command);
		if (!value || !*value)
			return fallback;

		if (!xr_strcmp(value, "on") || !xr_strcmp(value, "1") || !xr_strcmp(value, "true"))
			return TRUE;
		if (!xr_strcmp(value, "off") || !xr_strcmp(value, "0") || !xr_strcmp(value, "false"))
			return FALSE;

		return !!atoi(value);
	}

	void LoadScreenPumpFS()
	{
		LoadScreenPump("fs");
	}

	void LoadScreenPumpCForm()
	{
		LoadScreenPump((g_load_pump_phase && *g_load_pump_phase) ? g_load_pump_phase : "cform");
	}

	// Runs on the WinMain thread (static init of the exe), the thread that later runs Device.Run.
	struct SPumpInstall
	{
		SPumpInstall()
		{
			s_main_thread	= GetCurrentThreadId();
			g_pFSOpenHook	= &LoadScreenPumpFS;
			g_pLoadPumpHook	= &LoadScreenPumpCForm;
		}
	};
	SPumpInstall g_pump_install;
}

void LoadScreenPumpOnLoadBegin()
{
	s_armed			= FALSE;
	s_enabled		= read_console_bool("srm_load_redraw", TRUE);	// default ON when the command is missing
	s_log			= read_console_bool("srm_timer_log", FALSE);
	s_interval_ms	= (u32)_max(0, g_load_pump_interval_ms);
	s_last_call		= 0;
	s_last_site		= "";
}

void LoadScreenPumpOnLoadDrawn()
{
	s_armed			= TRUE;
	s_last_draw		= CPU::QPC();
	s_last_call		= s_last_draw;	// a drawn loading frame counts as a redraw point for the gap log
	s_last_site		= "load_draw";
}

void LoadScreenPumpOnLoadEnd()
{
	if (0 == Device.dwPrecacheFrame)	s_armed = FALSE;
}

void LoadScreenPumpNoteDraw()
{
	s_last_draw		= CPU::QPC();
	s_last_call		= s_last_draw;	// precache frames redraw the screen too: not a gap
	s_last_site		= "frame_end";
}

void LoadScreenPumpDisarm()
{
	s_armed			= FALSE;
}

void LoadScreenPump(LPCSTR site)
{
	if (!s_armed || s_in_pump || !s_enabled)							return;
	if (GetCurrentThreadId() != s_main_thread)						return;
	if (g_appLoaded && 0 == Device.dwPrecacheFrame)					return;
	if (g_bRendering)												return;
	if (g_tas_editor_session || g_tas_editor_quiet_load || g_tas_editor_owns_frame)	return;
	if (!pApp || !HW.pDevice || !Device.b_is_Ready)					return;
	if (!g_pGamePersistent || g_pGamePersistent->bDedicatedServer)	return;
	if (g_device_resetting)											return;	// inside CRenderDevice::Reset
	if (!RCache.Vertex.Buffer() || !RCache.QuadIB)					return;

	const u64 now = CPU::QPC();

	if (s_log && s_last_call && (now - s_last_call) * 1000 / CPU::qpc_freq > GAP_LOG_MS)
		Msg("[load_pump] gap_ms=%u from=%s to=%s stage=%d", u32((now - s_last_call) * 1000 / CPU::qpc_freq), s_last_site, site, pApp->GetLoadStage());
	s_last_call		= now;
	s_last_site		= site;

	if ((now - s_last_draw) * 1000 / CPU::qpc_freq < s_interval_ms)	return;

	s_in_pump		= TRUE;

	// Save the x87/SSE state before any D3D call: the device is created without D3DCREATE_FPU_PRESERVE.
	WORD	fpu_cw	= 0;
	__asm	fnstcw	fpu_cw;
	unsigned int	mxcsr	= _mm_getcsr();

	if (D3D_OK == HW.pDevice->TestCooperativeLevel())
	{
		CHK_DX					(HW.pDevice->BeginScene());
		RCache.OnFrameBegin		();
		RCache.set_CullMode		(CULL_CW);
		RCache.set_CullMode		(CULL_CCW);
		FPU::m24r				();
		g_bRendering			= TRUE;
		g_load_pump_drawing		= TRUE;
		pApp->load_draw_internal();
		g_load_pump_drawing		= FALSE;
		g_bRendering			= FALSE;
		if (g_srm_demo_on)		SRMDemoOnPresent(2);	// srm demo hook 6b: a loading frame of the pump
		RCache.OnFrameEnd		();
		CHK_DX					(HW.pDevice->EndScene());
		HW.pDevice->Present		(NULL, NULL, NULL, NULL);
	}

	__asm	fldcw	fpu_cw;
	_mm_setcsr(mxcsr);

	s_last_draw		= CPU::QPC();
	s_in_pump		= FALSE;
}
