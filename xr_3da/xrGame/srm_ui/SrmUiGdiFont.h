#pragma once

// The glyph source of the game and of the preview tool: Windows GDI rasterises the glyphs of an
// installed font. Definitions are in SrmUiGdiFont.inl, the only front-end file that includes
// <windows.h>.

#include "SrmUiAtlas.h"

namespace srmui { namespace ui {

// Uses the face when it is installed, otherwise the fallback, otherwise whatever GDI offers for
// the fallback's name. NULL when GDI gives no device context. Codes are Windows-1251.
IGlyphSource* CreateGdiGlyphSource(const wchar_t* face /* L"Segoe UI Semibold" */, const wchar_t* fallback /* L"Tahoma" */);   // grey-scale antialiasing, never ClearType
void DestroyGlyphSource(IGlyphSource* source);

}}
