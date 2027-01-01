// Standalone unit test of srm_demo/dev/SrmDraw2DExpand (not part of any vcxproj): a recorded 2D list, expanded for a
// target of the recorded size (1x), of twice that size (2x) and of other aspects (bars), and drawn by the software
// rasteriser of the editor's toolkit (srm_ui_soft.h), gives the picture that an independent drawing of the same
// commands gives: quads, rotated quads, texts in three alignments with a fractional interval and a scale, triangles,
// lines, a scissor, a group mask, a group transform, blending. Also the numbers: text texture coordinates, batches,
// vertex colours, split calls with small buffers, hostile lists, the font table, the names of the machine in a text.
// From Git Bash at the root of the repository, plain and with the arithmetic of the game:
//
//   F="../srm_demo/dev/SrmDraw2DExpand.cpp ../srm_demo/format/SrmCodec.cpp ../srm_demo/format/SrmRecordsWorld.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_draw2d_play_test /O2 /MD $F"
//   SRM_TEST_OUT=srm_draw2d_play_test_x87 cmd //c "xr_3da\\tests\\build_srm_test.bat srm_draw2d_play_test /O2 /MD /arch:SSE /fp:fast /DSRM_TEST_X87_24 $F"
//
// With SRM_DRAW2D_PNG set to a folder, the pictures are written there as PNG files to be looked at.
// strncpy, sprintf and getenv of the test's own helpers: the lengths are fixed there.
#define _CRT_SECURE_NO_WARNINGS
#include "srm_demo/dev/SrmDraw2DExpand.h"
#include "srm_ui_soft.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <map>
#include <string>
#include <vector>

using namespace srmd;

static int g_fail = 0, g_checks = 0;

static void check(bool ok, const std::string& what)
{
	++g_checks;
	if (ok) return;
	if (++g_fail < 60) printf("FAIL: %s\n", what.c_str());
}

static void eq(uint64_t got, uint64_t want, const std::string& what)
{
	check(got == want, what + ": " + std::to_string(got) + ", expected " + std::to_string(want));
}

static void eqi(int64_t got, int64_t want, const std::string& what)
{
	check(got == want, what + ": " + std::to_string(got) + ", expected " + std::to_string(want));
}

static void near(double got, double want, const std::string& what, double tolerance = 1e-4)
{
	check(fabs(got - want) <= tolerance, what + ": " + std::to_string(got) + ", expected " + std::to_string(want));
}

// Values that are not finite, made at run time (a constant would draw warning C4756 under /fp:fast).
static float Inf() { volatile float big = 1e38f; return big * 10.f; }
static float Nan() { volatile float zero = 0; return zero / zero; }

// ---------------------------------------------------------------------------------------------
// The recorded list
// ---------------------------------------------------------------------------------------------

const int kRecW = 160, kRecH = 120;

struct SListBuilder
{
	std::vector<S2DCmd> cmd;
	std::vector<S2DVertex> vtx;

	S2DCmd& Add(uint8_t prim, uint8_t group, uint8_t blender, uint32_t texture, uint32_t colour)
	{
		S2DCmd c;
		memset(&c, 0, sizeof(c));
		c.prim = prim; c.group = group; c.blender = blender; c.texture = texture; c.colour = colour;
		c.first_vertex = (uint32_t)vtx.size();
		cmd.push_back(c);
		return cmd.back();
	}
	void V(float x, float y, float u, float v, uint32_t colour)
	{
		S2DVertex p = { x, y, u, v, colour };
		vtx.push_back(p);
		++cmd.back().vertex_count;
	}
	void Quad(uint8_t group, uint8_t blender, uint32_t texture, uint32_t colour, float x0, float y0, float x1, float y1,
	          float u0 = 0, float v0 = 0, float u1 = 1, float v1 = 1)
	{
		Add(PRIM_QUAD, group, blender, texture, colour);
		V(x0, y0, u0, v0, colour);
		V(x1, y1, u1, v1, colour);
	}
	void Text(uint8_t group, uint32_t font, uint32_t texture, uint32_t colour, float x, float y, float height, float scale,
	          uint8_t align, const char* text)
	{
		S2DCmd& c = Add(PRIM_TEXT, group, B2D_FONT, texture, colour);
		c.font = font; c.align = align; c.text_height = height; c.text_scale = scale;
		strncpy(c.text, text, sizeof(c.text) - 1);
		V(x, y, 0, 0, colour);
	}
	S2DList List() const
	{
		S2DList l;
		l.width = kRecW; l.height = kRecH; l.kind = 0;
		l.count = (uint32_t)cmd.size();
		l.cmd = cmd.empty() ? nullptr : &cmd[0];
		l.vtx = vtx.empty() ? nullptr : &vtx[0];
		l.vertex_total = (uint32_t)vtx.size();
		return l;
	}
};

// Font 7 on texture 2 (64 x 32 texels): A 5, B 7 and space 3 texels wide, C 0 wide; line height 10; interval 1.25.
const uint32_t kFont = 7, kFontUnknown = 9;
const uint32_t kTexPlain = 1, kTexFont = 2, kTexRot = 3;

struct SFonts : public I2DFonts
{
	float table[kFontTableFloats];
	SFonts()
	{
		memset(table, 0, sizeof(table));
		table[kFontTexWidth] = 64; table[kFontTexHeight] = 32; table[kFontLineHeight] = 10; table[kFontIntervalX] = 1.25f;
		table[kFontCount] = 128;
		Glyph('A', 8, 0, 5); Glyph('B', 16, 0, 7); Glyph(' ', 0, 0, 3); Glyph('C', 24, 10, 0);
	}
	void Glyph(int c, float u0, float v0, float w)
	{
		table[kFontTableHead + 3 * c] = u0; table[kFontTableHead + 3 * c + 1] = v0; table[kFontTableHead + 3 * c + 2] = w;
	}
	virtual const float* Font(uint32_t id) const { return id == kFont ? table : nullptr; }
};

// What a command draws, as the independent drawing sees it: a rectangle of recorded pixels (or several), one colour.
struct SExpect { float x0, y0, x1, y1; uint32_t colour; float clip[4]; bool clipped; uint8_t group; };

// The scene: every primitive, with the rectangles that each command must cover.
static void Scene(SListBuilder& b, std::vector<SExpect>& want)
{
	const uint32_t white = 0xFFFFFFFF;
	auto expect = [&](float x0, float y0, float x1, float y1, uint32_t colour, uint8_t group) {
		SExpect e = { x0, y0, x1, y1, colour, { 0, 0, 0, 0 }, false, group };
		want.push_back(e);
	};
	// 0: a textured quad. Texture 1 is plain 0xFF40C080.
	b.Quad(1, B2D_DEFAULT, kTexPlain, white, 10, 10, 40, 30);
	expect(10, 10, 40, 30, 0xFF40C080, 1);
	// 1: group 2 is masked out: nothing.
	b.Quad(2, B2D_DEFAULT, 0, 0xFFFF0000, 0, 0, 160, 120);
	// 2: left text, pen floored to (50, 40): A at 50..55, pen + 6.25; B at 56.25..63.25, pen + 8.75; C has no width;
	// A at 65..70. Height 10.
	b.Text(11, kFont, kTexFont, 0xFF00FF00, 50.7f, 40.2f, 10, 1, 0, "ABCA");
	expect(50, 40, 55, 50, 0xFF00FF00, 11);
	expect(56.25f, 40, 63.25f, 50, 0xFF00FF00, 11);
	expect(65, 40, 70, 50, 0xFF00FF00, 11);
	// 3: right text at scale 2: width of "AB" = 12 x 1.25 = 15, X = 150 - 15 = 135 (the engine leaves out the scale
	// here); A 10 wide, pen + 12.5; B 14 wide, past the right edge. Height 20.
	b.Text(11, kFont, kTexFont, 0xFF00FF00, 150.f, 60.f, 10, 2, 1, "AB");
	expect(135, 60, 145, 80, 0xFF00FF00, 11);
	expect(147.5f, 60, 161.5f, 80, 0xFF00FF00, 11);
	// 4: centred text: X = 80 - floor(15 x 0.5) x 1 = 73; B 73..80, A 81.75..86.75.
	b.Text(11, kFont, kTexFont, 0xFFFF00FF, 80.4f, 90.f, 10, 1, 2, "BA");
	expect(73, 90, 80, 100, 0xFFFF00FF, 11);
	expect(81.75f, 90, 86.75f, 100, 0xFFFF00FF, 11);
	// 5: a font without table: nothing.
	b.Text(11, kFontUnknown, kTexFont, 0xFF00FF00, 5, 5, 10, 1, 0, "AAAA");
	// 6: two triangles of a rectangle, colour per vertex, no texture.
	b.Add(PRIM_TRIANGLES, 1, B2D_DEFAULT, 0, 0xFF000000).flags = F2D_VERTEX_COLOURS;
	b.V(110, 70, 0, 0, 0xFF2050F0); b.V(130, 70, 0, 0, 0xFF2050F0); b.V(130, 85, 0, 0, 0xFF2050F0);
	b.V(110, 70, 0, 0, 0xFF2050F0); b.V(130, 85, 0, 0, 0xFF2050F0); b.V(110, 85, 0, 0, 0xFF2050F0);
	expect(110, 70, 130, 85, 0xFF2050F0, 1);
	// 7: a horizontal and a vertical line through pixel centres: one recorded pixel wide.
	b.Add(PRIM_LINES, 3, B2D_WIRE, 0, 0xFFFFFF00);
	b.V(20, 100.5f, 0, 0, 0xFFFFFF00); b.V(60, 100.5f, 0, 0, 0xFFFFFF00);
	b.V(100.5f, 60, 0, 0, 0xFFFFFF00); b.V(100.5f, 90, 0, 0, 0xFFFFFF00);
	expect(20, 100, 60, 101, 0xFFFFFF00, 3);
	expect(100, 60, 101, 90, 0xFFFFFF00, 3);
	// 8: a quad under a scissor.
	b.Quad(1, B2D_DEFAULT, kTexPlain, white, 100, 10, 150, 50);
	b.cmd.back().flags |= F2D_SCISSOR; b.cmd.back().has_scissor = 1;
	b.cmd.back().scissor[0] = 110; b.cmd.back().scissor[1] = 20; b.cmd.back().scissor[2] = 130; b.cmd.back().scissor[3] = 40;
	{
		SExpect e = { 100, 10, 150, 50, 0xFF40C080, { 110, 20, 130, 40 }, true, 1 };
		want.push_back(e);
	}
	// 9: a rotated quad given in fan order; texture 3 is plain 0xFFFF8040.
	b.Add(PRIM_ROTATED, 1, B2D_DEFAULT, kTexRot, white);
	b.V(60, 10, 0, 1, white); b.V(80, 10, 0, 0, white); b.V(80, 25, 1, 0, white); b.V(60, 25, 1, 1, white);
	expect(60, 10, 80, 25, 0xFFFF8040, 1);
	// 10: group 12 has the transform scale 2, shift (5, -3): (2, 52)..(6, 56) lands on (9, 101)..(17, 109).
	b.Quad(12, B2D_DEFAULT, kTexPlain, white, 2, 52, 6, 56);
	expect(9, 101, 17, 109, 0xFF40C080, 12);
	// 11: half transparent white over the quad of command 0, blender 255 (plays as 0).
	b.Quad(1, B2D_OTHER, 0, 0x80FFFFFF, 5, 5, 25, 15);
	expect(5, 5, 25, 15, 0x80FFFFFF, 1);
}

