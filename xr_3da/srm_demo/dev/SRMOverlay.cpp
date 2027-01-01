// The engine side of the shared overlays; see SRMOverlay.h.

#include "stdafx.h"

#include "SRMOverlay.h"

#include "../../xr_ioconsole.h"
#include "../../SH_Texture.h"

extern ENGINE_API BOOL g_bRendering;
extern void SpeedrunTimerCopyTable(srmd::STimerTable& out);	// SpeedrunTimer.cpp

namespace
{
	BOOL read_console_bool(LPCSTR command, BOOL fallback)
	{
		if (!Console)
			return fallback;

		LPCSTR value = Console->GetString(command);
		if (!value || !*value)
			return fallback;

		if (!xr_strcmp(value, "on") || !xr_strcmp(value, "1") || !xr_strcmp(value, "true"))
			return TRUE;
		if (!xr_strcmp(value, "off") || !xr_strcmp(value, "0") || !xr_strcmp(value, "false"))
			return FALSE;

		return !!atoi(value);
	}

	// The panel takes every value as it is.
	int read_timer_int(LPCSTR command, int fallback)
	{
		if (!Console)
			return fallback;

		int value = fallback;
		int min = 0;
		int max = 0;
		Console->GetInteger(command, value, min, max);
		return value;
	}

	// Speedometer and position have always shown their default place for the value 0: kept.
	int read_speed_int(LPCSTR command, int fallback)
	{
		if (!Console)
			return fallback;

		int value = fallback;
		int min = 0;
		int max = 0;
		return Console->GetInteger(command, value, min, max) ? value : fallback;
	}

	float read_console_float(LPCSTR command, float fallback)
	{
		if (!Console)
			return fallback;

		float value = fallback;
		float min = 0.f;
		float max = 0.f;
		return Console->GetFloat(command, value, min, max);
	}

	u32 read_color(LPCSTR command, int fallback)
	{
		return 0xFF000000 | (u32(read_timer_int(command, fallback)) & 0x00FFFFFF);
	}

	// The tables of a CGameFont are protected members: see SrmDraw2DSink.cpp. No object of this type is ever made.
	struct SFontAccess : public CGameFont
	{
		typedef Fvector TTable[256];
		static TTable CGameFont::* Table() { return &SFontAccess::TCMap; }
		static float CGameFont::* Height() { return &SFontAccess::fHeight; }
		static Fvector2 CGameFont::* Interval() { return &SFontAccess::vInterval; }
		static ref_shader CGameFont::* Shader() { return &SFontAccess::pShader; }

	private:
		SFontAccess();
		SFontAccess(const SFontAccess&);
	};

	// The fonts that were asked for. The font object stays, as the static fonts of the live overlays do: the backend
	// keeps raw pointers to the shader and texture that take_table binds, and the texture stays loaded.
	struct SKeptFont
	{
		CGameFont* font;
		string256 key;
		float table[srmd::kFontTableFloats];
		char texture[128];
		float height;
	};
	enum { kKeptFonts = 8 };
	SKeptFont s_fonts[kKeptFonts];
	u32 s_font_count = 0;

	// x_ray.cpp, _GetFontTexName, for a given width (middle: 1080). HUDManager.cpp has the same rule with 1280.
	LPCSTR font_texture_for_width(LPCSTR section, u32 width, u32 middle)
	{
		static const char* const names[] = { "texture800", "texture", "texture1600" };
		const int def_idx = 1;
		int idx = width <= 800 ? 0 : width <= middle ? 1 : 2;
		while (idx >= 0) {
			if (pSettings->line_exist(section, names[idx]))
				return pSettings->r_string(section, names[idx]);
			--idx;
		}
		return pSettings->r_string(section, names[def_idx]);
	}

