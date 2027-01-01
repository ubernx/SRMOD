// The frame host's globals (srm_demo/SRMFrameHost.h, the design, C.7.13) and
// the harness command srm_demos_test_host. The host frame itself is srm_host_frame in device.cpp.

#include "stdafx.h"

#include "../SRMDemo.h"
#include "../SRMDemoFacts.h"
#include "../SRMFrameHost.h"
#include "../../IGame_Level.h"
#include "../../XR_IOConsole.h"
#include "../../xr_ioc_cmd.h"

ENGINE_API ISrmFrameHost*	g_srm_frame_host	= NULL;
ENGINE_API BOOL				g_srm_job			= FALSE;
ENGINE_API BOOL				g_srm_run_inactive	= FALSE;
ENGINE_API const SSrmFramePlan*	g_srm_frame_plan	= NULL;
ENGINE_API void (*g_srm_effectors_reset)() = NULL;
ENGINE_API void (*g_srm_effectors_opaque)(IDirect3DSurface9*, IDirect3DTexture9*, IDirect3DTexture9*) = NULL;
ENGINE_API char g_srm_effectors_error[256] = {};

u32							g_srm_not_presented	= 0;

void SRMFrameHostSet(ISrmFrameHost* host_or_null)
{
	g_srm_frame_host = host_or_null;
}

BOOL SRMTestFlag()
{
	static int s_flag = -1;
	if (s_flag < 0) {
		LPCSTR const flag	= "-srm_test";
		const u32 n			= xr_strlen(flag);
		s_flag = 0;
		for (LPCSTR p = strstr(Core.Params, flag); p && !s_flag; p = strstr(p + n, flag)) {
			const char before	= p == Core.Params ? ' ' : p[-1];
			const char after	= p[n];
			if ((before == ' ' || before == '\t') && (after == 0 || after == ' ' || after == '\t'))
				s_flag = 1;
		}
	}
	return s_flag ? TRUE : FALSE;
}

namespace {

// The recorder knows the demo editor by this name: a running take ends as for the player (D.1).
LPCSTR const	kOwner				= "srm_demos_editor";
LPCSTR const	kName				= "srm_demos_test_host";

const u32		kStepMs				= 16;
const u32		kJobStepMs			= 1;		// shorter than a real frame, so the continual clock never has to step back after it
const u32		kContinualShift		= 3600000;	// the shown dwTimeContinual is an hour ahead: a clock that leaks is seen
const u32		kGlobalShift		= 5;		// the shown dwTimeGlobal of a frame without a picture, below kStepMs
const u32		kAheadMs			= 200;		// the device clock is this far ahead of the timer when the host starts
const float		kFovY				= 30.f;		// true vertical angle of the second half of the frames
const float		kFar				= 123.f;	// and their far plane
const float		kJitterX			= 3.f;		// and their shift in pixels
const float		kJitterY			= -2.f;

// A host without a player: the loaded level goes on at 16 ms per frame while a camera flies a circle around the
// place where the game's camera stands. It is a renderer too and so looks at the device inside the show window.
// Of every ten frames one is refused (BeginShow FALSE), one is not presented and shows other clocks than the
// engine's, one is a job frame. The last frame of a run is always an ordinary one.
class CTestHost : public ISrmFrameHost, public pureRender
{
public:
	void Start(u32 frames)
	{
		m_frames		= frames;
		m_planned		= m_shown = m_refused = m_rendered = m_not_presented = 0;
		m_bad_window	= m_bad_restore = m_bad_order = m_bad_clock = 0;
		m_open			= m_rendered_now = false;
		m_level			= g_pGameLevel;
		// As after frames with rs_constant_fps (a command of the debug builds): the first host frame must not follow the
		// timer back.
		Device.dwTimeGlobal	+= kAheadMs;
		Device.fTimeGlobal	= float(double(Device.dwTimeGlobal) * 0.001);
		m_start_global	= m_global = m_show_global = Device.dwTimeGlobal;
		m_timer_before	= TimerState();
		Device.seqRender.Add	(this);
		SRMFrameHostSet			(this);
		Msg("%s: started, %u frames, clock %u ms", kName, m_frames, m_start_global);
	}

	void Stop(LPCSTR why)
	{
		SRMFrameHostSet			(NULL);
		Device.seqRender.Remove	(this);
		SRMDemoExclusiveSet		(NULL);
		Msg("%s: %s, %u of %u frames, shown %u, refused %u, rendered %u, not presented %u, window errors %u, "
			"restore errors %u, order errors %u, clock errors %u", kName, why, m_planned, m_frames, m_shown, m_refused,
			m_rendered, m_not_presented, m_bad_window, m_bad_restore, m_bad_order, m_bad_clock);
		Msg("%s: clock %u ms, advanced %u ms, timer state before %u, after %u", kName, Device.dwTimeGlobal,
			Device.dwTimeGlobal - m_start_global, m_timer_before, TimerState());
	}

