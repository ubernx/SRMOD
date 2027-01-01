// See SrmDraw2DEnc.h. The builder runs inside every 2D draw of the game, so it only copies: no allocation after Init,
// no lock, no system call. The one piece of arithmetic is the end of a text (a sum of glyph widths), which decides
// whether the next text joins it; nothing of it reaches the game.

#include "SrmDraw2DEnc.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace srmd {

namespace {

const uint32_t kNone = ~0u;
const size_t kOutBytes = 1u << 20;	// the records of one list: at most about 0.5 MiB with k2DVertices

// Lower case, '/' as '\'.
char Norm(char c)
{
	if (c >= 'A' && c <= 'Z')
		return (char)(c - 'A' + 'a');
	return c == '/' ? '\\' : c;
}

bool SameName(const char* a, const char* b)
{
	for (; *a && *b; ++a, ++b)
		if (Norm(*a) != Norm(*b))
			return false;
	return !*a && !*b;
}

uint32_t Fnv(uint32_t h, const void* p, size_t n)
{
	const uint8_t* b = (const uint8_t*)p;
	for (size_t i = 0; i < n; ++i)
		h = (h ^ b[i]) * 16777619u;
	return h;
}

}	// namespace

// ---------------------------------------------------------------------------------------------
// Blenders
// ---------------------------------------------------------------------------------------------

