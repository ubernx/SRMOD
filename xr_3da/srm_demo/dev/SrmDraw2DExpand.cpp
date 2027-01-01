// The pure part of the 2D list player; see SrmDraw2DExpand.h for the conventions. The list comes from the reader,
// which has checked the limits of E.12, but group transforms and font tables come from elsewhere: every number is
// tested before it is used, and finiteness by its bits, because the game builds this file with /fp:fast.

#include "SrmDraw2DExpand.h"

#include <math.h>
#include <string.h>

namespace srmd {

namespace {

// Output coordinates beyond this many pixels drop their command: far outside any target, and small enough that
// float arithmetic on them stays exact to a fraction of a pixel.
const float kMaxCoordinate = 262144.f;

bool Finite(float v)
{
	uint32_t bits;
	memcpy(&bits, &v, sizeof(bits));
	return (bits & 0x7F800000u) != 0x7F800000u;
}

bool Usable(float v)
{
	return Finite(v) && v >= -kMaxCoordinate && v <= kMaxCoordinate;
}

// The recorded picture fitted into the target (header: "Scale").
struct SFit
{
	float s, ox, oy;
	int32_t area[4];			// the picture's pixels in the target
	bool bars;
};

bool MakeFit(uint32_t rw, uint32_t rh, uint32_t tw, uint32_t th, SFit& f)
{
	if (!rw || !rh || !tw || !th)
		return false;
	const uint64_t wide = uint64_t(tw) * rh, tall = uint64_t(th) * rw;	// compared: tw / th against rw / rh
	uint32_t cw = tw, ch = th;
	if (wide > tall) {
		cw = uint32_t((uint64_t(rw) * th + rh / 2) / rh);
		f.s = float(th) / float(rh);
	} else if (wide < tall) {
		ch = uint32_t((uint64_t(rh) * tw + rw / 2) / rw);
		f.s = float(tw) / float(rw);
	} else {
		f.s = float(th) / float(rh);
	}
	const uint32_t ox = (tw - cw) / 2, oy = (th - ch) / 2;
	f.ox = float(ox);
	f.oy = float(oy);
	f.area[0] = int32_t(ox);
	f.area[1] = int32_t(oy);
	f.area[2] = int32_t(ox + cw);
	f.area[3] = int32_t(oy + ch);
	f.bars = cw != tw || ch != th;
	return true;
}

// Recorded pixels of one group to target pixels.
struct SXf
{
	float mx, my;			// menu input surface to recorded device pixels
	float gs, gx, gy;			// group transform
	float s, ox, oy;			// fit
	float X(float x) const { return (x * mx * gs + gx) * s + ox; }
	float Y(float y) const { return (y * my * gs + gy) * s + oy; }
	float Size(float d) const { return d * gs * s; }
};

int32_t Round(float v)
{
	return int32_t(floorf(v + 0.5f));
}

// The output of one call. A command is written behind the last vertex and either kept whole (Keep) or forgotten.
class COut
{
public:
	COut(S2DVertex* v, uint32_t cap_v, S2DBatch* b, uint32_t cap_b)
		: m_v(v), m_b(b), m_cap_v(v ? cap_v : 0), m_cap_b(b ? cap_b : 0), m_nv(0), m_nb(0), m_at(0), m_bad(false)
	{
	}

	uint32_t Batches() const { return m_nb; }

	// Room for 'count' vertices of the state 'state'?
	bool Room(uint32_t count, const S2DBatch& state) const
	{
		if (uint64_t(m_nv) + count > m_cap_v)
			return false;
		return Joins(state) || m_nb < m_cap_b;
	}

	void Begin()
	{
		m_at = m_nv;
		m_bad = false;
	}

	void Put(float x, float y, float u, float v, uint32_t colour)
	{
		// The room was asked for with a count from a first pass; a second pass that comes out longer is refused
		// rather than written past the buffer.
		if (m_at >= m_cap_v || !Usable(x) || !Usable(y) || !Finite(u) || !Finite(v)) {
			m_bad = true;
			return;
		}
		S2DVertex& p = m_v[m_at++];
		p.x = x;
		p.y = y;
		p.u = u;
		p.v = v;
		p.colour = colour;
	}

