// Standalone unit test of srm_demo/crypto/SrmSeal (not part of any vcxproj). From Git Bash at the root of the
// repository, plain and with the arithmetic of the game:
//
//   C=../srm_demo/crypto; F="$C/SrmSeal.cpp $C/SrmSha256.cpp $C/SrmCryptoCng.cpp"
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_seal_test /O2 /MD $F"
//   ... and the same line with /arch:SSE /fp:fast /DSRM_TEST_X87_24
//
// Published vectors: RFC 4231 (HMAC), RFC 5869 (HKDF), test case 16 of the GCM submission to NIST (AES-256 with
// additional data), the first P-256 vector of NIST's test file for ECDH.
#include "srm_demo/crypto/SrmSeal.h"

#if defined(_WINDOWS_) || defined(_WINDEF_) || defined(__BCRYPT_H__)
#error SrmSeal.h includes a Windows header
#endif

#include "srm_demo/crypto/SrmSealKey.inc"

#include <float.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

using namespace srmd;
typedef std::vector<unsigned char> Bytes;

static int g_fail = 0, g_checks = 0;

static void check(bool ok, const std::string& what)
{
	++g_checks;
	if (ok) return;
	++g_fail;
	printf("FAIL: %s\n", what.c_str());
}

static Bytes unhex(const std::string& s)
{
	Bytes b(s.size() / 2);
	for (size_t i = 0; i < b.size(); ++i)
	{
		unsigned v = 0;
		sscanf_s(s.c_str() + i * 2, "%2x", &v);
		b[i] = (unsigned char)v;
	}
	return b;
}
static bool equal(const void* p, const char* hex) { const Bytes b = unhex(hex); return !memcmp(p, b.data(), b.size()); }
template <class T> static bool same(const T& a, const T& b) { return !memcmp(&a, &b, sizeof(T)); }
static bool zero(const void* p, size_t n)
{
	for (size_t i = 0; i < n; ++i) if (static_cast<const unsigned char*>(p)[i]) return false;
	return true;
}
static SPublicKey point(const char* x, const char* y)
{
	SPublicKey k;
	memcpy(k.xy, unhex(x).data(), 32);
	memcpy(k.xy + 32, unhex(y).data(), 32);
	return k;
}

static const char* const kP = "ffffffff00000001000000000000000000000000ffffffffffffffffffffffff";
static const char* const kGx = "6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296";
static const char* const kGy = "4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5";
// NIST: the other side, our private number, our point, the shared x.
static const char* const kQx = "700c48f77f56584c5cc632ca65640db91b6bacce3a4df6b42ce7cc838833d287";
static const char* const kQy = "db71e509e3fd9b060ddb20ba5c51dcc5948d46fbf640dfe0441782cab85fa4ac";
static const char* const kOwn = "7d7dc5f71eb29ddaf80d6214632eeae03d9058af1fb6d22ed80badb62bc1a534";
static const char* const kOwnX = "ead218590119e8876b29146ff89ca61770c4edbbf97d38ce385ed281d8a6b230";
static const char* const kOwnY = "28af61281fd35e2fa7002523acc85a429cb06ee6648325389f59edfce1405141";
static const char* const kShared = "46fc62106420ff012e54a434fbdd2d25ccc5852060561e68040dd7778997bd7b";

// p - v, big-endian
static void negate(unsigned char v[32])
{
	const Bytes p = unhex(kP);
	int borrow = 0;
	for (int i = 31; i >= 0; --i)
	{
		const int d = p[i] - v[i] - borrow;
		v[i] = (unsigned char)d;
		borrow = d < 0;
	}
}

static void test_hmac()
{
	struct SCase { std::string key, data, mac; };
	const std::string aa(262, 'a');
	const SCase cases[] = {
		{ "0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b", "4869205468657265", "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7" },
		{ "4a656665", "7768617420646f2079612077616e7420666f72206e6f7468696e673f", "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843" },
		{ std::string(40, 'a'), [] { std::string s; for (int i = 0; i < 50; ++i) s += "dd"; return s; }(), "773ea91e36800e46854db8ebd09181a72959098b3ef8c122d9635514ced565fe" },
		{ aa, "54657374205573696e67204c6172676572205468616e20426c6f636b2d53697a65204b6579202d2048617368204b6579204669727374",
			"60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54" },
	};
	int number = 0;
	for (const SCase& c : cases)
	{
		const Bytes key = unhex(c.key), data = unhex(c.data);
		unsigned char out[32];
		const SSpan whole = { data.data(), data.size() };
		HmacSha256(key.data(), key.size(), &whole, 1, out);
		check(equal(out, c.mac.c_str()), "RFC 4231, case " + std::to_string(++number));
		const SSpan parts[] = { { data.data(), 3 }, { nullptr, 0 }, { data.data() + 3, data.size() - 3 } };
		HmacSha256(key.data(), key.size(), parts, 3, out);
		check(equal(out, c.mac.c_str()), "the same in parts");
	}
}

