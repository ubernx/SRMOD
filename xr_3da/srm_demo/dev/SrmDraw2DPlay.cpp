// The device part of the 2D list player (SRMDraw2D.h, spec C.7.7, G.7): SRMDraw2DPlay, which expands a recorded list
// in pieces (srmd::Draw2DExpand, SrmDraw2DExpand.cpp), makes a shader for every pair of blender and texture after the
// texture's existence check, and draws FVF::TL triangles under the batch's scissor. The C.7.7 form of the expansion
// with a font table without a length is not built (spec problem 2 of P25): the pure function asks I2DFonts.
//
// Main thread, inside a scene (between Begin and End of the device). The textures and shaders belong to the take
// given to SRMDraw2DPlaySource: they are released when the source changes, so the session sets NULL before its
// reader goes and before the device is destroyed. Nothing missing ends the program: a texture that does not exist
// leaves its batches out.

#include "stdafx.h"

#include <stddef.h>

#include "../SRMDraw2D.h"
#include "SrmDraw2DExpand.h"
#include "../../Render.h"

ENGINE_API ISrmMenuPass* g_srm_menu_pass = NULL;

// SRMDraw2D.h declares the batch and the group transform with engine types; the pure code writes the same layout.
static_assert(sizeof(SSrm2DBatch) == sizeof(srmd::S2DBatch), "SSrm2DBatch layout");
static_assert(offsetof(SSrm2DBatch, blender) == offsetof(srmd::S2DBatch, blender), "SSrm2DBatch layout");
static_assert(offsetof(SSrm2DBatch, texture) == offsetof(srmd::S2DBatch, texture), "SSrm2DBatch layout");
static_assert(offsetof(SSrm2DBatch, scissor) == offsetof(srmd::S2DBatch, scissor), "SSrm2DBatch layout");
static_assert(sizeof(Irect) == sizeof(int32_t) * 4, "SSrm2DBatch layout");
static_assert(offsetof(SSrm2DBatch, has_scissor) == offsetof(srmd::S2DBatch, has_scissor), "SSrm2DBatch layout");
static_assert(offsetof(SSrm2DBatch, first_vertex) == offsetof(srmd::S2DBatch, first_vertex), "SSrm2DBatch layout");
static_assert(offsetof(SSrm2DBatch, vertex_count) == offsetof(srmd::S2DBatch, vertex_count), "SSrm2DBatch layout");
static_assert(sizeof(SSrm2DGroupXf) == sizeof(srmd::S2DGroupXf), "SSrm2DGroupXf layout");
static_assert(offsetof(SSrm2DGroupXf, dy) == offsetof(srmd::S2DGroupXf, dy), "SSrm2DGroupXf layout");

namespace {

// The six fixed blenders of E.6, by id.
const char* const kBlenderNames[] = { "hud\\default", "hud\\cursor", "hud\\movie", "font", "editor\\wire", "hud\\fog_of_war" };

enum
{
	kVertices = 8192,			// per expansion; the largest command needs 6144 (1024 lines)
	kBatches = 256,
	kPiece = 3072,				// vertices per lock of the dynamic vertex buffer (86 KiB of 1.5 MiB)
	kMaxName = 200				// longer texture names are not looked up
};

class CPlayer
{
public:
	CPlayer() : source(NULL), frame(0), left_out(0) {}

	srmd::I2DPlaySource* source;
	srmd::S2DVertex v[kVertices];
	srmd::S2DBatch b[kBatches];
	ref_geom geom;
	ref_shader lens;
	u32 frame;					// counts the pictures that SRMDraw2DPlay draws
	u32 left_out;				// batches left out because their texture did not fit

	void Release()
	{
		lens.destroy();
		for (u32 i = 0; i < srmd::C2DKeep::kKeepPairs; ++i)
			m_shader[i].destroy();
		m_keep.Clear();
	}

	// The shader of a pair, made at its first use. NULL: not drawable.
	Shader* Find(u8 blender, u32 texture)
	{
		if (blender >= sizeof(kBlenderNames) / sizeof(kBlenderNames[0]))
			blender = 0;
		int32_t i = m_keep.Find(texture, blender, frame);
		if (i < 0) {
			// Texture 0 is a plain rectangle: the blender without a texture, as it was drawn.
			LPCSTR name = NULL;
			u32 bytes = 0;
			bool video = false;
			const bool exists = !texture || Exists(name = source ? source->TextureName(texture) : NULL, blender, bytes, video);
			u32 dropped[srmd::C2DKeep::kKeepPairs], n = 0;
			i = m_keep.Keep(texture, blender, exists, video, bytes, frame, dropped, &n);
			for (u32 k = 0; k < n; ++k)
				m_shader[dropped[k]].destroy();
			if (i < 0) {
				++left_out;
				return NULL;
			}
			if (m_keep.Slot(i).exists) {
				if (texture)
					m_shader[i].create(kBlenderNames[blender], name);
				else
					m_shader[i].create(kBlenderNames[blender]);
			}
		}
		const srmd::C2DKeep::SSlot& s = m_keep.Slot(i);
		if (s.too_big)
			++left_out;
		return s.exists ? &*m_shader[i] : NULL;
	}

