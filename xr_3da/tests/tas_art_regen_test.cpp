// Standalone unit test for TASArtRegen.h (not part of any vcxproj).
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include "TASArtRegen.h"

static int g_fail = 0;

static void check(bool ok, const char* what)
{
	printf("%s: %s\n", ok ? "ok" : "FAIL", what);
	if (!ok) g_fail = 1;
}

static bool near(double a, double b, double eps)
{
	const double d = a - b;
	return d <= eps && -d <= eps;
}

// n updates of a constant delta d from an empty clock: the applied game time in total, the applies and the clock left.
struct SRun { double applied; int applies; float acc; };

static SRun run(int n, float d, bool every_delta)
{
	SRun r = { 0.0, 0, 0.0f };
	for (int i = 0; i < n; ++i)
	{
		float t = -1.0f;
		if (tasartregen::Step(r.acc, d, every_delta, t))
		{
			r.applied += t;
			++r.applies;
		}
		else if (t != 0.0f)
			r.applies = -1000000;	// a step that applies nothing must say apply_time 0
	}
	return r;
}

int main()
{
	using namespace tasartregen;

	check(c_update_time == 0.100f, "the clock gathers ARTEFACTS_UPDATE_TIME 0.1 game s");
	check(0.05f + 0.05f >= c_update_time, "two 0.05 deltas reach 0.1 in float (k=2 at 0.05)");

	// Single steps of the vanilla rule.
	{
		float acc = 0.0f, t = 1.0f;
		check(!Step(acc, 0.1f, false, t) && acc == 0.1f && t == 0.0f, "vanilla: the first 0.1 step only adds");
		check(Step(acc, 0.1f, false, t) && t == 0.1f && acc == 0.0f, "vanilla: the second applies 0.1 and drops its own 0.1");
		acc = 0.09f;
		check(!Step(acc, 0.5f, false, t) && near(acc, 0.59, 1e-6), "vanilla: below 0.1 a big delta is added whole");
		check(Step(acc, 0.5f, false, t) && near(t, 0.59, 1e-6) && acc == 0.0f, "vanilla: the next call applies the sum");
	}
	// Single steps of the every-delta rule.
	{
		float acc = 0.0f, t = 1.0f;
		check(Step(acc, 0.1f, true, t) && t == 0.1f && acc == 0.0f, "true: a 0.1 step applies its own 0.1 at once");
		check(!Step(acc, 0.04f, true, t) && acc == 0.04f && t == 0.0f, "true: 0.04 only adds");
		check(!Step(acc, 0.04f, true, t) && t == 0.0f, "true: 0.08 only adds");
		check(Step(acc, 0.04f, true, t) && near(t, 0.12, 1e-6) && acc == 0.0f, "true: 0.12 applies with the last delta in it");
		acc = 0.0f;
		check(Step(acc, 10.0f, true, t) && t == 10.0f, "true: a timeaccel tick (10 game s) applies 10");
	}

	// The measured ratios (k/(k+1) for vanilla, 1 for the every-delta rule), over 1200 updates.
	{
		const SRun v = run(1200, 0.1f, false), f = run(1200, 0.1f, true);
		check(near(v.applied / (1200 * 0.1), 0.5, 1e-4) && v.applies == 600, "lockstep 0.1 game s tick: vanilla gives 1/2");
		check(near(f.applied / (1200 * 0.1), 1.0, 1e-4) && f.applies == 1200, "lockstep 0.1 game s tick: true gives all");
	}
	{
		const SRun v = run(1200, 0.2f, false), f = run(1200, 0.2f, true);
		check(near(v.applied / (1200 * 0.2), 0.5, 1e-4), "20 ms tick (0.2 game s): vanilla 1/2");
		check(near(f.applied / (1200 * 0.2), 1.0, 1e-4), "20 ms tick: true all");
	}
	{
		const SRun v = run(1200, 0.05f, false), f = run(1200, 0.05f, true);
		check(near(v.applied / (1200 * 0.05), 2.0 / 3.0, 1e-3), "0.05 game s (ph 200): vanilla 2/3");
		check(near((f.applied + f.acc) / (1200 * 0.05), 1.0, 1e-4), "0.05 game s: true all");
	}
	{
		const SRun v = run(1200, 0.04f, false), f = run(1200, 0.04f, true);
		check(near(v.applied / (1200 * 0.04), 3.0 / 4.0, 1e-3), "0.04 game s (ph 250): vanilla 3/4");
		check(near((f.applied + f.acc) / (1200 * 0.04), 1.0, 1e-4), "0.04 game s: true all");
	}
	{
		// 0.0105, not 0.01: ten float 0.01 deltas sum to just below 0.1 (k would be 11).
		const SRun v = run(11000, 0.0105f, false), f = run(11000, 0.0105f, true);
		check(near(v.applied / (11000 * 0.0105), 10.0 / 11.0, 2e-3), "0.0105 game s (about 1000 fps): vanilla 10/11");
		check(near((f.applied + f.acc) / (11000 * 0.0105), 1.0, 1e-3), "0.0105 game s: true all");
	}
	{
		const SRun v = run(100, 10.0f, false), f = run(100, 10.0f, true);
		check(near(v.applied / (100 * 10.0), 0.5, 1e-4), "timeaccel 10 game s tick: vanilla 1/2");
		check(near(f.applied / (100 * 10.0), 1.0, 1e-4) && f.applies == 100, "timeaccel 10 game s tick: true all, every tick");
	}
	// Uneven deltas (a free frame rate): the every-delta rule loses nothing, the clock left included.
	{
		const float d[] = { 0.007f, 0.031f, 0.066f, 0.002f, 0.12f, 0.0f, 0.05f, 0.049f, 0.3f, 0.011f };
		float acc = 0.0f;
		double sum = 0.0, applied = 0.0;
		bool below = true;
		for (int rep = 0; rep < 50; ++rep)
			for (int i = 0; i < (int)(sizeof(d) / sizeof(d[0])); ++i)
			{
				float t;
				if (Step(acc, d[i], true, t))
					applied += t;
				sum += d[i];
				below = below && acc < c_update_time;
			}
		check(below, "true: the clock never stays at or above 0.1");
		check(near(applied + acc, sum, 1e-3), "true: applied + clock left = all the game time");
	}

	printf(g_fail ? "FAILED\n" : "all passed\n");
	return g_fail;
}