	// Two triangles (a, b, c) and (a, c, d).
	void Quad(const S2DVertex& a, const S2DVertex& b, const S2DVertex& c, const S2DVertex& d)
	{
		Put(a.x, a.y, a.u, a.v, a.colour);
		Put(b.x, b.y, b.u, b.v, b.colour);
		Put(c.x, c.y, c.u, c.v, c.colour);
		Put(a.x, a.y, a.u, a.v, a.colour);
		Put(c.x, c.y, c.u, c.v, c.colour);
		Put(d.x, d.y, d.u, d.v, d.colour);
	}

	// Keeps what Begin started, unless a value was refused; then the command is dropped.
	void Keep(const S2DBatch& state)
	{
		const uint32_t count = m_at - m_nv;
		if (m_bad || !count)
			return;
		if (!Joins(state)) {
			S2DBatch& b = m_b[m_nb++];
			b = state;
			b.first_vertex = m_nv;
			b.vertex_count = 0;
		}
		m_b[m_nb - 1].vertex_count += count;
		m_nv = m_at;
	}

private:
	bool Joins(const S2DBatch& s) const
	{
		if (!m_nb)
			return false;
		const S2DBatch& b = m_b[m_nb - 1];
		if (b.blender != s.blender || b.texture != s.texture || b.has_scissor != s.has_scissor)
			return false;
		return !s.has_scissor || memcmp(b.scissor, s.scissor, sizeof(b.scissor)) == 0;
	}

