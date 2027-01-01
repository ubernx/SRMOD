// Windows CNG behind SrmCrypto.h and SrmSeal.h. The only file that includes bcrypt.h: the engine headers pin
// _WIN32_WINNT to 0x0500, so this file sets its own and must not see any of them (no precompiled header).
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <string.h>
#include "SrmCrypto.h"
#include "SrmSeal.h"

#pragma comment(lib, "bcrypt.lib")

namespace srmd {

namespace {

inline bool good(NTSTATUS status) { return status >= 0; }

struct SProviders
{
	BCRYPT_ALG_HANDLE sha256;
	BCRYPT_ALG_HANDLE ecdsa;
	BCRYPT_ALG_HANDLE ecdh;
	BCRYPT_ALG_HANDLE aes_gcm;
	ULONG hash_object, key_object;	// how large CNG's objects of sha256 and aes_gcm are, 0: not known
};

ULONG object_size(BCRYPT_ALG_HANDLE algorithm)
{
	ULONG n = 0, got = 0;
	return algorithm && good(BCryptGetProperty(algorithm, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&n), sizeof(n), &got, 0)) ? n : 0;
}

SProviders open_providers()
{
	SProviders p = {};
	if (!good(BCryptOpenAlgorithmProvider(&p.sha256, BCRYPT_SHA256_ALGORITHM, nullptr, 0))) p.sha256 = nullptr;
	if (!good(BCryptOpenAlgorithmProvider(&p.ecdsa, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0))) p.ecdsa = nullptr;
	if (!good(BCryptOpenAlgorithmProvider(&p.ecdh, BCRYPT_ECDH_P256_ALGORITHM, nullptr, 0))) p.ecdh = nullptr;
	if (!good(BCryptOpenAlgorithmProvider(&p.aes_gcm, BCRYPT_AES_ALGORITHM, nullptr, 0))) p.aes_gcm = nullptr;
	else if (!good(BCryptSetProperty(p.aes_gcm, BCRYPT_CHAINING_MODE,
		reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)), sizeof(BCRYPT_CHAIN_MODE_GCM), 0)))
	{
		BCryptCloseAlgorithmProvider(p.aes_gcm, 0);
		p.aes_gcm = nullptr;
	}
	p.hash_object = object_size(p.sha256);
	p.key_object = object_size(p.aes_gcm);
	return p;
}

// Opening a provider is slow, so all are opened once; the compiler guards the first use against other
// threads. They are never closed: a thread may still sign while the process ends.
const SProviders& providers()
{
	static const SProviders p = open_providers();
	return p;
}

// CNG's key blobs: this header, then X and Y, and d in a private one. All numbers are big-endian and have
// their full width.
struct SPublicBlob
{
	BCRYPT_ECCKEY_BLOB head;
	SPublicKey pub;
};

struct SPrivateBlob
{
	BCRYPT_ECCKEY_BLOB head;
	SPublicKey pub;
	unsigned char d[32];
};

static_assert(sizeof(SPublicBlob) == 72 && sizeof(SPrivateBlob) == 104, "CNG's blobs have no padding");

// n, the order of the curve, and n / 2 rounded down
const unsigned char order[32] = {
	0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
	0xBC, 0xE6, 0xFA, 0xAD, 0xA7, 0x17, 0x9E, 0x84, 0xF3, 0xB9, 0xCA, 0xC2, 0xFC, 0x63, 0x25, 0x51,
};
const unsigned char half_order[32] = {
	0x7F, 0xFF, 0xFF, 0xFF, 0x80, 0x00, 0x00, 0x00, 0x7F, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
	0xDE, 0x73, 0x7D, 0x56, 0xD3, 0x8B, 0xCF, 0x42, 0x79, 0xDC, 0xE5, 0x61, 0x7E, 0x31, 0x92, 0xA8,
};

bool scalar_in_range(const unsigned char d[32])
{
	unsigned char any = 0;
	for (int i = 0; i < 32; ++i) any |= d[i];
	return any != 0 && memcmp(d, order, 32) < 0;
}

}	// namespace

