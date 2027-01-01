// Standalone unit test of the play test's findings in the world view, the timeline and the
// statistics (plan 2 Task 17; not part of any vcxproj). Build:
//   build_test.bat tas_playtest_view_test      (writes intermediate\tas_tests_bin\tas_playtest_view_test.exe)
// P9: a volume the camera stands in draws no faces. P12: the timeline keeps the playhead in sight
// (not while the user drags or pans it) and the follow camera aims at the predicted sample, also at
// the path's last tick. P16: first person with the panels shown hides the game's minimap. P11 and
// P28: the summary's end is the model's finish, "to the horizon" with its reason when there is none.
// Every test drives the front end over the fake model of tas_fake_model.h. The last line of a
// passing run is "all ok".
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include <algorithm>
#include "../TASScriptGrammar.h"
#include "core/TasEdGeometry.inl"
#include "core/TasEdDocument.inl"
#include "core/TasEdPath.inl"
#include "core/TasEdNodeView.inl"
#include "core/TasEdViewState.inl"
#include "core/TasEdTimelineMath.inl"
#include "core/TasEdElements.inl"
#include "core/TasEdCamera.inl"
#include "core/TasEdKeys.inl"
#include "ui/TasUiDraw.inl"
#include "ui/TasUiContext.inl"
#include "ui/TasUiWidgets.inl"
#include "ui/TasEdLayout.inl"
#include "ui/TasEdTopBar.inl"
#include "ui/TasEdOutline.inl"
#include "ui/TasEdMenu.inl"
#include "core/TasEdProjectile.inl"
#include "ui/TasEdTimeline.inl"
#include "ui/TasEdInspector.inl"
#include "ui/TasEdPalette.inl"
#include "ui/TasEdWorldDraw.inl"
#include "ui/TasEdWorldLayer.inl"
#include "ui/TasEdGizmo.inl"
#include "core/TasEdStats.inl"
#include "ui/TasEdStatsPanel.inl"
#include "ui/TasEdShell.inl"
#include <map>
#include "tas_fake_model.h"
#include "tas_test_util.h"
#include "tas_shell_driver.h"

using namespace tased;
using namespace tased::ui;
using namespace tas_test;
using namespace tas_shell;
using world_detail::V;

static SAtlas g_atlas;

static std::string Format(const char* format, double value)
{
	char text[64];
	snprintf(text, sizeof(text), format, value);
	return text;
}

// A script that never finishes: the zone after the walk is never crossed, so the path stops at a
// stall horizon.
static std::string StallScript()
{
	return "[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\n"
		"start_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_bar_route_a\r\n\r\n"
		"[script_event]\r\nyaw(0); +forward\r\nwaitPH(150); -forward\r\nzone(500, 0, 500 | 1, 1, 1, 0, 0)\r\n";
}

// A script that finishes: a walk along +z and a short wait.
static std::string WalkScript()
{
	return "[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\n"
		"start_zone = zone(0, 0.9, 0 | 0.5, 1, 0.5, 0, 0)\r\nsave_name = tas_bar_route_a\r\n\r\n"
		"[script_event]\r\nyaw(0); +forward\r\nwaitPH(150); -forward\r\nwaitPH(10)\r\n";
}

// ---------------------------------------------------------------------------------------------
// P9: volumes
// ---------------------------------------------------------------------------------------------
static size_t FaceVertices(const SBox& box, const SVec& eye)
{
	SWorldFrame frame; memset(&frame, 0, sizeof(frame));
	frame.eye = eye; frame.screen_w = 1920; frame.screen_h = 1080; frame.world_rect = MakeRect(0, 0, 1920, 1080);
	frame.view = LookTo(eye, V(0, 0, 1), V(0, 1, 0));
	frame.proj = Perspective(60, 16.f / 9.f, 0.1f, 1000);
	const world_detail::SCam cam(frame, 1);
	CWorldDrawList out;
	world_detail::BoxFaces(out, cam, box, 0x40FFFFFF);
	return out.VertexCount();
}

