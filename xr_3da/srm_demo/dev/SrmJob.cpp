// The render job of a demo, the side of the exe (SRMRenderJob.h, design 2026-12-14-srm-demos, I.3 to I.10).

#include "stdafx.h"

#include "SrmAccum.h"
#include "SrmColour.h"
#include "SrmPack.h"
#include "SrmReadback.h"
#include "SrmSink.h"
#include "SrmVirtualBB.h"
#include "../SRMFrameHost.h"
#include "../SRMRenderJob.h"
#include "../../GameFont.h"
#include "../../x_ray.h"

extern ENGINE_API Fvector2	g_current_font_scale;

namespace srm_job {

using namespace srmd;

u64 since_us(u64 from)	{ return (CPU::QPC() - from) * u64(1000000) / CPU::qpc_freq; }

const u64	kTitleUs	= 1000000;

class CJob : public ISrmRenderJob, public ISrmVbbClient
{
public:
	BOOL Start(const SSrmJobSetup& setup, ISrmJobScene* scene, string256& error) override
	{
		if (m_phase != eIdle) {
			strcpy_s	(error, "a render job runs already");
			return FALSE;
		}
		m_setup			= setup;
		m_scene			= scene;
		m_mark[0]		= m_hint[0] = m_why[0] = 0;
		if (setup.mark)
			strncpy_s	(m_mark, setup.mark, _TRUNCATE);
		m_setup.mark	= m_mark;
		m_frames		= setup.frames;
		m_taken = m_queued = m_written = 0;
		m_planned = m_lost = m_bad = false;
		m_us_passes = m_us_lock = m_us_hand = m_us_sound = 0;
		m_sink			= setup.pictures ? (ISrmSink*)&m_sink_seq : &m_sink_enc;

		SSinkSetup		to;
		ZeroMemory		(&to, sizeof(to));
		const SEncSettings settings	= { setup.width, setup.height, setup.fps_num, setup.fps_den, setup.codec, setup.encoder == 2,
			u32(setup.fragmented ? ENC_FRAGMENTED_MP4 : ENC_MP4), u32(setup.quality ? ENC_QUALITY : ENC_MEAN_BITRATE), setup.quality, setup.bitrate_kbps,
			setup.gop_frames, setup.profile, setup.wav || setup.pictures ? 0 : setup.sound_rate, setup.sound_kbps };
		to.settings		= settings;
		to.wav_rate		= setup.wav || setup.pictures ? setup.sound_rate : 0;
		to.try_hardware	= setup.encoder == 0;
		wcscpy_s		(to.path, setup.path);
		if (!setup.pictures)
			if (LPCSTR const wrong = EncSettingsError(settings)) {
				strcpy_s(error, wrong);
				return FALSE;
			}
		if (!EncoderPath(to.encoder)) {
			strcpy_s	(error, "the path of the game is too long");
			return FALSE;
		}

		// The largest single block: the mapping to the encoder and 64 MiB beside it, or one BGRA picture (I.5).
		Facts			("before");
		const u32 largest	= setup.pictures ? CSrmReadback::FrameBytes(setup.width, setup.height) : EncMappingSize(settings) + (64u << 20);
		if (!SRMVbbBegin(setup.width, setup.height, largest, this, error))
			return FALSE;
		SrmPassError problem	= "";
		if (!CreateTargets(problem)) {
			strcpy_s	(error, problem);
			ReleaseTargets	();
			SRMVbbEnd	();
			return FALSE;
		}
		if (m_sink->Open(to) == ENC_POLL_FAILED) {
			_snprintf_s	(error, _TRUNCATE, "%s", m_sink->Error());
			m_sink->Drop	();
			ReleaseTargets	();
			SRMVbbEnd	();
			return FALSE;
		}
		m_phase			= eOpening;
		GetWindowText	(Device.m_hWnd, m_title, sizeof(m_title));
		m_start			= m_titled = CPU::QPC();
		m_clock			= 0;
		Facts			("inside");
		return TRUE;
	}

