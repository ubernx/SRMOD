#pragma once

// The font F of SrmOverlayLayout.h over a glyph table: what CGameFont would draw goes into a 2D list
// (design 6.4 and D17), which the player draws like a recorded
// one. Texts are queued by Out and become commands at Flush, with the scale and interval in force then, as
// CGameFont::OnRender does; left-aligned texts that continue each other on a line are joined as C2DListBuilder::Text
// joins them.
//
// Pure: standard library only, nothing throws, nothing allocates.

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "../dev/SrmDraw2DExpand.h"
#include "SrmOverlayTypes.h"

// The engine marks parts of the CRT as deprecated (C4995) in the files that include these headers.
#pragma warning(push)
#pragma warning(disable: 4995)

// The live game compiles these as fp:precise and xrGame as fp:fast: without this a text can land a pixel off.
#pragma float_control(precise, on, push)

namespace srmd {

enum
{
	kLiveIds = kMaxDictId + 1,		// font id kLiveIds + overlay; texture ids of the player from kLiveIds + 16
	kLiveOverlays = 4				// 0 timer, 1 speedometer, 2 position, 3 crosshair distance
};

// The list that the live overlays of one picture go into. About 350 KiB: keep it in the object that owns it.
struct SLiveList
{
	enum { kMaxCmd = 512, kMaxPending = 2048, kPendingBytes = 8192, kText = 127 };

	uint16_t width, height;
	uint32_t count, cut;			// commands; texts left out for want of room
	S2DCmd cmd[kMaxCmd];
	S2DVertex vtx[kMaxCmd];			// one per command: the pen position
	float table[kLiveOverlays][kFontTableFloats];

	struct SPending { float x, y, height; uint32_t colour, align, at, len; };
	SPending pending[kMaxPending];
	char bytes[kPendingBytes];
	uint32_t pending_count, byte_count;

	SLiveList() { Clear(0, 0); }

	// A new picture of width x height recorded pixels. The tables are set by CListFont::Begin.
	void Clear(uint16_t w, uint16_t h)
	{
		width = w;
		height = h;
		count = cut = pending_count = byte_count = 0;
		memset(table, 0, sizeof(table));
	}

	// The list as Draw2DExpand takes it; valid until the list changes.
	S2DList List() const
	{
		S2DList l = { width, height, 0, count, cmd, vtx, count };
		return l;
	}

	// The glyph table of overlay n with the interval of its flush; NULL: no such overlay or not begun.
	const float* Table(uint32_t n) const { return n < kLiveOverlays && table[n][kFontCount] > 0 ? table[n] : NULL; }
};

class CListFont
{
public:
	explicit CListFont(SLiveList& list)
		: m_list(list), m_overlay(0), m_group(0), m_texture(0), m_device(0), m_height(0), m_colour(0xFFFFFFFFu),
		  m_align(0), m_join(~0u), m_join_end(0)
	{
		m_interval.x = m_interval.y = m_scale.x = m_scale.y = 1.f;
	}

	// One overlay: its group in the list, its glyph table (kFontTableFloats), the id of the texture and the height of
	// the font as the live game holds it (CGameFont::GetHeight). The state of the font starts anew.
	void Begin(uint32_t overlay, uint8_t group, const float* table, uint32_t texture, float height)
	{
		m_overlay = overlay < kLiveOverlays ? overlay : 0;
		m_group = group;
		m_texture = texture;
		memcpy(m_list.table[m_overlay], table, sizeof(m_list.table[m_overlay]));
		m_device = float(m_list.height);
		m_height = height;
		m_interval.x = table[kFontIntervalX];
		m_interval.y = 1.f;
		m_scale.x = m_scale.y = 1.f;
		m_colour = 0xFFFFFFFFu;
		m_align = 0;
		m_join = ~0u;
		m_list.pending_count = m_list.byte_count = 0;
	}

