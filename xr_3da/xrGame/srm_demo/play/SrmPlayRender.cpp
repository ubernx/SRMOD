// The render job of the open demo, the game's side (SrmPlayRender.h, design 2026-12-14-srm-demos, I.4, I.9, I.10). Part of
// SrmGameUnitJob.cpp.

#include "SrmPlayRender.h"
#include "SrmEffectorRuntime.h"
#include "SrmFilm.h"
#include "SrmSession.h"
#include "../ed/SrmEdCamera.h"
#include "../ed/SrmEdHost.h"
#include "../ed/SrmEdCommands.h"
#include "../ed/SrmEdProject.h"
#include "../../MainMenu.h"
#include "../../../srm_demo/SRMDemoFacts.h"
#include "../../../srm_demo/SRMRenderJob.h"
#include "../../../srm_demo/format/SrmIndex.h"
#include "../../../srm_demo/format/SrmRecordsWorld.h"
#include "../../../XR_IOConsole.h"
#include "../../../xr_ioc_cmd.h"
#include "../../../xr_input.h"
#include "../../../../xrSound/SrmMixerHost.h"

namespace srmd { namespace play { namespace render_detail {

LPCSTR const	c_log			= "srm render:";
const int		c_uploads		= 2;			// warm-up pictures that stand: textures and buffers come with them
const int		c_warm			= 60;			// I.4: the second before the first picture, exposure and bloom settle
const s64		c_warm_us		= 1000000 / c_warm;
const u32		c_show_us		= 100000;		// the most that a picture moves the renderer by (SSrmFramePlan::show_dt)
const u64		c_preview_us	= 250000;		// real time between two pictures in the window
const u64		c_ask_us		= 3000000;		// Esc asks, Esc within this time cancels
const u32		c_groups_timer	= 0x00003800;	// G.7: what any view but the first person shows of the recorded 2D list

struct STestGamma { bool on; float gamma, brightness, contrast; };
STestGamma		s_test_gamma	= { false, 1.f, 1.f, 1.f };		// RenderTestGamma

u64 now_us()
{
	const u64 t = CPU::QPC(), f = CPU::qpc_freq;
	return t / f * 1000000 + t % f * 1000000 / f;
}

// What the cameras ask of the demo (SrmEdCamera.h). The reader has no track of the actor yet: views that go by it
// answer "nothing", and the recorded camera stands in.
class CModel : public ed::IEdModel
{
public:
	virtual void	Info			(ed::SEdInfo& out) const
	{
		ZeroMemory		(&out, sizeof(out));
		out.length_us	= s64(Session().Length());
	}
	virtual int		SegmentCount	() const		{ return int(Session().Reader().SegmentCount()); }
	virtual void	Segment			(int i, ed::SEdSegment& out) const
	{
		SSrmSegment s;
		Session().Reader().Segment	(u32(i), s);
		out.kind		= int(s.kind);
		out.t0_us		= s64(s.t0_us);
		out.t1_us		= s64(s.t1_us);
		strcpy_s		(out.level, s.level);
		out.installed	= true;
	}
	virtual bool	RecCamera		(int64_t t_us, ed::SEdRecCamera& out) const
	{
		SSrmCamSample c;
		out.present		= t_us >= 0 && Session().Reader().Camera(u64(t_us), c);
		if (!out.present)
			return false;
		Fmatrix m;								// right, top and direction are its rows (CSrmSession::PlaceCamera)
		m.rotation		(c.rot);
		CopyMemory		(out.pos, &c.pos, sizeof(out.pos));
		CopyMemory		(out.dir, &m.k, sizeof(out.dir));
		CopyMemory		(out.top, &m.j, sizeof(out.top));
		out.fov			= c.fov;
		out.aspect		= c.aspect;
		return true;
	}
	virtual void	CameraSpan		(int64_t t_us, int64_t reach_us, int64_t& t0_us, int64_t& t1_us) const
	{
		u64 t0 = u64(t_us), t1 = u64(t_us);
		if (t_us >= 0)
			Session().Reader().CameraSpan(u64(t_us), u64(_max(reach_us, int64_t(0))), t0, t1);
		t0_us			= s64(t0);
		t1_us			= s64(t1);
	}
	virtual int64_t	DemoOfFile		(int64_t t_us) const	{ return t_us >= 0 && Session().Owns() ? s64(Session().Reader().PacedUs(u64(t_us))) : t_us; }
	virtual int64_t	FileOfDemo		(int64_t t_us) const	{ return t_us >= 0 && Session().Owns() ? s64(Session().Reader().FileUs(u64(t_us))) : t_us; }
	virtual int		MarkCount		() const										{ return 0; }
	virtual void	Mark			(int, ed::SEdMark&) const						{}
	virtual int64_t	ShownTime		() const										{ return s64(Session().Time()); }
	virtual bool	Busy			(float*) const									{ return !Session().Showing(); }
	virtual bool	Actor			(int64_t, ed::SEdActor& out) const				{ out.present = false; return false; }
	virtual bool	Target			(int, const char*, int, int64_t, float*) const	{ return false; }
	virtual bool	Pick			(const float*, const float*, int64_t, ed::SEdPick&) const	{ return false; }
	virtual float	RayStatic		(const float*, const float*, float max_dist) const	{ return max_dist; }
	virtual void	Show			(int64_t)										{}
	virtual void	SetHud			(uint32_t, bool)								{}
	virtual void	SetSound		(bool)											{}
	virtual void	StartRender		(const ed::SEdProject&, int, const ed::SEdRenderParams&)	{}
	virtual void	CancelRender	()												{}
	virtual void	Job				(ed::SEdJob&) const								{}
	virtual void	RenderCheck		(const ed::SEdProject&, int, const ed::SEdRenderParams&, ed::SEdRenderCheck&)	{}
	virtual void	StartFrame		(const ed::SEdProject&, int, int64_t, const ed::SEdRenderParams&)	{}
	virtual void	StartCheck		()												{}
	virtual bool	CheckText		(char*, size_t) const							{ return false; }
	virtual bool	ReadFile		(int, const char*, std::string&)				{ return false; }
	virtual bool	WriteFile		(int, const char*, const std::string&, bool)			{ return false; }
	virtual int		ListFiles		(int, char (*)[64], int)						{ return 0; }
	virtual void	CloseDemo		()												{}
};

// One camera of the film.
struct SView
{
	ed::SEdCamOut	cam;
	bool			known;			// else the demo has no camera there (a loading screen)
	bool			first;			// the picture of the player's own eyes
	bool			recorded;		// the listener goes with the player: the recorded occlusion of a sound holds
};

class CRender : public ISrmFrameHost, public ISrmJobScene, public IMixView, public IMixDemo
{
public:
	CRender() : m_phase(eIdle), m_frames_done(0), m_mixer(NULL), m_interval(NULL)	{ ZeroMemory(&m_last, sizeof(m_last)); }

