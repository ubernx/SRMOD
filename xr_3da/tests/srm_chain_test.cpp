// Standalone test of srm_demo/format/SrmStructure.h (not part of any vcxproj): what CheckStructure says about good
// takes, cut takes and every way to change one (spec F.1 T1, E.11, E.12). From Git Bash at the root of the repository;
// srm_zlib.lib comes from xr_3da/srm_zlib/srm_zlib.vcxproj (see srm_deflate_test.cpp):
//
//   D=../srm_demo/format; C=../srm_demo/crypto
//   F="$D/SrmStructure.cpp $D/SrmContainer.cpp $D/SrmDeflate.cpp $D/SrmCodec.cpp $D/SrmRecords.cpp $D/SrmIndex.cpp $C/SrmSha256.cpp $C/SrmCryptoCng.cpp $C/SrmSeal.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_chain_test /O2 /MD $F ../../libraries/Release/srm_zlib.lib"
//   intermediate/srm_tests_bin/srm_chain_test/srm_chain_test.exe
#include <float.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <atomic>
#include <string>
#include <thread>
#include <vector>
#include "srm_demo/format/SrmIndex.h"
#include "srm_demo/format/SrmStructure.h"

using namespace srmd;
typedef std::vector<uint8_t> Bytes;

static std::atomic<int> g_failed(0), g_checks(0);

static bool check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok && ++g_failed <= 60)
		printf("FAIL: %s\n", what.c_str());
	return ok;
}
static std::string num(uint64_t v) { return std::to_string(v); }

static void set32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i)); }
static void append(Bytes& to, const Bytes& what) { to.insert(to.end(), what.begin(), what.end()); }
static bool same(const SSha256& a, const SSha256& b) { return memcmp(a.b, b.b, 32) == 0; }
static bool same(const SPublicKey& a, const SPublicKey& b) { return memcmp(a.xy, b.xy, 64) == 0; }

// ---------------------------------------------------------------------------------------------
// Keys and blocks
// ---------------------------------------------------------------------------------------------

static const uint64_t kSecond = 1000000;

static SPrivateKey new_key()
{
	CSigningKey k;
	SPrivateKey out = {};
	if (!k.Generate() || !k.Export(out)) check(false, "no key");
	return out;
}
static SSignature sign(const SPrivateKey& key, const SSha256& digest)
{
	CSigningKey k;
	SSignature s = {};
	if (!k.Import(key) || !k.Sign(digest, s)) check(false, "no signature");
	return s;
}

// The second valid form of a signature: s becomes n - s.
static void make_high(SSignature& sig)
{
	static const uint8_t n[32] = { 0xFF,0xFF,0xFF,0xFF,0,0,0,0,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,0xFF,
		0xBC,0xE6,0xFA,0xAD,0xA7,0x17,0x9E,0x84,0xF3,0xB9,0xCA,0xC2,0xFC,0x63,0x25,0x51 };
	int borrow = 0;
	for (int i = 31; i >= 0; --i) {
		const int d = n[i] - sig.rs[32 + i] - borrow;
		sig.rs[32 + i] = uint8_t(d);
		borrow = d < 0;
	}
}

static void fix_crc(Bytes& b) { set32(&b[36], BlockCrc(&b[0], b.data() + 40, b.size() - 40)); }

static Bytes make_block(uint8_t type, uint32_t seq, uint32_t epoch, uint64_t t, uint32_t records, const Bytes& raw)
{
	SBlockHeader h = {};
	h.type = type;
	h.version = 1;
	h.seq = seq;
	h.epoch = epoch;
	h.t_us = t;
	h.records = records;
	h.raw = h.stored = uint32_t(raw.size());
	Bytes stored = raw;
	if (raw.size() >= 64 && type != BT_HEAD && type != BT_SEAL && type != BT_END) {
		CDeflater z;
		z.Init(6);
		Bytes packed(raw.size() - 1);
		size_t n = 0;
		if (z.Compress(raw.data(), raw.size(), packed.data(), packed.size(), n)) {
			packed.resize(n);
			stored = packed;
			h.codec = 1;
			h.stored = uint32_t(n);
		}
	}
	Bytes b(40);
	EncodeBlockHeader(h, &b[0]);
	append(b, stored);
	fix_crc(b);
	return b;
}
static SBlockHeader header_of(const Bytes& b)
{
	SBlockHeader h = {};
	DecodeBlockHeader(b.data(), h);
	return h;
}

struct SFile
{
	Bytes prologue;
	std::vector<Bytes> blocks;
	Bytes trailer;		// or whatever else follows the blocks

	size_t offset(size_t i) const
	{
		size_t at = prologue.size();
		for (size_t k = 0; k < i; ++k) at += blocks[k].size();
		return at;
	}
	size_t end() const { return offset(blocks.size()); }
	Bytes bytes() const
	{
		Bytes f = prologue;
		for (size_t i = 0; i < blocks.size(); ++i) append(f, blocks[i]);
		append(f, trailer);
		return f;
	}
	uint8_t type(size_t i) const { return blocks[i][4]; }
	// The SEAL or END that proves block i; INDEX itself, because END names its hash.
	size_t proof_of(size_t i) const
	{
		while (type(i) != BT_SEAL && type(i) != BT_INDEX && type(i) != BT_END) ++i;
		return i;
	}
	// The block that holds this byte; the block count for a byte behind the last block.
	size_t block_at(size_t byte) const
	{
		size_t i = 0;
		while (i < blocks.size() && offset(i + 1) <= byte) ++i;
		return i;
	}
};

// ---------------------------------------------------------------------------------------------
// A recorder that can also be told to do it wrong
// ---------------------------------------------------------------------------------------------

struct SWrong	// what is wrong in a SEAL, an INDEX or an END, applied before it is signed
{
	virtual void index(Bytes&) {}
	virtual void seal(SSealPayload&, SBlockHeader&) {}
	virtual void end(SEndPayload&, SBlockHeader&) {}
	virtual void signature(SSignature&) {}
	virtual ~SWrong() {}
};

struct SRecorder
{
	SFile f;
	SPrologue p;
	SPrivateKey key;				// signs the next SEAL or END
	std::vector<SPrivateKey> keys;	// all so far; a real recorder destroys them
	CChain chain;
	uint32_t seals, since, epoch;
	uint64_t raw, t;

	SRecorder() : p(), key(), seals(0), since(0), epoch(0), raw(0), t(0) {}

	uint32_t seq() const { return uint32_t(f.blocks.size()); }
	void put(const Bytes& b)
	{
		f.blocks.push_back(b);
		chain.Add(b.data(), b.data() + 40, b.size() - 40);
		raw += header_of(b).raw;
		++since;
	}
	void add(uint8_t type, const std::string& text)
	{
		put(make_block(type, seq(), epoch, t, 1, Bytes(text.begin(), text.end())));
	}

