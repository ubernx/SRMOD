// StrafeModel.h - the pure model behind the model-based strafebot and the CGaz HUD.
//
// This header replicates, with no engine dependency, the part of the X-Ray 1.0 actor physics that acts on an
// airborne actor after a jump (design sections
// 3.1-3.4): the raw key vector that g_cl_CheckControls rotates into the world, the per-component dead band of
// CPHActorCharacter::SetAcceleration, and one physics step of CPHSimpleCharacter::PhTune (control force, jump
// kick, brake) followed by the ODE semi-implicit Euler step and the drag that PhDataUpdate queues for the next
// step. On top of it sit the greedy decision of the design's D2 and the per-jump controller state machine of D3
// that Strafebot.cpp drives from the engine. The arithmetic is float and follows the engine's formulas in the
// engine's order; exactness is decision-level with margins, never bit-level (section 3.7).
//
// It includes nothing from xrCore or the engine so that xr_3da/tests/strafe_model_test.cpp can compile it alone.
// Conventions: the horizontal plane is (x, z), the direction angle of a horizontal vector is atan2(x, z), the
// camera yaw of the first-eye camera is the negation of the actor's r_model_yaw, and turning left decreases the
// camera yaw (so a side of -1 means the direction angle decreases).

#ifndef XR_3DA_STRAFE_MODEL_H_INCLUDED
#define XR_3DA_STRAFE_MODEL_H_INCLUDED
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

namespace strafe_model
{
	struct Vec3 { float x, y, z; };

	struct Params
	{
		float dt;            // physics step, s (runtime)
		float mass;          // kg
		float air_control;   // air_control_param
		float gravity;       // m/s^2, positive
		float k_l;           // default_k_l
		float kick_force;    // 1000
		float kick_dist;     // 0.3
		float kick_margin;   // tas_strafebot_kick_margin
		float brake_force;   // 3000
		float control_min;   // 0.1
		float speed_cap;     // default_l_limit, 150: the 3D speed cap while the control is lost
	};

	// Movement bits of mstate_wishful and mstate_real (actor_defs.h: mcFwd, mcBack, mcLStrafe, mcRStrafe).
	enum { kFwd = 1u << 0, kBack = 1u << 1, kLeft = 1u << 2, kRight = 1u << 3, kMoveMask = 15u };
	// The turn bit of mstate_real (actor_defs.h mcTurn): a model yaw turn without a movement bit is in progress.
	enum { kTurn = 1u << 6 };

	// Body position, velocity, the drag force queued for the next step and the jump depart position.
	struct State { Vec3 p, v, drag, p0; };

	static const float kPi = 3.1415926535897932384626433832795f;
	static const float kTwoPi = 6.2831853071795864769252867665590f;   // xrCore PI_MUL_2, the same float
	static const float kEpsS = 0.0000001f;                             // xrCore EPS_S, used by fis_zero
	static const float kBand = 0.05f;                                  // SetAcceleration per-component band
	static const float kMagnitudeBand = 0.5f;                          // SetAcceleration magnitude band
	static const float kAimEps = 1e-4f;                                // the optimum aims this far inside the limit
	static const float kCheckTolerance = 1e-5f;                        // self-check per-component tolerance
	static const float kBisectTolerance = 1e-6f;                       // BandEdge bisection tolerance, rad
	static const float kEdgeSlack = 2e-6f;                             // BandEdge clears the band by this much
	static const float kLeanEps = 1e-3f;                               // side rule thresholds (cross product, rad)
	static const float kPiDiv4 = 0.7853981633974483096156608458199f;   // xrCore PI_DIV_4
	static const float kEpsL = 0.0010000f;                             // xrCore EPS_L
	static const float kYawCheckTolerance = 1e-4f;                     // model yaw self-check tolerance, rad
	static const float kFreeTieEps = 1e-6f;                            // a later free policy wins only by more
	static const int kFreeHorizon = 15;                                // ticks a free-regime policy is rolled ahead
	static const float kFreeSideTol = 0.07f;                           // free regime: net turn allowed against a forced side, rad

	static inline Vec3 MakeVec3(float x, float y, float z)
	{
		Vec3 v;
		v.x = x; v.y = y; v.z = z;
		return v;
	}

	static inline float Length3(const Vec3& v)
	{
		return sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
	}

	static inline float HSpeed(const Vec3& v)
	{
		return sqrtf(v.x * v.x + v.z * v.z);
	}

	static inline float MaxComponentDiff(const Vec3& a, const Vec3& b)
	{
		const float dx = fabsf(a.x - b.x), dy = fabsf(a.y - b.y), dz = fabsf(a.z - b.z);
		float m = dx > dy ? dx : dy;
		if (dz > m) m = dz;
		return m;
	}

	static inline bool SameVec3(const Vec3& a, const Vec3& b)
	{
		return a.x == b.x && a.y == b.y && a.z == b.z;
	}

	// Wraps an angle into (-pi, pi].
	static inline float WrapPi(float a)
	{
		float w = fmodf(a + kPi, kTwoPi);
		if (w < 0.f) w += kTwoPi;
		w -= kPi;
		if (w <= -kPi) w += kTwoPi;
		return w;
	}

	// xrCore angle_normalize (vector.h): an angle in [0, 2pi] is returned as it is, any other is brought into
	// [0, 2pi) through the fraction of a / 2pi.
	static inline float AngleNormalize(float a)
	{
		if (a >= 0.f && a <= kTwoPi) return a;
		const float div = a / kTwoPi;
		const int rnd = (div > 0.f) ? (int)floorf(div) : (int)ceilf(div);
		float frac = div - (float)rnd;
		if (frac < 0.f) frac += 1.f;
		return frac * kTwoPi;
	}

