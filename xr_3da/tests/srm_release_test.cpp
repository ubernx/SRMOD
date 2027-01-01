// Standalone test of srm_demo/rec/SrmRelease and SrmStartFile.h: the include file of a release build, its certificate
// and the signature of a plug-in, with keys that this test makes for itself, and the path that -srm_demo takes. From
// Git Bash at the root of the repository, plain and with the arithmetic of the game:
//
//   cmd //c "xr_3da\\tests\\srm_release_test.bat"
//   cmd //c "xr_3da\\tests\\srm_release_test.bat /arch:SSE /fp:fast /DSRM_TEST_X87_24"
//
// The batch file builds the test three times: without an include file (a developer build), then with the one that
// "srm_release_test make" has written (throwaway keys, gone with the next run), then with the release key alone.
// Everything is written to intermediate/srm_tests_bin/srm_release_keys/, which git ignores.
#define SRM_DEMO_BUILDKEY_FILE "../../../intermediate/srm_tests_bin/srm_release_keys/srm_demo_buildkey.inc"
#include "srm_demo/rec/SrmRelease.cpp"
#include "srm_demo/rec/SrmStartFile.h"
#include <winioctl.h>
#include <float.h>
#include <stdio.h>
#include <string>
#include <vector>

using namespace srmd;

static int g_fail = 0, g_checks = 0;

static void check(bool ok, const char* what)
{
	++g_checks;
	if (ok) return;
	printf("FAIL: %s\n", what);
	++g_fail;
}

// What the writer was given.
static void (*g_given)(SPrivateKey& out);
static std::string g_text;
void srmd::WriterSetRelease(void (*key)(SPrivateKey& out), const char* certificate, uint32_t n)
{
	g_given = key;
	g_text.assign(certificate, n);
}

static std::wstring g_folder;

static void put(const wchar_t* name, const std::string& text)
{
	FILE* f = nullptr;
	if (_wfopen_s(&f, (g_folder + L"\\" + name).c_str(), L"wb") || !f) { printf("cannot write a file\n"); exit(2); }
	fwrite(text.data(), 1, text.size(), f);
	fclose(f);
}

static std::string hex(const unsigned char* p, size_t n)
{
	std::string s;
	char two[3];
	for (size_t i = 0; i < n; ++i) { sprintf_s(two, "%02x", p[i]); s += two; }
	return s;
}

static std::string bytes(const unsigned char* p, size_t n)
{
	std::string s;
	char one[8];
	for (size_t i = 0; i < n; ++i) { sprintf_s(one, "%s0x%02X", i ? "," : "", p[i]); s += one; }
	return s;
}

static std::string certificate(const CSigningKey& release, const CSigningKey& root, const std::string& more = "")
{
	std::string s = "release_key=" + hex(release.Public().xy, 64) + "\nbuild_id=throwaway\nflavour=1\nsha256_XR_3DA.exe=" + std::string(64, '0') + "\n" + more;
	SSignature sig;
	root.Sign(PurposeHash("srdm1/release", SSpan{ s.data(), s.size() }), sig);
	return s + "root_sig=" + hex(sig.rs, 64) + "\n";
}

