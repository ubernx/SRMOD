#pragma once

// The turn planner and the key chooser of liftturn (the design,
// section 6). Header-only and pure: it uses the engine replica of the model yaw rule in StrafeModel.h and nothing
// from the engine, so that xr_3da/tests/tas_lift_turn_test.cpp can compile it alone.
//
// Conventions: a model yaw is the actor's r_model_yaw in radians (0..2pi); a torso yaw is the negated camera yaw in
// radians; key masks are forward 1, back 2, moveleft 4, moveright 8 (strafe_model::kFwd ...).

#include "StrafeModel.h"

#include <cmath>

namespace tasturn
{
	// A held key keeps its place during a turn while its heading stays this far inside the 90-degree limit.
	const double kTurnKeyMargin = 20.0 * 3.14159265358979323846 / 180.0;
	// A turn that does not rest on its target after this many ticks fails.
	const int kTurnTimeout = 200;

	// How far the control vector of `keys` at `model_yaw` points against the residual (res_x, res_z) beyond the
	// 90-degree limit: acos(u_key . u_res) - pi/2, in radians. Positive: proj < 0 with that much to spare. A key
	// set that gives no vector (none held, or opposite keys) or a zero residual gives -pi/2.
	inline double KeyMargin(unsigned keys, float model_yaw, double res_x, double res_z)
	{
		const double kHalfPi = 1.57079632679489661923;
		strafe_model::Vec3 v;
		if (!strafe_model::KeyVector(keys, model_yaw, 0.f, v)) return -kHalfPi;
		const double kx = v.x, kz = v.z;
		const double key_len = std::sqrt(kx * kx + kz * kz);
		const double res_len = std::sqrt(res_x * res_x + res_z * res_z);
		if (key_len == 0.0 || res_len == 0.0) return -kHalfPi;
		double dot = (kx * res_x + kz * res_z) / (key_len * res_len);
		if (dot > 1.0) dot = 1.0;
		if (dot < -1.0) dot = -1.0;
		return std::acos(dot) - kHalfPi;
	}

	inline double MinMargin(unsigned keys, float yaw_a, float yaw_b, float yaw_c, double res_x, double res_z)
	{
		double m = KeyMargin(keys, yaw_a, res_x, res_z);
		const double b = KeyMargin(keys, yaw_b, res_x, res_z);
		const double c = KeyMargin(keys, yaw_c, res_x, res_z);
		if (b < m) m = b;
		if (c < m) m = c;
		return m;
	}

	// The single key (1, 2, 4, 8) with the largest minimum margin over the three yaws; ties go to F, B, L, R order.
	inline unsigned BestSingleKey(float yaw_a, float yaw_b, float yaw_c, double res_x, double res_z)
	{
		static const unsigned keys[4] = { strafe_model::kFwd, strafe_model::kBack, strafe_model::kLeft, strafe_model::kRight };
		unsigned best = keys[0];
		double best_margin = MinMargin(keys[0], yaw_a, yaw_b, yaw_c, res_x, res_z);
		for (int i = 1; i < 4; ++i)
		{
			const double m = MinMargin(keys[i], yaw_a, yaw_b, yaw_c, res_x, res_z);
			if (m > best_margin)
			{
				best_margin = m;
				best = keys[i];
			}
		}
		return best;
	}

	// The key to hold on this tick of a turn: `current` while its margin is at least kTurnKeyMargin on the yaw the
	// coming control vector is built from and on the next two ticks' yaws, else the best single key.
	inline unsigned ChooseTurnKey(unsigned current, float yaw_ctrl, float yaw_next1, float yaw_next2, double res_x, double res_z)
	{
		if (MinMargin(current, yaw_ctrl, yaw_next1, yaw_next2, res_x, res_z) >= kTurnKeyMargin) return current;
		return BestSingleKey(yaw_ctrl, yaw_next1, yaw_next2, res_x, res_z);
	}

	// The model yaw rule's state: model yaw, turn destination, turn bit.
	struct STurnSim { float model; float dest; bool turning; };

	// One engine update of the model yaw with the torso yaw `torso` (for the replayer's next-yaw prediction).
	inline void StepSim(STurnSim& s, float torso, float dt)
	{
		strafe_model::ModelYawStep(s.model, s.dest, s.turning, torso, dt);
	}

	// How close a resting model yaw must lie to the target (radians). The engine's last turn step c += (t - c) is not
	// exact for small yaws (outside Sterbenz range): the turn bit clears with the model about 2e-9 rad off the target.
	const float kRestTol = 1e-5f;

	// The one rest test of a turn, for the planner and the replayer alike: the turn bit is clear and the model yaw
	// lies within kRestTol of the target, read around the circle.
	inline bool RestsOn(const STurnSim& s, float target)
	{
		return !s.turning && fabsf(strafe_model::WrapPi(s.model - target)) <= kRestTol;
	}

