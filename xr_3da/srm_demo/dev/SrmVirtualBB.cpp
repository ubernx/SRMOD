// The virtual back buffer (SrmVirtualBB.h; design 2026-12-14-srm-demos, I.3). The order of the steps is the one that
// spike S2 found to work.

#include "stdafx.h"

#include "SrmVirtualBB.h"
#include "../SRMFrameHost.h"
#include "../../CustomHUD.h"
#include "../../IGame_Level.h"
#include "../../IGame_Persistent.h"
#include "../../LoadScreenPump.h"
#include "../../Render.h"
#include "../../ResourceManager.h"

extern ENGINE_API BOOL g_bRendering;

u32 g_srm_vbb_fail = eSrmVbbFailNone;

namespace {

const D3DFORMAT	kIntz			= D3DFORMAT(MAKEFOURCC('I','N','T','Z'));
const u32		kMinFreeMib		= 400;		// I.5
const u32		kMinBlockMib	= 64;
// Video memory of the renderer's targets and the pair, bytes per pixel, rounded up from S2 (R2 40 at 4K and 43 at 8K, R1 16).
const u32		kVideoR1		= 20;
const u32		kVideoR2		= 48;

struct SPair
{
	IDirect3DTexture9*		colour;
	IDirect3DTexture9*		depth;				// INTZ only
	IDirect3DSurface9*		rt;
	IDirect3DSurface9*		zb;
	IDirect3DSurface9*		real_rt;			// the references HW held before
	IDirect3DSurface9*		real_zb;
	IDirect3DStateBlock9*	filter;				// anisotropy and mip bias of every stage as they were before
	u32						w, h, real_w, real_h;
	ISrmVbbClient*			client;
};
SPair	s_pair;									// static: all zero, no pair

// Held over a swap. Between reset_begin and the end of reset_end the renderer has no target (getTarget() is NULL), and
// reset_end opens shader files. While a level loads or its precache frames run, every opened file may draw the loading
// screen (LoadScreenPump), and that asks the target for its size. CRenderDevice::Reset closes the pump with the same flag.
struct SPumpClosed
{
	const BOOL	was;
	SPumpClosed() : was(g_device_resetting)	{ g_device_resetting = TRUE; }
	~SPumpClosed()							{ g_device_resetting = was; }
};

void release_pair()
{
	_RELEASE	(s_pair.rt);
	_RELEASE	(s_pair.zb);
	_RELEASE	(s_pair.colour);
	_RELEASE	(s_pair.depth);
}

// RCache forgets what it has cached and the device gets this pair, without any other target.
void bind(IDirect3DSurface9* rt, IDirect3DSurface9* zb)
{
	RCache.OnFrameEnd	();
	RCache.set_RT		(rt);
	for (u32 i = 1; i < HW.Caps.raster.dwMRT_count && i < 4; ++i)
		HW.pDevice->SetRenderTarget	(i, NULL);
	RCache.set_ZB		(zb);
}

void set_size(u32 w, u32 h)
{
	Device.dwWidth		= w;
	Device.dwHeight		= h;
	Device.fWidth_2		= float(w / 2);
	Device.fHeight_2	= float(h / 2);
}

// The test of CRenderDevice::Reset.
bool wide()
{
	return float(Device.dwWidth) / float(Device.dwHeight) > 1024.0f / 768.0f + 0.01f;
}

// UI scale, fonts and HUD follow the new size. g_srm_job is TRUE in both directions: the main menu then does not ask
// for a vid_restart (CMainMenu::OnDeviceReset).
void notify(bool was_wide)
{
	const BOOL job		= g_srm_job;
	g_srm_job			= TRUE;
	Device.seqDeviceReset.Process	(rp_DeviceReset);
	if (was_wide != wide() && g_pGameLevel && g_pGameLevel->pHUD)
		g_pGameLevel->pHUD->OnScreenRatioChanged	();
	g_srm_job			= job;
}

// The device is PUREDEVICE, so sampler states cannot be read. A state block can keep them: it records which states it is
// about, Capture fills in what the device holds.
IDirect3DStateBlock9* capture_filter()
{
	IDirect3DStateBlock9*	block	= NULL;
	if (FAILED(HW.pDevice->BeginStateBlock()))
		return NULL;
	for (u32 i = 0; i < HW.Caps.raster.dwStages; ++i) {
		HW.pDevice->SetSamplerState	(i, D3DSAMP_MAXANISOTROPY, 1);
		HW.pDevice->SetSamplerState	(i, D3DSAMP_MIPMAPLODBIAS, 0);
	}
	if (FAILED(HW.pDevice->EndStateBlock(&block)))
		return NULL;
	if (FAILED(block->Capture()))
		_RELEASE		(block);
	return block;
}

bool create_pair(u32 w, u32 h, string256& error)
{
	HRESULT hr = HW.pDevice->CreateTexture(w, h, 1, D3DUSAGE_RENDERTARGET, HW.Caps.fTarget, D3DPOOL_DEFAULT, &s_pair.colour, NULL);
	if (SUCCEEDED(hr))
		hr = s_pair.colour->GetSurfaceLevel(0, &s_pair.rt);
	if (SUCCEEDED(hr) && g_srm_vbb_fail == eSrmVbbFailPair)
		hr = D3DERR_OUTOFVIDEOMEMORY;		// the colour texture exists, the depth buffer does not
	if (SUCCEEDED(hr)) {
		if (HW.support(kIntz, D3DRTYPE_TEXTURE, D3DUSAGE_DEPTHSTENCIL) &&
				SUCCEEDED(HW.pDevice->CreateTexture(w, h, 1, D3DUSAGE_DEPTHSTENCIL, kIntz, D3DPOOL_DEFAULT, &s_pair.depth, NULL)))
			hr = s_pair.depth->GetSurfaceLevel(0, &s_pair.zb);
		else
			// R2 temporarily unbinds depth while resolving opaque ray lighting.
			// Forward draws still need that depth on devices without INTZ.
			hr = HW.pDevice->CreateDepthStencilSurface(w, h, HW.Caps.fDepth, D3DMULTISAMPLE_NONE, 0, FALSE, &s_pair.zb, NULL);
	}
	if (SUCCEEDED(hr))
		return true;
	sprintf_s	(error, "the card gives no target of %ux%u (%s)", w, h, Debug.error2string(hr));
	release_pair();
	return false;
}

// CRT::create fails without a word. This counts the targets that do not exist in the size that was asked for; full gets
// the number of those that are at least as big as the output.
u32 missing_targets(u32& full, string256& first)
{
	u32 missing	= 0;
	full		= 0;
	CResourceManager::map_RT& all = Device.Resources->_GetRTargets();
	for (CResourceManager::map_RTIt it = all.begin(); it != all.end(); ++it) {
		const CRT&		rt = *it->second;
		D3DSURFACE_DESC	desc;
		if (!rt.pRT || FAILED(rt.pRT->GetDesc(&desc)) || desc.Width != rt.dwWidth || desc.Height != rt.dwHeight) {
			if (!missing++)
				sprintf_s(first, "no render target %s of %ux%u", it->first, rt.dwWidth, rt.dwHeight);
		} else if (desc.Width >= Device.dwWidth && desc.Height >= Device.dwHeight)
			++full;
	}
	return missing;
}

// missing_before: what this card's renderer does without in the window as well.
bool check_targets(u32 missing_before, string256& error)
{
	IRender_Target* const target = ::Render->getTarget();
	if (!target || target->get_width() != Device.dwWidth || target->get_height() != Device.dwHeight) {
		strcpy_s(error, "the renderer did not take the size");
		return false;
	}
	u32 full = 0;
	if (missing_targets(full, error) > missing_before)
		return false;
	if (!full) {			// a clamped one is smaller
		strcpy_s(error, "no render target has the full size");
		return false;
	}
	error[0] = 0;
	return true;
}

// Takes the pair out again and builds the renderer for the window.
void swap_back()
{
	const SPumpClosed closed;
	const bool was_wide	= wide();
	bind				(s_pair.real_rt, s_pair.real_zb);
	::Render->reset_begin	();
	HW.pBaseRT			= s_pair.real_rt;
	HW.pBaseZB			= s_pair.real_zb;
	s_pair.real_rt		= s_pair.real_zb = NULL;
	release_pair		();
	set_size			(s_pair.real_w, s_pair.real_h);
	g_srm_job			= FALSE;
	::Render->reset_end	();
	if (s_pair.filter) {
		s_pair.filter->Apply	();				// reset_end set the values of the console variables
		_RELEASE		(s_pair.filter);
	}
	notify				(was_wide);
	bind				(HW.pBaseRT, HW.pBaseZB);
	s_pair.client		= NULL;
}

}	// namespace