	void PlanFrame(SSrmFramePlan& plan) override
	{
		if (g_pGameLevel != m_level) {
			Stop("stopped, the level is gone");
			return;
		}
		if (m_open)
			++m_bad_order;							// the last window got no AfterRender
		if (Device.dwTimeGlobal < m_global)
			++m_bad_clock;							// the engine clock ran backwards
		const bool last			= m_planned + 1 >= m_frames;
		const u32 kind			= last ? 0 : m_planned % 10;
		m_job					= kind == 2;
		m_refuse				= kind == 4;
		m_present				= kind != 7;
		m_open					= m_rendered_now = false;

		const u32 dt			= Device.Paused() ? 0 : m_job ? kJobStepMs : kStepMs;
		m_dt_ms					= dt;
		m_global				= Device.dwTimeGlobal + dt;
		m_job_continual			= Device.dwTimeContinual + dt;
		// The level is live: its animations step inside the render, so its clock is shown as it is, or a little
		// ahead, and never goes back.
		m_show_global			= _max(m_show_global, m_global + (m_present || !dt ? 0 : kGlobalShift));
		m_show_continual		= Device.dwTimeContinual + kContinualShift;
		m_show_dt_ms			= m_present ? dt : 0;
		plan.engine_dt_ms		= dt;
		plan.show_global_us		= s64(m_show_global) * 1000;
		plan.show_continual_ms	= m_show_continual;
		plan.show_dt			= float(m_show_dt_ms) * 0.001f;
		plan.post_dt			= plan.show_dt;
		plan.flags				= SRM_FRAME_WORLD | SRM_FRAME_SEED_RANDOM | (m_present ? SRM_FRAME_PRESENT : 0) |
								  (m_job ? SRM_FRAME_JOB : 0);
		plan.random_seed		= m_planned;
		++m_planned;
	}

	BOOL BeginShow(SSrmRenderCamera& camera) override
	{
		if (Device.dwTimeGlobal != m_global || Device.dwTimeDelta != m_dt_ms || (m_job && Device.dwTimeContinual != m_job_continual))
			++m_bad_clock;
		if (g_pGameLevel != m_level)
			return FALSE;
		if (m_refuse) {
			++m_refused;
			return FALSE;
		}
		m_engine.Read			();
		m_end_count				= g_srm_not_presented;
		if (m_shown == 0) {
			m_centre			= Device.vCameraPosition;
			m_fov				= Device.fFOV;
			Device.vCameraDirection.getHP	(m_yaw, m_pitch);
		}
		const float turn		= PI_MUL_2 * float(m_planned - 1) / float(m_frames);
		camera.position.set		(m_centre.x + 2.f * _sin(turn), m_centre.y + 1.f, m_centre.z + 2.f * (1.f - _cos(turn)));
		camera.direction.setHP	(m_yaw + turn, m_pitch * 0.5f);
		camera.right.crossproduct	(Fvector().set(0.f, 1.f, 0.f), camera.direction).normalize();
		camera.top.crossproduct		(camera.direction, camera.right);
		camera.aspect			= Device.fHeight_2 / Device.fWidth_2;
		camera.fov_deg			= m_fov;
		if (m_planned * 2 > m_frames)
		{
			camera.fov_y_deg	= kFovY;
			camera.far_plane	= kFar;
			camera.jitter_x		= kJitterX;
			camera.jitter_y		= kJitterY;
		}
		const float fov_y		= camera.fov_y_deg > 0.f ? camera.fov_y_deg : camera.fov_deg * camera.aspect;
		m_position				= camera.position;
		m_projection			= 1.f / tanf(deg2rad(fov_y) * 0.5f);
		// z' = 33 z + 43 gives 1 at the far plane; without one of the host's it stays where the game has it.
		m_far					= camera.far_plane > 0.f ? camera.far_plane : Far(Device.mProject);
		m_shift_x				= 2.f * camera.jitter_x / float(Device.dwWidth);
		m_shift_y				= -2.f * camera.jitter_y / float(Device.dwHeight);
		m_open					= true;
		++m_shown;
		return TRUE;
	}

