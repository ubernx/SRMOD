#pragma once

// The draw list of the demo editor's interface toolkit: rectangles, rounded shapes, lines, arcs,
// icons and text are turned into indexed triangles that a renderer draws with one texture (the
// atlas), vertex colour and alpha blending. Definitions are in SrmUiDraw.inl.
//
// Conventions that every renderer of a draw list relies on (tests/srm_ui_soft.h is the reference):
// - Coordinates are device pixels, x to the right and y down, with the origin at the top-left
//   corner of the top-left pixel. The centre of pixel (i, j) is (i + 0.5, j + 0.5). A Direct3D 9
//   renderer subtracts 0.5 from both coordinates of every vertex.
// - Colours are 0xAARRGGBB with straight alpha. The colour of a pixel is the vertex colour
//   multiplied by the atlas texel (white with the coverage in its alpha); it is blended with
//   source alpha and one minus source alpha. Shapes without a picture use the atlas's white texel.
//   The atlas is filtered linearly and clamped at its border.
// - Edges are antialiased in the geometry: a shape ends in a fringe one pixel wide whose outer
//   vertices are transparent. No multisampling is needed. Edges that lie on whole pixels stay sharp.
// - A command is a run of triangles with one clip rectangle. Its indices are relative to its
//   first vertex, so 16 bits are enough: vertex = Vertices()[first_vertex + index].
// - The winding of triangles is not defined; a renderer draws both sides.

#include <string>
#include <vector>
#include "SrmUiTheme.h"