	void Draw(const srmd::S2DBatch& batch, Shader* shader)
	{
		if (!shader)
			shader = Find(batch.blender, batch.texture);
		if (!shader || !batch.vertex_count)
			return;
		RCache.set_Shader(shader);
		if (batch.has_scissor) {
			Irect r;
			r.set(batch.scissor[0], batch.scissor[1], batch.scissor[2], batch.scissor[3]);
			RCache.set_Scissor(&r);
		} else {
			RCache.set_Scissor(NULL);
		}
		const u32 stride = geom.stride();
		for (u32 at = 0; at < batch.vertex_count; at += kPiece) {
			const u32 n = _min(u32(kPiece), batch.vertex_count - at);
			u32 offset = 0;
			FVF::TL* p = (FVF::TL*)RCache.Vertex.Lock(n, stride, offset);
			const srmd::S2DVertex* s = v + batch.first_vertex + at;
			// Direct3D 9 has its pixel centres on whole coordinates; the list has them on halves (SrmDraw2DExpand.h).
			for (u32 k = 0; k < n; ++k, ++p, ++s)
				p->set(s->x - 0.5f, s->y - 0.5f, s->colour, s->u, s->v);
			RCache.Vertex.Unlock(n, stride);
			RCache.set_Geometry(geom);
			RCache.Render(D3DPT_TRIANGLELIST, offset, n / 3);
		}
	}

private:
	// The existence check of G.5 for a texture: the places and extensions that CTexture::Load reads. A video (.ogm) is
	// looked for only in $game_textures$, the one place CTexture::Load opens it (SH_Texture.cpp); a .ogm elsewhere
	// would reach the DDS loader. 'bytes': the size of the file; 'video': it is a .ogm.
	static bool Exists(LPCSTR name, u8 blender, u32& bytes, bool& video)
	{
		bytes = 0;
		video = false;
		if (!name || !name[0] || xr_strlen(name) > kMaxName)
			return false;
		// CUICursor already owns this sequence. Reuse its shader at the recorded quad, with
		// the show window's clock. A take cannot request arbitrary sequence files.
		if (blender == srmd::B2D_CURSOR && !_stricmp(name, "ui\\ui_ani_cursor") &&
			FS.exist("$game_textures$", "ui\\ui_ani_cursor.seq"))
			return true;
		static const char* const paths[] = { "$level$", "$game_saves$", "$game_textures$" };
		string_path file;
		for (u32 i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
			if (!FS.path_exist(paths[i]))
				continue;
			const CLocatorAPI::file* f = FS.exist(file, paths[i], name, ".dds");
			if (!f && i == 2)
				video = (f = FS.exist(file, paths[i], name, ".ogm")) != NULL;
			if (f) {
				bytes = f->size_real;
				return true;
			}
		}
		return false;
	}

	srmd::C2DKeep m_keep;		// which pairs are kept (limits there)
	ref_shader m_shader[srmd::C2DKeep::kKeepPairs];	// by slot of m_keep
};

CPlayer* g_player = NULL;

}	// namespace

ENGINE_API void SRMDraw2DPlaySource(srmd::I2DPlaySource* source_or_null)
{
	if (!source_or_null) {
		if (g_player) {
			g_player->Release();
			g_player->geom.destroy();
			xr_delete(g_player);
		}
		return;
	}
	if (!g_player)
		g_player = xr_new<CPlayer>();
	g_player->Release();
	g_player->source = source_or_null;
	g_player->left_out = 0;
}

ENGINE_API uint32_t SRMDraw2DPlayLeftOut()
{
	return g_player ? g_player->left_out : 0;
}

ENGINE_API void SRMDraw2DPlace(const SSrm2DList& list, u32 group, float scale, float x, float y, SSrm2DGroupXf& out)
{
	out.scale = 1.f;
	out.dx = out.dy = 0.f;
	CPlayer* p = g_player;
	if (p && p->source)
		srmd::Draw2DGroupPlace(list, group, scale, x, y, p->source, p->v, kVertices, p->b, kBatches, reinterpret_cast<srmd::S2DGroupXf&>(out));
}

