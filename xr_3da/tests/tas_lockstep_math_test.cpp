// Standalone unit test for TASLockstepMath.h (not part of any vcxproj).
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include "TASLockstepMath.h"

static int g_fail = 0;

static void check(bool ok, const char* what)
{
	printf("%s: %s\n", ok ? "ok" : "FAIL", what);
	if (!ok) g_fail = 1;
}

int main()
{
	char buf[256];
	check(tas_ms_to_ticks(10, 10000000ULL) == 100000ULL, "tas_ms_to_ticks(10, 10000000) == 100000");

	const uint32_t ms_list[] = { 0, 1, 10, 20, 999, 3600000 };
	const uint64_t f_list[] = { 10000000ULL, 3579545ULL, 2500000000ULL };
	for (int i = 0; i < 6; ++i)
		for (int j = 0; j < 3; ++j)
		{
			uint32_t ms = ms_list[i];
			uint64_t f = f_list[j];
			sprintf(buf, "round trip ms=%u f=%llu", ms, (unsigned long long)f);
			check(tas_ticks_to_ms(tas_ms_to_ticks(ms, f), f) == ms, buf);
		}

	check(tas_tick_delta_ms(0.01f, 1) == 10, "tas_tick_delta_ms(0.01f, 1) == 10");
	check(tas_tick_delta_ms(0.01f, 2) == 20, "tas_tick_delta_ms(0.01f, 2) == 20");
	check(tas_tick_delta_ms(0.02f, 1) == 20, "tas_tick_delta_ms(0.02f, 1) == 20");
	check(tas_tick_delta_ms(1.f / 60.f, 1) == 17, "tas_tick_delta_ms(1.f/60.f, 1) == 17");

	// A load's held clock: the next whole multiple of 2^17 ms strictly above the clock.
	check(c_tas_load_clock_period_ms == 131072u, "load clock period is 131072 ms");
	check(tas_load_clock_ms(0) == 131072u, "tas_load_clock_ms(0) == 131072");
	check(tas_load_clock_ms(6167) == 131072u, "tas_load_clock_ms(6167) == 131072");
	check(tas_load_clock_ms(131071) == 131072u, "tas_load_clock_ms(131071) == 131072");
	check(tas_load_clock_ms(131072) == 262144u, "tas_load_clock_ms(131072) == 262144 (strictly above)");
	check(tas_load_clock_ms(161092) == 262144u, "tas_load_clock_ms(161092) == 262144");
	check(tas_load_clock_ms(0x7FFE0000u) == 0x7FFE0000u, "tas_load_clock_ms keeps a clock whose next multiple passes 0x7FFFFFFF");
	bool grid_ok = true;
	for (uint32_t clock = 0; clock < 4u * 131072u; clock += 977u)
	{
		const uint32_t held = tas_load_clock_ms(clock);
		if (held <= clock || held - clock > 131072u || held % 131072u != 0u)
			grid_ok = false;
	}
	check(grid_ok, "tas_load_clock_ms is above the clock, at most one period above it, on the grid (4 periods)");

	// The seeds per tick: murmur3's finaliser of the tick, one stream per generator.
	check(tas_mix32(0u) == 0u, "tas_mix32(0) == 0");
	check(tas_mix32(1u) == 0x514E28B7u, "tas_mix32(1) == 0x514E28B7 (murmur3 fmix32)");
	check(tas_tick_seed(0, c_tas_seed_stream_random) != tas_tick_seed(0, c_tas_seed_stream_crt), "two streams give two seeds on one tick");
	check(tas_tick_seed(7, c_tas_seed_stream_random) == tas_tick_seed(7, c_tas_seed_stream_random), "a seed is a function of the tick");
	check(tas_tick_seed(1ULL << 32, c_tas_seed_stream_random) != tas_tick_seed(0, c_tas_seed_stream_random), "the tick's high word counts");
	// The first draw of CRandom (xrCore/_random.h) on 64 successive ticks: its coin repeats with no period up to 16,
	// where the linear seed of Task 19 repeated every 5 ticks.
	int coins[64];
	for (int t = 0; t < 64; ++t)
	{
		int32_t holdrand = (int32_t)tas_tick_seed((uint64_t)t, c_tas_seed_stream_random);
		holdrand = (int32_t)((uint32_t)holdrand * 214013u + 2531011u);
		coins[t] = ((holdrand >> 16) & 0x7fff) % 2;
	}
	bool periodic = false;
	for (int period = 1; period <= 16 && !periodic; ++period)
	{
		bool same = true;
		for (int t = period; t < 64 && same; ++t)
			same = coins[t] == coins[t - period];
		periodic = same;
	}
	check(!periodic, "the first draw's coin over 64 ticks has no period up to 16");
	if (!g_fail)
		printf("all ok\n");
	return g_fail;
}
