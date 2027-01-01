// Standalone unit test of the TAS editor's path statistics, split times, comparison and path cache
// (core/TasEdStats, core/TasEdPathCache). Not part of any vcxproj.
// Build and run from the repository root in Git Bash:
//   cmd //c "xr_3da\\tests\\build_test.bat tas_stats_test" && intermediate/tas_tests_bin/tas_stats_test.exe
// The last line of a passing run is "all ok".
#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <math.h>
#include <time.h>
#include <string>
#include <vector>
#include <algorithm>
#include "TASScriptGrammar.h"
#include "core/TasEdGeometry.inl"
#include "core/TasEdPath.inl"
#include "core/TasEdStats.inl"
#include "core/TasEdPathCache.inl"

using namespace tased;

static int g_fail = 0;          // failed checks of the whole run
static int g_test_fail = 0;     // failed checks of the running test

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

static bool close_to(float a, float b, float eps = 1e-3f) { return fabsf(a - b) <= eps; }
static bool is_nan(float v) { return v != v; }

static const float kTick = 0.01f;

static SSample Sample(int i, float z, float speed)
{
	SSample s;
	memset(&s, 0, sizeof(s));
	s.tick = (unsigned long long)i; s.steps = (unsigned long long)i; s.time_ms = (unsigned)(i * 10);
	s.pos[2] = z; s.vel[2] = speed;
	return s;
}

static SSample SampleAt(int i, double x, double z)
{
	SSample s = Sample(i, (float)z, 0.f);
	s.pos[0] = (float)x;
	return s;
}

// A straight run along +z at the given speed, count samples, one per tick.
static CPath Straight(int count, float speed)
{
	CPath path;
	for (int i = 0; i < count; ++i) path.Push(Sample(i, speed * kTick * i, speed));
	return path;
}

// 10 ticks on the ground, an airborne phase of air_ticks samples that is a ballistic arc of
// 0.9 s when air_ticks is 90, then 10 ticks on the ground; 6 m/s forward all the time. steered
// sets the strafebot's flag on the airborne ticks, held_strafe holds D in the air.
static CPath WithJump(int air_ticks, bool steered = false, bool held_strafe = false)
{
	const float g = 9.81f, vy0 = g * 0.45f;
	CPath path;
	const int total = 10 + air_ticks + 10;
	for (int i = 0; i < total; ++i) {
		SSample s = Sample(i, 6.f * kTick * i, 6.f);
		if (i >= 10 && i < 10 + air_ticks) {
			const float t = (i - 10) * kTick;
			s.pos[1] = vy0 * t - 0.5f * g * t * t;
			s.vel[1] = vy0 - g * t;
			s.airborne = 1;
			if (steered) s.flags = kSampleFlagBotSteers;
			if (held_strafe) s.mstate = 1 | 8;
		}
		path.Push(s);
	}
	return path;
}

// A gate across the z axis at z: 2 m long (x), 2 m high (y) and thin (no width) along z.
static tasg::SZone GateAtZ(float z, float x = 0.f, float half_width = 0.f)
{
	tasg::SZone zone = tasg::detail::empty_zone();
	zone.center.x = x;
	zone.center.z = z;
	zone.extents.x = 1.f; zone.extents.y = 1.f; zone.extents.z = half_width;
	zone.yaw_deg = 0.f;
	tasg::FinalizeZone(zone);
	return zone;
}

static SVec V(float x, float y, float z) { SVec v = { x, y, z }; return v; }

// A path that walks the polyline through the points (x and z, y 0) at speed, one sample per tick;
// the last sample lies exactly on the last point.
static CPath AlongPolyline(const std::vector<SVec>& points, double speed)
{
	CPath path;
	double total = 0;
	std::vector<double> cum(1, 0.0);
	for (size_t k = 1; k < points.size(); ++k) {
		const double dx = points[k].x - points[k - 1].x, dz = points[k].z - points[k - 1].z;
		total += sqrt(dx * dx + dz * dz);
		cum.push_back(total);
	}
	const double step = speed * kTick;
	int i = 0;
	size_t seg = 1;
	for (;; ++i) {
		double s = i * step;
		if (s > total - 1e-4) s = total;       // no step of a few micrometres at the end (step is a float tick)
		while (seg + 1 < cum.size() && cum[seg] < s) ++seg;
		const double f = cum[seg] > cum[seg - 1] ? (s - cum[seg - 1]) / (cum[seg] - cum[seg - 1]) : 0.0;
		path.Push(SampleAt(i, points[seg - 1].x + f * (points[seg].x - points[seg - 1].x), points[seg - 1].z + f * (points[seg].z - points[seg - 1].z)));
		if (s >= total) break;
	}
	return path;
}

static void summary_of_straight_run()
{
	CPath path = Straight(101, 6.f);
	SSummary s;
	memset(&s, 0, sizeof(s));
	ComputeSummary(path, kTick, s);
	CHECK(s.ticks == 101);
	CHECK(close_to(s.seconds, 1.0f));
	CHECK(close_to(s.path_length, 6.0f));
	CHECK(close_to(s.average_speed, 6.0f));
	CHECK(close_to(s.top_speed, 6.0f));
	CHECK(s.jumps == 0);
	CHECK(close_to(s.air_seconds, 0.f));
	CHECK(s.finish_tick == -1);           // never at a level changer
	CHECK(is_nan(s.finish_seconds));
	CHECK(!s.finish_is_live);
}

// A level change the box answered (either way) is no finish: only the changer's shape contact is.
static void finish_ignores_level_change_verdict_marks()
{
	CPath path;
	for (int i = 0; i < 101; ++i) {
		SSample s = Sample(i, 6.f * kTick * i, 6.f);
		if (i == 50) s.notices = kNoticeLevelChangeRejected;
		if (i == 60) s.notices = kNoticeLevelChangeApproved;
		path.Push(s);
	}
	SSummary s;
	ComputeSummary(path, kTick, s);
	CHECK(s.finish_tick == -1);
	CHECK(is_nan(s.finish_seconds));
	CPath path2;
	for (int i = 0; i < 101; ++i) {
		SSample s2 = Sample(i, 6.f * kTick * i, 6.f);
		if (i == 50) s2.notices = kNoticeLevelChangeRejected;
		if (i >= 70) s2.notices = kNoticeLevelChanger | kNoticeLevelChangeApproved;
		path2.Push(s2);
	}
	ComputeSummary(path2, kTick, s);
	CHECK(s.finish_tick == 70);
}

static void finish_is_the_first_level_changer_contact()
{
	CPath path;
	for (int i = 0; i < 101; ++i) {
		SSample s = Sample(i, 6.f * kTick * i, 6.f);
		if (i >= 70) s.notices = kNoticeLevelChanger | 2u;
		else if (i == 30) s.notices = 2u;              // another notice is not the finish
		path.Push(s);
	}
	SSummary s;
	ComputeSummary(path, kTick, s);
	CHECK(s.finish_tick == 70);
	CHECK(close_to(s.finish_seconds, 0.7f));
	CHECK(close_to(s.seconds, 1.0f));                  // still the whole path
	CHECK(!s.finish_is_live);
}

static void jump_is_found_with_length_and_peak()
{
	CPath path = WithJump(90);
	std::vector<SJumpStats> jumps;
	ComputeJumps(path, kTick, jumps);
	CHECK(jumps.size() == 1);
	if (jumps.size() != 1) return;
	const SJumpStats& j = jumps[0];
	CHECK(j.takeoff_tick == 10);
	CHECK(j.landing_tick == 100);
	CHECK(close_to(j.air_seconds, 0.9f));
	CHECK(close_to(j.length, 5.4f));
	CHECK(close_to(j.peak_height, 9.81f * 0.45f * 0.45f * 0.5f));
	CHECK(close_to(j.takeoff_speed, 6.f));
	CHECK(close_to(j.peak_speed, 6.f));
	CHECK(close_to(j.landing_speed, 6.f));
	CHECK(!j.strafed);
	CHECK(!j.bot_steered);
	SSummary s;
	ComputeSummary(path, kTick, s);
	CHECK(s.jumps == 1);
	CHECK(close_to(s.air_seconds, 0.9f));
}

static void strafed_means_the_bot_steered()
{
	std::vector<SJumpStats> sj;
	ComputeJumps(WithJump(90, true), kTick, sj);
	CHECK(sj.size() == 1 && sj[0].strafed && sj[0].bot_steered);
	ComputeJumps(WithJump(90, false, true), kTick, sj);         // D held by hand, no bot
	CHECK(sj.size() == 1 && !sj[0].strafed && !sj[0].bot_steered);
}

static void short_hops_are_ignored()
{
	std::vector<SJumpStats> jumps;
	ComputeJumps(WithJump(3), kTick, jumps);
	CHECK(jumps.empty());
	ComputeJumps(WithJump(4), kTick, jumps);
	CHECK(jumps.size() == 1);
	// A path that ends in the air needs as many airborne samples as a landed one.
	CPath cut;
	for (int i = 0; i < 14; ++i) { SSample s = Sample(i, 0.06f * i, 6.f); s.airborne = i >= 10; cut.Push(s); }
	ComputeJumps(cut, kTick, jumps);
	CHECK(jumps.size() == 1);
	// The summary's time airborne has every airborne phase, the short hop too.
	SSummary s;
	ComputeSummary(WithJump(3), kTick, s);
	CHECK(close_to(s.air_seconds, 0.03f));
}