	// tags: 1 certificate, 2 release signature
	void begin(const SPrivateKey* release = 0, int tags = 3, bool high_s = false, const char* cert = 0)
	{
		RandomBytes(p.take_id, 16);
		RandomBytes(p.process_id, 16);
		p.ordinal = 3;
		f.prologue.resize(64);
		EncodePrologue(p, &f.prologue[0]);
		key = new_key();
		keys.push_back(key);
		f.blocks.push_back(make_block(BT_HEAD, 0, 0, 0, 0, head(release, tags, high_s, cert)));
		restart();
	}
	Bytes head(const SPrivateKey* release, int tags, bool high_s, const char* cert) const
	{
		uint8_t buf[4096];
		CHeadWriter w;
		w.Begin(buf, sizeof(buf));
		w.Text(HT_SCHEMA, "schema=1\n", 9);
		w.Bin(HT_KEY0, keys[0].pub.xy, 64);
		if (release) {
			std::string text = "release_key=";
			for (int i = 0; i < 64; ++i) {
				char hex[3];
				sprintf_s(hex, "%02x", release->pub.xy[i]);
				text += hex;
			}
			text += "\nbuild_id=test\n";
			if (cert) text = cert;
			if (tags & 1) w.Text(HT_CERTIFICATE, text.c_str(), text.size());
			const uint8_t zero[64] = {};
			if (tags & 2) w.Bin(HT_SIGNATURE, zero, 64);
		}
		check(w.Ok(), "HEAD written");
		if (release && (tags & 2)) {
			SSignature s = sign(*release, TakeDigest(f.prologue.data(), buf, w.Size()));
			if (high_s) make_high(s);
			memcpy(buf + w.Size() - 64, s.rs, 64);
		}
		return Bytes(buf, buf + w.Size());
	}
	// Takes the prologue and the HEAD as they stand in f now.
	void restart()
	{
		const Bytes b = f.blocks[0];
		f.blocks.clear();
		chain.Start(f.prologue.data());
		raw = 0;
		since = 0;
		put(b);
	}

	static Bytes fixed(const SBlockHeader& h, const uint8_t* pay)
	{
		Bytes b(40);
		EncodeBlockHeader(h, &b[0]);
		b.insert(b.end(), pay, pay + h.stored);
		fix_crc(b);
		return b;
	}
	SBlockHeader fixed_header(uint8_t type, uint32_t size) const
	{
		SBlockHeader h = {};
		h.type = type;
		h.version = 1;
		h.seq = seq();
		h.epoch = epoch;
		h.t_us = t;
		h.stored = h.raw = size;
		return h;
	}
	void seal(SWrong* wrong = 0, const SPrivateKey* sign_with = 0)
	{
		const SPrivateKey next = new_key();
		SSealPayload s = {};
		s.index = seals;
		s.blocks = since;
		s.chain = chain.Head();
		s.t_us = t;
		for (int i = 0; i < 8; ++i) s.clock[i] = t + i;
		s.next_key = next.pub;
		s.seq = seq();
		s.epoch = epoch;
		SBlockHeader h = fixed_header(BT_SEAL, kSealSize);
		if (wrong) wrong->seal(s, h);
		uint8_t pay[kSealSize];
		Encode(s, pay, sizeof(pay));
		s.sig = sign(sign_with ? *sign_with : key, SealDigest(p.take_id, pay));
		if (wrong) wrong->signature(s.sig);
		Encode(s, pay, sizeof(pay));
		put(fixed(h, pay));
		++seals;
		since = 0;
		key = next;
		keys.push_back(next);
	}
	Bytes index() const
	{
		CIndexBuilder ix;
		for (size_t i = 0; i < f.blocks.size(); ++i) {
			const SBlockHeader h = header_of(f.blocks[i]);
			ix.Block(h.type, h.flags, h.seq, h.epoch, h.t_us, f.offset(i));
		}
		Bytes out(ix.Bound());
		out.resize(ix.Finish(out.data(), out.size()));
		return out;
	}
	void finish(uint8_t reason = 1, SWrong* wrong = 0, const Bytes* other_index = 0)
	{
		const uint64_t raw_before = raw;
		const size_t at = f.end();
		Bytes ib = make_block(BT_INDEX, seq(), epoch, t, 0, other_index ? *other_index : index());
		if (wrong) wrong->index(ib);
		put(ib);
		SEndPayload e = {};
		e.reason = reason;
		e.seq = seq();
		e.t_us = t;
		e.seals = seals;
		e.raw_bytes = raw_before;
		e.chain = chain.Head();
		e.index_hash = Sha256(ib.data() + 40, ib.size() - 40);
		e.epoch = epoch;
		SBlockHeader h = fixed_header(BT_END, kEndSize);
		if (wrong) wrong->end(e, h);
		uint8_t pay[kEndSize];
		Encode(e, pay, sizeof(pay));
		e.sig = sign(key, EndDigest(p.take_id, pay));
		if (wrong) wrong->signature(e.sig);
		Encode(e, pay, sizeof(pay));
		put(fixed(h, pay));
		f.trailer.resize(16);
		EncodeTrailer(at, &f.trailer[0]);
	}
	// One second of blocks, different in every take. The FRAME block is deflated.
	void group()
	{
		const std::string own = num(seq()) + " of take " + num(p.take_id[0] * 256 + p.take_id[1]);
		add(BT_DICT, "dictionary " + own);
		add(BT_FRAME, "frame " + own + std::string(70, 'f'));
		t += kSecond;
		add(BT_EVT, "evt " + own);
	}
};

// Blocks: 0 HEAD, then per group DICT FRAME EVT SEAL, then INDEX END.
static SRecorder open_take(int groups)
{
	SRecorder r;
	r.begin();
	for (int i = 0; i < groups; ++i) {
		r.group();
		r.seal();
	}
	return r;
}
static SRecorder closed_take(int groups)
{
	SRecorder r = open_take(groups);
	r.finish();
	return r;
}

// ---------------------------------------------------------------------------------------------
// Running the check
// ---------------------------------------------------------------------------------------------

struct SMemSource : ISrmByteSource
{
	const Bytes& data;
	uint32_t reads;
	uint32_t fail_at, cancel_at;	// at this read; 0: never
	volatile long cancel;
	explicit SMemSource(const Bytes& d) : data(d), reads(0), fail_at(0), cancel_at(0), cancel(0) {}
	bool ReadAt(uint64_t offset, void* p, size_t n) override
	{
		++reads;
		if (reads == cancel_at) cancel = 1;
		if (reads == fail_at) return false;
		if (offset > data.size() || n > data.size() - offset) {
			check(false, "a read outside the file");
			return false;
		}
		if (n) memcpy(p, &data[size_t(offset)], n);
		return true;
	}
	uint64_t Size() const override { return data.size(); }
private:
	SMemSource& operator=(const SMemSource&);
};

struct SResult : IStructureOut
{
	SStructure s;
	uint32_t sealed, open;
	std::vector<SBlockRef> refs;	// the sealed ones
	bool order;
	uint64_t last;
	SResult() : s(), sealed(0), open(0), order(true), last(0) {}
	void Block(const SBlockRef& b, bool is_sealed) override
	{
		if (b.offset <= last || !b.chained || (is_sealed && open)) order = false;
		last = b.offset;
		if (is_sealed) {
			++sealed;
			refs.push_back(b);
		}
		else ++open;
	}
};

static SResult run(const Bytes& f, bool twice = true)
{
	SMemSource in(f);
	SResult r;
	memset(&r.s, 0xCC, sizeof(r.s));
	const uint32_t state = CheckStructure(in, r.s, &r, 0);
	check(state == r.s.state, "the result is the state");
	check(r.order, "blocks in file order, sealed ones first");
	check(r.s.tail_blocks == r.open && r.s.blocks == r.sealed + r.open, "the counts agree with the calls");
	if (twice) {
		SStructure alone;
		SMemSource again(f);
		check(CheckStructure(again, alone, 0, 0) == state && alone.blocks == r.s.blocks, "the same without a receiver");
	}
	return r;
}

