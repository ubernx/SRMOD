// Standalone unit test of the TAS editor's timeline panel (ui/TasEdTimeline.inl; not part of any
// vcxproj). Build:
//   build_test.bat tas_timeline_test      (writes intermediate\tas_tests_bin\tas_timeline_test.exe)
// The arithmetic of the timeline (core/TasEdTimelineMath) is tested in tas_core_math_test.cpp
// (tick_x_roundtrip, zoom_keeps_anchor, zoom_limits, ruler_steps); this file tests the panel: what
// a click, a drag, the wheel and the pointer report, the lanes, and what is drawn when there is
// nothing or very much to draw. Every test drives a context with synthetic input over the fake
// atlas of tas_test_util.h and the fake model of tas_fake_model.h. The last line of a passing run
// is "all ok".
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include "../TASScriptGrammar.h"
#include "core/TasEdDocument.inl"
#include "core/TasEdPath.inl"
#include "core/TasEdNodeView.inl"
#include "core/TasEdViewState.inl"
#include "core/TasEdTimelineMath.inl"
#include "ui/TasUiDraw.inl"
#include "ui/TasUiContext.inl"
#include "ui/TasUiWidgets.inl"
#include "ui/TasEdLayout.inl"
#include "core/TasEdProjectile.inl"
#include "ui/TasEdTimeline.inl"
#include "ui/TasUiAtlas.inl"
#include "ui/TasUiGdiFont.inl"          // last: it brings <windows.h> and its macros
#include <map>
#include "tas_fake_model.h"
#include "tas_test_util.h"
#include "tas_real_atlas.h"          // RealAtlas: the preview tool's atlas through GDI

using namespace tased;
using namespace tased::ui;
using namespace tas_test;

static SAtlas g_atlas;

// A model with a path that the test makes: count samples whose speed, air state and notices are
// functions of the tick, a live path of its own length, and the status the test sets.
class CSynthModel : public CFakeModel {
public:
	std::vector<SSample> path, live;
	size_t simulated_to;
	SStatusView status;
	bool use_status;
	CSynthModel(size_t count, size_t live_count) : simulated_to(count), use_status(false)
	{
		CFakeModel::Status(status);
		path.resize(count); live.resize(live_count);
		for (size_t i = 0; i < count; ++i) path[i] = MakeSample(i, 0.f);
		for (size_t i = 0; i < live_count; ++i) live[i] = MakeSample(i, 0.4f);
	}
	static SSample MakeSample(size_t i, float shift)
	{
		SSample s;
		memset(&s, 0, sizeof(s));
		s.tick = i; s.steps = i; s.time_ms = (unsigned)(i * 10);
		const float speed = 6.f + 3.f * sinf((float)i * 0.01f + shift) + (float)((i * 7919u) % 13u) * 0.1f;     // a jagged speed: the worst case for a graph
		s.vel[0] = speed;
		s.airborne = ((i / 700) % 2) ? 1 : 0;
		s.notices = (i % 997 == 0) ? 1u : 0u;
		return s;
	}
	virtual size_t SampleCount() const { return path.size(); }
	virtual const SSample& Sample(size_t tick) const { ++samples_read; return path[tick]; }
	virtual size_t SimulatedTo() const { return simulated_to; }
	virtual size_t LiveSampleCount() const { return live.size(); }
	virtual const SSample& LiveSample(size_t tick) const { ++samples_read; return live[tick]; }
	virtual void Status(SStatusView& out) const { if (use_status) out = status; else CFakeModel::Status(out); }
};

// The demo's model with a status the test sets.
class CHorizonModel : public CFakeModel {
public:
	EHorizon horizon;
	explicit CHorizonModel(EHorizon h) : horizon(h) {}
	virtual void Status(SStatusView& out) const
	{
		CFakeModel::Status(out);
		out.horizon = horizon; out.status = eStatusPredictedTo; out.tick = (unsigned)SampleCount() - 1; out.reason = "item 'waitPH(30)' is not reached";
	}
};

// The demo's model that reports one item's tick as never reached.
class CMissedModel : public CFakeModel {
public:
	int missed;
	CMissedModel() : missed(-1) {}
	virtual int TokenTick(int item) const { return item == missed ? -1 : CFakeModel::TokenTick(item); }
};

struct STlRig {
	CContext c;
	IEditorModel* model;
	SViewState view;
	SRect r;
	double time;
	std::vector<SNodeView> nodes;
	bool keep_nodes;                     // the test sets the rows itself: Frame does not build them
	SDrawLog log;                        // what the last frame drew
	explicit STlRig(IEditorModel* m) : model(m), time(1), keep_nodes(false), atlas(0), scale(1), screen_w(1920), screen_h(1080)
	{
		ResetPanelState();
		DefaultViewState(view);
		view.timeline_first_tick = 0; view.timeline_ticks_visible = 800;
		SPanelRects rects;
		LayoutPanels(1920, 1080, 1, view, false, rects);
		r = rects.timeline;
		BuildNodeViews(*model, nodes);
	}
	const SAtlas* atlas;                 // the fake one unless a test sets another
	float scale, screen_w, screen_h;     // of the frames' input
	STimelineMap Map() const { return TimelineMapOf(r, scale, view); }
	float X(float tick) const { return TickToX(Map(), tick); }
	float PipY() const { return r.y0 + kTimelinePipY; }
	float BodyY() const { return r.y0 + 70; }
	STimelineResult Frame(SInput in)
	{
		in.time = time; time += 0.1;
		in.scale = scale; in.screen_w = screen_w; in.screen_h = screen_h;
		if (!keep_nodes) BuildNodeViews(*model, nodes);
		c.Draw().SetLog(&log);
		c.BeginFrame(in, atlas ? atlas : &g_atlas);
		SFrameContext f = { &c, model, &view, &nodes };
		STimelineResult out;
		TimelinePanel(f, r, out);
		c.EndFrame();
		return out;
	}
	STimelineResult Idle(float x, float y) { return Frame(MakeInput(x, y, 0)); }
};

// Where the pip of row i stands: at its tick, rows on the same tick side by side.
static float PipX(const STlRig& rig, size_t i)
{
	int earlier = 0;
	for (size_t k = 0; k < i; ++k) if (rig.nodes[k].reached && rig.nodes[k].tick == rig.nodes[i].tick) ++earlier;
	return rig.X((float)rig.nodes[i].tick) + (float)earlier * kTimelinePipStack;
}

// Scrolls the view so that the tick is in it, where the panel keeps the view on the path.
static void FocusOn(STlRig& rig, int tick)
{
	float first = tick > 400 ? (float)(tick - 400) : 0.f;
	const float last_first = (float)rig.model->SampleCount() * 1.05f - rig.view.timeline_ticks_visible;
	if (first > last_first) first = last_first > 0.f ? last_first : 0.f;
	rig.view.timeline_first_tick = first;
}

static bool Finite(const CDrawList& list)
{
	for (size_t i = 0; i < list.Vertices().size(); ++i)
	{
		const SVertex& v = list.Vertices()[i];
		if (!(fabsf(v.x) < 1e7f) || !(fabsf(v.y) < 1e7f) || !(fabsf(v.u) < 1e7f) || !(fabsf(v.v) < 1e7f)) return false;
	}
	return true;
}

// ---------------------------------------------------------------------------------------------
// Seeking
// ---------------------------------------------------------------------------------------------
static void timeline_click_seeks()
{
	CFakeModel model;
	STlRig rig(&model);
	CHECK(model.SampleCount() > 800);
	// A click a little beside the x of tick 250 seeks to the whole tick 250 (snapped).
	const float x = rig.X(250.3f), y = rig.BodyY();
	STimelineResult out = rig.Idle(x, y);
	CHECK(!out.seek && !out.scrubbing && out.pip_clicked == -1 && !out.pip_drag && !out.work_end_changed && !out.advance_clicked);
	SInput in = MakeInput(x, y, 0); Press(in);
	out = rig.Frame(in);
	CHECK(!out.seek);
	in = MakeInput(x, y, 0); Hold(in);
	out = rig.Frame(in);
	CHECK(!out.seek && out.scrubbing && out.scrub_tick == 250);         // the ghost follows; the model is not moved yet
	in = MakeInput(rig.X(300), y, 0); Hold(in);
	out = rig.Frame(in);
	CHECK(!out.seek && out.scrubbing && out.scrub_tick == 300);
	in = MakeInput(x, y, 0); Release(in);
	out = rig.Frame(in);
	CHECK(out.seek && out.seek_tick == 250 && !out.scrubbing);          // set once, on the release
	out = rig.Idle(x, y);
	CHECK(!out.seek && !out.scrubbing);

	// A press and a release in one frame (a long frame) is a click that is reported on the next frame.
	in = MakeInput(rig.X(420), y, 0); Press(in); Release(in);
	out = rig.Frame(in);
	out = rig.Idle(rig.X(420), y);
	CHECK(out.seek && out.seek_tick == 420);

	// A release outside the panel after a drag still seeks, to the tick under the pointer's x.
	in = MakeInput(rig.X(100), y, 0); Press(in);
	rig.Frame(in);
	in = MakeInput(rig.X(100), y, 0); Hold(in);
	rig.Frame(in);
	in = MakeInput(rig.X(130), rig.r.y0 - 300, 0); Release(in);
	out = rig.Frame(in);
	CHECK(out.seek && out.seek_tick == 130);

	// The ruler seeks as well; ticks past the path's end and before its start are kept on the path.
	const unsigned last = (unsigned)(model.SampleCount() - 1);
	rig.view.timeline_first_tick = (float)last - 400;
	in = MakeInput(rig.r.x1 - 3, rig.r.y0 + 8, 0); Press(in);
	rig.Frame(in);
	in = MakeInput(rig.r.x1 - 3, rig.r.y0 + 8, 0); Release(in);
	out = rig.Frame(in);
	CHECK(out.seek && out.seek_tick == last);
	rig.view.timeline_first_tick = 0;
	in = MakeInput(rig.r.x0 + 2, y, 0); Press(in);
	rig.Frame(in);
	in = MakeInput(rig.r.x0 + 2, y, 0); Release(in);
	out = rig.Frame(in);
	CHECK(out.seek && out.seek_tick == 0);
}

static void timeline_hover_reports_the_tick()
{
	CFakeModel model;
	STlRig rig(&model);
	STimelineResult out = rig.Idle(rig.X(300.4f), rig.BodyY());
	CHECK(out.hover_tick == 300);
	out = rig.Idle(rig.X(300.6f), rig.r.y0 + 5);
	CHECK(out.hover_tick == 301);
	out = rig.Idle(rig.r.x0 + 1000, rig.r.y0 - 50);
	CHECK(out.hover_tick == -1);
	SInput in = MakeInput(0, 0, 0); in.mouse_valid = false;
	out = rig.Frame(in);
	CHECK(out.hover_tick == -1);
}