static void node_stats_intervals()
{
	CPath path = Straight(101, 6.f);
	std::vector<int> ticks;
	ticks.push_back(0); ticks.push_back(20); ticks.push_back(50);
	std::vector<SNodeStats> out;
	ComputeNodeStats(path, ticks, kTick, out);
	CHECK(out.size() == 3);
	if (out.size() != 3) return;
	CHECK(out[0].node == 0 && out[1].node == 1 && out[2].node == 2);
	CHECK(out[1].tick == 20 && out[2].tick == 50);
	CHECK(close_to(out[0].seconds_since_previous, 0.f));
	CHECK(close_to(out[1].seconds_since_previous, 0.2f));
	CHECK(close_to(out[2].seconds_since_previous, 0.3f));
	CHECK(close_to(out[2].speed, 6.f));
	CHECK(close_to(out[2].position[2], 3.0f));

	// A node that is never reached is marked, not put at the start.
	ticks.clear();
	ticks.push_back(20); ticks.push_back(-1); ticks.push_back(50);
	ComputeNodeStats(path, ticks, kTick, out);
	CHECK(out.size() == 3);
	if (out.size() != 3) return;
	CHECK(out[1].tick == -1);
	CHECK(is_nan(out[1].seconds_since_previous) && is_nan(out[1].speed));
	CHECK(close_to(out[2].seconds_since_previous, 0.3f));
}

static void split_crossing_is_interpolated()
{
	CPath path = Straight(101, 6.f);
	std::vector<tasg::SZone> splits;
	splits.push_back(GateAtZ(3.03f));
	splits.push_back(GateAtZ(50.f));       // never reached
	std::vector<SSplitTime> out;
	ComputeSplitTimes(path, splits, kTick, out);
	CHECK(out.size() == 1);
	if (out.empty()) return;
	CHECK(out[0].split == 0);
	CHECK(out[0].tick == 51);              // the segment from sample 50 (z 3.00) to 51 (z 3.06)
	CHECK(close_to(out[0].fraction, 0.029f / 0.06f));   // entered at z 3.029 (the 1 mm tolerance)
	CHECK(close_to(out[0].seconds, 0.50483f, 1e-4f));
}

static void splits_are_gates_not_planes()
{
	std::vector<tasg::SZone> splits;
	splits.push_back(GateAtZ(10.f));
	std::vector<SSplitTime> out;

	// 30 m across in x, along +z past z 10, then back across to x 0 at z 20: the gate's plane
	// z 10 is crossed only beside the gate, at x 30.
	std::vector<SVec> beside;
	beside.push_back(V(0, 0, 0)); beside.push_back(V(30, 0, 0)); beside.push_back(V(30, 0, 20)); beside.push_back(V(0, 0, 20));
	ComputeSplitTimes(AlongPolyline(beside, 6.0), splits, kTick, out);
	CHECK(out.empty());

	// Two metres beside the gate's edge (x 3, the gate ends at x 1): no crossing.
	std::vector<SVec> two_beside;
	two_beside.push_back(V(3, 0, 0)); two_beside.push_back(V(3, 0, 20));
	ComputeSplitTimes(AlongPolyline(two_beside, 6.0), splits, kTick, out);
	CHECK(out.empty());

	// Turns back 2 m short of the gate, then reaches it later.
	std::vector<SVec> back;
	back.push_back(V(0, 0, 0)); back.push_back(V(0, 0, 8)); back.push_back(V(0, 0, 2)); back.push_back(V(0, 0, 12));
	const CPath turn = AlongPolyline(back, 6.0);
	ComputeSplitTimes(turn, splits, kTick, out);
	CHECK(out.size() == 1);
	if (out.size() == 1) {
		CHECK(out[0].tick > 0 && turn.At((size_t)out[0].tick).pos[2] >= 9.99f);
		CHECK(close_to(out[0].seconds, (8.f + 6.f + 8.f - 0.001f) / 6.f, 2e-3f));
	}

	// A thin gate jumped over in one tick: the segment test still sees it.
	CPath hop;
	hop.Push(Sample(0, 9.5f, 0.f)); hop.Push(Sample(1, 10.5f, 0.f)); hop.Push(Sample(2, 11.5f, 0.f));
	ComputeSplitTimes(hop, splits, kTick, out);
	CHECK(out.size() == 1);
	if (out.size() == 1) { CHECK(out[0].tick == 1); CHECK(close_to(out[0].fraction, 0.499f)); }

	// A segment that starts inside the box crosses at its start.
	std::vector<tasg::SZone> wide;
	wide.push_back(GateAtZ(10.f, 0.f, 0.5f));
	CPath inside;
	inside.Push(Sample(0, 9.8f, 0.f)); inside.Push(Sample(1, 9.9f, 0.f));
	ComputeSplitTimes(inside, wide, kTick, out);
	CHECK(out.size() == 1);
	if (out.size() == 1) { CHECK(out[0].tick == 1); CHECK(out[0].fraction == 0.f); CHECK(close_to(out[0].seconds, 0.f)); }
}

static void compare_rows_and_end()
{
	CPath a = Straight(101, 6.f);
	CPath b = Straight(96, 6.3f);
	std::vector<tasg::SZone> splits;
	splits.push_back(GateAtZ(3.03f));
	splits.push_back(GateAtZ(5.9f));       // both cross it
	std::vector<SSplitTime> sa, sb;
	ComputeSplitTimes(a, splits, kTick, sa);
	ComputeSplitTimes(b, splits, kTick, sb);
	CHECK(sa.size() == 2);
	CHECK(sb.size() == 2);
	if (sa.size() != 2 || sb.size() != 2) return;
	std::vector<SCompareRow> rows;
	Compare(sa, sb, 1.0f, 0.95f, rows);
	CHECK(rows.size() == 3);
	if (rows.size() != 3) return;
	CHECK(rows[0].split == 0);
	CHECK(close_to(rows[0].seconds_a, 0.505f));
	CHECK(close_to(rows[0].delta, rows[0].seconds_a - rows[0].seconds_b));
	CHECK(rows[0].delta > 0);
	CHECK(rows[2].split == -1);
	CHECK(close_to(rows[2].seconds_a, 1.0f));
	CHECK(close_to(rows[2].seconds_b, 0.95f));
	CHECK(close_to(rows[2].delta, 0.05f));

	// A split only one path crossed gets no row.
	std::vector<SSplitTime> only_b;
	only_b.push_back(sb[0]);
	Compare(sa, only_b, 1.0f, 0.95f, rows);
	CHECK(rows.size() == 2);
}

static void compare_refuses_different_starts()
{
	std::string why;
	CHECK(Comparable(7, 7, why));
	why.clear();
	CHECK(!Comparable(7, 8, why));
	CHECK(!why.empty());
	why.clear();
	CHECK(!Comparable(kStartHashUnknown, kStartHashUnknown, why));    // two unknown starts are not equal
	CHECK(!why.empty());
}

static void lead_curve_of_faster_path_grows()
{
	CPath fast = Straight(101, 6.3f);
	CPath slow = Straight(101, 6.f);
	std::vector<float> lead;
	LeadCurve(fast, slow, kTick, lead);
	CHECK(lead.size() == 101);
	if (lead.size() != 101) return;
	CHECK(close_to(lead[0], 0.f));
	CHECK(lead[20] > 0.f);
	CHECK(lead[60] > lead[20]);
	CHECK(close_to(lead[60], 0.0005f * 60, 2e-4f));
	CHECK(lead[95] == lead[95]);           // finite
	CHECK(lead[100] == lead[95]);          // beyond the slow path's 6 m: the last valid value, exactly
}

static void lead_of_a_path_against_itself_is_zero()
{
	// Stand 1 s, run 1 s, stand 2 s in the middle, run 1 s.
	CPath path;
	float z = 0;
	for (int i = 0; i < 500; ++i) {
		const bool moving = (i >= 100 && i < 200) || i >= 400;
		if (moving) z += 0.06f;
		path.Push(Sample(i, z, moving ? 6.f : 0.f));
	}
	std::vector<float> lead;
	LeadCurve(path, path, kTick, lead);
	CHECK(lead.size() == 500);
	int wrong = 0;
	for (size_t i = 0; i < lead.size(); ++i) if (!(fabsf(lead[i]) <= 1e-5f)) ++wrong;
	CHECK(wrong == 0);
	if (wrong) printf("  %d of %d values are not 0; lead[250] %.4f\n", wrong, (int)lead.size(), lead.size() > 250 ? lead[250] : 0.f);
}

