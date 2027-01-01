#pragma once

// Builds the one texture of the demo editor's interface: the glyphs of the four fonts, the icons
// and a block of white texels. Glyphs come from a glyph source (GDI in the game and in the preview
// tool, a fake in unit tests); icons are drawn by code. Definitions are in SrmUiAtlas.inl.

#include <vector>
#include "SrmUiDraw.h"

namespace srmui { namespace ui {

// The picture of one glyph: width by height bytes of coverage (0 to 255), row by row from the top.
// Its top-left corner is at (pen x + x_offset, top of the line + y_offset); the pen then moves by
// advance. All in pixels. A blank has no picture (width and height 0) and only an advance.
struct SGlyphBitmap { int width, height, x_offset, y_offset, advance; std::vector<unsigned char> coverage; };
struct IGlyphSource { virtual bool Metrics(int pixel_size, int& ascent, int& descent, int& line_height) = 0;
                      virtual bool Rasterize(int pixel_size, unsigned char cp1251, SGlyphBitmap& out) = 0;
                      virtual ~IGlyphSource() {} };
// A code the source cannot rasterise becomes a glyph without picture and advance. The result is
// FALSE when the source has no metrics for a size, an icon's path cannot be read to its end, or
// the pictures do not fit into 4096 by 4096.
bool BuildAtlas(float scale, IGlyphSource& glyphs, SAtlas& out);        // fonts at max(round(size * scale), kMinFontPxBy[font]), digits of one width, icons at round(24 * scale), one white texel block

}}