const uint32_t kMask = ~(1u << 2);

static void GroupXf(S2DGroupXf xf[32])
{
	for (int g = 0; g < 32; ++g) { xf[g].scale = 1; xf[g].dx = 0; xf[g].dy = 0; }
	xf[12].scale = 2; xf[12].dx = 5; xf[12].dy = -3;
}

// ---------------------------------------------------------------------------------------------
// Pictures
// ---------------------------------------------------------------------------------------------

using srmui::ui::SAtlas;

struct SPicture
{
	int w, h;
	std::vector<unsigned> px;
	SPicture(int w_, int h_) : w(w_), h(h_), px((size_t)w_ * h_, 0xFF000000u) {}
};

static SAtlas* Plain(int w, int h, unsigned colour)
{
	SAtlas* a = new SAtlas();
	a->width = w; a->height = h;
	a->pixels.assign((size_t)w * h, colour);
	return a;
}

struct STextures
{
	std::map<uint32_t, SAtlas*> by_id;
	STextures()
	{
		by_id[0] = Plain(1, 1, 0xFFFFFFFF);			// no texture: the vertex colour alone
		by_id[kTexPlain] = Plain(8, 8, 0xFF40C080);
		by_id[kTexFont] = Plain(64, 32, 0xFFFFFFFF);
		by_id[kTexRot] = Plain(2, 2, 0xFFFF8040);
	}
	~STextures() { for (auto& t : by_id) delete t.second; }
	const SAtlas& Get(uint32_t id) const { auto f = by_id.find(id); return *(f == by_id.end() ? by_id.at(0) : f->second); }
};

// The batches through the software rasteriser: the batch's scissor (or the picture), then every triangle.
static void Raster(SPicture& pic, const STextures& tex, const S2DVertex* v, const S2DBatch* b, uint32_t nb)
{
	using namespace srmui::ui::soft_detail;
	for (uint32_t i = 0; i < nb; ++i) {
		int left = 0, top = 0, right = pic.w, bottom = pic.h;
		if (b[i].has_scissor) {
			if (b[i].scissor[0] > left) left = b[i].scissor[0];
			if (b[i].scissor[1] > top) top = b[i].scissor[1];
			if (b[i].scissor[2] < right) right = b[i].scissor[2];
			if (b[i].scissor[3] < bottom) bottom = b[i].scissor[3];
		}
		if (left >= right || top >= bottom)
			continue;
		for (uint32_t k = 0; k + 2 < b[i].vertex_count; k += 3) {
			SCorner c[3];
			for (int j = 0; j < 3; ++j) {
				const S2DVertex& p = v[b[i].first_vertex + k + j];
				c[j].x = (long long)floor((double)p.x * kSubpixel + 0.5);
				c[j].y = (long long)floor((double)p.y * kSubpixel + 0.5);
				c[j].u = p.u; c[j].v = p.v;
				c[j].a = (float)(p.colour >> 24); c[j].r = (float)((p.colour >> 16) & 0xFF);
				c[j].g = (float)((p.colour >> 8) & 0xFF); c[j].b = (float)(p.colour & 0xFF);
			}
			Triangle(tex.Get(b[i].texture), c[0], c[1], c[2], left, top, right, bottom, pic.w, &pic.px[0]);
		}
	}
}

// The independent drawing: each expected rectangle mapped by p x k + offset, the pixels whose centres lie inside it
// (left and top edges inclusive), cut by the expected scissor and by the picture area, blended in order.
static void Reference(SPicture& pic, const std::vector<SExpect>& want, float k, float ox, float oy, int area[4])
{
	using srmui::ui::soft_detail::Blend;
	for (const SExpect& e : want) {
		float x0 = e.x0 * k + ox, x1 = e.x1 * k + ox, y0 = e.y0 * k + oy, y1 = e.y1 * k + oy;
		int px0 = (int)ceil(x0 - 0.5f), px1 = (int)ceil(x1 - 0.5f), py0 = (int)ceil(y0 - 0.5f), py1 = (int)ceil(y1 - 0.5f);
		int lim[4] = { area[0], area[1], area[2], area[3] };
		if (e.clipped) {
			lim[0] = std::max(lim[0], (int)(e.clip[0] * k + ox)); lim[1] = std::max(lim[1], (int)(e.clip[1] * k + oy));
			lim[2] = std::min(lim[2], (int)(e.clip[2] * k + ox)); lim[3] = std::min(lim[3], (int)(e.clip[3] * k + oy));
		}
		px0 = std::max(px0, lim[0]); py0 = std::max(py0, lim[1]); px1 = std::min(px1, lim[2]); py1 = std::min(py1, lim[3]);
		const float a = (float)(e.colour >> 24) / 255.f;
		for (int y = py0; y < py1; ++y)
			for (int x = px0; x < px1; ++x) {
				unsigned& d = pic.px[(size_t)y * pic.w + x];
				d = Blend(d, a, (float)((e.colour >> 16) & 0xFF), (float)((e.colour >> 8) & 0xFF), (float)(e.colour & 0xFF));
			}
	}
}

// Pixels that differ by more than one code in a channel.
static int Differ(const SPicture& a, const SPicture& b, std::string& first)
{
	int n = 0;
	for (int y = 0; y < a.h; ++y)
		for (int x = 0; x < a.w; ++x) {
			unsigned p = a.px[(size_t)y * a.w + x], q = b.px[(size_t)y * a.w + x];
			for (int s = 0; s < 24; s += 8) {
				int d = (int)((p >> s) & 0xFF) - (int)((q >> s) & 0xFF);
				if (d > 1 || d < -1) {
					if (!n) {
						char t[96];
						sprintf(t, " first at (%d, %d): %08X, expected %08X", x, y, p, q);
						first = t;
					}
					++n;
					break;
				}
			}
		}
	return n;
}

static void Save(const SPicture& pic, const char* name)
{
	const char* dir = getenv("SRM_DRAW2D_PNG");
	if (!dir) return;
	std::string path = std::string(dir) + "/" + name + ".png";
	srmui::ui::WritePng(path.c_str(), pic.w, pic.h, &pic.px[0]);
}