static std::string say(const SResult& r)
{
	return " (state " + num(r.s.state) + ", altered at " + num(r.s.altered_seq) + " / " + num(r.s.altered_offset) + ", blocks "
		+ num(r.s.blocks) + ", seals " + num(r.s.seals) + ", tail " + num(r.s.tail_blocks) + ")";
}
static bool altered_at(const SFile& f, size_t seq, const std::string& what)
{
	const SResult r = run(f.bytes());
	return check(r.s.state == ST_ALTERED && r.s.altered_seq == seq && r.s.altered_offset == f.offset(seq) && !r.s.end_reason
		&& r.s.blocks == seq, what + ": altered at block " + num(seq) + say(r));
}
static bool not_closed(const SFile& f, uint32_t seals, uint32_t tail, const std::string& what)
{
	const SResult r = run(f.bytes());
	return check(r.s.state == ST_NOT_CLOSED && r.s.seals == seals && r.s.tail_blocks == tail && !r.s.end_reason,
		what + ": not closed" + say(r));
}
static bool closed(const SFile& f, const std::string& what)
{
	const SResult r = run(f.bytes());
	return check(r.s.state == ST_CLOSED && r.s.blocks == f.blocks.size() && r.sealed == r.s.blocks, what + ": closed" + say(r));
}

// ---------------------------------------------------------------------------------------------
// Good files
// ---------------------------------------------------------------------------------------------

static void test_good()
{
	const SRecorder t = closed_take(3);
	check(t.f.blocks.size() == 15 && t.f.blocks[2][6] == 1, "the test take has a deflated block");
	const SResult r = run(t.f.bytes());
	check(r.s.state == ST_CLOSED && r.s.blocks == 15 && r.s.seals == 3 && r.s.end_reason == 1 && r.s.tail_blocks == 0
		&& r.s.tail_us == 0 && r.s.last_seal_us == 3 * kSecond && r.s.sealed_end == t.f.offset(13) && r.s.head_signature == 0
		&& r.s.altered_offset == 0 && r.s.altered_seq == 0, "a closed take" + say(r));
	check(same(r.s.final_chain, t.chain.Head()) && memcmp(&r.s.prologue, &t.p, sizeof(t.p)) == 0, "chain head and prologue");
	bool ok = r.refs.size() == 15;
	for (size_t i = 0; ok && i < 15; ++i) ok = r.refs[i].offset == t.f.offset(i) && r.refs[i].h.seq == i;
	check(ok, "every block is given as sealed");

	SRecorder none;
	none.begin();
	none.finish(5);
	closed(none.f, "a take without a seal, END signed by key 0");

	SRecorder odd;
	odd.begin();
	odd.seal();
	odd.epoch = 4;
	odd.seal();
	odd.add(0x33, "a block type of a later version");
	odd.put(make_block(0x77, odd.seq(), 4, 0, 0, Bytes()));
	odd.seal();
	odd.finish();
	closed(odd.f, "groups without blocks, unknown block types");

	SRecorder slow;			// the PC was busy
	slow.begin();
	Bytes noise(1u << 20);
	for (int i = 0; i < 5; ++i) {
		RandomBytes(&noise[0], noise.size());
		slow.t += 20 * kSecond;
		slow.put(make_block(BT_WORLD, slow.seq(), 0, slow.t, 1, noise));
	}
	const SFile open = slow.f;
	slow.seal();
	slow.finish();
	closed(slow.f, "a group of 100 s and 5 MiB with its seal");
	// Without its seal the late blocks would only be dropped (review F8), but the tail passes 4 MiB at block 4.
	altered_at(open, 4, "the same group without its seal");
}

// A snapshot (D.6): a copy up to a seal, with an INDEX and an END that is signed by the key of the next seal of the
// running take. The end comes out of CBlockWriter, as P05 writes it.
struct SVecSink : ISrmByteSink
{
	Bytes d;
	bool Write(const void* p, size_t n) override
	{
		d.insert(d.end(), (const uint8_t*)p, (const uint8_t*)p + n);
		return true;
	}
	uint64_t Tell() const override { return d.size(); }
};

static void test_snapshot()
{
	SRecorder live = open_take(2);
	Bytes copy = live.f.bytes();
	{
		SVecSink tail;
		CDeflater z;
		z.Init(6);
		CBlockWriter w(tail, z);
		w.Resume(live.seq(), live.chain, live.raw);
		const Bytes ix = live.index();
		const uint64_t raw = w.RawBytes();
		check(w.Put(BT_INDEX, 1, 0, 0, live.t, 0, ix.data(), ix.size(), true), "snapshot INDEX");
		SEndPayload e = {};
		e.reason = 7;
		e.seq = w.NextSeq();
		e.t_us = live.t;
		e.seals = live.seals;
		e.raw_bytes = raw;
		e.chain = w.Chain().Head();
		e.index_hash = Sha256(&tail.d[40], header_of(tail.d).stored);
		uint8_t pay[kEndSize];
		Encode(e, pay, sizeof(pay));
		e.sig = sign(live.key, EndDigest(live.p.take_id, pay));
		Encode(e, pay, sizeof(pay));
		check(w.Put(BT_END, 1, 0, 0, live.t, 0, pay, sizeof(pay), true), "snapshot END");
		uint8_t trailer[16];
		EncodeTrailer(live.f.end(), trailer);
		tail.Write(trailer, 16);
		append(copy, tail.d);
	}
	const SResult a = run(copy);
	check(a.s.state == ST_CLOSED && a.s.end_reason == 7 && a.s.seals == 2, "the snapshot verifies" + say(a));
	not_closed(live.f, 2, 0, "the running file");
	live.group();
	live.seal();
	live.finish();
	const SResult b = run(live.f.bytes());
	check(b.s.state == ST_CLOSED && b.s.end_reason == 1 && b.s.seals == 3, "its continued original verifies" + say(b));
	bool ok = a.refs.size() == 11 && b.refs.size() == 15;
	for (size_t i = 0; ok && i < 9; ++i) ok = same(a.refs[i].chain_after, b.refs[i].chain_after);
	check(ok && !same(a.refs[9].chain_after, b.refs[9].chain_after), "both have the same chain heads up to the snapshot");
}

