// Standalone unit test of the TAS editor's statistics drawer, the comparison and the lead lane of
// the timeline (plan 3 Task 2; not part of any vcxproj). Build:
//   build_test.bat tas_statspanel_test      (writes intermediate\tas_tests_bin\tas_statspanel_test.exe)
// Every test drives a context with synthetic input over the fake atlas of tas_test_util.h (or the
// real one where it says so) and the fake model of tas_fake_model.h, and reads what was drawn from
// the draw log. The last line of a passing run is "all ok".
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <string>
#include <vector>
#include "../TASScriptGrammar.h"
#include "core/TasEdDocument.inl"
#include "core/TasEdPath.inl"
#include "core/TasEdNodeView.inl"
#include "core/TasEdViewState.inl"
#include "core/TasEdTimelineMath.inl"
#include "core/TasEdGeometry.inl"
#include "core/TasEdStats.inl"
#include "ui/TasUiDraw.inl"
#include "ui/TasUiContext.inl"
#include "ui/TasUiWidgets.inl"
#include "ui/TasEdLayout.inl"
#include "core/TasEdProjectile.inl"
#include "ui/TasEdTimeline.inl"
#include "ui/TasEdStatsPanel.inl"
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

static std::string Format(const char* format, double value)
{
	char text[64];
	snprintf(text, sizeof(text), format, value);
	return text;
}

static bool Overlap(const SRect& a, const SRect& b)
{
	if (Width(a) <= 0 || Height(a) <= 0 || Width(b) <= 0 || Height(b) <= 0) return false;
	return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1;
}

// A model whose predicted path touches a level changer from finish_tick on, and whose live run (when
// live_finish_tick >= 0) met it on that tick and ended there, as in the game: the live samples carry no
// changer notice, the status names the tick (SStatusView::live_changer_tick; fix round 1 of Task 20).
class CFinishModel : public CFakeModel {
public:
	CPath predicted, live; EVerifyStatus verify; int live_finish;
	CFinishModel(int finish_tick, int live_finish_tick) : verify(live_finish_tick >= 0 ? eVerifyVerified : eVerifyNever), live_finish(live_finish_tick)
	{
		for (size_t i = 0; i < CFakeModel::SampleCount(); ++i)
		{
			SSample s = CFakeModel::Sample(i);
			if (finish_tick >= 0 && (int)i >= finish_tick) s.notices |= kNoticeLevelChanger;
			predicted.Push(s);
			s.notices = 0;
			if (live_finish_tick >= 0 && (int)i <= live_finish_tick) live.Push(s);
		}
	}
	virtual const SSample& Sample(size_t tick) const { return predicted.At(tick); }
	virtual size_t LiveSampleCount() const { return live.Size(); }
	virtual const SSample& LiveSample(size_t tick) const { return live.At(tick); }
	virtual void Status(SStatusView& out) const { CFakeModel::Status(out); out.verify = verify; out.live_changer_tick = live_finish; }
};

// A model whose path is long and grows by Grow (the samples appended, every growth a new path
// revision, as the engine's model promises); Sample counts its reads in samples_read. Its program
// finishes on tick finish (-1, the default: it has not finished).
class CGrowModel : public CFakeModel {
public:
	CPath full; size_t count; unsigned revision; int finish;
	virtual int FinishTick() const { return finish; }
	CGrowModel(size_t total) : count(0), revision(100), finish(-1)
	{
		SSample s = CFakeModel::Sample(0);
		for (size_t i = 0; i < total; ++i)
		{
			s.tick = i; s.steps = i; s.time_ms = (unsigned)(i * 10);
			s.pos[0] = 0.05f * (float)i; s.pos[1] = 0; s.pos[2] = 3.f * sinf((float)i * 0.001f);
			s.vel[0] = 5; s.vel[1] = 0; s.vel[2] = 0; s.airborne = (i % 400) > 300 ? 1 : 0; s.notices = 0;
			full.Push(s);
		}
		samples_read = 0;
	}
	void Grow(size_t n) { count = count + n < full.Size() ? count + n : full.Size(); ++revision; }
	virtual size_t SampleCount() const { return count; }
	virtual const SSample& Sample(size_t tick) const { ++samples_read; return full.At(tick); }
	virtual size_t SimulatedTo() const { return count; }
	virtual unsigned PathRevision() const { return revision; }
};

// One frame of the drawer (and, when timeline is given, of the timeline) at the size of in.
struct SStatsFrame {
	CContext ctx; SViewState view; std::vector<SNodeView> rows; SDrawLog log; SPanelRects rects;
	SStatsFrame() { DefaultViewState(view); view.show_stats = true; }
	void Run(IEditorModel& model, SInput in, const SAtlas* atlas, bool timeline = false)
	{
		log = SDrawLog();
		ctx.Draw().SetLog(&log);
		LayoutPanels(in.screen_w, in.screen_h, in.scale, view, !view.selected_nodes.empty(), rects);
		ctx.BeginFrame(in, atlas);
		BuildNodeViews(model, rows);
		SFrameContext f = { &ctx, &model, &view, &rows };
		UpdateComparison(f);
		if (timeline) { STimelineResult t; TimelinePanel(f, rects.timeline, t); }
		StatsPanel(f, rects.stats);
		ctx.EndFrame();
		ctx.Draw().SetLog(0);
	}
};

static SInput Away(double time) { return MakeInput(1900, 20, time); }

static SInput SizedInput(float x, float y, double time, float w, float h, float ui_scale)
{
	SInput in = MakeInput(x, y, time);
	in.screen_w = w; in.screen_h = h; in.scale = DrawScale(h, ui_scale);
	return in;
}

// Adds split_1 across the path where the actor is on the tick.
static void AddSplit(CFakeModel& model, int tick)
{
	const SSample& s = model.Sample((size_t)tick);
	char text[160];
	snprintf(text, sizeof(text), "split_1=zone(%.3f, %.3f, %.3f | 0.3, 1, 0.3, 0, 0)", s.pos[0], s.pos[1] + 0.9f, s.pos[2]);
	std::string error;
	const bool ok = model.Apply(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, text), &error);
	CHECK(ok);
	if (!ok) printf("  split: %s\n", error.c_str());
}

// ---------------------------------------------------------------------------------------------
// Summary
// ---------------------------------------------------------------------------------------------
static void stats_summary_rows()
{
	ResetPanelState();
	// Predicted finish on tick 500, no live run: "about"; with a live run that finished on 480: no "about".
	for (int pass = 0; pass < 2; ++pass)
	{
		CFinishModel model(500, pass == 0 ? -1 : 480);
		CPath path;
		for (size_t i = 0; i < model.SampleCount(); ++i) path.Push(model.Sample(i));
		SSummary sum, run;
		ComputeSummary(path, 0.01f, sum);
		ComputeSummaryTo(path, (size_t)model.FinishTick() + 1, 0.01f, run);       // the run's numbers end at the program's finish (Task 22)
		SStatsFrame fr;
		PanelState().st_tab = eStatsSummary;
		fr.Run(model, Away(1), &g_atlas);
		fr.Run(model, Away(2), &g_atlas);
		const SRect& r = fr.rects.stats;
		CHECK(Width(r) > 0);
		const char* captions[] = { "Time to end", "Level changer", "Path length", "Jumps", "Average speed", "Top speed", "Air time" };
		for (int k = 0; k < 7; ++k)
		{
			const STextRun* t = FindText(fr.log, captions[k]);
			CHECK(t != 0);
			if (!t) printf("  no caption %s\n", captions[k]);
			else CHECK(TextInside(*t, r));
		}
		// Time to end is the model's finish (Task 17 of plan 2), not the path's length with its tail.
		CHECK(model.FinishTick() > 0 && model.FinishTick() < (int)sum.ticks - 1);
		const std::string values[] = { Format("%.2f s", model.FinishTick() * 0.01), Format("%.3f m", run.path_length), Format("%.0f", (double)run.jumps),
		                               Format("%.3f m/s", run.average_speed), Format("%.3f m/s", run.top_speed), Format("%.2f s", run.air_seconds),
		                               pass == 0 ? Format("about %.2f s", 5.0) : Format("%.2f s", 4.8) };
		for (int k = 0; k < 7; ++k)
		{
			const STextRun* t = FindText(fr.log, values[k].c_str());
			CHECK(t != 0);
			if (!t) printf("  no value %s\n", values[k].c_str());
			else { CHECK(TextInside(*t, r)); CHECK(t->font == eFontBig); }
		}
		CHECK(FindText(fr.log, Format("%.0f ticks", (double)model.FinishTick()).c_str()) != 0);
	}
	// No contact at all: the changer is not reached.
	{
		CFakeModel model;
		SStatsFrame fr;
		PanelState().st_tab = eStatsSummary;
		fr.Run(model, Away(1), &g_atlas);
		CHECK(FindText(fr.log, "not reached") != 0);
	}
}