	// xrCore angle_lerp(c, t, s, dt) (vector.h:181-205): moves c toward t the short way by at most s * dt and
	// brings the result back into [0, 2pi]. Returns true when c already lies within EPS_S of t.
	static inline bool AngleLerp(float& c, float t, float s, float dt)
	{
		float diff = t - c;
		if (diff > 0.f)
		{
			if (diff > kPi) diff -= kTwoPi;
		}
		else
		{
			if (diff < -kPi) diff += kTwoPi;
		}
		const float diff_a = fabsf(diff);
		if (diff_a < kEpsS) return true;
		float mot = s * dt;
		if (mot > diff_a) mot = diff_a;
		c += (diff / diff_a) * mot;
		if (c < 0.f) c += kTwoPi;
		else if (c > kTwoPi) c -= kTwoPi;
		return false;
	}

	// The model yaw rule of g_cl_Orientate without a movement bit (Actor_Movement.cpp:458-470), once per actor
	// update: the torso yaw (the negated camera yaw) normalised to 0..2pi; when the plain difference of the
	// model yaw and that yaw is above 45 degrees, the yaw becomes the destination and the turn bit is set; the
	// bit is cleared when the model lies within EPS_L of the destination; when the bit was set before this
	// update the model turns toward the destination by at most 2pi * dt (3.6 degrees at 10 ms).
	static inline void ModelYawStep(float& model, float& dest, bool& turning, float torso_yaw, float dt)
	{
		const float ty = AngleNormalize(torso_yaw);
		const bool was = turning;
		if (fabsf(model - ty) > kPiDiv4)
		{
			dest = ty;
			turning = true;
		}
		if (fabsf(model - dest) < kEpsL) turning = false;
		if (was) AngleLerp(model, dest, kTwoPi, dt);
	}

	// The engine's defaults at cfac02fb (Physics.cpp, actor.ltx); the adapter reads the runtime values instead.
	static inline Params DefaultParams()
	{
		Params P;
		P.dt = 0.01f;
		P.mass = 80.f;
		P.air_control = 0.1f;
		P.gravity = 19.62f;
		P.k_l = 0.0002f;
		P.kick_force = 1000.f;
		P.kick_dist = 0.3f;
		P.kick_margin = 0.003f;
		P.brake_force = 3000.f;
		P.control_min = 0.1f;
		P.speed_cap = 150.f;
		return P;
	}

	// The key sum of g_cl_CheckControls (W z+1, S z-1, A x-1, D x+1). Returns false when it is zero.
	static inline bool KeySum(unsigned keys, float& x, float& z)
	{
		x = 0.f;
		z = 0.f;
		if (keys & kFwd) z += 1.f;
		if (keys & kBack) z -= 1.f;
		if (keys & kLeft) x -= 1.f;
		if (keys & kRight) x += 1.f;
		return x != 0.f || z != 0.f;
	}

	// The raw control vector the physics sees in the air: the key sum rotated by Fmatrix::rotateY(-model_yaw)
	// and transformed as a direction (Actor_Movement.cpp lines 174-177 and 309-311), then scaled by
	// 1 - hit_slowmo as g_Physics does. Returns false, with a zero vector, when no key is held or opposite
	// keys cancel.
	static inline bool KeyVector(unsigned keys, float model_yaw, float hit_slowmo, Vec3& out)
	{
		float x, z;
		out = MakeVec3(0.f, 0.f, 0.f);
		if (!KeySum(keys, x, z)) return false;
		// rotateY(angle) sets the rows i = (cos, 0, -sin) and k = (sin, 0, cos); transform_dir then gives
		// x' = x * cos + z * sin and z' = -x * sin + z * cos, with angle = -model_yaw.
		const float angle = -model_yaw;
		const float c = cosf(angle);
		const float s = sinf(angle);
		const float scale = 1.f - hit_slowmo;
		out.x = (x * c + z * s) * scale;
		out.y = 0.f;
		out.z = (-x * s + z * c) * scale;
		return true;
	}

	// Radians to add to the camera yaw to get the direction a key combination accelerates in: W 0, D +pi/2,
	// A -pi/2, S pi, W+D +pi/4, W+A -pi/4, S+D +3pi/4, S+A -3pi/4; 0 when no key is held or the keys cancel.
	static inline float KeyOffset(unsigned keys)
	{
		float x, z;
		if (!KeySum(keys, x, z)) return 0.f;
		return atan2f(x, z);
	}

	// The predicate of CPHActorCharacter::SetAcceleration (PHActorCharacter.cpp lines 167-176): the candidate
	// replaces the latched vector when one component of the two unit directions differs by at least
	// 0.05 + band_margin or the magnitudes differ by at least 0.5. A zero latched vector accepts anything and a
	// zero candidate is always latched. band_margin 0 replicates the engine; a positive margin asks whether a
	// relatch is certain despite the rounding differences between the engine and the model.
	static inline bool Accepts(const Vec3& latched, const Vec3& candidate, float band_margin)
	{
		Vec3 cur = latched;
		Vec3 inp = candidate;
		const float cur_mag = Length3(latched);
		const float inp_mag = Length3(candidate);
		if (!(fabsf(cur_mag) < kEpsS))
		{
			const float inv = 1.f / cur_mag;
			cur.x *= inv; cur.y *= inv; cur.z *= inv;
		}
		if (!(fabsf(inp_mag) < kEpsS))
		{
			const float inv = 1.f / inp_mag;
			inp.x *= inv; inp.y *= inv; inp.z *= inv;
		}
		const float band = kBand + band_margin;
		const bool similar = fabsf(cur.x - inp.x) < band && fabsf(cur.y - inp.y) < band && fabsf(cur.z - inp.z) < band;
		const bool same_magnitude = fabsf(inp_mag - cur_mag) < kMagnitudeBand;
		return !similar || !same_magnitude;
	}