static void test_head_signature()
{
	const SPrivateKey release = new_key(), other = new_key();
	struct { const char* what; int tags; bool high; const char* cert; uint32_t want; bool key; } const list[] = {
		{ "a release take", 3, false, 0, 1, true },
		{ "certificate without signature", 1, false, 0, 2, true },
		{ "signature without certificate", 2, false, 0, 2, false },
		{ "signature with a high s", 3, true, 0, 2, true },
		{ "certificate without a key", 3, false, "build_id=x\n", 2, false },
		{ "certificate with a short key", 3, false, "release_key=0011\n", 2, false },
		{ "certificate with a key that is no number", 3, false, "release_key="
			"0123456789abcdefg123456789abcdef0123456789abcdef0123456789abcdef"
			"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n", 2, false },
	};
	for (const auto& c : list) {
		SRecorder t;
		t.begin(&release, c.tags, c.high, c.cert);
		t.group();
		t.seal();
		t.finish();
		const SResult r = run(t.f.bytes());
		check(r.s.state == ST_CLOSED && r.s.head_signature == c.want && same(r.s.release_key, c.key ? release.pub : SPublicKey()),
			c.what + say(r));
	}

	// Somebody rebuilds a whole take with a key of his own. The file is consistent; the release signature is not.
	SRecorder t;
	t.begin(&release);
	Bytes& head = t.f.blocks[0];
	t.key = new_key();
	const uint8_t* at = 0;
	size_t n = 0;
	CHeadReader hr;
	hr.Open(&head[40], head.size() - 40);
	hr.Find(HT_KEY0, at, n);
	memcpy(&head[size_t(at - &head[0])], t.key.pub.xy, 64);
	fix_crc(head);
	t.restart();
	t.group();
	t.seal();
	t.finish();
	SResult r = run(t.f.bytes());
	check(r.s.state == ST_CLOSED && r.s.head_signature == 2, "a rebuilt release take has no valid release signature" + say(r));

	// The same with another prologue: the signature covers it.
	SRecorder u;
	u.begin(&release);
	u.p.ordinal = 9;
	EncodePrologue(u.p, &u.f.prologue[0]);
	u.restart();
	u.finish();
	r = run(u.f.bytes());
	check(r.s.state == ST_CLOSED && r.s.head_signature == 2, "another ordinal breaks the release signature" + say(r));

	// Signed by another key than the certificate names.
	SRecorder v;
	v.begin(&release);
	Bytes& h2 = v.f.blocks[0];
	const SSignature s = sign(other, TakeDigest(v.f.prologue.data(), &h2[40], h2.size() - 40));
	memcpy(&h2[h2.size() - 64], s.rs, 64);
	fix_crc(h2);
	v.restart();
	v.finish();
	r = run(v.f.bytes());
	check(r.s.state == ST_CLOSED && r.s.head_signature == 2, "a release signature by another key" + say(r));
}

// ---------------------------------------------------------------------------------------------
// Every single bit
// ---------------------------------------------------------------------------------------------

template <class F> static void parallel(size_t n, F f)
{
	std::atomic<size_t> next(0);
	std::vector<std::thread> pool;
	const unsigned cores = std::thread::hardware_concurrency();
	for (unsigned i = 0; i < (cores > 2 ? cores - 1 : 1); ++i)
		pool.push_back(std::thread([&] { for (size_t k; (k = next++) < n;) f(k); }));
	for (auto& t : pool) t.join();
}

static void test_bit_flips()
{
	const SRecorder t = closed_take(2);
	const SFile& f = t.f;
	const Bytes good = f.bytes();
	closed(f, "the take for the bit flips");
	std::atomic<uint32_t> plain(0), clever(0);

	parallel(good.size() * 8, [&](size_t bit) {
		Bytes b = good;
		const size_t byte = bit / 8;
		b[byte] ^= uint8_t(1 << (bit % 8));
		const SResult r = run(b, false);
		const std::string where = "bit " + num(bit % 8) + " of byte " + num(byte);
		++plain;
		if (byte < 64) {
			check(r.s.state == ST_NOT_SRDM && r.s.blocks == 0, where + " (prologue)" + say(r));
			return;
		}
		const size_t i = f.block_at(byte);		// the block count for the trailer
		check(r.s.state == ST_ALTERED && r.s.altered_seq == i && r.s.altered_offset == f.offset(i), where + say(r));
	});

	// The same by somebody who makes the CRC fit. Left out: the sync word, the stored length and the CRC, which need
	// more than a new CRC to look right.
	parallel(good.size() * 8, [&](size_t bit) {
		const size_t byte = bit / 8;
		const uint8_t mask = uint8_t(1 << (bit % 8));
		if (byte < 60) {
			Bytes b = good;
			b[byte] ^= mask;
			set32(&b[60], Crc32(0, &b[0], 60));
			const SResult r = run(b, false);
			++clever;
			const bool format = byte < 12;				// magic, version, size
			const bool unused = byte < 16 || byte >= 52;	// flags and reserved bytes
			check(format ? r.s.state == ST_NOT_SRDM : r.s.state == ST_ALTERED && r.s.altered_seq == (unused ? 0u : 4u)
				&& r.s.altered_offset == (unused ? 0 : f.offset(4)), "prologue byte " + num(byte) + " with a good CRC" + say(r));
			return;
		}
		const size_t i = f.block_at(byte);
		if (byte < 64 || i == f.blocks.size()) return;
		const size_t in = byte - f.offset(i);
		if (in < 4 || (in >= 24 && in < 28) || (in >= 36 && in < 40)) return;
		SFile c = f;
		c.blocks[i][in] ^= mask;
		fix_crc(c.blocks[i]);
		const SResult r = run(c.bytes(), false);
		++clever;
		// At the block itself when its header is impossible, else at the signature that covers it. A SEAL under
		// another type number is an ordinary block of a longer group, and an INDEX leaves an END without an INDEX.
		const bool renamed = in == 4 && (f.type(i) == BT_SEAL || f.type(i) == BT_INDEX);
		const size_t proof = f.proof_of(renamed ? i + 1 : i);
		check(r.s.state == ST_ALTERED && (r.s.altered_seq == i || r.s.altered_seq == proof)
			&& r.s.altered_offset == f.offset(r.s.altered_seq),
			"bit " + num(bit % 8) + " of byte " + num(in) + " of block " + num(i) + " with a good CRC" + say(r));
	});
	printf("bit flips: %u plain, %u with a good CRC, file of %u bytes\n", plain.load(), clever.load(), unsigned(good.size()));

	// A file without END, with a tail. A flip in the tail is seen too, with one exception: a larger stored length of
	// the last block looks like the half block that a crash leaves. That block was not proven before either.
	SRecorder o = open_take(1);
	o.add(BT_EVT, "tail 1");
	o.add(BT_FRAME, std::string(90, 'x'));
	const Bytes open = o.f.bytes();
	not_closed(o.f, 1, 2, "a take with a tail");
	std::atomic<uint32_t> torn(0);
	parallel((open.size() - 64) * 8, [&](size_t bit) {
		Bytes b = open;
		const size_t byte = 64 + bit / 8;
		b[byte] ^= uint8_t(1 << (bit % 8));
		const SResult r = run(b, false);
		const size_t i = o.f.block_at(byte), last = o.f.blocks.size() - 1;
		const size_t in = byte - o.f.offset(i);
		const bool exempt = i == last && in >= 24 && in < 28 && r.s.state == ST_NOT_CLOSED;
		if (exempt) ++torn;
		check(exempt ? r.s.blocks == last && r.s.tail_blocks == 1 && r.s.seals == 1
			: r.s.state == ST_ALTERED && r.s.altered_seq == i, "open file, byte " + num(byte) + say(r));
	});
	check(torn > 0 && torn < 32, "the exception is one field");
}

// ---------------------------------------------------------------------------------------------
// Blocks removed, swapped, doubled, inserted
// ---------------------------------------------------------------------------------------------

