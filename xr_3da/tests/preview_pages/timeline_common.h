// The scene of the timeline preview pages (timeline, timeline_live, timeline_zoomed, timeline_wide,
// a file each): the demo script's path over a stand-in world, the top bar and the outline as they
// are and the other panels as empty glass.
//   timeline          eight seconds from tick 0, no live path, the first jump selected
//   timeline_live     the same with a live path, notices and the work range's end
//   timeline_zoomed   a second and a bit around the second jump, a live path, the pointer on a pip (tooltip)
//   timeline_wide     the whole path, an item horizon with its button, the simulation's front running
//   timeline_advanced the whole path of an advanced world: the epoch's marker at tick 318 (off the grid's lines), the pointer on it (tooltip)
#pragma once
#include <string.h>
#include "panels_common.h"
#include "ui/TasEdPanels.h"

namespace timeline_scene {

using namespace tased;
using namespace tas_preview;

// The demo model with notices on a few ticks, a live path that differs a little from the predicted
// one, and the status and simulated length of the page.
class CPreviewModel : public CFakeModel {
public:
	std::vector<SSample> path, live;
	size_t simulated_to;
	SStatusView status;
	bool with_live;
	CPreviewModel() : simulated_to(0), with_live(false)
	{
		CFakeModel::Status(status);
		const size_t n = CFakeModel::SampleCount();
		path.resize(n);
		for (size_t i = 0; i < n; ++i) path[i] = CFakeModel::Sample(i);
		const size_t notices[4] = { 131, 417, 656, 852 };
		for (int k = 0; k < 4; ++k) if (notices[k] < n) path[notices[k]].notices = 1;
		live = path;
		for (size_t i = 0; i < n; ++i)
		{
			live[i].vel[0] *= 0.96f; live[i].vel[2] *= 0.96f;
			if (i > 600) { live[i].vel[0] *= 0.94f; live[i].vel[2] *= 0.94f; }
			live[i].notices = 0;
		}
		simulated_to = n;
	}
	virtual size_t SampleCount() const { return path.size(); }
	virtual const SSample& Sample(size_t tick) const { return path[tick]; }
	virtual size_t SimulatedTo() const { return simulated_to; }
	virtual size_t LiveSampleCount() const { return with_live ? live.size() : 0; }
	virtual const SSample& LiveSample(size_t tick) const { return live[tick]; }
	virtual void Status(SStatusView& out) const { out = status; }
};

enum EVariant { eVariantPlain, eVariantLive, eVariantZoomed, eVariantWide, eVariantAdvanced };

inline void Render(SCanvas& c, EVariant variant)
{
	ResetPanelState();
	CPreviewModel model;
	model.Seek(412);
	SViewState view; DefaultViewState(view);
	std::vector<SNodeView> nodes;
	BuildNodeViews(model, nodes);
	int jumps_seen = 0, hover_tick = -1;
	for (size_t i = 0; i < nodes.size(); ++i)
		if (nodes[i].is_jump)
		{
			if (jumps_seen == 0) view.selected_nodes.push_back(nodes[i].node);
			if (jumps_seen == 1) hover_tick = nodes[i].tick;
			++jumps_seen;
		}
	const float whole = (float)model.SampleCount() * 1.05f;
	switch (variant)
	{
	case eVariantPlain: break;
	case eVariantLive:
		model.with_live = true;
		model.SetWorkEnd(520);
		break;
	case eVariantZoomed:
		model.with_live = true;
		view.timeline_first_tick = 380; view.timeline_ticks_visible = 120;
		break;
	case eVariantWide:
		view.timeline_first_tick = 0; view.timeline_ticks_visible = whole;
		model.status.status = eStatusSimulating; model.status.horizon = eHorizonItem;
		model.status.reason = "waitPH(250) does not resolve: the item before it is never reached";
		model.status.tick = (unsigned)model.SampleCount() - 1;
		model.simulated_to = 760;
		model.SetWorkEnd(900);
		break;
	case eVariantAdvanced:
		view.timeline_first_tick = 0; view.timeline_ticks_visible = whole;
		model.epoch_tick = 318;
		break;
	}

	panels_scene::DrawBackdrop(c);
	SoftRender(c.list, *c.atlas, c.width, c.height, kBackdropNone, c.pixels);
	SPanelRects r;
	LayoutPanels((float)c.width, (float)c.height, c.scale, view, !view.selected_nodes.empty(), r);

	// The pointer: on the second jump's pip in the zoomed page, on the ruler of the wide page, else away.
	float mouse_x = -100, mouse_y = -100;
	const STimelineMap map = TimelineMapOf(r.timeline, c.scale, view);
	if (variant == eVariantZoomed)
	{
		float stacked = 0;
		for (size_t i = 0; i < nodes.size(); ++i)
			if (nodes[i].reached && nodes[i].tick == hover_tick && nodes[i].is_jump) stacked = (float)((i > 0 && nodes[i - 1].tick == hover_tick) ? c.P(kTimelinePipStack) : 0);
		mouse_x = TickToX(map, (float)hover_tick) + stacked; mouse_y = r.timeline.y0 + c.P(kTimelinePipY);
	}
	if (variant == eVariantWide) { mouse_x = TickToX(map, 300.f); mouse_y = r.timeline.y0 + c.P(60);}
	if (variant == eVariantAdvanced) { mouse_x = TickToX(map, 318.f); mouse_y = r.timeline.y0 + c.P(60); }

	CContext ctx;
	const double times[5] = { 10, 10.3, 10.6, 10.9, 11.2 };
	for (int frame = 0; frame < 5; ++frame)
	{
		SInput in;
		memset(&in, 0, sizeof(in));
		in.time = times[frame];
		in.screen_w = (float)c.width; in.screen_h = (float)c.height; in.scale = c.scale;
		in.mouse_valid = mouse_x > 0; in.mouse_x = mouse_x; in.mouse_y = mouse_y;
		ctx.BeginFrame(in, c.atlas);
		SFrameContext f = { &ctx, &model, &view, &nodes };
		Panel(ctx, r.inspector); Panel(ctx, r.palette);
		TopBar(f, r.top_bar);
		int from, to;
		OutlinePanel(f, r.outline, from, to);
		STimelineResult result;
		TimelinePanel(f, r.timeline, result);
		Tooltips(ctx);
		ctx.EndFrame();
	}
	SoftDraw(ctx.Draw(), *c.atlas, c.width, c.height, c.pixels);
	SoftDraw(ctx.Overlay(), *c.atlas, c.width, c.height, c.pixels);
}

}   // namespace timeline_scene
