#pragma once

// The text and the shape of the label at the right, below the messages of the game, which names what is on that a normal run
// does not have, and the shape of the notice of the main menu (SrmNotice.h has its text). SrmIndicator.cpp draws them.
// Integers only, so the test and the game give the same pixels.
//
// Pure: standard library only, nothing allocates, nothing throws.

#include "SrmIndicator.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

namespace srmd {

enum
{
	kLabelNames = 4,		// names in the label; the others are counted
	kLabelText = 320,
	kTextLines = 40,
	kTextRects = 4096
};

// 'total' names are in effect, 'names' holds the first kLabelNames of them. None: an empty text, and no label. Only a load ends
// 'until_load' of them; when there are no others, the label does not offer srm_pure 1 or a switch.
inline void LabelText(bool pure, const char* const* names, uint32_t total, uint32_t until_load, char (&out)[kLabelText])
{
	out[0] = 0;
	if (!total)
		return;
	size_t used = 0;
	const auto add = [&](const char* text) {
		while (*text && used + 1 < kLabelText)
			out[used++] = *text++;
		out[used] = 0;
	};
	add(pure || until_load >= total ? "NOT PURE: " : "NOT PURE: SET SRM_PURE 1 OR SWITCH OFF: ");
	for (uint32_t i = 0; i < total && i < kLabelNames; ++i) {
		if (i)
			add(", ");
		add(names[i]);
	}
	if (total > kLabelNames) {
		char more[16];
		snprintf(more, sizeof(more), " +%u", (unsigned)(total - kLabelNames));
		add(more);
	}
}

// Seven rows of a sign, five bits per row, the left cell is the high bit. A sign without a picture is a question mark.
inline const uint8_t* LabelGlyph(char c)
{
	static const struct { char sign; uint8_t row[7]; } font[] = {
		{ '?', { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04 } }, { ' ', { 0, 0, 0, 0, 0, 0, 0 } },
		{ 'A', { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } }, { 'B', { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E } },
		{ 'C', { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E } }, { 'D', { 0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E } },
		{ 'E', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F } }, { 'F', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 } },
		{ 'G', { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F } }, { 'H', { 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
		{ 'I', { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E } }, { 'J', { 0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C } },
		{ 'K', { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 } }, { 'L', { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F } },
		{ 'M', { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 } }, { 'N', { 0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11 } },
		{ 'O', { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } }, { 'P', { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 } },
		{ 'Q', { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D } }, { 'R', { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 } },
		{ 'S', { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E } }, { 'T', { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 } },
		{ 'U', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } }, { 'V', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04 } },
		{ 'W', { 0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A } }, { 'X', { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 } },
		{ 'Y', { 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04 } }, { 'Z', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F } },
		{ '0', { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E } }, { '1', { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E } },
		{ '2', { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F } }, { '3', { 0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E } },
		{ '4', { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 } }, { '5', { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E } },
		{ '6', { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E } }, { '7', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 } },
		{ '8', { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E } }, { '9', { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C } },
		{ ':', { 0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00 } }, { ',', { 0x00, 0x00, 0x00, 0x00, 0x0C, 0x04, 0x08 } },
		{ '.', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C } }, { '-', { 0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00 } },
		{ '+', { 0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00 } }, { '_', { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1F } },
		{ '(', { 0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02 } }, { ')', { 0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08 } },
		{ '/', { 0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x00 } }
	};
	if (c >= 'a' && c <= 'z')
		c = (char)(c - 'a' + 'A');
	for (const auto& g : font)
		if (g.sign == c)
			return g.row;
	return font[0].row;
}

struct SWrapped { uint32_t start, length; };

// Lines of at most 'columns' signs: broken at a blank, inside a word only when the word is longer than a line.
// Text behind the last of kTextLines lines is left out.
inline uint32_t WrapText(const char* text, uint32_t columns, SWrapped (&lines)[kTextLines])
{
	uint32_t n = 0, at = 0;
	while (text[at] && n < kTextLines) {
		uint32_t end = at, blank = 0;
		while (text[end] && end - at < columns) {
			if (text[end] == ' ')
				blank = end;
			++end;
		}
		const bool full = text[end] && text[end] != ' ';
		if (full && blank > at)
			end = blank;
		lines[n].start = at;
		lines[n++].length = end - at;
		at = end;
		if (text[at] == ' ')
			++at;
	}
	return n;
}

// A text as filled rectangles in its box. A sign is 5 x 7 cells of u pixels, one cell apart, two between the lines and
// around the text.
struct STextShape
{
	SPixelRect box;
	SPixelRect text[kTextRects];
	uint32_t text_count;
};

