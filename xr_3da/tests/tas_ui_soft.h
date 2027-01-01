// Test-only tools of the TAS editor's front end (not part of any vcxproj): a software renderer
// of the interface's draw lists and a PNG writer. The preview tool renders every screen of the
// editor with them, so the interface can be judged by eye without the game; the unit test uses
// them to check what reaches the pixels.
//
// The renderer is the reference for the conventions of ui/TasUiDraw.h, which the game's
// renderer has to reproduce: pixel centres at half coordinates, the top-left fill rule, the atlas
// filtered between texel centres and clamped at its border, vertex colour times texel,
// straight-alpha blending, one scissor rectangle per command.
#pragma once

#include <stdio.h>
#include <math.h>
#include <string.h>
#include <vector>
#include "ui/TasUiDraw.h"
#include "ui/TasEdWorldDraw.h"

namespace tased { namespace ui {

namespace soft_detail {

const int kSubpixel = 256;              // vertex positions are rounded to 1/256 of a pixel

struct SCorner { long long x, y; float u, v, a, r, g, b; };

inline void ToCorner(const SVertex& in, SCorner& out)
{
	out.x = (long long)floor((double)in.x * kSubpixel + 0.5);
	out.y = (long long)floor((double)in.y * kSubpixel + 0.5);
	out.u = in.u; out.v = in.v;
	out.a = (float)(in.color >> 24); out.r = (float)((in.color >> 16) & 0xFF);
	out.g = (float)((in.color >> 8) & 0xFF); out.b = (float)(in.color & 0xFF);
}

// The atlas at a point: the four nearest texels, weighted by distance. Out: alpha, red, green,
// blue, each 0 to 1.
inline void Sample(const SAtlas& atlas, float u, float v, float out[4])
{
	float x = u * (float)atlas.width - 0.5f, y = v * (float)atlas.height - 0.5f;
	float left = floorf(x), top = floorf(y);
	float tx = x - left, ty = y - top;
	int x0 = (int)left, y0 = (int)top, x1 = x0 + 1, y1 = y0 + 1;
	if (x0 < 0) x0 = 0; if (x0 > atlas.width - 1) x0 = atlas.width - 1;
	if (x1 < 0) x1 = 0; if (x1 > atlas.width - 1) x1 = atlas.width - 1;
	if (y0 < 0) y0 = 0; if (y0 > atlas.height - 1) y0 = atlas.height - 1;
	if (y1 < 0) y1 = 0; if (y1 > atlas.height - 1) y1 = atlas.height - 1;
	const unsigned c00 = atlas.pixels[(size_t)y0 * atlas.width + x0], c10 = atlas.pixels[(size_t)y0 * atlas.width + x1];
	const unsigned c01 = atlas.pixels[(size_t)y1 * atlas.width + x0], c11 = atlas.pixels[(size_t)y1 * atlas.width + x1];
	for (int k = 0; k < 4; ++k)
	{
		int shift = 24 - k * 8;
		float a = (float)((c00 >> shift) & 0xFF), b = (float)((c10 >> shift) & 0xFF);
		float c = (float)((c01 >> shift) & 0xFF), d = (float)((c11 >> shift) & 0xFF);
		float upper = a + (b - a) * tx, lower = c + (d - c) * tx;
		out[k] = (upper + (lower - upper) * ty) / 255.f;
	}
}

inline unsigned Blend(unsigned under, float alpha, float r, float g, float b)
{
	float ur = (float)((under >> 16) & 0xFF), ug = (float)((under >> 8) & 0xFF), ub = (float)(under & 0xFF);
	int out_r = (int)(ur + (r - ur) * alpha + 0.5f), out_g = (int)(ug + (g - ug) * alpha + 0.5f), out_b = (int)(ub + (b - ub) * alpha + 0.5f);
	if (out_r < 0) out_r = 0; if (out_r > 255) out_r = 255;
	if (out_g < 0) out_g = 0; if (out_g > 255) out_g = 255;
	if (out_b < 0) out_b = 0; if (out_b > 255) out_b = 255;
	return 0xFF000000 | ((unsigned)out_r << 16) | ((unsigned)out_g << 8) | (unsigned)out_b;
}

// One triangle into the pixels x0 <= x < x1, y0 <= y < y1 of a picture `width` wide.
// A pixel is drawn when its centre is inside the triangle; a centre exactly on an edge belongs to
// the triangle whose top or left edge it is, so neighbours never draw a pixel twice or not at all.
inline void Triangle(const SAtlas& atlas, SCorner c0, SCorner c1, SCorner c2, int x0, int y0, int x1, int y1, int width, unsigned* pixels)
{
	long long area = (c1.x - c0.x) * (c2.y - c0.y) - (c1.y - c0.y) * (c2.x - c0.x);
	if (area == 0) return;
	if (area < 0) { SCorner keep = c1; c1 = c2; c2 = keep; area = -area; }

	const long long half = kSubpixel / 2;
	long long min_x = c0.x < c1.x ? c0.x : c1.x; if (c2.x < min_x) min_x = c2.x;
	long long max_x = c0.x > c1.x ? c0.x : c1.x; if (c2.x > max_x) max_x = c2.x;
	long long min_y = c0.y < c1.y ? c0.y : c1.y; if (c2.y < min_y) min_y = c2.y;
	long long max_y = c0.y > c1.y ? c0.y : c1.y; if (c2.y > max_y) max_y = c2.y;
	double first_x = ceil((double)(min_x - half) / kSubpixel), last_x = floor((double)(max_x - half) / kSubpixel);
	double first_y = ceil((double)(min_y - half) / kSubpixel), last_y = floor((double)(max_y - half) / kSubpixel);
	if (first_x < x0) first_x = x0; if (last_x > x1 - 1) last_x = x1 - 1;
	if (first_y < y0) first_y = y0; if (last_y > y1 - 1) last_y = y1 - 1;
	if (first_x > last_x || first_y > last_y) return;
	const int px0 = (int)first_x, px1 = (int)last_x, py0 = (int)first_y, py1 = (int)last_y;

	// Edge k lies opposite corner k; its function is positive inside and is the weight of corner k.
	const SCorner* from[3] = { &c1, &c2, &c0 };
	const SCorner* to[3] = { &c2, &c0, &c1 };
	long long row[3], step_x[3], step_y[3], bias[3];
	const long long start_x = (long long)px0 * kSubpixel + half, start_y = (long long)py0 * kSubpixel + half;
	for (int k = 0; k < 3; ++k)
	{
		long long dx = to[k]->x - from[k]->x, dy = to[k]->y - from[k]->y;
		row[k] = dx * (start_y - from[k]->y) - dy * (start_x - from[k]->x);
		step_x[k] = -dy * kSubpixel; step_y[k] = dx * kSubpixel;
		bias[k] = (dy < 0 || (dy == 0 && dx > 0)) ? 0 : -1;                  // a left or a top edge owns its pixels
	}

	const bool flat = c0.u == c1.u && c0.u == c2.u && c0.v == c1.v && c0.v == c2.v;    // one texel for the whole triangle
	float texel[4] = { 1, 1, 1, 1 };
	if (flat) Sample(atlas, c0.u, c0.v, texel);
	const double per_area = 1.0 / (double)area;
	for (int y = py0; y <= py1; ++y)
	{
		long long w0 = row[0], w1 = row[1], w2 = row[2];
		unsigned* line = pixels + (size_t)y * width;
		for (int x = px0; x <= px1; ++x, w0 += step_x[0], w1 += step_x[1], w2 += step_x[2])
		{
			if (w0 + bias[0] < 0 || w1 + bias[1] < 0 || w2 + bias[2] < 0) continue;
			float l0 = (float)((double)w0 * per_area), l1 = (float)((double)w1 * per_area), l2 = 1 - l0 - l1;
			if (!flat) Sample(atlas, l0 * c0.u + l1 * c1.u + l2 * c2.u, l0 * c0.v + l1 * c1.v + l2 * c2.v, texel);
			float alpha = (l0 * c0.a + l1 * c1.a + l2 * c2.a) * texel[0] / 255.f;
			if (alpha <= 0) continue;
			if (alpha > 1) alpha = 1;
			line[x] = Blend(line[x], alpha, (l0 * c0.r + l1 * c1.r + l2 * c2.r) * texel[1],
				(l0 * c0.g + l1 * c1.g + l2 * c2.g) * texel[2], (l0 * c0.b + l1 * c1.b + l2 * c2.b) * texel[3]);
		}
		row[0] += step_y[0]; row[1] += step_y[1]; row[2] += step_y[2];
	}
}

}   // namespace soft_detail

// Draws a list over the picture that is in `pixels` (0xAARRGGBB, width by height, opaque).
inline void SoftDraw(const CDrawList& list, const SAtlas& atlas, int width, int height, std::vector<unsigned>& pixels)
{
	using namespace soft_detail;
	if (width <= 0 || height <= 0 || pixels.size() != (size_t)width * height || atlas.pixels.empty()) return;
	const std::vector<SVertex>& vertices = list.Vertices();
	const std::vector<unsigned short>& indices = list.Indices();
	for (size_t k = 0; k < list.Commands().size(); ++k)
	{
		const SCommand& command = list.Commands()[k];
		// The scissor: the pixels whose centres are inside the clip, cut to the picture.
		double left = ceil((double)command.clip.x0 - 0.5), right = ceil((double)command.clip.x1 - 0.5);
		double top = ceil((double)command.clip.y0 - 0.5), bottom = ceil((double)command.clip.y1 - 0.5);
		if (left < 0) left = 0; if (top < 0) top = 0;
		if (right > width) right = width; if (bottom > height) bottom = height;
		if (left >= right || top >= bottom) continue;
		for (unsigned i = 0; i + 2 < command.index_count; i += 3)
		{
			SCorner corner[3];
			for (int c = 0; c < 3; ++c) ToCorner(vertices[command.first_vertex + indices[command.first_index + i + c]], corner[c]);
			Triangle(atlas, corner[0], corner[1], corner[2], (int)left, (int)top, (int)right, (int)bottom, width, &pixels[0]);
		}
	}
}

inline void SoftRender(const CDrawList& list, const SAtlas& atlas, int width, int height, unsigned background, std::vector<unsigned>& out_pixels)
{
	if (width <= 0 || height <= 0) { out_pixels.clear(); return; }
	out_pixels.assign((size_t)width * height, background);
	SoftDraw(list, atlas, width, height, out_pixels);
}

// ---------------------------------------------------------------------------------------------
// The world layer's 3D lists (ui/TasEdWorldDraw.h), projected with the frame's matrices. The
// picture keeps a depth buffer of distances from the eye. A pass either writes depth (the scene the
// preview stands in for the level) or tests against it with a small allowance, so that what lies
// on a surface is not hidden by it; the editor's own passes never write depth. A triangle with a
// corner behind the eye is not drawn (scenes cut large faces into tiles). Colours are blended as
// the 2D lists are. Lines are one pixel wide.
// ---------------------------------------------------------------------------------------------
struct SSoftWorld {
	int width, height;                  // the picture, often a multiple of the screen for smooth edges
	std::vector<unsigned> pixels;
	std::vector<float> depth;           // distance along the view, FLT_MAX where nothing was written
};

namespace soft_detail {

struct SWorldCorner { double x, y, inv_w; float a, r, g, b; };

inline bool ToWorldCorner(const tased::SMat4& vp, const tased::SWorldVertex& v, int width, int height, SWorldCorner& out)
{
	const float* m = vp.m;
	const double w = v.x * m[3] + v.y * m[7] + v.z * m[11] + m[15];
	if (w < 1e-3) return false;
	const double x = v.x * m[0] + v.y * m[4] + v.z * m[8] + m[12];
	const double y = v.x * m[1] + v.y * m[5] + v.z * m[9] + m[13];
	out.x = (0.5 + 0.5 * x / w) * width; out.y = (0.5 - 0.5 * y / w) * height; out.inv_w = 1 / w;
	out.a = (float)(v.color >> 24) / 255.f; out.r = (float)((v.color >> 16) & 0xFF); out.g = (float)((v.color >> 8) & 0xFF); out.b = (float)(v.color & 0xFF);
	return true;
}

inline bool DepthPasses(float stored, float w, bool test)
{
	return !test || w <= stored * 1.002f + 0.02f;
}

inline void WorldTriangle(SSoftWorld& pic, const SWorldCorner& c0, const SWorldCorner& c1, const SWorldCorner& c2, bool test, bool write)
{
	const double area = (c1.x - c0.x) * (c2.y - c0.y) - (c1.y - c0.y) * (c2.x - c0.x);
	if (fabs(area) < 1e-9) return;
	double min_x = c0.x, max_x = c0.x, min_y = c0.y, max_y = c0.y;
	const SWorldCorner* k[3] = { &c0, &c1, &c2 };
	for (int i = 1; i < 3; ++i)
	{
		if (k[i]->x < min_x) min_x = k[i]->x; if (k[i]->x > max_x) max_x = k[i]->x;
		if (k[i]->y < min_y) min_y = k[i]->y; if (k[i]->y > max_y) max_y = k[i]->y;
	}
	int x0 = (int)ceil(min_x - 0.5), x1 = (int)floor(max_x - 0.5), y0 = (int)ceil(min_y - 0.5), y1 = (int)floor(max_y - 0.5);
	if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0; if (x1 > pic.width - 1) x1 = pic.width - 1; if (y1 > pic.height - 1) y1 = pic.height - 1;
	for (int y = y0; y <= y1; ++y)
		for (int x = x0; x <= x1; ++x)
		{
			const double px = x + 0.5, py = y + 0.5;
			const double l0 = ((c1.x - px) * (c2.y - py) - (c1.y - py) * (c2.x - px)) / area;
			const double l1 = ((c2.x - px) * (c0.y - py) - (c2.y - py) * (c0.x - px)) / area;
			const double l2 = 1 - l0 - l1;
			if (l0 < 0 || l1 < 0 || l2 < 0) continue;
			const double inv_w = l0 * c0.inv_w + l1 * c1.inv_w + l2 * c2.inv_w;
			const float w = (float)(1 / inv_w);
			float& stored = pic.depth[(size_t)y * pic.width + x];
			if (!DepthPasses(stored, w, test)) continue;
			// Colours are interpolated with perspective, as a renderer does.
			const double q0 = l0 * c0.inv_w / inv_w, q1 = l1 * c1.inv_w / inv_w, q2 = l2 * c2.inv_w / inv_w;
			const float alpha = (float)(q0 * c0.a + q1 * c1.a + q2 * c2.a);
			if (alpha <= 0) continue;
			unsigned& p = pic.pixels[(size_t)y * pic.width + x];
			p = Blend(p, alpha > 1 ? 1 : alpha, (float)(q0 * c0.r + q1 * c1.r + q2 * c2.r), (float)(q0 * c0.g + q1 * c1.g + q2 * c2.g), (float)(q0 * c0.b + q1 * c1.b + q2 * c2.b));
			if (write && w < stored) stored = w;
		}
}

inline void WorldLine(SSoftWorld& pic, const SWorldCorner& a, const SWorldCorner& b, bool test)
{
	const double dx = b.x - a.x, dy = b.y - a.y;
	const int steps = (int)(fabs(dx) > fabs(dy) ? fabs(dx) : fabs(dy)) + 1;
	for (int i = 0; i <= steps; ++i)
	{
		const double t = (double)i / steps;
		const int x = (int)floor(a.x + dx * t), y = (int)floor(a.y + dy * t);
		if (x < 0 || y < 0 || x >= pic.width || y >= pic.height) continue;
		const float w = (float)(1 / (a.inv_w + (b.inv_w - a.inv_w) * t));
		if (!DepthPasses(pic.depth[(size_t)y * pic.width + x], w, test)) continue;
		unsigned& p = pic.pixels[(size_t)y * pic.width + x];
		p = Blend(p, a.a + (b.a - a.a) * (float)t, a.r + (b.r - a.r) * (float)t, a.g + (b.g - a.g) * (float)t, a.b + (b.b - a.b) * (float)t);
	}
}

}   // namespace soft_detail

inline void SoftWorldBegin(SSoftWorld& pic, int width, int height, unsigned background)
{
	pic.width = width; pic.height = height;
	pic.pixels.assign((size_t)width * height, background);
	pic.depth.assign((size_t)width * height, 3.4e38f);
}

// One pass of a list: its depth-tested part (test against the depth, write it when asked) or its
// see-through part.
inline void SoftWorldPass(SSoftWorld& pic, const tased::CWorldDrawList& list, bool see_through, const tased::SMat4& view_proj, bool write_depth)
{
	using namespace soft_detail;
	const std::vector<tased::SWorldVertex>& tris = list.Tris(see_through);
	for (size_t i = 0; i + 2 < tris.size(); i += 3)
	{
		SWorldCorner c[3];
		if (!ToWorldCorner(view_proj, tris[i], pic.width, pic.height, c[0]) || !ToWorldCorner(view_proj, tris[i + 1], pic.width, pic.height, c[1]) ||
		    !ToWorldCorner(view_proj, tris[i + 2], pic.width, pic.height, c[2])) continue;
		WorldTriangle(pic, c[0], c[1], c[2], !see_through, write_depth);
	}
	const std::vector<tased::SWorldVertex>& lines = list.Lines(see_through);
	for (size_t i = 0; i + 1 < lines.size(); i += 2)
	{
		SWorldCorner a, b;
		if (ToWorldCorner(view_proj, lines[i], pic.width, pic.height, a) && ToWorldCorner(view_proj, lines[i + 1], pic.width, pic.height, b)) WorldLine(pic, a, b, !see_through);
	}
}

// The picture brought down to width by height (a whole factor of it) by averaging.
inline void SoftWorldResolve(const SSoftWorld& pic, int width, int height, std::vector<unsigned>& out_pixels)
{
	const int f = pic.width / width;
	out_pixels.assign((size_t)width * height, 0xFF000000);
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x)
		{
			unsigned r = 0, g = 0, b = 0;
			for (int j = 0; j < f; ++j)
				for (int i = 0; i < f; ++i)
				{
					const unsigned c = pic.pixels[(size_t)(y * f + j) * pic.width + x * f + i];
					r += (c >> 16) & 0xFF; g += (c >> 8) & 0xFF; b += c & 0xFF;
				}
			const unsigned n = (unsigned)(f * f);
			out_pixels[(size_t)y * width + x] = 0xFF000000 | ((r / n) << 16) | ((g / n) << 8) | (b / n);
		}
}

// ---------------------------------------------------------------------------------------------
// PNG: 8-bit RGB, rows filtered by the usual smallest-sum rule, one deflate block with the fixed
// codes and matches found through hash chains. Small files for flat interface pictures.
// ---------------------------------------------------------------------------------------------
namespace soft_detail {

inline unsigned Crc(const unsigned char* data, size_t count)
{
	static unsigned table[256];
	static bool ready = false;
	if (!ready)
	{
		for (unsigned n = 0; n < 256; ++n)
		{
			unsigned c = n;
			for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
			table[n] = c;
		}
		ready = true;
	}
	unsigned crc = 0xFFFFFFFFu;
	for (size_t i = 0; i < count; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
	return ~crc;
}

inline void PutBigEndian(std::vector<unsigned char>& out, unsigned value)
{
	out.push_back((unsigned char)(value >> 24)); out.push_back((unsigned char)(value >> 16));
	out.push_back((unsigned char)(value >> 8)); out.push_back((unsigned char)value);
}

inline void PutChunk(std::vector<unsigned char>& out, const char* type, const unsigned char* data, size_t count)
{
	PutBigEndian(out, (unsigned)count);
	size_t start = out.size();
	out.insert(out.end(), type, type + 4);
	if (count) out.insert(out.end(), data, data + count);
	PutBigEndian(out, Crc(&out[start], count + 4));
}

class CDeflate
{
public:
	explicit CDeflate(std::vector<unsigned char>& out) : m_out(out), m_bits(0), m_count(0) {}

	// A whole zlib stream: header, one block, check sum.
	void Compress(const unsigned char* data, size_t count)
	{
		const int window = 32768, hash_size = 32768, longest = 258, chain_limit = 16;
		m_out.push_back(0x78); m_out.push_back(0x01);
		Bits(1, 1); Bits(1, 2);                                              // the last block; fixed codes
		std::vector<int> head(hash_size, -1), link(window, -1);
		for (size_t at = 0; at < count; )
		{
			int best = 0, best_distance = 0;
			if (at + 3 <= count)
			{
				const int room = (count - at < (size_t)longest) ? (int)(count - at) : longest;
				int candidate = head[Hash(data + at)];
				for (int tries = 0; tries < chain_limit && candidate >= 0 && (int)at - candidate <= window; ++tries)
				{
					int length = 0;
					while (length < room && data[candidate + length] == data[at + length]) ++length;
					if (length > best) { best = length; best_distance = (int)at - candidate; if (length == room) break; }
					int older = link[candidate & (window - 1)];
					if (older >= candidate) break;                           // the slot was reused: the chain ends here
					candidate = older;
				}
			}
			int step = 1;
			if (best >= 3) { Match(best, best_distance); step = best; }
			else Literal(data[at]);
			for (int i = 0; i < step; ++i, ++at)
				if (at + 3 <= count)
				{
					unsigned hash = Hash(data + at);
					link[at & (window - 1)] = head[hash];
					head[hash] = (int)at;
				}
		}
		Code(0, 7);                                                          // end of block
		if (m_count) Bits(0, 8 - m_count);
		unsigned a = 1, b = 0;                                               // Adler-32 of the plain bytes
		for (size_t i = 0; i < count; )
		{
			size_t run = count - i < 5552 ? count - i : 5552;
			for (size_t end = i + run; i < end; ++i) { a += data[i]; b += a; }
			a %= 65521; b %= 65521;
		}
		PutBigEndian(m_out, (b << 16) | a);
	}

private:
	static unsigned Hash(const unsigned char* p) { return ((p[0] << 10) ^ (p[1] << 5) ^ p[2]) & 32767; }
	void Bits(unsigned value, int count)                                     // least significant bit first
	{
		m_bits |= value << m_count; m_count += count;
		while (m_count >= 8) { m_out.push_back((unsigned char)m_bits); m_bits >>= 8; m_count -= 8; }
	}
	void Code(unsigned code, int length)                                     // a prefix code: most significant bit first
	{
		unsigned turned = 0;
		for (int i = 0; i < length; ++i) turned |= ((code >> i) & 1) << (length - 1 - i);
		Bits(turned, length);
	}
	void Literal(unsigned value)
	{
		if (value < 144) Code(0x30 + value, 8); else Code(0x190 + value - 144, 9);
	}
	void Match(int length, int distance)
	{
		static const int length_base[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
		static const int length_extra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
		static const int distance_base[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
		static const int distance_extra[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
		int slot = 28;
		while (length < length_base[slot]) --slot;
		if (slot < 23) Code((unsigned)slot + 1, 7); else Code(0xC0 + (unsigned)slot - 23, 8);       // symbols 257 to 279, 280 to 285
		Bits((unsigned)(length - length_base[slot]), length_extra[slot]);
		slot = 29;
		while (distance < distance_base[slot]) --slot;
		Code((unsigned)slot, 5);
		Bits((unsigned)(distance - distance_base[slot]), distance_extra[slot]);
	}

	std::vector<unsigned char>& m_out;
	unsigned m_bits;
	int m_count;
};

// Every row gets the filter (none, left, up, average, Paeth) whose output has the smallest sum of
// absolute values; flat and smoothly shaded rows then become runs of zeros.
inline void FilterRows(int width, int height, const unsigned* pixels, std::vector<unsigned char>& out)
{
	const int row_bytes = width * 3;
	out.resize((size_t)(row_bytes + 1) * height);
	std::vector<unsigned char> now(row_bytes), before(row_bytes, 0), trial(row_bytes), kept(row_bytes);
	for (int y = 0; y < height; ++y)
	{
		for (int x = 0; x < width; ++x)
		{
			unsigned c = pixels[(size_t)y * width + x];
			now[x * 3] = (unsigned char)(c >> 16); now[x * 3 + 1] = (unsigned char)(c >> 8); now[x * 3 + 2] = (unsigned char)c;
		}
		int kept_filter = 0; long kept_sum = -1;
		for (int filter = 0; filter < 5; ++filter)
		{
			long sum = 0;
			for (int i = 0; i < row_bytes; ++i)
			{
				int left = i >= 3 ? now[i - 3] : 0, up = before[i], corner = i >= 3 ? before[i - 3] : 0, predicted = 0;
				if (filter == 1) predicted = left;
				else if (filter == 2) predicted = up;
				else if (filter == 3) predicted = (left + up) / 2;
				else if (filter == 4)
				{
					int p = left + up - corner;
					int pa = p > left ? p - left : left - p, pb = p > up ? p - up : up - p, pc = p > corner ? p - corner : corner - p;
					predicted = (pa <= pb && pa <= pc) ? left : (pb <= pc ? up : corner);
				}
				unsigned char value = (unsigned char)(now[i] - predicted);
				trial[i] = value;
				sum += value < 128 ? value : 256 - value;
			}
			if (kept_sum < 0 || sum < kept_sum) { kept_sum = sum; kept_filter = filter; kept.swap(trial); }
		}
		unsigned char* row = &out[(size_t)(row_bytes + 1) * y];
		row[0] = (unsigned char)kept_filter;
		memcpy(row + 1, &kept[0], row_bytes);
		before.swap(now);
	}
}

}   // namespace soft_detail

// The bytes of a PNG file for width by height pixels 0xAARRGGBB; the alpha is not stored.
inline void EncodePng(int width, int height, const unsigned* pixels, std::vector<unsigned char>& out_file)
{
	using namespace soft_detail;
	out_file.clear();
	if (width <= 0 || height <= 0 || !pixels) return;
	static const unsigned char signature[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
	out_file.insert(out_file.end(), signature, signature + 8);
	std::vector<unsigned char> header;
	PutBigEndian(header, (unsigned)width); PutBigEndian(header, (unsigned)height);
	header.push_back(8); header.push_back(2); header.push_back(0); header.push_back(0); header.push_back(0);     // 8 bits, RGB, no interlace
	PutChunk(out_file, "IHDR", &header[0], header.size());
	std::vector<unsigned char> rows, packed;
	FilterRows(width, height, pixels, rows);
	CDeflate(packed).Compress(&rows[0], rows.size());
	PutChunk(out_file, "IDAT", &packed[0], packed.size());
	PutChunk(out_file, "IEND", 0, 0);
}

inline bool WritePng(const char* path, int width, int height, const unsigned* pixels)
{
	std::vector<unsigned char> file;
	EncodePng(width, height, pixels, file);
	if (file.empty()) return false;
	FILE* f = 0;
	if (fopen_s(&f, path, "wb") != 0 || !f) return false;
	bool ok = fwrite(&file[0], 1, file.size(), f) == file.size();
	return fclose(f) == 0 && ok;
}

}}
