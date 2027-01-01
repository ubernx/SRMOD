#include "stdafx.h"
#include "frustum.h"

#pragma warning(disable:4995)
// mmsystem.h
#define MMNOSOUND
#define MMNOMIDI
#define MMNOAUX
#define MMNOMIXER
#define MMNOJOY
#include <mmsystem.h>
// d3dx9.h
#include <d3dx9.h>
#pragma warning(default:4995)

#include "x_ray.h"
#include "render.h"
#include "Speedometer.h"
#include "SpeedrunTimer.h"
#include "TASReplayer.h"
#include "TASTrace.h"
#include "TASLockstep.h"
#include "TASLockstepMath.h"
#include "TASEditorHost.h"
#include "TASTestTools.h"
#include "TASLoadClock.h"
#include "TASLevelChange.h"
#include "Strafebot.h"
#include "SrmPure.h"
#include "IGame_Persistent.h"
#include "environment.h"
#include "srm_demo/SRMDemo.h"
#include "srm_demo/SRMFrameHost.h"
#include "srm_demo/dev/SrmVirtualBB.h"

ENGINE_API CRenderDevice Device;
ENGINE_API BOOL g_bRendering = FALSE; 
ENGINE_API void (*g_tas_event_tick_cb)() = NULL;	// TASTestTools.h

BOOL		g_bLoaded = FALSE;
ref_light	precache_light = 0;

BOOL CRenderDevice::Begin	()
{
#ifndef DEDICATED_SERVER
	HW.Validate		();
	HRESULT	_hr		= HW.pDevice->TestCooperativeLevel();
    if (FAILED(_hr))
	{
		// If the device was lost, do not render until we get it back
		if		(D3DERR_DEVICELOST==_hr)		{
			Sleep	(33);
			return	FALSE;
		}

		// Check if the device is ready to be reset
		if		(D3DERR_DEVICENOTRESET==_hr)
		{
			Reset	();
		}
	}

	CHK_DX					(HW.pDevice->BeginScene());
	RCache.OnFrameBegin		();
	if (g_srm_job)			SRMVbbBind	();		// srm render job: the virtual back buffer (srm_demo/dev/SrmVirtualBB.h)
	RCache.set_CullMode		(CULL_CW);
	RCache.set_CullMode		(CULL_CCW);
	if (HW.Caps.SceneMode)	overdrawBegin	();
	FPU::m24r	();
	g_bRendering = 	TRUE;
#endif
	return		TRUE;
}

void CRenderDevice::Clear	()
{
	CHK_DX(HW.pDevice->Clear(0,0,
		D3DCLEAR_ZBUFFER|
		(psDeviceFlags.test(rsClearBB)?D3DCLEAR_TARGET:0)|
		(HW.Caps.bStencil?D3DCLEAR_STENCIL:0),
		D3DCOLOR_XRGB(0,0,0),1,0
		));
}

extern void CheckPrivilegySlowdown();
#include "resourcemanager.h"
#include "LoadScreenPump.h"

// TRUE while CApplication::LoadDraw is inside its Device.End(): the srm demo recorder tells its loading frames
// from game frames (hook 6, x_ray.cpp).
BOOL g_srm_in_load_draw = FALSE;

// TRUE only while an srm host frame renders a picture that its plan does not present (srm_host_frame below).
static BOOL s_srm_no_present = FALSE;
// Likewise while the plan wants no overlays: they are drawn after every renderer, so over the demo editor.
static BOOL s_srm_no_overlays = FALSE;

void CRenderDevice::End		(void)
{
#ifndef DEDICATED_SERVER

	VERIFY	(HW.pDevice);

	if (HW.Caps.SceneMode)	overdrawEnd		();

	// 
	BOOL	pump_stamp	= FALSE;
	if (dwPrecacheFrame)
	{
		::Sound->set_master_volume	(0.f);
		dwPrecacheFrame	--;
		pump_stamp		= TRUE;
		if (!g_srm_in_load_draw)
			pApp->load_draw_internal	();
		if (0==dwPrecacheFrame)
		{
			Gamma.Update		();

			if(precache_light) precache_light->set_active	(false);
			if(precache_light) precache_light.destroy		();
			::Sound->set_master_volume						(1.f);
			// A LoadDraw during quickload can spend the last frame of the previous precache.
			// The loading shaders now belong to the active load and its upcoming precache.
			if (!pApp->IsLoading())
				pApp->destroy_loading_shaders				();
			Resources->DestroyNecessaryTextures				();
			Memory.mem_compact								();
			Msg												("* MEMORY USAGE: %d K",Memory.mem_usage()/1024);
			CheckPrivilegySlowdown							();
		}
	}

	g_bRendering		= FALSE;
	if (g_srm_demo_on || g_srm_consent_notice)	SRMDemoOnPresent(g_srm_in_load_draw ? 1 : 0);	// srm demo hook 6a: closes the 2D list of this frame
	if (g_srm_job)		SRMVbbScene	();		// srm render job: its passes and the read-back of the finished picture
	// end scene
	RCache.OnFrameEnd	();
    CHK_DX				(HW.pDevice->EndScene());
	if (g_srm_job && !s_srm_no_present)	SRMVbbPreview	();		// srm render job: its picture in the window

	HRESULT _hr		= D3D_OK;
	if				(s_srm_no_present)	++g_srm_not_presented;		// the plan of an srm host frame has no PRESENT
	else			_hr	= HW.pDevice->Present( NULL, NULL, NULL, NULL );
	if				(pump_stamp)	LoadScreenPumpNoteDraw	();	// throttle counts from the end of this Present
	if				(D3DERR_DEVICELOST==_hr)	return;			// we will handle this later
	//R_ASSERT2		(SUCCEEDED(_hr),	"Presentation failed. Driver upgrade needed?");
#endif
}


volatile u32	mt_Thread_marker		= 0x12345678;
void 			mt_Thread	(void *ptr)	{
	while (true) {
		// waiting for Device permission to execute
		Device.mt_csEnter.Enter	();

		if (Device.mt_bMustExit) {
			Device.mt_bMustExit = FALSE;				// Important!!!
			Device.mt_csEnter.Leave();					// Important!!!
			return;
		}
		// we has granted permission to execute
		mt_Thread_marker			= Device.dwFrame;
		for (u32 pit=0; pit<Device.seqParallel.size(); pit++)
			Device.seqParallel[pit]	();
		Device.seqParallel.clear_not_free	();
		Device.seqFrameMT.Process	(rp_Frame);

		// now we give control to device - signals that we are ended our work
		Device.mt_csEnter.Leave	();
		// waits for device signal to continue - to start again
		Device.mt_csLeave.Enter	();
		// returns sync signal to device
		Device.mt_csLeave.Leave	();
	}
}

