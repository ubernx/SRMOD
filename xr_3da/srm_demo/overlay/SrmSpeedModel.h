#pragma once

// The statistics of the speedometer (Speedometer.cpp), shared by the live overlay and the demo player
// (design 6.2). Step is the body of the live update, operation
// for operation: the same sums at the same precision give the same digits.
//
// Pure: standard library only, nothing throws, nothing allocates. 32-bit x86 (SSrmPrecise).

#include <math.h>
#include <stdint.h>

#include "../../SpeedrunTimerMath.h"
#include "SrmOverlayTypes.h"

// The engine marks parts of the CRT as deprecated (C4995) in the files that include these headers.
#pragma warning(push)
#pragma warning(disable: 4995)

namespace srmd {

struct SSpeedModel
{
	double accel_sample_time;
	double last_horizontal_speed;
	double last_horizontal_accel;
	double horizontal_speed;
	double horizontal_accel;
	double horizontal_jerk;
	double vertical_speed;
	double average_speed;
	double horizontal_distance;
	double max_horizontal_speed;
	double total_time;
	uint32_t update_calls;			// steps that added time since the last reset
	bool has_sample;

	// Jump tracking
	bool in_air;
	float air_start[3];				// position at takeoff
	double air_time;				// accumulated airborne time
	double current_jump_speed_max;	// current airborne peak speed
	double last_jump_speed_max;
	double last_jump_gap;			// last measured horizontal gap
	double last_jump_speed;			// last measured gap divided by airborne time
	uint32_t jump_count;			// landings since the last reset

	SSpeedModel() { Reset(); }

	void Reset()
	{
		has_sample = false;
		accel_sample_time = 0.0;
		last_horizontal_speed = 0.0;
		horizontal_speed = 0.0;
		horizontal_accel = 0.0;
		last_horizontal_accel = 0.0;
		horizontal_jerk = 0.0;
		vertical_speed = 0.0;
		average_speed = 0.0;
		horizontal_distance = 0.0;
		max_horizontal_speed = 0.0;
		total_time = 0.0;
		update_calls = 0;
		in_air = false;
		air_start[0] = air_start[1] = air_start[2] = 0.f;
		air_time = 0.0;
		current_jump_speed_max = 0.0;
		last_jump_speed_max = 0.0;
		last_jump_gap = 0.0;
		last_jump_speed = 0.0;
		jump_count = 0;
	}

