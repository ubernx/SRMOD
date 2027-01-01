// Standalone test of srm_demo/SrmHudTint.h (not part of any vcxproj). From Git Bash at the root of the repository:
//
//   cmd //c "xr_3da\\tests\\build_srm_test.bat srm_hud_tint_test"
//   SRM_TEST_OUT=srm_hud_tint_test_x87 cmd //c "xr_3da\\tests\\build_srm_test.bat srm_hud_tint_test /O2 /arch:SSE /fp:fast /DSRM_TEST_X87_24"
//   intermediate/srm_tests_bin/srm_hud_tint_test/srm_hud_tint_test.exe
#include <float.h>
#include <stdio.h>
#include <string.h>
#include "srm_demo/SrmHudTint.h"

using namespace srmd;

static int g_checks = 0, g_failed = 0;

#define CHECK(cond) \
	do { g_checks++; if (!(cond)) { g_failed++; printf("  FAILED line %d: %s\n", __LINE__, #cond); } } while (0)

static int Bits(uint32_t v)
{
	int n = 0;
	for (; v; v &= v - 1)
		n++;
	return n;
}

static uint32_t Fnv1a(const char* p)
{
	uint32_t h = 2166136261u;
	for (; *p; p++)
		h = (h ^ uint8_t(*p)) * 16777619u;
	return h;
}

static void TestMaps()
{
	// Every tile of every state: a map that differs in one letter is another pattern.
	static const uint32_t kSum[kHudTintStates] = { 0x849682AC, 0xD7D43D4F, 0xAD8375C9, 0xD97923FC, 0x357FB800, 0xD540A8A9 };
	for (int s = 0; s < kHudTintStates; s++)
	{
		CHECK(strlen(HudTintMap(s)) == kHudTintTiles);
		CHECK(Fnv1a(HudTintMap(s)) == kSum[s]);
		int count[kHudTintCells] = {};
		for (int i = 0; i < kHudTintTiles; i++)
		{
			const int c = HudTintCell(s, i % kHudTintCols, i / kHudTintCols);
			CHECK(c >= -1 && c < kHudTintCells);
			if (c >= 0 && c < kHudTintCells)
				count[c]++;
		}
		for (int c = 0; c < kHudTintCells; c++)
			CHECK(count[c] >= 1 && count[c] <= 8);
	}
	CHECK(!HudTintMap(-1) && !HudTintMap(kHudTintStates));
	CHECK(HudTintCell(0, -1, 0) == -1 && HudTintCell(0, kHudTintCols, 0) == -1 && HudTintCell(0, 0, kHudTintRows) == -1);
	CHECK(HudTintCell(kHudTintStates, 5, 5) == -1);
	CHECK(HudTintCell(0, 5, 0) == 'm' - 'a' && HudTintCell(0, 0, 0) == -1);		// normal: the head, the empty corner
}

static void TestWords()
{
	for (uint32_t a = 0; a < 16; a++)
	{
		const uint32_t w = HudTintWiden(a);
		CHECK(w < 256 && Bits(w) >= 2 && Bits(w) <= 6);
		for (uint32_t b = 0; b < a; b++)
			CHECK(Bits(w ^ HudTintWiden(b)) >= 4);
	}
	CHECK(HudTintWiden(0) == 0x81 && HudTintWiden(1) == 0x8E && HudTintWiden(15) == 0x17);
}

static void TestColours()
{
	CHECK(HudTintColour(1) == 0xFFBFFFFFu && HudTintColour(0) == 0xFFBFFBFBu && HudTintColour(-1) == 0xFFBFF7F7u);
	for (int i = -kHudTintStep; i < kHudTintStep; i++)
		CHECK(HudTintStepColour(i + 1) == HudTintStepColour(i) + 0x101u);
	const SHudTint off = { 5, 0xA3, false }, on = { 5, 0xA3, true };
	for (int c = 0; c < kHudTintCells; c++)
	{
		CHECK(HudTintShade(on, c) == ((c < 8 ? HudTintWiden(5) >> c : 0xA3u >> (c - 8)) & 1 ? 1 : -1));
		CHECK(HudTintShade(off, c) == (c < 8 ? HudTintShade(on, c) : 0));
	}
	CHECK(HudTintShade(on, -1) == 0 && HudTintShade(on, kHudTintCells) == 0);
	uint32_t out[kHudTintTiles + 1];
	for (int s = 0; s < kHudTintStates; s++)
	{
		memset(out, 0xCD, sizeof(out));
		CHECK(HudTintColours(s, on, out));
		CHECK(out[kHudTintTiles] == 0xCDCDCDCDu);
		for (int i = 0; i < kHudTintTiles; i++)
			CHECK(out[i] == HudTintColour(HudTintShade(on, HudTintCell(s, i % kHudTintCols, i / kHudTintCols))));
	}
	memset(out, 0xCD, sizeof(out));
	CHECK(!HudTintColours(kHudTintStates, on, out) && !HudTintColours(-1, on, out) && out[0] == 0xCDCDCDCDu);
}

static void TestCorners()
{
	// Width and height of the sprite at 1280x720, 1920x1080, 2560x1440, 1024x768, 800x600.
	const float size[][2] = { { 62.5f, 70.3125f }, { 93.75f, 105.46875f }, { 125.f, 140.625f }, { 65.f, 75.f }, { 50.78125f, 58.59375f } };
	for (int k = 0; k < 5; k++)
		for (int side = 0; side < 2; side++)
		{
			const int n = side ? kHudTintRows : kHudTintCols;
			CHECK(HudTintCorner(size[k][side], n, 0) == 0.f && HudTintCorner(size[k][side], n, n) == size[k][side]);
			for (int i = 1; i <= n; i++)
			{
				const float a = HudTintCorner(size[k][side], n, i - 1), b = HudTintCorner(size[k][side], n, i);
				CHECK(b - a >= 3.f && b - a <= size[k][side] / n + 1.f);
				CHECK(i == n || b == floorf(b));
			}
		}
	CHECK(HudTintCorner(93.75f, 13, 1) == 7.f && HudTintCorner(93.75f, 13, 2) == 14.f && HudTintCorner(93.75f, 13, 3) == 22.f);
}

int main()
{
#ifdef SRM_TEST_X87_24
	unsigned word;
	_controlfp_s(&word, _PC_24, _MCW_PC);
#endif
	TestMaps();
	TestWords();
	TestColours();
	TestCorners();
	printf("srm_hud_tint_test: %d checks, %d failed\n", g_checks, g_failed);
	return g_failed ? 1 : 0;
}