void SRMVbbMemory(SSrmVbbMemory& out)
{
	ZeroMemory			(&out, sizeof(out));
	u64		free_bytes	= 0;
	SIZE_T	largest		= 0;
	MEMORY_BASIC_INFORMATION info;
	for (const u8* p = NULL; VirtualQuery(p, &info, sizeof(info)) == sizeof(info); ) {
		if (info.State == MEM_FREE) {
			free_bytes	+= info.RegionSize;
			largest		= _max(largest, info.RegionSize);
		}
		const u8* const next = (const u8*)info.BaseAddress + info.RegionSize;
		if (next <= p)
			break;
		p = next;
	}
	out.free_mib		= u32(free_bytes >> 20);
	out.largest_mib		= u32(largest >> 20);
	out.video_mib		= HW.pDevice->GetAvailableTextureMem() >> 20;
	HW.pDevice->AddRef	();
	out.device_refs		= HW.pDevice->Release();
	out.targets			= Device.Resources->_GetRTargets().size();
}

BOOL SRMVbbBegin(u32 w, u32 h, u32 largest_block, ISrmVbbClient* client, string256& error)
{
	error[0] = 0;
	if (g_srm_job) {
		strcpy_s	(error, "a render job runs already");
		return FALSE;
	}
	if (!Device.b_is_Ready || FAILED(HW.pDevice->TestCooperativeLevel())) {
		strcpy_s	(error, "the graphics device is not ready");
		return FALSE;
	}
	if (g_pGamePersistent && g_pGamePersistent->m_pMainMenu && g_pGamePersistent->m_pMainMenu->IsActive()) {
		strcpy_s	(error, "the main menu is open");
		return FALSE;
	}
	D3DCAPS9 caps;
	ZeroMemory		(&caps, sizeof(caps));
	if (FAILED(HW.pDevice->GetDeviceCaps(&caps)) || w < 320 || h < 240 || w % 4 || h % 2 || w > caps.MaxTextureWidth || h > caps.MaxTextureHeight) {
		sprintf_s	(error, "%ux%u is not a size this card can render (320x240 to %ux%u, width a multiple of 4, height of 2)",
			w, h, caps.MaxTextureWidth, caps.MaxTextureHeight);
		return FALSE;
	}
	SSrmVbbMemory memory;
	SRMVbbMemory	(memory);
	if (g_srm_vbb_fail == eSrmVbbFailMemory)
		memory.free_mib	= memory.largest_mib = 0;
	const u32 block	= _max(kMinBlockMib, (largest_block >> 20) + 1);
	if (memory.free_mib < kMinFreeMib || memory.largest_mib < block) {
		sprintf_s	(error, "not enough memory: %u MiB free, largest block %u MiB, needed %u and %u. Take a smaller size or start the game again",
			memory.free_mib, memory.largest_mib, kMinFreeMib, block);
		return FALSE;
	}
	const u32 video	= u32((u64(w) * h * (psDeviceFlags.test(rsR2) ? kVideoR2 : kVideoR1)) >> 20);
	if (memory.video_mib < video) {
		sprintf_s	(error, "not enough video memory: %u MiB free, about %u needed", memory.video_mib, video);
		return FALSE;
	}

	u32 full		= 0;
	const u32 missing	= missing_targets(full, error);
	error[0]		= 0;
	s_pair.filter	= capture_filter();
	const SPumpClosed closed;
	const bool was_wide	= wide();
	bind			(HW.pBaseRT, HW.pBaseZB);
	::Render->reset_begin	();
	if (!create_pair(w, h, error)) {
		::Render->reset_end	();
		if (s_pair.filter)
			s_pair.filter->Apply	();
		_RELEASE	(s_pair.filter);
		bind		(HW.pBaseRT, HW.pBaseZB);
		return FALSE;
	}
	s_pair.w = w;	s_pair.real_w = Device.dwWidth;		s_pair.real_rt = HW.pBaseRT;
	s_pair.h = h;	s_pair.real_h = Device.dwHeight;	s_pair.real_zb = HW.pBaseZB;
	s_pair.client	= client;
	HW.pBaseRT		= s_pair.rt;
	HW.pBaseZB		= s_pair.zb;
	set_size		(w, h);
	g_srm_job		= TRUE;
	// Builds the targets from the device's size and sets anisotropy and mip bias from the console variables, so the look
	// does not depend on whether a vid_restart came before (that leaves the values of _SetupStates).
	::Render->reset_end	();
	notify			(was_wide);
	bind			(HW.pBaseRT, HW.pBaseZB);
	HW.pDevice->Clear	(0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL, 0, 1.f, 0);	// fresh targets hold garbage
	if (check_targets(missing, error)) {
		if (g_srm_vbb_fail != eSrmVbbFailCheck)
			return TRUE;
		strcpy_s	(error, "the check of the render targets was made to fail");
	}
	swap_back		();
	return FALSE;
}