	bool			Running		() const		{ return m_phase != eIdle; }

	bool Start(const ed::SEdProject& project, int range, const ed::SEdRenderParams& r, string256& why)
	{
		const char* wrong	= "";
		SSrmDemoInfo info;
		if (Running())
			return Refuse	(why, "a render job runs already");
		if (!Session().Showing())
			return Refuse	(why, "no demo is open, or its level is still loading");
		if (range < 0 || range >= int(project.ranges.size()))
			return Refuse	(why, "the project has no such range");
		Session().Reader().Info	(info);
		if (memcmp(project.take_id, info.take_id, sizeof(info.take_id)))
			return Refuse	(why, "the project belongs to another demo");
		if (!ed::EdRenderParamsValid(r, &wrong))
			return Refuse	(why, wrong);
		if (r.output == ed::eOutFfmpeg || r.output == ed::eOutPng || r.supersample != 1)
			return Refuse	(why, "this version renders mp4 files and TGA pictures, without supersampling");
		const ed::SEdRange& part	= project.ranges[range];
		if (part.t_in < 0 || part.t_out <= part.t_in || part.t_out > s64(info.length_us))
			return Refuse	(why, "the range lies outside of the demo");

		// Gaps are never shown (the machine slept), loading segments as the parameters say (I.1).
		std::vector<SFilmCut> cut;
		for (u32 i = 0, n = Session().Reader().SegmentCount(); i < n; ++i)
		{
			SSrmSegment s;
			Session().Reader().Segment	(i, s);
			if (s.kind == srmd::SEG_GAP || (s.kind == srmd::SEG_LOADING && r.loads == ed::eLoadsCut))
			{
				const SFilmCut c	= { s64(s.t0_us), s64(s.t1_us) };
				cut.push_back	(c);
			}
		}
		if (!m_film.Build(part.t_in, part.t_out, project.speed.empty() ? NULL : &project.speed[0], int(project.speed.size()),
				cut.empty() ? NULL : &cut[0], int(cut.size()), u32(r.fps_num), u32(r.fps_den), r.shutter_deg))
			return Refuse	(why, "nothing of the range is left to render");
		if (m_film.Frames() > 100000000)
			return Refuse	(why, "the range has too many pictures");

		m_project		= project;
		m_params		= r;
		// Only this range stays: the cameras take the view of the first range that holds the time.
		ed::SEdRange only	= part;
		only.t_in		= 0;							// also in the warm-up, which shows the second before the range
		only.t_out		= s64(info.length_us);
		if (only.fallback_view == ed::eViewFree)				// it belongs to the editor window, no project has one
		{
			only.fallback_view	= ed::eViewFirst;
			Msg				("%s a project holds no free camera: '%s' is rendered with the recorded one", c_log, only.name);
		}
		m_project.ranges.assign	(1, only);
		CopyMemory		(m_take, info.take_id, sizeof(m_take));
		m_state			= ed::SEdState();
		ed::EdViewDefaults	(m_state.view);
		m_state.view.active	= ed::eViewPath;				// the shots of the project, else the view of the range
		m_aspect		= float(r.width) / float(r.height);
		m_least			= r.subframes;
		m_most			= r.subframes > 1 ? _max(r.subframes, r.fast_subframes) : 1;

		ZeroMemory		(&m_setup, sizeof(m_setup));
		m_setup.width	= u32(r.width);			m_setup.height	= u32(r.height);
		m_setup.fps_num	= u32(r.fps_num);		m_setup.fps_den	= u32(r.fps_den);
		m_setup.frames	= u32(m_film.Frames());	m_setup.most	= u32(m_most);
		m_setup.gamma = m_setup.brightness = m_setup.contrast = 1.f;
		if (r.gamma == ed::eGammaRecorded && s_test_gamma.on)	// srm_demos_test_gamma: the fixtures were recorded in a window
		{
			m_setup.gamma		= s_test_gamma.gamma;
			m_setup.brightness	= s_test_gamma.brightness;
			m_setup.contrast	= s_test_gamma.contrast;
			m_setup.log_table	= TRUE;
			Msg				("%s test gamma %g %g %g in place of the recorded one", c_log, m_setup.gamma, m_setup.brightness, m_setup.contrast);
		}
		else if (r.gamma == ed::eGammaRecorded && info.fullscreen)	// a ramp does nothing in a window
		{
			m_setup.gamma		= info.gamma;
			m_setup.brightness	= info.brightness;
			m_setup.contrast	= info.contrast;
		}
		else if (r.gamma == ed::eGammaCurrent)	// as rs_c_gamma and the like stand now, in a window too
		{
			Fcolor			balance;
			Device.Gamma.GetIP	(m_setup.gamma, m_setup.brightness, m_setup.contrast, balance);
		}
		m_setup.pictures	= r.output == ed::eOutTga;
		m_setup.codec		= r.codec == ed::eCodecHevc ? 2 : 1;
		m_setup.encoder		= r.codec == ed::eCodecHevc ? 2 : u32(r.encoder);		// HEVC: hardware only
		m_setup.profile		= r.profile == ed::eProfileMain ? 77 : 100;
		m_setup.fragmented	= r.container == ed::eContainerFragmented;
		m_setup.quality		= r.rate_mode == ed::eRateQuality ? u32(r.qp) : 0;
		m_setup.bitrate_kbps	= u32(r.bitrate_kbps);
		m_setup.gop_frames	= u32(clampr(s64(r.gop_ms) * r.fps_num / (s64(r.fps_den) * 1000), s64(1), s64(2400)));
		m_setup.sound_rate	= r.audio == ed::eAudioOff ? 0 : u32(r.audio_rate);
		m_setup.sound_kbps	= u32(r.audio_kbps);
		m_setup.wav			= r.audio == ed::eAudioWav;
		m_setup.mark		= r.mark_tas && SRMDemoToolFeatures(info.features) ? "TAS" : NULL;
		strncpy_s		(m_setup.title, part.name, _TRUNCATE);
		if (!Name(part.name, why))
			return false;

		m_frame			= m_step = m_limit = m_engine_us = m_film_us = m_cam_us = m_world_us = 0;
		m_k = m_warm = m_fewest = m_largest = 0;
		m_n				= 1;
		m_piece			= -1;
		m_shot			= -1;
		m_shown.Cut		();
		m_rewarm		= true;
		m_world = m_cut = m_render = m_sent = m_cancel = false;
		m_taken = m_frames_done = m_voices = m_missing = m_left_out = m_mask = 0;
		m_preview_us = m_ask_us = m_sum = 0;
		m_move			= 0.f;
		m_why[0]		= 0;
		m_stood_us		= Session().Time();
		m_phase			= eBefore;
		ZeroMemory		(&m_last, sizeof(m_last));
		m_last.frames	= m_film.Frames();
		if (Device.Paused())
			Device.Pause	(FALSE, TRUE, TRUE, "srm_render");
		Console->Hide	();								// it would lie in the film
		if (MainMenu()->IsActive())
			Console->Execute	("main_menu off");
		Session().SetView	(eViewRecorded);
		m_hud_model		= Session().HudModel();			// of the editor's view, which need not be the film's
		Session().SetHudModel	(m_project.hud_model);
		ed::PlaceHud			(m_project);
		Session().SetFront	(this);
		// I.10: the job goes on without the focus, and one that starts without it counts as active.
		g_srm_run_inactive	= TRUE;
		Device.OnWM_Activate	(WA_ACTIVE, 0);
		SetThreadExecutionState	(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED);
		Msg				("%s '%s': %u pictures of %dx%d at %d/%d, %d%s sub-frames, shutter %d", c_log, part.name, m_setup.frames, r.width, r.height,
			r.fps_num, r.fps_den, m_least, m_most > m_least ? " or more" : "", r.shutter_deg);
		return true;
	}