#include "igame_level.h"
void CRenderDevice::PreCache	(u32 amount)
{
	if (HW.Caps.bForceGPU_REF)	amount=0;
#ifdef DEDICATED_SERVER
	amount = 0;
#endif
	// Msg			("* PCACHE: start for %d...",amount);
	dwPrecacheFrame	= dwPrecacheTotal = amount;
	if(amount && !precache_light && g_pGameLevel)
	{
		precache_light					= ::Render->light_create();
		precache_light->set_shadow		(false);
		precache_light->set_position	(vCameraPosition);
		precache_light->set_color		(255,255,255);
		precache_light->set_range		(5.0f);
		precache_light->set_active		(true);
	}
}


int g_svDedicateServerUpdateReate = 100;

static BOOL s_was_lockstep		= FALSE;		// lockstep state of the previous FrameMove

ENGINE_API xr_list<LOADING_EVENT>			g_loading_events;

// ---------------------------------------------------------------------------------------------
// Editor session frames (TASEditorHost.h). Run calls tas_editor_session_frame instead of its own
// frame code while g_tas_editor_session is set; nothing below runs outside a session.

void ProcessLoading(RP_FUNC *f);

// The precache camera sweep (unless skipped) and the matrices of the frame, as Run does them.
static void tas_ed_matrices(BOOL sweep)
{
	if (sweep && Device.dwPrecacheFrame)
	{
		float factor					= float(Device.dwPrecacheFrame)/float(Device.dwPrecacheTotal);
		float angle						= PI_MUL_2 * factor;
		Device.vCameraDirection.set		(_sin(angle),0,_cos(angle));	Device.vCameraDirection.normalize	();
		Device.vCameraTop.set			(0,1,0);
		Device.vCameraRight.crossproduct(Device.vCameraTop,Device.vCameraDirection);

		Device.mView.build_camera_dir	(Device.vCameraPosition,Device.vCameraDirection,Device.vCameraTop);
	}

	Device.mFullTransform.mul		( Device.mProject,Device.mView	);
	RCache.set_xform_view			( Device.mView				);
	RCache.set_xform_project		( Device.mProject			);
	D3DXMatrixInverse				( (D3DXMATRIX*)&Device.mInvFullTransform, 0, (D3DXMATRIX*)&Device.mFullTransform);
}

// The secondary-thread work of a frame, run inline on the main thread as lockstep frames do.
static void tas_ed_parallel()
{
	for (u32 pit=0; pit<Device.seqParallel.size(); pit++)
		Device.seqParallel[pit]			();
	Device.seqParallel.clear_not_free	();
	Device.seqFrameMT.Process			(rp_Frame);
}

// A frame that simulates nothing: the frame counter and the real-time clock move, the logical clock,
// the driven timers and the tick counter stay; the speedrun timer, replayer and trace hooks are not
// called and there is no pacing. The game module's gates return at once while g_tas_editor_hold is set.
static void FrameMoveHeld(u32 time_continual)
{
	Device.dwFrame			++;
	Device.dwTimeContinual	= time_continual;
	Device.fTimeDelta		= 0.f;
	Device.dwTimeDelta		= 0;
	TASLockstepSetAdvanced	(FALSE);

	Device.Statistic->EngineTOTAL.Begin	();
	if(!g_bLoaded)
		ProcessLoading					(rp_Frame);
	else
		Device.seqFrame.Process			(rp_Frame);
	Device.Statistic->EngineTOTAL.End	();
}

// The device camera values a render may replace, saved before the render block and put back after End().
// Shared by the TAS editor's frames, the smooth camera and the srm frame host (design 2026-12-14-srm-demos, C.3).
struct SSrmDeviceCamera
{
	Fvector	position, direction, top, right;
	Fmatrix	view, project, full, inv_full;
	float	fov, aspect;

	void save()
	{
		position = Device.vCameraPosition;	direction = Device.vCameraDirection;
		top = Device.vCameraTop;			right = Device.vCameraRight;
		view = Device.mView;				project = Device.mProject;
		full = Device.mFullTransform;		inv_full = Device.mInvFullTransform;
		fov = Device.fFOV;					aspect = Device.fASPECT;
	}
	void restore() const
	{
		Device.vCameraPosition = position;	Device.vCameraDirection = direction;
		Device.vCameraTop = top;			Device.vCameraRight = right;
		Device.mView = view;				Device.mProject = project;
		Device.mFullTransform = full;		Device.mInvFullTransform = inv_full;
		Device.fFOV = fov;					Device.fASPECT = aspect;
		RCache.set_xform_view			(view);
		RCache.set_xform_project		(project);
	}
};

// ---------------------------------------------------------------------------------------------
// tas_strafebot_smoothcam (Strafebot.h, StrafeSmoothCam.h): the render-only swap of the device camera. While the
// strafebot steers a jump the render draws from a smooth camera whose yaw is the gameplay camera yaw plus the
// tracker's offset. Gameplay reads the device camera between ApplyDevice and the render (the HUD target ray, the
// pickup frustum, the character collision radius, holder Use), so the swap is applied after every gameplay update
// of the frame and put back right after End(). Run's render block and tas_ed_render both call the pair.
// With the offset 0 (always, while the variable is off) nothing is saved, written or logged.
//
// The rotation sign. CCameraFirstEye::Update builds the direction as the k row of the transpose of
// rotation(Q), Q.rotationYawPitchRoll(roll, yaw, pitch); for that matrix the direction is
// (cos(pitch) sin(yaw), -sin(pitch), cos(pitch) cos(yaw)), so the camera yaw is atan2(dir.x, dir.z) and a larger
// yaw turns the heading the way Fmatrix::rotateY(+a).transform_dir turns a vector: (x, z) ->
// (x cos a + z sin a, -x sin a + z cos a). The yaw enters only that outer rotation about the world up axis, and
// the camera's noise and the manager's effectors are applied in the camera's own frame after it, so turning the
// whole device camera by rotateY(+offset) about the world up axis gives the camera the first eye would build for
// yaw + offset. Checked numerically against a copy of the xrCore formulas (rotationYawPitchRoll, rotation(Q),
// transpose) for yaws in (-2pi, 2.5], pitches in [-1.2, 0.7] and offsets in [-1, 2.9]: rotateY(+offset) matches
// the direction and the up vector to 1e-15, rotateY(-offset) misses by up to 1.68.
//
// Outside lockstep the secondary thread runs during the render and reads the device camera (the sound listener,
// and R2's occlusion buffer with r2_mt on): it may see the smooth camera, or a mix of both, for that frame. That is
// cosmetic; the position never changes.
static SSrmDeviceCamera		s_smoothcam_saved;
static BOOL					s_smoothcam_active	= FALSE;