// What somebody without the keys can do: numbers, chain heads, counts, hashes and CRC are made to fit again. The
// signatures stay, or are made with a key of his own.
static void relink(SFile& f, const SPrivateKey* own)
{
	CChain chain;
	chain.Start(f.prologue.data());
	uint32_t since = 0, seals = 0;
	uint64_t raw = 0;
	size_t index = 0;
	for (size_t i = 0; i < f.blocks.size(); ++i) {
		Bytes& b = f.blocks[i];
		set32(&b[8], uint32_t(i));
		++since;
		if (b[4] == BT_SEAL) {
			SSealPayload s;
			Decode(&b[40], kSealSize, s);
			s.index = seals++;
			s.blocks = since - 1;
			s.chain = chain.Head();
			s.seq = uint32_t(i);
			if (own) s.next_key = own->pub;
			Encode(s, &b[40], kSealSize);
			if (own) s.sig = sign(*own, SealDigest(&f.prologue[16], &b[40]));
			Encode(s, &b[40], kSealSize);
			since = 0;
		}
		if (b[4] == BT_INDEX) index = i;
		if (b[4] == BT_END) {
			SEndPayload e;
			Decode(&b[40], kEndSize, e);
			e.seq = uint32_t(i);
			e.seals = seals;
			e.raw_bytes = raw;
			e.chain = chain.Head();
			e.index_hash = Sha256(&f.blocks[index][40], f.blocks[index].size() - 40);
			Encode(e, &b[40], kEndSize);
			if (own) e.sig = sign(*own, EndDigest(&f.prologue[16], &b[40]));
			Encode(e, &b[40], kEndSize);
		}
		fix_crc(b);
		chain.Add(&b[0], b.data() + 40, b.size() - 40);
		if (b[4] != BT_INDEX) raw += header_of(b).raw;
	}
	if (!f.trailer.empty()) EncodeTrailer(f.offset(index), &f.trailer[0]);
}

static void test_moved_blocks()
{
	const SRecorder t = closed_take(3), other = closed_take(3);
	const SPrivateKey own = new_key();
	const SFile& f = t.f;
	const size_t n = f.blocks.size();
	{
		SFile c = f;
		relink(c, 0);
		check(c.bytes() == f.bytes(), "relinking an unchanged take changes nothing");
	}
	for (size_t i = 0; i < n; ++i) {
		const std::string at = " block " + num(i);
		const bool self_signed = f.type(i) == BT_SEAL || f.type(i) == BT_END;
		SFile c = f;
		c.blocks.erase(c.blocks.begin() + i);
		altered_at(c, i, "removed" + at);

		c = f;
		c.blocks.insert(c.blocks.begin() + i, f.blocks[i]);
		altered_at(c, i + 1, "doubled" + at);

		c = f;
		c.blocks.insert(c.blocks.begin() + i, other.f.blocks[i]);
		altered_at(c, self_signed ? i : i + 1, "a block of another take before" + at);

		c = f;
		c.blocks[i] = other.f.blocks[i];
		// HEAD of another take names a key that does not fit the first seal. INDEX may be the same in both.
		if (c.blocks[i] != f.blocks[i]) altered_at(c, f.proof_of(i), "a block of another take in place of" + at);
		else check(f.type(i) == BT_INDEX, "the two takes differ in" + at);

		if (i + 1 < n) {
			c = f;
			std::swap(c.blocks[i], c.blocks[i + 1]);
			altered_at(c, i, "swapped with the next one:" + at);
		}

		// The same, done carefully. Found at the next signature, or where the order of the blocks is impossible.
		for (int kind = 0; kind < 3; ++kind)
			for (int resign = 0; resign < 2; ++resign) {
				c = f;
				if (kind == 0) c.blocks.erase(c.blocks.begin() + i);
				if (kind == 1) c.blocks.insert(c.blocks.begin() + i, f.blocks[i]);
				if (kind == 2) {
					if (i + 1 == n) continue;
					std::swap(c.blocks[i], c.blocks[i + 1]);
				}
				relink(c, resign ? &own : 0);
				const SResult r = run(c.bytes());
				size_t next = i;
				while (next < c.blocks.size() && c.type(next) != BT_SEAL && c.type(next) != BT_END) ++next;
				// A signature made with the own key may fail already at the first seal of the file.
				check(r.s.state == ST_ALTERED && (resign || r.s.altered_seq >= i) && r.s.altered_seq <= next + 1,
					"relinked, kind " + num(kind) + (resign ? " and signed," : ",") + at + say(r));
			}
	}

	// Whole groups: blocks 5 to 8 are the second one.
	SFile c = f;
	c.blocks.erase(c.blocks.begin() + 5, c.blocks.begin() + 9);
	altered_at(c, 5, "a whole group removed");
	relink(c, 0);
	altered_at(c, 8, "a whole group removed, relinked");
	c = f;
	std::swap_ranges(c.blocks.begin() + 5, c.blocks.begin() + 9, c.blocks.begin() + 9);
	altered_at(c, 5, "two groups swapped");
	relink(c, 0);
	altered_at(c, 8, "two groups swapped, relinked");
	c = f;
	for (size_t i = 5; i < 9; ++i) c.blocks[i] = other.f.blocks[i];
	altered_at(c, 8, "a group of another take");
	c = f;
	c.blocks.erase(c.blocks.begin() + 9, c.blocks.begin() + 13);
	relink(c, 0);
	altered_at(c, 10, "the last group removed, INDEX and END moved up");
}

// ---------------------------------------------------------------------------------------------
// Cut files and what may be put behind a cut
// ---------------------------------------------------------------------------------------------

static void test_cuts()
{
	const SRecorder t = closed_take(2);
	const SFile& f = t.f;
	const Bytes good = f.bytes();
	parallel(good.size(), [&](size_t n) {
		const SResult r = run(Bytes(good.begin(), good.begin() + n), false);
		if (n < 64) {
			check(r.s.state == ST_NOT_SRDM, "cut to " + num(n) + say(r));
			return;
		}
		const size_t whole = f.block_at(n);
		uint32_t seals = 0;
		size_t behind = 0;
		for (size_t i = 0; i < whole; ++i)
			if (f.type(i) == BT_SEAL) {
				++seals;
				behind = i + 1;
			}
		const SSha256 none = {};
		check(r.s.state == ST_NOT_CLOSED && r.s.blocks == whole && r.s.seals == seals && r.s.tail_blocks == whole - behind
			&& r.s.last_seal_us == seals * kSecond && r.s.sealed_end == (seals ? f.offset(behind) : 0) && r.s.end_reason == 0
			&& r.s.tail_us <= kSecond && same(r.s.final_chain, none), "cut to " + num(n) + " bytes" + say(r));
	});
}