// ---------------------------------------------------------------------------------------------
// Jumps and nodes
// ---------------------------------------------------------------------------------------------
static void Click(SStatsFrame& fr, IEditorModel& model, float x, float y, double& time)
{
	SInput in = MakeInput(x, y, time += 0.1); fr.Run(model, in, &g_atlas);
	in = MakeInput(x, y, time += 0.1); Press(in); fr.Run(model, in, &g_atlas);
	in = MakeInput(x, y, time += 0.1); Release(in); fr.Run(model, in, &g_atlas);
	in = MakeInput(x, y, time += 0.1); fr.Run(model, in, &g_atlas);
}

static void jump_row_click_selects_and_seeks()
{
	ResetPanelState();
	CFakeModel model;
	SStatsFrame fr;
	PanelState().st_tab = eStatsJumps;
	double time = 1;
	fr.Run(model, Away(time), &g_atlas);
	std::vector<int> jump_rows;
	for (size_t i = 0; i < fr.rows.size(); ++i) if (fr.rows[i].is_jump) jump_rows.push_back((int)i);
	CHECK(jump_rows.size() == 3);
	const SPanelState& st = PanelState();
	CHECK(st.st_row_nodes.size() == jump_rows.size());
	if (st.st_row_nodes.size() != jump_rows.size() || jump_rows.size() < 2) return;
	for (size_t k = 0; k < jump_rows.size(); ++k) CHECK(st.st_row_nodes[k] == fr.rows[jump_rows[k]].node);
	CHECK(FindText(fr.log, "Strafe jump") != 0);
	// Take-off speeds and lengths of the jumps the statistics find.
	CPath path;
	for (size_t i = 0; i < model.SampleCount(); ++i) path.Push(model.Sample(i));
	std::vector<SJumpStats> jumps;
	ComputeJumps(path, 0.01f, jumps);
	CHECK(jumps.size() == 3);
	// The first jump row: take-off tick, length, air time and peak speed of the first jump, on the row's line.
	const STextRun* first_row = 0;          // the row's title (body font), not the column's header
	for (size_t i = 0; i < fr.log.texts.size() && !first_row; ++i) if (fr.log.texts[i].text == fr.rows[jump_rows[0]].title && fr.log.texts[i].font == eFontBody) first_row = &fr.log.texts[i];
	CHECK(first_row != 0);
	if (!jumps.empty() && first_row)
	{
		const std::string want[4] = { Format("%.0f", (double)jumps[0].takeoff_tick), Format("%.3f", jumps[0].length), Format("%.2f", jumps[0].air_seconds), Format("%.3f", jumps[0].peak_speed) };
		for (int w = 0; w < 4; ++w)
		{
			bool found = false;
			for (size_t i = 0; i < fr.log.texts.size(); ++i) if (fr.log.texts[i].text == want[w] && fabsf(fr.log.texts[i].y - first_row->y) < 3) found = true;
			CHECK(found);
			if (!found) printf("  jump row lacks %s\n", want[w].c_str());		}
	}
	CHECK(FindText(fr.log, "Peak m/s") != 0);
	const SRect row = st.st_row_rects[1];
	CHECK(BoxInside(row, fr.rects.stats));
	const SNodeView target = fr.rows[jump_rows[1]];
	model.Seek(0);
	Click(fr, model, (row.x0 + row.x1) * 0.5f, (row.y0 + row.y1) * 0.5f, time);
	CHECK(fr.view.selected_nodes.size() == 1 && fr.view.selected_nodes[0] == target.node);
	CHECK((int)model.Playhead() == target.tick);

	// The Nodes table: one row per row of BuildNodeViews; a click on the third selects and seeks too.
	PanelState().st_tab = eStatsNodes;
	fr.Run(model, Away(time += 0.1), &g_atlas);
	CHECK(st.st_row_nodes.size() == fr.rows.size());
	CHECK(FindText(fr.log, "Position") != 0);
	if (st.st_row_nodes.size() < 3) return;
	{
		std::vector<int> pticks;
		for (size_t i = 0; i < fr.rows.size(); ++i) pticks.push_back(fr.rows[i].tick);
		CPath ppath;
		for (size_t i = 0; i < model.SampleCount(); ++i) ppath.Push(model.Sample(i));
		std::vector<SNodeStats> pstats;
		ComputeNodeStats(ppath, pticks, 0.01f, pstats);
		CHECK(pstats.size() >= 3);
		if (pstats.size() >= 3) CHECK(FindText(fr.log, (Format("%.3f", pstats[2].position[0]) + "  " + Format("%.3f", pstats[2].position[1]) + "  " + Format("%.3f", pstats[2].position[2])).c_str()) != 0);
	}
	const SRect node_row = st.st_row_rects[2];
	model.Seek(0);
	Click(fr, model, (node_row.x0 + node_row.x1) * 0.5f, (node_row.y0 + node_row.y1) * 0.5f, time);
	CHECK(fr.view.selected_nodes.size() == 1 && fr.view.selected_nodes[0] == fr.rows[2].node);
	CHECK((int)model.Playhead() == fr.rows[2].tick);
}

// ---------------------------------------------------------------------------------------------
// Compare
// ---------------------------------------------------------------------------------------------
static void compare_table_colours()
{
	// b 5 % faster: this path is behind at the split and at the end (red, "+"); b 5 % slower: ahead (green, "-").
	for (int pass = 0; pass < 2; ++pass)
	{
		ResetPanelState();
		CFakeModel model;
		AddSplit(model, 300);
		model.compare_factor = pass == 0 ? 1.05f : 0.95f;
		CHECK(model.CompareLoad("bar_route_b", 0));
		SStatsFrame fr;
		PanelState().st_tab = eStatsCompare;
		fr.Run(model, Away(1), &g_atlas);
		fr.Run(model, Away(2), &g_atlas);
		CHECK(ComparisonShown());
		const Color expected = pass == 0 ? kStatsBehind : kStatsAhead;
		const Color other = pass == 0 ? kStatsAhead : kStatsBehind;
		const STextRun* split = FindText(fr.log, "Split 1");
		const STextRun* end = FindText(fr.log, "End");
		CHECK(split != 0 && end != 0);
		// The differences: texts with a sign, in the expected colour, right edges on one line, on a tint.
		std::vector<const STextRun*> deltas;
		for (size_t i = 0; i < fr.log.texts.size(); ++i)
		{
			const STextRun& t = fr.log.texts[i];
			if ((t.text[0] == '+' || t.text[0] == '-') && t.text.find('.') != std::string::npos) deltas.push_back(&t);
		}
		CHECK(deltas.size() == 2);
		for (size_t k = 0; k < deltas.size(); ++k)
		{
			CHECK(deltas[k]->color == expected);
			CHECK(deltas[k]->text[0] == (pass == 0 ? '+' : '-'));
			CHECK(TextInside(*deltas[k], fr.rects.stats));
			CHECK(fabsf((deltas[k]->x + deltas[k]->w) - (deltas[0]->x + deltas[0]->w)) < 0.01f);
		}
		CHECK(CountFills(fr.log, WithAlpha(expected, kStatsDeltaTint), fr.rects.stats) == 2);
		CHECK(CountFills(fr.log, WithAlpha(other, kStatsDeltaTint), fr.rects.stats) == 0);
		// The times of both paths: right-aligned with two decimals, so their decimal points line up.
		if (split && end)
		{
			const STextRun* times[2] = { 0, 0 };
			for (size_t i = 0; i < fr.log.texts.size(); ++i)
			{
				const STextRun& t = fr.log.texts[i];
				if (t.y == split->y && t.text.find(" s") == std::string::npos && t.text.find('.') == t.text.size() - 3 && t.text[0] != '+' && t.text[0] != '-') { if (!times[0]) times[0] = &t; }
				if (t.y == end->y && t.text.find('.') == t.text.size() - 3 && t.text[0] != '+' && t.text[0] != '-') { if (!times[1]) times[1] = &t; }
			}
			CHECK(times[0] && times[1]);
			if (times[0] && times[1]) CHECK(fabsf((times[0]->x + times[0]->w) - (times[1]->x + times[1]->w)) < 0.01f);
		}
	}
}

