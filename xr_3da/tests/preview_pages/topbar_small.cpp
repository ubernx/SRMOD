// Preview page "topbar_small": the scene of topbar_outline at the game's draw scale (height / 1080
// times the interface scale). At 1920 by 1080 the interface scale is 2 and the main menu is open (it
// lists what the top bar left out first); at other sizes (run at 800 by 600) the interface scale is 1.
#define _CRT_SECURE_NO_WARNINGS
#include "panels_common.h"
#include "ui/TasUiGdiFont.h"

using namespace tased::ui;

TAS_PREVIEW_PAGE(topbar_small)
{
	static SAtlas atlas;
	const bool large = c.height == 1080;
	const float scale = DrawScale((float)c.height, large ? 2.f : 1.f);
	IGlyphSource* glyphs = CreateGdiGlyphSource(L"Segoe UI Semibold", L"Tahoma");
	if (!glyphs || !BuildAtlas(scale, *glyphs, atlas)) { if (glyphs) DestroyGlyphSource(glyphs); return; }
	DestroyGlyphSource(glyphs);
	c.atlas = &atlas; c.list.SetAtlas(&atlas); c.scale = scale;
	panels_scene::Render(c, large);
}