static void long_path_sums_in_double()
{
	// 180 000 samples (30 minutes) around a circle of 50 m radius at 6 m/s; b runs the same circle
	// half a tick ahead.
	const int n = 180000;
	const double r = 50.0, dtheta = 6.0 * kTick / r;
	CPath a, b;
	for (int i = 0; i < n; ++i) {
		a.Push(SampleAt(i, r * cos(i * dtheta), r * sin(i * dtheta)));
		b.Push(SampleAt(i, r * cos((i + 0.5) * dtheta), r * sin((i + 0.5) * dtheta)));
	}
	SSummary s;
	ComputeSummary(a, kTick, s);
	const double exact = (n - 1) * 2.0 * r * sin(dtheta / 2);
	CHECK(fabs(s.path_length - exact) <= 0.01);
	if (!(fabs(s.path_length - exact) <= 0.01)) printf("  length %.4f, exact %.4f\n", s.path_length, exact);
	std::vector<float> lead;
	LeadCurve(b, a, kTick, lead);       // b is half a tick ahead of a: +0.005 s
	CHECK(lead.size() == (size_t)n);
	float worst = 0;
	for (size_t i = 1; i + 1 < lead.size(); ++i) {           // the last tick of b is beyond a's last sample
		const float e = fabsf(lead[i] - 0.005f);
		if (!(e <= worst)) worst = e;
	}
	CHECK(worst <= 0.001f);
	CHECK(lead.empty() || close_to(lead.back(), lead[lead.size() - 2]));   // past b's end: the last valid value
	if (!(worst <= 0.001f)) printf("  worst lead error %.4f s\n", worst);
}

static void lead_by_progress_agrees_with_compare_end()
{
	// a runs an L of 60 m, b cuts its corner (54.1 m); both at 6 m/s to the same end point.
	std::vector<SVec> la, lb;
	la.push_back(V(0, 0, 0)); la.push_back(V(0, 0, 30)); la.push_back(V(30, 0, 30));
	lb.push_back(V(0, 0, 0)); lb.push_back(V(0, 0, 20)); lb.push_back(V(10, 0, 30)); lb.push_back(V(30, 0, 30));
	const CPath a = AlongPolyline(la, 6.0), b = AlongPolyline(lb, 6.0);
	SSummary sa, sb;
	ComputeSummary(a, kTick, sa);
	ComputeSummary(b, kTick, sb);
	std::vector<SCompareRow> rows;
	Compare(std::vector<SSplitTime>(), std::vector<SSplitTime>(), sa.seconds, sb.seconds, rows);
	CHECK(rows.size() == 1);
	std::vector<float> lead;
	LeadCurve(a, b, kTick, lead);
	CHECK(lead.size() == a.Size());
	if (lead.empty() || rows.empty()) return;
	CHECK(rows[0].delta > 0.9f);                       // b is ahead by about 0.98 s
	CHECK(close_to(lead.back(), -rows[0].delta, 2e-3f));
	if (!close_to(lead.back(), -rows[0].delta, 2e-3f)) printf("  last lead %.4f, end delta %.4f\n", lead.back(), rows[0].delta);
	CHECK(close_to(lead[100], 0.f));                   // on the common first 20 m
}

static void lead_after_a_long_short_cut()
{
	// a goes round a detour 30 m deep (70 m of route between the corners), b runs straight on; at a
	// run and at a walk (the forward window covers fewer metres at a walk).
	const double speeds[] = { 6.0, 1.5 };
	for (int k = 0; k < 2; ++k) {
		std::vector<SVec> la, lb;
		la.push_back(V(0, 0, 0)); la.push_back(V(0, 0, 20)); la.push_back(V(-30, 0, 20)); la.push_back(V(-30, 0, 30));
		la.push_back(V(0, 0, 30)); la.push_back(V(0, 0, 50));
		lb.push_back(V(0, 0, 0)); lb.push_back(V(0, 0, 50));
		const CPath a = AlongPolyline(la, speeds[k]), b = AlongPolyline(lb, speeds[k]);
		SSummary sa, sb;
		ComputeSummary(a, kTick, sa);
		ComputeSummary(b, kTick, sb);
		std::vector<float> lead;
		LeadCurve(a, b, kTick, lead);
		CHECK(lead.size() == a.Size());
		if (lead.empty()) continue;
		const float delta = sa.seconds - sb.seconds;
		CHECK(close_to(lead.back(), -delta, 0.02f));
		if (!close_to(lead.back(), -delta, 0.02f)) printf("  speed %.1f: last lead %.4f, end delta %.4f\n", speeds[k], lead.back(), delta);
		int nan = 0;
		for (size_t i = 0; i < lead.size(); ++i) if (is_nan(lead[i])) ++nan;
		CHECK(nan == 0);
		if (nan) printf("  speed %.1f: %d of %d values NaN\n", speeds[k], nan, (int)lead.size());
	}
}

static void lead_ends_with_the_last_valid_value()
{
	// b stops 5 cm before a's end on a's line: the last values of the lead keep the last valid one.
	const CPath a = Straight(601, 6.f);
	const CPath b = Straight(593, 6.f);
	std::vector<float> lead;
	LeadCurve(a, b, kTick, lead);
	CHECK(lead.size() == a.Size());
	if (lead.empty()) return;
	CHECK(!is_nan(lead.back()));
	CHECK(close_to(lead.back(), 0.f));
}

static void lead_with_b_off_the_line_stays_linear()
{
	// 180 000 samples of a straight run, b 3.5 m beside it (every sample of b searches the grid). The
	// cost grows linearly: all samples take less than three times what half of them take (a bound
	// that holds in a debug build on a loaded machine, unlike a wall-clock limit).
	const int n = 180000;
	double seconds[2] = { 0, 0 };
	for (int pass = 0; pass < 2; ++pass) {
		const int count = pass == 0 ? n / 2 : n;
		CPath a, b;
		for (int i = 0; i < count; ++i) {
			a.Push(SampleAt(i, 0.0, 6.0 * kTick * i));
			b.Push(SampleAt(i, 3.5, 6.0 * kTick * i));
		}
		const clock_t start = clock();
		std::vector<float> lead;
		LeadCurve(a, b, kTick, lead);
		seconds[pass] = (double)(clock() - start) / CLOCKS_PER_SEC;
		CHECK(lead.size() == (size_t)count);
	}
	CHECK(seconds[1] < 3.0 * seconds[0] + 0.05);       // 50 ms for the clock's resolution
	printf("  %.2f s for %d samples, %.2f s for %d\n", seconds[0], n / 2, seconds[1], n);
}

static void lead_ends_at_the_compare_end_row_when_both_finish()
{
	// Both paths reach a level changer, b at a place of its own (it touches the changer 1 m before
	// the point of a's contact): the last lead value is the end row of Compare over the finishes.
	CPath a, b;
	for (int i = 0; i < 601; ++i) {
		SSample s = Sample(i, 6.f * kTick * i, 6.f);
		if (i >= 500) s.notices = kNoticeLevelChanger;
		a.Push(s);
		SSample t = Sample(i, 6.3f * kTick * i, 6.3f);
		if (6.3f * kTick * i >= 29.f) t.notices = kNoticeLevelChanger;
		b.Push(t);
	}
	SSummary sa, sb;
	ComputeSummary(a, kTick, sa);
	ComputeSummary(b, kTick, sb);
	CHECK(sa.finish_tick == 500 && sb.finish_tick > 0);
	std::vector<SCompareRow> rows;
	Compare(std::vector<SSplitTime>(), std::vector<SSplitTime>(), sa.finish_seconds, sb.finish_seconds, rows);
	std::vector<float> lead;
	LeadCurve(a, b, kTick, lead);
	CHECK(lead.size() == a.Size() && rows.size() == 1);
	if (lead.empty() || rows.empty()) return;
	CHECK(close_to(lead.back(), -rows[0].delta, 1e-4f));
	CHECK(close_to(lead[500], -rows[0].delta, 1e-4f));
	if (!close_to(lead.back(), -rows[0].delta, 1e-4f)) printf("  last lead %.4f, end delta %.4f\n", lead.back(), rows[0].delta);
}

static void reference_ratio()
{
	std::vector<SVec> ref;
	ref.push_back(V(0, 0, 1)); ref.push_back(V(0, 0, 2)); ref.push_back(V(0, 0, 4));
	const float reference = ReferenceLength(ref);
	CHECK(close_to(reference, 3.f));
	CHECK(close_to(ReferenceLength(std::vector<SVec>()), 0.f));
	CPath path = Straight(101, 6.f);
	float len = 0;
	CHECK(PathLengthBetween(path, V(0, 0, 1), V(0, 0, 4), len));
	CHECK(close_to(len, 3.f, 0.07f));
	CHECK(close_to(len / reference, 1.f, 0.03f));
	CHECK(!PathLengthBetween(path, V(0, 0, 4), V(0, 0, 1), len));
	CHECK(!PathLengthBetween(CPath(), V(0, 0, 1), V(0, 0, 4), len));
}

