// The release key and the signature of a plug-in (SrmRelease.h). No precompiled header.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <new>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include "SrmRelease.h"
#include "SrmWriter.h"
#include "../crypto/SrmCertificate.h"
#include "../format/SrmRecords.h"

// A test names a file of its own.
#ifndef SRM_DEMO_BUILDKEY_FILE
#define SRM_DEMO_BUILDKEY_FILE "../../../intermediate/srm_demo_buildkey.inc"
#endif
#if __has_include(SRM_DEMO_BUILDKEY_FILE)
#include SRM_DEMO_BUILDKEY_FILE
#endif
#ifndef SRM_DEMO_HAS_RELEASE_KEY
#define SRM_DEMO_HAS_RELEASE_KEY 0
#endif
#ifndef SRM_DEMO_HAS_ROOT_KEY
#define SRM_DEMO_HAS_ROOT_KEY 0
#endif
#ifndef SRM_DROPIN_MIN_VERSION
#define SRM_DROPIN_MIN_VERSION 0
#endif
// In the output of every build, because nothing else tells a build with a forgotten or an old include file.
#if SRM_DEMO_HAS_RELEASE_KEY && SRM_DEMO_HAS_ROOT_KEY
#pragma message("SrmRelease.cpp: RELEASE build, with a release key and a root key")
#elif SRM_DEMO_HAS_RELEASE_KEY
#pragma message("SrmRelease.cpp: RELEASE build, with a release key and WITHOUT a root key: it loads no plug-in and cannot check its certificate")
#else
#pragma message("SrmRelease.cpp: developer build, without a release key: takes are not signed")
#endif

