#pragma once

// The faint pattern over the silhouette of the motion icon (ui\ui_hud, 65 x 75 texels, CUIMotionIcon): which part of the
// silhouette belongs to which cell, the shade of a cell and the corners of the mesh. What the cells hold is described in
// the maintainers' documents.
//
// The sprite is cut into 13 x 15 tiles of 5 x 5 texels. A letter names the cell a tile belongs to, a dot means that the
// tile keeps the middle shade. Every state has all 16 cells, and the cells of a state cover the silhouette about evenly.
//
// Pure: no engine header, no state, whole numbers except for the corners.

#include <math.h>
#include <stdint.h>

namespace srmd
{

enum
{
	kHudTintCols	= 13,
	kHudTintRows	= 15,
	kHudTintTiles	= kHudTintCols * kHudTintRows,
	kHudTintCells	= 16,
	kHudTintStates	= 6,		// in the order of CUIMotionIcon::EState
	kHudTintStep	= 4,		// steps of the vertex colour between the middle shade and a light or a dark cell
	kHudTintRed		= 191		// red of the vertex colour, the same for every shade
};

// The two values of a pattern: 4 bits go into the cells a to h, widened to 8, and 8 bits into the cells i to p.
struct SHudTint
{
	uint32_t	first;			// 0..15
	uint32_t	second;			// 0..255
	bool		second_on;		// false: the cells i to p keep the middle shade
};

inline const char* HudTintMap(int state)
{
	static const char* const kMap[kHudTintStates] =
	{
	// normal
	".....mm......"
	".....mm......"
	"....oom......"
	"....ffi......"
	"....ggih....."
	"....aahh....."
	"....aak......"
	".....bk......"
	"....bbc......"
	"....nncc....."
	"....jddp....."
	"....jpp......"
	"...ll.e......"
	"...lleeee...."
	".............",
	// crouch
	"............."
	"............."
	"............."
	".....aa.n...."
	"...bbaannn..."
	"...mbllnn...."
	"...mii......."
	"..ccci......."
	"..hhgj......."
	"...hgjjj....."
	"...ddee......"
	"..oodpp......"
	".kko.f......."
	".kkkfff......"
	".............",
	// creep
	"............."
	"............."
	"............."
	"............."
	"............."
	"............."
	".....nn......"
	"....iin.kkk.."
	"...llcookk..."
	"...ggcmmk...."
	"...haam......"
	"...hdde......"
	".jjffeep....."
	".jjbbbppp...."
	"....b........",
	// climb
	"........o...."
	".......oo...."
	"....aaaoo...."
	"....naaoo...."
	"....inmmm...."
	"....ikkmm...."
	"....ee..m...."
	"....hhffg...."
	"....ppfgg...."
	".....ddgg...."
	".....jjll...."
	".....bbll...."
	"......bcc...."
	"......ccc...."
	"......c......",
	// run
	"............."
	".....aa.p...."
	"...ggaappp..."
	"...mgjjpp...."
	"...mhhj......"
	"..eekh......."
	"..eek........"
	"..iibb......."
	"...ibdd......"
	"...oodd......"
	"..ccoff......"
	"..cc.ff......"
	".nn..l......."
	".nnn.lll....."
	".............",
	// sprint
	".......oo...."
	".......oo...."
	".....ggfo...."
	"....kkgfppp.."
	"....kkeepp..."
	".....maap...."
	".....maa....."
	".....ilbb...."
	".....ilbb...."
	".....ccdd...."
	"....nccdd...."
	"...nnhhh....."
	"...jj.hh....."
	"..jjj........"
	"....j........",
	};
	return state >= 0 && state < kHudTintStates ? kMap[state] : nullptr;
}

// The cell of a tile, 0..15, or -1.
inline int HudTintCell(int state, int col, int row)
{
	const char* map = HudTintMap(state);
	if (!map || col < 0 || col >= kHudTintCols || row < 0 || row >= kHudTintRows)
		return -1;
	const char c = map[row * kHudTintCols + col];
	return c == '.' ? -1 : c - 'a';
}

// 4 bits as 8, any two results differ in at least 4 bits and none is all zeros or all ones: the extended Hamming code
// with two bits turned over. Bit n belongs to cell n.
inline uint32_t HudTintWiden(uint32_t v)
{
	const uint32_t rows[4] = { 0x0F, 0x33, 0x55, 0xFF };
	uint32_t word = 0x81;
	for (int i = 0; i < 4; i++)
		if (v >> i & 1)
			word ^= rows[i];
	return word;
}

// The shade of a cell: 1 light, -1 dark, 0 middle.
inline int HudTintShade(const SHudTint& t, int cell)
{
	if (cell < 0 || cell >= kHudTintCells || (cell >= 8 && !t.second_on))
		return 0;
	const uint32_t bits = cell < 8 ? HudTintWiden(t.first) : t.second;
	return bits >> (cell & 7) & 1 ? 1 : -1;
}

// The vertex colour so many steps from the middle shade, -kHudTintStep..kHudTintStep, A8R8G8B8.
inline uint32_t HudTintStepColour(int steps)
{
	const uint32_t v = uint32_t(255 - kHudTintStep + steps);
	return 0xFF000000u | uint32_t(kHudTintRed) << 16 | v << 8 | v;
}

// The vertex colour of a shade.
inline uint32_t HudTintColour(int shade)
{
	return HudTintStepColour(shade * kHudTintStep);
}

// The vertex colours of all tiles, row by row. False: no such state, nothing is written.
inline bool HudTintColours(int state, const SHudTint& t, uint32_t out[kHudTintTiles])
{
	if (!HudTintMap(state))
		return false;
	for (int i = 0; i < kHudTintTiles; i++)
		out[i] = HudTintColour(HudTintShade(t, HudTintCell(state, i % kHudTintCols, i / kHudTintCols)));
	return true;
}

// Corner i of 0..count along a side of the sprite, in pixels from its origin, which lies on a whole pixel. The inner
// corners lie on whole pixels too, the last one at the true size. The texture coordinate of a corner is its share of
// the size. The -0.5 of the vertices comes on top.
inline float HudTintCorner(float size, int count, int i)
{
	return i <= 0 ? 0.f : (i >= count ? size : floorf(size * float(i) / float(count) + 0.5f));
}

} // namespace srmd
