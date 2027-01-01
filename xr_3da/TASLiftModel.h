#pragma once

// The lift model of the TAS elevator tokens (the design).
// Standard library only, so that xr_3da/tests/tas_lift_model_test.cpp can compile it alone.

#include <cmath>

namespace tasl
{
	// The smallest normal float, 2^-126 (1.17549435e-38), exact in a double. Not FLT_MIN: xrCore/_types.h redefines
	// FLT_MIN as the lowest float (-FLT_MAX) in every engine source.
	const double kFloatMinNormal = 1.1754943508222875e-38;

	// The lift window of liftprimer (design 6.2): true when the horizontal residual, multiplied by the
	// jump's factor 1.2 (JUMP_INCREASE_VELOCITY_RATE), squares to below 2^-126 in each component, and
	// is not 0. That is the engine's own condition vmag == 0 with a nonzero residual. Each component is
	// widened to double before any product: a float product of a residual is 0 (flush-to-zero).
	inline bool LiftWindow(float vx, float vz)
	{
		const double x = (double)vx * (double)1.2f;
		const double z = (double)vz * (double)1.2f;
		return x * x < kFloatMinNormal && z * z < kFloatMinNormal && (vx != 0.f || vz != 0.f);
	}

	// The kinematic model of liftaccel (design 7.2): a port of step, decide, sim and plan of
	// a Python reference, all in double.
	struct SLiftParams { double dt; double a; };			// a = gravity * dt
	struct SLiftState { double y; double s; };				// body height; s = -vy
	struct SLiftPlan { bool valid; int releases; double v_plan; int ticks; bool conflict; };	// conflict: LiftPlanCeiling only

	// The two-mode law (design 2, fact 3): a held key keeps s and climbs s*dt; a release adds a and falls s'*dt.
	inline SLiftState LiftStep(const SLiftState& state, bool held, const SLiftParams& p)
	{
		SLiftState next;
		if (held) {
			next.y = state.y + state.s * p.dt;
			next.s = state.s;
			return next;
		}
		next.s = state.s + p.a;
		next.y = state.y - next.s * p.dt;
		return next;
	}

	// True = hold the key for this tick's step. Still rising before the apex (s < 0): release. Else release
	// when the speed after it stays within half a step of v_plan and the height after it is at least floor.
	inline bool LiftDecide(const SLiftState& state, double v_plan, double floor, const SLiftParams& p)
	{
		if (state.s < 0.0)
			return false;
		if (state.s + p.a <= v_plan + p.a / 2.0) {
			if (LiftStep(state, false, p).y >= floor)
				return false;
		}
		return true;
	}

	// Ticks until the first tick start with y >= target under LiftDecide; -1 when not reached within limit.
	inline int LiftTicks(const SLiftState& state, double v_plan, double floor, double target, const SLiftParams& p, int limit = 60000)
	{
		SLiftState s = state;
		for (int t = 0; t < limit; ++t) {
			if (s.y >= target)
				return t;
			s = LiftStep(s, LiftDecide(s, v_plan, floor, p), p);
		}
		return -1;
	}

	// The fewest ticks to plan_height over the release counts n from 0 to nmax = (cap - base) / a, base = max(s, 0),
	// with v_plan = base + n*a; the smaller n on a tie. ticks is the count to plan_height. The largest count is
	// simulated first (within 60000 ticks): when it does not reach plan_height there is no plan; every other count
	// is then simulated only up to one tick beyond the best so far, which bounds the search.
	inline SLiftPlan LiftPlan(const SLiftState& state, double floor, double cap, double plan_height, const SLiftParams& p)
	{
		SLiftPlan best = { false, 0, 0.0, 0 };
		if (!(p.a > 0.0))
			return best;
		const double base = state.s > 0.0 ? state.s : 0.0;
		const double room = cap - base;
		const int nmax = (int)((room > 0.0 ? room : 0.0) / p.a);
		const int t_max = LiftTicks(state, base + nmax * p.a, floor, plan_height, p, 60000);
		if (t_max < 0)
			return best;
		best.valid = true;
		best.releases = nmax;
		best.v_plan = base + nmax * p.a;
		best.ticks = t_max;
		for (int n = 0; n < nmax; ++n) {
			const double v = base + n * p.a;
			const int ticks = LiftTicks(state, v, floor, plan_height, p, best.ticks + 1);
			if (ticks >= 0 && (ticks < best.ticks || (ticks == best.ticks && n < best.releases))) {
				best.releases = n;
				best.v_plan = v;
				best.ticks = ticks;
			}
		}
		return best;
	}

	// ceiling=<y> of liftaccel and liftbounce (rulings S-69 to S-72): a port of building, arc_top, decide_c, sim_c and
	// plan_c of a Python reference. Without a ceiling the
	// functions above are the ones called.

	// The slack of the replayer's height checks against a ceiling (m): the physics rounds the law's step by about 1e-6 m.
	const double kCeilingSlack = 0.001;

