// Definitions of the layout and the shared helpers of ui/TasEdPanels.h. Compiled once per program,
// after the toolkit's .inl files and before the other panels' .inl files.

#include "TasEdPanels.h"

namespace tased {

SPanelState& PanelState()
{
	static SPanelState state;          // static storage is zeroed: nothing dragged, no toasts
	return state;
}

void ResetPanelState()
{
	SPanelState& s = PanelState();
	s.drag_active = false; s.drag_node = -1; s.drag_x = s.drag_y = 0; s.drag_moved = false; s.drag_cancelled = false;
	s.toast_texts.clear(); s.toast_dots.clear(); s.toast_started.clear(); s.toast_stay.clear();
	s.script_text_clicked = false;
	s.menu_closed_by_press = false; s.menu_transport = false; s.menu_loop_on = false;
	s.menu_left_out = 0; s.menu_snap.clear(); s.menu_camera.clear(); s.menu_speed.clear(); s.menu_prediction.clear(); s.menu_playing = s.menu_can_undo = s.menu_can_redo = s.menu_read_only = false;
	s.tl_scrub = false; s.tl_scrub_tick = 0; s.tl_pan = false; s.tl_pan_x = 0; s.tl_pip_down = false; s.tl_pip_node = -1; s.tl_pip_moved = false; s.tl_flag_down = false; s.tl_flag_moved = false; s.tl_flag_grab = 0;
	s.tl_pip_tick = 0; s.tl_pip_delta = 0; s.tl_pip_draggable = false; s.tl_flag_tick = 0; ++s.tl_generation;
	s.tl_seen = false; s.tl_seen_playhead = 0; s.tl_extent = 0;
	const ui::SRect none = { 0, 0, 0, 0 };
	s.ins_group_open = false; s.ins_repeat_id = 0; s.ins_repeat_next = 0; s.ins_chip_down = false; s.ins_chip_item = -1; s.ins_chip_x = s.ins_chip_y = 0; s.ins_chip_moved = false; s.ins_content_h = 0;
	s.ins_trigger = s.ins_count_minus = s.ins_count_plus = none;
	for (int i = 0; i < 4; ++i) s.ins_yaw_step[i] = none;
	for (int i = 0; i < 10; ++i) s.ins_keys[i] = none;
	for (int i = 0; i < 8; ++i) s.ins_fields[i] = none;
	for (int i = 0; i < eTabCount; ++i) s.pal_scroll[i] = 0;
	s.pal_double_id = 0; s.pal_dragged = false; s.pal_press_shift = false; s.pal_tile_rects.clear(); s.pal_tile_ids.clear();
	s.ins_dial = s.ins_label = s.ins_strafebot = s.ins_add_wait = none;
	s.ins_strafebot_shown = -1;
	for (int i = 0; i < 3; ++i) s.ins_look[i] = none;
	s.ins_chip_rects.clear(); s.ins_chip_items.clear();
	s.ins_group_refused = false;
	s.ins_edit_item = -1; s.ins_edit_text.clear(); s.ins_edit_revision = 0; s.ins_edit_focus = false;
	s.pal_right_down = false; s.pal_right_x = s.pal_right_y = 0; s.pal_right_moved = false;
	s.st_tab = eStatsSummary; s.st_row_rects.clear(); s.st_row_nodes.clear();
	s.st_snapshots.clear(); s.st_snapshot_names.clear(); s.st_snapshot_hashes.clear(); s.st_snapshot_finishes.clear();
	s.cmp_source = -1; s.cmp_snapshot = -1; s.cmp_path.Clear(); s.cmp_name.clear(); s.cmp_hash = 0; s.cmp_comparable = false; ++s.cmp_generation; s.cmp_finish = -1;
	s.cmp_lead.clear(); s.cmp_lead_valid = false;
}

void PanelToast(SFrameContext& f, const std::string& text_utf8, int kind)
{
	using namespace ui;
	SPanelState& s = PanelState();
	std::string shown;
	Utf8ToCp1251(text_utf8, shown);
	s.toast_texts.push_back(shown);
	s.toast_dots.push_back(kind == 1 ? kVerified : kind == 2 ? kWarning : kind == 3 ? kError : kAccent);
	s.toast_started.push_back(f.c ? f.c->Input().time : 0.0);
	s.toast_stay.push_back(kind == 3 ? kToastErrorSeconds : kToastInfoSeconds);
}

bool ComparisonShown()
{
	const SPanelState& s = PanelState();
	return s.cmp_source >= 0 && s.cmp_comparable && s.cmp_path.Size() > 0;
}

namespace layout_detail {

inline ui::SRect Empty(float x, float y) { ui::SRect r = { x, y, x, y }; return r; }
inline float Px(float reference, float scale) { return ui::Snap(reference * scale); }

}   // namespace layout_detail

float TopBarHeight(float scale)
{
	const float h = layout_detail::Px(ui::kTopBarH, scale);
	return h > ui::kTopBarMinH ? h : ui::kTopBarMinH;
}

ETopBarAction TopBarActionOf(EMenuAction action)
{
	switch (action)
	{
	case eMenuSave: return eTopSave;
	case eMenuStop: return eTopStop;
	case eMenuLoop: return eTopLoop;
	case eMenuCycleSnap: return eTopCycleSnap;
	case eMenuCycleCamera: return eTopCycleCamera;
	case eMenuCycleSpeed: return eTopCycleSpeed;
	case eMenuVerify: return eTopVerify;
	case eMenuLiveRun: return eTopLiveRun;
	case eMenuUndo: return eTopUndo;
	case eMenuRedo: return eTopRedo;
	case eMenuToStart: return eTopToStart;
	case eMenuStepBack: return eTopStepBack;
	case eMenuPlayPause: return eTopPlayPause;
	case eMenuStepForward: return eTopStepForward;
	case eMenuToEnd: return eTopToEnd;
	default: return eTopNone;
	}
}

void LayoutPanels(float screen_w, float screen_h, float scale, const SViewState& view, bool something_selected, SPanelRects& out)
{
	using namespace ui;
	using namespace layout_detail;
	const float gap = Px(kGap, scale), bar_h = TopBarHeight(scale);
	const bool shown = !view.panels_hidden;
	out.top_bar = MakeRect(0, 0, screen_w, bar_h);

	// The bottom rows: the timeline, and above it the palette.
	out.timeline = Empty(gap, screen_h - gap);
	if (shown)
	{
		const float h = Px(kTimelineH, scale);
		out.timeline = MakeRect(gap, screen_h - gap - h, screen_w - gap * 2, h);
	}
	const bool timeline_shown = Height(out.timeline) > 0 && Width(out.timeline) > 0;
	out.palette = Empty(gap, timeline_shown ? out.timeline.y0 - Px(kPaletteTimelineGap, scale) : screen_h - gap);
	if (shown && view.show_palette && timeline_shown)
	{
		const float h = Px(kPaletteH, scale);
		out.palette = MakeRect(gap, out.timeline.y0 - Px(kPaletteTimelineGap, scale) - h, screen_w - gap * 2, h);
	}
	const bool palette_shown = Height(out.palette) > 0 && Width(out.palette) > 0;

	// The side panels reach down to the palette, or to the timeline when there is no palette.
	const float top = bar_h + gap;
	const float bottom = palette_shown ? out.palette.y0 - gap : timeline_shown ? out.timeline.y0 - gap : screen_h - gap;
	const bool room = bottom > top;
	out.outline = Empty(gap, top);
	out.inspector = Empty(screen_w - gap, top);
	if (shown && room && view.show_outline) out.outline = MakeRect(gap, top, Px(kOutlineW, scale), bottom - top);
	if (shown && room && view.show_inspector && something_selected)
	{
		const float w = Px(kInspectorW, scale);
		out.inspector = MakeRect(screen_w - gap - w, top, w, bottom - top);
	}
	// The statistics drawer: at the left above the palette, the outline above it.
	out.stats = Empty(gap, bottom);
	if (shown && room && view.show_stats)
	{
		const float right = Width(out.inspector) > 0 ? out.inspector.x0 : screen_w;
		// The drawer's text never gets smaller than kMinFontPx: below the scale at which its small font
		// reaches that size the drawer stays as wide as there.
		const float text_scale = kMinFontPx / kFontPx[eFontSmall];
		float w = Px(kStatsW, scale > text_scale ? scale : text_scale);
		const float most = right - gap * 2 - Px(kStatsWorldMinW, scale);
		if (w > most) w = Snap(most);
		float h = Px(kStatsH, scale);
		if (h > bottom - top) h = bottom - top;
		if (w >= Px(kStatsMinW, scale) && h > 0)
		{
			out.stats = MakeRect(gap, bottom - h, w, h);
			if (Width(out.outline) > 0)
			{
				const float outline_bottom = out.stats.y0 - gap;
				if (outline_bottom - top >= Px(kStatsOutlineMinH, scale)) out.outline.y1 = outline_bottom;
				else out.outline = Empty(gap, top);
			}
		}
	}
	const bool outline_shown = Width(out.outline) > 0, inspector_shown = Width(out.inspector) > 0;
	const bool stats_shown = Width(out.stats) > 0;

	// What is left is the world; hidden panels have given their space to it.
	float world_x0 = outline_shown ? out.outline.x1 + gap : 0.f;
	if (stats_shown && out.stats.x1 + gap > world_x0) world_x0 = out.stats.x1 + gap;
	SRect world = { world_x0, bar_h, inspector_shown ? out.inspector.x0 - gap : screen_w,
	                palette_shown ? out.palette.y0 - gap : timeline_shown ? out.timeline.y0 - gap : screen_h };
	out.world = world;

	// The toasts: a band under the top bar, centred on the screen, as wide as the world allows. When
	// that is narrower than kToastMinW, the band lies at the bottom of the world, as wide as it; when
	// even the world is narrower, the band takes the screen's width under the top bar.
	const float least = Px(kToastMinW, scale);
	float left = world.x0 > screen_w - world.x1 ? world.x0 : screen_w - world.x1;
	if (left > screen_w * 0.5f) left = screen_w * 0.5f;
	float band_h = Px((kToastH + kToastSpacing) * (float)kToastMax, scale);
	const float y0 = bar_h + gap;
	if (y0 + band_h > world.y1) band_h = world.y1 > y0 ? world.y1 - y0 : 0;
	SRect toasts = { left, y0, screen_w - left, y0 + band_h };
	if (Width(toasts) < least && Width(world) >= least) toasts = MakeRect(world.x0, world.y1 - band_h, Width(world), band_h);     // Toasts centres each toast in it
	else if (Width(toasts) < least) toasts = MakeRect(0, y0, screen_w, band_h);
	out.toasts = toasts;
}

// The code page of the toolkit's text is Windows-1251, mapped in full (No, the typographic quotes,
// the dashes, the euro and the trade mark sign included); a character outside it becomes '?'.
// The code points of Windows-1251 0x80 to 0xBF (0x98 is not used there).
const unsigned short kCp1251High[64] = {
	0x0402, 0x0403, 0x201A, 0x0453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC, 0x2030, 0x0409, 0x2039, 0x040A, 0x040C, 0x040B, 0x040F,
	0x0452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0xFFFD, 0x2122, 0x0459, 0x203A, 0x045A, 0x045C, 0x045B, 0x045F,
	0x00A0, 0x040E, 0x045E, 0x0408, 0x00A4, 0x0490, 0x00A6, 0x00A7, 0x0401, 0x00A9, 0x0404, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x0407,
	0x00B0, 0x00B1, 0x0406, 0x0456, 0x0491, 0x00B5, 0x00B6, 0x00B7, 0x0451, 0x2116, 0x0454, 0x00BB, 0x0458, 0x0405, 0x0455, 0x0457,
};

void Utf8ToCp1251(const std::string& in, std::string& out)
{
	out.clear();
	for (size_t i = 0; i < in.size(); )
	{
		const unsigned char b0 = (unsigned char)in[i];
		unsigned cp = b0;
		size_t len = 1;
		if (b0 >= 0xF0 && i + 3 < in.size()) { cp = 0xFFFD; len = 4; }
		else if (b0 >= 0xE0 && i + 2 < in.size()) { cp = ((b0 & 0x0Fu) << 12) | (((unsigned char)in[i + 1] & 0x3Fu) << 6) | ((unsigned char)in[i + 2] & 0x3Fu); len = 3; }
		else if (b0 >= 0xC0 && i + 1 < in.size()) { cp = ((b0 & 0x1Fu) << 6) | ((unsigned char)in[i + 1] & 0x3Fu); len = 2; }
		else if (b0 >= 0x80) cp = 0xFFFD;
		i += len;
		unsigned char ch = '?';
		if (cp < 0x80) ch = (unsigned char)cp;
		else if (cp >= 0x0410 && cp <= 0x044F) ch = (unsigned char)(0xC0 + (cp - 0x0410));
		else
			for (int k = 0; k < 64; ++k) if (kCp1251High[k] == cp && cp != 0xFFFD) { ch = (unsigned char)(0x80 + k); break; }
		out += (char)ch;
	}
}

bool Cp1251Keeps(const std::string& utf8)
{
	std::string cp, back;
	Utf8ToCp1251(utf8, cp);
	Cp1251ToUtf8(cp, back);
	return back == utf8;
}

// The reverse of Utf8ToCp1251, for text that the toolkit's fields give to the document.
void Cp1251ToUtf8(const std::string& in, std::string& out)
{
	out.clear();
	for (size_t i = 0; i < in.size(); ++i)
	{
		const unsigned char ch = (unsigned char)in[i];
		unsigned cp = '?';
		if (ch < 0x80) cp = ch;
		else if (ch >= 0xC0) cp = 0x0410 + (ch - 0xC0);
		else if (kCp1251High[ch - 0x80] != 0xFFFD) cp = kCp1251High[ch - 0x80];
		if (cp < 0x80) out += (char)cp;
		else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
		else { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
	}
}

}