	// Ticks until the model rests on `target` (RestsOn) when `first` is written on this tick and the continuation
	// follows: write `target` from the first tick at which fabsf(model - target) > pi/4 (the engine's plain
	// difference), else repeat the previous write. -1 when it does not rest there within kTurnTimeout ticks.
	inline int SimulateCandidate(const STurnSim& now, float target, float first, float dt)
	{
		STurnSim s = now;
		float write = first;
		for (int tick = 1; tick <= kTurnTimeout; ++tick)
		{
			if (tick > 1 && write != target && fabsf(s.model - target) > strafe_model::kPiDiv4) write = target;
			StepSim(s, write, dt);
			if (RestsOn(s, target)) return tick;
		}
		return -1;
	}

	// This tick's torso write of a turn to the model yaw `target_model`. Candidates, in order: the target; then
	// model + k*pi/4 + 0.01 and model - k*pi/4 - 0.01 for k = 1..4 (normalised), the detours that bring a target
	// within 45 degrees of the model into the rule's reach. The candidate with the fewest ticks wins; ties keep the
	// order. *ticks_out gets the ticks to rest (0 with torso = target when the model already rests on the target).
	// Returns false when no candidate rests on the target within kTurnTimeout ticks.
	inline bool PlanTorso(const STurnSim& now, float target_model, float dt, float* torso_out, int* ticks_out)
	{
		const float target = strafe_model::AngleNormalize(target_model);
		if (RestsOn(now, target))
		{
			*torso_out = target;
			*ticks_out = 0;
			return true;
		}
		float candidates[9];
		int n = 0;
		candidates[n++] = target;
		for (int k = 1; k <= 4; ++k)
		{
			const float step = (float)k * strafe_model::kPiDiv4 + 0.01f;
			candidates[n++] = strafe_model::AngleNormalize(now.model + step);
			candidates[n++] = strafe_model::AngleNormalize(now.model - step);
		}
		int best_ticks = -1;
		float best_torso = target;
		for (int i = 0; i < n; ++i)
		{
			const int ticks = SimulateCandidate(now, target, candidates[i], dt);
			if (ticks < 0) continue;
			if (best_ticks < 0 || ticks < best_ticks)
			{
				best_ticks = ticks;
				best_torso = candidates[i];
			}
		}
		if (best_ticks < 0) return false;
		*torso_out = best_torso;
		*ticks_out = best_ticks;
		return true;
	}

	// The camera yaw written at the end of a turn (FinishLiftTurn): `camera`, the token's yaw as yaw() writes it, unless
	// its torso yaw lies more than 45 degrees from the model yaw in the rule's plain difference (across the 0/2pi seam
	// from it), which would start a new turn; then -target, or -model when the target itself lies across the seam.
	inline float FinishCamera(float camera, float model, float target)
	{
		if (!(fabsf(model - strafe_model::AngleNormalize(-camera)) > strafe_model::kPiDiv4)) return camera;
		return fabsf(model - target) > strafe_model::kPiDiv4 ? -model : -target;
	}

	// The plan of a turn to the model yaw `target_model` (normalised): PlanTorso, and *target_out the target to write
	// and test against for the whole turn. A target of exactly 0 or 2pi is one heading with two representations, and
	// the model yaw rule reaches only one of them from a given side: from a model in (pi, 2pi) a write of 0 ends at
	// exactly 2pi with the turn bit set for ever (the plain difference stays 2pi, the lerp has nothing to do), and
	// from (0, pi) a write of 2pi ends near 0 the same way. Both are planned, the one on the model's side of pi first;
	// the other is kept only with fewer ticks. Returns false when neither rests on the target within kTurnTimeout.
	inline bool PlanTurn(const STurnSim& now, float target_model, float dt, float* target_out, float* torso_out, int* ticks_out)
	{
		const float target = strafe_model::AngleNormalize(target_model);
		if (target != 0.f && target != strafe_model::kTwoPi)
		{
			*target_out = target;
			return PlanTorso(now, target, dt, torso_out, ticks_out);
		}
		const float near_rep = now.model > strafe_model::kPi ? strafe_model::kTwoPi : 0.f;
		const float far_rep = near_rep == 0.f ? strafe_model::kTwoPi : 0.f;
		float torso = near_rep;
		int ticks = -1;
		bool ok = PlanTorso(now, near_rep, dt, &torso, &ticks);
		float used = near_rep;
		float torso2 = far_rep;
		int ticks2 = -1;
		if (PlanTorso(now, far_rep, dt, &torso2, &ticks2) && (!ok || ticks2 < ticks))
		{
			ok = true;
			used = far_rep;
			torso = torso2;
			ticks = ticks2;
		}
		if (!ok) return false;
		*target_out = used;
		*torso_out = torso;
		*ticks_out = ticks;
		return true;
	}
}