static void test_hkdf()
{
	auto run = [](const Bytes& ikm, const Bytes& salt, const Bytes& info, const char* okm, const char* what) {
		Bytes out(strlen(okm) / 2);
		check(Hkdf(salt.data(), salt.size(), ikm.data(), ikm.size(), info.data(), info.size(), out.data(), out.size()) && equal(out.data(), okm), what);
	};
	auto range = [](int from, int to) { Bytes b; for (int i = from; i <= to; ++i) b.push_back((unsigned char)i); return b; };
	run(Bytes(22, 0x0b), range(0, 0x0c), range(0xf0, 0xf9),
		"3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865", "RFC 5869, case 1");
	run(range(0, 0x4f), range(0x60, 0xaf), range(0xb0, 0xff),
		"b11e398dc80327a1c8e7f78c596a49344f012eda2d4efad8a050cc4c19afa97c59045a99cac7827271cb41c65e590e09da3275600c2f09b8367793a9aca3db71"
		"cc30c58179ec3e87c14c01d5c1f3434f1d87", "RFC 5869, case 2");
	run(Bytes(22, 0x0b), Bytes(), Bytes(),
		"8da4e775a563c18f715f802a063c5a31b8a11f5c5ee1879ec3454e5f3c738d2d9d201395faa4b61a96c8", "RFC 5869, case 3");
	Bytes out(255 * 32 + 1, 1);
	check(Hkdf("s", 1, "k", 1, nullptr, 0, out.data(), 255 * 32) && !zero(out.data() + 254 * 32, 32), "the longest output");
	check(!Hkdf("s", 1, "k", 1, nullptr, 0, out.data(), out.size()) && zero(out.data(), out.size()), "one byte more is refused and wiped");
}

static void test_gcm()
{
	const Bytes key = unhex("feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308"), nonce = unhex("cafebabefacedbaddecaf888");
	const Bytes aad = unhex("feedfacedeadbeeffeedfacedeadbeefabaddad2");
	const Bytes plain = unhex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39");
	const Bytes want = unhex("522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662");
	Bytes out(plain.size()), back(plain.size());
	unsigned char tag[16];
	check(AeadSeal(key.data(), nonce.data(), aad.data(), aad.size(), plain.data(), plain.size(), out.data(), tag) && out == want
		&& equal(tag, "76fc6ece0f4e1768cddf8853bb2d551b"), "AES-256-GCM, NIST test case 16");
	check(AeadOpen(key.data(), nonce.data(), aad.data(), aad.size(), out.data(), out.size(), back.data(), tag) && back == plain, "and back");
	back = plain;
	check(AeadSeal(key.data(), nonce.data(), aad.data(), aad.size(), back.data(), back.size(), back.data(), tag) && back == want, "in place");
	check(AeadOpen(key.data(), nonce.data(), aad.data(), aad.size(), back.data(), back.size(), back.data(), tag) && back == plain, "and back in place");

	int refused = 0, tries = 0;
	auto attempt = [&](Bytes k, Bytes n, Bytes a, Bytes c, Bytes t) {
		Bytes to(c.size(), 7);
		++tries;
		if (!AeadOpen(k.data(), n.data(), a.data(), a.size(), c.data(), c.size(), to.data(), t.data()) && zero(to.data(), to.size())) ++refused;
	};
	const Bytes good_tag(tag, tag + 16);
	const Bytes* const inputs[5] = { &key, &nonce, &aad, &want, &good_tag };
	for (int which = 0; which < 5; ++which)
	{
		for (size_t bit = 0; bit < inputs[which]->size() * 8; ++bit)
		{
			Bytes v[5] = { key, nonce, aad, want, good_tag };
			v[which][bit / 8] ^= 1 << (bit % 8);
			attempt(v[0], v[1], v[2], v[3], v[4]);
		}
	}
	attempt(key, nonce, Bytes(aad.begin(), aad.end() - 1), want, good_tag);
	attempt(key, nonce, aad, Bytes(want.begin(), want.end() - 1), good_tag);
	check(refused == tries, "one wrong bit anywhere: refused, and the output is wiped (" + std::to_string(refused) + " of " + std::to_string(tries) + ")");

	check(AeadSeal(key.data(), nonce.data(), nullptr, 0, nullptr, 0, nullptr, tag) && AeadOpen(key.data(), nonce.data(), nullptr, 0, nullptr, 0, nullptr, tag),
		"an empty text");
	tag[0] ^= 1;
	check(!AeadOpen(key.data(), nonce.data(), nullptr, 0, nullptr, 0, nullptr, tag), "its tag counts too");
}

