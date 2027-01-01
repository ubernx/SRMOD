#include "stdafx.h"
// The C++ standard library's headers use names the precompiled header marks deprecated (C4995). The
// warning is off for the whole file: templates of those headers are instantiated at its end.
#pragma warning(disable: 4995)
#include "TasEdRender.h"
#include "../MainMenu.h"

// The renderers of the editor's draw lists (spec 4.5, 12, amendments U1, U3, U4). See TasEdRender.h.
//
// 2D: the vertices of a command go into the dynamic vertex stream as pre-transformed FVF::TL, moved by
// half a pixel up and left (Direct3D 9 puts pixel centres on whole coordinates, the draw list on
// half ones), its 16-bit indices into the dynamic index stream; one indexed draw per command, with
// the command's clip as the scissor. The shader is hud\default with the atlas: texture times vertex
// colour, alpha blended, the atlas filtered linearly and clamped. Its state block turns on the alpha
// test, which this pass turns off again: thin antialiased edges have low alpha.
//
// 3D: world-space FVF::L through editor\selection (vertex colour, alpha blended, depth test
// LESSEQUAL, no depth write; its vertex shader multiplies the colour by tfactor). The depth-tested
// part is pulled towards the eye by 2 cm plus 0.2 % of its distance, so that what lies on the ground
// does not flicker against it; the see-through part is drawn with the depth test off. Triangles and
// lines are drawn in chunks of at most ui::kMaxCommandVertices vertices.
//
// States: every pass sets what it needs at its start and ends with culling counter-clockwise, the
// depth test on, the scissor off, the view and projection of the device's camera, and the back end's
// caches invalidated with RCache.OnFrameEnd (raw SetRenderState calls bypass them; Invalidate itself
// is private), so the next shader applies its whole state block again.

namespace
{
	const char* const c_log_prefix	= "[tas_editor]";

	ref_geom				g_geom_2d;
	ref_geom				g_geom_3d;
	ref_shader				g_world_shader;

	const tased::CWorldDrawList*	g_world		= NULL;
	tased::SWorldFrame				g_frame;
	bool							g_has_frame	= false;
	const tased::ui::CDrawList*		g_ui		= NULL;
	const tased::ui::CDrawList*		g_overlay	= NULL;
	u32								g_hook_frame = u32(-1);     // the device frame whose depth-tested pass the hook drew

	string256						g_shot_name;
	bool							g_shot_pending = false;

	bool ensure_resources()
	{
		if (!tased::RenderInit())
			return false;
		if (!g_geom_2d)		g_geom_2d.create(FVF::F_TL, RCache.Vertex.Buffer(), RCache.Index.Buffer());
		if (!g_geom_3d)		g_geom_3d.create(FVF::F_L, RCache.Vertex.Buffer(), NULL);
		if (!g_world_shader)	g_world_shader.create("editor\\selection");
		return true;
	}

	// What every pass leaves behind (see the file comment).
	void end_pass()
	{
		RCache.set_Scissor		(NULL);
		RCache.set_CullMode		(CULL_CCW);
		CHK_DX					(HW.pDevice->SetRenderState(D3DRS_ZENABLE, TRUE));
		RCache.set_xform_world	(Fidentity);
		RCache.set_xform_view	(Device.mView);
		RCache.set_xform_project(Device.mProject);
		RCache.OnFrameEnd		();
	}

