#pragma once

// The text of a release certificate (design F.5): lines "key=value" that end with \n alone.
// The last line, "root_sig=" with 128 hexadecimal digits, is the root key's signature over SHA256("srdm1/release" | all bytes in front of
// that line). The game and the verifier ask the same function. Standard library only, nothing throws.

#include <stddef.h>
#include <string.h>

#include "SrmCrypto.h"

namespace srmd {

enum ECertificate : unsigned char
{
	CERT_SIGNED,		// by one of the root keys
	CERT_NO_ROOT,		// everything but the signature is right, and there is no root key to check that with
	CERT_NO_LINE,		// no line root_sig
	CERT_NOT_LAST,		// something stands behind the first line root_sig, or it is not whole
	CERT_TWICE,			// two lines sha256_ for one module; Windows takes names without regard to case
	CERT_WRONG			// no root key has signed these bytes
};

// signer: the place in 'roots' of the key that signed, with CERT_SIGNED. May be null.
inline ECertificate CheckCertificate(const char* text, size_t n, const SPublicKey* roots, size_t count, size_t* signer = nullptr)
{
	static const char kSig[] = "root_sig=", kModule[] = "sha256_";
	const size_t sig_n = sizeof(kSig) - 1, module_n = sizeof(kModule) - 1, digits = 2 * sizeof(SSignature::rs);
	struct SText
	{
		static char Low(char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }
		// The name of the module of a line, 0 letters for another line; next: behind the line.
		static size_t Module(const char* text, size_t at, size_t end, size_t& next)
		{
			const char* const nl = static_cast<const char*>(memchr(text + at, '\n', end - at));
			next = nl ? size_t(nl - text) + 1 : end;
			const char* const eq = static_cast<const char*>(memchr(text + at, '=', next - at));
			const size_t key = eq ? size_t(eq - text) - at : 0;
			return key > sizeof(kModule) - 1 && !memcmp(text + at, kModule, sizeof(kModule) - 1) ? key - (sizeof(kModule) - 1) : 0;
		}
	};

	size_t sig = 0;
	for (; sig < n && (n - sig < sig_n || memcmp(text + sig, kSig, sig_n)); ) {
		const void* const nl = memchr(text + sig, '\n', n - sig);
		sig = nl ? size_t(static_cast<const char*>(nl) - text) + 1 : n;
	}
	if (sig == n)
		return CERT_NO_LINE;
	if (n - sig != sig_n + digits + 1 || text[n - 1] != '\n')
		return CERT_NOT_LAST;
	SSignature signature = {};
	for (size_t i = 0; i < digits; ++i) {
		const char c = SText::Low(text[sig + sig_n + i]);
		const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
		if (v < 0)
			return CERT_NOT_LAST;
		signature.rs[i / 2] = (unsigned char)(signature.rs[i / 2] << 4 | v);
	}
	bool good = false;
	const SSha256 digest = PurposeHash("srdm1/release", SSpan{ text, sig });
	for (size_t i = 0; i < count && !good; ++i) {
		good = VerifySignature(roots[i], digest, signature);
		if (good && signer)
			*signer = i;
	}
	if (count && !good)
		return CERT_WRONG;
	for (size_t a = 0, next; a < sig; a = next) {
		const size_t an = SText::Module(text, a, sig, next);
		for (size_t b = next, behind; an && b < sig; b = behind) {
			size_t i = SText::Module(text, b, sig, behind) == an ? 0 : an + 1;
			while (i < an && SText::Low(text[a + module_n + i]) == SText::Low(text[b + module_n + i]))
				++i;
			if (i == an)
				return CERT_TWICE;
		}
	}
	return count ? CERT_SIGNED : CERT_NO_ROOT;
}

// Behind "the certificate ...", for everything but CERT_SIGNED.
inline const char* CertificateFault(ECertificate c)
{
	switch (c) {
	case CERT_NO_ROOT:	return "cannot be checked: builds.txt has no root key";
	case CERT_NO_LINE:	return "is not signed by the root key: it has no line root_sig";
	case CERT_NOT_LAST:	return "is not signed by the root key: root_sig is not its last line, or not whole";
	case CERT_TWICE:	return "is not used: it has two lines for one module";
	default:			return "is not signed by the root key: the signature is wrong";
	}
}

}	// namespace srmd