// ---------------------------------------------------------------------------------------------

void CSha256Fast::Begin()
{
	if (m_hash || m_portable) return;
	BCRYPT_HASH_HANDLE hash = nullptr;
	const SProviders& p = providers();
	// Without room for the object CNG takes a block of the heap of the process.
	const bool fits = p.hash_object && p.hash_object <= sizeof(m_object);
	if (p.sha256 && good(BCryptCreateHash(p.sha256, &hash, fits ? reinterpret_cast<PUCHAR>(m_object) : nullptr, fits ? p.hash_object : 0, nullptr, 0, 0))) m_hash = hash;
	else m_portable = true;
}

void CSha256Fast::Drop()
{
	if (m_hash) BCryptDestroyHash(m_hash);
	m_hash = nullptr;
}

void CSha256Fast::Reset()
{
	Drop();
	m_fallback.Reset();
	m_portable = false;
	m_failed = false;
}

void CSha256Fast::Update(const void* data, size_t n)
{
	if (!n) return;
	Begin();
	if (m_portable)
	{
		m_fallback.Update(data, n);
		return;
	}
	const unsigned char* p = static_cast<const unsigned char*>(data);
	while (n && !m_failed)
	{
		const ULONG part = n > 0x40000000u ? 0x40000000u : ULONG(n);
		if (!good(BCryptHashData(m_hash, const_cast<PUCHAR>(p), part, 0))) m_failed = true;
		p += part;
		n -= part;
	}
}

SSha256 CSha256Fast::Final()
{
	Begin();
	SSha256 out = {};
	if (m_portable) out = m_fallback.Final();
	else if (!m_failed && !good(BCryptFinishHash(m_hash, out.b, sizeof(out.b), 0)))
	{
		m_failed = true;
		out = SSha256();
	}
	m_ok = !m_failed;
	Reset();
	return out;
}

// ---------------------------------------------------------------------------------------------

bool CryptoAvailable()
{
	unsigned char probe[16];
	const SProviders& p = providers();
	return p.sha256 && p.ecdsa && RandomBytes(probe, sizeof(probe));
}

bool RandomBytes(void* data, size_t n)
{
	if (!n) return true;
	if (!data) return false;
	unsigned char* p = static_cast<unsigned char*>(data);
	for (size_t done = 0; done < n;)
	{
		const ULONG part = n - done > 0x40000000u ? 0x40000000u : ULONG(n - done);
		if (!good(BCryptGenRandom(nullptr, p + done, part, BCRYPT_USE_SYSTEM_PREFERRED_RNG)))
		{
			memset(data, 0, n);
			return false;
		}
		done += part;
	}
	return true;
}

void SecureWipe(void* p, size_t n)
{
	if (n) SecureZeroMemory(p, n);
}

// ---------------------------------------------------------------------------------------------

CSigningKey::CSigningKey(CSigningKey&& other) noexcept : m_key(other.m_key), m_pub(other.m_pub)
{
	other.m_key = nullptr;
	other.m_pub = SPublicKey();
}

CSigningKey& CSigningKey::operator=(CSigningKey&& other) noexcept
{
	if (this == &other) return *this;
	Destroy();
	m_key = other.m_key;
	m_pub = other.m_pub;
	other.m_key = nullptr;
	other.m_pub = SPublicKey();
	return *this;
}

void CSigningKey::Destroy()
{
	// The private number lies only inside CNG's key, never in this object.
	if (m_key) BCryptDestroyKey(m_key);
	m_key = nullptr;
	m_pub = SPublicKey();
}

bool CSigningKey::Generate()
{
	Destroy();
	const SProviders& p = providers();
	BCRYPT_KEY_HANDLE key = nullptr;
	if (!p.ecdsa || !good(BCryptGenerateKeyPair(p.ecdsa, &key, 256, 0))) return false;
	m_key = key;

	SPublicBlob blob = {};
	ULONG size = 0;
	if (!good(BCryptFinalizeKeyPair(key, 0))
		|| !good(BCryptExportKey(key, nullptr, BCRYPT_ECCPUBLIC_BLOB, reinterpret_cast<PUCHAR>(&blob), sizeof(blob), &size, 0))
		|| size != sizeof(blob) || blob.head.cbKey != 32)
	{
		Destroy();
		return false;
	}
	m_pub = blob.pub;
	return true;
}

