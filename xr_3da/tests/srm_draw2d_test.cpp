// Standalone unit test of srm_demo/dev/SrmDraw2DEnc (not part of any vcxproj): what the 2D sink collects comes out of
// the UI2D records through C2DListState as the same lists (E.6a, slots per group and the run table), texts that
// continue each other are joined, the console group is left out, edit text is masked, the limits are counted, DICT
// FONT is written once per font before its first text, key groups and epochs give complete lists, the rate limit and
// the blender map do what their header says. Prints the cost per command of the builder.
// From Git Bash at the root of the repository, plain and with the arithmetic of the game:
//
//   D=../srm_demo; F="$D/dev/SrmDraw2DEnc.cpp $D/rec/SrmRing.cpp $D/rec/SrmWriter.cpp $D/rec/SrmSanitise.cpp"
//   F="$F $D/rec/SrmTakeFiles.cpp $D/rec/SrmTakeMachine.cpp $D/format/SrmContainer.cpp $D/format/SrmCodec.cpp"
//   F="$F $D/format/SrmRecords.cpp $D/format/SrmRecordsWorld.cpp $D/format/SrmIndex.cpp $D/format/SrmDeflate.cpp"
//   F="$F $D/crypto/SrmSha256.cpp $D/crypto/SrmCryptoCng.cpp $D/crypto/SrmSeal.cpp ../../libraries/Release/srm_zlib.lib"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_draw2d_test /O2 /MD $F"
//   ... and the same line with /arch:SSE /fp:fast /DSRM_TEST_X87_24
#include "srm_demo/dev/SrmDraw2DEnc.h"

#include <float.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <limits>
#include <random>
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

// ---------------------------------------------------------------------------------------------
// One take: the encoder fed group by group, the records read back
// ---------------------------------------------------------------------------------------------

struct SRec
{
	uint8_t block;
	uint64_t t;
	uint8_t type;
	std::vector<uint8_t> body;
	uint32_t group;
};

// The model of one command as a reader sees it, with names instead of ids.
struct SCmd
{
	uint8_t prim = 0, group = 0, blender = 0, align = 0, flags = 0, has_scissor = 0;
	std::string texture, font, text;
	uint32_t colour = 0;
	int32_t scissor[4] = { 0, 0, 0, 0 };
	float height = 0, scale = 0;
	std::vector<S2DVertex> v;
};

static const uint64_t kSpan = 1000000000ull;

struct STake
{
	CGroupOut out;
	C2DEncoder enc;
	uint32_t epoch = 0;
	uint64_t base = 0;
	uint32_t group_no = 0;
	std::vector<SRec> recs;			// of all groups so far
	std::vector<uint32_t> key_groups;

	STake()
	{
		SPrivacyNames names = SPrivacyNames();
		strcpy_s(names.user, "player");
		check(out.TakeStart(names, 0, 10000000), "TakeStart");
		enc.TakeStart(out);
		out.Open(0);
		out.Now(kSpan);
		enc.Key(0, out);
		key_groups.push_back(0);
	}
	// Closes the open group and opens the next one.
	void group(bool key = false, bool new_epoch = false)
	{
		close();
		++group_no;
		base += kSpan;
		if (new_epoch)
			++epoch;
		out.Open(epoch);
		out.Now(base + kSpan);
		if (new_epoch)
			enc.Epoch(epoch, out);
		if (key || new_epoch) {
			enc.Key(base, out);
			key_groups.push_back(group_no);
		}
	}
	void close()
	{
		enc.Idle(base + kSpan, out);
		SGroupBlock b;
		while (out.Block(b)) {
			CRecordReader r;
			r.Begin(b.payload, b.size, b.t_us);
			uint64_t t;
			uint8_t type;
			const uint8_t* body;
			size_t n;
			while (r.Next(t, type, body, n)) {
				SRec x;
				x.block = b.type;
				x.t = t;
				x.type = type;
				x.body.assign(body, body + n);
				x.group = group_no;
				recs.push_back(x);
			}
			check(!r.Bad(), "a block that reads");
		}
	}
	void list(const uint8_t* p, uint32_t n, uint64_t t = 0) { enc.Fact(UF_LIST, base + t, p, n, out); }
	void list(C2DListBuilder& b, uint8_t kind = 0, uint64_t t = 0)
	{
		uint32_t n = 0;
		const uint8_t* p = b.Finish(1920, 1080, kind, n);
		check(p != nullptr, "Finish gives a payload");
		if (p)
			list(p, n, t);
	}
	std::string name(uint32_t id) const
	{
		const char* s;
		uint32_t n;
		return id ? (out.Text(id, s, n) ? std::string(s, n) : std::string("<bad>")) : std::string();
	}
	// Notes of a kind written so far.
	uint64_t notes(uint8_t kind) const
	{
		uint64_t sum = 0;
		for (const SRec& r : recs)
			if (r.block == BT_EVT && r.type == EVT_NOTE) {
				SEvtNote note;
				if (Decode(r.body.data(), r.body.size(), note) && note.kind == kind)
					sum += note.count;
			}
		return sum;
	}
};

// A font fact with a table that is a function of 'seed'.
struct SFontData
{
	std::vector<float> xyz;			// 256 x { u, v, width }, as CGameFont::TCMap
	std::vector<uint8_t> fact;
	float interval = 1.f;
};