	void Cancel(LPCSTR why)
	{
		if (!Running())
			return;
		strncpy_s		(m_why, why, _TRUNCATE);
		m_cancel		= true;
	}

	void State(ed::SEdJob& out) const
	{
		out				= m_last;
		out.running		= Running();
		if (m_phase != eJob)
			return;
		SSrmJobState s;
		SRMRenderJob().State	(s);
		out.frame		= s.frame;
		out.fps			= s.fps;
	}

	LPCSTR File()
	{
		LPCWSTR const name	= wcsrchr(m_setup.path, L'\\');
		m_file[0]		= 0;
		if (name)
			_snprintf_s	(m_file, _TRUNCATE, "%S%s", name + 1, m_setup.pictures ? "_*.tga" : ".mp4");
		return m_file;
	}

	// The job is over, whatever its end: everything is as it was before it.
	void Leave(bool good, LPCSTR message)
	{
		if (!Running())
			return;
		SSrmJobState s;
		ZeroMemory		(&s, sizeof(s));
		if (m_phase == eJob)
		{
			SRMRenderJob().State	(s);
			SRMRenderJob().End		();
		}
		m_phase			= eIdle;
		if (m_mixer)
			m_mixer->Release	();
		m_mixer			= NULL;
		m_interval		= NULL;
		g_srm_run_inactive	= FALSE;
		const HWND window	= Device.m_hWnd;
		Device.OnWM_Activate	(MAKEWPARAM(GetForegroundWindow() == window ? WA_ACTIVE : WA_INACTIVE, IsIconic(window)), 0);
		SetThreadExecutionState	(ES_CONTINUOUS);
		Session().SetHud	(m_project.hud_groups);
		Session().SetHudModel	(m_hud_model);
		Session().SetHudPlace	(NULL);								// an open editor sets its own in every frame
		Session().SetFront	(NULL);
		Session().SetSpeed	(0.f);
		Session().Seek		(m_stood_us);
		m_last.frame	= s.frame;
		m_last.fps		= s.fps;
		string64		count;
		count[0]		= 0;
		if (m_most > m_least && m_frames_done)
			sprintf_s	(count, ", sub-frames %d to %d, mean %u.%u, largest step %.1f px", m_fewest, m_largest, u32(m_sum / m_frames_done),
				u32(m_sum * 10 / m_frames_done % 10), m_move);
		_snprintf_s		(m_last.message, _TRUNCATE, "%s%s%u pictures%s", message, message[0] ? ", " : "", s.frame, count);
		string_path		file;
		Left			(file);
		Msg				("%s%s '%s' %s: %s: %s", good ? "" : "! ", c_log, m_setup.title, good ? "done" : "failed", m_last.message, file);
		if (good && m_setup.sound_rate && !m_voices)
			Msg			("%s no sound in this part of the demo", c_log);
		if (m_left_out)
			Msg			("%s music left out", c_log);
		if (m_missing > m_left_out)
			Msg			("! %s %u sounds have no file in this installation and are silent", c_log, m_missing - m_left_out);
	}

