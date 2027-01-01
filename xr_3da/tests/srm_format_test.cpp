// Standalone test of srm_demo/format/SrmContainer.h (not part of any vcxproj). From Git Bash at the root of the
// repository; srm_zlib.lib comes from xr_3da/srm_zlib/srm_zlib.vcxproj (see srm_deflate_test.cpp):
//
//   F="../srm_demo/format/SrmContainer.cpp ../srm_demo/format/SrmDeflate.cpp ../srm_demo/crypto/SrmSha256.cpp ../srm_demo/crypto/SrmCryptoCng.cpp ../srm_demo/crypto/SrmSeal.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_format_test /O2 /MD $F ../../libraries/Release/srm_zlib.lib"
//   intermediate/srm_tests_bin/srm_format_test/srm_format_test.exe
//
// With /MDd and the Debug library the test also watches the size of every heap allocation of the scanner.
#include <float.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#ifdef _DEBUG
#include <crtdbg.h>
#endif
#include "srm_demo/format/SrmContainer.h"

using namespace srmd;
typedef std::vector<uint8_t> Bytes;

static int g_fail = 0;

static void check(bool ok, const char* what)
{
	printf("%s: %s\n", ok ? "ok" : "FAIL", what);
	if (!ok) g_fail = 1;
}

static uint32_t g_rng = 0x9E3779B9u;
static uint32_t next_u32()
{
	g_rng ^= g_rng << 13;
	g_rng ^= g_rng >> 17;
	g_rng ^= g_rng << 5;
	return g_rng;
}
static uint32_t below(uint32_t n) { return next_u32() % n; }

static bool same(const SSha256& a, const SSha256& b) { return memcmp(a.b, b.b, 32) == 0; }
static bool all_zero(const void* p, size_t n)
{
	for (size_t i = 0; i < n; ++i) if (static_cast<const uint8_t*>(p)[i]) return false;
	return true;
}
static Bytes from_hex(const char* s)
{
	Bytes out;
	for (; s[0] && s[1]; s += 2) {
		unsigned v = 0;
		for (int i = 0; i < 2; ++i) v = v * 16 + unsigned(s[i] <= '9' ? s[i] - '0' : s[i] - 'a' + 10);
		out.push_back(uint8_t(v));
	}
	return out;
}
static void set32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i)); }

// ---------------------------------------------------------------------------------------------
// Files in memory
// ---------------------------------------------------------------------------------------------

struct SMemSink : ISrmByteSink
{
	Bytes data;
	size_t limit;	// the disk is full behind it
	SMemSink() : limit(SIZE_MAX) {}
	bool Write(const void* p, size_t n) override
	{
		if (!n || !p) check(false, "an empty write");
		const size_t room = limit - data.size();
		const uint8_t* b = static_cast<const uint8_t*>(p);
		data.insert(data.end(), b, b + (n < room ? n : room));
		return n <= room;
	}
	uint64_t Tell() const override { return data.size(); }
};

struct SMemSource : ISrmByteSource
{
	const Bytes& data;
	uint64_t gap;			// nothing lies between the prologue and what follows it
	size_t biggest;			// longest single read
	uint64_t total;
	uint32_t reads;
	bool outside;			// somebody read behind the end
	int fail_after;			// reads until the disk fails, -1: never
	explicit SMemSource(const Bytes& d) : data(d), gap(0), biggest(0), total(0), reads(0), outside(false), fail_after(-1) {}
	bool ReadAt(uint64_t offset, void* p, size_t n) override
	{
		if (!fail_after) return false;
		if (fail_after > 0) --fail_after;
		if (n > biggest) biggest = n;
		total += n;
		++reads;
		const uint64_t at = offset < 64 ? offset : offset - gap;
		if (at > data.size() || n > data.size() - at) {
			outside = true;
			return false;
		}
		memcpy(p, &data[size_t(at)], n);
		return true;
	}
	uint64_t Size() const override { return gap + data.size(); }
private:
	SMemSource& operator=(const SMemSource&);
};

static SPrologue some_prologue()
{
	SPrologue p;
	for (int i = 0; i < 16; ++i) {
		p.take_id[i] = uint8_t(i);
		p.process_id[i] = uint8_t(0xA0 + i);
	}
	p.ordinal = 7;
	return p;
}

static Bytes pattern(size_t n, uint32_t variety)
{
	Bytes b(n);
	for (size_t i = 0; i < n; ++i) b[i] = uint8_t(below(variety));
	return b;
}

// Makes the CRC of a block fit its changed bytes.
static void fix_crc(Bytes& f, size_t block, size_t stored)
{
	set32(&f[block + 36], BlockCrc(&f[block], stored ? &f[block + 40] : 0, stored));
}

// Appends one block with any header at all and a CRC that fits.
static size_t append_block(Bytes& f, uint8_t type, uint8_t codec, uint32_t stored_field, uint32_t raw_field, const Bytes& stored)
{
	SBlockHeader h = {};
	h.type = type;
	h.version = 1;
	h.codec = codec;
	h.stored = stored_field;
	h.raw = raw_field;
	uint8_t e[40];
	EncodeBlockHeader(h, e);
	const size_t at = f.size();
	f.insert(f.end(), e, e + 40);
	f.insert(f.end(), stored.begin(), stored.end());
	fix_crc(f, at, stored.size());
	return at;
}

static Bytes only_prologue()
{
	Bytes f(64);
	EncodePrologue(some_prologue(), &f[0]);
	return f;
}

// What a scan gives: "B" block, "b" block behind damage, "D" damage, "I" read error, "E" end; "-" for no demo.
static std::string scan(ISrmByteSource& in, std::vector<SBlockRef>& refs)
{
	CBlockScanner s;
	SPrologue p;
	refs.clear();
	if (!s.Open(in, p)) return "-";
	std::string out;
	for (;;) {
		SBlockRef r;
		const EScan e = s.Next(r);
		refs.push_back(r);
		if (e == SCAN_BLOCK) out += r.chained ? 'B' : 'b';
		else if (e == SCAN_DAMAGED_SKIPPED) out += 'D';
		else return out + (e == SCAN_IO_ERROR ? 'I' : 'E');
	}
}
static std::string scan(const Bytes& f, std::vector<SBlockRef>& refs)
{
	SMemSource in(f);
	const std::string s = scan(in, refs);
	if (in.outside) check(false, "a read outside the file");
	return s;
}
static std::string scan(const Bytes& f)
{
	std::vector<SBlockRef> refs;
	return scan(f, refs);
}

