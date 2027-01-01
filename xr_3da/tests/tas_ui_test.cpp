// Standalone unit test of the TAS editor's interface toolkit (not part of any vcxproj).
// Build:
//   build_test.bat tas_ui_test      (writes intermediate\tas_tests_bin\tas_ui_test.exe)
// The last line of a passing run is "all ok".
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <vector>
#include "ui/TasUiDraw.inl"
#include "ui/TasUiAtlas.inl"
#include "ui/TasUiContext.inl"
#include "ui/TasUiWidgets.inl"          // DrawScale: every test takes its draw scale from it
#include "tas_ui_soft.h"
#include "tas_test_util.h"

using namespace tased::ui;
using namespace tas_test;

// The area of all triangles, each weighted by the mean alpha of its corners: for an antialiased
// shape this is the area of the exact shape, because the fringe is centred on the edge.
static float Coverage(const CDrawList& list)
{
	double sum = 0;
	for (size_t k = 0; k < list.Commands().size(); ++k)
	{
		const SCommand& c = list.Commands()[k];
		for (unsigned i = 0; i + 2 < c.index_count; i += 3)
		{
			const SVertex& a = list.Vertices()[c.first_vertex + list.Indices()[c.first_index + i]];
			const SVertex& b = list.Vertices()[c.first_vertex + list.Indices()[c.first_index + i + 1]];
			const SVertex& d = list.Vertices()[c.first_vertex + list.Indices()[c.first_index + i + 2]];
			double area = fabs((double)(b.x - a.x) * (d.y - a.y) - (double)(b.y - a.y) * (d.x - a.x)) * 0.5;
			sum += area * ((a.color >> 24) + (b.color >> 24) + (d.color >> 24)) / (3.0 * 255.0);
		}
	}
	return (float)sum;
}

static bool AllWhiteTexel(const CDrawList& list, const SAtlas& atlas)
{
	for (size_t i = 0; i < list.Vertices().size(); ++i)
		if (list.Vertices()[i].u != atlas.white_u || list.Vertices()[i].v != atlas.white_v) return false;
	return true;
}

static bool AllWhole(const CDrawList& list)
{
	for (size_t i = 0; i < list.Vertices().size(); ++i)
		if (list.Vertices()[i].x != floorf(list.Vertices()[i].x) || list.Vertices()[i].y != floorf(list.Vertices()[i].y)) return false;
	return true;
}

// ---------------------------------------------------------------------------------------------
// Rectangles and snapping
// ---------------------------------------------------------------------------------------------
static void rect_cuts()
{
	SRect r = MakeRect(10, 20, 100, 50);
	CHECK(same(r, 10, 20, 110, 70));
	CHECK(Width(r) == 100 && Height(r) == 50);
	SRect a = CutLeft(r, 30);    CHECK(same(a, 10, 20, 40, 70));  CHECK(same(r, 40, 20, 110, 70));
	SRect b = CutRight(r, 20);   CHECK(same(b, 90, 20, 110, 70)); CHECK(same(r, 40, 20, 90, 70));
	SRect c = CutTop(r, 10);     CHECK(same(c, 40, 20, 90, 30));  CHECK(same(r, 40, 30, 90, 70));
	SRect d = CutBottom(r, 15);  CHECK(same(d, 40, 55, 90, 70));  CHECK(same(r, 40, 30, 90, 55));
	// A cut never takes more than there is, and never less than nothing.
	SRect e = CutTop(r, -5);     CHECK(same(e, 40, 30, 90, 30));  CHECK(same(r, 40, 30, 90, 55));
	SRect f = CutLeft(r, 1000);  CHECK(same(f, 40, 30, 90, 55));  CHECK(same(r, 90, 30, 90, 55));
	SRect g = CutRight(r, 10);   CHECK(Width(g) == 0 && Width(r) == 0);

	SRect q = { 0, 0, 10, 10 };
	CHECK(Contains(q, 0, 0) && Contains(q, 9.5f, 9.5f) && !Contains(q, 10, 5) && !Contains(q, 5, 10) && !Contains(q, -0.1f, 5));
	CHECK(same(Inset(q, 2), 2, 2, 8, 8));
	CHECK(same(Inset(q, -1), -1, -1, 11, 11));
	SRect o = { 5, 6, 20, 8 };
	CHECK(same(Intersect(q, o), 5, 6, 10, 8));
	SRect far_away = { 30, 30, 40, 40 };
	SRect none = Intersect(q, far_away);
	CHECK(Width(none) == 0 && Height(none) == 0);
}

static void snap_rounds_half_up()
{
	CHECK(Snap(1.5f) == 2);
	CHECK(Snap(2.5f) == 3);
	CHECK(Snap(1.49f) == 1);
	CHECK(Snap(3) == 3);
	CHECK(Snap(-0.5f) == 0);
	CHECK(Snap(-1.5f) == -1);
	CHECK(Snap(-1.6f) == -2);
}

// ---------------------------------------------------------------------------------------------
// Draw list: rectangles, clipping, commands
// ---------------------------------------------------------------------------------------------
static void rect_makes_one_quad_inside_the_clip()
{
	SAtlas atlas; MakeFakeAtlas(atlas);
	CDrawList list(&atlas);
	list.PushClip(MakeRect(0, 0, 100, 100));
	list.Rect(MakeRect(10, 10, 40, 30), 0xFF112233);
	CHECK(list.Vertices().size() == 4);
	CHECK(list.Indices().size() == 6);
	CHECK(list.Commands().size() == 1);
	CHECK(ListIsValid(list));
	if (list.Commands().size() == 1)
	{
		const SCommand& c = list.Commands()[0];
		CHECK(same(c.clip, 0, 0, 100, 100));
		CHECK(c.first_index == 0 && c.index_count == 6 && c.first_vertex == 0 && c.vertex_count == 4);
	}
	CHECK(same(Bounds(list), 10, 10, 50, 40));
	CHECK(close_to(Coverage(list), 40 * 30));
	CHECK(AllWhiteTexel(list, atlas));
	for (size_t i = 0; i < list.Vertices().size(); ++i) CHECK(list.Vertices()[i].color == 0xFF112233);

	// A rectangle that sticks out is cut to the clip and joins the same command.
	list.Rect(MakeRect(80, 90, 50, 50), 0xFFFFFFFF);
	CHECK(list.Vertices().size() == 8);
	CHECK(list.Commands().size() == 1);
	CHECK(same(Bounds(list, 4), 80, 90, 100, 100));
	if (list.Commands().size() == 1) CHECK(list.Commands()[0].index_count == 12 && list.Commands()[0].vertex_count == 8);

	// Nothing to see, nothing added.
	list.Rect(MakeRect(20, 20, 0, 10), 0xFFFFFFFF);
	list.Rect(MakeRect(20, 20, 10, 10), 0x00FFFFFF);
	CHECK(list.Vertices().size() == 8);
	list.PopClip();

	// Without a clip nothing is cut, and Clear empties the list.
	list.Clear();
	CHECK(list.Vertices().empty() && list.Indices().empty() && list.Commands().empty());
	list.Rect(MakeRect(-50, -60, 100, 100), 0x80FFFFFF);
	CHECK(same(Bounds(list), -50, -60, 50, 40));
	CHECK(list.Commands().size() == 1);
	if (list.Commands().size() == 1) CHECK(same(list.Commands()[0].clip, -kNoClip, -kNoClip, kNoClip, kNoClip));
}