	bool take_table(CGameFont& font, SKeptFont& out)
	{
		// The size of the texture is known once it is bound, as in CGameFont::OnRender.
		RCache.set_Shader(font.*SFontAccess::Shader());
		CTexture* texture = RCache.get_ActiveTexture(0);
		if (!texture || !texture->get_Width() || !texture->get_Height())
			return false;
		ZeroMemory(out.table, sizeof(out.table));
		out.table[srmd::kFontTexWidth] = float(texture->get_Width());
		out.table[srmd::kFontTexHeight] = float(texture->get_Height());
		out.table[srmd::kFontLineHeight] = font.*SFontAccess::Height();
		out.table[srmd::kFontIntervalX] = (font.*SFontAccess::Interval()).x;
		out.table[srmd::kFontCount] = 256.f;
		const SFontAccess::TTable& map = font.*SFontAccess::Table();
		for (u32 i = 0; i < 256; ++i) {
			out.table[srmd::kFontTableHead + 3 * i] = map[i].x;
			out.table[srmd::kFontTableHead + 3 * i + 1] = map[i].y;
			out.table[srmd::kFontTableHead + 3 * i + 2] = map[i].z;
		}
		LPCSTR name = texture->cName.c_str();
		strncpy_s(out.texture, sizeof(out.texture), name ? name : "", _TRUNCATE);
		return true;
	}

	void drop_font(CGameFont*& font)
	{
		if (!font)
			return;
		// Unbinds and forgets what is bound (CBackend::Invalidate is private): or a new shader at the address of a freed
		// one is taken for the bound one.
		RCache.OnFrameEnd();
		xr_delete(font);
	}

	// The font of a section, kept. texture_name NULL: the section's own, device independent font.
	bool kept_font(LPCSTR section, LPCSTR texture_name, float table[srmd::kFontTableFloats], char texture[128],
		float& height_px)
	{
		const bool own_section = !texture_name;

		string256 key;
		strconcat(key, section, "|", texture_name ? texture_name : "");
		const SKeptFont* kept = 0;
		for (u32 i = 0; i < s_font_count && !kept; ++i)
			if (!xr_strcmp(s_fonts[i].key, key))
				kept = &s_fonts[i];

		if (!kept) {
			CGameFont* font = 0;
			if (own_section) {
				font = xr_new<CGameFont>(section, u32(CGameFont::fsDeviceIndependent));
			} else {
				font = xr_new<CGameFont>("font", texture_name, u32(0));
				if (pSettings->line_exist(section, "size"))
					font->SetHeight(pSettings->r_float(section, "size"));
				if (pSettings->line_exist(section, "interval"))
					font->SetInterval(pSettings->r_fvector2(section, "interval"));
			}
			SKeptFont& slot = s_fonts[s_font_count < kKeptFonts ? s_font_count : 0];
			drop_font(slot.font);
			slot.key[0] = 0;
			const bool ok = take_table(*font, slot);
			if (ok) {
				slot.font = font;
				strcpy_s(slot.key, key);
				// A device independent size is one of the window, not of the recording: the line height of the table then.
				slot.height = own_section ? slot.table[srmd::kFontLineHeight] : font->GetHeight();
				if (s_font_count < kKeptFonts)
					++s_font_count;
				kept = &slot;
			} else {
				drop_font(font);
				return false;
			}
		}

		CopyMemory(table, kept->table, sizeof(kept->table));
		strcpy_s(texture, 128, kept->texture);
		height_px = kept->height;
		return true;
	}
}

ENGINE_API void SRMOverlayTimerLook(srmd::STimerLook& out)
{
	out.on = !!read_console_bool("srm_timer", TRUE);
	out.real_time = !!read_console_bool("srm_timer_draw_real_time", TRUE);
	out.run_time = !!read_console_bool("srm_timer_draw_run_time", TRUE);
	out.map_time = !!read_console_bool("srm_timer_draw_map_time", TRUE);
	out.splits = !!read_console_bool("srm_timer_draw_splits", TRUE);
	out.splits_absolute = !!read_console_bool("srm_timer_splits_absolute", FALSE);
	out.precision = read_timer_int("srm_timer_precision", 3);
	out.x = read_timer_int("srm_timer_x", 0);
	out.y = read_timer_int("srm_timer_y", 0);
	out.size = read_console_float("srm_timer_size", 1.0f);
	out.heading = read_color("srm_timer_heading_color", 0xFFFFFF);
	out.run_idle = read_color("srm_timer_run_idle_color", 0x006400);
	out.run_active = read_color("srm_timer_run_active_color", 0x39FF14);
	out.map_idle = read_color("srm_timer_map_idle_color", 0x4169E1);
	out.map_active = read_color("srm_timer_map_active_color", 0x00BFFF);
	out.real_idle = read_color("srm_timer_real_idle_color", 0xFFFFFF);
	out.real_active = read_color("srm_timer_real_active_color", 0xFFFFFF);
	out.splits_maps = read_color("srm_timer_splits_maps_color", 0xFFFFFF);
	out.splits_times = read_color("srm_timer_splits_times_color", 0xFFFFFF);
	out.total_label = read_color("srm_timer_total_color", 0xFFD700);
	out.total_time = read_color("srm_timer_total_time_color", 0xFFD700);
}

