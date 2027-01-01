#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "TasEdView.h"
#include "TasEdArrivals.h"
#include "core/TasEdCamera.h"
#include "core/TasEdDocument.h"
#include "core/TasEdModel.h"
#include "TasEdSessionModel.h"
#include "ui/TasEdShell.h"
#include "../../TASEditorHost.h"
#include "../../CameraManager.h"
#include "../../xr_collide_form.h"
#include "../../SkeletonCustom.h"
#include "../Actor.h"
#include "../Level.h"
#include "../HUDManager.h"
#include "../UI.h"
#include "../ui/UIMainIngameWnd.h"
#include "../level_changer.h"
#include "../GameMtlLib.h"

namespace tased { void FrameDumpFollow(); }       // TasEdFrame.cpp: a line of the view dump
// TasEdFrame.cpp: a camera bookmark saved from or loaded into the shell's camera (CEditorShell::SaveBookmark,
// LoadBookmark); FALSE with the reason, or with an empty reason when no shell is attached.
namespace tased { bool FrameBookmark(bool save, int slot, std::string& out_text, std::string& out_error); }

// The editor's view of the level (TasEdView.h). The state below is set only while a session is open;
// ViewSessionEnd puts everything back. The shell (TasEdFrame.cpp) hands its output to ViewApply once
// per frame. The console commands of this task drive an editor camera of their own (CEditorCamera of
// the front end) and hand its pose to ViewApply once per frame; from the first of them in a session
// the view is theirs (ViewConsoleCamera) and the shell's output is not applied.

namespace
{
	const char* const c_log_prefix = "[tas_editor]";

	struct SGameViewState
	{
		bool					camera_set;         // the frame is rendered through pose
		tased::SCameraPose		pose;
		bool					hud_hidden;         // CHUDManager draws neither the weapon nor the HUD
		bool					hud_was_hidden;     // the first frame the HUD is drawn again updates the main in-game window once
		bool					hud_map_hidden;     // first person with the editor's panels shown: the minimap under the top bar is not drawn
		bool					body_forced;        // outside first person: the actor's visibility is set after each of its updates
		bool					body_hidden;        // hide_body: the real actor is not at the playhead
		bool					overlays_set;       // g_tas_editor_hide_overlays was written by the view
		bool					muted;              // the listener gain is 0
		int						hud_test;           // tas_editor_view_hud: 0 auto, 1 show, 2 hide (a switch of the tests)
		// The interim camera of the console commands.
		int						mode;               // tased::ECameraMode
		bool					camera_ready;       // the editor camera was put behind the actor once
		bool					console_owned;      // a camera command of the console ran in this session: the view is the console's (ViewConsoleCamera)
		u32						frame_ms;           // Device.dwTimeContinual of the last ViewFrame
		tased::CEditorCamera*	camera;
		// The level changers of the level the cache was made for.
		const void*				changers_level;
		xr_vector<tased::SLevelChangerView>* changers;
	};

	SGameViewState& view()
	{
		static SGameViewState s;
		static bool first = true;
		if (first)
		{
			first				= false;
			ZeroMemory			(&s.pose, sizeof(s.pose));
			s.camera_set		= false;
			s.hud_hidden		= false;
			s.hud_was_hidden	= false;
			s.hud_map_hidden	= false;
			s.body_forced		= false;
			s.body_hidden		= false;
			s.overlays_set		= false;
			s.muted				= false;
			s.hud_test			= 0;
			s.mode				= tased::eCameraFirstPerson;
			s.camera_ready		= false;
			s.console_owned		= false;
			s.frame_ms			= 0;
			s.camera			= NULL;
			s.changers_level	= NULL;
			s.changers			= NULL;
		}
		return s;
	}

	// The editor camera and the changer cache: made on the first use by a session (the console
	// commands, ViewApply, ViewFrame, the changer list), freed by ViewAppEnd. The engine's hooks
	// (ViewHudHidden, ViewAfterActorUpdate, the render camera) never allocate.
	SGameViewState& view_objects()
	{
		SGameViewState& s		= view();
		if (!s.camera)
			s.camera			= xr_new<tased::CEditorCamera>();
		if (!s.changers)
			s.changers			= xr_new<xr_vector<tased::SLevelChangerView> >();
		return s;
	}

	const char* mode_name(int mode)
	{
		switch (mode)
		{
		case tased::eCameraFree:		return "free";
		case tased::eCameraFollow:		return "follow";
		case tased::eCameraTop:			return "top";
		}
		return "first";
	}

	// The engine's camera vectors of a pose (core/TasEdCamera.h): the direction (sin yaw cos pitch,
	// -sin pitch, cos yaw cos pitch), the up vector (sin yaw sin pitch, cos pitch, cos yaw sin pitch),
	// right = up x direction.
	void pose_vectors(const tased::SCameraPose& pose, Fvector& dir, Fvector& up, Fvector& right)
	{
		const float sy = _sin(pose.yaw), cy = _cos(pose.yaw), sp = _sin(pose.pitch), cp = _cos(pose.pitch);
		dir.set				(sy * cp, -sp, cy * cp);
		up.set				(sy * sp, cp, cy * sp);
		right.crossproduct	(up, dir);
		dir.normalize		();
		up.normalize		();
		right.normalize		();
	}