static void clip_nests_by_intersection()
{
	SAtlas atlas; MakeFakeAtlas(atlas);
	CDrawList list(&atlas);
	list.PushClip(MakeRect(0, 0, 100, 100));
	list.PushClip(MakeRect(50, 50, 150, 150));
	list.Rect(MakeRect(0, 0, 300, 300), 0xFFFFFFFF);
	CHECK(list.Commands().size() == 1);
	if (list.Commands().size() == 1) CHECK(same(list.Commands()[0].clip, 50, 50, 100, 100));
	CHECK(same(Bounds(list), 50, 50, 100, 100));

	// A call that the clip hides completely adds no command and no vertex.
	list.PushClip(MakeRect(60, 60, 10, 10));
	size_t vertices = list.Vertices().size();
	list.Rect(MakeRect(80, 80, 10, 10), 0xFFFFFFFF);
	list.RoundRect(MakeRect(80, 80, 10, 10), 3, 0xFFFFFFFF);
	list.RoundRectLine(MakeRect(80, 80, 10, 10), 3, 1, 0xFFFFFFFF);
	list.Shadow(MakeRect(200, 200, 10, 10), 3, 12, 0x66000000);
	list.Line(80, 80, 90, 90, 2, 0xFFFFFFFF);
	list.Triangle(80, 80, 90, 80, 85, 90, 0xFFFFFFFF);
	list.Circle(85, 85, 4, 0xFFFFFFFF);
	list.Ring(85, 85, 4, 2, 0xFFFFFFFF);
	list.Arc(85, 85, 4, 0, 1, 2, 0xFFFFFFFF);
	list.Icon(eIconPlay, 85, 85, 8, 0xFFFFFFFF);
	list.Text(eFontBody, 80, 80, 0xFFFFFFFF, "AB");
	CHECK(list.Commands().size() == 1);
	CHECK(list.Vertices().size() == vertices);
	list.PopClip();

	// An empty intersection hides everything.
	list.PushClip(MakeRect(200, 200, 50, 50));
	list.Rect(MakeRect(0, 0, 300, 300), 0xFFFFFFFF);
	CHECK(list.Commands().size() == 1);
	list.PopClip();

	// Back in the outer clip a new command starts; the same clip again continues it.
	list.PopClip();
	list.Rect(MakeRect(0, 0, 300, 300), 0xFFFFFFFF);
	CHECK(list.Commands().size() == 2);
	if (list.Commands().size() == 2)
	{
		CHECK(same(list.Commands()[1].clip, 0, 0, 100, 100));
		CHECK(list.Commands()[1].first_index == 6 && list.Commands()[1].first_vertex == 4);
	}
	list.PushClip(MakeRect(0, 0, 100, 100));
	list.Rect(MakeRect(5, 5, 10, 10), 0xFFFFFFFF);
	list.PopClip();
	CHECK(list.Commands().size() == 2);
	list.PopClip();
	CHECK(ListIsValid(list));

	// A clip is kept in whole pixels.
	list.Clear();
	list.PushClip(MakeRect(0.4f, 0.6f, 10.2f, 10));
	list.Rect(MakeRect(0, 0, 50, 50), 0xFFFFFFFF);
	list.PopClip();
	CHECK(list.Commands().size() == 1);
	if (list.Commands().size() == 1) CHECK(same(list.Commands()[0].clip, 0, 1, 11, 11));
}

// ---------------------------------------------------------------------------------------------
// Draw list: text and icons
// ---------------------------------------------------------------------------------------------
static void text_width_of_fake_font()
{
	SAtlas atlas; MakeFakeAtlas(atlas);
	CDrawList list(&atlas);
	const char* text = "ABC";
	CHECK(list.TextWidth(eFontBody, "") == 0);
	CHECK(close_to(list.TextWidth(eFontBody, "AB"), 7.25f + 9.5f));
	CHECK(close_to(list.TextWidth(eFontBody, text, text + 1), 7.25f));
	CHECK(close_to(list.TextWidth(eFontBody, "A B"), 7.25f + 4 + 9.5f));
	CHECK(list.LineHeight(eFontSmall) == 10 && list.LineHeight(eFontBig) == 13);
	CHECK(list.Vertices().empty());

	// Without an atlas there is no text and no crash.
	CDrawList bare;
	CHECK(bare.TextWidth(eFontBody, "AB") == 0 && bare.LineHeight(eFontBody) == 0);
	CHECK(bare.Text(eFontBody, 5, 5, 0xFFFFFFFF, "AB") == 5);
	CHECK(bare.Vertices().empty());
}

static void text_snaps_pen_positions()
{
	SAtlas atlas; MakeFakeAtlas(atlas);
	CDrawList list(&atlas);
	float end = list.Text(eFontBody, 10.4f, 20.6f, 0xFFE8EDF2, "A B");
	CHECK(close_to(end, 10.4f + 7.25f + 4 + 9.5f));
	CHECK(list.Vertices().size() == 8);           // the space has no picture
	CHECK(list.Indices().size() == 12);
	CHECK(AllWhole(list));
	CHECK(ListIsValid(list));
	if (list.Vertices().size() == 8)
	{
		const SGlyph& a = atlas.font[eFontBody].glyph['A'];
		const SGlyph& b = atlas.font[eFontBody].glyph['B'];
		// 'A': pen 10.4 is drawn at 10, the line top 20.6 at 21. 'B': pen 21.65 is drawn at 22.
		float ax0 = 1e30f, ay0 = 1e30f, ax1 = -1e30f, ay1 = -1e30f, au0 = 1e30f, au1 = -1e30f;
		for (int i = 0; i < 4; ++i)
		{
			const SVertex& v = list.Vertices()[i];
			if (v.x < ax0) ax0 = v.x; if (v.x > ax1) ax1 = v.x; if (v.y < ay0) ay0 = v.y; if (v.y > ay1) ay1 = v.y;
			if (v.u < au0) au0 = v.u; if (v.u > au1) au1 = v.u;
			CHECK(v.color == 0xFFE8EDF2);
		}
		CHECK(ax0 == 10 + a.x_offset && ax1 == 10 + a.x_offset + a.width);
		CHECK(ay0 == 21 + a.y_offset && ay1 == 21 + a.y_offset + a.height);
		CHECK(au0 == a.u0 && au1 == a.u1);
		CHECK(same(Bounds(list, 4), 22 + b.x_offset, 21 + b.y_offset, 22 + b.x_offset + b.width, 21 + b.y_offset + b.height));
	}

	// The end pointer cuts the text.
	list.Clear();
	const char* text = "ABAB";
	list.Text(eFontSmall, 0, 0, 0xFFFFFFFF, text, text + 3);
	CHECK(list.Vertices().size() == 12);
}

static void text_in_aligns_and_clips()
{
	SAtlas atlas; MakeFakeAtlas(atlas);
	CDrawList list(&atlas);
	const SGlyph& a = atlas.font[eFontSmall].glyph['A'];
	SRect r = MakeRect(100, 50, 60, 30);          // "AB" is 16.75 wide and 10 high
	list.TextIn(eFontSmall, r, -1, -1, 0xFFFFFFFF, "AB");
	CHECK(list.Vertices().size() == 8);
	if (list.Vertices().size() == 8) CHECK(Bounds(list).x0 == 100 + a.x_offset && Bounds(list).y0 == 50 + a.y_offset);
	list.Clear();
	list.TextIn(eFontSmall, r, 1, 1, 0xFFFFFFFF, "AB");
	CHECK(list.Vertices().size() == 8);
	// Right: the pen starts at 160 - 16.75 = 143.25, drawn at 143. Bottom: the line top is 80 - 10 = 70.
	if (list.Vertices().size() == 8) CHECK(Bounds(list).x0 == 143 + a.x_offset && Bounds(list).y0 == 70 + a.y_offset);
	list.Clear();
	list.TextIn(eFontSmall, r, 0, 0, 0xFFFFFFFF, "AB");
	CHECK(list.Vertices().size() == 8);
	// Centre: the pen starts at 100 + (60 - 16.75) / 2 = 121.625, drawn at 122; the line top is 50 + (30 - 10) / 2 = 60.
	if (list.Vertices().size() == 8) CHECK(Bounds(list).x0 == 122 + a.x_offset && Bounds(list).y0 == 60 + a.y_offset);
	CHECK(list.Commands().size() == 1);
	if (list.Commands().size() == 1) CHECK(list.Commands()[0].clip.x0 == -kNoClip);     // text that fits is not clipped

	// Text that does not fit is clipped to the rectangle.
	list.Clear();
	SRect narrow = MakeRect(100, 50, 12, 30);
	list.TextIn(eFontSmall, narrow, -1, 0, 0xFFFFFFFF, "ABAB");
	CHECK(list.Commands().size() == 1);
	if (list.Commands().size() == 1) CHECK(same(list.Commands()[0].clip, 100, 50, 112, 80));
	CHECK(ListIsValid(list));
}

static void icon_is_one_snapped_quad()
{
	SAtlas atlas; MakeFakeAtlas(atlas);
	CDrawList list(&atlas);
	list.Icon(eIconPlay, 50.3f, 60.7f, 20, 0xFF35D6FF);
	CHECK(list.Vertices().size() == 4 && list.Indices().size() == 6);
	CHECK(same(Bounds(list), 40, 51, 60, 71));
	const SRect& uv = atlas.icon_uv[eIconPlay];
	float u0 = 1e30f, v0 = 1e30f, u1 = -1e30f, v1 = -1e30f;
	for (size_t i = 0; i < list.Vertices().size(); ++i)
	{
		const SVertex& v = list.Vertices()[i];
		if (v.u < u0) u0 = v.u; if (v.u > u1) u1 = v.u; if (v.v < v0) v0 = v.v; if (v.v > v1) v1 = v.v;
		CHECK(v.color == 0xFF35D6FF);
	}
	CHECK(u0 == uv.x0 && v0 == uv.y0 && u1 == uv.x1 && v1 == uv.y1);
	list.Icon(eIconCount, 50, 60, 20, 0xFFFFFFFF);       // not an icon: nothing
	CHECK(list.Vertices().size() == 4);
}

