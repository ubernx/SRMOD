// Unit test of the pure rules of the script types level_hardreload and level_reload (plan 2026-11-27-tas-level-reload-types).
// Build: xr_3da\tests\build_test.bat tas_level_reload_test, run intermediate/tas_tests_bin/tas_level_reload_test.exe
#include "../TASLevelReloadRules.h"
#include <cstdio>
#include <cstring>

using namespace tasreload;

namespace
{
	int g_failures = 0;

	void check(bool ok, const char* name)
	{
		if (!ok) {
			std::printf("FAIL %s\n", name);
			++g_failures;
		}
	}

	void copyto(char* dst, size_t cap, const char* src)
	{
		size_t i = 0;
		for (; src && src[i] && i + 1 < cap; ++i)
			dst[i] = src[i];
		dst[i] = 0;
	}

	SFileStamp stamp(bool exists, unsigned size, unsigned lo, unsigned hi)
	{
		SFileStamp s;
		s.exists = exists;
		s.size = size;
		s.time_low = lo;
		s.time_high = hi;
		return s;
	}

	SSaveRecord rec(const char* name, unsigned serial, int entry, const char* level, const SFileStamp& st)
	{
		SSaveRecord r;
		ResetRecord(r);
		copyto(r.name, sizeof(r.name), name);
		r.serial = serial;
		r.entry = entry;
		copyto(r.level, sizeof(r.level), level);
		r.stamp = st;
		return r;
	}

	bool eqname(const char* a, const char* b)
	{
		char n[260];
		NormaliseName(n, a);
		return std::strcmp(n, b) == 0;
	}

	bool eqopt(const char* o, const char* b)
	{
		char n[260];
		LoadedFromOptions(n, o);
		return std::strcmp(n, b) == 0;
	}

	bool eqkey(const char* a, const char* b)
	{
		char n[64];
		LevelKey(n, a);
		return std::strcmp(n, b) == 0;
	}

	bool choice(const SChoice& c, int kind, int fk, int fc)
	{
		return c.kind == kind && c.failed_kind == fk && c.failed_code == fc;
	}
}

