// The demo editor over the frame host (SrmEdHost.h) and the harness command srm_demos_test_shell: the shell over the
// stub model, without a player. Part of SrmGameUnitEd.cpp.

#include "SrmEdHost.h"
#include "SrmEdGizmo.h"
#include "SrmEdCommands.h"
#include "SrmEdStubModel.h"
#include "../../../IGame_Level.h"
#include "../../../XR_IOConsole.h"
#include "../../../srm_demo/SRMDemoFacts.h"
#include "../../MainMenu.h"
#include "../../game_base_space.h"
#include "../../Level.h"
#include "../../HUDManager.h"
#include "../../UI.h"
#include "../../UICursor.h"
#include "../../../xr_input.h"
#include "../../../IInputReceiver.h"
#include <typeinfo>

float g_srm_demos_editor_ui_scale = 1.f;
int g_srm_demos_shotpath_limit = 0;

namespace srmd { namespace ed { namespace host_detail {

CEdShell& shell()
{
	static CEdShell s;
	return s;
}

s64					s_start_us	= 0, s_last_us = 0;
SEdCamOut			s_camera	= {};			// of the last frame, for the harness
IEdModel*			s_model		= NULL;			// of the open editor, for the harness

// The clock of the interface: microseconds since the editor was opened, in integers. The continual clock of the device
// has whole milliseconds, too coarse for a flight at 144 frames per second.
s64 now_us()
{
	LARGE_INTEGER t, f;
	QueryPerformanceCounter(&t);
	QueryPerformanceFrequency(&f);
	return t.QuadPart / f.QuadPart * 1000000 + t.QuadPart % f.QuadPart * 1000000 / f.QuadPart;
}

Fvector vec(const float v[3])	{ Fvector r = { v[0], v[1], v[2] }; return r; }

}	// namespace host_detail

CEdShell& EditorShell()	{ return host_detail::shell(); }
bool EditorIsOpen()		{ return host_detail::shell().IsOpen(); }

void EditorOpen(IEdModel& m)
{
	using namespace host_detail;
	if (shell().IsOpen())
		EditorClose();
	s_start_us = s_last_us = now_us();
	s_model = &m;
	shell().Open(m);
	InputAttach();
}

void EditorClose()
{
	using namespace host_detail;
	if (!shell().IsOpen())
		return;
	RenderSetLists(NULL);
	InputDetach();
	shell().Close();
}

u32 EditorRealMs()		{ return u32(host_detail::now_us() / 1000); }

EEditorFrame EditorFrame(SSrmRenderCamera& camera)
{
	using namespace host_detail;
	ZeroMemory(&camera, sizeof(camera));
	CEdShell& s = shell();
	if (!Device.b_is_Ready)
		return eEditorGoesOn;					// between two devices: the next frame goes on
	const float scale = g_srm_demos_editor_ui_scale;
	const srmui::ui::SAtlas* atlas = RenderAtlas(scale);
	if (!atlas)
		return eEditorNoInterface;
	if (!s.IsOpen())
		return eEditorClosed;
	s.SetAtlas(atlas);

	SEdFrameIn in = {};
	InputFrame(s.Keys(), s.State().drag.kind != eDragNone, in);
	const s64 now		= now_us();
	in.ui.time			= double(s32((now - s_start_us) / 1000)) * 0.001;
	in.real_dt			= float(s32(_min(now - s_last_us, s64(1000000)))) * 0.000001f;
	s_last_us			= now;
	in.width			= float(Device.dwWidth);
	in.height			= float(Device.dwHeight);
	in.ui_scale			= scale;
	in.render_aspect	= in.width / in.height;
	SEdFrameOut out;
	s.Frame(in, out);
	InputCapture(out.capture_mouse);
	s_camera = out.camera;

	SEdLists lists		= { out.world_depth, out.world_top, out.ui, &s.OverlayList(), s.Rects().world };
	RenderSetLists(&lists);
	if (out.camera.pose.mask)
	{
		const srmui::SCamPose& pose = out.camera.pose;
		camera.position		= vec(pose.pos);
		camera.direction	= vec(pose.dir);
		camera.top			= vec(pose.top);
		camera.right		= vec(pose.right);
		camera.fov_deg		= pose.fov_deg;
		camera.aspect		= in.height / in.width;
		camera.fov_y_deg	= out.camera.fov_y_deg;
	}
	return out.close ? eEditorClosed : eEditorGoesOn;
}

// ---------------------------------------------------------------------------------------------
// srm_demos_test_shell
// ---------------------------------------------------------------------------------------------
namespace host_detail {

const char* const	c_name	= "srm_demos_test_shell";
const char* const	c_owner	= "srm_demos_editor";

// Over an empty scene (the main menu is closed, the stub's floor, wall and actor are drawn) or over the loaded level,
// which goes on meanwhile: there the stub's circle lies around the place of the camera.
class CStubHost : public ISrmFrameHost, public pureAppEnd
{
public:
	bool Running() const { return m_running; }