// ---------------------------------------------------------------------------------------------
// Draw list: antialiased shapes
// ---------------------------------------------------------------------------------------------
static bool Within(const SRect& b, const SRect& limit, float eps = 0.01f)
{
	return b.x0 >= limit.x0 - eps && b.y0 >= limit.y0 - eps && b.x1 <= limit.x1 + eps && b.y1 <= limit.y1 + eps;
}

static void shapes_cover_their_area()
{
	const float pi = 3.14159265f;
	SAtlas atlas; MakeFakeAtlas(atlas);
	CDrawList list(&atlas);
	SRect r = MakeRect(10, 10, 100, 50);

	list.RoundRect(r, 8, 0xFF336699);
	CHECK(!list.Vertices().empty() && ListIsValid(list) && AllWhiteTexel(list, atlas));
	CHECK(Within(Bounds(list), Inset(r, -0.5f)));
	CHECK(close_to(Coverage(list), 100 * 50 - (4 - pi) * 64, 5));
	bool opaque = false, clear = false, tinted = true;
	for (size_t i = 0; i < list.Vertices().size(); ++i)
	{
		Color c = list.Vertices()[i].color;
		if ((c >> 24) == 0xFF) opaque = true;
		if ((c >> 24) == 0) clear = true;
		if ((c & 0xFFFFFF) != 0x336699) tinted = false;
	}
	CHECK(opaque && clear && tinted);

	list.Clear(); list.RoundRect(r, 0, 0x80FFFFFF);          // no radius: a plain rectangle
	CHECK(list.Vertices().size() == 4);
	list.Clear(); list.RoundRect(r, 1000, 0xFFFFFFFF);       // the radius never exceeds half the smaller side: a pill
	CHECK(ListIsValid(list) && Within(Bounds(list), Inset(r, -0.5f)));
	CHECK(close_to(Coverage(list), 100 * 50 - (4 - pi) * 625, 12));      // the polygon is inscribed: a little less than the exact area

	list.Clear(); list.RoundRectLine(r, 8, 1, 0xFFFFFFFF);   // a border lies inside
	CHECK(ListIsValid(list) && Within(Bounds(list), Inset(r, -0.5f)));
	CHECK(close_to(Coverage(list), (100 * 50 - (4 - pi) * 64) - (98 * 48 - (4 - pi) * 49), 3));
	list.Clear(); list.RoundRectLine(r, 8, 3, 0xFFFFFFFF);
	CHECK(close_to(Coverage(list), (100 * 50 - (4 - pi) * 64) - (94 * 44 - (4 - pi) * 25), 5));

	// Round shapes are polygons: their corners may leave the exact outline by a tenth of a pixel.
	list.Clear(); list.Circle(50, 50, 13, 0xFFFFFFFF);
	CHECK(ListIsValid(list) && Within(Bounds(list), MakeRect(36.5f, 36.5f, 27, 27), 0.15f));
	CHECK(close_to(Coverage(list), pi * 13 * 13, 3));
	list.Clear(); list.Circle(50, 50, 3, 0xFFFFFFFF);
	CHECK(close_to(Coverage(list), pi * 9, 0.5f));

	list.Clear(); list.Ring(50, 50, 13, 3, 0xFFFFFFFF);      // centred on the radius
	CHECK(ListIsValid(list) && Within(Bounds(list), MakeRect(35, 35, 30, 30), 0.15f));
	CHECK(close_to(Coverage(list), 2 * pi * 13 * 3, 3));

	list.Clear(); list.Line(10, 10, 110, 10, 4, 0xFFFFFFFF);
	CHECK(ListIsValid(list) && Within(Bounds(list), MakeRect(9.5f, 7.5f, 101, 5)));
	CHECK(close_to(Coverage(list), 100 * 4, 1));
	list.Clear(); list.Line(10, 10, 70, 90, 1, 0xFFFFFFFF);   // a thin line keeps its weight
	CHECK(close_to(Coverage(list), 100, 1));
	list.Clear(); list.Line(10, 10, 70, 90, 0.5f, 0xFFFFFFFF);
	CHECK(close_to(Coverage(list), 50, 1));
	list.Clear(); list.Line(10, 10, 10, 10, 2, 0xFFFFFFFF);   // no length: nothing
	CHECK(list.Vertices().empty());

	const float tri[6] = { 10, 10, 110, 10, 60, 90 };
	list.Clear(); list.Triangle(tri[0], tri[1], tri[2], tri[3], tri[4], tri[5], 0xFFFFFFFF);
	CHECK(ListIsValid(list) && close_to(Coverage(list), 100 * 80 / 2, 5));
	const float tri_back[6] = { 10, 10, 60, 90, 110, 10 };
	list.Clear(); list.ConvexFill(tri_back, 3, 0xFFFFFFFF);  // the other winding gives the same shape
	CHECK(close_to(Coverage(list), 100 * 80 / 2, 5));
	CHECK(Within(Bounds(list), MakeRect(8, 9, 104, 83)));
	list.Clear(); list.ConvexFill(tri, 2, 0xFFFFFFFF);
	CHECK(list.Vertices().empty());

	const float square[8] = { 10, 10, 110, 10, 110, 110, 10, 110 };
	list.Clear(); list.Polyline(square, 4, 2, 0xFFFFFFFF, true);
	CHECK(ListIsValid(list) && close_to(Coverage(list), 4 * 100 * 2, 2));
	list.Clear(); list.Polyline(square, 4, 2, 0xFFFFFFFF, false);
	CHECK(close_to(Coverage(list), 3 * 100 * 2, 2));
	// A corner sharper than a mitre can take is cut off flat: no spike grows out of a hairpin.
	const float hairpin[6] = { 0, 0, 100, 5, 0, 10 };
	list.Clear(); list.Polyline(hairpin, 3, 4, 0xFFFFFFFF, false);
	CHECK(ListIsValid(list) && Bounds(list).x1 >= 100 && Bounds(list).x1 <= 100.5f);
	CHECK(Within(Bounds(list), MakeRect(-1, -2.6f, 101.5f, 15.2f)));
	const float corner[6] = { 0, 0, 100, 0, 100, 100 };          // a right angle keeps its point
	list.Clear(); list.Polyline(corner, 3, 4, 0xFFFFFFFF, false);
	CHECK(close_to(Bounds(list).x1, 102.5f, 0.01f) && close_to(Bounds(list).y0, -2.5f, 0.01f));

	// A quarter of a circle, clockwise from up: from the top to the right. Round ends add a disc.
	list.Clear(); list.Arc(100, 100, 56, 0, pi / 2, 10, 0xFFFFFFFF);
	CHECK(ListIsValid(list));
	CHECK(close_to(Coverage(list), 56 * pi / 2 * 10 + pi * 25, 8));
	CHECK(Within(Bounds(list), MakeRect(94.5f, 38.5f, 67, 67), 0.15f));
	list.Clear(); list.Arc(100, 100, 56, 0, 7, 10, 0xFFFFFFFF);          // more than a turn: a ring
	CHECK(close_to(Coverage(list), 2 * pi * 56 * 10, 8));

	// A shadow reaches at most its size sideways and upwards and a little further down.
	list.Clear(); list.Shadow(r, 8, 12, 0x66000000);
	CHECK(ListIsValid(list) && !list.Vertices().empty());
	CHECK(Within(Bounds(list), MakeRect(10 - 12, 10 - 12, 100 + 24, 50 + 24 + 6)));
	CHECK(Bounds(list).y1 > r.y1 + 6 && Bounds(list).x1 > r.x1 + 6);
	for (size_t i = 0; i < list.Vertices().size(); ++i) CHECK((list.Vertices()[i].color >> 24) <= 0x66);
}

static void long_polyline_is_split()
{
	SAtlas atlas; MakeFakeAtlas(atlas);
	CDrawList list(&atlas);
	list.Rect(MakeRect(0, 0, 10, 10), 0xFFFFFFFF);            // the list is not empty when the long line arrives
	const int points = 17500;                                 // four vertices per point: 70 000
	std::vector<float> xy(points * 2);
	for (int i = 0; i < points; ++i) { xy[i * 2] = i * 2.f; xy[i * 2 + 1] = 100 + 50 * sinf(i * 0.01f); }
	list.Polyline(&xy[0], points, 2, 0xFF86B2FF, false);
	CHECK(list.Vertices().size() >= 70000);
	CHECK(list.Indices().size() >= 18u * (points - 1));
	CHECK(list.Commands().size() >= 2);
	CHECK(list.Commands().size() >= 5);                       // 70 000 vertices in commands of at most 16 000
	for (size_t k = 0; k < list.Commands().size(); ++k) CHECK(list.Commands()[k].vertex_count <= 16000);
	CHECK(ListIsValid(list));
}