	// Whether the jump kick fires on a step from state s with the latched vector held: the displacement from
	// the jump depart position projected on the latched direction is under kick_dist - kick_margin
	// (PHSimpleCharacter.cpp lines 712-725, with the model's margin).
	static inline bool StepKicks(const State& s, const Vec3& latched, const Params& P)
	{
		const float amag = sqrtf(latched.x * latched.x + latched.z * latched.z);
		if (!(amag > 0.f)) return false;
		const float dx = s.p.x - s.p0.x;
		const float dz = s.p.z - s.p0.z;
		return dx * latched.x / amag + dz * latched.z / amag < P.kick_dist - P.kick_margin;
	}

	// The drag force PhDataUpdate queues after a step with velocity v (PHSimpleCharacter.cpp lines 518-530).
	static inline Vec3 DragAfter(const Vec3& v, const Params& P)
	{
		float l_air = Length3(v) * P.k_l;
		if (l_air > P.mass / P.dt) l_air = P.mass / P.dt;
		if (fabsf(l_air) < kEpsS) l_air = 0.f;
		return MakeVec3(-v.x * l_air, -v.y * l_air, -v.z * l_air);
	}

	// One physics step of an airborne jumping actor with the latched vector held (spec sections 3.2-3.3):
	// the queued drag, the control force latched * mass * air_control while |latched| > control_min, the kick
	// along latched / |latched| while StepKicks, the brake along the velocity when the latched vector points
	// against it, the force cut of BodyCutForce, the ODE integration with gravity, then the drag for the next
	// step. kicked and braked (either may be null) report what fired on this step.
	static inline void Step(State& s, const Vec3& latched, const Params& P, bool* kicked, bool* braked)
	{
		Vec3 F = s.drag;
		bool kick = false;
		bool brake = false;
		if (Length3(latched) > P.control_min)
		{
			F.x += latched.x * P.mass * P.air_control;
			F.y += latched.y * P.mass * P.air_control;
			F.z += latched.z * P.mass * P.air_control;
		}
		const float amag = sqrtf(latched.x * latched.x + latched.z * latched.z);
		if (amag > 0.f)
		{
			const float proj = latched.x * s.v.x + latched.z * s.v.z;
			const float dx = s.p.x - s.p0.x;
			const float dz = s.p.z - s.p0.z;
			if (dx * latched.x / amag + dz * latched.z / amag < P.kick_dist - P.kick_margin)
			{
				F.x += latched.x / amag * P.kick_force;
				F.z += latched.z / amag * P.kick_force;
				kick = true;
			}
			if (proj < 0.f)
			{
				const float vmag = s.v.x * s.v.x + s.v.z * s.v.z;
				if (vmag > 0.f)
				{
					F.x += s.v.x / vmag / amag * proj * P.brake_force;
					F.z += s.v.z / vmag / amag * proj * P.brake_force;
					brake = true;
				}
			}
		}
		// BodyCutForce(m_body, 5.f, 0.f): the force magnitude is limited to 5 * mass / dt.
		const float fmag = Length3(F);
		const float flimit = 5.f / P.dt * P.mass;
		if (fmag > flimit)
		{
			const float k = flimit / fmag;
			F.x *= k; F.y *= k; F.z *= k;
		}
		// ODE: gravity joins the force accumulator, v += dt * F / m, then p += dt * v.
		s.v.x += P.dt * (F.x / P.mass);
		s.v.y += P.dt * (F.y / P.mass - P.gravity);
		s.v.z += P.dt * (F.z / P.mass);
		s.p.x += P.dt * s.v.x;
		s.p.y += P.dt * s.v.y;
		s.p.z += P.dt * s.v.z;
		// SafeAndLimitVelocity (PHSimpleCharacter.cpp:1183-1235) runs after the step: while the control is lost
		// the 3D speed is capped at default_l_limit. Falling (v.y below 0 and above -cap) only x and z are divided
		// by |v| / cap; otherwise CutVelocity scales the whole vector and moves the body by the velocity it
		// removed over one step (dxStepBody on the difference). The cap engages about 7.5 s into a free fall and
		// ends the speed gain of a long jump; the controller cannot prevent it, but it predicts it.
		const float mag = Length3(s.v);
		if (mag > P.speed_cap)
		{
			const float f = mag / P.speed_cap;
			if (s.v.y < 0.f && s.v.y > -P.speed_cap)
			{
				s.v.x /= f;
				s.v.z /= f;
			}
			else
			{
				const Vec3 lim = MakeVec3(s.v.x / f, s.v.y / f, s.v.z / f);
				s.p.x += P.dt * (lim.x - s.v.x);
				s.p.y += P.dt * (lim.y - s.v.y);
				s.p.z += P.dt * (lim.z - s.v.z);
				s.v = lim;
			}
		}
		s.drag = DragAfter(s.v, P);
		if (kicked) *kicked = kick;
		if (braked) *braked = brake;
	}

	// The greedy optimum of D2: the unit horizontal direction closest to the velocity among those whose kick
	// still fires when the scoring applies the kick margin. It aims kAimEps inside the limit the scoring uses,
	// so rounding cannot make the scorer reject it (section 3.8). side -1 strafes left (direction angle
	// decreasing), any other value right. Returns false, with a zero vector, when the horizontal speed is zero.
	static inline bool Optimum(const State& s, int side, const Params& P, Vec3& out_dir)
	{
		const float speed = HSpeed(s.v);
		out_dir = MakeVec3(0.f, 0.f, 0.f);
		if (!(speed > 0.f)) return false;
		const float vx = s.v.x / speed;
		const float vz = s.v.z / speed;
		const float dx = s.p.x - s.p0.x;
		const float dz = s.p.z - s.p0.z;
		const float r = sqrtf(dx * dx + dz * dz);
		const float lim = P.kick_dist - P.kick_margin - kAimEps;
		out_dir = MakeVec3(vx, 0.f, vz);
		if (r < 1e-9f) return true;
		if (dx * vx + dz * vz <= lim) return true;
		const float c = lim / r;
		if (c >= 1.f) return true;
		const float phi = acosf(c);
		const float ang = atan2f(dx / r, dz / r) + (side < 0 ? -phi : phi);
		out_dir = MakeVec3(sinf(ang), 0.f, cosf(ang));
		return true;
	}