	bool Key(int dik)
	{
		if (!Running())
			return false;
		if (dik == DIK_ESCAPE)
		{
			const u64 now	= now_us();
			if (m_ask_us && now - m_ask_us < c_ask_us)
				Cancel		("cancelled");
			m_ask_us	= now;
			SRMRenderJob().Hint	("Esc again = cancel");
		}
		return true;									// no console and no menu over a job
	}

	// ISrmFrameHost ----------------------------------------------------------------------------------------------------
	virtual void PlanFrame(SSrmFramePlan& plan)
	{
		CSrmSession& s	= Session();
		ISrmRenderJob& job	= SRMRenderJob();
		m_render		= false;
		if (m_phase == eJob)
		{
			if (m_cancel)
				job.Stop	(m_why);
			const u32 answer	= job.Poll();
			if (answer == SRM_JOB_DONE || answer == SRM_JOB_FAILED)
			{
				SSrmJobState end;
				job.State	(end);
				// A film that the user ended is good, one that the device ended is not.
				Leave		(answer == SRM_JOB_DONE && (m_cancel || !end.message[0]), end.message);
				s.PlanFrame	(plan);
				return;
			}
			if (m_sent && job.Taken() != m_taken)
				Next		();
			m_sent		= false;
			if (m_ask_us && now_us() - m_ask_us >= c_ask_us)
			{
				m_ask_us	= 0;
				job.Hint	(NULL);
			}
			if (answer == SRM_JOB_RENDER && m_frame >= m_film.Frames())
				job.Stop	("a picture was lost");				// else it would wait for that one for ever
			if (answer == SRM_JOB_WAIT || m_frame >= m_film.Frames())
			{
				Stand		(plan);
				return;
			}
		}
		else if (m_cancel)
		{
			Leave		(true, m_why);
			s.PlanFrame	(plan);
			return;
		}

		bool effect_cut = false;
		// The first sub-frame: what the session shows there decides the count of the others.
		if (!m_warm && !m_k)
		{
			m_place		= m_film.At(m_film.FilmTime(m_frame, 0, 1));
			m_limit		= Limit(m_place);
			m_step		= m_film.Step(m_frame);
			Show		(m_place.t_us, plan);
			if (!s.Showing())
			{
				m_rewarm	= true;							// the level of this segment is loaded first: the film stands
				plan.flags	= 0;
				return;
			}
			// A held picture can end inside a segment; keep this shutter on its first presentation.
			if (s.PictureHeld())
				m_limit		= m_place.t_us + 1;
			if (m_phase == eBefore && !Begin())
			{
				plan.flags	= 0;
				return;
			}
			m_world		= s.WorldShown();
			m_rewarm	= m_rewarm || !m_world || m_place.piece != m_piece;
			if (m_place.piece != m_piece)
			{
				m_cut	= true;
				m_shown.Cut	();
			}
			m_piece		= m_place.piece;
			const int shot	= ed::EdShotAt(m_project, m_place.t_us);
			effect_cut = !m_rewarm && shot != m_shot;
			m_cut		= m_cut || shot != m_shot;
			m_shot		= shot;
			if (m_world && m_rewarm)
			{
				s.ResetForJob	(u64(WorldTime(m_place.t_us)));
				m_warm		= c_uploads + c_warm;
				m_rewarm	= false;
				m_cut		= true;
			}
			else
				Count	();
		}
		ZeroMemory		(&m_next, sizeof(m_next));
		s64 engine_us	= c_warm_us;
		if (m_warm)
		{
			SSrmSegment segment;
			s64 t		= m_place.t_us - s64(_min(m_warm, c_warm)) * c_warm_us;
			if (!Segment(m_place.t_us, segment) || t < s64(segment.t0_us))
				t		= m_place.t_us;
			m_cam_us	= t;
			Show		(t, plan);
			m_world_us	= s64(Session().PictureTime());
			plan.show_dt	= plan.post_dt	= float(u32(c_warm_us)) * 0.000001f;
			plan.random_seed	= ShowSeed(m_take, u64(m_world_us), 0);
		}
		else
		{
			const s64 film	= m_film.FilmTime(m_frame, m_k, m_n);
			m_cam_us	= m_k ? _max(m_place.t_us, _min(s64(m_film.At(film).t_us), m_limit - 1)) : m_place.t_us;
			Show		(m_cam_us, plan);
			// The world of the picture: the session holds the last picture where the recorded game showed no new one (G.7).
			m_world_us	= s64(Session().PictureTime());
			// Not the session's: it has been shown this time already, to find out about the level.
			plan.show_dt	= float(u32(_min(m_shown.To(m_world_us), s64(c_show_us)))) * 0.000001f;
			plan.post_dt	= float(u32(m_step)) * 0.000001f / float(m_n);
			plan.random_seed	= ShowSeed(m_take, u64(m_world_us), u32(m_k));
			engine_us	= film - m_film_us;
			m_film_us	= film;
			m_next.k	= u32(m_k);
			m_next.n	= u32(m_n);
			m_next.film_us	= u64(film);
			if (m_params.jitter && m_n >= 4)
				SubframeJitter	(m_k, m_next.jitter_x, m_next.jitter_y);
			if (!m_k)
				plan.flags	|= SRM_FRAME_SUBFRAME_FIRST;
		}
		m_engine_us		+= _max(engine_us, s64(0));
		plan.engine_dt_ms	= u32(_min(m_engine_us / 1000, s64(100)));
		m_engine_us		-= s64(plan.engine_dt_ms) * 1000;
		plan.flags		= (plan.flags & ~SRM_FRAME_PRESENT) | SRM_FRAME_JOB | SRM_FRAME_SEED_RANDOM | SRM_FRAME_NO_OVERLAYS;
		const u64 now	= now_us();
		if (now - m_preview_us >= c_preview_us)
		{
			plan.flags	|= SRM_FRAME_PRESENT;
			m_preview_us	= now;
		}
		m_next.seed		= plan.random_seed;
		m_next.cut		= m_cut;
		m_next.overlay	= m_world;							// without a world the level has drawn the list itself
		if (plan.flags & SRM_FRAME_WORLD)
		{
			plan.effectors = m_project.effectors;
			plan.effectors.v[rayDebug] = plan.effectors.v[hdrDebug] = plan.effectors.v[aoDebug] = 0;
			plan.effectorsCut = effect_cut;
			plan.effectorsSubframe = m_warm ? 0 : u32(m_k);
			// R2 adapts from rt_Generic_1. Rays touch only rt_Generic_0 and the
			// final image. Keep the upload frames, previews and last warm-up,
			// and always run the full stack when demo HDR needs its history.
			if (m_warm > 1 && m_warm <= c_warm && !(plan.flags & SRM_FRAME_PRESENT) &&
				plan.effectors.Rays() && !plan.effectors.v[hdrOn])
				plan.flags |= SRM_FRAME_FX_BYPASS;
		}
		m_render		= true;
	}