int main()
{
	check(SameText("ab", "ab"), "a0 same");
	check(!SameText("ab", "abc"), "a0 shorter first");
	check(!SameText("abc", "ab"), "a0 longer first");
	check(SameText("", ""), "a0 empty");
	check(!SameText("Ab", "ab"), "a0 case");
	check(SameText(0, 0), "a0 null null");
	check(!SameText(0, ""), "a0 null empty");
	check(!SameText("", 0), "a0 empty null");

	check(eqname("Marek_QuickSave.SAV", "marek_quicksave"), "a norm quicksave");
	check(eqname("all", "all"), "a norm all");
	check(eqname("x.sav.sav", "x.sav"), "a norm double sav");
	check(eqname("", ""), "a norm empty");
	check(eqname(0, ""), "a norm null");

	check(SameName("A.sav", "a"), "b same");
	check(!SameName("a", "b"), "b different");

	check(eqopt("Marek_Autosave/single/alife", "marek_autosave"), "c autosave");
	check(eqopt("all/single/alife/new", "all"), "c new game");
	check(eqopt("noslash", "noslash"), "c noslash");
	check(eqopt("/x", ""), "c leading slash");
	check(eqopt("", ""), "c empty");
	check(eqopt(0, ""), "c null");

	check(eqkey("L02_Garbage", "l02garbage"), "d garbage");
	check(eqkey("", ""), "d empty");
	check(eqkey(0, ""), "d null");

	{
		SFileStamp s = stamp(true, 100, 7, 9);
		check(SameStamp(s, stamp(true, 100, 7, 9)), "e equal");
		check(!SameStamp(s, stamp(false, 100, 7, 9)), "e exists");
		check(!SameStamp(s, stamp(true, 101, 7, 9)), "e size");
		check(!SameStamp(s, stamp(true, 100, 8, 9)), "e low");
		check(!SameStamp(s, stamp(true, 100, 7, 10)), "e high");
	}

	{
		const SFileStamp S = stamp(true, 100, 7, 9);
		const SSaveRecord base = rec("u_autosave", 1, eEntryLevelChange, "l02_garbage", S);
		const char* ld = "u_autosave";
		const char* key = "l02garbage";
		check(Certify(eKindHard, base, ld, key, S) == eCertified, "f base hard");
		check(Certify(eKindSoft, base, ld, key, S) == eCertified, "f base soft");
		{ SSaveRecord r = base; r.serial = 0;
			check(Certify(eKindHard, r, ld, key, S) == eCertNoSave, "f serial0 hard");
			check(Certify(eKindSoft, r, ld, key, S) == eCertNoSave, "f serial0 soft"); }
		{ SSaveRecord r = base; r.entry = eEntryNone;
			check(Certify(eKindHard, r, ld, key, S) == eCertNotEntry, "f entry none hard");
			check(Certify(eKindSoft, r, ld, key, S) == eCertNotEntry, "f entry none soft"); }
		{ SSaveRecord r = base; r.entry = eEntryNewGame;
			check(Certify(eKindHard, r, ld, key, S) == eCertNewGame, "f newgame hard");
			check(Certify(eKindSoft, r, ld, key, S) == eCertified, "f newgame soft"); }
		check(Certify(eKindHard, base, "", key, S) == eCertOtherSave, "f loaded empty");
		check(Certify(eKindHard, base, 0, key, S) == eCertOtherSave, "f loaded null");
		check(Certify(eKindHard, base, "u_quicksave", key, S) == eCertOtherSave, "f loaded quicksave");
		check(Certify(eKindHard, base, "U_AUTOSAVE", key, S) == eCertified, "f loaded upper");
		check(Certify(eKindHard, base, "u_autosave.sav", key, S) == eCertified, "f loaded with ext");
		{ SSaveRecord r = base; r.level[0] = 0;
			check(Certify(eKindHard, r, ld, key, S) == eCertOtherLevel, "f level empty"); }
		{ SSaveRecord r = base; copyto(r.level, sizeof(r.level), "l05_bar");
			check(Certify(eKindHard, r, ld, key, S) == eCertOtherLevel, "f level bar"); }
		check(Certify(eKindHard, base, ld, 0, S) == eCertOtherLevel, "f key null");
		check(Certify(eKindHard, base, ld, key, stamp(false, 100, 7, 9)) == eCertFileChanged, "f stamp missing");
		check(Certify(eKindHard, base, ld, key, stamp(true, 101, 7, 9)) == eCertFileChanged, "f stamp size");
		check(Certify(eKindHard, base, ld, key, stamp(true, 100, 8, 9)) == eCertFileChanged, "f stamp low");
		// step order
		{ SSaveRecord r = base; r.serial = 0; r.entry = eEntryNone; copyto(r.level, sizeof(r.level), "l05_bar");
			check(Certify(eKindHard, r, ld, key, S) == eCertNoSave, "f order nosave first"); }
		{ SSaveRecord r = base; r.entry = eEntryNone;
			check(Certify(eKindHard, r, "x", key, S) == eCertNotEntry, "f order notentry before other save"); }
		{ SSaveRecord r = base; r.entry = eEntryNewGame;
			check(Certify(eKindHard, r, "x", key, S) == eCertNewGame, "f order newgame before other save"); }
		{ SSaveRecord r = base; copyto(r.level, sizeof(r.level), "l05_bar");
			check(Certify(eKindHard, r, "x", key, S) == eCertOtherSave, "f order other save before level"); }
		{ SSaveRecord r = base; copyto(r.level, sizeof(r.level), "l05_bar");
			check(Certify(eKindHard, r, ld, key, stamp(false, 100, 7, 9)) == eCertOtherLevel, "f order level before file"); }
		{ SSaveRecord r = rec("all", 1, eEntryNewGame, "l01_escape", S);
			check(Certify(eKindSoft, r, "all", "l01escape", S) == eCertified, "f newgame record soft");
			check(Certify(eKindHard, r, "all", "l01escape", S) == eCertNewGame, "f newgame record hard"); }
	}

	check(std::strcmp(CertifyText(eCertNoSave), "no save was written in this game") == 0, "g text nosave");
	check(std::strcmp(CertifyText(eCertNotEntry), "the last save written is not the entry save of a level change or a new game") == 0, "g text notentry");
	check(std::strcmp(CertifyText(eCertNewGame), "a new game has no level-change autosave") == 0, "g text newgame");
	check(std::strcmp(CertifyText(eCertOtherSave), "the level was not loaded from the entry save") == 0, "g text othersave");
	check(std::strcmp(CertifyText(eCertOtherLevel), "the entry save belongs to another level") == 0, "g text otherlevel");
	check(std::strcmp(CertifyText(eCertFileChanged), "the entry save changed or is missing") == 0, "g text filechanged");
	check(std::strcmp(CertifyText(eCertified), "") == 0, "g text certified");
	check(std::strcmp(CertifyText(99), "") == 0, "g text 99");

	{
		const int F = eCertOtherSave, N = eCertNotEntry;
		check(choice(Choose(false, eCertified, false, eCertified), eKindNone, eKindNone, eCertified), "h none none");
		check(choice(Choose(false, eCertified, true, eCertified), eKindSoft, eKindNone, eCertified), "h none softok");
		check(choice(Choose(false, eCertified, true, N), eKindNone, eKindSoft, N), "h none softfail");
		check(choice(Choose(true, eCertified, false, eCertified), eKindHard, eKindNone, eCertified), "h hardok none");
		check(choice(Choose(true, eCertified, true, eCertified), eKindHard, eKindNone, eCertified), "h hardok softok");
		check(choice(Choose(true, eCertified, true, N), eKindHard, eKindNone, eCertified), "h hardok softfail");
		check(choice(Choose(true, F, false, eCertified), eKindNone, eKindHard, F), "h hardfail none");
		check(choice(Choose(true, F, true, eCertified), eKindSoft, eKindHard, F), "h hardfail softok");
		check(choice(Choose(true, F, true, N), eKindNone, eKindHard, F), "h hardfail softfail");
		check(choice(Choose(false, eCertNoSave, false, eCertNoSave), eKindNone, eKindNone, eCertified), "h unmatched codes ignored none");
		check(choice(Choose(false, eCertNoSave, true, eCertified), eKindSoft, eKindNone, eCertified), "h unmatched hard code ignored");
		check(choice(Choose(true, eCertified, false, eCertNoSave), eKindHard, eKindNone, eCertified), "h unmatched soft code ignored");
	}

	check(!HardCompleted(5, 5), "i hard same");
	check(HardCompleted(5, 6), "i hard moved");
	check(HardCompleted(0xFFFFFFFFu, 0), "i hard wrap");
	check(SoftCompleted(3, "u_quicksave", 3, "U_QuickSave"), "i soft ok");
	check(!SoftCompleted(3, "u_quicksave", 4, "u_quicksave"), "i soft serial moved");
	check(!SoftCompleted(3, "u_quicksave", 3, "u_autosave"), "i soft other save");
	check(!SoftCompleted(3, "u_quicksave", 3, ""), "i soft empty");
	check(!SoftCompleted(3, "u_quicksave", 3, 0), "i soft null");

	// Plan 2026-11-30-level-reload-timing, R1: in place before the first live scheduler pass, the machine after it.
	check(HardInPlace(false), "l in place before the live pass");
	check(!HardInPlace(true), "l machine after the live pass");
	// R1: the machine path completes by the done counter, the in-place hard reload and the soft reload by SoftCompleted.
	check(IssuedCompleted(eKindHard, false, 5, 6, 0, "", 0, 0), "m machine counter moved");
	check(!IssuedCompleted(eKindHard, false, 5, 5, 3, "u_quicksave", 3, "u_quicksave"), "m machine counter same, save ignored");
	check(IssuedCompleted(eKindHard, true, 5, 5, 3, "u_quicksave", 3, "U_QuickSave"), "m in place loaded from its quicksave");
	check(!IssuedCompleted(eKindHard, true, 5, 6, 3, "u_quicksave", 3, "u_autosave"), "m in place counter ignored");
	check(!IssuedCompleted(eKindHard, true, 5, 5, 3, "u_quicksave", 4, "u_quicksave"), "m in place serial moved");
	check(!IssuedCompleted(eKindHard, true, 5, 5, 3, "u_quicksave", 3, 0), "m in place null");
	check(IssuedCompleted(eKindSoft, false, 0, 0, 7, "u_quicksave", 7, "u_quicksave"), "m soft ok");
	check(IssuedCompleted(eKindSoft, true, 0, 0, 7, "u_quicksave", 7, "u_quicksave"), "m soft in place flag ignored");
	check(!IssuedCompleted(eKindSoft, false, 0, 1, 7, "u_quicksave", 7, "u_autosave"), "m soft other save, counter ignored");

	check(Outcome(false, true) == eOutcomeOtherLevel, "j other level completed");
	check(Outcome(false, false) == eOutcomeOtherLevel, "j other level not completed");
	check(Outcome(true, true) == eOutcomeReloaded, "j reloaded");
	check(Outcome(true, false) == eOutcomeFailed, "j failed");

	check(std::strcmp(TypeName(eKindHard), "level_hardreload") == 0, "k hard");
	check(std::strcmp(TypeName(eKindSoft), "level_reload") == 0, "k soft");
	check(std::strcmp(TypeName(eKindNone), "level") == 0, "k none");

	if (g_failures) {
		std::printf("%d failures\n", g_failures);
		return g_failures;
	}
	std::printf("all ok\n");
	return 0;
}