static void test_curve()
{
	check(OnCurveP256(point(kGx, kGy)) && OnCurveP256(point(kQx, kQy)) && OnCurveP256(point(kOwnX, kOwnY)), "three known points");
	SPublicKey k = point(kQx, kQy);
	negate(k.xy + 32);
	check(OnCurveP256(k), "the point with the other sign");
	int on = 0;
	for (int bit = 0; bit < 512; ++bit)
	{
		k = point(kQx, kQy);
		k.xy[bit / 8] ^= 1 << (bit % 8);
		on += OnCurveP256(k);
	}
	check(!on, "no point one bit away is on the curve: " + std::to_string(on));
	const std::string none(64, '0');
	check(!OnCurveP256(point(none.c_str(), none.c_str())), "(0, 0)");
	check(!OnCurveP256(point(kP, kP)), "(p, p)");
	// There is a point with x = 0; the same point written with x = p must be refused.
	const char* const root_b = "66485c780e2f83d72433bd5d84a06bb6541c2af31dae871728bf856a174f93f4";
	check(OnCurveP256(point(none.c_str(), root_b)), "x = 0");
	check(!OnCurveP256(point(kP, root_b)), "the same with x = p");
	const std::string ones(64, 'f');
	check(!OnCurveP256(point(ones.c_str(), kGy)) && !OnCurveP256(point(kGx, ones.c_str())), "the largest numbers");
	int good = 0;
	for (int i = 0; i < 200; ++i)
	{
		CAgreementKey key;
		good += key.Generate() && OnCurveP256(key.Public());
	}
	check(good == 200, "every point that CNG makes");
}

static void test_agreement()
{
	SPrivateKey own;
	memcpy(own.d, unhex(kOwn).data(), 32);
	own.pub = point(kOwnX, kOwnY);
	CAgreementKey a;
	SSharedSecret s, t;
	const Bytes x = unhex(kShared);
	check(a.Import(own) && a.Agree(point(kQx, kQy), s) && !memcmp(s.b, Sha256(x.data(), 32).b, 32), "NIST: SHA-256 of the shared x");
	SPrivateKey back;
	check(a.Export(back) && same(back, own), "Export gives what Import took");

	CAgreementKey b, c;
	check(b.Generate() && c.Generate() && !same(b.Public(), c.Public()), "two fresh pairs");
	check(b.Agree(c.Public(), s) && c.Agree(b.Public(), t) && same(s, t) && !zero(&s, sizeof(s)), "both ways the same secret");
	check(a.Agree(c.Public(), t) && !same(s, t), "another key, another secret");

	SPrivateKey wrong = own;
	wrong.pub = b.Public();
	check(!a.Import(wrong) && zero(&a.Public(), 64) && !a.Agree(c.Public(), s), "halves that do not belong together");
	wrong = own;
	memset(wrong.d, 0, 32);
	check(!a.Import(wrong), "the private number 0");
	memset(wrong.d, 0xFF, 32);
	check(!a.Import(wrong), "a private number above the order");
	wrong = own;
	wrong.pub.xy[63] ^= 1;
	check(!a.Import(wrong), "a public half off the curve");

	const std::string none(64, '0');
	SPublicKey off = b.Public();
	off.xy[40] ^= 1;
	const SPublicKey bad[] = { off, point(none.c_str(), none.c_str()), point(kP, kGy), SPublicKey() };
	for (const SPublicKey& k : bad)
	{
		memset(&s, 1, sizeof(s));
		check(!c.Agree(k, s) && zero(&s, sizeof(s)), "a point that is none: refused and wiped");
	}
	CAgreementKey empty;
	check(!empty.Agree(b.Public(), s) && !empty.Export(back) && zero(&back, sizeof(back)), "an object without a key");
}