	u32 Poll() override
	{
		if (m_phase == eOpening)
			switch (m_sink->Opened()) {
			case ENC_POLL_FAILED:	return Failed();
			case ENC_POLL_WAIT:		return Wait();
			default:
				m_phase		= eRunning;
				m_clock		= CPU::QPC();
				Msg			("srm render: opened by %s in %u ms, sub-frames: %s", m_sink->What(), u32(since_us(m_start) / 1000),
					m_accum.Mode() == ACCUM_DIRECT ? "no sum" : m_accum.Mode() == ACCUM_FP32 ? "FP32" : "FP16");
			}
		if (m_phase == eRunning) {
			if (m_lost || m_bad)
				m_ring.Release	();					// what it holds is gone; the film ends with the last picture that was written
			else
				// One place of the ring has to be free before the next picture can be finished.
				while (m_ring.Ready(m_queued >= m_frames)) {
					const EEncPoll room	= m_sink->Room();
					if (room == ENC_POLL_WAIT)
						return Wait	();
					if (room == ENC_POLL_FAILED || !WriteOldest())
						return m_bad ? Poll() : Failed();
				}
			Title			();
			if (!m_lost && !m_bad && m_queued < m_frames)
				return SRM_JOB_RENDER;
			m_sink->Close	();
			m_phase			= eClosing;
		}
		if (m_phase == eClosing)
			switch (m_sink->Closed()) {
			case ENC_POLL_FAILED:	return Failed();
			case ENC_POLL_WAIT:		return Wait();
			default:				m_phase = eDone;
			}
		return m_phase == eDone ? SRM_JOB_DONE : SRM_JOB_FAILED;
	}

	u32 Taken() const override	{ return m_taken; }

	void Plan(const SSrmJobPlan& plan) override
	{
		m_plan			= plan;
		m_planned		= true;
	}

	void Stop(LPCSTR why) override
	{
		if (m_phase != eOpening && m_phase != eRunning)
			return;
		m_frames		= m_queued;
		if (why)
			strncpy_s	(m_why, why, _TRUNCATE);
	}

	void End() override
	{
		if (m_phase == eIdle)
			return;
		if (m_phase != eDone && m_phase != eFailed)
			m_sink->Drop	();
		ReleaseTargets	();
		SRMVbbEnd		();							// nothing after a device reset
		SetWindowText	(Device.m_hWnd, m_title);
		m_phase			= eIdle;
		const u32 n		= _max(u32(1), m_written);
		Msg				("srm render: %u pictures of %u, %u sub-frames and warm-up pictures; per picture: passes %u us on the processor, lock %u us, "
			"hand-over %u us, sound %u us", m_written, m_setup.frames, m_taken, u32(m_us_passes / n), u32(m_us_lock / n), u32(m_us_hand / n),
			u32(m_us_sound / n));
		Facts			("after");
	}

	BOOL Running() const override	{ return m_phase != eIdle; }

	void State(SSrmJobState& out) const override
	{
		out.frame		= m_written;
		out.frames		= m_setup.frames;
		out.bytes		= m_phase == eIdle ? 0 : m_sink->Bytes();
		out.fps			= Fps();
		strcpy_s		(out.message, m_why);
	}

	void Hint(LPCSTR text) override	{ strncpy_s(m_hint, text ? text : "", _TRUNCATE); }