// The camera yaw (CCameraFirstEye convention, see above) of a device direction, in (-pi, pi].
static float smoothcam_yaw(const Fvector& direction)
{
	return atan2f(direction.x, direction.z);
}

static void smoothcam_render_begin()
{
	const float offset		= StrafebotSmoothCamOffsetNow();
	// srm demos: the turn of this render and the smooth view as it would be with the variable on, so that a demo shows
	// either (design 2026-12-14-srm-demos, E.6a CAM TURN); hook 5 in the render block takes them.
	if (g_srm_demo_on)		SRMDemoNoteViewTurn(offset, StrafebotSmoothCamDemoOffset());
	if (offset == 0.f)		return;
	s_smoothcam_saved.save	();
	s_smoothcam_active		= TRUE;

	// The device camera turned about the world up axis through its position, the position unchanged.
	Fmatrix					R;
	R.rotateY				(offset);
	const Fvector			position	= Device.vCameraPosition;
	R.transform_dir			(Device.vCameraDirection);
	R.transform_dir			(Device.vCameraTop);
	R.transform_dir			(Device.vCameraRight);
	Device.mView.build_camera_dir	(position, Device.vCameraDirection, Device.vCameraTop);
	tas_ed_matrices			(FALSE);

	// The same turn for world-space HUD geometry placed from the gameplay camera (CHudItem):
	// T(p) * R * T(-p), that is v -> R v + (p - R p).
	Fmatrix					hud			= R;
	Fvector					turned;
	R.transform_dir			(turned, position);
	hud.c.sub				(position, turned);
	StrafebotSmoothCamPublishXform	(&hud);

	if (StrafebotSmoothCamDebugLog())
	{
		const float real	= smoothcam_yaw(s_smoothcam_saved.direction);
		const float view	= smoothcam_yaw(Device.vCameraDirection);
		Msg					("[strafebot] smoothcam frame %u yaw %.4f view %.4f offset %.4f", Device.dwFrame, real, view, offset);
	}
}

static void smoothcam_render_end()
{
	if (!s_smoothcam_active)	return;
	s_smoothcam_active			= FALSE;
	StrafebotSmoothCamPublishXform	(NULL);
	s_smoothcam_saved.restore	();
}

// Puts the host's camera into the device the way CCameraManager::ApplyDevice does, with its own far plane or that
// of the game's projection, then derives the full transform and the render back end's transforms.
// The renderers build their HUD, sun and light projections from fFOV * fASPECT again: a true vertical angle
// (fov_y_deg, SRMFrameHost.h) therefore goes into fFOV as the value whose product with the aspect is that angle.
static void srm_apply_camera(const SSrmRenderCamera& camera)
{
	// build_projection: _33 = f/(f-n), _43 = -n*f/(f-n)
	const float	q			= Device.mProject._33;
	float		far_plane	= 1000.f;
	if (camera.far_plane > 0.f)
		far_plane				= camera.far_plane;
	else if (q > 1.f + EPS_S)
	{
		const float near_plane	= -Device.mProject._43 / q;
		far_plane				= q * near_plane / (q - 1.f);
	}

	Device.mView.build_camera_dir	(camera.position, camera.direction, camera.top);
	Device.vCameraPosition.set		(camera.position);
	Device.vCameraDirection.set		(camera.direction);
	Device.vCameraTop.set			(camera.top);
	Device.vCameraRight.set			(camera.right);
	Device.fFOV						= camera.fov_y_deg > 0.f ? camera.fov_y_deg/camera.aspect : camera.fov_deg;
	Device.fASPECT					= camera.aspect;
	Device.mProject.build_projection(deg2rad(Device.fFOV*camera.aspect), camera.aspect, VIEWPORT_NEAR, far_plane);
	// The picture moves right and down by the jitter: _31 and _32 are multiplied by the depth, so every point does.
	Device.mProject._31				+= 2.f * camera.jitter_x / float(Device.dwWidth);
	Device.mProject._32				-= 2.f * camera.jitter_y / float(Device.dwHeight);
	tas_ed_matrices					(FALSE);
}

ENGINE_API BOOL TASEditorPrecacheLightAlive()
{
	return precache_light ? TRUE : FALSE;
}

ENGINE_API void TASEditorEndPrecacheVisuals()
{
	if (precache_light)	precache_light->set_active	(false);
	if (precache_light)	precache_light.destroy		();
	pApp->destroy_loading_shaders	();
	if (!Device.dwPrecacheFrame)
		::Sound->set_master_volume	(1.f);
}

ENGINE_API void TASEditorEndPrecache()
{
	if (!Device.dwPrecacheFrame)
		return;
	// The end block of CRenderDevice::End, run now with the counter set to 0.
	Device.dwPrecacheFrame			= 0;
	Device.Gamma.Update				();
	if (precache_light)	precache_light->set_active	(false);
	if (precache_light)	precache_light.destroy		();
	::Sound->set_master_volume		(1.f);
	pApp->destroy_loading_shaders	();
	Device.Resources->DestroyNecessaryTextures	();
	Memory.mem_compact				();
	Msg								("* MEMORY USAGE: %d K",Memory.mem_usage()/1024);
	CheckPrivilegySlowdown			();
}

// The registered host while a session is set, read again before every call: a host may be removed
// inside the iteration (a console command, a deferred event, its own PlanFrame).
static ITASEditorHost* tas_ed_host()
{
	return g_tas_editor_session ? TASEditorGetHost() : NULL;
}

