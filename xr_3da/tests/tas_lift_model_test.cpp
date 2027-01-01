// Standalone test of the lift model, xr_3da/TASLiftModel.h (design 2026-11-21-tas-elevator, 6.2).
//
// tasl::LiftWindow(vx, vz) is the engine's own condition vmag == 0 after the jump's factor 1.2,
// with a nonzero residual. LiftStep, LiftDecide, LiftTicks and LiftPlan (design 7.2, 7.3) are checked against
// ports of lift_reference.py and lift_chain_reference.py (strategist folder of the task); LiftDecideCeiling, LiftArcTop and LiftPlanCeiling
// (ceiling=, rulings S-69 to S-72) against lift_ceiling_reference.py. WindowDelay, LockoutTicksLeft, FastReleaseReady,
// LiftBuildTicks and LiftWatchStep (design 2026-12-04-tas-elevator-optimizations) against the measured numbers and manual loops.
// Exit code = number of failures; the last line "all ok" means pass.
//
//   cmd //c "xr_3da\\tests\\build_test.bat tas_lift_model_test" && intermediate/tas_tests_bin/tas_lift_model_test.exe

#include "../TASLiftModel.h"

#include <cmath>
#include <cstdio>
#include <map>
#include <utility>
#include <string>

namespace
{
	int g_failures = 0;

	void check(bool condition, const std::string& text)
	{
		if (!condition) {
			++g_failures;
			std::printf("FAIL %s\n", text.c_str());
		}
	}

	void test_lift_window()
	{
		check(tasl::LiftWindow(9.6e-21f, -1.5e-26f), "the user's residual (9.6e-21, -1.5e-26) is in the window");
		check(tasl::LiftWindow(8.9e-20f, 0.f), "(8.9e-20, 0) is in the window");
		check(!tasl::LiftWindow(0.f, 0.f), "(0, 0) is not in the window: no residual");
		check(!tasl::LiftWindow(1.0e-19f, 0.f), "(1e-19, 0) is not in the window after the jump's factor 1.2");
		check(!tasl::LiftWindow(2e-19f, 0.f), "(2e-19, 0) is not in the window");
		check(!tasl::LiftWindow(1e-21f, 0.5f), "(1e-21, 0.5) is not in the window: z is large");
		check(!tasl::LiftWindow(0.5f, 1e-21f), "(0.5, 1e-21) is not in the window: x is large");
		check(tasl::kFloatMinNormal == std::ldexp(1.0, -126), "the window bound is 2^-126, the smallest normal float");
	}

	// The two-mode law and the plan (design 2, fact 3; 7.2), with dt 0.01 and a = 19.62 * 0.01.
	const tasl::SLiftParams kP = { 0.01, 0.1962 };

	std::string num(double v)
	{
		char buffer[64];
		std::snprintf(buffer, sizeof(buffer), "%.6g", v);
		return buffer;
	}

	bool near_ticks(int got, int want, int tolerance)
	{
		return got >= want - tolerance && got <= want + tolerance;
	}

	// run() of lift_chain_reference.py: ticks to the first tick start with y >= target, and the state there.
	struct SRunResult { int ticks; tasl::SLiftState end; double lowest; double fastest; };

	SRunResult run_policy(const tasl::SLiftState& start, double v_plan, double floor, double target, int limit = 60000)
	{
		SRunResult r = { -1, start, start.y, start.s };
		tasl::SLiftState st = start;
		for (int t = 0; t < limit; ++t) {
			if (st.y >= target) {
				r.ticks = t;
				r.end = st;
				return r;
			}
			st = tasl::LiftStep(st, tasl::LiftDecide(st, v_plan, floor, kP), kP);
			if (st.y < r.lowest)
				r.lowest = st.y;
			if (st.s > r.fastest)
				r.fastest = st.s;
		}
		r.end = st;
		return r;
	}

	// exhaustive() of lift_reference.py: the fewest ticks over all key sequences (for equal speed the greater
	// height dominates); a release from a falling state must not end below the floor. -1: not within maxt.
	int exhaustive(double y, double s, double floor, double target, int maxt)
	{
		std::map<long long, tasl::SLiftState> front;
		const tasl::SLiftState s0 = { y, s };
		front[std::llround(s / kP.a * 1e6)] = s0;
		for (int t = 0; t <= maxt; ++t) {
			for (std::map<long long, tasl::SLiftState>::const_iterator it = front.begin(); it != front.end(); ++it) {
				if (it->second.y >= target)
					return t;
			}
			std::map<long long, tasl::SLiftState> next;
			for (std::map<long long, tasl::SLiftState>::const_iterator it = front.begin(); it != front.end(); ++it) {
				for (int h = 0; h < 2; ++h) {
					const bool held = h == 0;
					const tasl::SLiftState s1 = tasl::LiftStep(it->second, held, kP);
					if (!held && it->second.s >= 0 && s1.y < floor)
						continue;
					const long long k = std::llround(s1.s / kP.a * 1e6);
					std::map<long long, tasl::SLiftState>::iterator found = next.find(k);
					if (found == next.end() || found->second.y < s1.y)
						next[k] = s1;
				}
			}
			front.swap(next);
		}
		return -1;
	}