static void compare_different_starts_shows_sentence()
{
	ResetPanelState();
	CFakeModel model;
	AddSplit(model, 300);
	CHECK(model.CompareLoad("bar_route_c", 0));
	SStatsFrame fr;
	PanelState().st_tab = eStatsCompare;
	fr.Run(model, Away(1), &g_atlas, true);
	fr.Run(model, Away(2), &g_atlas, true);
	const STextRun* t = FindText(fr.log, "These two paths start from different states");
	CHECK(t != 0);
	if (t) CHECK(TextInside(*t, fr.rects.stats) || TextUnclipped(*t));
	CHECK(FindText(fr.log, "Split 1") == 0);
	CHECK(FindText(fr.log, "End") == 0);
	CHECK(!ComparisonShown());
	CHECK(PanelState().cmp_lead.empty());
	const SRect all = MakeRect(0, 0, 1920, 1080);
	CHECK(CountFills(fr.log, WithAlpha(kStatsAhead, kStatsDeltaTint), all) == 0 && CountFills(fr.log, WithAlpha(kStatsBehind, kStatsDeltaTint), all) == 0);
	CHECK(CountFills(fr.log, WithAlpha(kStatsAhead, kStatsLeadAlpha), all) == 0 && CountFills(fr.log, WithAlpha(kStatsBehind, kStatsLeadAlpha), all) == 0);
	// Loading the project with the same start brings the table and the lead back.
	CHECK(model.CompareLoad("bar_route_b", 0));
	fr.Run(model, Away(3), &g_atlas, true);
	CHECK(ComparisonShown());
	CHECK(FindText(fr.log, "These two paths start from different states") == 0);
	CHECK(FindText(fr.log, "End") != 0);
}

// ---------------------------------------------------------------------------------------------
// The lead lane
// ---------------------------------------------------------------------------------------------
static void lead_lane_points_fit_rect()
{
	const float sizes[4][2] = { { 1920, 1080 }, { 1280, 720 }, { 800, 600 }, { 2560, 1440 } };
	const float ui_scales[3] = { 0.5f, 1.f, 2.f };
	for (int s = 0; s < 4; ++s)
		for (int u = 0; u < 3; ++u)
		{
			ResetPanelState();
			CFakeModel model;
			CHECK(model.CompareLoad("bar_route_b", 0));
			SStatsFrame fr;
			fr.view.timeline_ticks_visible = (float)model.SampleCount();     // the whole path
			const float w = sizes[s][0], h = sizes[s][1];
			fr.Run(model, SizedInput(1, 1, 1, w, h, ui_scales[u]), &g_atlas, true);
			const float scale = DrawScale(h, ui_scales[u]);
			const SRect lane = TimelineLeadRect(fr.rects.timeline, scale, fr.view);
			CHECK(BoxInside(lane, fr.rects.timeline));
			CHECK(Height(lane) >= 2);
			// The lane lies above the keys lane: below it there are the four lanes and their gaps.
			CHECK(lane.y1 <= fr.rects.timeline.y1 - Snap(kTimelineLaneTallH * scale) * 2 - Snap(kTimelineLaneH * scale) * 2);
			SRect lanes[eLaneCount];
			TimelineLaneRects(fr.rects.timeline, scale, fr.view, lanes);
			CHECK(lane.y1 + Snap(kStatsLeadGap * scale) == lanes[eLaneKeys].y0);
			int inside = 0, outside = 0;
			const Color colors[2] = { WithAlpha(kStatsAhead, kStatsLeadAlpha), WithAlpha(kStatsBehind, kStatsLeadAlpha) };
			for (size_t i = 0; i < fr.log.fills.size(); ++i)
			{
				const SFillRun& run = fr.log.fills[i];
				if (run.color != colors[0] && run.color != colors[1]) continue;
				if (BoxInside(run.bounds, lane)) ++inside; else ++outside;
			}
			CHECK(inside > 0);
			CHECK(outside == 0);
			CHECK(CountFills(fr.log, colors[1], lane) > 0);              // b is faster: this path falls behind
			if (inside == 0 || outside) printf("  %gx%g ui %g: %d inside, %d outside\n", w, h, ui_scales[u], inside, outside);
			CHECK(PanelState().cmp_lead.size() == model.SampleCount());
		}
}

// ---------------------------------------------------------------------------------------------
// Layout and text at every size
// ---------------------------------------------------------------------------------------------
static void stats_layout_never_overlaps()
{
	const float sizes[4][2] = { { 1920, 1080 }, { 1280, 720 }, { 800, 600 }, { 2560, 1440 } };
	const float ui_scales[3] = { 0.5f, 1.f, 2.f };
	for (int mask = 0; mask < 8; ++mask)
		for (int s = 0; s < 4; ++s)
			for (int u = 0; u < 3; ++u)
			{
				SViewState view; DefaultViewState(view);
				view.show_stats = true;
				view.show_outline = (mask & 1) != 0; view.show_palette = (mask & 2) != 0;
				const bool selected = (mask & 4) != 0;
				const float w = sizes[s][0], h = sizes[s][1];
				SPanelRects r;
				LayoutPanels(w, h, DrawScale(h, ui_scales[u]), view, selected, r);
				const SRect* panels[7] = { &r.top_bar, &r.outline, &r.inspector, &r.palette, &r.timeline, &r.stats, &r.world };
				for (int a = 0; a < 7; ++a)
				{
					CHECK(panels[a]->x0 >= 0 && panels[a]->y0 >= 0 && panels[a]->x1 <= w && panels[a]->y1 <= h);
					for (int b = a + 1; b < 7; ++b) CHECK(!Overlap(*panels[a], *panels[b]));
				}
				CHECK(Width(r.world) > 0 && Height(r.world) > 0);
				if (u == 1 && s != 2) CHECK(Width(r.stats) > 0);
			}
	// The reference size: 470 wide at x 12, directly above the palette, the outline above it.
	SViewState view; DefaultViewState(view);
	view.show_stats = true;
	SPanelRects r;
	LayoutPanels(1920, 1080, 1, view, true, r);
	CHECK(same(r.stats, 12, 814 - kStatsH, 482, 814));
	CHECK(r.outline.y1 == r.stats.y0 - 12);
	CHECK(r.world.x0 == 494);
}

// The Nodes table keeps the Position column, with its three-decimal cells (the fake model's own nodes), and the names
// whole, at 1920 by 1080 and at 1280 by 720 (the drawer is kStatsW wide).
static void nodes_table_keeps_the_position()
{
	for (int size = 0; size < 2; ++size)
	{
		ResetPanelState();
		CFakeModel model;
		SStatsFrame fr;
		PanelState().st_tab = eStatsNodes;
		const float w = size ? 1280.f : 1920.f, h = size ? 720.f : 1080.f;
		const SAtlas* real = RealAtlas(DrawScale(h, 1));
		fr.Run(model, SizedInput(1900 * w / 1920, 20, 1, w, h, 1), real ? real : &g_atlas);
		fr.Run(model, SizedInput(1900 * w / 1920, 20, 2, w, h, 1), real ? real : &g_atlas);
		CHECK(FindText(fr.log, "Position") != 0);
		std::vector<int> pticks;
		for (size_t i = 0; i < fr.rows.size(); ++i) pticks.push_back(fr.rows[i].tick);
		CPath ppath;
		for (size_t i = 0; i < model.SampleCount(); ++i) ppath.Push(model.Sample(i));
		std::vector<SNodeStats> pstats;
		ComputeNodeStats(ppath, pticks, 0.01f, pstats);
		CHECK(pstats.size() >= 3);
		if (pstats.size() >= 3)
		{
			const STextRun* cell = FindText(fr.log, (Format("%.3f", pstats[2].position[0]) + "  " + Format("%.3f", pstats[2].position[1]) + "  " + Format("%.3f", pstats[2].position[2])).c_str());
			CHECK(cell != 0 && TextUnclipped(*cell));
		}
		const STextRun* name = fr.rows.empty() ? 0 : FindText(fr.log, fr.rows[0].title.c_str());
		CHECK(name != 0 && TextUnclipped(*name));
		if (g_test_fail) printf("  ... at %g by %g%c", w, h, 10);
	}
}

