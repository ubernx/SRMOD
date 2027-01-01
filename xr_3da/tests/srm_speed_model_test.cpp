// Standalone test of srm_demo/overlay/SrmSpeedModel.h (design 6.2):
// Step against a copy of the body that CSpeedometer::Update had before the model was moved out, bit by bit over a long
// pseudo-random run. From the root of the repository, the second one as XR_3DA calculates (it has no /fp:fast), the
// third as xrGame does:
//
//   cmd /c "xr_3da\tests\build_srm_test.bat srm_speed_model_test"
//   set SRM_TEST_OUT=srm_speed_model_test_x87 and the same with /arch:SSE /DSRM_TEST_X87_24
//   set SRM_TEST_OUT=srm_speed_model_test_fast and the same with /arch:SSE /fp:fast /DSRM_TEST_X87_24
#define _CRT_SECURE_NO_WARNINGS
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <random>

#include "srm_demo/overlay/SrmSpeedModel.h"

using namespace srmd;

static int g_failed = 0, g_checks = 0;

static bool check(bool ok, const char* what, int at = -1)
{
	++g_checks;
	if (!ok && ++g_failed <= 20)
		printf("FAIL: %s (step %d)\n", what, at);
	return ok;
}

// The old body, operation for operation, with plain names for the engine's: _abs and _sqrt of a double are fabs and
// sqrt, EPS_S is the float below, the actor gives the position and the airborne state.
#define EPS_S 0.0000001f
struct SOld
{
	double m_accel_sample_time, m_last_horizontal_speed, m_last_horizontal_accel, m_horizontal_speed, m_horizontal_accel,
		m_horizontal_jerk, m_vertical_speed, m_average_speed, m_horizontal_distance, m_max_horizontal_speed, m_total_time,
		m_air_time, m_current_jump_speed_max, m_last_jump_speed_max, m_last_jump_gap, m_last_jump_speed;
	uint32_t m_update_calls, m_jump_count;
	bool m_has_sample, m_in_air;
	float m_air_start[3];
	int landings;

	SOld() { landings = 0; Reset(); }
	void Reset()
	{
		m_has_sample = false;
		m_accel_sample_time = m_last_horizontal_speed = m_horizontal_speed = m_horizontal_accel = 0.0;
		m_last_horizontal_accel = m_horizontal_jerk = m_vertical_speed = m_average_speed = 0.0;
		m_horizontal_distance = m_max_horizontal_speed = m_total_time = 0.0;
		m_update_calls = 0;
		m_in_air = false;
		m_air_start[0] = m_air_start[1] = m_air_start[2] = 0.f;
		m_air_time = m_current_jump_speed_max = m_last_jump_speed_max = m_last_jump_gap = m_last_jump_speed = 0.0;
		m_jump_count = 0;
	}

	void Update(double horizontal_speed, float vy, float time_delta, const float position[3], bool airborne)
	{
		SSrmPrecise precise;
		volatile double precise_time_delta = time_delta;
		volatile double precise_speed = horizontal_speed;
		const double frame_time = precise_time_delta;
		const double frame_speed = precise_speed;

		m_horizontal_speed = horizontal_speed;
		m_vertical_speed = double(vy);

		const double accel_sample_window = 0.060;
		const double accel_max_sample_window = 0.250;
		const double speed_delta_epsilon = 0.005;
		const double accel_zero_epsilon = 0.025;
		const double accel_filter = 0.45;
		const double jerk_delta_epsilon = 0.05;
		const double jerk_zero_epsilon = 0.25;
		const double jerk_filter = 0.15;
		if (!m_has_sample) {
			m_horizontal_accel = 0.0;
			m_horizontal_jerk = 0.0;
			m_last_horizontal_speed = horizontal_speed;
			m_last_horizontal_accel = 0.0;
			m_accel_sample_time = 0.0;
		} else {
			m_accel_sample_time += double(time_delta);

			if (m_accel_sample_time >= accel_max_sample_window) {
				m_last_horizontal_speed = horizontal_speed;
				m_last_horizontal_accel = m_horizontal_accel;
				m_horizontal_jerk = 0.0;
				m_accel_sample_time = 0.0;
			}
			else if (m_accel_sample_time >= accel_sample_window) {
				const double sample_time = m_accel_sample_time;
				const double speed_delta = horizontal_speed - m_last_horizontal_speed;
				double raw_accel = (fabs(speed_delta) > speed_delta_epsilon) ? (speed_delta / sample_time) : 0.0;
				m_horizontal_accel = m_horizontal_accel * (1.0 - accel_filter) + raw_accel * accel_filter;
				if (fabs(m_horizontal_accel) < accel_zero_epsilon && fabs(raw_accel) < accel_zero_epsilon)
					m_horizontal_accel = 0.0;

				const double accel_delta = m_horizontal_accel - m_last_horizontal_accel;
				double raw_jerk = (fabs(accel_delta) > jerk_delta_epsilon) ? (accel_delta / sample_time) : 0.0;
				m_horizontal_jerk = m_horizontal_jerk * (1.0 - jerk_filter) + raw_jerk * jerk_filter;
				if (fabs(m_horizontal_jerk) < jerk_zero_epsilon && fabs(raw_jerk) < jerk_zero_epsilon)
					m_horizontal_jerk = 0.0;

				m_last_horizontal_speed = horizontal_speed;
				m_last_horizontal_accel = m_horizontal_accel;
				m_accel_sample_time = 0.0;
			}
		}

		{
			bool on_ground = !airborne;

			if (!m_has_sample) {
				m_has_sample = true;
				m_in_air = !on_ground;
				if (m_in_air) {
					m_air_time = 0.0;
					memcpy(m_air_start, position, sizeof(m_air_start));
					m_current_jump_speed_max = horizontal_speed;
				}
			} else {
				if (!m_in_air && !on_ground) {
					m_in_air = true;
					m_air_time = 0.0;
					memcpy(m_air_start, position, sizeof(m_air_start));
					m_current_jump_speed_max = horizontal_speed;
				}
				else if (m_in_air && on_ground) {
					double dx = double(position[0] - m_air_start[0]);
					double dz = double(position[2] - m_air_start[2]);
					double gap = sqrt(dx*dx + dz*dz);
					m_last_jump_gap = gap;
					m_last_jump_speed = (m_air_time > double(EPS_S)) ? (gap / m_air_time) : 0.0;
					m_last_jump_speed_max = m_current_jump_speed_max;
					m_current_jump_speed_max = 0.0;
					m_in_air = false;
					++m_jump_count;
					++landings;
				}
				if (m_in_air) {
					if (horizontal_speed > m_current_jump_speed_max)
						m_current_jump_speed_max = horizontal_speed;
					m_air_time += frame_time;
				}
			}
		}
		m_horizontal_distance += frame_speed * frame_time;
		m_total_time += frame_time;
		++m_update_calls;
		m_average_speed = (m_total_time > double(EPS_S)) ? (m_horizontal_distance / m_total_time) : 0.0;
		if (m_horizontal_speed > m_max_horizontal_speed)
			m_max_horizontal_speed = m_horizontal_speed;
	}