	// Whether the direction at `angle` leaves the band of width `band` around the unit direction (lx, lz).
	static inline bool LeavesBand(float lx, float lz, float angle, float band)
	{
		const float dx = fabsf(sinf(angle) - lx);
		const float dz = fabsf(cosf(angle) - lz);
		return dx >= band || dz >= band;
	}

	// The smallest yaw offset in the direction of `sign` (-1 decreasing, +1 increasing) from the latched
	// direction at which a per-component difference reaches 0.05 + band_margin, found by bisection on
	// [0, pi/2] to kBisectTolerance (the returned offset is the upper end, which certainly leaves the band).
	// The band is widened by kEdgeSlack so that the direction still leaves it after the rounding of the yaw
	// round trip (WrapToNegative, KeyOffset and KeyVector) that turns the offset into a latched vector.
	// Returns false for a zero latched vector.
	static inline bool BandEdge(const Vec3& latched, int sign, float band_margin, float& yaw_offset)
	{
		yaw_offset = 0.f;
		const float m = HSpeed(latched);
		if (!(m > 0.f)) return false;
		const float lx = latched.x / m;
		const float lz = latched.z / m;
		const float base = atan2f(lx, lz);
		const float dir = sign < 0 ? -1.f : 1.f;
		const float band = kBand + band_margin + kEdgeSlack;
		float lo = 0.f;
		float hi = kPi / 2.f;
		if (!LeavesBand(lx, lz, base + dir * hi, band)) return false;
		for (int i = 0; i < 64 && hi - lo > kBisectTolerance; ++i)
		{
			const float mid = 0.5f * (lo + hi);
			if (LeavesBand(lx, lz, base + dir * mid, band)) hi = mid;
			else lo = mid;
		}
		yaw_offset = hi;
		return true;
	}

	// Maps any yaw into (-2pi, 0]: the engine's angle_normalize(-yaw) is then the identity, so the bot knows
	// the exact r_model_yaw the engine will compute from the camera yaw it writes.
	static inline float WrapToNegative(float yaw)
	{
		float w = fmodf(yaw, kTwoPi);
		if (w > 0.f) w -= kTwoPi;
		if (w <= -kTwoPi) w += kTwoPi;
		return w;
	}

	// candidate: 0 keep, 1 optimum, 2 end-of-tick optimum, 3 edge-, 4 edge+ (the free regime: 5 and 6, see
	// Controller::DecideFree). yaw is only meaningful when
	// keep is false (the keep yaw is the exact negation of r_model_yaw, which only the caller knows).
	struct Decision { bool keep; float yaw; Vec3 latched_after; int candidate; float score; };

	// The horizontal speed after n_steps steps from `next` with `latched` held; first_brake reports whether
	// the first of those steps fires the brake.
	static inline float ScoreHeld(const State& next, const Vec3& latched, int n_steps, const Params& P, bool* first_brake)
	{
		State s = next;
		bool brake = false;
		for (int i = 0; i < n_steps; ++i)
		{
			bool b = false;
			Step(s, latched, P, 0, &b);
			if (i == 0) brake = b;
		}
		if (first_brake) *first_brake = brake;
		return HSpeed(s.v);
	}

	// Scores one relatch candidate whose accelerating direction has the given direction angle and replaces
	// `best` when it is certainly accepted, does not brake on its first step and scores strictly higher.
	static inline void DecideTry(Decision& best, int candidate, float dir_angle, const State& next, const Vec3& latched_next,
		unsigned keys, float hit_slowmo, int n_steps, float band_margin, const Params& P)
	{
		const float yaw = WrapToNegative(dir_angle - KeyOffset(keys));
		Vec3 after;
		if (!KeyVector(keys, -yaw, hit_slowmo, after)) return;
		if (!Accepts(latched_next, after, band_margin)) return;
		bool brake = false;
		const float score = ScoreHeld(next, after, n_steps, P, &brake);
		if (brake) return;
		if (!(score > best.score)) return;
		best.keep = false;
		best.yaw = yaw;
		best.latched_after = after;
		best.candidate = candidate;
		best.score = score;
	}

	// The decision of D2. `next` is the predicted state at the start of the next tick and `latched_next` the
	// vector the physics will hold then if nothing changes. The candidates are keep, the optimum for `next`,
	// the optimum for the state at the start of the last step of the next tick (the cone has grown by then;
	// identical to the previous one at N = 1, so skipped), and the two band edges around `latched_next`. Each
	// is scored by holding its vector for n_steps steps from `next` and taking the horizontal speed at the end;
	// a relatch candidate is kept only when Accepts says it certainly relatches and its first step does not
	// brake. Ties go to keep.
	static inline Decision Decide(const State& next, const Vec3& latched_next, unsigned keys, float hit_slowmo, int side,
		int n_steps, float band_margin, const Params& P)
	{
		if (n_steps < 1) n_steps = 1;
		Decision best;
		best.keep = true;
		best.yaw = 0.f;
		best.latched_after = latched_next;
		best.candidate = 0;
		best.score = ScoreHeld(next, latched_next, n_steps, P, 0);

		Vec3 dir;
		if (Optimum(next, side, P, dir))
			DecideTry(best, 1, atan2f(dir.x, dir.z), next, latched_next, keys, hit_slowmo, n_steps, band_margin, P);
		if (n_steps > 1)
		{
			State end = next;
			for (int i = 0; i < n_steps - 1; ++i) Step(end, latched_next, P, 0, 0);
			if (Optimum(end, side, P, dir))
				DecideTry(best, 2, atan2f(dir.x, dir.z), next, latched_next, keys, hit_slowmo, n_steps, band_margin, P);
		}
		const float base = atan2f(latched_next.x, latched_next.z);
		float offset = 0.f;
		if (BandEdge(latched_next, -1, band_margin, offset))
			DecideTry(best, 3, base - offset, next, latched_next, keys, hit_slowmo, n_steps, band_margin, P);
		if (BandEdge(latched_next, 1, band_margin, offset))
			DecideTry(best, 4, base + offset, next, latched_next, keys, hit_slowmo, n_steps, band_margin, P);
		return best;
	}