	bool Start()
	{
		LPCSTR refused = NULL;
		if (g_srm_frame_host)
			refused = "a frame host runs already";
		else if (!g_loading_events.empty() || Device.dwPrecacheFrame || (g_pGameLevel && !g_pGameLevel->bReady))
			refused = "a level is being loaded";
		else if (g_pGameLevel && GameID() != GAME_SINGLE)
			refused = "not in a multiplayer game";
		else if (SRMDemoExclusiveOwner() || !SRMDemoExclusiveSet(c_owner))
			refused = "the game is in use";
		if (refused)
		{
			Msg("! %s: %s", c_name, refused);
			return false;
		}
		m_level = g_pGameLevel;
		m_menu = MainMenu()->IsActive();
		if (m_menu)
			MainMenu()->Activate(false);
		if (Console->bVisible)
			Console->Hide();						// the menu brings it back when it closes
		if (m_level)
		{
			// On the open ground over the camera: the stub's camera flies high, and the save may be in a cellar.
			Fvector from = Device.vCameraPosition;
			from.y += 50.f;
			collide::rq_result hit;
			const bool ground = !!Level().ObjectSpace.RayPick(from, Fvector().set(0.f, -1.f, 0.f), 100.f, collide::rqtStatic, hit, NULL);
			m_model.SetOrigin(from.x, ground ? from.y - hit.range : Device.vCameraPosition.y - 1.6f, from.z);
		}
		else
			m_model.SetOrigin(0.f, 0.f, 0.f);
		m_model.Reset();
		EditorOpen(m_model);
		m_running = true;
		m_last_ms = Device.dwTimeContinual;
		Device.seqAppEnd.Add(this);
		SRMFrameHostSet(this);
		Msg("%s: open over %s", c_name, m_level ? "the level" : "an empty scene");
		return true;
	}

	void Stop(LPCSTR why)
	{
		if (!m_running)
			return;
		m_running = false;
		EditorClose();
		RenderSetScene(NULL, 0);
		SRMFrameHostSet(NULL);
		Device.seqAppEnd.Remove(this);
		SRMDemoExclusiveSet(NULL);
		if (m_menu && !g_pGameLevel && MainMenu())		// none at the end of the game
			MainMenu()->Activate(true);
		Msg("%s: closed, %s", c_name, why);
	}