static void test_tail()
{
	not_closed(open_take(2).f, 2, 0, "cut behind a seal");		// 9 blocks, the last seal at 2 s
	{
		SRecorder r = open_take(2);
		r.t += 300000;
		r.add(BT_EVT, "TIMER finish at a better time");
		const SResult s = run(r.f.bytes());
		check(s.s.state == ST_NOT_CLOSED && s.s.tail_blocks == 1 && s.s.tail_us == 300000 && s.sealed == 9 && s.open == 1,
			"a forged finish behind the cut is tail, not proven" + say(s));
		r.t -= 200000;
		r.add(BT_FRAME, "a record from before the finish, behind the seal");
		const SResult b = run(r.f.bytes());
		check(b.s.state == ST_NOT_CLOSED && b.s.tail_us == 300000 && b.s.tail_dropped == 0,
			"the length of the tail is that of its latest block" + say(b));
		SRecorder at_seal = r;
		at_seal.t = 2 * kSecond;
		at_seal.add(BT_EVT, "a block at the time of the seal");
		not_closed(at_seal.f, 2, 3, "a tail block may start at the time of the seal");
		// The writer opens every group at the time of the seal before it: an earlier block was put there (review F1).
		SRecorder before = r;
		before.t = 2 * kSecond - 1;
		before.add(BT_EVT, "TIMER finish from inside the sealed part");
		altered_at(before.f, 11, "a tail block before the last seal");
		set32(&r.f.blocks[9][8], 8);
		fix_crc(r.f.blocks[9]);
		altered_at(r.f, 9, "a tail block with a wrong number");
	}
	// 1.5 s and 4 MiB.
	{
		SRecorder r = open_take(2);
		r.add(BT_EVT, "x");
		r.t += 1500000;
		r.add(BT_EVT, "y");
		not_closed(r.f, 2, 2, "a tail of 1.5 s");
		r.t += 1;
		r.add(BT_EVT, "z");
		// An honest group can be longer than 1.5 s (a stalled disk write, then torn): such blocks are left out, the
		// file is not altered (review F8).
		const SResult s = run(r.f.bytes());
		check(s.s.state == ST_NOT_CLOSED && s.s.tail_blocks == 2 && s.open == 2 && s.s.tail_us == 1500000 && s.s.tail_dropped == 1
			&& s.s.blocks == 11, "a tail of 1.5 s and 1 us: the late block is dropped and counted" + say(s));
		SRecorder late_then_early = r;
		late_then_early.t = 2 * kSecond - 1;
		late_then_early.add(BT_EVT, "early");
		altered_at(late_then_early.f, 12, "a block before the seal also behind a late one");
		r.seal();
		not_closed(r.f, 3, 0, "the same with a seal");
		SRecorder far_away = open_take(2);
		far_away.t = UINT64_MAX;
		far_away.add(BT_EVT, "z");
		const SResult f = run(far_away.f.bytes());
		check(f.s.state == ST_NOT_CLOSED && f.s.tail_blocks == 0 && f.s.tail_dropped == 1 && f.s.blocks == 9,
			"a tail at the end of time is dropped" + say(f));
		SRecorder none;
		none.begin();
		none.t = 1500001;
		none.add(BT_EVT, "x");
		const SResult n = run(none.f.bytes());
		check(n.s.state == ST_NOT_CLOSED && n.s.tail_blocks == 1 && n.s.tail_dropped == 1,
			"the limit counts from 0 when there is no seal" + say(n));
	}
	{
		SRecorder r = open_take(2);
		Bytes noise((2u << 20) - 40);
		RandomBytes(&noise[0], noise.size());
		r.put(make_block(BT_WORLD, r.seq(), 0, r.t, 1, noise));
		SRecorder more = r;
		r.put(make_block(BT_WORLD, r.seq(), 0, r.t, 1, noise));
		not_closed(r.f, 2, 2, "a tail of 4 MiB");
		r.f.trailer.assign(1, 'S');		// the first byte of a next block
		altered_at(r.f, 11, "a tail of 4 MiB and the beginning of a block");
		noise.push_back(7);
		more.put(make_block(BT_WORLD, more.seq(), 0, more.t, 1, noise));
		altered_at(more.f, 10, "a tail of 4 MiB and 1 byte");
	}
	// Half a block at the end.
	{
		const SRecorder r = open_take(2);
		const Bytes next = make_block(BT_EVT, r.seq(), 0, r.t, 1, Bytes(50, 'e'));
		SFile c = r.f;
		for (size_t n = 1; n < next.size(); ++n) {
			c.trailer.assign(next.begin(), next.begin() + n);
			not_closed(c, 2, 0, num(n) + " bytes of a next block");
		}
		const Bytes half(next.begin(), next.begin() + 45);
		c.trailer = half;
		c.trailer[8] ^= 1;
		altered_at(c, 9, "half a block with a wrong number");
		for (uint8_t type : { BT_HEAD, BT_END, BT_INDEX, BT_SEAL }) {
			c.trailer = half;
			c.trailer[4] = type;		// the record count 1 is wrong for INDEX and SEAL
			altered_at(c, 9, "half a block that cannot stand there, type " + num(type));
		}
		c.trailer = half;
		append(c.trailer, make_block(BT_EVT, 10, 0, r.t, 1, Bytes(3, 'e')));
		altered_at(c, 9, "half a block with a good one behind it");
		c.trailer = half;
		c.trailer[0] ^= 1;
		altered_at(c, 9, "half a block without the sync word");
	}
	// Zero bytes at the end, as a power loss leaves them: a cut, no alteration (E.11).
	{
		const SRecorder r = open_take(2);
		SFile c = r.f;
		for (size_t n : { 1, 3, 39, 40, 41, 300, 4096, 4097, 100000 }) {
			c.trailer.assign(n, 0);
			not_closed(c, 2, 0, num(n) + " zero bytes at the end");
		}
		SRecorder t = open_take(2);
		t.add(BT_EVT, "tail");
		c = t.f;
		c.trailer.assign(5000, 0);
		not_closed(c, 2, 1, "zero bytes behind a tail block");
		c.trailer[4999] = 1;
		altered_at(c, 10, "zero bytes and one byte that is not zero");
		c.trailer.assign(5000, 0);
		c.trailer[0] = 1;
		altered_at(c, 10, "one byte that is not zero, then zero bytes");
		SRecorder ix = open_take(2);
		ix.put(make_block(BT_INDEX, ix.seq(), 0, ix.t, 0, ix.index()));
		c = ix.f;
		c.trailer.assign(200, 0);
		not_closed(c, 2, 1, "zero bytes behind an INDEX without END");
		// The tail limit of 4 MiB counts them.
		c = r.f;
		c.trailer.assign((4u << 20) - (c.end() - c.offset(9)), 0);
		not_closed(c, 2, 0, "zero bytes up to 4 MiB behind the seal");
		c.trailer.push_back(0);
		altered_at(c, 9, "zero bytes past 4 MiB behind the seal");
		SRecorder none;
		none.begin();
		c = none.f;
		c.trailer.assign(1000, 0);
		not_closed(c, 0, 1, "zero bytes behind HEAD");
	}
}

