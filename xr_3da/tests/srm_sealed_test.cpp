// Standalone unit test of srm_demo/format/SrmSealed, srm_demo/rec/SrmEncSealed and SrmSealedSource (not part of any vcxproj). From Git Bash
// at the root of the repository, plain and with the arithmetic of the game:
//
//   D=../srm_demo; F="$D/rec/SrmEncSealed.cpp $D/rec/SrmRing.cpp $D/rec/SrmWriter.cpp $D/rec/SrmSanitise.cpp $D/rec/SrmTakeFiles.cpp"
//   F="$F $D/rec/SrmSealedSource.cpp $D/rec/SrmLedgerClass.cpp $D/rec/SrmArchive.cpp"
//   F="$F $D/rec/SrmTakeMachine.cpp $D/format/SrmSealed.cpp $D/format/SrmSealedItems.cpp $D/format/SrmContainer.cpp $D/format/SrmCodec.cpp $D/format/SrmRecords.cpp"
//   F="$F $D/format/SrmIndex.cpp $D/format/SrmDeflate.cpp $D/crypto/SrmSha256.cpp $D/crypto/SrmCryptoCng.cpp $D/crypto/SrmSeal.cpp"
//   F="$F ../../libraries/Release/srm_zlib.lib"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_sealed_test /O2 /MD $F"
//   ... and the same line with /arch:SSE /fp:fast /DSRM_TEST_X87_24
//
// The encoder runs through CGroupOut without a writer thread. What it wrote is opened again with the private half of a key
// of the test, by a reader of its own that checks every rule of the stream. With the environment variable SRM_SEAL_KEY_FILE
// (a text file with the private half of the key of this build) a stream for that key is opened too.
#include "srm_demo/rec/SrmEncSealed.h"
#include "srm_demo/rec/SrmSealedPush.h"
#include "srm_demo/rec/SrmSealedSource.h"
#include "srm_demo/format/SrmSealedItems.h"

#if defined(_WINDOWS_) || defined(_WINDEF_)
#error a header of the sealed stream includes a Windows header
#endif

#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <chrono>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace srmd;
typedef std::vector<uint8_t> Bytes;

