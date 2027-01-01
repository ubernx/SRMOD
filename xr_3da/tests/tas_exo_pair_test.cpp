// Standalone unit test of the X2 pair rule of tas_radar_exo_loot (plan 2026-12-03-tas-loot-live-vs-true, X2;
// xrGame/TasExoLoot.h TasExoPairCounts): in each same-section ammo set of the exo corpse the larger round count goes to
// the box with the higher id. Not part of any vcxproj. Build and run from the root of the repository (Git Bash):
//   cmd //c "xr_3da\tests\build_test.bat tas_exo_pair_test" && intermediate/tas_tests_bin/tas_exo_pair_test.exe
// The last line of a passing run is "all ok".
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include "../xrGame/TasExoLoot.h"

// The registry function is the game module's; the pure rule needs no definition of it.

static int g_fail = 0;
static int g_test_fail = 0;

static void check(bool ok, const char* what, int line)
{
	if (ok) return;
	printf("  FAIL line %d: %s\n", line, what);
	++g_test_fail;
}
#define CHECK(cond) check((cond), #cond, __LINE__)

static void run(const char* name, void (*test)())
{
	g_test_fail = 0;
	test();
	printf("%s: %s\n", g_test_fail ? "FAIL" : "ok", name);
	g_fail += g_test_fail;
}

static void pair(unsigned short a, unsigned short b, int ca, int cb, int& oa, int& ob)
{
	const unsigned short ids[2] = { a, b };
	const int counts[2] = { ca, cb };
	int out[2] = { -1, -1 };
	TasExoPairCounts(ids, counts, 2, out);
	oa = out[0]; ob = out[1];
}

// The two pairs of the set, 5.45x39 (30 + 3) and 9x19 (20 + 17), with the ids of the S1 runs (STRAT exec reports
// S1-gate G2): whatever ids the generator gave, the higher id holds the larger count.
static void pairs_of_the_set()
{
	int a, b;
	// 5.45: spawn order 30 then 3. Live 1/3 of S1: 6363 < 6367; live 2 and C1: 2023 < 5741.
	pair(6363, 6367, 30, 3, a, b);
	CHECK(a == 3 && b == 30);
	pair(2023, 5741, 30, 3, a, b);
	CHECK(a == 3 && b == 30);
	// The first box already has the higher id: the counts stay where they are.
	pair(5741, 2023, 30, 3, a, b);
	CHECK(a == 30 && b == 3);
	// 9x19: spawn order 20 then 17.
	pair(6049, 6054, 20, 17, a, b);
	CHECK(a == 17 && b == 20);
	pair(6054, 6049, 20, 17, a, b);
	CHECK(a == 20 && b == 17);
	// Counts given smaller first are handed out the same way.
	pair(100, 200, 3, 30, a, b);
	CHECK(a == 3 && b == 30);
	pair(200, 100, 3, 30, a, b);
	CHECK(a == 30 && b == 3);
	// Equal ids (never two items, but the rule is defined): the spawn order keeps the counts' order larger first.
	pair(7, 7, 3, 30, a, b);
	CHECK(a == 30 && b == 3);
	// Equal counts: nothing to choose.
	pair(9, 4, 30, 30, a, b);
	CHECK(a == 30 && b == 30);
}

// The rule as the windows read it: sorted by id, higher first (GreaterRoomInRuck), the counts read larger first; the
// multiset of counts is kept.
static void order_and_multiset()
{
	const unsigned short ids[4] = { 40, 10, 30, 20 };
	const int counts[4] = { 5, 30, 12, 7 };
	int out[4] = { 0, 0, 0, 0 };
	TasExoPairCounts(ids, counts, 4, out);
	// id 40 -> 30, id 30 -> 12, id 20 -> 7, id 10 -> 5
	CHECK(out[0] == 30 && out[2] == 12 && out[3] == 7 && out[1] == 5);
	int sum = 0;
	for (int i = 0; i < 4; ++i) sum += out[i];
	CHECK(sum == 5 + 30 + 12 + 7);
	// One box: unchanged. No box: nothing written.
	const unsigned short one_id[1] = { 77 };
	const int one_count[1] = { 33 };
	int one_out[1] = { 0 };
	TasExoPairCounts(one_id, one_count, 1, one_out);
	CHECK(one_out[0] == 33);
	int untouched = -5;
	TasExoPairCounts(one_id, one_count, 0, &untouched);
	CHECK(untouched == -5);
	// More than 8 boxes: left as they are.
	unsigned short many_ids[9];
	int many_counts[9], many_out[9];
	for (int i = 0; i < 9; ++i) { many_ids[i] = (unsigned short)(i + 1); many_counts[i] = 9 - i; many_out[i] = 0; }
	TasExoPairCounts(many_ids, many_counts, 9, many_out);
	bool same = true;
	for (int i = 0; i < 9; ++i) same = same && many_out[i] == many_counts[i];
	CHECK(same);
}

int main()
{
	run("pairs_of_the_set", pairs_of_the_set);
	run("order_and_multiset", order_and_multiset);
	if (g_fail) {
		printf("%d check(s) failed\n", g_fail);
		return 1;
	}
	printf("all ok\n");
	return 0;
}