// The render block of a frame, from the render timer to End(): one copy, called by Run, by the TAS editor's
// frames (tas_ed_render) and by the srm frame host (design 2026-12-14-srm-demos, C.3). The caller puts the
// camera to render into the device first (the smooth camera, a host's camera) and puts it back afterwards.
static void device_render_block()
{
	Device.Statistic->RenderTOTAL_Real.FrameStart	();
	Device.Statistic->RenderTOTAL_Real.Begin		();
	if (Device.b_is_Active || g_srm_run_inactive)	{
		if (g_srm_demo_on)	SRMDemoOnRenderCamera();	// srm demo hook 5: the camera rendered next
		if (Device.Begin())				{
			Device.seqRender.Process				(rp_Render);
			if (!s_srm_no_overlays && (psDeviceFlags.test(rsCameraPos) || psDeviceFlags.test(rsStatistic) || Device.Statistic->errors.size() || SpeedometerEnabled() || SpeedrunTimerEnabled() || TASTraceActive() || TASStartCheckHudActive()))
				Device.Statistic->Show				();
			// rs_stats acts in the frames of an srm host too, never in a film: the statistics without the live overlays.
			else if (s_srm_no_overlays && psDeviceFlags.test(rsStatistic) && !g_srm_job)
			{
				g_srm_overlays_covered				|= SRM_COVER_STATS;
				Device.Statistic->Show				();
				g_srm_overlays_covered				&= ~SRM_COVER_STATS;
			}
			Device.End								();
		}
	}
	Device.Statistic->RenderTOTAL_Real.End			();
	Device.Statistic->RenderTOTAL_Real.FrameEnd		();
	Device.Statistic->RenderTOTAL.accum	= Device.Statistic->RenderTOTAL_Real.accum;
}

// The render block with the TAS editor's camera. On hold frames and while the world is frozen ::Random is
// shielded: a render draws from it, and those draws must not reach the simulation.
static void tas_ed_render(BOOL shield_random)
{
	const CRandom		saved_random	= ::Random;
	SSrmDeviceCamera	saved_camera;
	saved_camera.save	();
	STASEdRenderCamera	camera;
	camera.fov_y_deg	= camera.far_plane = camera.jitter_x = camera.jitter_y = 0.f;	// a host sets the fields of the TAS camera only
	ITASEditorHost*		host			= tas_ed_host();
	if (host && host->RenderCamera(camera))
		srm_apply_camera				(camera);
	else
		smoothcam_render_begin			();		// first-person view: the smooth camera of tas_strafebot_smoothcam

	device_render_block		();

	smoothcam_render_end	();
	saved_camera.restore	();
	if (shield_random)
		::Random			= saved_random;
	host					= tas_ed_host();
	if (host)
		host->AfterRender	();
}

static void tas_editor_session_frame(u32 time_continual)
{
	ITASEditorHost*	host	= tas_ed_host();
	ETASEdFramePlan	plan	= host ? host->PlanFrame() : eTASEdPass;

	// While the precache counts down a batch is a Pass frame (spec F1): its countdown is per render, and a
	// batch would let it no longer follow the tick. A hold frame stays a hold: the world stands still (a
	// session that stands at the tick 0 of an early start, in the middle of the precache, must not run
	// ticks), and its render does not count the precache down, so that the countdown still follows the
	// tick when the ticks go on. A batch is a hold while the device is paused or the application inactive
	// (no tick would advance).
	// A batch of ticks the editor drives that the precache turns into a Pass frame stays unpaced (spec F2).
	const BOOL driven_pass	= Device.dwPrecacheFrame > 0 && eTASEdTicks == plan;
	if (Device.dwPrecacheFrame > 0 && eTASEdHold != plan)
		plan				= eTASEdPass;
	// A pending answer to the change-level box lets the tick loop run on a paused game: the frame-top hook
	// below unpauses it (the editor's mirror of the box pauses the device as the true box does).
	if (eTASEdTicks == plan && (!Device.b_is_Active || (Device.Paused() && !TASLevelChangePending())))
		plan				= eTASEdHold;

	if (eTASEdHold == plan)
	{
		g_tas_editor_hold	= TRUE;
		FrameMoveHeld		(time_continual);
		tas_ed_matrices		(FALSE);
		tas_ed_parallel		();
		g_tas_editor_hold	= FALSE;
		// The render of a hold frame draws the scene, not the precache, and leaves its countdown alone.
		const u32 precache	= Device.dwPrecacheFrame;
		Device.dwPrecacheFrame	= 0;
		tas_ed_render		(TRUE);
		Device.dwPrecacheFrame	= precache;
		return;
	}

	if (eTASEdTicks == plan)
	{
		g_tas_editor_tick	= TRUE;
		for (;;)
		{
			TASReplayerBeforeFrame	();
			Device.FrameMove	();
			tas_ed_matrices		(TRUE);
			tas_ed_parallel		();
			host				= tas_ed_host();
			const BOOL more		= host ? host->AfterTick() : FALSE;
			if (!more || !TASLockstepAdvancedThisFrame() || !TASLockstepActive() || g_loading_events.size())
				break;
		}
		g_tas_editor_tick	= FALSE;
		tas_ed_render		(g_tas_world_frozen);
		return;
	}

	// Pass: the frame Run makes outside a session.
	g_tas_editor_tick		= driven_pass;
	TASReplayerBeforeFrame	();
	Device.FrameMove		();
	g_tas_editor_tick		= FALSE;
	const BOOL lockstep_frame	= TASLockstepActive();
	tas_ed_matrices			(TRUE);
	if (lockstep_frame)
	{
		tas_ed_parallel		();
		host				= tas_ed_host();
		if (host)	host->AfterTick	();
		tas_ed_render		(g_tas_world_frozen);
		return;
	}
	// Outside lockstep the secondary thread runs the parallel work during the render, as in Run.
	Device.mt_csLeave.Enter	();
	Device.mt_csEnter.Leave	();
	Sleep					(0);
	tas_ed_render			(g_tas_world_frozen);
	Device.mt_csEnter.Enter	();
	Device.mt_csLeave.Leave	();
	if (Device.dwFrame!=mt_Thread_marker)
		tas_ed_parallel		();
	host					= tas_ed_host();
	if (host)	host->AfterTick	();
}