// ---------------------------------------------------------------------------------------------
// Layout, against bytes and hashes made by a Python script (struct, zlib, hashlib) from the tables of the spec
// ---------------------------------------------------------------------------------------------

static void test_layout()
{
	uint8_t e[64];
	EncodePrologue(some_prologue(), e);
	const Bytes prologue = from_hex("5352444d0d0a1a0a0100400000000000000102030405060708090a0b0c0d0e0f"
		"a0a1a2a3a4a5a6a7a8a9aaabacadaeaf070000000000000000000000e5314223");
	check(memcmp(e, &prologue[0], 64) == 0, "prologue bytes");
	SPrologue p = {};
	const SPrologue want = some_prologue();
	check(DecodePrologue(e, p) && memcmp(&p, &want, sizeof(p)) == 0, "prologue round trip");

	SMemSink sink;
	CDeflater z;
	z.Init(6);
	CBlockWriter w(sink, z);
	Bytes odd(70);
	for (size_t i = 0; i < odd.size(); ++i) odd[i] = uint8_t(i);
	bool ok = w.Begin(some_prologue());
	ok = w.Put(BT_HEAD, 1, 0, 0, 0, 0, "head payload", 12, true) && ok;
	const SSha256 head0 = w.Chain().Head();
	ok = w.Put(BT_EVT, 1, BF_KEY | BF_EPOCH_FIRST | BF_CONT, 3, 0x123456789ull, 0, 0, 0, true) && ok;
	const size_t third = sink.data.size();
	ok = w.Put(0x33, 9, 0x80, 0x01020304, 0x1122334455667788ull, 5, &odd[0], odd.size(), false) && ok;
	check(ok && w.NextSeq() == 3 && w.RawBytes() == 82, "three blocks written");
	if (!ok || third != 156) return;

	const Bytes header = from_hex("535242313309008002000000040302018877665544332211460000004600000005000000bcb0a194");
	check(memcmp(&sink.data[third], &header[0], 40) == 0, "block header bytes");
	const Bytes chain0 = from_hex("0d0f7f0eeb8a34e596d947933155e828fee7c26f218d5adbccb4450339047888");
	const Bytes chain2 = from_hex("c7d673f4b01365f00fe9d900b97de02d4fea753f8ae6e8aa40e85f55abb378bd");
	check(memcmp(head0.b, &chain0[0], 32) == 0 && memcmp(w.Chain().Head().b, &chain2[0], 32) == 0, "chain heads");

	uint8_t t[16];
	EncodeTrailer(third, t);
	sink.Write(t, 16);
	const Bytes whole = from_hex("a0e1663de19d09a57a13b99f581b68872cb78288bffb5d7615f414a9fd1ae1d4");
	check(sink.data.size() == 282 && memcmp(Sha256(&sink.data[0], sink.data.size()).b, &whole[0], 32) == 0, "whole file");

	uint64_t offset = 0;
	EncodeTrailer(0x123456789ABCull, t);
	check(DecodeTrailer(t, offset) && offset == 0x123456789ABCull, "trailer round trip above 4 GiB");

	std::vector<SBlockRef> refs;
	ok = scan(sink.data, refs) == "BBBE";
	check(ok, "the scan gives the three blocks and stops at the trailer");
	if (!ok) return;
	const SBlockHeader& h = refs[2].h;
	check(h.type == 0x33 && h.version == 9 && h.codec == 0 && h.flags == 0x80 && h.seq == 2 && h.epoch == 0x01020304
		&& h.t_us == 0x1122334455667788ull && h.stored == 70 && h.raw == 70 && h.records == 5
		&& refs[2].offset == 156 && same(refs[2].chain_after, w.Chain().Head()), "header fields read back");
}

static void test_fixed_parts_hostile()
{
	uint8_t e[64], t[16];
	EncodePrologue(some_prologue(), e);
	EncodeTrailer(12345, t);
	bool refused = true, untouched = true;
	for (int bit = 0; bit < 64 * 8; ++bit) {
		SPrologue p;
		memset(&p, 0x5A, sizeof(p));
		const SPrologue before = p;
		e[bit / 8] ^= uint8_t(1 << bit % 8);
		refused = !DecodePrologue(e, p) && refused;
		untouched = memcmp(&p, &before, sizeof(p)) == 0 && untouched;
		e[bit / 8] ^= uint8_t(1 << bit % 8);
	}
	check(refused && untouched, "every flipped bit of the prologue is refused");
	refused = true;
	for (int bit = 0; bit < 16 * 8; ++bit) {
		uint64_t offset = 99;
		t[bit / 8] ^= uint8_t(1 << bit % 8);
		refused = !DecodeTrailer(t, offset) && offset == 99 && refused;
		t[bit / 8] ^= uint8_t(1 << bit % 8);
	}
	check(refused, "every flipped bit of the trailer is refused");

	// The same fields changed by somebody who also corrects the CRC.
	const struct { int at; uint8_t value; const char* what; } bad[] = {
		{ 3, 'm', "magic" }, { 8, 2, "container version 2" }, { 9, 1, "container version 257" },
		{ 8, 0, "container version 0" }, { 10, 65, "prologue size 65" }, { 11, 1, "prologue size 320" }
	};
	for (const auto& b : bad) {
		uint8_t c[64];
		memcpy(c, e, 64);
		c[b.at] = b.value;
		set32(c + 60, Crc32(0, c, 60));
		SPrologue p;
		char what[64];
		snprintf(what, sizeof(what), "refused with a correct CRC: %s", b.what);
		check(!DecodePrologue(c, p), what);
	}
	Bytes f = only_prologue();
	f[0] ^= 1;
	check(scan(f) == "-" && scan(Bytes()) == "-" && scan(Bytes(63)) == "-", "no demo: wrong magic, empty and short files");
	check(scan(only_prologue()) == "E", "a prologue alone is an empty take");
}