// Writes the include file and everything the second and third build look at.
static int make(bool with_root)
{
	CSigningKey release, other, root;
	SPrivateKey key;
	if (!release.Generate() || !other.Generate() || !root.Generate() || !release.Export(key)) return 2;
	unsigned char share[4][32];
	RandomBytes(share, 96);
	for (int i = 0; i < 32; ++i) share[3][i] = (unsigned char)(key.d[i] ^ share[0][i] ^ share[1][i] ^ share[2][i]);
	std::string inc = "// throwaway keys of srm_release_test\n#define SRM_DEMO_HAS_RELEASE_KEY 1\n";
	for (int k = 0; k < 4; ++k) inc += "#define SRM_DEMO_KEY_SHARE_" + std::to_string(k) + " " + bytes(share[k], 32) + "\n";
	inc += "#define SRM_DEMO_RELEASE_PUBLIC " + bytes(key.pub.xy, 64) + "\n";
	if (with_root) inc += "#define SRM_DEMO_HAS_ROOT_KEY 1\n#define SRM_DEMO_ROOT_PUBLIC " + bytes(root.Public().xy, 64) + "\n#define SRM_DROPIN_MIN_VERSION 3\n";
	put(L"srm_demo_buildkey.inc", inc);
	put(L"good.cert", certificate(release, root));
	put(L"other.cert", certificate(other, root));
	const std::string good = certificate(release, root), line = good.substr(good.find("root_sig="));
	std::string digit = good;
	digit[digit.find("exe=") + 4] = '1';
	put(L"digit.cert", digit);
	put(L"signer.cert", certificate(release, other));
	put(L"behind.cert", good + "sha256_OpenAL32.dll=" + std::string(64, '0') + "\n");
	put(L"twice.cert", certificate(release, root, line));
	put(L"open.cert", good.substr(0, good.size() - 1));
	put(L"none.cert", good.substr(0, good.size() - line.size()));
	put(L"module.cert", certificate(release, root, "sha256_xr_3da.EXE=" + std::string(64, '1') + "\n"));

	std::string dll(200000, 'x');
	for (size_t i = 0; i < dll.size(); ++i) dll[i] = char(i * 7 + (i >> 8));
	// As "verificator_cli keys sign-dropin" of the maintainers makes the file.
	const auto signed_by = [&](const CSigningKey& by, uint32_t version) {
		const unsigned char number[4] = { (unsigned char)version, (unsigned char)(version >> 8), (unsigned char)(version >> 16), (unsigned char)(version >> 24) };
		SSignature s;
		by.Sign(PurposeHash("srdm1/dropin", SSpan{ number, 4 }, SSpan{ dll.data(), dll.size() }), s);
		return hex(s.rs, 64);
	};
	const std::string sig = signed_by(root, 3);
	const auto plugin_files = [&](const wchar_t* name, const std::string& text) {
		put((std::wstring(name) + L".dll").c_str(), dll);
		put((std::wstring(name) + L".sig").c_str(), text);
	};
	plugin_files(L"good", "version=3\nsig=" + sig + "\n");
	plugin_files(L"newest", "version=4294967295\nsig=" + signed_by(root, 4294967295u) + "\n");
	plugin_files(L"other", "version=3\nsig=" + signed_by(release, 3) + "\n");
	plugin_files(L"old", "version=2\nsig=" + signed_by(root, 2) + "\n");
	plugin_files(L"raised", "version=3\nsig=" + signed_by(root, 2) + "\n");
	put(L"unsigned.dll", dll);
	std::string big = sig;
	for (char& c : big) if (c >= 'a') c = char(c - 32);
	const std::string junk[] = { sig + "\n", "version=3\nsig=" + sig, "version=3\r\nsig=" + sig + "\r\n", "version=03\nsig=" + sig + "\n", "version=\nsig=" + sig + "\n",
		"version=4294967299\nsig=" + sig + "\n", "version=3\nsig=" + big + "\n", "version=3\nsig=" + sig + "\nx", "version=3\nsig=" + sig.substr(1) + "\n", "sig=" + sig + "\nversion=3\n",
		"version=-3\nsig=" + sig + "\n", "version=3" };
	for (int i = 0; i < 12; ++i) plugin_files((L"junk" + std::to_wstring(i)).c_str(), junk[i]);
	dll[150000] ^= 1;
	plugin_files(L"changed", "version=3\nsig=" + sig + "\n");
	SecureWipe(&key, sizeof(key));
	return 0;
}

static EReleaseState setup(const char* cert)
{
	const std::wstring to = g_folder + L"\\srm_release.cert";
	DeleteFileW(to.c_str());
	if (cert) CopyFileW((g_folder + L"\\" + std::wstring(cert, cert + strlen(cert))).c_str(), to.c_str(), FALSE);
	g_text.clear();
	return ReleaseSetup(g_folder.c_str());
}

static HANDLE open_plugin(const std::wstring& path) { return CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr); }