bool CSigningKey::Import(const SPrivateKey& in)
{
	Destroy();
	const SProviders& p = providers();
	if (!p.ecdsa || !scalar_in_range(in.d)) return false;

	SPrivateBlob blob;
	blob.head.dwMagic = BCRYPT_ECDSA_PRIVATE_P256_MAGIC;
	blob.head.cbKey = 32;
	blob.pub = in.pub;
	memcpy(blob.d, in.d, sizeof(blob.d));
	BCRYPT_KEY_HANDLE key = nullptr;
	const bool imported = good(BCryptImportKeyPair(p.ecdsa, nullptr, BCRYPT_ECCPRIVATE_BLOB, &key, reinterpret_cast<PUCHAR>(&blob), sizeof(blob), 0));
	SecureZeroMemory(&blob, sizeof(blob));
	if (!imported) return false;
	m_key = key;
	m_pub = in.pub;

	// How much CNG checks at an import depends on the Windows version. One signature proves that the two
	// halves belong together, and with that the point as well.
	static const SSha256 probe = { { 's', 'r', 'm', 'd', '1', '/', 'p', 'a', 'i', 'r' } };
	SSignature signature;
	if (!Sign(probe, signature) || !VerifySignature(m_pub, probe, signature))
	{
		Destroy();
		return false;
	}
	return true;
}

bool CSigningKey::Export(SPrivateKey& out) const
{
	SecureZeroMemory(&out, sizeof(out));
	if (!m_key) return false;
	SPrivateBlob blob = {};
	ULONG size = 0;
	const bool exported = good(BCryptExportKey(m_key, nullptr, BCRYPT_ECCPRIVATE_BLOB, reinterpret_cast<PUCHAR>(&blob), sizeof(blob), &size, 0))
		&& size == sizeof(blob) && blob.head.cbKey == 32;
	if (exported)
	{
		memcpy(out.d, blob.d, sizeof(out.d));
		out.pub = blob.pub;
	}
	SecureZeroMemory(&blob, sizeof(blob));
	return exported;
}

bool CSigningKey::Sign(const SSha256& digest, SSignature& out) const
{
	out = SSignature();
	if (!m_key) return false;
	SSignature made;
	ULONG size = 0;
	if (!good(BCryptSignHash(m_key, nullptr, const_cast<PUCHAR>(digest.b), sizeof(digest.b), made.rs, sizeof(made.rs), &size, 0))
		|| size != sizeof(made.rs)) return false;
	if (!IsLowS(made))
	{
		// s = n - s. CNG gives either form; 0 < s < n, so the difference neither wraps around nor is zero.
		unsigned borrow = 0;
		for (int i = 31; i >= 0; --i)
		{
			const unsigned v = 256u + order[i] - made.rs[32 + i] - borrow;
			made.rs[32 + i] = static_cast<unsigned char>(v);
			borrow = v < 256u;
		}
	}
	out = made;
	return true;
}

bool IsLowS(const SSignature& signature)
{
	return memcmp(signature.rs + 32, half_order, 32) <= 0;
}

bool VerifySignature(const SPublicKey& pub, const SSha256& digest, const SSignature& signature)
{
	const SProviders& p = providers();
	if (!p.ecdsa) return false;
	SPublicBlob blob;
	blob.head.dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
	blob.head.cbKey = 32;
	blob.pub = pub;
	BCRYPT_KEY_HANDLE key = nullptr;
	if (!good(BCryptImportKeyPair(p.ecdsa, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, reinterpret_cast<PUCHAR>(&blob), sizeof(blob), 0))) return false;
	// Exactly success: no other status, not even an informational one, means a valid signature.
	const bool valid = BCryptVerifySignature(key, nullptr, const_cast<PUCHAR>(digest.b), sizeof(digest.b),
		const_cast<PUCHAR>(signature.rs), sizeof(signature.rs), 0) == 0;
	BCryptDestroyKey(key);
	return valid;
}