	// ISrmVbbClient. The order of SrmFramePass.h.
	void OnVbbScene() override
	{
		// The picture of a loading screen; or the file is not open yet: a picture that cannot be kept does not count as
		// taken, so the host plans it again.
		if (!m_planned || !g_srm_frame_plan || m_lost || m_bad || m_phase != eRunning)
			return;
		m_planned		= false;
		++m_taken;
		if ((g_srm_frame_plan->flags & SRM_FRAME_WORLD) && g_srm_frame_plan->effectors.Any() && g_srm_effectors_error[0]) {
			m_bad = true;
			strncpy_s(m_why, g_srm_effectors_error, _TRUNCATE);
			return;
		}
		if (!m_plan.n)
			return;										// warm-up
		const u64 t0	= CPU::QPC();
		SSrmPassContext context;
		ZeroMemory		(&context, sizeof(context));
		if (m_passes.Any(SRM_PASS_SUBFRAME) || m_passes.Any(SRM_PASS_SUM) || m_passes.Any(SRM_PASS_PICTURE)) {
			SRMPassContextFill	(context, m_plan.cut != FALSE);
			context.jitter_x	= m_plan.jitter_x;
			context.jitter_y	= m_plan.jitter_y;
			context.film_us		= m_plan.film_us;
			context.subframe	= m_plan.k;
			context.subframes	= m_plan.n;
			context.seed		= m_plan.seed;
		}
		const bool first	= m_plan.k == 0;
		bool ok			= m_quad.Begin() && (!first || m_accum.Count(m_plan.n)) &&
			m_accum.Add(m_passes.Run(SRM_PASS_SUBFRAME, context, SRMVbbColour()), first);
		const bool full	= ok && m_accum.Full();
		if (full)
			ok			= m_accum.Resolve(m_passes.Run(SRM_PASS_SUM, context, m_accum.Sum()));
		m_quad.End		();
		RCache.OnFrameEnd	();
		if (full && ok) {
			// The table after the 2D list, as the ramp lay over the whole screen of the player; the mark is ours.
			Overlay		();
			if (m_accum.Final() != m_accum.Result()) {	// else the table is the identity
				ok		= m_quad.Begin() && m_accum.Finish();
				m_quad.End	();
				RCache.OnFrameEnd	();
			}
			if (ok)
				Mark	();
			ok			= ok && m_quad.Begin();
			IDirect3DTexture9* const picture	= ok ? m_passes.Run(SRM_PASS_PICTURE, context, m_accum.Final()) : NULL;
			ok			= picture && Copy(picture);
			m_quad.End	();
			RCache.OnFrameEnd	();
		}
		RCache.set_RT	(HW.pBaseRT);
		RCache.set_ZB	(HW.pBaseZB);
		ok				= ok && (!full || m_ring.Queue(m_queued));
		m_us_passes		+= since_us(t0);
		if (!ok) {
			m_bad		= true;
			strcpy_s	(m_why, "the passes of a picture failed");
		} else if (full)
			++m_queued;
	}

	void OnVbbAbort() override
	{
		ReleaseTargets	();
		m_lost			= true;
		strcpy_s		(m_why, "the graphics device was reset");
	}

	IDirect3DSurface9* OnVbbPreviewSource(IDirect3DSurface9* colour) override
	{
		return g_srm_frame_plan && m_queued && m_accum.FinalSurface() ? m_accum.FinalSurface() : colour;
	}

	void OnVbbPreview(IDirect3DSurface9*, const RECT&) override
	{
		CGameFont* const font	= pApp ? pApp->pFontSystem : NULL;
		if (!font)
			return;
		string512		line;
		Line			(line);
		font->SetColor	(color_rgba(255, 255, 255, 255));
		font->SetAligment	(CGameFont::alLeft);
		font->Out		(8.f, 8.f, "%s", line);
		font->OnRender	();
	}

private:
	enum EPhase { eIdle, eOpening, eRunning, eClosing, eDone, eFailed };

	static u32 Wait()
	{
		Sleep			(1);							// nothing to render: the messages of the window go on
		return SRM_JOB_WAIT;
	}

	u32 Failed()
	{
		strncpy_s		(m_why, m_sink->Error(), _TRUNCATE);
		m_sink->Drop	();
		m_phase			= eFailed;
		return SRM_JOB_FAILED;
	}

	// The helper lies beside the exe.
	static bool EncoderPath(wchar_t (&exe)[kEncPathChars])
	{
		const DWORD length	= GetModuleFileNameW(NULL, exe, kEncPathChars);
		wchar_t* const name	= length && length < kEncPathChars ? wcsrchr(exe, L'\\') : NULL;
		const u32 room	= name ? u32(exe + kEncPathChars - (name + 1)) : 0;
		return room >= 16 && !wcscpy_s(name + 1, room, L"srm_encode.exe");
	}

