#include "stdafx.h"

#include "ResourceManager.h"
#include "render.h"
#include "IGame_Persistent.h"
#include "TASEditorHost.h"
#include "srm_demo/SRMDemo.h"
#include "srm_demo/SRMFrameHost.h"
#include "srm_demo/dev/SrmVirtualBB.h"

void CRenderDevice::_Destroy	(BOOL bKeepTextures)
{
	DU.OnDeviceDestroy	();
	m_WireShader.destroy		();
	m_SelectionShader.destroy	();

	// before destroy
	b_is_Ready					= FALSE;
	Statistic->OnDeviceDestroy	();
	::Render->destroy			();
	Resources->OnDeviceDestroy	(bKeepTextures);
	RCache.OnDeviceDestroy		();

	Memory.mem_compact			();
}

void CRenderDevice::Destroy	(void) {
	if (!b_is_Ready)			return;
	if (g_srm_effectors_reset)	g_srm_effectors_reset(); // release demo passes before destruction

	Log("Destroying Direct3D...");

	ShowCursor	(TRUE);
	HW.Validate					();
	if (g_srm_job)				SRMVbbAbort	();		// the game quits inside an srm render job

	_Destroy					(FALSE);

	xr_delete					(Resources);

	// real destroy
	HW.DestroyDevice			();

	seqRender.R.clear			();
	seqAppActivate.R.clear		();
	seqAppDeactivate.R.clear	();
	seqAppStart.R.clear			();
	seqAppEnd.R.clear			();
	seqFrame. R.clear			();
	seqFrameMT.R.clear			();
	seqDeviceReset.R.clear		();
	seqParallel.clear			();

	xr_delete					(Statistic);
}

#include "IGame_Level.h"
#include "CustomHUD.h"
extern BOOL bNeed_re_create_env;
extern ENGINE_API BOOL g_device_resetting;

void CRenderDevice::Reset		()
{
	if (g_srm_effectors_reset)	g_srm_effectors_reset(); // release demo passes before reset
	if (g_srm_job)			SRMVbbAbort	();		// srm render job: its default-pool objects would make the reset fail for ever
	g_device_resetting		= TRUE;
#ifdef DEBUG
	_SHOW_REF("*ref -CRenderDevice::ResetTotal: DeviceREF:",HW.pDevice);
#endif // DEBUG
	bool b_16_before	= (float)dwWidth/(float)dwHeight > (1024.0f/768.0f+0.01f);

	ShowCursor				(TRUE);
	u32 tm_start			= TimerAsync();
	if (g_pGamePersistent){

//.		g_pGamePersistent->Environment().OnDeviceDestroy();
	}

	Resources->reset_begin	();
	Memory.mem_compact		();
	HW.Reset				(m_hWnd);
	dwWidth					= HW.DevPP.BackBufferWidth;
	dwHeight				= HW.DevPP.BackBufferHeight;
	fWidth_2				= float(dwWidth/2);
	fHeight_2				= float(dwHeight/2);
	Resources->reset_end	();

	if (g_pGamePersistent)
	{
//.		g_pGamePersistent->Environment().OnDeviceCreate();
		bNeed_re_create_env = TRUE;
	}
	_SetupStates			();
	if (g_srm_frame_host)	RCache.OnDeviceReset	();		// srm demos only: the stock game keeps its picture after vid_restart
	// An editor session starts no precache: it would redraw the loading screen and change the ticks.
	if (!g_tas_editor_session)
		PreCache			(20);
	g_device_resetting		= FALSE;
	u32 tm_end				= TimerAsync();
	Msg						("*** RESET [%d ms]",tm_end-tm_start);

#ifndef DEDICATED_SERVER
	ShowCursor	(FALSE);
#endif
		
	seqDeviceReset.Process(rp_DeviceReset);

	bool b_16_after	= (float)dwWidth/(float)dwHeight > (1024.0f/768.0f+0.01f);
	if(b_16_after!=b_16_before && g_pGameLevel && g_pGameLevel->pHUD) 
		g_pGameLevel->pHUD->OnScreenRatioChanged();
	if (g_srm_demo_on)	SRMDemoOnVidMode();	// srm demo hook 37: VIDMODE and a key group

#ifdef DEBUG
	_SHOW_REF("*ref +CRenderDevice::ResetTotal: DeviceREF:",HW.pDevice);
#endif // DEBUG
}
