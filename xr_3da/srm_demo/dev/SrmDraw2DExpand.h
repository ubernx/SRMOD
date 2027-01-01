#pragma once

// The pure part of the 2D list player (design C.7.7, G.7, E.6a UI2D):
// a recorded 2D list becomes triangles in the pixels of the target, batched by blender, texture and scissor. The
// device part (SrmDraw2DPlay.cpp, SRMDraw2DPlay) only resolves names, sets states and draws the batches.
//
// C.7.7 names SRMDraw2DExpand with engine types (u32, Irect) and a font table without a length. This header holds the
// function with standard types and an interface for the fonts, so that the code and its unit test need no engine
// header; the C.7.7 form is not built (spec problem 2 of P25). S2DBatch and S2DGroupXf have the layout of SSrm2DBatch
// and SSrm2DGroupXf (checked in SrmDraw2DPlay.cpp).
//
// Conventions of the output (those of the recording and of tests/srm_ui_soft.h):
// - Positions are pixels of the target with pixel centres at half coordinates: a quad from (10, 10) to (20, 20) covers
//   exactly the pixels 10 to 19. The engine's own UI subtracts 0.5 before it hands vertices to Direct3D 9; the device
//   part does the same, the recording is from before that step.
// - Scale: the recorded picture is fitted into the target. Same aspect: uniform scale target height / recorded height.
//   Other aspect: the same, by the smaller ratio, centred with bars a whole number of pixels wide; then every batch
//   carries the picture's rectangle as scissor, so nothing is drawn into the bars. The list is never laid out again.
// - A group transform maps a recorded point p of that group to p x scale + (dx, dy), still in recorded pixels, before
//   the fit. Without a table (NULL) every group has scale 1 and no shift.
// - Quads, rotated quads and texts take the command's colour, triangles and lines the colour of each vertex.
// - Text is laid out as CGameFont::OnRender does: the pen floored, glyph width = texels x scale, height = height x scale,
//   advance = width x interval x, centre alignment by floor(width of the string x 0.5) x scale, right alignment by
//   floor(width of the string) (without the scale, as the engine does). A glyph of width 0, or a code at or above the
//   table's count, is not drawn and does not move the pen. Joined texts keep the x of their first fragment (P15).
// - A line becomes a quad one recorded pixel wide (scaled like everything else), centred on the segment and as long as
//   it. A line of length 0 is not drawn.
// - Blender 255 and every blender above 5 play as 0 (hud\default).
// - A text is laid out and drawn as I2DFonts::Shown gives it (by default as recorded).
//
// Pure: standard library types only, nothing throws, nothing allocates.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "../format/SrmRecordsWorld.h"