static void test_take_keys()
{
	CAgreementKey holder, other;
	check(holder.Generate() && other.Generate(), "keys");
	unsigned char take[16];
	RandomBytes(take, 16);
	SPublicKey e, e2;
	STakeKeys k, k2, r;
	check(MakeTakeKeys(holder.Public(), take, e, k) == SEAL_OK && OnCurveP256(e), "the recorder makes keys");
	check(OpenTakeKeys(holder, take, e, r) && same(k, r), "the holder finds the same");
	check(memcmp(k.seal, k.twin, 32) && memcmp(k.seal, k.mark, 32) && memcmp(k.twin, k.mark, 32) && !zero(k.seal, 32) && !zero(k.mark, 32), "three different keys");
	check(MakeTakeKeys(holder.Public(), take, e2, k2) == SEAL_OK && !same(e, e2) && !same(k, k2), "a new pair for every take");
	check(OpenTakeKeys(other, take, e, r) && !same(k, r), "another holder does not find them");
	unsigned char moved[16];
	memcpy(moved, take, 16);
	moved[3] ^= 1;
	check(OpenTakeKeys(holder, moved, e, r) && !same(k, r), "nor for another take id");
	// -E gives the same x, so the same secret; the keys hold E itself.
	SPublicKey minus = e;
	negate(minus.xy + 32);
	SSharedSecret s, t;
	check(OnCurveP256(minus) && holder.Agree(e, s) && holder.Agree(minus, t) && same(s, t), "-E gives the same secret");
	check(OpenTakeKeys(holder, take, minus, r) && memcmp(k.seal, r.seal, 32) && memcmp(k.twin, r.twin, 32) && memcmp(k.mark, r.mark, 32),
		"and other keys: it does not open the stream");
	SPublicKey off = e;
	off.xy[9] ^= 4;
	memset(&r, 1, sizeof(r));
	check(!OpenTakeKeys(holder, take, off, r) && zero(&r, sizeof(r)), "E off the curve");
	memset(&r, 1, sizeof(r));
	memset(&e2, 1, sizeof(e2));
	check(MakeTakeKeys(off, take, e2, r) == SEAL_AGREE && zero(&r, sizeof(r)) && zero(&e2, sizeof(e2)), "a seal key that is no point: the step is told");
}

static void test_twins()
{
	STakeKeys k;
	RandomBytes(&k, sizeof(k));
	unsigned char take[16] = { 1, 2, 3 };
	const SSha256 head = Sha256("head", 4), text = Sha256("text", 4);
	const SSha256 first = SealStateFirst(take, head), s0 = SealStateNext(first, 0, text), s1 = SealStateNext(s0, 1, text);
	// The formulas once more, byte by byte.
	Bytes m;
	auto add = [&](const void* p, size_t n) { m.insert(m.end(), (const unsigned char*)p, (const unsigned char*)p + n); };
	add("srdm-v1/head", 12); add(take, 16); add(head.b, 32);
	check(same(first, Sha256(m.data(), m.size())), "S(-1)");
	m.clear();
	const unsigned char one[4] = { 1, 0, 0, 0 };
	add("srdm-v1/state", 13); add(s0.b, 32); add(one, 4); add(text.b, 32);
	check(same(s1, Sha256(m.data(), m.size())), "S(1)");
	m.clear();
	add("a", 1); add(one, 4); add(s1.b, 32);
	unsigned char mac[32];
	SSpan whole = { m.data(), m.size() };
	HmacSha256(k.twin, 32, &whole, 1, mac);
	const STwin t = MakeTwin(k, 1, s1);
	check(!memcmp(t.a, mac, 32), "A(1)");

	SSha256 s;
	check(OpenTwin(k, 1, t, s) && same(s, s1), "a twin gives its state");
	int opened = 0;
	for (int bit = 0; bit < 512; ++bit)
	{
		STwin w = t;
		(bit < 256 ? w.a : w.b)[bit % 256 / 8] ^= 1 << (bit % 8);
		opened += OpenTwin(k, 1, w, s) || !zero(&s, sizeof(s));
	}
	check(!opened, "no twin with one wrong bit opens");
	check(!OpenTwin(k, 2, t, s), "nor under another number");
	const STwin u = MakeTwin(k, 1, s0);
	unsigned char ka[32], kb[32], kc[32];
	BundleKey(k, 1, t.a, ka);
	BundleKey(k, 1, u.a, kb);
	BundleKey(k, 2, t.a, kc);
	check(memcmp(ka, kb, 32) && memcmp(ka, kc, 32), "another text or another number has another key");

	m.clear();
	add("tint", 4); add(one, 4);
	whole = { m.data(), m.size() };
	HmacSha256(k.mark, 32, &whole, 1, mac);
	const uint32_t bits = TintBits(k, 1);
	bool good = true;
	for (int i = 0; i < 32; ++i) good = good && (bits >> i & 1) == (uint32_t)(mac[i / 8] >> (i % 8) & 1);
	check(good && bits != TintBits(k, 2), "bit i of the 32 bits is bit i of the hash");
}

