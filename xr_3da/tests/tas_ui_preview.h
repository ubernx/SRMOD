#pragma once

// Shared by the preview tool's main (tas_ui_preview.cpp) and its pages (preview_pages/*.cpp): the
// canvas a page draws into, the registry of pages, the stand-in for the world behind the glass,
// and small pieces that several pages draw. Only declarations of the front end are included here;
// the tool's main compiles the .inl files.
//
// A page is a file preview_pages/<name>.cpp:
//
//   #include "../tas_ui_preview.h"
//   TAS_PREVIEW_PAGE(name)
//   {
//       c.list.Rect(...);          // c is the SCanvas
//   }

#include <math.h>
#include <vector>
#include "ui/TasUiDraw.h"
#include "ui/TasUiAtlas.h"

namespace tas_preview {

using namespace tased::ui;

// What a page draws into. Lengths of the reference screen (1080 high) become device pixels through P.
struct SCanvas
{
	int width, height;
	float scale;                        // height / 1080
	const SAtlas* atlas;
	CDrawList list;
	std::vector<unsigned> pixels;       // a page may fill the picture itself; then width and height are its own
	unsigned background;

	float P(float reference) const { return Snap(reference * scale); }                         // a position or a size
	float W(float reference) const { float w = reference * scale; return w < 1 ? 1 : w; }      // the weight of a line
	SRect Box(float x, float y, float w, float h) const { SRect r = { P(x), P(y), P(x + w), P(y + h) }; return r; }
};

// The registry: TAS_PREVIEW_PAGE(name) defines the page function and registers it under its name
// before main runs.
typedef void (*PPageFunction)(SCanvas&);
bool RegisterPage(const char* name, PPageFunction draw);         // defined in tas_ui_preview.cpp

// Stand-ins for the game world behind the glass: an overcast sky and the ground.
const Color kBackdropSky = 0xFF7F8FA0, kBackdropGround = 0xFF565E4C, kBackdropNone = 0xFF000000;
const float kBackdropHorizon = 992;

// ---------------------------------------------------------------------------------------------
// Pieces that several parts of the page use
// ---------------------------------------------------------------------------------------------
inline void Glass(SCanvas& c, const SRect& r)          // a panel of spec 11.2: shadow, fill, inner line
{
	c.list.Shadow(r, c.P(kRadiusPanel), c.P(kShadowSize), kShadow);
	c.list.RoundRect(r, c.P(kRadiusPanel), kPanelFill);
	c.list.RoundRectLine(r, c.P(kRadiusPanel), 1, kPanelLine);
}

inline float Caption(SCanvas& c, float x, float y, const char* text)    // small, dim, letter-spaced; returns the x after it
{
	for (const char* p = text; *p; ++p) x = c.list.Text(eFontSmall, x, y, kTextDim, p, p + 1) + c.P(1);
	return x;
}

inline void CaptionOnWorld(SCanvas& c, float x, float y, const char* text)       // a caption on a dark tag, readable over the backdrop
{
	float w = 0;
	for (const char* p = text; *p; ++p) w += c.list.TextWidth(eFontSmall, p, p + 1) + c.P(1);
	SRect tag = { x, y, x + w + c.P(24), y + c.P(24) };
	c.list.RoundRect(tag, Height(tag) * 0.5f, kPanelFill);
	Caption(c, x + c.P(12), y + floorf((Height(tag) - c.list.LineHeight(eFontSmall)) * 0.5f), text);
}

inline void Pill(SCanvas& c, const SRect& r, Color fill, Color text_color, const char* text, EFont font = eFontSmall)
{
	c.list.RoundRect(r, Height(r) * 0.5f, fill);
	c.list.TextIn(font, r, 0, 0, text_color, text);
}

inline void Field(SCanvas& c, const SRect& r)          // the box of a number or text field
{
	c.list.RoundRect(r, c.P(kRadiusField), kFieldFill);
	c.list.RoundRectLine(r, c.P(kRadiusField), 1, kFieldLine);
}

// Text of any font on a common base line; returns the x after it.
inline float OnBaseline(SCanvas& c, EFont font, float x, float baseline, Color color, const char* text)
{
	return c.list.Text(font, x, baseline - c.atlas->font[font].ascent, color, text);
}

inline void NodeDisc(SCanvas& c, float x, float y, Color ring, const char* number, bool selected)
{
	if (selected) c.list.Ring(x, y, c.P(20), c.W(3), WithAlpha(kAccent, 0.45f));
	c.list.Circle(x, y, c.P(13), kOnAccent);
	c.list.Ring(x, y, c.P(13), c.W(3), ring);
	float r = c.P(13);
	SRect box = { x - r, y - r, x + r, y + r };
	c.list.TextIn(eFontSmall, box, 0, 0, kText, number);
}

// A row of the outline panel: category dot, index, title over a detail line, tick.
inline void OutlineRow(SCanvas& c, const SRect& r, Color dot, const char* index, const char* title, const char* detail, const char* tick, bool selected)
{
	CDrawList& d = c.list;
	const Color side = selected ? kAccentText : kTextDim;
	if (selected) d.RoundRect(r, c.P(kRadiusField), WithAlpha(kAccent, 0.16f));
	const float mid = (r.y0 + r.y1) * 0.5f;
	d.Circle(r.x0 + c.P(13), mid, c.P(5), dot);
	SRect index_box = { r.x0 + c.P(28), r.y0, r.x0 + c.P(46), r.y1 };
	d.TextIn(eFontSmall, index_box, -1, 0, side, index);
	SRect tick_box = { r.x1 - c.P(52), r.y0, r.x1 - c.P(8), r.y1 };
	d.TextIn(eFontSmall, tick_box, 1, 0, side, tick);
	// The title and its detail end where the tick's column begins, however long they are.
	SRect text = { r.x0 + c.P(56), r.y0, tick_box.x0 - c.P(8), r.y1 };
	d.PushClip(text);
	const float title_h = d.LineHeight(eFontBody), detail_h = (detail && *detail) ? d.LineHeight(eFontSmall) : 0;
	const float top = floorf(mid - (title_h + detail_h) * 0.5f);
	d.Text(eFontBody, text.x0, top, kText, title);
	if (detail_h > 0) d.Text(eFontSmall, text.x0, top + title_h, side, detail);
	d.PopClip();
}

}   // namespace tas_preview

#define TAS_PREVIEW_PAGE(name) \
	static void PreviewPage_##name(tas_preview::SCanvas& c); \
	static const bool g_preview_page_registered_##name = tas_preview::RegisterPage(#name, PreviewPage_##name); \
	static void PreviewPage_##name(tas_preview::SCanvas& c)
