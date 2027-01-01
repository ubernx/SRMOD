#pragma once

// The arithmetic of the recording indicator and of the chain code (design
// D.7, F.7); SrmIndicator.cpp draws them. Integers only, so the test and the game give the same pixels.
//
// Pure: standard library only, nothing allocates, nothing throws.

#include "../crypto/SrmCrypto.h"

#include <stdint.h>

namespace srmd {

enum { kChainCodeLength = 6 };

// Base 32 (RFC 4648: A to Z, 2 to 7, so no 0, 1 or 8 to take for a letter) of the first 30 bits of a chain head.
inline void ChainCode(const SSha256& head, char out[kChainCodeLength + 1])
{
	const uint32_t bits = (uint32_t)head.b[0] << 24 | (uint32_t)head.b[1] << 16 | (uint32_t)head.b[2] << 8 | head.b[3];
	for (int i = 0; i < kChainCodeLength; ++i)
		out[i] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567"[bits >> (27 - 5 * i) & 31];
	out[kChainCodeLength] = 0;
}

struct SPixelRect { long x1, y1, x2, y2; };		// right and bottom are outside, as in a D3DRECT

// The indicator as filled rectangles: a dark box, the dot and the length of the take in digits of 3 x 5 cells.
struct SIndicatorShape
{
	enum { kDot = 40, kText = 96 };
	SPixelRect box;
	SPixelRect dot[kDot];
	uint32_t dot_count;
	SPixelRect text[kText];
	uint32_t text_count;
};

// "m:ss", from one hour on "h:mm:ss", at most 999 hours. 'cells' gets digits 0 to 9 and 10 for a colon.
inline uint32_t TakeLengthCells(uint64_t seconds, uint8_t cells[9])
{
	const uint64_t last = 999 * 3600 + 3599;
	const uint32_t s = (uint32_t)(seconds < last ? seconds : last);
	const uint32_t h = s / 3600, m = s / 60 % 60;
	uint32_t n = 0;
	if (h >= 100) cells[n++] = (uint8_t)(h / 100);
	if (h >= 10) cells[n++] = (uint8_t)(h / 10 % 10);
	if (h) {
		cells[n++] = (uint8_t)(h % 10);
		cells[n++] = 10;
	}
	if (h || m >= 10) cells[n++] = (uint8_t)(m / 10);
	cells[n++] = (uint8_t)(m % 10);
	cells[n++] = 10;
	cells[n++] = (uint8_t)(s % 60 / 10);
	cells[n++] = (uint8_t)(s % 10);
	return n;
}

// Top right corner of a picture of width x height pixels. One cell is height / 360 pixels.
inline void IndicatorShape(uint32_t width, uint32_t height, uint64_t seconds, SIndicatorShape& out)
{
	// Five rows per sign, three bits per row, the left cell is the high bit.
	static const uint8_t glyph[11][5] = {
		{ 7, 5, 5, 5, 7 }, { 2, 6, 2, 2, 7 }, { 7, 1, 7, 4, 7 }, { 7, 1, 7, 1, 7 }, { 5, 5, 7, 1, 1 }, { 7, 4, 7, 1, 7 },
		{ 7, 4, 7, 5, 7 }, { 7, 1, 1, 1, 1 }, { 7, 5, 7, 5, 7 }, { 7, 5, 7, 1, 7 }, { 0, 4, 0, 4, 0 }
	};
	uint8_t cells[9];
	const uint32_t count = TakeLengthCells(seconds, cells);

	long u = (long)((height + 180) / 360);
	u = u < 1 ? 1 : u > 8 ? 8 : u;
	const long margin = 4 * u, pad = 2 * u, d = 5 * u;
	long text_width = -u;
	for (uint32_t i = 0; i < count; ++i)
		text_width += cells[i] == 10 ? 2 * u : 4 * u;

	out.box.x2 = (long)width - margin;
	out.box.x1 = out.box.x2 - (pad + d + pad + text_width + pad);
	out.box.y1 = margin;
	out.box.y2 = margin + pad + d + pad;

	const long top = out.box.y1 + pad;
	long x = out.box.x1 + pad;
	out.dot_count = 0;
	for (long row = 0; row < d; ++row) {
		const long dy = 2 * row + 1 - d;
		long skip = 0;
		while (skip < d / 2 && (2 * skip + 1 - d) * (2 * skip + 1 - d) + dy * dy > d * d)
			++skip;
		const SPixelRect r = { x + skip, top + row, x + d - skip, top + row + 1 };
		out.dot[out.dot_count++] = r;
	}
	x += d + pad;

	out.text_count = 0;
	for (uint32_t i = 0; i < count; ++i) {
		for (long row = 0; row < 5; ++row) {
			const uint32_t bits = glyph[cells[i]][row];
			for (long c = 0; c < 3; ) {
				long e = c;
				while (e < 3 && bits >> (2 - e) & 1)
					++e;
				if (e > c) {
					const SPixelRect r = { x + c * u, top + row * u, x + e * u, top + (row + 1) * u };
					out.text[out.text_count++] = r;
				}
				c = e + 1;
			}
		}
		x += cells[i] == 10 ? 2 * u : 4 * u;
	}
}

}	// namespace srmd