// Fix round 2 of Task 16: placing asks about the tick under the pointer as it is. A tick past the end of
// the path is reported (place_tick, seek_place_tick) while hover_tick and seek_tick stay on the path.
static void timeline_place_tick_is_not_clamped_to_the_path()
{
	CFakeModel model;
	STlRig rig(&model);
	const int last = (int)model.SampleCount() - 1;
	rig.view.timeline_first_tick = (float)last - 400;
	rig.Idle(rig.r.x0 + 5, rig.BodyY());                     // the view settles
	const float x = rig.X((float)last + 12.f);
	STimelineResult out = rig.Idle(x, rig.BodyY());
	CHECK(out.hover_tick == last && out.place_tick == last + 12);
	out = rig.Idle(rig.X(300.4f), rig.BodyY());
	CHECK(out.hover_tick == 300 && out.place_tick == 300);
	out = rig.Idle(rig.r.x0 + 1000, rig.r.y0 - 50);
	CHECK(out.hover_tick == -1 && out.place_tick == -1);
	// A click (press and release) there seeks on the path and reports the tick to place on.
	SInput in = MakeInput(x, rig.BodyY(), 0); Press(in);
	rig.Frame(in);
	in = MakeInput(x, rig.BodyY(), 0); Release(in);
	out = rig.Frame(in);
	CHECK(out.seek && out.seek_tick == (unsigned)last && out.seek_place_tick == last + 12);
}

// ---------------------------------------------------------------------------------------------
// Zoom and pan
// ---------------------------------------------------------------------------------------------
static void timeline_wheel_zooms_around_the_pointer()
{
	CFakeModel model;
	STlRig rig(&model);
	rig.view.timeline_first_tick = 100;
	const float x = rig.X(400), y = rig.BodyY();
	const float before = XToTick(rig.Map(), x);
	SInput in = MakeInput(x, y, 0); in.wheel = 1;
	rig.Frame(in);
	CHECK(close_to(rig.view.timeline_ticks_visible, 800.f / kTimelineZoomStep, 0.01f));
	CHECK(close_to(XToTick(rig.Map(), x), before, 0.05f));            // the tick under the pointer stays there
	in = MakeInput(x, y, 0); in.wheel = -2;
	rig.Frame(in);
	CHECK(close_to(rig.view.timeline_ticks_visible, 800.f * kTimelineZoomStep, 0.5f));
	CHECK(close_to(XToTick(rig.Map(), x), before, 0.05f));
	// Many notches in: not below 20 ticks; many out: not past the path plus 5 %.
	for (int i = 0; i < 40; ++i) { in = MakeInput(x, y, 0); in.wheel = 1; rig.Frame(in); }
	CHECK(close_to(rig.view.timeline_ticks_visible, 20.f, 0.01f));
	for (int i = 0; i < 80; ++i) { in = MakeInput(x, y, 0); in.wheel = -1; rig.Frame(in); }
	CHECK(close_to(rig.view.timeline_ticks_visible, (float)model.SampleCount() * 1.05f, 0.5f));
	CHECK(rig.view.timeline_first_tick == 0);
	// The wheel away from the panel does nothing.
	const float visible = rig.view.timeline_ticks_visible;
	in = MakeInput(x, rig.r.y0 - 200, 0); in.wheel = 1;
	rig.Frame(in);
	CHECK(rig.view.timeline_ticks_visible == visible);
}

static void timeline_middle_drag_pans()
{
	CFakeModel model;
	STlRig rig(&model);
	rig.view.timeline_first_tick = 200;
	const float x = rig.X(500), y = rig.BodyY();
	SInput in = MakeInput(x, y, 0); Press(in, 2);
	rig.Frame(in);
	CHECK(rig.view.timeline_first_tick == 200);
	// The content follows the pointer: moving it 100 pixels to the left shows later ticks.
	const float ticks_per_pixel = 800.f / (rig.Map().x1 - rig.Map().x0);
	in = MakeInput(x - 100, y, 0); Hold(in, 2);
	rig.Frame(in);
	CHECK(close_to(rig.view.timeline_first_tick, 200 + 100 * ticks_per_pixel, 0.01f));
	in = MakeInput(x + 50, y, 0); Hold(in, 2);
	rig.Frame(in);
	CHECK(close_to(rig.view.timeline_first_tick, 200 - 50 * ticks_per_pixel, 0.01f));
	in = MakeInput(x + 50, y, 0); Release(in, 2);
	rig.Frame(in);
	const float rest = rig.view.timeline_first_tick;
	in = MakeInput(x - 300, y, 0);
	rig.Frame(in);
	CHECK(rig.view.timeline_first_tick == rest);                      // the pointer moves, the button is up
	// A drag never leaves the path.
	in = MakeInput(x, y, 0); Press(in, 2);
	rig.Frame(in);
	in = MakeInput(x + 1000, y, 0); Hold(in, 2);
	rig.Frame(in);
	CHECK(rig.view.timeline_first_tick == 0);
}

// ---------------------------------------------------------------------------------------------
// Pips
// ---------------------------------------------------------------------------------------------
// A plain row whose wait is a timer (the only pips that can be dragged), and a gate row.
static int RowOf(const std::vector<SNodeView>& rows, const SDocument& doc, bool timer, bool jump)
{
	std::vector<SNode> nodes;
	BuildNodes(doc, nodes);
	for (size_t i = 0; i < rows.size(); ++i)
	{
		const SNodeView& v = rows[i];
		if (!v.reached || v.node == 0 || v.is_jump != jump) continue;
		if (jump) return (int)i;
		const int wait = nodes[v.node].wait_item;
		const int opcode = wait >= 0 ? doc.items[wait].info.opcode : 0;
		const bool is_timer = opcode == tasg::opWaitPH || opcode == tasg::opWaitMS;
		if (is_timer == timer) return (int)i;
	}
	return -1;
}

static void timeline_pip_drag_reports_delta()
{
	CFakeModel model;
	STlRig rig(&model);
	const int index = RowOf(rig.nodes, model.Document(), true, false);
	CHECK(index >= 0);
	if (index < 0) return;
	const SNodeView row = rig.nodes[index];
	FocusOn(rig, row.tick);
	const float x = PipX(rig, (size_t)index), y = rig.PipY();
	const float per_tick = (rig.Map().x1 - rig.Map().x0) / rig.view.timeline_ticks_visible;

	rig.Idle(x, y);
	SInput in = MakeInput(x, y, 0); Press(in);
	STimelineResult out = rig.Frame(in);
	CHECK(!out.pip_drag && out.pip_clicked == -1 && !out.seek);
	in = MakeInput(x, y, 0); Hold(in);
	out = rig.Frame(in);
	CHECK(!out.pip_drag && !out.scrubbing);                           // the pointer has not moved: not a drag yet
	in = MakeInput(x + 1, y, 0); Hold(in);
	out = rig.Frame(in);
	CHECK(!out.pip_drag);                                             // one pixel is no drag
	in = MakeInput(x + 10 * per_tick, y + 4, 0); Hold(in);
	out = rig.Frame(in);
	CHECK(out.pip_drag && out.pip_node == row.node && out.pip_delta_ticks == 10 && !out.pip_drag_ended && !out.scrubbing && !out.seek);
	in = MakeInput(x - 25 * per_tick, y, 0); Hold(in);
	out = rig.Frame(in);
	CHECK(out.pip_drag && out.pip_delta_ticks == -25);
	in = MakeInput(x - 25 * per_tick, y, 0); Release(in);
	out = rig.Frame(in);
	CHECK(!out.pip_drag && out.pip_drag_ended && out.pip_node == row.node && out.pip_delta_ticks == -25);
	CHECK(out.pip_clicked == -1 && !out.seek);
	out = rig.Idle(x, y);
	CHECK(!out.pip_drag && !out.pip_drag_ended);

	// Back to where it began: still a drag that ended, with a delta of 0 (the shell decides what that is worth).
	in = MakeInput(x, y, 0); Press(in);
	rig.Frame(in);
	in = MakeInput(x + 20, y, 0); Hold(in);
	out = rig.Frame(in);
	CHECK(out.pip_drag);
	in = MakeInput(x, y, 0); Release(in);
	out = rig.Frame(in);
	CHECK(out.pip_drag_ended && out.pip_delta_ticks == 0 && out.pip_clicked == -1);
}

// Task 22 (G1b-M6): on a read-only script a timer's pip is not dragged (no ring where nothing would
// land); a press and release on it is a click.
static void timeline_read_only_pip_is_not_dragged()
{
	CFakeModel model;
	model.SetReadOnly("test");
	STlRig rig(&model);
	const int index = RowOf(rig.nodes, model.Document(), true, false);
	CHECK(index >= 0);
	if (index < 0) return;
	const SNodeView row = rig.nodes[index];
	FocusOn(rig, row.tick);
	const float x = PipX(rig, (size_t)index), y = rig.PipY();
	rig.Idle(x, y);
	SInput in = MakeInput(x, y, 0); Press(in);
	rig.Frame(in);
	in = MakeInput(x + 30, y, 0); Hold(in);
	STimelineResult out = rig.Frame(in);
	CHECK(!out.pip_drag);
	in = MakeInput(x + 30, y, 0); Release(in);
	out = rig.Frame(in);
	CHECK(!out.pip_drag_ended);
}

static void timeline_pip_click_reports_the_node()
{
	CFakeModel model;
	STlRig rig(&model);
	// Every reached row has a pip at its tick; a click on it reports the row's node, whatever its kind.
	int checked = 0;
	for (size_t i = 0; i < rig.nodes.size(); ++i)
	{
		const SNodeView row = rig.nodes[i];
		if (!row.reached || row.tick < 0) continue;
		FocusOn(rig, row.tick);
		const float x = PipX(rig, i), y = rig.PipY();
		rig.Idle(x, y);
		SInput in = MakeInput(x, y, 0); Press(in);
		rig.Frame(in);
		in = MakeInput(x, y, 0); Hold(in);
		rig.Frame(in);
		in = MakeInput(x, y, 0); Release(in);
		const STimelineResult out = rig.Frame(in);
		CHECK(out.pip_clicked == row.node);
		CHECK(!out.seek && !out.pip_drag_ended && !out.pip_drag);
		++checked;
	}
	CHECK(checked == (int)rig.nodes.size());
	rig.Idle(0, 0);
}

static void timeline_gate_and_jump_pips_are_not_dragged()
{
	CFakeModel model;
	STlRig rig(&model);
	const int gate = RowOf(rig.nodes, model.Document(), false, false);
	const int jump = RowOf(rig.nodes, model.Document(), false, true);
	CHECK(gate >= 0 && jump >= 0);
	if (gate < 0 || jump < 0) return;
	const int rows[2] = { gate, jump };
	for (int k = 0; k < 2; ++k)
	{
		const SNodeView row = rig.nodes[rows[k]];
		FocusOn(rig, row.tick);
		const float x = PipX(rig, (size_t)rows[k]), y = rig.PipY();
		rig.Idle(x, y);
		SInput in = MakeInput(x, y, 0); Press(in);
		rig.Frame(in);
		in = MakeInput(x + 40, y, 0); Hold(in);
		STimelineResult out = rig.Frame(in);
		CHECK(!out.pip_drag && !out.scrubbing);
		in = MakeInput(x + 40, y, 0); Release(in);
		out = rig.Frame(in);
		CHECK(!out.pip_drag_ended && out.pip_clicked == -1 && !out.seek);
	}
}

static void timeline_unreached_row_has_no_pip()
{
	CMissedModel model;
	STlRig rig(&model);
	const int index = RowOf(rig.nodes, model.Document(), true, false);
	CHECK(index >= 0);
	if (index < 0) return;
	const SNodeView row = rig.nodes[index];
	std::vector<SNode> nodes;
	BuildNodes(model.Document(), nodes);
	model.missed = nodes[row.node].wait_item;
	FocusOn(rig, row.tick);
	const float x = PipX(rig, (size_t)index), y = rig.PipY();
	rig.Idle(x, y);
	SInput in = MakeInput(x, y, 0); Press(in);
	rig.Frame(in);
	in = MakeInput(x, y, 0); Release(in);
	const STimelineResult out = rig.Frame(in);
	CHECK(out.pip_clicked == -1 && out.seek);                        // nothing there: the click seeks
	bool found = false;
	for (size_t i = 0; i < rig.nodes.size(); ++i) if (rig.nodes[i].node == row.node) found = !rig.nodes[i].reached;
	CHECK(found);
}