	bool CreateTargets(SrmPassError& error)
	{
		const D3DFORMAT format	= HW.Caps.fTarget;
		const u32 w		= m_setup.width, h = m_setup.height;
		unsigned char	table[3][256];
		GammaLut		(m_setup.gamma, m_setup.brightness, m_setup.contrast, table, NULL);
		for (u32 c = 0; m_setup.log_table && c < 3; ++c) {
			char		hex[513];
			for (u32 i = 0; i < 256; ++i)
				sprintf_s	(hex + i * 2, 3, "%02x", table[c][i]);
			Msg			("srm render: gamma table %c %s", "rgb"[c], hex);
		}
		if (!m_quad.Create(HW.pDevice, error) || !m_accum.Create(m_quad, w, h, format, m_setup.most, table, AccumLeast(m_passes, false), error) ||
				!m_passes.Init(HW.pDevice, w, h, format, m_accum.SumFormat(), error))
			return false;
		unsigned texels	= w, rows = h;
		if (m_sink->Nv12() && (!m_pack.Create(m_quad, w, h, error) || !PackTargetSize(w, h, texels, rows)))
			return false;
		if (!m_ring.Create(texels, rows, m_sink->Nv12() ? D3DFMT_A8R8G8B8 : format)) {
			strcpy_s	(error, "no memory for the read-back surfaces");
			return false;
		}
		const u32 most	= MixSamplesMost(m_setup.sound_rate, m_setup.fps_num, m_setup.fps_den);
		m_sound			= xr_alloc<float>(most * 2);
		m_pcm			= xr_alloc<short>(most * 2);
		return true;
	}

	void ReleaseTargets()
	{
		m_ring.Release	();
		m_passes.Release();
		m_pack.Release	();
		m_accum.Release	();
		m_quad.Release	();
		xr_free			(m_sound);
		xr_free			(m_pcm);
	}

	bool Copy(IDirect3DTexture9* picture)
	{
		if (m_sink->Nv12())
			return m_pack.Run(picture, m_ring.Target());
		IDirect3DSurface9* from	= NULL;
		const bool ok	= SUCCEEDED(picture->GetSurfaceLevel(0, &from)) && SUCCEEDED(HW.pDevice->StretchRect(from, NULL, m_ring.Target(), NULL, D3DTEXF_NONE));
		_RELEASE		(from);
		return ok;
	}

	// RCache gets a picture of the job as its target, for the engine's drawing code.
	void Target(IDirect3DSurface9* surface)
	{
		RCache.set_RT	(surface);
		RCache.set_ZB	(NULL);
		const D3DVIEWPORT9 all	= { 0, 0, m_setup.width, m_setup.height, 0.f, 1.f };
		HW.pDevice->SetViewport	(&all);
	}

	// The recorded 2D list, onto the resolved picture: the gamma table comes after it.
	void Overlay()
	{
		Target			(m_accum.ResultSurface());
		if (m_plan.overlay)
			m_scene->JobOverlay	();
		RCache.OnFrameEnd	();
	}

	// The mark, onto the final picture: after the table, it is not the player's.
	void Mark()
	{
		CGameFont* const font	= pApp ? pApp->pFontSystem : NULL;
		if (!m_mark[0] || !font)
			return;
		Target			(m_accum.FinalSurface());
		font->SetColor	(color_rgba(255, 255, 255, 160));
		font->SetAligment	(CGameFont::alLeft);
		// As in a window of 1280x720. The scale of the font acts on both sides of a letter, its height on one.
		const float scale	= float(m_setup.height) / 720.f;
		const Fvector2 before	= g_current_font_scale;
		g_current_font_scale.set	(scale, scale);
		font->Out		(float(m_setup.width) - (8.f + font->SizeOf_(m_mark)) * scale, 8.f * scale, "%s", m_mark);
		font->OnRender	();
		g_current_font_scale	= before;
		RCache.OnFrameEnd	();
	}

