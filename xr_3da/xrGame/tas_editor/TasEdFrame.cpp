#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "TasEdSessionModel.h"
#include "TasEdSession.h"
#include "TasEdInput.h"
#include "TasEdView.h"
#include "TasEdRender.h"
#include "TasEdLiftZoneHost.h"
#include "TasTestDriver.h"
#include "core/TasEdDocument.h"
#include "core/TasEdElements.h"
#include "core/TasEdGeometry.h"
#include "ui/TasEdShell.h"
#include "ui/TasUiTheme.h"
#include "../Actor.h"
#include "../../xr_ioconsole.h"
// The game's script headers (through Actor.h) put C4995 back to its default: off again for the rest.
#pragma warning(disable: 4995)

// The editing session in the game (plan 2 Task 14): the per-frame glue that makes the shell, the
// session's model, the input receiver, the view and the renderers one editor. Once per frame of an
// open session, from the session's PlanFrame after the requests of the frame were applied (between
// ticks), in this order: the input frame (InputBuildFrame), the shell's frame with the session's
// model (CEditorShell::Frame with SessionModel()), the view (ViewApply) and the renderers
// (RenderSetFrame with the shell's draw lists and its world frame). This file owns the one shell
// object; the front end's .inl files are compiled in TasEdFrontendUnit.cpp alone.
//
// While a boot loads the level (booting, the live run's boot, the closing boot) the input of the
// frame is built and dropped, so that nothing is queued for later; the panels stay up during a reset
// and a live run's boot (the shell's frame with an empty input, a "Resetting" toast, spec 7.8), and
// nothing is drawn during the closing boot. A camera
// command of the console (tas_editor_cam and the others of TasEdView.h) puts the view under the
// console until "tas_editor_cam editor" gives it back: the shell's frame still runs, with an empty
// input frame (the real one is built and dropped), and its camera and its drawing are not applied
// (the view's own tests drive the camera that way). An unseen shell then acts on no key and no
// pointer.
//
// A live run is watched in first person (spec 11.7): when one starts (its boot) the shell's camera
// becomes first person, and when it ends the camera the user had before comes back; a camera chosen
// during the run is not kept for edit mode.
//
// The test commands (TasEdConsole.cpp): "tas_editor_ui panels <0|1>", "tas_editor_ui rect <name>"
// (the device-pixel rectangle of a named part of the last frame), "tas_editor_ui at <name>" (the
// pointer to the middle of that rectangle, as a synthetic move), "tas_editor_ui click <name>" (there,
// pressed and let go, one event per frame) and "tas_editor_project <x> <y> <z>"
// (the screen position of a world point through the last frame's camera).

extern float g_tas_editor_ui_scale;      // tas_editor_ui_scale (TasEdAtlasTexture.cpp)

namespace
{
	using namespace tased;

	const char* const	c_log_prefix		= "[tas_editor]";
	const u32			c_cost_frames		= 600;      // the frames the glue's cost is measured over, once per session
	const ui::Color		c_mark_color		= 0xFFFF00FF;   // the test mark (rect below:<metres>), a colour nothing else of the editor has
	const float			c_mark_half_m		= 0.25f;

	struct SFrameGlue
	{
		CEditorShell		shell;
		bool				attached;           // the shell has the session's model
		int					panels_request;     // tas_editor_ui panels: -1 none, else the value of panels_hidden to set
		bool				drawn;              // RenderSetFrame was given the shell's lists
		bool				logging;            // the last frame's draw lists were logged (the test driver ran)
		ui::SDrawLog		log, overlay_log;   // the texts of the last frame, for "rect text:..."
		float				dial_base;          // the yaw the dial showed when "dial:0" was asked last
		float				dial_cx, dial_cy, dial_radius;	// the dial's centre and radius at "dial:0": a drag turns about the press
		float				pip_x, pip_y, pip_tick_px;	// the selected row's pip at "pip:0" and the pixels of one tick there
		float				handle_x, handle_y;	// the gate handle at "handle:<part>": its offsets count from there
		bool				live;               // a live run (its boot included) was seen at the last frame
		int					live_camera;        // the shell's camera before that live run (ECameraMode)
		std::vector<std::string>	clicks;     // the synthetic events of "tas_editor_ui click", one posted per frame
		// The test mark of "rect below:<metres>": a square drawn into the world layer at that point, in
		// both of its passes, for the scenario of its depth test (world_depth.py); off until asked.
		bool				mark_on;
		float				mark[3];
		CWorldDrawList		marked;             // the shell's world list with the mark added
		bool				first_run;          // the session's first run was seen: the opening glide starts at its end
		int					pose_tick;          // the sample the shell's actor pose was taken from last frame, -1 the real actor
		bool				body_hidden;        // the shell's hide_body of the last frame
		std::vector<std::string>	toasts_seen;    // the toasts shown at the last frame (text and start), for the log of new ones
		std::string			click_wait;         // "tas_editor_ui click_wait <name>": clicked as soon as a frame of the shell has it
		int					leave_wait;         // the shell's LeaveWaiting() of the last frame
		bool				leave_shown;        // its panel was seen drawn (logged once per wait)
		bool				resetting;          // a boot of the session is under way: its "Resetting" toast was given
		// The cost of the glue's frame: input to draw lists, without the game's own rendering.
		LARGE_INTEGER		frequency;
		u32					cost_frames;
		double				cost_sum_ms, cost_max_ms;
		double				cost_first_ms;      // the session's first frame (the atlas is built in it): reported apart
		u32					cost_max_frame;     // the frame of cost_max_ms (0 is the first)
		bool				cost_logged;
		SFrameGlue() : attached(false), panels_request(-1), drawn(false), logging(false), dial_base(0), dial_cx(0), dial_cy(0), dial_radius(0), pip_x(0), pip_y(0), pip_tick_px(0), handle_x(0), handle_y(0), live(false), live_camera(eCameraFollow), mark_on(false), first_run(false), pose_tick(-1), body_hidden(false), leave_wait(-1), leave_shown(false), resetting(false), cost_frames(0), cost_sum_ms(0), cost_max_ms(0), cost_first_ms(0), cost_max_frame(0), cost_logged(false)
		{
			QueryPerformanceFrequency(&frequency);
		}
	};

	SFrameGlue& glue()
	{
		static SFrameGlue s;
		return s;
	}

	void clear_render()
	{
		SFrameGlue& g			= glue();
		if (!g.drawn)
			return;
		RenderSetFrame			(NULL, NULL, NULL, NULL);
		g.drawn					= false;
	}

	void attach()
	{
		SFrameGlue& g			= glue();
		if (g.attached)
			return;
		g.shell.Attach			(&SessionModel(), &ViewWorldQuery(), &InputKeys());
		g.attached				= true;
		g.cost_frames			= 0;
		g.cost_sum_ms			= 0;
		g.cost_max_ms			= 0;
		g.cost_first_ms			= 0;
		g.cost_max_frame		= 0;
		g.cost_logged			= false;
		g.dial_base				= 0;
		g.live					= false;
		g.live_camera			= eCameraFollow;
		g.first_run				= false;
		g.pose_tick				= -1;
		g.body_hidden			= false;
	}

	// Spec 11.7: first person while a live run runs, the camera of before when it has ended.
	void live_camera()
	{
		SFrameGlue& g			= glue();
		if (!g.attached)
			return;
		const ESessionState state	= Session().State();
		const bool live			= state == eStateLiveBoot || state == eStateLive;
		if (live == g.live)
			return;
		g.live					= live;
		SViewState& view		= g.shell.View();
		if (live)
		{
			g.live_camera		= view.camera;
			view.camera			= eCameraFirstPerson;
			Msg					("%s live camera first person", c_log_prefix);
		}
		else
		{
			view.camera			= (ECameraMode)g.live_camera;
			Msg					("%s live camera back to %d", c_log_prefix, g.live_camera);
		}
		FlushLog				();
	}

