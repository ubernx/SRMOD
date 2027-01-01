// Definitions of SrmEdPlugin.h. No precompiled header.

#include <math.h>
#include <string.h>
#include <algorithm>
#include <xmmintrin.h>
#include "SrmEdPlugin.h"

namespace srmd { namespace ed {

using namespace srmui;
using namespace srmui::ui;

static_assert(SRM_PLUGIN_TEXT == kText && SRM_PLUGIN_TEXT_DIM == kTextDim && SRM_PLUGIN_ACCENT == kAccent && SRM_PLUGIN_ACCENT_TEXT == kAccentText &&
              SRM_PLUGIN_GOOD == kCatPulse && SRM_PLUGIN_WARNING == kWarning && SRM_PLUGIN_ERROR == kError && SRM_PLUGIN_FILL == kWidget,
              "SRMEditorPlugin.h names the colours of the theme");
static_assert(SRM_PLUGIN_FONT_SMALL == eFontSmall && SRM_PLUGIN_FONT_BODY == eFontBody && SRM_PLUGIN_FONT_TITLE == eFontTitle && SRM_PLUGIN_FONT_BIG == eFontBig,
              "SRMEditorPlugin.h names the fonts of the theme");

SEdFpuKeep::SEdFpuKeep() : m_x87(0), m_sse(_mm_getcsr())
{
	unsigned short control;
	__asm fnstcw control
	m_x87 = control;
}

SEdFpuKeep::~SEdFpuKeep()
{
	const unsigned short control = m_x87;
	__asm fldcw control
	_mm_setcsr(m_sse);
}

// ---------------------------------------------------------------------------------------------
// The host functions. Outside frame() m_in is 0 and the drawing ones do nothing.
// ---------------------------------------------------------------------------------------------
struct CEdPlugin::SCalls
{
	static CEdPlugin& Of(void* ctx) { return *static_cast<CEdPlugin*>(ctx); }
	static CContext* Ui(void* ctx) { SEdPanelIn* in = Of(ctx).m_in; return in ? &in->ui : 0; }
	static SRect Box(const SrmPluginRect* r) { SRect b = { r->x0, r->y0, r->x1, r->y1 }; return b; }
	static EFont Font(int font) { return font < 0 || font >= eFontCount ? eFontSmall : (EFont)font; }
	static const char* Str(const char* s) { return s ? s : ""; }

	static void SRM_PLUGIN_CALL Rect(void* ctx, const SrmPluginRect* r, uint32_t colour) { if (CContext* c = Ui(ctx)) c->Draw().Rect(Box(r), colour); }
	static void SRM_PLUGIN_CALL RoundRect(void* ctx, const SrmPluginRect* r, float radius, uint32_t colour) { if (CContext* c = Ui(ctx)) c->Draw().RoundRect(Box(r), radius, colour); }
	static void SRM_PLUGIN_CALL Line(void* ctx, float x0, float y0, float x1, float y1, float thickness, uint32_t colour)
	{
		if (CContext* c = Ui(ctx)) c->Draw().Line(x0, y0, x1, y1, thickness, colour);
	}
	static void SRM_PLUGIN_CALL Text(void* ctx, int font, const SrmPluginRect* r, int align, uint32_t colour, const char* text)
	{
		if (CContext* c = Ui(ctx)) Label(*c, Box(r), Font(font), colour, Str(text), align);
	}
	static float SRM_PLUGIN_CALL TextWidth(void* ctx, int font, const char* text) { CContext* c = Ui(ctx); return c ? c->Draw().TextWidth(Font(font), Str(text)) : 0.f; }
	static float SRM_PLUGIN_CALL LineHeight(void* ctx, int font) { CContext* c = Ui(ctx); return c ? c->Draw().LineHeight(Font(font)) : 0.f; }

	static void ClipIn(CContext& c, const SRect& r)
	{
		std::vector<SRect>& clips = c.Toolkit().clips;
		clips.push_back(clips.empty() ? r : Intersect(r, clips.back()));
		c.Draw().PushClip(r);
	}
	static void ClipOut(CContext& c) { c.Toolkit().clips.pop_back(); c.Draw().PopClip(); }

