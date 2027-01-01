#include "SrmColour.h"

#include <emmintrin.h>
#include <math.h>
#include <stddef.h>

namespace srmd
{

namespace
{

// BT.709: Y = 0.2126 R + 0.7152 G + 0.0722 B, U = (B - Y) / 1.8556, V = (R - Y) / 1.5748, scaled to the range
// (219 and 224 of 255 steps, or all of them) and multiplied by 2^15. The luma factors add up to the scale and the
// chroma factors to zero: grey stays exactly neutral. For that one factor (v_g, limited) is rounded the other way.
struct SMatrix
{
	int		y_r, y_g, y_b, y_offset;
	int		u_r, u_g, u_b;
	int		v_r, v_g, v_b;
};

const SMatrix	kLimited	= { 5983, 20127, 2032, 16,	-3298, -11094, 14392,	14392, -13072, -1320 };
const SMatrix	kFull		= { 6966, 23436, 2366, 0,	-3754, -12630, 16384,	16384, -14882, -1502 };

const int		kLumaShift		= 15;
const int		kChromaShift	= 17;		// 15 and the division by the four pixels of a block
const int		kChromaOffset	= (128 << kChromaShift) + (1 << (kChromaShift - 1));
const int		kStep			= 16;		// pixels the SSE2 form converts at once

int LumaOffset(const SMatrix& m)
{
	return (m.y_offset << kLumaShift) + (1 << (kLumaShift - 1));
}

unsigned char ToByte(int v)
{
	return (unsigned char)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

bool ArgsOk(const void* bgra, int stride, int w, int h, const void* y, int y_stride, const void* uv, int uv_stride)
{
	return Nv12SizeOk(w, h) && bgra && y && uv && stride >= w * 4 && y_stride >= w && uv_stride >= w;
}

// Two rows from pixel "from" to the end.
void RowPairScalar(const unsigned char* const src[2], int from, int w, unsigned char* const y[2], unsigned char* uv,
				   const SMatrix& m, const unsigned char* lut)
{
	const int luma_offset = LumaOffset(m);
	for (int x = from; x < w; x += 2)
	{
		int sum_r = 0, sum_g = 0, sum_b = 0;
		for (int i = 0; i < 4; i++)
		{
			const int row = i >> 1, col = x + (i & 1);
			const unsigned char* p = src[row] + col * 4;
			int b = p[0], g = p[1], r = p[2];
			if (lut)
			{
				r = lut[r];
				g = lut[256 + g];
				b = lut[512 + b];
			}
			y[row][col] = ToByte((m.y_r * r + m.y_g * g + m.y_b * b + luma_offset) >> kLumaShift);
			sum_r += r;
			sum_g += g;
			sum_b += b;
		}
		uv[x]		= ToByte((m.u_r * sum_r + m.u_g * sum_g + m.u_b * sum_b + kChromaOffset) >> kChromaShift);
		uv[x + 1]	= ToByte((m.v_r * sum_r + m.v_g * sum_g + m.v_b * sum_b + kChromaOffset) >> kChromaShift);
	}
}

// Two signed 16 bit factors for _mm_madd_epi16: low for the even words, high for the odd ones.
__m128i Factors(int low, int high)
{
	return _mm_set1_epi32((int)(((unsigned int)high << 16) | ((unsigned int)low & 0xFFFFu)));
}

struct SFactors
{
	__m128i		y_br, y_g, y_offset;
	__m128i		u_br, u_g, v_br, v_g, c_offset;
};

// Adds the two pixels of each block: eight pixels of two words each become four blocks of two words.
__m128i PairSum(__m128i a, __m128i b)
{
	const __m128 fa = _mm_castsi128_ps(a), fb = _mm_castsi128_ps(b);
	const __m128i even	= _mm_castps_si128(_mm_shuffle_ps(fa, fb, _MM_SHUFFLE(2, 0, 2, 0)));
	const __m128i odd	= _mm_castps_si128(_mm_shuffle_ps(fa, fb, _MM_SHUFFLE(3, 1, 3, 1)));
	return _mm_add_epi16(even, odd);
}

// kStep pixels of two rows.
void BlockSse2(const unsigned char* const src[2], unsigned char* const y[2], unsigned char* uv, const SFactors& f)
{
	const __m128i mask_br = _mm_set1_epi32(0x00FF00FF), mask_g = _mm_set1_epi32(0x000000FF);
	__m128i sum_br[4], sum_g[4];
	for (int i = 0; i < 4; i++)
		sum_br[i] = sum_g[i] = _mm_setzero_si128();
	for (int row = 0; row < 2; row++)
	{
		__m128i luma[4];
		for (int i = 0; i < 4; i++)
		{
			const __m128i px	= _mm_loadu_si128((const __m128i*)(src[row] + i * 16));
			const __m128i br	= _mm_and_si128(px, mask_br);
			const __m128i g		= _mm_and_si128(_mm_srli_epi32(px, 8), mask_g);
			const __m128i sum	= _mm_add_epi32(_mm_madd_epi16(br, f.y_br), _mm_madd_epi16(g, f.y_g));
			luma[i]		= _mm_srai_epi32(_mm_add_epi32(sum, f.y_offset), kLumaShift);
			sum_br[i]	= _mm_add_epi16(sum_br[i], br);
			sum_g[i]	= _mm_add_epi16(sum_g[i], g);
		}
		_mm_storeu_si128((__m128i*)y[row], _mm_packus_epi16(_mm_packs_epi32(luma[0], luma[1]),
															_mm_packs_epi32(luma[2], luma[3])));
	}

	__m128i pairs[2];
	for (int i = 0; i < 2; i++)
	{
		const __m128i br	= PairSum(sum_br[i * 2], sum_br[i * 2 + 1]);
		const __m128i g		= PairSum(sum_g[i * 2], sum_g[i * 2 + 1]);
		const __m128i u		= _mm_add_epi32(_mm_madd_epi16(br, f.u_br), _mm_madd_epi16(g, f.u_g));
		const __m128i v		= _mm_add_epi32(_mm_madd_epi16(br, f.v_br), _mm_madd_epi16(g, f.v_g));
		// Both are in 0..256 after the shift, so U and V fit side by side as words and the pack below clamps.
		const __m128i u8	= _mm_srai_epi32(_mm_add_epi32(u, f.c_offset), kChromaShift);
		const __m128i v8	= _mm_srai_epi32(_mm_add_epi32(v, f.c_offset), kChromaShift);
		pairs[i] = _mm_or_si128(u8, _mm_slli_epi32(v8, 16));
	}
	_mm_storeu_si128((__m128i*)uv, _mm_packus_epi16(pairs[0], pairs[1]));
}

void Convert(const unsigned char* bgra, int stride, int w, int h, unsigned char* y, int y_stride, unsigned char* uv,
			 int uv_stride, const SColourParams& params, bool sse2)
{
	if (!ArgsOk(bgra, stride, w, h, y, y_stride, uv, uv_stride))
		return;

	const SMatrix& m = params.full_range ? kFull : kLimited;
	const unsigned char* lut = params.gamma_lut;
	const int fast = sse2 ? w - w % kStep : 0;

	SFactors f;
	f.y_br		= Factors(m.y_b, m.y_r);
	f.y_g		= Factors(m.y_g, 0);
	f.y_offset	= _mm_set1_epi32(LumaOffset(m));
	f.u_br		= Factors(m.u_b, m.u_r);
	f.u_g		= Factors(m.u_g, 0);
	f.v_br		= Factors(m.v_b, m.v_r);
	f.v_g		= Factors(m.v_g, 0);
	f.c_offset	= _mm_set1_epi32(kChromaOffset);

	for (int line = 0; line < h; line += 2)
	{
		const unsigned char* const src[2] = { bgra + (ptrdiff_t)line * stride, bgra + (ptrdiff_t)(line + 1) * stride };
		unsigned char* const dst[2] = { y + (ptrdiff_t)line * y_stride, y + (ptrdiff_t)(line + 1) * y_stride };
		unsigned char* const chroma = uv + (ptrdiff_t)(line / 2) * uv_stride;

		for (int x = 0; x < fast; x += kStep)
		{
			const unsigned char* block[2] = { src[0] + x * 4, src[1] + x * 4 };
			unsigned char* const out[2] = { dst[0] + x, dst[1] + x };
			unsigned char mapped[2][kStep * 4];
			if (lut)
			{
				for (int row = 0; row < 2; row++)
				{
					for (int i = 0; i < kStep * 4; i += 4)
					{
						mapped[row][i]		= lut[512 + block[row][i]];
						mapped[row][i + 1]	= lut[256 + block[row][i + 1]];
						mapped[row][i + 2]	= lut[block[row][i + 2]];
						mapped[row][i + 3]	= 0;
					}
					block[row] = mapped[row];
				}
			}
			BlockSse2(block, out, chroma + x, f);
		}
		RowPairScalar(src, fast, w, dst, chroma, m, lut);
	}
}

} // namespace

bool Nv12SizeOk(int w, int h)
{
	return w >= 2 && h >= 2 && w <= kColourMaxSide && h <= kColourMaxSide && !(w & 1) && !(h & 1);
}

void BgraToNv12(const unsigned char* bgra, int stride, int w, int h, unsigned char* y, int y_stride,
				unsigned char* uv, int uv_stride, const SColourParams& params)
{
	Convert(bgra, stride, w, h, y, y_stride, uv, uv_stride, params, true);
}

void BgraToNv12Scalar(const unsigned char* bgra, int stride, int w, int h, unsigned char* y, int y_stride,
					  unsigned char* uv, int uv_stride, const SColourParams& params)
{
	Convert(bgra, stride, w, h, y, y_stride, uv, uv_stride, params, false);
}

void Nv12ToBgra(const unsigned char* y, int y_stride, const unsigned char* uv, int uv_stride, int w, int h,
				unsigned char* bgra, int stride, bool full_range)
{
	if (!ArgsOk(bgra, stride, w, h, y, y_stride, uv, uv_stride))
		return;

	// The inverse matrix times 2^16: R = Y + 1.5748 V, B = Y + 1.8556 U, G from the luma equation.
	const int y_scale	= full_range ? 65536 : 76309;
	const int y_black	= full_range ? 0 : 16;
	const int r_v		= full_range ? 103206 : 117489;
	const int g_u		= full_range ? 12276 : 13975;
	const int g_v		= full_range ? 30679 : 34925;
	const int b_u		= full_range ? 121609 : 138438;

	for (int line = 0; line < h; line++)
	{
		const unsigned char* luma	= y + (ptrdiff_t)line * y_stride;
		const unsigned char* chroma	= uv + (ptrdiff_t)(line / 2) * uv_stride;
		unsigned char* out			= bgra + (ptrdiff_t)line * stride;
		for (int x = 0; x < w; x++)
		{
			const int l = (luma[x] - y_black) * y_scale + 32768;
			const int u = chroma[x & ~1] - 128;
			const int v = chroma[x | 1] - 128;
			out[x * 4]		= ToByte((l + b_u * u) >> 16);
			out[x * 4 + 1]	= ToByte((l - g_u * u - g_v * v) >> 16);
			out[x * 4 + 2]	= ToByte((l + r_v * v) >> 16);
			out[x * 4 + 3]	= 255;
		}
	}
}

void GammaLut(float gamma, float brightness, float contrast, unsigned char out[3][256], const float balance[3])
{
	const float og	= 1.f / (gamma + 0.0000100f);		// EPS of the engine
	const float B	= brightness / 2.f;
	const float C	= contrast / 2.f;
	for (int i = 0; i < 256; i++)
	{
		const float c = (C + .5f) * powf(i / 255.f, og) * 65535.f + (B - 0.5f) * 32768.f - C * 32768.f + 16384.f;
		for (int channel = 0; channel < 3; channel++)
		{
			const float value = c * (balance ? balance[channel] : 1.f);
			// The engine rounds down and then clamps. The upper limit is tested before the cast because the values
			// can come from a demo file and a float that does not fit into an int gives a negative number; below
			// zero the cast rounds towards zero instead of down, which the clamp makes equal.
			int code = value >= 65535.f ? 65535 : (int)value;
			if (code < 0)
				code = 0;
			out[channel][i] = (unsigned char)((code * 255 + 32767) / 65535);
		}
	}
}

int PackTexelsPerRow(int w)
{
	return w > 0 && w <= kColourMaxSide ? (w + 3) / 4 : 0;
}

unsigned int PackTexel(unsigned char blue, unsigned char green, unsigned char red, unsigned char alpha)
{
	return (unsigned int)blue | ((unsigned int)green << 8) | ((unsigned int)red << 16) | ((unsigned int)alpha << 24);
}

void PackNv12Texels(const unsigned char* y, int y_stride, const unsigned char* uv, int uv_stride, int w, int h,
					unsigned int* y_texels, int y_pitch, unsigned int* uv_texels, int uv_pitch)
{
	const int texels = PackTexelsPerRow(w);
	if (!Nv12SizeOk(w, h) || !y || !uv || !y_texels || !uv_texels || y_stride < w || uv_stride < w)
		return;
	if (y_pitch < texels * 4 || uv_pitch < texels * 4 || (y_pitch & 3) || (uv_pitch & 3))
		return;

	for (int line = 0; line < h; line++)
	{
		const unsigned char* src = y + (ptrdiff_t)line * y_stride;
		unsigned int* dst = y_texels + (ptrdiff_t)line * (y_pitch / 4);
		for (int i = 0; i < texels; i++)
		{
			const int x = i * 4;
			// w is even: either all four samples are there or the first two.
			const bool whole = x + 3 < w;
			dst[i] = PackTexel(src[x], src[x + 1], src[whole ? x + 2 : x + 1], src[whole ? x + 3 : x + 1]);
		}
	}
	for (int line = 0; line < h / 2; line++)
	{
		const unsigned char* src = uv + (ptrdiff_t)line * uv_stride;
		unsigned int* dst = uv_texels + (ptrdiff_t)line * (uv_pitch / 4);
		for (int i = 0; i < texels; i++)
		{
			const int x = i * 4;
			const int second = x + 3 < w ? x + 2 : x;
			dst[i] = PackTexel(src[x], src[x + 1], src[second], src[second + 1]);
		}
	}
}

} // namespace srmd