// At the drawer's width of 1280 by 720 the Jumps table keeps the jumps' names whole and leaves out
// the column of the highest drop rank ("Land m/s") first; at 1920 by 1080 the columns stay as they were.
static void jumps_table_keeps_the_names()
{
	for (int size = 0; size < 2; ++size)
	{
		ResetPanelState();
		CFakeModel model;
		SStatsFrame fr;
		PanelState().st_tab = eStatsJumps;
		const float w = size ? 1280.f : 1920.f, h = size ? 720.f : 1080.f;
		const SAtlas* real = RealAtlas(DrawScale(h, 1));
		fr.Run(model, SizedInput(1900 * w / 1920, 20, 1, w, h, 1), real ? real : &g_atlas);
		fr.Run(model, SizedInput(1900 * w / 1920, 20, 2, w, h, 1), real ? real : &g_atlas);
		const STextRun* name = FindText(fr.log, "Strafe jump");
		CHECK(name != 0 && TextUnclipped(*name));
		// Columns are given up Land first, then Height, Off, Air, Peak, and Length last: the peak
		// speed is a jump's headline number and stays at both sizes.
		CHECK(FindText(fr.log, "Peak m/s") != 0);
		CHECK(FindText(fr.log, "Length m") != 0);
		if (size == 1) CHECK(FindText(fr.log, "Land m/s") == 0);
		else CHECK(FindText(fr.log, "Tick") != 0 && FindText(fr.log, "Off m/s") != 0 && FindText(fr.log, "Air s") != 0);    // 1080: the columns it shows now
		if (g_test_fail) printf("  ... at %g by %g\n", w, h);
	}
}

static void stats_texts_stay_inside_at_every_size()
{
	const float sizes[4][2] = { { 1920, 1080 }, { 1280, 720 }, { 800, 600 }, { 2560, 1440 } };
	const float ui_scales[3] = { 0.5f, 1.f, 2.f };
	for (int s = 0; s < 4; ++s)
		for (int u = 0; u < 3; ++u)
		{
			const float w = sizes[s][0], h = sizes[s][1], scale = DrawScale(h, ui_scales[u]);
			const SAtlas* real = RealAtlas(scale);
			const SAtlas* atlas = real ? real : &g_atlas;
			for (int tab = 0; tab < eStatsTabCount; ++tab)
			{
				ResetPanelState();
				CFakeModel model;
				AddSplit(model, 300);
				CHECK(model.CompareLoad("bar_route_b", 0));
				SStatsFrame fr;
				PanelState().st_tab = tab;
				fr.Run(model, SizedInput(1, 1, 1, w, h, ui_scales[u]), atlas);
				fr.Run(model, SizedInput(1, 1, 2, w, h, ui_scales[u]), atlas);
				if (Width(fr.rects.stats) <= 0) continue;
				int bad = 0;
				for (size_t i = 0; i < fr.log.texts.size(); ++i)
				{
					const STextRun& t = fr.log.texts[i];
					if (Width(t.ink) <= 0) continue;
					// Out of view in a scrolling list (nothing of it shows), or cut by the bottom of the list: allowed.
					if (!BoxesMeet(t.ink, t.clip)) continue;
					if (t.ink.y0 >= t.clip.y0 && t.ink.x0 >= t.clip.x0 && t.ink.x1 <= t.clip.x1 && t.ink.y1 > t.clip.y1 && BoxInside(t.clip, fr.rects.stats)) continue;
					if (!BoxInside(t.ink, fr.rects.stats)) { ++bad; if (bad < 4) printf("  %gx%g ui %g tab %d: '%s' leaves the drawer\n", w, h, ui_scales[u], tab, t.text.c_str()); }
					else if (!TextUnclipped(t))
					{
						++bad;
 if (bad < 4) printf("  %gx%g ui %g tab %d: '%s' is clipped\n", w, h, ui_scales[u], tab, t.text.c_str());
					}
				}
				CHECK(bad == 0);
			}
		}
}

// ---------------------------------------------------------------------------------------------
// Fix round 1
// ---------------------------------------------------------------------------------------------
// A path that grows by 300 samples a frame up to 180 000 with a comparison loaded: no frame reads
// more than 40 000 samples, and one second after it settled the drawer and the lead equal a full
// recomputation.
static void growing_path_cost_is_bounded()
{
	ResetPanelState();
	CGrowModel model(180000);
	SPanelState& st = PanelState();
	st.cmp_source = 1; st.cmp_snapshot = -1; st.cmp_hash = model.StartHash(); ++st.cmp_generation;
	for (size_t i = 0; i < 3000; ++i) { SSample s = model.full.At(i); s.pos[0] *= 1.05f; st.cmp_path.Push(s); }
	st.st_tab = eStatsSummary;
	SStatsFrame fr;
	double time = 1;
	size_t worst = 0;
	while (model.count < model.full.Size())
	{
		model.Grow(300);
		model.samples_read = 0;
		fr.Run(model, Away(time += 1.0 / 60), &g_atlas);
		if (model.samples_read > worst) worst = model.samples_read;
	}
	CHECK(worst <= 40000);
	if (worst > 40000) printf("  a frame read %u samples\n", (unsigned)worst);
	for (int i = 0; i < 60; ++i) fr.Run(model, Away(time += 1.0 / 60), &g_atlas);
	SSummary sum;
	ComputeSummary(model.full, 0.01f, sum);
	// The summary covers the whole grown path: its program has not finished (Task 22: a finished run's
	// summary ends at the finish).
	CHECK(FindText(fr.log, Format("%.3f m", sum.path_length).c_str()) != 0);
	std::vector<float> lead;
	LeadCurve(model.full, st.cmp_path, 0.01f, lead);
	CHECK(st.cmp_lead.size() == lead.size());
	bool same = st.cmp_lead.size() == lead.size();
	for (size_t i = 0; same && i < lead.size(); ++i) if (!(lead[i] == st.cmp_lead[i] || (lead[i] != lead[i] && st.cmp_lead[i] != st.cmp_lead[i]))) same = false;
	CHECK(same);
}

// X14: the finish without "about" only while the verification refers to the current script.
static void level_changer_about_unless_verified()
{
	const EVerifyStatus states[7] = { eVerifyVerified, eVerifyVerifiedAlone, eVerifyVerifiedStored, eVerifyVerifiedLockstepOnly,
		eVerifyVerifiedStoredLockstepOnly, eVerifyNever, eVerifyDiffers };
	for (int k = 0; k < 7; ++k)
	{
		ResetPanelState();
		CFinishModel model(500, 480);
		model.verify = states[k];
		SStatsFrame fr;
		PanelState().st_tab = eStatsSummary;
		fr.Run(model, Away(1), &g_atlas);
		const bool current = k < 5;
		CHECK((FindText(fr.log, Format("%.2f s", 4.8).c_str()) != 0) == current);
		CHECK((FindText(fr.log, Format("about %.2f s", 5.0).c_str()) != 0) == !current);
		if ((FindText(fr.log, Format("about %.2f s", 5.0).c_str()) != 0) != !current) printf("  verify %d\n", (int)states[k]);
	}
}

