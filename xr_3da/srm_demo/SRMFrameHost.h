#pragma once
#include "SrmEffectors.h"

// The neutral frame host of the srm demo player and the render job (design
// C.3, C.7.13, G.3). Engine header: include it after the engine's stdafx.h. TAS code may include it (TASEditorHost.h
// names the camera STASEdRenderCamera); no srm file includes a TAS header.
//
// While a host is set, CRenderDevice::Run makes its iterations with srm_host_frame (device.cpp) instead of its own
// frame code; loading events go first. One host frame:
//   PlanFrame, frame phase (input, console, the level's OnFrame) on the engine clock, BeginShow, show window (clocks,
//   camera, secondary-thread work, environment and render at the shown instant, then everything is put back),
//   AfterRender.
// The speedrun timer does not run meanwhile, nor do the per-frame hooks of FrameMove. Main thread only.

// fov_y_deg above 0: the true vertical angle, used in place of the engine's fov_deg x aspect (H.6). TAS code leaves it 0.
// aspect is the engine's: height / width.
// far_plane above 0 is used as it is; 0 keeps the far plane of the projection that the frame phase left in the device.
// jitter_x, jitter_y: shift of the picture in pixels, 0 none (the sub-pixel samples of a render job). TAS code leaves all
// three 0, as it leaves fov_y_deg.
struct SSrmRenderCamera { Fvector position, direction, top, right; float fov_deg, aspect; float fov_y_deg; float far_plane;
						  float jitter_x, jitter_y; };

enum	// SSrmFramePlan::flags
{
	SRM_FRAME_WORLD				= 1,	// the shown instant has a world: the environment is updated in the show window
	SRM_FRAME_PRESENT			= 2,	// the picture goes to the window; without it End() skips Present
	SRM_FRAME_SEED_RANDOM		= 4,	// ::Random starts the render from random_seed and is put back after it
	SRM_FRAME_JOB				= 8,	// a render job: dwTimeContinual of the frame phase advances by engine_dt_ms too
	SRM_FRAME_SUBFRAME_FIRST	= 16,	// first sub-frame of an output frame (for the passes of the job)
	SRM_FRAME_NO_OVERLAYS		= 32,	// no timer, speedometer, position, statistics or red text over the picture
	SRM_FRAME_STAND				= 64,	// a job waits and shows nothing: dwFrame stands, because grass and occlusion count it
	SRM_FRAME_FX_BYPASS			= 128	// compare the original in preview without unloading the ray scene
};

struct SSrmFramePlan {
	u32   engine_dt_ms;          // advance of the engine's own clock, 0..100; never negative. It stands while the game is paused
	s64   show_global_us;        // recorded engine time g(t) at the shown demo time
	u32   show_continual_ms;     // demo time in ms (drives sequence and video textures)
	float show_dt;               // seconds since the previously shown instant, 0..0.1
	float post_dt;               // step of bloom and exposure: film frame time / sub-frame count (I.3)
	u32   flags;                 // SRM_FRAME_*
	u32   random_seed;
	srmd::SEffectors effectors;	// immutable project snapshot for this world picture only
	u32   effectorsCut;
	u32   effectorsSubframe;     // index inside the output frame of a job, 0 in a preview and a warmup
};

// The game's demo post passes own default-pool resources. Release them before
// Reset. A failed world pass invalidates that picture of an export.
ENGINE_API extern void (*g_srm_effectors_reset)();
// Set only while rendering a demo level. Called before R2 forward geometry,
// when the diffuse/gloss and light buffers still contain the current picture.
ENGINE_API extern void (*g_srm_effectors_opaque)(IDirect3DSurface9*, IDirect3DTexture9*, IDirect3DTexture9*);
ENGINE_API extern char g_srm_effectors_error[256];

struct ISrmFrameHost {
	virtual void PlanFrame  (SSrmFramePlan& plan) = 0;           // plan comes zeroed
	// FALSE: render nothing in this iteration. camera comes zeroed; with TRUE every field but fov_y_deg, far_plane and the
	// jitter has to be filled with finite values, the four vectors as an orthonormal frame. An aspect that is not above 0 keeps the game's camera.
	virtual BOOL BeginShow  (SSrmRenderCamera& camera) = 0;
	virtual void AfterRender() = 0;                              // clocks and camera are the engine's again; not called after FALSE
protected: ~ISrmFrameHost() {}
};

// Any call of the host may remove or replace it; the rest of that iteration then leaves the old host alone.
// Two duties of whoever sets a host:
//  - hold the exclusive owner (SRMDemoExclusiveSet, SRMDemoFacts.h) first. It ends a running take; a take that stayed
//    open would get no FRAME and no samples from host frames, but the host's cameras as the player's.
//  - keep the host set as long as a demo level exists: one FrameMove with a ready level starts an armed timer.
ENGINE_API void                  SRMFrameHostSet(ISrmFrameHost* host_or_null);
ENGINE_API extern ISrmFrameHost* g_srm_frame_host;
ENGINE_API extern BOOL           g_srm_job, g_srm_run_inactive;		// a render job runs; render while the window is inactive
ENGINE_API extern const SSrmFramePlan* g_srm_frame_plan;			// the plan while a show window is open, else NULL, as in the loading frames of a job
extern u32                       g_srm_not_presented;				// exe only: frames whose Present End() left out

// The demo player (G.5): TRUE while a demo is open. A model that is not installed is then a grey box, a texture a grey
// one, a file of motions an empty set, and the game goes on; otherwise each of the three ends the process, as always.
// SRMMissing tells and counts one; the counts start again when the player sets the switch.
enum { SRM_MISSING_MODEL, SRM_MISSING_TEXTURE, SRM_MISSING_MOTIONS, SRM_MISSING_KINDS };
ENGINE_API extern BOOL           g_srm_soft_missing;
ENGINE_API void                  SRMSoftMissingSet(BOOL on);
ENGINE_API void                  SRMMissing(u32 kind, LPCSTR name);
ENGINE_API u32                   SRMMissingCount(u32 kind);
// What the loaders take instead (dev/SrmSoftMissing.cpp): the box as an .ogf, motions without a motion for these bones as
// the chunks of an .omf, the grey texture. SRM_MISSING_NAME: a name that is never installed and is not told.
#define SRM_MISSING_NAME "srm\\missing"
class IWriter;
ENGINE_API void                  SRMMissingModelWrite(IWriter& out);
ENGINE_API IDirect3DBaseTexture9* SRMMissingTexture(u32& msize);

// The demo player (G.5): what the viewer looks out of while no game object is the view entity, else NULL. Both renderers
// follow its light in every frame, as that of the actor: it lights the first person model.
class IRenderable;
ENGINE_API extern IRenderable*   g_srm_view_object;

// TRUE if -srm_test is on the command line (a whole token): only then are the harness commands srm_demos_test_* registered.
ENGINE_API BOOL                  SRMTestFlag();