// ---------------------------------------------------------------------------------------------
// Writer to scanner
// ---------------------------------------------------------------------------------------------

struct STake
{
	Bytes file;
	std::vector<Bytes> raw;
	std::vector<size_t> offset;
	std::vector<SSha256> chain;
	size_t trailer;
};

static STake make_take(const std::vector<Bytes>& payloads, bool codec)
{
	STake t;
	t.raw = payloads;
	SMemSink sink;
	CDeflater z;
	bool ok = z.Init(6);
	CBlockWriter w(sink, z);
	ok = w.Begin(some_prologue()) && ok;
	for (size_t i = 0; i < payloads.size(); ++i) {
		t.offset.push_back(sink.data.size());
		const Bytes& r = payloads[i];
		// A stream block may announce at most kMaxStreamRaw: the larger payloads go into INDEX blocks.
		const uint8_t type = i == 0 ? uint8_t(BT_HEAD) : r.size() > kMaxStreamRaw ? uint8_t(BT_INDEX) : uint8_t(BT_FRAME);
		ok = w.Put(type, 1, 0, uint32_t(i / 3), i * 1000, uint32_t(i),
			r.empty() ? 0 : &r[0], r.size(), codec) && ok;
		t.chain.push_back(w.Chain().Head());
	}
	uint8_t tr[16];
	EncodeTrailer(t.offset.back(), tr);
	t.trailer = sink.data.size();
	sink.Write(tr, 16);
	t.file = sink.data;
	if (!ok) check(false, "making a test file");
	return t;
}

static bool payloads_equal(const STake& t)
{
	SMemSource in(t.file);
	CBlockScanner s;
	CInflater z;
	SPrologue p;
	bool ok = s.Open(in, p);
	std::vector<SBlockRef> refs;
	Bytes got((16u << 20) + 1);
	for (size_t i = 0; i < t.raw.size() && ok; ++i) {
		SBlockRef r;
		ok = s.Next(r) == SCAN_BLOCK && r.chained && r.offset == t.offset[i] && same(r.chain_after, t.chain[i])
			&& r.h.raw == t.raw[i].size() && r.h.seq == i;
		if (!ok) break;
		refs.push_back(r);
		got[r.h.raw] = 0xEE;
		ok = s.Payload(r, z, &got[0], r.h.raw) && got[r.h.raw] == 0xEE
			&& (t.raw[i].empty() || memcmp(&got[0], &t.raw[i][0], r.h.raw) == 0);
	}
	// Again, backwards and as stored: this time every payload has to be read anew.
	for (size_t i = refs.size(); i-- > 0 && ok; ) {
		const SBlockRef& r = refs[i];
		ok = s.Stored(r, &got[0], r.h.stored) && (!r.h.stored || memcmp(&got[0], &t.file[t.offset[i] + 40], r.h.stored) == 0);
		ok = ok && s.Payload(r, z, &got[0], got.size()) && (t.raw[i].empty() || memcmp(&got[0], &t.raw[i][0], r.h.raw) == 0);
		ok = ok && (!r.h.raw || !s.Payload(r, z, &got[0], r.h.raw - 1)) && (!r.h.stored || !s.Stored(r, &got[0], r.h.stored - 1));
	}
	SBlockRef end;
	return ok && s.Next(end) == SCAN_END_OF_FILE && s.Next(end) == SCAN_END_OF_FILE && !in.outside;
}

static void test_round_trip()
{
	const size_t sizes[] = { 100, 0, 1, 63, 64, 65, 4096, 65536, kSplitRaw, kSplitRaw + 1, kMaxStored };
	for (int codec = 0; codec < 2; ++codec)
		for (uint32_t variety = 1; variety <= 256; variety *= 16) {
			std::vector<Bytes> raw;
			for (size_t n : sizes) raw.push_back(pattern(n, variety));
			const STake t = make_take(raw, codec != 0);
			char what[96];
			snprintf(what, sizeof(what), "round trip, %s, %u different byte values", codec ? "deflate" : "stored", variety);
			check(payloads_equal(t), what);
		}

	// Which codec the writer takes.
	std::vector<Bytes> raw;
	raw.push_back(Bytes(1000));
	raw.push_back(Bytes(63));
	raw.push_back(Bytes(64));
	raw.push_back(pattern(1000, 256));
	std::vector<SBlockRef> refs;
	check(scan(make_take(raw, true).file, refs) == "BBBBE" && refs[0].h.codec == 0 && refs[1].h.codec == 0
		&& refs[2].h.codec == 1 && refs[2].h.stored < 64 && refs[3].h.codec == 0,
		"HEAD, short and incompressible payloads are stored");
	check(scan(make_take(raw, false).file, refs) == "BBBBE" && refs[2].h.codec == 0, "codec_allowed false: stored");

	SMemSink sink;
	CDeflater z;
	z.Init(6);
	CBlockWriter w(sink, z);
	const Bytes zeros(256);
	w.Begin(some_prologue());
	w.Put(BT_SEAL, 1, 0, 0, 0, 0, &zeros[0], 256, true);
	w.Put(BT_END, 1, 0, 0, 0, 0, &zeros[0], 192, true);
	w.Put(BT_INDEX, 1, 0, 0, 0, 0, &zeros[0], 256, true);
	check(scan(sink.data, refs) == "BBBE" && refs[0].h.codec == 0 && refs[1].h.codec == 0 && refs[2].h.codec == 1,
		"SEAL and END are stored, INDEX may be deflated");
}