	virtual BOOL BeginShow(SSrmRenderCamera& camera)
	{
		if (!m_render)
			return FALSE;
		// The session supplies the world even for external shots. Only a
		// first-person shot sees the actor's concussion.
		SView v = {};
		if (Session().WorldShown())
			View		(Session().PictureHeld() ? s64(Session().PictureTime()) : m_cam_us, v);
		if (!Session().BeginShow(camera, v.first))
			return FALSE;
		if (Session().WorldShown())
		{
			if (v.known)
			{
				const srmui::SCamPose& p	= v.cam.pose;
				CopyMemory	(&camera.position, p.pos, sizeof(Fvector));
				CopyMemory	(&camera.direction, p.dir, sizeof(Fvector));
				CopyMemory	(&camera.top, p.top, sizeof(Fvector));
				CopyMemory	(&camera.right, p.right, sizeof(Fvector));
				camera.fov_deg		= p.fov_deg;
				camera.fov_y_deg	= v.cam.fov_y_deg;
				camera.aspect		= float(m_params.height) / float(m_params.width);
			}
			camera.jitter_x	= m_next.jitter_x;
			camera.jitter_y	= m_next.jitter_y;
		}
		SRMRenderJob().Plan	(m_next);
		m_sent			= true;
		return TRUE;
	}

	virtual void AfterRender()	{ Session().AfterRender(); }

	// ISrmJobScene -----------------------------------------------------------------------------------------------------
	virtual void JobOverlay()
	{
		// The list of the output frame's own time: a blurred picture has a sharp 2D list.
		Session().SetHud	(m_mask);
		Session().Seek		(u64(WorldTime(m_place.t_us)));
		Session().DrawLists	();
		Session().SetHud	(0);
	}

	virtual void JobSound(float* out, u32 frames)
	{
		if (!m_mixer)
		{
			m_mixer		= SRMMixerHostCreate();
			if (m_mixer && !m_mixer->Start(this, this, m_setup.sound_rate))
				Msg		("! %s the sound cannot be mixed: the film is silent", c_log);
		}
		if (!m_mixer)
		{
			ZeroMemory	(out, frames * 2 * sizeof(float));
			return;
		}
		m_mixer->Render	(out, int(frames));
		SMixHostInfo info;
		m_mixer->Info	(info);
		m_voices		= _max(m_voices, info.voices);
		m_missing		= info.missing_sounds;
	}

	// The mixer's questions --------------------------------------------------------------------------------------------
	virtual bool StepAt(int64_t sample, SMixStep& out)
	{
		out.t_q16		= m_film.SampleTime(sample, m_setup.sound_rate);
		if (out.t_q16 < 0)
			return false;
		const s64 t		= out.t_q16 >> 16;
		out.speed_q16	= u32(iFloor(m_film.SpeedAt(t) * 65536.f + 0.5f));
		SView v;
		View			(t, v);								// without a camera: level, at the origin
		out.recorded_listener	= v.recorded;
		CopyMemory		(out.listener.pos, v.cam.pose.pos, sizeof(out.listener.pos));
		CopyMemory		(out.listener.dir, v.cam.pose.dir, sizeof(out.listener.dir));
		CopyMemory		(out.listener.up, v.cam.pose.top, sizeof(out.listener.up));
		out.listener.master	= 1.f;
		return true;
	}

	virtual const SSrmInterval* IntervalAt(uint64_t t_us)
	{
		m_interval		= NULL;
		Session().Reader().Interval	(t_us, &m_interval);
		return m_interval;
	}

