// Preview page "settings_page": the menu's settings page (spec 11.1, 11.4, X4) open under the top
// bar, with grid step 0.25 m and verify on save off chosen, over the stand-in world and the panels
// as empty glass.
#define _CRT_SECURE_NO_WARNINGS
#include "panels_common.h"

TAS_PREVIEW_PAGE(settings_page)
{
	using namespace tased;
	using namespace tased::ui;
	using namespace tas_preview;
	ResetPanelState();
	CFakeModel model;
	model.Seek(412);
	model.SettingSet(0, 1);
	model.SettingSet(2, 1);
	SViewState view; DefaultViewState(view);
	view.menu_open = true; view.settings_open = true;
	std::vector<SNodeView> nodes;
	BuildNodeViews(model, nodes);

	panels_scene::DrawBackdrop(c);
	SoftRender(c.list, *c.atlas, c.width, c.height, kBackdropNone, c.pixels);
	SPanelRects r;
	LayoutPanels((float)c.width, (float)c.height, c.scale, view, false, r);

	CContext ctx;
	const double times[4] = { 10, 10.3, 10.6, 10.9 };
	for (int frame = 0; frame < 4; ++frame)
	{
		SInput in;
		memset(&in, 0, sizeof(in));
		in.time = times[frame];
		in.screen_w = (float)c.width; in.screen_h = (float)c.height; in.scale = c.scale;
		ctx.BeginFrame(in, c.atlas);
		SFrameContext f = { &ctx, &model, &view, &nodes };
		Panel(ctx, r.inspector); Panel(ctx, r.palette); Panel(ctx, r.timeline); Panel(ctx, r.outline);
		TopBar(f, r.top_bar);
		MainMenuPopup(f);
		ctx.EndFrame();
	}
	SoftDraw(ctx.Draw(), *c.atlas, c.width, c.height, c.pixels);
	SoftDraw(ctx.Overlay(), *c.atlas, c.width, c.height, c.pixels);
}