	// One camera policy of the free regime (spec 2026-11-21-tas-elevator 8.2) rolled `horizon` ticks ahead from
	// `start`, the state at the start of this tick: on every tick the torso yaw is put at model + offset (offset
	// 0: at the model, no new trigger) and the model yaw follows by ModelYawStep. The first tick steps with the
	// vector the physics holds now (`latched_now`); every later tick builds its candidate from the model yaw of
	// the previous update and latches it through the dead band, as g_cl_CheckControls and SetAcceleration do.
	// Returns the horizontal speed after the last tick; first_torso receives the normalised torso yaw of the
	// first tick, next_model the model yaw after the first update and net_turn_out (optional) the model yaw's
	// net turn over the whole rollout, the sum of the wrapped changes of every update.
	static inline float FreeRollout(const State& start, const Vec3& latched_now, unsigned keys, float hit_slowmo,
		float model, float dest, bool turning, float offset, int n_steps, int horizon, const Params& P,
		float* first_torso, float* next_model, float* net_turn_out = 0)
	{
		State st = start;
		Vec3 latched = latched_now;
		float m = model;
		float net = 0.f;
		for (int h = 0; h < horizon; ++h)
		{
			if (h > 0)
			{
				Vec3 cand;
				KeyVector(keys, m, hit_slowmo, cand);
				if (Accepts(latched, cand, 0.f)) latched = cand;
			}
			const float ty = AngleNormalize(m + offset);
			float mn = m;
			// One actor update spans n_steps physics steps: the turn moves by 2 pi * dt * n_steps per update.
			ModelYawStep(mn, dest, turning, ty, P.dt * n_steps);
			if (h == 0)
			{
				if (first_torso) *first_torso = ty;
				if (next_model) *next_model = mn;
			}
			for (int i = 0; i < n_steps; ++i) Step(st, latched, P, 0, 0);
			net += WrapPi(mn - m);
			m = mn;
		}
		if (net_turn_out) *net_turn_out = net;
		return HSpeed(st.v);
	}

	// What the adapter reads from the engine before one controller tick.
	struct Snapshot
	{
		bool airborne, jumping, lockstep;
		unsigned mstate, mstate_wishful;               // mstate carries the turn bit (kTurn) too
		float hit_slowmo, model_yaw, cam_yaw;
		float model_yaw_dest;                          // r_model_yaw_dest, the destination of a turn without a movement bit
		Vec3 body_pos, vel, jump_depart, latched;
		int n_steps;                                   // physics steps that will run after this update
		Params params;
	};

	// side_override 0 auto, 1 left, 2 right.
	struct Settings { int side_override; float kick_margin; float band_margin; bool debug; bool no_front_back; /* tas_strafebot_nofrontback */ };

	struct JumpStats { float ground, takeoff, peak, end, verr; unsigned ticks, kicks, relatch, mismatch_a, mismatch_b, brake; int side; };

	struct DebugLine { float dist, cone_deg, score; int candidate; bool kick_predicted, mismatch_a, mismatch_b; };

	// idle_reason is a static string or null; summary carries stats; debug is filled on every active tick.
	// model_yaw_mismatch: the model yaw read differs from the free regime's prediction (once per jump).
	struct Output { bool write_yaw; float yaw; bool summary; JumpStats stats; const char* idle_reason; bool approx_warning; DebugLine debug; bool model_yaw_mismatch; };

	// The per-jump controller of D3. Tick runs once per actor update with a fresh Snapshot: it gates, replicates
	// this tick's latch, self-checks the predictions it made on the previous ticks, predicts the steps of this
	// tick, decides the yaw for the next tick and keeps the jump statistics. The summary is produced exactly
	// once per steered jump, on the tick the controller leaves the active state or by Finish().
	class Controller
	{
	public:
		Controller() { Reset(); }

		// Forgets the jump, the predictions and the one-tick history.
		void Reset()
		{
			m_active = false;
			m_jump_done = false;
			m_free = false;
			m_yaw_mm_reported = false;
			m_side = 0;
			m_side_forced = false;
			ResetNetTurn();
			m_have_history = false;
			m_prev_hspeed = 0.f;
			m_prev_jumping = false;
			m_ground_valid = false;
			m_ground = 0.f;
			m_approx_warned = false;
			memset(&m_stats, 0, sizeof(m_stats));
			InvalidatePredictions();
		}

		// Re-arms the bot after a lift exit (StrafebotRearm, spec 2026-11-21-tas-elevator 8.2): the current jump is
		// open again and may be steered without a latched movement bit (the free regime) until `jumping` clears.
		void Rearm()
		{
			m_jump_done = false;
			m_free = true;
			ResetNetTurn();
		}