// ---------------------------------------------------------------------------------------------
// SrmSeal.h
// ---------------------------------------------------------------------------------------------

void CAgreementKey::Destroy()
{
	if (m_key) BCryptDestroyKey(m_key);
	m_key = nullptr;
	m_pub = SPublicKey();
}

bool CAgreementKey::Generate()
{
	Destroy();
	const SProviders& p = providers();
	BCRYPT_KEY_HANDLE key = nullptr;
	if (!p.ecdh || !good(BCryptGenerateKeyPair(p.ecdh, &key, 256, 0))) return false;
	m_key = key;

	SPublicBlob blob = {};
	ULONG size = 0;
	if (!good(BCryptFinalizeKeyPair(key, 0))
		|| !good(BCryptExportKey(key, nullptr, BCRYPT_ECCPUBLIC_BLOB, reinterpret_cast<PUCHAR>(&blob), sizeof(blob), &size, 0))
		|| size != sizeof(blob) || blob.head.cbKey != 32)
	{
		Destroy();
		return false;
	}
	m_pub = blob.pub;
	return true;
}

bool CAgreementKey::Import(const SPrivateKey& in)
{
	Destroy();
	const SProviders& p = providers();
	if (!p.ecdh || !scalar_in_range(in.d) || !OnCurveP256(in.pub)) return false;

	SPrivateBlob blob;
	blob.head.dwMagic = BCRYPT_ECDH_PRIVATE_P256_MAGIC;
	blob.head.cbKey = 32;
	blob.pub = in.pub;
	memcpy(blob.d, in.d, sizeof(blob.d));
	BCRYPT_KEY_HANDLE key = nullptr;
	const bool imported = good(BCryptImportKeyPair(p.ecdh, nullptr, BCRYPT_ECCPRIVATE_BLOB, &key, reinterpret_cast<PUCHAR>(&blob), sizeof(blob), 0));
	SecureZeroMemory(&blob, sizeof(blob));
	if (!imported) return false;
	m_key = key;
	m_pub = in.pub;

	// The two halves belong together when both sides of one agreement come to the same secret.
	CAgreementKey probe;
	SSharedSecret here, there;
	const bool pair = probe.Generate() && Agree(probe.Public(), here) && probe.Agree(m_pub, there) && !memcmp(here.b, there.b, sizeof(here.b));
	SecureZeroMemory(&here, sizeof(here));
	SecureZeroMemory(&there, sizeof(there));
	if (!pair) Destroy();
	return pair;
}

bool CAgreementKey::Export(SPrivateKey& out) const
{
	SecureZeroMemory(&out, sizeof(out));
	if (!m_key) return false;
	SPrivateBlob blob = {};
	ULONG size = 0;
	const bool exported = good(BCryptExportKey(m_key, nullptr, BCRYPT_ECCPRIVATE_BLOB, reinterpret_cast<PUCHAR>(&blob), sizeof(blob), &size, 0))
		&& size == sizeof(blob) && blob.head.cbKey == 32;
	if (exported)
	{
		memcpy(out.d, blob.d, sizeof(out.d));
		out.pub = blob.pub;
	}
	SecureZeroMemory(&blob, sizeof(blob));
	return exported;
}