static void timeline_pips_set_the_hot_node()
{
	CFakeModel model;
	STlRig rig(&model);
	const SNodeView row = rig.nodes[3];
	FocusOn(rig, row.tick);
	rig.Idle(PipX(rig, 3), rig.PipY());
	CHECK(rig.view.hot_node == row.node);
	rig.Idle(rig.X((float)row.tick), rig.BodyY());
	CHECK(rig.view.hot_node == -1);
}

// ---------------------------------------------------------------------------------------------
// The work range's end
// ---------------------------------------------------------------------------------------------
static void timeline_work_end_flag_drags_and_double_click_removes()
{
	CFakeModel model;
	model.SetWorkEnd(500);
	STlRig rig(&model);
	const float x = rig.X(500) + 4, y = rig.r.y0 + 5;
	STimelineResult out = rig.Idle(x, y);
	CHECK(!out.work_end_changed);
	SInput in = MakeInput(x, y, 0); Press(in);
	out = rig.Frame(in);
	CHECK(!out.work_end_changed && !out.seek);
	in = MakeInput(x, y, 0); Hold(in);
	out = rig.Frame(in);
	CHECK(!out.work_end_changed && !out.scrubbing);                   // a press that does not move is no change
	in = MakeInput(rig.X(560) + 4, y, 0); Hold(in);
	out = rig.Frame(in);
	CHECK(out.work_end_changed && out.work_end == 560 && !out.scrubbing && !out.seek);
	in = MakeInput(rig.X(580) + 4, y + 30, 0); Hold(in);
	out = rig.Frame(in);
	CHECK(out.work_end_changed && out.work_end == 580);
	in = MakeInput(rig.X(580) + 4, y + 30, 0); Release(in);
	out = rig.Frame(in);
	CHECK(!out.seek && out.pip_clicked == -1);
	// The shell applies it; a double click on the flag removes it.
	model.SetWorkEnd(580);
	const float x2 = rig.X(580) + 4;
	rig.Idle(x2, y);
	in = MakeInput(x2, y, 0); Press(in); in.double_click = true;
	rig.Frame(in);
	in = MakeInput(x2, y, 0); Hold(in);
	out = rig.Frame(in);
	CHECK(out.work_end_changed && out.work_end == UINT_MAX);
	// With no work end there is no flag: a press up there seeks.
	model.SetWorkEnd(UINT_MAX);
	rig.Idle(0, 0);
	in = MakeInput(x2, y, 0); Press(in);
	rig.Frame(in);
	in = MakeInput(x2, y, 0); Release(in);
	out = rig.Frame(in);
	CHECK(out.seek && !out.work_end_changed);
}

// ---------------------------------------------------------------------------------------------
// The horizon's button
// ---------------------------------------------------------------------------------------------
static bool ClickAdvance(CHorizonModel& model, STimelineResult* out_last = 0)
{
	STlRig rig(&model);
	const unsigned last = (unsigned)model.SampleCount() - 1;
	rig.view.timeline_first_tick = 0;
	rig.view.timeline_ticks_visible = (float)last + 100;
	CDrawList measure(&g_atlas);
	const float w = Snap(measure.TextWidth(eFontSmall, "Run live past this") + kTimelineAdvancePadX * 2);
	const float x = rig.X((float)last) - kTimelineAdvanceGap - w * 0.5f, y = rig.r.y0 + kTimelineAdvanceY + kTimelineAdvanceH * 0.5f;
	rig.Idle(x, y);
	SInput in = MakeInput(x, y, 0); Press(in);
	rig.Frame(in);
	in = MakeInput(x, y, 0); Hold(in);
	rig.Frame(in);
	in = MakeInput(x, y, 0); Release(in);
	const STimelineResult out = rig.Frame(in);
	if (out_last) *out_last = out;
	return out.advance_clicked;
}

static void timeline_advance_button_only_for_an_item_horizon()
{
	CHorizonModel item(eHorizonItem), stall(eHorizonStall), end(eHorizonEnd), death(eHorizonDeath);
	STimelineResult out;
	CHECK(ClickAdvance(item, &out));
	CHECK(!out.seek);                                                 // the press did not seek
	CHECK(!ClickAdvance(stall, &out));
	CHECK(out.seek);                                                  // there is nothing there: a click seeks
	CHECK(!ClickAdvance(end));
	CHECK(!ClickAdvance(death));
}

static void timeline_horizon_marker_has_a_tooltip()
{
	CHorizonModel model(eHorizonStall);
	STlRig rig(&model);
	const unsigned last = (unsigned)model.SampleCount() - 1;
	rig.view.timeline_first_tick = 0;
	rig.view.timeline_ticks_visible = (float)last + 100;
	const float x = rig.X((float)last), y = rig.r.y0 + 30;
	rig.Idle(x, y);
	rig.Idle(x, y);
	CHECK(rig.c.TooltipText() == "item 'waitPH(30)' is not reached");
	rig.Idle(rig.X((float)last - 200), rig.BodyY());
	CHECK(rig.c.TooltipText().empty());
}

// The epoch of an advanced world (plan 3 Task 9): a marker in the live colour at its tick, with a
// tooltip; a click on it seeks to the epoch exactly; none while the world is the frozen world of the start.
static bool FillNear(const SDrawLog& log, Color c, float x, float y, float reach);

// Q9 of play test 2: the pointer on the marker on the ruler (above the grid) and on the lanes showed no
// tooltip, and a click on the ruler seeked to the pointer's tick, not the epoch's.
static void timeline_epoch_marker_on_ruler_and_lanes()
{
	CFakeModel model;
	STlRig rig(&model);
	rig.view.timeline_first_tick = 0;
	model.epoch_tick = 300;
	model.Seek(300);
	rig.Idle(rig.X(300), rig.r.y0 + 30);
	const float ys[4] = { rig.r.y0 + 4, rig.r.y0 + 12, rig.r.y0 + 30, rig.r.y1 - 6 };
	for (int k = 0; k < 4; ++k)
		for (int dx = -2; dx <= 2; dx += 2)
		{
			const float x = rig.X(300) + dx, y = ys[k];
			rig.Idle(x, y); rig.Idle(x, y);
			CHECK(rig.c.TooltipText() == "The world ran live to tick 300 and is frozen from here on");
		}
	// The flag runs to the right of the marker: its right half shows the tooltip and a click there seeks to the epoch.
	{
		const float fx = rig.X(300) + kTimelineMarkerFlag - 1, fy = rig.r.y0 + 30;
		rig.Idle(fx, fy); rig.Idle(fx, fy);
		CHECK(rig.c.TooltipText() == "The world ran live to tick 300 and is frozen from here on");
		SInput in = MakeInput(fx, fy, 0); Press(in);
		rig.Frame(in);
		in = MakeInput(fx, fy, 0); Release(in);
		const STimelineResult out = rig.Frame(in);
		CHECK(out.seek && out.seek_tick == 300);
		rig.Idle(rig.X(300), rig.r.y0 + 30);
	}
	// A click on the ruler a few pixels beside it seeks to the epoch's own tick.
	const float x = rig.X(300) + kTimelineMarkerHit - 1, y = rig.r.y0 + 10;
	CHECK(rig.Map().ticks_visible / (rig.Map().x1 - rig.Map().x0) * (kTimelineMarkerHit - 1) >= 1.f);   // the pointer's tick would differ
	rig.Idle(x, y);
	SInput in = MakeInput(x, y, 0); Press(in);
	rig.Frame(in);
	in = MakeInput(x, y, 0); Release(in);
	const STimelineResult out = rig.Frame(in);
	CHECK(out.seek && out.seek_tick == 300);
}

static void timeline_epoch_marker()
{
	CFakeModel model;
	STlRig rig(&model);
	rig.view.timeline_first_tick = 0;
	const float y = rig.r.y0 + 30;
	rig.Idle(rig.X(300), y);
	CHECK(!FillNear(rig.log, kWorldLive, rig.X(300), y, 4));
	CHECK(rig.c.TooltipText().empty());
	model.epoch_tick = 300;
	rig.Idle(rig.X(300), y);
	rig.Idle(rig.X(300), y);
	CHECK(FillNear(rig.log, kWorldLive, rig.X(300), y, 4));
	CHECK(rig.c.TooltipText() == "The world ran live to tick 300 and is frozen from here on");
	// A click a few pixels beside it still takes the marker: the seek is the epoch's tick, not the pointer's.
	const float x = rig.X(300) + kTimelineMarkerHit - 1;
	CHECK(rig.Map().ticks_visible / (rig.Map().x1 - rig.Map().x0) * (kTimelineMarkerHit - 1) >= 1.f);   // the pointer's tick would differ
	rig.Idle(x, y);
	SInput in = MakeInput(x, y, 0); Press(in);
	rig.Frame(in);
	in = MakeInput(x, y, 0); Release(in);
	const STimelineResult out = rig.Frame(in);
	CHECK(out.seek && out.seek_tick == 300);
}

// ---------------------------------------------------------------------------------------------
// Lanes
// ---------------------------------------------------------------------------------------------
static void timeline_lanes_from_node_states()
{
	CFakeModel model;
	std::vector<STimelineSpan> keys, jumps, bots;
	TimelineLaneSpans(model, eLaneKeys, keys);
	TimelineLaneSpans(model, eLaneJump, jumps);
	TimelineLaneSpans(model, eLaneStrafebot, bots);
	const unsigned end = (unsigned)model.SampleCount();
	// The demo holds W from the start, adds D at the third gate (the node that turns to yaw -35) and lets W go in its last node.
	const int gate_tick = model.TokenTick(fake_detail::item_of_line(model.Document(), "yaw(-35)"));
	CHECK(gate_tick > 300);
	CHECK(keys.size() == 3);
	if (keys.size() == 3)
	{
		CHECK(keys[0].from == 0 && keys[0].to == (unsigned)gate_tick && keys[0].value == 1u);
		CHECK(keys[1].from == (unsigned)gate_tick && keys[1].value == 9u && keys[1].to > keys[1].from);
		CHECK(keys[2].from == keys[1].to && keys[2].to == end && keys[2].value == 8u);
	}
	for (size_t i = 1; i < keys.size(); ++i) CHECK(keys[i].from >= keys[i - 1].to);

	// A jump is held from the take-off to the node that releases it; the demo has three, and the last two are strafed.
	std::vector<SNodeView> rows;
	BuildNodeViews(model, rows);
	std::vector<const SNodeView*> jump_rows;
	for (size_t i = 0; i < rows.size(); ++i) if (rows[i].is_jump) jump_rows.push_back(&rows[i]);
	CHECK(jump_rows.size() == 3 && jumps.size() == 3);
	if (jump_rows.size() == 3 && jumps.size() == 3)
		for (int k = 0; k < 3; ++k)
		{
			CHECK(jumps[k].value == 1u && jumps[k].from == (unsigned)jump_rows[k]->tick);
			CHECK(jumps[k].to > jumps[k].from && jumps[k].to <= (unsigned)jump_rows[k]->tick_landing);
		}
	// The strafebot is switched on by the first strafed jump (to the right) and nothing switches it off.
	CHECK(bots.size() == 1);
	if (bots.size() == 1 && jump_rows.size() == 3)
	{
		CHECK(bots[0].value == 3u && jump_rows[1]->strafed);
		CHECK(bots[0].from == (unsigned)jump_rows[1]->tick && bots[0].to == end);
	}
}

