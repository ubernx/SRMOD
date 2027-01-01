// Unit test for quickstep_shuffle.h (deterministic QuickStep constraint shuffle, and the stock one).
// cl /nologo /EHsc /W4 /MD /I ..\ode\src quickstep_shuffle_test.cpp   (C++14, the default, as the ode project)
#include <stdio.h>
#include <stdlib.h>
#include "quickstep_shuffle.h"

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); g_fail = 1; } } while (0)

static void shuffle8(int* a, unsigned long seed)
{
	dxShuffleRng r; r.state = seed;
	for (int i = 0; i < 8; ++i) a[i] = i;
	for (int i = 7; i > 0; --i) {
		int k = dShuffleRngBelow(&r, i + 1);
		int t = a[i]; a[i] = a[k]; a[k] = t;
	}
}

// As IndexError of quickstep.cpp.
struct Item { float error; int findex; int index; };
enum { c_max = 5000 };
static Item			s_a[c_max], s_b[c_max], s_c[c_max];

static void fill(Item* p, int m)	{ for (int i = 0; i < m; ++i) { p[i].error = 0.f; p[i].findex = -1; p[i].index = i; } }
static bool same(const Item* a, const Item* b, int m)	{ for (int i = 0; i < m; ++i) if (a[i].index != b[i].index) return false; return true; }

// The call of the original solver written out, so that a changed standard library is seen too: one rand() for each element
// from the second on, biased values drawn again (m up to 32768).
static void reference(Item* order, int m)
{
	for (int i = 1; i < m; ++i) {
		const unsigned n = (unsigned)i + 1;
		unsigned v;
		do v = (unsigned)rand(); while (!(v / n < 32767u / n || 32767u % n == n - 1));
		const int k = (int)(v % n);
		if (k != i) { Item tmp = order[i]; order[i] = order[k]; order[k] = tmp; }
	}
}

static void stock_branch()
{
	for (int m = 0; m <= c_max; ++m) {
		dxShuffleRng r; r.state = 77;
		fill(s_a, m); fill(s_b, m); fill(s_c, m);
		srand(m + 1);	dShuffleOrder(s_a, m, 1, &r);			const int after_a = rand();
		srand(m + 1);	std::random_shuffle(s_b, s_b + m);		const int after_b = rand();
		srand(m + 1);	reference(s_c, m);						const int after_c = rand();
		CHECK(same(s_a, s_b, m) && after_a == after_b);
		CHECK(same(s_a, s_c, m) && after_a == after_c);
		CHECK(r.state == 77);									// the seeded generator is left alone
	}
}

// The seeded branch as it was before there were two: the same order, the same state, no draw from rand().
static void seeded_branch()
{
	for (int m = 0; m <= c_max; ++m) {
		dxShuffleRng r, q;
		r.state = q.state = dShuffleSeedMix(0x1234567UL * (unsigned long)(m + 1), m, m / 6 + 1);
		fill(s_a, m); fill(s_b, m);
		srand(5);
		dShuffleOrder(s_a, m, 0, &r);
		const int drawn = rand();
		srand(5);
		CHECK(drawn == rand());
		for (int i = m - 1; i > 0; --i) {
			int k = dShuffleRngBelow(&q, i + 1);
			Item tmp = s_b[i]; s_b[i] = s_b[k]; s_b[k] = tmp;
		}
		CHECK(same(s_a, s_b, m) && r.state == q.state);
	}
}

int main()
{
	stock_branch();
	seeded_branch();

	// same seed -> identical sequence
	dxShuffleRng a, b; a.state = 123; b.state = 123;
	for (int i = 0; i < 16; ++i) CHECK(dShuffleRngNext(&a) == dShuffleRngNext(&b));

	// seeds 1 and 2 differ
	dxShuffleRng c, d; c.state = 1; d.state = 2;
	int differ = 0;
	for (int i = 0; i < 16; ++i) if (dShuffleRngNext(&c) != dShuffleRngNext(&d)) differ = 1;
	CHECK(differ);

	// range and coverage
	dxShuffleRng e; e.state = 99;
	int hit[7] = {0};
	for (int i = 0; i < 10000; ++i) {
		int v = dShuffleRngBelow(&e, 7);
		CHECK(v >= 0 && v < 7);
		if (v >= 0 && v < 7) hit[v] = 1;
	}
	for (int i = 0; i < 7; ++i) CHECK(hit[i]);

	// seed mix depends on m and base
	CHECK(dShuffleSeedMix(5, 12, 3) != dShuffleSeedMix(5, 13, 3));
	CHECK(dShuffleSeedMix(5, 12, 3) != dShuffleSeedMix(6, 12, 3));

	// Fisher-Yates reproducible and a permutation
	int p[8], q[8];
	shuffle8(p, 42); shuffle8(q, 42);
	int seen[8] = {0};
	for (int i = 0; i < 8; ++i) {
		CHECK(p[i] == q[i]);
		CHECK(p[i] >= 0 && p[i] < 8);
		if (p[i] >= 0 && p[i] < 8) seen[p[i]]++;
	}
	for (int i = 0; i < 8; ++i) CHECK(seen[i] == 1);

	if (g_fail) { printf("FAILED\n"); return 1; }
	printf("ALL PASSED\n");
	return 0;
}