static EPluginState plugin(const wchar_t* name)
{
	const HANDLE f = open_plugin(g_folder + L"\\" + name);
	if (f == INVALID_HANDLE_VALUE) return PS_UNREADABLE;
	wchar_t path[MAX_PATH * 2];
	const EPluginState s = PluginCheck(f, path, MAX_PATH * 2);
	CloseHandle(f);
	return s;
}

static void junction(const std::wstring& link, const std::wstring& to)
{
	RemoveDirectoryW(link.c_str());
	_wsystem((L"mklink /J \"" + link + L"\" \"" + to + L"\" >nul").c_str());
}

// The path that comes back is the one of the open file, also when the link that led there is turned meanwhile.
static void test_plugin_path()
{
	const std::wstring link = g_folder + L"\\link", one = g_folder + L"\\one", two = g_folder + L"\\two", name = L"\\good.dll";
	CreateDirectoryW(one.c_str(), nullptr);
	CreateDirectoryW(two.c_str(), nullptr);
	put(L"one\\good.dll", "one");
	put(L"two\\good.dll", "two");
	junction(link, one);
	const HANDLE f = open_plugin(link + name);
	check(f != INVALID_HANDLE_VALUE, "a file behind a link");
	junction(link, two);
	wchar_t path[MAX_PATH * 2] = L"";
	PluginCheck(f, path, MAX_PATH * 2);
	check(path[1] == L':', "a path of a drive, without a prefix");
	const HANDLE again = open_plugin(path);
	char text[4] = "";
	DWORD n = 0;
	check(again != INVALID_HANDLE_VALUE && ReadFile(again, text, 3, &n, nullptr) && !strcmp(text, "one"), "the path leads to the open file, not to where the link leads now");
	if (again != INVALID_HANDLE_VALUE) CloseHandle(again);
	check(!MoveFileW(one.c_str(), (one + L"_").c_str()), "the folder of the open file cannot be renamed");
	const size_t length = wcslen(path);
	check(PluginCheck(f, path, length) == PS_UNREADABLE && !path[0], "a path that does not fit");
	CloseHandle(f);
	check(PluginCheck(INVALID_HANDLE_VALUE, path, MAX_PATH * 2) == PS_UNREADABLE && !path[0], "no file");
	RemoveDirectoryW(link.c_str());
}

// mklink takes the point at the end of a name away, so the link is written by hand.
static bool raw_junction(const std::wstring& link, const std::wstring& to)
{
	CreateDirectoryW(link.c_str(), nullptr);
	const HANDLE h = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
	const std::wstring real = L"\\??\\" + to;
	const WORD n = WORD(real.size() * 2), m = WORD(to.size() * 2), rest = WORD(8 + n + 2 + m + 2);
	std::vector<unsigned char> b(8 + rest);
	const DWORD tag = IO_REPARSE_TAG_MOUNT_POINT;
	const WORD names[4] = { 0, n, WORD(n + 2), m };
	memcpy(&b[0], &tag, 4);
	memcpy(&b[4], &rest, 2);
	memcpy(&b[8], names, 8);
	memcpy(&b[16], real.c_str(), n + 2);
	memcpy(&b[16 + n + 2], to.c_str(), m + 2);
	DWORD got = 0;
	const bool ok = DeviceIoControl(h, FSCTL_SET_REPARSE_POINT, b.data(), DWORD(b.size()), nullptr, 0, &got, nullptr) != 0;
	CloseHandle(h);
	return ok;
}