static void timeline_lane_texts()
{
	std::string t;
	TimelineSpanText(eLaneKeys, 1, t); CHECK(t == "W");
	TimelineSpanText(eLaneKeys, 9, t); CHECK(t == "W D");
	TimelineSpanText(eLaneKeys, 15, t); CHECK(t == "W A S D");
	TimelineSpanText(eLaneKeys, 8, t); CHECK(t == "D");
	TimelineSpanText(eLaneStrafebot, 1, t); CHECK(t == "A");
	TimelineSpanText(eLaneStrafebot, 2, t); CHECK(t == "L");
	TimelineSpanText(eLaneStrafebot, 3, t); CHECK(t == "R");
	TimelineSpanText(eLaneJump, 1, t); CHECK(t.empty());
}

// ---------------------------------------------------------------------------------------------
// What is drawn
// ---------------------------------------------------------------------------------------------
static void CheckDrawn(const CDrawList& list, unsigned vertex_limit, int line)
{
	if (!Finite(list)) printf("  FAIL line %d: a vertex is not finite\n", line), ++g_test_fail;
	if (!ListIsValid(list)) printf("  FAIL line %d: the draw list is not valid\n", line), ++g_test_fail;
	if (list.Vertices().size() >= vertex_limit) printf("  FAIL line %d: %u vertices, limit %u\n", line, (unsigned)list.Vertices().size(), vertex_limit), ++g_test_fail;
	for (size_t k = 0; k < list.Commands().size(); ++k)
		if (list.Commands()[k].vertex_count == 0 || list.Commands()[k].index_count == 0) { printf("  FAIL line %d: command %u is empty\n", line, (unsigned)k); ++g_test_fail; }
}

static void Resize720(STlRig& rig);

static void timeline_empty_and_huge()
{
	// No samples at all: nothing breaks, nothing divides by zero, no empty draw call.
	{
		CSynthModel empty(0, 0);
		STlRig rig(&empty);
		STimelineResult out = rig.Idle(rig.X(100), rig.BodyY());
		CheckDrawn(rig.c.Draw(), 20000, __LINE__);
		CHECK(!rig.c.Draw().Vertices().empty());                       // the panel's glass and the ruler are there
		CHECK(out.hover_tick == -1 || out.hover_tick == 0);
		SInput in = MakeInput(rig.X(100), rig.BodyY(), 0); Press(in);
		rig.Frame(in);
		in = MakeInput(rig.X(100), rig.BodyY(), 0); Release(in);
		out = rig.Frame(in);
		CHECK(!out.seek);
		in = MakeInput(rig.X(100), rig.BodyY(), 0); in.wheel = 1;
		rig.Frame(in);
		in = MakeInput(rig.X(100), rig.BodyY(), 0); in.wheel = -3;
		rig.Frame(in);
		CHECK(rig.view.timeline_ticks_visible >= 20.f && rig.view.timeline_first_tick >= 0.f);
		CheckDrawn(rig.c.Draw(), 20000, __LINE__);
		// A view that was never set, or is garbage, is repaired.
		rig.view.timeline_ticks_visible = 0; rig.view.timeline_first_tick = -50;
		rig.Idle(0, 0);
		CHECK(rig.view.timeline_ticks_visible >= 20.f && rig.view.timeline_first_tick >= 0.f);
		CheckDrawn(rig.c.Draw(), 20000, __LINE__);
		// A one-sample path.
		CSynthModel one(1, 0);
		STlRig rig1(&one);
		rig1.Idle(rig1.X(0), rig1.BodyY());
		CheckDrawn(rig1.c.Draw(), 20000, __LINE__);
	}
	// Very much: 180 000 samples with a live path of the same length, at three zooms, each under the limit.
	{
		CSynthModel huge(180000, 180000);
		huge.simulated_to = 120000;
		STlRig rig(&huge);
		const float whole = 180000.f * 1.05f;
		const float firsts[3] = { 0.f, 40000.f, 90000.f }, visibles[3] = { whole, 800.f, 20000.f };
		for (int k = 0; k < 3; ++k)
		{
			rig.view.timeline_first_tick = firsts[k]; rig.view.timeline_ticks_visible = visibles[k];
			rig.Idle(rig.X(firsts[k] + visibles[k] * 0.5f), rig.BodyY());
			CheckDrawn(rig.c.Draw(), 20000, __LINE__);
			CHECK(rig.c.Draw().Vertices().size() > 100);
		}
		rig.view.timeline_first_tick = 0; rig.view.timeline_ticks_visible = whole;
		SInput in = MakeInput(rig.X(100000), rig.BodyY(), 0); Press(in);
		rig.Frame(in);
		in = MakeInput(rig.X(100000), rig.BodyY(), 0); Release(in);
		const STimelineResult out = rig.Frame(in);
		CHECK(out.seek && out.seek_tick > 90000 && out.seek_tick < 110000);
		// A script with a second tick count at a tiny size of the panel: 1280 by 720, at its draw scale.
		rig.view.timeline_first_tick = 0; rig.view.timeline_ticks_visible = whole;
		Resize720(rig);
		CHECK(close_to(rig.scale, 720.f / 1080.f));
		rig.Frame(MakeInput(rig.r.x0 + 100, rig.r.y0 + 40, 0));
		CheckDrawn(rig.c.Draw(), 20000, __LINE__);
	}
}

// With the simulation running, past the horizon and with a live path: some of each is drawn as the
// brief has it, without a draw call that has no vertices.
static void timeline_draws_front_horizon_and_live_line()
{
	CSynthModel model(3000, 3000);
	model.simulated_to = 2000;
	model.use_status = true;
	model.status.status = eStatusSimulating; model.status.horizon = eHorizonItem; model.status.tick = 2999; model.status.reason = "stalled";
	STlRig rig(&model);
	rig.view.timeline_first_tick = 1500; rig.view.timeline_ticks_visible = 1600;
	rig.Idle(rig.r.x0 + 200, rig.BodyY());
	const CDrawList& with = rig.c.Draw();
	CheckDrawn(with, 20000, __LINE__);
	bool verified = false, dim = false;
	for (size_t i = 0; i < with.Vertices().size(); ++i)
	{
		if ((with.Vertices()[i].color & 0xFFFFFF) == (kVerified & 0xFFFFFF) && (with.Vertices()[i].color >> 24) > 0) verified = true;
		if ((with.Vertices()[i].color & 0xFFFFFF) == (kSpeedSlow & 0xFFFFFF) && (with.Vertices()[i].color >> 24) > 0) dim = true;
	}
	CHECK(verified && dim);                                           // the live line, and the predicted graph
	model.live.clear();
	rig.Idle(rig.r.x0 + 200, rig.BodyY());
	bool still = false;
	for (size_t i = 0; i < rig.c.Draw().Vertices().size(); ++i)
		if ((rig.c.Draw().Vertices()[i].color & 0xFFFFFF) == (kVerified & 0xFFFFFF) && (rig.c.Draw().Vertices()[i].color >> 24) > 0) still = true;
	CHECK(!still);                                                    // no live path: no line in the verified colour
}

// ---------------------------------------------------------------------------------------------
// Drags that outlive their pip or flag
// ---------------------------------------------------------------------------------------------
// A drag of a pip ends with exactly one pip_drag_ended, whatever happens to the pip while the
// button is held: the view moves away from it (kind 0), the shell applies the delta live and the
// pointer goes past the panel's right edge (1), the row stops being reached (2), the row is gone (3).
static void timeline_pip_drag_survives_undrawn_frames()
{
	for (int kind = 0; kind < 4; ++kind)
	{
		const int failed_before = g_test_fail;
		CFakeModel model;
		STlRig rig(&model);
		const int index = RowOf(rig.nodes, model.Document(), true, false);
		CHECK(index >= 0);
		if (index < 0) return;
		const SNodeView row = rig.nodes[index];
		FocusOn(rig, row.tick);
		rig.keep_nodes = true;
		const float x = PipX(rig, (size_t)index), y = rig.PipY();
		rig.Idle(x, y);
		SInput in = MakeInput(x, y, 0); Press(in);
		rig.Frame(in);
		in = MakeInput(x + 30, y, 0); Hold(in);
		STimelineResult out = rig.Frame(in);
		CHECK(out.pip_drag && out.pip_node == row.node);
		int ends = 0;
		const float edge = rig.r.x1 + 7;
		for (int frame = 0; frame < 4; ++frame)
		{
			float px = x + 30;
			if (kind == 0) { rig.view.timeline_ticks_visible = 50; rig.view.timeline_first_tick = (float)row.tick + 300; }
			if (kind == 1) { px = edge; rig.nodes[index].tick = row.tick + out.pip_delta_ticks; }
			if (kind == 2) rig.nodes[index].reached = false;
			if (kind == 3 && frame == 1) rig.nodes.erase(rig.nodes.begin() + index);
			in = MakeInput(px, y, 0); Hold(in);
			out = rig.Frame(in);
			if (out.pip_drag_ended) ++ends;
			if (kind == 1) CHECK(out.pip_drag && out.pip_node == row.node && out.pip_delta_ticks > 30);
		}
		in = MakeInput(kind == 1 ? edge : x + 30, kind == 1 ? y : rig.r.y0 - 100, 0); Release(in);      // the release is outside the panel
		out = rig.Frame(in);
		if (out.pip_drag_ended) ++ends;
		CHECK(out.pip_drag_ended && out.pip_node == row.node);
		out = rig.Idle(x, y);
		if (out.pip_drag_ended) ++ends;
		CHECK(ends == 1);
		if (g_test_fail != failed_before) printf("  ... case %d\n", kind);
	}
}

// The work end's flag dragged past the panel's edge with the change applied live keeps following
// the pointer, and the release reports the final tick once.
static void timeline_work_end_drag_survives_leaving_the_view()
{
	CFakeModel model;
	model.SetWorkEnd(700);
	STlRig rig(&model);
	const float x = rig.X(700) + 4, y = rig.r.y0 + 5;
	rig.Idle(x, y);
	SInput in = MakeInput(x, y, 0); Press(in);
	rig.Frame(in);
	STimelineResult out;
	const float xs[4] = { rig.X(760) + 4, rig.r.x1 + 7, rig.r.x1 + 40, rig.X(600) + 4 };
	for (int k = 0; k < 4; ++k)
	{
		in = MakeInput(xs[k], y + 20, 0); Hold(in);
		out = rig.Frame(in);
		CHECK(out.work_end_changed && out.work_end != UINT_MAX);
		if (out.work_end_changed && out.work_end != UINT_MAX) model.SetWorkEnd(out.work_end);        // the shell applies it live
	}
	CHECK(out.work_end == 600);                                       // back in the view: it follows again
	in = MakeInput(xs[3], y + 20, 0); Release(in);
	out = rig.Frame(in);
	CHECK(out.work_end_changed && out.work_end == 600);               // the release reports the final tick
	out = rig.Idle(xs[3], y + 20);
	CHECK(!out.work_end_changed);
}

