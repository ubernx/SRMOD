// Colour conversion of the srm demo render job on the CPU (spec I.7): BGRA frames to NV12, the gamma table, and
// the reference of the byte layout the GPU pack passes have to produce.
//
// Pure code: standard library and SSE2 intrinsics only, no engine header, no precompiled header.
#pragma once

namespace srmd
{

// Largest width or height any function here accepts.
const int kColourMaxSide = 16384;

struct SColourParams
{
	bool					full_range;		// true: Y 0..255, false: Y 16..235 and chroma 16..240
	const unsigned char*	gamma_lut;		// 3 x 256, rows red, green, blue as GammaLut writes them; NULL: none
};

// Sizes BgraToNv12 and Nv12ToBgra accept: both sides even and in 2..kColourMaxSide.
bool			Nv12SizeOk			(int w, int h);

// BGRA (memory order B, G, R, A: D3DFMT_A8R8G8B8 and X8R8G8B8; alpha is ignored) to NV12 with the BT.709 matrix.
// The first row is the top row in both. Strides are in bytes and can be any value that holds a row.
//
// Chroma siting: CENTRE in both directions. Each chroma sample is the mean of its 2x2 block and therefore lies in
// the middle of the four luma samples (H.264 chroma_sample_loc_type 1, MPEG-1 siting). It is not the left siting
// that a decoder assumes for an untagged 4:2:0 stream; an encoder that can tag the siting has to say "centre".
//
// Writes nothing when the size is not Nv12SizeOk, a pointer is NULL or a stride is too small for a row.
void			BgraToNv12			(const unsigned char* bgra, int stride, int w, int h,
									 unsigned char* y, int y_stride, unsigned char* uv, int uv_stride,
									 const SColourParams& params);

// The plain C++ form of the same function. BgraToNv12 gives exactly these bytes.
void			BgraToNv12Scalar	(const unsigned char* bgra, int stride, int w, int h,
									 unsigned char* y, int y_stride, unsigned char* uv, int uv_stride,
									 const SColourParams& params);

// The reverse, for tests: each chroma sample is repeated over its 2x2 block, alpha is 255. The same rules for
// sizes and strides. There is no reverse of the gamma table.
void			Nv12ToBgra			(const unsigned char* y, int y_stride, const unsigned char* uv, int uv_stride,
									 int w, int h, unsigned char* bgra, int stride, bool full_range);

// The gamma ramp of the engine (CGammaControl::GenLUT, xr_effgamma.cpp:19-31) rounded from 16 to 8 bits.
// Rows of out: red, green, blue. balance is red, green, blue; NULL means 1, 1, 1.
void			GammaLut			(float gamma, float brightness, float contrast, unsigned char out[3][256],
									 const float balance[3]);

// Layout of the GPU pack targets (A8R8G8B8, read back as they are). Both targets are PackTexelsPerRow(w) wide; the
// Y target is h rows high, the UV target h / 2. One Y texel holds four luma samples of a row, one UV texel two
// chroma pairs, the leftmost sample in the lowest byte. That is blue = Y0, green = Y1, red = Y2, alpha = Y3 and
// blue = U0, green = V0, red = U1, alpha = V1, so that the bytes in memory are the rows of the NV12 planes.
int				PackTexelsPerRow	(int w);
unsigned int	PackTexel			(unsigned char blue, unsigned char green, unsigned char red, unsigned char alpha);

// The texels of both targets for given NV12 planes. Where w is not a multiple of 4 the last texel of a row repeats
// the last sample (or pair), as a shader with clamped texture addresses does. Pitches are in bytes, as in
// D3DLOCKED_RECT, and have to be multiples of 4. Bad arguments write nothing.
void			PackNv12Texels		(const unsigned char* y, int y_stride, const unsigned char* uv, int uv_stride,
									 int w, int h, unsigned int* y_texels, int y_pitch,
									 unsigned int* uv_texels, int uv_pitch);

} // namespace srmd