// ---------------------------------------------------------------------------------------------
// Fix round 2: the lead as a job that stops and continues
// ---------------------------------------------------------------------------------------------
// LeadCurve as it was before the job (commit 924a87d6), kept here as the reference the job must
// equal bit for bit.
static void ReferenceLeadCurve(const CPath& a, const CPath& b, float tick_seconds, std::vector<float>& out_lead_seconds)
{
	out_lead_seconds.clear();
	const float nan = std::numeric_limits<float>::quiet_NaN();
	const size_t na = a.Size(), nb = b.Size();
	if (!na) return;

	// Progress of a: its own arc length per sample. The segments of a that have a length.
	std::vector<double> progress_a(na, 0.0);
	std::vector<size_t> segments;              // index of the segment's first sample
	for (size_t i = 1; i < na; ++i) {
		const double step = tased::stats_detail::Step3(a.At(i - 1), a.At(i));
		progress_a[i] = progress_a[i - 1] + step;
		if (step > 0) segments.push_back(i - 1);
	}

	// Progress of b: the arc length on a of the point of a nearest to each sample of b, searched
	// forward from the previous sample's segment, never decreasing. The window is the fast path;
	// when its best point is farther than far_distance while b moves, all of a's route ahead is
	// searched through a grid of a's segments (x and z cells), built once.
	const double window_length = 25.0;
	const size_t window_segments = 512;
	const double far_distance = 3.0;
	const double cell = far_distance;
	struct SNearest {
		static void Point(const CPath& a, const std::vector<double>& progress_a, size_t i, const SSample& s, double& out_distance, double& out_progress)
		{
			const SSample& p = a.At(i);
			const SSample& q = a.At(i + 1);
			const double e[3] = { (double)q.pos[0] - p.pos[0], (double)q.pos[1] - p.pos[1], (double)q.pos[2] - p.pos[2] };
			const double d[3] = { (double)s.pos[0] - p.pos[0], (double)s.pos[1] - p.pos[1], (double)s.pos[2] - p.pos[2] };
			const double ee = e[0] * e[0] + e[1] * e[1] + e[2] * e[2];
			double t = (d[0] * e[0] + d[1] * e[1] + d[2] * e[2]) / ee;
			if (t < 0) t = 0;
			if (t > 1) t = 1;
			const double r[3] = { d[0] - t * e[0], d[1] - t * e[1], d[2] - t * e[2] };
			out_distance = r[0] * r[0] + r[1] * r[1] + r[2] * r[2];
			out_progress = progress_a[i] + t * (progress_a[i + 1] - progress_a[i]);
		}
	};

	// The grid: each segment in every cell its x-z bounding box touches, in segment order. Built
	// on the first far query only.
	std::map<std::pair<long long, long long>, std::vector<size_t> > grid;
	bool grid_built = false;

	std::vector<double> progress_b(nb, 0.0);
	size_t from = 0;                           // index into segments
	double previous = 0;
	const SSample* moved_from = 0;             // the last finite sample of b
	for (size_t j = 0; j < nb; ++j) {
		const SSample& s = b.At(j);
		double best_progress = previous, best_distance = 1e300;
		size_t best_segment = from;
		if (tased::stats_detail::Finite(s)) {
			for (size_t w = from; w < segments.size() && w - from < window_segments; ++w) {
				const size_t i = segments[w];
				if (w > from && progress_a[i] - progress_a[segments[from]] > window_length) break;
				double distance, progress;
				SNearest::Point(a, progress_a, i, s, distance, progress);
				if (distance < best_distance) {
					best_distance = distance;
					best_segment = w;
					best_progress = progress;
				}
			}
			const bool moving = moved_from && tased::stats_detail::Step3(*moved_from, s) > 0;
			if (best_distance > far_distance * far_distance && moving && from + 1 < segments.size()) {
				if (!grid_built) {
					grid_built = true;
					for (size_t w = 0; w < segments.size(); ++w) {
						const SSample& p = a.At(segments[w]);
						const SSample& q = a.At(segments[w] + 1);
						if (!tased::stats_detail::Finite(p) || !tased::stats_detail::Finite(q)) continue;
						if (progress_a[segments[w] + 1] - progress_a[segments[w]] > 50.0) continue;     // a teleport, not a route to rejoin
						const double lx = p.pos[0] < q.pos[0] ? p.pos[0] : q.pos[0], hx = p.pos[0] < q.pos[0] ? q.pos[0] : p.pos[0];
						const double lz = p.pos[2] < q.pos[2] ? p.pos[2] : q.pos[2], hz = p.pos[2] < q.pos[2] ? q.pos[2] : p.pos[2];
						const long long x0 = (long long)floor(lx / cell), x1 = (long long)floor(hx / cell);
						const long long z0 = (long long)floor(lz / cell), z1 = (long long)floor(hz / cell);
						for (long long x = x0; x <= x1; ++x)
							for (long long z = z0; z <= z1; ++z) grid[std::make_pair(x, z)].push_back(w);
					}
				}
				// The cells within far_distance of s: a segment nearer than that touches one of them.
				double far_best = far_distance * far_distance;
				size_t far_segment = segments.size();
				double far_progress = 0;
				const long long cx0 = (long long)floor((s.pos[0] - far_distance) / cell), cx1 = (long long)floor((s.pos[0] + far_distance) / cell);
				const long long cz0 = (long long)floor((s.pos[2] - far_distance) / cell), cz1 = (long long)floor((s.pos[2] + far_distance) / cell);
				for (long long x = cx0; x <= cx1; ++x) {
					for (long long z = cz0; z <= cz1; ++z) {
						std::map<std::pair<long long, long long>, std::vector<size_t> >::const_iterator c = grid.find(std::make_pair(x, z));
						if (c == grid.end()) continue;
						const std::vector<size_t>& list = c->second;
						for (std::vector<size_t>::const_iterator w = std::upper_bound(list.begin(), list.end(), from); w != list.end(); ++w) {
							double distance, progress;
							SNearest::Point(a, progress_a, segments[*w], s, distance, progress);
							if (distance < far_best || (distance == far_best && *w < far_segment)) {
								far_best = distance;
								far_segment = *w;
								far_progress = progress;
							}
						}
					}
				}
				if (far_segment < segments.size() && far_best < best_distance) {
					best_distance = far_best;
					best_segment = far_segment;
					best_progress = far_progress;
				}
			}
			moved_from = &s;
		}
		if (best_progress < previous) best_progress = previous;
		progress_b[j] = best_progress;
		previous = best_progress;
		from = best_segment;
	}

	// Both paths finish (their first level-changer notice): b's progress is clamped so that b reaches
	// a's progress at a's finish exactly on b's finish tick, never before; from a's finish on the lead
	// keeps its value there, which is then the end row of Compare over the two finish times.
	int finish_a = -1, finish_b = -1;
	for (size_t i = 0; i < na && finish_a < 0; ++i) if (a.At(i).notices & kNoticeLevelChanger) finish_a = (int)i;
	for (size_t j = 0; j < nb && finish_b < 0; ++j) if (b.At(j).notices & kNoticeLevelChanger) finish_b = (int)j;
	const bool both_finish = finish_a >= 0 && finish_b >= 0;
	if (both_finish) {
		const double end = progress_a[(size_t)finish_a];
		const double below = end - 2e-4;             // below FirstTimeAt's tolerance
		for (size_t j = 0; j < nb; ++j) {
			if ((int)j < finish_b) { if (progress_b[j] > below) progress_b[j] = below; }
			else if ((int)j == finish_b) progress_b[j] = end;
			else if (progress_b[j] < end) progress_b[j] = end;
		}
	}

	size_t ka = 0, kb = 0;
	float last_valid = nan;
	for (size_t i = 0; i < na; ++i) {
		if (both_finish && (int)i > finish_a) { out_lead_seconds.push_back(out_lead_seconds[(size_t)finish_a]); continue; }
		double ta = 0, tb = 0;
		tased::stats_detail::FirstTimeAt(progress_a, progress_a[i], ka, ta);
		if (!tased::stats_detail::FirstTimeAt(progress_b, progress_a[i], kb, tb)) { out_lead_seconds.push_back(last_valid); continue; }
		last_valid = (float)((tb - ta) * tick_seconds);
		out_lead_seconds.push_back(last_valid);
	}
}

static bool SameBits(const std::vector<float>& x, const std::vector<float>& y)
{
	if (x.size() != y.size()) return false;
	return x.empty() || memcmp(&x[0], &y[0], x.size() * sizeof(float)) == 0;
}

// The routes of the lead tests: a faster straight run, a path against itself with standstills, an
// L with a cut corner, a long detour cut at a run and at a walk, a hairpin with legs 1.5 m apart,
// b off the line, b ending early, both finishing.
static void LeadRoutes(std::vector<CPath>& as, std::vector<CPath>& bs)
{
	as.push_back(Straight(101, 6.3f)); bs.push_back(Straight(101, 6.f));
	{
		CPath path;
		float z = 0;
		for (int i = 0; i < 500; ++i) {
			const bool moving = (i >= 100 && i < 200) || i >= 400;
			if (moving) z += 0.06f;
			path.Push(Sample(i, z, moving ? 6.f : 0.f));
		}
		as.push_back(path); bs.push_back(path);
	}
	{
		std::vector<SVec> la, lb;
		la.push_back(V(0, 0, 0)); la.push_back(V(0, 0, 30)); la.push_back(V(30, 0, 30));
		lb.push_back(V(0, 0, 0)); lb.push_back(V(0, 0, 20)); lb.push_back(V(10, 0, 30)); lb.push_back(V(30, 0, 30));
		as.push_back(AlongPolyline(la, 6.0)); bs.push_back(AlongPolyline(lb, 6.0));
		as.push_back(AlongPolyline(lb, 6.0)); bs.push_back(AlongPolyline(la, 6.0));
	}
	const double speeds[] = { 6.0, 1.5 };
	for (int k = 0; k < 2; ++k) {
		std::vector<SVec> la, lb;
		la.push_back(V(0, 0, 0)); la.push_back(V(0, 0, 20)); la.push_back(V(-30, 0, 20)); la.push_back(V(-30, 0, 30));
		la.push_back(V(0, 0, 30)); la.push_back(V(0, 0, 50));
		lb.push_back(V(0, 0, 0)); lb.push_back(V(0, 0, 50));
		as.push_back(AlongPolyline(la, speeds[k])); bs.push_back(AlongPolyline(lb, speeds[k]));
	}
	{
		std::vector<SVec> la, lb;
		la.push_back(V(0, 0, 0)); la.push_back(V(0, 0, 40)); la.push_back(V(1.5f, 0, 40)); la.push_back(V(1.5f, 0, 0));
		lb.push_back(V(0, 0, 0)); lb.push_back(V(0, 0, 38)); lb.push_back(V(1.5f, 0, 38)); lb.push_back(V(1.5f, 0, 0));
		as.push_back(AlongPolyline(la, 6.0)); bs.push_back(AlongPolyline(lb, 6.3));
	}
	{
		CPath a, b;
		for (int i = 0; i < 3000; ++i) { a.Push(SampleAt(i, 0.0, 6.0 * kTick * i)); b.Push(SampleAt(i, 3.5, 6.0 * kTick * i)); }
		as.push_back(a); bs.push_back(b);
	}
	as.push_back(Straight(601, 6.f)); bs.push_back(Straight(593, 6.f));
	{
		CPath a, b;
		for (int i = 0; i < 601; ++i) {
			SSample s = Sample(i, 6.f * kTick * i, 6.f);
			if (i >= 500) s.notices = kNoticeLevelChanger;
			a.Push(s);
			SSample t = Sample(i, 6.3f * kTick * i, 6.3f);
			if (6.3f * kTick * i >= 29.f) t.notices = kNoticeLevelChanger;
			b.Push(t);
		}
		as.push_back(a); bs.push_back(b);
	}
}