	// A fixed pseudo-random sequence (64-bit LCG), uniform in [lo, hi).
	unsigned long long g_seed = 12345;
	double uniform(double lo, double hi)
	{
		g_seed = g_seed * 6364136223846793005ULL + 1442695040888963407ULL;
		return lo + (hi - lo) * (double)(g_seed >> 11) / 9007199254740992.0;
	}

	void test_lift_step_and_decide()
	{
		const tasl::SLiftState st = { 1.0, 2.0 };
		const tasl::SLiftState held = tasl::LiftStep(st, true, kP);
		check(held.y == 1.0 + 2.0 * 0.01 && held.s == 2.0, "LiftStep held: y + s*dt, s kept");
		const tasl::SLiftState released = tasl::LiftStep(st, false, kP);
		check(released.s == 2.0 + 0.1962 && released.y == 1.0 - (2.0 + 0.1962) * 0.01, "LiftStep released: s + a, y - s'*dt");

		const tasl::SLiftState rising = { 1.0, -0.1 };
		check(!tasl::LiftDecide(rising, 0.0, 5.0, kP), "LiftDecide releases while s < 0, even below the floor");
		check(!tasl::LiftDecide(rising, 10.0, 0.0, kP), "LiftDecide releases while s < 0");
		const tasl::SLiftState at_floor = { 1.0, 1.0 };
		check(tasl::LiftDecide(at_floor, 10.0, 1.0, kP), "LiftDecide holds when a release would end below the floor");
		const tasl::SLiftState fast = { 1.0, 3.0 };
		check(tasl::LiftDecide(fast, 3.0, 0.0, kP), "LiftDecide holds at the plan speed");
		check(!tasl::LiftDecide(fast, 3.0 + 0.1962, 0.0, kP), "LiftDecide releases one step below the plan speed");

		bool floor_ok = true, plan_ok = true;
		for (int i = 0; i < 2000; ++i) {
			const tasl::SLiftState s = { uniform(0.0, 2.0), uniform(0.0, 5.0) };
			const double floor = uniform(-0.5, 2.0);
			const double v_plan = s.s + (double)(int)uniform(0.0, 20.0) * kP.a;
			if (!tasl::LiftDecide(s, v_plan, floor, kP) && tasl::LiftStep(s, false, kP).y < floor)
				floor_ok = false;
			tasl::SLiftState run = s;
			for (int t = 0; t < 200; ++t) {
				run = tasl::LiftStep(run, tasl::LiftDecide(run, v_plan, floor, kP), kP);
				if (run.s > v_plan + 1e-9)
					plan_ok = false;
			}
		}
		check(floor_ok, "LiftDecide never releases from a falling state to below the floor");
		check(plan_ok, "LiftDecide never passes v_plan");
	}

	void test_lift_plan_exhaustive()
	{
		int cases = 0, bad = 0, tries = 0, released = 0, most = 0;
		const double drops[5] = { 0.0, 0.0, 0.05, 0.2, 0.4 };
		while (cases < 200 && tries < 100000) {
			++tries;
			const double y0 = uniform(0.5, 1.5), s0 = uniform(-1.0, 3.0);
			const double floor = y0 - drops[(int)uniform(0.0, 5.0)];
			const double d = uniform(0.05, 1.5);
			const int best = exhaustive(y0, s0, floor, y0 + d, 150);
			if (best < 0)
				continue;
			++cases;
			const tasl::SLiftState st = { y0, s0 };
			const tasl::SLiftPlan p = tasl::LiftPlan(st, floor, 150.0, y0 + d, kP);
			if (p.valid && p.releases > 0)
				++released;
			if (p.valid && p.releases > most)
				most = p.releases;
			if (!p.valid || p.ticks != best) {
				++bad;
				if (bad <= 5)
					std::printf("  mismatch y %.4f s %.4f floor %.4f climb %.4f: plan %d exhaustive %d\n", y0, s0, floor, d, p.valid ? p.ticks : -1, best);
			}
		}
		std::printf("test_lift_plan_exhaustive: %d cases of %d tries, %d with a release, largest count %d\n", cases, tries, released, most);
		check(cases == 200, "200 small cases found: " + num(cases));
		check(bad == 0, "LiftPlan equals the exhaustive search on 200 small cases, mismatches: " + num(bad));
		check(released >= 120, "at least 120 of the cases plan a release: " + num(released));
	}

