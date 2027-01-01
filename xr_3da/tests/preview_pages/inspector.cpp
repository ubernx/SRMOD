// Preview pages of the inspector and the palette (spec 11, 11.3, X5, X6, X15): the demo script
// over a stand-in world with every panel drawn for real.
//   inspector_gate     the gate on tick 401 selected (yaw -35, W D), the Triggers tab
//   inspector_timer    the timer of 100 steps selected, the Keys tab with Forward armed
//   inspector_jump     the first strafe jump selected, the Macros tab with its option strip
//   inspector_gate_scrolled, inspector_timer_scrolled: the same with the inspector's content scrolled to
//                      its end (the label row with the Convert button)
//   inspector_readonly the gate of inspector_gate in a read-only script
//   palette_<tab>      the palette on each tab (triggers, keys, look, pulses, macros, console,
//                      measure), the pointer on a tile; palette_drag: a tile dragged over the world
#define _CRT_SECURE_NO_WARNINGS
#include <string.h>
#include "panels_common.h"
#include "ui/TasEdPanels.h"

namespace {

using namespace tased;
using namespace tas_preview;

class CReadOnlyModel : public CFakeModel {
public:
	SDocument doc;
	CReadOnlyModel() { doc = CFakeModel::Document(); doc.read_only = true; doc.read_only_reason = "the file is open in another editor"; }
	virtual const SDocument& Document() const { return doc; }
};

enum ESelect { eSelectGate, eSelectTimer, eSelectJump, eSelectNone };

struct SPage { ESelect select; int tab; int armed; bool read_only; int hover_tile; bool dragging; bool scrolled; };

void Render(SCanvas& c, const SPage& page)
{
	ResetPanelState();
	CReadOnlyModel ro;
	CFakeModel plain;
	CFakeModel& model = page.read_only ? (CFakeModel&)ro : plain;
	model.Seek(412);
	SViewState view; DefaultViewState(view);
	view.palette_tab = page.tab;
	view.armed_element = page.armed;
	view.jump_keys = 3; view.jump_side = 2; view.jump_keys_this_jump_only = true;
	std::vector<SNodeView> nodes;
	BuildNodeViews(model, nodes);
	for (size_t i = 0; i < nodes.size(); ++i)
	{
		const SNodeView& v = nodes[i];
		if (page.select == eSelectGate && !v.is_jump && v.title == "Gate" && v.detail.find("-35") != std::string::npos) view.selected_nodes.push_back(v.node);
		if (page.select == eSelectTimer && !v.is_jump && v.title == "Timer 100 steps") view.selected_nodes.push_back(v.node);
		if (page.select == eSelectJump && v.is_jump && v.strafed && view.selected_nodes.empty()) view.selected_nodes.push_back(v.node);
	}

	panels_scene::DrawBackdrop(c);
	SoftRender(c.list, *c.atlas, c.width, c.height, kBackdropNone, c.pixels);
	SPanelRects r;
	LayoutPanels((float)c.width, (float)c.height, c.scale, view, !view.selected_nodes.empty(), r);

	CContext ctx;
	SDragPayload drag = { false, -1, 0, 0 };
	float mouse_x = -100, mouse_y = -100;
	const double times[6] = { 10, 10.3, 10.6, 10.9, 11.2, 11.5 };
	for (int frame = 0; frame < 6; ++frame)
	{
		SInput in;
		memset(&in, 0, sizeof(in));
		in.time = times[frame];
		in.screen_w = (float)c.width; in.screen_h = (float)c.height; in.scale = c.scale;
		in.mouse_valid = mouse_x > 0; in.mouse_x = mouse_x; in.mouse_y = mouse_y;
		if (page.scrolled) { in.mouse_valid = true; in.mouse_x = (r.inspector.x0 + r.inspector.x1) * 0.5f; in.mouse_y = (r.inspector.y0 + r.inspector.y1) * 0.5f; in.wheel = -20.f; }   // the content scrolled to its end: the label row (Convert) in view
		if (page.dragging && frame >= 2) { in.down[0] = true; in.pressed[0] = frame == 2; }
		ctx.BeginFrame(in, c.atlas);
		SFrameContext f = { &ctx, &model, &view, &nodes };
		TopBar(f, r.top_bar);
		int from, to, clicked;
		OutlinePanel(f, r.outline, from, to);
		STimelineResult result;
		TimelinePanel(f, r.timeline, result);
		PalettePanel(f, r.palette, drag, clicked);
		InspectorPanel(f, r.inspector, &drag);
		Tooltips(ctx);
		ctx.EndFrame();
		// The pointer goes to its tile once the tiles are known; a drag then leaves for the world.
		const SPanelState& s = PanelState();
		if (page.hover_tile >= 0 && frame == 0)
			for (size_t k = 0; k < s.pal_tile_ids.size(); ++k)
				if (s.pal_tile_ids[k] == page.hover_tile) { mouse_x = (s.pal_tile_rects[k].x0 + s.pal_tile_rects[k].x1) * 0.5f; mouse_y = (s.pal_tile_rects[k].y0 + s.pal_tile_rects[k].y1) * 0.5f; }
		if (page.dragging && frame >= 3) { mouse_x = c.P(820) + c.P(40) * (float)(frame - 3); mouse_y = c.P(560); }
	}
	SoftDraw(ctx.Draw(), *c.atlas, c.width, c.height, c.pixels);
	SoftDraw(ctx.Overlay(), *c.atlas, c.width, c.height, c.pixels);
}

void Page(SCanvas& c, ESelect select, int tab, int armed, bool read_only, int hover_tile, bool dragging, bool scrolled = false)
{
	const SPage page = { select, tab, armed, read_only, hover_tile, dragging, scrolled };
	Render(c, page);
}

}   // namespace