static SFontData font_fact(uint32_t serial, const std::string& name, uint32_t seed, float interval = 1.f)
{
	SFontData d;
	d.interval = interval;
	d.xyz.resize(256 * 3);
	SFact2DFont f;
	memset(&f, 0, sizeof(f));
	f.serial = serial;
	f.texture_width = 512;
	f.texture_height = 256;
	f.line_height = 16;
	f.interval_x = interval;
	f.interval_y = 1;
	f.count = 256;
	for (int i = 0; i < 256; ++i) {
		const float w = (float)(5 + (i * 7 + seed) % 11);
		d.xyz[i * 3 + 0] = (float)((i % 16) * 32);
		d.xyz[i * 3 + 1] = (float)((i / 16) * 16);
		d.xyz[i * 3 + 2] = w;
		f.glyph[i].u0 = (uint16_t)d.xyz[i * 3 + 0];
		f.glyph[i].v0 = (uint16_t)d.xyz[i * 3 + 1];
		f.glyph[i].w = (uint16_t)w;
	}
	const std::string tex = "ui\\" + name;
	f.name_len = (uint16_t)name.size();
	f.texture_len = (uint16_t)tex.size();
	d.fact.assign((const uint8_t*)&f, (const uint8_t*)&f + sizeof(f));
	d.fact.insert(d.fact.end(), name.begin(), name.end());
	d.fact.insert(d.fact.end(), tex.begin(), tex.end());
	return d;
}

static void push_font(STake& take, const SFontData& d, uint64_t t = 0)
{
	take.enc.Fact(UF_FONT, take.base + t, d.fact.data(), (uint32_t)d.fact.size(), take.out);
}

// Reads every UI2D record from group 'from' on into a fresh reader and gives the lists in order. no_key: leave out
// the lists that Key wrote (at the start of a group; the tests give their lists later times).
static std::vector<std::vector<SCmd>> read_lists(const STake& take, uint32_t from, std::vector<uint8_t>* kinds = nullptr,
                                                 bool no_key = false)
{
	std::vector<std::vector<SCmd>> lists;
	C2DListState reader;
	for (const SRec& r : take.recs) {
		if (r.group < from || r.block != BT_UI2D)
			continue;
		if (!reader.Apply(r.type, r.body.data(), r.body.size()))
			continue;
		if (no_key && r.t % kSpan == 0)
			continue;
		const S2DList& l = reader.List();
		std::vector<SCmd> cmds;
		for (uint32_t i = 0; i < l.count; ++i) {
			const S2DCmd& c = l.cmd[i];
			SCmd m;
			m.prim = c.prim;
			m.group = c.group;
			m.blender = c.blender;
			m.align = c.align;
			m.flags = (uint8_t)(c.flags & ~F2D_SCISSOR);
			m.has_scissor = c.has_scissor;
			m.texture = take.name(c.texture);
			if (c.prim == PRIM_TEXT) {
				m.font = take.name(c.font);
				m.text = c.text;
				m.height = c.text_height;
				m.scale = c.text_scale;
			}
			m.colour = c.colour;
			memcpy(m.scissor, c.scissor, sizeof(m.scissor));
			m.v.assign(l.vtx + c.first_vertex, l.vtx + c.first_vertex + c.vertex_count);
			cmds.push_back(m);
		}
		lists.push_back(cmds);
		if (kinds)
			kinds->push_back(l.kind);
	}
	return lists;
}

static bool near_px(float a, float b) { return fabsf(a - b) <= 1.f / 32 + 1e-3f; }
static bool near_uv(float a, float b) { return fabsf(a - b) <= 1.f / 8192 + 1e-5f; }

static void same(const std::vector<SCmd>& got, const std::vector<SCmd>& want, const std::string& what)
{
	eq(got.size(), want.size(), what + ": commands");
	for (size_t i = 0; i < got.size() && i < want.size(); ++i) {
		const SCmd& g = got[i];
		const SCmd& w = want[i];
		const std::string at = what + ", command " + std::to_string(i);
		bool ok = g.prim == w.prim && g.group == w.group && g.blender == w.blender && g.flags == w.flags &&
			g.has_scissor == w.has_scissor && g.texture == w.texture && g.colour == w.colour && g.v.size() == w.v.size();
		if (w.has_scissor)
			ok = ok && !memcmp(g.scissor, w.scissor, sizeof(g.scissor));
		if (w.prim == PRIM_TEXT)
			ok = ok && g.font == w.font && g.text == w.text && g.height == w.height && g.scale == w.scale &&
				g.align == w.align;
		for (size_t k = 0; ok && k < g.v.size(); ++k) {
			ok = near_px(g.v[k].x, w.v[k].x) && near_px(g.v[k].y, w.v[k].y);
			if (w.prim != PRIM_LINES && w.prim != PRIM_TEXT)
				ok = ok && near_uv(g.v[k].u, w.v[k].u) && near_uv(g.v[k].v, w.v[k].v);
			if (w.flags & F2D_VERTEX_COLOURS)
				ok = ok && g.v[k].colour == w.v[k].colour;
		}
		check(ok, at + " (prim " + std::to_string(g.prim) + "/" + std::to_string(w.prim) + ", text '" + g.text + "'/'" +
			w.text + "', texture '" + g.texture + "'/'" + w.texture + "')");
		if (!ok)
			return;
	}
}

static S2DVertex vtx(float x, float y, float u = 0, float v = 0, uint32_t colour = 0xFFFFFFFFu)
{
	S2DVertex r;
	r.x = x;
	r.y = y;
	r.u = u;
	r.v = v;
	r.colour = colour;
	return r;
}

static SCmd quad_cmd(uint8_t group, uint8_t blender, const std::string& tex, S2DVertex a, S2DVertex b, uint32_t colour)
{
	SCmd m;
	m.prim = PRIM_QUAD;
	m.group = group;
	m.blender = blender;
	m.texture = tex;
	m.colour = colour;
	m.v = { a, b };
	return m;
}

static SCmd text_cmd(uint8_t group, const std::string& font, const std::string& text, float x, float y, float h,
                     float scale, uint32_t colour, uint8_t align = 0, uint8_t flags = 0)
{
	SCmd m;
	m.prim = PRIM_TEXT;
	m.group = group;
	m.blender = B2D_FONT;
	m.texture = "ui\\" + font;
	m.font = font;
	m.text = text;
	m.height = h;
	m.scale = scale;
	m.colour = colour;
	m.align = align;
	m.flags = flags;
	m.v = { vtx(x, y) };
	return m;
}