// ---------------------------------------------------------------------------------------------
// The host frame of the srm demo player and the render job (srm_demo/SRMFrameHost.h, design 2026-12-14-srm-demos,
// G.3). Run calls srm_host_frame instead of its own frame code while g_srm_frame_host is set.

static BOOL		s_srm_clock_pinned	= FALSE;	// host frames drove the timers: Run gives them back after the host is gone

// How far a render job took dwTimeContinual ahead of real time, in ms: a job can be faster than its film. Everything that
// gives this clock real time again adds it, because the menu, the videos and the cursor subtract an earlier value from
// it without a sign. 0 until such a job ran. (g_srm_ although it is static: the hook manifest finds its lines by that.)
static u32		g_srm_continual_lead	= 0;

// The clock fields of the device that the show window replaces.
struct SSrmDeviceClock
{
	float	time_delta, time_global;
	u32		dt, global, continual;

	void save()
	{
		time_delta = Device.fTimeDelta;		time_global = Device.fTimeGlobal;
		dt = Device.dwTimeDelta;			global = Device.dwTimeGlobal;		continual = Device.dwTimeContinual;
	}
	void restore() const
	{
		Device.fTimeDelta = time_delta;		Device.fTimeGlobal = time_global;
		Device.dwTimeDelta = dt;			Device.dwTimeGlobal = global;		Device.dwTimeContinual = continual;
	}
};

// Hands the driven timers back to real time, as FrameMove does when lockstep ends: they run on from the last host
// frame. A loading frame may have done it before; a timer that is not driven stays as it is.
static void srm_host_unpin(CTimer_paused& timer, CTimer_paused& timer_global)
{
	s_srm_clock_pinned		= FALSE;
	if (timer_global.IsDriven())	timer_global.Undrive	();
	if (timer.IsDriven())			timer.Undrive			();
	timer.Start				();
}

// One iteration of Run for the host. The host may be removed or replaced inside any of its calls and by a console
// command or an event of the frame phase, so g_srm_frame_host is compared before every later call.
// The timers are private to the device, so Run passes them.
static void srm_host_frame(CTimer_paused& timer, CTimer_paused& timer_global, u32 time_continual)
{
	ISrmFrameHost* const	host	= g_srm_frame_host;

	// The first host frame, and the first one after loading frames (they give the timers back): the device clock
	// follows the timer once, so that driving it cannot set it back by the length of the load. Only forward: with
	// rs_constant_fps the device clock never looks at the timer and can be ahead of it.
	if (!timer_global.IsDriven())
	{
		const u32 now		= timer_global.GetElapsed_ms();
		if (now > Device.dwTimeGlobal)
		{
			Device.dwTimeGlobal	= now;
			Device.fTimeGlobal	= float(double(now) * 0.001);
		}
	}
	if (g_srm_demo_on)	SRMDemoOnHostFrame();	// srm demo hook 40: the writer's answers, which hooks 2 and 3 fetch elsewhere

	SSrmFramePlan			plan;
	ZeroMemory				(&plan, sizeof(plan));
	host->PlanFrame			(plan);
	if (g_srm_frame_host != host)	return;

	// The frame phase on the engine clock. As everywhere in the engine the clock stands while the game is paused.
	const u32	step		= _min(plan.engine_dt_ms, u32(100));
	const u32	engine_dt	= Device.Paused() ? 0 : step;
	if (!(plan.flags & SRM_FRAME_STAND))
		Device.dwFrame		++;
	Device.dwTimeDelta		= engine_dt;
	Device.dwTimeGlobal		+= engine_dt;
	Device.fTimeDelta		= float(engine_dt) * 0.001f;
	Device.fTimeGlobal		= float(double(Device.dwTimeGlobal) * 0.001);
	// A job derives this clock from its output frames as well: engine_dt_ms is the integer step of them (I.4).
	if (plan.flags & SRM_FRAME_JOB)
	{
		Device.dwTimeContinual		+= step;
		if (Device.dwTimeContinual > time_continual)	g_srm_continual_lead	+= Device.dwTimeContinual - time_continual;
	}
	else							Device.dwTimeContinual	= time_continual;
	const u64	ticks		= tas_ms_to_ticks(Device.dwTimeGlobal, CPU::qpc_freq);
	timer_global.Drive		(ticks);
	timer.Drive				(ticks);
	s_srm_clock_pinned		= TRUE;

	Device.Statistic->EngineTOTAL.Begin	();
	if(!g_bLoaded)
		ProcessLoading					(rp_Frame);
	else
		Device.seqFrame.Process			(rp_Frame);
	Device.Statistic->EngineTOTAL.End	();
	tas_ed_matrices			(FALSE);		// of the frame phase's camera: they are put back after the render

	SSrmRenderCamera		camera;
	ZeroMemory				(&camera, sizeof(camera));
	if (g_srm_frame_host != host || !host->BeginShow(camera) || g_srm_frame_host != host)
	{
		// Nothing to render. The secondary-thread work of the frame phase still has to run.
		tas_ed_parallel		();
		return;
	}

	// The show window: clocks, camera, environment and render at the shown instant.
	SSrmDeviceClock			saved_clock;
	SSrmDeviceCamera		saved_camera;
	saved_clock.save		();
	saved_camera.save		();
	const CRandom			saved_random	= ::Random;
	g_srm_frame_plan		= &plan;

	const u64	show_us		= plan.show_global_us > 0 ? u64(plan.show_global_us) : 0;
	const float	show_dt		= clampr(plan.show_dt, 0.f, 0.1f);
	Device.dwTimeGlobal		= u32(show_us / 1000);
	// Whole seconds and the rest are converted apart: both are exact enough at 24 bits of precision.
	Device.fTimeGlobal		= float(u32(show_us / 1000000)) + float(u32(show_us % 1000000)) * 0.000001f;
	Device.dwTimeContinual	= plan.show_continual_ms;
	Device.fTimeDelta		= show_dt;
	Device.dwTimeDelta		= u32(iFloor(show_dt * 1000.f + 0.5f));
	if (camera.aspect > 0.f)
		srm_apply_camera	(camera);			// else the game's camera stays: an aspect of 0 gives no finite projection
	tas_ed_parallel			();
	if (plan.flags & SRM_FRAME_SEED_RANDOM)
		::Random.seed		(s32(plan.random_seed));
	if (plan.flags & SRM_FRAME_WORLD)
		g_pGamePersistent->Environment().OnFrame	();
	s_srm_no_present		= !(plan.flags & SRM_FRAME_PRESENT);
	s_srm_no_overlays		= (plan.flags & SRM_FRAME_NO_OVERLAYS) != 0;
	device_render_block		();
	s_srm_no_present		= FALSE;
	s_srm_no_overlays		= FALSE;

	if (plan.flags & SRM_FRAME_SEED_RANDOM)
		::Random			= saved_random;		// the seed is the render's only
	g_srm_frame_plan		= NULL;
	saved_camera.restore	();
	saved_clock.restore		();

	if (g_srm_frame_host == host)
		host->AfterRender	();
}