static void test_chain_independent()
{
	std::vector<Bytes> raw;
	for (int i = 0; i < 20; ++i) raw.push_back(pattern(below(5000), 5));
	const STake t = make_take(raw, true);
	const char purpose[] = "srdm1/chain";
	Bytes m(purpose, purpose + 11);
	m.insert(m.end(), t.file.begin(), t.file.begin() + 64);
	SSha256 h = Sha256(&m[0], m.size());
	bool ok = true;
	for (size_t i = 0; i < raw.size(); ++i) {
		const size_t end = i + 1 < raw.size() ? t.offset[i + 1] : t.trailer;
		m.assign(h.b, h.b + 32);
		m.insert(m.end(), t.file.begin() + t.offset[i], t.file.begin() + end);
		h = Sha256(&m[0], m.size());
		ok = same(h, t.chain[i]) && ok;
	}
	check(ok, "chain heads equal an independent computation over the bytes of the file");
}

static void test_writer_limits()
{
	SMemSink sink;
	CDeflater z;
	z.Init(1);
	CBlockWriter w(sink, z);
	const Bytes big(size_t(kMaxRaw) + 1);
	const Bytes noise = pattern(size_t(kMaxStored) + 1, 256);
	check(!w.Put(BT_HEAD, 1, 0, 0, 0, 0, &big[0], 1, false) && sink.data.empty(), "no block before Begin");
	w.Begin(some_prologue());
	const SSha256 start = w.Chain().Head();
	bool refused = !w.Put(BT_HEAD, 1, 0, 0, 0, 0, &big[0], size_t(kMaxHead) + 1, false);
	refused = !w.Put(BT_WORLD, 1, 0, 0, 0, 0, &big[0], size_t(kMaxRaw) + 1, true) && refused;
	refused = !w.Put(BT_WORLD, 1, 0, 0, 0, 0, &big[0], size_t(kMaxStored) + 1, false) && refused;
	refused = !w.Put(BT_WORLD, 1, 0, 0, 0, 0, &noise[0], noise.size(), true) && refused;
	refused = !w.Put(BT_WORLD, 1, 0, 0, 0, 0, 0, 1, false) && refused;
	check(refused && sink.data.size() == 64 && w.NextSeq() == 0 && w.RawBytes() == 0 && same(start, w.Chain().Head()),
		"blocks over a limit are refused and change nothing");
	bool ok = w.Put(BT_HEAD, 1, 0, 0, 0, 0, &big[0], kMaxHead, false);
	ok = w.Put(BT_WORLD, 1, 0, 0, 0, 0, &big[0], kMaxRaw, true) && ok;
	ok = w.Put(BT_WORLD, 1, 0, 0, 0, 0, &noise[0], kMaxStored, true) && ok;
	check(ok && scan(sink.data) == "BBBE", "blocks of exactly the limits are written and read");

	// A disk that is full in front of the second block, in its header and in its payload.
	const size_t torn_bytes[] = { 0, 20, 45 };
	for (size_t torn : torn_bytes) {
		const size_t whole = 64 + 140;
		SMemSink full;
		full.limit = whole + torn;
		CBlockWriter v(full, z);
		v.Begin(some_prologue());
		const bool first = v.Put(BT_HEAD, 1, 0, 0, 0, 0, &noise[0], 100, false);
		const SSha256 head = v.Chain().Head();
		const bool second = v.Put(BT_EVT, 1, 0, 0, 0, 0, &noise[0], 100, false);
		full.limit = SIZE_MAX;
		const bool third = v.Put(BT_EVT, 1, 0, 0, 0, 0, &noise[0], 100, false);
		check(first && !second && !third && full.data.size() == whole + torn && v.NextSeq() == 1 && v.RawBytes() == 100
			&& same(head, v.Chain().Head()) && scan(full.data) == (torn ? "BDE" : "BE"),
			"a failed write stops the writer and leaves its state at the last whole block");
		full.data.resize(whole);
		v.Resume(v.NextSeq(), v.Chain(), v.RawBytes());
		check(v.Put(BT_EVT, 1, 0, 0, 0, 0, &noise[0], 100, false) && scan(full.data) == "BBE",
			"Resume goes on after the torn block was cut off");
	}
	SMemSink tiny;
	tiny.limit = 10;
	CBlockWriter v(tiny, z);
	check(!v.Begin(some_prologue()) && !v.Put(BT_HEAD, 1, 0, 0, 0, 0, &noise[0], 10, false), "a failed prologue");

	// A deflater that was never set up must not lose data.
	SMemSink plain;
	CDeflater none;
	CBlockWriter u(plain, none);
	check(u.Begin(some_prologue()) && u.Put(BT_EVT, 1, 0, 0, 0, 0, &big[0], 1000, true) && scan(plain.data) == "BE",
		"without a working deflater blocks are stored");
}

static void test_snapshot()
{
	SMemSink a;
	CDeflater z;
	z.Init(6);
	CBlockWriter w(a, z);
	const Bytes data = pattern(3000, 4);
	w.Begin(some_prologue());
	w.Put(BT_HEAD, 1, 0, 0, 0, 0, &data[0], 500, false);
	w.Put(BT_EVT, 1, 0, 0, 5, 3, &data[0], 3000, true);
	SMemSink b;
	b.data = a.data;
	CBlockWriter copy(b, z);
	copy.Resume(w.NextSeq(), w.Chain(), w.RawBytes());
	bool ok = copy.Put(BT_INDEX, 1, 0, 0, 6, 0, &data[0], 200, true);
	ok = w.Put(BT_EVT, 1, 0, 0, 7, 1, &data[7], 900, true) && ok;
	std::vector<SBlockRef> ra, rb;
	ok = scan(a.data, ra) == "BBBE" && scan(b.data, rb) == "BBBE" && ok;
	check(ok && same(ra[2].chain_after, w.Chain().Head()) && same(rb[2].chain_after, copy.Chain().Head())
		&& !same(ra[2].chain_after, rb[2].chain_after) && rb[2].h.seq == 2 && copy.RawBytes() == 3700,
		"a snapshot and the file it was taken from both continue the chain");
}

// ---------------------------------------------------------------------------------------------
// Damage
// ---------------------------------------------------------------------------------------------