// ---------------------------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------------------------

// Random lists of every primitive through builder, encoder and reader: the reader has the builder's lists, also when
// it starts at any key group.
static void test_random_lists()
{
	std::mt19937 rng(1234);
	auto uni = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
	auto pick = [&](int n) { return (int)(rng() % (uint32_t)n); };
	for (int round = 0; round < 12; ++round) {
		STake take;
		C2DListBuilder b;
		check(b.Init(), "Init");
		const SFontData f1 = font_fact(1, "font_a", 3), f2 = font_fact(2, "font_b", 8, 1.25f);
		push_font(take, f1);
		push_font(take, f2);
		static const char* tex_names[] = { "ui\\ui_hud", "ui\\ui_icons", "ui\\ui_pda", "intro\\movie", "ui\\ui_map" };
		std::vector<std::vector<SCmd>> want;
		// Lists that stay alike from one to the next, as a HUD does: a few commands change each time.
		std::vector<SCmd> model;
		for (int li = 0; li < 60; ++li) {
			if (li && li % 7 == 0)
				take.group(li % 14 == 0);
			if (model.empty() || pick(10) == 0) {
				model.clear();
				const int count = 1 + pick(120);
				for (int i = 0; i < count; ++i) {
					SCmd m;
					m.group = (uint8_t)(1 + pick(17));
					m.prim = (uint8_t)(1 + pick(5));
					m.colour = (uint32_t)rng();
					m.has_scissor = pick(4) == 0;
					if (m.has_scissor) {
						m.scissor[0] = pick(500);
						m.scissor[1] = pick(500);
						m.scissor[2] = 500 + pick(500);
						m.scissor[3] = 500 + pick(500);
					}
					if (m.prim == PRIM_TEXT) {
						const bool second = pick(2) == 0;
						m.font = second ? "font_b" : "font_a";
						m.texture = "ui\\" + m.font;
						m.blender = B2D_FONT;
						const int len = 1 + pick(40);
						for (int k = 0; k < len; ++k)
							m.text += (char)(' ' + 1 + pick(90));
						// No path: the text rule of F.9 would shorten it.
						for (char& ch : m.text)
							if (ch == ':' || ch == '\\')
								ch = '.';
						// Right-aligned or on a line of its own: no join.
						m.align = (uint8_t)pick(3);
						m.height = uni(8, 30);
						m.scale = uni(0.5f, 2);
						m.v = { vtx(uni(0, 1900), (float)(i * 3)) };
					} else {
						static const uint8_t blenders[] = { 0, 1, 2, 4, 5, 255 };
						m.blender = blenders[pick(6)];
						m.texture = m.prim == PRIM_LINES || pick(5) == 0 ? std::string() : tex_names[pick(5)];
						uint32_t n = m.prim == PRIM_QUAD ? 2 : m.prim == PRIM_ROTATED ? 4 : m.prim == PRIM_TRIANGLES
							? 3 * (1 + pick(8)) : 2 * (1 + pick(8));
						const bool colours = (m.prim == PRIM_TRIANGLES || m.prim == PRIM_LINES) && pick(2) == 0;
						for (uint32_t k = 0; k < n; ++k)
							m.v.push_back(vtx(uni(-50, 1950), uni(-50, 1130), uni(-2, 2), uni(-2, 2),
								colours && k ? (uint32_t)rng() : m.colour));
						if (m.prim == PRIM_QUAD || m.prim == PRIM_ROTATED)
							for (S2DVertex& v : m.v)
								v.colour = m.colour;
						if (colours && n > 1)
							m.flags = F2D_VERTEX_COLOURS;
					}
					model.push_back(m);
				}
			} else {
				for (int k = pick(4); k >= 0; --k) {
					SCmd& m = model[pick((int)model.size())];
					m.colour = (uint32_t)rng();
					if (m.prim == PRIM_QUAD || m.prim == PRIM_ROTATED || m.prim == PRIM_TEXT)
						for (S2DVertex& v : m.v)
							v.colour = m.colour;
					else if (!(m.flags & F2D_VERTEX_COLOURS))
						for (S2DVertex& v : m.v)
							v.colour = m.colour;
					else
						m.v[0].colour = m.colour;
				}
			}
			// The sink side: the model drawn through the builder.
			b.Begin(true);
			for (const SCmd& m : model) {
				b.Group(m.group);
				b.Scissor(m.has_scissor ? m.scissor : nullptr);
				const uint16_t tex = m.texture.empty() ? 0 : b.Texture(m.texture.c_str(), m.texture.c_str());
				if (m.prim == PRIM_QUAD)
					b.Quad(m.blender, tex, m.v[0], m.v[1], m.colour);
				else if (m.prim == PRIM_ROTATED)
					b.QuadRot(m.blender, tex, m.v.data());
				else if (m.prim == PRIM_TRIANGLES)
					b.Tris(m.blender, tex, m.v.data(), (uint32_t)m.v.size());
				else if (m.prim == PRIM_LINES)
					b.Lines(m.blender, m.v.data(), (uint32_t)m.v.size());
				else {
					const SFontData& f = m.font == "font_a" ? f1 : f2;
					b.Text(m.font == "font_a" ? 1 : 2, tex, m.v[0].x, m.v[0].y, m.height, m.scale, m.colour, m.align,
						m.text.c_str(), f.xyz.data(), f.interval);
				}
			}
			eq(b.Cuts(), 0, "random: nothing cut");
			take.list(b, (uint8_t)(li % 3), 1000 + li);
			want.push_back(model);
		}
		take.close();
		std::vector<uint8_t> kinds;
		std::vector<std::vector<SCmd>> got = read_lists(take, 0, &kinds, true);
		eq(got.size(), want.size(), "random: lists");
		// Key groups add the held list once more each.
		eq(take.enc.Lists(), want.size() + take.key_groups.size() - 1, "random: lists written with the key ones");
		for (size_t i = 0; i < want.size() && i < got.size(); ++i) {
			same(got[i], want[i], "random round " + std::to_string(round) + " list " + std::to_string(i));
			eq(kinds[i], i % 3, "random: kind");
		}
		// From every key group on.
		for (uint32_t key : take.key_groups) {
			std::vector<std::vector<SCmd>> from = read_lists(take, key);
			check(!from.empty(), "lists after key group " + std::to_string(key));
			if (!from.empty())
				same(from.back(), want.back(), "from key group " + std::to_string(key));
		}
		eq(take.notes(NOTE_LIST_CUT), 0, "random: no cut note");
		eq(take.notes(NOTE_NOT_FINITE), 0, "random: no replaced note");
	}
}

