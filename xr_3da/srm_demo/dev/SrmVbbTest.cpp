// The harness command srm_demos_test_vbb <w> <h> <subframes> <frames> [words] (design 2026-12-14-srm-demos, I.3 to I.8a, J):
// the live game rendered through the virtual back buffer, the sub-frames of an output frame added up (motion blur), into TGA
// files in the screenshots folder, and the last picture of the window as srm_preview_<w>x<h>.tga. No player and no demo.
// Words, several of them in any order:
//   enc        NV12 pictures to srm_encode.exe instead of TGA files: demos\renders\srm_vbb_<w>x<h>_<nnn>.mp4, without sound
//   check      frames 0, 10, 20 ...: the finished picture and its NV12 bytes are compared with a computation on the processor
//   still      the game is paused for the time of the job
//   fp16       sums in FP16 also where the card could do FP32
//   fail_memory, fail_pair, fail_check   that step of the swap reports a failure

#include "stdafx.h"

#include "SrmAccum.h"
#include "SrmColour.h"
#include "SrmEncClient.h"
#include "SrmPack.h"
#include "SrmReadback.h"
#include "SrmTga.h"
#include "SrmVirtualBB.h"
#include "../SRMDemo.h"
#include "../SRMDemoFacts.h"
#include "../SRMFrameHost.h"
#include "../../IGame_Level.h"
#include "../../XR_IOConsole.h"
#include "../../GameFont.h"
#include "../../x_ray.h"
#include "../../xr_ioc_cmd.h"

extern float ps_gamma, ps_brightness, ps_contrast;		// xr_ioc_cmd.cpp

namespace {

LPCSTR const	kOwner			= "srm_demos_editor";	// the recorder's name for player and job (D.1)
LPCSTR const	kName			= "srm_demos_test_vbb";

const u32		kFps			= 60;
const u32		kWarmup			= 60;			// I.4: exposure and bloom restart at every swap
const u32		kSwapOnly		= 2;			// frames of a run that writes nothing: both of the targets in turn are used
const u32		kPreviewMs		= 250;			// I.4: real time between two pictures in the window
const u32		kMaxFrames		= 100000;

const u32		kEvery			= 10;			// output frames from one that is looked at to the next
const u32		kCheckFloats	= 1u << 20;		// size of the sum on the processor: it takes as many rows as fit

LPCSTR const	kFail[]			= { "", "fail_memory", "fail_pair", "fail_check" };		// by ESrmVbbFail
enum			{ kEnc = 1, kCheck = 2, kStill = 4, kFp16 = 8 };
LPCSTR const	kWord[]			= { "enc", "check", "still", "fp16" };					// by bit

// Messages of a lost focus that reached the window since the job began. g_srm_run_inactive hides them from the device, so
// the window's procedure is wrapped for the time of a job: a test of that flag has to know that there was something to hide.
WNDPROC	s_window_proc	= NULL;
u32		s_focus_lost	= 0;

LRESULT CALLBACK count_focus(HWND window, UINT message, WPARAM w, LPARAM l)
{
	if (message == WM_ACTIVATE && LOWORD(w) == WA_INACTIVE)
		++s_focus_lost;
	return CallWindowProc(s_window_proc, window, message, w, l);
}

u32 ms_since(u64 from)	{ return u32((CPU::QPC() - from) * u64(1000) / CPU::qpc_freq); }

// Channels by their distance from the reference: equal, one code, more; and the largest one.
struct SDiff
{
	u32		count[3], worst;
	void	Add(int a, int b)	{ const u32 d = u32(_abs(a - b)); ++count[_min(d, u32(2))]; worst = _max(worst, d); }
};

// The frames of a job without a player: the level goes on by the film clock, the camera is the game's. The sub-frames of an
// output frame lie evenly over its whole time.
class CVbbTest : public ISrmFrameHost, public ISrmVbbClient
{
public:
	void Start(u32 w, u32 h, u32 subframes, u32 frames, u32 fail, u32 words)
	{
		m_fail			= fail;
		m_words			= words;
		ZeroMemory		(&m_exact, sizeof(m_exact));
		ZeroMemory		(&m_last, sizeof(m_last));
		ZeroMemory		(&m_luma, sizeof(m_luma));
		ZeroMemory		(&m_chroma, sizeof(m_chroma));
		m_us_passes = m_us_waited = m_us_queue = m_us_hand = 0;
		m_waited		= 0;
		m_look			= u32(-1);
		m_unpause		= false;
		if ((words & kStill) && !Device.Paused()) {
			Device.Pause	(TRUE, TRUE, TRUE, "srm_demos_test_vbb");
			m_unpause	= true;
		}
		m_idle			= 0;
		g_srm_run_inactive	= TRUE;			// I.10: a job goes on without the focus
		m_w = w;	m_h = h;	m_sub = subframes;	m_frames = frames;
		m_warm			= frames ? kWarmup : kSwapOnly;
		m_made = m_queued = m_written = m_bad_order = 0;
		m_open = m_aborted = m_failed = m_focus_said = false;
		m_swapped		= false;
		m_level			= g_pGameLevel;
		strncpy_s		(m_level_name, *g_pGameLevel->name(), _TRUNCATE);
		s_focus_lost	= 0;
		s_window_proc	= (WNDPROC)SetWindowLongPtr(Device.m_hWnd, GWLP_WNDPROC, (LONG_PTR)&count_focus);
		m_film_us = m_us_frame = m_us_lock = m_us_file = 0;
		SRMFrameHostSet	(this);			// the swap waits for the next PlanFrame, a frame start
	}