	virtual SMixScene SoundScene(uint64_t t_us, uint64_t& until_us)
	{
		return Session().SoundScene(t_us, until_us);
	}

	virtual uint64_t PauseFromUs() const { return Session().PauseFromUs(); }

	// The film sounds as loud as the player has it now.
	virtual bool Volumes(float& effects, float& music) const
	{
		effects		= psSoundVEffects;
		music		= psSoundVMusic;
		return true;
	}

	virtual const char* SoundName(uint32_t dict_id)
	{
		if (!m_params.music && m_interval)
			for (u32 i = 0; i < m_interval->voices; ++i)
				if (m_interval->voice[i].sound == dict_id && (m_interval->voice[i].flags & srmd::VOF_MUSIC))
				{
					++m_left_out;						// asked once for each sound; the mixer counts it as missing
					return NULL;
				}
		u32 kind		= 0;
		LPCSTR const name	= Session().Reader().DictString(dict_id, &kind);
		return kind == srmd::DK_SOUND ? name : NULL;
	}

private:
	enum EPhase { eIdle, eBefore, eJob };				// before: the level of the first picture may have to be loaded

	static bool Refuse(string256& why, LPCSTR text)
	{
		strncpy_s		(why, text, _TRUNCATE);
		return false;
	}

	// A file of this job's name with that ending; * stands for anything.
	bool Exists(LPCWSTR ending) const
	{
		wchar_t			file[560];
		WIN32_FIND_DATAW	found;
		swprintf_s		(file, L"%s%s", m_setup.path, ending);
		const HANDLE search	= FindFirstFileW(file, &found);
		if (search == INVALID_HANDLE_VALUE)
			return false;
		FindClose		(search);
		return true;
	}

	// What the job has left on the disk (I.10).
	void Left(string_path& out) const
	{
		static const wchar_t* const kinds[] = { L".mp4", L".part.mp4", L"_*.tga", L".wav" };
		int kind		= 0;
		while (kind < 4 && !Exists(kinds[kind]))
			++kind;
		wchar_t			file[560];
		swprintf_s		(file, L"%s%s", m_setup.path, kind < 4 ? kinds[kind] : L"");
		strcpy_s		(out, "no file");
		if (kind < 4)
			WideCharToMultiByte	(CP_ACP, 0, file, -1, out, sizeof(out), NULL, NULL);
	}

	// The first number for which no file of any kind exists (I.10). The helper takes nothing but a full path.
	bool Name(LPCSTR range, string256& why)
	{
		char demo[64], part[40];
		LPCSTR const shown	= m_project.take_name[0] ? m_project.take_name : "demo";
		LPCSTR const slash	= strrchr(shown, '\\');
		ed::EdNameReduce	(slash ? slash + 1 : shown, demo, sizeof(demo));
		ed::EdNameReduce	(range, part, sizeof(part));
		string_path		folder;
		FS.update_path	(folder, "$app_data_root$", "demos");
		CreateDirectory	(folder, NULL);
		FS.update_path	(folder, "$app_data_root$", "demos\\renders\\");
		CreateDirectory	(folder, NULL);
		wchar_t			wide[_MAX_PATH], full[_MAX_PATH];
		const DWORD chars	= MultiByteToWideChar(CP_ACP, 0, folder, -1, wide, _MAX_PATH) ? GetFullPathNameW(wide, _MAX_PATH, full, NULL) : 0;
		if (!chars || chars >= _MAX_PATH)
			return Refuse	(why, "the path of the video is too long");
		for (int number = 1; number < 100000; ++number)
		{
			char name[160];
			if (!FilmName(demo, part, m_params.width, m_params.height, u32(m_params.fps_num), u32(m_params.fps_den), m_params.subframes, number, name, sizeof(name)) ||
					chars + xr_strlen(name) + 16 >= _MAX_PATH)
				return Refuse	(why, "the path of the video is too long");
			swprintf_s	(m_setup.path, L"%s%S", full, name);
			// Any file of that name: of a sequence perhaps only the middle is left.
			if (!Exists(L"*"))
				return true;
		}
		return Refuse	(why, "there are too many films of that name");
	}

	// The level of the first picture is there: now the memory is what it will be (I.5).
	bool Begin()
	{
		string256 why;
		// The preview keeps the ray scene for a while. A film without rays needs the memory.
		// On R1, AO needs the rays too.
		const SEffectors& effects = m_project.effectors;
		if (!effects.Rays() && !(effects.v[aoOn] && ::Render->get_generation()!=IRender_interface::GENERATION_R2))
			EffectorStop	();
		if (!SRMRenderJob().Start(m_setup, this, why))
		{
			Leave		(false, why);
			return false;
		}
		m_phase			= eJob;
		Session().SetHud	(0);							// the level draws no list into the sub-frames
		return true;
	}

	// The picture that was planned has come.
	void Next()
	{
		m_taken			= SRMRenderJob().Taken();
		m_shown.Shown	(m_world_us);
		if (m_warm)
		{
			--m_warm;
			return;
		}
		m_cut			= false;								// only now: the passes do not see the warm-up
		if (++m_k < m_n)
			return;
		m_k				= 0;
		++m_frame;
		++m_frames_done;
		m_sum			+= m_n;
	}

	// Nothing to render now: the session keeps its time, the window its picture.
	static void Stand(SSrmFramePlan& plan)
	{
		Session().SetSpeed	(0.f);
		Session().PlanFrame	(plan);
		plan.engine_dt_ms	= 0;
		plan.flags			= SRM_FRAME_STAND;
	}

	// A freeze shot holds the world while its camera goes on.
	s64 WorldTime(s64 t_us) const
	{
		const s64 held	= ed::EdFrozenAt(m_project, t_us);
		return held >= 0 ? held : t_us;
	}