// A path by which Windows loads another file than the one that is open.
static void test_plugin_name()
{
	const auto state = [](const std::wstring& file) {
		const HANDLE f = open_plugin(file);
		check(f != INVALID_HANDLE_VALUE, "the file is there");
		wchar_t path[MAX_PATH * 2] = L"x";
		const EPluginState s = PluginCheck(f, path, MAX_PATH * 2);
		CloseHandle(f);
		check(s != PS_UNREADABLE || !path[0], "no path without a plug-in");
		return s;
	};
#if SRM_DEMO_HAS_ROOT_KEY
	const std::wstring dll = g_folder + L"\\good.dll", sig = g_folder + L"\\good.sig";
#else
	const std::wstring dll = g_folder + L"\\one\\good.dll", sig = dll;
#endif
	const std::wstring link = g_folder + L"\\point", folder = g_folder + L"\\pack.", real = L"\\\\?\\" + folder;
	CreateDirectoryW(real.c_str(), nullptr);
	CopyFileW(dll.c_str(), (real + L"\\good.dll").c_str(), FALSE);
	CopyFileW(sig.c_str(), (real + L"\\good.sig").c_str(), FALSE);
	CreateDirectoryW((g_folder + L"\\pack").c_str(), nullptr);		// what the path without its point leads to
	put(L"pack\\good.dll", "another");
	CopyFileW(sig.c_str(), (g_folder + L"\\pack\\good.sig").c_str(), FALSE);
	check(raw_junction(link, folder), "a link to a folder whose name ends in a point");
	check(state(link + L"\\good.dll") == PS_UNREADABLE, "a folder whose name ends in a point");
	check(state(real + L"\\good.dll") == PS_UNREADABLE, "the same without the link");
	RemoveDirectoryW(link.c_str());
	DeleteFileW((real + L"\\good.dll").c_str());
	DeleteFileW((real + L"\\good.sig").c_str());
	RemoveDirectoryW(real.c_str());

	// The loader puts ".DLL" behind a name without a point, and takes a point at its end away.
	for (const wchar_t* name : { L"\\evil", L"\\evil.", L"\\evil.dll.", L"\\evil.dll ", L"\\evil.sig" }) {
		const std::wstring odd = L"\\\\?\\" + g_folder + name;
		CopyFileW(dll.c_str(), odd.c_str(), FALSE);
		if (wcscmp(name, L"\\evil.sig")) CopyFileW(sig.c_str(), (g_folder + L"\\evil.sig").c_str(), FALSE);
		check(state(odd) == PS_UNREADABLE, "a name that does not end in .dll");
		DeleteFileW(odd.c_str());
	}
	const std::wstring big = g_folder + L"\\Big.DLL";
	CopyFileW(dll.c_str(), big.c_str(), FALSE);
	CopyFileW(sig.c_str(), (g_folder + L"\\Big.sig").c_str(), FALSE);
	check(state(big) != PS_UNREADABLE, "capitals");
}

static void test_release()
{
#if SRM_DEMO_HAS_RELEASE_KEY
	check(setup(nullptr) == RS_NO_CERTIFICATE && g_text.empty(), "no certificate");
	check(setup("other.cert") == RS_OTHER_CERTIFICATE && g_text.empty(), "the certificate of another build");
	put(L"bad.cert", "release_key=12\nbuild_id=x\n");
	check(setup("bad.cert") == RS_BAD_CERTIFICATE && g_text.empty(), "a short key in the certificate");
	put(L"bad.cert", "no lines at all");
	check(setup("bad.cert") == RS_BAD_CERTIFICATE && g_text.empty(), "no certificate text");
	put(L"bad.cert", std::string(5000, 'a'));
	check(setup("bad.cert") == RS_NO_CERTIFICATE && g_text.empty(), "a certificate that is too long");
	const auto refused = [](const char* cert, const char* what) { check(setup(cert) == RS_BAD_CERTIFICATE && g_text.empty(), what); };
	refused("behind.cert", "a line behind root_sig");
	refused("twice.cert", "two lines root_sig, the last one good for all in front of it");
	refused("open.cert", "no line feed behind root_sig");
	refused("none.cert", "no root_sig");
	refused("module.cert", "two lines for one module, the case of the letters differs");
	const EReleaseState right = SRM_DEMO_HAS_ROOT_KEY ? RS_RELEASE : RS_RELEASE_NO_ROOT;
	const EReleaseState wrong = SRM_DEMO_HAS_ROOT_KEY ? RS_BAD_CERTIFICATE : RS_RELEASE_NO_ROOT;
	check(setup("digit.cert") == wrong && g_text.empty() == (wrong == RS_BAD_CERTIFICATE), "a changed digit in front of root_sig");
	check(setup("signer.cert") == wrong, "signed by another key than the root key");
	check(setup("good.cert") == right && g_text.find("build_id=throwaway\n") != std::string::npos, "the certificate of this build");
	CSigningKey key;
	SSignature sig;
	const SSha256 digest = Sha256("take", 4);
	static const SPublicKey pub = { { SRM_DEMO_RELEASE_PUBLIC } };
	SPrivateKey given = {};
	g_given(given);
	check(key.Import(given) && key.Sign(digest, sig) && VerifySignature(pub, digest, sig), "the four shares give the release key");
#else
	check(setup(nullptr) == RS_DEVELOPER && g_text.empty(), "a developer build has no release key");
#endif
}