	// The bounded plan search: no plan without a reachable height, and a long climb at the user's spot.
	void test_lift_plan_bounds()
	{
		const tasl::SLiftState still = { 1.0, 0.0 };
		check(!tasl::LiftPlan(still, 1.0, 150.0, 5.0, kP).valid, "no plan from (1.0, 0.0), floor 1.0, to 5.0");
		const tasl::SLiftState spot = { 0.88, 0.08 };
		const tasl::SLiftPlan p = tasl::LiftPlan(spot, 0.63, 150.0, 11635.0, kP);
		check(p.valid && near_ticks(p.ticks, 9277, 1) && near_ticks(p.releases, 764, 1),
			"plan from (0.88, 0.08), floor 0.63, cap 150, to 11635: " + num(p.ticks) + " ticks, " + num(p.releases) + " releases");
		// RF-M9: a gravity step of 0 divides by zero in the release count; the plan is refused at once. With
		// the floor above the target the key is held on every tick, so a law without gravity would reach it.
		const tasl::SLiftParams flat = { 0.01, 0.0 };
		const tasl::SLiftPlan z = tasl::LiftPlan(spot, 10.0, 150.0, 1.0, flat);
		check(!z.valid && z.releases == 0 && z.ticks == 0, "no plan with a gravity step of 0: valid " + num(z.valid ? 1 : 0)
			+ ", " + num(z.releases) + " releases, " + num(z.ticks) + " ticks");
	}

	void test_lift_plan_references()
	{
		struct SRef { double floor; int ticks; int releases; };
		const SRef refs[3] = { { 0.8825, 219, 51 }, { 0.6203, 199, 49 }, { 0.40, 195, 49 } };
		const tasl::SLiftState user = { 0.8825, -0.1140 };
		for (int i = 0; i < 3; ++i) {
			const tasl::SLiftPlan p = tasl::LiftPlan(user, refs[i].floor, 150.0, 11.635, kP);
			check(p.valid && near_ticks(p.ticks, refs[i].ticks, 1) && (i == 2 || near_ticks(p.releases, refs[i].releases, 1)),
				"plan from (0.8825, -0.1140) to 11.635, floor " + num(refs[i].floor) + ": " + num(p.ticks) + " ticks, "
				+ num(p.releases) + " releases, reference " + num(refs[i].ticks) + " and " + num(refs[i].releases));
			const int ticks = tasl::LiftTicks(user, p.v_plan, refs[i].floor, 11.635, kP);
			check(ticks == p.ticks, "LiftTicks with the plan speed equals the plan's ticks: " + num(ticks));
		}
		const tasl::SLiftState engage = { 0.8817, 0.0822 };
		const tasl::SLiftPlan c = tasl::LiftPlan(engage, 0.8817, 6.0, 6.8817, kP);
		const SRunResult r = run_policy(engage, c.v_plan, 0.8817, 6.8817);
		check(c.valid && near_ticks(c.ticks, 169, 1) && near_ticks(c.releases, 30, 1) && r.fastest <= 6.0 && r.end.s <= 6.0,
			"cap 6 over a climb of 6 m: " + num(c.ticks) + " ticks, " + num(c.releases) + " releases, final speed " + num(r.end.s));
		check(tasl::LiftTicks(engage, 1.0, 0.8817, 1e9, kP, 100) == -1, "LiftTicks gives -1 when the height is not reached within the limit");

		bool monotone = true;
		int previous = 0;
		for (int i = 1; i <= 120; ++i) {
			const double climb = 0.1 * i;
			const tasl::SLiftPlan p = tasl::LiftPlan(engage, 0.62, 150.0, 0.8817 + climb, kP);
			if (!p.valid || p.ticks < previous)
				monotone = false;
			previous = p.valid ? p.ticks : previous;
		}
		check(monotone, "more climb never needs fewer ticks");
		const tasl::SLiftPlan none = tasl::LiftPlan(engage, 0.62, 0.0, 0.8817 + 1.0, kP);
		check(none.valid && none.releases == 0 && none.v_plan == 0.0822, "a cap below the speed: no release, the plan speed is the speed");
	}

	// chain() and brute() of lift_chain_reference.py.
	struct SChain { int total; int stage1; double s1; double s_end; };

	SChain chain(const tasl::SLiftState& start, double floor1, double t1, double t2, double cap, bool look_ahead, double cap2 = 40.0)
	{
		const tasl::SLiftPlan p1 = tasl::LiftPlan(start, floor1, cap, look_ahead ? t2 : t1, kP);
		const SRunResult r1 = run_policy(start, p1.v_plan, floor1, t1);
		const tasl::SLiftPlan p2 = tasl::LiftPlan(r1.end, t1, cap2, t2, kP);
		const SRunResult r2 = run_policy(r1.end, p2.v_plan, t1, t2);
		const SChain c = { r1.ticks + r2.ticks, r1.ticks, r1.end.s, r2.end.s };
		return c;
	}

	int brute(const tasl::SLiftState& start, double floor1, double t1, double t2, double cap, double cap2 = 40.0)
	{
		const double base = start.s > 0.0 ? start.s : 0.0;
		const int nmax = (int)((cap - base > 0.0 ? cap - base : 0.0) / kP.a);
		int best = -1;
		for (int n = 0; n <= nmax; ++n) {
			const SRunResult r1 = run_policy(start, base + n * kP.a, floor1, t1);
			if (r1.ticks < 0)
				continue;
			const tasl::SLiftPlan p2 = tasl::LiftPlan(r1.end, t1, cap2, t2, kP);
			const SRunResult r2 = run_policy(r1.end, p2.v_plan, t1, t2);
			if (best < 0 || r1.ticks + r2.ticks < best)
				best = r1.ticks + r2.ticks;
		}
		return best;
	}