static void test_every_bit()
{
	std::vector<Bytes> raw;
	raw.push_back(pattern(50, 256));
	raw.push_back(pattern(200, 3));
	raw.push_back(Bytes());
	raw.push_back(pattern(30, 256));
	const STake t = make_take(raw, true);
	const size_t count = raw.size();
	std::vector<size_t> edge(t.offset);	// starts of the blocks and of the trailer
	edge.push_back(t.trailer);
	std::vector<SBlockRef> refs;
	Bytes f = t.file;
	bool ok = true;
	for (size_t at = 0; at < f.size(); ++at) {
		size_t hit = 0;		// the block that is damaged; 'count' for the trailer
		while (hit < count && edge[hit + 1] <= at) ++hit;
		const std::string want = at < 64 ? "-" : std::string(hit, 'B') + 'D' + std::string(hit < count ? count - 1 - hit : 0, 'b') + 'E';
		for (int bit = 0; bit < 8; ++bit) {
			f[at] ^= uint8_t(1 << bit);
			const bool good = scan(f, refs) == want;
			ok = good && ok;
			if (good && at >= 64) {
				ok = refs[hit].offset == edge[hit] && all_zero(&refs[hit].h, sizeof(refs[hit].h)) && ok;
				for (size_t i = hit; i < refs.size(); ++i) ok = !refs[i].chained && all_zero(refs[i].chain_after.b, 32) && ok;
			}
			f[at] ^= uint8_t(1 << bit);
		}
	}
	check(ok, "every single flipped bit is found at its block; the blocks behind it are read and no longer chained");

	ok = true;
	for (size_t n = 64; n < t.file.size(); ++n) {
		size_t whole = 0;
		while (whole < count && edge[whole + 1] <= n) ++whole;
		ok = scan(Bytes(t.file.begin(), t.file.begin() + n)) == std::string(whole, 'B') + (n == edge[whole] ? "E" : "DE") && ok;
	}
	check(ok, "a file cut at any place keeps its whole blocks");
	Bytes longer = t.file;
	longer.push_back(0);
	check(scan(longer) == "BBBBDE", "bytes behind the trailer are damage");

	// A change with a corrected CRC is no damage; the chain shows it.
	f = t.file;
	f[t.offset[3] + 45] ^= 1;
	fix_crc(f, t.offset[3], 30);
	check(scan(f, refs) == "BBBBE" && same(refs[2].chain_after, t.chain[2]) && !same(refs[3].chain_after, t.chain[3]),
		"an edit with a corrected CRC changes the chain from that block on");
	f = t.file;
	f.erase(f.begin() + t.offset[2], f.begin() + t.offset[3]);
	check(scan(f, refs) == "BBBE" && same(refs[1].chain_after, t.chain[1]) && !same(refs[2].chain_after, t.chain[3]),
		"a removed block changes the chain");
}

static void test_resync()
{
	// Garbage of every length around the size of one search step, full of beginnings of the sync word.
	bool ok = true;
	const Bytes payload = pattern(100, 256);
	std::vector<SBlockRef> refs;
	for (size_t n = 1; n < 4300; n += n < 100 || n > 3900 ? 1 : 97) {
		Bytes f = only_prologue();
		const char tease[] = { 'S', 'R', 'B', 'S', 'S', 'R' };
		for (size_t i = 0; i < n; ++i) f.push_back(uint8_t(tease[i % 6]));
		const size_t good = append_block(f, BT_EVT, 0, 100, 100, payload);
		append_block(f, BT_EVT, 0, 0, 0, Bytes());
		ok = scan(f, refs) == "DbbE" && refs[0].offset == 64 && refs[1].offset == good && ok;
	}
	check(ok, "the next good block is found behind 1 to 4300 bytes of garbage");

	// The reach of the search: behind the longest damaged block the next one is found, one byte further it is not.
	for (size_t extra = 0; extra < 2; ++extra) {
		Bytes f = only_prologue();
		f.resize(f.size() + 40 + kMaxStored + extra, 0x77);
		append_block(f, BT_EVT, 0, 100, 100, payload);
		check(scan(f) == (extra ? "DE" : "DbE"), extra ? "the search ends 4 MiB behind the bad header" : "a damaged block of 4 MiB is skipped");
	}

	// Damaged places one behind the other.
	STake t = make_take(std::vector<Bytes>(7, payload), false);
	t.file[t.offset[1] + 50] ^= 4;
	t.file[t.offset[4] + 2] ^= 4;
	t.file[t.offset[5] + 30] ^= 4;
	check(scan(t.file) == "BDbbDbE", "two damaged places, the second of two blocks");

	// Headers that each announce 1 MiB, 40 bytes apart: checking them all would read 50 GiB for this file of 3 MiB.
	Bytes f = only_prologue();
	SBlockHeader h = {};
	h.type = BT_EVT;
	h.stored = h.raw = 1u << 20;
	uint8_t e[40];
	EncodeBlockHeader(h, e);
	while (f.size() < (3u << 20)) f.insert(f.end(), e, e + 40);
	const size_t small = append_block(f, BT_EVT, 0, 100, 100, payload);
	SMemSource in(f);
	const std::string s = scan(in, refs);
	check(s == "DbE" && refs[1].offset == small && in.total < (uint64_t(64) << 20) + 12 * uint64_t(f.size()),
		"the work on faked headers is bounded, and a small good block behind them is still found");
	printf("    read %u KiB of a file of %u KiB\n", unsigned(in.total >> 10), unsigned(f.size() >> 10));

	// Nothing but sync words: a read of its own for each of them would be 786432 reads.
	f = only_prologue();
	while (f.size() < (3u << 20)) f.insert(f.end(), e, e + 4);
	const size_t behind = append_block(f, BT_EVT, 0, 100, 100, payload);
	SMemSource words(f);
	check(scan(words, refs) == "DbE" && refs[1].offset == behind && words.reads < f.size() / 256,
		"a file full of sync words does not cost a read for each");
	printf("    %u reads\n", words.reads);
}