// The key group repeats the held list in full: a reader that starts there has it before any other list.
static void test_key_and_epoch()
{
	STake take;
	C2DListBuilder b;
	b.Init();
	b.Begin(false);
	b.Group(1);
	b.Quad(0, b.Texture("t1", "ui\\t1"), vtx(10, 10, 0, 0), vtx(20, 20, 1, 1), 0xFF00FF00u);
	take.list(b);
	take.group(true);
	take.close();
	std::vector<std::vector<SCmd>> from = read_lists(take, take.key_groups.back());
	eq(from.size(), 1, "key: one list in the key group");
	if (!from.empty()) {
		std::vector<SCmd> want = { quad_cmd(1, 0, "ui\\t1", vtx(10, 10, 0, 0, 0xFF00FF00u), vtx(20, 20, 1, 1, 0xFF00FF00u), 0xFF00FF00u) };
		same(from[0], want, "key: the held list");
	}
	// The first list of the key group is a full one: it has the run table.
	for (const SRec& r : take.recs)
		if (r.group == take.key_groups.back() && r.block == BT_UI2D && r.type == UI2D_LIST) {
			SUi2dListView v;
			check(Decode(r.body.data(), r.body.size(), v) && (v.flags & ULF_RUNS) && v.set_count == 1, "key: LIST with runs, one SET");
			break;
		}
	// New epoch: no list held, the next one is full; the old held list is not repeated.
	take.group(false, true);
	const size_t before = take.recs.size();
	b.Begin(false);
	b.Group(2);
	b.Quad(3, 0, vtx(1, 2), vtx(3, 4), 0x11223344u);
	take.list(b);
	take.close();
	uint32_t lists = 0, sets = 0;
	for (size_t i = before; i < take.recs.size(); ++i) {
		const SRec& r = take.recs[i];
		if (r.block != BT_UI2D)
			continue;
		if (r.type == UI2D_LIST) {
			SUi2dListView v;
			check(Decode(r.body.data(), r.body.size(), v) && (v.flags & ULF_RUNS), "epoch: full list");
			++lists;
		}
		sets += r.type == UI2D_SET;
	}
	eq(lists, 1, "epoch: one list (the old one is not repeated)");
	eq(sets, 1, "epoch: one SET");
	// An unchanged list costs a LIST without SET.
	take.group();
	const size_t before2 = take.recs.size();
	b.Begin(false);
	b.Group(2);
	b.Quad(3, 0, vtx(1, 2), vtx(3, 4), 0x11223344u);
	take.list(b);
	take.close();
	uint32_t n = 0;
	for (size_t i = before2; i < take.recs.size(); ++i)
		n += take.recs[i].block == BT_UI2D;
	eq(n, 1, "unchanged list: LIST alone");
}

// Joined texts: the speedometer draws one character per call, each where the one before ended.
static void test_join()
{
	STake take;
	const SFontData f = font_fact(1, "speedo", 5, 1.1f);
	push_font(take, f);
	C2DListBuilder b;
	b.Init();
	b.Begin(false);
	b.Group(12);
	const uint16_t tex = b.Texture("speedo_tex", "ui\\speedo");
	const float scale = 0.8f, h = 18.f;
	auto adv = [&](char c, float s) { return f.xyz[(uint8_t)c * 3 + 2] * f.interval * s; };
	auto text = [&](float x, float y, uint32_t colour, uint32_t align, const char* s, float sc) {
		b.Text(1, tex, x, y, h, sc, colour, align, s, f.xyz.data(), f.interval);
	};
	const char* line = "123.4 km/h";
	float x = 100.25f;
	for (const char* c = line; *c; ++c) {
		const char one[2] = { *c, 0 };
		text(x, 50, 0xFFFFFFFFu, 0, one, scale);
		// As Speedometer.cpp: curx += SizeOf_(c) * scale_mul, SizeOf_ = width * interval.
		x += adv(*c, scale);
	}
	// A gap: a new command. Then another colour: a new command.
	const float xa = x + 5, xb = xa + adv('A', scale);
	text(xa, 50, 0xFFFFFFFFu, 0, "A", scale);
	text(xb, 50, 0xFF0000FFu, 0, "B", scale);
	// Right aligned: never joined.
	const float xs = 500 + adv('R', scale);
	text(500, 70, 0xFFFFFFFFu, 2, "R", scale);
	text(xs, 70, 0xFFFFFFFFu, 2, "S", scale);
	// A quad in between breaks the chain.
	const float xw = 600 + adv('Q', scale);
	text(600, 90, 0xFFFFFFFFu, 0, "Q", scale);
	b.Quad(0, 0, vtx(0, 0), vtx(1, 1), 0);
	text(xw, 90, 0xFFFFFFFFu, 0, "W", scale);
	// Another line: a new command.
	text(xw + adv('W', scale), 91, 0xFFFFFFFFu, 0, "V", scale);
	// At most 127 bytes: 200 characters become 127 + 73.
	x = 0;
	float x127 = 0;
	for (int i = 0; i < 200; ++i) {
		if (i == 127)
			x127 = x;
		text(x, 300, 0xFFFFFFFFu, 0, "i", 1.f);
		x += adv('i', 1.f);
	}
	take.list(b);
	take.close();
	std::vector<std::vector<SCmd>> got = read_lists(take, 0);
	check(got.size() == 1, "join: one list");
	if (got.size() != 1)
		return;
	const uint32_t W = 0xFFFFFFFFu;
	std::vector<SCmd> want = { text_cmd(12, "speedo", line, 100.25f, 50, h, scale, W),
		text_cmd(12, "speedo", "A", xa, 50, h, scale, W), text_cmd(12, "speedo", "B", xb, 50, h, scale, 0xFF0000FFu),
		text_cmd(12, "speedo", "R", 500, 70, h, scale, W, 2), text_cmd(12, "speedo", "S", xs, 70, h, scale, W, 2),
		text_cmd(12, "speedo", "Q", 600, 90, h, scale, W), quad_cmd(12, 0, "", vtx(0, 0, 0, 0, 0), vtx(1, 1, 0, 0, 0), 0),
		text_cmd(12, "speedo", "W", xw, 90, h, scale, W), text_cmd(12, "speedo", "V", xw + adv('W', scale), 91, h, scale, W),
		text_cmd(12, "speedo", std::string(127, 'i'), 0, 300, h, 1.f, W),
		text_cmd(12, "speedo", std::string(73, 'i'), x127, 300, h, 1.f, W) };
	for (SCmd& m : want)
		if (m.prim == PRIM_TEXT)
			m.texture = "ui\\speedo";
	same(got[0], want, "join");
}