	void Show(s64 t_us, SSrmFramePlan& plan)
	{
		Session().SetSpeed	(0.f);
		Session().Seek		(u64(WorldTime(t_us)));
		Session().PlanFrame	(plan);
	}

	static bool Segment(s64 t_us, SSrmSegment& out)
	{
		for (u32 i = Session().Reader().SegmentCount(); i--; )
		{
			Session().Reader().Segment	(i, out);
			if (s64(out.t0_us) <= t_us)
				return true;
		}
		return false;
	}

	// The sub-frames of one output frame stay inside its piece, its segment and its shot: no picture is a mix of two.
	s64 Limit(const SFilmPlace& at) const
	{
		s64 limit		= m_film.Piece(at.piece).t1_us;
		SSrmSegment segment;
		if (Segment(at.t_us, segment))
			limit		= _min(limit, s64(segment.t1_us));
		// A scripted camera (notably the stadium flyover) can cut inside a level
		// and inside a project shot. CameraSpan returns the last instant before it.
		if (m_least > 1)
		{
			const s64 close = _min(limit - 1, m_film.At(m_film.FilmTime(m_frame, 1, 1)).t_us);
			u64 first, last;
			if (close > at.t_us && Session().Reader().CameraSpan(at.t_us, close - at.t_us, first, last))
				limit = _min(limit, s64(last) + 1);
		}
		for (size_t i = 0; i < m_project.shots.size(); ++i)
		{
			const srmui::SCamShot& shot	= m_project.shots[i];
			if (shot.t_in > at.t_us)
				limit	= _min(limit, s64(shot.t_in));
			else if (shot.t_out >= at.t_us)
				limit	= _min(limit, s64(shot.t_out) + 1);
		}
		return _max(limit, at.t_us + 1);
	}

	void View(s64 t_us, SView& out) const
	{
		const ed::IEdModel& model	= ed::EditorIsOpen() ? ed::SessionModel() : (const ed::IEdModel&)m_model;	// it knows the actor's track
		ed::EdCamera	(m_state, m_project, model, t_us, m_aspect, out.cam);
		int kind		= ed::EdCameraKind(m_state.view.active, m_project, t_us, out.cam.shot);
		out.known		= out.cam.pose.mask != 0;
		if (!out.known && kind != srmui::eShotFirst)
		{
			ed::EdCamFirst	(model, t_us, m_aspect, out.cam);		// the effective camera has no pose
			out.known	= out.cam.pose.mask != 0;
			kind		= srmui::eShotFirst;
		}
		out.first		= kind == srmui::eShotFirst;
		out.recorded	= out.first || kind == srmui::eShotThird || kind == srmui::eShotFollow;
	}

	static void Fill(const SView& v, SFilmCamera& out)
	{
		CopyMemory		(out.pos, v.cam.pose.pos, sizeof(out.pos));
		CopyMemory		(out.dir, v.cam.pose.dir, sizeof(out.dir));
		CopyMemory		(out.top, v.cam.pose.top, sizeof(out.top));
		CopyMemory		(out.right, v.cam.pose.right, sizeof(out.right));
	}

	// The sub-frames of this output frame (I.4) and the groups of its 2D list.
	void Count()
	{
		m_n				= 1;
		SView open, close;
		View			(m_place.t_us, open);
		m_mask			= open.first ? m_project.hud_groups : m_project.hud_groups & c_groups_timer;
		if (m_world && m_least > 1)
		{
			m_n			= m_least;
			View		(_max(m_place.t_us, _min(s64(m_film.At(m_film.FilmTime(m_frame, 1, 1)).t_us), m_limit - 1)), close);
			if (open.known && close.known)
			{
				SFilmCamera a, b;
				float move	= 0.f;
				Fill	(open, a);
				Fill	(close, b);
				m_n		= SubframesFor(a, b, m_params.height, open.cam.fov_y_deg, m_least, m_most, &move);
				m_move	= _max(m_move, move / float(m_n));
			}
		}
		m_fewest		= m_fewest ? _min(m_fewest, m_n) : m_n;
		m_largest		= _max(m_largest, m_n);
	}

	CModel				m_model;				// without the editor
	EPhase				m_phase;
	ed::SEdProject		m_project;				// with the rendered range alone
	ed::SEdRenderParams	m_params;
	ed::SEdState		m_state;				// only its view counts
	u8					m_take[16];
	float				m_aspect;				// width / height
	SSrmJobSetup		m_setup;
	CFilm				m_film;

	s64					m_frame;				// output frame
	int					m_k, m_n, m_least, m_most;
	SFilmPlace			m_place;				// of the output frame
	s64					m_limit, m_step;
	int					m_piece, m_shot, m_warm;	// of the last output frame; warm: pictures before the next one of the film
	CShownStep			m_shown;				// world time of the last picture that came
	bool				m_rewarm, m_world, m_cut;
	bool				m_hud_model;			// as it was before the job
	s64					m_cam_us;				// demo time of the camera of this picture
	s64					m_world_us;				// and of its world (Session().PictureTime() after the camera's time was shown)
	SSrmJobPlan			m_next;
	u32					m_mask;
	u64					m_stood_us;							// the time that the demo showed before the job
	bool				m_render, m_sent, m_cancel;
	u32					m_taken;
	s64					m_engine_us, m_film_us;
	u64					m_preview_us, m_ask_us;
	string256			m_why;
	string256			m_file;

	u64					m_sum;					// sub-frames of all output frames
	u32					m_frames_done;
	int					m_fewest, m_largest;
	float				m_move;					// the largest step between two sub-frames, in pixels