// The most units one sample of the job can take now: a sample of a and its cell entries (a segment
// of at most 50 m touches at most 18 by 18 cells), or a sample of b with its window and the boxes of
// its groups, its 3 by 3 cells, their grid entries and a box for each.
static size_t ItemBound(const SLeadJob& job)
{
	size_t longest = 0;
	for (std::map<std::pair<long long, long long>, SLeadCell>::const_iterator c = job.grid.begin(); c != job.grid.end(); ++c)
		if (c->second.segments.size() > longest) longest = c->second.segments.size();
	const size_t a_item = 1 + 18 * 18 * stats_detail::kLeadCellUnits, b_item = 1 + stats_detail::kLeadWindowSegments + stats_detail::kLeadWindowSegments / stats_detail::kLeadGroupSegments + 1 + 9 * stats_detail::kLeadCellUnits + 2 * 9 * longest;
	return a_item > b_item ? a_item : b_item;
}

static void lead_job_in_slices_equals_lead_curve()
{
	std::vector<CPath> as, bs;
	LeadRoutes(as, bs);
	const size_t slices[4] = { 1, 7, 1000, (size_t)-1 };
	for (size_t r = 0; r < as.size(); ++r) {
		std::vector<float> reference, lead;
		ReferenceLeadCurve(as[r], bs[r], kTick, reference);
		LeadCurve(as[r], bs[r], kTick, lead);
		CHECK(SameBits(lead, reference));
		if (!SameBits(lead, reference)) printf("  route %d: LeadCurve differs from the reference\n", (int)r);
		for (int k = 0; k < 4; ++k) {
			SLeadJob job;
			job.Start(as[r], bs[r], kTick);
			size_t steps = 0, previous = 0;
			bool over = false;
			while (!job.Step(slices[k]) && steps < 10000000) {
				++steps;
				if (job.Visited() - previous > slices[k] - 1 + ItemBound(job)) over = true;      // a Step never splits a sample
				previous = job.Visited();
			}
			CHECK(!over);
			CHECK(job.Complete());
			CHECK(SameBits(job.Values(), reference));
			if (!SameBits(job.Values(), reference)) printf("  route %d in slices of %u: differs\n", (int)r, (unsigned)slices[k]);
		}
	}
}

// The cells of the grid that a sample of b searched are listed with that sample, and no cell names a
// sample that the job no longer has: a cut resets exactly the listed cells.
static bool SearchersListed(const SLeadJob& job)
{
	for (std::map<std::pair<long long, long long>, SLeadCell>::const_iterator c = job.grid.begin(); c != job.grid.end(); ++c)
	{
		const size_t k = c->second.searcher;
		if (k == (size_t)-1) continue;
		if (k >= job.progress_b.size() || k >= job.searched_b.size()) return false;
		if (std::find(job.searched_b[k].begin(), job.searched_b[k].end(), c->first) == job.searched_b[k].end()) return false;
	}
	return job.searched_b.size() <= job.progress_b.size();
}

static void lead_job_of_a_growing_path_equals_one_start()
{
	std::vector<CPath> as, bs;
	LeadRoutes(as, bs);
	for (size_t r = 0; r < as.size(); ++r)
		for (int budget = 0; budget < 2; ++budget) {
			std::vector<float> reference;
			ReferenceLeadCurve(as[r], bs[r], kTick, reference);
			const size_t n = as[r].Size();
			const size_t cuts[6] = { n / 6, n / 3, n / 2 + 1, n * 2 / 3, n * 5 / 6, n };
			CPath grown;
			SLeadJob job;
			size_t pushed = 0;
			bool listed = true;
			for (int c = 0; c < 6; ++c) {
				while (pushed < cuts[c]) grown.Push(as[r].At(pushed++));
				if (c == 0) job.Start(grown, bs[r], kTick);
				else job.Append(grown);
				if (!SearchersListed(job)) listed = false;
				job.Step(c == 5 || budget == 1 ? (size_t)-1 : kLeadStepBudget);    // a frame's budget (or all) before the next append, done at the end
				if (!SearchersListed(job)) listed = false;
			}
			CHECK(listed);
			CHECK(job.Complete());
			CHECK(SameBits(job.Values(), reference));
			if (!SameBits(job.Values(), reference) || !listed) printf("  route %d grown in six appends, budget %d: differs\n", (int)r, budget);
			// The prefix found before an append is kept where a's new samples cannot change it.
			SLeadJob whole;
			whole.Start(as[r], bs[r], kTick);
			whole.Step((size_t)-1);
			CHECK(job.Visited() <= 6 * whole.Visited());
		}
}

// ---------------------------------------------------------------------------------------------
// Fix round 3
// ---------------------------------------------------------------------------------------------
// The path of the drawer's growth probe (the review's probe 1): 0.05 m a tick along x, a slow wave
// of 3 m in z; the comparison is that route 5 % faster, 3.5 m off it for its samples 1 000 to 3 000.
static CPath WaveRoute(size_t count)
{
	CPath path;
	for (size_t i = 0; i < count; ++i) {
		SSample s = Sample((int)i, 3.f * sinf((float)i * 0.001f), 0.f);
		s.pos[0] = 0.05f * (float)i; s.vel[0] = 5;
		path.Push(s);
	}
	return path;
}

static CPath OffLineComparison(const CPath& full, size_t count, size_t off_from, size_t off_to)
{
	CPath b;
	for (size_t i = 0; i < count; ++i) {
		const size_t at = (size_t)(i * 1.05) < full.Size() ? (size_t)(i * 1.05) : full.Size() - 1;
		SSample s = full.At(at);
		s.tick = i; s.steps = i; s.time_ms = (unsigned)(i * 10);
		if (i >= off_from && i < off_to) s.pos[2] += 3.5f;
		b.Push(s);
	}
	return b;
}

// A path growing from 4 000 to 39 700 samples by 300 a frame, one Step of kLeadStepBudget a frame,
// against a comparison 3.5 m off the line early on: every append keeps at least the samples of b
// whose window lies before a's old end (and the lead values that use only them); the final values
// equal LeadCurve.
static void lead_job_keeps_the_lead_of_an_off_line_comparison()
{
	const CPath full = WaveRoute(60000);
	const CPath b = OffLineComparison(full, 57000, 1000, 3000);
	CPath grown;
	std::vector<double> arc(1, 0.0);
	size_t pushed = 0;
	SLeadJob job;
	int complete = 0, short_b = 0, short_lead = 0;
	size_t least_kept = (size_t)-1;
	for (int frame = 0; frame < 120; ++frame) {
		const size_t old_n = grown.Size();
		while (pushed < (frame == 0 ? (size_t)4000 : old_n + 300)) {
			grown.Push(full.At(pushed));
			if (pushed) arc.push_back(arc.back() + stats_detail::Step3(full.At(pushed - 1), full.At(pushed)));
			++pushed;
		}
		if (frame == 0) job.Start(grown, b, kTick);
		else {
			// The samples of b whose window cannot have reached a's old end: their progress is more than
			// the window's 25 m before the start of a's last old segment.
			const double limit = arc[old_n - 2] - 25.0 - 1e-3;
			size_t bound_b = 0;
			while (bound_b < job.progress_b.size() && job.progress_b[bound_b] < limit) ++bound_b;
			const size_t bound_lead = (size_t)(std::lower_bound(job.cursor_b.begin(), job.cursor_b.end(), bound_b) - job.cursor_b.begin());
			job.Append(grown);
			if (job.progress_b.size() < bound_b) ++short_b;
			if (job.lead.size() < bound_lead) ++short_lead;
			if (job.progress_b.size() < least_kept) least_kept = job.progress_b.size();
		}
		if (job.Step(kLeadStepBudget)) ++complete;
	}
	CHECK(short_b == 0);
	CHECK(short_lead == 0);
	printf("  appends that kept fewer b samples than the bound: %d, fewer lead values: %d; least b kept %u; complete in %d of 120 frames\n",
		short_b, short_lead, (unsigned)least_kept, complete);
	job.Step((size_t)-1);
	std::vector<float> want;
	LeadCurve(grown, b, kTick, want);
	CHECK(job.Complete());
	CHECK(SameBits(job.Values(), want));
}