	void OnRender() override
	{
		if (!m_planned)
			return;		// still the game's own frame, the one in which the command ran
		if (!m_open) {
			++m_bad_order;
			return;
		}
		m_rendered_now			= true;
		++m_rendered;
		if (Device.dwTimeGlobal != m_show_global || Device.dwTimeContinual != m_show_continual || Device.dwTimeDelta != m_show_dt_ms ||
				_abs(Device.fTimeDelta - float(m_show_dt_ms) * 0.001f) > 0.0001f ||
				_abs(Device.fTimeGlobal - float(m_show_global) * 0.001f) > 0.002f || !Device.vCameraPosition.similar(m_position) ||
				_abs(Device.mProject._22 - m_projection) > 0.001f || _abs(Far(Device.mProject) / m_far - 1.f) > 0.01f ||
				_abs(Device.mProject._31 - m_shift_x) > 0.000001f || _abs(Device.mProject._32 - m_shift_y) > 0.000001f)
			++m_bad_window;
	}

	void AfterRender() override
	{
		if (!m_open)
			++m_bad_order;
		m_open					= false;
		SDevice now;
		now.Read				();
		if (!(now == m_engine))
			++m_bad_restore;
		// End() counts the pictures it did not present.
		const bool skipped		= g_srm_not_presented != m_end_count;
		m_not_presented			+= skipped;
		if (skipped != (m_rendered_now && !m_present))
			++m_bad_window;
		if (m_planned >= m_frames)
			Stop("done");
	}

private:
	static float Far(const Fmatrix& projection)	{ return projection._43 / (1.f - projection._33); }

	static u32 TimerState()
	{
		SSrmTimerFacts facts;
		SpeedrunTimerGetFacts(facts);
		return facts.state;
	}

	// What the frame phase left in the device and must be back, bit for bit, after the show window.
	struct SDevice
	{
		float		time_delta, time_global, projection;
		u32			dt, global, continual;
		Fvector		position;

		void Read()
		{
			time_delta = Device.fTimeDelta;		time_global = Device.fTimeGlobal;	projection = Device.mProject._22;
			dt = Device.dwTimeDelta;			global = Device.dwTimeGlobal;		continual = Device.dwTimeContinual;
			position = Device.vCameraPosition;
		}
		bool operator==(const SDevice& o) const { return 0 == memcmp(this, &o, sizeof(o)); }
	};

	u32				m_frames, m_planned, m_shown, m_refused, m_rendered, m_not_presented;
	u32				m_bad_window, m_bad_restore, m_bad_order, m_bad_clock;
	IGame_Level*	m_level;
	u32				m_start_global, m_timer_before;
	bool			m_job, m_refuse, m_present;		// the kind of this frame
	bool			m_open, m_rendered_now;			// between BeginShow and AfterRender; the scene was rendered in it
	u32				m_dt_ms, m_global, m_job_continual;				// what the frame phase must see
	u32				m_show_dt_ms, m_show_global, m_show_continual;	// what the show window must hold
	float			m_projection, m_far, m_shift_x, m_shift_y;
	Fvector			m_position;
	SDevice			m_engine;
	u32				m_end_count;
	Fvector			m_centre;
	float			m_fov, m_yaw, m_pitch;
};

CTestHost	s_test_host;	// static: all zero, so it is not running

class CCC_SrmTestHost : public IConsole_Command
{
public:
	CCC_SrmTestHost(LPCSTR name) : IConsole_Command(name) {}
	void Execute(LPCSTR args) override
	{
		const int frames = atoi(args);
		if (frames < 1 || frames > 100000)
			InvalidSyntax();
		else if (g_srm_frame_host)
			Msg("! %s: a frame host runs already", cName);
		else if (!g_pGameLevel || !g_pGameLevel->bReady || Device.dwPrecacheFrame || g_loading_events.size())
			Msg("! %s: no loaded level", cName);
		else if (TimerRuns())
			Msg("! %s: the timer runs; timer_reset first", cName);		// host frames pass game time that it does not count
		else if (SRMDemoExclusiveOwner() || !SRMDemoExclusiveSet(kOwner))
			Msg("! %s: %s holds the game", cName, SRMDemoExclusiveOwner());
		else
			s_test_host.Start(u32(frames));
	}
	void Save(IWriter*) override {}
	void Info(TInfo& I) override { strcpy_s(I, "<frames>: harness only, a frame host over the loaded level"); }

private:
	static bool TimerRuns()
	{
		SSrmTimerFacts facts;
		SpeedrunTimerGetFacts(facts);
		return (facts.state & 2) != 0;
	}
};

}	// namespace

// Called by SRMDemoRegisterCommands (rec/SrmDemoConsole.cpp).
void SRMFrameHostRegisterCommands()
{
	if (!SRMTestFlag())
		return;
	CMD1(CCC_SrmTestHost,	"srm_demos_test_host");
}
