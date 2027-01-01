// Standalone unit test of srm_demo/crypto (not part of any vcxproj). From Git Bash at the root of the
// repository, plain and with the arithmetic of the game:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_crypto_test /O2 /MD ../srm_demo/crypto/SrmSha256.cpp ../srm_demo/crypto/SrmCryptoCng.cpp ../srm_demo/crypto/SrmSeal.cpp"
//   ... and the same line with /arch:SSE /fp:fast /DSRM_TEST_X87_24
//
//   intermediate/srm_tests_bin/srm_crypto_test/srm_crypto_test.exe         all checks, about 20 seconds
//   intermediate/srm_tests_bin/srm_crypto_test/srm_crypto_test.exe bench   speed of everything
#include "srm_demo/crypto/SrmCrypto.h"

// The header must not bring in Windows.
#if defined(_WINDOWS_) || defined(_WINDEF_) || defined(__BCRYPT_H__)
#error SrmCrypto.h includes a Windows header
#endif

#define NOMINMAX
#include "srm_demo/crypto/SrmSeal.h"
#include <windows.h>
#include <atomic>
#include <stdio.h>
#include <string.h>
#include <float.h>
#include <chrono>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

using namespace srmd;

static int g_fail = 0;

static void check(bool ok, const char* what)
{
	printf("%s: %s\n", ok ? "ok" : "FAIL", what);
	if (!ok) ++g_fail;
}

static uint32_t g_rng = 0x12345678u;
static uint32_t next_u32()
{
	g_rng ^= g_rng << 13;
	g_rng ^= g_rng >> 17;
	g_rng ^= g_rng << 5;
	return g_rng;
}

static void unhex(const char* text, unsigned char* out, size_t n)
{
	for (size_t i = 0; i < n; ++i)
	{
		unsigned v = 0;
		sscanf_s(text + i * 2, "%2x", &v);
		out[i] = (unsigned char)v;
	}
}

template <class T> static bool same(const T& a, const T& b) { return memcmp(&a, &b, sizeof(T)) == 0; }

template <class T> static bool all_zero(const T& v)
{
	const T zero = {};
	return same(v, zero);
}

static SSha256 digest_of(const char* hex)
{
	SSha256 d;
	unhex(hex, d.b, sizeof(d.b));
	return d;
}

// ---------------------------------------------------------------------------------------------

// The first use of CNG in the process, from many threads at once: the cached handles are made here.
static void test_threads()
{
	enum { COUNT = 16 };
	bool good[COUNT] = {};
	std::vector<std::thread> threads;
	for (int i = 0; i < COUNT; ++i)
		threads.emplace_back([i, &good]()
		{
			CSigningKey key;
			bool ok = CryptoAvailable() && key.Generate();
			for (int n = 0; ok && n < 20; ++n)
			{
				const SSha256 digest = Sha256(&n, sizeof(n));
				CSha256Fast fast;
				fast.Update(&n, sizeof(n));
				SSignature sig;
				ok = same(fast.Final(), digest) && fast.Ok() && key.Sign(digest, sig) && VerifySignature(key.Public(), digest, sig);
			}
			good[i] = ok;
		});
	for (std::thread& t : threads) t.join();
	bool all = true;
	for (bool g : good) all = all && g;
	check(all, "16 threads, first use of CNG");

	CSigningKey shared;
	bool made = shared.Generate();
	threads.clear();
	for (int i = 0; i < COUNT; ++i)
		threads.emplace_back([i, made, &good, &shared]()
		{
			bool ok = made;
			for (int n = 0; ok && n < 20; ++n)
			{
				const int text[2] = { i, n };
				const SSha256 digest = Sha256(text, sizeof(text));
				SSignature sig;
				ok = shared.Sign(digest, sig) && VerifySignature(shared.Public(), digest, sig);
			}
			good[i] = ok;
		});
	for (std::thread& t : threads) t.join();
	all = true;
	for (bool g : good) all = all && g;
	check(all, "16 threads sign with one key");
}

// ---------------------------------------------------------------------------------------------

struct SVector { const char* text; const char* hex; };

