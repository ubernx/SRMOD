// The shades of the motion icon (SRMDemoFacts.h; described in the maintainers' documents). Main thread only.
//
// A test build made with SRM_DEMO_ICON_TEST (the way of SRM_DEMO_HOOK_TIMES in SrmHooks.cpp; touch this file) has the command
// srm_demos_test_icon, from the first picture with the icon on: 0 as always, 1 without a table, 2 with a table of white.

#include "stdafx.h"

#include "../SRMDemoFacts.h"
#include "../../SrmPure.h"
#include "SrmRecorder.h"
#include "SrmRelease.h"
#include "SrmIconShades.h"
#ifdef SRM_DEMO_ICON_TEST
#include "../../XR_IOConsole.h"
#include "../../xr_ioc_cmd.h"
#endif

using namespace srmd;

namespace {

enum
{
	kAsks = 5,			// per second, at most
	kWordMs = 30		// between two questions for the word of the take
};

CIconShades s_shades;
u64 s_next = 0;			// when it may be asked again
u32 s_serial = 0, s_asked = 0;

// What changes rarely and takes a while to find out.
u32 Asked(u64 now)
{
	if ((!s_next || s_serial != SrmPureSerial()) && now >= s_next) {
		s_serial = SrmPureSerial();
		s_next = now + CPU::qpc_freq / kAsks;
		s_asked = (SrmPureOn() ? 1 : 0) | (SrmPureActive(NULL, 0) ? 2 : 0) | (DeveloperBuild() ? 8 : 0);
	}
	return s_asked;
}

}	// namespace

const u32* SRMDemoIconShades(u32 state)
{
#ifdef SRM_DEMO_ICON_TEST
	static int s_test = 0;
	static u32 s_white[kHudTintTiles];
	if (!s_white[0]) {
		CMD4(CCC_Integer, "srm_demos_test_icon", &s_test, 0, 2);
		memset(s_white, 0xFF, sizeof(s_white));
	}
	if (s_test)
		return s_test == 1 ? NULL : s_white;
#endif
	const u64 now = RingStamp();
	// Not in every picture. A change is still seen early enough to be over within the first half second of its slot.
	static u64 s_word_next = 0;
	static bool s_open = false;
	static SHudTint t = {};
	if (now >= s_word_next || s_open != g_srm_take_open) {
		s_word_next = now + CPU::qpc_freq / 1000 * kWordMs;
		s_open = g_srm_take_open;
		u32 slot, bits;
		t.second_on = SRMDemoTintWord(slot, bits) != FALSE;
		t.second = bits & 0xFF;
	}
	t.first = Asked(now) | (g_srm_take_open ? 4 : 0);
	return s_shades.Colours(int(state), t, now / (CPU::qpc_freq / 1000));
}
