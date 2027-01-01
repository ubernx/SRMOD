// Standalone unit test for core/TasEdLiveBlast.h (design 2026-12-09-tas-grenade-stable, A1, A2 and round 2 ruling 5; not
// part of any vcxproj). Build (no extra flags):
//   cmd //c "xr_3da\\tests\\build_test.bat tas_live_blast_test" && intermediate/tas_tests_bin/tas_live_blast_test.exe
// The last line of a passing run is "PASSED".
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include "core/TasEdLiveBlast.h"

static int g_fail = 0;

static void check(bool ok, const char* what)
{
	printf("%s: %s\n", ok ? "ok" : "FAIL", what);
	if (!ok) g_fail = 1;
}

static bool same(const float a[3], float x, float y, float z)
{
	return a[0] == x && a[1] == y && a[2] == z;
}

int main()
{
	using namespace tased;

	// Record, then replay with compare: the stored values come back and the record becomes the replaying run's.
	{
		CLiveBlasts s;
		float e = 0.8152f, c[3] = { 1.f, 2.f, 3.f };
		check(s.Take(521, 7001, 1, false, e, c) == 1 && s.Size() == 1, "record: answer 1, one record");
		const SLiveBlast* r = s.Find(521, 7001);
		check(r && r->run == 1 && r->effect == 0.8152f && same(r->centre, 1.f, 2.f, 3.f), "record: tick, item, run and values stored");
		float e2 = 0.9861f, c2[3] = { 4.f, 5.f, 6.f };
		check(s.Take(521, 7001, 2, true, e2, c2) == 2, "replay: answer 2");
		check(e2 == 0.8152f && same(c2, 1.f, 2.f, 3.f), "replay: the recorded effect and centre come back");
		r = s.Find(521, 7001);
		check(r && r->run == 2 && r->effect == 0.8152f && s.Size() == 1, "replay: the record is the replaying run's, values unchanged");
		// Without compare the record is replaced.
		float e3 = 1.0463f, c3[3] = { 7.f, 8.f, 9.f };
		check(s.Take(521, 7001, 3, false, e3, c3) == 1 && s.Size() == 1, "no compare: replaces, still one record");
		r = s.Find(521, 7001);
		check(r && r->run == 3 && r->effect == 1.0463f && same(r->centre, 7.f, 8.f, 9.f) && e3 == 1.0463f, "no compare: the new values, the new run; the given values untouched");
		check(!s.Find(521, 7002) && !s.Find(520, 7001), "Find: another item or tick finds nothing");
	}

	// Two items on one tick are two records; with compare each replays its own.
	{
		CLiveBlasts s;
		float e = 0.5f, c[3] = { 0.f, 0.f, 0.f };
		s.Take(600, 10, 1, false, e, c);
		e = 0.6f; c[0] = 1.f;
		s.Take(600, 11, 1, false, e, c);
		check(s.Size() == 2 && s.Find(600, 10)->effect == 0.5f && s.Find(600, 11)->effect == 0.6f, "two items on one tick: two records");
		float x = 9.f, xc[3] = { 9.f, 9.f, 9.f };
		check(s.Take(600, 11, 2, true, x, xc) == 2 && x == 0.6f && xc[0] == 1.f, "two items: the matching one replays");
		// No match and two records on the tick: no fallback, the values are stored as a new record.
		float y = 0.7f, yc[3] = { 2.f, 2.f, 2.f };
		unsigned fb = 12345;
		check(s.Take(600, 12, 2, true, y, yc, &fb) == 1 && y == 0.7f && fb == 12345 && s.Size() == 3, "no match, two records on the tick: no fallback, recorded");
	}

	// Round 2 ruling 5: no match and exactly one record on the tick: that record replays, its item is told.
	{
		CLiveBlasts s;
		float e = 0.8f, c[3] = { 1.f, 1.f, 1.f };
		s.Take(521, 7001, 1, false, e, c);
		float f = 1.f, fc[3] = { 5.f, 5.f, 5.f };
		unsigned fb = 0;
		check(s.Take(521, 8123, 2, true, f, fc, &fb) == 3, "fallback: answer 3");
		check(f == 0.8f && same(fc, 1.f, 1.f, 1.f) && fb == 7001, "fallback: the record's values and its item id");
		check(s.Size() == 1 && s.Find(521, 7001) && s.Find(521, 7001)->run == 2, "fallback: the record is the replaying run's, no new record");
		float g = 1.f, gc[3] = { 5.f, 5.f, 5.f };
		check(s.Take(521, 8123, 3, true, g, gc) == 3 && g == 0.8f, "fallback: works without the out-parameter");
		// Without compare no fallback: a new record.
		float h = 0.3f, hc[3] = { 3.f, 3.f, 3.f };
		check(s.Take(521, 8123, 4, false, h, hc) == 1 && s.Size() == 2, "no compare: no fallback, a second record");
		// No record on that tick at all: recorded.
		float k = 0.4f, kc[3] = { 4.f, 4.f, 4.f };
		check(s.Take(530, 8123, 4, true, k, kc) == 1 && k == 0.4f && s.Size() == 3, "compare, nothing on the tick: recorded");
	}

	// The fallback takes no record this run already used: after run 2 replayed the tick's one record, a second item on that
	// tick in run 2 is another explosive and is recorded.
	{
		CLiveBlasts s;
		float e = 0.8f, c[3] = { 1.f, 1.f, 1.f };
		s.Take(521, 7001, 1, false, e, c);
		float f = 1.f, fc[3] = { 5.f, 5.f, 5.f };
		check(s.Take(521, 8123, 2, true, f, fc) == 3 && s.Find(521, 7001)->run == 2, "used by run 2: the fallback replays the record");
		float g = 0.6f, gc[3] = { 6.f, 6.f, 6.f };
		unsigned fb = 12345;
		check(s.Take(521, 9000, 2, true, g, gc, &fb) == 1 && g == 0.6f && same(gc, 6.f, 6.f, 6.f) && fb == 12345, "second item in run 2: answer 1, its own values");
		check(s.Size() == 2 && s.Find(521, 9000) && s.Find(521, 9000)->run == 2 && s.Find(521, 7001)->effect == 0.8f, "second item in run 2: a second record, the first unchanged");
	}

	// DropAfter keeps tick == index; DropForeignAt removes only other runs' records of that tick; Clear.
	{
		CLiveBlasts s;
		float e = 1.f, c[3] = { 0.f, 0.f, 0.f };
		s.Take(100, 1, 1, false, e, c);
		s.Take(200, 1, 1, false, e, c);
		s.Take(200, 2, 2, false, e, c);
		s.Take(300, 1, 1, false, e, c);
		s.DropAfter(200);
		check(s.Size() == 3 && s.Find(100, 1) && s.Find(200, 1) && s.Find(200, 2) && !s.Find(300, 1), "DropAfter: tick > index goes, tick == index stays");
		s.DropForeignAt(200, 2);
		check(s.Size() == 2 && s.Find(100, 1) && !s.Find(200, 1) && s.Find(200, 2), "DropForeignAt: other runs' records of that tick go, its own and other ticks stay");
		s.DropForeignAt(100, 2);
		check(s.Size() == 1 && !s.Find(100, 1), "DropForeignAt: another tick");
		s.DropAfter(0);
		check(s.Size() == 0, "DropAfter(0): records after tick 0 go");
		s.Take(0, 1, 1, false, e, c);
		s.Take(5, 1, 1, false, e, c);
		s.Clear();
		check(s.Size() == 0 && !s.Find(0, 1), "Clear: nothing left");
	}

	printf("%s\n", g_fail ? "FAILED" : "PASSED");
	return g_fail;
}