	// The pose the shell is handed (spec 11.7, K14): where the real actor stands while it is at the
	// playhead, and in a live run, where the real actor is the thing to follow; otherwise (a run
	// simulates elsewhere, a seek is under way, a boot loads the level) the sample of the user's
	// playhead, so that the ghost and the follow camera stay at it. out_tick: the sample's tick, -1 for
	// the real actor.
	void actor_pose(float position[3], float& yaw, float& pitch);
	// A re-simulation makes its samples anew from the first one that differs, so the user's tick may
	// lie beyond the samples made so far: the pose of that tick's sample is then the one it had when it
	// was last there (kept by the glue), until the run has passed it again.
	struct SPoseKept { bool valid; u32 tick; float position[3]; float yaw, pitch; };
	SPoseKept				s_pose_kept	= { false, 0, { 0, 0, 0 }, 0, 0 };

	void shell_pose(bool loading, float position[3], float& yaw, float& pitch, int& out_tick)
	{
		IEditorModel& m			= SessionModel();
		const ESessionState state	= Session().State();
		const bool live			= state == eStateLiveBoot || state == eStateLive;
		const size_t count		= m.SampleCount();
		const u32 playhead		= m.Playhead();
		if (playhead < count)
		{
			const SSample& s	= m.Sample(playhead);
			s_pose_kept.valid	= true;
			s_pose_kept.tick	= playhead;
			for (int k = 0; k < 3; ++k)
				s_pose_kept.position[k]	= s.pos[k];
			s_pose_kept.yaw		= s.yaw;
			s_pose_kept.pitch	= s.pitch;
		}
		out_tick				= -1;
		if ((!loading && g_actor && (live || m.ActorAtPlayhead())) || !count)
		{
			actor_pose			(position, yaw, pitch);
			return;
		}
		if (s_pose_kept.valid && s_pose_kept.tick == playhead)
		{
			for (int k = 0; k < 3; ++k)
				position[k]		= s_pose_kept.position[k];
			yaw					= s_pose_kept.yaw;
			pitch				= s_pose_kept.pitch;
			out_tick			= (int)playhead;
			return;
		}
		const size_t tick		= playhead < count ? playhead : count - 1;
		const SSample& s		= m.Sample(tick);
		for (int k = 0; k < 3; ++k)
			position[k]			= s.pos[k];
		yaw						= s.yaw;
		pitch					= s.pitch;
		out_tick				= (int)tick;
	}

	// "[tas_editor] toast <text>" once for every toast the shell starts to show (the tests read them;
	// a toast is shown for seconds, longer than a test can wait for it across a reload).
	void log_new_toasts()
	{
		SFrameGlue& g			= glue();
		const SPanelState& ps	= PanelState();
		std::vector<std::string> now;
		for (size_t i = 0; i < ps.toast_texts.size() && i < ps.toast_started.size(); ++i)
		{
			char key[32];
			sprintf_s			(key, sizeof(key), "%.6f|", ps.toast_started[i]);
			now.push_back		(key + ps.toast_texts[i]);
			bool seen			= false;
			for (size_t k = 0; k < g.toasts_seen.size() && !seen; ++k)
				seen			= g.toasts_seen[k] == now.back();
			if (!seen)
			{
				Msg				("%s toast %s", c_log_prefix, ps.toast_texts[i].c_str());
				FlushLog		();
			}
		}
		g.toasts_seen.swap		(now);
	}

	// The actor where the game has it: its position and its camera's yaw and pitch.
	void actor_pose(float position[3], float& yaw, float& pitch)
	{
		position[0] = position[1] = position[2] = 0.f;
		yaw = pitch				= 0.f;
		if (!g_actor)
			return;
		const Fvector& p		= g_actor->Position();
		position[0]				= p.x;
		position[1]				= p.y;
		position[2]				= p.z;
		yaw						= g_actor->get_camera_yaw();
		pitch					= g_actor->get_camera_pitch();
	}

	// A name of the test commands with '_' standing for a space ("Strafe_jump").
	std::string spaced(const char* text)
	{
		std::string out			= text ? text : "";
		for (size_t i = 0; i < out.size(); ++i)
			if (out[i] == '_')
				out[i]			= ' ';
		return out;
	}

	bool panel_rect(const char* name, ui::SRect& out)
	{
		const SPanelRects& r	= glue().shell.Rects();
		const struct { const char* name; const ui::SRect* rect; } panels[] = {
			{ "top_bar", &r.top_bar }, { "outline", &r.outline }, { "inspector", &r.inspector }, { "palette", &r.palette },
			{ "timeline", &r.timeline }, { "world", &r.world }, { "toasts", &r.toasts }, { "stats", &r.stats } };
		for (u32 i = 0; i < sizeof(panels) / sizeof(panels[0]); ++i)
			if (!_stricmp(name, panels[i].name))
			{
				out				= *panels[i].rect;
				return ui::Width(out) > 0 && ui::Height(out) > 0;
			}
		if (!_stricmp(name, "screen"))
		{
			out					= ui::MakeRect(0, 0, float(Device.dwWidth), float(Device.dwHeight));
			return true;
		}
		return false;
	}

	bool point_rect(float x, float y, ui::SRect& out)
	{
		out						= ui::MakeRect(floorf(x), floorf(y), 1, 1);     // x, y, width, height
		return true;
	}

	// Through the camera of the last frame; FALSE behind it.
	bool project(const float p[3], float& x, float& y, float& depth)
	{
		SWorldFrame frame;
		glue().shell.WorldFrame	(frame);
		if (!(frame.screen_w > 0) || !(frame.screen_h > 0))
			return false;
		SVec v;
		v.x = p[0]; v.y = p[1]; v.z = p[2];
		return Project			(Mul(frame.view, frame.proj), v, frame.screen_w, frame.screen_h, x, y, depth);
	}

	// The key pad's key i is held in the state in force at the selected row (W, A, S, D: 0 to 3).
	bool key_held(int index)
	{
		static const int opcodes[4] = { tasg::opHoldForward, tasg::opHoldMoveLeft, tasg::opHoldBack, tasg::opHoldMoveRight };
		if (index < 0 || index > 3)
			return false;
		CEditorShell& shell		= glue().shell;
		const std::vector<int>& selected	= shell.View().selected_nodes;
		if (selected.empty())
			return false;
		const std::vector<SNodeView>& rows	= shell.Rows();
		const SNodeView* row	= NULL;
		for (size_t i = 0; i < rows.size(); ++i)
			if (rows[i].node == selected[0])
				row				= &rows[i];
		if (!row)
			return false;
		std::vector<SNode> nodes;
		std::vector<SNodeState> states;
		const SDocument& doc	= SessionModel().Document();
		BuildNodes				(doc, nodes);
		DeriveStates			(doc, nodes, states);
		const int at			= row->is_jump ? row->takeoff_node : row->node;
		const unsigned holds	= at >= 0 && at < (int)states.size() ? states[at].holds : 0;
		return !!(holds & (1u << (opcodes[index] - 1)));
	}

