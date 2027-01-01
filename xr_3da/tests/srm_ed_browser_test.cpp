// Standalone test of the demo browser's texts (xrGame/srm_demo/ed/SrmEdBrowserText.h). From Git Bash at the root of
// the repository:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_ed_browser_test"
//   intermediate/srm_tests_bin/srm_ed_browser_test/srm_ed_browser_test.exe
//
// and a second time with "/arch:SSE /fp:fast /DSRM_TEST_X87_24".

#include <stdio.h>
#include <string.h>
#include <float.h>
#include <string>
#include <vector>
#include "xrGame/srm_demo/ed/SrmEdBrowserText.h"

using namespace srmd::ed;

static int g_fail = 0, g_checks = 0;
static void check(bool ok, const char* what) { ++g_checks; if (!ok) { printf("  FAIL %s\n", what); ++g_fail; } }

static std::vector<std::string> distinct(const SLevelNames& n)
{
	std::vector<std::string> out;
	for (const char* p = n.distinct; *p; p += strlen(p) + 1)
		out.push_back(p);
	return out;
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	{
		SLevelNames n = SLevelNames();
		check(!n.shown[0] && distinct(n).empty(), "empty");
		AddLevel(n, "l01_escape");
		check(!strcmp(n.shown, "l01_escape"), "one level");
		AddLevel(n, "l02_garbage");
		AddLevel(n, "l01_escape");
		check(!strcmp(n.shown, "l01_escape > l02_garbage > l01_escape"), "three segments");
		check(distinct(n) == std::vector<std::string>({ "l01_escape", "l02_garbage" }), "each level once");
		AddLevel(n, "");
		check(!strcmp(n.shown, "l01_escape > l02_garbage > l01_escape"), "an empty name adds nothing");
		AddLevel(n, "l01");
		check(distinct(n).size() == 3, "the start of another name is a level of its own");
	}
	{
		// A session with many full runs (review B2): no cut name, neither shown nor tested.
		static const char* const run[] = { "l01_escape", "l02_garbage", "l03_agroprom", "l03u_agr_underground", "l05_bar", "l06_rostok",
			"l08_yantar", "l08u_brainlab", "l10_radar", "l10u_bunker", "l11_pripyat", "l12_stancia", "l12u_sarcofag" };
		const int levels = sizeof(run) / sizeof(run[0]);
		SLevelNames n = SLevelNames();
		std::string all;
		for (int i = 0; i < 40 * levels; ++i) {
			AddLevel(n, run[i % levels]);
			all += (i ? " > " : "") + std::string(run[i % levels]);
		}
		const std::string shown = n.shown;
		check(distinct(n).size() == levels, "the distinct levels of forty runs are the thirteen");
		check(shown.size() > 1000 && shown.size() < sizeof(n.shown), "the shown text uses its room");
		check(shown.size() > 6 && shown.substr(shown.size() - 6) == " > ...", "it says that there is more");
		const std::string names = shown.substr(0, shown.size() - 6);
		check(all.compare(0, names.size() + 3, names + " > ") == 0, "the last name is whole");
	}
	{
		// Every fill: the text never passes its room and never ends in a part of a name.
		for (size_t length = 1; length < 64; ++length) {
			SLevelNames n = SLevelNames();
			memset(n.shown, 0, sizeof(n.shown));
			const std::string name(length, 'x');
			for (int i = 0; i < 1200; ++i)
				AddLevel(n, name.c_str());
			std::string rest = n.shown;
			bool good = strlen(n.shown) < sizeof(n.shown) && rest.size() > 6 && rest.substr(rest.size() - 6) == " > ...";
			rest = rest.substr(0, rest.size() - 6) + " > ";
			good = good && rest.size() % (length + 3) == 0 && rest.substr(rest.size() - length - 3) == name + " > ";
			check(good, "a fill with names of one length");
		}
	}
	{
		// A hostile file with more names than the list holds: whole names only.
		SLevelNames n = SLevelNames();
		for (int i = 0; i < 5000; ++i) {
			char name[64];
			sprintf_s(name, "level_%d_with_a_long_name_of_its_own", i);
			AddLevel(n, name);
		}
		const std::vector<std::string> d = distinct(n);
		size_t bytes = 1;
		bool whole = true;
		for (size_t i = 0; i < d.size(); ++i) {
			bytes += d[i].size() + 1;
			whole = whole && d[i] == "level_" + std::to_string(i) + "_with_a_long_name_of_its_own";
		}
		check(whole && d.size() > 40 && bytes <= sizeof(n.distinct), "a full list holds whole names");
	}
	check(PlainName("srm_2026-12-15_20-20-03") && PlainName("a"), "names of the recorder are plain");
	check(!PlainName("") && !PlainName("My Run") && !PlainName("A") && !PlainName("a%s") && !PlainName("\xC4") && !PlainName("a."), "other names are not");
	{
		// "not used" needs the end of the file (playtest F4): a take that still runs or was cut may hold more.
		check(!strcmp(TasLine(false, true, true), "TAS: built in, not used"), "a file whose end was read");
		check(!strcmp(TasLine(false, true, false), "TAS: built in"), "a file whose end is not known");
		check(!strcmp(TasLine(true, true, false), "TAS: used") && !strcmp(TasLine(true, false, true), "TAS: used"), "used is known at once");
		check(!strcmp(TasLine(false, false, true), "TAS: none named in the file") && !strcmp(TasLine(false, false, false), "TAS: none named in the file"),
			"a build without TAS tools, never 'no'");
	}
	if (g_fail) printf("FAILED: %d of %d checks\n", g_fail, g_checks);
	else printf("all ok, %d checks\n", g_checks);
	return g_fail ? 1 : 0;
}
