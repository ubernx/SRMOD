// Standalone test of srm_demo/format/SrmDeflate.h and of the library srm_zlib (not part of any vcxproj).
// Build the library first, then the test, from Git Bash at the root of the repository:
//
//   "/c/Program Files/Microsoft Visual Studio/2022/Community/MSBuild/Current/Bin/MSBuild.exe" xr_3da/srm_zlib/srm_zlib.vcxproj -p:Configuration=Release -p:Platform=Win32 -v:m -nologo
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_deflate_test /O2 /MD ../srm_demo/format/SrmDeflate.cpp ../../libraries/Release/srm_zlib.lib"
//   intermediate/srm_tests_bin/srm_deflate_test/srm_deflate_test.exe
//
// With /MDd and the Debug library the test also counts the heap allocations of a warmed up compressor.
#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <float.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <vector>
#ifdef _DEBUG
#include <crtdbg.h>
#endif
#include "srm_demo/format/SrmDeflate.h"

typedef std::vector<uint8_t> Bytes;

static int g_fail = 0;

static void check(bool ok, const char* what)
{
	printf("%s: %s\n", ok ? "ok" : "FAIL", what);
	if (!ok) g_fail = 1;
}

static uint32_t g_rng = 0x12345678u;
static uint32_t next_u32()
{
	g_rng ^= g_rng << 13;
	g_rng ^= g_rng >> 17;
	g_rng ^= g_rng << 5;
	return g_rng;
}
static uint32_t below(uint32_t n) { return next_u32() % n; }

// A buffer whose last byte is the last byte of a page, with a page without access behind it: one byte read or
// written past the end stops the test. Guard bytes in front of the data show a write before it.
class CFenced
{
public:
	explicit CFenced(size_t max)
	{
		m_pages = (max + kFront + 4095) & ~size_t(4095);
		m_base = (uint8_t*)VirtualAlloc(0, m_pages + 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
		DWORD old;
		if (!m_base || !VirtualProtect(m_base + m_pages, 4096, PAGE_NOACCESS, &old)) {
			printf("FAIL: no memory for the fenced buffer\n");
			ExitProcess(1);
		}
	}
	~CFenced() { VirtualFree(m_base, 0, MEM_RELEASE); }
	uint8_t* Place(size_t size)
	{
		m_data = m_base + m_pages - size;
		memset(m_data - kFront, 0xA5, kFront);
		return m_data;
	}
	bool FrontIntact() const
	{
		for (size_t i = 1; i <= kFront; ++i)
			if (*(m_data - i) != 0xA5) return false;
		return true;
	}

private:
	enum { kFront = 64 };
	CFenced(const CFenced&);
	CFenced& operator=(const CFenced&);
	uint8_t* m_base;
	uint8_t* m_data;
	size_t m_pages;
};

// ---------------------------------------------------------------------------------------------------------
// A second, slow inflater written from RFC 1951. It decides what the right answer for a damaged stream is:
// a flipped bit may well give another valid stream.

class CReferenceInflate
{
public:
	// True only for a complete stream that uses every input byte and gives exactly want bytes.
	bool Run(const Bytes& in, size_t want, Bytes& out)
	{
		m_in = &in; m_pos = 0; m_bit = 0; m_bits = 0; m_ok = true; m_want = want; m_out = &out;
		out.clear();
		bool last = false;
		while (m_ok && !last) {
			last = Bits(1) != 0;
			switch (Bits(2)) {
			case 0: Stored(); break;
			case 1: Fixed(); break;
			case 2: Dynamic(); break;
			default: m_ok = false;
			}
		}
		return m_ok && m_pos == in.size() && out.size() == want;
	}

private:
	struct SCode { uint16_t count[16]; uint16_t symbol[288]; };

