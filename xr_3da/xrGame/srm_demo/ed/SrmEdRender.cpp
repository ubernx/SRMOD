// The device drawing of the demo editor (SrmEdHost.h). Part of SrmGameUnitEd.cpp.
//
// 2D: the vertices of a command go into the dynamic vertex stream as pre-transformed FVF::TL, moved by half a pixel up
// and left (SrmUiDraw.h), its 16-bit indices into the index stream; one draw per command with its clip as the scissor.
// The shader is hud\default with the atlas (texture times vertex colour, alpha blended); its alpha test is turned off,
// because the thin antialiased edges have a low alpha.
//
// World: FVF::L through editor\selection (vertex colour, alpha blended, depth test LESSEQUAL, no depth write). The
// matrices are the device's, not the shell's: depth is compared with the depth of the scene, so near and far plane have
// to be the same. What is tested against the scene is pulled to the eye by 2 cm and 0.2 % of its distance, or lines on
// the ground would flicker.
//
// When: the depth-tested list in CGamePersistent::OnRenderPPUI_main, while the colour and depth of the scene are bound
// (R2: before bloom and the final pass). The rest after the level's own OnRender, with a renderer of priority 4: the
// level has the normal one, cursor and console have 2 and 1.

#include "SrmEdHost.h"
#include "../../../SH_Texture.h"
#include "../../MainMenu.h"
#include "../../srm_ui/SrmUiAtlas.h"
#include "../../srm_ui/SrmUiGdiFont.h"
#include "../../srm_ui/SrmUiWidgets.h"