// One target: expand, raster, compare with the independent drawing.
static void Compare(const char* name, int tw, int th, float k, float ox, float oy, uint32_t* batches_out = nullptr)
{
	SListBuilder b;
	std::vector<SExpect> want;
	Scene(b, want);
	S2DGroupXf xf[32];
	GroupXf(xf);
	SFonts fonts;
	STextures tex;
	std::vector<S2DVertex> v(4096);
	std::vector<S2DBatch> bt(256);
	uint32_t done = 0;
	const S2DList list = b.List();
	const uint32_t nb = Draw2DExpand(list, (uint32_t)tw, (uint32_t)th, kMask, xf, &fonts, &v[0], (uint32_t)v.size(), &bt[0],
	                                 (uint32_t)bt.size(), &done);
	eq(done, list.count, std::string(name) + ": every command handled");
	if (batches_out) *batches_out = nb;
	SPicture got(tw, th), ref(tw, th);
	Raster(got, tex, &v[0], &bt[0], nb);
	int area[4] = { (int)ox, (int)oy, (int)(ox + kRecW * k), (int)(oy + kRecH * k) };
	Reference(ref, want, k, ox, oy, area);
	std::string first;
	const int n = Differ(got, ref, first);
	eq(n, 0, std::string(name) + ": pixels that differ from the reference" + first);
	Save(got, name);
	Save(ref, (std::string(name) + "_ref").c_str());
	// No batch reaches into the bars.
	for (uint32_t i = 0; i < nb; ++i)
		if (ox > 0 || oy > 0) {
			check(bt[i].has_scissor != 0, std::string(name) + ": batch with bars has a scissor");
			check(bt[i].scissor[0] >= area[0] && bt[i].scissor[1] >= area[1] && bt[i].scissor[2] <= area[2] &&
			      bt[i].scissor[3] <= area[3], std::string(name) + ": scissor inside the picture");
		}
}

// ---------------------------------------------------------------------------------------------
// Numbers
// ---------------------------------------------------------------------------------------------

static uint32_t Expand(const SListBuilder& b, uint32_t tw, uint32_t th, std::vector<S2DVertex>& v, std::vector<S2DBatch>& bt,
                       uint32_t* done = nullptr, const S2DGroupXf* xf = nullptr, uint32_t mask = 0xFFFFFFFFu)
{
	SFonts fonts;
	v.assign(8192, S2DVertex());
	bt.assign(256, S2DBatch());
	uint32_t d = 0;
	uint32_t n = Draw2DExpand(b.List(), tw, th, mask, xf, &fonts, &v[0], (uint32_t)v.size(), &bt[0], (uint32_t)bt.size(), &d);
	if (done) *done = d;
	return n;
}

static void TestBatches()
{
	SListBuilder b;
	std::vector<SExpect> want;
	Scene(b, want);
	S2DGroupXf xf[32];
	GroupXf(xf);
	std::vector<S2DVertex> v;
	std::vector<S2DBatch> bt;
	const uint32_t nb = Expand(b, kRecW, kRecH, v, bt, nullptr, xf, kMask);
	// Command 0; texts 2, 3, 4 in one batch; 6; 7; 8 (scissor); 9; 10; 11.
	eq(nb, 8, "batches of the scene");
	const uint8_t blender[8] = { 0, 3, 0, 4, 0, 0, 0, 0 };
	const uint32_t texture[8] = { kTexPlain, kTexFont, 0, 0, kTexPlain, kTexRot, kTexPlain, 0 };
	// Vertices: quad 6; texts 3 + 2 + 2 glyphs = 7 x 6; triangles 6; lines 2 x 6; quad 6; rotated 6; quad 6; quad 6.
	const uint32_t count[8] = { 6, 42, 6, 12, 6, 6, 6, 6 };
	uint32_t at = 0;
	for (uint32_t i = 0; i < nb && i < 8; ++i) {
		const std::string w = "batch " + std::to_string(i);
		eq(bt[i].blender, blender[i], w + " blender");
		eq(bt[i].texture, texture[i], w + " texture");
		eq(bt[i].vertex_count, count[i], w + " vertices");
		eq(bt[i].first_vertex, at, w + " first vertex");
		eq(bt[i].has_scissor, i == 4 ? 1 : 0, w + " scissor flag");
		at += bt[i].vertex_count;
	}
	eq(bt[4].scissor[0], 110, "scissor left"); eq(bt[4].scissor[1], 20, "scissor top");
	eq(bt[4].scissor[2], 130, "scissor right"); eq(bt[4].scissor[3], 40, "scissor bottom");

	// Text: the first glyph A of command 2 covers u 8/64 .. 13/64, v 0 .. 10/32, x 50 .. 55, y 40 .. 50.
	float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, u0 = 1e9f, u1 = -1e9f, v0 = 1e9f, v1 = -1e9f;
	for (int k = 0; k < 6; ++k) {
		const S2DVertex& p = v[bt[1].first_vertex + k];
		x0 = std::min(x0, p.x); x1 = std::max(x1, p.x); y0 = std::min(y0, p.y); y1 = std::max(y1, p.y);
		u0 = std::min(u0, p.u); u1 = std::max(u1, p.u); v0 = std::min(v0, p.v); v1 = std::max(v1, p.v);
		eq(p.colour, 0xFF00FF00, "glyph colour");
	}
	near(x0, 50, "glyph x0"); near(x1, 55, "glyph x1"); near(y0, 40, "glyph y0"); near(y1, 50, "glyph y1");
	near(u0, 8.0 / 64, "glyph u0"); near(u1, 13.0 / 64, "glyph u1"); near(v0, 0, "glyph v0"); near(v1, 10.0 / 32, "glyph v1");
	// Each corner keeps its texture coordinate: the left top corner has (u0, v0).
	for (int k = 0; k < 6; ++k) {
		const S2DVertex& p = v[bt[1].first_vertex + k];
		near(p.u, p.x == 50 ? 8.0 / 64 : 13.0 / 64, "glyph u at its corner");
		near(p.v, p.y == 40 ? 0 : 10.0 / 32, "glyph v at its corner");
	}
	// Rotated quad: corners in fan order (0, 1, 2), (0, 2, 3) with their own texture coordinates.
	const S2DVertex* r = &v[bt[5].first_vertex];
	near(r[0].x, 60, "fan 0"); near(r[1].x, 80, "fan 1"); near(r[2].y, 25, "fan 2");
	near(r[3].x, 60, "fan 0 again"); near(r[5].x, 60, "fan 3"); near(r[5].y, 25, "fan 3 y"); near(r[5].u, 1, "fan 3 u");
	near(r[5].v, 1, "fan 3 v"); near(r[1].v, 0, "fan 1 v");
	// 2x: everything doubled, the text glyph too.
	std::vector<S2DVertex> v2;
	std::vector<S2DBatch> b2;
	eq(Expand(b, 2 * kRecW, 2 * kRecH, v2, b2, nullptr, xf, kMask), 8, "batches at 2x");
	for (uint32_t i = 0; i < at; ++i) {
		check(v2[i].x == 2 * v[i].x && v2[i].y == 2 * v[i].y, "2x position of vertex " + std::to_string(i));
		check(v2[i].u == v[i].u && v2[i].v == v[i].v && v2[i].colour == v[i].colour, "2x uv and colour " + std::to_string(i));
	}
	eq(b2[4].scissor[2], 260, "2x scissor right");
}

// Joins need the same scissor; centre alignment at scale 2 moves by floor(width x 0.5) x scale.
static void TestJoinAndCentre()
{
	SListBuilder b;
	b.Quad(1, B2D_DEFAULT, kTexPlain, 0xFFFFFFFF, 0, 0, 10, 10);
	b.Quad(1, B2D_DEFAULT, kTexPlain, 0xFFFFFFFF, 0, 0, 10, 10);
	b.cmd.back().has_scissor = 1; b.cmd.back().scissor[2] = 5; b.cmd.back().scissor[3] = 5;
	b.Quad(1, B2D_DEFAULT, kTexPlain, 0xFFFFFFFF, 0, 0, 10, 10);
	b.cmd.back().has_scissor = 1; b.cmd.back().scissor[2] = 6; b.cmd.back().scissor[3] = 5;
	b.Quad(1, B2D_DEFAULT, kTexPlain, 0xFFFFFFFF, 20, 0, 30, 10);
	b.cmd.back().has_scissor = 1; b.cmd.back().scissor[2] = 6; b.cmd.back().scissor[3] = 5;
	std::vector<S2DVertex> v;
	std::vector<S2DBatch> bt;
	eq(Expand(b, kRecW, kRecH, v, bt), 3, "no scissor, scissor 5, scissor 6 twice: three batches");
	eq(bt[2].vertex_count, 12, "the same scissor joins");
	SListBuilder t;
	t.Text(1, kFont, kTexFont, 0xFFFFFFFF, 80, 0, 10, 2, 2, "AB");
	eq(Expand(t, kRecW, kRecH, v, bt), 1, "centred text at scale 2");
	float x0 = 1e9f;
	for (int k = 0; k < 6; ++k) x0 = std::min(x0, v[k].x);
	near(x0, 66, "centred at scale 2: 80 - floor(7.5) x 2");
}