namespace {

void DrawList(const SSrm2DList& list, u32 target_w, u32 target_h, u32 group_mask, const SSrm2DGroupXf xf[32],
              const srmd::S2DMenuScale* scale, Shader* shader = NULL)
{
	CPlayer* p = g_player;
	const srmd::S2DGroupXf* gx = reinterpret_cast<const srmd::S2DGroupXf*>(xf);
	// The strip of the loading bar is recorded as a list with alternating winding: 2D is never culled.
	RCache.set_CullMode(CULL_NONE);
	u32 at = 0;
	while (at < list.count) {
		SSrm2DList part = list;
		part.cmd = list.cmd + at;
		part.count = list.count - at;
		u32 done = 0;
		const u32 batches = srmd::Draw2DExpand(part, target_w, target_h, group_mask, gx, p->source, p->v, kVertices, p->b,
		                                       kBatches, &done, scale);
		if (g_srm_menu_pass) {
			// R1 can cap just one dimension. Fit to the final picture before mapping to the intermediate surface.
			IRender_Target* target = ::Render->getTarget();
			srmd::Draw2DToSurface(target_w, target_h, target->get_width(), target->get_height(), p->v, p->b, batches);
		}
		for (u32 i = 0; i < batches; ++i)
			p->Draw(p->b[i], shader);
		if (!done)
			break;				// cannot happen: kVertices holds the largest command
		at += done;
	}
	RCache.set_CullMode(CULL_CCW);
	RCache.set_Scissor(NULL);
}

// Use the same colour and distortion targets and the same composite as a live main menu.
// Only the moving bar's lens goes to the distortion map. Cursor and overlays follow the composite.
const u32 kMenuGroup = 1u << 8;

// Filtering the full-screen composite can carry a row of the picture beyond its original scissor.
void ClearMenuBars(const SSrm2DList& list, int w, int h)
{
	int32_t r[4];
	if (!srmd::Draw2DPictureClip(list, w, h, r))
		return;
	D3DRECT bars[4];
	u32 n = 0;
	if (r[0] > 0) bars[n++] = { 0, 0, r[0], h };
	if (r[2] < w) bars[n++] = { r[2], 0, w, h };
	if (r[1] > 0) bars[n++] = { 0, 0, w, r[1] };
	if (r[3] < h) bars[n++] = { 0, r[3], w, h };
	if (n)
		CHK_DX(HW.pDevice->Clear(n, bars, D3DCLEAR_TARGET, 0xFF000000, 1.f, 0));
}

struct CMenuPass : ISrmMenuPass
{
	const SSrm2DList& list;
	const float* rect;
	const srmd::S2DMenuScale& scale;

	CMenuPass(const SSrm2DList& l, const float bounds[4], const srmd::S2DMenuScale& s) :
		list(l), rect(bounds), scale(s) { g_srm_menu_pass = this; }
	~CMenuPass() { g_srm_menu_pass = NULL; }

	void Colour() override
	{
		// The menu can have bars. R2 normally expects the background to cover its entire target.
		CHK_DX(HW.pDevice->Clear(0, NULL, D3DCLEAR_TARGET, 0xFF000000, 1.f, 0));
		DrawList(list, Device.dwWidth, Device.dwHeight, kMenuGroup, NULL, &scale);
	}

	void Distortion() override
	{
		SSrm2DCmd cmd = {};
		cmd.prim = srmd::PRIM_QUAD;
		cmd.group = 8;
		cmd.colour = 0xFFFFFFFF;
		cmd.vertex_count = 2;
		const SSrm2DVertex v[] = { { rect[0], rect[1], 0, 0, cmd.colour }, { rect[2], rect[3], 1, 1, cmd.colour } };
		const SSrm2DList mask = { list.width, list.height, 0, 1, &cmd, v, 2 };
		DrawList(mask, Device.dwWidth, Device.dwHeight, kMenuGroup, NULL, &scale, &*g_player->lens);
	}
};

}	// namespace

ENGINE_API void SRMDraw2DPlay(const SSrm2DList& list, u32 target_w, u32 target_h, u32 group_mask, const SSrm2DGroupXf xf[32], bool menu, bool goes_on)
{
	CPlayer* p = g_player;
	if (!p || !p->source)
		return;
	// Before the test of the count: the first part of a picture can be empty.
	if (!goes_on)
		++p->frame;
	if (!list.count)
		return;
	p->geom.create(FVF::F_TL, RCache.Vertex.Buffer(), RCache.QuadIB);
	// R1 recordings can have a smaller colour target. Only group 8 uses those coordinates.
	srmd::S2DMenuScale scale = { 1.f, 1.f };
	if (menu)
		scale = srmd::Draw2DMenuScale(list, *p->source);
	float rect[4];
	if (menu && srmd::Draw2DMenuLens(list, group_mask, *p->source, rect)) {
		if (!p->lens && FS.exist("$game_textures$", "ui\\ui_magnifier.dds"))
			p->lens.create("hud\\default", "ui\\ui_magnifier");
		if (p->lens) {
			{
				CMenuPass pass(list, rect, scale);
				::Render->Render();
			}
			ClearMenuBars(list, target_w, target_h);
			group_mask &= ~kMenuGroup;
		}
	}
	DrawList(list, target_w, target_h, group_mask, xf, menu ? &scale : NULL);
	RCache.OnFrameEnd();
}
