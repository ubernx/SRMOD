// Definitions of the main menu and the toast layer of ui/TasEdPanels.h. Compiled once per
// program, after TasEdLayout.inl.

#include <climits>
#include "TasEdPanels.h"

namespace tased {

namespace menu_detail {

// The settings page (spec 11.1, 11.4, X4) in the menu's panel, its right edge where the menu's is:
// a title row, one row per setting of the model (its label and a row of choices, the current one
// marked) and Back. The page knows no setting by name. Esc and Back return to the menu; a press
// outside closes the menu.
inline void SettingsPage(SFrameContext& f, float right, float y)
{
	using namespace ui;
	using namespace ui::widgets_detail;
	CContext& c = *f.c;
	const SInput& in = c.Input();
	for (int k = 0; k < in.key_count; ++k)
		if (in.keys[k] == eKeyEscape) { f.view->settings_open = false; c.UseKeys(); return; }
	CDrawList& d = c.Overlay();
	const float pad = c.Px(kMenuPad), pad_x = c.Px(kPadX), row_h = TextRowHeightAtLeast(c, c.Px(kMenuRowH), eFontSmall);
	const float line = d.LineHeight(eFontSmall);
	const float chip_h = row_h < c.Px(kSettingsChipH) ? row_h : (c.Px(kSettingsChipH) > line + kTextPadMinPx ? c.Px(kSettingsChipH) : Snap(line + kTextPadMinPx));
	const float chip_gap = c.Px(kSettingsChipGap), chip_pad = c.Px(kChipPadX);
	const int count = f.model ? f.model->SettingCount() : 0;
	std::vector<SSettingView> settings(count > 0 ? count : 0);
	std::vector<std::string> labels(settings.size());
	std::vector<std::vector<std::string> > choices(settings.size());
	float label_w = 0, choices_w = 0;
	for (int i = 0; i < count; ++i)
	{
		f.model->SettingGet(i, settings[i]);
		Utf8ToCp1251(settings[i].label, labels[i]);
		const float lw = d.TextWidth(eFontSmall, labels[i].c_str());
		if (lw > label_w) label_w = lw;
		float w = 0;
		choices[i].resize(settings[i].choices.size());
		for (size_t k = 0; k < settings[i].choices.size(); ++k)
		{
			Utf8ToCp1251(settings[i].choices[k], choices[i][k]);
			w += (k ? chip_gap : 0.f) + Snap(d.TextWidth(eFontSmall, choices[i][k].c_str()) + chip_pad * 2);
		}
		if (w > choices_w) choices_w = w;
	}
	float w = Snap(pad * 2 + pad_x * 2 + label_w + c.Px(kSettingsLabelGap) + choices_w);
	if (w < c.Px(kMenuMinW)) w = c.Px(kMenuMinW);
	if (w > in.screen_w) w = in.screen_w;
	const float h = row_h * (count + 2) + pad * 2;
	float x = right - w;
	if (x < 0) x = 0;
	if (y + h > in.screen_h) y = in.screen_h - h;
	if (y < 0) y = 0;
	const SRect r = { Snap(x), Snap(y), Snap(x) + w, Snap(y) + h };
	if (in.pressed[0] && !(in.mouse_valid && Contains(r, in.mouse_x, in.mouse_y)))
	{
		f.view->settings_open = false; f.view->menu_open = false; PanelState().menu_closed_by_press = true;
		return;
	}
	const float radius = c.Px(kRadiusPanel);
	d.Shadow(r, radius, c.Px(kShadowSize), kShadow);
	d.RoundRect(r, radius, kMenuFill);
	d.RoundRectLine(r, radius, 1, kWidget);
	c.BlockOverlay(r);
	SToolkitState& st = c.Toolkit();
	const bool was_overlay = st.overlay_layer;
	st.overlay_layer = true;
	c.PushId("settings page");
	const float x0 = r.x0 + pad + pad_x;
	TextFit(c, d, eFontSmall, MakeRect(x0, r.y0 + pad, Width(r) - (pad + pad_x) * 2, row_h), -1, kTextDim, "Settings");
	for (int i = 0; i < count; ++i)
	{
		const float top = r.y0 + pad + row_h * (i + 1);
		TextFit(c, d, eFontSmall, MakeRect(x0, top, label_w, row_h), -1, kText, labels[i].c_str());
		float cx = x0 + label_w + c.Px(kSettingsLabelGap);
		const float cy = Snap(top + (row_h - chip_h) * 0.5f);
		for (size_t k = 0; k < choices[i].size(); ++k)
		{
			const float cw = Snap(d.TextWidth(eFontSmall, choices[i][k].c_str()) + chip_pad * 2);
			const float room = r.x1 - pad - cx;
			const SRect box = MakeRect(cx, cy, cw < room ? cw : (room > 0 ? room : 0.f), chip_h);
			cx += cw + chip_gap;
			if (Width(box) <= 0) continue;
			const Id id = c.MakeId(settings[i].id.c_str(), (int)k);
			bool hovered = false, held = false;
			const bool current = (int)k == settings[i].current;
			if (c.Behave(id, box, hovered, held) && !current) f.model->SettingSet(i, (int)k);
			const float hot = c.Animate(Salted(id, kHoverSalt), hovered ? 1.f : 0.f, kHoverSeconds);
			const float corner = Height(box) * 0.5f;
			if (current)
			{
				d.RoundRect(box, corner, WithAlpha(kAccent, kChipFillSelected));
				d.RoundRectLine(box, corner, 1, WithAlpha(kAccent, kChipLineSelected));
			}
			else d.RoundRect(box, corner, HotFill(kWidget, hot));
			if (held && hovered) d.RoundRect(box, corner, kPressShade);
			TextFit(c, d, eFontSmall, box, 0, current ? Mix(kAccent, kWhite, kChipInkMix) : kText, choices[i][k].c_str());
		}
	}
	// Back, a row as the menu's items are.
	{
		const SRect row = { r.x0 + pad, r.y0 + pad + row_h * (count + 1), r.x1 - pad, r.y0 + pad + row_h * (count + 2) };
		const Id id = c.MakeId("back");
		bool hovered = false, held = false;
		if (c.Behave(id, row, hovered, held)) f.view->settings_open = false;
		const float hot = c.Animate(Salted(id, kHoverSalt), hovered ? 1.f : 0.f, kHoverSeconds);
		if (hot > 0) d.RoundRect(row, c.Px(kRadiusField), WithAlpha(kWidgetHot, hot));
		if (held && hovered) d.RoundRect(row, c.Px(kRadiusField), kPressShade);
		TextFit(c, d, eFontSmall, MakeRect(row.x0 + pad_x, row.y0, Width(row) - pad_x * 2, Height(row)), -1, kText, "Back");
	}
	c.PopId();
	st.overlay_layer = was_overlay;
}

}   // namespace menu_detail

EMenuAction MainMenuPopup(SFrameContext& f)
{
	using namespace ui;
	if (!f.view->menu_open) { f.view->settings_open = false; return eMenuNone; }
	CContext& c = *f.c;
	const SInput& in = c.Input();
	SPanelState& state = PanelState();
	if (f.view->settings_open)
	{
		menu_detail::SettingsPage(f, in.screen_w - c.Px(kGap), TopBarHeight(in.scale) + c.Px(kTopBarMenuDrop));
		return eMenuNone;
	}
	// First what the top bar left out this frame, each with its state, then the menu of spec 11.1.
	const char* items[32];
	EMenuAction actions[32];
	bool enabled[32];
	int count = 0;
	// During a live run its stop comes first (play test P29: Esc during a live run shows this menu).
	if (f.model && f.model->LiveRunning()) { items[count] = "Stop the live run"; actions[count] = eMenuStopLiveRun; enabled[count++] = true; }
	struct SBarItem { ETopBarAction bar; EMenuAction menu; const char* text; bool on; };
	const SBarItem bar_items[] = {
		{ eTopCycleSnap, eMenuCycleSnap, state.menu_snap.c_str(), true }, { eTopCycleCamera, eMenuCycleCamera, state.menu_camera.c_str(), true },
		{ eTopCycleSpeed, eMenuCycleSpeed, state.menu_speed.c_str(), true }, { eTopVerify, eMenuVerify, "Verify", true },
		{ eTopLiveRun, eMenuLiveRun, "Live run: watch it in real time", true },
		{ eTopUndo, eMenuUndo, "Undo", state.menu_can_undo }, { eTopRedo, eMenuRedo, "Redo", state.menu_can_redo },
		{ eTopStop, eMenuStop, "Stop: back to where play began", true },
		{ eTopLoop, eMenuLoop, state.menu_loop_on ? "Loop the selection: on" : "Loop the selection: off", true },
		{ eTopToStart, eMenuToStart, "To start", true }, { eTopStepBack, eMenuStepBack, "Step back", true },
		{ eTopPlayPause, eMenuPlayPause, state.menu_playing ? "Pause" : "Play", true }, { eTopStepForward, eMenuStepForward, "Step forward", true },
		{ eTopToEnd, eMenuToEnd, "To end", true },
	};
	for (size_t i = 0; i < sizeof(bar_items) / sizeof(bar_items[0]); ++i)
		if (state.menu_left_out & (1u << bar_items[i].bar)) { items[count] = bar_items[i].text; actions[count] = bar_items[i].menu; enabled[count++] = bar_items[i].on; }
	// Save is the menu's own item: the bar's Save, when it is left out, is this one.
	// The work range's end is set at the hovered tick (the shell knows it); "Remove" only while there is one.
	static const char* const main_items[] = { "Resume", "Save", "Save and exit to browser", "Exit without saving", "Clear script (keep start)",
	                                          "Set work range end here", "Remove work range end", "Duplicate as variant", "Assign save", "Settings", "Main menu" };
	for (int i = 0; i < (int)(sizeof(main_items) / sizeof(main_items[0])); ++i)
	{
		if (eMenuResume + i == eMenuRemoveWorkEnd && (!f.model || f.model->WorkEnd() == UINT_MAX)) continue;
		// The prediction mode (plan 3 Task 9), with its state as the top bar gives it, before Settings.
		if (eMenuResume + i == eMenuSettings && !state.menu_prediction.empty()) { items[count] = state.menu_prediction.c_str(); actions[count] = eMenuPrediction; enabled[count++] = true; }
		items[count] = main_items[i]; actions[count] = (EMenuAction)(eMenuResume + i);
		enabled[count] = !(state.menu_read_only && actions[count] == eMenuSave);
		++count;
		// The older replayer's marker zones of the level as gates (plan 3 Task 24, ImportMarkerZones).
		if (eMenuResume + i == eMenuClearScript)
		{
			items[count] = "Import marker zones as gates"; actions[count] = eMenuImportMarkers;
			enabled[count++] = !state.menu_read_only;
		}
		// While the last save was refused because the file changed outside the editor: the way on.
		if (eMenuResume + i == eMenuSave && f.model && f.model->OutsideChanged())
		{
			items[count] = "Save over the outside change"; actions[count] = eMenuSaveOver;
			enabled[count++] = !state.menu_read_only;
		}
		// Writes the script as it is now to a file of its own (the shell's export dialog); no save, so a read-only script may do it.
		if (eMenuResume + i == eMenuSave) { items[count] = "Export script"; actions[count] = eMenuExportScript; enabled[count++] = true; }
	}
	// Under the top bar's menu button, its right edge a gap from the screen's: as wide as Menu will make it.
	float w = c.Px(kMenuMinW);
	for (int i = 0; i < count; ++i)
	{
		const float need = c.Draw().TextWidth(eFontSmall, items[i]) + c.Px(kPadX) * 2 + c.Px(kMenuPad) * 2;
		if (need > w) w = Snap(need);
	}
	const float x = in.screen_w - c.Px(kGap) - w, y = TopBarHeight(in.scale) + c.Px(kTopBarMenuDrop);
	bool open = true;
	const int chosen = Menu(c, "main menu", x, y, items, count, open, enabled);
	if (!open && chosen < 0 && in.pressed[0]) state.menu_closed_by_press = true;
	f.view->menu_open = open;
	return chosen >= 0 ? actions[chosen] : eMenuNone;
}

void ToastLayer(SFrameContext& f, const ui::SRect& area, double now)
{
	using namespace ui;
	SPanelState& s = PanelState();
	std::string text;
	int kind = 0;
	while (f.model->TakeToast(text, kind))
	{
		std::string shown;
		Utf8ToCp1251(text, shown);
		s.toast_texts.push_back(shown);
		s.toast_dots.push_back(kind == 1 ? kVerified : kind == 2 ? kWarning : kind == 3 ? kError : kAccent);
		s.toast_started.push_back(now);
		s.toast_stay.push_back(kind == 3 ? kToastErrorSeconds : kToastInfoSeconds);
	}
	// What has faded out is forgotten, and at most kToastMax are kept: the oldest go first, errors
	// only when nothing else is left to drop.
	size_t keep = 0;
	for (size_t i = 0; i < s.toast_texts.size(); ++i)
	{
		if (now - s.toast_started[i] > kSlideSeconds * 2 + s.toast_stay[i]) continue;
		if (keep != i)
		{
			s.toast_texts[keep] = s.toast_texts[i]; s.toast_dots[keep] = s.toast_dots[i];
			s.toast_started[keep] = s.toast_started[i]; s.toast_stay[keep] = s.toast_stay[i];
		}
		++keep;
	}
	s.toast_texts.resize(keep); s.toast_dots.resize(keep); s.toast_started.resize(keep); s.toast_stay.resize(keep);
	while (s.toast_texts.size() > (size_t)kToastMax)
	{
		size_t drop = 0;
		while (drop < s.toast_texts.size() && s.toast_dots[drop] == kError) ++drop;
		if (drop == s.toast_texts.size()) drop = 0;
		s.toast_texts.erase(s.toast_texts.begin() + drop); s.toast_dots.erase(s.toast_dots.begin() + drop);
		s.toast_started.erase(s.toast_started.begin() + drop); s.toast_stay.erase(s.toast_stay.begin() + drop);
	}
	Toasts(*f.c, area, s.toast_texts, s.toast_dots, s.toast_started, &s.toast_stay);
}

}
