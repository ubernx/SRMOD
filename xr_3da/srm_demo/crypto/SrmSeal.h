#pragma once

// Sealing data for the holder of a private key: HMAC, HKDF, ECDH P-256 and AES-256-GCM, and the keys of one take that are
// made from them. Standard library types only. SrmSeal.cpp is portable, the CNG calls are in SrmCryptoCng.cpp.
//
// No function here throws. A function that fails leaves its output wiped. The seal key is public: that something opens
// says who can read it, not who wrote it.

#include "SrmCrypto.h"

namespace srmd {

// RFC 2104 over the parts one after the other, without their lengths.
void HmacSha256(const void* key, size_t key_n, const SSpan* parts, size_t count, unsigned char out[32]);
// RFC 5869, extract and expand. n is at most 255 * 32.
bool Hkdf(const void* salt, size_t salt_n, const void* ikm, size_t ikm_n, const void* info, size_t info_n, void* out, size_t n);

struct SSharedSecret { unsigned char b[32]; };	// SHA-256 of the x coordinate; wipe it after use

// X and Y are smaller than p and lie on the curve. Own arithmetic: how much CNG checks depends on the Windows version.
bool OnCurveP256(const SPublicKey& key);

class CAgreementKey
{
public:
	CAgreementKey() : m_key(nullptr), m_pub() {}
	~CAgreementKey() { Destroy(); }
	CAgreementKey(const CAgreementKey&) = delete;
	CAgreementKey& operator=(const CAgreementKey&) = delete;

	bool Generate();
	bool Import(const SPrivateKey& key);
	bool Export(SPrivateKey& out) const;
	const SPublicKey& Public() const { return m_pub; }
	bool Agree(const SPublicKey& other, SSharedSecret& out) const;	// refuses a point off the curve
	void Destroy();

private:
	void* m_key;
	SPublicKey m_pub;
};

// AES-256-GCM. 'out' has n bytes and may be 'in'. Never use one pair of key and nonce for two texts.
bool AeadSeal(const unsigned char key[32], const unsigned char nonce[12], const void* aad, size_t aad_n,
	const void* in, size_t n, void* out, unsigned char tag[16]);
bool AeadOpen(const unsigned char key[32], const unsigned char nonce[12], const void* aad, size_t aad_n,
	const void* in, size_t n, void* out, const unsigned char tag[16]);

// ---------------------------------------------------------------------------------------------
// The keys of one take
// ---------------------------------------------------------------------------------------------

struct SSealKeyId { unsigned char b[8]; };		// the first bytes of SHA256(xy)
SSealKeyId SealKeyId(const SPublicKey& key);
// The key that the first builds sealed for. Its private half is not secret.
bool IsDevelopmentKey(const SSealKeyId& id);
// The public half this build seals for (SrmSealKey.inc).
const SPublicKey& SealPublicKey();
bool SealKeyIsDevelopment();

struct STakeKeys { unsigned char seal[32], twin[32], mark[32]; };	// wipe it with SecureWipe
// SEAL_AGREE: the agreement, or CNG's hash of its result. SEAL_DERIVE is HKDF, which cannot fail for the lengths used here.
enum ESealStep { SEAL_OK = 0, SEAL_GENERATE = 1, SEAL_AGREE = 2, SEAL_DERIVE = 3, SEAL_CIPHER = 4,
	SEAL_MEMORY = 5 };	// the recorder has no memory for the stream; MakeTakeKeys never says this

// The recorder: a fresh pair, gone when the function returns. 'ephemeral' goes into the file.
ESealStep MakeTakeKeys(const SPublicKey& seal_key, const unsigned char take_id[16], SPublicKey& ephemeral, STakeKeys& out);
// The holder of the private half.
bool OpenTakeKeys(const CAgreementKey& seal_key, const unsigned char take_id[16], const SPublicKey& ephemeral, STakeKeys& out);

// The running state and the two hashes of a bundle.
struct STwin { unsigned char a[32], b[32]; };
SSha256 SealStateFirst(const unsigned char take_id[16], const SSha256& head_hash);
SSha256 SealStateNext(const SSha256& before, uint32_t bundle, const SSha256& plaintext_hash);
STwin MakeTwin(const STakeKeys& keys, uint32_t bundle, const SSha256& state);
bool OpenTwin(const STakeKeys& keys, uint32_t bundle, const STwin& twin, SSha256& state);	// false: A does not belong to B
void BundleKey(const STakeKeys& keys, uint32_t bundle, const unsigned char a[32], unsigned char out[32]);
// The 32 bits of SRMDemoTintWord.
uint32_t TintBits(const STakeKeys& keys, uint32_t slot);

}	// namespace srmd