		Output Tick(const Snapshot& s, const Settings& cfg)
		{
			Output o;
			ClearOutput(o);
			const float hs = HSpeed(s.vel);

			// The one-tick history: the ground speed is the speed read on the tick before `jumping` turned true.
			if (s.jumping && !m_prev_jumping)
			{
				m_ground = m_have_history ? m_prev_hspeed : hs;
				m_ground_valid = true;
			}

			Vec3 raw;
			const bool raw_ok = KeyVector(s.mstate_wishful, 0.f, 0.f, raw);
			const bool bits_ok = (s.mstate & kMoveMask) != 0;
			const bool gate = s.airborne && s.jumping && (bits_ok || m_free) && raw_ok && s.hit_slowmo == 0.f;

			if (!gate)
			{
				if (m_active)
				{
					// Leaving the active state: the speed read now is the result of the last airborne physics.
					m_stats.end = hs;
					if (hs > m_stats.peak) m_stats.peak = hs;
					EndJump(o);
				}
				else if (s.jumping && s.airborne && !m_jump_done)
				{
					// A jump the bot cannot steer: say why once and ignore the rest of it.
					if (!bits_ok && !m_free) o.idle_reason = "movement bits not latched";
					else if (s.hit_slowmo != 0.f) o.idle_reason = "hit in flight";
					else if ((s.mstate_wishful & kMoveMask) == 0) o.idle_reason = "movement keys released";
					else o.idle_reason = "keys cancel";
					m_jump_done = true;
				}
				if (!s.jumping)
				{
					m_jump_done = false;
					m_free = false;
					m_ground_valid = false;
				}
				RememberHistory(s, hs);
				return o;
			}

			const bool lateral = ((s.mstate_wishful & kLeft) != 0) != ((s.mstate_wishful & kRight) != 0);
			if (cfg.no_front_back && !lateral)
			{
				// Forward/back only with tas_strafebot_nofrontback: no steering. An active jump ends with its summary, but the jump stays open (m_jump_done false) so a strafe key pressed later in the same jump begins it again.
				if (m_active) { m_stats.end = hs; if (hs > m_stats.peak) m_stats.peak = hs; EndJump(o); m_jump_done = false; }
				RememberHistory(s, hs);
				return o;
			}

			if (m_jump_done)
			{
				RememberHistory(s, hs);
				return o;
			}

			Params P = s.params;
			P.kick_margin = cfg.kick_margin;
			// The replica of this tick's steps (kick and brake counts, the velocity prediction behind verr) uses the
			// engine's exact kick distance; the margin belongs to the decision only.
			Params Pe = P;
			Pe.kick_margin = 0.f;
			const int n = s.n_steps < 1 ? 1 : s.n_steps;

			if (!m_active) BeginJump(s, cfg, hs);
			// The free regime's net turn since the re-arm (spec 2026-12-04 section 7): the sum of the wrapped
			// changes of the model yaw read on every steered tick.
			if (m_free)
			{
				if (!m_net_valid)
				{
					m_net_turn = 0.f;
					m_prev_model = s.model_yaw;
					m_net_valid = true;
				}
				m_net_turn += WrapPi(s.model_yaw - m_prev_model);
				m_prev_model = s.model_yaw;
			}

			// Replicate this tick's latch: the vector g_cl_CheckControls builds from the keys and the r_model_yaw
			// of the previous tick, through the dead band of SetAcceleration.
			Vec3 cand;
			KeyVector(s.mstate_wishful, s.model_yaw, s.hit_slowmo, cand);
			const bool relatch = Accepts(s.latched, cand, 0.f);
			const Vec3 latched_now = relatch ? cand : s.latched;

			// Self-check against the predictions of the previous ticks.
			bool mm_a = false;
			bool mm_b = false;
			if (m_pred_a_valid)
			{
				const bool engine_relatched = !SameVec3(s.latched, m_latched_read_prev);
				if (engine_relatched != m_relatch_prev || MaxComponentDiff(s.latched, m_latched_now_prev) > kCheckTolerance)
					mm_a = true;
			}
			// A decision made with the previous keys predicted a latch the engine built with the new keys.
			if (m_keys_valid && s.mstate_wishful != m_keys_prev) m_pred_b_valid[1] = false;
			if (m_pred_b_valid[0] && MaxComponentDiff(s.latched, m_pred_b[0]) > kCheckTolerance) mm_b = true;
			if (m_pred_v_valid)
			{
				const float e = MaxComponentDiff(s.vel, m_pred_v);
				if (e > m_stats.verr) m_stats.verr = e;
			}
			// The free regime's model yaw prediction for this update (only while no movement bit is latched: a bit
			// makes the model follow the camera at once, which is not a model error).
			if (m_pred_yaw_valid && !bits_ok && fabsf(WrapPi(s.model_yaw - m_pred_yaw)) > kYawCheckTolerance)
			{
				mm_a = true;
				if (!m_yaw_mm_reported)
				{
					o.model_yaw_mismatch = true;
					m_yaw_mm_reported = true;
				}
			}
			if (mm_a) ++m_stats.mismatch_a;
			if (mm_b) ++m_stats.mismatch_b;

			// Predict the steps of this tick with the vector the physics holds now.
			State next;
			next.p = s.body_pos;
			next.v = s.vel;
			next.p0 = s.jump_depart;
			next.drag = DragAfter(s.vel, P);
			unsigned kicks = 0;
			unsigned brakes = 0;
			for (int i = 0; i < n; ++i)
			{
				bool k = false;
				bool b = false;
				Step(next, latched_now, Pe, &k, &b);
				if (k) ++kicks;
				if (b) ++brakes;
			}
			++m_stats.ticks;
			m_stats.kicks += kicks;
			m_stats.brake += brakes;
			if (relatch) ++m_stats.relatch;
			if (hs > m_stats.peak) m_stats.peak = hs;
			m_stats.end = hs;

			// Decide the yaw the next tick's control vector is built from.
			Decision d;
			if (bits_ok)
			{
				// A latched movement bit: the model yaw follows the camera at once (the existing branch).
				d = Decide(next, latched_now, s.mstate_wishful, s.hit_slowmo, m_side, n, cfg.band_margin, P);
				o.write_yaw = true;
				o.yaw = d.keep ? -s.model_yaw : d.yaw;
				m_pred_yaw_valid = false;
			}
			else
			{
				// The free regime: no bit, the model yaw follows the camera only by the 45 degree rule.
				State start;
				start.p = s.body_pos;
				start.v = s.vel;
				start.p0 = s.jump_depart;
				start.drag = DragAfter(s.vel, P);
				d = DecideFree(start, latched_now, s, n, P, o.yaw);
				o.write_yaw = true;
			}

			// Store the predictions for the next ticks' self-check.
			m_latched_read_prev = s.latched;
			m_latched_now_prev = latched_now;
			m_relatch_prev = relatch;
			m_pred_a_valid = true;
			m_pred_b[0] = m_pred_b[1];
			m_pred_b_valid[0] = m_pred_b_valid[1];
			m_pred_b[1] = d.latched_after;
			m_pred_b_valid[1] = bits_ok;   // the free regime predicts the model yaw instead
			m_pred_v = next.v;
			m_pred_v_valid = true;
			m_keys_prev = s.mstate_wishful;
			m_keys_valid = true;

			if (!m_approx_warned && (!s.lockstep || n > 1))
			{
				o.approx_warning = true;
				m_approx_warned = true;
			}

			const float ddx = next.p.x - next.p0.x;
			const float ddz = next.p.z - next.p0.z;
			const float r = sqrtf(ddx * ddx + ddz * ddz);
			const float lim = P.kick_dist - P.kick_margin - kAimEps;
			o.debug.dist = r;
			o.debug.cone_deg = r > lim ? acosf(lim / r) * 180.f / kPi : 0.f;
			o.debug.score = d.score;
			o.debug.candidate = d.candidate;
			o.debug.kick_predicted = kicks == (unsigned)n;
			o.debug.mismatch_a = mm_a;
			o.debug.mismatch_b = mm_b;

			RememberHistory(s, hs);
			return o;
		}