// A project key in UTF-8 (Cyrillic) is drawn in Windows-1251, and loading it passes the UTF-8 key.
class CCyrillicModel : public CFakeModel {
public:
	mutable std::string loaded;
	virtual const char* ProjectKey(size_t index) const { return index == 1 ? "\xD0\xBC\xD0\xB0\xD1\x80\xD1\x88" : CFakeModel::ProjectKey(index); }   // "марш"
	virtual bool CompareLoad(const char* script_key, std::string* out_error) { loaded = script_key ? script_key : ""; return CFakeModel::CompareLoad("bar_route_b", out_error); }
};
static void picker_draws_keys_in_the_code_page()
{
	ResetPanelState();
	CCyrillicModel model;
	SStatsFrame fr;
	PanelState().st_tab = eStatsCompare;
	double time = 1;
	fr.Run(model, Away(time), &g_atlas);
	const STextRun* chip = FindText(fr.log, "\xEC\xE0\xF0\xF8");
	CHECK(chip != 0);
	CHECK(FindText(fr.log, "\xD0\xBC\xD0\xB0\xD1\x80\xD1\x88") == 0);
	if (!chip) return;
	Click(fr, model, chip->x + chip->w * 0.5f, chip->y + 4, time);
	CHECK(model.loaded == "\xD0\xBC\xD0\xB0\xD1\x80\xD1\x88");
}

// A start hash that is not known: "cannot be compared: start unknown", not "different states".
class CUnknownStartModel : public CFakeModel {
public:
	virtual unsigned StartHash() const { return kStartHashUnknown; }
};
static void unknown_start_is_not_a_different_start()
{
	ResetPanelState();
	CUnknownStartModel model;
	CHECK(model.CompareLoad("bar_route_b", 0));
	SStatsFrame fr;
	PanelState().st_tab = eStatsCompare;
	fr.Run(model, Away(1), &g_atlas);
	CHECK(FindText(fr.log, "These two paths start from different states") == 0);
	CHECK(FindText(fr.log, "Cannot be compared: start unknown") != 0);
	CHECK(!ComparisonShown());
}

// The lead at the playhead: a dash where it is not known, "even" (and no "ahead") at exactly 0.
static void playhead_lead_unknown_and_zero()
{
	for (int pass = 0; pass < 2; ++pass)
	{
		ResetPanelState();
		CFakeModel model;
		CHECK(model.CompareLoad("bar_route_b", 0));
		SStatsFrame fr;
		PanelState().st_tab = eStatsCompare;
		fr.Run(model, Away(1), &g_atlas);
		SPanelState& st = PanelState();
		CHECK(!st.cmp_lead.empty());
		if (st.cmp_lead.empty()) continue;
		for (size_t i = 0; i < st.cmp_lead.size(); ++i) st.cmp_lead[i] = pass == 0 ? std::numeric_limits<float>::quiet_NaN() : 0.f;
		model.Seek(10);
		fr.Run(model, Away(1.01), &g_atlas);
		const STextRun* t = FindText(fr.log, "At the playhead");
		CHECK(t != 0);
		if (pass == 0) CHECK(FindText(fr.log, "\x97") != 0 && FindText(fr.log, "\xB1" "0.00 s") == 0);
		else CHECK(FindText(fr.log, "\xB1" "0.00 s") != 0 && FindText(fr.log, "even") != 0);
	}
}

// ---------------------------------------------------------------------------------------------
// Fix round 2
// ---------------------------------------------------------------------------------------------
// The route of a CGrowModel's full path run 5 % faster: sample j at a's time j * 1.05, as long as the path.
static CPath FasterRoute(const CPath& full)
{
	CPath b;
	const size_t n = full.Size();
	for (size_t j = 0; n && (double)j * 1.05 <= (double)(n - 1); ++j)
	{
		const double t = (double)j * 1.05;
		const size_t i0 = (size_t)t, i1 = i0 + 1 < n ? i0 + 1 : i0;
		const float u = (float)(t - (double)i0);
		SSample s = full.At(i0);
		for (int k = 0; k < 3; ++k) s.pos[k] = s.pos[k] + (full.At(i1).pos[k] - s.pos[k]) * u;
		s.tick = (unsigned)j; s.steps = (unsigned)j; s.time_ms = (unsigned)(j * 10);
		b.Push(s);
	}
	return b;
}

static void LoadComparison(const IEditorModel& model, const CPath& b)
{
	SPanelState& st = PanelState();
	st.cmp_source = 1; st.cmp_snapshot = -1; st.cmp_hash = model.StartHash(); st.cmp_path = b; ++st.cmp_generation;
	st.cmp_finish = b.Size() ? (int)b.Size() - 1 : -1;          // a path that finished on its last sample
}

// The lead work of the frame: the job's units since the frame began (since its Start when it started again).
static size_t LeadUnits(size_t before)
{
	const size_t now = stats_panel_detail::Lead().job.Visited();
	return now >= before ? now - before : now;
}

// The most lead units a frame may do (fix round 3): a Step starts no sample once it has done its
// budget and never splits one, so it stays below the budget plus the units of one sample: a sample
// of a with its cell entries (at most 18 by 18 cells), or a sample of b with its window and the
// boxes of its groups, its 3 by 3 cells, their grid entries and a box for each.
static size_t FrameUnitBound()
{
	const SLeadJob& job = stats_panel_detail::Lead().job;
	size_t longest = 0;
	for (std::map<std::pair<long long, long long>, SLeadCell>::const_iterator c = job.grid.begin(); c != job.grid.end(); ++c)
		if (c->second.segments.size() > longest) longest = c->second.segments.size();
	const size_t a_item = 1 + 18 * 18 * stats_detail::kLeadCellUnits, b_item = 1 + stats_detail::kLeadWindowSegments + stats_detail::kLeadWindowSegments / stats_detail::kLeadGroupSegments + 1 + 9 * stats_detail::kLeadCellUnits + 2 * 9 * longest;
	return kLeadStepBudget - 1 + (a_item > b_item ? a_item : b_item);
}

static bool SameLead(const std::vector<float>& x, const std::vector<float>& y)
{
	return x.size() == y.size() && (x.empty() || memcmp(&x[0], &y[0], x.size() * sizeof(float)) == 0);
}

// 120 000 samples growing by 300 a frame, compared with the same route 5 % faster: no frame does more
// lead work than the budget and one sample (FrameUnitBound), with the drawer open and closed; when
// the path stops growing the lead is complete within (the units of the whole job) / budget + 2
// frames and equals LeadCurve.
static void lead_work_is_bounded_per_frame()
{
	const size_t total = 120000, grow = 300;
	size_t whole_units = 0;
	{
		CGrowModel model(total);
		SLeadJob whole;
		const CPath b = FasterRoute(model.full);
		whole.Start(model.full, b, 0.01f);
		whole.Step((size_t)-1);
		whole_units = whole.Visited();
	}
	for (int pass = 0; pass < 2; ++pass)
	{
		ResetPanelState();
		CGrowModel model(total);
		const CPath b = FasterRoute(model.full);
		LoadComparison(model, b);
		SStatsFrame fr;
		fr.view.show_stats = pass == 0;
		PanelState().st_tab = eStatsCompare;
		double time = 1, worst_ms = 0;
		size_t worst = 0, frames = 0;
		while (model.count < model.full.Size())
		{
			model.Grow(grow);
			const size_t before = stats_panel_detail::Lead().job.Visited();
			const clock_t start = clock();
			fr.Run(model, Away(time += 1.0 / 60), &g_atlas);
			const double ms = (double)(clock() - start) * 1000.0 / CLOCKS_PER_SEC;
			if (ms > worst_ms) worst_ms = ms;
			const size_t units = LeadUnits(before);
			if (units > worst) worst = units;
			++frames;
		}
		CHECK(ComparisonShown());
		CHECK(worst <= FrameUnitBound());
		printf("  drawer %s: %u frames, at most %u lead units and %.0f ms in a frame\n", pass == 0 ? "open" : "closed", (unsigned)frames, (unsigned)worst, worst_ms);
		int settle = -1;
		const int limit = (int)(whole_units / kLeadStepBudget) + 2;
		for (int i = 0; i <= limit && settle < 0; ++i)
		{
			const size_t before = stats_panel_detail::Lead().job.Visited();
			fr.Run(model, Away(time += 1.0 / 60), &g_atlas);
			CHECK(LeadUnits(before) <= FrameUnitBound());
			if (PanelState().cmp_lead_valid && stats_panel_detail::Cache().path.Size() == model.count) settle = i + 1;
		}
		CHECK(settle > 0);
		printf("  complete %d frames after the path stopped (at most %d)\n", settle, limit);
		std::vector<float> lead;
		LeadCurve(model.full, PanelState().cmp_path, 0.01f, lead);
		CHECK(SameLead(PanelState().cmp_lead, lead));
	}
}

