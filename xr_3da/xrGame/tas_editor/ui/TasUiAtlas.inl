// Definitions of TasUiAtlas.h: the icons, drawn by code, and the packing of all pictures into
// one texture. Compiled once per program.

#include <math.h>
#include <string.h>
#include <algorithm>
#include "TasUiAtlas.h"

namespace tased { namespace ui {

namespace atlas_detail {

const int   kMaxAtlasSide = 4096;
const int   kWhiteBlock = 4;            // the side of the block of white texels
const int   kIconSuper = 4;             // icons are drawn at four times their size and filtered down
const float kIconGrid = kIconPx;        // an icon is designed on a grid of 24 by 24 units: one unit is a pixel at the reference height
const float kPi = 3.14159265358979f;

// ---------------------------------------------------------------------------------------------
// Icon canvas: lines with round ends and corners, and filled areas, from paths in the notation
// of SVG, with the coverage of every sample taken from its distance to the shape.
// ---------------------------------------------------------------------------------------------
class CIconCanvas
{
public:
	explicit CIconCanvas(int size) : m_size(size), m_super(size * kIconSuper), m_scale(1), m_dx(0), m_dy(0), m_open(false), m_failed(false)
	{
		m_coverage.assign((size_t)m_super * m_super, 0.f);
		View(kIconGrid);
	}
	// The paths that follow are written on a grid of box units across; (dx, dy) is added to their
	// coordinates first. The mockup draws some icons on 20 units, some on 24 and some on 26 by 24.
	void View(float box, float dx = 0, float dy = 0) { m_scale = (float)m_super / box; m_dx = dx; m_dy = dy; }
	void Line(const char* path, float weight = kIconLine);
	void Area(const char* path, float opacity = 1, float round = 0);       // round: the radius of the corners, in grid units
	void Resolve(unsigned char* out) const;
	bool Failed() const { return m_failed; }                               // a path held something that is not a command or a number

private:
	static bool Number(const char*& p, float& out);
	bool Flatten(const char* path);      // FALSE when the path cannot be read to its end
	void Point(float x, float y);
	void Start(float x, float y);
	float Distance2(float px, float py, bool close_pieces) const;
	bool Inside(float px, float py) const;
	void Bounds(float margin, int& x0, int& y0, int& x1, int& y1) const;