	// The tolerance of the floor tests of LiftDecideCeiling (m), at the physics' rounding level: with the default floor
	// (the start height) a release and hold pair while rising returns the body to the floor exactly in the model, and the
	// engine's float body ends about 1.7e-8 m under it, so an exact test would let a rounding pick the branch (review 5, I1).
	const double kLiftFloorSlack = 1e-6;

	// The decisions of LiftDecideCeiling.
	enum { eLiftRelease = 0, eLiftHold = 1, eLiftConflict = 2 };

	// True while liftaccel still builds speed (the ceiling binds): the body still rises (s < 0) or a release is still
	// planned (the speed after it stays within half a step of v_plan).
	inline bool LiftBuilding(const SLiftState& state, double v_plan, const SLiftParams& p)
	{
		return state.s < 0.0 || state.s + p.a <= v_plan + p.a / 2.0;
	}

	// The highest body of the release arc from state: a release on every tick while the step goes up (s' < 0), ended
	// after the first state at or above cut (the wait resolves there). state.y when no step goes up.
	inline double LiftArcTop(const SLiftState& state, double cut, const SLiftParams& p)
	{
		SLiftState s = state;
		double top = s.y;
		while (s.y < cut) {
			const SLiftState next = LiftStep(s, false, p);
			if (!(next.s < 0.0))
				break;
			s = next;
			if (s.y > top)
				top = s.y;
		}
		return top;
	}

	// The decision under a ceiling (ruling S-70), cut = the height at which the wait or the simulation ends.
	// Rising (s < 0): release when the release arc stays at or below the ceiling; else hold when the hold ends at or
	// above the floor (every floor test allows kLiftFloorSlack); else release when the release ends at or below the
	// ceiling; else conflict. Falling with a
	// release still planned: release when the release ends at or above the floor; else hold when the hold ends at or
	// below the ceiling; else conflict. No release left: hold.
	inline int LiftDecideCeiling(const SLiftState& state, double v_plan, double floor, double ceiling, double cut, const SLiftParams& p)
	{
		const double released = LiftStep(state, false, p).y;
		const double held = LiftStep(state, true, p).y;
		if (state.s < 0.0) {
			if (LiftArcTop(state, cut, p) <= ceiling)
				return eLiftRelease;
			if (held >= floor - kLiftFloorSlack)
				return eLiftHold;
			if (released <= ceiling)
				return eLiftRelease;
			return eLiftConflict;
		}
		if (state.s + p.a <= v_plan + p.a / 2.0) {
			if (released >= floor - kLiftFloorSlack)
				return eLiftRelease;
			if (held <= ceiling)
				return eLiftHold;
			return eLiftConflict;
		}
		return eLiftHold;
	}

	// Ticks until the first tick start with y >= target under LiftDecideCeiling (cut = target); -1 on a conflict or
	// when not reached within limit. *conflict (when given) tells which of the two ended it.
	inline int LiftTicksCeiling(const SLiftState& state, double v_plan, double floor, double ceiling, double target, const SLiftParams& p,
		int limit = 60000, bool* conflict = 0)
	{
		if (conflict)
			*conflict = false;
		SLiftState s = state;
		for (int t = 0; t < limit; ++t) {
			if (s.y >= target)
				return t;
			const int d = LiftDecideCeiling(s, v_plan, floor, ceiling, target, p);
			if (d == eLiftConflict) {
				if (conflict)
					*conflict = true;
				return -1;
			}
			s = LiftStep(s, d == eLiftHold, p);
		}
		return -1;
	}

	// LiftPlan under a ceiling (ruling S-70): a count whose simulation meets a conflict is no candidate. The counts are
	// tried from nmax down to the first without a conflict, which seeds the plan (its ticks + 1 limit the others);
	// no plan when that one does not reach plan_height; then n from 0 up, the smaller n on a tie. Every count meets a
	// conflict: no plan and conflict true.
	inline SLiftPlan LiftPlanCeiling(const SLiftState& state, double floor, double cap, double plan_height, double ceiling, const SLiftParams& p)
	{
		SLiftPlan best = { false, 0, 0.0, 0, false };
		if (!(p.a > 0.0))
			return best;
		const double base = state.s > 0.0 ? state.s : 0.0;
		const double room = cap - base;
		const int nmax = (int)((room > 0.0 ? room : 0.0) / p.a);
		int seed = -1;
		for (int n = nmax; n >= 0; --n) {
			bool conflict = false;
			const int ticks = LiftTicksCeiling(state, base + n * p.a, floor, ceiling, plan_height, p, 60000, &conflict);
			if (conflict)
				continue;
			if (ticks < 0)
				return best;
			seed = n;
			best.valid = true;
			best.releases = n;
			best.v_plan = base + n * p.a;
			best.ticks = ticks;
			break;
		}
		if (seed < 0) {
			best.conflict = true;
			return best;
		}
		for (int n = 0; n < seed; ++n) {
			const double v = base + n * p.a;
			const int ticks = LiftTicksCeiling(state, v, floor, ceiling, plan_height, p, best.ticks + 1);
			if (ticks >= 0 && (ticks < best.ticks || (ticks == best.ticks && n < best.releases))) {
				best.releases = n;
				best.v_plan = v;
				best.ticks = ticks;
			}
		}
		return best;
	}