// The column sums of a picture rendered over black: how much of a shape lies in every column.
static std::vector<int> ColumnSums(const CDrawList& list, const SAtlas& atlas, int width, int height)
{
	std::vector<unsigned> image;
	SoftRender(list, atlas, width, height, 0xFF000000, image);
	std::vector<int> sums(width, 0);
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x) sums[x] += (int)(image[(size_t)y * width + x] & 0xFF);
	return sums;
}

// A filled shape thinner than a pixel is a fainter ridge, wherever it lies on the pixels; a sharp
// tip fades out instead of ending in a heavy stair.
static void fill_fades_tips_and_thin_shapes()
{
	SAtlas atlas; MakeFakeAtlas(atlas);
	CDrawList list(&atlas);
	// A band 100 by 0.4 px, once centred on a pixel row and once on the border of two rows. The
	// exact coverage of a column is 0.4 * 255 = 102.
	const float centre[2] = { 10.5f, 11.f };
	int sum[2] = { 0, 0 };
	for (int k = 0; k < 2; ++k)
	{
		const float band[8] = { 10, centre[k] - 0.2f, 110, centre[k] - 0.2f, 110, centre[k] + 0.2f, 10, centre[k] + 0.2f };
		list.Clear(); list.ConvexFill(band, 4, 0xFFFFFFFF);
		CHECK(ListIsValid(list));
		for (size_t i = 0; i < list.Vertices().size(); ++i) CHECK((list.Vertices()[i].color >> 24) <= 103);
		std::vector<int> sums = ColumnSums(list, atlas, 120, 24);
		sum[k] = sums[60];
		CHECK(abs(sums[60] - 102) <= 3);
		CHECK(abs(sums[30] - sums[60]) <= 2);
	}
	CHECK(abs(sum[0] - sum[1]) <= 3);

	// A sliver of 3 degrees: from its tip at x = 10 its width grows by 0.0524 px per pixel. Every
	// column holds about its exact coverage (no heavy core near the tip, no gap), and the columns
	// grow from the tip on.
	const float sliver[6] = { 10, 20, 130, 20 - 120 * 0.0262f, 130, 20 + 120 * 0.0262f };
	list.Clear(); list.ConvexFill(sliver, 3, 0xFFFFFFFF);
	CHECK(ListIsValid(list));
	std::vector<int> sums = ColumnSums(list, atlas, 140, 40);
	bool near_exact = true, growing = true;
	for (int x = 12; x < 128; ++x)
	{
		float exact = (x + 0.5f - 10) * 0.0524f * 255;
		if (fabsf(sums[x] - exact) > 40 + exact * 0.15f) { near_exact = false; printf("  column %d: %d, exact %.0f\n", x, sums[x], exact); }
		if (x > 14 && sums[x] + 30 < sums[x - 1]) growing = false;
	}
	CHECK(near_exact); CHECK(growing);
	CHECK(sums[8] == 0);                                           // nothing before the tip

	// Ordinary shapes are unchanged: a square fills its pixels exactly.
	const float square[8] = { 2, 2, 12, 2, 12, 12, 2, 12 };
	list.Clear(); list.ConvexFill(square, 4, 0xFFFFFFFF);
	sums = ColumnSums(list, atlas, 16, 16);
	CHECK(sums[1] == 0 && sums[2] == 2550 && sums[11] == 2550 && sums[12] == 0);

	// A polygon with more corners than one command holds is not drawn.
	std::vector<float> many(2 * (kMaxCommandVertices / 3 + 1));
	for (size_t i = 0; i < many.size() / 2; ++i)
	{
		float angle = 6.2831853f * (float)i / (float)(many.size() / 2);
		many[i * 2] = 500 + 400 * cosf(angle); many[i * 2 + 1] = 500 + 400 * sinf(angle);
	}
	list.Clear(); list.ConvexFill(&many[0], (int)many.size() / 2, 0xFFFFFFFF);
	CHECK(list.Vertices().empty());
}

// The path reader of the icons stops at nothing it cannot read without saying so.
static void icon_paths_read_to_the_end()
{
	atlas_detail::CIconCanvas good(24);
	good.Line("M4 6l7 6-7 6"); good.Area("M12 9a3 3 0 110 6a3 3 0 110-6z");
	CHECK(!good.Failed());
	atlas_detail::CIconCanvas unknown(24);
	unknown.Line("M4 6l7 6C1 2 3 4 5 6");                      // C is not a command the reader knows
	CHECK(unknown.Failed());
	atlas_detail::CIconCanvas malformed(24);
	malformed.Line("M4 6l7 x6");
	CHECK(malformed.Failed());
	atlas_detail::CIconCanvas flag(24);
	flag.Line("M12 3a9 9 0 120 18");                             // an arc flag that is neither 0 nor 1
	CHECK(flag.Failed());
	// Every icon of the set reads to its end: BuildAtlas fails otherwise.
	for (int icon = 0; icon < eIconCount; ++icon)
	{
		atlas_detail::CIconCanvas canvas(24);
		atlas_detail::DrawIcon((EIcon)icon, canvas);
		if (canvas.Failed()) printf("  icon %d: a path cannot be read\n", icon);
		CHECK(!canvas.Failed());
	}
}

// ---------------------------------------------------------------------------------------------
// Atlas
// ---------------------------------------------------------------------------------------------
// A glyph source without GDI: the picture of code c at size s is a block of s / 2 by s texels
// whose coverage is c. A space is blank, code 0x98 does not exist, size 99 has no font.
struct CFakeGlyphs : IGlyphSource
{
	virtual bool Metrics(int pixel_size, int& ascent, int& descent, int& line_height)
	{
		ascent = pixel_size; descent = pixel_size / 4; line_height = ascent + descent + 1;
		return pixel_size != 99;
	}
	virtual bool Rasterize(int pixel_size, unsigned char code, SGlyphBitmap& out)
	{
		if (code == 0x98) return false;
		out.advance = pixel_size / 2 + 2; out.x_offset = 1; out.y_offset = -1;
		out.width = out.height = 0; out.coverage.clear();
		if (code == ' ') return true;
		out.width = pixel_size / 2; out.height = pixel_size;
		out.coverage.assign((size_t)out.width * out.height, code);
		return true;
	}
};

static int Texel(float uv, int size) { return (int)floorf(uv * size + 0.5f); }