static void volume_faces_not_drawn_from_inside()
{
	SBox box;
	box.center = V(350.9f, 8.6f, -162.9f);
	box.half_axis[0] = V(2.3f, 0, 0); box.half_axis[1] = V(0, 30.1f, 0); box.half_axis[2] = V(0, 0, 40.5f);
	CHECK(FaceVertices(box, V(350.9f, 8.6f, -162.9f)) == 0);              // the centre
	CHECK(FaceVertices(box, V(352.f, 8.6f, -130.f)) == 0);                // inside, near a face
	CHECK(FaceVertices(box, V(353.3f, 8.6f, -162.9f)) == 0);              // just outside: the near plane would cut the face
	CHECK(FaceVertices(box, V(350.9f, 8.6f, -450.f)) > 0);                // outside and far: as before
	// A rotated box (a gate across the path): inside along its own axes.
	SBox gate;
	gate.center = V(0, 1, 0);
	gate.half_axis[0] = V(0.7071f, 0, 0.7071f); gate.half_axis[1] = V(0, 1.5f, 0); gate.half_axis[2] = V(-0.0707f, 0, 0.0707f);
	CHECK(FaceVertices(gate, V(0.5f, 1, 0.5f)) == 0);
	CHECK(FaceVertices(gate, V(0.5f, 1, -8.f)) > 0);                      // outside: as before
}

// ---------------------------------------------------------------------------------------------
// P12: the timeline keeps the playhead in sight
// ---------------------------------------------------------------------------------------------
static void keep_in_sight_math()
{
	float first = 0;
	KeepInSight(first, 800, 400, 5000);
	CHECK(first == 0);                                                    // in the view: stays
	KeepInSight(first, 800, 4616, 5000);
	CHECK(close_to(first, 4616 + 80 - 800));                              // after it: a tenth from the right
	KeepInSight(first, 800, 100, 5000);
	CHECK(close_to(first, 20));                                           // before it: a tenth from the left
	first = 500;
	KeepInSight(first, 800, 30, 5000);
	CHECK(first == 0);                                                    // kept on the path
	first = 0;
	KeepInSight(first, 800, 4999, 5000);
	CHECK(first <= 5000 * 1.05f - 800 + 1e-3f && first + 800 >= 4999);   // the path's end plus 5 % at the most
}

struct STimelineRig {
	CContext c; SViewState view; std::vector<SNodeView> nodes; SRect r; double time;
	explicit STimelineRig(CFakeModel& m) : time(1)
	{
		ResetPanelState();
		DefaultViewState(view);
		view.timeline_first_tick = 0; view.timeline_ticks_visible = 200;
		SPanelRects rects;
		LayoutPanels(1920, 1080, 1, view, false, rects);
		r = rects.timeline;
		BuildNodeViews(m, nodes);
	}
	void Frame(CFakeModel& m, SInput in)
	{
		in.time = time; time += 0.1;
		c.BeginFrame(in, &g_atlas);
		SFrameContext f = { &c, &m, &view, &nodes };
		STimelineResult out;
		TimelinePanel(f, r, out);
		c.EndFrame();
	}
	bool InSight(unsigned tick) const { return (float)tick >= view.timeline_first_tick && (float)tick <= view.timeline_first_tick + view.timeline_ticks_visible; }
};

