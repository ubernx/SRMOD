#pragma once

// Helpers shared by the standalone unit tests of the TAS editor's front end: the check macro and
// the test runner, a fake atlas built without GDI, checks of draw lists, and builders of
// synthetic input. A test file includes the .inl files it needs first, then this header.

#include <stdio.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include "ui/TasUiDraw.h"
#include "ui/TasUiContext.h"

namespace tas_test {

using namespace tased::ui;

static int g_fail = 0;          // failed checks of the whole run
static int g_test_fail = 0;     // failed checks of the running test

inline void check(bool ok, const char* what, int line)
{
	if (ok) return;
	printf("  FAIL line %d: %s\n", line, what);
	++g_test_fail;
}

inline void run(const char* name, void (*test)())
{
	g_test_fail = 0;
	test();
	printf("%s: %s\n", g_test_fail ? "FAIL" : "ok", name);
	g_fail += g_test_fail;
}

// The end of main: prints "all ok" or the number of failed checks, and gives the exit code.
inline int finish()
{
	if (g_fail)
	{
		printf("FAILED: %d checks\n", g_fail);
		return 1;
	}
	printf("all ok\n");
	return 0;
}

inline bool close_to(float a, float b, float eps = 1e-3f) { return fabsf(a - b) <= eps; }
inline bool same(const SRect& r, float x0, float y0, float x1, float y1) { return r.x0 == x0 && r.y0 == y0 && r.x1 == x1 && r.y1 == y1; }

// ---------------------------------------------------------------------------------------------
// A fake atlas, built without GDI: every glyph is a 6 by 9 block, 'A' advances by 7.25, 'B' by
// 9.5, a space by 4 and has no picture, every other code by 8. Line heights are 10, 11, 12 and 13.
// ---------------------------------------------------------------------------------------------
inline void MakeFakeAtlas(SAtlas& atlas)
{
	atlas.width = 64; atlas.height = 64;
	atlas.pixels.assign(64 * 64, 0xFFFFFFFF);
	atlas.white_u = 0.5f / 64; atlas.white_v = 0.5f / 64;
	atlas.icon_size = 24; atlas.scale = 1;
	for (int f = 0; f < eFontCount; ++f)
	{
		SFont& font = atlas.font[f];
		font.size = 10.f + f; font.ascent = 8.f + f; font.descent = 2; font.line_height = 10.f + f;
		for (int c = 0; c < 256; ++c)
		{
			SGlyph& g = font.glyph[c];
			memset(&g, 0, sizeof(g));
			if (c < 32) continue;
			g.advance = (c == ' ') ? 4.f : (c == 'A') ? 7.25f : (c == 'B') ? 9.5f : 8.f;
			if (c == ' ') continue;
			g.u0 = (c % 16) / 16.f; g.v0 = (c / 16) / 16.f; g.u1 = g.u0 + 6 / 64.f; g.v1 = g.v0 + 9 / 64.f;
			g.x_offset = 1; g.y_offset = 2; g.width = 6; g.height = 9;
		}
	}
	for (int i = 0; i < eIconCount; ++i)
	{
		SRect uv = { i / 64.f, 0.5f, (i + 1) / 64.f, 0.75f };
		atlas.icon_uv[i] = uv;
	}
}

// What a list is made of: commands that follow each other, indices inside their command.
inline bool ListIsValid(const CDrawList& list)
{
	const std::vector<SCommand>& commands = list.Commands();
	unsigned next_index = 0, next_vertex = 0;
	for (size_t k = 0; k < commands.size(); ++k)
	{
		const SCommand& c = commands[k];
		if (c.first_index != next_index || c.first_vertex != next_vertex) return false;
		if (c.index_count == 0 || c.index_count % 3 != 0 || c.vertex_count == 0 || c.vertex_count > kMaxCommandVertices) return false;
		if (c.first_index + c.index_count > list.Indices().size() || c.first_vertex + c.vertex_count > list.Vertices().size()) return false;
		for (unsigned i = 0; i < c.index_count; ++i)
			if (list.Indices()[c.first_index + i] >= c.vertex_count) return false;
		next_index += c.index_count; next_vertex += c.vertex_count;
	}
	return next_index == list.Indices().size() && next_vertex == list.Vertices().size();
}

inline SRect Bounds(const CDrawList& list, size_t first_vertex = 0)
{
	SRect b = { 1e30f, 1e30f, -1e30f, -1e30f };
	for (size_t i = first_vertex; i < list.Vertices().size(); ++i)
	{
		const SVertex& v = list.Vertices()[i];
		if (v.x < b.x0) b.x0 = v.x; if (v.x > b.x1) b.x1 = v.x;
		if (v.y < b.y0) b.y0 = v.y; if (v.y > b.y1) b.y1 = v.y;
	}
	return b;
}

// ---------------------------------------------------------------------------------------------
// What a list drew, read from its log (CDrawList::SetLog): texts by their string, whether a text
// lies whole inside a rectangle and inside its own clip (a clipped text does not), fills by colour.
// ---------------------------------------------------------------------------------------------
inline bool BoxInside(const SRect& inner, const SRect& outer)
{
	return inner.x0 >= outer.x0 && inner.y0 >= outer.y0 && inner.x1 <= outer.x1 && inner.y1 <= outer.y1;
}

inline bool BoxesMeet(const SRect& a, const SRect& b)
{
	return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1;
}

// The first text run whose string is text (exact) or holds it (containing); 0 when there is none.
inline const STextRun* FindText(const SDrawLog& log, const char* text)
{
	for (size_t i = 0; i < log.texts.size(); ++i) if (log.texts[i].text == text) return &log.texts[i];
	return 0;
}

inline const STextRun* FindTextContaining(const SDrawLog& log, const char* text)
{
	for (size_t i = 0; i < log.texts.size(); ++i) if (log.texts[i].text.find(text) != std::string::npos) return &log.texts[i];
	return 0;
}

// A text run with the string text whose glyphs lie inside r; 0 when there is none.
inline const STextRun* FindTextIn(const SDrawLog& log, const char* text, const SRect& r)
{
	for (size_t i = 0; i < log.texts.size(); ++i)
		if (log.texts[i].text == text && BoxInside(log.texts[i].ink, r)) return &log.texts[i];
	return 0;
}

// The glyphs of the run are inside its clip: nothing of it is cut off.
inline bool TextUnclipped(const STextRun& t) { return BoxInside(t.ink, t.clip); }

// The glyphs of the run are inside r and inside its clip.
inline bool TextInside(const STextRun& t, const SRect& r) { return BoxInside(t.ink, r) && TextUnclipped(t); }

// Fills of exactly the colour c whose box lies inside r.
inline int CountFills(const SDrawLog& log, Color c, const SRect& r)
{
	int n = 0;
	for (size_t i = 0; i < log.fills.size(); ++i) if (log.fills[i].color == c && BoxInside(log.fills[i].bounds, r)) ++n;
	return n;
}

// Fills of exactly the colour c whose box meets r.
inline int CountFillsMeeting(const SDrawLog& log, Color c, const SRect& r)
{
	int n = 0;
	for (size_t i = 0; i < log.fills.size(); ++i) if (log.fills[i].color == c && BoxesMeet(log.fills[i].bounds, r)) ++n;
	return n;
}

// ---------------------------------------------------------------------------------------------
// Synthetic input for the toolkit's context: a frame at the reference size with the pointer at
// (x, y) and nothing pressed; the builders below add to it.
// ---------------------------------------------------------------------------------------------
inline SInput MakeInput(float x, float y, double time)
{
	SInput in;
	memset(&in, 0, sizeof(in));
	in.mouse_x = x; in.mouse_y = y; in.mouse_valid = true;
	in.time = time;
	in.screen_w = 1920; in.screen_h = 1080; in.scale = 1;
	return in;
}

inline SInput& Hold(SInput& in, int button = 0) { in.down[button] = true; return in; }
inline SInput& Press(SInput& in, int button = 0) { in.down[button] = true; in.pressed[button] = true; return in; }
inline SInput& Release(SInput& in, int button = 0) { in.down[button] = false; in.released[button] = true; return in; }
inline SInput& Key(SInput& in, EKey key) { if (in.key_count < 8) { in.key_text_at[in.key_count] = (int)strlen(in.text); in.keys[in.key_count++] = key; } return in; }
inline SInput& Type(SInput& in, const char* text)
{
	size_t n = strlen(in.text);                                  // typed after what is there already
	for (size_t i = 0; text[i] && n + 1 < sizeof(in.text); ++i, ++n) in.text[n] = text[i];
	in.text[n] = 0;
	return in;
}

}   // namespace tas_test

#define CHECK(cond) tas_test::check((cond), #cond, __LINE__)