	// Writes the back buffer to $screenshots$\tas_test_<name>.tga: 24 bits, the top row first.
	void write_screenshot(LPCSTR name)
	{
		IDirect3DSurface9*	rt	= HW.pBaseRT;
		D3DSURFACE_DESC		desc;
		if (!rt || FAILED(rt->GetDesc(&desc)) || desc.MultiSampleType != D3DMULTISAMPLE_NONE ||
			(desc.Format != D3DFMT_X8R8G8B8 && desc.Format != D3DFMT_A8R8G8B8))
		{
			Msg					("%s error: screenshot %s: the back buffer cannot be copied", c_log_prefix, name);
			FlushLog			();
			return;
		}
		IDirect3DSurface9*	copy = 0;
		if (FAILED(HW.pDevice->CreateOffscreenPlainSurface(desc.Width, desc.Height, desc.Format, D3DPOOL_SYSTEMMEM, &copy, NULL)))
		{
			Msg					("%s error: screenshot %s: no surface", c_log_prefix, name);
			FlushLog			();
			return;
		}
		D3DLOCKED_RECT		r;
		if (FAILED(HW.pDevice->GetRenderTargetData(rt, copy)) || FAILED(copy->LockRect(&r, NULL, D3DLOCK_READONLY)))
		{
			_RELEASE			(copy);
			Msg					("%s error: screenshot %s: the back buffer could not be read", c_log_prefix, name);
			FlushLog			();
			return;
		}
		xr_vector<u8>		file(18 + desc.Width * desc.Height * 3, 0);
		file[2]				= 2;                                    // uncompressed true colour
		file[12]			= u8(desc.Width & 0xFF);	file[13] = u8(desc.Width >> 8);
		file[14]			= u8(desc.Height & 0xFF);	file[15] = u8(desc.Height >> 8);
		file[16]			= 24;
		file[17]			= 0x20;                                 // the top row first
		u8* out				= &file[18];
		for (u32 y = 0; y < desc.Height; ++y)
		{
			const u32* row	= (const u32*)((const u8*)r.pBits + y * r.Pitch);
			for (u32 x = 0; x < desc.Width; ++x, out += 3)
			{
				out[0]		= u8(row[x]);
				out[1]		= u8(row[x] >> 8);
				out[2]		= u8(row[x] >> 16);
			}
		}
		copy->UnlockRect	();
		_RELEASE			(copy);
		string_path			file_name;
		sprintf_s			(file_name, sizeof(file_name), "tas_test_%s.tga", name);
		IWriter* w			= FS.w_open("$screenshots$", file_name);
		if (!w)
		{
			Msg				("%s error: screenshot %s: cannot write %s", c_log_prefix, name, file_name);
			FlushLog		();
			return;
		}
		w->w				(&file.front(), (u32)file.size());
		FS.w_close			(w);
		Msg					("%s screenshot %s %ux%u", c_log_prefix, name, desc.Width, desc.Height);
		FlushLog			();
	}

	// The demo in the main menu, where the level is not rendered, and the screenshots: a renderer after
	// the main menu (priority 4) and before the cursor (2) and the console (1). It is registered when the
	// demo or a screenshot is first asked for and stays registered; it does nothing while neither is.
	class CDevRenderer : public pureRender
	{
	public:
		CDevRenderer() : m_registered(false) {}
		void Register()
		{
			if (m_registered)	return;
			Device.seqRender.Add(this, 3);
			m_registered		= true;
		}
		void Unregister()
		{
			if (!m_registered)	return;
			Device.seqRender.Remove(this);
			m_registered		= false;
		}
		virtual void OnRender()
		{
			if (tased::DemoActive() && MainMenu() && MainMenu()->IsActive())
				tased::DemoDraw();
			if (g_shot_pending)
			{
				g_shot_pending	= false;
				write_screenshot(g_shot_name);
			}
		}
	private:
		bool m_registered;
	};

	CDevRenderer& dev_renderer()
	{
		static CDevRenderer r;
		return r;
	}

	void to_fmatrix(const tased::SMat4& in, Fmatrix& out)
	{
		CopyMemory(&out, in.m, sizeof(float) * 16);
	}

	// The world layer in the game is depth-tested against the depth the scene was drawn with, so both
	// of its passes (the depth-tested one and the see-through one) project with the camera that drew
	// the scene: the device's view and projection at render time and its eye for the pull towards it
	// (inside the editor's render block they hold the host's camera, the shell's pose). The shell's own
	// matrices (near 0.1 m, far 2000 m) serve its picking only: the engine's near plane is 0.2 m and
	// its far plane changes with the weather, and depth is not linear, so a mark tested with the
	// shell's projection against the scene's depth lands at about twice its distance and fails the test
	// on and near the ground. The screen rectangle and the size of the frame stay the shell's.
	tased::SWorldFrame device_frame(const tased::SWorldFrame& shell)
	{
		tased::SWorldFrame f	= shell;
		CopyMemory				(f.view.m, &Device.mView, sizeof(float) * 16);
		CopyMemory				(f.proj.m, &Device.mProject, sizeof(float) * 16);
		f.eye.x					= Device.vCameraPosition.x;
		f.eye.y					= Device.vCameraPosition.y;
		f.eye.z					= Device.vCameraPosition.z;
		return f;
	}
}