// The review's probe 2: an append that must change a sample of b near a's old end while a prefix is
// kept. Straight: b runs past a's old end (its progress grows with a). Detour: a's way back runs
// past where b went straight on, the grid finds it.
static void AppendCase(const CPath& a, const CPath& b, const size_t* cuts, const size_t* steps, int n, size_t watch, double moves_at_least)
{
	std::vector<float> want, reference;
	LeadCurve(a, b, kTick, want);
	ReferenceLeadCurve(a, b, kTick, reference);
	CPath grown;
	SLeadJob job;
	size_t pushed = 0;
	double before = -1;
	for (int c = 0; c < n; ++c) {
		while (pushed < cuts[c] && pushed < a.Size()) grown.Push(a.At(pushed++));
		if (c == 0) job.Start(grown, b, kTick);
		else {
			const size_t placed = job.progress_b.size();
			if (before < 0 && watch < placed) before = job.progress_b[watch];
			job.Append(grown);
			if (placed > watch) CHECK(job.progress_b.size() >= 300);              // a prefix is kept
			printf("  a grown to %u: b kept %u of %u placed\n", (unsigned)grown.Size(), (unsigned)job.progress_b.size(), (unsigned)placed);
		}
		job.Step(steps[c]);
	}
	if (!job.Complete()) job.Step((size_t)-1);
	if (steps[0] == (size_t)-1) CHECK(before >= 0);           // done before the first append
	if (before >= 0) CHECK(watch < job.progress_b.size() && job.progress_b[watch] >= before + moves_at_least);
	CHECK(SameBits(job.Values(), want));
	CHECK(SameBits(job.Values(), reference));
}

static void lead_job_append_moves_samples_near_the_old_end()
{
	{
		const CPath a = Straight(1667, 6.f), b = Straight(1600, 6.3f);
		const size_t cuts[2] = { 834, 1667 }, steps[2] = { (size_t)-1, (size_t)-1 };
		AppendCase(a, b, cuts, steps, 2, 800, 0.3);
		const size_t cuts3[3] = { 834, 1250, 1667 }, steps3[3] = { 25000, 10000, (size_t)-1 };        // units: partly done before each append
		AppendCase(a, b, cuts3, steps3, 3, 800, 0.3);
	}
	{
		std::vector<SVec> la, lb;
		la.push_back(V(0, 0, 0)); la.push_back(V(0, 0, 20)); la.push_back(V(-30, 0, 20)); la.push_back(V(-30, 0, 30));
		la.push_back(V(0, 0, 30)); la.push_back(V(0, 0, 50));
		lb.push_back(V(0, 0, 0)); lb.push_back(V(0, 0, 50));
		const CPath a = AlongPolyline(la, 6.0), b = AlongPolyline(lb, 6.0);
		const size_t cuts[2] = { 1167, 100000 }, steps[2] = { (size_t)-1, (size_t)-1 };
		AppendCase(a, b, cuts, steps, 2, 466, 60.0);
		const size_t cuts3[3] = { 1167, 1500, 100000 }, steps3[3] = { 30000, 5000, (size_t)-1 };
		AppendCase(a, b, cuts3, steps3, 3, 466, 60.0);
	}
}

// A unit of lead work is a sample, a window segment, group box or grid entry tested, or a cell
// looked up: on a straight run of 0.06 m ticks every sample of b tests at least the group of
// segments it is near and the boxes of the other groups of its window of about 400 segments; b 3.5 m
// off the line also looks up 9 cells (8 units each) and tests their entries.
static void lead_units_count_the_search()
{
	const CPath a = Straight(1667, 6.f), b = Straight(1600, 6.3f);
	SLeadJob job;
	job.Start(a, b, kTick);
	job.Step((size_t)-1);
	CHECK(job.Visited() >= 20 * b.Size());
	printf("  units of the whole job: %u for %u + %u samples\n", (unsigned)job.Visited(), (unsigned)a.Size(), (unsigned)b.Size());
	CPath off;
	for (int i = 0; i < 1600; ++i) off.Push(SampleAt(i, 3.5, 6.3 * kTick * i));
	SLeadJob far_job;
	far_job.Start(a, off, kTick);
	far_job.Step((size_t)-1);
	CHECK(far_job.Visited() >= job.Visited() + 9 * stats_detail::kLeadCellUnits * (off.Size() / 2));
	printf("  b 3.5 m off the line: %u units\n", (unsigned)far_job.Visited());
}

static std::string TempFile(const char* name)
{
	return std::string("intermediate/tas_tests_tmp/") + name;
}

static bool SamePath(const CPath& a, const CPath& b)
{
	std::string field;
	return a.Size() == b.Size() && CPath::FirstDifference(a, b, a.Size(), field) < 0;
}

static std::vector<unsigned char> ReadAll(const std::string& file)
{
	std::vector<unsigned char> bytes;
	FILE* f = fopen(file.c_str(), "rb");
	if (!f) return bytes;
	unsigned char buffer[4096];
	size_t n;
	while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0) bytes.insert(bytes.end(), buffer, buffer + n);
	fclose(f);
	return bytes;
}

static void WriteAll(const std::string& file, const unsigned char* bytes, size_t count)
{
	FILE* f = fopen(file.c_str(), "wb");
	if (!f) return;
	if (count) fwrite(bytes, 1, count, f);
	fclose(f);
}

static const size_t kUsedSampleBytes = offsetof(SSample, bag) + sizeof(unsigned);	// the last named field of SSample (plan 2026-12-03-tas-loot-live-vs-true, E1)

static void path_cache_roundtrip()
{
	CPath path = WithJump(90);
	const std::string file = TempFile("roundtrip.path");
	CHECK(WritePathCache(file, 0xABCD1234u, 0x55u, kTick, path));
	SPathCacheHeader header;
	memset(&header, 0, sizeof(header));
	CPath back;
	CHECK(ReadPathCache(file, header, back));
	CHECK(header.script_hash == 0xABCD1234u);
	CHECK(header.start_hash == 0x55u);
	CHECK(header.tick_seconds == kTick);
	CHECK(header.sample_count == path.Size());
	CHECK(header.sample_size == sizeof(SSample) && header.sample_fields == (unsigned)kSampleFields);
	CHECK(SamePath(path, back));
	CHECK(back.Size() > 50 && back.At(50).pos[1] == path.At(50).pos[1]);

	// Every field survives, also those FirstDifference does not look at.
	CPath full;
	for (int i = 0; i < 3; ++i) {
		SSample s = Sample(i, 1.f + i, 2.f);
		s.body[0] = 3.f; s.body[1] = 4.f; s.body[2] = 5.f; s.health = 0.5f; s.power = 0.25f;
		s.contact = 7; s.notices = 9; s.flags = 1; s.cell_begin = 11; s.cell_end = 13; s.wait_kind = -2; s.item = tasg::opTriggerUse;
		full.Push(s);
	}
	CHECK(WritePathCache(file, 1, 2, kTick, full));
	CHECK(ReadPathCache(file, header, back));
	CHECK(back.Size() == 3);
	for (size_t i = 0; i < back.Size() && i < 3; ++i) CHECK(memcmp(&back.At(i), &full.At(i), kUsedSampleBytes) == 0);

	CHECK(ScriptHash("") == 2166136261u);
	CHECK(ScriptHash("a") == 0xE40C292Cu);
	CHECK(ScriptHash("+forward\nwaitMS(100)") != ScriptHash("+forward\nwaitMS(101)"));
	CHECK(!WritePathCache("intermediate/tas_tests_tmp/no_such_folder/x.path", 1, 2, kTick, path));
}

// E-M16: the header alone gives a cache's length; E-M22: a cache with a sample no path can hold is
// refused whole.
static void path_cache_header_and_impossible_samples()
{
	const CPath path = WithJump(90);
	const std::string file = TempFile("plausible.path");
	CHECK(WritePathCache(file, 1, 2, kTick, path));
	SPathCacheHeader header;
	memset(&header, 0, sizeof(header));
	CHECK(ReadPathCacheHeader(file, header) && header.sample_count == path.Size() && header.script_hash == 1);
	CHECK(!ReadPathCacheHeader(TempFile("missing.path"), header));
	const unsigned nan_bits = 0x7FC00000u;
	float nan;
	memcpy(&nan, &nan_bits, sizeof(nan));
	for (int kind = 0; kind < 3; ++kind) {
		CPath bad;
		for (size_t i = 0; i < path.Size(); ++i) {
			SSample s = path.At(i);
			if (i == 7 && kind == 0) s.pos[1] = nan;
			if (i == 7 && kind == 1) { s.cell_begin = 5; s.cell_end = 3; }
			if (i == 7 && kind == 2) s.health = -nan;
			bad.Push(s);
		}
		CHECK(WritePathCache(file, 1, 2, kTick, bad));
		CHECK(ReadPathCacheHeader(file, header));          // the header and the length are right
		CPath out;
		CHECK(!ReadPathCache(file, header, out) && out.Size() == 0);
	}
}