static void TestVertexColours()
{
	SListBuilder b;
	b.Add(PRIM_TRIANGLES, 1, B2D_DEFAULT, 0, 0xFF000000).flags = F2D_VERTEX_COLOURS;
	b.V(0, 0, 0.25f, 0.5f, 0xFF0000FF); b.V(10, 0, 0, 0, 0xFF00FF00); b.V(0, 10, 0, 0, 0x80FF0000);
	b.Add(PRIM_LINES, 1, B2D_DEFAULT, 0, 0xFF000000).flags = F2D_VERTEX_COLOURS;
	b.V(0, 50, 0, 0, 0xFF111111); b.V(30, 50, 0, 0, 0xFF222222);
	b.V(5, 5, 0, 0, 0xFF333333); b.V(5, 5, 0, 0, 0xFF444444);	// length 0: not drawn
	std::vector<S2DVertex> v;
	std::vector<S2DBatch> bt;
	eq(Expand(b, kRecW, kRecH, v, bt), 1, "triangles and lines of one state share a batch");
	eq(bt[0].vertex_count, 3 + 6, "three triangle vertices, one line quad");
	eq(v[0].colour, 0xFF0000FF, "vertex colour 0"); eq(v[1].colour, 0xFF00FF00, "vertex colour 1");
	eq(v[2].colour, 0x80FF0000, "vertex colour 2");
	near(v[0].u, 0.25, "triangle u"); near(v[0].v, 0.5, "triangle v");
	int start = 0, end = 0;
	for (int k = 3; k < 9; ++k) {
		if (v[k].colour == 0xFF111111) { ++start; near(v[k].x, 0, "line start x"); }
		if (v[k].colour == 0xFF222222) { ++end; near(v[k].x, 30, "line end x"); }
		check(v[k].y == 49.5f || v[k].y == 50.5f, "line half width");
	}
	eq(start, 3, "line start corners in two triangles"); eq(end, 3, "line end corners in two triangles");
	// A diagonal line keeps its width perpendicular to it.
	SListBuilder d;
	d.Add(PRIM_LINES, 1, B2D_DEFAULT, 0, 0xFFFFFFFF);
	d.V(0, 0, 0, 0, 0xFFFFFFFF); d.V(30, 40, 0, 0, 0xFFFFFFFF);
	eq(Expand(d, kRecW, kRecH, v, bt), 1, "diagonal line");
	double area = 0;
	for (int k = 0; k < 6; k += 3)
		area += fabs((double)(v[k + 1].x - v[k].x) * (v[k + 2].y - v[k].y) - (double)(v[k + 1].y - v[k].y) * (v[k + 2].x - v[k].x)) / 2;
	near(area, 50, "diagonal line: length 50 x width 1", 1e-3);
	// Whatever way a line runs, its triangles go round clockwise (y points down), as every rectangle. The player draws the list
	// without culling since 2026-12-18, so this keeps the order only.
	static const float ways[8][2] = { { 30, 0 }, { -30, 0 }, { 0, 30 }, { 0, -30 }, { 30, 40 }, { -30, 40 }, { -30, -40 }, { 30, -40 } };
	for (int w = 0; w < 8; ++w) {
		SListBuilder l;
		l.Add(PRIM_LINES, 1, B2D_WIRE, 0, 0xFFFFFFFF);
		l.V(50, 50, 0, 0, 0xFFFFFFFF); l.V(50 + ways[w][0], 50 + ways[w][1], 0, 0, 0xFFFFFFFF);
		eq(Expand(l, kRecW, kRecH, v, bt), 1, "line of one way");
		for (int k = 0; k < 6; k += 3)
			check((v[k + 1].x - v[k].x) * (v[k + 2].y - v[k].y) - (v[k + 1].y - v[k].y) * (v[k + 2].x - v[k].x) > 0, "a line faces the viewer");
	}
}

static void TestSplit()
{
	SListBuilder b;
	std::vector<SExpect> want;
	Scene(b, want);
	S2DGroupXf xf[32];
	GroupXf(xf);
	SFonts fonts;
	STextures tex;
	const S2DList list = b.List();
	std::vector<S2DVertex> v(4096);
	std::vector<S2DBatch> bt(256);
	const uint32_t nb = Draw2DExpand(list, 2 * kRecW, 2 * kRecH, kMask, xf, &fonts, &v[0], 4096, &bt[0], 256, nullptr);
	SPicture whole(2 * kRecW, 2 * kRecH);
	Raster(whole, tex, &v[0], &bt[0], nb);
	// Small buffers: from the largest command of the scene (text 2, three glyphs, 18 vertices) up, two batches per
	// call; the picture is the same.
	for (uint32_t cap_v = 18; cap_v <= 48; cap_v += 6) {
		SPicture parts(2 * kRecW, 2 * kRecH);
		uint32_t at = 0, calls = 0;
		while (at < list.count && calls < 1000) {
			S2DList sub = list;
			sub.cmd = list.cmd + at;
			sub.count = list.count - at;
			uint32_t done = 0;
			const uint32_t n = Draw2DExpand(sub, 2 * kRecW, 2 * kRecH, kMask, xf, &fonts, &v[0], cap_v, &bt[0], 2, &done);
			for (uint32_t i = 0; i < n; ++i)
				check(bt[i].first_vertex + bt[i].vertex_count <= cap_v, "batch inside the small buffer");
			Raster(parts, tex, &v[0], &bt[0], n);
			check(done > 0, "progress with room for the largest command (cap " + std::to_string(cap_v) + ")");
			if (!done)
				break;
			at += done;
			++calls;
		}
		check(calls > 1, "small buffers need several calls");
		std::string first;
		eq(Differ(parts, whole, first), 0, "split calls with " + std::to_string(cap_v) + " vertices give the same picture" + first);
	}
	// Below the largest command a call stops in front of it and says so.
	{
		S2DList sub = list;
		sub.cmd = list.cmd + 2;
		sub.count = 1;
		uint32_t done = 99;
		eq(Draw2DExpand(sub, kRecW, kRecH, kMask, xf, &fonts, &v[0], 17, &bt[0], 2, &done), 0, "text of 18 vertices in 17");
		eq(done, 0, "nothing done");
	}
	// Room for nothing: no batch, no command.
	uint32_t done = 99;
	eq(Draw2DExpand(list, kRecW, kRecH, kMask, xf, &fonts, &v[0], 0, &bt[0], 0, &done), 0, "no room");
	eq(done, 0, "no room: nothing done");
	// Buffers NULL with capacity 0 are allowed.
	eq(Draw2DExpand(list, kRecW, kRecH, kMask, xf, &fonts, nullptr, 0, nullptr, 0, &done), 0, "NULL buffers");
}

