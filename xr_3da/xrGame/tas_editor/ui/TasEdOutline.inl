// Definitions of the outline panel of ui/TasEdPanels.h. Compiled once per program, after
// TasEdLayout.inl.

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "TasEdPanels.h"

namespace tased {

namespace outline_detail {

inline bool Selected(const SViewState& view, int node)
{
	for (size_t i = 0; i < view.selected_nodes.size(); ++i) if (view.selected_nodes[i] == node) return true;
	return false;
}

// A row without a tick: "missed" once the path stands, "not yet" while the simulation runs and its
// front has not reached the row (waits resolve in order, so every row without a tick lies ahead of it).
inline void TickText(const SNodeView& nv, bool simulating, std::string& out)
{
	char buffer[32];
	if (!nv.reached || nv.tick < 0) { out = simulating ? "not yet" : "missed"; return; }
	snprintf(buffer, sizeof(buffer), "%d", nv.tick);
	out = buffer;
}

}   // namespace outline_detail

int OutlinePanel(SFrameContext& f, const ui::SRect& r, int& out_reorder_from, int& out_reorder_to)
{
	using namespace ui;
	using namespace outline_detail;
	out_reorder_from = out_reorder_to = -1;
	CContext& c = *f.c;
	CDrawList& d = c.Draw();
	SPanelState& state = PanelState();
	if (Width(r) <= 0 || Height(r) <= 0) return -1;
	Panel(c, r);

	const SInput& in = c.Input();
	const std::vector<SNodeView> none;
	const std::vector<SNodeView>& rows = f.nodes ? *f.nodes : none;
	const int count = (int)rows.size();
	c.PushId("outline");

	const float pad_x = c.Px(kOutlinePadX), pad_y = c.Px(kOutlinePadY);
	SRect inner = { r.x0 + pad_x, r.y0 + pad_y, r.x1 - pad_x, r.y1 - pad_y };
	SRect caption = CutTop(inner, c.Px(kOutlineCaptionH));
	caption.x0 += c.Px(kOutlineCaptionPadX);
	const SRect text_button = CutRight(caption, Height(caption));      // a square at the caption's right end: it opens the script text window (the rows do not move)
	Caption(c, caption, "Outline");
	if (IconButton(c, text_button, eIconText, "Edit script text")) state.script_text_clicked = true;

	// Rows are as high as the mockup draws them, or as two lines of text need.
	const float title_h = d.LineHeight(eFontBody), detail_h = d.LineHeight(eFontSmall);
	float row_h = c.Px(kRowH);
	if (title_h + detail_h + c.Px(kOutlineRowPadY) * 2 > row_h) row_h = Snap(title_h + detail_h + c.Px(kOutlineRowPadY) * 2);
	const float step = row_h + c.Px(kOutlineRowGap);
	const float content_h = count > 0 ? step * count - c.Px(kOutlineRowGap) : 0.f;

	// The tick column is as wide as the widest tick of any row, the number column as the widest
	// row number; the title begins after both its own column and the number.
	std::vector<std::string> ticks(rows.size());
	float tick_w = 0;
	SStatusView status;
	if (f.model) f.model->Status(status);
	const bool simulating = f.model && status.status == eStatusSimulating;
	for (int i = 0; i < count; ++i)
	{
		TickText(rows[i], simulating, ticks[i]);
		const float w = d.TextWidth(eFontSmall, ticks[i].c_str());
		if (w > tick_w) tick_w = Snap(w);
	}
	char widest[16];
	snprintf(widest, sizeof(widest), "%d", count);
	const float index_w = Snap(d.TextWidth(eFontSmall, widest));
	float text_x = c.Px(kOutlineTextX);
	if (c.Px(kOutlineIndexX) + index_w + c.Px(kOutlineTextGap) > text_x) text_x = c.Px(kOutlineIndexX) + index_w + c.Px(kOutlineTextGap);

	float scroll = 0;
	int clicked_node = -1, hovered_node = -1;
	int pressed_index = -1;
	const bool scrolling = BeginScroll(c, inner, "rows", content_h, scroll);
	// The list moves by whole rows, so that no row is cut in half under the caption, except at
	// its very end. While it scrolls, the rows end before the thumb.
	const float most = content_h - Height(inner) > 0 ? content_h - Height(inner) : 0.f;
	if (scroll < most - 0.5f) scroll = floorf(scroll / step + 0.5f) * step;
	if (scroll > most) scroll = most;
	const float rows_x1 = most > 0 ? inner.x1 - c.Px(kScrollBarW) - c.Px(kScrollTrackRight) - c.Px(kOutlineThumbGap) : inner.x1;
	bool escape = false;
	for (int k = 0; k < in.key_count; ++k) if (in.keys[k] == eKeyEscape) escape = true;
	if (scrolling)
	{
		for (int i = 0; i < count; ++i)
		{
			const SNodeView& nv = rows[i];
			const float y = inner.y0 - scroll + step * i;
			if (y + row_h <= inner.y0 || y >= inner.y1) continue;
			const SRect row = { inner.x0, y, rows_x1, y + row_h };
			const bool selected = Selected(*f.view, nv.node);
			bool double_click = false;
			const Id id = c.MakeId("row", nv.node);
			if (ListRow(c, row, id, selected, double_click)) clicked_node = nv.node;
			if (c.PointerIn(row)) hovered_node = nv.node;
			if (c.Pressed(id) && nv.node != 0)           // the start row cannot be moved
			{
				state.drag_active = true; state.drag_node = nv.node; state.drag_x = c.PressX(); state.drag_y = c.PressY(); state.drag_moved = false; state.drag_cancelled = false;
			}
			if (state.drag_active && state.drag_moved && !state.drag_cancelled && nv.node == state.drag_node)
				d.RoundRect(row, c.Px(kRadiusField), WithAlpha(kAccent, kChipFill));          // the row that is carried
			if (nv.node == state.drag_node) pressed_index = i;

			const Color side = selected ? kAccentText : kTextDim;
			const float mid = (row.y0 + row.y1) * 0.5f;
			d.Circle(row.x0 + c.Px(kOutlineDotX), Snap(mid), c.Px(kOutlineDotR), nv.color);
			char number[16];
			snprintf(number, sizeof(number), "%d", i + 1);
			d.TextIn(eFontSmall, MakeRect(row.x0 + c.Px(kOutlineIndexX), row.y0, index_w, Height(row)), -1, 0, side, number);
			const SRect tick_box = { row.x1 - c.Px(kOutlineTickPad) - tick_w, row.y0, row.x1 - c.Px(kOutlineTickPad), row.y1 };
			d.TextIn(eFontSmall, tick_box, 1, 0, (nv.reached && nv.tick >= 0) || simulating ? side : kError, ticks[i].c_str());

			// The title with its detail line under it ends where the tick's column begins.
			std::string title, detail;
			Utf8ToCp1251(nv.title, title); Utf8ToCp1251(nv.detail, detail);
			const SRect text = { row.x0 + text_x, row.y0, tick_box.x0 - c.Px(kOutlineTextGap), row.y1 };
			if (Width(text) > 0)
			{
				const float lines = title_h + (detail.empty() ? 0.f : detail_h);
				const float top = floorf(mid - lines * 0.5f);
				Label(c, MakeRect(text.x0, top, Width(text), title_h), eFontBody, kText, title.c_str());
				if (!detail.empty()) Label(c, MakeRect(text.x0, top + title_h, Width(text), detail_h), eFontSmall, side, detail.c_str());
			}
		}

		// A press on a row that moves on becomes a drag: it ends at the nearest gap between rows.
		if (state.drag_active)
		{
			for (int i = 0; i < count && pressed_index < 0; ++i) if (rows[i].node == state.drag_node) pressed_index = i;
			if (pressed_index < 0) state.drag_active = false;               // the row is gone
		}
		if (state.drag_active)
		{
			const float dx = in.mouse_x - state.drag_x, dy = in.mouse_y - state.drag_y, least = c.Px(kOutlineDragStart);
			if (in.mouse_valid && dx * dx + dy * dy > least * least) state.drag_moved = true;
			int gap_index = (int)floorf((in.mouse_y - inner.y0 + scroll) / step + 0.5f);
			if (gap_index < 1) gap_index = 1;                                // nothing goes before the start row
			if (gap_index > count) gap_index = count;
			if (escape && state.drag_moved) { state.drag_cancelled = true; c.UseKeys(); }        // Esc: the drag ends where it began
			const bool inside = in.mouse_valid && Contains(r, in.mouse_x, in.mouse_y);
			const bool changes = state.drag_moved && !state.drag_cancelled && inside && gap_index != pressed_index && gap_index != pressed_index + 1;
			if (in.released[0])
			{
				if (changes) { out_reorder_from = state.drag_node; out_reorder_to = rows[gap_index - 1].node; }
				if (state.drag_moved) clicked_node = -1;                      // a drop (also one outside, or a cancelled one) is not a click
				state.drag_active = false;
			}
			else if (!in.down[0]) state.drag_active = false;
			else if (changes)
			{
				const float line = c.Px(kDropLine), y = Snap(inner.y0 - scroll + step * gap_index - c.Px(kOutlineRowGap) * 0.5f - line * 0.5f);
				d.RoundRect(MakeRect(inner.x0, y, Width(inner), line), line * 0.5f, kAccent);
			}
		}
	}
	EndScroll(c);
	c.PopId();
	if (in.mouse_valid && Contains(r, in.mouse_x, in.mouse_y)) f.view->hot_node = hovered_node;
	return clicked_node;
}

}
