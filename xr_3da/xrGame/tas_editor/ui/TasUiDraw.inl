// Definitions of TasUiTheme.h and TasUiDraw.h. Compiled once per program: by the game module
// through TasEdFrontendUnit.cpp, by a standalone tool through its only source file.

#include <math.h>
#include "TasUiDraw.h"

namespace tased { namespace ui {

namespace draw_detail {

const float kPi = 3.14159265358979f;
const float kArcTolerance = 0.08f;      // an arc and the polygon that stands for it differ by at most this many pixels
const float kMiterLimit = 4.f;          // a corner is offset by at most this many half widths; a sharper one is cut off
const float kSamePoint = 0.001f;        // points closer than this are one point
const int   kShadowRings = 5;
const SRect kEverything = { -kNoClip, -kNoClip, kNoClip, kNoClip };

inline float Clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
inline Color Faded(Color c) { return c & 0x00FFFFFF; }      // the same colour, fully transparent

inline void Set(SVertex& vertex, float x, float y, float u, float v, Color c)
{
	vertex.x = x; vertex.y = y; vertex.u = u; vertex.v = v; vertex.color = c;
}

// The number of straight pieces that stand for an arc of the given radius and angle.
inline int ArcSegments(float radius, float span)
{
	float step = kPi / 6;                                    // at least twelve pieces per turn
	if (radius > kArcTolerance)
	{
		float fine = 2 * acosf(1 - kArcTolerance / radius);
		if (fine < step) step = fine;
	}
	if (step < kPi / 180) step = kPi / 180;                  // at most 360 pieces per turn
	int n = (int)ceilf(span / step - 0.001f);
	return n < 1 ? 1 : n;
}

// Copies an outline without the points that repeat their predecessor; returns the number kept.
inline int CleanPath(const float* xy, int count, bool closed, std::vector<float>& out)
{
	out.clear();
	for (int i = 0; i < count; ++i)
	{
		float x = xy[i * 2], y = xy[i * 2 + 1];
		size_t n = out.size();
		if (n >= 2 && fabsf(out[n - 2] - x) < kSamePoint && fabsf(out[n - 1] - y) < kSamePoint) continue;
		out.push_back(x); out.push_back(y);
	}
	if (closed)
		while (out.size() >= 4 && fabsf(out[0] - out[out.size() - 2]) < kSamePoint && fabsf(out[1] - out[out.size() - 1]) < kSamePoint)
			out.resize(out.size() - 2);
	return (int)out.size() / 2;
}

// The offset of a corner between two edges with the unit normals a and b: one unit along each
// normal. FALSE when the corner is too sharp for that; the offset is then cut to the limit.
inline bool Miter(float ax, float ay, float bx, float by, float& out_x, float& out_y)
{
	float mx = (ax + bx) * 0.5f, my = (ay + by) * 0.5f;
	float length2 = mx * mx + my * my;
	if (length2 * kMiterLimit * kMiterLimit >= 1)
	{
		out_x = mx / length2; out_y = my / length2;
		return true;
	}
	if (length2 < 1e-6f) { out_x = bx; out_y = by; return false; }       // the path turns back on itself
	float scale = kMiterLimit / sqrtf(length2);
	out_x = mx * scale; out_y = my * scale;
	return false;
}

inline void PushSection(std::vector<float>& work, float x, float y, float offset_x, float offset_y, float visible)
{
	work.push_back(x); work.push_back(y); work.push_back(offset_x); work.push_back(offset_y); work.push_back(visible);
}

}   // namespace draw_detail

// ---------------------------------------------------------------------------------------------
// Theme
// ---------------------------------------------------------------------------------------------
Color WithAlpha(Color c, float alpha01)
{
	float alpha = (float)(c >> 24) * draw_detail::Clamp01(alpha01);
	return (c & 0x00FFFFFF) | ((unsigned)(alpha + 0.5f) << 24);
}

Color Mix(Color a, Color b, float t)
{
	t = draw_detail::Clamp01(t);
	Color out = 0;
	for (int shift = 0; shift < 32; shift += 8)
	{
		float from = (float)((a >> shift) & 0xFF), to = (float)((b >> shift) & 0xFF);
		out |= (unsigned)(from + (to - from) * t + 0.5f) << shift;
	}
	return out;
}

Color SpeedColor(float horizontal_speed)
{
	if (!(horizontal_speed > kSpeedStopAt[0])) return kSpeedStopColor[0];
	for (int i = 1; i < kSpeedStops; ++i)
		if (horizontal_speed < kSpeedStopAt[i])
			return Mix(kSpeedStopColor[i - 1], kSpeedStopColor[i], (horizontal_speed - kSpeedStopAt[i - 1]) / (kSpeedStopAt[i] - kSpeedStopAt[i - 1]));
	return kSpeedStopColor[kSpeedStops - 1];
}

// ---------------------------------------------------------------------------------------------
// Rectangles
// ---------------------------------------------------------------------------------------------
float Width(const SRect& r) { return r.x1 - r.x0; }
float Height(const SRect& r) { return r.y1 - r.y0; }
bool Contains(const SRect& r, float x, float y) { return x >= r.x0 && x < r.x1 && y >= r.y0 && y < r.y1; }

SRect Inset(const SRect& r, float d)
{
	SRect out = { r.x0 + d, r.y0 + d, r.x1 - d, r.y1 - d };
	if (out.x1 < out.x0) out.x0 = out.x1 = (r.x0 + r.x1) * 0.5f;       // nothing is left: collapse to the middle
	if (out.y1 < out.y0) out.y0 = out.y1 = (r.y0 + r.y1) * 0.5f;
	return out;
}

SRect Intersect(const SRect& a, const SRect& b)
{
	SRect out = { a.x0 > b.x0 ? a.x0 : b.x0, a.y0 > b.y0 ? a.y0 : b.y0, a.x1 < b.x1 ? a.x1 : b.x1, a.y1 < b.y1 ? a.y1 : b.y1 };
	if (out.x1 < out.x0) out.x1 = out.x0;
	if (out.y1 < out.y0) out.y1 = out.y0;
	return out;
}

SRect MakeRect(float x, float y, float w, float h)
{
	SRect out = { x, y, x + w, y + h };
	return out;
}

SRect CutLeft(SRect& r, float w)
{
	float room = r.x1 - r.x0;
	float cut = (w > room ? room : w); if (cut < 0) cut = 0;
	SRect piece = { r.x0, r.y0, r.x0 + cut, r.y1 };
	r.x0 = piece.x1;
	return piece;
}

SRect CutRight(SRect& r, float w)
{
	float room = r.x1 - r.x0;
	float cut = (w > room ? room : w); if (cut < 0) cut = 0;
	SRect piece = { r.x1 - cut, r.y0, r.x1, r.y1 };
	r.x1 = piece.x0;
	return piece;
}

SRect CutTop(SRect& r, float h)
{
	float room = r.y1 - r.y0;
	float cut = (h > room ? room : h); if (cut < 0) cut = 0;
	SRect piece = { r.x0, r.y0, r.x1, r.y0 + cut };
	r.y0 = piece.y1;
	return piece;
}

SRect CutBottom(SRect& r, float h)
{
	float room = r.y1 - r.y0;
	float cut = (h > room ? room : h); if (cut < 0) cut = 0;
	SRect piece = { r.x0, r.y1 - cut, r.x1, r.y1 };
	r.y1 = piece.y0;
	return piece;
}

float Snap(float v) { return floorf(v + 0.5f); }

// ---------------------------------------------------------------------------------------------
// Draw list: state
// ---------------------------------------------------------------------------------------------
CDrawList::CDrawList(const SAtlas* atlas) : m_atlas(atlas), m_log(0) {}

void CDrawList::SetAtlas(const SAtlas* atlas) { m_atlas = atlas; }
void CDrawList::SetLog(SDrawLog* log) { m_log = log; }

void CDrawList::Clear()
{
	m_vertices.clear(); m_indices.clear(); m_commands.clear(); m_clips.clear();
	if (m_log) { m_log->texts.clear(); m_log->fills.clear(); }
}

void CDrawList::LogFill(float x0, float y0, float x1, float y1, Color c)
{
	const SRect box = { x0, y0, x1, y1 };
	const SRect cut = Intersect(box, Clip());
	if (cut.x1 <= cut.x0 || cut.y1 <= cut.y0) return;
	SFillRun run = { cut, c, (int)(m_log->texts.size() + m_log->fills.size()) };
	m_log->fills.push_back(run);
}

const std::vector<SVertex>& CDrawList::Vertices() const { return m_vertices; }
const std::vector<unsigned short>& CDrawList::Indices() const { return m_indices; }
const std::vector<SCommand>& CDrawList::Commands() const { return m_commands; }

void CDrawList::FadeFrom(size_t first_vertex, float alpha)
{
	for (size_t i = first_vertex; i < m_vertices.size(); ++i)
	{
		const Color c = m_vertices[i].color;
		const unsigned a = (unsigned)((float)(c >> 24) * alpha + 0.5f);
		m_vertices[i].color = (c & 0x00FFFFFFu) | ((a > 255u ? 255u : a) << 24);
	}
}

const SRect& CDrawList::Clip() const { return m_clips.empty() ? draw_detail::kEverything : m_clips.back(); }

void CDrawList::PushClip(const SRect& r)
{
	SRect whole = { Snap(r.x0), Snap(r.y0), Snap(r.x1), Snap(r.y1) };
	m_clips.push_back(Intersect(whole, Clip()));
}

void CDrawList::PopClip()
{
	if (!m_clips.empty()) m_clips.pop_back();
}

bool CDrawList::Visible(float x0, float y0, float x1, float y1) const
{
	const SRect& clip = Clip();
	return clip.x1 > clip.x0 && clip.y1 > clip.y0 && x0 < clip.x1 && x1 > clip.x0 && y0 < clip.y1 && y1 > clip.y0;
}

// Makes room for a piece of geometry in the command that is being filled, or starts a new command
// when the clip has changed or the command is full. The new vertices and indices are the last ones
// of the two arrays; the returned number is what the first new vertex's index is.
unsigned CDrawList::Reserve(unsigned vertex_count, unsigned index_count)
{
	const SRect& clip = Clip();
	bool start = m_commands.empty();
	if (!start)
	{
		const SCommand& last = m_commands.back();
		start = last.vertex_count + vertex_count > kMaxCommandVertices
			|| last.clip.x0 != clip.x0 || last.clip.y0 != clip.y0 || last.clip.x1 != clip.x1 || last.clip.y1 != clip.y1;
	}
	if (start)
	{
		SCommand command = { clip, (unsigned)m_indices.size(), 0, (unsigned)m_vertices.size(), 0 };
		m_commands.push_back(command);
	}
	SCommand& command = m_commands.back();
	unsigned base = command.vertex_count;
	command.vertex_count += vertex_count;
	command.index_count += index_count;
	m_vertices.resize(m_vertices.size() + vertex_count);
	m_indices.resize(m_indices.size() + index_count);
	return base;
}

void CDrawList::Quad(const SRect& r, float u0, float v0, float u1, float v1, Color c)
{
	unsigned base = Reserve(4, 6);
	SVertex* vertex = &m_vertices[m_vertices.size() - 4];
	draw_detail::Set(vertex[0], r.x0, r.y0, u0, v0, c);
	draw_detail::Set(vertex[1], r.x1, r.y0, u1, v0, c);
	draw_detail::Set(vertex[2], r.x1, r.y1, u1, v1, c);
	draw_detail::Set(vertex[3], r.x0, r.y1, u0, v1, c);
	unsigned short* index = &m_indices[m_indices.size() - 6];
	index[0] = (unsigned short)base;       index[1] = (unsigned short)(base + 1); index[2] = (unsigned short)(base + 2);
	index[3] = (unsigned short)base;       index[4] = (unsigned short)(base + 2); index[5] = (unsigned short)(base + 3);
}

// ---------------------------------------------------------------------------------------------
// Draw list: filled shapes
// ---------------------------------------------------------------------------------------------
void CDrawList::Rect(const SRect& r, Color c)
{
	if (!(c >> 24)) return;
	SRect q = Intersect(r, Clip());
	if (q.x1 <= q.x0 || q.y1 <= q.y0) return;
	float u = m_atlas ? m_atlas->white_u : 0, v = m_atlas ? m_atlas->white_v : 0;
	Quad(q, u, v, u, v, c);
	if (m_log) LogFill(q.x0, q.y0, q.x1, q.y1, c);
}

// A convex polygon with an antialiased edge: the opaque inside ends half a pixel before the
// outline, and a fringe fades to nothing half a pixel beyond it. Sharp tips fade out, and a shape
// thinner than a pixel becomes fainter instead of heavier.
void CDrawList::Fill(const float* xy, int count, Color c)
{
	using namespace draw_detail;
	if (count < 3 || !(c >> 24)) return;
	int n = CleanPath(xy, count, true, m_work);
	if (n < 3 || (unsigned)n * 3 > kMaxCommandVertices) return;           // more corners than one command surely holds: not drawn (limit: the caller splits it)

	float x0 = m_work[0], y0 = m_work[1], x1 = x0, y1 = y0;
	double area2 = 0;
	for (int i = 0; i < n; ++i)
	{
		int j = (i + 1 == n) ? 0 : i + 1;
		float px = m_work[i * 2], py = m_work[i * 2 + 1];
		if (px < x0) x0 = px; if (px > x1) x1 = px; if (py < y0) y0 = py; if (py > y1) y1 = py;
		area2 += (double)px * m_work[j * 2 + 1] - (double)m_work[j * 2] * py;
	}
	if (area2 == 0 || !Visible(x0 - kMiterLimit, y0 - kMiterLimit, x1 + kMiterLimit, y1 + kMiterLimit)) return;
	if (m_log) LogFill(x0, y0, x1, y1, c);
	float outside = area2 > 0 ? 1.f : -1.f;

	// After the points: the unit normal of every edge, pointing out of the shape, the outer and the
	// inner corner offsets, whether a corner is cut off, and the first faded vertex of every corner.
	m_work.resize(n * 10);
	float* point = &m_work[0];
	float* normal = point + n * 2;
	float* offset = point + n * 4;
	float* inner = point + n * 6;
	float* sharp = point + n * 8;
	float* first_out = point + n * 9;
	for (int i = 0; i < n; ++i)
	{
		int j = (i + 1 == n) ? 0 : i + 1;
		float dx = point[j * 2] - point[i * 2], dy = point[j * 2 + 1] - point[i * 2 + 1];
		float length = sqrtf(dx * dx + dy * dy);
		normal[i * 2] = outside * dy / length; normal[i * 2 + 1] = -outside * dx / length;
	}
	// The inner corner takes the true mitre, so the opaque core of a sharp tip starts where the
	// shape is about a pixel wide and the fringe fades the tip out. The outer corner takes the mitre
	// too; a corner too sharp for it is cut off flat by two faded vertices, one square to each edge,
	// as Stroke cuts it.
	unsigned sharp_corners = 0;
	for (int i = 0; i < n; ++i)
	{
		int before = (i == 0) ? n - 1 : i - 1;
		float ax = normal[before * 2], ay = normal[before * 2 + 1], bx = normal[i * 2], by = normal[i * 2 + 1];
		float mx = (ax + bx) * 0.5f, my = (ay + by) * 0.5f, length2 = mx * mx + my * my;
		sharp[i] = Miter(ax, ay, bx, by, offset[i * 2], offset[i * 2 + 1]) ? 0.f : 1.f;
		if (sharp[i] > 0) ++sharp_corners;
		if (length2 < 1e-6f) { inner[i * 2] = bx; inner[i * 2 + 1] = by; }
		else { inner[i * 2] = mx / length2; inner[i * 2 + 1] = my / length2; }
	}
	// How far the core can be inset before one of its edges turns over: the inner edge from corner
	// i to corner j is the edge minus inset * (inner j - inner i), so it shrinks linearly. A shape
	// thinner than a pixel has room for less than half a pixel. It is then drawn as a ridge: the
	// core shrinks to a line, the fringe reaches one pixel beyond it, and the alpha is the width
	// (twice the room), so the coverage across it is its width wherever it lies on the pixels, as
	// for a thin Stroke.
	// Limit: one inset for the whole polygon, so a shape thin in one part only is faded as a whole.
	float inset = 0.5f;
	for (int i = 0; i < n; ++i)
	{
		int j = (i + 1 == n) ? 0 : i + 1;
		float ex = point[j * 2] - point[i * 2], ey = point[j * 2 + 1] - point[i * 2 + 1];
		float length = sqrtf(ex * ex + ey * ey);
		float shrink = ((inner[j * 2] - inner[i * 2]) * ex + (inner[j * 2 + 1] - inner[i * 2 + 1]) * ey) / length;
		if (shrink > 0 && length < inset * shrink) inset = length / shrink;
	}
	const float reach = 1 - inset;                                     // how far the faded corner lies beyond the outline
	if (inset < 0.5f) c = WithAlpha(c, inset * 2);
	if (!(c >> 24)) return;

	// The inside corners first, then the faded ones: one per corner, two at a cut-off corner (the
	// first square to the edge that arrives, the second square to the edge that leaves).
	float u = m_atlas ? m_atlas->white_u : 0, v = m_atlas ? m_atlas->white_v : 0;
	Color clear = Faded(c);
	const unsigned vertex_count = (unsigned)n * 2 + sharp_corners;
	const unsigned index_count = (unsigned)(n - 2) * 3 + (unsigned)n * 6 + sharp_corners * 3;
	unsigned base = Reserve(vertex_count, index_count);
	SVertex* vertex = &m_vertices[m_vertices.size() - vertex_count];
	unsigned short* index = &m_indices[m_indices.size() - index_count];
	unsigned next = (unsigned)n;
	for (int i = 0; i < n; ++i)
	{
		float px = point[i * 2], py = point[i * 2 + 1];
		Set(vertex[i], px - inner[i * 2] * inset, py - inner[i * 2 + 1] * inset, u, v, c);
		first_out[i] = (float)next;
		if (sharp[i] > 0)
		{
			int before = (i == 0) ? n - 1 : i - 1;
			Set(vertex[next++], px + normal[before * 2] * reach, py + normal[before * 2 + 1] * reach, u, v, clear);
			Set(vertex[next++], px + normal[i * 2] * reach, py + normal[i * 2 + 1] * reach, u, v, clear);
		}
		else
			Set(vertex[next++], px + offset[i * 2] * reach, py + offset[i * 2 + 1] * reach, u, v, clear);
	}
	for (int i = 1; i + 1 < n; ++i)
	{
		*index++ = (unsigned short)base; *index++ = (unsigned short)(base + i); *index++ = (unsigned short)(base + i + 1);
	}
	for (int i = 0; i < n; ++i)
	{
		int j = (i + 1 == n) ? 0 : i + 1;
		unsigned a = base + (unsigned)i, b = base + (unsigned)j;
		unsigned a_arrive = base + (unsigned)first_out[i], a_out = a_arrive + (sharp[i] > 0 ? 1 : 0), b_out = base + (unsigned)first_out[j];
		*index++ = (unsigned short)a; *index++ = (unsigned short)b; *index++ = (unsigned short)b_out;
		*index++ = (unsigned short)a; *index++ = (unsigned short)b_out; *index++ = (unsigned short)a_out;
		if (sharp[i] > 0)
		{
			*index++ = (unsigned short)a; *index++ = (unsigned short)a_arrive; *index++ = (unsigned short)a_out;
		}
	}
}

void CDrawList::ConvexFill(const float* xy, int count, Color c) { Fill(xy, count, c); }

void CDrawList::Triangle(float x0, float y0, float x1, float y1, float x2, float y2, Color c)
{
	const float xy[6] = { x0, y0, x1, y1, x2, y2 };
	Fill(xy, 3, c);
}

void CDrawList::PathArc(float cx, float cy, float radius, float angle0, float angle1, int segments)
{
	for (int i = 0; i <= segments; ++i)
	{
		float angle = angle0 + (angle1 - angle0) * (float)i / (float)segments;
		m_path.push_back(cx + radius * sinf(angle));
		m_path.push_back(cy - radius * cosf(angle));
	}
}

// The outline of a rounded rectangle, clockwise on the screen from the top-right corner.
void CDrawList::PathRoundRect(const SRect& r, float radius, int corner_segments)
{
	const float quarter = draw_detail::kPi * 0.5f;
	PathArc(r.x1 - radius, r.y0 + radius, radius, 0, quarter, corner_segments);
	PathArc(r.x1 - radius, r.y1 - radius, radius, quarter, quarter * 2, corner_segments);
	PathArc(r.x0 + radius, r.y1 - radius, radius, quarter * 2, quarter * 3, corner_segments);
	PathArc(r.x0 + radius, r.y0 + radius, radius, quarter * 3, quarter * 4, corner_segments);
}

void CDrawList::RoundRect(const SRect& r, float radius, Color c)
{
	float w = Width(r), h = Height(r);
	if (w <= 0 || h <= 0 || !(c >> 24)) return;
	float limit = (w < h ? w : h) * 0.5f;
	if (radius > limit) radius = limit;
	if (radius < 0.5f) { Rect(r, c); return; }
	if (!Visible(r.x0 - 1, r.y0 - 1, r.x1 + 1, r.y1 + 1)) return;
	m_path.clear();
	PathRoundRect(r, radius, draw_detail::ArcSegments(radius, draw_detail::kPi * 0.5f));
	Fill(&m_path[0], (int)m_path.size() / 2, c);
}

void CDrawList::Circle(float cx, float cy, float radius, Color c)
{
	using namespace draw_detail;
	if (radius <= 0 || !(c >> 24)) return;
	if (radius < 0.5f) { c = WithAlpha(c, radius * radius * 4); radius = 0.5f; }     // a speck keeps its weight
	if (!Visible(cx - radius - 1, cy - radius - 1, cx + radius + 1, cy + radius + 1)) return;
	int segments = ArcSegments(radius, kPi * 2);
	// The corners stand a little outside the circle, so that the polygon has the circle's area.
	float step = kPi * 2 / (float)segments;
	float corner = radius * sqrtf(step / sinf(step));
	m_path.clear();
	PathArc(cx, cy, corner, 0, kPi * 2 - step, segments - 1);
	Fill(&m_path[0], (int)m_path.size() / 2, c);
}

// The band of a shadow: opaque just inside the edge of the panel, fading out over size pixels,
// further below than above. The panel's own rectangle is not darkened, so glass stays clear.
void CDrawList::Shadow(const SRect& r, float radius, float size, Color c)
{
	using namespace draw_detail;
	float w = Width(r), h = Height(r);
	if (w <= 0 || h <= 0 || size <= 0 || !(c >> 24)) return;
	float drop = size * kShadowDrop;
	if (!Visible(r.x0 - size, r.y0 - size, r.x1 + size, r.y1 + size + drop)) return;
	if (m_log) LogFill(r.x0 - size, r.y0 - size, r.x1 + size, r.y1 + size + drop, c);
	float limit = (w < h ? w : h) * 0.5f;
	if (radius > limit) radius = limit;
	if (radius < 0) radius = 0;
	float inside = limit < 1 ? limit : 1;                    // the band starts this far inside the edge
	int segments = ArcSegments(radius + size, kPi * 0.5f);
	unsigned points = 4 * ((unsigned)segments + 1);
	unsigned vertex_count = points * kShadowRings, index_count = points * (kShadowRings - 1) * 6;
	float u = m_atlas ? m_atlas->white_u : 0, v = m_atlas ? m_atlas->white_v : 0;

	unsigned base = Reserve(vertex_count, index_count);
	size_t first_vertex = m_vertices.size() - vertex_count;
	for (int ring = 0; ring < kShadowRings; ++ring)
	{
		float t = (float)ring / (float)(kShadowRings - 1);
		float grow = -inside + t * (size + inside);
		SRect edge = { r.x0 - grow, r.y0 - grow + t * drop, r.x1 + grow, r.y1 + grow + t * drop };
		float edge_radius = radius + grow; if (edge_radius < 0) edge_radius = 0;
		m_path.clear();
		PathRoundRect(edge, edge_radius, segments);
		Color color = WithAlpha(c, (1 - t) * (1 - t));
		SVertex* vertex = &m_vertices[first_vertex + (size_t)ring * points];
		for (unsigned i = 0; i < points; ++i) Set(vertex[i], m_path[i * 2], m_path[i * 2 + 1], u, v, color);
	}
	unsigned short* index = &m_indices[m_indices.size() - index_count];
	for (unsigned ring = 0; ring + 1 < (unsigned)kShadowRings; ++ring)
		for (unsigned i = 0; i < points; ++i)
		{
			unsigned j = (i + 1 == points) ? 0 : i + 1;
			unsigned a = base + ring * points + i, b = base + ring * points + j;
			*index++ = (unsigned short)a; *index++ = (unsigned short)b; *index++ = (unsigned short)(b + points);
			*index++ = (unsigned short)a; *index++ = (unsigned short)(b + points); *index++ = (unsigned short)(a + points);
		}
}

// ---------------------------------------------------------------------------------------------
// Draw list: lines
// ---------------------------------------------------------------------------------------------

// A line through the points. Across the line the colour is opaque up to half a pixel before the
// edge and fades to nothing half a pixel beyond it; a line of one pixel is a ridge two pixels wide,
// which is exactly what a box filter makes of it. Corners are mitred, very sharp ones cut off.
// Flat ends are faded the same way along the line, round ends are fans. A path with more vertices
// than a command may hold is continued in the next command.
void CDrawList::Stroke(const float* xy, int count, float thickness, Color c, bool closed, ECap cap)
{
	using namespace draw_detail;
	if (count < 2 || thickness <= 0 || !(c >> 24)) return;
	int n = CleanPath(xy, count, closed, m_work);
	if (n < 2) return;
	if (n < 3) closed = false;
	const Color asked = c;
	if (thickness < 1) { c = WithAlpha(c, thickness); thickness = 1; }                // thinner than a pixel: fainter instead
	if (!(c >> 24)) return;
	float half_in = (thickness - 1) * 0.5f, half_out = half_in + 1;

	float x0 = m_work[0], y0 = m_work[1], x1 = x0, y1 = y0;
	for (int i = 1; i < n; ++i)
	{
		float px = m_work[i * 2], py = m_work[i * 2 + 1];
		if (px < x0) x0 = px; if (px > x1) x1 = px; if (py < y0) y0 = py; if (py > y1) y1 = py;
	}
	float reach = half_out * kMiterLimit;
	if (!Visible(x0 - reach, y0 - reach, x1 + reach, y1 + reach)) return;
	if (m_log) LogFill(x0 - half_out, y0 - half_out, x1 + half_out, y1 + half_out, asked);

	// A section is a cut across the line: a centre, the offset of one unit of width, and whether it
	// is visible (the outer cut of a flat end is not). Sections are appended to m_work behind the
	// points, five numbers each. A corner has one section, mitred; a corner too sharp for a mitre
	// has two, square to the segment before it and to the segment after it, and so is cut off flat.
	const bool flat_ends = !closed && cap == eCapFlat;
	const size_t section_base = (size_t)n * 2;
	m_work.reserve(section_base + ((size_t)n + 3) * 10);
	float first_dx = m_work[2] - m_work[0], first_dy = m_work[3] - m_work[1];                       // the first and the last segment of an open path
	float last_dx = m_work[(size_t)n * 2 - 2] - m_work[(size_t)n * 2 - 4], last_dy = m_work[(size_t)n * 2 - 1] - m_work[(size_t)n * 2 - 3];
	const float first_length = sqrtf(first_dx * first_dx + first_dy * first_dy), last_length = sqrtf(last_dx * last_dx + last_dy * last_dy);
	first_dx /= first_length; first_dy /= first_length; last_dx /= last_length; last_dy /= last_length;
	// A flat end is pulled in by half a pixel, and a transparent cut is added half a pixel beyond it.
	const float first_pull = flat_ends ? (first_length < 1 ? first_length * 0.5f : 0.5f) : 0;
	const float last_pull = flat_ends ? (last_length < 1 ? last_length * 0.5f : 0.5f) : 0;
	if (flat_ends) PushSection(m_work, m_work[0] - first_dx * first_pull, m_work[1] - first_dy * first_pull, -first_dy, first_dx, 0);
	for (int i = 0; i < n; ++i)
	{
		// The segments that arrive at and leave point i. An open path's ends have one of them only.
		const int before = (i > 0) ? i - 1 : (closed ? n - 1 : -1);
		const int after = (i + 1 < n) ? i + 1 : (closed ? 0 : -1);
		float px = m_work[(size_t)i * 2], py = m_work[(size_t)i * 2 + 1];
		float ax = 0, ay = 0, bx = 0, by = 0;
		if (before >= 0)
		{
			float dx = px - m_work[(size_t)before * 2], dy = py - m_work[(size_t)before * 2 + 1];
			float length = sqrtf(dx * dx + dy * dy);
			ax = -dy / length; ay = dx / length;
		}
		if (after >= 0)
		{
			float dx = m_work[(size_t)after * 2] - px, dy = m_work[(size_t)after * 2 + 1] - py;
			float length = sqrtf(dx * dx + dy * dy);
			bx = -dy / length; by = dx / length;
		}
		if (before < 0) { ax = bx; ay = by; px += first_dx * first_pull; py += first_dy * first_pull; }
		if (after < 0) { bx = ax; by = ay; px -= last_dx * last_pull; py -= last_dy * last_pull; }
		float mx, my;
		if (Miter(ax, ay, bx, by, mx, my)) PushSection(m_work, px, py, mx, my, 1);
		else { PushSection(m_work, px, py, ax, ay, 1); PushSection(m_work, px, py, bx, by, 1); }
	}
	if (flat_ends) PushSection(m_work, m_work[(size_t)n * 2 - 2] + last_dx * last_pull, m_work[(size_t)n * 2 - 1] + last_dy * last_pull, -last_dy, last_dx, 0);
	if (closed)
	{
		float again[5];
		for (int k = 0; k < 5; ++k) again[k] = m_work[section_base + k];                            // back to the first cut
		PushSection(m_work, again[0], again[1], again[2], again[3], again[4]);
	}
	const int sections = (int)((m_work.size() - section_base) / 5);

	float u = m_atlas ? m_atlas->white_u : 0, v = m_atlas ? m_atlas->white_v : 0;
	Color clear = Faded(c);
	const int bands = half_in > 0 ? 3 : 2;                             // a ridge has no opaque middle
	const int max_sections = (int)(kMaxCommandVertices / 4);
	for (int first = 0; first + 1 < sections; )
	{
		int last = first + max_sections - 1; if (last > sections - 1) last = sections - 1;
		int run = last - first + 1;
		unsigned vertex_count = (unsigned)run * 4, index_count = (unsigned)(run - 1) * (unsigned)bands * 6;
		unsigned base = Reserve(vertex_count, index_count);
		SVertex* vertex = &m_vertices[m_vertices.size() - vertex_count];
		unsigned short* index = &m_indices[m_indices.size() - index_count];
		const float* s = &m_work[section_base + (size_t)first * 5];
		for (int i = 0; i < run; ++i, s += 5, vertex += 4)
		{
			Color core = s[4] > 0 ? c : clear;
			Set(vertex[0], s[0] + s[2] * half_out, s[1] + s[3] * half_out, u, v, clear);
			Set(vertex[1], s[0] + s[2] * half_in, s[1] + s[3] * half_in, u, v, core);
			Set(vertex[2], s[0] - s[2] * half_in, s[1] - s[3] * half_in, u, v, core);
			Set(vertex[3], s[0] - s[2] * half_out, s[1] - s[3] * half_out, u, v, clear);
		}
		for (int i = 0; i + 1 < run; ++i)
			for (int band = 0; band < 3; ++band)
			{
				if (bands == 2 && band == 1) continue;
				unsigned a = base + (unsigned)i * 4 + (unsigned)band, b = a + 4;
				*index++ = (unsigned short)a; *index++ = (unsigned short)b; *index++ = (unsigned short)(b + 1);
				*index++ = (unsigned short)a; *index++ = (unsigned short)(b + 1); *index++ = (unsigned short)(a + 1);
			}
		first = last;
	}

	if (!closed && cap == eCapRound)
	{
		float bx = m_work[0], by = m_work[1], ex = m_work[(size_t)(n - 1) * 2], ey = m_work[(size_t)(n - 1) * 2 + 1];
		StrokeRoundEnd(bx, by, -first_dx, -first_dy, half_in, c);
		StrokeRoundEnd(ex, ey, last_dx, last_dy, half_in, c);
	}
}

// Half a disc that closes a line at (x, y); the line arrives in the direction (dir_x, dir_y).
void CDrawList::StrokeRoundEnd(float x, float y, float dir_x, float dir_y, float half_in, Color c)
{
	using namespace draw_detail;
	float half_out = half_in + 1;
	int segments = ArcSegments(half_out, kPi);
	unsigned vertex_count = 1 + 2 * ((unsigned)segments + 1), index_count = (unsigned)segments * 9;
	float u = m_atlas ? m_atlas->white_u : 0, v = m_atlas ? m_atlas->white_v : 0;
	Color clear = Faded(c);
	unsigned base = Reserve(vertex_count, index_count);
	SVertex* vertex = &m_vertices[m_vertices.size() - vertex_count];
	unsigned short* index = &m_indices[m_indices.size() - index_count];
	Set(vertex[0], x, y, u, v, c);
	float start = atan2f(dir_y, dir_x) - kPi * 0.5f;
	for (int i = 0; i <= segments; ++i)
	{
		float angle = start + kPi * (float)i / (float)segments;
		float cos_a = cosf(angle), sin_a = sinf(angle);
		Set(vertex[1 + i * 2], x + cos_a * half_in, y + sin_a * half_in, u, v, c);
		Set(vertex[2 + i * 2], x + cos_a * half_out, y + sin_a * half_out, u, v, clear);
	}
	for (int i = 0; i < segments; ++i)
	{
		unsigned in0 = base + 1 + (unsigned)i * 2, out0 = in0 + 1, in1 = in0 + 2, out1 = in0 + 3;
		*index++ = (unsigned short)base; *index++ = (unsigned short)in0; *index++ = (unsigned short)in1;
		*index++ = (unsigned short)in0; *index++ = (unsigned short)out0; *index++ = (unsigned short)out1;
		*index++ = (unsigned short)in0; *index++ = (unsigned short)out1; *index++ = (unsigned short)in1;
	}
}

void CDrawList::Line(float x0, float y0, float x1, float y1, float thickness, Color c)
{
	// Callers place things on whole pixels. A horizontal or vertical line of a whole number of
	// pixels is moved, by half a pixel at most, so that it covers whole pixels and stays sharp.
	float whole = Snap(thickness);
	if (whole >= 1 && fabsf(thickness - whole) < 0.01f)
	{
		if (y0 == y1) y0 = y1 = Snap(y0 - whole * 0.5f) + whole * 0.5f;
		else if (x0 == x1) x0 = x1 = Snap(x0 - whole * 0.5f) + whole * 0.5f;
	}
	const float xy[4] = { x0, y0, x1, y1 };
	Stroke(xy, 2, thickness, c, false, eCapFlat);
}

void CDrawList::Polyline(const float* xy, int count, float thickness, Color c, bool closed)
{
	Stroke(xy, count, thickness, c, closed, eCapFlat);
}

void CDrawList::RoundRectLine(const SRect& r, float radius, float thickness, Color c)
{
	float w = Width(r), h = Height(r);
	if (w <= 0 || h <= 0 || thickness <= 0 || !(c >> 24)) return;
	float limit = (w < h ? w : h) * 0.5f;
	if (radius > limit) radius = limit;
	if (radius < 0) radius = 0;
	if (thickness >= limit) { RoundRect(r, radius, c); return; }           // the border leaves no hole
	if (!Visible(r.x0 - 1, r.y0 - 1, r.x1 + 1, r.y1 + 1)) return;
	// The middle of the border is half its thickness inside r.
	SRect middle = Inset(r, thickness * 0.5f);
	float middle_radius = radius - thickness * 0.5f;
	m_path.clear();
	if (middle_radius < 0.25f)
	{
		const float corners[8] = { middle.x0, middle.y0, middle.x1, middle.y0, middle.x1, middle.y1, middle.x0, middle.y1 };
		m_path.assign(corners, corners + 8);
	}
	else
		PathRoundRect(middle, middle_radius, draw_detail::ArcSegments(radius, draw_detail::kPi * 0.5f));
	Stroke(&m_path[0], (int)m_path.size() / 2, thickness, c, true, eCapFlat);
}

void CDrawList::Ring(float cx, float cy, float radius, float thickness, Color c)
{
	using namespace draw_detail;
	if (radius <= 0 || thickness <= 0 || !(c >> 24)) return;
	float outer = radius + thickness * 0.5f;
	if (thickness >= radius * 2) { Circle(cx, cy, outer, c); return; }       // no hole is left
	if (!Visible(cx - outer - 1, cy - outer - 1, cx + outer + 1, cy + outer + 1)) return;
	int segments = ArcSegments(outer, kPi * 2);
	float step = kPi * 2 / (float)segments;
	m_path.clear();
	PathArc(cx, cy, radius, 0, kPi * 2 - step, segments - 1);
	Stroke(&m_path[0], (int)m_path.size() / 2, thickness, c, true, eCapFlat);
}

void CDrawList::Arc(float cx, float cy, float radius, float angle0, float angle1, float thickness, Color c)
{
	using namespace draw_detail;
	if (radius <= 0 || thickness <= 0 || !(c >> 24)) return;
	float span = fabsf(angle1 - angle0);
	if (span >= kPi * 2 - 0.0001f) { Ring(cx, cy, radius, thickness, c); return; }
	if (thickness > radius * 2) thickness = radius * 2;                    // the inner edge stops at the centre
	float outer = radius + thickness * 0.5f;
	if (!Visible(cx - outer - 1, cy - outer - 1, cx + outer + 1, cy + outer + 1)) return;
	if (span * radius < kSamePoint * 2)                                    // no length: the two round ends make a dot
	{
		Circle(cx + radius * sinf(angle0), cy - radius * cosf(angle0), thickness * 0.5f, c);
		return;
	}
	m_path.clear();
	PathArc(cx, cy, radius, angle0, angle1, ArcSegments(outer, span));
	Stroke(&m_path[0], (int)m_path.size() / 2, thickness, c, false, eCapRound);
}

// ---------------------------------------------------------------------------------------------
// Draw list: pictures from the atlas
// ---------------------------------------------------------------------------------------------
void CDrawList::Icon(EIcon icon, float cx, float cy, float size, Color c)
{
	if (!m_atlas || icon < 0 || icon >= eIconCount || size <= 0 || !(c >> 24)) return;
	SRect q;
	q.x0 = Snap(cx - size * 0.5f); q.y0 = Snap(cy - size * 0.5f); q.x1 = q.x0 + size; q.y1 = q.y0 + size;
	if (!Visible(q.x0, q.y0, q.x1, q.y1)) return;
	const SRect& uv = m_atlas->icon_uv[icon];
	Quad(q, uv.x0, uv.y0, uv.x1, uv.y1, c);
	if (m_log) LogFill(q.x0, q.y0, q.x1, q.y1, c);
}

// Every glyph is drawn texel for pixel at a whole pixel, so text is as sharp as it is in the atlas.
// The pen itself is not rounded: the returned x and TextWidth agree.
float CDrawList::Text(EFont font, float x, float y_top, Color c, const char* text, const char* end)
{
	if (!m_atlas || !text || font < 0 || font >= eFontCount) return x;
	const SFont& face = m_atlas->font[font];
	float line_top = Snap(y_top);
	bool draw = (c >> 24) != 0;
	const float start = x;
	SRect ink = { 1e30f, 1e30f, -1e30f, -1e30f };
	for (const char* p = text; (!end || p < end) && *p; ++p)
	{
		const SGlyph& glyph = face.glyph[(unsigned char)*p];
		if (glyph.width > 0 && glyph.height > 0 && (draw || m_log))
		{
			SRect q;
			q.x0 = Snap(x) + glyph.x_offset; q.y0 = line_top + glyph.y_offset; q.x1 = q.x0 + glyph.width; q.y1 = q.y0 + glyph.height;
			if (draw && Visible(q.x0, q.y0, q.x1, q.y1)) Quad(q, glyph.u0, glyph.v0, glyph.u1, glyph.v1, c);
			if (m_log)                 // the glyph box only for the log
			{
				if (q.x0 < ink.x0) ink.x0 = q.x0; if (q.y0 < ink.y0) ink.y0 = q.y0;
				if (q.x1 > ink.x1) ink.x1 = q.x1; if (q.y1 > ink.y1) ink.y1 = q.y1;
			}
		}
		x += glyph.advance;
	}
	if (m_log)
	{
		if (ink.x1 < ink.x0) { ink.x0 = ink.x1 = start; ink.y0 = ink.y1 = line_top; }
		STextRun run;
		run.text = end ? std::string(text, end) : std::string(text);
		if (run.text.find('\0') != std::string::npos) run.text.resize(run.text.find('\0'));
		run.x = start; run.y = line_top; run.size = face.size; run.color = c; run.clip = Clip(); run.font = font;
		run.w = x - start; run.h = face.line_height; run.ink = ink;
		run.layer = (int)(m_log->texts.size() + m_log->fills.size());
		m_log->texts.push_back(run);
	}
	return x;
}

void CDrawList::TextIn(EFont font, const SRect& r, int align_x, int align_y, Color c, const char* text)
{
	float w = TextWidth(font, text), h = LineHeight(font);
	float x = align_x < 0 ? r.x0 : (align_x > 0 ? r.x1 - w : (r.x0 + r.x1 - w) * 0.5f);
	float y = align_y < 0 ? r.y0 : (align_y > 0 ? r.y1 - h : (r.y0 + r.y1 - h) * 0.5f);
	// Text that fits needs no clip, and a clip would end the command.
	bool fits = x >= r.x0 - 0.5f && x + w <= r.x1 + 0.5f && y >= r.y0 - 0.5f && y + h <= r.y1 + 0.5f;
	if (!fits) PushClip(r);
	Text(font, x, y, c, text);
	if (!fits) PopClip();
}

float CDrawList::TextWidth(EFont font, const char* text, const char* end) const
{
	if (!m_atlas || !text || font < 0 || font >= eFontCount) return 0;
	const SFont& face = m_atlas->font[font];
	float width = 0;
	for (const char* p = text; (!end || p < end) && *p; ++p) width += face.glyph[(unsigned char)*p].advance;
	return width;
}

float CDrawList::LineHeight(EFont font) const
{
	if (!m_atlas || font < 0 || font >= eFontCount) return 0;
	return m_atlas->font[font].line_height;
}

SRect CDrawList::TextInk(EFont font, const char* text) const
{
	SRect ink = { 1e30f, 1e30f, -1e30f, -1e30f };
	const SRect none = { 0, 0, 0, 0 };
	if (!m_atlas || !text || font < 0 || font >= eFontCount) return none;
	const SFont& face = m_atlas->font[font];
	float x = 0;
	for (const char* p = text; *p; ++p)
	{
		const SGlyph& glyph = face.glyph[(unsigned char)*p];
		if (glyph.width > 0 && glyph.height > 0)
		{
			const float x0 = Snap(x) + glyph.x_offset, y0 = glyph.y_offset;
			if (x0 < ink.x0) ink.x0 = x0; if (y0 < ink.y0) ink.y0 = y0;
			if (x0 + glyph.width > ink.x1) ink.x1 = x0 + glyph.width; if (y0 + glyph.height > ink.y1) ink.y1 = y0 + glyph.height;
		}
		x += glyph.advance;
	}
	return ink.x1 < ink.x0 ? none : ink;
}

float CDrawList::Ascent(EFont font) const
{
	if (!m_atlas || font < 0 || font >= eFontCount) return 0;
	return m_atlas->font[font].ascent;
}

}}