	bool WriteOldest()
	{
		CSrmReadback::SFrame frame;
		const u64 t0	= CPU::QPC();
		if (!m_ring.Lock(frame)) {
			m_bad		= true;
			strcpy_s	(m_why, "a picture could not be read back");
			return false;
		}
		const u64 t1	= CPU::QPC();
		bool ok			= true;
		if (m_setup.sound_rate) {
			const u32 n	= u32(MixSamplesUpTo(m_written + 1, m_setup.sound_rate, m_setup.fps_num, m_setup.fps_den) -
				MixSamplesUpTo(m_written, m_setup.sound_rate, m_setup.fps_num, m_setup.fps_den));
			m_scene->JobSound	(m_sound, n);
			FloatToS16	(m_sound, m_pcm, int(n * 2));
			ok			= m_sink->Sound(m_pcm, n);
		}
		const u64 t2	= CPU::QPC();
		ok				= ok && m_sink->Picture(frame.bytes, frame.pitch, m_written);
		m_ring.Unlock	();
		m_us_lock		+= (t1 - t0) * u64(1000000) / CPU::qpc_freq;
		m_us_sound		+= (t2 - t1) * u64(1000000) / CPU::qpc_freq;
		m_us_hand		+= since_us(t2);
		m_written		+= ok;
		return ok;
	}

	float Fps() const
	{
		const u32 ms	= m_clock ? u32(since_us(m_clock) / 1000) : 0;
		return ms ? float(m_written) * 1000.f / float(ms) : 0.f;
	}

	// r1  frame 1234 / 7200  17 %   3.2 fps   ETA 31 min   1.2 GiB   Esc = cancel
	void Line(string512& out) const
	{
		const float fps	= Fps();
		const u32 total	= _max(u32(1), m_setup.frames), mib = u32(m_sink->Bytes() >> 20);
		const u32 left	= fps > 0.f ? iFloor(float(total - _min(total, m_written)) / fps) : 0;
		string64		eta;
		if (fps <= 0.f)	strcpy_s	(eta, "-");
		else if (left < 60)	sprintf_s	(eta, "%u s", left);
		else			sprintf_s	(eta, "%u min", (left + 59) / 60);
		_snprintf_s		(out, _TRUNCATE, "%s  frame %u / %u  %u %%   %.1f fps   ETA %s   %u MiB   %s", m_setup.title, m_written, m_setup.frames,
			u32(u64(m_written) * 100 / total), fps, eta, mib, m_hint[0] ? m_hint : "Esc = cancel");
	}

	void Title()
	{
		if (since_us(m_titled) < kTitleUs)
			return;
		m_titled		= CPU::QPC();
		string512		line;
		Line			(line);
		SetWindowText	(Device.m_hWnd, line);
	}

	static void Facts(LPCSTR when)
	{
		SSrmVbbMemory	m;
		SRMVbbMemory	(m);
		Msg				("srm render: %s: free %u MiB, largest block %u MiB, video memory %u MiB", when, m.free_mib, m.largest_mib, m.video_mib);
	}

	EPhase				m_phase;
	SSrmJobSetup		m_setup;
	ISrmJobScene*		m_scene;
	SSrmJobPlan			m_plan;
	bool				m_planned, m_lost, m_bad;
	u32					m_frames, m_taken, m_queued, m_written;		// wanted now; scenes that came; given to the ring; in the file
	string64			m_mark, m_hint;
	string256			m_why;
	string256			m_title;
	u64					m_start, m_clock, m_titled;
	u64					m_us_passes, m_us_lock, m_us_hand, m_us_sound;
	float*				m_sound;
	short*				m_pcm;

	CSrmReadback		m_ring;
	CSrmQuad			m_quad;
	CSrmAccum			m_accum;
	CSrmFramePasses		m_passes;			// none registered in version 1
	CSrmPack			m_pack;
	ISrmSink*			m_sink;
	CSrmSinkSeq			m_sink_seq;
	CSrmSinkEnc			m_sink_enc;
};

CJob	s_job;		// static: what no constructor sets is zero, so it is idle

}	// namespace srm_job

ENGINE_API ISrmRenderJob& SRMRenderJob()
{
	return srm_job::s_job;
}
