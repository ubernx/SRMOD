// Preview page "topbar_warnings": the top bar of topbar_outline at tick length 2 with two warnings
// of the model, the pointer resting on the warning chip so that its tooltip lists both, over the
// stand-in world. The other panels are left out.
#define _CRT_SECURE_NO_WARNINGS
#include "panels_common.h"

TAS_PREVIEW_PAGE(topbar_warnings)
{
	using namespace tased;
	using namespace tased::ui;
	using namespace tas_preview;
	ResetPanelState();
	CFakeModel model;
	model.Seek(412);
	model.info_lockstep = 2;
	model.info_warnings.push_back("tick length 2: the strafebot is exact only at tick length 1");
	model.info_warnings.push_back("also autostarts: bar_route_b");
	SViewState view; DefaultViewState(view);
	std::vector<SNodeView> nodes;
	BuildNodeViews(model, nodes);

	panels_scene::DrawBackdrop(c);
	SoftRender(c.list, *c.atlas, c.width, c.height, kBackdropNone, c.pixels);
	SPanelRects r;
	LayoutPanels((float)c.width, (float)c.height, c.scale, view, false, r);

	CContext ctx;
	const double times[4] = { 10, 10.3, 10.6, 10.9 };
	SRect chip = MakeRect(0, 0, 0, 0);
	for (int frame = 0; frame < 4; ++frame)
	{
		SInput in;
		memset(&in, 0, sizeof(in));
		in.time = times[frame];
		in.screen_w = (float)c.width; in.screen_h = (float)c.height; in.scale = c.scale;
		if (frame > 0)
		{
			in.mouse_valid = true;
			in.mouse_x = (chip.x0 + chip.x1) * 0.5f; in.mouse_y = (chip.y0 + chip.y1) * 0.5f;
		}
		ctx.BeginFrame(in, c.atlas);
		SFrameContext f = { &ctx, &model, &view, &nodes };
		STopBarRects t; TopBarLayout(f, r.top_bar, t);
		chip = t.warning;
		TopBar(f, r.top_bar);
		Tooltips(ctx);
		ctx.EndFrame();
	}
	SoftDraw(ctx.Draw(), *c.atlas, c.width, c.height, c.pixels);
	SoftDraw(ctx.Overlay(), *c.atlas, c.width, c.height, c.pixels);
}