// The console group is left out unless asked for; edit text is stored as '*' of equal length.
static void test_console_and_mask()
{
	STake take;
	const SFontData f = font_fact(1, "con", 1);
	push_font(take, f);
	C2DListBuilder b;
	b.Init();
	for (int console = 0; console < 2; ++console) {
		b.Begin(console != 0);
		b.Group(1);
		b.Quad(0, 0, vtx(0, 0), vtx(5, 5), 1);
		b.Group(15);
		check(b.Skipping() == (console == 0), "console: Skipping");
		b.Quad(0, 0, vtx(0, 0), vtx(800, 300), 2);
		b.Text(1, 0, 10, 10, 12, 1, 3, 0, "> g_god 1", f.xyz.data(), 1);
		b.Text(1, 0, 10, 30, 12, 1, 3, 0, ">>> psw=my secret|", f.xyz.data(), 1);
		b.Group(7);
		check(!b.Skipping(), "console: Skipping ends with the group");
		b.TextMask(true);
		b.Text(1, 0, 40, 40, 12, 1, 4, 0, "my secret", f.xyz.data(), 1);
		b.TextMask(false);
		b.Text(1, 0, 40, 60, 12, 1, 4, 0, "open", f.xyz.data(), 1);
		take.list(b);
		take.group();
	}
	take.close();
	std::vector<std::vector<SCmd>> got = read_lists(take, 0);
	eq(got.size(), 2, "console: two lists");
	if (got.size() != 2)
		return;
	std::vector<SCmd> want0 = { quad_cmd(1, 0, "", vtx(0, 0, 0, 0, 1), vtx(5, 5, 0, 0, 1), 1),
		text_cmd(7, "con", "*********", 40, 40, 12, 1, 4, 0, F2D_MASKED), text_cmd(7, "con", "open", 40, 60, 12, 1, 4) };
	want0[1].texture.clear();
	want0[2].texture.clear();
	same(got[0], want0, "console off");
	std::vector<SCmd> want1 = want0;
	want1.insert(want1.begin() + 1, quad_cmd(15, 0, "", vtx(0, 0, 0, 0, 2), vtx(800, 300, 0, 0, 2), 2));
	want1.insert(want1.begin() + 2, text_cmd(15, "con", "> g_god 1", 10, 10, 12, 1, 3));
	want1.insert(want1.begin() + 3, text_cmd(15, "con", ">>> psw=***", 10, 30, 12, 1, 3));
	want1[2].texture.clear();
	want1[3].texture.clear();
	same(got[1], want1, "console on");
	// The secret is nowhere in the records.
	bool found = false;
	for (const SRec& r : take.recs)
		for (size_t i = 0; i + 6 <= r.body.size(); ++i)
			found = found || !memcmp(r.body.data() + i, "secret", 6);
	check(!found, "mask: the text is not in the file");
}

// F.9: 2D text gets the token rule: the list of saves shows "<account>_autosave".
static void test_account_in_text()
{
	STake take;
	const SFontData f = font_fact(1, "con", 1);
	push_font(take, f);
	C2DListBuilder b;
	b.Init();
	b.Begin(false);
	b.Group(8);
	b.Text(1, 0, 10, 10, 12, 1, 3, 0, "player_autosave", f.xyz.data(), 1);
	b.Text(1, 0, 10, 40, 12, 1, 3, 0, "Multiplayer", f.xyz.data(), 1);
	const std::string full = std::string(120, 'i') + " player";
	b.Text(1, 0, 10, 60, 12, 1, 3, 0, full.c_str(), f.xyz.data(), 1);
	take.list(b);
	take.close();
	std::vector<std::vector<SCmd>> got = read_lists(take, 0);
	check(got.size() == 1 && got[0].size() == 3, "account: three texts");
	if (got.size() != 1 || got[0].size() != 3)
		return;
	check(got[0][0].text == "%user%_autosave", "account: as a token: " + got[0][0].text);
	check(got[0][1].text == "Multiplayer", "account: not inside a word");
	check(got[0][2].text.size() <= 127 && got[0][2].text.find("player") == std::string::npos, "account: at the end of a full text: " + got[0][2].text);
}