	void PlanFrame(SSrmFramePlan& plan) override
	{
		m_t0			= CPU::QPC();
		if (m_made && (!Device.b_is_Active || Device.Paused()))
			++m_idle;
		if (m_aborted)						{ Stop("stopped, the device was reset");	return; }
		if (LevelGone())					{ Stop("stopped, the level is gone");		return; }
		if (m_failed)						{ Stop("stopped, an error");				return; }
		if (!m_swapped && !Swap())
			return;
		const u32 total	= m_warm + m_frames * m_sub;
		if (m_made >= total) {
			Stop		("done");
			return;
		}
		if (s_focus_lost && !m_focus_said) {
			m_focus_said	= true;
			Msg			("%s: the window lost the focus, %u of %u frames are still to come", kName, total - m_made, total);
		}
		const bool warm	= m_made < m_warm;
		const u32 k		= warm ? 0 : m_made - m_warm;			// sub-frame of the film
		m_film			= !warm;
		++m_made;

		// Integer film time; the engine gets whole milliseconds of it.
		const u32 step	= warm ? 1 : m_sub;
		const u64 us	= warm ? u64(m_made) * 1000000 / kFps : u64(m_warm) * 1000000 / kFps + u64(k + 1) * 1000000 / (kFps * m_sub);
		const u32 dt_ms	= Device.Paused() ? 0 : u32(us / 1000) - u32(m_film_us / 1000);
		plan.show_dt	= Device.Paused() ? 0.f : float(u32(us - m_film_us)) * 0.000001f;
		m_film_us		= us;
		plan.post_dt	= 1.f / float(kFps * step);
		plan.engine_dt_ms		= dt_ms;
		plan.show_global_us		= s64(Device.dwTimeGlobal + dt_ms) * 1000;
		plan.show_continual_ms	= Device.dwTimeContinual + dt_ms;
		plan.random_seed		= (m_words & kStill) ? 1 : m_made;
		plan.flags		= SRM_FRAME_WORLD | SRM_FRAME_JOB | SRM_FRAME_SEED_RANDOM | (k % m_sub == 0 ? SRM_FRAME_SUBFRAME_FIRST : 0);
		if (m_made == 1 || ms_since(m_preview) >= kPreviewMs) {
			plan.flags	|= SRM_FRAME_PRESENT;
			m_preview	= CPU::QPC();
		}
	}

	BOOL BeginShow(SSrmRenderCamera& camera) override
	{
		if (!m_swapped || LevelGone())
			return FALSE;
		camera.position	= Device.vCameraPosition;
		camera.direction	= Device.vCameraDirection;
		camera.top		= Device.vCameraTop;
		camera.right	= Device.vCameraRight;
		camera.fov_deg	= Device.fFOV;
		camera.aspect	= float(m_h) / float(m_w);
		if (m_h > m_w) {				// H.6: the engine's formula on the short side, the long side by the tangent
			const float across	= deg2rad(camera.fov_deg / camera.aspect);
			camera.fov_y_deg	= rad2deg(2.f * atanf(tanf(across * 0.5f) * camera.aspect));
		}
		m_open			= true;
		return TRUE;
	}