// A frame time that jumps by 0.5 s a frame (a slow frame on the real clock): the tiles refresh at
// most once a frame and never in two frames in a row (the interval counts from the end of the last
// refresh), and the lead does no more than its budget a frame.
static void slow_frames_do_not_refresh_every_frame()
{
	ResetPanelState();
	CGrowModel model(60000);
	LoadComparison(model, FasterRoute(model.full));
	SStatsFrame fr;
	PanelState().st_tab = eStatsSummary;
	double time = 1;
	bool previous = false, twice = false, in_a_row = false, over = false;
	int refreshed = 0;
	for (int frame = 0; frame < 60; ++frame)
	{
		model.Grow(300);
		const unsigned r0 = stats_panel_detail::Cache().refreshes;
		const size_t before = stats_panel_detail::Lead().job.Visited();
		fr.Run(model, Away(time += 0.5), &g_atlas);
		const unsigned r = stats_panel_detail::Cache().refreshes - r0;
		if (r > 1) twice = true;
		if (r && previous) in_a_row = true;
		previous = r > 0;
		refreshed += r ? 1 : 0;
		if (LeadUnits(before) > FrameUnitBound()) over = true;
	}
	CHECK(!twice);
	CHECK(!in_a_row);
	CHECK(!over);
	CHECK(refreshed >= 20);
	if (in_a_row) printf("  the tiles refreshed in two frames in a row (%d of 60 frames)\n", refreshed);
}

// "+ Snapshot current path" stores the path as it is in that frame, also right after a refresh.
static void snapshot_takes_the_path_of_now()
{
	ResetPanelState();
	CGrowModel model(6000);
	SStatsFrame fr;
	PanelState().st_tab = eStatsCompare;
	double time = 1;
	model.Grow(1000);
	fr.Run(model, Away(time), &g_atlas);
	const STextRun* chip = FindText(fr.log, "+ Snapshot current path");
	CHECK(chip != 0);
	if (!chip) return;
	const float x = chip->x + chip->w * 0.5f, y = chip->y + 4;
	SPanelState& st = PanelState();
	for (int step = 0; step < 4 && st.st_snapshots.empty(); ++step)
	{
		model.Grow(300);
		SInput in = MakeInput(x, y, time += 0.001);
		if (step == 1) Press(in);
		if (step == 2) Release(in);
		fr.Run(model, in, &g_atlas);
		if (!st.st_snapshots.empty())
		{
			CHECK(st.st_snapshots[0].Size() == model.count);
			if (st.st_snapshots[0].Size() != model.count) printf("  snapshot of %u samples, the path has %u\n", (unsigned)st.st_snapshots[0].Size(), (unsigned)model.count);
		}
	}
	CHECK(st.st_snapshots.size() == 1);
}

static const STextRun* FindPrefix(const SDrawLog& log, const char* prefix)
{
	for (size_t i = 0; i < log.texts.size(); ++i) if (log.texts[i].text.compare(0, strlen(prefix), prefix) == 0) return &log.texts[i];
	return 0;
}

// The picker: a snapshot's chip compares with it, a second click on the selected chip deselects,
// and a project without a path brings an error toast.
class CNoPathModel : public CFakeModel {
public:
	virtual const char* ProjectKey(size_t index) const { return index == 1 ? "bar_nowhere" : CFakeModel::ProjectKey(index); }
};
static void picker_snapshot_deselect_and_error()
{
	ResetPanelState();
	CNoPathModel model;
	SStatsFrame fr;
	SPanelState& st = PanelState();
	st.st_tab = eStatsCompare;
	double time = 1;
	fr.Run(model, Away(time), &g_atlas);
	const STextRun* take = FindText(fr.log, "+ Snapshot current path");
	CHECK(take != 0);
	if (!take) return;
	Click(fr, model, take->x + take->w * 0.5f, take->y + 4, time);
	CHECK(st.st_snapshots.size() == 1);
	const STextRun* snap = FindPrefix(fr.log, "Snapshot 1");
	CHECK(snap != 0);
	if (!snap) return;
	const float sx = snap->x + snap->w * 0.5f, sy = snap->y + 4;
	Click(fr, model, sx, sy, time);
	CHECK(st.cmp_source == 1 && st.cmp_snapshot == 0);
	CHECK(st.cmp_path.Size() == model.SampleCount());
	CHECK(ComparisonShown());
	Click(fr, model, sx, sy, time);
	CHECK(st.cmp_source == -1 && st.cmp_path.Size() == 0);
	CHECK(!ComparisonShown());
	const size_t toasts = st.toast_texts.size();
	const STextRun* none = FindText(fr.log, "bar_nowhere");
	CHECK(none != 0);
	if (!none) return;
	Click(fr, model, none->x + none->w * 0.5f, none->y + 4, time);
	CHECK(st.toast_texts.size() == toasts + 1);
	if (st.toast_texts.size() == toasts + 1) CHECK(st.toast_texts.back().find("bar_nowhere") != std::string::npos);
	CHECK(st.cmp_source == -1);
}

// The Reference tab's lengths and ratio, and the Nodes tab's interval and speed, against the statistics.
static void reference_and_nodes_values()
{
	ResetPanelState();
	CFakeModel model;
	const SSample& p = model.Sample(100);
	const SSample& q = model.Sample(400);
	char text[200];
	snprintf(text, sizeof(text), "reference_path=%.3f, %.3f, %.3f | %.3f, %.3f, %.3f", p.pos[0], p.pos[1], p.pos[2], q.pos[0], q.pos[1], q.pos[2]);
	std::string error;
	CHECK(model.Apply(MakeEdit(eEditSetEditorValue, 0, 0, 0, 0.f, text), &error));
	CPath path;
	for (size_t i = 0; i < model.SampleCount(); ++i) path.Push(model.Sample(i));
	std::vector<SVec> ref;
	const SVec v0 = { p.pos[0], p.pos[1], p.pos[2] }, v1 = { q.pos[0], q.pos[1], q.pos[2] };
	ref.push_back(v0); ref.push_back(v1);
	const float reference = ReferenceLength(ref);
	float actual = 0;
	CHECK(PathLengthBetween(path, ref[0], ref[1], actual));
	SStatsFrame fr;
	SPanelState& st = PanelState();
	st.st_tab = eStatsReference;
	fr.Run(model, Away(1), &g_atlas);
	fr.Run(model, Away(2), &g_atlas);
	const std::string want[3] = { Format("%.3f m", reference), Format("%.3f m", actual), Format("%.3f", actual / reference) };
	for (int k = 0; k < 3; ++k)
	{
		CHECK(FindText(fr.log, want[k].c_str()) != 0);
		if (!FindText(fr.log, want[k].c_str())) printf("  reference tab lacks %s\n", want[k].c_str());
	}
	CHECK(FindText(fr.log, "2 points") != 0);

	st.st_tab = eStatsNodes;
	fr.Run(model, Away(3), &g_atlas);
	std::vector<int> ticks;
	for (size_t i = 0; i < fr.rows.size(); ++i) ticks.push_back(fr.rows[i].tick);
	std::vector<SNodeStats> stats;
	ComputeNodeStats(path, ticks, 0.01f, stats);
	CHECK(stats.size() >= 3);
	if (stats.size() < 3) return;
	const STextRun* tick = 0;
	for (size_t i = 0; i < fr.log.texts.size() && !tick; ++i) if (fr.log.texts[i].text == Format("%.0f", (double)stats[2].tick)) tick = &fr.log.texts[i];      // the third row's tick cell
	CHECK(tick != 0);
	if (!tick) return;
	const std::string cells[2] = { Format("%.2f", stats[2].seconds_since_previous), Format("%.3f", stats[2].speed) };
	for (int w = 0; w < 2; ++w)
	{
		bool found = false;
		for (size_t i = 0; i < fr.log.texts.size(); ++i) if (fr.log.texts[i].text == cells[w] && fabsf(fr.log.texts[i].y - tick->y) < 3) found = true;
		CHECK(found);
		if (!found) printf("  node row lacks %s\n", cells[w].c_str());
	}
}