namespace tased {

void Render2D(const ui::CDrawList& list)
{
	if (list.Commands().empty() || !ensure_resources())
		return;
	ref_shader* shader		= RenderAtlasShader();
	if (!shader)			return;
	const std::vector<ui::SVertex>& vertices		= list.Vertices();
	const std::vector<unsigned short>& indices		= list.Indices();
	const std::vector<ui::SCommand>& commands		= list.Commands();

	RCache.set_Shader		(*shader);
	CHK_DX					(HW.pDevice->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE));
	CHK_DX					(HW.pDevice->SetRenderState(D3DRS_ZENABLE, FALSE));
	CHK_DX					(HW.pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE));
	RCache.set_CullMode		(CULL_NONE);
	RCache.set_Stencil		(FALSE);
	RCache.set_ColorWriteEnable();
	RCache.set_Geometry		(g_geom_2d);

	const int width			= int(Device.dwWidth), height = int(Device.dwHeight);
	const u32 stride		= g_geom_2d->vb_stride;
	for (size_t k = 0; k < commands.size(); ++k)
	{
		const ui::SCommand& c	= commands[k];
		if (c.index_count < 3 || c.vertex_count == 0 || c.vertex_count > ui::kMaxCommandVertices)
			continue;
		// The scissor: the pixels whose centres are inside the clip, cut to the target.
		int left	= iCeil(c.clip.x0 - 0.5f), right = iCeil(c.clip.x1 - 0.5f);
		int top		= iCeil(c.clip.y0 - 0.5f), bottom = iCeil(c.clip.y1 - 0.5f);
		if (c.clip.x0 < -ui::kNoClip * 0.5f)	left = 0;
		if (c.clip.y0 < -ui::kNoClip * 0.5f)	top = 0;
		if (c.clip.x1 > ui::kNoClip * 0.5f)		right = width;
		if (c.clip.y1 > ui::kNoClip * 0.5f)		bottom = height;
		left		= _max(left, 0);			top = _max(top, 0);
		right		= _min(right, width);		bottom = _min(bottom, height);
		if (left >= right || top >= bottom)
			continue;
		Irect scissor;
		scissor.set		(left, top, right, bottom);
		RCache.set_Scissor(&scissor);

		u32 v_offset	= 0;
		FVF::TL* v		= (FVF::TL*)RCache.Vertex.Lock(c.vertex_count, stride, v_offset);
		for (unsigned i = 0; i < c.vertex_count; ++i, ++v)
		{
			const ui::SVertex& s	= vertices[c.first_vertex + i];
			v->set		(s.x - 0.5f, s.y - 0.5f, 0.f, 1.f, s.color, s.u, s.v);
		}
		RCache.Vertex.Unlock(c.vertex_count, stride);
		u32 i_offset	= 0;
		u16* ix			= RCache.Index.Lock(c.index_count, i_offset);
		CopyMemory		(ix, &indices[c.first_index], c.index_count * sizeof(u16));
		RCache.Index.Unlock(c.index_count);
		RCache.Render	(D3DPT_TRIANGLELIST, v_offset, 0, c.vertex_count, i_offset, c.index_count / 3);
	}
	end_pass				();
}

void Render3DPart(const CWorldDrawList& list, bool see_through_part, bool depth_test, const SWorldFrame& frame)
{
	const std::vector<SWorldVertex>& tris	= list.Tris(see_through_part);
	const std::vector<SWorldVertex>& lines	= list.Lines(see_through_part);
	if ((tris.size() < 3 && lines.size() < 2) || !ensure_resources())
		return;
	Fmatrix view, proj;
	to_fmatrix				(frame.view, view);
	to_fmatrix				(frame.proj, proj);
	RCache.set_xform_world	(Fidentity);
	RCache.set_xform_view	(view);
	RCache.set_xform_project(proj);
	RCache.set_Shader		(g_world_shader);
	RCache.set_c			("tfactor", 1.f, 1.f, 1.f, 1.f);
	CHK_DX					(HW.pDevice->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE));
	CHK_DX					(HW.pDevice->SetRenderState(D3DRS_ZENABLE, depth_test ? TRUE : FALSE));
	CHK_DX					(HW.pDevice->SetRenderState(D3DRS_ZWRITEENABLE, FALSE));
	RCache.set_CullMode		(CULL_NONE);
	RCache.set_Stencil		(FALSE);
	RCache.set_ColorWriteEnable();
	// The editor's 3D marks stay inside the world's rectangle of the shell's frame: they do not show
	// through the panels' glass (the game world does). A frame without one is not cut.
	const ui::SRect& wr		= frame.world_rect;
	const int sl			= _max(iCeil(wr.x0 - 0.5f), 0), st = _max(iCeil(wr.y0 - 0.5f), 0);
	const int sr			= _min(iCeil(wr.x1 - 0.5f), int(Device.dwWidth)), sb = _min(iCeil(wr.y1 - 0.5f), int(Device.dwHeight));
	if (wr.x1 > wr.x0 && wr.y1 > wr.y0 && sl < sr && st < sb)
	{
		Irect scissor;
		scissor.set			(sl, st, sr, sb);
		RCache.set_Scissor	(&scissor);
	}
	else
		RCache.set_Scissor	(NULL);
	RCache.set_Geometry		(g_geom_3d);

	const u32 stride		= g_geom_3d->vb_stride;
	const Fvector eye		= { frame.eye.x, frame.eye.y, frame.eye.z };
	for (int kind = 0; kind < 2; ++kind)
	{
		const std::vector<SWorldVertex>& source	= kind == 0 ? tris : lines;
		const u32 per		= kind == 0 ? 3 : 2;
		const u32 chunk		= (ui::kMaxCommandVertices / per) * per;
		const u32 total		= (u32(source.size()) / per) * per;
		for (u32 first = 0; first < total; first += chunk)
		{
			const u32 count	= _min(chunk, total - first);
			u32 offset		= 0;
			FVF::L* v		= (FVF::L*)RCache.Vertex.Lock(count, stride, offset);
			for (u32 i = 0; i < count; ++i, ++v)
			{
				const SWorldVertex& s	= source[first + i];
				Fvector p				= { s.x, s.y, s.z };
				if (depth_test)
				{
					Fvector to_eye;
					to_eye.sub		(eye, p);
					const float d	= to_eye.magnitude();
					if (d > EPS_L)
						p.mad		(to_eye, _min(0.02f + 0.002f * d, d * 0.5f) / d);
				}
				v->set			(p, s.color);
			}
			RCache.Vertex.Unlock(count, stride);
			RCache.Render	(kind == 0 ? D3DPT_TRIANGLELIST : D3DPT_LINELIST, offset, kind == 0 ? count / 3 : count / 2);
		}
	}
	end_pass				();
}