	// The order of SrmFramePass.h. Output frames are counted here: with a lost device the scene does not come. Sub-frames are
	// counted in PlanFrame, so a scene that stays away costs this test an output frame; a real job has to count them here.
	void OnVbbScene() override
	{
		if (!m_open || !g_srm_frame_plan || !m_film || m_failed)
			return;						// a warm-up frame, or the picture of a loading screen
		const bool first	= 0 != (g_srm_frame_plan->flags & SRM_FRAME_SUBFRAME_FIRST);
		const bool look		= (m_words & kCheck) && m_queued % kEvery == 0;
		// In one output frame of ten the card is asked to finish before and after: what the passes cost it.
		const bool wait		= m_query && m_queued % kEvery == kEvery / 2;
		if (look)
			LookAtSubframe	(first);
		if (wait)
			WaitForCard		();
		const u64 t0		= CPU::QPC();
		srmd::SSrmPassContext context;
		ZeroMemory			(&context, sizeof(context));
		if (m_passes.Any(srmd::SRM_PASS_SUBFRAME) || m_passes.Any(srmd::SRM_PASS_SUM) || m_passes.Any(srmd::SRM_PASS_PICTURE) || look)
			SRMPassContextFill	(context, first && !m_queued);
		if (look && first && !m_queued)
			Msg				("%s: for later effects: depth %s, position %s, normal %s", kName, context.depth ? "yes" : "no",
				context.position ? "yes" : "no", context.normal ? "yes" : "no");
		bool ok				= m_quad.Begin() && m_accum.Add(m_passes.Run(srmd::SRM_PASS_SUBFRAME, context, SRMVbbColour()), first);
		const bool full		= ok && m_accum.Full();
		if (full) {
			ok				= m_accum.Resolve(m_passes.Run(srmd::SRM_PASS_SUM, context, m_accum.Sum())) && m_accum.Finish();	// no 2D list here
			IDirect3DTexture9* const picture	= ok ? m_passes.Run(srmd::SRM_PASS_PICTURE, context, m_accum.Final()) : NULL;
			// The frame number goes into the first pixel of the copy, so that a frame that leaves the ring as another one is seen.
			const RECT mark	= { 0, 0, 1, 1 };
			ok				= picture && Copy(picture) && SUCCEEDED(HW.pDevice->ColorFill(m_ring.Target(), &mark, 0xff000000 | m_queued));
		}
		m_quad.End			();
		RCache.OnFrameEnd	();
		RCache.set_RT		(HW.pBaseRT);
		RCache.set_ZB		(HW.pBaseZB);
		m_us_passes			+= Since(t0);
		if (wait) {
			WaitForCard		();
			m_us_waited		+= Since(t0);
			m_waited		+= full;
		}
		if (full && ok && look)
			LookAtPicture	();
		const u64 t1		= CPU::QPC();
		const bool queued	= ok && full && m_ring.Queue(m_queued);
		if (queued)
			m_us_queue		+= Since(t1);
		if (!ok || (full && !queued)) {
			m_failed		= true;
			Msg				("! %s: the passes of frame %u failed", kName, m_queued);
			return;
		}
		if (!full)
			return;
		++m_queued;
		while (!m_failed && m_ring.Ready(m_queued == m_frames))
			WriteOldest	();
	}

	// The finished picture, not the last sub-frame.
	IDirect3DSurface9* OnVbbPreviewSource(IDirect3DSurface9* colour) override
	{
		return g_srm_frame_plan && m_queued && m_accum.FinalSurface() ? m_accum.FinalSurface() : colour;
	}

	// The place of the progress line of I.10.
	void OnVbbPreview(IDirect3DSurface9*, const RECT&) override
	{
		CGameFont* const font	= pApp ? pApp->pFontSystem : NULL;
		if (!font)
			return;
		font->SetColor	(color_rgba(255, 255, 255, 255));
		font->SetAligment	(CGameFont::alLeft);
		font->Out		(8.f, 8.f, "frame %u / %u", m_queued, m_frames);
		font->OnRender	();
	}

	void AfterRender() override
	{
		m_open			= false;
		if (m_made > m_warm)
			m_us_frame	+= Since(m_t0);
	}

	void OnVbbAbort() override
	{
		ReleaseTargets	();
		m_aborted		= true;
	}

private:
	bool Encodes() const		{ return 0 != (m_words & kEnc); }

	void ReleaseTargets()
	{
		m_ring.Release	();
		m_passes.Release();
		m_pack.Release	();
		m_accum.Release	();
		m_quad.Release	();
		_RELEASE		(m_query);
		_RELEASE		(m_look_surface);
		xr_free			(m_sum);
		xr_free			(m_row);
	}