static void CheckAtlas(float scale, const int font_px[eFontCount], int icon_px)
{
	CFakeGlyphs glyphs;
	SAtlas atlas;
	CHECK(BuildAtlas(scale, glyphs, atlas));
	if (g_test_fail) return;
	CHECK(atlas.scale == scale && atlas.icon_size == icon_px);
	CHECK(atlas.width >= 64 && (atlas.width & (atlas.width - 1)) == 0 && atlas.height >= 64 && (atlas.height & (atlas.height - 1)) == 0);
	CHECK(atlas.width <= 4096 && atlas.height <= atlas.width);
	CHECK(atlas.pixels.size() == (size_t)atlas.width * atlas.height);
	if (g_test_fail) return;
	const int w = atlas.width, h = atlas.height;

	// Every texel is white; the pictures are in the alpha alone, so filtering never darkens an edge.
	bool white = true;
	for (size_t i = 0; i < atlas.pixels.size(); ++i) if ((atlas.pixels[i] & 0xFFFFFF) != 0xFFFFFF) white = false;
	CHECK(white);

	std::vector<unsigned char> used(atlas.pixels.size(), 0);
	bool metrics = true, placed = true, pictures = true, framed = true, apart = true;
	for (int f = 0; f < eFontCount; ++f)
	{
		const SFont& font = atlas.font[f];
		const int px = font_px[f];
		CHECK(font.size == px && font.ascent == px && font.descent == px / 4 && font.line_height == px + px / 4 + 1);
		for (int code = 0; code < 256; ++code)
		{
			const SGlyph& g = font.glyph[code];
			if (code < 32 || code == 0x98) { if (g.advance != 0 || g.width != 0 || g.height != 0) metrics = false; continue; }
			if (g.advance != px / 2 + 2 || g.x_offset != 1 || g.y_offset != -1) metrics = false;
			if (code == ' ') { if (g.width != 0 || g.height != 0) metrics = false; continue; }
			if (g.width != px / 2 || g.height != px) metrics = false;
			int x0 = Texel(g.u0, w), y0 = Texel(g.v0, h), x1 = Texel(g.u1, w), y1 = Texel(g.v1, h);
			if (x1 - x0 != px / 2 || y1 - y0 != px || x0 < 1 || y0 < 1 || x1 >= w || y1 >= h) { placed = false; continue; }
			for (int y = y0 - 1; y <= y1; ++y)
				for (int x = x0 - 1; x <= x1; ++x)
				{
					unsigned alpha = atlas.pixels[(size_t)y * w + x] >> 24;
					bool inside = x >= x0 && x < x1 && y >= y0 && y < y1;
					if (inside && alpha != (unsigned)code) pictures = false;
					if (!inside && alpha != 0) framed = false;                // one clear texel around every picture
					if (inside && used[(size_t)y * w + x]++) apart = false;
				}
		}
	}
	CHECK(metrics); CHECK(placed); CHECK(pictures); CHECK(framed);

	// Icons: one square each, something drawn in it, nothing cut off at its border, roughly centred,
	// no two alike.
	bool sized = true, drawn = true, whole = true, centred = true, distinct = true;
	std::vector< std::vector<unsigned char> > icons(eIconCount);
	for (int icon = 0; icon < eIconCount; ++icon)
	{
		const SRect& uv = atlas.icon_uv[icon];
		int x0 = Texel(uv.x0, w), y0 = Texel(uv.y0, h), x1 = Texel(uv.x1, w), y1 = Texel(uv.y1, h);
		if (x1 - x0 != icon_px || y1 - y0 != icon_px || x0 < 1 || y0 < 1 || x1 >= w || y1 >= h) { sized = false; continue; }
		double total = 0, cx = 0, cy = 0; unsigned peak = 0, border = 0;
		for (int y = y0; y < y1; ++y)
			for (int x = x0; x < x1; ++x)
			{
				unsigned alpha = atlas.pixels[(size_t)y * w + x] >> 24;
				icons[icon].push_back((unsigned char)alpha);
				total += alpha; cx += alpha * (x - x0 + 0.5); cy += alpha * (y - y0 + 0.5);
				if (alpha > peak) peak = alpha;
				if ((x == x0 || x == x1 - 1 || y == y0 || y == y1 - 1) && alpha > border) border = alpha;
				if (used[(size_t)y * w + x]++) apart = false;
			}
		double part = total / (255.0 * icon_px * icon_px);
		if (part < 0.04 || part > 0.6 || peak < 128) { drawn = false; printf("  icon %d: covers %.3f, peak %u\n", icon, part, peak); }
		if (border > 110) { whole = false; printf("  icon %d: border alpha %u\n", icon, border); }
		if (total > 0 && (fabs(cx / total - icon_px * 0.5) > icon_px * 0.2 || fabs(cy / total - icon_px * 0.5) > icon_px * 0.2))
		{
			centred = false; printf("  icon %d: centre %.2f %.2f of %d\n", icon, cx / total, cy / total, icon_px);
		}
	}
	for (int a = 0; a < eIconCount; ++a)
		for (int b = a + 1; b < eIconCount; ++b)
			if (!icons[a].empty() && icons[a] == icons[b]) { distinct = false; printf("  icons %d and %d are the same\n", a, b); }
	CHECK(sized); CHECK(drawn); CHECK(whole); CHECK(centred); CHECK(distinct);

	// The white point: opaque white around it, and nothing else there.
	int wx = Texel(atlas.white_u, w), wy = Texel(atlas.white_v, h);
	CHECK(wx >= 1 && wy >= 1 && wx < w && wy < h);
	if (wx >= 1 && wy >= 1 && wx < w && wy < h)
		for (int y = wy - 1; y <= wy; ++y)
			for (int x = wx - 1; x <= wx; ++x)
			{
				CHECK(atlas.pixels[(size_t)y * w + x] == 0xFFFFFFFF);
				if (used[(size_t)y * w + x]) apart = false;
			}
	CHECK(apart);
}

static void atlas_from_fake_glyphs()
{
	const int at_1080[eFontCount] = { 13, 15, 18, 24 };
	CheckAtlas(1, at_1080, 24);
}

static void atlas_scales_and_fails()
{
	const int at_720[eFontCount] = { 11, 12, 14, 17 };          // each size is raised to its own floor kMinFontPxBy: the ladder keeps its steps
	CheckAtlas(DrawScale(720, 1), at_720, 16);
	const int at_900[eFontCount] = { 11, 13, 15, 20 };
	CheckAtlas(DrawScale(900, 1), at_900, 20);
	const int at_2160[eFontCount] = { 26, 30, 36, 48 };
	CheckAtlas(2, at_2160, 48);

	CFakeGlyphs glyphs;
	SAtlas atlas;
	CHECK(!BuildAtlas(0, glyphs, atlas));
	CHECK(!BuildAtlas(4.125f, glyphs, atlas));          // the big font would be 99 pixels: the source has none
}

// Figures of one width: "1" comes 2 px narrower from the source, the atlas gives every digit the
// widest advance and centres the narrow one by whole pixels, so read-outs stand still.
struct CNarrowOneGlyphs : CFakeGlyphs
{
	virtual bool Rasterize(int pixel_size, unsigned char code, SGlyphBitmap& out)
	{
		bool ok = CFakeGlyphs::Rasterize(pixel_size, code, out);
		if (code == '1') out.advance -= 2;
		return ok;
	}
};

static void atlas_tabular_figures()
{
	CNarrowOneGlyphs glyphs;
	SAtlas atlas;
	CHECK(BuildAtlas(1, glyphs, atlas));
	if (g_test_fail) return;
	for (int f = 0; f < eFontCount; ++f)
	{
		const SFont& font = atlas.font[f];
		for (int code = '0'; code <= '9'; ++code) CHECK(font.glyph[code].advance == font.glyph['0'].advance);
		CHECK(font.glyph['0'].advance == (float)((int)font.size / 2 + 2));
		CHECK(font.glyph['1'].x_offset == font.glyph['0'].x_offset + 1);
		CHECK(font.glyph['A'].advance == font.glyph['0'].advance);         // letters keep theirs
	}
}

// ---------------------------------------------------------------------------------------------
// Software renderer and PNG writer: test tools, but every preview image is made by them
// ---------------------------------------------------------------------------------------------
static unsigned At(const std::vector<unsigned>& image, int width, int x, int y) { return image[(size_t)y * width + x]; }

static bool IsBox(const std::vector<unsigned>& image, int width, int height, int x0, int y0, int x1, int y1, unsigned inside, unsigned outside)
{
	if (image.size() != (size_t)width * height) return false;
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x)
			if (At(image, width, x, y) != ((x >= x0 && x < x1 && y >= y0 && y < y1) ? inside : outside)) return false;
	return true;
}

static void soft_fills_whole_pixels()
{
	SAtlas atlas; MakeFakeAtlas(atlas);
	CDrawList list(&atlas);
	std::vector<unsigned> image;
	list.Rect(MakeRect(2, 3, 3, 4), 0xFFFF0000);
	SoftRender(list, atlas, 8, 8, 0xFF000000, image);
	CHECK(IsBox(image, 8, 8, 2, 3, 5, 7, 0xFFFF0000, 0xFF000000));

	// A pixel belongs to a shape when its centre is inside. A centre on the left or the top edge is
	// inside, a centre on the right or the bottom edge is not.
	list.Clear(); list.Rect(MakeRect(1.5f, 1.5f, 2, 2), 0xFFFFFFFF);
	SoftRender(list, atlas, 8, 8, 0xFF000000, image);
	CHECK(IsBox(image, 8, 8, 1, 1, 3, 3, 0xFFFFFFFF, 0xFF000000));

	// Half-transparent white over black: every pixel is blended once, also where the two triangles
	// of a rectangle meet and where two rectangles share an edge.
	list.Clear(); list.Rect(MakeRect(0, 0, 4, 8), 0x80FFFFFF); list.Rect(MakeRect(4, 0, 4, 8), 0x80FFFFFF);
	SoftRender(list, atlas, 8, 8, 0xFF000000, image);
	CHECK(IsBox(image, 8, 8, 0, 0, 8, 8, 0xFF808080, 0));

	// SoftDraw adds a list to the picture that is there.
	SoftDraw(list, atlas, 8, 8, image);
	CHECK(IsBox(image, 8, 8, 0, 0, 8, 8, 0xFFC0C0C0, 0));

	// An empty list gives the background.
	list.Clear();
	SoftRender(list, atlas, 5, 3, 0xFF123456, image);
	CHECK(IsBox(image, 5, 3, 0, 0, 0, 0, 0, 0xFF123456));
}