static void path_cache_is_the_same_for_the_same_path()
{
	// Two copies of a path whose records differ only in their padding bytes write equal files.
	CPath p1, p2;
	for (int i = 0; i < 4; ++i) {
		SSample s1, s2;
		memset(&s1, 0xAA, sizeof(s1)); memset(&s2, 0x55, sizeof(s2));
		const SSample v = Sample(i, 0.1f * i, 1.f);
		memcpy(&s1, &v, kUsedSampleBytes); memcpy(&s2, &v, kUsedSampleBytes);
		p1.Push(s1); p2.Push(s2);
	}
	CHECK(WritePathCache(TempFile("same1.path"), 1, 2, kTick, p1));
	CHECK(WritePathCache(TempFile("same2.path"), 1, 2, kTick, p2));
	CHECK(ReadAll(TempFile("same1.path")) == ReadAll(TempFile("same2.path")));
}

static void path_cache_rejects_truncated_file()
{
	CPath path = WithJump(90);
	const std::string file = TempFile("truncated.path");
	CHECK(WritePathCache(file, 1, 2, kTick, path));
	const std::vector<unsigned char> whole = ReadAll(file);
	CHECK(whole.size() > 100);
	if (whole.size() <= 100) return;
	SPathCacheHeader header;
	CPath out;

	CHECK(!ReadPathCache(TempFile("missing.path"), header, out));
	const size_t cuts[] = { 0, 3, 20, whole.size() / 2, whole.size() - 1 };
	for (size_t k = 0; k < sizeof(cuts) / sizeof(cuts[0]); ++k) {
		WriteAll(file, &whole[0], cuts[k]);
		out.Clear();
		CHECK(!ReadPathCache(file, header, out));
		CHECK(out.Size() == 0);
	}

	// A foreign file: the magic, then the version, differ.
	std::vector<unsigned char> bad = whole;
	bad[0] ^= 0xFF;
	WriteAll(file, &bad[0], bad.size());
	CHECK(!ReadPathCache(file, header, out));
	bad = whole;
	bad[8] ^= 0x01;                      // first byte of the version, right after the 8 byte magic
	WriteAll(file, &bad[0], bad.size());
	CHECK(!ReadPathCache(file, header, out));

	// A header that promises more samples than the file holds.
	bad = whole;
	unsigned huge = 0xFFFFFFF0u;
	memcpy(&bad[8 + 4 * sizeof(unsigned)], &huge, sizeof(huge));
	WriteAll(file, &bad[0], bad.size());
	CHECK(!ReadPathCache(file, header, out));

	// Bytes behind the last sample.
	bad = whole;
	bad.push_back(0);
	WriteAll(file, &bad[0], bad.size());
	CHECK(!ReadPathCache(file, header, out));

	WriteAll(file, &whole[0], whole.size());
	CHECK(ReadPathCache(file, header, out));
}

static void path_cache_rejects_other_record_size()
{
	CPath path = WithJump(20);
	const std::string file = TempFile("layout.path");
	CHECK(WritePathCache(file, 1, 2, kTick, path));
	const std::vector<unsigned char> whole = ReadAll(file);
	const size_t head = 8 + sizeof(SPathCacheHeader);
	CHECK(whole.size() == head + path.Size() * sizeof(SSample));
	if (whole.size() != head + path.Size() * sizeof(SSample)) return;
	SPathCacheHeader header;
	CPath out;

	// Records 4 bytes longer than SSample, with a header that says so and a length that fits them.
	std::vector<unsigned char> bad(whole.begin(), whole.begin() + head);
	const unsigned size_other = (unsigned)sizeof(SSample) + 4;
	memcpy(&bad[8 + offsetof(SPathCacheHeader, sample_size)], &size_other, sizeof(size_other));
	for (size_t i = 0; i < path.Size(); ++i) {
		bad.insert(bad.end(), whole.begin() + head + i * sizeof(SSample), whole.begin() + head + (i + 1) * sizeof(SSample));
		for (int k = 0; k < 4; ++k) bad.push_back(0);
	}
	WriteAll(file, &bad[0], bad.size());
	CHECK(!ReadPathCache(file, header, out));
	CHECK(out.Size() == 0);

	// The same records with another field count.
	bad = whole;
	const unsigned fields = kSampleFields + 1;
	memcpy(&bad[8 + offsetof(SPathCacheHeader, sample_fields)], &fields, sizeof(fields));
	WriteAll(file, &bad[0], bad.size());
	CHECK(!ReadPathCache(file, header, out));
	CHECK(out.Size() == 0);
}

static bool Exists(const std::string& file)
{
	FILE* f = fopen(file.c_str(), "rb");
	if (f) fclose(f);
	return f != 0;
}

static void path_cache_replace_keeps_the_old_file()
{
	const std::string file = TempFile("replace.path");
	const CPath old_path = WithJump(20), new_path = WithJump(40);
	CHECK(WritePathCache(file, 1, 2, kTick, old_path));
	SPathCacheHeader header;
	CPath out;
	// The old cache held open: the replace fails, the old cache is still there, no temporary file.
	FILE* hold = fopen(file.c_str(), "rb");
	CHECK(hold != 0);
	CHECK(!WritePathCache(file, 3, 4, kTick, new_path));
	if (hold) fclose(hold);
	CHECK(ReadPathCache(file, header, out));
	CHECK(header.script_hash == 1 && SamePath(out, old_path));
	CHECK(!Exists(file + ".tmp"));
	CHECK(!Exists(file + ".old"));
	// Not held: the new cache replaces it.
	CHECK(WritePathCache(file, 3, 4, kTick, new_path));
	CHECK(ReadPathCache(file, header, out));
	CHECK(header.script_hash == 3 && SamePath(out, new_path));
	CHECK(!Exists(file + ".tmp"));
	CHECK(!Exists(file + ".old"));
}

static void path_cache_sees_the_used_bytes()
{
	// The header stores the offset just past SSample's last named field; another value is refused.
	CPath path = WithJump(20);
	const std::string file = TempFile("used.path");
	CHECK(WritePathCache(file, 1, 2, kTick, path));
	SPathCacheHeader header;
	CPath out;
	CHECK(ReadPathCache(file, header, out));
	CHECK(header.sample_used == kUsedSampleBytes);
	std::vector<unsigned char> bad = ReadAll(file);
	CHECK(bad.size() > 8 + sizeof(SPathCacheHeader));
	if (bad.size() <= 8 + sizeof(SPathCacheHeader)) return;
	const unsigned used = (unsigned)kUsedSampleBytes + 4;
	memcpy(&bad[8 + offsetof(SPathCacheHeader, sample_used)], &used, sizeof(used));
	WriteAll(file, &bad[0], bad.size());
	out.Clear();
	CHECK(!ReadPathCache(file, header, out));
	CHECK(out.Size() == 0);
}

// Task 22 (G1b-I5): ComputeSummaryTo is the summary of the path cut there (a jump of the whole path
// counted when it takes off before the cut), and the path cache stores the path's finish.
static void summary_to_a_tick_and_the_stored_finish()
{
	CPath path = WithJump(90);
	for (size_t cut = 1; cut <= path.Size() + 3; cut += 7) {
		CPath head;
		for (size_t i = 0; i < cut && i < path.Size(); ++i) head.Push(path.At(i));
		SSummary a, b;
		ComputeSummaryTo(path, cut, kTick, a);
		ComputeSummary(head, kTick, b);
		std::vector<SJumpStats> jumps; ComputeJumps(path, kTick, jumps);
		unsigned started = 0;
		for (size_t j = 0; j < jumps.size(); ++j) if (jumps[j].takeoff_tick < head.Size()) ++started;
		CHECK(a.ticks == b.ticks && a.seconds == b.seconds && a.path_length == b.path_length && a.average_speed == b.average_speed && a.top_speed == b.top_speed && a.air_seconds == b.air_seconds && a.jumps == started);
	}
	SSummary whole, to_end;
	ComputeSummary(path, kTick, whole);
	ComputeSummaryTo(path, path.Size(), kTick, to_end);
	CHECK(whole.path_length == to_end.path_length && whole.jumps == to_end.jumps && whole.jumps == 1);
	// The finish in the cache's header: stored, read back, -1 when there is none or it is no sample.
	const std::string file = TempFile("finish.path");
	SPathCacheHeader header;
	CPath back;
	CHECK(WritePathCache(file, 1, 2, kTick, path, 40) && ReadPathCache(file, header, back) && header.finish_tick == 40);
	CHECK(WritePathCache(file, 1, 2, kTick, path) && ReadPathCacheHeader(file, header) && header.finish_tick == -1);
	CHECK(WritePathCache(file, 1, 2, kTick, path, (int)path.Size()) && ReadPathCacheHeader(file, header) && header.finish_tick == -1);
	// A header whose finish is beyond its samples is refused.
	std::vector<unsigned char> bytes;
	{ FILE* f = fopen(file.c_str(), "rb"); if (f) { int ch; while ((ch = fgetc(f)) != EOF) bytes.push_back((unsigned char)ch); fclose(f); } }
	CHECK(bytes.size() > 8 + sizeof(SPathCacheHeader));
	const int beyond = (int)path.Size() + 5;
	memcpy(&bytes[8 + offsetof(SPathCacheHeader, finish_tick)], &beyond, sizeof(beyond));
	WriteAll(file, &bytes[0], bytes.size());
	CHECK(!ReadPathCacheHeader(file, header));
	remove(file.c_str());
}

