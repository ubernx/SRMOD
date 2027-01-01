// Definitions of the palette panel of ui/TasEdPanels.h. Compiled once per program, after
// TasEdInspector.inl.

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "TasEdPanels.h"

namespace tased {

namespace palette_detail {

// A tile as wide as kTileW, or as its label needs.
inline float TileWidth(ui::CContext& c, const SElement& e)
{
	using namespace ui;
	const float text = c.Draw().TextWidth(eFontSmall, e.label) + c.Px(kTileLabelPadX) * 2;
	const float w = c.Px(kTileW);
	return text > w ? Snap(text) : w;
}

inline void DrawTile(ui::CContext& c, ui::CDrawList& d, const ui::SRect& t, const SElement& e, ui::Color tint, float hot, bool armed, float alpha)
{
	using namespace ui;
	const float radius = c.Px(kRadiusWidget);
	const float fill = armed ? kTileFillArmed : kTileFill + (kTileFillHot - kTileFill) * hot;
	d.RoundRect(t, radius, WithAlpha(tint, fill * alpha));
	d.RoundRectLine(t, radius, armed ? c.Px(kTileLineArmed) : 1, WithAlpha(tint, (armed ? 1.f : kTileLine + (kTileLineHot - kTileLine) * hot) * alpha));
	const float icon = c.Px(kIconPx), line_h = d.LineHeight(eFontSmall), gap = c.Px(kTileIconGap);
	const float top = Snap((t.y0 + t.y1 - icon - gap - line_h) * 0.5f);
	d.Icon(e.icon, (t.x0 + t.x1) * 0.5f, top + icon * 0.5f, icon, WithAlpha(tint, alpha));
	const SRect text = { t.x0 + c.Px(kTileLabelPadX) * 0.5f, top + icon + gap, t.x1 - c.Px(kTileLabelPadX) * 0.5f, top + icon + gap + line_h };
	d.TextIn(eFontSmall, text, 0, 0, WithAlpha(kText, alpha), e.label);
	if (e.ends_prediction)                     // spec 7.6: placing it ends the frozen-world prediction
	{
		// On a dark rim, so that the amber dot reads on every category's tint.
		const float mx = t.x1 - c.Px(kTileMarkInset), my = t.y0 + c.Px(kTileMarkInset);
		d.Circle(mx, my, c.Px(kTileMarkR) + kTileMarkRim * c.Scale(), WithAlpha(kOnAccent, alpha));
		d.Circle(mx, my, c.Px(kTileMarkR), WithAlpha(kWarning, alpha));
	}
}

// Segmented controls with a caption above them; returns the width they take.
inline float StripWidth(ui::CContext& c, const char* const* labels, int count)
{
	float w = 0;
	for (int i = 0; i < count; ++i) { const float t = c.Draw().TextWidth(ui::eFontSmall, labels[i]) + c.Px(ui::kStripSegmentPadX) * 2; if (t > w) w = t; }
	return ui::Snap(w * count);
}

}   // namespace palette_detail

void PalettePanel(SFrameContext& f, const ui::SRect& r, SDragPayload& drag, int& out_double_clicked_element)
{
	using namespace ui;
	using namespace palette_detail;
	CContext& c = *f.c;
	SPanelState& s = PanelState();
	const SInput& in = c.Input();
	out_double_clicked_element = -1;
	if (drag.active && !in.down[0] && !in.released[0]) drag.active = false;    // the frame after the drop
	s.pal_tile_rects.clear(); s.pal_tile_ids.clear();
	if (!f.view) return;
	SViewState& view = *f.view;
	// Shift at the press of the left button decides a tile's click with the Shift of its release
	// (the play test's P27: Shift and the button let go in either order).
	if (in.pressed[0]) s.pal_press_shift = in.shift;

	// Esc or a right click disarms; a right drag (looking around, spec 11.8) keeps the tile armed.
	if (in.pressed[1]) { s.pal_right_down = true; s.pal_right_x = in.mouse_x; s.pal_right_y = in.mouse_y; s.pal_right_moved = false; }
	if (s.pal_right_down && in.mouse_valid)
	{
		const float dx = in.mouse_x - s.pal_right_x, dy = in.mouse_y - s.pal_right_y, least = c.Px(kPaletteDragStart);
		if (dx * dx + dy * dy > least * least) s.pal_right_moved = true;
	}
	bool right_click = false;
	if (s.pal_right_down && (in.released[1] || !in.down[1])) { right_click = in.released[1] && !s.pal_right_moved; s.pal_right_down = false; }
	if (view.armed_element >= 0)
	{
		bool escape = right_click;
		for (int k = 0; k < in.key_count; ++k) if (in.keys[k] == eKeyEscape && !c.KeysTaken()) escape = true;
		if (escape) { view.armed_element = -1; view.armed_sticky = false; }
	}
	const bool read_only = f.model && f.model->Document().read_only;
	std::string read_only_reason;
	if (read_only)
	{
		Utf8ToCp1251(f.model->Document().read_only_reason.empty() ? std::string("The script is read-only") : "Read-only: " + f.model->Document().read_only_reason, read_only_reason);
		view.armed_element = -1; view.armed_sticky = false; drag.active = false;
	}
	if (view.palette_tab < 0 || view.palette_tab >= eTabCount) view.palette_tab = 0;

	if (Width(r) > 0 && Height(r) > 0)
	{
		CDrawList& d = c.Draw();
		Panel(c, r);
		c.PushId("palette");
		SRect inner = { r.x0 + c.Px(kPalettePadX), r.y0 + c.Px(kPalettePadY), r.x1 - c.Px(kPalettePadX), r.y1 - c.Px(kPalettePadY) };

		// Tabs, and the hint at the right of them.
		SRect tabs_row = CutTop(inner, TextRowHeightAtLeast(c, c.Px(kTabH), eFontSmall));        // as high as the grown tabs
		const char* labels[eTabCount]; Color colors[eTabCount];
		float tabs_w = 0;
		for (int t = 0; t < eTabCount; ++t)
		{
			labels[t] = ElementTabLabel((EElementTab)t); colors[t] = ElementTabColor((EElementTab)t);
			tabs_w += Snap(d.TextWidth(eFontSmall, labels[t]) + c.Px(kTabPadX) * 2) + (t ? c.Px(kTabGap) : 0);
		}
		Tabs(c, tabs_row, labels, colors, eTabCount, view.palette_tab);
		{
			char hint[160];
			const int armed = view.armed_element;
			if (armed >= 0 && armed < ElementCount())
				snprintf(hint, sizeof(hint), "Click a node, the world or the timeline to place %s \xB7 Esc cancels", Element(armed).label);
			else snprintf(hint, sizeof(hint), "Drag an element into the world, onto the timeline or onto a node");
			const float room = Width(tabs_row) - tabs_w - c.Px(kPaletteHintGap);
			float w = d.TextWidth(eFontSmall, hint);
			if (w > room && armed >= 0) { snprintf(hint, sizeof(hint), "Placing %s \xB7 Esc cancels", Element(armed).label); w = d.TextWidth(eFontSmall, hint); }
			if (w <= room) d.TextIn(eFontSmall, tabs_row, 1, 0, armed >= 0 ? kAccentText : kTextDim, hint);    // dropped when there is no room
		}
		CutTop(inner, c.Px(kPaletteRowGap));
		SRect row = inner;

		// The option strip of the Macros tab, at the right end.
		const EElementTab tab = (EElementTab)view.palette_tab;
		if (tab == eTabMacros)
		{
			static const char* const kKeys[6] = { "none", "W", "W+A", "W+D", "A", "D" };
			static const char* const kSides[3] = { "Left", "Auto", "Right" };
			static const char* const kScope[2] = { "This jump", "From here" };
			const float wk = StripWidth(c, kKeys, 6), ws = StripWidth(c, kSides, 3), wc = StripWidth(c, kScope, 2), g = c.Px(kStripGap);
			const float total = wk + ws + wc + g * 2;
			if (total <= Width(row) * kPaletteStripShare)
			{
				SRect strip = CutRight(row, total);
				CutRight(row, g);
				const float cap_h = d.LineHeight(eFontSmall), seg_h = c.Px(kChipH);
				const float top = Snap((strip.y0 + strip.y1 - cap_h - c.Px(kStripCaptionGap) - seg_h) * 0.5f);
				const float widths[3] = { wk, ws, wc };
				const char* const captions[3] = { "Keys", "Side", "Keys held" };
				float x = strip.x0;
				for (int k = 0; k < 3; ++k)
				{
					Caption(c, MakeRect(x, top, widths[k], cap_h), captions[k]);
					const SRect seg = { x, top + cap_h + c.Px(kStripCaptionGap), x + widths[k], top + cap_h + c.Px(kStripCaptionGap) + seg_h };
					c.PushId("strip", k);
					if (k == 0) { int v = view.jump_keys >= 0 && view.jump_keys < 6 ? view.jump_keys : 0; if (Segmented(c, seg, kKeys, 6, v, v == 0 ? kTextDim : kCatMacro)) view.jump_keys = v; }     // "none" is not lit
					else if (k == 1)
					{
						int v = view.jump_side == 1 ? 0 : view.jump_side == 2 ? 2 : 1;
						if (Segmented(c, seg, kSides, 3, v, kWorldBot)) view.jump_side = v == 0 ? 1 : v == 2 ? 2 : 0;
					}
					else { int v = view.jump_keys_this_jump_only ? 0 : 1; if (Segmented(c, seg, kScope, 2, v, kCatMacro)) view.jump_keys_this_jump_only = v == 0; }
					c.PopId();
					x += widths[k] + g;
				}
			}
		}

		// The tiles of the tab, scrolled sideways when they do not fit.
		std::vector<int> ids; std::vector<float> widths;
		float content = 0;
		const float gap = c.Px(kTileGap);
		for (int i = 0; i < ElementCount(); ++i)
			if (Element(i).tab == tab) { ids.push_back(i); widths.push_back(TileWidth(c, Element(i))); content += widths.back() + (ids.size() > 1 ? gap : 0); }
		float& scroll = s.pal_scroll[tab];
		const bool overflow = content > Width(row);
		if (overflow)
		{
			const float arrow = c.Px(kPaletteArrowW);
			SRect left = CutLeft(row, arrow), right = CutRight(row, arrow);
			CutLeft(row, gap * 0.5f); CutRight(row, gap * 0.5f);
			const float most = content - Width(row);
			if (IconButton(c, left, eIconStepBack, "Scroll left", kText, scroll > 0)) scroll -= Width(row) * 0.5f;
			if (IconButton(c, right, eIconStepForward, "Scroll right", kText, scroll < most)) scroll += Width(row) * 0.5f;
			if (in.wheel != 0 && c.PointerIn(r) && !c.Toolkit().wheel_used) { scroll -= in.wheel * c.Px(kScrollStepPx); c.Toolkit().wheel_used = true; }
			if (scroll > most) scroll = most;
			if (scroll < 0) scroll = 0;
		}
		else scroll = 0;
		scroll = Snap(scroll);
		const float tile_h = c.Px(kTileH) < Height(row) ? c.Px(kTileH) : Height(row);
		const float ty = Snap((row.y0 + row.y1 - tile_h) * 0.5f);
		const Color tint = ElementTabColor(tab);
		if (read_only) c.PushDisabled(read_only_reason.c_str());      // no arming, no drag, no double click; the reason as the tooltip
		d.PushClip(row);
		c.Toolkit().scroll_views.push_back(row);                     // a row of tiles that scrolls sideways
		float x = row.x0 - scroll;
		for (size_t k = 0; k < ids.size(); ++k)
		{
			const SElement& e = Element(ids[k]);
			const SRect tile = { x, ty, x + widths[k], ty + tile_h };
			x += widths[k] + gap;
			if (tile.x1 <= row.x0 || tile.x0 >= row.x1) continue;
			const SRect hit = Intersect(tile, row);
			s.pal_tile_rects.push_back(hit); s.pal_tile_ids.push_back(e.id);
			const Id id = c.MakeId("tile", e.id);
			bool hovered = false, held = false;
			const bool clicked = c.Behave(id, hit, hovered, held);
			if (c.Pressed(id))
			{
				s.pal_dragged = false;
				drag.start_x = c.PressX(); drag.start_y = c.PressY();
				if (c.PressDouble())
				{
					// The element is applied at once and nothing stays armed (the first click of the
					// pair armed it); its new row becomes the selection (X5).
					s.pal_double_id = id;
					out_double_clicked_element = e.id;
					view.armed_element = -1; view.armed_sticky = false;
					if (!view.selected_nodes.empty())
					{
						const int select = ApplyElementOnNode(f, e.id, view.selected_nodes[0]);
						if (select >= 0) view.selected_nodes.assign(1, select);
					}
					else if (e.id != eElRuler) PanelToast(f, "Select a row first, or drag the tile where it goes", 0);     // no click is lost without a trace
				}
			}
			if (c.Active(id) && !drag.active && !s.pal_dragged && in.mouse_valid)
			{
				const float dx = in.mouse_x - drag.start_x, dy = in.mouse_y - drag.start_y, least = c.Px(kPaletteDragStart);
				if (dx * dx + dy * dy > least * least) { drag.active = true; drag.element_id = e.id; s.pal_dragged = true; }
			}
			if (clicked)
			{
				if (s.pal_double_id == id) s.pal_double_id = 0;               // the release of a double click
				else if (!s.pal_dragged)
				{
					const bool shift = in.shift || s.pal_press_shift;
					if (view.armed_element == e.id && !shift && !view.armed_sticky) { view.armed_element = -1; view.armed_sticky = false; }
					else { view.armed_element = e.id; view.armed_sticky = shift; }
				}
			}
			if (hovered && !held)
			{
				// What it writes, and the spec 7.6 mark explained.
				std::string tip = ElementTokenText(e.id);
				if (tip.empty()) tip = e.label;
				if (e.ends_prediction) tip += " \xB7 ends the frozen-world prediction";
				c.RequestTooltip(tip.c_str());
			}
			const float hot = c.Animate(id ^ 0x7A1Eu, hovered ? 1.f : 0.f, kHoverSeconds);
			DrawTile(c, d, tile, e, tint, hot, view.armed_element == e.id, 1.f);
			if (held && hovered) d.RoundRect(tile, c.Px(kRadiusWidget), kPressShade);
		}
		d.PopClip();
		if (read_only) c.PopDisabled();
		c.PopId();
	}

	// The dragged tile hangs below and right of the pointer in the overlay layer, so that the drop
	// point and what the world previews there stay in sight; over the world it is fainter.
	if (drag.active && in.mouse_valid && drag.element_id >= 0 && drag.element_id < ElementCount())
	{
		const SElement& e = Element(drag.element_id);
		const float w = TileWidth(c, e), h = c.Px(kTileH);
		const float x0 = Snap(in.mouse_x + c.Px(kTileGhostOffset)), y0 = Snap(in.mouse_y + c.Px(kTileGhostOffset));
		const SRect t = { x0, y0, x0 + w, y0 + h };
		const float alpha = Contains(r, in.mouse_x, in.mouse_y) ? kTileGhostAlpha : kTileGhostWorldAlpha;
		c.Overlay().RoundRect(t, c.Px(kRadiusWidget), WithAlpha(kPanelFill, alpha));
		DrawTile(c, c.Overlay(), t, e, ElementTabColor(e.tab), 1.f, true, alpha);
	}
}

}