	int m_size, m_super;
	float m_scale, m_dx, m_dy;
	std::vector<float> m_coverage;      // m_super by m_super samples, 0 to 1
	std::vector<float> m_xy;            // the flattened path, in samples
	std::vector<int> m_first;           // the first point of every piece of the path
	std::vector<char> m_closed;         // one flag per piece
	bool m_open;                        // a piece is being continued
	bool m_failed;                      // a path could not be read
};

bool CIconCanvas::Number(const char*& p, float& out)
{
	const char* q = p;
	while (*q == ' ' || *q == ',') ++q;
	float sign = 1;
	if (*q == '-') { sign = -1; ++q; }
	float value = 0; bool digits = false;
	for (; *q >= '0' && *q <= '9'; ++q) { value = value * 10 + (float)(*q - '0'); digits = true; }
	if (*q == '.')
	{
		float place = 0.1f;
		for (++q; *q >= '0' && *q <= '9'; ++q) { value += (float)(*q - '0') * place; place *= 0.1f; digits = true; }
	}
	if (!digits) return false;
	out = sign * value; p = q;
	return true;
}

void CIconCanvas::Point(float x, float y)
{
	m_xy.push_back((x + m_dx) * m_scale);
	m_xy.push_back((y + m_dy) * m_scale);
}

void CIconCanvas::Start(float x, float y)
{
	m_first.push_back((int)m_xy.size() / 2);
	m_closed.push_back(0);
	m_open = true;
	Point(x, y);
}

bool CIconCanvas::Flatten(const char* path)
{
	m_xy.clear(); m_first.clear(); m_closed.clear(); m_open = false;
	float cx = 0, cy = 0, sx = 0, sy = 0;           // the pen and the start of the piece, in path units
	char command = 0;
	const char* p = path;
	for (;;)
	{
		while (*p == ' ' || *p == ',') ++p;
		if (!*p) return true;
		if ((*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z'))
		{
			command = *p++;
			if (command == 'Z' || command == 'z')
			{
				if (m_open) m_closed.back() = 1;
				m_open = false; cx = sx; cy = sy;
				continue;
			}
		}
		else if (!command) return false;
		const bool relative = command >= 'a';
		float a[5];
		switch (command & ~0x20)
		{
		case 'M':
			if (!Number(p, a[0]) || !Number(p, a[1])) return false;
			cx = relative ? cx + a[0] : a[0]; cy = relative ? cy + a[1] : a[1];
			sx = cx; sy = cy;
			Start(cx, cy);
			command = relative ? 'l' : 'L';         // further pairs are lines
			break;
		case 'L':
			if (!Number(p, a[0]) || !Number(p, a[1])) return false;
			if (!m_open) Start(cx, cy);
			cx = relative ? cx + a[0] : a[0]; cy = relative ? cy + a[1] : a[1];
			Point(cx, cy);
			break;
		case 'H':
			if (!Number(p, a[0])) return false;
			if (!m_open) Start(cx, cy);
			cx = relative ? cx + a[0] : a[0];
			Point(cx, cy);
			break;
		case 'V':
			if (!Number(p, a[0])) return false;
			if (!m_open) Start(cx, cy);
			cy = relative ? cy + a[0] : a[0];
			Point(cx, cy);
			break;
		case 'Q':
		{
			if (!Number(p, a[0]) || !Number(p, a[1]) || !Number(p, a[2]) || !Number(p, a[3])) return false;
			if (!m_open) Start(cx, cy);
			float kx = relative ? cx + a[0] : a[0], ky = relative ? cy + a[1] : a[1];
			float ex = relative ? cx + a[2] : a[2], ey = relative ? cy + a[3] : a[3];
			const int pieces = 24;
			for (int i = 1; i <= pieces; ++i)
			{
				float t = (float)i / pieces, s = 1 - t;
				Point(s * s * cx + 2 * s * t * kx + t * t * ex, s * s * cy + 2 * s * t * ky + t * t * ey);
			}
			cx = ex; cy = ey;
			break;
		}
		case 'A':
		{
			// A circular arc: radius (twice, the second is ignored), a rotation that means nothing
			// for a circle, the flags "the long way round" and "clockwise", and the end point.
			if (!Number(p, a[0]) || !Number(p, a[1]) || !Number(p, a[2])) return false;
			bool flag[2];
			for (int i = 0; i < 2; ++i)
			{
				while (*p == ' ' || *p == ',') ++p;
				if (*p != '0' && *p != '1') return false;
				flag[i] = *p++ == '1';
			}
			if (!Number(p, a[3]) || !Number(p, a[4])) return false;
			if (!m_open) Start(cx, cy);
			float ex = relative ? cx + a[3] : a[3], ey = relative ? cy + a[4] : a[4];
			float hx = (cx - ex) * 0.5f, hy = (cy - ey) * 0.5f;
			float half = sqrtf(hx * hx + hy * hy);
			float radius = a[0] > half ? a[0] : half;
			if (half > 1e-6f)
			{
				float rise = sqrtf(radius * radius - half * half) * (flag[0] != flag[1] ? 1.f : -1.f);
				float ox = (cx + ex) * 0.5f + rise * hy / half, oy = (cy + ey) * 0.5f - rise * hx / half;
				float from = atan2f(cy - oy, cx - ox), to = atan2f(ey - oy, ex - ox);
				float turn = to - from;
				if (flag[1] && turn < 0) turn += 2 * kPi;
				if (!flag[1] && turn > 0) turn -= 2 * kPi;
				int pieces = (int)ceilf(fabsf(turn) / 0.08f); if (pieces < 2) pieces = 2;
				for (int i = 1; i < pieces; ++i)
				{
					float angle = from + turn * (float)i / pieces;
					Point(ox + radius * cosf(angle), oy + radius * sinf(angle));
				}
				Point(ex, ey);
			}
			cx = ex; cy = ey;
			break;
		}
		default:
			return false;
		}
	}
}

// The squared distance from a sample to the nearest piece of the path.
float CIconCanvas::Distance2(float px, float py, bool close_pieces) const
{
	float best = 1e30f;
	const int total = (int)m_xy.size() / 2;
	for (size_t piece = 0; piece < m_first.size(); ++piece)
	{
		int begin = m_first[piece], end = (piece + 1 < m_first.size()) ? m_first[piece + 1] : total;
		int count = end - begin;
		int segments = (close_pieces || m_closed[piece]) && count > 2 ? count : count - 1;
		if (count == 1) segments = 1;                          // a lone point is a dot
		for (int i = 0; i < segments; ++i)
		{
			const float* a = &m_xy[(size_t)(begin + i) * 2];
			const float* b = &m_xy[(size_t)(begin + (i + 1) % count) * 2];
			float vx = b[0] - a[0], vy = b[1] - a[1], wx = px - a[0], wy = py - a[1];
			float vv = vx * vx + vy * vy;
			float t = vv > 0 ? (wx * vx + wy * vy) / vv : 0;
			if (t < 0) t = 0; if (t > 1) t = 1;
			float dx = wx - t * vx, dy = wy - t * vy;
			float d2 = dx * dx + dy * dy;
			if (d2 < best) best = d2;
		}
	}
	return best;
}

// Even-odd: a sample is inside when a ray to the right crosses the outline an odd number of times.
bool CIconCanvas::Inside(float px, float py) const
{
	bool inside = false;
	const int total = (int)m_xy.size() / 2;
	for (size_t piece = 0; piece < m_first.size(); ++piece)
	{
		int begin = m_first[piece], end = (piece + 1 < m_first.size()) ? m_first[piece + 1] : total;
		int count = end - begin;
		for (int i = 0; i < count; ++i)
		{
			const float* a = &m_xy[(size_t)(begin + i) * 2];
			const float* b = &m_xy[(size_t)(begin + (i + 1) % count) * 2];
			if ((a[1] > py) != (b[1] > py) && px < a[0] + (py - a[1]) * (b[0] - a[0]) / (b[1] - a[1])) inside = !inside;
		}
	}
	return inside;
}

void CIconCanvas::Bounds(float margin, int& x0, int& y0, int& x1, int& y1) const
{
	float left = 1e30f, top = 1e30f, right = -1e30f, bottom = -1e30f;
	for (size_t i = 0; i + 1 < m_xy.size(); i += 2)
	{
		if (m_xy[i] < left) left = m_xy[i]; if (m_xy[i] > right) right = m_xy[i];
		if (m_xy[i + 1] < top) top = m_xy[i + 1]; if (m_xy[i + 1] > bottom) bottom = m_xy[i + 1];
	}
	x0 = (int)floorf(left - margin); y0 = (int)floorf(top - margin);
	x1 = (int)ceilf(right + margin); y1 = (int)ceilf(bottom + margin);
	if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0;
	if (x1 > m_super) x1 = m_super; if (y1 > m_super) y1 = m_super;
}

void CIconCanvas::Line(const char* path, float weight)
{
	if (!Flatten(path)) m_failed = true;
	if (m_xy.empty()) return;
	float half = weight * (float)m_super / kIconGrid * 0.5f;
	int x0, y0, x1, y1;
	Bounds(half + 1, x0, y0, x1, y1);
	for (int y = y0; y < y1; ++y)
		for (int x = x0; x < x1; ++x)
		{
			float cover = 0.5f - (sqrtf(Distance2(x + 0.5f, y + 0.5f, false)) - half);
			if (cover <= 0) continue;
			if (cover > 1) cover = 1;
			float& sample = m_coverage[(size_t)y * m_super + x];
			if (cover > sample) sample = cover;
		}
}

void CIconCanvas::Area(const char* path, float opacity, float round)
{
	if (!Flatten(path)) m_failed = true;
	if (m_xy.empty()) return;
	float grow = round * (float)m_super / kIconGrid;
	int x0, y0, x1, y1;
	Bounds(grow + 1, x0, y0, x1, y1);
	for (int y = y0; y < y1; ++y)
		for (int x = x0; x < x1; ++x)
		{
			float distance = sqrtf(Distance2(x + 0.5f, y + 0.5f, true));
			float cover = Inside(x + 0.5f, y + 0.5f) ? 0.5f + distance + grow : 0.5f - (distance - grow);
			if (cover <= 0) continue;
			if (cover > 1) cover = 1;
			cover *= opacity;
			float& sample = m_coverage[(size_t)y * m_super + x];
			if (cover > sample) sample = cover;
		}
}

void CIconCanvas::Resolve(unsigned char* out) const
{
	for (int y = 0; y < m_size; ++y)
		for (int x = 0; x < m_size; ++x)
		{
			float sum = 0;
			for (int sy = 0; sy < kIconSuper; ++sy)
				for (int sx = 0; sx < kIconSuper; ++sx)
					sum += m_coverage[(size_t)(y * kIconSuper + sy) * m_super + (x * kIconSuper + sx)];
			out[y * m_size + x] = (unsigned char)(sum * 255.f / (kIconSuper * kIconSuper) + 0.5f);
		}
}

// ---------------------------------------------------------------------------------------------
// The icons. Where the mockup of the editing screen has an icon, its path is used; the others
// are drawn in the same manner: lines of one weight with round ends on a grid of 24. Every icon
// keeps one unit clear of the border of its cell, so nothing is cut off when it is drawn scaled;
// for that the two timers are half a unit smaller than in the mockup, and undo and redo, which the
// mockup draws low in their boxes, are moved to the middle.
// ---------------------------------------------------------------------------------------------
const char* const kCircle9 = "M12 3a9 9 0 110 18a9 9 0 110-18z";       // radius 9 around the middle

void DrawIcon(EIcon icon, CIconCanvas& c)
{
	switch (icon)
	{
	// Transport and the top bar: the mockup draws these on 20 units.
	case eIconToStart:      c.View(20); c.Line("M5 4v12"); c.Line("M16 4l-8 6 8 6z"); break;
	case eIconStepBack:     c.View(20); c.Line("M13 4l-8 6 8 6z"); break;
	case eIconPlay:         c.View(20); c.Area("M6.6 4l9.8 6-9.8 6z", 1, 0.7f); break;
	case eIconPause:        c.View(20); c.Area("M6.1 4.6h2.3v10.8h-2.3z", 1, 0.7f); c.Area("M11.6 4.6h2.3v10.8h-2.3z", 1, 0.7f); break;
	case eIconStepForward:  c.View(20); c.Line("M7 4l8 6-8 6z"); break;
	case eIconToEnd:        c.View(20); c.Line("M15 4v12"); c.Line("M4 4l8 6-8 6z"); break;
	case eIconUndo:         c.View(20, 0.5f, -2); c.Line("M7 5L3 9l4 4"); c.Line("M3 9h8a5 5 0 010 10H9"); break;
	case eIconRedo:         c.View(20, -0.5f, -2); c.Line("M13 5l4 4-4 4"); c.Line("M17 9H9a5 5 0 000 10h2"); break;
	case eIconMenu:         c.View(20); c.Line("M3 5h14M3 10h14M3 15h14"); break;
	// States.
	case eIconCheck:        c.Line("M5 12l5 5 9-9"); break;
	case eIconWarning:      c.Line("M12 3.5L21.5 20h-19z"); c.Line("M12 10v4.5"); c.Line("M12 17.3v0"); break;
	case eIconError:        c.Line(kCircle9); c.Line("M9 9l6 6M15 9l-6 6"); break;
	// Triggers: the palette of the mockup.
	case eIconGate:         c.View(kIconGrid, -1, -0.5f); c.Area("M4 8l18-5v14L4 22z", kIconGlass); c.Line("M4 8l18-5v14L4 22z"); break;
	case eIconTimerSteps:   c.Line("M12 6a7.5 7.5 0 110 15a7.5 7.5 0 110-15z"); c.Line("M12 9.5v4l3 2"); c.Line("M9.5 2.5h5"); break;
	case eIconTimerMs:      c.Line("M12 6a7.5 7.5 0 110 15a7.5 7.5 0 110-15z"); c.Line("M12 13.5v-5"); c.Line("M9.5 2.5h5"); break;
	case eIconAirborne:     c.View(kIconGrid, -1, 0); c.Line("M4 20h18"); c.Line("M5 16Q13 -2 21 16"); break;
	case eIconGround:       c.View(kIconGrid, -1, 0); c.Line("M4 20h18"); c.Line("M13 3v12M8 11l5 5 5-5"); break;
	case eIconLoadingStage: c.Line("M12 3a9 9 0 109 9"); c.Line("M12 7v5h4"); break;
	// The other kinds of element.
	case eIconKey:          c.Line("M7 3h10a4 4 0 014 4v10a4 4 0 01-4 4H7a4 4 0 01-4-4V7a4 4 0 014-4z"); c.Line("M12 16.5V8M8.5 11.5L12 8l3.5 3.5"); break;
	case eIconLook:         c.Line("M2.5 12Q12 2.5 21.5 12Q12 21.5 2.5 12z"); c.Area("M12 9a3 3 0 110 6a3 3 0 110-6z"); break;
	case eIconPulse:        c.Line("M2.5 12h4l3-7.5 5 15 3-7.5h4"); break;
	case eIconJump:         c.Line("M3.5 19Q10.5 -4 18.5 17"); c.Line("M19.5 11.9L18.5 17L14.4 13.9"); break;
	case eIconStrafeLeft:   c.Line("M18 20v-7a5 5 0 00-5-5H6"); c.Line("M10 4L6 8l4 4"); break;
	case eIconStrafeRight:  c.Line("M6 20v-7a5 5 0 015-5h7"); c.Line("M14 4l4 4-4 4"); break;
	case eIconInclude:      c.Line("M6 3h7l5 5v13H6z"); c.Area("M10.4 12l4.2 3-4.2 3z", 1, 0.5f); break;
	case eIconConsole:      c.Line("M4 6l7 6-7 6"); c.Line("M13 18h7"); break;
	// Chips and buttons.
	case eIconLock:         c.Line("M7.5 11h9a2.5 2.5 0 012.5 2.5v5a2.5 2.5 0 01-2.5 2.5h-9a2.5 2.5 0 01-2.5-2.5v-5a2.5 2.5 0 012.5-2.5z");
	                        c.Line("M8 11V7.5a4 4 0 018 0V11"); c.Line("M12 15.3v1.4"); break;
	case eIconCamera:       c.Line("M5.5 7h7a2.5 2.5 0 012.5 2.5v5a2.5 2.5 0 01-2.5 2.5h-7a2.5 2.5 0 01-2.5-2.5v-5a2.5 2.5 0 012.5-2.5z");
	                        c.Line("M15 10.5l6-3v9l-6-3"); break;
	case eIconSnap:         c.Area("M4.3 9h4.9v3a2.8 2.8 0 005.6 0V9h4.9v3a7.7 7.7 0 01-15.4 0z", 1, 0.3f);      // a magnet: solid, its poles set apart
	                        c.Area("M4.3 3.6h4.9v3.1H4.3z", 1, 0.3f); c.Area("M14.8 3.6h4.9v3.1h-4.9z", 1, 0.3f); break;
	case eIconSave:         c.Line("M4 3h12l4 4v14H4z"); c.Line("M8 3v5h7V3"); c.Line("M7 21v-7h10v7"); break;
	case eIconLive:         c.Area("M12 9.4a2.6 2.6 0 110 5.2a2.6 2.6 0 110-5.2z");
	                        c.Line("M15.86 7.4a6 6 0 010 9.2"); c.Line("M8.14 7.4a6 6 0 000 9.2");
	                        c.Line("M18.17 4.65a9.6 9.6 0 010 14.7"); c.Line("M5.83 4.65a9.6 9.6 0 000 14.7"); break;
	case eIconClose:        c.Line("M6 6l12 12M18 6L6 18"); break;
	case eIconPlus:         c.Line("M12 5v14M5 12h14"); break;
	case eIconMinus:        c.Line("M5 12h14"); break;
	case eIconText:         c.Line("M5 3h10l4 4v14H5z"); c.Line("M15 3v4h4"); c.Line("M8 11h8M8 14.5h8M8 18h5"); break;
	default: break;
	}
}

// ---------------------------------------------------------------------------------------------
// Packing
// ---------------------------------------------------------------------------------------------
struct SPicture { int width, height, x, y; size_t data; };       // data: where its coverage starts in the store

struct STallerFirst
{
	const std::vector<SPicture>* pictures;
	bool operator()(int a, int b) const
	{
		const SPicture& pa = (*pictures)[a]; const SPicture& pb = (*pictures)[b];
		if (pa.height != pb.height) return pa.height > pb.height;
		if (pa.width != pb.width) return pa.width > pb.width;
		return a < b;
	}
};

inline void AddPicture(std::vector<SPicture>& pictures, std::vector<unsigned char>& store, int width, int height, const unsigned char* coverage)
{
	SPicture picture = { width, height, 0, 0, store.size() };
	store.insert(store.end(), coverage, coverage + (size_t)width * height);
	pictures.push_back(picture);
}

// Rows of pictures, each row as high as its first picture, one clear texel between neighbours and
// along the border. Returns the height used, or 0 when a picture is wider than the texture.
inline int Pack(std::vector<SPicture>& pictures, const std::vector<int>& order, int side)
{
	int x = 1, y = 1, row = 0;
	for (size_t i = 0; i < order.size(); ++i)
	{
		SPicture& picture = pictures[order[i]];
		if (picture.width + 2 > side) return 0;
		if (x + picture.width + 1 > side) { x = 1; y += row + 1; row = 0; }
		picture.x = x; picture.y = y;
		x += picture.width + 1;
		if (picture.height > row) row = picture.height;
	}
	return y + row + 1;
}

}   // namespace atlas_detail

bool BuildAtlas(float scale, IGlyphSource& glyphs, SAtlas& out)
{
	using namespace atlas_detail;
	if (!(scale > 0)) return false;

	std::vector<SPicture> pictures;
	std::vector<unsigned char> store;
	std::vector<int> glyph_picture(eFontCount * 256, -1);
	SGlyphBitmap bitmap;
	for (int f = 0; f < eFontCount; ++f)
	{
		SFont& font = out.font[f];
		int px = (int)floorf(kFontPx[f] * scale + 0.5f); if (px < (int)kMinFontPxBy[f]) px = (int)kMinFontPxBy[f];
		int ascent = 0, descent = 0, line_height = 0;
		if (!glyphs.Metrics(px, ascent, descent, line_height)) return false;
		font.size = (float)px; font.ascent = (float)ascent; font.descent = (float)descent; font.line_height = (float)line_height;
		for (int code = 0; code < 256; ++code)
		{
			SGlyph& glyph = font.glyph[code];
			memset(&glyph, 0, sizeof(glyph));
			if (code < 32) continue;                                     // control codes draw nothing
			bitmap.width = bitmap.height = bitmap.x_offset = bitmap.y_offset = bitmap.advance = 0;
			bitmap.coverage.clear();
			if (!glyphs.Rasterize(px, (unsigned char)code, bitmap)) continue;
			glyph.advance = (float)bitmap.advance; glyph.x_offset = (float)bitmap.x_offset; glyph.y_offset = (float)bitmap.y_offset;
			if (bitmap.width <= 0 || bitmap.height <= 0 || bitmap.coverage.size() < (size_t)bitmap.width * bitmap.height) continue;
			glyph.width = (float)bitmap.width; glyph.height = (float)bitmap.height;
			glyph_picture[f * 256 + code] = (int)pictures.size();
			AddPicture(pictures, store, bitmap.width, bitmap.height, &bitmap.coverage[0]);
		}
		// Tabular figures: every digit gets the widest digit's advance, a narrower one is centred in
		// it by whole pixels (sharp glyphs), so a read-out that counts up stands still.
		float widest = 0;
		for (int code = '0'; code <= '9'; ++code) if (font.glyph[code].advance > widest) widest = font.glyph[code].advance;
		for (int code = '0'; code <= '9'; ++code)
		{
			SGlyph& glyph = font.glyph[code];
			glyph.x_offset += floorf((widest - glyph.advance) * 0.5f);
			glyph.advance = widest;
		}
	}

	int icon_px = (int)floorf(kIconPx * scale + 0.5f); if (icon_px < 4) icon_px = 4;
	const int first_icon = (int)pictures.size();
	{
		std::vector<unsigned char> cell((size_t)icon_px * icon_px);
		for (int icon = 0; icon < eIconCount; ++icon)
		{
			CIconCanvas canvas(icon_px);
			DrawIcon((EIcon)icon, canvas);
			if (canvas.Failed()) return false;
			canvas.Resolve(&cell[0]);
			AddPicture(pictures, store, icon_px, icon_px, &cell[0]);
		}
	}
	const int white = (int)pictures.size();
	{
		unsigned char block[kWhiteBlock * kWhiteBlock];
		memset(block, 255, sizeof(block));
		AddPicture(pictures, store, kWhiteBlock, kWhiteBlock, block);
	}

	// The smallest power of two that holds everything in a texture not higher than wide.
	std::vector<int> order(pictures.size());
	for (size_t i = 0; i < order.size(); ++i) order[i] = (int)i;
	STallerFirst taller_first = { &pictures };
	std::sort(order.begin(), order.end(), taller_first);
	int width = 0, height = 0;
	for (int side = 256; side <= kMaxAtlasSide && !width; side *= 2)
	{
		int used = Pack(pictures, order, side);
		if (used <= 0 || used > side) continue;
		width = side;
		for (height = 64; height < used; height *= 2) {}
	}
	if (!width) return false;

	out.width = width; out.height = height;
	out.pixels.assign((size_t)width * height, 0x00FFFFFF);
	for (size_t i = 0; i < pictures.size(); ++i)
	{
		const SPicture& picture = pictures[i];
		for (int y = 0; y < picture.height; ++y)
		{
			const unsigned char* from = &store[picture.data + (size_t)y * picture.width];
			unsigned* to = &out.pixels[(size_t)(picture.y + y) * width + picture.x];
			for (int x = 0; x < picture.width; ++x) to[x] = 0x00FFFFFF | ((unsigned)from[x] << 24);
		}
	}
	const float u_per_texel = 1.f / (float)width, v_per_texel = 1.f / (float)height;
	for (int i = 0; i < eFontCount * 256; ++i)
	{
		if (glyph_picture[i] < 0) continue;
		const SPicture& picture = pictures[glyph_picture[i]];
		SGlyph& glyph = out.font[i / 256].glyph[i % 256];
		glyph.u0 = picture.x * u_per_texel; glyph.v0 = picture.y * v_per_texel;
		glyph.u1 = (picture.x + picture.width) * u_per_texel; glyph.v1 = (picture.y + picture.height) * v_per_texel;
	}
	for (int icon = 0; icon < eIconCount; ++icon)
	{
		const SPicture& picture = pictures[first_icon + icon];
		SRect uv = { picture.x * u_per_texel, picture.y * v_per_texel, (picture.x + icon_px) * u_per_texel, (picture.y + icon_px) * v_per_texel };
		out.icon_uv[icon] = uv;
	}
	out.white_u = (pictures[white].x + kWhiteBlock * 0.5f) * u_per_texel;
	out.white_v = (pictures[white].y + kWhiteBlock * 0.5f) * v_per_texel;
	out.icon_size = (float)icon_px;
	out.scale = scale;
	return true;
}

}}