	// Everything of the job that lies on the card, and the encoder.
	bool CreateTargets(srmd::SrmPassError& error)
	{
		const D3DFORMAT format	= HW.Caps.fTarget;
		srmd::GammaLut	(ps_gamma, ps_brightness, ps_contrast, m_table, NULL);		// the live game's, as a recorded one later
		const srmd::EAccumMode least	= srmd::AccumLeast(m_passes, 0 != (m_words & kFp16));
		if (!m_quad.Create(HW.pDevice, error) || !m_accum.Create(m_quad, m_w, m_h, format, m_sub, m_table, least, error) ||
				!m_passes.Init(HW.pDevice, m_w, m_h, format, m_accum.SumFormat(), error))
			return false;
		unsigned texels	= m_w, rows = m_h;
		if (Encodes() && (!m_pack.Create(m_quad, m_w, m_h, error) || !srmd::PackTargetSize(m_w, m_h, texels, rows)))
			return false;
		if (!m_ring.Create(texels, rows, Encodes() ? D3DFMT_A8R8G8B8 : format)) {
			strcpy_s	(error, "no memory for the read-back surfaces");
			return false;
		}
		HW.pDevice->CreateQuery	(D3DQUERYTYPE_EVENT, &m_query);						// without it there are no times
		if (m_words & kCheck) {
			m_step		= _max(u32(1), (m_w * m_h * 3 + kCheckFloats - 1) / kCheckFloats);
			m_sum		= xr_alloc<float>(m_w * 3 * (m_h / m_step + 1));
			m_row		= xr_alloc<u8>(m_w * 3);
			if (FAILED(HW.pDevice->CreateOffscreenPlainSurface(m_w, m_h, format, D3DPOOL_SYSTEMMEM, &m_look_surface, NULL))) {
				strcpy_s(error, "no memory for the comparison");
				return false;
			}
			for (u32 i = 0; i < 256; ++i)
				m_linear[i]	= powf(float(i) / 255.f, 2.2f);
		}
		return !Encodes() || OpenEncoder(error);
	}

	// The helper lies beside the exe. The name is the first one that no earlier job has used (I.10).
	bool OpenEncoder(srmd::SrmPassError& error)
	{
		wchar_t			exe[_MAX_PATH], wide[_MAX_PATH];
		const DWORD length	= GetModuleFileNameW(NULL, exe, _MAX_PATH);
		wchar_t* const name	= length && length < _MAX_PATH ? wcsrchr(exe, L'\\') : NULL;
		const u32 room	= name ? u32(exe + _MAX_PATH - (name + 1)) : 0;
		if (room < 16) {
			strcpy_s	(error, "the path of the game is too long");
			return false;
		}
		wcscpy_s		(name + 1, room, L"srm_encode.exe");
		string_path		path;
		FS.update_path	(path, "$app_data_root$", "demos");
		CreateDirectory	(path, NULL);
		FS.update_path	(path, "$app_data_root$", "demos\\renders");
		CreateDirectory	(path, NULL);
		for (u32 n = 1; ; ++n) {
			string128	part;
			sprintf_s	(m_video, "srm_vbb_%ux%u_%03u.mp4", m_w, m_h, n);
			sprintf_s	(part, "demos\\renders\\srm_vbb_%ux%u_%03u.part.mp4", m_w, m_h, n);
			FS.update_path	(path, "$app_data_root$", part);
			if (GetFileAttributes(path) != INVALID_FILE_ATTRIBUTES)
				continue;
			sprintf_s	(part, "demos\\renders\\%s", m_video);
			FS.update_path	(path, "$app_data_root$", part);
			if (GetFileAttributes(path) == INVALID_FILE_ATTRIBUTES)
				break;
		}
		const srmd::SEncSettings settings	= { m_w, m_h, kFps, 1, srmd::ENC_H264, 0, srmd::ENC_MP4, srmd::ENC_QUALITY, 20, 0, kFps * 2, 100, 0, 0 };
		const u64 t0	= CPU::QPC();
		// The helper takes nothing but a full path with back slashes; the root of fsgame.ltx need not be one.
		wchar_t			full[_MAX_PATH];
		const DWORD chars	= MultiByteToWideChar(CP_ACP, 0, path, -1, wide, _MAX_PATH) ? GetFullPathNameW(wide, _MAX_PATH, full, NULL) : 0;
		if (!chars || chars >= _MAX_PATH) {
			strcpy_s	(error, "the path of the video is too long");
			return false;
		}
		if (!m_enc.Open(exe, settings, full)) {
			_snprintf_s	(error, _TRUNCATE, "the encoder: %s", m_enc.Error());
			return false;
		}
		Msg				("%s: %s by %s, opened in %u ms", kName, m_video, m_enc.Encoder(), u32(Since(t0) / 1000));
		return true;
	}