void CRenderDevice::Run			()
{
//	DUMP_PHASE;
	g_bLoaded		= FALSE;
	MSG				msg;
    BOOL			bGotMsg;
	Log				("Starting engine...");
	thread_name		("X-RAY Primary thread");

	// Startup timers and calculate timer delta
	dwTimeGlobal				= 0;
	Timer_MM_Delta				= 0;
	{
		u32 time_mm			= timeGetTime	();
		while (timeGetTime()==time_mm);			// wait for next tick
		u32 time_system		= timeGetTime	();
		u32 time_local		= TimerAsync	();
		Timer_MM_Delta		= time_system-time_local;
	}

	// Start all threads
//	InitializeCriticalSection	(&mt_csEnter);
//	InitializeCriticalSection	(&mt_csLeave);
	mt_csEnter.Enter			();
	mt_bMustExit				= FALSE;
	thread_spawn				(mt_Thread,"X-RAY Secondary thread",0,0);

	// Message cycle
    PeekMessage					( &msg, NULL, 0U, 0U, PM_NOREMOVE );

	seqAppStart.Process			(rp_AppStart);

	CHK_DX(HW.pDevice->Clear(0,0,D3DCLEAR_TARGET,D3DCOLOR_XRGB(0,0,0),1,0));

	while( WM_QUIT != msg.message  )
    {
        bGotMsg = PeekMessage( &msg, NULL, 0U, 0U, PM_REMOVE );
        if( bGotMsg )
        {
              TranslateMessage	( &msg );
              DispatchMessage	( &msg );
         }
        else
        {
			if (b_is_Ready) {

#ifdef DEDICATED_SERVER
				u32 FrameStartTime = TimerGlobal.GetElapsed_ms();
#endif
				if (psDeviceFlags.test(rsStatistic))	g_bEnableStatGather	= TRUE;
				else									g_bEnableStatGather	= FALSE;
				if (s_srm_clock_pinned && !g_srm_frame_host)	srm_host_unpin	(Timer, TimerGlobal);	// srm demo player: its host is gone
				if(g_loading_events.size()){
					if (TimerGlobal.IsDriven())	{
						// loading frames skip FrameMove: give the timers back to real time,
						// unless the load holds the clock (TASLoadClock.h: only with the replayer on)
						if (!TASLoadClockHeld())	{
							TimerGlobal.Undrive		();
							Timer.Undrive			();
							Timer.Start				();
						}
						s_was_lockstep			= FALSE;
					}
					if (g_srm_demo_on)	SRMDemoOnLoadStep();	// srm demo hook 2: one LOADSTEP per loading iteration
					if( g_loading_events.front()() )
						g_loading_events.pop_front();
					pApp->LoadDraw				();
					continue;
				}else if (g_srm_frame_host)	{
					// The srm demo player or render job makes this frame (srm_demo/SRMFrameHost.h). The demo has ended the
					// game: a replayer program, or the input block and the lockstep of a load, has no level left to play in.
					if (TASReplayerIsRunning() || g_tas_block_real_input)	{
						if (TASReplayerIsRunning())	Msg	("[tas_replayer] the program stops: an srm demo has the frames");
						TASReplayerStop				();
					}
					srm_host_frame				(Timer, TimerGlobal, TimerMM.GetElapsed_ms() + g_srm_continual_lead);
					if (!b_is_Active && !g_srm_run_inactive)	Sleep	(1);
					continue;
				}else if (g_tas_editor_session)	{
					// The editor host decides what this iteration is (TASEditorHost.h).
					tas_editor_session_frame		(TimerMM.GetElapsed_ms() + g_srm_continual_lead);
					if (!b_is_Active)	Sleep	(1);
					continue;
				}else {
					// The replayer's answer to the change-level box lands before the frame's tick.
					TASReplayerBeforeFrame			( );
					FrameMove						( );
				}

				const BOOL lockstep_frame			= TASLockstepActive();

				// Precache. The editor session's frames repeat this frame body (tas_ed_matrices, tas_ed_parallel,
				// tas_ed_render above): a change here belongs there too.
				if (dwPrecacheFrame)
				{
					float factor					= float(dwPrecacheFrame)/float(dwPrecacheTotal);
					float angle						= PI_MUL_2 * factor;
					vCameraDirection.set			(_sin(angle),0,_cos(angle));	vCameraDirection.normalize	();
					vCameraTop.set					(0,1,0);
					vCameraRight.crossproduct		(vCameraTop,vCameraDirection);

					mView.build_camera_dir			(vCameraPosition,vCameraDirection,vCameraTop);
				}

				// Matrices
				mFullTransform.mul			( mProject,mView	);
				RCache.set_xform_view		( mView				);
				RCache.set_xform_project	( mProject			);
				D3DXMatrixInverse			( (D3DXMATRIX*)&mInvFullTransform, 0, (D3DXMATRIX*)&mFullTransform);
				// srm demo hook 4, the sample point: the frame's matrices are made and the secondary thread is parked
				if (g_srm_demo_on)			SRMDemoOnSamplePoint();

				if (lockstep_frame)					{
					// Lockstep: run the secondary-thread work inline, in a fixed order
					for (u32 pit=0; pit<Device.seqParallel.size(); pit++)
						Device.seqParallel[pit]			();
					Device.seqParallel.clear_not_free	();
					seqFrameMT.Process					(rp_Frame);
				}

				// *** Resume threads
				// Capture end point - thread must run only ONE cycle
				// Release start point - allow thread to run
				if (!lockstep_frame)		{
					mt_csLeave.Enter		();
					mt_csEnter.Leave		();
					Sleep					(0);
				}

#ifndef DEDICATED_SERVER
				// The smooth camera of tas_strafebot_smoothcam, after every gameplay update of the frame
				// (tas_ed_render does the same).
				smoothcam_render_begin					();
				device_render_block						();
				smoothcam_render_end					();
#endif
				// *** Suspend threads
				// Capture startup point
				// Release end point - allow thread to wait for startup point
				if (!lockstep_frame)					{
					mt_csEnter.Enter					();
					mt_csLeave.Leave					();
				}

				// Ensure, that second thread gets chance to execute anyway
				if (!lockstep_frame && dwFrame!=mt_Thread_marker)	{
					for (u32 pit=0; pit<Device.seqParallel.size(); pit++)
						Device.seqParallel[pit]			();
					Device.seqParallel.clear_not_free	();
					seqFrameMT.Process					(rp_Frame);
				}
#ifdef DEDICATED_SERVER
				u32 FrameEndTime = TimerGlobal.GetElapsed_ms();
				u32 FrameTime = (FrameEndTime - FrameStartTime);
				/*
				string1024 FPS_str = "";
				string64 tmp;
				strcat(FPS_str, "FPS Real - ");
				if (dwTimeDelta != 0)
					strcat(FPS_str, ltoa(1000/dwTimeDelta, tmp, 10));
				else
					strcat(FPS_str, "~~~");

				strcat(FPS_str, ", FPS Proj - ");
				if (FrameTime != 0)
					strcat(FPS_str, ltoa(1000/FrameTime, tmp, 10));
				else
					strcat(FPS_str, "~~~");
				
*/
				u32 DSUpdateDelta = 1000/g_svDedicateServerUpdateReate;
				if (FrameTime < DSUpdateDelta)
				{
					Sleep(DSUpdateDelta - FrameTime);
//					Msg("sleep for %d", DSUpdateDelta - FrameTime);
//					strcat(FPS_str, ", sleeped for ");
//					strcat(FPS_str, ltoa(DSUpdateDelta - FrameTime, tmp, 10));
				}

//				Msg(FPS_str);
#endif

			} else {
				Sleep		(100);
			}
			if (!b_is_Active)	Sleep	(1);
        }
    }
	seqAppEnd.Process		(rp_AppEnd);

	// Stop Balance-Thread
	mt_bMustExit			= TRUE;
	mt_csEnter.Leave		();
	while (mt_bMustExit)	Sleep(0);

	// A precache that still counts when the frame loop ends keeps its light: any quit while a precache
	// light is alive (within the countdown after a load, a device reset or a demo's start), which an
	// editor session reaches when it leaves a level it is booting (Leave now during a live run's boot)
	// and the game quits at once. The light would outlive the renderer, and
	// the destructor of precache_light at the process's exit would delete it through the unloaded
	// renderer: an access violation, std::terminate and exit code -1 after a complete log. It is given
	// back here, while the renderer and the spatial database still exist; an ordinary quit has no
	// light left and runs nothing here.
	if (precache_light)	precache_light->set_active	(false);
	if (precache_light)	precache_light.destroy		();
//	DeleteCriticalSection	(&mt_csEnter);
//	DeleteCriticalSection	(&mt_csLeave);
}