static void test_reader_limits()
{
	const Bytes payload = pattern(100, 256);
	const struct { uint8_t type, codec; uint32_t stored, raw; const char* what; } bad[] = {
		{ BT_EVT, 0, kMaxStored + 1, kMaxStored + 1, "stored length over 4 MiB" },
		{ BT_EVT, 1, kMaxStored + 1, kMaxRaw, "deflated length over 4 MiB" },
		{ BT_EVT, 1, 0xFFFFFFFFu, 100, "stored length 2^32 - 1" },
		{ BT_EVT, 1, 100, kMaxRaw + 1, "raw length over 16 MiB" },
		{ BT_EVT, 1, 100, 0xFFFFFFFFu, "raw length 2^32 - 1" },
		{ BT_EVT, 0, 100, 101, "codec 0 with two different lengths" },
		{ BT_HEAD, 0, kMaxHead + 1, kMaxHead + 1, "HEAD over 16 KiB" },
		{ BT_HEAD, 1, 100, kMaxHead + 1, "deflated HEAD over 16 KiB" },
		{ BT_EVT, 0, 241, 241, "block that ends one byte behind the file" }
	};
	for (const auto& b : bad) {
		Bytes f = only_prologue();
		// A HEAD too long has all its bytes, so that nothing but the limit is wrong with it.
		const Bytes stored = b.type == BT_HEAD && !b.codec ? Bytes(b.stored) : payload;
		const size_t at = append_block(f, b.type, b.codec, b.stored, b.raw, stored);
		append_block(f, BT_EVT, 0, 100, 100, payload);
		SBlockHeader h;
		const bool decoded = DecodeBlockHeader(&f[at], h);
		SMemSource in(f);
		std::vector<SBlockRef> refs;
		const std::string s = scan(in, refs);
		char what[128];
		snprintf(what, sizeof(what), "refused before its payload is read: %s", b.what);
		check(decoded == (b.stored == 241) && s == "DbE" && in.biggest <= 4096 && !in.outside, what);
	}

	// The limits themselves are allowed.
	SBlockHeader h = {};
	h.type = BT_EVT;
	h.codec = 1;
	h.stored = kMaxStored;
	h.raw = kMaxRaw;
	uint8_t e[40];
	EncodeBlockHeader(h, e);
	check(DecodeBlockHeader(e, h), "lengths of exactly the limits");

	// Payloads that do not hold what the header says.
	CDeflater z;
	z.Init(6);
	const Bytes text = pattern(2000, 3);
	Bytes packed(3000);
	size_t n = 0;
	z.Compress(&text[0], text.size(), &packed[0], packed.size(), n);
	packed.resize(n);
	Bytes cut(packed.begin(), packed.end() - 1), more(packed);
	more.push_back(0);
	const struct { const Bytes* stored; uint8_t codec; uint32_t raw; bool ok; const char* what; } wrong[] = {
		{ &packed, 1, 2000, true, "the stream itself" },
		{ &packed, 1, 1999, false, "stream longer than the raw length" },
		{ &packed, 1, 2001, false, "stream shorter than the raw length" },
		{ &packed, 1, 0, false, "raw length 0" },
		{ &packed, 1, kMaxRaw, false, "raw length 16 MiB" },
		{ &cut, 1, 2000, false, "stream without its last byte" },
		{ &more, 1, 2000, false, "one byte behind the stream" },
		{ &packed, 2, 2000, false, "unknown codec 2" },
		{ &packed, 255, 2000, false, "unknown codec 255" }
	};
	Bytes out(kMaxRaw);
	CInflater inflate;
	for (const auto& b : wrong) {
		Bytes f = only_prologue();
		append_block(f, BT_EVT, b.codec, uint32_t(b.stored->size()), b.raw, *b.stored);
		append_block(f, BT_EVT, 0, 100, 100, payload);
		SMemSource in(f);
		CBlockScanner s;
		SPrologue p;
		SBlockRef r, r2;
		bool ok = s.Open(in, p) && s.Next(r) == SCAN_BLOCK && s.Payload(r, inflate, &out[0], out.size()) == b.ok;
		ok = ok && s.Next(r2) == SCAN_BLOCK && r2.chained && s.Payload(r2, inflate, &out[0], out.size());
		ok = ok && s.Stored(r, &out[0], out.size()) && memcmp(&out[0], &(*b.stored)[0], b.stored->size()) == 0;
		char what[128];
		snprintf(what, sizeof(what), "payload %s: %s; the next block is read", b.ok ? "accepted" : "refused", b.what);
		check(ok, what);
	}

	// A stream block announces at most 576 KiB of raw data (E.2 rule 4): a reader does not inflate more for it, but the
	// block itself is good (review F5). INDEX and unknown types keep the 16 MiB.
	check(MaxRawOf(BT_DICT) == kMaxStreamRaw && MaxRawOf(BT_FRAME) == kMaxStreamRaw && MaxRawOf(BT_ACTOR) == kMaxStreamRaw
		&& MaxRawOf(BT_INPUT) == kMaxStreamRaw && MaxRawOf(BT_LEDGER) == kMaxStreamRaw && MaxRawOf(BT_INDEX) == kMaxRaw
		&& MaxRawOf(BT_SEALED) == kMaxStreamRaw && MaxRawOf(0x34) == kMaxRaw && MaxRawOf(BT_HEAD) == kMaxHead && kMaxStreamRaw == 2 * kSplitRaw + (64u << 10),
		"the raw limit by block type");
	for (uint32_t extra = 0; extra < 2; ++extra) {
		const Bytes zeros(kMaxStreamRaw + extra);
		Bytes big(zeros.size());
		size_t m = 0;
		z.Compress(&zeros[0], zeros.size(), &big[0], big.size(), m);
		big.resize(m);
		const uint8_t types[] = { BT_EVT, BT_WORLD, BT_DICT, BT_SEALED, BT_INDEX, 0x34 };
		for (uint8_t type : types) {
			Bytes f = only_prologue();
			append_block(f, type, 1, uint32_t(big.size()), uint32_t(zeros.size()), big);
			SMemSource in(f);
			CBlockScanner s;
			SPrologue p;
			SBlockRef r;
			const bool want = !extra || type == BT_INDEX || type == 0x34;
			const bool ok = s.Open(in, p) && s.Next(r) == SCAN_BLOCK && r.chained && s.Payload(r, inflate, &out[0], out.size()) == want;
			char what[128];
			snprintf(what, sizeof(what), "a block of type %02X with %u raw bytes: payload %s", type, unsigned(zeros.size()),
				want ? "read" : "refused");
			check(ok, what);
		}
	}

	// References that a scan did not make.
	STake t = make_take(std::vector<Bytes>(3, payload), false);
	SMemSource in(t.file);
	CBlockScanner s;
	SPrologue p;
	SBlockRef r = {};
	check(!s.Stored(r, &out[0], 100) && !s.Payload(r, inflate, &out[0], 100), "no payload before Open");
	s.Open(in, p);
	DecodeBlockHeader(&t.file[t.offset[2]], r.h);
	r.offset = t.offset[2];
	check(s.Payload(r, inflate, &out[0], 100) && memcmp(&out[0], &payload[0], 100) == 0, "a block read through its offset alone");
	bool refused = true;
	const uint64_t size = t.file.size();
	const uint64_t offsets[] = { 0, 63, 65, size - 140, size - 139, size, size + 1, UINT64_MAX - 20, UINT64_MAX };
	for (uint64_t o : offsets) {
		SBlockRef q = r;
		q.offset = o;
		refused = !s.Stored(q, &out[0], 100) && !s.Payload(q, inflate, &out[0], 100) && refused;
	}
	SBlockRef q = r;
	q.h.stored = q.h.raw = 0xFFFFFFFFu;
	refused = !s.Stored(q, &out[0], SIZE_MAX) && refused;
	q.h.stored = q.h.raw = 50;
	refused = !s.Stored(q, &out[0], 100) && refused;
	check(refused && !in.outside, "references to places that hold no such block are refused");

	// The file changes between the scan and the use of a block.
	SBlockRef first, second;
	s.Open(in, p);
	s.Next(first);
	s.Next(second);
	t.file[t.offset[0] + 60] ^= 1;
	check(!s.Payload(first, inflate, &out[0], 100) && s.Payload(second, inflate, &out[0], 100),
		"a payload that changed since the scan is refused");
}