// Limits: 1024 commands, 256 runs, split triangles and lines, the vertex room, textures, values that are not finite.
static void test_limits()
{
	STake take;
	C2DListBuilder b;
	b.Init();
	b.Begin(false);
	b.Group(1);
	for (int i = 0; i < 1100; ++i)
		b.Quad(0, 0, vtx((float)i, 0), vtx((float)i + 1, 1), 0);
	eq(b.Count(), 1024, "limits: 1024 commands");
	eq(b.Cuts(), 76, "limits: 76 cut");
	take.list(b);
	take.group();
	take.close();
	eq(take.notes(NOTE_LIST_CUT), 76, "limits: NOTE 5 counts them");

	// Runs: groups that alternate.
	b.Begin(false);
	for (int i = 0; i < 300; ++i) {
		b.Group(1 + (i & 1));
		b.Quad(0, 0, vtx(0, 0), vtx(1, 1), 0);
	}
	// After the 256th run only commands of the last run's group still join it.
	eq(b.Count(), 256 + 22, "runs: 256 runs, then group 2 only");
	eq(b.Cuts(), 22, "runs: group 1 cut");
	take.list(b);
	take.group();

	// Split: 7000 triangle vertices become 3072 + 3072 + 855 (the odd one dropped); 5001 line vertices 2048 + 2048 + 904.
	std::vector<S2DVertex> v(7000);
	for (size_t i = 0; i < v.size(); ++i)
		v[i] = vtx((float)(i % 100), (float)(i / 100), 0.5f, 0.5f, i == 5000 ? 0xFF0000FFu : 0xFFFFFFFFu);
	b.Begin(false);
	b.Group(2);
	b.Tris(0, 0, v.data(), 7000);
	b.Lines(4, v.data(), 5001);
	eq(b.Count(), 6, "split: 6 commands");
	eq(b.Cuts(), 0, "split: nothing cut");
	take.list(b);
	take.group();
	take.close();
	std::vector<std::vector<SCmd>> got = read_lists(take, take.group_no - 1);
	check(!got.empty(), "split: a list");
	if (!got.empty()) {
		const std::vector<SCmd>& g = got.back();
		const uint32_t sizes[] = { 3072, 3072, 855, 2048, 2048, 904 };
		for (size_t i = 0; i < 6 && i < g.size(); ++i)
			eq(g[i].v.size(), sizes[i], "split: command " + std::to_string(i));
		if (g.size() == 6) {
			check(!(g[0].flags & F2D_VERTEX_COLOURS) && (g[1].flags & F2D_VERTEX_COLOURS), "split: colours per chunk");
			check(g[1].v[5000 - 3072].colour == 0xFF0000FFu, "split: the odd colour kept");
			check(near_px(g[2].v[0].x, (float)(6144 % 100)), "split: chunk 3 starts at vertex 6144");
		}
	}

	// Vertex room: one list takes k2DVertices.
	std::vector<S2DVertex> big(3072, vtx(1, 1));
	b.Begin(false);
	uint32_t added = 0;
	for (int i = 0; i < 10; ++i) {
		const uint32_t before = b.Count();
		b.Tris(0, 0, big.data(), 3072);
		added += (b.Count() - before) * 3072;
	}
	check(added <= k2DVertices && added + 3072 > k2DVertices, "room: vertices up to the buffer");
	check(b.Cuts() > 0, "room: the rest cut");

	// Textures: more than 256 different ones in a list draw without a texture.
	b.Begin(false);
	char names[300][16];
	for (int i = 0; i < 300; ++i) {
		sprintf_s(names[i], "t%d", i);
		const uint16_t t = b.Texture(names[i], names[i]);
		eq(t, i < 256 ? i + 1 : 0, "texture index");
	}
	eq(b.Texture(names[3], names[3]), 4, "texture found again");

	// Values that are not finite: 0 and NOTE 1.
	STake t2;
	const float inf = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();
	b.Begin(false);
	b.Group(1);
	b.Quad(0, 0, vtx(inf, 5, nan, 0), vtx(10, 10, 1, 1), 0);
	t2.list(b);
	t2.group();
	t2.close();
	eq(t2.notes(NOTE_NOT_FINITE), 2, "not finite: NOTE 1 counts 2");
	std::vector<std::vector<SCmd>> l = read_lists(t2, 0);
	check(l.size() == 1 && l[0].size() == 1 && l[0][0].v[0].x == 0 && l[0][0].v[0].u == 0, "not finite: replaced by 0");

	// A hostile payload: short, counts too large, an offset outside. Nothing is written but a loss.
	STake t3;
	uint8_t junk[64] = { 0 };
	t3.list(junk, 10);
	SFact2DList h = SFact2DList();
	h.count = 5;
	memcpy(junk, &h, sizeof(h));
	t3.list(junk, sizeof(junk));
	t3.close();
	uint32_t ui = 0;
	for (const SRec& r : t3.recs)
		ui += r.block == BT_UI2D;
	eq(ui, 0, "hostile: no UI2D record");
}