	static void SRM_PLUGIN_CALL PushClip(void* ctx, const SrmPluginRect* r)
	{
		if (CContext* c = Ui(ctx)) { ClipIn(*c, Box(r)); Of(ctx).m_open.push_back('c'); }
	}
	// Only what is open and on top: a call too many, or in the wrong order, is dropped.
	static void SRM_PLUGIN_CALL PopClip(void* ctx)
	{
		CContext* c = Ui(ctx);
		std::vector<char>& open = Of(ctx).m_open;
		if (c && !open.empty() && open.back() == 'c') { ClipOut(*c); open.pop_back(); }
	}

	static int SRM_PLUGIN_CALL Button(void* ctx, const char* id, const SrmPluginRect* r, const char* label, int enabled)
	{
		CContext* c = Ui(ctx);
		if (!c) return 0;
		return ui::ButtonOf(*c, c->MakeId(Str(id)), Box(r), Str(label), kWidget, kText, enabled != 0) ? 1 : 0;
	}
	static int SRM_PLUGIN_CALL Tabs(void* ctx, const char* id, const SrmPluginRect* r, const char* const* labels, int count, int* selected)
	{
		CContext* c = Ui(ctx);
		if (!c || count <= 0) return 0;
		const int kMost = 16;
		Color colours[kMost];
		std::fill(colours, colours + kMost, kAccent);
		c->PushId(Str(id));
		const bool changed = ui::Tabs(*c, Box(r), labels, colours, std::min(count, kMost), *selected, true);
		c->PopId();
		return changed ? 1 : 0;
	}
	static int SRM_PLUGIN_CALL Row(void* ctx, const char* id, int index, const SrmPluginRect* r, int selected)
	{
		CContext* c = Ui(ctx);
		if (!c) return 0;
		const SRect box = Box(r);
		bool twice = false;
		const bool clicked = ListRow(*c, box, c->MakeId(Str(id), index), selected != 0, twice);
		return (clicked ? SRM_PLUGIN_ROW_CLICK : 0) | (twice ? SRM_PLUGIN_ROW_DOUBLE : 0) | (!c->Disabled() && c->PointerIn(box) ? SRM_PLUGIN_ROW_HOVER : 0);
	}
	static int SRM_PLUGIN_CALL BeginScroll(void* ctx, const char* id, const SrmPluginRect* r, float content_height, float* scroll_y)
	{
		*scroll_y = 0;
		CContext* c = Ui(ctx);
		if (!c) return 0;
		Of(ctx).m_open.push_back('s');
		return ui::BeginScroll(*c, Box(r), Str(id), content_height, *scroll_y) ? 1 : 0;
	}
	static void SRM_PLUGIN_CALL EndScroll(void* ctx)
	{
		CContext* c = Ui(ctx);
		std::vector<char>& open = Of(ctx).m_open;
		if (c && !open.empty() && open.back() == 's') { ui::EndScroll(*c); open.pop_back(); }
	}
	static int SRM_PLUGIN_CALL TextField(void* ctx, const char* id, const SrmPluginRect* r, char* text, int cap, const char* placeholder)
	{
		CContext* c = Ui(ctx);
		if (!c || cap < 2) return 0;
		Of(ctx).m_in->ps.fields.push_back(c->MakeId(Str(id)));   // Tab goes there
		std::string value(text, strnlen(text, (size_t)cap - 1));
		if (!ui::TextField(*c, Box(r), Str(id), value, cap - 1, placeholder)) return 0;
		const size_t n = std::min(value.size(), (size_t)cap - 1);
		memcpy(text, value.data(), n);
		text[n] = 0;
		return 1;
	}
	static void SRM_PLUGIN_CALL TextArea(void* ctx, const char* id, const SrmPluginRect* r, const char* text, uint32_t bytes, uint32_t revision, int32_t show_line)
	{
		CContext* c = Ui(ctx);
		if (!c) return;
		const SRect box = Box(r);
		const Id key = c->MakeId(Str(id));
		SArea& a = Of(ctx).m_areas[key];
		if (!a.filled || a.revision != revision)
		{
			a.s = STextArea();
			a.s.text.reserve(bytes);
			for (uint32_t i = 0; text && i < bytes; ++i) if (text[i] != '\r') a.s.text += text[i] ? text[i] : ' ';
			a.revision = revision;
			a.filled = true;
		}
		if (show_line >= 0)
		{
			size_t from = 0;
			int line = 0;
			for (; line < show_line; ++line)
			{
				const size_t end = a.s.text.find('\n', from);
				if (end == std::string::npos) break;
				from = end + 1;
			}
			size_t to = a.s.text.find('\n', from);
			if (to == std::string::npos) to = a.s.text.size();
			a.s.caret = (int)from; a.s.anchor = (int)to;             // the line is selected
			a.s.scroll_x = 0;
			a.s.scroll_y = (float)line * ceilf(c->Draw().LineHeight(kTextAreaFont)) - Height(box) / 3;   // the area holds it to the text
		}
		// A focused area takes every key of the editor; it leaves Esc to its caller, and here Esc gives the keys back.
		if (c->Focused(key))
			for (int i = 0; i < c->Input().key_count; ++i) if (c->Input().keys[i] == eKeyEscape) { c->ClearFocus(); c->UseKeys(); }   // and opens no menu
		ui::TextArea(*c, box, Str(id), a.s, true);
	}
	static void SRM_PLUGIN_CALL Tooltip(void* ctx, const char* text) { CContext* c = Ui(ctx); if (c && text && *text) c->RequestTooltip(text); }