static void soft_samples_the_atlas()
{
	SAtlas atlas; MakeFakeAtlas(atlas);
	// The picture of 'A' is 6 by 9 texels at (4, 16) of the fake atlas. Give every texel its own alpha.
	for (int ty = 0; ty < 9; ++ty)
		for (int tx = 0; tx < 6; ++tx)
			atlas.pixels[(size_t)(16 + ty) * 64 + 4 + tx] = 0x00FFFFFF | ((unsigned)(tx * 30 + ty * 7) << 24);
	CDrawList list(&atlas);
	std::vector<unsigned> image;
	// The pen at (3, 2) puts the glyph's corner at (4, 4): one texel per pixel, nothing blurred.
	list.Text(eFontSmall, 3, 2, 0xFFFFFFFF, "A");
	SoftRender(list, atlas, 16, 16, 0xFF000000, image);
	bool exact = image.size() == 256;
	for (int y = 0; exact && y < 16; ++y)
		for (int x = 0; x < 16; ++x)
		{
			bool inside = x >= 4 && x < 10 && y >= 4 && y < 13;
			unsigned grey = inside ? (unsigned)((x - 4) * 30 + (y - 4) * 7) : 0;
			if (At(image, 16, x, y) != (0xFF000000 | grey * 0x010101)) exact = false;
		}
	CHECK(exact);

	// The vertex colour multiplies the texel: half-transparent red through an opaque texel.
	atlas.pixels[(size_t)16 * 64 + 4] = 0xFFFFFFFF;
	list.Clear(); list.Text(eFontSmall, 3, 2, 0x80FF0000, "A");
	SoftRender(list, atlas, 16, 16, 0xFF000000, image);
	CHECK(image.size() == 256 && At(image, 16, 4, 4) == 0xFF800000);

	// Enlarged pictures are filtered between texel centres. Two texels, opaque and clear, drawn four
	// pixels wide; the texels around them are clear.
	for (int ty = 39; ty <= 42; ++ty)
		for (int tx = 39; tx <= 42; ++tx)
			atlas.pixels[(size_t)ty * 64 + tx] = (tx == 40) ? 0xFFFFFFFF : 0x00FFFFFF;
	SRect uv = { 40 / 64.f, 40 / 64.f, 42 / 64.f, 42 / 64.f };
	atlas.icon_uv[eIconPlay] = uv;
	list.Clear(); list.Icon(eIconPlay, 4, 4, 4, 0xFFFFFFFF);
	SoftRender(list, atlas, 8, 8, 0xFF000000, image);
	CHECK(image.size() == 64);
	if (image.size() != 64) return;
	const int expect[4] = { 191, 191, 64, 0 };
	for (int i = 0; i < 4; ++i)
	{
		int grey = (int)(At(image, 8, 2 + i, 3) & 0xFF);
		CHECK(abs(grey - expect[i]) <= 1);
	}
	CHECK(At(image, 8, 1, 3) == 0xFF000000 && At(image, 8, 6, 3) == 0xFF000000);
}

static void soft_keeps_whole_pixel_edges_sharp()
{
	const unsigned white = 0xFFFFFFFF, black = 0xFF000000;
	SAtlas atlas; MakeFakeAtlas(atlas);
	CDrawList list(&atlas);
	std::vector<unsigned> image;

	// A rounded rectangle from 2 to 14: its straight edges are exact, only the corners are soft.
	list.RoundRect(MakeRect(2, 2, 12, 12), 3, white);
	SoftRender(list, atlas, 16, 16, black, image);
	CHECK(image.size() == 256);
	if (image.size() != 256) return;
	CHECK(At(image, 16, 8, 8) == white);
	CHECK(At(image, 16, 2, 8) == white && At(image, 16, 1, 8) == black);
	CHECK(At(image, 16, 13, 8) == white && At(image, 16, 14, 8) == black);
	CHECK(At(image, 16, 8, 2) == white && At(image, 16, 8, 1) == black);
	CHECK(At(image, 16, 8, 13) == white && At(image, 16, 8, 14) == black);
	// The corner arc of radius 3 around (5, 5) passes through pixel (3, 2) and misses pixel (2, 2).
	int corner = (int)(At(image, 16, 3, 2) & 0xFF);
	CHECK(corner > 64 && corner < 224);
	CHECK(At(image, 16, 2, 2) == black);
	CHECK(abs(corner - (int)(At(image, 16, 12, 13) & 0xFF)) <= 2 && abs(corner - (int)(At(image, 16, 13, 3) & 0xFF)) <= 2 && abs(corner - (int)(At(image, 16, 2, 12) & 0xFF)) <= 2);

	// A border of one pixel is one row of full colour.
	list.Clear(); list.RoundRectLine(MakeRect(2, 2, 12, 12), 3, 1, white);
	SoftRender(list, atlas, 16, 16, black, image);
	CHECK(At(image, 16, 2, 8) == white && At(image, 16, 1, 8) == black && At(image, 16, 3, 8) == black);
	CHECK(At(image, 16, 8, 13) == white && At(image, 16, 8, 14) == black && At(image, 16, 8, 12) == black);

	// A line of one pixel through pixel centres, with exact ends; a line of two pixels on a pixel border.
	list.Clear(); list.Line(2, 5.5f, 14, 5.5f, 1, white);
	SoftRender(list, atlas, 16, 16, black, image);
	CHECK(At(image, 16, 8, 5) == white && At(image, 16, 8, 4) == black && At(image, 16, 8, 6) == black);
	CHECK(At(image, 16, 2, 5) == white && At(image, 16, 1, 5) == black);
	CHECK(At(image, 16, 13, 5) == white && At(image, 16, 14, 5) == black);
	list.Clear(); list.Line(2, 6, 14, 6, 2, white);
	SoftRender(list, atlas, 16, 16, black, image);
	CHECK(At(image, 16, 8, 5) == white && At(image, 16, 8, 6) == white && At(image, 16, 8, 4) == black && At(image, 16, 8, 7) == black);

	// Callers work in whole pixels. A horizontal or vertical line of a whole thickness is therefore
	// moved onto whole pixels: one pixel asked for at y = 5 is row 5, not half of rows 4 and 5.
	list.Clear(); list.Line(2, 5, 14, 5, 1, white);
	SoftRender(list, atlas, 16, 16, black, image);
	CHECK(At(image, 16, 8, 5) == white && At(image, 16, 8, 4) == black && At(image, 16, 8, 6) == black);
	list.Clear(); list.Line(5, 2, 5, 14, 3, white);
	SoftRender(list, atlas, 16, 16, black, image);
	CHECK(At(image, 16, 4, 8) == white && At(image, 16, 5, 8) == white && At(image, 16, 6, 8) == white && At(image, 16, 3, 8) == black && At(image, 16, 7, 8) == black);
	// Other lines stay where they are: a thickness that is not whole, a line that is not straight up or across.
	list.Clear(); list.Line(2, 5, 14, 5, 1.5f, white);
	CHECK(close_to(Bounds(list).y0, 5 - 1.25f) && close_to(Bounds(list).y1, 5 + 1.25f));
	list.Clear(); list.Line(2, 5, 14, 9, 1, white);
	CHECK(close_to((Bounds(list).y0 + Bounds(list).y1) * 0.5f, 7, 0.01f));

	// The clip of a command is a scissor, and a clip that leaves the picture is cut to it.
	list.Clear();
	list.PushClip(MakeRect(0, 0, 8, 16)); list.Circle(8, 8, 6, white); list.PopClip();
	list.PushClip(MakeRect(-100, -100, 103, 103)); list.Circle(0, 0, 6, white); list.PopClip();
	SoftRender(list, atlas, 16, 16, black, image);
	CHECK(At(image, 16, 7, 8) == white && At(image, 16, 8, 8) == black);
	CHECK(At(image, 16, 0, 0) == white && At(image, 16, 2, 2) == white && At(image, 16, 3, 0) == black && At(image, 16, 0, 3) == black);
}

// What a PNG reader does, written independently of the writer: check sums, inflate (stored and
// fixed-code blocks, the two kinds the writer may use) and the five row filters.
static unsigned TestCrc(const unsigned char* data, size_t count)
{
	unsigned crc = 0xFFFFFFFF;
	for (size_t i = 0; i < count; ++i)
	{
		crc ^= data[i];
		for (int k = 0; k < 8; ++k) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
	}
	return ~crc;
}