	unsigned Bits(int n)
	{
		while (m_bits < n) {
			if (m_pos == m_in->size()) { m_ok = false; return 0; }
			m_bit |= uint32_t((*m_in)[m_pos++]) << m_bits;
			m_bits += 8;
		}
		const unsigned v = m_bit & ((1u << n) - 1);
		m_bit >>= n;
		m_bits -= n;
		return v;
	}
	void Put(uint8_t b)
	{
		if (m_out->size() == m_want) m_ok = false;
		else m_out->push_back(b);
	}
	// Returns the unused part of the code space: negative is over-subscribed, 0 complete.
	static int Build(SCode& c, const uint8_t* len, int n)
	{
		memset(&c, 0, sizeof(c));
		for (int i = 0; i < n; ++i) ++c.count[len[i]];
		int left = 1;
		for (int l = 1; l < 16; ++l) {
			left = left * 2 - c.count[l];
			if (left < 0) return left;
		}
		uint16_t offset[16];
		offset[1] = 0;
		for (int l = 1; l < 15; ++l) offset[l + 1] = uint16_t(offset[l] + c.count[l]);
		for (int i = 0; i < n; ++i)
			if (len[i]) c.symbol[offset[len[i]]++] = uint16_t(i);
		return c.count[0] == n ? 0 : left;
	}
	int Symbol(const SCode& c)
	{
		int code = 0, first = 0, index = 0;
		for (int l = 1; l < 16 && m_ok; ++l) {
			code |= int(Bits(1));
			const int count = c.count[l];
			if (code - count < first) return c.symbol[index + (code - first)];
			index += count;
			first = (first + count) << 1;
			code <<= 1;
		}
		m_ok = false;
		return 0;
	}
	void Stored()
	{
		m_bit = 0; m_bits = 0;
		const unsigned len = Bits(16), inverse = Bits(16);
		if (!m_ok || len != (inverse ^ 0xFFFFu)) { m_ok = false; return; }
		for (unsigned i = 0; i < len && m_ok; ++i) {
			const uint8_t b = uint8_t(Bits(8));
			if (m_ok) Put(b);
		}
	}
	void Fixed()
	{
		uint8_t len[288], dist[30];
		for (int i = 0; i < 288; ++i) len[i] = uint8_t(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
		memset(dist, 5, sizeof(dist));
		SCode l, d;
		Build(l, len, 288);
		Build(d, dist, 30);
		Codes(l, d);
	}
	void Dynamic()
	{
		static const uint8_t order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
		const int nlen = int(Bits(5)) + 257, ndist = int(Bits(5)) + 1, ncode = int(Bits(4)) + 4;
		if (!m_ok || nlen > 286 || ndist > 30) { m_ok = false; return; }
		uint8_t len[320];
		memset(len, 0, sizeof(len));
		for (int i = 0; i < ncode; ++i) len[order[i]] = uint8_t(Bits(3));
		SCode l, d;
		if (!m_ok || Build(l, len, 19) != 0 || l.count[0] == 19) { m_ok = false; return; }
		int i = 0;
		while (i < nlen + ndist && m_ok) {
			const int s = Symbol(l);
			if (!m_ok) return;
			if (s < 16) { len[i++] = uint8_t(s); continue; }
			uint8_t value = 0;
			int repeat;
			if (s == 16) {
				if (!i) { m_ok = false; return; }
				value = len[i - 1];
				repeat = 3 + int(Bits(2));
			}
			else repeat = s == 17 ? 3 + int(Bits(3)) : 11 + int(Bits(7));
			if (i + repeat > nlen + ndist) { m_ok = false; return; }
			while (repeat--) len[i++] = value;
		}
		if (!m_ok || !len[256]) { m_ok = false; return; }
		// An incomplete code is allowed only when it is a single code of one bit.
		int left = Build(l, len, nlen);
		if (left < 0 || (left > 0 && nlen != l.count[0] + l.count[1])) { m_ok = false; return; }
		left = Build(d, len + nlen, ndist);
		if (left < 0 || (left > 0 && ndist != d.count[0] + d.count[1])) { m_ok = false; return; }
		Codes(l, d);
	}
	void Codes(const SCode& l, const SCode& d)
	{
		static const uint16_t lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59,
			67, 83, 99, 115, 131, 163, 195, 227, 258 };
		static const uint8_t lextra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4,
			5, 5, 5, 5, 0 };
		static const uint16_t dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513,
			769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
		while (m_ok) {
			int s = Symbol(l);
			if (!m_ok || s == 256) return;
			if (s < 256) { Put(uint8_t(s)); continue; }
			s -= 257;
			if (s >= 29) { m_ok = false; return; }
			unsigned length = lbase[s] + Bits(lextra[s]);
			s = Symbol(d);
			if (!m_ok || s >= 30) { m_ok = false; return; }
			const unsigned distance = dbase[s] + Bits(s < 4 ? 0 : s / 2 - 1);
			if (!m_ok || distance > m_out->size()) { m_ok = false; return; }
			while (length-- && m_ok) Put((*m_out)[m_out->size() - distance]);
		}
	}

