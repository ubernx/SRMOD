// The 2D sink of the srm demo recorder (SRMDraw2D.h; spec C.7.7, D.2 rows 21 to 24, 32, 33, 36, D.3, D.5): the
// object behind g_srm_draw2d, the blender map of hook 32 and the UI2D encoder's registration.
//
// Main thread. The sink runs inside every 2D draw of the game, so it only copies into the list builder
// (SrmDraw2DEnc.cpp): no allocation after the first take, no lock, no ::Random, no change of the floating point
// state, no disk. The list of a presented frame goes to the ring in one push at hook 6; the writer thread makes the
// records of it. Fonts are sent once per epoch, before their first text.

#include "stdafx.h"

#include "../SRMDraw2D.h"
#include "../SRMDemo.h"
#include "../rec/SrmRecorder.h"
#include "SrmDraw2DEnc.h"
#include "../../GameFont.h"
#include "../../SH_Texture.h"

extern ENGINE_API BOOL g_bRendering;

ENGINE_API ISrmDraw2DSink* g_srm_draw2d = NULL;
ENGINE_API u32 g_srm_text_tag = 0;

using namespace srmd;

namespace {

// The font's tables are protected members of CGameFont. A pointer to member formed in a derived class reads them
// from any CGameFont without a change to the engine's header; no object of this type is ever made.
struct SFontAccess : public CGameFont
{
	typedef Fvector TTable[256];
	static TTable CGameFont::* Table() { return &SFontAccess::TCMap; }
	static float CGameFont::* Height() { return &SFontAccess::fHeight; }
	static Fvector2 CGameFont::* Interval() { return &SFontAccess::vInterval; }
	static Ivector2 CGameFont::* TextureSize() { return &SFontAccess::vTS; }

private:
	SFontAccess();
	SFontAccess(const SFontAccess&);
};

LPCSTR NameOf(CTexture* texture)
{
	LPCSTR s = texture ? texture->cName.c_str() : NULL;
	return s ? s : "";
}

u16 Texels(float v)
{
	if (!(v > 0.f))
		return 0;
	return v >= 65535.f ? (u16)65535 : (u16)(v + 0.5f);
}

class CDraw2DSink : public ISrmDraw2DSink, public ISrmRecorderPart
{
public:
	CDraw2DSink(C2DEncoder& encoder)
		: m_ready(false), m_active(false), m_group(16), m_mask(false), m_rec_ui(false), m_rec_console(false), m_font_count(0), m_font_last(0),
		  m_serial(0), m_refused_sent(0)
	{
		RecorderAddPart(this);
		WriterRegister(RT_UI2D, &encoder);
	}

	CBlenderMap blenders;

	// --- ISrmDraw2DSink

	virtual void Group(u32 group)
	{
		m_group = group;
		m_list.Group(group);
		g_srm_text_tag = (group & SRMD_TEXT_GROUP) | (m_mask ? SRMD_TEXT_MASKED : 0);
	}

	virtual void Scissor(const Irect* rect_or_null)
	{
		if (!rect_or_null) {
			m_list.Scissor(NULL);
			return;
		}
		const int32_t r[4] = { rect_or_null->x1, rect_or_null->y1, rect_or_null->x2, rect_or_null->y2 };
		m_list.Scissor(r);
	}

	virtual void TextMask(BOOL on)
	{
		m_mask = on != FALSE;
		m_list.TextMask(m_mask);
		g_srm_text_tag = (m_group & SRMD_TEXT_GROUP) | (m_mask ? SRMD_TEXT_MASKED : 0);
	}

	virtual void TextTag(u32 tag)
	{
		const u32 group = tag & SRMD_TEXT_GROUP;
		m_list.Group(group ? group : m_group);
		m_list.TextMask(tag ? (tag & SRMD_TEXT_MASKED) != 0 : m_mask);
	}