static void TestHostile()
{
	std::vector<S2DVertex> v;
	std::vector<S2DBatch> bt;
	uint32_t done = 0;
	{
		SListBuilder b;
		b.Quad(1, 0, 0, 0xFFFFFFFF, 0, 0, 10, 10);
		b.cmd.back().first_vertex = 1000;	// past the list
		b.Quad(40, 0, 0, 0xFFFFFFFF, 0, 0, 10, 10);		// group above 31
		b.Quad(1, 0, 0, 0xFFFFFFFF, 0, 0, Nan(), 10);		// not finite
		b.Quad(1, 0, 0, 0xFFFFFFFF, 0, 0, Inf(), 10);
		b.Add(PRIM_TRIANGLES, 1, 0, 0, 0xFFFFFFFF);
		b.V(0, 0, 0, 0, 0); b.V(1, 0, 0, 0, 0);			// not a multiple of 3: the whole triangle is there or nothing
		b.Add(9, 1, 0, 0, 0xFFFFFFFF);					// unknown primitive
		b.V(0, 0, 0, 0, 0);
		b.Add(PRIM_QUAD, 1, 0, 0, 0xFFFFFFFF);			// a quad with 1 vertex
		b.V(0, 0, 0, 0, 0);
		b.Text(1, kFont, kTexFont, 0xFFFFFFFF, 0, 0, Nan(), 1, 0, "A");
		b.Text(1, kFont, kTexFont, 0xFFFFFFFF, 0, 0, 10, 1, 7, "A");	// unknown alignment: left
		b.Text(1, kFont, kTexFont, 0xFFFFFFFF, 0, 0, 10, 1, 0, "\xC8\xC8");	// codes above the table's count
		b.Quad(1, 0, 0, 0xFFFFFFFF, 0, 0, 3e9f, 10);		// beyond any picture: dropped, not wrapped
		b.Quad(1, 9, 0, 0xFFFFFFFF, 0, 0, 10, 10);			// blender 9: plays as 0
		b.Quad(1, 0, 0, 0xFFFFFFFF, 0, 0, 10, 10);
		b.cmd.back().has_scissor = 1;
		b.cmd.back().scissor[0] = 20; b.cmd.back().scissor[2] = 10; b.cmd.back().scissor[3] = 50;	// empty scissor
		const uint32_t nb = Expand(b, kRecW, kRecH, v, bt, &done);
		eq(done, b.cmd.size(), "hostile: every command handled");
		uint32_t total = 0;
		for (uint32_t i = 0; i < nb; ++i) {
			total += bt[i].vertex_count;
			check(bt[i].blender <= 5, "hostile: blender in range");
			check(bt[i].vertex_count % 3 == 0, "hostile: whole triangles");
		}
		// Drawn: the text with an unknown alignment (6) and the quad with blender 9 (6).
		eq(total, 12, "hostile: only the sound commands are drawn");
		for (uint32_t i = 0; i < total; ++i)
			check(fabsf(v[i].x) < 1e6f && fabsf(v[i].y) < 1e6f && v[i].x == v[i].x, "hostile: finite output");
	}
	{
		SListBuilder b;
		b.Quad(1, 0, 0, 0xFFFFFFFF, 0, 0, 10, 10);
		S2DList l = b.List();
		SFonts fonts;
		v.assign(64, S2DVertex()); bt.assign(4, S2DBatch());
		l.width = 0;
		eq(Draw2DExpand(l, 100, 100, ~0u, nullptr, &fonts, &v[0], 64, &bt[0], 4, &done), 0, "recorded width 0");
		l.width = kRecW;
		eq(Draw2DExpand(l, 0, 100, ~0u, nullptr, &fonts, &v[0], 64, &bt[0], 4, &done), 0, "target width 0");
		l.vtx = nullptr;
		eq(Draw2DExpand(l, 100, 100, ~0u, nullptr, &fonts, &v[0], 64, &bt[0], 4, &done), 0, "no vertices");
		l = b.List();
		l.cmd = nullptr;
		eq(Draw2DExpand(l, 100, 100, ~0u, nullptr, &fonts, &v[0], 64, &bt[0], 4, &done), 0, "no commands");
		l = b.List();
		eq(Draw2DExpand(l, kRecW, kRecH, ~0u, nullptr, nullptr, &v[0], 64, &bt[0], 4, &done), 1, "no fonts: quads still drawn");
		S2DGroupXf xf[32];
		GroupXf(xf);
		xf[1].scale = Nan();
		eq(Draw2DExpand(l, kRecW, kRecH, ~0u, xf, &fonts, &v[0], 64, &bt[0], 4, &done), 0, "group transform not finite");
		xf[1].scale = 0;
		eq(Draw2DExpand(l, kRecW, kRecH, ~0u, xf, &fonts, &v[0], 64, &bt[0], 4, &done), 0, "group scale 0");
		xf[1].scale = 1; xf[1].dx = Inf();
		eq(Draw2DExpand(l, kRecW, kRecH, ~0u, xf, &fonts, &v[0], 64, &bt[0], 4, &done), 0, "group shift not finite");
		eq(done, 1, "skipped commands count as done");
	}
	{
		// A font table that lies: a texture of size 0, a glyph count above 256, a line height that is not finite.
		struct SBad : public I2DFonts
		{
			float t[kFontTableFloats];
			virtual const float* Font(uint32_t) const { return t; }
		} bad;
		memset(bad.t, 0, sizeof(bad.t));
		bad.t[kFontTexWidth] = 0; bad.t[kFontTexHeight] = 32; bad.t[kFontLineHeight] = 10; bad.t[kFontIntervalX] = 1;
		bad.t[kFontCount] = 1000;
		bad.t[kFontTableHead + 3 * 'A' + 2] = 5;
		SListBuilder b;
		b.Text(1, 1, 1, 0xFFFFFFFF, 0, 0, 10, 1, 0, "AAA");
		v.assign(64, S2DVertex()); bt.assign(4, S2DBatch());
		eq(Draw2DExpand(b.List(), kRecW, kRecH, ~0u, nullptr, &bad, &v[0], 64, &bt[0], 4, &done), 0, "font texture width 0");
		bad.t[kFontTexWidth] = 64;
		eq(Draw2DExpand(b.List(), kRecW, kRecH, ~0u, nullptr, &bad, &v[0], 64, &bt[0], 4, &done), 1, "count above 256 is cut to 256");
		bad.t[kFontLineHeight] = Nan();
		eq(Draw2DExpand(b.List(), kRecW, kRecH, ~0u, nullptr, &bad, &v[0], 64, &bt[0], 4, &done), 0, "line height not finite");
		bad.t[kFontLineHeight] = 10;
		bad.t[kFontTableHead + 3 * 'A' + 2] = Inf();
		eq(Draw2DExpand(b.List(), kRecW, kRecH, ~0u, nullptr, &bad, &v[0], 64, &bt[0], 4, &done), 0, "glyph width not finite");
	}
}

// The place of a group at another scale (K.4): its left edge, the middle or the right edge of the picture stays.
static void TestPlace()
{
	struct SCase { float x0, y0, x1, y1, scale, x, y, l, t, r, b; const char* what; };
	const SCase cases[] = {		// the picture is 160 x 120; a move of 1080 / 120 = 9 is one recorded pixel
		{ 4, 6, 44, 26, 2, 0, 0, 4, 6, 84, 46, "left top" },
		{ 110, 6, 150, 26, 2, 0, 0, 60, 6, 140, 46, "right top" },
		{ 110, 90, 150, 110, 0.5f, 0, 0, 135, 105, 155, 115, "right bottom" },
		{ 60, 90, 102, 110, 2, 0, 0, 40, 60, 124, 100, "middle bottom" },
		{ 70, 50, 102, 80, 2, 0, 0, 60, 40, 124, 100, "middle" },
		{ 4, 6, 44, 26, 2, 90, -18, 14, 4, 94, 44, "moved" },
		{ 4, 6, 44, 26, 1, 90, 9, 14, 7, 54, 27, "moved alone" },
		{ 4, 6, 44, 26, 0, 0, 0, 4, 6, 44, 26, "scale 0 is 1" } };
	std::vector<S2DVertex> v(64);
	S2DBatch bt[4];
	SFonts fonts;
	for (const SCase& c : cases) {
		SListBuilder b;
		b.Quad(12, B2D_DEFAULT, 0, 0xFFFFFFFF, 0, 0, 160, 120);		// another group does not count
		b.Quad(11, B2D_DEFAULT, 0, 0xFFFFFFFF, c.x0, c.y0, c.x0 + 10, c.y0 + 10);
		b.Quad(11, B2D_DEFAULT, 0, 0xFFFFFFFF, c.x1 - 10, c.y1 - 10, c.x1, c.y1);
		S2DGroupXf xf[32];
		GroupXf(xf);
		Draw2DGroupPlace(b.List(), 11, c.scale, c.x, c.y, &fonts, &v[0], 8, bt, 1, xf[11]);		// room for one command only
		const uint32_t n = Draw2DExpand(b.List(), kRecW, kRecH, 1u << 11, xf, &fonts, &v[0], 64, bt, 4, nullptr);
		const bool two = n && bt[n - 1].first_vertex + bt[n - 1].vertex_count == 12;
		check(two && fabsf(v[0].x - c.l) < 0.01f && fabsf(v[0].y - c.t) < 0.01f && fabsf(v[8].x - c.r) < 0.01f && fabsf(v[8].y - c.b) < 0.01f,
		      std::string("place: ") + c.what + ": " + std::to_string(v[0].x) + " " + std::to_string(v[0].y) + " " + std::to_string(v[8].x) + " " + std::to_string(v[8].y));
	}
	// Digits of another width, a line more: the same transform wherever the group stands.
	for (int k = 0; k < 9; ++k) {
		const float x0 = k % 3 == 0 ? 4.f : k % 3 == 1 ? 60.f : 110.f, y0 = k / 3 == 0 ? 6.f : k / 3 == 1 ? 50.f : 90.f;
		S2DGroupXf xf[4];
		for (int i = 0; i < 4; ++i) {
			SListBuilder b;
			b.Quad(11, B2D_DEFAULT, 0, 0xFFFFFFFF, x0, y0, x0 + (i & 1 ? 45.f : 11.f), y0 + (i & 2 ? 28.f : 9.f));
			Draw2DGroupPlace(b.List(), 11, 2, 0, 0, &fonts, &v[0], 64, bt, 4, xf[i]);
			check(!memcmp(&xf[i], &xf[0], sizeof(xf[0])), "place: width or height moves the group at " + std::to_string(k));
		}
	}
	// A list without the group, values that are not finite: usable numbers.
	SListBuilder none;
	none.Quad(12, B2D_DEFAULT, 0, 0xFFFFFFFF, 0, 0, 10, 10);
	S2DGroupXf xf;
	Draw2DGroupPlace(none.List(), 11, 2, Nan(), Inf(), &fonts, &v[0], 64, bt, 4, xf);
	check(xf.scale == 2 && xf.dx == 0 && xf.dy == 0, "place: no such group");
	Draw2DGroupPlace(none.List(), 11, Nan(), 0, 0, &fonts, &v[0], 64, bt, 4, xf);
	check(xf.scale == 1, "place: scale not finite");
}