namespace srmd {

namespace {

enum { kMaxCertificate = 4096, kMaxSignatureFile = 256 };
const DWORD kMaxPlugin = 64u << 20;

bool HexDigit(char c, unsigned& v)
{
	if (c >= '0' && c <= '9') v = unsigned(c - '0');
	else if (c >= 'a' && c <= 'f') v = unsigned(c - 'a' + 10);
	else if (c >= 'A' && c <= 'F') v = unsigned(c - 'A' + 10);
	else return false;
	return true;
}

// Exactly 2 * n digits at text, which holds at least so many characters.
bool Hex(const char* text, unsigned char* out, size_t n)
{
	for (size_t i = 0; i < n; ++i) {
		unsigned hi, lo;
		if (!HexDigit(text[2 * i], hi) || !HexDigit(text[2 * i + 1], lo))
			return false;
		out[i] = (unsigned char)(hi << 4 | lo);
	}
	return true;
}

// The whole file; false: it cannot be read, is empty or is longer than cap.
bool ReadSmall(const wchar_t* path, char* out, DWORD cap, DWORD& n)
{
	const HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
	if (f == INVALID_HANDLE_VALUE)
		return false;
	char more;
	DWORD rest = 0;
	const bool ok = ReadFile(f, out, cap, &n, nullptr) && n && ReadFile(f, &more, 1, &rest, nullptr) && !rest;
	CloseHandle(f);
	return ok;
}

#if SRM_DEMO_HAS_ROOT_KEY
// The two lines of a signature file. There is one spelling only, so the numbers are written again and compared.
bool SignatureLines(const char* text, DWORD n, uint32_t& version, SSignature& out)
{
	char head[32];
	uint64_t v = 0;
	for (DWORD i = 8; i < n && i < 18 && text[i] >= '0' && text[i] <= '9'; ++i)
		v = v * 10 + uint64_t(text[i] - '0');
	version = uint32_t(v);
	const int length = sprintf_s(head, "version=%u\nsig=", version);
	if (v > 0xFFFFFFFFu || length < 0 || n != DWORD(length) + 129 || memcmp(text, head, size_t(length)) || text[n - 1] != '\n')
		return false;
	for (DWORD i = DWORD(length); i + 1 < n; ++i)
		if (text[i] >= 'A' && text[i] <= 'F')
			return false;
	return Hex(text + length, out.rs, sizeof(out.rs));
}
#endif

// Whether a path leads to the same file when Windows loads a library by it. It loads "C:\a\pack\x.dll" for "C:\a\pack.\x.dll", also with
// the prefix "\\?\", and "x.DLL" for "x". The path that the handle gives has names of both kinds when they are on the disk.
bool SameForLoader(const wchar_t* path, DWORD length)
{
	wchar_t* const again = new (std::nothrow) wchar_t[length + 1];
	const bool same = again && GetFullPathNameW(path, length + 1, again, nullptr) == length && !wmemcmp(again, path, length);
	delete[] again;
	return same && length > 4 && !_wcsicmp(path + length - 4, L".dll");
}

#if SRM_DEMO_HAS_RELEASE_KEY
const unsigned char kPublic[] = { SRM_DEMO_RELEASE_PUBLIC };
static_assert(sizeof(kPublic) == 64, "SRM_DEMO_RELEASE_PUBLIC has 64 bytes");

// Puts the release key together, for one signature: the caller wipes it right behind that. Any thread.
void JoinKey(SPrivateKey& out)
{
	// Read as volatile: the compiler must not put the shares together.
	static const volatile unsigned char kShare[4][32] = {
		{ SRM_DEMO_KEY_SHARE_0 }, { SRM_DEMO_KEY_SHARE_1 }, { SRM_DEMO_KEY_SHARE_2 }, { SRM_DEMO_KEY_SHARE_3 }
	};
	for (int i = 0; i < 32; ++i)
		out.d[i] = (unsigned char)(kShare[0][i] ^ kShare[1][i] ^ kShare[2][i] ^ kShare[3][i]);
	memcpy(out.pub.xy, kPublic, sizeof(kPublic));
}
#endif

#if SRM_DEMO_HAS_ROOT_KEY
const SPublicKey kRoot = { { SRM_DEMO_ROOT_PUBLIC } };
const unsigned char kRootBytes[] = { SRM_DEMO_ROOT_PUBLIC };
static_assert(sizeof(kRootBytes) == 64, "SRM_DEMO_ROOT_PUBLIC has 64 bytes");
#endif

}	// namespace

// ---------------------------------------------------------------------------------------------

bool DeveloperBuild()
{
	return !SRM_DEMO_HAS_RELEASE_KEY;
}

EReleaseState ReleaseSetup(const wchar_t* folder)
{
#if SRM_DEMO_HAS_RELEASE_KEY
	wchar_t path[MAX_PATH * 2];
	if (_snwprintf_s(path, _TRUNCATE, L"%ls\\srm_release.cert", folder) < 0)
		return RS_NO_CERTIFICATE;
	static char text[kMaxCertificate];
	DWORD n = 0;
	if (!ReadSmall(path, text, sizeof(text), n))
		return RS_NO_CERTIFICATE;
	// The writer refuses every take whose certificate it cannot put into the HEAD, so that is asked now.
	static uint8_t scratch[kMaxCertificate + 64];
	CHeadWriter head;
	head.Begin(scratch, sizeof(scratch));
	head.Text(HT_CERTIFICATE, text, n);
	if (!head.Ok())
		return RS_BAD_CERTIFICATE;
	static const char kKey[] = "release_key=";
	const size_t key = sizeof(kKey) - 1;
	unsigned char named[64];
	if (n < key + 129 || memcmp(text, kKey, key) || !Hex(text + key, named, sizeof(named)) || text[key + 128] != '\n')
		return RS_BAD_CERTIFICATE;
	if (memcmp(named, kPublic, sizeof(kPublic)))
		return RS_OTHER_CERTIFICATE;
#if SRM_DEMO_HAS_ROOT_KEY
	const ECertificate root = CheckCertificate(text, n, &kRoot, 1);
#else
	const ECertificate root = CheckCertificate(text, n, nullptr, 0);
#endif
	if (root != CERT_SIGNED && root != CERT_NO_ROOT)
		return RS_BAD_CERTIFICATE;

	SPrivateKey secret;
	JoinKey(secret);
	CSigningKey probe;
	const bool good = probe.Import(secret);
	SecureWipe(&secret, sizeof(secret));
	if (good)
		WriterSetRelease(JoinKey, text, n);
	return !good ? RS_BAD_KEY : root == CERT_SIGNED ? RS_RELEASE : RS_RELEASE_NO_ROOT;
#else
	(void)folder;
	return RS_DEVELOPER;
#endif
}

// ---------------------------------------------------------------------------------------------

EPluginState PluginCheck(void* file, wchar_t* path, size_t cap)
{
	const DWORD length = GetFinalPathNameByHandleW(file, path, DWORD(cap), FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
	if (!length || length >= cap) {
		if (cap)
			path[0] = 0;
		return PS_UNREADABLE;
	}
	// "\\?\C:\..." is a path like any other without its prefix. What has no drive ("\\?\UNC\...") needs it.
	if (length > 6 && !wcsncmp(path, L"\\\\?\\", 4) && path[5] == L':')
		wmemmove(path, path + 4, length - 4 + 1);
	if (!SameForLoader(path, DWORD(wcslen(path)))) {
		path[0] = 0;
		return PS_UNREADABLE;
	}
#if SRM_DEMO_HAS_ROOT_KEY
	const wchar_t* const dot = wcsrchr(path, L'.');
	const wchar_t* const slash = wcsrchr(path, L'\\');
	const int stem = int(dot && (!slash || dot > slash) ? dot - path : wcslen(path));
	wchar_t name[MAX_PATH * 2];
	char text[kMaxSignatureFile];
	DWORD n = 0;
	uint32_t version = 0;
	SSignature signature;
	if (_snwprintf_s(name, _TRUNCATE, L"%.*ls.sig", stem, path) < 0 || !ReadSmall(name, text, sizeof(text), n) || !SignatureLines(text, n, version, signature))
		return PS_NO_SIGNATURE;

	static const char kPurpose[] = "srdm1/dropin";
	CSha256Fast hash;
	hash.Update(kPurpose, sizeof(kPurpose) - 1);
	const unsigned char number[4] = { (unsigned char)version, (unsigned char)(version >> 8), (unsigned char)(version >> 16), (unsigned char)(version >> 24) };
	hash.Update(number, sizeof(number));
	LARGE_INTEGER start = {};
	if (!SetFilePointerEx(file, start, nullptr, FILE_BEGIN))
		return PS_UNREADABLE;
	static char bytes[64 << 10];
	for (DWORD total = 0;;) {
		DWORD got = 0;
		if (!ReadFile(file, bytes, sizeof(bytes), &got, nullptr) || total + got > kMaxPlugin)
			return PS_UNREADABLE;
		if (!got)
			break;
		hash.Update(bytes, got);
		total += got;
	}
	const SSha256 digest = hash.Final();
	if (!hash.Ok())
		return PS_UNREADABLE;
	if (!IsLowS(signature) || !VerifySignature(kRoot, digest, signature))
		return PS_WRONG_SIGNATURE;
	const uint32_t oldest = SRM_DROPIN_MIN_VERSION;
	return version < oldest ? PS_OLD : PS_GOOD;
#else
	return SRM_DEMO_HAS_RELEASE_KEY ? PS_NO_ROOT : PS_GOOD;
#endif
}

}	// namespace srmd