	float DeviceHeight() const { return m_device; }
	float GetHeight() const { return m_height; }
	float CurrentHeight() const { return m_height * m_interval.y; }
	void SetHeight(float h) { m_height = h; }
	void SetHeightI(float h) { m_height = h * m_device; }
	void SetInterval(float x, float y) { m_interval.x = x; m_interval.y = y; }
	SFontScale Scale() const { return m_scale; }
	void SetScale(float x, float y) { m_scale.x = x; m_scale.y = y; }
	void SetColor(uint32_t argb) { m_colour = argb; }
	void SetAlign(int align) { m_align = uint32_t(align); }

	float SizeOf(char c) const { return Width(uint8_t(c)) * m_interval.x; }
	float SizeOf(const char* s) const
	{
		float x = 0;
		for (; s && *s; ++s)
			x += Width(uint8_t(*s));
		return x * m_interval.x;
	}

	// As CGameFont::Out with "%s": an empty text is not queued and a text is cut at 127 bytes.
	void Out(float x, float y, const char* text)
	{
		if (!text || !*text)
			return;
		uint32_t len = 0;
		while (len < SLiveList::kText && text[len])
			++len;
		if (m_list.pending_count >= SLiveList::kMaxPending || len > SLiveList::kPendingBytes - m_list.byte_count) {
			++m_list.cut;
			return;
		}
		SLiveList::SPending& p = m_list.pending[m_list.pending_count++];
		p.x = x;
		p.y = y;
		p.height = m_height;
		p.colour = m_colour;
		p.align = m_align;
		p.at = m_list.byte_count;
		p.len = len;
		memcpy(m_list.bytes + m_list.byte_count, text, len);
		m_list.byte_count += len;
	}

	void Flush()
	{
		m_list.table[m_overlay][kFontIntervalX] = m_interval.x;
		for (uint32_t i = 0; i < m_list.pending_count; ++i)
			Command(m_list.pending[i]);
		m_list.pending_count = m_list.byte_count = 0;
	}

private:
	float Width(uint8_t c) const
	{
		const float* t = m_list.table[m_overlay];
		return float(c) < t[kFontCount] ? t[kFontTableHead + 3 * c + 2] : 0.f;
	}

	void Command(const SLiveList::SPending& p)
	{
		const char* text = m_list.bytes + p.at;
		float width = 0;
		for (uint32_t i = 0; i < p.len; ++i)
			width += Width(uint8_t(text[i]));
		const float end = p.x + width * m_interval.x * m_scale.x;

		if (m_join != ~0u) {
			S2DCmd& j = m_list.cmd[m_join];
			const uint32_t have = uint32_t(strlen(j.text));
			if (have + p.len <= SLiveList::kText && p.align == 0 && j.colour == p.colour && j.text_height == p.height &&
				j.text_scale == m_scale.x && m_list.vtx[m_join].y == p.y && fabsf(p.x - m_join_end) <= 0.05f) {
				memcpy(j.text + have, text, p.len);
				j.text[have + p.len] = 0;
				m_join_end = end;
				return;
			}
		}
		if (m_list.count >= SLiveList::kMaxCmd) {
			++m_list.cut;
			return;
		}
		const uint32_t n = m_list.count++;
		S2DCmd& c = m_list.cmd[n];
		memset(&c, 0, sizeof(c));
		c.prim = 3;				// PRIM_TEXT
		c.group = m_group;
		c.blender = 3;			// B2D_FONT
		c.align = uint8_t(p.align);
		c.texture = m_texture;
		c.font = kLiveIds + m_overlay;
		c.colour = p.colour;
		c.first_vertex = n;
		c.vertex_count = 1;
		c.text_height = p.height;
		c.text_scale = m_scale.x;
		memcpy(c.text, text, p.len);
		S2DVertex& v = m_list.vtx[n];
		v.x = p.x;
		v.y = p.y;
		v.u = v.v = 0;
		v.colour = p.colour;
		// Centred and right-aligned texts move by their own width: a next one cannot continue them.
		m_join = p.align == 0 ? n : ~0u;
		m_join_end = end;
	}

	SLiveList& m_list;
	uint32_t m_overlay;
	uint8_t m_group;
	uint32_t m_texture;
	float m_device, m_height;
	SFontScale m_interval, m_scale;
	uint32_t m_colour, m_align;
	uint32_t m_join;
	float m_join_end;
};

}	// namespace srmd

#pragma float_control(pop)
#pragma warning(pop)