// The names that the recorder left out (F.9): FillNames, and the text that I2DFonts::Shown gives is the one laid out.
static void TestShownNames()
{
	char out[64];
	auto fill = [&](const char* text, const char* user, const char* pc, size_t cap) {
		memset(out, '#', sizeof(out));
		const size_t n = FillNames(text, user, pc, out, cap);
		return std::string(out, n) + (n < cap && out[n] == 0 ? "" : "<no end>");
	};
	check(fill("%user%_quicksave", "marek", "HOME", 64) == "marek_quicksave", "names: a save of the account");
	check(fill("%pc%/%user% %user%", "marek", "HOME", 64) == "HOME/marek marek", "names: both, one twice");
	check(fill("%user%_a", "", "HOME", 64) == "%user%_a" && fill("%user% %pc%", nullptr, nullptr, 64) == "%user% %pc%",
	      "names: none to fill in");
	check(fill("%use %user %pc", "marek", "HOME", 64) == "%use %user %pc", "names: no whole token");
	check(fill("%%user%%", "marek", "HOME", 64) == "%marek%", "names: between signs");
	check(fill("%user%_x", "marek", "HOME", 6) == "marek", "names: cut behind the name");
	check(fill("ab%user%", "marek", "HOME", 5) == "abma", "names: cut within the name");
	eq(FillNames("abc", "marek", "HOME", out, 0), 0, "names: no room");

	struct SNames : public SFonts
	{
		virtual const char* Shown(const S2DCmd& cmd, char* work, size_t cap) const
		{
			FillNames(cmd.text, "AB", "BA", work, cap);
			return work;
		}
	} names;
	SFonts plain;
	SListBuilder b;
	b.Text(1, kFont, kTexFont, 0xFFFFFFFF, 100, 20, 10, 1, 1, "%user%");		// right aligned
	std::vector<S2DVertex> v(64);
	S2DBatch bt[4];
	eq(Draw2DExpand(b.List(), kRecW, kRecH, ~0u, nullptr, &plain, &v[0], 64, bt, 4, nullptr), 0, "names: as recorded, no glyph of the font");
	const uint32_t n = Draw2DExpand(b.List(), kRecW, kRecH, ~0u, nullptr, &names, &v[0], 64, bt, 4, nullptr);
	const uint32_t count = n ? bt[n - 1].first_vertex + bt[n - 1].vertex_count : 0;
	float lo = 1e9f, hi = -1e9f;
	for (uint32_t i = 0; i < count; ++i) {
		lo = fminf(lo, v[i].x);
		hi = fmaxf(hi, v[i].x);
	}
	// A 5 and B 7 texels at interval 1.25: 15 wide, so from 85; B begins at 85 + 6.25 and ends 7 further.
	check(n == 1 && count == 12 && fabsf(lo - 85) < 0.01f && fabsf(hi - 98.25f) < 0.01f, "names: the filled text, right aligned: " +
	      std::to_string(count) + " vertices from " + std::to_string(lo) + " to " + std::to_string(hi));
}

static void TestFontTable()
{
	SFontGlyph g[130];
	memset(g, 0, sizeof(g));
	g['A'].u0 = 8; g['A'].v0 = 2; g['A'].w = 5;
	g[129].u0 = 100; g[129].v0 = 200; g[129].w = 9;
	SDictFont f;
	f.font = 7; f.texture = 2; f.texture_width = 256; f.texture_height = 128; f.line_height = 14.5f;
	f.interval_x = 1.1f; f.interval_y = 0.9f; f.count = 130; f.items = g;
	uint8_t buf[2048];
	const size_t n = Encode(f, buf, sizeof(buf));
	check(n > 0, "font encodes");
	SDictFontView view;
	check(Decode(buf, n, view), "font decodes");
	float t[kFontTableFloats];
	check(FontTable(view, t), "font table");
	near(t[kFontTexWidth], 256, "table width"); near(t[kFontTexHeight], 128, "table height");
	near(t[kFontLineHeight], 14.5, "table line height"); near(t[kFontIntervalX], 1.1f, "table interval");
	near(t[kFontCount], 130, "table count");
	near(t[kFontTableHead + 3 * 'A'], 8, "A u0"); near(t[kFontTableHead + 3 * 'A' + 1], 2, "A v0");
	near(t[kFontTableHead + 3 * 'A' + 2], 5, "A w"); near(t[kFontTableHead + 3 * 129 + 2], 9, "129 w");
	near(t[kFontTableHead + 3 * 200 + 2], 0, "past the count: 0");
	SDictFontView empty = view;
	empty.texture_width = 0;
	check(!FontTable(empty, t), "no texture size: refused");
	near(t[kFontCount], 0, "refused table is zero");
	check(!FontUsable(t), "refused table is not usable");
	t[kFontCount] = 256.f;
	check(!FontUsable(t), "no line height");
	t[kFontLineHeight] = 18.f;
	check(FontUsable(t), "usable");
}

// The keep list of the device part (C2DKeep): 256 pairs, 64 MiB of .dds files, 8 videos apart from the bytes, the pair
// used longest ago first, never one of the frame being drawn, nothing dropped when the frame's own pairs leave no room.
static void TestKeep()
{
	const uint32_t MiB = 1u << 20;
	uint32_t dropped[C2DKeep::kKeepPairs], n = 0;
	static C2DKeep k;
	k.Clear();
	// The game's largest videos are 171.98 and 114.51 MiB (gamedata.db6): a video counts no bytes.
	for (uint32_t i = 0; i < 8; ++i)
		check(k.Keep(100 + i, 2, true, true, 172 * MiB, 1 + i, dropped, &n) >= 0 && n == 0, "video " + std::to_string(i) + " kept");
	eq(k.Videos(), 8, "eight videos");
	eq(k.Bytes(), 0, "videos count no bytes");
	const int32_t first = k.Find(100, 2, 9);
	check(first >= 0, "video found");
	eq(k.Slot(first).exists, 1, "a video is drawn");
	// Video 101 was used in frame 2 and is now the oldest (100 was found again in frame 9).
	int32_t s = k.Keep(108, 2, true, true, 115 * MiB, 10, dropped, &n);
	check(s >= 0, "ninth video kept");
	eq(n, 1, "one video dropped");
	check(s >= 0 && uint32_t(s) == dropped[0] && k.Slot(s).texture == 108, "the lowest free slot: the dropped one");
	eqi(k.Find(101, 2, 10), -1, "the oldest video went");
	check(k.Find(100, 2, 10) >= 0, "the video used again stays");
	eq(k.Videos(), 8, "still eight videos");
	// Nine videos in one frame: the ninth is left out, nothing dropped.
	k.Clear();
	for (uint32_t i = 0; i < 8; ++i)
		k.Keep(200 + i, 2, true, true, 1 * MiB, 5, dropped, &n);
	eqi(k.Keep(208, 2, true, true, 1 * MiB, 5, dropped, &n), -1, "ninth video of one frame left out");
	eq(n, 0, "nothing dropped for it");
	eq(k.Pairs(), 8, "eight pairs");
	// A video that is not found is a missing texture, not a video.
	check(k.Keep(209, 2, false, true, 0, 5, dropped, &n) >= 0, "missing video kept as missing");
	eq(k.Videos(), 8, "a missing video counts no video");

	// .dds bytes: the oldest pair whose leaving gives bytes goes; an older video stays.
	k.Clear();
	k.Keep(1, 2, true, true, 50 * MiB, 1, dropped, &n);
	k.Keep(2, 0, true, false, 30 * MiB, 2, dropped, &n);
	k.Keep(3, 0, false, false, 0, 2, dropped, &n);
	k.Keep(4, 0, true, false, 30 * MiB, 3, dropped, &n);
	eq(k.Bytes(), 60 * MiB, "60 MiB kept");
	s = k.Keep(5, 0, true, false, 30 * MiB, 4, dropped, &n);
	check(s >= 0, "third .dds kept");
	eq(n, 1, "one pair dropped for bytes");
	check(k.Find(1, 2, 4) >= 0, "the older video stays");
	check(k.Find(3, 0, 4) >= 0, "the older missing texture stays");
	eqi(k.Find(2, 0, 4), -1, "the oldest .dds went");
	eq(k.Bytes(), 60 * MiB, "60 MiB kept after");
	// The frame's own pairs fill the limit: nothing older is dropped for a pair that cannot fit (E2).
	check(k.Keep(6, 0, true, false, 34 * MiB, 5, dropped, &n) >= 0, "34 MiB in frame 5");
	eq(n, 1, "frame 5 drops one");
	check(k.Keep(7, 0, true, false, 30 * MiB, 5, dropped, &n) >= 0, "30 MiB in frame 5");
	eq(k.Bytes(), 64 * MiB, "frame 5 fills 64 MiB");
	const uint32_t pairs = k.Pairs();
	eqi(k.Keep(8, 0, true, false, 1, 5, dropped, &n), -1, "no room in frame 5");
	eq(n, 0, "nothing dropped for it");
	eq(k.Pairs(), pairs, "every older pair stays");
	check(k.Find(1, 2, 5) >= 0 && k.Find(3, 0, 5) >= 0, "older pairs still kept");
	// The same with an older .dds that would give bytes, but not enough: it stays.
	{
		C2DKeep q;
		q.Keep(1, 0, true, false, 4 * MiB, 4, dropped, &n);
		q.Keep(2, 0, true, false, 60 * MiB, 5, dropped, &n);
		eqi(q.Keep(3, 0, true, false, 5 * MiB, 5, dropped, &n), -1, "60 + 5 MiB of one frame");
		eq(n, 0, "the older 4 MiB are not dropped for it");
		check(q.Find(1, 0, 5) >= 0, "the older .dds stays");
		eq(q.Bytes(), 64 * MiB, "64 MiB kept");
	}
	// A .dds above the limit is remembered, never drawn, and costs nothing.
	s = k.Keep(9, 0, true, false, 64 * MiB + 1, 6, dropped, &n);
	check(s >= 0, "too big remembered");
	eq(n, 0, "nothing dropped for a pair too big");
	check(s >= 0 && k.Slot(s).too_big == 1 && k.Slot(s).exists == 0 && k.Slot(s).bytes == 0, "too big: not drawn, no bytes");
	eqi(k.Find(9, 0, 7), s, "too big found again without a lookup");
	eqi(k.Find(9, 1, 7), -1, "another blender is another pair");
	check(k.Keep(10, 0, true, false, 64 * MiB, 7, dropped, &n) >= 0, "exactly 64 MiB fits");
	eq(k.Bytes(), 64 * MiB, "64 MiB");

	// 256 pairs: the oldest goes, of any kind; a frame that uses all 256 leaves the next out.
	k.Clear();
	for (uint32_t i = 0; i < 256; ++i)
		k.Keep(1000 + i, 0, false, false, 0, 1 + i, dropped, &n);
	eq(k.Pairs(), 256, "256 pairs");
	s = k.Keep(2000, 0, false, false, 0, 300, dropped, &n);
	check(s >= 0 && n == 1, "pair 257 drops one");
	eqi(k.Find(1000, 0, 300), -1, "the oldest pair went");
	k.Clear();
	for (uint32_t i = 0; i < 256; ++i)
		k.Keep(1000 + i, 0, false, false, 0, 7, dropped, &n);
	eqi(k.Keep(2000, 0, false, false, 0, 7, dropped, &n), -1, "257 pairs in one frame");
	eq(n, 0, "nothing dropped");
	// The frame counter wraps: age is frame - used.
	k.Clear();
	k.Keep(1, 0, true, false, 40 * MiB, 0xFFFFFFFEu, dropped, &n);
	k.Keep(2, 0, true, false, 20 * MiB, 1, dropped, &n);
	check(k.Keep(3, 0, true, false, 20 * MiB, 3, dropped, &n) >= 0 && n == 1, "after the wrap one goes");
	eqi(k.Find(1, 0, 3), -1, "the pair of before the wrap is the oldest");
	check(k.Find(2, 0, 3) >= 0, "the pair of after the wrap stays");
}

