// Standalone test of srm_demo/format/SrmCodec, SrmRecords and SrmIndex (not part of any vcxproj). Both variants, from
// Git Bash at the root of the repository:
//
//   F="../srm_demo/format/SrmCodec.cpp ../srm_demo/format/SrmRecords.cpp ../srm_demo/format/SrmIndex.cpp ../srm_demo/crypto/SrmSha256.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_records_test /O2 $F"
//   SRM_TEST_OUT=srm_records_test_x87 cmd //c "xr_3da\\tests\\build_srm_test.bat srm_records_test /O2 /arch:SSE /fp:fast /DSRM_TEST_X87_24 $F"
//
// The expected bytes (the hex texts) were written by hand from the tables of the design, E.5, E.6a and E.8. Never
// replace them by the output of the encoder: they are what keeps the format from changing unnoticed.
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include "srm_demo/format/SrmIndex.h"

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

static Bytes Seq(int first, int count)
{
	Bytes b;
	for (int i = 0; i < count; ++i) b.push_back((uint8_t)(first + i));
	return b;
}
static Bytes operator+(Bytes a, const Bytes& b) { a.insert(a.end(), b.begin(), b.end()); return a; }
static std::string Hex(const Bytes& b)
{
	std::string s;
	char t[4];
	for (size_t i = 0; i < b.size(); ++i) { snprintf(t, sizeof(t), "%02X ", b[i]); s += t; }
	return s;
}
template <class T> static void Fill(T& bytes, int first)
{
	uint8_t* p = (uint8_t*)&bytes;
	for (size_t i = 0; i < sizeof(T); ++i) p[i] = (uint8_t)(first + i);
}

// ---------------------------------------------------------------------------------------------
// One adapter for all records: encode a value, and decode bytes and encode the result again
// ---------------------------------------------------------------------------------------------

template <class T> struct SPlain
{
	T v;
	size_t Enc(uint8_t* out, size_t cap) const { return Encode(v, out, cap); }
	bool Dec(const uint8_t* in, size_t n) { return Decode(in, n, v); }
};
struct SFrameCase
{
	SFrameAnchor base;
	SFrameRec v;
	size_t Enc(uint8_t* out, size_t cap) const { return Encode(v, base, out, cap); }
	bool Dec(const uint8_t* in, size_t n) { return Decode(in, n, base, v); }
};
struct SActorCase
{
	SActorRec base, v;
	size_t Enc(uint8_t* out, size_t cap) const { return Encode(v, base, out, cap); }
	bool Dec(const uint8_t* in, size_t n) { return Decode(in, n, base, v); }
};
struct SDeviceCase
{
	SInputBase base;
	uint8_t device, result;
	std::vector<SInputItem> items;
	size_t Enc(uint8_t* out, size_t cap) const
	{
		const SInputDevice v = { device, result, (uint32_t)items.size(), items.data() };
		return Encode(v, base, out, cap);
	}
	bool Dec(const uint8_t* in, size_t n)
	{
		SInputDeviceView v;
		items.clear();
		if (!Decode(in, n, base, v)) return false;
		device = v.device;
		result = v.result;
		items.resize(v.count);
		for (uint32_t i = 0; i < v.count; ++i)
			if (!Item(v, i, items[i])) return false;
		SInputItem past;
		check(!Item(v, v.count, past), "DEVICE: no item behind the last one");
		// The two ways to move the base on agree.
		const SInputDevice w = { device, result, v.count, items.data() };
		SInputBase a = base, b = base;
		Advance(a, v);
		Advance(b, w);
		check(memcmp(&a, &b, sizeof(a)) == 0, "DEVICE: base after the record");
		return true;
	}
};
struct SSnapCase
{
	uint8_t reason;
	std::vector<SCvarItem> items;
	size_t Enc(uint8_t* out, size_t cap) const
	{
		const SEvtCvarSnap v = { reason, (uint32_t)items.size(), items.data() };
		return Encode(v, out, cap);
	}
	bool Dec(const uint8_t* in, size_t n)
	{
		SEvtCvarSnapView v;
		items.clear();
		if (!Decode(in, n, v)) return false;
		reason = v.reason;
		items.resize(v.count);
		for (uint32_t i = 0; i < v.count; ++i)
			if (!Item(v, i, items[i])) return false;
		return true;
	}
};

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

// 'fixed': a body that is longer than the fixed length is refused (SEAL, END).
template <class C> static void Golden(const char* name, const C& c, const Bytes& want, bool fixed = false)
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
	check(Stable(c, want + H("AA 00"), name) == !fixed, n + ": longer body");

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

