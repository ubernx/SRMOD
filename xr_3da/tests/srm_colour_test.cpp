// Standalone test of the colour conversion and the TGA files of the srm demo render job.
//
//   build_srm_test.bat srm_colour_test ../srm_demo/dev/SrmColour.cpp ../srm_demo/dev/SrmTga.cpp
//
// and a second time with "/arch:SSE /fp:fast /DSRM_TEST_X87_24" (see build_srm_test.bat). The speed figures mean
// something only with /O2. The reference values are computed in whole numbers as fractions, never in floating point.
#include "srm_demo/dev/SrmColour.h"
#include "srm_demo/dev/SrmTga.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <chrono>
#include <vector>

using namespace srmd;

static int g_checks = 0, g_failed = 0;

#define CHECK(cond) \
	do { g_checks++; if (!(cond)) { if (++g_failed <= 40) printf("FAILED line %d: %s\n", __LINE__, #cond); } } while (0)

typedef std::vector<unsigned char> TBytes;

static unsigned int g_seed = 12345;
static int Rnd(int n)
{
	g_seed = g_seed * 1664525u + 1013904223u;
	return (int)((g_seed >> 8) % (unsigned int)n);
}

// ---- reference in exact fractions --------------------------------------------------------------------------------

// num / den rounded to the nearest whole number (halves up), then clamped to a byte; den > 0.
static int RoundRatio(long long num, long long den)
{
	const long long n = 2 * num + den, d = 2 * den;
	long long q = n / d;
	if (n % d < 0)
		q--;
	return (int)(q < 0 ? 0 : (q > 255 ? 255 : q));
}

// Y * 10000 for 8 bit R, G, B.
static long long Luma10000(long long r, long long g, long long b)
{
	return 2126 * r + 7152 * g + 722 * b;
}

static int RefY(int r, int g, int b, bool full)
{
	return full ? RoundRatio(Luma10000(r, g, b), 10000)
				: RoundRatio(16LL * 255 * 10000 + 219 * Luma10000(r, g, b), 255LL * 10000);
}

// r, g, b are sums over the 4 pixels of a block. (C - Y) / (2 (1 - K)) with K = 0.0722 or 0.2126.
static int RefChroma(int r, int g, int b, bool full, bool v)
{
	const long long diff	= 10000LL * (v ? r : b) - Luma10000(r, g, b);
	const long long den		= 4LL * 2 * (v ? 7874 : 9278) * 255;
	return RoundRatio(128 * den + (full ? 255 : 224) * diff, den);
}

// ---- helpers -----------------------------------------------------------------------------------------------------

struct SYuv { int y, u, v; };

// One flat colour. 16 x 2 pixels: the width of one SSE2 block.
static SYuv ConvertFlat(int r, int g, int b, bool full)
{
	unsigned char src[128], y[32], uv[16];
	for (int i = 0; i < 32; i++)
	{
		src[i * 4]		= (unsigned char)b;
		src[i * 4 + 1]	= (unsigned char)g;
		src[i * 4 + 2]	= (unsigned char)r;
		src[i * 4 + 3]	= (unsigned char)Rnd(256);
	}
	const SColourParams p = { full, NULL };
	BgraToNv12(src, 64, 16, 2, y, 16, uv, 16, p);
	bool flat = true;
	for (int i = 0; i < 32; i++)
		flat = flat && y[i] == y[0] && uv[i / 2] == uv[i / 2 & 1];
	CHECK(flat);
	const SYuv out = { y[0], uv[0], uv[1] };
	return out;
}

static TBytes RandomBytes(size_t size)
{
	TBytes out(size);
	for (size_t i = 0; i < size; i++)
		out[i] = (unsigned char)Rnd(256);
	return out;
}

// ---- tests -------------------------------------------------------------------------------------------------------

static void TestBars()
{
	// The well known 8 bit codes of the 100 % bars in BT.709 limited range: a check of the reference itself.
	static const int bars[8][6] = {
		{ 255, 255, 255, 235, 128, 128 }, { 255, 255, 0, 219, 16, 138 }, { 0, 255, 255, 188, 154, 16 },
		{ 0, 255, 0, 173, 42, 26 }, { 255, 0, 255, 78, 214, 230 }, { 255, 0, 0, 63, 102, 240 },
		{ 0, 0, 255, 32, 240, 118 }, { 0, 0, 0, 16, 128, 128 } };
	for (int i = 0; i < 8; i++)
	{
		const int* c = bars[i];
		CHECK(RefY(c[0], c[1], c[2], false) == c[3]);
		CHECK(RefChroma(4 * c[0], 4 * c[1], 4 * c[2], false, false) == c[4]);
		CHECK(RefChroma(4 * c[0], 4 * c[1], 4 * c[2], false, true) == c[5]);
	}

	// The bars as a picture, 100 % and 75 %.
	const int bar = 20, w = 8 * bar, h = 4;
	for (int range = 0; range < 2; range++)
	{
		for (int level = 255; level >= 191; level -= 64)
		{
			TBytes src(w * h * 4), y(w * h), uv(w * h / 2);
			for (int i = 0; i < w * h; i++)
			{
				const int* c = bars[i % w / bar];
				for (int k = 0; k < 3; k++)
					src[i * 4 + k] = (unsigned char)(c[2 - k] ? level : 0);
			}
			const SColourParams p = { range == 1, NULL };
			BgraToNv12(&src[0], w * 4, w, h, &y[0], w, &uv[0], w, p);
			for (int i = 0; i < w * h; i++)
			{
				const unsigned char* s = &src[i * 4];
				CHECK(abs(y[i] - RefY(s[2], s[1], s[0], p.full_range)) <= 1);
			}
			for (int i = 0; i < w * h / 2; i++)
			{
				const unsigned char* s = &src[(i % w) * 4];
				CHECK(abs(uv[i] - RefChroma(4 * s[2], 4 * s[1], 4 * s[0], p.full_range, (i & 1) != 0)) <= 1);
			}
		}
	}
}

static void TestColourCube()
{
	for (int range = 0; range < 2; range++)
	{
		const bool full = range == 1;
		int worst = 0, differ = 0, total = 0;
		for (int r = 0; r < 256; r += 5) for (int g = 0; g < 256; g += 5) for (int b = 0; b < 256; b += 5)
		{
			const SYuv c = ConvertFlat(r, g, b, full);
			const int d[3] = { abs(c.y - RefY(r, g, b, full)), abs(c.u - RefChroma(4 * r, 4 * g, 4 * b, full, false)),
							   abs(c.v - RefChroma(4 * r, 4 * g, 4 * b, full, true)) };
			for (int i = 0; i < 3; i++)
			{
				total++;
				differ += d[i] != 0;
				worst = d[i] > worst ? d[i] : worst;
			}
		}
		CHECK(worst <= 1);
		// Rounding may go the other way near a half only. A bias, also one much smaller than a code, shows in the count.
		CHECK(differ * 1000 <= total);
		printf("cube, %s range: %d of %d values differ from the exact ones, largest difference %d\n",
			full ? "full" : "limited", differ, total, worst);
	}
}

static void TestGreyRamp()
{
	for (int range = 0; range < 2; range++)
	{
		const bool full = range == 1;
		for (int i = 0; i < 256; i++)
		{
			const SYuv c = ConvertFlat(i, i, i, full);
			CHECK(c.u == 128 && c.v == 128);
			CHECK(c.y == RefY(i, i, i, full));

			unsigned char y[4], uv[2] = { 128, 128 }, back[16] = {};
			memset(y, c.y, 4);
			Nv12ToBgra(y, 2, uv, 2, 2, 2, back, 8, full);
			CHECK(back[0] == back[1] && back[1] == back[2] && back[3] == 255);
			CHECK(abs(back[0] - i) <= (full ? 0 : 1));
		}
	}
}

// Chroma of a block is the mean of its four pixels, each with the same weight, and of no pixel outside.
static void TestChromaMean()
{
	int differ = 0, total = 0;
	for (int round = 0; round < 2000; round++)
	{
		const TBytes src = RandomBytes(16 * 2 * 4);
		unsigned char y[32] = {}, uv[16] = {};
		const SColourParams p = { (round & 1) != 0, NULL };
		BgraToNv12(&src[0], 64, 16, 2, y, 16, uv, 16, p);
		for (int block = 0; block < 8; block++)
		{
			int sum[3] = { 0, 0, 0 };
			for (int k = 0; k < 3; k++)
				for (int i = 0; i < 4; i++)
					sum[k] += src[(i >> 1) * 64 + (block * 2 + (i & 1)) * 4 + k];
			for (int v = 0; v < 2; v++)
			{
				const int d = abs(uv[block * 2 + v] - RefChroma(sum[2], sum[1], sum[0], p.full_range, v == 1));
				CHECK(d <= 1);
				total++;
				differ += d != 0;
			}
		}
	}
	CHECK(differ * 1000 <= total);
	printf("block means: %d of %d values differ from the exact ones\n", differ, total);
}

static void TestRoundTrip()
{
	for (int range = 0; range < 2; range++)
	{
		const bool full = range == 1;
		int worst = 0;
		for (int i = 0; i < 20000; i++)
		{
			const int rgb[3] = { Rnd(256), Rnd(256), Rnd(256) };
			const SYuv c = ConvertFlat(rgb[0], rgb[1], rgb[2], full);
			unsigned char y[4], uv[2] = { (unsigned char)c.u, (unsigned char)c.v }, back[16] = {};
			memset(y, c.y, 4);
			Nv12ToBgra(y, 2, uv, 2, 2, 2, back, 8, full);
			for (int k = 0; k < 3; k++)
			{
				const int d = abs(back[2 - k] - rgb[k]);
				worst = d > worst ? d : worst;
			}
		}
		CHECK(worst <= 3);
		printf("round trip of flat colours, %s range: largest difference %d\n", full ? "full" : "limited", worst);
	}
}

static void TestScalarEqualsSse2()
{
	unsigned char lut[3][256];
	for (int c = 0; c < 3; c++)
		for (int i = 0; i < 256; i++)
			lut[c][i] = (unsigned char)Rnd(256);

	for (int round = 0; round < 3000; round++)
	{
		const int w = 2 + 2 * Rnd(70), h = 2 + 2 * Rnd(5);
		const int stride = w * 4 + Rnd(37), ys = w + Rnd(37), uvs = w + Rnd(37);
		const int at = Rnd(16);								// unaligned buffers
		TBytes src = RandomBytes(at + stride * h);
		if (round % 8 < 4)									// extreme values show clamping faults
			for (size_t i = 0; i < src.size(); i++)
				src[i] = src[i] & 0x80 ? 255 : 0;
		const TBytes y0 = RandomBytes(at + ys * h + 32), uv0 = RandomBytes(at + uvs * h / 2 + 32);
		TBytes ya = y0, yb = y0, uva = uv0, uvb = uv0;
		const SColourParams p = { (round & 1) != 0, (round & 2) ? lut[0] : NULL };
		BgraToNv12(&src[at], stride, w, h, &ya[at], ys, &uva[at], uvs, p);
		BgraToNv12Scalar(&src[at], stride, w, h, &yb[at], ys, &uvb[at], uvs, p);
		CHECK(ya != y0);
		CHECK(ya == yb);
		CHECK(uva == uvb);

		// Only the bytes of the picture are written.
		bool clean = true;
		for (int i = 0; i < (int)ya.size(); i++)
			if ((i < at || (i - at) / ys >= h || (i - at) % ys >= w) && ya[i] != y0[i])
				clean = false;
		for (int i = 0; i < (int)uva.size(); i++)
			if ((i < at || (i - at) / uvs >= h / 2 || (i - at) % uvs >= w) && uva[i] != uv0[i])
				clean = false;
		CHECK(clean);

		// With a table the result is that of a picture that went through the table before.
		if (p.gamma_lut)
		{
			TBytes mapped = src;
			for (int line = 0; line < h; line++)
				for (int x = 0; x < w; x++)
					for (int k = 0; k < 3; k++)
					{
						unsigned char& v = mapped[at + line * stride + x * 4 + k];
						v = lut[2 - k][v];
					}
			const SColourParams plain = { p.full_range, NULL };
			TBytes yc = y0, uvc = uv0;
			BgraToNv12(&mapped[at], stride, w, h, &yc[at], ys, &uvc[at], uvs, plain);
			CHECK(yc == ya && uvc == uva);
		}
	}
}

static void TestRejected()
{
	CHECK(Nv12SizeOk(2, 2) && Nv12SizeOk(3840, 2160) && Nv12SizeOk(kColourMaxSide, kColourMaxSide));
	CHECK(!Nv12SizeOk(3, 2) && !Nv12SizeOk(2, 3) && !Nv12SizeOk(0, 2) && !Nv12SizeOk(2, -2));
	CHECK(!Nv12SizeOk(kColourMaxSide + 2, 2) && !Nv12SizeOk(0x7FFFFFFE, 2));

	const TBytes src = RandomBytes(64 * 16);
	// w, h, BGRA stride, y stride, uv stride; one fault each
	static const int cases[][5] = {
		{ 7, 4, 64, 16, 16 }, { 8, 3, 64, 16, 16 }, { 0, 4, 64, 16, 16 }, { 8, -4, 64, 16, 16 },
		{ 8, 4, 31, 16, 16 }, { 8, 4, -64, 16, 16 }, { 8, 4, 64, 7, 16 }, { 8, 4, 64, 16, 7 },
		{ 0x40000000, 2, 64, 16, 16 } };
	const SColourParams p = { false, NULL };
	const TBytes none(1024, 0xCD);
	const std::vector<unsigned int> none32(256, 0xCDCDCDCD);
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
	{
		const int* c = cases[i];
		TBytes y = none, uv = none, back = none;
		BgraToNv12(&src[0], c[2], c[0], c[1], &y[0], c[3], &uv[0], c[4], p);
		BgraToNv12Scalar(&src[0], c[2], c[0], c[1], &y[0], c[3], &uv[0], c[4], p);
		Nv12ToBgra(&src[0], c[3], &src[0], c[4], c[0], c[1], &back[0], c[2], false);
		CHECK(y == none && uv == none && back == none);

		// The fault of the BGRA stride becomes one of the texel pitch here.
		std::vector<unsigned int> ty = none32, tuv = none32;
		PackNv12Texels(&src[0], c[3], &src[0], c[4], c[0], c[1], &ty[0], c[2] == 64 ? 64 : c[2] / 8, &tuv[0], 64);
		CHECK(ty == none32 && tuv == none32);
	}
	TBytes y = none, uv = none;
	BgraToNv12(NULL, 32, 8, 4, &y[0], 8, &uv[0], 8, p);
	BgraToNv12(&src[0], 32, 8, 4, NULL, 8, &uv[0], 8, p);
	BgraToNv12(&src[0], 32, 8, 4, &y[0], 8, NULL, 8, p);
	CHECK(y == none && uv == none);
}

// CGammaControl::GenLUT (xr_effgamma.cpp:19-31), word for word except that iFloor is the floor of the C library.
static int EngineRamp(int i, float fGamma, float fBrightness, float fContrast, float balance)
{
	float og	= 1.f / (fGamma + 0.0000100f);
	float B		= fBrightness/2.f;
	float C		= fContrast/2.f;
	float c		= (C+.5f)*powf(i/255.f,og)*65535.f + (B-0.5f)*32768.f - C*32768.f+16384.f;
	int v		= (int)floorf(c*balance);
	return v < 0 ? 0 : (v > 65535 ? 65535 : v);
}

static void TestGamma()
{
	unsigned char lut[3][256] = {}, other[3][256] = {};
	const float one[3] = { 1.f, 1.f, 1.f };
	GammaLut(1.f, 1.f, 1.f, lut, one);
	for (int c = 0; c < 3; c++)
		for (int i = 0; i < 256; i++)
			CHECK(lut[c][i] == i);

	GammaLut(1.3f, 1.1f, 0.9f, lut, one);
	GammaLut(1.3f, 1.1f, 0.9f, other, NULL);
	CHECK(memcmp(lut, other, sizeof(lut)) == 0);

	int differ = 0, total = 0;
	for (int g = 0; g <= 10; g++) for (int b = 0; b <= 10; b++) for (int c = 0; c <= 10; c++)
	{
		const float gamma = 0.5f + g * 0.1f, bright = 0.5f + b * 0.1f, contrast = 0.5f + c * 0.1f;
		const float balance[3] = { 1.f, 0.8f, 1.25f };
		GammaLut(gamma, bright, contrast, lut, balance);
		for (int channel = 0; channel < 3; channel++)
			for (int i = 0; i < 256; i++)
			{
				// The nearest 8 bit code of the 16 bit ramp.
				const int d = abs(lut[channel][i] - RoundRatio(EngineRamp(i, gamma, bright, contrast, balance[channel]), 257));
				CHECK(d <= 1);
				differ += d != 0;
				total++;
			}
	}
	// The compiler may order the sum differently under /fp:fast; only a ramp value at the edge of a code can show it.
	CHECK(differ * 10000LL <= total);
	printf("gamma table: %d of %d entries differ from the engine formula\n", differ, total);

	// Values from a broken file must not do anything bad: the table is clamped, whatever comes in.
	const float huge[3] = { 1e30f, -1e30f, 1e30f };
	GammaLut(1.f, 1.f, 1.f, lut, huge);
	CHECK(lut[0][255] == 255 && lut[1][255] == 0 && lut[2][128] == 255);
	GammaLut(0.f, 1.f, 1.f, lut, one);
	CHECK(lut[0][0] == 0 && lut[0][255] == 255);
}

static void TestPacking()
{
	CHECK(PackTexel(0x11, 0x22, 0x33, 0x44) == 0x44332211u);
	CHECK(PackTexelsPerRow(3840) == 960 && PackTexelsPerRow(1366) == 342 && PackTexelsPerRow(0) == 0);

	for (int w = 2; w <= 18; w += 2)
	{
		const int h = 4, texels = (w + 3) / 4, pitch = texels * 4 + 8;
		const TBytes y = RandomBytes(w * h), uv = RandomBytes(w * h / 2);
		std::vector<unsigned int> ty(pitch / 4 * h, 0xCDCDCDCD), tuv(pitch / 4 * h / 2, 0xCDCDCDCD);
		PackNv12Texels(&y[0], w, &uv[0], w, w, h, &ty[0], pitch, &tuv[0], pitch);
		const unsigned char* by = (const unsigned char*)&ty[0];
		const unsigned char* buv = (const unsigned char*)&tuv[0];
		for (int line = 0; line < h; line++)
		{
			const unsigned char last = y[line * w + w - 1];
			CHECK(memcmp(by + line * pitch, &y[line * w], w) == 0);
			CHECK(w % 4 == 0 || (by[line * pitch + w] == last && by[line * pitch + w + 1] == last));
			CHECK(ty[line * (pitch / 4) + texels] == 0xCDCDCDCD);
		}
		for (int line = 0; line < h / 2; line++)
		{
			CHECK(memcmp(buv + line * pitch, &uv[line * w], w) == 0);
			CHECK(w % 4 == 0 || memcmp(buv + line * pitch + w, &uv[line * w + w - 2], 2) == 0);
			CHECK(tuv[line * (pitch / 4) + texels] == 0xCDCDCDCD);
		}
	}
}

static TBytes ReadAll(const wchar_t* path)
{
	TBytes out;
	FILE* f = NULL;
	if (_wfopen_s(&f, path, L"rb") == 0 && f)
	{
		unsigned char part[4096];
		for (size_t n; (n = fread(part, 1, sizeof(part), f)) != 0;)
			out.insert(out.end(), part, part + n);
		fclose(f);
	}
	return out;
}

static bool WriteAll(const wchar_t* path, const TBytes& data)
{
	FILE* f = NULL;
	if (_wfopen_s(&f, path, L"wb") != 0 || !f)
		return false;
	const bool ok = fwrite(&data[0], 1, data.size(), f) == data.size();
	return fclose(f) == 0 && ok;
}

static void TestTga(const wchar_t* exe)
{
	wchar_t path[1024];
	swprintf(path, 1024, L"%ls_\x0434\x0435\x043C\x043E.tga", exe);	// a path outside of ASCII

	for (int round = 0; round < 60; round++)
	{
		const int w = 1 + Rnd(67), h = 1 + Rnd(23), stride = w * 4 + Rnd(19);
		const TBytes src = RandomBytes(stride * h);
		CHECK(WriteTga24(path, &src[0], stride, w, h));
		int rw = 0, rh = 0;
		unsigned char* back = ReadTga24(path, &rw, &rh);
		bool same = back && rw == w && rh == h;
		for (int i = 0; same && i < w * h; i++)
			same = memcmp(back + i * 4, &src[i / w * stride + i % w * 4], 3) == 0 && back[i * 4 + 3] == 255;
		CHECK(same);
		FreeTga(back);
	}

	// The bytes: 2 x 2, the bottom row comes first.
	const unsigned char px[16] = { 1,2,3,0, 4,5,6,0, 7,8,9,0, 10,11,12,0 };
	const unsigned char want[30] = { 0,0,2,0,0,0,0,0,0,0,0,0,2,0,2,0,24,0, 7,8,9,10,11,12,1,2,3,4,5,6 };
	CHECK(WriteTga24(path, px, 8, 2, 2));
	const TBytes written = ReadAll(path), file(want, want + 30);
	CHECK(written == file);

	// The other row order, and a comment field.
	int w = 0, h = 0;
	TBytes other = file;
	other[17] = 0x20;
	other[0] = 2;
	other.insert(other.begin() + 18, 2, (unsigned char)0xEE);
	CHECK(WriteAll(path, other));
	unsigned char* back = ReadTga24(path, &w, &h);
	CHECK(back && w == 2 && h == 2 && back[0] == 7 && back[8] == 1);
	FreeTga(back);

	// Cut short, another kind, sizes the file does not hold.
	for (size_t n = 1; n < file.size(); n++)
	{
		CHECK(WriteAll(path, TBytes(file.begin(), file.begin() + n)));
		CHECK(!ReadTga24(path, &w, &h));
	}
	static const int bad[][2] = { { 1, 1 }, { 2, 10 }, { 16, 32 }, { 17, 0x10 }, { 12, 0 }, { 13, 255 }, { 15, 255 } };
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
	{
		TBytes broken = file;
		broken[bad[i][0]] = (unsigned char)bad[i][1];
		CHECK(WriteAll(path, broken));
		CHECK(!ReadTga24(path, &w, &h));
	}

	CHECK(!WriteTga24(path, px, 7, 2, 2));
	CHECK(!WriteTga24(path, px, 8, 0, 2));
	CHECK(!WriteTga24(path, px, 0x7FFFFFFF, 65536, 1));
	CHECK(!WriteTga24(path, NULL, 8, 2, 2));
	CHECK(_wremove(path) == 0);
	CHECK(!ReadTga24(path, &w, &h));

	wchar_t missing[1100];
	swprintf(missing, 1100, L"%ls_no_such_folder\\a.tga", exe);
	CHECK(!WriteTga24(missing, px, 8, 2, 2));
}

static void Speed(const wchar_t* exe)
{
	typedef std::chrono::steady_clock TClock;
	const int w = 3840, h = 2160;
	const TBytes src = RandomBytes(w * h * 4);
	TBytes y(w * h), uv(w * h / 2);
	unsigned char lut[3][256];
	GammaLut(1.2f, 1.f, 1.f, lut, NULL);
	for (int mode = 0; mode < 4; mode++)
	{
		const SColourParams p = { false, (mode & 1) ? lut[0] : NULL };
		long long best = 1LL << 60, sum = 0;
		const int runs = 20;
		for (int i = 0; i < runs; i++)
		{
			const TClock::time_point t0 = TClock::now();
			((mode & 2) ? BgraToNv12Scalar : BgraToNv12)(&src[0], w * 4, w, h, &y[0], w, &uv[0], w, p);
			const long long us = std::chrono::duration_cast<std::chrono::microseconds>(TClock::now() - t0).count();
			best = us < best ? us : best;
			sum += us;
		}
		printf("speed 3840x2160 %s%s: best %d us, mean %d us per frame\n", (mode & 2) ? "scalar" : "SSE2",
			(mode & 1) ? " with gamma table" : "", (int)best, (int)(sum / runs));
	}

	wchar_t path[1024];
	swprintf(path, 1024, L"%ls_speed.tga", exe);
	long long best = 1LL << 60;
	for (int i = 0; i < 5; i++)
	{
		const TClock::time_point t0 = TClock::now();
		CHECK(WriteTga24(path, &src[0], w * 4, w, h));
		const long long us = std::chrono::duration_cast<std::chrono::microseconds>(TClock::now() - t0).count();
		best = us < best ? us : best;
	}
	_wremove(path);
	printf("speed 3840x2160 TGA file: best %d us per frame\n", (int)best);
}

int wmain(int, wchar_t** argv)
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	TestBars();
	TestColourCube();
	TestGreyRamp();
	TestChromaMean();
	TestRoundTrip();
	TestScalarEqualsSse2();
	TestRejected();
	TestGamma();
	TestPacking();
	TestTga(argv[0]);
	Speed(argv[0]);
	printf("%d checks, %d failed\n", g_checks, g_failed);
	return g_failed ? 1 : 0;
}