// DICT FONT: once per font, before its first text; the same name with another table is another font.
static void test_fonts()
{
	STake take;
	const SFontData a = font_fact(1, "ui_font_a", 2);
	push_font(take, a);
	take.close();
	uint32_t fonts = 0;
	for (const SRec& r : take.recs)
		fonts += r.block == BT_DICT && r.type == DICT_FONT;
	eq(fonts, 0, "font: not written before a text needs it");
	take.group();
	C2DListBuilder b;
	b.Init();
	b.Begin(false);
	b.Group(1);
	b.Text(1, 0, 5, 5, 10, 1, 0, 0, "x", a.xyz.data(), 1);
	b.Text(1, 0, 5, 25, 10, 1, 0, 0, "y", a.xyz.data(), 1);
	take.list(b);
	// After an epoch the sink sends the font again with a new serial: same table, no second record.
	take.group(false, true);
	const SFontData a2 = font_fact(2, "ui_font_a", 2);
	push_font(take, a2);
	b.Begin(false);
	b.Text(2, 0, 5, 5, 10, 1, 0, 0, "z", a.xyz.data(), 1);
	take.list(b);
	// Same name, other table: a font of its own.
	take.group();
	const SFontData c = font_fact(3, "ui_font_a", 9);
	push_font(take, c);
	b.Begin(false);
	b.Text(3, 0, 5, 5, 10, 1, 0, 0, "w", c.xyz.data(), 1);
	// An unknown serial: the text is left out and counted.
	b.Text(77, 0, 5, 45, 10, 1, 0, 0, "lost", c.xyz.data(), 1);
	take.list(b);
	take.group();
	take.close();
	std::vector<uint32_t> written;
	size_t first_font = SIZE_MAX, first_text = SIZE_MAX;
	for (size_t i = 0; i < take.recs.size(); ++i) {
		const SRec& r = take.recs[i];
		if (r.block == BT_DICT && r.type == DICT_FONT) {
			SDictFontView v;
			check(Decode(r.body.data(), r.body.size(), v), "font: decodes");
			written.push_back(v.font);
			if (first_font == SIZE_MAX)
				first_font = i;
			SFontGlyph g;
			const SFontData& t = written.size() == 1 ? a : c;
			check(v.count == 256 && Item(v, 'x', g) && g.w == (uint16_t)t.xyz['x' * 3 + 2] && g.u0 == (uint16_t)t.xyz['x' * 3] &&
				v.texture_width == 512 && v.line_height == 16, "font: table");
			check(take.name(v.texture).find("ui\\ui_font_a") == 0, "font: texture name");
		}
		if (r.block == BT_UI2D && r.type == UI2D_SET && first_text == SIZE_MAX)
			first_text = i;
	}
	eq(written.size(), 2, "font: two FONT records");
	check(first_font < first_text, "font: FONT before the first text");
	if (written.size() == 2) {
		check(take.name(written[0]) == "ui_font_a", "font: first name");
		check(take.name(written[1]).find("ui_font_a.") == 0, "font: other table, other name: " + take.name(written[1]));
	}
	eq(take.enc.FontsWritten(), 2, "FontsWritten");
	eq(take.notes(NOTE_LIST_CUT), 1, "font: the unknown one counted");
	std::vector<std::vector<SCmd>> got = read_lists(take, 0);
	check(got.size() == 3 && got[2].size() == 1 && got[2][0].text == "w", "font: the list without the lost text");
}

// Video textures go out as VIDEO records beside the list.
static void test_video()
{
	STake take;
	C2DListBuilder b;
	b.Init();
	b.Begin(false);
	b.Group(9);
	const uint16_t t = b.Texture("v", "intro\\intro_back");
	b.Video(t, 1234);
	b.Quad(2, t, vtx(0, 0), vtx(1920, 1080, 1, 1), 0xFFFFFFFFu);
	for (int i = 0; i < 10; ++i)
		b.Video(t, (uint32_t)i);
	eq(b.Cuts(), 3, "video: 8 per list");
	take.list(b);
	take.close();
	uint32_t videos = 0;
	for (const SRec& r : take.recs)
		if (r.block == BT_UI2D && r.type == UI2D_VIDEO) {
			SUi2dVideo v;
			check(Decode(r.body.data(), r.body.size(), v), "video: decodes");
			if (!videos)
				check(v.time_ms == 1234 && take.name(v.texture) == "intro\\intro_back", "video: texture and time");
			++videos;
		}
	eq(videos, 8, "video: records");
}

static void test_rate()
{
	const uint64_t f = 10000000;
	C2DRate r;
	int n = 0;
	for (uint64_t t = 0; t < 10 * f; t += f / 144)
		n += r.Next(t, f, 60);
	check(n >= 598 && n <= 601, "rate: 144 fps at 60 Hz gives " + std::to_string(n));
	r.Reset();
	n = 0;
	int frames = 0;
	for (uint64_t t = 0; t < 10 * f; t += f / 30, ++frames)
		n += r.Next(t, f, 60);
	eq(n, frames, "rate: 30 fps all");
	r.Reset();
	n = 0;
	for (uint64_t t = 0; t < f; t += 1000)
		n += r.Next(t, f, 100000);
	check(n <= 241 && n >= 239, "rate: limited to 240 Hz: " + std::to_string(n));
	r.Reset();
	n = 0;
	for (uint64_t t = 0; t < f; t += 1000)
		n += r.Next(t, f, 0);
	check(n <= 11 && n >= 9, "rate: at least 10 Hz: " + std::to_string(n));
	// Uneven frames never give more than hz + 1 in a second.
	r.Reset();
	std::mt19937 rng(5);
	std::vector<uint64_t> hits;
	uint64_t t = 0;
	for (int i = 0; i < 20000; ++i) {
		t += 1000 + rng() % 60000;
		if (r.Next(t, f, 60))
			hits.push_back(t);
	}
	bool ok = true;
	for (size_t i = 61; i < hits.size(); ++i)
		ok = ok && hits[i] - hits[i - 61] >= f - f / 60;
	check(ok, "rate: at most 61 lists in any second");
}