	bool Copy(IDirect3DTexture9* picture)
	{
		if (Encodes())
			return m_pack.Run(picture, m_ring.Target());
		IDirect3DSurface9* from	= NULL;
		const bool ok	= SUCCEEDED(picture->GetSurfaceLevel(0, &from)) && SUCCEEDED(HW.pDevice->StretchRect(from, NULL, m_ring.Target(), NULL, D3DTEXF_NONE));
		_RELEASE		(from);
		return ok;
	}

	void WaitForCard()
	{
		BOOL done;
		if (SUCCEEDED(m_query->Issue(D3DISSUE_END)))
			while (m_query->GetData(&done, sizeof(done), D3DGETDATA_FLUSH) == S_FALSE)
				SwitchToThread();
	}

	// check: the sub-frames of every m_step-th row are added up here as well.
	void LookAtSubframe(bool first)
	{
		D3DLOCKED_RECT	rect;
		if (FAILED(HW.pDevice->GetRenderTargetData(HW.pBaseRT, m_look_surface)) || FAILED(m_look_surface->LockRect(&rect, NULL, D3DLOCK_READONLY))) {
			m_failed	= true;
			return;
		}
		if (first)
			ZeroMemory	(m_sum, m_w * 3 * (m_h / m_step + 1) * sizeof(float));
		float* to		= m_sum;
		for (u32 y = 0; y < m_h; y += m_step) {
			const u8* p	= (const u8*)rect.pBits + y * rect.Pitch;
			for (u32 x = 0; x < m_w; ++x, p += 4)
				for (u32 c = 0; c < 3; ++c)
					*to++	+= m_linear[p[c]];
		}
		m_look_surface->UnlockRect	();
	}

	// check: the finished picture against that sum, and against the last sub-frame alone. The picture stays in m_look_surface
	// until its NV12 bytes come out of the ring (the next frame is none that is looked at).
	void LookAtPicture()
	{
		D3DLOCKED_RECT	rect;
		IDirect3DSurface9* last	= NULL;
		if (FAILED(HW.pDevice->CreateOffscreenPlainSurface(m_w, m_h, HW.Caps.fTarget, D3DPOOL_SYSTEMMEM, &last, NULL)) ||
				FAILED(HW.pDevice->GetRenderTargetData(HW.pBaseRT, last)) || FAILED(HW.pDevice->GetRenderTargetData(m_accum.FinalSurface(), m_look_surface)) ||
				FAILED(m_look_surface->LockRect(&rect, NULL, D3DLOCK_READONLY))) {
			_RELEASE	(last);
			m_failed	= true;
			return;
		}
		D3DLOCKED_RECT	unblurred;
		ZeroMemory		(&unblurred, sizeof(unblurred));
		last->LockRect	(&unblurred, NULL, D3DLOCK_READONLY);
		const float* sum	= m_sum;
		for (u32 y = 0; y < m_h; ++y) {
			const u8* p	= (const u8*)rect.pBits + y * rect.Pitch;
			const u8* q	= unblurred.pBits ? (const u8*)unblurred.pBits + y * unblurred.Pitch : p;
			const bool summed	= y % m_step == 0;
			for (u32 x = 0; x < m_w; ++x, p += 4, q += 4)
				for (u32 c = 0; c < 3; ++c) {
					m_last.Add	(p[c], m_table[2 - c][q[c]]);
					if (summed)
						m_exact.Add	(p[c], m_table[2 - c][_min(255, int(powf(*sum++ / float(m_sub), 1.f / 2.2f) * 255.f + 0.5f))]);
				}
		}
		m_look_surface->UnlockRect	();
		last->UnlockRect	();
		_RELEASE		(last);
		m_look			= m_queued;
	}