	const Bytes* m_in;
	Bytes* m_out;
	size_t m_pos, m_want;
	uint32_t m_bit;
	int m_bits;
	bool m_ok;
};

// ---------------------------------------------------------------------------------------------------------
// Data

static Bytes make_random(size_t n)
{
	Bytes b(n);
	for (size_t i = 0; i < n; ++i) b[i] = uint8_t(next_u32() >> 11);
	return b;
}

static Bytes make_constant(size_t n) { return Bytes(n, 0x5A); }

static Bytes make_text(size_t n)
{
	static const char* const words[] = { "stalker", "l01_escape", "wpn_ak74", "actor", "save", "0", "1", "false",
		"true", "cam_inert", "zone", "bolt", "g_game_difficulty", "gd_master", "timer", "split" };
	Bytes b;
	b.reserve(n + 32);
	while (b.size() < n) {
		const char* w = words[below(16)];
		b.insert(b.end(), w, w + strlen(w));
		b.push_back(uint8_t(below(9) ? ' ' : '\n'));
	}
	b.resize(n);
	return b;
}

// No three bytes ever repeat within reach: a counter run through a byte-wise mix gives near random bytes
// with every value equally frequent, which is the worst case for the coder.
static Bytes make_incompressible(size_t n)
{
	Bytes b(n);
	uint8_t deck[256];
	for (int i = 0; i < 256; ++i) deck[i] = uint8_t(i);
	for (size_t i = 0; i < n; ++i) {
		const uint32_t k = uint32_t(i & 255);
		if (!k)
			for (uint32_t j = 255; j; --j) {
				const uint32_t o = below(j + 1);
				const uint8_t t = deck[j]; deck[j] = deck[o]; deck[o] = t;
			}
		b[i] = deck[k];
	}
	return b;
}

static void put_varint(Bytes& b, uint32_t v)
{
	while (v >= 0x80) { b.push_back(uint8_t(v | 0x80)); v >>= 7; }
	b.push_back(uint8_t(v));
}

// What a WORLD delta block looks like: a record head, a time step near 16 ms, then for the same two dozen objects
// the id, a mask and small differences that change little from one sample to the next.
static Bytes make_deltas(size_t n)
{
	struct SObject { uint32_t id; uint8_t mask; uint32_t speed[6]; } objects[24];
	for (int i = 0; i < 24; ++i) {
		objects[i].id = (i ? objects[i - 1].id : 0) + 1 + below(40);
		objects[i].mask = uint8_t(below(4) ? 0x07 : 0x3F);
		for (int k = 0; k < 6; ++k) objects[i].speed[k] = below(3) ? below(40) : below(2000);
	}
	Bytes b;
	b.reserve(n + 64);
	while (b.size() < n) {
		b.push_back(0x21);
		put_varint(b, 16400 + below(500));
		for (int i = 0; i < 24; ++i) {
			SObject& o = objects[i];
			if (!below(8)) continue;		// stands still
			put_varint(b, o.id);
			b.push_back(o.mask);
			for (int k = 0; o.mask >> k; ++k) {
				if (!below(50)) o.speed[k] = below(2000);
				put_varint(b, o.speed[k] + below(4));
			}
		}
	}
	b.resize(n);
	return b;
}

// Many matches of random length at random far distances: the input that made the pending buffer of zlib before
// 1.2.12 run into its distance table (CVE-2018-25032). The lengths must reach 258: with short matches only, the test
// would not notice a deflater with memory level 1.
static Bytes make_far_matches(size_t n)
{
	Bytes b = make_random(32768);
	while (b.size() < n) {
		const size_t from = b.size() - (16385 + below(16000));
		for (uint32_t i = 0, length = 4 + below(255); i < length; ++i) b.push_back(b[from + i]);
	}
	b.resize(n);
	return b;
}

// ---------------------------------------------------------------------------------------------------------