// Everything that one take makes from its two keys, with fixed numbers. The expected values come from another implementation
// (Python's hmac and hashlib, and the curve written out), so a change of a label, of the order of the parts or of a number
// shows here, although the recorder and the holder would still understand each other.
static void test_known_take()
{
	SPrivateKey own;
	memcpy(own.d, unhex(kOwn).data(), 32);
	own.pub = point(kOwnX, kOwnY);
	CAgreementKey holder;
	STakeKeys k;
	unsigned char take[16];
	for (int i = 0; i < 16; ++i) take[i] = (unsigned char)(0x40 + i);
	check(holder.Import(own) && OpenTakeKeys(holder, take, point(kQx, kQy), k), "fixed keys");
	check(equal(k.seal, "c7975128a6e8621648565542e5e009f2b3a2e1a829e7ba04f79c7a3608c1c435"), "K_seal");
	check(equal(k.twin, "b92a749f623128b670a5bd6750014513bd02c84fbdc3515f4e40134f208169ef"), "K_twin");
	check(equal(k.mark, "3868b71e7e9cb304d21603106fe2296d3f9586af7f693357a2d49ca1b38a6f0b"), "K_mark");
	const uint32_t number = 0x01020304;
	const STwin t = MakeTwin(k, number, Sha256("state", 5));
	check(equal(t.a, "bb899dd039b94023134e8e74165785e7a67c1e3c9c52d0cced981590353a3db8"), "A");
	check(equal(t.b, "ab5d185b1565320c7b919fc6c8b214664b0715c3071b8ef533ce639cd1cf3437"), "B");
	unsigned char key[32];
	BundleKey(k, number, t.a, key);
	check(equal(key, "f9862624cead64853653f35b09152097f4b4d3ed0c6c0a870b02c01fed54bebf"), "the key of a bundle");
	check(TintBits(k, number) == 0x6afde857, "the bits of a slot");
}

static void test_build_key()
{
	const unsigned char id[] = { SRM_SEAL_KEY_ID }, xy[] = { SRM_SEAL_KEY_XY };
	check(sizeof(id) == 8 && sizeof(xy) == 64 && !memcmp(xy, SealPublicKey().xy, 64), "the key of this build");
	check(OnCurveP256(SealPublicKey()), "is a point");
	check(!memcmp(SealKeyId(SealPublicKey()).b, id, 8) && !memcmp(Sha256(xy, 64).b, id, 8), "and has the id that stands beside it");
	check(IsDevelopmentKey(SealKeyId(SealPublicKey())) == SealKeyIsDevelopment(), "the id tells the development key");
	check(!IsDevelopmentKey(SSealKeyId()), "another id is none");
#ifdef SRM_SEAL_KEY_DEVELOPMENT
	check(SealKeyIsDevelopment(), "the development key says so");
#else
	check(!SealKeyIsDevelopment(), "no development key");
#endif
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	test_hmac();
	test_hkdf();
	test_gcm();
	test_curve();
	test_agreement();
	test_take_keys();
	test_twins();
	test_known_take();
	test_build_key();
	if (g_fail) printf("FAILED: %d of %d checks\n", g_fail, g_checks);
	else printf("all ok, %d checks\n", g_checks);
	return g_fail ? 1 : 0;
}