	virtual void PlanFrame(SSrmFramePlan& plan)
	{
		if (g_pGameLevel != m_level)
		{
			Stop("the level is another one");
			return;
		}
		const EEditorFrame frame = EditorFrame(m_camera);
		if (frame != eEditorGoesOn)
		{
			Stop(frame == eEditorClosed ? "by the user" : "the interface cannot be drawn");
			return;
		}
		if (!m_level)
		{
			const SEdState& s = EditorShell().State();
			m_scene.Clear();
			StubScene(m_model, s.play.t_us, s.view.active != eViewFirst, m_scene);
			RenderSetScene(&m_scene, kStubSky);
		}
		const u32 now = Device.dwTimeContinual, dt = Device.Paused() ? 0 : _min(now - m_last_ms, u32(100));
		m_last_ms = now;
		plan.engine_dt_ms		= dt;
		plan.show_global_us		= s64(Device.dwTimeGlobal + dt) * 1000;
		plan.show_continual_ms	= now;
		plan.show_dt			= float(dt) * 0.001f;
		plan.post_dt			= plan.show_dt;
		plan.flags				= SRM_FRAME_PRESENT | SRM_FRAME_NO_OVERLAYS | (m_level ? SRM_FRAME_WORLD : 0);
	}
	virtual BOOL BeginShow(SSrmRenderCamera& camera)	{ camera = m_camera; return g_pGameLevel == m_level; }
	virtual void AfterRender()							{}
	virtual void OnAppEnd()								{ Stop("the game ends"); }