void ProcessLoading(RP_FUNC *f);
void CRenderDevice::FrameMove()
{
	dwFrame			++;

	dwTimeContinual	= TimerMM.GetElapsed_ms	() + g_srm_continual_lead;

	const BOOL lockstep			= TASLockstepActive();
	// The first FrameMove after a load that held the clock (TASLoadClock.h: only with the replayer on).
	const BOOL load_held		= TASLoadClockHeld();
	if (s_was_lockstep && !lockstep)	{
		// leaving lockstep: hand the timers back to real time
		TimerGlobal.Undrive		();
		Timer.Undrive			();
		Timer.Start				();
	} else if (load_held && !lockstep)	{
		// the held load ends outside lockstep: the timers run on in real time from the held clock
		TimerGlobal.Undrive		();
		if (Timer.IsDriven())	Timer.Undrive	();
		Timer.Start				();
	}

	if (lockstep && !s_was_lockstep)	{
		SRMDemoNoteFeature	(SRMD_FEATURE_LOCKSTEP, 0);	// a demo says that lockstep ran (design 2026-12-14-srm-demos, R7)
		// entering lockstep: resync the logical clock to the real-time global timer first.
		// After a load FrameMove was skipped, so dwTimeGlobal is stale while TimerGlobal ran;
		// driving from the stale value would move every timer backwards by the load time.
		// For a legacy->lockstep switch this is what the legacy branch would do this frame.
		const u32 old_time_global	=	dwTimeGlobal;
		dwTimeGlobal	=	TimerGlobal.GetElapsed_ms();
		fTimeGlobal		=	float(double(dwTimeGlobal) * 0.001);
		// ticks count from the moment lockstep turns on
		g_tas_tick		=	0;
		// The clock jumped without game ticks (at lockstep entry: the length of a load, or the
		// time since the last driven frame): the level moves its game-time anchors by the same
		// amount, so that game time does not jump with it.
		// The global timer is driven to the new clock first: the handlers read it (the network
		// client's server time, the anchors of the client's game time) and must read the new clock
		// exactly, not the real time that runs on until the timers are driven below.
		// After a load that held the clock the jump is 0 (the held timer reads the held clock): the
		// handlers still run, so that the client's game time is put into its relation as before.
		if (g_pGameLevel && (dwTimeGlobal != old_time_global || load_held))	{
			TimerGlobal.Drive				(tas_ms_to_ticks(dwTimeGlobal, CPU::qpc_freq));
			g_pGameLevel->tas_on_clock_jump	(old_time_global, dwTimeGlobal);
		}
	}

	// The step this frame used, for the srm demo recorder's FRAME record (hook 3): the engine's own measured value.
	float	srm_measured	= 0.f;
	u32		srm_branch		= 0;
	if (lockstep)	{
		if (Paused())	{
			fTimeDelta		=	0.f;
			dwTimeDelta		=	0;
			TASLockstepSetAdvanced	(FALSE);
		} else {
			fTimeDelta		=	TASLockstepTickSeconds();
			dwTimeDelta		=	TASLockstepTickMs();
			dwTimeGlobal	+=	dwTimeDelta;
			fTimeGlobal		=	float(double(dwTimeGlobal) * 0.001);
			++g_tas_tick;
			TASLockstepSetAdvanced	(TRUE);
			// the tick counted from the load and the generators' seeds (TASLoadClock.h: only with the replayer on)
			TASLoadClockOnTick		();
		}
		const u64 ticks		=	tas_ms_to_ticks(dwTimeGlobal, CPU::qpc_freq);
		TimerGlobal.Drive	(ticks);
		Timer.Drive			(ticks);
		srm_measured		=	fTimeDelta;
		srm_branch			=	2;
	} else if (psDeviceFlags.test(rsConstantFPS))	{
		TASLockstepSetAdvanced	(FALSE);
		// 20ms = 50fps
		fTimeDelta		=	0.020f;			
		fTimeGlobal		+=	0.020f;
		dwTimeDelta		=	20;
		dwTimeGlobal	+=	20;
		srm_measured	=	0.020f;
		srm_branch		=	1;
	} else {
		TASLockstepSetAdvanced	(FALSE);
		// Timer
		float fPreviousFrameTime = Timer.GetElapsed_sec(); Timer.Start();	// previous frame
		srm_measured	= fPreviousFrameTime;
		fTimeDelta = 0.1f * fTimeDelta + 0.9f*fPreviousFrameTime;			// smooth random system activity - worst case ~7% error
		if (fTimeDelta>.1f) fTimeDelta=.1f;									// limit to 15fps minimum

		if(Paused())		fTimeDelta = 0.0f;

//		u64	qTime		= TimerGlobal.GetElapsed_clk();
		fTimeGlobal		= TimerGlobal.GetElapsed_sec(); //float(qTime)*CPU::cycles2seconds;
		u32	_old_global	= dwTimeGlobal;
		dwTimeGlobal	= TimerGlobal.GetElapsed_ms	();	//u32((qTime*u64(1000))/CPU::cycles_per_second);
		dwTimeDelta		= dwTimeGlobal-_old_global;
	}
	if (load_held)
		TASLoadClockRelease	();
	s_was_lockstep	= lockstep;
	SrmPureLook					();	// what was on for the whole frame before is still on, so the recorder can ask for its name
	if (g_srm_demo_on)	SRMDemoOnFrameMove(srm_measured, srm_branch);	// srm demo hook 3: FRAME record of this frame
	// A reload due from this frame credits no IGT for the stretch ending here (plan 2026-11-30-level-reload-timing, R6).
	TASReplayerBeforeTimerFrame	();
	if (!g_srm_frame_host)	SpeedrunTimerOnFrame	();	// the timer would take a demo level for a run (design 2026-12-14-srm-demos, G.2)
	TASReplayerOnFrame			();
	TASTraceOnFrame				();
	if (g_tas_event_tick_cb)	g_tas_event_tick_cb();	// tas_event_log only (xrGame TasEventLog.cpp)
	SrmPureFrame				();

	// Frame move
	Statistic->EngineTOTAL.Begin	();
	if(!g_bLoaded) 
		ProcessLoading				(rp_Frame);
	else
		seqFrame.Process			(rp_Frame);
	Statistic->EngineTOTAL.End	();

	// The ticks of an editor batch are not paced: the editor sets its own pace.
	if (!g_tas_editor_tick)
		TASLockstepPace			();
}