// ---------------------------------------------------------------------------------------------
// Bounds that hold for any input
// ---------------------------------------------------------------------------------------------
// 180 000 samples whose air state flips every tick and 2 001 rows: at most 20 000 vertices at any
// zoom, and a second frame with nothing changed reads no sample.
static void timeline_bounded_for_any_input()
{
	CSynthModel huge(180000, 180000);
	for (size_t i = 0; i < huge.path.size(); ++i) huge.path[i].airborne = (i & 1) ? 1 : 0;
	huge.simulated_to = 120000;
	STlRig rig(&huge);
	const SNodeView model_row = rig.nodes[1];
	rig.keep_nodes = true;
	rig.nodes.clear();
	for (int i = 0; i < 2001; ++i)
	{
		SNodeView v = model_row;
		v.node = i; v.tick = i * 89; v.reached = true; v.is_jump = (i % 2) == 1;
		rig.nodes.push_back(v);
	}
	const float whole = 180000.f * 1.05f;
	const float firsts[3] = { 0.f, 40000.f, 90000.f }, visibles[3] = { whole, 800.f, 20000.f };
	for (int k = 0; k < 3; ++k)
	{
		rig.view.timeline_first_tick = firsts[k]; rig.view.timeline_ticks_visible = visibles[k];
		const float px = rig.X(firsts[k] + visibles[k] * 0.3f), py = rig.BodyY();
		rig.Idle(px, py);
		CheckDrawn(rig.c.Draw(), 20001, __LINE__);
		huge.samples_read = 0;
		rig.Idle(px, py);
		CHECK(huge.samples_read == 0);                                // nothing changed: nothing read
		CheckDrawn(rig.c.Draw(), 20001, __LINE__);
		rig.Idle(px + 40, py);                                        // the pointer moves: still nothing to read
		CHECK(huge.samples_read == 0);
	}
	// A new simulated end rebuilds what depends on it.
	huge.simulated_to = 130000;
	rig.Idle(rig.X(1000), rig.BodyY());
	CHECK(huge.samples_read > 0);
}

// ---------------------------------------------------------------------------------------------
// Texts and drawn items
// ---------------------------------------------------------------------------------------------
static void Resize720(STlRig& rig)
{
	rig.scale = DrawScale(720, 1); rig.screen_w = 1280; rig.screen_h = 720;
	SPanelRects rects;
	LayoutPanels(1280, 720, rig.scale, rig.view, false, rects);
	rig.r = rects.timeline;
}

// Every text the panel drew lies whole inside the panel and inside its own clip.
static void CheckTextsWhole(const STlRig& rig, int line, const char* what)
{
	int texts = 0;
	for (size_t i = 0; i < rig.log.texts.size(); ++i)
	{
		const STextRun& t = rig.log.texts[i];
		if (!(t.color >> 24) || t.text.empty()) continue;
		++texts;
		if (!TextInside(t, rig.r)) { printf("  FAIL line %d (%s): text \"%s\" is clipped or leaves the panel\n", line, what, t.text.c_str()); ++g_test_fail; }
	}
	if (texts == 0) { printf("  FAIL line %d (%s): no text drawn\n", line, what); ++g_test_fail; }
}

static void timeline_texts_are_never_clipped()
{
	for (int size = 0; size < 2; ++size)
		for (int font = 0; font < 2; ++font)
		{
			const float scale = size ? DrawScale(720, 1) : 1.f;
			const SAtlas* atlas = font ? RealAtlas(scale) : &g_atlas;
			if (!atlas) continue;
			char what[64];
			{
				CFakeModel model; model.Seek(412); model.SetWorkEnd(500);
				STlRig rig(&model); rig.atlas = atlas;
				if (size) Resize720(rig);
				for (size_t i = 0; i < rig.nodes.size(); ++i) if (rig.nodes[i].is_jump) { rig.view.selected_nodes.push_back(rig.nodes[i].node); break; }
				rig.Idle(rig.r.x0 + 5, rig.r.y0 - 200);
				snprintf(what, sizeof(what), "demo, size %d, font %d", size, font); CheckTextsWhole(rig, __LINE__, what);
				rig.view.timeline_first_tick = 357; rig.view.timeline_ticks_visible = 120;
				rig.Idle(rig.X(417), rig.r.y0 + 60);
				snprintf(what, sizeof(what), "zoomed, size %d, font %d", size, font); CheckTextsWhole(rig, __LINE__, what);
			}
			{
				CHorizonModel item(eHorizonItem);
				STlRig rig(&item); rig.atlas = atlas;
				if (size) Resize720(rig);
				rig.view.timeline_first_tick = 0; rig.view.timeline_ticks_visible = (float)item.SampleCount() * 1.05f;
				rig.Idle(rig.r.x0 + 5, rig.r.y0 - 200);
				snprintf(what, sizeof(what), "item horizon, size %d, font %d", size, font); CheckTextsWhole(rig, __LINE__, what);
				CHECK(FindText(rig.log, "Run live past this") != 0);
			}
			{
				CSynthModel model(3000, 3000);
				model.simulated_to = 2000; model.use_status = true;
				model.status.status = eStatusSimulating; model.status.horizon = eHorizonItem; model.status.tick = 2999;
				STlRig rig(&model); rig.atlas = atlas;
				if (size) Resize720(rig);
				rig.view.timeline_first_tick = 1500; rig.view.timeline_ticks_visible = 1600;
				rig.Idle(rig.r.x0 + 5, rig.r.y0 - 200);
				snprintf(what, sizeof(what), "simulating, size %d, font %d", size, font); CheckTextsWhole(rig, __LINE__, what);
			}
		}
}

static bool FillNear(const SDrawLog& log, Color c, float x, float y, float reach)
{
	return CountFillsMeeting(log, c, MakeRect(x - reach, y - reach, reach * 2, reach * 2)) > 0;
}

// A fill of colour c whose box holds r and lies within reach of it (a ring or outline around r).
static bool FillAround(const SDrawLog& log, Color c, const SRect& r, float reach = 3)
{
	const SRect outer = { r.x0 - reach, r.y0 - reach, r.x1 + reach, r.y1 + reach };
	for (size_t i = 0; i < log.fills.size(); ++i) if (log.fills[i].color == c && BoxInside(r, log.fills[i].bounds) && BoxInside(log.fills[i].bounds, outer)) return true;
	return false;
}

// The lanes from the bottom: throws, strafebot, jump, keys (the throws lane as thin as the jump lane).
static void LaneRects(const STlRig& rig, SRect& keys, SRect& jump, SRect& bot, SRect* throws = 0)
{
	const STimelineMap m = rig.Map();
	const float s = rig.scale, tall = Snap(kTimelineLaneTallH * s), gap = Snap(kTimelineLaneGap * s), jh = Snap(kTimelineLaneH * s) < 1.f ? 1.f : Snap(kTimelineLaneH * s);
	const float bottom = rig.r.y1 - Snap(kTimelineLaneBottom * s);
	const SRect t = { m.x0, bottom - jh, m.x1, bottom };
	const SRect b = { m.x0, t.y0 - gap - tall, m.x1, t.y0 - gap };
	const SRect j = { m.x0, b.y0 - gap - jh, m.x1, b.y0 - gap };
	const SRect k = { m.x0, j.y0 - gap - tall, m.x1, j.y0 - gap };
	keys = k; jump = j; bot = b;
	if (throws) *throws = t;
}

// What the brief lists is drawn where it belongs: pips at their ticks in their colours, the three
// lanes with their letters inside, ruler labels, air spans, the playhead's bubble with its time,
// the work end's flag and pole, the drag's ring where the pip will land, the hot row by its node.
static void timeline_draws_what_the_brief_lists()
{
	CFakeModel model;
	model.Seek(412); model.SetWorkEnd(500);
	STlRig rig(&model);
	int jump = -1;
	for (size_t i = 0; i < rig.nodes.size(); ++i) if (rig.nodes[i].is_jump) { jump = (int)i; break; }
	CHECK(jump >= 0);
	if (jump < 0) return;
	rig.view.selected_nodes.push_back(rig.nodes[jump].node);
	rig.Idle(rig.r.x0 + 5, rig.r.y0 - 200);
	const SDrawLog& log = rig.log;
	const float pip_y = rig.PipY();
	int pips = 0;
	for (size_t i = 0; i < rig.nodes.size(); ++i)
	{
		const SNodeView& row = rig.nodes[i];
		if (!row.reached || row.tick < 0 || row.tick > 790) continue;
		CHECK(FillNear(log, row.color, PipX(rig, i), pip_y, 3));
		++pips;
	}
	CHECK(pips >= 6);
	CHECK(FillNear(log, kOnAccent, PipX(rig, (size_t)jump), pip_y, 3));             // the selected pip's dark gap
	CHECK(FillAround(log, kAccent, MakeRect(PipX(rig, (size_t)jump) - kTimelinePipRSelected, pip_y - kTimelinePipRSelected, kTimelinePipRSelected * 2, kTimelinePipRSelected * 2)));   // and its cyan ring
	SRect keys, jump_lane, bot;
	LaneRects(rig, keys, jump_lane, bot);
	CHECK(CountFills(log, WithAlpha(kCatKeys, kTimelineLaneTallAlpha), keys) >= 1);
	CHECK(CountFills(log, WithAlpha(kCatMacro, kTimelineLaneAlpha), jump_lane) >= 2);
	CHECK(CountFills(log, WithAlpha(kWorldBot, kTimelineLaneTallAlpha), bot) >= 1);
	CHECK(FindTextIn(log, "W", keys) != 0 && FindTextIn(log, "W D", keys) != 0);
	CHECK(FindTextIn(log, "W", keys) != 0 && FindTextIn(log, "W", keys)->color == Mix(kCatKeys, kWhite, kChipInkMix));   // the ink of chips and badges
	CHECK(FindTextIn(log, "R", bot) != 0);
	// The ruler's labels, the first one with its unit.
	const SRect ruler = { rig.r.x0, rig.r.y0, rig.r.x1, rig.r.y0 + kTimelineRulerH };
	int labels = 0; bool unit = false;
	for (size_t i = 0; i < log.texts.size(); ++i)
		if (TextInside(log.texts[i], ruler) && log.texts[i].text != "4.120") { ++labels; if (log.texts[i].text.find(" s") != std::string::npos) unit = true; }
	CHECK(labels >= 8 && unit);
	// Air spans: the three jumps of the demo.
	CHECK(CountFillsMeeting(log, kTimelineAir, MakeRect(rig.r.x0, rig.r.y0 + kTimelineBodyTop, Width(rig.r), 10)) >= 3);
	// The playhead's bubble with its time on the accent.
	const STextRun* bubble = FindText(log, "4.120");
	CHECK(bubble != 0);
	if (bubble)
	{
		bool on_accent = false;
		for (size_t i = 0; i < log.fills.size(); ++i) if (log.fills[i].color == kAccent && BoxInside(bubble->ink, log.fills[i].bounds)) on_accent = true;
		CHECK(on_accent && fabsf((bubble->ink.x0 + bubble->ink.x1) * 0.5f - rig.X(412)) < 4);
	}
	// The work end: the flag at the top and its pole.
	CHECK(FillNear(log, WithAlpha(kWarning, kTimelineMarkerAlpha), rig.X(500) + 5, rig.r.y0 + 7, 4));
	CHECK(CountFillsMeeting(log, WithAlpha(kWarning, kTimelinePoleAlpha), MakeRect(rig.X(500) - 1, rig.r.y0 + 60, 4, 10)) == 1);
	// The hot row by its node: a row whose node is not its place in the list.
	int other = -1;
	for (size_t i = 0; i < rig.nodes.size(); ++i) if (rig.nodes[i].reached && rig.nodes[i].node != (int)i && rig.nodes[i].tick < 790) { other = (int)i; break; }
	CHECK(other >= 0);
	if (other >= 0)
	{
		rig.Idle(PipX(rig, (size_t)other), pip_y);
		CHECK(rig.view.hot_node == rig.nodes[other].node);
	}
	// The ring of a drag stands where the pip lands: at the row's tick plus the delta, also when the
	// pip was grabbed beside its centre.
	const int timer = RowOf(rig.nodes, model.Document(), true, false);
	CHECK(timer >= 0);
	if (timer >= 0)
	{
		const float x = PipX(rig, (size_t)timer) + 4;
		rig.Idle(x, pip_y);
		SInput in = MakeInput(x, pip_y, 0); Press(in);
		rig.Frame(in);
		in = MakeInput(x + 40, pip_y, 0); Hold(in);
		const STimelineResult out = rig.Frame(in);
		CHECK(out.pip_drag);
		const float land = rig.X((float)(rig.nodes[timer].tick + out.pip_delta_ticks));
		bool ring = false;
		for (size_t i = 0; i < rig.log.fills.size(); ++i)
		{
			const SFillRun& f = rig.log.fills[i];
			if (f.color == kAccent && f.bounds.y0 < pip_y && f.bounds.y1 > pip_y && fabsf((f.bounds.x0 + f.bounds.x1) * 0.5f - land) < 1.5f) ring = true;
		}
		CHECK(ring);
		in = MakeInput(x + 40, pip_y, 0); Release(in);
		rig.Frame(in);
	}
}