static void test_forged_ends()
{
	const SPrivateKey own = new_key();
	const Bytes lie(200, 'L');
	// Cut behind a seal, then an end made by somebody without the key.
	{
		SRecorder r = open_take(2);
		r.seal(0, &own);
		altered_at(r.f, 9, "a seal by a foreign key");
		r = open_take(2);
		const SPrivateKey before = r.keys[1];
		r.seal(0, &before);
		altered_at(r.f, 9, "a seal by the key of the seal before");
		r = open_take(2);
		r.key = own;
		r.finish(1, 0, &lie);
		altered_at(r.f, 10, "INDEX and END by a foreign key");
		SFile c = r.f;
		c.blocks.pop_back();
		altered_at(c, 10, "a forged INDEX and a trailer, no END");
		c.trailer.clear();
		const SResult s = run(c.bytes());
		check(s.s.state == ST_NOT_CLOSED && s.sealed == 9 && s.open == 1 && s.s.seals == 2, "a forged INDEX alone is tail, not proven" + say(s));
		c = r.f;
		c.blocks.resize(9);
		altered_at(c, 9, "a trailer behind a seal");
		c.trailer.clear();
		c.blocks.push_back(make_block(BT_EVT, 9, 0, 2 * kSecond, 1, Bytes(3, 'e')));
		c.blocks.push_back(make_block(BT_INDEX, 10, 0, 2 * kSecond, 0, lie));
		altered_at(c, 10, "INDEX behind a group without a seal");
	}
	// The same rule for somebody with the key: the last group is always closed by a SEAL.
	{
		SRecorder r = open_take(2);
		r.group();
		r.finish();
		altered_at(r.f, 12, "INDEX behind an open group");
		// F-01d (doubt of P09b): the blocks of the open group are never given as sealed, so no rule sees them.
		const SResult o = run(r.f.bytes());
		check(o.sealed == 9 && o.open == 3, "the open group before INDEX is given as tail" + say(o));
		SRecorder s;
		s.begin();
		s.add(BT_EVT, "x");
		s.finish();
		altered_at(s.f, 2, "INDEX behind an open first group");
		s = SRecorder();
		s.begin();
		s.put(make_block(0x77, s.seq(), 0, 0, 0, Bytes()));
		s.finish();
		altered_at(s.f, 2, "INDEX behind HEAD and an empty block of a later version");
		// A take whose only group is sealed: INDEX behind that SEAL, not behind HEAD.
		s = SRecorder();
		s.begin();
		s.seal();
		s.finish();
		closed(s.f, "HEAD, SEAL, INDEX, END");
		r = open_take(2);
		r.put(make_block(BT_INDEX, r.seq(), 0, r.t, 0, r.index()));
		r.finish();
		altered_at(r.f, 10, "a second INDEX behind the first");
		r = open_take(1);
		r.group();
		r.seal();
		r.add(BT_LEDGER, "ledger");
		r.add(BT_EVT, "evt");
		r.finish();
		altered_at(r.f, 11, "INDEX behind a LEDGER and an EVT block after the last seal");
	}
	// INDEX of a closed take.
	{
		const SRecorder t = closed_take(2);
		const uint32_t ix = 9;
		SFile c = t.f;
		c.blocks[ix] = make_block(BT_INDEX, ix, 0, t.t, 0, lie);
		EncodeTrailer(c.offset(ix), &c.trailer[0]);
		altered_at(c, ix, "a forged INDEX in a closed take");
		const SResult r = run(c.bytes());
		check(r.sealed == ix && r.open == 0, "the forged INDEX is not given out");
		for (size_t at : { 5, 7, 16, 32 }) {		// version, flags, time, record count
			c = t.f;
			c.blocks[ix][at] ^= 2;
			fix_crc(c.blocks[ix]);
			altered_at(c, ix, "INDEX header byte " + num(at));
		}
		c = t.f;
		c.blocks.insert(c.blocks.begin() + ix + 1, make_block(BT_EVT, 10, 0, t.t, 1, lie));
		altered_at(c, 10, "a block between INDEX and END");
	}
	// Behind a closed take, and its trailer.
	{
		const SRecorder t = closed_take(1);
		const uint32_t n = t.seq();
		const Bytes good = t.f.bytes();
		auto behind = [&](const Bytes& b, uint64_t offset, const std::string& what) {
			const SResult r = run(b);
			check(r.s.state == ST_ALTERED && r.s.altered_seq == n && r.s.altered_offset == offset && r.s.blocks == n, what + say(r));
		};
		const Bytes more[] = { Bytes(1, 0), make_block(BT_EVT, n, 0, t.t, 1, lie), t.f.trailer, good };
		for (const Bytes& m : more) {
			Bytes b = good;
			append(b, m);
			behind(b, good.size(), num(m.size()) + " bytes behind the trailer");
		}
		for (uint64_t offset : { uint64_t(0), uint64_t(t.f.offset(n - 1)), uint64_t(t.f.offset(n - 2) + 1), uint64_t(UINT64_MAX) }) {
			Bytes b = good;
			EncodeTrailer(offset, &b[b.size() - 16]);
			behind(b, t.f.end(), "a trailer with the wrong offset " + num(offset));
		}
		for (size_t k = 1; k < 16; ++k) {
			Bytes b(good.begin(), good.end() - 16 + k);
			b.back() ^= 0x10;
			behind(b, t.f.end(), "a wrong beginning of a trailer, bytes " + num(k));
		}
	}
}

// ---------------------------------------------------------------------------------------------
// A recorder with the right key that breaks one rule
// ---------------------------------------------------------------------------------------------

struct SWrongField : SWrong
{
	int which;
	explicit SWrongField(int w) : which(w) {}
	void seal(SSealPayload& s, SBlockHeader& h) override
	{
		if (which == 0) ++s.index;
		if (which == 1) ++s.blocks;
		if (which == 2) s.chain.b[31] ^= 1;
		if (which == 3) ++s.t_us;
		if (which == 4) ++s.seq;
		if (which == 5) ++s.epoch;
		header(h);
	}
	void index(Bytes& b) override
	{
		if (which == 15) b[5] = 2;		// version
		if (which == 16) b[7] = 1;		// flags
		if (which == 17) b[32] = 1;		// record count
		fix_crc(b);
	}
	void end(SEndPayload& e, SBlockHeader& h) override
	{
		if (which == 0) ++e.seals;
		if (which == 1) ++e.raw_bytes;
		if (which == 2) e.chain.b[31] ^= 1;
		if (which == 3) ++e.t_us;
		if (which == 4) ++e.seq;
		if (which == 5) ++e.epoch;
		if (which == 14) e.index_hash.b[0] ^= 1;
		header(h);
	}
	void header(SBlockHeader& h) const
	{
		if (which == 6) h.version = 2;
		if (which == 7) h.codec = 1;
		if (which == 8) h.flags = 1;
		if (which == 9) h.records = 1;
		if (which == 10) ++h.epoch;
		if (which == 11) ++h.t_us;
		if (which == 12) h.stored = h.raw = h.stored - 1;
	}
	void signature(SSignature& s) override { if (which == 13) make_high(s); }
};

static void test_wrong_fields()
{
	for (int w = 0; w <= 17; ++w) {
		SWrongField wrong(w);
		if (w < 14) {
			SRecorder r = open_take(2);
			r.group();
			r.seal(&wrong);
			r.group();
			r.seal();
			r.finish();
			altered_at(r.f, 12, "a seal with wrong field " + num(w));
		}
		SRecorder e = open_take(2);
		e.finish(1, &wrong);
		// A signed END that names another chain head or hash than the INDEX in the file has: the INDEX does not fit.
		altered_at(e.f, w == 2 || w >= 14 ? 9 : 10, "an INDEX or END with wrong field " + num(w));
	}

	for (size_t at : { 5, 7, 8, 32 }) {		// version, flags, number, record count
		SRecorder r;
		r.begin();
		r.f.blocks[0][at] ^= 2;
		fix_crc(r.f.blocks[0]);
		r.restart();
		r.finish();
		if (at == 5) closed(r.f, "a HEAD of a later version is still checked");
		else altered_at(r.f, 0, "HEAD header byte " + num(at));
	}
	const Bytes heads[] = { make_block(BT_HEAD, 0, 0, 0, 0, Bytes(6, 0)), make_block(BT_HEAD, 0, 0, 0, 0, Bytes(5, 9)),
		make_block(BT_EVT, 0, 0, 0, 0, Bytes(5, 9)), make_block(BT_SEAL, 0, 0, 0, 0, Bytes(256, 0)) };
	for (const Bytes& h : heads) {
		SRecorder r;
		r.begin();
		r.f.blocks[0] = h;			// no key 0, no list, no HEAD
		r.restart();
		r.finish();
		altered_at(r.f, 0, "a file that begins with no proper HEAD");
	}
	for (size_t n : { 63, 64, 65 }) {
		SRecorder r;
		r.begin();
		uint8_t buf[256];
		uint8_t key[65] = {};
		memcpy(key, r.key.pub.xy, 64);
		CHeadWriter w;
		w.Begin(buf, sizeof(buf));
		w.Bin(HT_KEY0, key, n);
		w.Bin(HT_SIGNATURE, key, 10);
		r.f.blocks[0] = make_block(BT_HEAD, 0, 0, 0, 0, Bytes(buf, buf + w.Size()));
		r.restart();
		r.finish();
		if (n != 64) altered_at(r.f, 0, "key 0 of " + num(n) + " bytes");
		else if (closed(r.f, "a HEAD with a short signature"))
			check(run(r.f.bytes()).s.head_signature == 2, "a short signature is invalid");
	}
	SRecorder two;
	two.begin();
	Bytes again = two.f.blocks[0];
	again[8] = 1;
	fix_crc(again);
	two.put(again);
	two.seal();
	two.finish();
	altered_at(two.f, 1, "a second HEAD");

	// Everything signed as it should be, but the prologue has bits that no recorder sets.
	for (size_t at : { 12, 52, 59 }) {
		SRecorder r;
		r.begin();
		r.f.prologue[at] = 1;
		set32(&r.f.prologue[60], Crc32(0, &r.f.prologue[0], 60));
		r.restart();
		r.finish();
		const SResult s = run(r.f.bytes());
		check(s.s.state == ST_ALTERED && s.s.altered_seq == 0 && s.s.altered_offset == 0, "prologue byte " + num(at) + say(s));
	}
}

