// Definitions of SrmEdPanels.h. No precompiled header.

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include "SrmEdPanels.h"
#include "SrmEdCamera.h"
#include "SrmEdKeys.h"
#include "SrmEdPathEdit.h"
#include "SrmEdPlugin.h"
#include "SrmEdProject.h"
#include "SrmEdTimeline.h"

namespace srmd { namespace ed {

using namespace srmui;
using namespace srmui::ui;

const Color kEdShotColour[eShotCount] = { 0xFFB28DFF, 0xFF9AA4AF, 0xFF5FD4C4, 0xFFFF6FB5, 0xFF86B2FF };
const char* const kEdShotKind[eShotCount] = { "path", "first person", "third person", "follow", "freeze" };
const char* const kEdViewName[eViewPath + 1] = { "", "Free", "Follow", "First person", "Third person", "Path" };
const char* const kEdHudGroupName[18] = { "weapon model", "main HUD", "minimap", "crosshair", "scope", "hit marks", "messages", "dialogs", "main menu",
	"sequence", "cursor", "timer", "speedometer", "position", "loading", "console", "overlays", "chain code" };

namespace panel_detail {

const Color kShade = 0x8C000000, kChipTas = 0xFFB28DFF, kChipTasUsed = 0xFFFF6FB5, kChipPlain = 0xFF9AA4AF, kChipFine = 0xFF5CE08A;
const Color kColourSpeed = 0xFFFFB020, kColourRange = 0xFF5CE08A, kColourBookmark = 0xFF35D6FF;
const float kBarGap = 14, kBarGapNear = 8, kChipGap = 6, kDotR = 5, kIndexX = 24, kTextX = 46, kTickW = 64;
const float kSectionGap = 10, kHudChipH = 24, kInspectorPad = 14, kGridGap = 8;

inline float Max(float a, float b) { return a > b ? a : b; }
inline float Min(float a, float b) { return a < b ? a : b; }
inline float Mid(float a, float b) { return (a + b) * 0.5f; }
inline bool Empty(const SRect& r) { return Width(r) <= 0 || Height(r) <= 0; }

void Push(SEdPanelIn& f, EEdCmd id, int i = 0, int64_t t = 0, float f0 = 0) { f.out.push_back(EdCmd(id, i, t, f0)); }
void PushText(SEdPanelIn& f, EEdCmd id, int i, const char* text, float f0 = 0)
{
	SEdCmd c = EdCmd(id, i, 0, f0);
	snprintf(c.text, sizeof(c.text), "%s", text);
	f.out.push_back(c);
}

// A chip's width for its text.
float ChipW(CContext& c, const char* text) { return Snap(c.Draw().TextWidth(eFontSmall, text) + c.Px(kChipPadX) * 2); }

// A number field with its caption above, as the TAS inspector has them. Registers it for Tab.
bool NumberWithCaption(SEdPanelIn& f, const SRect& r, const char* id, const char* caption, float& value, float per_px, float lo, float hi, int decimals)
{
	CContext& c = f.ui;
	const float cap_h = c.Draw().LineHeight(eFontSmall);
	Label(c, MakeRect(r.x0, r.y0, Width(r), cap_h), eFontSmall, kTextDim, caption);
	f.ps.fields.push_back(c.MakeId(id));
	return NumberField(c, MakeRect(r.x0, r.y0 + cap_h + c.Px(2), Width(r), Height(r) - cap_h - c.Px(2)), id, value, per_px, lo, hi, decimals);
}

// A text field with its caption above. True when the text was committed and differs.
bool TextWithCaption(SEdPanelIn& f, const SRect& r, const char* id, const char* caption, std::string& value, int max_chars)
{
	CContext& c = f.ui;
	const float cap_h = c.Draw().LineHeight(eFontSmall);
	Label(c, MakeRect(r.x0, r.y0, Width(r), cap_h), eFontSmall, kTextDim, caption);
	f.ps.fields.push_back(c.MakeId(id));
	const std::string was = value;
	return TextField(c, MakeRect(r.x0, r.y0 + cap_h + c.Px(2), Width(r), Height(r) - cap_h - c.Px(2)), id, value, max_chars) && value != was;
}

// A value shown as text with its caption above: times, counts.
void ValueWithCaption(CContext& c, const SRect& r, const char* caption, const char* value, Color colour = kText)
{
	const float cap_h = c.Draw().LineHeight(eFontSmall);
	Label(c, MakeRect(r.x0, r.y0, Width(r), cap_h), eFontSmall, kTextDim, caption);
	const SRect box = MakeRect(r.x0, r.y0 + cap_h + c.Px(2), Width(r), Height(r) - cap_h - c.Px(2));
	c.Draw().RoundRect(box, c.Px(kRadiusField), 0x08FFFFFF);
	Label(c, Inset(box, c.Px(kFieldPadX)), eFontSmall, colour, value);
}

// The heading of a panel section: a dot, the title in the body font, a note at the right.
void Heading(CContext& c, const SRect& r, Color dot, const char* title, const char* note)
{
	CDrawList& d = c.Draw();
	const float mid = Snap(Mid(r.y0, r.y1));
	d.Circle(r.x0 + c.Px(6), mid, c.Px(6), dot);
	SRect text = { r.x0 + c.Px(22), r.y0, r.x1, r.y1 };
	if (note && *note)
	{
		const float w = Snap(d.TextWidth(eFontSmall, note));
		d.TextIn(eFontSmall, MakeRect(r.x1 - w, r.y0, w, Height(r)), 1, 0, kTextDim, note);
		text.x1 = r.x1 - w - c.Px(8);
	}
	Label(c, text, eFontTitle, kText, title);
}

// One row of the outline: category dot, index, title over an optional detail, a time at the right.
void Row(CContext& c, const SRect& row, Color dot, const char* index, const char* title, const char* detail, const char* tick, bool selected, float tick_w)
{
	CDrawList& d = c.Draw();
	const Color side = selected ? kAccentText : kTextDim;
	const float mid = Snap(Mid(row.y0, row.y1));
	d.Circle(row.x0 + c.Px(12), mid, c.Px(kDotR), dot);
	if (index && *index) d.TextIn(eFontSmall, MakeRect(row.x0 + c.Px(kIndexX), row.y0, c.Px(20), Height(row)), -1, 0, side, index);
	const SRect tick_box = { row.x1 - c.Px(8) - tick_w, row.y0, row.x1 - c.Px(8), row.y1 };
	if (tick && *tick) d.TextIn(eFontSmall, tick_box, 1, 0, side, tick);
	const SRect text = { row.x0 + c.Px(kTextX), row.y0, tick_box.x0 - c.Px(6), row.y1 };
	if (Width(text) <= 0) return;
	const float title_h = d.LineHeight(eFontBody), detail_h = detail && *detail ? d.LineHeight(eFontSmall) : 0.f;
	const float top = floorf(mid - (title_h + detail_h) * 0.5f);
	Label(c, MakeRect(text.x0, top, Width(text), title_h), eFontBody, kText, title);
	if (detail_h > 0) Label(c, MakeRect(text.x0, top + title_h, Width(text), detail_h), eFontSmall, side, detail);
}

void ShortTime(int64_t t_us, char* out, size_t cap) { EdTimeText(t_us, 0, true, out, cap); }

const SCamShot* ShotOfSelection(const SEdState& s, const SEdProject& p)
{
	if ((s.sel.kind != eSelShot && s.sel.kind != eSelKeys) || s.sel.shot < 0 || s.sel.shot >= (int)p.shots.size()) return 0;
	return &p.shots[s.sel.shot];
}

int64_t Length(const IEdModel& m) { SEdInfo info = {}; m.Info(info); return info.length_us; }

}   // namespace panel_detail

// ---------------------------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------------------------
void EdLayout(float width, float height, float scale, const SEdState& s, const SEdRunCtx& ctx, bool inspector_wanted, SEdPanelRects& out)
{
	const auto P = [scale](float v) { return Snap(v * scale); };
	const float gap = P(kGap);
	SEdPanelRects r;
	memset(&r, 0, sizeof(r));
	r.screen = MakeRect(0, 0, width, height);
	r.top = MakeRect(0, 0, width, panel_detail::Max(P(kEdTopBarH), kTopBarMinH));
	float bottom = height;
	if (!ctx.panels_hidden)
	{
		r.timeline = MakeRect(gap, height - gap - P(kEdTimelineH), width - gap * 2, P(kEdTimelineH));
		r.transport = MakeRect(gap, r.timeline.y0 - P(kEdTransportGap) - P(kEdTransportH), width - gap * 2, P(kEdTransportH));
		bottom = r.transport.y0;
	}
	float left = 0, right = width;
	const float top = r.top.y1 + gap, low = bottom - gap;
	if (!ctx.panels_hidden && s.show_outline && low - top > P(120))
	{
		r.outline = MakeRect(gap, top, P(kEdOutlineW), low - top);
		left = r.outline.x1;
	}
	if (!ctx.panels_hidden && s.plugin && s.plugin_open && low - top > P(120))
	{
		const float room = width - left - gap - P(kEdPluginWorldW), w = panel_detail::Min(P(s.plugin_wide ? kEdPluginWideW : kEdPluginW), panel_detail::Max(room, P(200)));
		r.plugin = MakeRect(width - gap - w, top, w, low - top);
		right = r.plugin.x0;
	}
	else if (!ctx.panels_hidden && (s.show_inspector || s.effects_open) && inspector_wanted && low - top > P(120))
	{
		r.inspector = MakeRect(width - gap - P(s.effects_open ? 352 : kEdInspectorW), top, P(s.effects_open ? 352 : kEdInspectorW), low - top);
		right = r.inspector.x0;
	}
	r.world = MakeRect(left, r.top.y1, right - left, bottom - r.top.y1);
	out = r;
}

void EdClockText(int64_t t_us, int64_t length_us, char* out, size_t cap)
{
	char now[32], all[32];
	EdTimeText(t_us, 3, false, now, sizeof(now));
	EdTimeText(length_us, 0, false, all, sizeof(all));
	snprintf(out, cap, "%s / %s", now, all);
}

bool EdTimeParse(const char* text, int64_t& out_us)
{
	// Up to three fields of digits split by ':', the last with up to six decimals; whole numbers only.
	if (!text) return false;
	int64_t field[3] = { 0, 0, 0 }, fraction = 0;
	int fields = 0, decimals = 0, digits = 0;
	bool point = false;
	for (const char* p = text; ; ++p)
	{
		const char ch = *p;
		if (ch >= '0' && ch <= '9')
		{
			if (point) { if (++decimals > 6) return false; fraction = fraction * 10 + (ch - '0'); }
			else { if (++digits > 10) return false; field[fields] = field[fields] * 10 + (ch - '0'); }
		}
		else if (ch == ':' && !point) { if (!digits || ++fields > 2) return false; digits = 0; }
		else if (ch == '.' && !point) { if (!digits) return false; point = true; }
		else if (ch == 0) break;
		else return false;
	}
	if (!digits) return false;
	while (decimals < 6) { fraction *= 10; ++decimals; }
	int64_t seconds = 0;
	for (int i = 0; i <= fields; ++i)
	{
		if (i > 0 && field[i] >= 60) return false;                 // minutes and seconds after the first field
		seconds = seconds * 60 + field[i];
		if (seconds > kCamMaxTime / 1000000) return false;
	}
	out_us = seconds * 1000000 + fraction;
	return out_us <= kCamMaxTime;
}

bool EdChoiceChip(CContext& c, const SRect& r, const char* label, bool on)
{
	const bool clicked = Chip(c, r, label, kAccent, false);
	if (!on) return clicked;
	// Filled as the chosen segment of a segmented control is, so a choice reads the same in chips and in segments.
	CDrawList& d = c.Draw();
	const SRect box = Height(r) >= d.LineHeight(eFontSmall) ? r : MakeRect(r.x0, r.y0, Width(r), d.LineHeight(eFontSmall));
	d.RoundRect(box, Height(box) * 0.5f, kAccent);
	d.TextIn(eFontSmall, Inset(box, c.Px(kChipPadX) * 0.5f), 0, 0, kOnAccent, label);
	return clicked;
}

// ---------------------------------------------------------------------------------------------
// Top bar
// ---------------------------------------------------------------------------------------------
void EdTopBar(SEdPanelIn& f, const SRect& r, const SEdCamOut& camera, size_t undo_n, size_t redo_n, const char* plugin)
{
	using namespace panel_detail;
	CContext& c = f.ui;
	CDrawList& d = c.Draw();
	SEdInfo info = {};
	f.m.Info(info);
	d.Shadow(r, 0, c.Px(kShadowSize), kShadow);
	d.Rect(r, kPanelFill);
	d.Rect(MakeRect(r.x0, r.y1 - 1, Width(r), 1), kPanelLine);
	c.BlockMouse(r);
	c.PushId("top bar");
	const float h = Height(r), mid = Snap(Mid(r.y0, r.y1)), chip_h = Snap(Min(c.Px(kChipH), h - c.Px(8)));
	const float chip_y = Snap(mid - chip_h * 0.5f), gap = c.Px(kBarGap), near_gap = c.Px(kBarGapNear);

	// The menu button at the left.
	const float button = Snap(h - c.Px(8));
	float x = r.x0 + c.Px(6);
	if (IconButton(c, MakeRect(x, Snap(mid - button * 0.5f), button, button), eIconMenu, "Editor menu (Esc)", f.s.dialog == eDialogMenu ? kAccent : kText))
		Push(f, CMD_ESCAPE);
	x += button + near_gap;
	// Save, undo and redo, as the TAS editor's bar has them (parity list of H.10.8).
	c.PushId("save");
	if (IconButton(c, MakeRect(x, Snap(mid - button * 0.5f), button, button), eIconSave, "Save the project (Ctrl+S)", f.ctx.dirty ? kAccentText : kText)) Push(f, CMD_SAVE);
	c.PopId();
	x += button + c.Px(2);
	c.PushId("undo");
	if (IconButton(c, MakeRect(x, Snap(mid - button * 0.5f), button, button), eIconUndo, "Undo (Ctrl+Z)", kText, undo_n > 0)) Push(f, CMD_UNDO);
	c.PopId();
	x += button + c.Px(2);
	c.PushId("redo");
	if (IconButton(c, MakeRect(x, Snap(mid - button * 0.5f), button, button), eIconRedo, "Redo (Ctrl+Y)", kText, redo_n > 0)) Push(f, CMD_REDO);
	c.PopId();
	x += button + gap;
	const SRect effects = MakeRect(x, chip_y, c.Px(102), chip_h);
	if (EdChoiceChip(c, effects, "Effects", f.s.effects_open)) Push(f, CMD_EFFECTS);
	if (c.PointerIn(effects)) c.RequestTooltip("Effects (F7)");
	x += c.Px(102) + gap;
	if (plugin)
	{
		const SRect chip = MakeRect(x, chip_y, Min(ChipW(c, plugin), c.Px(140)), chip_h);
		c.PushId("plug-in");
		if (EdChoiceChip(c, chip, plugin, f.s.plugin_open)) Push(f, CMD_PLUGIN);
		c.PopId();
		if (c.PointerIn(chip)) c.RequestTooltip("Panel of the plug-in (F8)");
		x = chip.x1 + gap;
	}

	// The chips at the right, from the right edge: the check, the TAS state, a running job.
	struct SChip { std::string text; Color tint; std::string tip; EEdCmd cmd; };
	std::vector<SChip> chips;
	{
		SChip check;
		check.cmd = g_ed_extras ? CMD_CHECK : CMD_NONE;
		if (info.state == eFileAltered) { check.text = "altered"; check.tint = kError; check.tip = "A block of the file fails its check: it was changed after it was written"; }
		else if (!info.checked) { check.text = "not checked"; check.tint = kChipPlain; check.tip = info.status[0] ? std::string(info.status) + " (from the header; F6 checks the file)" : "F6 checks the file"; }
		else { check.text = info.status; check.tint = info.state == eFileNotClosed ? kWarning : kChipFine; check.tip = "F6 shows the report"; }
		if (!g_ed_extras && info.state != eFileAltered) check.tip = "What the opening found. Check in the browser reads the signatures and lists what it finds";
		chips.push_back(check);
		if (info.tas == eTasBuiltIn || info.tas == eTasUsed)
		{
			SChip tas;
			tas.cmd = CMD_NONE;
			tas.text = info.tas == eTasUsed ? "TAS used" : "TAS build";
			tas.tint = info.tas == eTasUsed ? kChipTasUsed : kChipTas;
			tas.tip = info.tas == eTasUsed ? "TAS functions were used while this take was recorded" : "Recorded by a build with TAS tools";
			chips.push_back(tas);
		}
		SEdJob job = {};
		f.m.Job(job);
		if (job.running)
		{
			SChip run;
			char text[64];
			snprintf(text, sizeof(text), "Rendering %d %%", job.frames > 0 ? (int)(job.frame * 100 / job.frames) : 0);
			run.text = text; run.tint = kAccent; run.tip = job.message; run.cmd = CMD_RENDER_DIALOG;
			chips.push_back(run);
		}
	}
	float right = r.x1 - c.Px(10);
	for (size_t i = 0; i < chips.size(); ++i)
	{
		const float w = ChipW(c, chips[i].text.c_str());
		if (right - w < x + c.Px(320)) break;                      // the left side keeps room for name and time
		const SRect box = MakeRect(right - w, chip_y, w, chip_h);
		c.PushId("chip", (int)i);
		if (Chip(c, box, chips[i].text.c_str(), chips[i].tint, false) && chips[i].cmd != CMD_NONE && !(chips[i].cmd == CMD_RENDER_DIALOG && f.s.dialog == eDialogRender)) Push(f, chips[i].cmd);
		if (c.PointerIn(box) && !chips[i].tip.empty()) c.RequestTooltip(chips[i].tip.c_str());
		c.PopId();
		right = box.x0 - c.Px(kChipGap);
	}
	right -= gap - c.Px(kChipGap);

	// The read-out: time, speed, view, fov, roll. What does not fit goes, from the right.
	char clock[64], speed[16], view[64], fov[24], roll[24];
	EdClockText(f.s.play.t_us, info.length_us, clock, sizeof(clock));
	snprintf(speed, sizeof(speed), "%.2fx", f.s.play.speed);
	const int active = f.s.view.active >= eViewFree && f.s.view.active <= eViewPath ? f.s.view.active : eViewFirst;
	if (active == eViewPath && camera.shot >= 0 && camera.shot < (int)f.p.shots.size()) snprintf(view, sizeof(view), "%d %s: %s", active, kEdViewName[active], f.p.shots[camera.shot].name);
	else snprintf(view, sizeof(view), "%d %s", active, kEdViewName[active]);
	snprintf(fov, sizeof(fov), "fov %.1f", camera.pose.mask ? camera.pose.fov_deg : 0.f);
	snprintf(roll, sizeof(roll), "roll %.1f", camera.pose.mask ? camera.pose.roll_deg : 0.f);
	const float clock_w = Snap(d.TextWidth(eFontBody, "00:00:00.000 / 00:00:00")), speed_w = ChipW(c, "0.25x"), view_w = Min(ChipW(c, view), c.Px(220));
	const float fov_w = Snap(d.TextWidth(eFontSmall, "fov 000.0")), roll_w = Snap(d.TextWidth(eFontSmall, "roll -000.0"));
	// The name block takes what the read-out leaves, at least 120 px.
	float read_w = clock_w + gap + speed_w + near_gap + view_w + gap + fov_w + near_gap + roll_w;
	bool show_roll = true, show_fov = true, show_level = true;
	const float least_name = c.Px(140);
	if (x + least_name + gap + read_w > right) { show_roll = false; read_w -= near_gap + roll_w; }
	if (x + least_name + gap + read_w > right) { show_fov = false; read_w -= gap + fov_w; }
	float name_room = Max(right - read_w - gap - x, 0.f);
	// Name (title font) and level (small, dim) on one base line; the chip "unsaved" while the project has changes.
	{
		const float title_h = d.LineHeight(eFontTitle), base = Snap(mid - title_h * 0.5f) + d.Ascent(eFontTitle);
		const float unsaved_w = ChipW(c, "unsaved");
		const float name_w = Min(Snap(d.TextWidth(eFontTitle, info.name)), Max(name_room - (f.ctx.dirty ? unsaved_w + c.Px(10) : 0.f), 0.f));
		Label(c, MakeRect(x, base - d.Ascent(eFontTitle), name_w, title_h), eFontTitle, kText, info.name);
		float after = x + name_w;
		if (f.ctx.dirty)
		{
			const SRect chip = MakeRect(after + c.Px(10), chip_y, unsaved_w, chip_h);
			c.PushId("unsaved");
			if (Chip(c, chip, "unsaved", kWarning, false)) Push(f, CMD_SAVE);
			if (c.PointerIn(chip)) c.RequestTooltip("The project has changes that are not saved: a click or Ctrl+S saves it");
			c.PopId();
			after = chip.x1;
		}
		SEdSegment seg = {};
		const int n = f.m.SegmentCount();
		for (int i = 0; i < n; ++i) { f.m.Segment(i, seg); if (EdInSegment(seg, i + 1 == n, f.s.play.t_us)) break; }
		const char* place = seg.kind == eSegLevel ? seg.level : seg.kind == eSegLoading ? "loading" : seg.kind == eSegMenu ? "main menu" : seg.kind == eSegSequence ? "film" : "the PC slept";
		const float level_room = x + name_room - after - c.Px(10), level_w = Min(level_room, Snap(d.TextWidth(eFontSmall, place)) + 1);
		if (show_level && level_room > c.Px(40))
		{
			Label(c, MakeRect(after + c.Px(10), base - d.Ascent(eFontSmall), level_w, d.LineHeight(eFontSmall)), eFontSmall, kTextDim, place);
			after += c.Px(10) + level_w;
		}
		// The read-out stands in the middle of the bar, as the TAS editor's transport does, when the name leaves room for it.
		x = Max(after + gap, Snap(Mid(r.x0, r.x1) - read_w * 0.5f));
		if (x + read_w > right) x = Max(after + gap, right - read_w);
	}
	Label(c, MakeRect(x, Snap(mid - d.LineHeight(eFontBody) * 0.5f), clock_w, d.LineHeight(eFontBody)), eFontBody, kText, clock);
	x += clock_w + gap;
	c.PushId("speed");
	if (Chip(c, MakeRect(x, chip_y, speed_w, chip_h), speed, f.s.play.speed == 1 ? kChipPlain : kColourSpeed, false)) Push(f, CMD_SPEED_STEP, f.s.play.speed >= 8 ? -6 : 1);
	if (c.PointerIn(MakeRect(x, chip_y, speed_w, chip_h))) c.RequestTooltip("Play speed: Numpad - and +");
	c.PopId();
	x += speed_w + near_gap;
	c.PushId("view");
	if (Chip(c, MakeRect(x, chip_y, view_w, chip_h), view, kAccent, true)) Push(f, CMD_VIEW, active % eViewPath + 1);
	if (c.PointerIn(MakeRect(x, chip_y, view_w, chip_h))) c.RequestTooltip("Views: 1 free, 2 follow, 3 first person, 4 third person, 5 path");
	c.PopId();
	x += view_w + gap;
	if (show_fov)
	{
		// H.5: a double click on the fov number gives the recorded fov back.
		const SRect box = MakeRect(x, Snap(mid - d.LineHeight(eFontSmall) * 0.5f), fov_w, d.LineHeight(eFontSmall));
		Label(c, box, eFontSmall, kTextDim, fov);
		const SInput& in = c.Input();
		if (in.pressed[0] && in.double_click && c.PointerIn(box)) Push(f, CMD_FOV_RESET);
		if (c.PointerIn(box)) c.RequestTooltip("Alt + wheel changes the fov; a double click gives the recorded fov back");
		x += fov_w + near_gap;
	}
	if (show_roll) Label(c, MakeRect(x, Snap(mid - d.LineHeight(eFontSmall) * 0.5f), roll_w, d.LineHeight(eFontSmall)), eFontSmall, camera.pose.roll_deg != 0 ? kAccentText : kTextDim, roll);
	c.PopId();
}

// ---------------------------------------------------------------------------------------------
// Outline
// ---------------------------------------------------------------------------------------------
void EdOutline(SEdPanelIn& f, const SRect& r)
{
	using namespace panel_detail;
	if (Empty(r)) return;
	CContext& c = f.ui;
	CDrawList& d = c.Draw();
	const SInput& in = c.Input();
	Panel(c, r);
	c.PushId("outline");
	const SEdProject& p = f.p;
	const float pad_x = c.Px(8), pad_y = c.Px(10), cap_h = c.Px(kEdCaptionH), row_h = Max(c.Px(kEdRowH), d.LineHeight(eFontBody) + d.LineHeight(eFontSmall) + c.Px(4));
	const float small_h = Max(c.Px(kEdRowSmallH), d.LineHeight(eFontBody) + c.Px(4)), section_gap = c.Px(kSectionGap), step_gap = c.Px(2);
	SRect inner = { r.x0 + pad_x, r.y0 + pad_y, r.x1 - pad_x, r.y1 - pad_y };

	// HUD chips wrap: their height decides the content's height. The section is folded unless the user opened it
	// (parity with the TAS editor, whose outline holds rows only); open, it also holds where a render puts the timer,
	// the speedometer and the position (extra K.4).
	const float chip_h = c.Px(kHudChipH), chip_gap = c.Px(6);
	const bool hud_open = f.ps.hud_open;
	const float xf_h = Max(c.Px(kEdFieldH), d.LineHeight(eFontSmall) + c.Px(8));
	int hud_rows = 0;
	if (hud_open)
	{
		hud_rows = 1;
		float x = 0;
		const float room = Width(inner) - c.Px(16);
		for (int g = 0; g < 18; ++g)
		{
			const float w = ChipW(c, kEdHudGroupName[g]);
			if (x > 0 && x + w > room) { ++hud_rows; x = 0; }
			x += w + chip_gap;
		}
	}
	const int shots = (int)p.shots.size(), marks = (int)p.bookmarks.size(), ranges = (int)p.ranges.size();
	const float empty_h = small_h;
	const float hud_h = hud_open ? hud_rows * (chip_h + chip_gap) + d.LineHeight(eFontSmall) + c.Px(6) + eHudXfCount * (xf_h + chip_gap) : small_h;
	const float content = cap_h * 4 + section_gap * 3 + (shots ? shots * (row_h + step_gap) : empty_h) + (marks ? marks * (small_h + step_gap) : empty_h) +
	                      (ranges ? ranges * (small_h + step_gap) : empty_h) + hud_h + (f.s.hud ? 0.f : small_h) + c.Px(4);
	float scroll = 0;
	const bool open = BeginScroll(c, inner, "rows", content, scroll);
	const float rows_x1 = content > Height(inner) ? inner.x1 - c.Px(kScrollBarW) - c.Px(6) : inner.x1;
	const float tick_w = Snap(d.TextWidth(eFontSmall, "00:00:00"));
	float y = inner.y0 - scroll;
	const auto Section = [&](const char* title, const char* add_tip, bool& add)
	{
		const SRect cap = MakeRect(inner.x0 + c.Px(4), y, rows_x1 - inner.x0 - c.Px(4), cap_h);
		Caption(c, MakeRect(cap.x0, cap.y0, Width(cap) - cap_h, cap_h), title);
		add = add_tip && IconButton(c, MakeRect(cap.x1 - cap_h, cap.y0, cap_h, cap_h), eIconPlus, add_tip);
		y += cap_h;
	};
	const auto Nothing = [&](const char* text)
	{
		Label(c, MakeRect(inner.x0 + c.Px(12), y, rows_x1 - inner.x0 - c.Px(12), empty_h), eFontSmall, kTextOff, text);
		y += empty_h;
	};
	if (open)
	{
		bool add = false;
		// Shots.
		Section("Shots", "New shot", add);
		if (add) { f.ps.add_menu_open = true; f.ps.add_menu_x = rows_x1 - cap_h; f.ps.add_menu_y = y; }
		for (int i = 0; i < shots; ++i)
		{
			const SCamShot& s = p.shots[i];
			const SRect row = MakeRect(inner.x0, y, rows_x1 - inner.x0, row_h);
			y += row_h + step_gap;
			if (row.y1 < inner.y0 || row.y0 > inner.y1) continue;
			const bool selected = (f.s.sel.kind == eSelShot || f.s.sel.kind == eSelKeys) && f.s.sel.shot == i;
			bool twice = false;
			if (ListRow(c, row, c.MakeId("shot", i), selected, twice))
			{
				Push(f, CMD_SHOT_SELECT, i);
				if (twice) Push(f, CMD_SEEK, 0, s.t_in);
			}
			if (in.pressed[1] && c.PointerIn(row)) { f.ps.shot_menu_open = true; f.ps.shot_menu_shot = i; f.ps.shot_menu_x = in.mouse_x; f.ps.shot_menu_y = in.mouse_y; Push(f, CMD_SHOT_SELECT, i); }
			char index[8], detail[96], tick[24], from[24], to[24];
			snprintf(index, sizeof(index), "%d", i + 1);
			ShortTime(s.t_in, from, sizeof(from)); ShortTime(s.t_out, to, sizeof(to));
			char length[24];
			if (s.t_out - s.t_in < 60 * 1000000LL) snprintf(length, sizeof(length), "%.1f s", (double)(s.t_out - s.t_in) * 1e-6);
			else EdTimeText(s.t_out - s.t_in, 0, true, length, sizeof(length));
			if (EdIsPath(s)) snprintf(detail, sizeof(detail), "%s \xB7 %d key%s \xB7 %s", kEdShotKind[s.kind], (int)s.path.key.size(), s.path.key.size() == 1 ? "" : "s", length);
			else snprintf(detail, sizeof(detail), "%s \xB7 %s", kEdShotKind[s.kind], length);
			// Where the detail does not fit, the length goes first.
			const float room = Width(row) - c.Px(kTextX) - c.Px(14) - tick_w;
			if (d.TextWidth(eFontSmall, detail) > room)
			{
				if (EdIsPath(s)) snprintf(detail, sizeof(detail), "%s \xB7 %d key%s", kEdShotKind[s.kind], (int)s.path.key.size(), s.path.key.size() == 1 ? "" : "s");
				else snprintf(detail, sizeof(detail), "%s", kEdShotKind[s.kind]);
			}
			snprintf(tick, sizeof(tick), "%s", from);
			(void)to;
			Row(c, row, kEdShotColour[s.kind >= 0 && s.kind < eShotCount ? s.kind : 0], index, s.name, detail, tick, selected, tick_w);
		}
		if (!shots) Nothing("T sets a camera key, + adds a shot");
		y += section_gap;
		// Bookmarks.
		Section("Bookmarks", "Bookmark here (B)", add);
		if (add) Push(f, CMD_BOOKMARK_ADD);
		for (int i = 0; i < marks; ++i)
		{
			const SRect row = MakeRect(inner.x0, y, rows_x1 - inner.x0, small_h);
			y += small_h + step_gap;
			if (row.y1 < inner.y0 || row.y0 > inner.y1) continue;
			const bool selected = f.s.sel.kind == eSelBookmark && f.s.sel.index == i;
			bool twice = false;
			if (ListRow(c, row, c.MakeId("bookmark", i), selected, twice)) { Push(f, CMD_SELECT, i, 0, (float)eSelBookmark); Push(f, CMD_SEEK, 0, p.bookmarks[i].t_us); }
			char tick[24];
			EdTimeText(p.bookmarks[i].t_us, 0, true, tick, sizeof(tick));
			Row(c, row, kColourBookmark, "", p.bookmarks[i].name, 0, tick, selected, tick_w);
		}
		if (!marks) Nothing("B marks the playhead");
		y += section_gap;
		// Ranges.
		Section("Ranges", "Range at the playhead", add);
		if (add) Push(f, CMD_RANGE_IN, -1, f.s.play.t_us);
		for (int i = 0; i < ranges; ++i)
		{
			const SEdRange& range = p.ranges[i];
			const SRect row = MakeRect(inner.x0, y, rows_x1 - inner.x0, small_h);
			y += small_h + step_gap;
			if (row.y1 < inner.y0 || row.y0 > inner.y1) continue;
			const bool selected = f.s.sel.kind == eSelRange && f.s.sel.index == i;
			bool twice = false;
			if (ListRow(c, row, c.MakeId("range", i), selected, twice)) { Push(f, CMD_SELECT, i, 0, (float)eSelRange); if (twice) Push(f, CMD_SEEK, 0, range.t_in); }
			char tick[48], from[24], to[24];
			ShortTime(range.t_in, from, sizeof(from)); ShortTime(range.t_out, to, sizeof(to));
			snprintf(tick, sizeof(tick), "%s-%s", from, to);
			Row(c, row, kColourRange, "", range.name, 0, tick, selected, Snap(d.TextWidth(eFontSmall, "00:00:00-00:00:00")));
		}
		if (!ranges) Nothing("[ and ] mark a range to render");
		y += section_gap;
		// HUD groups: what the recorded HUD shows in the first person view and in a render. A folded section: its
		// caption opens and closes it, the line under it counts what is on.
		{
			const SRect cap = MakeRect(inner.x0 + c.Px(4), y, rows_x1 - inner.x0 - c.Px(4), cap_h);
			Caption(c, MakeRect(cap.x0, cap.y0, Width(cap) - cap_h, cap_h), "HUD groups");
			c.PushId("hud fold");
			if (IconButton(c, MakeRect(cap.x1 - cap_h, cap.y0, cap_h, cap_h), hud_open ? eIconMinus : eIconPlus, hud_open ? "Fold the HUD groups" : "Show the HUD groups")) f.ps.hud_open = !hud_open;
			c.PopId();
			y += cap_h;
		}
		if (!hud_open)
		{
			int on = p.hud_model ? 1 : 0;
			for (int g = 1; g < 18; ++g) on += (p.hud_groups >> g & 1) != 0;
			char line[64];
			snprintf(line, sizeof(line), "%d of 18 shown", on);
			const SRect row = MakeRect(inner.x0, y, rows_x1 - inner.x0, small_h);
			bool twice = false;
			if (ListRow(c, row, c.MakeId("hud summary"), false, twice)) f.ps.hud_open = true;
			Label(c, MakeRect(row.x0 + c.Px(12), row.y0, Width(row) - c.Px(12), small_h), eFontSmall, kTextDim, line);
			y += small_h;
		}
		else
		{
			float x = inner.x0 + c.Px(8);
			const float room = rows_x1 - c.Px(8);
			for (int g = 0; g < 18; ++g)
			{
				const float w = ChipW(c, kEdHudGroupName[g]);
				if (x > inner.x0 + c.Px(8) && x + w > room) { x = inner.x0 + c.Px(8); y += chip_h + chip_gap; }
				const bool on = g == 0 ? p.hud_model : (p.hud_groups >> g & 1) != 0;
				c.PushId("hud", g);
				const SRect box = MakeRect(x, y, w, chip_h);
				if (Chip(c, box, kEdHudGroupName[g], on ? kAccent : kChipPlain, on)) Push(f, CMD_HUD_GROUP, g);
				if (g == 10 && c.PointerIn(box)) c.RequestTooltip("Recorded cursor in first-person footage. Menu exports always show it.");
				c.PopId();
				x += w + chip_gap;
			}
			y += chip_h + chip_gap;
			// Where three of the groups are drawn, here and in a render (K.4): scale, and a move in pixels of a 1080p picture.
			Label(c, MakeRect(inner.x0 + c.Px(8), y, rows_x1 - inner.x0 - c.Px(8), d.LineHeight(eFontSmall)), eFontSmall, kTextDim, "scale, x, y in the film");
			y += d.LineHeight(eFontSmall) + c.Px(6);
			const float name_w = c.Px(86), cell_gap = c.Px(4), cell_w = Snap((rows_x1 - inner.x0 - c.Px(8) - name_w - cell_gap * 2) / 3);
			for (int i = 0; i < eHudXfCount; ++i)
			{
				const SEdHudXf& xf = p.hud_xf[i];
				const float x0 = inner.x0 + c.Px(8);
				Label(c, MakeRect(x0, y, name_w - c.Px(4), xf_h), eFontSmall, kText, kEdHudGroupName[kEdHudXfGroup[i]]);
				c.PushId("hud xf", i);
				float scale = xf.scale == 0 ? 1.f : xf.scale, mx = xf.x, my = xf.y;
				const Id ids[3] = { c.MakeId("scale"), c.MakeId("x"), c.MakeId("y") };
				f.ps.fields.push_back(ids[0]);
				if (NumberField(c, MakeRect(x0 + name_w, y, cell_w, xf_h), "scale", scale, 0.01f, kEdHudScaleMin, kEdHudScaleMax, 2) && scale != (xf.scale == 0 ? 1.f : xf.scale))
					f.out.push_back(EdCmd(CMD_KEY_FIELD, eFieldHudScale, i, scale));
				f.ps.fields.push_back(ids[1]);
				if (NumberField(c, MakeRect(x0 + name_w + cell_w + cell_gap, y, cell_w, xf_h), "x", mx, 1, -kEdHudMoveX, kEdHudMoveX, 0) && mx != xf.x)
					f.out.push_back(EdCmd(CMD_KEY_FIELD, eFieldHudX, i, mx));
				f.ps.fields.push_back(ids[2]);
				if (NumberField(c, MakeRect(x0 + name_w + (cell_w + cell_gap) * 2, y, cell_w, xf_h), "y", my, 1, -kEdHudMoveY, kEdHudMoveY, 0) && my != xf.y)
					f.out.push_back(EdCmd(CMD_KEY_FIELD, eFieldHudY, i, my));
				c.PopId();
				y += xf_h + chip_gap;
			}
		}
		if (!f.s.hud) Label(c, MakeRect(inner.x0 + c.Px(8), y, rows_x1 - inner.x0, small_h), eFontSmall, kWarning, "H hides the whole HUD now");
	}
	EndScroll(c);
	c.PopId();
}

// ---------------------------------------------------------------------------------------------
// Inspector
// ---------------------------------------------------------------------------------------------
bool EdInspectorWanted(const SEdState& s, const SEdProject& p)
{
	if (s.effects_open) return true;
	switch (s.sel.kind)
	{
	case eSelShot: case eSelKeys: return s.sel.shot >= 0 && s.sel.shot < (int)p.shots.size();
	case eSelSpeed: return s.sel.index >= 0 && s.sel.index < (int)p.speed.size();
	case eSelRange: return s.sel.index >= 0 && s.sel.index < (int)p.ranges.size();
	case eSelBookmark: return s.sel.index >= 0 && s.sel.index < (int)p.bookmarks.size();
	}
	return s.view.active == eViewThird;                          // nothing selected: the values of the third person view (H.4)
}

namespace panel_detail {

// The grid of the inspector: rows of up to three cells.
struct SGrid
{
	SEdPanelIn& f; float x0, x1, y, cell_h, gap;
	SGrid(SEdPanelIn& panel, float left, float right, float top) : f(panel), x0(left), x1(right), y(top)
	{
		CContext& c = f.ui;
		cell_h = c.Draw().LineHeight(eFontSmall) + c.Px(2) + Max(c.Px(kEdFieldH), c.Draw().LineHeight(eFontSmall) + c.Px(8));
		gap = c.Px(kGridGap);
	}
	SGrid& operator=(const SGrid&) = delete;
	SRect Cell(int column, int columns) const
	{
		const float w = (x1 - x0 - gap * (columns - 1)) / columns;
		return MakeRect(Snap(x0 + (w + gap) * column), y, Snap(w), cell_h);
	}
	void Next() { y += cell_h + gap; }
	SRect Line(float h) { const SRect r = MakeRect(x0, y, x1 - x0, h); y += h + gap; return r; }
};

void KeyField(SEdPanelIn& f, const SRect& r, const char* id, const char* caption, float value, int field, float per_px, float lo, float hi, int decimals)
{
	float v = value;
	if (NumberWithCaption(f, r, id, caption, v, per_px, lo, hi, decimals) && v != value) Push(f, CMD_KEY_FIELD, field, 0, v);
}

// H.5: a double click on the fov field (the last field registered) gives the selected keys the recorded fov at the
// time of the first of them. A number field takes a double click as "edit": the focus that the first click gave and
// the one the double click asks for are both dropped, so nothing is typed into it.
void FovReset(SEdPanelIn& f, int64_t t_us)
{
	CContext& c = f.ui;
	if (f.ps.fields.empty() || !c.Pressed(f.ps.fields.back()) || !c.PressDouble()) return;
	SEdRecCamera rec = {};
	const float fov = f.m.RecCamera(t_us, rec) && rec.present && rec.fov >= 1 && rec.fov <= 170 ? rec.fov : 90.f;
	Push(f, CMD_KEY_FIELD, eFieldFov, 0, fov);
	c.ClearFocus();
	c.SetFocus(0);
}

void Keys(SEdPanelIn& f, SGrid& g, const SCamShot& shot, int shot_index)
{
	CContext& c = f.ui;
	const std::vector<int>& sel = f.s.sel.keys;
	const SCamKey& k = shot.path.key[sel[0]];
	const bool one = sel.size() == 1;
	char text[64], title[64], note[64];
	if (one) snprintf(title, sizeof(title), "Key %d of %d", sel[0] + 1, (int)shot.path.key.size());
	else snprintf(title, sizeof(title), "%d keys", (int)sel.size());
	snprintf(note, sizeof(note), "shot %d", shot_index + 1);
	Heading(c, g.Line(c.Px(kEdCaptionH)), kEdShotColour[shot.kind], title, note);

	const int64_t t = EdKeyTime(f.p, shot_index, sel[0]);
	EdTimeText(t, 3, false, text, sizeof(text));
	char after[32];
	snprintf(after, sizeof(after), "+%.3f s", (double)k.t_us * 1e-6);
	ValueWithCaption(c, g.Cell(0, 2), one ? "time" : "first key", text, t == f.s.play.t_us ? kAccentText : kText);
	ValueWithCaption(c, g.Cell(1, 2), "in the shot", after);
	g.Next();
	if (one)
	{
		KeyField(f, g.Cell(0, 3), "x", "x", k.pos[0], eFieldPosX, 0.01f, -1e5f, 1e5f, 3);
		KeyField(f, g.Cell(1, 3), "y", "y", k.pos[1], eFieldPosY, 0.01f, -1e5f, 1e5f, 3);
		KeyField(f, g.Cell(2, 3), "z", "z", k.pos[2], eFieldPosZ, 0.01f, -1e5f, 1e5f, 3);
		g.Next();
		KeyField(f, g.Cell(0, 3), "yaw", "yaw", k.yaw, eFieldYaw, 0.5f, -1e5f, 1e5f, 2);
		KeyField(f, g.Cell(1, 3), "pitch", "pitch", k.pitch, eFieldPitch, 0.2f, -89, 89, 2);
	}
	KeyField(f, g.Cell(one ? 2 : 0, 3), "roll", "roll", k.roll, eFieldRoll, 0.1f, -1e5f, 1e5f, 2);
	if (!one) { KeyField(f, g.Cell(1, 3), "fov", "fov", k.fov, eFieldFov, 0.1f, 1, 170, 1); FovReset(f, t); g.Next(); }
	else
	{
		g.Next();
		// Nudges of the yaw (the TAS editor has them beside its yaw dial; the dial is not taken over).
		{
			const SRect line = g.Line(Max(c.Px(kEdFieldH), c.Draw().LineHeight(eFontSmall) + c.Px(8)));
			const float label_w = Snap(c.Draw().TextWidth(eFontSmall, "yaw") + c.Px(10));
			Label(c, MakeRect(line.x0, line.y0, label_w, Height(line)), eFontSmall, kTextDim, "yaw");
			static const char* const labels[4] = { "-1", "-0.1", "+0.1", "+1" };
			static const float steps[4] = { -1, -0.1f, 0.1f, 1 };
			const float w = (Width(line) - label_w - c.Px(6) * 3) / 4;
			for (int i = 0; i < 4; ++i)
			{
				c.PushId("nudge", i);
				if (Button(c, MakeRect(Snap(line.x0 + label_w + (w + c.Px(6)) * i), line.y0, Snap(w), Height(line)), labels[i]))
					Push(f, CMD_KEY_FIELD, eFieldYaw, 0, (float)((double)k.yaw + steps[i]));
				c.PopId();
			}
		}
		KeyField(f, g.Cell(0, 3), "fov", "fov", k.fov, eFieldFov, 0.1f, 1, 170, 1);
		FovReset(f, t);
		KeyField(f, g.Cell(1, 3), "weight", "look-at w", k.look_weight, eFieldLookWeight, 0.01f, 0, 1, 2);
		// Look-at: what the key looks at, and whether it can be found at the key's time.
		const SRect cell = g.Cell(2, 3);
		const float cap_h = c.Draw().LineHeight(eFontSmall);
		Label(c, MakeRect(cell.x0, cell.y0, Width(cell), cap_h), eFontSmall, kTextDim, "look-at");
		const SRect chip = MakeRect(cell.x0, cell.y0 + cap_h + c.Px(2), Width(cell), Height(cell) - cap_h - c.Px(2));
		const char* target = k.look_kind == eLookActor ? "actor" : k.look_kind == eLookPuppet ? k.look_name : k.look_kind == eLookPoint ? "point" : "none";
		const char* slash = k.look_kind == eLookPuppet ? strrchr(target, '\\') : 0;
		SEdCamOut cam;
		bool missing = false;
		if (k.look_kind != eLookNone) { EdCamShot(shot, f.m, t, cam); missing = cam.pose.target_missing; }
		c.PushId("look");
		if (Chip(c, chip, slash ? slash + 1 : target, missing ? kError : k.look_kind != eLookNone ? kCatLook : kChipPlain, k.look_kind != eLookNone) && k.look_kind != eLookNone)
			Push(f, CMD_LOOK_TARGET);
		if (c.PointerIn(chip))
		{
			// The chip may be cut: the tooltip names the whole target first.
			char tip[200];
			snprintf(tip, sizeof(tip), missing ? "%s is not there at this time: the path's own direction is used" : "%s. V sets the target under the pointer, or clears it", target);
			c.RequestTooltip(tip);
		}
		c.PopId();
		g.Next();
		if (missing) Label(c, g.Line(c.Draw().LineHeight(eFontSmall)), eFontSmall, kError, "target missing at this key");
		// Where the key looks relative to its target (H.6: offset[3]).
		if (k.look_kind != eLookNone)
		{
			KeyField(f, g.Cell(0, 3), "look x", "offset x", k.look_offset[0], eFieldLookX, 0.01f, -1e4f, 1e4f, 2);
			KeyField(f, g.Cell(1, 3), "look y", "offset y", k.look_offset[1], eFieldLookY, 0.01f, -1e4f, 1e4f, 2);
			KeyField(f, g.Cell(2, 3), "look z", "offset z", k.look_offset[2], eFieldLookZ, 0.01f, -1e4f, 1e4f, 2);
			g.Next();
		}
	}
	// Channels P D R F.
	{
		const SRect line = g.Line(Max(c.Px(kEdFieldH), c.Draw().LineHeight(eFontSmall) + c.Px(8)));
		const float label_w = Snap(c.Draw().TextWidth(eFontSmall, "channels") + c.Px(10));
		Label(c, MakeRect(line.x0, line.y0, label_w, Height(line)), eFontSmall, kTextDim, "channels");
		const char* const names[4] = { "P", "D", "R", "F" };
		const char* const tips[4] = { "Position", "Direction: yaw, pitch and look-at", "Roll", "Field of view" };
		uint32_t mask = 0;
		for (size_t i = 0; i < sel.size(); ++i) mask |= shot.path.key[sel[i]].mask;
		const float w = (Width(line) - label_w - c.Px(6) * 3) / 4;
		for (int i = 0; i < 4; ++i)
		{
			const SRect b = MakeRect(Snap(line.x0 + label_w + (w + c.Px(6)) * i), line.y0, Snap(w), Height(line));
			c.PushId("channel", i);
			const bool on = (mask >> i & 1) != 0;
			if (ToggleButton(c, b, names[i], on, kAccent))
			{
				const uint32_t wanted = mask ^ (1u << i);
				if (wanted) Push(f, CMD_KEY_CHANNEL, (int)wanted);
			}
			if (c.PointerIn(b)) c.RequestTooltip(tips[i]);
			c.PopId();
		}
	}
	// The key in its path: the camera's speed there and a way to the key (parity with the TAS editor's summary).
	if (one)
	{
		const float speed = EdPathSpeed(shot, t);
		char value[32];
		snprintf(value, sizeof(value), "%.2f m/s", speed);
		ValueWithCaption(c, g.Cell(0, 2), "speed at the key", value);
		const SRect cell = g.Cell(1, 2);
		const float cap_h = c.Draw().LineHeight(eFontSmall);
		c.PushId("go to key");
		if (Button(c, MakeRect(cell.x0, cell.y0 + cap_h + c.Px(2), Width(cell), Height(cell) - cap_h - c.Px(2)), "Go to key", kWidget, kText, t != f.s.play.t_us && shot.kind == eShotPath))
			Push(f, CMD_SEEK, 0, t);
		c.PopId();
		g.Next();
	}
}

void ShotPart(SEdPanelIn& f, SGrid& g, const SCamShot& shot, int index, bool heading)
{
	CContext& c = f.ui;
	char text[64], note[32];
	if (heading)
	{
		snprintf(note, sizeof(note), "shot %d", index + 1);
		Heading(c, g.Line(c.Px(kEdCaptionH)), kEdShotColour[shot.kind], kEdShotKind[shot.kind], note);
		std::string name = shot.name;
		if (TextWithCaption(f, g.Line(g.cell_h), "name", "name", name, kEdNameSize - 1)) PushText(f, CMD_KEY_FIELD, eFieldName, name.c_str());
		// In and out as typed times (finding 3 of the review): exact microseconds, never a float.
		char from[24], to[24];
		EdTimeText(shot.t_in, 3, false, from, sizeof(from));
		EdTimeText(shot.t_out, 3, false, to, sizeof(to));
		std::string in_text = from, out_text = to;
		int64_t t = 0;
		if (TextWithCaption(f, g.Cell(0, 2), "shot in", "in", in_text, 15) && EdTimeParse(in_text.c_str(), t)) Push(f, CMD_KEY_FIELD, eFieldShotIn, t);
		if (TextWithCaption(f, g.Cell(1, 2), "shot out", "out", out_text, 15) && EdTimeParse(out_text.c_str(), t)) Push(f, CMD_KEY_FIELD, eFieldShotOut, t);
		g.Next();
	}
	else Caption(c, g.Line(c.Px(kEdCaptionH)), "Path of the shot");
	if (shot.kind == eShotFreeze && heading)
	{
		// Extra K.2: the world stands while the camera travels.
		char held[24], line[64];
		EdTimeText(shot.t_in, 3, false, held, sizeof(held));
		snprintf(line, sizeof(line), "the world stands at %s", held);
		Label(c, g.Line(c.Draw().LineHeight(eFontSmall)), eFontSmall, kTextDim, line);
	}
	if (EdIsPath(shot))
	{
		const bool keys = shot.path.key.size() >= 2;
		float seconds = keys ? (float)((double)shot.path.key.back().t_us * 1e-6) : 0;
		if (heading)
		{
			const float was = seconds;
			// The field has two decimals: whole hundredths of a second, carried in microseconds. A path of fewer
			// than two keys has no duration to scale.
			if (!keys) c.PushDisabled("A path needs two keys to have a duration");
			if (NumberWithCaption(f, g.Cell(0, 2), "duration", "duration, s", seconds, 0.01f, 0.01f, 86400, 2) && keys && seconds != was)
				Push(f, CMD_PATH_TOOL, eToolScale, (int64_t)floor((double)seconds * 100 + 0.5) * 10000);
			if (!keys) c.PopDisabled();
			snprintf(text, sizeof(text), "%d", (int)shot.path.key.size());
			ValueWithCaption(c, g.Cell(1, 2), "keys", text);
			g.Next();
		}
		const SRect line = g.Line(Max(c.Px(kEdFieldH), c.Draw().LineHeight(eFontSmall) + c.Px(8)));
		const char* const curves[2] = { "Smooth", "Linear" };
		int curve = shot.path.curve;
		const SRect seg = MakeRect(line.x0, line.y0, Snap(Width(line) * 0.6f), Height(line));
		c.PushId("curve");
		if (Segmented(c, seg, curves, 2, curve, kAccent)) Push(f, CMD_KEY_FIELD, eFieldCurve, 0, (float)curve);
		c.PopId();
		c.PushId("ease");
		if (ToggleButton(c, MakeRect(seg.x1 + c.Px(6), line.y0, line.x1 - seg.x1 - c.Px(6), Height(line)), "ease ends", shot.path.ease_ends, kAccent))
			Push(f, CMD_KEY_FIELD, eFieldEaseEnds, 0, shot.path.ease_ends ? 0.f : 1.f);
		c.PopId();
	}
	else if (shot.kind == eShotFirst)
	{
		// Extra K.1: the recorded rotation smoothed over this many seconds of demo time, centred.
		KeyField(f, g.Cell(0, 2), "smooth", "smooth, s", Min(shot.view.lag, kEdSmoothMax), eFieldViewLag, 0.005f, 0, kEdSmoothMax, 3);
		ValueWithCaption(c, g.Cell(1, 2), "rotation", shot.view.lag > 0 ? "smoothed" : "as recorded", kTextDim);
		g.Next();
	}
	else if (shot.kind == eShotThird || shot.kind == eShotFollow)
	{
		KeyField(f, g.Cell(0, 3), "distance", "distance", shot.view.distance, eFieldViewDistance, 0.01f, 0, kEdFollowMax, 2);
		KeyField(f, g.Cell(1, 3), "height", "height", shot.view.height, eFieldViewHeight, 0.01f, -100, 100, 2);
		KeyField(f, g.Cell(2, 3), "lag", "lag, s", shot.view.lag, eFieldViewLag, 0.01f, 0, 1, 2);
		g.Next();
		if (shot.kind == eShotThird)
		{
			// The offsets about the recorded direction (H.4, P26c).
			KeyField(f, g.Cell(0, 2), "yaw offset", "yaw offset", shot.view.yaw, eFieldViewYaw, 0.5f, -1e5f, 1e5f, 1);
			KeyField(f, g.Cell(1, 2), "pitch offset", "pitch offset", shot.view.pitch, eFieldViewPitch, 0.2f, -kEdMaxPitch, kEdMaxPitch, 1);
			g.Next();
		}
		if (shot.kind == eShotFollow)
		{
			KeyField(f, g.Cell(0, 3), "orbit yaw", "orbit yaw", shot.view.yaw, eFieldViewYaw, 0.5f, -1e5f, 1e5f, 1);
			KeyField(f, g.Cell(1, 3), "orbit pitch", "orbit pitch", shot.view.pitch, eFieldViewPitch, 0.2f, -kEdMaxPitch, kEdMaxPitch, 1);
			const SRect cell = g.Cell(2, 3);
			const float cap_h = c.Draw().LineHeight(eFontSmall);
			c.PushId("chase");
			if (ToggleButton(c, MakeRect(cell.x0, cell.y0 + cap_h + c.Px(2), Width(cell), Height(cell) - cap_h - c.Px(2)), "chase", shot.view.chase, kAccent))
				Push(f, CMD_KEY_FIELD, eFieldViewChase, 0, shot.view.chase ? 0.f : 1.f);
			c.PopId();
			g.Next();
		}
	}
	// What a shot can do: play on a line of its own, the path tools of the outline's menu under it.
	const float button_h = Max(c.Px(kButtonH), c.Draw().LineHeight(eFontSmall) + c.Px(10));
	if (Button(c, g.Line(button_h), "Play the shot (Enter)", kAccent, kOnAccent)) Push(f, CMD_SHOT_PLAY);
	if (EdIsPath(shot))
	{
		const SRect line = g.Line(button_h);
		const float w = Snap((Width(line) - c.Px(6)) * 0.5f);
		if (Button(c, MakeRect(line.x0, line.y0, w, Height(line)), "Even speed", kWidget, kText, shot.path.key.size() >= 2)) Push(f, CMD_PATH_TOOL, eToolEvenSpeed);
		if (Button(c, MakeRect(line.x0 + w + c.Px(6), line.y0, line.x1 - line.x0 - w - c.Px(6), Height(line)), "Reverse", kWidget, kText, shot.path.key.size() >= 2))
			Push(f, CMD_PATH_TOOL, eToolReverse);
	}
}

}   // namespace panel_detail

// Hints for the settings whose label does not say when they work. 0 shows the label.
// A tooltip is one line without wrapping, so keep each below about 110 characters.
// SrmEffectorParams.inl would be the wrong place: every edit there rebuilds all shaders.
static const char* FxTip(int key)
{
	switch (key)
	{
	case rayDebug: return "Bounce and Occlusion show raw samples before filtering. Turn this off to judge the picture.";
	case giBlend: return "0 off, 3 light, 12 strong. Above 12 helps mainly with the Low filter or in rooms with little light.";
	case giSmooth: return "Mainly for the Low filter or a coarse ray grid. With High, use Ray blending instead.";
	case reflBlend: return "0 keeps sharp mirrors, 3 light, 12 strong. Smooths reflected light without extra rays.";
	case reflIncrement: return "Works from 3 rays per sample. Higher values pull the inner rays closer to the mirror ray.";
	case reflRain: return "How strongly rain smooths and brightens surfaces. Values above 1 matter only in light rain.";
	case groundStrength: case groundRough:
	case stoneStrength: case stoneRough:
	case roadStrength: case roadRough:
	case woodStrength: case woodRough:
	case metalStrength: case metalRough:
		return "Dry surfaces reflect only up close and at a flat angle. Lower the roughness or add rain for more.";
	case hdrMax: return "Upper limit of the automatic exposure. Raise it above 1 to let dark scenes brighten.";
	case hdrSensitivity: return "How strongly brightness steers exposure. Dark scenes brighten only if Adapt maximum is above 1.";
	case hdrPrecision: return "0 measures the whole picture. Higher values favour the point set by Focus X and Y.";
	case hdrFocus: case hdrFocusY: return "Works only with Focus precision above 0.";
	}
	return 0;
}

static void EffectsPanel(SEdPanelIn& f, const SRect& r)
{
	using namespace panel_detail;
	CContext& c = f.ui;
	Panel(c, r);
	c.PushId("effects");
	const SRect inner = Inset(r, c.Px(10));
	const float line = c.Px(26), gap = c.Px(4), w = Width(inner);
	float y = inner.y0;
	Label(c, MakeRect(inner.x0, y, w, line), eFontSmall, kTextDim, "WORLD EFFECTS");
	y += line;
	const char* status = f.s.effects_bypass ? "Preview bypassed" : !f.p.effectors.Any() ? "All effects off" : f.m.EffectsStatus();
	const SRect status_rect = MakeRect(inner.x0, y, w, line);
	Label(c, status_rect, eFontSmall, f.s.effects_bypass ? kWarning : kText, status);
	if (c.PointerIn(status_rect)) c.RequestTooltip(status);
	y += line + gap;
	if (ToggleButton(c, MakeRect(inner.x0, y, w * .5f - gap, line), "Preview bypass", f.s.effects_bypass, kWarning)) Push(f, CMD_FX_BYPASS);
	const bool order = f.ps.fx_group == FxGroups;
	if (Button(c, MakeRect(inner.x0 + w * .5f, y, w * .5f, line), order ? "Reset order" : "Reset group",
		kWidget, kText, !order || !FxOrderDefault(f.p.effectors)))
		Push(f, order ? CMD_FX_ORDER_RESET : CMD_FX_RESET, f.ps.fx_group);
	y += line + gap * 2;
	const char* groups[FxGroups + 1] = { "Rays", "GI", "Reflect", "Surface", "AO", "HDR", "Curves", "Order" };
	const float cell = w / 4;
	for (int i = 0; i <= FxGroups; ++i)
	{
		c.PushId("group", i);
		const float shift = i == FxBounce ? -c.Px(6) : (i == FxReflection || i == FxSurface) ? -c.Px(13) : 0;
		const float extra = i == FxTrace ? -c.Px(6) : i == FxBounce ? -c.Px(7) : i == FxSurface ? c.Px(13) : 0;
		const SRect chip = MakeRect(inner.x0 + (i % 4) * cell + shift, y + (i / 4) * (line + gap), cell - gap + extra, line);
		if (EdChoiceChip(c, chip, groups[i], i == f.ps.fx_group)) f.ps.fx_group = i;
		c.PopId();
	}
	y += (line + gap) * 2 + gap;
	SRect rows = MakeRect(inner.x0, y, w, inner.y1 - y);
	const float row_h = c.Px(39);
	if (f.ps.fx_group == FxGroups)
	{
		static const char* const layers[FxLayerCount] = { "GI", "Reflections", "AO", "HDR", "Curves" };
		Label(c, MakeRect(rows.x0, rows.y0, Width(rows), line), eFontSmall, kTextDim, "First applied to last applied");
		rows.y0 += line + gap;
		float scroll = 0;
		c.PushId("layer order");
		if (BeginScroll(c, rows, "body", FxLayerCount * row_h, scroll))
		{
			const float right = FxLayerCount * row_h > Height(rows) ? rows.x1 - c.Px(kScrollBarW) - gap : rows.x1;
			const float arrow = (right - rows.x0) * .27f;
			y = rows.y0 - scroll;
			for (int i = 0; i < FxLayerCount; ++i, y += row_h)
			{
				const FxLayer layer = FxLayerAt(f.p.effectors, i);
				c.PushId("layer", layer);
				Label(c, MakeRect(rows.x0, y, right - rows.x0 - 2 * arrow, row_h), eFontSmall, kText, layers[layer]);
				c.PushId("earlier");
				if (Button(c, MakeRect(right - 2 * arrow, y + gap, arrow - gap, row_h - gap * 2), "Earlier", kWidget, kText, i > 0))
					Push(f, CMD_FX_MOVE, i, i - 1);
				c.PopId();
				c.PushId("later");
				if (Button(c, MakeRect(right - arrow, y + gap, arrow, row_h - gap * 2), "Later", kWidget, kText, i + 1 < FxLayerCount))
					Push(f, CMD_FX_MOVE, i, i + 1);
				c.PopId();
				c.PopId();
			}
		}
		EndScroll(c);
		c.PopId();
		c.PopId();
		return;
	}
	int count = 0;
	for (int i = 0; i < FxCount; ++i) if (FxInfo(i).group == f.ps.fx_group) ++count;
	float scroll = 0;
	c.PushId("settings", f.ps.fx_group);
	if (BeginScroll(c, rows, "body", count * row_h, scroll))
	{
		const float right = count * row_h > Height(rows) ? rows.x1 - c.Px(kScrollBarW) - gap : rows.x1;
		y = rows.y0 - scroll;
		for (int i = 0; i < FxCount; ++i)
		{
			const FxParam& param = FxInfo(i);
			if (param.group != f.ps.fx_group) continue;
			const SRect label = MakeRect(rows.x0, y, (right - rows.x0) * .52f, row_h);
			const SRect field = MakeRect(label.x1, y + gap, right - label.x1, row_h - gap * 2);
			Label(c, label, eFontSmall, kTextDim, param.label);
			if (c.PointerIn(label)) {
				const char* tip = FxTip(i);
				c.RequestTooltip(tip ? tip : param.label);
			}
			float value = f.p.effectors.v[i];
			c.PushId(param.name);
			if (!strcmp(param.items, "Off|On"))
			{
				if (ToggleButton(c, field, value ? "On" : "Off", value != 0, kAccent)) Push(f, CMD_FX_SET, i, 0, value ? 0.f : 1.f);
			}
			else if (*param.items)
			{
				std::vector<std::string> items;
				const char* begin = param.items;
				for (const char* p = begin;; ++p)
					if (*p == '|' || !*p) { items.push_back(std::string(begin, p)); if (!*p) break; begin = p + 1; }
				const int index = (int)value;
				const float arrow = c.Px(23);
				c.PushId("previous");
				if (IconButton(c, MakeRect(field.x0, field.y0, arrow, Height(field)), eIconStepBack, "Previous", kText, true, kWidget)) Push(f, CMD_FX_SET, i, 0, (float)((index + items.size() - 1) % items.size()));
				c.PopId();
				c.PushId("next");
				if (IconButton(c, MakeRect(field.x1 - arrow, field.y0, arrow, Height(field)), eIconStepForward, "Next", kText, true, kWidget)) Push(f, CMD_FX_SET, i, 0, (float)((index + 1) % items.size()));
				c.PopId();
				const SRect choice = MakeRect(field.x0 + arrow, field.y0, Width(field) - arrow * 2, Height(field));
				Label(c, choice, eFontSmall, kText, items[index].c_str());
				if (c.PointerIn(choice)) c.RequestTooltip(items[index].c_str());
			}
			else
			{
				f.ps.fields.push_back(c.MakeId("value"));
				const int decimals = param.step >= 1 ? 0 : param.step >= .1f ? 1 : 2;
				if (NumberField(c, field, "value", value, param.step, param.low, param.high, decimals)) Push(f, CMD_FX_SET, i, 0, value);
			}
			c.PopId();
			y += row_h;
		}
	}
	EndScroll(c);
	c.PopId();
	c.PopId();
}

void EdInspector(SEdPanelIn& f, const SRect& r, int64_t sealed_us)
{
	using namespace panel_detail;
	if (Empty(r) || !EdInspectorWanted(f.s, f.p)) return;
	if (f.s.effects_open) { EffectsPanel(f, r); return; }
	CContext& c = f.ui;
	Panel(c, r);
	c.PushId("inspector");
	const float pad = c.Px(kInspectorPad);
	const SRect inner = { r.x0 + pad, r.y0 + pad, r.x1 - pad, r.y1 - pad };
	(void)sealed_us;
	float& content_h = f.ps.inspector_h;                            // of the last frame: the scroll region needs it before the content is laid out
	float scroll = 0;
	if (BeginScroll(c, inner, "body", content_h, scroll))
	{
		const float right = content_h > Height(inner) ? inner.x1 - c.Px(kScrollBarW) - c.Px(6) : inner.x1;
		SGrid g(f, inner.x0, right, inner.y0 - scroll);
		const SEdSelection& sel = f.s.sel;
		char text[64], title[64];
		switch (sel.kind)
		{
		case eSelKeys: case eSelShot: {
			const SCamShot& shot = f.p.shots[sel.shot];
			if (sel.kind == eSelKeys && !sel.keys.empty() && sel.keys.back() < (int)shot.path.key.size())
			{
				Keys(f, g, shot, sel.shot);
				g.y += c.Px(6);
				ShotPart(f, g, shot, sel.shot, false);
			}
			else ShotPart(f, g, shot, sel.shot, true);
			break; }
		case eSelSpeed: {
			const SSpeedKey& k = f.p.speed[sel.index];
			snprintf(title, sizeof(title), "Speed key %d of %d", sel.index + 1, (int)f.p.speed.size());
			Heading(c, g.Line(c.Px(kEdCaptionH)), kColourSpeed, title, "");
			EdTimeText(k.t_us, 3, false, text, sizeof(text));
			ValueWithCaption(c, g.Cell(0, 2), "time", text, k.t_us == f.s.play.t_us ? kAccentText : kText);
			float v = k.v;
			if (NumberWithCaption(f, g.Cell(1, 2), "speed", "speed", v, 0.01f, kSpeedMin, kSpeedMax, 2) && v != k.v) Push(f, CMD_SPEED_KEY_SET, 0, k.t_us, v);
			g.Next();
			Label(c, g.Line(c.Draw().LineHeight(eFontSmall)), eFontSmall, kTextDim, "0.05 to 8: film time");
			Label(c, g.Line(c.Draw().LineHeight(eFontSmall)), eFontSmall, kTextDim, "follows the speed keys");
			break; }
		case eSelRange: {
			const SEdRange& range = f.p.ranges[sel.index];
			char from[24], to[24], length[24];
			EdTimeText(range.t_in, 3, true, from, sizeof(from)); EdTimeText(range.t_out, 3, true, to, sizeof(to));
			snprintf(length, sizeof(length), "%.3f s", (double)(range.t_out - range.t_in) * 1e-6);
			Heading(c, g.Line(c.Px(kEdCaptionH)), kColourRange, "Range", length);
			std::string name = range.name;
			if (TextWithCaption(f, g.Line(g.cell_h), "name", "name", name, kEdNameSize - 1)) PushText(f, CMD_KEY_FIELD, eFieldName, name.c_str());
			ValueWithCaption(c, g.Cell(0, 2), "in  [", from);
			ValueWithCaption(c, g.Cell(1, 2), "out  ]", to);
			g.Next();
			// Where no shot covers the range: the view it falls back to.
			const float cap_h = c.Draw().LineHeight(eFontSmall);
			Label(c, g.Line(cap_h), eFontSmall, kTextDim, "where no shot is");
			const char* const views[4] = { "Free", "Follow", "First", "Third" };
			int view = range.fallback_view >= eViewFree && range.fallback_view <= eViewThird ? range.fallback_view - 1 : 2;
			c.PushId("fallback");
			if (Segmented(c, g.Line(Max(c.Px(kEdFieldH), cap_h + c.Px(8))), views, 4, view, kAccent)) Push(f, CMD_KEY_FIELD, eFieldRangeView, 0, (float)(view + 1));
			c.PopId();
			Label(c, g.Line(cap_h), eFontSmall, kTextDim, "preset");
			{
				// The five of the game, then those of the user (they hold for every demo).
				std::vector<std::string> names;
				SEdRenderParams scratch;
				for (int i = 0; ; ++i) { const char* preset = EdPresetBuiltIn(i, scratch); if (!preset) break; names.push_back(preset); }
				char user[kEdMaxPresets][32];
				const int users = f.ctx.presets_text.empty() ? 0 : EdPresetNames(f.ctx.presets_text.data(), f.ctx.presets_text.size(), user, kEdMaxPresets);
				for (int i = 0; i < users; ++i) if (!EdPresetIsBuiltIn(user[i])) names.push_back(user[i]);
				float x = g.x0;
				for (size_t i = 0; i < names.size(); ++i)
				{
					const char* preset = names[i].c_str();
					const float w = ChipW(c, preset);
					if (x > g.x0 && x + w > g.x1) { x = g.x0; g.y += c.Px(kHudChipH) + c.Px(6); }
					c.PushId("preset", (int)i);
					if (EdChoiceChip(c, MakeRect(x, g.y, w, c.Px(kHudChipH)), preset, !strcmp(preset, range.preset))) PushText(f, CMD_KEY_FIELD, eFieldRangePreset, preset);
					c.PopId();
					x += w + c.Px(6);
				}
				g.y += c.Px(kHudChipH) + g.gap;
			}
			const SRect line = g.Line(Max(c.Px(kButtonH), c.Draw().LineHeight(eFontSmall) + c.Px(10)));
			if (Button(c, MakeRect(line.x0, line.y0, Snap(Width(line) * 0.5f - c.Px(3)), Height(line)), "Render... (F5)", kAccent, kOnAccent)) Push(f, CMD_RENDER_DIALOG);
			if (Button(c, MakeRect(Snap(line.x0 + Width(line) * 0.5f + c.Px(3)), line.y0, line.x1 - Snap(line.x0 + Width(line) * 0.5f + c.Px(3)), Height(line)), f.s.play.loop ? "Loop on (L)" : "Loop (L)"))
				Push(f, CMD_LOOP);
			break; }
		case eSelBookmark: {
			const SEdBookmark& b = f.p.bookmarks[sel.index];
			Heading(c, g.Line(c.Px(kEdCaptionH)), kColourBookmark, "Bookmark", b.name);
			std::string name = b.name;
			if (TextWithCaption(f, g.Line(g.cell_h), "name", "name", name, kEdNameSize - 1)) PushText(f, CMD_KEY_FIELD, eFieldName, name.c_str());
			EdTimeText(b.t_us, 3, false, text, sizeof(text));
			ValueWithCaption(c, g.Cell(0, 2), "time", text, b.t_us == f.s.play.t_us ? kAccentText : kText);
			const SRect cell = g.Cell(1, 2);
			const float cap_h = c.Draw().LineHeight(eFontSmall);
			if (Button(c, MakeRect(cell.x0, cell.y0 + cap_h + c.Px(2), Width(cell), Height(cell) - cap_h - c.Px(2)), "Go there")) Push(f, CMD_SEEK, 0, b.t_us);
			g.Next();
			Label(c, g.Line(cap_h), eFontSmall, kTextDim, "N goes to the next bookmark");
			break; }
		default: {
			// Nothing selected in the third person view: its values (H.4), moved by the wheel and the right drag.
			const SCamView v = EdThirdViewOf(f.s.view);
			Heading(c, g.Line(c.Px(kEdCaptionH)), kEdShotColour[eShotThird], "Third person view", "4");
			KeyField(f, g.Cell(0, 3), "third distance", "distance", v.distance, eFieldThirdDist, 0.01f, kEdFollowMin, kEdFollowMax, 2);
			KeyField(f, g.Cell(1, 3), "third height", "height", v.height, eFieldThirdHeight, 0.01f, -100, 100, 2);
			KeyField(f, g.Cell(2, 3), "third lag", "lag, s", v.lag, eFieldThirdLag, 0.01f, 0, 1, 2);
			g.Next();
			KeyField(f, g.Cell(0, 2), "third yaw", "yaw offset", v.yaw, eFieldThirdYaw, 0.5f, -1e5f, 1e5f, 1);
			KeyField(f, g.Cell(1, 2), "third pitch", "pitch offset", v.pitch, eFieldThirdPitch, 0.2f, -kEdMaxPitch, kEdMaxPitch, 1);
			g.Next();
			const float cap_h = c.Draw().LineHeight(eFontSmall);
			Label(c, g.Line(cap_h), eFontSmall, kTextDim, "wheel: distance; right drag: the offsets");
			Label(c, g.Line(cap_h), eFontSmall, kTextDim, "+ Third person shot keeps these values");
			break; }
		}
		content_h = g.y + scroll - inner.y0;
	}
	EndScroll(c);
	c.PopId();
}

// ---------------------------------------------------------------------------------------------
// Popups, menu, help, path dialogs
// ---------------------------------------------------------------------------------------------
void EdPopups(SEdPanelIn& f, const SEdPanelRects& rects)
{
	using namespace panel_detail;
	CContext& c = f.ui;
	SEdPanelState& ps = f.ps;
	if (ps.add_menu_open)
	{
		const char* const items[] = { "Path shot (camera keys)", "First person shot", "Third person shot", "Follow shot", "Freeze shot", "Load path file..." };
		const char* const offered[] = { items[0], items[1], items[2], items[3], items[5] };
		int chosen = Menu(c, "add shot", ps.add_menu_x, ps.add_menu_y, g_ed_extras ? items : offered, g_ed_extras ? 6 : 5, ps.add_menu_open);
		if (!g_ed_extras && chosen == 4) chosen = 5;
		if (chosen >= 0 && chosen < eShotCount) Push(f, CMD_SHOT_ADD, chosen);
		if (chosen == 5) { ps.path_name.clear(); ps.path_mode = eLoadInPlace; ps.want_dialog = eDialogPathLoad; }
	}
	if (ps.shot_menu_open)
	{
		const int shot = ps.shot_menu_shot;
		const bool path = shot >= 0 && shot < (int)f.p.shots.size() && EdIsPath(f.p.shots[shot]) && !f.p.shots[shot].path.key.empty();
		const char* const items[] = { "Play the shot", "Even speed", "Move to the camera", "Rotate 90 left", "Rotate 90 right", "Reverse", "Start at the playhead",
		                              "Save as path file...", "Copy", "Duplicate", "Delete" };
		const bool enabled[] = { true, path, path, path, path, path, true, path, true, true, true };
		const int chosen = Menu(c, "shot tools", ps.shot_menu_x, ps.shot_menu_y, items, 11, ps.shot_menu_open, enabled);
		if (chosen >= 0 && shot >= 0 && shot < (int)f.p.shots.size())
		{
			const int64_t shift = f.s.play.t_us - f.p.shots[shot].t_in;
			switch (chosen)
			{
			case 0: Push(f, CMD_SHOT_PLAY); break;
			case 1: Push(f, CMD_PATH_TOOL, eToolEvenSpeed); break;
			case 2: Push(f, CMD_PATH_TOOL, eToolMoveHere); break;
			case 3: Push(f, CMD_PATH_TOOL, eToolRotate, 0, -90); break;
			case 4: Push(f, CMD_PATH_TOOL, eToolRotate, 0, 90); break;
			case 5: Push(f, CMD_PATH_TOOL, eToolReverse); break;
			case 6: if (shift) Push(f, CMD_PATH_TOOL, eToolShift, shift); break;
			case 7: { char file[kCamNameSize]; EdNameReduce(f.p.shots[shot].name, file, sizeof(file)); ps.path_name = file; } ps.want_dialog = eDialogPathSave; break;
			case 8: Push(f, CMD_COPY); break;
			case 9: Push(f, CMD_DUPLICATE); break;
			case 10: Push(f, CMD_DELETE); break;
			}
		}
	}
	// The editor menu hangs under the menu button.
	if (f.s.dialog == eDialogMenu)
	{
		ps.menu_open = true;
		char save[64];
		snprintf(save, sizeof(save), f.ctx.dirty ? "Save project (changed)" : "Save project");
		const char* const items[eMenuCount] = { "Resume", save, "Keys", "Help", "Open the recovery copy", "Open the project of another take", "Close demo" };
		const bool enabled[eMenuCount] = { true, true, true, true, f.ctx.recovery, f.ctx.foreign, true };
		// The menu opens over the outline: the panels go dark and the menu gets an opaque ground (Menu's fill lets text through).
		const float x = rects.top.x0 + c.Px(6), y = rects.top.y1 + c.Px(kTopBarMenuDrop);
		c.Draw().Rect(rects.screen, kShade);
		{
			CDrawList& o = c.Overlay();
			const float pad = c.Px(kMenuPad), row_h = TextRowHeightAtLeast(c, c.Px(kMenuRowH), eFontSmall);
			float w = c.Px(kMenuMinW);
			for (int i = 0; i < eMenuCount; ++i) w = Max(w, Snap(o.TextWidth(eFontSmall, items[i]) + c.Px(kPadX) * 2 + pad * 2));
			o.RoundRect(MakeRect(Snap(x), Snap(y), w, row_h * eMenuCount + pad * 2), c.Px(kRadiusPanel), 0xFF161A21);
		}
		const int chosen = Menu(c, "editor menu", x, y, items, eMenuCount, ps.menu_open, enabled);
		if (chosen >= 0) Push(f, CMD_MENU, chosen);
		else if (!ps.menu_open) Push(f, CMD_MENU, eMenuResume);    // closed by a press outside or by Esc
	}
	else ps.menu_open = false;
}

SRect EdDialogFrame(CContext& c, const SRect& screen, float w_ref, float h_ref, const char* title)
{
	CDrawList& d = c.Draw();
	d.Rect(screen, panel_detail::kShade);
	c.BlockMouse(screen);
	const float w = panel_detail::Min(c.Px(w_ref), Width(screen) - c.Px(24)), h = panel_detail::Min(c.Px(h_ref), Height(screen) - c.Px(24));
	const SRect r = MakeRect(Snap(panel_detail::Mid(screen.x0, screen.x1) - w * 0.5f), Snap(panel_detail::Mid(screen.y0, screen.y1) - h * 0.5f), Snap(w), Snap(h));
	Panel(c, r);
	d.RoundRect(r, c.Px(kRadiusPanel), 0xF0141820);               // a dialog stands out from the panels behind it
	d.RoundRectLine(r, c.Px(kRadiusPanel), 1, kPanelLine);
	const float pad = c.Px(kEdDialogPad);
	Label(c, MakeRect(r.x0 + pad, r.y0 + pad, w - pad * 2, d.LineHeight(eFontTitle)), eFontTitle, kText, title);
	return MakeRect(r.x0 + pad, r.y0 + pad + d.LineHeight(eFontTitle) + c.Px(10), w - pad * 2, h - pad * 2 - d.LineHeight(eFontTitle) - c.Px(10));
}

void EdHelpPage(SEdPanelIn& f, const SRect& screen)
{
	using namespace panel_detail;
	if (f.s.dialog != eDialogHelp) return;
	CContext& c = f.ui;
	CDrawList& d = c.Draw();
	c.PushId("help");
	SRect body = EdDialogFrame(c, screen, 1180, 660, f.ctx.help_page == 0 ? "Keys" : "Mouse and views");
	const float tab_h = TextRowHeightAtLeast(c, c.Px(kTabH), eFontSmall);
	{
		const char* const tabs[2] = { "Keys", "Mouse and views" };
		const Color colours[2] = { kAccent, kAccent };
		int page = f.ctx.help_page;
		if (Tabs(c, MakeRect(body.x1 - c.Px(260), body.y0 - c.Px(36), c.Px(260), tab_h), tabs, colours, 2, page)) Push(f, CMD_MENU, page == 0 ? eMenuKeys : eMenuHelp);
	}
	SRect bottom = CutBottom(body, Max(c.Px(kButtonH), d.LineHeight(eFontSmall) + c.Px(10)));
	Label(c, MakeRect(bottom.x0, bottom.y0, Width(bottom) - c.Px(120), Height(bottom)), eFontSmall, kTextDim,
	      f.ctx.help_page == 0 ? "Every key but Esc can be changed in demos\\srm_demos_keys.ltx. Ctrl turns the plain keys off." : "Roll is on Z and C, never on a mouse button: the right button looks around.");
	if (Button(c, MakeRect(bottom.x1 - c.Px(110), bottom.y0, c.Px(110), Height(bottom)), "Close", kAccent, kOnAccent)) Push(f, CMD_MENU, eMenuResume);
	body.y1 -= c.Px(10);
	const float line_h = Max(d.LineHeight(eFontSmall) + c.Px(5), c.Px(22));
	if (f.ctx.help_page == 0)
	{
		// The key table in three columns: the action, its keys.
		const int columns = 3, actions = f.s.plugin ? eActCount : (int)eActPlugin, per = (actions + columns - 1) / columns;
		const float col_w = (Width(body) - c.Px(24) * (columns - 1)) / columns, key_w = Snap(col_w * 0.36f);
		const float row_h = panel_detail::Min(line_h, Height(body) / per);        // closer together where they would not fit
		for (int a = 0; a < actions; ++a)
		{
			if (a == eActCheck && !g_ed_extras) continue;
			const int col = a / per, row = a % per;
			const float x = Snap(body.x0 + (col_w + c.Px(24)) * col), y = Snap(body.y0 + row_h * row);
			char keys[64];
			EdActionKeys(f.keys, a, keys, sizeof(keys));
			if (row % 2 == 0) d.RoundRect(MakeRect(x - c.Px(6), y, col_w + c.Px(12), row_h), c.Px(4), 0x07FFFFFF);
			Label(c, MakeRect(x, y, key_w - c.Px(8), row_h), eFontSmall, kAccentText, *keys ? keys : "-");
			Label(c, MakeRect(x + key_w, y, col_w - key_w, row_h), eFontSmall, kText, EdActions().actions[a].title);
		}
	}
	else
	{
		static const char* const rows[][2] = {
			{ "Left click", "select a key dot or a handle (Shift adds); on a path line: its shot" },
			{ "Left drag on a handle", "move the selected keys: an arrow along its axis, a square in its plane, the dot facing you" },
			{ "Left Ctrl while dragging", "ten times finer; G snaps handles to a grid of 0.1 m" },
			{ "Alt + left drag", "fine roll, 0.1 degree per pixel; Alt wins over the handles" },
			{ "Right button held", "look around. Free view: W A S D fly, Q E down and up, Left Shift 4x. Follow and third person: turn around the actor" },
			{ "Wheel over the world", "fly speed (2 to 200 m/s), in the follow and third person views the distance (0.5 to 30 m)" },
			{ "Alt + wheel", "field of view, 1 degree per notch; a double click on the fov number resets it" },
			{ "Z and C held, X", "roll left and right at 45 degrees per second (Shift 4x), level the horizon" },
			{ "Middle drag, wheel on the time line", "pan, zoom about the pointer" },
			{ "Roll and fov", "go to the selected key when it is the only one, stands at the playhead and the path view is on" },
			{ "1 Free", "fly anywhere, also while the demo is paused" },
			{ "2 Follow", "orbit the actor; chase follows his travel, lagged over demo time" },
			{ "3 First person", "the recorded camera with its HUD" },
			{ "4 Third person", "behind the recorded view, kept in front of walls; the wheel and the right button move it" },
			{ "5 Path", "the camera of the shot under the playhead; R goes there and back" },
			{ "T, Y, V", "camera key, speed key, look-at target under the pointer" } };
		const int count = (int)(sizeof(rows) / sizeof(rows[0]));
		const float key_w = Snap(Width(body) * 0.27f);
		for (int i = 0; i < count; ++i)
		{
			const float y = Snap(body.y0 + line_h * 1.25f * i);
			if (y + line_h > body.y1) break;
			if (i % 2 == 0) d.RoundRect(MakeRect(body.x0 - c.Px(6), y, Width(body) + c.Px(12), line_h * 1.25f), c.Px(4), 0x07FFFFFF);
			Label(c, MakeRect(body.x0, y, key_w - c.Px(10), line_h * 1.25f), eFontSmall, kAccentText, rows[i][0]);
			Label(c, MakeRect(body.x0 + key_w, y, Width(body) - key_w, line_h * 1.25f), eFontSmall, kText, rows[i][1]);
		}
	}
	c.PopId();
}

static const SEdPathFileInfo* PathFileInfo(const SEdPanelState& ps, const char* name)
{
	for (size_t k = 0; k < ps.path_files.size(); ++k) if (ps.path_files[k].name == name) return &ps.path_files[k];
	return 0;
}

// A path that was made on another level than the one at the playhead loads relative to the actor only (H.8).
static bool PathElsewhere(const SEdPathFileInfo* info, const char* here)
{
	return info && info->readable && !info->level.empty() && here[0] && info->level != here;
}

void EdPathDialog(SEdPanelIn& f, const SRect& screen)
{
	using namespace panel_detail;
	if (f.s.dialog != eDialogPathLoad) f.ps.path_files_read = false;     // read again when the load list opens next
	if (f.s.dialog != eDialogPathSave && f.s.dialog != eDialogPathLoad) { f.ps.path_overwrite = false; f.ps.path_open = 0; return; }
	CContext& c = f.ui;
	CDrawList& d = c.Draw();
	const bool save = f.s.dialog == eDialogPathSave;
	c.PushId(save ? "path save" : "path load");
	SRect body = EdDialogFrame(c, screen, 560, save ? 250.f : 470.f, save ? "Save the path" : "Load a path");
	const float field_h = Max(c.Px(kFieldH), d.LineHeight(eFontSmall) + c.Px(8)), button_h = Max(c.Px(kButtonH), d.LineHeight(eFontSmall) + c.Px(10));
	Label(c, CutTop(body, d.LineHeight(eFontSmall) + c.Px(6)), eFontSmall, kTextDim, save ? "Into demos\\campaths\\ as <name>.srcam: a-z, 0-9, _ and -" : "From demos\\campaths\\: it starts at the playhead");
	// Only Enter or the button submits. The field also commits when a press lands outside it (on Cancel, on a row of
	// the list): that keeps the typed text and nothing more.
	bool enter = false;
	for (int i = 0; i < c.Input().key_count; ++i) enter |= c.Input().keys[i] == eKeyEnter;
	const Id field = c.MakeId("name");
	if (f.ps.path_open != f.s.dialog) { f.ps.path_open = f.s.dialog; c.SetFocus(field); }
	const bool typing = c.Focused(field);
	for (int i = 0; i < c.Input().key_count; ++i) if (typing && c.Input().keys[i] == eKeyEscape) f.ps.want_dialog = eDialogNone;   // one Esc, as without the focus
	std::string name = f.ps.path_name;
	f.ps.fields.push_back(field);
	const bool committed = TextField(c, CutTop(body, field_h), "name", name, kCamNameSize - 1, "name", true);
	if (name != f.ps.path_name) f.ps.path_overwrite = false;          // another name: the question was about the old one
	f.ps.path_name = name;
	const bool submit_key = enter && (typing ? committed : !c.KeysTaken());
	CutTop(body, c.Px(8));
	// ListFiles gives at most kListed names and no count of the rest: the list says when it may be cut, and a save
	// asks the model about the name itself.
	const int kListed = 256;
	char names[kListed][64];
	IEdModel& model = const_cast<IEdModel&>(f.m);
	const int n = model.ListFiles(eFolderCampaths, names, kListed);
	int mode = f.ps.path_mode;
	if (!save)
	{
		char shown[kCamNameSize];
		EdNameReduce(f.ps.path_name.c_str(), shown, sizeof(shown));
		const float more_h = n >= kListed ? d.LineHeight(eFontSmall) + c.Px(6) : 0.f;
		const SRect list = CutTop(body, Max(Height(body) - field_h - button_h - more_h - c.Px(24), 0.f));
		d.RoundRect(list, c.Px(kRadiusField), kFieldFill);
		float scroll = 0;
		const float row_h = Max(c.Px(kEdRowSmallH), d.LineHeight(eFontSmall) + c.Px(8));
		// Level and key count of each file (H.8): read once when the dialog opens, not every frame.
		if (!f.ps.path_files_read)
		{
			f.ps.path_files.clear();
			for (int i = 0; i < n; ++i)
			{
				SEdPathFileInfo info;
				info.name = names[i]; info.keys = 0; info.readable = false;
				std::string text;
				SCamPath path;
				SCamFileError error = {};
				if (model.ReadFile(eFolderCampaths, names[i], text) && CamParsePath(text.data(), text.size(), path, error))
				{
					info.level = path.level; info.keys = (int)path.key.size(); info.readable = true;
				}
				f.ps.path_files.push_back(info);
			}
			f.ps.path_files_read = true;
		}
		// The level at the playhead: a path of another level loads relative to the actor only.
		char here[kCamNameSize] = "";
		{
			SEdSegment seg = {};
			const int segments = f.m.SegmentCount();
			for (int i = 0; i < segments; ++i) { f.m.Segment(i, seg); if (EdInSegment(seg, i + 1 == segments, f.s.play.t_us)) { EdNameReduce(seg.level, here, sizeof(here)); break; } }
		}
		if (BeginScroll(c, Inset(list, c.Px(4)), "files", row_h * n, scroll))
			for (int i = 0; i < n; ++i)
			{
				const SRect row = MakeRect(list.x0 + c.Px(4), list.y0 + c.Px(4) + row_h * i - scroll, Width(list) - c.Px(8), row_h);
				bool twice = false;
				if (ListRow(c, row, c.MakeId("file", i), !strcmp(names[i], shown), twice)) f.ps.path_name = names[i];
				const SEdPathFileInfo* info = PathFileInfo(f.ps, names[i]);
				char detail[96];
				Color detail_colour = kTextDim;
				if (!info) detail[0] = 0;                                 // came after the dialog opened
				else if (!info->readable) { snprintf(detail, sizeof(detail), "cannot be read"); detail_colour = kTextOff; }
				else
				{
					snprintf(detail, sizeof(detail), "%s   %d key%s", info->level.empty() ? "no level" : info->level.c_str(), info->keys, info->keys == 1 ? "" : "s");
					if (PathElsewhere(info, here)) detail_colour = kWarning;
				}
				SRect text_row = Inset(row, c.Px(8));
				const float detail_w = detail[0] ? Min(Snap(d.TextWidth(eFontSmall, detail)) + 1, Width(text_row) * 0.5f) : 0.f;
				if (detail[0]) Label(c, MakeRect(text_row.x1 - detail_w, text_row.y0, detail_w, Height(text_row)), eFontSmall, detail_colour, detail);
				text_row.x1 -= detail_w + (detail[0] ? c.Px(12) : 0.f);
				Label(c, text_row, eFontSmall, kText, names[i]);
				if (twice) { PushText(f, CMD_PATH_LOAD, PathElsewhere(info, here) ? eLoadAtActor : f.ps.path_mode, names[i]); f.ps.want_dialog = eDialogNone; }
			}
		EndScroll(c);
		if (!n) Label(c, Inset(list, c.Px(10)), eFontSmall, kTextOff, "No path files yet: a shot's menu saves one");
		if (more_h > 0)
		{
			char more[96];
			// A maybe: with exactly kListed files none is left out, and ListFiles cannot say which it is (R2-C3).
			snprintf(more, sizeof(more), "%d files listed; there may be more: type the name of another", kListed);
			Label(c, CutTop(body, more_h), eFontSmall, kTextDim, more);
		}
		CutTop(body, c.Px(10));
		const char* const modes[2] = { "In place", "Relative to the actor" };
		// The level may be another one than at the last file: the player's choice stays in path_mode.
		EdNameReduce(f.ps.path_name.c_str(), shown, sizeof(shown));
		const SEdPathFileInfo* chosen = PathFileInfo(f.ps, shown);
		const SRect mode_row = MakeRect(body.x0, body.y0, Width(body), field_h);
		if (PathElsewhere(chosen, here))
		{
			int only = 0;
			mode = eLoadAtActor;
			const float half = Snap(Width(mode_row) * 0.5f);
			char made[96];
			snprintf(made, sizeof(made), "Made on %s", chosen->level.c_str());
			Label(c, MakeRect(mode_row.x0, mode_row.y0, half - c.Px(8), field_h), eFontSmall, kWarning, made);
			Segmented(c, MakeRect(mode_row.x0 + half, mode_row.y0, Width(mode_row) - half, field_h), modes + 1, 1, only, kAccent);
		}
		else if (Segmented(c, mode_row, modes, 2, mode, kAccent)) f.ps.path_mode = mode;
		CutTop(body, field_h + c.Px(10));
	}
	char reduced[kCamNameSize];
	EdNameReduce(f.ps.path_name.c_str(), reduced, sizeof(reduced));
	const SRect buttons = CutBottom(body, button_h);
	const bool ok = CamNameValid(reduced);
	if (save && f.ps.path_overwrite)
	{
		// A path file is shared by several demos: saving over one asks first, as the cancel of a job does. "Keep it"
		// stands where "Save" stood, so a double click on Save does not answer its own question.
		if (Button(c, MakeRect(buttons.x1 - c.Px(230), buttons.y0, c.Px(110), button_h), "Keep it")) f.ps.path_overwrite = false;
		if (Button(c, MakeRect(buttons.x1 - c.Px(110), buttons.y0, c.Px(110), button_h), "Overwrite", kError, kWhite))
		{
			PushText(f, CMD_PATH_SAVE, 0, reduced);
			f.ps.want_dialog = eDialogNone; f.ps.path_overwrite = false;
		}
		char question[96];
		snprintf(question, sizeof(question), "%s exists: overwrite it?", reduced);
		Label(c, MakeRect(buttons.x0, buttons.y0, Width(buttons) - c.Px(240), button_h), eFontSmall, kWarning, question);
		c.PopId();
		return;
	}
	if (Button(c, MakeRect(buttons.x1 - c.Px(110), buttons.y0, c.Px(110), button_h), "Cancel")) f.ps.want_dialog = eDialogNone;
	else if ((Button(c, MakeRect(buttons.x1 - c.Px(230), buttons.y0, c.Px(110), button_h), save ? "Save" : "Load", kAccent, kOnAccent, ok) || submit_key) && ok)
	{
		bool exists = false;
		for (int i = 0; i < n && !exists; ++i) exists = !strcmp(names[i], reduced);
		std::string old;
		if (save && !exists) exists = model.ReadFile(eFolderCampaths, reduced, old);
		if (save && exists) f.ps.path_overwrite = true;
		else
		{
			PushText(f, save ? CMD_PATH_SAVE : CMD_PATH_LOAD, save ? 0 : mode, reduced);
			f.ps.want_dialog = eDialogNone;
		}
	}
	if (*reduced && strcmp(reduced, f.ps.path_name.c_str())) Label(c, MakeRect(buttons.x0, buttons.y0, Width(buttons) - c.Px(240), button_h), eFontSmall, kTextDim, reduced);
	c.PopId();
}

void EdCloseAsk(SEdPanelIn& f, const SRect& screen)
{
	using namespace panel_detail;
	if (f.s.dialog != eDialogCloseAsk) return;
	CContext& c = f.ui;
	CDrawList& d = c.Draw();
	c.PushId("close ask");
	SRect body = EdDialogFrame(c, screen, 600, 190, "Close the demo?");
	Label(c, CutTop(body, d.LineHeight(eFontBody) + c.Px(6)), eFontBody, kText, "The project has changes that are not saved.");
	Label(c, CutTop(body, d.LineHeight(eFontSmall) + c.Px(6)), eFontSmall, kTextDim, "Without saving they stay only in a recovery copy.");
	const float button_h = Max(c.Px(kButtonH), d.LineHeight(eFontSmall) + c.Px(10));
	const SRect buttons = CutBottom(body, button_h);
	// "Back" at the left, the answer that keeps everything where Enter would not reach it by accident.
	if (Button(c, MakeRect(buttons.x0, buttons.y0, c.Px(100), button_h), "Back")) Push(f, CMD_MENU, eMenuResume);
	if (Button(c, MakeRect(buttons.x1 - c.Px(330), buttons.y0, c.Px(180), button_h), "Close without saving", kError, kWhite)) Push(f, CMD_MENU, eMenuCloseNoSave);
	if (Button(c, MakeRect(buttons.x1 - c.Px(140), buttons.y0, c.Px(140), button_h), "Save and close", kAccent, kOnAccent)) Push(f, CMD_MENU, eMenuSaveAndClose);
	c.PopId();
}

// ---------------------------------------------------------------------------------------------
// Over the world
// ---------------------------------------------------------------------------------------------
SRect EdFrameGuideRect(const SRect& screen, float render_aspect)
{
	const float sw = Width(screen), sh = Height(screen);
	if (!(render_aspect > 0) || sw <= 0 || sh <= 0) return screen;
	float w = sw, h = sw / render_aspect;
	if (h > sh) { h = sh; w = sh * render_aspect; }
	return MakeRect(Snap(screen.x0 + (sw - w) * 0.5f), Snap(screen.y0 + (sh - h) * 0.5f), Snap(w), Snap(h));
}

void EdWorldOverlays(SEdPanelIn& f, const SEdPanelRects& rects, float render_aspect, bool guide)
{
	using namespace panel_detail;
	CContext& c = f.ui;
	CDrawList& d = c.Draw();
	if (guide)
	{
		const SRect g = EdFrameGuideRect(rects.screen, render_aspect);
		// Outside the picture of the render: darker. Inside: the frame and the thirds.
		const Color outside = 0x59000000, frame = 0x66FFFFFF, thirds = 0x24FFFFFF;
		if (g.y0 > rects.screen.y0) { d.Rect(MakeRect(rects.screen.x0, rects.screen.y0, Width(rects.screen), g.y0 - rects.screen.y0), outside); d.Rect(MakeRect(rects.screen.x0, g.y1, Width(rects.screen), rects.screen.y1 - g.y1), outside); }
		if (g.x0 > rects.screen.x0) { d.Rect(MakeRect(rects.screen.x0, g.y0, g.x0 - rects.screen.x0, Height(g)), outside); d.Rect(MakeRect(g.x1, g.y0, rects.screen.x1 - g.x1, Height(g)), outside); }
		const float line = Max(1.f, Snap(c.Px(1)));
		for (int i = 1; i < 3; ++i)
		{
			d.Rect(MakeRect(Snap(g.x0 + Width(g) * i / 3), g.y0, line, Height(g)), thirds);
			d.Rect(MakeRect(g.x0, Snap(g.y0 + Height(g) * i / 3), Width(g), line), thirds);
		}
		if (g.x0 > rects.screen.x0 || g.y0 > rects.screen.y0) d.RoundRectLine(g, 0, line, frame);
	}
	// The middle of the world: a pill that says why there is no picture, or that a level loads.
	const SRect w = rects.world;
	float percent = 0;
	const bool busy = f.m.Busy(&percent);
	SEdSegment seg = {};
	const int n = f.m.SegmentCount();
	for (int i = 0; i < n; ++i) { f.m.Segment(i, seg); if (EdInSegment(seg, i + 1 == n, f.s.play.t_us)) break; }
	char text[160];
	text[0] = 0;
	Color dot = kAccent;
	if (busy) snprintf(text, sizeof(text), "Loading %s", seg.level[0] ? seg.level : "the level");
	else if (seg.kind == eSegLevel && !seg.installed) { snprintf(text, sizeof(text), "%s is not installed: there is no world to show here", seg.level); dot = kWarning; }
	if (!*text) return;
	const float h = Max(c.Px(40), d.LineHeight(eFontBody) + c.Px(16)), pad = c.Px(18), bar_h = busy ? c.Px(4) : 0.f;
	const float tw = Snap(d.TextWidth(eFontBody, text)), pw = Min(tw + pad * 2 + c.Px(18), Width(w) - c.Px(24));
	const SRect pill = MakeRect(Snap(Mid(w.x0, w.x1) - pw * 0.5f), Snap(Mid(w.y0, w.y1) - h * 0.5f), pw, h + bar_h * 3);
	d.Shadow(pill, c.Px(kRadiusPanel), c.Px(kShadowSize), kShadow);
	d.RoundRect(pill, c.Px(kRadiusPanel), kMenuFill);
	d.RoundRectLine(pill, c.Px(kRadiusPanel), 1, kWidget);
	d.Circle(pill.x0 + pad + c.Px(4), pill.y0 + h * 0.5f, c.Px(4), dot);
	Label(c, MakeRect(pill.x0 + pad + c.Px(18), pill.y0, pw - pad * 2 - c.Px(18), h), eFontBody, kText, text);
	if (busy)
	{
		const SRect track = MakeRect(pill.x0 + pad, pill.y0 + h, pw - pad * 2, bar_h);
		d.RoundRect(track, bar_h * 0.5f, kWidget);
		d.RoundRect(MakeRect(track.x0, track.y0, Max(bar_h, Snap(Width(track) * Min(Max(percent, 0.f), 100.f) / 100)), bar_h), bar_h * 0.5f, kAccent);
	}
}

}}