namespace srmd { namespace ed { namespace render_detail {

const char* const	c_texture		= "$user$srm_ui_atlas";		// no file is read for a $user$ name
const int			c_priority		= 4;

struct SAtlasTexture
{
	srmui::ui::SAtlas	atlas;
	bool				built;
	u32					height;			// what it was built for, or tried: a failed build is not repeated every frame
	float				ui_scale;
	IDirect3DTexture9*	surface;		// managed pool: it survives a device reset
	int					surface_w, surface_h;
	ref_texture			texture;
	ref_shader			shader;
};

SAtlasTexture		s_atlas;			// static: all zero
ref_geom			s_geom_2d, s_geom_3d;
ref_shader			s_world;
SEdLists			s_lists;			// static: all zero
const srmui::CWorldDrawList*	s_scene	= NULL;
u32					s_background	= 0;
bool				s_shown		= false;
u32					s_depth_frame	= u32(-1);		// the frame whose depth-tested list the hook drew
u32					s_hook_frames	= 0;			// how many it drew, for the harness

void release();

// The resources stay when the editor closes and go at the end of the game, before the device.
class CRelease : public pureAppEnd
{
public:
	CRelease() : m_on(false)	{}
	void On()					{ if (!m_on) Device.seqAppEnd.Add(this); m_on = true; }
	virtual void OnAppEnd()		{ release(); }
private:
	bool m_on;
};
CRelease			s_release;

bool resources()
{
	if (!Device.b_is_Ready || !HW.pDevice)
		return false;
	s_release.On();
	if (!s_atlas.texture)	s_atlas.texture.create	(c_texture);
	if (!s_atlas.shader)	s_atlas.shader.create	("hud\\default", c_texture);
	if (!s_geom_2d)			s_geom_2d.create		(FVF::F_TL, RCache.Vertex.Buffer(), RCache.Index.Buffer());
	if (!s_geom_3d)			s_geom_3d.create		(FVF::F_L, RCache.Vertex.Buffer(), NULL);
	if (!s_world)			s_world.create			("editor\\selection");
	return true;
}

// The atlas's pixels into the texture: 0xAARRGGBB is D3DFMT_A8R8G8B8.
bool fill(IDirect3DTexture9* surface)
{
	D3DLOCKED_RECT r;
	if (FAILED(surface->LockRect(0, &r, 0, 0)))
		return false;
	const srmui::ui::SAtlas& a = s_atlas.atlas;
	for (int y = 0; y < a.height; ++y)
		CopyMemory((u8*)r.pBits + y * r.Pitch, &a.pixels[size_t(y) * a.width], a.width * 4);
	surface->UnlockRect(0);
	return true;
}

bool build()
{
	SAtlasTexture& s = s_atlas;
	const float scale = srmui::ui::DrawScale(float(s.height), s.ui_scale);
	srmui::ui::IGlyphSource* glyphs = srmui::ui::CreateGdiGlyphSource(L"Segoe UI Semibold", L"Tahoma");
	const bool ok = glyphs && srmui::ui::BuildAtlas(scale, *glyphs, s.atlas);
	if (glyphs)
		srmui::ui::DestroyGlyphSource(glyphs);
	if (!ok)
		return false;
	if (!s.surface || s.surface_w != s.atlas.width || s.surface_h != s.atlas.height)
	{
		IDirect3DTexture9* surface = NULL;
		if (FAILED(HW.pDevice->CreateTexture(s.atlas.width, s.atlas.height, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &surface, NULL)))
			return false;
		if (!fill(surface))
		{
			_RELEASE(surface);
			return false;
		}
		s.texture->surface_set(surface);		// takes its own reference
		_RELEASE(s.surface);
		s.surface = surface;
		s.surface_w = s.atlas.width;
		s.surface_h = s.atlas.height;
	}
	else if (!fill(s.surface))
		return false;
	RCache.OnFrameEnd();						// a cached texture list would skip the new surface
	Msg("[srm_editor] atlas %dx%d, scale %.3f", s.atlas.width, s.atlas.height, scale);
	return true;
}

void state(ref_shader& shader, ref_geom& geom, BOOL depth_test, BOOL depth_write)
{
	RCache.set_Shader			(shader);
	CHK_DX						(HW.pDevice->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE));
	CHK_DX						(HW.pDevice->SetRenderState(D3DRS_ZENABLE, depth_test));
	CHK_DX						(HW.pDevice->SetRenderState(D3DRS_ZWRITEENABLE, depth_write));
	RCache.set_CullMode			(CULL_NONE);
	RCache.set_Stencil			(FALSE);
	RCache.set_ColorWriteEnable	();
	RCache.set_Geometry			(geom);
}

// What every pass leaves behind. The caches go: the raw SetRenderState calls above went past them, so the next shader
// has to set its whole state block again.
void end_pass()
{
	RCache.set_Scissor			(NULL);
	RCache.set_CullMode			(CULL_CCW);
	CHK_DX						(HW.pDevice->SetRenderState(D3DRS_ZENABLE, TRUE));
	RCache.set_xform_world		(Fidentity);
	RCache.set_xform_view		(Device.mView);
	RCache.set_xform_project	(Device.mProject);
	RCache.OnFrameEnd			();
}

// The pixels of a target of w by h whose centres are inside the clip. False: none.
bool scissor(const srmui::ui::SRect& clip, float w, float h, Irect& out)
{
	out.set(iCeil(_max(clip.x0, 0.f) - 0.5f), iCeil(_max(clip.y0, 0.f) - 0.5f), iCeil(_min(clip.x1, w) - 0.5f), iCeil(_min(clip.y1, h) - 0.5f));
	return out.x1 < out.x2 && out.y1 < out.y2;
}

// The world between the panels in the pixels of the bound target, whose whole is the viewport: R1 with r__supersample
// above 1 draws the level, and with it the list of the hook, into a target that is larger than the window.
bool scissor_world(Irect& out)
{
	const float w = float(Device.dwWidth), h = float(Device.dwHeight);
	srmui::ui::SRect clip = s_lists.world;
	D3DVIEWPORT9 vp;
	if (FAILED(HW.pDevice->GetViewport(&vp)))
		return scissor(clip, w, h, out);
	clip.x0 *= float(vp.Width) / w;
	clip.x1 *= float(vp.Width) / w;
	clip.y0 *= float(vp.Height) / h;
	clip.y1 *= float(vp.Height) / h;
	return scissor(clip, float(vp.Width), float(vp.Height), out);
}

void draw_2d(const srmui::ui::CDrawList& list)
{
	if (list.Commands().empty())
		return;
	state(s_atlas.shader, s_geom_2d, FALSE, FALSE);
	const u32 stride = s_geom_2d->vb_stride;
	for (size_t k = 0; k < list.Commands().size(); ++k)
	{
		const srmui::ui::SCommand& c = list.Commands()[k];
		Irect clip;
		if (c.index_count < 3 || !c.vertex_count || !scissor(c.clip, float(Device.dwWidth), float(Device.dwHeight), clip))
			continue;
		RCache.set_Scissor(&clip);
		u32 v_offset = 0, i_offset = 0;
		FVF::TL* v = (FVF::TL*)RCache.Vertex.Lock(c.vertex_count, stride, v_offset);
		for (unsigned i = 0; i < c.vertex_count; ++i, ++v)
		{
			const srmui::ui::SVertex& s = list.Vertices()[c.first_vertex + i];
			v->set(s.x - 0.5f, s.y - 0.5f, 0.f, 1.f, s.color, s.u, s.v);
		}
		RCache.Vertex.Unlock(c.vertex_count, stride);
		u16* index = RCache.Index.Lock(c.index_count, i_offset);
		CopyMemory(index, &list.Indices()[c.first_index], c.index_count * sizeof(u16));
		RCache.Index.Unlock(c.index_count);
		RCache.Render(D3DPT_TRIANGLELIST, v_offset, 0, c.vertex_count, i_offset, c.index_count / 3);
	}
	end_pass();
}

enum EPass { eDepthTested, eSeeThrough, eScene };		// eScene: opaque, writes the depth that eDepthTested is compared with

void draw_vertices(const std::vector<srmui::SWorldVertex>& source, u32 per, EPass pass)
{
	const u32 stride	= s_geom_3d->vb_stride;
	const u32 chunk		= srmui::ui::kMaxCommandVertices / per * per;
	const u32 total		= u32(source.size()) / per * per;
	const Fvector eye	= Device.vCameraPosition;
	for (u32 first = 0; first < total; first += chunk)
	{
		const u32 count = _min(chunk, total - first);
		u32 offset = 0;
		FVF::L* v = (FVF::L*)RCache.Vertex.Lock(count, stride, offset);
		for (u32 i = 0; i < count; ++i, ++v)
		{
			const srmui::SWorldVertex& s = source[first + i];
			Fvector p = { s.x, s.y, s.z };
			if (pass == eDepthTested)
			{
				Fvector to_eye;
				to_eye.sub(eye, p);
				const float d = to_eye.magnitude();
				if (d > EPS_L)
					p.mad(to_eye, _min(0.02f + 0.002f * d, d * 0.5f) / d);
			}
			v->set(p, s.color);
		}
		RCache.Vertex.Unlock(count, stride);
		RCache.Render(per == 3 ? D3DPT_TRIANGLELIST : D3DPT_LINELIST, offset, count / per);
	}
}

// The marks of the editor stay inside the world between the panels, as in the TAS editor: the level goes on under the
// panels' glass, the marks do not. The stand-in scene is the level, so it is not cut.
void draw_world(const srmui::CWorldDrawList& list, EPass pass)
{
	const bool through = pass == eSeeThrough;
	Irect clip;
	if (pass != eScene && !scissor_world(clip))
		return;
	const std::vector<srmui::SWorldVertex>& tris = list.Tris(through), &lines = list.Lines(through);
	if (tris.empty() && lines.empty())
		return;
	RCache.set_xform_world		(Fidentity);
	RCache.set_xform_view		(Device.mView);
	RCache.set_xform_project	(Device.mProject);
	state						(s_world, s_geom_3d, !through, pass == eScene);
	RCache.set_c				("tfactor", 1.f, 1.f, 1.f, 1.f);
	RCache.set_Scissor			(pass == eScene ? NULL : &clip);
	draw_vertices				(tris, 3, pass);
	draw_vertices				(lines, 2, pass);
	end_pass					();
}

// The main menu over the demo hides the editor. While it makes the picture of a save the level is drawn under it.
bool visible()
{
	return s_shown && !(MainMenu() && MainMenu()->IsActive()) && resources();
}

void release()
{
	s_shown = false;
	s_geom_2d.destroy();
	s_geom_3d.destroy();
	s_world.destroy();
	s_atlas.shader.destroy();
	if (s_atlas.texture)
		s_atlas.texture->surface_set(NULL);
	s_atlas.texture.destroy();
	_RELEASE(s_atlas.surface);
	s_atlas.built = false;
	s_atlas.height = 0;
}

class CRenderer : public pureRender
{
public:
	CRenderer() : m_on(false) {}
	void On()
	{
		if (m_on)
			return;
		m_on = true;
		Device.seqRender.Add(this, c_priority);
	}
	void Off()
	{
		if (!m_on)
			return;
		m_on = false;
		Device.seqRender.Remove(this);
	}
	virtual void OnRender()
	{
		if (!visible())
			return;
		const SEdLists& l = s_lists;
		if (s_scene)
		{
			RCache.set_RT(HW.pBaseRT);
			RCache.set_ZB(HW.pBaseZB);
			CHK_DX(HW.pDevice->Clear(0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | (HW.Caps.bStencil ? D3DCLEAR_STENCIL : 0), s_background, 1.f, 0));
			draw_world(*s_scene, eScene);
		}
		// Without a level nobody called the hook; nor does a frame whose scene the level did not draw.
		if (l.world_depth && s_depth_frame != Device.dwFrame)
			draw_world(*l.world_depth, eDepthTested);
		if (l.world_top)
			draw_world(*l.world_top, eSeeThrough);
		if (l.ui)
			draw_2d(*l.ui);
		if (l.overlay)
			draw_2d(*l.overlay);
	}
private:
	bool m_on;
};
CRenderer			s_renderer;

}	// namespace render_detail

const srmui::ui::SAtlas* RenderAtlas(float ui_scale)
{
	using namespace render_detail;
	if (!resources())
		return NULL;
	SAtlasTexture& s = s_atlas;
	if (s.height != Device.dwHeight || s.ui_scale != ui_scale)
	{
		s.height = Device.dwHeight;
		s.ui_scale = ui_scale;
		s.built = build();
		if (!s.built)
			Msg("! [srm_editor] the interface cannot be drawn at height %u, scale %.2f", s.height, s.ui_scale);
	}
	return s.built ? &s.atlas : NULL;
}

void RenderSetLists(const SEdLists* lists)
{
	using namespace render_detail;
	s_shown = lists != NULL;
	if (lists)
	{
		s_lists = *lists;
		s_renderer.On();
	}
	else
		s_renderer.Off();
}

void RenderSetScene(const srmui::CWorldDrawList* scene, u32 background)
{
	render_detail::s_scene = scene;
	render_detail::s_background = background;
}

void RenderReport(string256& text)
{
	using namespace render_detail;
	text[0] = 0;
	if (!s_shown)
		return;
	const SEdLists& l = s_lists;
	u32 ui[2] = { 0, 0 }, overlay[2] = { 0, 0 }, depth = 0, top = 0;
	if (l.ui)			{ ui[0] = u32(l.ui->Commands().size());				ui[1] = u32(l.ui->Vertices().size()); }
	if (l.overlay)		{ overlay[0] = u32(l.overlay->Commands().size());	overlay[1] = u32(l.overlay->Vertices().size()); }
	if (l.world_depth)	depth = u32(l.world_depth->Tris(false).size() + l.world_depth->Lines(false).size());
	if (l.world_top)	top = u32(l.world_top->Tris(true).size() + l.world_top->Lines(true).size());
	sprintf_s(text, sizeof(text), "hook=%u ui=%u,%u overlay=%u,%u depth=%u top=%u", s_hook_frames, ui[0], ui[1], overlay[0], overlay[1], depth, top);
}

// The window's swap effect is a copy, so between two frames the back buffer still holds the last one as it was shown:
// with the cursor, the console and the engine's overlays, which come after every renderer. In full screen the swap
// discards it. The name must not lead out of the folder.
bool RenderShot(LPCSTR name)
{
	if (!name[0] || name[strspn(name, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")] || HW.DevPP.SwapEffect != D3DSWAPEFFECT_COPY)
		return false;
	IDirect3DSurface9 *rt = HW.pBaseRT, *copy = NULL;
	D3DSURFACE_DESC desc;
	if (!rt || FAILED(rt->GetDesc(&desc)) || desc.MultiSampleType != D3DMULTISAMPLE_NONE || (desc.Format != D3DFMT_X8R8G8B8 && desc.Format != D3DFMT_A8R8G8B8))
		return false;
	if (FAILED(HW.pDevice->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &copy, NULL)))
		return false;
	D3DLOCKED_RECT r;
	string_path file;
	_snprintf_s(file, _TRUNCATE, "%s.tga", name);
	bool ok = false;
	if (SUCCEEDED(HW.pDevice->GetRenderTargetData(rt, copy)) && SUCCEEDED(copy->LockRect(&r, NULL, D3DLOCK_READONLY)))
	{
		if (IWriter* w = FS.w_open("$screenshots$", file))
		{
			// TGA: true colour, 32 bits, the top row first
			const u8 head[18] = { 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, u8(desc.Width), u8(desc.Width >> 8), u8(desc.Height), u8(desc.Height >> 8), 32, 0x20 };
			w->w(head, sizeof(head));
			for (u32 y = 0; y < desc.Height; ++y)
				w->w((const u8*)r.pBits + y * r.Pitch, desc.Width * 4);
			FS.w_close(w);
			ok = true;
		}
		copy->UnlockRect();
	}
	_RELEASE(copy);
	return ok;
}

}}

// From CGamePersistent::OnRenderPPUI_main.
void SRMEdRenderWorld()
{
	using namespace srmd::ed::render_detail;
	if (!s_shown || s_scene || !s_lists.world_depth || !visible())
		return;
	draw_world(*s_lists.world_depth, eDepthTested);
	s_depth_frame = Device.dwFrame;
	++s_hook_frames;
}