// Only the current version is read: a cache of version 3 (the header without finish_tick, 32 bytes) or of
// version 4 (before the verdict notice bits), of version 5 (before the stall reason and the rejected mark rules) or of
// version 6 (before SSample::item and the paths that go on past a pulse), of version 7 (before the paths that go on past
// fire and zoom) or of version 8 (before the frozen-world physics prediction, design 2026-11-27-tas-physics-prediction,
// whose notice bit 23 and simulated objects change what a path holds) or of version 9 (before the dead bodies settle in
// the frozen world, design 2026-12-01-tas-corpse-ragdoll-prediction, notice bit 24) is refused, so its path is predicted again.
static void path_cache_refuses_older_versions()
{
	CPath path = WithJump(90);
	const std::string file = TempFile("version3.path");
	CHECK(WritePathCache(file, 7, 8, kTick, path, 40));
	std::vector<unsigned char> bytes = ReadAll(file);
	CHECK(bytes.size() > 8 + sizeof(SPathCacheHeader));
	if (bytes.size() <= 8 + sizeof(SPathCacheHeader)) return;
	const std::vector<unsigned char> current = bytes;
	SPathCacheHeader header;
	CPath back;
	CHECK(ReadPathCache(file, header, back) && header.version == 21 && header.finish_tick == 40);
	CHECK(kPathCacheVersion == 21);
	const unsigned nineteen = 19;  // before tas_grenade_stable (design 2026-12-09, S13)
	memcpy(&bytes[8 + offsetof(SPathCacheHeader, version)], &nineteen, sizeof(nineteen));
	WriteAll(file, &bytes[0], bytes.size());
	CHECK(!ReadPathCacheHeader(file, header));
	const unsigned eighteen = 18;  // before the frozen world predicted grenades (design 2026-12-08-tas-grenade-prediction, N16)
	memcpy(&bytes[8 + offsetof(SPathCacheHeader, version)], &eighteen, sizeof(eighteen));
	WriteAll(file, &bytes[0], bytes.size());
	CHECK(!ReadPathCacheHeader(file, header));
	const unsigned seventeen = 17;  // before a thrown bolt woke the predicted electras (design 2026-12-07-tas-electra-bolt, B6)
	memcpy(&bytes[8 + offsetof(SPathCacheHeader, version)], &seventeen, sizeof(seventeen));
	WriteAll(file, &bytes[0], bytes.size());
	CHECK(!ReadPathCacheHeader(file, header));
	const unsigned thirteen = 13;  // before the predicted reloads (design 2026-12-05-tas-reload-prediction, R7)
	memcpy(&bytes[8 + offsetof(SPathCacheHeader, version)], &thirteen, sizeof(thirteen));
	WriteAll(file, &bytes[0], bytes.size());
	CHECK(!ReadPathCacheHeader(file, header));
	const unsigned twelve = 12;     // before the predicted drops (design 2026-12-05-tas-drop-prediction, D7)
	memcpy(&bytes[8 + offsetof(SPathCacheHeader, version)], &twelve, sizeof(twelve));
	WriteAll(file, &bytes[0], bytes.size());
	CHECK(!ReadPathCacheHeader(file, header));
	const unsigned eleven = 11;     // before the switch-0 UI notices (plan 2026-12-03-tas-loot-live-vs-true, D)
	memcpy(&bytes[8 + offsetof(SPathCacheHeader, version)], &eleven, sizeof(eleven));
	WriteAll(file, &bytes[0], bytes.size());
	CHECK(!ReadPathCacheHeader(file, header));
	const unsigned ten = 10;
	memcpy(&bytes[8 + offsetof(SPathCacheHeader, version)], &ten, sizeof(ten));
	WriteAll(file, &bytes[0], bytes.size());
	CHECK(!ReadPathCacheHeader(file, header));
	const unsigned nine = 9;
	memcpy(&bytes[8 + offsetof(SPathCacheHeader, version)], &nine, sizeof(nine));
	WriteAll(file, &bytes[0], bytes.size());
	CHECK(!ReadPathCacheHeader(file, header));
	const unsigned eight = 8;
	memcpy(&bytes[8 + offsetof(SPathCacheHeader, version)], &eight, sizeof(eight));
	WriteAll(file, &bytes[0], bytes.size());
	CHECK(!ReadPathCacheHeader(file, header));
	const unsigned seven = 7;
	memcpy(&bytes[8 + offsetof(SPathCacheHeader, version)], &seven, sizeof(seven));
	WriteAll(file, &bytes[0], bytes.size());
	CHECK(!ReadPathCacheHeader(file, header));
	const unsigned six = 6;
	memcpy(&bytes[8 + offsetof(SPathCacheHeader, version)], &six, sizeof(six));
	WriteAll(file, &bytes[0], bytes.size());
	CHECK(!ReadPathCacheHeader(file, header));
	const unsigned five = 5;
	memcpy(&bytes[8 + offsetof(SPathCacheHeader, version)], &five, sizeof(five));
	WriteAll(file, &bytes[0], bytes.size());
	CHECK(!ReadPathCacheHeader(file, header));
	const unsigned four = 4;
	memcpy(&bytes[8 + offsetof(SPathCacheHeader, version)], &four, sizeof(four));
	WriteAll(file, &bytes[0], bytes.size());
	CHECK(!ReadPathCacheHeader(file, header));
	const unsigned three = 3;
	memcpy(&bytes[8 + offsetof(SPathCacheHeader, version)], &three, sizeof(three));
	bytes.erase(bytes.begin() + 8 + offsetof(SPathCacheHeader, finish_tick), bytes.begin() + 8 + sizeof(SPathCacheHeader));
	WriteAll(file, &bytes[0], bytes.size());
	CHECK(!ReadPathCacheHeader(file, header));
	WriteAll(file, &current[0], current.size());
	CHECK(ReadPathCache(file, header, back) && header.version == 21 && header.finish_tick == 40);
	remove(file.c_str());
}

int main()
{
	setvbuf(stdout, 0, _IONBF, 0);
	system("if not exist intermediate\\tas_tests_tmp mkdir intermediate\\tas_tests_tmp");
	run("path_cache_refuses_older_versions", path_cache_refuses_older_versions);
	run("summary_to_a_tick_and_the_stored_finish", summary_to_a_tick_and_the_stored_finish);
	run("summary_of_straight_run", summary_of_straight_run);
	run("finish_is_the_first_level_changer_contact", finish_is_the_first_level_changer_contact);
	run("finish_ignores_level_change_verdict_marks", finish_ignores_level_change_verdict_marks);
	run("jump_is_found_with_length_and_peak", jump_is_found_with_length_and_peak);
	run("strafed_means_the_bot_steered", strafed_means_the_bot_steered);
	run("short_hops_are_ignored", short_hops_are_ignored);
	run("node_stats_intervals", node_stats_intervals);
	run("split_crossing_is_interpolated", split_crossing_is_interpolated);
	run("splits_are_gates_not_planes", splits_are_gates_not_planes);
	run("compare_rows_and_end", compare_rows_and_end);
	run("compare_refuses_different_starts", compare_refuses_different_starts);
	run("lead_curve_of_faster_path_grows", lead_curve_of_faster_path_grows);
	run("lead_of_a_path_against_itself_is_zero", lead_of_a_path_against_itself_is_zero);
	run("long_path_sums_in_double", long_path_sums_in_double);
	run("lead_by_progress_agrees_with_compare_end", lead_by_progress_agrees_with_compare_end);
	run("lead_after_a_long_short_cut", lead_after_a_long_short_cut);
	run("lead_ends_with_the_last_valid_value", lead_ends_with_the_last_valid_value);
	run("lead_with_b_off_the_line_stays_linear", lead_with_b_off_the_line_stays_linear);
	run("lead_ends_at_the_compare_end_row_when_both_finish", lead_ends_at_the_compare_end_row_when_both_finish);
	run("lead_job_in_slices_equals_lead_curve", lead_job_in_slices_equals_lead_curve);
	run("lead_job_of_a_growing_path_equals_one_start", lead_job_of_a_growing_path_equals_one_start);
	run("lead_job_keeps_the_lead_of_an_off_line_comparison", lead_job_keeps_the_lead_of_an_off_line_comparison);
	run("lead_job_append_moves_samples_near_the_old_end", lead_job_append_moves_samples_near_the_old_end);
	run("lead_units_count_the_search", lead_units_count_the_search);
	run("path_cache_replace_keeps_the_old_file", path_cache_replace_keeps_the_old_file);
	run("path_cache_sees_the_used_bytes", path_cache_sees_the_used_bytes);
	run("reference_ratio", reference_ratio);
	run("path_cache_roundtrip", path_cache_roundtrip);
	run("path_cache_header_and_impossible_samples", path_cache_header_and_impossible_samples);
	run("path_cache_is_the_same_for_the_same_path", path_cache_is_the_same_for_the_same_path);
	run("path_cache_rejects_truncated_file", path_cache_rejects_truncated_file);
	run("path_cache_rejects_other_record_size", path_cache_rejects_other_record_size);
	if (g_fail)
	{
		printf("FAILED: %d checks\n", g_fail);
		return 1;
	}
	printf("all ok\n");
	return 0;
}