		// Ends an active jump from outside (tas_strafebot 0, actor gone): summary true with the stats so far,
		// then Reset. Nothing is reported when no jump is active.
		Output Finish()
		{
			Output o;
			ClearOutput(o);
			if (m_active)
			{
				m_stats.side = ReportedSide();
				o.summary = true;
				o.stats = m_stats;
			}
			Reset();
			return o;
		}

		// The side of the active jump (-1 left, +1 right), 0 when idle: the frozen side, or in the free regime
		// the side the model yaw actually turned once its net turn exceeds kFreeSideTol (see ReportedSide).
		int CurrentSide() const { return m_active ? ReportedSide() : 0; }

		// The automatic side rule of D3 step 6 for callers outside the controller (the CGaz HUD draws the
		// optimum for an idle bot with it), so that the HUD and the bot cannot disagree about the side.
		static int AutoSideOf(const Snapshot& s) { return AutoSide(s); }

	private:
		static void ClearOutput(Output& o)
		{
			memset(&o, 0, sizeof(o));
			o.idle_reason = 0;
		}

		void InvalidatePredictions()
		{
			m_pred_a_valid = false;
			m_pred_b_valid[0] = false;
			m_pred_b_valid[1] = false;
			m_pred_v_valid = false;
			m_pred_yaw_valid = false;
			m_pred_yaw = 0.f;
			m_keys_valid = false;
			m_relatch_prev = false;
			m_latched_read_prev = MakeVec3(0.f, 0.f, 0.f);
			m_latched_now_prev = m_latched_read_prev;
			m_pred_b[0] = m_latched_read_prev;
			m_pred_b[1] = m_latched_read_prev;
			m_pred_v = m_latched_read_prev;
			m_keys_prev = 0;
		}

		void ResetNetTurn()
		{
			m_net_turn = 0.f;
			m_prev_model = 0.f;
			m_net_valid = false;
		}

		// The side the summary and CGaz report (spec 2026-12-04 section 7). In the free regime the side actually
		// turned: the model yaw turning up is side left (-1), down side right (+1), the sign DecideFree uses;
		// within kFreeSideTol of no net turn, and outside the free regime, the frozen side.
		int ReportedSide() const
		{
			if (m_free && m_net_valid && fabsf(m_net_turn) > kFreeSideTol) return m_net_turn > 0.f ? -1 : 1;
			return m_side;
		}

		void RememberHistory(const Snapshot& s, float hs)
		{
			m_prev_hspeed = hs;
			m_prev_jumping = s.jumping;
			m_have_history = true;
		}

		// D3 step 6: the side forced by the settings, else the side of the displacement the velocity lies on,
		// else the side the camera's accelerating direction leans to, else left.
		static int AutoSide(const Snapshot& s)
		{
			const float speed = HSpeed(s.vel);
			if (!(speed > 0.f)) return -1;
			const float vx = s.vel.x / speed;
			const float vz = s.vel.z / speed;
			const float dx = s.body_pos.x - s.jump_depart.x;
			const float dz = s.body_pos.z - s.jump_depart.z;
			const float r = sqrtf(dx * dx + dz * dz);
			if (r > 1e-9f)
			{
				const float cross = (dx / r) * vz - (dz / r) * vx;
				if (fabsf(cross) > kLeanEps) return cross >= 0.f ? -1 : 1;
			}
			const float lean = WrapPi(s.cam_yaw + KeyOffset(s.mstate_wishful) - atan2f(vx, vz));
			if (fabsf(lean) > kLeanEps) return lean < 0.f ? -1 : 1;
			return -1;
		}

		void BeginJump(const Snapshot& s, const Settings& cfg, float hs)
		{
			m_active = true;
			memset(&m_stats, 0, sizeof(m_stats));
			// Without the jumping edge in the history (the bot was enabled mid-jump) the ground speed is unknown
			// and the first speed read stands in for it.
			m_stats.ground = m_ground_valid ? m_ground : hs;
			m_stats.takeoff = hs;
			m_stats.peak = hs;
			m_stats.end = hs;
			if (cfg.side_override == 1) m_side = -1;
			else if (cfg.side_override == 2) m_side = 1;
			else m_side = AutoSide(s);
			m_side_forced = cfg.side_override == 1 || cfg.side_override == 2;
			m_stats.side = m_side;
			ResetNetTurn();
			m_approx_warned = false;
			m_yaw_mm_reported = false;
			InvalidatePredictions();
		}

