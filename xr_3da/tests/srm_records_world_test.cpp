// Standalone test of srm_demo/format/SrmRecordsWorld (not part of any vcxproj). Both variants, from Git Bash at the root of
// the repository:
//
//   F="../srm_demo/format/SrmCodec.cpp ../srm_demo/format/SrmRecordsWorld.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_records_world_test /O2 $F"
//   SRM_TEST_OUT=srm_records_world_test_x87 cmd //c "xr_3da\\tests\\build_srm_test.bat srm_records_world_test /O2 /arch:SSE /fp:fast /DSRM_TEST_X87_24 $F"
//
// The expected bytes (the hex texts) were written by hand from the tables of the design, E.6a. Never replace them by the
// output of the encoder: they are what keeps the format from changing unnoticed.
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <initializer_list>
#include <string>
#include <vector>
#include "srm_demo/format/SrmRecordsWorld.h"

using namespace srmd;
typedef std::vector<uint8_t> Bytes;

static int g_fail = 0, g_checks = 0;

static void check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok) {
		++g_fail;
		if (g_fail <= 50) printf("FAIL: %s\n", what.c_str());
	}
}

static uint32_t g_rng = 0x2545F491u;
static uint32_t next_u32()
{
	g_rng ^= g_rng << 13;
	g_rng ^= g_rng >> 17;
	g_rng ^= g_rng << 5;
	return g_rng;
}
static uint32_t below(uint32_t n) { return next_u32() % n; }