uint8_t BlenderOf(const char* name)
{
	static const char* const names[] = { "hud\\default", "hud\\cursor", "hud\\movie", "font", "editor\\wire",
	                                     "hud\\fog_of_war" };
	if (!name)
		return B2D_OTHER;
	for (uint8_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
		if (SameName(name, names[i]))
			return i;
	return B2D_OTHER;
}

void CBlenderMap::Clear()
{
	memset(m_slot, 0, sizeof(m_slot));
	m_used = m_dead = m_refused = 0;
}

uint32_t CBlenderMap::Home(const void* key) const
{
	const uint32_t k = (uint32_t)(uintptr_t)key ^ (uint32_t)((uint64_t)(uintptr_t)key >> 32);
	return ((k >> 3) * 2654435761u) & (kSlots - 1);
}

void CBlenderMap::Insert(const void* key, uint8_t id)
{
	uint32_t i = Home(key);
	while (m_slot[i].state == 1)
		i = (i + 1) & (kSlots - 1);
	if (m_slot[i].state == 2)
		--m_dead;
	m_slot[i].key = key;
	m_slot[i].id = id;
	m_slot[i].state = 1;
	++m_used;
}

void CBlenderMap::Compact()
{
	uint32_t n = 0;
	for (uint32_t i = 0; i < kSlots; ++i)
		if (m_slot[i].state == 1 && n < kMost)
			m_keep[n++] = m_slot[i];
	memset(m_slot, 0, sizeof(m_slot));
	m_used = m_dead = 0;
	for (uint32_t i = 0; i < n; ++i)
		Insert(m_keep[i].key, m_keep[i].id);
}

void CBlenderMap::Set(const void* shader, const char* blender_name)
{
	if (!shader)
		return;
	const uint8_t id = BlenderOf(blender_name);
	for (uint32_t i = Home(shader); m_slot[i].state; i = (i + 1) & (kSlots - 1)) {
		SSlot& s = m_slot[i];
		if (s.state != 1 || s.key != shader)
			continue;
		if (id == B2D_OTHER) {
			// A shader of another blender lives at this address now.
			s.state = 2;
			--m_used;
			++m_dead;
		} else
			s.id = id;
		return;
	}
	if (id == B2D_OTHER)
		return;
	if (m_used + m_dead >= kMost && m_dead)
		Compact();
	if (m_used + m_dead >= kMost) {
		++m_refused;
		return;
	}
	Insert(shader, id);
}

uint8_t CBlenderMap::Get(const void* shader) const
{
	if (!shader)
		return B2D_OTHER;
	for (uint32_t i = Home(shader); m_slot[i].state; i = (i + 1) & (kSlots - 1))
		if (m_slot[i].state == 1 && m_slot[i].key == shader)
			return m_slot[i].id;
	return B2D_OTHER;
}

// ---------------------------------------------------------------------------------------------
// Rate
// ---------------------------------------------------------------------------------------------

bool C2DRate::Next(uint64_t now_qpc, uint64_t qpc_frequency, int hz)
{
	hz = hz < 10 ? 10 : hz > 240 ? 240 : hz;
	const uint64_t period = qpc_frequency / (uint64_t)hz;
	return m_gate.Pass(now_qpc, period ? period : 1);
}

// ---------------------------------------------------------------------------------------------
// Builder
// ---------------------------------------------------------------------------------------------

namespace {

// Fixed places of the parts in the buffer while a list grows; Finish moves them together (always downwards).
const size_t kCmdAt = sizeof(SFact2DList);
const size_t kTexAt = k2DHeadRoom;
const size_t kVideoAt = kTexAt + k2DTextures * sizeof(SFact2DName);
const size_t kVtxAt = k2DHeadRoom + k2DTableRoom;
const size_t kBytesAt = kVtxAt + (size_t)k2DVertices * sizeof(S2DVertex);

static_assert(sizeof(SFact2DList) == 32, "SFact2DList");
static_assert(sizeof(SFact2DCmd) == 56, "SFact2DCmd");
static_assert(kCmdAt + kMax2DCommands * sizeof(SFact2DCmd) <= k2DHeadRoom, "room of the commands");
static_assert(kVideoAt + k2DVideos * sizeof(SFact2DVideo) <= kVtxAt, "room of the tables");
static_assert(kBytesAt + k2DBytes <= k2DListBuffer, "room of the bytes");
static_assert(sizeof(S2DVertex) == 20, "S2DVertex");

}	// namespace

C2DListBuilder::C2DListBuilder()
	: m_buf(nullptr), m_cmd(nullptr), m_tex(nullptr), m_video(nullptr), m_vtx(nullptr), m_bytes(nullptr)
{
	m_done = true;
	Begin(false);
}

C2DListBuilder::~C2DListBuilder() { free(m_buf); }

bool C2DListBuilder::Init()
{
	if (m_buf)
		return true;
	m_buf = (uint8_t*)malloc(k2DListBuffer);
	if (!m_buf)
		return false;
	// The pages are touched here, not in the middle of a frame.
	memset(m_buf, 0, k2DListBuffer);
	m_cmd = (SFact2DCmd*)(m_buf + kCmdAt);
	m_tex = (SFact2DName*)(m_buf + kTexAt);
	m_video = (SFact2DVideo*)(m_buf + kVideoAt);
	m_vtx = (S2DVertex*)(m_buf + kVtxAt);
	m_bytes = (char*)(m_buf + kBytesAt);
	Begin(false);
	return true;
}

void C2DListBuilder::Begin(bool console)
{
	m_count = m_tex_count = m_video_count = m_vtx_count = m_byte_count = m_cut = m_runs = m_refused = 0;
	m_console = console;
	m_mask = m_scissor_on = false;
	memset(m_scissor, 0, sizeof(m_scissor));
	m_join = kNone;
	m_join_end = 0;
	m_done = !m_buf;
	Group(k2DGroupOther);
}

void C2DListBuilder::Group(uint32_t group)
{
	m_group = group < (uint32_t)kMax2DGroups ? group : (uint32_t)k2DGroupOther;
	m_skip = m_group == (uint32_t)k2DGroupConsole && !m_console;
}

void C2DListBuilder::Scissor(const int32_t* ltrb_or_null)
{
	m_scissor_on = ltrb_or_null != nullptr;
	if (ltrb_or_null)
		memcpy(m_scissor, ltrb_or_null, sizeof(m_scissor));
	else
		memset(m_scissor, 0, sizeof(m_scissor));
}

void C2DListBuilder::TextMask(bool on) { m_mask = on; }

uint16_t C2DListBuilder::Texture(const void* key, const char* name)
{
	if (!key || m_done)
		return 0;
	// The same texture usually comes several times in a row.
	if (m_tex_count && m_tex_key[m_tex_count - 1] == key)
		return (uint16_t)m_tex_count;
	for (uint32_t i = 0; i < m_tex_count; ++i)
		if (m_tex_key[i] == key)
			return (uint16_t)(i + 1);
	if (m_tex_count >= (uint32_t)k2DTextures)
		return 0;
	size_t len = name ? strlen(name) : 0;
	if (len > 255)
		len = 255;
	if (m_byte_count + len > (size_t)k2DBytes)
		return 0;
	memcpy(m_bytes + m_byte_count, name, len);
	m_tex[m_tex_count].at = m_byte_count;
	m_tex[m_tex_count].len = (uint32_t)len;
	m_byte_count += (uint32_t)len;
	m_tex_key[m_tex_count] = key;
	return (uint16_t)++m_tex_count;
}

SFact2DCmd* C2DListBuilder::NewCmd(uint8_t prim, uint8_t blender, uint16_t texture, uint32_t vertices, uint32_t bytes)
{
	if (m_skip || m_done)
		return nullptr;
	const bool new_run = !m_count || m_cmd[m_count - 1].group != m_group;
	if ((new_run && m_runs >= (uint32_t)kMax2DRuns) || m_count >= (uint32_t)kMax2DCommands ||
		vertices > (uint32_t)k2DVertices - m_vtx_count || bytes > (uint32_t)k2DBytes - m_byte_count) {
		++m_cut;
		return nullptr;
	}
	SFact2DCmd* c = m_cmd + m_count++;
	memset(c, 0, sizeof(*c));
	c->prim = prim;
	c->group = (uint8_t)m_group;
	c->blender = blender;
	c->has_scissor = m_scissor_on ? 1 : 0;
	memcpy(c->scissor, m_scissor, sizeof(m_scissor));
	c->texture = texture;
	c->first_vertex = m_vtx_count;
	c->vertex_count = vertices;
	m_vtx_count += vertices;
	m_runs += new_run;
	m_join = kNone;
	return c;
}

void C2DListBuilder::Quad(uint8_t blender, uint16_t texture, const S2DVertex& left_top, const S2DVertex& right_bottom,
                          uint32_t colour)
{
	SFact2DCmd* c = NewCmd(PRIM_QUAD, blender, texture, 2, 0);
	if (!c)
		return;
	c->colour = colour;
	S2DVertex* v = m_vtx + c->first_vertex;
	v[0] = left_top;
	v[1] = right_bottom;
	v[0].colour = v[1].colour = colour;
}

void C2DListBuilder::QuadRot(uint8_t blender, uint16_t texture, const S2DVertex corner[4])
{
	SFact2DCmd* c = NewCmd(PRIM_ROTATED, blender, texture, 4, 0);
	if (!c)
		return;
	c->colour = corner[0].colour;
	memcpy(m_vtx + c->first_vertex, corner, 4 * sizeof(S2DVertex));
}

void C2DListBuilder::Text(uint32_t font, uint16_t texture, float x, float y, float height, float scale, uint32_t colour,
                          uint32_t align, const char* text, const float* glyph_xyz, float interval_x)
{
	if (m_skip || m_done || !text || !*text)
		return;
	uint32_t len = 0;
	float width = 0;
	for (; len < (uint32_t)k2DMaxText && text[len]; ++len)
		if (glyph_xyz)
			width += glyph_xyz[(uint8_t)text[len] * 3 + 2];
	// As CGameFont::OnRender advances: width x interval x scale.
	const float end = x + width * interval_x * scale;
	const uint8_t flags = m_mask ? (uint8_t)F2D_MASKED : (uint8_t)0;

	if (m_join != kNone) {
		SFact2DCmd& j = m_cmd[m_join];
		const bool fits = j.text_len + len <= (uint32_t)k2DMaxText;
		const bool same = j.font == font && j.texture == texture && j.colour == colour && j.text_height == height &&
			j.text_scale == scale && align == 0 && j.flags == flags && j.group == m_group &&
			j.has_scissor == (m_scissor_on ? 1 : 0) && !memcmp(j.scissor, m_scissor, sizeof(m_scissor)) &&
			m_vtx[j.first_vertex].y == y && fabsf(x - m_join_end) <= 0.05f;
		// Its text has to be the last thing in the bytes; a texture name may have come in between.
		const bool last = j.text_at + j.text_len == m_byte_count;
		if (fits && same && (last ? len : j.text_len + len) <= (uint32_t)k2DBytes - m_byte_count) {
			if (!last) {
				memcpy(m_bytes + m_byte_count, m_bytes + j.text_at, j.text_len);
				j.text_at = m_byte_count;
				m_byte_count += j.text_len;
			}
			if (m_mask)
				memset(m_bytes + m_byte_count, '*', len);
			else
				memcpy(m_bytes + m_byte_count, text, len);
			m_byte_count += len;
			j.text_len += len;
			m_join_end = end;
			return;
		}
	}

	SFact2DCmd* c = NewCmd(PRIM_TEXT, B2D_FONT, texture, 1, len);
	if (!c)
		return;
	c->font = font;
	c->align = (uint8_t)(align > 255 ? 255 : align);
	c->flags = flags;
	c->colour = colour;
	c->text_height = height;
	c->text_scale = scale;
	c->text_at = m_byte_count;
	c->text_len = len;
	if (m_mask)
		memset(m_bytes + m_byte_count, '*', len);
	else
		memcpy(m_bytes + m_byte_count, text, len);
	m_byte_count += len;
	S2DVertex& v = m_vtx[c->first_vertex];
	v.x = x;
	v.y = y;
	v.u = v.v = 0;
	v.colour = colour;
	// Centred and right-aligned texts move by their own width: a next one cannot continue them.
	if (align == 0) {
		m_join = m_count - 1;
		m_join_end = end;
	}
}

void C2DListBuilder::Chunks(uint8_t prim, uint8_t blender, uint16_t texture, const S2DVertex* v, uint32_t count,
                            uint32_t step, uint32_t most)
{
	if (!v)
		return;
	count -= count % step;
	for (uint32_t at = 0; at < count; at += most) {
		const uint32_t n = count - at < most ? count - at : most;
		SFact2DCmd* c = NewCmd(prim, blender, texture, n, 0);
		if (!c) {
			if (m_skip || m_done)
				return;
			continue;
		}
		const S2DVertex* s = v + at;
		c->colour = s[0].colour;
		memcpy(m_vtx + c->first_vertex, s, n * sizeof(S2DVertex));
		for (uint32_t i = 1; i < n; ++i)
			if (s[i].colour != s[0].colour) {
				c->flags = F2D_VERTEX_COLOURS;
				break;
			}
	}
}

void C2DListBuilder::Tris(uint8_t blender, uint16_t texture, const S2DVertex* v, uint32_t count)
{
	Chunks(PRIM_TRIANGLES, blender, texture, v, count, 3, kMax2DTriangleVertices);
}

void C2DListBuilder::Lines(uint8_t blender, const S2DVertex* v, uint32_t count)
{
	Chunks(PRIM_LINES, blender, 0, v, count, 2, kMax2DLineVertices);
}

void C2DListBuilder::Video(uint16_t texture, uint32_t time_ms)
{
	if (m_skip || m_done || !texture)
		return;
	if (m_video_count >= (uint32_t)k2DVideos) {
		++m_cut;
		return;
	}
	m_video[m_video_count].texture = texture;
	m_video[m_video_count].time_ms = time_ms;
	++m_video_count;
}

const uint8_t* C2DListBuilder::Finish(uint16_t width, uint16_t height, uint8_t kind, uint32_t& size)
{
	size = 0;
	if (!m_buf)
		return nullptr;
	if (!m_done) {
		// Every part goes to the end of the one before it; each lies at or below its fixed place.
		size_t at = kCmdAt + (size_t)m_count * sizeof(SFact2DCmd);
		memmove(m_buf + at, m_tex, m_tex_count * sizeof(SFact2DName));
		at += m_tex_count * sizeof(SFact2DName);
		memmove(m_buf + at, m_video, m_video_count * sizeof(SFact2DVideo));
		at += m_video_count * sizeof(SFact2DVideo);
		memmove(m_buf + at, m_vtx, m_vtx_count * sizeof(S2DVertex));
		at += m_vtx_count * sizeof(S2DVertex);
		memmove(m_buf + at, m_bytes, m_byte_count);
		at += m_byte_count;
		SFact2DList h;
		memset(&h, 0, sizeof(h));
		h.width = width;
		h.height = height;
		h.kind = kind;
		h.count = m_count;
		h.vertex_count = m_vtx_count;
		h.texture_count = m_tex_count;
		h.video_count = m_video_count;
		h.bytes = m_byte_count;
		h.cut = m_cut;
		h.refused = (uint16_t)(m_refused < 0xFFFFu ? m_refused : 0xFFFFu);
		memcpy(m_buf, &h, sizeof(h));
		m_finished_size = (uint32_t)at;
		m_done = true;
	}
	size = m_finished_size;
	return m_buf;
}

// ---------------------------------------------------------------------------------------------
// Encoder
// ---------------------------------------------------------------------------------------------

C2DEncoder::C2DEncoder()
	: m_have(false), m_cmd(nullptr), m_vtx(nullptr), m_out(nullptr), m_tex_id(nullptr), m_font(nullptr), m_font_count(0),
	  m_font_age(0), m_last_font(0), m_written_count(0), m_cut(0), m_replaced(0), m_lists(0)
{
}

C2DEncoder::~C2DEncoder()
{
	free(m_cmd);
	free(m_vtx);
	free(m_out);
	free(m_tex_id);
	free(m_font);
}

bool C2DEncoder::Memory()
{
	if (m_cmd && m_vtx && m_out && m_tex_id && m_font)
		return true;
	if (!m_cmd)
		m_cmd = (S2DCmd*)malloc(kMax2DCommands * sizeof(S2DCmd));
	if (!m_vtx)
		m_vtx = (S2DVertex*)malloc((size_t)k2DVertices * sizeof(S2DVertex));
	if (!m_out)
		m_out = (uint8_t*)malloc(kOutBytes);
	if (!m_tex_id)
		m_tex_id = (uint32_t*)malloc(k2DTextures * sizeof(uint32_t));
	if (!m_font)
		m_font = (SFont*)calloc(k2DFonts, sizeof(SFont));
	return m_cmd && m_vtx && m_out && m_tex_id && m_font;
}

void C2DEncoder::TakeStart(CGroupOut&)
{
	Memory();
	m_state.Reset();
	m_have = false;
	m_font_count = m_font_age = m_last_font = 0;
	m_written_count = 0;
	m_cut = m_replaced = m_lists = 0;
}

void C2DEncoder::Epoch(uint32_t, CGroupOut&)
{
	// The slots hold inside one epoch only (E.6). Font serials are unique in the take and stay.
	m_state.Reset();
	m_have = false;
}

void C2DEncoder::Key(uint64_t t_us, CGroupOut& out)
{
	// A reader that starts at this group needs the whole list that is on the screen, also when no frame is
	// presented in the group (window inactive, a long load step).
	if (!m_have || !Memory())
		return;
	const S2DList& held = m_state.List();
	if (held.count > (uint32_t)kMax2DCommands || held.vertex_total > (uint32_t)k2DVertices)
		return;
	S2DList copy = held;
	memcpy(m_cmd, held.cmd, held.count * sizeof(S2DCmd));
	memcpy(m_vtx, held.vtx, held.vertex_total * sizeof(S2DVertex));
	copy.cmd = m_cmd;
	copy.vtx = m_vtx;
	Emit(copy, true, t_us, out);
}

void C2DEncoder::Idle(uint64_t t_us, CGroupOut& out)
{
	uint8_t body[16];
	SEvtNote note;
	if (m_cut) {
		note.kind = NOTE_LIST_CUT;
		note.count = m_cut;
		m_cut = 0;
		out.Put(BT_EVT, t_us, EVT_NOTE, body, Encode(note, body, sizeof(body)));
	}
	if (m_replaced) {
		note.kind = NOTE_NOT_FINITE;
		note.count = m_replaced;
		m_replaced = 0;
		out.Put(BT_EVT, t_us, EVT_NOTE, body, Encode(note, body, sizeof(body)));
	}
}

void C2DEncoder::Fact(uint16_t ring_type, uint64_t t_us, const void* p, uint32_t n, CGroupOut& out)
{
	if (!Memory()) {
		out.Put(BT_UI2D, t_us, UI2D_LIST, nullptr, SIZE_MAX);
		return;
	}
	if (ring_type == UF_LIST) {
		List((const uint8_t*)p, n, t_us, out);
		return;
	}
	if (ring_type != UF_FONT)
		return;
	SFact2DFont f;
	if (n < sizeof(f))
		return;
	memcpy(&f, p, sizeof(f));
	if (f.count > kMaxGlyphs || (size_t)f.name_len + f.texture_len != n - sizeof(f) || !f.name_len)
		return;
	const char* name = (const char*)p + sizeof(f);
	FontFact(f, name, name + f.name_len, t_us, out);
}

float C2DEncoder::Finite(float v)
{
	if (BitsFinite(FloatBits(v)))
		return v;
	++m_replaced;
	return 0.f;
}

bool C2DEncoder::Written(uint32_t font, uint32_t hash, bool& other_table) const
{
	other_table = false;
	for (uint32_t i = 0; i < m_written_count; ++i)
		if (m_written[i].font == font) {
			other_table = m_written[i].hash != hash;
			return !other_table;
		}
	return false;
}

void C2DEncoder::FontFact(const SFact2DFont& f, const char* name, const char* texture, uint64_t, CGroupOut& out)
{
	uint32_t hash = 2166136261u;
	hash = Fnv(hash, &f.texture_width, sizeof(f.texture_width));
	hash = Fnv(hash, &f.texture_height, sizeof(f.texture_height));
	const float floats[3] = { f.line_height, f.interval_x, f.interval_y };
	hash = Fnv(hash, floats, sizeof(floats));
	hash = Fnv(hash, &f.count, sizeof(f.count));
	hash = Fnv(hash, f.glyph, f.count * sizeof(SFontGlyph));

	// The slot of this serial, a free one or the oldest one.
	uint32_t slot = kNone;
	for (uint32_t i = 0; i < m_font_count && slot == kNone; ++i)
		if (m_font[i].serial == f.serial)
			slot = i;
	if (slot == kNone && m_font_count < (uint32_t)k2DFonts)
		slot = m_font_count++;
	if (slot == kNone) {
		slot = 0;
		for (uint32_t i = 1; i < m_font_count; ++i)
			if (m_font[i].age < m_font[slot].age)
				slot = i;
	}
	SFont& s = m_font[slot];
	memset(&s, 0, sizeof(s));
	s.serial = f.serial;
	s.hash = hash;
	s.age = ++m_font_age;
	s.font = out.Dict(DK_FONT, name, f.name_len);
	bool other = false;
	if (s.font && !Written(s.font, hash, other) && other) {
		// The same name with another table (another interval, another letter table): a font of its own, named
		// "<name>.<hash>" inside the name character set of E.12 (at most 128 bytes).
		static const char hex[] = "0123456789abcdef";
		char alt[128];
		const uint32_t len = f.name_len < 119 ? f.name_len : 119;
		memcpy(alt, name, len);
		alt[len] = '.';
		for (int i = 0; i < 8; ++i)
			alt[len + 1 + i] = hex[(hash >> (28 - 4 * i)) & 15];
		s.font = out.Dict(DK_FONT, alt, len + 9);
	}
	s.texture = f.texture_len ? out.Dict(DK_TEXTURE, texture, f.texture_len) : 0;
	s.record.font = s.font;
	s.record.texture = s.texture;
	s.record.texture_width = f.texture_width;
	s.record.texture_height = f.texture_height;
	s.record.line_height = f.line_height;
	s.record.interval_x = f.interval_x;
	s.record.interval_y = f.interval_y;
	s.record.count = f.count;
	memcpy(s.glyph, f.glyph, f.count * sizeof(SFontGlyph));
	m_last_font = slot;
}

uint32_t C2DEncoder::FontOf(uint32_t serial, uint64_t t_us, CGroupOut& out)
{
	if (!serial)
		return 0;
	uint32_t slot = m_last_font;
	if (slot >= m_font_count || m_font[slot].serial != serial) {
		slot = kNone;
		for (uint32_t i = 0; i < m_font_count && slot == kNone; ++i)
			if (m_font[i].serial == serial)
				slot = i;
		if (slot == kNone)
			return 0;
		m_last_font = slot;
	}
	SFont& s = m_font[slot];
	if (!s.font)
		return 0;
	bool other;
	if (Written(s.font, s.hash, other))
		return s.font;
	if (other)
		return 0;
	// DICT FONT, once per font, before its first text (E.6a).
	uint8_t body[32 + kMaxGlyphs * 6];
	s.record.items = s.glyph;
	const size_t n = Encode(s.record, body, sizeof(body));
	if (!n || !out.Put(BT_DICT, t_us, DICT_FONT, body, n))
		return 0;
	if (m_written_count < sizeof(m_written) / sizeof(m_written[0])) {
		m_written[m_written_count].font = s.font;
		m_written[m_written_count].hash = s.hash;
		++m_written_count;
	}
	return s.font;
}

void C2DEncoder::List(const uint8_t* p, uint32_t n, uint64_t t_us, CGroupOut& out)
{
	// The payload comes from the sink of this process, but it is read as if it came from anywhere.
	SFact2DList h;
	if (n < sizeof(h)) {
		out.Put(BT_UI2D, t_us, UI2D_LIST, nullptr, SIZE_MAX);
		return;
	}
	memcpy(&h, p, sizeof(h));
	const uint64_t need = (uint64_t)sizeof(h) + (uint64_t)h.count * sizeof(SFact2DCmd) +
		(uint64_t)h.texture_count * sizeof(SFact2DName) + (uint64_t)h.video_count * sizeof(SFact2DVideo) +
		(uint64_t)h.vertex_count * sizeof(S2DVertex) + h.bytes;
	if (h.count > (uint32_t)kMax2DCommands || h.texture_count > (uint32_t)k2DTextures ||
		h.video_count > (uint32_t)k2DVideos || h.vertex_count > (uint32_t)k2DVertices || h.bytes > (uint32_t)k2DBytes ||
		h.kind > 2 || need != n) {
		out.Put(BT_UI2D, t_us, UI2D_LIST, nullptr, SIZE_MAX);
		return;
	}
	const uint8_t* cmds = p + sizeof(h);
	const uint8_t* names = cmds + (size_t)h.count * sizeof(SFact2DCmd);
	const uint8_t* videos = names + (size_t)h.texture_count * sizeof(SFact2DName);
	const uint8_t* verts = videos + (size_t)h.video_count * sizeof(SFact2DVideo);
	const char* bytes = (const char*)(verts + (size_t)h.vertex_count * sizeof(S2DVertex));
	m_cut += h.cut;
	m_replaced += h.refused;

	for (uint32_t i = 0; i < h.texture_count; ++i) {
		SFact2DName nm;
		memcpy(&nm, names + i * sizeof(nm), sizeof(nm));
		m_tex_id[i] = nm.len && nm.len <= h.bytes && nm.at <= h.bytes - nm.len ? out.Dict(DK_TEXTURE, bytes + nm.at, nm.len) : 0;
	}

	uint32_t k = 0, vk = 0;
	for (uint32_t i = 0; i < h.count; ++i) {
		SFact2DCmd fc;
		memcpy(&fc, cmds + i * sizeof(fc), sizeof(fc));
		const uint32_t vc = fc.vertex_count;
		bool ok = fc.prim >= PRIM_QUAD && fc.prim <= PRIM_LINES && fc.group < (uint32_t)kMax2DGroups &&
			(fc.blender <= B2D_FOG_OF_WAR || fc.blender == B2D_OTHER) && fc.texture <= h.texture_count &&
			vc <= h.vertex_count && fc.first_vertex <= h.vertex_count - vc;
		if (ok) {
			switch (fc.prim) {
			case PRIM_QUAD: ok = vc == 2; break;
			case PRIM_ROTATED: ok = vc == 4; break;
			case PRIM_TEXT:
				ok = vc == 1 && fc.text_len && fc.text_len <= (uint32_t)k2DMaxText && fc.text_len <= h.bytes &&
					fc.text_at <= h.bytes - fc.text_len && !memchr(bytes + fc.text_at, 0, fc.text_len);
				break;
			case PRIM_TRIANGLES: ok = vc && vc % 3 == 0 && vc <= (uint32_t)kMax2DTriangleVertices; break;
			default: ok = vc && vc % 2 == 0 && vc <= (uint32_t)kMax2DLineVertices; break;
			}
		}
		S2DCmd c;
		memset(&c, 0, sizeof(c));
		if (ok && fc.prim == PRIM_TEXT) {
			c.font = FontOf(fc.font, t_us, out);
			ok = c.font != 0;
		}
		if (!ok) {
			++m_cut;
			continue;
		}
		c.prim = fc.prim;
		c.group = fc.group;
		c.blender = fc.blender;
		c.flags = (uint8_t)(fc.flags & (fc.prim == PRIM_TEXT ? F2D_MASKED
			: fc.prim == PRIM_TRIANGLES || fc.prim == PRIM_LINES ? F2D_VERTEX_COLOURS : 0));
		c.has_scissor = fc.has_scissor ? 1 : 0;
		if (c.has_scissor)
			memcpy(c.scissor, fc.scissor, sizeof(c.scissor));
		c.texture = fc.texture ? m_tex_id[fc.texture - 1] : 0;
		c.colour = fc.colour;
		if (fc.prim == PRIM_TEXT) {
			c.align = fc.align;
			c.text_height = Finite(fc.text_height);
			c.text_scale = Finite(fc.text_scale);
			// F.9: the account and the computer have no place in the picture either (a list of saves shows "<account>_autosave"),
			// nor has a password that stands in the console.
			c.text[out.TreatDrawn(fc.group == (uint32_t)k2DGroupConsole, bytes + fc.text_at, fc.text_len, c.text, k2DMaxText)] = 0;
		}
		c.first_vertex = vk;
		c.vertex_count = vc;
		for (uint32_t j = 0; j < vc; ++j) {
			S2DVertex v;
			memcpy(&v, verts + (size_t)(fc.first_vertex + j) * sizeof(v), sizeof(v));
			v.x = Finite(v.x);
			v.y = Finite(v.y);
			v.u = Finite(v.u);
			v.v = Finite(v.v);
			m_vtx[vk++] = v;
		}
		m_cmd[k++] = c;
	}

	S2DList list;
	memset(&list, 0, sizeof(list));
	list.width = h.width;
	list.height = h.height;
	list.kind = h.kind;
	list.count = k;
	list.cmd = m_cmd;
	list.vtx = m_vtx;
	list.vertex_total = vk;
	Emit(list, false, t_us, out);

	// Video time is not part of the list (E.6a VIDEO).
	for (uint32_t i = 0; i < h.video_count; ++i) {
		SFact2DVideo fv;
		memcpy(&fv, videos + i * sizeof(fv), sizeof(fv));
		SUi2dVideo v;
		v.texture = fv.texture && fv.texture <= h.texture_count ? m_tex_id[fv.texture - 1] : 0;
		v.time_ms = fv.time_ms;
		if (!v.texture)
			continue;
		uint8_t body[16];
		const size_t bn = Encode(v, body, sizeof(body));
		out.Put(BT_UI2D, t_us, UI2D_VIDEO, bn ? body : nullptr, bn ? bn : SIZE_MAX);
	}
}

void C2DEncoder::Emit(const S2DList& list, bool full, uint64_t t_us, CGroupOut& out)
{
	size_t written = 0;
	uint32_t records = 0;
	if (!m_state.Diff(list, full, m_out, kOutBytes, written, records)) {
		out.Put(BT_UI2D, t_us, UI2D_LIST, nullptr, SIZE_MAX);
		return;
	}
	CRecordReader r;
	r.Begin(m_out, written, t_us);
	uint64_t t;
	uint8_t type;
	const uint8_t* body;
	size_t n;
	bool ok = true;
	while (ok && r.Next(t, type, body, n))
		ok = out.Put(BT_UI2D, t, type, body, n);
	if (!ok || r.Bad()) {
		// The file lost a part of the list: the next one has to set all its slots again.
		m_state.Reset();
		m_have = false;
		return;
	}
	m_have = true;
	++m_lists;
}

}	// namespace srmd