void SRMVbbEnd()
{
	if (!g_srm_job)
		return;
	s_pair.client	= NULL;
	// No target can be made on a lost device. Begin() renders nothing until its reset, and that calls SRMVbbAbort.
	if (SUCCEEDED(HW.pDevice->TestCooperativeLevel()))
		swap_back	();
}

// The size of the device stays the virtual one here: CRenderDevice::Reset, which follows, compares the old ratio with the
// new one for the HUD and writes the size itself. HW gets its real pair back, so CHW::Reset releases the right surfaces;
// a saved reference to them would make IDirect3DDevice9::Reset fail for ever.
void SRMVbbAbort()
{
	if (!g_srm_job)
		return;
	ISrmVbbClient* const client	= s_pair.client;
	s_pair.client	= NULL;
	if (client)
		client->OnVbbAbort	();
	bind			(s_pair.real_rt, s_pair.real_zb);
	HW.pBaseRT		= s_pair.real_rt;
	HW.pBaseZB		= s_pair.real_zb;
	s_pair.real_rt	= s_pair.real_zb = NULL;
	release_pair	();			// R1's target still holds the depth surface until Resources->reset_begin
	_RELEASE		(s_pair.filter);
	g_srm_job		= FALSE;
	Msg				("! srm_demos: the graphics device is reset or closed, the render job is aborted");
}