static int HexDigit(char c)
{
	return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

// "01 FF" to bytes; "20*00" is twenty zero bytes.
static Bytes H(const char* text)
{
	Bytes out;
	while (*text) {
		if (*text == ' ') { ++text; continue; }
		unsigned count = 0;
		const char* p = text;
		while (*p >= '0' && *p <= '9') count = count * 10 + (*p++ - '0');
		if (p != text && *p == '*') text = p + 1;
		else count = 1;
		const int high = HexDigit(text[0]), low = high < 0 ? -1 : HexDigit(text[1]);
		if (low < 0) { printf("FAIL: bad hex\n"); ++g_fail; break; }
		out.insert(out.end(), count, (uint8_t)(high * 16 + low));
		text += 2;
	}
	return out;
}

static Bytes operator+(Bytes a, const Bytes& b) { a.insert(a.end(), b.begin(), b.end()); return a; }
static std::string Hex(const Bytes& b)
{
	std::string s;
	char t[4];
	for (size_t i = 0; i < b.size(); ++i) { snprintf(t, sizeof(t), "%02X ", b[i]); s += t; }
	return s;
}
// ---------------------------------------------------------------------------------------------
// Adapters: encode a value, and decode bytes and encode the result again
// ---------------------------------------------------------------------------------------------

template <class T> struct SPlain
{
	T v;
	size_t Enc(uint8_t* out, size_t cap) const { return Encode(v, out, cap); }
	bool Dec(const uint8_t* in, size_t n) { return Decode(in, n, v); }
};
struct SCamCase
{
	SCamRec base, v;
	size_t Enc(uint8_t* out, size_t cap) const { return Encode(v, base, out, cap); }
	bool Dec(const uint8_t* in, size_t n) { return Decode(in, n, base, v); }
};
struct SMoveCase
{
	SWorldX base, v;
	size_t Enc(uint8_t* out, size_t cap) const { return Encode(v, base, out, cap); }
	bool Dec(const uint8_t* in, size_t n) { return Decode(in, n, base, v); }
};

// Where a record or its view keeps the list.
template <class T> static T& ListOf(T& v) { return v; }
static SBlendList& ListOf(SWorldBlends& v) { return v.blends; }
static SBlendListView& ListOf(SWorldBlendsView& v) { return v.blends; }
static SBlendTick& ListOf(SWorldTick& v) { return v.tick; }
static SBlendTickView& ListOf(SWorldTickView& v) { return v.tick; }

// A record whose structure S and view V differ in the type of the pointer to the items only.
template <class S, class V, class I> struct SItemsCase
{
	S head;
	std::vector<I> items;
	size_t Enc(uint8_t* out, size_t cap) const
	{
		S v = head;
		ListOf(v).items = items.data();
		if (items.size() > 255 && sizeof(ListOf(v).count) == 1) return 0;
		SetCount(ListOf(v).count, items.size());
		return Encode(v, out, cap);
	}
	bool Dec(const uint8_t* in, size_t n)
	{
		static_assert(sizeof(S) == sizeof(V), "structure and view");
		V v;
		items.clear();
		if (!Decode(in, n, v)) return false;
		memcpy((void*)&head, &v, sizeof(v));
		items.resize(ListOf(v).count);
		// Backwards, because any order must work.
		for (size_t i = items.size(); i--;)
			if (!Item(ListOf(v), (uint32_t)i, items[i])) return false;
		I past;
		check(!Item(ListOf(v), ListOf(v).count, past), "no item behind the last one");
		return true;
	}
	template <class C> static void SetCount(C& count, size_t n) { count = (C)n; }
};
typedef SItemsCase<SDictFont, SDictFontView, SFontGlyph> SFontCase;
typedef SItemsCase<SWorldBlends, SWorldBlendsView, SBlendState> SWorldBlendsCase;
typedef SItemsCase<SBlendList, SBlendListView, SBlendState> SHudBlendsCase;
typedef SItemsCase<SWorldTick, SWorldTickView, SBlendClock> SWorldTickCase;
typedef SItemsCase<SBlendTick, SBlendTickView, SBlendClock> SHudTickCase;
typedef SItemsCase<SWorldSpins, SWorldSpinsView, SSpin> SSpinsCase;
typedef SItemsCase<SWorldBones, SWorldBonesView, SBonePose> SBonesCase;

struct SListRecordCase
{
	SUi2dList head;
	std::vector<SUi2dRun> items;
	size_t Enc(uint8_t* out, size_t cap) const
	{
		SUi2dList v = head;
		v.runs = items.data();
		v.run_count = (uint32_t)items.size();
		return Encode(v, out, cap);
	}
	bool Dec(const uint8_t* in, size_t n)
	{
		SUi2dListView v;
		items.clear();
		if (!Decode(in, n, v)) return false;
		head.width = v.width;
		head.height = v.height;
		head.kind = v.kind;
		head.flags = v.flags;
		head.set_count = v.set_count;
		items.resize(v.run_count);
		for (uint32_t i = 0; i < v.run_count; ++i)
			if (!Item(v, i, items[i])) return false;
		SUi2dRun r;
		check(!Item(v, v.run_count, r), "LIST: no run behind the last one");
		check(!v.run_count || (Item(v, 0, r) && r.group == items[0].group && r.count == items[0].count), "LIST: first run again");
		return true;
	}
};
struct SSetCase
{
	SUi2dSet head;
	std::vector<S2DVertex> items;
	size_t Enc(uint8_t* out, size_t cap) const
	{
		SUi2dSet v = head;
		v.vertices = items.data();
		v.cmd.vertex_count = (uint32_t)items.size();
		return Encode(v, out, cap);
	}
	bool Dec(const uint8_t* in, size_t n)
	{
		SUi2dSetView v;
		items.clear();
		if (!Decode(in, n, v)) return false;
		check(v.body_bytes <= n, "SET: length of the body");
		head.slot = v.slot;
		head.cmd = v.cmd;
		items.resize(v.cmd.vertex_count);
		for (uint32_t i = 0; i < v.cmd.vertex_count; ++i)
			if (!Item(v, i, items[i])) return false;
		S2DVertex x;
		check(!Item(v, v.cmd.vertex_count, x), "SET: no vertex behind the last one");
		check(items.empty() || (Item(v, 0, x) && memcmp(&x, &items[0], sizeof(x)) == 0), "SET: first vertex again");
		return true;
	}
};
static uint32_t CountOf(const SDictFontView& v) { return v.count; }
static uint32_t CountOf(const SBlendListView& v) { return v.count; }
static uint32_t CountOf(const SWorldBlendsView& v) { return v.puppet | v.blends.count; }
static uint32_t CountOf(const SWorldTickView& v) { return v.puppet | v.tick.count; }
static uint32_t CountOf(const SWorldSpinsView& v) { return v.puppet | v.count; }
static uint32_t CountOf(const SWorldBonesView& v) { return v.puppet | v.count; }
static uint32_t CountOf(const SUi2dListView& v) { return v.width | v.run_count | v.set_count; }
static uint32_t CountOf(const SUi2dSetView& v) { return v.slot | v.cmd.vertex_count | v.cmd.prim; }

// Whatever Decode accepts, Encode accepts, and the second round gives the same bytes again.
template <class C> static bool Stable(C c, const Bytes& in, const char* name)
{
	// Exactly as large as the body, so that the address sanitizer sees every byte read behind it.
	uint8_t* exact = new uint8_t[in.size()];
	if (!in.empty()) memcpy(exact, in.data(), in.size());
	const bool ok = c.Dec(exact, in.size());
	if (ok) {
		Bytes a(in.size() * 2 + 600), b(in.size() * 2 + 600);
		a.resize(c.Enc(a.data(), a.size()));
		C d = c;
		check(!a.empty() && d.Dec(a.data(), a.size()), std::string(name) + ": accepted body encodes and decodes");
		b.resize(d.Enc(b.data(), b.size()));
		check(a == b, std::string(name) + ": second round is equal");
	}
	delete[] exact;
	return ok;
}

template <class C> static void Golden(const char* name, const C& c, const Bytes& want)
{
	const std::string n(name);
	Bytes got(want.size() + 64, 0xCC);
	const size_t size = c.Enc(got.data(), got.size());
	check(size == want.size() && memcmp(got.data(), want.data(), size) == 0,
		n + ": bytes, got " + Hex(Bytes(got.begin(), got.begin() + size)) + " want " + Hex(want));
	for (size_t i = size; i < got.size(); ++i)
		check(got[i] == 0xCC, n + ": writes behind its body");

	for (size_t cap = 0; cap <= want.size(); ++cap) {
		Bytes small(want.size() + 8, 0xCC);
		const size_t s = c.Enc(small.data(), cap);
		check(s == (cap == want.size() ? want.size() : 0), n + ": capacity");
		for (size_t i = cap; i < small.size(); ++i)
			check(small[i] == 0xCC, n + ": writes behind the capacity");
	}

	C d = c;
	Bytes again(want.size() + 64);
	check(d.Dec(want.data(), want.size()), n + ": decodes");
	again.resize(d.Enc(again.data(), again.size()));
	check(again == want, n + ": decoded values");

	for (size_t cut = 0; cut < want.size(); ++cut)
		check(!Stable(c, Bytes(want.begin(), want.begin() + cut), name), n + ": truncated to " + std::to_string(cut));
	check(Stable(c, want + H("AA 00"), name), n + ": longer body");

	for (size_t i = 0; i < want.size(); ++i)
		for (int k = 0; k < 8; ++k) {
			static const uint8_t values[4] = { 0x00, 0x7F, 0x80, 0xFF };
			Bytes m = want;
			m[i] = k < 4 ? values[k] : (uint8_t)next_u32();
			Stable(c, m, name);
		}
	for (int k = 0; k < 3000; ++k) {
		Bytes m(below((uint32_t)want.size() + 12));
		for (size_t i = 0; i < m.size(); ++i) m[i] = (uint8_t)(below(3) ? below(16) : next_u32());
		Stable(c, m, name);
	}
}

template <class T> static void Plain(const char* name, const T& v, const Bytes& want)
{
	const SPlain<T> c = { v };
	Golden(name, c, want);
}

template <class T> static void Refused(const char* name, const Bytes& in)
{
	T v;
	memset((void*)&v, 0x11, sizeof(v));
	check(!Decode(in.data(), in.size(), v), std::string(name) + " is refused");
	const T zero = T();
	uint8_t a[600], b[600];
	check(Encode(v, a, sizeof(a)) == Encode(zero, b, sizeof(b)), std::string(name) + " leaves zeros");
}

template <class T> static void NotWritten(const char* name, const T& v)
{
	uint8_t out[600];
	check(Encode(v, out, sizeof(out)) == 0, std::string(name) + " is not written");
}


template <class V> static void RefusedView(const char* name, const Bytes& in)
{
	V v;
	memset((void*)&v, 0x11, sizeof(v));
	check(!Decode(in.data(), in.size(), v), std::string(name) + " is refused");
	check(CountOf(v) == 0, std::string(name) + " leaves zeros");
}

template <class T> static Bytes Enc(const T& v, size_t cap = 1 << 17)
{
	Bytes b(cap);
	b.resize(Encode(v, b.data(), cap));
	return b;
}

static const float kNaN = BitsFloat(0x7FC00000u), kInf = BitsFloat(0x7F800000u);

// 1, 0, 0 / 0, 1, 0 / 0, 0, 1 / 100000, -100000, 0
static const float kMatrix[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 100000.f, -100000.f, 0 };
static const char kMatrixHex[] = "00 00 80 3F 12*00 00 00 80 3F 12*00 00 00 80 3F 00 50 C3 47 00 50 C3 C7 4*00";

// Every float of a record, set to what the writer must not write.
#define BAD_FLOAT(v, field) do { auto changed = v; changed.field = kNaN; NotWritten(#field " not a number", changed); \
	changed.field = kInf; NotWritten(#field " infinite", changed); } while (0)
#define BAD(v, field, value) do { auto changed = v; changed.field = value; NotWritten(#field " = " #value, changed); } while (0)
#define BAD_POSITION(v, field) do { BAD_FLOAT(v, field); BAD(v, field, 100000.01f); BAD(v, field, -100000.01f); } while (0)

// ---------------------------------------------------------------------------------------------
// DICT, CAM
// ---------------------------------------------------------------------------------------------

static void TestFont()
{
	SFontCase c = { { 5, 300, 512, 256, 16.f, 1.f, 0.5f, 0, nullptr }, { { 1, 2, 3 }, { 0x1234, 0xFFFF, 7 } } };
	const char fixed[] = "05 AC 02 00 02 00 01 00 00 80 41 00 00 80 3F 00 00 00 3F ";
	Golden("FONT", c, H(fixed) + H("02 00 01 00 02 00 03 00 34 12 FF FF 07 00"));
	c.items.clear();
	Golden("FONT empty", c, H(fixed) + H("00 00"));

	c.items.assign(256, SFontGlyph{ 9, 8, 7 });
	Bytes b(4096);
	const size_t n = c.Enc(b.data(), b.size());
	check(n == 19 + 2 + 256 * 6 && c.Dec(b.data(), n) && c.items.size() == 256 && c.items[255].w == 7, "FONT: 256 glyphs");
	c.items.push_back(SFontGlyph());
	check(c.Enc(b.data(), b.size()) == 0, "FONT: 257 glyphs are not written");
	RefusedView<SDictFontView>("FONT: 257 glyphs", H(fixed) + H("01 01 2000*00"));
	RefusedView<SDictFontView>("FONT: no font", H("00 AC 02 00 02 00 01 00 00 80 41 00 00 80 3F 00 00 00 3F 00 00"));
	RefusedView<SDictFontView>("FONT: no texture", H("05 00 00 02 00 01 00 00 80 41 00 00 80 3F 00 00 00 3F 00 00"));
	RefusedView<SDictFontView>("FONT: height", H("05 06 00 02 00 01 00 00 80 7F 00 00 80 3F 00 00 00 3F 00 00"));
	RefusedView<SDictFontView>("FONT: id", H("81 80 10 06 00 02 00 01 00 00 80 41 00 00 80 3F 00 00 00 3F 00 00"));
	const SDictFont v = { 5, 6, 1, 1, 1.f, 1.f, 1.f, 0, nullptr };
	BAD_FLOAT(v, line_height);
	BAD_FLOAT(v, interval_x);
	BAD_FLOAT(v, interval_y);
}

static void TestCam()
{
	SCamCase c = SCamCase();
	const float words[7] = { 1.f, 2.f, -1.5f, 90.f, 1.f, 0.25f, 4.f };
	for (int i = 0; i < 7; ++i) c.v.word[i] = FloatBits(words[i]);
	c.v.flags = CAF_CUT;
	c.v.rotation = 0x3123456789ABCDEFull;
	const char rotation[] = " EF CD AB 89 67 45 23 31";
	Golden("C from zero", c, H("02 7F 80 80 80 FC 03 80 80 80 80 04 80 80 80 FE 0B 80 80 D0 95 04 80 80 80 FC 03 80 80 80 F4 03 80 80 80 84 04") +
		H(rotation));
	c.base = c.v;
	c.v.flags = CAF_CARRIED;
	Golden("C carried", c, H("04 00") + H(rotation));
	c.v.flags = CAF_CUT;
	c.base = c.v;
	Golden("C unchanged", c, H("02 00") + H(rotation));
	c.base.word[0] = FloatBits(2.f);
	c.v.flags = CAF_PRECACHE;
	Golden("C one word", c, H("01 01 80 80 80 FC 07") + H(rotation));
	c.base = SCamRec();
	c.v = SCamRec();
	for (int i = 0; i < 3; ++i) c.v.word[i] = FloatBits(i == 1 ? -100000.f : 100000.f);
	c.v.word[CW_FOV] = FloatBits(170.f);
	c.v.word[CW_ASPECT] = FloatBits(10.f);
	c.v.word[CW_NEAR] = FloatBits(10.f);
	c.v.word[CW_FAR] = FloatBits(100000.f);
	c.v.rotation = (1ull << 62) - 1;
	Golden("C extremes", c, H("00 7F 80 A0 8D BE 04 80 A0 8D BE 0C 80 A0 8D BE 04 80 80 A8 99 04 80 80 80 89 04 80 80 80 89 04 80 A0 8D BE 04 "
		"7*FF 3F"));

	uint8_t out[100];
	SCamRec r = SCamRec();
	const SCamRec zero = SCamRec();
	for (int i = 0; i < 7; ++i) {
		SCamRec v = c.v;
		v.word[i] = 0x7F800000u;
		check(Encode(v, zero, out, sizeof(out)) == 0, "C: infinite word is not written");
		v.word[i] = FloatBits(100001.f);
		check(Encode(v, zero, out, sizeof(out)) == 0, "C: position and far limit, and the others far outside");
	}
	// The scalars the player hands to its projection (review F7): fov 1 to 170, aspect 0.1 to 10, near 0.001 to 10,
	// far above near and at most 100 km.
	struct { int word; float value; bool ok; } scalar[] = {
		{ CW_FOV, 1.f, true }, { CW_FOV, 0.99f, false }, { CW_FOV, 170.01f, false }, { CW_FOV, 0.f, false },
		{ CW_ASPECT, 0.1f, true }, { CW_ASPECT, 0.09f, false }, { CW_ASPECT, 10.01f, false },
		{ CW_NEAR, 0.001f, true }, { CW_NEAR, 0.0009f, false }, { CW_NEAR, 10.01f, false }, { CW_NEAR, -1.f, false },
		{ CW_FAR, 10.01f, true }, { CW_FAR, 10.f, false }, { CW_FAR, 100000.01f, false } };
	for (auto& k : scalar) {
		SCamRec w = c.v;
		w.word[k.word] = FloatBits(k.value);
		const size_t n = Encode(w, zero, out, sizeof(out));
		check((n != 0) == k.ok, "C: scalar " + std::to_string(k.word) + " = " + std::to_string(k.value));
		// A good record against a base that turns the word into the value: the reader takes it as Encode does.
		uint8_t in[100];
		const size_t m = Encode(c.v, zero, in, sizeof(in));
		SCamRec base = SCamRec();
		base.word[k.word] = FloatBits(k.value) ^ c.v.word[k.word];
		check(m && Decode(in, m, base, r) == k.ok && (!k.ok || r.word[k.word] == FloatBits(k.value)), "C: decoded scalar " +
			std::to_string(k.word) + " = " + std::to_string(k.value));
	}
	SCamRec v = c.v;
	v.rotation = 1ull << 62;
	check(Encode(v, zero, out, sizeof(out)) == 0, "C: spare bit 62 is not written");
	struct { const char* what; const char* hex; } bad[] = {
		{ "spare bit 63", "00 00 7*00 80" }, { "spare bit 62", "00 00 7*00 40" }, { "mask bit 7", "00 80 8*00" },
		{ "word above 32 bits", "00 01 FF FF FF FF 1F 8*00" }, { "position", "00 01 81 A0 8D BE 04 8*00" },
		{ "fov", "00 08 80 80 80 FC 07 8*00" } };
	for (auto& b : bad) {
		const Bytes in = H(b.hex);
		memset(&r, 0x11, sizeof(r));
		check(!Decode(in.data(), in.size(), zero, r) && r.word[0] == 0 && r.flags == 0, std::string("C: refused: ") + b.what);
	}

	SCamPp pp = SCamPp();
	pp.value[0] = 1.f;
	pp.value[15] = -1.5f;
	Plain("PP", pp, H("00 00 80 3F 56*00 00 00 C0 BF"));
	for (int i = 0; i < 16; ++i) BAD_FLOAT(pp, value[i]);

	const SCamHudSet set = { HUF_EXISTS | HUF_DRAWN, 1, 0, 0x8000000000000001ull, 0.5f };
	Plain("HUDSET", set, H("03 01 00 01 6*00 80 00 00 00 3F"));
	BAD_FLOAT(set, hud_fov);
	BAD(set, hud_fov, 0.f);
	BAD(set, hud_fov, 0.049f);
	BAD(set, hud_fov, 2.01f);
	Refused<SCamHudSet>("HUDSET: hud_fov 0", H("03 01 00 01 6*00 80 00 00 00 00"));
	BAD(set, section, 262145);
	BAD(set, visual, 262145);

	const SCamHudX x = { { 1, -2, 32767 }, 0x3123456789ABCDEFull, 0 };
	Plain("HUDX", x, H("01 00 FE FF FF 7F") + H(rotation) + H("00"));
	const SCamHudX carried = { { 1, -2, 32767 }, 0x3123456789ABCDEFull, HXF_CARRIED };
	Plain("HUDX carried", carried, H("01 00 FE FF FF 7F") + H(rotation) + H("01"));
	BAD(x, rotation, 1ull << 62);
	Refused<SCamHudX>("HUDX: spare bits", H("6*00 7*00 C0 00"));
	Refused<SCamHudX>("HUDX: without flags", H("01 00 FE FF FF 7F") + H(rotation));

	// TURN: f32 drawn, f32 view, i16 x 3 (0.1 mm).
	const SCamTurn turn = { 0.25f, -3.1416f, { 1, -2, 32767 } };
	Plain("TURN", turn, H("00 00 80 3E F9 0F 49 C0 01 00 FE FF FF 7F"));
	BAD_FLOAT(turn, drawn);
	BAD_FLOAT(turn, view);
	BAD(turn, drawn, 3.1417f);
	BAD(turn, view, -3.1417f);
	Refused<SCamTurn>("TURN: drawn above the limit", H("9D 11 49 40 4*00 6*00"));
	Refused<SCamTurn>("TURN: without the HUD shift", H("00 00 80 3E F9 0F 49 C0"));

	// A chain of C records over a block: base of the next one is the one before.
	Bytes buf(200000);
	CRecordWriter w;
	w.Begin(buf.data(), buf.size(), 5);
	std::vector<SCamRec> all;
	SCamRec base = SCamRec();
	bool ok = true;
	for (int i = 0; i < 2000; ++i) {
		SCamRec a = base;
		for (int k = 0; k < 3; ++k)
			if (below(3)) a.word[k] = FloatBits((float)(int32_t)(next_u32() >> 9) * 0.01f);
		// The scalars stay inside their limits (far above near: near at most 1, far at least 2).
		if (i == 0 || below(3)) a.word[CW_FOV] = FloatBits(1.f + (float)below(16900) * 0.01f);
		if (i == 0 || below(3)) a.word[CW_ASPECT] = FloatBits(0.1f + (float)below(990) * 0.01f);
		if (i == 0 || below(3)) a.word[CW_NEAR] = FloatBits(0.001f + (float)below(999) * 0.001f);
		if (i == 0 || below(3)) a.word[CW_FAR] = FloatBits(2.f + (float)below(99998));
		const float q[4] = { (float)below(100) - 50.f, (float)below(100) - 50.f, (float)below(100) - 50.f, 1.f };
		a.rotation = QuatPack(q, 20);
		a.flags = (uint8_t)below(4);
		const size_t n = Encode(a, base, out, sizeof(out));
		ok = ok && n && w.Put(5, CAM_C, out, n);
		base = a;
		all.push_back(a);
	}
	CRecordReader rr;
	rr.Begin(buf.data(), w.Size(), 5);
	uint64_t t;
	uint8_t type;
	const uint8_t* p;
	size_t n, i = 0;
	for (base = SCamRec(); rr.Next(t, type, p, n); base = r, ++i)
		ok = ok && Decode(p, n, base, r) && !memcmp(r.word, all[i].word, sizeof(r.word)) && r.rotation == all[i].rotation &&
			r.flags == all[i].flags;
	check(ok && i == 2000, "C: chain over a block");
}

// ---------------------------------------------------------------------------------------------
// Blend lists
// ---------------------------------------------------------------------------------------------

static const SBlendState kBlendA = { 63, 0x8005, BLK_CYCLE, 3, BLC_ACCRUE, 3, 0.5f, 1.f, 2.f, 4.f, 1.5f, 3.f, -2.f };
static const SBlendState kBlendB = { 0, 0xFFFFFFFFu, BLK_FX, 63, BLC_FIXED, 0, 0.f, 0.25f, 1000.f, 0.f, 3600.f, 0.f, 16.f };
static const char kBlendHexA[] = "3F 05 80 00 00 00 03 00 02 03 00 00 00 3F 00 00 80 3F 00 00 00 40 00 00 80 40 00 00 C0 3F 00 00 40 40 00 00 00 C0";
static const char kBlendHexB[] = "00 FF FF FF FF 01 3F 00 01 00 4*00 00 00 80 3E 00 00 7A 44 4*00 00 00 61 45 4*00 00 00 80 41";

static void TestBlendLists()
{
	const Bytes two = H(kBlendHexA) + H(kBlendHexB);
	SWorldBlendsCase w = { { 300, { 100, BLL_RECORDER_CLOCK, 0, nullptr } }, { kBlendA, kBlendB } };
	Golden("BLENDS", w, H("AC 02 C8 01 01 02") + two);
	SHudBlendsCase h = { { -1, 0, 0, nullptr }, { kBlendA, kBlendB } };
	Golden("HUDB", h, H("01 00 02") + two);
	h.items.clear();
	Golden("HUDB empty", h, H("01 00 00"));

	SWorldTickCase t = { { 1, { 66, BLL_RECORDER_CLOCK | BLL_CLOCKS, 0, nullptr } }, { { 1.5f, 0.5f }, { 3600.f, 1.f } } };
	Golden("TICK with clocks", t, H("01 84 01 03 02 00 00 C0 3F 00 00 00 3F 00 00 61 45 00 00 80 3F"));
	SWorldTickCase plain = { { 1, { 0, 0, 0, nullptr } }, {} };
	Golden("TICK", plain, H("01 00 00"));
	SHudTickCase ht = { { INT32_MIN, BLL_CLOCKS, 0, nullptr }, { { 0.f, 0.25f } } };
	Golden("HUDT", ht, H("FF FF FF FF 0F 02 01 4*00 00 00 80 3E"));
	SHudTickCase hp = { { INT32_MAX, 1, 0, nullptr }, {} };
	Golden("HUDT without clocks", hp, H("FE FF FF FF 0F 01"));
	uint8_t out[4000];
	t.head.tick.flags = 0;
	check(t.Enc(out, sizeof(out)) == 0, "TICK: clocks without their flag are not written");
	RefusedView<SWorldTickView>("TICK: 65 clocks", H("01 00 02 41 600*00"));
	RefusedView<SWorldTickView>("TICK: puppet 0", H("00 00 00"));
	RefusedView<SWorldTickView>("TICK: age above 32 bits", H("01 80 80 80 80 10 00"));
	RefusedView<SWorldTickView>("TICK: time below 0", H("01 00 02 01 00 00 80 BF 4*00"));
	RefusedView<SWorldTickView>("TICK: time above 1 000 000 s", H("01 00 02 01 08 24 74 49 4*00"));
	SWorldTickCase loop = { { 1, { 0, BLL_CLOCKS, 0, nullptr } }, { { 1000000.f, 1.f } } };
	Golden("TICK of a loop that ran for 11 days", loop, H("01 00 02 01 00 24 74 49 00 00 80 3F"));
	// A clock does not say whether its blend is a cycle or an fx: the wider limit.
	RefusedView<SWorldTickView>("TICK: amount above 1000", H("01 00 02 01 4*00 66 06 7A 44"));
	RefusedView<SWorldTickView>("TICK: amount below 0", H("01 00 02 01 4*00 00 00 80 BF"));
	SWorldTickCase strong = { { 1, { 0, BLL_CLOCKS, 0, nullptr } }, { { 0.f, 1000.f } } };
	Golden("TICK of a strong fx", strong, H("01 00 02 01 4*00 00 00 7A 44"));

	// The limits of E.12, in both directions: one item, changed in one field.
	struct { const char* what; bool ok; SBlendState b; } one[40];
	int n = 0;
	auto add = [&](const char* what, bool ok, const SBlendState& from) -> SBlendState& {
		one[n].what = what;
		one[n].ok = ok;
		one[n].b = from;
		return one[n++].b;
	};
	add("slot 64", false, kBlendA).slot = 64;
	add("kind 2", false, kBlendA).kind = 2;
	add("part 4", false, kBlendA).bone_or_part = 4;
	add("bone 64", false, kBlendB).bone_or_part = 64;
	add("free", false, kBlendA).state = BLC_FREE;
	add("falloff", true, kBlendA).state = BLC_FALLOFF;
	add("state 4", false, kBlendA).state = 4;
	add("amount 1.001", true, kBlendA).amount = 1.001f;
	add("amount 1.0011", false, kBlendA).amount = 1.0011f;
	add("amount below 0", false, kBlendA).amount = -0.0001f;
	add("power 1.0011", false, kBlendA).power = 1.0011f;
	add("power below 0", false, kBlendA).power = -0.0001f;
	// PlayFX multiplies the power of the motion, at most 100, by a factor of the caller: 1.1 to 3.8 in the first takes.
	add("fx amount 3.8", true, kBlendB).amount = 3.8f;
	add("fx power 1000", true, kBlendB).power = 1000.f;
	add("fx power 1000.1", false, kBlendB).power = 1000.1f;
	add("fx amount 1000.1", false, kBlendB).amount = 1000.1f;
	add("fx amount below 0", false, kBlendB).amount = -0.0001f;
	add("accrue 1000.1", false, kBlendA).accrue = 1000.1f;
	add("accrue below 0", false, kBlendA).accrue = -1.f;
	add("falloff 1000", true, kBlendA).falloff = 1000.f;
	add("falloff 1000.1", false, kBlendA).falloff = 1000.1f;
	add("falloff below 0", false, kBlendA).falloff = -1.f;
	add("time 3601: a loop that ran for an hour", true, kBlendA).time_current = 3601.f;
	add("time 1 000 000", true, kBlendA).time_current = 1000000.f;
	add("time 1 000 001", false, kBlendA).time_current = 1000001.f;
	add("time below 0", false, kBlendA).time_current = -0.01f;
	add("length 3600", true, kBlendA).time_total = 3600.f;
	add("length 3601", false, kBlendA).time_total = 3601.f;
	add("length below 0", false, kBlendA).time_total = -0.01f;
	add("speed -16", true, kBlendA).speed = -16.f;
	add("speed -16.1", false, kBlendA).speed = -16.1f;
	add("speed 16.1", false, kBlendA).speed = 16.1f;
	add("speed not a number", false, kBlendA).speed = kNaN;
	add("amount not a number", false, kBlendA).amount = kNaN;
	add("time infinite", false, kBlendA).time_current = kInf;
	for (int i = 0; i < n; ++i) {
		const SHudBlendsCase c = { { 0, 0, 0, nullptr }, { one[i].b } };
		check((c.Enc(out, sizeof(out)) != 0) == one[i].ok, std::string("BLENDS: written: ") + one[i].what);
		// The same item put together byte by byte.
		Bytes in = H("00 00 01");
		const SBlendState& b = one[i].b;
		in.push_back(b.slot);
		for (int k = 0; k < 4; ++k) in.push_back((uint8_t)(b.motion >> (8 * k)));
		in.push_back(b.kind);
		in.push_back((uint8_t)b.bone_or_part);
		in.push_back((uint8_t)(b.bone_or_part >> 8));
		in.push_back(b.state);
		in.push_back(b.flags);
		const float f[7] = { b.amount, b.power, b.accrue, b.falloff, b.time_current, b.time_total, b.speed };
		for (float x : f)
			for (int k = 0; k < 4; ++k) in.push_back((uint8_t)(FloatBits(x) >> (8 * k)));
		SBlendListView v;
		check(Decode(in.data(), in.size(), v) == one[i].ok, std::string("BLENDS: read: ") + one[i].what);
	}

	// Counts. An fx and a cycle are counted apart.
	SHudBlendsCase c = { { 0, 0, 0, nullptr }, {} };
	for (int i = 0; i < 64; ++i) {
		SBlendState b = i < 48 ? kBlendA : kBlendB;
		b.slot = (uint8_t)i;
		b.bone_or_part = (uint16_t)(i < 48 ? i / 16 : i);
		c.items.push_back(b);
	}
	Bytes b(8000);
	size_t size = c.Enc(b.data(), b.size());
	SHudBlendsCase d = c;
	check(size == 3 + 64 * 38 && d.Dec(b.data(), size) && d.items.size() == 64 && d.items[63].slot == 63, "BLENDS: 64 blends");
	c.items.push_back(c.items[0]);
	check(c.Enc(b.data(), b.size()) == 0, "BLENDS: 65 are not written");
	c.items.pop_back();
	c.items[63].slot = 3;
	check(c.Enc(b.data(), b.size()) == 0, "BLENDS: a slot twice is not written");
	b[3 + 63 * 38] = 3;
	SBlendListView v;
	check(!Decode(b.data(), size, v), "BLENDS: a slot twice is refused");
	c.items[63].slot = 63;
	c.items[16].bone_or_part = 0;
	check(c.Enc(b.data(), b.size()) == 0, "BLENDS: 17 cycles of a part are not written");
	c.items[16] = c.items[63];
	c.items[16].slot = 16;
	check(c.Enc(b.data(), b.size()) == 0, "BLENDS: 17 fx are not written");
	RefusedView<SBlendListView>("BLENDS: 65", H("00 00 41 3000*00"));
	RefusedView<SWorldBlendsView>("BLENDS: puppet 0", H("00 00 00 00"));
}

// ---------------------------------------------------------------------------------------------
// WORLD
// ---------------------------------------------------------------------------------------------

static void TestWorld()
{
	SWorldSpawn s = { 1, PC_CROW, 262144, 1, 7, SAttachment() };
	Plain("SPAWN", s, H("01 08 80 80 10 01 07 00 00 00 00 00"));
	BAD(s, puppet, 0);
	BAD(s, cls, 9);
	BAD(s, visual, 0);
	BAD(s, visual, 262145);
	BAD(s, section, 0);
	BAD(s, attachment.mode, 3);
	BAD(s, attachment.parent, 1);
	SWorldSpawn hands = { 300, PC_WEAPON, 2, 3, PUF_CASTS_SHADOW, { 299, ATT_HANDS, { 63, 0, 1 }, {} } };
	memcpy(hands.attachment.offset, kMatrix, sizeof(kMatrix));
	Plain("SPAWN in hands", hands, H("AC 02 05 02 03 01 AB 02 02 3F 00 01") + H(kMatrixHex));
	BAD(hands, attachment.parent, 300);
	BAD(hands, attachment.parent, 301);
	for (int i = 0; i < 3; ++i) BAD(hands, attachment.bones[i], 64);
	for (int i = 0; i < 12; ++i) BAD_POSITION(hands, attachment.offset[i]);
	Refused<SWorldSpawn>("SPAWN: parent is itself", H("02 04 01 01 00 02 00 00 00 00"));
	Refused<SWorldSpawn>("SPAWN: class 9", H("02 09 01 01 00 01 00 00 00 00"));
	Refused<SWorldSpawn>("SPAWN: no section", H("02 04 01 00 00 01 00 00 00 00"));
	Refused<SWorldSpawn>("SPAWN: attach 3", H("02 04 01 01 00 01 03 00 00 00 48*00"));
	Refused<SWorldSpawn>("SPAWN: hand bone 64", H("02 04 01 01 00 01 02 00 00 40 48*00"));
	Refused<SWorldSpawn>("SPAWN: matrix beyond 100 km", H("02 04 01 01 00 01 01 00 00 00 44*00 01 50 C3 47"));

	Plain("DESPAWN", SWorldDespawn{ 0xFFFFFFFFu }, H("FF FF FF FF 0F"));
	Refused<SWorldDespawn>("DESPAWN: puppet 0", H("00"));
	Refused<SWorldDespawn>("DESPAWN: puppet above 32 bits", H("80 80 80 80 10"));

	SWorldAttach at = { 2, { 1, ATT_BONE, { 5, 255, 255 }, {} } };
	memcpy(at.attachment.offset, kMatrix, sizeof(kMatrix));
	Plain("ATTACH", at, H("02 01 01 05 FF FF") + H(kMatrixHex));
	BAD(at, attachment.bones[0], 64);
	BAD(at, attachment.parent, 2);
	Plain("ATTACH none", SWorldAttach{ 2, SAttachment() }, H("02 00 00 00 00 00"));

	const uint64_t turn = 0x010203040506ull;
	SMoveCase x = { SWorldX(), { 3, MVF_CUT, { 1, -1, 100000000 }, turn } };
	Golden("X from zero", x, H("03 01 02 01 80 84 AF 5F 06 05 04 03 02 01"));
	x.base = { 3, 0, { -100000000, 5, 100000000 }, 0 };
	x.v = { 3, 0, { 100000000, 5, -100000000 }, (1ull << 47) - 1 };
	Golden("X across the range", x, H("03 00 80 88 DE BE 01 00 FF 87 DE BE 01 5*FF 7F"));
	uint8_t out[64];
	for (int i = 0; i < 3; ++i) {
		SWorldX v = x.v;
		v.position[i] = 100000001;
		check(Encode(v, x.base, out, sizeof(out)) == 0, "X: position is not written");
		v.position[i] = INT32_MIN;
		check(Encode(v, x.base, out, sizeof(out)) == 0, "X: smallest position is not written");
	}
	SWorldX v = x.v;
	v.rotation = 1ull << 47;
	check(Encode(v, x.base, out, sizeof(out)) == 0, "X: spare bit is not written");
	struct { const char* what; const char* hex; } bad[] = {
		{ "spare bit", "03 00 00 00 00 5*00 80" }, { "puppet 0", "00 00 00 00 00 6*00" },
		{ "one millimetre too far", "03 00 00 00 02 6*00" }, { "delta of 64 bits", "03 00 9*FF 01 00 00 6*00" },
		{ "2^32", "03 00 80 80 80 80 20 00 00 6*00" } };
	for (auto& b : bad) {
		const Bytes in = H(b.hex);
		check(!Decode(in.data(), in.size(), x.base, v) && v.puppet == 0, std::string("X: refused: ") + b.what);
	}

	Plain("POSE", SWorldPose{ 9, POF_ANIMATED | POF_PHYSICS, 63 }, H("09 03 3F"));
	Refused<SWorldPose>("POSE: bone 64", H("09 03 40"));
	NotWritten("POSE: puppet 0", SWorldPose{ 0, 0, 0 });

	SSpinsCase sp = { { 7, 0, nullptr }, { { 63, 1, (1ull << 47) - 1 }, { 0, 0, turn } } };
	Golden("SPINS", sp, H("07 02 3F 01 5*FF 7F 00 00 06 05 04 03 02 01"));
	SSpinsCase none = { { 7, 0, nullptr }, {} };
	Golden("SPINS none", none, H("07 00"));
	sp.items.assign(8, SSpin{ 1, 0, 0 });
	Bytes big(4000);
	check(sp.Enc(big.data(), big.size()) == 66, "SPINS: 8");
	sp.items.push_back(SSpin{ 1, 0, 0 });
	check(sp.Enc(big.data(), big.size()) == 0, "SPINS: 9 are not written");
	RefusedView<SWorldSpinsView>("SPINS: 9", H("07 09 90*00"));
	RefusedView<SWorldSpinsView>("SPINS: side 2", H("07 01 00 02 6*00"));
	RefusedView<SWorldSpinsView>("SPINS: bone 64", H("07 01 40 00 6*00"));
	RefusedView<SWorldSpinsView>("SPINS: spare bit", H("07 01 00 00 5*00 80"));

	SBonesCase bo = { { 7, 0, nullptr }, { { 63, 0x89ABCDEFu, { 1, -1, -32768 } }, { 0, 0, { 0, 0, 0 } } } };
	Golden("BONES", bo, H("07 02 3F EF CD AB 89 01 00 FF FF 00 80 11*00"));
	bo.items.assign(64, SBonePose{ 5, 1, { 1, 2, 3 } });
	check(bo.Enc(big.data(), big.size()) == 2 + 64 * 11, "BONES: 64");
	bo.items.push_back(bo.items[0]);
	check(bo.Enc(big.data(), big.size()) == 0, "BONES: 65 are not written");
	RefusedView<SWorldBonesView>("BONES: 65", H("07 41 800*00"));
	RefusedView<SWorldBonesView>("BONES: bone 64", H("07 01 40 10*00"));

	Plain("MASK", SWorldMask{ 128, 0x8877665544332211ull }, H("80 01 11 22 33 44 55 66 77 88"));
	NotWritten("MASK: puppet 0", SWorldMask{ 0, 1 });
	Plain("VISUAL", SWorldVisual{ 1, 300 }, H("01 AC 02"));
	Refused<SWorldVisual>("VISUAL: none", H("01 00"));

	const Bytes peek = H("AC 02"), zero = H("00"), cut = H("80"), large = H("80 80 80 80 10");
	check(PeekId(peek.data(), 2) == 300 && PeekId(zero.data(), 1) == 0 && PeekId(cut.data(), 1) == 0 &&
		PeekId(large.data(), 5) == 0 && PeekId(nullptr, 0) == 0, "PeekId");

	// Movement of many puppets in one block: the base is found by the id at the front of the body.
	Bytes buf(400000);
	CRecordWriter w;
	w.Begin(buf.data(), buf.size(), 0);
	std::vector<SWorldX> base(50), all;
	bool ok = true;
	for (int i = 0; i < 5000; ++i) {
		const uint32_t k = below(50);
		SWorldX m = { k + 1, (uint8_t)below(2), {}, ((uint64_t)next_u32() << 15) };
		for (int a = 0; a < 3; ++a)
			m.position[a] = below(20) ? base[k].position[a] + (int32_t)below(400) - 200 : (int32_t)below(200000001) - 100000000;
		for (int a = 0; a < 3; ++a)
			if (m.position[a] > 100000000 || m.position[a] < -100000000) m.position[a] = 0;
		const size_t n = Encode(m, base[k], out, sizeof(out));
		ok = ok && n && w.Put(0, WORLD_X, out, n);
		base[k] = m;
		all.push_back(m);
	}
	base.assign(50, SWorldX());
	CRecordReader r;
	r.Begin(buf.data(), w.Size(), 0);
	uint64_t t;
	uint8_t type;
	const uint8_t* p;
	size_t n, i = 0;
	while (r.Next(t, type, p, n)) {
		SWorldX& from = base[PeekId(p, n) - 1];
		SWorldX m = SWorldX();
		ok = ok && Decode(p, n, from, m) && m.puppet == all[i].puppet && m.rotation == all[i].rotation &&
			!memcmp(m.position, all[i].position, sizeof(m.position)) && m.flags == all[i].flags;
		from = m;
		++i;
	}
	check(ok && i == 5000, "X: chain over a block");
}

// ---------------------------------------------------------------------------------------------
// ENV, FX, SND
// ---------------------------------------------------------------------------------------------

static void TestEnv()
{
	// Q47 rotation (review F6): the torch turns with the view.
	const SEnvLight l = { 1, 1 | LIF_ON | LIF_SHADOW | LIF_CUT, { 1.f, 2.f, -1.5f }, 0x7FFFC0000001ull, 65535, 15708, { 1.f, 0.5f, 0.f }, 0 };
	Plain("LIGHT", l, H("01 1D 00 00 80 3F 00 00 00 40 00 00 C0 BF 01 00 00 C0 FF 7F FF FF 5C 3D 00 00 80 3F 00 00 00 3F 4*00 00"));
	BAD(l, rotation, 1ull << 47);
	Refused<SEnvLight>("LIGHT: rotation bit 47", H("01 01 12*00 5*00 80 4*00 12*00 00"));
	BAD(l, light, 0);
	BAD(l, flags, 3);
	BAD(l, texture, 262145);
	for (int i = 0; i < 3; ++i) {
		BAD_POSITION(l, position[i]);
		BAD_FLOAT(l, colour[i]);
	}
	Refused<SEnvLight>("LIGHT: type 3", H("01 03 12*00 6*00 4*00 12*00 00"));
	Plain("LIGHTGONE", SEnvLightGone{ 300 }, H("AC 02"));
	Refused<SEnvLightGone>("LIGHTGONE: 0", H("00"));

	const SEnvWeather w = { 300, 0, 1.f, 86400.f, 10.f, 0.5f, 0.25f };
	Plain("WEATHER", w, H("AC 02 00 00 00 80 3F 00 C0 A8 47 00 00 20 41 00 00 00 3F 00 00 80 3E"));
	BAD(w, cycle, 0);
	BAD(w, effect, 262145);
	BAD_FLOAT(w, effect_time);
	BAD_FLOAT(w, game_time);
	BAD_FLOAT(w, time_factor);
	BAD(w, game_time, -0.01f);
	BAD(w, game_time, 86400.01f);
	BAD(w, time_factor, -0.01f);
	BAD(w, time_factor, 100001.f);
	const SEnvWeather w_most = { 300, 0, 1.f, 0.f, 100000.f, 0.5f, 0.25f };
	Plain("WEATHER limits", w_most, H("AC 02 00 00 00 80 3F 00 00 00 00 00 50 C3 47 00 00 00 3F 00 00 80 3E"));
	BAD_FLOAT(w, wind);
	BAD_FLOAT(w, rain);

	SEnvBolt b = { 255, {}, 0.5f };
	memcpy(b.matrix, kMatrix, sizeof(kMatrix));
	Plain("BOLT", b, H("FF") + H(kMatrixHex) + H("00 00 00 3F"));
	for (int i = 0; i < 12; ++i) BAD_POSITION(b, matrix[i]);
	BAD_FLOAT(b, life);
}

static void TestFx()
{
	Plain("CREATE", SFxCreate{ 1, 300, EFF_AUTO_REMOVE }, H("01 AC 02 01"));
	NotWritten("CREATE: 0", SFxCreate{ 0, 1, 0 });
	NotWritten("CREATE: no effect", SFxCreate{ 1, 0, 0 });
	Plain("PLAY", SFxPlay{ 127 }, H("7F"));
	Refused<SFxPlay>("PLAY: 0", H("00"));
	Plain("STOP", SFxStop{ 128, true }, H("80 01 01"));
	Refused<SFxStop>("STOP: 2", H("01 02"));
	Refused<SFxStop>("STOP: 0", H("00 00"));
	Plain("DESTROY", SFxDestroy{ 2 }, H("02"));
	Refused<SFxDestroy>("DESTROY: 0", H("00"));

	SFxParent p = { 5, EPF_XFORM, {}, { 1.f, -2.f, 0.5f } };
	memcpy(p.matrix, kMatrix, sizeof(kMatrix));
	Plain("PARENT", p, H("05 01") + H(kMatrixHex) + H("00 00 80 3F 00 00 00 C0 00 00 00 3F"));
	BAD(p, fx, 0);
	BAD(p, flags, 2);
	BAD(p, flags, 128);
	Refused<SFxParent>("PARENT: flag bit 1", H("05 02") + H(kMatrixHex) + H("00 00 80 3F 00 00 00 C0 00 00 00 3F"));
	for (int i = 0; i < 12; ++i) BAD_POSITION(p, matrix[i]);
	for (int i = 0; i < 3; ++i) BAD_FLOAT(p, velocity[i]);

	const SFxWallmark w = { 4, { 1.f, 2.f, -1.5f }, 0.25f, 0xFFFFFFFFu };
	Plain("WALLMARK", w, H("04 00 00 80 3F 00 00 00 40 00 00 C0 BF 00 00 80 3E 4*FF"));
	BAD(w, texture, 0);
	BAD_FLOAT(w, size);
	BAD(w, size, -0.01f);
	BAD(w, size, 16.01f);
	Refused<SFxWallmark>("WALLMARK: size 17", H("04 12*00 00 00 88 41 4*FF"));
	for (int i = 0; i < 3; ++i) BAD_POSITION(w, point[i]);

	const SFxBullet b = { 6, { 1.f, 2.f, -1.5f }, { 0.f, 0.5f, 1.f }, 1000.f, 1, 7 };
	Plain("BULLET", b, H("06 00 00 80 3F 00 00 00 40 00 00 C0 BF 4*00 00 00 00 3F 00 00 80 3F 00 00 7A 44 01 07"));
	BAD(b, bullet, 0);
	BAD_FLOAT(b, speed);
	for (int i = 0; i < 3; ++i) {
		BAD_POSITION(b, position[i]);
		BAD_FLOAT(b, direction[i]);
	}
	const SFxBulletEnd e = { 6, { 1.f, 2.f, -1.5f } };
	Plain("BULLETEND", e, H("06 00 00 80 3F 00 00 00 40 00 00 C0 BF"));
	BAD(e, bullet, 0);
	for (int i = 0; i < 3; ++i) BAD_POSITION(e, position[i]);

	SFxLive l = { 5, 2, EFF_AUTO_REMOVE | EFF_PLAYING | EFF_STOPPING | EFF_PARENT_XFORM, ~0ull, {}, { 1.f, -2.f, 0.5f } };
	memcpy(l.matrix, kMatrix, sizeof(kMatrix));
	Plain("LIVE", l, H("05 02 0F 9*FF 01") + H(kMatrixHex) + H("00 00 80 3F 00 00 00 C0 00 00 00 3F"));
	BAD(l, fx, 0);
	BAD(l, effect, 0);
	BAD(l, flags, 16);
	Refused<SFxLive>("LIVE: flag bit 4", H("05 02 10 01") + H(kMatrixHex) + H("00 00 80 3F 00 00 00 C0 00 00 00 3F"));
	for (int i = 0; i < 12; ++i) BAD_POSITION(l, matrix[i]);
	for (int i = 0; i < 3; ++i) BAD_FLOAT(l, velocity[i]);
}

static void TestSnd()
{
	const SSndStart s = { 300, 2, VOF_LOOP | VOF_CARRIED, 1000, { 1.f, 2.f, -1.5f }, 0.5f, 1.f, 2.f, 10000.f, 255, 9 };
	Plain("START", s, H("AC 02 02 81 E8 07 00 00 80 3F 00 00 00 40 00 00 C0 BF 00 00 00 3F 00 00 80 3F 00 00 00 40 00 40 1C 46 FF 09"));
	// Values the mixer divides by or multiplies with stay inside their limits (review F7).
	BAD(s, volume, -0.01f);
	BAD(s, volume, 16.01f);
	BAD(s, frequency, 0.f);
	BAD(s, frequency, 100.01f);
	BAD(s, min_distance, 0.f);
	BAD(s, min_distance, 10000.01f);
	BAD(s, max_distance, 0.009f);
	BAD(s, max_distance, 10001.f);
	BAD(s, voice, 0);
	BAD(s, sound, 0);
	BAD_FLOAT(s, volume);
	BAD_FLOAT(s, frequency);
	BAD_FLOAT(s, min_distance);
	BAD_FLOAT(s, max_distance);
	for (int i = 0; i < 3; ++i) BAD_POSITION(s, position[i]);

	const SSndUpdate all = { 1, 15, { 1.f, 2.f, -1.5f }, 0.5f, 1.f, 128 };
	Plain("UPDATE", all, H("01 0F 00 00 80 3F 00 00 00 40 00 00 C0 BF 00 00 00 3F 00 00 80 3F 80"));
	for (int i = 0; i < 3; ++i) BAD_POSITION(all, position[i]);
	BAD_FLOAT(all, volume);
	BAD_FLOAT(all, frequency);
	BAD(all, volume, 16.01f);
	BAD(all, frequency, 0.f);
	Refused<SSndUpdate>("UPDATE: frequency 0", H("01 04 00 00 00 00"));
	BAD(all, mask, 16);
	BAD(all, voice, 0);
	Plain("UPDATE volume", SSndUpdate{ 1, VUF_VOLUME, {}, 0.5f, 0.f, 0 }, H("01 02 00 00 00 3F"));
	Plain("UPDATE frequency", SSndUpdate{ 1, VUF_FREQUENCY, {}, 0.f, 0.5f, 0 }, H("01 04 00 00 00 3F"));
	Plain("UPDATE occlusion", SSndUpdate{ 1, VUF_OCCLUSION, {}, 0.f, 0.f, 7 }, H("01 08 07"));
	Plain("UPDATE nothing", SSndUpdate{ 1, 0, {}, 0.f, 0.f, 0 }, H("01 00"));
	Refused<SSndUpdate>("UPDATE: mask 16", H("01 10 00 00"));

	Plain("REWIND", SSndRewind{ 1, 0xFFFFFFFFu }, H("01 FF FF FF FF 0F"));
	Refused<SSndRewind>("REWIND: 0", H("00 01"));
	Plain("STOPPING", SSndStopping{ 1 }, H("01"));
	Refused<SSndStopping>("STOPPING: 0", H("00"));
	Plain("STOP voice", SSndStop{ 1, true }, H("01 01"));
	Refused<SSndStop>("STOP voice: 2", H("01 02"));
	Refused<SSndStop>("STOP voice: 0", H("00 01"));
	const SSndGlobals g = { 1.f, 0.5f, 0.25f, 2.f, true };
	Plain("GLOBALS", g, H("00 00 80 3F 00 00 00 3F 00 00 80 3E 00 00 00 40 01"));
	BAD_FLOAT(g, effects);
	BAD_FLOAT(g, factor);
	BAD_FLOAT(g, music);
	BAD_FLOAT(g, master);
	BAD(g, effects, 16.01f);
	BAD(g, factor, -0.01f);
	BAD(g, music, 16.01f);
	BAD(g, master, 16.01f);
	Refused<SSndGlobals>("GLOBALS: paused 2", H("16*00 02"));
}

// ---------------------------------------------------------------------------------------------
// UI2D records
// ---------------------------------------------------------------------------------------------

static S2DCmd Cmd(uint8_t prim, uint8_t group, uint32_t colour = 0x80FF0102u)
{
	S2DCmd c = S2DCmd();
	c.prim = prim;
	c.group = group;
	c.colour = colour;
	c.vertex_count = prim == PRIM_QUAD ? 2 : prim == PRIM_ROTATED ? 4 : prim == PRIM_TEXT ? 1 : 0;
	if (prim == PRIM_TEXT) c.font = 9;
	return c;
}

static void TestUi2dRecords()
{
	SListRecordCase l = { { 1920, 1080, 0, ULF_RUNS, 0, nullptr, 303 }, { { 1, 3 }, { 31, 300 } } };
	Golden("LIST", l, H("80 07 38 04 00 01 02 01 03 1F AC 02 AF 02"));
	SListRecordCase plain = { { 1920, 1080, 2, 0, 0, nullptr, 5 }, {} };
	Golden("LIST without runs", plain, H("80 07 38 04 02 00 05"));
	Bytes b(4000);
	l.head.set_count = 304;
	check(l.Enc(b.data(), b.size()) == 0, "LIST: more SET records than slots are not written");
	RefusedView<SUi2dListView>("LIST: more SET records than slots", H("80 07 38 04 00 01 01 01 03 04"));
	RefusedView<SUi2dListView>("LIST: 1025 SET records", H("80 07 38 04 00 00 81 08"));
	RefusedView<SUi2dListView>("LIST: kind 3", H("80 07 38 04 03 00 00"));
	RefusedView<SUi2dListView>("LIST: group 32", H("80 07 38 04 00 01 01 20 00 00"));
	RefusedView<SUi2dListView>("LIST: 1025 commands", H("80 07 38 04 00 01 01 01 81 08 00"));
	RefusedView<SUi2dListView>("LIST: 1025 commands in two runs", H("80 07 38 04 00 01 02 01 80 08 02 01 00"));
	RefusedView<SUi2dListView>("LIST: 257 runs", H("80 07 38 04 00 01 81 02 600*00"));
	RefusedView<SUi2dListView>("LIST: count of 2^64 - 1", H("80 07 38 04 00 01 9*FF 01 600*00"));
	l.items.assign(256, SUi2dRun{ 1, 4 });
	l.head.set_count = 1024;
	check(l.Enc(b.data(), b.size()) == 6 + 2 + 512 + 2, "LIST: 256 runs, 1024 commands");
	l.items.push_back(SUi2dRun{ 1, 0 });
	check(l.Enc(b.data(), b.size()) == 0, "LIST: 257 runs are not written");

	// Quad: colour, rounding, limits; the vertices get the colour of the command.
	SSetCase q = { { 0, Cmd(PRIM_QUAD, 1), nullptr },
		{ { 1.f, -0.0625f, 0.f, 1.f, 0 }, { 100.5f, 40000.f, -8.f, 8.f, 0 } } };
	q.head.cmd.texture = 4;
	const char quad[] = "00 04 02 01 FF 80 20 01 90 19 E0 FF 3F 00 00 00 10 00 80 FF 7F";
	Golden("SET quad", q, H("01 00 01 00") + H(quad));
	q.head.cmd.has_scissor = 1;
	q.head.cmd.blender = B2D_OTHER;
	q.head.slot = 1023;
	const int32_t scissor[4] = { -5, 0, 1920, 40000 };
	memcpy(q.head.cmd.scissor, scissor, sizeof(scissor));
	Golden("SET with a scissor", q, H("01 FF 07 01 FF 01 04 02 01 FF 80 20 01 90 19 E0 FF 3F 00 00 00 10 00 80 FF 7F 09 00 80 1E FE FF 03"));
	check(q.Dec(H("01 00 01 00 00 04 02 01 FF 80 20 01 90 19 E0 FF 3F 00 00 00 10 00 80 FF 7F").data(), 25) &&
		q.items[0].x == 1.f && q.items[0].y == -0.0625f && q.items[1].x == 100.5f && q.items[1].y == 32767.f &&
		q.items[0].u == 0.f && q.items[0].v == 1.f && q.items[1].u == -8.f && q.items[1].v == 32767.f / 4096.f &&
		q.items[0].colour == 0x80FF0102u && q.items[1].colour == 0x80FF0102u && !q.head.cmd.has_scissor, "SET quad: values");

	SSetCase r = { { 2, Cmd(PRIM_ROTATED, 2), nullptr },
		{ { 0.f, 0.f, 0.f, 0.f, 1 }, { 1.f, 0.f, 1.f, 0.f, 2 }, { 1.f, 1.f, 1.f, 1.f, 3 }, { 0.f, 1.f, 0.f, 1.f, 4 } } };
	r.head.cmd.flags = F2D_VERTEX_COLOURS;		// means nothing here
	Golden("SET rotated quad", r, H("02 02 02 00 02 00 02 01 FF 80 6*00 20 00 00 10 00 00 20 20 00 10 00 10 00 20 00 00 00 10"));

	SSetCase t = { { 0, Cmd(PRIM_TEXT, 11), nullptr }, { { 10.5f, 20.f, 0.f, 0.f, 0 } } };
	t.head.cmd.blender = B2D_FONT;
	t.head.cmd.align = 2;
	t.head.cmd.text_height = 16.f;
	t.head.cmd.text_scale = 1.f;
	t.head.cmd.flags = F2D_MASKED;
	memcpy(t.head.cmd.text, "Ab", 3);
	const char text[] = "0B 00 03 03 04 00 02 01 FF 80 09 D0 02 80 05 00 00 80 41 00 00 80 3F 02 ";
	Golden("SET text", t, H(text) + H("02 41 62"));
	t.head.cmd.text[0] = 0;
	Golden("SET empty text", t, H(text) + H("00"));
	memset(t.head.cmd.text, 'x', 127);
	check(t.Enc(b.data(), b.size()) == 24 + 1 + 127 && t.Dec(b.data(), 152) && strlen(t.head.cmd.text) == 127, "SET text: 127 bytes");
	t.head.cmd.text[127] = 'x';
	check(t.Enc(b.data(), b.size()) == 0, "SET text: no terminator");
	RefusedView<SUi2dSetView>("SET text: 128 bytes", H(text) + H("80 01 128*41"));
	RefusedView<SUi2dSetView>("SET text: a zero inside", H(text) + H("03 41 00 42"));
	RefusedView<SUi2dSetView>("SET text: no font", H("0B 00 03 03 04 00 02 01 FF 80 00 00 00 00 00 80 41 00 00 80 3F 02 00"));
	RefusedView<SUi2dSetView>("SET text: height", H("0B 00 03 03 04 00 02 01 FF 80 09 00 00 00 00 80 7F 00 00 80 3F 02 00"));

	SSetCase tri = { { 0, Cmd(PRIM_TRIANGLES, 3), nullptr },
		{ { 1.f, 0.f, 0.f, 0.f, 0x11223344u }, { 0.f, 1.f, 0.f, 0.f, 0x55667788u }, { 0.f, 0.f, -1.f, 1.f, 0x99AABBCCu } } };
	tri.head.cmd.flags = F2D_VERTEX_COLOURS;
	Golden("SET triangles", tri, H("03 00 04 00 02 00 02 01 FF 80 03 20 00 4*00 44 33 22 11 00 20 4*00 88 77 66 55 00 00 00 F0 00 10 CC BB AA 99"));
	SSetCase one = tri;
	one.head.cmd.flags = 0;
	Golden("SET triangles of one colour", one, H("03 00 04 00 00 00 02 01 FF 80 03 20 00 4*00 00 20 4*00 00 00 00 F0 00 10"));
	SSetCase empty = { { 0, Cmd(PRIM_TRIANGLES, 3), nullptr }, {} };
	Golden("SET no triangle", empty, H("03 00 04 00 00 00 02 01 FF 80 00"));

	SSetCase li = { { 0, Cmd(PRIM_LINES, 3), nullptr }, { { 1.f, 0.f, 9.f, 9.f, 1 }, { 0.f, -1.f, 9.f, 9.f, 2 } } };
	li.head.cmd.blender = B2D_WIRE;
	Golden("SET lines", li, H("03 00 05 04 00 00 02 01 FF 80 02 20 00 00 1F"));
	li.head.cmd.flags = F2D_VERTEX_COLOURS;
	Golden("SET coloured lines", li, H("03 00 05 04 02 00 02 01 FF 80 02 20 00 01 00 00 00 00 1F 02 00 00 00"));

	struct { uint8_t prim; uint32_t n; bool ok; } counts[] = {
		{ PRIM_TRIANGLES, 3072, true }, { PRIM_TRIANGLES, 3075, false }, { PRIM_TRIANGLES, 4, false },
		{ PRIM_LINES, 2048, true }, { PRIM_LINES, 2050, false }, { PRIM_LINES, 3, false },
		{ PRIM_QUAD, 1, false }, { PRIM_QUAD, 3, false }, { PRIM_ROTATED, 3, false }, { PRIM_TEXT, 0, false }, { PRIM_TEXT, 2, false } };
	Bytes big(100000);
	for (auto& c : counts) {
		SSetCase s = { { 0, Cmd(c.prim, 1), nullptr }, std::vector<S2DVertex>(c.n, S2DVertex{ -32767.f, 32767.f, 1.f, 1.f, 5 }) };
		s.head.cmd.flags = F2D_VERTEX_COLOURS;
		const size_t n = s.Enc(big.data(), big.size());
		check((n != 0) == c.ok, "SET: vertex count " + std::to_string(c.prim) + " " + std::to_string(c.n));
		if (c.ok) check(s.Dec(big.data(), n) && s.items.size() == c.n && s.items.back().y == 32767.f, "SET: most vertices");
	}
	const char tail[] = " 20 01 90 19 02 00 00 00 10 00 80 FF 7F";
	RefusedView<SUi2dSetView>("SET: group 32", H("20 00 01 00 00 00 4*00") + H(tail));
	RefusedView<SUi2dSetView>("SET: slot 1024", H("01 80 08 01 00 00 00 4*00") + H(tail));
	RefusedView<SUi2dSetView>("SET: prim 0", H("01 00 00 00 00 00 4*00") + H(tail));
	RefusedView<SUi2dSetView>("SET: prim 6", H("01 00 06 00 00 00 4*00") + H(tail));
	RefusedView<SUi2dSetView>("SET: blender 6", H("01 00 01 06 00 00 4*00") + H(tail));
	RefusedView<SUi2dSetView>("SET: blender 254", H("01 00 01 FE 00 00 4*00") + H(tail));
	RefusedView<SUi2dSetView>("SET: texture", H("01 00 01 00 00 81 80 10 4*00") + H(tail));
	RefusedView<SUi2dSetView>("SET: x of 32767 and 1/16", H("01 00 01 00 00 00 4*00 E2 FF 3F 00 00 00 8*00"));
	RefusedView<SUi2dSetView>("SET: x of -32767 and 1/16", H("01 00 01 00 00 00 4*00 E1 FF 3F 00 00 00 8*00"));
	RefusedView<SUi2dSetView>("SET: scissor", H("01 00 01 00 01 00 4*00 00 00 00 00 8*00 80 80 04 00 00 00"));
	RefusedView<SUi2dSetView>("SET: 3075 vertices", H("01 00 04 00 00 00 4*00 83 18 20000*00"));
	RefusedView<SUi2dSetView>("SET: 4 vertices of triangles", H("01 00 04 00 00 00 4*00 04 100*00"));
	RefusedView<SUi2dSetView>("SET: 2^63 vertices", H("01 00 05 00 00 00 4*00 9*80 01 100*00"));
	for (int i = 0; i < 4; ++i) {
		SSetCase s = { { 0, Cmd(PRIM_QUAD, 1), nullptr }, { { 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0 } } };
		(&s.items[i & 1].x)[i] = i & 2 ? kInf : kNaN;
		check(s.Enc(big.data(), big.size()) == 0, "SET: a coordinate that is not finite is not written");
	}

	Plain("VIDEO", SUi2dVideo{ 300, 0x01020304u }, H("AC 02 04 03 02 01"));
	Refused<SUi2dVideo>("VIDEO: no texture", H("00 00 00 00 00"));

	// Rounding (E.9): at most 1/32 pixel and 1/8192.
	float worst_xy = 0.f, worst_uv = 0.f;
	for (int i = 0; i < 20000; ++i) {
		SSetCase s = { { 0, Cmd(PRIM_ROTATED, 1), nullptr }, std::vector<S2DVertex>(4) };
		for (S2DVertex& v : s.items) {
			v.x = (float)((int32_t)below(4000000) - 1000000) * 0.001f;
			v.y = (float)((int32_t)below(4000000) - 1000000) * 0.001f;
			v.u = (float)((int32_t)below(1600000) - 800000) * 0.00000999f;
			v.v = (float)((int32_t)below(1600000) - 800000) * 0.00000999f;
		}
		SSetCase d = s;
		if (!d.Dec(big.data(), s.Enc(big.data(), big.size()))) { check(false, "SET: rounding"); break; }
		for (int k = 0; k < 4; ++k) {
			worst_xy = fmaxf(worst_xy, fmaxf(fabsf(d.items[k].x - s.items[k].x), fabsf(d.items[k].y - s.items[k].y)));
			worst_uv = fmaxf(worst_uv, fmaxf(fabsf(d.items[k].u - s.items[k].u), fabsf(d.items[k].v - s.items[k].v)));
		}
	}
	printf("2D rounding: %g pixel, %g of a texture\n", worst_xy, worst_uv);
	check(worst_xy > 0.02f && worst_xy <= 0.0314f && worst_uv > 0.0001f && worst_uv <= 0.0001225f, "SET: rounding error");
}

// ---------------------------------------------------------------------------------------------
// The 2D list
// ---------------------------------------------------------------------------------------------

struct SList
{
	uint16_t width, height;
	uint8_t kind;
	std::vector<S2DCmd> cmd;
	std::vector<S2DVertex> vtx;

	SList() : width(1920), height(1080), kind(0) {}
	void Add(S2DCmd c, const std::vector<S2DVertex>& v)
	{
		c.first_vertex = (uint32_t)vtx.size();
		c.vertex_count = (uint32_t)v.size();
		cmd.push_back(c);
		vtx.insert(vtx.end(), v.begin(), v.end());
	}
	S2DList Get() const
	{
		const S2DList l = { width, height, kind, (uint32_t)cmd.size(), cmd.data(), vtx.data(), (uint32_t)vtx.size() };
		return l;
	}
};

// A copy that outlives the state, with the fields that mean something.
static std::string Print(const S2DList& l)
{
	std::string s;
	char t[200];
	snprintf(t, sizeof(t), "%u %u %u %u %u\n", l.width, l.height, l.kind, l.count, l.vertex_total);
	s = t;
	for (uint32_t i = 0; i < l.count; ++i) {
		const S2DCmd& c = l.cmd[i];
		snprintf(t, sizeof(t), "%u %u %u %u %u %u %u %u %08X %u %u", c.prim, c.group, c.blender, c.align, c.flags, c.has_scissor,
			c.texture, c.font, c.colour, c.first_vertex, c.vertex_count);
		s += t;
		snprintf(t, sizeof(t), " [%d %d %d %d] %08X %08X ", c.scissor[0], c.scissor[1], c.scissor[2], c.scissor[3],
			FloatBits(c.text_height), FloatBits(c.text_scale));
		s += t;
		s += c.text;
		for (uint32_t k = 0; k < c.vertex_count; ++k) {
			const S2DVertex& v = l.vtx[c.first_vertex + k];
			snprintf(t, sizeof(t), " %08X %08X %08X %08X %08X", FloatBits(v.x), FloatBits(v.y), FloatBits(v.u), FloatBits(v.v), v.colour);
			s += t;
		}
		s += '\n';
	}
	return s;
}

// What the sink gave against what the state holds, without the code under test: values within the rounding of E.9.
static bool Near(const SList& a, const S2DList& b)
{
	if (a.width != b.width || a.height != b.height || a.kind != b.kind || a.cmd.size() != b.count || a.vtx.size() != b.vertex_total)
		return false;
	for (uint32_t i = 0; i < b.count; ++i) {
		const S2DCmd &p = a.cmd[i], &q = b.cmd[i];
		if (p.prim != q.prim || p.group != q.group || p.blender != q.blender || p.texture != q.texture || p.colour != q.colour ||
			p.first_vertex != q.first_vertex || p.vertex_count != q.vertex_count || (p.has_scissor != 0) != (q.has_scissor != 0))
			return false;
		if (p.has_scissor && memcmp(p.scissor, q.scissor, sizeof(p.scissor))) return false;
		if (p.prim == PRIM_TEXT && (strcmp(p.text, q.text) || p.font != q.font || p.align != q.align ||
			p.text_height != q.text_height || p.text_scale != q.text_scale)) return false;
		const bool uv = p.prim == PRIM_QUAD || p.prim == PRIM_ROTATED || p.prim == PRIM_TRIANGLES;
		const bool own = (p.prim == PRIM_TRIANGLES || p.prim == PRIM_LINES) && (p.flags & F2D_VERTEX_COLOURS);
		for (uint32_t k = 0; k < p.vertex_count; ++k) {
			const S2DVertex &v = a.vtx[p.first_vertex + k], &w = b.vtx[q.first_vertex + k];
			if (fabsf(v.x - w.x) > 0.0314f || fabsf(v.y - w.y) > 0.0314f) return false;
			if (uv ? fabsf(v.u - w.u) > 0.000123f || fabsf(v.v - w.v) > 0.000123f : w.u != 0.f || w.v != 0.f) return false;
			if (w.colour != (own ? v.colour : p.colour)) return false;
		}
	}
	return true;
}

struct SRecord { uint8_t type; Bytes body; };

// The records of one Diff.
static std::vector<SRecord> Records(const Bytes& out, size_t written)
{
	std::vector<SRecord> all;
	CRecordReader r;
	r.Begin(out.data(), written, 77);
	uint64_t t;
	uint8_t type;
	const uint8_t* p;
	size_t n;
	while (r.Next(t, type, p, n)) {
		all.push_back(SRecord{ type, Bytes(p, p + n) });
		check(t == 77, "Diff: time of a record");
	}
	check(!r.Bad(), "Diff: framing");
	return all;
}

static Bytes g_out(4 << 20);

static std::vector<SRecord> Step(C2DListState& e, const SList& l, bool full)
{
	size_t written = 0;
	uint32_t records = 0;
	check(e.Diff(l.Get(), full, g_out.data(), g_out.size(), written, records), "Diff");
	const std::vector<SRecord> all = Records(g_out, written);
	check(all.size() == records, "Diff: number of records");
	return all;
}

// Applies the records; true when exactly the last one made a list complete.
static bool ApplyAll(C2DListState& d, const std::vector<SRecord>& all)
{
	for (size_t i = 0; i < all.size(); ++i)
		if (d.Apply(all[i].type, all[i].body.data(), all[i].body.size()) != (i + 1 == all.size())) return false;
	return true;
}

static S2DCmd Quad(uint8_t group, uint32_t colour)
{
	return Cmd(PRIM_QUAD, group, colour);
}

static const std::vector<S2DVertex> kUnit = { { 0, 0, 0, 0, 0 }, { 1, 1, 0, 0, 0 } };

static std::string Joined(const std::vector<SRecord>& all)
{
	std::string s;
	for (const SRecord& r : all) s += (r.type == UI2D_LIST ? "L " : "S ") + Hex(r.body) + "| ";
	return s;
}
static std::string Join(std::initializer_list<const char*> list)
{
	std::string s;
	for (const char* p : list) s += std::string(*p == 'L' ? "L " : "S ") + Hex(H(p + 1)) + "| ";
	return s;
}

static void TestListGolden()
{
	C2DListState e, d;
	check(e.List().count == 0 && e.List().cmd == nullptr && e.Refused() == 0, "2D: empty after Reset");

	// Draw order 1 1 2 1: three runs, and the third command of group 1 is its slot 2.
	SList a;
	a.Add(Quad(1, 10), kUnit);
	a.Add(Quad(1, 11), kUnit);
	a.Add(Quad(2, 20), kUnit);
	a.Add(Quad(1, 12), kUnit);
#define Q " 00 00 20 20 8*00"
	std::vector<SRecord> r = Step(e, a, false);
	check(Joined(r) == Join({ "L80 07 38 04 00 01 03 01 02 02 01 01 01 04", "S01 00 01 00 00 00 0A 00 00 00" Q,
		"S01 01 01 00 00 00 0B 00 00 00" Q, "S02 00 01 00 00 00 14 00 00 00" Q, "S01 02 01 00 00 00 0C 00 00 00" Q }),
		"2D: first list " + Joined(r));
	check(ApplyAll(d, r) && Print(d.List()) == Print(e.List()) && Near(a, d.List()), "2D: first list is read");

	// Nothing changed: no run table and no SET.
	r = Step(e, a, false);
	check(Joined(r) == Join({ "L80 07 38 04 00 00 00" }), "2D: same list");
	check(ApplyAll(d, r) && Near(a, d.List()), "2D: same list is read");

	// One colour in the middle, the kind and the size; the order stays.
	a.cmd[1].colour = 99;
	a.kind = 2;
	a.width = 640;
	r = Step(e, a, false);
	check(Joined(r) == Join({ "L80 02 38 04 02 00 01", "S01 01 01 00 00 00 63 00 00 00" Q }), "2D: one change");
	check(ApplyAll(d, r) && Near(a, d.List()), "2D: one change is read");

	// Below the rounding nothing is written.
	a.vtx[0].x = 0.03f;
	r = Step(e, a, false);
	check(r.size() == 1, "2D: a change below the rounding is none");
	a.vtx[0].x = 0.f;

	// A command of group 2 comes in front: group 1 is not touched.
	SList b;
	b.width = 640;
	b.kind = 2;
	b.Add(Quad(2, 21), kUnit);
	b.Add(Quad(1, 10), kUnit);
	b.Add(Quad(1, 99), kUnit);
	b.Add(Quad(2, 20), kUnit);
	b.Add(Quad(1, 12), kUnit);
	r = Step(e, b, false);
	check(Joined(r) == Join({ "L80 02 38 04 02 01 04 02 01 01 02 02 01 01 01 02", "S02 00 01 00 00 00 15 00 00 00" Q,
		"S02 01 01 00 00 00 14 00 00 00" Q }), "2D: one more command " + Joined(r));
	check(ApplyAll(d, r), "2D: read after an unread list that changed nothing");
	check(Near(b, d.List()), "2D: one more command is read");

	// Slots that are gone come back only by a SET, even with the same content.
	SList c;
	c.width = 640;
	c.kind = 2;
	c.Add(Quad(1, 10), kUnit);
	r = Step(e, c, false);
	check(Joined(r) == Join({ "L80 02 38 04 02 01 01 01 01 00" }) && ApplyAll(d, r) && Near(c, d.List()), "2D: slots go");
	c.Add(Quad(1, 99), kUnit);
	r = Step(e, c, false);
	check(Joined(r) == Join({ "L80 02 38 04 02 01 01 01 02 01", "S01 01 01 00 00 00 63 00 00 00" Q }) && ApplyAll(d, r) &&
		Near(c, d.List()), "2D: a slot comes back");

	// The same counts in other runs.
	SList f1, f2;
	for (int i = 0; i < 4; ++i) {
		f1.Add(Quad((uint8_t)(1 + (i & 1)), 5), kUnit);
		f2.Add(Quad((uint8_t)(1 + i / 2), 5), kUnit);
	}
	ApplyAll(d, Step(e, f1, false));
	r = Step(e, f2, false);
	check(Joined(r) == Join({ "L80 07 38 04 00 01 02 01 02 02 02 00" }) && ApplyAll(d, r) && Near(f2, d.List()), "2D: order only");

	// Two runs change places: the counts of the table stay.
	SList g1, g2;
	g1.Add(Quad(1, 5), kUnit);
	g1.Add(Quad(2, 6), kUnit);
	g2.Add(Quad(2, 6), kUnit);
	g2.Add(Quad(1, 5), kUnit);
	ApplyAll(d, Step(e, g1, false));
	r = Step(e, g2, false);
	check(Joined(r) == Join({ "L80 07 38 04 00 01 02 02 01 01 01 00" }) && ApplyAll(d, r) && Near(g2, d.List()), "2D: runs change places");
	ApplyAll(d, Step(e, f2, false));

	// A key group sets all slots, and is enough for a new reader.
	r = Step(e, f2, true);
	C2DListState n;
	check(r.size() == 5 && ApplyAll(n, r) && Near(f2, n.List()), "2D: key group");
	check(ApplyAll(d, r) && Print(d.List()) == Print(n.List()), "2D: key group in the running reader");

	// The empty list.
	r = Step(e, SList(), true);
	check(Joined(r) == Join({ "L80 07 38 04 00 01 00 00" }) && ApplyAll(n, r) && n.List().count == 0 && n.List().width == 1920,
		"2D: empty list");

	// The first list of an encoder is complete without being asked, an empty one too, and again after Reset.
	{
		C2DListState first;
		r = Step(first, SList(), false);
		check(Joined(r) == Join({ "L80 07 38 04 00 01 00 00" }), "2D: first list is empty");
		Step(first, f2, false);
		first.Reset();
		check(first.List().count == 0 && Step(first, f2, false).size() == 5, "2D: all slots after Reset");
	}
}

static S2DCmd RandomCmd(std::vector<S2DVertex>& v)
{
	S2DCmd c = Cmd((uint8_t)(1 + below(5)), 0, next_u32());
	c.blender = below(8) ? (uint8_t)below(6) : (uint8_t)B2D_OTHER;
	c.texture = below(30);
	c.flags = below(2) ? F2D_VERTEX_COLOURS : 0;
	if (below(4) == 0) {
		c.has_scissor = 1;
		for (int i = 0; i < 4; ++i) c.scissor[i] = (int32_t)below(4000) - 100;
	}
	if (c.prim == PRIM_TEXT) {
		c.font = 1 + below(5);
		c.align = (uint8_t)below(3);
		c.text_height = (float)(8 + below(30));
		c.text_scale = 1.f;
		const uint32_t n = below(128);
		for (uint32_t i = 0; i < n; ++i) c.text[i] = (char)(1 + below(255));
	}
	const uint32_t n = c.prim == PRIM_TRIANGLES ? 3 * below(12) : c.prim == PRIM_LINES ? 2 * below(12) : c.vertex_count;
	v.resize(n);
	for (S2DVertex& x : v) {
		x.x = (float)below(192000) * 0.01f;
		x.y = (float)below(108000) * 0.01f;
		x.u = (float)below(1000) * 0.001f;
		x.v = (float)below(1000) * 0.001f;
		x.colour = next_u32();
	}
	return c;
}

// The next picture of a screen: mostly the same commands, some changed, some new, some gone.
static SList Change(const SList& from)
{
	SList to;
	if (below(50) == 0) return to;
	if (below(20) == 0) to.width = 1280;
	to.kind = (uint8_t)(below(20) ? 0 : below(3));
	const bool still = below(4) == 0;
	uint8_t group = 1;
	const uint32_t count = (uint32_t)from.cmd.size();
	for (uint32_t i = 0; i <= count; ++i) {
		for (uint32_t k = still ? 0 : below(100) ? 0 : 1 + below(5); (k || (count < 5 && i == count && to.cmd.size() < 20)) && to.cmd.size() < 250; k -= k ? 1 : 0) {
			std::vector<S2DVertex> v;
			S2DCmd c = RandomCmd(v);
			if (below(3) == 0) group = (uint8_t)below(32);
			c.group = group;
			to.Add(c, v);
		}
		if (i == count) break;
		S2DCmd c = from.cmd[i];
		std::vector<S2DVertex> v(from.vtx.begin() + c.first_vertex, from.vtx.begin() + c.first_vertex + c.vertex_count);
		group = c.group;
		if (!still && below(40) == 0) continue;
		if (!still && below(15) == 0) {
			c = RandomCmd(v);
			c.group = group;
		}
		to.Add(c, v);
	}
	return to;
}

static void TestListAnywhere()
{
	for (int round = 0; round < 30; ++round) {
		C2DListState e;
		SList l;
		std::vector<std::vector<SRecord>> stream;
		std::vector<std::string> want;
		std::vector<bool> key;
		size_t sets = 0, commands = 0;
		for (int i = 0; i < 80; ++i) {
			l = Change(l);
			const bool full = i % 16 == 0;
			stream.push_back(Step(e, l, full));
			key.push_back(full);
			want.push_back(Print(e.List()));
			sets += stream.back().size() - 1;
			commands += l.cmd.size();
			if (!Near(l, e.List())) { check(false, "2D: encoder holds the list"); return; }
		}
		check(round || sets < commands, "2D: unchanged slots are not written");

		// Start at any place: nothing before the next key group, and every list from there on.
		C2DListState d;
		for (int start = 0; start < 80; start += 1 + (int)below(5)) {
			d.Reset();
			bool ok = true, seen = false;
			for (int i = start; i < 80 && i < start + 40; ++i) {
				bool done = false;
				for (const SRecord& r : stream[i]) done = d.Apply(r.type, r.body.data(), r.body.size());
				seen = seen || key[i];
				// An empty list sets all its slots as well.
				const bool full = stream[i].size() > 1 || stream[i][0].body[5] == 0 ? false : stream[i][0].body[6] == 0;
				seen = seen || full;
				if (seen) ok = ok && done && Print(d.List()) == want[i];
				else ok = ok && (!done || Print(d.List()) == want[i]);
			}
			check(ok, "2D: lists after a key group, start " + std::to_string(start));
		}

		// Jump back and forth between key groups with one object and without Reset.
		bool ok = true;
		for (int k = 0; k < 20; ++k) {
			const int first = 16 * (int)below(5), last = first + (int)below(16);
			for (int i = first; i <= last; ++i) ok = ok && ApplyAll(d, stream[i]);
			ok = ok && Print(d.List()) == want[last];
		}
		check(ok, "2D: seeks");
	}
}

static void TestListLimits()
{
	C2DListState e;
	SList a;
	a.Add(Quad(1, 1), kUnit);
	Step(e, a, true);
	const std::string held = Print(e.List());
	size_t written;
	uint32_t records;
	auto refused = [&](const char* what, const SList& l) {
		written = 5;
		records = 5;
		check(!e.Diff(l.Get(), false, g_out.data(), g_out.size(), written, records) && !written && !records &&
			Print(e.List()) == held, std::string("2D: not written: ") + what);
		// The state still knows what the file holds.
		SList b = a;
		check(Step(e, b, false).size() == 1, std::string("2D: goes on after: ") + what);
	};
	SList l;
	for (int i = 0; i < 1025; ++i) l.Add(Quad(1, i), kUnit);
	refused("1025 commands", l);
	l = SList();
	for (int i = 0; i < 257; ++i) l.Add(Quad((uint8_t)(1 + (i & 1)), i), kUnit);
	refused("257 runs", l);
	l = SList();
	l.Add(Quad(32, 0), kUnit);
	refused("group 32", l);
	l = SList();
	l.Add(Cmd(PRIM_LINES, 1), std::vector<S2DVertex>(3));
	refused("three vertices of lines", l);
	l = a;
	l.cmd[0].first_vertex = 1;
	refused("vertices behind the list", l);
	l.cmd[0].first_vertex = 0xFFFFFFFFu;
	refused("first vertex 2^32 - 1", l);
	l = a;
	l.vtx[1].x = kNaN;
	refused("not a number", l);
	l = a;
	l.kind = 3;
	refused("kind 3", l);
	l = SList();
	for (int i = 0; i < 22; ++i) l.Add(Cmd(PRIM_TRIANGLES, 1), std::vector<S2DVertex>(3072));
	refused("more than 65536 vertices", l);

	// Every capacity below the need.
	l = a;
	l.Add(Quad(2, 7), kUnit);
	C2DListState m;
	Step(m, a, true);
	check(m.Diff(l.Get(), false, g_out.data(), g_out.size(), written, records), "2D: need");
	const size_t need = written;
	Step(m, a, true);
	for (size_t cap = 0; cap < need; ++cap) {
		Bytes out(need, 0xCC);
		check(!m.Diff(l.Get(), false, out.data(), cap, written, records) && !written && !records, "2D: capacity");
		for (size_t i = cap; i < need; ++i) check(out[i] == 0xCC, "2D: writes behind the capacity");
	}
	check(m.Diff(l.Get(), false, g_out.data(), need, written, records) && written == need && records == 2, "2D: fits exactly");

	// The largest lists.
	l = SList();
	for (int i = 0; i < 1024; ++i) l.Add(Quad((uint8_t)(i / 4 & 1), i), kUnit);
	C2DListState d;
	check(ApplyAll(d, Step(e, l, false)) && Near(l, d.List()) && d.List().count == 1024, "2D: 1024 commands in 256 runs");
	l = SList();
	for (int i = 0; i < 32; ++i) {
		std::vector<S2DVertex> v(2048);
		for (int k = 0; k < 2048; ++k) v[k] = S2DVertex{ (float)(i * k), (float)k, 0.f, 0.f, next_u32() };
		for (S2DVertex& x : v) if (x.x > 32767.f) x.x = 32767.f;
		S2DCmd c = Cmd(PRIM_LINES, (uint8_t)i);
		c.flags = F2D_VERTEX_COLOURS;
		l.Add(c, v);
	}
	check(ApplyAll(d, Step(e, l, false)) && Near(l, d.List()) && d.List().vertex_total == 65536, "2D: 65536 vertices");
}

// What E.12 says about a list that does not fit together.
static void TestListHostile()
{
	const Bytes quad = H(" 00 00 20 20 8*00");
	auto set = [&](const char* group_slot, uint8_t colour) { return SRecord{ UI2D_SET, H(group_slot) + H("01 00 00 00") + Bytes(1, colour) + H("00 00 00") + quad }; };
	auto list = [&](const char* hex) { return SRecord{ UI2D_LIST, H("80 07 38 04 00") + H(hex) }; };
	const SRecord full = list("01 01 01 02 02"), s0 = set("01 00", 1), s1 = set("01 01", 2);
	struct SCase { const char* what; std::vector<SRecord> r; uint32_t refused; bool lost; };
	const SCase cases[] = {
		{ "a second LIST before the first is complete", { list("00 01"), list("00 00") }, 2, true },
		{ "a SET at n", { list("00 01"), set("01 02", 9) }, 1, true },
		{ "a SET above n", { list("00 02"), set("01 00", 9), set("01 FF 07", 9) }, 1, true },
		{ "a SET for a group without a run", { list("00 01"), set("05 00", 9) }, 1, false },
		{ "a SET that cannot be read", { list("00 01"), { UI2D_SET, H("01") } }, 1, true },
		{ "a LIST that cannot be read", { { UI2D_LIST, H("80") } }, 1, true },
		{ "a LIST with more SET records than slots", { list("00 03") }, 1, true },
		{ "a new slot without a SET", { list("01 01 01 03 01"), set("01 00", 9) }, 1, true },
		{ "a full list with one slot twice", { full, s0, s0 }, 1, true },
		{ "a full list without one of its slots", { full, s0, set("05 00", 1) }, 2, true },
		{ "a SET too many", { list("00 00"), s0 }, 1, false },
		{ "an unknown record", { { 4, H("00") }, { UI2D_VIDEO, H("01 00 00 00 00") } }, 0, false } };
	for (const SCase& c : cases) {
		C2DListState d;
		check(!d.Apply(full.type, full.body.data(), full.body.size()) && !d.Apply(s0.type, s0.body.data(), s0.body.size()) &&
			d.Apply(s1.type, s1.body.data(), s1.body.size()) && d.List().count == 2, "2D hostile: start");
		const std::string before = Print(d.List());
		for (const SRecord& r : c.r) d.Apply(r.type, r.body.data(), r.body.size());
		check(d.Refused() == c.refused, std::string("2D hostile: counted: ") + c.what + " " + std::to_string(d.Refused()));
		check(Print(d.List()) == before, std::string("2D hostile: the list before stays: ") + c.what);
		// A list that builds on the dropped one is not shown; a full one is.
		const SRecord next = list("00 01"), change = set("01 01", 7);
		d.Apply(next.type, next.body.data(), next.body.size());
		check(d.Apply(change.type, change.body.data(), change.body.size()) == !c.lost &&
			(Print(d.List()) == before) == c.lost, std::string("2D hostile: next list: ") + c.what);
		check(ApplyAll(d, { full, s0, s1 }) && Print(d.List()) == before, std::string("2D hostile: next full list: ") + c.what);
	}

	// The vertex limit holds for the staged records and for the whole list.
	C2DListState d;
	Bytes lines = H("01 00 05 00 00 00 4*00 80 10") + Bytes(4096, 0);
	const SRecord big = list("01 01 01 21 21");
	d.Apply(big.type, big.body.data(), big.body.size());
	for (int i = 0; i < 33; ++i) {
		lines[1] = (uint8_t)i;
		check(!d.Apply(UI2D_SET, lines.data(), lines.size()), "2D hostile: 67584 vertices");
	}
	check(d.Refused() == 1 && d.List().count == 0, "2D hostile: vertices of one list");
	const SRecord most = list("01 01 01 20 20"), more = list("01 01 01 21 01");
	d.Apply(most.type, most.body.data(), most.body.size());
	bool done = false;
	for (int i = 0; i < 32; ++i) {
		lines[1] = (uint8_t)i;
		done = d.Apply(UI2D_SET, lines.data(), lines.size());
	}
	check(done && d.List().vertex_total == 65536, "2D hostile: 65536 vertices");
	d.Apply(more.type, more.body.data(), more.body.size());
	lines[1] = 32;
	check(!d.Apply(UI2D_SET, lines.data(), lines.size()) && d.List().count == 32, "2D hostile: vertices with the held ones");

	// The same slot over and over: the list stays small, the memory must too.
	C2DListState s;
	const SRecord wide = list("01 01 01 21 21"), sets = list("00 21");
	s.Apply(wide.type, wide.body.data(), wide.body.size());
	for (int i = 0; i < 33; ++i) {
		const SRecord small = { UI2D_SET, Bytes(1, 1) + Bytes(1, (uint8_t)i) + H("05 00 00 00 4*00 00") };
		done = s.Apply(small.type, small.body.data(), small.body.size());
	}
	check(done && s.List().count == 33, "2D hostile: 33 empty commands");
	s.Apply(sets.type, sets.body.data(), sets.body.size());
	lines[1] = 0;
	for (int i = 0; i < 33; ++i) done = s.Apply(UI2D_SET, lines.data(), lines.size());
	check(!done && s.Refused() == 1 && s.List().vertex_total == 0, "2D hostile: one slot set 33 times");

	// Bytes behind the known fields of a SET, and numbers in a longer form, change nothing.
	C2DListState x;
	SRecord longer = s0;
	longer.body = longer.body + Bytes(1000, 0xAA);
	SRecord form = s1;
	form.body = H("01 81 80 00 01 00 00 00 02 00 00 00") + quad;
	check(ApplyAll(x, { full, longer, form }) && ApplyAll(x, { list("00 00") }) && x.List().count == 2 && x.List().cmd[1].colour == 2,
		"2D hostile: longer records");

	// Damaged streams: no crash, and the next key group is right again.
	for (int round = 0; round < 60; ++round) {
		C2DListState e, r;
		SList l;
		for (int i = 0; i < 24; ++i) {
			l = Change(l);
			const bool key = i % 8 == 0;
			std::vector<SRecord> all = Step(e, l, key);
			if (!key)
				for (SRecord& rec : all) {
					if (below(6) == 0)
						for (uint32_t k = 1 + below(3); k && !rec.body.empty(); --k)
							rec.body[below((uint32_t)rec.body.size())] = (uint8_t)(below(2) ? next_u32() : below(8));
					if (below(40) == 0) rec.body.resize(below((uint32_t)rec.body.size() + 1));
					if (below(60) == 0) rec.type = (uint8_t)(1 + below(4));
				}
			for (const SRecord& rec : all) {
				uint8_t* exact = new uint8_t[rec.body.size()];
				if (!rec.body.empty()) memcpy(exact, rec.body.data(), rec.body.size());
				r.Apply(rec.type, exact, rec.body.size());
				delete[] exact;
			}
			const S2DList& held = r.List();
			bool sane = held.count <= 1024 && held.vertex_total <= 65536;
			for (uint32_t k = 0; k < held.count; ++k)
				sane = sane && held.cmd[k].first_vertex + held.cmd[k].vertex_count <= held.vertex_total && held.cmd[k].group < 32;
			check(sane, "2D hostile: the list is sound");
			if (key) check(Print(held) == Print(e.List()), "2D hostile: key group after damage");
		}
	}
}

static void Measure()
{
	SList a;
	while (a.cmd.size() < 250) {
		std::vector<S2DVertex> v;
		S2DCmd c = RandomCmd(v);
		c.group = (uint8_t)(a.cmd.size() / 20);
		a.Add(c, v);
	}
	C2DListState e, d;
	std::vector<std::vector<SRecord>> all;
	const int rounds = 2000;
	size_t written = 0, bytes = 0;
	uint32_t records = 0;
	clock_t t0 = clock();
	for (int i = 0; i < rounds; ++i) {
		a.cmd[i % 250].colour = (uint32_t)i;
		a.cmd[i * 7 % 250].colour = (uint32_t)i;
		e.Diff(a.Get(), false, g_out.data(), g_out.size(), written, records);
		bytes += written;
	}
	const double diff = (double)(clock() - t0) / CLOCKS_PER_SEC * 1e6 / rounds;
	for (int i = 0; i < rounds; ++i) {
		a.cmd[i % 250].colour = (uint32_t)i + 5;
		all.push_back(Step(e, a, i == 0));
	}
	t0 = clock();
	for (auto& r : all)
		for (const SRecord& x : r) d.Apply(x.type, x.body.data(), x.body.size());
	const double apply = (double)(clock() - t0) / CLOCKS_PER_SEC * 1e6 / rounds;
	printf("250 commands, 2 changed: Diff %.0f us, Apply %.0f us, %u bytes a list\n", diff, apply, (unsigned)(bytes / rounds));
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	TestFont();
	TestCam();
	TestBlendLists();
	TestWorld();
	TestEnv();
	TestFx();
	TestSnd();
	TestUi2dRecords();
	TestListGolden();
	TestListAnywhere();
	TestListLimits();
	TestListHostile();
	Measure();
	printf("%d checks, %d failed\n%s\n", g_checks, g_fail, g_fail ? "FAILED" : "all ok");
	return g_fail ? 1 : 0;
}