	// Nothing drawn outside a scene is ever seen (LoadTitle draws its overlays again after the present).
	virtual void Quad(const void* shader, CTexture* texture, const Frect& pos, const Frect& uv, u32 colour)
	{
		if (!g_bRendering || m_list.Skipping())
			return;
		SSrm2DVertex a, b;
		a.x = pos.x1;
		a.y = pos.y1;
		a.u = uv.x1;
		a.v = uv.y1;
		a.colour = colour;
		b.x = pos.x2;
		b.y = pos.y2;
		b.u = uv.x2;
		b.v = uv.y2;
		b.colour = colour;
		m_list.Quad(blenders.Get(shader), Texture(texture), a, b, colour);
	}

	virtual void QuadRot(const void* shader, CTexture* texture, const SSrm2DVertex corner[4])
	{
		if (!g_bRendering || m_list.Skipping() || !corner)
			return;
		m_list.QuadRot(blenders.Get(shader), Texture(texture), corner);
	}

	virtual void Text(CGameFont* font, CTexture* texture, float x, float y, float height, float scale, u32 colour,
	                  u32 align, LPCSTR text)
	{
		if (!g_bRendering || m_list.Skipping() || !font || !text || !text[0])
			return;
		const u32 serial = Font(font, texture);
		if (!serial) {
			m_list.Cut(1);
			return;
		}
		const Fvector* table = font->*SFontAccess::Table();
		m_list.Text(serial, Texture(texture), x, y, height, scale, colour, align, text, &table[0].x,
		            (font->*SFontAccess::Interval()).x);
	}

	virtual void Tris(const void* shader, CTexture* texture, const SSrm2DVertex* v, u32 count)
	{
		if (!g_bRendering || m_list.Skipping())
			return;
		m_list.Tris(blenders.Get(shader), Texture(texture), v, count);
	}

	virtual void Lines(const void* shader, const SSrm2DVertex* v, u32 count)
	{
		if (!g_bRendering || m_list.Skipping())
			return;
		m_list.Lines(blenders.Get(shader), v, count);
	}

	virtual void Video(CTexture* texture, u32 time_ms)
	{
		if (!g_bRendering || m_list.Skipping())
			return;
		m_list.Video(Texture(texture), time_ms);
	}

	// --- ISrmRecorderPart

	virtual void TakeStart()
	{
		// The first list starts with the next frame: this one may be half drawn already.
		m_ready = m_list.Init();
		m_active = false;
		g_srm_draw2d = NULL;
		m_rate.Reset();
		m_font_count = m_font_last = m_serial = 0;
		m_rec_ui = g_srm_rec.rec_ui != 0;
		m_rec_console = g_srm_rec.rec_console != 0;
		m_refused_sent = 0;
		Fresh(m_rec_console);
	}

	virtual void TakeEnd()
	{
		m_active = false;
		g_srm_draw2d = NULL;
		g_srm_text_tag = 0;
	}

	virtual void FrameMove() {}

	void CaptureNextPresentation()
	{
		// Present already prepared the list, even if the rate gate skipped this frame.
		// Leave the rate gate's schedule intact for subsequent frames.
		if (!m_ready || !m_rec_ui || m_active)
			return;
		m_active = true;
		g_srm_draw2d = this;
	}

	virtual void Present(u32 kind)
	{
		if (m_active) {
			// Shaders the full blender map refused draw as "other": the list carries their count to NOTE 1. The
			// count is process-wide, so the first list of a take also names those refused before it.
			u32 refused = blenders.Refused() - m_refused_sent;
			if (refused > 0xFFFFu)
				refused = 0xFFFFu;
			m_list.Refused(refused);
			u32 size = 0;
			const u8* p = m_list.Finish((u16)(Device.dwWidth < 65535 ? Device.dwWidth : 65535),
			                            (u16)(Device.dwHeight < 65535 ? Device.dwHeight : 65535), (u8)kind, size);
			// A refused push is counted by the ring; the encoder holds the list before it, so the next one fits.
			if (p && RingPush(UF_LIST, RingStamp(), p, size))
				m_refused_sent += refused;
		}
		// The streams of the take are those of its HEAD tag 12: the two switches hold from TakeStart on.
		m_active = m_ready && m_rec_ui && m_rate.Next(RingStamp(), CPU::qpc_freq, g_srm_rec.ui_hz);
		Fresh(m_rec_console);
		g_srm_draw2d = m_active ? this : NULL;
	}