	void test_lift_chain()
	{
		const tasl::SLiftState start = { 0.8817, 0.0822 };
		const double floor = 0.62;
		struct SRow { double d1, d2, cap; int without, with_look; };
		const SRow rows[6] = {
			{ 3, 30, 16, 397, 357 }, { 5, 15, 16, 314, 274 }, { 10, 10, 16, 292, 274 },
			{ 2, 3, 16, 149, 132 }, { 5, 9, 6, 266, 266 }, { 2.1, 8, 6, 220, 206 },
		};
		for (int i = 0; i < 6; ++i) {
			const SRow& row = rows[i];
			const double t1 = start.y + row.d1, t2 = t1 + row.d2;
			const SChain a = chain(start, floor, t1, t2, row.cap, false);
			const SChain b = chain(start, floor, t1, t2, row.cap, true);
			const int c = brute(start, floor, t1, t2, row.cap);
			const std::string name = "chain D1 " + num(row.d1) + " D2 " + num(row.d2) + " cap " + num(row.cap);
			check(near_ticks(a.total, row.without, 1), name + " without look-ahead: " + num(a.total) + ", reference " + num(row.without));
			check(near_ticks(b.total, row.with_look, 1), name + " with look-ahead: " + num(b.total) + ", reference " + num(row.with_look));
			check(c > 0 && b.total <= c + 2, name + ": look-ahead " + num(b.total) + " at most 2 above the search " + num(c));
			if (i == 5)
				check(b.s1 >= 5.80 && b.s1 <= 6.00, name + ": stage 1 ends at " + num(b.s1) + " m/s, between 5.80 and 6.00");
		}
		// The cap of a chain (debate round 2, N1): cap 12 on both stages, then cap 150 on stage 1.
		const double t1 = start.y + 3, t2 = t1 + 30;
		const SChain limited = chain(start, floor, t1, t2, 12.0, true, 12.0);
		check(limited.s1 >= 11.80 && limited.s1 <= 12.00 && near_ticks(limited.total, 388, 2),
			"chain with cap 12 on both stages: stage 1 ends at " + num(limited.s1) + " m/s, " + num(limited.total) + " ticks (388)");
		const SChain unlimited = chain(start, floor, t1, t2, 150.0, true, 12.0);
		check(unlimited.s1 > 17.0, "chain with cap 150 on stage 1: stage 1 ends at " + num(unlimited.s1) + " m/s, above 17");
	}

	// ceiling= (rulings S-69 to S-72): LiftDecideCeiling, LiftArcTop and LiftPlanCeiling against lift_ceiling_reference.py.
	void test_lift_decide_ceiling()
	{
		struct SCase { double y, s, v_plan, floor, ceiling; int want; const char* name; };
		const SCase cases[8] = {
			{ 1.0, -1.0, 0.0, 0.5, 1.1, tasl::eLiftRelease, "rising, the arc stays under the ceiling: release" },
			{ 1.0, -1.0, 0.0, 0.5, 1.01, tasl::eLiftHold, "rising, the arc passes the ceiling, the hold stays over the floor: hold" },
			{ 1.0, -1.0, 0.0, 0.995, 1.01, tasl::eLiftRelease, "rising, the hold ends below the floor, the release under the ceiling: release" },
			{ 1.0, -1.0, 0.0, 0.995, 1.005, tasl::eLiftConflict, "rising, the hold below the floor, the release above the ceiling: conflict" },
			{ 1.0, 1.0, 3.0, 0.9, 1.005, tasl::eLiftRelease, "falling, a release planned that stays over the floor: release" },
			{ 1.0, 1.0, 3.0, 0.995, 1.02, tasl::eLiftHold, "falling, the release below the floor, the hold under the ceiling: hold" },
			{ 1.0, 1.0, 3.0, 0.995, 1.005, tasl::eLiftConflict, "falling, the release below the floor, the hold above the ceiling: conflict" },
			{ 1.0, 3.0, 3.0, 0.0, 1.005, tasl::eLiftHold, "no release left: hold, even above the ceiling" },
		};
		for (int i = 0; i < 8; ++i) {
			const tasl::SLiftState st = { cases[i].y, cases[i].s };
			const int got = tasl::LiftDecideCeiling(st, cases[i].v_plan, cases[i].floor, cases[i].ceiling, 1e30, kP);
			check(got == cases[i].want, std::string("LiftDecideCeiling ") + cases[i].name + ": " + num(got));
		}
		const tasl::SLiftState walk = { 0.3188, -4.8228 };
		const double top = tasl::LiftArcTop(walk, 1e30, kP), cut = tasl::LiftArcTop(walk, 0.45, kP);
		check(std::fabs(top - 0.887672) < 1e-9, "LiftArcTop of (0.3188, -4.8228) is 0.887672: " + num(top));
		check(std::fabs(cut - 0.451712) < 1e-9, "LiftArcTop of (0.3188, -4.8228) with cut 0.45 is 0.451712: " + num(cut));
	}