// ---------------------------------------------------------------------------------------------
// Fix round 3
// ---------------------------------------------------------------------------------------------
// A CGrowModel's route 5 % faster, 3.5 m off it for its samples off_from to off_to (the review's probe 1).
static CPath OffLineRoute(const CPath& full, size_t n, size_t off_from, size_t off_to)
{
	CPath b;
	for (size_t i = 0; i < n; ++i)
	{
		const size_t at = (size_t)(i * 1.05) < full.Size() ? (size_t)(i * 1.05) : full.Size() - 1;
		SSample s = full.At(at); s.tick = i; s.steps = i; s.time_ms = (unsigned)(i * 10);
		if (i >= off_from && i < off_to) s.pos[2] += 3.5f;
		b.Push(s);
	}
	return b;
}

// A path growing from 4 000 to 39 700 samples by 300 a frame at 60 frames a second, compared with
// its route 3.5 m off the line early on: the lead is complete in most growing frames (the copy is
// appended to four times a second and keeps its lead), and equals LeadCurve at the end.
static void off_line_comparison_keeps_its_lead_while_the_path_grows()
{
	ResetPanelState();
	CGrowModel model(60000);
	LoadComparison(model, OffLineRoute(model.full, 57000, 1000, 3000));
	SStatsFrame fr;
	PanelState().st_tab = eStatsSummary;
	model.count = 4000; ++model.revision;
	double time = 1;
	int complete = 0;
	size_t least = (size_t)-1;
	for (int frame = 0; frame < 120; ++frame)
	{
		if (frame) model.Grow(300);
		fr.Run(model, Away(time += 1.0 / 60), &g_atlas);
		if (PanelState().cmp_lead_valid) ++complete;
		else if (frame > 30 && PanelState().cmp_lead.size() < least) least = PanelState().cmp_lead.size();
	}
	printf("  complete in %d of 120 growing frames; least lead values done in an incomplete frame after the first 30: %u\n", complete, least == (size_t)-1 ? 0u : (unsigned)least);
	CHECK(complete >= 60);
	int settle = -1;
	for (int k = 0; k < 600 && settle < 0; ++k)
	{
		fr.Run(model, Away(time += 1.0 / 60), &g_atlas);
		if (PanelState().cmp_lead_valid && stats_panel_detail::Cache().path.Size() == model.count) settle = k + 1;
	}
	CHECK(settle > 0);
	CPath a;
	for (size_t i = 0; i < model.count; ++i) a.Push(model.full.At(i));
	std::vector<float> lead;
	LeadCurve(a, PanelState().cmp_path, 0.01f, lead);
	CHECK(SameLead(PanelState().cmp_lead, lead));
}

// While the lead is worked out, the end row's Diff (from the two end times) is shown; "updating" is
// only the playhead tile's note.
static void end_row_diff_is_shown_while_the_lead_updates()
{
	ResetPanelState();
	CGrowModel model(120000);
	model.count = model.full.Size(); ++model.revision;
	model.finish = (int)model.count - 1;                        // both paths have an end: the row has a difference
	LoadComparison(model, FasterRoute(model.full));
	SStatsFrame fr;
	PanelState().st_tab = eStatsCompare;
	fr.Run(model, Away(1), &g_atlas);
	CHECK(!PanelState().cmp_lead_valid);
	const std::vector<SCompareRow>& rows = stats_panel_detail::Cache().rows;
	CHECK(!rows.empty());
	if (rows.empty()) return;
	const float delta = rows.back().delta;
	const std::string want = fabsf(delta) < 0.005f ? std::string("\xB1" "0.00") : Format("%+.2f", delta);
	CHECK(FindText(fr.log, want.c_str()) != 0);
	int updating = 0;
	for (size_t i = 0; i < fr.log.texts.size(); ++i) if (fr.log.texts[i].text == "updating") ++updating;
	CHECK(updating <= 1);
	if (!FindText(fr.log, want.c_str())) printf("  the end row lacks %s (%d texts \"updating\")\n", want.c_str(), updating);
}

// A path rewritten with the same positions (another velocity or view angle on its last sample) is
// copied anew and starts the lead again, not taken for an append.
static void rewritten_path_with_equal_positions_is_copied_anew()
{
	for (int pass = 0; pass < 2; ++pass)
	{
		ResetPanelState();
		CGrowModel model(6000);
		model.count = 3000; ++model.revision;
		LoadComparison(model, FasterRoute(model.full));
		SStatsFrame fr;
		PanelState().st_tab = eStatsSummary;
		fr.Run(model, Away(1), &g_atlas);
		const unsigned rebuilds = stats_panel_detail::Cache().path_rebuilds;
		SSample& last = const_cast<SSample&>(model.full.At(2999));
		if (pass == 0) last.vel[0] = 7; else last.yaw = 1.5f;
		model.Grow(300);
		fr.Run(model, Away(3), &g_atlas);
		CHECK(stats_panel_detail::Cache().path_rebuilds == rebuilds + 1);
		CHECK(stats_panel_detail::Cache().path.Size() == 3300);
		if (stats_panel_detail::Cache().path.Size() == 3300) CHECK(pass == 0 ? stats_panel_detail::Cache().path.At(2999).vel[0] == 7 : stats_panel_detail::Cache().path.At(2999).yaw == 1.5f);
	}
}

// The demo's model whose program never finishes: the path stops at a stall.
class CNoFinishModel : public CFakeModel {
public:
	virtual int FinishTick() const { return -1; }
	virtual void Status(SStatusView& out) const { CFakeModel::Status(out); out.status = eStatusPredictedTo; out.horizon = eHorizonStall; }
};

static int CountTexts(const SDrawLog& log, const std::string& text, float y = -1)
{
	int n = 0;
	for (size_t i = 0; i < log.texts.size(); ++i) if (log.texts[i].text == text && (y < 0 || fabsf(log.texts[i].y - y) < 3)) ++n;
	return n;
}

// Task 22 (G1b-I5): the summary's path length, average speed and air time end where "Time to end"
// ends: at the program's finish for a run that finished (not over the tail after it), over all
// samples otherwise, and the path length's note says which.
static void summary_ends_at_the_finish()
{
	for (int pass = 0; pass < 2; ++pass)
	{
		ResetPanelState();
		CFakeModel finished;
		CNoFinishModel stalled;
		CFakeModel& model = pass == 0 ? finished : stalled;
		const int finish = model.FinishTick();
		CHECK(pass == 1 || (finish > 0 && finish + 1 < (int)model.SampleCount()));
		CPath cut;
		const size_t samples = finish >= 0 ? (size_t)finish + 1 : model.SampleCount();
		for (size_t i = 0; i < samples; ++i) cut.Push(model.Sample(i));
		SSummary s;
		ComputeSummary(cut, 0.01f, s);
		SStatsFrame fr;
		PanelState().st_tab = eStatsSummary;
		fr.Run(model, Away(1), &g_atlas);
		fr.Run(model, Away(2), &g_atlas);
		const std::string want[4] = { Format("%.3f m", s.path_length), Format("%.3f m/s", s.average_speed), Format("%.2f s", s.air_seconds), Format("%.0f %%", s.air_seconds / s.seconds * 100.0) };
		for (int k = 0; k < 4; ++k)
		{
			CHECK(FindText(fr.log, want[k].c_str()) != 0);
			if (!FindText(fr.log, want[k].c_str())) printf("  pass %d: no %s\n", pass, want[k].c_str());
		}
		CHECK(FindText(fr.log, pass == 0 ? "to the end" : "to the horizon") != 0);
	}
}

// Q19 of play test 2: "Time to end: to the horizon" names its reason in the tile at every size (beside
// the value when there is room, else on the caption's row), for every kind of horizon.
class CHorizonModel : public CFakeModel {
public:
	explicit CHorizonModel(EHorizon kind) : m_kind(kind) {}
	virtual int FinishTick() const { return -1; }
	virtual void Status(SStatusView& out) const { CFakeModel::Status(out); out.status = eStatusPredictedTo; out.horizon = m_kind; }
private:
	EHorizon m_kind;
};