TAS_PREVIEW_PAGE(inspector_gate) { Page(c, eSelectGate, eTabTriggers, -1, false, -1, false); }
TAS_PREVIEW_PAGE(inspector_timer) { Page(c, eSelectTimer, eTabKeys, eElForward, false, -1, false); }
TAS_PREVIEW_PAGE(inspector_jump) { Page(c, eSelectJump, eTabMacros, -1, false, -1, false); }
TAS_PREVIEW_PAGE(inspector_gate_scrolled) { Page(c, eSelectGate, eTabTriggers, -1, false, -1, false, true); }
TAS_PREVIEW_PAGE(inspector_timer_scrolled) { Page(c, eSelectTimer, eTabKeys, eElForward, false, -1, false, true); }
TAS_PREVIEW_PAGE(inspector_readonly) { Page(c, eSelectGate, eTabTriggers, -1, true, -1, false); }
TAS_PREVIEW_PAGE(palette) { Page(c, eSelectNone, eTabTriggers, eElGate, false, eElTimerMs, false); }
TAS_PREVIEW_PAGE(palette_triggers) { Page(c, eSelectNone, eTabTriggers, -1, false, eElTimerMs, false); }
TAS_PREVIEW_PAGE(palette_keys) { Page(c, eSelectNone, eTabKeys, eElAutosprint, false, eElFire, false); }
TAS_PREVIEW_PAGE(palette_look) { Page(c, eSelectNone, eTabLook, -1, false, eElCursorX, false); }
TAS_PREVIEW_PAGE(palette_pulses) { Page(c, eSelectNone, eTabPulses, -1, false, eElUse, false); }
TAS_PREVIEW_PAGE(palette_macros) { Page(c, eSelectNone, eTabMacros, eElStrafeJump, false, -1, false); }
TAS_PREVIEW_PAGE(palette_console) { Page(c, eSelectNone, eTabConsole, -1, false, eElStrafebotOn, false); }
TAS_PREVIEW_PAGE(palette_measure) { Page(c, eSelectNone, eTabMeasure, eElSplit, false, -1, false); }
TAS_PREVIEW_PAGE(palette_drag) { Page(c, eSelectGate, eTabKeys, -1, false, eElForward, true); }
