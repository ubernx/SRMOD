// The scene of the panel preview pages (topbar_outline, menu): the fake model's demo script, a
// stand-in world, the toolkit's panels in their layout (the ones of later tasks as empty glass),
// run for a few frames so that animations and toasts have settled.
#pragma once
#include <string>
#include <vector>
#include "../tas_ui_preview.h"
#include "../tas_ui_soft.h"
#include "../tas_fake_model.h"
#include "ui/TasEdPanels.h"

namespace panels_scene {

using namespace tas_preview;

inline void DrawBackdrop(SCanvas& c)
{
	CDrawList& d = c.list;
	const float w = (float)c.width, h = (float)c.height, horizon = c.P(430);
	for (int i = 0; i < 43; ++i)
		d.Rect(MakeRect(0, c.P(i * 10.f), w, c.P((i + 1) * 10.f) - c.P(i * 10.f)), Mix(0xFF1C2229, 0xFF2A323B, i / 42.f));
	d.Rect(MakeRect(0, horizon, w, h - horizon), 0xFF262B27);
	static const float rows[4] = { 470, 530, 620, 760 };
	for (int i = 0; i < 4; ++i) d.Line(0, c.P(rows[i]), w, c.P(rows[i]), 1, 0xFF313832);
	static const float feet[6] = { -600, 120, 700, 1220, 1800, 2520 };
	for (int i = 0; i < 6; ++i) d.Line(c.P(960), horizon, c.P(feet[i]), h, c.W(1.5f), 0xFF313832);
	const float wall[8] = { c.P(300), c.P(250), c.P(470), c.P(270), c.P(470), c.P(560), c.P(300), c.P(600) };
	d.ConvexFill(wall, 4, 0xFF2E343B);
	const float far_wall[8] = { c.P(1500), c.P(300), c.P(1640), c.P(290), c.P(1640), c.P(470), c.P(1500), c.P(480) };
	d.ConvexFill(far_wall, 4, 0xFF2E343B);
}

// menu_open: the main menu is open with the pointer on its fourth item; otherwise the pointer is away.
// live_prediction: the prediction is live (plan 3 Task 9): the prediction chip says LIVE.
inline void Render(SCanvas& c, bool menu_open, bool live_prediction = false)
{
	using namespace tased;
	ResetPanelState();
	CFakeModel model;
	model.SetLivePrediction(live_prediction);
	model.Seek(412);
	model.PushToast("Path updated from tick 402 in 0.21 s", 0);
	model.PushToast("Saved bar_route_a", 0);
	SViewState view; DefaultViewState(view);
	view.menu_open = menu_open;
	std::vector<SNodeView> nodes;
	BuildNodeViews(model, nodes);
	for (size_t i = 0; i < nodes.size(); ++i) if (nodes[i].is_jump) { view.selected_nodes.push_back(nodes[i].node); break; }

	DrawBackdrop(c);
	SoftRender(c.list, *c.atlas, c.width, c.height, kBackdropNone, c.pixels);
	SPanelRects r;
	LayoutPanels((float)c.width, (float)c.height, c.scale, view, !view.selected_nodes.empty(), r);

	CContext ctx;
	const double times[4] = { 10, 10.3, 10.6, 10.9 };
	for (int frame = 0; frame < 4; ++frame)
	{
		SInput in;
		memset(&in, 0, sizeof(in));
		in.time = times[frame];
		in.screen_w = (float)c.width; in.screen_h = (float)c.height; in.scale = c.scale;
		if (menu_open)
		{
			in.mouse_valid = true;
			in.mouse_x = c.width - c.P(12) - c.P(160) * 0.5f;
			in.mouse_y = c.P(44) + c.P(6) + c.P(4) + c.P(30) * 3 + c.P(15);
		}
		ctx.BeginFrame(in, c.atlas);
		SFrameContext f = { &ctx, &model, &view, &nodes };
		Panel(ctx, r.inspector); Panel(ctx, r.palette); Panel(ctx, r.timeline);
		TopBar(f, r.top_bar);
		int from, to;
		OutlinePanel(f, r.outline, from, to);
		ToastLayer(f, r.toasts, in.time);
		MainMenuPopup(f);
		Tooltips(ctx);
		ctx.EndFrame();
	}
	SoftDraw(ctx.Draw(), *c.atlas, c.width, c.height, c.pixels);
	SoftDraw(ctx.Overlay(), *c.atlas, c.width, c.height, c.pixels);
}

}   // namespace panels_scene
