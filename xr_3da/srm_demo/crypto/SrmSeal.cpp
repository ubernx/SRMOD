// The portable part of SrmSeal.h. The CNG calls are in SrmCryptoCng.cpp.
#include <string.h>
#include "SrmSeal.h"
#include "../format/SrmSealed.h"
#include "SrmSealKey.inc"

// A build that signs its takes with a release key must seal for the holders' key. The file exists on the author's
// machine only.
#if defined(__has_include)
#if __has_include("../../../intermediate/srm_demo_buildkey.inc")
#include "../../../intermediate/srm_demo_buildkey.inc"
#endif
#endif
// A file that says 0 belongs to a build without a release key.
#if defined(SRM_DEMO_HAS_RELEASE_KEY) && SRM_DEMO_HAS_RELEASE_KEY
#define SRM_SEAL_FOR_PLAYERS 1
#if defined(SRM_SEAL_KEY_DEVELOPMENT)
#error This build has a release key, but SrmSealKey.inc still holds the development seal key
#endif
#endif

namespace srmd {

namespace {

constexpr unsigned char development_id[] = { 0xDC, 0xE5, 0x46, 0x8A, 0x9B, 0x85, 0x4D, 0x08 };
#if defined(SRM_SEAL_FOR_PLAYERS)
// The line SRM_SEAL_KEY_DEVELOPMENT may be gone while the key is still the old one.
constexpr bool begins(const unsigned char* p, const unsigned char* with)
{
	for (int i = 0; i < 8; ++i)
	{
		if (p[i] != with[i]) return false;
	}
	return true;
}
constexpr unsigned char this_id[] = { SRM_SEAL_KEY_ID }, this_xy[] = { SRM_SEAL_KEY_XY };
constexpr unsigned char development_xy[] = { 0x04, 0x0F, 0x77, 0x20, 0x91, 0x64, 0xE6, 0x29 };
static_assert(!begins(this_id, development_id) && !begins(this_xy, development_xy),
	"This build has a release key, but SrmSealKey.inc still holds the development seal key");
#endif

inline void put32(unsigned char out[4], uint32_t v)
{
	for (int i = 0; i < 4; ++i) out[i] = static_cast<unsigned char>(v >> (8 * i));
}

// ---------------------------------------------------------------------------------------------
// Numbers modulo p, the prime of P-256. Everything here is public, so nothing has to run in constant time, and one
// check per take has no need to be fast: the reduction is plain shift and subtract.
// ---------------------------------------------------------------------------------------------

struct SNum { uint32_t w[8]; };		// lowest limb first

const SNum prime = { { 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0, 0, 0, 1, 0xFFFFFFFFu } };
const SNum curve_b = { { 0x27D2604Bu, 0x3BCE3C3Eu, 0xCC53B0F6u, 0x651D06B0u, 0x769886BCu, 0xB3EBBD55u, 0xAA3A93E7u, 0x5AC635D8u } };

SNum load(const unsigned char be[32])
{
	SNum r;
	for (int i = 0; i < 8; ++i)
	{
		const unsigned char* const p = be + 28 - 4 * i;
		r.w[i] = uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
	}
	return r;
}

bool below(const SNum& a, const SNum& b)
{
	for (int i = 7; i >= 0; --i)
	{
		if (a.w[i] != b.w[i]) return a.w[i] < b.w[i];
	}
	return false;
}

void subtract(SNum& a, const SNum& b)		// modulo 2^256
{
	uint32_t borrow = 0;
	for (int i = 0; i < 8; ++i)
	{
		const uint64_t v = uint64_t(a.w[i]) - b.w[i] - borrow;
		a.w[i] = uint32_t(v);
		borrow = uint32_t(v >> 32) & 1;
	}
}

// 2a + bit, for a < p
void shift_in(SNum& a, uint32_t bit)
{
	const uint32_t top = a.w[7] >> 31;
	for (int i = 7; i > 0; --i) a.w[i] = a.w[i] << 1 | a.w[i - 1] >> 31;
	a.w[0] = a.w[0] << 1 | bit;
	if (top || !below(a, prime)) subtract(a, prime);
}

SNum add(const SNum& a, const SNum& b)		// both below p
{
	SNum r;
	uint64_t carry = 0;
	for (int i = 0; i < 8; ++i)
	{
		carry += uint64_t(a.w[i]) + b.w[i];
		r.w[i] = uint32_t(carry);
		carry >>= 32;
	}
	if (carry || !below(r, prime)) subtract(r, prime);
	return r;
}

SNum multiply(const SNum& a, const SNum& b)
{
	uint32_t wide[16] = {};
	for (int i = 0; i < 8; ++i)
	{
		uint64_t carry = 0;
		for (int k = 0; k < 8; ++k)
		{
			carry += uint64_t(a.w[i]) * b.w[k] + wide[i + k];
			wide[i + k] = uint32_t(carry);
			carry >>= 32;
		}
		wide[i + 8] = uint32_t(carry);
	}
	SNum r = {};
	for (int bit = 511; bit >= 0; --bit) shift_in(r, wide[bit / 32] >> (bit % 32) & 1);
	return r;
}

// ---------------------------------------------------------------------------------------------

// HMAC(key, letter | u32 bundle | 32 bytes)
void bundle_mac(const unsigned char key[32], const char* letter, uint32_t bundle, const unsigned char value[32], unsigned char out[32])
{
	unsigned char number[4];
	put32(number, bundle);
	const SSpan parts[] = { { letter, 1 }, { number, 4 }, { value, 32 } };
	HmacSha256(key, 32, parts, 3, out);
}

bool derive(const SSharedSecret& secret, const unsigned char take_id[16], const SPublicKey& ephemeral, const SPublicKey& seal_key, STakeKeys& out)
{
	const char* const labels[3] = { "srdm-v1/seal", "srdm-v1/twin", "srdm-v1/mark" };
	unsigned char* const keys[3] = { out.seal, out.twin, out.mark };
	const size_t label_n = 12;
	unsigned char info[label_n + 1 + 8 + 64 + 64];
	const SSealKeyId id = SealKeyId(seal_key);
	info[label_n] = kSealedVersion;
	memcpy(info + label_n + 1, id.b, 8);
	memcpy(info + label_n + 9, ephemeral.xy, 64);
	memcpy(info + label_n + 73, seal_key.xy, 64);
	bool good = true;
	for (int i = 0; i < 3 && good; ++i)
	{
		memcpy(info, labels[i], label_n);
		good = Hkdf(take_id, 16, secret.b, sizeof(secret.b), info, sizeof(info), keys[i], 32);
	}
	if (!good) SecureWipe(&out, sizeof(out));
	return good;
}

}	// namespace

// ---------------------------------------------------------------------------------------------

void HmacSha256(const void* key, size_t key_n, const SSpan* parts, size_t count, unsigned char out[32])
{
	unsigned char pad[64] = {};
	if (key_n > sizeof(pad))
	{
		SSha256 short_key = Sha256(key, key_n);
		memcpy(pad, short_key.b, sizeof(short_key.b));
		SecureWipe(&short_key, sizeof(short_key));
	}
	else if (key_n) memcpy(pad, key, key_n);
	for (size_t i = 0; i < sizeof(pad); ++i) pad[i] ^= 0x36;
	CSha256 hash;
	hash.Update(pad, sizeof(pad));
	for (size_t i = 0; i < count; ++i) hash.Update(parts[i].p, parts[i].n);
	SSha256 inner = hash.Final();
	for (size_t i = 0; i < sizeof(pad); ++i) pad[i] ^= 0x36 ^ 0x5C;
	hash.Update(pad, sizeof(pad));
	hash.Update(inner.b, sizeof(inner.b));
	const SSha256 result = hash.Final();
	memcpy(out, result.b, sizeof(result.b));
	SecureWipe(pad, sizeof(pad));
	SecureWipe(&inner, sizeof(inner));
	SecureWipe(&hash, sizeof(hash));		// its last block holds the outer pad
}

bool Hkdf(const void* salt, size_t salt_n, const void* ikm, size_t ikm_n, const void* info, size_t info_n, void* out, size_t n)
{
	if (n > 255 * 32)
	{
		SecureWipe(out, n);
		return false;
	}
	unsigned char prk[32], block[32];
	const SSpan input = { ikm, ikm_n };
	HmacSha256(salt, salt_n, &input, 1, prk);
	unsigned char* to = static_cast<unsigned char*>(out);
	for (unsigned char number = 1; n; ++number)
	{
		const SSpan parts[] = { { block, number > 1 ? sizeof(block) : 0 }, { info, info_n }, { &number, 1 } };
		HmacSha256(prk, sizeof(prk), parts, 3, block);
		const size_t part = n < sizeof(block) ? n : sizeof(block);
		memcpy(to, block, part);
		to += part;
		n -= part;
	}
	SecureWipe(prk, sizeof(prk));
	SecureWipe(block, sizeof(block));
	return true;
}

bool OnCurveP256(const SPublicKey& key)
{
	const SNum x = load(key.xy), y = load(key.xy + 32);
	if (!below(x, prime) || !below(y, prime)) return false;
	// y^2 + 3x = x^3 + b
	const SNum left = add(multiply(y, y), add(x, add(x, x)));
	const SNum right = add(multiply(multiply(x, x), x), curve_b);
	return !memcmp(&left, &right, sizeof(left));
}

// ---------------------------------------------------------------------------------------------

SSealKeyId SealKeyId(const SPublicKey& key)
{
	const SSha256 hash = Sha256(key.xy, sizeof(key.xy));
	SSealKeyId id;
	memcpy(id.b, hash.b, sizeof(id.b));
	return id;
}

bool IsDevelopmentKey(const SSealKeyId& id) { return !memcmp(id.b, development_id, sizeof(id.b)); }

const SPublicKey& SealPublicKey()
{
	static const SPublicKey key = { { SRM_SEAL_KEY_XY } };
	return key;
}

bool SealKeyIsDevelopment()
{
#ifdef SRM_SEAL_KEY_DEVELOPMENT
	return true;
#else
	return false;
#endif
}

ESealStep MakeTakeKeys(const SPublicKey& seal_key, const unsigned char take_id[16], SPublicKey& ephemeral, STakeKeys& out)
{
	SecureWipe(&out, sizeof(out));
	ephemeral = SPublicKey();
	CAgreementKey own;
	if (!own.Generate()) return SEAL_GENERATE;
	SSharedSecret secret;
	ESealStep step = SEAL_OK;
	if (!own.Agree(seal_key, secret)) step = SEAL_AGREE;
	else if (!derive(secret, take_id, own.Public(), seal_key, out)) step = SEAL_DERIVE;
	else
	{
		// Asked now, so that the first record of the stream can say it. The key is used for nothing else.
		unsigned char key[32] = {}, nonce[12] = {}, probe[1] = {}, tag[16];
		if (!AeadSeal(key, nonce, nullptr, 0, probe, sizeof(probe), probe, tag)) step = SEAL_CIPHER;
	}
	SecureWipe(&secret, sizeof(secret));
	if (step == SEAL_OK) ephemeral = own.Public();
	else SecureWipe(&out, sizeof(out));
	return step;
}

bool OpenTakeKeys(const CAgreementKey& seal_key, const unsigned char take_id[16], const SPublicKey& ephemeral, STakeKeys& out)
{
	SecureWipe(&out, sizeof(out));
	SSharedSecret secret;
	const bool good = seal_key.Agree(ephemeral, secret) && derive(secret, take_id, ephemeral, seal_key.Public(), out);
	SecureWipe(&secret, sizeof(secret));
	return good;
}

// ---------------------------------------------------------------------------------------------

SSha256 SealStateFirst(const unsigned char take_id[16], const SSha256& head_hash)
{
	return PurposeHash("srdm-v1/head", SSpan{ take_id, 16 }, SSpan{ head_hash.b, 32 });
}

SSha256 SealStateNext(const SSha256& before, uint32_t bundle, const SSha256& plaintext_hash)
{
	unsigned char number[4];
	put32(number, bundle);
	return PurposeHash("srdm-v1/state", SSpan{ before.b, 32 }, SSpan{ number, 4 }, SSpan{ plaintext_hash.b, 32 });
}

STwin MakeTwin(const STakeKeys& keys, uint32_t bundle, const SSha256& state)
{
	STwin twin;
	bundle_mac(keys.twin, "a", bundle, state.b, twin.a);
	bundle_mac(keys.twin, "b", bundle, twin.a, twin.b);
	for (int i = 0; i < 32; ++i) twin.b[i] ^= state.b[i];
	return twin;
}

bool OpenTwin(const STakeKeys& keys, uint32_t bundle, const STwin& twin, SSha256& state)
{
	unsigned char check[32];
	bundle_mac(keys.twin, "b", bundle, twin.a, state.b);
	for (int i = 0; i < 32; ++i) state.b[i] ^= twin.b[i];
	bundle_mac(keys.twin, "a", bundle, state.b, check);
	if (!memcmp(check, twin.a, sizeof(check))) return true;
	SecureWipe(&state, sizeof(state));
	return false;
}

void BundleKey(const STakeKeys& keys, uint32_t bundle, const unsigned char a[32], unsigned char out[32])
{
	bundle_mac(keys.seal, "k", bundle, a, out);
}

uint32_t TintBits(const STakeKeys& keys, uint32_t slot)
{
	unsigned char number[4], mac[32];
	put32(number, slot);
	const SSpan parts[] = { { "tint", 4 }, { number, 4 } };
	HmacSha256(keys.mark, sizeof(keys.mark), parts, 2, mac);
	const uint32_t bits = uint32_t(mac[0]) | uint32_t(mac[1]) << 8 | uint32_t(mac[2]) << 16 | uint32_t(mac[3]) << 24;
	SecureWipe(mac, sizeof(mac));
	return bits;
}

}	// namespace srmd