	virtual void EpochStart()
	{
		// Fonts are made again by a load, and a new one may get the address of an old one.
		m_font_count = m_font_last = 0;
	}

private:
	// The list of the next frame: group 16, no mask. A text written from here on without a Group call of its own takes the
	// group that is in force at its flush.
	void Fresh(bool console)
	{
		m_list.Begin(console);
		m_group = 16;
		m_mask = false;
		g_srm_text_tag = 0;
	}

	struct SSeen { const CGameFont* font; u32 serial; };

	u16 Texture(CTexture* texture) { return texture ? m_list.Texture(texture, NameOf(texture)) : 0; }

	// The serial of a font in this take; the first time in an epoch its table goes to the ring. 0: the push was
	// refused, try again at its next text.
	u32 Font(CGameFont* font, CTexture* texture)
	{
		if (m_font_last < m_font_count && m_seen[m_font_last].font == font)
			return m_seen[m_font_last].serial;
		for (u32 i = 0; i < m_font_count; ++i)
			if (m_seen[i].font == font) {
				m_font_last = i;
				return m_seen[i].serial;
			}
		SFact2DFont f = SFact2DFont();
		f.serial = m_serial + 1;
		const Ivector2& size = font->*SFontAccess::TextureSize();
		f.texture_width = (u16)(size.x > 0 && size.x < 65536 ? size.x : 0);
		f.texture_height = (u16)(size.y > 0 && size.y < 65536 ? size.y : 0);
		f.line_height = font->*SFontAccess::Height();
		f.interval_x = (font->*SFontAccess::Interval()).x;
		f.interval_y = (font->*SFontAccess::Interval()).y;
		f.count = kMaxGlyphs;
		const Fvector* table = font->*SFontAccess::Table();
		for (int i = 0; i < kMaxGlyphs; ++i) {
			f.glyph[i].u0 = Texels(table[i].x);
			f.glyph[i].v0 = Texels(table[i].y);
			f.glyph[i].w = Texels(table[i].z);
		}
		// The font is known by the name of its texture; the encoder tells fonts with other tables apart.
		LPCSTR name = NameOf(texture);
		if (!name[0])
			name = "font";
		char names[2 * 128];
		const u32 len = (u32)strnlen(name, 127);
		memcpy(names, name, len);
		memcpy(names + len, name, len);
		f.name_len = f.texture_len = (u16)len;
		if (!RingPush(UF_FONT, RingStamp(), &f, sizeof(f), names, 2 * len))
			return 0;
		++m_serial;
		const u32 slot = m_font_count < (u32)k2DFonts ? m_font_count++ : m_serial % (u32)k2DFonts;
		m_seen[slot].font = font;
		m_seen[slot].serial = m_serial;
		m_font_last = slot;
		return m_serial;
	}

	C2DListBuilder m_list;
	C2DRate m_rate;
	bool m_ready, m_active;
	u32 m_group;					// in force, as the game set it
	bool m_mask;
	bool m_rec_ui, m_rec_console;	// latched at TakeStart
	SSeen m_seen[k2DFonts];
	u32 m_font_count, m_font_last, m_serial;
	u32 m_refused_sent;				// of blenders.Refused(), in lists of this take
};

// Writer thread.
C2DEncoder s_encoder;
CDraw2DSink s_sink(s_encoder);

}	// namespace

void SRMDemoCaptureNextUI2DPresentation()
{
	s_sink.CaptureNextPresentation();
}

// Hook 32: every shader that the resource manager hands out. Also before the first take, so that the shaders made at
// start-up (cursor, console) are known.
void SRMDemoOnShaderCreate(const void* shader, LPCSTR blender)
{
	s_sink.blenders.Set(shader, blender);
}