// The prologue, the same block of 4 MiB again and again, and what the test puts behind them.
struct SRepeatSource : ISrmByteSource
{
	Bytes head, block, tail;
	uint64_t times;
	uint64_t End() const { return head.size() + times * block.size(); }
	bool ReadAt(uint64_t offset, void* p, size_t n) override
	{
		uint8_t* out = static_cast<uint8_t*>(p);
		while (n) {
			const Bytes& part = offset < head.size() ? head : offset < End() ? block : tail;
			const uint64_t at = offset < head.size() ? offset : offset < End() ? (offset - head.size()) % block.size() : offset - End();
			if (at >= part.size()) return false;
			const size_t room = part.size() - size_t(at);
			const size_t step = n < room ? n : room;
			memcpy(out, &part[size_t(at)], step);
			out += step;
			offset += step;
			n -= step;
		}
		return true;
	}
	uint64_t Size() const override { return End() + tail.size(); }
};

static void test_scan_past_4gib()
{
	SRepeatSource in;
	in.head = only_prologue();
	append_block(in.block, BT_EVT, 0, kMaxStored, kMaxStored, pattern(kMaxStored, 256));
	in.times = 1030;
	const Bytes payload = pattern(100, 256);
	append_block(in.tail, BT_EVT, 0, 100, 100, payload);
	const size_t damaged = append_block(in.tail, BT_EVT, 0, 100, 100, payload);
	const size_t good = append_block(in.tail, BT_EVT, 0, 100, 100, payload);
	in.tail[damaged + 50] ^= 1;

	CBlockScanner s;
	SPrologue p;
	SBlockRef r;
	CInflater z;
	Bytes out(100);
	bool ok = s.Open(in, p);
	for (uint64_t i = 0; ok && i < in.times; ++i)
		ok = s.Next(r) == SCAN_BLOCK && r.chained && r.offset == 64 + i * in.block.size() && r.h.stored == kMaxStored;
	check(ok && in.End() > UINT32_MAX, "1030 blocks of 4 MiB are read one behind the other");
	ok = s.Next(r) == SCAN_BLOCK && r.chained && r.offset == in.End() && s.Payload(r, z, &out[0], 100) && out == payload;
	ok = ok && s.Next(r) == SCAN_DAMAGED_SKIPPED && r.offset == in.End() + damaged;
	ok = ok && s.Next(r) == SCAN_BLOCK && !r.chained && r.offset == in.End() + good && s.Next(r) == SCAN_END_OF_FILE;
	check(ok, "blocks and damage behind 4 GiB");
}

static void test_second_file()
{
	// The blocks stand at the same place and have the same length, so a payload kept from the first file would fit.
	Bytes f[2];
	Bytes payload[2];
	CBlockScanner s;
	CInflater z;
	Bytes out(100);
	bool ok = true;
	for (int i = 0; i < 2; ++i) {
		payload[i] = pattern(100, 256);
		f[i] = only_prologue();
		append_block(f[i], BT_EVT, 0, 100, 100, payload[i]);
		SMemSource in(f[i]);
		SPrologue p;
		SBlockRef r;
		ok = s.Open(in, p) && s.Next(r) == SCAN_BLOCK && r.chained && s.Payload(r, z, &out[0], 100) && out == payload[i] && ok;
	}
	check(ok && payload[0] != payload[1], "one scanner reads a second file");
}

static void test_far_offsets()
{
	Bytes f = only_prologue();
	const Bytes payload = pattern(100, 256);
	const size_t at = append_block(f, BT_EVT, 0, 100, 100, payload);
	SMemSource in(f);
	in.gap = uint64_t(6) << 30;
	CBlockScanner s;
	SPrologue p;
	SBlockRef r = {};
	Bytes out(100);
	const bool ok = s.Open(in, p) && DecodeBlockHeader(&f[at], r.h);
	r.offset = in.gap + at;
	check(ok && s.Stored(r, &out[0], 100) && out == payload && !in.outside, "a block 6 GiB into a file");
}

