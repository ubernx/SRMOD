// Definitions of SrmUiWidgets.h. Compiled once per program, after SrmUiDraw.inl and
// SrmUiContext.inl: by the game module through SrmUiUnit.cpp, by a standalone tool
// through its only source file.

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "SrmUiWidgets.h"

namespace srmui { namespace ui {

float TextRowHeight(CContext& c, EFont font)
{
	float pad = c.Px(kTextPadY);
	if (pad < kTextPadMinPx) pad = kTextPadMinPx;
	return (float)ceil(c.Draw().LineHeight(font) + pad * 2);
}

float TextRowHeightAtLeast(CContext& c, float height, EFont font)
{
	const float row = TextRowHeight(c, font);
	return height > row ? height : row;
}

float ButtonHeightAtLeast(CContext& c, float height)
{
	// The text is inset by half kPadX on every side, so a button is at least the line plus kPadX.
	const float padded = (float)ceil(c.Draw().LineHeight(eFontSmall) + c.Px(kPadX)), h = TextRowHeightAtLeast(c, height, eFontSmall);
	return h > padded ? h : padded;
}

float DrawScale(float screen_height, float interface_scale)
{
	const float s = screen_height / kReferenceHeight * interface_scale;
	return s < kMinDrawScale ? kMinDrawScale : (s > kMaxDrawScale ? kMaxDrawScale : s);
}

namespace widgets_detail {

const float kPi = 3.14159265358979f;
const char kEllipsis = '\x85';                 // Windows-1251: horizontal ellipsis
const unsigned kHoverSalt = 0x9E3779B9u, kSelectSalt = 0x85EBCA6Bu, kPressSalt = 0xC2B2AE35u;

inline Id Salted(Id id, unsigned salt) { Id s = id ^ salt; return s ? s : 1; }
inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline float Mid(float a, float b) { return (a + b) * 0.5f; }

// The rectangle that is hit for r: at least kHitMinH high, centred on r.
inline SRect HitRect(CContext& c, const SRect& r)
{
	float h = c.Px(kHitMinH);
	if (Height(r) >= h) return r;
	float grow = (h - Height(r)) * 0.5f;
	SRect out = { r.x0, r.y0 - grow, r.x1, r.y1 + grow };
	return out;
}

// r grown about its middle to at least need (a whole number of pixels); AtLeastText: to TextRowHeight
// of font, a widget is never lower than its text.
inline SRect AtLeastHeight(const SRect& r, float need)
{
	if (Height(r) >= need) return r;
	const float top = Snap((r.y0 + r.y1) * 0.5f - need * 0.5f);
	SRect out = { r.x0, top, r.x1, top + need };
	return out;
}
inline SRect AtLeastText(CContext& c, const SRect& r, EFont font) { return AtLeastHeight(r, TextRowHeight(c, font)); }

// A fill under the pointer: an opaque one mixed towards white, a see-through one more opaque
// (kWidget becomes kWidgetHot) and a little lighter.
inline Color HotFill(Color fill, float t)
{
	if (t <= 0) return fill;
	unsigned alpha = fill >> 24;
	if (alpha == 0xFF) return Mix(fill, kWhite, kHotLift * t);
	float lifted = (float)alpha * Lerp(1, (float)(kWidgetHot >> 24) / (float)(kWidget >> 24), t);
	if (lifted > 255) lifted = 255;
	Color c = Mix(fill, kWhite | (fill & 0xFF000000), kHotLift * t);
	return (c & 0x00FFFFFF) | ((unsigned)(lifted + 0.5f) << 24);
}

// The text if it fits into width, else as much of it as fits followed by an ellipsis.
inline const char* FitText(CContext& c, EFont font, const char* text, float width)
{
	CDrawList& d = c.Draw();
	if (!text) return "";
	if (d.TextWidth(font, text) <= width + 0.5f) return text;
	std::string& out = c.Toolkit().scratch;
	const char ellipsis[2] = { kEllipsis, 0 };
	const float room = width - d.TextWidth(font, ellipsis);
	out.clear();
	float used = 0;
	for (const char* p = text; *p; ++p)
	{
		float w = d.TextWidth(font, p, p + 1);
		if (used + w > room) break;
		used += w; out += *p;
	}
	while (!out.empty() && out[out.size() - 1] == ' ') out.erase(out.size() - 1);
	out += kEllipsis;
	return out.c_str();
}

// One line of text in r, centred vertically; text that does not fit is left-aligned and cut, and
// shows its full text as the tooltip under the pointer (unless the widget asked for one already).
inline void TextFit(CContext& c, CDrawList& d, EFont font, const SRect& r, int align_x, Color color, const char* text)
{
	if (!text || !*text) return;
	if (d.TextWidth(font, text) <= Width(r) + 0.5f) { d.TextIn(font, r, align_x, 0, color, text); return; }
	d.TextIn(font, r, -1, 0, color, FitText(c, font, text, Width(r)));
	if (c.PointerIn(r) && c.TooltipText().empty()) c.RequestTooltip(text);
}

inline unsigned char Upper(unsigned char ch)
{
	if (ch >= 'a' && ch <= 'z') return (unsigned char)(ch - 32);
	if (ch >= 0xE0) return (unsigned char)(ch - 32);          // Windows-1251: a to ya
	if (ch == 0xB8) return 0xA8;                               // yo
	return ch;
}

inline float Round(double v, int decimals)
{
	double scale = 1;
	for (int i = 0; i < decimals; ++i) scale *= 10;
	return (float)(floor(v * scale + 0.5) / scale);
}

inline void Format(char* out, size_t size, float v, int decimals)
{
	double half = 0.5;
	for (int i = 0; i < decimals; ++i) half *= 0.1;
	if (fabs(v) < half) v = 0;                                 // no "-0.00"
	snprintf(out, size, "%.*f", decimals < 0 ? 0 : decimals, v);
}

// A sign at the start, digits and one decimal point, at least one digit.
inline bool ParseNumber(const std::string& text, double& out)
{
	const char* p = text.c_str();
	double sign = 1;
	if (*p == '-' || *p == '+') { if (*p == '-') sign = -1; ++p; }
	double value = 0, place = 0;
	bool digits = false;
	for (; *p; ++p)
	{
		if (*p >= '0' && *p <= '9')
		{
			digits = true;
			if (place > 0) { value += (*p - '0') * place; place *= 0.1; }
			else value = value * 10 + (*p - '0');
		}
		else if (*p == '.' && place == 0) place = 0.1;
		else return false;
	}
	if (!digits) return false;
	out = sign * value;
	return true;
}

static ClipboardGetFn g_clipboard_get = 0;
static ClipboardSetFn g_clipboard_set = 0;
static std::string g_clipboard_local;                 // what the clipboard holds while no hooks are installed (the tests)

inline bool ClipboardGet(std::string& out)
{
	if (g_clipboard_get) return g_clipboard_get(out);
	out = g_clipboard_local;
	return true;
}

inline void ClipboardSet(const std::string& text)
{
	if (g_clipboard_set) g_clipboard_set(text);
	else g_clipboard_local = text;
}

// ---------------------------------------------------------------------------------------------
// Editing the text of the focused field
// ---------------------------------------------------------------------------------------------
enum EEdit { eEditNone = 0, eEditCommit, eEditCancel };
typedef bool (*PAccept)(char ch, const std::string& text, int caret);

inline bool AcceptAny(char ch, const std::string&, int) { return (unsigned char)ch >= 32 && ch != 127; }

inline bool AcceptFileName(char ch, const std::string&, int) { return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-'; }

inline bool AcceptNumber(char ch, const std::string& text, int caret)
{
	const bool before_sign = caret == 0 && !text.empty() && (text[0] == '-' || text[0] == '+');
	if (ch >= '0' && ch <= '9') return !before_sign;
	if (ch == '-' || ch == '+') return caret == 0 && (text.empty() || (text[0] != '-' && text[0] != '+'));
	if (ch == '.') return !before_sign && text.find('.') == std::string::npos;
	return false;
}

inline CDrawList& WidgetDraw(CContext& c) { return c.Toolkit().overlay_layer ? c.Overlay() : c.Draw(); }   // a popup's widgets draw over its panel

inline void EditBegin(CContext& c, const std::string& text)
{
	SToolkitState& st = c.Toolkit();
	st.edit_text = text; st.edit_begun = text; st.edit_caret = (int)text.size(); st.edit_all = true; st.edit_fresh = false;
	st.edit_since = c.Input().time; st.edit_scroll = 0;
}

// The editing keys of the frame first, then its text, then Enter, Tab or Esc: a character typed in
// the same frame as Enter is part of what is committed.
inline EEdit EditInput(CContext& c, PAccept accept, int max_chars)
{
	SToolkitState& st = c.Toolkit();
	const SInput& in = c.Input();
	std::string& text = st.edit_text;
	int& caret = st.edit_caret;
	if (caret > (int)text.size()) caret = (int)text.size();
	bool moved = false;
	int end = 0;                                               // the first key that ends the edit
	for (int k = 0; k < in.key_count; ++k)
	{
		const int key = in.keys[k];
		switch (key)
		{
		case eKeyEnter: case eKeyTab: case eKeyEscape: if (!end) end = key; c.UseKeys(); continue;
		case eKeyLeft:  if (st.edit_all) caret = 0; else if (caret > 0) --caret; break;
		case eKeyRight: if (st.edit_all) caret = (int)text.size(); else if (caret < (int)text.size()) ++caret; break;
		case eKeyHome:  caret = 0; break;
		case eKeyEnd:   caret = (int)text.size(); break;
		case eKeyBackspace:
			if (st.edit_all) { text.clear(); caret = 0; }
			else if (caret > 0) { text.erase((size_t)caret - 1, 1); --caret; }
			break;
		case eKeyDelete:
			if (st.edit_all) { text.clear(); caret = 0; }
			else if (caret < (int)text.size()) text.erase((size_t)caret, 1);
			break;
		case eKeyCut:                                          // Shift+Delete: Delete when nothing is selected
			if (st.edit_all) { if (!text.empty()) ClipboardSet(text); text.clear(); caret = 0; }
			else if (caret < (int)text.size()) text.erase((size_t)caret, 1);
			break;
		case eKeyCopy: if (st.edit_all && !text.empty()) ClipboardSet(text); c.UseKeys(); continue;
		case eKeySelectAll: st.edit_all = true; caret = (int)text.size(); c.UseKeys(); continue;
		case eKeyPaste:
		{
			std::string raw;
			if (ClipboardGet(raw))
			{
				std::string base = st.edit_all ? std::string() : text;
				int at = st.edit_all ? 0 : caret;
				bool any = false;
				for (size_t i = 0; i < raw.size() && raw[i] != '\n' && raw[i] != '\r'; ++i)
				{
					char ch = raw[i];
					if (accept == AcceptNumber && ch == ',') ch = '.';
					if (accept == AcceptFileName && ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
					if (!accept(ch, base, at) || (max_chars > 0 && (int)base.size() >= max_chars)) continue;
					base.insert(base.begin() + at, ch); ++at; any = true;
				}
				if (any) { text = base; caret = at; st.edit_all = false; moved = true; }   // nothing accepted: the text and its selection stay, as for a refused typed character
			}
			c.UseKeys(); continue;
		}
		default: continue;                                     // Up, Down and others are not the field's
		}
		st.edit_all = false; moved = true;
		c.UseKeys();
	}
	for (const char* p = in.text; *p; ++p)
	{
		char ch = *p;
		if (accept == AcceptNumber && ch == ',') ch = '.';
		if (accept == AcceptFileName && ch >= 'A' && ch <= 'Z') ch = (char)(ch + 32);
		static const std::string nothing;
		if (st.edit_all)
		{
			if (!accept(ch, nothing, 0)) { c.UseKeys(); continue; }
			text.clear(); caret = 0; st.edit_all = false;
		}
		else if (!accept(ch, text, caret) || (max_chars > 0 && (int)text.size() >= max_chars)) { c.UseKeys(); continue; }
		text.insert(text.begin() + caret, ch);
		++caret; moved = true;
		c.UseKeys();
	}
	if (moved) st.edit_since = in.time;
	if (end == eKeyEscape) return eEditCancel;
	return end ? eEditCommit : eEditNone;
}

// A press inside the focused field puts the caret at the nearest character boundary.
inline void EditClick(CContext& c, EFont font, float text_x)
{
	SToolkitState& st = c.Toolkit();
	CDrawList& d = WidgetDraw(c);
	const float x = c.Input().mouse_x - text_x + st.edit_scroll;
	const char* s = st.edit_text.c_str();
	int caret = 0;
	float pen = 0;
	for (int i = 0; s[i]; ++i)
	{
		float w = d.TextWidth(font, s + i, s + i + 1);
		if (x < pen + w * 0.5f) break;
		pen += w; caret = i + 1;
	}
	st.edit_caret = caret; st.edit_all = false; st.edit_since = c.Input().time;
}

// The text being edited in r: scrolled so that the caret is seen, the selection behind it, and
// the caret, which blinks from the last edit on.
inline void EditDraw(CContext& c, EFont font, const SRect& r)
{
	SToolkitState& st = c.Toolkit();
	CDrawList& d = WidgetDraw(c);
	const char* s = st.edit_text.c_str();
	const float caret_x = d.TextWidth(font, s, s + st.edit_caret), width = Width(r);
	if (caret_x - st.edit_scroll > width - c.Px(kCaretW)) st.edit_scroll = caret_x - width + c.Px(kCaretW);
	if (caret_x - st.edit_scroll < 0) st.edit_scroll = caret_x;
	if (st.edit_scroll < 0) st.edit_scroll = 0;
	const float line = d.LineHeight(font), top = Snap(Mid(r.y0, r.y1) - line * 0.5f), x = r.x0 - st.edit_scroll;
	d.PushClip(Inset(r, -1));
	if (st.edit_all && *s)
	{
		SRect selection = { Snap(x) - 1, top, Snap(x + d.TextWidth(font, s)) + 1, top + line };
		d.Rect(selection, kTextSelection);
	}
	d.Text(font, x, top, kText, s);
	const double phase = fmod(c.Input().time - st.edit_since, 2.0 * kCaretBlinkSeconds);
	if (!st.edit_all && phase < kCaretBlinkSeconds)
	{
		float w = c.Px(kCaretW); if (w < 1) w = 1;
		SRect caret = { Snap(x + caret_x), top + 1, Snap(x + caret_x) + w, top + line - 1 };
		d.Rect(caret, kAccent);
	}
	d.PopClip();
}

// The box of a number or text field in its states.
inline void FieldBox(CContext& c, const SRect& r, float hot, bool active, bool focused)
{
	CDrawList& d = WidgetDraw(c);
	const float radius = c.Px(kRadiusField);
	Color fill = focused ? kFieldFillFocus : Mix(kFieldFill, kFieldFillHot, hot);
	Color line = focused ? kAccent : (active ? WithAlpha(kAccent, kFieldDragLine) : Mix(kFieldLine, kFieldLineHot, hot));
	d.RoundRect(r, radius, fill);
	float thickness = focused ? c.Px(kFocusLineW) : 1;
	if (thickness < 1) thickness = 1;
	d.RoundRectLine(r, radius, thickness, line);
}

}   // namespace widgets_detail

// ---------------------------------------------------------------------------------------------
// Containers and text
// ---------------------------------------------------------------------------------------------
void Panel(CContext& c, const SRect& r)
{
	CDrawList& d = c.Draw();
	d.Shadow(r, c.Px(kRadiusPanel), c.Px(kShadowSize), kShadow);
	d.RoundRect(r, c.Px(kRadiusPanel), kPanelFill);
	d.RoundRectLine(r, c.Px(kRadiusPanel), 1, kPanelLine);
	c.BlockMouse(r);
}

void Label(CContext& c, const SRect& r, EFont font, Color color, const char* text, int align_x)
{
	widgets_detail::TextFit(c, c.Draw(), font, widgets_detail::AtLeastText(c, r, font), align_x, color, text);
}

void Caption(CContext& c, const SRect& r, const char* text)
{
	using namespace widgets_detail;
	if (!text) return;
	CDrawList& d = c.Draw();
	const float spacing = c.Px(kLetterSpacing), top = Snap(Mid(r.y0, r.y1) - d.LineHeight(eFontSmall) * 0.5f);
	// The spaced width first: what does not fit ends with as many letters as fit and an ellipsis.
	const char ellipsis[2] = { kEllipsis, 0 };
	float total = 0;
	for (const char* p = text; *p; ++p) { const char ch = (char)Upper((unsigned char)*p); total += d.TextWidth(eFontSmall, &ch, &ch + 1) + spacing; }
	const bool fits = total - spacing <= Width(r) + 0.5f;
	const float room = Width(r) - d.TextWidth(eFontSmall, ellipsis);
	float x = r.x0;
	for (const char* p = text; *p; ++p)
	{
		const char ch = (char)Upper((unsigned char)*p);
		const float w = d.TextWidth(eFontSmall, &ch, &ch + 1);
		if (!fits && x + w > r.x0 + room) break;
		x = d.Text(eFontSmall, x, top, kTextDim, &ch, &ch + 1) + spacing;
	}
	if (!fits) d.Text(eFontSmall, x, top, kTextDim, ellipsis);
}

void Separator(CContext& c, const SRect& r)
{
	float t = c.Px(1); if (t < 1) t = 1;
	if (Width(r) >= Height(r))
	{
		float y = Snap(widgets_detail::Mid(r.y0, r.y1) - t * 0.5f);
		c.Draw().Rect(MakeRect(r.x0, y, Width(r), t), kWidget);
	}
	else
	{
		float x = Snap(widgets_detail::Mid(r.x0, r.x1) - t * 0.5f);
		c.Draw().Rect(MakeRect(x, r.y0, t, Height(r)), kWidget);
	}
}

// ---------------------------------------------------------------------------------------------
// Buttons
// ---------------------------------------------------------------------------------------------
bool Button(CContext& c, const SRect& box, const char* label, Color fill, Color text, bool enabled) { return ButtonOf(c, c.MakeId(label), box, label, fill, text, enabled); }

bool ButtonOf(CContext& c, Id id, const SRect& box, const char* label, Color fill, Color text, bool enabled)
{
	using namespace widgets_detail;
	const SRect r = AtLeastHeight(box, ButtonHeightAtLeast(c, Height(box)));
	CDrawList& d = c.Draw();
	bool hovered = false, held = false, clicked = false;
	if (enabled) clicked = c.Behave(id, HitRect(c, r), hovered, held);
	const float hot = c.Animate(Salted(id, kHoverSalt), hovered ? 1.f : 0.f, kHoverSeconds);
	const float radius = c.Px(kRadiusWidget);
	if (!enabled) { fill = WithAlpha(fill, kDisabledFade); text = kTextOff; }
	d.RoundRect(r, radius, HotFill(fill, hot));
	if (held && hovered) d.RoundRect(r, radius, kPressShade);
	TextFit(c, d, eFontSmall, Inset(r, c.Px(kPadX) * 0.5f), 0, text, label);
	return clicked;
}

bool IconButton(CContext& c, const SRect& r, EIcon icon, const char* tooltip, Color color, bool enabled, Color fill)
{
	using namespace widgets_detail;
	CDrawList& d = c.Draw();
	const Id id = c.MakeId(tooltip ? tooltip : "icon", (int)icon);
	bool hovered = false, held = false, clicked = false;
	if (enabled) clicked = c.Behave(id, HitRect(c, r), hovered, held);
	const float hot = c.Animate(Salted(id, kHoverSalt), hovered ? 1.f : 0.f, kHoverSeconds);
	const float w = Width(r), h = Height(r);
	const float radius = (fabsf(w - h) <= 2) ? (w < h ? w : h) * 0.5f : c.Px(kRadiusWidget);      // a square button (to a pixel or two of rounding) is a disc
	if (!enabled) { color = kTextOff; fill = WithAlpha(fill, kDisabledFade); }
	if (fill >> 24) d.RoundRect(r, radius, HotFill(fill, hot));
	else if (hot > 0) d.RoundRect(r, radius, WithAlpha(kWidgetHot, hot));
	if (held && hovered) d.RoundRect(r, radius, kPressShade);
	const float size = h >= c.Px(kIconLargeFromH) ? c.Px(kIconButtonPx) : c.Px(kIconSmallPx);
	d.Icon(icon, Mid(r.x0, r.x1), Mid(r.y0, r.y1), size, color);
	if (hovered && tooltip && *tooltip) c.RequestTooltip(tooltip);
	return clicked;
}

bool ToggleButton(CContext& c, const SRect& r, const char* label, bool on, Color on_fill)
{
	return Button(c, r, label, on ? on_fill : kWidget, on ? kOnAccent : kText, true);
}

// ---------------------------------------------------------------------------------------------
// Chips, tabs, segments
// ---------------------------------------------------------------------------------------------
namespace widgets_detail {

// A pill with an optional icon and its label, leaving right_room free at the right for a button.
inline void ChipBody(CContext& c, const SRect& r, const char* label, Color tint, bool selected, float hot, EIcon icon, float right_room, float fade = 1.f)
{
	CDrawList& d = c.Draw();
	const float radius = Height(r) * 0.5f;
	const float opacity = selected ? kChipFillSelected : Lerp(kChipFill, kChipFillHot, hot);
	d.RoundRect(r, radius, WithAlpha(tint, opacity * fade));
	if (selected) d.RoundRectLine(r, radius, 1, WithAlpha(tint, kChipLineSelected));
	const Color ink = WithAlpha(Mix(tint, kWhite, kChipInkMix), fade);
	SRect text = { r.x0 + c.Px(kChipPadX), r.y0, r.x1 - c.Px(kChipPadX) - right_room, r.y1 };
	if (icon != eIconCount)
	{
		const float size = c.Px(kIconSmallPx);
		d.Icon(icon, text.x0 + size * 0.5f, Mid(r.y0, r.y1), size, ink);
		text.x0 += size + c.Px(kChipIconGap);
	}
	TextFit(c, d, eFontSmall, text, icon != eIconCount || right_room > 0 ? -1 : 0, ink, label);
}

}   // namespace widgets_detail

bool Chip(CContext& c, const SRect& box, const char* label, Color tint, bool selected, EIcon icon)
{
	using namespace widgets_detail;
	const SRect r = AtLeastText(c, box, eFontSmall);
	const Id id = c.MakeId(label);
	bool hovered = false, held = false;
	bool clicked = c.Behave(id, HitRect(c, r), hovered, held);
	const float hot = c.Animate(Salted(id, kHoverSalt), hovered ? 1.f : 0.f, kHoverSeconds);
	ChipBody(c, r, label, tint, selected, hot, icon, 0);
	if (held && hovered) c.Draw().RoundRect(r, Height(r) * 0.5f, kPressShade);
	return clicked;
}

bool RemovableChip(CContext& c, const SRect& box, const char* label, Color tint, bool& out_remove, float fade)
{
	using namespace widgets_detail;
	const SRect r = AtLeastText(c, box, eFontSmall);
	CDrawList& d = c.Draw();
	const Id id = c.MakeId(label), close_id = c.MakeId(label, 1);
	const float close_w = c.Px(kChipCloseW);
	SRect body = r, close = CutRight(body, close_w);
	bool body_hovered = false, body_held = false, close_hovered = false, close_held = false;
	const bool clicked = c.Behave(id, HitRect(c, body), body_hovered, body_held);
	out_remove = c.Behave(close_id, HitRect(c, close), close_hovered, close_held);
	const float hot = c.Animate(Salted(id, kHoverSalt), body_hovered || close_hovered ? 1.f : 0.f, kHoverSeconds);
	const float close_hot = c.Animate(Salted(close_id, kHoverSalt), close_hovered ? 1.f : 0.f, kHoverSeconds);
	ChipBody(c, r, label, tint, false, hot, eIconCount, close_w - c.Px(kChipPadX) + c.Px(kChipCloseGap), fade);
	const float cx = Mid(close.x0, close.x1) - c.Px(kChipCloseShift), cy = Mid(r.y0, r.y1);
	if (close_hot > 0) d.Circle(cx, cy, c.Px(kChipCloseDisc), WithAlpha(kWidgetHot, close_hot * kChipCloseHotAlpha));
	d.Icon(eIconClose, cx, cy, c.Px(kIconSmallPx), WithAlpha(Mix(Mix(tint, kWhite, kChipInkMix), kWhite, close_hot), fade));
	if (body_held && body_hovered) d.RoundRect(r, Height(r) * 0.5f, kPressShade);
	return clicked;
}

bool Tabs(CContext& c, const SRect& box, const char* const* labels, const Color* colors, int count, int& selected, bool labels_change)
{
	using namespace widgets_detail;
	const SRect r = AtLeastText(c, box, eFontSmall);
	CDrawList& d = c.Draw();
	c.PushId("tabs", labels_change ? 0 : count);
	bool changed = false;
	float x = r.x0;
	for (int i = 0; i < count; ++i)
	{
		const float w = Snap(d.TextWidth(eFontSmall, labels[i]) + c.Px(kTabPadX) * 2);
		SRect tab = { x, r.y0, x + w, r.y1 };
		if (tab.x1 > r.x1) break;                                // no room: the rest is not shown
		const Id id = c.MakeId(labels_change ? "tab" : labels[i], i);
		bool hovered = false, held = false;
		if (c.Behave(id, HitRect(c, tab), hovered, held) && selected != i) { selected = i; changed = true; }
		const float hot = c.Animate(Salted(id, kHoverSalt), hovered ? 1.f : 0.f, kHoverSeconds);
		const float on = c.Animate(Salted(id, kSelectSalt), selected == i ? 1.f : 0.f, kHoverSeconds);
		const float radius = Height(tab) * 0.5f;
		if (on < 1 && hot > 0) d.RoundRect(tab, radius, WithAlpha(kWidget, hot * (1 - on)));
		if (on > 0) d.RoundRect(tab, radius, WithAlpha(HotFill(colors[i], hot), on));
		if (held && hovered) d.RoundRect(tab, radius, kPressShade);       // pressed, as every other button
		const Color ink = Mix(Mix(colors[i], kWhite, kChipInkMix), kOnAccent, on);
		d.TextIn(eFontSmall, tab, 0, 0, ink, labels[i]);
		x = tab.x1 + c.Px(kTabGap);
	}
	c.PopId();
	return changed;
}

bool Segmented(CContext& c, const SRect& box, const char* const* labels, int count, int& selected, Color active_fill)
{
	using namespace widgets_detail;
	if (count <= 0) return false;
	const SRect r = AtLeastText(c, box, eFontSmall);
	CDrawList& d = c.Draw();
	c.PushId("segments", count);
	const float radius = c.Px(kRadiusWidget), width = Width(r) / (float)count;
	const SRect inside = Inset(r, 1);
	bool changed = false;
	for (int i = 0; i < count; ++i)
	{
		SRect seg = { Snap(r.x0 + width * i), r.y0, i + 1 == count ? r.x1 : Snap(r.x0 + width * (i + 1)), r.y1 };
		const Id id = c.MakeId(labels[i], i);
		bool hovered = false, held = false;
		if (c.Behave(id, HitRect(c, seg), hovered, held) && selected != i) { selected = i; changed = true; }
		const float hot = c.Animate(Salted(id, kHoverSalt), hovered ? 1.f : 0.f, kHoverSeconds);
		const float on = c.Animate(Salted(id, kSelectSalt), selected == i ? 1.f : 0.f, kHoverSeconds);
		// The fill is the rounded inside of the whole control cut to the segment: the outer
		// segments get the round corners, the ones between them square ones.
		d.PushClip(seg);
		if (hot > 0 && on < 1) d.RoundRect(inside, radius - 1, WithAlpha(kWidget, hot * (1 - on)));
		if (on > 0) d.RoundRect(inside, radius - 1, WithAlpha(HotFill(active_fill, hot), on));
		if (held && hovered) d.RoundRect(inside, radius - 1, kPressShade);
		d.PopClip();
		if (i > 0 && selected != i && selected != i - 1)
			d.Rect(MakeRect(seg.x0, seg.y0 + c.Px(kSegmentDividerInset), 1, Height(seg) - c.Px(kSegmentDividerInset) * 2), kWidget);
		TextFit(c, d, eFontSmall, Inset(seg, c.Px(kSegmentTextInset)), 0, Mix(kText, kOnAccent, on), labels[i]);
	}
	d.RoundRectLine(r, radius, 1, kFieldLine);
	c.PopId();
	return changed;
}

// ---------------------------------------------------------------------------------------------
// Fields
// ---------------------------------------------------------------------------------------------
bool NumberField(CContext& c, const SRect& box, const char* name, float& value, float drag_per_pixel, float lo, float hi, int decimals, const char* caption)
{
	using namespace widgets_detail;
	const SRect r = AtLeastText(c, box, eFontSmall);
	CDrawList& d = WidgetDraw(c);
	SToolkitState& st = c.Toolkit();
	const SInput& in = c.Input();
	const Id id = c.MakeId(name);
	const EFont font = eFontSmall;
	char shown[64];
	Format(shown, sizeof(shown), value, decimals);
	bool changed = false;

	SRect text_box = Inset(r, 0);
	text_box.x0 += c.Px(kFieldPadX); text_box.x1 -= c.Px(kFieldPadX);
	// The caption gives way to the value: it is cut with an ellipsis to the room the value leaves, and
	// left out when not even its first letter and the ellipsis fit.
	float caption_w = 0;
	if (caption && *caption)
	{
		const float room = Width(text_box) - c.Px(kFieldCaptionGap) - (float)ceil(d.TextWidth(font, shown));
		caption_w = d.TextWidth(font, caption);
		if (caption_w > room) caption_w = room >= d.TextWidth(font, caption, caption + 1) + d.TextWidth(font, &kEllipsis, &kEllipsis + 1) ? room : 0;
		if (caption_w > 0) text_box.x0 += caption_w + c.Px(kFieldCaptionGap);
	}

	bool focused = c.Focused(id);
	if (focused && st.edit_fresh) EditBegin(c, shown);
	bool hovered = false, held = false;
	const bool was_active = c.Active(id);
	const bool clicked = c.Behave(id, HitRect(c, r), hovered, held);
	// The frame of the release still drags by the pointer's last move (a slow frame can carry the
	// move and the release together).
	const bool drag_frame = held || (was_active && in.released[0]);
	// A commit takes the text only when the user changed it: the text the field began its focus with is
	// no edit, though the value may have more decimals than it shows or lie outside lo..hi (a click into
	// the field and a click away leaves the script as it was), and though the caller's value may have
	// changed since (a re-simulation reaching the row). Typed text is compared after the frame's typing,
	// so a character and Enter in one frame count.
	if (focused)
	{
		if (in.pressed[0] && !c.PointerIn(HitRect(c, r)))        // a press elsewhere (outside the box the hover uses) commits
		{
			double typed;
			if (st.edit_text != st.edit_begun && ParseNumber(st.edit_text, typed)) { float v = Clamp(Round(typed, decimals), lo, hi); changed = v != value; value = v; }
			c.ClearFocus(); focused = false;
		}
		else
		{
			// The second click of a double click (the click before it gave the focus) keeps the text selected.
			if (in.pressed[0] && hovered && in.double_click) { st.edit_all = true; st.edit_caret = (int)st.edit_text.size(); st.edit_since = in.time; }
			else if (in.pressed[0] && hovered) EditClick(c, font, text_box.x0);
			EEdit edit = EditInput(c, AcceptNumber, 32);
			if (edit == eEditCommit)
			{
				double typed;
				if (st.edit_text != st.edit_begun && ParseNumber(st.edit_text, typed)) { float v = Clamp(Round(typed, decimals), lo, hi); changed = v != value; value = v; }
				c.ClearFocus(); focused = false;
			}
			else if (edit == eEditCancel) { c.ClearFocus(); focused = false; }
		}
	}
	else
	{
		if (c.Pressed(id))                                       // the press of a drag, or the second of a double click
		{
			st.drag_x = c.PressX(); st.drag_y = c.PressY(); st.drag_value = value; st.drag_moved = false;
			if (c.PressDouble()) c.SetFocus(id);                // takes effect at the end of the frame
		}
		if (drag_frame && !c.PressDouble())
		{
			// The press becomes a drag once the pointer has gone more than kFieldDragStart sideways from it
			// (a mouse count or two during a click is no drag); from then on the drag counts from the press.
			if (!st.drag_moved && fabsf(in.mouse_x - st.drag_x) > c.Px(kFieldDragStart)) st.drag_moved = true;
			const float dx = st.drag_moved ? in.mouse_x - st.drag_x : 0.f;
			if (dx != 0)
			{
				st.drag_x = in.mouse_x; st.drag_y = in.mouse_y;
				st.drag_value += (double)dx * drag_per_pixel * (in.ctrl ? kDragFine : 1.f);
				if (st.drag_value < lo) st.drag_value = lo;
				if (st.drag_value > hi) st.drag_value = hi;
				float v = Clamp(Round(st.drag_value, decimals), lo, hi);
				if (v != value) { value = v; changed = true; }
			}
		}
		// A click that did not drag puts the caret into the field, its text selected (the play test's
		// P8): from the next frame on the field has the keys, and no editor key acts. A press and its
		// release in one frame are a click too (reported in the next frame).
		if (clicked && !st.drag_moved && !c.PressDouble()) c.SetFocus(id);
		// The wheel changes the field only where it would not scroll the region the field lies in.
		bool region_scrolls = false;
		if (!st.scrolls.empty()) region_scrolls = st.scrolls.back().content_height > Height(st.scrolls.back().r);
		if (hovered && !c.Active(id) && in.wheel != 0 && !st.wheel_used && !region_scrolls)
		{
			double step = 1;
			for (int i = 0; i < decimals; ++i) step *= 0.1;
			float v = Clamp(Round((double)value + in.wheel * step, decimals), lo, hi);
			st.wheel_used = true;
			if (v != value) { value = v; changed = true; }
		}
	}

	const float hot = c.Animate(Salted(id, kHoverSalt), hovered || c.Active(id) ? 1.f : 0.f, kHoverSeconds);
	FieldBox(c, r, hot, c.Active(id) && st.drag_moved, focused);
	if (caption_w > 0)
	{
		SRect cap = { r.x0 + c.Px(kFieldPadX), r.y0, r.x0 + c.Px(kFieldPadX) + caption_w, r.y1 };
		TextFit(c, d, font, cap, -1, kTextDim, caption);
	}
	if (focused) EditDraw(c, font, text_box);
	else
	{
		Format(shown, sizeof(shown), value, decimals);
		TextFit(c, d, font, text_box, -1, kText, shown);
	}
	return changed;
}

bool TextField(CContext& c, const SRect& box, const char* name, std::string& value, int max_chars, const char* placeholder, bool file_name)
{
	using namespace widgets_detail;
	const SRect r = AtLeastText(c, box, eFontSmall);
	CDrawList& d = WidgetDraw(c);
	SToolkitState& st = c.Toolkit();
	const SInput& in = c.Input();
	const Id id = c.MakeId(name);
	const EFont font = eFontSmall;
	SRect text_box = r;
	text_box.x0 += c.Px(kFieldPadX); text_box.x1 -= c.Px(kFieldPadX);
	bool committed = false;

	bool focused = c.Focused(id);
	if (focused && st.edit_fresh) EditBegin(c, value);
	bool hovered = false, held = false;
	c.Behave(id, HitRect(c, r), hovered, held);
	if (focused)
	{
		if (in.pressed[0] && !c.PointerIn(HitRect(c, r))) { value = st.edit_text; committed = true; c.ClearFocus(); focused = false; }
		else
		{
			if (in.pressed[0] && hovered) EditClick(c, font, text_box.x0);
			EEdit edit = EditInput(c, file_name ? AcceptFileName : AcceptAny, max_chars);
			if (edit == eEditCommit) { value = st.edit_text; committed = true; c.ClearFocus(); focused = false; }
			else if (edit == eEditCancel) { c.ClearFocus(); focused = false; }
		}
	}
	else if (c.Pressed(id)) c.SetFocus(id);                      // a press focuses, at the end of the frame

	const float hot = c.Animate(Salted(id, kHoverSalt), hovered ? 1.f : 0.f, kHoverSeconds);
	FieldBox(c, r, hot, false, focused);
	if (focused)
	{
		if (st.edit_text.empty() && placeholder) TextFit(c, d, font, text_box, -1, kTextPlaceholder, placeholder);
		EditDraw(c, font, text_box);
	}
	else if (value.empty()) TextFit(c, d, font, text_box, -1, kTextPlaceholder, placeholder);
	else TextFit(c, d, font, text_box, -1, kText, value.c_str());
	return committed;
}

// ---------------------------------------------------------------------------------------------
// The multi-line text area
// ---------------------------------------------------------------------------------------------
namespace widgets_detail {

inline bool IsWordChar(unsigned char ch)
{
	return (ch >= '0' && ch <= '9') || (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || ch == '_' || ch >= 0xC0 || ch == 0xA8 || ch == 0xB8;
}

inline int CharClass(char ch)                           // 0 word, 1 blank, 2 other, 3 line end
{
	if (ch == '\n') return 3;
	if (ch == ' ' || ch == '\t') return 1;
	return IsWordChar((unsigned char)ch) ? 0 : 2;
}

// The text's measures of this frame: the draw list and font, a line's height, the width of a tab stop, the lines in view.
struct SAreaView { CDrawList* d; EFont font; float line_h, tab_w; int visible; };

inline void AreaStarts(const std::string& t, std::vector<int>& starts)
{
	starts.clear(); starts.push_back(0);
	for (size_t i = 0; i < t.size(); ++i) if (t[i] == '\n') starts.push_back((int)i + 1);
}

inline int AreaLineOf(const std::vector<int>& starts, int pos)       // the last line that starts at or before pos
{
	int lo = 0, hi = (int)starts.size() - 1;
	while (lo < hi) { const int mid = (lo + hi + 1) / 2; if (starts[mid] <= pos) lo = mid; else hi = mid - 1; }
	return lo;
}

inline int AreaLineEnd(const std::string& t, const std::vector<int>& starts, int line)
{
	return line + 1 < (int)starts.size() ? starts[line + 1] - 1 : (int)t.size();
}

inline float AreaNextTab(const SAreaView& v, float pen) { return (floorf(pen / v.tab_w + 1e-4f) + 1) * v.tab_w; }

// Where e lies on a line whose text starts with b at x 0: a tab runs to the next stop.
inline float AreaWidth(const SAreaView& v, const char* b, const char* e)
{
	float pen = 0;
	const char* seg = b;
	for (const char* p = b; p < e; ++p)
		if (*p == '\t')
		{
			if (p > seg) pen += v.d->TextWidth(v.font, seg, p);
			pen = AreaNextTab(v, pen); seg = p + 1;
		}
	if (e > seg) pen += v.d->TextWidth(v.font, seg, e);
	return pen;
}

// The offset from b of the character boundary nearest to x.
inline int AreaColumnAt(const SAreaView& v, const char* b, const char* e, float x)
{
	float pen = 0;
	for (const char* p = b; p < e; ++p)
	{
		const float next = *p == '\t' ? AreaNextTab(v, pen) : pen + v.d->TextWidth(v.font, p, p + 1);
		if (x < (pen + next) * 0.5f) return (int)(p - b);
		pen = next;
	}
	return (int)(e - b);
}

inline int AreaPosAt(const STextArea& s, const std::vector<int>& starts, const SAreaView& v, float x, float line_float)
{
	int line = (int)floorf(line_float);
	if (line < 0) line = 0;
	if (line >= (int)starts.size()) line = (int)starts.size() - 1;
	const char* base = s.text.c_str();
	return starts[line] + AreaColumnAt(v, base + starts[line], base + AreaLineEnd(s.text, starts, line), x);
}

inline int AreaWordLeft(const std::string& t, int pos)
{
	while (pos > 0 && (t[pos - 1] == ' ' || t[pos - 1] == '\t')) --pos;
	if (pos > 0 && t[pos - 1] == '\n') return pos - 1;
	if (pos == 0) return 0;
	const int cls = CharClass(t[pos - 1]);
	while (pos > 0 && CharClass(t[pos - 1]) == cls) --pos;
	return pos;
}

inline int AreaWordRight(const std::string& t, int pos)
{
	const int n = (int)t.size();
	if (pos < n && t[pos] == '\n') return pos + 1;
	if (pos < n && CharClass(t[pos]) != 1) { const int cls = CharClass(t[pos]); while (pos < n && CharClass(t[pos]) == cls) ++pos; }
	while (pos < n && CharClass(t[pos]) == 1) ++pos;
	return pos;
}

// The bounds of the word, blank run or run of other characters under pos (a line end is no run).
inline void AreaWordAt(const std::string& t, int pos, int& lo, int& hi)
{
	const int n = (int)t.size();
	if (n == 0) { lo = hi = 0; return; }
	const int at = pos < n ? pos : n - 1, cls = CharClass(t[(size_t)at]);
	lo = at; hi = at + 1;
	if (cls == 3) { lo = hi = pos; return; }
	while (lo > 0 && CharClass(t[(size_t)lo - 1]) == cls) --lo;
	while (hi < n && CharClass(t[(size_t)hi]) == cls) ++hi;
}

inline void AreaSnapshot(STextArea& s)
{
	STextArea::SSnap snap = { s.text, s.caret, s.anchor };
	s.undo.push_back(snap);
	if ((int)s.undo.size() > kTextAreaUndoMax) s.undo.erase(s.undo.begin());
	s.redo.clear();
}

// Replaces [from, to) by with and puts the caret behind it. kind: 1 typing, 2 Backspace, 3 Delete, 0 anything
// else; a change of a kind that can grow continues the step of the last one, when no selection is in the way.
inline void AreaEdit(STextArea& s, int from, int to, const std::string& with, int kind)
{
	if (!(kind != 0 && s.run == kind && s.caret == s.anchor)) AreaSnapshot(s);
	s.run = kind;
	s.text.replace((size_t)from, (size_t)(to - from), with);
	s.caret = s.anchor = from + (int)with.size();
	s.want_x = -1; ++s.changes;
}

inline void AreaRestore(STextArea& s, std::vector<STextArea::SSnap>& from, std::vector<STextArea::SSnap>& to)
{
	if (from.empty()) return;
	STextArea::SSnap now = { s.text, s.caret, s.anchor };
	to.push_back(now);
	const STextArea::SSnap back = from.back(); from.pop_back();
	s.text = back.text; s.caret = back.caret; s.anchor = back.anchor;
	s.run = 0; s.want_x = -1; ++s.changes;
}

inline std::string PasteFiltered(const std::string& raw)
{
	std::string out;
	for (size_t i = 0; i < raw.size(); ++i)
	{
		const unsigned char ch = (unsigned char)raw[i];
		if (ch == 0x7F || (ch < 0x20 && ch != '\n' && ch != '\t')) continue;
		out += (char)ch;
	}
	return out;
}

// The keys and the typed text of the frame in the order they came (SInput::key_text_at); sets reveal when the caret has to be kept in view.
inline void AreaKeys(CContext& c, STextArea& s, const SAreaView& v, bool read_only, bool& reveal)
{
	const SInput& in = c.Input();
	std::vector<int> starts;
	const int text_len = (int)strlen(in.text);
	int typed_to = 0;
	// The characters typed before the next key (or, at the end, all that are left) go in as one typing step.
	struct SFlush
	{
		static void Run(STextArea& s, const SInput& in, int& done, int upto, bool read_only, bool& reveal)
		{
			std::string typed;
			for (; done < upto; ++done) if (AcceptAny(in.text[done], typed, 0)) typed += in.text[done];
			if (typed.empty() || read_only) return;
			const int lo = s.caret < s.anchor ? s.caret : s.anchor, hi = s.caret < s.anchor ? s.anchor : s.caret;
			AreaEdit(s, lo, hi, typed, 1); reveal = true;
		}
	};
	for (int k = 0; k < in.key_count; ++k)
	{
		int upto = in.key_text_at[k]; if (upto > text_len) upto = text_len;
		if (upto > typed_to) SFlush::Run(s, in, typed_to, upto, read_only, reveal);
		AreaStarts(s.text, starts);
		const int key = in.keys[k], n = (int)s.text.size();
		const int lo = s.caret < s.anchor ? s.caret : s.anchor, hi = s.caret < s.anchor ? s.anchor : s.caret;
		const int line = AreaLineOf(starts, s.caret);
		const char* base = s.text.c_str();
		int to = s.caret;
		bool vertical = false;
		switch (key)
		{
		case eKeyLeft:
			if (lo != hi && !in.shift) { to = lo; break; }
			to = in.ctrl ? AreaWordLeft(s.text, s.caret) : (s.caret > 0 ? s.caret - 1 : 0); break;
		case eKeyRight:
			if (lo != hi && !in.shift) { to = hi; break; }
			to = in.ctrl ? AreaWordRight(s.text, s.caret) : (s.caret < n ? s.caret + 1 : n); break;
		case eKeyHome: to = in.ctrl ? 0 : starts[line]; break;
		case eKeyEnd:  to = in.ctrl ? n : AreaLineEnd(s.text, starts, line); break;
		case eKeyUp: case eKeyDown: case eKeyPageUp: case eKeyPageDown:
		{
			const int step = (key == eKeyPageUp || key == eKeyPageDown) ? v.visible : 1, dir = (key == eKeyUp || key == eKeyPageUp) ? -1 : 1;
			if (s.want_x < 0) s.want_x = AreaWidth(v, base + starts[line], base + s.caret);
			const int target = line + dir * step;
			if (target < 0) to = 0;
			else if (target >= (int)starts.size()) to = n;
			else to = starts[target] + AreaColumnAt(v, base + starts[target], base + AreaLineEnd(s.text, starts, target), s.want_x);
			if (step > 1) s.scroll_y += dir * step * v.line_h;
			vertical = true; break;
		}
		case eKeySelectAll: s.anchor = 0; s.caret = n; s.run = 0; s.want_x = -1; reveal = true; continue;
		case eKeyCopy: if (lo != hi) ClipboardSet(s.text.substr((size_t)lo, (size_t)(hi - lo))); continue;
		case eKeyCut:
			if (lo == hi) continue;
			ClipboardSet(s.text.substr((size_t)lo, (size_t)(hi - lo)));
			if (!read_only) { AreaEdit(s, lo, hi, std::string(), 0); reveal = true; }
			continue;
		case eKeyPaste:
		{
			if (read_only) continue;
			std::string raw;
			if (!ClipboardGet(raw)) continue;
			const std::string text = PasteFiltered(raw);
			if (text.empty()) continue;
			AreaEdit(s, lo, hi, text, 0); reveal = true; continue;
		}
		case eKeyUndo: if (!read_only) { AreaRestore(s, s.undo, s.redo); reveal = true; } continue;
		case eKeyRedo: if (!read_only) { AreaRestore(s, s.redo, s.undo); reveal = true; } continue;
		case eKeyBackspace:
			if (read_only) continue;
			if (lo != hi) AreaEdit(s, lo, hi, std::string(), 0);
			else if (in.ctrl && s.caret > 0) AreaEdit(s, AreaWordLeft(s.text, s.caret), s.caret, std::string(), 0);
			else if (s.caret > 0) AreaEdit(s, s.caret - 1, s.caret, std::string(), 2);
			else continue;
			reveal = true; continue;
		case eKeyDelete:
			if (read_only) continue;
			if (lo != hi) AreaEdit(s, lo, hi, std::string(), 0);
			else if (in.ctrl && s.caret < n) AreaEdit(s, s.caret, AreaWordRight(s.text, s.caret), std::string(), 0);
			else if (s.caret < n) AreaEdit(s, s.caret, s.caret + 1, std::string(), 3);
			else continue;
			reveal = true; continue;
		case eKeyEnter: if (!read_only) { AreaEdit(s, lo, hi, "\n", 0); reveal = true; } continue;
		case eKeyTab:   if (!read_only) { AreaEdit(s, lo, hi, "\t", 0); reveal = true; } continue;
		default: continue;                                     // Esc, Save and the rest are the caller's
		}
		s.caret = to;
		if (!in.shift) s.anchor = to;
		if (!vertical) s.want_x = -1;
		s.run = 0; reveal = true;
	}
	SFlush::Run(s, in, typed_to, text_len, read_only, reveal);
}

}   // namespace widgets_detail

void SetClipboardHooks(ClipboardGetFn get, ClipboardSetFn set)
{
	widgets_detail::g_clipboard_get = get;
	widgets_detail::g_clipboard_set = set;
}

bool TextArea(CContext& c, const SRect& r, const char* name, STextArea& s, bool read_only)
{
	using namespace widgets_detail;
	CDrawList& d = WidgetDraw(c);
	SToolkitState& st = c.Toolkit();
	const SInput& in = c.Input();
	const Id id = c.MakeId(name);
	const unsigned changes_before = s.changes;
	{                                                                      // the caller may have set text, caret and anchor at any time
		const int len = (int)s.text.size();
		if (s.caret > len) s.caret = len;
		if (s.caret < 0) s.caret = 0;
		if (s.anchor > len) s.anchor = len;
		if (s.anchor < 0) s.anchor = 0;
		if (s.word_hi > len) s.word_hi = len;
		if (s.word_lo > s.word_hi) s.word_lo = s.word_hi;
		if (s.word_lo < 0) s.word_lo = 0;
	}
	bool focused = c.Focused(id);
	bool hovered = false, held = false;
	c.Behave(id, r, hovered, held);
	if (focused && !c.Focused(id)) focused = false;                        // a disabled scope took the focus
	if (focused && in.pressed[0] && !c.PointerIn(r)) { c.ClearFocus(); focused = false; }

	// The measures of this frame.
	SAreaView v;
	v.d = &d; v.font = kTextAreaFont;
	v.line_h = (float)ceil(d.LineHeight(v.font)); if (v.line_h < 1) v.line_h = 1;
	const char* space = " ";
	const char* zero = "0";
	v.tab_w = kTextAreaTabSpaces * d.TextWidth(v.font, space, space + 1); if (v.tab_w < 1) v.tab_w = 1;
	std::vector<int> starts;
	AreaStarts(s.text, starts);
	int digits = 1;
	for (int count = (int)starts.size(); count >= 10; count /= 10) ++digits;
	const float pad_x = c.Px(kTextAreaPadX), pad_y = c.Px(kTextAreaPadY), gutter_pad = c.Px(kTextAreaGutterPad);
	const float gutter_w = digits * d.TextWidth(v.font, zero, zero + 1) + gutter_pad * 2;
	const float bar_w = c.Px(kScrollBarW), bar_gap = c.Px(kScrollTrackRight);
	const float text_x0 = r.x0 + gutter_w + pad_x, text_x1 = r.x1 - bar_w - bar_gap - 1, text_y0 = r.y0 + pad_y;
	float view_h = Height(r) - pad_y * 2; if (view_h < v.line_h) view_h = v.line_h;
	const float view_w = text_x1 - text_x0 > 1 ? text_x1 - text_x0 : 1;
	v.visible = (int)floorf(view_h / v.line_h); if (v.visible < 1) v.visible = 1;
	bool reveal = false;

	if (in.wheel != 0 && !st.wheel_used && c.PointerIn(r)) { s.scroll_y -= in.wheel * kTextAreaWheelLines * v.line_h; st.wheel_used = true; }

	// The mouse: the press that Behave decided is ours (seen the frame after it), then the drag that follows.
	const float content_h0 = (float)starts.size() * v.line_h, most0 = content_h0 > view_h ? content_h0 - view_h : 0;
	float thumb_h0 = most0 > 0 ? view_h * view_h / content_h0 : 0;
	if (thumb_h0 < c.Px(kScrollBarMinH)) thumb_h0 = c.Px(kScrollBarMinH);
	if (thumb_h0 > view_h) thumb_h0 = view_h;
	const float travel0 = view_h - thumb_h0;
	if (c.Pressed(id) && most0 > 0 && c.PressX() >= r.x1 - bar_gap - bar_w - c.Px(kScrollHitExtra))
	{
		// A press on the scroll bar moves the scroll only: the caret and the selection stay.
		c.SetFocus(id);
		const float top = text_y0 + (travel0 > 0 ? travel0 * s.scroll_y / most0 : 0);
		if (c.PressY() >= top && c.PressY() <= top + thumb_h0) { s.bar_drag = true; s.bar_grab = c.PressY() - top; }
		else { s.scroll_y += (c.PressY() < top ? -view_h : view_h); s.bar_drag = false; }
		s.dragging = false; s.drag_word = false;
	}
	else if (s.bar_drag)
	{
		if (held && in.down[0])
		{
			if (travel0 > 0) s.scroll_y = (in.mouse_y - s.bar_grab - text_y0) * most0 / travel0;
		}
		else s.bar_drag = false;
	}
	else if (c.Pressed(id))
	{
		c.SetFocus(id);
		const int pos = AreaPosAt(s, starts, v, c.PressX() - text_x0 + s.scroll_x, (c.PressY() - text_y0 + s.scroll_y) / v.line_h);
		const int n = (int)s.text.size();
		if (c.PressDouble() && n > 0)
		{
			int lo, hi;
			AreaWordAt(s.text, pos, lo, hi);
			s.anchor = lo; s.caret = hi;
			s.drag_word = true; s.word_lo = lo; s.word_hi = hi;
		}
		else { s.caret = pos; if (!in.shift) s.anchor = pos; s.drag_word = false; }
		s.dragging = true; s.run = 0; s.want_x = -1; s.blink_since = in.time; reveal = true;
	}
	else if (s.dragging)
	{
		if (held && in.down[0])
		{
			const int pos = AreaPosAt(s, starts, v, in.mouse_x - text_x0 + s.scroll_x, (in.mouse_y - text_y0 + s.scroll_y) / v.line_h);
			if (s.drag_word)
			{
				int lo, hi;
				AreaWordAt(s.text, pos, lo, hi);
				if (pos < s.word_lo) { s.anchor = s.word_hi; s.caret = lo; }
				else if (pos >= s.word_hi) { s.anchor = s.word_lo; s.caret = hi; }
				else { s.anchor = s.word_lo; s.caret = s.word_hi; }
			}
			else s.caret = pos;
			s.run = 0; s.want_x = -1; s.blink_since = in.time; reveal = true;
		}
		else { s.dragging = false; s.drag_word = false; }
	}

	if (focused)
	{
		const unsigned before = s.changes;
		const int caret_before = s.caret, anchor_before = s.anchor;
		AreaKeys(c, s, v, read_only, reveal);
		if (s.changes != before || s.caret != caret_before || s.anchor != anchor_before) s.blink_since = in.time;
		c.UseKeys();
		if (s.changes != before) AreaStarts(s.text, starts);
	}

	// The offsets stay inside the text; the caret is kept in view.
	const int n = (int)s.text.size();
	if (s.caret > n) s.caret = n;
	if (s.anchor > n) s.anchor = n;
	const char* base = s.text.c_str();
	const int caret_line = AreaLineOf(starts, s.caret);
	const float content_h = (float)starts.size() * v.line_h, most_y = content_h > view_h ? content_h - view_h : 0;
	const float caret_x = AreaWidth(v, base + starts[caret_line], base + s.caret);
	if (reveal)
	{
		const float top = caret_line * v.line_h;
		if (top < s.scroll_y) s.scroll_y = top;
		if (top + v.line_h > s.scroll_y + view_h) s.scroll_y = top + v.line_h - view_h;
		const float edge = c.Px(kCaretW) * 2;
		if (caret_x + edge > s.scroll_x + view_w) s.scroll_x = caret_x + edge - view_w;
		if (caret_x < s.scroll_x) s.scroll_x = caret_x;
	}
	if (s.scroll_y > most_y) s.scroll_y = most_y;
	if (s.scroll_y < 0) s.scroll_y = 0;
	if (s.scroll_x < 0) s.scroll_x = 0;

	// Drawing: the box, the gutter, the lines in view with their selection, the caret, the thumb.
	const float hot = c.Animate(Salted(id, kHoverSalt), hovered ? 1.f : 0.f, kHoverSeconds);
	FieldBox(c, r, hot, false, focused);
	const int first = (int)floorf(s.scroll_y / v.line_h);
	int last = (int)floorf((s.scroll_y + view_h) / v.line_h);
	if (last >= (int)starts.size()) last = (int)starts.size() - 1;
	const int lo = s.caret < s.anchor ? s.caret : s.anchor, hi = s.caret < s.anchor ? s.anchor : s.caret;
	const SRect inner = Inset(r, 1);
	const SRect gutter = { inner.x0, inner.y0, r.x0 + gutter_w, inner.y1 }, text_clip = { r.x0 + gutter_w, inner.y0, inner.x1, inner.y1 };
	d.Rect(gutter, kTextAreaGutterFill);
	const double blink = fmod(in.time - s.blink_since, 2.0 * kCaretBlinkSeconds);
	char number[16];
	for (int pass = 0; pass < 2; ++pass)
	{
		d.PushClip(pass == 0 ? gutter : text_clip);
		for (int i = first; i <= last; ++i)
		{
			const float y = Snap(text_y0 - s.scroll_y + i * v.line_h);
			const int ls = starts[i], le = AreaLineEnd(s.text, starts, i);
			const char* b = base + ls;
			const char* e = base + le;
			if (pass == 0)
			{
				snprintf(number, sizeof(number), "%d", i + 1);
				const char* end = number + strlen(number);
				d.Text(v.font, Snap(r.x0 + gutter_w - gutter_pad - d.TextWidth(v.font, number, end)), y, i == caret_line && focused ? kTextDim : kTextAreaGutterText, number, end);
				continue;
			}
			const float x = text_x0 - s.scroll_x;
			if (focused && i == caret_line && lo == hi) d.Rect(MakeRect(text_clip.x0, y, Width(text_clip), v.line_h), kTextAreaCurrentLine);
			if (lo != hi && hi > ls && lo <= le)
			{
				const int from = lo > ls ? lo : ls, to = hi < le ? hi : le;
				const float x0 = AreaWidth(v, b, base + from);
				float x1 = AreaWidth(v, b, base + to);
				if (hi > le) x1 += d.TextWidth(v.font, space, space + 1);           // the line end is part of the selection
				d.Rect(MakeRect(Snap(x + x0), y, Snap(x + x1) - Snap(x + x0), v.line_h), kTextSelection);
			}
			const char* seg = b;
			float pen = 0;
			for (const char* p = b; p <= e; ++p)
				if (p == e || *p == '\t')
				{
					if (p > seg) { d.Text(v.font, x + pen, y, kText, seg, p); pen += d.TextWidth(v.font, seg, p); }
					if (p < e) pen = AreaNextTab(v, pen);
					seg = p + 1;
				}
			if (focused && i == caret_line && blink < kCaretBlinkSeconds)
			{
				float w = c.Px(kCaretW); if (w < 1) w = 1;
				d.Rect(MakeRect(Snap(x + caret_x), y + 1, w, v.line_h - 2), kAccent);
			}
		}
		d.PopClip();
	}
	if (content_h > view_h)
	{
		float thumb_h = view_h * view_h / content_h;
		if (thumb_h < c.Px(kScrollBarMinH)) thumb_h = c.Px(kScrollBarMinH);
		if (thumb_h > view_h) thumb_h = view_h;
		const float y = text_y0 + (view_h - thumb_h) * (most_y > 0 ? s.scroll_y / most_y : 0);
		d.RoundRect(MakeRect(r.x1 - bar_gap - bar_w, Snap(y), bar_w, Snap(thumb_h)), bar_w * 0.5f, kScrollThumb);
	}
	return s.changes != changes_before;
}

// ---------------------------------------------------------------------------------------------
// The yaw dial
// ---------------------------------------------------------------------------------------------
namespace widgets_detail {

inline float PointerDegrees(float dx, float dy) { return atan2f(dx, -dy) * 180.f / kPi; }      // clockwise from up
inline float Wrap180(float degrees)
{
	degrees = fmodf(degrees + 180.f, 360.f);
	if (degrees < 0) degrees += 360.f;
	return degrees - 180.f;
}

}   // namespace widgets_detail

bool Dial(CContext& c, const SRect& r, const char* name, float& degrees, Color color, float snap_degrees, bool& out_dragging)
{
	using namespace widgets_detail;
	CDrawList& d = c.Draw();
	SToolkitState& st = c.Toolkit();
	const SInput& in = c.Input();
	const Id id = c.MakeId(name);
	const float cx = Mid(r.x0, r.x1), cy = Mid(r.y0, r.y1);
	const float side = Width(r) < Height(r) ? Width(r) : Height(r);
	const float radius = Snap(side * kDialRadiusRatio);
	bool hovered = false, held = false;
	SRect hit = { cx - side * 0.5f, cy - side * 0.5f, cx + side * 0.5f, cy + side * 0.5f };
	// The frame of the release still turns the dial to where the pointer was let go: a slow frame
	// can carry the last move and the release together.
	const bool was_active = c.Active(id);
	c.Behave(id, hit, hovered, held);
	const float before = degrees;
	// A press and its release in one frame (reported in the next frame) point the dial too.
	if (c.Active(id) || (was_active && in.released[0]) || c.Pressed(id))
	{
		// The pointer's angle is taken about the centre at the press: a dial that moves with its panel's
		// content during the drag (a chip row that wraps) does not turn under the pointer.
		if (c.Pressed(id)) { st.drag_x = c.PressX(); st.drag_y = c.PressY(); st.drag_value = degrees; st.drag_moved = false; st.drag_cx = cx; st.drag_cy = cy; }
		const float px = in.mouse_x - st.drag_cx, py = in.mouse_y - st.drag_cy;
		if (in.alt) st.drag_value += (in.mouse_x - st.drag_x) * kDialAltDegPerPx * (in.ctrl ? kDragFine : 1.f);
		else if (in.ctrl)
		{
			float turn = Wrap180(PointerDegrees(px, py) - PointerDegrees(st.drag_x - st.drag_cx, st.drag_y - st.drag_cy));
			st.drag_value += turn * kDragFine;
		}
		else st.drag_value = PointerDegrees(px, py);
		st.drag_x = in.mouse_x; st.drag_y = in.mouse_y;
		float v = Wrap180((float)st.drag_value);
		if (in.shift && snap_degrees > 0) v = Wrap180(floorf(v / snap_degrees + 0.5f) * snap_degrees);
		degrees = v;
	}
	out_dragging = c.Active(id);

	const float hot = c.Animate(Salted(id, kHoverSalt), hovered || out_dragging ? 1.f : 0.f, kHoverSeconds);
	const float a = degrees * kPi / 180.f;
	const float ring = c.Px(kDialRing), knob = c.Px(kDialKnob) + (out_dragging ? c.Px(kDialKnobGrow) : 0);
	d.Ring(cx, cy, radius, ring, Mix(kFieldLine, kFieldLineHot, hot));
	if (fabsf(degrees) > 0.05f) d.Arc(cx, cy, radius, 0, a, ring, color);
	const float kx = cx + sinf(a) * radius, ky = cy - cosf(a) * radius;
	const float needle = radius * kDialNeedleRatio;
	float needle_w = c.Px(kDialNeedle); if (needle_w < 1) needle_w = 1;
	d.Line(cx, cy, cx + sinf(a) * needle, cy - cosf(a) * needle, needle_w, color);
	d.Circle(cx, cy, needle_w * 0.5f + 0.5f, color);
	d.Circle(kx, ky, knob + c.Px(kDialKnobLine), kOnAccent);
	d.Circle(kx, ky, knob, HotFill(color, hot));
	char text[32];
	widgets_detail::Format(text, sizeof(text), degrees, 3);
	// One font for every value: the first, from the largest, in which the widest text fits inside the ring.
	const float inside = 2 * (radius - ring - c.Px(kDialKnob));
	EFont font = eFontSmall;
	static const EFont kDialFonts[4] = { eFontBig, eFontTitle, eFontBody, eFontSmall };
	for (int k = 0; k < 4; ++k) if (d.TextWidth(kDialFonts[k], "-179.999") <= inside) { font = kDialFonts[k]; break; }
	d.TextIn(font, r, 0, 0, kText, text);
	// While it is dragged, a bubble at the pointer shows the value (spec X7; the play test's P18): the
	// tooltip's box, above and to the right of the pointer, kept on the screen.
	if (out_dragging && in.mouse_valid)
	{
		CDrawList& o = c.Overlay();
		const float pad_x = c.Px(kTooltipPadX), h = TextRowHeightAtLeast(c, c.Px(kTooltipH), eFontSmall);
		const float w = Snap(o.TextWidth(eFontSmall, text) + pad_x * 2);
		float x = Snap(in.mouse_x + c.Px(kTooltipGap) * 0.5f), y = Snap(in.mouse_y - c.Px(kTooltipGap) - h);
		if (x + w > in.screen_w) x = Snap(in.mouse_x - c.Px(kTooltipGap) * 0.5f - w);
		if (y < 0) y = Snap(in.mouse_y + c.Px(kTooltipGap));
		if (x < 0) x = 0;
		const SRect bubble = { x, y, x + w, y + h };
		o.Shadow(bubble, c.Px(kRadiusField), c.Px(kShadowSize), kShadow);
		o.RoundRect(bubble, c.Px(kRadiusField), kMenuFill);
		o.RoundRectLine(bubble, c.Px(kRadiusField), 1, kWidget);
		o.TextIn(eFontSmall, bubble, 0, 0, kText, text);
	}
	return degrees != before;
}

// ---------------------------------------------------------------------------------------------
// Lists and scrolling
// ---------------------------------------------------------------------------------------------
bool ListRow(CContext& c, const SRect& r, Id id, bool selected, bool& out_double_click)
{
	using namespace widgets_detail;
	CDrawList& d = c.Draw();
	bool hovered = false, held = false;
	const bool clicked = c.Behave(id, HitRect(c, r), hovered, held);
	out_double_click = c.Pressed(id) && c.PressDouble();             // the frame after the press, for the widget that owns it
	const float hot = c.Animate(Salted(id, kHoverSalt), hovered ? 1.f : 0.f, kHoverSeconds);
	const float on = c.Animate(Salted(id, kSelectSalt), selected ? 1.f : 0.f, kHoverSeconds);
	const float radius = c.Px(kRadiusField);
	if (hot > 0) d.RoundRect(r, radius, WithAlpha(kRowHot, hot * (1 - on)));
	if (on > 0) d.RoundRect(r, radius, WithAlpha(HotFill(kRowSelected, hot), on));
	if (held && hovered) d.RoundRect(r, radius, kPressShade);
	return clicked;
}

bool BeginScroll(CContext& c, const SRect& r, const char* name, float content_height, float& out_scroll_y)
{
	SToolkitState& st = c.Toolkit();
	SToolkitState::SScroll scroll = { c.MakeId(name), r, content_height };
	float& y = st.scroll_y[scroll.id];
	const float most = content_height - Height(r) > 0 ? content_height - Height(r) : 0;
	if (y > most) y = most;
	if (y < 0) y = 0;
	out_scroll_y = y;
	st.scrolls.push_back(scroll);
	st.scroll_views.push_back(r);
	SRect clip = r;
	if (!st.clips.empty()) clip = Intersect(clip, st.clips.back());
	st.clips.push_back(clip);
	c.Draw().PushClip(r);
	return Width(r) > 0 && Height(r) > 0;
}

void EndScroll(CContext& c)
{
	using namespace widgets_detail;
	SToolkitState& st = c.Toolkit();
	if (st.scrolls.empty()) return;
	const SToolkitState::SScroll scroll = st.scrolls.back();
	st.scrolls.pop_back();
	st.clips.pop_back();
	CDrawList& d = c.Draw();
	const SInput& in = c.Input();
	const SRect& r = scroll.r;
	const float h = Height(r), most = scroll.content_height - h > 0 ? scroll.content_height - h : 0;
	float& y = st.scroll_y[scroll.id];
	// An edge where more content waits fades into the panel (the draw list has no gradient: bands of
	// the panel's colour, opaque at the edge), still under the view's clip; the thumb comes on top.
	{
		const float fade = c.Px(kScrollFadePx) < h * 0.5f ? c.Px(kScrollFadePx) : h * 0.5f;
		const Color panel = kPanelFill | 0xFF000000u;
		for (int k = 0; k < kScrollFadeSteps && fade > 0; ++k)
		{
			const float alpha = (float)(k + 1) / (float)kScrollFadeSteps;
			const float b0 = Snap(fade * (float)k / (float)kScrollFadeSteps), b1 = Snap(fade * (float)(k + 1) / (float)kScrollFadeSteps);
			if (b1 <= b0) continue;
			if (y < most) d.Rect(MakeRect(r.x0, r.y1 - fade + b0, Width(r), b1 - b0), WithAlpha(panel, alpha));
			if (y > 0) d.Rect(MakeRect(r.x0, r.y0 + fade - b1, Width(r), b1 - b0), WithAlpha(panel, alpha));
		}
	}
	d.PopClip();
	if (most > 0 && in.wheel != 0 && !st.wheel_used && c.PointerIn(r))      // a region that cannot scroll leaves the wheel to what is around it
	{
		y -= in.wheel * c.Px(kScrollStepPx);
		st.wheel_used = true;
	}
	if (most > 0)
	{
		// The thumb: as high as the part that is seen, dragged along the right edge.
		float thumb_h = h * h / scroll.content_height;
		if (thumb_h < c.Px(kScrollBarMinH)) thumb_h = c.Px(kScrollBarMinH);
		const float w = c.Px(kScrollBarW), inset = c.Px(kScrollTrackInset), travel = h - inset * 2 - thumb_h;
		const Id id = c.MakeId("scroll thumb", (int)scroll.id);
		SRect track = { r.x1 - w - c.Px(kScrollTrackRight), r.y0 + inset, r.x1 - c.Px(kScrollTrackRight), r.y1 - inset };
		bool hovered = false, held = false;
		SRect hit = { track.x0 - c.Px(kScrollHitExtra), track.y0, r.x1, track.y1 };
		c.Behave(id, hit, hovered, held);
		if (c.Pressed(id)) st.drag_y = c.PressY();
		if (held && travel > 0)
		{
			y += (in.mouse_y - st.drag_y) * most / travel;
			st.drag_y = in.mouse_y;
		}
		if (y > most) y = most;
		if (y < 0) y = 0;
		const float hot = c.Animate(Salted(id, kHoverSalt), hovered || held ? 1.f : 0.f, kHoverSeconds);
		const float top = Snap(track.y0 + (travel > 0 ? travel * y / most : 0));
		SRect thumb = { track.x0, top, track.x1, top + Snap(thumb_h) };
		d.RoundRect(thumb, w * 0.5f, Mix(kScrollThumb, kScrollThumbHot, hot));
	}
	if (y > most) y = most;
	if (y < 0) y = 0;
}

// ---------------------------------------------------------------------------------------------
// Popups and messages
// ---------------------------------------------------------------------------------------------
int Menu(CContext& c, const char* name, float x, float y, const char* const* items, int count, bool& open, const bool* enabled)
{
	using namespace widgets_detail;
	if (!open || count <= 0) return -1;
	const SInput& in = c.Input();
	for (int k = 0; k < in.key_count; ++k)
		if (in.keys[k] == eKeyEscape) { open = false; c.UseKeys(); return -1; }
	CDrawList& d = c.Overlay();
	const float pad = c.Px(kMenuPad), row_h = TextRowHeightAtLeast(c, c.Px(kMenuRowH), eFontSmall), pad_x = c.Px(kPadX);
	float w = c.Px(kMenuMinW);
	for (int i = 0; i < count; ++i)
	{
		float need = d.TextWidth(eFontSmall, items[i]) + pad_x * 2 + pad * 2;
		if (need > w) w = Snap(need);
	}
	const float h = row_h * count + pad * 2;
	if (x + w > in.screen_w) x = in.screen_w - w;
	if (y + h > in.screen_h) y = in.screen_h - h;
	if (x < 0) x = 0;
	if (y < 0) y = 0;
	const SRect r = { Snap(x), Snap(y), Snap(x) + w, Snap(y) + h };
	if (in.pressed[0] && !(in.mouse_valid && Contains(r, in.mouse_x, in.mouse_y))) { open = false; return -1; }

	const float radius = c.Px(kRadiusPanel);
	d.Shadow(r, radius, c.Px(kShadowSize), kShadow);
	d.RoundRect(r, radius, kMenuFill);
	d.RoundRectLine(r, radius, 1, kWidget);
	c.BlockOverlay(r);
	SToolkitState& st = c.Toolkit();
	const bool was_overlay = st.overlay_layer;
	st.overlay_layer = true;
	c.PushId(name);
	int chosen = -1;
	for (int i = 0; i < count; ++i)
	{
		SRect row = { r.x0 + pad, r.y0 + pad + row_h * i, r.x1 - pad, r.y0 + pad + row_h * (i + 1) };
		const Id id = c.MakeId("item", i);
		bool hovered = false, held = false;
		const bool on = !enabled || enabled[i];
		if (on && c.Behave(id, row, hovered, held)) chosen = i;
		const float hot = c.Animate(Salted(id, kHoverSalt), hovered ? 1.f : 0.f, kHoverSeconds);
		if (hot > 0) d.RoundRect(row, c.Px(kRadiusField), WithAlpha(kWidgetHot, hot));
		if (held && hovered) d.RoundRect(row, c.Px(kRadiusField), kPressShade);
		SRect text = { row.x0 + pad_x, row.y0, row.x1 - pad_x, row.y1 };
		TextFit(c, d, eFontSmall, text, -1, on ? kText : kTextOff, items[i]);
	}
	c.PopId();
	st.overlay_layer = was_overlay;
	if (chosen >= 0) open = false;
	return chosen;
}

void Toasts(CContext& c, const SRect& area, const std::vector<std::string>& texts, const std::vector<Color>& dots, const std::vector<double>& started, const std::vector<float>* stay_seconds)
{
	using namespace widgets_detail;
	CDrawList& d = c.Overlay();
	const float h = TextRowHeightAtLeast(c, c.Px(kToastH), eFontSmall), pad = c.Px(kToastPadX), dot = c.Px(kToastDot), gap = c.Px(kToastDotGap);
	const double now = c.Input().time;
	float y = area.y0;
	for (int i = (int)texts.size() - 1; i >= 0; --i)              // the newest is the last one: on top
	{
		// It slides in over kSlideSeconds, stays kToastSeconds and fades out over kSlideSeconds;
		// a toast without a start time is shown as it is when it stays.
		const double age = (size_t)i < started.size() ? now - started[(size_t)i] : kSlideSeconds;
		const float stay = stay_seconds && (size_t)i < stay_seconds->size() ? (*stay_seconds)[(size_t)i] : kToastSeconds;
		if (age < 0 || age > kSlideSeconds * 2 + stay) continue;
		float in = (float)(age / kSlideSeconds); if (in > 1) in = 1;
		in = 1 - (1 - in) * (1 - in);                                  // ease-out
		float out = 1 - (float)((age - kSlideSeconds - stay) / kSlideSeconds); out = Clamp(out, 0, 1);
		const float shown = in < out ? in : out;
		const char* text = FitText(c, eFontSmall, texts[(size_t)i].c_str(), Width(area) - pad * 2 - dot * 2 - gap);
		std::string fitted = text;
		const float w = Snap(d.TextWidth(eFontSmall, fitted.c_str()) + pad * 2 + dot * 2 + gap);
		const float x = Snap(Mid(area.x0, area.x1) - w * 0.5f);
		const float top = Snap(y - (1 - in) * h * 0.5f);              // from half its height above
		if (top + h > area.y1) break;
		SRect pill = { x, top, x + w, top + h };
		d.Shadow(pill, h * 0.5f, c.Px(kShadowSize), WithAlpha(kShadow, shown));
		d.RoundRect(pill, h * 0.5f, WithAlpha(kMenuFill, shown));
		d.RoundRectLine(pill, h * 0.5f, 1, WithAlpha(kWidget, shown));
		const Color dot_color = (size_t)i < dots.size() ? dots[(size_t)i] : kAccent;
		d.Circle(x + pad + dot, Mid(pill.y0, pill.y1), dot, WithAlpha(dot_color, shown));
		SRect box = { x + pad + dot * 2 + gap, pill.y0, pill.x1 - pad, pill.y1 };
		d.TextIn(eFontSmall, box, -1, 0, WithAlpha(kText, shown), fitted.c_str());
		y += Snap((h + c.Px(kToastSpacing)) * shown);                  // the stack closes up behind a toast that goes
	}
}

void Tooltips(CContext& c)
{
	using namespace widgets_detail;
	const std::string& text = c.TooltipText();
	const SInput& in = c.Input();
	if (text.empty() || !in.mouse_valid || c.Active(c.HotId())) return;
	if (in.time - c.HotSince() < kTooltipSeconds) return;
	CDrawList& d = c.Overlay();
	const float pad_x = c.Px(kTooltipPadX), h = TextRowHeightAtLeast(c, c.Px(kTooltipH), eFontSmall);
	const float w = Snap(d.TextWidth(eFontSmall, text.c_str()) + pad_x * 2);
	// The cursor picture hangs to the bottom right of the tip: the box goes bottom left of it.
	float x = Snap(in.mouse_x - c.Px(kTooltipGap) * 0.5f - w);
	const float below = Snap(in.mouse_y + c.Px(kTooltipGap) + c.Px(kTooltipDrop)), above = Snap(in.mouse_y - c.Px(kTooltipGap) - h);
	if (x + w > in.screen_w) x = in.screen_w - w;
	if (x < 0) x = 0;
	// A box clamped to the left edge that reaches past the tip would sit under the cursor picture: above the tip is always clear of it.
	const bool reaches_tip = x + w > in.mouse_x;
	float y = below;
	if ((reaches_tip || below + h > in.screen_h) && above >= 0) y = above;
	if (y + h > in.screen_h) y = in.screen_h - h > 0 ? in.screen_h - h : 0;
	SRect r = { x, y, x + w, y + h };
	d.Shadow(r, c.Px(kRadiusField), c.Px(kShadowSize), kShadow);
	d.RoundRect(r, c.Px(kRadiusField), kMenuFill);
	d.RoundRectLine(r, c.Px(kRadiusField), 1, kWidget);
	d.TextIn(eFontSmall, r, 0, 0, kText, text.c_str());
}

}}
