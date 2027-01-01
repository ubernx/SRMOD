#include "stdafx.h"
#pragma hdrstop

#include "TASEditorHost.h"
#include "TASLockstep.h"
#include "TASLockstepMath.h"
#include "srm_demo/SRMDemoFacts.h"
#include "SrmPure.h"

ENGINE_API BOOL g_tas_editor_session		= FALSE;
ENGINE_API BOOL g_tas_editor_hold			= FALSE;
ENGINE_API BOOL g_tas_editor_tick			= FALSE;
ENGINE_API BOOL g_tas_world_frozen			= FALSE;
ENGINE_API BOOL g_tas_cursor_written		= FALSE;
ENGINE_API BOOL g_tas_frozen_cursor			= FALSE;
ENGINE_API BOOL g_tas_editor_quiet_load		= FALSE;
ENGINE_API BOOL g_tas_editor_hide_overlays	= FALSE;
ENGINE_API BOOL g_tas_editor_owns_frame		= FALSE;
ENGINE_API BOOL g_tas_world_count			= FALSE;
ENGINE_API STASEdWorldCounters g_tas_world_counters	= { 0, 0, 0 };

static ITASEditorHost* s_host = NULL;
static BOOL s_browser_shown = FALSE;		// the TAS browser is on screen (TASEditorSetBrowserShown)
static bool s_srm_hold = false;			// this file set the srm demo owner "tas_editor"

// The one place that decides the srm demo owner "tas_editor" (design 2026-12-14-srm-demos, C.3 point 4, D.2 row 35,
// R7): held exactly while a host is registered (every session, job and the dev host) or the TAS browser is shown, so
// the recorder ends a running take and starts none while the TAS editor has the game. Taken when the first becomes
// true, given back when both are false. An owner set by someone else (the demo editor) is never taken over or freed
// here; the TAS entry points refuse while it is set.
static void srm_hold_update()
{
	const bool want		= s_host != NULL || s_browser_shown;
	if (want && !s_srm_hold)
	{
		SRMDemoNoteFeature	(SRMD_FEATURE_EDITOR_SESSION, 0);
		s_srm_hold		= SRMDemoExclusiveSet("tas_editor") != FALSE;
	}
	else if (!want && s_srm_hold)
	{
		s_srm_hold		= false;
		LPCSTR owner	= SRMDemoExclusiveOwner();
		if (owner && !xr_strcmp(owner, "tas_editor"))
			SRMDemoExclusiveSet	(NULL);
	}
}

ENGINE_API void TASEditorSetHost(ITASEditorHost* host)
{
	s_host = host;
	srm_hold_update		();
}

ENGINE_API void TASEditorSetBrowserShown(BOOL shown)
{
	s_browser_shown		= shown ? TRUE : FALSE;
	srm_hold_update		();
}

ENGINE_API LPCSTR TASEditorOtherOwner()
{
	LPCSTR srm_owner	= SRMDemoExclusiveOwner();
	if (srm_owner && xr_strcmp(srm_owner, "tas_editor"))
		return srm_owner;
	return SrmPureOn() ? "srm_pure 1" : NULL;
}

ITASEditorHost* TASEditorGetHost()
{
	return s_host;
}

static IInputReceiver* s_input_exempt = NULL;

ENGINE_API void TASInputSetExemptReceiver(IInputReceiver* receiver)
{
	s_input_exempt = receiver;
}

ENGINE_API IInputReceiver* TASInputExemptReceiver()
{
	return s_input_exempt;
}

ENGINE_API void TASEditorClockSave(STASEdClock& out)
{
	out.tick			= g_tas_tick;
	out.time_ms			= Device.dwTimeGlobal;
	out.precache_frames	= Device.dwPrecacheFrame;
}

ENGINE_API void TASEditorClockLoad(const STASEdClock& in)
{
	g_tas_tick				= in.tick;
	Device.dwTimeGlobal		= in.time_ms;
	Device.fTimeGlobal		= float(double(in.time_ms) * 0.001);
	Device.dwPrecacheFrame	= in.precache_frames;
	// The global timer is driven to the logical clock at once. The frame-delta timer is private to the
	// device: the next advancing FrameMove drives it to the same value, and in lockstep nothing reads it
	// before that.
	CTimer_paused* timer	= Device.GetTimerGlobal();
	if (timer->IsDriven())
		timer->Drive		(tas_ms_to_ticks(in.time_ms, CPU::qpc_freq));
}