	// The yaw the dial shows: the number written in its middle (as the shell's test driver reads it).
	bool dial_yaw(const ui::SRect& dial, float& out)
	{
		const ui::SDrawLog& l	= glue().log;
		const float cx			= (dial.x0 + dial.x1) * 0.5f;
		for (size_t i = 0; i < l.texts.size(); ++i)
		{
			const ui::STextRun& t	= l.texts[i];
			if (t.ink.x0 >= dial.x0 && t.ink.x1 <= dial.x1 && t.ink.y0 >= dial.y0 && t.ink.y1 <= dial.y1 && _abs((t.ink.x0 + t.ink.x1) * 0.5f - cx) < ui::Width(dial) * 0.25f)
			{
				out				= (float)atof(t.text.c_str());
				return true;
			}
		}
		return false;
	}

	// The named parts (see FrameConsoleRect). out_why says why there is none.
	bool named_rect(const char* name, ui::SRect& out, std::string& out_why)
	{
		SFrameGlue& g			= glue();
		const SPanelState& ps	= PanelState();
		std::string spec		= name ? name : "";
		const size_t colon		= spec.find(':');
		const std::string kind	= spec.substr(0, colon);
		const std::string arg	= colon == std::string::npos ? std::string() : spec.substr(colon + 1);
		if (kind == "panel")
		{
			if (panel_rect(arg.c_str(), out))
				return true;
			out_why				= "no panel " + arg;
			return false;
		}
		if (kind == "tile")
		{
			const std::string label	= spaced(arg.c_str());
			for (size_t i = 0; i < ps.pal_tile_ids.size() && i < ps.pal_tile_rects.size(); ++i)
			{
				const int id	= ps.pal_tile_ids[i];
				if (id >= 0 && id < ElementCount() && !_stricmp(Element(id).label, label.c_str()))
				{
					out			= ps.pal_tile_rects[i];
					return true;
				}
			}
			out_why				= "no tile " + label + " in the palette";
			return false;
		}
		if (kind == "key" || kind == "key_unheld")
		{
			const int index		= atoi(arg.c_str());
			if (index < 0 || index >= 10 || ui::Width(ps.ins_keys[index]) <= 0)
			{
				out_why			= "no key pad key " + arg;
				return false;
			}
			if (kind == "key_unheld" && key_held(index))
			{
				out_why			= "held";
				return false;
			}
			out					= ps.ins_keys[index];
			return true;
		}
		if (kind == "look")
		{
			// look:<0..2>: the inspector's pitch, yaw speed and pitch speed fields.
			const int index		= atoi(arg.c_str());
			if (index < 0 || index >= 3 || ui::Width(ps.ins_look[index]) <= 0)
			{
				out_why			= "no look field " + arg;
				return false;
			}
			out					= ps.ins_look[index];
			return true;
		}
		if (kind == "strafebot")
		{
			// strafebot:<off|auto|left|right>: a segment of the inspector's strafebot switch (four equal parts).
			const char* const modes[4]	= { "off", "auto", "left", "right" };
			int index			= -1;
			for (int k = 0; k < 4; ++k)
				if (!_stricmp(arg.c_str(), modes[k]))
					index		= k;
			const ui::SRect sw	= ps.ins_strafebot;
			if (index < 0 || ui::Width(sw) <= 0)
			{
				out_why			= index < 0 ? "no strafebot segment " + arg : "no strafebot switch";
				return false;
			}
			const float part	= ui::Width(sw) / 4.f;
			out					= ui::MakeRect(sw.x0 + part * (float)index, sw.y0, part, ui::Height(sw));
			return true;
		}
		if (kind == "dial")
		{
			const ui::SRect dial	= ps.ins_dial;
			if (ui::Width(dial) <= 0)
			{
				out_why			= "no dial";
				return false;
			}
			if (arg.empty())
			{
				out				= dial;
				return true;
			}
			// A point on the dial at the angle of the yaw it showed at "dial:0" plus the given degrees.
			const float degrees	= (float)atof(arg.c_str());
			if (degrees == 0.f)
			{
				float yaw;
				if (!dial_yaw(dial, yaw))
				{
					out_why		= "no yaw value in the dial";
					return false;
				}
				g.dial_base		= yaw;
				g.dial_cx		= (dial.x0 + dial.x1) * 0.5f;
				g.dial_cy		= (dial.y0 + dial.y1) * 0.5f;
				g.dial_radius	= ui::Width(dial) * 0.45f;
			}
			// The angle is taken about the centre the dial had at "dial:0", as the dial takes it about
			// its centre at the press: the dial may move with the panel's content during a drag.
			const float a		= (g.dial_base + degrees) * (PI / 180.f);
			const float px		= g.dial_cx + sinf(a) * g.dial_radius, py = g.dial_cy - cosf(a) * g.dial_radius;
			Msg					("%s dial %.1f,%.1f,%.1f,%.1f yaw=%.2f point=%.1f,%.1f", c_log_prefix, dial.x0, dial.y0, dial.x1, dial.y1, g.dial_base, px, py);
			return point_rect	(px, py, out);
		}
		if (kind == "text")
		{
			// text:<panel>:<words>: a text drawn inside that panel in the last frame (the 2D list, then the overlay).
			const size_t second	= arg.find(':');
			ui::SRect area;
			if (second == std::string::npos || !panel_rect(arg.substr(0, second).c_str(), area))
			{
				out_why			= "usage text:<panel>:<words>";
				return false;
			}
			const std::string words	= spaced(arg.substr(second + 1).c_str());
			for (int layer = 0; layer < 2; ++layer)
			{
				const ui::SDrawLog& l	= layer ? g.overlay_log : g.log;
				for (size_t i = 0; i < l.texts.size(); ++i)
				{
					const ui::STextRun& t	= l.texts[i];
					const float cx	= (t.ink.x0 + t.ink.x1) * 0.5f, cy = (t.ink.y0 + t.ink.y1) * 0.5f;
					if (t.text == words && ui::Width(t.ink) > 0 && ui::Contains(area, cx, cy))
					{
						out		= t.ink;
						return true;
					}
				}
			}
			out_why				= g.logging ? "no text '" + words + "' there" : "the draw lists were not logged";
			return false;
		}
		if (kind == "trail")
		{
			// trail:<metres>: the predicted path where it is that far from the playhead's sample, across the ground.
			IEditorModel& m		= SessionModel();
			const size_t count	= m.SampleCount();
			if (!count)
			{
				out_why			= "no path";
				return false;
			}
			const float metres	= (float)atof(arg.c_str());
			const size_t from	= m.Playhead() < count ? m.Playhead() : count - 1;
			const SSample& s0	= m.Sample(from);
			for (size_t t = from; t < count; ++t)
			{
				const SSample& s	= m.Sample(t);
				const float dx	= s.pos[0] - s0.pos[0], dz = s.pos[2] - s0.pos[2];
				if (dx * dx + dz * dz < metres * metres)
					continue;
				float x, y, depth;
				if (!project(s.pos, x, y, depth) || !ui::Contains(g.shell.Rects().world, x, y))
				{
					out_why		= "the trail there is not in the world view";
					return false;
				}
				// For the depth test of the world layer (TasEdRender.cpp): the colour the trail's core
				// has there at full strength, and whether level geometry stands between the camera and
				// that point (a ray of the static level from the frame's eye).
				SWorldFrame frame;
				g.shell.WorldFrame	(frame);
				const float to[3]	= { s.pos[0] - frame.eye.x, s.pos[1] - frame.eye.y, s.pos[2] - frame.eye.z };
				const float length	= _sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
				const float eye[3]	= { frame.eye.x, frame.eye.y, frame.eye.z };
				float hit = 0.f, normal[3];
				const bool occluded	= length > 0.5f && ViewWorldQuery().RayLevel(eye, to, length, hit, normal) && hit < length - 0.3f;
				const ui::Color core	= ui::SpeedColor(_sqrt(s.vel[0] * s.vel[0] + s.vel[2] * s.vel[2]));
				Msg				("%s trail %s tick=%u core=%06X occluded=%d distance=%.2f", c_log_prefix, arg.c_str(), (u32)t, core & 0xFFFFFF, occluded ? 1 : 0, length);
				return point_rect	(x, y, out);
			}
			out_why				= "the path is shorter";
			return false;
		}
		if (kind == "tick" || kind == "air" || kind == "timeline" || kind == "timeline_air" || kind == "timeline_node")
		{
			// tick:<t> and air:<k>: the predicted path at sample t, or in the middle of the air time of the
			// k-th reached jump row (from 0), in the world; timeline:<t> and timeline_air:<k>: the same tick
			// on the timeline, in the middle of its height.
			IEditorModel& m		= SessionModel();
			const size_t count	= m.SampleCount();
			if (!count)
			{
				out_why			= "no path";
				return false;
			}
			int t				= atoi(arg.c_str());
			if (kind == "air" || kind == "timeline_air")
			{
				std::vector<SNodeView> rows;
				BuildNodeViews	(m, rows);
				int seen		= 0;
				t				= -1;
				for (size_t i = 0; i < rows.size() && t < 0; ++i)
					if (rows[i].is_jump && rows[i].reached && rows[i].tick >= 0 && rows[i].tick_landing > rows[i].tick && seen++ == atoi(arg.c_str()))
						t		= (rows[i].tick + rows[i].tick_landing) / 2;
				if (t < 0)
				{
					out_why		= "no such reached jump";
					return false;
				}
				Msg				("%s place tick %s=%d", c_log_prefix, name, t);
			}
			if (kind == "timeline_node")
			{
				std::vector<SNodeView> rows;
				BuildNodeViews	(m, rows);
				const int node	= t;
				t				= -1;
				for (size_t i = 0; i < rows.size(); ++i)
					if (rows[i].node == node)
						t		= rows[i].tick;
				Msg				("%s place tick %s=%d", c_log_prefix, name, t);
			}
			// timeline:<t> names a tick of the timeline, which has a place also beyond the samples (a
			// re-simulation by checkpoint drops the old text's samples from its changed tick before it runs,
			// so the path is shorter than the tick a test drops beyond the front at); the other names need
			// the sample.
			if (t < 0 || ((size_t)t >= count && kind != "timeline"))
			{
				out_why			= "no such tick";
				return false;
			}
			float x, y, depth;
			if (kind == "tick" || kind == "air")
			{
				if (!project(m.Sample((size_t)t).pos, x, y, depth) || !ui::Contains(g.shell.Rects().world, x, y))
				{
					out_why		= "the trail there is not in the world view";
					return false;
				}
				// tick:<t>:<px>: that many pixels beside the trail there (across it, downwards on the screen).
				const size_t beside	= arg.find(':');
				if (kind == "tick" && beside != std::string::npos)
				{
					float x0, y0, x1, y1, d0, d1;
					const size_t t0	= t > 0 ? (size_t)t - 1 : 0, t1 = (size_t)t + 1 < count ? (size_t)t + 1 : (size_t)t;
					const float px	= (float)atof(arg.c_str() + beside + 1);
					float nx = 0.f, ny = 0.f, len = 0.f;
					if (project(m.Sample(t0).pos, x0, y0, d0) && project(m.Sample(t1).pos, x1, y1, d1))
					{
						nx		= -(y1 - y0); ny = x1 - x0;
						len		= _sqrt(nx * nx + ny * ny);
					}
					if (!(len > 0.f))
					{
						out_why	= "the trail has no direction on the screen there";
						return false;
					}
					if (ny < 0.f) { nx = -nx; ny = -ny; }
					x += nx / len * px; y += ny / len * px;
					if (!ui::Contains(g.shell.Rects().world, x, y))
					{
						out_why	= "the point beside the trail is not in the world view";
						return false;
					}
				}
				return point_rect	(x, y, out);
			}
			const ui::SRect& tl	= g.shell.Rects().timeline;
			const STimelineMap map	= TimelineMapOf(tl, g.shell.Context().Scale(), g.shell.View());
			x					= TickToX(map, (float)t);
			y					= (tl.y0 + tl.y1) * 0.5f;
			if (ui::Width(tl) <= 0 || x < tl.x0 || x > tl.x1)
			{
				out_why			= "that tick is not on the timeline";
				return false;
			}
			return point_rect	(x, y, out);
		}
		if (kind == "ahead")
		{
			// ahead:<metres>: the ground that far ahead of the actor, in the direction it looks (its feet's height).
			float position[3], yaw, pitch;
			actor_pose			(position, yaw, pitch);
			if (!g_actor)
			{
				out_why			= "no actor";
				return false;
			}
			const float metres	= (float)atof(arg.c_str());
			const float p[3]	= { position[0] + sinf(yaw) * metres, position[1], position[2] + cosf(yaw) * metres };
			float x, y, depth;
			if (!project(p, x, y, depth) || !ui::Contains(g.shell.Rects().world, x, y))
			{
				out_why			= "that ground is not in the world view";
				return false;
			}
			return point_rect	(x, y, out);
		}
		if (kind == "below")
		{
			// below:<metres>: the test mark that far below the actor's feet (under the floor it stands
			// on), drawn from the next frame on (see SFrameGlue::mark), with whether level geometry
			// stands between the camera and it.
			float position[3], yaw, pitch;
			actor_pose			(position, yaw, pitch);
			if (!g_actor)
			{
				out_why			= "no actor";
				return false;
			}
			const float p[3]	= { position[0], position[1] - (float)atof(arg.c_str()), position[2] };
			float x, y, depth;
			if (!project(p, x, y, depth) || !ui::Contains(g.shell.Rects().world, x, y))
			{
				out_why			= "that point is not in the world view";
				return false;
			}
			SWorldFrame frame;
			g.shell.WorldFrame	(frame);
			const float to[3]	= { p[0] - frame.eye.x, p[1] - frame.eye.y, p[2] - frame.eye.z };
			const float length	= _sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
			const float eye[3]	= { frame.eye.x, frame.eye.y, frame.eye.z };
			float hit = 0.f, normal[3];
			const bool occluded	= length > 0.5f && ViewWorldQuery().RayLevel(eye, to, length, hit, normal) && hit < length - 0.3f;
			for (int k = 0; k < 3; ++k)
				g.mark[k]		= p[k];
			g.mark_on			= true;
			Msg					("%s mark below:%s core=%06X occluded=%d distance=%.2f", c_log_prefix, arg.c_str(), c_mark_color & 0xFFFFFF, occluded ? 1 : 0, length);
			return point_rect	(x, y, out);
		}
		if (kind == "pip")
		{
			// pip:<ticks>: on the timeline, the pip of the selected row ("pip:0", which notes its place and
			// the pixels of one tick there), or that many ticks beside the noted place: a pip's drag counts
			// its ticks from the press, and the pip moves with the edits of the drag.
			const float ticks	= (float)atof(arg.c_str());
			if (ticks == 0.f)
			{
				const std::vector<int>& selected	= g.shell.View().selected_nodes;
				const std::vector<SNodeView>& rows	= g.shell.Rows();
				const SNodeView* row	= NULL;
				for (size_t i = 0; !selected.empty() && i < rows.size(); ++i)
					if (rows[i].node == selected[0])
						row		= &rows[i];
				if (!row || !row->reached || row->tick < 0)
				{
					out_why		= "the selected row has no pip";
					return false;
				}
				const ui::SRect& timeline	= g.shell.Rects().timeline;
				const STimelineMap map	= TimelineMapOf(timeline, g.shell.Context().Scale(), g.shell.View());
				g.pip_x			= TickToX(map, (float)row->tick);
				g.pip_tick_px	= TickToX(map, (float)row->tick + 1.f) - g.pip_x;
				g.pip_y			= timeline.y0 + g.shell.Context().Px(ui::kTimelinePipY);
				if (!ui::Contains(timeline, g.pip_x, g.pip_y))
				{
					out_why		= "the pip is not in the timeline's view";
					return false;
				}
			}
			const float px		= g.pip_x + ticks * g.pip_tick_px;
			Msg					("%s pip %s tick_px=%.3f point=%.1f,%.1f", c_log_prefix, arg.c_str(), g.pip_tick_px, px, g.pip_y);
			return point_rect	(px, g.pip_y, out);
		}
		if (kind == "handle")
		{
			// handle:<move|lift|turn|face0..3>: a handle of the selected gate in the world (WorldState's
			// handles, as the world layer placed them last frame), noted; handle:<part>:<dx>,<dy>: that many
			// pixels from the noted place (the handle moves with the edits of its drag).
			const size_t second	= arg.find(':');
			const std::string part	= arg.substr(0, second);
			if (second == std::string::npos)
			{
				const SWorldHandles& h	= WorldState().handles;
				const float* p	= part == "move" ? h.move : part == "lift" ? h.lift : part == "turn" ? h.turn : NULL;
				if (part.size() == 5 && !part.compare(0, 4, "face") && part[4] >= '0' && part[4] <= '3')
					p			= h.face[part[4] - '0'];
				if (!p)
				{
					out_why		= "usage handle:<move|lift|turn|face0..3>[:<dx>,<dy>]";
					return false;
				}
				if (!h.gate)
				{
					out_why		= "no gate handles (no gate selected)";
					return false;
				}
				g.handle_x		= p[0];
				g.handle_y		= p[1];
				return point_rect	(p[0], p[1], out);
			}
			float dx = 0.f, dy = 0.f;
			sscanf				(arg.c_str() + second + 1, "%f,%f", &dx, &dy);
			Msg					("%s handle %s point=%.1f,%.1f", c_log_prefix, arg.c_str(), g.handle_x + dx, g.handle_y + dy);
			return point_rect	(g.handle_x + dx, g.handle_y + dy, out);
		}
		out_why					= "unknown name (panel:, tile:, key:, key_unheld:, dial, dial:, look:, text:, trail:, tick:, air:, timeline:, timeline_air:, timeline_node:, ahead:, below:, pip:, handle:)";
		return false;
	}