	CStubModel				m_model;

private:
	bool					m_running, m_menu;
	IGame_Level*			m_level;
	u32						m_last_ms;
	SSrmRenderCamera		m_camera;
	srmui::CWorldDrawList	m_scene;
};

CStubHost			s_host;			// static: all zero, so it does not run

// A place where the hit test gives kind (axis -1: any) around key of the first shot.
bool find_hit(int kind, int axis, int key, float& x, float& y)
{
	CEdShell& s = shell();
	const float w = float(Device.dwWidth), h = float(Device.dwHeight);
	SEdViewProj vp;
	EdViewProjOf(s_camera, w, h, kEdNear, kEdFar, vp);
	std::vector<SEdShotShown> shown;
	EdShotsShown(s.Project(), s.State().sel, *s_model, s.State().play.t_us, shown);
	std::vector<SEdKeyPlace> places;
	EdKeyPlaces(s.Project(), s.State().sel, vp, shown, places);
	for (u32 i = 0; i < places.size(); ++i)
		if (places[i].shot == 0 && places[i].key == key)
			for (int r = 0; r < 200; ++r)
				for (int a = 0; a < 64; ++a)
				{
					// whole pixels: the pointer stands on them
					x = floorf(places[i].x + float(r) * cosf(float(a) * PI_MUL_2 / 64.f));
					y = floorf(places[i].y + float(r) * sinf(float(a) * PI_MUL_2 / 64.f));
					SEdHit hit;
					EdGizmoHit(s.Project(), s.State().sel, vp, x, y, 1.f, shown, hit);
					if (hit.kind == kind && (axis < 0 || hit.axis == axis))
						return true;
				}
	return false;
}

void dump()
{
	CEdShell& s = shell();
	const SEdState& st = s.State();
	const SEdCamOut& c = s_camera;
	Msg("%s: dump size=%ux%u view=%d pos=%.3f,%.3f,%.3f yaw=%.3f pitch=%.3f roll=%.3f fov=%.2f fovy=%.3f", c_name, Device.dwWidth, Device.dwHeight, st.view.active,
		c.pose.pos[0], c.pose.pos[1], c.pose.pos[2], c.pose.yaw_deg, c.pose.pitch_deg, c.pose.roll_deg, c.pose.fov_deg, c.fov_y_deg);
	u32 keys = 0;
	for (u32 i = 0; i < s.Project().shots.size(); ++i)
		keys += s.Project().shots[i].path.key.size();
	float key[3] = { 0.f, 0.f, 0.f };
	EdGizmoPosition(s.Project(), st.sel, key);
	LPCSTR ir = pInput && pInput->CurrentIR() ? typeid(*pInput->CurrentIR()).name() : "-";
	CUICursor* cursor = UI() ? GetUICursor() : NULL;
	Msg("%s: dump t=%d playing=%d capture=%d drag=%d dialog=%d hidden=%d shots=%u keys=%u sel=%d key=%.3f,%.3f,%.3f undo=%u hover=%d axis=%d speed=%.2f cursor=%.1f,%.1f vis=%d ir=%s",
		c_name, int(st.play.t_us / 1000), st.play.playing ? 1 : 0, InputCaptured() ? 1 : 0, st.drag.kind, st.dialog, s.Ctx().panels_hidden ? 1 : 0, u32(s.Project().shots.size()), keys,
		st.sel.kind, key[0], key[1], key[2], u32(s.Undo().UndoCount()), s.Hover().kind, s.Hover().axis, st.view.fly_speed, cursor ? cursor->GetPos().x : 0.f,
		cursor ? cursor->GetPos().y : 0.f, cursor && cursor->IsVisible() ? 1 : 0, ir);
	string256 report;
	RenderReport(report);
	Msg("%s: dump %s", c_name, report);
}

}	// namespace host_detail

// srm_demos_test_shell                       opens the shell over the stub model, with a level over the level
// Over an open demo the editor of that demo answers: point, shot, dump, and
//   seek <ms>                                as a click on the time line
//   stage <name>                             a state of StubStage, the pointer nowhere
//   point <x> <y> | key <n> | axis <0..2> | away   puts the pointer there (key: of the first shot; axis: of the selected key)
//   shot <name>                              the last finished frame, with cursor, console and overlays, as <name>.tga (letters, digits, _ and -);
//                                            not in full screen
//   dump | close
void TestShell(LPCSTR args)
{
	using namespace host_detail;
	string64 verb, a, b;
	verb[0] = a[0] = b[0] = 0;
	sscanf(args, "%63s %63s %63s", verb, a, b);
	if (!verb[0])
	{
		s_host.Start();
		return;
	}
	if (!xr_strcmp(verb, "shot") && a[0])			// also without the editor, to compare with
	{
		Msg("%s %s: shot %s", RenderShot(a) ? "-" : "!", c_name, a);
		return;
	}
	if (!EditorIsOpen())
	{
		Msg("%s: closed, owner=%s", c_name, SRMDemoExclusiveOwner() ? SRMDemoExclusiveOwner() : "free");
		return;
	}
	float x = 0.f, y = 0.f;
	if (!xr_strcmp(verb, "dump"))
		dump();
	else if (!xr_strcmp(verb, "seek") && a[0])
		EdRunWith(EdCmd(CMD_SEEK, 0, s64(atoi(a)) * 1000), shell().State(), shell().Project(), shell().Undo(), *s_model, shell().Ctx());
	else if (!xr_strcmp(verb, "close") && s_host.Running())
		s_host.Stop("by command");
	else if (!xr_strcmp(verb, "stage") && s_host.Running() && StubStage(shell(), s_host.m_model, a))
		InputPointerAway(true);
	else if (!xr_strcmp(verb, "point") && !xr_strcmp(a, "away"))
		InputPointerAway(true);
	else if (!xr_strcmp(verb, "point") && b[0])
	{
		const std::vector<int>& keys = shell().State().sel.keys;
		const int selected = keys.empty() ? -1 : keys[0];
		const bool key = !xr_strcmp(a, "key"), axis = !xr_strcmp(a, "axis");
		if (!key && !axis)
			InputPointAt(float(atof(a)), float(atof(b)));
		else if (find_hit(key ? eHitKey : eHitAxis, key ? -1 : atoi(b), key ? atoi(b) : selected, x, y))
		{
			InputPointAt(x, y);
			Msg("%s: %s %s at %.0f,%.0f", c_name, a, b, x, y);
		}
		else
			Msg("! %s: no %s %s on the screen", c_name, a, b);
	}
	else
		Msg("! %s: stage <name> | point <x> <y> | point key <n> | point axis <0..2> | point away | shot <name> | dump | close", c_name);
}

}}