bool CAgreementKey::Agree(const SPublicKey& other, SSharedSecret& out) const
{
	SecureZeroMemory(&out, sizeof(out));
	if (!m_key || !OnCurveP256(other)) return false;
	SPublicBlob blob;
	blob.head.dwMagic = BCRYPT_ECDH_PUBLIC_P256_MAGIC;
	blob.head.cbKey = 32;
	blob.pub = other;
	BCRYPT_KEY_HANDLE peer = nullptr;
	BCRYPT_SECRET_HANDLE secret = nullptr;
	// SHA-256 of the x coordinate. Windows 7 gives the secret in no plainer form.
	BCryptBuffer hash = { sizeof(BCRYPT_SHA256_ALGORITHM), KDF_HASH_ALGORITHM, const_cast<wchar_t*>(BCRYPT_SHA256_ALGORITHM) };
	BCryptBufferDesc list = { BCRYPTBUFFER_VERSION, 1, &hash };
	ULONG size = 0;
	const bool agreed = good(BCryptImportKeyPair(providers().ecdh, nullptr, BCRYPT_ECCPUBLIC_BLOB, &peer, reinterpret_cast<PUCHAR>(&blob), sizeof(blob), 0))
		&& good(BCryptSecretAgreement(m_key, peer, &secret, 0))
		&& good(BCryptDeriveKey(secret, BCRYPT_KDF_HASH, &list, out.b, sizeof(out.b), &size, 0)) && size == sizeof(out.b);
	if (secret) BCryptDestroySecret(secret);
	if (peer) BCryptDestroyKey(peer);
	if (!agreed) SecureZeroMemory(&out, sizeof(out));
	return agreed;
}

namespace {

// Both directions: 'tag' is written by sealing and read by opening.
bool aes_gcm(bool seal, const unsigned char key_bytes[32], const unsigned char nonce[12], const void* aad, size_t aad_n,
	const void* in, size_t n, void* out, unsigned char tag[16])
{
	const SProviders& p = providers();
	if (!p.aes_gcm || n > 0x40000000u || aad_n > 0x40000000u || (n && (!in || !out))) return false;
	BCRYPT_KEY_HANDLE key = nullptr;
	uint64_t object[512];		// as in CSha256Fast; for GCM it asks for 3218 bytes in a 32-bit process
	const bool fits = p.key_object && p.key_object <= sizeof(object);
	if (!good(BCryptGenerateSymmetricKey(p.aes_gcm, &key, fits ? reinterpret_cast<PUCHAR>(object) : nullptr, fits ? p.key_object : 0, const_cast<PUCHAR>(key_bytes), 32, 0)))
	{
		SecureZeroMemory(object, sizeof(object));
		return false;
	}
	BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
	BCRYPT_INIT_AUTH_MODE_INFO(info);
	info.pbNonce = const_cast<PUCHAR>(nonce);
	info.cbNonce = 12;
	info.pbAuthData = aad_n ? static_cast<PUCHAR>(const_cast<void*>(aad)) : nullptr;
	info.cbAuthData = ULONG(aad_n);
	info.pbTag = tag;
	info.cbTag = 16;
	const PUCHAR from = n ? static_cast<PUCHAR>(const_cast<void*>(in)) : nullptr, to = n ? static_cast<PUCHAR>(out) : nullptr;
	ULONG size = 0;
	const NTSTATUS status = seal ? BCryptEncrypt(key, from, ULONG(n), &info, nullptr, 0, to, ULONG(n), &size, 0)
		: BCryptDecrypt(key, from, ULONG(n), &info, nullptr, 0, to, ULONG(n), &size, 0);
	BCryptDestroyKey(key);
	SecureZeroMemory(object, sizeof(object));
	return good(status) && size == n;
}

}	// namespace

bool AeadSeal(const unsigned char key[32], const unsigned char nonce[12], const void* aad, size_t aad_n,
	const void* in, size_t n, void* out, unsigned char tag[16])
{
	if (aes_gcm(true, key, nonce, aad, aad_n, in, n, out, tag)) return true;
	if (out && n) SecureZeroMemory(out, n);
	SecureZeroMemory(tag, 16);
	return false;
}

bool AeadOpen(const unsigned char key[32], const unsigned char nonce[12], const void* aad, size_t aad_n,
	const void* in, size_t n, void* out, const unsigned char tag[16])
{
	unsigned char expected[16];
	memcpy(expected, tag, sizeof(expected));
	if (aes_gcm(false, key, nonce, aad, aad_n, in, n, out, expected)) return true;
	if (out && n) SecureZeroMemory(out, n);
	return false;
}

}	// namespace srmd
