#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "TasEdRender.h"
#include "ui/TasUiGdiFont.h"
#include "ui/TasUiWidgets.h"
#include "../../SH_Texture.h"

// The atlas of the editor's interface as a texture of the game (spec 4.5, amendment U4): built with
// the GDI glyph source of the front end for the interface scale of the back buffer's height and
// tas_editor_ui_scale, kept in a managed texture named "$user$tas_editor_atlas" (no file is ever
// read for a $user$ name, and the managed pool survives a device reset), drawn through hud\default.
// When the scale changes the atlas is built again; the texture is refilled when its size stays,
// otherwise replaced, and the back end's texture cache is invalidated either way.

float g_tas_editor_ui_scale = 1.f;      // tas_editor_ui_scale: a preference, saved in the configuration

namespace
{
	const char* const c_log_prefix		= "[tas_editor]";
	const char* const c_texture_name	= "$user$tas_editor_atlas";     // lower case: the shader parser lower-cases names

	struct SAtlasTexture
	{
		bool				ready;          // RenderInit succeeded
		tased::ui::SAtlas	atlas;
		bool				built;
		u32					built_height;
		float				built_ui_scale;
		u32					failed_height;  // the height and interface scale of the last failed build: not tried again until one changes
		float				failed_ui_scale;
		IDirect3DTexture9*	surface;
		int					surface_w, surface_h;
		ref_texture			texture;
		ref_shader			shader;
	};

	SAtlasTexture& state()
	{
		static SAtlasTexture s;
		static bool first = true;
		if (first)
		{
			first			= false;
			s.ready			= false;
			s.built			= false;
			s.built_height	= 0;
			s.built_ui_scale = 0;
			s.failed_height	= 0;
			s.failed_ui_scale = 0;
			s.surface		= 0;
			s.surface_w		= 0;
			s.surface_h		= 0;
		}
		return s;
	}

	float wanted_ui_scale()
	{
		return clampr(g_tas_editor_ui_scale, 0.5f, 2.f);
	}

	// Copies the atlas's pixels into the surface, row by row (0xAARRGGBB is D3DFMT_A8R8G8B8).
	bool fill(IDirect3DTexture9* surface, const tased::ui::SAtlas& atlas)
	{
		D3DLOCKED_RECT	r;
		if (FAILED(surface->LockRect(0, &r, 0, 0)))
			return false;
		for (int y = 0; y < atlas.height; ++y)
			CopyMemory((u8*)r.pBits + y * r.Pitch, &atlas.pixels[(size_t)y * atlas.width], atlas.width * 4);
		surface->UnlockRect(0);
		return true;
	}

	bool build()
	{
		SAtlasTexture& s	= state();
		const u32 height	= Device.dwHeight;
		const float ui		= wanted_ui_scale();
		const float scale	= tased::ui::DrawScale(float(height), ui);     // the toolkit's one rule for the draw scale
		tased::ui::IGlyphSource* glyphs = tased::ui::CreateGdiGlyphSource(L"Segoe UI Semibold", L"Tahoma");
		const u32 started	= GetTickCount();
		const bool ok		= glyphs && tased::ui::BuildAtlas(scale, *glyphs, s.atlas);
		if (glyphs)			tased::ui::DestroyGlyphSource(glyphs);
		if (!ok)
		{
			Msg				("%s error: the interface atlas could not be built at scale %.3f", c_log_prefix, scale);
			return false;
		}
		if (!s.surface || s.surface_w != s.atlas.width || s.surface_h != s.atlas.height)
		{
			IDirect3DTexture9*	surface = 0;
			if (FAILED(HW.pDevice->CreateTexture(s.atlas.width, s.atlas.height, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &surface, NULL)))
			{
				Msg			("%s error: no texture of %d by %d for the interface atlas", c_log_prefix, s.atlas.width, s.atlas.height);
				return false;
			}
			if (!fill(surface, s.atlas))
			{
				_RELEASE	(surface);
				return false;
			}
			s.texture->surface_set(surface);     // the texture takes its own reference
			_RELEASE		(s.surface);
			s.surface		= surface;
			s.surface_w		= s.atlas.width;
			s.surface_h		= s.atlas.height;
		}
		else if (!fill(s.surface, s.atlas))
			return false;
		RCache.OnFrameEnd		();                 // a cached texture list would skip the new surface
		s.built				= true;
		s.built_height		= height;
		s.built_ui_scale	= ui;
		Msg					("%s atlas %dx%d scale=%.3f built in %u ms", c_log_prefix, s.atlas.width, s.atlas.height, scale, GetTickCount() - started);
		return true;
	}
}

namespace tased {

bool RenderInit()
{
	SAtlasTexture& s	= state();
	if (s.ready)		return true;
	if (!Device.b_is_Ready || !HW.pDevice)
		return false;
	s.texture.create	(c_texture_name);
	s.shader.create		("hud\\default", c_texture_name);
	s.ready				= true;
	return true;
}

void RenderShutdown()
{
	SAtlasTexture& s	= state();
	if (!s.ready)		return;
	s.shader.destroy	();
	if (s.texture)		s.texture->surface_set(NULL);
	s.texture.destroy	();
	_RELEASE			(s.surface);
	s.surface_w			= s.surface_h = 0;
	s.built				= false;
	s.ready				= false;
}

const ui::SAtlas* RenderAtlas()
{
	SAtlasTexture& s	= state();
	if (!RenderInit())	return NULL;
	if (!s.built || s.built_height != Device.dwHeight || s.built_ui_scale != wanted_ui_scale())
	{
		// A build that failed is not repeated every frame (each try rasterises every glyph and logs an
		// error); it is tried again when the height or the interface scale changes.
		if (s.failed_height == Device.dwHeight && s.failed_ui_scale == wanted_ui_scale())
			return NULL;
		if (!build())
		{
			s.built			= false;
			s.failed_height	= Device.dwHeight;
			s.failed_ui_scale = wanted_ui_scale();
			return NULL;
		}
		s.failed_height		= 0;
	}
	return &s.atlas;
}

ref_shader* RenderAtlasShader()
{
	SAtlasTexture& s	= state();
	return s.ready ? &s.shader : NULL;
}

}