static void timeline_follows_the_playhead()
{
	CFakeModel m;
	const unsigned last = (unsigned)m.SampleCount() - 1;
	CHECK(last > 600);
	STimelineRig rig(m);
	const float y = rig.r.y0 + 70;
	rig.Frame(m, MakeInput(1900, 20, 0));
	CHECK(rig.view.timeline_first_tick == 0);
	// End: the playhead jumps to the last tick, the view scrolls to it.
	m.Seek(last);
	rig.Frame(m, MakeInput(1900, 20, 0));
	CHECK(rig.InSight(last));
	// Home: back to the start.
	m.Seek(0);
	rig.Frame(m, MakeInput(1900, 20, 0));
	CHECK(rig.InSight(0) && rig.view.timeline_first_tick == 0);
	// Play past the right edge: the view goes along.
	m.Play(1);
	for (int i = 0; i < 40; ++i) { m.AdvancePlay(10); rig.Frame(m, MakeInput(1900, 20, 0)); CHECK(rig.InSight(m.Playhead())); }
	m.Pause();
	// The user pans away from a playhead that does not move: the view stays where it was panned.
	const float before = rig.view.timeline_first_tick;
	SInput in = MakeInput(rig.r.x0 + 400, y, 0); in.down[2] = in.pressed[2] = true;
	rig.Frame(m, in);
	in = MakeInput(rig.r.x0 + 900, y, 0); in.down[2] = true;
	rig.Frame(m, in);
	const float panned = rig.view.timeline_first_tick;
	CHECK(panned < before);
	// While the middle button pans, a moved playhead does not take the view.
	m.Seek(last);
	in = MakeInput(rig.r.x0 + 900, y, 0); in.down[2] = true;
	rig.Frame(m, in);
	CHECK(rig.view.timeline_first_tick == panned && !rig.InSight(last));
	in = MakeInput(rig.r.x0 + 900, y, 0); in.released[2] = true;
	rig.Frame(m, in);
	rig.Frame(m, MakeInput(1900, 20, 0));
	CHECK(rig.view.timeline_first_tick == panned);                       // the move happened during the pan: the user's view stays
	rig.Frame(m, MakeInput(1900, 20, 0));
	CHECK(rig.view.timeline_first_tick == panned);
	// The next move of the playhead brings it back into sight.
	m.Seek(last - 1);
	rig.Frame(m, MakeInput(1900, 20, 0));
	CHECK(rig.InSight(last - 1));
	// A scrub drag on the body does not scroll the view under the pointer.
	m.Seek(0);
	rig.Frame(m, MakeInput(1900, 20, 0));
	const float start = rig.view.timeline_first_tick;
	in = MakeInput(rig.r.x0 + 300, y, 0); Press(in);
	rig.Frame(m, in);
	m.Seek(last);                                                         // a seek from elsewhere while the scrub holds
	in = MakeInput(rig.r.x0 + 320, y, 0); Hold(in);
	rig.Frame(m, in);
	CHECK(rig.view.timeline_first_tick == start);
}

// ---------------------------------------------------------------------------------------------
// P12: the follow camera aims at the sample at the playhead
// ---------------------------------------------------------------------------------------------
static void follow_camera_aims_at_the_sample_at_the_last_tick()
{
	for (int pass = 0; pass < 2; ++pass)
	{
		CFakeModel m;
		if (pass == 1) m.Load(StallScript());
		SStatusView st; m.Status(st);
		CHECK(pass == 0 ? st.horizon == eHorizonEnd : st.horizon == eHorizonStall);
		SDriver d(&m, &g_atlas);
		d.Idle(30);
		const unsigned last = (unsigned)m.SampleCount() - 1;
		d.Key("kEND");
		d.Idle(30);
		CHECK(m.Playhead() == last);
		float target[3];
		d.shell.FollowTarget(target);
		const SSample& s = m.Sample(last);
		CHECK(close_to(target[0], s.pos[0]) && close_to(target[1], s.pos[1]) && close_to(target[2], s.pos[2]));
		// The game's actor somewhere else (a seek that has not arrived, the run-along of a re-simulation):
		// the camera still aims at the sample.
		SShellInput in = d.Input(d.mx, d.my);
		const float away[3] = { s.pos[0] + 40, s.pos[1] - 3, s.pos[2] - 25 };
		for (int i = 0; i < 30; ++i) { in.ui.time = d.time; d.time += 1.0 / 60; d.shell.Frame(in, d.atlas, away, 0, 0, d.out); }
		d.shell.FollowTarget(target);
		CHECK(close_to(target[0], s.pos[0]) && close_to(target[1], s.pos[1]) && close_to(target[2], s.pos[2]));
		// The camera looks at it: the target is in front of the camera, within the vertical field of view.
		SVec dir, up, right;
		d.shell.Camera().Vectors(dir, up, right);
		const SVec to = Normalize(Sub(V(target[0], target[1], target[2]), d.shell.Camera().Pose().position));
		CHECK(Dot(dir, to) > cosf(30.f * 3.14159265f / 180.f));
	}
}