namespace srmui { namespace ui {

// A rectangle holds the points x0 <= x < x1, y0 <= y < y1. Inset with a negative d grows it; when
// nothing is left it collapses to its middle. Intersect of rectangles that do not meet has no area.
// A cut takes at most what is there.
struct SRect { float x0, y0, x1, y1; };
float Width(const SRect& r); float Height(const SRect& r); bool Contains(const SRect& r, float x, float y);
SRect Inset(const SRect& r, float d); SRect Intersect(const SRect& a, const SRect& b); SRect MakeRect(float x, float y, float w, float h);
SRect CutLeft(SRect& r, float w); SRect CutRight(SRect& r, float w); SRect CutTop(SRect& r, float h); SRect CutBottom(SRect& r, float h);   // carve a piece off r and return it
float Snap(float v);                                                                 // to a whole device pixel

struct SVertex { float x, y, u, v; Color color; };
// The clip is in whole device pixels. A list that was never clipped uses a rectangle of
// kNoClip in every direction; the renderer intersects every clip with its target.
// first_vertex and vertex_count are an addition to the plan's two fields: 16-bit indices cannot
// address a list of more than 65536 vertices, so they count from the command's first vertex.
struct SCommand { SRect clip; unsigned first_index, index_count; unsigned first_vertex, vertex_count; };
const unsigned kMaxCommandVertices = 16000;     // one command is one draw call of the game's renderer
const float kNoClip = 1000000.f;

enum EIcon { eIconToStart = 0, eIconStepBack, eIconPlay, eIconPause, eIconStepForward, eIconToEnd, eIconUndo, eIconRedo, eIconMenu, eIconCheck, eIconWarning, eIconError,
             eIconGate, eIconTimerSteps, eIconTimerMs, eIconAirborne, eIconGround, eIconLoadingStage, eIconKey, eIconLook, eIconPulse, eIconJump, eIconStrafeLeft,
             eIconStrafeRight, eIconInclude, eIconConsole, eIconLock, eIconCamera, eIconSnap, eIconSave, eIconLive, eIconClose, eIconPlus, eIconMinus, eIconText, eIconCount };

// A glyph is drawn as a rectangle of width by height pixels whose top-left corner is at
// (pen x + x_offset, top of the line + y_offset); the pen then moves by advance. The base line
// of a font is ascent below the top of the line. All of these are whole numbers of pixels.
struct SGlyph { float u0, v0, u1, v1, x_offset, y_offset, width, height, advance; };
struct SFont { float size, ascent, descent, line_height; SGlyph glyph[256]; };       // index: Windows-1251 code
// pixels: 0xAARRGGBB, white with the coverage in the alpha, row by row from the top.
// white_u, white_v: the middle of a block of opaque white texels. icon_uv: one square of
// icon_size texels per icon. scale: the interface scale the atlas was built for.
struct SAtlas { int width, height; std::vector<unsigned> pixels; float white_u, white_v; SFont font[eFontCount]; SRect icon_uv[eIconCount]; float icon_size; float scale; };

// What the calls draw:
// - A colour with no alpha draws nothing, and so does a shape that the current clip hides; neither
//   adds a command.
// - Rect is not antialiased and is cut to the clip. Everything else is antialiased.
// - A filled shape fades out at a tip too sharp for a mitre, and a shape thinner than a pixel is
//   drawn one pixel wide and fainter, as a thin line is. A polygon with more than a third of
//   kMaxCommandVertices corners is not drawn: callers split such polygons. Limit: the fade of a
//   thin shape uses its narrowest part for the whole polygon, so a shape thin in one part only
//   is drawn fainter everywhere.
// - RoundRectLine is a border: the line lies inside r, as a CSS border does.
// - Shadow darkens only the outside of r: from c at the edge to nothing after size pixels, a
//   quarter of size further down than up. The panel is drawn over it afterwards.
// - Line and Polyline have flat ends and mitred corners; a corner sharper than about 29 degrees
//   is cut off. A Line straight across or up with a whole thickness is moved by at most half a
//   pixel onto whole pixels, so callers that work in whole pixels get sharp lines. Lines thinner
//   than a pixel are drawn one pixel wide and fainter.
// - Ring and Arc are centred on the radius; Arc has round ends, and its angles are radians,
//   clockwise from up.
// - Icon: the square's corner is snapped to a pixel. An icon is sharpest at size = icon_size
//   of the atlas (24 at the reference height); other sizes are filtered.
// - Text draws one line of Windows-1251 text, every glyph texel for pixel at a whole pixel. The
//   returned x and TextWidth are not rounded. TextIn places the line box (LineHeight) in r and
//   clips only when the text does not fit.
//
// A log of what a list draws, for tests (SetLog): every Text call (also one that draws nothing)
// gives a text run: the string as given, the pen's start and the top of its line box after
// alignment (x, y), the font's size, the colour, the clip in force, the font, the advance width and
// line height (w, h) and ink, the box of its glyphs' pictures (no width when it has none). Every
// filled or stroked shape and every icon that is drawn gives a fill run: its bounding box cut to
// the clip, and the colour it was asked for. layer counts the runs of both kinds in the order they
// were drawn. Clear empties the log too. With no log set the cost is one pointer test per call.
struct STextRun { std::string text; float x, y, size; Color color; SRect clip; EFont font; float w, h; SRect ink; int layer; };
struct SFillRun { SRect bounds; Color color; int layer; };
struct SDrawLog { std::vector<STextRun> texts; std::vector<SFillRun> fills; };

class CDrawList {
public:
	explicit CDrawList(const SAtlas* atlas = 0);
	void SetAtlas(const SAtlas* atlas);
	void SetLog(SDrawLog* log);          // 0: no log
	void Clear();
	void PushClip(const SRect& r);       // intersected with the current clip
	void PopClip();
	void Rect(const SRect& r, Color c);
	void RoundRect(const SRect& r, float radius, Color c);                           // antialiased by a one-pixel feather in the geometry
	void RoundRectLine(const SRect& r, float radius, float thickness, Color c);
	void Shadow(const SRect& r, float radius, float size, Color c);                  // soft drop shadow under a panel
	void Line(float x0, float y0, float x1, float y1, float thickness, Color c);
	void Polyline(const float* xy, int count, float thickness, Color c, bool closed);
	void Triangle(float x0, float y0, float x1, float y1, float x2, float y2, Color c);
	void ConvexFill(const float* xy, int count, Color c);                            // either winding
	void Circle(float cx, float cy, float radius, Color c);
	void Ring(float cx, float cy, float radius, float thickness, Color c);
	void Arc(float cx, float cy, float radius, float angle0, float angle1, float thickness, Color c);   // radians, clockwise from up
	void Icon(EIcon icon, float cx, float cy, float size, Color c);
	float Text(EFont font, float x, float y_top, Color c, const char* text, const char* end = 0);       // returns the x after the last glyph; pen positions snapped to pixels
	void TextIn(EFont font, const SRect& r, int align_x, int align_y, Color c, const char* text);        // -1 left or top, 0 centre, 1 right or bottom; the line box is placed in r, and clipped to r only when it does not fit
	float TextWidth(EFont font, const char* text, const char* end = 0) const;
	float LineHeight(EFont font) const;
	float Ascent(EFont font) const;      // the base line's distance from the top of the line box
	SRect TextInk(EFont font, const char* text) const;    // the box of the glyphs' pictures, from the pen's start and the top of the line box (no width when there are none)
	const std::vector<SVertex>& Vertices() const; const std::vector<unsigned short>& Indices() const; const std::vector<SCommand>& Commands() const;
	void FadeFrom(size_t first_vertex, float alpha);     // multiplies the opacity of the vertices from first_vertex on (disabled widgets)
	// A command never holds more than kMaxCommandVertices vertices; a new command is started before that.

private:
	enum ECap { eCapFlat = 0, eCapRound };
	const SRect& Clip() const;
	bool Visible(float x0, float y0, float x1, float y1) const;                      // does the box touch the current clip
	unsigned Reserve(unsigned vertex_count, unsigned index_count);                   // returns the index, relative to the command, of the first new vertex
	void Quad(const SRect& r, float u0, float v0, float u1, float v1, Color c);
	void Fill(const float* xy, int count, Color c);
	void Stroke(const float* xy, int count, float thickness, Color c, bool closed, ECap cap);
	void StrokeRoundEnd(float x, float y, float dir_x, float dir_y, float half_in, Color c);
	void PathArc(float cx, float cy, float radius, float angle0, float angle1, int segments);
	void PathRoundRect(const SRect& r, float radius, int corner_segments);
	void LogFill(float x0, float y0, float x1, float y1, Color c);                  // a fill run, when a log is set

	const SAtlas* m_atlas;
	SDrawLog* m_log;
	std::vector<SVertex> m_vertices;
	std::vector<unsigned short> m_indices;
	std::vector<SCommand> m_commands;
	std::vector<SRect> m_clips;
	std::vector<float> m_path;       // scratch: the outline that a shape is filled or stroked from
	std::vector<float> m_work;       // scratch of Fill and Stroke: cleaned points and what is derived from them
};

}}