static bool round_trip(srmd::CDeflater& d, srmd::CInflater& f, const Bytes& raw, size_t& packed)
{
	const size_t bound = d.Bound(raw.size());
	CFenced in(raw.size()), out(bound), back(raw.size());
	uint8_t* src = in.Place(raw.size());
	if (!raw.empty()) memcpy(src, &raw[0], raw.size());
	uint8_t* dst = out.Place(bound);
	packed = 0;
	if (!d.Compress(src, raw.size(), dst, bound, packed) || !packed || packed > bound || !out.FrontIntact())
		return false;
	const Bytes stream(dst, dst + packed);
	CFenced coded(packed);
	uint8_t* p = coded.Place(packed);
	memcpy(p, &stream[0], packed);
	uint8_t* r = back.Place(raw.size());
	if (!f.Decompress(p, packed, r, raw.size()) || !back.FrontIntact()) return false;
	if (!raw.empty() && memcmp(r, &raw[0], raw.size())) return false;
	// The independent decoder agrees, so the stream is plain RFC 1951.
	if (raw.size() <= 65536) {
		Bytes other;
		if (!CReferenceInflate().Run(stream, raw.size(), other) || other != raw) return false;
	}
	// Exactly enough room works, one byte less is refused and does not write past the end.
	size_t again = 0;
	uint8_t* tight = out.Place(packed);
	if (!d.Compress(src, raw.size(), tight, packed, again) || again != packed || memcmp(tight, &stream[0], packed))
		return false;
	again = 1234;
	tight = out.Place(packed - 1);
	if (d.Compress(src, raw.size(), tight, packed - 1, again) || again || !out.FrontIntact()) return false;
	return true;
}

static void test_round_trips()
{
	typedef Bytes (*Maker)(size_t);
	static const struct { const char* name; Maker make; } kinds[] = {
		{ "random", make_random }, { "constant", make_constant }, { "text", make_text },
		{ "incompressible", make_incompressible }, { "deltas", make_deltas },
	};
	static const size_t sizes[] = { 0, 1, 63, 64, 65535, 65536, 4u << 20 };
	for (int level = 1; level <= 6; level += 5) {
		srmd::CDeflater d;
		srmd::CInflater f;
		check(d.Init(level), "Init");
		for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); ++k)
			for (size_t s = 0; s < sizeof(sizes) / sizeof(sizes[0]); ++s) {
				size_t packed;
				const bool ok = round_trip(d, f, kinds[k].make(sizes[s]), packed);
				char what[128];
				sprintf(what, "round trip level %d %s %u -> %u", level, kinds[k].name, unsigned(sizes[s]), unsigned(packed));
				check(ok, what);
			}
		size_t packed;
		bool ok = true;
		for (int i = 0; i < 20; ++i) ok = round_trip(d, f, make_far_matches(1u << 20), packed) && ok;
		check(ok, "round trip of many far matches (CVE-2018-25032 input), 20 x 1 MiB");
	}
}