void Render3D(const CWorldDrawList& list, bool see_through_pass, const SWorldFrame& frame)
{
	Render3DPart			(list, see_through_pass, !see_through_pass, frame);
}

void RenderWorldStandalone(const CWorldDrawList& list, bool see_through_part, bool depth_test)
{
	SWorldFrame frame		= SWorldFrame();              // world_rect empty: no scissor rectangle
	frame.screen_w			= float(Device.dwWidth);
	frame.screen_h			= float(Device.dwHeight);
	Render3DPart			(list, see_through_part, depth_test, device_frame(frame));
}

void RenderSetFrame(const CWorldDrawList* world, const SWorldFrame* frame, const ui::CDrawList* ui, const ui::CDrawList* overlay)
{
	g_world					= world;
	g_has_frame				= frame != NULL;
	if (frame)				g_frame = *frame;
	g_ui					= ui;
	g_overlay				= overlay;
}

void RenderOnPostProcessHook()
{
	if (!g_world || !g_has_frame || DemoActive() || !g_pGameLevel || (MainMenu() && MainMenu()->IsActive()))
		return;
	Render3DPart			(*g_world, false, true, device_frame(g_frame));
	g_hook_frame			= Device.dwFrame;
}

bool RenderHasEditorLists()
{
	return g_world || g_ui || g_overlay;
}

void RenderOnLevelTail()
{
	// The level is rendered while the main menu is active only for a save's thumbnail: the editor
	// draws nothing into it (spec U2), and the menu's renderer of the demo draws the demo once.
	if (MainMenu() && MainMenu()->IsActive())
		return;
	if (DemoActive())
	{
		DemoDraw			();
		return;
	}
	if (!g_world && !g_ui && !g_overlay)
		return;
	if (g_world && g_has_frame)
	{
		const SWorldFrame frame	= device_frame(g_frame);
		if (g_hook_frame != Device.dwFrame)
			Render3DPart	(*g_world, false, true, frame);
		Render3DPart		(*g_world, true, false, frame);
	}
	if (MarkerPillsAllowed())
		MarkerPillsDraw(g_has_frame && ui::Width(g_frame.world_rect) > 0 && ui::Height(g_frame.world_rect) > 0 ? &g_frame.world_rect : NULL);
	if (g_ui)				Render2D(*g_ui);
	if (g_overlay)			Render2D(*g_overlay);
}

void RequestScreenshot(const char* name)
{
	strncpy_s				(g_shot_name, sizeof(g_shot_name), name ? name : "shot", _TRUNCATE);
	g_shot_pending			= true;
	dev_renderer().Register	();
}

}

// Called from DemoStart: the menu's renderer of the demo must exist before the first menu frame.
void TasEdRenderRegisterDev()
{
	dev_renderer().Register	();
}

void TasEdRenderPostProcess()
{
	tased::RenderOnPostProcessHook();
}

void TasEdRenderLevelTail()
{
	tased::RenderOnLevelTail();
}

void TasEdRenderAppEnd()
{
	tased::DemoStop			();
	dev_renderer().Unregister();
	tased::RenderSetFrame	(NULL, NULL, NULL, NULL);
	g_geom_2d.destroy		();
	g_geom_3d.destroy		();
	g_world_shader.destroy	();
	tased::RenderShutdown	();
}