		// The free regime's decision (spec 2026-11-21-tas-elevator 8.2): three camera policies, each rolled
		// kFreeHorizon ticks ahead by FreeRollout from `start` (the state at the start of this tick) and scored by
		// the horizontal speed at the end: the turning policy of the frozen side (side right turns the model yaw
		// down, the torso at model - pi/2; side left the torso at model + pi/2), then no turn (the torso at the
		// model), then the other turn. A later policy wins only by more than kFreeTieEps. The first torso yaw of
		// the best policy is returned as a camera yaw in `yaw` (the no-turn policy writes the keep value
		// -model_yaw); the model yaw it gives after this update is kept for the next tick's self-check.
		// Decision.candidate: 0 no turn, 5 torso at model + pi/2, 6 torso at model - pi/2.
		// A side forced by tas_strafebot_side (spec 2026-12-04 section 7): a policy is dropped when the net turn
		// since the re-arm plus its rollout's net turn lies against the side by more than kFreeSideTol. Side 1
		// (left, m_side -1) turns the model yaw up, which turns the direction angle (the camera yaw) down; side
		// 2 (right, m_side +1) turns the model yaw down. If no policy qualifies, the no-turn policy wins. Side 0
		// (auto) keeps the rule above bit-exactly.
		Decision DecideFree(const State& start, const Vec3& latched_now, const Snapshot& s, int n, const Params& P, float& yaw)
		{
			const float first = m_side > 0 ? -kPi / 2.f : kPi / 2.f;
			const float sdir = m_side > 0 ? -1.f : 1.f;   // the sign of the model yaw's turn on the frozen side
			const float offsets[3] = { first, 0.f, -first };
			const bool turning_now = (s.mstate & kTurn) != 0;
			Decision best;
			best.keep = true;
			best.yaw = 0.f;
			best.latched_after = latched_now;
			best.candidate = 0;
			best.score = 0.f;
			float best_torso = 0.f, best_model = s.model_yaw;
			float keep_score = 0.f, keep_model = s.model_yaw;
			bool have = false;
			for (int i = 0; i < 3; ++i)
			{
				float torso = 0.f, nm = 0.f, turn = 0.f;
				const float score = FreeRollout(start, latched_now, s.mstate_wishful, s.hit_slowmo, s.model_yaw, s.model_yaw_dest,
					turning_now, offsets[i], n, kFreeHorizon, P, &torso, &nm, &turn);
				if (offsets[i] == 0.f)
				{
					keep_score = score;
					keep_model = nm;
				}
				if (m_side_forced && sdir * (m_net_turn + turn) < -kFreeSideTol) continue;
				if (!have || score > best.score + kFreeTieEps)
				{
					have = true;
					best.score = score;
					best.keep = offsets[i] == 0.f;
					best.candidate = offsets[i] == 0.f ? 0 : (offsets[i] > 0.f ? 5 : 6);
					best_torso = torso;
					best_model = nm;
				}
			}
			if (!have)
			{
				// No policy keeps the forced side: no turn (it cannot stop a turn in progress, so its rollout's
				// model yaw is the prediction).
				best.score = keep_score;
				best_model = keep_model;
			}
			yaw = best.keep ? -s.model_yaw : -best_torso;
			best.yaw = yaw;
			m_pred_yaw = best_model;
			m_pred_yaw_valid = true;
			return best;
		}

		void EndJump(Output& o)
		{
			m_stats.side = ReportedSide();
			o.summary = true;
			o.stats = m_stats;
			m_active = false;
			m_jump_done = true;
			m_side = 0;
			InvalidatePredictions();
		}

		bool m_active;            // a jump is being steered
		bool m_jump_done;         // the current jump was summarised or skipped; idle until jumping clears
		bool m_free;              // re-armed after a lift exit: steer without a latched movement bit until jumping clears
		bool m_yaw_mm_reported;   // the model yaw mismatch of this jump was reported
		int m_side;               // frozen side of the active jump
		bool m_side_forced;       // m_side was forced by tas_strafebot_side (frozen with it)
		// Free regime: the model yaw's net turn since the re-arm (sum of the wrapped per-tick changes) and the
		// model yaw read on the previous steered tick; m_net_valid false until the first steered tick.
		float m_net_turn;
		float m_prev_model;
		bool m_net_valid;
		bool m_have_history;      // m_prev_* hold the previous tick
		float m_prev_hspeed;
		bool m_prev_jumping;
		bool m_ground_valid;      // m_ground was captured on the jumping edge
		float m_ground;
		bool m_approx_warned;
		JumpStats m_stats;
		// Check (a): the latched vector read on the previous tick and the replica's result for that tick.
		bool m_pred_a_valid;
		Vec3 m_latched_read_prev;
		Vec3 m_latched_now_prev;
		bool m_relatch_prev;
		// Check (b): the latched vectors Decide predicted two ticks ago ([0]) and one tick ago ([1]).
		bool m_pred_b_valid[2];
		Vec3 m_pred_b[2];
		// Check (c): the velocity Step predicted for the start of this tick.
		bool m_pred_v_valid;
		Vec3 m_pred_v;
		// Free regime: the model yaw predicted for the start of this tick.
		bool m_pred_yaw_valid;
		float m_pred_yaw;
		// The keys the previous decision assumed.
		bool m_keys_valid;
		unsigned m_keys_prev;
	};
}

#endif // XR_3DA_STRAFE_MODEL_H_INCLUDED
