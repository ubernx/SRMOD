#pragma once

// The 2D hooks of xrGame.dll that need more than one call of the sink (design
// D.2 rows 22 and 23, C.7.7): sprites, the inventory grid, the grenade gauge and the crosshair. The hook lines test
// g_srm_draw2d first; nothing here runs without a take. Engine header: include it after stdafx.h. Main thread.
//
// The sink takes places before the engine's shift by half a pixel, because the player shifts everything it draws
// (SrmDraw2DPlay.cpp). What the engine draws without that shift is moved here by half a pixel the other way.

#include "../../../srm_demo/SRMDraw2D.h"

// CUIStaticItem::Render: tile_x times tile_y sprites. pos, vis, tex, mirror: the item's own values (UI units, texels,
// EUIMirroring); step: pixels from one tile to the next. A film also tells its time (UI2D VIDEO).
void SRMDemo2DTiles(const ref_shader& shader, const Fvector2& pos, const Frect& vis, const Frect& tex, u32 mirror,
	const Fvector2& step, int tile_x, int tile_y, u32 colour);

// CUIStaticItem::Render(angle): the fan that the engine is about to draw, while its vertices are still locked. Four
// corners are a rotated quad, a clipped one becomes triangles.
void SRMDemo2DFan(const ref_shader& shader, const FVF::TL* v, u32 count);

// A triangle list, while its vertices are still locked: the grenade gauge.
void SRMDemo2DTris(const ref_shader& shader, const FVF::TL* v, u32 count);

// CUICellContainer::Draw: the cells of the inventory grid, each with the left half of the texture.
void SRMDemo2DGrid(const ref_shader& shader, const Fvector2& lt, const Fvector2& cell, int columns, int rows);

// CHUDCrosshair::OnRender: the four arms from 'from' to 'to' pixels off the centre, and the dot.
void SRMDemo2DCross(const ref_shader& shader, const Fvector2& centre, float from, float to, u32 colour);
