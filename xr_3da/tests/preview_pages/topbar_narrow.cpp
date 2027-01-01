// Preview page "topbar_narrow": the scene of topbar_outline at an interface scale of 1.5, so that the
// top bar has to give way (run at 1024 by 768 and at 1280 by 720): the little text, the name, the
// chips' reasons, Snap and Camera as icons, the seconds, Stop and Loop in the menu, the speed number.
#define _CRT_SECURE_NO_WARNINGS
#include "panels_common.h"
#include "ui/TasUiGdiFont.h"

using namespace tased::ui;

TAS_PREVIEW_PAGE(topbar_narrow)
{
	static SAtlas atlas;
	IGlyphSource* glyphs = CreateGdiGlyphSource(L"Segoe UI Semibold", L"Tahoma");
	if (!glyphs || !BuildAtlas(1.5f, *glyphs, atlas)) { if (glyphs) DestroyGlyphSource(glyphs); return; }
	DestroyGlyphSource(glyphs);
	c.atlas = &atlas; c.list.SetAtlas(&atlas); c.scale = 1.5f;
	panels_scene::Render(c, false);
}