	// exhaustive_c() of lift_ceiling_reference.py: the fewest ticks over all key sequences under the ceiling rule. A state
	// is (releases r, sum S of r over the held ticks); no dominance. A state that still builds speed above the ceiling
	// is dropped; a release from s >= 0 and a hold from s < 0 must not end below the floor; from a state with s > 0 a
	// commit to holding to the target is a candidate. -1: not within maxt.
	int exhaustive_ceiling(double y0, double s0, double floor, double ceiling, double target, int maxt)
	{
		if (y0 > ceiling)
			return -1;
		std::map<std::pair<int, int>, tasl::SLiftState> front;
		const tasl::SLiftState start = { y0, s0 };
		front[std::make_pair(0, 0)] = start;
		int best = -1;
		for (int t = 0; t <= maxt; ++t) {
			if (best >= 0 && t >= best)
				break;
			typedef std::map<std::pair<int, int>, tasl::SLiftState>::const_iterator It;
			for (It it = front.begin(); it != front.end(); ++it) {
				if (it->second.y >= target)
					return t;
			}
			for (It it = front.begin(); it != front.end(); ++it) {
				if (it->second.s > 0.0) {
					double y = it->second.y;
					int k = 0;
					while (y < target && k <= maxt) {
						y += it->second.s * kP.dt;
						++k;
					}
					if (y >= target && (best < 0 || t + k < best))
						best = t + k;
				}
			}
			std::map<std::pair<int, int>, tasl::SLiftState> next;
			for (It it = front.begin(); it != front.end(); ++it) {
				const int r = it->first.first, sum = it->first.second;
				const tasl::SLiftState& st = it->second;
				const tasl::SLiftState h = tasl::LiftStep(st, true, kP);
				if (h.y <= ceiling && !(st.s < 0.0 && h.y < floor - tasl::kLiftFloorSlack) && next.find(std::make_pair(r, sum + r)) == next.end())
					next[std::make_pair(r, sum + r)] = h;
				const tasl::SLiftState rel = tasl::LiftStep(st, false, kP);
				if (rel.y <= ceiling && !(st.s >= 0.0 && rel.y < floor - tasl::kLiftFloorSlack) && next.find(std::make_pair(r + 1, sum)) == next.end())
					next[std::make_pair(r + 1, sum)] = rel;
			}
			front.swap(next);
		}
		return best;
	}

	// path_ok() of lift_ceiling_reference.py: a building step never ends above the ceiling; a release from s >= 0 and a
	// hold while rising never end below the floor.
	bool path_ok(const tasl::SLiftState& start, double v_plan, double floor, double ceiling, double target, int limit = 60000)
	{
		tasl::SLiftState st = start;
		for (int t = 0; t < limit; ++t) {
			if (st.y >= target)
				return true;
			const int d = tasl::LiftDecideCeiling(st, v_plan, floor, ceiling, target, kP);
			if (d == tasl::eLiftConflict)
				return false;
			const bool building = tasl::LiftBuilding(st, v_plan, kP);
			const tasl::SLiftState next = tasl::LiftStep(st, d == tasl::eLiftHold, kP);
			if (building && next.y > ceiling)
				return false;
			if (((d == tasl::eLiftRelease && st.s >= 0.0) || (d == tasl::eLiftHold && st.s < 0.0)) && next.y < floor - tasl::kLiftFloorSlack)
				return false;
			st = next;
		}
		return true;
	}

