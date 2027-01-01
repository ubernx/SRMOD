#pragma once

// The 2D sink of the srm demo recorder and the 2D list player (design
// C.7.7, D.2 rows 21 to 24, 32, 33, 36, D.5, E.6a UI2D). Engine header: include it after the engine's stdafx.h.
//
// The UI code of the exe and of xrGame calls the sink at each draw:
//
//     if (g_srm_draw2d) g_srm_draw2d->Quad(shader, texture, pos, uv, colour);
//
// g_srm_draw2d is NULL while no take records, while srm_demos_record_ui is 0 and in every frame that the rate limit
// skips (srm_demos_ui_hz), so the cost is one load and one test per draw then. The sink only copies (dev/
// SrmDraw2DSink.cpp); it lives in the exe, main thread only.
//
// Group and Scissor hold until they are changed inside one presented frame; every frame starts with group 16
// (other overlays), no scissor and no mask. Text is the font's flush (CGameFont::OnRender) with the live scale; a
// flush outside a scene (g_bRendering FALSE) is ignored.

#include "format/SrmRecordsWorld.h"

class CTexture;
class CGameFont;

typedef srmd::S2DVertex SSrm2DVertex;        // device pixels before the engine's rounding
typedef srmd::S2DCmd    SSrm2DCmd;
typedef srmd::S2DList   SSrm2DList;

struct ISrmDraw2DSink {
	virtual void Group   (u32 group) = 0;                         // group ids of E.6; holds until changed
	virtual void Scissor (const Irect* rect_or_null) = 0;
	virtual void TextMask(BOOL on) = 0;                           // text until off is stored as '*' of equal length (edit controls)
	virtual void Quad    (const void* shader, CTexture* texture, const Frect& pos, const Frect& uv, u32 colour) = 0;   // texture NULL: plain rectangle
	virtual void QuadRot (const void* shader, CTexture* texture, const SSrm2DVertex corner[4]) = 0;
	virtual void Text    (CGameFont* font, CTexture* texture, float x, float y, float height, float scale,
	                      u32 colour, u32 align, LPCSTR text) = 0;                // at most 127 bytes
	virtual void Tris    (const void* shader, CTexture* texture, const SSrm2DVertex* v, u32 count) = 0;   // 3 per triangle
	virtual void Lines   (const void* shader, const SSrm2DVertex* v, u32 count) = 0;                      // 2 per line
	virtual void Video   (CTexture* texture, u32 time_ms) = 0;
	virtual void TextTag (u32 tag) = 0;                           // of the next Text: its g_srm_text_tag; 0: group and mask in force
protected: ~ISrmDraw2DSink() {}
};
ENGINE_API extern ISrmDraw2DSink* g_srm_draw2d;                   // NULL when off and in frames the rate limit skips

// A font collects its texts and draws them later, the game's fonts all texts of the HUD, the messages and the dialogs in
// one flush. So every text takes this word along when it is written (CGameFont::Out, a load and a store), and the flush
// hands it back through TextTag. Group and TextMask of the sink set it; 0 in frames without a list.
enum { SRMD_TEXT_GROUP = 0xFF, SRMD_TEXT_MASKED = 0x100 };
ENGINE_API extern u32 g_srm_text_tag;

struct SSrm2DBatch   { u8 blender; u32 texture; Irect scissor; u8 has_scissor; u32 first_vertex, vertex_count; };   // triangles, target pixels
struct SSrm2DGroupXf { float scale, dx, dy; };
// Pure part of the player (unit-tested): srmd::Draw2DExpand in dev/SrmDraw2DExpand.h, with standard types and an
// interface for the fonts; the form with a font table without a length is not built (spec problem 2 of P25).
// Device part: resolves dictionary ids after the existence check, sets every state, draws, then RCache.OnFrameEnd().
// goes_on: a further part of the picture of the call before. The textures of one picture do not push each other out.
ENGINE_API void SRMDraw2DPlay(const SSrm2DList& list, u32 target_w, u32 target_h, u32 group_mask, const SSrm2DGroupXf xf[32], bool menu = false, bool goes_on = false);
// Only set during the renderer's two passes for a recorded menu. There is no live dialog or world to draw.
struct ISrmMenuPass {
	virtual void Colour() = 0;
	virtual void Distortion() = 0;
protected: ~ISrmMenuPass() {}
};
ENGINE_API extern ISrmMenuPass* g_srm_menu_pass;
// The transform of one group for the call above: 'scale' where the group stands, moved by x, y pixels of a 1080p picture.
ENGINE_API void SRMDraw2DPlace(const SSrm2DList& list, u32 group, float scale, float x, float y, SSrm2DGroupXf& out);