void ProcessLoading				(RP_FUNC *f)
{
	Device.seqFrame.Process				(rp_Frame);
	g_bLoaded							= TRUE;
}

ENGINE_API BOOL bShowPauseString = TRUE;

void CRenderDevice::Pause(BOOL bOn, BOOL bTimer, BOOL bSound, LPCSTR reason)
{
	static int snd_emitters_ = -1;
	if (g_bBenchmark)	return;
	if (g_srm_demo_on)	SRMDemoOnPause(bOn, bTimer, bSound, reason);	// srm demo hook 7
#ifdef DEBUG
	Msg("pause [%s] timer=[%s] sound=[%s] reason=%s",bOn?"ON":"OFF", bTimer?"ON":"OFF", bSound?"ON":"OFF", reason);
#endif // DEBUG
	if(bOn)
	{
		if(!Paused())						
			bShowPauseString				= TRUE;

		if(bTimer)
			g_pauseMngr.Pause				(TRUE);
	
		if(bSound){
			snd_emitters_ =					::Sound->pause_emitters(true);
#ifdef DEBUG
			Log("snd_emitters_[true]",snd_emitters_);
#endif // DEBUG
		}
	}else
	{
		if(bTimer)
			g_pauseMngr.Pause				(FALSE);
		
		if(bSound)
		{
			if(snd_emitters_>0) //avoid crash
			{
				snd_emitters_ =				::Sound->pause_emitters(false);
#ifdef DEBUG
				Log("snd_emitters_[false]",snd_emitters_);
#endif // DEBUG
			}else {
#ifdef DEBUG
				Log("Sound->pause_emitters underflow");
#endif // DEBUG
			}
		}
	}
}

BOOL CRenderDevice::Paused()
{
	return g_pauseMngr.Paused();
};

void CRenderDevice::OnWM_Activate(WPARAM wParam, LPARAM lParam)
{
	u16 fActive						= LOWORD(wParam);
	BOOL fMinimized					= (BOOL) HIWORD(wParam);
	BOOL bActive					= ((fActive!=WA_INACTIVE) && (!fMinimized))?TRUE:FALSE;
	// Unattended tests run without focus: with tas_run_inactive the window counts as active anyway.
	// A render job goes on in the background with input, pause and sound as they are.
	if (g_tas_run_inactive || g_srm_run_inactive)	bActive = TRUE;

	if (bActive!=Device.b_is_Active)
	{
		Device.b_is_Active				= bActive;
		if (g_srm_demo_on)				SRMDemoOnFocus(bActive);	// srm demo hook 8

		if (Device.b_is_Active)	
		{
			Device.seqAppActivate.Process(rp_AppActivate);
#ifndef DEDICATED_SERVER
				ShowCursor			(FALSE);
#endif
		}else	
		{
			Device.seqAppDeactivate.Process(rp_AppDeactivate);
			ShowCursor				(TRUE);
		}
	}
}