// ---------------------------------------------------------------------------------------------
// P16: the game's minimap in first person
// ---------------------------------------------------------------------------------------------
static void first_person_hides_the_minimap_while_the_panels_show()
{
	CFakeModel m;
	SDriver d(&m, &g_atlas);
	d.Idle(5);
	CHECK(!d.out.use_actor_camera && !d.out.hide_hud_map);              // follow: the whole HUD is hidden anyway
	d.shell.View().camera = eCameraFirstPerson;
	d.Idle(2);
	CHECK(d.out.use_actor_camera && d.out.hide_hud_map);                // first person, panels shown: no minimap under the top bar
	d.shell.View().panels_hidden = true;
	d.Idle(2);
	CHECK(d.out.use_actor_camera && !d.out.hide_hud_map);               // first person, panels hidden: the game's HUD in full
}

// ---------------------------------------------------------------------------------------------
// P11, P28: the summary's end
// ---------------------------------------------------------------------------------------------
struct SStatsRun {
	CContext ctx; SViewState view; std::vector<SNodeView> rows; SDrawLog log; SPanelRects rects;
	SStatsRun() { DefaultViewState(view); view.show_stats = true; }
	void Run(IEditorModel& model, double time)
	{
		SInput in = MakeInput(1900, 20, time);
		log = SDrawLog();
		ctx.Draw().SetLog(&log);
		LayoutPanels(in.screen_w, in.screen_h, in.scale, view, false, rects);
		ctx.BeginFrame(in, &g_atlas);
		BuildNodeViews(model, rows);
		SFrameContext f = { &ctx, &model, &view, &rows };
		UpdateComparison(f);
		StatsPanel(f, rects.stats);
		ctx.EndFrame();
		ctx.Draw().SetLog(0);
	}
};

// A short walk from a start inside the fake model's level changer (box centre 30, 1, 70): the
// fake model notices the changer on the samples inside the box from tick 1 on, as the frozen world
// does (P28). The panel reads those samples; nothing sets the bit by hand.
class CStartInChangerModel : public CFakeModel {
public:
	CStartInChangerModel(float x, float y, float z)
	{
		changer_notices = true; start_pos[0] = x; start_pos[1] = y; start_pos[2] = z;
		Load(WalkScript());
	}
};

// A path with no end time, with the status and the horizon given (the minor finding of the review:
// one test per kind).
class CNoFinishModel : public CFakeModel {
public:
	EPathStatus status; EHorizon horizon;
	CNoFinishModel(EPathStatus s, EHorizon h) : CFakeModel(StallScript()), status(s), horizon(h) {}
	virtual void Status(SStatusView& out) const { CFakeModel::Status(out); out.status = status; out.horizon = horizon; }
	virtual int FinishTick() const { return -1; }
};

static int FirstChangerTick(const IEditorModel& m)
{
	for (size_t i = 0; i < m.SampleCount(); ++i) if (m.Sample(i).notices & kNoticeLevelChanger) return (int)i;
	return -1;
}