// The box begins at 0, 0; MoveShape puts it in its place.
inline void TextShape(const char* text, long u, uint32_t columns, STextShape& out)
{
	SWrapped lines[kTextLines];
	const uint32_t n = WrapText(text, columns, lines);
	const long pad = 2 * u;
	uint32_t widest = 0;
	out.text_count = 0;
	for (uint32_t l = 0; l < n; ++l) {
		widest = lines[l].length > widest ? lines[l].length : widest;
		for (uint32_t i = 0; i < lines[l].length; ++i) {
			uint8_t left[7];
			memcpy(left, LabelGlyph(text[lines[l].start + i]), sizeof(left));
			const long x = pad + (long)i * 6 * u, y = pad + (long)l * 9 * u;
			// Every run of cells goes down as far as the rows below have the whole run, so that few rectangles are left.
			for (int row = 0; row < 7; ++row)
				for (int c = 0; c < 5; ++c) {
					if (!(left[row] >> (4 - c) & 1))
						continue;
					int e = c;
					uint8_t run = 0;
					for (; e < 5 && left[row] >> (4 - e) & 1; ++e)
						run = (uint8_t)(run | 1 << (4 - e));
					int bottom = row;
					for (; bottom < 7 && (left[bottom] & run) == run; ++bottom)
						left[bottom] = (uint8_t)(left[bottom] & ~run);
					if (out.text_count < kTextRects) {
						const SPixelRect r = { x + c * u, y + row * u, x + e * u, y + bottom * u };
						out.text[out.text_count++] = r;
					}
				}
		}
	}
	out.box.x1 = out.box.y1 = 0;
	out.box.x2 = 2 * pad + (widest ? (long)widest * 6 * u - u : 0);
	out.box.y2 = 2 * pad + (n ? (long)n * 9 * u - 2 * u : 0);
}

inline void MoveShape(STextShape& s, long x, long y)
{
	s.box.x1 += x; s.box.x2 += x; s.box.y1 += y; s.box.y2 += y;
	for (uint32_t i = 0; i < s.text_count; ++i) {
		SPixelRect& r = s.text[i];
		r.x1 += x; r.x2 += x; r.y1 += y; r.y2 += y;
	}
}

// The label: left of the column of icons that the HUD has at the right edge (x 955 of 1024 in maingame.xml), below the last
// of the messages in the middle and of the countdown at the right. That is main_task: y 120 of 768 in the ui_custom_msgs.xml of
// the game's archives, and two lines ("Task complete:" and the title). Its font has one of three textures, by the width of the
// picture (GetFontTexName in HUDManager.cpp), with lines of 28 (26 in most languages), 32 or 45 pixels. The label is 40 % of
// the picture wide, but does not reach the speedrun timer in its default place, whose rows end 405 pixels from the left at
// every size, nor the crosshair of 800x600. A very long name goes on in the next line there.
inline void LabelShape(const char* text, uint32_t width, uint32_t height, STextShape& out)
{
	SIndicatorShape indicator;
	IndicatorShape(width, height, 0, indicator);
	const long u = indicator.box.y1 / 4;		// its cell
	const long right = (long)width * 950 / 1024;
	const long wanted = (long)width * 2 / 5 / (6 * u), room = (right - 420 - 3 * u) / (6 * u);
	const long columns = wanted < room ? wanted : room;
	TextShape(text, u, (uint32_t)(columns < 16 ? 16 : columns), out);
	const long line = width <= 800 ? 28 : width <= 1280 ? 32 : 45;
	MoveShape(out, right - out.box.x2, (long)height * 120 / 768 + 2 * line + 2 * u);
}

// The notice: at the bottom of the picture, in the middle, as wide as the picture allows, so that it stays below the buttons of
// the menu. The console, where the answer is typed, has the upper half. A picture below 1024 has no room for all lines there;
// then they stand left of the buttons, which begin at x 590 of 1024 (ui_mm_main.xml).
inline void NoticeShape(const char* text, uint32_t width, uint32_t height, STextShape& out)
{
	const long u = height < 1080 ? 2 : (long)(height / 360);
	const long room = width < 1024 ? (long)width * 588 / 1024 : (long)width;
	TextShape(text, u, (uint32_t)((room - (width < 1024 ? 5 : 12) * u) / (6 * u)), out);
	MoveShape(out, (room - out.box.x2) / 2, (long)height - 4 * u - out.box.y2);
}

}	// namespace srmd