	// The optimizations of the lift tokens (the design).

	// The decay of the horizontal residual after a key release on a floor (measured on two floors, D4 fact 6): while
	// the speed is above kDecayCoulombStep (m/s) one step takes that much off it, below it one step divides it by
	// kDecayFactor. kFastReleaseMargin: the ticks liftprimerfast adds to the predicted delay when it picks the release.
	const double kDecayCoulombStep = 0.502;
	const double kDecayFactor = 81.0;
	const int kFastReleaseMargin = 3;

	// Ticks from a key release at this tick start to the first tick start whose residual is in LiftWindow, under the
	// measured law (measured on two floors): the first step keeps the velocity (the release acts one step late); then
	// each step, on the magnitude with both components scaled alike in double, |v| -= 0.502 when |v| > 0.502, else
	// v /= 81. 0 when (vx, vz) is in the window already; limit + 1 when the window is not reached within limit ticks.
	inline int WindowDelay(float vx, float vz, int limit = 120)
	{
		double x = vx;
		double z = vz;
		for (int n = 0; n <= limit; ++n) {
			if (LiftWindow(float(x), float(z)))
				return n;
			if (n == 0)
				continue;
			const double m = std::sqrt(x * x + z * z);
			const double scale = m > kDecayCoulombStep ? (m - kDecayCoulombStep) / m : 1.0 / kDecayFactor;
			x *= scale;
			z *= scale;
		}
		return limit + 1;
	}

	// The ticks left of the jump lockout: the smallest n in 0..limit for which the float loop of JumpLockoutEndsWithin
	// of TASReplayer.cpp (t -= dt n + 1 times, then t <= 0) holds; limit + 1 when none does.
	inline int LockoutTicksLeft(float jump_time, float dt, int limit = 60)
	{
		float t = jump_time;
		for (int n = 0; n <= limit; ++n) {
			t -= dt;
			if (t <= 0.f)
				return n;
		}
		return limit + 1;
	}

	// The release test of liftprimerfast: on the ground, the jump not blocked, moving (|v| >= 0.05) along the key k
	// and against its opposite o, and the lockout ends within the lead: lead ticks when lead >= 0, else (auto) the
	// predicted WindowDelay plus kFastReleaseMargin. All products in double.
	inline bool FastReleaseReady(bool on_ground, bool jump_blocked, float vx, float vz, double kx, double kz, double ox, double oz,
		int lockout_left, int lead)
	{
		if (!on_ground || jump_blocked)
			return false;
		const double x = vx;
		const double z = vz;
		if (!(std::sqrt(x * x + z * z) >= 0.05))
			return false;
		if (!(x * kx + z * kz > 0.0) || !(x * ox + z * oz < 0.0))
			return false;
		return lockout_left <= (lead >= 0 ? lead : WindowDelay(vx, vz) + kFastReleaseMargin);
	}

	// Ticks of liftaccel's build phase: the replayer's policy (LiftDecide, LiftStep) from s until the first state that
	// is not LiftBuilding; 0 when s is not building; -1 when it still builds after limit ticks.
	inline int LiftBuildTicks(const SLiftState& s, double v_plan, double floor, const SLiftParams& p, int limit = 60000)
	{
		SLiftState state = s;
		for (int t = 0; t <= limit; ++t) {
			if (!LiftBuilding(state, v_plan, p))
				return t;
			state = LiftStep(state, LiftDecide(state, v_plan, floor, p), p);
		}
		return -1;
	}

	// LiftBuildTicks under a ceiling: the decisions of LiftDecideCeiling (cut as the replayer passes it, the target);
	// -1 on a conflict or when it still builds after limit ticks.
	inline int LiftBuildTicksCeiling(const SLiftState& s, double v_plan, double floor, double ceiling, double cut, const SLiftParams& p,
		int limit = 60000)
	{
		SLiftState state = s;
		for (int t = 0; t <= limit; ++t) {
			if (!LiftBuilding(state, v_plan, p))
				return t;
			const int d = LiftDecideCeiling(state, v_plan, floor, ceiling, cut, p);
			if (d == eLiftConflict)
				return -1;
			state = LiftStep(state, d == eLiftHold, p);
		}
		return -1;
	}

	// The outcomes of LiftWatchStep.
	enum { eWatchNone = 0, eWatchLiftStep, eWatchLanded, eWatchDirection, eWatchLaw, eWatchDied };

	// One step of the lift watch: died when not alive; landed when no longer jumping; a held step is a lift step
	// unless the velocity is not against the key (proj >= 0: direction) or the vertical speed left the law
	// (|dvy| > 1e-3 m/s: law); a released step is part of the lift (none).
	inline int LiftWatchStep(bool alive, bool jumping, bool held, double proj, double dvy)
	{
		if (!alive)
			return eWatchDied;
		if (!jumping)
			return eWatchLanded;
		if (!held)
			return eWatchNone;
		if (proj >= 0.0)
			return eWatchDirection;
		if (std::fabs(dvy) > 1e-3)
			return eWatchLaw;
		return eWatchLiftStep;
	}
}