static void test_blender()
{
	eq(BlenderOf("hud\\default"), B2D_DEFAULT, "blender default");
	eq(BlenderOf("HUD/Cursor"), B2D_CURSOR, "blender cursor, case and slash");
	eq(BlenderOf("hud\\movie"), B2D_MOVIE, "blender movie");
	eq(BlenderOf("font"), B2D_FONT, "blender font");
	eq(BlenderOf("editor\\wire"), B2D_WIRE, "blender wire");
	eq(BlenderOf("hud\\fog_of_war"), B2D_FOG_OF_WAR, "blender fog");
	eq(BlenderOf("hud\\default2"), B2D_OTHER, "blender other");
	eq(BlenderOf("fon"), B2D_OTHER, "blender prefix");
	eq(BlenderOf(nullptr), B2D_OTHER, "blender null");
	static CBlenderMap m;
	int a, c;
	m.Set(&a, "hud\\cursor");
	m.Set(&c, "hud\\fog_of_war");
	eq(m.Get(&a), B2D_CURSOR, "map: a");
	eq(m.Get(&c), B2D_FOG_OF_WAR, "map: c");
	eq(m.Get(&g_checks), B2D_OTHER, "map: unknown");
	eq(m.Get(nullptr), B2D_OTHER, "map: null");
	// A new shader at the address of an old one.
	m.Set(&a, "models\\model");
	eq(m.Get(&a), B2D_OTHER, "map: reused address");
	m.Set(&a, "hud\\movie");
	eq(m.Get(&a), B2D_MOVIE, "map: and again");
	m.Set(&a, "hud\\movie");
	eq(m.Size(), 2, "map: no double entry");
	// Many shaders, inserted and removed: lookups stay right.
	std::vector<char> space(20000);
	for (int round = 0; round < 3; ++round) {
		for (int i = 0; i < 20000; ++i)
			m.Set(&space[i], i % 3 ? "hud\\default" : "something");
		// The six that found room are known, the others (refused or not one of the six) are not.
		bool ok = true;
		uint32_t known = 0;
		for (int i = 0; i < 20000; ++i) {
			const uint8_t id = m.Get(&space[i]);
			ok = ok && (id == B2D_OTHER || (id == B2D_DEFAULT && i % 3));
			known += id == B2D_DEFAULT;
		}
		check(ok, "map: many");
		eq(known + 2, m.Size(), "map: known ones");
		check(m.Size() <= 3072, "map: at most 3/4 used");
		for (int i = 0; i < 20000; ++i)
			m.Set(&space[i], "x");
		eq(m.Size(), 2, "map: removed again");
		eq(m.Get(&a), B2D_MOVIE, "map: the old one survives");
	}
	check(m.Refused() > 0, "map: refused counted");
	m.Clear();
	eq(m.Get(&a), B2D_OTHER, "map: cleared");

	// Review m0-w4-r1 finding 8: shaders the full map refused draw as "other"; the list carries their count to the
	// writer and NOTE 1 (a value replaced) says so in the demo.
	STake take;
	C2DListBuilder b;
	b.Init();
	b.Begin(false);
	b.Group(1);
	b.Quad(B2D_DEFAULT, 0, vtx(0, 0), vtx(1, 1), 0);
	b.Refused(7);
	take.list(b);
	b.Begin(false);
	b.Group(1);
	b.Quad(B2D_DEFAULT, 0, vtx(0, 0), vtx(1, 1), 0);
	b.Refused(70000);		// more than the fact holds: counted as 65535
	take.list(b);
	b.Begin(false);
	b.Group(1);
	b.Quad(B2D_DEFAULT, 0, vtx(0, 0), vtx(1, 1), 0);	// Begin forgets the count
	take.list(b);
	take.group();
	take.close();
	eq(take.notes(NOTE_NOT_FINITE), 7 + 65535, "refused blenders: NOTE 1");
}

// The cost of the builder per command, for a frame as the HUD with timer and speedometer draws it (S4: 22 sprites,
// 75 texts of one character, 1 special), and of the encoder per list.
static void test_cost()
{
	const SFontData f = font_fact(1, "speedo", 5, 1.f);
	C2DListBuilder b;
	b.Init();
	std::vector<S2DVertex> tri(12, vtx(5, 5));
	LARGE_INTEGER q0, q1, fq;
	QueryPerformanceFrequency(&fq);
	const int frames = 20000;
	uint64_t commands = 0;
	uint32_t size = 0;
	const uint8_t* p = nullptr;
	static const void* keys[8] = { "a", "b", "c", "d", "e", "f", "g", "h" };
	QueryPerformanceCounter(&q0);
	for (int fr = 0; fr < frames; ++fr) {
		b.Begin(false);
		b.Group(1);
		for (int i = 0; i < 22; ++i)
			b.Quad(0, b.Texture(keys[i & 7], "ui\\ui_hud_texture"), vtx((float)i * 10, 900), vtx((float)i * 10 + 64, 964, 1, 1), 0xFFFFFFFFu);
		b.Tris(0, b.Texture(keys[1], "ui\\ui_hud_texture"), tri.data(), 12);
		for (int line = 0; line < 3; ++line) {
			b.Group(11 + (line & 1));
			float x = 40;
			const char* s = line == 2 ? "1:23:45.678 / 0:12.345" : "123456789012345678901234";
			for (const char* c = s; *c; ++c) {
				const char one[2] = { *c, 0 };
				b.Text(1, 0, x, 30.f * line, 18, 1.f, 0xFFFFFFFFu, 0, one, f.xyz.data(), 1.f);
				x += f.xyz[(uint8_t)*c * 3 + 2];
			}
			commands += strlen(s);
		}
		commands += 23;
		p = b.Finish(1920, 1080, 0, size);
	}
	QueryPerformanceCounter(&q1);
	const double ns = (double)(q1.QuadPart - q0.QuadPart) * 1e9 / (double)fq.QuadPart;
	printf("builder: %.1f ns per command (%llu commands, %u stored, %u bytes per list)\n", ns / (double)commands,
		(unsigned long long)commands, b.Count(), size);
	eq(b.Count(), 23 + 3, "cost: texts joined to 3");

	STake take;
	push_font(take, f);
	QueryPerformanceCounter(&q0);
	const int lists = 2000;
	for (int i = 0; i < lists; ++i) {
		if (i % 60 == 59)
			take.group(i % 240 == 239);
		take.list(p, size, i);
	}
	QueryPerformanceCounter(&q1);
	printf("encoder: %.1f us per list\n", (double)(q1.QuadPart - q0.QuadPart) * 1e6 / (double)fq.QuadPart / lists);
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	test_blender();
	test_rate();
	test_key_and_epoch();
	test_join();
	test_console_and_mask();
	test_account_in_text();
	test_limits();
	test_fonts();
	test_video();
	test_random_lists();
	test_cost();
	if (g_fail)
		printf("%d of %d checks failed\n", g_fail, g_checks);
	else
		printf("all ok, %d checks\n", g_checks);
	return g_fail ? 1 : 0;
}
