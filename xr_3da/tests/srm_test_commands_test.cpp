// Standalone test of srm_demo/rec/SrmTestCommands.h: a build with a release key has no command that holds back or changes what goes
// into the encrypted part, neither its code nor its name. From Git Bash at the root of the repository:
//
//   cmd //c "xr_3da\\tests\\srm_test_commands_test.bat"
//
// The batch file builds the test three times: without a key file (a developer build), with one that says 0, and with one that says 1.
// SRM_TEST_WANT is what the build must have. The test also takes the preprocessor's text of the two sources that register the commands,
// without the engine's headers, and looks for the names in it: what is not there cannot be compiled.
#include "srm_demo/rec/SrmTestCommands.h"
#include <stdio.h>
#include <string.h>
#include <string>

static int g_fail = 0, g_checks = 0;
static void check(bool ok, const char* what)
{
	++g_checks;
	if (ok) return;
	printf("FAIL: %s\n", what);
	++g_fail;
}

static std::string read(const char* path)
{
	std::string s;
	FILE* f = nullptr;
	if (fopen_s(&f, path, "rb") || !f) return s;
	char b[4096];
	for (size_t n; (n = fread(b, 1, sizeof(b), f)) != 0;) s.append(b, n);
	fclose(f);
	return s;
}

int main(int argc, char** argv)
{
	check(SRMD_EVIDENCE_TESTS == SRM_TEST_WANT, "the commands are there, or not, as the key file says");
#if SRM_TEST_WANT
	check(!strcmp(SRMD_TEST_SCAN, "srm_demos_test_scan") && !strcmp(SRMD_TEST_STATE, "srm_demos_test_state"), "their names");
#elif defined(SRMD_TEST_SCAN) || defined(SRMD_TEST_STATE)
	check(false, "no names");
#endif
#if defined(SRM_DEMO_KEY_SHARE_0) || defined(SRM_DEMO_KEY_SHARE_3)
	check(false, "the key goes no further");
#endif
	check(argc == 3, "the two sources");
	for (int i = 1; i < argc; ++i) {
		const std::string s = read(argv[i]);
		const char* const name = i == 1 ? "srm_demos_test_scan" : "srm_demos_test_state";
		const char* const code = i == 1 ? "CCC_SrmTestScan" : "CCC_SrmTestState";
		check(s.find("class CFileScanPart") != std::string::npos || s.find("class CStatePart") != std::string::npos, "the text of the source");
		check((s.find(name) != std::string::npos) == (SRM_TEST_WANT != 0), name);
		check((s.find(code) != std::string::npos) == (SRM_TEST_WANT != 0), code);
	}
	printf("commands %d: %d checks, %d failed\n", SRMD_EVIDENCE_TESTS, g_checks, g_fail);
	return g_fail ? 1 : 0;
}