ENGINE_API void SRMOverlaySpeedLook(srmd::SSpeedLook& out)
{
	out.on = !!read_console_bool("srm_speedometer", FALSE);
	out.labels = !!read_console_bool("srm_speedometer_draw_labels", TRUE);
	out.line[srmd::SL_HORIZONTAL] = !!read_console_bool("srm_speedometer_draw_horizontal", TRUE);
	out.line[srmd::SL_ACCEL] = !!read_console_bool("srm_speedometer_draw_accel", FALSE);
	out.line[srmd::SL_JERK] = !!read_console_bool("srm_speedometer_draw_jerk", FALSE);
	out.line[srmd::SL_VERTICAL] = !!read_console_bool("srm_speedometer_draw_vertical", TRUE);
	out.line[srmd::SL_AVERAGE] = !!read_console_bool("srm_speedometer_draw_average", TRUE);
	out.line[srmd::SL_DISTANCE] = !!read_console_bool("srm_speedometer_draw_distance", TRUE);
	out.line[srmd::SL_MAX] = !!read_console_bool("srm_speedometer_draw_max", FALSE);
	out.line[srmd::SL_JUMP_MAX] = !!read_console_bool("srm_speedometer_draw_jump_max", FALSE);
	out.line[srmd::SL_JUMP_GAP] = !!read_console_bool("srm_speedometer_draw_jump_gap", FALSE);
	out.line[srmd::SL_JUMP_SPEED] = !!read_console_bool("srm_speedometer_draw_jump_speed", FALSE);
	out.x = read_speed_int("srm_speedometer_x", 50);
	out.y = read_speed_int("srm_speedometer_y", 50);
	out.size = read_console_float("srm_speedometer_size", 2.0f);
}

ENGINE_API void SRMOverlayPositionLook(srmd::SPositionLook& out)
{
	out.on = !!read_console_bool("srm_show_position", FALSE);
	out.x = read_speed_int("srm_show_position_x", 50);
	out.y = read_speed_int("srm_show_position_y", 180);
	out.size = read_console_float("srm_show_position_size", 2.0f);
}

ENGINE_API void SRMOverlayLooks(srmd::STimerLook& timer, srmd::SSpeedLook& speed, srmd::SPositionLook& position)
{
	SRMOverlayTimerLook(timer);
	SRMOverlaySpeedLook(speed);
	SRMOverlayPositionLook(position);
}

ENGINE_API LPCSTR SRMOverlayTimerFontSection()
{
	if (!Console)
		return "ui_font_segoe_bold";

	LPCSTR value = Console->GetString("srm_timer_font");
	return (value && *value) ? value : "ui_font_segoe_bold";
}

ENGINE_API bool SRMOverlayFont(u32 recorded_width, bool timer, float table[srmd::kFontTableFloats], char texture[128],
	float& height_px)
{
	if (!pSettings || !g_bRendering)
		return false;

	LPCSTR section = timer ? SRMOverlayTimerFontSection() : "ui_font_segoe_bold";
	const bool own_section = section && *section && pSettings->section_exist(section);
	LPCSTR texture_name = 0;
	if (!own_section) {
		section = "ui_font_graffiti19_russian";	// pApp->pFontSystem (x_ray.cpp)
		if (!pSettings->section_exist(section))
			return false;
		texture_name = font_texture_for_width(section, recorded_width, 1080);
	}
	return kept_font(section, texture_name, table, texture, height_px);
}

ENGINE_API bool SRMOverlayHudFont(u32 recorded_width, float table[srmd::kFontTableFloats], char texture[128],
	float& height_px)
{
	LPCSTR section = "ui_font_graffiti19_russian";
	if (!pSettings || !g_bRendering || !pSettings->section_exist(section))
		return false;
	return kept_font(section, font_texture_for_width(section, recorded_width, 1280), table, texture, height_px);
}

ENGINE_API void SRMOverlayTable(srmd::STimerTable& out)
{
	SpeedrunTimerCopyTable(out);
}