	static void SRM_PLUGIN_CALL Seek(void* ctx, int64_t file_us)
	{
		SEdPanelIn* in = Of(ctx).m_in;
		if (in) in->out.push_back(EdCmd(CMD_SEEK, 0, in->m.DemoOfFile(file_us < 0 ? 0 : file_us)));
	}
	static void SRM_PLUGIN_CALL Toast(void* ctx, const char* text, int error)
	{
		CEdPlugin& p = Of(ctx);
		if ((!p.m_in && !p.m_opening) || !text || !*text) return;
		SEdMessage message;
		message.text.assign(text, strnlen(text, 256));
		message.kind = error ? 1 : 0;
		p.m_messages.push_back(message);
	}
	static void SRM_PLUGIN_CALL Log(void* ctx, const char* text)
	{
		CEdPlugin& p = Of(ctx);
		if ((p.m_in || p.m_opening) && p.m_system.log) p.m_system.log(Str(text));
	}
	static void SRM_PLUGIN_CALL Copy(void* ctx, const char* text)
	{
		CEdPlugin& p = Of(ctx);
		if (p.m_in && p.m_system.copy) p.m_system.copy(Str(text));
	}
};

// ---------------------------------------------------------------------------------------------

CEdPlugin::CEdPlugin() : m_panel(0), m_self(0), m_paused(false), m_host(), m_system(), m_in(0), m_opening(false) {}

bool CEdPlugin::Open(const SrmPluginPanel* panel, const SrmPluginDemo& demo, const SEdPluginSystem& system)
{
	Close();
	if (!panel || panel->version != SRM_PLUGIN_VERSION || panel->size < sizeof(SrmPluginPanel) || !panel->open || !panel->frame || !panel->pause || !panel->close) return false;
	m_panel = panel;
	m_system = system;
	m_title = panel->title && *panel->title ? std::string(panel->title, strnlen(panel->title, 48)) : "Plug-in";
	SrmPluginHost& h = m_host;
	h.size = sizeof(h); h.version = SRM_PLUGIN_VERSION; h.ctx = this;
	h.rect = SCalls::Rect; h.round_rect = SCalls::RoundRect; h.line = SCalls::Line; h.text = SCalls::Text;
	h.text_width = SCalls::TextWidth; h.line_height = SCalls::LineHeight; h.push_clip = SCalls::PushClip; h.pop_clip = SCalls::PopClip;
	h.button = SCalls::Button; h.tabs = SCalls::Tabs; h.row = SCalls::Row; h.begin_scroll = SCalls::BeginScroll; h.end_scroll = SCalls::EndScroll;
	h.text_field = SCalls::TextField; h.text_area = SCalls::TextArea; h.tooltip = SCalls::Tooltip;
	h.seek = SCalls::Seek; h.toast = SCalls::Toast; h.log = SCalls::Log; h.copy = SCalls::Copy;
	m_opening = true;
	{
		SEdFpuKeep keep;
		m_self = panel->open(&m_host, &demo);
	}
	m_opening = false;
	return true;
}

void CEdPlugin::Close()
{
	if (m_self)
	{
		SEdFpuKeep keep;
		m_panel->close(m_self);
	}
	m_panel = 0; m_self = 0;
	m_paused = false;
	m_title.clear();
	m_areas.clear();
	m_messages.clear();
}

void CEdPlugin::Pause(bool on)
{
	if (!m_self || m_paused == on) return;
	m_paused = on;
	SEdFpuKeep keep;
	m_panel->pause(m_self, on ? 1 : 0);
}

void CEdPlugin::TakeMessages(std::vector<SEdMessage>& to)
{
	to.insert(to.end(), m_messages.begin(), m_messages.end());
	m_messages.clear();
}

void CEdPlugin::Panel(SEdPanelIn& f, const SRect& r)
{
	if (!m_panel || Width(r) <= 0 || Height(r) <= 0) return;
	CContext& c = f.ui;
	CDrawList& d = c.Draw();
	ui::Panel(c, r);
	c.PushId("plug-in");
	const float pad = c.Px(14), head_h = std::max(c.Px(28), TextRowHeight(c, eFontTitle)), gap = c.Px(8);
	const SRect inner = Inset(r, pad);
	// The title; at the right the width and the close button.
	const SRect close = MakeRect(inner.x1 - head_h, inner.y0, head_h, head_h);
	if (IconButton(c, close, eIconClose, "Close (F8)", kTextDim)) f.out.push_back(EdCmd(CMD_PLUGIN));
	const float wide_w = Snap(std::max(d.TextWidth(eFontSmall, "Wide"), d.TextWidth(eFontSmall, "Narrow")) + c.Px(kPadX) * 2);
	const SRect wide = MakeRect(close.x0 - gap - wide_w, inner.y0, wide_w, head_h);
	if (ui::Button(c, wide, f.s.plugin_wide ? "Narrow" : "Wide")) f.out.push_back(EdCmd(CMD_PLUGIN, 1));
	Label(c, MakeRect(inner.x0, inner.y0, wide.x0 - gap - inner.x0, head_h), eFontTitle, kText, m_title.c_str());
	const SRect body = { inner.x0, inner.y0 + head_h + c.Px(10), inner.x1, inner.y1 };
	if (Height(body) <= 0) { c.PopId(); return; }
	if (!m_self)
	{
		const float line = Snap(d.LineHeight(eFontBody) + c.Px(6));
		Label(c, MakeRect(body.x0, body.y0, Width(body), line), eFontBody, kWarning, "This demo cannot be shown here.");
		Label(c, MakeRect(body.x0, body.y0 + line, Width(body), line), eFontSmall, kTextDim, "The plug-in refused it; the log may say why.");
		c.PopId();
		return;
	}
	SEdInfo info = {};
	f.m.Info(info);
	SrmPluginFrame frame = {};
	frame.size = sizeof(frame);
	frame.panel.x0 = body.x0; frame.panel.y0 = body.y0; frame.panel.x1 = body.x1; frame.panel.y1 = body.y1;
	frame.scale = c.Scale();
	frame.real_time = c.Input().time;
	frame.file_us = f.m.FileOfDemo(f.s.play.t_us);
	frame.length_us = f.m.FileOfDemo(info.length_us);
	frame.mouse_x = c.Input().mouse_x; frame.mouse_y = c.Input().mouse_y;
	frame.mouse_in_panel = !c.Disabled() && c.PointerIn(body) ? 1 : 0;
	SCalls::ClipIn(c, body);
	m_open.clear();
	// Under a page the wheel is the page's, which is drawn later: the areas of the plug-in take it for used.
	const bool wheel_used = c.Toolkit().wheel_used;
	if (c.Disabled()) c.Toolkit().wheel_used = true;
	c.PushId("own");                                             // the ids of the plug-in are not those of the title above
	m_in = &f;
	{
		SEdFpuKeep keep;
		m_panel->frame(m_self, &m_host, &frame);
	}
	while (!m_open.empty()) { if (m_open.back() == 's') ui::EndScroll(c); else SCalls::ClipOut(c); m_open.pop_back(); }
	m_in = 0;
	c.PopId();
	if (c.Disabled()) c.Toolkit().wheel_used = wheel_used;
	SCalls::ClipOut(c);
	c.PopId();
}

}}