	S2DVertex* m_v;
	S2DBatch* m_b;
	uint32_t m_cap_v, m_cap_b, m_nv, m_nb, m_at;
	bool m_bad;
};

// The font table of a text, checked. Null: not usable.
struct SFontUse
{
	const float* t;
	float tex_w, tex_h, line, interval;
	uint32_t count;
};

bool UseFont(const I2DFonts* fonts, uint32_t id, SFontUse& f)
{
	f.t = fonts ? fonts->Font(id) : nullptr;
	if (!f.t)
		return false;
	f.tex_w = f.t[kFontTexWidth];
	f.tex_h = f.t[kFontTexHeight];
	f.line = f.t[kFontLineHeight];
	f.interval = f.t[kFontIntervalX];
	const float count = f.t[kFontCount];
	if (!Finite(f.tex_w) || !Finite(f.tex_h) || !Finite(f.line) || !Finite(f.interval) || !Finite(count) ||
	    f.tex_w < 1 || f.tex_h < 1 || count < 0)
		return false;
	f.count = count >= float(kMaxGlyphs) ? uint32_t(kMaxGlyphs) : uint32_t(count);
	return true;
}

// Texel width of a character code; 0 for a code outside the table.
float GlyphWidth(const SFontUse& f, uint8_t c)
{
	return c < f.count ? f.t[kFontTableHead + 3 * c + 2] : 0.f;
}

// A text as CGameFont::OnRender lays it out (header), with the characters of 'text' (len of them) and the rest of cmd.
// Returns the number of vertices, or writes them with 'out'.
uint32_t Text(const S2DCmd& cmd, const char* text, size_t len, const S2DVertex& pen, const SFontUse& f, const SXf& xf, COut* out)
{
	const float scale = cmd.text_scale, height = cmd.text_height;
	if (!Finite(scale) || !Finite(height) || !Usable(pen.x) || !Usable(pen.y))
		return 0;
	float width = 0;
	uint32_t glyphs = 0;
	for (size_t i = 0; i < len; ++i) {
		const float w = GlyphWidth(f, uint8_t(text[i]));
		if (!Finite(w))
			return 0;
		width += w;
		if (w > 0)
			++glyphs;
	}
	if (!out)
		return glyphs * 6;

	float x = floorf(pen.x);
	// GameFont captured only font_scale.x; its live glyph height used font_scale.y in the PP surface.
	const float y = floorf(pen.y), y2 = y + height * scale * (xf.mx / xf.my);
	const float size = width * f.interval;
	if (cmd.align == 1)
		x -= floorf(size);
	else if (cmd.align == 2)
		x -= floorf(size * 0.5f) * scale;
	for (size_t i = 0; i < len; ++i) {
		const uint8_t c = uint8_t(text[i]);
		const float w = GlyphWidth(f, c);
		const float scw = w * scale;
		if (w > 0) {
			const float* g = f.t + kFontTableHead + 3 * c;
			const float u0 = g[0] / f.tex_w, u1 = (g[0] + w) / f.tex_w;
			const float gv0 = g[1] / f.tex_h, gv1 = (g[1] + f.line) / f.tex_h;
			S2DVertex lt = { xf.X(x), xf.Y(y), u0, gv0, cmd.colour };
			S2DVertex rt = { xf.X(x + scw), xf.Y(y), u1, gv0, cmd.colour };
			S2DVertex rb = { xf.X(x + scw), xf.Y(y2), u1, gv1, cmd.colour };
			S2DVertex lb = { xf.X(x), xf.Y(y2), u0, gv1, cmd.colour };
			out->Quad(lt, rt, rb, lb);
		}
		x += scw * f.interval;
	}
	return glyphs * 6;
}

// Lines: one quad per segment of length above 0. Returns the number of vertices, or writes them with 'out'. A line has no
// back, its triangles have one: they go round clockwise on the screen like every rectangle. SRMDraw2DPlay draws the list
// without culling, so the order matters to nobody there; it stays, as the engine's own 2D drawing has it.
uint32_t Lines(const S2DVertex* v, uint32_t pairs, const SXf& xf, COut* out)
{
	uint32_t n = 0;
	const float half = xf.Size(0.5f);
	for (uint32_t i = 0; i < pairs; ++i) {
		const S2DVertex& a = v[2 * i];
		const S2DVertex& b = v[2 * i + 1];
		const float ax = xf.X(a.x), ay = xf.Y(a.y), bx = xf.X(b.x), by = xf.Y(b.y);
		const float dx = (bx - ax) / xf.mx, dy = (by - ay) / xf.my;
		const float length = sqrtf(dx * dx + dy * dy);
		if (!Finite(length) || !(length > 0))
			continue;
		n += 6;
		if (!out)
			continue;
		const float nx = -dy / length * half * xf.mx, ny = dx / length * half * xf.my;
		S2DVertex p0 = { ax + nx, ay + ny, 0, 0, a.colour };
		S2DVertex p1 = { bx + nx, by + ny, 0, 0, b.colour };
		S2DVertex p2 = { bx - nx, by - ny, 0, 0, b.colour };
		S2DVertex p3 = { ax - nx, ay - ny, 0, 0, a.colour };
		out->Quad(p3, p2, p1, p0);
	}
	return n;
}

}	// namespace

bool FontTable(const SDictFontView& font, float out[kFontTableFloats])
{
	memset(out, 0, sizeof(float) * kFontTableFloats);
	if (!font.texture_width || !font.texture_height || font.count > kMaxGlyphs || !Finite(font.line_height) ||
	    !Finite(font.interval_x))
		return false;
	for (uint32_t i = 0; i < font.count; ++i) {
		SFontGlyph g;
		if (!Item(font, i, g)) {
			memset(out, 0, sizeof(float) * kFontTableFloats);
			return false;
		}
		out[kFontTableHead + 3 * i] = float(g.u0);
		out[kFontTableHead + 3 * i + 1] = float(g.v0);
		out[kFontTableHead + 3 * i + 2] = float(g.w);
	}
	out[kFontTexWidth] = float(font.texture_width);
	out[kFontTexHeight] = float(font.texture_height);
	out[kFontLineHeight] = font.line_height;
	out[kFontIntervalX] = font.interval_x;
	out[kFontCount] = float(font.count);
	return true;
}

uint32_t Draw2DExpand(const S2DList& list, uint32_t target_w, uint32_t target_h, uint32_t group_mask,
                      const S2DGroupXf* xf_or_null, const I2DFonts* fonts_or_null, S2DVertex* out_v, uint32_t cap_v,
                      S2DBatch* out_b, uint32_t cap_b, uint32_t* commands_done, const S2DMenuScale* menu)
{
	if (commands_done)
		*commands_done = 0;
	SFit fit;
	if (!list.count || !list.cmd || !list.vtx || !MakeFit(list.width, list.height, target_w, target_h, fit)) {
		if (commands_done)
			*commands_done = list.count;
		return 0;
	}
	COut out(out_v, cap_v, out_b, cap_b);
	uint32_t i = 0;
	for (; i < list.count; ++i) {
		const S2DCmd& cmd = list.cmd[i];
		if (cmd.group >= kMax2DGroups || !(group_mask & (1u << cmd.group)))
			continue;
		if (uint64_t(cmd.first_vertex) + cmd.vertex_count > list.vertex_total)
			continue;
		SXf xf = { 1, 1, 1, 0, 0, fit.s, fit.ox, fit.oy };
		if (menu && cmd.group == 8 && Finite(menu->x) && Finite(menu->y) && menu->x > 0 && menu->y > 0) {
			xf.mx = menu->x;
			xf.my = menu->y;
		}
		if (xf_or_null) {
			const S2DGroupXf& g = xf_or_null[cmd.group];
			if (!Finite(g.scale) || !Finite(g.dx) || !Finite(g.dy) || !(g.scale > 0))
				continue;
			xf.gs = g.scale;
			xf.gx = g.dx;
			xf.gy = g.dy;
		}

		// State: blender, texture, scissor.
		S2DBatch state;
		memset(&state, 0, sizeof(state));
		state.blender = cmd.blender <= B2D_FOG_OF_WAR ? cmd.blender : uint8_t(B2D_DEFAULT);
		state.texture = cmd.texture;
		int32_t clip[4] = { 0, 0, int32_t(target_w), int32_t(target_h) };
		if (fit.bars)
			memcpy(clip, fit.area, sizeof(clip));
		if (cmd.has_scissor) {
			const float l = xf.X(float(cmd.scissor[0])), t = xf.Y(float(cmd.scissor[1]));
			const float r = xf.X(float(cmd.scissor[2])), b = xf.Y(float(cmd.scissor[3]));
			if (!Usable(l) || !Usable(t) || !Usable(r) || !Usable(b))
				continue;
			const int32_t s[4] = { Round(l), Round(t), Round(r), Round(b) };
			for (int k = 0; k < 2; ++k)
				if (s[k] > clip[k])
					clip[k] = s[k];
			for (int k = 2; k < 4; ++k)
				if (s[k] < clip[k])
					clip[k] = s[k];
		}
		if (clip[2] <= clip[0] || clip[3] <= clip[1])
			continue;
		if (cmd.has_scissor || fit.bars) {
			state.has_scissor = 1;
			memcpy(state.scissor, clip, sizeof(clip));
		}

		// How many vertices, then room, then the vertices.
		const S2DVertex* v = list.vtx + cmd.first_vertex;
		uint32_t need = 0;
		SFontUse font;
		char shown[kShownText];
		const char* text = cmd.text;
		size_t len = 0;
		switch (cmd.prim) {
		case PRIM_QUAD: need = cmd.vertex_count >= 2 ? 6 : 0; break;
		case PRIM_ROTATED: need = cmd.vertex_count >= 4 ? 6 : 0; break;
		case PRIM_TEXT:
			if (cmd.vertex_count >= 1 && UseFont(fonts_or_null, cmd.font, font)) {
				text = fonts_or_null->Shown(cmd, shown, sizeof(shown));
				len = text == cmd.text ? strnlen(cmd.text, sizeof(cmd.text) - 1) : strnlen(text, sizeof(shown) - 1);
				need = Text(cmd, text, len, v[0], font, xf, nullptr);
			}
			break;
		case PRIM_TRIANGLES: need = cmd.vertex_count / 3 * 3; break;
		case PRIM_LINES: need = Lines(v, cmd.vertex_count / 2, xf, nullptr); break;
		default: break;
		}
		if (!need)
			continue;
		if (!out.Room(need, state))
			break;
		out.Begin();
		switch (cmd.prim) {
		case PRIM_QUAD: {
			const S2DVertex& a = v[0];
			const S2DVertex& b = v[1];
			const float x0 = xf.X(a.x), y0 = xf.Y(a.y), x1 = xf.X(b.x), y1 = xf.Y(b.y);
			S2DVertex lt = { x0, y0, a.u, a.v, cmd.colour };
			S2DVertex rt = { x1, y0, b.u, a.v, cmd.colour };
			S2DVertex rb = { x1, y1, b.u, b.v, cmd.colour };
			S2DVertex lb = { x0, y1, a.u, b.v, cmd.colour };
			out.Quad(lt, rt, rb, lb);
			break;
		}
		case PRIM_ROTATED: {
			S2DVertex c[4];
			for (int k = 0; k < 4; ++k) {
				c[k] = v[k];
				c[k].x = xf.X(v[k].x);
				c[k].y = xf.Y(v[k].y);
				c[k].colour = cmd.colour;
			}
			out.Quad(c[0], c[1], c[2], c[3]);
			break;
		}
		case PRIM_TEXT: Text(cmd, text, len, v[0], font, xf, &out); break;
		case PRIM_TRIANGLES:
			for (uint32_t k = 0; k < need; ++k)
				out.Put(xf.X(v[k].x), xf.Y(v[k].y), v[k].u, v[k].v, v[k].colour);
			break;
		case PRIM_LINES: Lines(v, cmd.vertex_count / 2, xf, &out); break;
		default: break;
		}
		out.Keep(state);
	}
	if (commands_done)
		*commands_done = i;
	return out.Batches();
}

void Draw2DToSurface(uint32_t target_w, uint32_t target_h, uint32_t surface_w, uint32_t surface_h,
	S2DVertex* v, S2DBatch* b, uint32_t batches)
{
	if (target_w == surface_w && target_h == surface_h)
		return;
	if (!target_w || !target_h || !surface_w || !surface_h) {
		for (uint32_t i = 0; i < batches; ++i) b[i].vertex_count = 0;
		return;
	}
	const float sx = float(surface_w) / target_w, sy = float(surface_h) / target_h;
	for (uint32_t i = 0; i < batches; ++i) {
		S2DBatch& batch = b[i];
		if (batch.has_scissor) {
			const float scale[2] = { sx, sy };
			const int32_t size[2] = { int32_t(surface_w), int32_t(surface_h) };
			for (int k = 0; k < 4; ++k) {
				const int axis = k % 2;
				int32_t at = Round(batch.scissor[k] * scale[axis]);
				batch.scissor[k] = at < 0 ? 0 : at > size[axis] ? size[axis] : at;
			}
			if (batch.scissor[0] >= batch.scissor[2] || batch.scissor[1] >= batch.scissor[3]) {
				batch.vertex_count = 0;
				continue;
			}
		}
		for (uint32_t k = 0; k < batch.vertex_count; ++k) {
			S2DVertex& p = v[batch.first_vertex + k];
			p.x *= sx;
			p.y *= sy;
		}
	}
}

bool Draw2DPictureClip(const S2DList& list, uint32_t target_w, uint32_t target_h, int32_t area[4])
{
	SFit fit;
	if (!MakeFit(list.width, list.height, target_w, target_h, fit) || !fit.bars)
		return false;
	memcpy(area, fit.area, sizeof(fit.area));
	return true;
}

S2DMenuScale Draw2DMenuScale(const S2DList& list, const I2DPlaySource& source)
{
	const S2DMenuScale identity = { 1.f, 1.f };
	if (list.kind || !list.width || !list.height || !list.cmd || !list.vtx)
		return identity;
	float w = 0, h = 0;
	for (uint32_t i = 0; i < list.count; ++i) {
		const S2DCmd& cmd = list.cmd[i];
		if (cmd.group != 8 || cmd.prim != PRIM_QUAD || cmd.blender != B2D_DEFAULT || cmd.vertex_count != 2 ||
			uint64_t(cmd.first_vertex) + cmd.vertex_count > list.vertex_total || cmd.colour != 0xFFFFFFFFu)
			continue;
		const char* name = source.TextureName(cmd.texture);
		if (!name || strcmp(name, "ui\\ui_mainmenu"))
			continue;
		const S2DVertex& a = list.vtx[cmd.first_vertex];
		const S2DVertex& b = list.vtx[cmd.first_vertex + 1];
		if (a.u != 0.f || a.v != 0.f || b.u != 1.f || b.v != .75f || a.x != 0.f || a.y != 0.f ||
			!Usable(b.x) || !Usable(b.y) || !(b.x > 0 && b.y > 0))
			continue;
		if (cmd.has_scissor && (cmd.scissor[0] > 0 || cmd.scissor[1] > 0 || cmd.scissor[2] < b.x || cmd.scissor[3] < b.y))
			continue;
		if ((w && w != b.x) || (h && h != b.y))
			return identity;	// ambiguous backgrounds
		w = b.x; h = b.y;
	}
	if (!w || !h || (w == list.width && h == list.height))
		return identity;
	// R1 creates the postprocess surface using sqrt(r__supersample), rounded to even dimensions and capped at
	// 2048 per axis. The console allows 1 through 4. Require a real size from this rule, not just any short quad.
	for (int n = 1; n <= 4; ++n) {
		const float scale = sqrtf(float(n));
		int32_t rw = Round(scale * list.width), rh = Round(scale * list.height);
		rw = (rw < 128 ? 128 : rw > 2048 ? 2048 : rw) & ~1;
		rh = (rh < 128 ? 128 : rh > 2048 ? 2048 : rh) & ~1;
		if (w == rw && h == rh) {
			const S2DMenuScale out = { list.width / w, list.height / h };
			return out;
		}
	}
	return identity;
}

bool Draw2DMenuLens(const S2DList& list, uint32_t group_mask, const I2DPlaySource& source, float out[4])
{
	if (!(group_mask & (1u << 8)) || list.kind || !list.width || !list.height || !list.cmd || !list.vtx)
		return false;
	const S2DCmd* bar = nullptr;
	uint32_t bar_index = 0;
	for (uint32_t i = 0; i < list.count; ++i) {
		const S2DCmd& cmd = list.cmd[i];
		if (cmd.group != 8 || cmd.prim != PRIM_QUAD || cmd.blender != B2D_DEFAULT || cmd.vertex_count != 2)
			continue;
		if (uint64_t(cmd.first_vertex) + cmd.vertex_count > list.vertex_total)
			return false;
		const char* name = source.TextureName(cmd.texture);
		if (!name || strcmp(name, "ui\\ui_mainmenu"))
			continue;
		const S2DVertex& a = list.vtx[cmd.first_vertex];
		const S2DVertex& b = list.vtx[cmd.first_vertex + 1];
		// The stock atlas is 1024x1024. Its rects are exact in the recorded UV fixed point (ui_mainMenu.xml).
		if (a.u != 7.f / 1024 || a.v != 951.f / 1024 || b.u != 399.f / 1024 || b.v != 1.f)
			continue;
		if (bar || cmd.colour != 0xFFFFFFFFu)
			return false;
		bar = &cmd;
		bar_index = i;
	}
	if (!bar)
		return false;
	const S2DMenuScale scale = Draw2DMenuScale(list, source);
	const float width = float(Round(list.width / scale.x)), height = float(Round(list.height / scale.y));
	const S2DVertex& a = list.vtx[bar->first_vertex];
	const S2DVertex& b = list.vtx[bar->first_vertex + 1];
	if (!Usable(a.x) || !Usable(a.y) || !Usable(b.x) || !Usable(b.y) || !(a.x < b.x && a.y < b.y) ||
		b.x - a.x > width || b.y - a.y > height)
		return false;
	// ui_mm_main.xml: inside the moving 392x73 bar, the magnifier's offset is (76,22), its size (232,36).
	// The stock UI scales x and y separately, and floors the painted sprite's absolute position.
	const float sx = (b.x - a.x) / 392.f, sy = (b.y - a.y) / 73.f;
	const float x0 = floorf(a.x + 76.f * sx), y0 = floorf(a.y + 22.f * sy);
	const float x1 = x0 + 232.f * sx, y1 = y0 + 36.f * sy;
	if (!(x0 < x1 && y0 < y1 && x0 < width && y0 < height && x1 > 0 && y1 > 0))
		return false;
	if (bar->has_scissor && (bar->scissor[0] > (x0 > 0 ? x0 : 0) || bar->scissor[1] > (y0 > 0 ? y0 : 0) ||
		bar->scissor[2] < (x1 < width ? x1 : width) || bar->scissor[3] < (y1 < height ? y1 : height)))
		return false;
	// An options, save or load dialog can leave the stock bar in the colour pass but explicitly hide its lens.
	// After the bar the stock window draws its grates and rollers, then the version text below the lens. Unknown
	// window geometry or text over the lens is evidence of another window. No translated label identifies the menu.
	for (uint32_t i = bar_index + 1; i < list.count; ++i) {
		const S2DCmd& cmd = list.cmd[i];
		if (cmd.group != 8)
			continue;
		if (!cmd.vertex_count || uint64_t(cmd.first_vertex) + cmd.vertex_count > list.vertex_total)
			return false;
		const S2DVertex& p = list.vtx[cmd.first_vertex];
		if (cmd.prim == PRIM_TEXT && Usable(p.y) && Usable(cmd.text_height) && cmd.text_height >= 0 &&
			(p.y >= y1 || p.y + cmd.text_height <= y0))
			continue;
		const char* name = source.TextureName(cmd.texture);
		if (name && !strcmp(name, "ui\\ui_mainmenu") && cmd.blender == B2D_DEFAULT) {
			if (cmd.prim == PRIM_ROTATED && cmd.vertex_count == 4)
				continue;
			if (cmd.prim == PRIM_QUAD && cmd.vertex_count == 2 && p.v == 878.f / 1024) {
				const S2DVertex& q = list.vtx[cmd.first_vertex + 1];
				if ((p.u == 865.f / 1024 && q.u == 911.f / 1024 && q.v == 948.f / 1024) ||
					(p.u == 810.f / 1024 && q.u == 865.f / 1024 && q.v == 945.f / 1024))
					continue;
			}
		}
		return false;
	}
	out[0] = x0; out[1] = y0; out[2] = x1; out[3] = y1;
	return true;
}

void Draw2DGroupPlace(const S2DList& list, uint32_t group, float scale, float x, float y, const I2DFonts* fonts_or_null,
                      S2DVertex* work_v, uint32_t cap_v, S2DBatch* work_b, uint32_t cap_b, S2DGroupXf& out)
{
	out.scale = Finite(scale) && scale > 0 ? scale : 1;
	const float px = float(list.height) / 1080;
	out.dx = Finite(x) ? x * px : 0;
	out.dy = Finite(y) ? y * px : 0;
	if (out.scale == 1 || group >= kMax2DGroups)
		return;
	const float w = float(list.width), h = float(list.height);
	float x0 = 0, y0 = 0;
	bool any = false;
	for (uint32_t at = 0, done = 0; at < list.count; at += done) {
		S2DList part = list;
		part.cmd = list.cmd + at;
		part.count = list.count - at;
		const uint32_t n = Draw2DExpand(part, list.width, list.height, 1u << group, nullptr, fonts_or_null, work_v, cap_v, work_b, cap_b, &done);
		const uint32_t end = n ? work_b[n - 1].first_vertex + work_b[n - 1].vertex_count : 0;
		for (uint32_t i = 0; i < end; ++i) {
			const S2DVertex& v = work_v[i];
			x0 = any && x0 < v.x ? x0 : v.x;
			y0 = any && y0 < v.y ? y0 : v.y;
			any = true;
		}
		if (!done)
			break;
	}
	if (!any)
		return;
	// Only the left and the upper edge count: the digits do not move them.
	const auto fixed = [](float from, float size) { return from * 3 < size ? from : from * 3 < size * 2 ? size * 0.5f : size; };
	out.dx += fixed(x0, w) * (1 - out.scale);
	out.dy += fixed(y0, h) * (1 - out.scale);
}

}