	// The synthetic clicks of the test commands: "click_wait <name>" is clicked as soon as the last frame
	// has that name (a panel shown only while the save's verification runs), and the events of a click
	// are posted one per frame. Served in the shell's frames, and in a boot's frames while "Save and
	// exit" waits for the verification (the waiting panel takes the pointer there).
	void serve_test_clicks()
	{
		SFrameGlue& g			= glue();
		if (!g.click_wait.empty())
		{
			ui::SRect r;
			std::string why;
			if (named_rect(g.click_wait.c_str(), r, why))
			{
				const int x			= int(floorf((r.x0 + r.x1) * 0.5f)), y = int(floorf((r.y0 + r.y1) * 0.5f));
				string64 event;
				sprintf_s			(event, sizeof(event), "move %d %d", x, y);
				g.clicks.push_back	(event);
				g.clicks.push_back	("down 0");
				g.clicks.push_back	("up 0");
				const ESessionState state	= Session().State();
				Msg					("%s click_wait %s %d,%d%s", c_log_prefix, g.click_wait.c_str(), x, y,
									 state == eStateLiveBoot ? " (live boot)" : (state == eStateBooting ? " (boot)" : ""));
				FlushLog			();
				g.click_wait.clear	();
			}
		}
		if (!g.clicks.empty())
		{
			InputPostSynthetic		(g.clicks.front().c_str());
			g.clicks.erase			(g.clicks.begin());
		}
	}