static void summary_end_is_the_models_finish()
{
	// A path that ends: Time to end is the model's finish, the value a verification stores.
	{
		ResetPanelState();
		CFakeModel m;
		CHECK(m.FinishTick() > 0 && m.FinishTick() + 1 < (int)m.SampleCount());
		SStatsRun fr;
		PanelState().st_tab = eStatsSummary;
		fr.Run(m, 1); fr.Run(m, 2);
		CHECK(FindText(fr.log, Format("%.2f s", m.FinishTick() * 0.01).c_str()) != 0);
		CHECK(FindText(fr.log, Format("%.0f ticks", (double)m.FinishTick()).c_str()) != 0);
		CHECK(FindText(fr.log, Format("%.2f s", (double)(m.SampleCount() - 1) * 0.01).c_str()) == 0);   // not the path with its tail
		CHECK(FindText(fr.log, "to the horizon") == 0);
	}
	// A path that stops at a horizon: no end time, "to the horizon" and its reason.
	{
		ResetPanelState();
		CFakeModel m(StallScript());
		SStatusView st; m.Status(st);
		CHECK(st.horizon == eHorizonStall && m.FinishTick() == -1);
		SStatsRun fr;
		PanelState().st_tab = eStatsSummary;
		fr.Run(m, 1); fr.Run(m, 2);
		const STextRun* t = FindText(fr.log, "to the horizon");
		CHECK(t != 0 && t->font == eFontBig);
		CHECK(FindText(fr.log, "stall") != 0);
		CHECK(FindText(fr.log, Format("%.2f s", (double)(m.SampleCount() - 1) * 0.01).c_str()) == 0);
	}
	// The start inside the changer's volume (P28): the model's samples carry the changer from tick 1
	// on, the tile says that the start lies inside it; the end is still the model's finish (what
	// the browser shows).
	{
		ResetPanelState();
		CStartInChangerModel m(30.f, 0.f, 70.f);
		CHECK(FirstChangerTick(m) == 1 && m.FinishTick() > 1);
		SStatsRun fr;
		PanelState().st_tab = eStatsSummary;
		fr.Run(m, 1); fr.Run(m, 2);
		CHECK(FindText(fr.log, Format("%.2f s", m.FinishTick() * 0.01).c_str()) != 0);
		CHECK(FindText(fr.log, "at the start") != 0);
		CHECK(FindText(fr.log, "not reached") == 0);
		CHECK(FindText(fr.log, "about 0.01 s") == 0);
		// Predicted only: the frozen sphere is larger than the game's, so the note says that it
		// touches the changer, not that the start lies inside it (the word fits beside the value).
		CHECK(FindText(fr.log, "touching") != 0);
		CHECK(FindTextContaining(fr.log, "inside") == 0);
	}
	// A path with a finish that never touches the changer: two values, two names. "Time to end" is
	// the program's finish, "Level changer" is not reached.
	{
		ResetPanelState();
		CStartInChangerModel m(0.f, 0.f, 0.f);
		CHECK(FirstChangerTick(m) == -1 && m.FinishTick() > 0);
		SStatsRun fr;
		PanelState().st_tab = eStatsSummary;
		fr.Run(m, 1); fr.Run(m, 2);
		CHECK(FindText(fr.log, Format("%.2f s", m.FinishTick() * 0.01).c_str()) != 0);
		CHECK(FindText(fr.log, "not reached") != 0);
		CHECK(FindText(fr.log, "at the start") == 0);
	}
	// No end time, per kind: a horizon gives "to the horizon" and its reason, a prediction that
	// still runs "simulating", none or a stale one a dash.
	{
		struct { EPathStatus status; EHorizon horizon; const char* value; const char* note; } kinds[] = {
			{ eStatusPredictedTo, eHorizonStall, "to the horizon", "stall" },
			{ eStatusPredictedTo, eHorizonItem, "to the horizon", "item" },
			{ eStatusPredictedTo, eHorizonDeath, "to the horizon", "death" },
			{ eStatusPredictedTo, eHorizonLimit, "to the horizon", "limit" },
			{ eStatusSimulating, eHorizonNone, "simulating", 0 },
			{ eStatusNone, eHorizonNone, "\x97", 0 },
			{ eStatusStale, eHorizonStall, "\x97", 0 },
		};
		for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); ++i) {
			ResetPanelState();
			CNoFinishModel m(kinds[i].status, kinds[i].horizon);
			SStatsRun fr;
			PanelState().st_tab = eStatsSummary;
			fr.Run(m, 1); fr.Run(m, 2);
			const STextRun* t = FindText(fr.log, kinds[i].value);
			CHECK(t != 0 && t->font == eFontBig);
			if (kinds[i].note) CHECK(FindText(fr.log, kinds[i].note) != 0);
			if (kinds[i].status != eStatusPredictedTo) CHECK(FindText(fr.log, "to the horizon") == 0);
			CHECK(FindText(fr.log, "no end") == 0);
		}
	}
}

int main()
{
	MakeFakeAtlas(g_atlas);
	run("volume_faces_not_drawn_from_inside", volume_faces_not_drawn_from_inside);
	run("keep_in_sight_math", keep_in_sight_math);
	run("timeline_follows_the_playhead", timeline_follows_the_playhead);
	run("follow_camera_aims_at_the_sample_at_the_last_tick", follow_camera_aims_at_the_sample_at_the_last_tick);
	run("first_person_hides_the_minimap_while_the_panels_show", first_person_hides_the_minimap_while_the_panels_show);
	run("summary_end_is_the_models_finish", summary_end_is_the_models_finish);
	return finish();
}