// FIPS 180-4 examples (one block, two blocks), the four-block message of the same set, and the empty message.
static const SVector g_vectors[] = {
	{ "", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" },
	{ "abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" },
	{ "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1" },
	{ "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu",
	  "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1" },
};
static const char* const g_million_a = "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0";

template <class THash> static void test_vectors(const char* name)
{
	char what[100];
	THash h;	// one object for all messages: Final must leave it ready
	bool ok = true;
	for (const SVector& v : g_vectors)
	{
		h.Update(v.text, strlen(v.text));
		ok = ok && same(h.Final(), digest_of(v.hex));
	}
	sprintf_s(what, "%s: FIPS 180-4 vectors", name);
	check(ok, what);

	char chunk[1000];
	memset(chunk, 'a', sizeof(chunk));
	for (int i = 0; i < 1000; ++i) h.Update(chunk, sizeof(chunk));
	sprintf_s(what, "%s: a million 'a'", name);
	check(same(h.Final(), digest_of(g_million_a)), what);

	for (int i = 0; i < 1000000; ++i) h.Update("a", 1);
	sprintf_s(what, "%s: a million 'a', byte by byte", name);
	check(same(h.Final(), digest_of(g_million_a)), what);

	h.Update("rest", 4);
	h.Reset();
	h.Update(nullptr, 0);
	h.Update("abc", 3);
	sprintf_s(what, "%s: Reset drops the old message, a null update of 0 bytes is fine", name);
	check(same(h.Final(), digest_of(g_vectors[1].hex)), what);
}

static void test_hash()
{
	test_vectors<CSha256>("portable");
	test_vectors<CSha256Fast>("CNG");

	std::vector<unsigned char> data(70000);
	for (unsigned char& c : data) c = (unsigned char)next_u32();

	// Every length around the block borders, at every alignment, in one call.
	bool equal = true;
	CSha256Fast fast;
	for (size_t n = 0; n <= 260; ++n)
	{
		const unsigned char* p = &data[n % 17];
		fast.Update(p, n);
		equal = equal && same(fast.Final(), Sha256(p, n)) && fast.Ok();
	}
	check(equal, "portable equals CNG for the lengths 0 to 260, unaligned");

	// Random cuts against one call.
	bool split = true, split_fast = true;
	for (int round = 0; round < 400; ++round)
	{
		const size_t from = next_u32() % 64, n = next_u32() % (data.size() - 64);
		const uint32_t biggest = (round & 1) ? 100 : 9000;
		const SSha256 whole = Sha256(&data[from], n);
		CSha256 h;
		for (size_t done = 0; done < n;)
		{
			size_t part = next_u32() % biggest;
			if (part > n - done) part = n - done;
			h.Update(&data[from + done], part);
			fast.Update(&data[from + done], part);
			done += part;
		}
		split = split && same(h.Final(), whole);
		split_fast = split_fast && same(fast.Final(), whole);
	}
	check(split, "portable: random cuts equal one call");
	check(split_fast, "CNG: random cuts equal one call of the portable code");

	CSha256 a;
	a.Update(&data[0], 100);
	CSha256 b = a;
	a.Update(&data[100], 100);
	b.Update(&data[100], 100);
	check(same(a.Final(), b.Final()), "a copy continues the running hash");
}

static void test_purpose()
{
	const char all[] = "srdm1/sealtake-idpayload";
	const SSha256 expected = Sha256(all, sizeof(all) - 1);
	check(same(PurposeHash("srdm1/seal", SSpan{ "take-id", 7 }, SSpan{ "payload", 7 }), expected), "PurposeHash: purpose | part | part");
	check(same(PurposeHash("srdm1/seal", SSpan{ "take-id", 7 }, SSpan{ nullptr, 0 }, SSpan{ "payload", 7 }), expected), "PurposeHash: an empty part adds nothing");
	check(same(PurposeHash("abc"), digest_of(g_vectors[1].hex)), "PurposeHash: no parts");
	const SSpan list[2] = { { "take-id", 7 }, { "payload", 7 } };
	check(same(PurposeHashSpans("srdm1/seal", list, 2), expected), "PurposeHashSpans gives the same");
	check(!same(PurposeHash("srdm1/end", SSpan{ "take-id", 7 }, SSpan{ "payload", 7 }), expected), "another purpose, another hash");
}

// ---------------------------------------------------------------------------------------------

static void test_random()
{
	unsigned char a[64] = {}, b[64] = {};
	check(RandomBytes(a, sizeof(a)) && RandomBytes(b, sizeof(b)), "RandomBytes works");
	check(memcmp(a, b, sizeof(a)) != 0, "two random blocks differ");
	check(RandomBytes(nullptr, 0) && !RandomBytes(nullptr, 5), "RandomBytes: nothing is fine, a null buffer is not");
	unsigned char guard[18];
	memset(guard, 0xAA, sizeof(guard));
	RandomBytes(guard + 1, 16);
	check(guard[0] == 0xAA && guard[17] == 0xAA, "RandomBytes stays inside the buffer");
	SecureWipe(a, sizeof(a));
	check(all_zero(a), "SecureWipe");
}

static void test_round_trip()
{
	CSigningKey key, other;
	SSignature sig;
	SPrivateKey priv;
	const SSha256 digest = PurposeHash("srdm1/seal", SSpan{ "data", 4 });

	memset(&sig, 1, sizeof(sig));
	memset(&priv, 1, sizeof(priv));
	check(!key.Sign(digest, sig) && all_zero(sig) && !key.Export(priv) && all_zero(priv) && all_zero(key.Public()), "an empty key signs and exports nothing");

	check(key.Generate() && other.Generate(), "Generate");
	check(!same(key.Public(), other.Public()), "two keys differ");
	check(key.Sign(digest, sig) && VerifySignature(key.Public(), digest, sig), "sign and verify");
	check(!VerifySignature(other.Public(), digest, sig), "wrong key");
	check(!VerifySignature(key.Public(), PurposeHash("srdm1/end", SSpan{ "data", 4 }), sig), "wrong purpose string");

	bool rejected = true;
	for (int bit = 0; bit < 256; ++bit)
	{
		SSha256 d = digest;
		d.b[bit / 8] ^= (unsigned char)(1 << (bit % 8));
		rejected = rejected && !VerifySignature(key.Public(), d, sig);
	}
	check(rejected, "every flipped bit of the digest is rejected");
	rejected = true;
	for (int bit = 0; bit < 512; ++bit)
	{
		SSignature s = sig;
		s.rs[bit / 8] ^= (unsigned char)(1 << (bit % 8));
		rejected = rejected && !VerifySignature(key.Public(), digest, s);
	}
	check(rejected, "every flipped bit of r and s is rejected");
	rejected = true;
	for (int bit = 0; bit < 512; ++bit)
	{
		SPublicKey p = key.Public();
		p.xy[bit / 8] ^= (unsigned char)(1 << (bit % 8));
		rejected = rejected && !VerifySignature(p, digest, sig);
	}
	check(rejected, "every flipped bit of x and y is rejected");

	// Many keys: a number with leading zero bytes must keep its place in the fixed fields.
	bool good = true;
	bool short_number = false;
	for (int i = 0; i < 400; ++i)
	{
		CSigningKey k, again;
		SPrivateKey p;
		const SSha256 d = Sha256(&i, sizeof(i));
		good = good && k.Generate() && k.Export(p) && same(p.pub, k.Public()) && again.Import(p) && same(again.Public(), k.Public())
			&& again.Sign(d, sig) && VerifySignature(k.Public(), d, sig);
		short_number = short_number || !p.d[0] || !p.pub.xy[0] || !p.pub.xy[32] || !sig.rs[0] || !sig.rs[32];
	}
	check(good, "400 keys: generate, export, import, sign, verify");
	printf("      (a number with a leading zero byte was among them: %s)\n", short_number ? "yes" : "no");

	// Moving
	static_assert(!std::is_copy_constructible<CSigningKey>::value && !std::is_copy_assignable<CSigningKey>::value, "a key is not copyable");
	static_assert(std::is_nothrow_move_constructible<CSigningKey>::value && std::is_nothrow_move_assignable<CSigningKey>::value, "a key is movable");
	const SPublicKey pub = key.Public();
	CSigningKey moved(std::move(key));
	check(same(moved.Public(), pub) && moved.Sign(digest, sig) && VerifySignature(pub, digest, sig), "a moved key signs");
	check(all_zero(key.Public()) && !key.Sign(digest, sig), "the source of a move is empty");
	other = std::move(moved);
	check(same(other.Public(), pub) && other.Sign(digest, sig) && VerifySignature(pub, digest, sig), "move assignment over a live key");
	CSigningKey& self = other;
	other = std::move(self);
	check(same(other.Public(), pub) && other.Sign(digest, sig), "move assignment to itself");
	other.Destroy();
	other.Destroy();
	check(all_zero(other.Public()) && !other.Sign(digest, sig) && !other.Export(priv), "Destroy, twice");
	check(other.Generate() && other.Sign(digest, sig), "a destroyed object can hold a new key");
}

// ---------------------------------------------------------------------------------------------

// RFC 6979, A.2.5: curve P-256, published test key and its deterministic signatures with SHA-256.
static const char* const RFC_D = "C9AFA9D845BA75166B5C215767B1D6934E50C3DB36E89B127B8A622B120F6721";
static const char* const RFC_XY = "60FED4BA255A9D31C961EB74C6356D68C049B8923B61FA6CE669622E60F29FB6"
	"7903FE1008B8BC99A41AE9E95628BC64F2F1B20C2D7E9F5177A3C294D4462299";
static const char* const RFC_SAMPLE = "EFD48B2AACB6A8FD1140DD9CD45E81D69D2C877B56AAF991C34D0EA84EAF3716"
	"F7CB1C942D657C41D436C7A1B6E29F65F3E900DBB9AFF4064DC4AB2F843ACDA8";
static const char* const RFC_TEST = "F1ABB023518351CD71D881567B1EA663ED3EFCF6C5132B354F28D3B0B7D38367"
	"019F4113742A2B14BD25926B49C649155F267E60D3814B4C0CC84250E46F0083";
// The order of the curve and the prime of its field.
static const char* const ORDER_N = "FFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551";
static const char* const PRIME_P = "FFFFFFFF00000001000000000000000000000000FFFFFFFFFFFFFFFFFFFFFFFF";

static bool import_fails(const SPrivateKey& k)
{
	CSigningKey key;
	if (!key.Generate()) return false;
	const SSha256 digest = {};
	SSignature sig;
	return !key.Import(k) && all_zero(key.Public()) && !key.Sign(digest, sig);
}

// s becomes n - s, which anybody can do without the key.
static SSignature other_s(const SSignature& sig)
{
	unsigned char order[32];
	unhex(ORDER_N, order, 32);
	SSignature out = sig;
	int borrow = 0;
	for (int i = 31; i >= 0; --i)
	{
		const int v = order[i] - sig.rs[32 + i] - borrow;
		borrow = v < 0;
		out.rs[32 + i] = (unsigned char)(v + (borrow ? 256 : 0));
	}
	return out;
}

static bool low_s_of(const char* hex)
{
	SSignature sig;
	memset(sig.rs, 0xFF, 32);	// r must not matter
	unhex(hex, sig.rs + 32, 32);
	return IsLowS(sig);
}

static void test_low_s()
{
	// Python: n // 2 and n // 2 + 1
	check(low_s_of("7FFFFFFF800000007FFFFFFFFFFFFFFFDE737D56D38BCF4279DCE5617E3192A8"), "IsLowS: n / 2 is low");
	check(!low_s_of("7FFFFFFF800000007FFFFFFFFFFFFFFFDE737D56D38BCF4279DCE5617E3192A9"), "IsLowS: n / 2 + 1 is high");
	check(low_s_of("0000000000000000000000000000000000000000000000000000000000000001"), "IsLowS: 1 is low");
	check(!low_s_of(ORDER_N) && !low_s_of("FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF"), "IsLowS: n and 2^256 - 1 are high");

	SPublicKey rfc;
	SSignature sample;
	unhex(RFC_XY, rfc.xy, 64);
	unhex(RFC_SAMPLE, sample.rs, 64);
	const SSignature turned = other_s(sample);
	check(!IsLowS(sample) && IsLowS(turned) && VerifySignature(rfc, Sha256("sample", 6), turned), "the RFC vector 'sample' has a high s, its low form verifies");

	// Half of all raw signatures have a high s, so 200 in a row are no accident.
	CSigningKey key;
	bool low = key.Generate(), valid = low, refused = low;
	for (int i = 0; i < 200; ++i)
	{
		const SSha256 digest = Sha256(&i, sizeof(i));
		SSignature sig;
		valid = valid && key.Sign(digest, sig) && VerifySignature(key.Public(), digest, sig);
		low = low && IsLowS(sig);
		const SSignature rewritten = other_s(sig);
		refused = refused && VerifySignature(key.Public(), digest, rewritten) && !IsLowS(rewritten);
	}
	check(valid, "200 signatures verify");
	check(low, "Sign always gives the low s");
	check(refused, "a rewritten signature still verifies, and only IsLowS tells it");
}

static void test_known_answer()
{
	SPrivateKey rfc;
	SSignature sample, test;
	unhex(RFC_D, rfc.d, 32);
	unhex(RFC_XY, rfc.pub.xy, 64);
	unhex(RFC_SAMPLE, sample.rs, 64);
	unhex(RFC_TEST, test.rs, 64);
	const SSha256 sample_digest = Sha256("sample", 6), test_digest = Sha256("test", 4);
	check(VerifySignature(rfc.pub, sample_digest, sample), "RFC 6979 A.2.5 'sample' verifies");
	check(VerifySignature(rfc.pub, test_digest, test), "RFC 6979 A.2.5 'test' verifies");
	check(!VerifySignature(rfc.pub, test_digest, sample), "the signature of 'sample' is not one of 'test'");

	CSigningKey key;
	SSignature sig;
	check(key.Import(rfc) && same(key.Public(), rfc.pub) && key.Sign(sample_digest, sig) && VerifySignature(rfc.pub, sample_digest, sig), "the RFC key imports and signs");

	SPrivateKey bad = rfc;
	memset(bad.d, 0, 32);
	check(import_fails(bad), "import: scalar 0");
	unhex(ORDER_N, bad.d, 32);
	check(import_fails(bad), "import: scalar n");
	memset(bad.d, 0xFF, 32);
	check(import_fails(bad), "import: scalar 2^256 - 1");
	bad = rfc;
	bad.d[31] ^= 1;
	check(import_fails(bad), "import: scalar of another point");
	bad = rfc;
	bad.pub.xy[63] ^= 1;
	check(import_fails(bad), "import: point beside the curve");
	memset(bad.pub.xy, 0, 64);
	check(import_fails(bad), "import: point 0, 0");
	memset(bad.pub.xy, 0xFF, 64);
	check(import_fails(bad), "import: coordinates above p");
	CSigningKey stranger;
	stranger.Generate();
	bad = rfc;
	bad.pub = stranger.Public();
	check(import_fails(bad), "import: valid point of another key");

	SPublicKey point;
	memset(&point, 0, sizeof(point));
	check(!VerifySignature(point, sample_digest, sample), "verify: point 0, 0");
	memset(&point, 0xFF, sizeof(point));
	check(!VerifySignature(point, sample_digest, sample), "verify: coordinates above p");
	point = rfc.pub;
	unhex(PRIME_P, point.xy, 32);
	check(!VerifySignature(point, sample_digest, sample), "verify: x = p");

	// r and s outside 1 to n - 1
	bool rejected = true;
	for (int half = 0; half < 2; ++half)
	{
		SSignature s = sample;
		memset(s.rs + half * 32, 0, 32);
		rejected = rejected && !VerifySignature(rfc.pub, sample_digest, s);
		unhex(ORDER_N, s.rs + half * 32, 32);
		rejected = rejected && !VerifySignature(rfc.pub, sample_digest, s);
		memset(s.rs + half * 32, 0xFF, 32);
		rejected = rejected && !VerifySignature(rfc.pub, sample_digest, s);
	}
	SSignature zero = {};
	rejected = rejected && !VerifySignature(rfc.pub, sample_digest, zero);
	check(rejected, "verify: r or s is 0, n or 2^256 - 1");

	// Random bytes in every field: only the answer counts, and that nothing crashes.
	bool none = true;
	for (int i = 0; i < 2000; ++i)
	{
		SPrivateKey k;
		SSignature s;
		SSha256 d;
		RandomBytes(&k, sizeof(k));
		RandomBytes(&s, sizeof(s));
		RandomBytes(&d, sizeof(d));
		CSigningKey never;
		none = none && !VerifySignature(k.pub, d, s) && !VerifySignature(rfc.pub, d, s) && !never.Import(k);
	}
	check(none, "2000 random keys and signatures are rejected");
}

// ---------------------------------------------------------------------------------------------

// 4 GiB + 3 zero bytes, reference from Python's hashlib: the byte counter passes 32 bits.
static void test_long()
{
	const SSha256 expected = digest_of("930fa067940ff8d9f427e3a116b7598503c70ce7380d66ff65f8de33d558f7f3");
	std::vector<unsigned char> zeros(16 * 1024 * 1024 + 3);
	CSha256 a;
	CSha256Fast b;
	for (int i = 0; i < 256; ++i)
	{
		const size_t n = zeros.size() - (i ? 3 : 0);
		a.Update(&zeros[0], n);
		b.Update(&zeros[0], n);
	}
	check(same(a.Final(), expected), "portable: 4 GiB + 3 bytes");
	check(same(b.Final(), expected), "CNG: 4 GiB + 3 bytes");
}

typedef std::chrono::steady_clock clock_type;
static double seconds_since(clock_type::time_point t) { return std::chrono::duration<double>(clock_type::now() - t).count(); }

template <class THash> static void bench_hash(const char* name, const std::vector<unsigned char>& data, size_t message)
{
	double best = 1e9;
	unsigned sum = 0;
	const size_t count = data.size() / message;
	for (int round = 0; round < 5; ++round)
	{
		const clock_type::time_point start = clock_type::now();
		THash h;
		for (size_t i = 0; i < count; ++i)
		{
			h.Update(&data[i * message], message);
			sum += h.Final().b[0];
		}
		const double s = seconds_since(start);
		if (s < best) best = s;
	}
	printf("%-9s messages of %8u bytes: %7.0f MB/s, %9.2f us each (%u)\n", name, (unsigned)message, double(count * message) / best / 1e6, best / double(count) * 1e6, sum & 1);
}

template <class F> static void bench_call(const char* name, int count, F call)
{
	double total = 0, worst = 0;
	bool ok = true;
	for (int i = 0; i < count; ++i)
	{
		const clock_type::time_point start = clock_type::now();
		ok = call() && ok;
		const double s = seconds_since(start);
		total += s;
		if (s > worst) worst = s;
	}
	printf("%-9s %8.1f us mean, %8.1f us worst of %d%s\n", name, total / count * 1e6, worst * 1e6, count, ok ? "" : " FAILED");
}

static void bench()
{
	std::vector<unsigned char> data(64 * 1024 * 1024);
	RandomBytes(&data[0], data.size());
	const size_t sizes[] = { 64, 256, 1024, 4096, 65536, 64 * 1024 * 1024 };
	for (size_t n : sizes)
	{
		bench_hash<CSha256>("portable", data, n);
		bench_hash<CSha256Fast>("CNG", data, n);
	}
	CSigningKey key;
	key.Generate();
	const SSha256 digest = Sha256("x", 1);
	SSignature sig;
	SPrivateKey priv;
	key.Export(priv);
	bench_call("Sign", 2000, [&]() { return key.Sign(digest, sig); });
	bench_call("Verify", 2000, [&]() { return VerifySignature(key.Public(), digest, sig); });
	bench_call("Generate", 2000, [&]() { CSigningKey k; return k.Generate(); });
	bench_call("Import", 2000, [&]() { CSigningKey k; return k.Import(priv); });
	SecureWipe(&priv, sizeof(priv));
}

static int busy_blocks()
{
	int n = 0;
	PROCESS_HEAP_ENTRY e = {};
	HeapLock(GetProcessHeap());
	while (HeapWalk(GetProcessHeap(), &e)) n += e.wFlags & PROCESS_HEAP_ENTRY_BUSY ? 1 : 0;
	HeapUnlock(GetProcessHeap());
	return n;
}

// The game reads memory that it never set, and the recorder hashes thousands of times in a process: no message takes a block from the
// heap of the process, which the game would get next.
static void test_heap()
{
	enum { COUNT = 100 };
	static CSha256Fast hash[COUNT];
	static bool good[COUNT];
	hash[0].Update("a", 1);			// what CNG keeps for ever
	good[0] = same(hash[0].Final(), Sha256("a", 1));
	const int before = busy_blocks();
	for (CSha256Fast& h : hash) h.Update("some text", 9);
	const int between = busy_blocks();
	bool all = true;
	for (CSha256Fast& h : hash) all = same(h.Final(), Sha256("some text", 9)) && h.Ok() && all;
	const int after = busy_blocks();
	printf("blocks of the process: %d, with 100 messages begun %d, then %d\n", before, between, after);
	check(all && good[0], "100 messages at the same time");
	check(between == before && after == before, "a message takes no block from the heap of the process");

	// The same of the sealing, whose block would be gone again behind the call: a large message, and another thread counts beside it.
	const size_t size = 64 << 20;
	unsigned char* const text = static_cast<unsigned char*>(VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
	check(text != nullptr, "memory");
	if (!text) return;
	const unsigned char key[32] = { 1 }, nonce[12] = { 2 };
	unsigned char tag[16];
	bool sealed = AeadSeal(key, nonce, "a", 1, text, 16, text, tag) && AeadOpen(key, nonce, "a", 1, text, 16, text, tag);		// what CNG keeps for ever
	struct SCount { std::atomic<int> state, looks; int least, most; } count = { { 0 }, { 0 }, 0, 0 };
	const HANDLE thread = CreateThread(nullptr, 0, [](void* p) -> DWORD {
		SCount& c = *static_cast<SCount*>(p);
		c.least = c.most = busy_blocks();
		for (c.state = 1; c.state != 3;) {
			if (c.state != 2) continue;
			const int n = busy_blocks();
			c.least = n < c.least ? n : c.least;
			c.most = n > c.most ? n : c.most;
			++c.looks;
		}
		return 0;
	}, &count, 0, nullptr);
	while (count.state != 1) Sleep(1);
	count.state = 2;
	sealed = AeadSeal(key, nonce, "a", 1, text, size, text, tag) && AeadOpen(key, nonce, "a", 1, text, size, text, tag) && sealed;
	count.state = 3;
	WaitForSingleObject(thread, INFINITE);
	CloseHandle(thread);
	printf("blocks of the process while 64 MiB are sealed and opened: %d to %d in %d looks\n", count.least, count.most, count.looks.load());
	check(sealed && !text[0] && !text[size - 1], "64 MiB sealed and opened");
	check(count.looks > 3 && count.most == count.least, "sealing takes no block from the heap of the process");
	VirtualFree(text, 0, MEM_RELEASE);
}

int main(int argc, char** argv)
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	const unsigned control = _control87(0, 0);
	if (argc > 1 && !strcmp(argv[1], "bench"))
	{
		bench();
		return 0;
	}
	test_threads();
	check(CryptoAvailable(), "CryptoAvailable");
	test_hash();
	test_heap();
	test_purpose();
	test_random();
	test_round_trip();
	test_known_answer();
	test_low_s();
	test_long();
	check(_control87(0, 0) == control, "the floating point control word is untouched");
	if (g_fail) printf("FAILED: %d checks\n", g_fail);
	else printf("all ok\n");
	return g_fail ? 1 : 0;
}