	// check: the bytes for the encoder against BgraToNv12 of the same picture, two rows at a time.
	void LookAtNv12(const u8* bytes, u32 pitch)
	{
		D3DLOCKED_RECT	rect;
		if (FAILED(m_look_surface->LockRect(&rect, NULL, D3DLOCK_READONLY))) {
			m_failed	= true;
			return;
		}
		const srmd::SColourParams params	= { false, NULL };
		for (u32 y = 0; y < m_h; y += 2) {
			srmd::BgraToNv12	((const u8*)rect.pBits + y * rect.Pitch, rect.Pitch, m_w, 2, m_row, m_w, m_row + m_w * 2, m_w, params);
			for (u32 row = 0; row < 3; ++row) {
				const u8* p	= bytes + (row < 2 ? y + row : m_h + y / 2) * pitch;
				for (u32 x = y + row ? 0 : 4; x < m_w; ++x)			// the first four samples are the frame's number
					(row < 2 ? m_luma : m_chroma).Add	(p[x], m_row[row * m_w + x]);
			}
		}
		m_look_surface->UnlockRect	();
	}

	// The next level may get the address of the old one, so the name counts too.
	bool LevelGone() const
	{
		if (g_pGameLevel != m_level)
			return true;
		LPCSTR const name	= *g_pGameLevel->name();
		return !name || xr_strcmp(name, m_level_name);
	}

	static u64 Since(u64 from)	{ return (CPU::QPC() - from) * u64(1000000) / CPU::qpc_freq; }

	static void Facts(LPCSTR when)
	{
		SSrmVbbMemory	m;
		RECT			client;
		SRMVbbMemory	(m);
		GetClientRect	(Device.m_hWnd, &client);
		Msg				("%s: %s: free %u MiB, largest block %u MiB, video memory %u MiB, device references %u, targets %u, window %dx%d, "
			"back buffer %ux%u, device %ux%u", kName, when, m.free_mib, m.largest_mib, m.video_mib, m.device_refs, m.targets,
			client.right, client.bottom, HW.DevPP.BackBufferWidth, HW.DevPP.BackBufferHeight, Device.dwWidth, Device.dwHeight);
	}

	BOOL Swap()
	{
		Facts			("before");
		string256		error;
		const u64 t0	= CPU::QPC();
		g_srm_vbb_fail	= m_fail;
		// The ring to the encoder is one block of three pictures.
		const u32 largest	= Encodes() ? _max(u32(srmd::kEncBlockSize) + (m_w * m_h / 2 * 3 + 128) * srmd::kEncSlots, (m_words & kCheck) ? CSrmReadback::FrameBytes(m_w, m_h) : 0)
									: CSrmReadback::FrameBytes(m_w, m_h);
		BOOL ok			= SRMVbbBegin(m_w, m_h, largest, this, error);
		const u32 us	= u32(Since(t0));
		g_srm_vbb_fail	= eSrmVbbFailNone;
		if (ok && m_frames && !CreateTargets(error)) {
			ReleaseTargets	();
			SRMVbbEnd	();
			ok			= FALSE;
		}
		if (!ok) {
			Msg			("! %s: refused: %s", kName, error);
			Facts		("after");
			Leave		();
			return FALSE;
		}
		m_swapped		= true;
		Msg				("%s: started, %ux%u, %u sub-frames, %u frames, swap %u us, %s depth, %u read-back slots", kName, m_w, m_h,
			m_sub, m_frames, us, SRMVbbDepth() ? "INTZ" : "plain", m_ring.Slots());
		if (m_frames)
			Msg			("%s: sub-frames: %s", kName, m_accum.Mode() == srmd::ACCUM_DIRECT ? "no sum" : m_accum.Mode() == srmd::ACCUM_FP32 ? "FP32" : "FP16");
		Facts			("inside");
		return TRUE;
	}

	static bool WriteTga(LPCSTR name, const u8* bytes, u32 pitch, u32 w, u32 h)
	{
		string_path		path;
		wchar_t			wide[_MAX_PATH];
		FS.update_path	(path, "$screenshots$", name);
		return MultiByteToWideChar(CP_ACP, 0, path, -1, wide, _MAX_PATH) && srmd::WriteTga24(wide, bytes, int(pitch), int(w), int(h));
	}

