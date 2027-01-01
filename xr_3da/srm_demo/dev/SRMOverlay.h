#pragma once

// The engine side of the overlays that the live game and the demo player draw alike
// (design 6.6 with D6): the console variables, the font, the
// splits of this game's timer.ltx, and the adaptor that lets SrmOverlayLayout.h draw with a CGameFont.
// Main thread only.

#include "../overlay/SrmOverlayTypes.h"
#include "../overlay/SrmListFont.h"
#include "../../GameFont.h"

extern ENGINE_API Fvector2 g_current_font_scale;

// The console variables of one overlay, read as the live overlay reads them: the live overlays call these too.
ENGINE_API void SRMOverlayTimerLook(srmd::STimerLook& out);
ENGINE_API void SRMOverlaySpeedLook(srmd::SSpeedLook& out);
ENGINE_API void SRMOverlayPositionLook(srmd::SPositionLook& out);
ENGINE_API void SRMOverlayLooks(srmd::STimerLook& timer, srmd::SSpeedLook& speed, srmd::SPositionLook& position);

// The config section of the panel's font (srm_timer_font).
ENGINE_API LPCSTR SRMOverlayTimerFontSection();

// The font that the live overlay (timer, or speedometer and position) draws with, in a picture recorded_width wide:
// its glyph table, texture name and height in pixels. It makes a font of its own and never reads the current one of the
// game. Inside a scene. False: no font.
ENGINE_API bool SRMOverlayFont(u32 recorded_width, bool timer, float table[srmd::kFontTableFloats], char texture[128],
	float& height_px);

// The same for the HUD's font (graffiti19, CFontManager::GetFontTexName), which the crosshair's texts are drawn with.
ENGINE_API bool SRMOverlayHudFont(u32 recorded_width, float table[srmd::kFontTableFloats], char texture[128],
	float& height_px);

// Category and splits of this game's timer.ltx, at most what STimerTable holds.
ENGINE_API void SRMOverlayTable(srmd::STimerTable& out);

// The font F of SrmOverlayLayout.h over the engine's font and its global scale.
class COverlayGameFont
{
public:
	explicit COverlayGameFont(CGameFont& font) : m_font(font) {}

	float DeviceHeight() const { return float(Device.dwHeight); }
	float GetHeight() { return m_font.GetHeight(); }
	float CurrentHeight() { return m_font.CurrentHeight_(); }
	void SetHeight(float h) { m_font.SetHeight(h); }
	void SetHeightI(float h) { m_font.SetHeightI(h); }
	void SetInterval(float x, float y) { m_font.SetInterval(x, y); }
	srmd::SFontScale Scale() const { const srmd::SFontScale s = { g_current_font_scale.x, g_current_font_scale.y }; return s; }
	void SetScale(float x, float y) { g_current_font_scale.set(x, y); }
	void SetColor(u32 argb) { m_font.SetColor(argb); }
	void SetAlign(int align) { m_font.SetAligment(CGameFont::EAligment(align)); }
	float SizeOf(const char* s) { return m_font.SizeOf_(s); }
	float SizeOf(char c) { return m_font.SizeOf_(c); }
	// Never the text as the format: the category of a timer.ltx may hold '%'.
	void Out(float x, float y, const char* text) { m_font.Out(x, y, "%s", text); }
	void Flush() { m_font.OnRender(); }

private:
	CGameFont& m_font;
};