static void test_interface()
{
	uint8_t raw[100], out[256], back[100];
	memset(raw, 7, sizeof(raw));
	size_t written = 99;
	srmd::CDeflater d;
	check(!d.Compress(raw, sizeof(raw), out, sizeof(out), written) && !written, "Compress before Init is refused");
	check(!d.Init(0) && !d.Init(10) && !d.Init(-1), "levels outside 1 to 9 are refused");
	check(d.Init(6) && d.Init(1) && d.Init(6), "Init can be called again");
	check(!d.Compress(raw, sizeof(raw), 0, 0, written) && !written, "no output buffer is refused");
	check(!d.Compress(0, sizeof(raw), out, sizeof(out), written) && !written, "no input buffer is refused");
	check(d.Compress(0, 0, out, sizeof(out), written) && written == 2, "an empty input needs no pointer");
	srmd::CInflater f;
	check(f.Decompress(out, written, 0, 0), "an empty output needs no pointer");
	check(!f.Decompress(0, 0, 0, 0), "an empty stream is refused");
	{
		uint8_t padded[64] = {};
		memcpy(padded, out, written);
		check(f.DecompressPadded(padded, sizeof(padded), 0, 0) && f.DecompressPadded(padded, written, 0, 0) && !f.Decompress(padded, sizeof(padded), 0, 0),
			"zeros behind the stream are taken by DecompressPadded only");
		padded[sizeof(padded) - 1] = 1;
		check(!f.DecompressPadded(padded, sizeof(padded), 0, 0) && !f.DecompressPadded(padded, written - 1, 0, 0), "another byte there, or a cut stream, is refused");
	}
	check(!f.Decompress(0, 5, back, sizeof(back)), "a missing input buffer is refused");
	check(!f.Decompress(out, written, 0, 5), "a missing output buffer is refused");
	check(d.Bound(SIZE_MAX) == SIZE_MAX && d.Bound(SIZE_MAX / 2 + 1) == SIZE_MAX, "Bound does not wrap around");
	check(!d.Compress(raw, SIZE_MAX / 2 + 1, out, sizeof(out), written) && !written, "a size above the limit is refused");
	// Headers of the zlib and gzip wrappers must not be taken for a block.
	static const uint8_t gzip[] = { 0x1F, 0x8B, 8, 0, 0, 0, 0, 0, 0, 3, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	static const uint8_t zlib[] = { 0x78, 0x9C, 3, 0, 0, 0, 0, 1 };
	check(!f.Decompress(gzip, sizeof(gzip), 0, 0), "a gzip wrapper is refused");
	check(!f.Decompress(zlib, sizeof(zlib), 0, 0), "a zlib wrapper is refused");

	check(srmd::Crc32(0, "123456789", 9) == 0xCBF43926u, "CRC-32 check value");
	check(srmd::Crc32(srmd::Crc32(0, "1234", 4), "56789", 5) == 0xCBF43926u, "CRC-32 in two parts");
	check(srmd::Crc32(0xCBF43926u, 0, 0) == 0xCBF43926u, "CRC-32 of nothing keeps the value");
}

static void test_mutations()
{
	enum { kCount = 20000, kMax = 9000 };
	srmd::CDeflater d1, d6;
	d1.Init(1);
	d6.Init(6);
	srmd::CInflater f;
	CReferenceInflate reference;
	CFenced in(kMax * 2), out(kMax * 2);
	int wrong = 0, guard = 0, differ = 0, accepted = 0, by_kind[5] = { 0, 0, 0, 0, 0 };
	for (int i = 0; i < kCount; ++i) {
		const size_t n = below(8) ? below(400) : below(8000);
		Bytes raw;
		switch (below(4)) {
		case 0: raw = make_random(n); break;
		case 1: raw = make_constant(n); break;
		case 2: raw = make_text(n); break;
		default: raw = make_deltas(n); break;
		}
		srmd::CDeflater& d = below(2) ? d1 : d6;
		Bytes s(d.Bound(n));
		size_t packed = 0;
		if (!d.Compress(n ? &raw[0] : 0, n, &s[0], s.size(), packed)) { ++wrong; continue; }
		s.resize(packed);

		size_t want = n;
		const int kind = int(below(5));
		switch (kind) {
		case 0:
			for (uint32_t flips = 1 + below(3); flips; --flips) s[below(uint32_t(s.size()))] ^= uint8_t(1u << below(8));
			break;
		case 1:
			s.resize(below(uint32_t(s.size())));
			break;
		case 2:
			for (uint32_t more = 1 + below(20); more; --more) s.push_back(uint8_t(below(3) ? next_u32() >> 7 : 0));
			break;
		case 3:
			want = below(2) ? n + 1 + below(300) : (n ? below(uint32_t(n)) : 1);
			break;
		default: {
			// Bytes overwritten near the front, where the code tables are.
			const uint32_t reach = uint32_t(s.size() < 60 ? s.size() : 60);
			for (uint32_t bytes = 1 + below(4); bytes; --bytes) s[below(reach)] = uint8_t(next_u32() >> 5);
		}
		}
		Bytes expected;
		const bool valid = reference.Run(s, want, expected);
		uint8_t* src = in.Place(s.size());
		if (!s.empty()) memcpy(src, &s[0], s.size());
		uint8_t* dst = out.Place(want);
		const bool got = f.Decompress(src, s.size(), dst, want);
		if (got != valid || ((kind == 1 || kind == 2 || kind == 3) && got)) ++wrong;
		if (got && want && memcmp(dst, &expected[0], want)) ++differ;
		if (!out.FrontIntact()) ++guard;
		if (got) { ++accepted; ++by_kind[kind]; }
	}
	printf("%d mutated streams: %d still valid (bit flips %d, bytes %d)\n", int(kCount), accepted, by_kind[0], by_kind[4]);
	check(!wrong, "every return value is the one of the reference inflater");
	check(!differ, "accepted streams give the bytes of the reference inflater");
	check(!guard, "no write in front of the output (behind it the page has no access)");

	// The object still works after all these failures.
	const Bytes raw = make_text(5000);
	size_t packed;
	check(round_trip(d6, f, raw, packed), "round trip after the damaged streams");
}

#ifdef _DEBUG
static long g_allocations = 0;
static int __cdecl count_allocations(int type, void*, size_t, int, long, const unsigned char*, int)
{
	if (type != _HOOK_FREE) ++g_allocations;
	return 1;
}

static void test_allocations()
{
	srmd::CDeflater d;
	srmd::CInflater f;
	const Bytes raw = make_deltas(200000);
	Bytes s(300000), back(raw.size());
	size_t packed = 0;
	_CrtSetAllocHook(count_allocations);
	d.Init(6);
	bool ok = d.Compress(&raw[0], raw.size(), &s[0], s.size(), packed) && f.Decompress(&s[0], packed, &back[0], back.size());
	const long first = g_allocations;
	for (int i = 0; i < 50; ++i)
		ok = ok && d.Compress(&raw[0], raw.size(), &s[0], s.size(), packed) && f.Decompress(&s[0], packed, &back[0], back.size());
	const long later = g_allocations - first;
	_CrtSetAllocHook(0);
	printf("allocations: %ld for the first block, %ld for 50 more\n", first, later);
	check(ok && first > 0 && !later, "no allocation per block");
}
#endif

static void measure_speed()
{
	const Bytes raw = make_deltas(16u << 20);
	LARGE_INTEGER hz, a, b;
	QueryPerformanceFrequency(&hz);
	// Blocks of 64 KiB as the writer makes them. Best of three runs.
	enum { kBlock = 65536 };
	for (int level = 6; level >= 1; level -= 5) {
		srmd::CDeflater d;
		srmd::CInflater f;
		d.Init(level);
		const size_t room = d.Bound(kBlock);
		Bytes s((raw.size() / kBlock) * room), back(kBlock);
		std::vector<size_t> sizes(raw.size() / kBlock);
		int64_t pack = INT64_MAX, unpack = INT64_MAX;
		size_t total = 0;
		bool ok = true;
		for (int run = 0; run < 3; ++run) {
			total = 0;
			QueryPerformanceCounter(&a);
			for (size_t i = 0; i < sizes.size(); ++i) {
				ok = d.Compress(&raw[i * kBlock], kBlock, &s[i * room], room, sizes[i]) && ok;
				total += sizes[i];
			}
			QueryPerformanceCounter(&b);
			if (b.QuadPart - a.QuadPart < pack) pack = b.QuadPart - a.QuadPart;
			QueryPerformanceCounter(&a);
			for (size_t i = 0; i < sizes.size(); ++i) ok = f.Decompress(&s[i * room], sizes[i], &back[0], kBlock) && ok;
			QueryPerformanceCounter(&b);
			if (b.QuadPart - a.QuadPart < unpack) unpack = b.QuadPart - a.QuadPart;
		}
		check(ok, "speed run");
		const int64_t tenths = int64_t(raw.size()) * 10 * hz.QuadPart / 1000000;
		printf("level %d: deflate %d.%d MB/s, inflate %d.%d MB/s, size %u%%\n", level,
			int(tenths / pack / 10), int(tenths / pack % 10), int(tenths / unpack / 10), int(tenths / unpack % 10),
			unsigned(uint64_t(total) * 100 / raw.size()));
	}
}

int main()
{
#ifdef SRM_TEST_X87_24
	unsigned int control;
	__control87_2(_PC_24, _MCW_PC, &control, 0);
#endif
	test_interface();
	test_round_trips();
	test_mutations();
#ifdef _DEBUG
	test_allocations();
#endif
	measure_speed();
	printf(g_fail ? "FAILED\n" : "all passed\n");
	return g_fail;
}