// TRUE when the colour's RGB is within one step per channel of SpeedColor at some speed.
static bool OnSpeedRamp(Color c)
{
	for (int k = 0; k <= 20000; ++k)
	{
		const Color r = SpeedColor((float)k * 0.001f);
		bool same = true;
		for (int sh = 0; sh < 24 && same; sh += 8) { const int d = (int)((c >> sh) & 0xFF) - (int)((r >> sh) & 0xFF); if (d < -1 || d > 1) same = false; }
		if (same) return true;
	}
	return false;
}

// While simulating: the front left of SimulatedTo, the graph dimmed beyond it, the horizon's line
// and flag, its button on an opaque plate, the notices under the ruler.
static void timeline_draws_front_horizon_and_dimming()
{
	CSynthModel model(3000, 0);
	model.simulated_to = 2000; model.use_status = true;
	model.status.status = eStatusSimulating; model.status.horizon = eHorizonItem; model.status.tick = 2999; model.status.reason = "stalled";
	STlRig rig(&model);
	rig.view.timeline_first_tick = 1500; rig.view.timeline_ticks_visible = 1600;
	rig.Idle(rig.r.x0 + 5, rig.r.y0 - 200);
	const SDrawLog& log = rig.log;
	const float sim_x = rig.X(2000);
	int front = 0;
	for (size_t i = 0; i < log.fills.size(); ++i)
	{
		const SFillRun& f = log.fills[i];
		if ((f.color & 0xFFFFFF) == (kAccent & 0xFFFFFF) && (f.color >> 24) < 0xFF && f.bounds.x0 >= sim_x - kTimelineFrontW - 2 && f.bounds.x1 <= sim_x + 3) ++front;
	}
	CHECK(front >= 10);
	// The predicted speed line is drawn in the trail's colours (SpeedColor): opaque before
	// SimulatedTo, at kTimelineDimAlpha beyond it, in more than one colour of the ramp.
	bool dim_after = false, dim_before = false, line_before = false;
	std::vector<Color> line_colors;
	const unsigned dim_a = (unsigned)(kTimelineDimAlpha * 255.f + 0.5f);
	for (size_t i = 0; i < log.fills.size(); ++i)
	{
		const SFillRun& f = log.fills[i];
		if (f.bounds.y0 < rig.r.y0 + kTimelineGraphTop - 2 || !OnSpeedRamp(f.color)) continue;
		const unsigned a = f.color >> 24;
		if (a != 0xFF && (a < dim_a - 1 || a > dim_a + 1)) continue;
		const bool dim = a != 0xFF;
		if (dim && f.bounds.x1 > sim_x + 5) dim_after = true;
		if (dim && f.bounds.x1 < sim_x - 5) dim_before = true;
		if (!dim && f.bounds.x0 < sim_x - 5) { line_before = true; if (std::find(line_colors.begin(), line_colors.end(), f.color) == line_colors.end()) line_colors.push_back(f.color); }
	}
	CHECK(dim_after && !dim_before && line_before);
	CHECK(line_colors.size() >= 3);
	const Color fill = WithAlpha(kSpeedSlow, kTimelineGraphFill), dim_fill = WithAlpha(fill, kTimelineDimAlpha);
	CHECK(CountFillsMeeting(log, dim_fill, MakeRect(sim_x + 5, rig.r.y0, rig.r.x1 - sim_x - 5, Height(rig.r))) > 10);       // the graph's area beyond SimulatedTo, dimmed
	CHECK(CountFillsMeeting(log, dim_fill, MakeRect(rig.r.x0, rig.r.y0, sim_x - 5 - rig.r.x0, Height(rig.r))) == 0);
	CHECK(CountFillsMeeting(log, fill, MakeRect(rig.r.x0, rig.r.y0, sim_x - 5 - rig.r.x0, Height(rig.r))) > 10);
	const float hx = rig.X(2999);
	CHECK(CountFillsMeeting(log, WithAlpha(kWarning, kTimelineMarkerAlpha), MakeRect(hx - 2, rig.r.y0 + 60, 4, 10)) == 1);
	CHECK(FillNear(log, kWarning, hx - 3, rig.r.y0 + kTimelineRulerH + 2, 3));
	const STextRun* button = FindText(log, "Run live past this");
	CHECK(button != 0 && TextUnclipped(*button));
	if (button)
	{
		bool plate = false;
		for (size_t i = 0; i < log.fills.size(); ++i) if (log.fills[i].color == kMenuFill && BoxInside(button->ink, log.fills[i].bounds)) plate = true;
		CHECK(plate);
	}
	CHECK(FillNear(log, kWarning, rig.X(1994), rig.r.y0 + kTimelineRulerH + 2, 3));      // a notice (every 997th tick of the synthetic path)
}

// ---------------------------------------------------------------------------------------------
// Front-end polish 1
// ---------------------------------------------------------------------------------------------
// A jump held for one tick at the widest zoom is a mark of at least kTimelineLaneMinMarkW (scaled)
// in the jump lane, centred on the hold, at 1080 and at 720.
static void timeline_short_jump_hold_shows()
{
	CFakeModel model("[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nsave_name = t\r\n\r\n[script_event]\r\n"
	                 "yaw(0); +forward\r\nwaitPH(300); +jump\r\nwaitPH(1); -jump\r\nwaitPH(1500)\r\n");
	std::vector<STimelineSpan> jumps;
	TimelineLaneSpans(model, eLaneJump, jumps);
	CHECK(jumps.size() == 1 && jumps[0].to == jumps[0].from + 1);
	if (jumps.size() != 1) return;
	for (int size = 0; size < 2; ++size)
	{
		STlRig rig(&model);
		if (size) Resize720(rig);
		rig.view.timeline_first_tick = 0; rig.view.timeline_ticks_visible = (float)model.SampleCount() * 1.05f;
		rig.Idle(rig.r.x0 + 5, rig.r.y0 - 200);
		SRect keys, jump_lane, bot;
		LaneRects(rig, keys, jump_lane, bot);
		const SFillRun* widest = 0;
		for (size_t i = 0; i < rig.log.fills.size(); ++i)
		{
			const SFillRun& f = rig.log.fills[i];
			if (f.color == WithAlpha(kCatMacro, kTimelineLaneAlpha) && BoxInside(f.bounds, jump_lane) && (!widest || Width(f.bounds) > Width(widest->bounds))) widest = &f;
		}
		CHECK(widest != 0);
		if (!widest) continue;
		const float want = Snap(kTimelineLaneMinMarkW * rig.scale);
		const float mid = (rig.X((float)jumps[0].from) + rig.X((float)jumps[0].to)) * 0.5f;
		CHECK(Width(widest->bounds) >= want);
		CHECK(fabsf((widest->bounds.x0 + widest->bounds.x1) * 0.5f - mid) <= 1.f);       // centred on the hold
		if (g_test_fail) printf("  at scale %g: mark %g..%g, hold centre %g, want %g\n", rig.scale, widest->bounds.x0, widest->bounds.x1, mid, want);
	}
}

// Lanes whose values change every tick, and lanes held and free in turn every tick, at one tick per
// pixel: runs that touch are one rectangle, so the timeline stays under 20 000 vertices.
static void timeline_lane_rectangles_bounded()
{
	for (int variant = 0; variant < 2; ++variant)
	{
		std::string text = "[script_stats]\r\nscript_type = level\r\nlevel_name = l05_bar\r\nsave_name = t\r\n\r\n[script_event]\r\nyaw(0); +forward; tas_strafebot 1\r\n";
		for (int k = 0; k < 2200; ++k)
		{
			const bool odd = (k & 1) != 0;
			if (variant == 0) text += odd ? "waitPH(1); +moveleft; +jump; tas_strafebot_side 1\r\n" : "waitPH(1); -moveleft; -jump; tas_strafebot_side 2\r\n";
			else text += odd ? "waitPH(1); +forward; +jump; tas_strafebot 1\r\n" : "waitPH(1); -forward; -jump; tas_strafebot 0\r\n";
		}
		CFakeModel model(text);
		std::vector<STimelineSpan> keys;
		TimelineLaneSpans(model, eLaneKeys, keys);
		CHECK(keys.size() > 1000);
		STlRig rig(&model);
		rig.view.timeline_first_tick = 0; rig.view.timeline_ticks_visible = rig.Map().x1 - rig.Map().x0;
		rig.Idle(rig.r.x0 + 5, rig.r.y0 - 200);
		CheckDrawn(rig.c.Draw(), 20000, __LINE__);
		printf("  lanes changing every tick, variant %d: %u vertices\n", variant, (unsigned)rig.c.Draw().Vertices().size());
	}
}

