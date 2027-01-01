#pragma once

// The virtual back buffer of a srm demo render job (design I.3, I.5,
// I.10). Engine header: include it after the engine's stdafx.h. Exe only, main thread only.
//
// SRMVbbBegin puts a colour texture and a depth buffer of any size in the place of HW.pBaseRT / HW.pBaseZB and lets the
// renderer build its targets again for that size. Window, swap chain, vid_mode and user.ltx stay as they are and the
// device is not reset. While the pair is in, g_srm_job (SRMFrameHost.h) is TRUE: that is the one test in every engine
// line of this feature.
//
// One frame with the pair:
//   CRenderDevice::Begin   BeginScene, SRMVbbBind
//   render                 everything goes to the virtual pair
//   CRenderDevice::End     SRMVbbScene (the client: passes, read-back), EndScene, SRMVbbPreview (the client: source and text)
//                          when the frame is presented
// The slots P1 to P3 of later effects (I.11) are run by the client inside OnVbbScene: the world is finished there, and
// SRMVbbColour and SRMVbbDepth can be sampled.

struct ISrmVbbClient {
	// Inside the scene, after everything the frame draws. Also called for loading frames. A client that changes device
	// state or targets puts them back and calls RCache.OnFrameEnd(), because RCache caches both.
	virtual void OnVbbScene () = 0;
	// A device reset comes, or the device goes away. Release every default-pool object, query and state block now. The
	// pair is gone afterwards; SRMVbbEnd must not be called any more for this pair (it does nothing then).
	virtual void OnVbbAbort () = 0;
	// The picture for the window, in a frame that is presented: the pair's colour, or another target of the client (a
	// resolved frame). After EndScene; only the choice is made here. Also for loading frames (g_srm_frame_plan NULL): give colour there, it holds the
	// loading screen.
	virtual IDirect3DSurface9* OnVbbPreviewSource (IDirect3DSurface9* colour) { return colour; }
	// The picture is in the window: draw text over it, in a scene of its own with the window's back buffer as the target.
	// Coordinates are pixels of the window (CGameFont::Out, not OutI: Device has the size of the job). picture is the part
	// that the preview covers. Also for loading frames.
	virtual void OnVbbPreview (IDirect3DSurface9* window, const RECT& picture) {}
protected: ~ISrmVbbClient() {}
};

struct SSrmVbbMemory { u32 free_mib, largest_mib, video_mib, device_refs, targets; };

// At a frame start only: the secondary thread is parked and no scene is open (ISrmFrameHost::PlanFrame is such a place).
// Sides as in I.1: at least 320 x 240, width a multiple of 4, height of 2, at most what the card's textures allow.
// largest_block: the biggest single allocation the job makes in the address space, in bytes, for the gate of I.5.
// FALSE: no pair is in, size and targets are those of the window, error says why. A refusal for size or memory comes before
// any change; when the pair or the check of the targets fails, the renderer was built again (exposure and bloom restart) and
// after a failed check the HUD as well. Takes 0.02 to 0.3 s.
BOOL					SRMVbbBegin		(u32 w, u32 h, u32 largest_block, ISrmVbbClient* client, string256& error);
// The real pair again, under the same rule of place. The client releases its own objects first; it is not called after
// this. With a lost device only the client is let go: the reset that follows takes the pair out.
void					SRMVbbEnd		();

// Harness only (srm_demos_test_vbb): this step of the next SRMVbbBegin reports a failure. Memory: no free address space.
enum ESrmVbbFail { eSrmVbbFailNone, eSrmVbbFailMemory, eSrmVbbFailPair, eSrmVbbFailCheck };
extern u32				g_srm_vbb_fail;

void					SRMVbbMemory	(SSrmVbbMemory& out);

IDirect3DTexture9*		SRMVbbColour	();		// NULL without a pair. X8R8G8B8 or A8R8G8B8: HW.Caps.fTarget
IDirect3DTexture9*		SRMVbbDepth		();		// INTZ texture; NULL when the card has none. Not while it is bound as depth buffer

// The engine's lines, each behind g_srm_job.
void					SRMVbbBind		();		// device.cpp, Begin
void					SRMVbbScene		();		// device.cpp, End
void					SRMVbbPreview	();		// device.cpp, End, before Present
void					SRMVbbAbort		();		// Device_destroy.cpp, Reset and Destroy