namespace srmd {

// The recorder writes the account and the computer of its machine as %user% and %pc% into every text (F.9); the file never
// holds them. For showing, 'out' gets 'text' with every %user% replaced by 'user' and every %pc% by 'computer' (NULL or
// empty: the token stays), cut to cap - 1 bytes and ended. Returns the length. A demo of another machine therefore shows
// the names of the machine that plays it.
inline size_t FillNames(const char* text, const char* user, const char* computer, char* out, size_t cap)
{
	if (!cap)
		return 0;
	size_t n = 0;
	for (const char* p = text; *p && n + 1 < cap;) {
		const char* name = NULL;
		size_t token = 0;
		if (*p == '%' && user && *user && !strncmp(p, "%user%", 6)) {
			name = user;
			token = 6;
		}
		else if (*p == '%' && computer && *computer && !strncmp(p, "%pc%", 4)) {
			name = computer;
			token = 4;
		}
		if (!name) {
			out[n++] = *p++;
			continue;
		}
		for (; *name && n + 1 < cap; ++name)
			out[n++] = *name;
		p += token;
	}
	out[n] = 0;
	return n;
}

// One draw call: triangles first_vertex .. first_vertex + vertex_count of the output, in target pixels.
struct S2DBatch
{
	uint8_t blender;			// E2DBlender, 0 to 5
	uint32_t texture;			// dict texture, 0: none
	int32_t scissor[4];			// left, top, right, bottom in target pixels (right and bottom exclusive)
	uint8_t has_scissor;
	uint32_t first_vertex, vertex_count;	// vertex_count is a multiple of 3
};

struct S2DGroupXf { float scale, dx, dy; };
struct S2DMenuScale { float x, y; };

// The table of one font as Draw2DExpand reads it: a head, then u0, v0, w of every character code (texels).
enum
{
	kFontTexWidth = 0, kFontTexHeight = 1, kFontLineHeight = 2, kFontIntervalX = 3, kFontCount = 4,
	kFontTableHead = 5,
	kFontTableFloats = kFontTableHead + 3 * kMaxGlyphs
};

// Fills 'out' from a decoded DICT FONT. False (and 'out' all zero) when a glyph does not decode or the texture has no
// size; the font's texts are then not drawn.
bool FontTable(const SDictFontView& font, float out[kFontTableFloats]);
// False: a table that nothing can be drawn with, as the zeros of a font that did not decode.
inline bool FontUsable(const float* table) { return table[kFontCount] > 0.f && table[kFontLineHeight] > 0.f; }

// Where Draw2DExpand finds the font tables. NULL: the font is unknown, its texts are not drawn.
struct I2DFonts
{
	virtual const float* Font(uint32_t dict_font) const = 0;
	// The text of a text command as it is laid out and drawn: cmd.text, or 'work' (cap bytes, ended) filled from it. The
	// player fills in the names of its machine (FillNames).
	virtual const char* Shown(const S2DCmd& cmd, char* work, size_t cap) const { (void)work; (void)cap; return cmd.text; }
protected:
	~I2DFonts() {}
};

enum { kShownText = 512 };		// bytes of a text as I2DFonts::Shown gives it, with its end

// Expands the commands of 'list' in draw order into out_v and out_b. Returns the number of batches. Stops in front of
// the first command whose output does not fit (it never writes part of a command); *commands_done (may be NULL) is
// the number of commands handled, drawn or skipped. A caller with small buffers calls again with a list that starts
// at that command (cmd + done, count - done, the same vtx): the batches then continue where the first call stopped.
// Commands that are skipped: groups outside group_mask or at or above 32, vertices outside the list, a text without
// font table, values that are not finite. A recorded size of 0 or a target of 0 gives nothing.
uint32_t Draw2DExpand(const S2DList& list, uint32_t target_w, uint32_t target_h, uint32_t group_mask,
                      const S2DGroupXf* xf_or_null, const I2DFonts* fonts_or_null, S2DVertex* out_v, uint32_t cap_v,
                      S2DBatch* out_b, uint32_t cap_b, uint32_t* commands_done, const S2DMenuScale* menu = nullptr);

// The renderer may draw the expanded picture through a surface with a different width or height, then stretch it
// to the target. Map vertices and scissors to that surface; the recorded picture's fit has already been applied.
void Draw2DToSurface(uint32_t target_w, uint32_t target_h, uint32_t surface_w, uint32_t surface_h,
                     S2DVertex* v, S2DBatch* b, uint32_t batches);

// The final composite must leave any bars outside this scissor black. False if there are no bars.
bool Draw2DPictureClip(const S2DList& list, uint32_t target_w, uint32_t target_h, int32_t area[4]);

// The transform that draws 'group' of this list at 'scale' where it stands (extra K.4) and then moved by x, y pixels of a
// picture 1080 high. The point that stays depends only on the left edge x0 and the upper edge y0 of the group, because the
// game writes the groups from there: with x0 in the left third of the picture it is x0, in the middle third the middle of
// the picture, in the right third its right edge; y0 the same from top to bottom. So a group whose digits change their
// width, or that gets a line more, does not move. The buffers are work space for Draw2DExpand. An empty group gets scale and move about (0, 0).
void Draw2DGroupPlace(const S2DList& list, uint32_t group, float scale, float x, float y, const I2DFonts* fonts_or_null,
                      S2DVertex* work_v, uint32_t cap_v, S2DBatch* work_b, uint32_t cap_b, S2DGroupXf& out);

// What the device part needs from the open take besides the list: the names of dictionary textures and the fonts.
// The player's session implements it over its reader (P23a) and hands it to SRMDraw2DPlaySource.
struct I2DPlaySource : public I2DFonts
{
	virtual const char* TextureName(uint32_t dict_texture) const = 0;	// NULL: unknown or refused
protected:
	~I2DPlaySource() {}
};

// In R1 the stock menu is drawn in a postprocess surface whose dimensions can differ from the recorded device's.
// The full background sprite gives the surface's size. Return the conversion of its axes to recorded-device pixels.
// The scale is identity if this is not the stock menu or its size cannot be established.
S2DMenuScale Draw2DMenuScale(const S2DList& list, const I2DPlaySource& source);

// Old recordings include the moving stock menu bar in the colour pass but omit its postprocess lens.
// Locate that bar in group 8 and return the lens's original recorded-pixel rectangle (left, top, right, bottom).
// The rectangle is not cropped: the player fits it and clips the picture without moving the lens texture coordinates.
bool Draw2DMenuLens(const S2DList& list, uint32_t group_mask, const I2DPlaySource& source, float out[4]);

// The pairs of blender and texture that the device part keeps (with a shader each), and which of them go when one more
// is needed. Limits: kKeepPairs pairs; kKeepBytes of .dds files; apart from these bytes at most kKeepVideos videos
// (the engine streams a video in pieces of 4096 bytes, so its file size says nothing about what it holds). A pair goes
// only to make room, the one used longest ago first among those whose leaving helps, and never one used by the frame
// being drawn. Slots do not move: the device part keeps its shader in a parallel array by slot index.
class C2DKeep
{
public:
	enum { kKeepPairs = 256, kKeepBytes = 64u << 20, kKeepVideos = 8 };