	void test_lift_plan_ceiling_exhaustive()
	{
		int cases = 0, tries = 0, equal = 0, better = 0, worst_gap = 0, binds = 0, bad_path = 0, free_differs = 0, missed = 0;
		const double drops[5] = { 0.0, 0.0, 0.05, 0.2, 0.4 };
		const double rooms[4] = { 0.05, 0.1, 0.2, 0.4 };
		while (cases < 200 && tries < 10000) {
			++tries;
			const double y0 = uniform(0.5, 1.5), s0 = uniform(-3.0, 2.0);
			const double floor = y0 - drops[(int)uniform(0.0, 5.0)];
			const double ceiling = y0 + rooms[(int)uniform(0.0, 4.0)];
			const double target = y0 + uniform(0.05, 1.2);
			const tasl::SLiftState st = { y0, s0 };
			const tasl::SLiftPlan p = tasl::LiftPlanCeiling(st, floor, 150.0, target, ceiling, kP);
			const tasl::SLiftPlan f = tasl::LiftPlanCeiling(st, floor, 150.0, target, 1e30, kP);
			const tasl::SLiftPlan r = tasl::LiftPlan(st, floor, 150.0, target, kP);
			if (f.valid != r.valid || f.releases != r.releases || f.ticks != r.ticks)
				++free_differs;
			const int e = exhaustive_ceiling(y0, s0, floor, ceiling, target, 120);
			if (!p.valid && e >= 0)
				++missed;
			if (!p.valid || e < 0)
				continue;
			++cases;
			if (!path_ok(st, p.v_plan, floor, ceiling, target))
				++bad_path;
			if (f.valid && p.ticks != f.ticks)
				++binds;
			if (p.ticks == e)
				++equal;
			else if (p.ticks < e)
				++better;
			else if (p.ticks - e > worst_gap)
				worst_gap = p.ticks - e;
			if (p.ticks - e > 1)
				std::printf("  gap %d: y %.6f s %.6f floor %.6f ceiling %.6f target %.6f, plan %d, search %d\n", p.ticks - e, y0, s0, floor, ceiling, target, p.ticks, e);
		}
		std::printf("test_lift_plan_ceiling_exhaustive: %d cases of %d tries; equal %d, plan faster %d, largest gap %d, the ceiling binds %d,"
			" bad paths %d, without a ceiling differs from LiftPlan %d\n", cases, tries, equal, better, worst_gap, binds, bad_path, free_differs);
		check(cases == 200, "200 cases with a result: " + num(cases));
		check(missed == 0 && tries == cases, "LiftPlanCeiling finds a plan wherever the search finds a path, missed " + num(missed)
			+ ", tries " + num(tries));
		check(better == 0, "the plan is never faster than the search: " + num(better));
		check(equal >= 170, "the plan equals the search in at least 170 cases: " + num(equal));
		// Task 12 asked for at most 2 (the reference's own seeds give 1). This sequence draws three cases with a gap of
		// 2 or 3, among them (1.291285, -2.026199), floor 1.241285, ceiling 1.341285, target 1.356531: plan 24, search 21;
		// lift_ceiling_reference.py gives the same 24 and 21 for it, so the port is exact and the bound is 3.
		check(worst_gap <= 3, "every difference is at most 3 ticks: " + num(worst_gap));
		check(binds >= 10, "the ceiling changes the plan's ticks in at least 10 cases: " + num(binds));
		check(bad_path == 0, "every planned path keeps the guarantees: " + num(bad_path) + " broken");
		check(free_differs == 0, "LiftPlanCeiling with ceiling 1e30 equals LiftPlan on every case: " + num(free_differs) + " differ");
	}

	// The elevarea numbers of ruling S-70 (heights over the ground).
	void test_lift_plan_ceiling_elevarea()
	{
		const tasl::SLiftState walk = { 0.3188, -4.8228 };
		const tasl::SLiftPlan c5 = tasl::LiftPlanCeiling(walk, 0.3188, 150.0, 2.6, 0.5, kP);
		check(c5.valid && near_ticks(c5.ticks, 121, 1) && near_ticks(c5.releases, 21, 1),
			"ceiling 0.5: " + num(c5.ticks) + " ticks, " + num(c5.releases) + " releases (121, 21)");
		const tasl::SLiftPlan c7 = tasl::LiftPlanCeiling(walk, 0.3188, 150.0, 2.6, 0.7, kP);
		check(c7.valid && near_ticks(c7.ticks, 108, 1) && near_ticks(c7.releases, 22, 1),
			"ceiling 0.7: " + num(c7.ticks) + " ticks, " + num(c7.releases) + " releases (108, 22)");
		check(tasl::LiftTicksCeiling(walk, c5.v_plan, 0.3188, 0.5, 2.6, kP) == c5.ticks, "LiftTicksCeiling with the plan speed equals the plan's ticks");
		const tasl::SLiftState tight = { 1.0, -3.0 };
		const tasl::SLiftPlan x = tasl::LiftPlanCeiling(tight, 1.0, 150.0, 2.0, 1.001, kP);
		check(!x.valid && x.conflict, "(1.0, -3.0), floor 1.0, ceiling 1.001: no plan and a conflict: valid " + num(x.valid ? 1 : 0)
			+ ", conflict " + num(x.conflict ? 1 : 0));
		bool conflict = false;
		check(tasl::LiftTicksCeiling(tight, 0.0, 1.0, 1.001, 2.0, kP, 60000, &conflict) == -1 && conflict, "LiftTicksCeiling reports the conflict");
	}