	double Value(int line) const
	{
		const double v[SL_COUNT] = { m_horizontal_speed, m_horizontal_accel, m_horizontal_jerk, m_vertical_speed,
			m_average_speed, m_horizontal_distance, m_max_horizontal_speed, m_last_jump_speed_max, m_last_jump_gap,
			m_last_jump_speed };
		return v[line];
	}
};

static bool same_bits(double a, double b) { return !memcmp(&a, &b, sizeof(a)); }

static void test_against_old(uint32_t seed, int steps)
{
	std::mt19937 r(seed);
	const auto unit = [&r]() { return float(r() % 1000001) / 1000000.f; };
	SSpeedModel model;
	SOld old;
	float position[3] = { 0.f, 0.f, 0.f }, vx = 0.f, vy = 0.f, vz = 0.f;
	bool airborne = false;
	int landed = 0, resets = 0;
	for (int i = 0; i < steps; ++i) {
		if (r() % 4000 == 0) {
			model.Reset();
			old.Reset();
			++resets;
		}
		// Speeds that stand still, creep and jump, so that both zero rules and both sample windows are passed.
		const uint32_t mode = (i / 700) % 4;
		if (mode == 1) { vx += unit() * 0.001f; vz += unit() * 0.001f; }
		else if (mode == 2) { vx = unit() * 20.f - 10.f; vz = unit() * 20.f - 10.f; vy = unit() * 8.f - 4.f; }
		else if (mode == 3) { vx *= 0.99f; vz *= 0.99f; }
		if (r() % 40 == 0)
			airborne = !airborne;
		const float dt = r() % 500 == 0 ? 0.1f + unit() * 0.3f : mode == 0 ? 0.01f : 0.001f + unit() * 0.03f;
		position[0] += vx * dt;
		position[1] += vy * dt;
		position[2] += vz * dt;
		const double speed = sqrtf(vx * vx + vz * vz);
		const int before = old.landings;
		const bool land = model.Step(speed, vy, dt, position, airborne);
		old.Update(speed, vy, dt, position, airborne);
		if (land)
			++landed;
		check(land == (old.landings != before), "landing", i);
		bool same = model.update_calls == old.m_update_calls && model.jump_count == old.m_jump_count &&
			model.in_air == old.m_in_air && model.has_sample == old.m_has_sample &&
			same_bits(model.air_time, old.m_air_time) && same_bits(model.total_time, old.m_total_time) &&
			same_bits(model.accel_sample_time, old.m_accel_sample_time);
		for (int line = 0; line < SL_COUNT; ++line)
			same = same && same_bits(model.Value(ESpeedLine(line)), old.Value(line));
		if (!check(same, "state differs", i))
			return;
	}
	check(landed > 100 && resets > 10, "the run covers jumps and resets");
	printf("seed %u: %d steps, %d landings, %d resets\n", seed, steps, landed, resets);
}

int main()
{
#ifdef SRM_TEST_X87_24
	_control87(_PC_24, _MCW_PC);
#endif
	for (uint32_t seed = 1; seed <= 3; ++seed)
		test_against_old(seed, 200000);
#ifdef SRM_TEST_X87_24
	check((_controlfp(0, 0) & _MCW_PC) == _PC_24, "Step restores the precision");
#endif
	printf("%s: %d checks, %d failed\n", g_failed ? "FAILED" : "passed", g_checks, g_failed);
	return g_failed ? 1 : 0;
}
