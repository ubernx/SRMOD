// The atlas of the preview tool (Segoe UI Semibold, or Tahoma, through GDI) at a draw scale, for
// the standalone tests; 0 when GDI gives none, and a test then uses the fake atlas. Included after
// ui/TasUiAtlas.inl and ui/TasUiGdiFont.inl (which brings <windows.h>).
#pragma once
#include <map>

static const tased::ui::SAtlas* RealAtlas(float scale)
{
	using namespace tased::ui;
	static std::map<int, SAtlas> atlases;
	static std::map<int, bool> failed;
	const int key = (int)(scale * 1000 + 0.5f);
	if (atlases.count(key)) return &atlases[key];
	if (failed.count(key)) return 0;
	IGlyphSource* glyphs = CreateGdiGlyphSource(L"Segoe UI Semibold", L"Tahoma");
	SAtlas atlas;
	const bool ok = glyphs && BuildAtlas(scale, *glyphs, atlas);
	if (glyphs) DestroyGlyphSource(glyphs);
	if (!ok) { failed[key] = true; return 0; }
	atlases[key] = atlas;
	return &atlases[key];
}
