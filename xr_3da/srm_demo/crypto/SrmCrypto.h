#pragma once

// Hash, random numbers and signatures of the srm demo system (spec E.4, E.8, F.4, F.5).
//
// Standard library types only: the recorder, the verifier and the standalone tests include this header, and
// none of them may see bcrypt.h or windows.h through it. SrmSha256.cpp is portable, SrmCryptoCng.cpp holds
// everything that needs Windows CNG.
//
// No function here throws. Everything may be called from several threads at the same time, each with objects
// of its own; one CSigningKey may sign from several threads. Do not call the CNG part from DllMain.

#include <stddef.h>
#include <stdint.h>

namespace srmd {

// ---------------------------------------------------------------------------------------------
// SHA-256
// ---------------------------------------------------------------------------------------------

struct SSha256 { unsigned char b[32]; };

// Portable implementation. A copy of the object is a copy of the running hash.
class CSha256
{
public:
	CSha256() { Reset(); }
	void Update(const void* p, size_t n);
	SSha256 Final();	// the object is ready for a new message afterwards
	void Reset();

private:
	uint32_t m_state[8];
	uint64_t m_total;			// bytes so far
	unsigned char m_block[64];	// the last m_total % 64 bytes
};

// The same hash through CNG, several times faster for bulk data on a processor with SHA instructions. If CNG
// gives no object at the start of a message, the portable code does the work.
// CNG's object lies inside this one: a block of the heap of the process for every message would come back to the game with other bytes
// in it, and the game reads memory that it never set.
class CSha256Fast
{
public:
	CSha256Fast() : m_hash(nullptr), m_portable(false), m_failed(false), m_ok(false) {}
	~CSha256Fast() { Drop(); }
	CSha256Fast(const CSha256Fast&) = delete;
	CSha256Fast& operator=(const CSha256Fast&) = delete;

	void Update(const void* p, size_t n);
	SSha256 Final();	// all zero if CNG failed in the middle of the message, see Ok
	void Reset();
	bool Ok() const { return m_ok; }	// the last Final gave a real hash

private:
	void Begin();
	void Drop();

	void* m_hash;		// BCRYPT_HASH_HANDLE of the running message
	uint64_t m_object[64];	// for CNG; it asks for 286 bytes in a 32-bit process
	CSha256 m_fallback;
	bool m_portable;	// the running message uses m_fallback
	bool m_failed;
	bool m_ok;
};

// One call, portable code.
SSha256 Sha256(const void* p, size_t n);

struct SSpan { const void* p; size_t n; };

// SHA256(purpose | part | part ...). The purpose goes in without its terminator, the parts without their
// lengths, as the formulas of the format say; so only the last part may have a variable length.
SSha256 PurposeHashSpans(const char* purpose, const SSpan* parts, size_t count);

// PurposeHash("srdm1/seal", SSpan{ take_id, 16 }, SSpan{ payload, 120 })
template <class... TParts>
inline SSha256 PurposeHash(const char* purpose, const TParts&... parts)
{
	const SSpan list[] = { parts..., SSpan{ nullptr, 0 } };
	return PurposeHashSpans(purpose, list, sizeof...(parts));
}

// ---------------------------------------------------------------------------------------------
// Random numbers and ECDSA P-256 (CNG). All numbers are big-endian, as in the file format.
// ---------------------------------------------------------------------------------------------

struct SPublicKey { unsigned char xy[64]; };	// X, then Y
struct SSignature { unsigned char rs[64]; };	// r, then s
struct SPrivateKey { unsigned char d[32]; SPublicKey pub; };	// wipe it with SecureWipe after use

// CNG offers everything this header needs.
bool CryptoAvailable();

// On failure the buffer is all zero and must not be used.
bool RandomBytes(void* p, size_t n);

// Overwrites memory in a way the compiler does not remove.
void SecureWipe(void* p, size_t n);

class CSigningKey
{
public:
	CSigningKey() : m_key(nullptr), m_pub() {}
	~CSigningKey() { Destroy(); }
	CSigningKey(CSigningKey&& other) noexcept;
	CSigningKey& operator=(CSigningKey&& other) noexcept;
	CSigningKey(const CSigningKey&) = delete;
	CSigningKey& operator=(const CSigningKey&) = delete;

	// Both drop the old key first; after a failure the object is empty. Import refuses a scalar outside
	// 1 to n-1 and a public half that does not belong to it.
	bool Generate();
	bool Import(const SPrivateKey& key);

	bool Export(SPrivateKey& out) const;	// all zero on failure
	const SPublicKey& Public() const { return m_pub; }	// all zero without a key
	bool Sign(const SSha256& digest, SSignature& out) const;	// always the low s; all zero on failure
	void Destroy();

private:
	void* m_key;	// BCRYPT_KEY_HANDLE
	SPublicKey m_pub;
};

// False for a wrong signature as well as for a malformed key or signature. Note that ECDSA accepts both
// (r, s) and (r, n - s): a valid signature can be rewritten into a second one for the same digest without
// the key. Never use signature bytes as an identity. Where every change of a file must show, ask IsLowS too.
bool VerifySignature(const SPublicKey& key, const SSha256& digest, const SSignature& signature);

// s is at most n / 2. Of the two forms of a signature exactly one is low, and Sign gives only that one. The
// format allows no other (spec E.8): a demo reader refuses a high s before it trusts the signature.
bool IsLowS(const SSignature& signature);

}	// namespace srmd