	// The actor's body: shown (or hidden, hide_body) outside first person; given back to the game's own
	// rule (visible when the view is not the actor's eyes) when the view returns to first person.
	void set_body(bool forced, bool hidden)
	{
		SGameViewState& s		= view();
		if (s.body_forced && !forced && g_actor)
			g_actor->setVisible	(!g_actor->HUDview());
		s.body_forced		= forced;
		s.body_hidden		= hidden;
		if (forced && g_actor)
			g_actor->setVisible	(!hidden);
	}

	void set_hud_hidden(bool hidden)
	{
		SGameViewState& s		= view();
		if (s.hud_hidden && !hidden)
			s.hud_was_hidden	= true;
		s.hud_hidden		= hidden;
	}

	void set_muted(bool muted)
	{
		SGameViewState& s		= view();
		if (muted)
		{
			// Every frame: the precache's end sets the gain back to 1 (CRenderDevice::End).
			if (::Sound)
				::Sound->set_master_volume(0.f);
			if (!s.muted)
			{
				s.muted		= true;
				Msg			("%s view sound muted", c_log_prefix);
			}
			return;
		}
		if (!s.muted)
			return;
		s.muted				= false;
		// While a precache counts down the engine holds the gain at 0 and puts 1 back at its end.
		if (::Sound && Device.dwPrecacheFrame == 0)
			::Sound->set_master_volume(1.f);
		Msg					("%s view sound restored", c_log_prefix);
	}

	// The ray of IWorldQuery: a collider of its own against the static model of the level, so that no
	// shared collision result (XRC, the object space's buffers) is touched.
	class CLevelRay : public tased::IWorldQuery
	{
	public:
		virtual bool RayLevel(const float origin[3], const float direction[3], float max_distance, float& out_distance, float out_normal[3])
		{
			return ray(origin, direction, max_distance, false, out_distance, out_normal);
		}

		// The same without the faces of passable materials (bushes, foliage: the actor walks through
		// them and the game's own camera ignores them, ActorCameras.cpp).
		virtual bool RaySolid(const float origin[3], const float direction[3], float max_distance, float& out_distance, float out_normal[3])
		{
			return ray(origin, direction, max_distance, true, out_distance, out_normal);
		}

	private:
		bool ray(const float origin[3], const float direction[3], float max_distance, bool solid, float& out_distance, float out_normal[3])
		{
			if (!g_pGameLevel || max_distance <= 0.f)
				return false;
			Fvector o, d;
			o.set				(origin[0], origin[1], origin[2]);
			d.set				(direction[0], direction[1], direction[2]);
			if (d.magnitude() < EPS_S)
				return false;
			d.normalize			();
			CDB::COLLIDER		collider;
			collider.ray_options(solid ? 0 : CDB::OPT_ONLYNEAREST);
			collider.ray_query	(Level().ObjectSpace.GetStaticModel(), o, d, max_distance);
			const CDB::RESULT* r	= 0;
			for (const CDB::RESULT* it = collider.r_begin(); it != collider.r_end(); ++it)
			{
				if (solid && GMLib.GetMaterialByIdx(it->material)->Flags.is(SGameMtl::flPassable))
					continue;
				if (!r || it->range < r->range)
					r				= it;
			}
			if (!r)
				return false;
			Fvector e1, e2, n;
			e1.sub				(r->verts[1], r->verts[0]);
			e2.sub				(r->verts[2], r->verts[0]);
			n.crossproduct		(e1, e2);
			if (n.magnitude() < EPS_S)
				n.set			(-d.x, -d.y, -d.z);
			n.normalize			();
			if (n.dotproduct(d) > 0.f)
				n.invert		();          // the side the ray came from
			out_distance		= r->range;
			out_normal[0]		= n.x;
			out_normal[1]		= n.y;
			out_normal[2]		= n.z;
			return true;
		}
	};

	// The interim camera: the console's mode as the shell's output.
	void apply_console_frame()
	{
		SGameViewState& s		= view_objects();
		tased::SShellOutput	out;
		ZeroMemory			(&out, sizeof(out));
		out.close_request	= -1;
		out.use_actor_camera	= s.mode == tased::eCameraFirstPerson;
		out.hide_hud		= !out.use_actor_camera;
		out.hide_body		= false;
		out.hide_overlays	= out.use_actor_camera;      // the panels are hidden in first person (spec F9)
		out.camera			= s.camera->Pose();
		tased::ViewApply	(out);
	}

	void actor_pose(tased::SVec& position, float& yaw, float& pitch)
	{
		const Fvector& p	= g_actor->Position();
		position.x			= p.x;
		position.y			= p.y;
		position.z			= p.z;
		yaw					= g_actor->get_camera_yaw();
		pitch				= g_actor->get_camera_pitch();
	}

