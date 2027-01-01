// Standalone unit test for TASStaminaMapswitch.h (not part of any vcxproj).
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include "TASStaminaMapswitch.h"

static int g_fail = 0;

static void check(bool ok, const char* what)
{
	printf("%s: %s\n", ok ? "ok" : "FAIL", what);
	if (!ok) g_fail = 1;
}

static bool near(float a, float b, float eps)
{
	const float d = a - b;
	return d <= eps && -d <= eps;
}

int main()
{
	using namespace tasstamina;

	// The gates.
	check(ShouldCredit(true, true, true, true, true), "all gates true -> credit");
	check(!ShouldCredit(false, true, true, true, true), "disabled -> no credit");
	check(!ShouldCredit(true, false, true, true, true), "not single player -> no credit");
	check(!ShouldCredit(true, true, false, true, true), "dead actor -> no credit");
	check(!ShouldCredit(true, true, true, false, true), "load time not removed (vanilla credits already) -> no credit");
	check(!ShouldCredit(true, true, true, true, false), "not certified as a map switch -> no credit");
	check(!ShouldCredit(false, false, false, false, false), "all gates false -> no credit");

	// The per-level load time.
	check(LoadMs("l02garbage") == 3751, "LoadMs of a known key (l02garbage) is its table value");
	check(LoadMs("l12ucontrolmonolith") == 2318, "LoadMs of the last table key");
	check(c_default_load_ms == 3430, "the default load time is the measured 3430 ms");
	check(LoadMs("l02garbage") != c_default_load_ms && LoadMs("l12ucontrolmonolith") != c_default_load_ms,
		"known keys do not fall back to the default");
	check(LoadMs("l02garbag") == c_default_load_ms, "LoadMs of a prefix of a key is the default");
	check(LoadMs("l02garbagex") == c_default_load_ms, "LoadMs of a key with a suffix is the default");
	check(LoadMs("nosuchlevel") == c_default_load_ms, "LoadMs of an unknown key is the default");
	check(LoadMs("") == c_default_load_ms, "LoadMs of an empty key is the default");
	check(LoadMs(0) == c_default_load_ms, "LoadMs of a null key is the default");
	bool keys_ok = true;
	for (unsigned i = 0; i < sizeof(c_level_loads) / sizeof(c_level_loads[0]); ++i)
		for (const char* c = c_level_loads[i].key; *c; ++c)
			if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9')))
				keys_ok = false;
	check(keys_ok, "every table key is in LevelKey form (lower-case letters and digits)");

	// The game time of a load.
	check(CreditGameSec(4000, 10.0f) == 40.0f, "CreditGameSec(4000, 10) == 40");
	check(near(CreditGameSec(5500, 10.0f), 55.0f, 1e-4f), "CreditGameSec(5500, 10) == 55");
	check(CreditGameSec(4000, 0.0f) == 0.0f, "time factor 0 -> 0");
	check(CreditGameSec(4000, -1.0f) == 0.0f, "negative time factor -> 0");
	check(CreditGameSec(0, 10.0f) == 0.0f, "zero load -> 0");

	// The amount with stock actor.ltx: satiety_power_v 0.000055, stand_power -0.005.
	const float stock_rate = 0.000055f - (-0.005f);
	const float sec = CreditGameSec(4000, 10.0f);
	check(near(CreditedPower(0.0f, 1.0f, stock_rate, sec), 0.2022f, 1e-6f), "stock credit of 40 s from 0 is 0.2022");
	check(near(CreditedPower(0.5f, 1.0f, stock_rate, sec), 0.7022f, 1e-6f), "stock credit of 40 s from 0.5 is 0.7022");

	// The clamp.
	check(CreditedPower(0.9f, 1.0f, stock_rate, sec) == 1.0f, "0.9 + 0.2022 clamps at max 1");
	check(CreditedPower(0.7f, 0.8f, stock_rate, sec) == 0.8f, "0.7 + 0.2022 clamps at max 0.8");
	check(CreditedPower(1.0f, 1.0f, stock_rate, sec) == 1.0f, "full power stays full");
	check(CreditedPower(0.95f, 0.8f, stock_rate, sec) == 0.95f, "power above max is not lowered");

	// Non-positive rate or span.
	check(CreditedPower(0.3f, 1.0f, 0.0f, sec) == 0.3f, "zero rate credits nothing");
	check(CreditedPower(0.3f, 1.0f, -0.01f, sec) == 0.3f, "negative rate credits nothing");
	check(CreditedPower(0.3f, 1.0f, stock_rate, 0.0f) == 0.3f, "zero span credits nothing");
	check(CreditedPower(0.3f, 1.0f, stock_rate, -5.0f) == 0.3f, "negative span credits nothing");

	printf(g_fail ? "FAILED\n" : "all passed\n");
	return g_fail;
}
