// Standalone test of srm_demo/rec/SrmIconShades.h (not part of any vcxproj): the way of the shades from one pattern to the
// next, and that the table is made only when something changed. From Git Bash at the root of the repository:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_icon_shades_test"
//   SRM_TEST_OUT=srm_icon_shades_test_x87 cmd //c "xr_3da\\tests\\build_srm_test.bat srm_icon_shades_test /O2 /arch:SSE /fp:fast /DSRM_TEST_X87_24"
//   intermediate/srm_tests_bin/srm_icon_shades_test/srm_icon_shades_test.exe
#include <float.h>
#include <stdio.h>
#include <string.h>
#include "srm_demo/rec/SrmIconShades.h"

using namespace srmd;

static int g_checks = 0, g_failed = 0;

#define CHECK(cond) \
	do { g_checks++; if (!(cond)) { g_failed++; printf("  FAILED line %d: %s\n", __LINE__, #cond); } } while (0)

// The steps of a cell from the middle shade as the table shows them, from its first tile; 99: its tiles differ.
static int Shown(const uint32_t* table, int state, int cell)
{
	int found = 99;
	for (int i = 0; i < kHudTintTiles; i++)
	{
		if (HudTintCell(state, i % kHudTintCols, i / kHudTintCols) != cell)
			continue;
		const int v = int(table[i] & 0xFF) - (255 - kHudTintStep);
		CHECK(table[i] == HudTintStepColour(v));
		if (found != 99 && found != v)
			return 99;
		found = v;
	}
	return found;
}

static bool Equals(const uint32_t* table, int state, const SHudTint& t)
{
	uint32_t want[kHudTintTiles];
	return HudTintColours(state, t, want) && !memcmp(table, want, sizeof(want));
}

static void TestSteady()
{
	const SHudTint a = { 5, 0xA3, false }, b = { 5, 0xA3, true };
	for (int s = 0; s < kHudTintStates; s++)
	{
		CIconShades first;						// nothing was shown before, so nothing goes over
		CHECK(Equals(first.Colours(s, a, 1000), s, a));
		CIconShades second;
		CHECK(Equals(second.Colours(s, b, 0), s, b));
	}
	CIconShades none;
	CHECK(!none.Colours(-1, a, 0) && !none.Colours(kHudTintStates, a, 0));
}

static void TestFade()
{
	const SHudTint a = { 3, 0x0F, true }, b = { 3, 0xF1, true };
	CIconShades s;
	uint64_t t = 1ull << 33;					// a clock that ran for long
	s.Colours(0, a, t);
	int last[kHudTintCells], steps[kHudTintCells] = {};
	uint64_t at[kHudTintCells] = {};
	for (int c = 0; c < kHudTintCells; c++)
		last[c] = HudTintShade(a, c) * kHudTintStep;
	for (int ms = 0; ms <= 700; ms++)
	{
		const uint32_t* const table = s.Colours(0, b, t + 100 + ms);
		for (int c = 0; c < kHudTintCells; c++)
		{
			const int v = Shown(table, 0, c);
			if (v == last[c])
				continue;
			CHECK(HudTintShade(a, c) != HudTintShade(b, c));
			CHECK(v - last[c] == HudTintShade(b, c));				// one step of the colour, in the right direction
			CHECK(!steps[c] || (ms - int(at[c]) >= 62 && ms - int(at[c]) <= 63));	// 500 ms in 8 steps
			CHECK(ms < 500);
			last[c] = v;
			at[c] = ms;
			steps[c]++;
		}
	}
	for (int c = 0; c < kHudTintCells; c++)
		CHECK(steps[c] == (HudTintShade(a, c) == HudTintShade(b, c) ? 0 : 2 * kHudTintStep));
	CHECK(Equals(s.Colours(0, b, t + 900), 0, b));
}

static void TestFromMiddleAndBack()
{
	const SHudTint off = { 3, 0, false }, on = { 3, 0xFF, true };
	CIconShades s;
	s.Colours(2, off, 0);
	CHECK(Shown(s.Colours(2, on, 10), 2, 8) == 1);
	CHECK(Shown(s.Colours(2, on, 134), 2, 8) == 1 && Shown(s.Colours(2, on, 135), 2, 8) == 2);		// 500 ms in 4 steps
	// Turned back on the way: it starts from the shade that is shown.
	CHECK(Shown(s.Colours(2, off, 200), 2, 8) == 1);
	CHECK(Shown(s.Colours(2, off, 449), 2, 8) == 1 && Shown(s.Colours(2, off, 450), 2, 8) == 0);
	CHECK(Equals(s.Colours(2, off, 5000), 2, off));
}

static void TestEachCellAlone()
{
	// A second change does not touch the way of the cells that it leaves alone.
	const SHudTint a = { 0, 0x00, true }, b = { 0, 0x01, true }, c = { 0, 0x03, true };
	CIconShades s;
	s.Colours(1, a, 0);
	s.Colours(1, b, 0);
	s.Colours(1, c, 250);
	const uint32_t* const table = s.Colours(1, c, 499);
	CHECK(Shown(table, 1, 8) == 4 && Shown(table, 1, 9) == 0);
	CHECK(Shown(s.Colours(1, c, 740), 1, 9) == 4);
}

static void TestStateAndGap()
{
	const SHudTint a = { 9, 0x55, true }, b = { 9, 0xAA, true };
	CIconShades s;
	s.Colours(0, a, 0);
	for (int state = 0; state < kHudTintStates; state++)
		CHECK(Equals(s.Colours(state, a, 10), state, a));	// the map of the state changes at once
	const int before = Shown(s.Colours(3, b, 100), 3, 8);
	CHECK(Shown(s.Colours(4, b, 100), 4, 8) == before);	// and the way goes on in it
	// The icon was not drawn for a while: nobody saw the old shade.
	CIconShades hidden;
	hidden.Colours(0, a, 0);
	CHECK(Equals(hidden.Colours(0, b, 501), 0, b));
	// A clock that goes back does no harm.
	CHECK(Equals(hidden.Colours(0, b, 0), 0, b));
}

// A call every 10 ms with values that stay the same; returns the time of the last one.
static uint64_t Rest(CIconShades& s, int state, const SHudTint& t, uint64_t now, int ms)
{
	for (int i = 0; i <= ms; i += 10)
		s.Colours(state, t, now + i);
	return now + ms;
}

// 'from' has rested for that long: every cell that changes to 'to' makes its first step, then goes on to the end.
static void CheckFadeAfterRest(const SHudTint& from, const SHudTint& to, int changed, int rest_ms = 4000)
{
	CIconShades s;
	uint64_t now = Rest(s, 0, from, 1000, rest_ms) + 10;
	const uint32_t* table = s.Colours(0, to, now);
	int found = 0;
	for (int c = 0; c < kHudTintCells; c++)
	{
		const int a = HudTintShade(from, c), b = HudTintShade(to, c);
		CHECK(Shown(table, 0, c) == a * kHudTintStep + (b > a) - (b < a));
		found += a != b;
	}
	CHECK(found == changed);
	now = Rest(s, 0, to, now, 240) + 10;		// half way
	table = s.Colours(0, to, now);
	for (int c = 0; c < kHudTintCells; c++)
	{
		const int a = HudTintShade(from, c) * kHudTintStep, b = HudTintShade(to, c) * kHudTintStep, v = Shown(table, 0, c);
		CHECK(a == b ? v == a : v != a && v != b);
	}
	now = Rest(s, 0, to, now, 260);
	CHECK(Equals(s.Colours(0, to, now), 0, to));
}

static void TestFadeAfterRest()
{
	const SHudTint a = { 2, 0x0F, true };
	const SHudTint second = { 2, 0xF1, true }, off = { 2, 0x0F, false };
	// Whatever the rest was: a rest counts as drawn, also when it ends just behind a multiple of the time after which the old
	// shades are forgotten.
	for (int ms = 4000; ms <= 4000 + 2 * CIconShades::kFadeMs; ms += 10)
		CheckFadeAfterRest(a, second, 7, ms);
	for (uint32_t word = 0; word < 16; word++)
	{
		const SHudTint first = { word, 0x0F, true };
		int cells = 0;
		for (int c = 0; c < 8; c++)
			cells += HudTintShade(a, c) != HudTintShade(first, c);
		CHECK(word == a.first ? !cells : cells >= 4);
		CheckFadeAfterRest(a, first, cells);
	}
	CheckFadeAfterRest(a, off, 8);
	CheckFadeAfterRest(off, a, 8);
}

static void TestMadeOnce()
{
	const SHudTint a = { 9, 0x55, true }, b = { 9, 0xAA, true };
	CIconShades s;
	for (int ms = 0; ms < 1000; ms += 10)
		s.Colours(0, a, ms);
	CHECK(s.Made() == 1);
	for (int ms = 1000; ms < 3000; ms += 10)
		s.Colours(0, b, ms);
	CHECK(s.Made() == 1 + 2 * kHudTintStep);
	s.Colours(5, b, 3000);
	s.Colours(5, b, 3010);
	CHECK(s.Made() == 2 + 2 * kHudTintStep);
}

int main()
{
#ifdef SRM_TEST_X87_24
	unsigned word;
	_controlfp_s(&word, _PC_24, _MCW_PC);
#endif
	TestSteady();
	TestFade();
	TestFromMiddleAndBack();
	TestEachCellAlone();
	TestStateAndGap();
	TestFadeAfterRest();
	TestMadeOnce();
	printf("srm_icon_shades_test: %d checks, %d failed\n", g_checks, g_failed);
	return g_failed ? 1 : 0;
}