	// One frame that has time (dt above EPS_S). speed is the horizontal speed as the caller computed it from the float
	// velocity, outside any 53-bit scope. True: this step is a landing.
	bool Step(double speed, float vertical, float dt, const float position[3], bool airborne)
	{
		const float kEpsS = 0.0000001f;		// EPS_S
		bool landed = false;

		// The rest of the update runs at 53-bit precision. At the engine's 24-bit precision (FPU::m24r) a
		// sum of equal 10 ms ticks drifts systematically (+0.6 ms after 30 s, +274 ms after 10 minutes).
		// The frame's time and speed are read through volatiles inside the scope, so no product formed
		// before the precision change is used.
		SSrmPrecise precise;
		volatile double precise_time_delta = dt;
		volatile double precise_speed = speed;
		const double frame_time = precise_time_delta;
		const double frame_speed = precise_speed;

		horizontal_speed = speed;
		vertical_speed = double(vertical);

		const double accel_sample_window = 0.060;
		const double accel_max_sample_window = 0.250;
		const double speed_delta_epsilon = 0.005;
		const double accel_zero_epsilon = 0.025;
		const double accel_filter = 0.45;
		const double jerk_delta_epsilon = 0.05;
		const double jerk_zero_epsilon = 0.25;
		const double jerk_filter = 0.15;
		if (!has_sample) {
			horizontal_accel = 0.0;
			horizontal_jerk = 0.0;
			last_horizontal_speed = speed;
			last_horizontal_accel = 0.0;
			accel_sample_time = 0.0;
		} else {
			accel_sample_time += double(dt);

			if (accel_sample_time >= accel_max_sample_window) {
				last_horizontal_speed = speed;
				last_horizontal_accel = horizontal_accel;
				horizontal_jerk = 0.0;
				accel_sample_time = 0.0;
			}
			else if (accel_sample_time >= accel_sample_window) {
				const double sample_time = accel_sample_time;
				const double speed_delta = speed - last_horizontal_speed;
				double raw_accel = (fabs(speed_delta) > speed_delta_epsilon) ? (speed_delta / sample_time) : 0.0;
				horizontal_accel = horizontal_accel * (1.0 - accel_filter) + raw_accel * accel_filter;
				if (fabs(horizontal_accel) < accel_zero_epsilon && fabs(raw_accel) < accel_zero_epsilon)
					horizontal_accel = 0.0;

				const double accel_delta = horizontal_accel - last_horizontal_accel;
				double raw_jerk = (fabs(accel_delta) > jerk_delta_epsilon) ? (accel_delta / sample_time) : 0.0;
				horizontal_jerk = horizontal_jerk * (1.0 - jerk_filter) + raw_jerk * jerk_filter;
				if (fabs(horizontal_jerk) < jerk_zero_epsilon && fabs(raw_jerk) < jerk_zero_epsilon)
					horizontal_jerk = 0.0;

				last_horizontal_speed = speed;
				last_horizontal_accel = horizontal_accel;
				accel_sample_time = 0.0;
			}
		}

		// Ground/air detection and jump gap/speed computation
		{
			const bool on_ground = !airborne;

			// initialize sample state on first valid update
			if (!has_sample) {
				has_sample = true;
				in_air = !on_ground;
				if (in_air)
					TakeOff(speed, position);
			} else {
				// takeoff
				if (!in_air && !on_ground) {
					in_air = true;
					TakeOff(speed, position);
				}
				// landing
				else if (in_air && on_ground) {
					double dx = double(position[0] - air_start[0]);
					double dz = double(position[2] - air_start[2]);
					double gap = sqrt(dx*dx + dz*dz);
					last_jump_gap = gap;
					last_jump_speed = (air_time > double(kEpsS)) ? (gap / air_time) : 0.0;
					last_jump_speed_max = current_jump_speed_max;
					current_jump_speed_max = 0.0;
					in_air = false;
					++jump_count;
					landed = true;
				}
				// accumulate airborne time
				if (in_air) {
					if (speed > current_jump_speed_max)
						current_jump_speed_max = speed;
					air_time += frame_time;
				}
			}
		}
		horizontal_distance += frame_speed * frame_time;
		total_time += frame_time;
		++update_calls;
		average_speed = (total_time > double(kEpsS)) ? (horizontal_distance / total_time) : 0.0;
		if (horizontal_speed > max_horizontal_speed)
			max_horizontal_speed = horizontal_speed;
		return landed;
	}

	double Value(ESpeedLine line) const
	{
		switch (line) {
		case SL_HORIZONTAL: return horizontal_speed;
		case SL_ACCEL: return horizontal_accel;
		case SL_JERK: return horizontal_jerk;
		case SL_VERTICAL: return vertical_speed;
		case SL_AVERAGE: return average_speed;
		case SL_DISTANCE: return horizontal_distance;
		case SL_MAX: return max_horizontal_speed;
		case SL_JUMP_MAX: return last_jump_speed_max;
		case SL_JUMP_GAP: return last_jump_gap;
		case SL_JUMP_SPEED: return last_jump_speed;
		default: return 0.0;
		}
	}

private:
	void TakeOff(double speed, const float position[3])
	{
		air_time = 0.0;
		air_start[0] = position[0];
		air_start[1] = position[1];
		air_start[2] = position[2];
		current_jump_speed_max = speed;
	}
};

}	// namespace srmd

#pragma warning(pop)
