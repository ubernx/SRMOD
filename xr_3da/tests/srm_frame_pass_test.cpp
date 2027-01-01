// Standalone test of the passes of the srm demo render job: adding up sub-frames, gamma table, NV12 on the card and the
// seam for effects (SrmFramePass, SrmAccum, SrmPack; spec I.4, I.7, I.11).
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_frame_pass_test ../srm_demo/dev/SrmFramePass.cpp ../srm_demo/dev/SrmAccum.cpp ../srm_demo/dev/SrmPack.cpp ../srm_demo/dev/SrmColour.cpp /O2 /I\"../../3rd party/dxsdk/Include\""
//
// with the environment variable LIB extended by "3rd party/dxsdk/Lib" (the sources name d3dx9.lib themselves), and a second
// time with "/arch:SSE /fp:fast /DSRM_TEST_X87_24".
//
// The first part is arithmetic on the processor. The second part runs the real passes on the card in a hidden window and
// compares with BgraToNv12 and with sums in double precision; without a card it says so and only the first part counts.
// "time" as argument adds the times of the passes.
#include <windows.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

#include "srm_demo/dev/SrmAccum.h"
#include "srm_demo/dev/SrmColour.h"
#include "srm_demo/dev/SrmPack.h"

#pragma comment(lib, "d3d9.lib")
#pragma comment(lib, "advapi32.lib")						// the two are for d3dx9.lib, a static library of another time
#pragma comment(lib, "legacy_stdio_definitions.lib")

using namespace srmd;

static int g_checks = 0, g_failed = 0;