	// "Save and exit" waiting for the save's verification (the tests read these lines).
	void log_leave_wait(int close_request)
	{
		SFrameGlue& g			= glue();
		const int leave_wait	= g.shell.LeaveWaiting();
		if (leave_wait != g.leave_wait)
		{
			if (leave_wait >= 0)	Msg("%s leave waits for the verification", c_log_prefix);
			else					Msg("%s leave wait ended%s", c_log_prefix, close_request >= 0 ? ": leaving" : "");
			FlushLog				();
			g.leave_wait			= leave_wait;
			g.leave_shown			= false;
		}
		if (leave_wait >= 0 && !g.leave_shown && g.logging)
			for (size_t i = 0; i < g.overlay_log.texts.size(); ++i)
				if (g.overlay_log.texts[i].text == "Verifying the saved script...")
				{
					g.leave_shown	= true;
					Msg				("%s leave wait shown", c_log_prefix);
					FlushLog		();
					break;
				}
	}
}

namespace tased {

// From CSession::PlanFrame of an open session after the requests of the frame were applied.
// loading: a boot loads the level (the input is dropped, nothing is drawn).
void FrameRun(bool loading)
{
	SFrameGlue& g				= glue();
	live_camera					();
	if (loading || !g_pGameLevel)
	{
		// While "Save and exit" waits for the save's verification, whose wait is mostly two boots (the
		// live run's and the reset after it), the waiting panel takes the pointer and Esc in a boot's
		// frames too: "Leave now" (and Esc) leaves at once (the controller's ruling on question 2).
		const bool leave_waits	= g.attached && g_pGameLevel && g.shell.LeaveWaiting() >= 0;
		if (leave_waits)
			serve_test_clicks	();
		SShellInput dropped;
		InputBuildFrame			(dropped, false);
		// Spec 7.8, F1: while a boot of the session (a reset, a live run's boot) loads the level, the
		// panels stay up with a toast "Resetting": the shell runs with an empty input (no key, the pointer
		// nowhere, so nothing is hovered) and without the world layer, and only its 2D lists are drawn.
		// A drag in progress ends there, cancelled whole (a reload ends it). The closing boot and a frame
		// without a level, and a view the console owns, draw nothing.
		const ESessionState state	= Session().State();
		if (g.attached && g_pGameLevel && state != eStateClosing && !ViewConsoleCamera())
		{
			if (!g.resetting)
			{
				g.resetting		= true;
				SessionModelImpl().PushToast("Resetting", 0);
			}
			SShellInput empty;
			ZeroMemory			(&empty, sizeof(empty));
			empty.ui.time		= dropped.ui.time;
			empty.ui.screen_w	= dropped.ui.screen_w;
			empty.ui.screen_h	= dropped.ui.screen_h;
			empty.ui.scale		= ui::DrawScale(float(Device.dwHeight), g_tas_editor_ui_scale);
			InputTakeCancel		();
			empty.cancel_drag	= 2;
			if (leave_waits)
			{
				// The pointer, the buttons and Esc, nothing else; no drag can be in progress (the menu was
				// open), and the load's let-go of a held button must not cancel the press on "Leave now".
				empty.ui.mouse_x	= dropped.ui.mouse_x;
				empty.ui.mouse_y	= dropped.ui.mouse_y;
				empty.ui.mouse_valid	= dropped.ui.mouse_valid;
				for (int b = 0; b < 3; ++b)
				{
					empty.ui.down[b]		= dropped.ui.down[b];
					empty.ui.pressed[b]		= dropped.ui.pressed[b];
					empty.ui.released[b]	= dropped.ui.released[b];
				}
				for (int k = 0; k < dropped.ui.key_count && k < 8; ++k)
					if (dropped.ui.keys[k] == ui::eKeyEscape)
						empty.ui.keys[empty.ui.key_count++]	= ui::eKeyEscape;
				for (int k = 0; k < dropped.keys_pressed_count && k < 8; ++k)
					if (dropped.keys_pressed[k] && !strcmp(dropped.keys_pressed[k], "kESCAPE"))
						empty.keys_pressed[empty.keys_pressed_count++]	= dropped.keys_pressed[k];
				empty.cancel_drag	= 0;
			}
			g.logging			= TasTestDriverActive();
			g.shell.Context().Draw().SetLog		(g.logging ? &g.log : NULL);
			g.shell.Context().Overlay().SetLog	(g.logging ? &g.overlay_log : NULL);
			float position[3], yaw, pitch;
			shell_pose			(true, position, yaw, pitch, g.pose_tick);
			g.shell.SetWorldQuery	(NULL);
			SShellOutput out;
			g.shell.Frame		(empty, RenderAtlas(), position, yaw, pitch, out);
			g.shell.SetWorldQuery	(&ViewWorldQuery());
			log_new_toasts		();
			log_leave_wait		(out.close_request);
			if (out.close_request >= 0)
				SessionModel().Close	(out.close_request);
			RenderSetFrame		(NULL, NULL, &g.shell.Draw2D(), &g.shell.DrawOverlay());
			g.drawn				= true;
			return;
		}
		clear_render			();
		return;
	}
	g.resetting					= false;
	LARGE_INTEGER start, end;
	QueryPerformanceCounter		(&start);
	attach						();
	if (g.panels_request >= 0)
	{
		g.shell.View().panels_hidden	= !!g.panels_request;
		g.panels_request		= -1;
	}
	serve_test_clicks			();
	SShellInput in;
	InputBuildFrame				(in, !ViewConsoleCamera());
	if (ViewConsoleCamera())
	{
		// The console owns the view and nothing of the shell is drawn: the shell gets the frame's time
		// and screen only, no key and no pointer.
		SShellInput empty;
		ZeroMemory				(&empty, sizeof(empty));
		empty.ui.time			= in.ui.time;
		empty.ui.screen_w		= in.ui.screen_w;
		empty.ui.screen_h		= in.ui.screen_h;
		in						= empty;
	}
	// A drag ended from outside (a reload, a focus loss, the console) reaches the shell with the first
	// frame it gets after it; the frames dropped while a boot loaded the level kept it pending.
	in.cancel_drag				= InputTakeCancel();
	in.ui.scale					= ui::DrawScale(float(Device.dwHeight), g_tas_editor_ui_scale);
	// The texts of the frame are kept for the test commands while the test driver runs.
	g.logging					= TasTestDriverActive();
	g.shell.Context().Draw().SetLog		(g.logging ? &g.log : NULL);
	g.shell.Context().Overlay().SetLog	(g.logging ? &g.overlay_log : NULL);
	// The opening glide (X1) is not spent during the session's first run: it starts when that run has ended.
	if (Session().State() == eStateFirstRun)
		g.first_run				= true;
	else if (g.first_run)
	{
		g.first_run				= false;
		g.shell.StartIntro		();
	}
	float position[3], yaw, pitch;
	shell_pose					(false, position, yaw, pitch, g.pose_tick);
	SShellOutput out;
	g.shell.Frame				(in, RenderAtlas(), position, yaw, pitch, out);
	g.body_hidden				= out.hide_body;
	// First person draws the world's own camera, not the pose handed to the shell: in Edit with the
	// world elsewhere than the playhead (the lazy return of fix round 3 of plan 1 Task 12, a text re-run
	// by reload that keeps the playhead) the world goes to the playhead first, by a seek there (a
	// checkpoint or one reload), at the switch to first person and after an edit made in it; never while
	// a drag is open or an edit or a request waits. A seek that did not bring the world there (the save
	// gone, a return tick left set) is asked once per playhead tick and document revision, not in every
	// frame (G2-M13, Task 20 of plan 2).
	static u32 s_fp_asked_tick		= u32(-1);
	static unsigned s_fp_asked_revision	= 0;
	if (g.shell.View().camera == eCameraFirstPerson && Session().State() == eStateEdit && Session().Path().Size()
		&& !Session().WorldAtPlayhead() && !Session().OwnRequestsPending() && SessionModelImpl().EditsSettled())
	{
		const u32 tick			= SessionModel().Playhead();
		if (tick != s_fp_asked_tick || SessionModel().DocumentRevision() != s_fp_asked_revision)
		{
			s_fp_asked_tick		= tick;
			s_fp_asked_revision	= SessionModel().DocumentRevision();
			SessionModel().Seek	(tick);
			Msg					("%s first person: the world goes to the playhead tick %u", c_log_prefix, tick);
			FlushLog			();
		}
	}
	else if (Session().WorldAtPlayhead() || g.shell.View().camera != eCameraFirstPerson)
		s_fp_asked_tick			= u32(-1);
	log_new_toasts				();
	log_leave_wait				(out.close_request);
	if (out.close_request >= 0)
		SessionModel().Close	(out.close_request);
	if (ViewConsoleCamera())
		clear_render			();
	else
	{
		ViewApply				(out);
		// Spec F9: in first person the mod's overlays (speedometer, timer, position) are drawn only with
		// the panels hidden; with the top bar and the timeline up they are hidden as in the other views.
		if (out.use_actor_camera && !g.shell.View().panels_hidden)
			g_tas_editor_hide_overlays	= TRUE;
		SWorldFrame frame;
		g.shell.WorldFrame		(frame);
		const CWorldDrawList* world	= out.hide_overlays ? NULL : &g.shell.Draw3D();
		if (world && g.mark_on)
		{
			// The test mark: a square facing the camera, depth-tested and see-through as the trail is.
			g.marked			= *world;
			const SVec c		= { g.mark[0], g.mark[1], g.mark[2] };
			const SVec r		= Scale(frame.right, c_mark_half_m), u = Scale(frame.up, c_mark_half_m);
			for (int pass = 0; pass < 2; ++pass)
			{
				const ui::Color color	= pass ? ui::WithAlpha(c_mark_color, ui::kWorldSeeThrough) : c_mark_color;
				g.marked.QuadColors	(pass != 0, Sub(Sub(c, r), u), Sub(Add(c, r), u), Add(Add(c, r), u), Add(Sub(c, r), u), color, color, color, color);
			}
			world				= &g.marked;
		}
		// Spec 13: the elevator zones, around the editor camera (frame.eye) but in first person, where the
		// device's camera is the actor's; off returns world.
		world					= LiftZoneEditorWorld(world, out.use_actor_camera ? NULL : &frame.eye);
		RenderSetFrame			(world, &frame, &g.shell.Draw2D(), &g.shell.DrawOverlay());
		g.drawn					= true;
	}
	QueryPerformanceCounter		(&end);
	if (!g.cost_logged)
	{
		// The first frame of the session builds the shell's atlas (RenderAtlas): it is reported apart,
		// and the average and the maximum are those of the frames after it.
		const double ms			= double(end.QuadPart - start.QuadPart) * 1000.0 / double(g.frequency.QuadPart);
		if (!g.cost_frames)
			g.cost_first_ms		= ms;
		else
		{
			g.cost_sum_ms		+= ms;
			if (ms > g.cost_max_ms)
			{
				g.cost_max_ms	= ms;
				g.cost_max_frame	= g.cost_frames;
			}
		}
		if (++g.cost_frames >= c_cost_frames)
		{
			Msg					("%s frame glue cost frames=%u first_ms=%.3f avg_ms=%.3f max_ms=%.3f max_frame=%u (the frames after the first)", c_log_prefix, g.cost_frames, g.cost_first_ms, g.cost_sum_ms / (g.cost_frames - 1), g.cost_max_ms, g.cost_max_frame);
			FlushLog			();
			g.cost_logged		= true;
		}
	}
}

// The session ends (CSession::Shutdown): nothing is drawn any more and the shell lets the model go
// (every open edit group is closed first).
void FrameSessionEnd()
{
	SFrameGlue& g				= glue();
	clear_render				();
	if (g.attached)
		g.shell.Attach			(NULL, NULL, NULL);
	g.attached					= false;
	g.panels_request			= -1;
	g.clicks.clear				();
	g.log.texts.clear			();
	g.log.fills.clear			();
	g.overlay_log.texts.clear	();
	g.overlay_log.fills.clear	();
	g.live						= false;
	g.mark_on					= false;
	g.marked.Clear				();
	g.toasts_seen.clear			();
	g.click_wait.clear			();
	g.leave_wait				= -1;
	g.leave_shown				= false;
	g.resetting					= false;
	s_pose_kept.valid			= false;
}

// A line of tas_editor_dump (TasEdConsole.cpp): what the front end is shown, next to the session's own
// lines. "[tas_editor] model playhead=<the model's playhead> world=<the tick the world stands at>
// playing=<0|1> speed=<the model's play speed> actor_at_playhead=<0|1> pose=<sample tick the shell's
// actor pose came from, -1 the real actor> pose_bits=<x> <y> <z> yaw_bits=<yaw>" (the float bits, as
// tas_editor_sample prints them) "body_hidden=<0|1>" (the shell's hide_body of the last frame).
void FrameDump()
{
	SFrameGlue& g				= glue();
	IEditorModel& m				= SessionModel();
	float position[3], yaw, pitch;
	int tick;
	shell_pose					(false, position, yaw, pitch, tick);
	u32 bits[4];
	CopyMemory					(bits, position, sizeof(float) * 3);
	CopyMemory					(&bits[3], &yaw, sizeof(float));
	Msg							("%s model playhead=%u world=%u playing=%d speed=%.3f actor_at_playhead=%d pose=%d pose_bits=%08X %08X %08X yaw_bits=%08X body_hidden=%d", c_log_prefix,
								 m.Playhead(), Session().Playhead(), m.Playing() ? 1 : 0, m.PlaySpeed(), m.ActorAtPlayhead() ? 1 : 0, tick,
								 bits[0], bits[1], bits[2], bits[3], g.attached && g.body_hidden ? 1 : 0);
	Msg							("%s model can_undo=%d busy=%d drawn=%d", c_log_prefix, m.CanUndo() ? 1 : 0, g.attached ? (int)g.shell.InProgress() : 0, g.drawn ? 1 : 0);
	// "[tas_editor] model chips prediction=<text> verification=<text, - when the chip is not shown>": the
	// texts of the top bar's status chips (a held drag's text shows one chip).
	SStatusView					status;
	m.Status					(status);
	std::string					prediction, verification;
	ui::Color					color;
	ui::EIcon					icon;
	PredictionChipText			(status, prediction, color, icon);
	VerifyChipText				(status, verification, color, icon);
	Msg							("%s model chips prediction=%s verification=%s", c_log_prefix, prediction.c_str(), status.held ? "-" : verification.c_str());
	// "[tas_editor] model strafebot_switch=<n>": the segment the inspector's strafebot switch showed as chosen in
	// the last frame (0 Off, 1 Auto, 2 Left, 3 Right, -1 when no switch was drawn).
	Msg							("%s model strafebot_switch=%d", c_log_prefix, PanelState().ins_strafebot_shown);
}

// Lines of "tas_editor_view_dump": the shell's camera (its ECameraMode and pose), the point the
// follow camera framed in the last frame (CEditorShell::FollowTarget), the playhead and its
// predicted sample's position.
void FrameDumpFollow()
{
	float target[3];
	glue().shell.FollowTarget	(target);
	const SCameraPose& p		= glue().shell.Camera().Pose();
	Msg							("%s view shell cam=%d pose=%.3f,%.3f,%.3f,%.2f,%.2f", c_log_prefix, (int)glue().shell.View().camera,
								 p.position.x, p.position.y, p.position.z, rad2deg(p.yaw), rad2deg(p.pitch));
	const IEditorModel& m		= SessionModel();
	const size_t count			= m.SampleCount();
	const unsigned playhead		= m.Playhead();
	if (count)
	{
		const SSample& s		= m.Sample(playhead < count ? playhead : count - 1);
		Msg						("%s view follow target=%.3f,%.3f,%.3f playhead=%u sample=%.3f,%.3f,%.3f", c_log_prefix,
								 target[0], target[1], target[2], playhead, s.pos[0], s.pos[1], s.pos[2]);
	}
	else
		Msg						("%s view follow target=%.3f,%.3f,%.3f playhead=%u sample=none", c_log_prefix, target[0], target[1], target[2], playhead);
	// The line of sight from the camera to the middle of a body standing on that point (half the
	// ghost's height above it): the distance at which the level's solid geometry cuts it (RaySolid,
	// as the world layer tests it; -1: nothing does), the same with the passable faces (bushes)
	// included, the distance to the solid geometry straight above that middle (-1: none within
	// 50 m), and the tick of the ghost the world layer drew at the playhead in the last frame (-1:
	// none).
	IWorldQuery& query			= ViewWorldQuery();
	const float eye[3]			= { p.position.x, p.position.y, p.position.z };
	const float body[3]			= { target[0], target[1] + ui::kWorldGhostH * 0.5f, target[2] };
	float to[3]					= { body[0] - eye[0], body[1] - eye[1], body[2] - eye[2] };
	const float length			= _sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
	float solid					= -1.f, all = -1.f, roof = -1.f, distance = 0.f, normal[3];
	if (length > EPS_L && query.RaySolid(eye, to, length, distance, normal))
		solid					= distance;
	if (length > EPS_L && query.RayLevel(eye, to, length, distance, normal))
		all						= distance;
	const float up[3]			= { 0.f, 1.f, 0.f };
	if (query.RaySolid(body, up, 50.f, distance, normal))
		roof					= distance;
	Msg							("%s view follow sight=%.3f length=%.3f sight_bushes=%.3f roof=%.3f ghost=%d", c_log_prefix, solid, length, all, roof,
								 WorldState().ghost_playhead_tick);
}

// A camera bookmark of the console command while the editor owns the view (TasEdView.cpp): the shell's
// camera, as the bookmark keys use it. FALSE with an empty reason when no shell is attached.
bool FrameBookmark(bool save, int slot, std::string& out_text, std::string& out_error)
{
	SFrameGlue& g				= glue();
	out_error.clear				();
	if (!g.attached)
		return false;
	return save ? g.shell.SaveBookmark(slot, out_text, out_error) : g.shell.LoadBookmark(slot, out_text, out_error);
}

// "tas_editor_ui camera <free|follow|first|top> [x,y,z,yaw_deg,pitch_deg]": the shell's camera mode,
// as the camera keys set it, and for free a pose (yaw 0 along +z, positive pitch down), so that a
// test sees the editor's own drawing from a place it chooses (the console's camera draws none).
void FrameConsoleCamera(const char* mode, const char* pose)
{
	SFrameGlue& g				= glue();
	ECameraMode wanted;
	if (!_stricmp(mode, "free"))			wanted = eCameraFree;
	else if (!_stricmp(mode, "follow"))		wanted = eCameraFollow;
	else if (!_stricmp(mode, "first"))		wanted = eCameraFirstPerson;
	else if (!_stricmp(mode, "top"))		wanted = eCameraTop;
	else
	{
		Msg						("%s error: usage tas_editor_ui camera <free|follow|first|top> [x,y,z,yaw_deg,pitch_deg]", c_log_prefix);
		return;
	}
	g.shell.View().camera		= wanted;
	if (pose && wanted == eCameraFree)
	{
		SCameraPose p			= g.shell.Camera().Pose();
		float yaw = 0, pitch	= 0;
		// sscanf takes "nan" and "inf": a pose that is not finite never reaches the render camera (G2-M12).
		if (5 != sscanf(pose, "%f,%f,%f,%f,%f", &p.position.x, &p.position.y, &p.position.z, &yaw, &pitch)
			|| !_finite(p.position.x) || !_finite(p.position.y) || !_finite(p.position.z) || !_finite(yaw) || !_finite(pitch))
		{
			Msg					("%s error: usage tas_editor_ui camera free x,y,z,yaw_deg,pitch_deg", c_log_prefix);
			return;
		}
		p.yaw					= deg2rad(yaw);
		p.pitch					= deg2rad(pitch);
		g.shell.Camera().SetPose	(p);
	}
	Msg							("%s ui camera %s", c_log_prefix, mode);
}

// "tas_editor_ui panels <0|1>": the panels shown (1) or hidden (0, as the hide_panels key does), from the next frame on.
void FrameConsolePanels(const char* value)
{
	if (!glue().attached)
	{
		// As rect, at and click: without a session frame there is nothing to show or hide, and the next
		// session opens with its panels shown.
		Msg						("%s panels none (no session frame)", c_log_prefix);
		return;
	}
	glue().panels_request		= (value && atoi(value)) ? 0 : 1;
	Msg							("%s panels %s", c_log_prefix, (value && atoi(value)) ? "shown" : "hidden");
}

// "tas_editor_ui rect <name>" prints "[tas_editor] rect <name> x0,y0,x1,y1" (device pixels of the
// last frame) or "[tas_editor] rect <name> none (<why>)". Names: panel:<top_bar|outline|inspector|
// palette|timeline|world|toasts|stats|screen>, tile:<element label> (a palette tile of the tab shown),
// key:<0..9> (the inspector's key pad: W, A, S, D, Crouch, Walk, Autosprint, Jump hold, Lean left, Lean
// right), key_unheld:<0..3> (that key, only when it is not held at the selected row), look:<0..2> (the
// inspector's pitch, yaw speed and pitch speed fields), dial (the yaw
// dial), dial:<degrees> (the point at the yaw the dial showed at "dial:0" plus degrees, about the centre
// it had then, as a drag turns about the centre at its press; "dial:0" reads the yaw), text:<panel>:<words> (a text drawn in that panel), trail:<metres> (the predicted path
// that far from the playhead's sample; also logs "[tas_editor] trail <metres> tick=<t> core=<RRGGBB>
// occluded=<0|1> distance=<m>"), tick:<t> (the path at sample t; tick:<t>:<px> that many pixels beside it, across it and downwards), air:<k> (the path in the
// middle of the air time of the k-th reached jump row, from 0; the tick is logged as "place tick"),
// timeline:<t> and timeline_air:<k> (the same ticks on the timeline), timeline_node:<n> (the timeline at
// the tick of the row of node n, logged as "place tick"), ahead:<metres> (the ground that far ahead of
// the actor, in the direction it looks), below:<metres> (that far below the actor's feet; the test mark
// is drawn there from the next frame on until the session ends, logged as "[tas_editor] mark
// below:<metres> ..."), pip:<ticks> (the timeline's pip of the selected row at "pip:0", which notes it,
// or that many ticks beside the noted place; logs "[tas_editor] pip <ticks> tick_px=<pixels per tick>
// point=<x>,<y>"), handle:<move|lift|turn|face0..3> (that handle of the selected gate in the world,
// noted) and handle:<part>:<dx>,<dy> (that many pixels from the noted place; logs "[tas_editor] handle
// ..."). '_' stands for a space.
// "tas_editor_ui at <name>" moves the pointer to the middle of that rectangle (a synthetic move);
// "tas_editor_ui click <name>" moves it there, presses and lets go of the left button, one event per
// frame from the next frame on; "tas_editor_ui click_moved <name>" does the same but moves the pointer
// one pixel to the right between the press and the release, as a real mouse can during a click.
// None of them does anything when the name has no rectangle. "click_wait" (how 3) is handled apart:
// it only notes the name for FrameRun.
// how: 0 rect, 1 at, 2 click, 3 click_wait, 4 click_moved.
void FrameConsoleRect(const char* name, int how)
{
	if (how == 3)
	{
		// "tas_editor_ui click_wait <name>": a click of a part a later frame draws (see FrameRun). Without
		// a session it is refused (F2-M6): it would be kept and clicked in the next session.
		if (!SessionActive())
		{
			Msg					("%s click_wait %s none (no session)", c_log_prefix, name ? name : "");
			return;
		}
		glue().click_wait		= name ? name : "";
		Msg						("%s click_wait %s posted", c_log_prefix, name ? name : "");
		return;
	}
	static const char* const verbs[5] = { "rect", "at", "click", 0, "click_moved" };   // 3 never reaches here
	how							= how < 0 || how > 4 ? 0 : how;
	ui::SRect r;
	std::string why;
	if (!glue().attached || !named_rect(name, r, why))
	{
		Msg						("%s %s %s none (%s)", c_log_prefix, verbs[how], name ? name : "", glue().attached ? why.c_str() : "no session frame");
		return;
	}
	if (how == 0)
	{
		Msg						("%s rect %s %d,%d,%d,%d", c_log_prefix, name, iFloor(r.x0), iFloor(r.y0), iFloor(r.x1), iFloor(r.y1));
		return;
	}
	const int x					= int(floorf((r.x0 + r.x1) * 0.5f)), y = int(floorf((r.y0 + r.y1) * 0.5f));
	string64 event;
	sprintf_s					(event, sizeof(event), "move %d %d", x, y);
	if (how == 1)
		InputPostSynthetic		(event);
	else
	{
		glue().clicks.push_back	(event);
		glue().clicks.push_back	("down 0");
		if (how == 4)
		{
			string64 moved;
			sprintf_s			(moved, sizeof(moved), "move %d %d", x + 1, y);
			glue().clicks.push_back(moved);
		}
		glue().clicks.push_back	("up 0");
	}
	Msg							("%s %s %s %d,%d", c_log_prefix, verbs[how], name, x, y);
}

// "tas_editor_project <x> <y> <z>": "[tas_editor] project <sx>,<sy> depth=<d>" through the last frame's
// camera, or "[tas_editor] project behind".
void FrameConsoleProject(const char* args)
{
	float p[3];
	if (!args || 3 != sscanf(args, "%f %f %f", &p[0], &p[1], &p[2]))
	{
		Msg						("%s error: usage tas_editor_project <x> <y> <z>", c_log_prefix);
		return;
	}
	float x, y, depth;
	if (!glue().attached || !project(p, x, y, depth))
		Msg						("%s project behind", c_log_prefix);
	else
		Msg						("%s project %.1f,%.1f depth=%.4f", c_log_prefix, x, y, depth);
}

}