	// The interim camera of the frame (ViewFrame without the mute, which belongs to the session's pace).
	void camera_frame()
	{
		SGameViewState& s		= view_objects();
		const u32 now			= Device.dwTimeContinual;
		const float dt			= s.frame_ms ? float(now - s.frame_ms) * 0.001f : 0.f;
		s.frame_ms				= now;
		if (s.mode != tased::eCameraFirstPerson)
		{
			if (g_actor)
			{
				tased::SVec position;
				float yaw, pitch;
				actor_pose		(position, yaw, pitch);
				tased::SCameraInput	in;
				ZeroMemory		(&in, sizeof(in));
				in.dt			= dt;
				s.camera->SetAspect	(float(Device.dwWidth) / float(Device.dwHeight));
				s.camera->Update	(tased::ECameraMode(s.mode), in, position, yaw, pitch, position);
			}
			apply_console_frame	();
		}
		// On hold frames the actor's updates do not run: the body follows the view here too.
		if (s.body_forced && g_actor)
			g_actor->setVisible	(!s.body_hidden);
	}
}

namespace tased {

void ViewSetCamera(const SCameraPose* pose)
{
	SGameViewState& s			= view();
	if (!pose || !TasEdSessionOpen())
	{
		s.camera_set		= false;
		return;
	}
	s.pose					= *pose;
	s.camera_set			= true;
}

bool ViewHudHidden()
{
	const SGameViewState& s	= view();
	if (s.hud_test == 1)
		return false;
	if (s.hud_test == 2)
		return true;
	return s.hud_hidden;
}

bool ViewHudMapHidden()
{
	const SGameViewState& s	= view();
	if (s.hud_test)
		return false;
	// The console's camera draws nothing of the shell: no panel covers the HUD then.
	return TasEdSessionOpen() && s.hud_map_hidden && !ViewConsoleCamera();
}

void ViewApply(const SShellOutput& out)
{
	if (!TasEdSessionOpen())
		return;
	SGameViewState& s			= view_objects();
	ViewSetCamera			(out.use_actor_camera ? NULL : &out.camera);
	set_hud_hidden			(!out.use_actor_camera && out.hide_hud);
	// Spec F9 for the game's HUD as for the mod's overlays: in first person the HUD is the game's,
	// but the pieces of its main window lie under the panels (the minimap under the top bar, the
	// motion icon and the health bars at the timeline's edge), so that window is drawn only while
	// the panels are hidden. The weapon and the crosshair stay.
	s.hud_map_hidden		= out.use_actor_camera && out.hide_hud_map;
	set_body				(!out.use_actor_camera, out.hide_body);
	// The mod's overlays are hidden while the editor's panels and world layer are visible (spec F9).
	g_tas_editor_hide_overlays	= out.hide_overlays ? FALSE : TRUE;
	s.overlays_set			= true;
}

const xr_vector<SLevelChangerView>& ViewLevelChangers()
{
	static xr_vector<SLevelChangerView>	none;
	if (!g_pGameLevel)
		return none;
	SGameViewState& s			= view_objects();
	if (s.changers_level != g_pGameLevel)
	{
		xr_vector<SLevelChangerView>	made;
		ViewCollectLevelChangers(made);
	}
	return *s.changers;
}

IWorldQuery& ViewWorldQuery()
{
	static CLevelRay ray;
	return ray;
}

// The changer list made from the level's objects now, without the cache (ViewCollectLevelChangers keeps
// it; the dev dump compares the two).
static void collect_changers(xr_vector<SLevelChangerView>& out)
{
	out.clear				();
	// Destinations: the arrival points of every level whose changer is on this level (spawn file).
	const shared_str this_level	= Level().name();
	xr_vector<SLevelInfo>	levels;
	LevelList				(levels);
	xr_vector<SArrival>		arrivals;
	xr_vector<SArrival>		from_here;
	for (u32 i = 0; i < levels.size(); ++i)
	{
		ArrivalList			(levels[i].name, arrivals);
		for (u32 k = 0; k < arrivals.size(); ++k)
			if (!_stricmp(arrivals[k].from_level, *this_level))
				from_here.push_back(arrivals[k]);
	}
	for (u32 i = 0; i < Level().Objects.o_count(); ++i)
	{
		CObject* object		= Level().Objects.o_get_by_iterator(i);
		CLevelChanger* changer	= smart_cast<CLevelChanger*>(object);
		CCF_Shape* shape	= changer ? (CCF_Shape*)changer->CFORM() : NULL;      // a level changer's form is always its CCF_Shape (level_changer.cpp)
		if (!shape || shape->Shapes().empty())
			continue;
		SLevelChangerView	v;
		v.name				= *changer->cName();
		for (u32 k = 0; k < from_here.size(); ++k)
			if (!xr_strcmp(from_here[k].changer_name, *changer->cName()))
				v.destination	= from_here[k].level_name;
		// Every shape in world space as CCF_Shape::ContactSphere tests it (xr_collide_form.cpp): a box is
		// the unit cube of +-0.5 under XFORM * T, so its centre is XFORM applied to T.c and its half axes
		// are XFORM's rotation of T.i, T.j and T.k halved; a sphere is its centre under XFORM with its
		// radius. A changer of several shapes keeps each of them: the box around them all would stand
		// where the game tests nothing (l07_military exit_to_bar_01 has three boxes, two of them turned).
		const Fmatrix& xform	= changer->XFORM();
		xr_vector<CCF_Shape::shape_def>& shapes = shape->Shapes();
		for (u32 k = 0; k < shapes.size(); ++k)
		{
			SLevelChangerShape	sh;
			Fvector				center, ax, ay, az;
			if (shapes[k].type == 1)
			{
				const Fmatrix& b	= shapes[k].data.box;
				xform.transform_tiny(center, b.c);
				xform.transform_dir	(ax, b.i);	ax.mul(0.5f);
				xform.transform_dir	(ay, b.j);	ay.mul(0.5f);
				xform.transform_dir	(az, b.k);	az.mul(0.5f);
				sh.sphere			= false;
				sh.radius			= 0;
			}
			else if (shapes[k].type == 0)
			{
				const Fsphere& sp	= shapes[k].data.sphere;
				xform.transform_tiny(center, sp.P);
				ax.set				(sp.R, 0, 0);
				ay.set				(0, sp.R, 0);
				az.set				(0, 0, sp.R);
				sh.sphere			= true;
				sh.radius			= sp.R;
			}
			else
				continue;				// ContactSphere tests no other kind either
			sh.center[0] = center.x;	sh.center[1] = center.y;	sh.center[2] = center.z;
			sh.axis_x[0] = ax.x;		sh.axis_x[1] = ax.y;		sh.axis_x[2] = ax.z;
			sh.axis_y[0] = ay.x;		sh.axis_y[1] = ay.y;		sh.axis_y[2] = ay.z;
			sh.axis_z[0] = az.x;		sh.axis_z[1] = az.y;		sh.axis_z[2] = az.z;
			v.shapes.push_back	(sh);
		}
		if (v.shapes.empty())
			continue;
		out.push_back		(v);
	}
}

void ViewCollectLevelChangers(xr_vector<SLevelChangerView>& out)
{
	out.clear				();
	if (!g_pGameLevel)
		return;
	SGameViewState& s			= view_objects();
	if (s.changers_level == g_pGameLevel)
	{
		out					= *s.changers;
		return;
	}
	collect_changers		(out);
	*s.changers				= out;
	s.changers_level		= g_pGameLevel;
}

// One line per shape of a changer as the editor holds it (box: centre and half axes; sphere: centre
// and radius, in the words of the "game" lines of TasEdDevHost.cpp), or "none".
static void dev_print_changer(const char* prefix, const char* what, const char* name, int index, const SLevelChangerView* v)
{
	if (!v)
	{
		Msg("%s lcdump %s name=%s none", prefix, what, name);
		return;
	}
	Msg("%s lcdump %s name=%s idx=%d to=%s shapes=%u", prefix, what, name, index, v->destination.c_str(), (u32)v->shapes.size());
	for (u32 k = 0; k < v->shapes.size(); ++k)
	{
		const SLevelChangerShape& sh = v->shapes[k];
		if (sh.sphere)
			Msg("%s lcdump %s name=%s idx=%u type=sphere c=%.3f,%.3f,%.3f R=%.3f", prefix, what, name, k,
				sh.center[0], sh.center[1], sh.center[2], sh.radius);
		else
			Msg("%s lcdump %s name=%s idx=%u type=box c=%.3f,%.3f,%.3f hx=%.3f,%.3f,%.3f hy=%.3f,%.3f,%.3f hz=%.3f,%.3f,%.3f", prefix, what,
				name, k, sh.center[0], sh.center[1], sh.center[2], sh.axis_x[0], sh.axis_x[1], sh.axis_x[2],
				sh.axis_y[0], sh.axis_y[1], sh.axis_y[2], sh.axis_z[0], sh.axis_z[1], sh.axis_z[2]);
	}
}

static int dev_find_changer(const xr_vector<SLevelChangerView>& list, const char* name)
{
	for (u32 i = 0; i < list.size(); ++i)
		if (!xr_strcmp(list[i].name.c_str(), name))
			return (int)i;
	return -1;
}

// "tas_editor_dev changer_shapes" (TasEdDevHost.cpp): the cached changer list as it is (key, size, every
// entry in the order the world layer reads it) and, per changer object of the level, its cached entry
// and one made now. Neither the cache nor its key is touched, and the cache is not allocated without a
// session (view(), not view_objects()), so the dump shows what the editor draws at this moment.
void ViewDevDumpChangers(const char* prefix)
{
	SGameViewState& s			= view();
	const xr_vector<SLevelChangerView>* cache	= s.changers;
	Msg("%s lcdump cache key=%p level=%p current=%d allocated=%d size=%u", prefix, s.changers_level, g_pGameLevel,
		s.changers_level && s.changers_level == g_pGameLevel ? 1 : 0, cache ? 1 : 0, cache ? (u32)cache->size() : 0);
	if (cache)
		for (u32 i = 0; i < cache->size(); ++i)
			dev_print_changer(prefix, "cacheidx", (*cache)[i].name.c_str(), (int)i, &(*cache)[i]);
	if (!g_pGameLevel)
		return;
	xr_vector<SLevelChangerView>	fresh;
	collect_changers		(fresh);
	Msg("%s lcdump fresh size=%u", prefix, (u32)fresh.size());
	for (u32 i = 0; i < Level().Objects.o_count(); ++i)
	{
		CLevelChanger* changer	= smart_cast<CLevelChanger*>(Level().Objects.o_get_by_iterator(i));
		if (!changer)
			continue;
		const char* name	= *changer->cName();
		const int cached	= cache ? dev_find_changer(*cache, name) : -1;
		const int made		= dev_find_changer(fresh, name);
		dev_print_changer	(prefix, "cache", name, cached, cached < 0 ? NULL : &(*cache)[cached]);
		dev_print_changer	(prefix, "fresh", name, made, made < 0 ? NULL : &fresh[made]);
	}
}

// The first-person view while a precache counts in a frozen mode (an early start): the precache's
// camera sweep turns the device's camera every frame (CRenderDevice::Run), and a frozen actor does not
// turn it back. The render draws the actor's own camera; the device keeps the game's values, which the
// render puts back after End (tas_ed_render), so the game reads what it read before. Whether the
// precache counts is read at the start of the frame (ViewFrame): a hold frame renders with the counter
// set to 0.
static bool s_precache_counting = false;
static bool precache_actor_camera(STASEdRenderCamera& out)
{
	if (!g_tas_editor_owns_frame || !s_precache_counting || !g_actor)
		return false;
	const CCameraManager& cameras	= g_actor->Cameras();
	out.position			= cameras.Pos();
	out.direction			= cameras.Dir();
	out.top					= cameras.Up();
	out.right				= cameras.Right();
	out.fov_deg				= Device.fFOV;
	out.aspect				= Device.fASPECT;
	return true;
}

bool ViewRenderCamera(STASEdRenderCamera& out)
{
	SGameViewState& s			= view();
	if (!TasEdSessionOpen())
		return false;
	if (!s.camera_set)
		return precache_actor_camera(out);
	Fvector dir, up, right;
	pose_vectors			(s.pose, dir, up, right);
	out.position.set		(s.pose.position.x, s.pose.position.y, s.pose.position.z);
	out.direction			= dir;
	out.top					= up;
	out.right				= right;
	out.fov_deg				= s.pose.fov_deg > 1.f ? s.pose.fov_deg : Device.fFOV;
	// The aspect of the back buffer as it is now (the shell's picking projects with it): Device.fASPECT
	// follows a change of the window only through the actor's camera update, which hold frames do not
	// run (G2-M11, Task 20 of plan 2).
	out.aspect				= Device.fWidth_2 > 0.f ? Device.fHeight_2 / Device.fWidth_2 : Device.fASPECT;
	// The actor's post-process effects (hit blur, noise, colour) belong to the actor's eyes.
	CCameraManager::ResetPP	();
	return true;
}

void ViewHudBeforeDraw()
{
	SGameViewState& s			= view();
	if (!s.hud_was_hidden)
		return;
	s.hud_was_hidden		= false;
	// The main in-game window keeps a pointer to the actor that only its update refreshes (verification
	// hole 2): after a reload under a hidden HUD it would draw a destroyed actor.
	CUI* ui					= g_pGameLevel ? HUD().GetUI() : NULL;
	if (ui && ui->UIMainIngameWnd && Level().CurrentEntity())
		ui->UIMainIngameWnd->Update();
}

void ViewAfterActorUpdate(CObject* actor)
{
	SGameViewState& s			= view();
	if (!s.body_forced || !actor || actor != static_cast<CObject*>(g_actor))
		return;
	actor->setVisible		(!s.body_hidden);
}

// A4 (design 2026-12-09-tas-grenade-stable; round 2 ruling 3: in every view). On R1 the first-person game calculates the actor's
// bones every rendered frame through Render_First's shadow pass (CActor::renderable_Render -> CGameObject::renderable_Render ->
// add_Visual -> add_leafs_Dynamic -> CalculateBones(TRUE), r__dsgraph_build.cpp); only R1 calls Render_First (FStaticRender.cpp).
// The editor's hidden view skips that render (ViewHudHidden: Render_First returns at once), and a simulated batch renders once
// for many ticks, so the actor's box, Center() and Radius(), which only CalculateBones writes (every 32nd to 62nd real
// calculation, SkeletonRigid.cpp), kept whatever the last calculation left: in 9 of 9 re-runs after a first-person live run the
// spawn box (spec section 1). Called after each tick's updates and parallel work, where the frame's render would follow, so the
// next tick's readers see the pose the true run's readers see. Render_First's conditions are its own, without the editor's
// ViewHudHidden. Nothing without a session, in a frozen world (its stand-ins stay) or on another renderer.
void ViewLiveBones()
{
	if (!TasEdSessionOpen() || g_tas_world_frozen || !g_pGameLevel || !::Render
		|| ::Render->get_generation() != IRender_interface::GENERATION_R1)
		return;
	if (!psHUD_Flags.is(HUD_WEAPON|HUD_WEAPON_RT) || !HUD().GetUI())
		return;
	CObject* view_entity		= g_pGameLevel->CurrentViewEntity();
	CActor* actor				= view_entity ? smart_cast<CActor*>(view_entity) : NULL;
	if (!actor || !actor->HUDview())
		return;
	CKinematics* kinematics		= smart_cast<CKinematics*>(actor->Visual());
	if (kinematics)
		kinematics->CalculateBones	(TRUE);
}

void ViewFrame(bool off_real_time)
{
	// Read at the start of the frame: the render of a hold frame runs with the counter set to 0 (device.cpp).
	s_precache_counting		= Device.dwPrecacheFrame > 0;
	if (!TasEdSessionOpen())
		return;
	camera_frame			();
	set_muted				(off_real_time);
}

void ViewBootEnd()
{
	// The level's objects are all spawned now; a list made during the boot may be partial, and a new
	// level object may reuse the old one's address.
	SGameViewState& s			= view();
	s.changers_level		= NULL;
	if (s.changers)
		s.changers->clear	();
}

void ViewAppEnd()
{
	SGameViewState& s			= view();
	xr_delete				(s.camera);
	xr_delete				(s.changers);
	s.changers_level		= NULL;
}

void ViewSessionEnd()
{
	SGameViewState& s			= view();
	s.camera_set			= false;
	set_hud_hidden			(false);
	s.hud_map_hidden		= false;
	if (s.body_forced)
		set_body			(false, false);
	if (s.overlays_set)
	{
		g_tas_editor_hide_overlays	= FALSE;
		s.overlays_set		= false;
	}
	set_muted				(false);
	if (s.hud_test)
		s.hud_was_hidden	= true;
	s.hud_test				= 0;
	s.mode					= eCameraFirstPerson;
	s.camera_ready			= false;
	s.console_owned			= false;
	s.frame_ms				= 0;
	s.changers_level		= NULL;
	if (s.changers)
		s.changers->clear	();
}

bool ViewConsoleCamera()
{
	return view().console_owned && TasEdSessionOpen();
}

void ViewConsoleMode(const char* mode)
{
	SGameViewState& s			= view_objects();
	if (!TasEdSessionOpen())
	{
		Msg					("%s error: no session", c_log_prefix);
		return;
	}
	// "editor": the view goes back to the editor's shell (its camera and its drawing, ViewConsoleCamera).
	if (mode && !_stricmp(mode, "editor"))
	{
		s.console_owned		= false;
		Msg					("%s cam editor", c_log_prefix);
		return;
	}
	int wanted				= -1;
	if (mode && !_stricmp(mode, "free"))			wanted = eCameraFree;
	else if (mode && !_stricmp(mode, "follow"))		wanted = eCameraFollow;
	else if (mode && !_stricmp(mode, "first"))		wanted = eCameraFirstPerson;
	else if (mode && !_stricmp(mode, "top"))		wanted = eCameraTop;
	if (wanted < 0)
	{
		Msg					("%s error: usage tas_editor_cam <free|follow|first|top|editor>", c_log_prefix);
		return;
	}
	if (!s.camera_ready && g_actor)
	{
		SVec position;
		float yaw, pitch;
		actor_pose			(position, yaw, pitch);
		s.camera->Reset		(position, yaw);             // behind and above the actor
		s.camera_ready		= true;
	}
	s.mode					= wanted;
	s.console_owned			= true;
	if (wanted == eCameraFirstPerson)
		apply_console_frame	();
	else
		camera_frame		();     // the mute is left to the session's pace (ViewFrame)
	Msg						("%s cam %s", c_log_prefix, mode_name(s.mode));
}

void ViewConsoleSet(const char* args)
{
	SGameViewState& s			= view_objects();
	float x, y, z, yaw_deg, pitch_deg;
	if (!TasEdSessionOpen())
	{
		Msg					("%s error: no session", c_log_prefix);
		return;
	}
	// sscanf takes "nan" and "inf": a pose that is not finite never reaches the render camera (G2-M12).
	if (!args || 5 != sscanf(args, "%f,%f,%f,%f,%f", &x, &y, &z, &yaw_deg, &pitch_deg)
		|| !_finite(x) || !_finite(y) || !_finite(z) || !_finite(yaw_deg) || !_finite(pitch_deg))
	{
		Msg					("%s error: usage tas_editor_cam_set <x,y,z,yaw_deg,pitch_deg>", c_log_prefix);
		return;
	}
	SCameraPose pose		= s.camera->Pose();
	pose.position.x			= x;
	pose.position.y			= y;
	pose.position.z			= z;
	pose.yaw				= deg2rad(yaw_deg);
	pose.pitch				= deg2rad(pitch_deg);
	s.camera->SetPose		(pose);
	s.camera_ready			= true;
	s.console_owned			= true;
	s.mode					= eCameraFree;
	camera_frame			();
	Msg						("%s cam_set %.3f,%.3f,%.3f,%.3f,%.3f", c_log_prefix, x, y, z, yaw_deg, pitch_deg);
}

void ViewConsoleBookmark(const char* args)
{
	SGameViewState& s			= view_objects();
	string64 verb;
	int slot				= 0;
	verb[0]					= 0;
	if (!TasEdSessionOpen())
	{
		Msg					("%s error: no session", c_log_prefix);
		return;
	}
	if (!args || 2 != sscanf(args, "%63s %d", verb, &slot) || slot < 1 || slot > 4 || (_stricmp(verb, "save") && _stricmp(verb, "load")))
	{
		Msg					("%s error: usage tas_editor_cam_bookmark <save|load> <1..4>", c_log_prefix);
		return;
	}
	// Bookmarks: "camera_<n> = x,y,z,yaw_deg,pitch_deg" in the [editor] section of the session's
	// document (spec 9). A bookmark is a quiet edit of the document (CSessionModel::ChangeQuietly): no
	// undo step and no new run (the replayer ignores [editor], X3), so the path, the last live run and
	// the verification stay; the next save writes it into the file.
	// While the editor owns the view (no console camera command since the open or "tas_editor_cam
	// editor"), a bookmark is the shell's camera, as the keys F1 to F4 and Ctrl+F1 to Ctrl+F4 use it
	// (plan 3 Task 24): the view stays the editor's.
	if (!ViewConsoleCamera())
	{
		std::string			text, error;
		const bool save		= !_stricmp(verb, "save");
		if (FrameBookmark(save, slot, text, error))
		{
			Msg				("%s cam_bookmark %s %d %s", c_log_prefix, save ? "save" : "load", slot, text.c_str());
			return;
		}
		if (!error.empty())
		{
			Msg				("%s error: %s", c_log_prefix, error.c_str());
			return;
		}
	}
	string32 key;
	sprintf_s				(key, sizeof(key), "camera_%d", slot);
	if (!_stricmp(verb, "save"))
	{
		const SCameraPose& p	= s.camera->Pose();
		string256 text;
		sprintf_s			(text, sizeof(text), "%s=%.3f,%.3f,%.3f,%.3f,%.3f", key, p.position.x, p.position.y, p.position.z, rad2deg(p.yaw), rad2deg(p.pitch));
		std::string error;
		if (!SessionModelImpl().ChangeQuietly(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, text), &error))
		{
			Msg				("%s error: bookmark %d not stored: %s", c_log_prefix, slot, error.c_str());
			return;
		}
		Msg					("%s cam_bookmark save %d %s", c_log_prefix, slot, text + xr_strlen(key) + 1);
		return;
	}
	const std::string value	= editor_value(SessionModel().Document(), key);
	if (!value.empty())
	{
		string256 pose;
		strncpy_s			(pose, sizeof(pose), value.c_str(), _TRUNCATE);
		ViewConsoleSet		(pose);
		Msg					("%s cam_bookmark load %d %s", c_log_prefix, slot, pose);
		return;
	}
	Msg						("%s error: no bookmark %d", c_log_prefix, slot);
}