IDirect3DTexture9* SRMVbbColour()	{ return s_pair.colour; }
IDirect3DTexture9* SRMVbbDepth()	{ return s_pair.depth; }

void SRMVbbBind()
{
	RCache.set_RT	(HW.pBaseRT);
	RCache.set_ZB	(HW.pBaseZB);
}

void SRMVbbScene()
{
	if (s_pair.client) {
		// Still inside BeginScene/EndScene. The job can draw native UI and fonts
		// onto its resolved picture after the device closed the game's draw list.
		const BOOL before = g_bRendering;
		g_bRendering	= TRUE;
		s_pair.client->OnVbbScene	();
		g_bRendering	= before;
	}
}

// The whole virtual picture in the window, with its own ratio.
void SRMVbbPreview()
{
	RECT to;
	to.left = to.top = 0;
	to.right		= LONG(s_pair.real_w);
	to.bottom		= LONG(s_pair.real_h);
	if (u64(s_pair.w) * s_pair.real_h > u64(s_pair.h) * s_pair.real_w) {
		const LONG h	= _max(LONG(1), LONG(u64(s_pair.real_w) * s_pair.h / s_pair.w));
		to.top			= (to.bottom - h) / 2;
		to.bottom		= to.top + h;
	} else {
		const LONG w	= _max(LONG(1), LONG(u64(s_pair.real_h) * s_pair.w / s_pair.h));
		to.left			= (to.right - w) / 2;
		to.right		= to.left + w;
	}
	HW.pDevice->ColorFill	(s_pair.real_rt, NULL, D3DCOLOR_XRGB(32, 32, 32));
	ISrmVbbClient* const client	= s_pair.client;
	IDirect3DSurface9* const source	= client ? client->OnVbbPreviewSource(s_pair.rt) : s_pair.rt;
	HW.pDevice->StretchRect	(source, NULL, s_pair.real_rt, &to, D3DTEXF_LINEAR);
	if (!client)
		return;
	bind			(s_pair.real_rt, s_pair.real_zb);
	if (SUCCEEDED(HW.pDevice->BeginScene())) {
		RCache.set_Stencil	(FALSE);
		g_bRendering	= TRUE;
		client->OnVbbPreview	(s_pair.real_rt, to);
		g_bRendering	= FALSE;
		RCache.OnFrameEnd	();
		HW.pDevice->EndScene	();
	}
	bind			(s_pair.rt, s_pair.zb);
}