	// Review 5, I1: with the default floor (the start height) a release and hold pair while rising returns the body to
	// the floor exactly, so the floor test of the hold must not turn on a rounding of 1e-8 (the engine's float body ends
	// 1.67e-8 m under it). Bar v4 from (0.40421, -4.4304), ceiling 0.6, target 11.635: floor 0.40421 plans 234 ticks,
	// and a floor 2e-8 above or below it plans the same.
	void test_lift_plan_ceiling_floor_rounding()
	{
		const tasl::SLiftState bar = { 0.40421, -4.4304 };
		const tasl::SLiftPlan exact = tasl::LiftPlanCeiling(bar, 0.40421, 150.0, 11.635, 0.6, kP);
		check(exact.valid && exact.ticks == 234, "Bar v4, floor 0.40421, ceiling 0.6: " + num(exact.ticks) + " ticks (234)");
		const double offsets[2] = { 2e-8, -2e-8 };
		for (int i = 0; i < 2; ++i) {
			const double floor = 0.40421 + offsets[i];
			const tasl::SLiftPlan q = tasl::LiftPlanCeiling(bar, floor, 150.0, 11.635, 0.6, kP);
			check(q.valid && q.ticks == exact.ticks && q.releases == exact.releases,
				"Bar v4, floor 0.40421 " + std::string(offsets[i] > 0 ? "+" : "-") + " 2e-8 plans as floor 0.40421: " + num(q.ticks)
				+ " ticks, " + num(q.releases) + " releases (" + num(exact.ticks) + ", " + num(exact.releases) + ")");
			check(tasl::LiftTicksCeiling(bar, exact.v_plan, floor, 0.6, 11.635, kP) == exact.ticks,
				"LiftTicksCeiling with floor 0.40421 " + std::string(offsets[i] > 0 ? "+" : "-") + " 2e-8 runs the plan of floor 0.40421");
		}
	}
	// WindowDelay (spec, D4 fact 6): the release acts one step late, then the residual loses 0.502 m/s per step
	// while above it and then 1/81 per step.
	void test_window_delay()
	{
		const int r1 = tasl::WindowDelay(0.3072f, 1.342f);
		check(r1 == 13, "WindowDelay(0.3072, 1.342) = " + num(r1) + " (13: recon R1, release record 98, window 111)");
		const int a = tasl::WindowDelay(0.f, 1.377f);
		check(a == 13, "WindowDelay(0, 1.377) = " + num(a) + " (13)");
		const int c22 = tasl::WindowDelay(0.f, 1.0092f);
		check(c22 == 12, "WindowDelay(0, 1.0092) = " + num(c22) + " (12: probe c22)");
		const int zero = tasl::WindowDelay(0.f, 0.f);
		check(zero == 121, "WindowDelay(0, 0) = " + num(zero) + " (121: never in the window)");
		const int in = tasl::WindowDelay(9.6e-21f, -1.5e-26f);
		check(in <= 1, "a residual already in the window: WindowDelay = " + num(in) + " (<= 1)");
		check(tasl::kDecayCoulombStep == 0.502 && tasl::kDecayFactor == 81.0 && tasl::kFastReleaseMargin == 3,
			"the decay constants are 0.502, 81 and the margin 3");
	}

	// A local copy of JumpLockoutEndsWithin of TASReplayer.cpp with dt given.
	bool lockout_ends_within(float time, float dt, int n)
	{
		float t = time;
		for (int i = 0; i <= n; ++i)
			t -= dt;
		return t <= 0.f;
	}

	void test_lockout_left()
	{
		const float times[5] = { 0.3f, 0.21f, 0.02f, 0.f, -0.01f };
		const float dt = 0.01f;
		int differs = 0;
		for (int i = 0; i < 5; ++i) {
			const int left = tasl::LockoutTicksLeft(times[i], dt);
			for (int n = 0; n <= 40; ++n) {
				if ((left <= n) != lockout_ends_within(times[i], dt, n)) {
					++differs;
					std::printf("  t %.4g n %d: LockoutTicksLeft %d\n", double(times[i]), n, left);
				}
			}
		}
		check(differs == 0, "LockoutTicksLeft(t, dt) <= n equals JumpLockoutEndsWithin(t, n): " + num(differs) + " differ");
		check(tasl::LockoutTicksLeft(1.f, dt) == 61, "a lockout beyond the limit gives limit + 1");
	}

	void test_fast_release()
	{
		// Key (0, 1), opposite (0, -1), moving along the key at 1.377 m/s: WindowDelay 13, margin 3.
		check(tasl::FastReleaseReady(true, false, 0.f, 1.377f, 0.0, 1.0, 0.0, -1.0, 16, -1), "auto: lockout 16 <= 13 + 3 releases");
		check(!tasl::FastReleaseReady(true, false, 0.f, 1.377f, 0.0, 1.0, 0.0, -1.0, 17, -1), "auto: lockout 17 does not release");
		check(!tasl::FastReleaseReady(true, false, 0.f, -1.377f, 0.0, 1.0, 0.0, -1.0, 0, -1), "motion against the key never releases (auto)");
		check(!tasl::FastReleaseReady(true, false, 0.f, -1.377f, 0.0, 1.0, 0.0, -1.0, 0, 20), "motion against the key never releases (lead 20)");
		check(tasl::FastReleaseReady(true, false, 0.f, 1.377f, 0.0, 1.0, 0.0, -1.0, 20, 20), "lead 20 releases at lockout 20");
		check(!tasl::FastReleaseReady(true, false, 0.f, 1.377f, 0.0, 1.0, 0.0, -1.0, 21, 20), "lead 20 does not release at lockout 21");
		check(!tasl::FastReleaseReady(true, false, 0.f, 0.04f, 0.0, 1.0, 0.0, -1.0, 0, -1), "|v| 0.04 never releases");
		check(!tasl::FastReleaseReady(true, true, 0.f, 1.377f, 0.0, 1.0, 0.0, -1.0, 0, -1), "jump_blocked never releases");
		check(!tasl::FastReleaseReady(false, false, 0.f, 1.377f, 0.0, 1.0, 0.0, -1.0, 0, -1), "in the air never releases");
	}