void ViewConsoleHud(const char* args)
{
	SGameViewState& s		= view();
	if (!TasEdSessionOpen())
	{
		Msg					("%s error: no session", c_log_prefix);
		return;
	}
	if (args && !_stricmp(args, "auto"))		s.hud_test = 0;
	else if (args && !_stricmp(args, "show"))	s.hud_test = 1;
	else if (args && !_stricmp(args, "hide"))	s.hud_test = 2;
	else
	{
		Msg					("%s error: usage tas_editor_view_hud <auto|show|hide>", c_log_prefix);
		return;
	}
	if (s.hud_test != 2)
		s.hud_was_hidden	= true;          // the main in-game window is updated before it is drawn again
	Msg						("%s view hud %s", c_log_prefix, args);
}

void ViewConsoleDump()
{
	SGameViewState& s			= view_objects();
	if (!TasEdSessionOpen())
	{
		Msg					("%s error: no session", c_log_prefix);
		return;
	}
	const SCameraPose& p	= s.camera->Pose();
	Msg("%s view cam=%s camera_set=%d hud_hidden=%d body_forced=%d overlays_hidden=%d muted=%d pose=%.3f,%.3f,%.3f,%.2f,%.2f", c_log_prefix,
		mode_name(s.mode), s.camera_set ? 1 : 0, s.hud_hidden ? 1 : 0, s.body_forced ? 1 : 0, g_tas_editor_hide_overlays ? 1 : 0, s.muted ? 1 : 0,
		p.position.x, p.position.y, p.position.z, rad2deg(p.yaw), rad2deg(p.pitch));
	if (g_actor)
	{
		const Fvector& a	= g_actor->Position();
		Msg("%s view actor pos=%.3f,%.3f,%.3f yaw=%.4f pitch=%.4f visible=%d", c_log_prefix, a.x, a.y, a.z,
			g_actor->get_camera_yaw(), g_actor->get_camera_pitch(), g_actor->getVisible() ? 1 : 0);
		// The device's camera (the game's values), the actor's own camera, whether a precache counts, whether
		// its light exists, whether the session owns the frame (no loading picture then), and the direction a
		// first-person view draws (the device's, or the actor's while a precache counts in a frozen mode).
		const Fvector actor_dir	= g_actor->Cameras().Dir();
		STASEdRenderCamera	first_person;
		const Fvector render_dir	= precache_actor_camera(first_person) ? first_person.direction : Device.vCameraDirection;
		Msg("%s view device dir=%.4f,%.4f,%.4f actor_camera dir=%.4f,%.4f,%.4f precache=%u light=%d owns_frame=%d render dir=%.4f,%.4f,%.4f", c_log_prefix,
			Device.vCameraDirection.x, Device.vCameraDirection.y, Device.vCameraDirection.z, actor_dir.x, actor_dir.y, actor_dir.z,
			Device.dwPrecacheFrame, TASEditorPrecacheLightAlive() ? 1 : 0, g_tas_editor_owns_frame ? 1 : 0, render_dir.x, render_dir.y, render_dir.z);
		// The ground under the actor: a ray straight down from 2 m above its position.
		const float origin[3]	= { a.x, a.y + 2.f, a.z };
		const float down[3]		= { 0.f, -1.f, 0.f };
		float distance		= 0, normal[3] = { 0, 0, 0 };
		if (ViewWorldQuery().RayLevel(origin, down, 100.f, distance, normal))
			Msg("%s view ray down=%.3f normal=%.3f,%.3f,%.3f", c_log_prefix, distance, normal[0], normal[1], normal[2]);
		else
			Msg("%s view ray down=none", c_log_prefix);
	}
	xr_vector<SLevelChangerView> changers;
	ViewCollectLevelChangers(changers);
	for (u32 i = 0; i < changers.size(); ++i)
	{
		// One line per changer about its largest shape (by volume; the only one of nearly every changer),
		// then the count of its shapes; "tas_editor_dev changer_shapes" prints every shape.
		const SLevelChangerView& lc = changers[i];
		u32		largest = 0;
		float	largest_volume = -1;
		for (u32 k = 0; k < lc.shapes.size(); ++k)
		{
			const SLevelChangerShape& sh = lc.shapes[k];
			const float volume	= sh.sphere ? sh.radius * sh.radius * sh.radius * 4.18879f
				: 8.f * _abs(sh.axis_x[0] * (sh.axis_y[1] * sh.axis_z[2] - sh.axis_y[2] * sh.axis_z[1]) - sh.axis_x[1] * (sh.axis_y[0] * sh.axis_z[2] - sh.axis_y[2] * sh.axis_z[0])
					+ sh.axis_x[2] * (sh.axis_y[0] * sh.axis_z[1] - sh.axis_y[1] * sh.axis_z[0]));
			if (volume > largest_volume) { largest_volume = volume; largest = k; }
		}
		if (lc.shapes.empty())
			continue;
		const SLevelChangerShape& c = lc.shapes[largest];
		Msg("%s changer name=%s to=%s pos=%.3f,%.3f,%.3f half=%.3f,%.3f,%.3f shapes=%u", c_log_prefix, lc.name.c_str(), lc.destination.empty() ? "-" : lc.destination.c_str(),
			c.center[0], c.center[1], c.center[2], _sqrt(c.axis_x[0] * c.axis_x[0] + c.axis_x[1] * c.axis_x[1] + c.axis_x[2] * c.axis_x[2]),
			_sqrt(c.axis_y[0] * c.axis_y[0] + c.axis_y[1] * c.axis_y[1] + c.axis_y[2] * c.axis_y[2]),
			_sqrt(c.axis_z[0] * c.axis_z[0] + c.axis_z[1] * c.axis_z[1] + c.axis_z[2] * c.axis_z[2]), (u32)lc.shapes.size());
	}
	Msg						("%s view changers=%u", c_log_prefix, (u32)changers.size());
	FrameDumpFollow			();
	Msg						("%s view hud_map_hidden=%d", c_log_prefix, ViewHudMapHidden() ? 1 : 0);
	FlushLog				();
}

}
