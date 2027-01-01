// Standalone test of the turn planner and key chooser of liftturn, xr_3da/TASLiftTurn.h
// (the design, section 6).
//
// KeyMargin is checked against the probe's table of the key ranges for the user's residual; ChooseTurnKey on a
// 180-degree turn at the engine's 3.6 degrees per tick; PlanTorso on far, near (detour), seam and rest targets,
// each one replayed tick by tick with StepSim and the plan written again every tick; PlanTurn on the 0/2pi seam and
// the yaws just below camera 0 (final review I1), the false path of PlanTorso, and a sweep of every start against
// every target, replayed as the replayer turns (one plan, then the continuation, done on RestsOn).
// Exit code = number of failures; the last line "all ok" means pass.
//
//   cmd //c "xr_3da\tests\build_test.bat tas_lift_turn_test" && intermediate/tas_tests_bin/tas_lift_turn_test.exe

#include "../TASLiftTurn.h"

#include <cmath>
#include <cstdio>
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

	std::string num(double v)
	{
		char buffer[64];
		std::snprintf(buffer, sizeof(buffer), "%.6g", v);
		return buffer;
	}

	const double kPiD = 3.14159265358979323846;
	const float kDt = 0.01f;
	// The residual of the probe (playtest folder of the task).
	const double kResX = -4.377e-20;
	const double kResZ = 6.758e-20;

	float rad(double deg)
	{
		return (float)(deg * kPiD / 180.0);
	}

	// True when deg (0..360) lies inside [lo, hi] read around the circle (hi < lo wraps through 0).
	bool inside(double deg, double lo, double hi)
	{
		if (lo <= hi) return deg > lo && deg < hi;
		return deg > lo || deg < hi;
	}

	double circle_distance(double a, double b)
	{
		double d = std::fmod(std::fabs(a - b), 360.0);
		return d > 180.0 ? 360.0 - d : d;
	}

	void test_key_ranges()
	{
		struct SRange { unsigned key; const char* name; double lo; double hi; };
		const SRange ranges[] = {
			{ 1, "forward", 122.9, 302.9 },
			{ 4, "moveleft", 32.9, 212.9 },
			{ 2, "back", 302.9, 122.9 },
			{ 8, "moveright", 212.9, 32.9 },
		};
		int checked = 0;
		for (int i = 0; i < 720; ++i) {
			const double deg = i * 0.5;
			for (const SRange& r : ranges) {
				if (circle_distance(deg, r.lo) < 0.3 || circle_distance(deg, r.hi) < 0.3) continue;
				const double margin = tasturn::KeyMargin(r.key, rad(deg), kResX, kResZ);
				const bool want = inside(deg, r.lo, r.hi);
				check((margin > 0.0) == want, std::string(r.name) + " at " + num(deg) + " deg: margin " + num(margin)
					+ (want ? " should be > 0" : " should be <= 0"));
				++checked;
			}
		}
		check(checked > 2800, "key ranges: enough yaws checked (" + num(checked) + ")");
	}

	void test_choose_key_sweep()
	{
		const double start = 173.604;
		unsigned key = tasturn::ChooseTurnKey(0, rad(start), rad(start + 3.6), rad(start + 7.2), kResX, kResZ);
		check(key == 1 || key == 2 || key == 4 || key == 8, "sweep: the first choice is a single key (" + num(key) + ")");
		int switches = 0;
		for (int i = 0; i <= 50; ++i) {
			const double deg = start + 3.6 * i;
			const unsigned next = tasturn::ChooseTurnKey(key, rad(deg), rad(deg + 3.6), rad(deg + 7.2), kResX, kResZ);
			if (next != key) ++switches;
			key = next;
			const double margin = tasturn::KeyMargin(key, rad(deg), kResX, kResZ);
			check(margin > 0.0, "sweep at " + num(deg) + " deg: key " + num(key) + " margin " + num(margin) + " > 0");
		}
		check(switches <= 3, "sweep: at most 3 switches (" + num(switches) + ")");
	}

	tasturn::STurnSim rest_at(float model)
	{
		tasturn::STurnSim s;
		s.model = model;
		s.dest = model;
		s.turning = false;
		return s;
	}

	// Writes PlanTorso's torso every tick until the plan says 0 ticks; returns the ticks taken, -1 on a failed plan or
	// a timeout. first_torso and first_ticks get the first tick's plan.
	int closed_loop(tasturn::STurnSim s, float target, float* first_torso, int* first_ticks, tasturn::STurnSim* end)
	{
		int taken = 0;
		for (;;) {
			float torso = 0.f;
			int ticks = -1;
			if (!tasturn::PlanTorso(s, target, kDt, &torso, &ticks)) return -1;
			if (taken == 0) { *first_torso = torso; *first_ticks = ticks; }
			if (ticks == 0) break;
			if (taken >= tasturn::kTurnTimeout) return -1;
			tasturn::StepSim(s, torso, kDt);
			++taken;
		}
		*end = s;
		return taken;
	}

	void plan_case(const char* name, double model_deg, double target_deg, int lo, int hi, int torso_rule)
	{
		const float model = rad(model_deg);
		const float target = strafe_model::AngleNormalize(rad(target_deg));
		float first_torso = 0.f;
		int first_ticks = -1;
		tasturn::STurnSim end = rest_at(0.f);
		const int taken = closed_loop(rest_at(model), target, &first_torso, &first_ticks, &end);
		const std::string tag = std::string(name) + " (" + num(model_deg) + " -> " + num(target_deg) + ")";
		check(taken >= 0, tag + ": plan succeeds");
		if (taken < 0) return;
		check(first_ticks >= lo && first_ticks <= hi, tag + ": ticks " + num(first_ticks) + " in " + num(lo) + ".." + num(hi));
		check(taken == first_ticks, tag + ": the closed loop takes the planned ticks (" + num(taken) + " vs " + num(first_ticks) + ")");
		if (torso_rule > 0) check(first_torso == target, tag + ": the first write is the target");
		if (torso_rule < 0) check(first_torso != target, tag + ": the first write is a detour");
		check(tasturn::RestsOn(end, target), tag + ": ends at rest on the target (model " + num(end.model) + ")");
	}

	// The model yaw of a camera yaw in degrees, as the replayer forms a liftturn target (float_to_radians, negated,
	// angle_normalize).
	float model_of_camera(double camera_deg)
	{
		return strafe_model::AngleNormalize(-((float)camera_deg * strafe_model::kPi / 180.0f));
	}

	// The replayer's turn (StartLiftTurn, then LiftTurnTick at each later tick start): PlanTurn once, the first write,
	// then the continuation (the target from the first tick at which the plain difference exceeds 45 degrees), done at
	// the first tick start at which RestsOn holds. Returns the ticks to done, -1 for no plan, -2 for no rest within the
	// timeout. *planned gets the plan's ticks, *end the state at done.
	int replay_turn(tasturn::STurnSim s, float target_model, int* planned, tasturn::STurnSim* end)
	{
		float target = 0.f, torso = 0.f;
		int ticks = -1;
		if (!tasturn::PlanTurn(s, target_model, kDt, &target, &torso, &ticks)) return -1;
		*planned = ticks;
		int taken = 0;
		while (!tasturn::RestsOn(s, target)) {
			if (taken >= tasturn::kTurnTimeout) return -2;
			if (taken > 0 && torso != target && std::fabs(s.model - target) > strafe_model::kPiDiv4) torso = target;
			tasturn::StepSim(s, torso, kDt);
			++taken;
		}
		*end = s;
		return taken;
	}

	void camera_case(const char* name, double from_deg, double to_deg)
	{
		const std::string tag = std::string(name) + " (camera " + num(from_deg) + " -> " + num(to_deg) + ")";
		int planned = -1;
		tasturn::STurnSim end = rest_at(0.f);
		const int taken = replay_turn(rest_at(model_of_camera(from_deg)), model_of_camera(to_deg), &planned, &end);
		check(taken >= 0, tag + ": plans and rests (" + num(taken) + ")");
		if (taken < 0) return;
		check(taken == planned, tag + ": done after the planned ticks (" + num(taken) + " vs " + num(planned) + ")");
		check(std::fabs(strafe_model::WrapPi(end.model - model_of_camera(to_deg))) <= tasturn::kRestTol,
			tag + ": the model rests on the heading (model " + num(end.model) + ")");
	}

	void test_plan_far()
	{
		plan_case("far60", 173.604, 233.604, 17, 19, 1);
		plan_case("far180", 173.604, 353.604, 50, 53, 0);
	}

	void test_plan_near()
	{
		plan_case("near20", 173.604, 193.604, 1, tasturn::kTurnTimeout, -1);
		plan_case("near20 down", 173.604, 153.604, 1, tasturn::kTurnTimeout, -1);
	}

	void test_plan_seam()
	{
		plan_case("seam 10 -> 350", 10.0, 350.0, 1, tasturn::kTurnTimeout, 0);
		plan_case("seam 350 -> 20", 350.0, 20.0, 1, tasturn::kTurnTimeout, 0);
	}

	// Final review I1: the 0/2pi seam (an exact 0 from the camera's positive side ended at 2pi with the turn bit set for
	// ever, -360 from the negative side near 0 the same way) and the yaws just below camera 0, where the engine rests
	// about 2e-9 rad off the target.
	void test_plan_seam_targets()
	{
		camera_case("seam 0 from 20", 20.0, 0.0);
		camera_case("seam 0 from 90", 90.0, 0.0);
		camera_case("seam 0 from -20", -20.0, 0.0);
		camera_case("seam -360 from -90", -90.0, -360.0);
		camera_case("seam -360 from 90", 90.0, -360.0);
		camera_case("seam 360 from -90", -90.0, 360.0);
		camera_case("below 0: -1 from -180", -180.0, -1.0);
		camera_case("below 0: -0.5 from -180", -180.0, -0.5);
		// Resting on 2pi, the target 0 is the same heading: done at once, with 2pi as the target to write (a write of
		// 0 would start a turn to 0 that never ends).
		float target = -1.f, torso = -1.f;
		int ticks = -1;
		const bool ok = tasturn::PlanTurn(rest_at(strafe_model::kTwoPi), 0.f, kDt, &target, &torso, &ticks);
		check(ok && ticks == 0 && target == strafe_model::kTwoPi && torso == strafe_model::kTwoPi,
			"seam rest at 2pi -> 0: ticks 0, target and torso 2pi (" + num(ticks) + ", " + num(target) + ", " + num(torso) + ")");
	}

	// The false path of PlanTorso: a model whose plain difference to the target stays above 45 degrees cannot rest on
	// it (the write of 0 from a model in (pi, 2pi)).
	void test_plan_fails()
	{
		float torso = 0.f;
		int ticks = 7;
		const bool ok = tasturn::PlanTorso(rest_at(model_of_camera(20.0)), 0.f, kDt, &torso, &ticks);
		check(!ok && ticks == 7, "PlanTorso of the representation 0 from camera 20 fails and leaves ticks (" + num(ticks) + ")");
	}

	// Every start camera yaw (1 degree grid) against every target camera yaw -360..360 (0.25 degree grid): the plan
	// exists, the replayer's turn rests on the heading after exactly the planned ticks.
	void test_plan_sweep()
	{
		int pairs = 0, failures = 0;
		std::string first;
		for (int ti = -1440; ti <= 1440; ++ti) {
			const double to_deg = ti * 0.25;
			const float to_model = model_of_camera(to_deg);
			for (int from = -180; from < 180; ++from) {
				++pairs;
				int planned = -1;
				tasturn::STurnSim end = rest_at(0.f);
				const int taken = replay_turn(rest_at(model_of_camera(from)), to_model, &planned, &end);
				const bool good = taken >= 0 && taken == planned
					&& std::fabs(strafe_model::WrapPi(end.model - to_model)) <= tasturn::kRestTol;
				if (!good) {
					if (!failures) first = "camera " + num(from) + " -> " + num(to_deg) + ": " + num(taken) + " vs plan " + num(planned);
					++failures;
				}
			}
		}
		check(pairs == 1037160, "sweep: pairs " + num(pairs));
		check(failures == 0, "sweep: " + num(failures) + " pairs without a plan or a rest (first " + first + ")");
	}

	void test_plan_rest()
	{
		const float model = rad(173.604);
		float torso = 0.f;
		int ticks = -1;
		const bool ok = tasturn::PlanTorso(rest_at(model), model, kDt, &torso, &ticks);
		check(ok && ticks == 0 && torso == model, "rest: ticks 0, torso = target");
	}

	// FinishCamera (final review r1 minor): the seam test compares the written torso with the model yaw. A model on
	// exactly 2pi with a target in (0, 1e-5] rests (RestsOn), and the token's camera then lies across the seam from
	// the model: the write must not start a new turn. The same with the roles swapped (model 0, target below 2pi), and
	// the old cases (stored target 2pi with yaw 0, an ordinary target) keep their write.
	void finish_case(float camera, float model, float target, const std::string& name)
	{
		tasturn::STurnSim s = rest_at(model);
		check(tasturn::RestsOn(s, target), name + ": rests before the write");
		const float write = tasturn::FinishCamera(camera, model, target);
		bool turned = false;
		for (int tick = 0; tick < 3; ++tick) {
			tasturn::StepSim(s, -write, kDt);
			turned = turned || s.turning || s.model != model;
		}
		check(!turned && tasturn::RestsOn(s, target), name + ": no new turn after the write (model " + num(s.model) + ", camera "
			+ num(write) + ")");
	}

	void test_finish_camera()
	{
		const float two_pi = strafe_model::kTwoPi;
		finish_case(-1e-6f, two_pi, 1e-6f, "model 2pi, target 1e-6");
		finish_case(-1e-8f, two_pi, 1e-8f, "model 2pi, target 1e-8");
		finish_case(1e-6f, 0.f, strafe_model::AngleNormalize(-1e-6f), "model 0, target below 2pi");
		finish_case(0.f, two_pi, two_pi, "model 2pi, stored target 2pi, yaw 0");
		check(tasturn::FinishCamera(0.f, two_pi, two_pi) == -two_pi, "stored target 2pi, yaw 0: camera -2pi as before");
		const float model = rad(173.604);
		finish_case(-model, model, model, "ordinary target");
		check(tasturn::FinishCamera(-model, model, model) == -model, "ordinary target: the token's camera");
	}
}

int main()
{
	test_key_ranges();
	test_choose_key_sweep();
	test_plan_far();
	test_plan_near();
	test_plan_seam();
	test_plan_rest();
	test_plan_seam_targets();
	test_plan_fails();
	test_plan_sweep();
	test_finish_camera();
	if (g_failures) {
		std::printf("%d failures\n", g_failures);
		return g_failures;
	}
	std::printf("all ok\n");
	return 0;
}