static uint64_t now_us()
{
	return (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

static int g_fail = 0, g_checks = 0;

static bool check(bool ok, const std::string& what)
{
	++g_checks;
	if (!ok && ++g_fail < 60) printf("FAIL: %s\n", what.c_str());
	return ok;
}
static void eq(uint64_t got, uint64_t want, const std::string& what)
{
	check(got == want, what + ": " + std::to_string(got) + ", expected " + std::to_string(want));
}
static Bytes noise(size_t n) { Bytes b(n); RandomBytes(b.data(), n); return b; }
static bool holds(const void* memory, size_t n, const void* what, size_t m)
{
	const uint8_t* const p = (const uint8_t*)memory;
	for (size_t i = 0; i + m <= n; ++i) if (!memcmp(p + i, what, m)) return true;
	return false;
}

// ---------------------------------------------------------------------------------------------
// Reading a stream
// ---------------------------------------------------------------------------------------------

struct SRec { uint64_t t; uint8_t type; Bytes body; int group; };
struct SPiece { uint16_t type, version; bool more; uint64_t t; Bytes bytes; };
struct SBundle { uint32_t number; uint64_t t; size_t plain; std::vector<SPiece> items; };
struct SStream
{
	bool good = false;
	std::string why;
	SSealedOpen open;
	STakeKeys keys;
	std::vector<SBundle> bundles;
	std::set<std::string> nonces;		// key and nonce of every piece
	bool twice = false;

	// The items with their pieces joined.
	std::vector<SPiece> joined() const
	{
		std::vector<SPiece> out;
		std::map<int, size_t> open_at;
		for (const SBundle& b : bundles)
		{
			for (const SPiece& p : b.items)
			{
				const auto at = open_at.find(p.type);
				if (at == open_at.end()) out.push_back(p);
				else
				{
					SPiece& to = out[at->second];
					check(to.version == p.version && to.t == p.t, "the pieces of an item have one head");
					to.bytes.insert(to.bytes.end(), p.bytes.begin(), p.bytes.end());
					to.more = p.more;
				}
				if (at == open_at.end() && p.more) open_at[p.type] = out.size() - 1;
				if (at != open_at.end() && !p.more) open_at.erase(at);
			}
		}
		return out;
	}
};

// gaps: numbers may be left out.
static SStream read(const std::vector<SRec>& recs, const CAgreementKey& key, const uint8_t take[16], const SSha256& head, bool gaps = false)
{
	SStream s;
	auto bad = [&](const std::string& why) { s.why = why; return s; };
	if (recs.empty() || recs[0].type != SEALED_OPEN || !Decode(recs[0].body.data(), recs[0].body.size(), s.open)) return bad("no OPEN");
	if (s.open.version != kSealedVersion) return bad("version");
	if (s.open.status) { s.good = recs.size() == 1; return s; }
	const SSealKeyId id = SealKeyId(key.Public());
	if (memcmp(id.b, s.open.key_id, 8)) return bad("another key");
	SPublicKey e;
	memcpy(e.xy, s.open.ephemeral, 64);
	if (!OpenTakeKeys(key, take, e, s.keys)) return bad("agreement");
	SSha256 state = SealStateFirst(take, head);
	int64_t last = -1;
	CInflater z;
	for (size_t i = 1; i < recs.size();)
	{
		SSealedTwin t;
		if (recs[i].type != SEALED_TWIN || !Decode(recs[i].body.data(), recs[i].body.size(), t)) return bad("no TWIN");
		if ((int64_t)t.bundle <= last || (!gaps && t.bundle != last + 1)) return bad("number of a bundle");
		last = t.bundle;
		STwin twin;
		memcpy(twin.a, t.a, 32);
		memcpy(twin.b, t.b, 32);
		SSha256 named;
		if (!OpenTwin(s.keys, t.bundle, twin, named)) return bad("TWIN does not open");
		uint8_t k[32];
		BundleKey(s.keys, t.bundle, twin.a, k);
		SBundle b;
		b.number = t.bundle;
		b.t = recs[i].t;
		Bytes plain;
		bool whole = false;
		for (++i; i < recs.size() && recs[i].type == SEALED_PART && !whole; ++i)
		{
			SSealedPart p;
			if (!Decode(recs[i].body.data(), recs[i].body.size(), p)) return bad("PART");
			if (p.bundle != t.bundle || p.piece * (size_t)kSealedPiece != plain.size()) return bad("number of a piece");
			uint8_t nonce[12], aad[kSealedAadSize];
			SealedNonce(p.piece, nonce);
			SealedAad(take, p.bundle, p.piece, p.flags, aad);
			if (!s.nonces.insert(std::string((char*)k, 32) + std::string((char*)nonce, 12)).second) s.twice = true;
			const size_t at = plain.size();
			plain.resize(at + p.n);
			if (!AeadOpen(k, nonce, aad, sizeof(aad), p.bytes, p.n, &plain[at], p.tag)) return bad("a piece does not open");
			whole = (p.flags & SPF_LAST) != 0;
			if (plain.size() > kSealedMaxStored) return bad("too long");
		}
		if (!whole) return bad("no last piece");
		state = SealStateNext(state, t.bundle, Sha256(plain.data(), plain.size()));
		if (memcmp(state.b, named.b, 32)) return bad("the state of the bundle");
		b.plain = plain.size();
		uint32_t raw;
		memcpy(&raw, plain.data(), 4);
		if (raw > kSealedMaxItems) return bad("raw length");
		Bytes items(raw + 1);
		if (!z.DecompressPadded(&plain[4], plain.size() - 4, items.data(), raw)) return bad("inflate");
		CSealedItems walk(items.data(), raw);
		SSealedItem v;
		while (walk.Next(v)) b.items.push_back(SPiece{ v.type, v.version, v.more, v.t_us, Bytes(v.bytes, v.bytes + v.n) });
		if (walk.Bad()) return bad("items");
		// The TWIN names the number of a flush for everybody, END for the holder of the key.
		SSealedEnd end = {};
		if (b.items.size() == 1 && b.items[0].type == SI_END) Decode(b.items[0].bytes.data(), b.items[0].bytes.size(), end);
		if (t.flush != end.flush) return bad("number of bundles in a flush");
		s.bundles.push_back(b);
	}
	s.good = true;
	return s;
}

// ---------------------------------------------------------------------------------------------
// Driving the encoder
// ---------------------------------------------------------------------------------------------

static const uint64_t kSecond = 1000000;

struct SSource : ISealedBeat
{
	std::function<void(ESealedAsk, uint64_t, CSealedEncoder&)> f;
	std::string calls;
	void Beat(ESealedAsk why, uint64_t t, CSealedEncoder& out) override { calls += "SBNE"[why]; if (f) f(why, t, out); }
};

struct SRun
{
	CAgreementKey key;
	CSealedEncoder* enc;
	SSource source;
	CGroupOut out;
	uint8_t take[16];
	SSha256 head;
	std::vector<SRec> recs;
	int group = 0;
	size_t largest = 0;
	uint32_t lost = 0;
	SPrivacyNames names = SPrivacyNames();

	explicit SRun(bool start = true)
	{
		check(key.Generate(), "a key");
		enc = new CSealedEncoder(&key.Public());
		check(enc->AddBeat(&source), "AddBeat");
		enc->NoHurry();
		if (start) begin();
	}
	~SRun() { delete enc; }
	void begin()
	{
		RandomBytes(take, 16);
		RandomBytes(head.b, 32);
		recs.clear();
		group = 0;
		check(out.TakeStart(names, 0, 1000000, take, &head), "TakeStart");
		enc->TakeStart(out);
	}
	void close()
	{
		SGroupBlock b;
		size_t size = 0;
		while (out.Block(b))
		{
			check(b.type == BT_SEALED || b.type == BT_CAM, "block type");
			check(b.size <= kMaxStreamRaw, "a block has at most 576 KiB");
			size += b.size + kBlockHeaderSize;
			if (b.type != BT_SEALED) continue;
			CRecordReader r;
			r.Begin(b.payload, b.size, b.t_us);
			SRec rec;
			const uint8_t* body;
			size_t n;
			while (r.Next(rec.t, rec.type, body, n))
			{
				rec.body.assign(body, body + n);
				rec.group = group;
				recs.push_back(rec);
			}
			check(!r.Bad(), "records");
		}
		lost += out.TakeLost();
		if (size > largest) largest = size;
		++group;
		out.Open(0);
	}
	// Cycles of 50 ms and groups of a second, as the writer does them.
	void run(uint64_t us)
	{
		for (const uint64_t end = out.Now() + us; out.Now() < end;)
		{
			out.Now(out.Now() + 50000);
			enc->Idle(out.Now(), out);
			if (out.Now() % kSecond == 0) { close(); enc->AfterSeal(out.Now(), out); }
		}
	}
	void snapshot() { close(); enc->Snapshot(out); close(); }
	void end() { close(); enc->TakeEnd(out); close(); }
	SStream stream(bool gaps = false)
	{
		SStream s = read(recs, key, take, head, gaps);
		check(s.good, "the stream opens: " + s.why);
		check(!s.twice, "no key and nonce twice");
		return s;
	}
	// What everybody sees.
	std::string outside() const
	{
		std::string s;
		for (const SRec& r : recs) s += std::to_string(r.group) + "/" + std::to_string(r.type) + ":" + std::to_string(r.t) + ":" + std::to_string(r.body.size()) + " ";
		return s;
	}
};

// ---------------------------------------------------------------------------------------------

static void test_records()
{
	uint8_t body[kSealedPartMax];
	SSealedOpen o = {}, o2;
	o.version = 1;
	o.status = 3;
	memset(o.key_id, 5, 8);
	memset(o.ephemeral, 6, 64);
	eq(Encode(o, body, sizeof(body)), kSealedOpenSize, "OPEN");
	check(body[0] == 1 && body[1] == 3 && body[2] == 5 && body[10] == 6 && Decode(body, 80, o2) && !memcmp(&o, &o2, sizeof(o)), "and back, bytes behind it do not count");
	check(!Decode(body, kSealedOpenSize - 1, o2) && !o2.version && !Encode(o, body, kSealedOpenSize - 1), "a short OPEN");
	body[0] = 0;
	check(!Decode(body, kSealedOpenSize, o2), "version 0");

	for (uint32_t number : { 0u, 127u, 128u, 0xFFFFFFFFu })
	{
		SSealedTwin t, t2;
		t.bundle = number;
		memset(t.a, 1, 32);
		memset(t.b, 2, 32);
		size_t n = Encode(t, body, sizeof(body));
		check(n && n <= kSealedTwinMax && Decode(body, n, t2) && !memcmp(&t, &t2, sizeof(t)) && !Decode(body, n - 1, t2) && !t2.bundle, "TWIN " + std::to_string(number));
		const Bytes text = noise(kSealedPiece + 1);
		for (uint32_t size : { 1u, 4096u, (uint32_t)kSealedPiece })
		{
			SSealedPart p = {}, p2;
			p.bundle = number;
			p.piece = number;
			p.flags = 0x81;
			memset(p.tag, 9, 16);
			p.n = size;
			p.bytes = text.data();
			n = Encode(p, body, sizeof(body));
			check(n && n <= kSealedPartMax && Decode(body, n, p2) && p2.bundle == number && p2.piece == number && p2.flags == 0x81 && p2.n == size
				&& !memcmp(p.tag, p2.tag, 16) && !memcmp(p2.bytes, text.data(), size), "PART");
			check(!Decode(body, n - size, p2) && !p2.n, "PART without a byte");
			check(!Encode(p, body, n - 1), "no room");
		}
	}
	// The bytes themselves: number, A, B; and number, piece, flags, tag, ciphertext.
	{
		SSealedTwin t = {};
		t.bundle = 300;
		memset(t.a, 'a', 32);
		memset(t.b, 'b', 32);
		const std::string twin = "\xAC\x02" + std::string(32, 'a') + std::string(32, 'b');
		check(Encode(t, body, sizeof(body)) == twin.size() && !memcmp(body, twin.data(), twin.size()), "the bytes of a TWIN");
		SSealedPart q = {};
		q.bundle = 300;
		q.piece = 5;
		q.flags = SPF_LAST;
		memset(q.tag, 't', 16);
		q.n = 3;
		q.bytes = (const uint8_t*)"xyz";
		const std::string part = "\xAC\x02\x05\x01" + std::string(16, 't') + "xyz";
		check(Encode(q, body, sizeof(body)) == part.size() && !memcmp(body, part.data(), part.size()), "the bytes of a PART");
	}
	SSealedPart p = {}, p2;
	const Bytes text(kSealedPiece + 1);
	p.bytes = text.data();
	check(!Encode(p, body, sizeof(body)), "an empty PART");
	p.n = kSealedPiece + 1;
	check(!Encode(p, body, sizeof(body)), "a PART over 64 KiB");
	Bytes long_part(19 + kSealedPiece + 1);
	check(Decode(long_part.data(), long_part.size() - 1, p2) && !Decode(long_part.data(), long_part.size(), p2), "a reader's limit of a PART");
	const uint8_t wide[80] = { 0x80, 0x80, 0x80, 0x80, 0x10 };		// 2^32
	SSealedTwin t2;
	check(!Decode(wide, sizeof(wide), t2) && !Decode(wide, sizeof(wide), p2), "a number over 32 bits");

	uint8_t aad[kSealedAadSize], nonce[12];
	uint8_t take[16];
	for (int i = 0; i < 16; ++i) take[i] = (uint8_t)(0x40 + i);
	SealedAad(take, 0x01020304, 0x0A0B0C0D, 1, aad);
	SealedNonce(0x0A0B0C0D, nonce);
	check(!memcmp(aad, "srdm-v1/part@ABCDEFGHIJKLMNO\4\3\2\1\x0D\x0C\x0B\x0A\1", 37), "additional data");
	check(!memcmp(nonce, "\x0D\x0C\x0B\x0A\0\0\0\0\0\0\0\0", 12), "nonce");
}

static void test_items()
{
	Bytes b;
	auto add = [&](uint16_t type, bool more, uint32_t n, size_t real) {
		SSealedItem v = {};
		v.type = type;
		v.version = 7;
		v.more = more;
		v.t_us = 0x1122334455667788ull;
		v.n = n;
		uint8_t head[kSealedItemHead];
		EncodeItemHead(v, head);
		b.insert(b.end(), head, head + sizeof(head));
		b.insert(b.end(), real, 'x');
	};
	add(SI_PURE, false, 3, 3);
	add(0x1234, true, 0, 0);
	check(!memcmp(b.data(), "\2\0\7\0\x88\x77\x66\x55\x44\x33\x22\x11\3\0\0\0xxx\x34\x92", 21), "the bytes of a head");
	SSealedItem v;
	{
		CSealedItems w(b.data(), b.size());
		check(w.Next(v) && v.type == SI_PURE && v.version == 7 && !v.more && v.t_us == 0x1122334455667788ull && v.n == 3 && v.bytes[2] == 'x', "first");
		check(w.Next(v) && v.type == 0x1234 && v.more && !v.n && !w.Next(v) && !w.Bad(), "an unknown one, then the end");
	}
	for (size_t cut = 1; cut < b.size(); ++cut)
	{
		if (cut == 19) continue;		// between the two
		CSealedItems w(b.data(), cut);
		int n = 0;
		while (w.Next(v)) ++n;
		check(w.Bad() && n == (cut > 19) && !w.Next(v), "cut at " + std::to_string(cut));
	}
	for (uint32_t n : { 4u, 0x7FFFFFFFu, 0xFFFFFFF0u, 0xFFFFFFFFu })
	{
		b.clear();
		add(SI_PURE, false, n, 3);
		CSealedItems w(b.data(), b.size());
		check(!w.Next(v) && w.Bad() && !v.n && !v.bytes, "a length over the rest: " + std::to_string(n));
	}
}

// The schedule, written down once more: beats 1 to 6 have 256 KiB, up to 54 32 KiB, then every twelfth 64 KiB and the others 4.
static void test_schedule()
{
	uint64_t sum = 0;
	for (uint64_t k = 1; k <= 54; ++k)
	{
		eq(SealedBeatSize(k), k < 7 ? 262144 : 32768, "beat " + std::to_string(k));
		sum += SealedBeatSize(k);
		const uint64_t with_flush = sum + (uint64_t)SealedFlushBundles(k) * 262144;
		check(with_flush >= 3u << 20 && (with_flush < (3u << 20) + 262144 || SealedFlushBundles(k) == 1), "the flush behind beat " + std::to_string(k) + " pays the rest");
	}
	eq(sum, 3u << 20, "the first 54 together");
	uint64_t hour = 0;
	for (uint64_t k = 55; k < 55 + 720; ++k)
	{
		eq(SealedBeatSize(k), k == 60 || k % 12 == 0 ? 65536 : 4096, "beat " + std::to_string(k));
		eq(SealedFlushBundles(k), 1, "the flush behind beat " + std::to_string(k));
		hour += SealedBeatSize(k);
	}
	eq(hour, 60 * 65536 + 660 * 4096, "an hour");
	eq(SealedFlushBundles(0), 12, "a take below 5 s");
	eq(SealedFlushBundles(1), 11, "behind beat 1");
	eq(SealedFlushBundles(6), 6, "behind beat 6");
	eq(SealedFlushBundles(7), 6, "behind beat 7");
	eq(SealedFlushBundles(14), 5, "behind beat 14");
	eq(SealedFlushBundles(~0ull), 1, "for ever");
}

static std::string sizes(const SStream& s)
{
	std::string out;
	for (const SBundle& b : s.bundles) out += b.plain == 262144 ? 'F' : b.plain == 65536 ? 'm' : b.plain == 32768 ? 'l' : b.plain == 4096 ? 's' : '?';
	return out;
}

// Number, time and size of the records follow from the time of the take and of its snapshots alone: an empty take, one with
// 4 MiB of noise waiting and one with items of every class look the same from outside.
static void test_beat()
{
	const Bytes noise1 = noise(1 << 20), text(1500000, 'a');
	std::string want;
	for (int kind = 0; kind < 3; ++kind)
	{
		SRun r;
		int i = 0;
		if (kind == 1) for (int n = 0; n < 4; ++n) check(r.enc->Item((uint16_t)(n % 2 ? SI_LOOSETEXT : SI_TABLE), 1, 0, noise1.data(), noise1.size()), "room");
		if (kind == 2) r.source.f = [&](ESealedAsk why, uint64_t t, CSealedEncoder& out) {
			++i;
			for (ESealedItem type : { SI_PARAMS, SI_CODE, SI_SCAN, SI_WITNESS, SI_PROBE }) out.Item((uint16_t)type, 1, t, noise1.data() + i, (i * 377) % 900);
			if (why == SA_BEAT && i % 7 == 1) for (ESealedItem type : { SI_CONDITIONS, SI_PURE, SI_CONSOLE, SI_MOUNT, SI_CODEFULL, SI_ARCHIVE, SI_LOOSE })
				out.Item((uint16_t)type, 1, t, noise1.data() + i, (i * 3331) % 20000);
			if (i % 20 == 2) { out.Item(SI_EXTENTS, 1, t, noise1.data(), 165000); out.Item(SI_CONFIG, 1, t, text.data(), text.size()); out.Item(SI_LOOSETEXT, 1, t, noise1.data(), 90000); }
		};
		uint64_t snaps[] = { 3000000, 5000000, 7050000, 33000000, 100500000, 269900000, 271000000, 500000000 };
		for (uint64_t at : snaps) { r.run(at - r.out.Now()); r.snapshot(); }
		r.run(640 * kSecond - r.out.Now());
		r.end();
		const SStream s = r.stream();
		check(r.largest < 4u << 20, "no group passes 4 MiB: " + std::to_string(r.largest));
		eq(r.lost, 0, "nothing is lost");
		if (!kind)
		{
			want = r.outside();
			std::string plain;
			for (uint64_t k = 0, next = 0; k <= 128; ++k)
			{
				if (k) plain += k < 7 ? 'F' : k < 55 ? 'l' : k % 12 ? 's' : 'm';
				for (; next < 8 && snaps[next] / 5000000 == k; ++next) plain += std::string(SealedFlushBundles(k), 'F') + "s";
			}
			plain += "Fs";
			check(sizes(s) == plain, "the bundles: " + sizes(s) + ", expected " + plain);
			for (const SBundle& b : s.bundles) check(b.items.empty() || b.items[0].type == SI_END, "nothing in them");
			for (size_t b = 0; b < s.bundles.size(); ++b) if (s.bundles[b].plain != 262144 && s.bundles[b].items.empty()) eq(s.bundles[b].t % 5000000, 0, "time of a beat");
		}
		else check(r.outside() == want, "the same from outside, take " + std::to_string(kind));
		if (kind == 1)
		{
			size_t whole = 0;
			for (const SPiece& p : s.joined()) if (!p.more && p.type != SI_END) { ++whole; check(p.bytes == noise1, "an item of a MiB"); }
			eq(whole, 4, "all came in the end");
		}
		if (kind == 2) for (const SPiece& p : s.joined()) check(p.type != SI_CONFIG || p.more || p.bytes == text, "a text of one letter");
	}

	// A sleeping PC: one bundle, of the size of the beat it is, and the beat goes on at the next multiple of 5 s.
	SRun gap;
	gap.run(7 * kSecond);
	gap.out.Now(103 * kSecond);
	gap.run(8 * kSecond);
	std::string times;
	const SStream g = gap.stream();
	for (const SBundle& x : g.bundles) times += std::to_string(x.t / 1000) + " ";
	check(times == "5000 104000 105000 110000 " && sizes(g) == "Flll", "a beat that was missed is not made up for: " + times + sizes(g));
}

// Every take that ends within the first 4.5 minutes holds 3 MiB, and up to one bundle more.
static void test_short_takes()
{
	for (uint64_t seconds : { 0, 1, 5, 24, 31, 70, 140, 269 })
	{
		SRun r;
		r.run(seconds * kSecond);
		r.end();
		size_t plain = 0;
		const SStream s = r.stream();
		for (const SBundle& b : s.bundles) plain += b.plain;
		check(plain >= (3u << 20) + 4096 && plain <= (3u << 20) + 262144 + 4096, "a take of " + std::to_string(seconds) + " s: " + std::to_string(plain));
	}
}

// "beats, bundles of the flush, number in the TWIN of its last one, number in its END"; the TWINs before it name none.
static std::string flush_of(SRun& r)
{
	const SStream s = r.stream();
	uint32_t named = 0, before = 0, flush = 0, beats = 0;
	for (const SRec& x : r.recs)
	{
		SSealedTwin t;
		if (x.type != SEALED_TWIN || !Decode(x.body.data(), x.body.size(), t)) continue;
		before += named;
		named = t.flush;
		check(x.body.size() <= kSealedTwinMax, "the size of a TWIN");
	}
	const uint64_t last = s.bundles.back().t;
	for (const SBundle& b : s.bundles) (b.t == last ? flush : beats) += 1;
	SSealedEnd e = {};
	const SPiece& p = s.bundles.back().items.back();
	check(p.type == SI_END && Decode(p.bytes.data(), p.bytes.size(), e), "END");
	check(!before, "only the last bundle names a number");
	return std::to_string(beats) + " " + std::to_string(flush) + " " + std::to_string(named) + " " + std::to_string(e.flush);
}

// How many bundles a flush has stands in the open part and in END, also when its group had no room for all of them.
static void test_flush_number()
{
	const Bytes fill(200000);
	SRun r;
	r.run(3 * kSecond);
	r.end();
	check(flush_of(r) == "0 13 13 13", "a whole flush: " + flush_of(r));
	r.begin();
	r.run(31 * kSecond);
	r.close();
	for (int i = 0; i < 16; ++i) check(r.out.Put(BT_CAM, r.out.Now(), 1, fill.data(), fill.size()), "room");
	r.enc->TakeEnd(r.out);
	r.close();
	const std::string full = flush_of(r);
	uint32_t beats = 0, flush = 0, twin = 0, end = 0;
	check(sscanf_s(full.c_str(), "%u %u %u %u", &beats, &flush, &twin, &end) == 4 && beats == 6 && flush > 1 && flush < SealedFlushBundles(6) + 1 && twin == flush && end == flush,
		"a group without room for all: " + full);
	check(!r.lost, "and nothing is lost");
}

// The end and a snapshot between the time of a beat and the seal behind it: the beat comes first, so there is one for every
// 5 s in the file and in the copy.
static void test_due_at_end()
{
	for (int snapshot = 0; snapshot < 2; ++snapshot)
	{
		SRun r;
		r.source.f = [](ESealedAsk why, uint64_t t, CSealedEncoder& out) { if (why == SA_BEAT) out.Item(SI_PARAMS, 1, t, "x", 1); };
		r.run(9950000);
		r.out.Now(10050000);
		r.enc->Idle(r.out.Now(), r.out);
		if (snapshot) { r.enc->Snapshot(r.out); r.close(); r.run(5 * kSecond); }
		r.end();
		std::string got;
		uint64_t last = 0;
		for (const SBundle& b : r.stream().bundles)
		{
			if (b.t != last) got += " " + std::to_string(b.t / 1000);
			last = b.t;
			got += b.items.empty() ? '.' : b.items.size() == 1 && b.items[0].type == SI_PARAMS ? 'b' : 'e';
		}
		const std::string want = snapshot ? " 5000b 10050b..........e 15000b 15050.........e" : " 5000b 10050b..........e";
		check(got == want, "a beat that is due at the end: " + got);
		check(r.source.calls == (snapshot ? "SBBNBE" : "SBBE"), "the source: " + r.source.calls);
	}
}

// A PC that is too slow for its bundles: the flush has the same bundles in the same time, the last ones are empty, and END
// tells what was not reached. The first one has its items all the same.
static void test_slow_flush()
{
	const Bytes text = noise(1 << 20);
	std::string sizes_of[2];
	for (int slow = 0; slow < 2; ++slow)
	{
		SRun r;
		CSealedEncoder enc(&r.key.Public());
		SSource source;
		source.f = [&](ESealedAsk why, uint64_t, CSealedEncoder&) { while (slow && why == SA_TAKE_END && !r.out.HoldOver()) {} };
		enc.AddBeat(&source);
		CSealedEncoder* const usual = r.enc;
		r.enc = &enc;
		r.begin();
		check(r.out.HoldOver(), "no seal is held back");
		for (int i = 0; i < 2; ++i) enc.Item(SI_MOUNT, 1, 0, text.data(), text.size());
		r.run(2 * kSecond);
		r.end();
		check(slow || !r.out.HoldOver(), "the seal behind the flush has to wait");
		const SStream s = r.stream();
		sizes_of[slow] = sizes(s);
		size_t full = 0;
		for (const SBundle& b : s.bundles) full += !b.items.empty();
		check(slow ? full == 2 && !s.bundles[0].items.empty() : full > 8, "bundles with items: " + std::to_string(full));
		SSealedEnd e = {};
		const SPiece& last = s.bundles.back().items.at(0);
		check(Decode(last.bytes.data(), last.bytes.size(), e) && e.waiting == (slow ? 2u : 0u) && !e.left_out, "waiting: " + std::to_string(e.waiting));
		r.enc = usual;
	}
	check(sizes_of[0] == "FFFFFFFFFFFFs" && sizes_of[0] == sizes_of[1], "the bundles: " + sizes_of[0] + " " + sizes_of[1]);

	// Behind the large beats, with a beat that is due: the time is 300 ms, and that beat alone takes 120 of them. The only bundle has its
	// items.
	SRun r;
	CSealedEncoder enc(&r.key.Public());
	SSource source;
	bool slow = false;
	source.f = [&](ESealedAsk why, uint64_t, CSealedEncoder&) { for (const uint64_t begin = now_us(); slow && why == SA_BEAT && now_us() - begin < 120000;) {} };
	enc.AddBeat(&source);
	CSealedEncoder* const usual = r.enc;
	r.enc = &enc;
	r.begin();
	r.run(304950000);
	enc.Item(SI_MOUNT, 1, 0, text.data(), 100000);
	r.out.Now(305050000);
	slow = true;
	r.end();
	const SStream s = r.stream();
	const SBundle& full = s.bundles.at(s.bundles.size() - 2);
	SSealedEnd e = {};
	const SPiece& last = s.bundles.back().items.at(0);
	check(sizes(s).substr(60) == "sFs" && full.items.size() == 1, "the only bundle has its item: " + std::to_string(full.items.size()));
	check(Decode(last.bytes.data(), last.bytes.size(), e) && !e.waiting && !e.left_out, "and nothing waits: " + std::to_string(e.waiting));
	r.enc = usual;
}

// Behind the large beats a flush has one bundle and 200 ms. A source that uses up all of them, as a look at many files on the disk does,
// takes nothing from what every end and every snapshot tells.
static void test_slow_look()
{
	for (int snapshot = 0; snapshot < 2; ++snapshot)
	{
		SRun r;
		CSealedEncoder enc(&r.key.Public());
		SSource source;
		source.f = [&](ESealedAsk why, uint64_t t, CSealedEncoder& out) {
			if (why != SA_TAKE_END && why != SA_SNAPSHOT) return;
			for (const uint64_t begin = now_us(); now_us() - begin < 200000;) {}
			out.Item(SI_PARAMS, 1, t, "last values", 11);
		};
		enc.AddBeat(&source);
		CSealedEncoder* const usual = r.enc;
		r.enc = &enc;
		r.begin();
		r.run(301 * kSecond);
		enc.Item(SI_CONDITIONS, 1, r.out.Now(), "end", 3);
		if (snapshot) r.snapshot(); else r.end();
		std::string got;
		const SStream s = r.stream();
		for (const SPiece& p : s.joined()) got += std::to_string(p.type) + (p.more ? "+ " : " ");
		const std::string want = std::to_string(SI_PARAMS) + " " + std::to_string(SI_CONDITIONS) + " " + std::to_string(SI_END) + " ";
		check(got == want, std::string(snapshot ? "a snapshot" : "an end") + " behind a slow look: " + got + ", expected " + want);
		r.enc = usual;
	}
}

// The classes: what every beat has comes first, a short item goes in front of a large one, the text of files is last. A long
// item is cut and goes on although something of an earlier class has come, and no piece comes between those of its type.
static void test_cut()
{
	SRun r;
	const Bytes console = noise(30000), code = noise(9000), table = noise(150000);
	std::vector<Bytes> beats;
	r.run(276 * kSecond);		// behind the large beats: 280, 285, 290, 295 have 4 KiB, 300 has 64 KiB
	r.source.f = [&](ESealedAsk why, uint64_t t, CSealedEncoder& out) {
		if (why != SA_BEAT) return;
		beats.push_back(noise(40));
		out.Item(SI_PARAMS, 2, t, beats.back().data(), 40);
		out.Item(SI_CODE, 2, t, beats.back().data(), 40);		// the type of an item that is cut
		if (beats.size() == 5) out.Item(SI_WITNESS, 2, t, console.data(), 10000);
		if (beats.size() == 15) out.Item(SI_PURE, 2, t, "late", 4);
	};
	r.enc->Item(SI_LOOSETEXT, 1, 9, console.data(), 20000);
	r.enc->Item(SI_TABLE, 1, 10, table.data(), table.size());
	r.enc->Item(SI_CONSOLE, 1, 11, console.data(), console.size());
	r.enc->Item(SI_CODE, 1, 12, code.data(), code.size());
	r.enc->Item(SI_PURE, 1, 13, nullptr, 0);
	r.run(400 * kSecond);
	const SStream s = r.stream();
	std::map<int, std::vector<SPiece>> of;
	std::string order;
	for (const SPiece& p : s.joined()) { check(!p.more, "every item ends"); of[p.type].push_back(p); }
	for (const SBundle& b : s.bundles) for (const SPiece& p : b.items) if (!p.more && p.version == 1) order += std::to_string(p.type) + " ";
	check(order == "10 3 2 5 17 ", "the items end in the order of their classes: " + order);
	check(of[SI_CONSOLE].size() == 1 && of[SI_CONSOLE][0].bytes == console && of[SI_CONSOLE][0].t == 11, "the text of 30 000 bytes");
	check(of[SI_TABLE].size() == 1 && of[SI_TABLE][0].bytes == table && of[SI_LOOSETEXT].size() == 1 && of[SI_LOOSETEXT][0].bytes == Bytes(console.begin(), console.begin() + 20000), "the large ones");
	check(of[SI_PURE].size() == 2 && of[SI_PURE][0].bytes.empty() && of[SI_PURE][1].bytes.size() == 4, "an empty item, and the late one");
	check(of[SI_WITNESS].size() == 1 && of[SI_WITNESS][0].bytes == Bytes(console.begin(), console.begin() + 10000), "a long item of a beat");
	eq(of[SI_PARAMS].size(), 80, "one PARAMS for every beat");
	eq(of[SI_CODE].size(), 81, "all CODE items");
	check(of[SI_CODE][0].bytes == code, "the long one was first and is whole");
	for (size_t i = 0; i < beats.size() && i + 1 < of[SI_CODE].size(); ++i) check(of[SI_CODE][i + 1].bytes == beats[i], "the short ones are in order");
	bool between = false;
	for (const SBundle& b : s.bundles)
	{
		bool pure = false;
		for (const SPiece& p : b.items) { pure = pure || (p.type == SI_PURE && p.version == 2); between = between || (pure && p.type == SI_TABLE); }
	}
	check(between, "the late one stands in front of the rest of the table");
	eq(r.enc->Waiting(), 0, "nothing waits");
}

// The order of design 4.3 for every type, and one type in two classes: MOUNT with archives in front of ARCHIVE and the like, MOUNT with
// names of loose files among LOOSE. Items of all kinds come at random; whatever comes, the pieces of an item follow each other, and
// inside a class the order is that of arrival.
static void test_classes()
{
	const Bytes long1 = noise(60000);
	{
		SRun r;
		for (ESealedItem type : { SI_LOOSETEXT, SI_LOOSE, SI_CONFIG, SI_TABLE, SI_EXTENTS, SI_CONSOLE, SI_CODEFULL, SI_ARCHIVE, SI_PURE, SI_CONDITIONS, SI_PROBE, SI_WITNESS, SI_SCAN, SI_CODE, SI_PARAMS })
			r.enc->Item((uint16_t)type, 1, 0, "x", 1);
		r.enc->Item(SI_TABLE, 1, 0, "last", 4, SC_LAST);
		r.enc->Item(SI_EXTENTS, 1, 0, "more", 4, SC_LATE);
		r.enc->Item(SI_LOOSE, 1, 0, "late", 4, SC_NAMES);
		r.enc->Item(SI_MOUNT, 1, 0, "names", 5, SC_LARGE);
		r.enc->Item(SI_MOUNT, 1, 0, "archives", 8);
		r.run(6 * kSecond);
		std::string order;
		for (const SPiece& p : r.stream().joined()) order += std::to_string(p.type) + (p.type == SI_MOUNT ? p.bytes.size() == 8 ? "a " : "n " : p.bytes.size() == 4 ? "l " : " ");
		check(order == "14 13 15 10 9 3 16 7 2 1 4a 11 5 6 4n 17 8 11l 6l 5l ", "the classes: " + order);
	}
	{	// The names are cut when the archives come.
		SRun r;
		r.run(276 * kSecond);
		r.enc->Item(SI_MOUNT, 1, 1, long1.data(), 20000, SC_LARGE);
		r.enc->Item(SI_MOUNT, 1, 2, long1.data(), 7000, SC_LARGE);
		r.run(5 * kSecond);
		r.enc->Item(SI_PURE, 1, 3, "x", 1);
		r.enc->Item(SI_MOUNT, 1, 4, long1.data(), 9000);
		r.enc->Item(SI_PURE, 1, 5, "x", 1);
		r.run(100 * kSecond);
		std::string order;
		for (const SPiece& p : r.stream().joined())
		{
			order += std::to_string(p.t) + " ";
			if (p.type == SI_MOUNT) check(!p.more && p.bytes == Bytes(long1.begin(), long1.begin() + (p.t == 1 ? 20000 : p.t == 2 ? 7000 : 9000)), "a whole MOUNT " + std::to_string(p.t));
		}
		check(order == "1 3 4 5 2 ", "a cut item is ended in front of one of its type, not before: " + order);
	}
	{	// An item is cut in each of two late classes, then come new ones of both types.
		SRun r;
		r.run(60 * kSecond);
		std::map<uint64_t, Bytes> want;
		const auto put = [&](ESealedItem type, size_t n, ESealedClass cls) { const uint64_t t = want.size() + 1; want[t] = noise(n); check(r.enc->Item((uint16_t)type, 1, t, want[t].data(), n, cls), "room"); };
		put(SI_EXTENTS, 40000, SC_LATE);
		r.run(5 * kSecond);
		for (int i = 0; i < 4; ++i) put(SI_MOUNT, 40000, SC_NAMES);
		r.run(5 * kSecond);
		put(SI_MOUNT, 300, SC_SHORT);
		for (int i = 0; i < 6; ++i) { put(SI_LOOSE, 120, SC_LARGE); put(SI_MOUNT, 400, SC_LARGE); put(SI_EXTENTS, 400, SC_LARGE); }
		r.run(200 * kSecond);
		size_t got = 0;
		for (const SPiece& p : r.stream().joined()) got += check(!p.more && want.count(p.t) && p.bytes == want[p.t], "an item is what was sent, " + std::to_string(p.t));
		eq(got, want.size(), "all items beside two that were cut");
	}
	for (int turn = 0; turn < 24; ++turn)
	{
		SRun r;
		r.run((turn % 3 ? 270 : 0) * kSecond);
		uint32_t sent = 0;
		std::map<uint32_t, std::pair<int, Bytes>> want;		// number, class, bytes
		uint8_t dice[4];
		for (int step = 0; step < 150; ++step)
		{
			RandomBytes(dice, 4);
			for (int n = dice[0] % 4; n; --n)
			{
				RandomBytes(dice, 4);
				const int kind = dice[1] % 8;
				const ESealedItem types[] = { SI_MOUNT, SI_MOUNT, SI_MOUNT, SI_EXTENTS, SI_EXTENTS, SI_ARCHIVE, SI_LOOSETEXT, SI_SCAN };
				const int classes[] = { 1, 2, 5, 2, 6, 1, 3, 0 };
				Bytes b(long1.begin(), long1.begin() + 4 + (dice[2] % 5 ? dice[3] : kind == 7 ? 100 : dice[3] * 60));
				memcpy(b.data(), &sent, 4);
				check(r.enc->Item((uint16_t)types[kind], 1, sent, b.data(), b.size(), kind < 5 ? (ESealedClass)classes[kind] : SC_BY_TYPE), "room");
				want[sent++] = { classes[kind], b };
			}
			r.run(kSecond);
		}
		r.end();
		int64_t last[7] = { -1, -1, -1, -1, -1, -1, -1 };
		size_t got = 0;
		for (const SPiece& p : r.stream().joined())
		{
			if (p.type == SI_END) continue;
			++got;
			uint32_t number = 0xFFFFFFFFu;
			if (p.bytes.size() >= 4) memcpy(&number, p.bytes.data(), 4);
			if (!check(want.count(number) && p.t == number && !p.more && p.bytes == want[number].second, "a whole item")) break;
			int64_t& before = last[want[number].first];
			check(before < number, "the order inside a class");
			before = number;
		}
		eq(got, want.size(), "all items, turn " + std::to_string(turn));
	}
}

// Something large that does not deflate, and thousands of names, beside the schedule of the beats: the digests are in the file after half a minute.
static void test_last()
{
	SRun r;
	const Bytes big = noise(4 << 20);
	check(r.enc->Item(SI_TABLE, 1, 1, big.data(), big.size(), SC_LAST), "one large table");
	check(!r.enc->Item(SI_TABLE, 1, 2, big.data(), big.size(), SC_LAST), "a second one has to wait");
	uint32_t names = 0;
	const auto more_names = [&] { while (names < 45 && r.enc->Item(SI_MOUNT, 1, 3, big.data() + names * 1000, 40000, SC_NAMES)) ++names; };
	more_names();
	check(names == 3, "some names beside it: " + std::to_string(names));
	r.source.f = [&](ESealedAsk, uint64_t, CSealedEncoder&) { more_names(); };
	check(r.enc->Item(SI_EXTENTS, 1, 4, big.data(), 165000) && r.enc->Item(SI_LOOSE, 1, 5, big.data(), 280000) && r.enc->Item(SI_LOOSETEXT, 1, 6, "text", 4), "room for the third class and the texts");
	r.run(1200 * kSecond);
	r.end();
	std::map<uint64_t, uint64_t> done;
	for (const SBundle& b : r.stream().bundles) for (const SPiece& p : b.items) if (!p.more && p.t && p.t < 10) done[p.t] = b.t;
	check(done[4] == 5 * kSecond && done[5] <= 10 * kSecond, "digests and hashes: " + std::to_string(done[4]) + ", " + std::to_string(done[5]));
	check(done.count(3) && done.count(6) && done[6] == done[5] && done[3] >= done[6] && done[3] < 300 * kSecond && !done.count(1), "then the text, the names, and the table when there is time left: " + std::to_string(done[3]) + ", " + std::to_string(done[6]));
}

// What every kind of item of a take first ends at, in seconds; the t of each kind is another one.
static std::map<uint64_t, uint64_t> first_ends(const SStream& s)
{
	std::map<uint64_t, uint64_t> done;
	for (const SBundle& b : s.bundles) for (const SPiece& p : b.items) if (!p.more && p.t && p.t < 20) done.insert({ p.t, b.t / kSecond });
	return done;
}

// A later take of a game with very many loose files: the scan gives everything at once, then the dump of the configuration comes in pieces.
// What is refused comes again with every beat, as the scan does it.
static void test_config_beside_names()
{
	const Bytes config = noise(2500000), line = noise(48000), digests = noise(165000), table = noise(560000);
	for (int what = 0; what < 3; ++what)		// names; and digests of more than usual; and a table of 4 MiB
	{
		SRun r(false);
		uint32_t names = 0, late = 0;
		bool last = what < 2;
		const Bytes big = noise(4 << 20);
		r.source.f = [&](ESealedAsk why, uint64_t, CSealedEncoder& out) {
			if (why == SA_TAKE_START) check(out.Item(SI_EXTENTS, 1, 1, digests.data(), digests.size()) && out.Item(SI_TABLE, 1, 2, table.data(), table.size()) && out.Item(SI_LOOSETEXT, 1, 3, "text", 4), "what comes early");
			while (names < 250 && out.Item(SI_MOUNT, 1, 4, line.data(), line.size(), SC_NAMES)) ++names;	// 12 MB: 40000 lines and hashes
			while (what && late < 270 && out.Item(SI_EXTENTS, 1, 6, digests.data(), 16400, SC_LATE)) ++late;
			last = last || out.Item(SI_TABLE, 1, 7, big.data(), big.size(), SC_LAST);
		};
		r.begin();
		check(names > 40 && names < 250, "the names fill their room: " + std::to_string(names));
		bool good = true;
		for (size_t at = 0; good && at < config.size(); at += 60000) good = r.enc->Piece(SI_CONFIG, 1, 5, config.data() + at, config.size() - at < 60000 ? config.size() - at : (size_t)60000);
		check(good, "the configuration has room beside the names, " + std::to_string(what));
		r.enc->PiecesEnd();
		r.run(1800 * kSecond);
		r.end();
		std::map<uint64_t, uint64_t> done = first_ends(r.stream());
		check(done[1] == 5 && done[3] <= 15 && done.count(5) && done[5] < 400, "digests, text, configuration: " + std::to_string(done[1]) + ", " + std::to_string(done[3]) + ", " + std::to_string(done[5]));
	}
	// While a table of 4 MiB waits, one of the size of the game finds room.
	SRun r;
	const Bytes big = noise(4 << 20);
	check(r.enc->Item(SI_TABLE, 1, 7, big.data(), big.size(), SC_LAST), "a large table");
	bool good = true;
	for (size_t at = 0; good && at < config.size(); at += 60000) good = r.enc->Piece(SI_CONFIG, 1, 5, config.data() + at, config.size() - at < 60000 ? config.size() - at : (size_t)60000);
	check(good, "a configuration beside it");
	// Another one of the same size while the first still waits.
	for (int texts = 0; texts < 2; ++texts)
	{
		SRun two;
		for (int i = 0; texts && i < 15; ++i) check(two.enc->Item(SI_LOOSETEXT, 1, 3, big.data() + i * 1000, 250000), "large texts");
		for (uint64_t t = 5; t < 7; ++t)
		{
			good = true;
			for (size_t at = 0; good && at < config.size(); at += 60000) good = two.enc->Piece(SI_CONFIG, 1, t, config.data() + at, config.size() - at < 60000 ? config.size() - at : (size_t)60000);
			check(good || texts, "a second configuration behind the first");
			two.enc->PiecesEnd();
			two.run(2 * kSecond);
		}
		two.run(1800 * kSecond);
		two.end();
		size_t whole = 0;
		for (const SPiece& p : two.stream().joined()) whole += p.type == SI_CONFIG && !p.more && p.bytes == config;
		if (!texts) eq(whole, 2, "both configurations");
	}
}

// A configuration, or digests, of a size that nobody needs: what tells of the loose files does not wait behind them.
static void test_large_others()
{
	const Bytes big = noise(4 << 20);
	for (size_t size : { (size_t)4000000, (size_t)5000000 })
	{
		SRun r;
		bool good = true;
		for (size_t at = 0; good && at < size; at += 60000) good = r.enc->Piece(SI_CONFIG, 1, 1, big.data(), 60000);
		check(good == (size == 4000000), "the limit of a configuration");
		r.enc->PiecesEnd();
		uint32_t late = 0;
		r.source.f = [&](ESealedAsk, uint64_t, CSealedEncoder& out) { while (late < 270 && out.Item(SI_EXTENTS, 1, 6, big.data() + late * 1000, 16400, SC_LATE)) ++late; };
		r.run(3 * kSecond);
		check(r.enc->Item(SI_EXTENTS, 1, 2, big.data(), 165000) && r.enc->Item(SI_LOOSE, 1, 3, big.data(), 200) && r.enc->Item(SI_MOUNT, 1, 4, big.data(), 40000, SC_LARGE) && r.enc->Item(SI_LOOSETEXT, 1, 5, big.data(), 3000), "room for what the scan finds");
		r.run(720 * kSecond);
		r.end();
		const SStream s = r.stream();
		std::map<uint64_t, uint64_t> done = first_ends(s);
		check(done[2] == 5 && done[3] == 5 && done[4] == 5 && done[5] == 5, "digests, hash, name and text: " + std::to_string(done[2]) + ", " + std::to_string(done[3]) + ", " + std::to_string(done[4]) + ", " + std::to_string(done[5]));
		SSealedEnd e = {};
		check(Decode(s.bundles.back().items.at(0).bytes.data(), 12, e) && e.left_out >= (good ? 0u : 1u), "END counts one that is too long");
	}
}

// An item in pieces, whose length is not known before.
static void test_pieces()
{
	SRun r;
	const Bytes dump = noise(700000);
	auto pieces = [&](size_t n) { for (size_t at = 0; at < n; at += 60000) check(r.enc->Piece(SI_CONFIG, 1, 7, dump.data() + at, n - at < 60000 ? n - at : (size_t)60000), "a piece"); };
	pieces(500000);
	r.run(6 * kSecond);
	r.snapshot();
	pieces(100);
	r.enc->PiecesDrop();
	eq(r.enc->Waiting(), 0, "all gone");
	r.enc->PiecesDrop();
	r.enc->PiecesEnd();
	pieces(dump.size());
	r.enc->PiecesEnd();
	r.enc->Piece(SI_CONFIG, 1, 8, "two", 3);
	r.enc->PiecesEnd();
	r.run(20 * kSecond);
	pieces(60000);
	r.end();
	std::string ends;
	std::vector<SPiece> config;
	for (const SPiece& p : r.stream().joined())
	{
		SSealedEnd e;
		if (p.type == SI_CONFIG) config.push_back(p);
		if (p.type == SI_END && Decode(p.bytes.data(), p.bytes.size(), e)) ends += std::to_string(e.waiting) + "/" + std::to_string(e.left_out) + " ";
	}
	check(config.size() == 2 && !config[0].more && config[0].bytes == dump && config[0].t == 7 && config[1].bytes.size() == 3 && config[1].t == 8, "two whole items");
	check(ends == "1/0 0/1 ", "an open one waits at a snapshot and is left out at the end: " + ends);
	r.begin();
	size_t n = 0;
	while (r.enc->Piece(SI_CONFIG, 1, 7, dump.data(), dump.size())) ++n;
	check(n == 5 && !r.enc->Waiting(), "when one finds no room, all go: " + std::to_string(n));
	r.enc->PiecesEnd();
	eq(r.enc->Waiting(), 0, "and nothing comes back");
}

static void test_full()
{
	SRun r;
	const Bytes big = noise(1 << 20);
	int fitted = 0;
	while (r.enc->Item(SI_TABLE, 1, 0, big.data(), big.size())) ++fitted;
	eq(fitted, 4, "items of a MiB in 8 MiB: the other classes keep their room");
	check(!r.enc->Item(SI_TABLE, 1, 0, big.data(), big.size()) && !r.enc->Item(SI_TABLE, 1, 0, big.data(), (size_t)1 << 30), "still full");
	check(r.enc->Waiting() <= 8u << 20 && r.enc->Item(SI_LOOSE, 1, 0, "x", 1), "a short one fits");
	// Whatever fills the rest, each class has its room. 4040 bytes of memory for each of these.
	struct { ESealedItem type; ESealedClass cls; uint32_t room; } const own[] = { { SI_LOOSETEXT, SC_TEXT, 256 }, { SI_CONFIG, SC_CONFIG, 2560 }, { SI_MOUNT, SC_NAMES, 128 }, { SI_EXTENTS, SC_LATE, 64 } };
	uint32_t others = 0;
	for (const auto& c : own)
	{
		uint32_t n = 0;
		while (r.enc->Item((uint16_t)c.type, 1, 0, big.data(), 4000, c.cls)) ++n;
		check(n >= c.room * 1024 / 4040 && n <= (c.room + 512) * 1024 / 4040, "the room of class " + std::to_string(c.cls) + ": " + std::to_string(n));
		others += n;
	}
	check(!r.enc->Room(SI_TABLE, 4000, SC_LAST) && !r.enc->Room(SI_LOOSETEXT, 4000) && r.enc->Room(SI_CONSOLE, 400000), "asking for room is not counted");
	check(!r.enc->Item(SI_TABLE, 1, 0, big.data(), 4000, SC_LAST), "the last class has none");
	check(r.enc->Item(SI_CONSOLE, 1, 0, big.data(), 400000), "the second class has its own");
	while (r.enc->Item(SI_CODEFULL, 1, 0, big.data(), 4000)) {}
	check(r.enc->Item(SI_PARAMS, 1, 0, big.data(), 4000) && r.enc->Item(SI_WITNESS, 1, 0, big.data(), 40000), "the items of a beat have room of their own");
	check(r.enc->Waiting() <= 8u << 20, "never more than 8 MiB");
	r.run(6 * kSecond);
	r.end();
	const SStream s = r.stream();
	const std::vector<SPiece>& last = s.bundles.back().items;
	SSealedEnd e = {};
	check(last.size() == 1 && last[0].type == SI_END && Decode(last[0].bytes.data(), last[0].bytes.size(), e), "END is last and alone");
	check(e.kind == SEK_TAKE_END && e.left_out == 9 && e.waiting == others + 1 + 2, "it tells what is missing, the small ones, the short one and two large ones: " + std::to_string(e.left_out) + ", " + std::to_string(e.waiting) + " of " + std::to_string(others));
	check(r.largest < 4u << 20 && r.largest > 2u << 20, "the last group stays below 4 MiB: " + std::to_string(r.largest));
	check(!r.enc->Item(SI_PURE, 1, 0, "x", 1) && !r.enc->Waiting(), "after the end nothing is taken");

	// The other records of the group have taken the room: END comes all the same.
	r.begin();
	for (int i = 0; i < 3; ++i) r.enc->Item(SI_TABLE, 1, 0, big.data(), big.size());
	r.out.Now(kSecond);
	for (int i = 0; i < 20; ++i) r.out.Put(BT_CAM, kSecond, 1, big.data(), 200000);
	r.enc->TakeEnd(r.out);
	r.close();
	const SStream t = r.stream();
	check(t.bundles.size() == 1 && t.bundles[0].items.size() == 1 && Decode(t.bundles[0].items[0].bytes.data(), 12, e) && e.waiting == 3 && !e.left_out, "only END");
}

static void test_snapshots()
{
	SRun r;
	const Bytes console = noise(20000);
	r.run(7 * kSecond);
	r.enc->Item(SI_CONSOLE, 1, 5, console.data(), console.size());
	r.snapshot();
	const std::vector<SRec> first = r.recs;
	r.run(4 * kSecond);
	r.enc->Item(SI_CONSOLE, 1, 6, console.data(), 100);
	r.snapshot();
	const std::vector<SRec> second = r.recs;
	r.run(10 * kSecond);
	r.end();
	const SStream a = read(first, r.key, r.take, r.head), b = read(second, r.key, r.take, r.head), c = r.stream();
	check(a.good && b.good, "both copies open: " + a.why + b.why);
	std::string text;
	std::string beats;
	for (const SBundle& x : c.bundles)
	{
		for (const SPiece& p : x.items) text += p.type == SI_END ? (p.bytes[0] == SEK_SNAPSHOT ? 'N' : 'E') : p.more ? '+' : 'c';
		if (x.t % (5 * kSecond) == 0) beats += std::to_string(x.t / kSecond) + " ";
	}
	size_t ends = 0;
	for (char ch : text) ends += ch == 'N';
	check(ends == 2 && text.back() == 'E' && text.find("cN") != std::string::npos && text.find("cN", text.find('N') + 1) != std::string::npos, "each closes what it holds: " + text);
	check(beats == "5 10 15 20 ", "the snapshots do not move the beat: " + beats);
	const SPiece& last = a.bundles.back().items[0];
	check(a.bundles.back().items.size() == 1 && last.type == SI_END && a.joined()[0].bytes == console, "the first copy holds the text and ends with END");
	eq(c.nonces.size(), [&] { size_t n = 0; for (const SRec& x : r.recs) n += x.type == SEALED_PART; return n; }(), "a pair of key and nonce for every piece");
	check(r.source.calls == "SBNBNBBE", "the source hears of it: " + r.source.calls);

	// Two in the same moment.
	r.begin();
	r.run(kSecond);
	r.snapshot();
	r.snapshot();
	r.end();
	eq(r.stream().bundles.size(), 39, "three times the same flush");
}

static void test_changes()
{
	SRun r;
	const Bytes big = noise(100000);
	r.enc->Item(SI_TABLE, 1, 0, big.data(), big.size());
	r.run(16 * kSecond);
	r.end();
	r.stream();
	int opened = 0, tries = 0;
	auto attempt = [&](const std::vector<SRec>& v, const std::string& what) { ++tries; if (read(v, r.key, r.take, r.head).good) { ++opened; check(false, what + " is not noticed"); } };
	for (size_t i = 0; i < r.recs.size(); ++i)
	{
		if (i > 7 && i + 3 < r.recs.size()) continue;
		const size_t bits = r.recs[i].body.size() * 8, step = bits > 500 ? bits / 80 | 1 : 1;
		for (size_t bit = 0; bit < bits; bit += step)
		{
			if (i == 0 && bit >= 8 && bit < 16) continue;		// the status: nothing opens behind another one, below
			std::vector<SRec> v = r.recs;
			v[i].body[bit / 8] ^= 1 << (bit % 8);
			attempt(v, "bit " + std::to_string(bit) + " of record " + std::to_string(i));
		}
	}
	std::vector<SRec> v = r.recs;
	v[0].body[1] = 1;
	attempt(v, "a status in front of a stream");
	// Each bundle but the last is a TWIN and four PARTs.
	std::vector<size_t> twins;
	for (size_t i = 0; i < r.recs.size(); ++i) if (r.recs[i].type == SEALED_TWIN) twins.push_back(i);
	v = r.recs;
	v.erase(v.begin() + twins[1], v.begin() + twins[2]);
	attempt(v, "a bundle taken out");
	check(!read(v, r.key, r.take, r.head, true).good, "also when numbers may be missing");
	v = r.recs;
	for (int i = 0; i < 5; ++i) std::swap(v[twins[1] + i], v[twins[2] + i]);
	attempt(v, "two bundles in another order");
	v = r.recs;
	std::swap(v[2], v[3]);
	attempt(v, "two pieces in another order");
	v = r.recs;
	v.erase(v.begin() + 5);
	attempt(v, "the last piece taken out");
	eq(opened, 0, "changes that open, of " + std::to_string(tries));
	uint8_t moved[16];
	memcpy(moved, r.take, 16);
	moved[0] ^= 1;
	SSha256 head = r.head;
	head.b[0] ^= 1;
	check(!read(r.recs, r.key, moved, r.head).good && !read(r.recs, r.key, r.take, head).good, "another take, another HEAD");
	// The same x with the other y.
	v = r.recs;
	SPublicKey e;
	memcpy(e.xy, r.recs[0].body.data() + 10, 64);
	static const uint8_t p[32] = { 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
	for (int i = 31, borrow = 0; i >= 0; --i)
	{
		const int d = p[i] - e.xy[32 + i] - borrow;
		e.xy[32 + i] = (uint8_t)d;
		borrow = d < 0;
	}
	memcpy(&v[0].body[10], e.xy, 64);
	check(OnCurveP256(e) && read(v, r.key, r.take, r.head).why == "TWIN does not open", "-E does not open the stream");
}

// Nothing works: the stream says so and stays empty.
static void test_status()
{
	SPublicKey off = {};
	CSealedEncoder enc(&off);
	CGroupOut out;
	uint8_t take[16] = { 1 };
	check(out.TakeStart(SPrivacyNames(), 0, 1000000, take), "TakeStart");
	enc.TakeStart(out);
	check(!enc.Item(SI_PURE, 1, 0, "x", 1), "no items");
	for (int i = 1; i < 400; ++i) { out.Now(i * 50000); enc.Idle(out.Now(), out); enc.AfterSeal(out.Now(), out); }
	enc.Snapshot(out);
	enc.TakeEnd(out);
	SGroupBlock b;
	CRecordReader r;
	uint64_t t;
	uint8_t type;
	const uint8_t* body;
	size_t n;
	SSealedOpen o;
	check(out.Block(b) && b.type == BT_SEALED && b.records == 1, "one record");
	r.Begin(b.payload, b.size, b.t_us);
	check(r.Next(t, type, body, n) && type == SEALED_OPEN && Decode(body, n, o) && o.status == SEAL_AGREE && o.version == 1, "OPEN with the step that failed");
	const uint8_t none[64] = {};
	check(!memcmp(o.ephemeral, none, 64) && !memcmp(o.key_id, SealKeyId(off).b, 8) && !out.Block(b), "and nothing else");
}

// The group has no room: the number is used up, the items come with the next bundle, and the rest of the stream opens.
static void test_no_room()
{
	SRun r;
	const Bytes fill(200000), console = noise(3000);
	// Nothing of a bundle is there: the state goes on from the bundle before, so the rest can be checked.
	r.run(5 * kSecond);
	while (r.out.Put(BT_CAM, r.out.Now(), 1, fill.data(), fill.size())) {}
	while (r.out.Put(BT_CAM, r.out.Now(), 1, fill.data(), 30)) {}
	r.out.Now(10 * kSecond);
	r.enc->AfterSeal(r.out.Now(), r.out);
	r.close();
	r.run(10 * kSecond);
	r.end();
	check(read(r.recs, r.key, r.take, r.head).why == "number of a bundle" && r.stream(true).bundles.size() == 12, "one bundle is missing, the others open");
	r.begin();
	r.lost = 0;
	r.run(5 * kSecond);
	r.close();
	while (r.out.Put(BT_CAM, r.out.Now(), 1, fill.data(), fill.size())) {}
	while (r.out.Put(BT_CAM, r.out.Now(), 1, fill.data(), 30)) {}
	r.enc->Item(SI_CONSOLE, 1, 0, console.data(), console.size());
	r.out.Now(10 * kSecond);
	r.enc->AfterSeal(r.out.Now(), r.out);
	r.close();
	check(r.lost >= 3, "the loss is counted");
	// Room for the TWIN and not for the PART.
	while (r.out.Put(BT_CAM, r.out.Now(), 1, fill.data(), fill.size())) {}
	while (r.out.Put(BT_CAM, r.out.Now(), 1, fill.data(), 3000)) {}
	r.out.Now(15 * kSecond);
	r.enc->AfterSeal(r.out.Now(), r.out);
	const size_t before = r.recs.size();
	r.close();
	eq(r.recs.size(), before + 1, "a TWIN alone");
	r.run(5 * kSecond);
	r.close();
	std::vector<SRec> v = r.recs;
	check(!read(v, r.key, r.take, r.head, true).good, "a TWIN without pieces is not a bundle");
	// A reader takes its state from the TWIN and goes on.
	SSealedTwin t = {};
	size_t at = 0;
	for (size_t i = 1; i + 1 < v.size(); ++i) if (v[i].type == SEALED_TWIN && v[i + 1].type == SEALED_TWIN) at = i;
	check(at && Decode(v[at].body.data(), v[at].body.size(), t) && t.bundle == 2, "bundle 1 is not there, bundle 2 only its TWIN");
	SPublicKey e;
	STakeKeys k;
	memcpy(e.xy, v[0].body.data() + 10, 64);
	OpenTakeKeys(r.key, r.take, e, k);
	STwin w;
	memcpy(w.a, t.a, 32);
	memcpy(w.b, t.b, 32);
	SSha256 state, named;
	check(OpenTwin(k, 2, w, state) && Decode(v[at + 1].body.data(), v[at + 1].body.size(), t) && t.bundle == 3, "the state behind it");
	memcpy(w.a, t.a, 32);
	memcpy(w.b, t.b, 32);
	uint8_t key[32], nonce[12], aad[kSealedAadSize];
	BundleKey(k, 3, w.a, key);
	check(OpenTwin(k, 3, w, named) && v.size() == at + 6, "bundle 3");
	Bytes plain(kSealedFull);
	for (uint32_t i = 0; i < 4; ++i)
	{
		SSealedPart p = {};
		SealedNonce(i, nonce);
		check(Decode(v[at + 2 + i].body.data(), v[at + 2 + i].body.size(), p) && p.n == kSealedPiece, "a piece of it");
		SealedAad(r.take, 3, i, p.flags, aad);
		check(AeadOpen(key, nonce, aad, sizeof(aad), p.bytes, p.n, &plain[i * kSealedPiece], p.tag), "opens");
	}
	check(!memcmp(SealStateNext(state, 3, Sha256(plain.data(), plain.size())).b, named.b, 32), "goes on from it");
	uint32_t raw;
	memcpy(&raw, plain.data(), 4);
	Bytes items(raw + 1);
	CInflater z;
	check(raw == kSealedItemHead + 3000 && z.DecompressPadded(&plain[4], plain.size() - 4, items.data(), raw) && !memcmp(&items[16], console.data(), 3000),
		"and holds the item that found no room before");
}

// The way through the ring.
static void test_push()
{
	SRun r;
	check(RingOpen(nullptr), "ring");
	auto drain = [&](int leave_out) {
		SRingBatch b;
		SRingRecord rec;
		const uint8_t* p;
		RingSwap(b);
		for (int i = 0; RingNext(b, rec, p); ++i) if (i != leave_out && rec.type == RT_SEALED_ITEM) r.enc->Fact(rec.type, 77, p, rec.len, r.out);
	};
	const Bytes big = noise(1000000);
	for (size_t n : { (size_t)0, (size_t)1, (size_t)65535, (size_t)65536, (size_t)65537, (size_t)131072, big.size() })
		check(SealedPush(SI_CONSOLE, (uint16_t)(n & 0xFFFF), 5, big.data(), n), "push");
	drain(-1);
	SealedPush(SI_PURE, 1, 5, big.data(), 200000);		// four facts
	drain(2);		// cannot happen with one pusher: a piece is missing, so the item is left out
	SealedPush(SI_MOUNT, 1, 5, big.data(), 200000);
	drain(3);		// the last one was refused
	SealedPush(SI_CODE, 1, 5, big.data(), 200000);
	drain(0);		// the first one lies before the take
	SealedPush(SI_ARCHIVE, 1, 5, "end", 3);
	drain(-1);
	for (int i = 0; i < 20; ++i) if (!SealedPush(SI_CONFIG, 1, 5, big.data(), big.size())) break;
	check(RingDropped() == 1, "a full ring counts one loss and the rest is not tried");
	drain(-1);
	check(r.enc->Waiting() <= 8u << 20, "the limit holds for pieces too");
	RingClose();
	for (int i = 0; i < 12; ++i) r.run(5 * kSecond);
	r.end();
	std::string got;
	size_t bytes = 0;
	SSealedEnd e = {};
	for (const SPiece& p : r.stream().joined())
	{
		if (p.type == SI_CONSOLE) { check(p.bytes.size() % 65536 == p.version && !memcmp(p.bytes.data(), big.data(), p.bytes.size()) && p.t == 77, "the bytes"); bytes += p.bytes.size(); }
		if (p.type == SI_CONFIG && !p.more) check(p.bytes == big, "a whole item");
		if (p.type == SI_END) Decode(p.bytes.data(), p.bytes.size(), e);
		got += std::to_string(p.type) + " ";
	}
	check(got.substr(0, 20) == "3 3 3 3 3 3 3 7 8 8 " && bytes == 1 + 65535 + 65536 + 65537 + 131072 + big.size(), "the items: " + got);
	check(e.left_out >= 3, "PURE, MOUNT and the CONFIG that the ring cut are told: " + std::to_string(e.left_out));
}

// One item may take all the room for waiting items; the ring lets a little less through at once, so it is emptied here
// between the facts of the longest ones.
static void test_push_long()
{
	const size_t longest = (4608 << 10) - 40;		// of the third class
	const Bytes big = noise((size_t)9 << 19);
	for (size_t n : { (size_t)4 << 20, ((size_t)4 << 20) + 1, (size_t)9 << 19, longest, longest + 1 })
	{
		SRun r;
		if (n <= (size_t)4 << 20)
		{
			check(RingOpen(nullptr) && SealedPush(SI_TABLE, 1, 5, big.data(), n), "push");
			SRingBatch b;
			SRingRecord rec;
			const uint8_t* p;
			RingSwap(b);
			while (RingNext(b, rec, p)) r.enc->Fact(rec.type, 77, p, rec.len, r.out);
			RingClose();
		}
		else
		{
			std::vector<uint64_t> fact(1 + kSealedPushPiece / 8);
			for (size_t at = 0; at < n; at += kSealedPushPiece)
			{
				const size_t part = n - at < kSealedPushPiece ? n - at : (size_t)kSealedPushPiece;
				const SFactSealed f = { (uint16_t)(SI_TABLE | (at ? SFS_GOES_ON : 0) | (at + part < n ? SFS_MORE : 0)), 1, (uint32_t)n };
				memcpy(fact.data(), &f, sizeof(f));
				memcpy((uint8_t*)fact.data() + sizeof(f), big.data() + at, part);
				r.enc->Fact(RT_SEALED_ITEM, 77, fact.data(), (uint32_t)(sizeof(f) + part), r.out);
			}
		}
		const bool fits = n <= longest;
		eq(r.enc->Waiting(), fits ? n + 40 : 0, "an item of " + std::to_string(n) + " bytes waits");
		check(!fits || !r.enc->Item(SI_TABLE, 1, 5, big.data(), longest - n + 1), "and nothing more than the rest");
		r.enc->Wipe();
		r.begin();
		eq(r.enc->Item(SI_TABLE, 1, 5, big.data(), n), fits, "the same without the ring");
	}
}

static void test_tint()
{
	SRun r;
	uint32_t slot = 9, bits = 9;
	const uint64_t us = kSecond;		// the clock of the test has 1 MHz
	r.run(1 * us);
	const SStream s = r.stream();
	check(SealedTintWord(r.take, 3999999, slot, bits) && slot == 0 && bits == TintBits(s.keys, 0), "the first slot");
	check(SealedTintWord(r.take, 4000000, slot, bits) && slot == 1 && bits == TintBits(s.keys, 1), "the next one is there before it begins");
	check(!SealedTintWord(r.take, 8000000, slot, bits) && !slot && !bits, "the one behind it is not");
	r.run(4 * us);
	check(SealedTintWord(r.take, 8000000, slot, bits) && slot == 2 && bits == TintBits(s.keys, 2) && !SealedTintWord(r.take, 3000000, slot, bits), "later");
	uint8_t other[16] = {};
	check(!SealedTintWord(other, 5000000, slot, bits), "another take");
	r.end();
	check(!SealedTintWord(r.take, 5000000, slot, bits), "after the end");
}

static void test_wipe()
{
	SRun r;
	r.run(kSecond);
	const STakeKeys k = r.stream().keys;
	check(holds(r.enc, sizeof(*r.enc), k.seal, 32) && holds(r.enc, sizeof(*r.enc), k.twin, 32) && holds(r.enc, sizeof(*r.enc), k.mark, 32), "the keys of a running take");
	r.end();
	check(!holds(r.enc, sizeof(*r.enc), k.seal, 8) && !holds(r.enc, sizeof(*r.enc), k.twin, 8) && !holds(r.enc, sizeof(*r.enc), k.mark, 8), "are gone at its end");
	r.begin();
	r.run(kSecond);
	const STakeKeys m = r.stream().keys;
	r.enc->Item(SI_PURE, 1, 0, "x", 1);
	r.enc->Wipe();
	check(!holds(r.enc, sizeof(*r.enc), m.seal, 8) && memcmp(&k, &m, 32) && !r.enc->Waiting(), "and after Wipe alone");
	const size_t n = r.recs.size();
	r.run(6 * kSecond);
	r.end();
	eq(r.recs.size(), n, "then nothing is written");
}

// The process dies: the keys go at once, wherever the encoder stands, and nothing is sealed without them.
static void test_wipe_now()
{
	SRun r;
	r.run(6 * kSecond);
	const STakeKeys k = r.stream().keys;
	const size_t n = r.recs.size();
	r.source.f = [&](ESealedAsk, uint64_t, CSealedEncoder& out) { out.WipeNow(); };		// in the middle of a bundle
	r.run(5 * kSecond);
	check(!holds(r.enc, sizeof(*r.enc), k.seal, 8) && !holds(r.enc, sizeof(*r.enc), k.twin, 8) && !holds(r.enc, sizeof(*r.enc), k.mark, 8), "no key after WipeNow");
	eq(r.recs.size(), n, "the bundle that was being made is not written");
	eq(r.lost, 1, "and counted");
	r.run(10 * kSecond);
	r.end();
	check(r.recs.size() == n && r.source.calls == "SBB", "nothing more comes: " + r.source.calls);
	r.source.f = nullptr;
	r.begin();
	r.run(6 * kSecond);
	eq(r.stream().bundles.size(), 1, "a later take has its stream");
}

// SrmSealedSource: the settings, the configuration and the moments.
static void test_source()
{
	SRun r;
	memcpy(r.names.user, "runner", 7);
	CSealedSource source(*r.enc);
	auto begin = [&] { r.begin(); source.TakeStart(r.out); };
	auto console = [&](const std::string& text, uint32_t always, uint64_t t) {
		Bytes b(4 + text.size());
		memcpy(b.data(), &always, 4);
		memcpy(b.data() + 4, text.data(), text.size());
		source.Fact(RF_CONSOLE, t, b.data(), (uint32_t)b.size(), r.out);
	};
	begin();
	const std::string text = "cdkey 1234\r\nbind_console start client(1.2.3.4/psw=geheim) kF9\n\r\nname runner\r\na\tb";
	console(text, 1, 5);
	console(text, 0, 6);				// the same: not again
	console(text + "c", 0, 7);
	console(text + "c", 1, 8);
	source.Fact(RF_CONSOLE, 1, "x", 1, r.out);
	source.Fact(RF_CONSOLE + 1, 1, text.data(), 8, r.out);

	// The dump of the configuration: whole once, then only its hash until that changes.
	const Bytes dump = noise(150000), other = noise(1000);
	SSha256 h1 = Sha256("1", 1), h2 = Sha256("2", 1);
	auto run = [&](const Bytes& b, const SSha256* hash, uint64_t t) {
		for (size_t at = 0; at < b.size(); at += 60000) source.ConfigPiece(!at, b.data() + at, (uint32_t)(b.size() - at < 60000 ? b.size() - at : 60000), t + at);
		if (hash) source.ConfigEnd(hash);
	};
	run(other, nullptr, 20);
	source.ConfigEnd(nullptr);			// a piece was lost
	run(other, nullptr, 21);			// and one run was given up in the middle
	run(dump, &h1, 22);
	const size_t waits = r.enc->Waiting();
	run(dump, &h1, 23);
	check(!source.ConfigAgain() && r.enc->Waiting() == waits, "the same configuration needs no memory");
	run(other, &h2, 24);
	check(r.enc->Waiting() == waits && source.ConfigAgain() && !source.ConfigAgain(), "another one is asked for once");
	run(other, &h2, 25);
	run(other, &h2, 26);
	check(!source.ConfigAgain(), "and then it is known");
	r.run(6 * kSecond);
	std::string got;
	std::vector<SPiece> config;
	for (const SPiece& p : r.stream().joined())
	{
		if (p.type == SI_CONSOLE) got += std::to_string(p.t) + "[" + std::string(p.bytes.begin(), p.bytes.end()) + "]";
		if (p.type == SI_CONFIG) config.push_back(p);
	}
	const std::string lines = "cdkey ***\nbind_console start client(%address%/psw=***) kF9\nname %user%\na?b";
	check(got == "5[" + lines + "\n]7[" + lines + "c\n]8[" + lines + "c\n]", "the settings: " + got);
	check(config.size() == 2 && config[0].bytes == dump && config[0].t == 22 && config[1].bytes == other && config[1].t == 25, "the configuration, twice");

	// One that finds no room comes with a later run, but one that never does is not tried for ever.
	begin();
	const Bytes large(3000000, 'c'), fill(250000, 't'), endless(4500000, 'e');
	while (r.enc->Item(SI_LOOSETEXT, 1, 1, fill.data(), fill.size())) {}
	run(large, &h1, 30);
	r.run(1200 * kSecond);
	run(large, &h1, 31);
	run(large, &h1, 32);
	r.run(1200 * kSecond);
	config.clear();
	for (const SPiece& p : r.stream().joined()) if (p.type == SI_CONFIG) config.push_back(p);
	check(config.size() == 1 && config[0].bytes == large && config[0].t == 31, "the refused configuration comes once, with the next run");
	begin();
	for (uint64_t t = 40; t < 45; ++t) run(endless, &h1, t);
	r.end();
	SSealedEnd refused = {};
	check(Decode(r.stream().bundles.back().items.at(0).bytes.data(), 12, refused) && refused.left_out == 3, "three tries: " + std::to_string(refused.left_out));

	// The next take begins anew.
	begin();
	console(text, 0, 5);
	run(dump, &h2, 5);
	check(r.enc->Waiting() > dump.size(), "both are in the next take");

	// One moment in every 5 s, anywhere in them: also in the time between a beat and the seal that its bundle waits for.
	int tenth[10] = {}, moments = 0;
	for (int take = 0; take < 50; ++take)
	{
		begin();
		int in[21] = {};
		for (uint64_t at = 0; at < 100 * kSecond; at += 10000)
		{
			if (at % (5 * kSecond) == 600000) source.Beat(SA_BEAT, at, *r.enc);
			if (at % (5 * kSecond) == 700000) source.Beat(SA_SNAPSHOT, at, *r.enc);
			if (!source.WitnessDue(at)) continue;
			++moments;
			// A moment in the last 10 ms is seen at the next step.
			++in[(at ? at - 1 : 0) / (5 * kSecond)];
			++tenth[(at ? at - 1 : 0) % (5 * kSecond) / (kSecond / 2)];
		}
		for (int k = 0; k < 19; ++k) check(in[k] == 1, "one moment in part " + std::to_string(k) + ": " + std::to_string(in[k]));
	}
	std::string spread;
	for (int n : tenth) spread += std::to_string(n) + " ";
	printf("  moments in each half second: %s\n", spread.c_str());
	for (int n : tenth) check(n > moments / 20 && n < moments / 5, "spread over the whole beat: " + spread);
	// Beats that the writer missed: the part it wakes up in gets its moment in what is left of it.
	begin();
	source.WitnessDue(~0ull);
	source.WitnessDue(~0ull);
	source.Beat(SA_BEAT, 33 * kSecond, *r.enc);
	check(!source.WitnessDue(33 * kSecond - 1) && source.WitnessDue(35 * kSecond), "behind a gap");
	check(!source.WitnessDue(35 * kSecond - 1) && source.WitnessDue(40 * kSecond) && !source.WitnessDue(~0ull), "and the next one");
	begin();
	source.Wipe();
	check(!source.WitnessDue(~0ull), "none without a take");
}

// Frames far faster than the rate of the records A: the frame that takes the sample and the one in front of it have one each.
static void test_moment_records()
{
	CMomentRecords m;
	uint32_t taken = 0, records = 0;
	bool before = false;
	for (uint32_t frame = 0; frame < 1000; ++frame) {
		check(!m.NoPoint(), "every frame had its point");
		const bool sample = m.Frame(false);
		const bool record = m.SamplePoint(frame % 100 == 7 || frame == 308);
		if (sample) check(record && before, "a record on both sides, frame " + std::to_string(frame));
		taken += sample;
		records += record;
		before = record;
	}
	check(taken == 11 && records == 21, "every moment once, and no other record: " + std::to_string(taken) + ", " + std::to_string(records));

	// A load between the two: not while the level is still there, and behind it with new records.
	m.Reset();
	check(m.SamplePoint(true) && !m.LoadStep(false, true) && !m.LoadStep(true, true), "a load waits");
	check(!m.Frame(false) && m.SamplePoint(false) && m.Frame(false) && m.SamplePoint(false) && !m.Frame(false) && !m.SamplePoint(false), "taken behind it");
	check(m.SamplePoint(true) && m.LoadStep(false, false) && !m.LoadStep(false, false) && !m.Frame(false), "without a level in the load itself");
	check(m.LoadStep(true, false) && !m.SamplePoint(false), "a moment in a load");

	// Frames without a sample point.
	m.Reset();
	check(!m.Frame(false) && m.NoPoint() && m.Frame(true) && m.NoPoint() && !m.Frame(false), "taken at once");
	check(m.SamplePoint(false) && !m.NoPoint() && !m.SamplePoint(false), "and one record behind it");
}

// A setting that changes in every frame: one pair a second, the newest state, and what is long still gets into the file.
static void test_names_since()
{
	CNamesSince n;
	char text[64];
	n.Text(text, sizeof(text));
	check(!text[0], "no name");
	const char* const one[] = { "a", "game time x1000" }, * const two[] = { "b", "a" };
	n.Add(one, 2);
	n.Add(two, 2);
	n.Text(text, sizeof(text));
	check(!strcmp(text, "a, game time x1000, b"), std::string("every name once: ") + text);
	n.Text(text, 20);
	check(!strcmp(text, "a, game time x1000"), std::string("what does not fit is left out: ") + text);
	n.Restart(two, 1);
	n.Text(text, sizeof(text));
	check(!strcmp(text, "b"), std::string("anew: ") + text);
	std::vector<std::string> many;
	for (int i = 0; i < 300; ++i) many.push_back(std::to_string(i));
	for (const std::string& s : many) { const char* p = s.c_str(); n.Add(&p, 1); }
	char room[4096];
	n.Text(room, sizeof(room));
	check(std::string(room).substr(0, 10) == "b, 0, 1, 2", "more names than there is room for");
}

static void test_change_pace()
{
	CChangePace pace;
	pace.Sent(7, 100);
	check(!pace.Due(7, 5000, 1000), "nothing has changed");
	check(!pace.Due(8, 1099, 1000) && pace.Due(8, 1100, 1000) && pace.Changes(8) == 1, "the first change behind a second");
	pace.Sent(8, 1100);
	check(!pace.Due(8, 9000, 1000) && !pace.Due(20, 2000, 1000) && pace.Due(20, 2100, 1000) && pace.Changes(20) == 12, "the changes are counted");

	SRun r;
	const Bytes extents = noise(165000);
	uint32_t serial = 0, sent = 0;
	CChangePace p;
	p.Sent(0, 0);
	for (uint64_t t = 0; t < 30 * kSecond; t += 10000)
	{
		++serial;
		if (p.Due(serial, t, kSecond))
		{
			p.Sent(serial, t);
			++sent;
			const Bytes a(721, (uint8_t)serial), b(1400, (uint8_t)sent);
			check(r.enc->Item(SI_CONDITIONS, 1, t, a.data(), a.size()) && r.enc->Item(SI_PURE, 1, t, b.data(), b.size()), "room");
		}
		if (t == kSecond) check(r.enc->Item(SI_EXTENTS, 1, t, extents.data(), extents.size()), "room");
		if (t % 50000 == 40000) r.run(50000);
	}
	eq(sent, 29, "pairs");
	bool whole = false;
	for (const SPiece& x : r.stream().joined()) whole = whole || (x.type == SI_EXTENTS && x.bytes == extents);
	check(whole, "the item of a later class is whole");
}

// The seal behind a flush: at its time, and when the work was longer than that, at one of few places.
static void test_hold()
{
	CGroupOut out;
	out.HoldStep();
	check(out.HoldOver() && !out.HoldLeftUs(), "nothing holds");
	out.HoldSeal(300);
	out.HoldStep();
	const uint64_t left = out.HoldLeftUs();
	check(left > 200000 && left <= 300000, "a time that is not over stays: " + std::to_string(left));
	uint64_t most = 0;
	for (int i = 0; i < 100000; ++i)
	{
		out.HoldSeal(300);
		const uint64_t now = out.HoldLeftUs();
		most = now > most ? now : most;
	}
	check(most <= 300000, "never more than was asked for: " + std::to_string(most));
	out.HoldSeal(20);
	const uint64_t begin = now_us();
	while (now_us() - begin < 60000) {}
	check(out.HoldOver(), "over");
	out.HoldStep();
	const uint64_t next = out.HoldLeftUs();
	check(next > 380000 && next < 465000, "then it is 500 ms later: " + std::to_string(next));
	out.HoldDone();
	check(out.HoldOver(), "done");
}

static void test_build_key()
{
	char* path = nullptr;
	size_t size = 0;
	if (_dupenv_s(&path, &size, "SRM_SEAL_KEY_FILE") || !path) { printf("  not run: SRM_SEAL_KEY_FILE names no file\n"); return; }
	FILE* f = nullptr;
	fopen_s(&f, path, "rb");
	free(path);
	if (!check(f != nullptr, "the key file")) return;
	SPrivateKey k = {};
	char line[256];
	auto unhex = [](const char* s, uint8_t* out, size_t n) { for (size_t i = 0; i < n; ++i) { unsigned v = 0; sscanf_s(s + 2 * i, "%2x", &v); out[i] = (uint8_t)v; } };
	while (fgets(line, sizeof(line), f))
	{
		if (!strncmp(line, "d=", 2) && strlen(line) >= 66) unhex(line + 2, k.d, 32);
		if (!strncmp(line, "xy=", 3) && strlen(line) >= 131) unhex(line + 3, k.pub.xy, 64);
	}
	fclose(f);
	CAgreementKey holder;
	check(holder.Import(k) && !memcmp(k.pub.xy, SealPublicKey().xy, 64), "it is the private half of the key of this build");
	SecureWipe(&k, sizeof(k));
	CSealedEncoder& enc = SealedEncoder();
	CGroupOut out;
	uint8_t take[16];
	RandomBytes(take, 16);
	const SSha256 head = Sha256("head", 4);
	check(out.TakeStart(SPrivacyNames(), 0, 1000000, take, &head), "TakeStart");
	enc.TakeStart(out);
	enc.Item(SI_CONDITIONS, 1, 0, "pure=1", 6);
	out.Now(5 * kSecond);
	enc.AfterSeal(out.Now(), out);
	enc.TakeEnd(out);
	std::vector<SRec> recs;
	SGroupBlock b;
	while (out.Block(b))
	{
		CRecordReader r;
		r.Begin(b.payload, b.size, b.t_us);
		SRec rec = {};
		const uint8_t* body;
		size_t n;
		while (r.Next(rec.t, rec.type, body, n)) { rec.body.assign(body, body + n); recs.push_back(rec); }
	}
	const SStream s = read(recs, holder, take, head);
	check(s.good && s.bundles.size() == 13 && s.bundles[0].items.size() == 1 && s.bundles[0].items[0].bytes == Bytes({ 'p', 'u', 'r', 'e', '=', '1' }), "its holder reads the stream: " + s.why);
}

// Only the value leaves the encoder, and only during a take.
static void test_probe()
{
	SRun r;
	uint64_t v3 = 0, v4 = 0;
	check(r.enc->ProbeValue(3, v3) && r.enc->ProbeValue(4, v4) && v3 != v4, "two values");
	r.end();
	const SStream s = r.stream();
	const uint8_t text[] = { 'p', 'r', 'o', 'b', 'e', 3, 0, 0, 0 };
	const SSpan part = { text, sizeof(text) };
	uint8_t mac[32];
	HmacSha256(s.keys.mark, sizeof(s.keys.mark), &part, 1, mac);
	uint64_t want = 0;
	for (int i = 7; i >= 0; --i) want = want << 8 | mac[i];
	eq(v3, want, "the value of number 3");
	check(!r.enc->ProbeValue(3, v3), "none behind the take");
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	setvbuf(stdout, nullptr, _IONBF, 0);
#define RUN(test) printf("%s\n", #test); test()
	RUN(test_records);
	RUN(test_items);
	RUN(test_schedule);
	RUN(test_beat);
	RUN(test_short_takes);
	RUN(test_flush_number);
	RUN(test_due_at_end);
	RUN(test_slow_flush);
	RUN(test_slow_look);
	RUN(test_cut);
	RUN(test_classes);
	RUN(test_config_beside_names);
	RUN(test_large_others);
	RUN(test_last);
	RUN(test_pieces);
	RUN(test_full);
	RUN(test_snapshots);
	RUN(test_changes);
	RUN(test_status);
	RUN(test_no_room);
	RUN(test_push);
	RUN(test_push_long);
	RUN(test_tint);
	RUN(test_probe);
	RUN(test_wipe);
	RUN(test_wipe_now);
	RUN(test_source);
	RUN(test_names_since);
	RUN(test_moment_records);
	RUN(test_change_pace);
	RUN(test_hold);
	RUN(test_build_key);
	if (g_fail) printf("FAILED: %d of %d checks\n", g_fail, g_checks);
	else printf("all ok, %d checks\n", g_checks);
	return g_fail ? 1 : 0;
}