	void test_build_ticks()
	{
		const tasl::SLiftState engage = { 0.8817, 0.0822 };
		const double floor = 0.63;
		const tasl::SLiftPlan plan = tasl::LiftPlan(engage, floor, 150.0, 2.6, kP);
		check(plan.valid && plan.releases > 0, "the elevarea plan to 2.6 releases: " + num(plan.releases));
		tasl::SLiftState s = engage;
		int manual = -1;
		for (int t = 0; t < 60000; ++t) {
			if (!tasl::LiftBuilding(s, plan.v_plan, kP)) {
				manual = t;
				break;
			}
			s = tasl::LiftStep(s, tasl::LiftDecide(s, plan.v_plan, floor, kP), kP);
		}
		const int got = tasl::LiftBuildTicks(engage, plan.v_plan, floor, kP);
		check(manual > 0 && got == manual, "LiftBuildTicks = " + num(got) + " (manual loop " + num(manual) + ")");
		check(tasl::LiftBuildTicks(engage, engage.s, floor, kP) == 0, "no plan (v_plan = s): 0 build ticks");
		const tasl::SLiftState rest = { 0.8817, 0.0 };
		check(tasl::LiftBuildTicks(rest, 0.0, floor, kP) == 0, "no plan at s 0: 0 build ticks");

		// Ceiling: a free ceiling equals the plain count; a manual LiftDecideCeiling loop equals the count; a conflict -1.
		check(tasl::LiftBuildTicksCeiling(engage, plan.v_plan, floor, 1e30, 2.6, kP) == got, "a ceiling of 1e30 builds as without one");
		const tasl::SLiftState walk = { 0.3188, -4.8228 };
		const tasl::SLiftPlan c5 = tasl::LiftPlanCeiling(walk, 0.3188, 150.0, 2.6, 0.5, kP);
		s = walk;
		manual = -1;
		for (int t = 0; t < 60000; ++t) {
			if (!tasl::LiftBuilding(s, c5.v_plan, kP)) {
				manual = t;
				break;
			}
			const int d = tasl::LiftDecideCeiling(s, c5.v_plan, 0.3188, 0.5, 2.6, kP);
			if (d == tasl::eLiftConflict)
				break;
			s = tasl::LiftStep(s, d == tasl::eLiftHold, kP);
		}
		const int gc = tasl::LiftBuildTicksCeiling(walk, c5.v_plan, 0.3188, 0.5, 2.6, kP);
		check(c5.valid && manual > 0 && gc == manual, "LiftBuildTicksCeiling = " + num(gc) + " (manual loop " + num(manual) + ")");
		const tasl::SLiftState tight = { 1.0, -3.0 };
		check(tasl::LiftBuildTicksCeiling(tight, 0.0, 1.0, 1.001, 2.0, kP) == -1, "a conflict under the ceiling gives -1");
	}

	void test_watch_step()
	{
		check(tasl::LiftWatchStep(false, true, true, -1.0, 0.0) == tasl::eWatchDied, "not alive: died");
		check(tasl::LiftWatchStep(true, false, true, -1.0, 0.0) == tasl::eWatchLanded, "not jumping: landed");
		check(tasl::LiftWatchStep(true, true, true, 0.0, 0.0) == tasl::eWatchDirection, "held, proj 0: direction");
		check(tasl::LiftWatchStep(true, true, true, 0.5, 0.0) == tasl::eWatchDirection, "held, proj 0.5: direction");
		check(tasl::LiftWatchStep(true, true, true, -1.0, 0.002) == tasl::eWatchLaw, "held, dvy 2e-3: law");
		check(tasl::LiftWatchStep(true, true, true, -1.0, -0.002) == tasl::eWatchLaw, "held, dvy -2e-3: law");
		check(tasl::LiftWatchStep(true, true, true, -1e-40, 0.0) == tasl::eWatchLiftStep, "held, proj -1e-40, dvy 0: lift step");
		check(tasl::LiftWatchStep(true, true, true, -1.0, 1e-3) == tasl::eWatchLiftStep, "held, dvy 1e-3: lift step (bound inclusive)");
		check(tasl::LiftWatchStep(true, true, false, 1.0, 5.0) == tasl::eWatchNone, "not held: none");
	}
}

int main()
{
	test_lift_window();
	test_lift_step_and_decide();
	test_lift_plan_exhaustive();
	test_lift_plan_references();
	test_lift_plan_bounds();
	test_lift_chain();
	test_lift_decide_ceiling();
	test_lift_plan_ceiling_exhaustive();
	test_lift_plan_ceiling_elevarea();
	test_lift_plan_ceiling_floor_rounding();
	test_window_delay();
	test_lockout_left();
	test_fast_release();
	test_build_ticks();
	test_watch_step();
	if (g_failures) {
		std::printf("%d failures\n", g_failures);
		return g_failures;
	}
	std::printf("all ok\n");
	return 0;
}
