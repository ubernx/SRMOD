// The 2D hooks of xrGame.dll that need more than one call of the sink (SrmCap2D.h). Only reads what the engine draws.

#include "stdafx.h"
#include "SrmCap2D.h"

#include "../../hudmanager.h"
#include "../../UICustomItem.h"
#include "../../../SH_Texture.h"

namespace srmd {
namespace cap_2d {		// helpers of this file (C.1: one unit, a namespace per file)

enum
{
	kFan = 16,			// vertices of a clipped quad
	kTris = 384,		// vertices of the gauge (8 sectors as shipped)
	kGrid = 3072		// vertices of one TRIANGLES command (E.6a)
};

const float kShift = 0.5f;

void Put(SSrm2DVertex& d, float x, float y, float u, float v, u32 colour)
{
	d.x = x + kShift;
	d.y = y + kShift;
	d.u = u;
	d.v = v;
	d.colour = colour;
}

void Put(SSrm2DVertex& d, const FVF::TL& s) { Put(d, s.p.x, s.p.y, s.uv.x, s.uv.y, s.color); }

}	// namespace cap_2d
}	// namespace srmd

namespace srm_cap_2d = srmd::cap_2d;		// no using directive: one unit holds every file of cap/

void SRMDemo2DTiles(const ref_shader& shader, const Fvector2& pos, const Frect& vis, const Frect& tex, u32 mirror,
	const Fvector2& step, int tile_x, int tile_y, u32 colour)
{
	CTexture* const T = RCache.get_ActiveTexture(0);
	if (!T)
		return;
	const float w = float(T->get_Width()), h = float(T->get_Height());
	if (!(w > 0.f) || !(h > 0.f))
		return;
	if (T->pTheora)
		g_srm_draw2d->Video(T, T->m_play_time != 0xFFFFFFFF ? T->m_play_time : Device.dwTimeContinual);
	Frect uv;
	uv.set(tex.x1 / w, tex.y1 / h, tex.x2 / w, tex.y2 / h);
	if (mirror == tmMirrorHorisontal || mirror == tmMirrorBoth)
		std::swap(uv.x1, uv.x2);
	if (mirror == tmMirrorVertical || mirror == tmMirrorBoth)
		std::swap(uv.y1, uv.y2);
	Fvector2 at, lt, rb;
	UI()->ClientToScreenScaled(at, pos.x, pos.y);
	// CUIStaticItem::Render starts every plain sprite at a whole pixel.
	at.x = (float)iFloor(at.x);
	at.y = (float)iFloor(at.y);
	UI()->ClientToScreenScaled(lt, vis.x1, vis.y1);
	UI()->ClientToScreenScaled(rb, vis.x2, vis.y2);
	for (int x = 0; x < tile_x; ++x)
		for (int y = 0; y < tile_y; ++y) {
			const float dx = at.x + step.x * x, dy = at.y + step.y * y;
			Frect p;
			p.set(dx + lt.x, dy + lt.y, dx + rb.x, dy + rb.y);
			g_srm_draw2d->Quad(shader._get(), T, p, uv, colour);
		}
}

void SRMDemo2DFan(const ref_shader& shader, const FVF::TL* v, u32 count)
{
	using namespace srm_cap_2d;
	if (count < 3 || count > kFan)
		return;
	// In one piece: the vertices lie in memory that is slow to read.
	FVF::TL s[kFan];
	memcpy(s, v, count * sizeof(FVF::TL));
	CTexture* const T = RCache.get_ActiveTexture(0);
	if (count == 4) {
		SSrm2DVertex corner[4];
		for (u32 i = 0; i < 4; ++i)
			Put(corner[i], s[i]);
		g_srm_draw2d->QuadRot(shader._get(), T, corner);
		return;
	}
	SSrm2DVertex tris[3 * kFan];
	u32 n = 0;
	for (u32 i = 2; i < count; ++i) {
		Put(tris[n++], s[0]);
		Put(tris[n++], s[i - 1]);
		Put(tris[n++], s[i]);
	}
	g_srm_draw2d->Tris(shader._get(), T, tris, n);
}

void SRMDemo2DTris(const ref_shader& shader, const FVF::TL* v, u32 count)
{
	using namespace srm_cap_2d;
	if (count > kTris)
		count = kTris;
	FVF::TL s[kTris];
	memcpy(s, v, count * sizeof(FVF::TL));
	SSrm2DVertex tris[kTris];
	for (u32 i = 0; i < count; ++i)
		Put(tris[i], s[i]);
	g_srm_draw2d->Tris(shader._get(), RCache.get_ActiveTexture(0), tris, count);
}

void SRMDemo2DGrid(const ref_shader& shader, const Fvector2& lt, const Fvector2& cell, int columns, int rows)
{
	using namespace srm_cap_2d;
	SSrm2DVertex v[kGrid];
	u32 n = 0;
	for (int x = 0; x < columns; ++x)
		for (int y = 0; y < rows && n + 6 <= kGrid; ++y) {
			const float x1 = float(iFloor(lt.x + cell.x * x)), x2 = float(iFloor(lt.x + cell.x + cell.x * x));
			const float y1 = float(iFloor(lt.y + cell.y * y)), y2 = float(iFloor(lt.y + cell.y + cell.y * y));
			const SSrm2DVertex a = { x1, y1, 0.f, 0.f, 0xFFFFFFFF }, b = { x2, y1, 0.5f, 0.f, 0xFFFFFFFF };
			const SSrm2DVertex c = { x2, y2, 0.5f, 1.f, 0xFFFFFFFF }, d = { x1, y2, 0.f, 1.f, 0xFFFFFFFF };
			v[n++] = a; v[n++] = b; v[n++] = c;
			v[n++] = a; v[n++] = c; v[n++] = d;
		}
	if (n)
		g_srm_draw2d->Tris(shader._get(), RCache.get_ActiveTexture(0), v, n);
}

void SRMDemo2DCross(const ref_shader& shader, const Fvector2& centre, float from, float to, u32 colour)
{
	using namespace srm_cap_2d;
	const float x = centre.x, y = centre.y;
	const float p[10][2] = {
		{ x + 1, y + from }, { x + 1, y + to }, { x + 1, y - from }, { x + 1, y - to }, { x + from + 1, y }, { x + to + 1, y },
		{ x - from, y }, { x - to, y }, { x, y }, { x + 1, y }
	};
	SSrm2DVertex v[10];
	for (u32 i = 0; i < 10; ++i)
		Put(v[i], p[i][0], p[i][1], 0.f, 0.f, colour);
	g_srm_draw2d->Lines(shader._get(), v, 10);
}