	struct SSlot
	{
		uint32_t texture;
		uint8_t blender;
		uint8_t live;			// 0: free
		uint8_t exists;			// 0: nothing to draw (missing texture, or a .dds above kKeepBytes)
		uint8_t too_big;		// a .dds above kKeepBytes: remembered so that it is not looked up again, never drawn
		uint8_t video;
		uint32_t bytes;			// counted against kKeepBytes (0 for a video and for what is not drawn)
		uint32_t used;			// the frame that used it last
	};

	C2DKeep() { Clear(); }
	void Clear();

	// The slot of a kept pair, marked as used by 'frame'; -1 when the pair is not kept.
	int32_t Find(uint32_t texture, uint8_t blender, uint32_t frame);

	// Keeps a new pair (not kept yet) for 'frame'. 'exists': the texture was found; 'video', 'bytes': what was found.
	// Returns its slot, or -1 when the pairs of 'frame' leave no room (nothing is dropped then). The slots dropped to
	// make room are written to 'dropped' (room for kKeepPairs), their count to *dropped_count; the returned slot may be
	// one of them.
	int32_t Keep(uint32_t texture, uint8_t blender, bool exists, bool video, uint32_t bytes, uint32_t frame,
	             uint32_t* dropped, uint32_t* dropped_count);

	const SSlot& Slot(uint32_t i) const { return m_slot[i]; }
	uint32_t Pairs() const { return m_pairs; }
	uint32_t Bytes() const { return m_bytes; }
	uint32_t Videos() const { return m_videos; }

private:
	void Drop(uint32_t i);

	SSlot m_slot[kKeepPairs];
	uint32_t m_pairs, m_bytes, m_videos;
};

}

#ifdef ENGINE_API
// Sets the take whose dictionary SRMDraw2DPlay uses. Every change (also to NULL) releases the textures and shaders
// the player made for the take before; the session sets NULL before its reader goes. Without a source
// SRMDraw2DPlay draws nothing. Main thread only.
ENGINE_API void SRMDraw2DPlaySource(srmd::I2DPlaySource* source_or_null);
// Batches left out since the source was set because the textures of the frame did not fit the player's limits
// (srmd::C2DKeep: 256 pairs of blender and texture, 64 MiB of .dds files, 8 videos), or because a .dds is larger
// than 64 MiB.
ENGINE_API uint32_t SRMDraw2DPlayLeftOut();
#endif