static void TestIntermediateSurface()
{
	SListBuilder source;
	source.Quad(10, B2D_CURSOR, 4, 0xFFFFFFFFu, 2131.f, 809.f, 2291.f, 929.f);
	S2DList list = source.List();
	list.width = 2560; list.height = 1440;
	S2DVertex v[6]; S2DBatch b[1]; uint32_t done = 0;
	const uint32_t mask = 1u << 10;
	int32_t clip[4];
	check(!Draw2DPictureClip(list, 1280, 720, clip), "menu: no bars at the recorded aspect");
	check(Draw2DPictureClip(list, 1024, 768, clip) && clip[0] == 0 && clip[1] == 96 && clip[2] == 1024 && clip[3] == 672,
		"menu: letterbox ends before the first filtered pixel at y=672");
	check(Draw2DPictureClip(list, 1601, 720, clip) && clip[0] == 160 && clip[1] == 0 && clip[2] == 1440 && clip[3] == 720,
		"menu: odd pillarbox has the extra pixel at the right");
	uint32_t batches = Draw2DExpand(list, 2560, 1440, mask, nullptr, nullptr, v, 6, b, 1, &done);
	eq(batches, 1, "surface: recorded cursor expands");
	Draw2DToSurface(2560, 1440, 2048, 1440, v, b, batches);
	near(v[0].x, 1704.8, "surface: R1 narrowed postprocess cursor hotspot x", .0002);
	near(v[0].y, 809, "surface: R1 unchanged height cursor hotspot y");
	near(v[0].u, 0, "surface: cursor texture coordinate unchanged");
	eq(v[0].colour, 0xFFFFFFFFu, "surface: cursor colour unchanged");
	check(!b[0].has_scissor, "surface: no scissor added for same aspect recording");

	batches = Draw2DExpand(list, 1280, 720, mask, nullptr, nullptr, v, 6, b, 1, &done);
	S2DVertex before[6]; S2DBatch batch_before[1];
	memcpy(before, v, sizeof(v)); memcpy(batch_before, b, sizeof(b));
	Draw2DToSurface(1280, 720, 1280, 720, v, b, batches);
	check(!memcmp(v, before, sizeof(v)) && !memcmp(b, batch_before, sizeof(b)), "surface: identical target is a bitwise no-op");
	near(v[0].x, 1065.5, "surface: 720p fitted hotspot x"); near(v[0].y, 404.5, "surface: 720p fitted hotspot y");

	batches = Draw2DExpand(list, 1920, 1200, mask, nullptr, nullptr, v, 6, b, 1, &done);
	check(b[0].has_scissor, "surface: letterbox has a picture scissor");
	Draw2DToSurface(1920, 1200, 1024, 960, v, b, batches);
	near(v[0].x, 852.4, "surface: fitted letterbox hotspot x", .0002);
	near(v[0].y, 533.4, "surface: fitted letterbox hotspot y", .0002);
	eq(b[0].scissor[0], 0, "surface: letterbox left"); eq(b[0].scissor[1], 48, "surface: letterbox top");
	eq(b[0].scissor[2], 1024, "surface: letterbox right"); eq(b[0].scissor[3], 912, "surface: letterbox bottom");

	// An expanded narrow scissor can round down to nothing on a smaller surface; never issue a zero-area D3D scissor.
	source.cmd[0].has_scissor = 1;
	source.cmd[0].scissor[0] = 1; source.cmd[0].scissor[1] = 0;
	source.cmd[0].scissor[2] = 2; source.cmd[0].scissor[3] = 1440;
	batches = Draw2DExpand(list, 2560, 1440, mask, nullptr, nullptr, v, 6, b, 1, &done);
	eq(batches, 1, "surface: an expanded 1-pixel scissor is valid before rescaling");
	Draw2DToSurface(2560, 1440, 256, 1440, v, b, batches);
	eq(b[0].vertex_count, 0, "surface: collapsed scissor skips batch");
}

static void TestMenuInputScale()
{
	struct SMenuSource : I2DPlaySource
	{
		SFonts fonts;
		const float* Font(uint32_t id) const override { return fonts.Font(id); }
		const char* TextureName(uint32_t id) const override { return id == 1 ? "ui\\ui_mainmenu" : nullptr; }
	} source;
	SListBuilder b;
	const uint32_t white = 0xFFFFFFFFu;
	// This fresh R1 recording has a 2560x1440 header and an independent 2048x1440 menu PP surface.
	b.Quad(8, B2D_DEFAULT, 1, white, 0.f, 0.f, 2048.f, 1440.f, 0.f, 0.f, 1.f, .75f);
	b.Text(8, kFont, kTexFont, white, 1564.f, 797.75f, 32.f, .8f, 0, "A");
	b.cmd.back().has_scissor = 1;
	b.cmd.back().scissor[0] = 1000; b.cmd.back().scissor[1] = 700;
	b.cmd.back().scissor[2] = 2048; b.cmd.back().scissor[3] = 1000;
	b.Quad(10, B2D_CURSOR, 3, white, 2131.f, 809.f, 2291.f, 929.f);
	S2DList list = b.List(); list.width = 2560; list.height = 1440;
	S2DMenuScale menu = Draw2DMenuScale(list, source);
	near(menu.x, 1.25, "menu input: R1 width cap"); near(menu.y, 1, "menu input: unchanged height");
	S2DVertex v[18]; S2DBatch batch[3]; uint32_t done = 0;
	uint32_t batches = Draw2DExpand(list, 2560, 1440, ~0u, nullptr, &source, v, 18, batch, 3, &done, &menu);
	eq(batches, 3, "menu input: background, text and cursor batches");
	near(v[2].x, 2560, "menu input: background covers the device");
	near(v[6].x, 1955, "menu input: text anchor width corrected");
	near(v[6].y, 797, "menu input: text anchor keeps the live floor of recorded y");
	near(v[7].x - v[6].x, 5, "menu input: glyph width corrected");
	near(v[8].y - v[6].y, 32, "menu input: glyph height uses missing PP font y scale");
	eq(batch[1].scissor[0], 1250, "menu input: text clip left"); eq(batch[1].scissor[2], 2560, "menu input: text clip right");
	eq(batch[1].scissor[1], 700, "menu input: text clip top unchanged");
	near(v[12].x, 2131, "menu input: cursor x untouched"); near(v[12].y, 809, "menu input: cursor y untouched");
	Draw2DExpand(list, 1280, 960, ~0u, nullptr, &source, v, 18, batch, 3, &done, &menu);
	near(v[6].x, 977.5, "menu input: correct before letterbox fit"); near(v[6].y, 518.5, "menu input: fitted y and letterbox offset");
	near(v[12].x, 1065.5, "menu input: only normal fit affects cursor x"); near(v[12].y, 524.5, "menu input: only normal fit affects cursor y");
	eq(batch[0].scissor[1], 120, "menu input: picture top remains letterboxed"); eq(batch[0].scissor[3], 840, "menu input: picture bottom remains letterboxed");
	Draw2DExpand(list, 2560, 1440, ~0u, nullptr, &source, v, 18, batch, 3, &done);
	near(v[6].x, 1564, "menu input: old caller without a transform unchanged");
	near(v[8].y - v[6].y, 25.6, "menu input: old caller glyph height unchanged");

	// A stock background already sized to the device is identity, as in older takes and R2.
	b.vtx[1].x = 2560.f;
	menu = Draw2DMenuScale(list, source);
	near(menu.x, 1, "menu input: old take identity x"); near(menu.y, 1, "menu input: old take identity y");
	b.vtx[1].x = 1980.f;
	menu = Draw2DMenuScale(list, source);
	near(menu.x, 1, "menu input: unrelated short background refused");
	b.vtx[1].x = 2048.f;
	b.vtx[1].v = .74f;
	menu = Draw2DMenuScale(list, source);
	near(menu.x, 1, "menu input: partial atlas quad refused");
	b.vtx[1].v = .75f;
	b.vtx[0].x = 1.f;
	menu = Draw2DMenuScale(list, source);
	near(menu.x, 1, "menu input: non-origin background refused");
	b.vtx[0].x = 0.f;
	b.cmd[0].texture = 6;
	menu = Draw2DMenuScale(list, source);
	near(menu.x, 1, "menu input: unrelated texture refused");
	b.cmd[0].texture = 1;

	// A two-times (4 samples) PP surface with an independent width cap.
	list.width = 1280; list.height = 720;
	menu = Draw2DMenuScale(list, source);
	near(menu.x, .625, "menu input: supersampling width cap"); near(menu.y, .5, "menu input: supersampling height");
	// Its selection bar is outside the uncorrected device height but inside the recorded PP surface.
	b.Quad(8, B2D_DEFAULT, 1, white, 1198.f, 744.f, 1982.f, 880.875f, 7.f / 1024, 951.f / 1024, 399.f / 1024, 1.f);
	list = b.List(); list.width = 1280; list.height = 720;
	float lens[4];
	check(Draw2DMenuLens(list, ~0u, source, lens), "menu input: a supersampled selection bar remains available to the lens");
	near(lens[0], 1350, "menu input: lens remains in PP pixels"); near(lens[1], 785, "menu input: lens y remains in PP pixels");
}