static void test_io_errors()
{
	STake t = make_take(std::vector<Bytes>(4, pattern(300, 256)), false);
	t.file[t.offset[1] + 50] ^= 4;
	bool ok = true;
	int errors = 0;
	CBlockScanner s;
	SPrologue p;
	SBlockRef r;
	check(s.Next(r) == SCAN_IO_ERROR, "Next before Open");
	// The whole scan takes 12 reads.
	for (int reads = 0; reads < 12; ++reads) {
		SMemSource in(t.file);
		in.fail_after = reads;
		if (!s.Open(in, p)) {
			ok = reads == 0 && s.Next(r) == SCAN_IO_ERROR && ok;
			continue;
		}
		std::string got;
		for (int i = 0; i < 20; ++i) {
			const EScan e = s.Next(r);
			if (e == SCAN_IO_ERROR) {
				in.fail_after = -1;	// the disk is back
				++errors;
			}
			else if (e == SCAN_END_OF_FILE) break;
			else got += e == SCAN_DAMAGED_SKIPPED ? 'D' : r.chained ? 'B' : 'b';
		}
		ok = got == "BDbb" && ok;
	}
	check(ok && errors == 11, "a failed read at any place is reported and the scan can go on");
}

static void test_mutations()
{
	std::vector<Bytes> raw;
	for (int i = 0; i < 8; ++i) raw.push_back(pattern(below(400), i % 2 ? 4 : 256));
	const STake t = make_take(raw, true);
	Bytes out(kMaxRaw);
	CInflater z;
	unsigned blocks = 0, damage = 0, payloads = 0;
	bool ok = true;
	for (int round = 0; round < 20000; ++round) {
		Bytes f = t.file;
		const uint32_t changes = 1 + below(4);
		for (uint32_t c = 0; c < changes && f.size() > 64; ++c) {
			const uint32_t body = uint32_t(f.size() - 64);
			const size_t at = 64 + below(body);
			const uint32_t n = below(uint32_t(f.size() - at));
			const size_t block = t.offset[below(uint32_t(t.offset.size()))];
			switch (below(7)) {
			case 0: f[at] = uint8_t(next_u32()); break;
			case 1: f.resize(at); break;
			case 2: f.erase(f.begin() + at, f.begin() + at + n); break;
			case 3: f.insert(f.begin() + at, below(100), uint8_t(next_u32())); break;
			case 4: {
				const Bytes part(f.begin() + at, f.begin() + at + n);
				f.insert(f.begin() + 64 + below(body), part.begin(), part.end());
				break;
			}
			default:	// any header field, with a CRC that fits
				if (block + 40 <= f.size()) {
					const size_t field = block + 4 + below(32);
					f[field] = below(2) ? uint8_t(next_u32()) : uint8_t(1 << below(8));
					SBlockHeader h;
					if (DecodeBlockHeader(&f[block], h) && h.stored <= f.size() - block - 40) fix_crc(f, block, h.stored);
				}
			}
		}
		SMemSource in(f);
		CBlockScanner s;
		SPrologue p;
		if (!s.Open(in, p)) {
			ok = false;
			continue;
		}
		uint64_t behind = 64;	// nothing may start in front of it
		for (;;) {
			SBlockRef r;
			const EScan e = s.Next(r);
			if (e == SCAN_END_OF_FILE) break;
			if (e == SCAN_IO_ERROR || r.offset < behind || r.offset >= f.size()) {
				ok = false;
				break;
			}
			if (e == SCAN_DAMAGED_SKIPPED) {
				++damage;
				behind = r.offset + 1;
				continue;
			}
			++blocks;
			behind = r.offset + 40 + r.h.stored;
			ok = behind <= f.size() && s.Stored(r, &out[0], out.size()) && ok;
			payloads += s.Payload(r, z, &out[0], out.size());
		}
		ok = !in.outside && in.total < 200 * 1024 && ok;
	}
	check(ok && blocks > 20000 && damage > 5000 && payloads > 20000 && payloads < blocks,
		"20000 mutated files: no read outside the file, always an end");
	printf("    %u blocks, %u damaged places, %u payloads\n", blocks, damage, payloads);
}

#ifdef _DEBUG
static size_t g_biggest_alloc;
static int __cdecl alloc_hook(int kind, void*, size_t size, int, long, const unsigned char*, int)
{
	if (kind != _HOOK_FREE && size > g_biggest_alloc) g_biggest_alloc = size;
	return 1;
}
static void test_allocations()
{
	Bytes f = only_prologue();
	const Bytes payload = pattern(100, 256);
	append_block(f, BT_EVT, 1, kMaxStored + 1, 100, payload);
	append_block(f, BT_EVT, 1, 0xFFFFFFFFu, 0xFFFFFFFFu, payload);
	append_block(f, BT_EVT, 0, kMaxStored, kMaxStored, payload);	// allowed, but the file is shorter
	append_block(f, BT_EVT, 0, 100, 100, payload);
	SMemSource in(f);
	CBlockScanner s;
	SPrologue p;
	SBlockRef r;
	_CrtSetAllocHook(alloc_hook);
	const bool ok = s.Open(in, p) && s.Next(r) == SCAN_DAMAGED_SKIPPED && s.Next(r) == SCAN_BLOCK && s.Next(r) == SCAN_END_OF_FILE;
	_CrtSetAllocHook(0);
	check(ok && g_biggest_alloc > 0 && g_biggest_alloc <= 65536, "lengths that the file does not back are refused before any allocation");
}
#endif

int main()
{
#ifdef SRM_TEST_X87_24
	unsigned int control;
	__control87_2(_PC_24, _MCW_PC, &control, 0);
#endif
	test_layout();
	test_fixed_parts_hostile();
	test_round_trip();
	test_chain_independent();
	test_writer_limits();
	test_snapshot();
	test_every_bit();
	test_resync();
	test_reader_limits();
	test_far_offsets();
	test_scan_past_4gib();
	test_second_file();
	test_io_errors();
	test_mutations();
#ifdef _DEBUG
	test_allocations();
#endif
	printf(g_fail ? "FAILED\n" : "all passed\n");
	return g_fail;
}