	ISrmMixerHost*		m_mixer;
	const SSrmInterval*	m_interval;				// of the last IntervalAt
	u32					m_voices, m_missing, m_left_out;
	ed::SEdJob			m_last;
};

CRender* s_render		= NULL;					// made by the first job and kept for the process, as the session

// demos\<folder><name><ext>, at most limit bytes.
bool read_text(LPCSTR folder, LPCSTR name, LPCSTR ext, size_t limit, std::string& out)
{
	string_path file, path;
	_snprintf_s(file, _TRUNCATE, "demos\\%s%s%s", folder, name, ext);
	FS.update_path(path, "$app_data_root$", file);
	FILE* f = NULL;
	if (fopen_s(&f, path, "rb") || !f)
		return false;
	out.clear();
	char block[4096];
	for (size_t n; out.size() <= limit && (n = fread(block, 1, sizeof(block), f)) != 0; )
		out.append(block, n);
	fclose(f);
	return out.size() <= limit;
}

// srm_demos_render <project> <range>: one range of a project of the open demo; srm_demos_render cancel.
class CCC_Render : public IConsole_Command
{
public:
	CCC_Render(LPCSTR name) : IConsole_Command(name)	{ bLowerCaseArgs = FALSE; }
	virtual void Save(IWriter*)		{}
	virtual void Info(TInfo& I)		{ strcpy_s(I, "<project> <range>: renders a range of the open demo; cancel: ends the running job"); }
	virtual void Execute(LPCSTR args)
	{
		string64 typed;
		int at = 0;
		string256 why;
		why[0] = 0;
		if (sscanf(args, "%63s%n", typed, &at) != 1)
		{
			InvalidSyntax();
			return;
		}
		LPCSTR const range = args + at + strspn(args + at, " ");
		if (!_stricmp(typed, "cancel") && !*range)
		{
			if (RenderRunning())
				RenderCancel("cancelled");
			else
				Msg("%s no job runs", c_log);
		}
		else if (!Run(typed, range, why))
			Msg("! %s refused: %s", c_log, why);
	}

private:
	static bool Run(LPCSTR typed, LPCSTR range, string256& why)
	{
		char name[64];
		ed::EdNameReduce(typed, name, sizeof(name));
		std::string text;
		ed::SEdProject project = ed::EdProjectDefault();
		srmui::SCamFileError wrong;
		if (!read_text("projects\\", name, ".srproj", ed::kEdMaxProjectFile, text))
		{
			_snprintf_s(why, _TRUNCATE, "demos\\projects\\%s.srproj cannot be read", name);
			return false;
		}
		if (!ed::EdProjectParse(text.data(), text.size(), project, wrong))
		{
			_snprintf_s(why, _TRUNCATE, "%s.srproj, line %d: %s", name, wrong.line, wrong.text);
			return false;
		}
		CModel take;
		ed::EdProjectToDemo	(project, take);	// the file holds file time, the job demo time (as the editor reads it)
		int found = -1;
		for (size_t i = 0; i < project.ranges.size(); ++i)
			if (!_stricmp(project.ranges[i].name, range))
				found = int(i);
		ed::SEdRunCtx ctx = {};
		read_text("", ed::kEdPresetsFile, ".ltx", ed::kEdMaxPresetFile, ctx.presets_text);
		std::string reason;
		const int fault = ctx.presets_text.empty() ? 0 : ed::EdPresetFault(ctx.presets_text.data(), ctx.presets_text.size(), &reason);
		if (fault)
		{
			_snprintf_s(why, _TRUNCATE, "demos\\%s.ltx, line %d: %s: no preset of this file can be used", ed::kEdPresetsFile, fault, reason.c_str());
			return false;
		}
		ed::SEdRenderParams params;
		char preset[32];
		ed::EdRenderParamsFor(project, found, ctx, params, preset);
		LPCSTR const wanted = found >= 0 && project.ranges[found].preset[0] ? project.ranges[found].preset : project.preset;
		if (strcmp(wanted, preset))
			Msg("! %s there is no preset '%s': '%s' is used", c_log, wanted, preset);
		return RenderStart(project, found, params, why);
	}
};

}	// namespace render_detail

bool RenderStart(const ed::SEdProject& project, int range, const ed::SEdRenderParams& params, string256& why)
{
	using namespace render_detail;
	if (!s_render)
		s_render = xr_new<CRender>();
	if (!s_render->Start(project, range, params, why))
		return false;
	ed::EditorJobStarted();							// the window and the keys are the job's, whoever started it
	return true;
}

void RenderCancel(LPCSTR why)
{
	if (render_detail::s_render)
		render_detail::s_render->Cancel(why);
}

bool RenderRunning()
{
	return render_detail::s_render && render_detail::s_render->Running();
}

void RenderState(ed::SEdJob& out)
{
	ZeroMemory(&out, sizeof(out));
	if (render_detail::s_render)
		render_detail::s_render->State(out);
}

LPCSTR RenderFile()
{
	return render_detail::s_render ? render_detail::s_render->File() : "";
}

void RenderSessionGoes()
{
	if (render_detail::s_render)
		render_detail::s_render->Leave(false, "the demo was closed");
}

bool RenderKey(int dik)
{
	return render_detail::s_render && render_detail::s_render->Key(dik);
}

void RenderTestGamma(bool on, float gamma, float brightness, float contrast)
{
	const render_detail::STestGamma g = { on, gamma, brightness, contrast };
	render_detail::s_test_gamma	= g;
}

// Called by PlayRegisterCommands (SrmPlayConsole.cpp).
void RenderRegisterCommands()
{
	using namespace render_detail;
	CMD1(CCC_Render,	"srm_demos_render");
}

}}