namespace srmd {

void C2DKeep::Clear()
{
	memset(m_slot, 0, sizeof(m_slot));
	m_pairs = m_bytes = m_videos = 0;
}

int32_t C2DKeep::Find(uint32_t texture, uint8_t blender, uint32_t frame)
{
	for (uint32_t i = 0; i < kKeepPairs; ++i) {
		SSlot& s = m_slot[i];
		if (s.live && s.texture == texture && s.blender == blender) {
			s.used = frame;
			return (int32_t)i;
		}
	}
	return -1;
}

void C2DKeep::Drop(uint32_t i)
{
	SSlot& s = m_slot[i];
	m_bytes -= s.bytes;
	m_videos -= s.video;
	--m_pairs;
	memset(&s, 0, sizeof(s));
}

int32_t C2DKeep::Keep(uint32_t texture, uint8_t blender, bool exists, bool video, uint32_t bytes, uint32_t frame,
                      uint32_t* dropped, uint32_t* dropped_count)
{
	*dropped_count = 0;
	// What is not drawn counts nothing; a .dds above the limit could never be drawn and is remembered as not drawn.
	const bool too_big = exists && !video && bytes > (uint32_t)kKeepBytes;
	const bool draw = exists && !too_big;
	video = draw && video;
	bytes = draw && !video ? bytes : 0;
	// The frame's own pairs stay: when they leave no room, nothing is dropped for nothing.
	uint32_t frame_pairs = 0, frame_bytes = 0, frame_videos = 0;
	for (uint32_t i = 0; i < kKeepPairs; ++i) {
		const SSlot& s = m_slot[i];
		if (s.live && s.used == frame) {
			++frame_pairs;
			frame_bytes += s.bytes;
			frame_videos += s.video;
		}
	}
	if (frame_pairs >= (uint32_t)kKeepPairs || bytes > (uint32_t)kKeepBytes - frame_bytes ||
	    (video && frame_videos >= (uint32_t)kKeepVideos))
		return -1;
	// Room: the pair used longest ago among those whose leaving helps. The test above makes such a pair exist while
	// a limit is passed (every pair of another frame helps the count; one with bytes the bytes; a video the videos).
	for (;;) {
		const bool need_pair = m_pairs == (uint32_t)kKeepPairs;
		const bool need_bytes = bytes > (uint32_t)kKeepBytes - m_bytes;
		const bool need_video = video && m_videos >= (uint32_t)kKeepVideos;
		if (!need_pair && !need_bytes && !need_video)
			break;
		uint32_t oldest = kKeepPairs;
		for (uint32_t i = 0; i < kKeepPairs; ++i) {
			const SSlot& s = m_slot[i];
			if (!s.live || s.used == frame || !(need_pair || (need_bytes && s.bytes) || (need_video && s.video)))
				continue;
			if (oldest == kKeepPairs || frame - s.used > frame - m_slot[oldest].used)
				oldest = i;
		}
		if (oldest == kKeepPairs)
			return -1;			// cannot happen (see above)
		Drop(oldest);
		dropped[(*dropped_count)++] = oldest;
	}
	uint32_t i = 0;
	while (m_slot[i].live)
		++i;					// a free slot exists: m_pairs < kKeepPairs
	SSlot& s = m_slot[i];
	s.texture = texture;
	s.blender = blender;
	s.live = 1;
	s.exists = draw ? 1 : 0;
	s.too_big = too_big ? 1 : 0;
	s.video = video ? 1 : 0;
	s.bytes = bytes;
	s.used = frame;
	++m_pairs;
	m_bytes += bytes;
	m_videos += s.video;
	return (int32_t)i;
}

}