static void summary_horizon_tile_names_its_reason()
{
	const struct { EHorizon kind; const char* reason; } kinds[4] = { { eHorizonStall, "stall" }, { eHorizonItem, "item" }, { eHorizonDeath, "death" }, { eHorizonLimit, "limit" } };
	const float sizes[2][2] = { { 1920.f, 1080.f }, { 1280.f, 720.f } };
	for (int k = 0; k < 4; ++k)
		for (int z = 0; z < 2; ++z)
		{
			ResetPanelState();
			CHorizonModel model(kinds[k].kind);
			SStatsFrame fr;
			PanelState().st_tab = eStatsSummary;
			fr.Run(model, SizedInput(1900, 20, 1, sizes[z][0], sizes[z][1], 1.f), &g_atlas);
			fr.Run(model, SizedInput(1900, 20, 2, sizes[z][0], sizes[z][1], 1.f), &g_atlas);
			const STextRun* value = FindText(fr.log, "to the horizon");
			const STextRun* reason = FindText(fr.log, kinds[k].reason);
			CHECK(value != 0);
			CHECK(reason != 0);
			if (!reason) printf("  %s at %gx%g: the tile does not say its reason\n", kinds[k].reason, sizes[z][0], sizes[z][1]);
			// inside the stats panel, not cut off
			if (reason) CHECK(reason->x >= fr.rects.stats.x0 && reason->x + reason->w <= fr.rects.stats.x1);
		}
}

// Task 22 (G1b-I5): the comparison's End row is each path's finish: a path against its own snapshot
// reads the finish time on both sides (the snapshot's name and "Other path" too), and a path that did
// not finish reads "no end" there, without a coloured difference.
static void end_row_is_the_finish()
{
	for (int pass = 0; pass < 2; ++pass)
	{
		ResetPanelState();
		CFakeModel finished;
		CNoFinishModel stalled;
		CFakeModel& model = pass == 0 ? finished : stalled;
		const int finish = model.FinishTick();
		SStatsFrame fr;
		SPanelState& st = PanelState();
		st.st_tab = eStatsCompare;
		double time = 1;
		fr.Run(model, Away(time), &g_atlas);
		const STextRun* take = FindText(fr.log, "+ Snapshot current path");
		CHECK(take != 0);
		if (!take) return;
		Click(fr, model, take->x + take->w * 0.5f, take->y + 4, time);
		const std::string end_text = pass == 0 ? Format("%.2f s", finish * 0.01) : std::string("no end");
		const std::string name = "Snapshot 1 \x95 " + end_text;
		const STextRun* snap = FindText(fr.log, name.c_str());
		CHECK(snap != 0);
		if (!snap) { const STextRun* any = FindPrefix(fr.log, "Snapshot 1"); printf("  pass %d: the chip reads %s\n", pass, any ? any->text.c_str() : "nothing"); return; }
		Click(fr, model, snap->x + snap->w * 0.5f, snap->y + 4, time);
		fr.Run(model, Away(time += 0.1), &g_atlas);
		CHECK(ComparisonShown());
		const STextRun* end = FindText(fr.log, "End");
		CHECK(end != 0);
		if (!end) return;
		const std::string cell = pass == 0 ? Format("%.2f", finish * 0.01) : std::string("no end");
		CHECK(CountTexts(fr.log, cell, end->y) == 2);
		CHECK(FindText(fr.log, end_text.c_str()) != 0);                       // the Other path tile
		const SRect all = MakeRect(0, 0, 1920, 1080);
		CHECK(CountFills(fr.log, WithAlpha(kStatsAhead, kStatsDeltaTint), all) == 0 && CountFills(fr.log, WithAlpha(kStatsBehind, kStatsDeltaTint), all) == 0);
		if (g_test_fail) { printf("  pass %d: end row:", pass); for (size_t i = 0; i < fr.log.texts.size(); ++i) if (fabsf(fr.log.texts[i].y - end->y) < 3) printf(" [%s]", fr.log.texts[i].text.c_str()); printf("\n"); return; }
	}
	// A project's stored path: its finish (CompareFinishTick) is the other side of the End row.
	{
		ResetPanelState();
		CFakeModel model;
		model.compare_factor = 1.f;
		CHECK(model.CompareLoad("bar_route_b", 0) && model.CompareFinishTick() == model.FinishTick());
		SStatsFrame fr;
		PanelState().st_tab = eStatsCompare;
		fr.Run(model, Away(1), &g_atlas);
		fr.Run(model, Away(2), &g_atlas);
		CHECK(PanelState().cmp_finish == model.FinishTick());
		const STextRun* end = FindText(fr.log, "End");
		CHECK(end != 0);
		if (end) CHECK(CountTexts(fr.log, Format("%.2f", model.FinishTick() * 0.01), end->y) == 2);
	}
}

// The lead lane over ticks whose lead is not done yet says so in its tooltip.
static void lead_lane_tooltip_says_updating()
{
	ResetPanelState();
	CGrowModel model(120000);
	model.count = model.full.Size(); ++model.revision;
	LoadComparison(model, FasterRoute(model.full));
	SStatsFrame fr;
	PanelState().st_tab = eStatsCompare;
	fr.Run(model, Away(1), &g_atlas, true);
	for (int k = 0; k < 60 && PanelState().cmp_lead.empty(); ++k) fr.Run(model, Away(1 + 0.01 * (k + 1)), &g_atlas, true);
	CHECK(!PanelState().cmp_lead.empty() && !PanelState().cmp_lead_valid);
	const SRect lane = TimelineLeadRect(fr.rects.timeline, fr.ctx.Scale(), fr.view);
	CHECK(Height(lane) >= 2.f);
	fr.view.timeline_first_tick = 100000; fr.view.timeline_ticks_visible = 10000;       // far beyond the values done
	fr.Run(model, MakeInput(lane.x1 - 3, (lane.y0 + lane.y1) * 0.5f, 2), &g_atlas, true);
	CHECK(!PanelState().cmp_lead_valid);
	CHECK(fr.ctx.TooltipText().find("updating") != std::string::npos);
	if (fr.ctx.TooltipText().find("updating") == std::string::npos) printf("  tooltip \"%s\", %u values done\n", fr.ctx.TooltipText().c_str(), (unsigned)PanelState().cmp_lead.size());
}

int main()
{
	MakeFakeAtlas(g_atlas);
	run("summary_ends_at_the_finish", summary_ends_at_the_finish);
	run("summary_horizon_tile_names_its_reason", summary_horizon_tile_names_its_reason);
	run("end_row_is_the_finish", end_row_is_the_finish);
	run("off_line_comparison_keeps_its_lead_while_the_path_grows", off_line_comparison_keeps_its_lead_while_the_path_grows);
	run("end_row_diff_is_shown_while_the_lead_updates", end_row_diff_is_shown_while_the_lead_updates);
	run("rewritten_path_with_equal_positions_is_copied_anew", rewritten_path_with_equal_positions_is_copied_anew);
	run("lead_lane_tooltip_says_updating", lead_lane_tooltip_says_updating);
	run("lead_work_is_bounded_per_frame", lead_work_is_bounded_per_frame);
	run("slow_frames_do_not_refresh_every_frame", slow_frames_do_not_refresh_every_frame);
	run("snapshot_takes_the_path_of_now", snapshot_takes_the_path_of_now);
	run("picker_snapshot_deselect_and_error", picker_snapshot_deselect_and_error);
	run("reference_and_nodes_values", reference_and_nodes_values);
	run("growing_path_cost_is_bounded", growing_path_cost_is_bounded);
	run("level_changer_about_unless_verified", level_changer_about_unless_verified);
	run("picker_draws_keys_in_the_code_page", picker_draws_keys_in_the_code_page);
	run("unknown_start_is_not_a_different_start", unknown_start_is_not_a_different_start);
	run("playhead_lead_unknown_and_zero", playhead_lead_unknown_and_zero);
	run("stats_summary_rows", stats_summary_rows);
	run("jump_row_click_selects_and_seeks", jump_row_click_selects_and_seeks);
	run("compare_table_colours", compare_table_colours);
	run("compare_different_starts_shows_sentence", compare_different_starts_shows_sentence);
	run("lead_lane_points_fit_rect", lead_lane_points_fit_rect);
	run("stats_layout_never_overlaps", stats_layout_never_overlaps);
	run("stats_texts_stay_inside_at_every_size", stats_texts_stay_inside_at_every_size);
	run("jumps_table_keeps_the_names", jumps_table_keeps_the_names);
	run("nodes_table_keeps_the_position", nodes_table_keeps_the_position);
	return finish();
}