static void test_plugin()
{
#if SRM_DEMO_HAS_ROOT_KEY
	check(plugin(L"good.dll") == PS_GOOD, "a signed plug-in");
	check(plugin(L"good.dll") == PS_GOOD, "a second time");
	check(plugin(L"other.dll") == PS_WRONG_SIGNATURE, "signed by another key");
	check(plugin(L"changed.dll") == PS_WRONG_SIGNATURE, "one bit changed");
	check(plugin(L"unsigned.dll") == PS_NO_SIGNATURE, "no signature");
	check(plugin(L"newest.dll") == PS_GOOD, "the highest version");
	check(plugin(L"old.dll") == PS_OLD, "a version below the lowest of the build");
	check(plugin(L"raised.dll") == PS_WRONG_SIGNATURE, "a version that was not signed");
	for (int i = 0; i < 12; ++i) {
		char what[32];
		sprintf_s(what, "no signature file, %d", i);
		check(plugin((L"junk" + std::to_wstring(i) + L".dll").c_str()) == PS_NO_SIGNATURE, what);
	}
#elif SRM_DEMO_HAS_RELEASE_KEY
	check(plugin(L"good.dll") == PS_NO_ROOT, "a release build without a root key loads none");
#else
	put(L"unsigned.dll", "x");
	check(plugin(L"unsigned.dll") == PS_GOOD, "a developer build asks for no signature");
#endif
}

static bool good(const std::wstring& s) { return StartPathGood(s.c_str(), s.size()); }

static void test_start_path()
{
	check(good(L"C:\\a.srdm") && good(L"z:\\demos\\My run -ltx x.SRDM") && good(L"D:\\\x0416\x4e2d\\a.srdm"), "paths of a drive");
	check(good(L"C:\\" + std::wstring(503, L'a') + L".srdm") && !good(L"C:\\" + std::wstring(504, L'a') + L".srdm"), "the longest path");
	check(!good(L"") && !good(L"a.srdm") && !good(L"C:a.srdm") && !good(L"\\\\pc\\share\\a.srdm") && !good(L"\\\\?\\C:\\a.srdm"), "no path of a drive");
	check(!good(L"C:\\a.srdm.exe") && !good(L"C:\\a.srdm ") && !good(L"C:\\.srdm") && !good(L"C:\\x\\.srdm") && !good(L"C:\\a"), "another ending");
	check(!good(L"C:\\a.txt:b.srdm") && !good(L"C:/a.srdm") && !good(L"C:\\a\nb.srdm") && !good(L"C:\\\"a\".srdm") && !good(L"1:\\a.srdm"), "characters no name has");
}

int main(int argc, char** argv)
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	wchar_t exe[MAX_PATH];
	GetModuleFileNameW(nullptr, exe, MAX_PATH);
	g_folder = exe;
	g_folder.erase(g_folder.rfind(L'\\'));
	g_folder.erase(g_folder.rfind(L'\\'));
	g_folder += L"\\srm_release_keys";
	CreateDirectoryW(g_folder.c_str(), nullptr);
	if (argc > 1) return make(!strcmp(argv[1], "make"));
	printf("release key %d, root key %d: ", SRM_DEMO_HAS_RELEASE_KEY, SRM_DEMO_HAS_ROOT_KEY);
	test_release();
	test_plugin();
	test_plugin_path();
	test_plugin_name();
	test_start_path();
	if (g_fail) printf("FAILED: %d of %d checks\n", g_fail, g_checks);
	else printf("all ok, %d checks\n", g_checks);
	return g_fail ? 1 : 0;
}