template <class T> static void Plain(const char* name, const T& v, const Bytes& want, bool fixed = false)
{
	const SPlain<T> c = { v };
	Golden(name, c, want, fixed);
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

// ---------------------------------------------------------------------------------------------
// Primitives
// ---------------------------------------------------------------------------------------------

static void TestBytes()
{
	uint8_t b[128];
	CByteWriter w(b, sizeof(b));
	w.U8(0xAB);
	w.U16(0x1234);
	w.U32(0x89ABCDEFu);
	w.U64(0x0123456789ABCDEFull);
	w.I16(-2);
	w.F32(-1.5f);
	w.Vu(0);
	w.Vu(127);
	w.Vu(128);
	w.Vu(300);
	w.Vu(~0ull);
	w.Vs(0);
	w.Vs(-1);
	w.Vs(1);
	w.Vs(-64);
	w.Vs(64);
	w.Vs(INT64_MIN);
	w.Vs(INT64_MAX);
	w.Str("ab", 2);
	const Bytes want = H("AB 34 12 EF CD AB 89 EF CD AB 89 67 45 23 01 FE FF 00 00 C0 BF "
		"00 7F 80 01 AC 02 9*FF 01 00 01 02 7F 80 01 9*FF 01 FE 8*FF 01 02 61 62");
	check(w.Ok() && Bytes(b, b + w.Size()) == want, "writer bytes: " + Hex(Bytes(b, b + w.Size())));

	CByteReader r(b, w.Size());
	check(r.U8() == 0xAB && r.U16() == 0x1234 && r.U32() == 0x89ABCDEFu && r.U64() == 0x0123456789ABCDEFull, "reader: fixed");
	check(r.I16() == -2 && r.F32() == -1.5f, "reader: signed and float");
	check(r.Vu() == 0 && r.Vu() == 127 && r.Vu() == 128 && r.Vu() == 300 && r.Vu() == ~0ull, "reader: vu");
	check(r.Vs() == 0 && r.Vs() == -1 && r.Vs() == 1 && r.Vs() == -64 && r.Vs() == 64, "reader: vs");
	check(r.Vs() == INT64_MIN && r.Vs() == INT64_MAX, "reader: vs limits");
	const char* s;
	size_t n;
	check(r.Str(s, n, 2) && n == 2 && !memcmp(s, "ab", 2) && r.Left() == 0 && r.Ok(), "reader: str and end");
	check(r.U8() == 0 && !r.Ok() && r.U32() == 0 && r.Left() == 0 && r.Bytes(0) == nullptr, "reader: stays bad behind the end");

	struct { const char* hex; bool ok; uint64_t v; } vu[] = {
		{ "80 00", true, 0 },					// not the shortest form, but within ten bytes
		{ "9*80 00", true, 0 },
		{ "9*80 01", true, 1ull << 63 },
		{ "9*80 02", false, 0 },				// bit 64
		{ "9*FF 7F", false, 0 },
		{ "10*80 00", false, 0 },				// eleven bytes
		{ "10*80", false, 0 },
		{ "80", false, 0 },
		{ "", false, 0 } };
	for (auto& c : vu) {
		const Bytes in = H(c.hex);
		CByteReader q(in.data(), in.size());
		const uint64_t v = q.Vu();
		check(q.Ok() == c.ok && v == c.v, std::string("vu ") + c.hex);
	}

	const uint32_t bad[] = { 0x7F800000u, 0xFF800000u, 0x7FC00000u, 0x7F800001u, 0xFFFFFFFFu };
	for (uint32_t u : bad) {
		CByteWriter f(b, 4);
		f.U32(u);
		CByteReader q(b, 4);
		check(q.F32() == 0.f && !q.Ok(), "float that is not finite");
	}
	const uint32_t good[] = { 0x7F7FFFFFu, 0xFF7FFFFFu, 0x00000001u, 0x80000000u, 0x007FFFFFu };
	for (uint32_t u : good) {
		CByteWriter f(b, 4);
		f.F32(BitsFloat(u));
		CByteReader q(b, 4);
		check(FloatBits(q.F32()) == u && q.Ok(), "float bits survive");
	}

	const Bytes str = H("03 61 62 63");
	CByteReader too_long(str.data(), str.size());
	check(!too_long.Str(s, n, 2) && s == nullptr && n == 0 && !too_long.Ok(), "str above its limit");
	CByteReader cut(str.data(), 3);
	check(!cut.Str(s, n, 260) && !cut.Ok(), "str behind the end");
	const Bytes huge = H("9*FF 01");
	CByteReader h(huge.data(), huge.size());
	check(!h.Str(s, n, ~(size_t)0), "str with a 64-bit length");

	uint8_t small[4] = { 1, 1, 1, 1 };
	CByteWriter f(small, 3);
	f.U32(0x55555555u);
	check(!f.Ok() && f.Size() == 0 && small[0] == 1, "writer: all or nothing");
	f.U8(9);
	check(!f.Ok() && f.Size() == 0 && small[0] == 1, "writer: does nothing after an overflow");
	CByteWriter g(small, 3);
	g.Str("abc", 3);
	check(!g.Ok() && g.Size() == 0 && small[0] == 1, "writer: no length without its string");
	CByteWriter e(nullptr, 0);
	e.Bytes(nullptr, 0);
	check(e.Ok() && e.Size() == 0, "writer: empty");

	for (int i = 0; i < 100000; ++i) {
		const uint64_t v = ((uint64_t)next_u32() << 32 | next_u32()) >> below(64);
		CByteWriter x(b, 20);
		x.Vu(v);
		x.Vs((int64_t)(v << below(2)));
		CByteReader y(b, x.Size());
		if (y.Vu() != v) { check(false, "vu round trip"); break; }
		const int64_t t = y.Vs();
		if ((uint64_t)t != v && (uint64_t)t != v << 1) { check(false, "vs round trip"); break; }
	}
}

static void TestFraming()
{
	uint8_t buf[400];
	CRecordWriter w;
	w.Begin(buf, sizeof(buf), 1000);
	const Bytes body = Seq(1, 200);
	check(w.Put(1000, 1, "abc", 3) && w.Put(1300, 2, nullptr, 0) && w.Put(1200, 250, body.data(), 200), "framing: put");
	check(w.Count() == 3, "framing: count");
	const Bytes want = H("00 01 03 61 62 63  AC 02 02 00  00 FA C8 01") + body;
	check(Bytes(buf, buf + w.Size()) == want, "framing: bytes");

	const size_t full = w.Size();
	CRecordWriter tight;
	Bytes exact(full + 4, 0xCC);
	tight.Begin(exact.data(), full, 1000);
	check(tight.Put(1000, 1, "abc", 3) && tight.Put(1300, 2, nullptr, 0), "framing: tight put");
	check(!tight.Put(1200, 250, (want + want).data(), 201) && tight.Size() == 10 && tight.Count() == 2, "framing: does not fit");
	check(!tight.Put(1200, 250, body.data(), ~(size_t)0), "framing: absurd length");
	check(tight.Put(1200, 250, body.data(), 200) && tight.Size() == full, "framing: fits exactly");
	check(!tight.Put(1200, 1, nullptr, 0) && exact[full] == 0xCC, "framing: full");

	CRecordReader r;
	uint64_t t;
	uint8_t type;
	const uint8_t* p;
	size_t n;
	r.Begin(buf, full, 1000);
	check(r.Next(t, type, p, n) && t == 1000 && type == 1 && n == 3 && !memcmp(p, "abc", 3), "framing: record 1");
	check(r.Next(t, type, p, n) && t == 1300 && type == 2 && n == 0, "framing: record 2");
	check(r.Next(t, type, p, n) && t == 1300 && type == 250 && n == 200, "framing: unknown type comes out, time is raised");
	check(!r.Next(t, type, p, n) && !r.Bad(), "framing: end");

	for (size_t cut = 0; cut < full; ++cut) {
		r.Begin(buf, cut, 1000);
		int count = 0;
		while (r.Next(t, type, p, n)) ++count;
		check(r.Bad() == !(cut == 0 || cut == 6 || cut == 10), "framing: truncated");
		check(count == (cut < 6 ? 0 : cut < 10 ? 1 : 2), "framing: records before the damage");
	}
	struct { const char* hex; uint64_t t0; bool bad; } damage[] = {
		{ "10*80 00 01 00", 0, true },			// dt of eleven bytes
		{ "00 01 10*80 00", 0, true },
		{ "00 01 9*FF 01", 0, true },			// body of 2^64 - 1 bytes
		{ "00 01 FF FF FF FF 0F 00", 0, true },
		{ "9*FF 01 01 00", 0, true },			// beyond int64
		{ "8*FF 7F 01 00", 0, false },			// 2^63 - 1 exactly
		{ "8*FF 7F 01 00", 1, true },
		{ "00 01 00", 1ull << 63, true } };
	for (auto& c : damage) {
		const Bytes in = H(c.hex);
		r.Begin(in.data(), in.size(), c.t0);
		const bool ok = r.Next(t, type, p, n);
		check(ok == !c.bad && r.Bad() == c.bad, std::string("framing: ") + c.hex);
		check(!c.bad || (!r.Next(t, type, p, n) && r.Bad()), "framing: stays bad");
	}
}

static void TestQuat()
{
	struct { float q[4]; int bits; uint64_t v; } layout[] = {
		{ { 0, 0, 0, 1 }, 20, 3 },
		{ { 1, 0, 0, 0 }, 20, 0 },
		{ { -1, 0, 0, 0 }, 20, 0 },
		{ { 0, 0, 0, 0 }, 15, 0 },
		{ { 0.5f, 0.5f, 0.5f, 0.5f }, 10, 0x5A5695A4u },
		{ { -0.5f, 0.5f, -0.5f, 0.5f }, 10, 0xA5D69A5Cu },
		{ { 0.5f, 0.5f, 0.5f, 0.5f }, 15, 0x2D415A82B504ull },
		{ { 0.5f, 0.5f, 0.5f, 0.5f }, 20, 0x16A09D6A09D6A09Cull },
		// The largest value on a tie, the first one wins: y = -x becomes the lowest value, -511.
		{ { 0.70710678f, -0.70710678f, 0, 0 }, 10, (uint64_t)(1024 - 511) << 2 },
		{ { 0, 0.6f, 0, -0.8f }, 10, 3 | (uint64_t)(1024 - 434) << 12 },
		{ { 0, 0, 0.8f, 0.6f }, 15, 2 | 13901ull << 32 } };
	for (auto& c : layout)
		check(QuatPack(c.q, c.bits) == c.v, "quaternion layout");

	const float nan[4] = { BitsFloat(0x7FC00000u), 0, 0, 1 };
	check(QuatPack(nan, 20) == 3, "a quaternion that is not finite");

	const float zero[4] = { 0, 0, 0, 1 };
	float q[4];
	QuatUnpack(QuatPack(zero, 10), 10, q);
	check(q[0] == 0 && q[1] == 0 && q[2] == 0 && q[3] == 1, "no rotation is exact");

	const int bits[3] = { 20, 15, 10 };
	for (int b = 0; b < 3; ++b) {
		const int n = bits[b];
		// The half step of a stored component, and what it can do to the angle in the worst case: the fourth
		// component follows with at most three times the error.
		const float step = 0.5f / (1.41421356f * (float)((1 << (n - 1)) - 1));
		const float worst = 2.f * 3.4641016f * step + 4e-7f;
		float max_angle = 0, sum = 0;
		const int rounds = 20000;
		bool unit = true, spare = true, idempotent = true;
		for (int i = 0; i < rounds; ++i) {
			float a[4], length;
			do {
				length = 0;
				for (int k = 0; k < 4; ++k) {
					a[k] = (float)(int32_t)(below(2000001) - 1000000) * 1e-6f;
					length += a[k] * a[k];
				}
			} while (length < 0.01f);
			length = sqrtf(length);
			float dot = 0;
			for (int k = 0; k < 4; ++k) a[k] /= length;
			const uint64_t v = QuatPack(a, n);
			spare = spare && v >> (2 + 3 * n) == 0;
			QuatUnpack(v, n, q);
			idempotent = idempotent && QuatPack(q, n) == v;
			for (int k = 0; k < 4; ++k) dot += a[k] * q[k];
			float d = 0, l = 0;
			for (int k = 0; k < 4; ++k) {
				const float e = q[k] - (dot < 0 ? -a[k] : a[k]);
				d += e * e;
				l += q[k] * q[k];
			}
			unit = unit && fabsf(l - 1.f) < 1e-6f;
			const float angle = 2.f * sqrtf(d);
			if (angle > max_angle) max_angle = angle;
			sum += angle * angle / (float)rounds;
		}
		printf("quaternion, %d bits: error rms %.6f, max %.6f, bound %.6f degree\n", n, sqrtf(sum) * 57.29578f,
			max_angle * 57.29578f, worst * 57.29578f);
		check(max_angle <= worst, "quaternion error");
		check(unit, "unpacked quaternions have the length 1");
		check(spare, "spare bits are zero");
		// With fewer bits two components can become equal, and then another one is the largest.
		check(idempotent || n != 20, "a packed quaternion packs to itself");
		unit = true;
		for (int i = 0; i < 20000; ++i) {
			const uint64_t v = (uint64_t)next_u32() << 32 | next_u32();
			QuatUnpack(v, n, q);
			float l = 0;
			for (int k = 0; k < 4; ++k) l += q[k] * q[k];
			unit = unit && fabsf(l - 1.f) < 1e-6f;
		}
		check(unit, "any bits give a unit quaternion");
	}
}

// ---------------------------------------------------------------------------------------------
// Records
// ---------------------------------------------------------------------------------------------

static const float kMaxF = BitsFloat(0x7F7FFFFFu);
static const uint32_t kU32 = 0xFFFFFFFFu;

static void TestDict()
{
	const SDictEntry v = { 300, DK_SAVE, "a b", 3 };
	Plain("ENTRY", v, H("AC 02 0D 03 61 20 62"));
	const SDictEntry empty = { 1, DK_VISUAL, "", 0 };
	Plain("ENTRY empty", empty, H("01 01 00"));
	const std::string longest(260, 'x');
	const SDictEntry max = { kMaxDictId, DK_TEXT, longest.data(), 260 };
	Plain("ENTRY longest", max, H("80 80 10 0C 84 02 260*78"));

	Refused<SDictEntry>("ENTRY id 0", H("00 01 00"));
	Refused<SDictEntry>("ENTRY id 262145", H("81 80 10 01 00"));
	Refused<SDictEntry>("ENTRY id of 64 bits", H("81 80 80 80 10 01 00"));
	Refused<SDictEntry>("ENTRY kind 0", H("01 00 00"));
	// A later version may add kinds: a version 1 reader keeps the entry, so that the ids behind it still rise without a
	// hole (review F2). It resolves to nothing, because DictNameOk knows no such kind.
	const SDictEntry later = { 2, 14, "x", 1 };
	Plain("ENTRY kind 14", later, H("02 0E 01 78"));
	const SDictEntry last = { 2, 255, "x", 1 };
	Plain("ENTRY kind 255", last, H("02 FF 01 78"));
	check(!DictNameOk(14, "x", 1) && !DictNameOk(255, "x", 1), "ENTRY of a later kind resolves to nothing");
	Refused<SDictEntry>("ENTRY of 261 bytes", H("01 01 85 02 261*78"));
	const SDictEntry too_long = { 1, DK_TEXT, longest.data(), 261 };
	NotWritten("ENTRY of 261 bytes", too_long);
}

static void TestFrame()
{
	const SFrameAnchor a = { 0x1122334455667788ull, 0x01020304u, 0x05060708u, 0x3C888889u, 0x0A0B0C0Du };
	Plain("ANCHOR", a, H("88 77 66 55 44 33 22 11  04 03 02 01  08 07 06 05  89 88 88 3C  0D 0C 0B 0A"));

	SFrameCase f = { a, { a.qpc + 166667, FRF_ACTIVE | FRF_LEVEL_READY | FRF_RENDERED | FRF_DRIVEN_BRANCH, a.time_global + 17,
		0x3C888888u, 0x3C8BCF65u, 16, a.frame + 1, a.steps + 2 } };
	Golden("F", f, H("8B 96 0A  B2 04  11  88 88 88 3C  65 CF 8B 3C  10  01  02"));
	// Counters that start again: the difference runs through zero.
	f.v.time_global = 0;
	f.v.steps = 0;
	f.v.frame = kU32;
	f.v.qpc = 0;
	f.v.flags = f.v.time_delta = f.v.measured = kU32;
	const SFrameAnchor one = { 1, 1, 0, 0, 1 };
	f.base = one;
	Golden("F wrapped", f, H("9*FF 01  FF FF FF FF 0F  FF FF FF FF 0F  88 88 88 3C  FF FF FF FF  FF FF FF FF 0F  FF FF FF FF 0F  FF FF FF FF 0F"));
	SFrameRec out;
	const Bytes wide = H("00 80 80 80 80 10 00 8*00 00 00 00");		// flags of 33 bits
	check(!Decode(wide.data(), wide.size(), one, out), "F with flags of 33 bits is refused");

	SFrameAnchor run = one;
	Advance(run, f.v);
	check(run.qpc == f.v.qpc && run.time_global == f.v.time_global && run.frame == f.v.frame &&
		run.ftime_delta == f.v.ftime_delta && run.steps == f.v.steps, "F: the next base");

	const SFrameLoadStep s = { 7 };
	Plain("LOADSTEP", s, H("07"));
}

static void TestActor()
{
	SActorCase c = {};
	Golden("A of zeros", c, H("00 00"));
	const uint32_t w[kActorWords] = { FloatBits(1.f), FloatBits(-2.f), FloatBits(100000.f), FloatBits(0.5f), 0, FloatBits(-kMaxF),
		FloatBits(3.f), 0x80000000u, 0x12345678u, 1, ACF_PRESENT | ACF_ALIVE | ACF_FIRST_PERSON };
	memcpy(c.v.word, w, sizeof(w));
	// 1.0 = 3F800000, -2.0 = C0000000, 100000.0 = 47C35000, 0.5 = 3F000000, -FLT_MAX = FF7FFFFF, 3.0 = 40400000
	Golden("A first", c, H("EF 07  80 80 80 FC 03  80 80 80 80 0C  80 A0 8D BE 04  80 80 80 F8 03  FF FF FF FB 0F  "
		"80 80 80 82 04  80 80 80 80 08  F8 AC D1 91 01  01  0B"));
	c.base = c.v;
	c.v.word[AW_POSITION] ^= 0x155;
	c.v.word[AW_FLAGS] ^= ACF_ALIVE;
	Golden("A next", c, H("01 04  D5 02  02"));

	SActorRec base = {}, out;
	struct { const char* name; Bytes in; } bad[] = {
		{ "A mask bit 11", H("00 08 01") },
		{ "A word of 33 bits", H("00 02 80 80 80 80 10") },
		{ "A position above 100 km", H("01 00 81 A0 8D BE 04") },
		{ "A position below -100 km", H("02 00 81 A0 8D BE 0C") },
		{ "A position not a number", H("04 00 80 80 80 FE 07") },
		{ "A velocity infinite", H("08 00 80 80 80 FC 07") },
		{ "A pitch not a number", H("80 00 80 80 80 FE 0F") } };
	for (auto& b : bad) {
		memset(&out, 1, sizeof(out));
		check(!Decode(b.in.data(), b.in.size(), base, out) && out.word[0] == 0 && out.word[10] == 0, std::string(b.name) + " is refused");
	}
	// The sum decides, not the difference: this word is finite against zero and infinite against its base.
	base.word[AW_VELOCITY] = 0x7F000000u;
	const Bytes x = H("08 00 80 80 80 04");
	check(!Decode(x.data(), x.size(), base, out), "A velocity infinite through the base is refused");
	uint8_t buf[64];
	SActorRec v = {};
	v.word[AW_POSITION + 2] = FloatBits(-100000.f) + 1;
	check(Encode(v, base, buf, sizeof(buf)) == 0, "A position outside is not written");

	const SActorSlow s = { 1.f, 0.5f, 0.f, 2.f, -1.f, 0.25f, 3.f, 4, 0x1E, 0x0102, 1, 2, 0x0304, 0x05060708u, 50.f, 300, 9 };
	Plain("SLOW", s, H("00 00 80 3F  00 00 00 3F  00 00 00 00  00 00 00 40  00 00 80 BF  00 00 80 3E  00 00 40 40  "
		"04  1E 00  02 01  01  02  04 03  08 07 06 05  00 00 48 42  AC 02  09"));
	const SActorSlow m = { kMaxF, -kMaxF, 0, 0, 0, 0, 0, 255, 65535, 65535, 255, 255, 65535, kU32, -kMaxF, 0, 255 };
	Plain("SLOW extreme", m, H("FF FF 7F 7F  FF FF 7F FF  20*00  FF  FF FF  FF FF  FF  FF  FF FF  FF FF FF FF  FF FF 7F FF  00  FF"));
	Refused<SActorSlow>("SLOW infinite health", H("00 00 80 7F 24*00 01 8*00 4*00 4*00 00 00"));
	Refused<SActorSlow>("SLOW item above the dictionary", H("28*00 13*00 4*00 81 80 10 00"));
}

static void TestInput()
{
	SDeviceCase d = {};
	d.device = 1;
	d.result = 1;
	d.base.time_ms[0] = d.base.sequence[0] = 77;	// the other device: must not matter
	d.base.time_ms[1] = 1000;
	d.base.sequence[1] = 50;
	d.items = { { 0, -3, 1000, 51 }, { 4, 200, 1300, 52 } };
	Golden("DEVICE", d, H("01 01 02  00 05 00 01  04 90 03 AC 02 01"));
	d.device = 0;
	d.result = 3;
	d.base.time_ms[0] = kU32;
	d.base.sequence[0] = 5;
	d.items = { { kMaskedKey, 0x80, 0, 4 }, { kU32, INT32_MIN, kU32, 4 }, { 0, INT32_MAX, kU32, 4 } };
	Golden("DEVICE wrapped", d, H("00 03 03  FF 01 80 02 01 FF FF FF FF 0F  FF FF FF FF 0F FF FF FF FF 0F FF FF FF FF 0F 00  "
		"00 FE FF FF FF 0F 00 00"));
	d.items.clear();
	d.result = 2;
	Golden("DEVICE empty", d, H("00 02 00"));
	d.items.assign(64, SInputItem{ 1, 1, kU32, 5 });
	Bytes full = H("00 02 40");
	for (int i = 0; i < 64; ++i) full = full + H("01 02 00 00");
	Golden("DEVICE of 64 items", d, full);

	SInputDeviceView v;
	const SInputBase zero = {};
	const char* bad[] = { "02 00 00", "00 04 00", "00 00 41 260*00", "00 00 9*FF 01", "00 00 01 80 80 80 80 10 00 00 00",
		"00 00 01 00 80 80 80 80 10 00 00", "00 00 01 00 00 80 80 80 80 10 00", "00 00 02 00 00 00 00" };
	for (const char* hex : bad) {
		const Bytes in = H(hex);
		check(!Decode(in.data(), in.size(), zero, v) && v.count == 0 && v.items == nullptr, std::string("DEVICE refused: ") + hex);
	}
	uint8_t buf[600];
	std::vector<SInputItem> many(65);
	const SInputDevice too_many = { 0, 0, 65, many.data() }, no_device = { 2, 0, 0, nullptr }, no_result = { 0, 4, 0, nullptr };
	check(!Encode(too_many, zero, buf, 600) && !Encode(no_device, zero, buf, 600) && !Encode(no_result, zero, buf, 600), "DEVICE not written");

	// Items in any order.
	for (uint32_t i = 0; i < 65; ++i) many[i] = SInputItem{ i, (int32_t)(i * 1000), i * i, i * 7 };
	const SInputDevice order = { 1, 0, 64, many.data() };
	const size_t n = Encode(order, zero, buf, sizeof(buf));
	check(n && Decode(buf, n, zero, v), "DEVICE for random access");
	for (int k = 0; k < 2000; ++k) {
		const uint32_t i = below(64);
		SInputItem item;
		check(Item(v, i, item) && !memcmp(&item, &many[i], sizeof(item)), "DEVICE random access");
	}

	const SInputDelivered e = { 7, 300, -120, 120 };
	Plain("DELIVERED", e, H("07 AC 02 EF 01 F0 01"));
	const SInputDelivered em = { 0, kU32, INT32_MIN, INT32_MAX };
	Plain("DELIVERED extreme", em, H("00 FF FF FF FF 0F FF FF FF FF 0F FE FF FF FF 0F"));
	Refused<SInputDelivered>("DELIVERED kind 8", H("08 00 00 00"));
	Refused<SInputDelivered>("DELIVERED key of 33 bits", H("00 80 80 80 80 10 00 00"));
	Refused<SInputDelivered>("DELIVERED dx of 33 bits", H("00 00 80 80 80 80 10 00"));

	const SInputLevel l = { 4, 0x11, 130, 1, -1 };
	Plain("LEVEL input", l, H("04 11 82 01 02 01"));
	Refused<SInputLevel>("LEVEL input kind 5", H("05 00 00 00 00"));

	const SInputLook k = { 5, -6, 0.5f, 2.f, 1.f, -1.f, 3.f, 0.25f };
	Plain("LOOK", k, H("0A 0B  00 00 00 3F  00 00 00 40  00 00 80 3F  00 00 80 BF  00 00 40 40  00 00 80 3E"));
	Refused<SInputLook>("LOOK not a number", H("00 00 20*00 00 00 C0 7F"));
	const SInputLook nan = { 0, 0, 0, 0, 0, 0, 0, BitsFloat(0xFF800000u) };
	NotWritten("LOOK infinite", nan);
}

static const STimerFacts kTf = { TFS_RUNNING | TFS_SUSPENDED, 3, 0x0102030405060708ull, 0x1112131415161718ull, 0x21222324ull,
	0x3132333435363738ull, 2, 5, 60, 300 };
static Bytes TfBytes()
{
	return H("0A 03  08 07 06 05 04 03 02 01  18 17 16 15 14 13 12 11  24 23 22 21 00 00 00 00  38 37 36 35 34 33 32 31  "
		"02 00 00 00  05 00 00 00  3C 00 00 00  AC 02");
}
static const STimerFacts kTfNone = { 0, 0, ~0ull, 0, 0, 0, -1, kU32, 0, 0 };
static Bytes TfNoneBytes()
{
	return H("00 00  8*FF  24*00  FF FF FF FF  FF FF FF FF  00 00 00 00  00");
}

static void TestEvt()
{
	const SEvtCmd cmd = { 300, 0, true, 2, 4 };
	Plain("CMD", cmd, H("AC 02 00 01 02 04"));
	Refused<SEvtCmd>("CMD without a name", H("00 00 01 02 04"));
	Refused<SEvtCmd>("CMD enabled 2", H("01 00 02 00 00"));
	Refused<SEvtCmd>("CMD origin 5", H("01 00 01 00 05"));

	const SEvtCvar cvar = { 1, 129 };
	Plain("CVAR", cvar, H("01 81 01"));
	Refused<SEvtCvar>("CVAR without a status", H("01 00"));

	SSnapCase snap = { 2, { { 1, 2 }, { 300, 3 }, { kMaxDictId, kMaxDictId } } };
	Golden("CVARSNAP", snap, H("02 03  01 02  AC 02 03  80 80 10 80 80 10"));
	snap.items.clear();
	snap.reason = 0;
	Golden("CVARSNAP empty", snap, H("00 00"));
	SEvtCvarSnapView sv;
	for (const char* hex : { "03 00", "00 02 01 01 01", "00 01 00 01", "00 01 01 00", "00 FF FF FF FF 0F 01 01", "00 80 80 80 80 10" }) {
		const Bytes in = H(hex);
		check(!Decode(in.data(), in.size(), sv) && sv.count == 0, std::string("CVARSNAP refused: ") + hex);
	}

	const SEvtKernel kernel = { KERNEL_DISCONNECT, 0, 128 };
	Plain("KERNEL", kernel, H("02 00 80 01"));
	Refused<SEvtKernel>("KERNEL kind 3", H("03 00 00"));

	const SEvtLoadTitle title = { 5 };
	Plain("LOADTITLE", title, H("05"));
	Refused<SEvtLoadTitle>("LOADTITLE 0", H("00"));
	const SEvtQuickLoad quick = { 6 };
	Plain("QUICKLOAD", quick, H("06"));
	const SEvtMenu menu = { true };
	Plain("MENU", menu, H("01"));
	Refused<SEvtMenu>("MENU 2", H("02"));
	const SEvtPause pause = { true, false, true, 300 };
	Plain("PAUSE", pause, H("01 00 01 AC 02"));
	const SEvtFocus focus = { false };
	Plain("FOCUS", focus, H("00"));

	const SEvtVidMode vid = { 2560, 1440, true, 2, 1.f, 0.5f, 2.f };
	Plain("VIDMODE", vid, H("00 0A A0 05 01 02  00 00 80 3F  00 00 00 3F  00 00 00 40"));
	Refused<SEvtVidMode>("VIDMODE renderer 0", H("00 0A A0 05 01 00 12*00"));
	Refused<SEvtVidMode>("VIDMODE renderer 3", H("00 0A A0 05 01 03 12*00"));

	const SEvtSequence seq = { true, 7 };
	Plain("SEQUENCE", seq, H("01 07"));
	const SEvtTimer timer = { TIMER_IGT_SETBACK, kTf };
	Plain("TIMER", timer, H("06") + TfBytes());
	const SEvtTimer none = { TIMER_RESET, kTfNone };
	Plain("TIMER without a split", none, H("00") + TfNoneBytes());
	Refused<SEvtTimer>("TIMER kind 8", H("08") + TfNoneBytes());
	Refused<SEvtTimer>("TIMER split index -2", H("00 00 00 32*00 FE FF FF FF 8*00 00"));

	const SEvtSaveWritten written = { 8, 0x01020304u, 0x11121314u, 200 };
	Plain("SAVE_WRITTEN", written, H("08  04 03 02 01  14 13 12 11  C8 01"));
	const SEvtSaveLoad load = { 9, 0 };
	Plain("SAVE_LOAD", load, H("09 00"));
	const SEvtSaveLoad load_ref = { 9, 300 };
	Plain("SAVE_LOAD with its ledger reference", load_ref, H("09 AC 02"));
	Refused<SEvtSaveLoad>("SAVE_LOAD without the reference", H("09"));
	const SEvtTeleport tele = { { 1.f, -100000.f, 100000.f } };
	Plain("TELEPORT", tele, H("00 00 80 3F  00 50 C3 C7  00 50 C3 47"));
	Refused<SEvtTeleport>("TELEPORT outside", H("8*00 01 50 C3 47"));
	const SEvtTimeFactor factor = { 10.f };
	Plain("TIMEFACTOR", factor, H("00 00 20 41"));
	const SEvtHit hit = { 0.5f, 4, 300 };
	Plain("HIT", hit, H("00 00 00 3F 04 AC 02"));

	SEvtDeath death;
	uint8_t byte = 0;
	check(Encode(death, &byte, 0) == 0 && Decode(nullptr, 0, death) && Decode(&byte, 1, death), "DEATH is empty");

	const SEvtItem item = { 1, 10 };
	Plain("ITEM", item, H("01 0A"));
	Refused<SEvtItem>("ITEM op 2", H("02 0A"));
	const SEvtShot shot = { 11 };
	Plain("SHOT", shot, H("0B"));
	const SEvtUse use = { 12 };
	Plain("USE", use, H("0C"));
	const SEvtRandom random = { 0x89ABCDEFu };
	Plain("RANDOM", random, H("EF CD AB 89"));
	const SEvtFeature feature = { 63, 1, 0 };
	Plain("FEATURE", feature, H("3F 01 00"));
	Refused<SEvtFeature>("FEATURE bit 64", H("40 00 00"));
	const SEvtGap gap = { kU32 };
	Plain("GAP", gap, H("FF FF FF FF 0F"));
	const SEvtNote note = { NOTE_DICT_FULL, 3 };
	Plain("NOTE", note, H("06 03"));
	Refused<SEvtNote>("NOTE kind 0", H("00 03"));
	Refused<SEvtNote>("NOTE kind 7", H("07 03"));

	const SEvtState state = { STF_ACTIVE | STF_LEVEL_READY, kTf, 10.f, 0x8000000000000001ull, 1, 300, 14, 4 };
	Plain("STATE", state, H("14") + TfBytes() + H("00 00 20 41  01 00 00 00 00 00 00 80  01  AC 02  0E  04"));
	const SEvtSleepGap sleep = { 0x0102030405060708ull };
	Plain("SLEEPGAP", sleep, H("08 07 06 05 04 03 02 01"));
	const SEvtLevel level = { 2 };
	Plain("LEVEL", level, H("02"));
}

static void TestLedger()
{
	const SLedgerOpen open = { 300, 2, FC_CONSOLE, OPF_HIDES_ARCHIVE | OPF_WRITTEN, 1, 0x01020304u, 0x11121314u, 0x21222324u, 0x31323334u };
	Plain("OPEN", open, H("AC 02 02 0C 0A 01  04 03 02 01  14 13 12 11  24 23 22 21  34 33 32 31"));
	Refused<SLedgerOpen>("OPEN reference 0", H("00 02 0C 0A 01 16*00"));
	Refused<SLedgerOpen>("OPEN class 13", H("01 02 0D 0A 01 16*00"));
	Refused<SLedgerOpen>("OPEN without a file", H("01 00 0C 0A 01 16*00"));

	SLedgerHash hash = { 7, HASH_CACHED, {}, 0 };
	Fill(hash.hash, 1);
	Plain("HASH", hash, H("07 04") + Seq(1, 32));
	hash.status = HASH_UNREADABLE;
	Plain("HASH unreadable", hash, H("07 03"));
	hash.status = HASH_HELD;
	hash.held_ms = 300;
	Plain("HASH held", hash, H("07 05") + Seq(1, 32) + H("AC 02"));
	hash.status = HASH_STILL_HELD;
	Plain("HASH still held", hash, H("07 06 AC 02"));
	Refused<SLedgerHash>("HASH held, without the time", H("07 05") + Seq(1, 32));
	Refused<SLedgerHash>("HASH status 7", H("07 07") + Seq(1, 32));

	SLedgerArchive archive = { 0, 130, 0x0102030405060708ull, {} };
	Fill(archive.table_hash, 100);
	Plain("ARCHIVE", archive, H("00 82 01  08 07 06 05 04 03 02 01") + Seq(100, 32));

	SLedgerModule module = { 3, 2, 0x01020304u, 0x45464748u, { 6, 1, 0x1234, 0xFFFF }, true, {} };
	Fill(module.hash, 50);
	Plain("MODULE", module, H("03 02  04 03 02 01  48 47 46 45  06 00 01 00 34 12 FF FF  01") + Seq(50, 32));
	module.has_hash = false;
	Plain("MODULE without a hash", module, H("03 02  04 03 02 01  48 47 46 45  06 00 01 00 34 12 FF FF  00"));
	module.renamed = true;
	Plain("MODULE with another name than its file", module, H("03 12  04 03 02 01  48 47 46 45  06 00 01 00 34 12 FF FF  00"));
	Refused<SLedgerModule>("MODULE where 19", H("03 13 16*00 00"));
	Refused<SLedgerModule>("MODULE where 32", H("03 20 16*00 00"));
	Refused<SLedgerModule>("MODULE where 3", H("03 03 16*00 00"));
	Refused<SLedgerModule>("MODULE has_hash 2", H("03 02 16*00 02") + Seq(50, 32));

	SLedgerConfig config = { 0, {} };
	Fill(config.hash, 200);
	Plain("CONFIG", config, H("00") + Seq(200, 32));
	Refused<SLedgerConfig>("CONFIG which 1", H("01") + Seq(200, 32));

	check(LEDGER_REPEAT == 6, "REPEAT is record 6");
	const SLedgerRepeat repeat = { 300, 2 };
	Plain("REPEAT", repeat, H("AC 02 02"));
	Refused<SLedgerRepeat>("REPEAT reference 0", H("00 02"));
	Refused<SLedgerRepeat>("REPEAT count 0", H("01 00"));
}

// ---------------------------------------------------------------------------------------------
// HEAD, SEAL, END
// ---------------------------------------------------------------------------------------------

static SSha256 HashOf(const char* purpose, const Bytes& rest)
{
	Bytes all((const uint8_t*)purpose, (const uint8_t*)purpose + strlen(purpose));
	all = all + rest;
	return Sha256(all.data(), all.size());
}
static bool Same(const SSha256& a, const SSha256& b) { return memcmp(a.b, b.b, 32) == 0; }

static bool TextAccepted(uint16_t tag, const std::string& text)
{
	uint8_t buf[17000];
	CHeadWriter w;
	w.Begin(buf, sizeof(buf));
	w.Text(tag, text.data(), text.size());
	return w.Ok() && w.Size() == text.size() + 6;
}

static bool HeadOpens(const Bytes& b)
{
	CHeadReader r;
	return r.Open(b.data(), b.size());
}

static bool HeadValue(const std::string& text, const char* key, std::string& value, size_t cap = 256)
{
	Bytes b = H("01 00");
	for (int i = 0; i < 4; ++i) b.push_back((uint8_t)(text.size() >> 8 * i));
	b.insert(b.end(), text.begin(), text.end());
	CHeadReader r;
	check(r.Open(b.data(), b.size()), "HEAD opens");
	char out[300] = "x";
	const bool ok = r.Value(1, key, out, cap);
	value = cap ? out : "";
	return ok;
}

static void TestHead()
{
	SHeadPrev prev;
	Fill(prev.take_id, 1);
	Fill(prev.chain, 17);
	Plain("tag 5", prev, Seq(1, 48));

	SHeadClock clock = { 0x0102030405060708ull, 10000000, { 1, 2, 3, 4, 5, 6, 7, ~0ull }, 0x1112131415161718ull, -60 };
	Plain("tag 6", clock, H("08 07 06 05 04 03 02 01  80 96 98 00 00 00 00 00  01 7*00 02 7*00 03 7*00 04 7*00 05 7*00 06 7*00 07 7*00 8*FF  "
		"18 17 16 15 14 13 12 11  C4 FF FF FF  00 00 00 00"));
	Refused<SHeadClock>("tag 6 with the frequency 0", H("96*00"));
	Refused<SHeadClock>("tag 6 with a used spare field", H("8*00 01 7*00 76*00 01 00 00 00"));

	SHeadChallenge word = { 1, {}, { 'h', 'i' } };
	Fill(word.text_hash, 30);
	Plain("tag 7", word, H("01 00 00 00") + Seq(30, 32) + H("68 69 62*00"));
	Refused<SHeadChallenge>("tag 7 type 2", H("02 99*00"));
	Refused<SHeadChallenge>("tag 7 spare byte", H("01 00 01 97*00"));

	SHeadTimer timer = { kTfNone, true };
	Plain("tag 13", timer, TfNoneBytes() + H("01"));
	timer.tf = kTf;
	NotWritten("tag 13 with a split name", timer);

	// A small HEAD by hand: tag 1 text, tag 14, an unknown tag 40, tag 15.
	const std::string schema = "schema=1\nbuilt=2026-12-14\n";
	const Bytes privacy = H("02 00 00 00"), sig = Seq(1, 64);
	uint8_t buf[1024];
	CHeadWriter w;
	w.Begin(buf, sizeof(buf));
	w.Text(HT_SCHEMA, schema.data(), schema.size());
	w.Bin(HT_PRIVACY, privacy.data(), 4);
	w.Bin(40, nullptr, 0);
	w.Bin(HT_SIGNATURE, sig.data(), 64);
	Bytes front = H("01 00 1A 00 00 00");
	front.insert(front.end(), schema.begin(), schema.end());
	front = front + H("0E 00 04 00 00 00 02 00 00 00  28 00 00 00 00 00  0F 00 40 00 00 00");
	const Bytes head = front + sig;
	check(w.Ok() && Bytes(buf, buf + w.Size()) == head, "HEAD bytes");

	CHeadReader r;
	const uint8_t* p;
	size_t n;
	char out[32];
	check(r.Open(head.data(), head.size()), "HEAD opens");
	check(r.Find(HT_PRIVACY, p, n) && n == 4 && p[0] == 2 && r.Find(40, p, n) && n == 0, "HEAD tags");
	check(!r.Find(2, p, n) && p == nullptr && n == 0, "HEAD without a tag");
	check(r.Value(1, "built", out, sizeof(out)) && !strcmp(out, "2026-12-14"), "HEAD value");
	check(r.Value(1, "built", out, 11) && !r.Value(1, "built", out, 10) && out[0] == 0, "HEAD value and its capacity");
	check(!r.Value(1, "buil", out, 32) && !r.Value(1, "", out, 32) && !r.Value(2, "built", out, 32) && !r.Value(1, "built", out, 0), "HEAD without the value");

	for (size_t cut = 0; cut < head.size(); ++cut) {
		const bool whole = cut == 0 || cut == 32 || cut == 42 || cut == 48;
		uint8_t* exact = new uint8_t[cut];
		memcpy(exact, head.data(), cut);
		check(r.Open(exact, cut) == whole, "HEAD truncated");
		delete[] exact;
	}
	check(!HeadOpens(H("01 00 FF FF FF FF")), "HEAD length of 4 GiB");
	check(!HeadOpens(H("01 00 00 00 00 00 02 00 00 00 00 00 01 00 00 00 00 00")), "HEAD with a tag twice");
	check(HeadOpens(H("01 00 FA 3F 00 00 16378*00")) && !HeadOpens(H("01 00 FB 3F 00 00 16379*00")), "HEAD of 16 KiB and one more");
	check(!r.Find(1, p, n), "a failed Open leaves no HEAD");

	std::string v;
	check(HeadValue("a=1\nb=\nc=x=y\n", "c", v) && v == "x=y" && HeadValue("a=1\nb=\n", "b", v) && v == "", "HEAD text");
	check(!HeadValue("a=1\na=2\n", "a", v) && v == "", "HEAD key twice");
	check(!HeadValue("a=1", "a", v) && !HeadValue("a=1\nb\n", "a", v) && !HeadValue("=1\na=1\n", "a", v) && !HeadValue("\na=1\n", "a", v), "HEAD malformed line");
	check(!HeadValue(std::string("a=1\000" "2\n", 6), "a", v) && !HeadValue("a=1\r\n", "a", v), "HEAD value with control bytes");
	check(HeadValue("a=" + std::string(255, 'x') + "\n", "a", v) && v.size() == 255, "HEAD value of 255 bytes");
	check(!HeadValue("a=" + std::string(256, 'x') + "\n", "a", v, 300), "HEAD value of 256 bytes");

	check(TextAccepted(1, "") && TextAccepted(1, "a_9=\n") && TextAccepted(10, "x=1\ny=1\n"), "HEAD writer: good text");
	check(!TextAccepted(1, "A=1\n") && !TextAccepted(1, "a b=1\n") && !TextAccepted(1, "a=1") && !TextAccepted(1, "a\n") &&
		!TextAccepted(1, "a=1\nb=2\na=3\n") && !TextAccepted(1, "a=" + std::string(256, 'x') + "\n"), "HEAD writer: bad text");
	check(TextAccepted(4, "sha256_XR_3DA.exe=00\n") && !TextAccepted(9, "sha256_XR_3DA.exe=00\n"), "HEAD writer: keys of the certificate");
	std::string cert;
	for (int i = 0; i < 16; ++i) cert += std::string(1, (char)('a' + i)) + "=" + std::string(253, 'x') + "\n";
	check(cert.size() == 4096 && TextAccepted(4, cert) && !TextAccepted(4, cert + "z=\n"), "HEAD writer: certificate of 4096 bytes");

	w.Begin(buf, sizeof(buf));
	w.Bin(14, privacy.data(), 4);
	w.Bin(14, privacy.data(), 4);
	check(!w.Ok(), "HEAD writer: tag twice");
	w.Begin(buf, 9);
	w.Bin(14, privacy.data(), 4);
	check(!w.Ok() && w.Size() == 0, "HEAD writer: does not fit");
	std::vector<uint8_t> large(20000);
	w.Begin(large.data(), large.size());
	w.Bin(40, large.data() + 10000, 16379);
	check(!w.Ok(), "HEAD writer: more than 16 KiB");

	const Bytes prologue = Seq(100, 64);
	const SSha256 want = HashOf("srdm1/take", prologue + front + H("64*00"));
	check(Same(TakeDigest(prologue.data(), head.data(), head.size()), want), "take digest zeroes tag 15");
	const Bytes more = head + H("29 00 01 00 00 00 07");
	check(Same(TakeDigest(prologue.data(), more.data(), more.size()), HashOf("srdm1/take", prologue + front + H("64*00 29 00 01 00 00 00 07"))),
		"take digest covers what stands behind tag 15");
	check(Same(TakeDigest(prologue.data(), head.data(), 48), HashOf("srdm1/take", prologue + Bytes(head.begin(), head.begin() + 48))),
		"take digest without tag 15");
	// A tag 15 of another length is no signature: it goes in as it is, and nothing behind the payload is read.
	const struct { const char* name; Bytes tag; } odd[] = {
		{ "take digest, tag 15 of 10 bytes", H("0F 00 0A 00 00 00") + Seq(1, 10) },
		{ "take digest, tag 15 of 63 bytes", H("0F 00 3F 00 00 00") + Seq(1, 63) },
		{ "take digest, tag 15 of 65 bytes", H("0F 00 41 00 00 00") + Seq(1, 65) },
		{ "take digest, empty tag 15", H("0F 00 00 00 00 00") } };
	for (const auto& c : odd) {
		const Bytes h = H("0E 00 04 00 00 00 02 00 00 00") + c.tag;
		check(Same(TakeDigest(prologue.data(), h.data(), h.size()), HashOf("srdm1/take", prologue + h)), c.name);
	}

	for (int i = 0; i < 20000; ++i) {
		Bytes m = head;
		for (uint32_t k = below(4) + 1; k; --k) m[below((uint32_t)m.size())] = (uint8_t)next_u32();
		CHeadReader q;
		if (q.Open(m.data(), m.size())) q.Value(1, "built", out, sizeof(out));
		TakeDigest(prologue.data(), m.data(), m.size());
	}
}

static void TestSealEnd()
{
	SSealPayload s;
	s.index = 0x01020304u;
	s.blocks = 9;
	Fill(s.chain, 10);
	s.t_us = 0x1112131415161718ull;
	for (int i = 0; i < 8; ++i) s.clock[i] = 0x100u + i;
	s.flags = SEF_DROPPED | SEF_KEY_GROUP;
	s.dropped = 0x21222324u;
	Fill(s.next_key, 60);
	s.seq = 0x31323334u;
	s.epoch = 3;
	Fill(s.sig, 130);
	const Bytes seal = H("04 03 02 01  09 00 00 00") + Seq(10, 32) + H("18 17 16 15 14 13 12 11  "
		"00 01 6*00 01 01 6*00 02 01 6*00 03 01 6*00 04 01 6*00 05 01 6*00 06 01 6*00 07 01 6*00  09 00 00 00  24 23 22 21") +
		Seq(60, 64) + H("34 33 32 31  03 00 00 00") + Seq(130, 64);
	check(seal.size() == kSealSize, "SEAL has 256 bytes");
	Plain("SEAL", s, seal, true);

	SEndPayload e;
	e.reason = 8;
	e.seq = 0x01020304u;
	e.t_us = 0x1112131415161718ull;
	e.seals = 5;
	e.dropped = 6;
	e.raw_bytes = 0x2122232425262728ull;
	e.features = 0x81;
	Fill(e.next_take, 40);
	Fill(e.chain, 70);
	Fill(e.index_hash, 110);
	e.epoch = 7;
	Fill(e.sig, 150);
	const Bytes end = H("08 00 00 00  04 03 02 01  18 17 16 15 14 13 12 11  05 00 00 00  06 00 00 00  28 27 26 25 24 23 22 21  "
		"81 7*00") + Seq(40, 16) + Seq(70, 32) + Seq(110, 32) + H("07 00 00 00  00 00 00 00") + Seq(150, 64);
	check(end.size() == kEndSize, "END has 192 bytes");
	Plain("END", e, end, true);
	Refused<SEndPayload>("END reason 0", H("192*00"));
	// END has version 1 for good: a reason of a later version must not make an honest file "altered" (review F2).
	SEndPayload later = SEndPayload();
	check(Decode(H("0A 191*00").data(), kEndSize, later) && later.reason == 10, "END reason 10 is read");
	check(Decode(H("FF 191*00").data(), kEndSize, later) && later.reason == 255, "END reason 255 is read");
	Refused<SEndPayload>("END spare byte 3", H("01 00 00 01 188*00"));
	Refused<SEndPayload>("END spare byte 127", H("01 126*00 01 64*00"));

	const Bytes id = Seq(1, 16);
	check(Same(SealDigest(id.data(), seal.data()), HashOf("srdm1/seal", id + Bytes(seal.begin(), seal.begin() + 192))), "seal digest");
	check(Same(EndDigest(id.data(), end.data()), HashOf("srdm1/end", id + Bytes(end.begin(), end.begin() + 128))), "end digest");
}

// ---------------------------------------------------------------------------------------------
// INDEX
// ---------------------------------------------------------------------------------------------

// Feeds a builder and keeps the input, so that a second builder can get the same.
struct SFeed
{
	struct SStep { bool block; uint8_t type, flags, rec; uint32_t seq, epoch; uint64_t t, offset; Bytes body; bool sealed; };
	std::vector<SStep> steps;
	uint32_t seq = 0, epoch = 0;
	uint64_t offset = 64;

	void Block(uint8_t type, uint64_t t, uint8_t flags = 0)
	{
		steps.push_back({ true, type, flags, 0, seq++, epoch, t, offset, Bytes(), true });
		offset += 100;
	}
	void Raw(uint8_t type, uint64_t t, uint8_t rec, const Bytes& body, bool sealed = true)
	{
		steps.push_back({ false, type, 0, rec, 0, 0, t, 0, body, sealed });
	}
	template <class T> void Evt(uint64_t t, uint8_t rec, const T& v, bool sealed = true)
	{
		uint8_t b[300];
		const size_t n = Encode(v, b, sizeof(b));
		check(n != 0 || rec == EVT_DEATH, "feed: record encodes");
		Raw(0x21, t, rec, Bytes(b, b + n), sealed);
	}
	void F(uint64_t t, bool ready)
	{
		SFrameRec f = {};
		f.qpc = t * 10;
		f.flags = ready ? FRF_LEVEL_READY | FRF_ACTIVE : FRF_ACTIVE;
		uint8_t b[64];
		const SFrameAnchor base = { 5, 6, 7, 8, 9 };
		const size_t n = Encode(f, base, b, sizeof(b));
		Raw(0x10, t, FRAME_F, Bytes(b, b + n));
	}
	static void Play(CIndexBuilder& b, const SStep& s)
	{
		if (s.block) b.Block(s.type, s.flags, s.seq, s.epoch, s.t, s.offset);
		else b.Record(s.type, s.t, s.rec, s.body.data(), s.body.size(), s.sealed);
	}
	Bytes Build(uint64_t frequency = 10000000) const
	{
		CIndexBuilder b;
		b.Frequency(frequency);
		for (const SStep& s : steps) Play(b, s);
		Bytes out(b.Bound());
		const size_t n = b.Finish(out.data(), out.size());
		check(n != 0, "index: finish within Bound");
		out.resize(n);
		return out;
	}
};

static SEvtState State(uint8_t flags, uint32_t level = 0, uint32_t save = 0)
{
	SEvtState s = {};
	s.flags = flags;
	s.tf.split_index = -1;
	s.level = level;
	s.save = save;
	return s;
}
static SEvtTimer TimerEvt(uint8_t kind, uint8_t state, uint64_t rta)
{
	SEvtTimer t = {};
	t.kind = kind;
	t.tf.state = state;
	t.tf.start_reason = 2;
	t.tf.rta_ticks = rta;
	t.tf.split_index = 4;
	t.tf.split_name = 77;
	return t;
}

static std::string Segments(const Bytes& payload)
{
	CIndexView v;
	if (!v.Open(payload.data(), payload.size())) return "does not open";
	std::string out;
	for (uint32_t i = 0; i < v.Segments(); ++i) {
		SIndexSegment s;
		char t[160];
		if (!v.Segment(i, s)) return "bad segment";
		snprintf(t, sizeof(t), "%s%c%u:%llu-%llu/%u/%u", i ? " " : "", "mLvsg"[s.kind], s.epoch, (unsigned long long)s.t0_us,
			(unsigned long long)s.t1_us, s.level, s.save);
		out += t;
	}
	return out;
}
static std::string Marks(const Bytes& payload)
{
	CIndexView v;
	if (!v.Open(payload.data(), payload.size())) return "does not open";
	std::string out;
	for (uint32_t i = 0; i < v.Marks(); ++i) {
		SIndexMark m;
		char t[160];
		if (!v.Mark(i, m)) return "bad mark";
		snprintf(t, sizeof(t), "%s%u@%llu%s/%u/%u", i ? " " : "", m.kind, (unsigned long long)m.t_us, m.flags & MKF_UNSEALED ? "u" : "", m.arg, m.text);
		out += t;
	}
	return out;
}
static void Expect(const char* what, const std::string& got, const char* want)
{
	check(got == want, std::string(what) + ": got \"" + got + "\" want \"" + want + "\"");
}

// New game from the menu, a save, a quick load, a level change. 'old_epoch': the record that begins an epoch is the
// last one of the group before, instead of the first one of the new group.
static SFeed Route(bool old_epoch)
{
	SFeed f;
	const SEvtKernel start = { KERNEL_START, 1, 1 }, stop = { KERNEL_DISCONNECT, 0, 0 };
	const SEvtLevel l1 = { 11 }, l2 = { 12 };
	const SEvtSaveLoad load = { 21 };
	const SEvtQuickLoad quick = { 22 };
	const SEvtSaveWritten written = { 22, 1, 1, 1 };

	f.Block(0x01, 0);
	f.Block(0x02, 0);
	f.Block(0x21, 0, 1);
	f.Evt(0, EVT_STATE, State(STF_MENU | STF_ACTIVE));
	if (old_epoch) f.Evt(900, EVT_KERNEL, start);
	f.Block(0x10, 10);
	f.F(10, false);
	f.Block(0x30, 1000);

	f.epoch = 1;
	f.Block(0x21, old_epoch ? 1000 : 900, 1);
	if (!old_epoch) f.Evt(900, EVT_KERNEL, start);
	f.Evt(1000, EVT_STATE, State(STF_LOADING));
	f.Evt(1100, EVT_SAVE_LOAD, load);
	f.Block(0x30, 2000);
	f.Block(0x30, 3000);			// a blocking load step: a group without any record

	f.Block(0x21, 3500);
	f.Evt(3500, EVT_LEVEL, l1);
	const SEvtSequence on = { true, 31 }, off = { false, 31 };
	f.Evt(3600, EVT_SEQUENCE, on);
	f.Evt(3700, EVT_SEQUENCE, off);
	f.Evt(3800, EVT_SAVE_WRITTEN, written);
	f.Block(0x10, 3400);
	f.F(3400, false);
	f.F(3500, true);
	f.F(3650, true);
	f.Block(0x30, 4000);

	if (old_epoch) { f.Block(0x21, 4100); f.Evt(4100, EVT_QUICKLOAD, quick); f.Block(0x30, 4101); }
	f.epoch = 2;
	f.Block(0x21, 4100, 1);
	if (!old_epoch) f.Evt(4100, EVT_QUICKLOAD, quick);
	f.Evt(4150, EVT_LEVEL, l1);
	f.Evt(4500, EVT_KERNEL, stop);
	if (!old_epoch) { f.Block(0x30, 4501); f.epoch = 3; f.Block(0x21, 4501, 1); }
	if (old_epoch) { f.Block(0x30, 4501); f.epoch = 3; f.Block(0x21, 4501, 1); }
	f.Evt(4600, EVT_KERNEL, start);
	f.Block(0x30, 4601);
	f.epoch = 4;
	f.Block(0x21, 5000, 1);
	f.Evt(5000, EVT_LEVEL, l2);
	f.Block(0x10, 5000);
	f.F(5000, true);
	f.Block(0x30, 6000);
	return f;
}

static void TestIndexGolden()
{
	SFeed f;
	f.Block(0x01, 0);												// seq 0, offset 64
	f.Block(0x02, 0);												// seq 1, offset 164
	f.Block(0x21, 0);												// seq 2
	SEvtState st = State(STF_LEVEL_READY, 5, 6);
	st.features = 2;
	f.Evt(0, EVT_STATE, st);
	f.Evt(16, EVT_TIMER, TimerEvt(TIMER_SPLIT, TFS_RUNNING, 25000007));
	f.Block(0x10, 0);												// seq 3
	f.F(1, true);
	f.Block(0x30, 0x1000);											// seq 4
	f.Block(0x17, 0x1001, 4);										// seq 5, offset 564: not sealed
	const SEvtGap gap = { 3 };
	f.Block(0x21, 0x1002);											// seq 6
	f.Evt(0x2000, EVT_GAP, gap, false);
	const Bytes want = H(
		"01 28 00 00 00  00 20 6*00  A0 25 26 5*00  02 7*00  02 00 00 00  05 00 00 00  01 00 00 00  03 00 00 00  "
		"02 40 00 00 00  "
		"8*00  A4 7*00  00 00 00 00  01 00 00 00  01 00  15 00  04 00 00 00  "
		"01 10 6*00  34 02 6*00  00 00 00 00  05 00 00 00  0A 00  24 00  02 00 00 00  "
		"03 20 00 00 00  02 00 00 00  00 00 00 00  8*00  00 20 6*00  05 00 00 00  06 00 00 00  "
		"04 08 00 00 00  A4 7*00  "
		"05 30 00 00 00  10 7*00  02 00 00 00  04 00 00 00  00 00 00 00  4D 00 00 00  "
		"00 20 6*00  0A 01 00 00  03 00 00 00  00 00 00 00  00 00 00 00");
	const Bytes got = f.Build();
	check(got == want, "INDEX bytes, got " + Hex(got));

	CIndexView v;
	check(v.Open(want.data(), want.size()) && v.Groups() == 2 && v.Segments() == 1 && v.Dicts() == 1 && v.Marks() == 2, "INDEX view");
	SIndexGroup g;
	SIndexSegment s;
	SIndexMark m;
	SIndexSummary u;
	uint64_t offset;
	check(v.Group(1, g) && g.t_us == 0x1001 && g.offset == 0x234 && g.epoch == 0 && g.seq == 5 && g.flags == (IGF_GAP | IGF_UNSEALED) &&
		g.streams == (IGS_ACTOR | IGS_EVT) && g.blocks == 2, "INDEX group");
	check(v.Segment(0, s) && s.kind == SEG_LEVEL && s.t0_us == 0 && s.t1_us == 0x2000 && s.level == 5 && s.save == 6, "INDEX segment");
	check(v.Mark(1, m) && m.t_us == 0x2000 && m.kind == MARK_DROPPED && m.flags == MKF_UNSEALED && m.arg == 3, "INDEX mark");
	check(v.Dict(0, offset) && offset == 0xA4, "INDEX dictionary block");
	check(v.Summary(u) && u.length_us == 0x2000 && u.run_rta_us == 2500000 && u.features == 2 && u.run_state == 2 && u.first_level == 5 &&
		u.key_groups == 1 && u.dropped == 3, "INDEX summary");
	check(!v.Group(2, g) && !v.Segment(1, s) && !v.Mark(2, m) && !v.Dict(1, offset) && !v.Group(kU32, g), "INDEX behind the end");

	for (size_t cut = 0; cut < want.size(); ++cut) {
		uint8_t* exact = new uint8_t[cut];
		memcpy(exact, want.data(), cut);
		const bool whole = cut == 0 || cut == 45 || cut == 114 || cut == 151 || cut == 164;
		check(v.Open(exact, cut) == whole, "INDEX truncated to " + std::to_string(cut));
		delete[] exact;
	}
	struct { const char* name; Bytes in; bool ok; } shape[] = {
		{ "INDEX unknown section", H("63 03 00 00 00 01 02 03 04 00 00 00 00"), true },
		{ "INDEX section twice", H("04 00 00 00 00 04 00 00 00 00"), false },
		{ "INDEX summary of 80 bytes", H("01 50 00 00 00 80*00"), false },
		{ "INDEX empty summary", H("01 00 00 00 00"), false },
		{ "INDEX half an entry", H("04 04 00 00 00 01 00 00 00"), false },
		{ "INDEX section of 4 GiB", H("04 FF FF FF FF 01 00 00 00"), false },
		{ "INDEX offsets that stand still", H("04 10 00 00 00 40 7*00 40 7*00"), false },
		{ "INDEX offsets that fall", H("02 40 00 00 00 8*00 50 7*00 16*00 8*00 40 7*00 16*00"), false },
		{ "INDEX offset 0", H("04 08 00 00 00 8*00"), false } };
	for (auto& c : shape)
		check(v.Open(c.in.data(), c.in.size()) == c.ok && (c.ok || v.Dicts() == 0), c.name);
	const Bytes odd = H("03 60 00 00 00  05 31*00  00 7*00 02 7*00 01 7*00 8*00  00 7*00 8*00 7*00 80 8*00");
	check(v.Open(odd.data(), odd.size()) && v.Segments() == 3 && !v.Segment(0, s) && !v.Segment(1, s) && !v.Segment(2, s),
		"INDEX segments out of range");
	check(!v.Summary(u) && u.length_us == 0, "INDEX without a summary");
}

static void TestIndexSegments()
{
	// The same time line whichever group the first record of an epoch fell into.
	const char* want = "m0:0-900/0/0 L1:900-3500/0/21 v1:3500-3600/11/21 s1:3600-3700/11/21 v1:3700-4100/11/21 "
		"v2:4100-4500/11/22 m3:4500-4600/0/0 L4:4600-5000/0/0 v4:5000-6000/12/0";
	for (int i = 0; i < 2; ++i) {
		const Bytes p = Route(i == 1).Build();
		Expect(i ? "route, record before the new epoch" : "route", Segments(p), want);
		Expect("route marks", Marks(p), "16@1100/0/21 7@3800/0/22 6@4100/0/22 5@5000/0/12");
	}
	// Groups in a load carry the flag, also one without records.
	const Bytes route = Route(false).Build();
	CIndexView v;
	v.Open(route.data(), route.size());
	std::string flags;
	SIndexGroup g;
	for (uint32_t i = 0; v.Group(i, g); ++i) flags += std::to_string(g.flags) + " ";
	Expect("route group flags", flags, "1 5 4 4 1 5 5 ");		// 1 key, 4 loading
	SIndexSummary u = {};
	check(v.Summary(u) && u.first_level == 11 && u.key_groups == 5 && u.length_us == 6000, "route summary");

	{	// All marks, and what follows from the timer facts.
		SFeed f;
		f.Block(0x21, 0);
		const SEvtPause pause = { true, true, true, 0 }, resume = { false, true, true, 0 };
		// The main menu stops the sound first and then the timer: one opening, one mark.
		const SEvtPause sound_off = { true, false, true, 0 }, sound_on = { false, false, true, 0 };
		const SEvtFeature feature = { 5, 0, 0 };
		const SEvtSleepGap sleep = { 2500000 };
		const SEvtTeleport tele = { { 1, 2, 3 } };
		const SEvtVidMode vid = { 1, 1, true, 1, 1, 1, 1 };
		f.Evt(0, EVT_STATE, State(STF_LEVEL_READY, 5));
		f.Evt(1, EVT_TIMER, TimerEvt(TIMER_START, TFS_RUNNING, 0));
		f.Evt(2, EVT_TIMER, TimerEvt(TIMER_SPLIT, TFS_RUNNING, 10));
		f.Evt(3, EVT_TIMER, TimerEvt(TIMER_SKIP, TFS_RUNNING, 20));
		f.Evt(4, EVT_TIMER, TimerEvt(TIMER_UNDO, TFS_RUNNING, 30));
		f.Evt(5, EVT_TIMER, TimerEvt(TIMER_IGT_SETBACK, TFS_RUNNING, 40));
		f.Evt(6, EVT_TIMER, TimerEvt(TIMER_FINISH, TFS_FINISHED, 70000000));
		f.Evt(7, EVT_TIMER, TimerEvt(TIMER_RESET, TFS_ARMED, 0));
		f.Evt(8, EVT_DEATH, SEvtDeath());
		f.Evt(8, EVT_PAUSE, sound_off);
		f.Evt(9, EVT_PAUSE, pause);
		f.Evt(10, EVT_PAUSE, resume);
		f.Evt(10, EVT_PAUSE, sound_on);
		f.Evt(11, EVT_FEATURE, feature);
		f.Evt(12, EVT_FEATURE, feature);
		f.Evt(13, EVT_TELEPORT, tele);
		f.Evt(14, EVT_VIDMODE, vid);
		f.Evt(5000000, EVT_SLEEPGAP, sleep, false);
		f.Raw(0x21, 5000000, 200, H("01 02"));				// unknown type
		f.Raw(0x21, 5000000, EVT_QUICKLOAD, H("00"));		// refused by Decode
		const Bytes p = f.Build();
		Expect("marks", Marks(p), "1@1/2/0 2@2/4/77 11@5/0/0 3@6/0/0 4@7/0/0 8@8/0/0 9@9/0/0 13@11/5/0 14@13/0/0 15@14/0/0 12@5000000u/2/0");
		Expect("a sleep", Segments(p), "v0:0-2500000/5/0 g0:2500000-5000000/0/0");
		v.Open(p.data(), p.size());
		check(v.Summary(u) && u.run_rta_us == 7000000 && u.run_state == TFS_ARMED && u.features == 32, "the run before the reset stays");
		const Bytes q = f.Build(0);
		v.Open(q.data(), q.size());
		check(v.Summary(u) && u.run_rta_us == 0, "no frequency, no time");
	}
	{	// A new run begins at zero, not at the time of the run before it.
		SFeed f;
		f.Block(0x21, 0);
		f.Evt(1, EVT_TIMER, TimerEvt(TIMER_FINISH, TFS_FINISHED, 5000000));
		Bytes p = f.Build();
		check(v.Open(p.data(), p.size()) && v.Summary(u) && u.run_rta_us == 500000, "the time of a finished run");
		f.Evt(2, EVT_TIMER, TimerEvt(TIMER_START, TFS_RUNNING, 0));
		p = f.Build();
		check(v.Open(p.data(), p.size()) && v.Summary(u) && u.run_rta_us == 0, "a new run does not show the time of the last one");
	}
	{	// A run that is not finished goes on to the end of the take, not to the last timer record (playtest w9-newuser-r1, F5).
		const SEvtFeature feature = { 1, 0, 0 };
		SFeed f;
		f.Block(0x21, 0);
		f.Evt(1000000, EVT_TIMER, TimerEvt(TIMER_START, TFS_RUNNING, 0));
		SEvtState st = State(STF_LEVEL_READY, 5);
		st.tf.state = TFS_RUNNING;
		st.tf.rta_ticks = 40000000;							// 4 s at 5 s
		f.Evt(5000000, EVT_STATE, st);
		st.tf.rta_ticks = 50000000;							// 5 s at 8 s: a load, no timer frame has added it yet
		f.Evt(8000000, EVT_STATE, st);
		f.Evt(9500000, EVT_FEATURE, feature);
		f.Evt(20000000, EVT_FEATURE, feature, false);		// not sealed: proves nothing
		Bytes p = f.Build();
		check(v.Open(p.data(), p.size()) && v.Summary(u) && u.run_rta_us == 8500000, "a running run lasts to the end of the sealed records");
		f.Evt(21000000, EVT_TIMER, TimerEvt(TIMER_RESET, TFS_RUNNING, 200000000));
		f.Evt(25000000, EVT_FEATURE, feature);
		p = f.Build();
		check(v.Open(p.data(), p.size()) && v.Summary(u) && u.run_rta_us == 20000000, "a reset ends the run");
		f.Evt(26000000, EVT_TIMER, TimerEvt(TIMER_START, TFS_RUNNING, 0));
		f.Evt(28000000, EVT_TIMER, TimerEvt(TIMER_FINISH, TFS_FINISHED, 20000000));
		f.Evt(29000000, EVT_FEATURE, feature);
		p = f.Build();
		check(v.Open(p.data(), p.size()) && v.Summary(u) && u.run_rta_us == 2000000, "a finished run keeps its time");
	}
	{	// A take that begins inside a run, and a timer that an editor session holds (TFS bit 8).
		const SEvtFeature feature = { 1, 0, 0 };
		SFeed f;
		f.Block(0x21, 0);
		SEvtState st = State(STF_LEVEL_READY, 5);
		st.tf.state = TFS_RUNNING;
		st.tf.rta_ticks = 600000000;						// a minute
		f.Evt(0, EVT_STATE, st);
		f.Evt(2000000, EVT_FEATURE, feature);
		Bytes p = f.Build();
		check(v.Open(p.data(), p.size()) && v.Summary(u) && u.run_rta_us == 62000000, "a take that begins inside a run");
		st.tf.state = TFS_RUNNING | TFS_SUSPENDED;
		st.tf.rta_ticks = 620000000;
		f.Evt(2000000, EVT_STATE, st);
		f.Evt(9000000, EVT_FEATURE, feature);
		p = f.Build();
		check(v.Open(p.data(), p.size()) && v.Summary(u) && u.run_rta_us == 62000000, "a timer that is held does not go on");
	}
	{	// The summary of the browser comes from sealed records only: a forged tail cannot finish a run (review F4).
		SFeed f;
		f.Block(0x21, 0);
		f.Evt(1, EVT_TIMER, TimerEvt(TIMER_FINISH, TFS_FINISHED, 5000000));
		const SEvtFeature feature = { 1, 0, 0 }, tail_feature = { 6, 0, 0 };
		f.Evt(2, EVT_FEATURE, feature);
		f.Block(0x30, 10);
		f.Block(0x21, 10);
		f.Evt(11, EVT_TIMER, TimerEvt(TIMER_FINISH, TFS_FINISHED, 1000000), false);
		SEvtState st = State(STF_LEVEL_READY, 9);
		st.features = 1ull << 7;
		st.tf.state = TFS_RUNNING;
		f.Evt(12, EVT_STATE, st, false);
		f.Evt(13, EVT_FEATURE, tail_feature, false);
		const SEvtLevel lv = { 9 };
		f.Evt(14, EVT_LEVEL, lv, false);
		const Bytes p = f.Build();
		check(v.Open(p.data(), p.size()) && v.Summary(u) && u.run_rta_us == 500000 && u.run_state == TFS_FINISHED &&
			u.features == 2 && u.first_level == 0, "unsealed records leave the summary alone");
		Expect("but their marks are there, flagged", Marks(p), "3@1/0/0 13@2/1/0 3@11u/0/0 13@13u/6/0");
	}
	{	// The first STATE and the first frame at the same time: the STATE, with its level and save, comes first.
		SFeed f;
		f.Block(0x21, 0);
		f.Evt(0, EVT_STATE, State(STF_LEVEL_READY, 5, 6));
		f.Block(0x10, 0);
		f.F(0, true);
		f.Block(0x30, 100);
		Expect("STATE and frame at the same time", Segments(f.Build()), "v0:0-100/5/6");
	}
	{	// A sleep longer than the segment, in a sequence that began during a load.
		SFeed f;
		f.Block(0x21, 0);
		const SEvtSleepGap sleep = { 1000 };
		const SEvtSequence on = { true, 1 }, off = { false, 1 };
		const SEvtLevel level = { 9 };
		f.Evt(0, EVT_STATE, State(STF_LOADING | STF_MENU, 3, 4));
		f.Evt(100, EVT_SEQUENCE, on);
		f.Evt(110, EVT_SEQUENCE, on);
		f.Evt(150, EVT_SLEEPGAP, sleep);
		f.Evt(200, EVT_LEVEL, level);
		f.Evt(300, EVT_SEQUENCE, off);
		f.Evt(310, EVT_SEQUENCE, off);
		f.Block(0x10, 200);
		f.F(200, true);
		f.Block(0x30, 400);
		Expect("sequence over a load", Segments(f.Build()), "L0:0-100/0/4 g0:100-150/0/0 s0:150-300/9/4 v0:300-400/9/4");
	}
	{	// A take that starts in a sequence over a level.
		SFeed f;
		f.Block(0x21, 5);
		const SEvtSequence off = { false, 1 };
		f.Evt(5, EVT_STATE, State(STF_SEQUENCE | STF_LEVEL_READY, 3, 4));
		f.Evt(50, EVT_SEQUENCE, off);
		f.Evt(60, EVT_STATE, State(STF_MENU));				// a later STATE changes no segment
		f.Block(0x30, 100);
		Expect("start in a sequence", Segments(f.Build()), "s0:0-50/3/4 v0:50-100/3/4");
	}
	{	// Two groups whose seal between them is lost, and a lost KERNEL record.
		SFeed f;
		f.Block(0x10, 0);
		f.F(0, false);
		f.epoch = 4;
		f.Block(0x10, 100);
		f.F(150, true);
		f.Block(0x30, 200);
		const Bytes p = f.Build();
		v.Open(p.data(), p.size());
		check(v.Groups() == 2 && v.Group(0, g) && g.epoch == 0 && (g.flags & IGF_UNSEALED) && v.Group(1, g) && g.epoch == 4 && g.flags == 0,
			"another epoch begins a group");
	}
	{	// A load step in a group that no loading segment touches.
		SFeed f;
		f.Block(0x21, 0);
		f.Evt(0, EVT_STATE, State(STF_LEVEL_READY, 5));
		f.Block(0x30, 100);
		f.Block(0x10, 100);
		f.Raw(0x10, 100, FRAME_LOADSTEP, Bytes());
		f.Block(0x30, 200);
		f.Block(0x10, 200);
		f.F(200, true);
		f.Block(0x30, 300);
		const Bytes p = f.Build();
		Expect("a load step: segments", Segments(p), "v0:0-300/5/0");
		check(v.Open(p.data(), p.size()) && v.Groups() == 3 && v.Group(0, g) && g.flags == IGF_KEY && v.Group(1, g) &&
			g.flags == IGF_LOADING && v.Group(2, g) && g.flags == 0, "a load step: flags of the groups");
	}
	{	// Dropped records add up and stop at the largest number.
		SFeed f;
		const SEvtGap three = { 3 }, four = { 4 }, many = { kU32 - 5 };
		f.Block(0x21, 0);
		f.Evt(1, EVT_GAP, three);
		f.Evt(2, EVT_GAP, four);
		Bytes p = f.Build();
		check(v.Open(p.data(), p.size()) && v.Summary(u) && u.dropped == 7, "two gaps add up");
		f.Evt(3, EVT_GAP, many);
		p = f.Build();
		check(v.Open(p.data(), p.size()) && v.Summary(u) && u.dropped == kU32, "gaps do not wrap around");
	}
	{	// 10 hours and half a second at 3 GHz: ticks times a million does not fit into 64 bits.
		SFeed f;
		f.Block(0x21, 0);
		f.Evt(1, EVT_TIMER, TimerEvt(TIMER_SPLIT, TFS_RUNNING, 36000ull * 3000000000ull + 1500000000ull));
		const Bytes p = f.Build(3000000000ull);
		check(v.Open(p.data(), p.size()) && v.Summary(u) && u.run_rta_us == 36000500000ull, "run time of 10 hours at 3 GHz");
	}
	{	// The open group counts as a key group when it holds a STATE.
		SFeed f;
		f.Block(0x21, 0);
		f.Evt(0, EVT_STATE, State(STF_LEVEL_READY, 5));
		Bytes p = f.Build();
		check(v.Open(p.data(), p.size()) && v.Summary(u) && u.key_groups == 1 && v.Group(0, g) && g.flags == (IGF_KEY | IGF_UNSEALED),
			"an open key group");
		f.Block(0x30, 100);
		f.Block(0x21, 100);
		p = f.Build();
		check(v.Open(p.data(), p.size()) && v.Summary(u) && u.key_groups == 1, "an open group that is no key group");
		f.Evt(150, EVT_STATE, State(STF_LEVEL_READY, 5));
		p = f.Build();
		check(v.Open(p.data(), p.size()) && v.Summary(u) && u.key_groups == 2, "a closed and an open key group");
	}
	{
		CIndexBuilder b;
		uint8_t out[100];
		const size_t n = b.Finish(out, sizeof(out));
		check(n == 65 && n <= b.Bound() && v.Open(out, n) && v.Groups() == 0 && v.Segments() == 0 && v.Summary(u), "empty index");
		check(b.Finish(out, 64) == 0 && b.Finish(nullptr, 0) == 0, "index does not fit");
	}
}

// Random but plausible files: the payload depends on the input only.
static void TestIndexRebuild()
{
	for (int round = 0; round < 400; ++round) {
		SFeed f;
		uint64_t t = 0;
		f.Block(0x01, 0);
		const int groups = (int)below(30);
		for (int i = 0; i < groups; ++i) {
			if (!below(5)) ++f.epoch;
			if (!below(3)) f.Block(0x02, t);
			f.Block(0x21, t, below(4) ? 0 : 1);
			if (i == 0) f.Evt(0, EVT_STATE, State((uint8_t)below(64), below(3), below(3)));
			const uint64_t t0 = t;
			for (uint32_t k = below(8); k; --k) {
				t += below(300000);
				const SEvtKernel kernel = { (uint8_t)below(3), 0, 0 };
				const SEvtQuickLoad quick = { 1 + below(9) };
				const SEvtSequence seq = { below(2) != 0, 3 };
				const SEvtSleepGap sleep = { below(900000) };
				const SEvtLevel level = { 1 + below(3) };
				const SEvtGap gap = { below(100) };
				switch (below(8)) {
				case 0: f.Evt(t, EVT_KERNEL, kernel); break;
				case 1: f.Evt(t, EVT_QUICKLOAD, quick); break;
				case 2: case 3: f.Evt(t, EVT_SEQUENCE, seq); break;
				case 4: f.Evt(t, EVT_SLEEPGAP, sleep); break;
				case 5: f.Evt(t, EVT_LEVEL, level); break;
				case 6: f.Evt(t, EVT_GAP, gap); break;
				case 7: f.Evt(t, EVT_TIMER, TimerEvt((uint8_t)below(8), (uint8_t)below(16), next_u32())); break;
				}
			}
			f.Block(0x10, t0);
			for (uint32_t k = below(8); k; --k) f.F(t0 + (t - t0) * (8 - k) / 8, below(2) != 0);
			if (below(12)) f.Block(0x30, t);
		}
		const Bytes once = f.Build();

		// The same file again, with Finish in between (a snapshot) and with the blocks behind the last group.
		CIndexBuilder b;
		b.Block(0x21, 0, 3, 9, 77, 1234);
		b.Reset();
		b.Frequency(10000000);
		Bytes snapshot(1 << 20), again;
		for (const SFeed::SStep& s : f.steps) {
			SFeed::Play(b, s);
			if (!below(10)) {
				const size_t n = b.Finish(snapshot.data(), b.Bound());
				CIndexView v;
				check(n && v.Open(snapshot.data(), n), "snapshot index");
			}
		}
		b.Block(0x32, 0, f.seq, f.epoch, t + 5, f.offset);
		b.Block(0x31, 0, f.seq + 1, f.epoch, t + 5, f.offset + 50);
		again.resize(b.Bound());
		again.resize(b.Finish(again.data(), again.size()));
		check(again == once, "a rebuilt index equals the written one");

		CIndexView v;
		SIndexSummary u = {};
		check(v.Open(once.data(), once.size()) && v.Summary(u), "random index opens");
		uint64_t end = 0;
		for (uint32_t i = 0; i < v.Segments(); ++i) {
			SIndexSegment s;
			check(v.Segment(i, s) && s.t0_us == end && s.t1_us > s.t0_us, "segments without a hole");
			end = s.t1_us;
		}
		check(end == (groups ? u.length_us : 0), "segments reach the end");
	}
}

static void TestIndexHostile()
{
	// More of everything than the lists hold: no growth without end, and the payload still fits into a block.
	CIndexBuilder b;
	const Bytes quick = H("01");
	SFrameRec ready = {};
	ready.flags = FRF_LEVEL_READY;
	uint8_t frame[64];
	const size_t frame_n = Encode(ready, SFrameAnchor(), frame, sizeof(frame));
	uint64_t t = 0;
	for (uint32_t i = 0; i < 300000; ++i) {
		b.Block(0x02, 0, i, 0, ++t, 100 + 3 * i);
		b.Block(0x21, 0, i, 0, ++t, 101 + 3 * i);
		b.Record(0x21, ++t, EVT_QUICKLOAD, quick.data(), 1, true);
		b.Record(0x10, t, FRAME_F, frame, frame_n, true);
		b.Block(0x30, 0, i, 0, ++t, 102 + 3 * i);
	}
	for (uint32_t i = 0; i < 200000; ++i) b.Record(0x21, ++t, EVT_QUICKLOAD, quick.data(), 1, true);
	Bytes out(b.Bound());
	const size_t n = b.Finish(out.data(), out.size());
	CIndexView v;
	check(n && n <= 16u << 20 && v.Open(out.data(), n), "a huge index opens");
	check(v.Groups() == 262144 && v.Dicts() == 262144 && v.Segments() == 65536 && v.Marks() == 65536, "the lists have limits");
	printf("largest index: %u bytes\n", (unsigned)n);

	// Garbage records and times.
	for (int round = 0; round < 300; ++round) {
		CIndexBuilder g;
		g.Frequency(round & 1 ? 1 : ~0ull);
		uint64_t offset = 0;
		for (int i = 0; i < 300; ++i) {
			const uint64_t time = below(4) ? below(100000) : (uint64_t)next_u32() << 32 | next_u32();
			if (below(3) == 0)
				g.Block((uint8_t)below(0x34), (uint8_t)next_u32(), next_u32(), below(4) ? 3 : next_u32(), time, offset += 1 + below(1000));
			else {
				uint8_t body[90];
				for (uint8_t& x : body) x = (uint8_t)(below(3) ? below(3) : next_u32());
				g.Record(below(4) ? 0x21 : 0x10, time, (uint8_t)below(31), body, below(91), below(2) != 0);
			}
		}
		Bytes p(g.Bound());
		const size_t size = g.Finish(p.data(), p.size());
		check(size && v.Open(p.data(), size), "index of a garbage file opens");
		SIndexSegment s;
		for (uint32_t i = 0; i < v.Segments(); ++i) check(v.Segment(i, s), "segment of a garbage file");
	}
	for (int round = 0; round < 20000; ++round) {
		static const Bytes good = Route(false).Build();
		Bytes m = good;
		for (uint32_t k = 1 + below(3); k; --k) m[below((uint32_t)m.size())] = (uint8_t)next_u32();
		m.resize(m.size() - below(3));
		if (!v.Open(m.data(), m.size())) continue;
		SIndexGroup gr; SIndexSegment s; SIndexMark k; SIndexSummary u; uint64_t o;
		for (uint32_t i = 0; i <= v.Groups(); ++i) v.Group(i, gr);
		for (uint32_t i = 0; i <= v.Segments(); ++i) v.Segment(i, s);
		for (uint32_t i = 0; i <= v.Marks(); ++i) v.Mark(i, k);
		for (uint32_t i = 0; i <= v.Dicts(); ++i) v.Dict(i, o);
		v.Summary(u);
	}
}

// A block of F, ACTOR A and DEVICE records written and read back with their bases.
static void TestChainedBases()
{
	std::vector<SFrameRec> frames;
	std::vector<SActorRec> actors;
	SFrameRec f = { 1000000, 0, 500, 0, 0, 0, 10, 3 };
	SActorRec a = {};
	Bytes buf(200000);
	CRecordWriter w;
	w.Begin(buf.data(), buf.size(), 0);
	uint8_t body[128];
	SFrameAnchor run = { 1000000, 500, 10, 0, 3 };
	SActorRec base = {};
	bool ok = w.Put(0, FRAME_ANCHOR, body, Encode(run, body, sizeof(body)));
	for (int i = 0; i < 2000; ++i) {
		f.qpc += below(400000);
		f.flags = next_u32() & 1023;
		f.time_global = i % 500 == 499 ? 0 : f.time_global + below(40);
		f.ftime_delta = next_u32();
		f.measured = next_u32();
		f.frame += 1;
		f.steps = i % 700 == 699 ? 0 : f.steps + below(4);
		size_t n = Encode(f, run, body, sizeof(body));
		ok = ok && n && w.Put(i, FRAME_F, body, n);
		Advance(run, f);
		frames.push_back(f);
		for (int k = 0; k < 8; ++k) a.word[k] = FloatBits((float)(int32_t)(next_u32() >> 8) * 0.001f);
		if (below(2)) a.word[AW_REAL_STATE] = next_u32();
		n = Encode(a, base, body, sizeof(body));
		ok = ok && n && w.Put(i, 100, body, n);
		base = a;
		actors.push_back(a);
	}
	check(ok, "chained: writes");
	CRecordReader r;
	r.Begin(buf.data(), w.Size(), 0);
	uint64_t t;
	uint8_t type;
	const uint8_t* p;
	size_t n, fi = 0, ai = 0;
	run = SFrameAnchor();
	base = SActorRec();
	while (r.Next(t, type, p, n)) {
		if (type == FRAME_ANCHOR) ok = ok && Decode(p, n, run);
		else if (type == FRAME_F) {
			const SFrameRec& g = frames[fi];
			ok = ok && Decode(p, n, run, f) && f.qpc == g.qpc && f.flags == g.flags && f.time_global == g.time_global &&
				f.ftime_delta == g.ftime_delta && f.measured == g.measured && f.frame == g.frame && f.steps == g.steps;
			Advance(run, f);
			++fi;
		}
		else {
			ok = ok && Decode(p, n, base, a) && !memcmp(&a, &actors[ai], sizeof(a));
			base = a;
			++ai;
		}
	}
	check(ok && !r.Bad() && fi == 2000 && ai == 2000, "chained: reads the same");
}

// The character set of E.12, one rule for the recorder and the reader.
static void TestDictNames()
{
	struct { uint8_t kind; const char* s; bool ok; } const list[] = {
		{ DK_VISUAL, "dynamics\\weapons\\wpn_ak74\\wpn_ak74_hud", true },
		{ DK_SECTION, "wpn_ak74", true },
		{ DK_TEXTURE, "ui/ui_icon_equipment.dds", true },
		{ DK_LEVEL, "L01_Escape", true },			// capitals count as small letters
		{ DK_NAME, "w-default 2", true },
		{ DK_MODULE, ".x.y.z", true },
		{ DK_COMMAND, "+trail", true },			// a command of the engine
		{ DK_SECTION, "+trail", false },			// in no other kind
		{ DK_VISUAL, "meshes\\brkbl#14", true },	// a model of the level itself
		{ DK_TEXTURE, "meshes\\brkbl#14", false },
		{ DK_COMMAND, "a#b", false },
		{ DK_MODULE, "a+b", false },
		{ DK_COMMAND, "a..b", false },
		{ DK_COMMAND, "..", false },
		{ DK_VISUAL, "\\server\\x", false },
		{ DK_VISUAL, "/x", false },
		{ DK_VISUAL, "c:\\x", false },
		{ DK_SOUND, "a\tb", false },
		{ DK_SOUND, "a\"b", false },
		{ DK_SOUND, "\xC0\xC1", false },			// cyrillic: not in the set
		{ DK_SOUND, "", false },
		{ DK_FILE, "c:\\x\\..\\\xC0", true },		// a treated text, any bytes
		{ DK_TEXT, "", true },
		{ DK_SAVE, "\xFF", true },
		{ 0, "x", false },
		{ 14, "x", false },
	};
	for (const auto& c : list)
		check(DictNameOk(c.kind, c.s, strlen(c.s)) == c.ok, std::string("name of kind ") + std::to_string(c.kind) + ": " + c.s);
	const std::string name(128, 'a'), text(260, 'a');
	check(DictNameOk(DK_PARTICLE, name.data(), 128), "a name of 128 bytes");
	check(!DictNameOk(DK_PARTICLE, (name + "a").data(), 129), "a name of 129 bytes counts as outside the set");
	check(DictNameOk(DK_TEXT, text.data(), 260) && !DictNameOk(DK_TEXT, (text + "a").data(), 261), "a text of 260 bytes");
	const char zero[2] = { 'a', 0 };
	check(!DictNameOk(DK_NAME, zero, 2), "a zero byte in a name");
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	TestBytes();
	TestFraming();
	TestQuat();
	TestDict();
	TestDictNames();
	TestFrame();
	TestActor();
	TestInput();
	TestEvt();
	TestLedger();
	TestHead();
	TestSealEnd();
	TestChainedBases();
	TestIndexGolden();
	TestIndexSegments();
	TestIndexRebuild();
	TestIndexHostile();
	printf("%d checks, %d failed\n%s\n", g_checks, g_fail, g_fail ? "FAILED" : "all ok");
	return g_fail ? 1 : 0;
}