// Cluster marks: rows closer than kTimelineClusterPx make several marks, none wider than
// kTimelineClusterMaxPx plus the pill's own room; each shows its count and a tooltip; a mark with a
// selected member has a cyan ring; a click near a mark's left end zooms in around the pointer's tick.
static void timeline_cluster_marks()
{
	CFakeModel model;
	STlRig rig(&model);
	const SNodeView model_row = rig.nodes[1];
	rig.keep_nodes = true;
	rig.nodes.clear();
	for (int i = 0; i < 120; ++i)
	{
		SNodeView v = model_row;
		v.node = i + 1; v.tick = 100 + i; v.reached = true; v.is_jump = false; v.color = kCatKeys;      // not the accent: the ring must show
		rig.nodes.push_back(v);
	}
	rig.view.timeline_first_tick = 0; rig.view.timeline_ticks_visible = 800;
	CHECK(rig.X(1) - rig.X(0) < kTimelineClusterPx);
	rig.Idle(rig.r.x0 + 5, rig.r.y0 - 200);
	const float pip_y = rig.PipY();
	int marks = 0; unsigned counted = 0;
	std::vector<SRect> pills;
	for (size_t i = 0; i < rig.log.texts.size(); ++i)
	{
		const STextRun& t = rig.log.texts[i];
		if (t.ink.y0 > pip_y || t.ink.y1 < pip_y || t.text.empty() || t.text.find_first_not_of("0123456789") != std::string::npos) continue;
		++marks; counted += (unsigned)atoi(t.text.c_str());
	}
	for (size_t i = 0; i < rig.log.fills.size(); ++i)
	{
		const SFillRun& f = rig.log.fills[i];
		if (f.color == kCatKeys && f.bounds.y0 < pip_y && f.bounds.y1 > pip_y) pills.push_back(f.bounds);
	}
	CHECK(marks >= 3);
	CHECK(counted == 120);
	bool narrow = !pills.empty();
	for (size_t i = 0; i < pills.size(); ++i) if (Width(pills[i]) > kTimelineClusterMaxPx + kTimelinePipR * 2 + 1) { narrow = false; printf("  ... a mark %g wide\n", Width(pills[i])); }
	CHECK(narrow);
	if (pills.empty()) return;
	// The tooltip of the first mark.
	const SRect first = pills[0];
	const float mx = (first.x0 + first.x1) * 0.5f;
	rig.Idle(mx, pip_y);
	CHECK(rig.c.TooltipText().find("nodes, tick 100 to") != std::string::npos);
	// A selected member: the mark's cyan ring.
	rig.view.selected_nodes.assign(1, 2);
	rig.Idle(rig.r.x0 + 5, rig.r.y0 - 200);
	CHECK(FillAround(rig.log, kAccent, first));
	// A click near its left end zooms in and keeps the pointer's tick under the pointer.
	const float px = first.x0 + 3;
	const float before = XToTick(rig.Map(), px), visible = rig.view.timeline_ticks_visible;
	rig.Idle(px, pip_y);
	SInput in = MakeInput(px, pip_y, 0); Press(in); rig.Frame(in);
	in = MakeInput(px, pip_y, 0); Release(in); rig.Frame(in);
	CHECK(rig.view.timeline_ticks_visible < visible);
	CHECK(fabsf(XToTick(rig.Map(), px) - before) < 1.f);
}

// The demo's model whose path is cut to the first `cut` samples, as the session's path is after
// TruncateFrom (a re-simulation by checkpoint, or the work range's end); cut SIZE_MAX: the whole path.
// While it is cut, the status is the one the test sets (a re-simulation: simulating).
class CCutModel : public CFakeModel {
public:
	size_t cut; EPathStatus cut_status; EHorizon cut_horizon;
	CCutModel() : cut((size_t)-1), cut_status(eStatusSimulating), cut_horizon(eHorizonNone) {}
	explicit CCutModel(const std::string& text) : CFakeModel(text), cut((size_t)-1), cut_status(eStatusSimulating), cut_horizon(eHorizonNone) {}
	virtual size_t SampleCount() const { const size_t n = CFakeModel::SampleCount(); return cut < n ? cut : n; }
	virtual size_t SimulatedTo() const { return SampleCount(); }
	virtual void Status(SStatusView& out) const
	{
		CFakeModel::Status(out);
		if (cut >= CFakeModel::SampleCount()) return;
		out.status = cut_status; out.horizon = cut_horizon; out.tick = cut ? (unsigned)(cut - 1) : 0;
	}
};

// Task 22 (G1b-I4): with the path ending at the work range's end, the flag dragged to the right asks
// for a later end (the flag's tick is not clamped to the path), and the view reaches beyond the end.
static void timeline_work_end_moves_past_a_path_cut_at_it()
{
	CCutModel model;
	model.SetWorkEnd(150);
	model.cut = 151; model.cut_status = eStatusPredictedTo; model.cut_horizon = eHorizonLimit;
	STlRig rig(&model);
	rig.view.timeline_first_tick = 0; rig.view.timeline_ticks_visible = 300;
	const float x = rig.X(150) + 4, y = rig.r.y0 + 5;
	rig.Idle(x, y);
	SInput in = MakeInput(x, y, 0); Press(in);
	rig.Frame(in);
	in = MakeInput(rig.X(250) + 4, y, 0); Hold(in);
	STimelineResult out = rig.Frame(in);
	CHECK(out.work_end_changed && out.work_end == 250);
	in = MakeInput(rig.X(250) + 4, y, 0); Release(in);
	out = rig.Frame(in);
	CHECK(out.work_end_changed && out.work_end == 250);
	if (g_test_fail) printf("  work end %u\n", out.work_end);
	// A narrower view pans past the path's end (a middle drag to the left by the panel's width).
	rig.view.timeline_first_tick = 0; rig.view.timeline_ticks_visible = 100;
	rig.Idle(rig.r.x1 - 50, rig.BodyY());
	in = MakeInput(rig.r.x1 - 50, rig.BodyY(), 0); in.pressed[2] = in.down[2] = true;
	rig.Frame(in);
	in = MakeInput(rig.r.x0 + 50, rig.BodyY(), 0); in.down[2] = true;
	rig.Frame(in);
	in = MakeInput(rig.r.x0 + 50, rig.BodyY(), 0);
	rig.Frame(in);
	CHECK(rig.view.timeline_first_tick + rig.view.timeline_ticks_visible > 151.f * 1.05f + 1.f);
	if (g_test_fail) printf("  first tick %g\n", rig.view.timeline_first_tick);
}

// Task 22 (G1b-I7): the view the user set stays through a re-simulation that cuts the path and grows
// it again, and through a frame with no path at all (a text that goes by reload).
static void timeline_view_stays_through_a_resimulation()
{
	CCutModel model;
	const size_t whole = model.SampleCount();
	CHECK(whole > 1000);
	STlRig rig(&model);
	rig.view.timeline_first_tick = 500; rig.view.timeline_ticks_visible = 200;
	rig.Idle(0, 0);
	CHECK(rig.view.timeline_first_tick == 500.f);
	const size_t cuts[4] = { 520, 450, 0, (size_t)-1 };
	for (int k = 0; k < 4; ++k)
	{
		model.cut = cuts[k];
		rig.Idle(0, 0);
		rig.Idle(0, 0);
		CHECK(rig.view.timeline_first_tick == 500.f);
		if (g_test_fail) { printf("  cut %d: first tick %g\n", (int)cuts[k], rig.view.timeline_first_tick); return; }
	}
	// A prediction that ran to the end of a shorter script lowers the view's extent to it.
	model.cut = 300; model.cut_status = eStatusPredicted; model.cut_horizon = eHorizonEnd;
	rig.Idle(0, 0);
	CHECK(rig.view.timeline_first_tick + rig.view.timeline_ticks_visible <= 300.f * 1.05f + 0.01f);
}

// ---------------------------------------------------------------------------------------------
// The throws lane (design 2026-11-27-tas-fire-zoom-prediction, 5.4)
// ---------------------------------------------------------------------------------------------
// A throw record with a flight of its own making: a point per sample from index to end_index.
static SThrowView FakeThrow(unsigned kind, const char* section, unsigned index, unsigned end_index, float force, unsigned fuse_ms)
{
	SThrowView v;
	memset(&v.t, 0, sizeof(v.t));
	v.t.kind = kind;
	strncpy(v.t.section, section, sizeof(v.t.section) - 1);
	v.t.force = force; v.t.fuse_ms = fuse_ms; v.t.index = index; v.t.object_id = 0xffff;
	for (unsigned k = index; k <= end_index; ++k) { SVec p = { (float)k * 0.01f, 1.f, 0.f }; v.f.points.push_back(p); }
	v.f.first_impact = -1; v.f.end_index = end_index; v.f.rests = true; v.f.end_pos = v.f.points.back();
	return v;
}

// The spans come from the model's throws (not the document): from the throw's sample to its end
// inclusive, value its position plus 1; none without throws. The tooltip's words.
static void timeline_throws_lane_spans_and_texts()
{
	CFakeModel model;
	std::vector<STimelineSpan> spans;
	TimelineLaneSpans(model, eLaneThrows, spans);
	CHECK(spans.empty());
	model.throws.push_back(FakeThrow(kThrowGrenade, "grenade_f1", 100, 350, 25.f, 2500));
	model.throws.push_back(FakeThrow(kThrowBolt, "bolt", 300, 371, 20.f, 30000));
	TimelineLaneSpans(model, eLaneThrows, spans);
	CHECK(spans.size() == 2);
	if (spans.size() == 2)
	{
		CHECK(spans[0].from == 100 && spans[0].to == 351 && spans[0].value == 1u && !spans[0].ambient);
		CHECK(spans[1].from == 300 && spans[1].to == 372 && spans[1].value == 2u);      // overlapping the grenade's fuse
	}
	std::string t;
	TimelineThrowText(model.throws[0], t);
	CHECK(t == "grenade_f1 thrown at tick 100 (force 25.0) \xC2\xB7 explodes at tick 350 \xC2\xB7 fuse 2.5 s");
	TimelineThrowText(model.throws[1], t);
	CHECK(t == "bolt thrown at tick 300 \xC2\xB7 lands at tick 371");
	// A bolt that never rests is removed when its lifetime ends, in the air or sliding on a slope, so the
	// text names the lifetime, not a place; a grenade explodes either way.
	SThrowView air = model.throws[1]; air.f.rests = false;
	TimelineThrowText(air, t);
	CHECK(t == "bolt thrown at tick 300 \xC2\xB7 removed at tick 371 (lifetime)");
	CHECK(t.find("in the air") == std::string::npos);
	SThrowView g = model.throws[0]; g.f.rests = false;
	TimelineThrowText(g, t);
	CHECK(t == "grenade_f1 thrown at tick 100 (force 25.0) \xC2\xB7 explodes at tick 350 \xC2\xB7 fuse 2.5 s");
	// A flight the run's end cut names no end tick (design 2026-11-27-tas-physics-prediction, 6.2).
	SThrowView cut_bolt = model.throws[1]; cut_bolt.f.rests = false; cut_bolt.f.cut = true;
	TimelineThrowText(cut_bolt, t);
	CHECK(t == "bolt thrown at tick 300 \xC2\xB7 in flight at the prediction's end");
	SThrowView cut_nade = model.throws[0]; cut_nade.f.rests = false; cut_nade.f.cut = true;
	TimelineThrowText(cut_nade, t);
	CHECK(t == "grenade_f1 thrown at tick 100 (force 25.0) \xC2\xB7 in flight at the prediction's end \xC2\xB7 fuse 2.5 s");
	TimelineSpanText(eLaneThrows, 1, t); CHECK(t.empty());                           // no text in the lane
}