static void TestMenuLens()
{
	// This is the stock bar and its surrounding colour-pass commands from the 2560x1440 tasanymain take.
	struct SMenuSource : I2DPlaySource
	{
		const float* Font(uint32_t) const override { return nullptr; }
		const char* TextureName(uint32_t id) const override
		{
			switch (id) {
			case 1: return "ui\\ui_mainmenu";
			case 2: return "ui\\ui_mm_main_back_crop";
			case 3: return "ui\\ui_mm_fire";
			case 4: return "ui\\ui_ani_cursor";
			case 5: return "ui\\ui_font_graff_22_1600";
			case 6: return "ui\\ui_options";
			default: return nullptr;
			}
		}
	} source;
	SListBuilder b;
	const uint32_t white = 0xFFFFFFFFu;
	b.Quad(8, B2D_MOVIE, 2, white, 370.f, 0.f, 2560.f, 750.f);
	b.Quad(8, B2D_DEFAULT, 1, white, 0.f, 0.f, 2560.f, 1440.f, 0.f, 0.f, 1.f, .75f);
	b.Quad(8, B2D_MOVIE, 3, white, 1312.f, 860.f, 1632.f, 1340.f);
	b.Text(8, 1, 5, 0xFF000000u, 1955.f, 797.75f, 32.f, 1.f, 0, "New game");
	const size_t bar_index = b.cmd.size();
	b.Quad(8, B2D_DEFAULT, 1, white, 1497.f, 744.f, 2477.f, 880.875f, 7.f / 1024, 951.f / 1024, 399.f / 1024, 1.f);
	b.Quad(8, B2D_DEFAULT, 1, white, 1497.f, 751.f, 1612.f, 882.25f, 865.f / 1024, 878.f / 1024, 911.f / 1024, 948.f / 1024);
	b.Quad(8, B2D_DEFAULT, 1, white, 2340.f, 751.f, 2477.5f, 876.625f, 810.f / 1024, 878.f / 1024, 865.f / 1024, 945.f / 1024);
	for (int i = 0; i < 2; ++i) {
		b.Add(PRIM_ROTATED, 8, B2D_DEFAULT, 1, white);
		for (int v = 0; v < 4; ++v) b.V(1500.f + v, 800.f + v, 0.f, 0.f, white);
	}
	b.Text(8, 1, 5, white, 20.f, 1398.75f, 21.f, 1.f, 0, "Localized version label");
	b.Quad(10, B2D_CURSOR, 4, white, 1700.f, 800.f, 1860.f, 920.f);
	S2DList list = b.List();
	list.width = 2560; list.height = 1440;
	float lens[4] = {};
	check(Draw2DMenuLens(list, 1u << 8, source, lens), "menu: stock group, including moving bar");
	near(lens[0], 1687.f, "menu lens x0"); near(lens[1], 785.f, "menu lens y0");
	near(lens[2], 2267.f, "menu lens x1"); near(lens[3], 852.5f, "menu lens y1");
	check(!Draw2DMenuLens(list, 1u << 10, source, lens), "menu: cursor alone has no lens");
	list.kind = 1;
	check(!Draw2DMenuLens(list, 1u << 8, source, lens), "menu: loading list has no lens");
	list.kind = 0;

	S2DCmd& bar = b.cmd[bar_index];
	S2DVertex& a = b.vtx[bar.first_vertex];
	S2DVertex& z = b.vtx[bar.first_vertex + 1];
	// The moving bar follows its recorded y, independent of button text or the cursor's position.
	a.y += 56.25f; z.y += 56.25f;
	strcpy(b.cmd[3].text, "Novice");
	check(Draw2DMenuLens(list, ~0u, source, lens), "menu: difficulty bar moves with the recorded quad");
	near(lens[1], 841.f, "menu moved lens y0"); near(lens[3], 908.5f, "menu moved lens y1");
	bar.has_scissor = 1;
	bar.scissor[0] = 1497; bar.scissor[1] = 800; bar.scissor[2] = 2477; bar.scissor[3] = 937;
	check(Draw2DMenuLens(list, ~0u, source, lens), "menu: the bar's normal scissor contains its lens");
	bar.scissor[3] = 850;
	check(!Draw2DMenuLens(list, ~0u, source, lens), "menu: clipped lens refused");
	bar.has_scissor = 0;
	bar.texture = 6;
	check(!Draw2DMenuLens(list, ~0u, source, lens), "menu: identical UV on a different texture refused");
	bar.texture = 1;
	a.u += 1.f / 4096;
	check(!Draw2DMenuLens(list, ~0u, source, lens), "menu: another atlas region refused");
	a.u -= 1.f / 4096;
	const uint32_t first = bar.first_vertex;
	bar.first_vertex = list.vertex_total;
	check(!Draw2DMenuLens(list, ~0u, source, lens), "menu: invalid vertex range refused");
	bar.first_vertex = first;
	a.y = Nan();
	check(!Draw2DMenuLens(list, ~0u, source, lens), "menu: non-finite bar refused");
	a.y = 1380.f; z.y = 1516.875f;
	check(Draw2DMenuLens(list, ~0u, source, lens), "menu: visible part of lens at screen edge");
	near(lens[3], 1488.5f, "menu: lens keeps original bounds for clipping its texture");
	a.y = 1500.f; z.y = 1636.875f;
	check(!Draw2DMenuLens(list, ~0u, source, lens), "menu: offscreen lens refused");
	a.y = 744.f; z.y = 880.875f;
	b.Quad(8, B2D_DEFAULT, 6, white, 0.f, 0.f, 2560.f, 1440.f);
	list = b.List(); list.width = 2560; list.height = 1440;
	check(!Draw2DMenuLens(list, ~0u, source, lens), "menu: another dialog over stock menu does not restore its hidden lens");
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	uint32_t batches = 0;
	Compare("draw2d_1x", kRecW, kRecH, 1, 0, 0, &batches);
	Compare("draw2d_2x", 2 * kRecW, 2 * kRecH, 2, 0, 0);
	// Other aspects: bars of whole pixels, the picture centred, nothing drawn into the bars.
	Compare("draw2d_wide", 2 * kRecW, kRecH, 1, 80, 0);
	Compare("draw2d_tall", kRecW, 2 * kRecH, 1, 0, 60);
	Compare("draw2d_wide_2x", 4 * kRecW + 2, 2 * kRecH, 2, 161, 0);
	TestBatches();
	TestJoinAndCentre();
	TestVertexColours();
	TestSplit();
	TestHostile();
	TestPlace();
	TestShownNames();
	TestFontTable();
	TestKeep();
	TestIntermediateSurface();
	TestMenuInputScale();
	TestMenuLens();
	if (g_fail)
		printf("%d of %d checks failed\n", g_fail, g_checks);
	else
		printf("all ok, %d checks\n", g_checks);
	return g_fail ? 1 : 0;
}