// A changed copy of a take, sealed again by somebody who has no key of the take, or only the latest one.
static void test_resealed()
{
	const SPrivateKey own = new_key();
	for (size_t from = 0; from < 3; ++from) {
		SRecorder r;
		r.begin();
		for (size_t i = 0; i < 3; ++i) {
			r.group();
			if (i == from) r.key = own;
			r.seal();
		}
		r.finish();
		altered_at(r.f, 4 + 4 * from, "sealed with foreign keys from seal " + num(from));
	}
	SFile c = closed_take(3).f;
	relink(c, &own);
	altered_at(c, 4, "the whole take sealed again, HEAD kept");

	// The ratchet: the key that is live after seal 1 was copied out of the process. It signs what follows...
	SRecorder r = open_take(2);
	const SPrivateKey live = r.key;
	r.f.blocks[2][45] ^= 1;			// ...but a change in the first group would need key 0, or key 1 for the second seal
	fix_crc(r.f.blocks[2]);
	altered_at(r.f, 4, "a change behind a live key");
	relink(r.f, &live);
	altered_at(r.f, 4, "a change sealed again with the live key");
}

// ---------------------------------------------------------------------------------------------
// Limits, failing disks, cancel, no demo at all
// ---------------------------------------------------------------------------------------------

static void test_limits()
{
	const uint32_t most = (4u << 20) / 40;		// blocks without content that fit into a tail
	for (uint32_t extra = 0; extra < 2; ++extra) {
		SRecorder r = open_take(2);
		Bytes f = r.f.bytes();
		const size_t stop = f.size() + size_t(most) * 40;
		uint32_t seq = r.seq();
		for (uint32_t i = 0; i < most + extra; ++i) {
			const Bytes b = make_block(BT_EVT, seq++, 0, r.t, 0, Bytes());
			append(f, b);
			r.chain.Add(&b[0], 0, 0);
		}
		const SResult open = run(f);
		SSealPayload p = {};
		p.index = 2;
		p.blocks = most + extra;
		p.chain = r.chain.Head();
		p.t_us = r.t;
		p.next_key = new_key().pub;
		p.seq = seq;
		SBlockHeader h = r.fixed_header(BT_SEAL, kSealSize);
		h.seq = seq;
		uint8_t pay[kSealSize];
		Encode(p, pay, sizeof(pay));
		p.sig = sign(r.key, SealDigest(r.p.take_id, pay));
		Encode(p, pay, sizeof(pay));
		append(f, SRecorder::fixed(h, pay));
		const SResult sealed = run(f);
		if (!extra) {
			check(open.s.state == ST_NOT_CLOSED && open.s.tail_blocks == most, "a tail of as many blocks as fit" + say(open));
			check(sealed.s.state == ST_NOT_CLOSED && sealed.s.seals == 3 && sealed.s.tail_blocks == 0, "and with a seal" + say(sealed));
		}
		else {
			check(open.s.state == ST_ALTERED && open.s.altered_offset == stop, "one block too many for a tail" + say(open));
			check(sealed.s.state == ST_ALTERED && sealed.s.altered_offset == stop, "one block too many for a group" + say(sealed));
		}
	}
}

static void test_io()
{
	const SRecorder t = closed_take(2);
	const Bytes good = t.f.bytes();
	std::vector<Bytes> files(3, good);
	files[1].resize(good.size() - 20);			// half an END
	files[2][t.f.offset(3) + 41] ^= 1;			// damage
	const uint32_t state[3] = { ST_CLOSED, ST_NOT_CLOSED, ST_ALTERED };
	SStructure s;
	for (size_t k = 0; k < files.size(); ++k) {
		SMemSource all(files[k]);
		check(CheckStructure(all, s, 0, &all.cancel) == state[k], "file " + num(k) + " without a fault");
		check(all.reads > 10, "file " + num(k) + " is read");
		for (uint32_t i = 1; i <= all.reads; ++i) {
			SMemSource in(files[k]);
			in.fail_at = i;
			check(CheckStructure(in, s, 0, 0) == ST_IO && s.state == ST_IO, "file " + num(k) + ", read " + num(i) + " fails");
			SMemSource c(files[k]);
			c.cancel_at = i;
			const uint32_t got = CheckStructure(c, s, 0, &c.cancel);
			check(i < all.reads ? got == ST_CANCELLED : got == state[k] || got == ST_CANCELLED,
				"file " + num(k) + ", cancelled at read " + num(i));
		}
	}
	SMemSource c(files[0]);
	c.cancel = 1;
	check(CheckStructure(c, s, 0, &c.cancel) == ST_CANCELLED && c.reads == 0, "cancelled before the start");

	struct SStop : IStructureOut
	{
		volatile long cancel;
		int calls;
		void Block(const SBlockRef&, bool) override { cancel = 1; ++calls; }
	} stop;
	stop.cancel = 0;
	stop.calls = 0;
	SMemSource d(files[0]);
	check(CheckStructure(d, s, &stop, &stop.cancel) == ST_CANCELLED && stop.calls == 5, "cancelled by the receiver after one group");

	for (size_t n : { 0, 1, 63, 64, 5000 }) {
		const SResult r = run(Bytes(n, 'S'));
		check(r.s.state == ST_NOT_SRDM && r.s.blocks == 0 && r.s.prologue.ordinal == 0, num(n) + " bytes that are no demo");
	}
	SFile only;
	only.prologue = t.f.prologue;
	not_closed(only, 0, 0, "a prologue and nothing else");
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	test_good();
	test_snapshot();
	test_head_signature();
	test_bit_flips();
	test_moved_blocks();
	test_cuts();
	test_tail();
	test_forged_ends();
	test_wrong_fields();
	test_resealed();
	test_limits();
	test_io();
	printf("%d checks, %d failed\n%s\n", g_checks.load(), g_failed.load(), g_failed ? "FAILED" : "all ok");
	return g_failed ? 1 : 0;
}