static unsigned TestAdler(const unsigned char* data, size_t count)
{
	unsigned a = 1, b = 0;
	for (size_t i = 0; i < count; ++i) { a = (a + data[i]) % 65521; b = (b + a) % 65521; }
	return (b << 16) | a;
}

struct STestBits
{
	const unsigned char* data; size_t count, at; int bit;
	bool ok;
	unsigned Bit()
	{
		if (at >= count) { ok = false; return 0; }
		unsigned value = (data[at] >> bit) & 1;
		if (++bit == 8) { bit = 0; ++at; }
		return value;
	}
	unsigned Bits(int n) { unsigned value = 0; for (int i = 0; i < n; ++i) value |= Bit() << i; return value; }       // least significant first
	unsigned Code(int n) { unsigned value = 0; for (int i = 0; i < n; ++i) value = (value << 1) | Bit(); return value; } // most significant first
};

static bool TestInflate(const unsigned char* data, size_t count, std::vector<unsigned char>& out)
{
	static const int length_base[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
	static const int length_extra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
	static const int distance_base[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
	static const int distance_extra[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
	out.clear();
	if (count < 6 || (data[0] & 0x0F) != 8 || ((data[0] << 8) | data[1]) % 31 != 0 || (data[1] & 0x20)) return false;
	STestBits in = { data, count - 4, 2, 0, true };
	for (bool last = false; !last && in.ok; )
	{
		last = in.Bit() != 0;
		unsigned type = in.Bits(2);
		if (type == 0)
		{
			if (in.bit) { in.bit = 0; ++in.at; }
			if (in.at + 4 > in.count) return false;
			unsigned size = in.data[in.at] | (in.data[in.at + 1] << 8), check = in.data[in.at + 2] | (in.data[in.at + 3] << 8);
			in.at += 4;
			if ((size ^ check) != 0xFFFF || in.at + size > in.count) return false;
			out.insert(out.end(), in.data + in.at, in.data + in.at + size);
			in.at += size;
		}
		else if (type == 1)
		{
			for (;;)
			{
				if (!in.ok) return false;
				unsigned code = in.Code(7), symbol;
				if (code <= 0x17) symbol = 256 + code;
				else
				{
					code = (code << 1) | in.Bit();
					if (code >= 0x30 && code <= 0xBF) symbol = code - 0x30;
					else if (code >= 0xC0 && code <= 0xC7) symbol = 280 + code - 0xC0;
					else { code = (code << 1) | in.Bit(); if (code < 0x190) return false; symbol = 144 + code - 0x190; }
				}
				if (symbol < 256) { out.push_back((unsigned char)symbol); continue; }
				if (symbol == 256) break;
				if (symbol > 285) return false;
				int length = length_base[symbol - 257] + (int)in.Bits(length_extra[symbol - 257]);
				unsigned slot = in.Code(5);
				if (slot > 29) return false;
				size_t distance = (size_t)distance_base[slot] + in.Bits(distance_extra[slot]);
				if (distance > out.size()) return false;
				for (int i = 0; i < length; ++i) out.push_back(out[out.size() - distance]);
			}
		}
		else return false;
	}
	if (!in.ok) return false;
	const unsigned char* tail = data + count - 4;
	unsigned adler = ((unsigned)tail[0] << 24) | ((unsigned)tail[1] << 16) | ((unsigned)tail[2] << 8) | tail[3];
	return !out.empty() && adler == TestAdler(&out[0], out.size());
}

static unsigned BigEndian(const unsigned char* p) { return ((unsigned)p[0] << 24) | ((unsigned)p[1] << 16) | ((unsigned)p[2] << 8) | p[3]; }

static void png_holds_the_picture()
{
	// Flat colour, a gradient, noise and a pattern: every row filter and both kinds of symbol occur.
	const int w = 67, h = 41;
	std::vector<unsigned> image((size_t)w * h);
	unsigned seed = 12345;
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x)
		{
			unsigned c;
			if (y < 10) c = 0xFF202830;
			else if (y < 20) c = 0xFF000000 | ((unsigned)(x * 3) << 16) | ((unsigned)(y * 5) << 8) | (unsigned)(x + y);
			else if (y < 30) { seed = seed * 1664525u + 1013904223u; c = 0xFF000000 | (seed >> 8); }
			else c = ((x / 4 + y / 4) & 1) ? 0xFFFFFFFF : 0xFF0E1116;
			image[(size_t)y * w + x] = c;
		}
	std::vector<unsigned char> file;
	EncodePng(w, h, &image[0], file);

	static const unsigned char signature[8] = { 0x89, 'P', 'N', 'G', 13, 10, 26, 10 };
	CHECK(file.size() > 8 + 25 + 12 + 12);
	if (file.size() <= 8 + 25 + 12 + 12) return;
	CHECK(memcmp(&file[0], signature, 8) == 0);
	std::vector<unsigned char> packed;
	bool chunks_ok = true, header = false, end = false;
	for (size_t at = 8; at + 12 <= file.size() && !end; )
	{
		unsigned size = BigEndian(&file[at]);
		if (at + 12 + size > file.size()) { chunks_ok = false; break; }
		const unsigned char* type = &file[at + 4];
		const unsigned char* body = type + 4;
		if (BigEndian(body + size) != TestCrc(type, size + 4)) chunks_ok = false;
		if (!memcmp(type, "IHDR", 4))
		{
			static const unsigned char rgb8[5] = { 8, 2, 0, 0, 0 };            // depth 8, colour type RGB, no interlace
			header = at == 8 && size == 13 && BigEndian(body) == (unsigned)w && BigEndian(body + 4) == (unsigned)h && !memcmp(body + 8, rgb8, 5);
		}
		else if (!memcmp(type, "IDAT", 4)) packed.insert(packed.end(), body, body + size);
		else if (!memcmp(type, "IEND", 4)) end = size == 0 && at + 12 == file.size();
		else chunks_ok = false;
		at += 12 + size;
	}
	CHECK(chunks_ok); CHECK(header); CHECK(end);

	std::vector<unsigned char> rows;
	CHECK(!packed.empty() && TestInflate(&packed[0], packed.size(), rows));
	const size_t stride = 1 + (size_t)w * 3;
	CHECK(rows.size() == stride * h);
	if (rows.size() != stride * h) return;
	bool same_picture = true, filters_valid = true;
	std::vector<unsigned char> before(w * 3, 0), now(w * 3);
	for (int y = 0; y < h; ++y)
	{
		const unsigned char* row = &rows[stride * y];
		if (row[0] > 4) { filters_valid = false; break; }
		for (int i = 0; i < w * 3; ++i)
		{
			int left = i >= 3 ? now[i - 3] : 0, up = before[i], corner = i >= 3 ? before[i - 3] : 0, predicted = 0;
			if (row[0] == 1) predicted = left;
			else if (row[0] == 2) predicted = up;
			else if (row[0] == 3) predicted = (left + up) / 2;
			else if (row[0] == 4)
			{
				int p = left + up - corner, pa = abs(p - left), pb = abs(p - up), pc = abs(p - corner);
				predicted = (pa <= pb && pa <= pc) ? left : (pb <= pc ? up : corner);
			}
			now[i] = (unsigned char)(row[1 + i] + predicted);
		}
		for (int x = 0; x < w; ++x)
		{
			unsigned c = image[(size_t)y * w + x];
			if (now[x * 3] != ((c >> 16) & 0xFF) || now[x * 3 + 1] != ((c >> 8) & 0xFF) || now[x * 3 + 2] != (c & 0xFF)) same_picture = false;
		}
		before = now;
	}
	CHECK(filters_valid); CHECK(same_picture);
	// Flat areas and patterns must shrink: the writer is not just storing bytes.
	CHECK(file.size() < (size_t)w * h * 3 * 3 / 4);
}

// ---------------------------------------------------------------------------------------------
// Theme
// ---------------------------------------------------------------------------------------------
static void colour_helpers()
{
	CHECK(Mix(0xFF102030, 0x80FFFFFF, 0) == 0xFF102030);
	CHECK(Mix(0xFF102030, 0x80FFFFFF, 1) == 0x80FFFFFF);
	CHECK(Mix(0xFF000000, 0xFFFFFFFF, 0.5f) == 0xFF808080);
	CHECK(Mix(0x00000000, 0xFF204060, 0.5f) == 0x80102030);
	CHECK(Mix(0xFF102030, 0x80FFFFFF, -1) == 0xFF102030);
	CHECK(Mix(0xFF102030, 0x80FFFFFF, 2) == 0x80FFFFFF);

	CHECK(WithAlpha(0xFF123456, 0.5f) == 0x80123456);
	CHECK(WithAlpha(0x80FFFFFF, 0.5f) == 0x40FFFFFF);
	CHECK(WithAlpha(0xFF123456, 0) == 0x00123456);
	CHECK(WithAlpha(0xFF123456, 1) == 0xFF123456);
	CHECK(WithAlpha(0x80123456, 7) == 0x80123456);

	// The ramp of spec 12: blue at rest, pale blue at 3.5, near white at 7, peach at 10, orange from 13 m/s.
	CHECK(SpeedColor(0) == 0xFF4D8DFF);
	CHECK(SpeedColor(7) == 0xFFEEF3F8);
	CHECK(SpeedColor(13) == 0xFFFF8A3D);
	CHECK(SpeedColor(-3) == 0xFF4D8DFF);
	CHECK(SpeedColor(40) == 0xFFFF8A3D);
	CHECK(SpeedColor(1.75f) == Mix(0xFF4D8DFF, 0xFF86B2FF, 0.5f));
	CHECK(SpeedColor(8.5f) == Mix(0xFFEEF3F8, 0xFFFFC08A, 0.5f));
	CHECK(SpeedColor(6.5f) != SpeedColor(11.f) && SpeedColor(6.5f) != 0xFFFFFFFF);          // an ordinary run and a strafe chain differ
}

// The log of a draw list: texts with their place, clip and glyph box; fills and strokes with their
// box cut to the clip and the colour asked for; nothing that is not drawn; Clear empties it.
static void draw_log_records_texts_and_fills()
{
	SAtlas atlas; MakeFakeAtlas(atlas);
	CDrawList list(&atlas);
	SDrawLog log;
	list.Text(eFontSmall, 5, 5, kText, "unlogged");
	list.SetLog(&log);
	CHECK(log.texts.empty() && log.fills.empty());
	list.Text(eFontBody, 10.4f, 20.6f, kText, "AB C");
	CHECK(log.texts.size() == 1);
	if (log.texts.size() == 1)
	{
		const STextRun& t = log.texts[0];
		CHECK(t.text == "AB C" && t.x == 10.4f && t.y == 21 && t.font == eFontBody && t.size == 11 && t.color == kText);
		CHECK(close_to(t.w, 7.25f + 9.5f + 4 + 8) && t.h == 11);
		CHECK(t.ink.x0 == 11 && t.ink.y0 == 23 && t.ink.x1 == Snap(10.4f + 7.25f + 9.5f + 4) + 1 + 6 && t.ink.y1 == 32);   // the glyphs of the fake font: 6 by 9, 1 right and 2 down
		CHECK(t.clip.x0 == -kNoClip && t.clip.x1 == kNoClip);
		CHECK(TextUnclipped(t));
		const SRect around = { 10, 20, 40, 35 }, tight = { 12, 20, 40, 35 };
		CHECK(TextInside(t, around) && !TextInside(t, tight));
	}
	// TextIn that does not fit clips to its box: the run says so, and the helpers see it.
	list.TextIn(eFontSmall, MakeRect(100, 0, 20, 10), -1, 0, kAccent, "ABCDEFG");
	const STextRun* cut = FindText(log, "ABCDEFG");
	CHECK(cut && cut->clip.x0 == 100 && cut->clip.x1 == 120 && !TextUnclipped(*cut));
	list.TextIn(eFontSmall, MakeRect(200, 0, 100, 20), 1, 0, kAccent, "AB");
	const STextRun* right = FindText(log, "AB");
	CHECK(right && close_to(right->x, 300 - 16.75f) && TextUnclipped(*right));
	CHECK(FindTextContaining(log, "CDE") && FindTextContaining(log, "CDE")->text == "ABCDEFG" && FindText(log, "CDE") == 0);    // pointers into the log live until the next run
	CHECK(FindTextIn(log, "AB", MakeRect(250, 0, 60, 20)) == right && FindTextIn(log, "AB", MakeRect(0, 0, 60, 20)) == 0);
	// A text with an end, and an invisible one: both logged as asked.
	list.Text(eFontSmall, 0, 0, 0x00FFFFFF, "hidden", 0);
	list.Text(eFontSmall, 0, 0, kText, "partial text", 0);
	const char* s = "first second";
	list.Text(eFontSmall, 0, 50, kText, s, s + 5);
	CHECK(FindText(log, "hidden") && FindText(log, "first") && !FindText(log, "first second"));

	// Fills: a rect cut to the clip, a round rect, a circle, a line (stroke), an icon.
	const size_t before = log.fills.size();
	list.PushClip(MakeRect(0, 0, 50, 50));
	list.Rect(MakeRect(40, 40, 20, 20), kError);
	list.Rect(MakeRect(60, 60, 5, 5), kError);                   // outside the clip: not drawn, not logged
	list.PopClip();
	list.RoundRect(MakeRect(100, 100, 40, 20), 6, kWarning);
	list.Circle(200, 200, 5, kVerified);
	list.Line(10, 300, 110, 300, 2, kAccent);
	list.Icon(eIconPlay, 400, 400, 24, kText);
	list.Rect(MakeRect(0, 0, 5, 5), 0x00FF0000);                  // no alpha: nothing
	CHECK(log.fills.size() == before + 5);
	if (log.fills.size() == before + 5)
	{
		CHECK(same(log.fills[before].bounds, 40, 40, 50, 50) && log.fills[before].color == kError);
		CHECK(log.fills[before + 1].color == kWarning && same(log.fills[before + 1].bounds, 100, 100, 140, 120));
		CHECK(log.fills[before + 2].color == kVerified && BoxInside(log.fills[before + 2].bounds, MakeRect(194, 194, 12, 12)));
		CHECK(log.fills[before + 3].color == kAccent && log.fills[before + 3].bounds.x0 <= 10 && log.fills[before + 3].bounds.x1 >= 110 && BoxInside(log.fills[before + 3].bounds, MakeRect(8, 297, 104, 6)));
		CHECK(same(log.fills[before + 4].bounds, 388, 388, 412, 412) && log.fills[before + 4].color == kText);
		CHECK(log.fills[before + 4].layer > log.fills[before].layer);
	}
	CHECK(CountFills(log, kError, MakeRect(0, 0, 60, 60)) == 1 && CountFills(log, kError, MakeRect(0, 0, 45, 45)) == 0);
	CHECK(CountFillsMeeting(log, kError, MakeRect(0, 0, 45, 45)) == 1);
	// Thin strokes are logged with the colour asked for, not the faded one.
	list.Line(0, 500, 50, 500, 0.5f, kCatKeys);
	CHECK(CountFillsMeeting(log, kCatKeys, MakeRect(0, 490, 60, 20)) == 1);
	// Clear empties the log; without a log nothing is recorded.
	list.Clear();
	CHECK(log.texts.empty() && log.fills.empty());
	list.SetLog(0);
	list.Rect(MakeRect(0, 0, 5, 5), kError);
	list.Text(eFontSmall, 0, 0, kText, "x");
	CHECK(log.texts.empty() && log.fills.empty());
	// The ascent is the font's.
	CHECK(list.Ascent(eFontSmall) == atlas.font[eFontSmall].ascent && list.Ascent(eFontBig) == 11);
}

int main()
{
	run("rect_cuts", rect_cuts);
	run("snap_rounds_half_up", snap_rounds_half_up);
	run("rect_makes_one_quad_inside_the_clip", rect_makes_one_quad_inside_the_clip);
	run("clip_nests_by_intersection", clip_nests_by_intersection);
	run("text_width_of_fake_font", text_width_of_fake_font);
	run("text_snaps_pen_positions", text_snaps_pen_positions);
	run("text_in_aligns_and_clips", text_in_aligns_and_clips);
	run("icon_is_one_snapped_quad", icon_is_one_snapped_quad);
	run("shapes_cover_their_area", shapes_cover_their_area);
	run("long_polyline_is_split", long_polyline_is_split);
	run("fill_fades_tips_and_thin_shapes", fill_fades_tips_and_thin_shapes);
	run("icon_paths_read_to_the_end", icon_paths_read_to_the_end);
	run("atlas_from_fake_glyphs", atlas_from_fake_glyphs);
	run("atlas_scales_and_fails", atlas_scales_and_fails);
	run("atlas_tabular_figures", atlas_tabular_figures);
	run("soft_fills_whole_pixels", soft_fills_whole_pixels);
	run("soft_samples_the_atlas", soft_samples_the_atlas);
	run("soft_keeps_whole_pixel_edges_sharp", soft_keeps_whole_pixel_edges_sharp);
	run("png_holds_the_picture", png_holds_the_picture);
	run("colour_helpers", colour_helpers);
	run("draw_log_records_texts_and_fills", draw_log_records_texts_and_fills);
	return finish();
}