	void WriteOldest()
	{
		CSrmReadback::SFrame frame;
		const u64 t0	= CPU::QPC();
		if (!m_ring.Lock(frame)) {
			m_failed	= true;
			Msg			("! %s: the lock of a frame failed", kName);
			return;
		}
		m_us_lock		+= Since(t0);
		const u64 t1	= CPU::QPC();
		if ((*(const u32*)frame.bytes & 0xffffff) != frame.frame || frame.frame != m_written)
			++m_bad_order;
		if (frame.frame == m_look && Encodes())
			LookAtNv12	(frame.bytes, frame.pitch);
		const u64 t2	= CPU::QPC();
		string128		name;
		sprintf_s		(name, "srm_vbb_%ux%u_%03u.tga", m_w, m_h, frame.frame);
		if (Encodes()) {
			if (m_enc.Video(frame.bytes, frame.pitch, frame.frame))
				++m_written;
			else {
				m_failed	= true;
				Msg		("! %s: the encoder stopped after %u ms: %s", kName, u32(Since(t2) / 1000), m_enc.Error());
			}
			m_us_hand	+= Since(t2);
		} else if (!WriteTga(name, frame.bytes, frame.pitch, m_w, m_h)) {
			m_failed	= true;
			Msg			("! %s: cannot write %s", kName, name);
		} else
			++m_written;
		m_ring.Unlock	();
		m_us_file		+= Since(t1);
	}

	// The last preview: the back buffer keeps it after Present in a window (D3DSWAPEFFECT_COPY).
	void WritePreview()
	{
		IDirect3DSurface9	*back = NULL, *copy = NULL;
		D3DSURFACE_DESC		desc;
		D3DLOCKED_RECT		rect;
		if (SUCCEEDED(HW.pDevice->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) && SUCCEEDED(back->GetDesc(&desc)) &&
				SUCCEEDED(HW.pDevice->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &copy, NULL)) &&
				SUCCEEDED(HW.pDevice->GetRenderTargetData(back, copy)) && SUCCEEDED(copy->LockRect(&rect, NULL, D3DLOCK_READONLY))) {
			string128	name;
			sprintf_s	(name, "srm_preview_%ux%u.tga", m_w, m_h);
			if (!WriteTga(name, (const u8*)rect.pBits, u32(rect.Pitch), desc.Width, desc.Height))
				Msg		("! %s: cannot write %s", kName, name);
			copy->UnlockRect	();
		}
		_RELEASE		(copy);
		_RELEASE		(back);
	}

	void Stop(LPCSTR why)
	{
		if (m_written && !m_aborted)
			WritePreview	();
		CloseVideo		();
		ReleaseTargets	();
		const u64 t0	= CPU::QPC();
		SRMVbbEnd		();
		const u32 us	= u32(Since(t0));
		Leave			();
		const u32 shown	= _max(u32(1), m_made > m_warm ? m_made - m_warm : 0), files = _max(u32(1), m_written);
		Msg				("%s: %s, %ux%u, written %u of %u, order errors %u, swap back %u us; mean of a rendered frame %u us "
			"without the files, lock %u us per file, file %u us", kName, why, m_w, m_h, m_written, m_frames, m_bad_order, us,
			u32((m_us_frame - m_us_file) / shown), u32(m_us_lock / files), u32(m_us_file / files));
		Msg				("%s: %u frames found the game paused or inactive", kName, m_idle);
		if (m_queued)
			Msg			("%s: per output frame: passes %u us on the processor, %u us with the card waited for (%u looks), read-back queued in %u us, "
				"hand-over to the encoder %u us", kName, u32(m_us_passes / m_queued), u32(m_us_waited / _max(u32(1), m_waited)), m_waited,
				u32(m_us_queue / m_queued), u32(m_us_hand / files));
		if (m_words & kCheck) {
			const struct { LPCSTR what; const SDiff& d; } kLooks[] = { { "sum on the processor", m_exact }, { "last sub-frame alone", m_last },
				{ "NV12 luma", m_luma }, { "NV12 chroma", m_chroma } };
			for (u32 i = 0; i < (Encodes() ? 4u : 2u); ++i)
				Msg		("%s: check, %s: equal %u, one code off %u, more %u, worst %u", kName, kLooks[i].what, kLooks[i].d.count[0], kLooks[i].d.count[1],
					kLooks[i].d.count[2], kLooks[i].d.worst);
		}
		Facts			("after");
	}

	// Also for a job that ends early: the video is good with what it has (I.10).
	void CloseVideo()
	{
		if (!m_enc.IsOpen())
			return;						// no encoder, or it has failed: what it wrote stays as .part.mp4
		const u64 t0	= CPU::QPC();
		if (!m_written)
			m_enc.Abort	();
		else if (m_enc.Finish())
			Msg			("%s: %s is closed, %u pictures, %u KiB, in %u ms", kName, m_video, u32(m_enc.PicturesWritten()), u32(m_enc.BytesWritten() / 1024),
				u32(Since(t0) / 1000));
		else
			Msg			("! %s: %s is not closed: %s", kName, m_video, m_enc.Error());
	}