// The lane is drawn under the strafebot lane, kTimelineLaneH high, in the throws' colours, at 1080 and at
// 720; its height comes from the speed graph (the lanes and the lead lane above them move up by it); the
// panel's lanes and TimelineLeadRect come from TimelineLaneRects; the pointer over a span shows its tooltip.
static void timeline_throws_lane_drawn_with_a_tooltip()
{
	CFakeModel model;
	model.throws.push_back(FakeThrow(kThrowGrenade, "grenade_f1", 100, 350, 25.f, 2500));
	model.throws.push_back(FakeThrow(kThrowBolt, "bolt", 500, 560, 20.f, 30000));
	for (int size = 0; size < 2; ++size)
	{
		STlRig rig(&model);
		if (size) Resize720(rig);
		rig.view.timeline_first_tick = 0; rig.view.timeline_ticks_visible = 800;
		SRect keys, jump, bot, throws;
		LaneRects(rig, keys, jump, bot, &throws);
		SRect helper[eLaneCount];
		TimelineLaneRects(rig.r, rig.scale, rig.view, helper);
		CHECK(same(helper[eLaneKeys], keys.x0, keys.y0, keys.x1, keys.y1) && same(helper[eLaneJump], jump.x0, jump.y0, jump.x1, jump.y1));
		CHECK(same(helper[eLaneStrafebot], bot.x0, bot.y0, bot.x1, bot.y1) && same(helper[eLaneThrows], throws.x0, throws.y0, throws.x1, throws.y1));
		// Order from the bottom: throws, strafebot, jump, keys; the throws lane as thin as the jump lane.
		CHECK(throws.y0 > bot.y1 && bot.y0 > jump.y1 && jump.y0 > keys.y1 && Height(throws) == Height(jump));
		CHECK(throws.y1 == rig.r.y1 - Snap(kTimelineLaneBottom * rig.scale));
		// The lead lane stands kStatsLeadGap above the keys lane, which the throws lane pushed up by its height and a gap.
		const SRect lead = TimelineLeadRect(rig.r, rig.scale, rig.view);
		CHECK(lead.y1 == keys.y0 - Snap(kStatsLeadGap * rig.scale) && Height(lead) == Snap(kStatsLeadH * rig.scale));
		const float s = rig.scale;
		const float jh = Snap(kTimelineLaneH * s) < 1.f ? 1.f : Snap(kTimelineLaneH * s);
		CHECK(keys.y0 == rig.r.y1 - Snap(kTimelineLaneBottom * s) - Snap(kTimelineLaneTallH * s) * 2 - jh * 2 - Snap(kTimelineLaneGap * s) * 3);
		rig.Idle(rig.r.x0 + 5, rig.r.y0 - 200);
		const SFillRun* grenade = 0; const SFillRun* bolt = 0;
		for (size_t i = 0; i < rig.log.fills.size(); ++i)
		{
			const SFillRun& f = rig.log.fills[i];
			if (!BoxInside(f.bounds, throws)) continue;
			if (f.color == WithAlpha(kWorldGrenade, kTimelineLaneAlpha)) grenade = &f;
			if (f.color == WithAlpha(kWorldBolt, kTimelineLaneAlpha)) bolt = &f;
		}
		CHECK(grenade != 0 && bolt != 0);
		if (grenade) CHECK(fabsf(grenade->bounds.x0 - floorf(rig.X(100))) <= 1 && fabsf(grenade->bounds.x1 - ceilf(rig.X(351))) <= 1);
		if (bolt) CHECK(fabsf(bolt->bounds.x0 - floorf(rig.X(500))) <= 1 && fabsf(bolt->bounds.x1 - ceilf(rig.X(561))) <= 1);
		// Nothing of the other lanes' colours in it.
		CHECK(CountFills(rig.log, WithAlpha(kWorldBot, kTimelineLaneTallAlpha), throws) == 0);
		const float y = (throws.y0 + throws.y1) * 0.5f;
		rig.Idle(rig.X(200), y);
		rig.Idle(rig.X(200), y);
		CHECK(rig.c.TooltipText() == "grenade_f1 thrown at tick 100 (force 25.0) \xB7 explodes at tick 350 \xB7 fuse 2.5 s");
		rig.Idle(rig.X(530), y);
		rig.Idle(rig.X(530), y);
		CHECK(rig.c.TooltipText() == "bolt thrown at tick 500 \xB7 lands at tick 560");
		if (g_test_fail) printf("  at scale %g: tooltip \"%s\"\n", rig.scale, rig.c.TooltipText().c_str());
	}
}

// Task 22 (G1b-I8): the strafebot lane shows the state the script runs with: for a script without
// strafebot tokens, the ambient state (the console's), marked as such.
static void timeline_strafebot_lane_takes_the_ambient_state()
{
	const std::string text = "[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\nyaw(0); +forward\r\n"
		"waitPH(60); +moveright; +jump; airborne(); -jump; ground(); waitPH(4)\r\nwaitPH(50); -forward\r\n";
	CFakeModel model(text);
	std::vector<STimelineSpan> bots;
	TimelineLaneSpans(model, eLaneStrafebot, bots);                     // ambient 1: on, auto
	CHECK(bots.size() == 1 && bots[0].from == 0 && bots[0].to == (unsigned)model.SampleCount() && bots[0].value == 1u && bots[0].ambient);
	model.SetAmbientStrafebot(1 + 2 * 2);                                // on, right
	TimelineLaneSpans(model, eLaneStrafebot, bots);
	CHECK(bots.size() == 1 && bots[0].from == 0 && bots[0].value == 3u && bots[0].ambient);
	model.SetAmbientStrafebot(0);                                        // off
	TimelineLaneSpans(model, eLaneStrafebot, bots);
	CHECK(bots.empty());
	model.SetAmbientStrafebot(-1);                                       // unknown
	TimelineLaneSpans(model, eLaneStrafebot, bots);
	CHECK(bots.empty());
	// A token decides where it stands: no "ambient" there.
	CFakeModel tokens(std::string("[script_stats]\r\nscript_type = extended\r\n\r\n[script_event]\r\ntas_strafebot 1; tas_strafebot_side 1; yaw(0); +forward\r\nwaitPH(60)\r\n"));
	tokens.SetAmbientStrafebot(0);
	TimelineLaneSpans(tokens, eLaneStrafebot, bots);
	CHECK(bots.size() == 1 && bots[0].value == 2u && !bots[0].ambient);
	// The panel's cache follows the ambient state: the lane is drawn again when it changes.
	CFakeModel drawn(text);
	STlRig rig(&drawn);
	rig.view.timeline_first_tick = 0; rig.view.timeline_ticks_visible = 200;
	SRect lane_keys, lane_jump, lane_bot;
	LaneRects(rig, lane_keys, lane_jump, lane_bot);
	rig.Idle(rig.X(100), (lane_bot.y0 + lane_bot.y1) * 0.5f);
	rig.Idle(rig.X(100), (lane_bot.y0 + lane_bot.y1) * 0.5f);
	CHECK(rig.c.TooltipText().find("ambient") != std::string::npos);
	drawn.SetAmbientStrafebot(0);
	rig.Idle(rig.X(100), (lane_bot.y0 + lane_bot.y1) * 0.5f);
	rig.Idle(rig.X(100), (lane_bot.y0 + lane_bot.y1) * 0.5f);
	CHECK(rig.c.TooltipText().find("strafebot") == std::string::npos);
}

// A notice mark that stands on a node's tick: in the mark's own band its reason is the tooltip, not the pip's; below
// the band, over the pip, the pip's tooltip shows.
static void timeline_notice_reason_wins_over_the_pip_in_its_band()
{
	// A path length of its own: the panel's cache is keyed by the revision and the length, and a model of the demo script
	// would meet the cache of an earlier test.
	const std::string script = FakeDemoScript() + "waitPH(371)\r\n";
	CFakeModel model(script);
	STlRig probe(&model);
	const int tick = probe.nodes[3].tick;
	model.notice_at.clear();
	model.notice_at.push_back(std::make_pair((unsigned)tick, kNoticeItemNotRun));
	model.Load(script);
	STlRig rig(&model);
	FocusOn(rig, tick);
	const float x = rig.X((float)tick);                      // the mark's x; the first pip of the tick stands on it
	rig.Idle(x + 1, rig.PipY());
	CHECK(rig.c.TooltipText().find("  tick ") != std::string::npos);                         // the pip, below the band
	// inside the band (5 + reach) and the pip's hit area (top at pip y - 6 - 4)
	const float band_y = rig.r.y0 + kTimelineRulerH + 4;
	rig.Idle(x + kTimelineNoticeW * 0.5f, band_y);
	rig.Idle(x + kTimelineNoticeW * 0.5f, band_y);
	CHECK(!rig.c.TooltipText().empty() && rig.c.TooltipText().find("  tick ") == std::string::npos);   // the reason in the band
}

int main()
{
	MakeFakeAtlas(g_atlas);
	run("timeline_work_end_moves_past_a_path_cut_at_it", timeline_work_end_moves_past_a_path_cut_at_it);
	run("timeline_view_stays_through_a_resimulation", timeline_view_stays_through_a_resimulation);
	run("timeline_strafebot_lane_takes_the_ambient_state", timeline_strafebot_lane_takes_the_ambient_state);
	run("timeline_notice_reason_wins_over_the_pip_in_its_band", timeline_notice_reason_wins_over_the_pip_in_its_band);
	run("timeline_click_seeks", timeline_click_seeks);
	run("timeline_hover_reports_the_tick", timeline_hover_reports_the_tick);
	run("timeline_place_tick_is_not_clamped_to_the_path", timeline_place_tick_is_not_clamped_to_the_path);
	run("timeline_wheel_zooms_around_the_pointer", timeline_wheel_zooms_around_the_pointer);
	run("timeline_middle_drag_pans", timeline_middle_drag_pans);
	run("timeline_pip_drag_reports_delta", timeline_pip_drag_reports_delta);
	run("timeline_pip_click_reports_the_node", timeline_pip_click_reports_the_node);
	run("timeline_read_only_pip_is_not_dragged", timeline_read_only_pip_is_not_dragged);
	run("timeline_gate_and_jump_pips_are_not_dragged", timeline_gate_and_jump_pips_are_not_dragged);
	run("timeline_unreached_row_has_no_pip", timeline_unreached_row_has_no_pip);
	run("timeline_pips_set_the_hot_node", timeline_pips_set_the_hot_node);
	run("timeline_work_end_flag_drags_and_double_click_removes", timeline_work_end_flag_drags_and_double_click_removes);
	run("timeline_advance_button_only_for_an_item_horizon", timeline_advance_button_only_for_an_item_horizon);
	run("timeline_horizon_marker_has_a_tooltip", timeline_horizon_marker_has_a_tooltip);
	run("timeline_epoch_marker", timeline_epoch_marker);
	run("timeline_epoch_marker_on_ruler_and_lanes", timeline_epoch_marker_on_ruler_and_lanes);
	run("timeline_lanes_from_node_states", timeline_lanes_from_node_states);
	run("timeline_lane_texts", timeline_lane_texts);
	run("timeline_throws_lane_spans_and_texts", timeline_throws_lane_spans_and_texts);
	run("timeline_throws_lane_drawn_with_a_tooltip", timeline_throws_lane_drawn_with_a_tooltip);
	run("timeline_empty_and_huge", timeline_empty_and_huge);
	run("timeline_draws_front_horizon_and_live_line", timeline_draws_front_horizon_and_live_line);
	run("timeline_pip_drag_survives_undrawn_frames", timeline_pip_drag_survives_undrawn_frames);
	run("timeline_work_end_drag_survives_leaving_the_view", timeline_work_end_drag_survives_leaving_the_view);
	run("timeline_bounded_for_any_input", timeline_bounded_for_any_input);
	run("timeline_texts_are_never_clipped", timeline_texts_are_never_clipped);
	run("timeline_draws_what_the_brief_lists", timeline_draws_what_the_brief_lists);
	run("timeline_draws_front_horizon_and_dimming", timeline_draws_front_horizon_and_dimming);
	run("timeline_short_jump_hold_shows", timeline_short_jump_hold_shows);
	run("timeline_lane_rectangles_bounded", timeline_lane_rectangles_bounded);
	run("timeline_cluster_marks", timeline_cluster_marks);
	return finish();
}