#define CHECK(cond) \
	do { g_checks++; if (!(cond)) { if (++g_failed <= 40) printf("FAILED line %d: %s\n", __LINE__, #cond); } } while (0)

typedef std::vector<unsigned char> TBytes;

static unsigned int g_seed = 12345;
static unsigned int Rnd()
{
	g_seed = g_seed * 1664525u + 1013904223u;
	return g_seed >> 8;
}

// The references want double precision, the code under test gets the arithmetic of the game.
struct SExact
{
	unsigned old;
	SExact()	{ _controlfp_s(&old, 0, 0); unsigned x; _controlfp_s(&x, _PC_64, _MCW_PC); }
	~SExact()	{ unsigned x; _controlfp_s(&x, old, _MCW_PC); }
};

// ---- arithmetic on the processor -----------------------------------------------------------------------------------

// The value that a card keeps in FP16 when it rounds down: 11 significant bits, for numbers of this test's range.
static double Half(double v)
{
	if (v <= 0)
		return 0;
	int e;
	frexp(v, &e);
	const double step = ldexp(1.0, (e < -13 ? -13 : e) - 11);
	return floor(v / step) * step;
}

// Worst error of N equal pictures in output levels, with a card that rounds down.
static double WorstModel(unsigned n, bool grouped)
{
	const SExact exact;
	double worst = 0;
	for (int code = 0; code < 256; code++)
	{
		const double v = pow(code / 255.0, 2.2);
		double sum = 0, group = 0;
		for (unsigned k = 0; k < n; k++)
		{
			const SAccumStep s = AccumStep(n, k, grouped);
			double& to = grouped ? group : sum;
			to = Half((s.first ? 0 : to) + Half(v * s.weight));
			if (s.flush)
				sum = Half((s.flush_first ? 0 : sum) + Half(group * s.flush_weight));
		}
		worst = __max(worst, fabs(pow(sum, 1 / 2.2) * 255 - code));
	}
	return worst;
}

static void TestSteps()
{
	for (unsigned n = 1; n <= 64; n++)
		for (int grouped = 0; grouped < 2; grouped++)
		{
			const SExact exact;
			double sum = 0, group = 0;
			unsigned firsts = 0, flushes = 0, clears = 0;
			for (unsigned k = 0; k < n; k++)
			{
				const SAccumStep s = AccumStep(n, k, grouped != 0);
				double& to = grouped ? group : sum;
				to = (s.first ? 0 : to) + s.weight;
				firsts += s.first;
				CHECK(k || s.first);
				if (s.flush)
				{
					CHECK(fabs(group - 1) < 1e-6);			// a group holds a mean, so it uses the whole range of FP16
					sum = (s.flush_first ? 0 : sum) + group * s.flush_weight;
					clears += s.flush_first;
					flushes++;
				}
				CHECK(k + 1 < n || !grouped || s.flush);	// nothing stays in the group
			}
			CHECK(fabs(sum - 1) < 1e-6);
			CHECK(firsts == (grouped ? (n + 7) / 8 : 1) && flushes == (grouped ? firsts : 0) && clears == (grouped ? 1u : 0u));
		}
	CHECK(!AccumGrouped(8, ACCUM_FP16) && AccumGrouped(9, ACCUM_FP16) && !AccumGrouped(64, ACCUM_FP32));
	// Why there are groups: the numbers of spike S2 (2.39 and 0.43 levels measured on the card).
	const double direct = WorstModel(64, false), groups = WorstModel(64, true);
	printf("model of a card that rounds FP16 down, 64 sub-frames: worst error %.2f levels direct, %.2f in groups\n", direct, groups);
	CHECK(direct > 1.5 && groups < 1);
}

static void TestPackSize()
{
	unsigned w = 0, h = 0;
	CHECK(PackTargetSize(1920, 1080, w, h) && w == 480 && h == 1620);
	CHECK(PackTargetSize(1080, 1920, w, h) && w == 270 && h == 2880);
	CHECK(!PackTargetSize(1922, 1080, w, h) && !PackTargetSize(1920, 1081, w, h) && !PackTargetSize(0, 0, w, h) &&
		!PackTargetSize(0xfffffffcu, 2, w, h) && !PackTargetSize(16388, 1080, w, h));
}

// ---- the card --------------------------------------------------------------------------------------------------------

static IDirect3DDevice9* g_device = NULL;

struct SPicture				// a target with a way there and back
{
	unsigned			w, h, bytes;
	IDirect3DTexture9*	texture;
	IDirect3DSurface9	*surface, *memory;

	SPicture(unsigned w_, unsigned h_, D3DFORMAT format, unsigned bytes_ = 4) : w(w_), h(h_), bytes(bytes_), texture(NULL), surface(NULL), memory(NULL)
	{
		CHECK(SrmCreateTarget(g_device, w, h, format, &texture, &surface));
		CHECK(SUCCEEDED(g_device->CreateOffscreenPlainSurface(w, h, format, D3DPOOL_SYSTEMMEM, &memory, NULL)));
	}
	~SPicture()
	{
		if (memory)		memory->Release();
		if (surface)	surface->Release();
		if (texture)	texture->Release();
	}
	void Put(const TBytes& from)
	{
		D3DLOCKED_RECT r;
		CHECK(SUCCEEDED(memory->LockRect(&r, NULL, 0)));
		for (unsigned y = 0; y < h; y++)
			memcpy((char*)r.pBits + y * r.Pitch, &from[(size_t)y * w * bytes], w * bytes);
		memory->UnlockRect();
		CHECK(SUCCEEDED(g_device->UpdateSurface(memory, NULL, surface, NULL)));
	}
	static TBytes Get(IDirect3DSurface9* target, IDirect3DSurface9* memory, unsigned w, unsigned h, unsigned bytes = 4)
	{
		TBytes out((size_t)w * h * bytes);
		D3DLOCKED_RECT r;
		CHECK(SUCCEEDED(g_device->GetRenderTargetData(target, memory)));
		CHECK(SUCCEEDED(memory->LockRect(&r, NULL, D3DLOCK_READONLY)));
		for (unsigned y = 0; y < h; y++)
			memcpy(&out[(size_t)y * w * bytes], (const char*)r.pBits + y * r.Pitch, w * bytes);
		memory->UnlockRect();
		return out;
	}
	TBytes Get() { return Get(surface, memory, w, h, bytes); }
private:
	SPicture(const SPicture&);
	SPicture& operator=(const SPicture&);
};

enum EKind { NOISE, RAMPS, MOVING, EDGES };

static TBytes Draw(unsigned w, unsigned h, EKind kind, unsigned k)
{
	TBytes out((size_t)w * h * 4);
	for (unsigned y = 0; y < h; y++)
		for (unsigned x = 0; x < w; x++)
		{
			unsigned char* p = &out[((size_t)y * w + x) * 4];
			const unsigned n = Rnd();
			p[0] = (unsigned char)(kind == NOISE ? n : kind == RAMPS ? x : kind == MOVING ? x + 7 * k + 3 * y : n & 1 ? 255 : 0);
			p[1] = (unsigned char)(kind == NOISE ? n >> 8 : kind == RAMPS ? y : kind == MOVING ? y + 5 * k : n & 2 ? 255 : 0);
			p[2] = (unsigned char)(kind == NOISE ? n >> 16 : kind == RAMPS ? x + y : kind == MOVING ? x / 2 + k : n & 4 ? 255 : 0);
			p[3] = 255;
		}
	return out;
}

static void TestPack(CSrmQuad& quad)
{
	const struct { unsigned w, h; EKind kind; } kCases[] = { { 512, 512, NOISE }, { 256, 256, RAMPS }, { 1080, 1920, MOVING }, { 324, 242, EDGES }, { 4, 2, NOISE },
		{ 1920, 1080, NOISE }, { 4096, 16, NOISE } };
	for (int i = 0; i < sizeof(kCases) / sizeof(kCases[0]); i++)
	{
		const unsigned w = kCases[i].w, h = kCases[i].h;
		unsigned texels = 0, rows = 0;
		SrmPassError error = "";
		CSrmPack pack;
		CHECK(pack.Create(quad, w, h, error) && PackTargetSize(w, h, texels, rows));
		SPicture from(w, h, D3DFMT_X8R8G8B8), to(texels, rows, D3DFMT_A8R8G8B8);
		const TBytes bgra = Draw(w, h, kCases[i].kind, 3);
		from.Put(bgra);
		CHECK(quad.Begin() && pack.Run(from.texture, to.surface));
		quad.End();
		const TBytes got = to.Get();

		// The reference of the values, laid out by the reference of the layout.
		TBytes y((size_t)w * h), uv((size_t)w * h / 2);
		std::vector<unsigned> want((size_t)texels * rows);
		const SColourParams params = { false, NULL };
		BgraToNv12Scalar(&bgra[0], (int)w * 4, (int)w, (int)h, &y[0], (int)w, &uv[0], (int)w, params);
		PackNv12Texels(&y[0], (int)w, &uv[0], (int)w, (int)w, (int)h, &want[0], (int)texels * 4, &want[(size_t)texels * h], (int)texels * 4);
		CHECK(!memcmp(&want[0], &y[0], y.size()) && !memcmp(&want[(size_t)texels * h], &uv[0], uv.size()));		// it is plain NV12
		unsigned differ = 0, worst = 0;
		for (size_t b = 0; b < got.size(); b++)
		{
			const unsigned d = (unsigned)abs(got[b] - ((const unsigned char*)&want[0])[b]);
			differ += d != 0;
			worst = __max(worst, d);
		}
		printf("NV12 %ux%u: %u of %u bytes differ from BgraToNv12, largest difference %u\n", w, h, differ, (unsigned)got.size(), worst);
		// One code is the limit of the design. Here the same whole numbers are expected; a card that fails this line and
		// not the next one is good enough.
		CHECK(differ == 0);
		CHECK(worst <= 1);
		pack.Release();
	}
}

static void TestAccum(CSrmQuad& quad)
{
	unsigned char gamma[3][256];
	const float balance[3] = { 1.f, 0.9f, 0.8f };			// three different rows: a swapped channel shows
	GammaLut(1.2f, 1.1f, 1.f, gamma, balance);
	const unsigned S = 256;
	SPicture from(S, S, D3DFMT_X8R8G8B8), back(S, S, D3DFMT_X8R8G8B8);
	const struct { unsigned n; EAccumMode least; EKind kind; bool table; } kCases[] = {
		{ 1, ACCUM_DIRECT, NOISE, false }, { 1, ACCUM_DIRECT, RAMPS, true }, { 1, ACCUM_FP32, NOISE, false }, { 1, ACCUM_FP16, RAMPS, true },
		{ 2, ACCUM_DIRECT, MOVING, false }, { 16, ACCUM_DIRECT, RAMPS, false }, { 16, ACCUM_DIRECT, MOVING, true }, { 64, ACCUM_DIRECT, RAMPS, true },
		{ 64, ACCUM_DIRECT, MOVING, false }, { 13, ACCUM_DIRECT, MOVING, false }, { 8, ACCUM_FP16, MOVING, false }, { 16, ACCUM_FP16, RAMPS, false },
		{ 64, ACCUM_FP16, RAMPS, false }, { 64, ACCUM_FP16, MOVING, false }, { 13, ACCUM_FP16, MOVING, true } };
	for (int i = 0; i < sizeof(kCases) / sizeof(kCases[0]); i++)
	{
		const unsigned n = kCases[i].n;
		SrmPassError error = "";
		CSrmAccum accum;
		// Half of the cases have room for more sub-frames than this output frame has (Count).
		const unsigned most = n % 4 ? n : 64;
		CHECK(accum.Create(quad, S, S, D3DFMT_X8R8G8B8, most, kCases[i].table ? gamma : NULL, kCases[i].least, error));
		CHECK(!accum.Count(0) && !accum.Count(most + 1) && accum.Count(n));
		CHECK(accum.Mode() == (n == 1 && kCases[i].least == ACCUM_DIRECT ? ACCUM_DIRECT : kCases[i].least == ACCUM_FP16 ? ACCUM_FP16 : ACCUM_FP32));
		std::vector<double> sum(S * S * 3);
		TBytes picture;
		// An output frame that stops half way leaves nothing behind.
		from.Put(Draw(S, S, NOISE, 0));
		CHECK(quad.Begin());
		if (n > 1)
			CHECK(accum.Add(from.texture, true) && !accum.Full());
		quad.End();
		for (unsigned k = 0; k < n; k++)
		{
			if (!k || kCases[i].kind == MOVING)
				picture = Draw(S, S, kCases[i].kind, k);
			from.Put(picture);
			CHECK(quad.Begin() && accum.Add(from.texture, k == 0));
			quad.End();
			CHECK(accum.Full() == (k + 1 == n));
			const SExact exact;
			for (unsigned p = 0; p < S * S; p++)
				for (int c = 0; c < 3; c++)
					sum[p * 3 + c] += pow(picture[p * 4 + c] / 255.0, 2.2);
		}
		CHECK(quad.Begin());
		CHECK(!accum.Add(from.texture, false));			// one too many
		CHECK(accum.Resolve(accum.Sum()));
		CHECK(accum.Finish());
		quad.End();
		CHECK((accum.Final() == accum.Result()) == !kCases[i].table);
		const TBytes got = SPicture::Get(accum.FinalSurface(), back.memory, S, S);
		unsigned hist[3] = { 0, 0, 0 };
		{
			const SExact exact;
			for (unsigned p = 0; p < S * S; p++)
				for (int c = 0; c < 3; c++)
				{
					// The error in codes before the table: the table may spread one code over several.
					const double mean = pow(sum[p * 3 + c] / n, 1 / 2.2) * 255;
					const int want = (int)floor(mean + 0.5), have = got[p * 4 + c];
					int off = 2;
					for (int d = 0; d < 2 && off == 2; d++)
						for (int s = -1; s <= 1; s += 2)
						{
							const int code = want + d * s;
							if (code >= 0 && code < 256 && (kCases[i].table ? gamma[2 - c][code] : code) == have && off == 2)
								off = d;
						}
					hist[off]++;
				}
		}
		printf("%2u sub-frames, %s, %s%s: channels off by 0 / 1 / more: %u %u %u\n", n, accum.Mode() == ACCUM_DIRECT ? "no sum" : accum.Mode() == ACCUM_FP32 ? "FP32" : "FP16",
			kCases[i].kind == MOVING ? "moving" : "still", kCases[i].table ? ", gamma table" : "", hist[0], hist[1], hist[2]);
		CHECK(hist[2] == 0);
		// Moving sums can end exactly between two codes, there either is right. FP32 and a still picture: nothing to round.
		if (accum.Mode() != ACCUM_FP16)
			CHECK(hist[1] <= (kCases[i].kind == MOVING ? S * S * 3 / 50 : 0));
		accum.Release();
	}
}

// The gamma table comes after the 2D list: a solid quad drawn onto the result between Resolve and Finish (as the job draws
// the recorded HUD or loading screen there) comes out through the table, as the picture around it. The result itself has
// no table. A neutral or identity table makes no final target.
static void TestOverlay(CSrmQuad& quad)
{
	const unsigned S = 64, x0 = 16, x1 = 48;
	unsigned char gamma[3][256], identity[3][256];
	const float balance[3] = { 1.f, 0.9f, 0.8f };
	GammaLut(1.5f, 1.5f, 0.5f, gamma, balance);
	GammaLut(1.f, 1.f, 1.f, identity, NULL);
	const unsigned char solid[3] = { 40, 128, 220 };		// blue, green, red
	SrmPassError error = "";
	IDirect3DPixelShader9* const shader = quad.Shader("float4 main():COLOR{return float4(220,128,40,255)/255;}", "main", error);
	CHECK(shader != NULL);
	SPicture from(S, S, D3DFMT_X8R8G8B8), back(S, S, D3DFMT_X8R8G8B8);
	const TBytes picture = Draw(S, S, RAMPS, 0);
	from.Put(picture);
	const struct { unsigned n; const unsigned char (*table)[256]; } kCases[] = {
		{ 1, gamma }, { 2, gamma }, { 1, NULL }, { 2, identity } };
	for (int i = 0; i < sizeof(kCases) / sizeof(kCases[0]); i++)
	{
		const unsigned n = kCases[i].n;
		const bool table = kCases[i].table == gamma;
		CSrmAccum accum;
		CHECK(accum.Create(quad, S, S, D3DFMT_X8R8G8B8, n, kCases[i].table, ACCUM_DIRECT, error));
		CHECK(quad.Begin());
		for (unsigned k = 0; k < n; k++)
			CHECK(accum.Add(from.texture, k == 0));
		CHECK(accum.Resolve(accum.Sum()));
		const CSrmQuad::SDraw draw = { shader, from.texture, S, S, NULL, accum.ResultSurface(), x0, 0, x1 - x0, S, 1.f, false };
		CHECK(shader && quad.Draw(draw));
		const TBytes resolved = SPicture::Get(accum.ResultSurface(), back.memory, S, S);
		CHECK(accum.Finish());
		quad.End();
		CHECK((accum.Final() == accum.Result()) == !table && (accum.FinalSurface() == accum.ResultSurface()) == !table);
		const TBytes got = SPicture::Get(accum.FinalSurface(), back.memory, S, S);
		unsigned wrong_result = 0, wrong_final = 0, wrong_overlay = 0;
		for (unsigned y = 0; y < S; y++)
			for (unsigned x = 0; x < S; x++)
				for (int c = 0; c < 3; c++)
				{
					const size_t p = ((size_t)y * S + x) * 4 + c;
					const bool over = x >= x0 && x < x1;
					const int code = over ? solid[c] : picture[p];
					wrong_result += resolved[p] != code;
					const int want = table ? gamma[2 - c][code] : code;
					(over ? wrong_overlay : wrong_final) += got[p] != want;
				}
		printf("2D list before the table, %u sub-frames, %s: channels wrong: result %u, picture %u, list %u\n", n,
			table ? "gamma table" : kCases[i].table ? "identity table" : "no table", wrong_result, wrong_final, wrong_overlay);
		CHECK(wrong_result == 0 && wrong_final == 0 && wrong_overlay == 0);
		accum.Release();
	}
	if (shader)
		shader->Release();
}

// ---- the seam --------------------------------------------------------------------------------------------------------

static CSrmQuad* g_pass_quad = NULL;

// result = colour * factor, with a shader of its own. It looks at what it is given.
struct SScale : ISrmFramePass
{
	float						factor;
	IDirect3DPixelShader9*		shader;
	unsigned					w, h, runs;
	bool						fail_init, fail_run;

	explicit SScale(float f) : factor(f), shader(NULL), w(0), h(0), runs(0), fail_init(false), fail_run(false) {}
	bool Init(IDirect3DDevice9* device, unsigned w_, unsigned h_) override
	{
		CHECK(device == g_device);
		w = w_;
		h = h_;
		SrmPassError error = "";
		shader = g_pass_quad->Shader("sampler s0:register(s0);float4 sz:register(c0);float4 a:register(c1);"
			"float4 main(float2 t:TEXCOORD0):COLOR{return tex2Dlod(s0,float4(t*sz.xy,0,0))*a.x;}", "main", error);
		CHECK(shader != NULL);
		return !fail_init;
	}
	bool Run(const SSrmPassContext& c) override
	{
		runs++;
		CHECK(c.colour_in && c.colour_out);
		const CSrmQuad::SDraw draw = { shader, c.colour_in, w, h, NULL, c.colour_out, 0, 0, w, h, factor, false };
		return !fail_run && g_pass_quad->Draw(draw);
	}
	void Release() override
	{
		if (shader)
			shader->Release();
		shader = NULL;
	}
};

static void TestSeam(CSrmQuad& quad)
{
	const unsigned S = 64;
	g_pass_quad = &quad;
	SrmPassError error = "";
	SSrmPassContext context;
	memset(&context, 0, sizeof(context));
	context.subframes = 2;
	SPicture from(S, S, D3DFMT_X8R8G8B8), back(S, S, D3DFMT_X8R8G8B8);
	from.Put(TBytes(S * S * 4, 200));

	CSrmFramePasses none;
	CHECK(none.Init(g_device, S, S, D3DFMT_X8R8G8B8, D3DFMT_A16B16G16R16F, error));
	CHECK(none.Run(SRM_PASS_SUBFRAME, context, from.texture) == from.texture && !none.Any(SRM_PASS_SUM));

	// P1 twice and a third time (the two targets in turn), P2 on the sum in linear light, P3 on the picture.
	SScale half(0.5f), twice(2.f), same(1.f), quarter((float)pow(0.5, 2.2)), dark(0.5f);
	CSrmFramePasses passes;
	CHECK(passes.Add(SRM_PASS_SUBFRAME, &half) && passes.Add(SRM_PASS_SUBFRAME, &twice) && passes.Add(SRM_PASS_SUBFRAME, &same));
	CHECK(passes.Add(SRM_PASS_SUM, &quarter) && passes.Add(SRM_PASS_PICTURE, &dark));
	CSrmAccum accum;
	CHECK(accum.Create(quad, S, S, D3DFMT_X8R8G8B8, 2, NULL, ACCUM_DIRECT, error));
	CHECK(passes.Init(g_device, S, S, D3DFMT_X8R8G8B8, accum.SumFormat(), error));
	CHECK(quad.Begin());
	for (int k = 0; k < 2; k++)
		CHECK(accum.Add(passes.Run(SRM_PASS_SUBFRAME, context, from.texture), k == 0));
	CHECK(accum.Resolve(passes.Run(SRM_PASS_SUM, context, accum.Sum())) && accum.Finish());
	const TBytes after_sum = SPicture::Get(accum.FinalSurface(), back.memory, S, S);
	IDirect3DTexture9* const last = passes.Run(SRM_PASS_PICTURE, context, accum.Final());
	CHECK(last && last != accum.Final());
	quad.End();
	IDirect3DSurface9* surface = NULL;
	CHECK(last && SUCCEEDED(last->GetSurfaceLevel(0, &surface)));
	const TBytes after_picture = SPicture::Get(surface, back.memory, S, S);
	surface->Release();
	printf("seam: 200 comes out as %d after P1 and P2 and as %d after P3\n", after_sum[0], after_picture[0]);
	CHECK(after_sum[0] == 100 && after_picture[0] == 50 && after_picture[S * S * 4 - 2] == 50);
	CHECK(half.runs == 2 && same.runs == 2 && quarter.runs == 1 && dark.runs == 1);

	twice.fail_run = true;
	const unsigned before = same.runs;
	CHECK(quad.Begin());
	CHECK(passes.Run(SRM_PASS_SUBFRAME, context, from.texture) == NULL && same.runs == before);
	CHECK(!accum.Add(NULL, true) && !accum.Resolve(NULL));
	quad.End();
	passes.Release();
	CHECK(!half.shader && !dark.shader);
	dark.fail_init = true;
	CHECK(!passes.Init(g_device, S, S, D3DFMT_X8R8G8B8, accum.SumFormat(), error) && error[0] && !half.shader && !dark.shader);
	passes.Clear();
	CHECK(!passes.Any(SRM_PASS_SUBFRAME));
	for (int i = 0; i < 4; i++)
		CHECK(passes.Add(SRM_PASS_SUM, &half));
	CHECK(!passes.Add(SRM_PASS_SUM, &half) && !passes.Add(SRM_PASS_SUBFRAME, NULL));
	accum.Release();
}

// A pass of slot P2 gets the sum in linear light for any number of sub-frames, also for one.
static void TestSumSlot(CSrmQuad& quad)
{
	const unsigned S = 64;
	g_pass_quad = &quad;
	SPicture from(S, S, D3DFMT_X8R8G8B8), back(S, S, D3DFMT_X8R8G8B8);
	from.Put(TBytes(S * S * 4, 200));
	SScale half_light((float)pow(0.5, 2.2));
	CSrmFramePasses none, passes;
	CHECK(AccumLeast(none, false) == ACCUM_DIRECT && AccumLeast(none, true) == ACCUM_FP16);
	CHECK(passes.Add(SRM_PASS_SUM, &half_light));
	for (unsigned n = 1; n <= 2; n++)
		for (int fp16 = 0; fp16 < 2; fp16++)
		{
			SrmPassError error = "";
			SSrmPassContext context;
			memset(&context, 0, sizeof(context));
			context.subframes = n;
			CSrmAccum accum;
			CHECK(accum.Create(quad, S, S, D3DFMT_X8R8G8B8, n, NULL, AccumLeast(passes, fp16 != 0), error));
			CHECK(accum.Mode() == (fp16 ? ACCUM_FP16 : ACCUM_FP32));
			CHECK(passes.Init(g_device, S, S, D3DFMT_X8R8G8B8, accum.SumFormat(), error));
			CHECK(quad.Begin());
			for (unsigned k = 0; k < n; k++)
				CHECK(accum.Add(from.texture, k == 0));
			CHECK(accum.Resolve(passes.Run(SRM_PASS_SUM, context, accum.Sum())) && accum.Finish());
			quad.End();
			const int got = SPicture::Get(accum.FinalSurface(), back.memory, S, S)[0];
			printf("half the light in slot P2, %u sub-frames, %s: 200 comes out as %d\n", n, fp16 ? "FP16" : "FP32", got);
			CHECK(got == 100);
			passes.Release();
			accum.Release();
		}
}

// ---- a card with little video memory ---------------------------------------------------------------------------------

static UINT g_free_mib = 0;
static UINT STDMETHODCALLTYPE FakeFree(IDirect3DDevice9*) { return g_free_mib << 20; }

// The device's answer to GetAvailableTextureMem (the fifth method of the interface) is replaced for the time of the test.
static void TestMemory(CSrmQuad& quad)
{
	void** const method = *(void***)g_device + 4;
	void* const real = *method;
	DWORD protection;
	if (!VirtualProtect(method, sizeof(*method), PAGE_EXECUTE_READWRITE, &protection))
	{
		CHECK(!"the device's table can be written");
		return;
	}
	*method = (void*)&FakeFree;
	// 1920x1080: 31 MiB with 16 bytes per pixel (FP32, and FP16 in groups), 15 MiB with 8; 64 have to stay free. A gamma table that is
	// not the identity (table 2) makes a second picture, the final one (7 MiB), and 71 have to stay free; no table (0) and the identity
	// (1) leave the first numbers.
	const struct { unsigned n; EAccumMode least; UINT free; bool good; EAccumMode mode; int table; } kCases[] = {
		{ 16, ACCUM_DIRECT, 95, true, ACCUM_FP32 }, { 16, ACCUM_DIRECT, 94, false, ACCUM_DIRECT }, { 9, ACCUM_DIRECT, 94, false, ACCUM_DIRECT },
		{ 16, ACCUM_FP16, 95, true, ACCUM_FP16 }, { 16, ACCUM_FP16, 94, false, ACCUM_DIRECT },
		{ 8, ACCUM_DIRECT, 95, true, ACCUM_FP32 }, { 8, ACCUM_DIRECT, 94, true, ACCUM_FP16 }, { 8, ACCUM_DIRECT, 79, true, ACCUM_FP16 },
		{ 8, ACCUM_DIRECT, 78, false, ACCUM_DIRECT }, { 1, ACCUM_FP32, 94, true, ACCUM_FP16 }, { 1, ACCUM_DIRECT, 0, true, ACCUM_DIRECT },
		{ 16, ACCUM_DIRECT, 95, true, ACCUM_FP32, 1 }, { 16, ACCUM_DIRECT, 94, false, ACCUM_DIRECT, 1 }, { 8, ACCUM_DIRECT, 79, true, ACCUM_FP16, 1 },
		{ 16, ACCUM_DIRECT, 102, true, ACCUM_FP32, 2 }, { 16, ACCUM_DIRECT, 101, false, ACCUM_DIRECT, 2 }, { 9, ACCUM_DIRECT, 101, false, ACCUM_DIRECT, 2 },
		{ 16, ACCUM_FP16, 102, true, ACCUM_FP16, 2 }, { 16, ACCUM_FP16, 101, false, ACCUM_DIRECT, 2 },
		{ 8, ACCUM_DIRECT, 102, true, ACCUM_FP32, 2 }, { 8, ACCUM_DIRECT, 101, true, ACCUM_FP16, 2 }, { 8, ACCUM_DIRECT, 86, true, ACCUM_FP16, 2 },
		{ 8, ACCUM_DIRECT, 85, false, ACCUM_DIRECT, 2 }, { 1, ACCUM_DIRECT, 0, true, ACCUM_DIRECT, 2 } };
	unsigned char gamma[3][256], identity[3][256];
	GammaLut(1.5f, 1.5f, 0.5f, gamma, NULL);
	GammaLut(1.f, 1.f, 1.f, identity, NULL);
	for (int i = 0; i < sizeof(kCases) / sizeof(kCases[0]); i++)
	{
		g_free_mib = kCases[i].free;
		SrmPassError error = "";
		CSrmAccum accum;
		const bool good = accum.Create(quad, 1920, 1080, D3DFMT_X8R8G8B8, kCases[i].n, kCases[i].table == 2 ? gamma : kCases[i].table == 1 ? identity : NULL,
			kCases[i].least, error);
		printf("%2u sub-frames, table %d, with %u MiB free: %s%s\n", kCases[i].n, kCases[i].table, kCases[i].free, good ? accum.Mode() == ACCUM_FP32 ? "FP32" : accum.Mode() == ACCUM_FP16 ? "FP16" : "no sum" : "refused, ", error);
		CHECK(good == kCases[i].good && accum.Mode() == kCases[i].mode);
		CHECK(good || strstr(error, "no video memory to add up pictures of this size"));
		CHECK(good || (kCases[i].n > 8) == (strstr(error, "at most 8 sub-frames") != NULL));
		accum.Release();
	}
	*method = real;
	VirtualProtect(method, sizeof(*method), protection, &protection);
}

// Only on a device that can be asked. The targets are the caller's.
static void TestStates(CSrmQuad& quad)
{
	SPicture from(64, 64, D3DFMT_X8R8G8B8), other(64, 64, D3DFMT_X8R8G8B8);
	from.Put(TBytes(64 * 64 * 4, 90));
	SrmPassError error = "";
	CSrmAccum accum;
	unsigned char gamma[3][256];
	GammaLut(1.5f, 1.5f, 0.5f, gamma, NULL);				// the table pass too
	CHECK(accum.Create(quad, 64, 64, D3DFMT_X8R8G8B8, 2, gamma, ACCUM_DIRECT, error));
	g_device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
	g_device->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_DESTCOLOR);
	g_device->SetRenderState(D3DRS_COLORWRITEENABLE, 7);
	g_device->SetRenderState(D3DRS_CULLMODE, D3DCULL_CW);
	g_device->SetRenderState(D3DRS_STENCILENABLE, TRUE);
	g_device->SetSamplerState(0, D3DSAMP_MAXANISOTROPY, 7);
	g_device->SetSamplerState(1, D3DSAMP_MINFILTER, D3DTEXF_ANISOTROPIC);
	const float bias = -0.5f, c0[4] = { 1, 2, 3, 4 };
	g_device->SetSamplerState(0, D3DSAMP_MIPMAPLODBIAS, *(const DWORD*)&bias);
	g_device->SetPixelShaderConstantF(0, c0, 1);
	g_device->SetTexture(1, other.texture);
	DWORD render[2][210], sampler[2][16][14];
	for (int look = 0; look < 2; look++)
	{
		for (int i = 7; i < 210; i++)
			if (FAILED(g_device->GetRenderState((D3DRENDERSTATETYPE)i, &render[look][i])))
				render[look][i] = 0;
		for (DWORD s = 0; s < 16; s++)
			for (int i = 1; i < 14; i++)
				g_device->GetSamplerState(s, (D3DSAMPLERSTATETYPE)i, &sampler[look][s][i]);
		if (!look)
		{
			CHECK(quad.Begin() && accum.Add(from.texture, true) && accum.Add(from.texture, false) && accum.Resolve(accum.Sum()) && accum.Finish());
			quad.End();
		}
	}
	bool same = true;
	for (int i = 7; i < 210; i++)
		same = same && render[0][i] == render[1][i];
	for (int s = 0; s < 16; s++)
		for (int i = 1; i < 14; i++)
			same = same && sampler[0][s][i] == sampler[1][s][i];
	CHECK(same);
	float c[4] = { 0 };
	IDirect3DBaseTexture9* texture = NULL;
	IDirect3DPixelShader9* shader = NULL;
	g_device->GetPixelShaderConstantF(0, c, 1);
	g_device->GetTexture(1, &texture);
	g_device->GetPixelShader(&shader);
	CHECK(!memcmp(c, c0, sizeof(c)) && texture == other.texture && !shader);
	if (texture)
		texture->Release();
	g_device->SetTexture(1, NULL);
	accum.Release();
}

static void Refusals(CSrmQuad& quad)
{
	SrmPassError error = "";
	CSrmAccum accum;
	CSrmPack pack;
	CSrmQuad empty;
	CHECK(!accum.Create(quad, 0, 64, D3DFMT_X8R8G8B8, 2, NULL, ACCUM_DIRECT, error) && error[0]);
	CHECK(!accum.Create(quad, 64, 64, D3DFMT_X8R8G8B8, 0, NULL, ACCUM_DIRECT, error));
	CHECK(!accum.Create(empty, 64, 64, D3DFMT_X8R8G8B8, 1, NULL, ACCUM_DIRECT, error));
	CHECK(!accum.Create(quad, 40000, 64, D3DFMT_X8R8G8B8, 16, NULL, ACCUM_DIRECT, error) && !accum.Result() && !accum.Add(NULL, true));
	error[0] = 0;
	CHECK(!pack.Create(quad, 1922, 1080, error) && error[0] && !pack.Run(NULL, NULL));
	error[0] = 0;
	CHECK(!empty.Begin() && !empty.Shader("float4 main():COLOR{return 1;}", "main", error) && error[0]);
	empty.End();
	error[0] = 0;
	CHECK(quad.Shader("float4 main():COLOR{return wrong;}", "main", error) == NULL && strstr(error, "does not compile"));
}

static double Milliseconds()
{
	LARGE_INTEGER now, rate;
	QueryPerformanceCounter(&now);
	QueryPerformanceFrequency(&rate);
	return (double)now.QuadPart * 1000 / (double)rate.QuadPart;
}

static void WaitForCard()
{
	IDirect3DQuery9* query = NULL;
	if (FAILED(g_device->CreateQuery(D3DQUERYTYPE_EVENT, &query)))
		return;
	query->Issue(D3DISSUE_END);
	BOOL done;
	while (query->GetData(&done, sizeof(done), D3DGETDATA_FLUSH) == S_FALSE)
		SwitchToThread();
	query->Release();
}

static void Times(CSrmQuad& quad)
{
	const SExact exact;
	const unsigned kSizes[2][2] = { { 1920, 1080 }, { 3840, 2160 } };
	for (int s = 0; s < 2; s++)
		for (int mode = 0; mode < 2; mode++)
		{
			const unsigned w = kSizes[s][0], h = kSizes[s][1];
			SrmPassError error = "";
			CSrmAccum accum;
			CSrmPack pack;
			SPicture from(w, h, D3DFMT_X8R8G8B8), to(w / 4, h / 2 * 3, D3DFMT_A8R8G8B8);
			from.Put(Draw(w, h, NOISE, 0));
			CHECK(accum.Create(quad, w, h, D3DFMT_X8R8G8B8, 16, NULL, mode ? ACCUM_FP16 : ACCUM_FP32, error) && pack.Create(quad, w, h, error));
			double best[3] = { 1e9, 1e9, 1e9 };
			for (int turn = 0; turn < 12; turn++)
			{
				WaitForCard();
				double t[4];
				t[0] = Milliseconds();
				for (int k = 0; k < 16; k++)
				{
					quad.Begin();
					accum.Add(from.texture, k == 0);
					quad.End();
				}
				WaitForCard();
				t[1] = Milliseconds();
				quad.Begin();
				accum.Resolve(accum.Sum());
				accum.Finish();
				quad.End();
				WaitForCard();
				t[2] = Milliseconds();
				quad.Begin();
				pack.Run(accum.Final(), to.surface);
				quad.End();
				WaitForCard();
				t[3] = Milliseconds();
				for (int i = 0; i < 3; i++)
					best[i] = __min(best[i], t[i + 1] - t[i]);
			}
			printf("%ux%u %s, best of 12, card waited for: one sub-frame %.2f ms, resolve %.2f ms, NV12 %.2f ms\n", w, h, mode ? "FP16 in groups" : "FP32",
				best[0] / 16, best[1], best[2]);
			accum.Release();
			pack.Release();
		}
}

static bool RunOnCard(bool pure, bool times)
{
	HWND window = CreateWindowA("STATIC", "srm_frame_pass_test", WS_POPUP, 0, 0, 64, 64, NULL, NULL, NULL, NULL);
	IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
	D3DPRESENT_PARAMETERS pp;
	memset(&pp, 0, sizeof(pp));
	pp.Windowed			= TRUE;
	pp.SwapEffect		= D3DSWAPEFFECT_COPY;
	pp.BackBufferFormat	= D3DFMT_UNKNOWN;
	pp.BackBufferWidth	= pp.BackBufferHeight = 64;
	pp.hDeviceWindow	= window;
	// The flags of the engine (HW.cpp): no D3DCREATE_FPU_PRESERVE.
	if (!d3d || FAILED(d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, window, D3DCREATE_HARDWARE_VERTEXPROCESSING | (pure ? D3DCREATE_PUREDEVICE : 0), &pp, &g_device)))
		return false;
	IDirect3DSurface9* back = NULL;
	g_device->GetRenderTarget(0, &back);
	g_device->AddRef();
	const ULONG references = g_device->Release();
	SrmPassError error = "";
	CSrmQuad quad;
	CHECK(quad.Create(g_device, error));
	if (error[0])
		printf("%s\n", error);
	g_device->BeginScene();					// the job runs inside the scene of the engine
	if (pure)
	{
		TestPack(quad);
		TestAccum(quad);
		TestOverlay(quad);
		TestSeam(quad);
		TestSumSlot(quad);
		TestMemory(quad);
		Refusals(quad);
		if (times)
			Times(quad);
	}
	else
		TestStates(quad);
	g_device->EndScene();
	quad.Release();
	g_device->SetRenderTarget(0, back);
	for (DWORD i = 0; i < 2; i++)
		g_device->SetTexture(i, NULL);
	g_device->AddRef();
	const ULONG left = g_device->Release();
	CHECK(left == references);
	back->Release();
	// Nothing of the default pool is left: a reset would fail.
	CHECK(SUCCEEDED(g_device->Reset(&pp)));
	g_device->Release();
	g_device = NULL;
	d3d->Release();
	DestroyWindow(window);
	return true;
}

int main(int argc, char** argv)
{
#ifdef SRM_TEST_X87_24
	unsigned old;
	_controlfp_s(&old, _PC_24, _MCW_PC);
	printf("with the arithmetic of the game\n");
#endif
	TestSteps();
	TestPackSize();
	if (!RunOnCard(true, argc > 1 && !strcmp(argv[1], "time")) || !RunOnCard(false, false))
		printf("NOT RUN: no Direct3D 9 device, the passes on the card are not tested\n");
	printf("%d checks, %d failed\n", g_checks, g_failed);
	return g_failed ? 1 : 0;
}