	void Leave()
	{
		if (m_unpause)
			Device.Pause	(FALSE, TRUE, TRUE, "srm_demos_test_vbb");
		m_unpause		= false;
		m_swapped		= false;
		g_srm_run_inactive	= FALSE;
		SetWindowLongPtr	(Device.m_hWnd, GWLP_WNDPROC, (LONG_PTR)s_window_proc);
		SRMFrameHostSet		(NULL);
		SRMDemoExclusiveSet	(NULL);
	}

	u32				m_w, m_h, m_sub, m_frames, m_warm, m_fail, m_words, m_idle;
	u32				m_made, m_queued, m_written, m_bad_order;	// rendered frames; output frames given to the ring, written
	bool			m_open, m_film, m_unpause, m_swapped, m_aborted, m_failed, m_focus_said;
	u64				m_film_us, m_t0, m_preview, m_us_frame, m_us_lock, m_us_file;
	IGame_Level*	m_level;
	string128		m_level_name;								// no shared_str: this object outlives the string container
	CSrmReadback	m_ring;

	srmd::CSrmQuad			m_quad;
	srmd::CSrmAccum			m_accum;
	srmd::CSrmFramePasses	m_passes;						// none registered
	srmd::CSrmPack			m_pack;
	srmd::CSrmEncClient		m_enc;
	string128				m_video;
	unsigned char			m_table[3][256];
	IDirect3DQuery9*		m_query;
	u64						m_us_passes, m_us_waited, m_us_queue, m_us_hand;
	u32						m_waited;

	// check
	u32						m_look, m_step;					// the last frame that was looked at; rows from one to the next
	IDirect3DSurface9*		m_look_surface;
	float*					m_sum;
	u8*						m_row;
	float					m_linear[256];
	SDiff					m_exact, m_last, m_luma, m_chroma;
};

CVbbTest	s_vbb_test;		// static: what no constructor sets is zero, so it is not running

class CCC_SrmTestVbb : public IConsole_Command
{
public:
	CCC_SrmTestVbb(LPCSTR name) : IConsole_Command(name) {}
	void Execute(LPCSTR args) override
	{
		SSrmTimerFacts timer;
		SpeedrunTimerGetFacts(timer);
		u32 w, h, subframes, frames, fail = eSrmVbbFailNone, words = 0;
		int at = 0;
		bool known = sscanf(args, "%u %u %u %u%n", &w, &h, &subframes, &frames, &at) == 4;
		string32 word;
		for (int length = 0; known && sscanf(args + at, "%31s%n", word, &length) == 1; at += length) {
			known = false;
			for (u32 i = 0; i < 4; ++i)
				if (!xr_strcmp(word, kWord[i])) {
					words	|= 1 << i;
					known	= true;
				}
			for (u32 i = eSrmVbbFailMemory; i <= eSrmVbbFailCheck; ++i)
				if (!xr_strcmp(word, kFail[i])) {
					fail	= i;
					known	= true;
				}
		}
		if (!known || w > 16384 || h > 16384 || subframes < 1 || subframes > 64 || frames > kMaxFrames)
			InvalidSyntax();
		else if (g_srm_frame_host)
			Msg("! %s: a frame host runs already", cName);
		else if (!g_pGameLevel || !g_pGameLevel->bReady || Device.dwPrecacheFrame || g_loading_events.size())
			Msg("! %s: no loaded level", cName);
		else if (timer.state & 2)
			Msg("! %s: the timer runs; timer_reset first", cName);
		else if (SRMDemoExclusiveOwner() || !SRMDemoExclusiveSet(kOwner))
			Msg("! %s: %s holds the game", cName, SRMDemoExclusiveOwner());
		else
			s_vbb_test.Start(w, h, subframes, frames, fail, words);
	}
	void Save(IWriter*) override {}
	void Info(TInfo& I) override { strcpy_s(I, "<w> <h> <subframes> <frames> [enc] [check] [still] [fp16] [fail_memory|fail_pair|fail_check]: harness only, the live game through the virtual back buffer"); }
};

}	// namespace

// Called by SRMDemoRegisterCommands (rec/SrmDemoConsole.cpp).
void SRMVbbRegisterCommands()
{
	if (!SRMTestFlag())
		return;
	CMD1(CCC_SrmTestVbb,	"srm_demos_test_vbb");
}
